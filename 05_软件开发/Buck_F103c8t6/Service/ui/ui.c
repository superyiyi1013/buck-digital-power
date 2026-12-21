#include "ui.h"
#include "fw_version.h"
#include "bsp_oled.h"
#include "bsp_adc.h"
#include "bsp_uart.h"
#include "bsp_key.h"
#include "bsp_tick.h"
#include "ctrl_pi.h"
#include "app_state.h"
#include "protect.h"
#include "calib.h"
#include "button.h"

/* ============================================================================
 * 阶段 2 UI：四页 + 故障页（Model/Render 分离）
 *   P0 HOME 1/4 / P1 SCOPE 2/4 / P2 LOG 3/4 / P3 SYSTEM 4/4 / PF FAULT
 *
 * 按键（与 SRS v1.3 口径一致）：
 *   K3 短按：下一页（4 页循环）；K3 长按：确认/进入/执行
 *   K4 短按：仅首页启动/停止；K4 长按：取消编辑 / 子页回首页
 *   K1/K2 ：页内上/下选择，编辑或首页时 +/-
 *
 * 约束：
 *   - 全部在 10 ms 主循环节拍调用，不进入 20 kHz 控制 ISR；
 *   - UI_Render() 只读 UiModel_t 与 UI 内部静态状态，不调用任何 Service 模块；
 *   - 变长文本一律经 ui_show() 定宽补空格清尾（防鬼影字符）；
 *   - 反白一律用 BSP_OLED_InvertRect()（XOR），反白块宽度 = 字段宽度。
 * ========================================================================== */

enum {
    UI_PAGE_HOME = 0,
    UI_PAGE_SCOPE,
    UI_PAGE_LOG,
    UI_PAGE_SYSTEM,
    UI_PAGE_FAULT
};

#define UI_TREND_POINTS   128U
#define UI_SCOPE_V_MIN_MV 3000U
#define UI_SCOPE_V_DIV    10U      /* 10 mV/LSB，3.0 V 起，5.1 V 约 82% 高度 */
#define UI_SCOPE_I_DIV    15U      /* 15 mA/LSB，满量程约 3.825 A */
#define UI_FAULT_LOG_MAX  8U
#define UI_LOG_VISIBLE    5U
#define UI_SYS_INFO_LINES 8U
#define UI_SYS_VISIBLE    5U
#define UI_SYS_TOP_MAX    (UI_SYS_INFO_LINES - UI_SYS_VISIBLE)
#define UI_P0_EDIT_MS     1500U
#define UI_REPEAT_MS      100U
#define UI_RESET_HOLD_MS  500U     /* BTN_EVT_LONG(500 ms) 后再按住 500 ms = 1 s */
#define UI_CANCEL_SHOW_MS 1000U
#define UI_HINT_MS        1000U
#define UI_OLED_RETRY_MS  5000U   /* OLED 故障后每 5 s 重探测一次（无屏仅探测约几毫秒） */

typedef struct {
    uint8_t  code;
    uint32_t t_ms;
    uint16_t i_ma;
} UiFaultLog_t;

/* ---------- 页面与交互状态 ---------- */
static uint8_t  s_page;
static uint8_t  s_rendered_page;
static uint8_t  s_dirty;
static uint8_t  s_oled_failed;
static uint32_t s_last_err_count;
static uint32_t s_busy_since_ms;
static uint32_t s_oled_retry_ms;   /* 上次恢复尝试时刻（0=尚未故障） */
static uint32_t s_last_draw_ms;

static uint32_t s_set_edit_until_ms;    /* 首页调压高亮截止 */

static uint8_t  s_sys_edit;             /* SYSTEM 亮度编辑：0=浏览, 1=编辑 */
static uint8_t  s_edit_bright_backup;
static uint8_t  s_sys_top;              /* SYSTEM 信息区滚动起点 */
static uint8_t  s_bright_level;
static const char *s_hint;              /* 1 s 临时提示（静态字符串） */
static uint32_t s_hint_until_ms;

static uint8_t  s_repeat_key;           /* 0=无, 1=K1, 2=K2 */
static uint32_t s_repeat_next_ms;

static uint8_t  s_trend_mode;           /* 0=V, 1=I */
static uint8_t  s_trend_v[UI_TREND_POINTS];
static uint8_t  s_trend_i[UI_TREND_POINTS];
static uint8_t  s_trend_head;
static uint8_t  s_trend_count;
static uint32_t s_trend_last_ms;

static uint8_t  s_reset_hold;
static uint32_t s_reset_start_ms;
static uint32_t s_reset_deadline_ms;
static uint32_t s_reset_cancel_until_ms;

static UiFaultLog_t s_log[UI_FAULT_LOG_MAX];
static uint8_t  s_log_count;
static uint8_t  s_log_head;             /* 下一次写入位置 */
static uint8_t  s_log_top;              /* 显示起始（0=最新） */
static uint8_t  s_log_last_code;

static uint16_t s_pf_v_mv;
static uint16_t s_pf_i_ma;
static int16_t  s_pf_temp;
static uint8_t  s_pf_valid;

/* BRIGHT 1..5 -> SSD1306 对比度 */
static const uint8_t s_bright_map[5] = { 0x33U, 0x66U, 0x99U, 0xCCU, 0xFFU };

/* ============================================================================
 * 行缓冲格式化辅助（不使用 printf / 浮点；统一 24 B 行缓冲）
 * ========================================================================== */

static char    s_line[24];
static uint8_t s_pos;

static void ui_l_ch(char c)
{
    if (s_pos < 22U) {
        s_line[s_pos++] = c;
    }
}

static void ui_l_str(const char *s)
{
    while ((*s != '\0') && (s_pos < 22U)) {
        s_line[s_pos++] = *s++;
    }
}

static void ui_l_u32(uint32_t v)
{
    char tmp[11];
    uint8_t n = 0U;

    do {
        tmp[n++] = (char)('0' + (v % 10U));
        v /= 10U;
    } while ((v != 0U) && (n < 10U));
    while (n > 0U) {
        ui_l_ch(tmp[--n]);
    }
}

static void ui_l_u2(uint32_t v)
{
    ui_l_ch((char)('0' + ((v / 10U) % 10U)));
    ui_l_ch((char)('0' + (v % 10U)));
}

