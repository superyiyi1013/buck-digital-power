#include "test_ntc.h"
#include "bsp_ntc.h"
#include <math.h>

#define NTC_SAMPLES       16U
#define NTC_R31_OHM       10000.0f
#define NTC_R25_OHM       100000.0f
#define NTC_BETA          3950.0f
#define NTC_T25_K         298.15f

static NTC_Info_t s_info;

void NTC_Test_Init(void)
{
    s_info.raw = 0U;
    s_info.raw_min = 0U;
    s_info.raw_max = 0U;
    s_info.mv = 0U;
    s_info.r_ohm = 0U;
    s_info.temp_dc = 0;
    s_info.flags = 0U;
    s_info.valid = 0U;
}

void NTC_Test_Sample(void)
{
    uint32_t sum = 0U;
    uint16_t mn = 0xFFFFU;
    uint16_t mx = 0U;
    uint8_t ok = 0U;
    uint8_t i;
    uint16_t raw;
    uint8_t flags = 0U;

    for (i = 0U; i < NTC_SAMPLES; i++) {
        uint16_t r = BSP_NTC_ReadRaw();
        if (r == 0xFFFFU) {
            flags |= NTC_FLAG_TIMEOUT;
            continue;
        }
        if (r > 4095U) {
            r = 4095U;
        }
        sum += (uint32_t)r;
        if (r < mn) {
            mn = r;
        }
        if (r > mx) {
            mx = r;
        }
        ok++;
    }

    if (ok == 0U) {
        s_info.valid = 0U;
        s_info.flags = (uint8_t)(flags | NTC_FLAG_TIMEOUT);
        return;
    }

    raw = (uint16_t)((sum + (uint32_t)(ok / 2U)) / (uint32_t)ok);
    s_info.raw = raw;
    s_info.raw_min = mn;
    s_info.raw_max = mx;
    s_info.mv = (uint16_t)(((uint32_t)raw * 3300UL + 2047UL) / 4095UL);
    s_info.valid = 1U;
    s_info.r_ohm = 0U;
    s_info.temp_dc = 0;

    if (raw >= 4000U) {
        flags |= NTC_FLAG_OPEN;
    } else if (raw <= 41U) {
        flags |= NTC_FLAG_SHORT;
    } else {
        /* R_NTC = 10k * raw / (4095 - raw) */
        uint32_t denom = 4095UL - (uint32_t)raw;
        s_info.r_ohm = (10000UL * (uint32_t)raw + (denom / 2UL)) / denom;
        if (s_info.r_ohm > 0UL) {
            float rf = (float)s_info.r_ohm;
            float tk = 1.0f / ((1.0f / NTC_T25_K) + (logf(rf / NTC_R25_OHM) / NTC_BETA));
            float tc = tk - 273.15f;
            if (tc >= 0.0f) {
                s_info.temp_dc = (int32_t)(tc * 10.0f + 0.5f);
            } else {
                s_info.temp_dc = (int32_t)(tc * 10.0f - 0.5f);
            }
            if ((s_info.temp_dc < -200) || (s_info.temp_dc > 1250)) {
                flags |= NTC_FLAG_RANGE;
            }
        } else {
            flags |= NTC_FLAG_RANGE;
        }
    }
    s_info.flags = flags;
}

const NTC_Info_t *NTC_Test_GetInfo(void)
{
    return &s_info;
}

TestRes_t NTC_Test_Check(void)
{
    if (s_info.valid == 0U) {
        return TEST_RES_FAIL;
    }
    if ((s_info.flags & (NTC_FLAG_OPEN | NTC_FLAG_SHORT | NTC_FLAG_RANGE | NTC_FLAG_TIMEOUT)) != 0U) {
        return TEST_RES_FAIL;
    }
    /* 室温窗口 10.0..40.0 C：超出只告警（可能环境温度异常），不判失败 */
    if ((s_info.temp_dc < 100) || (s_info.temp_dc > 400)) {
        return TEST_RES_WARN;
    }
    return TEST_RES_PASS;
}
