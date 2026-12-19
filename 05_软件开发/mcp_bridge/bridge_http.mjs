/* 本地 HTTP 桥（仅绑定 127.0.0.1）：
 * - 访问控制（已取消 token 校验）：仅 loopback + Origin 白名单（http://localhost:* / http://127.0.0.1:*）；
 *   跨源预检 OPTIONS 对白名单 Origin 原样回显 CORS 头，绝不返回 Access-Control-Allow-Origin: *；
 * - 单活动页面：hello 注册/替换，poll 长轮询取请求，result 回结果，state 状态快照，logs 审计日志；
 * - 请求队列：单条在途，其余排队，超时清理并允许后续调用；页面丢失返回 NO_PAGE。 */

import http from 'node:http';
import { classifyCommand } from './policy.mjs';

export const BRIDGE_VERSION = '1.0.0';
export const DEFAULT_BRIDGE_PORT = 18123;
const MAX_BODY_BYTES = 1024 * 1024;
const PAGE_STALE_MS = 5000;       // 页面无任何 poll/state/result/logs 心跳超过此值视为丢失
const ARMED_STATE_FRESH_MS = 1000; // armed 状态新鲜度要求
const LOG_RING_MAX = 500;
const ALLOWED_ORIGIN_RE = /^http:\/\/(localhost|127\.0\.0\.1)(:\d+)?$/;

export function isAllowedOrigin(origin) {
  return typeof origin === 'string' && ALLOWED_ORIGIN_RE.test(origin);
}

function requestRequiresArmed(req) {
  if (req.type === 'send_command') {
    const info = classifyCommand(req.params && req.params.command);
    return info.ok && info.kind === 'control';
  }
  return req.type === 'stream_start' || req.type === 'stream_stop' ||
    req.type === 'capture_arm' || req.type === 'capture_dump' || req.type === 'capture_abort';
}

export class Bridge {
  constructor({ port = DEFAULT_BRIDGE_PORT, host = '127.0.0.1', log = () => {} } = {}) {
    this.port = port;
    this.host = host;
    this._log = typeof log === 'function' ? log : () => {};
    this.server = null;
    this._startedAt = Date.now();

    this.activeClientId = null;
    this.pageVersion = null;
    this.pageConnectedAt = 0;
    this.pageLastSeenAt = 0;
    this._waiters = [];
    this._queue = [];
    this._inflight = null;
    this._nextReqId = 1;
    this._replacedClientIds = new Set(); // 被新页面接管的旧 clientId（有界，保留最近 32 个）

    this.lastState = null;
    this.lastStateAt = 0;
    this.logs = [];
  }

  /* ---------------- 生命周期 ---------------- */

  start() {
    if (this.server) return Promise.resolve({ host: this.host, port: this.port });
    return new Promise((resolve, reject) => {
      const server = http.createServer((req, res) => {
        this._handleHttp(req, res).catch((err) => {
          this._log(`HTTP 处理异常: ${err && err.message ? err.message : err}`);
          try {
            if (!res.headersSent) this._sendJson(res, 500, { ok: false, error: 'INTERNAL', message: 'bridge internal error' });
            else res.end();
          } catch (_) { /* ignore */ }
        });
      });
      server.on('error', (err) => {
        this.server = null;
        reject(err);
      });
      server.listen(this.port, this.host, () => {
        this.server = server;
        const addr = server.address();
        if (addr && typeof addr === 'object') this.port = addr.port;
        resolve({ host: this.host, port: this.port });
      });
    });
  }

  stop() {
    return new Promise((resolve) => {
      // 结束所有等待与在途请求
      for (const w of this._waiters.splice(0)) {
        this._respondWaiter(w, 204, null);
      }
      const all = [...this._queue, ...(this._inflight ? [this._inflight] : [])];
      this._queue = [];
      this._inflight = null;
      for (const req of all) {
        if (req.done) continue;
        req.done = true;
        clearTimeout(req.timer);
        req.resolve({ ok: false, error: 'NO_PAGE', message: '本地桥已停止' });
      }
      if (!this.server) { resolve(); return; }
      const srv = this.server;
      this.server = null;
      srv.close(() => resolve());
      // Node 18+ closeAllConnections 加速长连接关闭
      if (typeof srv.closeAllConnections === 'function') {
        try { srv.closeAllConnections(); } catch (_) { /* ignore */ }
      }
    });
  }

  /* ---------------- 页面侧协议状态 ---------------- */

  isPageConnected(now = Date.now()) {
    return !!this.activeClientId && (now - this.pageLastSeenAt) <= PAGE_STALE_MS;
  }