static void ui_l_u3(uint32_t v)
{
    ui_l_ch((char)('0' + ((v / 100U) % 10U)));
    ui_l_ch((char)('0' + ((v / 10U) % 10U)));
    ui_l_ch((char)('0' + (v % 10U)));
}

/* "4.98"（毫伏 -> 两位小数） */
static void ui_l_mv2(uint16_t mv)
{
    ui_l_u32((uint32_t)(mv / 1000U));
    ui_l_ch('.');
    ui_l_u2((uint32_t)((mv % 1000U) / 10U));
}

/* "5.001"（毫伏 -> 三位小数） */
static void ui_l_mv3(uint16_t mv)
{
    ui_l_u32((uint32_t)(mv / 1000U));
    ui_l_ch('.');
    ui_l_u3((uint32_t)(mv % 1000U));
}

/* "5.0"（毫伏 -> 一位小数） */
static void ui_l_mv1(uint16_t mv)
{
    ui_l_u32((uint32_t)(mv / 1000U));
    ui_l_ch('.');
    ui_l_ch((char)('0' + ((mv % 1000U) / 100U)));
}

/* "1.85A"（固定 5 字符，mA 上限钳到 9.99 A） */
static void ui_l_ma2A(uint16_t ma)
{
    if (ma > 9999U) {
        ma = 9999U;
    }
    ui_l_mv2(ma);
    ui_l_ch('A');
}

/* 8 位大写十六进制 */
static void ui_l_hex8(uint32_t v)
{
    static const char hex[] = "0123456789ABCDEF";
    uint8_t i;

    for (i = 0U; i < 8U; i++) {
        ui_l_ch(hex[(v >> ((7U - i) * 4U)) & 0x0FU]);
    }
}

/* "T 45C" / "T -5C" / "T --C" */
static void ui_l_temp(int16_t deci)
{
    int32_t t;
    uint8_t neg = 0U;

    ui_l_str("T ");
    if (deci == NTC_TEMP_INVALID) {
        ui_l_str("--C");
        return;
    }
    t = (int32_t)deci;
    if (t < 0) {
        neg = 1U;
        t = -t;
    }
    t = (t + 5) / 10;
    if (neg != 0U) {
        ui_l_ch('-');
    }
    ui_l_u32((uint32_t)t);
    ui_l_ch('C');
}

/* 定宽输出当前行：不足 width 右侧补空格，超长截断（B4.0 清尾规则） */
static void ui_show(uint8_t x, uint8_t y, uint8_t font, uint8_t color, uint8_t width)
{
    while (s_pos < width) {
        s_line[s_pos++] = ' ';
    }
    s_line[width] = '\0';
    BSP_OLED_ShowStringEx(x, y, s_line, font, color);
    s_pos = 0U;                          /* 每次输出后行缓冲自动归零 */
}

static void ui_row_clear(uint8_t y, uint8_t h)
{
    BSP_OLED_FillRect(0U, y, 127U, (uint8_t)(y + h - 1U), 0U);
}

typedef struct {
    const char *name;     /* 5 字符定宽（含补空格），用于日志与故障页 */
    const char *cause;
    const char *action;
} UiFaultText_t;

static const UiFaultText_t s_fault_text[6] = {
    { "?    ", "CAUSE: UNKNOWN",        "CHECK LOAD / WIRING" },
    { "OC-HW", "CAUSE: BKIN SHUTOFF",   "CHECK LOAD / WIRING" },
    { "OC-SW", "CAUSE: SW BACKUP 3.8A", "CHECK LOAD / WIRING" }, /* 用户要求修改，原 4.5A */
    { "OT   ", "CAUSE: TEMP > 83C",     "WAIT COOL DOWN" },
    { "NTC  ", "CAUSE: NTC OPEN/SHORT", "CHECK NTC / WIRING" },
    { "ADC  ", "CAUSE: ADC ERROR",      "CHECK ADC / RESET" }
};

static const char *const s_state_name[5] = {
    "IDLE", "SOFT", "RUN", "RETRY", "LOCKED"
};

/* 硬编码文案与保护阈值同步约束：阈值改动时此处编译报错，提示同步改文案
 * （"LIM 3.3A" / "OC 3.8A" / "CAUSE: TEMP > 83C"）。
 * 用户要求修改：限流/后备阈值 3.6 A/4.5 A -> 3.3 A/3.8 A（2026-12-16）。
 * v4.4：过温阈值按显示校准后温度改为 2348（显示 >83.0 ℃ 持续 60 s 关断）。 */
typedef char ui_threshold_text_check[
    ((PROTECT_OC_LIMIT_MA == 3300U) && (PROTECT_OC_BACKUP_MA == 3800U) &&
     (PROTECT_OT_TRIP_CODE == 2348U)) ? 1 : -1];

/* 6x8 白色 21 字符定宽整行输出（常量文本用） */
static void ui_text6(uint8_t x, uint8_t y, const char *s)
{
    ui_l_str(s);
    ui_show(x, y, BSP_OLED_FONT_6X8, 1U, 21U);
}

/* 反白标题栏：左侧标题 + 右侧页码 */
static void ui_title2(const char *left, const char *right)
{
    uint8_t n;

    ui_row_clear(0U, 8U);

    ui_l_str(left);
    s_line[s_pos] = '\0';
    BSP_OLED_ShowStringEx(2U, 0U, s_line, BSP_OLED_FONT_6X8, 1U);
    s_pos = 0U;

    ui_l_str(right);
    n = s_pos;
    s_line[n] = '\0';
    BSP_OLED_ShowStringEx((uint8_t)(127U - (uint8_t)(n * 6U)), 0U,
                          s_line, BSP_OLED_FONT_6X8, 1U);
    s_pos = 0U;

    BSP_OLED_InvertRect(0U, 0U, 127U, 7U);
}

static void ui_hint_set(const char *s, uint32_t now)
{
    s_hint = s;
    s_hint_until_ms = now + UI_HINT_MS;
    s_dirty = 1U;
}

/* 启动被拒的 HOME 提示（≤21 字符静态串）；OK 返回 0 表示不设提示 */
static const char *ui_start_hint(AppStartResult_e r)
{
    switch (r) {
    case APP_START_ERR_I_INVALID: return "CURRENT ERR";
    case APP_START_ERR_ADC:      return "ADC NOT READY";
    case APP_START_ERR_FAULT:    return "FAULT LOCKED";
    case APP_START_ERR_STATE:    return "CANNOT START";
    default:                     return 0;
    }
}

