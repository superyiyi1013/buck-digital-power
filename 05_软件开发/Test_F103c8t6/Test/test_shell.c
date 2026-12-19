#include "test_shell.h"
#include "test_app.h"
#include "test_mcu.h"
#include "test_key.h"
#include "test_led.h"
#include "test_ntc.h"
#include "test_ui.h"
#include "test_util.h"
#include "bsp_uart.h"
#include "bsp_oled.h"
#include "bsp_tick.h"
#include <string.h>

#define SHELL_LINE_MAX      64U
#define SHELL_ECHO_WINDOW   10000U   /* echo 模式 10 s 后自动退出，避免无法恢复命令行 */

static char     s_line[SHELL_LINE_MAX];
static uint8_t  s_len;
static uint8_t  s_echo_on;
static uint32_t s_echo_until;
static uint8_t  s_key_mon;

static void to_lower(char *s)
{
    while (*s != '\0') {
        if ((*s >= 'A') && (*s <= 'Z')) {
            *s = (char)(*s - 'A' + 'a');
        }
        s++;
    }
}

static uint8_t parse_u32(const char *s, uint32_t *out)
{
    uint32_t v = 0U;
    uint8_t any = 0U;

    if ((s == 0) || (out == 0)) {
        return 0U;
    }
    while (*s != '\0') {
        if ((*s < '0') || (*s > '9')) {
            return 0U;
        }
        v = (v * 10U) + (uint32_t)(*s - '0');
        any = 1U;
        s++;
    }
    if (any == 0U) {
        return 0U;
    }
    *out = v;
    return 1U;
}

static char *shell_next_token(char **pp)
{
    char *p = *pp;
    char *start;

    while ((*p == ' ') || (*p == '\t')) {
        p++;
    }
    if (*p == '\0') {
        *pp = p;
        return 0;
    }
    start = p;
    while ((*p != '\0') && (*p != ' ') && (*p != '\t')) {
        p++;
    }
    if (*p != '\0') {
        *p = '\0';
        p++;
    }
    *pp = p;
    return start;
}

static void cmd_help(void)
{
    BSP_UART_SendString("=== BUCK HW TEST v1.0 commands ===\r\n");
    BSP_UART_SendString("help                 this list\r\n");
    BSP_UART_SendString("stat                 all test status + live snapshot\r\n");
    BSP_UART_SendString("scan                 re-run auto checks (MCU/OLED/KEY/NTC)\r\n");
    BSP_UART_SendString("mcu                  clock / reset cause / flash / UID / tick\r\n");
    BSP_UART_SendString("ntc                  sample NTC: raw, mV, R, T, flags\r\n");
    BSP_UART_SendString("oled [test|init]     OLED status; test -> pattern page; init -> re-init\r\n");
    BSP_UART_SendString("key [mon on|off]     key snapshot; mon prints key events\r\n");
    BSP_UART_SendString("led <run|fault|comm|all> <on|off|blink>   manual LED test\r\n");
    BSP_UART_SendString("page <0-3>           OLED page: 0 dash 1 key 2 ntc 3 pattern\r\n");
    BSP_UART_SendString("echo <on|off>        raw byte echo test (auto off after 10 s)\r\n");
    BSP_UART_SendString("ping <n>             send n numbered lines + checksum (n=1..200)\r\n");
    BSP_UART_SendString("clr                  clear key event counters\r\n");
    BSP_UART_SendString("=== pins ===\r\n");
    BSP_UART_SendString("OLED: PB6/PB7 I2C1 0x3C | KEY: PC13/14/15, PA2 (low=down)\r\n");
    BSP_UART_SendString("LED: PB3 RUN(green) PB4 FAULT PB5 COMM (low=on)\r\n");
    BSP_UART_SendString("UART: PA9 TX / PA10 RX 115200-8-N-1 (H7) | SWD: PA13/14 (H1)\r\n");
    BSP_UART_SendString("NTC: PA5 ADC2_IN5 100k/B3950 | PA8/PB13/PB12 not driven\r\n");
    BSP_UART_SendString("keys: K1< K2> K3=scan K4=LED (act on release/SHORT, no 300ms wait)\r\n");
    BSP_UART_SendString("key events: DOWN/UP/SHORT/CLICK(300ms)/DOUBLE/LONG(500ms)/LONG_HOLD/LONG_UP\r\n");
}

