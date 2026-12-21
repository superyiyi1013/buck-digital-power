#include "app_state.h"
#include "protect.h"
#include "ctrl_pi.h"
#include "bsp_adc.h"
#include "bsp_led.h"
#include "calib.h"
#include "capture.h"

#define APP_STATE_RETRY_MAX      3U
#define APP_STATE_RETRY_DELAY_MS 100U
#define APP_STATE_RUN_RESET_MS   1000U

static AppState_e s_state;
static uint8_t    s_retry_count;
static uint8_t    s_last_fault;
static uint32_t   s_retry_time;
static uint32_t   s_run_time;

void APP_STATE_Init(void)
{
    CTRL_PI_Init();
    PROTECT_Init();
    s_state = APP_STATE_DISABLED;
    s_retry_count = 0U;
    s_last_fault = PROTECT_FAULT_NONE;
    s_retry_time = 0U;
    s_run_time = 0U;
    BSP_LED_AllOff();
}

AppStartResult_e APP_STATE_RequestStart(void)
{
    if (s_state == APP_STATE_FAULT_LOCKED) {
        return APP_START_ERR_STATE;
    }
    if (s_state != APP_STATE_DISABLED) {
        return APP_START_ERR_STATE;
    }
    if (PROTECT_HasFault() != 0U) {
        s_last_fault = PROTECT_GetFaultCode();
        s_state = APP_STATE_FAULT_LOCKED;
        return APP_START_ERR_FAULT;
    }
    if (BSP_ADC_IsReady() == 0U) {
        /* ADC 采样链未就绪：禁止开环启动功率级 */
        return APP_START_ERR_ADC;
    }
    if (CALIB_IsIValid() == 0U) {
        /* 电流通道零点超限：软件电流保护不可信，禁止启动（IV=0） */
        return APP_START_ERR_I_INVALID;
    }

    s_retry_count = 0U;
    CTRL_PI_Start();
    s_state = APP_STATE_SOFT_START;
    return APP_START_OK;
}

void APP_STATE_RequestStop(void)
{
    if (s_state != APP_STATE_DISABLED) {
        CAPTURE_NotifyStop();   /* stop 触发：转 DISABLED 前置标志 */
    }
    CTRL_PI_Stop();
    s_state = APP_STATE_DISABLED;
    BSP_LED_AllOff();
}

void APP_STATE_Reset(void)
{
    if (s_state != APP_STATE_DISABLED) {
        CAPTURE_NotifyStop();   /* stop 触发：reset 路径转 DISABLED 前同样置标志 */
    }
    PROTECT_ClearFault();
    CTRL_PI_Stop();
    s_retry_count = 0U;
    s_last_fault = PROTECT_FAULT_NONE;
    s_state = APP_STATE_DISABLED;
    BSP_LED_AllOff();
}

