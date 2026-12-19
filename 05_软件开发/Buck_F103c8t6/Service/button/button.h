#ifndef __BUTTON_H
#define __BUTTON_H

#include <stdint.h>
#include <stddef.h>     /* NULL（回调初值） */

#ifdef __cplusplus
extern "C" {
#endif

/* ---------- 按键（Service 层，平台无关：不含任何 HAL 调用）----------
   分工：BSP 层只负责读引脚电平（BSP_Key_GetLevel），
         消抖与短按 / 双击 / 长按判定全在本模块，
         判定结果通过 Button_SetCallback 注册的回调上报给 Core（由 App 层入队）。
   节拍：调用方（App_Task）每 5 ms 调一次 Button_Scan，now_ms 传 BSP_Tick_GetMs()。

   事件时序（都基于"去抖后的稳定沿"）：
     按下                        → BTN_EVT_PRESS
     松开                        → BTN_EVT_RELEASE
     按住 >= BTN_LONG_MS          → BTN_EVT_LONG（按住期间就报，松开不再算短按）
     松开时按住 < BTN_LONG_MS     → 记为一次短按：
           BTN_DOUBLE_GAP_MS 内又按下 → BTN_EVT_DOUBLE（第二次按下沿即报）
           超时仍无第二次按下         → BTN_EVT_CLICK（超时补发）
   注：短按与长按之间没有空档 —— 只要按住时长不到 BTN_LONG_MS 就算短按。
*/

#define BTN_COUNT         4u    /* 按键个数，必须与 BSP 层 BSP_KEY_COUNT 一致 */
#define BTN_DEBOUNCE_MS   20u   /* 消抖窗口：电平需连续稳定这么久才认账 */
#define BTN_LONG_MS       500u  /* 长按阈值（按住时长） */
#define BTN_DOUBLE_GAP_MS 300u  /* 双击间隔：上次短按释放沿 → 本次按下沿 的最大间隔
                                   （必须 > BTN_DEBOUNCE_MS） */

typedef enum {
    BTN_EVT_NONE = 0,
    BTN_EVT_PRESS,      /* 按下 */
    BTN_EVT_RELEASE,    /* 释放 */
    BTN_EVT_CLICK,      /* 短按（单击，已确认没有第二次按下） */
    BTN_EVT_DOUBLE,     /* 双击 */
    BTN_EVT_LONG        /* 长按 */
} ButtonEvt_e;

/* 初始化状态机（清内部状态）。只清状态，不动已注册的回调。 */
void Button_Init(void);

/* 注册上报回调：状态机判定出事件后调用 cb(key_id, evt)；传 NULL 表示不接收。 */
void Button_SetCallback(void (*cb)(uint8_t key_id, uint8_t evt));

/* 按键扫描入口（由 App_Task 按 5 ms 周期逐个按键调用）。
   key_id：按键编号 0..BTN_COUNT-1，越界忽略；
   level ：0=按下，1=释放（低电平有效已在 BSP 层换算好）；
   now_ms：毫秒时间戳（由 Core 传入）。 */
void Button_Scan(uint8_t key_id, uint8_t level, uint32_t now_ms);

#ifdef __cplusplus
}
#endif

#endif /* __BUTTON_H */