static void cmd_stat(void)
{
    const TestReport_t *r = Test_App_GetReport();
    const MCU_Info_t *m = MCU_Test_GetInfo();
    const NTC_Info_t *n = NTC_Test_GetInfo();
    BSP_UART_Stats_t u;
    uint32_t errs;
    uint8_t raw;
    uint8_t i;
    char buf[192];

    BSP_UART_SendString("-- STAT --\r\n");

    /* MCU */
    Str_Copy(buf, "MCU : ", sizeof(buf));
    Str_Append(buf, TestRes_Name(r->mcu), sizeof(buf));
    Str_Append(buf, "  HCLK=", sizeof(buf));
    Str_AppendUInt(buf, m->hclk_hz / 1000000UL, sizeof(buf));
    Str_Append(buf, "MHz PCLK1=", sizeof(buf));
    Str_AppendUInt(buf, m->pclk1_hz / 1000000UL, sizeof(buf));
    Str_Append(buf, "MHz PCLK2=", sizeof(buf));
    Str_AppendUInt(buf, m->pclk2_hz / 1000000UL, sizeof(buf));
    Str_Append(buf, "MHz ADC/", sizeof(buf));
    Str_AppendUInt(buf, m->adc_div, sizeof(buf));
    Str_Append(buf, " RST=", sizeof(buf));
    Str_Append(buf, m->reset_str, sizeof(buf));
    Str_Append(buf, " FLASH=", sizeof(buf));
    Str_AppendUInt(buf, m->flash_kb, sizeof(buf));
    Str_Append(buf, "KB\r\n", sizeof(buf));
    BSP_UART_SendString(buf);

    /* OLED */
    Str_Copy(buf, "OLED: ", sizeof(buf));
    Str_Append(buf, TestRes_Name(r->oled), sizeof(buf));
    Str_Append(buf, "  ready=", sizeof(buf));
    Str_AppendUInt(buf, (uint32_t)BSP_OLED_IsReady(), sizeof(buf));
    Str_Append(buf, " err=", sizeof(buf));
    Str_AppendUInt(buf, BSP_OLED_GetErrorCount(), sizeof(buf));
    Str_Append(buf, " last=", sizeof(buf));
    Str_AppendUInt(buf, (uint32_t)BSP_OLED_GetLastError(), sizeof(buf));
    Str_Append(buf, " refresh=", sizeof(buf));
    Str_AppendUInt(buf, UI_GetRefreshMs(), sizeof(buf));
    Str_Append(buf, "ms page=", sizeof(buf));
    Str_AppendUInt(buf, (uint32_t)UI_GetPage(), sizeof(buf));
    Str_Append(buf, "\r\n", sizeof(buf));
    BSP_UART_SendString(buf);

    /* KEY */
    raw = KEY_Test_RawMask();
    Str_Copy(buf, "KEY : ", sizeof(buf));
    Str_Append(buf, TestRes_Name(r->key), sizeof(buf));
    Str_Append(buf, "  raw=", sizeof(buf));
    for (i = 0U; i < KEY_COUNT; i++) {
        Str_AppendChar(buf, (((raw >> i) & 1U) != 0U) ? '1' : '0', sizeof(buf));
    }
    Str_Append(buf, " click=", sizeof(buf));
    for (i = 0U; i < KEY_COUNT; i++) {
        Str_AppendUInt(buf, KEY_Test_GetClick(i), sizeof(buf));
        if ((i + 1U) < KEY_COUNT) {
            Str_AppendChar(buf, '/', sizeof(buf));
        }
    }
    Str_Append(buf, " dbl=", sizeof(buf));
    for (i = 0U; i < KEY_COUNT; i++) {
        Str_AppendUInt(buf, KEY_Test_GetDouble(i), sizeof(buf));
        if ((i + 1U) < KEY_COUNT) {
            Str_AppendChar(buf, '/', sizeof(buf));
        }
    }
    Str_Append(buf, " long=", sizeof(buf));
    for (i = 0U; i < KEY_COUNT; i++) {
        Str_AppendUInt(buf, KEY_Test_GetLong(i), sizeof(buf));
        if ((i + 1U) < KEY_COUNT) {
            Str_AppendChar(buf, '/', sizeof(buf));
        }
    }
    Str_Append(buf, "\r\n", sizeof(buf));
    BSP_UART_SendString(buf);

    /* LED */
    Str_Copy(buf, "LED : ", sizeof(buf));
    Str_Append(buf, TestRes_Name(r->led), sizeof(buf));
    Str_Append(buf, "  R=", sizeof(buf));
    Str_AppendUInt(buf, (uint32_t)LED_Test_GetState(0U), sizeof(buf));
    Str_Append(buf, " F=", sizeof(buf));
    Str_AppendUInt(buf, (uint32_t)LED_Test_GetState(1U), sizeof(buf));
    Str_Append(buf, " C=", sizeof(buf));
    Str_AppendUInt(buf, (uint32_t)LED_Test_GetState(2U), sizeof(buf));
    Str_Append(buf, "\r\n", sizeof(buf));
    BSP_UART_SendString(buf);

    /* UART */
    BSP_UART_GetStats(&u);
    errs = u.err_ore + u.err_fe + u.err_ne + u.err_pe + u.overflow;
    Str_Copy(buf, "UART: ", sizeof(buf));
    Str_Append(buf, TestRes_Name(r->uart), sizeof(buf));
    Str_Append(buf, "  rx=", sizeof(buf));
    Str_AppendUInt(buf, u.rx_bytes, sizeof(buf));
    Str_Append(buf, " tx=", sizeof(buf));
    Str_AppendUInt(buf, u.tx_bytes, sizeof(buf));
    Str_Append(buf, " err=", sizeof(buf));
    Str_AppendUInt(buf, errs, sizeof(buf));
    Str_Append(buf, " (ORE", sizeof(buf));
    Str_AppendUInt(buf, u.err_ore, sizeof(buf));
    Str_Append(buf, " FE", sizeof(buf));
    Str_AppendUInt(buf, u.err_fe, sizeof(buf));
    Str_Append(buf, " NE", sizeof(buf));
    Str_AppendUInt(buf, u.err_ne, sizeof(buf));
    Str_Append(buf, " PE", sizeof(buf));
    Str_AppendUInt(buf, u.err_pe, sizeof(buf));
    Str_Append(buf, ") ovf=", sizeof(buf));
    Str_AppendUInt(buf, u.overflow, sizeof(buf));
    Str_Append(buf, "\r\n", sizeof(buf));
    BSP_UART_SendString(buf);

    /* NTC */
    Str_Copy(buf, "NTC : ", sizeof(buf));
    Str_Append(buf, TestRes_Name(r->ntc), sizeof(buf));
    Str_Append(buf, "  raw=", sizeof(buf));
    Str_AppendUInt(buf, n->raw, sizeof(buf));
    Str_Append(buf, "(", sizeof(buf));
    Str_AppendUInt(buf, n->raw_min, sizeof(buf));
    Str_Append(buf, "..", sizeof(buf));
    Str_AppendUInt(buf, n->raw_max, sizeof(buf));
    Str_Append(buf, ") ", sizeof(buf));
    Str_AppendUInt(buf, n->mv, sizeof(buf));
    Str_Append(buf, "mV R=", sizeof(buf));
    Str_AppendUInt(buf, n->r_ohm, sizeof(buf));
    Str_Append(buf, " T=", sizeof(buf));
    if ((n->valid != 0U) &&
        ((n->flags & (NTC_FLAG_OPEN | NTC_FLAG_SHORT | NTC_FLAG_TIMEOUT)) == 0U)) {
        Str_AppendFixed(buf, n->temp_dc, 1U, sizeof(buf));
        Str_Append(buf, "C", sizeof(buf));
    } else {
        Str_Append(buf, "--", sizeof(buf));
    }
    Str_Append(buf, " flags=0x", sizeof(buf));
    Str_AppendHex(buf, n->flags, 2U, sizeof(buf));
    Str_Append(buf, "\r\n", sizeof(buf));
    BSP_UART_SendString(buf);

    /* SUM */
    Str_Copy(buf, "SUM : FAIL=", sizeof(buf));
    Str_AppendUInt(buf, r->fail_count, sizeof(buf));
    Str_Append(buf, " WARN=", sizeof(buf));
    Str_AppendUInt(buf, r->warn_count, sizeof(buf));
    Str_Append(buf, "\r\n", sizeof(buf));
    BSP_UART_SendString(buf);
}

