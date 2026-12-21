# 05_软件开发 · 文档索引与当前状态

> 本目录包含主固件 `Buck_F103c8t6`、阶段 1 测试固件 `Test_F103c8t6`、Web 上位机 `web_console/`、MCP 桥 `mcp_bridge/` 及固件文档。
> **本文件是当前状态的唯一摘要**；其他文档不再各自复制“已验证/未验证/当前构建”清单。已完成的施工计划在设计与验收条款并入 `05_Web上位机与MCP设计及验收规范.md` 后归档到 `备份/`，现行文档不保留施工进度。

---

## 1. 文档职责与权威顺序

### 1.1 权威顺序

发生冲突时按此顺序取事实：

1. **当前源代码**（`05_软件开发/Buck_F103c8t6/`、`web_console/`、`mcp_bridge/`）——最高权威。
2. **`03_阶段2_主固件上板测试记录.md`**——实测证据与原始数据。
3. **`04_固件修改指导书.md`**——硬约束、参数地图、修改配方、构建/烧录/验证流程（给接手改代码的 AI 与用户）。
4. **`01_固件说明书.md`**——当前固件 v4.4 的功能与实现说明（只描述现状，不含历史设计草案）。

### 1.2 文档分工

| 文档 | 性质 | 只负责 | 不要写入 |
|---|---|---|---|
| `README.md`（本文件） | 索引 + 状态 | 文档导航、权威顺序、当前版本/构建/烧录/验证状态、**唯一待办与禁止重复施工边界（§2.5）**、版本沿革 | 详细原理、协议表、测试数据 |
| `01_固件说明书.md` | 现状说明 | 当前固件 v4.4 的功能、结构、行为、界面、协议、边界 | 施工进度、逐项参数修改位置 |
| `02_阶段1_基础外设测试记录.md` | 测试证据 | `Test_F103c8t6` 基础外设实测数据与缺陷 | 主固件当前状态 |
| `03_阶段2_主固件上板测试记录.md` | 测试证据 | v3.5/v3.6 实测、v3.7～v4.2 构建/上板/主机测试证据、MCP 记录、结论与待办 | UI 规格全文、构建命令全文、版本沿革 |
| `04_固件修改指导书.md` | 操作指南 | 硬约束、参数地图（文件+符号）、修改配方、构建/烧录/验证、故障排查、AI 行为规则 | 当前状态摘要、版本沿革 |
| `05_Web上位机与MCP设计及验收规范.md` | 设计 + 协议 + 验收规范 | Web 上位机/高速遥测/MCP 协同的架构、串口协议、桥接口、15 工具、权限模型、**视觉规范与设计令牌、按钮中文文案与 DOM 契约、图表算法与数据契约**、T1–T28 与 T30–T37 通过标准、**浏览器人工验收清单与主机自动检查**、风险与假设 | 施工进度、当前构建/烧录状态、已完成事项/阶段划分/施工日志（见 `03` §13～§17） |

维护规则：改代码后按影响面只更新对应文档——测试完更新 `02`/`03` 与本文件 §2；参数变化更新 `04` §4；行为/界面/协议变化更新 `01` 对应章节与 `05` §4；阈值/规格变化先改 `00_项目口径.md` 再同步 `00_需求规格/` 与三册。

> 已完成的可视化改版施工计划（原 `06_Web上位机可视化改版施工计划.md` v3，含 MCP 取消 token 与限时授权）中设计与验收条款已并入 `05_Web上位机与MCP设计及验收规范.md`（§4.3–§4.5、§6.3–§6.4、§7.1）；原文件归档于 `备份/06_Web上位机可视化改版施工计划_v3_归档_2026-12-16.md`，不作为现行文档维护。

---

## 2. 当前状态（v4.4 已构建：过温保护改为 82 ℃±1 ℃ 报警仅提示、显示 >83 ℃ 持续 60 s 关断、≤80 ℃ 冷却自动重启；阈值码按 v4.3 显示校准反推为 2423/2484/2348/2551；本机无 ST-Link，v4.4 尚未烧录，板上仍为 v4.2；v4.2 已于 2026-12-21 烧录并通过 ST-Link 校验、读回比对、串口/MCP 基础与示波器联通，功率级/台架未测；COM6 协议与 MCP M4 真机基础链路已验证历史见 §2.2；2026-12-16 可视化改版与 MCP 协同简化已施工完成，主机检查通过，浏览器/真机验收未做；P0 台架、T37 长时与部分 M4 项未闭环）

### 2.1 基线