/* ============================================================================
 * 各页渲染（纯渲染：只读 m 与 UI 静态状态）
 * ========================================================================== */

static void ui_render_home(const UiModel_t *m)
{
    const char *name;
    const char *badge;
    uint32_t px;
    uint16_t pct;

    /* ---- 状态栏 y=0：徽标(3) + 状态名(6) + 占空比(5) + 温度(右对齐 6 字符槽) ---- */
    if ((m->fault_code != 0U) || (m->state >= (uint8_t)APP_STATE_FAULT_RETRY)) {
        badge = "FLT";
    } else if (m->state == (uint8_t)APP_STATE_DISABLED) {
        badge = "OFF";
    } else if (m->current_limit != 0U) {
        badge = "CC";
    } else {
        badge = "CV";
    }
    BSP_OLED_FillRect(0U, 0U, 19U, 7U, 0U);
    ui_l_str(badge);
    ui_show(2U, 0U, BSP_OLED_FONT_6X8, 1U, 3U);
    if ((badge[0] == 'C') && (badge[1] == 'C') && (((m->now_ms / 500U) & 1U) != 0U)) {
        /* CC 限流闪烁：闪烁相位不反白 */
    } else {
        BSP_OLED_InvertRect(0U, 0U, 19U, 7U);
    }

    name = (m->state <= (uint8_t)APP_STATE_FAULT_LOCKED) ? s_state_name[m->state] : "?";
    ui_l_str(name);
    ui_show(20U, 0U, BSP_OLED_FONT_6X8, 1U, 6U);

    /* 占空比放在温度左侧：D0..100%，5 字符槽 x=60..89 */
    pct = (uint16_t)((((uint32_t)m->duty * 100U) + (CTRL_PI_ARR / 2U)) / CTRL_PI_ARR);
    if (pct > 100U) {
        pct = 100U;
    }
    ui_l_str("D");
    ui_l_u32((uint32_t)pct);
    ui_l_ch('%');
    ui_show(60U, 0U, BSP_OLED_FONT_6X8, 1U, 5U);

    /* 温度右对齐到 6 字符槽 x=91..126（5 字符时文本落在 x=97）；
     * v4.4：过温报警（>=82.0 ℃）时 500 ms 交替显示正常温度与 HOT */
    ui_l_temp(m->temp_deci_c);
    s_line[s_pos] = '\0';
    BSP_OLED_FillRect(91U, 0U, 126U, 7U, 0U);
    if ((m->temp_alarm != 0U) && (((m->now_ms / 500U) & 1U) != 0U)) {
        s_pos = 0U;
        ui_l_str("HOT");
        s_line[s_pos] = '\0';
    }
    BSP_OLED_ShowStringEx((uint8_t)(127U - (uint8_t)(s_pos * 6U)), 0U, s_line, BSP_OLED_FONT_6X8, 1U);
    s_pos = 0U;

    /* ---- 主读数 y=9 / y=28（11x18，6 字符 = 66 px）---- */
    ui_l_mv3(m->vout_mv);
    ui_l_ch('V');
    ui_show(2U, 9U, BSP_OLED_FONT_11X18, 1U, 6U);

    ui_l_mv3(m->iout_ma);
    ui_l_ch('A');
    ui_show(2U, 28U, BSP_OLED_FONT_11X18, 1U, 6U);

    /* ---- 右列 x=78（6x8，8 字符 = 48 px；y=15/23/31/39 避开负载条）---- */
    ui_l_str("SET ");
    ui_l_mv1(m->vref_mv);
    ui_l_ch('V');
    ui_show(78U, 15U, BSP_OLED_FONT_6X8, 1U, 8U);
    if ((s_set_edit_until_ms != 0U) && (((m->now_ms / 250U) & 1U) == 0U)) {
        /* 设定编辑态：SET 字段反白 + 闪烁（块宽 = 8 字符 = 48 px） */
        BSP_OLED_InvertRect(78U, 15U, 125U, 22U);
    }

    ui_l_str("P ");
    ui_l_mv2((uint16_t)m->power_mw);
    ui_l_ch('W');
    ui_show(78U, 23U, BSP_OLED_FONT_6X8, 1U, 8U);

    /* 用户要求修改：3.6 A/4.5 A -> 3.3 A/3.8 A（2026-12-16） */
    ui_l_str("LIM 3.3A");
    ui_show(78U, 31U, BSP_OLED_FONT_6X8, 1U, 8U);

    ui_l_str("OC 3.8A");
    ui_show(78U, 39U, BSP_OLED_FONT_6X8, 1U, 8U);

    /* ---- 负载条 y=47..53：外框 x=2..125，内填充 x=3..，3.3 A 刻度 x=108 ---- */
    BSP_OLED_FillRect(2U, 47U, 125U, 53U, 0U);
    BSP_OLED_DrawRect(2U, 47U, 125U, 53U, 1U);
    px = ((uint32_t)m->iout_ma * 122U) / PROTECT_OC_BACKUP_MA;
    if (px > 122U) {
        px = 122U;
    }
    if (px > 0U) {
        BSP_OLED_FillRect(3U, 48U, (uint8_t)(3U + px - 1U), 52U, 1U);
    }
    BSP_OLED_DrawLine(108U, 48U, 108U, 52U, (px >= 106U) ? 0U : 1U);

    /* ---- 提示栏 y=56（21 字符）：s_hint 优先于编辑态/普通提示 ---- */
    if (s_hint != 0) {
        ui_text6(1U, 56U, s_hint);
    } else if (s_set_edit_until_ms != 0U) {
        ui_text6(1U, 56U, "RANGE 3.3-5.0V 1+2-");
    } else if (m->state == (uint8_t)APP_STATE_DISABLED) {
        ui_text6(1U, 56U, "1+ 2- 3:NEXT 4:RUN");
    } else {
        ui_text6(1U, 56U, "1+ 2- 3:NEXT 4:STOP");
    }
}

