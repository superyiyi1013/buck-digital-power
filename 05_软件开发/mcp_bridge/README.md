# Buck Web 上位机 MCP 桥（`mcp_bridge/`）

> 零 npm 依赖，仅用 Node.js 内置模块（`http` / stdin / stdout / `URL`）。
> 架构：MCP 客户端 → stdio（换行分隔 JSON-RPC）→ `mcp_server.mjs`（同进程内启动 127.0.0.1:18123 HTTP 桥）→ Web 页面长轮询 → `CommandBus` → `SerialLink` → STM32 USART1。
> 串口唯一所有者始终是 Web 页面；本服务不直接打开 COM 口、不模拟点击页面。
> **2026-12-16 变更**：按用户要求取消 token 校验与限时授权；桥仅监听 loopback + Origin 白名单，AI 授权由页面手动开关、不限时。

## 1. 文件

| 文件 | 职责 |
|---|---|
| `mcp_server.mjs` | 入口：MCP stdio JSON-RPC（`initialize`、`notifications/initialized`、`ping`、`tools/list`、`tools/call`），stdout 只输出协议，日志只写 stderr |
| `bridge_http.mjs` | 127.0.0.1 HTTP 桥：loopback + Origin 白名单（无 token 校验）、`OPTIONS` 预检、单活动页面 hello/poll/result/state/logs、请求队列与超时、健康检查 |
| `policy.mjs` | 命令白名单、权限分类、`set`/`start` 参数校验、AI 速率限制（与页面端 `web_console/js/command_bus.js` 同规则）；armed 只看 `aiArmed === true` |
| `tools.mjs` | 15 个 MCP 工具 schema 与处理函数 |
| `test/*.test.mjs` | 主机单测/集成测试（`node --test`，不依赖硬件） |

## 2. 启动与 MCP Host 配置

### 2.1 环境变量

| 变量 | 必填 | 说明 |
|---|---|---|
| `BUCK_BRIDGE_PORT` | 否 | 桥监听端口，默认 `18123`；桥只绑定 `127.0.0.1` |

`BUCK_BRIDGE_TOKEN` 已取消（设置或不设置均不影响启动）；请求头 `X-Bridge-Token` 与 `/api/*` 的 401 校验已移除。

### 2.2 MCP Host 配置示例

将示例中的绝对路径替换为本仓库实际路径即可（无需 token）：

```json
{
  "mcpServers": {
    "buck-web-bridge": {
      "command": "node",
      "args": ["C:/Users/<user>/.../05_软件开发/mcp_bridge/mcp_server.mjs"],
      "env": {
        "BUCK_BRIDGE_PORT": "18123"
      }
    }
  }
}
```

启动后 stderr 会打印版本与监听地址（示例：`v1.0.0 已启动，桥监听 http://127.0.0.1:18123（已取消 token 校验，仅 loopback + Origin 白名单）`）。可用健康检查确认：

```powershell
curl.exe http://127.0.0.1:18123/api/health
```

## 3. 页面操作步骤

1. 启动 MCP 服务（由 MCP Host 启动，或直接 `node mcp_server.mjs`）。
2. 在 `05_软件开发/` 目录启动静态服务器：`python -m http.server 8000`（或 VS Code Live Server），用桌面 Chrome/Edge 打开 `http://localhost:8000/web_console/`。
3. 页面左侧 **AI 桥（MCP 协同）** 卡片：
   - 确认桥地址（默认 `http://127.0.0.1:18123`，端口被 `BUCK_BRIDGE_PORT` 覆盖时同步修改）；
   - 直接点击 **保存并重连**（无需填写 token）；
   - 状态变为“已连接本地桥（长轮询中）”，`curl /api/health` 中 `pageConnected=true`。
