/* 主机测试：本地 HTTP 桥（鉴权/CORS/单页面替换/请求队列）与 MCP 策略模块。
 * 运行：node --test 05_软件开发/mcp_bridge/test/bridge_policy.test.mjs */

import test from 'node:test';
import assert from 'node:assert/strict';
import { Bridge } from '../bridge_http.mjs';
import {
  validateCommandString, classifyCommand, validateAiCommand, AiRateLimiter,
} from '../policy.mjs';

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const ORIGIN = 'http://localhost:8000';

async function startBridge() {
  const bridge = new Bridge({ port: 0, host: '127.0.0.1', log: () => {} });
  const addr = await bridge.start();
  return { bridge, base: `http://127.0.0.1:${addr.port}`, port: addr.port };
}

function headers(extra = {}) {
  return { 'Content-Type': 'application/json', ...extra };
}

test('MCP 策略模块：与页面端规则一致', () => {
  assert.equal(validateCommandString('stat').ok, true);
  assert.equal(validateCommandString('stat\nstart').ok, false);
  assert.equal(classifyCommand('cal save').reason, 'CAL_FORBIDDEN');
  assert.equal(classifyCommand('stream 1000').kind, 'denied');
  const unarmed = { aiArmed: false, expiresAt: null, aiMaxVrefMv: 5000 };
  assert.equal(validateAiCommand('stat', unarmed).ok, true);
  assert.equal(validateAiCommand('stop', unarmed).ok, true);
  assert.equal(validateAiCommand('start', unarmed).error, 'NOT_ARMED');
  const armed = { aiArmed: true, expiresAt: Date.now() + 60000, aiMaxVrefMv: 4500 };
  assert.equal(validateAiCommand('start', armed).ok, true);
  assert.equal(validateAiCommand('set 4600', armed).error, 'DENIED');
  assert.equal(validateAiCommand('set 4500', armed).ok, true);
  assert.equal(validateAiCommand('cal i 100 200', armed).error, 'DENIED');
  // 限时授权已取消：expiresAt 为过去时间戳时，只要 aiArmed:true 仍允许控制
  const pastExpiry = { aiArmed: true, expiresAt: Date.now() - 1, aiMaxVrefMv: 4500 };
  assert.equal(validateAiCommand('start', pastExpiry).ok, true);
  assert.equal(validateAiCommand('start', pastExpiry, Date.now() + 1e9).ok, true);
  const rl = new AiRateLimiter();
  for (let i = 0; i < 5; i++) assert.equal(rl.checkAndRecord('stat', 1000 + i).ok, true);
  assert.equal(rl.checkAndRecord('stat', 1005).error, 'BUSY');
});

test('桥访问与 CORS 预检：无需 token / 非法 Origin 403 / 回显白名单 Origin', async () => {
  const { bridge, base } = await startBridge();
  try {
    // 无任何鉴权头：本机进程直接访问 /api/health
    let res = await fetch(`${base}/api/health`);
    assert.equal(res.status, 200);
    let body = await res.json();
    assert.equal(body.ok, true);
    assert.equal(body.version, '1.0.0');

    // 白名单 Origin 原样回显（绝不返回 *）
    res = await fetch(`${base}/api/health`, { headers: { ...headers(), Origin: ORIGIN } });
    assert.equal(res.status, 200);
    assert.equal(res.headers.get('access-control-allow-origin'), ORIGIN);
    assert.notEqual(res.headers.get('access-control-allow-origin'), '*');
    body = await res.json();
    assert.equal(body.ok, true);

    // 非白名单 Origin 拒绝
    res = await fetch(`${base}/api/health`, { headers: { ...headers(), Origin: 'http://evil.example' } });
    assert.equal(res.status, 403);

    // OPTIONS 预检：无需 token，回显 Origin 与允许头（仅 Content-Type，不含 X-Bridge-Token）
    res = await fetch(`${base}/api/hello`, {
      method: 'OPTIONS',
      headers: { Origin: ORIGIN, 'Access-Control-Request-Method': 'POST', 'Access-Control-Request-Headers': 'content-type' },
    });
    assert.equal(res.status, 204);
    assert.equal(res.headers.get('access-control-allow-origin'), ORIGIN);
    const allowHeaders = res.headers.get('access-control-allow-headers') || '';
    assert.match(allowHeaders, /Content-Type/i);
    assert.equal(allowHeaders.toLowerCase().includes('x-bridge-token'), false);
    assert.match(res.headers.get('access-control-allow-methods') || '', /POST/);

    res = await fetch(`${base}/api/hello`, { method: 'OPTIONS', headers: { Origin: 'http://evil.example' } });
    assert.equal(res.status, 403);

    // 状态里过期时间字段仍保留且恒为 null
    assert.equal(bridge.getPermissions(), null);
  } finally {
    await bridge.stop();
  }
});

