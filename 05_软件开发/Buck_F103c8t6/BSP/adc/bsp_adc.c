#include "bsp_adc.h"
#include "bsp_pwm.h"
#include "adc.h"
#include "stm32f1xx_hal.h"

/* ADC1 由 TIM3 TRGO（OC3REF，CCR3=180 -> 2.5 us）触发；TIM3 由 TIM1
 * 更新事件复位锁相。不使用 TIM1_CC3：其触发受 CC3E/MOE 门控，MOE=0 时
 * 无法在自检阶段产生触发。
 * DMA 每次搬运 10 组 V/I（20 个半字），TC 中断即 20 kHz 控制节拍。
 */
#define BSP_ADC_CCR3_VALUE     180U
#define BSP_ADC_DMA_SAMPLES    10U
#define BSP_ADC_DMA_HALFWORDS  (BSP_ADC_DMA_SAMPLES * 2U)

static volatile uint16_t s_dma[BSP_ADC_DMA_HALFWORDS];
static volatile uint16_t s_v_filt;
static volatile uint16_t s_i_filt;
static volatile uint16_t s_ntc_raw;
/* 一阶低通 (3y+x)/4 的 Q8 分数状态：q8 = 滤波值 * 256（uint32_t）。
 * 整数除法 (3y+x)/4 会截断，恒定输入下稳态不动点最多偏 3 个原始码；
 * 用 Q8 状态 + 四舍五入（+2 后除 4，输出 +128 后右移 8）消除该偏置。
 * 溢出安全：raw<=4095，q8<=1048320，3*q8+sample_q8+2<=4193282 < 2^32。 */
static uint32_t s_v_filt_q8;
static uint32_t s_i_filt_q8;
static uint32_t s_ntc_q8;
static volatile uint32_t s_conv_count;
static volatile uint8_t  s_ready;
static uint8_t  s_ntc_valid;
static uint8_t  s_init_ok;
static uint8_t  s_adc2_ready;
static uint32_t s_ntc_timeout_count;
static BSP_ADC_Callback_t s_callback;

static uint8_t adc1_fast_init(void)
{
    ADC_ChannelConfTypeDef sConfig = {0};

    /* 覆盖 CubeMX 生成的默认 ADC1 配置（3 通道/28.5 周期/软件触发）。
     * v3.8 起 main.c 不再调用 MX_ADC1_Init()，Instance 等句柄必需字段必须在此赋值：
     * 缺 hadc1.Instance=ADC1 时 HAL_ADC_Init 的 MspInit 门控不成立，
     * ADC1 时钟/PA3-5/DMA 均不初始化，ADC_ConversionStop_Disable 访问
     * NULL 句柄触发 HardFault（2026-12-16 上板实测）。 */
    hadc1.Instance = ADC1;
    hadc1.Init.ScanConvMode = ADC_SCAN_ENABLE;
    hadc1.Init.ContinuousConvMode = DISABLE;
    hadc1.Init.DiscontinuousConvMode = DISABLE;
    hadc1.Init.ExternalTrigConv = ADC_EXTERNALTRIGCONV_T3_TRGO;
    hadc1.Init.DataAlign = ADC_DATAALIGN_RIGHT;
    hadc1.Init.NbrOfConversion = 2U;
    if (HAL_ADC_Init(&hadc1) != HAL_OK) {
        return 0U;
    }

    sConfig.Channel = ADC_CHANNEL_3;
    sConfig.Rank = ADC_REGULAR_RANK_1;
    sConfig.SamplingTime = ADC_SAMPLETIME_7CYCLES_5;
    if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK) {
        return 0U;
    }

    sConfig.Channel = ADC_CHANNEL_4;
    sConfig.Rank = ADC_REGULAR_RANK_2;
    if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK) {
        return 0U;
    }
    return 1U;
}

