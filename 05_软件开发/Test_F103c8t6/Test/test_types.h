#ifndef __TEST_TYPES_H
#define __TEST_TYPES_H

#include <stdint.h>

/* 测试项结果：PASS/WARN/FAIL/MANU/WAIT 对应 4 字符显示码 */
typedef enum {
    TEST_RES_WAIT = 0,   /* 尚未验证（如串口尚未收到任何字节） */
    TEST_RES_PASS,
    TEST_RES_WARN,
    TEST_RES_FAIL,
    TEST_RES_MANU        /* 需目视确认（LED） */
} TestRes_t;

typedef struct {
    TestRes_t mcu;
    TestRes_t oled;
    TestRes_t key;
    TestRes_t led;
    TestRes_t uart;
    TestRes_t ntc;
    uint8_t   fail_count;   /* PASS/WARN/FAIL 项中 FAIL 个数（MANU/WAIT 不计） */
    uint8_t   warn_count;
} TestReport_t;

#endif /* __TEST_TYPES_H */
