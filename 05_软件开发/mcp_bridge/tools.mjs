/* MCP 工具定义与处理函数（见 05_Web上位机与MCP设计及验收规范.md §5.3）。
 * 所有工具返回结构化 JSON；失败为 {ok:false, error:<code>, message}。
 * 只读快照/日志/等待工具从桥缓存直接读取，不占用页面串口；命令与样本/捕获工具经桥队列请求页面执行。 */

import { validateCommandString, validateAiCommand, AiRateLimiter } from './policy.mjs';

const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

function err(error, message, extra = {}) {
  return { ok: false, error, message, ...extra };
}

function checkInt(value, min, max, name, { optional = false, def = null } = {}) {
  if (value === undefined || value === null) {
    if (optional) return { ok: true, value: def };
    return { ok: false, message: `${name} 必填` };
  }
  const n = Number(value);
  if (!Number.isInteger(n) || n < min || n > max) {
    return { ok: false, message: `${name} 必须是 ${min}..${max} 的整数` };
  }
  return { ok: true, value: n };
}

function summarizeState(state) {
  if (!state) return null;
  return {
    ts: state.ts ?? null,
    connected: state.connected === true,
    portLabel: state.portLabel ?? null,
    firmwareVersion: state.firmwareVersion ?? null,
    status: state.status ?? null,
    latestFrame: state.latestFrame ?? null,
    stream: state.stream ?? null,
    diag: state.diag ?? null,
    capture: state.capture ?? null,
    recording: state.recording ?? null,
    permissions: state.permissions ?? null,
  };
}

function stateNoPage(ctx) {
  if (!ctx.bridge.isPageConnected()) {
    return err('NO_PAGE', 'Web 页面未连接本地桥（请确认页面已打开并点击“保存并重连”）');
  }
  return null;
}

async function executeAiSendCommand(ctx, command, timeoutMs) {
  const perms = ctx.bridge.getPermissions();
  const v = validateAiCommand(command, perms, Date.now());
  if (!v.ok) return err(v.error, v.message);
  const pageErr = stateNoPage(ctx);
  if (pageErr) return pageErr;
  const rate = ctx.limiter.checkAndRecord(v.canonical || v.command, Date.now());
  if (!rate.ok) return err(rate.error, rate.message);
  const timeout = Math.max(500, Math.min(3000, timeoutMs || 2000));
  const res = await ctx.bridge.enqueueRequest(
    'send_command',
    { command: v.canonical || v.command, timeoutMs: timeout },
    timeout + 1200
  );
  if (!res.ok) {
    const data = res.data && typeof res.data === 'object' ? res.data : {};
    return err(res.error || 'DENIED', res.message || '命令执行失败', {
      command: v.canonical || v.command,
      ...(Array.isArray(data.lines) ? { lines: data.lines } : {}),
      ...(res.lines ? { lines: res.lines } : {}),
      ...(data.state ? { state: data.state } : {}),
      ...(res.userOverride || data.userOverride ? { userOverride: true } : {}),
    });
  }
  const data = res.data && typeof res.data === 'object' ? res.data : {};
  return {
    ok: true,
    command: data.command || v.canonical || v.command,
    lines: Array.isArray(data.lines) ? data.lines : (Array.isArray(res.lines) ? res.lines : []),
    elapsedMs: typeof data.elapsedMs === 'number' ? data.elapsedMs : res.elapsedMs,
    ...(data.state ? { state: data.state } : {}),
    ...(res.userOverride || data.userOverride ? { userOverride: true } : {}),
  };
}

/* ---------------- 工具 schema ---------------- */

