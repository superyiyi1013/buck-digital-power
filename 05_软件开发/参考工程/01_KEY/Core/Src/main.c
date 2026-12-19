/* KEY 实验：仅使用 SW2(PB0) 与 SW3(PA5)，不使用 SW1/EC11 按键
 * KEY_BASIC_POLL=1：轮询，KEY_Scan 检测下降沿并 20 ms 消抖
 * KEY_BASIC_POLL=0：EXTI 双边沿，KEY_GetEvent 取短按事件
 * SW2 短按=红，SW3 短按=绿；SW2 长按=黄，SW3 长按=全灭（阈值 800 ms）
 * 轮询方式（KEY_BASIC_POLL=1）只演示短按，长按要靠中断记录时间戳
 */
#include "main.h"
#include "LED.h"
#include "KEY.h"

#define KEY_BASIC_POLL   0    /* 1=轮询；0=EXTI 事件 */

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

int main(void)
{
#if !KEY_BASIC_POLL
  uint8_t evt;
#endif
  uint8_t state = 0;          /* 0=全灭 1=红 2=绿 */

  HAL_Init();
  SystemClock_Config();
  LED_Init();                 /* PB5/PB6/PB7 推挽输出 */
  KEY_Init();                 /* PB0/PA5 上拉输入 + EXTI */
  LED_OFF();

  while (1)
  {
#if KEY_BASIC_POLL
    /* 轮询：检测到按下后切换对应颜色 */
    if (KEY_Scan(KEY_SW2)) state = (state == 1) ? 0 : 1;
    if (KEY_Scan(KEY_SW3)) state = (state == 2) ? 0 : 2;
    HAL_Delay(5);
#else
    /* 中断：短按事件由 KEY.c 的 EXTI 回调判定 */
    evt = KEY_GetEvent(KEY_SW2);
    if (evt == KEY_EVT_SHORT)      state = (state == 1) ? 0 : 1;   /* 短按：红 */
    else if (evt == KEY_EVT_LONG)  state = (state == 3) ? 0 : 3;   /* 长按：黄 */
    evt = KEY_GetEvent(KEY_SW3);
    if (evt == KEY_EVT_SHORT)      state = (state == 2) ? 0 : 2;   /* 短按：绿 */
    else if (evt == KEY_EVT_LONG)  state = 0;                      /* 长按：全灭 */
    HAL_Delay(5);
#endif

    /* 状态映射：1=红，2=绿，3=黄，0=全灭 */
    if      (state == 1) Red_ON();
    else if (state == 2) Green_ON();
    else if (state == 3) Yello_ON();
    else                 LED_OFF();
  }
}

void Error_Handler(void)
{
  __disable_irq();
  while (1)
  {
  }
}
