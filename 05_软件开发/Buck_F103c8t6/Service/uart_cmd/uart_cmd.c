#include "uart_cmd.h"
#include "bsp_uart.h"
#include "bsp_adc.h"
#include "bsp_flash.h"
#include "bsp_tick.h"
#include "ctrl_pi.h"
#include "app_state.h"
#include "calib.h"
#include "protect.h"
#include "telemetry.h"
#include "capture.h"

static char    s_line[48];
static uint8_t s_len;
static uint8_t s_autostart_last;   /* Core 通过 UART_CMD_PrintStatus 推入的自启动状态 */
/* 主循环专用静态缓冲：单线程串行调用，避免在 1 KB 栈上叠加多层大缓冲 */
static char    s_status_buf[192];
static char    s_reply_buf[128];

/* 捕获上传期间延后的命令回复队列：CAP END 入队后由回调统一刷出，
 * 保证块间无文本/流帧插入，同时每条命令都有明确回复。 */
#define CMD_DEFER_MAX   16U
enum {
    CMD_DEFER_BUSY = 0,
    CMD_DEFER_OK = 1
};
static uint8_t s_defer_q[CMD_DEFER_MAX];
static uint8_t s_defer_head;
static uint8_t s_defer_count;

static void cmd_defer_push(uint8_t kind)
{
    if (s_defer_count < CMD_DEFER_MAX) {
        s_defer_q[(uint8_t)((s_defer_head + s_defer_count) % CMD_DEFER_MAX)] = kind;
        s_defer_count++;
    }
}

static void cmd_upload_done_cb(void)
{
    while (s_defer_count > 0U) {
        uint8_t kind = s_defer_q[s_defer_head];
        s_defer_head = (uint8_t)((s_defer_head + 1U) % CMD_DEFER_MAX);
        s_defer_count--;
        if (kind == CMD_DEFER_OK) {
            BSP_UART_SendString("OK\r\n");
        } else {
            BSP_UART_SendString("ERR: CAP BUSY\r\n");
        }
    }
}

static uint8_t cmd_is_space(char c)
{
    return ((c == ' ') || (c == '\t')) ? 1U : 0U;
}

static uint8_t cmd_starts_with(const char *s, const char *prefix)
{
    while (*prefix != '\0') {
        if (*s++ != *prefix++) {
            return 0U;
        }
    }
    return 1U;
}

static uint8_t cmd_equals(const char *a, const char *b)
{
    while ((*a != '\0') && (*b != '\0')) {
        if (*a++ != *b++) {
            return 0U;
        }
    }
    return ((*a == '\0') && (*b == '\0')) ? 1U : 0U;
}

/* 解析无符号十进制：至少 1 位数字，溢出 uint32_t 视为失败；
 * 跳过前导空格，停在首个非数字字符（不要求行尾，供多参数命令复用）。
 * 成功写 *out 并返回 1，失败返回 0。 */
static uint8_t cmd_parse_u32(const char **p, uint32_t *out)
{
    uint32_t v = 0U;

    while (cmd_is_space(**p) != 0U) {
        (*p)++;
    }
    if ((**p < '0') || (**p > '9')) {
        return 0U;                 /* 至少 1 位数字 */
    }
    while ((**p >= '0') && (**p <= '9')) {
        if (v > 429496728UL) {     /* v*10+d 会溢出 uint32_t */
            return 0U;
        }
        v = (v * 10U) + (uint32_t)(**p - '0');
        (*p)++;
    }
    *out = v;
    return 1U;
}

/* 解析一个非空白 token（触发源/档位名）；成功返回 1 并写入 NUL 结尾 */
static uint8_t cmd_parse_token(const char **p, char *tok, uint8_t cap)
{
    uint8_t n = 0U;

    while (cmd_is_space(**p) != 0U) {
        (*p)++;
    }
    if (**p == '\0') {
        return 0U;
    }
    while ((**p != '\0') && (cmd_is_space(**p) == 0U)) {
        if (n < (uint8_t)(cap - 1U)) {
            tok[n++] = **p;
        }
        (*p)++;
    }
    tok[n] = '\0';
    return 1U;
}

