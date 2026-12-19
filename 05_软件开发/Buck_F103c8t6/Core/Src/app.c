#include "app.h"
#include "fw_version.h"
#include "bsp_gpio.h"
#include "bsp_irq.h"
#include "bsp_led.h"
#include "bsp_pwm.h"
#include "bsp_tick.h"
#include "bsp_adc.h"
#include "bsp_uart.h"
#include "bsp_key.h"
#include "bsp_iwdg.h"
#include "bsp_flash.h"
#include "calib.h"
#include "ctrl_pi.h"
#include "app_state.h"
#include "button.h"
#include "event_queue.h"
#include "ui.h"
#include "uart_cmd.h"
#include "protect.h"
#include "telemetry.h"
#include "capture.h"

#ifndef APP_AUTO_START
#define APP_AUTO_START  1          /* 1=上电自启动；0=关闭（SWD 调试时置 0） */
#endif

#define APP_AUTOSTART_DELAY_MS    200U   /* 上电后至少等待这么久再判条件 */
#define APP_AUTOSTART_TIMEOUT_MS  500U   /* 超时仍不满足则放弃，不重试 */

typedef enum {
    APP_AS_DISABLED = 0,   /* APP_AUTO_START=0 */
    APP_AS_WAIT,           /* 等待自检条件 */
    APP_AS_DONE,           /* 已发起启动 */
    APP_AS_FAILED          /* 超时未满足条件，已放弃 */
} AppAutoStart_e;

/* 编译期校验：BSP 按键个数必须与 Service 状态机一致 */
typedef char app_key_count_check[(BSP_KEY_COUNT == BTN_COUNT) ? 1 : -1];

static uint32_t s_tick_10ms;
static uint32_t s_last_key_scan;
static uint32_t s_last_print_ms;

static AppAutoStart_e s_autostart;
static uint32_t       s_autostart_t0;

static void App_KeyEventCb(uint8_t key_id, uint8_t evt)
{
    Event_t e;

    e.src = EVT_SRC_KEY;
    e.id = key_id;
    e.evt = evt;
    (void)Event_Push(&e);
}

/* 上电自启动：ADC 就绪 + NTC 有效 + 稳定期已过才发起；超时放弃且不重试。
 * IV=0 / 采样链故障 / 故障锁存同样直接放弃（AS=3）；状态不允许则保持等待。
 * 仅主循环 10 ms 节拍调用，不在任何 ISR 调用链上（SW-29）。 */
static void App_AutoStartTick(uint32_t now)
{
    if (s_autostart != APP_AS_WAIT) {
        return;
    }
    if ((now - s_autostart_t0) >= APP_AUTOSTART_TIMEOUT_MS) {
        s_autostart = APP_AS_FAILED;      /* 放弃，不重试 */
        return;
    }
    if ((now - s_autostart_t0) < APP_AUTOSTART_DELAY_MS) {
        return;
    }
    if (BSP_ADC_IsReady() == 0U) {
        return;
    }
    if (BSP_ADC_IsNTCValid() == 0U) {
        return;
    }
    switch (APP_STATE_RequestStart()) {
    case APP_START_OK:
        s_autostart = APP_AS_DONE;
        break;
    case APP_START_ERR_I_INVALID:
    case APP_START_ERR_ADC:
    case APP_START_ERR_FAULT:
        /* 电流通道无效 / 采样链故障 / 故障锁存：放弃自启动，不重试 */
        s_autostart = APP_AS_FAILED;
        break;
    default:
        break;   /* 状态不允许：保持等待，直至自启动超时 */
    }
}