  getStateAgeMs(now = Date.now()) {
    return this.lastState ? Math.max(0, now - this.lastStateAt) : null;
  }

  isArmedNow(now = Date.now()) {
    if (!this.lastState || !this.lastState.permissions) return false;
    if ((now - this.lastStateAt) > ARMED_STATE_FRESH_MS) return false;
    const p = this.lastState.permissions;
    if (p.aiArmed !== true) return false;
    // 限时授权已取消：只认 aiArmed === true，忽略 expiresAt（兼容字段恒 null）
    return true;
  }

  getPermissions(now = Date.now()) {
    if (!this.lastState || !this.lastState.permissions) return null;
    const p = this.lastState.permissions;
    return {
      aiArmed: this.isArmedNow(now),
      rawArmed: p.aiArmed === true,
      expiresAt: null,
      aiMaxVrefMv: typeof p.aiMaxVrefMv === 'number' ? p.aiMaxVrefMv : 5000,
      stateFresh: (now - this.lastStateAt) <= ARMED_STATE_FRESH_MS,
    };
  }

  getStatus() {
    const now = Date.now();
    return {
      ok: true,
      version: BRIDGE_VERSION,
      port: this.port,
      host: this.host,
      pageConnected: this.isPageConnected(now),
      pageVersion: this.pageVersion,
      clientKnown: !!this.activeClientId,
      aiArmed: this.isArmedNow(now),
      permissions: this.getPermissions(now),
      stateAgeMs: this.getStateAgeMs(now),
      queueLength: this._queue.length,
      inflight: this._inflight ? { id: this._inflight.id, type: this._inflight.type } : null,
      uptimeMs: now - this._startedAt,
    };
  }

  addLog(source, text, ts = Date.now()) {
    const entry = {
      ts: typeof ts === 'number' && Number.isFinite(ts) ? ts : Date.now(),
      source: String(source || 'SYS').slice(0, 16),
      text: String(text == null ? '' : text).slice(0, 2000),
    };
    this.logs.push(entry);
    while (this.logs.length > LOG_RING_MAX) this.logs.shift();
    return entry;
  }

  getLogs({ limit = 50, kind = null } = {}) {
    let list = this.logs;
    if (kind != null && kind !== '') {
      const k = String(kind).toLowerCase();
      list = list.filter((e) => e.source.toLowerCase() === k);
    }
    const n = Math.max(1, Math.min(200, Number.isFinite(Number(limit)) ? Math.round(Number(limit)) : 50));
    return list.slice(-n);
  }

  /* ---------------- MCP 侧请求入口 ---------------- */

  enqueueRequest(type, params = {}, timeoutMs = 5000) {
    if (!this.isPageConnected()) {
      return Promise.resolve({ ok: false, error: 'NO_PAGE', message: 'Web 页面未连接本地桥（请确认页面已打开并点击“保存并重连”）' });
    }
    const id = `r${this._nextReqId++}`;
    const timeout = Math.max(100, Math.min(30000, Number(timeoutMs) || 5000));
    return new Promise((resolve) => {
      const req = {
        id, type, params: params || {}, timeoutMs: timeout,
        createdAt: Date.now(), deadline: Date.now() + timeout,
        deliveredAt: null, done: false, timer: null, resolve,
      };
      req.timer = setTimeout(() => this._timeoutRequest(req), timeout);
      this._queue.push(req);
      this._pump();
    });
  }

  _timeoutRequest(req) {
    if (req.done) return;
    req.done = true;
    clearTimeout(req.timer);
    if (this._inflight === req) this._inflight = null;
    const qi = this._queue.indexOf(req);
    if (qi >= 0) this._queue.splice(qi, 1);
    this.addLog('SYS', `请求超时 ${req.type} id=${req.id}（${req.timeoutMs} ms）`);
    req.resolve({ ok: false, error: 'TIMEOUT', message: `页面执行超时（${req.timeoutMs} ms）`, requestId: req.id });
    this._pump();
  }

  _pump() {
    if (this._inflight || this._queue.length === 0 || !this.activeClientId) return;
    const wi = this._waiters.findIndex((w) => !w.done && w.clientId === this.activeClientId);
    if (wi < 0) return;
    const waiter = this._waiters.splice(wi, 1)[0];
    const req = this._queue.shift();
    this._inflight = req;
    req.deliveredAt = Date.now();
    this._respondWaiter(waiter, 200, {
      id: req.id,
      type: req.type,
      params: req.params,
      remainingMs: Math.max(0, req.deadline - Date.now()),
    });
  }