4. 打开串口连接 COMx（115200-8-N-1），确认可手动调试。
5. AI 默认只读：可读状态/样本/日志/捕获数据、查看桥状态，并可发 `stop`。需要 AI 控制时，由工作人员点击 **开启 AI 控制**（按钮变为“撤销 AI 控制”，状态 pill 显示“AI 已授权”；**不限时**，无倒计时/有效期）。
6. 可下调 **AI 最大设定（mV）**（`aiMaxVrefMv`，默认 5000，最小 3300）：AI 的 `set` 目标经固件同口径钳位到 3300～5000 后不得超过该值。
7. 以下任一情况自动撤销 AI 控制并取消尚未发送的 AI 控制命令：再次点击撤销、点击页面 `stop`/`reset`、页面关闭/刷新、串口断开。授权**不会因时间到期自动关闭**；快照/工具中的 `expiresAt` 字段为兼容保留，恒为 `null`。

> 同一时刻只允许一个活动页面：新页面打开并点击“保存并重连”后接管，旧页面收到 409 后停止轮询与上报（需手动刷新/保存才重新注册）。
> 被接管的旧页面（无论当时是否处于长轮询）对 `/api/poll`、`/api/state`、`/api/result`、`/api/logs` 的任意请求统一返回 409 `{ok:false,error:'REPLACED'}`，进入 `replaced=true` 并停止轮询/上报，不会自动重新 hello 抢回；桥重启后的旧 clientId（不在被替换集合内）仍返回 409 `NOT_ACTIVE`，页面按桥重启自动重连处理。
> 桥重启后页面会在 1～2 s 内自动重新 hello 并继续长轮询；被接管的旧页面不会自动抢回。

## 4. 工具清单（15 个）

| 工具 | 权限 | 说明 |
|---|---|---|
| `web_get_bridge_status` | 只读 | 桥/页面连接、固件版本、串口连接、armed 状态（`expiresAt` 恒 `null`）、队列/在途 |
| `web_get_state` | 只读 | 页面最新快照（`detail: "summary"\|"full"`） |
| `web_get_samples` | 只读 | 环形缓冲窗口样本：`windowSec 1..30`、`maxPoints 1..1000`、`series` 子集 `v/i/d/vRaw/iRaw`；`v` 单位 mV、`i` 单位 mA，`vRaw/iRaw` 在 1000 Hz 帧为 null；等间隔抽点含首末点，不改动缓冲；`t` 仍为流启动后绝对秒 |
| `web_get_logs` | 只读 | 日志/审计尾部 `limit 1..200`、`kind`（按来源过滤：`USER/AI/SYS/MCP`） |
| `web_send_command` | 只读命令可 / 控制命令需 armed | 白名单命令，等待匹配回复；`timeoutMs 500..3000`（默认 2000） |
| `web_stream_start` | 需 armed | 仅 `rate=500`（发送 `stream 500`） |
| `web_stream_stop` | 需 armed | 发送 `stream 0` |
| `web_capture_arm` | 需 armed | `trigger: now\|start\|stop\|fault`，`rate?: "20k"` |
| `web_capture_status` | 只读 | 发送 `cap status` 并解析为 `{state, n, rate, trig}` |
| `web_capture_dump` | 需 armed | `cap dump` 等待 `CAP BEGIN`→分块→`CAP END`，返回验证结果；缺块/中止返回 `BUSY` 并附验证字段 |
| `web_capture_get` | 只读 | 分块读取捕获 `offset`、`limit 1..256`，返回 `vMv/iMa/tUs` 与触发索引；缺失样本为 null |
| `web_capture_summary` | 只读 | 捕获元数据、触发点前后 32 点、V/I min/max/avg、缺块状态 |
| `web_capture_abort` | 需 armed | 发送 `cap abort` |
| `web_wait_for` | 只读 | 按桥缓存状态轮询等待：`connected/stateIn/faultChanged/faultNonZero/streamMode/captureState/minFrames/aiArmed`，`timeoutMs 100..30000`、`pollMs 50..1000`；`aiArmed` 只看 `aiArmed === true` |
| `web_export_note` | 只读 | 返回当前 CSV 录制/捕获可导出状态与行数（不读取浏览器文件系统） |

所有工具返回结构化 JSON；失败为 `{ok:false, error, message}`，统一错误码：`NO_PAGE`、`NOT_ARMED`、`DENIED`、`BUSY`、`TIMEOUT`、`INVALID_ARG`、`DISCONNECTED`。MCP `tools/call` 对失败结果设置 `isError: true`；未知工具/缺少参数返回 JSON-RPC `-32602`。

