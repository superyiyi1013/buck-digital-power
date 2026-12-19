#ifndef __BSP_PWM_H
#define __BSP_PWM_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* TIM1 边沿对齐 200 kHz 互补 PWM（PA8=CH1 / PB13=CH1N）
 * - 72 MHz / (PSC=0, ARR=359) = 200 kHz
 * - 死区 DTG=0x0E，约 194 ns（tDTS=13.9 ns）
 * - BKIN=PB12，高有效，BKE=1，BKP=1；F1 无 BKIN 数字滤波
 * - MOE 默认关闭；BSP_PWM_SafeOff() 为唯一安全关断入口
 */
#define BSP_PWM_ARR          359U

void    BSP_PWM_Init(void);
void    BSP_PWM_SetDuty(uint16_t ccr);
void    BSP_PWM_Enable(void);
void    BSP_PWM_SafeOff(void);
uint8_t BSP_PWM_IsBreakActive(void);
void    BSP_PWM_ClearBreak(void);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_PWM_H */
