#ifndef __BSP_ADC_H
#define __BSP_ADC_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ADC1 快环：IN3=PA3(V)、IN4=PA4(I)，TIM3 TRGO 硬件触发（OC3REF，
 * CCR3=180，即 PWM 周期起点后约 2.5 us；TIM3 由 TIM1 更新事件复位锁相）。
 * DMA1_Channel1 循环搬运 10 组双通道样本（20 个半字），DMA 完成中断
 * 频率 = 200 kHz/10 = 20 kHz。双通道转换序列约 3.33 us：两个采样点
 * 分别在 2.5 us 与约 4.2 us，序列尾部跨过 5 us 周期边界。
 *
 * ADC2 慢环：IN5=PA5(NTC)，软件单次转换（EXTSEL=111 + EXTTRIG，SMP5=55.5 周期），
 * 主循环 100 Hz 调用 BSP_ADC_UpdateNTC()，不进入 20 kHz 控制 ISR。
 */
/* v_fast_raw/i_fast_raw：本拍 10 组均值（约 50 us 窗，未经 IIR），供保护/捕获；
 * v_filt_raw/i_filt_raw：一阶低通 (3y+x)/4 后的值，供控制/显示/遥测。
 * 低通内部用 Q8 分数状态（值=原始码*256，uint32_t）实现：
 * q8=(3*q8+sample*256+2)/4（+2 四舍五入），输出 (q8+128)>>8，
 * 消除整数除法 (3y+x)/4 截断在恒定输入下最多 3 码的稳态偏置；
 * 首个样本直接初始化 q8=sample<<8，BSP_ADC_Init() 清零。NTC 慢环同法。 */
typedef void (*BSP_ADC_Callback_t)(uint16_t v_fast_raw, uint16_t i_fast_raw,
                                   uint16_t v_filt_raw, uint16_t i_filt_raw,
                                   uint16_t ntc_raw);

void     BSP_ADC_Init(void);
void     BSP_ADC_UpdateNTC(void);
uint16_t BSP_ADC_CalibrateZero(uint16_t samples);
void     BSP_ADC_SetCallback(BSP_ADC_Callback_t cb);
uint16_t BSP_ADC_GetVRaw(void);
uint16_t BSP_ADC_GetIRaw(void);
uint16_t BSP_ADC_GetNTCRaw(void);
uint8_t  BSP_ADC_IsNTCValid(void);
uint32_t BSP_ADC_GetNTCTimeoutCount(void);
uint32_t BSP_ADC_GetConvCount(void);
uint8_t  BSP_ADC_IsReady(void);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_ADC_H */

