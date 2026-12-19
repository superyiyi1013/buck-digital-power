/* 主机集成测试：MCP stdio 协议（NDJSON）+ 本地桥 + 模拟页面端到端工具调用。
 * 运行：node --test 05_软件开发/mcp_bridge/test/mcp_stdio.test.mjs */

import test from 'node:test';
import assert from 'node:assert/strict';
import { spawn } from 'node:child_process';
import net from 'node:net';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const SERVER_PATH = path.resolve(__dirname, '..', 'mcp_server.mjs');
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

async function getFreePort() {
  return new Promise((resolve, reject) => {
    const srv = net.createServer();
    srv.on('error', reject);
    srv.listen(0, '127.0.0.1', () => {
      const { port } = srv.address();
      srv.close(() => resolve(port));
    });
  });
}

class McpClient {
  constructor(proc) {
    this.proc = proc;
    this.buf = '';
    this.nextId = 0;
    this.pending = new Map();
    this.nonJsonLines = [];
    this.messages = [];
    this.stderr = '';
    proc.stdout.setEncoding('utf8');
    proc.stdout.on('data', (chunk) => {
      this.buf += chunk;
      let idx;
      while ((idx = this.buf.indexOf('\n')) >= 0) {
        const line = this.buf.slice(0, idx).replace(/\r$/, '');
        this.buf = this.buf.slice(idx + 1);
        if (!line.trim()) continue;
        let msg;
        try {
          msg = JSON.parse(line);
        } catch (_) {
          this.nonJsonLines.push(line);
          continue;
        }
        this.messages.push(msg);
        if (msg.id != null && this.pending.has(msg.id)) {
          const { resolve } = this.pending.get(msg.id);
          this.pending.delete(msg.id);
          resolve(msg);
        }
      }
    });
    proc.stderr.setEncoding('utf8');
    proc.stderr.on('data', (d) => { this.stderr += d; });
  }

  writeLine(text) {
    this.proc.stdin.write(text + '\n');
  }

  request(method, params) {
    const id = ++this.nextId;
    return new Promise((resolve, reject) => {
      const timer = setTimeout(() => {
        this.pending.delete(id);
        reject(new Error(`等待 ${method} 响应超时`));
      }, 6000);
      this.pending.set(id, {
        resolve: (msg) => { clearTimeout(timer); resolve(msg); },
      });
      const msg = { jsonrpc: '2.0', id, method };
      if (params !== undefined) msg.params = params;
      this.writeLine(JSON.stringify(msg));
    });
  }

  notify(method, params) {
    const msg = { jsonrpc: '2.0', method };
    if (params !== undefined) msg.params = params;
    this.writeLine(JSON.stringify(msg));
  }

  close() {
    try { this.proc.stdin.end(); } catch (_) { /* ignore */ }
  }
}

async function callTool(client, name, args = {}) {
  const res = await client.request('tools/call', { name, arguments: args });
  assert.equal(res.jsonrpc, '2.0');
  if (res.error) return { rpcError: res.error };
  assert.ok(res.result && Array.isArray(res.result.content) && res.result.content.length === 1);
  assert.equal(res.result.content[0].type, 'text');
  const payload = JSON.parse(res.result.content[0].text);
  return { payload, isError: res.result.isError === true };
}

