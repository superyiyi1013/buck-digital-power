#include "ctrl_pi.h"
#include "bsp_adc.h"
#include "bsp_pwm.h"
#include "calib.h"
#include "protect.h"
#include "capture.h"

/* Q12 定点。当前台架整定值（逐级替换后复测阶跃与极限环）：
 *   Kp = 147/4096 ≈ 0.0359 counts/mV
 *   Ki = 14/4096  ≈ 0.00342 counts/(mV*sample)
 * 整定阶梯：71/7 -> 106/10 -> 133/13 -> 147/14 */
#define CTRL_KP_Q12        147
#define CTRL_KI_Q12        14
#define CTRL_Q12_SHIFT     12
#define CTRL_U_MAX_Q12     ((int32_t)CTRL_PI_ARR << CTRL_Q12_SHIFT)
#define CTRL_I_LIMIT_Q12   CTRL_U_MAX_Q12

typedef enum {
    CTRL_STATE_DISABLED = 0,
    CTRL_STATE_SOFT_START,
    CTRL_STATE_RUN
} CtrlState_e;

/* 20 kHz ISR 与主循环共享：全部 volatile */
static volatile CtrlState_e s_state;
static volatile uint16_t s_vref_target_mv;
static volatile uint16_t s_vref_ramp_mv;
static volatile uint16_t s_vout_mv;
static volatile uint16_t s_iout_ma;
static volatile uint16_t s_ramp_step;
static volatile uint16_t s_duty;
static volatile uint8_t  s_dither_acc;
static volatile int32_t  s_integral_q12;

void CTRL_PI_Init(void)
{
    s_state = CTRL_STATE_DISABLED;
    s_vref_target_mv = 5000U;
    s_vref_ramp_mv = 0U;
    s_vout_mv = 0U;
    s_iout_ma = 0U;
    s_ramp_step = 0U;
    s_duty = 0U;
    s_dither_acc = 0U;
    s_integral_q12 = 0;
    BSP_PWM_SetDuty(0U);
    BSP_PWM_SafeOff();
}

void CTRL_PI_Start(void)
{
    if (PROTECT_HasFault() != 0U) {
        return;
    }
    if (BSP_ADC_IsReady() == 0U) {
        /* 防御性检查：采样链未就绪不得开环启用功率级 */
        return;
    }
    s_ramp_step = 0U;
    s_vref_ramp_mv = 0U;
    s_dither_acc = 0U;
    s_integral_q12 = 0;
    s_duty = 0U;
    s_state = CTRL_STATE_SOFT_START;
    BSP_PWM_SetDuty(0U);
    BSP_PWM_Enable();
    CAPTURE_NotifyStart();   /* start 触发：进入 SOFT_START 后由下一采样点观察 */
}

void CTRL_PI_Stop(void)
{
    s_state = CTRL_STATE_DISABLED;
    s_integral_q12 = 0;
    s_dither_acc = 0U;
    s_duty = 0U;
    BSP_PWM_SafeOff();
}

void CTRL_PI_SetVrefMv(uint16_t mv)
{
    if (mv < 3300U) {
        mv = 3300U;
    } else if (mv > 5000U) {
        mv = 5000U;
    }
    s_vref_target_mv = mv;
}

uint16_t CTRL_PI_GetVrefMv(void)
{
    return s_vref_target_mv;
}

uint16_t CTRL_PI_GetVoutMv(void)
{
    return s_vout_mv;
}

uint16_t CTRL_PI_GetIoutMa(void)
{
    return s_iout_ma;
}

uint16_t CTRL_PI_GetDuty(void)
{
    return s_duty;
}

uint8_t CTRL_PI_IsRunning(void)
{
    return (s_state == CTRL_STATE_RUN) ? 1U : 0U;
}

