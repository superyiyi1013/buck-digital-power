#include "bsp_ntc.h"
#include "stm32f1xx_hal.h"

/* ADC2 规则组单通道（IN5=PA5），软件触发，55.5 周期采样。
 * ADC 时钟由 SystemClock_Config() 配置为 PCLK2/6 = 12 MHz。
 * 仅使用 ADC2，不初始化 ADC1/TIM1，避免与功率级采样链产生任何耦合。
 */
void BSP_NTC_Init(void)
{
    uint32_t i;
    uint32_t guard;

    /* PA5 模拟输入（MODE=00, CNF=00）：BSP_GPIO_Init 已配置，此处再确保一次 */
    GPIOA->CRL &= ~(0xFUL << 20);

    __HAL_RCC_ADC2_CLK_ENABLE();
    ADC2->CR1 = 0U;
    ADC2->CR2 = 0U;
    ADC2->SQR1 = 0U;                 /* L=0：1 个转换 */
    ADC2->SQR2 = 0U;
    ADC2->SQR3 = 5U;                 /* rank1 = 通道 5 (PA5) */
    ADC2->SMPR2 &= ~(7UL << 15);     /* SMP5 = 55.5 周期 */
    ADC2->SMPR2 |= (5UL << 15);
    /* STM32F1 软件触发（SWSTART）的两个必要配置，缺一则写 SWSTART 位无效、EOC 永不置位：
     *   1) EXTSEL[2:0]=111（选择 SWSTART 作为规则组触发源，对应 ADC_SOFTWARE_START）；
     *   2) EXTTRIG=1（触发极性总开关，HAL_ADC_Start 置 SWSTART 时也会同时置位）。
     * 参考 stm32f1xx_hal_adc.c：SET_BIT(CR2, ADC_CR2_SWSTART | ADC_CR2_EXTTRIG)。 */
    ADC2->CR2 |= (ADC_CR2_EXTSEL_2 | ADC_CR2_EXTSEL_1 | ADC_CR2_EXTSEL_0 | ADC_CR2_EXTTRIG);
    ADC2->CR2 |= ADC_CR2_ADON;
    for (i = 0U; i < 1000U; i++) {
        __NOP();
    }
    ADC2->CR2 |= ADC_CR2_RSTCAL;
    guard = 100000U;
    while (((ADC2->CR2 & ADC_CR2_RSTCAL) != 0U) && (guard > 0U)) {
        guard--;
    }
    ADC2->CR2 |= ADC_CR2_CAL;
    guard = 100000U;
    while (((ADC2->CR2 & ADC_CR2_CAL) != 0U) && (guard > 0U)) {
        guard--;
    }
}

uint16_t BSP_NTC_ReadRaw(void)
{
    uint32_t guard = 100000U;

    /* 与 HAL_ADC_Start 一致：SWSTART 与 EXTTRIG 同时置位才真正启动转换 */
    ADC2->CR2 |= (ADC_CR2_SWSTART | ADC_CR2_EXTTRIG);
    while (((ADC2->SR & ADC_SR_EOC) == 0U) && (guard > 0U)) {
        guard--;
    }
    if ((ADC2->SR & ADC_SR_EOC) == 0U) {
        return 0xFFFFU;
    }
    return (uint16_t)(ADC2->DR & 0x0FFFU);   /* 读 DR 清 EOC */
}
