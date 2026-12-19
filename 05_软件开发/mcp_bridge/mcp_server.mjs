/* Buck Web 上位机 MCP 服务（零 npm 依赖，Node.js 内置模块）：
 * - stdio MCP JSON-RPC（换行分隔 JSON，每条消息单行；stdout 只输出协议，日志与错误只写 stderr）；
 * - 同进程启动 127.0.0.1 HTTP 桥（bridge_http.mjs），页面通过长轮询取请求并回结果；
 * - 环境变量：BUCK_BRIDGE_PORT（可选，默认 18123）。已取消 token 校验，仅 loopback + Origin 白名单。 */

import { Bridge, BRIDGE_VERSION, DEFAULT_BRIDGE_PORT } from './bridge_http.mjs';
import { TOOL_DEFINITIONS, createToolContext, callTool } from './tools.mjs';

const SUPPORTED_PROTOCOL_VERSIONS = ['2024-11-05', '2025-03-26', '2025-06-18'];
const TOOL_NAMES = new Set(TOOL_DEFINITIONS.map((t) => t.name));

function logErr(msg) {
  try {
    process.stderr.write(`[mcp_bridge] ${msg}\n`);
  } catch (_) { /* ignore */ }
}

function sendProtocol(obj) {
  // 协议消息必须单行 JSON；stdout 仅用于协议
  process.stdout.write(JSON.stringify(obj) + '\n');
}

function sendResult(id, result) {
  sendProtocol({ jsonrpc: '2.0', id, result });
}

function sendError(id, code, message) {
  sendProtocol({ jsonrpc: '2.0', id: id === undefined ? null : id, error: { code, message } });
}

function validateEnv() {
  const portRaw = process.env.BUCK_BRIDGE_PORT;
  let port = DEFAULT_BRIDGE_PORT;
  if (portRaw !== undefined && portRaw !== '') {
    const n = Number(portRaw);
    if (!Number.isInteger(n) || n < 1 || n > 65535) {
      logErr(`启动失败：BUCK_BRIDGE_PORT 非法（${portRaw}）`);
      process.exit(1);
    }
    port = n;
  }
  return { port };
}

const { port } = validateEnv();
const bridge = new Bridge({
  port,
  host: '127.0.0.1',
  log: (msg) => logErr(msg),
});
const ctx = createToolContext(bridge);

async function handleToolCall(id, params) {
  if (!params || typeof params !== 'object' || typeof params.name !== 'string') {
    sendError(id, -32602, 'tools/call 缺少 name 参数');
    return;
  }
  const name = params.name;
  if (!TOOL_NAMES.has(name)) {
    sendError(id, -32602, `未知工具：${name}`);
    return;
  }
  const args = params.arguments === undefined ? {} : params.arguments;
  if (!args || typeof args !== 'object' || Array.isArray(args)) {
    sendError(id, -32602, 'tools/call arguments 必须是对象');
    return;
  }
  const started = Date.now();
  const result = await callTool(ctx, name, args);
  const elapsedMs = Date.now() - started;
  const ok = result.ok === true;
  const argSummary = JSON.stringify(args).slice(0, 160);
  const outcome = ok ? 'OK' : (result.error || 'ERR');
  try {
    bridge.addLog('MCP', `${name}(${argSummary}) -> ${outcome} ${elapsedMs}ms`);
  } catch (_) { /* ignore */ }
  logErr(`tools/call ${name} ${outcome} ${elapsedMs}ms`);
  if (id !== undefined) {
    sendResult(id, {
      content: [{ type: 'text', text: JSON.stringify(result) }],
      isError: !ok,
    });
  }
}

async function handleMessage(msg) {
  if (!msg || typeof msg !== 'object' || Array.isArray(msg)) {
    sendError(null, -32600, 'Invalid Request');
    return;
  }
  const { id, method, params } = msg;
  const hasId = Object.prototype.hasOwnProperty.call(msg, 'id') && id !== undefined && id !== null;
  if (typeof method !== 'string') {
    if (hasId) sendError(id, -32600, 'Invalid Request：缺少 method');
    return;
  }
  if (method === 'notifications/initialized' || method.startsWith('notifications/')) {
    return; // 通知无需响应
  }
  if (method === 'initialize') {
    if (!hasId) return;
    const requested = params && typeof params.protocolVersion === 'string' ? params.protocolVersion : null;
    const protocolVersion = requested && SUPPORTED_PROTOCOL_VERSIONS.includes(requested)
      ? requested : '2024-11-05';
    sendResult(id, {
      protocolVersion,
      capabilities: { tools: { listChanged: false } },
      serverInfo: { name: 'buck-web-mcp', version: BRIDGE_VERSION },
    });
    return;
  }
  if (method === 'ping') {
    if (hasId) sendResult(id, {});
    return;
  }
  if (method === 'tools/list') {
    if (!hasId) return;
    sendResult(id, { tools: TOOL_DEFINITIONS });
    return;
  }
  if (method === 'tools/call') {
    await handleToolCall(hasId ? id : undefined, params);
    return;
  }
  if (hasId) sendError(id, -32601, `Method not found: ${method}`);
}

function handleLine(line) {
  const text = line.trim();
  if (!text) return;
  let msg;
  try {
    msg = JSON.parse(text);
  } catch (_) {
    sendError(null, -32700, 'Parse error');
    return;
  }
  handleMessage(msg).catch((e) => {
    logErr(`处理消息异常：${e && e.message ? e.message : e}`);
    if (msg && Object.prototype.hasOwnProperty.call(msg, 'id')) {
      sendError(msg.id, -32603, 'Internal error');
    }
  });
}

let stdinBuf = '';
process.stdin.setEncoding('utf8');
process.stdin.on('data', (chunk) => {
  stdinBuf += chunk;
  let idx;
  while ((idx = stdinBuf.indexOf('\n')) >= 0) {
    const line = stdinBuf.slice(0, idx).replace(/\r$/, '');
    stdinBuf = stdinBuf.slice(idx + 1);
    handleLine(line);
  }
});
process.stdin.on('end', () => {
  if (stdinBuf.trim()) handleLine(stdinBuf);
  bridge.stop().finally(() => process.exit(0));
});
process.stdin.on('error', (e) => {
  logErr(`stdin 错误：${e && e.message ? e.message : e}`);
  bridge.stop().finally(() => process.exit(0));
});

bridge.start().then(({ host, port: actualPort }) => {
  logErr(`v${BRIDGE_VERSION} 已启动，桥监听 http://${host}:${actualPort}（已取消 token 校验，仅 loopback + Origin 白名单）`);
}).catch((e) => {
  logErr(`启动失败：无法绑定 127.0.0.1:${port}（${e && e.message ? e.message : e}）`);
  process.exit(1);
});
