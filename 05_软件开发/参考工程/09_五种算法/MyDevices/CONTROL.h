#ifndef __CONTROL_H__
#define __CONTROL_H__

/****************************************************************************************
  * @模块  数字BUCK电压闭环控制（F103C8T6移植版，算法与G474版逐行一致）
  * @硬件  STM32F103C8T6 原理图：
  *        PA8  = TIM1_CH1   上管PWM（网络名仍叫HRTIM_CHA1）
  *        PB13 = TIM1_CH1N  下管PWM（互补+死区139ns，LM5109A无自适应死区）
  *        PA3  = ADC_IN3    VOUT_DETC（分压2k/33k，倍率17.5）
  *        PA1  = ADC_IN1    IOUT_DETC（增益16.5，采样电阻30mΩ）
  *        PA0  = ADC_IN0    I_PEAK_DETC（增益20/2.7=7.4，同一30mΩ采样电阻）
  *        PA2  = ADC_IN2    VIN_DETC （分压，倍率17.5）
  * @结构  PWM 100kHz（F103无HRTIM，72MHz/720=100kHz，占空比分辨率720级）；
  *        TIM1重复计数=1，更新事件50kHz作为TRGO触发ADC1注入组4通道转换，
  *        JEOC中断（优先级1，全系统最高）里跑控制环：PID / TYPE3 / TYPE3_RC统一50kHz。
  *        F103无FPU，浮点为软件实现，单次环路口径约5~8us，占50kHz周期约30%。
  * @与G474版差异：
  *        1) 环路200k/100kHz -> 统一50kHz，PID的Ki/Kd已按Ts=20us换算（Ki=0.002 Kd=0.4）
  *        2) TYPE3写死旧系数是Ts=5us专用，50kHz下不可用 -> F103版TYPE3/TYPE3_RC
  *           按A/B两套CTRL_T3A_/T3B_参数现算系数（type_3_tustin按模式选择）
  *        3) 缓启动步进统一10mV/周期（0.5V/ms）
  *        4) 占空比分辨率720级，Vout调节颗粒约17mV，轻载可能有±1LSB极限环，属正常
  *        5) ADC采样点在PWM周期起点（非占空比中点），靠采样保持+运放带宽滤波
  * @用法  与G474版完全相同：CONTROL_Init -> CONTROL_Start -> ...
*****************************************************************************************/

#include "stm32f1xx_hal.h"

/*---------------- 可调参数 ----------------*/
#define CTRL_PWM_PERIOD        720       //PWM周期计数，100kHz（72MHz/720）
#define CTRL_DEADTIME          10        //死区，10*13.9ns≈139ns（LM5109A必须>=100ns）
#define CTRL_OV_MV             9000UL    //输出过压保护阈值(mV)
#define CTRL_VIN_MAX_MV        36000UL   //输入过压保护阈值(mV)
#define CTRL_VIN_MIN_MV        10000UL   //输入欠压保护阈值(mV)（12V标称输入）
#define CTRL_OC_MA             5000UL    //输出过流保护阈值(mA)
#define CTRL_FLT_DBN           10        //保护消抖：连续10个控制周期(400us)超阈值才动作
#define CTRL_CCR_SLEW          2         //占空比爬升限制：每控制周期(40us)最多±2计数
#define CTRL_ALG_DB_MV          20.0f     /* 误差死区：|e| 小于该值不再积分/更新补偿器，
                                          * 否则占空比会在相邻两个计数间来回跳，电感啸叫 */
#define CTRL_SOFTSTEP_MV       5         //缓启动步进(mV/周期)：25kHz控制环=0.125V/ms
#define CTRL_ALG_EN            1         //0=逻辑联调(不开PWM不跑算法) 1=正式闭环
#define CTRL_DUTY_MIN          15        //最小脉宽计数值（约2%占空比）

/*---------------- 采样校准参数（按实测修改，全部生效） ----------------*/
#define CTRL_VREF_MV           3268      //VDDA实测值(mV)，用万用表量VDDA引脚改这里
#define CTRL_VOUT_OFFSET_MV    266       //Vout零点校正(mV)
#define CTRL_IOUT_SCALE        0.0020420f//Iout: A/mV，理论0.00202，7点校准后0.0020603
#define CTRL_IOUT_OFFSET_MA    (-6)      //Iout零点偏移(mA)
#define CTRL_IPEAK_SCALE       4.5f      //Ipeak: mA/mV，理论20/2.7/30mΩ=4.5，校准后改

/*---------------- Type3四种算法参数（OLED/串口切换对比） ----------------
   共同设计: Fc=5kHz, 零点329/658Hz, 极点37.98k/50kHz, Ts=40us(25kHz环)
   Type3-33 / Type3-22    : MATLAB c2d离线算好的差分系数，直接写死
   Type3-33RC / Type3-22RC: 单片机运行时按R/C参数Tustin现算(与MATLAB逐位等价) */

/* Type3-33：MATLAB离线系数，理论设计 L=33uH/C=220uF, GA=1.1553 */
#define CTRL_T3_33_K1         (-2.208881f)  //X(n)
#define CTRL_T3_33_K2         ( 1.695949f)  //X(n-1)
#define CTRL_T3_33_K3         ( 2.182075f)  //X(n-2)
#define CTRL_T3_33_K4         (-1.722754f)  //X(n-3)
#define CTRL_T3_33_K5         (-0.380480f)  //Y(n-1)
#define CTRL_T3_33_K6         ( 0.905396f)  //Y(n-2)
#define CTRL_T3_33_K7         ( 0.475084f)  //Y(n-3)