- **固件版本**：v4.4（2026-12-21；v4.4 在 v4.3 基础上改过温保护行为——报警 82 ℃±1 ℃ 仅提示、显示 >83 ℃ 持续 60 s 关断、≤80 ℃ 自动重启，阈值码按 v4.3 显示校准反推为 2423/2484/2348/2551，详见 §3）；启动横幅 `Buck_F103c8t6 v4.4`（`Core/Src/app.c` `App_Init()`，宏取自 `Core/Inc/fw_version.h`）；SYSTEM 页 `FW v4.4 BUILD 12-21`。**版本字符串集中在 `Core/Inc/fw_version.h`**（`FW_VERSION_TEXT`、`FW_BUILD_TEXT`），改版本只改该文件。
- **当前构建（2026-12-21 v4.4，仅构建未烧录）**：Keil MDK AC5，**0 Error / 0 Warning**；Code=34220、RO-data=7984、RW-data=296、ZI-data=13840 → **ROM 42500 B（41.50 KiB / 63 KiB）**，**RAM 14136 B（13.81 KiB / 20 KiB）**；hex SHA256 `edeff3909c1d48b3e80302ccacb7bc5a6db9a26936ad3a2e75a3ae9db5d018b1`（**尚未烧录**：2026-12-21 施工时本机 ST-Link 未检测到，`STM32_Programmer_CLI.exe` 报 `Error: No debug probe detected`，带/不带 `sn=` 均如此；板上仍为 v4.2）。v4.4 改动：`Service/protect/protect.h/.c` 过温阈值改为显示校准后码值（报警 2423 置/2484 清回差、关断 2348、恢复 2551，`PROTECT_OT_HOLD_TICKS=6000` 即 100 Hz×60 s）、`s_ot_cnt` 改 `volatile uint16_t`、新增 `s_temp_alarm`/`s_output_active` 与 `PROTECT_SetOutputActive()`/`PROTECT_IsTempAlarm()`；`Service/app_state/app_state.c` 每 10 ms 同步带载状态、OT 故障进入 FAULT_RETRY 冷却等待自动重启（不增/不清 `s_retry_count`、不走 3 次锁存）、DISABLED 保持手动停止；`Service/ui/ui.h/.c` 新增 `temp_alarm`、HOME 温度槽 500 ms 交替 `HOT`、故障页 `CAUSE: TEMP > 83C` 与 `OT COOLING  AUTO`、编译期断言改 2348；`Core/Inc/fw_version.h` `v4.4 BUILD 12-21`；`web_console/js/app.js`（dashTemp ≥82.0 ℃ 加 `hot` class）+ `css/app.css`（`.kpi-value.hot` 用 `--red`）。v4.3 改动（已含在本构建内）：`Service/calib/calib.c` 新增静态 `ntc_display_corr(int16_t t)`（C99、整数、int32_t 中间量），`CALIB_NtcTempDeciC()` 全部有效返回路径统一经它修正：t≤267 → t−37；267<t<412 → (267,230)–(412,510) 线性；412≤t≤507 → (412,510)–(507,700) 线性；507<t<549 → (507,700)–(549,720) 线性；t≥549 → 720+(t−549)×476/1000；无效路径仍直接返回 `NTC_TEMP_INVALID`；`s_ntc_table[]` 与 `raw>=4000 || raw<=41` 判定不变。
- **上一版 v4.2 构建（2026-12-17，2026-12-21 已烧录）**：Keil MDK AC5，**0 Error / 0 Warning**；Code=33860、RO-data=7984、RW-data=292、ZI-data=13836 → **ROM 42136 B（41.15 KiB / 63 KiB）**，**RAM 14128 B（13.80 KiB / 20 KiB，剩余 6352 B ≥ 2 KiB）**；hex SHA256 `95785f66f4aa442af000f251e14bd82c60dc352f598d12ff40941aed3c9877c2`（2026-12-21 已烧录并通过 ST-Link 校验与读回比对，见 `03` §2.8）。v4.2 改动：`BSP/adc/bsp_adc.c` V/I 慢通道一阶低通与 ADC2 NTC 一阶低通改为 Q8 定点分数状态（uint32_t，值=原始码×256）：`q8=(3*q8+(sample<<8)+2)/4`，输出 `(q8+128)>>8` 四舍五入，首样本 `q8=sample<<8`，`BSP_ADC_Init()` 清零，NTC 超时失效时清 `s_ntc_q8`——消除原整数除法 `(3y+x)/4` 在恒定输入下最多 3 码的稳态偏置；快通道、回调签名、`BSP_ADC_GetVRaw/GetIRaw/GetNTCRaw`、标定零点路径不变。`Core/Src/app.c` `App_Init()` 在横幅/IERR 之后，若 `BSP_ADC_GetConvCount()==0` 追加串口行 `ADC:0 CHECK TIM3 TRGO / ADC CLOCK`（正常硬件不出现）。v4.1 原有改动保留：`BSP_ADC_Callback_t` 同时传 10 组均值快值（保护 `PROTECT_OnAdc` 与 `CAPTURE_OnSample` 使用）与低通慢值（PI/显示/遥测使用）；`Service/ctrl_pi/ctrl_pi.h/.c` 增加 `CTRL_PI_DUTY_SLEW=1` 码/拍占空比限速与限速期间条件积分抗饱和。`Heap_Size=0`；Keil 调用图最大栈深度 356 B（v4.0 数据，未随改动重测，T28 待实测）。
- **已烧录**：**2026-12-21 已把 v4.2（hex SHA256 `95785f66f4aa442af000f251e14bd82c60dc352f598d12ff40941aed3c9877c2`，41.15 KB）经 ST-Link（SN `48FF6E066778505421101667`）烧录到板卡**；`STM32_Programmer_CLI.exe -c port=SWD -d ...hex -v -rst` 输出 `File download complete`、`Download verified successfully`、`MCU Reset`；读回 `0x08000000`～`0x0800FC00`（64,512 B）与 hex 0 字节差异，横幅字符串 `Buck_F103c8t6 v4.2`（记录见 `03` §2.8）。**COM6（CH340，VID:PID `1A86:8010`）、Web 上位机（`127.0.0.1:8000`）+ MCP 桥（`127.0.0.1:18123`）与示波器 RIGOL DS1104Z Plus 已联通**；`stat`/`raw`/`diag` 正常、`set 4800/5000`、`stream 500`（16152 帧 CRC 错 0 丢 0）、`cap arm now 20k`+`cap dump`（64/64 块、2048 点、`trigIndex=512`）通过，板保持 DISABLED 未启动功率级（`03` §2.8）。**v4.4（hex SHA256 `edeff3909c1d48b3e80302ccacb7bc5a6db9a26936ad3a2e75a3ae9db5d018b1`）本次施工未烧录**（ST-Link 未检测到），待接 ST-Link 后按 `04_固件修改指导书.md` §6.2 流程烧录并核对横幅 `Buck_F103c8t6 v4.4`。**v4.2 功率级闭环/纹波/阶跃/保护注入、上电串口横幅逐字与 `ADC:0` 自检行核对未做**。上一版 v4.1（hex SHA256 `fdc1451174ae12df1475cd5ac4ec05ca9fe51aa319b5a15f4a6d6f5843c805ee`）于 2026-12-17 烧录并通过下载校验，台架仅测 5 V/2 A 效率点 84.0%（`03` §2.5/§2.6）；更早 v4.0（hex SHA256 `769dfbd5a93240a26435a134b70de941a02edebca84b3fe907db3243338f2557`）于 2026-12-16 烧录并过 COM6 协议阶段验证（见 §2.2、`03` §15）；施工前 v3.8 备份保留在 `05_软件开发/备份/Buck_F103c8t6_v3.8_2026-12-16.hex`（SHA256 `F0ED6718E24A8D2A8B4DC6737C37A99E4AB361B588E3A3BB330356C928D07B6B`）。
- **当前源码含用户要求修改**：软件过流限流 3.3 A、软件后备 3.8 A（原 3.6 A/4.5 A，`protect.h`、`ui.c` 文案/编译期断言已同步）；口径与需求文档（`00_项目口径.md` v1.8、SyRS v1.3、SRS v1.5、矩阵 v1.5）已同步；**两阈值未经上板注入验证**。
- **Flash 布局**：uvprojx IROM1 Size=0xFC00，生成的 sct 为 `LR_IROM1 0x08000000 0x0000FC00` / `ER_IROM1 0x08000000 0x0000FC00`；代码区上限 63 KB，校准页 0x0800FC00（page 63，1 KB）在链接期被排除，超限链接报错。
- **硬件口径**：12 V±5% 输入，3.3～5 V / 3 A 输出，200 kHz 同步 Buck；详情以 `AGENTS.md`、`00_项目口径.md` v1.8 为准。
- **Web 上位机**：`web_console/` 静态单页（原生 ES Modules，无构建链）；uPlot 1.6.32 本地 vendor（MIT）；v1.1 新增 `js/command_bus.js`、`js/bridge.js`、AI 桥 UI 与环形缓冲扩展；2026-12-16 按 `05_Web上位机与MCP设计及验收规范.md` §4.3–§4.5（由原可视化改版施工计划 v3 并入）完成暖灰机箱 + 石墨暗屏 + 信号橙视觉改版、自适应 Y 轴/均值线+min/max 包络/相对时间轴/图例实时值/Vpp/Ipp/设定值线/Tooltip、按钮全中文与左对齐图表工具栏，并新增 `js/chart_math.js` 与 `test/chart_math.test.mjs`；同步取消 MCP token 与限时授权。配套 `mcp_bridge/`（零 npm 依赖 Node MCP 服务 + 127.0.0.1 HTTP 桥）。启动：双击桌面快捷方式 `Buck数字电源上位机`（运行 `web_console/start_web_console.py`，在 `05_软件开发/` 起仅绑定 `127.0.0.1` 的静态服务并打开 `http://127.0.0.1:8000/web_console/`；8000 被占用时自动尝试 8001–8010），或手工 `python -m http.server 8000` 后访问 `http://localhost:8000/web_console/`。**2026-12-17 完成上位机视觉与排布优化 v1（P0–P3）**：两级读数条（V/I 42px 主读数 + Pout/D/NTC/Vref 22px 次读数）、左控制台/右示波屏两列 + 诊断抽屉（默认收起 44px 摘要）、按钮四级与“更多命令”折叠、空态画布收缩、顶栏三枚状态 pill、桥错误中文化；详见 `06_上位机视觉与排布优化方案_v1.md` 与 `05_Web上位机与MCP设计及验收规范.md` §4.3–§4.5。
- **Web 上位机 v2 优化（2026-12-17，按审核意见施工）**：由 `连接 × 设备态 × 流 × 捕获 × 录制 × AI 授权` 派生控件可用性/主操作/禁用原因（`applyUiState()`）；新增全局反馈 Toast（命令成功/失败、未连接、参数非法、导出为空都在主界面可见）；AI 授权吸顶条（可撤销）+ 开启前轻量确认 + 仅串口与桥都连接时可开启；故障条吸顶并带「查询状态/复位」；流期间状态行新鲜度标记与「查询状态」（`start/stop/reset` 成功后自动补一次 `stat`）；捕获改三步流程（设备捕获状态与查看器数据状态分离，协议原文降为次要 mono 小字）；录制改单一开关 + 实时摘要；实时流档位移入波形卡头；诊断抽屉补「读取固件诊断」与事件来源筛选、日志清空拆分；空态改三步引导；禁用态改独立 token；`--faint`/`--orange-ink`/`--green-ink` 对比度修正；≤1100px 吸底运行条 + 控制区两列。DOM ID 130 个（无删除），`data-cmd`、串口协议、CSV 列名与 MCP 快照字段未变（`capture.n/rate/trig` 在设备侧已有新 `CAP DONE` 时以设备侧为准，整改 `03` §16.3 低优先级项）。主机检查：`node --check` 8 个 JS 全过、`chart_math` 9/9、无头 Chromium + 模拟串口走查通过（未连接/连接/实时流/录制/捕获三态/故障/复位/AI 授权/撤销/1366·1024·900 四档宽度，无 console error）；**真机与人工验收未做**。
- **Web 上位机 v3 示波屏合并与高度优化（2026-12-17）**：原来上下两张波形卡合并为一张「示波屏」，卡头用 `实时波形 / 捕获查看器` 两个按钮切换，两种模式各自保留原控件（实时流档位与时间窗口、捕获横轴与查看器状态），同一时刻只显示一块画布；宽屏（≥1101px）采用"固定外壳 + 内容区自适应"（Betaflight/QGC 式）：示波屏高度 = 视口减去顶栏/读数条/抽屉摘要/页脚后的全部剩余高度（`js/app.js` 的 `syncStageHeight()` 写入 `--stage-h`，随 AI 授权条/故障条/抽屉摘要重算），页面高度恒等于视口，既不出现整页滚动也不留底部空白；矮屏（窗口高 ≤940px）左操作台切紧凑密度（分组内边距与按钮高度收紧）；`js/chart.js` 新增 `refresh()`：面板从 `display:none` 恢复后主动重排，隐藏期间不重排；捕获上传完成后自动切到捕获视图，标签上用小橙点提示「已有捕获、当前不在该视图」；实时波形空态正中新增「开启 500 Hz 实时流」按钮。左操作台分到的高度不足时（窗口高 ≤860px 时约缺 60–92px）在面板内滚动，底部渐隐提示还有内容，不压缩波形。DOM 仅新增 `waveCard`/`btnViewLive`/`btnViewCap`/`viewCapDot`，原 130 个 ID 全部保留；`data-cmd`、串口协议、CSV 列名与 MCP 快照字段未变。主机检查：`node --check` 通过、`chart_math` 9/9；无头 Chromium + 模拟串口走查：示波屏 767（1600×1000）/667（1366×900）/847（1920×1080），1600×1000、1366×900、1920×1080 下整页 `docH` 恰等于视口、左栏无截断；1280×800 / 1366×768 左栏内部滚动 60 / 92px（带底部渐隐）；两视图往返数据保留、上传完成自动切换、红点显隐正确、空态按钮可直接开流、AI 授权条/故障条出现时自动让位、诊断抽屉展开时波形不压缩、无横向溢出与 console error；窗口高 ≤864 时左栏内容高于分到的高度，需在面板内滚动（底部渐隐提示）；**真机与人工验收未做**。

