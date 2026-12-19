/* OLED 实验：软件模拟 I2C 驱动 SH1106（1.3 寸 128x64）
 * 硬件：PB8 = SDA，PB9 = SCL，开漏输出 + 板载 10k 上拉，从机地址 0x78
 * 演示：初始化、写字符串、写数字、定宽电压/电流格式、清行
 */
#include "main.h"
#include "LED.h"
#include "OLED.h"

void SystemClock_Config(void);

void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};
  RCC_PeriphCLKInitTypeDef PeriphClkInit = {0};

  /* HSE 8 MHz，PLL 九倍频到 72 MHz */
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

int main(void)
{
  uint32_t cnt = 0;
  uint32_t vout_mv, iout_ma;

  HAL_Init();
  SystemClock_Config();
  LED_Init();                 /* PB5/PB6/PB7，低电平点亮 */
  OLED_Init();                /* 引脚、初始化序列、清屏、开显示 */

  /* 静态界面：x 为像素列，page 为页（0~7），每页 8 像素高 */
  OLED_ShowString(0, 0, "Nanyang Inst. Tech");
  OLED_ShowString(0, 1, "OLED  SH1106 128x64");
  OLED_ShowString(0, 2, "Soft I2C  PB8/PB9");
  OLED_ShowString(0, 3, "--------------------");
  OLED_ShowString(0, 4, "CNT :");
  OLED_ShowString(0, 5, "Vout:");
  OLED_ShowString(0, 6, "Iout:");

  while (1)
  {
    /* 演示用：模拟采集值缓慢变化，电压 3.00~12.00 V，电流 0.100~2.000 A
     * 实际工程里这两个值来自 ADC 换算，这里只为观察定宽刷新效果 */
    vout_mv = 3000u + (cnt % 91u) * 100u;
    iout_ma = 100u + ((cnt * 7u) % 20u) * 100u;

    /* 数字右对齐，定宽 5 位；定宽刷新可直接覆盖，不留残影 */
    OLED_ShowNum(36, 4, (int32_t)cnt, 5);

    /* 定宽格式：" 5.00V" / " 0.512A"，用来显示 ADC 换算结果 */
    OLED_ShowVoltage(36, 5, vout_mv);
    OLED_ShowCurrent(36, 6, iout_ma);

    /* 黄灯随计数翻转，用来确认主循环在跑 */
    if (cnt & 1) Red_ON(); else LED_OFF();

    cnt++;
    HAL_Delay(300);
  }
}

void Error_Handler(void)
{
  __disable_irq();
  while (1)
  {
  }
}
