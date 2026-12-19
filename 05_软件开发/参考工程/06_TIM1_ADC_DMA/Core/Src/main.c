/* TIM1 实验：1 kHz 更新中断触发 ADC 采样，串口 DMA 上传
 * TIM1：PSC=719、ARR=99 -> 1 kHz 更新中断（APB2 72 MHz）
 * ADC ：PA3 单通道，1 ms 采一次；每 100 ms 上传一帧
 */
#include "main.h"
#include "DEBUG_UART.h"
#include <stdio.h>

ADC_HandleTypeDef hadc1;
TIM_HandleTypeDef htim1;

volatile uint32_t g_tick = 0;
volatile uint32_t g_adc  = 0;
volatile uint32_t g_mv   = 0;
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


static void MX_ADC1_Init(void)
{
  ADC_ChannelConfTypeDef sConfig = {0};

  hadc1.Instance                   = ADC1;
  hadc1.Init.ScanConvMode          = ADC_SCAN_DISABLE;
  hadc1.Init.ContinuousConvMode    = DISABLE;
  hadc1.Init.DiscontinuousConvMode = DISABLE;
  hadc1.Init.ExternalTrigConv      = ADC_SOFTWARE_START;
  hadc1.Init.DataAlign             = ADC_DATAALIGN_RIGHT;
  hadc1.Init.NbrOfConversion       = 1;
  if (HAL_ADC_Init(&hadc1) != HAL_OK) Error_Handler();

  sConfig.Channel      = ADC_CHANNEL_3;
  sConfig.Rank         = ADC_REGULAR_RANK_1;
  sConfig.SamplingTime = ADC_SAMPLETIME_55CYCLES_5;
  if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK) Error_Handler();
}

static void MX_TIM1_Init(void)
{
  /* TIM1 挂在 APB2；HAL_TIM_Base_Init 不会自动开时钟，必须手动使能 */
  __HAL_RCC_TIM1_CLK_ENABLE();

  /* APB2 = 72 MHz，72 MHz / 720 / 100 = 1 kHz */
  htim1.Instance               = TIM1;
  htim1.Init.Prescaler         = 719;
  htim1.Init.CounterMode       = TIM_COUNTERMODE_UP;
  htim1.Init.Period            = 99;
  htim1.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
  if (HAL_TIM_Base_Init(&htim1) != HAL_OK) Error_Handler();

  HAL_NVIC_SetPriority(TIM1_UP_IRQn, 3, 0);
  HAL_NVIC_EnableIRQ(TIM1_UP_IRQn);
  HAL_TIM_Base_Start_IT(&htim1);
}

void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
  if (htim->Instance == TIM1)
  {
    /* 1 ms 中断内启动一次 ADC，并轮询等待转换完成 */
    HAL_ADC_Start(&hadc1);
    if (HAL_ADC_PollForConversion(&hadc1, 2) == HAL_OK)
    {
      g_adc = HAL_ADC_GetValue(&hadc1);
      g_mv  = (uint32_t)(((uint64_t)g_adc * 3268U) >> 12);
    }
    HAL_ADC_Stop(&hadc1);

    g_tick++;
    /* 每 100 次中断（100 ms）置位上传标志，格式化放在主循环 */
    if ((g_tick % 100U) == 0U)     /* 每 100 ms 上传一次 */
      g_report = 1;
  }
}

void TIM1_UP_IRQHandler(void)
{
  HAL_TIM_IRQHandler(&htim1);
}

int main(void)
{
  char buf[80];
  int len;

  HAL_Init();
  SystemClock_Config();
  DEBUG_UART_Init();
  MX_ADC1_Init();
  HAL_ADCEx_Calibration_Start(&hadc1);
  MX_TIM1_Init();

  DEBUG_UART_SendString("TIM1 1kHz -> ADC -> UART DMA\r\n");

  while (1)
  {
    if (g_report)
    {
      g_report = 0;
      len = snprintf(buf, sizeof(buf), "T1:%lu CNT:%lu mV:%lu\r\n",
                     (unsigned long)g_tick, (unsigned long)g_adc,
                     (unsigned long)g_mv);
      if (len > 0)
        DEBUG_UART_SendDMA((uint8_t *)buf, (uint16_t)len);
    }
    HAL_Delay(1);
  }
}
