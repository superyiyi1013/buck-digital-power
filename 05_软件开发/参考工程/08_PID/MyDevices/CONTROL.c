#include "CONTROL.h"

/****************************************************************************************
  * @file    CONTROL.c
  * @brief   Buck 变换器数字电压闭环（PID 版）
  * @硬件：PA8=TIM1_CH1 上管   PB13=TIM1_CH1N 下管（互补 + 死区）
  *        PA3=VOUT  PA1=IOUT  PA2=VIN  PA0=I_PEAK（ADC1 注入组 4 通道）
  * @节拍：TIM1 100 kHz 载波，CH4 在开关周期中点产生 TRGO 触发 ADC 注入组，
  *        ADC 转换完成进 ADC1_2_IRQHandler，25 kHz 执行一次 PID 并更新 CCR1
  * @文件结构：1) PID 算法  2) 外设初始化  3) 启动/停止/状态接口  4) 控制中断服务函数
*****************************************************************************************/

static TIM_HandleTypeDef ctrl_htim;
static ADC_HandleTypeDef ctrl_hadc;

static volatile uint16_t ADC_RESULT[4] = {0};

/* 历史采样环形缓冲：每条记录 Vin / Vout / Iout / Ipeak（mV、mA）
 * 中断里只写，主循环按帧读出上传；读写指针各自推进，不需要关中断 */
static volatile uint16_t log_buf[CTRL_LOG_LEN][4];
static volatile uint8_t  log_head = 0, log_tail = 0;

static void CTRL_LogPush(uint16_t vin, uint16_t vout, uint16_t iout, uint16_t ipeak)
{
  uint8_t next = (uint8_t)((log_head + 1U) % CTRL_LOG_LEN);
  if (next == log_tail)                       /* 缓冲满：丢掉最旧一条 */
    log_tail = (uint8_t)((log_tail + 1U) % CTRL_LOG_LEN);
  log_buf[log_head][0] = vin;
  log_buf[log_head][1] = vout;
  log_buf[log_head][2] = iout;
  log_buf[log_head][3] = ipeak;
  log_head = next;
}

/* 读出历史采样：dst 每条占 4 个 uint16，最多读 max 条，返回实际条数 */
uint8_t CONTROL_ReadLog(uint16_t *dst, uint8_t max)
{
  uint8_t n = 0;
  while ((log_tail != log_head) && (n < max))
  {
    dst[n * 4 + 0] = log_buf[log_tail][0];
    dst[n * 4 + 1] = log_buf[log_tail][1];
    dst[n * 4 + 2] = log_buf[log_tail][2];
    dst[n * 4 + 3] = log_buf[log_tail][3];
    log_tail = (uint8_t)((log_tail + 1U) % CTRL_LOG_LEN);
    n++;
  }
  return n;
}

static volatile uint8_t  g_run = 0;
static volatile uint8_t  g_fault = 0;
static volatile uint32_t g_target_mv = 5000;
static float             g_ramp_mv = 0.0f;

volatile uint32_t g_ctrl_vin_mv  = 0;
volatile uint32_t g_ctrl_vout_mv = 0;
volatile uint32_t g_ctrl_iout_ma = 0;
volatile uint32_t g_ctrl_ipeak_ma = 0;
volatile uint32_t g_now_vout_mv   = 0;   /* 本控制周期（25 kHz）的瞬时值，未滤波 */
volatile uint32_t g_now_iout_ma   = 0;
volatile float    g_ctrl_duty    = 0.0f;
volatile uint32_t g_isr_cnt      = 0;
volatile uint16_t g_ccr_min      = 0xFFFF;   /* 运行中 CCR 的最小/最大值， */
volatile uint16_t g_ccr_max      = 0;        /* 两者不等说明占空比在抖 */
volatile uint16_t g_ccr_cmd      = 0;
static   uint16_t ccr_cur        = 0;

static volatile float Kp_V = 0.06f;
static volatile float Ki_V = 0.002f;
static volatile float Kd_V = 0.05f;
static volatile float error1_V = 0.0f, error2_V = 0.0f;
static volatile float e1_V = 0.0f, e2_V = 0.0f;
static volatile float ERROR_Increase_V = 0.0f;
static volatile float Duty_pid = 0.0f;
static volatile uint16_t Pulse_width = 0;

