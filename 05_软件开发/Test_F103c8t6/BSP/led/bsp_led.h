#ifndef __BSP_LED_H
#define __BSP_LED_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 共阳极 LED：3V3 -> LED -> R4/R5/R6 -> PB3/PB4/PB5
 * 低电平点亮，ODR=0 为亮、ODR=1 为灭（SW-05）。
 */
typedef enum {
    BSP_LED_RUN = 0,
    BSP_LED_FAULT,
    BSP_LED_COMM,
    BSP_LED_COUNT
} BSP_LED_Id;

void BSP_LED_Init(void);
void BSP_LED_Set(BSP_LED_Id id, uint8_t on);
void BSP_LED_Toggle(BSP_LED_Id id);
void BSP_LED_AllOff(void);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_LED_H */
