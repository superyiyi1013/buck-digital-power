/* PID 综合实验：5 V / 2 A 输出，两个按键，FireWater 数据格式
 * SW2/PB0：输出开/关
 * SW3/PA5：调试信息开/关
 * 调试格式："Vin,Vout,Iout,Ipeak\r\n"（V/A 3 位小数，40 ms 一帧 10 组，115200）
 * LED：黄灯 1 Hz 心跳；绿灯常亮=待机正常；红+绿常亮=输出运行；红灯 5 Hz 闪烁=故障
 */
#include "main.h"
#include "CONTROL.h"
#include "DEBUG_UART.h"
#include "LED.h"
#include "KEY.h"
#include "OLED.h"
#include <stdio.h>

static uint8_t  batch[640];     /* 批量上报缓冲：最多 24 组 × 约 22 字节 */
static uint16_t logbuf[96];     /* 历史采样暂存：24 组 × 4 个量 */
static uint8_t  fbuf[24];       /* 故障提示缓冲区 */
static uint8_t  debug_on = 1;   /* 调试信息开关，上电默认开启 */
static uint32_t last_tx  = 0;   /* 上一帧发送时刻 */
static uint32_t fault_tick = 0; /* 故障起始时刻，用于延时自动恢复 */
static uint8_t  last_fault = 0; /* 上一次的故障码，用于变化时上报 */
static uint8_t  trip_pending = 0; /* 1=输出因保护跳闸，等待自动恢复 */
static uint8_t  prev_run = 0;     /* 上一次的运行状态，用于识别跳闸 */
static uint32_t last_oled = 0;    /* 上一次刷新 OLED 的时刻 */

void SystemClock_Config(void);

/* 系统时钟：HSE 8 MHz -> PLL x9 -> 72 MHz
 * AHB /1、APB2 /1、APB1 /2，ADC 时钟 = PCLK2/6 = 12 MHz */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};
  RCC_PeriphCLKInitTypeDef PeriphClkInit = {0};

  /* 1. 打开外部晶振，PLL 九倍频 */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_ON;
  RCC_OscInitStruct.HSEPredivValue = RCC_HSE_PREDIV_DIV1;
  RCC_OscInitStruct.HSIState = RCC_HSI_ON;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLMUL = RCC_PLL_MUL9;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK) Error_Handler();

  /* 2. 切换 SYSCLK 到 PLL，并设置总线分频 */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK
                              | RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV2;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;
  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_2) != HAL_OK) Error_Handler();

  /* 3. ADC 时钟 = PCLK2 / 6 = 12 MHz */
  PeriphClkInit.PeriphClockSelection = RCC_PERIPHCLK_ADC;
  PeriphClkInit.AdcClockSelection = RCC_ADCPCLK2_DIV6;
  if (HAL_RCCEx_PeriphCLKConfig(&PeriphClkInit) != HAL_OK) Error_Handler();
  HAL_RCC_EnableCSS();
}

void Error_Handler(void)
{
  __disable_irq();
  while (1)
  {
  }
}