test('单活动页面：第二页面 hello 替换旧页面，旧页面 409 且不能覆盖状态', async () => {
  const { bridge, base } = await startBridge();
  try {
    let res = await fetch(`${base}/api/hello`, {
      method: 'POST', headers: headers({ Origin: ORIGIN }),
      body: JSON.stringify({ clientId: 'page-AAAA', pageVersion: 'v4.0-mcp' }),
    });
    assert.equal(res.status, 200);
    let j = await res.json();
    assert.equal(j.ok, true);
    assert.equal(j.replaced, false);

    // 旧页面挂起长轮询
    const oldPoll = fetch(`${base}/api/poll?clientId=page-AAAA&timeoutMs=5000`, {
      headers: headers({ Origin: ORIGIN }),
    }).then(async (r) => ({ status: r.status, body: await r.json() }));

    await sleep(60);
    // 新页面 hello 接管
    res = await fetch(`${base}/api/hello`, {
      method: 'POST', headers: headers({ Origin: ORIGIN }),
      body: JSON.stringify({ clientId: 'page-BBBB', pageVersion: 'v4.0-mcp' }),
    });
    j = await res.json();
    assert.equal(j.ok, true);
    assert.equal(j.replaced, true);

    const oldRes = await oldPoll;
    assert.equal(oldRes.status, 409);
    assert.equal(oldRes.body.error, 'REPLACED');

    // 旧页面后续 poll/state 均被拒
    res = await fetch(`${base}/api/poll?clientId=page-AAAA&timeoutMs=100`, { headers: headers() });
    assert.equal(res.status, 409);
    res = await fetch(`${base}/api/state`, {
      method: 'POST', headers: headers(),
      body: JSON.stringify({ clientId: 'page-AAAA', permissions: { aiArmed: false } }),
    });
    assert.equal(res.status, 409);

    // 新页面状态可上报
    res = await fetch(`${base}/api/state`, {
      method: 'POST', headers: headers({ Origin: ORIGIN }),
      body: JSON.stringify({ clientId: 'page-BBBB', connected: true, permissions: { aiArmed: false, expiresAt: null, aiMaxVrefMv: 5000 } }),
    });
    assert.equal(res.status, 200);
    assert.equal(bridge.lastState.clientId, 'page-BBBB');
  } finally {
    await bridge.stop();
  }
});