  _rejectQueuedArmedRequests(reasonMessage) {
    const keep = [];
    const killed = [];
    for (const req of this._queue) {
      if (requestRequiresArmed(req)) killed.push(req);
      else keep.push(req);
    }
    this._queue = keep;
    for (const req of killed) {
      if (req.done) continue;
      req.done = true;
      clearTimeout(req.timer);
      this.addLog('SYS', `授权关闭，取消排队请求 ${req.type} id=${req.id}`);
      req.resolve({ ok: false, error: 'NOT_ARMED', message: reasonMessage, requestId: req.id });
    }
  }

  /* ---------------- HTTP ---------------- */

  _corsHeaders(origin) {
    if (!isAllowedOrigin(origin)) return {};
    return {
      'Access-Control-Allow-Origin': origin,
      'Vary': 'Origin',
      'Access-Control-Allow-Headers': 'Content-Type',
      'Access-Control-Allow-Methods': 'GET, POST, OPTIONS',
      'Access-Control-Max-Age': '600',
    };
  }

  _sendJson(res, status, obj, origin = null) {
    const body = JSON.stringify(obj);
    const headers = {
      'Content-Type': 'application/json; charset=utf-8',
      'Cache-Control': 'no-store',
      'Content-Length': Buffer.byteLength(body),
      ...(origin ? this._corsHeaders(origin) : {}),
    };
    res.writeHead(status, headers);
    res.end(body);
  }

  _respondWaiter(waiter, status, obj) {
    if (!waiter || waiter.done) return;
    waiter.done = true;
    if (waiter.timer) clearTimeout(waiter.timer);
    const idx = this._waiters.indexOf(waiter);
    if (idx >= 0) this._waiters.splice(idx, 1);
    try {
      if (status === 204 || obj == null) {
        res204(waiter.res, waiter.origin, this);
      } else {
        this._sendJson(waiter.res, status, obj, waiter.origin);
      }
    } catch (_) { /* 客户端已断开 */ }
  }

  _readBody(req) {
    return new Promise((resolve) => {
      const chunks = [];
      let size = 0;
      let settled = false;
      const done = (r) => { if (!settled) { settled = true; resolve(r); } };
      req.on('data', (chunk) => {
        size += chunk.length;
        if (size > MAX_BODY_BYTES) {
          done({ ok: false, status: 413, error: 'BODY_TOO_LARGE', message: '请求体过大' });
          try { req.destroy(); } catch (_) { /* ignore */ }
          return;
        }
        chunks.push(chunk);
      });
      req.on('end', () => {
        if (settled) return;
        if (size === 0) { done({ ok: true, value: {} }); return; }
        try {
          const text = Buffer.concat(chunks).toString('utf8');
          done({ ok: true, value: JSON.parse(text) });
        } catch (_) {
          done({ ok: false, status: 400, error: 'BAD_JSON', message: '请求体不是合法 JSON' });
        }
      });
      req.on('error', () => done({ ok: false, status: 400, error: 'BAD_REQUEST', message: '读取请求失败' }));
    });
  }

  async _handleHttp(req, res) {
    const url = new URL(req.url, `http://${this.host}:${this.port}`);
    const path = url.pathname;
    const origin = typeof req.headers.origin === 'string' ? req.headers.origin : null;

    // 跨源预检：不校验来源附加头，仅校验 Origin 并原样回显
    if (req.method === 'OPTIONS') {
      if (origin && !isAllowedOrigin(origin)) {
        res.writeHead(403, { 'Content-Type': 'text/plain; charset=utf-8' });
        res.end('origin forbidden');
        return;
      }
      const headers = {
        ...(origin ? this._corsHeaders(origin) : {}),
        'Allow': 'GET, POST, OPTIONS',
        'Content-Length': '0',
      };
      res.writeHead(204, headers);
      res.end();
      return;
    }

    if (origin && !isAllowedOrigin(origin)) {
      res.writeHead(403, { 'Content-Type': 'text/plain; charset=utf-8' });
      res.end('origin forbidden');
      return;
    }

    if (req.method === 'GET' && path === '/api/health') {
      this._sendJson(res, 200, this.getStatus(), origin);
      return;
    }

    if (req.method === 'GET' && path === '/api/poll') {
      this._handlePoll(req, res, url, origin);
      return;
    }

    if (req.method === 'POST' && path === '/api/hello') {
      const bodyRes = await this._readBody(req);
      if (!bodyRes.ok) { this._sendJson(res, bodyRes.status, { ok: false, error: bodyRes.error, message: bodyRes.message }, origin); return; }
      this._handleHello(res, bodyRes.value || {}, origin);
      return;
    }

    if (req.method === 'POST' && path === '/api/result') {
      const bodyRes = await this._readBody(req);
      if (!bodyRes.ok) { this._sendJson(res, bodyRes.status, { ok: false, error: bodyRes.error, message: bodyRes.message }, origin); return; }
      this._handleResult(res, bodyRes.value || {}, origin);
      return;
    }

    if (req.method === 'POST' && path === '/api/state') {
      const bodyRes = await this._readBody(req);
      if (!bodyRes.ok) { this._sendJson(res, bodyRes.status, { ok: false, error: bodyRes.error, message: bodyRes.message }, origin); return; }
      this._handleState(res, bodyRes.value || {}, origin);
      return;
    }

    if (req.method === 'POST' && path === '/api/logs') {
      const bodyRes = await this._readBody(req);
      if (!bodyRes.ok) { this._sendJson(res, bodyRes.status, { ok: false, error: bodyRes.error, message: bodyRes.message }, origin); return; }
      this._handleLogs(res, bodyRes.value || {}, origin);
      return;
    }

    if (path === '/api/health' || path === '/api/poll' || path === '/api/hello' ||
        path === '/api/result' || path === '/api/state' || path === '/api/logs') {
      this._sendJson(res, 405, { ok: false, error: 'METHOD_NOT_ALLOWED', message: '方法不允许' }, origin);
      return;
    }
    this._sendJson(res, 404, { ok: false, error: 'NOT_FOUND', message: '未知接口' }, origin);
  }

