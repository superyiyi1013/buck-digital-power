/****************************************************************************************
  * @模块  数字BUCK电压闭环控制（F103C8T6移植版）
  *        算法部分与G474版逐行一致；硬件层重写：
  *        HRTIM(200kHz) -> TIM1互补PWM(100kHz,720级)
  *        ADC2规则+DMA -> ADC1注入组(TIM1_TRGO更新事件50kHz触发,JEOC中断跑控制环)
  *        ADC通道映射: PA3=VOUT_DETC PA1=IOUT_DETC PA2=VIN_DETC PA0=I_PEAK_DETC
*****************************************************************************************/

#include "CONTROL.h"

/*======================== 句柄（独立使用，不依赖CubeMX配置） ========================*/
static TIM_HandleTypeDef  ctrl_htim;
static ADC_HandleTypeDef  ctrl_hadc;

/*======================== ADC结果： [0]=Vout [1]=Iout [2]=Vin [3]=Ipeak ========================*/
static volatile uint16_t    ADC_RESULT[4] = {0};

/*======================== 环路状态 ========================*/
static volatile CONTROL_Mode g_mode    = CONTROL_MODE_PID;
static volatile uint8_t      g_run     = 0;     //1=闭环运行
static volatile uint8_t      g_fault   = 0;     //0正常 1过压 2输入异常 3过流
static volatile uint32_t     g_target_mv = 5000;//目标电压(mV)
static float                 g_ramp_mv   = 0.0f;//缓启动参考(mV)，float兼容小步进

volatile uint32_t g_ctrl_vin_mv  = 0;
volatile uint32_t g_ctrl_vout_mv = 0;
volatile uint32_t g_ctrl_iout_ma = 0;
volatile uint32_t g_ctrl_ipeak_ma = 0;
volatile float    g_ctrl_duty    = 0.0f;
volatile uint32_t g_isr_cnt = 0;      //ISR执行计数（诊断用）
volatile uint16_t g_ccr_cmd     = 0;
volatile uint16_t g_ccr_min     = 0xFFFF;   /* 运行中 CCR 的最小/最大值，*/
volatile uint16_t g_ccr_max     = 0;        /* 两者不等说明占空比在抖 */     //补偿器输出的CCR1目标值
static   uint16_t ccr_cur       = 0;     //当前实际CCR1（爬升限制后的值）

/*====================================================================================*/
/*  P1：增量式PID（原文照搬，仅把CCMRAM属性去掉）                                       */
/*====================================================================================*/
static volatile float Kp_V=0.0f, Ki_V=0.0f, Kd_V=0.0f;
static volatile float error1_V=0.0f, error2_V=0.0f, e1_V=0.0f, e2_V=0.0f;
static volatile float ERROR_Increase_V=0.0f;
static volatile float Duty_pid=0.0f;
static volatile uint16_t Pulse_width=0;

#define  PID_VOSC   3.3f

void PID_INT(void)     //PID初始化
{
	Kp_V=0.06f;            //比例系数(10uH/364uF:0.10在轻载相位裕度不足会啸叫)            //比例系数
	Ki_V=0.002f;           //积分系数（25kHz环）           //积分系数（Ts=20us换算：0.001*20/10）
	Kd_V=0.05f;            //微分系数（25kHz环）             //微分系数（Ts=20us换算：0.8*10/20）
	error1_V=0.0f;
	error2_V=0.0f;
	e1_V=0.0f;
	e2_V=0.0f;
	ERROR_Increase_V=0.0f;
	Duty_pid=0.0f;
}

/*---------------------------------------------------------------------------
 * 增量式PID电压环
 *   控制律: u(k)=u(k-1)+Kp*[e(k)-e(k-1)]+Ki*e(k)+Kd*[e(k)-2e(k-1)+e(k-2)]
 *   e(k)=设定-实测(V); 累积器ERROR_Increase_V自带积分, 限幅即抗积分饱和
 *   输出链: 等效锯齿波电压(0~3.3V) -> 占空比 -> g_ccr_cmd
 *           (只更新目标值, 由ISR统一做爬升限制后写TIM1->CCR1)
 *   参数: Kp=0.06 Ki=0.002 Kd=0.05 (25kHz环; 轻载啸叫先降Kp, 响应慢再提Ki)
 *---------------------------------------------------------------------------*/
