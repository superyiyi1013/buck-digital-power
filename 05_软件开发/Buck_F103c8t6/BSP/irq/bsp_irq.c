#include "bsp_irq.h"
#include "stm32f1xx_hal.h"

/* ADC 20 kHz 快环最高，其余降低优先级以减少 ISR 被延迟；
 * 在 App_Init 早期调用，覆盖 CubeMX 默认值（各外设 Init 里仍为 0/1，
 * 本模块在 App_Init 开头统一重设，不改动 CubeMX 生成代码）。 */
void BSP_IRQ_Init(void)
{
    HAL_NVIC_SetPriority(DMA1_Channel1_IRQn, 0, 0);   /* ADC DMA 快环：最高 */
    HAL_NVIC_SetPriority(TIM4_IRQn, 1, 0);            /* 1 ms 遥测/10 ms 主循环节拍 */
    HAL_NVIC_SetPriority(DMA1_Channel4_IRQn, 1, 0);   /* USART1 TX DMA，低于 ADC */
    HAL_NVIC_SetPriority(USART1_IRQn, 1, 0);           /* 串口接收/发送 TC */
    HAL_NVIC_SetPriority(DMA1_Channel6_IRQn, 1, 0);   /* I2C TX DMA */
    HAL_NVIC_SetPriority(I2C1_EV_IRQn, 2, 0);          /* OLED I2C */
    HAL_NVIC_SetPriority(I2C1_ER_IRQn, 2, 0);          /* OLED I2C 错误 */
}
