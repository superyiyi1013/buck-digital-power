#include "bsp_tick.h"
#include "tim.h"
#include "stm32f1xx_hal.h"

/* TIM4 1 ms 更新中断；DWT->CYCCNT 作为独立周期基准（72 MHz = 72000 cycle/ms），
 * 用于检测 1 ms 中断被延迟/合并（如关中断临界区、Flash 擦写）导致的 tick 丢失。 */
#define BSP_TICK_CYCLES_PER_MS   72000U
#define BSP_TICK_CYCLES_HALF_MS  (BSP_TICK_CYCLES_PER_MS / 2U)

static volatile uint8_t  s_tick_pending;
static volatile uint8_t  s_tick_div;
static volatile uint32_t s_tick_loss;
static volatile uint32_t s_last_cycle;
static BSP_Tick_1msCallback_t s_1ms_cb;

static void tick_cycle_init(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0U;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}

void BSP_Tick_Init(void)
{
    s_tick_pending = 0U;
    s_tick_div = 0U;
    s_tick_loss = 0U;
    tick_cycle_init();
    s_last_cycle = DWT->CYCCNT;
    (void)HAL_TIM_Base_Start_IT(&htim4);
}

void BSP_Tick_Set1msCallback(BSP_Tick_1msCallback_t cb)
{
    s_1ms_cb = cb;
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

uint32_t BSP_Tick_GetTickLoss(void)
{
    return s_tick_loss;
}

/* HAL 弱回调：本工程只有 TIM4 用作 1 ms 节拍 */
void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
    if (htim->Instance == TIM4) {
        uint32_t now_cycle = DWT->CYCCNT;
        uint32_t delta = now_cycle - s_last_cycle;
        uint32_t ticks;

        s_last_cycle = now_cycle;
        ticks = (delta + BSP_TICK_CYCLES_HALF_MS) / BSP_TICK_CYCLES_PER_MS;
        if (ticks > 1U) {
            s_tick_loss += (ticks - 1U);   /* 实际 1 ms 节拍丢失数 */
        }

        if (s_1ms_cb != 0) {
            s_1ms_cb();
        }
        s_tick_div++;
        if (s_tick_div >= 10U) {
            s_tick_div = 0U;
            s_tick_pending = 1U;
        }
    }
}
