/****************************************************************************************
  * @file    UI.c
  * @brief   设置电压界面模块
  * @操作    SW2/SW3短按  ：光标左右移动，选择要调整的数字位
  *          EC11旋转     ：调整光标所在位的数值
  *          EC11单击(SW1)：打开/关闭BUCK输出（打开时提交当前设定电压）
  *          EC11长按(SW1)：切换控制算法 PID<->Type3（必须先关闭输出才有效）
  * @显示    page5/6/7 实时显示 Vin/Vout/Iout
  * @串口    每10ms DMA上传一包（UI_UPLOAD_MS可改）：输入电压,输出电压,输出电流,电感电流\r\n
  *          单位V/A，统一4位小数，逗号分隔
  * @注意    按键事件由本模块统一消费，主循环其它地方请不要再调KEY_GetEvent
*****************************************************************************************/

#include "UI.h"
#include "OLED.h"
#include "KEY.h"
#include "EC11.h"
#include "CONTROL.h"
#include "LED.h"
#include "DEBUG_UART.h"
#include <stdio.h>

#define SET_V_MIN      1000L     //设定下限 1.000V
#define SET_V_MAX      10000L    //设定上限 10.000V（12V输入、最大占空比83%）
#define UI_REFRESH_MS  100       //OLED显示刷新周期(ms)
#define  UI_UPLOAD_MS    10u     //串口DMA上传周期(ms)：100Hz足够记录负载阶跃；总线占用约35%

static uint32_t set_mv      = 5000;    //设定电压(mV)，默认5.000V
static uint8_t  cursor      = 1;       //光标位：0十位 1个位 2十分位 3百分位 4千分位
static uint8_t  need_redraw = 1;       //有变化才刷新，防止闪烁
static uint8_t  last_state  = 0xFF;    //上次显示的运行状态（变化才刷新）
static uint32_t last_upload = 0;

static uint32_t last_tick   = 0;       //上次刷新/上传时刻
static uint32_t fault_tick  = 0;       //过流发生时刻（打嗝重启计时）

/* 5个可调位对应的步进(mV) 与 屏幕x坐标 */
static const uint16_t cursor_step[5] = { 10000, 1000, 100, 10, 1 };
static const uint8_t  cursor_x[5]    = { 36, 42, 54, 60, 66 };

/*------------------------- 绘制设定电压值 -------------------------*/
static void UI_DrawSetValue(void)
{
	char buf[8];
	buf[0] = (char)('0' + (set_mv / 10000) % 10);
	buf[1] = (char)('0' + (set_mv / 1000) % 10);
	buf[2] = '.';
	buf[3] = (char)('0' + (set_mv / 100) % 10);
	buf[4] = (char)('0' + (set_mv / 10) % 10);
	buf[5] = (char)('0' + set_mv % 10);
	buf[6] = 'V';
	buf[7] = 0;
	OLED_ShowString(36, 2, buf);
}

/*------------------------- 绘制光标（选中位下方的指示箭头） -------------------------*/
static void UI_DrawCursor(void)
{
	OLED_ClearLine(3);
	OLED_ShowString(cursor_x[cursor], 3, "^");
}

/*------------------------- 绘制当前算法（page1中部） -------------------------*/
/* 算法名：索引对应CONTROL_Mode枚举 */
static const char * const mode_name[5] = { "PID        ", "Type3-33  ", "Type3-22  ", "Type3-33RC", "Type3-22RC" };

static void UI_DrawMode(void)
{
	OLED_ShowString(30, 1, (char*)mode_name[CONTROL_GetMode()]);  //最长10字符,占x30~90
}

/*------------------------- 绘制运行状态（page1右侧，变化才刷新） -------------------------*/
static void UI_DrawState(void)
{
	uint8_t st;
	if (CONTROL_IsFault())        st = 2;
	else if (CONTROL_IsRunning()) st = 1;
	else                          st = 0;
	if (st == last_state) return;
	last_state = st;
	if (st == 2)
 		printf("FAULT:%u\r\n", CONTROL_IsFault());   //1过压 2输入异常 3过流
	if      (st == 2) OLED_ShowString(104, 1, "FLT");
	else if (st == 1) OLED_ShowString(104, 1, "RUN");
	else              OLED_ShowString(104, 1, "OFF");

	/* page4故障详情 */
	if (st == 2)
	{
		uint8_t f = CONTROL_IsFault();
		if      (f == 3) OLED_ShowString(0, 4, "OVER CURRENT!");
		else if (f == 2) OLED_ShowString(0, 4, "VIN ERROR!  ");
		else             OLED_ShowString(0, 4, "OVER VOLTAGE!");
	}
	else if (st == 1)
		OLED_ShowString(0, 4, "             ");
	/* st==0停止时保留不清，关屏看个人喜好 */
}