#define PID_VOSC   3.3f

/* PID 参数复位：初始化时和每次重新启动输出时调用
 * 同时清掉历史误差，避免上一次运行的积分量带进来造成启动过冲 */
void PID_INT(void)
{
  Kp_V = 0.06f;
  Ki_V = 0.002f;
  Kd_V = 0.05f;
  error1_V = 0.0f;
  error2_V = 0.0f;
  e1_V = 0.0f;
  e2_V = 0.0f;
  ERROR_Increase_V = 0.0f;
  Duty_pid = 0.0f;
}

/*---------------------------------------------------------------------------
 * 增量式 PID 电压环（与原工程 CONTROL.c 的 PID_Incremental 逐行一致）
 *   控制律: u(k)=u(k-1)+Kp*[e(k)-e(k-1)]+Ki*e(k)+Kd*[e(k)-2e(k-1)+e(k-2)]
 *   e(k)=设定-实测(V)；累加器 ERROR_Increase_V 自带积分，限幅即抗积分饱和
 *   输出链: 等效控制电压(0~3.3V) -> 占空比 -> g_ccr_cmd
 *           （只更新目标值，由 ISR 统一做爬升限制后写 TIM1->CCR1）
 *   参数: Kp=0.06 Ki=0.002 Kd=0.05（25kHz 环；轻载啸叫先降 Kp，响应慢再提 Ki）
 *---------------------------------------------------------------------------*/
void PID_Incremental(uint16_t Vout_actual,uint16_t Vset_target)
{
  error1_V = (Vset_target - Vout_actual) * 0.001f;      /* 当前误差 e(k)，mV 转 V */
  e1_V = error1_V - error2_V;                            /* 两次误差变化量 Δe(k) */

  /* 积分死区：|e| 小于 CTRL_PID_DB_MV 时冻结累加器。
   * 1 个 CCR = 720 分之一占空比 = 12 V 输入下约 16.7 mV，ADC 分辨率约 13 mV；
   * 若一直积分，累加器会在相邻两个 CCR 之间来回穿越，占空比以百赫兹级来回跳，
   * 电感就会啸叫。死区把这一路调制掐掉，代价是 ≤ CTRL_PID_DB_MV 的静差。 */
  if (error1_V > (CTRL_PID_DB_MV * 0.001f) || error1_V < -(CTRL_PID_DB_MV * 0.001f))
  {
    /* Kp*(ek-ek_1)+Ki*ek+Kd*(ek-2ek_1+ek_2) */
    ERROR_Increase_V += Kp_V * e1_V + Ki_V * error1_V + Kd_V * (e1_V - e2_V);
  }

  error2_V = error1_V;                                   /* 移位保存历史误差 */
  e2_V = e1_V;

  /* 限幅：最大占空比约 92%，最小约 1.8%，同时起抗积分饱和作用 */
  if (ERROR_Increase_V >= PID_VOSC)      ERROR_Increase_V = 3.036f;
  else if (ERROR_Increase_V <= 0.06f)    ERROR_Increase_V = 0.066f;

  Duty_pid = ERROR_Increase_V * 0.303030303f;            /* 累加器换算成占空比 */
  g_ctrl_duty = Duty_pid;

  Pulse_width = (uint16_t)(Duty_pid * CTRL_PWM_PERIOD);  /* 换算成 CCR 计数值 */
  g_ccr_cmd = Pulse_width;                               /* 只更新目标值，ISR 做爬升限制 */
}

/* 控制相关引脚初始化
 * PA0~PA3 配成模拟输入（ADC 采集，模拟模式下数字通路关闭，减少干扰）
 * PA8 / PB13 配成复用推挽，交给 TIM1 的 CH1 / CH1N 输出互补 PWM */