### 2.2 已验证

- **v3.5/v3.6 上板基线**：电压环、软启动、PI 147/14、串口命令与 1 Hz 状态行、1/1.5/2/3 A 电流线性（校准后误差 ≤1%，3 A ≤0.1%）、校准持久化（`cal save`/断电保持/`cal reset`）、5 V/2 A 与 5 V/3 A 闭环、OLED 四页与按键（原始数据见 `03` §2～§8）。
- **v4.4 构建与阈值边界主机验证（2026-12-21，仅构建未烧录）**：Keil 0E/0W（Code=34220、ROM 42500 B，hex SHA256 `edeff3909c1d48b3e80302ccacb7bc5a6db9a26936ad3a2e75a3ae9db5d018b1`）；四个过温阈值码经 node 按 `calib.c` 同表同 v4.3 显示修正复验：raw 2423→82.0 ℃（2424→81.9）、2484→81.0 ℃、2348→83.1 ℃（2349→83.0）、2551→80.0 ℃（2550→80.1），与 `protect.h` 宏一致；`web_console/js/app.js` `node --check` 通过。**固件未烧录，过温保护行为（82 ℃报警、>83 ℃ 60 s 关断、≤80 ℃ 自动重启）未上台架验证。**
- **v4.3 构建与 NTC 显示校准主机验证（2026-12-21，仅构建未烧录）**：Keil 0E/0W（Code=33984、ROM 42260 B，hex SHA256 `1b8030a16453d0208d6cb89881b9777878d9fc16f62a584379ade99d31e993de`）；`web_console/js/ntc.js` 与固件 `ntc_display_corr()` 同口径的整数分段线性修正经 `node` 逐点验证：raw=3696→23.0 ℃、3418→51.0 ℃、3184→70.0 ℃、3070→72.0 ℃（4 个热成像锚点全命中）、3804→15.3 ℃、2291→83.9 ℃（保护阈值 raw，OT 关断时显示温度），`node --check` 通过。**校准仅在 4 点锚点区间验证，区间外为外推；固件侧未烧录，上板显示与台架温度复测未做。**
- **v4.0 构建与主机侧（2026-12-16）**：Keil 0E/0W；Web `protocol.js`/`ntc.js` 主机自检（CRC-16 `"123456789"=0x29B1`、CRC-8 `0xF4`、NTC、500/1000/捕获块混合帧解析、CRC 失败重扫、序号统计）与页面/uPlot 无串口烟测通过；MCP 主机测试（当时 21 项）通过（命令总线、桥鉴权/CORS/单页面接管竞态/队列、BridgeClient 同值重连、策略矩阵、MCP stdio 端到端）；全部 JS/MJS `node --check` 通过；施工方记录的真实 Chrome 无串口烟测通过（页面加载无错误、桥连接与 armed 开关/倒计时/撤销、`[USER]` 审计）。详见 `03` §12～§13。
- **可视化改版 + MCP 协同简化（2026-12-16 施工，主机检查；浏览器/真机验收未做）**：
  - 代码施工完成：`web_console/` 的 `index.html`、`css/app.css`、`js/chart.js`、`js/app.js`、`js/bridge.js`、`js/command_bus.js` 与新增 `js/chart_math.js`、`test/chart_math.test.mjs`；`mcp_bridge/` 的 `bridge_http.mjs`、`mcp_server.mjs`、`policy.mjs`、`tools.mjs`、4 个测试与 `README.md`；文档 `05_Web上位机与MCP设计及验收规范.md`、本文件、`mcp_bridge/README.md`、`03` §17。DOM ID 原 79 个仅删除 `bridgeToken`/`aiArmSec`，保留 77 个 + 新增 11 个 = 88 个唯一 ID；`PAGE_VERSION` 仍 `v4.0-mcp`。用户确认后布局微调：顶栏仅标题“Buck 数字电源 上位机”+ 居中连接状态 pill + 右侧串口控件；控制/触发捕获按钮并入实时波形与捕获查看器卡片头部第一行；连接与状态卡片移至 `<main>` 下方全宽显示（详见 `03` §17.4）。
  - 自动检查实测：9 个改动 JS/MJS `node --check` 全部通过；`node --test web_console/test/chart_math.test.mjs` **9/9 通过**；`node --test` 改写后的 4 个 MCP 测试文件 **22/22 通过**（按改写后实际项数记录）；旧主题色 grep 无残留；token/限时残留 grep 无匹配；`expiresAt` 仅保留恒 `null` 兼容字段与注释；DOM ID 与 `app.js` `$('id')` 引用核对 88/88 无缺失。
  - **未做（按用户 2026-12-16 指示本轮只施工不验收）**：§6.3 桌面 Chrome/Edge 逐项视觉/交互验收、无板/有板浏览器轮次、COM6 真机回归、MCP 真机端到端复测均未执行；不得把上述主机检查当作浏览器或真机 PASS。详见 `03` §17。