/* Type3-22：MATLAB离线系数，实际板子 L=22uH/C=364uF, GA=1.1484 */
#define CTRL_T3_22_K1         (-2.451178f)
#define CTRL_T3_22_K2         ( 1.881981f)
#define CTRL_T3_22_K3         ( 2.421432f)
#define CTRL_T3_22_K4         (-1.911727f)
#define CTRL_T3_22_K5         (-0.380480f)
#define CTRL_T3_22_K6         ( 0.905396f)
#define CTRL_T3_22_K7         ( 0.475084f)

/* Type3-33RC：MCU现算用R/C，理论 33uH/220uF (R2=2*pi*Fc*L*C*Vosc/(Vin*C3)) */
#define CTRL_T3RC_33_R1        7199.7
#define CTRL_T3RC_33_R2        1900.7
#define CTRL_T3RC_33_R3        127.0
#define CTRL_T3RC_33_C1        1.6747e-9
#define CTRL_T3RC_33_C2        254.42e-9
#define CTRL_T3RC_33_C3        33e-9
#define CTRL_T3RC_33_GAIN_ADJ  60    //开环在Fc=5kHz处归一|OL|=1

/* Type3-22RC：MCU现算用R/C，实际板子 22uH/364uF */
#define CTRL_T3RC_22_R1        7199.7
#define CTRL_T3RC_22_R2        2096.5
#define CTRL_T3RC_22_R3        127.0
#define CTRL_T3RC_22_C1        1.5183e-9
#define CTRL_T3RC_22_C2        230.67e-9
#define CTRL_T3RC_22_C3        33e-9
#define CTRL_T3RC_22_GAIN_ADJ  60

#define CTRL_T3_TS             40.0e-6   //控制环周期(隔周期计算=25kHz=40us)，四种共用；
                                         //离散化按真实环路周期现算，不必用文档里的10us

/*---------------- 算法选择 ----------------*/
typedef enum
{
	CONTROL_MODE_PID = 0,   //增量式PID（系数已按Ts=20us换算）
	CONTROL_MODE_TYPE3_33,  //Type3：MATLAB离线系数写死(33uH/220uF理论设计)
	CONTROL_MODE_TYPE3_22,  //Type3：MATLAB离线系数写死(22uH/364uF实际板子)
	CONTROL_MODE_TYPE3_33RC,//Type3RC：MCU按R/C现算(33uH理论设计)
	CONTROL_MODE_TYPE3_22RC //Type3RC：MCU按R/C现算(22uH实际板子)
} CONTROL_Mode;

/*---------------- 对外接口 ----------------*/
void     CONTROL_Init(CONTROL_Mode mode);   //硬件+算法初始化（PWM输出保持关闭）
void     CONTROL_Start(void);               //使能PWM输出，缓启动到目标电压
void     CONTROL_Stop(void);                //关断PWM输出
void     CONTROL_SetMode(CONTROL_Mode mode);//切换控制算法
CONTROL_Mode CONTROL_GetMode(void);            //读当前控制算法
void     CONTROL_SetTarget_mV(uint32_t mv); //设定目标电压(mV)
uint32_t CONTROL_GetTarget_mV(void);
uint32_t CONTROL_GetVin_mV(void);           //输入电压(mV)
uint32_t CONTROL_GetVout_mV(void);          //输出电压(mV)
uint32_t CONTROL_GetIout_mA(void);          //输出电流(mA)
uint32_t CONTROL_GetIpeak_mA(void);         //电感峰值电流(mA)
uint32_t CONTROL_GetIsrCnt(void);
uint32_t CONTROL_GetTimCR1(void);
uint32_t CONTROL_GetTimCNT(void);
uint16_t CONTROL_GetRawADC(uint8_t ch);         //读原始ADC计数值: 0Vout 1Iout 2Vin 3Ipeak
float    CONTROL_GetDuty(void);             //当前占空比 0~1
uint8_t  CONTROL_IsRunning(void);           //1=闭环运行中
uint8_t  CONTROL_IsFault(void);             //0=正常 1=过压 2=输入异常 3=过流
void     CONTROL_ClearFault(void);          //清故障标志

/*---------------- 算法函数（保持P1/P2原名，可单独调用组环） ----------------*/
void PID_INT(void);                                           //PID参数初始化
void PID_Incremental(uint16_t Vout_actual,uint16_t Vset_target); //增量式PID计算一次
void type_3_int(void);                                        //Type3状态初始化
void type_3_cal(uint16_t vout_temp,uint16_t vout_temp_1);     //Type3计算一次
void type_3_tustin(CONTROL_Mode mode);                     //按33RC/22RC选R/C现算Type3系数

/*---------------- 环路共享变量（调试观察用） ----------------*/
extern volatile uint32_t g_ctrl_vin_mv;
extern volatile uint32_t g_ctrl_vout_mv;
extern volatile uint32_t g_ctrl_iout_ma;
extern volatile uint32_t g_ctrl_ipeak_ma;
extern volatile float    g_ctrl_duty;

#define CTRL_OC_RETRY_MS       1000      //过流打嗝重启间隔(ms)，0=关闭自动重启

#endif