void PID_Incremental(uint16_t Vout_actual,uint16_t Vset_target)     //增量型PID
{
	//计算电压PID环路
	error1_V=(Vset_target-Vout_actual)*0.001f;                       //当前误差
	e1_V=error1_V-error2_V;                                          //两次误差变化量
	/* 积分死区：误差很小时冻结累加器，避免占空比在相邻两个计数之间来回穿越 */
	if(error1_V > (CTRL_ALG_DB_MV*0.001f) || error1_V < -(CTRL_ALG_DB_MV*0.001f))
	{
		ERROR_Increase_V+=Kp_V*e1_V+Ki_V*error1_V+Kd_V*(e1_V-e2_V);
	}      //Kp*(ek-ek_1)+Ki*ek+Kd*(ek-2ek_1+ek_2)
	error2_V=error1_V;e2_V=e1_V;                                     //移位

	//限幅
	if(ERROR_Increase_V>=PID_VOSC)ERROR_Increase_V=3.036f;           //最大占空比约92%
	else if(ERROR_Increase_V<=0.06f)ERROR_Increase_V=0.066f;         //最小占空比约1.8%

	Duty_pid=ERROR_Increase_V*0.303030303f;                          //计算占空比
	g_ctrl_duty=Duty_pid;

	Pulse_width=(uint16_t)(Duty_pid*CTRL_PWM_PERIOD);
	/* 更新HRTIM1比较寄存器 */
	g_ccr_cmd = Pulse_width;              //只更新目标值，由ISR统一做爬升限制后写CCR1
}

/*====================================================================================*/
/*  P2：三极点三零点Type3补偿器（原文照搬，TimerB多相写去掉——新板单相同步BUCK只用TA1/TA2）*/
/*====================================================================================*/
static volatile float Vosc_t3;
static volatile float Xn,Xn_1,Xn_2,Xn_3;   //差分方程输入项：输出电压-参考电压
static volatile float Yn,Yn_1,Yn_2,Yn_3;   //差分方程输出项：补偿器输出
static volatile float Duty_t3;
static volatile uint16_t Pulse_with_type3p3z=100;

/* 差分方程系数：F103版上电即被type_3_tustin()按Ts=20us重算，此处初值无意义 */
static volatile float k1=-0.415017720023f;
static volatile float k2=0.37445855483f;
static volatile float k3=0.414919275447f;
static volatile float k4=-0.37455699940f;
static volatile float k5=1.113014372908f;
static volatile float k6=-0.039574719432f;
static volatile float k7=-0.073439653475f;

void type_3_int(void)
{
	Xn=0;  Xn_1=0;  Xn_2=0;  Xn_3=0;
	Yn=0;  Yn_1=0;  Yn_2=0;  Yn_3=0;
	Duty_t3=0.0f;
	Vosc_t3=3.0f;
	/* Y(n)=k1*X(n)+k2*X(n-1)+k3*X(n-2)+k4*X(n-3)+k5*Y(n-1)+k6*Y(n-2)+k7*Y(n-3) */
}

/*---------------------------------------------------------------------------
 * Type3补偿器(三极点两零点) 差分方程实现
 *   Y(n)=k1*X(n)+k2*X(n-1)+k3*X(n-2)+k4*X(n-3)+k5*Y(n-1)+k6*Y(n-2)+k7*Y(n-3)
 *   系数k1~k7由type_3_tustin()从模拟网络R1~C3经Tustin双线性变换算出;
 *   这一行代码等价于一整个运放Type3网络(Z1=R1//(R3串联C3), Z2=C1//(R2串联C2))
 *   注意误差方向: 实测-设定 —— 反相已含在k1~k4的负号里, 与PID方向相反
 *---------------------------------------------------------------------------*/