static void ui_trend_draw_channel(const uint8_t *buf, uint8_t top, uint8_t bottom)
{
    uint8_t i;
    uint8_t idx;
    uint8_t first_idx;
    uint8_t py;
    uint8_t y;
    uint8_t h;

    if (s_trend_count == 0U) {
        return;
    }
    h = (uint8_t)(bottom - top);
    first_idx = (uint8_t)((s_trend_head + UI_TREND_POINTS - s_trend_count) % UI_TREND_POINTS);
    py = (uint8_t)(bottom - ((uint16_t)buf[first_idx] * h) / 255U);
    BSP_OLED_DrawLine(0U, py, 0U, py, 1U);
    if (py < bottom) {
        BSP_OLED_DrawLine(0U, (uint8_t)(py + 1U), 0U, (uint8_t)(py + 1U), 1U);
    }
    for (i = 1U; i < s_trend_count; i++) {
        idx = (uint8_t)((first_idx + i) % UI_TREND_POINTS);
        y = (uint8_t)(bottom - ((uint16_t)buf[idx] * h) / 255U);
        BSP_OLED_DrawLine((uint8_t)(i - 1U), py, i, y, 1U);
        if ((py < bottom) && (y < bottom)) {
            BSP_OLED_DrawLine((uint8_t)(i - 1U), (uint8_t)(py + 1U), i, (uint8_t)(y + 1U), 1U);
        }
        py = y;
    }
}

static void ui_render_scope(const UiModel_t *m)
{
    const char *title;

    (void)m;

    title = (s_trend_mode == 1U) ? "SCOPE I" : "SCOPE V";
    ui_title2(title, "2/4");

    BSP_OLED_FillRect(0U, 8U, 127U, 55U, 0U);
    if (s_trend_mode == 1U) {
        ui_trend_draw_channel(s_trend_i, 8U, 55U);
    } else {
        ui_trend_draw_channel(s_trend_v, 8U, 55U);
    }

    if (s_hint != 0) {
        ui_text6(1U, 56U, s_hint);
    } else {
        ui_text6(1U, 56U, "1:V 2:I 3H:CLR 4H:BK");
    }
}

static void ui_render_log(const UiModel_t *m)
{
    uint8_t i;
    uint8_t y;
    uint8_t idx_abs;
    uint8_t ring;
    const UiFaultLog_t *le;
    const char *name;
    uint32_t sec;

    (void)m;

    ui_title2("LOG", "3/4");

    if (s_log_count == 0U) {
        BSP_OLED_FillRect(0U, 8U, 127U, 55U, 0U);
        ui_text6(1U, 28U, "NO FAULTS");
    } else {
        for (i = 0U; i < UI_LOG_VISIBLE; i++) {
            y = (uint8_t)(10U + i * 9U);
            ui_row_clear(y, 10U);
            idx_abs = (uint8_t)(s_log_top + i);
            if (idx_abs < s_log_count) {
                ring = (uint8_t)((s_log_head + UI_FAULT_LOG_MAX - 1U - idx_abs) % UI_FAULT_LOG_MAX);
                le = &s_log[ring];
                name = s_fault_text[(le->code <= 5U) ? le->code : 0U].name;

                ui_l_ch((char)('1' + idx_abs));
                ui_l_ch(' ');
                ui_l_str(name);
                ui_l_ch(' ');

                sec = le->t_ms / 1000U;
                if (sec > 999U) {
                    sec = 999U;
                }
                ui_l_ch((sec >= 100U) ? (char)('0' + (sec / 100U)) : ' ');
                ui_l_ch((sec >= 10U) ? (char)('0' + ((sec / 10U) % 10U)) : ' ');
                ui_l_ch((char)('0' + (sec % 10U)));
                ui_l_ch('s');
                ui_l_ch(' ');
                ui_l_ma2A(le->i_ma);
            }
            ui_show(0U, y, BSP_OLED_FONT_7X10, 1U, 18U);
        }
    }

    if (s_hint != 0) {
        ui_text6(1U, 56U, s_hint);
    } else {
        ui_l_str("1/2:SCROLL ");
        ui_l_u32((uint32_t)s_log_count);
        ui_l_str("/8 4H:BK");
        ui_show(1U, 56U, BSP_OLED_FONT_6X8, 1U, 21U);
    }
}

static void ui_sys_info_line(const UiModel_t *m, uint8_t idx)
{
    switch (idx) {
    case 0U:
        ui_l_str("CAL VG/IG ");
        ui_l_u32((uint32_t)m->cal_vg_permille);
        ui_l_ch('/');
        ui_l_u32((uint32_t)m->cal_ig_permille);
        break;
    case 1U:
        ui_l_str("CAL I0 ");
        ui_l_u32((uint32_t)m->cal_izero);
        ui_l_str("  I ");
        ui_l_str((m->i_valid != 0U) ? "OK" : "IERR");
        break;
    case 2U:
        ui_l_str("FW " FW_VERSION_TEXT " BUILD " FW_BUILD_TEXT);
        break;
    case 3U:
        ui_l_str("UID ");
        ui_l_hex8(m->uid32);
        break;
    case 4U: {
        uint32_t h = m->now_ms / 3600000U;
        uint32_t mi = (m->now_ms / 60000U) % 60U;
        uint32_t se = (m->now_ms / 1000U) % 60U;
        ui_l_str("UPTIME ");
        ui_l_u32(h);
        ui_l_ch(':');
        ui_l_u2(mi);
        ui_l_ch(':');
        ui_l_u2(se);
        break;
    }
    case 5U:
        ui_l_str("ADC ");
        ui_l_u32(m->adc_conv_count);
        ui_l_str(" UART ");
        ui_l_u32(m->uart_err_count);
        break;
    case 6U:
        ui_l_str("OLED ");
        ui_l_u32(m->oled_err_count);
        ui_l_str(" DUTY ");
        ui_l_u32((uint32_t)m->duty);
        break;
    default:
        ui_l_str("CNT ");
        ui_l_u32((uint32_t)m->fault_count);
        ui_l_str(" RETRY ");
        ui_l_u32((uint32_t)m->retry_count);
        break;
    }
}

