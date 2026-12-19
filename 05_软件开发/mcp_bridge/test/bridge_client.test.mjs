/* 主机集成测试：页面侧 BridgeClient（web_console/js/bridge.js）对接真实本地桥。
 * 运行：node --test 05_软件开发/mcp_bridge/test/bridge_client.test.mjs */

import test from 'node:test';
import assert from 'node:assert/strict';
import { Bridge } from '../bridge_http.mjs';
import { BridgeClient } from '../../web_console/js/bridge.js';

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

async function waitFor(cond, timeoutMs = 3000, stepMs = 40) {
  const deadline = Date.now() + timeoutMs;
  while (Date.now() < deadline) {
    if (cond()) return true;
    await sleep(stepMs);
  }
  return false;
}

function makeSnapshot(getPerms) {
  return {
    ts: Date.now(),
    connected: true,
    portLabel: 'USB VID:PID 0483:5740',
    firmwareVersion: 'v4.0',
    status: { state: 'RUN', fault: 0, fc: 0, retry: 0, as: 2, i0: 9, iv: 1, vg: 1000, ig: 1039, vMv: 5000, iMa: 1000, duty: 177, ntcRaw: 3370, vrefMv: 5000 },
    latestFrame: { seq: 1, rate: 500, vMv: 5000, iMa: 1000, duty: 177, vRaw: 2040, iRaw: 1210, ageMs: 2 },
    stream: { mode: 500, frames: 10, crcErrors: 0, seqJumps: 0, seqLost: 0 },
    diag: { txdrop: 0, rxdrop: 0, capdrop: 0, tickloss: 0, textdrop: 0 },
    capture: { state: 'ARMED', n: 0, rate: '20k', trig: null, gotSamples: 0, blocks: 0, blockCount: 0, complete: false, uploading: false },
    recording: { active: false, count: 0 },
    permissions: getPerms(),
    bridge: { connected: false, pageVersion: 'v4.0-mcp' },
  };
}