- **v4.0 修复后上板（2026-12-16，COM6/ST-Link，审核方实测）**：
  - 烧录校验成功，启动横幅 `Buck_F103c8t6 v4.0`；`help` 含新命令，`stat`/`raw`（`IV=1`、`NTCTO=0`、`VREF=5000`）/`diag` 格式正确；1 Hz 带单位状态行正常。
  - 串口硬件协议测试 **24/24 项通过**：`stream 500` 连续 10 s 收到约 5026 帧（理论 5000，±2% 内），CRC 错 0、序号丢失 0，期间混发 `stat/raw/diag` 回复完整无截断，`diag` TXDROP/RXDROP/CAPDROP/TICKLOSS/TEXTDROP 全 0；`stream 0` 后 1 Hz 状态行恢复；`cap arm now/stop/start 20k` 均产生 `CAP DONE 2048 20k <trig>`，`cap dump` 64 块/2048 样本/OFFSET 连续/CRC 0 错，结束后 `CAP IDLE`；`cap dump` 空捕获、非法触发源/速率、`cap abort`、`cal save` 的 `ERR: STREAM ON`/`ERR: CAP BUSY` 守卫均通过（详见 `03` §15）。
  - **边界**：本次实测时输出 V≈2 mV、I=0 mA（D=359，STATE=RUN），**功率级未在闭环工作点**；验证范围为启动、串口协议、遥测/捕获/守卫逻辑，不包含功率级、闭环、保护注入、效率/纹波/温升；且为 10 s 阶梯测试，不等同 T1（10 min）等完整台架项。
- **MCP M4 真机端到端（2026-12-16，部分项；原始记录见 `03` §16）**：
  - 环境：v4.0 最终构建 + COM6（人工连接）+ 桌面 Edge 页面（`127.0.0.1:8000`，桌面快捷方式启动）+ 真实本地桥/`mcp_server.mjs` v1.0.0（15 工具，仓库外自建 NDJSON stdio 宿主）+ 带载约 5 V/1 A；页面开启 600 s 授权并实际走到到期自动关闭；末段用户撤载。
  - 已实测通过/覆盖：T32 MCP 协议与错误码（`initialize`/`tools/list` 15 工具/`ping`/`-32601`/`-32602`/stdout 纯协议/stderr 无 token）；T30 鉴权/CORS/OPTIONS/仅 loopback 监听；T33 armed 白名单控制、`cal` 永禁、非法参数拒绝、5 条/s 限速、连续 `start` 间隔、到期自动 disarm、未 armed 全量 `NOT_ARMED` 与 `stop` 允许；T35 数据工具一致性、`stream 500`（约 985 帧/CRC 0/丢帧 0）、`web_get_samples` 含 `duty/vRaw/iRaw` 且不改缓冲、`wait_for`；T36 捕获全流程（`now`/`stop`/`start` 触发、`capture_status`、`dump` 64/64 块 2048 点约 0.77 s、`summary`/`get`、`abort`、`fault` 布防+中止、错误路径，`diag` 全 0）；带载下 `set 4500/5000`、`stop`/`start` 闭环正确；日志含 `USER/AI/SYS/MCP` 来源。
  - 未完成与发现的问题见 §2.3、§2.4 与 `03` §16.3～§16.4。

- **2026-12-17 上位机视觉与排布优化（P0–P3，主机与无头浏览器；真机/人工验收未做）**：
  - 结构：`index.html` 重排为顶栏（三枚状态 pill）+ 两级读数条 + 左右两列（左 340px 控制台、右示波屏）+ 诊断抽屉（`#diagDrawer`，默认收起）；DOM ID 由 88 增至 90（新增 `setEcho`、`diagDrawer`，未删除任何 ID），`data-cmd`、协议命令、`PAGE_VERSION`、MCP 快照字段与 CSV 列名全部未变。
  - 视觉：字阶 6 级（42/22/15/13/12/11.5px）；暗色只保留两块画布（空态 27.5%、有数据 39.3%，原 49.4%）；空态画布收缩为 210/190px；`--faint` 提升到 `#6F7479`（≥4.5:1）；最小点击目标 26/30/34px。
  - 主机检查：9 个 JS/MJS `node --check` 通过；`node --test web_console/test/chart_math.test.mjs` 9/9；DOM ID 90/90 唯一、`app.js` 87 个 `$('id')` 引用全部命中。
  - 无头 Chromium 渲染（1600×1000 / 1366×900 / 1024×900 / 900×900）：1600 页面总高 1174px（空态）/1114px（有数据），四档无横向溢出；**模拟串口**（注入 `navigator.serial`，500 Hz 16 字节帧 + 2048 点捕获块）验证：读数 `5.002 V / 1.020 A / 42.0 %`、`设定 5000 mV · 实际 5002 mV（+2）`、图例实时值/Vpp/Ipp、`窗口/累计/刷新/CRC` 统计、捕获 `2048 点完整，块 64/64，CRC 全对` 均正确，页面无 console error。
### 2.3 未验证 / 未达标