test('单活动页面竞态：旧页面正在执行请求（未长轮询）时被新页面 hello，后续接口一律 409 REPLACED', async () => {
  const { bridge, base } = await startBridge();
  try {
    let res = await fetch(`${base}/api/hello`, {
      method: 'POST', headers: headers({ Origin: ORIGIN }),
      body: JSON.stringify({ clientId: 'page-RACEA', pageVersion: 'v4.0-mcp' }),
    });
    assert.equal(res.status, 200);

    // 旧页面上报 armed 状态
    res = await fetch(`${base}/api/state`, {
      method: 'POST', headers: headers({ Origin: ORIGIN }),
      body: JSON.stringify({ clientId: 'page-RACEA', connected: true, permissions: { aiArmed: true, expiresAt: Date.now() + 60000, aiMaxVrefMv: 5000 } }),
    });
    assert.equal(res.status, 200);
    assert.equal(bridge.isArmedNow(), true);

    // 旧页面取走一个请求但尚未回结果（不在长轮询中，模拟慢请求执行中）
    const waitPoll = fetch(`${base}/api/poll?clientId=page-RACEA&timeoutMs=5000`, {
      headers: headers({ Origin: ORIGIN }),
    }).then(async (r) => ({ status: r.status, body: await r.json() }));
    await sleep(40);
    const reqPromise = bridge.enqueueRequest('send_command', { command: 'start', timeoutMs: 2000 }, 3000);
    const pollRes = await waitPoll;
    assert.equal(pollRes.status, 200);

    // 新页面 hello 接管
    res = await fetch(`${base}/api/hello`, {
      method: 'POST', headers: headers({ Origin: ORIGIN }),
      body: JSON.stringify({ clientId: 'page-RACEB', pageVersion: 'v4.0-mcp' }),
    });
    const helloBody = await res.json();
    assert.equal(helloBody.ok, true);
    assert.equal(helloBody.replaced, true);

    // 替换瞬间：armed 状态已清空，旧排队控制请求被取消
    assert.equal(bridge.isArmedNow(), false);
    assert.equal(bridge.lastState, null);
    const lateRes = await reqPromise;
    assert.equal(lateRes.ok, false);
    assert.equal(lateRes.error, 'NOT_ARMED');

    // 旧页面回结果 → 409 REPLACED（而非 NOT_ACTIVE，不会触发自动重 hello 抢回）
    res = await fetch(`${base}/api/result`, {
      method: 'POST', headers: headers({ Origin: ORIGIN }),
      body: JSON.stringify({ id: pollRes.body.id, clientId: 'page-RACEA', ok: true }),
    });
    assert.equal(res.status, 409);
    assert.equal((await res.json()).error, 'REPLACED');

    // 旧页面后续 poll/state/logs 均 409 REPLACED
    res = await fetch(`${base}/api/poll?clientId=page-RACEA&timeoutMs=100`, { headers: headers({ Origin: ORIGIN }) });
    assert.equal(res.status, 409);
    assert.equal((await res.json()).error, 'REPLACED');
    res = await fetch(`${base}/api/state`, {
      method: 'POST', headers: headers({ Origin: ORIGIN }),
      body: JSON.stringify({ clientId: 'page-RACEA', connected: true, permissions: { aiArmed: false } }),
    });
    assert.equal(res.status, 409);
    assert.equal((await res.json()).error, 'REPLACED');
    res = await fetch(`${base}/api/logs`, {
      method: 'POST', headers: headers({ Origin: ORIGIN }),
      body: JSON.stringify({ clientId: 'page-RACEA', entries: [] }),
    });
    assert.equal(res.status, 409);
    assert.equal((await res.json()).error, 'REPLACED');

    // 新页面正常接管并上报状态
    res = await fetch(`${base}/api/state`, {
      method: 'POST', headers: headers({ Origin: ORIGIN }),
      body: JSON.stringify({ clientId: 'page-RACEB', connected: true, permissions: { aiArmed: false, expiresAt: null, aiMaxVrefMv: 5000 } }),
    });
    assert.equal(res.status, 200);
    assert.equal(bridge.lastState.clientId, 'page-RACEB');

    // 等待 >1.5 s：旧页面不会自动 hello 抢回 active
    await sleep(1600);
    assert.equal(bridge.activeClientId, 'page-RACEB');

    // 旧页面手动重新 hello 可重新接管（允许手动重连）
    res = await fetch(`${base}/api/hello`, {
      method: 'POST', headers: headers({ Origin: ORIGIN }),
      body: JSON.stringify({ clientId: 'page-RACEA', pageVersion: 'v4.0-mcp' }),
    });
    assert.equal(res.status, 200);
    assert.equal(bridge.activeClientId, 'page-RACEA');
  } finally {
    await bridge.stop();
  }
});

