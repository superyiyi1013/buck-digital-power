#ifndef __TEST_KEY_H
#define __TEST_KEY_H

#include <stdint.h>

#define KEY_COUNT          4U
#define KEY_DEBOUNCE_MS    20U   /* 4 x 5ms 采样确认 */
#define KEY_DOUBLE_GAP_MS  300U  /* 双击间隔 / 单击确认窗口 */
#define KEY_LONG_MS        500U  /* 长按判定 */
#define KEY_HOLD_MS        100U  /* 长按保持重复周期 */

/* KEY_1=PC13, KEY_2=PC14, KEY_3=PC15, KEY_4=PA2；上拉输入，按下为低。
 *
 * 事件模型参考资料库 drivers/io/button（时间戳实现，抗主循环偶发阻塞）：
 *   DOWN  : 去抖确认按下（约 20ms，立即上报）
 *   UP    : 去抖确认松开
 *   SHORT : 未长按的首次松开，立即上报 —— 页面/LED/扫描动作绑定此事件，无 300ms 等待
 *           （双击的第二次松开不再发 SHORT，避免动作触发两次；长按也不发 SHORT）
 *   CLICK : 松开后 300ms 内无第二次按下，确认为单击（计数）
 *   DOUBLE: 第二次按下在 300ms 窗口内，第二次松开 300ms 后确认（计数）
 *   LONG  : 按住满 500ms（LONG_START），计数
 *   LONG_HOLD: 长按保持期间每 100ms 一次
 *   LONG_UP  : 长按后松开（长按不产生 SHORT）
 */
typedef enum {
    KEY_EVT_NONE = 0,
    KEY_EVT_DOWN,
    KEY_EVT_UP,
    KEY_EVT_SHORT,
    KEY_EVT_CLICK,
    KEY_EVT_DOUBLE,
    KEY_EVT_LONG,
    KEY_EVT_LONG_HOLD,
    KEY_EVT_LONG_UP
} KeyEvt_t;

typedef void (*KEY_Callback_t)(uint8_t id, KeyEvt_t evt);

void KEY_Test_Init(void);
void KEY_Test_Task(uint32_t now_ms);       /* 每 5 ms 调用一次 */
void KEY_Test_SetCallback(KEY_Callback_t cb);

uint8_t  KEY_Test_IsDown(uint8_t id);      /* 去抖后：1=按下 */
uint8_t  KEY_Test_RawMask(void);           /* bit0..3：原始按下状态（1=低电平） */
uint16_t KEY_Test_GetClick(uint8_t id);
uint16_t KEY_Test_GetDouble(uint8_t id);
uint16_t KEY_Test_GetLong(uint8_t id);
void     KEY_Test_ClearCounters(void);
const char *KEY_Test_LastEvent(void);
const char *KEY_EvtName(KeyEvt_t evt);

#endif /* __TEST_KEY_H */