test('BridgeClient：hello/状态上报/请求执行/策略校验/替换/桥重启重连/卸载上报', async () => {
  const port = 20000 + Math.floor(Math.random() * 20000);
  let bridge = new Bridge({ port, host: '127.0.0.1', log: () => {} });
  await bridge.start();

  const perms = { aiArmed: false, expiresAt: null, aiMaxVrefMv: 5000 };
  const sent = [];
  const audits = [];
  const statuses = [];
  const api = {
    getSamples: (p) => ({ ok: true, data: { returned: 0, t: [], windowSec: p.windowSec } }),
    sendCommand: (cmd, opts) => {
      sent.push({ cmd, opts });
      return Promise.resolve({ ok: true, lines: ['OK'], elapsedMs: 1, userOverride: false });
    },
    captureStatus: () => Promise.resolve({ ok: true, data: { state: 'ARMED' } }),
    captureDump: () => Promise.resolve({
      ok: true,
      data: { n: 2048, rate: '20k', trig: 'now', trigIndex: 512, blocks: 64, blockCount: 64, gotSamples: 2048, missingSamples: 0, missingBlocks: 0, complete: true, elapsedMs: 5 },
    }),
    captureGet: (p) => ({ ok: true, data: { offset: p.offset, limit: p.limit, vMv: [5000], iMa: [1000] } }),
    captureSummary: () => ({ ok: true, data: { n: 2048 } }),
    getExportNote: () => ({ ok: true, data: { export: { streamCsvAvailable: false } } }),
  };
  const mkClient = (sink) => new BridgeClient({
    api,
    getSnapshot: () => makeSnapshot(() => perms),
    onStatusChange: (st) => sink.push(st),
    onAudit: (e) => audits.push(e),
    baseUrl: `http://127.0.0.1:${port}`,
  });

  const client = mkClient(statuses);
  client.start();
  assert.equal(await waitFor(() => client.connected), true, '无 token 即可 hello 连接成功');
  assert.equal(await waitFor(() => bridge.lastState && bridge.lastState.clientId === client.clientId), true, '应上报状态快照');
  assert.equal(bridge.isPageConnected(), true);
  assert.equal(bridge.lastState.status.state, 'RUN');
  assert.equal(bridge.lastState.bridge.connected, true);

  // 未 armed：stop 可执行，start 被页面端最终执行点拒绝
  let res = await bridge.enqueueRequest('send_command', { command: 'stop', timeoutMs: 1000 }, 2500);
  assert.equal(res.ok, true);
  assert.deepEqual(res.data.lines, ['OK']);
  assert.equal(sent.some((x) => x.cmd === 'stop' && x.opts.origin === 'ai'), true);
  const sentBefore = sent.length;
  res = await bridge.enqueueRequest('send_command', { command: 'start', timeoutMs: 1000 }, 2500);
  assert.equal(res.ok, false);
  assert.equal(res.error, 'NOT_ARMED');
  assert.equal(sent.length, sentBefore, '未授权控制命令不得写入串口');
  assert.ok(audits.some((a) => a.source === 'AI' && a.text.includes('拒绝')), '拒绝应写审计');

  // armed + aiMaxVrefMv=4000：set 4500 拒绝，set 3800 放行
  perms.aiArmed = true;
  perms.expiresAt = null;
  perms.aiMaxVrefMv = 4000;
  assert.equal(await waitFor(() => bridge.lastState.permissions.aiArmed === true && bridge.isArmedNow()), true);
  res = await bridge.enqueueRequest('send_command', { command: 'set 4500', timeoutMs: 1000 }, 2500);
  assert.equal(res.error, 'DENIED');
  res = await bridge.enqueueRequest('send_command', { command: 'set 3800', timeoutMs: 1000 }, 2500);
  assert.equal(res.ok, true);
  assert.equal(sent[sent.length - 1].cmd, 'set 3800');
  res = await bridge.enqueueRequest('send_command', { command: 'cal save', timeoutMs: 1000 }, 2500);
  assert.equal(res.error, 'DENIED');
  res = await bridge.enqueueRequest('capture_arm', { trigger: 'now' }, 2500);
  assert.equal(res.ok, true);
  assert.equal(sent[sent.length - 1].cmd, 'cap arm now 20k');
  res = await bridge.enqueueRequest('capture_dump', { timeoutMs: 2000 }, 3500);
  assert.equal(res.ok, true);
  assert.equal(res.data.complete, true);
  res = await bridge.enqueueRequest('capture_get', { offset: 0, limit: 1 }, 2500);
  assert.equal(res.ok, true);
  assert.deepEqual(res.data.vMv, [5000]);
  res = await bridge.enqueueRequest('get_samples', { windowSec: 3 }, 2500);
  assert.equal(res.ok, true);
  assert.equal(res.data.windowSec, 3);

  // 日志上报
  client.pushLog('AI', '测试审计日志');
  assert.equal(await waitFor(() => bridge.getLogs({ limit: 100, kind: 'AI' }).some((e) => e.text === '测试审计日志')), true);

  // 第二页面接管：第一页面收到 409 后停止轮询/上报
  const perms2 = { aiArmed: false, expiresAt: null, aiMaxVrefMv: 5000 };
  const client2 = new BridgeClient({
    api,
    getSnapshot: () => makeSnapshot(() => perms2),
    onStatusChange: () => {},
    onAudit: () => {},
    baseUrl: `http://127.0.0.1:${port}`,
  });
  client2.start();
  assert.equal(await waitFor(() => client2.connected), true);
  assert.equal(await waitFor(() => statuses.some((s) => s.replaced === true)), true, '旧页面应进入被接管状态');
  assert.equal(client.connected, false);
  assert.equal(await waitFor(() => bridge.lastState && bridge.lastState.clientId === client2.clientId), true);
  // 被接管后旧页面不再覆盖桥状态
  await sleep(400);
  assert.equal(bridge.lastState.clientId, client2.clientId);

  // 桥重启：存活页面（client2）应自动重连并继续执行请求
  await bridge.stop();
  assert.equal(await waitFor(() => !client2.connected, 2000), true);
  bridge = new Bridge({ port, host: '127.0.0.1', log: () => {} });
  await bridge.start();
  assert.equal(await waitFor(() => client2.connected, 4000, 100), true, '桥重启后页面应自动 hello 恢复');
  assert.equal(await waitFor(() => bridge.lastState && bridge.lastState.clientId === client2.clientId), true);
  res = await bridge.enqueueRequest('get_samples', { windowSec: 1 }, 2500);
  assert.equal(res.ok, true);

  // 页面卸载 finalBeacon：上报断开状态并停止
  client2.finalBeacon(makeSnapshot(() => perms2));
  assert.equal(await waitFor(() => bridge.lastState && bridge.lastState.bridge && bridge.lastState.bridge.connected === false), true);

  client.stop();
  client2.stop();
  await bridge.stop();
});

