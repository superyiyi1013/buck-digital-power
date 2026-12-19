/* EC11 双解码对照实验：同一组 A/B 相，硬件编码器与软件解码同时计数
 * 硬件：PA6 = TIM3_CH1 = EC11A，PA7 = TIM3_CH2 = EC11B
 * 硬件解码：TIM3 编码器模式（TI1&TI2），CNT 计数，每格 4 个计数
 * 软件解码：TIM4 1 kHz 中断采样 A/B 相，16 项正交表判方向（同 08 工程做法）
 * 输出：每 20 ms 一行 "HW:<计数>,<格数> SW:<脉冲>,<格数>"，115200 8N1
 */
#include "main.h"
#include "DEBUG_UART.h"
#include "LED.h"
#include <stdio.h>

static TIM_HandleTypeDef htim3;    /* 硬件编码器 */
static TIM_HandleTypeDef htim4;    /* 软件解码的采样时基 */

static volatile int16_t sw_pulse = 0;   /* 软件解码：正交脉冲累计 */
static volatile int16_t sw_det   = 0;   /* 软件解码：满 4 个脉冲为一格 */

void SystemClock_Config(void);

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

/* ---------------- 硬件解码：TIM3 编码器模式 ---------------- */
static void MX_TIM3_Encoder_Init(void)
{
  GPIO_InitTypeDef       gpio = {0};
  TIM_Encoder_InitTypeDef enc  = {0};

  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_TIM3_CLK_ENABLE();               /* TIM3 在 APB1 */

  gpio.Pin   = GPIO_PIN_6 | GPIO_PIN_7;
  gpio.Mode  = GPIO_MODE_INPUT;              /* 编码器输入 */
  gpio.Pull  = GPIO_PULLUP;                  /* 与板上 10k 并联 */
  HAL_GPIO_Init(GPIOA, &gpio);

  htim3.Instance               = TIM3;
  htim3.Init.Prescaler         = 0;          /* 边沿直接计数 */
  htim3.Init.CounterMode       = TIM_COUNTERMODE_UP;
  htim3.Init.Period            = 0xFFFF;     /* 满量程，靠有符号差分处理回绕 */
  htim3.Init.ClockDivision     = TIM_CLOCKDIVISION_DIV1;
  htim3.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;

  enc.EncoderMode  = TIM_ENCODERMODE_TI12;   /* A、B 两相都计数：每格 4 个计数 */
  enc.IC1Polarity  = TIM_ICPOLARITY_RISING;
  enc.IC1Selection = TIM_ICSELECTION_DIRECTTI;
  enc.IC1Prescaler = TIM_ICPSC_DIV1;
  enc.IC1Filter    = 4;
  enc.IC2Polarity  = TIM_ICPOLARITY_RISING;
  enc.IC2Selection = TIM_ICSELECTION_DIRECTTI;
  enc.IC2Prescaler = TIM_ICPSC_DIV1;
  enc.IC2Filter    = 4;

  if (HAL_TIM_Encoder_Init(&htim3, &enc) != HAL_OK) Error_Handler();

  __HAL_TIM_SET_COUNTER(&htim3, 0);
  HAL_TIM_Encoder_Start(&htim3, TIM_CHANNEL_ALL);   /* 必须 Encoder_Start */
}

/* ---------------- 软件解码：TIM4 1 kHz 采样 A/B 相 ---------------- */
static const int8_t qdec_tab[16] = {
   0, -1,  1,  0,
   1,  0,  0, -1,
  -1,  0,  0,  1,
   0,  1, -1,  0
};

static void MX_TIM4_Init(void)
{
  __HAL_RCC_TIM4_CLK_ENABLE();

  htim4.Instance               = TIM4;
  htim4.Init.Prescaler         = 719;        /* 72 MHz / 720 = 100 kHz */
  htim4.Init.CounterMode       = TIM_COUNTERMODE_UP;
  htim4.Init.Period            = 99;         /* 100 kHz / 100 = 1 kHz */
  htim4.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
  HAL_TIM_Base_Init(&htim4);

  HAL_NVIC_SetPriority(TIM4_IRQn, 3, 0);
  HAL_NVIC_EnableIRQ(TIM4_IRQn);
  HAL_TIM_Base_Start_IT(&htim4);
}

void TIM4_IRQHandler(void)
{
  HAL_TIM_IRQHandler(&htim4);
}

void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
  static uint8_t old_ab = 3;

  if (htim->Instance == TIM4)
  {
    uint8_t a = (HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_6) == GPIO_PIN_SET) ? 1 : 0;
    uint8_t b = (HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_7) == GPIO_PIN_SET) ? 1 : 0;
    uint8_t new_ab = (uint8_t)((a << 1) | b);

    sw_pulse += qdec_tab[(old_ab << 2) | new_ab];
    old_ab = new_ab;

    if (sw_pulse >= 4)       { sw_pulse -= 4; sw_det++; }
    else if (sw_pulse <= -4) { sw_pulse += 4; sw_det--; }
  }
}

int main(void)
{
  int16_t  hw_cnt, hw_det, last_hw_det = 0;
  int16_t  s_pulse, s_det;
  uint32_t t0;

  HAL_Init();
  SystemClock_Config();
  LED_Init();
  DEBUG_UART_Init();
  MX_TIM3_Encoder_Init();
  MX_TIM4_Init();

  DEBUG_UART_SendString("EC11 dual decode: PA6=A PA7=B\r\n");
  DEBUG_UART_SendString("HW=cnt,det  SW=pulse,det\r\n");

  t0 = HAL_GetTick();
  while (1)
  {
    if ((HAL_GetTick() - t0) >= 20U)
    {
      t0 = HAL_GetTick();

      hw_cnt = (int16_t)__HAL_TIM_GET_COUNTER(&htim3);
      hw_det = (int16_t)(hw_cnt / 4);

      __disable_irq();
      s_pulse = sw_pulse;
      s_det   = sw_det;
      __enable_irq();

      printf("HW:%d,%d SW:%d,%d\r\n", (int)hw_cnt, (int)hw_det, (int)s_pulse, (int)s_det);

      if (hw_det != last_hw_det)     /* 硬件解码转一格，红灯翻转一次 */
      {
        last_hw_det = hw_det;
        if (hw_det & 1) Red_ON(); else LED_OFF();
      }
    }
  }
}

void Error_Handler(void)
{
  __disable_irq();
  while (1)
  {
  }
}