  _validClientId(clientId) {
    return typeof clientId === 'string' && clientId.length >= 4 && clientId.length <= 64 && /^[A-Za-z0-9_\-]+$/.test(clientId);
  }

  /* 非活动 clientId 的统一 409：被替换集合内 → REPLACED（旧页面必须停止轮询/上报）；
   * 其余（如桥重启后的旧 id）→ NOT_ACTIVE（断开并自动重 hello） */
  _notActiveResponse(clientId) {
    if (this._replacedClientIds.has(clientId)) {
      return { ok: false, error: 'REPLACED', message: '已被新页面接管，请停止轮询' };
    }
    return { ok: false, error: 'NOT_ACTIVE', message: '页面不是当前活动页面' };
  }

  _handleHello(res, body, origin) {
    const clientId = body.clientId;
    if (!this._validClientId(clientId)) {
      this._sendJson(res, 400, { ok: false, error: 'INVALID_ARG', message: 'clientId 非法' }, origin);
      return;
    }
    const now = Date.now();
    const oldClientId = this.activeClientId;
    const replaced = !!oldClientId && oldClientId !== clientId;
    if (replaced) {
      // 旧页面所有挂起长轮询返回 409 并要求其停止轮询/上报
      for (const w of [...this._waiters]) {
        if (w.clientId === oldClientId) this._respondWaiter(w, 409, { ok: false, error: 'REPLACED', message: '已被新页面接管，请停止轮询' });
      }
      // 旧页面尚未回结果的在途请求放回队首，等新页面 hello 后继续（保留原截止时间）
      if (this._inflight) {
        const req = this._inflight;
        this._inflight = null;
        if (!req.done) {
          req.deliveredAt = null;
          this._queue.unshift(req);
        }
      }
      // 记录被替换的 clientId（有界）：其后续任意接口请求统一 409 REPLACED；
      // 新页面自身先移出集合，允许手动重连后重新接管
      this._replacedClientIds.add(oldClientId);
      this._replacedClientIds.delete(clientId);
      while (this._replacedClientIds.size > 32) {
        const oldest = this._replacedClientIds.values().next().value;
        this._replacedClientIds.delete(oldest);
      }
      // 清空旧页面的状态快照，防止 armed=true 在桥侧残留最长 1 s
      this.lastState = null;
      this.lastStateAt = 0;
      // 取消排队中的 AI 控制请求（须在旧在途请求放回队列之后）
      this._rejectQueuedArmedRequests('页面已被新页面接管，授权状态以新页面为准');
    }
    this.activeClientId = clientId;
    this.pageVersion = typeof body.pageVersion === 'string' ? body.pageVersion.slice(0, 32) : null;
    this.pageConnectedAt = now;
    this.pageLastSeenAt = now;
    this.addLog('SYS', replaced ? `新页面接管（version=${this.pageVersion || '?'}）` : `页面已连接（version=${this.pageVersion || '?'}）`, now);
    this._sendJson(res, 200, { ok: true, bridgeVersion: BRIDGE_VERSION, clientId, replaced }, origin);
    this._pump();
  }