static void ui_render_system(const UiModel_t *m)
{
    uint8_t i;
    uint8_t y;

    ui_title2("SYSTEM", "4/4");

    /* 固定首行：亮度（唯一可编辑项） */
    ui_row_clear(8U, 8U);
    ui_l_str("BRIGHT   ");
    ui_l_ch((char)('0' + s_bright_level));
    ui_l_str("/5");
    ui_show(2U, 8U, BSP_OLED_FONT_6X8, 1U, 21U);
    if ((s_sys_edit != 0U) && (((m->now_ms / 250U) & 1U) == 0U)) {
        BSP_OLED_InvertRect(56U, 8U, 73U, 15U);
    }

    for (i = 0U; i < UI_SYS_VISIBLE; i++) {
        y = (uint8_t)(16U + i * 8U);
        ui_row_clear(y, 8U);
        ui_sys_info_line(m, (uint8_t)(s_sys_top + i));
        ui_show(1U, y, BSP_OLED_FONT_6X8, 1U, 21U);
    }

    if (s_hint != 0) {
        ui_text6(1U, 56U, s_hint);
    } else if (s_sys_edit != 0U) {
        ui_text6(1U, 56U, "1- 2+ 3H:SAVE 4H:CXL");
    } else {
        ui_text6(1U, 56U, "1/2:SCR 3H:EDIT 4H:BK");
    }
}

static void ui_render_fault(const UiModel_t *m)
{
    uint8_t code;
    const char *name;
    uint16_t v_mv;
    uint16_t i_ma;
    int16_t temp;
    uint32_t px;

    code = (m->fault_code != 0U) ? m->fault_code : m->last_fault;
    if (code > 5U) {
        code = 0U;
    }
    name = s_fault_text[code].name;

    ui_row_clear(0U, 8U);
    ui_l_str("FAULT: ");
    ui_l_str(name);
    ui_show(2U, 0U, BSP_OLED_FONT_6X8, 1U, 21U);
    BSP_OLED_InvertRect(0U, 0U, 127U, 7U);

    ui_text6(0U, 10U, s_fault_text[code].cause);

    if (s_pf_valid != 0U) {
        v_mv = s_pf_v_mv;
        i_ma = s_pf_i_ma;
        temp = s_pf_temp;
    } else {
        v_mv = m->vout_mv;
        i_ma = m->iout_ma;
        temp = m->temp_deci_c;
    }
    ui_l_str("V ");
    ui_l_mv2(v_mv);
    ui_l_str(" I ");
    ui_l_mv2(i_ma);
    ui_l_ch(' ');
    ui_l_temp(temp);
    ui_show(0U, 18U, BSP_OLED_FONT_6X8, 1U, 21U);

    if ((code == PROTECT_FAULT_OT) &&
        (m->state == (uint8_t)APP_STATE_FAULT_RETRY)) {
        /* v4.4：过温等待冷却，<=80.0 ℃ 自动重启（不占重试锁存） */
        ui_text6(0U, 26U, "OT COOLING  AUTO");
    } else {
        ui_l_str("RETRY ");
        ui_l_u32((uint32_t)m->retry_count);
        ui_l_str("/3 ");
        if (m->state == (uint8_t)APP_STATE_FAULT_LOCKED) {
            ui_l_str("LOCKED");
        } else {
            ui_l_str("RETRYING");
        }
        ui_show(0U, 26U, BSP_OLED_FONT_6X8, 1U, 21U);
    }

    ui_text6(0U, 34U, s_fault_text[code].action);

    ui_text6(0U, 42U, "HOLD K3 1S TO RESET");

    /* 复位进度条 x=2..125, y=50..54 */
    BSP_OLED_FillRect(2U, 50U, 125U, 54U, 0U);
    BSP_OLED_DrawRect(2U, 50U, 125U, 54U, 1U);
    if (s_reset_hold != 0U) {
        uint32_t elapsed = m->now_ms - s_reset_start_ms;
        if (elapsed >= UI_RESET_HOLD_MS) {
            elapsed = UI_RESET_HOLD_MS;
        }
        px = (elapsed * 122U) / UI_RESET_HOLD_MS;
        if (px > 0U) {
            BSP_OLED_FillRect(3U, 51U, (uint8_t)(3U + px - 1U), 53U, 1U);
        }
    }

    if (s_reset_hold != 0U) {
        ui_text6(1U, 56U, "KEEP HOLDING...");
    } else if ((s_reset_cancel_until_ms != 0U) && (m->now_ms < s_reset_cancel_until_ms)) {
        ui_text6(1U, 56U, "CANCELLED");
    } else {
        ui_text6(1U, 56U, "K3 HOLD 1S: RESET");
    }
}

typedef void (*UiRenderFn_t)(const UiModel_t *m);

void UI_Render(const UiModel_t *m)
{
    static const UiRenderFn_t handlers[5] = {
        ui_render_home, ui_render_scope, ui_render_log,
        ui_render_system, ui_render_fault
    };

    if (m == 0) {
        return;
    }
    if (s_rendered_page != s_page) {
        BSP_OLED_Clear();               /* 换页清屏并强制下次整帧（Fill 内部 MarkAllDirty） */
        s_rendered_page = s_page;
    }
    if (s_page <= UI_PAGE_FAULT) {
        handlers[s_page](m);
    } else {
        ui_render_home(m);
    }
}

/* ============================================================================
 * 采集（只读数据源）
 * ========================================================================== */

void UI_Collect(UiModel_t *m)
{
    BSP_UART_Stats_t st;

    if (m == 0) {
        return;
    }
    m->vout_mv = CTRL_PI_GetVoutMv();
    m->iout_ma = CTRL_PI_GetIoutMa();
    m->vref_mv = CTRL_PI_GetVrefMv();
    m->power_mw = ((uint32_t)m->vout_mv * (uint32_t)m->iout_ma) / 1000U;
    m->temp_deci_c = CALIB_NtcTempDeciC(BSP_ADC_GetNTCRaw());
    m->state = (uint8_t)APP_STATE_Get();
    m->fault_code = PROTECT_GetFaultCode();
    m->last_fault = APP_STATE_GetFaultCode();
    m->retry_count = APP_STATE_GetRetryCount();
    m->current_limit = PROTECT_IsCurrentLimit();
    m->temp_alarm = PROTECT_IsTempAlarm();
    m->now_ms = BSP_Tick_GetMs();
    m->adc_conv_count = BSP_ADC_GetConvCount();
    BSP_UART_GetStats(&st);
    m->uart_err_count = st.err_ore + st.err_fe + st.err_ne + st.err_pe + st.overflow;
    m->uid32 = BSP_GetUID32();
    m->cal_vg_permille = CALIB_GetVGainPermille();
    m->cal_ig_permille = CALIB_GetIGainPermille();
    m->cal_izero = CALIB_GetIZero();
    m->duty = CTRL_PI_GetDuty();
    m->fault_count = PROTECT_GetFaultCount();
    m->oled_err_count = BSP_OLED_GetErrorCount();
    m->i_valid = CALIB_IsIValid();
}

