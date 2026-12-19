#ifndef __BSP_GPIO_H
#define __BSP_GPIO_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 板级 GPIO 统一初始化：
 * - 释放 PB3/PB4/PA15（关闭 JTAG，保留 SWD）
 * - LED PB3/PB4/PB5 推挽输出，初始高电平（共阳低电平点亮 -> 灭）
 * - 按键 PC13/PC14/PC15/PA2 输入上拉（按下为低）
 * - 15 个空脚配置为模拟输入，不接地
 * 必须在 MX_GPIO_Init() 之后调用，覆盖 CubeMX 的默认电平/模式。
 */
void BSP_GPIO_Init(void);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_GPIO_H */
