#include "LED.h"

/* Includes ------------------------------------------------------------------*/
#include "stm32f1xx_hal.h"

/****************************************************************************************
  * @file    LED.c
  * @brief   三色 LED 驱动（F103C8T6 控制板）
  * @硬件：红=PB5(丝印LED3)  绿=PB6(丝印LED2)  黄=PB7(丝印LED1)
  *        阳极经 10k 电阻接 3V3，引脚输出低电平点亮
  * @说明：1) LED_Show(mask) 一次刷新三个灯，适合做心跳、闪烁等组合显示
  *        2) Red_ON / Green_ON / Yello_ON / RedGreen_ON / LED_OFF 都是它的封装
  *        3) 只写 BSRR 寄存器，不延时、不阻塞，可在主循环和中断中调用
*****************************************************************************************/

/* F103板实测：红=PB5(丝印LED3)  绿=PB6(丝印LED2)  黄=PB7(丝印LED1)，阳极经10k接3V3，低电平点亮 */
#define LED_RED_PIN    GPIO_PIN_5
#define LED_GREEN_PIN  GPIO_PIN_6
#define LED_YELLO_PIN  GPIO_PIN_7
#define LED_PORT       GPIOB

/* 按掩码刷新三个灯：bit0=红 bit1=绿 bit2=黄，某位为 1 表示该灯亮
 * 低电平点亮，所以亮灯写 RESET、灭灯写 SET，三行一起决定整组状态 */
void LED_Show(uint8_t mask)
{
	HAL_GPIO_WritePin(LED_PORT, LED_RED_PIN,
	                  (mask & LED_RED)    ? GPIO_PIN_RESET : GPIO_PIN_SET);
	HAL_GPIO_WritePin(LED_PORT, LED_GREEN_PIN,
	                  (mask & LED_GREEN)  ? GPIO_PIN_RESET : GPIO_PIN_SET);
	HAL_GPIO_WritePin(LED_PORT, LED_YELLO_PIN,
	                  (mask & LED_YELLOW) ? GPIO_PIN_RESET : GPIO_PIN_SET);
}

/* 三灯全灭 */
void LED_OFF(void)
{
	LED_Show(0);
}

/* 红灯亮，绿、黄灭 */
void Red_ON(void)
{
	LED_Show(LED_RED);
}

/* 绿灯亮，红、黄灭 */
void Green_ON(void)
{
	LED_Show(LED_GREEN);
}

/* 黄灯亮，红、绿灭 */
void Yello_ON(void)
{
	LED_Show(LED_YELLOW);
}

/* 红绿同时点亮（运行状态指示），黄灯灭 */
void RedGreen_ON(void)
{
	LED_Show(LED_RED | LED_GREEN);
}

/* LED引脚初始化：PB5(红) PB6(绿) PB7(黄) 推挽输出，默认全灭
 * 步骤：1) 打开 GPIOB 时钟  2) 填 GPIO_InitTypeDef  3) 调用 HAL_GPIO_Init
 *      4) 初始化末尾统一熄灭，避免上电瞬间状态不确定 */
void LED_Init(void)
{
	GPIO_InitTypeDef GPIO_InitStruct = {0};
	__HAL_RCC_GPIOB_CLK_ENABLE();                       /* 第1步：GPIOB 挂 APB2，必须先开时钟 */
	GPIO_InitStruct.Pin   = GPIO_PIN_5|GPIO_PIN_6|GPIO_PIN_7;  /* 第2步：一次配置三个引脚 */
	GPIO_InitStruct.Mode  = GPIO_MODE_OUTPUT_PP;        /* 推挽输出，可输出高、低两种电平 */
	GPIO_InitStruct.Pull  = GPIO_NOPULL;                /* 输出模式不用上下拉 */
	GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;        /* 驱动 LED 用低速即可，减小干扰 */
	HAL_GPIO_Init(GPIOB,&GPIO_InitStruct);              /* 第3步：写 CRL/CRH 寄存器 */
	LED_OFF();                                          /* 第4步：默认三灯全灭 */
}
