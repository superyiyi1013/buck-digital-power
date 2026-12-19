#include "button.h"

/* ---------- 按键状态机（平台无关，不含任何 HAL）----------
   每个按键一个实例，靠 Button_Scan 周期性推进（App_Task 每 5 ms 一次）：

   ① 原始电平一变就记下变化沿 t_change；
   ② 电平稳定满 BTN_DEBOUNCE_MS 才认账：按下沿报 PRESS，松开沿报 RELEASE；
   ③ 按下期间按住满 BTN_LONG_MS → 报一次 LONG（long_reported 防重复）；
   ④ 松开时未达长按 → 算一次短按，置 click_pending 等第二次按下：
        第二次按下沿与上次短按释放沿相差 <= BTN_DOUBLE_GAP_MS → 报 DOUBLE（并 consumed）
        超时仍没等到                                      → 补发 CLICK
   ⑤ 每轮扫描都先查超时，但"当前正按着"（raw == 0）时不查：
      否则第二次按下的 20 ms 消抖窗之内就会先把上一次短按当单击补发掉，
      等这次按下确认时已无法判成双击。
*/

typedef struct {
    uint8_t  id;            /* 按键编号（上报时原样回传） */
    uint8_t  state;         /* 0=已释放（去抖后），1=按下中（去抖后） */
    uint8_t  raw;           /* 最近一次原始电平：0=按下，1=释放 */
    uint8_t  long_reported; /* 本次按下是否已报过长按 */
    uint8_t  click_pending; /* 有一次短按待确认（等第二次按下，或超时补发 CLICK） */
    uint8_t  consumed;      /* 本次按下已作为"双击的第二下"消费，松开不再算短按 */
    uint32_t t_change;      /* 原始电平最近一次变化的时刻 */
    uint32_t t_down;        /* 本次（去抖后）按下沿的时刻 */
    uint32_t t_click;       /* 上一次短按的（去抖后）释放沿时刻：双击间隔基准 */
} Button_t;

static Button_t btn[BTN_COUNT];

/* 上报回调（由 App 层注册，指向"事件入队"包装函数） */
static void (*g_key_cb)(uint8_t key_id, uint8_t evt) = NULL;

static void Report(uint8_t id, uint8_t evt)
{
    if (g_key_cb != NULL) {
        g_key_cb(id, evt);
    }
}

void Button_SetCallback(void (*cb)(uint8_t, uint8_t))
{
    g_key_cb = cb;
}

void Button_Init(void)
{
    uint8_t i;

    for (i = 0u; i < BTN_COUNT; i++) {
        btn[i].id            = i;
        btn[i].state         = 0u;
        btn[i].raw           = 1u;      /* 上电默认视为松开 */
        btn[i].long_reported = 0u;
        btn[i].click_pending = 0u;
        btn[i].consumed      = 0u;
        btn[i].t_change      = 0u;
        btn[i].t_down        = 0u;
        btn[i].t_click       = 0u;
    }
    /* 注意：这里不清 g_key_cb。回调归上层管，初始化不负责注销；
       否则 App_Init 里"先注册后初始化"的顺序会把回调静默清空，按键全部失灵。 */
}

void Button_Scan(uint8_t key_id, uint8_t level, uint32_t now_ms)
{
    Button_t *b;

    if (key_id >= BTN_COUNT) {
        return;                                   /* 越界忽略，防数组越界 */
    }
    b = &btn[key_id];

    /* ① 原始电平变化：消抖时间从变化沿重新计 */
    if (level != b->raw) {
        b->raw      = level;
        b->t_change = now_ms;
    }

    /* ② 短按超时补发 CLICK。必须放在"消抖未稳直接返回"之前，
          否则电平一直在抖时单击会被无限推迟；
          条件里的 raw != 0：正按着的时候不补发，等这次按下在 ④ 里定性 */
    if ((b->click_pending != 0u) && (b->raw != 0u) &&
        ((now_ms - b->t_click) > BTN_DOUBLE_GAP_MS)) {
        b->click_pending = 0u;
        Report(b->id, BTN_EVT_CLICK);
    }

    /* ③ 电平还没稳定够一个消抖窗：本轮不做状态迁移 */
    if ((now_ms - b->t_change) < BTN_DEBOUNCE_MS) {
        return;
    }

    if (b->state == 0u) {
        /* ---- 稳定释放态：等一个稳定按下 ---- */
        if (b->raw == 0u) {
            b->state         = 1u;
            b->t_down        = b->t_change;     /* 以变化沿作为按下时刻，比"稳定时刻"准 */
            b->long_reported = 0u;
            b->consumed      = 0u;
            Report(b->id, BTN_EVT_PRESS);

            /* 双击判定：本次按下沿 vs 上次短按释放沿 */
            if (b->click_pending != 0u) {
                if ((b->t_down - b->t_click) <= BTN_DOUBLE_GAP_MS) {
                    b->click_pending = 0u;
                    b->consumed      = 1u;
                    Report(b->id, BTN_EVT_DOUBLE);
                } else {
                    /* 上一次短按已过期：先补发单击，本次按下当作新的一次短按 */
                    b->click_pending = 0u;
                    Report(b->id, BTN_EVT_CLICK);
                }
            }
        }
    } else {
        /* ---- 按下中：先看长按，再看松开 ---- */
        if ((b->long_reported == 0u) && ((now_ms - b->t_down) >= BTN_LONG_MS)) {
            b->long_reported = 1u;
            Report(b->id, BTN_EVT_LONG);
        }
        if (b->raw != 0u) {
            uint32_t dur = b->t_change - b->t_down;   /* 按住时长（沿到沿） */
            b->state = 0u;
            Report(b->id, BTN_EVT_RELEASE);

            if ((b->long_reported == 0u) && (b->consumed == 0u) && (dur < BTN_LONG_MS)) {
                b->click_pending = 1u;                /* 记一次短按，等超时补发 CLICK */
                b->t_click       = b->t_change;       /* 基准取本次释放沿 */
            } else {
                b->click_pending = 0u;                /* 长按 / 双击的第二下：不再算短按 */
            }
        }
    }
}
