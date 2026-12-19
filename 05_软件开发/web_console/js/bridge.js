/* 本地 MCP 桥客户端（页面侧，零第三方依赖）：
 * - 向桥注册唯一活动页面（hello），长轮询取 AI 请求并回传结果；
 * - 200 ms 或事件触发上报状态快照，批量上报审计日志，断桥自动重连（被接管后停止轮询）；
 * - AI 请求在页面端做最终执行点校验：白名单、armed、set 上限、速率限制、cal 禁止。
 * 串口唯一所有者仍是页面（所有命令经 CommandBus → SerialLink 单一 writer）。 */

import { validateAiCommand, AiRateLimiter } from './command_bus.js';

const PAGE_VERSION = 'v4.0-mcp';

function makeClientId() {
  try {
    if (globalThis.crypto && typeof globalThis.crypto.randomUUID === 'function') {
      return `page-${globalThis.crypto.randomUUID().replace(/-/g, '').slice(0, 20)}`;
    }
  } catch (_) { /* ignore */ }
  return `page-${Date.now().toString(36)}${Math.random().toString(36).slice(2, 10)}`;
}

function summarizeSnapshot(s) {
  return {
    connected: s.connected,
    portLabel: s.portLabel,
    firmwareVersion: s.firmwareVersion,
    status: s.status,
    latestFrame: s.latestFrame,
    stream: s.stream,
    diag: s.diag,
    capture: s.capture,
    recording: s.recording,
    permissions: s.permissions,
    vrefMv: s.vrefMv,
  };
}

export class BridgeClient {
  constructor({
    api, getSnapshot, onStatusChange, onAudit,
    baseUrl = 'http://127.0.0.1:18123',
    pageVersion = PAGE_VERSION,
  } = {}) {
    if (typeof getSnapshot !== 'function') throw new Error('BridgeClient 需要 getSnapshot()');
    this._api = api || {};
    this._getSnapshot = getSnapshot;
    this._onStatusChange = typeof onStatusChange === 'function' ? onStatusChange : () => {};
    this._onAudit = typeof onAudit === 'function' ? onAudit : () => {};
    this.pageVersion = pageVersion;
    this.baseUrl = baseUrl.replace(/\/+$/, '');
    this.clientId = makeClientId();

    this.connected = false;
    this.replaced = false;
    this._stopping = false;
    this._lastError = null;
    this._lastAiCommand = null;
    this._rateLimiter = new AiRateLimiter({ maxPerSec: 5, startIntervalMs: 5000 });

    this._helloTimer = null;
    this._stateTimer = null;
    this._logTimer = null;
    this._helloInFlight = false;
    this._polling = false;
    this._postingState = false;
    this._stateDirty = false;
    this._logQueue = [];
  }

  get status() {
    return {
      connected: this.connected,
      replaced: this.replaced,
      clientId: this.clientId,
      baseUrl: this.baseUrl,
      lastError: this._lastError,
      lastAiCommand: this._lastAiCommand,
    };
  }

  configure({ baseUrl } = {}) {
    const nextBase = baseUrl != null ? String(baseUrl).trim().replace(/\/+$/, '') : this.baseUrl;
    this.baseUrl = nextBase;
    // “保存并重连”：无论配置是否变化都重新 hello（被接管/断桥后按同一配置手动重连）
    this.reconnect();
  }

  _ensureTimers() {
    if (!this._stateTimer) {
      this._stateTimer = setInterval(() => { this.publishNow(); }, 200);
    }
    if (!this._logTimer) {
      this._logTimer = setInterval(() => { this._flushLogs(); }, 400);
    }
  }

  start() {
    this._stopping = false;
    this.replaced = false;
    this._ensureTimers();
    this._scheduleHello(0);
  }

  stop() {
    this._stopping = true;
    this.connected = false;
    if (this._helloTimer) { clearTimeout(this._helloTimer); this._helloTimer = null; }
    if (this._stateTimer) { clearInterval(this._stateTimer); this._stateTimer = null; }
    if (this._logTimer) { clearInterval(this._logTimer); this._logTimer = null; }
    this._polling = false;
    this._notify();
  }

  reconnect() {
    if (this._helloTimer) { clearTimeout(this._helloTimer); this._helloTimer = null; }
    this._stopping = false;
    this.connected = false;
    this.replaced = false;
    this._lastError = null;
    this._ensureTimers();
    this._notify();
    this._scheduleHello(0);
  }

  _notify() {
    try { this._onStatusChange(this.status); } catch (_) { /* ignore */ }
  }

