#ifndef __BSP_TICK_H
#define __BSP_TICK_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* TIM4 10 ms 更新中断 -> 主循环节拍标志（100 Hz 任务用） */
void     BSP_Tick_Init(void);
uint8_t  BSP_Tick_Take(void);
uint32_t BSP_Tick_GetMs(void);
uint32_t BSP_Tick_GetCount(void);   /* 累计 10 ms 中断次数（MCU 节拍校验用） */

#ifdef __cplusplus
}
#endif

#endif /* __BSP_TICK_H */