static void adc2_ntc_init(void)
{
    uint32_t i;
    uint32_t guard;

    __HAL_RCC_ADC2_CLK_ENABLE();
    ADC2->CR1 = 0U;
    ADC2->CR2 = 0U;
    ADC2->SQR1 = 0U;                 /* L=0: 1 个转换 */
    ADC2->SQR3 = 5U;                 /* 规则组 rank1 = 通道 5 (PA5) */
    ADC2->SMPR2 &= ~(7UL << 15);     /* SMP5 = 55.5 周期（NTC 分压源阻抗约 9 kΩ） */
    ADC2->SMPR2 |= (5UL << 15);
    /* STM32F1 软件触发（SWSTART）的两个必要配置，缺一则 SWSTART 无效、EOC 永不置位：
     *   1) EXTSEL[2:0]=111（选择 SWSTART 作为规则组触发源，对应 ADC_SOFTWARE_START）；
     *   2) EXTTRIG=1（触发极性总开关，HAL_ADC_Start 置 SWSTART 时也会同时置位）。
     * 须在 ADON 之前写入（CR2 已在函数开头清零）。 */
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
    s_adc2_ready = 1U;               /* 校准完成，允许 BSP_ADC_UpdateNTC() 采样 */
}

/* TIM3 200 kHz 触发；TIM1 更新事件作 TRGO 复位 TIM3，使 CCR3=180 对应
 * PWM 周期起点后 2.5 us。TIM3 为通用定时器，触发不经过 MOE/输出级。 */
static void adc_trigger_tim3_init(void)
{
    __HAL_RCC_TIM3_CLK_ENABLE();

    /* TIM1 TRGO=更新事件：只影响 TRGO，不改 PWM 输出 */
    TIM1->CR2 = (TIM1->CR2 & ~TIM_CR2_MMS) | TIM_CR2_MMS_1;

    TIM3->CR1   = 0U;
    TIM3->PSC   = 0U;
    TIM3->ARR   = BSP_PWM_ARR;
    TIM3->CCR3  = BSP_ADC_CCR3_VALUE;
    TIM3->CCMR2 = TIM_CCMR2_OC3M_2 | TIM_CCMR2_OC3M_1 |
                  TIM_CCMR2_OC3M_0 | TIM_CCMR2_OC3PE;
    TIM3->CR2   = TIM_CR2_MMS_2 | TIM_CR2_MMS_1;   /* TRGO=OC3REF */
    TIM3->SMCR  = TIM_SMCR_SMS_2;                  /* TS=ITR0, SMS=复位 */
    TIM3->EGR   = TIM_EGR_UG;
    TIM3->SR    = 0U;
    TIM3->CR1   = TIM_CR1_ARPE | TIM_CR1_CEN;
}

void BSP_ADC_Init(void)
{
    s_v_filt = 0U;
    s_i_filt = 0U;
    s_ntc_raw = 0U;
    s_v_filt_q8 = 0U;
    s_i_filt_q8 = 0U;
    s_ntc_q8 = 0U;
    s_conv_count = 0U;
    s_ready = 0U;
    s_ntc_valid = 0U;
    s_init_ok = 0U;
    s_adc2_ready = 0U;
    s_ntc_timeout_count = 0U;

    if (adc1_fast_init() == 0U) {
        BSP_PWM_SafeOff();
        return;
    }
    adc2_ntc_init();

    /* ADC 触发源：TIM3 TRGO，与 TIM1 更新事件锁相；不再使用 TIM1_CC3 */
    adc_trigger_tim3_init();

    if (HAL_ADCEx_Calibration_Start(&hadc1) != HAL_OK) {
        BSP_PWM_SafeOff();
        return;
    }
    if (HAL_ADC_Start_DMA(&hadc1, (uint32_t *)s_dma, BSP_ADC_DMA_HALFWORDS) != HAL_OK) {
        BSP_PWM_SafeOff();
        return;
    }

    s_init_ok = 1U;
    BSP_ADC_UpdateNTC();
}

void BSP_ADC_UpdateNTC(void)
{
    uint16_t n;
    uint32_t guard = 10000U;

    if (s_adc2_ready == 0U) {
        return;
    }
    /* 与 HAL_ADC_Start 一致：SWSTART 与 EXTTRIG 同时置位才真正启动转换 */
    ADC2->CR2 |= (ADC_CR2_SWSTART | ADC_CR2_EXTTRIG);
    while (((ADC2->SR & ADC_SR_EOC) == 0U) && (guard > 0U)) {
        guard--;
    }
    if ((ADC2->SR & ADC_SR_EOC) != 0U) {
        n = (uint16_t)ADC2->DR;      /* 读 DR 清 EOC */
        if (s_ntc_valid == 0U) {
            s_ntc_q8 = (uint32_t)n << 8;   /* 首个样本直接初始化 Q8 状态 */
            s_ntc_raw = n;
            s_ntc_valid = 1U;
        } else {
            /* Q8 分数低通（同 ADC1 快环）：四舍五入消除整数截断偏置 */
            s_ntc_q8 = (3U * s_ntc_q8 + ((uint32_t)n << 8) + 2U) / 4U;
            s_ntc_raw = (uint16_t)((s_ntc_q8 + 128U) >> 8);
        }
    } else {
        /* 失效安全：超时置 0 并清有效标志，使 PROTECT 判 NTC 故障；
         * 同时避免恢复后按 (3*old+new)/4 长期偏低（Q8 状态一并清零）。 */
        s_ntc_valid = 0U;
        s_ntc_raw   = 0U;
        s_ntc_q8    = 0U;
        s_ntc_timeout_count++;
    }
}