void App_Init(void)
{
    int32_t v_gain_q12;
    int32_t i_gain_q12;

    /* 0) NVIC 抢占优先级统一覆盖：ADC 快环最高，其余降低；
     *    CubeMX 外设 Init 已按默认值使能中断，这里在进入主循环前统一重设 */
    BSP_IRQ_Init();

    /* 1) 先建立安全 GPIO 状态：LED 灭、按键上拉、空脚模拟输入、释放 JTAG */
    BSP_GPIO_Init();
    BSP_LED_Init();

    /* 2) TIM1 互补 PWM 初始化：MOE 默认关闭，上电不驱动功率级 */
    BSP_PWM_Init();

    /* 3) 1 ms 节拍：注册遥测回调，10 ms 标志由 tick 内部分频派生 */
    CAPTURE_Init();
    TELEMETRY_Init();
    BSP_Tick_Set1msCallback(TELEMETRY_OnTickISR);
    BSP_Tick_Init();

    /* 4) 事件/按键 */
    Event_Init();
    Button_Init();
    Button_SetCallback(App_KeyEventCb);

    /* 5) 状态机 + 保护 + 控制环，先注册 20 kHz 回调再启动 ADC */
    APP_STATE_Init();
    BSP_ADC_SetCallback(CTRL_PI_OnAdc);
    CALIB_Init();
    BSP_ADC_Init();
    CALIB_SetZero(BSP_ADC_CalibrateZero(64U));

    /* 加载 Flash 中保存的电压/电流增益；无有效记录时使用 CALIB_Init()
     * 的编译默认值（V=4096/1.000，I=4257/1.039）。零点每次上电实测，不持久化。 */
    if (BSP_Flash_ReadCalib(&v_gain_q12, &i_gain_q12) != 0U) {
        CALIB_SetGains(v_gain_q12, i_gain_q12);
    }

    /* 6) OLED + UART 命令；OLED 无屏时初始化会快速失败，先喂狗留足窗口 */
    BSP_IWDG_Feed();
    UI_Init();
    UART_CMD_Init();

    /* 7) IWDG 已在 MX_IWDG_Init() 启动，先喂一次 */
    BSP_IWDG_Feed();
    BSP_UART_SendString("\r\nBuck_F103c8t6 " FW_VERSION_TEXT "\r\n");
    if (CALIB_IsIValid() == 0U) {
        /* 电流通道零点超限：PA4 未接到 U31 输出或通道开路，电流读数不可信 */
        BSP_UART_SendString("IERR: current channel out of range\r\n");
    }

    /* ADC 链路自检：零点校准（CalibrateZero 内部已等待 >20 ms）之后
     * 仍无任何 ADC1 转换完成，说明 TIM3 TRGO 触发或 ADC 时钟链路未工作。
     * 正常硬件不应出现该行；仅追加提示，不改变命令协议与正常输出。 */
    if (BSP_ADC_GetConvCount() == 0U) {
        BSP_UART_SendString("ADC:0 CHECK TIM3 TRGO / ADC CLOCK\r\n");
    }

#if APP_AUTO_START
    s_autostart    = APP_AS_WAIT;
    s_autostart_t0 = BSP_Tick_GetMs();
#else
    s_autostart    = APP_AS_DISABLED;
#endif
}

void App_Task(void)
{
    uint32_t now_ms = BSP_Tick_GetMs();
    Event_t e;

    BSP_IWDG_Feed();

    /* 5 ms 按键扫描 + 事件消费（按键分发权责归 UI，App 只转交） */
    if ((now_ms - s_last_key_scan) >= 5U) {
        uint8_t i;
        for (i = 0U; i < BTN_COUNT; i++) {
            Button_Scan(i, BSP_Key_GetLevel(i), now_ms);
        }
        s_last_key_scan = now_ms;
    }
    while (Event_Pop(&e)) {
        UI_HandleKeyEvent(&e);
    }
    CAPTURE_Task();
    UART_CMD_Task();

    /* 10 ms 节拍：状态机 / NTC / LED / UI（UI 内部按页节流，不进入控制 ISR） */
    if (BSP_Tick_Take() != 0U) {
        s_tick_10ms++;
        BSP_UART_Poll();          /* UART TX 启动失败时的有界重试（正常路径为空操作） */
        BSP_ADC_UpdateNTC();
        App_AutoStartTick(now_ms);
        APP_STATE_Task(now_ms);
        BSP_LED_Set(BSP_LED_COMM, BSP_UART_IsActive());
        UI_Task();
    }

    /* 1 Hz 调试输出：流模式或捕获上传期间暂停，退出后恢复 */
    if ((now_ms - s_last_print_ms) >= 1000U) {
        s_last_print_ms = now_ms;
        if ((TELEMETRY_GetMode() == TELEMETRY_HZ_OFF) &&
            (CAPTURE_IsUploading() == 0U)) {
            UART_CMD_PrintStatus(1U, (uint8_t)s_autostart);
        }
    }
}
