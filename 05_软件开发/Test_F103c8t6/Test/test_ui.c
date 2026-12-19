#include "test_ui.h"
#include "test_app.h"
#include "test_mcu.h"
#include "test_key.h"
#include "test_led.h"
#include "test_ntc.h"
#include "test_util.h"
#include "bsp_oled.h"
#include "bsp_uart.h"
#include "bsp_tick.h"

#define UI_PAGE_COUNT          4U
#define UI_DASH_PERIOD_MS      200U
#define UI_PATTERN_PERIOD_MS   70U

static uint8_t  s_page;
static uint8_t  s_ready;
static uint8_t  s_need_redraw;
static uint32_t s_last_draw_ms;
static uint32_t s_refresh_ms;
static uint32_t s_frames;

static void ui_draw_status_line(uint8_t line, const char *left, TestRes_t res)
{
    uint8_t y = (uint8_t)(line * 8U);

    BSP_OLED_ShowStringSmall(0U, y, left);
    BSP_OLED_ShowStringSmall(104U, y, TestRes_Name(res));
}

static void ui_draw_dashboard(void)
{
    const TestReport_t *rep = Test_App_GetReport();
    const MCU_Info_t *mcu = MCU_Test_GetInfo();
    const NTC_Info_t *ntc = NTC_Test_GetInfo();
    BSP_UART_Stats_t ust;
    char buf[24];
    uint32_t errs;
    uint8_t i;

    BSP_OLED_Clear();

    BSP_OLED_ShowStringSmall(0U, 0U, "BUCK HW TEST  v1.0");

    /* L1: MCU */
    Str_Copy(buf, "MCU ", sizeof(buf));
    Str_AppendUInt(buf, mcu->hclk_hz / 1000000UL, sizeof(buf));
    Str_Append(buf, "MHz", sizeof(buf));
    ui_draw_status_line(1U, buf, rep->mcu);

    /* L2: OLED */
    Str_Copy(buf, "OLED 0x3C ", sizeof(buf));
    Str_AppendUInt(buf, s_refresh_ms, sizeof(buf));
    Str_Append(buf, "ms", sizeof(buf));
    ui_draw_status_line(2U, buf, rep->oled);

    /* L3: KEY（去抖后按下状态） */
    Str_Copy(buf, "KEY 1-4 ", sizeof(buf));
    for (i = 0U; i < KEY_COUNT; i++) {
        Str_AppendChar(buf, (KEY_Test_IsDown(i) != 0U) ? '1' : '0', sizeof(buf));
    }
    ui_draw_status_line(3U, buf, rep->key);

    /* L4: LED */
    Str_Copy(buf, "LED R:", sizeof(buf));
    Str_AppendChar(buf, (LED_Test_GetState(0U) != 0U) ? '1' : '0', sizeof(buf));
    Str_Append(buf, " F:", sizeof(buf));
    Str_AppendChar(buf, (LED_Test_GetState(1U) != 0U) ? '1' : '0', sizeof(buf));
    Str_Append(buf, " C:", sizeof(buf));
    Str_AppendChar(buf, (LED_Test_GetState(2U) != 0U) ? '1' : '0', sizeof(buf));
    ui_draw_status_line(4U, buf, rep->led);

    /* L5: NTC */
    if ((ntc->flags & NTC_FLAG_OPEN) != 0U) {
        Str_Copy(buf, "NTC OPEN ", sizeof(buf));
        Str_AppendUInt(buf, ntc->raw, sizeof(buf));
    } else if ((ntc->flags & NTC_FLAG_SHORT) != 0U) {
        Str_Copy(buf, "NTC SHORT ", sizeof(buf));
        Str_AppendUInt(buf, ntc->raw, sizeof(buf));
    } else if (ntc->valid == 0U) {
        Str_Copy(buf, "NTC NO DATA", sizeof(buf));
    } else {
        Str_Copy(buf, "NTC ", sizeof(buf));
        Str_AppendFixed(buf, ntc->temp_dc, 1U, sizeof(buf));
        Str_Append(buf, "C ", sizeof(buf));
        Str_AppendUInt(buf, ntc->raw, sizeof(buf));
    }
    ui_draw_status_line(5U, buf, rep->ntc);

    /* L6: UART */
    BSP_UART_GetStats(&ust);
    errs = ust.err_ore + ust.err_fe + ust.err_ne + ust.err_pe + ust.overflow;
    Str_Copy(buf, "UART R:", sizeof(buf));
    Str_AppendUInt(buf, ust.rx_bytes, sizeof(buf));
    Str_Append(buf, " E", sizeof(buf));
    Str_AppendUInt(buf, errs, sizeof(buf));
    ui_draw_status_line(6U, buf, rep->uart);

    /* L7: 按键提示 */
    BSP_OLED_ShowStringSmall(0U, 56U, "1:< 2:> 3:scan 4:LED");
}

