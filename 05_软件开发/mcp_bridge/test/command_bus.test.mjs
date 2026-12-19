/* 主机单测：前端命令总线（web_console/js/command_bus.js）与 AI 策略/速率限制。
 * 运行：node --test 05_软件开发/mcp_bridge/test/command_bus.test.mjs */

import test from 'node:test';
import assert from 'node:assert/strict';
import {
  validateCommandString, classifyCommand, validateAiCommand, AiRateLimiter, CommandBus,
} from '../../web_console/js/command_bus.js';

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

function makeBus({ uploading = false, defaultTimeoutMs = 400 } = {}) {
  const writes = [];
  const audits = [];
  const events = [];
  let up = uploading;
  const bus = new CommandBus({
    sendText: (cmd) => { writes.push(cmd); return Promise.resolve(); },
    onAudit: (ev) => audits.push(ev),
    onEvent: (name, detail) => events.push({ name, detail }),
    defaultTimeoutMs,
    getUploading: () => up,
  });
  return { bus, writes, audits, events, setUploading: (v) => { up = v; } };
}

test('命令字符串校验：换行/非 ASCII/超长/空', () => {
  assert.equal(validateCommandString('stat').ok, true);
  assert.equal(validateCommandString('  stat  ').command, 'stat');
  assert.equal(validateCommandString('stat\nstart').ok, false);
  assert.equal(validateCommandString('stat\r').ok, false);
  assert.equal(validateCommandString('stat；').ok, false);
  assert.equal(validateCommandString('x'.repeat(48)).ok, false);
  assert.equal(validateCommandString('x'.repeat(47)).ok, true);
  assert.equal(validateCommandString('').ok, false);
  assert.equal(validateCommandString(123).ok, false);
});

test('命令分类：只读/stop/控制/拒绝', () => {
  for (const c of ['help', 'stat', 'raw', 'diag', 'cap status']) {
    assert.equal(classifyCommand(c).kind, 'read', c);
  }
  assert.equal(classifyCommand('stop').kind, 'stop');
  for (const c of ['start', 'reset', 'stream 0', 'stream 500', 'set 5000', 'cap arm now',
    'cap arm fault 20k', 'cap dump', 'cap abort']) {
    assert.equal(classifyCommand(c).kind, 'control', c);
  }
  assert.equal(classifyCommand('stream 1000').kind, 'denied');
  assert.equal(classifyCommand('stream 1000').reason, 'STREAM_1000_CLOSED');
  for (const c of ['cal i 100 100', 'cal v 100 100', 'cal save', 'cal reset', 'cal']) {
    const info = classifyCommand(c);
    assert.equal(info.kind, 'denied', c);
    assert.equal(info.reason, 'CAL_FORBIDDEN', c);
  }
  assert.equal(classifyCommand('reboot').kind, 'denied');
  assert.equal(classifyCommand('set 99999').rangeError, true);
  assert.equal(classifyCommand('cap arm now 20k').canonical, 'cap arm now 20k');
  assert.equal(classifyCommand('cap arm now').canonical, 'cap arm now 20k');
});

test('AI 策略矩阵：未 armed 只读+stop 可用、控制 NOT_ARMED、cal 永远 DENIED', () => {
  const unarmed = { aiArmed: false, expiresAt: null, aiMaxVrefMv: 5000 };
  assert.equal(validateAiCommand('stat', unarmed).ok, true);
  assert.equal(validateAiCommand('help', unarmed).ok, true);
  assert.equal(validateAiCommand('stop', unarmed).ok, true);
  for (const c of ['start', 'set 5000', 'reset', 'stream 0', 'stream 500', 'cap arm now 20k', 'cap dump', 'cap abort']) {
    const r = validateAiCommand(c, unarmed);
    assert.equal(r.ok, false, c);
    assert.equal(r.error, 'NOT_ARMED', c);
  }
  const armed = { aiArmed: true, expiresAt: Date.now() + 60000, aiMaxVrefMv: 4000 };
  assert.equal(validateAiCommand('start', armed).ok, true);
  assert.equal(validateAiCommand('set 3800', armed).ok, true);
  assert.equal(validateAiCommand('set 3000', armed).ok, true, '钳位到 3300 未超限');
  let r = validateAiCommand('set 4500', armed);
  assert.equal(r.ok, false);
  assert.equal(r.error, 'DENIED');
  r = validateAiCommand('cal save', armed);
  assert.equal(r.error, 'DENIED');
  r = validateAiCommand('stream 1000', armed);
  assert.equal(r.error, 'DENIED');
  // 限时授权已取消：expiresAt 无论过去/未来都不参与判断，只认 aiArmed === true
  const expired = { aiArmed: true, expiresAt: Date.now() - 1, aiMaxVrefMv: 5000 };
  assert.equal(validateAiCommand('start', expired).ok, true);
  const now = Date.now();
  const justValid = { aiArmed: true, expiresAt: now + 100, aiMaxVrefMv: 5000 };
  assert.equal(validateAiCommand('start', justValid, now).ok, true);
  assert.equal(validateAiCommand('start', justValid, now + 101).ok, true);
  assert.equal(validateAiCommand('start', { aiArmed: false, expiresAt: now + 1e9, aiMaxVrefMv: 5000 }).error, 'NOT_ARMED');
});