/* 从 *p 到行尾是否只剩空白（命令参数完整性检查） */
static uint8_t cmd_tail_blank(const char *p)
{
    while (*p != '\0') {
        if (cmd_is_space(*p) == 0U) {
            return 0U;
        }
        p++;
    }
    return 1U;
}

/* 整行回复构造：每个文本回复只调用一次 BSP_UART_SendString 原子入队 */
static void buf_put_str(char *buf, uint16_t *len, uint16_t cap, const char *s)
{
    while ((*s != '\0') && (*len < cap)) {
        buf[(*len)++] = *s++;
    }
}

static void buf_put_u32(char *buf, uint16_t *len, uint16_t cap, uint32_t v)
{
    char tmp[10];
    uint8_t n = 0U;

    do {
        tmp[n++] = (char)('0' + (v % 10U));
        v /= 10U;
    } while (v != 0U);
    while ((n > 0U) && (*len < cap)) {
        buf[(*len)++] = tmp[--n];
    }
}

static void send_buf(char *buf, uint16_t len)
{
    buf[len] = '\0';
    BSP_UART_SendString(buf);
}

static void send_cap_line(const char *prefix)
{
    char buf[64];
    uint16_t len = 0U;

    buf_put_str(buf, &len, 63U, prefix);
    buf_put_str(buf, &len, 63U, " ");
    buf_put_u32(buf, &len, 63U, (uint32_t)CAPTURE_GetLength());
    buf_put_str(buf, &len, 63U, " ");
    buf_put_str(buf, &len, 63U, CAPTURE_GetRateName());
    buf_put_str(buf, &len, 63U, " ");
    buf_put_str(buf, &len, 63U, CAPTURE_GetTrigName());
    buf_put_str(buf, &len, 63U, "\r\n");
    send_buf(buf, len);
}

/* 状态行整行缓冲发送：整行一次入队；输出字节序列与 v3.8 完全一致。 */
#define UART_ST_MAX  191U   /* 192 字节缓冲留 1 字节 NUL，正常长度远小于上限 */

void UART_CMD_PrintStatus(uint8_t with_units, uint8_t autostart)
{
    char *buf = s_status_buf;
    uint16_t len = 0U;

    s_autostart_last = autostart;

    buf_put_str(buf, &len, UART_ST_MAX, "STATE=");
    buf_put_str(buf, &len, UART_ST_MAX, APP_STATE_Name());
    buf_put_str(buf, &len, UART_ST_MAX, " F=");
    buf_put_u32(buf, &len, UART_ST_MAX, (uint32_t)APP_STATE_GetFaultCode());
    buf_put_str(buf, &len, UART_ST_MAX, " R=");
    buf_put_u32(buf, &len, UART_ST_MAX, (uint32_t)APP_STATE_GetRetryCount());
    buf_put_str(buf, &len, UART_ST_MAX, " FC=");
    buf_put_u32(buf, &len, UART_ST_MAX, (uint32_t)PROTECT_GetFaultCount());
    buf_put_str(buf, &len, UART_ST_MAX, " V=");
    buf_put_u32(buf, &len, UART_ST_MAX, (uint32_t)CTRL_PI_GetVoutMv());
    if (with_units != 0U) {
        buf_put_str(buf, &len, UART_ST_MAX, "mV");
    }
    buf_put_str(buf, &len, UART_ST_MAX, " I=");
    buf_put_u32(buf, &len, UART_ST_MAX, (uint32_t)CTRL_PI_GetIoutMa());
    if (with_units != 0U) {
        buf_put_str(buf, &len, UART_ST_MAX, "mA");
    }
    buf_put_str(buf, &len, UART_ST_MAX, " D=");
    buf_put_u32(buf, &len, UART_ST_MAX, (uint32_t)CTRL_PI_GetDuty());
    buf_put_str(buf, &len, UART_ST_MAX, " NTC=");
    buf_put_u32(buf, &len, UART_ST_MAX, (uint32_t)BSP_ADC_GetNTCRaw());
    buf_put_str(buf, &len, UART_ST_MAX, " AS=");
    buf_put_u32(buf, &len, UART_ST_MAX, (uint32_t)autostart);
    buf_put_str(buf, &len, UART_ST_MAX, " I0=");
    buf_put_u32(buf, &len, UART_ST_MAX, (uint32_t)CALIB_GetIZero());
    buf_put_str(buf, &len, UART_ST_MAX, " IV=");
    buf_put_u32(buf, &len, UART_ST_MAX, (uint32_t)CALIB_IsIValid());
    buf_put_str(buf, &len, UART_ST_MAX, " VG=");
    buf_put_u32(buf, &len, UART_ST_MAX, (uint32_t)CALIB_GetVGainPermille());
    buf_put_str(buf, &len, UART_ST_MAX, " IG=");
    buf_put_u32(buf, &len, UART_ST_MAX, (uint32_t)CALIB_GetIGainPermille());
    buf_put_str(buf, &len, UART_ST_MAX, "\r\n");
    send_buf(buf, len);
}