static void ui_draw_keys(void)
{
    char buf[24];
    uint8_t i;
    uint8_t raw;

    BSP_OLED_Clear();
    BSP_OLED_ShowStringSmall(0U, 0U, "KEY TEST (K3 rescan)");

    for (i = 0U; i < KEY_COUNT; i++) {
        Str_Copy(buf, "K", sizeof(buf));
        Str_AppendUInt(buf, (uint32_t)i + 1U, sizeof(buf));
        Str_AppendChar(buf, ':', sizeof(buf));
        Str_AppendChar(buf, (KEY_Test_IsDown(i) != 0U) ? '1' : '0', sizeof(buf));
        Str_Append(buf, "  C:", sizeof(buf));
        Str_AppendUInt(buf, KEY_Test_GetClick(i), sizeof(buf));
        Str_Append(buf, " D:", sizeof(buf));
        Str_AppendUInt(buf, KEY_Test_GetDouble(i), sizeof(buf));
        Str_Append(buf, " L:", sizeof(buf));
        Str_AppendUInt(buf, KEY_Test_GetLong(i), sizeof(buf));
        BSP_OLED_ShowStringSmall(0U, (uint8_t)((i + 1U) * 8U), buf);
    }

    raw = KEY_Test_RawMask();
    Str_Copy(buf, "RAW ", sizeof(buf));
    for (i = 0U; i < KEY_COUNT; i++) {
        Str_AppendChar(buf, (((raw >> i) & 1U) != 0U) ? '1' : '0', sizeof(buf));
    }
    BSP_OLED_ShowStringSmall(0U, 40U, buf);

    Str_Copy(buf, "LAST: ", sizeof(buf));
    Str_Append(buf, KEY_Test_LastEvent(), sizeof(buf));
    BSP_OLED_ShowStringSmall(0U, 48U, buf);

    BSP_OLED_ShowStringSmall(0U, 56U, "1:< 2:> 3:scan 4:LED");
}

static void ui_draw_ntc(void)
{
    const NTC_Info_t *n = NTC_Test_GetInfo();
    char buf[24];

    BSP_OLED_Clear();
    BSP_OLED_ShowStringSmall(0U, 0U, "NTC TEMP (PA5)");

    if ((n->valid != 0U) &&
        ((n->flags & (NTC_FLAG_OPEN | NTC_FLAG_SHORT | NTC_FLAG_TIMEOUT)) == 0U)) {
        Str_Copy(buf, "", sizeof(buf));
        Str_AppendFixed(buf, n->temp_dc, 1U, sizeof(buf));
        Str_Append(buf, " C", sizeof(buf));
    } else {
        Str_Copy(buf, "--.- C", sizeof(buf));
    }
    BSP_OLED_ShowStringLarge(31U, 10U, buf);

    Str_Copy(buf, "RAW ", sizeof(buf));
    Str_AppendUInt(buf, n->raw, sizeof(buf));
    Str_Append(buf, " MV ", sizeof(buf));
    Str_AppendUInt(buf, n->mv, sizeof(buf));
    BSP_OLED_ShowStringSmall(0U, 30U, buf);

    Str_Copy(buf, "R ", sizeof(buf));
    Str_AppendUInt(buf, n->r_ohm, sizeof(buf));
    Str_Append(buf, " OHM", sizeof(buf));
    BSP_OLED_ShowStringSmall(0U, 38U, buf);

    Str_Copy(buf, "MIN ", sizeof(buf));
    Str_AppendUInt(buf, n->raw_min, sizeof(buf));
    Str_Append(buf, " MAX ", sizeof(buf));
    Str_AppendUInt(buf, n->raw_max, sizeof(buf));
    BSP_OLED_ShowStringSmall(0U, 46U, buf);

    Str_Copy(buf, "FLAG ", sizeof(buf));
    if (n->flags == 0U) {
        Str_Append(buf, "OK", sizeof(buf));
    } else {
        Str_Append(buf, "0x", sizeof(buf));
        Str_AppendHex(buf, n->flags, 2U, sizeof(buf));
    }
    Str_Append(buf, " 80C:", sizeof(buf));
    Str_AppendUInt(buf, NTC_TH_80C_CODE, sizeof(buf));
    BSP_OLED_ShowStringSmall(0U, 54U, buf);
}