- **v4.4 过温保护新行为（2026-12-21）未上板验证**：固件 v4.4 构建通过但**未烧录**（本机无 ST-Link，`No debug probe detected`）；82 ℃±1 ℃ 报警（仅提示）、显示 >83 ℃ 持续 60 s 关断（期间回落清零重计）、≤80 ℃ 冷却自动重启（不占 3 次重试锁存）、DISABLED 不计数不自动起、OLED `HOT` 闪烁与故障页 `OT COOLING  AUTO` 文案、上位机 `hot` 样式，均未经台架注入/热成像验证；阈值码 2423/2484/2348/2551 仅经 node 按 `calib.c` 同表复验。
- **v4.3 NTC 显示校准（2026-12-21）未上板验证**：分段线性校准仅在 4 个热成像锚点区间（查表 267～549，即约 23～72 ℃）验证，区间外为外推（低温端 t≤267 用固定 −37、高温端 t≥549 用斜率 0.476外推）；固件 v4.3 构建通过但**未烧录**（本机无 ST-Link），OLED/UART/上位机实际显示温度与热成像复测未做；上位机页面 `js/ntc.js` 换算已同步同一修正。v4.3 口径下保护按 raw 阈值 2291/2611（用户当时要求报警阈值 80 ℃ 不变），OT 关断时显示约 83.9 ℃；**v4.4 已按新行为改为 2423/2484/2348/2551（见上一行）**。
- **v4.1/v4.2 控制环与采样链优化（2026-12-17）未全面验证**：v4.1 已通过 Keil 0E/0W 构建并经 ST-Link 烧录校验（`03` §2.5），串口未连接未验证，台架仅测得 5 V/2 A 效率 84.0%（`03` §2.6）；v4.2（Q8 定点低通消隐整数截断稳态偏置、上电 ADC 自检提示）已通过 Keil 0E/0W 构建，并于 2026-12-21 烧录校验、读回 0 差异，完成串口/MCP/示波器联通（`03` §2.8）与 5 V/1 A 首次台架实测（`03` §2.9：启动无过冲 Vmax 5008 mV/Imax 1025 mA；稳态 V≈5000 mV、I≈1025 mA、D=180；U30 端纹波 89.2 mVpp@200 kHz，高于 ≤30 mVpp 目标）。待台架确认/补测：2 A 纹波与效率、Q8 低速滤波稳态偏置消除效果、`ADC:0 CHECK TIM3 TRGO / ADC CLOCK` 正常硬件不出现、3.3↔5.0 V `set` 阶跃超调与电流冲击、3.8 A 后备与 3.3 A 限流注入及捕获尖峰保真。
- **上位机视觉与排布优化（2026-12-17）的人工/真机验收未做**：真机 COM6 回归、MCP 桥联调、§6.3 浏览器人工验收（Chrome/Edge 无板 + 有板两轮）、实际触控/键盘逐项走查均未执行；§2.2 中的主机检查与模拟串口结果不得当作真机或人工验收 PASS。

- **功率与保护基线**：效率 ≥85%（v3.5 实测 78.7%，未达，Q1 最热）；纹波 ≤30 mVpp（初步 ≈102 mVpp，方法待复核）；3 A 稳态温升；3.3 A 限流、3.8 A 后备、BKIN 注入、NTC 开路/短路/过温注入；看门狗、拔 OLED 降级；短路安全、调整率、长期可靠性。
- **v3.7/v3.8 专项仍待上板验证**：正常回归全项、IV=0 拒绝启动（`ERR: IERR`/AS=3/不启动 PWM）、ADC 故障码 5 注入、`cal save/reset` 在 0xFC00 布局下持久化与复位、`raw`/`set`/`cal` 错误回复、状态行字节一致性、OLED 拔插 5 s 恢复（Probe 路径）、5 V/2 A 回归、NVIC 优先级抖动示波器确认。注：v4.0 修复后已实测启动与基础串口/捕获协议，但以上专项未逐项完成。
- **v4.0 P0–P3 剩余台架项**：P0 基线（v3.8 备份回归、20 kHz ISR 基线时间、主循环最坏延迟、栈高水位、COM6 Web Serial 原生连接/关闭与拔插）；T1（10 min 流）与 T21/T22（长时文本/节拍）；T5 与 `stat`/`raw` 对照；T6 20 kHz ISR 时序/Overrun 实测；T8 `fault` 触发与预触发位置/±1 采样点精度实测；T9 捕获期间故障注入；T11 栈高水位（构建已过）；T12 全量回归；T13 30 min 带载；T14 断电/复位；T23 FIFO 强制溢出与恢复；T24 `cap dump` 与 `stream` 并发；T26 流中刷新/重连；T28 RAM/栈高水位；T15/T16/T17/T19/T20 Web Serial 原生与浏览器端实测（T3/T4/T7/T25/T27 已在 §2.2 阶段验证中覆盖基础路径，完整标准项仍须按 `05_Web上位机与MCP设计及验收规范.md` §6.1 记录）。
- **v4.0 MCP M4 真机验收剩余项**：T37 30 min 连续协同（流+捕获+armed `set/start/stop`）、USB 拔出/重插恢复、页面刷新/桥重启恢复、单活动页面替换真机、用户点击 stop 自动 disarm、`aiMaxVrefMv` 下调后的拒绝、真实第三方 MCP Host 客户端兼容性；Web Serial 原生 `requestPort()` 连接路径未验证（本轮 COM6 由人工连接）；本轮发现的后台标签页 armed 新鲜度闪断、流中 `status` 快照滞后、`capture.trig` 滞后待整改（见 §2.4 与 `03` §16）。主机测试与无串口/COM6 协议测试不等于 MCP 验收通过。

### 2.4 已知问题与实现边界

详见 `04` §3 硬约束与 `03` §9 待办。重点：

- `IV=0`（电流零点 >200）已禁止启动（`ERR: IERR`/AS=3），代码完成、**待上板验证**；高功率测试前仍先确认 `IV=1`。
- 默认电流增益 4257 为**本板**标定值；换板/换 R3/换 INA180 必须重标。
- Flash 最后一页（0x0800FC00）由链接器保留（IROM1=0xFC00），代码超 63 KB 直接链接报错。
- 3.3 A 限流回差与保护快速采样通道/采样相位未做（待保护注入实测）；运行时 IV/采样通道监测、Flash 校准双备份/原子性、主机端单元测试（固件）、NTC 忙等优化未做。
- NVIC 中断优先级由 `BSP_IRQ_Init()` 统一设置（DMA1_Ch1=0，TIM4/USART1/DMA1_Ch4/DMA1_Ch6=1，I2C1_EV/ER=2）；抖动待示波器确认。
- 阶段 3 测试记录尚未建立；保护注入与降级测试完成后再决定是否单独成档。
- `TICKLOSS` 只统计 TIM4 1 ms 回调周期丢失；捕获延后回复队列固定 16 条，满后静态丢弃；捕获无重传；`CAPTURE_MAX_POINTS` 可改 3072 但须先过 T28。
- `stream 1000` 紧凑帧/Web 解析已实现但属 P4 未验收档，默认验收档仍为 `stream 500`；校准向导、中文字段映射、前端 NTC 表、10k/1k 抽点、`set` 触发、全量 CSV 属 P4（未启动、冻结）。
- **MCP 真机发现（2026-12-16，待整改，详见 `03` §16.3）**：
  - **后台标签页 armed 新鲜度闪断（高）**：页面切到后台时浏览器节流定时器，`publishState` 偶发 >1 s；桥 `isArmedNow()` 的 1 s 新鲜度阈值使 `/api/health` 的 `aiArmed` 瞬时变 `false`（`stateAgeMs` 在 1000 ms 边缘波动），MCP 控制/等待可能偶发 `NOT_ARMED` 或提前误判到期。
  - **流模式 `status` 快照滞后（中）**：`stream 500` 期间固件暂停 1 Hz 文本状态行，`web_get_state.status` 保留旧值（例如板已 `stop` 为 DISABLED/V=56 mV 仍显示旧 RUN/V=4998），`latestFrame` 与 `stat` 为真实值。
  - **`capture.trig` 快照滞后（低）**：`web_get_state.capture.trig` 取上次已上传捕获的 `state.cap.trig`，新 `CAP DONE` 需 `cap_status`/`cap_dump` 后才更新；`web_capture_status`/`dump` 与页面状态文本正确。
  - **空闲 `cap dump` 错误码（低）**：`web_capture_dump` 把固件 `ERR: CAP IDLE` 包为 `error:"BUSY"` + 明确 message。