  _emitAudit(source, text, ts = Date.now()) {
    // 由页面 onAudit 回调统一写入事件日志并经 pushLog 上报桥，避免重复
    try { this._onAudit({ ts, source, text }); } catch (_) { /* ignore */ }
  }

  pushLog(source, text, ts = Date.now()) {
    this._logQueue.push({
      ts: typeof ts === 'number' && Number.isFinite(ts) ? ts : Date.now(),
      source: String(source || 'SYS'),
      text: String(text == null ? '' : text),
    });
    while (this._logQueue.length > 500) this._logQueue.shift();
    if (this._logQueue.length >= 50) this._flushLogs();
  }

  _headers() {
    return {
      'Content-Type': 'application/json',
    };
  }

  _scheduleHello(delayMs = 1000) {
    if (this._stopping || this.replaced) return;
    if (this._helloTimer) clearTimeout(this._helloTimer);
    this._helloTimer = setTimeout(() => {
      this._helloTimer = null;
      this._hello();
    }, delayMs);
  }

  async _hello() {
    if (this._stopping || this.replaced || this._helloInFlight) return;
    if (!this.baseUrl) {
      this._lastError = '未配置桥地址';
      this.connected = false;
      this._notify();
      return;
    }
    this._helloInFlight = true;
    try {
      const res = await fetch(`${this.baseUrl}/api/hello`, {
        method: 'POST',
        headers: this._headers(),
        body: JSON.stringify({ clientId: this.clientId, pageVersion: this.pageVersion }),
      });
      if (!res.ok) throw new Error(`hello HTTP ${res.status}`);
      const j = await res.json();
      if (!j || !j.ok) throw new Error((j && j.message) || 'hello 失败');
      this.connected = true;
      this.replaced = false;
      this._lastError = null;
      this._notify();
      this.publishNow();
      this._flushLogs();
      this._pollLoop();
    } catch (err) {
      this.connected = false;
      const detail = err && err.message ? String(err.message) : String(err);
      const friendly = /Failed to fetch|NetworkError|Load failed|fetch failed/i.test(detail)
        ? '本地桥未启动或地址不可达'
        : detail;
      this._lastError = `无法连接本地桥（${this.baseUrl}）：${friendly}`;
      this._notify();
      this._scheduleHello(1500);
    } finally {
      this._helloInFlight = false;
    }
  }

  _handleAuthFailure(status, j) {
    if (status === 409 && j && j.error === 'REPLACED') {
      // 被新页面替换：停止轮询/上报，仅手动重连或刷新才重新 hello（避免两个页面来回抢占）
      this._onReplaced();
      return;
    }
    // 桥重启后旧 clientId 失效（NOT_ACTIVE）等：断开并重新 hello
    this.connected = false;
    this._lastError = (j && j.message) || `桥响应 ${status}`;
    this._notify();
    this._scheduleHello(1200);
  }

  _onReplaced() {
    this.replaced = true;
    this.connected = false;
    this._lastError = '已被其他页面接管，本页已停止轮询';
    this._polling = false;
    if (this._stateTimer) { clearInterval(this._stateTimer); this._stateTimer = null; }
    if (this._logTimer) { clearInterval(this._logTimer); this._logTimer = null; }
    if (this._helloTimer) { clearTimeout(this._helloTimer); this._helloTimer = null; }
    this._notify();
  }

  async _pollLoop() {
    if (this._polling) return;
    this._polling = true;
    try {
      while (!this._stopping && !this.replaced && this.connected) {
        let res;
        try {
          const url = `${this.baseUrl}/api/poll?clientId=${encodeURIComponent(this.clientId)}&timeoutMs=25000`;
          res = await fetch(url);
        } catch (err) {
          this.connected = false;
          this._lastError = `桥连接中断：${err && err.message ? err.message : err}`;
          this._notify();
          this._scheduleHello(1500);
          break;
        }
        if (res.status === 204) continue;
        if (res.status === 409) {
          const j = await res.json().catch(() => null);
          this._handleAuthFailure(res.status, j);
          break;
        }
        if (!res.ok) {
          this.connected = false;
          this._lastError = `poll HTTP ${res.status}`;
          this._notify();
          this._scheduleHello(1500);
          break;
        }
        const req = await res.json();
        await this._executeAndPost(req);
      }
    } finally {
      this._polling = false;
    }
  }

