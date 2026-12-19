#include "bsp_tick.h"
#include "tim.h"
#include "stm32f1xx_hal.h"

static volatile uint8_t  s_tick_pending;
static volatile uint32_t s_tick_count;

void BSP_Tick_Init(void)
{
    s_tick_pending = 0U;
    s_tick_count = 0U;
    (void)HAL_TIM_Base_Start_IT(&htim4);
}

uint8_t BSP_Tick_Take(void)
{
    if (s_tick_pending == 0U) {
        return 0U;
    }
    s_tick_pending = 0U;
    return 1U;
}

uint32_t BSP_Tick_GetMs(void)
{
    return HAL_GetTick();
}

uint32_t BSP_Tick_GetCount(void)
{
    return s_tick_count;
}

/* HAL 弱回调：本工程只有 TIM4 用作 10 ms 主循环节拍 */
void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
    if (htim->Instance == TIM4) {
        s_tick_count++;
        s_tick_pending = 1U;
    }
}