static void cmd_scan(void)
{
    Test_App_RunScan();
    SHELL_PrintScanSummary();
    UI_ForceRedraw();
}

static void cmd_mcu(void)
{
    const MCU_Info_t *m = MCU_Test_GetInfo();
    char buf[160];

    BSP_UART_SendString("MCU: STM32F103C8T6 (Cortex-M3, LQFP48)\r\n");

    Str_Copy(buf, "RST: ", sizeof(buf));
    Str_Append(buf, m->reset_str, sizeof(buf));
    Str_Append(buf, "  CSR=0x", sizeof(buf));
    Str_AppendHex(buf, m->reset_csr, 8U, sizeof(buf));
    Str_Append(buf, "\r\n", sizeof(buf));
    BSP_UART_SendString(buf);

    Str_Copy(buf, "CLK: HSE_RDY=", sizeof(buf));
    Str_AppendUInt(buf, (uint32_t)m->hse_ready, sizeof(buf));
    Str_Append(buf, " SWS=", sizeof(buf));
    switch (m->sysclk_src) {
    case 0U: Str_Append(buf, "HSI", sizeof(buf)); break;
    case 1U: Str_Append(buf, "HSE", sizeof(buf)); break;
    case 2U: Str_Append(buf, "PLL", sizeof(buf)); break;
    default: Str_Append(buf, "?", sizeof(buf)); break;
    }
    Str_Append(buf, " HCLK=", sizeof(buf));
    Str_AppendUInt(buf, m->hclk_hz, sizeof(buf));
    Str_Append(buf, " PCLK1=", sizeof(buf));
    Str_AppendUInt(buf, m->pclk1_hz, sizeof(buf));
    Str_Append(buf, " PCLK2=", sizeof(buf));
    Str_AppendUInt(buf, m->pclk2_hz, sizeof(buf));
    Str_Append(buf, " ADC_DIV=", sizeof(buf));
    Str_AppendUInt(buf, m->adc_div, sizeof(buf));
    Str_Append(buf, "\r\n", sizeof(buf));
    BSP_UART_SendString(buf);

    Str_Copy(buf, "TICK: TIM4=", sizeof(buf));
    Str_AppendUInt(buf, m->tim4_ticks_1s, sizeof(buf));
    Str_Append(buf, "/1000ms SYS=", sizeof(buf));
    Str_AppendUInt(buf, m->systick_ms_1s, sizeof(buf));
    Str_Append(buf, "/1000ms valid=", sizeof(buf));
    Str_AppendUInt(buf, (uint32_t)m->tick_valid, sizeof(buf));
    Str_Append(buf, "\r\n", sizeof(buf));
    BSP_UART_SendString(buf);

    Str_Copy(buf, "FLASH: ", sizeof(buf));
    Str_AppendUInt(buf, m->flash_kb, sizeof(buf));
    Str_Append(buf, "KB  UID: ", sizeof(buf));
    Str_AppendHex(buf, m->uid[0], 8U, sizeof(buf));
    Str_AppendChar(buf, '-', sizeof(buf));
    Str_AppendHex(buf, m->uid[1], 8U, sizeof(buf));
    Str_AppendChar(buf, '-', sizeof(buf));
    Str_AppendHex(buf, m->uid[2], 8U, sizeof(buf));
    Str_Append(buf, "\r\n", sizeof(buf));
    BSP_UART_SendString(buf);

    Str_Copy(buf, "STATUS: ", sizeof(buf));
    Str_Append(buf, TestRes_Name(MCU_Test_Check()), sizeof(buf));
    Str_Append(buf, "\r\n", sizeof(buf));
    BSP_UART_SendString(buf);
}