/* ============================================================================
 * 交互动作（Service 层内部使用）
 * ========================================================================== */

static void ui_adjust_vref(int16_t delta)
{
    int32_t v = (int32_t)CTRL_PI_GetVrefMv() + (int32_t)delta;

    if (v < 3300) {
        v = 3300;
    } else if (v > 5000) {
        v = 5000;
    }
    CTRL_PI_SetVrefMv((uint16_t)v);
}

static void ui_adjust_bright(int8_t dir)
{
    int16_t lvl = (int16_t)s_bright_level + (int16_t)dir;

    if (lvl < 1) {
        lvl = 1;
    } else if (lvl > 5) {
        lvl = 5;
    }
    if ((uint8_t)lvl != s_bright_level) {
        s_bright_level = (uint8_t)lvl;
        BSP_OLED_SetContrast(s_bright_map[s_bright_level - 1U]);
    }
}

static void ui_log_scroll(int8_t dir)
{
    uint8_t max_top;
    int16_t top;

    max_top = (s_log_count > UI_LOG_VISIBLE) ? (uint8_t)(s_log_count - UI_LOG_VISIBLE) : 0U;
    top = (int16_t)s_log_top + (int16_t)dir;
    if (top < 0) {
        top = 0;
    } else if (top > (int16_t)max_top) {
        top = (int16_t)max_top;
    }
    if ((uint8_t)top != s_log_top) {
        s_log_top = (uint8_t)top;
        s_dirty = 1U;
    }
}

static void ui_sys_scroll(int8_t dir)
{
    int16_t top = (int16_t)s_sys_top + (int16_t)dir;

    if (top < 0) {
        top = 0;
    } else if (top > (int16_t)UI_SYS_TOP_MAX) {
        top = (int16_t)UI_SYS_TOP_MAX;
    }
    if ((uint8_t)top != s_sys_top) {
        s_sys_top = (uint8_t)top;
        s_dirty = 1U;
    }
}

static void ui_sys_begin_edit(uint32_t now)
{
    (void)now;
    s_edit_bright_backup = s_bright_level;
    s_sys_edit = 1U;
    s_repeat_key = 0U;
    s_hint = 0;
    s_hint_until_ms = 0U;
    s_dirty = 1U;
}

static void ui_sys_save(uint32_t now)
{
    s_sys_edit = 0U;
    s_repeat_key = 0U;
    ui_hint_set("SAVED", now);
}

static void ui_sys_cancel(uint32_t now)
{
    s_bright_level = s_edit_bright_backup;
    BSP_OLED_SetContrast(s_bright_map[s_bright_level - 1U]);
    s_sys_edit = 0U;
    s_repeat_key = 0U;
    ui_hint_set("CANCELLED", now);
}

static uint8_t ui_fault_active(void)
{
    if ((PROTECT_GetFaultCode() != 0U) || (APP_STATE_Get() >= APP_STATE_FAULT_RETRY)) {
        return 1U;
    }
    return 0U;
}

static void ui_page_set(uint8_t page)
{
    s_page = page;
    s_repeat_key = 0U;
    s_hint = 0;
    s_hint_until_ms = 0U;
    s_dirty = 1U;
}

static void ui_page_next(void)
{
    uint8_t next;

    if (s_sys_edit != 0U) {
        return;
    }
    switch (s_page) {
    case UI_PAGE_HOME:   next = UI_PAGE_SCOPE;  break;
    case UI_PAGE_SCOPE:  next = UI_PAGE_LOG;    break;
    case UI_PAGE_LOG:    next = UI_PAGE_SYSTEM; break;
    case UI_PAGE_SYSTEM: next = UI_PAGE_HOME;   break;
    default:             return;
    }
    ui_page_set(next);
}

/* 故障自动抢占；故障清除（自动重试成功或人工复位）后回主页 */
static void ui_page_update(void)
{
    if (ui_fault_active() != 0U) {
        if (s_page != UI_PAGE_FAULT) {
            s_page = UI_PAGE_FAULT;
            s_repeat_key = 0U;
            s_sys_edit = 0U;
            s_hint = 0;
            s_hint_until_ms = 0U;
            s_dirty = 1U;
        }
    } else if (s_page == UI_PAGE_FAULT) {
        s_page = UI_PAGE_HOME;
        s_reset_hold = 0U;
        s_reset_cancel_until_ms = 0U;
        s_dirty = 1U;
    }
}

static void ui_start_reset_hold(uint32_t now)
{
    s_reset_hold = 1U;
    s_reset_start_ms = now;
    s_reset_deadline_ms = now + UI_RESET_HOLD_MS;
    s_reset_cancel_until_ms = 0U;
    s_dirty = 1U;
}

static void ui_cancel_reset_hold(uint32_t now)
{
    s_reset_hold = 0U;
    s_reset_cancel_until_ms = now + UI_CANCEL_SHOW_MS;
    s_dirty = 1U;
}

static void ui_repeat_start(uint8_t key, uint32_t now)
{
    s_repeat_key = key;
    s_repeat_next_ms = now;
}

static void ui_repeat_stop(uint8_t key)
{
    if (s_repeat_key == key) {
        s_repeat_key = 0U;
    }
}

static void ui_repeat_tick(uint32_t now)
{
    if (s_repeat_key == 0U) {
        return;
    }
    if (BSP_Key_GetLevel((uint8_t)(s_repeat_key - 1U)) != 0U) {
        s_repeat_key = 0U;
        return;
    }
    if (now < s_repeat_next_ms) {
        return;
    }
    s_repeat_next_ms = now + UI_REPEAT_MS;

    if (s_page == UI_PAGE_HOME) {
        ui_adjust_vref((s_repeat_key == 1U) ? 100 : -100);
        s_set_edit_until_ms = now + UI_P0_EDIT_MS;
        s_dirty = 1U;
    } else if (s_page == UI_PAGE_SYSTEM) {
        if (s_sys_edit != 0U) {
            ui_adjust_bright((s_repeat_key == 1U) ? 1 : -1);
        } else {
            ui_sys_scroll((s_repeat_key == 1U) ? -1 : 1);
        }
        s_dirty = 1U;
    } else {
        s_repeat_key = 0U;
    }
}

