#ifndef __BSP_OLED_H
#define __BSP_OLED_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---------- BSP 层 OLED 设备语义（0.96" SSD1306，128x64，I2C1：PB6=SCL / PB7=SDA）----------
   本层是"唯一允许直接调 HAL_I2C 的业务层"——实现上经 BSP/oled/ssd1306.c（它内部调 HAL）。
   不做业务判断：显示什么内容、翻页策略是 Core/Service 的事。

   坐标约定：x 为像素列（0..127），y 为像素行（0..63）。
   颜色约定：0=黑（清像素），非 0=白（置像素），与 SSD1306_COLOR 一致。
   所有绘图只改 RAM 显存，调用 Refresh/RefreshDMA 才上屏。 */

/* 初始化 SSD1306（I2C1 已由 MX_I2C1_Init() 配好，本函数只做屏的上电序列）。 */
void BSP_OLED_Init(void);

/* 测试用状态查询：0x3C 探测 / 上电序列是否完成 / I2C 错误统计。 */
uint8_t  BSP_OLED_Probe(void);
uint8_t  BSP_OLED_IsReady(void);
uint32_t BSP_OLED_GetErrorCount(void);
uint8_t  BSP_OLED_GetLastError(void);
void     BSP_OLED_ClearErrors(void);

/* 全屏清空（只清显存缓冲，配合绘图/Refresh 使用）。 */
void BSP_OLED_Clear(void);

/* 在 (x,y) 写字符串（ASCII，7x10 字体；出界自动截断）。 */
void BSP_OLED_ShowString(uint8_t x, uint8_t y, const char *str);

/* 同上，6x8 字体（动画页文本区用，节省高度）。 */
void BSP_OLED_ShowStringSmall(uint8_t x, uint8_t y, const char *str);

/* 同上，11x18 大字（电压页用）。 */
void BSP_OLED_ShowStringLarge(uint8_t x, uint8_t y, const char *str);

void BSP_OLED_DrawPixel(uint8_t x, uint8_t y, uint8_t color);
void BSP_OLED_DrawLine(uint8_t x1, uint8_t y1, uint8_t x2, uint8_t y2, uint8_t color);
void BSP_OLED_DrawRect(uint8_t x1, uint8_t y1, uint8_t x2, uint8_t y2, uint8_t color);
void BSP_OLED_FillRect(uint8_t x1, uint8_t y1, uint8_t x2, uint8_t y2, uint8_t color);
void BSP_OLED_DrawCircle(uint8_t x, uint8_t y, uint8_t r, uint8_t color);
void BSP_OLED_FillCircle(uint8_t x, uint8_t y, uint8_t r, uint8_t color);

/* 画单色位图（行优先、MSB 在前；中文点阵资源用这个函数上屏）。 */
void BSP_OLED_DrawBitmap(uint8_t x, uint8_t y, const uint8_t *bitmap,
                         uint8_t w, uint8_t h, uint8_t color);

/* 把显存缓冲整屏刷到屏幕（阻塞，约 25ms @400kHz；静态页/初始化用）。 */
void BSP_OLED_Refresh(void);

/* 整帧 DMA 推送：总线空闲才启动，启动成功返回 1，忙返回 0（不阻塞）。
   水平寻址整窗 + 1024B 一次搬运，传输结束自动回卷到 (0,0)。 */
uint8_t BSP_OLED_RefreshDMA(void);

/* 非 0 表示上一帧 I2C 传输尚未结束。 */
uint8_t BSP_OLED_IsBusy(void);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_OLED_H */