static void cmd_ntc(void)
{
    const NTC_Info_t *n;
    char buf[128];

    NTC_Test_Sample();
    n = NTC_Test_GetInfo();

    Str_Copy(buf, "NTC: raw=", sizeof(buf));
    Str_AppendUInt(buf, n->raw, sizeof(buf));
    Str_Append(buf, " min=", sizeof(buf));
    Str_AppendUInt(buf, n->raw_min, sizeof(buf));
    Str_Append(buf, " max=", sizeof(buf));
    Str_AppendUInt(buf, n->raw_max, sizeof(buf));
    Str_Append(buf, " mv=", sizeof(buf));
    Str_AppendUInt(buf, n->mv, sizeof(buf));
    Str_Append(buf, "\r\n", sizeof(buf));
    BSP_UART_SendString(buf);

    Str_Copy(buf, "R=", sizeof(buf));
    Str_AppendUInt(buf, n->r_ohm, sizeof(buf));
    Str_Append(buf, " OHM  T=", sizeof(buf));
    if ((n->valid != 0U) &&
        ((n->flags & (NTC_FLAG_OPEN | NTC_FLAG_SHORT | NTC_FLAG_TIMEOUT)) == 0U)) {
        Str_AppendFixed(buf, n->temp_dc, 1U, sizeof(buf));
        Str_Append(buf, " C", sizeof(buf));
    } else {
        Str_Append(buf, "-- C", sizeof(buf));
    }
    Str_Append(buf, "  flags=0x", sizeof(buf));
    Str_AppendHex(buf, n->flags, 2U, sizeof(buf));
    Str_Append(buf, "\r\n", sizeof(buf));
    BSP_UART_SendString(buf);

    BSP_UART_SendString("TH: 80C=2291 70C=2611 OPEN>=4000 SHORT<=41\r\n");

    Str_Copy(buf, "STATUS: ", sizeof(buf));
    Str_Append(buf, TestRes_Name(NTC_Test_Check()), sizeof(buf));
    Str_Append(buf, "\r\n", sizeof(buf));
    BSP_UART_SendString(buf);
}