  _handlePoll(req, res, url, origin) {
    const clientId = url.searchParams.get('clientId');
    if (clientId !== this.activeClientId || !this._validClientId(clientId)) {
      this._sendJson(res, 409, this._notActiveResponse(clientId), origin);
      return;
    }
    const now = Date.now();
    this.pageLastSeenAt = now;
    const timeoutRaw = url.searchParams.get('timeoutMs');
    let timeoutMs = timeoutRaw == null ? 25000 : Number(timeoutRaw);
    if (!Number.isFinite(timeoutMs)) timeoutMs = 25000;
    timeoutMs = Math.max(0, Math.min(30000, Math.round(timeoutMs)));

    // 若已有可交付请求且无在途，立即返回
    if (!this._inflight && this._queue.length > 0) {
      const reqObj = this._queue.shift();
      this._inflight = reqObj;
      reqObj.deliveredAt = now;
      this._sendJson(res, 200, {
        id: reqObj.id, type: reqObj.type, params: reqObj.params,
        remainingMs: Math.max(0, reqObj.deadline - now),
      }, origin);
      return;
    }

    const waiter = { res, origin, clientId, done: false, timer: null };
    if (timeoutMs <= 0) {
      this._respondWaiter(waiter, 204, null);
      return;
    }
    waiter.timer = setTimeout(() => {
      this._respondWaiter(waiter, 204, null);
    }, timeoutMs);
    this._waiters.push(waiter);
    res.on('close', () => {
      // 客户端断开时清理等待项
      if (!waiter.done) {
        waiter.done = true;
        if (waiter.timer) clearTimeout(waiter.timer);
        const idx = this._waiters.indexOf(waiter);
        if (idx >= 0) this._waiters.splice(idx, 1);
      }
    });
  }

  _handleResult(res, body, origin) {
    const now = Date.now();
    if (body.clientId !== this.activeClientId) {
      this._sendJson(res, 409, this._notActiveResponse(body.clientId), origin);
      return;
    }
    this.pageLastSeenAt = now;
    const req = this._inflight;
    if (!req || req.id !== body.id) {
      this._sendJson(res, 404, { ok: false, error: 'UNKNOWN_REQUEST', message: '无匹配的在途请求' }, origin);
      return;
    }
    this._inflight = null;
    clearTimeout(req.timer);
    req.done = true;
    const payload = {
      ok: body.ok === true,
      requestId: req.id,
      data: body.data === undefined ? null : body.data,
      ...(body.error ? { error: String(body.error) } : {}),
      ...(body.message ? { message: String(body.message) } : {}),
      ...(Array.isArray(body.lines) ? { lines: body.lines.map(String) } : {}),
      ...(body.userOverride ? { userOverride: true } : {}),
      elapsedMs: (typeof body.elapsedMs === 'number' && Number.isFinite(body.elapsedMs))
        ? Math.round(body.elapsedMs) : Math.max(0, now - req.createdAt),
    };
    if (payload.ok && !payload.error) payload.error = undefined;
    if (payload.error === undefined) delete payload.error;
    this.addLog('SYS', `结果 ${req.type} id=${req.id} ${payload.ok ? 'OK' : (payload.error || 'ERR')} (${payload.elapsedMs} ms)`, now);
    this._sendJson(res, 200, { ok: true }, origin);
    req.resolve(payload);
    this._pump();
  }

  _handleState(res, body, origin) {
    const now = Date.now();
    if (body.clientId !== this.activeClientId) {
      this._sendJson(res, 409, this._notActiveResponse(body.clientId), origin);
      return;
    }
    this.pageLastSeenAt = now;
    this.lastState = body;
    this.lastStateAt = now;
    const armed = !!(body.permissions && body.permissions.aiArmed === true);
    if (!armed) {
      this._rejectQueuedArmedRequests('页面已关闭 AI 控制授权（或授权已被撤销）');
    }
    this._sendJson(res, 200, { ok: true, ts: now }, origin);
  }

  _handleLogs(res, body, origin) {
    const now = Date.now();
    if (body.clientId !== this.activeClientId) {
      this._sendJson(res, 409, this._notActiveResponse(body.clientId), origin);
      return;
    }
    this.pageLastSeenAt = now;
    const entries = Array.isArray(body.entries) ? body.entries.slice(0, 100) : [];
    for (const e of entries) {
      if (!e || typeof e !== 'object') continue;
      this.addLog(e.source || 'SYS', e.text, e.ts);
    }
    this._sendJson(res, 200, { ok: true, count: entries.length }, origin);
  }
}

function res204(res, origin, bridge) {
  if (res.headersSent || res.writableEnded) return;
  res.writeHead(204, {
    'Cache-Control': 'no-store',
    'Content-Length': '0',
    ...(origin ? bridge._corsHeaders(origin) : {}),
  });
  res.end();
}