  async publishNow() {
    if (this._stopping || this.replaced || !this.connected) return;
    if (this._postingState) { this._stateDirty = true; return; }
    this._postingState = true;
    try {
      const snapshot = this._getSnapshot();
      const body = JSON.stringify({
        ...snapshot,
        clientId: this.clientId,
        bridge: { connected: true, pageVersion: this.pageVersion },
      });
      const res = await fetch(`${this.baseUrl}/api/state`, {
        method: 'POST',
        headers: this._headers(),
        body,
      });
      if (res.status === 409) {
        const j = await res.json().catch(() => null);
        this._handleAuthFailure(res.status, j);
      }
    } catch (err) {
      this.connected = false;
      this._lastError = `桥连接中断：${err && err.message ? err.message : err}`;
      this._notify();
      this._scheduleHello(1500);
    } finally {
      this._postingState = false;
      if (this._stateDirty && this.connected && !this._stopping && !this.replaced) {
        this._stateDirty = false;
        this.publishNow();
      }
    }
  }

  async _flushLogs() {
    if (this._stopping || this.replaced || !this.connected || this._logQueue.length === 0) return;
    const batch = this._logQueue.splice(0, 100);
    try {
      const res = await fetch(`${this.baseUrl}/api/logs`, {
        method: 'POST',
        headers: this._headers(),
        body: JSON.stringify({ clientId: this.clientId, entries: batch }),
      });
      if (res.status === 409) {
        const j = await res.json().catch(() => null);
        this._handleAuthFailure(res.status, j);
      }
    } catch (_) {
      // 断桥时保留日志（超出 500 条自动丢弃最旧）
      this._logQueue.unshift(...batch);
      while (this._logQueue.length > 500) this._logQueue.shift();
    }
  }

  /* 页面卸载前最后一次状态上报（keepalive），调用前应先 disarm */
  finalBeacon(snapshot) {
    this._stopping = true;
    if (this._helloTimer) { clearTimeout(this._helloTimer); this._helloTimer = null; }
    if (this._stateTimer) { clearInterval(this._stateTimer); this._stateTimer = null; }
    if (this._logTimer) { clearInterval(this._logTimer); this._logTimer = null; }
    if (!this.connected || !this.baseUrl) return;
    try {
      const body = JSON.stringify({
        ...snapshot,
        clientId: this.clientId,
        bridge: { connected: false, pageVersion: this.pageVersion },
      });
      fetch(`${this.baseUrl}/api/state`, {
        method: 'POST',
        headers: this._headers(),
        body,
        keepalive: true,
      }).catch(() => {});
    } catch (_) { /* ignore */ }
  }

  async _executeAndPost(req) {
    let result;
    try {
      result = await this._execute(req);
    } catch (e) {
      result = { ok: false, error: 'DENIED', message: `页面执行异常：${e && e.message ? e.message : e}` };
    }
    const body = {
      id: req.id,
      clientId: this.clientId,
      ok: result.ok === true,
      ts: Date.now(),
    };
    if (result.data !== undefined) body.data = result.data;
    if (result.error !== undefined) body.error = result.error;
    if (result.message !== undefined) body.message = result.message;
    if (result.lines !== undefined) body.lines = result.lines;
    if (result.elapsedMs !== undefined) body.elapsedMs = result.elapsedMs;
    if (result.userOverride === true) body.userOverride = true;
    try {
      const res = await fetch(`${this.baseUrl}/api/result`, {
        method: 'POST',
        headers: this._headers(),
        body: JSON.stringify(body),
      });
      if (res.status === 409) {
        const j = await res.json().catch(() => null);
        this._handleAuthFailure(res.status, j);
      }
    } catch (_) {
      // 结果未送达：桥侧请求会按超时结束
    }
  }

