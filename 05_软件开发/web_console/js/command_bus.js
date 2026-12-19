/* 命令总线：用户 / AI / 系统共用一条串口命令队列（串口单一 writer 由 SerialLink 保证）。
 * - 每条命令登记来源、匹配器、超时；解析器收到的文本行按 FIFO 匹配待回复项；
 * - 用户 stop/reset 走优先通道立即写入，取消尚未发送的 AI 控制命令并记录 USER_OVERRIDE；
 * - 未匹配的文本行（1 Hz 状态行、CAP DONE、异步事件）不消费，仍由上层界面处理。 */

export const AI_COMMAND_MAX_LEN = 47; // 固件 s_line[48]，最多 47 字符

function nowMs() {
  return (typeof performance !== 'undefined' && performance.now) ? performance.now() : Date.now();
}

function elapsedSince(t0) {
  return Math.max(0, Math.round(nowMs() - t0));
}

/* 校验单行命令字符串：只允许可打印 ASCII（0x20..0x7E），不含 CR/LF，长度 <= 47 */
export function validateCommandString(raw) {
  if (typeof raw !== 'string') {
    return { ok: false, error: 'INVALID_ARG', message: 'command 必须是字符串' };
  }
  // 在 trim 之前检查 CR/LF，避免末尾 \r/\n 被 trim 吞掉而绕过
  if (raw.includes('\r') || raw.includes('\n')) {
    return { ok: false, error: 'DENIED', message: 'command 禁止包含换行' };
  }
  const cmd = raw.trim();
  if (!cmd) {
    return { ok: false, error: 'INVALID_ARG', message: 'command 不能为空' };
  }
  if (cmd.length > AI_COMMAND_MAX_LEN) {
    return { ok: false, error: 'INVALID_ARG', message: `command 超长（最多 ${AI_COMMAND_MAX_LEN} 字符）` };
  }
  for (let i = 0; i < cmd.length; i++) {
    const c = cmd.charCodeAt(i);
    if (c < 0x20 || c > 0x7E) {
      return { ok: false, error: 'DENIED', message: 'command 仅允许可打印 ASCII 字符' };
    }
  }
  return { ok: true, command: cmd };
}

/* 解析命令语法并分类：
 * kind = read（只读允许）/ control（需 armed）/ stop（始终允许）/ denied（AI 禁止，含 cal、stream 1000、未知命令）
 * 对用户手输命令，denied 仅表示不属于 AI 白名单，用户仍可直接发送。 */
export function classifyCommand(raw) {
  const v = validateCommandString(raw);
  if (!v.ok) return { ok: false, error: v.error, message: v.message };
  const cmd = v.command;

  if (cmd === 'help' || cmd === 'stat' || cmd === 'raw' || cmd === 'diag' || cmd === 'cap status') {
    return { ok: true, cmd, canonical: cmd, kind: 'read' };
  }
  if (cmd === 'stop') {
    return { ok: true, cmd, canonical: 'stop', kind: 'stop' };
  }
  if (cmd === 'start' || cmd === 'reset' || cmd === 'cap dump' || cmd === 'cap abort') {
    return { ok: true, cmd, canonical: cmd, kind: 'control' };
  }
  if (cmd === 'stream 0' || cmd === 'stream 500') {
    return { ok: true, cmd, canonical: cmd, kind: 'control', streamRate: cmd === 'stream 0' ? 0 : 500 };
  }
  if (cmd === 'stream 1000') {
    return { ok: true, cmd, canonical: cmd, kind: 'denied', reason: 'STREAM_1000_CLOSED' };
  }
  const setM = cmd.match(/^set (\d+)$/);
  if (setM) {
    const setMv = parseInt(setM[1], 10);
    return {
      ok: true, cmd, canonical: `set ${setMv}`, kind: 'control', setMv,
      rangeError: setMv > 65535,
    };
  }
  const armM = cmd.match(/^cap arm (now|start|stop|fault)( 20k)?$/);
  if (armM) {
    return {
      ok: true, cmd, canonical: `cap arm ${armM[1]} 20k`, kind: 'control',
      trigger: armM[1], rate: '20k',
    };
  }
  if (cmd === 'cal' || cmd.startsWith('cal ')) {
    return { ok: true, cmd, canonical: cmd, kind: 'denied', reason: 'CAL_FORBIDDEN' };
  }
  return { ok: true, cmd, canonical: cmd, kind: 'denied', reason: 'NOT_WHITELISTED' };
}

