#ifndef __DEBUG_UART_H__
#define __DEBUG_UART_H__

/****************************************************************************************
  * @file    DEBUG_UART.h
  * @brief   USART1调试串口封装（F103版） —— printf重定向 + 行接收 + DMA发送
  * @硬件：PA9=USART1_TX  PA10=USART1_RX  115200 8N1（CubeMX已配置）
  * @说明：1) printf 勾不勾选 MicroLIB 都能用（驱动内已做半主机规避）
  *        2) 排障时先用 DEBUG_UART_SendString() 测试，它不经过printf
  *        3) 接收按行缓冲，收到回车换行置位 g_uart_rx_done
*****************************************************************************************/

#include "stm32f1xx_hal.h"

#define UART_RX_BUF_SIZE   64

extern char             g_uart_rx_buf[UART_RX_BUF_SIZE];   //接收到的整行字符串
extern volatile uint8_t g_uart_rx_done;                    //1=收到一行，处理完请清零

void DEBUG_UART_Init(void);                          //上电调用一次
void DEBUG_UART_SendString(const char *str);         //直接发送字符串（排障用）
uint8_t DEBUG_UART_SendDMA(const uint8_t *buf, uint16_t len);   //DMA发送；上一包未发完则丢弃返回0
void    DEBUG_UART_WaitTxIdle(void);                            //等待DMA发送完成（有界50ms）

#endif
