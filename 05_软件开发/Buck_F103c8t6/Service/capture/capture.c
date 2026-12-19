#include "capture.h"
#include "bsp_uart.h"
#include "telemetry.h"

typedef struct {
    uint16_t v_mv;
    uint16_t i_ma;
} CaptureSample_t;

typedef char capture_points_check[((CAPTURE_MAX_POINTS == 2048U) ||
                                     (CAPTURE_MAX_POINTS == 3072U)) ? 1 : -1];

#define CAPTURE_BLOCK_SAMPLES  32U
#define CAPTURE_BLOCK_OVERHEAD 7U    /* 2 SYNC + 2 OFFSET + 1 LEN + 2 CRC16 */
#define CAPTURE_BLOCK_MAX_LEN  (CAPTURE_BLOCK_OVERHEAD + (CAPTURE_BLOCK_SAMPLES * 4U))

static volatile CaptureSample_t s_buf[CAPTURE_MAX_POINTS];
static volatile CaptureState_e s_state;
static volatile uint8_t  s_triggered;
static volatile uint8_t  s_trig_pending;
static volatile uint16_t s_write;
static volatile uint16_t s_trig_pos;
static volatile uint16_t s_post_left;
static volatile uint8_t  s_done_event;
static volatile uint8_t  s_uploading;
static volatile uint8_t  s_upload_abort;
static uint16_t s_up_offset;
static CaptureTrig_e s_trig_src;
static uint32_t s_capdrop;
static CaptureUploadDoneCb_t s_upload_done_cb;

static const char *const s_trig_names[4] = { "now", "start", "stop", "fault" };

static void put_u16_le(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFU);
    p[1] = (uint8_t)((v >> 8) & 0xFFU);
}

static void cap_put_str(char *buf, uint16_t *len, const char *s)
{
    while (*s != '\0') {
        buf[(*len)++] = *s++;
    }
}

static void cap_put_u16(char *buf, uint16_t *len, uint16_t v)
{
    char tmp[5];
    uint8_t n = 0U;

    do {
        tmp[n++] = (char)('0' + (v % 10U));
        v /= 10U;
    } while (v != 0U);
    while (n > 0U) {
        buf[(*len)++] = tmp[--n];
    }
}

static void capture_build_line(char *buf, uint16_t *len, const char *prefix)
{
    *len = 0U;
    cap_put_str(buf, len, prefix);
    cap_put_str(buf, len, " ");
    cap_put_u16(buf, len, (uint16_t)CAPTURE_MAX_POINTS);
    cap_put_str(buf, len, " ");
    cap_put_str(buf, len, CAPTURE_GetRateName());
    cap_put_str(buf, len, " ");
    cap_put_str(buf, len, CAPTURE_GetTrigName());
    cap_put_str(buf, len, "\r\n");
    buf[*len] = '\0';
}

static void capture_clear_buf(void)
{
    uint16_t i;

    for (i = 0U; i < CAPTURE_MAX_POINTS; i++) {
        s_buf[i].v_mv = 0U;
        s_buf[i].i_ma = 0U;
    }
}

/* 线性上传索引 -> 环形缓冲索引：触发点固定落在线性索引 25% 处 */
static uint16_t capture_src_index(uint16_t linear)
{
    int32_t idx = (int32_t)s_trig_pos + (int32_t)linear - (int32_t)CAPTURE_PRETRIG_POINTS;

    while (idx < 0) {
        idx += (int32_t)CAPTURE_MAX_POINTS;
    }
    while (idx >= (int32_t)CAPTURE_MAX_POINTS) {
        idx -= (int32_t)CAPTURE_MAX_POINTS;
    }
    return (uint16_t)idx;
}

void CAPTURE_Init(void)
{
    s_state = CAPTURE_STATE_IDLE;
    s_triggered = 0U;
    s_trig_pending = 0U;
    s_write = 0U;
    s_trig_pos = 0U;
    s_post_left = 0U;
    s_done_event = 0U;
    s_uploading = 0U;
    s_upload_abort = 0U;
    s_up_offset = 0U;
    s_trig_src = CAPTURE_TRIG_NOW;
    s_capdrop = 0U;
}

void CAPTURE_SetUploadDoneCallback(CaptureUploadDoneCb_t cb)
{
    s_upload_done_cb = cb;
}

void CAPTURE_OnSample(uint16_t v_mv, uint16_t i_ma)
{
    uint16_t pos;

    if (s_state != CAPTURE_STATE_ARMED) {
        return;
    }
    pos = s_write;
    s_buf[pos].v_mv = v_mv;
    s_buf[pos].i_ma = i_ma;
    pos++;
    if (pos >= CAPTURE_MAX_POINTS) {
        pos = 0U;
    }
    s_write = pos;

    if (s_triggered == 0U) {
        if (s_trig_pending != 0U) {
            s_trig_pending = 0U;
            s_trig_pos = (pos == 0U) ? (uint16_t)(CAPTURE_MAX_POINTS - 1U)
                                     : (uint16_t)(pos - 1U);
            s_triggered = 1U;
            s_post_left = (uint16_t)(CAPTURE_POST_POINTS - 1U);
            if (s_post_left == 0U) {
                s_state = CAPTURE_STATE_DONE;
                s_done_event = 1U;
            }
        }
        return;
    }

    if (s_post_left > 0U) {
        s_post_left--;
        if (s_post_left == 0U) {
            s_state = CAPTURE_STATE_DONE;
            s_done_event = 1U;
        }
    }
}

static void capture_notify(CaptureTrig_e trig)
{
    if ((s_state == CAPTURE_STATE_ARMED) &&
        (s_triggered == 0U) && (s_trig_src == trig)) {
        s_trig_pending = 1U;
    }
}

