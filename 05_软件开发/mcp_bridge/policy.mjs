/* MCP 策略层：命令白名单、权限分类、参数校验、AI 速率限制。
 * 与页面端 web_console/js/command_bus.js 保持同一套规则（服务端第二道校验，页面端为最终执行点）。 */

export const AI_COMMAND_MAX_LEN = 47; // 固件 s_line[48]，最多 47 字符

export function validateCommandString(raw) {
  if (typeof raw !== 'string') {
    return { ok: false, error: 'INVALID_ARG', message: 'command 必须是字符串' };
  }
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
    return { ok: true, cmd, canonical: `set ${setMv}`, kind: 'control', setMv, rangeError: setMv > 65535 };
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
  // 限时授权已取消：只认 aiArmed === true，忽略 expiresAt 与 now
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
