#ifndef __UART_CMD_H
#define __UART_CMD_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* USART1 调试命令（115200 8N1）：
 *   help | stat | raw | diag | set <mV> | start | stop | reset
 *   stream 0|500|1000 | cap arm <now|start|stop|fault> [20k]
 *   cap status | cap dump | cap abort
 *   cal i <raw> <mA> | cal v <raw> <mV> | cal save | cal reset
 * raw 输出 V/I/NTC 原始码 + NTCTO/VREF/I0/IV，供标定前诊断采样链；
 * diag 输出 TXDROP/RXDROP/CAPDROP/TICKLOSS/TEXTDROP 计数。
 */
void UART_CMD_Init(void);
void UART_CMD_Task(void);

/* 输出一行状态：with_units=1 时 V/I 后带 mV/mA（1 Hz 周期输出），
 * with_units=0 为 stat 命令格式。
 * autostart：上电自启动状态（0=DISABLED 1=WAIT 2=DONE 3=FAILED），
 *            由 Core 传入并在本模块留存，供 stat 复用；Service 不反向依赖 Core。 */
void UART_CMD_PrintStatus(uint8_t with_units, uint8_t autostart);

#ifdef __cplusplus
}
#endif

#endif /* __UART_CMD_H */
