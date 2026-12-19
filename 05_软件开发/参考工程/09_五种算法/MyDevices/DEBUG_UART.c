/****************************************************************************************
  * @file    DEBUG_UART.c
  * @brief   USART1调试串口（F103版）：printf重定向 + 中断行接收 + DMA发送
  * @硬件：PA9=USART1_TX  PA10=USART1_RX  115200 8N1，全手工配置不依赖CubeMX
  * @注意：本文件内提供USART1_IRQHandler和DMA1_Channel4_IRQHandler。
  *        若以后在CubeMX里勾选了对应中断，请删除本文件末尾的中断函数，避免重复定义。
*****************************************************************************************/

#include "DEBUG_UART.h"
#include <stdio.h>
#include <string.h>

static UART_HandleTypeDef huart1;
static DMA_HandleTypeDef  hdma_usart1_tx;      //USART1_TX固定DMA1_Channel4（F1无DMAMUX）
static volatile uint8_t   tx_busy = 0;         //1=DMA发送进行中

static   uint8_t  rx_byte;
static   uint16_t rx_idx = 0;
char     g_uart_rx_buf[UART_RX_BUF_SIZE];
volatile uint8_t g_uart_rx_done = 0;

void DEBUG_UART_Init(void)
{
	GPIO_InitTypeDef GPIO_InitStruct = {0};

	__HAL_RCC_USART1_CLK_ENABLE();
	__HAL_RCC_GPIOA_CLK_ENABLE();
	__HAL_RCC_DMA1_CLK_ENABLE();

	/* PA9=TX复用推挽，PA10=RX上拉输入 */
	GPIO_InitStruct.Pin   = GPIO_PIN_9;
	GPIO_InitStruct.Mode  = GPIO_MODE_AF_PP;
	GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_HIGH;
	HAL_GPIO_Init(GPIOA,&GPIO_InitStruct);
	GPIO_InitStruct.Pin   = GPIO_PIN_10;
	GPIO_InitStruct.Mode  = GPIO_MODE_INPUT;
	GPIO_InitStruct.Pull  = GPIO_PULLUP;
	HAL_GPIO_Init(GPIOA,&GPIO_InitStruct);

	huart1.Instance          = USART1;
	huart1.Init.BaudRate     = 115200;
	huart1.Init.WordLength   = UART_WORDLENGTH_8B;
	huart1.Init.StopBits     = UART_STOPBITS_1;
	huart1.Init.Parity       = UART_PARITY_NONE;
	huart1.Init.Mode         = UART_MODE_TX_RX;
	huart1.Init.HwFlowCtl    = UART_HWCONTROL_NONE;
	huart1.Init.OverSampling = UART_OVERSAMPLING_16;
	HAL_UART_Init(&huart1);

	HAL_NVIC_SetPriority(USART1_IRQn, 3, 0);
	HAL_NVIC_EnableIRQ(USART1_IRQn);
	HAL_UART_Receive_IT(&huart1, &rx_byte, 1);   //启动单字节中断接收

	/* USART1_TX DMA：F1固定DMA1_Channel4 */
	hdma_usart1_tx.Instance                 = DMA1_Channel4;
	hdma_usart1_tx.Init.Direction           = DMA_MEMORY_TO_PERIPH;
	hdma_usart1_tx.Init.PeriphInc           = DMA_PINC_DISABLE;
	hdma_usart1_tx.Init.MemInc              = DMA_MINC_ENABLE;
	hdma_usart1_tx.Init.PeriphDataAlignment = DMA_PDATAALIGN_BYTE;
	hdma_usart1_tx.Init.MemDataAlignment    = DMA_MDATAALIGN_BYTE;
	hdma_usart1_tx.Init.Mode                = DMA_NORMAL;
	hdma_usart1_tx.Init.Priority            = DMA_PRIORITY_LOW;
	HAL_DMA_Init(&hdma_usart1_tx);
	__HAL_LINKDMA(&huart1, hdmatx, hdma_usart1_tx);
	HAL_NVIC_SetPriority(DMA1_Channel4_IRQn, 3, 0);   //低优先级，绝不干扰控制环
	HAL_NVIC_EnableIRQ(DMA1_Channel4_IRQn);
}

void DEBUG_UART_SendString(const char *str)
{
	DEBUG_UART_WaitTxIdle();                 //避免和DMA发送打架
	HAL_UART_Transmit(&huart1, (uint8_t *)str, (uint16_t)strlen(str), 1000);
}

/*------------------------- DMA发送 -------------------------*/
uint8_t DEBUG_UART_SendDMA(const uint8_t *buf, uint16_t len)
{
	if (tx_busy || huart1.gState != HAL_UART_STATE_READY)
		return 0;                            //上一包还没发完，丢弃本包
	tx_busy = 1;
	if (HAL_UART_Transmit_DMA(&huart1, (uint8_t *)buf, len) != HAL_OK)
	{
		tx_busy = 0;
		return 0;
	}
	return 1;
}

void DEBUG_UART_WaitTxIdle(void)
{
	uint32_t t0 = HAL_GetTick();
	while (tx_busy && (HAL_GetTick() - t0) < 50u) { }   //有界等待
}

void HAL_UART_TxCpltCallback(UART_HandleTypeDef *huart)
{
	if (huart->Instance == USART1) tx_busy = 0;
}

void HAL_UART_ErrorCallback(UART_HandleTypeDef *huart)
{
	if (huart->Instance == USART1) tx_busy = 0;         //出错也要解锁，否则永久丢包
}

/*------------------------- printf重定向 -------------------------*/
#ifdef __MICROLIB

int fputc(int ch, FILE *f)
{
	DEBUG_UART_WaitTxIdle();
	HAL_UART_Transmit(&huart1, (uint8_t *)&ch, 1, 100);
	return ch;
}

#else

#pragma import(__use_no_semihosting)             //声明不使用半主机

struct __FILE { int handle; };
FILE __stdout;
FILE __stdin;

void _sys_exit(int x) { (void)x; }
void _ttywrch(int ch) { (void)ch; }

int fputc(int ch, FILE *f)
{
	DEBUG_UART_WaitTxIdle();
	HAL_UART_Transmit(&huart1, (uint8_t *)&ch, 1, 100);
	return ch;
}

#endif

/*------------------------- 接收回调：按行缓冲 -------------------------*/
void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)
{
	if (huart->Instance == USART1)
	{
		if (rx_byte == '\r' || rx_byte == '\n')
		{
			if (rx_idx > 0)
			{
				g_uart_rx_buf[rx_idx] = 0;
				g_uart_rx_done = 1;
				rx_idx = 0;
			}
		}
		else if (rx_idx < UART_RX_BUF_SIZE - 1)
		{
			g_uart_rx_buf[rx_idx++] = rx_byte;
		}
		HAL_UART_Receive_IT(&huart1, &rx_byte, 1);  //重新挂接收
	}
}

/*------------------------- 中断向量 -------------------------*/
void USART1_IRQHandler(void)
{
	HAL_UART_IRQHandler(&huart1);
}

void DMA1_Channel4_IRQHandler(void)
{
	HAL_DMA_IRQHandler(&hdma_usart1_tx);
}