void type_3_cal(uint16_t vout_temp,uint16_t vout_temp_1)//TYPE3算法
{
	Xn=(float)(vout_temp-vout_temp_1)*0.001f;          //输出电压-参考电压
	/* 误差死区：偏差小于死区时冻结补偿器输出，避免占空比在相邻计数间抖动 */
	if(Xn > (CTRL_ALG_DB_MV*0.001f) || Xn < -(CTRL_ALG_DB_MV*0.001f))
	{
		Yn=k1*Xn+k2*Xn_1+k3*Xn_2+k4*Xn_3+k5*Yn_1+k6*Yn_2+k7*Yn_3;
	} //Type3补偿器差分方程

	if(Yn>=Vosc_t3){Yn=Vosc_t3-0.3f;}                  //最大占空比约90%
	else if(Yn<=0.05f){Yn=0.05f;}                      //最小占空比
	Duty_t3=Yn*0.333333333f;                           //Y(n)/Vosc
	g_ctrl_duty=Duty_t3;

	Xn_3=Xn_2;Xn_2=Xn_1;Xn_1=Xn;                       //移位
	Yn_3=Yn_2;Yn_2=Yn_1;Yn_1=Yn;

	Pulse_with_type3p3z=(uint16_t)(Duty_t3*CTRL_PWM_PERIOD);
	if(Pulse_with_type3p3z<=100)Pulse_with_type3p3z=100;

	g_ccr_cmd = Pulse_with_type3p3z;      //只更新目标值，由ISR统一做爬升限制
}

/* 由模拟Type3网络的R/C参数用Tustin双线性变换重算k1~k7（33RC/22RC两种模式用）
   mode=CONTROL_MODE_TYPE3_33RC -> 理论33uH/220uF设计参数
   mode=CONTROL_MODE_TYPE3_22RC -> 实际板子22uH/364uF设计参数
   与MATLAB c2d(...,'tustin')逐位等价，已数值验证 */
void type_3_tustin(CONTROL_Mode mode)
{
	double R1,R2,R3,C1,C2,C3,Ts;
	double a1,a2,a3,a4,a5,k0,b1,b2,b3,b4,b5;
	double Gain_adj;

	if(mode==CONTROL_MODE_TYPE3_33RC)  //33uH理论设计
	{
		R1=CTRL_T3RC_33_R1;  C1=CTRL_T3RC_33_C1;
		R2=CTRL_T3RC_33_R2;  C2=CTRL_T3RC_33_C2;
		R3=CTRL_T3RC_33_R3;  C3=CTRL_T3RC_33_C3;
		Gain_adj=CTRL_T3RC_33_GAIN_ADJ;
	}
	else                               //22uH实际板子
	{
		R1=CTRL_T3RC_22_R1;  C1=CTRL_T3RC_22_C1;
		R2=CTRL_T3RC_22_R2;  C2=CTRL_T3RC_22_C2;
		R3=CTRL_T3RC_22_R3;  C3=CTRL_T3RC_22_C3;
		Gain_adj=CTRL_T3RC_22_GAIN_ADJ;
	}

	Ts=CTRL_T3_TS;             //采样周期，必须等于环路周期(25kHz=40us)

	a1=R1*C1/Ts;
	a2=R1*C2/Ts;
	a3=R1*C3/Ts;
	a4=R2*C2/Ts;
	a5=R3*C3/Ts;

	b1=(a3*a4+a4*a5)*4;
	b2=(a4+a3+a5)*2;
	b3=(a1*a4+a1*a5+a2*a5)*4;
	b4=(a1*a4*a5)*8;
	b5=(a1+a2)*2;

	k0=(b5+b3+b4);
	k1=(float)((-1-b2-b1)/k0);
	k2=(float)((-3-b2+b1)/k0);
	k3=(float)((-3+b2+b1)/k0);
	k4=(float)((-1+b2-b1)/k0);
	k5=(float)(-(b5-b3-3*b4)/k0);
	k6=(float)(-(-b5-b3+3*b4)/k0);
	k7=(float)(-(-b5+b3-b4)/k0);

	k1=(float)(k1/Gain_adj);
	k2=(float)(k2/Gain_adj);
	k3=(float)(k3/Gain_adj);
	k4=(float)(k4/Gain_adj);
}

/* 按当前模式复位补偿器：PID / Type3(写死旧系数) / Type3_RC(按R,C现算) */

static void CTRL_ModeReset(void)
{
	if(g_mode==CONTROL_MODE_PID) { PID_INT(); return; }
	type_3_int();
	if(g_mode==CONTROL_MODE_TYPE3_33)         //MATLAB离线系数(33uH理论)
	{
		k1=CTRL_T3_33_K1; k2=CTRL_T3_33_K2; k3=CTRL_T3_33_K3; k4=CTRL_T3_33_K4;
		k5=CTRL_T3_33_K5; k6=CTRL_T3_33_K6; k7=CTRL_T3_33_K7;
	}
	else if(g_mode==CONTROL_MODE_TYPE3_22)    //MATLAB离线系数(22uH板子)
	{
		k1=CTRL_T3_22_K1; k2=CTRL_T3_22_K2; k3=CTRL_T3_22_K3; k4=CTRL_T3_22_K4;
		k5=CTRL_T3_22_K5; k6=CTRL_T3_22_K6; k7=CTRL_T3_22_K7;
	}
	else                                      //33RC/22RC：MCU按R/C现算
		type_3_tustin(g_mode);
}

