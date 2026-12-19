#include "bsp_gpio.h"
#include "stm32f1xx_hal.h"

/* GPIO 模式编码（F1 的 CRL/CRH：2 位 MODE + 2 位 CNF）
 * 输入：MODE=00，CNF=00 模拟、01 浮空、10 上/下拉（ODR 选上拉）
 * 输出：MODE=01/10/11 对应 10/2/50 MHz，CNF=00 推挽、01 开漏
 * 复用输出：MODE=11 50 MHz，CNF=10 复用推挽
 */
#define GPIO_MODE_IN_ANALOG   0x0U   /* MODE=00, CNF=00 */
#define GPIO_MODE_IN_FLOAT    0x4U   /* MODE=00, CNF=01 */
#define GPIO_MODE_IN_PULL     0x8U   /* MODE=00, CNF=10 */
#define GPIO_MODE_OUT_PP_2M   0x2U   /* MODE=10, CNF=00 */
#define GPIO_MODE_AF_PP_50M   0xBU   /* MODE=11, CNF=10 */
#define GPIO_CNF_IN           0x0U
#define GPIO_CNF_OUT_PP       0x0U
#define GPIO_CNF_AF_PP        0x2U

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
    tmp &= ~(0xFU << pos);
    tmp |= ((uint32_t)(cnf | mode) << pos);
    *reg = tmp;
}

void BSP_GPIO_Init(void)
{
    static const uint16_t pa_unused[] = {0U, 1U, 6U, 7U, 11U, 12U, 15U};
    static const uint16_t pb_unused[] = {0U, 1U, 8U, 9U, 10U, 11U, 14U, 15U};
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

    /* 15 个空脚：模拟输入，ODR=0，不接地 */
    for (i = 0U; i < (sizeof(pa_unused) / sizeof(pa_unused[0])); i++) {
        GPIOA->BRR = (uint32_t)(1U << pa_unused[i]);
        gpio_config_pin(GPIOA, pa_unused[i], GPIO_MODE_IN_ANALOG, GPIO_CNF_IN);
    }
    for (i = 0U; i < (sizeof(pb_unused) / sizeof(pb_unused[0])); i++) {
        GPIOB->BRR = (uint32_t)(1U << pb_unused[i]);
        gpio_config_pin(GPIOB, pb_unused[i], GPIO_MODE_IN_ANALOG, GPIO_CNF_IN);
    }
}