static void cmd_execute(char *line)
{
    const char *p;
    uint32_t a;
    uint32_t b;
    int32_t vg;
    int32_t ig;
    char tok[12];
    char tok2[12];
    char *buf = s_reply_buf;
    uint16_t len;
    uint8_t trig_ok;
    CaptureTrig_e trig;

    if (cmd_equals(line, "help") != 0U) {
        BSP_UART_SendString("help|stat|raw|diag|set <mV>|start|stop|reset|stream 0|500|1000|cap arm|cap status|cap dump|cap abort|cal i <raw> <mA>|cal v <raw> <mV>|cal save|cal reset\r\n");
    } else if (cmd_equals(line, "stat") != 0U) {
        UART_CMD_PrintStatus(0U, s_autostart_last);
    } else if (cmd_equals(line, "raw") != 0U) {
        /* 采样原始码诊断：stat 只给工程量，标定前用 raw 看 V/I/NTC 码值；
         * NTCTO = NTC 采样超时累计次数（>0 说明 NTC 通道异常） */
        len = 0U;
        buf_put_str(buf, &len, 127U, "RAW V=");
        buf_put_u32(buf, &len, 127U, (uint32_t)BSP_ADC_GetVRaw());
        buf_put_str(buf, &len, 127U, " I=");
        buf_put_u32(buf, &len, 127U, (uint32_t)BSP_ADC_GetIRaw());
        buf_put_str(buf, &len, 127U, " NTC=");
        buf_put_u32(buf, &len, 127U, (uint32_t)BSP_ADC_GetNTCRaw());
        buf_put_str(buf, &len, 127U, " NTCTO=");
        buf_put_u32(buf, &len, 127U, (uint32_t)BSP_ADC_GetNTCTimeoutCount());
        buf_put_str(buf, &len, 127U, " VREF=");
        buf_put_u32(buf, &len, 127U, (uint32_t)CTRL_PI_GetVrefMv());
        buf_put_str(buf, &len, 127U, " I0=");
        buf_put_u32(buf, &len, 127U, (uint32_t)CALIB_GetIZero());
        buf_put_str(buf, &len, 127U, " IV=");
        buf_put_u32(buf, &len, 127U, (uint32_t)CALIB_IsIValid());
        buf_put_str(buf, &len, 127U, "\r\n");
        send_buf(buf, len);
    } else if (cmd_equals(line, "diag") != 0U) {
        BSP_UART_Stats_t st;
        BSP_UART_GetStats(&st);
        len = 0U;
        buf_put_str(buf, &len, 127U, "DIAG TXDROP=");
        buf_put_u32(buf, &len, 127U, TELEMETRY_GetTxDrop());
        buf_put_str(buf, &len, 127U, " RXDROP=");
        buf_put_u32(buf, &len, 127U, st.overflow);
        buf_put_str(buf, &len, 127U, " CAPDROP=");
        buf_put_u32(buf, &len, 127U, CAPTURE_GetDropCount());
        buf_put_str(buf, &len, 127U, " TICKLOSS=");
        buf_put_u32(buf, &len, 127U, BSP_Tick_GetTickLoss());
        buf_put_str(buf, &len, 127U, " TEXTDROP=");
        buf_put_u32(buf, &len, 127U, st.tx_drop_text);
        buf_put_str(buf, &len, 127U, "\r\n");
        send_buf(buf, len);
    } else if (cmd_equals(line, "start") != 0U) {
        switch (APP_STATE_RequestStart()) {
        case APP_START_OK:
            BSP_UART_SendString("OK\r\n");
            break;
        case APP_START_ERR_STATE:
            BSP_UART_SendString("ERR: STATE\r\n");
            break;
        case APP_START_ERR_FAULT:
            BSP_UART_SendString("ERR: FAULT\r\n");
            break;
        case APP_START_ERR_ADC:
            BSP_UART_SendString("ERR: ADC\r\n");
            break;
        default:   /* APP_START_ERR_I_INVALID */
            BSP_UART_SendString("ERR: IERR\r\n");
            break;
        }
    } else if (cmd_equals(line, "stop") != 0U) {
        APP_STATE_RequestStop();
        BSP_UART_SendString("OK\r\n");
    } else if (cmd_equals(line, "reset") != 0U) {
        APP_STATE_Reset();
        BSP_UART_SendString("OK\r\n");
    } else if (cmd_starts_with(line, "stream ") != 0U) {
        p = line + 7;
        if ((cmd_parse_u32(&p, &a) == 0U) || (cmd_tail_blank(p) == 0U)) {
            BSP_UART_SendString("ERR: SYNTAX\r\n");
        } else if ((a != TELEMETRY_HZ_OFF) && (a != TELEMETRY_HZ_500) &&
                   (a != TELEMETRY_HZ_1000)) {
            BSP_UART_SendString("ERR: RANGE\r\n");
        } else if (TELEMETRY_SetMode((uint16_t)a) == 0U) {
            BSP_UART_SendString("ERR: RANGE\r\n");
        } else {
            len = 0U;
            buf_put_str(buf, &len, 127U, "OK STREAM ");
            buf_put_u32(buf, &len, 127U, a);
            buf_put_str(buf, &len, 127U, "\r\n");
            send_buf(buf, len);
        }
    } else if (cmd_starts_with(line, "cap arm ") != 0U) {
        p = line + 8;
        trig_ok = 0U;
        if (cmd_parse_token(&p, tok, (uint8_t)sizeof(tok)) == 0U) {
            BSP_UART_SendString("ERR: SYNTAX\r\n");
        } else {
            if (cmd_equals(tok, "now") != 0U) {
                trig = CAPTURE_TRIG_NOW;
                trig_ok = 1U;
            } else if (cmd_equals(tok, "start") != 0U) {
                trig = CAPTURE_TRIG_START;
                trig_ok = 1U;
            } else if (cmd_equals(tok, "stop") != 0U) {
                trig = CAPTURE_TRIG_STOP;
                trig_ok = 1U;
            } else if (cmd_equals(tok, "fault") != 0U) {
                trig = CAPTURE_TRIG_FAULT;
                trig_ok = 1U;
            }
            if (trig_ok == 0U) {
                BSP_UART_SendString("ERR: SYNTAX\r\n");
            } else if (cmd_tail_blank(p) == 0U) {
                if ((cmd_parse_token(&p, tok2, (uint8_t)sizeof(tok2)) == 0U) ||
                    (cmd_tail_blank(p) == 0U)) {
                    BSP_UART_SendString("ERR: SYNTAX\r\n");
                } else if (cmd_equals(tok2, "20k") == 0U) {
                    BSP_UART_SendString("ERR: RANGE\r\n");
                } else if (CAPTURE_Arm(trig) == 0U) {
                    BSP_UART_SendString("ERR: CAP BUSY\r\n");
                } else {
                    BSP_UART_SendString("OK CAP ARM\r\n");
                }
            } else if (CAPTURE_Arm(trig) == 0U) {
                BSP_UART_SendString("ERR: CAP BUSY\r\n");
            } else {
                BSP_UART_SendString("OK CAP ARM\r\n");
            }
        }
    } else if (cmd_equals(line, "cap status") != 0U) {
        if (CAPTURE_GetState() == CAPTURE_STATE_IDLE) {
            BSP_UART_SendString("CAP IDLE\r\n");
        } else if (CAPTURE_GetState() == CAPTURE_STATE_ARMED) {
            BSP_UART_SendString("CAP ARMED\r\n");
        } else {
            send_cap_line("CAP DONE");
        }
    } else if (cmd_equals(line, "cap dump") != 0U) {
        CAPTURE_Task();   /* 先刷出可能尚未发送的 CAP DONE，避免插在 CAP BEGIN 后 */
        if (CAPTURE_StartDump() != 0U) {
            send_cap_line("CAP BEGIN");
        } else if (CAPTURE_IsUploading() != 0U) {
            BSP_UART_SendString("ERR: CAP BUSY\r\n");
        } else if (CAPTURE_GetState() == CAPTURE_STATE_ARMED) {
            BSP_UART_SendString("ERR: CAP BUSY\r\n");
        } else {
            BSP_UART_SendString("ERR: CAP IDLE\r\n");
        }
    } else if (cmd_equals(line, "cap abort") != 0U) {
        if (CAPTURE_Abort() != 0U) {
            BSP_UART_SendString("OK\r\n");
        } else {
            BSP_UART_SendString("ERR: CAP BUSY\r\n");
        }
    } else if (cmd_starts_with(line, "set ") != 0U) {
        /* set <mV>：必须恰好 1 个数且行尾干净；数值超 uint16_t 回 RANGE */
        p = line + 4;
        if ((cmd_parse_u32(&p, &a) == 0U) || (cmd_tail_blank(p) == 0U)) {
            BSP_UART_SendString("ERR: SYNTAX\r\n");
        } else if (a > 65535U) {
            BSP_UART_SendString("ERR: RANGE\r\n");
        } else {
            CTRL_PI_SetVrefMv((uint16_t)a);
            /* 回读实际值：SetVrefMv 内部钳位到 3300~5000，避免“回了 OK 但没生效” */
            len = 0U;
            buf_put_str(buf, &len, 127U, "OK ");
            buf_put_u32(buf, &len, 127U, (uint32_t)CTRL_PI_GetVrefMv());
            buf_put_str(buf, &len, 127U, "\r\n");
            send_buf(buf, len);
        }
    } else if (cmd_starts_with(line, "cal i ") != 0U) {
        /* cal i <raw> <mA>：必须恰好 2 个数且行尾干净 */
        p = line + 6;
        if ((cmd_parse_u32(&p, &a) == 0U) || (cmd_parse_u32(&p, &b) == 0U) ||
            (cmd_tail_blank(p) == 0U)) {
            BSP_UART_SendString("ERR: SYNTAX\r\n");
        } else if ((a > 65535U) || (b > 65535U)) {
            BSP_UART_SendString("ERR: RANGE\r\n");
        } else if (CALIB_SetICalPoint((uint16_t)a, (uint16_t)b) == 0U) {
            BSP_UART_SendString("ERR: CAL\r\n");
        } else {
            len = 0U;
            buf_put_str(buf, &len, 127U, "OK VG=");
            buf_put_u32(buf, &len, 127U, (uint32_t)CALIB_GetVGainPermille());
            buf_put_str(buf, &len, 127U, " IG=");
            buf_put_u32(buf, &len, 127U, (uint32_t)CALIB_GetIGainPermille());
            buf_put_str(buf, &len, 127U, "\r\n");
            send_buf(buf, len);
        }
    } else if (cmd_starts_with(line, "cal v ") != 0U) {
        /* cal v <raw> <mV>：必须恰好 2 个数且行尾干净 */
        p = line + 6;
        if ((cmd_parse_u32(&p, &a) == 0U) || (cmd_parse_u32(&p, &b) == 0U) ||
            (cmd_tail_blank(p) == 0U)) {
            BSP_UART_SendString("ERR: SYNTAX\r\n");
        } else if ((a > 65535U) || (b > 65535U)) {
            BSP_UART_SendString("ERR: RANGE\r\n");
        } else if (CALIB_SetVCalPoint((uint16_t)a, (uint16_t)b) == 0U) {
            BSP_UART_SendString("ERR: CAL\r\n");
        } else {
            len = 0U;
            buf_put_str(buf, &len, 127U, "OK VG=");
            buf_put_u32(buf, &len, 127U, (uint32_t)CALIB_GetVGainPermille());
            buf_put_str(buf, &len, 127U, " IG=");
            buf_put_u32(buf, &len, 127U, (uint32_t)CALIB_GetIGainPermille());
            buf_put_str(buf, &len, 127U, "\r\n");
            send_buf(buf, len);
        }
    } else if (cmd_equals(line, "cal save") != 0U) {
        if (APP_STATE_Get() != APP_STATE_DISABLED) {
            BSP_UART_SendString("ERR: STOP FIRST\r\n");
        } else if (TELEMETRY_GetMode() != TELEMETRY_HZ_OFF) {
            BSP_UART_SendString("ERR: STREAM ON\r\n");
        } else if (CAPTURE_IsBusy() != 0U) {
            BSP_UART_SendString("ERR: CAP BUSY\r\n");
        } else {
            CALIB_GetGains(&vg, &ig);
            if (BSP_Flash_WriteCalib(vg, ig) != 0U) {
                BSP_UART_SendString("OK FLASH\r\n");
            } else {
                BSP_UART_SendString("ERR FLASH\r\n");
            }
        }
    } else if (cmd_equals(line, "cal reset") != 0U) {
        if (APP_STATE_Get() != APP_STATE_DISABLED) {
            BSP_UART_SendString("ERR: STOP FIRST\r\n");
        } else if (TELEMETRY_GetMode() != TELEMETRY_HZ_OFF) {
            BSP_UART_SendString("ERR: STREAM ON\r\n");
        } else if (CAPTURE_IsBusy() != 0U) {
            BSP_UART_SendString("ERR: CAP BUSY\r\n");
        } else if (BSP_Flash_EraseCalib() != 0U) {
            CALIB_ResetGains();
            BSP_UART_SendString("OK\r\n");
        } else {
            BSP_UART_SendString("ERR FLASH\r\n");
        }
    } else if (line[0] != '\0') {
        BSP_UART_SendString("ERR\r\n");
    }
}

