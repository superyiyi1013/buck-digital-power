#ifndef __KEY_H__
#define __KEY_H__

/* 01_KEY 实验：只使用 SW2(PB0) 和 SW3(PA5)，不使用 SW1/EC11 编码器 */
#include "stm32f1xx_hal.h"

#define KEY_SW2        0     /* PB0，板上丝印 SW2 */
#define KEY_SW3        1     /* PA5，板上丝印 SW3 */
#define KEY_COUNT      2     /* 实际使用的按键个数 */

#define KEY_EVT_NONE   0     /* 无事件 */
#define KEY_EVT_SHORT  1     /* 短按：按下时间 < 800 ms */
#define KEY_EVT_LONG   2     /* 长按：按下时间 ≥ 800 ms */

void    KEY_Init(void);             /* 初始化引脚，中断方式还会使能 EXTI 和 NVIC */
uint8_t KEY_GetEvent(uint8_t id);   /* 中断方式：取出短按/长按事件，取走后清零 */
uint8_t KEY_Scan(uint8_t id);       /* 轮询方式：检测到一次按下返回 1 */

#endif
