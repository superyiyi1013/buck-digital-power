#include "bsp_uart.h"
#include "usart.h"
#include "stm32f1xx_hal.h"
#include <string.h>

#define BSP_UART_TX_TIMEOUT_MS  100U
#define BSP_UART_RX_RING_SIZE   256U

static volatile uint8_t  s_rx_ring[BSP_UART_RX_RING_SIZE];
static volatile uint16_t s_rx_head;
static volatile uint16_t s_rx_tail;
static uint8_t           s_rx_byte;
static volatile uint32_t s_last_activity;
static volatile BSP_UART_Stats_t s_stats;

static void uart_touch(void)
{
    s_last_activity = HAL_GetTick();
}

void BSP_UART_Init(void)
{
    s_rx_head = 0U;
    s_rx_tail = 0U;
    s_stats.rx_bytes = 0U;
    s_stats.tx_bytes = 0U;
    s_stats.err_ore = 0U;
    s_stats.err_fe = 0U;
    s_stats.err_ne = 0U;
    s_stats.err_pe = 0U;
    s_stats.overflow = 0U;
    s_last_activity = HAL_GetTick();
    (void)HAL_UART_Receive_IT(&huart1, &s_rx_byte, 1U);
}

void BSP_UART_SendString(const char *s)
{
    uint16_t len;

    if (s == 0) {
        return;
    }
    len = (uint16_t)strlen(s);
    if (len == 0U) {
        return;
    }
    (void)HAL_UART_Transmit(&huart1, (uint8_t *)s, len, BSP_UART_TX_TIMEOUT_MS);
    s_stats.tx_bytes += (uint32_t)len;
    uart_touch();
}

void BSP_UART_SendByte(uint8_t b)
{
    (void)HAL_UART_Transmit(&huart1, &b, 1U, BSP_UART_TX_TIMEOUT_MS);
    s_stats.tx_bytes++;
    uart_touch();
}

void BSP_UART_SendUInt(uint32_t v)
{
    char buf[11];
    uint8_t pos = 0U;
    uint8_t i;

    if (v == 0U) {
        buf[pos++] = '0';
    } else {
        while ((v > 0U) && (pos < 10U)) {
            buf[pos++] = (char)('0' + (v % 10U));
            v /= 10U;
        }
    }
    for (i = pos; i > 0U; i--) {
        BSP_UART_SendByte((uint8_t)buf[i - 1U]);
    }
}

void BSP_UART_SendInt(int32_t v)
{
    if (v < 0) {
        BSP_UART_SendByte((uint8_t)'-');
        BSP_UART_SendUInt((uint32_t)(-(v + 1)) + 1U);
    } else {
        BSP_UART_SendUInt((uint32_t)v);
    }
}

uint8_t BSP_UART_ReadByte(uint8_t *b)
{
    if (b == 0) {
        return 0U;
    }
    if (s_rx_head == s_rx_tail) {
        return 0U;
    }
    *b = s_rx_ring[s_rx_tail];
    s_rx_tail = (uint16_t)((s_rx_tail + 1U) % BSP_UART_RX_RING_SIZE);
    return 1U;
}

uint8_t BSP_UART_IsActive(void)
{
    return ((HAL_GetTick() - s_last_activity) < 80U) ? 1U : 0U;
}

void BSP_UART_GetStats(BSP_UART_Stats_t *out)
{
    if (out == 0) {
        return;
    }
    *out = s_stats;
}

void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)
{
    uint16_t next;

    if (huart->Instance != USART1) {
        return;
    }
    next = (uint16_t)((s_rx_head + 1U) % BSP_UART_RX_RING_SIZE);
    if (next != s_rx_tail) {
        s_rx_ring[s_rx_head] = s_rx_byte;
        s_rx_head = next;
        s_stats.rx_bytes++;
    } else {
        s_stats.overflow++;
    }
    uart_touch();
    (void)HAL_UART_Receive_IT(&huart1, &s_rx_byte, 1U);
}

void HAL_UART_ErrorCallback(UART_HandleTypeDef *huart)
{
    uint32_t err;

    if (huart->Instance != USART1) {
        return;
    }
    err = huart->ErrorCode;
    if ((err & HAL_UART_ERROR_ORE) != 0U) {
        s_stats.err_ore++;
    }
    if ((err & HAL_UART_ERROR_FE) != 0U) {
        s_stats.err_fe++;
    }
    if ((err & HAL_UART_ERROR_NE) != 0U) {
        s_stats.err_ne++;
    }
    if ((err & HAL_UART_ERROR_PE) != 0U) {
        s_stats.err_pe++;
    }
    huart->ErrorCode = HAL_UART_ERROR_NONE;
    (void)HAL_UART_Receive_IT(&huart1, &s_rx_byte, 1U);
}
