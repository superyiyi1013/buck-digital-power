#ifndef __OLED_H__
#define __OLED_H__

/****************************************************************************************
  * @file    OLED.h
  * @brief   SH1106 OLED(1.3寸 128x64)驱动 —— 软件模拟I2C
  * @硬件连接（新原理图 J4 XH2.54-4P）：
  *   OLED_SDA -> PB8   板上R49 10k上拉
  *   OLED_SCL -> PB9   板上R50 10k上拉
  *   模块地址 0x78（7位地址0x3C）
  * @说明：引脚在OLED_Init()里重新配置为开漏输出，不依赖CubeMX的GPIO配置
*****************************************************************************************/

#include "stm32f1xx_hal.h"

void OLED_Init(void);                                        //初始化，上电调用一次
void OLED_Clear(void);                                       //清屏
void OLED_ClearLine(uint8_t page);                           //清空某一页，刷新前用
void OLED_ShowChar(uint8_t x, uint8_t page, char ch);        //x:0~122像素  page:0~7页
void OLED_ShowString(uint8_t x, uint8_t page, const char *str);
void OLED_ShowNum(uint8_t x, uint8_t page, int32_t num, uint8_t len);   //右对齐显示整数
void OLED_ShowVoltage(uint8_t x, uint8_t page, uint32_t mv); //毫伏 -> "12.34V"
void OLED_ShowCurrent(uint8_t x, uint8_t page, uint32_t ma); //毫安 -> "0.512A"

#endif
