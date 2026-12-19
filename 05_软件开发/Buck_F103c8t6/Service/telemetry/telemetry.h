#ifndef __TELEMETRY_H
#define __TELEMETRY_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 实时遥测（TIM4 1 ms 中断上下文组帧）：
 *   500 Hz 全量帧 16 B：A5 5A 10 SEQ V_mV I_mA D V_raw I_raw CRC16
 *   1000 Hz 紧凑帧 10 B：A5 5C SEQ V_mV I_mA D CRC8（P4 可选档）
 * 帧在 1 ms 回调内读最新快照并整帧入队 BSP UART 遥测区，不含 HAL。
 * 序号在所有模式切换/关闭再开启间保持连续递增，不因排空而清零。 */
#define TELEMETRY_HZ_OFF   0U
#define TELEMETRY_HZ_500   500U
#define TELEMETRY_HZ_1000  1000U

void     TELEMETRY_Init(void);
uint8_t  TELEMETRY_SetMode(uint16_t hz);   /* 1=接受（0/500/1000），0=非法 */
uint16_t TELEMETRY_GetMode(void);
void     TELEMETRY_OnTickISR(void);        /* TIM4 1 ms 回调 */
uint32_t TELEMETRY_GetTxDrop(void);        /* 发送队列不足导致的遥测丢帧数 */

/* CRC-16/CCITT-FALSE：poly 0x1021、init 0xFFFF、无反射、xorout 0；
 * 校验向量 "123456789" = 0x29B1（捕获块 CRC 复用）。 */
uint16_t TELEMETRY_Crc16(const uint8_t *data, uint16_t len);

#ifdef __cplusplus
}
#endif

#endif /* __TELEMETRY_H */
