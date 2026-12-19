#include "bsp_pwm.h"
#include "stm32f1xx_hal.h"

/* F1 BDTR 位定义（HAL 宏在部分版本缺失时兜底） */
#ifndef TIM_BDTR_OSSI
#define TIM_BDTR_OSSI (1U << 10)
#endif
#ifndef TIM_BDTR_OSSR
#define TIM_BDTR_OSSR (1U << 11)
#endif
#ifndef TIM_BDTR_BKE
#define TIM_BDTR_BKE  (1U << 12)
#endif
#ifndef TIM_BDTR_BKP
#define TIM_BDTR_BKP  (1U << 13)
#endif
#ifndef TIM_BDTR_MOE
#define TIM_BDTR_MOE  (1U << 15)
#endif

static void pwm_gpio_config(void)
{
    uint32_t tmp;

    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();

    /* PA8 -> TIM1_CH1，复用推挽 50 MHz */
    tmp = GPIOA->CRH;
    tmp &= ~(0xFU << 0);
    tmp |= (0xBU << 0);          /* MODE=11, CNF=10 */
    GPIOA->CRH = tmp;

    /* PB13 -> TIM1_CH1N，复用推挽 50 MHz */
    tmp = GPIOB->CRH;
    tmp &= ~(0xFU << 20);
    tmp |= (0xBU << 20);         /* MODE=11, CNF=10 */
    GPIOB->CRH = tmp;

    /* PB12 -> TIM1_BKIN，浮空输入（外部 R30 10k 下拉） */
    tmp = GPIOB->CRH;
    tmp &= ~(0xFU << 16);
    tmp |= (0x4U << 16);         /* MODE=00, CNF=01 */
    GPIOB->CRH = tmp;
}

void BSP_PWM_Init(void)
{
    pwm_gpio_config();

    __HAL_RCC_TIM1_CLK_ENABLE();

    /* 先停计数器，配置时基与输出 */
    TIM1->CR1  = 0U;
    TIM1->PSC  = 0U;
    TIM1->ARR  = BSP_PWM_ARR;
    TIM1->RCR  = 0U;
    TIM1->CCR1 = 0U;

    /* CH1：PWM 模式 1，预装载使能 */
    TIM1->CCMR1 = TIM_CCMR1_OC1M_2 | TIM_CCMR1_OC1M_1 | TIM_CCMR1_OC1PE;

    /* CH1 与 CH1N 输出使能，高电平有效 */
    TIM1->CCER = TIM_CCER_CC1E | TIM_CCER_CC1NE;

    /* 死区 14*tDTS=194 ns；BKIN 高有效（BKP=1）；OSSI/OSSR=1；MOE=0 */
    TIM1->BDTR = (uint32_t)0x0EU | TIM_BDTR_OSSI | TIM_BDTR_OSSR |
                 TIM_BDTR_BKE | TIM_BDTR_BKP;

    /* 产生更新事件，把 PSC/ARR/CCR 装入影子寄存器 */
    TIM1->EGR = TIM_EGR_UG;
    TIM1->SR  = 0U;

    /* 边沿对齐、向上计数、ARPE=1、启动计数器（MOE 仍为 0） */
    TIM1->CR1 = TIM_CR1_ARPE | TIM_CR1_CEN;
}

void BSP_PWM_SetDuty(uint16_t ccr)
{
    if (ccr > BSP_PWM_ARR) {
        ccr = BSP_PWM_ARR;
    }
    TIM1->CCR1 = ccr;
}

void BSP_PWM_Enable(void)
{
    /* 清掉上电/重试前可能残留的 BIF；若 break 仍有效，硬件会再次清 MOE */
    BSP_PWM_ClearBreak();
    TIM1->BDTR |= TIM_BDTR_MOE;
}

void BSP_PWM_SafeOff(void)
{
    /* 先清 MOE，再清 CCR；OSSI=1 时 HO/LO 均回到无效低电平 */
    TIM1->BDTR &= ~TIM_BDTR_MOE;
    TIM1->CCR1 = 0U;
}

uint8_t BSP_PWM_IsBreakActive(void)
{
    return ((TIM1->SR & TIM_SR_BIF) != 0U) ? 1U : 0U;
}

void BSP_PWM_ClearBreak(void)
{
    /* BIF 为写 0 清零，写 1 无影响 */
    TIM1->SR = (uint32_t)~TIM_SR_BIF;
}
