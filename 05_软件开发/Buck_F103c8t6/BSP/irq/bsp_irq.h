#ifndef __BSP_IRQ_H
#define __BSP_IRQ_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* NVIC 抢占优先级统一配置（覆盖 CubeMX 生成代码的默认值）：
 * ADC 20 kHz 快环最高，其余降低优先级以减少 ISR 被延迟；
 * 在 App_Init 早期调用，覆盖 CubeMX 默认值。 */
void BSP_IRQ_Init(void);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_IRQ_H */