/*------------------------- LED 状态指示 -------------------------
  * 黄灯：系统心跳，500ms 翻转，任何状态都在闪
  * 绿灯常亮：待机且输入电压正常
  * 红+绿常亮：输出已打开，系统正常运行
  * 红灯 100ms 闪烁：系统故障，黄灯照常心跳
  * 说明：每次调用直接写引脚，不做状态缓存，因为要做闪烁
  *-------------------------------------------------------------*/
static void UI_UpdateLED(void)
{
	static uint32_t t_yel = 0, t_red = 0;   /* 黄/红灯上次翻转时刻 */
	static uint8_t  yel   = 0, red   = 0;   /* 黄/红灯当前亮灭 */
	uint8_t  mask = 0;                      /* bit0 红 bit1 绿 bit2 黄 */
	uint32_t now  = HAL_GetTick();

	if ((now - t_yel) >= 500u) { t_yel = now; yel ^= 1; }
	if ((now - t_red) >= 100u) { t_red = now; red ^= 1; }

	if (CONTROL_IsFault())
	{
		if (red) mask |= LED_RED;                 /* 故障：红灯闪 */
	}
	else if (CONTROL_IsRunning())
	{
		mask |= LED_RED | LED_GREEN;         /* 运行：红+绿常亮 */
	}
	else
	{
		uint32_t vin = CONTROL_GetVin_mV();            /* 待机 */
		if (vin >= CTRL_VIN_MIN_MV && vin <= CTRL_VIN_MAX_MV)
			mask |= LED_GREEN;                    /* 输入正常：绿灯常亮 */
	}

	if (yel) mask |= LED_YELLOW;                   /* 叠加黄灯心跳 */
	LED_Show(mask);
}

/*------------------------- 过流打嗝自动重启 -------------------------
  * 检测到过流(故障码3)：停机等CTRL_OC_RETRY_MS后自动清故障重启输出
  * 过压/输入异常不自动重启（硬件问题，重启无意义）
  *-------------------------------------------------------------------*/
static void UI_OcAutoRetry(void)
{
#if (CTRL_OC_RETRY_MS > 0)
	if (CONTROL_IsFault() == 3)
	{
		if (fault_tick == 0)
			fault_tick = HAL_GetTick();     //记录过流时刻
		else if ((HAL_GetTick() - fault_tick) >= CTRL_OC_RETRY_MS)
		{
			fault_tick = 0;
			CONTROL_ClearFault();
			CONTROL_Start();                //打嗝重启
			printf("OC RETRY\r\n");
		}
	}
	else
		fault_tick = 0;
#endif
}

/*------------------------- 实时数据显示 + 串口上传（每250ms） -------------------------*/
static void UI_Report(void)
{
	uint32_t vin   = CONTROL_GetVin_mV();
	uint32_t vout  = CONTROL_GetVout_mV();
	uint32_t iout  = CONTROL_GetIout_mA();
	uint32_t ipeak = CONTROL_GetIpeak_mA();

	/* OLED：Vin / Vout / Iout 实时值 */
	OLED_ShowVoltage(36, 5, vin);
	OLED_ShowVoltage(36, 6, vout);
	OLED_ShowCurrent(36, 7, iout);
}

/*------------------------- 串口DMA高速上传（每UI_UPLOAD_MS毫秒） -------------------------
  * 格式：输入电压,输出电压,输出电流,电感电流\r\n  单位V/A，4位小数，逗号分隔
  * DMA发送不占用主循环；上一包未发完时本包自动丢弃，永不阻塞
  *-------------------------------------------------------------------------------------*/
static void UI_UploadDMA(void)
{
	static uint8_t txbuf[80];
	uint32_t vin   = CONTROL_GetVin_mV();
	uint32_t vout  = CONTROL_GetVout_mV();
	uint32_t iout  = CONTROL_GetIout_mA();
	uint32_t ipeak = CONTROL_GetIpeak_mA();
	int len = snprintf((char *)txbuf, sizeof(txbuf),
	                   "%lu.%04lu,%lu.%04lu,%lu.%04lu,%lu.%04lu\r\n",
	                   (unsigned long)(vin   / 1000), (unsigned long)(vin   % 1000) * 10UL,
	                   (unsigned long)(vout  / 1000), (unsigned long)(vout  % 1000) * 10UL,
	                   (unsigned long)(iout  / 1000), (unsigned long)(iout  % 1000) * 10UL,
	                   (unsigned long)(ipeak / 1000), (unsigned long)(ipeak % 1000) * 10UL);
	if (len > 0) DEBUG_UART_SendDMA(txbuf, (uint16_t)len);
}

void UI_Init(void)
{
	OLED_Clear();
	OLED_ShowString(0, 0, "DCDC Power");
	OLED_ShowString(0, 1, "Loop:");
	OLED_ShowString(0, 2, "Set:");
	OLED_ShowString(0, 5, "Vin :");
	OLED_ShowString(0, 6, "Vout:");
	OLED_ShowString(0, 7, "Iout:");
	UI_DrawMode();
	need_redraw = 1;
}

uint32_t UI_GetSetVoltage_mV(void)
{
	return set_mv;
}

