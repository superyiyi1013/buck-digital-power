#include "bsp_uart.h"
#include "usart.h"
#include "stm32f1xx_hal.h"
#include <string.h>

#define BSP_UART_RX_RING_SIZE   128U
#define BSP_UART_TX_FIFO_SIZE   512U   /* 2 的幂：环形索引用掩码回绕 */
#define BSP_UART_TX_TLM_LIMIT   256U   /* 遥测/捕获仅可用其中 256 B */
#define BSP_UART_TX_STAGE_SIZE  128U   /* DMA 线性暂存块 */
#define BSP_UART_TX_MASK        (BSP_UART_TX_FIFO_SIZE - 1U)
#define BSP_UART_TX_BITS        (BSP_UART_TX_FIFO_SIZE / 32U)

static volatile uint8_t  s_rx_ring[BSP_UART_RX_RING_SIZE];
static volatile uint16_t s_rx_head;
static volatile uint16_t s_rx_tail;
static uint8_t           s_rx_byte;
static volatile uint32_t s_last_activity;
static BSP_UART_Stats_t  s_stats;

/* TX DMA 队列：单 FIFO + 每字节类别位图（1=遥测/捕获，0=文本） */
static uint8_t           s_tx_buf[BSP_UART_TX_FIFO_SIZE];
static uint32_t          s_tx_tlm_bits[BSP_UART_TX_BITS];
static uint8_t           s_tx_stage[BSP_UART_TX_STAGE_SIZE];
static volatile uint16_t s_tx_head;
static volatile uint16_t s_tx_tail;
static volatile uint16_t s_tx_used;
static volatile uint16_t s_tx_tlm_used;
/* 0=空闲；1=已认领(暂存拷贝中，尚未启动 DMA)；2=DMA/USART 在发 */
#define TX_STATE_IDLE      0U
#define TX_STATE_STARTING  1U
#define TX_STATE_RUNNING   2U
static volatile uint8_t  s_tx_state;

/* TX 临界区使用 BASEPRI 仅屏蔽抢占优先级 >= 1 的中断（TIM4/USART1/DMA1_Ch4 等），
 * 保留优先级 0 的 ADC DMA 快环（20 kHz）可抢占；恢复为进入前的 BASEPRI 值。
 * 优先级编码为 4 位抢占（preempt << 4），优先级 1 对应 0x10。 */
#define BSP_UART_TX_LOCK_BASEPRI   ((uint32_t)(1UL << (8U - __NVIC_PRIO_BITS)))

static uint32_t tx_lock(void)
{
    uint32_t old = __get_BASEPRI();
    __set_BASEPRI_MAX(BSP_UART_TX_LOCK_BASEPRI);
    return old;
}

static void tx_unlock(uint32_t old)
{
    __set_BASEPRI(old);
}

static void tx_bit_set(uint16_t pos)
{
    s_tx_tlm_bits[pos >> 5] |= ((uint32_t)1U << (pos & 31U));
}

static uint8_t tx_bit_get(uint16_t pos)
{
    return (uint8_t)((s_tx_tlm_bits[pos >> 5] >> (pos & 31U)) & 1U);
}

static void tx_bit_clear(uint16_t pos)
{
    s_tx_tlm_bits[pos >> 5] &= ~((uint32_t)1U << (pos & 31U));
}

static void uart_touch(void)
{
    s_last_activity = HAL_GetTick();
}

static void uart_tx_kick(void)
{
    uint32_t pm;
    uint16_t n = 0U;
    uint16_t head = 0U;
    uint16_t first;
    uint16_t i;
    uint16_t tlm_cnt = 0U;
    uint8_t start = 0U;
    HAL_StatusTypeDef st;

    pm = tx_lock();
    if ((s_tx_state == TX_STATE_IDLE) && (s_tx_used != 0U)) {
        n = (s_tx_used > BSP_UART_TX_STAGE_SIZE) ? BSP_UART_TX_STAGE_SIZE : s_tx_used;
        head = s_tx_head;
        s_tx_state = TX_STATE_STARTING;
        start = 1U;
    }
    tx_unlock(pm);
    if (start == 0U) {
        return;
    }

    /* 暂存区拷贝在锁外完成：STARTING 期间没有第二个消费者，head 处数据不会被覆盖 */
    first = (uint16_t)(BSP_UART_TX_FIFO_SIZE - head);
    if (first > n) {
        first = n;
    }
    memcpy(s_tx_stage, &s_tx_buf[head], first);
    if (n > first) {
        memcpy(&s_tx_stage[first], &s_tx_buf[0], (size_t)(n - first));
    }

    /* 启动 HAL DMA 与 FIFO 消费在 BASEPRI 临界区（屏蔽优先级 >=1，ADC 快环仍可抢占）完成：
     * - 阻止 RX 错误回调在“启动中”窗口重入 kick/抢先启动同一块；
     * - 启动成功后状态直接置 RUNNING，随后才允许中断；失败置回 IDLE 由 10 ms Poll 重试。 */
    pm = tx_lock();
    st = HAL_UART_Transmit_DMA(&huart1, s_tx_stage, n);
    if (st == HAL_OK) {
        for (i = 0U; i < n; i++) {
            uint16_t p = (uint16_t)((head + i) & BSP_UART_TX_MASK);
            if (tx_bit_get(p) != 0U) {
                tx_bit_clear(p);
                tlm_cnt++;
            }
        }
        s_tx_head = (uint16_t)((head + n) & BSP_UART_TX_MASK);
        s_tx_used = (uint16_t)(s_tx_used - n);
        s_tx_tlm_used = (uint16_t)(s_tx_tlm_used - tlm_cnt);
        s_tx_state = TX_STATE_RUNNING;
    } else {
        s_tx_state = TX_STATE_IDLE;
    }
    tx_unlock(pm);
}

