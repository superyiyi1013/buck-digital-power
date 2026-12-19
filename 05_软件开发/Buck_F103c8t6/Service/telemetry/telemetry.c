#include "telemetry.h"
#include "bsp_uart.h"
#include "bsp_adc.h"
#include "ctrl_pi.h"
#include "capture.h"

static volatile uint16_t s_mode;
static volatile uint8_t  s_div;
static uint8_t           s_seq;
static uint32_t          s_txdrop;

static uint8_t telemetry_crc8(const uint8_t *data, uint16_t len)
{
    uint8_t crc = 0x00U;
    uint16_t i;
    uint8_t b;

    for (i = 0U; i < len; i++) {
        crc ^= data[i];
        for (b = 0U; b < 8U; b++) {
            if ((crc & 0x80U) != 0U) {
                crc = (uint8_t)((crc << 1) ^ 0x07U);
            } else {
                crc = (uint8_t)(crc << 1);
            }
        }
    }
    return crc;
}

uint16_t TELEMETRY_Crc16(const uint8_t *data, uint16_t len)
{
    uint16_t crc = 0xFFFFU;
    uint16_t i;
    uint8_t b;

    for (i = 0U; i < len; i++) {
        crc ^= (uint16_t)((uint16_t)data[i] << 8);
        for (b = 0U; b < 8U; b++) {
            if ((crc & 0x8000U) != 0U) {
                crc = (uint16_t)((crc << 1) ^ 0x1021U);
            } else {
                crc = (uint16_t)(crc << 1);
            }
        }
    }
    return crc;
}

static void put_u16_le(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFU);
    p[1] = (uint8_t)((v >> 8) & 0xFFU);
}

void TELEMETRY_Init(void)
{
    s_mode = TELEMETRY_HZ_OFF;
    s_div = 0U;
    s_seq = 0U;
    s_txdrop = 0U;
}

uint8_t TELEMETRY_SetMode(uint16_t hz)
{
    if ((hz != TELEMETRY_HZ_OFF) && (hz != TELEMETRY_HZ_500) && (hz != TELEMETRY_HZ_1000)) {
        return 0U;
    }
    /* 先清分频再切换模式，且 s_mode 为对齐 16 位单次写入；
     * ISR 在入口对 s_mode 做一次性快照，任一帧的格式/分频不会在同一帧内混用。 */
    s_div = 0U;
    s_mode = hz;
    return 1U;
}

uint16_t TELEMETRY_GetMode(void)
{
    return s_mode;
}

uint32_t TELEMETRY_GetTxDrop(void)
{
    return s_txdrop;
}

void TELEMETRY_OnTickISR(void)
{
    uint8_t frame[16];
    uint16_t v_mv;
    uint16_t i_ma;
    uint16_t duty;
    uint16_t crc;
    uint16_t mode = s_mode;   /* 本拍一次性快照，避免主循环切换模式导致半帧错配 */

    if (mode == TELEMETRY_HZ_OFF) {
        return;
    }
    /* 捕获上传优先：CAP BEGIN~CAP END 期间流帧暂停 */
    if (CAPTURE_IsUploading() != 0U) {
        return;
    }
    if (mode == TELEMETRY_HZ_500) {
        s_div++;
        if (s_div < 2U) {
            return;
        }
        s_div = 0U;
    } else {
        s_div = 0U;
    }

    v_mv = CTRL_PI_GetVoutMv();
    i_ma = CTRL_PI_GetIoutMa();
    duty = CTRL_PI_GetDuty();

    if (mode == TELEMETRY_HZ_500) {
        frame[0] = 0xA5U;
        frame[1] = 0x5AU;
        frame[2] = 0x10U;
        frame[3] = s_seq;
        put_u16_le(&frame[4], v_mv);
        put_u16_le(&frame[6], i_ma);
        put_u16_le(&frame[8], duty);
        put_u16_le(&frame[10], BSP_ADC_GetVRaw());
        put_u16_le(&frame[12], BSP_ADC_GetIRaw());
        crc = TELEMETRY_Crc16(&frame[2], 12U);
        put_u16_le(&frame[14], crc);
        if (BSP_UART_SendFrame(frame, 16U) == 0U) {
            s_txdrop++;
        }
    } else {
        frame[0] = 0xA5U;
        frame[1] = 0x5CU;
        frame[2] = s_seq;
        put_u16_le(&frame[3], v_mv);
        put_u16_le(&frame[5], i_ma);
        put_u16_le(&frame[7], duty);
        frame[9] = telemetry_crc8(&frame[2], 7U);
        if (BSP_UART_SendFrame(frame, 10U) == 0U) {
            s_txdrop++;
        }
    }
    s_seq++;
}