## 5. 安全边界与策略

- **默认只读**：`aiArmed=false` 时只读工具、只读命令（`help/stat/raw/diag/cap status`）与 `stop` 可用；`start/set/reset/stream/cap arm/dump/abort` 返回 `NOT_ARMED`。
- **永久禁止**：所有 `cal*`（含 `cal i/v/save/reset`）无论是否 armed 一律 `DENIED`；`stream 1000`（P4 未验收档）不开放。
- **命令白名单**：`help|stat|raw|diag|set <mV>|start|stop|reset|stream 0|500|cap arm <now|start|stop|fault> [20k]|cap status|cap dump|cap abort`；拒绝含 `\r`/`\n`、非可打印 ASCII、超 47 字符的命令。
- **`set` 上限**：页面 `aiMaxVrefMv`（默认 5000）限制 AI 目标钳位结果；固件 3300～5000 钳位不变。
- **速率限制**：AI 命令最多 5 条/s，连续 `start` 间隔 ≥ 5 s；服务端与页面端各校验一次。
- **双重校验**：MCP 服务端先校验，页面端为最终执行点；任一方拒绝都不写串口。
- **用户优先**：用户点击 `stop`/`reset` 走优先通道立即写入，取消尚未发送的 AI 控制命令并自动撤销 armed；已写入串口的 AI 命令结果带 `USER_OVERRIDE` 标记。上传期间用户 `stop` 与 `cap abort` 按钮保持可用。
- **授权不限时**：点击“开启 AI 控制”后持续有效，直到手动撤销、用户 `stop`/`reset`、页面关闭/刷新或串口断开自动 disarm；`permissions.expiresAt` / `armed.expiresAt` 仅保留字段恒为 `null`。
- **桥安全边界**：只绑定 `127.0.0.1`；**token 校验已按用户要求取消**（不要求 `X-Bridge-Token`，`/api/health` 等接口无自定义头即可访问；跨源预检允许头仅 `Content-Type`）；浏览器请求仍校验 `Origin` 仅 `http://localhost:*` / `http://127.0.0.1:*` 并原样回显 CORS，不返回 `*`。**注意**：取消 token 后，任何本机进程或来自 localhost 的页面均可访问桥；控制能力仍受页面手动 armed、`aiMaxVrefMv`、`cal` 永禁、`stop` 优先与审计约束。
- **审计**：页面事件日志带 `[USER]/[AI]/[SYS]` 前缀；桥日志环形 500 条（含 `MCP` 工具调用摘要）；不写仓库文件。
- **不做**：不直接打开串口、不绕过固件保护、不改保护阈值/PI/校准、不做无人值守功率循环。

## 6. 主机测试

在仓库根目录运行（不需要板卡/COM 口）：

```powershell
node --test 05_软件开发\mcp_bridge\test\command_bus.test.mjs `
  05_软件开发\mcp_bridge\test\bridge_policy.test.mjs `
  05_软件开发\mcp_bridge\test\bridge_client.test.mjs `
  05_软件开发\mcp_bridge\test\mcp_stdio.test.mjs
```

当前覆盖（2026-12-16 无 token/无到期语义改写后实测 4 文件 22 项全部通过）：命令总线匹配/超时/交错/优先级/USER_OVERRIDE、无 token 访问与 Origin/OPTIONS/单页面替换、旧过期时间戳被忽略且 `expiresAt` 恒 null、队列超时/授权关闭取消、页面 BridgeClient 重连/被接管/卸载上报/同值 configure、策略矩阵与速率限制、MCP stdio NDJSON 帧协议与无 token 环境启动及模拟页面端到端工具调用。

> 真机验收项 T30–T37 见 `05_Web上位机与MCP设计及验收规范.md` §6.2；已执行范围与剩余项见 `README.md` §2 与 `03_阶段2_主固件上板测试记录.md` §16～§17，未实测项不得视为通过。
