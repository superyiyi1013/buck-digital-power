#ifndef __TEST_SHELL_H
#define __TEST_SHELL_H

#include <stdint.h>

/* 串口命令行（USART1 115200-8-N-1）：
 * 主循环每圈调用 SHELL_Task()，负责本机回显、行缓冲与命令分发。
 */
void SHELL_Init(void);
void SHELL_Task(void);
void SHELL_PrintBanner(void);
void SHELL_PrintScanSummary(void);
void SHELL_OnKeyEvent(uint8_t id, uint8_t evt);

#endif /* __TEST_SHELL_H */