/* AI 控制策略校验（MCP 服务端第一道 + 页面端最终执行点共用同一套规则）：
 * - 默认只读；stop 任意状态允许；控制命令需 aiArmed（不限时，不按 expiresAt 判过期）；
 * - cal 永远 DENIED；stream 1000 不开放；set 钳位目标不得超过 aiMaxVrefMv。 */
export function validateAiCommand(raw, permissions, now = Date.now()) {
  const info = classifyCommand(raw);
  if (!info.ok) return { ok: false, error: info.error, message: info.message };
  if (info.kind === 'denied') {
    if (info.reason === 'CAL_FORBIDDEN') {
      return { ok: false, error: 'DENIED', message: 'cal 校准/Flash 命令对 AI 永远禁止' };
    }
    if (info.reason === 'STREAM_1000_CLOSED') {
      return { ok: false, error: 'DENIED', message: 'stream 1000 属 P4 未验收档，不开放给 AI' };
    }
    return { ok: false, error: 'DENIED', message: `命令不在白名单内：${info.cmd}` };
  }
  if (info.kind === 'read' || info.kind === 'stop') {
    return { ok: true, command: info.cmd, canonical: info.canonical, kind: info.kind, info };
  }
  const perms = permissions || {};
  const armed = perms.aiArmed === true;
  if (!armed) {
    return { ok: false, error: 'NOT_ARMED', message: 'AI 控制未授权（需工作人员在 Web 页面开启“允许 AI 控制”）' };
  }
  if (info.setMv != null) {
    if (info.rangeError) {
      return { ok: false, error: 'INVALID_ARG', message: 'set 目标超出 0..65535 mV' };
    }
    const maxVref = typeof perms.aiMaxVrefMv === 'number' ? perms.aiMaxVrefMv : 5000;
    const clamped = Math.min(5000, Math.max(3300, info.setMv));
    if (clamped > maxVref) {
      return {
        ok: false, error: 'DENIED',
        message: `set 目标钳位后 ${clamped} mV 超过页面允许的 aiMaxVrefMv=${maxVref} mV`,
      };
    }
  }
  return { ok: true, command: info.cmd, canonical: info.canonical, kind: info.kind, info };
}

/* AI 侧速率限制：最多 5 条/s，连续 start 间隔 >= 5 s（服务端与页面端各持有一个实例） */
export class AiRateLimiter {
  constructor({ maxPerSec = 5, startIntervalMs = 5000 } = {}) {
    this.maxPerSec = maxPerSec;
    this.startIntervalMs = startIntervalMs;
    this.timestamps = [];
    this.lastStartAt = -Infinity;
  }

  reset() {
    this.timestamps = [];
    this.lastStartAt = -Infinity;
  }

  checkAndRecord(command, now = Date.now()) {
    this.timestamps = this.timestamps.filter((t) => (now - t) < 1000);
    if (this.timestamps.length >= this.maxPerSec) {
      return { ok: false, error: 'BUSY', message: `AI 命令速率超限（最多 ${this.maxPerSec} 条/s）` };
    }
    const cmd = String(command || '').trim();
    if (cmd === 'start' && (now - this.lastStartAt) < this.startIntervalMs) {
      const waitMs = Math.max(0, this.startIntervalMs - (now - this.lastStartAt));
      return { ok: false, error: 'BUSY', message: `连续 start 间隔须 ≥ ${this.startIntervalMs / 1000} s（还需 ${Math.ceil(waitMs)} ms）` };
    }
    this.timestamps.push(now);
    if (cmd === 'start') this.lastStartAt = now;
    return { ok: true };
  }
}

