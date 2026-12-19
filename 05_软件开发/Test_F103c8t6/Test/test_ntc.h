#ifndef __TEST_NTC_H
#define __TEST_NTC_H

#include <stdint.h>
#include "test_types.h"

#define NTC_FLAG_OPEN     0x01U   /* raw >= 4000：NTC 开路 */
#define NTC_FLAG_SHORT    0x02U   /* raw <= 41：NTC 短路 / 严重过温 */
#define NTC_FLAG_RANGE    0x04U   /* 换算温度超出 -20..125 C */
#define NTC_FLAG_TIMEOUT  0x08U   /* ADC 转换超时 */

#define NTC_TH_80C_CODE   2291U   /* 80 C 名义码（过温关断阈值，供对照） */
#define NTC_TH_70C_CODE   2611U   /* 70 C 名义码（恢复阈值，供对照） */

typedef struct {
    uint16_t raw;       /* 16 次平均码 */
    uint16_t raw_min;
    uint16_t raw_max;
    uint16_t mv;        /* 换算电压（按 VDDA=3300 mV 名义） */
    uint32_t r_ohm;     /* NTC 阻值 */
    int32_t  temp_dc;   /* 温度 0.1 C；开路/短路时无效 */
    uint8_t  flags;
    uint8_t  valid;
} NTC_Info_t;

void NTC_Test_Init(void);
void NTC_Test_Sample(void);
const NTC_Info_t *NTC_Test_GetInfo(void);
TestRes_t NTC_Test_Check(void);

#endif /* __TEST_NTC_H */
