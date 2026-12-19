/* TIM1 实验：100 kHz 互补 PWM，CH4 中点触发 ADC 注入组，DMA 上传
 * PWM：PA8/CH1 上管，PB13/CH1N 下管，CCR1=360（50%），死区约 139 ns
 * ADC：4 通道注入组，T1_TRGO 触发；每 1000 次 JEOC 上传一帧
 */
#include "main.h"
#include "DEBUG_UART.h"
#include <stdio.h>

ADC_HandleTypeDef hadc1;
TIM_HandleTypeDef htim1;

volatile uint16_t g_adc[4] = {0};
volatile uint8_t  g_report = 0;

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
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK) Error_Handler();

  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK
                              | RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV2;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;
  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_2) != HAL_OK) Error_Handler();

  PeriphClkInit.PeriphClockSelection = RCC_PERIPHCLK_ADC;
  PeriphClkInit.AdcClockSelection = RCC_ADCPCLK2_DIV6;
  if (HAL_RCCEx_PeriphCLKConfig(&PeriphClkInit) != HAL_OK) Error_Handler();
  HAL_RCC_EnableCSS();
}

static void MX_TIM1_Init(void)
{
  TIM_OC_InitTypeDef sConfigOC = {0};

  /* TIM1 挂在 APB2；HAL_TIM_PWM_Init 不会自动开时钟，必须手动使能 */
  __HAL_RCC_TIM1_CLK_ENABLE();
  TIM_BreakDeadTimeConfigTypeDef sBreak = {0};
  TIM_MasterConfigTypeDef sMaster = {0};

  /* 72 MHz / 720 = 100 kHz，720 级占空比 */
  htim1.Instance               = TIM1;
  htim1.Init.Prescaler         = 0;
  htim1.Init.CounterMode       = TIM_COUNTERMODE_UP;
  htim1.Init.Period            = 720 - 1;
  htim1.Init.ClockDivision     = TIM_CLOCKDIVISION_DIV1;
  htim1.Init.RepetitionCounter = 0;
  htim1.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
  if (HAL_TIM_PWM_Init(&htim1) != HAL_OK) Error_Handler();

  /* CH1：PWM1，50% 占空比；CH1N 由互补逻辑自动产生 */
  sConfigOC.OCMode       = TIM_OCMODE_PWM1;
  sConfigOC.Pulse        = 360;
  sConfigOC.OCPolarity   = TIM_OCPOLARITY_HIGH;
  sConfigOC.OCNPolarity  = TIM_OCNPOLARITY_HIGH;
  sConfigOC.OCFastMode   = TIM_OCFAST_DISABLE;
  sConfigOC.OCIdleState  = TIM_OCIDLESTATE_RESET;
  sConfigOC.OCNIdleState = TIM_OCNIDLESTATE_RESET;
  if (HAL_TIM_PWM_ConfigChannel(&htim1, &sConfigOC, TIM_CHANNEL_1) != HAL_OK) Error_Handler();

  sBreak.OffStateRunMode  = TIM_OSSR_DISABLE;
  sBreak.OffStateIDLEMode = TIM_OSSI_ENABLE;
  sBreak.LockLevel        = TIM_LOCKLEVEL_OFF;
  sBreak.DeadTime         = 10;          /* 10 × 13.9 ns ≈ 139 ns */
  sBreak.BreakState       = TIM_BREAK_DISABLE;
  sBreak.BreakPolarity    = TIM_BREAKPOLARITY_HIGH;
  sBreak.AutomaticOutput  = TIM_AUTOMATICOUTPUT_DISABLE;
  if (HAL_TIMEx_ConfigBreakDeadTime(&htim1, &sBreak) != HAL_OK) Error_Handler();

  /* CH4 只产生 OC4REF，作为 ADC 触发。
   * ADC 只在触发信号的“上升沿”启动转换：PWM1 时 OC4REF 在 CNT=0 上升（开关沿），
   * 改 PWM2 后 OC4REF 在 CNT=CCR4 上升。比较值取高电平中点 CCR1/2，
   * 采样点就落在上管导通的正中间。 */
  sConfigOC.OCMode = TIM_OCMODE_PWM2;
  sConfigOC.Pulse  = 360 / 2;              /* 本实验 CCR1=360（50%），高电平中点=180 */
  if (HAL_TIM_PWM_ConfigChannel(&htim1, &sConfigOC, TIM_CHANNEL_4) != HAL_OK) Error_Handler();

  /* TRGO 选 OC4REF，每次命中触发一次 ADC 注入组 */
  sMaster.MasterOutputTrigger = TIM_TRGO_OC4REF;
  sMaster.MasterSlaveMode     = TIM_MASTERSLAVEMODE_DISABLE;
  if (HAL_TIMEx_MasterConfigSynchronization(&htim1, &sMaster) != HAL_OK) Error_Handler();

  HAL_TIM_MspPostInit(&htim1);
}