/*====================================================================================*/
/*  硬件初始化                                                                          */
/*====================================================================================*/
static void CTRL_GPIO_Init(void)
{
	GPIO_InitTypeDef GPIO_Initure = {0};

	__HAL_RCC_GPIOA_CLK_ENABLE();
	__HAL_RCC_GPIOB_CLK_ENABLE();

	/* PA0(Ipeak) PA1(Iout) PA2(Vin) PA3(Vout) 模拟输入 */
	GPIO_Initure.Pin  = GPIO_PIN_0|GPIO_PIN_1|GPIO_PIN_2|GPIO_PIN_3;
	GPIO_Initure.Mode = GPIO_MODE_ANALOG;
	GPIO_Initure.Pull = GPIO_NOPULL;
	HAL_GPIO_Init(GPIOA,&GPIO_Initure);

	/* PA8=TIM1_CH1  PB13=TIM1_CH1N 复用推挽 */
	GPIO_Initure.Pin   = GPIO_PIN_8;
	GPIO_Initure.Mode  = GPIO_MODE_AF_PP;
	GPIO_Initure.Speed = GPIO_SPEED_FREQ_HIGH;
	HAL_GPIO_Init(GPIOA,&GPIO_Initure);
	GPIO_Initure.Pin = GPIO_PIN_13;
	HAL_GPIO_Init(GPIOB,&GPIO_Initure);
}

static void CTRL_ADC1_Init(void)
{
	ADC_InjectionConfTypeDef inj = {0};

	__HAL_RCC_ADC1_CLK_ENABLE();
	__HAL_RCC_ADC_CONFIG(RCC_ADCPCLK2_DIV6);      //ADCCLK=72/6=12MHz（上限14MHz）

	ctrl_hadc.Instance                   = ADC1;
	ctrl_hadc.Init.ScanConvMode          = ENABLE;
	ctrl_hadc.Init.ContinuousConvMode    = DISABLE;
	ctrl_hadc.Init.DiscontinuousConvMode = DISABLE;
	ctrl_hadc.Init.ExternalTrigConv      = ADC_SOFTWARE_START;   //规则组不用
	ctrl_hadc.Init.DataAlign             = ADC_DATAALIGN_RIGHT;
	ctrl_hadc.Init.NbrOfConversion       = 1;
	HAL_ADC_Init(&ctrl_hadc);

	/* 注入组4通道：TIM1_TRGO(更新事件50kHz)触发，4*2.2us≈8.7us转换完成产生JEOC */
	inj.InjectedNbrOfConversion       = 4;
	inj.InjectedSamplingTime          = ADC_SAMPLETIME_1CYCLE_5;   //100kHz触发下4路转换4.7us<10us周期
	inj.ExternalTrigInjecConv         = ADC_EXTERNALTRIGINJECCONV_T1_TRGO;
	inj.InjectedDiscontinuousConvMode = DISABLE;
	inj.AutoInjectedConv              = DISABLE;

	inj.InjectedChannel = ADC_CHANNEL_3;  inj.InjectedRank = ADC_INJECTED_RANK_1;  //PA3 Vout
	HAL_ADCEx_InjectedConfigChannel(&ctrl_hadc,&inj);
	inj.InjectedChannel = ADC_CHANNEL_1;  inj.InjectedRank = ADC_INJECTED_RANK_2;  //PA1 Iout
	HAL_ADCEx_InjectedConfigChannel(&ctrl_hadc,&inj);
	inj.InjectedChannel = ADC_CHANNEL_2;  inj.InjectedRank = ADC_INJECTED_RANK_3;  //PA2 Vin
	HAL_ADCEx_InjectedConfigChannel(&ctrl_hadc,&inj);
	inj.InjectedChannel = ADC_CHANNEL_0;  inj.InjectedRank = ADC_INJECTED_RANK_4;  //PA0 Ipeak
	HAL_ADCEx_InjectedConfigChannel(&ctrl_hadc,&inj);

	HAL_ADCEx_Calibration_Start(&ctrl_hadc);

	__HAL_ADC_ENABLE_IT(&ctrl_hadc, ADC_IT_JEOC);
	HAL_NVIC_SetPriority(ADC1_2_IRQn,1,0);        //控制环优先级全系统最高
	HAL_NVIC_EnableIRQ(ADC1_2_IRQn);
	HAL_ADCEx_InjectedStart_IT(&ctrl_hadc);       //开外部触发注入转换
}

