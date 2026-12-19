#ifndef __CAPTURE_H
#define __CAPTURE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 20 kHz 板端触发捕获：
 * - 默认 2048 点（8 KB），25% 预触发（512 点，其余 1536 点含触发点）；
 *   编译期可定义 CAPTURE_MAX_POINTS=3072（12 KB，预触发 768 点），启用前须过 T28。
 * - 触发源：now / start / stop / fault；仅 20k 档（10k/1k 与 set 触发归 P4）。
 * - Capture_OnSample() 在 20 kHz ADC 回调的所有早退分支之前调用，
 *   仅做布防判断、4 B 写入、环回与触发判定，不调用 HAL/串口。 */
#ifndef CAPTURE_MAX_POINTS
#define CAPTURE_MAX_POINTS   2048U
#endif
#define CAPTURE_PRETRIG_POINTS   (CAPTURE_MAX_POINTS / 4U)
#define CAPTURE_POST_POINTS      (CAPTURE_MAX_POINTS - CAPTURE_PRETRIG_POINTS)

typedef enum {
    CAPTURE_TRIG_NOW = 0,
    CAPTURE_TRIG_START,
    CAPTURE_TRIG_STOP,
    CAPTURE_TRIG_FAULT
} CaptureTrig_e;

typedef enum {
    CAPTURE_STATE_IDLE = 0,
    CAPTURE_STATE_ARMED,
    CAPTURE_STATE_DONE
} CaptureState_e;

void         CAPTURE_Init(void);
void         CAPTURE_OnSample(uint16_t v_mv, uint16_t i_ma);  /* 20 kHz ISR */
void         CAPTURE_NotifyStart(void);
void         CAPTURE_NotifyStop(void);
void         CAPTURE_NotifyFault(void);
uint8_t      CAPTURE_Arm(CaptureTrig_e trig);    /* 1=已布防，0=忙 */
uint8_t      CAPTURE_Abort(void);                /* 1=已中止，0=上传中忙 */
uint8_t      CAPTURE_StartDump(void);            /* 1=开始上传（状态 DONE） */
void         CAPTURE_RequestAbort(void);         /* 上传中请求中止：停止新块，排空后发 CAP END */
typedef void (*CaptureUploadDoneCb_t)(void);
void         CAPTURE_SetUploadDoneCallback(CaptureUploadDoneCb_t cb); /* CAP END 入队后、恢复流前回调 */
void         CAPTURE_Task(void);                 /* 主循环：CAP DONE 与分块上传 */

CaptureState_e CAPTURE_GetState(void);
uint8_t      CAPTURE_IsUploading(void);
uint8_t      CAPTURE_IsBusy(void);
uint32_t     CAPTURE_GetDropCount(void);
const char  *CAPTURE_GetTrigName(void);
const char  *CAPTURE_GetRateName(void);
uint16_t     CAPTURE_GetLength(void);

#ifdef __cplusplus
}
#endif

#endif /* __CAPTURE_H */