/*------------------------- 串口诊断命令（排障用，不触发时不执行任何操作） -------------------------
  * 串口助手发送 ? 加回车，回复一行：
  *   RAW: 4路原始ADC计数(0~4095)，顺序 Vout,Iout,Vin,Ipeak
  *   KEY: SW1 SW2 SW3 实时引脚电平（松开=1 按下=0）
  *---------------------------------------------------------------------------------*/
static uint32_t loop_cnt  = 0;     /* 主循环计数 */
static uint32_t loop_t0   = 0;
static uint32_t loop_rate = 0;      /* 最近1秒的主循环次数 */

static void UI_DebugCmd(void)
{
	if (g_uart_rx_done)
	{
		g_uart_rx_done = 0;
		printf("RAW:%u,%u,%u,%u KEY:%u%u%u RUN:%u FLT:%u LOOP:%lu ISR:%lu CEN:%lu CNT:%lu B73\r\n",
		       (unsigned)CONTROL_GetRawADC(0), (unsigned)CONTROL_GetRawADC(1),
		       (unsigned)CONTROL_GetRawADC(2), (unsigned)CONTROL_GetRawADC(3),
		       (unsigned)HAL_GPIO_ReadPin(GPIOB, GPIO_PIN_1),
		       (unsigned)HAL_GPIO_ReadPin(GPIOB, GPIO_PIN_0),
		       (unsigned)HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_5),
		       (unsigned)CONTROL_IsRunning(), (unsigned)CONTROL_IsFault(),
		       (unsigned long)loop_rate,
		       (unsigned long)CONTROL_GetIsrCnt(),
		       (unsigned long)(CONTROL_GetTimCR1() & 1u),
		       (unsigned long)CONTROL_GetTimCNT());
	}
}

void UI_Task(void)
{
	int16_t det;
	int32_t v;
	uint8_t evt;

	UI_DebugCmd();   /* 串口诊断（排障用） */

	/* 主循环测速：每秒统计一次，'?'命令可查 */
	loop_cnt++;
	if ((uint32_t)(HAL_GetTick() - loop_t0) >= 1000u)
	{
		loop_rate = loop_cnt;
		loop_cnt  = 0;
		loop_t0   = HAL_GetTick();
	}

	/* SW2/SW3短按：光标右移/左移 */
	if (KEY_GetEvent(KEY_SW2) == KEY_EVT_SHORT)
	{
		if (cursor < 4) cursor++;
		need_redraw = 1;
	}
	if (KEY_GetEvent(KEY_SW3) == KEY_EVT_SHORT)
	{
		if (cursor > 0) cursor--;
		need_redraw = 1;
	}

	/* EC11按键(SW1)：单击开/关输出，长按切换算法 */
	evt = KEY_GetEvent(KEY_SW1);
	if (evt == KEY_EVT_SHORT)
	{
		if (CONTROL_IsRunning())
		{
			CONTROL_Stop();
			printf("STOP\r\n");
		}
		else
		{
			CONTROL_SetTarget_mV(set_mv);
			if (CONTROL_IsFault()) CONTROL_ClearFault();   //有故障先清除
			CONTROL_Start();
			printf("VSET:%lu.%03luV START\r\n",
			       (unsigned long)(set_mv / 1000),
			       (unsigned long)(set_mv % 1000));
		}
	}
	else if (evt == KEY_EVT_LONG)
	{
		if (CONTROL_IsRunning())
		{
			printf("STOP FIRST\r\n");      //运行中禁止切换算法
		}
		else
		{
			CONTROL_SetMode((CONTROL_Mode)((CONTROL_GetMode() + 1) % 5));  //PID->T3-33->T3-22->T3-33RC->T3-22RC循环
			UI_DrawMode();
			printf("LOOP:%s\r\n", mode_name[CONTROL_GetMode()]);
		}
	}

	/* EC11旋转：调整光标所在位 */
	det = EC11_GetDetentDelta();
	if (det != 0)
	{
		v = (int32_t)set_mv + (int32_t)det * (int32_t)cursor_step[cursor];
		if (v > SET_V_MAX) v = SET_V_MAX;
		if (v < SET_V_MIN) v = SET_V_MIN;
		set_mv      = (uint32_t)v;
		need_redraw = 1;
	}

	/* 有变化才刷新，避免无意义重绘引起闪烁 */
	if (need_redraw)
	{
		need_redraw = 0;
		UI_DrawSetValue();
		UI_DrawCursor();
	}
	UI_DrawState();
	UI_UpdateLED();
	UI_OcAutoRetry();

	/* 定时刷新实时数据显示（OLED） */
	if ((HAL_GetTick() - last_tick) >= UI_REFRESH_MS)
	{
		last_tick = HAL_GetTick();
		UI_Report();
	}

	/* 串口DMA上传（独立高速周期，与OLED刷新解耦） */
	if (0)  /* 连续上传已关闭：串口助手发 ? 按需查询 */
	{
		last_upload = HAL_GetTick();
		UI_UploadDMA();
	}
}
