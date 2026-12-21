#include "protect.h"
#include "bsp_pwm.h"
#include "capture.h"

static volatile uint8_t  s_fault_code;
static volatile uint8_t  s_current_limit;
static volatile uint16_t s_fault_count;
static volatile uint8_t  s_oc_cnt;
static volatile uint16_t s_ot_cnt;      /* v4.4：过温持续计时（100 Hz 拍，饱和 6000=60 s） */
static volatile uint8_t  s_temp_alarm;  /* v4.4：过温报警标志（仅提示，不关断） */
static volatile uint8_t  s_output_active; /* v4.4：状态机同步，SOFT_START/RUN 带载中 */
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
    s_temp_alarm = 0U;
    s_output_active = 0U;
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

    /* 4) 温度：20 kHz 采样，200 次 = 10 ms -> 100 Hz 判决（v4.4） */
    s_temp_div++;
    if (s_temp_div >= 200U) {
        s_temp_div = 0U;

        /* 4.1) 过温报警回差：显示 >=82.0（raw<=2423）置报警，<=81.0（raw>=2484）清；
         *      仅提示不关断；开短路时同样走到这里，随后故障码 4 覆盖判决 */
        if (ntc_raw <= PROTECT_TEMP_ALARM_CODE) {
            s_temp_alarm = 1U;
        } else if (ntc_raw >= PROTECT_TEMP_ALARM_CLR_CODE) {
            s_temp_alarm = 0U;
        }

        /* 4.2) OT 自动清：冷却到显示 <=80.0（raw>=2551）清故障，
         *      由状态机在 FAULT_RETRY 内自动重启（不占 3 次重试锁存） */
        if ((s_fault_code == PROTECT_FAULT_OT) && (ntc_raw >= PROTECT_OT_RECOVER_CODE)) {
            s_fault_code = PROTECT_FAULT_NONE;
            s_ot_cnt = 0U;
        }

        /* 4.3) NTC 开路/短路：故障码 4，同时清过温计时 */
        if ((ntc_raw >= PROTECT_NTC_OPEN_CODE) || (ntc_raw <= PROTECT_NTC_SHORT_CODE)) {
            protect_set_fault(PROTECT_FAULT_NTC);
            s_ot_cnt = 0U;
        } else if (s_output_active != 0U) {
            /* 4.4) 过温持续计时：DISABLED/故障期间不计数；
             *      显示 >83.0（raw<=2348）每 100 Hz 计 1 次，6000 次=60 s 关断；
             *      任一次回落到 <=83.0（raw>2348）清零重计 */
            if (ntc_raw <= PROTECT_OT_TRIP_CODE) {
                if (s_ot_cnt < PROTECT_OT_HOLD_TICKS) {
                    s_ot_cnt++;
                }
                if (s_ot_cnt >= PROTECT_OT_HOLD_TICKS) {
                    protect_set_fault(PROTECT_FAULT_OT);
                }
            } else {
                s_ot_cnt = 0U;
            }
        } else {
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
    s_temp_alarm = 0U;
    s_temp_div = 0U;
    BSP_PWM_ClearBreak();
}

void PROTECT_SetOutputActive(uint8_t active)
{
    s_output_active = (active != 0U) ? 1U : 0U;
}

uint8_t PROTECT_IsTempAlarm(void)
{
    return s_temp_alarm;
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

