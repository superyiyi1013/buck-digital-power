#ifndef __BSP_UART_H
#define __BSP_UART_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* USART1 PA9=TX / PA10=RX，115200-8-N-1，H7 调试口
 * 阻塞发送只用于主循环低频状态输出；接收为 1 字节中断 + 256 字节环形缓冲。
 * 统计收发字节数与 ORE/FE/NE/PE 错误计数，供测试工程判定串口链路质量。
 */
typedef struct {
    uint32_t rx_bytes;   /* 成功入环的接收字节数 */
    uint32_t tx_bytes;   /* 发送字节数 */
    uint32_t err_ore;    /* 溢出错误次数 */
    uint32_t err_fe;     /* 帧错误次数 */
    uint32_t err_ne;     /* 噪声错误次数 */
    uint32_t err_pe;     /* 校验错误次数 */
    uint32_t overflow;   /* 环形缓冲满导致的丢字节次数 */
} BSP_UART_Stats_t;

void    BSP_UART_Init(void);
void    BSP_UART_SendString(const char *s);
void    BSP_UART_SendUInt(uint32_t v);
void    BSP_UART_SendInt(int32_t v);
void    BSP_UART_SendByte(uint8_t b);
uint8_t BSP_UART_ReadByte(uint8_t *b);
uint8_t BSP_UART_IsActive(void);
void    BSP_UART_GetStats(BSP_UART_Stats_t *out);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_UART_H */
