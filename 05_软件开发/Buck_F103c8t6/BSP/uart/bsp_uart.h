#ifndef __BSP_UART_H
#define __BSP_UART_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* USART1 PA9=TX / PA10=RX，115200-8-N-1，H7 调试口。
 * 发送：DMA1_Ch4 + 512 B FIFO（文本与遥测/捕获共用；遥测/捕获限 256 B 区）
 *       + 128 B 线性暂存块；文本整条原子入队，遥测/捕获帧整帧入队。
 * 接收：1 字节中断 + 128 字节环形缓冲，供 uart_cmd 解析。
 * 统计收发字节数、错误计数与文本丢弃计数，供 UI SYSTEM 页与 diag 使用。 */
typedef struct {
    uint32_t rx_bytes;        /* 成功入环的接收字节数 */
    uint32_t tx_bytes;        /* 已入队发送字节数 */
    uint32_t err_ore;         /* 溢出错误次数 */
    uint32_t err_fe;          /* 帧错误次数 */
    uint32_t err_ne;          /* 噪声错误次数 */
    uint32_t err_pe;          /* 校验错误次数 */
    uint32_t overflow;        /* 接收环形缓冲满导致的丢字节次数 */
    uint32_t tx_drop_text;    /* FIFO 空间不足导致整条丢弃的文本回复次数 */
} BSP_UART_Stats_t;

void     BSP_UART_Init(void);
void     BSP_UART_SendString(const char *s);   /* 主循环：整行原子入队，不阻塞 */
void     BSP_UART_SendUInt(uint32_t v);        /* 主循环：十进制整数原子入队 */
uint8_t  BSP_UART_SendFrame(const uint8_t *data, uint16_t len); /* 遥测/捕获：整帧入队，ISR 安全；1=成功 */
void     BSP_UART_Poll(void);                  /* 主循环 10 ms 调用：启动失败后的有界重试 */
uint16_t BSP_UART_TxFree(void);                /* FIFO 剩余空闲字节 */
uint16_t BSP_UART_TxTlmFree(void);             /* 遥测/捕获预留区剩余字节 */
uint8_t  BSP_UART_TxIdle(void);                /* FIFO 空且 DMA 空闲 */
uint8_t  BSP_UART_ReadByte(uint8_t *b);
uint8_t  BSP_UART_IsActive(void);
void     BSP_UART_GetStats(BSP_UART_Stats_t *out);

/* MCU 96 位唯一 ID 的后 32 位（供 UI SYSTEM 页显示；本模块作为调试/系统信息 BSP 归属） */
uint32_t BSP_GetUID32(void);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_UART_H */
