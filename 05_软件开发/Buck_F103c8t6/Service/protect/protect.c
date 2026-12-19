#include "protect.h"
#include "bsp_pwm.h"
#include "capture.h"

static volatile uint8_t  s_fault_code;
static volatile uint8_t  s_current_limit;
static volatile uint16_t s_fault_count;
static volatile uint8_t  s_oc_cnt;
static volatile uint8_t  s_ot_cnt;
static volatile uint16_t s_temp_div;

static void protect_set_fault(uint8_t code)
{
    if (s_fault_code == PROTECT_FAULT_NONE) {
        CAPTURE_NotifyFault();   /* fault 触发：故障码首次置位 */
        s_fault_code = code;
        s_fault_count++;
    }
    BSP_PWM_SafeOff();
}

void PROTECT_Init(void)
{
    s_fault_code = PROTECT_FAULT_NONE;
    s_current_limit = 0U;
    s_fault_count = 0U;
    s_oc_cnt = 0U;
    s_ot_cnt = 0U;
    s_temp_div = 0U;
    BSP_PWM_ClearBreak();
}

void PROTECT_OnAdc(uint16_t iout_ma, uint16_t ntc_raw)
{
    /* 1) BKIN 硬件关断：只记录，MOE 已由 TIM1 清掉 */
    if (BSP_PWM_IsBreakActive() != 0U) {
        protect_set_fault(PROTECT_FAULT_OC_HW);
        return;
    }

    /* 2) 3.3 A 软件限流（用户要求修改，原 3.6 A）：标志给 ctrl_pi 用于向下限制占空比 */
    s_current_limit = (iout_ma >= PROTECT_OC_LIMIT_MA) ? 1U : 0U;

    /* 3) 3.8 A 软件后备（用户要求修改，原 4.5 A）：2/3 多数滤波，20 kHz 下 2 次约 100 us */
    if (iout_ma >= PROTECT_OC_BACKUP_MA) {
        if (s_oc_cnt < 3U) {
            s_oc_cnt++;
        }
        if (s_oc_cnt >= 2U) {
            protect_set_fault(PROTECT_FAULT_OC_SW);
        }
    } else if (s_oc_cnt > 0U) {
        s_oc_cnt--;
    }

    /* 4) 温度：20 kHz 采样，200 次 = 10 ms -> 100 Hz 判决 */
    s_temp_div++;
    if (s_temp_div >= 200U) {
        s_temp_div = 0U;

        /* 70 ℃ 恢复：无其它故障时允许退出 OT 故障（APP_STATE 再走重试） */
        if ((s_fault_code == PROTECT_FAULT_OT) && (ntc_raw >= PROTECT_OT_RECOVER_CODE)) {
            s_fault_code = PROTECT_FAULT_NONE;
            s_ot_cnt = 0U;
        }

        if ((ntc_raw >= PROTECT_NTC_OPEN_CODE) || (ntc_raw <= PROTECT_NTC_SHORT_CODE)) {
            protect_set_fault(PROTECT_FAULT_NTC);
        } else if (ntc_raw <= PROTECT_OT_TRIP_CODE) {
            if (s_ot_cnt < 3U) {
                s_ot_cnt++;
            }
            if (s_ot_cnt >= 3U) {
                protect_set_fault(PROTECT_FAULT_OT);
            }
        } else if (ntc_raw >= PROTECT_OT_RECOVER_CODE) {
            s_ot_cnt = 0U;
        }
    }
}

uint8_t PROTECT_IsCurrentLimit(void)
{
    return s_current_limit;
}

uint8_t PROTECT_GetFaultCode(void)
{
    return s_fault_code;
}

uint8_t PROTECT_HasFault(void)
{
    return (s_fault_code != PROTECT_FAULT_NONE) ? 1U : 0U;
}

void PROTECT_ClearFault(void)
{
    s_fault_code = PROTECT_FAULT_NONE;
    s_current_limit = 0U;
    s_oc_cnt = 0U;
    s_ot_cnt = 0U;
    s_temp_div = 0U;
    BSP_PWM_ClearBreak();
}

uint16_t PROTECT_GetFaultCount(void)
{
    return s_fault_count;
}

void PROTECT_ReportFault(uint8_t code)
{
    if (code != PROTECT_FAULT_NONE) {
        protect_set_fault(code);
    }
}