uint16_t BSP_ADC_CalibrateZero(uint16_t samples)
{
    uint32_t sum = 0U;
    uint16_t i;

    if ((s_init_ok == 0U) || (samples == 0U)) {
        return 0U;
    }
    HAL_Delay(5U);
    for (i = 0U; i < samples; i++) {
        sum += (uint32_t)s_i_filt;
        HAL_Delay(1U);
    }
    return (uint16_t)(sum / samples);
}

void BSP_ADC_SetCallback(BSP_ADC_Callback_t cb)
{
    s_callback = cb;
}

uint16_t BSP_ADC_GetVRaw(void)
{
    return s_v_filt;
}

uint16_t BSP_ADC_GetIRaw(void)
{
    return s_i_filt;
}

uint16_t BSP_ADC_GetNTCRaw(void)
{
    return s_ntc_raw;
}

uint8_t BSP_ADC_IsNTCValid(void)
{
    return s_ntc_valid;
}

uint32_t BSP_ADC_GetNTCTimeoutCount(void)
{
    return s_ntc_timeout_count;
}

uint32_t BSP_ADC_GetConvCount(void)
{
    return s_conv_count;
}

uint8_t BSP_ADC_IsReady(void)
{
    return s_ready;
}

void HAL_ADC_ConvCpltCallback(ADC_HandleTypeDef *hadc)
{
    uint32_t sum_v = 0U;
    uint32_t sum_i = 0U;
    uint16_t v;
    uint16_t i;
    uint8_t k;

    if (hadc->Instance != ADC1) {
        return;
    }

    for (k = 0U; k < BSP_ADC_DMA_SAMPLES; k++) {
        sum_v += (uint32_t)s_dma[2U * k];
        sum_i += (uint32_t)s_dma[2U * k + 1U];
    }
    v = (uint16_t)(sum_v / BSP_ADC_DMA_SAMPLES);
    i = (uint16_t)(sum_i / BSP_ADC_DMA_SAMPLES);

    if (s_conv_count == 0U) {
        /* 首个样本直接初始化 Q8 分数状态，低通输出即原始均值 */
        s_v_filt_q8 = (uint32_t)v << 8;
        s_i_filt_q8 = (uint32_t)i << 8;
        s_v_filt = v;
        s_i_filt = i;
    } else {
        /* 一阶低通 y = (3y + x) / 4，Q8 分数状态 + 四舍五入：
         * q8 = (3*q8 + sample*256 + 2) / 4，输出 (q8 + 128) >> 8，
         * 避免整数截断在恒定输入下产生最多 3 码的稳态偏置。 */
        s_v_filt_q8 = (3U * s_v_filt_q8 + ((uint32_t)v << 8) + 2U) / 4U;
        s_i_filt_q8 = (3U * s_i_filt_q8 + ((uint32_t)i << 8) + 2U) / 4U;
        s_v_filt = (uint16_t)((s_v_filt_q8 + 128U) >> 8);
        s_i_filt = (uint16_t)((s_i_filt_q8 + 128U) >> 8);
    }
    s_conv_count++;
    s_ready = 1U;

    if (s_callback != 0) {
        /* 快值（10 组均值）与低通值同时给出：保护/捕获用快值，控制/显示用低通值 */
        s_callback(v, i, s_v_filt, s_i_filt, s_ntc_raw);
    }
}

void HAL_ADC_ErrorCallback(ADC_HandleTypeDef *hadc)
{
    if (hadc->Instance == ADC1) {
        /* 采样链故障：禁止再次启动，进入安全关断 */
        s_ready = 0U;
        BSP_PWM_SafeOff();
    }
}

