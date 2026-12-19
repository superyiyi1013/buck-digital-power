#ifndef __TEST_LED_H
#define __TEST_LED_H

#include <stdint.h>

/* LED 测试（无自动心跳/故障指示，避免与功率级故障灯语义混淆）：
 * RUN=PB3(绿)、FAULT=PB4(红)、COMM=PB5(红)，共阳低电平点亮。
 * 默认全部熄灭，仅由 led 命令或 KEY4 手动点亮。
 */
typedef enum {
    LED_MODE_OFF = 0,
    LED_MODE_ON,
    LED_MODE_BLINK
} LedMode_t;

void    LED_Test_Init(void);
void    LED_Test_Set(uint8_t led_id, LedMode_t mode);   /* 0=RUN 1=FAULT 2=COMM 3=ALL */
void    LED_Test_AllOff(void);
void    LED_Test_ToggleAll(void);
void    LED_Test_Task(uint32_t now_ms);
uint8_t LED_Test_GetState(uint8_t led_id);              /* 当前实际输出：1=亮 */
LedMode_t LED_Test_GetMode(uint8_t led_id);

#endif /* __TEST_LED_H */
