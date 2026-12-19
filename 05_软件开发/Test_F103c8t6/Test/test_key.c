#include "test_key.h"
#include "test_util.h"
#include "bsp_key.h"

typedef enum {
    KSTATE_IDLE = 0,      /* 空闲 */
    KSTATE_PRESS,         /* 第一次按下，尚未松开/未长按 */
    KSTATE_RELEASE,       /* 已松开，等待 300ms 判定单击/双击 */
    KSTATE_REPEAT,        /* 窗口内第二次按下 */
    KSTATE_LONG_HOLD      /* 长按保持中 */
} KeyPhase_t;

typedef struct {
    uint8_t  raw_last;       /* 最近一次原始采样：1=按下 */
    uint8_t  stable;         /* 去抖后状态：1=按下 */
    uint32_t raw_change_ms;
    uint32_t press_ms;
    uint32_t release_ms;
    uint32_t hold_ms;
    uint8_t  repeat;         /* 窗口内连按次数（1=单击候选，2=双击候选） */
    uint8_t  long_started;
    KeyPhase_t state;
    uint16_t click;
    uint16_t dbl;
    uint16_t lng;
} KeyState_t;

static KeyState_t s_keys[KEY_COUNT];
static KEY_Callback_t s_cb;
static char s_last_evt[20];

const char *KEY_EvtName(KeyEvt_t evt)
{
    switch (evt) {
    case KEY_EVT_DOWN:      return "DOWN";
    case KEY_EVT_UP:        return "UP";
    case KEY_EVT_SHORT:     return "SHORT";
    case KEY_EVT_CLICK:     return "CLICK";
    case KEY_EVT_DOUBLE:    return "DOUBLE";
    case KEY_EVT_LONG:      return "LONG";
    case KEY_EVT_LONG_HOLD: return "LONG_HOLD";
    case KEY_EVT_LONG_UP:   return "LONG_UP";
    default:                return "NONE";
    }
}

static void key_emit(uint8_t id, KeyEvt_t evt)
{
    Str_Copy(s_last_evt, "K", sizeof(s_last_evt));
    Str_AppendUInt(s_last_evt, (uint32_t)id + 1U, sizeof(s_last_evt));
    Str_AppendChar(s_last_evt, ' ', sizeof(s_last_evt));
    Str_Append(s_last_evt, KEY_EvtName(evt), sizeof(s_last_evt));
    if (s_cb != 0) {
        s_cb(id, evt);
    }
}

void KEY_Test_Init(void)
{
    uint8_t i;

    for (i = 0U; i < KEY_COUNT; i++) {
        /* 本工程约定 1=按下、0=松开；按键上拉，上电默认全部松开。
         * 若初始化为 1(按下)，上电首次扫描会误判为"松开沿"而发出虚假 SHORT
         * （曾导致上电时 LED 被切到全亮、last 事件变成 K4 SHORT）。 */
        s_keys[i].raw_last = 0U;
        s_keys[i].stable = 0U;
        s_keys[i].raw_change_ms = 0U;
        s_keys[i].press_ms = 0U;
        s_keys[i].release_ms = 0U;
        s_keys[i].hold_ms = 0U;
        s_keys[i].repeat = 0U;
        s_keys[i].long_started = 0U;
        s_keys[i].state = KSTATE_IDLE;
        s_keys[i].click = 0U;
        s_keys[i].dbl = 0U;
        s_keys[i].lng = 0U;
    }
    Str_Copy(s_last_evt, "none", sizeof(s_last_evt));
}

void KEY_Test_SetCallback(KEY_Callback_t cb)
{
    s_cb = cb;
}

