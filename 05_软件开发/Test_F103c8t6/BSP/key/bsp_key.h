#ifndef __BSP_KEY_H
#define __BSP_KEY_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 4 键输入：KEY_1=PC13、KEY_2=PC14、KEY_3=PC15、KEY_4=PA2
 * 上拉输入，按下为低电平；消抖与事件在 Service/button 中处理。
 */
#define BSP_KEY_COUNT 4u

void    BSP_Key_Init(void);
uint8_t BSP_Key_GetLevel(uint8_t idx);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_KEY_H */