function createMockPage(base, state) {
  const clientId = 'page-mock-0001';
  const requests = [];
  const commands = [];
  let stopped = false;
  let stateTimer = null;
  const page = {
    state,
    requests,
    commands,
    captureDumpResult: {
      n: 2048, rate: '20k', trig: 'now', trigIndex: 512,
      blocks: 64, blockCount: 64, gotSamples: 2048, missingSamples: 0, missingBlocks: 0,
      complete: true, elapsedMs: 12,
    },
    setState(patch) {
      if (patch.permissions) state.permissions = { ...state.permissions, ...patch.permissions };
      Object.assign(state, { ...patch, permissions: state.permissions });
    },
  };
  const h = { 'Content-Type': 'application/json' };

  async function post(pathname, body) {
    return fetch(`${base}${pathname}`, {
      method: 'POST', headers: h,
      body: JSON.stringify({ ...body, clientId }),
    });
  }

  function replyLines(cmd) {
    if (cmd === 'stat') return ['STATE=RUN F=0 R=0 FC=0 V=5000 I=1000 D=177 NTC=3370 AS=2 I0=9 IV=1 VG=1000 IG=1039'];
    if (cmd === 'raw') return ['RAW V=2040 I=1210 NTC=3370 NTCTO=0 VREF=5000 I0=9 IV=1'];
    if (cmd === 'diag') return ['DIAG TXDROP=0 RXDROP=0 CAPDROP=0 TICKLOSS=0 TEXTDROP=0'];
    if (cmd.startsWith('stream ')) return [`OK STREAM ${cmd.slice(7)}`];
    if (cmd.startsWith('set ')) return [`OK ${cmd.slice(4)}`];
    if (cmd.startsWith('cap arm ')) return ['OK CAP ARM'];
    if (cmd === 'cap dump') return ['CAP BEGIN 2048 20k now', 'CAP END'];
    return ['OK'];
  }

  async function handleRequest(req) {
    requests.push(req);
    let result = { ok: true, data: {} };
    if (req.type === 'send_command') {
      const cmd = req.params.command;
      commands.push(cmd);
      result = {
        ok: true,
        data: {
          command: cmd,
          lines: replyLines(cmd),
          elapsedMs: 4,
          userOverride: false,
          state: { connected: state.connected, status: state.status, stream: state.stream, permissions: state.permissions },
        },
      };
    } else if (req.type === 'capture_status') {
      result = { ok: true, data: { state: 'ARMED', n: null, rate: null, trig: null, rawLine: 'CAP ARMED' } };
    } else if (req.type === 'capture_dump') {
      result = { ok: true, data: page.captureDumpResult };
    } else if (req.type === 'capture_get') {
      result = {
        ok: true,
        data: {
          n: 2048, rate: '20k', trig: 'now', trigIndex: 512, samplePeriodUs: 50,
          offset: req.params.offset, end: req.params.offset + 4, limit: req.params.limit,
          complete: true, missingSamples: 0, missingBlocks: 0,
          vMv: [5000, 5001, 5002, 5003], iMa: [1000, 1001, 1002, 1003], tUs: [-25600, -25550, -25500, -25450],
        },
      };
    } else if (req.type === 'capture_summary') {
      result = {
        ok: true,
        data: {
          n: 2048, rate: '20k', trig: 'now', trigIndex: 512, samplePeriodUs: 50,
          gotSamples: 2048, missingSamples: 0, missingBlocks: 0, complete: true,
          pre: [], post: [], stats: { count: 2048, vMv: { min: 4990, max: 5010, avg: 5000 }, iMa: { min: 990, max: 1010, avg: 1000 } },
        },
      };
    } else if (req.type === 'get_samples') {
      result = {
        ok: true,
        data: {
          rate: 500, streamMode: 500, windowSec: 1, totalSamples: 10, returned: 2,
          firstSeq: 1, lastSeq: 10, t: [0, 0.02], v: [5000, 5001], i: [1000, 1001], d: [177, 178],
        },
      };
    } else if (req.type === 'export_note') {
      result = { ok: true, data: { streamRecording: { active: false, frames: 0 }, capture: { complete: true }, export: { streamCsvAvailable: false, captureCsvAvailable: true } } };
    } else {
      result = { ok: false, error: 'INVALID_ARG', message: `mock 未实现类型 ${req.type}` };
    }
    await post('/api/result', { id: req.id, ...result });
  }

  async function pollLoop() {
    while (!stopped) {
      try {
        const res = await fetch(`${base}/api/poll?clientId=${clientId}&timeoutMs=500`);
        if (res.status === 204) continue;
        if (!res.ok) break;
        const req = await res.json();
        await handleRequest(req);
      } catch (_) {
        if (!stopped) await sleep(50);
      }
    }
  }

  page.start = async () => {
    const res = await post('/api/hello', { pageVersion: 'v4.0-mcp' });
    const j = await res.json();
    if (!j.ok) throw new Error('mock hello 失败');
    await post('/api/state', state);
    await post('/api/logs', {
      entries: [
        { ts: Date.now(), source: 'USER', text: '命令 stat' },
        { ts: Date.now(), source: 'AI', text: '命令 raw' },
      ],
    });
    stateTimer = setInterval(() => {
      if (!stopped) post('/api/state', state).catch(() => {});
    }, 80);
    pollLoop();
  };

  page.stop = () => {
    stopped = true;
    if (stateTimer) clearInterval(stateTimer);
  };

  return page;
}

