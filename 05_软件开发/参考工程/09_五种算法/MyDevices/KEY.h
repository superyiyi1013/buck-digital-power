#ifndef __KEY_H__
#define __KEY_H__

/****************************************************************************************
  * @file    KEY.h
  * @brief   按键驱动 —— EXTI中断方式（F103版）
  * @硬件：SW1=PB1(编码器按键)  SW2=PB0  SW3=PA5
  *        三个按键板上都有10k上拉到3V3，按下为低电平
  * @说明：1) 中断双边沿触发，消抖与短按/长按判定在ISR内完成
  *        2) 主程序只需用 KEY_GetEvent() 取走事件，无需周期性扫描
  *        3) 本文件提供EXTI0/EXTI1/EXTI9_5三个中断向量，CubeMX若勾选同线中断
  *           请删除本文件末尾的对应函数，避免重复定义
*****************************************************************************************/

#include "stm32f1xx_hal.h"

#define KEY_SW1        0     //PB1 编码器按键
#define KEY_SW2        1     //PB0
#define KEY_SW3        2     //PA5
#define KEY_COUNT      3

#define KEY_EVT_NONE   0
#define KEY_EVT_SHORT  1     //短按 20~800ms
#define KEY_EVT_LONG   2     //长按 >800ms

void    KEY_Init(void);              //初始化：EXTI双边沿 + NVIC
uint8_t KEY_GetEvent(uint8_t id);    //取事件：0=无 1=短按 2=长按（取走后自动清零）

#endif