  async _execute(req) {
    const type = req && req.type;
    const params = (req && req.params && typeof req.params === 'object') ? req.params : {};
    const snapshot = this._getSnapshot();
    const permissions = snapshot.permissions || {};
    const perms = {
      aiArmed: permissions.aiArmed === true,
      expiresAt: null,
      aiMaxVrefMv: permissions.aiMaxVrefMv ?? 5000,
    };

    switch (type) {
      case 'get_samples': {
        if (typeof this._api.getSamples !== 'function') return { ok: false, error: 'DENIED', message: '页面未实现样本读取' };
        return this._api.getSamples(params);
      }
      case 'send_command': {
        if (typeof params.command !== 'string') return { ok: false, error: 'INVALID_ARG', message: '缺少 command' };
        const timeoutMs = Number.isFinite(Number(params.timeoutMs)) ? Number(params.timeoutMs) : 2000;
        return this._runAiSerialCommand(params.command, timeoutMs, perms);
      }
      case 'stream_start': {
        const rate = params.rate === undefined ? 500 : params.rate;
        if (rate === 1000) return { ok: false, error: 'DENIED', message: 'stream 1000 属 P4 未验收档，不开放给 AI' };
        if (rate !== 500) return { ok: false, error: 'INVALID_ARG', message: 'rate 仅支持 500' };
        return this._runAiSerialCommand('stream 500', 2000, perms);
      }
      case 'stream_stop':
        return this._runAiSerialCommand('stream 0', 2000, perms);
      case 'capture_arm': {
        if (!['now', 'start', 'stop', 'fault'].includes(params.trigger)) {
          return { ok: false, error: 'INVALID_ARG', message: 'trigger 必须是 now/start/stop/fault' };
        }
        if (params.rate !== undefined && params.rate !== '20k') {
          return { ok: false, error: 'INVALID_ARG', message: 'rate 仅支持 "20k"' };
        }
        return this._runAiSerialCommand(`cap arm ${params.trigger} 20k`, 2000, perms);
      }
      case 'capture_abort':
        return this._runAiSerialCommand('cap abort', 2500, perms);
      case 'capture_status': {
        const v = validateAiCommand('cap status', perms, Date.now());
        if (!v.ok) return { ok: false, error: v.error, message: v.message };
        const rate = this._rateLimiter.checkAndRecord('cap status', Date.now());
        if (!rate.ok) return { ok: false, error: rate.error, message: rate.message };
        if (typeof this._api.captureStatus !== 'function') return { ok: false, error: 'DENIED', message: '页面未实现捕获状态查询' };
        return this._api.captureStatus();
      }
      case 'capture_dump': {
        const timeoutMs = Number.isFinite(Number(params.timeoutMs)) ? Number(params.timeoutMs) : 8000;
        const v = validateAiCommand('cap dump', perms, Date.now());
        if (!v.ok) return { ok: false, error: v.error, message: v.message };
        const rate = this._rateLimiter.checkAndRecord('cap dump', Date.now());
        if (!rate.ok) return { ok: false, error: rate.error, message: rate.message };
        if (typeof this._api.captureDump !== 'function') return { ok: false, error: 'DENIED', message: '页面未实现捕获上传' };
        return this._api.captureDump(timeoutMs);
      }
      case 'capture_get': {
        if (typeof this._api.captureGet !== 'function') return { ok: false, error: 'DENIED', message: '页面未实现捕获读取' };
        return this._api.captureGet(params);
      }
      case 'capture_summary': {
        if (typeof this._api.captureSummary !== 'function') return { ok: false, error: 'DENIED', message: '页面未实现捕获摘要' };
        return this._api.captureSummary();
      }
      case 'export_note': {
        if (typeof this._api.getExportNote !== 'function') return { ok: false, error: 'DENIED', message: '页面未实现导出说明' };
        return this._api.getExportNote();
      }
      case 'get_state':
        return { ok: true, data: snapshot };
      default:
        return { ok: false, error: 'INVALID_ARG', message: `未知请求类型：${type}` };
    }
  }

  async _runAiSerialCommand(command, timeoutMs, perms) {
    const v = validateAiCommand(command, perms, Date.now());
    if (!v.ok) {
      this._emitAudit('AI', `拒绝 ${command}：${v.error} ${v.message}`);
      return { ok: false, error: v.error, message: v.message, data: { command } };
    }
    const canonical = v.canonical || v.command;
    const rate = this._rateLimiter.checkAndRecord(canonical, Date.now());
    if (!rate.ok) {
      this._emitAudit('AI', `拒绝 ${canonical}：${rate.error} ${rate.message}`);
      return { ok: false, error: rate.error, message: rate.message, data: { command: canonical } };
    }
    const t = Math.max(100, Math.min(10000, Number(timeoutMs) || 2000));
    const res = await this._api.sendCommand(canonical, { origin: 'ai', timeoutMs: t });
    const s = this._getSnapshot();
    const data = {
      command: canonical,
      lines: res.lines || [],
      elapsedMs: res.elapsedMs || 0,
      userOverride: res.userOverride === true,
      state: summarizeSnapshot(s),
    };
    this._lastAiCommand = {
      command: canonical,
      ok: res.ok === true,
      result: res.ok ? 'OK' : (res.error || 'ERR'),
      at: Date.now(),
    };
    this._notify();
    if (res.ok) {
      return { ok: true, data, lines: data.lines, elapsedMs: data.elapsedMs, userOverride: data.userOverride };
    }
    return {
      ok: false,
      error: res.error || 'DENIED',
      message: res.message || '命令失败',
      data,
      lines: data.lines,
      elapsedMs: data.elapsedMs,
      ...(data.userOverride ? { userOverride: true } : {}),
    };
  }
}
