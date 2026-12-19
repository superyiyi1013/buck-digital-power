#ifndef __TEST_MCU_H
#define __TEST_MCU_H

#include <stdint.h>
#include "test_types.h"

typedef struct {
    uint8_t  hse_ready;
    uint8_t  sysclk_src;      /* 0=HSI, 1=HSE, 2=PLL, 3=UNKNOWN */
    uint32_t hclk_hz;
    uint32_t pclk1_hz;
    uint32_t pclk2_hz;
    uint8_t  adc_div;         /* 2 / 4 / 6 / 8 */
    uint32_t reset_csr;       /* 上电时 RCC->CSR 快照 */
    char     reset_str[32];   /* 例：POR+PIN / IWDG / SFTRST */
    uint16_t flash_kb;
    uint32_t uid[3];
    uint16_t tim4_ticks_1s;   /* 1 s 内 TIM4 10 ms 中断计数（期望 100） */
    uint16_t systick_ms_1s;   /* 1 s 内 SysTick 毫秒计数（期望 1000） */
    uint8_t  tick_valid;
} MCU_Info_t;

void MCU_Test_Init(void);            /* 抓复位原因/时钟/Flash/UID，并清复位标志 */
void MCU_Test_MeasureTick(void);     /* 阻塞 1 s，用 TIM4 计数校验 SysTick */
const MCU_Info_t *MCU_Test_GetInfo(void);
TestRes_t MCU_Test_Check(void);

#endif /* __TEST_MCU_H */
