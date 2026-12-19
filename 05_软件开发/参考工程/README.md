# 第四周 Keil 教学工程

本目录按第四周授课顺序拆分，每个工程只保留该部分所需代码，并逐步递进到最终工程使用的驱动与算法。

## 目录结构

```
教学工程/
├─ Common/                  STM32F1xx HAL 与 CMSIS 公共驱动
├─ 01_LED/                  LED 闪烁与状态接口（第 01 讲）
├─ 01_KEY/                  按键轮询与 EXTI 事件（第 01 讲）
├─ 02_OLED/                 OLED 软件模拟 I2C，显示字符串与数值（第 02 讲）
├─ 03_EC11_HW/              EC11 双解码对照：TIM3 硬件编码器 + TIM4 软件解码（第 03 讲）
├─ 04_UART/                 串口阻塞发送与 DMA 发送（第 04 讲）
├─ 05_ADC/                  单通道 ADC 采样，串口 DMA 上传（第 05 讲）
├─ 06_TIM1_ADC_DMA/         TIM1 更新中断 1 kHz 触发 ADC，串口 DMA 上传（第 06 讲）
├─ 06_TIM1_ADC_INJ/         TIM1 TRGO 100 kHz 触发 ADC 注入组，JEOC 计数 100 次一帧（第 06 讲）
├─ 07_TIM1_PWM_ADC/         TIM1 互补 PWM，CH4 导通中点触发 ADC 注入组（第 07 讲）
├─ 08_PID/                  PID 闭环、保护、串口 DMA 上传、OLED 状态屏（第 08 讲）
└─ 09_五种算法/             原参考工程（五种环路算法），仅加了误差死区抑制电感啸叫
```

`Common/Drivers` 为公共驱动，工程通过相对路径 `..\..\Common\Drivers` 引用。请保持 `教学工程` 目录整体结构，不要单独移动某个工程目录，否则 Keil 找不到 HAL/CMSIS 源文件。

## 硬件与默认配置

- MCU：STM32F103C8T6，HSE 8 MHz，PLL ×9，系统时钟 72 MHz。
- LED：PB5 红、PB6 绿、PB7 黄，低电平点亮。
- 按键：SW1=PB1、SW2=PB0、SW3=PA5，上拉输入，按下为低。
- 串口：USART1，PA9=TX、PA10=RX，115200 8N1；发送使用 DMA1 通道 4。
- ADC：ADC1，PA3=Vout、PA1=Iout、PA2=Vin、PA0=Ipeak。
- PWM：TIM1_CH1=PA8、TIM1_CH1N=PB13，100 kHz，720 级，死区 139 ns。
- 输出规格：5 V / 2 A；过流保护阈值 2.5 A（额定 2 A，留 25% 余量）。

## 工程说明

| 工程 | 内容 | 对应讲稿 |
|---|---|---|
| 01_LED | SystemClock_Config（72 MHz）、LED_Init、LED_OFF、状态接口；主循环闪烁 | 01 时钟与 GPIO |
| 01_KEY | 仅使用 SW2/PB0、SW3/PA5；`KEY_BASIC_POLL=1` 轮询，`=0` 中断；不使用 SW1/EC11 按键 | 01 时钟与 GPIO |
| 02_OLED | PB8/PB9 软件 I2C 驱动 SH1106 128×64：写命令/写数据、页寻址、字符与定宽数值 | 02 OLED |
| 03_EC11_HW | PA6/PA7 同一组 A/B 相，TIM3 编码器模式与 TIM4 1 kHz 软件解码同时计数，串口 20 ms 上报 | 03 EC11 |
| 04_UART | 阻塞发送与 DMA 发送交替输出；接收按行缓存 | 04 串口 UART 与 DMA |
| 05_ADC | 单通道 PA3 软件触发采样，串口 DMA 上传原始码与 mV | 05 ADC |
| 06_TIM1_ADC_DMA | TIM1 更新中断（1 kHz）内启动 ADC，100 ms 上传一次；只开更新中断、不开 PWM 通道 | 06 TIM1 采样 |
| 06_TIM1_ADC_INJ | TIM1 更新事件 100 kHz 作 TRGO 触发注入组 4 通道（1.5 周期，4 路 4.67 µs）；JEOC 计数满 100 次取一帧，串口 DMA 上传。数据通路与 08_PID 相同，差在无 PWM、无 PID | 06 TIM1 采样（工程二） |
| 07_TIM1_PWM_ADC | TIM1 互补 PWM，CH4 导通中点触发 ADC 注入组 4 通道，100 Hz 上传 | 07 TIM1 PWM |
| 08_PID | ADC 注入组 + TIM1 + 增量式 PID + 保护 + 缓启动 + 爬升限制 + 串口 DMA + OLED 状态屏 + 积分死区 | 08 PID |
| 09_五种算法 | 原参考工程（五种环路算法），工程名仍为 `F103_Full`；仅加了误差死区抑制电感啸叫 | 对照 |

## 编译与下载

1. 打开对应工程：`<工程名>/MDK-ARM/<工程名>.uvprojx`。
2. 选择目标 `<工程名>`，执行 Rebuild。
3. 生成文件：`<工程名>/MDK-ARM/<工程名>/<工程名>.hex`。
4. 使用 ST-Link 下载；串口 115200 8N1 观察输出。

命令行编译示例：

```
UV4.exe -r 01_LED.uvprojx -j0 -o build.log
```

## 备注