test('BridgeClient：旧页面正在执行慢请求时被新页面接管，任意接口 409 REPLACED 后停止且不自动抢回', async () => {
  const port = 22000 + Math.floor(Math.random() * 15000);
  const bridge = new Bridge({ port, host: '127.0.0.1', log: () => {} });
  await bridge.start();

  const permsA = { aiArmed: true, expiresAt: null, aiMaxVrefMv: 5000 };
  const api = {
    getSamples: () => new Promise((resolve) => setTimeout(() => resolve({ ok: true, data: { returned: 1 } }), 400)),
    sendCommand: () => Promise.resolve({ ok: true, lines: ['OK'], elapsedMs: 1, userOverride: false }),
  };
  const client = new BridgeClient({
    api,
    getSnapshot: () => makeSnapshot(() => permsA),
    onStatusChange: () => {},
    onAudit: () => {},
    baseUrl: `http://127.0.0.1:${port}`,
  });
  client.start();
  assert.equal(await waitFor(() => client.connected), true);
  assert.equal(await waitFor(() => bridge.isArmedNow()), true, '旧页面上报 armed 状态');

  // 旧页面取走一个慢请求（400 ms），期间不在长轮询中
  const reqPromise = bridge.enqueueRequest('get_samples', { windowSec: 1 }, 5000);
  await sleep(120); // 等旧页面 poll 取走请求并开始执行

  // 新页面 hello 接管
  const permsB = { aiArmed: false, expiresAt: null, aiMaxVrefMv: 5000 };
  const client2 = new BridgeClient({
    api,
    getSnapshot: () => makeSnapshot(() => permsB),
    onStatusChange: () => {},
    onAudit: () => {},
    baseUrl: `http://127.0.0.1:${port}`,
  });
  client2.start();
  assert.equal(await waitFor(() => client2.connected), true);

  // 替换瞬间：旧页面 armed 状态在桥侧已清空
  assert.equal(bridge.isArmedNow(), false);

  // 旧页面慢请求完成后回结果 → 409 REPLACED → 进入 replaced 并停止轮询/上报
  const lateRes = await reqPromise;
  assert.equal(lateRes.ok, true);
  assert.equal(client.replaced, true, '旧页面应进入被接管状态');
  assert.equal(client.connected, false);

  // 等待 >1.5 s：旧页面不会自动 hello 抢回，新页面保持 active
  await sleep(1600);
  assert.equal(bridge.activeClientId, client2.clientId, '旧页面不得自动抢回 active');
  assert.equal(client2.connected, true);
  assert.equal(bridge.lastState.clientId, client2.clientId, '被接管后旧页面不再覆盖桥状态');

  client.stop();
  client2.stop();
  await bridge.stop();
});

test('BridgeClient：configure 同值也重连（被接管后“保存并重连”重新注册）', async () => {
  const port = 23000 + Math.floor(Math.random() * 15000);
  const bridge = new Bridge({ port, host: '127.0.0.1', log: () => {} });
  await bridge.start();

  const api = {
    getSamples: () => Promise.resolve({ ok: true, data: { returned: 0 } }),
    sendCommand: () => Promise.resolve({ ok: true, lines: ['OK'], elapsedMs: 1, userOverride: false }),
  };
  const mk = () => new BridgeClient({
    api,
    getSnapshot: () => makeSnapshot(() => ({ aiArmed: false, expiresAt: null, aiMaxVrefMv: 5000 })),
    onStatusChange: () => {},
    onAudit: () => {},
    baseUrl: `http://127.0.0.1:${port}`,
  });
  const client = mk();
  client.start();
  assert.equal(await waitFor(() => client.connected), true);

  // 第二页面接管：client 进入 replaced
  const client2 = mk();
  client2.start();
  assert.equal(await waitFor(() => client2.connected), true);
  assert.equal(await waitFor(() => client.replaced), true, '旧页面应进入被接管状态');

  // 同值 configure（“保存并重连”）应重新 hello 并重新成为活动页面
  client.configure({ baseUrl: client.baseUrl });
  assert.equal(await waitFor(() => bridge.activeClientId === client.clientId, 3000), true, '同值 configure 应重新注册');
  assert.equal(client.connected, true);
  assert.equal(client.replaced, false);
  assert.equal(await waitFor(() => bridge.lastState && bridge.lastState.clientId === client.clientId), true);

  client.stop();
  client2.stop();
  await bridge.stop();
});
