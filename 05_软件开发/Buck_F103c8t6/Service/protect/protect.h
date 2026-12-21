#ifndef __PROTECT_H
#define __PROTECT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 软件保护（SRS SW-20~24）
 * - 3.3 A 软件限流（不关机，用户要求修改，原 3.6 A）
 * - 3.8 A 软件后备关断（连续 2 次 20 kHz 采样确认，约 100 us，用户要求修改，原 4.5 A）
 * - 过温报警 82 ℃±1 ℃（2423 置 / 2484 清，带 1 ℃ 回差，仅提示不关断）
 * - 过温关断：显示 >83 ℃（raw<=2348）持续 1 分钟（100 Hz×6000 次）关断；
 *   冷却到显示 <=80 ℃（raw>=2551）自动清故障，由状态机自动重启
 * - NTC 开路 >=4000 / 短路 <=41 码
 * - PB12 BKIN 硬件关断记录（故障码 1）
 * - ADC 采样链故障（状态机经 PROTECT_ReportFault 上报，故障码 5，不自动重试）
 *
 * v4.4 阈值码按 v4.3 显示校准后温度反推（显示温度=CALIB_NtcTempDeciC(raw)）：
 *   显示>=82.0 ⇔ raw<=2423；显示<=81.0 ⇔ raw>=2484；
 *   显示>83.0（>=83.1）⇔ raw<=2348；显示<=80.0 ⇔ raw>=2551。
 */
#define PROTECT_FAULT_NONE      0U
#define PROTECT_FAULT_OC_HW     1U
#define PROTECT_FAULT_OC_SW     2U
#define PROTECT_FAULT_OT        3U
#define PROTECT_FAULT_NTC       4U
#define PROTECT_FAULT_ADC       5U

/* 用户要求修改：3.6 A / 4.5 A -> 3.3 A / 3.8 A（2026-12-16） */
#define PROTECT_OC_LIMIT_MA     3300U
#define PROTECT_OC_BACKUP_MA    3800U
#define PROTECT_OT_TRIP_CODE    2348U   /* 显示 >83.0 ℃（>=83.1）持续触发 */
#define PROTECT_OT_RECOVER_CODE 2551U   /* 显示 <=80.0 ℃ 自动清故障重启 */
#define PROTECT_TEMP_ALARM_CODE 2423U   /* 显示 >=82.0 ℃ 置报警 */
#define PROTECT_TEMP_ALARM_CLR_CODE 2484U /* 显示 <=81.0 ℃ 清报警（回差） */
#define PROTECT_OT_HOLD_TICKS   6000U   /* 100 Hz 判决 6000 次 = 60.0 s */
#define PROTECT_NTC_OPEN_CODE   4000U
#define PROTECT_NTC_SHORT_CODE  41U

void     PROTECT_Init(void);
/* 20 kHz 回调：iout_ma 由 ctrl_pi 换算一次后传入，ntc_raw 为 ADC 码 */
void     PROTECT_OnAdc(uint16_t iout_ma, uint16_t ntc_raw);
/* 状态机上报 BSP 层错误（ADC 采样链故障等）；code!=0 时置故障并安全关断 */
void     PROTECT_ReportFault(uint8_t code);
uint8_t  PROTECT_IsCurrentLimit(void);
uint8_t  PROTECT_GetFaultCode(void);
uint8_t  PROTECT_HasFault(void);
void     PROTECT_ClearFault(void);
uint16_t PROTECT_GetFaultCount(void);
/* v4.4：每 10 ms 由状态机同步；active=1 仅表示 SOFT_START/RUN 带载运行 */
void     PROTECT_SetOutputActive(uint8_t active);
uint8_t  PROTECT_IsTempAlarm(void);   /* 过温报警标志（仅提示，不关断） */

#ifdef __cplusplus
}
#endif

#endif /* __PROTECT_H */