static void CTRL_GPIO_Init(void)
{
  GPIO_InitTypeDef GPIO_Initure = {0};

  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();

  GPIO_Initure.Pin  = GPIO_PIN_0|GPIO_PIN_1|GPIO_PIN_2|GPIO_PIN_3;
  GPIO_Initure.Mode = GPIO_MODE_ANALOG;
  GPIO_Initure.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(GPIOA,&GPIO_Initure);

  GPIO_Initure.Pin   = GPIO_PIN_8;
  GPIO_Initure.Mode  = GPIO_MODE_AF_PP;
  GPIO_Initure.Speed = GPIO_SPEED_FREQ_HIGH;
  HAL_GPIO_Init(GPIOA,&GPIO_Initure);

  GPIO_Initure.Pin = GPIO_PIN_13;
  HAL_GPIO_Init(GPIOB,&GPIO_Initure);
}

/* ADC1 注入组初始化：一次触发连续转换 4 个通道
 * 1) 开 ADC1 时钟，ADC 时钟 = PCLK2/6 = 12 MHz（F103 上限 14 MHz）
 * 2) 规则组只留 1 个通道占位，真正用的是注入组
 * 3) 注入组 4 个通道按 Rank1~4 排列，触发源选 T1_TRGO（TIM1 中点）
 * 4) 上电先做自校准，再开 JEOC 中断，最后以中断方式启动注入转换 */
static void CTRL_ADC1_Init(void)
{
  ADC_InjectionConfTypeDef inj = {0};

  __HAL_RCC_ADC1_CLK_ENABLE();
  __HAL_RCC_ADC_CONFIG(RCC_ADCPCLK2_DIV6);

  ctrl_hadc.Instance                   = ADC1;
  ctrl_hadc.Init.ScanConvMode          = ENABLE;
  ctrl_hadc.Init.ContinuousConvMode    = DISABLE;
  ctrl_hadc.Init.DiscontinuousConvMode = DISABLE;
  ctrl_hadc.Init.ExternalTrigConv      = ADC_SOFTWARE_START;
  ctrl_hadc.Init.DataAlign             = ADC_DATAALIGN_RIGHT;
  ctrl_hadc.Init.NbrOfConversion       = 1;
  HAL_ADC_Init(&ctrl_hadc);

  inj.InjectedNbrOfConversion       = 4;
  inj.InjectedSamplingTime          = ADC_SAMPLETIME_1CYCLE_5;
  inj.ExternalTrigInjecConv         = ADC_EXTERNALTRIGINJECCONV_T1_TRGO;
  inj.InjectedDiscontinuousConvMode = DISABLE;
  inj.AutoInjectedConv              = DISABLE;

  /* Rank1=VOUT(PA3)  Rank2=IOUT(PA1)  Rank3=VIN(PA2)  Rank4=I_PEAK(PA0)
   * 顺序由硬件采样保持决定，转换结果按 Rank 读取，不要随意调换 */
  inj.InjectedChannel = ADC_CHANNEL_3; inj.InjectedRank = ADC_INJECTED_RANK_1;
  HAL_ADCEx_InjectedConfigChannel(&ctrl_hadc,&inj);
  inj.InjectedChannel = ADC_CHANNEL_1; inj.InjectedRank = ADC_INJECTED_RANK_2;
  HAL_ADCEx_InjectedConfigChannel(&ctrl_hadc,&inj);
  inj.InjectedChannel = ADC_CHANNEL_2; inj.InjectedRank = ADC_INJECTED_RANK_3;
  HAL_ADCEx_InjectedConfigChannel(&ctrl_hadc,&inj);
  inj.InjectedChannel = ADC_CHANNEL_0; inj.InjectedRank = ADC_INJECTED_RANK_4;
  HAL_ADCEx_InjectedConfigChannel(&ctrl_hadc,&inj);

  HAL_ADCEx_Calibration_Start(&ctrl_hadc);              /* 上电自校准，减小零点误差 */
  __HAL_ADC_ENABLE_IT(&ctrl_hadc, ADC_IT_JEOC);         /* 注入组转换完成中断 */
  /* ADC1_2 中断优先级设为 1，高于串口（3）和按键（2），保证控制节拍不被拖慢 */
  HAL_NVIC_SetPriority(ADC1_2_IRQn,1,0);
  HAL_NVIC_EnableIRQ(ADC1_2_IRQn);
  HAL_ADCEx_InjectedStart_IT(&ctrl_hadc);               /* 启动注入组，等 TIM1 触发 */
}

