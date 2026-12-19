#ifndef __LED_H_
#define __LED_H_

#include <stdint.h>          /* uint8_t */

/****************************************************************************************
  * @file    LED.h
  * @brief   三色 LED 驱动接口（红 PB5 / 绿 PB6 / 黄 PB7，低电平点亮）
  * @说明：1) LED_Show(mask) 一次写三个灯，位掩码见 LED_RED / LED_GREEN / LED_YELLOW
  *        2) 其余状态函数是 LED_Show 的封装，调用其中一个即可确定整组灯状态
*****************************************************************************************/

#define LED_RED        0x01     /* bit0：红 */
#define LED_GREEN      0x02     /* bit1：绿 */
#define LED_YELLOW     0x04     /* bit2：黄 */

void LED_Init(void);            //LED引脚初始化（PB5/PB6/PB7 推挽输出），上电调用一次，默认全灭
void LED_Show(uint8_t mask);    //按掩码刷新三灯，可组合出心跳、闪烁等显示

void Red_ON(void);              //红亮，绿黄灭
void Green_ON(void);            //绿亮，红黄灭
void Yello_ON(void);            //黄亮，红绿灭
void LED_OFF(void);             //三灯全灭
void RedGreen_ON(void);         //红绿同亮：运行状态

#endif