int main(void)
{
  uint8_t evt;
  uint8_t i, n;
  int len, flen, pos;

  HAL_Init();
  SystemClock_Config();
  DEBUG_UART_Init();               /* 串口 + DMA，先于控制环准备好 */
  LED_Init();                      /* PB5/PB6/PB7 推挽输出，默认全灭 */
  KEY_Init();                      /* PB0/PA5 上拉输入 + EXTI */
  CONTROL_Init();                  /* ADC/TIM1/PID/保护初始化，PWM 保持关闭 */
  CONTROL_SetTarget_mV(5000);       /* 5 V / 2 A */

  /* OLED 状态屏：只显示，不做设定输入（本工程没有 EC11）
   * 固定标签在初始化时画一次，动态值在循环里 100 ms 刷新一次 */
  OLED_Init();
  OLED_ShowString(0, 0, "DIGITAL BUCK");
  OLED_ShowString(0, 1, "ALGO: PID");
  OLED_ShowString(0, 2, "OUT :");
  OLED_ShowString(0, 3, "Vo  :");
  OLED_ShowString(0, 4, "Io  :");

  last_tx = HAL_GetTick() - 50U;    /* 上电立即发第一帧 */

  /* 控制环自检：20 ms 后若 ADC 注入中断一次都没进，说明触发或时钟有问题
   * 此时 PID 与保护都不会工作，串口会打印提示，便于定位 */
  HAL_Delay(20);
  if (CONTROL_GetIsrCnt() == 0U)
    DEBUG_UART_SendString("ISR:0 CHECK TIM1 TRGO / ADC CLOCK\r\n");

  while (1)
  {
    /* SW2：输出开/关；故障时先清故障再启动 */
    evt = KEY_GetEvent(KEY_SW2);
    if (evt == KEY_EVT_SHORT)
    {
      if (CONTROL_IsRunning())
      {
        CONTROL_Stop();
        trip_pending = 0;            /* 人工停机，不自动恢复 */
      }
      else
      {
        CONTROL_ClearFault();
        CONTROL_Start();
        trip_pending = 0;
      }
    }

    /* SW3：调试信息开/关；打开时立即发一帧 */
    evt = KEY_GetEvent(KEY_SW3);
    if (evt == KEY_EVT_SHORT)
    {
      debug_on = !debug_on;
      if (debug_on) last_tx = HAL_GetTick() - 50U;   /* 立即发一帧 */
    }

    /* LED 状态指示：黄灯心跳 + 绿/红表示系统状态
     * 黄灯：500 ms 翻转一次，说明主循环在跑
     * 绿灯常亮：待机且输入正常；红+绿常亮：输出打开、闭环运行
     * 红灯 100 ms 闪烁：故障（过压 / 输入异常 / 过流） */
    {
      static uint8_t  yel_on = 0, red_on = 0, shown = 0xFF;
      static uint32_t t_yel = 0, t_red = 0;
      uint32_t now = HAL_GetTick();
      uint8_t  mask = 0;

      if ((now - t_yel) >= 500U) { t_yel = now; yel_on = !yel_on; }  /* 1 Hz 心跳 */
      if ((now - t_red) >= 100U) { t_red = now; red_on = !red_on; }  /* 5 Hz 闪烁 */

      if (CONTROL_IsFault())        { if (red_on) mask |= LED_RED; }  /* 故障：红闪 */
      else if (CONTROL_IsRunning()) { mask |= LED_RED | LED_GREEN; }  /* 运行：红+绿 */
      else                          { mask |= LED_GREEN; }            /* 待机：绿 */

      if (yel_on) mask |= LED_YELLOW;

      if (mask != shown) { shown = mask; LED_Show(mask); }            /* 只在变化时写 */
    }

    /* 调试信息：每 40 ms 发一帧，最多 10 组；115200，V/A 3 位小数 */
    if (debug_on && (HAL_GetTick() - last_tx) >= 40U)
    {
      last_tx = HAL_GetTick();
      n = CONTROL_ReadLog(logbuf, 10);
      pos = 0;
      for (i = 0; i < n; i++)
      {
        len = snprintf((char *)batch + pos, sizeof(batch) - (uint32_t)pos,
                       "%lu.%03lu,%lu.%03lu,%lu.%03lu,%lu.%03lu\r\n",
                       (unsigned long)(logbuf[i * 4 + 0] / 1000), (unsigned long)(logbuf[i * 4 + 0] % 1000),
                       (unsigned long)(logbuf[i * 4 + 1] / 1000), (unsigned long)(logbuf[i * 4 + 1] % 1000),
                       (unsigned long)(logbuf[i * 4 + 2] / 1000), (unsigned long)(logbuf[i * 4 + 2] % 1000),
                       (unsigned long)(logbuf[i * 4 + 3] / 1000), (unsigned long)(logbuf[i * 4 + 3] % 1000));
        if (len <= 0 || (pos + len) >= (int)sizeof(batch)) break;
        pos += len;
      }
      if (pos > 0)
        DEBUG_UART_SendDMA(batch, (uint16_t)pos);
    }

    /* 故障码变化时上报一次，便于在串口上确认保护是否动作
     * F:0 正常  F:1 输出过压  F:2 输入异常  F:3 输出过流 */
    if (CONTROL_IsFault() != last_fault)
    {
      last_fault = CONTROL_IsFault();
      flen = snprintf((char *)fbuf, sizeof(fbuf), "F:%u\r\n", last_fault);
      if (flen > 0) DEBUG_UART_SendString((char *)fbuf);
    }

    /* 识别跳闸：上一轮还在运行，这一轮已经停机且有故障码 */
    if (prev_run && !CONTROL_IsRunning() && CONTROL_IsFault())
      trip_pending = 1;
    prev_run = CONTROL_IsRunning();

    /* 保护后的自动恢复
     * 过流(3)：等 CTRL_OC_RETRY_MS 后清故障重启（打嗝），负载恢复正常即自动带载
     * 输入异常(2)：ISR 会在 Vin 回到窗口内自行清故障，这里等 300 ms 再启动
     * 过压(1)：保持锁定，需人工排查后按 SW2 重启 */
    if (trip_pending)
    {
      uint8_t f = CONTROL_IsFault();

      if (f == 3)
      {
        if (fault_tick == 0) fault_tick = HAL_GetTick();
        else if ((HAL_GetTick() - fault_tick) >= CTRL_OC_RETRY_MS)
        {
          fault_tick = 0;
          CONTROL_ClearFault();
          CONTROL_Start();
          prev_run = 1;                     /* 立即置位，下一轮才能再次识别跳闸 */
          DEBUG_UART_SendString("OC RETRY\r\n");
        }
      }
      else if (f == 2)
      {
        fault_tick = 0;                /* 等 ISR 随输入恢复自行清除 */
      }
      else if (f == 0)
      {
        if (fault_tick == 0) fault_tick = HAL_GetTick();
        else if ((HAL_GetTick() - fault_tick) >= 300U)
        {
          fault_tick = 0;
          CONTROL_Start();
          prev_run = 1;                     /* 立即置位，下一轮才能再次识别跳闸 */
          DEBUG_UART_SendString("VIN RECOVER, RESTART\r\n");
        }
      }
      else
      {
        fault_tick = 0;                /* 过压锁定，等人工处理 */
      }

      if (CONTROL_IsRunning()) trip_pending = 0;
    }

    /* OLED 实时值：每 100 ms 刷一次
     * 取未滤波的瞬时值（CONTROL_GetNowVout_mV / GetNowIout_mA），和 FireWater 上传一致；
     * 低通那套整数写法读数会恒偏小十几毫安，所以显示不再走低通。
     * 定宽格式直接覆盖，不重影，不需要清屏 */
    if ((HAL_GetTick() - last_oled) >= 100U)
    {
      static uint8_t shown_on = 0xFF;
      uint8_t on = CONTROL_IsRunning();

      last_oled = HAL_GetTick();

      if (on != shown_on)                       /* 开关状态只在变化时写 */
      {
        shown_on = on;
        OLED_ShowString(42, 2, on ? "ON " : "OFF");
      }
      OLED_ShowVoltage(42, 3, CONTROL_GetNowVout_mV());
      OLED_ShowCurrent(42, 4, CONTROL_GetNowIout_mA());
    }

    HAL_Delay(1);
  }
}
