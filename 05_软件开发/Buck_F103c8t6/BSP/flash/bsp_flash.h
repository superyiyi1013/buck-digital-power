#ifndef __BSP_FLASH_H
#define __BSP_FLASH_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 校准参数持久化：占用 Flash 最后一页（1 KB，0x0800FC00）。
 * 只保存电压/电流增益；电流零点每次上电重新测量，不持久化。
 * 擦除/编程约需 20~40 ms，调用方必须保证功率级已关断（APP_STATE_DISABLED）。 */
uint8_t BSP_Flash_ReadCalib(int32_t *v_gain_q12, int32_t *i_gain_q12);
uint8_t BSP_Flash_WriteCalib(int32_t v_gain_q12, int32_t i_gain_q12);
uint8_t BSP_Flash_EraseCalib(void);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_FLASH_H */
