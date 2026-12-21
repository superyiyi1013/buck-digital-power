---
name: buck-web-console-mcp
description: 通过本机 Web 上位机与 MCP 桥操作和读取 Buck 数字电源：COM6 串口命令、输出状态、500/1000 Hz 遥测流、20 kHz 波形捕获。适用于需要通过上位机/MCP 跑实验和记录数据的场景；与示波器读取完全独立。
---

# 上位机 / MCP 桥操作

## 连接与位置

- Web 上位机：`http://127.0.0.1:8000/web_console/`
- 本地 MCP / HTTP 桥：`http://127.0.0.1:18123`（MCP 工具名以 `mcp__buck-web-bridge__web_*` 暴露）
- 串口：COM6，CH340（VID:PID `1A86:8010`），115200-8-N-1
- 先调用 `web_get_bridge_status` 确认 `page.connected`、`serial.connected`、`armed.aiArmed` 和队列状态。
- 桥与页面/串口关系：AI 请求先到桥，由页面轮询执行后回结果；串口由页面独占连接，其他程序不能同时打开 COM6。

## 可用 MCP 工具

只读：

- `web_get_bridge_status`：桥、页面、固件版本、AI armed、队列
- `web_get_state(detail="summary"|"full")`：页面状态快照（status、latestFrame、stream、diag、capture、permissions）
- `web_get_samples(windowSec=1..30, maxPoints=1..1000, series=["v","i","d","vRaw","iRaw"])`：读取环形缓冲样本，不占串口
- `web_get_logs(limit, kind)`：读取日志
- `web_wait_for(condition, timeoutMs, pollMs)`：等待 `stateIn`/`streamMode`/`captureState`/`minFrames`/`aiArmed` 等条件
- `web_capture_status`、`web_capture_summary`、`web_capture_get(offset, limit<=256)`：读取已上传捕获
- `web_export_note`：查看可导出状态

控制（需页面开启“允许 AI 控制”，`aiArmed=true`）：

- `web_send_command(command, timeoutMs)`：白名单文本命令；`help/stat/raw/diag/cap status/stop` 始终允许；其它控制命令需 armed
- `web_stream_start(rate=500)` / `web_stream_stop()`：开启/关闭 500 Hz 遥测流
- `web_capture_arm(trigger="now"|"start"|"stop"|"fault", rate="20k")`：布防捕获
- `web_capture_dump(timeoutMs=1000..10000)`：上传捕获块（64 块/2048 点，约 0.8 s）

## 串口命令与状态

```text
stat  -> STATE=... F=... R=... FC=... V=<mV> I=<mA> D=<CCR> NTC=<raw> AS=<0..3> I0=... IV=<0|1> VG=... IG=...
raw   -> RAW V=<raw> I=<raw> NTC=<raw> NTCTO=<n> VREF=<mV> I0=<n> IV=<0|1>
diag  -> DIAG TXDROP=... RXDROP=... CAPDROP=... TICKLOSS=... TEXTDROP=...
set <mV>  -> OK <实际mV>（钳位 3300..5000；非法输入返回 ERR: SYNTAX/RANGE）
start / stop / reset -> OK 或 ERR: STATE/FAULT/ADC/IERR
stream 0 | 500 | 1000 -> OK STREAM <rate>
cap arm <now|start|stop|fault> 20k -> OK CAP ARM / ERR: CAP BUSY / SYNTAX / RANGE
cap dump -> CAP BEGIN ... -> 二进制块 -> CAP END（非 DONE 回 ERR: CAP IDLE）
cal ... -> 仅用户手动；AI 永远 DENIED
```

- `stream 500`：500 Hz、16 B 全量帧（含 V/I/D 与 V_raw/I_raw），CRC-16；页面高帧率流常用档。
- `stream 1000`：1000 Hz、10 B 紧凑帧（无 V_raw/I_raw），CRC-8；P4 实验档。
- `cap` 20 kHz：2048 点、50 µs/点、固定 25% 预触发（`trigIndex=512`），传输 64 块。
- 捕获上传期间 `cap dump` 会暂停命令解析/流帧/1 Hz 状态行；上传完毕后恢复。

## AI 权限与限制（重要）

- 页面端与控制策略硬性规定：
  - `cal` 命令对 AI 永远 `DENIED`。
  - `stream 1000` 对 AI 永远 `DENIED`（`stream 1000 属 P4 未验收档，不开放给 AI`）；页面上的 1000 Hz 按钮默认禁用。需要 1000 Hz 时让用户在页面「诊断与日志」→「串口日志」输入框手动发送 `stream 1000`（用户来源允许）。
  - `web_stream_start` 工具只接受 `rate=500`；`stream 1000` 只能人工发送后再用 `web_get_samples` 读取（此时 rate=1000，`vRaw/iRaw` 为 null）。
- `stream 0` 也属于 control 命令，需要 `aiArmed=true`；遇到 `NOT_ARMED` 时让用户重新开启“允许 AI 控制”或手动发送 `stream 0`。
- `stop`/`reset` 由用户执行会立即撤销 AI 授权；AI 不要假设一直有控制权。

## 已知坑与处理

- **开流时状态行滞后**：`stream 500/1000` 开启期间固件暂停 1 Hz 文本状态行，页面 `status` 快照可能停留在旧值；需要准确状态时直接发 `stat`/`raw` 命令读取回复，或读取 `latestFrame`。
- **AI armed 新鲜度**：桥端 `aiArmed` 依赖页面状态新鲜度（约 1 s）；页面在后台时可能瞬间变 `NOT_ARMED`，重试一次或让页面保持前台/重新授权。
- **负载/状态切换**：用户可能在外部换负载或停输出，读到的 `stat` 可能瞬间跳变；抓取前、后各读一次 `stat`/`raw`，记录对应工况（如 `V=5003 I=1021 D=180`）。
- **`FC` 是累计故障次数**：`F=0` 表示当前无故障；`FC>0` 说明历史上发生过故障，不要把它当成当前故障。
- **捕获状态显示**：设备侧 `CAP DONE` 与页面已上传数据是两套状态；上传完后 `web_capture_dump` 才会把页面捕获置为完整；空捕获 dump 可能返回 `BUSY`+`ERR: CAP IDLE`。
- **读取样本窗口**：`web_get_samples` 的 `maxPoints` 最大 1000，窗口样本会被均匀抽样；需要完整 500 Hz 数据时用 `windowSec=2, maxPoints=1000`（正好 1000 帧）。
- **上位机测量边界**：`stream 500/1000` 是慢滤波值，`cap 20k` 是 50 µs 窗 10 组均值，均不能真实测量 200 kHz 开关纹波；上位机适合测启动/稳态/阶跃趋势、V/I/D、NTC 原始码、遥测完整性与捕获完整性。

## 典型实验流程

1. `web_get_bridge_status`、`web_get_state` 确认页面/串口/armed。
2. `stat`、`raw`、`diag` 记录当前输出与健康状态。
3. 启动/阶跃：`web_capture_arm(trigger="start"|"now")` → 发送 `start`/`set` → `web_wait_for(captureState="DONE")` → `web_capture_dump` → `web_capture_summary`/`web_capture_get` 读取数据。
4. 稳态遥测：`web_stream_start(500)` → `web_wait_for(minFrames=...)` → `web_stream_stop` → `web_get_samples(windowSec=2, maxPoints=1000)` 读取统计。
5. 修改设定：`web_send_command("set 3300")` / `"set 5000"`；`stop` 停止输出。
6. 结束后确认 `stream` 为 0、记录最终 `stat`/`diag`，并更新实验记录。
