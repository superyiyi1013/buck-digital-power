/****************************************************************************************
  * @file    KEY.c
  * @brief   按键驱动 —— EXTI中断方式（F103版）
  * @原理：按下产生下降沿 -> 记录时刻；松开产生上升沿 -> 按时长判定短/长按
  *        20ms内重复边沿视为抖动忽略，判定结果缓存进事件队列
*****************************************************************************************/

#include "KEY.h"

static GPIO_TypeDef * const key_port[KEY_COUNT] = { GPIOB, GPIOB, GPIOA };
static const uint16_t       key_pin[KEY_COUNT]  = { GPIO_PIN_1, GPIO_PIN_0, GPIO_PIN_5 };

static volatile uint32_t t_press[KEY_COUNT]  = {0};
static volatile uint32_t t_edge[KEY_COUNT]   = {0};
static volatile uint8_t  pressed[KEY_COUNT]  = {0};
static volatile uint8_t  evt_queue[KEY_COUNT] = {0};

void KEY_Init(void)
{
	GPIO_InitTypeDef GPIO_InitStruct = {0};

	__HAL_RCC_GPIOA_CLK_ENABLE();
	__HAL_RCC_GPIOB_CLK_ENABLE();

	/* SW1=PB1 SW2=PB0：双边沿中断 + 上拉 */
	GPIO_InitStruct.Pin  = GPIO_PIN_1 | GPIO_PIN_0;
	GPIO_InitStruct.Mode = GPIO_MODE_IT_RISING_FALLING;
	GPIO_InitStruct.Pull = GPIO_PULLUP;
	HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

	/* SW3=PA5 */
	GPIO_InitStruct.Pin  = GPIO_PIN_5;
	HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

	HAL_NVIC_SetPriority(EXTI0_IRQn, 2, 0);
	HAL_NVIC_EnableIRQ(EXTI0_IRQn);
	HAL_NVIC_SetPriority(EXTI1_IRQn, 2, 0);
	HAL_NVIC_EnableIRQ(EXTI1_IRQn);
	HAL_NVIC_SetPriority(EXTI9_5_IRQn, 2, 0);
	HAL_NVIC_EnableIRQ(EXTI9_5_IRQn);
}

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

/*------------------------- ISR内的消抖与判定 -------------------------*/
static void KEY_HandleLine(uint8_t id)
{
	uint32_t now = HAL_GetTick();

	if (HAL_GPIO_ReadPin(key_port[id], key_pin[id]) == GPIO_PIN_RESET)
	{
		if ((pressed[id] == 0) && (now - t_edge[id] > 20))
		{
			pressed[id]  = 1;
			t_press[id]  = now;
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
				pressed[id]   = 0;
			}
		}
	}
	t_edge[id] = now;
}

/*------------------------- HAL EXTI回调 -------------------------*/
void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin)
{
	if      (GPIO_Pin == GPIO_PIN_1) KEY_HandleLine(KEY_SW1);
	else if (GPIO_Pin == GPIO_PIN_0) KEY_HandleLine(KEY_SW2);
	else if (GPIO_Pin == GPIO_PIN_5) KEY_HandleLine(KEY_SW3);
}

/*------------------------- 中断向量 -------------------------*/
void EXTI0_IRQHandler(void)
{
	if (__HAL_GPIO_EXTI_GET_IT(GPIO_PIN_0)) HAL_GPIO_EXTI_IRQHandler(GPIO_PIN_0);
}

void EXTI1_IRQHandler(void)
{
	if (__HAL_GPIO_EXTI_GET_IT(GPIO_PIN_1)) HAL_GPIO_EXTI_IRQHandler(GPIO_PIN_1);
}

void EXTI9_5_IRQHandler(void)
{
	if (__HAL_GPIO_EXTI_GET_IT(GPIO_PIN_5)) HAL_GPIO_EXTI_IRQHandler(GPIO_PIN_5);
}
