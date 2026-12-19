#include "bsp_flash.h"
#include "stm32f1xx_hal.h"

#define BSP_FLASH_CALIB_MAGIC    0x43414C31UL   /* "CAL1" */
#define BSP_FLASH_CALIB_VERSION  1UL
#define BSP_FLASH_CALIB_ADDR     0x0800FC00UL   /* page 63, last 1 KB */

typedef struct {
    uint32_t magic;
    uint32_t version;
    int32_t  v_gain_q12;
    int32_t  i_gain_q12;
    uint32_t check;
} BSP_CalibBlob_t;

#define BSP_FLASH_CALIB_WORDS  ((uint32_t)(sizeof(BSP_CalibBlob_t) / 4U))

static uint32_t blob_check(const BSP_CalibBlob_t *b)
{
    return b->magic ^ b->version ^ (uint32_t)b->v_gain_q12 ^ (uint32_t)b->i_gain_q12;
}

static uint8_t blob_to_gains(const BSP_CalibBlob_t *b, int32_t *v, int32_t *i)
{
    if (b->magic != BSP_FLASH_CALIB_MAGIC) {
        return 0U;
    }
    if (b->version != BSP_FLASH_CALIB_VERSION) {
        return 0U;
    }
    if (b->check != blob_check(b)) {
        return 0U;
    }
    *v = b->v_gain_q12;
    *i = b->i_gain_q12;
    return 1U;
}

uint8_t BSP_Flash_ReadCalib(int32_t *v_gain_q12, int32_t *i_gain_q12)
{
    const BSP_CalibBlob_t *p = (const BSP_CalibBlob_t *)BSP_FLASH_CALIB_ADDR;
    BSP_CalibBlob_t blob;

    if ((v_gain_q12 == 0) || (i_gain_q12 == 0)) {
        return 0U;
    }
    blob = *p;
    return blob_to_gains(&blob, v_gain_q12, i_gain_q12);
}

uint8_t BSP_Flash_WriteCalib(int32_t v_gain_q12, int32_t i_gain_q12)
{
    FLASH_EraseInitTypeDef erase;
    uint32_t page_error = 0U;
    uint32_t addr = BSP_FLASH_CALIB_ADDR;
    const uint32_t *src;
    uint32_t i;
    int32_t v_read;
    int32_t i_read;
    uint8_t ok = 1U;

    BSP_CalibBlob_t blob;
    blob.magic = BSP_FLASH_CALIB_MAGIC;
    blob.version = BSP_FLASH_CALIB_VERSION;
    blob.v_gain_q12 = v_gain_q12;
    blob.i_gain_q12 = i_gain_q12;
    blob.check = blob_check(&blob);

    HAL_FLASH_Unlock();
    __HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_EOP | FLASH_FLAG_PGERR | FLASH_FLAG_WRPERR);

    erase.TypeErase = FLASH_TYPEERASE_PAGES;
    erase.Banks = FLASH_BANK_1;
    erase.PageAddress = BSP_FLASH_CALIB_ADDR;
    erase.NbPages = 1U;
    if (HAL_FLASHEx_Erase(&erase, &page_error) != HAL_OK) {
        ok = 0U;
    }

    if (ok != 0U) {
        src = (const uint32_t *)&blob;
        for (i = 0U; i < BSP_FLASH_CALIB_WORDS; i++) {
            if (HAL_FLASH_Program(FLASH_TYPEPROGRAM_WORD, addr + (i * 4U), src[i]) != HAL_OK) {
                ok = 0U;
                break;
            }
        }
    }
    HAL_FLASH_Lock();

    if (ok == 0U) {
        return 0U;
    }
    if (BSP_Flash_ReadCalib(&v_read, &i_read) == 0U) {
        return 0U;
    }
    if ((v_read != v_gain_q12) || (i_read != i_gain_q12)) {
        return 0U;
    }
    return 1U;
}

uint8_t BSP_Flash_EraseCalib(void)
{
    FLASH_EraseInitTypeDef erase;
    uint32_t page_error = 0U;
    uint8_t ok;

    HAL_FLASH_Unlock();
    __HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_EOP | FLASH_FLAG_PGERR | FLASH_FLAG_WRPERR);

    erase.TypeErase = FLASH_TYPEERASE_PAGES;
    erase.Banks = FLASH_BANK_1;
    erase.PageAddress = BSP_FLASH_CALIB_ADDR;
    erase.NbPages = 1U;
    ok = (HAL_FLASHEx_Erase(&erase, &page_error) == HAL_OK) ? 1U : 0U;
    HAL_FLASH_Lock();
    return ok;
}
