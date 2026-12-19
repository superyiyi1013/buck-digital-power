/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    ssd1306_conf.h
  * @brief   SSD1306 驱动私有配置（模板值：F1 + 硬件 I2C1 + PB6/PB7 + 0x3C）。
  ******************************************************************************
  */
/* USER CODE END Header */
#ifndef __SSD1306_CONF_H__
#define __SSD1306_CONF_H__

/* 芯片家族 */
#define STM32F1

/* 总线选择 */
#define SSD1306_USE_I2C

/* I2C 配置：对应 Core/Src/i2c.c 里的 hi2c1（PB6=SCL / PB7=SDA） */
#define SSD1306_I2C_PORT        hi2c1
#define SSD1306_I2C_ADDR        (0x3C << 1)

/* 屏幕尺寸：0.96 寸 128x64 */
#define SSD1306_WIDTH           128
#define SSD1306_HEIGHT          64

/* 只编入需要的字库（节省 Flash） */
#define SSD1306_INCLUDE_FONT_6x8
#define SSD1306_INCLUDE_FONT_7x10
#define SSD1306_INCLUDE_FONT_11x18

/* 刷新方式：1=脏页区间 DMA（仅推送变化页，需 1024 B 镜像）；0=整帧 DMA 回退 */
#define SSD1306_USE_DIRTY_DMA   1

#endif /* __SSD1306_CONF_H__ */