void APP_STATE_Task(uint32_t now_ms)
{
    /* ADC 链路故障：运行中采样链失效（Overrun 等，BSP 已 SafeOff），
     * 立即锁存并停控制环，不自动重试（SOFT_START/RUN/FAULT_RETRY 均覆盖） */
    if ((BSP_ADC_IsReady() == 0U) &&
        ((s_state == APP_STATE_SOFT_START) || (s_state == APP_STATE_RUN) ||
         (s_state == APP_STATE_FAULT_RETRY))) {
        PROTECT_ReportFault(PROTECT_FAULT_ADC);
        CTRL_PI_Stop();
        s_last_fault = PROTECT_FAULT_ADC;
        s_state = APP_STATE_FAULT_LOCKED;
        BSP_LED_Set(BSP_LED_RUN, 0U);
        BSP_LED_Set(BSP_LED_FAULT, 1U);
        return;
    }

    /* v4.4：向保护层同步带载状态（SOFT_START/RUN 才计过温关断计时；
     * DISABLED/FAULT_RETRY/FAULT_LOCKED 一律 0） */
    PROTECT_SetOutputActive((s_state == APP_STATE_SOFT_START) ||
                            (s_state == APP_STATE_RUN));

    /* 故障重试：100 ms 后清除故障并重新软启动；超 3 次锁存 */
    if (s_state == APP_STATE_FAULT_RETRY) {
        if (s_last_fault == PROTECT_FAULT_OT) {
            /* v4.4 过温：冷却到显示 <=80.0 ℃ 由 PROTECT 自动清故障，
             * 之后自动重启；不占 3 次重试锁存，不强行 100 ms 重启 */
            if (PROTECT_GetFaultCode() == PROTECT_FAULT_NONE) {
                CTRL_PI_Start();
                s_state = APP_STATE_SOFT_START;
                s_retry_count = 0U;
            }
            BSP_LED_Set(BSP_LED_RUN, (uint8_t)(((now_ms / 250U) & 1U) != 0U));
            BSP_LED_Set(BSP_LED_FAULT, (uint8_t)(((now_ms / 100U) & 1U) != 0U));
            return;
        }
        if ((now_ms - s_retry_time) >= APP_STATE_RETRY_DELAY_MS) {
            PROTECT_ClearFault();
            CTRL_PI_Start();
            s_state = APP_STATE_SOFT_START;
        }
        BSP_LED_Set(BSP_LED_RUN, (uint8_t)(((now_ms / 250U) & 1U) != 0U));
        BSP_LED_Set(BSP_LED_FAULT, (uint8_t)(((now_ms / 100U) & 1U) != 0U));
        return;
    }

    if (PROTECT_HasFault() != 0U) {
        CTRL_PI_Stop();
        s_last_fault = PROTECT_GetFaultCode();
        if (s_last_fault == PROTECT_FAULT_OT) {
            /* v4.4 过温：故障已置（>83 ℃ 持续 60 s）；进入冷却等待自动重启。
             * 用户已手动停止（DISABLED）则保持停止，不自动启动。 */
            if (s_state != APP_STATE_DISABLED) {
                s_retry_time = now_ms;
                s_state = APP_STATE_FAULT_RETRY;
            }
            BSP_LED_Set(BSP_LED_RUN, 0U);
            BSP_LED_Set(BSP_LED_FAULT, 1U);
            return;
        }
        if (s_retry_count < APP_STATE_RETRY_MAX) {
            s_retry_count++;
            s_retry_time = now_ms;
            s_state = APP_STATE_FAULT_RETRY;
        } else {
            s_state = APP_STATE_FAULT_LOCKED;
        }
        BSP_LED_Set(BSP_LED_RUN, 0U);
        BSP_LED_Set(BSP_LED_FAULT, 1U);
        return;
    }

    if ((s_state == APP_STATE_SOFT_START) && (CTRL_PI_IsRunning() != 0U)) {
        s_state = APP_STATE_RUN;
        s_run_time = now_ms;
    }

    if ((s_state == APP_STATE_RUN) && ((now_ms - s_run_time) >= APP_STATE_RUN_RESET_MS)) {
        s_retry_count = 0U;   /* 稳定运行 1 s 后清零重试计数 */
    }

    /* LED：RUN 常亮；FAULT 锁存 5 Hz 闪；软启动/待机双灯灭 */
    if (s_state == APP_STATE_RUN) {
        BSP_LED_Set(BSP_LED_RUN, 1U);
        BSP_LED_Set(BSP_LED_FAULT, 0U);
    } else if (s_state == APP_STATE_FAULT_LOCKED) {
        BSP_LED_Set(BSP_LED_RUN, 0U);
        BSP_LED_Set(BSP_LED_FAULT, (uint8_t)(((now_ms / 100U) & 1U) != 0U));
    } else {
        BSP_LED_AllOff();
    }
}

AppState_e APP_STATE_Get(void)
{
    return s_state;
}

uint8_t APP_STATE_GetFaultCode(void)
{
    return s_last_fault;
}

uint8_t APP_STATE_GetRetryCount(void)
{
    return s_retry_count;
}

const char *APP_STATE_Name(void)
{
    switch (s_state) {
    case APP_STATE_DISABLED:     return "DISABLED";
    case APP_STATE_SOFT_START:   return "SOFT_START";
    case APP_STATE_RUN:          return "RUN";
    case APP_STATE_FAULT_RETRY:  return "FAULT_RETRY";
    case APP_STATE_FAULT_LOCKED: return "FAULT_LOCKED";
    default:                     return "?";
    }
}