test('MCP stdio 协议、策略与端到端工具调用（模拟页面）', async () => {
  const port = await getFreePort();
  const base = `http://127.0.0.1:${port}`;
  const env = { ...process.env, BUCK_BRIDGE_PORT: String(port) };
  delete env.BUCK_BRIDGE_TOKEN;
  const proc = spawn(process.execPath, [SERVER_PATH], {
    env,
    stdio: ['pipe', 'pipe', 'pipe'],
  });
  const client = new McpClient(proc);
  let page = null;

  try {
    // 等待桥就绪：无需 token/自定义头即可访问 /api/health
    let healthy = false;
    let healthStatus = 0;
    for (let i = 0; i < 60; i++) {
      try {
        const r = await fetch(`${base}/api/health`);
        healthStatus = r.status;
        if (r.ok) { healthy = true; break; }
      } catch (_) { /* retry */ }
      await sleep(100);
    }
    assert.equal(healthy, true, `桥未启动，stderr=${client.stderr}`);
    assert.equal(healthStatus, 200);

    // 协议：initialize / initialized / ping / tools/list
    const init = await client.request('initialize', {
      protocolVersion: '2024-11-05',
      capabilities: {},
      clientInfo: { name: 'host-test', version: '1.0.0' },
    });
    assert.equal(init.result.protocolVersion, '2024-11-05');
    assert.equal(init.result.serverInfo.name, 'buck-web-mcp');
    assert.equal(init.result.capabilities.tools.listChanged, false);

    client.notify('notifications/initialized');
    const ping = await client.request('ping');
    assert.deepEqual(ping.result, {});

    const list = await client.request('tools/list');
    const toolNames = list.result.tools.map((t) => t.name);
    const expected = [
      'web_get_bridge_status', 'web_get_state', 'web_get_samples', 'web_get_logs',
      'web_send_command', 'web_stream_start', 'web_stream_stop', 'web_capture_arm',
      'web_capture_status', 'web_capture_dump', 'web_capture_get', 'web_capture_summary',
      'web_capture_abort', 'web_wait_for', 'web_export_note',
    ];
    assert.deepEqual([...toolNames].sort(), [...expected].sort());
    for (const t of list.result.tools) {
      assert.equal(t.inputSchema.type, 'object');
    }

    // 协议错误：未知方法 / 未知工具 / 非法参数 / 非法 JSON
    let rpc = await client.request('no/such/method');
    assert.equal(rpc.error.code, -32601);
    rpc = await client.request('tools/call', { name: 'no_such_tool', arguments: {} });
    assert.equal(rpc.error.code, -32602);
    rpc = await client.request('tools/call', { name: 'web_send_command', arguments: 'not-object' });
    assert.equal(rpc.error.code, -32602);
    client.writeLine('{bad json');
    await sleep(80);
    const parseErr = client.messages.find((m) => m.error && m.error.code === -32700);
    assert.ok(parseErr, '非法 JSON 应返回 -32700');

    // 页面未连接：读工具返回 NO_PAGE 或状态可见未连接
    let r = await callTool(client, 'web_get_bridge_status');
    assert.equal(r.payload.ok, true);
    assert.equal(r.payload.page.connected, false);
    r = await callTool(client, 'web_get_state', { detail: 'full' });
    assert.equal(r.isError, true);
    assert.equal(r.payload.error, 'NO_PAGE');
    r = await callTool(client, 'web_send_command', { command: 'stat' });
    assert.equal(r.payload.error, 'NO_PAGE');

    // 启动模拟页面
    const state = {
      ts: Date.now(), connected: true, portLabel: 'USB VID:PID 0483:5740', firmwareVersion: 'v4.0',
      status: { state: 'RUN', fault: 0, fc: 0, retry: 0, as: 2, i0: 9, iv: 1, vg: 1000, ig: 1039, vMv: 5000, iMa: 1000, duty: 177, ntcRaw: 3370, vrefMv: 5000 },
      latestFrame: { seq: 12, rate: 500, vMv: 5000, iMa: 1000, duty: 177, vRaw: 2040, iRaw: 1210, ageMs: 5 },
      stream: { mode: 500, frames: 100, crcErrors: 0, seqJumps: 0, seqLost: 0 },
      diag: { txdrop: 0, rxdrop: 0, capdrop: 0, tickloss: 0, textdrop: 0 },
      capture: { state: 'ARMED', n: 0, rate: '20k', trig: null, gotSamples: 0, blocks: 0, blockCount: 0, validation: null, complete: false, uploading: false, trigIndex: null, missingSamples: 0, missingBlocks: 0 },
      recording: { active: false, count: 0 },
      permissions: { aiArmed: false, expiresAt: null, aiMaxVrefMv: 5000 },
      bridge: { connected: true, pageVersion: 'v4.0-mcp' },
    };
    page = createMockPage(base, state);
    await page.start();
    await sleep(150);

    r = await callTool(client, 'web_get_bridge_status');
    assert.equal(r.payload.ok, true);
    assert.equal(r.payload.page.connected, true);
    assert.equal(r.payload.serial.connected, true);
    assert.equal(r.payload.firmwareVersion, 'v4.0');
    assert.equal(r.payload.armed.aiArmed, false);
    assert.equal(r.payload.armed.expiresAt, null);

    r = await callTool(client, 'web_get_state', { detail: 'full' });
    assert.equal(r.isError, false);
    assert.equal(r.payload.state.status.state, 'RUN');
    assert.equal(r.payload.state.latestFrame.seq, 12);
    assert.equal(typeof r.payload.ageMs, 'number');

    // 未 armed 策略：cal 永远 DENIED；控制 NOT_ARMED；stop/只读可用
    r = await callTool(client, 'web_send_command', { command: 'cal save' });
    assert.equal(r.isError, true);
    assert.equal(r.payload.error, 'DENIED');
    assert.equal(page.commands.includes('cal save'), false);

    r = await callTool(client, 'web_send_command', { command: 'start' });
    assert.equal(r.payload.error, 'NOT_ARMED');
    assert.equal(page.commands.includes('start'), false);

    r = await callTool(client, 'web_send_command', { command: 'stop' });
    assert.equal(r.isError, false);
    assert.equal(r.payload.command, 'stop');
    assert.deepEqual(r.payload.lines, ['OK']);

    r = await callTool(client, 'web_send_command', { command: 'stat' });
    assert.equal(r.isError, false);
    assert.match(r.payload.lines[0], /^STATE=RUN /);

    await sleep(1100); // 清空 1 s 速率窗口

    // 开启 armed（aiMaxVrefMv=4000；expiresAt 恒 null，不限时）
    page.setState({ permissions: { aiArmed: true, expiresAt: null, aiMaxVrefMv: 4000 } });
    await sleep(200);

    r = await callTool(client, 'web_stream_start', { rate: 1000 });
    assert.equal(r.payload.error, 'DENIED');
    r = await callTool(client, 'web_stream_start', { rate: 500 });
    assert.equal(r.isError, false);
    assert.equal(r.payload.command, 'stream 500');
    assert.deepEqual(r.payload.lines, ['OK STREAM 500']);

    r = await callTool(client, 'web_send_command', { command: 'set 4500' });
    assert.equal(r.payload.error, 'DENIED');
    r = await callTool(client, 'web_send_command', { command: 'set 3800' });
    assert.equal(r.isError, false);
    assert.deepEqual(r.payload.lines, ['OK 3800']);
    r = await callTool(client, 'web_send_command', { command: 'set 3000' });
    assert.equal(r.isError, false, '钳位到 3300 ≤ 4000 应允许');
    r = await callTool(client, 'web_send_command', { command: 'cal v 100 5000' });
    assert.equal(r.payload.error, 'DENIED');
    r = await callTool(client, 'web_send_command', { command: 'stat\nstart' });
    assert.equal(r.payload.error, 'DENIED');
    r = await callTool(client, 'web_send_command', { command: 'x'.repeat(48) });
    assert.equal(r.payload.error, 'INVALID_ARG');
    r = await callTool(client, 'web_send_command', { command: 'stat 中文' });
    assert.equal(r.payload.error, 'DENIED');

    await sleep(1100);
    // 速率限制：并发 6 条 stat，最多 5 条通过，其余 BUSY
    const burst = await Promise.all(Array.from({ length: 6 }, () => callTool(client, 'web_send_command', { command: 'stat' })));
    const okCount = burst.filter((x) => x.payload.ok).length;
    const busyCount = burst.filter((x) => !x.payload.ok && x.payload.error === 'BUSY').length;
    assert.equal(okCount, 5, `okCount=${okCount}`);
    assert.equal(busyCount, 1, `busyCount=${busyCount}`);

    await sleep(1100);
    // 连续 start 间隔 >= 5 s
    r = await callTool(client, 'web_send_command', { command: 'start' });
    assert.equal(r.isError, false);
    r = await callTool(client, 'web_send_command', { command: 'start' });
    assert.equal(r.payload.error, 'BUSY');

    await sleep(1100);
    // 捕获流程
    r = await callTool(client, 'web_capture_arm', { trigger: 'now' });
    assert.equal(r.isError, false);
    assert.equal(r.payload.command, 'cap arm now 20k');
    assert.deepEqual(r.payload.lines, ['OK CAP ARM']);

    r = await callTool(client, 'web_capture_status');
    assert.equal(r.isError, false);
    assert.equal(r.payload.state, 'ARMED');

    r = await callTool(client, 'web_capture_dump', { timeoutMs: 2000 });
    assert.equal(r.isError, false);
    assert.equal(r.payload.n, 2048);
    assert.equal(r.payload.complete, true);
    assert.equal(r.payload.blocks, 64);

    // 缺块/中止场景返回明确错误
    page.captureDumpResult = {
      n: 2048, rate: '20k', trig: 'now', trigIndex: 512, blocks: 40, blockCount: 64,
      gotSamples: 1280, missingSamples: 768, missingBlocks: 24, complete: false, elapsedMs: 8,
    };
    r = await callTool(client, 'web_capture_dump', { timeoutMs: 2000 });
    assert.equal(r.isError, true);
    assert.equal(r.payload.error, 'BUSY');
    assert.equal(r.payload.complete, false);
    assert.equal(r.payload.missingBlocks, 24);
    page.captureDumpResult = {
      n: 2048, rate: '20k', trig: 'now', trigIndex: 512, blocks: 64, blockCount: 64,
      gotSamples: 2048, missingSamples: 0, missingBlocks: 0, complete: true, elapsedMs: 12,
    };

    r = await callTool(client, 'web_capture_get', { offset: 0, limit: 4 });
    assert.equal(r.isError, false);
    assert.deepEqual(r.payload.vMv, [5000, 5001, 5002, 5003]);
    assert.equal(r.payload.trigIndex, 512);
    r = await callTool(client, 'web_capture_get', { offset: -1 });
    assert.equal(r.payload.error, 'INVALID_ARG');
    r = await callTool(client, 'web_capture_get', { limit: 300 });
    assert.equal(r.payload.error, 'INVALID_ARG');

    r = await callTool(client, 'web_capture_summary');
    assert.equal(r.isError, false);
    assert.equal(r.payload.stats.count, 2048);
    assert.equal(r.payload.trigIndex, 512);

    r = await callTool(client, 'web_capture_abort');
    assert.equal(r.isError, false);
    assert.equal(r.payload.command, 'cap abort');

    // 数据工具
    r = await callTool(client, 'web_get_samples', { windowSec: 1, maxPoints: 2, series: ['v', 'i', 'd'] });
    assert.equal(r.isError, false);
    assert.equal(r.payload.returned, 2);
    assert.deepEqual(r.payload.v, [5000, 5001]);
    r = await callTool(client, 'web_get_samples', { windowSec: 100 });
    assert.equal(r.payload.error, 'INVALID_ARG');

    r = await callTool(client, 'web_export_note');
    assert.equal(r.isError, false);
    assert.equal(r.payload.export.streamCsvAvailable, false);

    r = await callTool(client, 'web_wait_for', { condition: { stateIn: ['RUN'] }, timeoutMs: 800 });
    assert.equal(r.isError, false);
    assert.equal(r.payload.matched, true);
    r = await callTool(client, 'web_wait_for', { condition: { faultNonZero: true }, timeoutMs: 150, pollMs: 50 });
    assert.equal(r.isError, true);
    assert.equal(r.payload.error, 'TIMEOUT');
    assert.equal(r.payload.lastState.status.state, 'RUN');
    r = await callTool(client, 'web_wait_for', { condition: { unknownKey: true }, timeoutMs: 200 });
    assert.equal(r.payload.error, 'INVALID_ARG');

    // 日志：含页面 [USER]/[AI] 与桥端 MCP 审计
    r = await callTool(client, 'web_get_logs', { limit: 200 });
    assert.equal(r.isError, false);
    assert.ok(r.payload.logs.some((l) => l.source === 'USER'));
    assert.ok(r.payload.logs.some((l) => l.source === 'AI'));
    assert.ok(r.payload.logs.some((l) => l.source === 'MCP'));
    r = await callTool(client, 'web_get_logs', { limit: 50, kind: 'AI' });
    assert.ok(r.payload.logs.every((l) => l.source === 'AI'));
    assert.ok(r.payload.logs.length > 0);

    // stdout 只有协议 JSON；服务在无 BUCK_BRIDGE_TOKEN 环境下正常启动
    assert.equal(client.nonJsonLines.length, 0, `stdout 非协议行: ${client.nonJsonLines.join('|')}`);
    assert.ok(client.stderr.includes(String(port)));
    assert.ok(client.stderr.includes('已取消 token 校验'));

    // 关闭页面并结束 MCP 进程
    page.stop();
    client.close();
    const exitCode = await new Promise((resolve) => {
      const timer = setTimeout(() => { proc.kill(); resolve(-1); }, 3000);
      proc.on('exit', (code) => { clearTimeout(timer); resolve(code); });
    });
    assert.equal(exitCode, 0);
  } finally {
    if (page) page.stop();
    if (proc.exitCode === null) proc.kill();
  }
});
