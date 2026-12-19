#ifndef __TEST_UI_H
#define __TEST_UI_H

#include <stdint.h>

/* OLED 四页：
 *   P0 总览（6 项状态 + 实时值）
 *   P1 按键（电平 + 单击/双击/长按计数）
 *   P2 NTC（大字温度 + raw/mV/R/flags）
 *   P3 显示图案（边框 + 棋盘 + 移动条 + 帧号/刷新耗时）
 */
void     UI_Init(void);
void     UI_Reinit(void);
void     UI_Task(uint32_t now_ms);
void     UI_ForceRedraw(void);
void     UI_SetPage(uint8_t page);
void     UI_NextPage(void);
void     UI_PrevPage(void);
uint8_t  UI_GetPage(void);
uint8_t  UI_IsOledReady(void);
uint32_t UI_GetRefreshMs(void);
uint32_t UI_GetFrames(void);

#endif /* __TEST_UI_H */