void CTRL_PI_OnAdc(uint16_t v_fast_raw, uint16_t i_fast_raw,
                   uint16_t v_filt_raw, uint16_t i_filt_raw, uint16_t ntc_raw)
{
    int32_t e_mv;
    int32_t p_term;
    int32_t u;
    int32_t delta;
    uint16_t base;
    uint16_t v_fast_mv;
    uint16_t i_fast_ma;
    uint16_t duty_target;
    uint8_t frac2;
    uint8_t u_sat_hi;
    uint8_t u_sat_lo;
    uint8_t slew_up;
    uint8_t slew_down;

    /* 慢通道（一阶低通）：供 PI、显示与遥测，保持既有整定对应的环路特性 */
    s_vout_mv = CALIB_VoutMv(v_filt_raw);
    s_iout_ma = CALIB_IoutMa(i_filt_raw);

    /* 快通道（10 组均值、未经 IIR）：供保护与捕获，避免低通衰减尖峰和附加滞后 */
    v_fast_mv = CALIB_VoutMv(v_fast_raw);
    i_fast_ma = CALIB_IoutMa(i_fast_raw);

    /* 保护先于控制判决：BKIN/3.8 A（用户要求修改，原 4.5 A）/NTC 故障会立即封波 */
    PROTECT_OnAdc(i_fast_ma, ntc_raw);

    /* 捕获必须在故障/停机/限流等所有早退分支之前采样（快通道值保留瞬态） */
    CAPTURE_OnSample(v_fast_mv, i_fast_ma);

    if (PROTECT_HasFault() != 0U) {
        CTRL_PI_Stop();
        return;
    }
    if (s_state == CTRL_STATE_DISABLED) {
        BSP_PWM_SafeOff();
        return;
    }

    /* 3.3 A 限流（用户要求修改，原 3.6 A）：向下压占空比，禁止电压积分继续增大，不关机 */
    if (PROTECT_IsCurrentLimit() != 0U) {
        if (s_duty > 0U) {
            s_duty--;
        }
        s_integral_q12 = 0;
        BSP_PWM_SetDuty(s_duty);
        return;
    }

    if (s_state == CTRL_STATE_SOFT_START) {
        s_ramp_step++;
        if (s_ramp_step >= CTRL_PI_SOFT_START_STEPS) {
            s_ramp_step = CTRL_PI_SOFT_START_STEPS;
            s_state = CTRL_STATE_RUN;
        }
        s_vref_ramp_mv = (uint16_t)(((uint32_t)s_vref_target_mv * s_ramp_step) /
                                    CTRL_PI_SOFT_START_STEPS);
    } else {
        s_vref_ramp_mv = s_vref_target_mv;
    }

    e_mv = (int32_t)s_vref_ramp_mv - (int32_t)s_vout_mv;
    p_term = CTRL_KP_Q12 * e_mv;                 /* Q12 counts */
    u = p_term + s_integral_q12;                 /* Q12 counts */

    u_sat_hi = 0U;
    u_sat_lo = 0U;
    if (u > CTRL_U_MAX_Q12) {
        u = CTRL_U_MAX_Q12;
        u_sat_hi = 1U;
    } else if (u < 0) {
        u = 0;
        u_sat_lo = 1U;
    }

    /* 4 周期 Σ-Δ：Q12 的 2 位小数部分在 4 个 PWM 周期内平均 */
    base = (uint16_t)(u >> CTRL_Q12_SHIFT);
    frac2 = (uint8_t)((u >> (CTRL_Q12_SHIFT - 2)) & 0x3);
    s_dither_acc = (uint8_t)(s_dither_acc + frac2);
    duty_target = base;
    if (s_dither_acc >= 4U) {
        s_dither_acc = (uint8_t)(s_dither_acc - 4U);
        if (duty_target < CTRL_PI_ARR) {
            duty_target++;
        }
    }

    /* 占空比变化率限制：每拍最多向目标走 CTRL_PI_DUTY_SLEW 码 */
    slew_up = 0U;
    slew_down = 0U;
    delta = (int32_t)duty_target - (int32_t)s_duty;
    if (delta > (int32_t)CTRL_PI_DUTY_SLEW) {
        duty_target = (uint16_t)(s_duty + CTRL_PI_DUTY_SLEW);
        slew_up = 1U;
    } else if (delta < -(int32_t)CTRL_PI_DUTY_SLEW) {
        duty_target = (uint16_t)(s_duty - CTRL_PI_DUTY_SLEW);
        slew_down = 1U;
    }

    /* 条件积分抗饱和：输出钳位或变化率受限时，禁止继续向受限方向积分 */
    if (!(((u_sat_hi != 0U) || (slew_up != 0U)) && (e_mv > 0)) &&
        !(((u_sat_lo != 0U) || (slew_down != 0U)) && (e_mv < 0))) {
        s_integral_q12 += CTRL_KI_Q12 * e_mv;
    }
    if (s_integral_q12 > CTRL_I_LIMIT_Q12) {
        s_integral_q12 = CTRL_I_LIMIT_Q12;
    } else if (s_integral_q12 < -CTRL_I_LIMIT_Q12) {
        s_integral_q12 = -CTRL_I_LIMIT_Q12;
    }

    s_duty = duty_target;
    BSP_PWM_SetDuty(s_duty);
}