static void CTRL_TIM1_Init(void)
{
	TIM_OC_InitTypeDef             sConfigOC = {0};
	TIM_BreakDeadTimeConfigTypeDef sBreak    = {0};
	TIM_MasterConfigTypeDef        sMaster   = {0};

	__HAL_RCC_TIM1_CLK_ENABLE();

	/* 72MHz/720=100kHz；重复计数1 -> 更新事件50kHz */
	ctrl_htim.Instance                 = TIM1;
	ctrl_htim.Init.Prescaler           = 0;
	ctrl_htim.Init.CounterMode         = TIM_COUNTERMODE_UP;
	ctrl_htim.Init.Period              = CTRL_PWM_PERIOD - 1;
	ctrl_htim.Init.ClockDivision       = TIM_CLOCKDIVISION_DIV1;
	ctrl_htim.Init.RepetitionCounter   = 0;    /* 100kHz PWM；采样100kHz，控制环25kHz(Ts=40us) */
	ctrl_htim.Init.AutoReloadPreload   = TIM_AUTORELOAD_PRELOAD_DISABLE;
	HAL_TIM_PWM_Init(&ctrl_htim);

	sConfigOC.OCMode       = TIM_OCMODE_PWM1;
	sConfigOC.Pulse        = CTRL_DUTY_MIN;
	sConfigOC.OCPolarity   = TIM_OCPOLARITY_HIGH;
	sConfigOC.OCNPolarity  = TIM_OCNPOLARITY_HIGH;
	sConfigOC.OCFastMode   = TIM_OCFAST_DISABLE;
	sConfigOC.OCIdleState  = TIM_OCIDLESTATE_RESET;
	sConfigOC.OCNIdleState = TIM_OCNIDLESTATE_RESET;
	HAL_TIM_PWM_ConfigChannel(&ctrl_htim,&sConfigOC,TIM_CHANNEL_1);

	/* 死区139ns；MOE关闭时输出强制空闲低电平（两管均关断） */
	sBreak.OffStateRunMode  = TIM_OSSR_DISABLE;
	sBreak.OffStateIDLEMode = TIM_OSSI_ENABLE;
	sBreak.LockLevel        = TIM_LOCKLEVEL_OFF;
	sBreak.DeadTime         = CTRL_DEADTIME;
	sBreak.BreakState       = TIM_BREAK_DISABLE;
	sBreak.BreakPolarity    = TIM_BREAKPOLARITY_HIGH;
	sBreak.AutomaticOutput  = TIM_AUTOMATICOUTPUT_DISABLE;
	HAL_TIMEx_ConfigBreakDeadTime(&ctrl_htim,&sBreak);

	/* CH4 用 PWM2 产生 OC4REF：ADC 只在触发信号的上升沿启动转换，PWM2 下上升沿
	  * 落在 CNT=CCR4；取 CCR4=CCR1/2（高电平中点），远离两个开关沿 */
	sConfigOC.OCMode = TIM_OCMODE_PWM2;
	sConfigOC.Pulse  = CTRL_DUTY_MIN / 2;
	HAL_TIM_PWM_ConfigChannel(&ctrl_htim,&sConfigOC,TIM_CHANNEL_4);   //只要OC4REF，不接引脚

	sMaster.MasterOutputTrigger = TIM_TRGO_OC4REF;
	sMaster.MasterSlaveMode     = TIM_MASTERSLAVEMODE_DISABLE;
	HAL_TIMEx_MasterConfigSynchronization(&ctrl_htim,&sMaster);

	HAL_TIM_Base_Start(&ctrl_htim);   //计数器运行；MOE未开，两路输出保持空闲低
}

