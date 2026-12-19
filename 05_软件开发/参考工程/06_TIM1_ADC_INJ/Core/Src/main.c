/* TIM1 100 kHz 触发 ADC 注入组，JEOC 计数 100 次上传一帧
 * TIM1：PSC=0、ARR=719 -> 72 MHz/720 = 100 kHz，TRGO 选更新事件
 * ADC ：注入组 4 通道（VOUT/IOUT/VIN/IPEAK），采样 1.5 周期
 *       1 个通道 14 个 ADC 周期（1.17 us），4 个通道约 4.67 us，10 us 周期内转完
 * 上传：每 100 次 JEOC（1 ms）一帧 4 个通道，460800 8N1，约 21 kB/s
 * 对照：数据通路与最终工程 08_PID 相同，差在没有 PWM、没有 PID
 *
 * 上传节拍与波特率：
 *   INJ_UPLOAD_DECIM = 100 -> 1 kHz 帧率，约 21 kB/s，需 460800
 *   INJ_UPLOAD_DECIM = 400 -> 250 Hz 帧率，约 5 kB/s，115200 即可（与最终工程一致）
 */
#include "main.h"
#include "DEBUG_UART.h"
#include <stdio.h>

#define INJ_UPLOAD_DECIM   100U          /* 每 100 次 JEOC 上传一帧 */

ADC_HandleTypeDef hadc1;
TIM_HandleTypeDef htim1;

volatile uint16_t g_raw[4]   = {0};      /* 最近一次注入组的 4 个原始码 */
volatile uint16_t g_frame[4] = {0};      /* 每 100 次 JEOC 快照一帧 */
volatile uint32_t g_jeoc      = 0;       /* 注入组完成中断计数，满 100 归零 */
volatile uint32_t g_jeoc_total = 0;      /* 累计次数，调试器里看触发频率 */
volatile uint8_t  g_report    = 0;       /* 1 = 有一帧等待上传 */
volatile uint32_t g_drop      = 0;       /* 上一帧没发完又来的帧数，CPU 空转时观察 */

void SystemClock_Config(void);
static void MX_ADC1_Init(void);
static void MX_TIM1_Init(void);


void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};
  RCC_PeriphCLKInitTypeDef PeriphClkInit = {0};

  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_ON;
  RCC_OscInitStruct.HSEPredivValue = RCC_HSE_PREDIV_DIV1;
  RCC_OscInitStruct.HSIState = RCC_HSI_ON;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLMUL = RCC_PLL_MUL9;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK
                              | RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV2;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;
  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_2) != HAL_OK)
  {
    Error_Handler();
  }

  /* ADC 时钟 = PCLK2 / 6 = 12 MHz，转换时间按这个时钟算 */
  PeriphClkInit.PeriphClockSelection = RCC_PERIPHCLK_ADC;
  PeriphClkInit.AdcClockSelection = RCC_ADCPCLK2_DIV6;
  if (HAL_RCCEx_PeriphCLKConfig(&PeriphClkInit) != HAL_OK)
  {
    Error_Handler();
  }
  HAL_RCC_EnableCSS();
}

void Error_Handler(void)
{
  __disable_irq();
  while (1)
  {
  }
}


/* 注入组：4 个通道排成 Rank1~4，由 TIM1 的 TRGO 硬件触发
 * 与规则组相比，注入组一次触发可以转换多个通道，结果按 Rank 取，不经过 DMA */
static void MX_ADC1_Init(void)
{
  ADC_InjectionConfTypeDef inj = {0};

  hadc1.Instance                   = ADC1;
  hadc1.Init.ScanConvMode          = ENABLE;          /* 注入组多通道必须开扫描 */
  hadc1.Init.ContinuousConvMode    = DISABLE;
  hadc1.Init.DiscontinuousConvMode = DISABLE;
  hadc1.Init.ExternalTrigConv      = ADC_SOFTWARE_START;  /* 规则组不用，注入组另有触发源 */
  hadc1.Init.DataAlign             = ADC_DATAALIGN_RIGHT;
  hadc1.Init.NbrOfConversion       = 1;
  if (HAL_ADC_Init(&hadc1) != HAL_OK) Error_Handler();

  inj.InjectedNbrOfConversion       = 4;
  inj.InjectedSamplingTime          = ADC_SAMPLETIME_1CYCLE_5;   /* 1.5+12.5=14 周期/通道 */
  inj.ExternalTrigInjecConv         = ADC_EXTERNALTRIGINJECCONV_T1_TRGO;
  inj.InjectedDiscontinuousConvMode = DISABLE;
  inj.AutoInjectedConv              = DISABLE;

  /* Rank1=VOUT(PA3)  Rank2=IOUT(PA1)  Rank3=VIN(PA2)  Rank4=I_PEAK(PA0)
   * 顺序决定转换先后，读结果时要按同一顺序取 */
  inj.InjectedChannel = ADC_CHANNEL_3; inj.InjectedRank = ADC_INJECTED_RANK_1;
  if (HAL_ADCEx_InjectedConfigChannel(&hadc1, &inj) != HAL_OK) Error_Handler();
  inj.InjectedChannel = ADC_CHANNEL_1; inj.InjectedRank = ADC_INJECTED_RANK_2;
  if (HAL_ADCEx_InjectedConfigChannel(&hadc1, &inj) != HAL_OK) Error_Handler();
  inj.InjectedChannel = ADC_CHANNEL_2; inj.InjectedRank = ADC_INJECTED_RANK_3;
  if (HAL_ADCEx_InjectedConfigChannel(&hadc1, &inj) != HAL_OK) Error_Handler();
  inj.InjectedChannel = ADC_CHANNEL_0; inj.InjectedRank = ADC_INJECTED_RANK_4;
  if (HAL_ADCEx_InjectedConfigChannel(&hadc1, &inj) != HAL_OK) Error_Handler();

  HAL_ADCEx_Calibration_Start(&hadc1);

  __HAL_ADC_ENABLE_IT(&hadc1, ADC_IT_JEOC);            /* 注入组转换完成中断 */
  HAL_NVIC_SetPriority(ADC1_2_IRQn, 1, 0);             /* 最高，保证 100 kHz 不被拖慢 */
  HAL_NVIC_EnableIRQ(ADC1_2_IRQn);

  HAL_ADCEx_InjectedStart_IT(&hadc1);                  /* 启动注入组，等 TIM1 触发 */
}

