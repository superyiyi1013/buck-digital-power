#include "calib.h"

#define CALIB_Q12_SHIFT  12
#define CALIB_Q12_ONE    4096L

/* 本板实测默认增益（2026-12-16，1.5 A 标定点 raw=1084/target=1500 mA）：
 *   V = 1.000（4096），I = 4257（1.039，IG=1039）
 * Flash 有有效记录时覆盖此默认值；cal reset 回到此默认值。
 * 换板/换 R3/换 INA180 后应重新标定，不要沿用 4257。 */
#define CALIB_V_GAIN_DEFAULT_Q12  4096L
#define CALIB_I_GAIN_DEFAULT_Q12  4257L

/* 增益合法范围 0.5~2.0；超出说明校准点/采样链异常，拒绝写入。
 * 硬件 BKIN 仍是独立后备，软件限流不作为唯一安全边界。 */
#define CALIB_GAIN_MIN_Q12  2048L
#define CALIB_GAIN_MAX_Q12  8192L

static uint16_t s_i_zero;
static uint8_t  s_i_valid;
static int32_t  s_v_gain_q12 = CALIB_Q12_ONE;
static int32_t  s_i_gain_q12 = CALIB_Q12_ONE;

void CALIB_Init(void)
{
    s_i_zero = 0U;
    s_i_valid = 1U;
    s_v_gain_q12 = CALIB_V_GAIN_DEFAULT_Q12;
    s_i_gain_q12 = CALIB_I_GAIN_DEFAULT_Q12;
}

void CALIB_SetZero(uint16_t raw)
{
    s_i_zero = raw;
    /* INA180A1 为单向放大，0 A 时输出接近 0；零点码值过大即为通道异常，
     * 后续电流读数只能作为无效值处理（上板诊断用 IV=0 指示）。 */
    s_i_valid = (raw <= CALIB_I_ZERO_MAX) ? 1U : 0U;
}

uint8_t CALIB_IsIValid(void)
{
    return s_i_valid;
}

uint16_t CALIB_VoutMv(uint16_t raw)
{
    uint32_t base_mv = ((uint32_t)raw * 2466U) / 1000U;
    return (uint16_t)(((int32_t)base_mv * s_v_gain_q12) >> CALIB_Q12_SHIFT);
}

uint16_t CALIB_IoutMa(uint16_t raw)
{
    uint32_t r;
    uint32_t base_ma;

    if (raw > s_i_zero) {
        r = (uint32_t)(raw - s_i_zero);
    } else {
        r = 0U;
    }
    base_ma = (r * 1343U) / 1000U;
    return (uint16_t)(((int32_t)base_ma * s_i_gain_q12) >> CALIB_Q12_SHIFT);
}

uint16_t CALIB_GetIZero(void)
{
    return s_i_zero;
}

uint16_t CALIB_GetVGainPermille(void)
{
    return (uint16_t)((s_v_gain_q12 * 1000L) / CALIB_Q12_ONE);
}

uint16_t CALIB_GetIGainPermille(void)
{
    return (uint16_t)((s_i_gain_q12 * 1000L) / CALIB_Q12_ONE);
}

/* ---------- NTC 温度查表（脚本生成，禁止手改）----------
 * R_ntc = 10000*raw/(4095-raw)；T(K)=1/(1/298.15 + ln(R/100000)/3950)
 * 覆盖 -20~110 ℃、步进 5 ℃、共 27 点；raw 升序（温度降序），线性插值。
 * v4.3 显示校准：在查表插值结果上叠加 4 点分段线性修正（整数、仅显示用，
 * 不参与保护判决；保护仍用 2291/2611/4000/41 码值）。
 * 锚点（查表 t -> 热成像参考，2026-12-21 热成像实测）：
 *   (267,230) 未启动 23.0 ℃、(412,510) 5Ω/1.03A 51.0 ℃、
 *   (507,700) 2Ω +1:00 70.0 ℃、(549,720) +1:50 72.0 ℃；区间外为外推。
 * 自检：CALIB_NtcTempDeciC(3804) = 153 (15.3 ℃)（查表 190 → 190-37=153）。 */

/* v4.3 显示校准：查表温度 t（0.1 ℃）-> 修正后显示温度（0.1 ℃）。
 * t<=267 → t-37；267<t<412 → (267,230)-(412,510) 线性；
 * 412<=t<=507 → (412,510)-(507,700) 线性；507<t<549 → (507,700)-(549,720) 线性；
 * t>=549 → 720+(t-549)*476/1000。全整数运算（int32_t 中间量，向零截断）。
 * 仅修正人读显示，保护判决用原始码，不受本函数影响。 */
static int16_t ntc_display_corr(int16_t t)
{
    int32_t d;
    int32_t out;

    if (t <= 267) {
        out = (int32_t)t - 37;
    } else if (t < 412) {
        d = (int32_t)t - 267;
        out = 230 + (d * 280) / 145;
    } else if (t <= 507) {
        d = (int32_t)t - 412;
        out = 510 + (d * 190) / 95;
    } else if (t < 549) {
        d = (int32_t)t - 507;
        out = 700 + (d * 20) / 42;
    } else {
        d = (int32_t)t - 549;
        out = 720 + (d * 476) / 1000;
    }
    return (int16_t)out;
}

