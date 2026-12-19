/* UART 实验：用红灯观察阻塞发送与 DMA 发送的 CPU 占用差异
 * 发送 2000 字节，115200 8N1，理论约 174 ms
 * 阻塞：红灯亮 300 ms 指示阶段，发送时灭约 174 ms，发完再亮
 * DMA ：绿灯亮 300 ms 指示阶段，启动后立即亮，DMA 继续发送
 */
#include "main.h"
#include "DEBUG_UART.h"
#include "LED.h"
#include <stdio.h>
#include <string.h>

#define DEMO_LEN   2000

static uint8_t demo_buf[DEMO_LEN + 1];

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

void Error_Handler(void)
{
  __disable_irq();
  while (1)
  {
  }
}

int main(void)
{
  uint16_t i;

  HAL_Init();
  SystemClock_Config();
  LED_Init();
  DEBUG_UART_Init();

  for (i = 0; i < DEMO_LEN; i++)
    demo_buf[i] = (uint8_t)('0' + (i % 10));
  demo_buf[DEMO_LEN - 2] = '\r';
  demo_buf[DEMO_LEN - 1] = '\n';
  demo_buf[DEMO_LEN] = 0;

  DEBUG_UART_SendString("UART LED demo: red=blocking, green=DMA\r\n");
  LED_OFF();

  while (1)
  {
    /* 阻塞发送：红灯指示。发送时灭，发完亮；灭约 174 ms */
    Red_ON();
    HAL_Delay(300);
    LED_OFF();
    DEBUG_UART_SendString((char *)demo_buf);   /* 阻塞等待整包发完 */
    Red_ON();
    HAL_Delay(1000);

    /* DMA 发送：绿灯指示。启动后立即返回，绿灯几乎不灭 */
    Green_ON();
    HAL_Delay(300);
    LED_OFF();
    DEBUG_UART_SendDMA(demo_buf, DEMO_LEN);    /* 启动 DMA 后立即返回 */
    Green_ON();
    HAL_Delay(1000);
  }
}