- **Web 实时波形显示问题（2026-12-16 可视化评审发现；已在本次可视化改版中修改，浏览器/真机实测未做）**：原问题为 Y 轴固定 2/3 位小数在 ±10 mV/几 mA 范围出现重复刻度、左右双 Y 轴独立 auto 刻度且右轴无网格导致刻度不对齐、`chart.js` 抽点把 min/max 索引排序连折线形成密集竖条、X 轴为绝对秒数、`帧 N` 是累计帧数、图例在绘图区内无实时值、缺设定值线/Vpp/Ipp、后台标签页显示 `0.0 fps`。本次按计划改为 `niceRange` 自适应小数位与最小跨度（V ≥40 mV、I ≥20 mA）、左右轴各 4 等分对齐、像素桶均值线+min/max 包络、相对时间轴 `-10s…0s`、暗屏内图例实时值/Vpp/Ipp/窗口、设定值虚线、Tooltip、fps 口径修正、KPI 横条与空态动作按钮；代码与 `chart_math` 单测已通过，**§6.3 浏览器逐项验收未执行**。

### 2.5 唯一待办与防止重复施工边界（2026-12-16 对齐）

**已完成，不要重复施工**：
1. v4.0 P1–P3 代码、Web 控制台、uPlot vendor、协议/解析自检；
2. MCP M0–M3 代码、页面命令总线/AI 桥 UI、`mcp_bridge/` 15 工具、README 与测试（主机测试当前 22/22，2026-12-16 无 token/无到期语义改写后实测）；
3. 审核整改：页面接管竞态（409 `REPLACED` + 清除旧 armed/排队控制）、同值 `configure()` 重连、上传/`cap dump` 超时≥3 s；
4. 固件修复：UART TX `BASEPRI` 临界区、v3.8 遗留 `hadc1.Instance = ADC1` 启动 HardFault；Keil 0E/0W；v4.0 最终构建已烧录并完成 §2.2 串口协议 24/24 阶段验证；
5. 口径与需求文档同步：3.3 A/3.8 A 已写入 `00_项目口径.md` v1.8、SyRS v1.3、SRS v1.5、矩阵 v1.5、分册一二/PCB 调试说明及固件文档；
6. 桌面快捷方式 `Buck数字电源上位机`（`web_console/start_web_console.py`）；桌面 Edge 真机页面 + 本地桥 + `mcp_server.mjs` v1.0.0 + COM6 带载（约 5 V/1 A）的 MCP M4 基础链路实测（T30/T32/T33/T35/T36 核心路径、`set/stream/capture/start/stop`、到期自动 disarm，记录见 `03` §16；**历史阶段为 token + 限时授权，2026-12-16 本次已取消，见第 8 条**）；
7. 五号/六号文档合并为 `05_Web上位机与MCP设计及验收规范.md`，删除重复施工进度/阶段表/已完成事项；需求与口径文档阈值已同步；
8. **2026-12-16 Web 可视化改版 + MCP 协同简化施工**（原可视化改版施工计划 v3 全部代码/文档施工完成，设计与验收条款已并入 `05_Web上位机与MCP设计及验收规范.md`，勿重复施工）：暖灰机箱 + 石墨暗屏 + 信号橙视觉、`chart_math.js`（niceRange/包络抽点/相对时间格式）、图表 Tooltip/设定值线/图例实时值/Vpp/Ipp、按钮全中文与标题右侧左对齐工具栏、KPI 横条/故障条/底部暗屏带；取消页面/桥 token 与限时授权（`permissions.expiresAt` 恒 `null`，运行时只认 `aiArmed === true`）；主机检查：JS/MJS `node --check` 全部通过、`chart_math` 9/9、MCP 测试 22/22、旧色与 token 残留 grep 0、DOM ID 88/88。**浏览器 §6.3 验收与真机回归按用户 2026-12-16 指示本轮未做**（见 `03` §17）。

9. **2026-12-17 上位机视觉与排布优化 v1（P0–P3）**：两级读数条、左控制台/右示波屏 + 诊断抽屉、按钮四级与“更多命令”、空态画布收缩、顶栏三枚状态 pill、桥错误中文化；DOM ID 90 个、`data-cmd`/协议/MCP 字段不变；主机检查与模拟串口渲染通过，人工/真机验收未做（见 §2.3）。方案文档 `06_上位机视觉与排布优化方案_v1.md`。

10. **2026-12-17 上位机 v2 优化（按审核意见；勿重复施工）**：状态派生与控件可用性、全局反馈 Toast、AI 授权吸顶条与轻量确认、故障条吸顶与状态新鲜度、捕获三步流程与设备/查看器状态分离、录制开关化、实时流控制移入波形卡头、诊断抽屉读取入口与日志筛选、空态三步引导、禁用态与对比度 token、≤1100px 吸底运行条；改动文件 `web_console/index.html`、`css/app.css`、`js/app.js`、`js/bridge.js`，DOM ID 130 个，协议/`data-cmd`/MCP 快照字段不变；主机与无头模拟串口检查通过，**真机/人工验收未做**（见 §2.1、§2.3）。**未做**：固件流帧携带状态/故障位（属串口协议变更，须先改 `05_Web上位机与MCP设计及验收规范.md` 再实施）。

**剩余施工面（按顺序；不要多头重复）**：

A. **MCP M4 剩余项与真机缺陷整改（当前主线，优先）**
- 本次可视化改版 + MCP 协同简化后，浏览器 §6.3 验收（无板/有板）与真机回归尚未执行，需在后续验收轮补做：无 token 连接桥、`expiresAt=null`、不限时授权与手动撤销/stop/reset/页面卸载/串口断开 disarm、`web_get_samples.t` 仍为绝对秒、捕获查看器 2048 点/光标索引、15 工具兼容；
- 整改 `03` §16.3 发现的问题：后台标签页 armed 新鲜度闪断（高）、流模式 `status` 快照滞后（中）、`capture.trig` 快照滞后（低）、空闲 `cap dump` 错误码（低）；整改后复跑主机测试与真机回归；
- 补做：T37 30 min 连续协同（流+捕获+armed `set/start/stop`）、USB 拔出/重插恢复、页面刷新/桥重启恢复、用户点击 stop 自动 disarm、`aiMaxVrefMv` 下调拒绝、单活动页面替换真机、真实 MCP Host 兼容性、Web Serial 原生 `requestPort()` 连接路径；
- 未通过项如实记录，不得写 PASS。