typedef struct {
    uint16_t raw;
    int16_t  temp_deci_c;
} NtcPoint_t;

static const NtcPoint_t s_ntc_table[] = {
    { 1417u,  1100 },
    { 1546u,  1050 },
    { 1683u,  1000 },
    { 1827u,   950 },
    { 1977u,   900 },
    { 2133u,   850 },
    { 2291u,   800 },
    { 2452u,   750 },
    { 2611u,   700 },
    { 2768u,   650 },
    { 2920u,   600 },
    { 3066u,   550 },
    { 3202u,   500 },
    { 3329u,   450 },
    { 3445u,   400 },
    { 3549u,   350 },
    { 3642u,   300 },
    { 3723u,   250 },
    { 3792u,   200 },
    { 3852u,   150 },
    { 3902u,   100 },
    { 3943u,    50 },
    { 3977u,     0 },
    { 4004u,   -50 },
    { 4026u,  -100 },
    { 4043u,  -150 },
    { 4057u,  -200 }
};

#define NTC_TABLE_LEN (sizeof(s_ntc_table) / sizeof(s_ntc_table[0]))

int16_t CALIB_NtcTempDeciC(uint16_t raw)
{
    uint8_t i;
    int32_t r0;
    int32_t r1;
    int32_t t0;
    int32_t t1;

    if ((raw >= 4000U) || (raw <= 41U)) {
        return NTC_TEMP_INVALID;          /* 开路 / 短路 */
    }
    if (raw <= s_ntc_table[0].raw) {
        return ntc_display_corr(s_ntc_table[0].temp_deci_c);
    }
    if (raw >= s_ntc_table[NTC_TABLE_LEN - 1U].raw) {
        return ntc_display_corr(s_ntc_table[NTC_TABLE_LEN - 1U].temp_deci_c);
    }
    for (i = 0U; i < (uint8_t)(NTC_TABLE_LEN - 1U); i++) {
        r0 = (int32_t)s_ntc_table[i].raw;
        r1 = (int32_t)s_ntc_table[i + 1U].raw;
        if ((raw >= r0) && (raw <= r1)) {
            t0 = (int32_t)s_ntc_table[i].temp_deci_c;
            t1 = (int32_t)s_ntc_table[i + 1U].temp_deci_c;
            return ntc_display_corr((int16_t)(t0 + ((t1 - t0) * ((int32_t)raw - r0)) / (r1 - r0)));
        }
    }
    return NTC_TEMP_INVALID;
}

static int32_t gain_clamp(int32_t g)
{
    if (g < CALIB_GAIN_MIN_Q12) {
        return CALIB_GAIN_MIN_Q12;
    }
    if (g > CALIB_GAIN_MAX_Q12) {
        return CALIB_GAIN_MAX_Q12;
    }
    return g;
}

/* 写入电流标定点：raw 必须大于零点、换算基值非零且目标电流非 0
 * （否则输入无效返回 0）；增益仍按 0.5~2.0 钳位后写入，成功返回 1。 */
uint8_t CALIB_SetICalPoint(uint16_t raw, uint16_t target_ma)
{
    uint32_t denom;
    uint32_t base_ma;

    if ((raw <= s_i_zero) || (target_ma == 0U)) {
        return 0U;
    }
    denom = (uint32_t)(raw - s_i_zero);
    base_ma = (denom * 1343U) / 1000U;
    if (base_ma == 0U) {
        return 0U;
    }
    s_i_gain_q12 = gain_clamp(((int32_t)target_ma * CALIB_Q12_ONE) / (int32_t)base_ma);
    return 1U;
}

/* 写入电压标定点：raw、换算基值与目标电压均非 0（否则输入无效返回 0）；
 * 增益仍按 0.5~2.0 钳位后写入，成功返回 1。 */
uint8_t CALIB_SetVCalPoint(uint16_t raw, uint16_t target_mv)
{
    uint32_t base_mv;

    if ((raw == 0U) || (target_mv == 0U)) {
        return 0U;
    }
    base_mv = ((uint32_t)raw * 2466U) / 1000U;
    if (base_mv == 0U) {
        return 0U;
    }
    s_v_gain_q12 = gain_clamp(((int32_t)target_mv * CALIB_Q12_ONE) / (int32_t)base_mv);
    return 1U;
}

void CALIB_SetGains(int32_t v_gain_q12, int32_t i_gain_q12)
{
    if ((v_gain_q12 < CALIB_GAIN_MIN_Q12) || (v_gain_q12 > CALIB_GAIN_MAX_Q12)) {
        return;
    }
    if ((i_gain_q12 < CALIB_GAIN_MIN_Q12) || (i_gain_q12 > CALIB_GAIN_MAX_Q12)) {
        return;
    }
    s_v_gain_q12 = v_gain_q12;
    s_i_gain_q12 = i_gain_q12;
}

void CALIB_GetGains(int32_t *v_gain_q12, int32_t *i_gain_q12)
{
    if (v_gain_q12 != 0) {
        *v_gain_q12 = s_v_gain_q12;
    }
    if (i_gain_q12 != 0) {
        *i_gain_q12 = s_i_gain_q12;
    }
}

void CALIB_ResetGains(void)
{
    s_v_gain_q12 = CALIB_V_GAIN_DEFAULT_Q12;
    s_i_gain_q12 = CALIB_I_GAIN_DEFAULT_Q12;
}