export const TOOL_DEFINITIONS = [
  {
    name: 'web_get_bridge_status',
    description: '只读：查看本地桥与 Web 页面连接状态、固件版本、串口连接、AI armed 状态、队列/在途请求。',
    inputSchema: { type: 'object', properties: {}, additionalProperties: false },
  },
  {
    name: 'web_get_state',
    description: '只读：读取页面最新状态快照（连接、状态行字段、最新遥测帧、流统计、diag、捕获状态/进度、录制状态、权限）。',
    inputSchema: {
      type: 'object',
      properties: { detail: { type: 'string', enum: ['summary', 'full'] } },
      additionalProperties: false,
    },
  },
  {
    name: 'web_get_samples',
    description: '只读：读取实时流环形缓冲窗口样本（不占串口、不改动原始缓冲）。v 单位 mV，i 单位 mA，d 为 CCR，vRaw/iRaw 为 ADC 原始码（1000 Hz 帧为 null）。',
    inputSchema: {
      type: 'object',
      properties: {
        windowSec: { type: 'integer', minimum: 1, maximum: 30 },
        maxPoints: { type: 'integer', minimum: 1, maximum: 1000 },
        series: {
          type: 'array',
          items: { type: 'string', enum: ['v', 'i', 'd', 'vRaw', 'iRaw'] },
        },
      },
      additionalProperties: false,
    },
  },
  {
    name: 'web_get_logs',
    description: '只读：读取页面/审计日志尾部（含 [USER]/[AI]/[SYS] 来源）。',
    inputSchema: {
      type: 'object',
      properties: {
        limit: { type: 'integer', minimum: 1, maximum: 200 },
        kind: { type: 'string' },
      },
      additionalProperties: false,
    },
  },
  {
    name: 'web_send_command',
    description: '发送白名单文本命令并等待匹配回复。只读命令（help/stat/raw/diag/cap status）与 stop 始终允许；start/set/reset/stream/cap arm/dump/abort 需页面开启“允许 AI 控制”；cal 永远禁止。',
    inputSchema: {
      type: 'object',
      properties: {
        command: { type: 'string' },
        timeoutMs: { type: 'integer', minimum: 500, maximum: 3000 },
      },
      required: ['command'],
      additionalProperties: false,
    },
  },
  {
    name: 'web_stream_start',
    description: '需 armed：开启实时流（仅接受 rate=500，发送 stream 500）。',
    inputSchema: {
      type: 'object',
      properties: { rate: { type: 'integer', enum: [500] } },
      additionalProperties: false,
    },
  },
  {
    name: 'web_stream_stop',
    description: '需 armed：关闭实时流（发送 stream 0，恢复 1 Hz 状态行）。',
    inputSchema: { type: 'object', properties: {}, additionalProperties: false },
  },
  {
    name: 'web_capture_arm',
    description: '需 armed：布防 20 kHz 触发捕获（发送 cap arm <trigger> 20k）。',
    inputSchema: {
      type: 'object',
      properties: {
        trigger: { type: 'string', enum: ['now', 'start', 'stop', 'fault'] },
        rate: { type: 'string', enum: ['20k'] },
      },
      required: ['trigger'],
      additionalProperties: false,
    },
  },
  {
    name: 'web_capture_status',
    description: '只读：查询并解析捕获状态（CAP IDLE / CAP ARMED / CAP DONE <N> <rate> <trig>）。',
    inputSchema: { type: 'object', properties: {}, additionalProperties: false },
  },
  {
    name: 'web_capture_dump',
    description: '需 armed：发送 cap dump，等待 CAP BEGIN→全部分块→CAP END，返回验证结果（点数/块数/缺块/触发源/耗时）。',
    inputSchema: {
      type: 'object',
      properties: { timeoutMs: { type: 'integer', minimum: 1000, maximum: 10000 } },
      additionalProperties: false,
    },
  },
  {
    name: 'web_capture_get',
    description: '只读：分块读取已上传捕获数据（每次最多 256 点），返回 V_mV/I_mA 与相对触发时间；缺失样本为 null。',
    inputSchema: {
      type: 'object',
      properties: {
        offset: { type: 'integer', minimum: 0, maximum: 4095 },
        limit: { type: 'integer', minimum: 1, maximum: 256 },
      },
      additionalProperties: false,
    },
  },
  {
    name: 'web_capture_summary',
    description: '只读：返回捕获元数据、触发点前后 32 点样本、V/I 最小/最大/均值与缺块状态。',
    inputSchema: { type: 'object', properties: {}, additionalProperties: false },
  },
  {
    name: 'web_capture_abort',
    description: '需 armed：发送 cap abort（上传中中止上传；空闲/布防时清除捕获）。',
    inputSchema: { type: 'object', properties: {}, additionalProperties: false },
  },
  {
    name: 'web_wait_for',
    description: '只读：等待页面状态满足条件（connected / stateIn / faultChanged / faultNonZero / streamMode / captureState / minFrames / aiArmed），超时返回 TIMEOUT 与最后快照摘要。',
    inputSchema: {
      type: 'object',
      properties: {
        condition: { type: 'object' },
        timeoutMs: { type: 'integer', minimum: 100, maximum: 30000 },
        pollMs: { type: 'integer', minimum: 50, maximum: 1000 },
      },
      required: ['condition'],
      additionalProperties: false,
    },
  },
  {
    name: 'web_export_note',
    description: '只读：返回当前实时流录制与捕获数据的可导出状态与行数（桥不读取浏览器文件系统）。',
    inputSchema: { type: 'object', properties: {}, additionalProperties: false },
  },
];

