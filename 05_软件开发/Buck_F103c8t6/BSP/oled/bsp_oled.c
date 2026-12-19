#include "bsp_oled.h"
#include "ssd1306.h"
#include "ssd1306_fonts.h"
#include "i2c.h"

/* ---------- BSP 层 OLED：ssd1306 第三方驱动的薄封装 ----------
   层次说明：BSP/oled/ssd1306.c 是第三方芯片驱动（内部调 HAL_I2C，属板级层）；
   本文件把它包装成本板设备语义（Init/Clear/ShowString/绘图/刷新），
   并固定本板参数：I2C1、地址 0x3C（见 BSP/oled/ssd1306_conf.h）。 */

static volatile uint32_t s_error_count;

void BSP_OLED_Init(void)
{
    ssd1306_Init();                     /* 上电序列 + 清屏 + 整屏刷新，全在驱动里 */
}

void BSP_OLED_SetContrast(uint8_t value)
{
    ssd1306_SetContrast(value);
}

uint8_t BSP_OLED_IsReady(void)
{
    return ssd1306_IsInitialized();
}

/* 探测屏是否在线：一次 I2C 地址应答（约几毫秒），不写显存。
 * 无屏重试路径用它先确认设备存在，再决定是否做完整 Init。 */
uint8_t BSP_OLED_Probe(void)
{
    return (HAL_I2C_IsDeviceReady(&hi2c1, SSD1306_I2C_ADDR, 1U, 5U) == HAL_OK) ? 1U : 0U;
}

uint32_t BSP_OLED_GetErrorCount(void)
{
    return s_error_count;
}

/* I2C 错误回调（ER 中断上下文）：只累计次数，不重试、不清屏；由 UI 决定降级。 */
void HAL_I2C_ErrorCallback(I2C_HandleTypeDef *h)
{
    if ((h != 0) && (h->Instance == I2C1)) {
        s_error_count++;
    }
}

/* HAL 的 I2C DMA 发送完成后，靠 BTF 事件在 EV 中断里生成 STOP 并把状态置回
 * READY；仅使能 ER 中断会让总线停在 BUSY、HAL 状态永不复位。 */
void I2C1_EV_IRQHandler(void)
{
    HAL_I2C_EV_IRQHandler(&hi2c1);
}

void BSP_OLED_Clear(void)
{
    ssd1306_Fill(Black);
}

void BSP_OLED_ShowStringEx(uint8_t x, uint8_t y, const char *str, uint8_t font, uint8_t color)
{
    static const SSD1306_Font_t *const s_fonts[3] = { &Font_6x8, &Font_7x10, &Font_11x18 };
    const SSD1306_Font_t *f;

    f = (font <= BSP_OLED_FONT_11X18) ? s_fonts[font] : &Font_7x10;
    ssd1306_SetCursor(x, y);
    (void)ssd1306_WriteString((char *)str, *f, (color != 0U) ? White : Black);
}

void BSP_OLED_InvertRect(uint8_t x1, uint8_t y1, uint8_t x2, uint8_t y2)
{
    (void)ssd1306_InvertRectangle(x1, y1, x2, y2);
}

void BSP_OLED_DrawLine(uint8_t x1, uint8_t y1, uint8_t x2, uint8_t y2, uint8_t color)
{
    ssd1306_Line(x1, y1, x2, y2, (color != 0u) ? White : Black);
}

void BSP_OLED_DrawRect(uint8_t x1, uint8_t y1, uint8_t x2, uint8_t y2, uint8_t color)
{
    ssd1306_DrawRectangle(x1, y1, x2, y2, (color != 0u) ? White : Black);
}

void BSP_OLED_FillRect(uint8_t x1, uint8_t y1, uint8_t x2, uint8_t y2, uint8_t color)
{
    ssd1306_FillRectangle(x1, y1, x2, y2, (color != 0u) ? White : Black);
}

uint8_t BSP_OLED_RefreshDMA(void)
{
    return ssd1306_UpdateScreenDMA();
}

uint8_t BSP_OLED_RefreshDirtyDMA(void)
{
#if SSD1306_USE_DIRTY_DMA
    return ssd1306_UpdateDirtyDMA();
#else
    return BSP_OLED_RefreshDMA();
#endif
}

void BSP_OLED_MarkAllDirty(void)
{
    ssd1306_MarkAllDirty();
}

uint8_t BSP_OLED_IsBusy(void)
{
    return ssd1306_IsBusy();
}
