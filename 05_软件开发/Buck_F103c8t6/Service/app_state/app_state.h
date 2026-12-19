#ifndef __APP_STATE_H
#define __APP_STATE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    APP_STATE_DISABLED = 0,
    APP_STATE_SOFT_START,
    APP_STATE_RUN,
    APP_STATE_FAULT_RETRY,
    APP_STATE_FAULT_LOCKED
} AppState_e;

/* 启动请求结果：调用方据此决定是否已发起启动 */
typedef enum {
    APP_START_OK = 0,        /* 已发起启动（进入 SOFT_START） */
    APP_START_ERR_STATE,     /* 状态不允许：已锁存或非 DISABLED */
    APP_START_ERR_FAULT,     /* 存在故障（已锁存） */
    APP_START_ERR_ADC,       /* ADC 采样链未就绪 */
    APP_START_ERR_I_INVALID  /* 电流通道无效（IV=0），软件电流保护不可信 */
} AppStartResult_e;

void       APP_STATE_Init(void);
void       APP_STATE_Task(uint32_t now_ms);   /* 10 ms 节拍调用，时间由 Core 传入 */
AppStartResult_e APP_STATE_RequestStart(void); /* 检查非锁存/无故障/ADC 就绪/IV 有效 */
void       APP_STATE_RequestStop(void);
void       APP_STATE_Reset(void);             /* KEY_4：锁存故障人工复位 */
AppState_e APP_STATE_Get(void);
uint8_t    APP_STATE_GetFaultCode(void);
uint8_t    APP_STATE_GetRetryCount(void);
const char *APP_STATE_Name(void);

#ifdef __cplusplus
}
#endif

#endif /* __APP_STATE_H */