- 02_KEY 默认 `KEY_BASIC_POLL=0`，即 EXTI 双边沿 + 20 ms 消抖 + 短按/长按事件；改为 1 后编译，即为轮询方式（`KEY_Scan`）。
- 08_PID 已移除原工程的 Type3 补偿与 EC11，仅保留 PID 闭环所需功能；OLED 用 09_OLED 的软件 I2C 驱动（PB8/PB9），只显示不设定。
- 08_PID 显示量的一阶低通用 Q8 定点实现（`vout_q8` 等）：原来直接在 mA/mV 整数上 `(x-g)>>4`，差值小于 16 时恒为 0，滤波值会永久卡在真值下方最多 15 个单位，表现为电流读数恒偏小十几毫安。原始码→mV、mV→mA 也都补了四舍五入。原工程 `08_五种算法` 里仍是旧写法，作为对照版本未改动。
- 08_PID 调试格式：串口 115200 8N1，CSV 文本（FireWater 按行解析）。每行 `Vin,Vout,Iout,Ipeak` + 回车换行（V/A，3 位小数），顺序为输入电压、输出电压、输出电流、电感电流。历史记录 250 Hz（每 400 个 JEOC 存一条），每 40 ms 发一帧、一帧 10 行，约 6.5 kB/s。输出未启动时也持续上传。SW2/PB0 控制输出启停，SW3/PA5 控制调试信息（默认开）。
- 08_PID OLED：第 1 行 `DIGITAL BUCK`，第 2 行 `ALGO: PID`，第 3 行 `OUT : ON/OFF`，第 4 行 `Vo  : 5.002V`，第 5 行 `Io  : 0.203A`（电压、电流都是三位小数，定宽 7 字符，两行数值右对齐）。每 100 ms 刷新一次，取 `CONTROL_GetNowVout_mV()` / `CONTROL_GetNowIout_mA()` 的瞬时值，和 FireWater 上传的数据一致；低通那对 `g_ctrl_*` 仍保留在 CONTROL.c 里（原工程写法），只是不用于显示，因为整数低通会恒偏小十几毫安。`ON/OFF` 只在状态变化时写。07 的 `I2C_Delay` 为 12（`09_OLED` 仍是 40、电压两位小数）。
- 08_PID 状态指示：黄灯 1 Hz 心跳（程序在跑）；绿灯常亮=待机正常；红+绿常亮=输出运行；红灯 5 Hz 闪烁=故障。实现见 `LED_Show(mask)` 与主循环。
- 08_PID 积分死区：`CTRL_PID_DB_MV = 20 mV`。1 个 CCR 台阶在 12 V 输入下约 16.7 mV，ADC 折算约 13 mV，持续积分会让累加器在相邻两个 CCR 之间来回穿越，占空比以百赫兹级抖动，电感发出啸叫；死区把这一路调制掐掉，稳态 CCR 恒定，代价是最多约 20 mV（0.4%）的静差。调试器里看 `g_ccr_min` / `g_ccr_max` 是否相等，即可判断占空比有没有在抖。
- 09_五种算法：给 PID 与 Type3 都加了误差死区 `CTRL_ALG_DB_MV = 20 mV`（|e| 小于该值不再更新补偿器），抑制占空比在相邻两个 CCR 之间来回跳引起的电感啸叫；调试器里看 `g_ccr_min` / `g_ccr_max` 是否相等判断有没有抖动。其余代码保持原样，仍可作为算法对照。
- 08_PID 保护：输出过压 6.0 V、输出过流 2.5 A、输入 9~18 V，连续 10 次确认后关 PWM。恢复策略：过流 1 s 打嗝重试（`CTRL_OC_RETRY_MS`），输入电压回到窗口后 300 ms 自动重启，输出过压保持锁定、需按 SW2 重启。故障码变化时串口打印 `F:0~3`，自动重试会打印 `OC RETRY` 或 `VIN RECOVER, RESTART`；若上电 20 ms 内 ADC 中断未进入，会打印 `ISR:0`。
- OLED 工程见 `02_OLED`（LED + OLED 演示，可直接烧录验证）；EC11 见 `03_EC11_HW`。
- 06_TIM1_ADC_INJ 的上传节拍由 `main.c` 里的 `INJ_UPLOAD_DECIM` 决定：100 → 1 kHz 帧率、约 21 kB/s，串口必须 460800；400 → 250 Hz、约 5 kB/s，115200 即可（与 08_PID 的 250 Hz 历史一致）。改这个宏时同步改 `DEBUG_UART.c` 里的 `BaudRate`。丢帧数在调试器里看 `g_drop`。

## 体积清理（2026-12-18）

- 已删除可再生的 Keil 编译输出（`<工程名>/MDK-ARM/<工程名>/` 下的 .o/.crf/.axf/.map 等）以及日志、`.uvguix` 用户界面状态文件。
- `Common/Drivers/CMSIS` 与 `09_五种算法/Drivers/CMSIS` 仅保留编译必需部分：`Include/`，以及 `Device/ST/STM32F1xx/Include` 下的 `stm32f103xb.h`、`stm32f1xx.h`、`system_stm32f1xx.h`；未引用的 DSP、NN、数学库（Lib）、其它型号器件头文件与启动模板已删除。
- 11 个工程已在裁剪后的目录上逐个 Rebuild 验证通过（0 Error）；`09_五种算法` 有 1 条原工程已有的 warning（`UI.c` 的 `last_upload` 未使用）。
- 最近一次构建的 11 个 `.hex` 另存于 `hex/`（`F103_Full.hex` 对应 `09_五种算法`）。