void CAPTURE_NotifyStart(void)
{
    capture_notify(CAPTURE_TRIG_START);
}

void CAPTURE_NotifyStop(void)
{
    capture_notify(CAPTURE_TRIG_STOP);
}

void CAPTURE_NotifyFault(void)
{
    capture_notify(CAPTURE_TRIG_FAULT);
}

uint8_t CAPTURE_Arm(CaptureTrig_e trig)
{
    if ((s_state != CAPTURE_STATE_IDLE) || (s_uploading != 0U)) {
        return 0U;
    }
    if ((uint8_t)trig > (uint8_t)CAPTURE_TRIG_FAULT) {
        return 0U;
    }
    capture_clear_buf();
    s_trig_src = trig;
    s_trig_pos = 0U;
    s_write = 0U;
    s_triggered = 0U;
    s_post_left = 0U;
    s_done_event = 0U;
    s_trig_pending = (trig == CAPTURE_TRIG_NOW) ? 1U : 0U;
    s_state = CAPTURE_STATE_ARMED;
    return 1U;
}

uint8_t CAPTURE_Abort(void)
{
    if (s_uploading != 0U) {
        return 0U;
    }
    s_state = CAPTURE_STATE_IDLE;
    s_triggered = 0U;
    s_trig_pending = 0U;
    s_post_left = 0U;
    s_done_event = 0U;
    return 1U;
}

uint8_t CAPTURE_StartDump(void)
{
    if ((s_state != CAPTURE_STATE_DONE) || (s_uploading != 0U)) {
        return 0U;
    }
    s_uploading = 1U;
    s_upload_abort = 0U;
    s_up_offset = 0U;
    return 1U;
}

void CAPTURE_RequestAbort(void)
{
    if (s_uploading != 0U) {
        s_upload_abort = 1U;
    }
}

void CAPTURE_Task(void)
{
    static char s_line_buf[48];
    static uint8_t s_tx_block[CAPTURE_BLOCK_MAX_LEN];
    char *line = s_line_buf;
    uint16_t llen;

    if (s_done_event != 0U) {
        s_done_event = 0U;
        capture_build_line(line, &llen, "CAP DONE");
        BSP_UART_SendString(line);
    }

    if (s_uploading == 0U) {
        return;
    }

    if (s_upload_abort != 0U) {
        s_up_offset = (uint16_t)CAPTURE_MAX_POINTS;   /* 不再入队新块，等待已入队块排空 */
    }

    if (s_up_offset < CAPTURE_MAX_POINTS) {
        uint16_t remain = (uint16_t)(CAPTURE_MAX_POINTS - s_up_offset);
        uint8_t count = (remain > CAPTURE_BLOCK_SAMPLES) ? (uint8_t)CAPTURE_BLOCK_SAMPLES
                                                         : (uint8_t)remain;
        uint16_t flen = (uint16_t)(CAPTURE_BLOCK_OVERHEAD + (4U * (uint16_t)count));
        uint8_t *frame = s_tx_block;
        uint16_t k;
        uint16_t crc;

        /* 流控：TX FIFO 与遥测/捕获区都容纳整块时才入队下一块 */
        if ((BSP_UART_TxFree() < flen) || (BSP_UART_TxTlmFree() < flen)) {
            return;
        }

        frame[0] = 0xA5U;
        frame[1] = 0x5BU;
        put_u16_le(&frame[2], s_up_offset);
        frame[4] = count;
        for (k = 0U; k < (uint16_t)count; k++) {
            uint16_t src = capture_src_index((uint16_t)(s_up_offset + k));
            uint16_t v = s_buf[src].v_mv;
            uint16_t i = s_buf[src].i_ma;
            put_u16_le(&frame[5U + (4U * k)], v);
            put_u16_le(&frame[7U + (4U * k)], i);
        }
        crc = TELEMETRY_Crc16(&frame[2], (uint16_t)(3U + (4U * (uint16_t)count)));
        put_u16_le(&frame[5U + (4U * (uint16_t)count)], crc);

        if (BSP_UART_SendFrame(frame, flen) != 0U) {
            s_up_offset = (uint16_t)(s_up_offset + (uint16_t)count);
        } else {
            s_capdrop++;
        }
        return;
    }

    /* 全部块已发送并排空后发 CAP END；回调刷新上传期间延后的命令回复，
     * 然后才清 uploading（流帧与 1 Hz 状态行随后恢复） */
    if (BSP_UART_TxIdle() != 0U) {
        BSP_UART_SendString("CAP END\r\n");
        if (s_upload_done_cb != 0) {
            s_upload_done_cb();
        }
        s_upload_abort = 0U;
        s_uploading = 0U;
        s_state = CAPTURE_STATE_IDLE;
        s_triggered = 0U;
        s_trig_pending = 0U;
    }
}

CaptureState_e CAPTURE_GetState(void)
{
    return s_state;
}

uint8_t CAPTURE_IsUploading(void)
{
    return s_uploading;
}

uint8_t CAPTURE_IsBusy(void)
{
    return ((s_state != CAPTURE_STATE_IDLE) || (s_uploading != 0U)) ? 1U : 0U;
}

uint32_t CAPTURE_GetDropCount(void)
{
    return s_capdrop;
}

const char *CAPTURE_GetTrigName(void)
{
    return s_trig_names[(uint8_t)s_trig_src & 0x3U];
}

const char *CAPTURE_GetRateName(void)
{
    return "20k";
}

uint16_t CAPTURE_GetLength(void)
{
    return (uint16_t)CAPTURE_MAX_POINTS;
}