/*====================================================================================*/
/*  对外接口                                                                            */
/*====================================================================================*/
void CONTROL_Init(CONTROL_Mode mode)
{
	g_mode  = mode;
	g_run   = 0;
	g_fault = 0;
	g_ramp_mv = 0;

	__HAL_RCC_ADC1_FORCE_RESET();
	__HAL_RCC_ADC1_RELEASE_RESET();
	__HAL_RCC_TIM1_FORCE_RESET();
	__HAL_RCC_TIM1_RELEASE_RESET();

	CTRL_ModeReset();

	CTRL_GPIO_Init();
	CTRL_ADC1_Init();
	CTRL_TIM1_Init();
}

void CONTROL_Start(void)
{
	if(g_fault) return;                       //有故障先CONTROL_ClearFault
	g_ramp_mv = 0.0f;                          //缓启动参考从零爬升
	CTRL_ModeReset();
	g_ccr_cmd = CTRL_DUTY_MIN;
	ccr_cur   = CTRL_DUTY_MIN;
	TIM1->CCR1 = CTRL_DUTY_MIN;
#if CTRL_ALG_EN
	HAL_TIM_PWM_Start(&ctrl_htim,TIM_CHANNEL_1);      //开MOE，上管
	HAL_TIMEx_PWMN_Start(&ctrl_htim,TIM_CHANNEL_1);   //下管互补
#endif
	g_run = 1;
}

void CONTROL_Stop(void)
{
	g_run = 0;
	TIM1->CCR1 = CTRL_DUTY_MIN;
	HAL_TIMEx_PWMN_Stop(&ctrl_htim,TIM_CHANNEL_1);
	HAL_TIM_PWM_Stop(&ctrl_htim,TIM_CHANNEL_1);       //MOE=0，输出空闲低
	__HAL_TIM_ENABLE(&ctrl_htim);                    //直接置CEN，绕过HAL状态机（Base_Start会因BUSY状态拒绝）
}

void CONTROL_SetMode(CONTROL_Mode mode)
{
	uint8_t was_run = g_run;
	if(was_run) CONTROL_Stop();               //切换算法先停环，防止状态突变
	g_mode = mode;
	CTRL_ModeReset();                         //三种模式统一50kHz，无需改重复计数
	if(was_run) CONTROL_Start();
}

CONTROL_Mode CONTROL_GetMode(void)
{
	return g_mode;
}

void CONTROL_SetTarget_mV(uint32_t mv)
{
	g_target_mv = mv;
}

uint32_t CONTROL_GetTarget_mV(void) { return g_target_mv;  }
uint32_t CONTROL_GetVin_mV(void)    { return g_ctrl_vin_mv;  }
uint32_t CONTROL_GetVout_mV(void)   { return g_ctrl_vout_mv; }
uint32_t CONTROL_GetIout_mA(void)   { return g_ctrl_iout_ma; }
uint32_t CONTROL_GetIpeak_mA(void)  { return g_ctrl_ipeak_ma; }

/* 读原始ADC计数值(0~4095)，校准时用：ch=0 Vout 1 Iout 2 Vin 3 Ipeak */
uint32_t CONTROL_GetIsrCnt(void)   { return g_isr_cnt; }
uint32_t CONTROL_GetTimCR1(void)   { return TIM1->CR1; }
uint32_t CONTROL_GetTimCNT(void)   { return TIM1->CNT; }
uint16_t CONTROL_GetRawADC(uint8_t ch)
{
	if(ch>3) return 0;
	return ADC_RESULT[ch];
}
float    CONTROL_GetDuty(void)      { return g_ctrl_duty;    }
uint8_t  CONTROL_IsRunning(void)    { return g_run;          }
uint8_t  CONTROL_IsFault(void)      { return g_fault;        }
void     CONTROL_ClearFault(void)   { g_fault = 0;           }

/*====================================================================================*/
/*  控制环中断：ADC注入组JEOC（TIM1更新事件50kHz触发），优先级最高                        */
/*  流程与G474版HRTIM1_TIMA_IRQHandler一致：滤波->换算->保护->缓启动->补偿器              */
/*====================================================================================*/
/*---------------------------------------------------------------------------
 * 控制环心跳: PWM关断中点触发ADC注入组, 每10us一次(100kHz采样)
 * 流程: 取数 -> 4点滑动平均 -> 4分频(补偿器25kHz) -> 整数标幺化
 *       -> 显示平滑 -> 输入自检 -> 保护消抖 -> 缓启动 -> PID/Type3 -> 爬升限写CCR1
 * 注意: F103无FPU, 本中断全程整数运算; 控制环用当前拍值(快), 显示用IIR平滑值(慢)
 *---------------------------------------------------------------------------*/