/* ---------------- 工具处理函数 ---------------- */

const HANDLERS = {
  async web_get_bridge_status(_args, ctx) {
    const s = ctx.bridge.getStatus();
    const st = ctx.bridge.lastState;
    return {
      ok: true,
      bridge: { version: s.version, host: s.host, port: s.port, uptimeMs: s.uptimeMs },
      page: {
        connected: s.pageConnected,
        version: s.pageVersion,
        stateAgeMs: s.stateAgeMs,
      },
      serial: {
        connected: !!(st && st.connected),
        portLabel: st ? (st.portLabel ?? null) : null,
        firmwareVersion: st ? (st.firmwareVersion ?? null) : null,
      },
      firmwareVersion: st ? (st.firmwareVersion ?? null) : null,
      armed: {
        aiArmed: s.aiArmed,
        expiresAt: s.permissions ? s.permissions.expiresAt : null,
        aiMaxVrefMv: s.permissions ? s.permissions.aiMaxVrefMv : null,
        stateFresh: s.permissions ? s.permissions.stateFresh : false,
      },
      queue: { pending: s.queueLength, inflight: s.inflight },
    };
  },

  async web_get_state(args, ctx) {
    const detail = args.detail === undefined ? 'summary' : args.detail;
    if (detail !== 'summary' && detail !== 'full') {
      return err('INVALID_ARG', 'detail 只能是 "summary" 或 "full"');
    }
    const pageErr = stateNoPage(ctx);
    if (pageErr) return pageErr;
    const state = ctx.bridge.lastState;
    if (!state) return err('NO_PAGE', '页面已连接但尚未上报状态快照');
    const ageMs = ctx.bridge.getStateAgeMs();
    return {
      ok: true,
      detail,
      ageMs,
      stale: ageMs != null && ageMs > 1500,
      state: detail === 'full' ? state : summarizeState(state),
    };
  },

  async web_get_samples(args, ctx) {
    const w = checkInt(args.windowSec, 1, 30, 'windowSec', { optional: true, def: 10 });
    if (!w.ok) return err('INVALID_ARG', w.message);
    const m = checkInt(args.maxPoints, 1, 1000, 'maxPoints', { optional: true, def: 500 });
    if (!m.ok) return err('INVALID_ARG', m.message);
    const allowedSeries = ['v', 'i', 'd', 'vRaw', 'iRaw'];
    let series = allowedSeries;
    if (args.series !== undefined) {
      if (!Array.isArray(args.series) || args.series.length === 0) {
        return err('INVALID_ARG', 'series 必须是非空数组（v/i/d/vRaw/iRaw 子集）');
      }
      for (const s of args.series) {
        if (!allowedSeries.includes(s)) return err('INVALID_ARG', `未知 series: ${s}`);
      }
      series = [...new Set(args.series)];
    }
    const pageErr = stateNoPage(ctx);
    if (pageErr) return pageErr;
    const res = await ctx.bridge.enqueueRequest('get_samples', {
      windowSec: w.value, maxPoints: m.value, series,
    }, 2500);
    if (!res.ok) return err(res.error || 'BUSY', res.message || '读取样本失败');
    const data = res.data && typeof res.data === 'object' ? res.data : {};
    return { ok: true, ...data };
  },

  async web_get_logs(args, ctx) {
    const lim = checkInt(args.limit, 1, 200, 'limit', { optional: true, def: 50 });
    if (!lim.ok) return err('INVALID_ARG', lim.message);
    if (args.kind !== undefined && typeof args.kind !== 'string') {
      return err('INVALID_ARG', 'kind 必须是字符串');
    }
    const logs = ctx.bridge.getLogs({ limit: lim.value, kind: args.kind });
    return { ok: true, count: logs.length, logs };
  },

  async web_send_command(args, ctx) {
    if (typeof args.command !== 'string') return err('INVALID_ARG', 'command 必填且必须是字符串');
    const sv = validateCommandString(args.command);
    if (!sv.ok) return err(sv.error, sv.message);
    const t = checkInt(args.timeoutMs, 500, 3000, 'timeoutMs', { optional: true, def: 2000 });
    if (!t.ok) return err('INVALID_ARG', t.message);
    return executeAiSendCommand(ctx, sv.command, t.value);
  },

  async web_stream_start(args, ctx) {
    const rate = args.rate === undefined ? 500 : args.rate;
    if (rate === 1000) return err('DENIED', 'stream 1000 属 P4 未验收档，不开放给 AI');
    if (rate !== 500) return err('INVALID_ARG', 'rate 仅支持 500');
    return executeAiSendCommand(ctx, 'stream 500', 2000);
  },

  async web_stream_stop(_args, ctx) {
    return executeAiSendCommand(ctx, 'stream 0', 2000);
  },

  async web_capture_arm(args, ctx) {
    const trig = args.trigger;
    if (!['now', 'start', 'stop', 'fault'].includes(trig)) {
      return err('INVALID_ARG', 'trigger 必须是 now/start/stop/fault');
    }
    if (args.rate !== undefined && args.rate !== '20k') {
      return err('INVALID_ARG', 'rate 仅支持 "20k"');
    }
    return executeAiSendCommand(ctx, `cap arm ${trig} 20k`, 2000);
  },

  async web_capture_status(_args, ctx) {
    const pageErr = stateNoPage(ctx);
    if (pageErr) return pageErr;
    const rate = ctx.limiter.checkAndRecord('cap status', Date.now());
    if (!rate.ok) return err(rate.error, rate.message);
    const res = await ctx.bridge.enqueueRequest('capture_status', {}, 4500);
    if (!res.ok) return err(res.error || 'DENIED', res.message || '查询捕获状态失败');
    const data = res.data && typeof res.data === 'object' ? res.data : {};
    return { ok: true, ...data };
  },

  async web_capture_dump(args, ctx) {
    const t = checkInt(args.timeoutMs, 1000, 10000, 'timeoutMs', { optional: true, def: 8000 });
    if (!t.ok) return err('INVALID_ARG', t.message);
    const perms = ctx.bridge.getPermissions();
    const v = validateAiCommand('cap dump', perms, Date.now());
    if (!v.ok) return err(v.error, v.message);
    const pageErr = stateNoPage(ctx);
    if (pageErr) return pageErr;
    const rate = ctx.limiter.checkAndRecord('cap dump', Date.now());
    if (!rate.ok) return err(rate.error, rate.message);
    const res = await ctx.bridge.enqueueRequest('capture_dump', { timeoutMs: t.value }, t.value + 1500);
    if (!res.ok) {
      const data = res.data && typeof res.data === 'object' ? res.data : {};
      return err(res.error || 'BUSY', res.message || '捕获上传失败', data);
    }
    const data = res.data && typeof res.data === 'object' ? res.data : {};
    if (data.complete === false) {
      return {
        ok: false,
        error: 'BUSY',
        message: `捕获上传不完整：缺 ${data.missingBlocks ?? '?'} 块 / ${data.missingSamples ?? '?'} 样本（可能被 cap abort 中止或串口丢块）`,
        ...data,
      };
    }
    return { ok: true, ...data };
  },

  async web_capture_get(args, ctx) {
    const o = checkInt(args.offset, 0, 4095, 'offset', { optional: true, def: 0 });
    if (!o.ok) return err('INVALID_ARG', o.message);
    const l = checkInt(args.limit, 1, 256, 'limit', { optional: true, def: 64 });
    if (!l.ok) return err('INVALID_ARG', l.message);
    const pageErr = stateNoPage(ctx);
    if (pageErr) return pageErr;
    const res = await ctx.bridge.enqueueRequest('capture_get', { offset: o.value, limit: l.value }, 2500);
    if (!res.ok) return err(res.error || 'BUSY', res.message || '读取捕获数据失败');
    const data = res.data && typeof res.data === 'object' ? res.data : {};
    return { ok: true, ...data };
  },

  async web_capture_summary(_args, ctx) {
    const pageErr = stateNoPage(ctx);
    if (pageErr) return pageErr;
    const res = await ctx.bridge.enqueueRequest('capture_summary', {}, 2500);
    if (!res.ok) return err(res.error || 'BUSY', res.message || '读取捕获摘要失败');
    const data = res.data && typeof res.data === 'object' ? res.data : {};
    return { ok: true, ...data };
  },

  async web_capture_abort(_args, ctx) {
    return executeAiSendCommand(ctx, 'cap abort', 2500);
  },

  async web_wait_for(args, ctx) {
    const cond = args.condition;
    if (!cond || typeof cond !== 'object' || Array.isArray(cond)) {
      return err('INVALID_ARG', 'condition 必须是对象');
    }
    const keys = Object.keys(cond);
    const allowed = ['connected', 'stateIn', 'faultChanged', 'faultNonZero', 'streamMode', 'captureState', 'minFrames', 'aiArmed'];
    if (keys.length === 0) return err('INVALID_ARG', 'condition 至少包含一个条件');
    for (const k of keys) {
      if (!allowed.includes(k)) return err('INVALID_ARG', `未知条件字段：${k}`);
    }
    if ('connected' in cond && typeof cond.connected !== 'boolean') return err('INVALID_ARG', 'connected 必须是布尔值');
    if ('faultChanged' in cond && typeof cond.faultChanged !== 'boolean') return err('INVALID_ARG', 'faultChanged 必须是布尔值');
    if ('faultNonZero' in cond && typeof cond.faultNonZero !== 'boolean') return err('INVALID_ARG', 'faultNonZero 必须是布尔值');
    if ('aiArmed' in cond && typeof cond.aiArmed !== 'boolean') return err('INVALID_ARG', 'aiArmed 必须是布尔值');
    if ('stateIn' in cond) {
      if (!Array.isArray(cond.stateIn) || cond.stateIn.length === 0 || cond.stateIn.some((s) => typeof s !== 'string')) {
        return err('INVALID_ARG', 'stateIn 必须是非空字符串数组');
      }
    }
    if ('streamMode' in cond && ![0, 500, 1000].includes(cond.streamMode)) {
      return err('INVALID_ARG', 'streamMode 必须是 0/500/1000');
    }
    if ('captureState' in cond && !['IDLE', 'ARMED', 'DONE', 'UPLOADING'].includes(String(cond.captureState).toUpperCase())) {
      return err('INVALID_ARG', 'captureState 必须是 IDLE/ARMED/DONE/UPLOADING');
    }
    if ('minFrames' in cond && (!Number.isInteger(cond.minFrames) || cond.minFrames < 0)) {
      return err('INVALID_ARG', 'minFrames 必须是非负整数');
    }
    const t = checkInt(args.timeoutMs, 100, 30000, 'timeoutMs', { optional: true, def: 5000 });
    if (!t.ok) return err('INVALID_ARG', t.message);
    const p = checkInt(args.pollMs, 50, 1000, 'pollMs', { optional: true, def: 100 });
    if (!p.ok) return err('INVALID_ARG', p.message);
    const pageErr = stateNoPage(ctx);
    if (pageErr) return pageErr;

    const startAt = Date.now();
    const deadline = startAt + t.value;
    let baseline = null;
    const setBaselineIfNeeded = (st) => {
      if (baseline || !st || !st.status) return;
      baseline = { fault: st.status.fault ?? null, fc: st.status.fc ?? null };
    };
    setBaselineIfNeeded(ctx.bridge.lastState);

    const evaluate = (st) => {
      if (!st) return false;
      const status = st.status || {};
      const stream = st.stream || {};
      const capture = st.capture || {};
      const perms = st.permissions || {};
      if ('connected' in cond && (st.connected === true) !== cond.connected) return false;
      if ('stateIn' in cond && !cond.stateIn.includes(String(status.state || ''))) return false;
      if ('faultChanged' in cond && cond.faultChanged === true) {
        if (!baseline) return false;
        if ((status.fault ?? 0) === (baseline.fault ?? 0) && (status.fc ?? 0) <= (baseline.fc ?? 0)) return false;
      }
      if ('faultNonZero' in cond && ((status.fault ?? 0) !== 0) !== cond.faultNonZero) return false;
      if ('streamMode' in cond && stream.mode !== cond.streamMode) return false;
      if ('captureState' in cond && String(capture.state || '').toUpperCase() !== String(cond.captureState).toUpperCase()) return false;
      if ('minFrames' in cond && !(Number(stream.frames || 0) >= cond.minFrames)) return false;
      if ('aiArmed' in cond) {
        const armed = perms.aiArmed === true;
        if (armed !== cond.aiArmed) return false;
      }
      return true;
    };

    while (true) {
      if (!ctx.bridge.isPageConnected()) {
        return err('NO_PAGE', '等待期间 Web 页面断开连接', { elapsedMs: Date.now() - startAt, lastState: summarizeState(ctx.bridge.lastState) });
      }
      const st = ctx.bridge.lastState;
      setBaselineIfNeeded(st);
      if (evaluate(st)) {
        return { ok: true, matched: true, elapsedMs: Date.now() - startAt, state: summarizeState(st) };
      }
      const remain = deadline - Date.now();
      if (remain <= 0) {
        return err('TIMEOUT', `等待条件超时（${t.value} ms）`, {
          elapsedMs: Date.now() - startAt,
          condition: cond,
          lastState: summarizeState(st),
        });
      }
      await sleep(Math.min(p.value, remain));
    }
  },

  async web_export_note(_args, ctx) {
    const pageErr = stateNoPage(ctx);
    if (pageErr) return pageErr;
    const st = ctx.bridge.lastState;
    if (!st) return err('NO_PAGE', '页面已连接但尚未上报状态快照');
    const rec = st.recording || {};
    const cap = st.capture || {};
    const frames = Number(rec.count || 0);
    const capComplete = cap.complete === true;
    const missingSamples = Number(cap.missingSamples || 0);
    const captureCsvAvailable = capComplete && missingSamples === 0 && Number(cap.gotSamples || 0) > 0;
    return {
      ok: true,
      streamRecording: { active: rec.active === true, frames },
      capture: {
        state: cap.state ?? null,
        n: cap.n ?? 0,
        gotSamples: cap.gotSamples ?? 0,
        complete: capComplete,
        missingBlocks: cap.missingBlocks ?? 0,
        missingSamples,
      },
      export: {
        streamCsvAvailable: frames > 0,
        captureCsvAvailable,
        note: 'CSV 由页面本地 Blob 生成并下载，桥不读取浏览器文件系统',
      },
    };
  },
};

export function createToolContext(bridge) {
  return { bridge, limiter: new AiRateLimiter({ maxPerSec: 5, startIntervalMs: 5000 }) };
}

export async function callTool(ctx, name, args) {
  const handler = HANDLERS[name];
  if (!handler) return { ok: false, error: 'UNKNOWN_TOOL', message: `未知工具：${name}` };
  const safeArgs = (args && typeof args === 'object' && !Array.isArray(args)) ? args : {};
  try {
    const result = await handler(safeArgs, ctx);
    const resultObj = (result && typeof result === 'object') ? result : { ok: false, error: 'INTERNAL', message: '工具返回非对象' };
    const allowedErrors = ['NO_PAGE', 'NOT_ARMED', 'DENIED', 'BUSY', 'TIMEOUT', 'INVALID_ARG', 'DISCONNECTED'];
    if (!resultObj.ok) {
      if (!resultObj.error) resultObj.error = 'DENIED';
      if (!allowedErrors.includes(resultObj.error)) {
        // 未知错误码统一为 DENIED，但保留原始 message
        resultObj.error = 'DENIED';
      }
    }
    return resultObj;
  } catch (e) {
    return err('DENIED', `工具执行异常：${e && e.message ? e.message : String(e)}`);
  }
}