export function mapFirmwareError(line) {
  const s = String(line || '').trim();
  if (/^ERR: (CAP BUSY|CAP IDLE|STOP FIRST|STREAM ON)\b/.test(s)) return 'BUSY';
  if (/^ERR: (SYNTAX|RANGE)\b/.test(s)) return 'INVALID_ARG';
  return 'DENIED';
}

/* 根据命令构造回复匹配器。返回 (line, entry) => null | { done: boolean, error?: {...} } */
function buildMatcher(entry) {
  const cmd = entry.cmd;
  const isErr = (line) => line === 'ERR' || line.startsWith('ERR ') || line.startsWith('ERR:');

  if (cmd === 'stat') {
    // 只匹配不带 mV/mA 单位的 stat 回复，避免误匹配 1 Hz 自动状态行
    return (line) => {
      if (line.startsWith('STATE=') && !line.includes('mV') && !line.includes('mA')) return { done: true };
      return null;
    };
  }
  if (cmd === 'raw') {
    return (line) => {
      if (line.startsWith('RAW ')) return { done: true };
      if (isErr(line)) return { done: true, error: true };
      return null;
    };
  }
  if (cmd === 'diag') {
    return (line) => {
      if (line.startsWith('DIAG ')) return { done: true };
      if (isErr(line)) return { done: true, error: true };
      return null;
    };
  }
  if (cmd === 'help') {
    return (line) => {
      if (line.startsWith('help|')) return { done: true };
      if (isErr(line)) return { done: true, error: true };
      return null;
    };
  }
  if (cmd === 'cap status') {
    return (line) => {
      if (line === 'CAP IDLE' || line === 'CAP ARMED' || line.startsWith('CAP DONE ')) return { done: true };
      if (isErr(line)) return { done: true, error: true };
      return null;
    };
  }
  if (cmd === 'cap dump') {
    return (line) => {
      if (isErr(line)) return { done: true, error: true };
      if (line.startsWith('CAP BEGIN ')) {
        entry.capBeginLine = line;
        return { done: false };
      }
      if (line === 'CAP END') return { done: true };
      return null; // 忽略先行到达的 CAP DONE / 状态行等异步文本
    };
  }
  if (cmd === 'stream 0' || cmd === 'stream 500' || cmd === 'stream 1000') {
    const expect = `OK STREAM ${cmd.slice(7)}`;
    return (line) => {
      if (line === expect) return { done: true };
      if (isErr(line)) return { done: true, error: true };
      return null;
    };
  }
  if (cmd.startsWith('cap arm ')) {
    return (line) => {
      if (line === 'OK CAP ARM') return { done: true };
      if (isErr(line)) return { done: true, error: true };
      return null;
    };
  }
  if (cmd.startsWith('set ')) {
    return (line) => {
      if (/^OK \d+$/.test(line)) return { done: true };
      if (isErr(line)) return { done: true, error: true };
      return null;
    };
  }
  if (cmd.startsWith('cal i ') || cmd.startsWith('cal v ')) {
    return (line) => {
      if (line.startsWith('OK VG=')) return { done: true };
      if (isErr(line)) return { done: true, error: true };
      return null;
    };
  }
  if (cmd === 'start' || cmd === 'stop' || cmd === 'reset' || cmd === 'cap abort' ||
      cmd === 'cal save' || cmd === 'cal reset') {
    return (line) => {
      if (line === 'OK' || line === 'OK FLASH') return { done: true };
      if (isErr(line)) return { done: true, error: true };
      return null;
    };
  }
  // 其他用户手输命令：按固件通用 OK/ERR 前缀匹配
  return (line) => {
    if (line === 'OK' || line.startsWith('OK ') || line === 'OK FLASH' || line.startsWith('OK VG=')) {
      return { done: true };
    }
    if (isErr(line)) return { done: true, error: true };
    return null;
  };
}

