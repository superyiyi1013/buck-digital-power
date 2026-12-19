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

/* 字体编号（BSP_OLED_ShowStringEx 的 font 参数） */
#define BSP_OLED_FONT_6X8    0U
#define BSP_OLED_FONT_7X10   1U
#define BSP_OLED_FONT_11X18  2U

/* 初始化 SSD1306（I2C1 已由 MX_I2C1_Init() 配好，本函数只做屏的上电序列）。 */
void BSP_OLED_Init(void);

/* 设置对比度（0..255）；P2 设定页 BRIGHT 1..5 映射后调用。 */
void BSP_OLED_SetContrast(uint8_t value);

/* 1 = 屏初始化成功；0 = 无屏/探测失败（UI 停止刷新并降级）。 */
uint8_t BSP_OLED_IsReady(void);

/* 探测屏是否在线（一次地址应答，约几毫秒）；1=在线，0=无屏。
 * 供 UI 无屏重试路径先探测再 Init，避免每次都做完整上电序列。 */
uint8_t BSP_OLED_Probe(void);

/* I2C 错误回调累计次数（HAL_I2C_ErrorCallback 内递增）。 */
uint32_t BSP_OLED_GetErrorCount(void);

/* 全屏清空（只清显存缓冲，配合绘图/Refresh 使用）。 */
void BSP_OLED_Clear(void);

/* 通用写字：font 取 BSP_OLED_FONT_*；color 0=黑字（反白块上用），1=白字。
 * 字符框内背景像素会被写成 !color，因此可直接覆盖旧内容。 */
void BSP_OLED_ShowStringEx(uint8_t x, uint8_t y, const char *str, uint8_t font, uint8_t color);

/* 对显存矩形做 XOR 反显（坐标须合法：x2<128、y2<64、x1<=x2、y1<=y2）。 */
void BSP_OLED_InvertRect(uint8_t x1, uint8_t y1, uint8_t x2, uint8_t y2);

void BSP_OLED_DrawLine(uint8_t x1, uint8_t y1, uint8_t x2, uint8_t y2, uint8_t color);
void BSP_OLED_DrawRect(uint8_t x1, uint8_t y1, uint8_t x2, uint8_t y2, uint8_t color);
void BSP_OLED_FillRect(uint8_t x1, uint8_t y1, uint8_t x2, uint8_t y2, uint8_t color);

/* 整帧 DMA 推送：总线空闲才启动，启动成功返回 1，忙返回 0（不阻塞）。
   水平寻址整窗 + 1024B 一次搬运，传输结束自动回卷到 (0,0)。 */
uint8_t BSP_OLED_RefreshDMA(void);

/* 脏页区间 DMA 刷新：仅推送内容变化的连续页区间；0=无脏页未启动，1=已启动。
   SSD1306_USE_DIRTY_DMA=0 时直接转调整帧 BSP_OLED_RefreshDMA()。 */
uint8_t BSP_OLED_RefreshDirtyDMA(void);

/* 强制下次脏区间刷新推送整帧（清屏/换页/恢复后调用）。 */
void BSP_OLED_MarkAllDirty(void);

/* 非 0 表示上一帧 I2C 传输尚未结束。 */
uint8_t BSP_OLED_IsBusy(void);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_OLED_H */
