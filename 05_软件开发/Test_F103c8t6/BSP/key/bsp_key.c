#include "bsp_key.h"
#include "stm32f1xx_hal.h"

void BSP_Key_Init(void)
{
    /* 引脚模式由 BSP_GPIO_Init() 统一配置，本函数保留为扩展点 */
}

uint8_t BSP_Key_GetLevel(uint8_t idx)
{
    GPIO_PinState state;

    switch (idx) {
    case 0U: state = HAL_GPIO_ReadPin(GPIOC, GPIO_PIN_13); break;
    case 1U: state = HAL_GPIO_ReadPin(GPIOC, GPIO_PIN_14); break;
    case 2U: state = HAL_GPIO_ReadPin(GPIOC, GPIO_PIN_15); break;
    case 3U: state = HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_2);  break;
    default: return 1U;
    }
    return (state == GPIO_PIN_RESET) ? 0U : 1U;
}
