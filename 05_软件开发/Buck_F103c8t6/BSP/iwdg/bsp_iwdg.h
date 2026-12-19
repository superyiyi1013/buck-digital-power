#ifndef __BSP_IWDG_H
#define __BSP_IWDG_H

#ifdef __cplusplus
extern "C" {
#endif

/* IWDG 喂狗：Core 不直接碰 HAL，只调用本 BSP 接口 */
void BSP_IWDG_Feed(void);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_IWDG_H */