static void MX_TIM1_Init(void)
{
  TIM_MasterConfigTypeDef sMasterConfig = {0};

  __HAL_RCC_TIM1_CLK_ENABLE();

  /* APB2 = 72 MHz；PSC=0、ARR=719 -> 72 MHz / 720 = 100 kHz */
  htim1.Instance               = TIM1;
  htim1.Init.Prescaler         = 0;
  htim1.Init.CounterMode       = TIM_COUNTERMODE_UP;
  htim1.Init.Period            = 719;
  htim1.Init.ClockDivision     = TIM_CLOCKDIVISION_DIV1;
  htim1.Init.RepetitionCounter = 0;
  htim1.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
  if (HAL_TIM_Base_Init(&htim1) != HAL_OK) Error_Handler();

  /* TRGO 选更新事件：每个计数周期产生一次，作为 ADC 注入组的触发源 */
  sMasterConfig.MasterOutputTrigger = TIM_TRGO_UPDATE;
  sMasterConfig.MasterSlaveMode     = TIM_MASTERSLAVEMODE_DISABLE;
  if (HAL_TIMEx_MasterConfigSynchronization(&htim1, &sMasterConfig) != HAL_OK) Error_Handler();

  HAL_TIM_Base_Start(&htim1);          /* 只计数、不用更新中断 */
}


/* 100 kHz 进一次：读 4 个 Rank，计数满 100 置上传标志
 * 中断里不做浮点、不做格式化，保持短小，否则 10 us 周期会被吃掉 */
void ADC1_2_IRQHandler(void)
{
  if (__HAL_ADC_GET_FLAG(&hadc1, ADC_FLAG_JEOC) == RESET) return;
  __HAL_ADC_CLEAR_FLAG(&hadc1, ADC_FLAG_JEOC);

  g_raw[0] = HAL_ADCEx_InjectedGetValue(&hadc1, ADC_INJECTED_RANK_1);   /* VOUT */
  g_raw[1] = HAL_ADCEx_InjectedGetValue(&hadc1, ADC_INJECTED_RANK_2);   /* IOUT */
  g_raw[2] = HAL_ADCEx_InjectedGetValue(&hadc1, ADC_INJECTED_RANK_3);   /* VIN  */
  g_raw[3] = HAL_ADCEx_InjectedGetValue(&hadc1, ADC_INJECTED_RANK_4);   /* IPEAK*/

  g_jeoc_total++;
  if (++g_jeoc >= INJ_UPLOAD_DECIM)
  {
    g_jeoc = 0;
    g_frame[0] = g_raw[0];
    g_frame[1] = g_raw[1];
    g_frame[2] = g_raw[2];
    g_frame[3] = g_raw[3];
    if (g_report) g_drop++;        /* 上一帧还没发完，记一次丢帧 */
    g_report = 1;
  }
}

int main(void)
{
  char buf[80];
  int len;
  uint16_t r[4];

  HAL_Init();
  SystemClock_Config();
  DEBUG_UART_Init();
  MX_ADC1_Init();
  MX_TIM1_Init();                     /* 定时器一起动，注入组就开始被触发 */

  DEBUG_UART_SendString("TIM1 TRGO 100kHz -> ADC INJ 4CH -> JEOC/100 -> UART DMA 460800\r\n");
  DEBUG_UART_SendString("VOUT,IOUT,VIN,IPEAK (mV)\r\n");

  while (1)
  {
    if (g_report)
    {
      g_report = 0;
      r[0] = g_frame[0]; r[1] = g_frame[1]; r[2] = g_frame[2]; r[3] = g_frame[3];

      /* 原始码换成 mV：3.268 V 参考、12 位，先乘后移避免溢出 */
      len = snprintf(buf, sizeof(buf), "%lu,%lu,%lu,%lu\r\n",
                     (unsigned long)(((uint32_t)r[0] * 3268U) >> 12),
                     (unsigned long)(((uint32_t)r[1] * 3268U) >> 12),
                     (unsigned long)(((uint32_t)r[2] * 3268U) >> 12),
                     (unsigned long)(((uint32_t)r[3] * 3268U) >> 12));
      if (len > 0 && DEBUG_UART_SendDMA((uint8_t *)buf, (uint16_t)len) == 0)
        g_drop++;                     /* 串口还在发上一帧，直接丢，不阻塞 */
    }
  }
}