export class CommandBus {
  constructor({ sendText, onAudit, onEvent, defaultTimeoutMs = 2000, getUploading } = {}) {
    if (typeof sendText !== 'function') throw new Error('CommandBus 需要 sendText(cmd)');
    this._sendText = sendText;
    this._onAudit = typeof onAudit === 'function' ? onAudit : () => {};
    this._onEvent = typeof onEvent === 'function' ? onEvent : () => {};
    this._defaultTimeoutMs = defaultTimeoutMs;
    this._getUploading = typeof getUploading === 'function' ? getUploading : () => false;
    this._queue = [];
    this._inflight = [];
    this._nextId = 1;
    this._lastUserOverrideAt = 0;
  }

  get pendingCount() {
    return this._queue.length;
  }

  get inflightCount() {
    return this._inflight.length;
  }

  send(rawCommand, opts = {}) {
    const origin = opts.origin || 'user';
    const v = validateCommandString(rawCommand);
    if (!v.ok) {
      const result = {
        ok: false, error: v.error, message: v.message, command: String(rawCommand ?? ''),
        origin, lines: [], elapsedMs: 0, userOverride: false,
      };
      this._emitAudit({ phase: 'done', ...result });
      return Promise.resolve(result);
    }
    const command = v.command;
    const info = classifyCommand(command);
    let timeoutMs = opts.timeoutMs;
    if (timeoutMs == null) {
      timeoutMs = this._getUploading() ? 3000 : this._defaultTimeoutMs;
    }
    timeoutMs = Math.max(100, Math.min(30000, Number(timeoutMs) || this._defaultTimeoutMs));
    // 上传期间或 cap dump 期间固件串口忙：命令超时至少 3 s，避免误超时（上限仍 30000）
    if (this._getUploading() || command === 'cap dump') {
      timeoutMs = Math.max(timeoutMs, 3000);
    }

    const entry = {
      id: this._nextId++,
      origin,
      command,
      cmd: command,
      canonical: info.ok ? info.canonical : command,
      kind: info.ok ? info.kind : 'other',
      safety: origin === 'user' && (command === 'stop' || command === 'reset'),
      priority: opts.priority === true ||
        (origin === 'user' && (command === 'stop' || command === 'reset') && opts.priority !== false) ||
        (origin === 'user' && command === 'cap abort' && this._getUploading() === true),
      timeoutMs,
      state: 'queued',
      lines: [],
      createdAt: nowMs(),
      writtenAt: null,
      timer: null,
      resolve: null,
      userOverride: false,
      capBeginLine: null,
    };
    entry.matcher = buildMatcher(entry);

    const promise = new Promise((resolve) => { entry.resolve = resolve; });
    this._emitAudit({
      phase: 'send', ok: true, origin, command, elapsedMs: 0,
      lines: [], userOverride: false,
    });

    if (entry.priority) {
      // 先写优先命令再取消排队中的 AI 控制命令，避免取消动作的 _pump 抢先写入普通排队命令
      this._writeEntry(entry);
      if (entry.safety) this._markUserSafetyOverride(entry);
    } else {
      this._queue.push(entry);
      this._pump();
    }
    return promise;
  }

  _markUserSafetyOverride(entry) {
    this._lastUserOverrideAt = nowMs();
    for (const e of this._inflight) {
      if (e.origin === 'ai' && e.state === 'written' && !e.userOverride) {
        e.userOverride = true;
        this._onEvent('USER_OVERRIDE', { id: e.id, command: e.command, by: entry.command });
      }
    }
    // 取消尚未写入串口的 AI 控制命令（已在串口队列中的保持 FIFO，由固件依次执行）
    this.cancelPendingAI('NOT_ARMED', `用户执行 ${entry.command}，已撤销 AI 控制授权`);
  }

  cancelPendingAI(errorCode = 'NOT_ARMED', message = 'AI 控制授权已关闭') {
    const canceled = [];
    const remain = [];
    for (const e of this._queue) {
      if (e.origin === 'ai' && e.kind === 'control') canceled.push(e);
      else remain.push(e);
    }
    this._queue = remain;
    for (const e of canceled) {
      this._finish(e, {
        ok: false, error: errorCode, message,
        lines: [], userOverride: false,
      });
    }
    return canceled.length;
  }

