#ifndef __BSP_TICK_H
#define __BSP_TICK_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* TIM4 1 ms 更新中断：
 * - 每 1 ms 调用登记的 1 ms 回调（遥测组帧）；
 * - 累计 10 次产生原 10 ms 主循环节拍标志，BSP_Tick_Take() 语义不变；
 * - TICKLOSS 用 DWT->CYCCNT 周期差检测实际丢失的 1 ms 中断节拍数（如临界区/Flash 擦写阻塞）。 */
typedef void (*BSP_Tick_1msCallback_t)(void);

void     BSP_Tick_Init(void);
void     BSP_Tick_Set1msCallback(BSP_Tick_1msCallback_t cb);
uint8_t  BSP_Tick_Take(void);
uint32_t BSP_Tick_GetMs(void);
uint32_t BSP_Tick_GetTickLoss(void);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_TICK_H */
