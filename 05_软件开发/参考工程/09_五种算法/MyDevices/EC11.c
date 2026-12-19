/****************************************************************************************
  * @file    EC11.c
  * @brief   EC11旋转编码器 —— TIM4 1ms定时采样 + 正交状态机软件解码
  * @F103：PA6=EC11A PA7=EC11B（TIM4仅作1kHz时基，不用引脚）
  * @原理：AB相电平组成2bit状态，状态跳变查表得±1脉冲，累计满一格输出。
  *        1kHz采样对手拧编码器过采样10倍以上，抖动产生的非法跳变查表为0，
  *        来回抖动正负抵消，天然抗抖。
  * @注意：1) 本文件内提供了TIM4_IRQHandler和HAL_TIM_PeriodElapsedCallback。
  *           若工程里其它地方也用到这两个函数，请合并为一处，避免重复定义。
  *        2) 解码在中断里完成，耗时约1us，不影响其它任务。
*****************************************************************************************/

#include "EC11.h"

static TIM_HandleTypeDef htim4;

static volatile int16_t pulse_acc = 0;    //正交脉冲累计(满EC11_COUNTS_PER_DETENT为1格)
static volatile int16_t detents   = 0;    //累计格数，等待主程序取走

/* 正交解码查找表：(旧状态<<2)|新状态 -> -1/0/+1 */
static const int8_t qdec_tab[16] = {
	 0, -1,  1,  0,
	 1,  0,  0, -1,
	-1,  0,  0,  1,
	 0,  1, -1,  0
};

void EC11_Init(void)
{
	GPIO_InitTypeDef        GPIO_InitStruct = {0};
	TIM_MasterConfigTypeDef sMasterConfig   = {0};

	__HAL_RCC_GPIOA_CLK_ENABLE();
	__HAL_RCC_GPIOB_CLK_ENABLE();
	__HAL_RCC_TIM4_CLK_ENABLE();

	/* EC11A/EC11B/SW1 全部配置上拉输入 */
	GPIO_InitStruct.Pin   = EC11_PIN_A | EC11_PIN_B | EC11_KEY_PIN;
	GPIO_InitStruct.Mode  = GPIO_MODE_INPUT;
	GPIO_InitStruct.Pull  = GPIO_PULLUP;
	GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
	HAL_GPIO_Init(EC11_GPIO_PORT, &GPIO_InitStruct);

	/* TIM4：72MHz / (719+1) / (99+1) = 1kHz 更新中断（F103C8无TIM6，改用TIM4） */
	htim4.Instance               = TIM4;
	htim4.Init.Prescaler         = 719;
	htim4.Init.CounterMode       = TIM_COUNTERMODE_UP;
	htim4.Init.Period            = 99;
	htim4.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
	HAL_TIM_Base_Init(&htim4);

	sMasterConfig.MasterOutputTrigger = TIM_TRGO_RESET;
	sMasterConfig.MasterSlaveMode     = TIM_MASTERSLAVEMODE_DISABLE;
	HAL_TIMEx_MasterConfigSynchronization(&htim4, &sMasterConfig);

	HAL_NVIC_SetPriority(TIM4_IRQn, 3, 0);
	HAL_NVIC_EnableIRQ(TIM4_IRQn);
	HAL_TIM_Base_Start_IT(&htim4);
}

int16_t EC11_GetDetentDelta(void)
{
	int16_t d;
	__disable_irq();
	d       = detents;
	detents = 0;
	__enable_irq();
#if EC11_DIR_INVERT
	d = -d;
#endif
	return d;
}

/*------------------------- TIM4更新中断回调：1ms一次 -------------------------*/
void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
	static uint8_t old_ab = 3;

	if (htim->Instance == TIM4)
	{
		uint8_t a = (HAL_GPIO_ReadPin(EC11_GPIO_PORT, EC11_PIN_A) == GPIO_PIN_SET) ? 1 : 0;
		uint8_t b = (HAL_GPIO_ReadPin(EC11_GPIO_PORT, EC11_PIN_B) == GPIO_PIN_SET) ? 1 : 0;
		uint8_t new_ab = (uint8_t)((a << 1) | b);

		pulse_acc += qdec_tab[(old_ab << 2) | new_ab];
		old_ab = new_ab;

		if (pulse_acc >= EC11_COUNTS_PER_DETENT)
		{
			pulse_acc -= EC11_COUNTS_PER_DETENT;
			detents++;
		}
		else if (pulse_acc <= -EC11_COUNTS_PER_DETENT)
		{
			pulse_acc += EC11_COUNTS_PER_DETENT;
			detents--;
		}
	}
}

/*------------------------- 中断向量（CubeMX未生成，在此提供） -------------------------*/
void TIM4_IRQHandler(void)
{
	HAL_TIM_IRQHandler(&htim4);
}

/*------------------------- SW1按键(查询式，兼容保留) -------------------------*/
uint8_t EC11_KeyEvent(void)
{
	static uint8_t  state = 0;
	static uint32_t t0    = 0;
	uint32_t        dt;

	if (HAL_GPIO_ReadPin(EC11_KEY_PORT, EC11_KEY_PIN) == GPIO_PIN_RESET)
	{
		if (state == 0) { state = 1; t0 = HAL_GetTick(); }
	}
	else if (state == 1)
	{
		state = 0;
		dt = HAL_GetTick() - t0;
		if (dt >= 20 && dt < 800) return 1;
		if (dt >= 800)            return 2;
	}
	return 0;
}
