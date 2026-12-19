#include "test_app.h"
#include "test_key.h"
#include "test_led.h"
#include "test_mcu.h"
#include "test_ntc.h"
#include "test_shell.h"
#include "test_ui.h"
#include "bsp_gpio.h"
#include "bsp_led.h"
#include "bsp_oled.h"
#include "bsp_tick.h"
#include "bsp_uart.h"
#include "bsp_ntc.h"

/* 测试工程调度：
 *   5 ms  : 按键扫描（消抖/事件）
 *   10 ms : LED 输出刷新、OLED 页面刷新（内部按页限速 200 ms / 70 ms）
 *   100 ms: NTC 采样（16 次平均 + B 公式换算）
 *   主循环: 串口命令解析/回显
 */
static TestReport_t s_report;
static uint32_t s_last_key_scan;
static uint32_t s_tick10;

const char *TestRes_Name(TestRes_t r)
{
    switch (r) {
    case TEST_RES_PASS: return "PASS";
    case TEST_RES_WARN: return "WARN";
    case TEST_RES_FAIL: return "FAIL";
    case TEST_RES_MANU: return "MANU";
    case TEST_RES_WAIT: return "WAIT";
    default:            return "----";
    }
}

static void report_update_counts(void)
{
    uint8_t fail = 0U;
    uint8_t warn = 0U;

    if (s_report.mcu == TEST_RES_FAIL) { fail++; } else if (s_report.mcu == TEST_RES_WARN) { warn++; }
    if (s_report.oled == TEST_RES_FAIL) { fail++; } else if (s_report.oled == TEST_RES_WARN) { warn++; }
    if (s_report.key == TEST_RES_FAIL) { fail++; } else if (s_report.key == TEST_RES_WARN) { warn++; }
    if (s_report.ntc == TEST_RES_FAIL) { fail++; } else if (s_report.ntc == TEST_RES_WARN) { warn++; }
    if (s_report.uart == TEST_RES_FAIL) { fail++; } else if (s_report.uart == TEST_RES_WARN) { warn++; }
    s_report.fail_count = fail;
    s_report.warn_count = warn;
}

static void report_update_uart(void)
{
    BSP_UART_Stats_t ust;
    uint32_t errs;

    BSP_UART_GetStats(&ust);
    errs = ust.err_ore + ust.err_fe + ust.err_ne + ust.err_pe + ust.overflow;
    if (ust.rx_bytes == 0U) {
        s_report.uart = TEST_RES_WAIT;
    } else if (errs == 0U) {
        s_report.uart = TEST_RES_PASS;
    } else {
        s_report.uart = TEST_RES_WARN;
    }
}

static void app_key_cb(uint8_t id, KeyEvt_t evt)
{
    uint32_t now = BSP_Tick_GetMs();

    SHELL_OnKeyEvent(id, evt);

    /* 动作绑定在 SHORT（未长按的首次松开，立即上报）：
     * 去抖 20ms 后松开即响应，不再等待 CLICK 的 300ms 双击确认窗口；
     * 长按不产生 SHORT（只计数），双击第二次松开也不产生 SHORT，
     * 因此不会误触发或重复触发动作。 */
    if (evt != KEY_EVT_SHORT) {
        return;
    }

    switch (id) {
    case 0U:
        UI_PrevPage();
        break;
    case 1U:
        UI_NextPage();
        break;
    case 2U:
        Test_App_RunScan();
        SHELL_PrintScanSummary();
        UI_ForceRedraw();
        break;
    case 3U:
        LED_Test_ToggleAll();
        LED_Test_Task(now);     /* 立即更新 LED 输出，不等 10ms 节拍 */
        UI_ForceRedraw();
        break;
    default:
        break;
    }
}

void Test_App_RunScan(void)
{
    uint32_t probe;

    s_report.mcu = MCU_Test_Check();

    probe = (uint32_t)BSP_OLED_Probe();
    if (probe != 0U) {
        if (BSP_OLED_IsReady() == 0U) {
            s_report.oled = TEST_RES_FAIL;
        } else if (BSP_OLED_GetErrorCount() == 0U) {
            s_report.oled = TEST_RES_PASS;
        } else {
            s_report.oled = TEST_RES_WARN;
        }
    } else {
        s_report.oled = TEST_RES_FAIL;
    }

    s_report.key = (KEY_Test_RawMask() == 0U) ? TEST_RES_PASS : TEST_RES_WARN;

    NTC_Test_Sample();
    s_report.ntc = NTC_Test_Check();

    s_report.led = TEST_RES_MANU;

    report_update_uart();
    report_update_counts();
}

const TestReport_t *Test_App_GetReport(void)
{
    report_update_uart();
    report_update_counts();
    return &s_report;
}

void Test_App_Init(void)
{
    /* 安全 GPIO：LED 灭、按键上拉、PA8/PB13/PB12/PA3/PA4/PA5 等全部模拟输入高阻 */
    BSP_GPIO_Init();
    BSP_LED_Init();

    /* 10 ms 节拍 + 串口（接收中断）+ ADC2(NTC) */
    BSP_Tick_Init();
    BSP_UART_Init();
    BSP_NTC_Init();

    /* MCU 信息（复位原因/时钟/Flash/UID） */
    MCU_Test_Init();

    /* 按键/LED/OLED/串口命令 */
    KEY_Test_Init();
    KEY_Test_SetCallback(app_key_cb);
    LED_Test_Init();
    UI_Init();
    SHELL_Init();

    /* 先采一次 NTC 供横幅显示，再打印横幅 */
    NTC_Test_Sample();
    SHELL_PrintBanner();

    /* 阻塞 1 s：用 TIM4 10 ms 计数校验 SysTick 1 ms */
    MCU_Test_MeasureTick();

    /* 首次自动检查 + 汇总 + 强制刷新总览页 */
    Test_App_RunScan();
    SHELL_PrintScanSummary();
    UI_ForceRedraw();

    s_last_key_scan = BSP_Tick_GetMs();
    s_tick10 = 0U;
}

void Test_App_Task(void)
{
    uint32_t now = BSP_Tick_GetMs();

    /* 串口：每圈都处理，保证回显/命令响应及时 */
    SHELL_Task();

    /* 5 ms 按键扫描 */
    if ((uint32_t)(now - s_last_key_scan) >= 5U) {
        s_last_key_scan = now;
        KEY_Test_Task(now);
    }

    /* 10 ms 节拍任务 */
    if (BSP_Tick_Take() != 0U) {
        s_tick10++;
        if ((s_tick10 % 10U) == 0U) {
            NTC_Test_Sample();
        }
        LED_Test_Task(now);
        UI_Task(now);
    }
}