static void ui_reset_tick(uint32_t now)
{
    if (s_reset_hold == 0U) {
        return;
    }
    if (now < s_reset_deadline_ms) {
        return;
    }
    if (BSP_Key_GetLevel(2U) == 0U) {
        AppStartResult_e r;

        APP_STATE_Reset();
        r = APP_STATE_RequestStart();     /* 恢复 v3.0 行为，符合 SRS SW-27 */
        if (r != APP_START_OK) {
            ui_hint_set(ui_start_hint(r), now);   /* 复位后仍被拒：HOME 可见 */
        }
        s_reset_hold = 0U;
        s_reset_cancel_until_ms = 0U;
        s_page = UI_PAGE_HOME;
    } else {
        s_reset_hold = 0U;
    }
    s_dirty = 1U;
}

static void ui_trend_tick(uint32_t now)
{
    uint16_t vn;
    uint16_t in;
    uint16_t v_mv;
    uint16_t i_ma;

    if ((now - s_trend_last_ms) < 500U) {
        return;
    }
    s_trend_last_ms = now;
    v_mv = CTRL_PI_GetVoutMv();
    if (v_mv > UI_SCOPE_V_MIN_MV) {
        vn = (uint16_t)((v_mv - UI_SCOPE_V_MIN_MV) / UI_SCOPE_V_DIV);
    } else {
        vn = 0U;
    }
    if (vn > 255U) {
        vn = 255U;
    }
    i_ma = CTRL_PI_GetIoutMa();
    in = (uint16_t)(i_ma / UI_SCOPE_I_DIV);
    if (in > 255U) {
        in = 255U;
    }
    s_trend_v[s_trend_head] = (uint8_t)vn;
    s_trend_i[s_trend_head] = (uint8_t)in;
    s_trend_head = (uint8_t)((s_trend_head + 1U) % UI_TREND_POINTS);
    if (s_trend_count < UI_TREND_POINTS) {
        s_trend_count++;
    }
    if (s_page == UI_PAGE_SCOPE) {
        s_dirty = 1U;
    }
}

/* 故障日志入队：仅主循环 10 ms 节拍调用（不在 ISR 中） */
static void ui_fault_log_tick(const UiModel_t *m)
{
    UiFaultLog_t *le;

    if (m->fault_code == 0U) {
        s_log_last_code = 0U;
        return;
    }
    if (m->fault_code == s_log_last_code) {
        return;
    }
    s_log_last_code = m->fault_code;
    le = &s_log[s_log_head];
    le->code = m->fault_code;
    le->t_ms = m->now_ms;
    le->i_ma = m->iout_ma;
    s_log_head = (uint8_t)((s_log_head + 1U) % UI_FAULT_LOG_MAX);
    if (s_log_count < UI_FAULT_LOG_MAX) {
        s_log_count++;
    }
    s_log_top = 0U;
    s_pf_v_mv = m->vout_mv;
    s_pf_i_ma = m->iout_ma;
    s_pf_temp = m->temp_deci_c;
    s_pf_valid = 1U;
    if (s_page == UI_PAGE_LOG) {
        s_dirty = 1U;
    }
}

/* ============================================================================
 * 按键分发
 * ========================================================================== */

static void ui_home_start_stop(uint32_t now)
{
    AppState_e st = APP_STATE_Get();
    AppStartResult_e r;

    if ((st >= APP_STATE_SOFT_START) && (st <= APP_STATE_RUN)) {
        APP_STATE_RequestStop();
    } else if (st == APP_STATE_DISABLED) {
        r = APP_STATE_RequestStart();
        if (r != APP_START_OK) {
            ui_hint_set(ui_start_hint(r), now);   /* 被拒原因回显到 HOME 提示栏 */
        }
    }
    s_dirty = 1U;
}

static void ui_confirm(uint32_t now)
{
    switch (s_page) {
    case UI_PAGE_SCOPE:
        s_trend_head = 0U;
        s_trend_count = 0U;
        ui_hint_set("CLEARED", now);
        s_dirty = 1U;
        break;
    case UI_PAGE_LOG:
        ui_hint_set("READ ONLY", now);
        break;
    case UI_PAGE_SYSTEM:
        if (s_sys_edit != 0U) {
            ui_sys_save(now);
        } else {
            ui_sys_begin_edit(now);
        }
        break;
    default:
        break;
    }
}

static void ui_back(uint32_t now)
{
    if ((s_page == UI_PAGE_SYSTEM) && (s_sys_edit != 0U)) {
        ui_sys_cancel(now);
        return;
    }
    if (s_page != UI_PAGE_HOME) {
        ui_page_set(UI_PAGE_HOME);
    }
}

static void ui_k12_press(uint8_t key, uint32_t now)
{
    if (s_page == UI_PAGE_HOME) {
        ui_adjust_vref((key == 0U) ? 100 : -100);
        s_set_edit_until_ms = now + UI_P0_EDIT_MS;
        s_dirty = 1U;
    } else if (s_page == UI_PAGE_SCOPE) {
        s_trend_mode = (key == 0U) ? 0U : 1U;
        s_dirty = 1U;
    } else if (s_page == UI_PAGE_LOG) {
        ui_log_scroll((key == 0U) ? 1 : -1);
    } else if (s_page == UI_PAGE_SYSTEM) {
        if (s_sys_edit != 0U) {
            ui_adjust_bright((key == 0U) ? 1 : -1);
            s_dirty = 1U;
        } else {
            ui_sys_scroll((key == 0U) ? -1 : 1);
        }
    }
}

static void ui_k12_long(uint8_t key, uint32_t now)
{
    if ((s_page == UI_PAGE_HOME) || (s_page == UI_PAGE_SYSTEM)) {
        ui_repeat_start((uint8_t)(key + 1U), now);
    }
}

