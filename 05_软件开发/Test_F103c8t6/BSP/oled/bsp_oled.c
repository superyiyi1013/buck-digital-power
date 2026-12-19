#include "bsp_oled.h"
#include "ssd1306.h"
#include "ssd1306_fonts.h"

/* ---------- BSP 层 OLED：ssd1306 第三方驱动的薄封装 ----------
   层次说明：BSP/oled/ssd1306.c 是第三方芯片驱动（内部调 HAL_I2C，属板级层）；
   本文件把它包装成本板设备语义（Init/Clear/ShowString/绘图/刷新），
   并固定本板参数：I2C1、地址 0x3C（见 BSP/oled/ssd1306_conf.h）。 */

void BSP_OLED_Init(void)
{
    ssd1306_Init();                     /* 上电序列 + 清屏 + 整屏刷新，全在驱动里 */
}

uint8_t BSP_OLED_Probe(void)
{
    return ssd1306_Probe();
}

uint8_t BSP_OLED_IsReady(void)
{
    return ssd1306_IsInitialized();
}

uint32_t BSP_OLED_GetErrorCount(void)
{
    return ssd1306_GetErrorCount();
}

uint8_t BSP_OLED_GetLastError(void)
{
    return ssd1306_GetLastError();
}

void BSP_OLED_ClearErrors(void)
{
    ssd1306_ClearErrorCount();
}

void BSP_OLED_Clear(void)
{
    ssd1306_Fill(Black);
}

void BSP_OLED_ShowString(uint8_t x, uint8_t y, const char *str)
{
    if (str == 0) {
        return;
    }
    ssd1306_SetCursor(x, y);
    (void)ssd1306_WriteString((char *)str, Font_7x10, White);
}

void BSP_OLED_ShowStringSmall(uint8_t x, uint8_t y, const char *str)
{
    if (str == 0) {
        return;
    }
    ssd1306_SetCursor(x, y);
    (void)ssd1306_WriteString((char *)str, Font_6x8, White);
}

void BSP_OLED_ShowStringLarge(uint8_t x, uint8_t y, const char *str)
{
    if (str == 0) {
        return;
    }
    ssd1306_SetCursor(x, y);
    (void)ssd1306_WriteString((char *)str, Font_11x18, White);
}

void BSP_OLED_DrawPixel(uint8_t x, uint8_t y, uint8_t color)
{
    ssd1306_DrawPixel(x, y, (color != 0u) ? White : Black);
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

void BSP_OLED_DrawCircle(uint8_t x, uint8_t y, uint8_t r, uint8_t color)
{
    ssd1306_DrawCircle(x, y, r, (color != 0u) ? White : Black);
}

void BSP_OLED_FillCircle(uint8_t x, uint8_t y, uint8_t r, uint8_t color)
{
    ssd1306_FillCircle(x, y, r, (color != 0u) ? White : Black);
}

void BSP_OLED_DrawBitmap(uint8_t x, uint8_t y, const uint8_t *bitmap,
                         uint8_t w, uint8_t h, uint8_t color)
{
    if (bitmap == 0) {
        return;
    }
    ssd1306_DrawBitmap(x, y, bitmap, w, h, (color != 0u) ? White : Black);
}

void BSP_OLED_Refresh(void)
{
    ssd1306_UpdateScreen();
}

uint8_t BSP_OLED_RefreshDMA(void)
{
    return ssd1306_UpdateScreenDMA();
}

uint8_t BSP_OLED_IsBusy(void)
{
    return ssd1306_IsBusy();
}