static void ui_draw_pattern(void)
{
    char buf[24];
    uint8_t row;
    uint8_t col;
    uint8_t bar_x;

    BSP_OLED_Clear();
    BSP_OLED_DrawRect(0U, 0U, 127U, 63U, 1U);
    BSP_OLED_ShowStringSmall(19U, 4U, "OLED TEST 0x3C");

    /* 棋盘格 14x3 个 8px 方块 */
    for (row = 0U; row < 3U; row++) {
        for (col = 0U; col < 14U; col++) {
            if (((row + col) & 1U) == 0U) {
                uint8_t x = (uint8_t)(8U + (col * 8U));
                uint8_t y = (uint8_t)(16U + (row * 8U));
                BSP_OLED_FillRect(x, y, (uint8_t)(x + 7U), (uint8_t)(y + 7U), 1U);
            }
        }
    }

    /* 移动条：每帧右移 4px，循环 */
    bar_x = (uint8_t)(8U + ((s_frames * 4U) % 108U));
    BSP_OLED_FillRect(bar_x, 44U, (uint8_t)(bar_x + 3U), 47U, 1U);

    Str_Copy(buf, "FRAME ", sizeof(buf));
    Str_AppendUInt(buf, s_frames, sizeof(buf));
    Str_Append(buf, "  ", sizeof(buf));
    Str_AppendUInt(buf, s_refresh_ms, sizeof(buf));
    Str_Append(buf, "MS", sizeof(buf));
    BSP_OLED_ShowStringSmall(8U, 52U, buf);
}

void UI_Init(void)
{
    s_page = 0U;
    s_need_redraw = 1U;
    s_last_draw_ms = 0U;
    s_refresh_ms = 0U;
    s_frames = 0U;
    BSP_OLED_Init();
    s_ready = BSP_OLED_IsReady();
}

void UI_Reinit(void)
{
    BSP_OLED_Init();
    s_ready = BSP_OLED_IsReady();
    s_need_redraw = 1U;
}

void UI_ForceRedraw(void)
{
    s_need_redraw = 1U;
}

void UI_SetPage(uint8_t page)
{
    if (page < UI_PAGE_COUNT) {
        s_page = page;
        s_need_redraw = 1U;
    }
}

void UI_NextPage(void)
{
    s_page = (uint8_t)((s_page + 1U) % UI_PAGE_COUNT);
    s_need_redraw = 1U;
}

void UI_PrevPage(void)
{
    s_page = (uint8_t)((s_page + UI_PAGE_COUNT - 1U) % UI_PAGE_COUNT);
    s_need_redraw = 1U;
}

uint8_t UI_GetPage(void)
{
    return s_page;
}

uint8_t UI_IsOledReady(void)
{
    return s_ready;
}

uint32_t UI_GetRefreshMs(void)
{
    return s_refresh_ms;
}

uint32_t UI_GetFrames(void)
{
    return s_frames;
}

void UI_Task(uint32_t now_ms)
{
    uint32_t period;
    uint32_t t0;
    uint32_t err_before;

    if (s_ready == 0U) {
        return;
    }

    period = (s_page == 3U) ? UI_PATTERN_PERIOD_MS : UI_DASH_PERIOD_MS;
    if ((s_need_redraw == 0U) && ((uint32_t)(now_ms - s_last_draw_ms) < period)) {
        return;
    }
    s_last_draw_ms = now_ms;
    s_need_redraw = 0U;

    switch (s_page) {
    case 0U:
        ui_draw_dashboard();
        break;
    case 1U:
        ui_draw_keys();
        break;
    case 2U:
        ui_draw_ntc();
        break;
    default:
        ui_draw_pattern();
        break;
    }

    err_before = BSP_OLED_GetErrorCount();
    t0 = BSP_Tick_GetMs();
    BSP_OLED_Refresh();
    s_refresh_ms = BSP_Tick_GetMs() - t0;
    s_frames++;

    if (BSP_OLED_GetErrorCount() != err_before) {
        /* 刷新过程中出现 I2C 错误：停止继续刷屏，避免反复超时阻塞主循环。
         * 排查接线后可执行 oled init 或重新上电恢复。 */
        s_ready = 0U;
    }
}