void UART_CMD_Init(void)
{
    s_len = 0U;
    s_defer_head = 0U;
    s_defer_count = 0U;
    CAPTURE_SetUploadDoneCallback(cmd_upload_done_cb);
    BSP_UART_Init();
}

void UART_CMD_Task(void)
{
    uint8_t c;

    while (BSP_UART_ReadByte(&c) != 0U) {
        if ((c == '\r') || (c == '\n')) {
            if (s_len > 0U) {
                s_line[s_len] = '\0';
                if (CAPTURE_IsUploading() != 0U) {
                    /* 上传期间不插入文本/流帧：所有命令都给明确回复，但延后到
                     * CAP END 入队后统一发送（见 cmd_upload_done_cb）。
                     * stop/reset 立即执行以保留安全动作，回复延后；cap abort 请求中止上传。 */
                    if (cmd_equals(s_line, "cap abort") != 0U) {
                        CAPTURE_RequestAbort();
                        cmd_defer_push(CMD_DEFER_OK);
                    } else if (cmd_equals(s_line, "stop") != 0U) {
                        APP_STATE_RequestStop();
                        cmd_defer_push(CMD_DEFER_OK);
                    } else if (cmd_equals(s_line, "reset") != 0U) {
                        APP_STATE_Reset();
                        cmd_defer_push(CMD_DEFER_OK);
                    } else {
                        cmd_defer_push(CMD_DEFER_BUSY);
                    }
                } else {
                    cmd_execute(s_line);
                }
                s_len = 0U;
            }
        } else if (s_len < (uint8_t)(sizeof(s_line) - 1U)) {
            s_line[s_len++] = (char)c;
        } else {
            s_len = 0U;   /* 超长行丢弃，等待下一个换行 */
        }
    }
}