static void cmd_oled(char *arg)
{
    char buf[128];
    uint32_t probe;
    TestRes_t st;

    if (arg != 0) {
        to_lower(arg);
        if (strcmp(arg, "test") == 0) {
            UI_SetPage(3U);
            BSP_UART_SendString("OLED page 3: checkerboard + moving bar\r\n");
            return;
        }
        if (strcmp(arg, "init") == 0) {
            UI_Reinit();
            BSP_UART_SendString("OLED re-init done\r\n");
        } else {
            BSP_UART_SendString("ERR usage: oled [test|init]\r\n");
            return;
        }
    }

    probe = (uint32_t)BSP_OLED_Probe();
    if (probe != 0U) {
        if (BSP_OLED_IsReady() == 0U) {
            st = TEST_RES_FAIL;
        } else if (BSP_OLED_GetErrorCount() == 0U) {
            st = TEST_RES_PASS;
        } else {
            st = TEST_RES_WARN;
        }
    } else {
        st = TEST_RES_FAIL;
    }

    Str_Copy(buf, "OLED: ", sizeof(buf));
    Str_Append(buf, TestRes_Name(st), sizeof(buf));
    Str_Append(buf, "  probe=", sizeof(buf));
    Str_AppendUInt(buf, probe, sizeof(buf));
    Str_Append(buf, " ready=", sizeof(buf));
    Str_AppendUInt(buf, (uint32_t)BSP_OLED_IsReady(), sizeof(buf));
    Str_Append(buf, " err=", sizeof(buf));
    Str_AppendUInt(buf, BSP_OLED_GetErrorCount(), sizeof(buf));
    Str_Append(buf, " last=", sizeof(buf));
    Str_AppendUInt(buf, (uint32_t)BSP_OLED_GetLastError(), sizeof(buf));
    Str_Append(buf, " refresh=", sizeof(buf));
    Str_AppendUInt(buf, UI_GetRefreshMs(), sizeof(buf));
    Str_Append(buf, "ms page=", sizeof(buf));
    Str_AppendUInt(buf, (uint32_t)UI_GetPage(), sizeof(buf));
    Str_Append(buf, "\r\n", sizeof(buf));
    BSP_UART_SendString(buf);
}

static void cmd_key(char *a1, char *a2)
{
    char buf[128];
    uint8_t i;
    uint8_t raw;

    if (a1 != 0) {
        to_lower(a1);
        if ((strcmp(a1, "mon") == 0) && (a2 != 0)) {
            to_lower(a2);
            if (strcmp(a2, "on") == 0) {
                s_key_mon = 1U;
                BSP_UART_SendString("KEY MON ON\r\n");
                return;
            }
            if (strcmp(a2, "off") == 0) {
                s_key_mon = 0U;
                BSP_UART_SendString("KEY MON OFF\r\n");
                return;
            }
        }
        BSP_UART_SendString("ERR usage: key [mon on|off]\r\n");
        return;
    }

    raw = KEY_Test_RawMask();
    Str_Copy(buf, "KEY: raw=", sizeof(buf));
    for (i = 0U; i < KEY_COUNT; i++) {
        Str_AppendChar(buf, (((raw >> i) & 1U) != 0U) ? '1' : '0', sizeof(buf));
    }
    Str_Append(buf, " down=", sizeof(buf));
    for (i = 0U; i < KEY_COUNT; i++) {
        Str_AppendChar(buf, (KEY_Test_IsDown(i) != 0U) ? '1' : '0', sizeof(buf));
    }
    Str_Append(buf, " last=", sizeof(buf));
    Str_Append(buf, KEY_Test_LastEvent(), sizeof(buf));
    Str_Append(buf, "\r\n", sizeof(buf));
    BSP_UART_SendString(buf);

    for (i = 0U; i < KEY_COUNT; i++) {
        Str_Copy(buf, "K", sizeof(buf));
        Str_AppendUInt(buf, (uint32_t)i + 1U, sizeof(buf));
        Str_Append(buf, ": click=", sizeof(buf));
        Str_AppendUInt(buf, KEY_Test_GetClick(i), sizeof(buf));
        Str_Append(buf, " dbl=", sizeof(buf));
        Str_AppendUInt(buf, KEY_Test_GetDouble(i), sizeof(buf));
        Str_Append(buf, " long=", sizeof(buf));
        Str_AppendUInt(buf, KEY_Test_GetLong(i), sizeof(buf));
        Str_Append(buf, "\r\n", sizeof(buf));
        BSP_UART_SendString(buf);
    }

    Str_Copy(buf, "STATUS: ", sizeof(buf));
    Str_Append(buf, TestRes_Name((raw == 0U) ? TEST_RES_PASS : TEST_RES_WARN), sizeof(buf));
    if (raw != 0U) {
        Str_Append(buf, " (raw low: pressed or stuck)", sizeof(buf));
    }
    Str_Append(buf, "\r\n", sizeof(buf));
    BSP_UART_SendString(buf);
}