test('AI 速率限制：5 条/s 与连续 start 间隔 >= 5 s', () => {
  const rl = new AiRateLimiter({ maxPerSec: 5, startIntervalMs: 5000 });
  const t0 = 100000;
  for (let i = 0; i < 5; i++) assert.equal(rl.checkAndRecord('stat', t0 + i).ok, true);
  assert.equal(rl.checkAndRecord('stat', t0 + 10).error, 'BUSY');
  assert.equal(rl.checkAndRecord('stat', t0 + 1001).ok, true);
  assert.equal(rl.checkAndRecord('start', t0 + 2000).ok, true);
  assert.equal(rl.checkAndRecord('start', t0 + 6000).error, 'BUSY');
  assert.equal(rl.checkAndRecord('start', t0 + 7000).ok, true);
});

test('CommandBus：stat 不误匹配 1 Hz 状态行，匹配无单位回复', async () => {
  const { bus, writes } = makeBus();
  const p = bus.send('stat', { origin: 'user', timeoutMs: 300 });
  assert.deepEqual(writes, ['stat']);
  const line1hz = 'STATE=RUN F=0 R=0 FC=0 V=5001mV I=1025mA D=177 NTC=3370 AS=2 I0=9 IV=1 VG=1000 IG=1039';
  assert.equal(bus.handleLine(line1hz), false);
  assert.equal(bus.handleLine('STATE=RUN F=0 R=0 FC=0 V=5001 I=1025 D=177 NTC=3370 AS=2 I0=9 IV=1 VG=1000 IG=1039'), true);
  const res = await p;
  assert.equal(res.ok, true);
  assert.match(res.lines[0], /^STATE=RUN .*V=5001 I=1025 /);
});

test('CommandBus：用户与 AI 命令串行写入、回复按 FIFO 匹配', async () => {
  const { bus, writes, audits } = makeBus();
  const p1 = bus.send('stat', { origin: 'user' });
  const p2 = bus.send('raw', { origin: 'ai' });
  assert.deepEqual(writes, ['stat']); // 单条在途：第二条排队
  bus.handleLine('STATE=DISABLED F=0 R=0 FC=0 V=0 I=0 D=0 NTC=3370 AS=0 I0=9 IV=1 VG=1000 IG=1039');
  await p1;
  await Promise.resolve();
  assert.deepEqual(writes, ['stat', 'raw']);
  bus.handleLine('RAW V=2040 I=1210 NTC=3370 NTCTO=0 VREF=5000 I0=9 IV=1');
  const r2 = await p2;
  assert.equal(r2.ok, true);
  assert.equal(r2.lines[0].startsWith('RAW '), true);
  assert.ok(audits.some((a) => a.origin === 'user' && a.phase === 'done'));
  assert.ok(audits.some((a) => a.origin === 'ai' && a.phase === 'done'));
});

test('CommandBus：超时返回 TIMEOUT 且下一命令可继续', async () => {
  const { bus, writes } = makeBus({ defaultTimeoutMs: 80 });
  const r1 = await bus.send('stat', { origin: 'user' });
  assert.equal(r1.ok, false);
  assert.equal(r1.error, 'TIMEOUT');
  const p2 = bus.send('diag', { origin: 'user' });
  assert.deepEqual(writes, ['stat', 'diag']);
  bus.handleLine('DIAG TXDROP=0 RXDROP=0 CAPDROP=0 TICKLOSS=0 TEXTDROP=0');
  const r2 = await p2;
  assert.equal(r2.ok, true);
});