void KEY_Test_Task(uint32_t now_ms)
{
    uint8_t i;

    for (i = 0U; i < KEY_COUNT; i++) {
        KeyState_t *k = &s_keys[i];
        uint8_t raw;

        /* 1) 状态定时：单击/双击确认窗口、长按保持重复 */
        if (k->state == KSTATE_RELEASE) {
            if ((uint32_t)(now_ms - k->release_ms) >= KEY_DOUBLE_GAP_MS) {
                if (k->repeat == 1U) {
                    k->click++;
                    key_emit(i, KEY_EVT_CLICK);
                } else if (k->repeat == 2U) {
                    k->dbl++;
                    key_emit(i, KEY_EVT_DOUBLE);
                } else {
                    /* 连按超过 2 次：不额外计数 */
                }
                k->state = KSTATE_IDLE;
            }
        } else if (k->state == KSTATE_LONG_HOLD) {
            if ((uint32_t)(now_ms - k->hold_ms) >= KEY_HOLD_MS) {
                k->hold_ms = now_ms;
                key_emit(i, KEY_EVT_LONG_HOLD);
            }
        } else {
            /* IDLE/PRESS/REPEAT 无定时事件 */
        }

        /* 2) 去抖：原始电平连续稳定 20ms 才改变稳定状态 */
        raw = (BSP_Key_GetLevel(i) == 0U) ? 1U : 0U;
        if (raw != k->raw_last) {
            k->raw_last = raw;
            k->raw_change_ms = now_ms;
        }
        if ((uint32_t)(now_ms - k->raw_change_ms) >= KEY_DEBOUNCE_MS) {
            if (raw != k->stable) {
                k->stable = raw;
                if (raw != 0U) {
                    /* 按下沿：立即 DOWN；窗口内二次按下进入 REPEAT */
                    key_emit(i, KEY_EVT_DOWN);
                    k->press_ms = now_ms;
                    k->long_started = 0U;
                    if (k->state == KSTATE_RELEASE) {
                        if (k->repeat < 255U) {
                            k->repeat++;
                        }
                        k->state = KSTATE_REPEAT;
                    } else {
                        k->repeat = 1U;
                        k->state = KSTATE_PRESS;
                    }
                } else {
                    /* 松开沿：立即 UP。
                     * 未长按：首次按下松开立即 SHORT（动作事件）；
                     * 窗口内第二次按下松开不再发 SHORT（等待 DOUBLE 判定），
                     * 避免双击触发两次动作。长按走 LONG_UP，不发 SHORT。 */
                    key_emit(i, KEY_EVT_UP);
                    if (k->long_started != 0U) {
                        key_emit(i, KEY_EVT_LONG_UP);
                        k->state = KSTATE_IDLE;
                    } else if (k->state == KSTATE_REPEAT) {
                        k->release_ms = now_ms;
                        k->state = KSTATE_RELEASE;
                    } else {
                        k->release_ms = now_ms;
                        k->state = KSTATE_RELEASE;
                        key_emit(i, KEY_EVT_SHORT);
                    }
                }
            }
        }

        /* 3) 长按判定：PRESS/REPEAT 按住满 500ms 进入 LONG_HOLD */
        if ((k->stable != 0U) && (k->long_started == 0U) &&
            ((k->state == KSTATE_PRESS) || (k->state == KSTATE_REPEAT)) &&
            ((uint32_t)(now_ms - k->press_ms) >= KEY_LONG_MS)) {
            k->long_started = 1U;
            k->lng++;
            k->hold_ms = now_ms;
            k->state = KSTATE_LONG_HOLD;
            key_emit(i, KEY_EVT_LONG);
        }
    }
}

uint8_t KEY_Test_IsDown(uint8_t id)
{
    if (id >= KEY_COUNT) {
        return 0U;
    }
    return s_keys[id].stable;
}

uint8_t KEY_Test_RawMask(void)
{
    uint8_t i;
    uint8_t mask = 0U;

    for (i = 0U; i < KEY_COUNT; i++) {
        if (BSP_Key_GetLevel(i) == 0U) {
            mask |= (uint8_t)(1U << i);
        }
    }
    return mask;
}

uint16_t KEY_Test_GetClick(uint8_t id)
{
    return (id < KEY_COUNT) ? s_keys[id].click : 0U;
}

uint16_t KEY_Test_GetDouble(uint8_t id)
{
    return (id < KEY_COUNT) ? s_keys[id].dbl : 0U;
}

uint16_t KEY_Test_GetLong(uint8_t id)
{
    return (id < KEY_COUNT) ? s_keys[id].lng : 0U;
}

void KEY_Test_ClearCounters(void)
{
    uint8_t i;

    for (i = 0U; i < KEY_COUNT; i++) {
        s_keys[i].click = 0U;
        s_keys[i].dbl = 0U;
        s_keys[i].lng = 0U;
    }
    Str_Copy(s_last_evt, "none", sizeof(s_last_evt));
}

const char *KEY_Test_LastEvent(void)
{
    return s_last_evt;
}