static void cmd_led(char *a1, char *a2)
{
    uint8_t id;
    LedMode_t mode;
    const char *name;
    char buf[64];

    if ((a1 == 0) || (a2 == 0)) {
        BSP_UART_SendString("ERR usage: led <run|fault|comm|all> <on|off|blink>\r\n");
        return;
    }
    to_lower(a1);
    to_lower(a2);

    if (strcmp(a1, "run") == 0) {
        id = 0U;
        name = "RUN";
    } else if (strcmp(a1, "fault") == 0) {
        id = 1U;
        name = "FAULT";
    } else if (strcmp(a1, "comm") == 0) {
        id = 2U;
        name = "COMM";
    } else if (strcmp(a1, "all") == 0) {
        id = 3U;
        name = "ALL";
    } else {
        BSP_UART_SendString("ERR usage: led <run|fault|comm|all> <on|off|blink>\r\n");
        return;
    }

    if (strcmp(a2, "on") == 0) {
        mode = LED_MODE_ON;
    } else if (strcmp(a2, "off") == 0) {
        mode = LED_MODE_OFF;
    } else if (strcmp(a2, "blink") == 0) {
        mode = LED_MODE_BLINK;
    } else {
        BSP_UART_SendString("ERR usage: led <run|fault|comm|all> <on|off|blink>\r\n");
        return;
    }

    LED_Test_Set(id, mode);

    Str_Copy(buf, "LED ", sizeof(buf));
    Str_Append(buf, name, sizeof(buf));
    Str_Append(buf, "=", sizeof(buf));
    if (mode == LED_MODE_ON) {
        Str_Append(buf, "ON", sizeof(buf));
    } else if (mode == LED_MODE_BLINK) {
        Str_Append(buf, "BLINK", sizeof(buf));
    } else {
        Str_Append(buf, "OFF", sizeof(buf));
    }
    Str_Append(buf, "\r\n", sizeof(buf));
    BSP_UART_SendString(buf);
}

static void cmd_page(char *arg)
{
    uint32_t p;
    char buf[32];

    if ((arg == 0) || (parse_u32(arg, &p) == 0U) || (p > 3U)) {
        BSP_UART_SendString("ERR usage: page <0-3>\r\n");
        return;
    }
    UI_SetPage((uint8_t)p);
    Str_Copy(buf, "PAGE ", sizeof(buf));
    Str_AppendUInt(buf, p, sizeof(buf));
    Str_Append(buf, "\r\n", sizeof(buf));
    BSP_UART_SendString(buf);
}

static void cmd_echo(char *arg)
{
    if (arg == 0) {
        BSP_UART_SendString("ERR usage: echo <on|off>\r\n");
        return;
    }
    to_lower(arg);
    if (strcmp(arg, "on") == 0) {
        s_echo_on = 1U;
        s_echo_until = BSP_Tick_GetMs() + SHELL_ECHO_WINDOW;
        BSP_UART_SendString("ECHO ON for 10s (raw byte echo, auto off)\r\n");
    } else if (strcmp(arg, "off") == 0) {
        s_echo_on = 0U;
        BSP_UART_SendString("ECHO OFF\r\n");
    } else {
        BSP_UART_SendString("ERR usage: echo <on|off>\r\n");
    }
}

static void cmd_ping(char *arg)
{
    uint32_t n;
    uint32_t i;
    uint16_t sum = 0U;
    char buf[32];

    if ((arg == 0) || (parse_u32(arg, &n) == 0U) || (n == 0U) || (n > 200U)) {
        BSP_UART_SendString("ERR usage: ping <n>  (n=1..200)\r\n");
        return;
    }
    for (i = 1U; i <= n; i++) {
        uint16_t chk = (uint16_t)(((i * 37U) + 11U) & 0xFFFFU);
        sum = (uint16_t)(sum + chk);
        Str_Copy(buf, "PING ", sizeof(buf));
        Str_AppendUInt(buf, i, sizeof(buf));
        Str_AppendChar(buf, ' ', sizeof(buf));
        Str_AppendHex(buf, chk, 4U, sizeof(buf));
        Str_Append(buf, "\r\n", sizeof(buf));
        BSP_UART_SendString(buf);
    }
    Str_Copy(buf, "PING DONE n=", sizeof(buf));
    Str_AppendUInt(buf, n, sizeof(buf));
    Str_Append(buf, " sum=", sizeof(buf));
    Str_AppendHex(buf, sum, 4U, sizeof(buf));
    Str_Append(buf, "\r\n", sizeof(buf));
    BSP_UART_SendString(buf);
}