void BSP_UART_Poll(void)
{
    uart_tx_kick();
}

static uint8_t tx_push(const uint8_t *data, uint16_t len, uint8_t tlm)
{
    uint32_t pm;
    uint16_t pos;
    uint16_t first;
    uint16_t i;

    if ((data == 0) || (len == 0U)) {
        return 1U;
    }
    if (len > BSP_UART_TX_FIFO_SIZE) {
        pm = tx_lock();
        if (tlm == 0U) {
            s_stats.tx_drop_text++;
        }
        tx_unlock(pm);
        return 0U;
    }

    pm = tx_lock();
    if ((uint32_t)s_tx_used + (uint32_t)len > BSP_UART_TX_FIFO_SIZE) {
        if (tlm == 0U) {
            s_stats.tx_drop_text++;
        }
        tx_unlock(pm);
        return 0U;
    }
    if ((tlm != 0U) && ((uint32_t)s_tx_tlm_used + (uint32_t)len > BSP_UART_TX_TLM_LIMIT)) {
        tx_unlock(pm);
        return 0U;
    }

    pos = s_tx_tail;
    first = (uint16_t)(BSP_UART_TX_FIFO_SIZE - pos);
    if (first > len) {
        first = len;
    }
    memcpy(&s_tx_buf[pos], data, first);
    if (len > first) {
        memcpy(&s_tx_buf[0], data + first, (size_t)(len - first));
    }
    if (tlm != 0U) {
        for (i = 0U; i < len; i++) {
            tx_bit_set((uint16_t)((pos + i) & BSP_UART_TX_MASK));
        }
        s_tx_tlm_used = (uint16_t)(s_tx_tlm_used + len);
    }
    s_tx_tail = (uint16_t)((pos + len) & BSP_UART_TX_MASK);
    s_tx_used = (uint16_t)(s_tx_used + len);
    s_stats.tx_bytes += (uint32_t)len;
    s_last_activity = HAL_GetTick();
    tx_unlock(pm);

    uart_tx_kick();
    return 1U;
}

void BSP_UART_Init(void)
{
    uint32_t pm;

    s_rx_head = 0U;
    s_rx_tail = 0U;
    s_last_activity = HAL_GetTick();
    memset(&s_stats, 0, sizeof(s_stats));

    pm = tx_lock();
    s_tx_head = 0U;
    s_tx_tail = 0U;
    s_tx_used = 0U;
    s_tx_tlm_used = 0U;
    s_tx_state = TX_STATE_IDLE;
    memset(s_tx_tlm_bits, 0, sizeof(s_tx_tlm_bits));
    tx_unlock(pm);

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
    (void)tx_push((const uint8_t *)s, len, 0U);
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

    for (i = 0U; i < (uint8_t)(pos / 2U); i++) {
        char t = buf[i];
        buf[i] = buf[pos - 1U - i];
        buf[pos - 1U - i] = t;
    }
    if (pos > 0U) {
        (void)tx_push((const uint8_t *)buf, (uint16_t)pos, 0U);
    }
}

uint8_t BSP_UART_SendFrame(const uint8_t *data, uint16_t len)
{
    return tx_push(data, len, 1U);
}

uint16_t BSP_UART_TxFree(void)
{
    uint32_t pm;
    uint16_t free_bytes;

    pm = tx_lock();
    free_bytes = (uint16_t)(BSP_UART_TX_FIFO_SIZE - s_tx_used);
    tx_unlock(pm);
    return free_bytes;
}

uint16_t BSP_UART_TxTlmFree(void)
{
    uint32_t pm;
    uint16_t free_bytes;

    pm = tx_lock();
    free_bytes = (uint16_t)(BSP_UART_TX_TLM_LIMIT - s_tx_tlm_used);
    tx_unlock(pm);
    return free_bytes;
}

uint8_t BSP_UART_TxIdle(void)
{
    uint32_t pm;
    uint8_t idle;

    pm = tx_lock();
    idle = ((s_tx_used == 0U) && (s_tx_state == TX_STATE_IDLE)) ? 1U : 0U;
    tx_unlock(pm);
    return idle;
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

uint32_t BSP_GetUID32(void)
{
    return HAL_GetUIDw2();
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

/* DMA 完成且 USART 移位寄存器发完（TC）后由 HAL 调用；推进下一块 */
void HAL_UART_TxCpltCallback(UART_HandleTypeDef *huart)
{
    uint32_t pm;

    if (huart->Instance != USART1) {
        return;
    }
    pm = tx_lock();
    if (s_tx_state == TX_STATE_RUNNING) {
        s_tx_state = TX_STATE_IDLE;
    }
    tx_unlock(pm);
    uart_tx_kick();
}

void HAL_UART_ErrorCallback(UART_HandleTypeDef *huart)
{
    uint32_t err;
    uint32_t pm;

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

    /* 仅处理 TX DMA 错误（DMA 错误位）：RX 溢出/帧/噪声/校验错误不触碰 TX 状态，
     * 避免在 DMA 启动窗口被错误回调重入启动同一块；DMA 错误时 HAL 已把 gState 恢复 READY，
     * 若当前处于 RUNNING 则释放状态并继续发下一块（块数据由主机按 CRC/序号发现丢失）。 */
    if ((err & HAL_UART_ERROR_DMA) != 0U) {
        uint8_t restart = 0U;
        pm = tx_lock();
        if (s_tx_state == TX_STATE_RUNNING) {
            s_tx_state = TX_STATE_IDLE;
            restart = 1U;
        }
        tx_unlock(pm);
        if (restart != 0U) {
            uart_tx_kick();
        }
    }
    (void)HAL_UART_Receive_IT(&huart1, &s_rx_byte, 1U);
}
