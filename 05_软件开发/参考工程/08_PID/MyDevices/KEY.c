#include "KEY.h"

/****************************************************************************************
  * @file    KEY.c
  * @brief   按键驱动（F103C8T6 控制板）：只使用 SW2=PB0、SW3=PA5，均低电平有效
  * @说明：1) KEY_Scan()   轮询方式，带 20 ms 消抖，返回 1 表示检测到一次按下
  *        2) KEY_Init()   中断方式，配置双边沿 EXTI，中断里区分短按/长按
  *        3) KEY_GetEvent() 取中断方式产生的事件，取走后自动清零
  *        两种方式源码都在本文件，编译时用 KEY_BASIC_POLL 宏二选一。
*****************************************************************************************/

/* 按键索引到端口的映射表：改硬件只需改这张表 */
static GPIO_TypeDef * const key_port[KEY_COUNT] = { GPIOB, GPIOA };
static const uint16_t       key_pin[KEY_COUNT]  = { GPIO_PIN_0, GPIO_PIN_5 };

/* 中断方式使用的状态量：按下时刻、最后一次边沿时刻、按下标志、事件队列 */
static volatile uint32_t t_press[KEY_COUNT]  = {0};
static volatile uint32_t t_edge[KEY_COUNT]   = {0};
static volatile uint8_t  pressed[KEY_COUNT]  = {0};
static volatile uint8_t  evt_queue[KEY_COUNT] = {0};

/* 按键初始化（中断方式）
 * 1) 打开 GPIOA/GPIOB 时钟
 * 2) 把引脚配成双边沿触发中断，并打开内部上拉（按键另一端接 GND，松开时靠上拉拉高）
 * 3) 在 NVIC 中使能 EXTI0（PB0）和 EXTI9_5（PA5）两条中断线
 * 若只用轮询方式，本函数可以只保留时钟和上拉输入配置 */
void KEY_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};

  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();

  /* SW2=PB0：双边沿中断 + 内部上拉 */
  GPIO_InitStruct.Pin  = GPIO_PIN_0;
  GPIO_InitStruct.Mode = GPIO_MODE_IT_RISING_FALLING;  /* 上升沿和下降沿都进中断 */
  GPIO_InitStruct.Pull = GPIO_PULLUP;                  /* 内部上拉约 40k，松开读到高电平 */
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

  /* SW3=PA5：共用同一套参数，只换端口和引脚 */
  GPIO_InitStruct.Pin  = GPIO_PIN_5;
  HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

  /* PB0 走 EXTI0，PA5 走 EXTI9_5，两条线各自使能 */
  HAL_NVIC_SetPriority(EXTI0_IRQn, 2, 0);
  HAL_NVIC_EnableIRQ(EXTI0_IRQn);
  HAL_NVIC_SetPriority(EXTI9_5_IRQn, 2, 0);
  HAL_NVIC_EnableIRQ(EXTI9_5_IRQn);
}

/* 取出中断方式记录的事件：KEY_EVT_SHORT / KEY_EVT_LONG / KEY_EVT_NONE
 * 关中断保护，避免读改过程中被 EXTI 打断；取走后清零，保证一次按下只处理一次 */
uint8_t KEY_GetEvent(uint8_t id)
{
  uint8_t e;
  if (id >= KEY_COUNT) return KEY_EVT_NONE;
  __disable_irq();
  e = evt_queue[id];
  evt_queue[id] = KEY_EVT_NONE;
  __enable_irq();
  return e;
}

/* 轮询方式读键：检测到一次"按下"返回 1，否则返回 0
 * 用静态变量 last[] 记住上一次电平，只在"高→低"的瞬间判定为按下；
 * 延时 20 ms 后复测，电平仍为低才确认，滤掉机械抖动 */
uint8_t KEY_Scan(uint8_t id)
{
  static uint8_t last[KEY_COUNT] = {1, 1};
  uint8_t now;

  if (id >= KEY_COUNT) return 0;
  now = (HAL_GPIO_ReadPin(key_port[id], key_pin[id]) == GPIO_PIN_SET) ? 1 : 0;

  if (last[id] && !now)                    /* 下降沿：上次高、这次低 */
  {
    HAL_Delay(20);                         /* 消抖：等抖动结束再确认 */
    if (HAL_GPIO_ReadPin(key_port[id], key_pin[id]) == GPIO_PIN_RESET)
    {
      last[id] = 0;
      return 1;
    }
  }
  if (now) last[id] = 1;
  return 0;
}

/* EXTI 中断里的公共处理：按下记时刻，松开算时长
 * 按下持续时间 ≥ 800 ms 判为长按，否则判为短按；
 * 20 ms 内的重复边沿直接忽略，起到软件消抖作用 */
static void KEY_HandleLine(uint8_t id)
{
  uint32_t now = HAL_GetTick();

  if (HAL_GPIO_ReadPin(key_port[id], key_pin[id]) == GPIO_PIN_RESET)
  {
    if ((pressed[id] == 0) && (now - t_edge[id] > 20))
    {
      pressed[id] = 1;                     /* 记录按下时刻，等松开时算时长 */
      t_press[id] = now;
    }
  }
  else
  {
    if (pressed[id])
    {
      uint32_t dt = now - t_press[id];
      if (dt >= 20)
      {
        evt_queue[id] = (dt >= 800) ? KEY_EVT_LONG : KEY_EVT_SHORT;
        pressed[id] = 0;
      }
    }
  }
  t_edge[id] = now;
}

/* HAL 的 EXTI 回调：按引脚号分派到对应的按键 */
void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin)
{
  if      (GPIO_Pin == GPIO_PIN_0) KEY_HandleLine(KEY_SW2);
  else if (GPIO_Pin == GPIO_PIN_5) KEY_HandleLine(KEY_SW3);
}

/* EXTI0 中断服务函数：清标志后交给 HAL 统一处理 */
void EXTI0_IRQHandler(void)
{
  if (__HAL_GPIO_EXTI_GET_IT(GPIO_PIN_0)) HAL_GPIO_EXTI_IRQHandler(GPIO_PIN_0);
}

/* EXTI9_5 中断服务函数：PA5 的 5 号引脚落在这条共享中断线上 */
void EXTI9_5_IRQHandler(void)
{
  if (__HAL_GPIO_EXTI_GET_IT(GPIO_PIN_5)) HAL_GPIO_EXTI_IRQHandler(GPIO_PIN_5);
}