B. **v4.0 P0–P3 台架剩余项（与 A 共用测试记录但独立签收）**
- v4.2 台架验证（当前主线硬件侧；2026-12-21 已烧录校验、读回 0 差异，完成串口/MCP/示波器联通（`03` §2.8）与 5 V/1 A 首测（`03` §2.9：启动无过冲、稳态 V≈5000 mV/I≈1025 mA/D=180、U30 端纹波 89.2 mVpp@200 kHz））：上电串口横幅 `Buck_F103c8t6 v4.2` 逐字与正常硬件不出现 `ADC:0 CHECK TIM3 TRGO / ADC CLOCK` 核对；Q8 低速滤波稳态偏置消除效果与显示/遥测精度；2 A 纹波/效率/温升；3.3↔5.0 V `set` 阶跃超调与电流冲击（本轮因探针极性未完成）、3.8 A 后备/3.3 A 限流注入、捕获尖峰保真（`README.md` §2.3）；
- P0：v3.8 备份回归、20 kHz ISR 基线时间、主循环最坏延迟、栈高水位、COM6 原生 Web Serial 开关/拔插；
- T6（GPIO/DWT 实测 ISR 最坏时长与 Overrun=0）、T28（栈高水位），据此定稿 2048/3072 点；
- 长时项可合并一次 30 min 带载运行，同时覆盖 T1/T13/T21/T22/T37 的连续性与稳定性部分，但各项按各自通过标准逐条核对并保存原始数据；
- 其余零散项：T5、T8（`fault` 触发/预触发位置/±1 点）、T9/T23/T24/T26、T11/T12/T14、T15–T17/T19/T20；
- 保护阈值 3.3 A/3.8 A 与 BKIN/NTC/ADC 故障注入实测（`03` §9 未闭环基线一并处理）。

C. **P4 可选增强（冻结）**
- 1000 Hz 验收、10k/1k 抽点、`set` 触发、校准向导、中文字段映射、前端 NTC 表、uPlot 30 s@1000 Hz、全量 CSV 增强。须 A、B 完成后由用户明确启动，当前不得施工。

D. **Web 可视化改版 + MCP 协同简化（2026-12-16 已施工完成，勿重复施工；浏览器/真机验收未做）**
- 依据可视化评审与 `03` §16.3 item 6 及施工计划 v3：已完成暖灰机箱 + 石墨暗屏 + 信号橙改版；Y 轴自适应小数位/最小跨度与左右轴对齐；像素桶均值线 + min/max 半透明包络；相对时间轴 `-10s…0s`；图例实时值/Vpp/Ipp、设定值线、Tooltip、KPI 横条/故障条/底部暗屏带；按钮全中文与标题右侧左对齐工具栏；fps 与窗口/累计帧口径修正；取消页面/桥 token 输入与校验、AI 限时到期逻辑（`expiresAt` 恒 `null`，只认 `aiArmed === true`，保留手动撤销/stop/reset/页面卸载/串口断开自动 disarm 与 loopback+Origin 白名单）。
- 主机检查已通过（见 §2.2 与 `03` §17）；**按用户 2026-12-16 指示本轮只施工不验收，§6.3 桌面 Chrome/Edge 逐项验收与 COM6/真机回归未做**，后续在 A 的验收轮补测。设计与验收条款已并入 `05_Web上位机与MCP设计及验收规范.md` §4.3–§4.5、§6.3–§6.4 与 §7.1；原施工计划 v3 归档于 `备份/06_Web上位机可视化改版施工计划_v3_归档_2026-12-16.md`。

**禁止事项**：不重做已完成项；不改 v4.0 串口协议（除非新发现缺陷并按 `05_Web上位机与MCP设计及验收规范.md` 先改规格）；不提前 P4；不把未实测项写成已验证；不静默改保护阈值/校准/引脚。

---

## 3. 版本沿革

