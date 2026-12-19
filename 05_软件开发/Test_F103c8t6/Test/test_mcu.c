#include "test_mcu.h"
#include "test_util.h"
#include "bsp_tick.h"
#include "stm32f1xx_hal.h"

#define MCU_FLASH_SIZE_ADDR   0x1FFFF7E0UL
#define MCU_UID_ADDR          0x1FFFF7E8UL

static MCU_Info_t s_info;

static void mcu_build_reset_str(uint32_t csr)
{
    Str_Copy(s_info.reset_str, "", sizeof(s_info.reset_str));

    if ((csr & RCC_CSR_PORRSTF) != 0U) {
        Str_Append(s_info.reset_str, "POR+", sizeof(s_info.reset_str));
    }
    if ((csr & RCC_CSR_PINRSTF) != 0U) {
        Str_Append(s_info.reset_str, "PIN+", sizeof(s_info.reset_str));
    }
    if ((csr & RCC_CSR_IWDGRSTF) != 0U) {
        Str_Append(s_info.reset_str, "IWDG+", sizeof(s_info.reset_str));
    }
    if ((csr & RCC_CSR_SFTRSTF) != 0U) {
        Str_Append(s_info.reset_str, "SFTRST+", sizeof(s_info.reset_str));
    }
    if ((csr & RCC_CSR_WWDGRSTF) != 0U) {
        Str_Append(s_info.reset_str, "WWDG+", sizeof(s_info.reset_str));
    }
    if ((csr & RCC_CSR_LPWRRSTF) != 0U) {
        Str_Append(s_info.reset_str, "LPWR+", sizeof(s_info.reset_str));
    }

    if (s_info.reset_str[0] == '\0') {
        Str_Copy(s_info.reset_str, "NONE", sizeof(s_info.reset_str));
    } else {
        /* 去掉末尾多余的 '+' */
        uint16_t n = Str_Len(s_info.reset_str);
        if (n > 0U) {
            s_info.reset_str[n - 1U] = '\0';
        }
    }
}

void MCU_Test_Init(void)
{
    uint32_t cfgr;
    uint32_t sws;
    uint32_t adcpre;
    uint32_t csr;
    volatile uint32_t *uid;

    s_info.hse_ready = ((RCC->CR & RCC_CR_HSERDY) != 0U) ? 1U : 0U;

    cfgr = RCC->CFGR;
    sws = cfgr & RCC_CFGR_SWS;
    if (sws == RCC_CFGR_SWS_PLL) {
        s_info.sysclk_src = 2U;
    } else if (sws == RCC_CFGR_SWS_HSE) {
        s_info.sysclk_src = 1U;
    } else if (sws == RCC_CFGR_SWS_HSI) {
        s_info.sysclk_src = 0U;
    } else {
        s_info.sysclk_src = 3U;
    }

    s_info.hclk_hz = HAL_RCC_GetHCLKFreq();
    s_info.pclk1_hz = HAL_RCC_GetPCLK1Freq();
    s_info.pclk2_hz = HAL_RCC_GetPCLK2Freq();

    adcpre = (cfgr & RCC_CFGR_ADCPRE) >> 14;
    switch (adcpre) {
    case 0U: s_info.adc_div = 2U; break;
    case 1U: s_info.adc_div = 4U; break;
    case 2U: s_info.adc_div = 6U; break;
    default: s_info.adc_div = 8U; break;
    }

    csr = RCC->CSR;
    s_info.reset_csr = csr;
    mcu_build_reset_str(csr);
    RCC->CSR |= RCC_CSR_RMVF;   /* 清复位标志，避免下次上电误判 */

    s_info.flash_kb = *(volatile uint16_t *)MCU_FLASH_SIZE_ADDR;
    uid = (volatile uint32_t *)MCU_UID_ADDR;
    s_info.uid[0] = uid[0];
    s_info.uid[1] = uid[1];
    s_info.uid[2] = uid[2];

    s_info.tim4_ticks_1s = 0U;
    s_info.systick_ms_1s = 0U;
    s_info.tick_valid = 0U;
}

void MCU_Test_MeasureTick(void)
{
    uint32_t t0;
    uint32_t c0;
    uint32_t t1;
    uint32_t c1;

    t0 = HAL_GetTick();
    c0 = BSP_Tick_GetCount();
    while ((uint32_t)(HAL_GetTick() - t0) < 1000U) {
        /* 等待 1 s（SysTick 1 ms 驱动） */
    }
    t1 = HAL_GetTick();
    c1 = BSP_Tick_GetCount();

    s_info.systick_ms_1s = (uint16_t)(t1 - t0);
    s_info.tim4_ticks_1s = (uint16_t)(c1 - c0);
    s_info.tick_valid = 1U;
}

const MCU_Info_t *MCU_Test_GetInfo(void)
{
    return &s_info;
}

TestRes_t MCU_Test_Check(void)
{
    if (s_info.hse_ready == 0U) {
        return TEST_RES_FAIL;
    }
    if (s_info.sysclk_src != 2U) {
        return TEST_RES_FAIL;
    }
    if ((s_info.hclk_hz != 72000000UL) ||
        (s_info.pclk1_hz != 36000000UL) ||
        (s_info.pclk2_hz != 72000000UL)) {
        return TEST_RES_FAIL;
    }
    if (s_info.adc_div != 6U) {
        return TEST_RES_FAIL;
    }
    if (s_info.flash_kb != 64U) {
        return TEST_RES_FAIL;
    }
    if (s_info.tick_valid == 0U) {
        return TEST_RES_WAIT;
    }
    if ((s_info.tim4_ticks_1s < 99U) || (s_info.tim4_ticks_1s > 101U)) {
        return TEST_RES_FAIL;
    }
    if ((s_info.systick_ms_1s < 999U) || (s_info.systick_ms_1s > 1002U)) {
        return TEST_RES_FAIL;
    }
    return TEST_RES_PASS;
}