static void cmd_clr(void)
{
    KEY_Test_ClearCounters();
    UI_ForceRedraw();
    BSP_UART_SendString("KEY counters cleared\r\n");
}

static void shell_exec(char *line)
{
    char *p = line;
    char *tok;
    char *a1;
    char *a2;
    char cmd[16];

    tok = shell_next_token(&p);
    if (tok == 0) {
        return;
    }
    Str_Copy(cmd, tok, sizeof(cmd));
    to_lower(cmd);
    a1 = shell_next_token(&p);
    a2 = shell_next_token(&p);

    if (strcmp(cmd, "help") == 0) {
        cmd_help();
    } else if (strcmp(cmd, "stat") == 0) {
        cmd_stat();
    } else if (strcmp(cmd, "scan") == 0) {
        cmd_scan();
    } else if (strcmp(cmd, "mcu") == 0) {
        cmd_mcu();
    } else if (strcmp(cmd, "ntc") == 0) {
        cmd_ntc();
    } else if (strcmp(cmd, "oled") == 0) {
        cmd_oled(a1);
    } else if (strcmp(cmd, "key") == 0) {
        cmd_key(a1, a2);
    } else if (strcmp(cmd, "led") == 0) {
        cmd_led(a1, a2);
    } else if (strcmp(cmd, "page") == 0) {
        cmd_page(a1);
    } else if (strcmp(cmd, "echo") == 0) {
        cmd_echo(a1);
    } else if (strcmp(cmd, "ping") == 0) {
        cmd_ping(a1);
    } else if (strcmp(cmd, "clr") == 0) {
        cmd_clr();
    } else {
        char msg[40];
        Str_Copy(msg, "ERR: unknown command '", sizeof(msg));
        Str_Append(msg, cmd, sizeof(msg));
        Str_Append(msg, "' (try help)\r\n", sizeof(msg));
        BSP_UART_SendString(msg);
    }
}

void SHELL_Init(void)
{
    s_len = 0U;
    s_echo_on = 0U;
    s_echo_until = 0U;
    s_key_mon = 0U;
}

void SHELL_Task(void)
{
    uint8_t c;

    if ((s_echo_on != 0U) &&
        ((int32_t)(BSP_Tick_GetMs() - s_echo_until) >= 0)) {
        s_echo_on = 0U;
        BSP_UART_SendString("\r\n[ECHO OFF timeout]\r\n");
    }

    while (BSP_UART_ReadByte(&c) != 0U) {
        if (s_echo_on != 0U) {
            BSP_UART_SendByte(c);
            continue;
        }
        if ((c == '\r') || (c == '\n')) {
            if (s_len > 0U) {
                BSP_UART_SendString("\r\n");
                s_line[s_len] = '\0';
                s_len = 0U;
                shell_exec(s_line);
            }
        } else if ((c == 0x08U) || (c == 0x7FU)) {
            if (s_len > 0U) {
                s_len--;
                BSP_UART_SendString("\b \b");
            }
        } else if ((c >= 0x20U) && (c <= 0x7EU)) {
            if (s_len < (uint8_t)(SHELL_LINE_MAX - 1U)) {
                s_line[s_len] = (char)c;
                s_len++;
                BSP_UART_SendByte(c);   /* 本机回显输入字符 */
            }
        } else {
            /* 其它控制字符忽略 */
        }
    }
}