static void MX_ADC1_Init(void)
{
  ADC_InjectionConfTypeDef inj = {0};

  hadc1.Instance                   = ADC1;
  hadc1.Init.ScanConvMode          = ENABLE;
  hadc1.Init.ContinuousConvMode    = DISABLE;
  hadc1.Init.DiscontinuousConvMode = DISABLE;
  hadc1.Init.ExternalTrigConv      = ADC_SOFTWARE_START;
  hadc1.Init.DataAlign             = ADC_DATAALIGN_RIGHT;
  hadc1.Init.NbrOfConversion       = 1;
  if (HAL_ADC_Init(&hadc1) != HAL_OK) Error_Handler();

  /* 注入组 4 通道：Rank1 Vout、Rank2 Iout、Rank3 Vin、Rank4 Ipeak */
  inj.InjectedNbrOfConversion       = 4;
  inj.InjectedSamplingTime          = ADC_SAMPLETIME_1CYCLE_5;
  inj.ExternalTrigInjecConv         = ADC_EXTERNALTRIGINJECCONV_T1_TRGO;
  inj.InjectedDiscontinuousConvMode = DISABLE;
  inj.AutoInjectedConv              = DISABLE;

  inj.InjectedChannel = ADC_CHANNEL_3; inj.InjectedRank = ADC_INJECTED_RANK_1;
  if (HAL_ADCEx_InjectedConfigChannel(&hadc1, &inj) != HAL_OK) Error_Handler();
  inj.InjectedChannel = ADC_CHANNEL_1; inj.InjectedRank = ADC_INJECTED_RANK_2;
  if (HAL_ADCEx_InjectedConfigChannel(&hadc1, &inj) != HAL_OK) Error_Handler();
  inj.InjectedChannel = ADC_CHANNEL_2; inj.InjectedRank = ADC_INJECTED_RANK_3;
  if (HAL_ADCEx_InjectedConfigChannel(&hadc1, &inj) != HAL_OK) Error_Handler();
  inj.InjectedChannel = ADC_CHANNEL_0; inj.InjectedRank = ADC_INJECTED_RANK_4;
  if (HAL_ADCEx_InjectedConfigChannel(&hadc1, &inj) != HAL_OK) Error_Handler();

  /* 校准后开 JEOC 中断，优先级 1，启动注入组 */
  HAL_ADCEx_Calibration_Start(&hadc1);
  __HAL_ADC_ENABLE_IT(&hadc1, ADC_IT_JEOC);
  HAL_NVIC_SetPriority(ADC1_2_IRQn, 1, 0);
  HAL_NVIC_EnableIRQ(ADC1_2_IRQn);
  HAL_ADCEx_InjectedStart_IT(&hadc1);
}

void ADC1_2_IRQHandler(void)
{
  static uint16_t dec = 0;

  /* JEOC：一次读出 4 个注入结果，按 Rank 顺序存放 */
  if (__HAL_ADC_GET_FLAG(&hadc1, ADC_FLAG_JEOC) == RESET) return;
  __HAL_ADC_CLEAR_FLAG(&hadc1, ADC_FLAG_JEOC);

  g_adc[0] = HAL_ADCEx_InjectedGetValue(&hadc1, ADC_INJECTED_RANK_1);
  g_adc[1] = HAL_ADCEx_InjectedGetValue(&hadc1, ADC_INJECTED_RANK_2);
  g_adc[2] = HAL_ADCEx_InjectedGetValue(&hadc1, ADC_INJECTED_RANK_3);
  g_adc[3] = HAL_ADCEx_InjectedGetValue(&hadc1, ADC_INJECTED_RANK_4);

  /* 100 kHz / 1000 = 100 Hz 上传，格式化放在主循环 */
  if (++dec >= 1000U)
  {
    dec = 0;
    g_report = 1;
  }
}

int main(void)
{
  char buf[80];
  int len;

  HAL_Init();
  SystemClock_Config();
  DEBUG_UART_Init();
  MX_TIM1_Init();
  MX_ADC1_Init();

  /* 先启动计数器，再开 MOE 和互补输出 */
  HAL_TIM_Base_Start(&htim1);
  HAL_TIM_PWM_Start(&htim1, TIM_CHANNEL_1);
  HAL_TIMEx_PWMN_Start(&htim1, TIM_CHANNEL_1);

  DEBUG_UART_SendString("TIM1 100kHz PWM, DT 139ns, ADC 4ch -> UART DMA\r\n");

  while (1)
  {
    if (g_report)
    {
      g_report = 0;
      len = snprintf(buf, sizeof(buf), "%u,%u,%u,%u\r\n",
                     g_adc[0], g_adc[1], g_adc[2], g_adc[3]);
      if (len > 0)
        DEBUG_UART_SendDMA((uint8_t *)buf, (uint16_t)len);
    }
    HAL_Delay(1);
  }
}

void Error_Handler(void)
{
  __disable_irq();
  while (1)
  {
  }
}
