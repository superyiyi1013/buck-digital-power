#ifndef __UI_H
#define __UI_H

#include <stdint.h>
#include "event_queue.h"

#ifdef __cplusplus
extern "C" {
#endif

/* UI 采集快照（UI_Collect 填充；UI_Render 只读本结构，不访问任何 Service 模块） */
typedef struct {
    uint16_t vout_mv;
    uint16_t iout_ma;
    uint16_t vref_mv;
    uint32_t power_mw;        /* vout_mv * iout_ma / 1000，32 位防溢出 */
    int16_t  temp_deci_c;     /* CALIB_NtcTempDeciC()，无效为 NTC_TEMP_INVALID */
    uint8_t  state;           /* AppState_e */
    uint8_t  fault_code;      /* PROTECT_GetFaultCode() 实时故障码 */
    uint8_t  last_fault;      /* APP_STATE_GetFaultCode() 最近故障码 */
    uint8_t  retry_count;     /* APP_STATE_GetRetryCount() */
    uint8_t  current_limit;   /* PROTECT_IsCurrentLimit() */
    uint32_t now_ms;
    uint32_t adc_conv_count;
    uint32_t uart_err_count;
    uint32_t uid32;
    uint16_t cal_vg_permille;   /* CALIB_GetVGainPermille()：1000 = 1.00 */
    uint16_t cal_ig_permille;   /* CALIB_GetIGainPermille()：1000 = 1.00 */
    uint16_t cal_izero;         /* CALIB_GetIZero() */
    uint16_t duty;              /* CTRL_PI_GetDuty()：0..359 */
    uint16_t fault_count;       /* PROTECT_GetFaultCount() */
    uint32_t oled_err_count;    /* BSP_OLED_GetErrorCount() */
    uint8_t  i_valid;           /* CALIB_IsIValid()：0=电流通道不可信 */
    uint8_t  temp_alarm;        /* v4.4：PROTECT_IsTempAlarm() 过温报警（仅提示） */
} UiModel_t;

void UI_Init(void);
void UI_Task(void);                          /* 10 ms 节拍主循环调用；内部按页节流 */
void UI_HandleKeyEvent(const Event_t *e);    /* 主循环消费按键事件后转交（含页面分发） */
void UI_Collect(UiModel_t *m);               /* 采集快照：只读数据源，不绘制 */
void UI_Render(const UiModel_t *m);          /* 纯渲染：只读 m 与 UI 内部静态状态 */

#ifdef __cplusplus
}
#endif

#endif /* __UI_H */