void SHELL_PrintBanner(void)
{
    const MCU_Info_t *m = MCU_Test_GetInfo();
    const NTC_Info_t *n = NTC_Test_GetInfo();
    char buf[128];

    BSP_UART_SendString("\r\n========================================\r\n");
    BSP_UART_SendString(" BUCK DIGITAL PSU - HW TEST v1.0\r\n");
    BSP_UART_SendString(" build " __DATE__ " " __TIME__ "\r\n");

    Str_Copy(buf, " MCU: STM32F103C8T6  RST=", sizeof(buf));
    Str_Append(buf, m->reset_str, sizeof(buf));
    Str_Append(buf, "  FLASH=", sizeof(buf));
    Str_AppendUInt(buf, m->flash_kb, sizeof(buf));
    Str_Append(buf, "KB\r\n", sizeof(buf));
    BSP_UART_SendString(buf);

    Str_Copy(buf, " UID: ", sizeof(buf));
    Str_AppendHex(buf, m->uid[0], 8U, sizeof(buf));
    Str_AppendChar(buf, '-', sizeof(buf));
    Str_AppendHex(buf, m->uid[1], 8U, sizeof(buf));
    Str_AppendChar(buf, '-', sizeof(buf));
    Str_AppendHex(buf, m->uid[2], 8U, sizeof(buf));
    Str_Append(buf, "\r\n", sizeof(buf));
    BSP_UART_SendString(buf);

    Str_Copy(buf, " OLED: ", sizeof(buf));
    Str_Append(buf, (UI_IsOledReady() != 0U) ? "OK 0x3C" : "FAIL", sizeof(buf));
    Str_Append(buf, "  NTC: ", sizeof(buf));
    if ((n->valid != 0U) &&
        ((n->flags & (NTC_FLAG_OPEN | NTC_FLAG_SHORT | NTC_FLAG_TIMEOUT)) == 0U)) {
        Str_AppendFixed(buf, n->temp_dc, 1U, sizeof(buf));
        Str_Append(buf, "C raw=", sizeof(buf));
        Str_AppendUInt(buf, n->raw, sizeof(buf));
    } else if ((n->flags & NTC_FLAG_OPEN) != 0U) {
        Str_Append(buf, "OPEN raw=", sizeof(buf));
        Str_AppendUInt(buf, n->raw, sizeof(buf));
    } else if ((n->flags & NTC_FLAG_SHORT) != 0U) {
        Str_Append(buf, "SHORT raw=", sizeof(buf));
        Str_AppendUInt(buf, n->raw, sizeof(buf));
    } else {
        Str_Append(buf, "FAIL", sizeof(buf));
    }
    Str_Append(buf, "\r\n", sizeof(buf));
    BSP_UART_SendString(buf);

    Str_Copy(buf, " KEY idle: ", sizeof(buf));
    Str_Append(buf, (KEY_Test_RawMask() == 0U) ? "all high" : "LOW(WARN)", sizeof(buf));
    Str_Append(buf, "\r\n", sizeof(buf));
    BSP_UART_SendString(buf);

    BSP_UART_SendString(" type 'help' | K1< K2> K3=scan K4=LED\r\n");
    BSP_UART_SendString("========================================\r\n");
}

void SHELL_PrintScanSummary(void)
{
    const TestReport_t *r = Test_App_GetReport();
    char buf[128];

    Str_Copy(buf, "SCAN: MCU=", sizeof(buf));
    Str_Append(buf, TestRes_Name(r->mcu), sizeof(buf));
    Str_Append(buf, " OLED=", sizeof(buf));
    Str_Append(buf, TestRes_Name(r->oled), sizeof(buf));
    Str_Append(buf, " KEY=", sizeof(buf));
    Str_Append(buf, TestRes_Name(r->key), sizeof(buf));
    Str_Append(buf, " NTC=", sizeof(buf));
    Str_Append(buf, TestRes_Name(r->ntc), sizeof(buf));
    Str_Append(buf, " UART=", sizeof(buf));
    Str_Append(buf, TestRes_Name(r->uart), sizeof(buf));
    Str_Append(buf, " LED=", sizeof(buf));
    Str_Append(buf, TestRes_Name(r->led), sizeof(buf));
    Str_Append(buf, "\r\n", sizeof(buf));
    BSP_UART_SendString(buf);

    Str_Copy(buf, "SCAN: FAIL=", sizeof(buf));
    Str_AppendUInt(buf, r->fail_count, sizeof(buf));
    Str_Append(buf, " WARN=", sizeof(buf));
    Str_AppendUInt(buf, r->warn_count, sizeof(buf));
    Str_Append(buf, " (LED needs visual check)\r\n", sizeof(buf));
    BSP_UART_SendString(buf);
}

void SHELL_OnKeyEvent(uint8_t id, uint8_t evt)
{
    char buf[32];

    if (s_key_mon == 0U) {
        return;
    }
    Str_Copy(buf, "KEY K", sizeof(buf));
    Str_AppendUInt(buf, (uint32_t)id + 1U, sizeof(buf));
    Str_AppendChar(buf, ' ', sizeof(buf));
    Str_Append(buf, KEY_EvtName((KeyEvt_t)evt), sizeof(buf));
    Str_Append(buf, "\r\n", sizeof(buf));
    BSP_UART_SendString(buf);
}
