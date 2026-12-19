#ifndef __BSP_NTC_H
#define __BSP_NTC_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* NTC 测温通道（测试工程专用，独立于主固件 BSP_ADC）：
 *   3V3 -> R31(10k) -> NTC_DIV -> R32(1k) -> PA5(ADC2_IN5) -> C40(100nF) -> GND
 *   NTC1 = 100k @25C / B3950，从 NTC_DIV 到 GND。
 * ADC2 规则组单通道、软件触发、55.5 周期采样；不触碰 ADC1/TIM1。
 */
void     BSP_NTC_Init(void);
uint16_t BSP_NTC_ReadRaw(void);   /* 单次转换，返回 12 位码；超时返回 0xFFFF */

#ifdef __cplusplus
}
#endif

#endif /* __BSP_NTC_H */