void ADC1_2_IRQHandler(void)
{
	uint32_t vout_mv, vin_mv, iout_ma, ipeak_ma;

	if(__HAL_ADC_GET_FLAG(&ctrl_hadc, ADC_FLAG_JEOC) == RESET)
		return;
	__HAL_ADC_CLEAR_FLAG(&ctrl_hadc, ADC_FLAG_JEOC);
	g_isr_cnt++;

	ADC_RESULT[0] = HAL_ADCEx_InjectedGetValue(&ctrl_hadc,ADC_INJECTED_RANK_1);  //Vout
	ADC_RESULT[1] = HAL_ADCEx_InjectedGetValue(&ctrl_hadc,ADC_INJECTED_RANK_2);  //Iout
	ADC_RESULT[2] = HAL_ADCEx_InjectedGetValue(&ctrl_hadc,ADC_INJECTED_RANK_3);  //Vin
	ADC_RESULT[3] = HAL_ADCEx_InjectedGetValue(&ctrl_hadc,ADC_INJECTED_RANK_4);  //Ipeak

	/* 100kHz开关/采样：每个PWM周期关断中点采样，4通道统一4点滑动平均 */
	{
		static uint16_t h[4][3] = {{0}};
		uint8_t ch;
		for(ch=0; ch<4; ch++){
			uint16_t v = ADC_RESULT[ch];
			ADC_RESULT[ch] = (uint16_t)((h[ch][0]+h[ch][1]+h[ch][2]+v)>>2);
			h[ch][0]=h[ch][1]; h[ch][1]=h[ch][2]; h[ch][2]=v;
		}
	}

	/* 控制部分每4个周期执行一次（等效25kHz环，Ts=40us），软浮点40us预算内可算完 */
	{
		static uint8_t dec=0;
		if(++dec < 4) return;
		dec=0;
	}

	/* 整数换算（F103无FPU，中断里禁用浮点）：与浮点版数学等价
	  * vout_mv = mVadc*17.5 - 266   vin_mv = mVadc*17.5
	  * iout_ma = mVadc*2.1053       ipeak  = mVadc*4.5       (mVadc=(cnt*3292)>>12) */
	{
		uint32_t adc_mv;
		adc_mv  = ((uint32_t)ADC_RESULT[0] * CTRL_VREF_MV) >> 12;
		vout_mv = adc_mv * 16368u / 1000u; //六点拟合倍率16.368（3~8V残差±5mV）
		vout_mv = vout_mv + 122u;
		if(vout_mv < 200u) vout_mv = 0u;   //零点死区：+122mV校正项在真实零压下会虚显示0.12V           //零点校正+122mV（六点拟合）
		adc_mv  = ((uint32_t)ADC_RESULT[2] * CTRL_VREF_MV) >> 12;
		vin_mv  = adc_mv * 35 / 2;
		adc_mv  = ((uint32_t)ADC_RESULT[1] * CTRL_VREF_MV) >> 12;
		iout_ma = adc_mv * (uint32_t)(CTRL_IOUT_SCALE*10000000.0f) / 10000u;  //编译期折叠
		{ int32_t t = (int32_t)iout_ma - (int32_t)CTRL_IOUT_OFFSET_MA;  //带符号运算，支持负偏移
		  iout_ma = (t > 40) ? (uint32_t)t : 0u; }  //零点死区40mA：运放失调残余，不影响0.1A以上精度
		adc_mv  = ((uint32_t)ADC_RESULT[3] * CTRL_VREF_MV) >> 12;
		ipeak_ma= adc_mv * (uint32_t)(CTRL_IPEAK_SCALE*10.0f) / 10u;          //编译期折叠
	}

	/* 显示/上传用高速平滑(25kHz下tau约0.64ms)；控制环用的是上面的局部变量，不受影响 */
	g_ctrl_vout_mv = (uint32_t)((int32_t)g_ctrl_vout_mv + (((int32_t)vout_mv  - (int32_t)g_ctrl_vout_mv) >> 4));
	g_ctrl_vin_mv  = (uint32_t)((int32_t)g_ctrl_vin_mv  + (((int32_t)vin_mv   - (int32_t)g_ctrl_vin_mv)  >> 4));
	g_ctrl_iout_ma = (uint32_t)((int32_t)g_ctrl_iout_ma + (((int32_t)iout_ma  - (int32_t)g_ctrl_iout_ma) >> 4));
	g_ctrl_ipeak_ma= (uint32_t)((int32_t)g_ctrl_ipeak_ma+ (((int32_t)ipeak_ma - (int32_t)g_ctrl_ipeak_ma)>> 4));

	/* 输入电压自检：停机/运行都检测，超范围置故障2(红灯)，恢复自动清除(回绿灯) */
	if(vin_mv > CTRL_VIN_MAX_MV || vin_mv < CTRL_VIN_MIN_MV) g_fault = 2;
	else if(g_fault == 2) g_fault = 0;

	if(!g_run) return;                     //未启动：只测量，不闭环


#if (CTRL_ALG_EN == 0)
	return;                                //逻辑联调阶段：保护与算法未接入
#elif (CTRL_ALG_EN == 2)
	return;                                //开环5%占空比测试：不闭环
#endif

	/*---------------- 保护（连续CTRL_FLT_DBN次超限才动作，抗开关噪声 ----------------*/
	{
		static uint8_t ov_cnt = 0, vin_cnt = 0, oc_cnt = 0;

		if(vout_mv > CTRL_OV_MV)               //输出过压
		{ if(ov_cnt < CTRL_FLT_DBN)  ov_cnt++;  }
		else ov_cnt = 0;

		if(vin_mv > CTRL_VIN_MAX_MV || vin_mv < CTRL_VIN_MIN_MV)  //输入异常
		{ if(vin_cnt < CTRL_FLT_DBN) vin_cnt++; }
		else vin_cnt = 0;

		if(iout_ma > CTRL_OC_MA)               //输出过流
		{ if(oc_cnt < CTRL_FLT_DBN)  oc_cnt++;  }
		else oc_cnt = 0;

		if(ov_cnt >= CTRL_FLT_DBN)       { g_fault = 1; ov_cnt  = 0; }
		else if(vin_cnt >= CTRL_FLT_DBN) { g_fault = 2; vin_cnt = 0; }
		else if(oc_cnt >= CTRL_FLT_DBN)  { g_fault = 3; oc_cnt  = 0; }
	}
	if(g_fault)
	{
		TIM1->CCR1 = CTRL_DUTY_MIN;
		HAL_TIMEx_PWMN_Stop(&ctrl_htim,TIM_CHANNEL_1);
		HAL_TIM_PWM_Stop(&ctrl_htim,TIM_CHANNEL_1);
		__HAL_TIM_ENABLE(&ctrl_htim);     //直接置CEN，绕过HAL状态机
		g_run = 0;
		return;
	}

	/*---------------- 缓启动：0.5V/ms（50kHz每周期+10mV） ----------------*/
	g_ramp_mv += (float)CTRL_SOFTSTEP_MV;
	if(g_ramp_mv > (float)g_target_mv) g_ramp_mv = (float)g_target_mv;

	/*---------------- 补偿器 ----------------*/
	if(g_mode==CONTROL_MODE_PID)
		PID_Incremental((uint16_t)vout_mv,(uint16_t)g_ramp_mv);
	else
		type_3_cal((uint16_t)vout_mv,(uint16_t)g_ramp_mv);   //四种Type3模式共用差分方程

	/* 占空比爬升限制：防启动/阶跃时占空比突变拉跨输入 */
	{
		int32_t d = (int32_t)g_ccr_cmd - (int32_t)ccr_cur;
		if(d >  CTRL_CCR_SLEW) d =  CTRL_CCR_SLEW;
		if(d < -CTRL_CCR_SLEW) d = -CTRL_CCR_SLEW;
		ccr_cur = (uint16_t)((int32_t)ccr_cur + d);
		if(ccr_cur < g_ccr_min) g_ccr_min = ccr_cur;
		if(ccr_cur > g_ccr_max) g_ccr_max = ccr_cur;
		TIM1->CCR1 = ccr_cur;
		TIM1->CCR4 = ccr_cur >> 1;   //采样点跟随占空比保持高电平中点
	}
}