| 日期 | 版本 | 变更 |
|---|---|---|
| 2026-12-21 | v4.4 | 过温保护新行为（用户要求）：报警 82 ℃±1 ℃（raw≤2423 置/raw≥2484 清，仅提示不关断）；显示 >83 ℃（raw≤2348）持续 60 s（100 Hz×6000 次）关断，期间任一次回落到 ≤83.0 ℃ 计时清零；冷却到 ≤80.0 ℃（raw≥2551）自动清故障并重启（不占 3 次重试锁存、不进 FAULT_LOCKED）；DISABLED/手动停止不计数不自动起。`protect.h/.c` 阈值宏与注释更新、`s_ot_cnt` 改 `volatile uint16_t`、新增 `s_temp_alarm`/`s_output_active` 与 `PROTECT_SetOutputActive()`/`PROTECT_IsTempAlarm()`；`app_state.c` 每 10 ms 同步带载状态、OT 分支旁路 3 次锁存、FAULT_RETRY 内等冷却自动重启；`ui.h/.c` 新增 `temp_alarm`、HOME 温度槽 500 ms 交替 `HOT`、故障页 `CAUSE: TEMP > 83C`/`OT COOLING  AUTO`、断言 2348；`fw_version.h` `v4.4 BUILD 12-21`；`web_console/js/app.js`+`css/app.css` dashTemp ≥82.0 ℃ 加 `hot`（`--red`）；Keil 0E/0W（Code=34220、RO=7984、RW=296、ZI=13840，ROM 42500 B/RAM 14136 B），hex SHA256 `edeff3909c1d48b3e80302ccacb7bc5a6db9a26936ad3a2e75a3ae9db5d018b1`；**仅构建未烧录（本机无 ST-Link，`No debug probe detected`），未上板；阈值码 node 按 v4.3 显示校准复验通过，过温行为台架未验证** |
| 2026-12-14 | v3.0 | 基础固件、20 kHz PI、保护、基础 UI；编译 0E/0W |
| 2026-12-15 | v3.2/v3.3 | 自启动、UI 重构、TIM3 TRGO 触发、BKIN 极性修复 |
| 2026-12-15 | v3.4 | PI 阶梯整定、上板测试 |
| 2026-12-16 | v3.5 | Flash 校准持久化、`cal save/reset`、PI 147/14、状态行扩展、1/1.5/2/3 A 标定 |
| 2026-12-16 | v3.6 | OLED 四页重构（HOME/SCOPE/LOG/SYSTEM）+ FAULT 抢占、SCOPE 波形/刻度、SYSTEM 诊断、故障页 K3 长按复位 |
| 2026-12-16 | v3.7 | 启动门禁（IV=0 拒绝启动、ADC 故障码 5）、`raw` 命令、`set/cal` 错误回复、IROM1 缩至 0xFC00；仅构建 |
| 2026-12-16 | v3.8 | 清理未用 API、初始化去重（GPIO/ADC 统一 BSP）、`BSP_IRQ_Init`、OLED Probe、负载条分母/断言；仅构建（后暴露 `hadc1.Instance` 遗漏，见 v4.0 修复） |
| 2026-12-17 | v4.1 | ADC 快/慢通道分离（`BSP_ADC_Callback_t` 同时传 10 组均值快值与 `(3y+x)/4` 低通慢值；`CTRL_PI_OnAdc()` 保护/捕获用快值，PI/显示/遥测用慢值）；`ctrl_pi.c` 增加占空比变化率限制 `CTRL_PI_DUTY_SLEW=1` 码/拍与限速期间条件积分抗饱和；Keil 0E/0W（Code=33764、RO=7984、RW=280、ZI=13840，ROM 42028 B/RAM 14120 B）；**已烧录（`Download verified successfully`），未串口/未上板**；台架仅测 5 V/2 A 效率 84.0% |
| 2026-12-21 | v4.3 | 仅改 NTC 显示换算（保护阈值与保护逻辑不动）：`Service/calib/calib.c` 查表插值结果上叠加 4 点分段线性显示校准（新增静态 `ntc_display_corr()`，全部有效返回路径统一经它修正：t≤267→t−37；267<t<412→(267,230)–(412,510)；412≤t≤507→(412,510)–(507,700)；507<t<549→(507,700)–(549,720)；t≥549→720+(t−549)×476/1000；整数、int32_t 中间量；`s_ntc_table[]` 与 4000/41 判定不变）；锚点来自 2026-12-21 热成像 4 点实测（3696/3418/3184/3070 → 23.0/51.0/70.0/72.0 ℃）；`web_console/js/ntc.js` 同步同一修正（node 逐点验证 6 点全命中）；`Core/Inc/fw_version.h` `v4.3 BUILD 12-21`；Keil 0E/0W（Code=33984、RO=7984、RW=292、ZI=13836，ROM 42260 B/RAM 14128 B），hex SHA256 `1b8030a16453d0208d6cb89881b9777878d9fc16f62a584379ade99d31e993de`；**仅构建未烧录（本机无 ST-Link，`No debug probe detected`），未上板；校准仅锚点区间验证、区间外外推，未做台架温度复测** |
| 2026-12-17 | v4.2 | v4.1 两项保留；新增 Q8 定点分数一阶低通（`BSP/adc/bsp_adc.c`：V/I 慢通道与 ADC2 NTC 改用 uint32_t Q8 状态，`q8=(3*q8+(sample<<8)+2)/4`、输出 `(q8+128)>>8` 四舍五入，首样本 `q8=sample<<8`，`BSP_ADC_Init()` 清零，NTC 超时失效清 `s_ntc_q8`，消除整数截断最多 3 码稳态偏置；快通道/回调签名/GetVRaw/GetIRaw/GetNTCRaw/标定零点路径不变）；`Core/Src/app.c` `App_Init()` 横幅/IERR 后若 `BSP_ADC_GetConvCount()==0` 追加 `ADC:0 CHECK TIM3 TRGO / ADC CLOCK`；`Core/Inc/fw_version.h` `v4.2 BUILD 12-17`；Keil 0E/0W（Code=33860、RO=7984、RW=292、ZI=13836，ROM 42136 B/RAM 14128 B，余 6352 B），hex SHA256 `95785f66f4aa442af000f251e14bd82c60dc352f598d12ff40941aed3c9877c2`；2026-12-21 已烧录并通过 ST-Link 校验、读回 0 差异、串口/MCP/示波器联通（`03` §2.8），并完成 5 V/1 A 首测（`03` §2.9：Vmax 5008 mV/Imax 1025 mA，稳态 V≈5000 mV/I≈1025 mA/D=180，U30 端纹波 89.2 mVpp@200 kHz），2 A/阶跃/保护注入待测 |
| 2026-12-16 | v4.0 | TIM4 1 ms、`Service/telemetry`（500/1000 Hz 帧）、`Service/capture`（2048 点/25% 预触发/32 点块）、UART TX DMA FIFO、`stream/cap/diag/help`、Web 控制台（uPlot 1.6.32）；随后二次修复 1000 Hz SEQ、DMA 竞态、上传延迟回复、TICKLOSS/TEXTDROP 等 |
| 2026-12-16 | v4.0 + MCP（Web v1.1） | MCP 协同：`command_bus.js`、`bridge.js`、AI 桥 UI、`mcp_bridge/`（零依赖 MCP stdio NDJSON + 127.0.0.1 HTTP 桥、15 工具、主机测试通过）；审核整改接管竞态/同值重连/超时；前置修复 UART `BASEPRI` 与启动 HardFault（`hadc1.Instance=ADC1`）；Keil 0E/0W（Code=33684/ROM 41948）；**v4.0 已烧录，COM6 协议 24/24 阶段验证通过**；口径需求文档同步 3.3/3.8 A |
| 2026-12-16 | v4.0 + MCP 真机验收（部分） | 桌面快捷方式 `Buck数字电源上位机` + `web_console/start_web_console.py`；05/06 两份设计文档合并为 `05_Web上位机与MCP设计及验收规范.md`；MCP M4 真机基础链路（T30/T32/T33/T35/T36、带载 `set/stream/capture/start/stop`、到期自动 disarm）实测记录见 `03` §16；T37 30 min 等剩余项与 4 项新发现问题见 §2.3/§2.4（待整改/待优化） |
| 2026-12-16 | Web 可视化改版 + MCP 协同简化（施工完成，待验收） | 暖灰机箱 + 石墨暗屏 + 信号橙；`chart_math.js`（niceRange/包络抽点/相对时间格式）、均值线+min/max 包络、左右轴对齐、相对时间轴、图例实时值/Vpp/Ipp、设定值线、Tooltip；KPI 横条/故障条/底部暗屏带；按钮全中文 + 标题右侧左对齐工具栏；DOM ID 88 个（删 `bridgeToken`/`aiArmSec`，增 11 个）；取消 MCP token 与限时授权（`expiresAt` 恒 `null`、只认 `aiArmed===true`，保留手动撤销/stop/reset/页面卸载/串口断开 disarm 与 127.0.0.1+Origin 白名单）；主机检查 `chart_math` 9/9 + MCP 22/22 通过、`node --check` 全部通过、旧色与 token 残留 grep 0；浏览器 §6.3 与真机验收未做（用户指示本轮仅施工） |
| 2026-12-16 | 文档合并整理 | 已完成的可视化改版施工计划（原 06 v3）设计与验收条款并入 `05_Web上位机与MCP设计及验收规范.md`：新增 §4.3 视觉规范（令牌/用色/字体）、§4.4 页面结构/中文文案/DOM 契约、§4.5 图表算法与数据契约、§6.3 浏览器人工验收清单、§6.4 主机自动检查，补充 §7.1 风险；按当前实现修正卡片布局描述；原施工计划移入 `备份/` 归档，README 与 `03` §17 引用同步；无代码改动 |

下一次改版本时只需改 `Core/Inc/fw_version.h` 的 `FW_VERSION_TEXT`/`FW_BUILD_TEXT` 宏，并同步 `03` 记录、本文件 §2 与 §3。

---

## 4. 目录与工程

- `Buck_F103c8t6/`：主固件（Keil 工程在 `MDK-ARM/Buck_F103c8t6.uvprojx`；工程规则见 `Buck_F103c8t6/AGENTS.md`）。
- `web_console/`：串口 Web 上位机静态页面（`index.html`、`css/app.css`、`js/{serial,protocol,chart,chart_math,app,ntc,command_bus,bridge}.js`、`test/chart_math.test.mjs`、`start_web_console.py`（桌面快捷方式启动器）、`vendor/`）。
- `mcp_bridge/`：本地 MCP 服务与 HTTP 桥（`mcp_server.mjs`、`bridge_http.mjs`、`policy.mjs`、`tools.mjs`、`README.md`、`test/*.test.mjs`；零 npm 依赖）。
- `备份/`：施工前固件 Hex 备份（`Buck_F103c8t6_v3.8_2026-12-16.hex`）与已完成的施工计划归档（`06_Web上位机可视化改版施工计划_v3_归档_2026-12-16.md`）。
- `Test_F103c8t6/`：阶段 1 独立测试固件（仅 3V3，不驱动功率级）。
- 文档：`01_固件说明书.md`、`02_阶段1_基础外设测试记录.md`、`03_阶段2_主固件上板测试记录.md`、`04_固件修改指导书.md`；设计与验收规范 `05_Web上位机与MCP设计及验收规范.md`（由原 05/06 合并，并已并入 Web 可视化改版与 MCP 协同简化的设计与验收条款）；已完成的可视化改版施工计划 v3 原文件归档于 `备份/06_Web上位机可视化改版施工计划_v3_归档_2026-12-16.md`（施工记录见 `03` §17）。