/* TIM1 初始化：100 kHz 互补 PWM + CH4 中点触发
 * 1) 开 TIM1 时钟（APB2），PSC=0、ARR=719，72 MHz/720 = 100 kHz
 * 2) CH1 配成 PWM1 模式，同时输出 CH1（上管）和 CH1N（下管）
 * 3) 死区时间设为 10 个时钟 = 约 139 ns，防止上下管直通
 * 4) CH4 不引出引脚，只用来在计数值中点产生 TRGO，作为 ADC 注入组的触发源
 * 5) 只启动计数器，PWM 输出等 CONTROL_Start() 再开 */
static void CTRL_TIM1_Init(void)
{
  TIM_OC_InitTypeDef sConfigOC = {0};
  TIM_BreakDeadTimeConfigTypeDef sBreak = {0};
  TIM_MasterConfigTypeDef sMaster = {0};

  __HAL_RCC_TIM1_CLK_ENABLE();                          /* 漏掉这句定时器完全不工作 */

  ctrl_htim.Instance               = TIM1;
  ctrl_htim.Init.Prescaler         = 0;
  ctrl_htim.Init.CounterMode       = TIM_COUNTERMODE_UP;
  ctrl_htim.Init.Period            = CTRL_PWM_PERIOD - 1;
  ctrl_htim.Init.ClockDivision     = TIM_CLOCKDIVISION_DIV1;
  ctrl_htim.Init.RepetitionCounter = 0;
  ctrl_htim.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
  HAL_TIM_PWM_Init(&ctrl_htim);

  sConfigOC.OCMode       = TIM_OCMODE_PWM1;
  sConfigOC.Pulse        = CTRL_DUTY_MIN;
  sConfigOC.OCPolarity   = TIM_OCPOLARITY_HIGH;
  sConfigOC.OCNPolarity  = TIM_OCNPOLARITY_HIGH;
  sConfigOC.OCFastMode   = TIM_OCFAST_DISABLE;
  sConfigOC.OCIdleState  = TIM_OCIDLESTATE_RESET;
  sConfigOC.OCNIdleState = TIM_OCNIDLESTATE_RESET;
  HAL_TIM_PWM_ConfigChannel(&ctrl_htim,&sConfigOC,TIM_CHANNEL_1);

  sBreak.OffStateRunMode  = TIM_OSSR_DISABLE;
  sBreak.OffStateIDLEMode = TIM_OSSI_ENABLE;
  sBreak.LockLevel        = TIM_LOCKLEVEL_OFF;
  sBreak.DeadTime         = CTRL_DEADTIME;              /* 死区计数值，10 → 约 139 ns */
  sBreak.BreakState       = TIM_BREAK_DISABLE;
  sBreak.BreakPolarity    = TIM_BREAKPOLARITY_HIGH;
  sBreak.AutomaticOutput  = TIM_AUTOMATICOUTPUT_DISABLE;
  HAL_TIMEx_ConfigBreakDeadTime(&ctrl_htim,&sBreak);

  /* CH4 占空比固定在 50%，其比较匹配点就是开关周期中点，用作 ADC 采样时刻 */
  /* CH4 用 PWM2：ADC 只在触发信号的上升沿启动转换，PWM2 下 OC4REF 在 CNT=CCR4
     * 处上升；CCR4 取 CCR1/2，采样点落在 PWM 高电平（上管导通）中点 */
  sConfigOC.OCMode = TIM_OCMODE_PWM2;
  sConfigOC.Pulse = CTRL_DUTY_MIN / 2;
  HAL_TIM_PWM_ConfigChannel(&ctrl_htim,&sConfigOC,TIM_CHANNEL_4);

  sMaster.MasterOutputTrigger = TIM_TRGO_OC4REF;        /* CH4 比较匹配产生 TRGO */

  sMaster.MasterSlaveMode     = TIM_MASTERSLAVEMODE_DISABLE;
  HAL_TIMEx_MasterConfigSynchronization(&ctrl_htim,&sMaster);

  HAL_TIM_Base_Start(&ctrl_htim);                       /* 只跑计数器，PWM 输出稍后开 */
}

/* 控制模块总初始化：上电调用一次
 * 先复位 ADC1 和 TIM1 外设，保证从干净状态开始，再依次初始化 PID、GPIO、ADC、TIM1 */