test('CommandBus：用户 stop 优先写入、取消未发送的 AI 控制命令并标记 USER_OVERRIDE', async () => {
  const { bus, writes, events } = makeBus();
  const pStat = bus.send('stat', { origin: 'user' });
  const pAiStart = bus.send('start', { origin: 'ai' });
  const pAiRaw = bus.send('raw', { origin: 'ai' }); // 排队中，等待 stat
  assert.deepEqual(writes, ['stat']);
  // 此时用户点击 stop：立即写串口（不等待 stat 回复），取消排队中的 AI 控制命令
  const pStop = bus.send('stop', { origin: 'user' });
  assert.deepEqual(writes, ['stat', 'stop']);
  const aiStartRes = await pAiStart;
  assert.equal(aiStartRes.ok, false);
  assert.equal(aiStartRes.error, 'NOT_ARMED');
  bus.handleLine('STATE=RUN F=0 R=0 FC=0 V=5000 I=1000 D=170 NTC=3370 AS=2 I0=9 IV=1 VG=1000 IG=1039');
  assert.equal((await pStat).ok, true);
  bus.handleLine('OK');
  assert.equal((await pStop).ok, true);
  // 队首 stat 完成后，AI 只读 raw 仍可发送
  await Promise.resolve(); await Promise.resolve();
  assert.deepEqual(writes, ['stat', 'stop', 'raw']);
  bus.handleLine('RAW V=2040 I=1210 NTC=3370 NTCTO=0 VREF=5000 I0=9 IV=1');
  assert.equal((await pAiRaw).ok, true);
  // USER_OVERRIDE 标记：AI 已写入串口的命令在用户 stop 期间完成时带标记
  const pAi2 = bus.send('raw', { origin: 'ai' });
  const pStop2 = bus.send('stop', { origin: 'user' });
  bus.handleLine('RAW V=2041 I=1211 NTC=3370 NTCTO=0 VREF=5000 I0=9 IV=1');
  const ai2 = await pAi2;
  assert.equal(ai2.ok, true);
  assert.equal(ai2.userOverride, true);
  assert.ok(events.some((e) => e.name === 'USER_OVERRIDE'));
  bus.handleLine('OK');
  assert.equal((await pStop2).ok, true);
});

test('CommandBus：cap dump 等待 CAP BEGIN→CAP END 并忽略异步 CAP DONE', async () => {
  const { bus } = makeBus();
  const p = bus.send('cap dump', { origin: 'user', timeoutMs: 300 });
  assert.equal(bus.handleLine('CAP DONE 2048 20k now'), false);
  assert.equal(bus.handleLine('CAP BEGIN 2048 20k now'), true);
  assert.equal(bus.handleLine('CAP END'), true);
  const r = await p;
  assert.equal(r.ok, true);
  assert.equal(r.lines.includes('CAP BEGIN 2048 20k now'), true);

  const p2 = bus.send('cap dump', { origin: 'user', timeoutMs: 300 });
  bus.handleLine('ERR: CAP IDLE');
  const r2 = await p2;
  assert.equal(r2.ok, false);
  assert.equal(r2.error, 'BUSY');
});

test('CommandBus：上传期间用户 cap abort 优先写入以中止上传', async () => {
  const { bus, writes, setUploading } = makeBus({ uploading: true });
  const pDump = bus.send('cap dump', { origin: 'user', timeoutMs: 500 });
  assert.deepEqual(writes, ['cap dump']);
  setUploading(false);
  setUploading(true);
  const pAbort = bus.send('cap abort', { origin: 'user' });
  assert.deepEqual(writes, ['cap dump', 'cap abort']);
  bus.handleLine('CAP END');
  assert.equal((await pDump).ok, true);
  bus.handleLine('OK');
  assert.equal((await pAbort).ok, true);
});

test('CommandBus：上传期间或 cap dump 超时至少 3 s，其余显式超时不变', async () => {
  const { bus, writes, setUploading } = makeBus();
  // 上传期间：显式 500ms 提升到 3000ms（固件串口忙，避免误超时）
  setUploading(true);
  const p1 = bus.send('stat', { origin: 'user', timeoutMs: 500 });
  assert.deepEqual(writes, ['stat']);
  assert.equal(bus._inflight[0].timeoutMs, 3000);
  bus.handleLine('STATE=RUN F=0 R=0 FC=0 V=5000 I=1000 D=170 NTC=3370 AS=2 I0=9 IV=1 VG=1000 IG=1039');
  assert.equal((await p1).ok, true);

  // 用户点 cap dump（state.uploading 尚为 false）：同样至少 3 s
  setUploading(false);
  const p2 = bus.send('cap dump', { origin: 'user', timeoutMs: 500 });
  assert.deepEqual(writes, ['stat', 'cap dump']);
  assert.equal(bus._inflight[0].timeoutMs, 3000);
  bus.handleLine('CAP BEGIN 2048 20k now');
  bus.handleLine('CAP END');
  assert.equal((await p2).ok, true);

  // 非上传、非 cap dump：显式短超时保持不变
  const p3 = bus.send('stat', { origin: 'user', timeoutMs: 300 });
  assert.equal(bus._inflight[0].timeoutMs, 300);
  bus.handleLine('STATE=DISABLED F=0 R=0 FC=0 V=0 I=0 D=0 NTC=3370 AS=0 I0=9 IV=1 VG=1000 IG=1039');
  assert.equal((await p3).ok, true);
});

test('CommandBus：串口断开 abortAll 终止队列与在途命令', async () => {
  const { bus } = makeBus();
  const p1 = bus.send('stat', { origin: 'user' });
  const p2 = bus.send('raw', { origin: 'user' });
  bus.abortAll('DISCONNECTED', '串口已断开');
  assert.equal((await p1).error, 'DISCONNECTED');
  assert.equal((await p2).error, 'DISCONNECTED');
});
