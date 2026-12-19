#include "bsp_iwdg.h"
#include "iwdg.h"
#include "stm32f1xx_hal.h"

void BSP_IWDG_Feed(void)
{
    (void)HAL_IWDG_Refresh(&hiwdg);
}