static void ui_key_fault(uint8_t key, uint8_t evt, uint32_t now)
{
    if (key != 2U) {
        return;                         /* 故障页只响应 K3 */
    }
    if (evt == BTN_EVT_LONG) {
        ui_start_reset_hold(now);
    } else if ((evt == BTN_EVT_RELEASE) && (s_reset_hold != 0U)) {
        ui_cancel_reset_hold(now);
    }
    /* K3 CLICK 无效 */
}

void UI_HandleKeyEvent(const Event_t *e)
{
    uint32_t now;
    uint8_t key;
    uint8_t evt;

    if ((e == 0) || (e->src != EVT_SRC_KEY)) {
        return;
    }
    evt = e->evt;
    key = e->id;
    if (evt == BTN_EVT_DOUBLE) {
        return;
    }
    now = BSP_Tick_GetMs();
    ui_page_update();

    if (s_page == UI_PAGE_FAULT) {
        ui_key_fault(key, evt, now);
        return;
    }

    if (key == 2U) {                    /* KEY_3：唯一翻页键 */
        if (evt == BTN_EVT_CLICK) {
            ui_page_next();
        } else if (evt == BTN_EVT_LONG) {
            ui_confirm(now);
        }
        return;
    }
    if (key == 3U) {                    /* KEY_4：首页启停 / 长按返回 */
        if (evt == BTN_EVT_CLICK) {
            if (s_page == UI_PAGE_HOME) {
                ui_home_start_stop(now);
            }
        } else if (evt == BTN_EVT_LONG) {
            ui_back(now);
        }
        return;
    }

    if (evt == BTN_EVT_PRESS) {
        ui_k12_press(key, now);
    } else if (evt == BTN_EVT_LONG) {
        ui_k12_long(key, now);
    } else if (evt == BTN_EVT_RELEASE) {
        ui_repeat_stop((uint8_t)(key + 1U));
    }
}

/* ============================================================================
 * 初始化与任务调度
 * ========================================================================== */

static uint32_t ui_page_interval(void)
{
    switch (s_page) {
    case UI_PAGE_HOME:   return 100U;
    case UI_PAGE_SCOPE:  return 500U;
    case UI_PAGE_LOG:    return 200U;
    case UI_PAGE_SYSTEM: return (s_sys_edit != 0U) ? 100U : 200U;
    case UI_PAGE_FAULT:  return (s_reset_hold != 0U) ? 50U : 100U;
    default:             return 100U;
    }
}

void UI_Init(void)
{
    /* 静态存储区由 C 启动代码清零；这里只设置非零初值 */
    s_page = UI_PAGE_HOME;
    s_rendered_page = 0xFFU;
    s_dirty = 1U;
    s_bright_level = 3U;
    s_sys_top = 0U;
    s_sys_edit = 0U;
    s_hint = 0;
    s_hint_until_ms = 0U;
    s_reset_hold = 0U;
    s_pf_temp = NTC_TEMP_INVALID;
    s_oled_retry_ms = 0U;

    BSP_OLED_Init();
    if (BSP_OLED_IsReady() != 0U) {
        BSP_OLED_SetContrast(s_bright_map[s_bright_level - 1U]);
    }
    BSP_OLED_MarkAllDirty();
    s_last_err_count = BSP_OLED_GetErrorCount();
}

void UI_Task(void)
{
    UiModel_t m;
    uint32_t now;

    now = BSP_Tick_GetMs();

    ui_repeat_tick(now);

    if ((s_set_edit_until_ms != 0U) && (now >= s_set_edit_until_ms)) {
        s_set_edit_until_ms = 0U;
        s_dirty = 1U;
    }
    if ((s_hint_until_ms != 0U) && (now >= s_hint_until_ms)) {
        s_hint = 0;
        s_hint_until_ms = 0U;
        s_dirty = 1U;
    }

    ui_reset_tick(now);
    ui_page_update();
    ui_trend_tick(now);

    UI_Collect(&m);
    ui_fault_log_tick(&m);

    if ((now - s_last_draw_ms) >= ui_page_interval()) {
        s_dirty = 1U;
    }

    if (s_dirty == 0U) {
        return;
    }

    /* OLED 故障不永久放弃：每 UI_OLED_RETRY_MS 重探测一次。
     * 采集/趋势/日志/脏页在故障期间照常更新，只跳过渲染；
     * 无屏重探测先做一次地址应答（仅几毫秒），探测失败不 Init，
     * 每 5 s 一次，远小于 2 s 看门狗。 */
    if (s_oled_failed != 0U) {
        uint32_t err_before;

        if ((now - s_oled_retry_ms) < UI_OLED_RETRY_MS) {
            return;                     /* 未到期，本轮不碰 OLED */
        }
        s_oled_failed = 0U;
        s_busy_since_ms = 0U;
        s_oled_retry_ms = now;
        err_before = BSP_OLED_GetErrorCount();
        if (BSP_OLED_IsReady() == 0U) {
            /* 无屏：先探测设备是否在线，在线才做完整 Init（上电序列+清屏） */
            if (BSP_OLED_Probe() == 0U) {
                s_oled_failed = 1U;
                s_oled_retry_ms = now;
                return;
            }
            BSP_OLED_Init();
            BSP_OLED_MarkAllDirty();
        }
        s_last_err_count = BSP_OLED_GetErrorCount();
        s_dirty = 1U;
        /* 恢复后仍不就绪，或重探测期间错误计数增加：视为仍故障 */
        if ((BSP_OLED_IsReady() == 0U) || (s_last_err_count != err_before)) {
            s_oled_failed = 1U;
            s_oled_retry_ms = now;
            return;
        }
    } else if ((BSP_OLED_IsReady() == 0U) ||
               (BSP_OLED_GetErrorCount() != s_last_err_count)) {
        s_oled_failed = 1U;
        s_oled_retry_ms = now;
        return;
    }
    if (BSP_OLED_IsBusy() != 0U) {
        if (s_busy_since_ms == 0U) {
            s_busy_since_ms = now;
        } else if ((now - s_busy_since_ms) >= 100U) {
            s_oled_failed = 1U;
            s_oled_retry_ms = now;
        }
        return;
    }
    s_busy_since_ms = 0U;

    UI_Render(&m);
    s_dirty = 0U;
    s_last_draw_ms = now;
    (void)BSP_OLED_RefreshDirtyDMA();   /* 启动 DMA 后立即返回，同轮不再绘制 */
}
