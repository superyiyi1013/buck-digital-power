#ifndef __CALIB_H
#define __CALIB_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 采样标定（SRS SW-14/33/34）：
 * Vout(mV) = 码值 * 2.466 * Vgain；Iout(mA) = (码值-零点) * 1.343 * Igain
 * 默认 Vgain=1.000、Igain=1.039（本板 1.5 A 标定点 4257）；Flash 有效记录覆盖默认；
 * 换板/换 R3/换 INA180 后必须重新标定，不得沿用 4257。
 * 本模块为纯算法，不包含任何 HAL/内核头，便于脱离硬件单测。
 */
#define NTC_TEMP_INVALID  (-32768)   /* 开路/短路/越界 */

/* 单向 INA180A1（无 REF 脚）在零电流时输出应接近 0 V。
 * 零点码值超过该门限，说明电流通道开路/浮空（PA4 未接到 U31 输出），
 * 此时零点与电流读数都不可信；CALIB_IsIValid() 返回 0。 */
#define CALIB_I_ZERO_MAX  200U       /* ≈0.16 V，远大于 INA180A1 的失调(≈4 码) */

void     CALIB_Init(void);
void     CALIB_SetZero(uint16_t raw);
uint8_t  CALIB_IsIValid(void);       /* 1=电流通道零点合理；0=开路/浮空 */
uint16_t CALIB_VoutMv(uint16_t raw);
uint16_t CALIB_IoutMa(uint16_t raw);
uint16_t CALIB_GetIZero(void);
uint16_t CALIB_GetVGainPermille(void);   /* 1000 = 1.00 */
uint16_t CALIB_GetIGainPermille(void);   /* 1000 = 1.00 */
int16_t  CALIB_NtcTempDeciC(uint16_t raw);   /* NTC 码值 -> 0.1 ℃；无效返回 NTC_TEMP_INVALID */
/* 标定写入：1=已写入（增益钳位 0.5~2.0），0=输入无效
 * （raw<=零点 / 基值=0 / 目标值=0） */
uint8_t  CALIB_SetICalPoint(uint16_t raw, uint16_t target_ma);
uint8_t  CALIB_SetVCalPoint(uint16_t raw, uint16_t target_mv);
void     CALIB_SetGains(int32_t v_gain_q12, int32_t i_gain_q12);
void     CALIB_GetGains(int32_t *v_gain_q12, int32_t *i_gain_q12);
void     CALIB_ResetGains(void);

#ifdef __cplusplus
}
#endif

#endif /* __CALIB_H */

