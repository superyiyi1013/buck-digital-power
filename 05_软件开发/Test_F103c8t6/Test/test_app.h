#ifndef __TEST_APP_H
#define __TEST_APP_H

#include <stdint.h>
#include "test_types.h"

void Test_App_Init(void);
void Test_App_Task(void);
void Test_App_RunScan(void);
const TestReport_t *Test_App_GetReport(void);
const char *TestRes_Name(TestRes_t r);

#endif /* __TEST_APP_H */
