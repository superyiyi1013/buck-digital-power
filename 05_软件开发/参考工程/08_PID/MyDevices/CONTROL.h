#ifndef __CONTROL_H__
#define __CONTROL_H__

/****************************************************************************************
  * 数字 Buck 电压闭环（F103C8T6，PID 版）
  * PA8  = TIM1_CH1   上管 PWM
  * PB13 = TIM1_CH1N  下管 PWM（互补 + 139 ns 死区）
  * PA3  = ADC_IN3    VOUT_DETC
  * PA1  = ADC_IN1    IOUT_DETC
  * PA2  = ADC_IN2    VIN_DETC
  * PA0  = ADC_IN0    I_PEAK_DETC
  * 控制环：ADC1 注入组 4 通道，TIM1 CH4 关断中点触发，JEOC 25 kHz 执行 PID
*****************************************************************************************/

#include "stm32f1xx_hal.h"

#define CTRL_PWM_PERIOD        720        /* 开关周期计数值，72 MHz/720 = 100 kHz */
#define CTRL_DEADTIME          10         /* 死区计数值，10/72 MHz ≈ 139 ns */
#define CTRL_OV_MV             6000UL     /* 输出过压阈值 6.0 V（5 V 输出） */
#define CTRL_VIN_MAX_MV        18000UL    /* 输入过压阈值 18 V（12 V 输入） */
#define CTRL_VIN_MIN_MV        9000UL     /* 输入欠压阈值 9 V（12 V 输入） */
#define CTRL_OC_MA             2500UL     /* 输出过流保护阈值 2.5 A（额定 2 A） */
#define CTRL_FLT_DBN           10         /* 保护消抖次数：连续 10 次才判故障 */
#define CTRL_CCR_SLEW          2          /* 每个控制周期 CCR 最大变化量 */
#define CTRL_PID_DB_MV         20.0f       /* 积分死区：|误差| 小于该值不再积分，
                                           * 否则累加器会在相邻两个 CCR 之间来回穿越，
                                           * 占空比以百赫兹级抖动，电感会发出啸叫 */
#define CTRL_SOFTSTEP_MV       5          /* 软启动每个控制周期抬升的目标电压 mV */
#define CTRL_DUTY_MIN          15         /* 最小占空比对应的 CCR，防止占空比归零 */
#define CTRL_OC_RETRY_MS       1000U      /* 过流后等待 1 s 自动重试，与原工程一致 */
#define CTRL_LOG_DECIM         100U       /* 25 kHz / 100 = 250 Hz（每 400 个 JEOC 一条） */
#define CTRL_LOG_LEN           128U       /* 环形缓冲深度，128 点约 64 ms（2 kHz） */

#define CTRL_VREF_MV           3268       /* 实测 3.3 V 基准折算值，用于原始码转换 */
#define CTRL_VOUT_OFFSET_MV    122        /* 输出采样通道零点补偿 */
#define CTRL_IOUT_SCALE        0.0020420f /* 电流采样标定系数，A/mV */
#define CTRL_IOUT_OFFSET_MA    (-6)       /* 电流采样零点补偿 mA */
#define CTRL_IPEAK_SCALE       4.5f       /* 电感电流峰值采样标定，A/V */

void     CONTROL_Init(void);                              /* 外设与 PID 初始化，上电调用一次 */
void     CONTROL_Start(void);                             /* 启动互补 PWM 输出 */
void     CONTROL_Stop(void);                              /* 停止输出，保留采集 */
void     CONTROL_SetTarget_mV(uint32_t mv);               /* 设定输出电压，限制在 3.0~8.0 V */
uint32_t CONTROL_GetTarget_mV(void);                      /* 读回设定值 */
uint32_t CONTROL_GetVin_mV(void);                         /* 输入电压 mV */
uint32_t CONTROL_GetVout_mV(void);                        /* 输出电压 mV（低通后） */
uint32_t CONTROL_GetNowVout_mV(void);                     /* 输出电压 mV（本周期瞬时值） */
uint32_t CONTROL_GetNowIout_mA(void);                     /* 输出电流 mA（本周期瞬时值） */
uint32_t CONTROL_GetIout_mA(void);                        /* 输出电流 mA */
uint32_t CONTROL_GetIpeak_mA(void);                       /* 电感电流峰值 mA */
uint32_t CONTROL_GetIsrCnt(void);                         /* 控制中断计数，可用来判断节拍是否正常 */
uint16_t CONTROL_GetRawADC(uint8_t ch);
uint8_t  CONTROL_ReadLog(uint16_t *dst, uint8_t max);
float    CONTROL_GetDuty(void);                           /* 当前占空比 0~1 */
uint8_t  CONTROL_IsRunning(void);                         /* 1=正在输出 */
uint8_t  CONTROL_IsFault(void);                           /* 0=正常 1=过压 2=输入异常 3=过流 */
void     CONTROL_ClearFault(void);                        /* 清除故障标志 */

void PID_INT(void);                                       /* PID 参数与历史误差复位 */
void PID_Incremental(uint16_t Vout_actual,uint16_t Vset_target);  /* 增量式 PID 单步计算 */

extern volatile uint32_t g_ctrl_vin_mv;
extern volatile uint32_t g_ctrl_vout_mv;
extern volatile uint32_t g_ctrl_iout_ma;
extern volatile uint32_t g_now_vout_mv;
extern volatile uint32_t g_now_iout_ma;
extern volatile uint32_t g_ctrl_ipeak_ma;
extern volatile float    g_ctrl_duty;

#endif