void CONTROL_Init(void)
{
  g_run = 0;
  g_fault = 0;
  g_ramp_mv = 0.0f;

  __HAL_RCC_ADC1_FORCE_RESET();
  __HAL_RCC_ADC1_RELEASE_RESET();
  __HAL_RCC_TIM1_FORCE_RESET();
  __HAL_RCC_TIM1_RELEASE_RESET();

  PID_INT();
  CTRL_GPIO_Init();
  CTRL_ADC1_Init();
  CTRL_TIM1_Init();
}

/* 启动输出：清 PID 历史、把占空比压到最小值，再同时打开 CH1 和 CH1N
 * 软启动由中断里的 g_ramp_mv 逐步抬升目标值完成，这里不做延时 */
void CONTROL_Start(void)
{
  if (g_fault) return;
  g_ramp_mv = 0.0f;
  PID_INT();
  g_ccr_cmd = CTRL_DUTY_MIN;
  ccr_cur   = CTRL_DUTY_MIN;
  TIM1->CCR1 = CTRL_DUTY_MIN;
  HAL_TIM_PWM_Start(&ctrl_htim,TIM_CHANNEL_1);
  HAL_TIMEx_PWMN_Start(&ctrl_htim,TIM_CHANNEL_1);
  g_run = 1;
}

/* 停止输出：先把 CCR1 拉回最小值，再关 CH1 和 CH1N
 * 最后重新使能计数器，让 ADC 触发链继续工作，便于停机时仍能观测各路电压 */
void CONTROL_Stop(void)
{
  g_run = 0;
  TIM1->CCR1 = CTRL_DUTY_MIN;
  HAL_TIMEx_PWMN_Stop(&ctrl_htim,TIM_CHANNEL_1);
  HAL_TIM_PWM_Stop(&ctrl_htim,TIM_CHANNEL_1);
  __HAL_TIM_ENABLE(&ctrl_htim);
}

/* 设定目标电压：与原工程一致，直接写入，不在底层做限幅
 * 限幅属于人机层的职责，驱动层保持透明，便于调试时观察真实响应 */
void CONTROL_SetTarget_mV(uint32_t mv)
{
  g_target_mv = mv;
}

/* 以下为状态读取接口，供主循环、按键处理和调试上传使用
 * 全部只读全局变量，不做运算，可在任意上下文调用 */
uint32_t CONTROL_GetTarget_mV(void) { return g_target_mv; }
uint32_t CONTROL_GetVin_mV(void)    { return g_ctrl_vin_mv; }
uint32_t CONTROL_GetVout_mV(void)   { return g_ctrl_vout_mv; }
uint32_t CONTROL_GetNowVout_mV(void){ return g_now_vout_mv; }
uint32_t CONTROL_GetNowIout_mA(void){ return g_now_iout_ma; }
uint32_t CONTROL_GetIout_mA(void)   { return g_ctrl_iout_ma; }
uint32_t CONTROL_GetIpeak_mA(void)  { return g_ctrl_ipeak_ma; }
uint32_t CONTROL_GetIsrCnt(void)    { return g_isr_cnt; }
float    CONTROL_GetDuty(void)      { return g_ctrl_duty; }
uint8_t  CONTROL_IsRunning(void)    { return g_run; }
uint8_t  CONTROL_IsFault(void)      { return g_fault; }
void     CONTROL_ClearFault(void)   { g_fault = 0; }

uint16_t CONTROL_GetRawADC(uint8_t ch)
{
  if (ch > 3) return 0;
  return ADC_RESULT[ch];
}

/* ADC1_2 中断服务函数：整个控制环的核心，25 kHz 进一次
 * 执行顺序：读 4 路注入结果 → 四点滑动平均 → 每 4 次做一次工程量换算与滤波
 *          → 输入/输出/过流保护判断 → 软启动斜坡 → PID 计算 → 更新 CCR1/CCR4
 * 注意：本函数运行时间必须远小于 40 us，内部不使用任何阻塞调用 */