  _pump() {
    if (this._inflight.length > 0) return;
    while (this._queue.length > 0 && this._inflight.length === 0) {
      const entry = this._queue.shift();
      this._writeEntry(entry);
    }
  }

  _writeEntry(entry) {
    if (entry.state === 'done') return;
    entry.state = 'written';
    entry.writtenAt = nowMs();
    this._inflight.push(entry);
    entry.timer = setTimeout(() => this._onTimeout(entry), entry.timeoutMs);
    // 同步调用 sendText 保证写入顺序与队列顺序一致（SerialLink 内部再串行）
    let writePromise;
    try {
      writePromise = Promise.resolve(this._sendText(entry.command));
    } catch (err) {
      writePromise = Promise.reject(err);
    }
    writePromise.catch((err) => {
      const msg = err && err.message ? err.message : String(err);
      if (entry.state === 'done') return;
      this._finish(entry, {
        ok: false, error: 'DISCONNECTED', message: `串口写入失败：${msg}`,
        lines: entry.lines.slice(), userOverride: entry.userOverride,
      });
    });
  }

  _onTimeout(entry) {
    if (entry.state === 'done') return;
    this._finish(entry, {
      ok: false, error: 'TIMEOUT',
      message: `等待固件回复超时（${entry.timeoutMs} ms，可能 TEXTDROP 丢弃了回复）`,
      lines: entry.lines.slice(), userOverride: entry.userOverride,
    });
  }

  _removeInflight(entry) {
    const idx = this._inflight.indexOf(entry);
    if (idx >= 0) this._inflight.splice(idx, 1);
  }

  _finish(entry, outcome) {
    if (entry.state === 'done') return;
    entry.state = 'done';
    if (entry.timer !== null) {
      clearTimeout(entry.timer);
      entry.timer = null;
    }
    this._removeInflight(entry);
    const qIdx = this._queue.indexOf(entry);
    if (qIdx >= 0) this._queue.splice(qIdx, 1);
    const result = {
      ok: !!outcome.ok,
      command: entry.command,
      origin: entry.origin,
      lines: outcome.lines || entry.lines.slice(),
      elapsedMs: elapsedSince(entry.createdAt),
      userOverride: !!entry.userOverride,
      ...(outcome.ok ? {} : { error: outcome.error || 'DENIED', message: outcome.message || '命令失败' }),
    };
    if (outcome.fwLine) result.fwLine = outcome.fwLine;
    this._emitAudit({ phase: 'done', ...result });
    entry.resolve(result);
    this._pump();
  }

  _emitAudit(record) {
    try {
      this._onAudit({ ts: Date.now(), ...record });
    } catch (_) { /* 审计回调不得影响命令链路 */ }
  }

  /* 供页面解析器每收到一行文本时调用；返回 true 表示该行被某条待回复命令消费 */
  handleLine(line) {
    if (typeof line !== 'string' || !line) return false;
    for (let i = 0; i < this._inflight.length; i++) {
      const entry = this._inflight[i];
      if (entry.state !== 'written') continue;
      const m = entry.matcher(line, entry);
      if (!m) continue;
      entry.lines.push(line);
      if (m.done) {
        if (m.error) {
          this._finish(entry, {
            ok: false,
            error: mapFirmwareError(line),
            message: `固件返回 ${line}`,
            fwLine: line,
            lines: entry.lines.slice(),
            userOverride: entry.userOverride,
          });
        } else {
          this._finish(entry, { ok: true, lines: entry.lines.slice(), userOverride: entry.userOverride });
        }
      }
      return true;
    }
    return false;
  }

  /* 串口断开/页面卸载：终止队列中所有未完成命令 */
  abortAll(errorCode = 'DISCONNECTED', message = '串口已断开') {
    const all = [...this._queue, ...this._inflight];
    this._queue = [];
    for (const e of all) {
      this._finish(e, {
        ok: false, error: errorCode, message,
        lines: e.lines.slice(), userOverride: e.userOverride,
      });
    }
  }
}
