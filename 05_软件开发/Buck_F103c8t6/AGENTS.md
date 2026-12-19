# AGENTS.md —— Buck_F103c8t6 固件工程规则

> 本目录是 STM32F103C8T6 Buck 数字电源主固件。仓库根 `AGENTS.md` 仍然有效；本页只补充固件工程的事实源与硬约束。
> **修改任何代码前，先读 `../04_固件修改指导书.md`。**

## 1. 事实源

1. 当前代码（本目录）——最高权威。
2. `../03_阶段2_主固件上板测试记录.md`——最新实测证据。
3. `../04_固件修改指导书.md`——硬约束、参数地图、修改配方、验证流程。
4. `../01_固件说明书.md`——当前固件 v4.0 行为说明。

当前版本、构建尺寸、已验证/未验证状态统一维护在 `../README.md` §2，本页不复制基线数值。

## 2. 硬约束

1. 引脚不可改：PA8/PB13=PWM_H/L，PB12=BKIN，PA3=ADC_V，PA4=ADC_I，PA5=ADC_NTC，PA2/PC13/14/15=按键，PB3/4/5=LED；PA6/PA7 空置。
2. LED 低电平点亮；BKIN 高有效（`BKE=1、BKP=1`，PB12 浮空输入 + 外部 R30 10 kΩ 下拉）。
3. MOE 默认 0；只有 `APP_STATE_RequestStart()`（检查非锁存/无故障/ADC 就绪/IV 有效）→ `CTRL_PI_Start()`（再查故障与 ADC 就绪）之后才 `BSP_PWM_Enable()`；关断一律 `BSP_PWM_SafeOff()`。
4. ADC1 触发必须用 TIM3 TRGO，不得改回 TIM1_CC3（MOE=0 时无触发）。
5. 20 kHz ADC ISR 内禁止：`HAL_Delay`、串口、OLED、Flash、无界循环。ISR 必须 < 50 µs。
6. `Service/` 不得包含 HAL 头或调用 HAL；`Core/app.c` 不直接调 HAL。
7. Flash 最后一页 0x0800FC00 已被校准占用；链接区 IROM 已限制为 0xFC00（63 KB），代码超限会链接报错，不得把 IROM 改回 0x10000。
8. 默认电流增益 4257 是**本板**标定值；换板/换 R3/换 INA180 必须重标，不得沿用。
9. `IV=0` 已禁止启动（`RequestStart()` 返回错误码，`CTRL_PI_Start()` 同时检查 ADC 就绪）；高功率测试前仍先确认 `IV=1`；待上板验证。
10. 12 V 测试必须限流；改 PI/保护/死区后第一次上电必须用限流电源和假负载。
11. GPIO/ADC1 单一初始化归属：GPIO 统一 `BSP_GPIO_Init()`、ADC1 统一 `BSP_ADC_Init()`→`adc1_fast_init()`（`HAL_ADC_MspInit` 完成时钟/PA3-5 模拟/DMA）；`Core/Src/main.c` 不得恢复 `MX_GPIO_Init()`/`MX_ADC1_Init()` 调用，CubeMX 重生成后必须复核。**`adc1_fast_init()` 必须在 `HAL_ADC_Init(&hadc1)` 前设置 `hadc1.Instance = ADC1;`**（2026-12-16 上板实测教训：v3.8 去重初始化遗漏该赋值致 MspInit 门控不成立、上电 HardFault、COM6 无输出）；接管 CubeMX Init 的 BSP 初始化必须逐项核对句柄必需字段。
12. NVIC 中断优先级由 `BSP_IRQ_Init()`（`BSP/irq/bsp_irq.c/.h`）统一覆盖：DMA1_Ch1=0，TIM4/USART1/DMA1_Ch6=1，I2C1_EV/ER=2；不要在别处再改 NVIC 优先级。
13. 版本字符串只改 `Core/Inc/fw_version.h`（`FW_VERSION_TEXT`/`FW_BUILD_TEXT`）；横幅与 SYSTEM 页均取自该宏。

## 3. 修改流程

1. 在 `../04_固件修改指导书.md` 找到参数位置（文件 + 符号）和耦合项。
2. 一次只改一个闭环参数；同步 UI 文案、默认值、测试记录。
3. 构建：`D:/Keil_v5/UV4/UV4.exe -b MDK-ARM/Buck_F103c8t6.uvprojx -j0 -o build_check.log`，必须 0E/0W。
4. 烧录：`STM32_Programmer_CLI.exe -c port=SWD -d ...hex -v -rst`，必须校验通过。
5. 串口验证：115200，确认横幅、`stat` 的 V/I/D/NTC/AS/I0/IV/VG/IG。
6. 更新 `../03_阶段2_主固件上板测试记录.md`、`../README.md` §2、版本号（只改 `Core/Inc/fw_version.h` 并同步 `03`/`README.md`/`04`/`01`）；参数变化更新 04 §4，行为变化更新 `../01_固件说明书.md`。

## 4. 禁止

- 不得把未实测的保护/效率/纹波写成已验证。
- 不得只编译通过就宣称完成；必须烧录并看串口。
- 不得用计算/仿真代替台架实测。
- 不得在 `Service/` 里引入 HAL 依赖或浮点 `printf`。
- 不得静默改保护阈值、引脚、PWM 频率、死区或 BKIN 极性。
