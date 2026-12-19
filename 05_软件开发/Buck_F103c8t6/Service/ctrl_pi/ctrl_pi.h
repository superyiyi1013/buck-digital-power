#ifndef __CTRL_PI_H
#define __CTRL_PI_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 20 kHz 数字电压 PI + 10 ms 软启动 + 4 周期 Σ-Δ 占空比抖动 + 占空比变化率限制。
 *
 * 当前台架整定值（阶梯 71/7 -> 106/10 -> 133/13 -> 147/14）：
 *   Kp = 147/4096 counts/mV, Ki = 14/4096 counts/(mV*20kHz sample)
 * 4 周期抖动把 1/360 的 DPWM 台阶（12 V 输入约 33.3 mV）
 * 降到约 8.3 mV 有效台阶，改善 30 mVpp 纹波下的极限环风险。
 * v_fast/i_fast（10 组均值，未经 IIR）供保护与捕获；v_filt/i_filt（一阶低通）
 * 供 PI、显示与遥测，保持既有 PI 整定对应的环路特性。
 */
#define CTRL_PI_ARR          359U
#define CTRL_PI_SOFT_START_STEPS 200U   /* 20 kHz * 10 ms */
/* 占空比变化率限制：每个 20 kHz 拍 CCR 最多变化该码数。
 * 1 码 = 1/360 占空比（12 V 输入约 33.3 mV），约 5.6 %/ms（约 0.67 V/ms@12 V），
 * 与参考 08_PID 的 2 码/720@25 kHz 同量级；待台架确认阶跃超调与启动时间。 */
#define CTRL_PI_DUTY_SLEW    1U

void     CTRL_PI_Init(void);
void     CTRL_PI_Start(void);
void     CTRL_PI_Stop(void);
void     CTRL_PI_OnAdc(uint16_t v_fast_raw, uint16_t i_fast_raw,
                       uint16_t v_filt_raw, uint16_t i_filt_raw, uint16_t ntc_raw);
void     CTRL_PI_SetVrefMv(uint16_t mv);
uint16_t CTRL_PI_GetVrefMv(void);
uint16_t CTRL_PI_GetVoutMv(void);
uint16_t CTRL_PI_GetIoutMa(void);
uint16_t CTRL_PI_GetDuty(void);
uint8_t  CTRL_PI_IsRunning(void);

#ifdef __cplusplus
}
#endif

#endif /* __CTRL_PI_H */
