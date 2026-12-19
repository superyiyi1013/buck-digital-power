#include "bsp_gpio.h"
#include "stm32f1xx_hal.h"

/* 测试工程 GPIO 初始化（无功率级）：
 * - 关闭 JTAG、保留 SWD（释放 PB3/PB4/PA15）
 * - LED PB3/PB4/PB5 推挽输出，先置高（共阳低电平点亮 -> 灭）
 * - 按键 PC13/PC14/PC15/PA2 输入上拉（按下为低）
 * - 其余未用引脚全部模拟输入高阻，其中显式包含：
 *     PA8 / PB13 (PWM_H / PWM_L)、PB12 (TIM1_BKIN)、PA3/PA4 (ADC_V / ADC_I)、PA5 (ADC_NTC)
 *   本工程不初始化 TIM1/PWM，也不驱动 PA8/PB13/PB12。
 * - 不触碰 PA9/PA10（USART1）与 PB6/PB7（I2C1），这两个外设由 MX_USART1/MX_I2C1 配置。
 */
#define GPIO_MODE_IN_ANALOG   0x0U   /* MODE=00, CNF=00 */
#define GPIO_MODE_IN_PULL     0x8U   /* MODE=00, CNF=10 */
#define GPIO_MODE_OUT_PP_2M   0x2U   /* MODE=10, CNF=00 */
#define GPIO_CNF_IN           0x0U
#define GPIO_CNF_OUT_PP       0x0U

static void gpio_config_pin(GPIO_TypeDef *port, uint16_t pin, uint8_t mode, uint8_t cnf)
{
    uint32_t pos;
    volatile uint32_t *reg;
    uint32_t tmp;

    if (pin < 8U) {
        pos = (uint32_t)pin * 4U;
        reg = &port->CRL;
    } else {
        pos = ((uint32_t)pin - 8U) * 4U;
        reg = &port->CRH;
    }

    tmp = *reg;
    tmp &= ~(0xFUL << pos);
    tmp |= ((uint32_t)(cnf | mode) << pos);
    *reg = tmp;
}

void BSP_GPIO_Init(void)
{
    static const uint16_t pa_analog[] = {0U, 1U, 3U, 4U, 5U, 6U, 7U, 8U, 11U, 12U, 15U};
    static const uint16_t pb_analog[] = {0U, 1U, 8U, 9U, 10U, 11U, 12U, 13U, 14U, 15U};
    uint32_t i;

    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_GPIOC_CLK_ENABLE();
    __HAL_RCC_AFIO_CLK_ENABLE();

    /* 关闭 JTAG、保留 SWD，释放 PA15/PB3/PB4 */
    __HAL_AFIO_REMAP_SWJ_NOJTAG();

    /* LED 先置高（灭），再切输出模式，避免上电瞬间点亮 */
    GPIOB->BSRR = (uint32_t)((1U << 3) | (1U << 4) | (1U << 5));
    gpio_config_pin(GPIOB, 3U, GPIO_MODE_OUT_PP_2M, GPIO_CNF_OUT_PP);
    gpio_config_pin(GPIOB, 4U, GPIO_MODE_OUT_PP_2M, GPIO_CNF_OUT_PP);
    gpio_config_pin(GPIOB, 5U, GPIO_MODE_OUT_PP_2M, GPIO_CNF_OUT_PP);

    /* 按键输入上拉：PC13/PC14/PC15/PA2，按下为低 */
    GPIOC->BSRR = (uint32_t)((1U << 13) | (1U << 14) | (1U << 15));
    gpio_config_pin(GPIOC, 13U, GPIO_MODE_IN_PULL, GPIO_CNF_IN);
    gpio_config_pin(GPIOC, 14U, GPIO_MODE_IN_PULL, GPIO_CNF_IN);
    gpio_config_pin(GPIOC, 15U, GPIO_MODE_IN_PULL, GPIO_CNF_IN);
    GPIOA->BSRR = (uint32_t)(1U << 2);
    gpio_config_pin(GPIOA, 2U, GPIO_MODE_IN_PULL, GPIO_CNF_IN);

    /* 其余全部模拟输入高阻（不接地），功率相关引脚保持不被驱动 */
    for (i = 0U; i < (sizeof(pa_analog) / sizeof(pa_analog[0])); i++) {
        GPIOA->BRR = (uint32_t)(1U << pa_analog[i]);
        gpio_config_pin(GPIOA, pa_analog[i], GPIO_MODE_IN_ANALOG, GPIO_CNF_IN);
    }
    for (i = 0U; i < (sizeof(pb_analog) / sizeof(pb_analog[0])); i++) {
        GPIOB->BRR = (uint32_t)(1U << pb_analog[i]);
        gpio_config_pin(GPIOB, pb_analog[i], GPIO_MODE_IN_ANALOG, GPIO_CNF_IN);
    }
}
