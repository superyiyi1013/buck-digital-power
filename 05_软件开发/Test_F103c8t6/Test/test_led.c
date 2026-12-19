#include "test_led.h"
#include "bsp_led.h"

#define LED_BLINK_HALF_MS  500U

static LedMode_t s_mode[BSP_LED_COUNT];
static uint8_t   s_out[BSP_LED_COUNT];

void LED_Test_Init(void)
{
    uint8_t i;

    for (i = 0U; i < (uint8_t)BSP_LED_COUNT; i++) {
        s_mode[i] = LED_MODE_OFF;
        s_out[i] = 0U;
    }
    BSP_LED_AllOff();
}

void LED_Test_AllOff(void)
{
    uint8_t i;

    for (i = 0U; i < (uint8_t)BSP_LED_COUNT; i++) {
        s_mode[i] = LED_MODE_OFF;
        s_out[i] = 0U;
    }
    BSP_LED_AllOff();
}

void LED_Test_Set(uint8_t led_id, LedMode_t mode)
{
    uint8_t i;

    if (led_id == (uint8_t)BSP_LED_COUNT) {
        for (i = 0U; i < (uint8_t)BSP_LED_COUNT; i++) {
            s_mode[i] = mode;
        }
    } else if (led_id < (uint8_t)BSP_LED_COUNT) {
        s_mode[led_id] = mode;
    } else {
        /* 无效 id 忽略 */
    }
}

void LED_Test_ToggleAll(void)
{
    uint8_t i;
    uint8_t any_on = 0U;

    for (i = 0U; i < (uint8_t)BSP_LED_COUNT; i++) {
        if (s_out[i] != 0U) {
            any_on = 1U;
        }
    }
    for (i = 0U; i < (uint8_t)BSP_LED_COUNT; i++) {
        s_mode[i] = (any_on != 0U) ? LED_MODE_OFF : LED_MODE_ON;
    }
}

void LED_Test_Task(uint32_t now_ms)
{
    uint8_t i;
    uint8_t phase = (((now_ms / LED_BLINK_HALF_MS) & 1U) == 0U) ? 1U : 0U;

    for (i = 0U; i < (uint8_t)BSP_LED_COUNT; i++) {
        uint8_t desired;
        if (s_mode[i] == LED_MODE_ON) {
            desired = 1U;
        } else if (s_mode[i] == LED_MODE_BLINK) {
            desired = phase;
        } else {
            desired = 0U;
        }
        if (desired != s_out[i]) {
            s_out[i] = desired;
            BSP_LED_Set((BSP_LED_Id)i, desired);
        }
    }
}

uint8_t LED_Test_GetState(uint8_t led_id)
{
    return (led_id < (uint8_t)BSP_LED_COUNT) ? s_out[led_id] : 0U;
}

LedMode_t LED_Test_GetMode(uint8_t led_id)
{
    return (led_id < (uint8_t)BSP_LED_COUNT) ? s_mode[led_id] : LED_MODE_OFF;
}
