#include "bsp_led.h"
#include "stm32f1xx_hal.h"

/* PB3/PB4/PB5 的引脚模式由 BSP_GPIO_Init() 统一配置；
 * 本模块只负责输出电平：共阳极，低电平点亮。 */
static const uint16_t s_led_pin[BSP_LED_COUNT] = {
    (uint16_t)(1U << 3),   /* RUN   */
    (uint16_t)(1U << 4),   /* FAULT */
    (uint16_t)(1U << 5)    /* COMM  */
};

void BSP_LED_Init(void)
{
    BSP_LED_AllOff();
}

void BSP_LED_Set(BSP_LED_Id id, uint8_t on)
{
    if ((uint32_t)id >= (uint32_t)BSP_LED_COUNT) {
        return;
    }
    if (on != 0U) {
        GPIOB->BRR = (uint32_t)s_led_pin[id];   /* 低电平 -> 亮 */
    } else {
        GPIOB->BSRR = (uint32_t)s_led_pin[id];  /* 高电平 -> 灭 */
    }
}

void BSP_LED_Toggle(BSP_LED_Id id)
{
    if ((uint32_t)id >= (uint32_t)BSP_LED_COUNT) {
        return;
    }
    if ((GPIOB->ODR & (uint32_t)s_led_pin[id]) != 0U) {
        GPIOB->BRR = (uint32_t)s_led_pin[id];
    } else {
        GPIOB->BSRR = (uint32_t)s_led_pin[id];
    }
}

void BSP_LED_AllOff(void)
{
    GPIOB->BSRR = (uint32_t)((1U << 3) | (1U << 4) | (1U << 5));
}