void ADC1_2_IRQHandler(void)
{
  uint32_t vout_mv, vin_mv, iout_ma, ipeak_ma;
  static uint16_t h[4][4];                 /* 每路最近 4 个原始采样 */

  /* 只处理注入组转换完成，其他中断源直接返回 */
  if (__HAL_ADC_GET_FLAG(&ctrl_hadc, ADC_FLAG_JEOC) == RESET) return;
  __HAL_ADC_CLEAR_FLAG(&ctrl_hadc, ADC_FLAG_JEOC);
  g_isr_cnt++;

  /* 按 Rank 读出 4 路原始码：0=VOUT 1=IOUT 2=VIN 3=I_PEAK */
  ADC_RESULT[0] = HAL_ADCEx_InjectedGetValue(&ctrl_hadc,ADC_INJECTED_RANK_1);
  ADC_RESULT[1] = HAL_ADCEx_InjectedGetValue(&ctrl_hadc,ADC_INJECTED_RANK_2);
  ADC_RESULT[2] = HAL_ADCEx_InjectedGetValue(&ctrl_hadc,ADC_INJECTED_RANK_3);
  ADC_RESULT[3] = HAL_ADCEx_InjectedGetValue(&ctrl_hadc,ADC_INJECTED_RANK_4);

  /* 100 kHz 中断里只保存原始值，4 点平均放到 25 kHz 控制段，
   * 缩短高频中断执行时间，避免 ADC 触发被漏掉 */
  {
    uint8_t ch;
    for (ch = 0; ch < 4; ch++)
    {
      h[ch][3] = h[ch][2];
      h[ch][2] = h[ch][1];
      h[ch][1] = h[ch][0];
      h[ch][0] = ADC_RESULT[ch];
    }
  }

  /* 分频：100 kHz 触发、25 kHz 执行 PID，减轻 CPU 负担 */
  {
    static uint8_t dec = 0;
    if (++dec < 4) return;
    dec = 0;
  }

  /* 25 kHz 控制段：最近 4 个原始值求平均（与原来的 4 点平均等价） */
  {
    uint8_t ch;
    for (ch = 0; ch < 4; ch++)
      ADC_RESULT[ch] = (uint16_t)((h[ch][0] + h[ch][1] + h[ch][2] + h[ch][3]) >> 2);
  }

  /* 原始码转工程量：先按 3.268 V 参考折算成 mV，再乘分压/放大系数
   * VOUT 为 16.368 倍分压，IOUT 为采样电阻放大，VIN 为 17.5 倍分压，I_PEAK 为 4.5 A/V */
  {
    uint32_t adc_mv;
    adc_mv = ((uint32_t)ADC_RESULT[0] * CTRL_VREF_MV) >> 12;
    vout_mv = adc_mv * 16368u / 1000u + CTRL_VOUT_OFFSET_MV;
    if (vout_mv < 200u) vout_mv = 0u;

    adc_mv = ((uint32_t)ADC_RESULT[2] * CTRL_VREF_MV) >> 12;
    vin_mv = adc_mv * 35 / 2;

    adc_mv = ((uint32_t)ADC_RESULT[1] * CTRL_VREF_MV) >> 12;
    iout_ma = adc_mv * (uint32_t)(CTRL_IOUT_SCALE * 10000000.0f) / 10000u;
    {
      int32_t t = (int32_t)iout_ma - (int32_t)CTRL_IOUT_OFFSET_MA;
      iout_ma = (t > 40) ? (uint32_t)t : 0u;
    }

    adc_mv = ((uint32_t)ADC_RESULT[3] * CTRL_VREF_MV) >> 12;
    ipeak_ma = adc_mv * (uint32_t)(CTRL_IPEAK_SCALE * 10.0f) / 10u;
  }

  /* 本周期瞬时值：显示直接用它，不做低通，读数与万用表更接近 */
  g_now_vout_mv = vout_mv;
  g_now_iout_ma = iout_ma;

  /* 历史采样：25 kHz 控制周期里每 100 次存一条，即 250 Hz（每 400 个 JEOC） */
  {
    static uint16_t dec_log = 0;
    if (++dec_log >= CTRL_LOG_DECIM)
    {
      dec_log = 0;
      CTRL_LogPush((uint16_t)vin_mv,  (uint16_t)vout_mv,
                   (uint16_t)iout_ma, (uint16_t)ipeak_ma);
    }
  }

  /* 一阶低通（右移 4 位 ≈ 1/16 系数），让上传和显示的数据更平稳 */
  g_ctrl_vout_mv = (uint32_t)((int32_t)g_ctrl_vout_mv + (((int32_t)vout_mv - (int32_t)g_ctrl_vout_mv) >> 4));
  g_ctrl_vin_mv  = (uint32_t)((int32_t)g_ctrl_vin_mv  + (((int32_t)vin_mv  - (int32_t)g_ctrl_vin_mv)  >> 4));
  g_ctrl_iout_ma = (uint32_t)((int32_t)g_ctrl_iout_ma + (((int32_t)iout_ma - (int32_t)g_ctrl_iout_ma) >> 4));
  g_ctrl_ipeak_ma= (uint32_t)((int32_t)g_ctrl_ipeak_ma+ (((int32_t)ipeak_ma- (int32_t)g_ctrl_ipeak_ma)>> 4));

  /* 输入电压窗口判断：超范围立即置故障，回到范围内自动恢复 */
  if (vin_mv > CTRL_VIN_MAX_MV || vin_mv < CTRL_VIN_MIN_MV) g_fault = 2;
  else if (g_fault == 2) g_fault = 0;

  if (!g_run) return;                                   /* 未启动只做采集，不跑保护环和 PID */

  /* 保护消抖：连续 10 次超限才认定故障，避免尖峰误触发
   * 1=输出过压  2=输入异常  3=输出过流 */
  {
    static uint8_t ov_cnt = 0, vin_cnt = 0, oc_cnt = 0;

    if (vout_mv > CTRL_OV_MV) { if (ov_cnt < CTRL_FLT_DBN) ov_cnt++; } else ov_cnt = 0;
    if (vin_mv > CTRL_VIN_MAX_MV || vin_mv < CTRL_VIN_MIN_MV) { if (vin_cnt < CTRL_FLT_DBN) vin_cnt++; } else vin_cnt = 0;
    if (iout_ma > CTRL_OC_MA) { if (oc_cnt < CTRL_FLT_DBN) oc_cnt++; } else oc_cnt = 0;

    if (ov_cnt >= CTRL_FLT_DBN)       { g_fault = 1; ov_cnt = 0; }
    else if (vin_cnt >= CTRL_FLT_DBN) { g_fault = 2; vin_cnt = 0; }
    else if (oc_cnt >= CTRL_FLT_DBN)  { g_fault = 3; oc_cnt = 0; }
  }

  /* 故障处理：先封波再退出，保证功率管处于安全状态 */
  if (g_fault)
  {
    TIM1->CCR1 = CTRL_DUTY_MIN;
    HAL_TIMEx_PWMN_Stop(&ctrl_htim,TIM_CHANNEL_1);
    HAL_TIM_PWM_Stop(&ctrl_htim,TIM_CHANNEL_1);
    __HAL_TIM_ENABLE(&ctrl_htim);
    g_run = 0;
    return;
  }

  /* 软启动：目标电压每次中断只抬高 5 mV，逐步逼近设定值，抑制启动冲击 */
  g_ramp_mv += (float)CTRL_SOFTSTEP_MV;
  if (g_ramp_mv > (float)g_target_mv) g_ramp_mv = (float)g_target_mv;

  /* 用当前输出电压和斜坡目标值计算新占空比，结果放在 g_ccr_cmd */
  PID_Incremental((uint16_t)vout_mv,(uint16_t)g_ramp_mv);

  /* 占空比限速：每次中断 CCR 最多变 2 个计数，避免占空比跳变引起大电流冲击
   * 同时刷新 CCR4，让 ADC 触发点始终跟随占空比保持在导通中点 */
  {
    int32_t d = (int32_t)g_ccr_cmd - (int32_t)ccr_cur;
    if (d >  CTRL_CCR_SLEW) d =  CTRL_CCR_SLEW;
    if (d < -CTRL_CCR_SLEW) d = -CTRL_CCR_SLEW;
    ccr_cur = (uint16_t)((int32_t)ccr_cur + d);
    if (ccr_cur < g_ccr_min) g_ccr_min = ccr_cur;
    if (ccr_cur > g_ccr_max) g_ccr_max = ccr_cur;
    TIM1->CCR1 = ccr_cur;
    TIM1->CCR4 = ccr_cur >> 1;
  }
}