test('桥请求队列：长轮询交付 / result 回传 / 超时清理 / 授权关闭取消排队控制请求', async () => {
  const { bridge, base } = await startBridge();
  try {
    let res = await fetch(`${base}/api/hello`, {
      method: 'POST', headers: headers(),
      body: JSON.stringify({ clientId: 'page-TEST', pageVersion: 'v4.0-mcp' }),
    });
    assert.equal(res.status, 200);

    // 1) 长轮询取请求并回结果
    const waitPoll = fetch(`${base}/api/poll?clientId=page-TEST&timeoutMs=2000`, { headers: headers() });
    await sleep(40);
    const reqPromise = bridge.enqueueRequest('get_samples', { windowSec: 2, maxPoints: 10 }, 1000);
    const pollRes = await waitPoll;
    assert.equal(pollRes.status, 200);
    const req = await pollRes.json();
    assert.equal(req.type, 'get_samples');
    assert.equal(req.params.windowSec, 2);
    res = await fetch(`${base}/api/result`, {
      method: 'POST', headers: headers(),
      body: JSON.stringify({ id: req.id, clientId: 'page-TEST', ok: true, data: { t: [0, 1], v: [5000, 5001] } }),
    });
    assert.equal(res.status, 200);
    const result = await reqPromise;
    assert.equal(result.ok, true);
    assert.deepEqual(result.data.t, [0, 1]);

    // 2) 无匹配 result id -> 404
    res = await fetch(`${base}/api/result`, {
      method: 'POST', headers: headers(),
      body: JSON.stringify({ id: 'r999', clientId: 'page-TEST', ok: true }),
    });
    assert.equal(res.status, 404);

    // 3) 超时清理：页面取走请求但不回结果
    const poll2 = fetch(`${base}/api/poll?clientId=page-TEST&timeoutMs=1000`, { headers: headers() });
    await sleep(40);
    const pTimeout = bridge.enqueueRequest('get_samples', {}, 140);
    const r2 = await poll2;
    assert.equal(r2.status, 200);
    const timeoutRes = await pTimeout;
    assert.equal(timeoutRes.ok, false);
    assert.equal(timeoutRes.error, 'TIMEOUT');

    // 4) 页面上报 aiArmed=false 时，排队中的控制请求立即 NOT_ARMED
    const pQueued = bridge.enqueueRequest('send_command', { command: 'start', timeoutMs: 2000 }, 2000);
    res = await fetch(`${base}/api/state`, {
      method: 'POST', headers: headers(),
      body: JSON.stringify({ clientId: 'page-TEST', connected: true, permissions: { aiArmed: false, expiresAt: null, aiMaxVrefMv: 5000 } }),
    });
    assert.equal(res.status, 200);
    const queuedRes = await pQueued;
    assert.equal(queuedRes.ok, false);
    assert.equal(queuedRes.error, 'NOT_ARMED');

    // 5) 无页面后 enqueue 返回 NO_PAGE（页面心跳过期）
    bridge.pageLastSeenAt = Date.now() - 10000;
    const noPage = await bridge.enqueueRequest('get_samples', {}, 500);
    assert.equal(noPage.ok, false);
    assert.equal(noPage.error, 'NO_PAGE');

    // 6) 日志批量上报与健康状态
    res = await fetch(`${base}/api/logs`, {
      method: 'POST', headers: headers(),
      body: JSON.stringify({ clientId: 'page-TEST', entries: [{ ts: 1, source: 'USER', text: '命令 stat' }, { ts: 2, source: 'AI', text: '命令 raw' }] }),
    });
    assert.equal(res.status, 200);
    assert.ok(bridge.getLogs({ limit: 10, kind: 'AI' }).some((e) => e.text === '命令 raw'));
    res = await fetch(`${base}/api/health`, { headers: headers() });
    const health = await res.json();
    assert.equal(health.pageVersion, 'v4.0-mcp');
    assert.equal(health.aiArmed, false);
  } finally {
    await bridge.stop();
  }
});

test('桥 isArmedNow/getPermissions：忽略过期时间戳，expiresAt 恒为 null', async () => {
  const { bridge, base } = await startBridge();
  try {
    let res = await fetch(`${base}/api/hello`, {
      method: 'POST', headers: headers(),
      body: JSON.stringify({ clientId: 'page-ARMCHECK', pageVersion: 'v4.0-mcp' }),
    });
    assert.equal(res.status, 200);
    res = await fetch(`${base}/api/state`, {
      method: 'POST', headers: headers(),
      body: JSON.stringify({ clientId: 'page-ARMCHECK', permissions: { aiArmed: true, expiresAt: Date.now() - 1000, aiMaxVrefMv: 5000 } }),
    });
    assert.equal(res.status, 200);
    assert.equal(bridge.isArmedNow(), true);
    const perms = bridge.getPermissions();
    assert.equal(perms.aiArmed, true);
    assert.equal(perms.expiresAt, null);
    res = await fetch(`${base}/api/state`, {
      method: 'POST', headers: headers(),
      body: JSON.stringify({ clientId: 'page-ARMCHECK', permissions: { aiArmed: false, expiresAt: Date.now() + 60000, aiMaxVrefMv: 5000 } }),
    });
    assert.equal(res.status, 200);
    assert.equal(bridge.isArmedNow(), false);
    assert.equal(bridge.getPermissions().expiresAt, null);
  } finally {
    await bridge.stop();
  }
});
