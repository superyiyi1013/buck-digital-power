import { SerialLink } from './serial.js';
import { ProtocolParser } from './protocol.js';
import { LineChart, CHART_COLORS } from './chart.js';
import { formatNtc, ntcTempDeciC } from './ntc.js';
import { CommandBus } from './command_bus.js';
import { BridgeClient } from './bridge.js';

const $ = (id) => document.getElementById(id);

const STATE_TEXT = {
  DISABLED: '已停止',
  SOFT_START: '软启动',
  RUN: '运行中',
  FAULT_RETRY: '故障重试',
  FAULT_LOCKED: '故障锁存',
};
const FAULT_TEXT = {
  0: '无',
  1: '硬件过流',
  2: '软件过流 3.8 A',
  3: '过温',
  4: 'NTC 开路或短路',
  5: 'ADC 故障',
};
const AS_TEXT = {
  0: '0 自启动关闭',
  1: '1 等待',
  2: '2 已发起',
  3: '3 失败/已放弃',
};

const RING_CAP = 32768; // 覆盖 30 s @ 1000 Hz = 30000 点
const PAGE_VERSION = 'v4.0-mcp';
const RAW_INVALID = 0xFFFF; // 1000 Hz 紧凑帧无原始码时的环形缓冲哨兵
const DEFAULT_BRIDGE_URL = 'http://127.0.0.1:18123';

const state = {
  portList: [],
  connected: false,
  portLabel: null,
  lastStatusLine: '',
  lastStatusAt: 0,
  lastFrameAt: 0,
  lastVrefMv: null,
  lastVMv: null,
  firmwareVersion: null,
  streamMode: 0,
  waveView: 'live',
  waveWindowSec: 10,
  showV: true,
  showI: true,
  dirtyWave: false,
  drawFps: 0,
  lastUiUpdate: 0,
  lastFpsUpdate: performance.now(),
  lastWaveDrawTime: 0,
  framesDrawn: 0,
  recording: false,
  recStartedAt: 0,
  rec: { seq: [], time: [], v: [], i: [], d: [], vr: [], ir: [] },
  ring: {
    cap: RING_CAP,
    xs: new Float64Array(RING_CAP),
    v: new Float64Array(RING_CAP),
    i: new Float64Array(RING_CAP),
    duty: new Uint16Array(RING_CAP),
    vRaw: new Uint16Array(RING_CAP),
    iRaw: new Uint16Array(RING_CAP),
    seq: new Uint8Array(RING_CAP),
    head: 0,
    count: 0,
    sampleIndex: 0,
    rate: 500,
  },
  plotX: new Float64Array(RING_CAP),
  plotV: new Float64Array(RING_CAP),
  plotI: new Float64Array(RING_CAP),
  status: {
    state: null, fault: null, fc: null, retry: null, as: null, i0: null, iv: null,
    vg: null, ig: null, vMv: null, iMa: null, duty: null, ntcRaw: null,
  },
  latestFrame: null,
  captureState: 'IDLE',
  captureDone: null,
  capRawLine: 'CAP IDLE',
  permissions: { aiArmed: false, expiresAt: null, aiMaxVrefMv: 5000 },
  aiConfirmOpen: false,
  bridge: { connected: false, replaced: false, lastError: null, lastAiCommand: null },
  armTimer: null,
  cap: null,
  capAxis: 'time',
  diag: { txdrop: null, rxdrop: null, capdrop: null, tickloss: null, textdrop: null },
  diagReadAt: 0,
  uploading: false,
};

function logConsole(kind, text) {
  const box = $('consoleLog');
  if (!box) return;
  const div = document.createElement('div');
  div.className = `log-line log-${kind}`;
  div.textContent = text;
  box.appendChild(div);
  while (box.children.length > 400) box.removeChild(box.firstChild);
  box.scrollTop = box.scrollHeight;
}

/* 事件/审计日志：来源前缀 [USER]/[AI]/[SYS] + 时间戳；同时转发到桥日志环形缓冲（500 条） */
function logEvent(text, isErr = false, source = 'SYS') {
  const box = $('eventLog');
  const now = new Date();
  const t = now.toTimeString().slice(0, 8);
  const src = source || 'SYS';
  const line = `[${src}] ${text}`;
  if (box) {
    const div = document.createElement('div');
    div.className = `log-line${isErr ? ' log-err' : ''}`;
    div.dataset.src = src;
    div.textContent = `[${t}] ${line}`;
    const filter = $('eventFilter');
    if (filter && filter.value !== 'ALL' && filter.value !== src) div.hidden = true;
    box.appendChild(div);
    while (box.children.length > 120) box.removeChild(box.firstChild);
    box.scrollTop = box.scrollHeight;
  }
  if (bridgeClient) bridgeClient.pushLog(src, text);
}

function applyEventFilter() {
  const box = $('eventLog');
  const filter = $('eventFilter');
  if (!box || !filter) return;
  const want = filter.value;
  [...box.children].forEach((line) => {
    line.hidden = want !== 'ALL' && line.dataset.src !== want;
  });
}

/* 全局反馈通道：命令成功/失败、未连接、参数非法、导出为空都在主界面可见；抽屉日志仅作追溯 */
const TOAST_MS = { ok: 2200, info: 3200, warn: 6000, err: 9000 };
function notify(kind, title, detail = '') {
  const stack = $('toastStack');
  if (!stack) return;
  const el = document.createElement('div');
  el.className = `toast ${kind}`;
  el.setAttribute('role', kind === 'err' ? 'alert' : 'status');
  const body = document.createElement('div');
  body.className = 'toast-body';
  const t = document.createElement('div');
  t.className = 'toast-title';
  t.textContent = title;
  body.appendChild(t);
  if (detail) {
    const d = document.createElement('div');
    d.className = 'toast-detail';
    d.textContent = detail;
    body.appendChild(d);
  }
  const close = document.createElement('button');
  close.type = 'button';
  close.className = 'toast-close';
  close.textContent = '×';
  close.title = '关闭提示';
  close.setAttribute('aria-label', '关闭提示');
  close.addEventListener('click', () => el.remove());
  el.appendChild(body);
  el.appendChild(close);
  stack.appendChild(el);
  while (stack.children.length > 4) stack.removeChild(stack.firstChild);
  setTimeout(() => { if (el.isConnected) el.remove(); }, TOAST_MS[kind] || 4000);
}

function notifyCommandResult(res) {
  if (!res) return;
  if (res.ok) {
    notify('ok', `${res.command} · 已完成`, `${res.elapsedMs} ms`);
  } else {
    notify('err', `${res.command} · ${res.error || '失败'}`, res.message || '');
  }
}

function safeStorageGet(key) {
  try {
    return typeof localStorage !== 'undefined' ? localStorage.getItem(key) : null;
  } catch (_) { return null; }
}

function safeStorageSet(key, value) {
  try {
    if (typeof localStorage !== 'undefined') localStorage.setItem(key, value);
  } catch (_) { /* ignore */ }
}

const PILL_TONES = ['neutral', 'ok', 'warn', 'danger', 'orange'];
function setPill(el, tone) {
  if (!el) return;
  el.classList.add('pill');
  const active = PILL_TONES.includes(tone) ? tone : 'neutral';
  PILL_TONES.forEach((t) => el.classList.toggle(t, t === active));
}

/* 捕获状态：固件协议原文只作次要 mono 小字；中文主状态与按钮可用性由 applyUiState() 按状态派生 */
function setCapStatus(rawLine) {
  state.capRawLine = String(rawLine || '');
  const raw = $('capRaw');
  if (raw) {
    raw.textContent = state.capRawLine;
    raw.title = `固件协议原文：${state.capRawLine}`;
  }
  applyUiState();
}

/* 读数渲染：数字与单位分开，单位用小字号，避免 42px 的 "V" 抢视线 */
function setReadout(el, num, unit) {
  if (!el) return;
  if (num == null || num === '') { el.textContent = '--'; return; }
  const text = String(num);
  if (!Number.isFinite(Number(text))) { el.textContent = text; return; }
  el.textContent = '';
  const n = document.createElement('span');
  n.className = 'num';
  n.textContent = text;
  el.appendChild(n);
  if (unit) {
    const u = document.createElement('span');
    u.className = 'unit';
    u.textContent = unit;
    el.appendChild(u);
  }
}

/* 设定值与实际电压的关系（输入框下方一行） */
function updateSetEcho() {
  const el = $('setEcho');
  if (!el) return;
  if (state.lastVrefMv == null) { el.textContent = '设定 --'; el.title = ''; return; }
  const v = state.lastVMv;
  if (!Number.isFinite(v)) {
    el.textContent = `设定 ${state.lastVrefMv} mV`;
    el.title = `VREF=${state.lastVrefMv}`;
    return;
  }
  const d = Math.round(v - state.lastVrefMv);
  el.textContent = `设定 ${state.lastVrefMv} mV · 实际 ${v} mV（${d >= 0 ? '+' : ''}${d}）`;
  el.title = `VREF=${state.lastVrefMv} mV，V=${v} mV，Δ=${d} mV`;
}

const protocol = new ProtocolParser();
let commandBus = null;
let bridgeClient = null;
let wavePlaceholderKey = null;
let capPlaceholderKey = null;

function parseKeyValues(line) {
  const out = {};
  const re = /([A-Za-z0-9_]+)=([^\s]+)/g;
  let m;
  while ((m = re.exec(line)) !== null) out[m[1]] = m[2];
  return out;
}

function parseNum(v) {
  if (v === undefined || v === null) return null;
  const m = String(v).match(/^-?\d+/);
  return m ? parseInt(m[0], 10) : null;
}

function updateDashFromValues(vMv, iMa, duty, sourceText) {
  if (Number.isFinite(vMv)) {
    state.lastVMv = vMv;
    setReadout($('dashV'), (vMv / 1000).toFixed(3), 'V');
    $('dashV').title = `V=${vMv} mV`;
  }
  if (Number.isFinite(iMa)) {
    setReadout($('dashI'), (iMa / 1000).toFixed(3), 'A');
    $('dashI').title = `I=${iMa} mA`;
  }
  if (Number.isFinite(vMv) && Number.isFinite(iMa)) {
    const p = (vMv / 1000) * (iMa / 1000);
    setReadout($('dashP'), p.toFixed(2), 'W');
    $('dashP').title = 'Pout = V × I';
  }
  if (Number.isFinite(duty)) {
    const pct = Math.round((duty * 100) / 359);
    setReadout($('dashD'), pct.toFixed(1), '%');
    $('dashD').title = `D=${duty} CCR（百分比=round(D×100/359)）`;
  }
  if (sourceText) $('dashSource').textContent = sourceText;
  updateSetEcho();
}

function updateVrefUi() {
  if (state.lastVrefMv == null) {
    $('dashVref').textContent = '--';
    $('dashVref').title = '';
  } else {
    setReadout($('dashVref'), String(state.lastVrefMv), 'mV');
    $('dashVref').title = `VREF=${state.lastVrefMv}`;
  }
  updateSetEcho();
}

function handleStatusLine(line) {
  const kv = parseKeyValues(line);
  if (!('STATE' in kv)) return false;
  state.lastStatusLine = line;
  state.lastStatusAt = performance.now();
  $('stRaw').textContent = line;
  $('stRaw').title = line;

  const st = kv.STATE;
  const stateText = STATE_TEXT[st] || st;
  const fault = parseNum(kv.F);
  const faultCount = parseNum(kv.FC);
  const retry = parseNum(kv.R);
  const v = parseNum(kv.V);
  const i = parseNum(kv.I);
  const d = parseNum(kv.D);
  const ntc = parseNum(kv.NTC);
  const as = parseNum(kv.AS);
  const i0 = parseNum(kv.I0);
  const iv = parseNum(kv.IV);
  const vg = parseNum(kv.VG);
  const ig = parseNum(kv.IG);

  state.status = {
    state: st, fault, fc: faultCount, retry, as, i0, iv, vg, ig,
    vMv: v, iMa: i, duty: d, ntcRaw: ntc,
  };

  $('stState').textContent = stateText;
  $('stState').title = `STATE=${st}`;
  const hasFault = (fault != null && fault !== 0) || st === 'FAULT_RETRY' || st === 'FAULT_LOCKED';
  $('stState').classList.toggle('fault', hasFault);
  $('stFault').textContent = fault == null ? '--' : `${FAULT_TEXT[fault] || '未知'} (${fault})`;
  $('stFault').title = fault == null ? '' : `F=${fault}`;
  $('stFault').classList.toggle('fault', hasFault);
  const kpiState = $('kpiState');
  if (kpiState) {
    kpiState.textContent = stateText;
    kpiState.title = `设备运行态 STATE=${st}`;
    setPill(kpiState, hasFault ? 'danger' : (st === 'RUN' ? 'ok' : (st === 'SOFT_START' ? 'warn' : 'neutral')));
  }
  const faultBanner = $('faultBanner');
  if (faultBanner) {
    const bannerText = $('faultBannerText');
    if (hasFault) {
      const faultLabel = (fault != null && fault !== 0)
        ? `${FAULT_TEXT[fault] || '未知'} (${fault})`
        : stateText;
      if (bannerText) bannerText.textContent = `故障：${faultLabel} · FC=${faultCount == null ? '--' : faultCount}`;
      faultBanner.classList.remove('hidden');
    } else {
      faultBanner.classList.add('hidden');
      if (bannerText) bannerText.textContent = '';
    }
  }
  $('stFaultCount').textContent = faultCount == null ? '--' : String(faultCount);
  $('stFaultCount').title = faultCount == null ? '' : `FC=${faultCount}`;
  $('stRetry').textContent = retry == null ? '--' : `${retry} / 3`;
  $('stRetry').title = retry == null ? '' : `R=${retry}`;
  $('stAS').textContent = as == null ? '--' : (AS_TEXT[as] || String(as));
  $('stAS').title = as == null ? '' : `AS=${as}`;
  $('stIV').textContent = iv == null ? '--' : (iv === 1 ? '1 正常' : '0 失效（禁止启动）');
  $('stIV').title = iv == null ? '' : `IV=${iv}`;
  $('stI0').textContent = i0 == null ? '--' : String(i0);
  $('stI0').title = i0 == null ? '' : `I0=${i0}`;
  $('stVG').textContent = vg == null ? '--' : `${(vg / 1000).toFixed(3)} (VG=${vg})`;
  $('stVG').title = vg == null ? '' : `VG=${vg}`;
  $('stIG').textContent = ig == null ? '--' : `${(ig / 1000).toFixed(3)} (IG=${ig})`;
  $('stIG').title = ig == null ? '' : `IG=${ig}`;

  updateDashFromValues(v, i, d, '');
  $('dashSource').title = line;
  if (ntc != null) {
    $('dashTemp').textContent = formatNtc(ntc);
    /* v4.4：修正后显示 >=82.0 ℃ 加高温报警样式 */
    const tempDeci = ntcTempDeciC(ntc);
    const hot = tempDeci != null && tempDeci >= 820;
    $('dashTemp').classList.toggle('hot', hot);
    $('dashTemp').title = `NTC=${ntc}（前端按固件同表换算，仅显示用）` +
      (hot ? '；高温报警（>=82.0 ℃）' : '');
  }
  updateFreshnessUi();
  applyUiState();
  return true;
}

function updateStreamStateUi() {
  const mode = state.streamMode;
  const el = $('streamState');
  if (el) {
    el.textContent = mode ? `实时流 ${mode} Hz` : '实时流 关闭';
    el.title = mode
      ? '实时流运行中；流期间固件暂停 1 Hz 状态行，状态/故障/温度需点「查询状态」刷新'
      : '实时流已关闭；固件每 1 Hz 输出一行状态';
    setPill(el, mode ? 'orange' : 'neutral');
  }
  const setSeg = (id, on) => {
    const b = $(id);
    if (!b) return;
    b.classList.toggle('active', on);
    b.setAttribute('aria-pressed', on ? 'true' : 'false');
  };
  setSeg('btnStream500', mode === 500);
  setSeg('btnStream1000', mode === 1000);
  setSeg('btnStreamOff', mode === 0);
  const meta = $('waveMeta');
  if (meta) meta.textContent = mode ? `速率 ${mode} Hz` : '未开启';
}

function resetStreamBuffer(rate) {
  const r = state.ring;
  r.rate = rate || 500;
  r.head = 0;
  r.count = 0;
  r.sampleIndex = 0;
  state.dirtyWave = true;
}

function updateDiagUi() {
  const st = protocol.stats;
  const noStream = state.ring.count === 0;
  const fpsHidden = document.hidden || noStream;
  const fpsText = fpsHidden ? '--' : state.drawFps.toFixed(1);
  $('diagFrames').textContent = String(st.frames);
  $('diagFps').textContent = fpsHidden ? '--' : `${fpsText} fps`;
  $('diagCrc').textContent = String(st.crcErrors);
  $('diagSeqJumps').textContent = String(st.seqJumps);
  $('diagSeqLost').textContent = String(st.seqLost);
  $('diagTxDrop').textContent = state.diag.txdrop == null ? '--' : String(state.diag.txdrop);
  $('diagRxDrop').textContent = state.diag.rxdrop == null ? '--' : String(state.diag.rxdrop);
  $('diagCapDrop').textContent = state.diag.capdrop == null ? '--' : String(state.diag.capdrop);
  $('diagTickLoss').textContent = state.diag.tickloss == null ? '--' : String(state.diag.tickloss);
  $('diagTextDrop').textContent = state.diag.textdrop == null ? '--' : String(state.diag.textdrop);
  const r = state.ring;
  const winSamples = Math.min(r.count, Math.max(1, Math.floor(r.rate * state.waveWindowSec)));
  $('waveStats').textContent = `窗口 ${winSamples} 点 · 累计 ${st.frames} 帧`;
  $('waveStats').title = `刷新 ${fpsText} fps · 丢帧 ${st.seqLost} · 序号跳变 ${st.seqJumps} · CRC 错 ${st.crcErrors}（完整指标见「诊断与日志」）`;
  updateRecSummary();
}

function updateRecSummary() {
  const n = state.rec.seq.length;
  const dot = $('recDot');
  const txt = $('recState');
  if (dot) dot.classList.toggle('on', state.recording === true);
  if (!txt) return;
  if (state.recording) {
    const sec = Math.max(0, Math.floor((performance.now() - state.recStartedAt) / 1000));
    const mm = String(Math.floor(sec / 60)).padStart(2, '0');
    const ss = String(sec % 60).padStart(2, '0');
    txt.textContent = `录制中 ${mm}:${ss} · ${n} 帧`;
  } else if (n > 0) {
    txt.textContent = `已停止 · ${n} 帧可导出`;
  } else {
    txt.textContent = '未记录';
  }
}

/* ==================== UI 状态派生：连接 × 设备态 × 流 × 捕获 × 录制 × AI 授权 ==================== */

const REASON = {
  noConn: '未连接串口：先在右上角连接串口',
  uploading: '捕获上传中：等待完成或点击「中止捕获」',
  noStream: '需要先开启实时流（500 Hz）',
  noData: '尚无可导出的数据',
  noNewCap: '设备没有待上传的新捕获：先布防捕获',
  waiting: '已布防、等待触发；如需放弃请点击「中止捕获」',
  bridge: '需要串口与本地桥都已连接',
  exp1000: '未上板验收的实验档，默认禁用；确需测试请在「调试命令」中手动发送 stream 1000',
};

function deriveUi() {
  const cap = state.cap;
  const viewer = !cap ? 'empty'
    : (cap.uploading ? 'uploading'
      : (cap.completed ? (cap.missingSamples === 0 ? 'complete' : 'incomplete') : 'empty'));
  const st = state.status.state;
  const faulted = st === 'FAULT_RETRY' || st === 'FAULT_LOCKED' ||
    (state.status.fault != null && state.status.fault !== 0);
  return {
    connected: state.connected === true,
    uploading: state.uploading === true,
    streamOn: state.streamMode > 0,
    deviceCap: state.captureState, // IDLE | ARMED | DONE
    viewer,
    faulted,
    running: st === 'RUN' || st === 'SOFT_START',
    bridgeOk: state.bridge.connected === true,
    armed: state.permissions.aiArmed === true,
    recording: state.recording === true,
    recFrames: state.rec.seq.length,
  };
}

/* 统一设置控件可用性：禁用时写入原因（title），启用时恢复原始 title */
function setEnabled(target, enabled, reason = '') {
  const list = typeof target === 'string' ? document.querySelectorAll(target) : (target ? [target] : []);
  list.forEach((el) => {
    if (!el) return;
    if (el.dataset.baseTitle === undefined) el.dataset.baseTitle = el.title || '';
    el.disabled = !enabled;
    if (!enabled) {
      el.title = reason || el.dataset.baseTitle;
      el.setAttribute('aria-disabled', 'true');
    } else {
      el.title = el.dataset.baseTitle;
      el.removeAttribute('aria-disabled');
    }
  });
}

function setPrimary(el, on) {
  if (el) el.classList.toggle('primary', !!on);
}

function setStepState(el, active, done) {
  if (!el) return;
  el.classList.toggle('active', !!active);
  el.classList.toggle('done', !!done);
}

function updateConnUi() {
  const box = $('connBox');
  if (box) box.classList.toggle('is-connected', state.connected);
  const pill = $('connStatus');
  if (pill) {
    pill.textContent = state.connected ? '串口 已连接' : '串口 未连接';
    pill.title = state.connected
      ? `${state.portLabel || '已授权串口'} · 115200-8-N-1`
      : '未选择串口';
    setPill(pill, state.connected ? 'ok' : 'neutral');
  }
  const label = $('connLabel');
  if (label) {
    label.textContent = state.portLabel || '已授权串口';
    label.title = state.portLabel || '';
  }
}

function updateRunHint() {
  const el = $('runHint');
  if (!el) return;
  const ui = deriveUi();
  if (!ui.connected) { el.textContent = '先连接串口'; return; }
  const st = state.status.state;
  if (st == null) { el.textContent = '等待固件状态'; return; }
  el.textContent = `设备：${STATE_TEXT[st] || st}${ui.faulted ? ' · 有故障' : ''}`;
}

function updateRunBar() {
  const src = $('kpiState');
  const dst = $('runBarState');
  if (!src || !dst) return;
  dst.textContent = src.textContent;
  const tone = PILL_TONES.find((t) => src.classList.contains(t)) || 'neutral';
  setPill(dst, tone);
}

function updateCaptureUi() {
  const ui = deriveUi();
  const pill = $('capStatus');
  let text = '空闲';
  let tone = 'neutral';
  if (ui.uploading) { text = '上传中'; tone = 'orange'; }
  else if (ui.deviceCap === 'ARMED') { text = '已布防 · 等待触发'; tone = 'orange'; }
  else if (ui.deviceCap === 'DONE') { text = '已捕获 · 可上传'; tone = 'ok'; }
  if (pill) { pill.textContent = text; pill.title = `设备捕获状态（协议原文：${state.capRawLine}）`; setPill(pill, tone); }

  const steps = $('capSteps');
  if (steps) {
    const s1 = steps.querySelector('[data-step="1"]');
    const s2 = steps.querySelector('[data-step="2"]');
    const s3 = steps.querySelector('[data-step="3"]');
    const armedOrDone = ui.deviceCap === 'ARMED' || ui.deviceCap === 'DONE' || ui.uploading;
    setStepState(s1, false, armedOrDone);
    setStepState(s2, ui.deviceCap === 'ARMED' && !ui.uploading, ui.deviceCap === 'DONE' || ui.uploading);
    setStepState(s3, ui.uploading, ui.viewer === 'complete' && !ui.uploading);
  }

  const wrap = $('capProgressWrap');
  if (wrap) wrap.classList.toggle('hidden', !(ui.uploading || ui.deviceCap === 'ARMED'));

  const pt = $('capProgressText');
  if (pt && !ui.uploading) {
    if (ui.deviceCap === 'ARMED') pt.textContent = '等待触发…';
    else if (ui.deviceCap === 'DONE') pt.textContent = `已捕获 ${state.captureDone ? state.captureDone.n : '--'} 点，可上传`;
    else if (ui.viewer === 'complete') pt.textContent = `已上传 ${state.cap.n} 点`;
    else pt.textContent = '未上传';
  }

  const vs = $('capViewerState');
  if (vs) {
    let t = '查看器 空';
    let tone2 = 'neutral';
    if (ui.viewer === 'uploading') { t = '查看器 接收中'; }
    else if (ui.viewer === 'complete') { t = `查看器 ${state.cap.n} 点`; tone2 = 'ok'; }
    else if (ui.viewer === 'incomplete') { t = '查看器 缺块'; tone2 = 'danger'; }
    vs.textContent = t;
    setPill(vs, tone2);
  }
}

function updateAiUi() {
  const p = state.permissions;
  const armed = p.aiArmed === true;
  const bar = $('aiArmBar');
  if (bar) bar.classList.toggle('hidden', !armed);
  const lim = $('aiBarLimit');
  if (lim) lim.textContent = `上限 ${(p.aiMaxVrefMv / 1000).toFixed(2)} V`;
  const pill = $('aiState');
  if (pill) {
    pill.textContent = armed ? 'AI 已授权' : 'AI 只读';
    pill.title = armed
      ? 'AI 可控制电源；点授权条上的「撤销授权」可随时撤销'
      : 'AI 仅只读；开启后 AI 才可控制电源';
    setPill(pill, 'neutral');
  }
  const rb = $('runBarAi');
  if (rb) {
    rb.textContent = armed ? 'AI 已授权' : 'AI 只读';
    setPill(rb, 'neutral');
  }
  const btn = $('btnAiArm');
  if (btn) btn.textContent = armed ? '撤销 AI 控制' : '开启 AI 控制';
  const confirm = $('aiConfirm');
  if (confirm) confirm.classList.toggle('hidden', armed || !state.aiConfirmOpen);
  const last = $('aiLastCmd');
  if (last) last.textContent = `最近 AI 命令：${formatAiLast(state.bridge.lastAiCommand)}`;
}

function formatAiLast(c) {
  if (!c) return '--';
  if (typeof c === 'string') return c;
  const t = new Date(c.at).toTimeString().slice(0, 8);
  return `${c.command} · ${c.result} · ${t}`;
}

/* 状态/故障/温度的新鲜度：流期间固件暂停 1 Hz 状态行，必须让操作员看见“数据停了多久” */
function updateFreshnessUi() {
  const el = $('statusFresh');
  const src = $('dashSource');
  if (!state.connected) {
    if (el) { el.textContent = '状态 --'; el.classList.remove('stale'); }
    if (src) src.textContent = '--';
    return;
  }
  const now = performance.now();
  const statusAge = state.lastStatusAt ? (now - state.lastStatusAt) / 1000 : null;
  const stale = state.streamMode > 0 && statusAge != null && statusAge > 2;
  if (el) {
    el.classList.toggle('stale', stale);
    if (statusAge == null) el.textContent = '状态 未知';
    else if (stale) el.textContent = `状态行暂停于 ${Math.round(statusAge)} s 前`;
    else el.textContent = `状态更新于 ${statusAge.toFixed(1)} s 前`;
    el.title = state.streamMode > 0
      ? '流期间固件暂停 1 Hz 状态行；状态/故障/温度需点「查询状态」刷新'
      : '固件每 1 Hz 输出一行状态';
  }
  if (src) {
    if (state.streamMode > 0) {
      const frameAge = state.lastFrameAt ? (now - state.lastFrameAt) / 1000 : null;
      src.textContent = frameAge == null
        ? `实时流 ${state.streamMode} Hz`
        : `实时流 ${state.streamMode} Hz · 数据更新于 ${frameAge.toFixed(1)} s 前`;
    } else {
      src.textContent = '固件状态行 1 Hz';
    }
  }
  const fs = $('faultStale');
  if (fs) {
    fs.classList.toggle('hidden', !stale);
    if (stale) fs.textContent = `（状态行暂停于 ${Math.round(statusAge)} s 前，点「查询状态」刷新）`;
  }
}

function applyUiState() {
  const ui = deriveUi();
  const ok = ui.connected && !ui.uploading;
  const why = ui.connected ? REASON.uploading : REASON.noConn;

  updateConnUi();

  // 连接控件：连接后收起端口下拉，只留设备标识 + 断开
  setEnabled('#btnConnectSelected', !ui.connected, '串口已连接');
  setEnabled('#btnConnectNew', !ui.connected, '串口已连接');
  setEnabled('#btnDisconnect', ui.connected, '当前没有打开的串口');

  // 设定与启停
  setEnabled('#setInput, #btnSet, #btnSetDown, #btnSetUp, .chip[data-set]', ok, why);
  setEnabled('[data-cmd="start"]', ok, why);
  setEnabled('[data-cmd="stop"], [data-cmd="reset"]', ui.connected, REASON.noConn); // 安全通道：上传期间也保持可用
  setEnabled('[data-cmd="stat"], [data-cmd="raw"], [data-cmd="diag"], [data-cmd="help"], [data-cmd="cap status"]', ok, why);
  setPrimary($('btnStart'), ok && !ui.running && !ui.faulted); // 运行中唯一主操作是「停止」（红）

  // 实时流
  setEnabled('#btnStream500, #btnStreamOff', ok, why);
  setEnabled('#btnStream1000', false, REASON.exp1000);

  // 触发捕获：每个状态只保留一个主操作
  setEnabled('#capTrig', ok && ui.deviceCap === 'IDLE', ui.deviceCap === 'IDLE' ? why : '已布防或已捕获：先上传或中止');
  setEnabled('#btnCapArm', ok && ui.deviceCap === 'IDLE', ui.deviceCap === 'IDLE' ? why : '当前已有进行中的捕获');
  setEnabled('#btnCapAbort', ui.connected && (ui.deviceCap === 'ARMED' || ui.deviceCap === 'DONE' || ui.uploading), '当前没有可中止的捕获');
  setEnabled('#btnCapDump', ok && ui.deviceCap === 'DONE',
    ui.deviceCap === 'IDLE' ? REASON.noNewCap : (ui.deviceCap === 'ARMED' ? REASON.waiting : why));
  setPrimary($('btnCapArm'), ok && ui.deviceCap === 'IDLE');
  setPrimary($('btnCapDump'), ok && ui.deviceCap === 'DONE');
  const abort = $('btnCapAbort');
  if (abort) abort.classList.toggle('danger', ui.uploading);
  setEnabled('#btnCapCsv', ui.viewer === 'complete' && !ui.uploading,
    ui.viewer === 'incomplete' ? '捕获数据缺块，无法导出完整 CSV' : (ui.uploading ? REASON.uploading : REASON.noData));

  // 录制
  const recBtn = $('btnRecToggle');
  setEnabled('#btnRecToggle', ok && (ui.streamOn || ui.recording), ui.recording ? why : REASON.noStream);
  setEnabled('#btnRecExport', !ui.recording && ui.recFrames > 0, ui.recording ? '正在记录：先停止记录再导出' : REASON.noData);
  if (recBtn) {
    recBtn.textContent = ui.recording ? '停止记录' : '开始记录';
    setPrimary(recBtn, ui.recording);
  }

  // AI 桥：只有串口与桥都连接时才允许开启
  setEnabled('#btnAiArm', ui.connected && (ui.bridgeOk || ui.armed),
    ui.connected ? REASON.bridge : REASON.noConn);
  setEnabled('#aiMaxVref', ui.connected, REASON.noConn);

  // 调试命令行
  setEnabled('#cmdInput, #btnCmdSend', ok, why);

  updateCaptureUi();
  updateAiUi();
  updateRunHint();
  updateRunBar();
  updateViewBadge();
}

function handleLine(line) {
  if (!line) return;
  if (line.startsWith('STATE=')) {
    handleStatusLine(line);
    return;
  }
  const banner = line.match(/Buck_F103c8t6\s+(v[\d.]+)/);
  if (banner) {
    state.firmwareVersion = banner[1];
    $('stVersion').textContent = banner[1];
    $('stVersion').title = line;
    const fw = $('fwVersion');
    if (fw) { fw.textContent = `固件 ${banner[1]}`; fw.title = `启动横幅：${line}`; }
    logConsole('recv', line);
    return;
  }
  if (line.startsWith('STATE=')) return;

  logConsole('recv', line);

  if (line.startsWith('DIAG ')) {
    const kv = parseKeyValues(line);
    state.diag.txdrop = parseNum(kv.TXDROP);
    state.diag.rxdrop = parseNum(kv.RXDROP);
    state.diag.capdrop = parseNum(kv.CAPDROP);
    state.diag.tickloss = parseNum(kv.TICKLOSS);
    state.diag.textdrop = parseNum(kv.TEXTDROP);
    state.diagReadAt = Date.now();
    const at = $('diagReadAt');
    if (at) at.textContent = `TXDROP 等来自固件 diag 回复；读取于 ${new Date(state.diagReadAt).toTimeString().slice(0, 8)}。`;
    updateDiagUi();
    publishNow();
    return;
  }
  if (line.startsWith('RAW ')) {
    const kv = parseKeyValues(line);
    if (kv.VREF != null) {
      state.lastVrefMv = parseNum(kv.VREF);
      updateVrefUi();
      publishNow();
    }
    return;
  }
  const okSet = line.match(/^OK (\d+)$/);
  if (okSet) {
    state.lastVrefMv = parseInt(okSet[1], 10);
    updateVrefUi();
    publishNow();
    return;
  }
  if (line.startsWith('OK STREAM ')) {
    const rate = parseInt(line.slice(10), 10);
    state.streamMode = rate;
    if (rate === 500 || rate === 1000) {
      resetStreamBuffer(rate);
      clearWavePlaceholder();
    }
    updateStreamStateUi();
    publishNow();
    return;
  }
  if (line.startsWith('CAP BEGIN ')) {
    // 结构化处理由 onCaptureBegin 完成，这里只记录行
    return;
  }
  if (line === 'CAP END') {
    return;
  }
  if (line.startsWith('CAP DONE ')) {
    const m = line.match(/^CAP DONE (\d+) (\S+) (\S+)/);
    if (m) {
      state.captureState = 'DONE';
      state.captureDone = { n: parseInt(m[1], 10), rate: m[2], trig: m[3] };
    }
    setCapStatus(line);
    publishNow();
    return;
  }
  if (line === 'CAP IDLE' || line === 'CAP ARMED') {
    state.captureState = line === 'CAP ARMED' ? 'ARMED' : 'IDLE';
    if (line === 'CAP IDLE') state.captureDone = null;
    setCapStatus(line);
    publishNow();
    return;
  }
  if (line === 'OK CAP ARM') {
    state.captureState = 'ARMED';
    setCapStatus('CAP ARMED');
    publishNow();
    return;
  }
}

function handleTelemetry(frame) {
  const r = state.ring;
  if (state.streamMode !== frame.rate) {
    if (r.count > 0 && r.rate !== frame.rate) resetStreamBuffer(frame.rate);
    state.streamMode = frame.rate;
    r.rate = frame.rate;
    updateStreamStateUi();
    applyUiState();
  }
  if (r.rate !== frame.rate) resetStreamBuffer(frame.rate);

  const srcText = `实时流 ${frame.rate} Hz`;
  state.lastFrameAt = performance.now();
  updateDashFromValues(frame.vMv, frame.iMa, frame.duty, '');
  $('dashSource').title = frame.vRaw == null
    ? srcText
    : `${srcText}（原始码 V=${frame.vRaw} I=${frame.iRaw}）`;

  const dt = 1 / frame.rate;
  const idx = r.head % r.cap;
  r.xs[idx] = r.sampleIndex * dt;
  r.v[idx] = frame.vMv / 1000;
  r.i[idx] = frame.iMa / 1000;
  r.duty[idx] = frame.duty & 0xFFFF;
  r.vRaw[idx] = frame.vRaw == null ? RAW_INVALID : (frame.vRaw & 0xFFFF);
  r.iRaw[idx] = frame.iRaw == null ? RAW_INVALID : (frame.iRaw & 0xFFFF);
  r.seq[idx] = frame.seq & 0xFF;
  r.head++;
  if (r.count < r.cap) r.count++;
  r.sampleIndex++;
  state.latestFrame = {
    seq: frame.seq & 0xFF,
    rate: frame.rate,
    vMv: frame.vMv,
    iMa: frame.iMa,
    duty: frame.duty,
    vRaw: frame.vRaw,
    iRaw: frame.iRaw,
    at: performance.now(),
  };
  state.dirtyWave = true;

  if (state.recording) {
    const rec = state.rec;
    rec.seq.push(frame.seq);
    rec.time.push(Date.now());
    rec.v.push(frame.vMv);
    rec.i.push(frame.iMa);
    rec.d.push(frame.duty);
    rec.vr.push(frame.vRaw == null ? -1 : frame.vRaw);
    rec.ir.push(frame.iRaw == null ? -1 : frame.iRaw);
  }
}

function updateWaveLegend(stats) {
  const vVal = $('waveLegendVVal');
  const iVal = $('waveLegendIVal');
  const vpp = $('waveVpp');
  const ipp = $('waveIpp');
  if (vVal) vVal.textContent = stats ? `${stats.vLatest.toFixed(3)} V` : '--';
  if (iVal) iVal.textContent = stats ? `${stats.iLatest.toFixed(3)} A` : '--';
  if (vpp) vpp.textContent = stats ? `Vpp ${Math.round((stats.vMax - stats.vMin) * 1000)} mV` : 'Vpp --';
  if (ipp) ipp.textContent = stats ? `Ipp ${Math.round((stats.iMax - stats.iMin) * 1000)} mA` : 'Ipp --';
  const lv = $('waveLegendV');
  const li = $('waveLegendI');
  if (lv) lv.classList.toggle('off', !state.showV);
  if (li) li.classList.toggle('off', !state.showI);
  if (vpp) vpp.classList.toggle('off', !state.showV);
  if (ipp) ipp.classList.toggle('off', !state.showI);
  const win = $('waveWindowLabel');
  if (win) win.textContent = String(state.waveWindowSec);
}

const GUIDE_STEPS = '① 右上角连接串口 → ② 点「500 Hz」开启实时流 → ③ 在「采集」中布防捕获并上传';

function updateChannelUi() {
  const lv = $('waveLegendV');
  const li = $('waveLegendI');
  const vpp = $('waveVpp');
  const ipp = $('waveIpp');
  if (lv) {
    lv.classList.toggle('off', !state.showV);
    lv.setAttribute('aria-pressed', state.showV ? 'true' : 'false');
  }
  if (li) {
    li.classList.toggle('off', !state.showI);
    li.setAttribute('aria-pressed', state.showI ? 'true' : 'false');
  }
  if (vpp) vpp.classList.toggle('off', !state.showV);
  if (ipp) ipp.classList.toggle('off', !state.showI);
}

function clearWavePlaceholder(force = false) {
  const canStart = state.connected && state.streamMode === 0;
  const msg = state.connected
    ? (state.streamMode === 0 ? '实时流未开启：点下方按钮或卡头「500 Hz」开始接收波形' : '等待实时流数据…')
    : GUIDE_STEPS;
  if (!force && !waveChart.u && wavePlaceholderKey === msg) return;
  wavePlaceholderKey = msg;
  /* 空屏正中给一个可直接点的开始入口，省得再去卡头找按钮 */
  waveChart.clear(msg, canStart
    ? { label: '开启 500 Hz 实时流', onAction: () => sendCommand('stream 500') }
    : null);
  updateWaveLegend(null);
}

function clearCapturePlaceholder(force = false) {
  const msg = state.connected
    ? '暂无捕获数据：在左侧「采集」中布防捕获，触发后点击「上传捕获」'
    : GUIDE_STEPS;
  if (!force && !capChart.u && capPlaceholderKey === msg) return;
  capPlaceholderKey = msg;
  capChart.clear(msg, null);
}

function drawRealtimeChart() {
  const r = state.ring;
  if (r.count === 0) {
    clearWavePlaceholder();
    return;
  }
  const rate = r.rate;
  const windowSamples = Math.min(r.count, Math.max(1, Math.floor(rate * state.waveWindowSec)));
  const start = r.head - windowSamples;
  const xs = state.plotX;
  const vs = state.plotV;
  const is = state.plotI;
  let vMin = Infinity;
  let vMax = -Infinity;
  let iMin = Infinity;
  let iMax = -Infinity;
  const last = windowSamples - 1;
  for (let k = 0; k < windowSamples; k++) {
    const ri = (((start + k) % r.cap) + r.cap) % r.cap;
    xs[k] = (k - last) / rate;
    vs[k] = r.v[ri];
    is[k] = r.i[ri];
    if (vs[k] < vMin) vMin = vs[k];
    if (vs[k] > vMax) vMax = vs[k];
    if (is[k] < iMin) iMin = is[k];
    if (is[k] > iMax) iMax = is[k];
  }
  const xSub = xs.subarray(0, windowSamples);
  const vSub = vs.subarray(0, windowSamples);
  const iSub = is.subarray(0, windowSamples);
  const series = [];
  if (state.showV) {
    series.push({ ys: vSub, color: CHART_COLORS.v, label: 'V (V)', axis: 'left', kind: 'v' });
  }
  if (state.showI) {
    series.push({
      ys: iSub, color: CHART_COLORS.i, label: 'I (A)',
      axis: state.showV ? 'right' : 'left', kind: 'i',
    });
  }
  waveChart.xUnit = 'relS';
  waveChart.setData({
    xs: xSub,
    series,
    xRange: [-state.waveWindowSec, 0],
    markerX: null,
    setpoint: state.showV && state.lastVrefMv != null ? {
      value: state.lastVrefMv / 1000,
      label: `SET ${(state.lastVrefMv / 1000).toFixed(3)} V`,
    } : null,
    placeholder: '等待实时流数据…',
  });
  wavePlaceholderKey = null;
  updateWaveLegend({ vLatest: vs[last], iLatest: is[last], vMin, vMax, iMin, iMax });
}

function parseRateText(rateText) {
  const s = String(rateText || '').toLowerCase();
  if (s === '20k') return 20000;
  if (s === '10k') return 10000;
  if (s === '1k') return 1000;
  const n = parseFloat(s);
  return Number.isFinite(n) && n > 0 ? n : 20000;
}

/* 上传期间只保留安全/中止通道（stop、cap abort），其余控件由 applyUiState() 统一派生；
 * 不再无条件把全部按钮重新启用，避免上传结束后把“未连接/无数据”的控件误置为可用 */
function setUploadingUi(uploading) {
  state.uploading = uploading === true;
  applyUiState();
}

function updateCapProgress() {
  const cap = state.cap;
  if (!cap) return;
  const pct = cap.n > 0 ? Math.round((cap.gotSamples * 100) / cap.n) : 0;
  $('capProgress').style.width = `${pct}%`;
  $('capProgressText').textContent = `上传进度 ${pct}%（已收 ${cap.gotSamples} / ${cap.n} 样本，块 ${cap.blocks} / ${cap.blockCount}）`;
  $('capMeta').textContent = `${cap.n} 点 · ${cap.rateText} · ${cap.trig} · 触发点索引 ${cap.trigIndex}（预触发 25%）`;
}

function handleCaptureBegin(info) {
  const rate = parseRateText(info.rate);
  const samplePeriodUs = 1e6 / rate;
  const n = info.n;
  const blockCount = Math.ceil(n / 32);
  const trigIndex = Math.floor(n / 4); // 固定 25% 预触发
  state.cap = {
    n,
    rateText: info.rate,
    rate,
    samplePeriodUs,
    trig: info.trig,
    trigIndex,
    vMv: new Uint16Array(n),
    iMa: new Uint16Array(n),
    got: new Uint8Array(n),
    gotSamples: 0,
    blocks: 0,
    blockCount,
    uploading: true,
    completed: false,
    missingSamples: 0,
    missingBlocks: 0,
    aborted: false,
    vV: new Float64Array(n),
    iA: new Float64Array(n),
    xTimeMs: new Float64Array(n),
    xIndex: new Float64Array(n),
  };
  for (let i = 0; i < n; i++) {
    state.cap.xTimeMs[i] = ((i - trigIndex) * samplePeriodUs) / 1000;
    state.cap.xIndex[i] = i;
  }
  setUploadingUi(true);
  updateCapProgress();
  setCapStatus(`CAP BEGIN ${n} ${info.rate} ${info.trig}`);
  $('capProgress').style.width = '0%';
  $('capValidation').textContent = '正在接收捕获块…';
  capChart.clear(`正在上传 ${n} 点 @ ${info.rate}（${info.trig}）…`);
  capPlaceholderKey = null;
  logEvent(`开始接收捕获：${n} 点 ${info.rate} ${info.trig}`);
  publishNow();
}

function handleCaptureBlock(block) {
  const cap = state.cap;
  if (!cap || !cap.uploading) {
    logEvent('收到捕获块但本地无上传会话，已忽略');
    return;
  }
  const { offset, len, samples } = block;
  if (offset < 0 || offset + len > cap.n) {
    logEvent(`捕获块偏移越界：offset=${offset} len=${len} n=${cap.n}`);
    return;
  }
  for (let i = 0; i < len; i++) {
    const idx = offset + i;
    if (!cap.got[idx]) {
      cap.got[idx] = 1;
      cap.gotSamples++;
    }
    cap.vMv[idx] = samples[i].vMv;
    cap.iMa[idx] = samples[i].iMa;
  }
  cap.blocks++;
  updateCapProgress();
}

function finalizeCapture() {
  const cap = state.cap;
  if (!cap) return;
  cap.uploading = false;
  cap.completed = true;
  let missingSamples = 0;
  let missingBlocks = 0;
  for (let b = 0; b < cap.blockCount; b++) {
    const s = b * 32;
    const e = Math.min(cap.n, s + 32);
    let ok = true;
    for (let i = s; i < e; i++) {
      if (!cap.got[i]) {
        ok = false;
        missingSamples++;
      }
    }
    if (!ok) missingBlocks++;
  }
  cap.missingSamples = missingSamples;
  cap.missingBlocks = missingBlocks;
  for (let i = 0; i < cap.n; i++) {
    cap.vV[i] = cap.vMv[i] / 1000;
    cap.iA[i] = cap.iMa[i] / 1000;
  }
  setUploadingUi(false);
  $('capProgress').style.width = '100%';
  $('capProgressText').textContent = `上传完成：${cap.gotSamples} / ${cap.n} 样本，块 ${cap.blocks} / ${cap.blockCount}`;
  const cv = $('capValidation');
  if (missingSamples === 0) {
    if (cv) { cv.textContent = `校验通过：${cap.n} 点完整，块 ${cap.blocks}/${cap.blockCount}，CRC 全对`; cv.classList.remove('error'); }
    logEvent(`捕获上传完整：${cap.n} 点 ${cap.rateText} ${cap.trig}`);
    renderCaptureChart();
  } else {
    if (cv) { cv.textContent = `缺块/缺点：缺失 ${missingBlocks} 块、${missingSamples} 样本`; cv.classList.add('error'); }
    logEvent(`捕获缺块：缺 ${missingBlocks} 块 / ${missingSamples} 样本`, true);
    notify('err', '捕获上传不完整', `缺 ${missingBlocks} 块 / ${missingSamples} 样本，CSV 导出已禁用`);
    renderCaptureChart();
  }
  /* 上传完成自动切到捕获视图，用户不必再点一次 */
  setWaveView('cap');
  applyUiState();
  publishNow();
}

function renderCaptureChart() {
  const cap = state.cap;
  if (!cap || !cap.completed || cap.gotSamples === 0) return;
  state.capAxis === 'time' ? (capChart.xUnit = 'ms') : (capChart.xUnit = 'idx');
  const xs = state.capAxis === 'time' ? cap.xTimeMs : cap.xIndex;
  const markerX = state.capAxis === 'time' ? 0 : cap.trigIndex;
  capChart.setData({
    xs,
    series: [
      { ys: cap.vV, color: CHART_COLORS.v, label: 'V (V)', axis: 'left', kind: 'v' },
      { ys: cap.iA, color: CHART_COLORS.i, label: 'I (A)', axis: 'right', kind: 'i' },
    ],
    xRange: null,
    markerX,
    markerLabel: 'TRIG',
    setpoint: null,
    placeholder: '暂无捕获数据',
  });
  capPlaceholderKey = null;
}

function updateCapCursor(info) {
  const cap = state.cap;
  if (!info || !cap) {
    $('capCursor').textContent = '光标读数：--';
    return;
  }
  const i = info.index;
  if (i < 0 || i >= cap.n) return;
  const timeMs = ((i - cap.trigIndex) * cap.samplePeriodUs) / 1000;
  const sign = timeMs >= 0 ? '+' : '';
  $('capCursor').textContent =
    `光标读数：索引 ${i} · 相对触发 ${sign}${timeMs.toFixed(3)} ms · V ${(cap.vMv[i] / 1000).toFixed(3)} V · I ${(cap.iMa[i] / 1000).toFixed(3)} A`;
}

function handleCaptureDone(info) {
  const cap = state.cap;
  if (cap && cap.uploading) return;
  state.captureState = 'DONE';
  state.captureDone = { n: info.n, rate: info.rate, trig: info.trig };
  setCapStatus(`CAP DONE ${info.n} ${info.rate} ${info.trig}`);
  // 若尚未 dump，提前告知可上传
  $('capMeta').textContent = `已完成：${info.n} 点 · ${info.rate} · ${info.trig}（可点击「上传捕获」上传）`;
  publishNow();
}

function handleCaptureEnd() {
  finalizeCapture();
  state.captureState = 'IDLE';
  setCapStatus('CAP END');
  setUploadingUi(false);
  publishNow();
}

protocol.onLine = (line) => {
  try {
    if (commandBus) commandBus.handleLine(line);
  } catch (_) { /* 命令总线匹配异常不得影响界面日志 */ }
  handleLine(line);
};
protocol.onFrame = handleTelemetry;
protocol.onCaptureBegin = handleCaptureBegin;
protocol.onCaptureBlock = handleCaptureBlock;
protocol.onCaptureDone = handleCaptureDone;
protocol.onCaptureEnd = handleCaptureEnd;
protocol.onCrcError = (kind) => {
  logEvent(`CRC 校验失败（${kind}），已丢弃并重扫`, true);
};

const waveChart = new LineChart($('waveChart'), {
  xUnit: 'relS',
  decimate: true,
  tooltip: true,
  placeholder: '等待实时流数据…',
});
const capChart = new LineChart($('capChart'), {
  xUnit: 'ms',
  decimate: false,
  tooltip: false,
  placeholder: '暂无捕获数据',
});
capChart.onCursor = updateCapCursor;

/* 示波屏视图切换：实时波形 / 捕获查看器 共用一张卡，隐藏后复现时主动重排一次 */
function setWaveView(mode, opts = {}) {
  const view = mode === 'cap' ? 'cap' : 'live';
  if (state.waveView === view && !opts.force) return;
  state.waveView = view;
  const card = $('waveCard');
  if (card) card.dataset.view = view;
  const live = view === 'live';
  const lb = $('btnViewLive');
  const cb = $('btnViewCap');
  if (lb) { lb.classList.toggle('active', live); lb.setAttribute('aria-pressed', live ? 'true' : 'false'); }
  if (cb) { cb.classList.toggle('active', !live); cb.setAttribute('aria-pressed', live ? 'false' : 'true'); }
  updateViewBadge();
  (live ? waveChart : capChart).refresh();
  syncStageHeight();
}

/* 捕获查看器标签上的小红点：已有上传完成的捕获、且当前不在捕获视图时提示 */
function updateViewBadge() {
  const dot = $('viewCapDot');
  if (!dot) return;
  const has = !!(state.cap && state.cap.completed && state.cap.gotSamples > 0);
  dot.classList.toggle('hidden', !has || state.waveView === 'cap');
}

const link = new SerialLink({
  onData: (chunk) => protocol.feed(chunk),
  onStateChange: handleLinkState,
  onError: (err, context) => {
    const msg = err && err.message ? err.message : String(err);
    logEvent(`串口错误 [${context}]：${msg}`, true);
    if (context === 'read' || context === 'close' || context === 'cleanup') {
      logEvent('排查提示：Chrome/Edge 地址栏打开 about://device-log 查看串口底层日志', false);
    }
  },
  onLog: (msg) => logEvent(msg, false),
});

/* ==================== 命令总线 / AI 桥 / 状态快照 ==================== */

function publishNow() {
  if (bridgeClient) bridgeClient.publishNow();
}

function buildSnapshot() {
  const nowPerf = performance.now();
  const s = state.status;
  const cap = state.cap;
  const capState = cap && cap.uploading ? 'UPLOADING' : state.captureState;
  return {
    ts: Date.now(),
    connected: state.connected,
    portLabel: state.portLabel,
    firmwareVersion: state.firmwareVersion,
    status: {
      state: s.state, fault: s.fault, fc: s.fc, retry: s.retry, as: s.as, i0: s.i0, iv: s.iv,
      vg: s.vg, ig: s.ig, vMv: s.vMv, iMa: s.iMa, duty: s.duty, ntcRaw: s.ntcRaw,
      vrefMv: state.lastVrefMv,
    },
    latestFrame: state.latestFrame ? {
      seq: state.latestFrame.seq,
      rate: state.latestFrame.rate,
      vMv: state.latestFrame.vMv,
      iMa: state.latestFrame.iMa,
      duty: state.latestFrame.duty,
      vRaw: state.latestFrame.vRaw,
      iRaw: state.latestFrame.iRaw,
      ageMs: Math.max(0, Math.round(nowPerf - state.latestFrame.at)),
    } : null,
    stream: {
      mode: state.streamMode,
      frames: protocol.stats.frames,
      crcErrors: protocol.stats.crcErrors,
      seqJumps: protocol.stats.seqJumps,
      seqLost: protocol.stats.seqLost,
    },
    diag: { ...state.diag },
    capture: (() => {
      // 设备侧已有新 CAP DONE 但尚未 dump 时，n/rate/trig 以设备侧为准（避免快照沿用上次已上传捕获的 trig）
      const devDone = state.captureState === 'DONE' && state.captureDone ? state.captureDone : null;
      const n = devDone ? devDone.n : (cap ? cap.n : (state.captureDone ? state.captureDone.n : 0));
      const rate = devDone ? devDone.rate : (cap ? cap.rateText : (state.captureDone ? state.captureDone.rate : '20k'));
      const trig = devDone ? devDone.trig : (cap ? cap.trig : (state.captureDone ? state.captureDone.trig : null));
      return {
        state: capState,
        n,
        rate,
        trig,
        gotSamples: cap ? cap.gotSamples : 0,
        blocks: cap ? cap.blocks : 0,
        blockCount: cap ? cap.blockCount : 0,
        validation: cap && cap.completed ? {
          complete: cap.missingSamples === 0,
          missingSamples: cap.missingSamples,
          missingBlocks: cap.missingBlocks,
        } : null,
        complete: !!(cap && cap.completed && cap.missingSamples === 0),
        uploading: !!(cap && cap.uploading),
        trigIndex: cap ? cap.trigIndex : null,
        missingSamples: cap ? (cap.missingSamples ?? 0) : 0,
        missingBlocks: cap ? (cap.missingBlocks ?? 0) : 0,
      };
    })(),
    recording: { active: state.recording, count: state.rec.seq.length },
    permissions: {
      aiArmed: state.permissions.aiArmed === true,
      expiresAt: null,
      aiMaxVrefMv: state.permissions.aiMaxVrefMv,
    },
    bridge: { connected: bridgeClient ? bridgeClient.connected : false, pageVersion: PAGE_VERSION },
  };
}

function buildSamples(params = {}) {
  const allowed = ['v', 'i', 'd', 'vRaw', 'iRaw'];
  let windowSec = params.windowSec === undefined ? 10 : Number(params.windowSec);
  if (!Number.isInteger(windowSec) || windowSec < 1 || windowSec > 30) {
    return { ok: false, error: 'INVALID_ARG', message: 'windowSec 必须是 1..30 的整数' };
  }
  let maxPoints = params.maxPoints === undefined ? 500 : Number(params.maxPoints);
  if (!Number.isInteger(maxPoints) || maxPoints < 1 || maxPoints > 1000) {
    return { ok: false, error: 'INVALID_ARG', message: 'maxPoints 必须是 1..1000 的整数' };
  }
  let series = allowed;
  if (params.series !== undefined) {
    if (!Array.isArray(params.series) || params.series.length === 0) {
      return { ok: false, error: 'INVALID_ARG', message: 'series 必须是非空数组' };
    }
    for (const k of params.series) {
      if (!allowed.includes(k)) return { ok: false, error: 'INVALID_ARG', message: `未知 series：${k}` };
    }
    series = [...new Set(params.series)];
  }
  const r = state.ring;
  const out = { t: [] };
  for (const k of series) out[k] = [];
  if (r.count === 0) {
    return {
      ok: true,
      data: {
        rate: r.rate, streamMode: state.streamMode, windowSec, totalSamples: 0,
        windowSamples: 0, returned: 0, firstSeq: null, lastSeq: null,
        ...out, note: '无实时流样本（stream 未开启或尚未收到帧）',
      },
    };
  }
  const windowSamples = Math.min(r.count, Math.max(1, Math.floor(r.rate * windowSec)));
  const start = r.head - windowSamples;
  const target = Math.min(maxPoints, windowSamples);
  const idxAt = (pos) => (((start + pos) % r.cap) + r.cap) % r.cap;
  for (let k = 0; k < target; k++) {
    const pos = target === 1 ? windowSamples - 1 : Math.round((k * (windowSamples - 1)) / (target - 1));
    const idx = idxAt(pos);
    out.t.push(r.xs[idx]);
    if (series.includes('v')) out.v.push(Math.round(r.v[idx] * 1000));
    if (series.includes('i')) out.i.push(Math.round(r.i[idx] * 1000));
    if (series.includes('d')) out.d.push(r.duty[idx]);
    if (series.includes('vRaw')) out.vRaw.push(r.vRaw[idx] === RAW_INVALID ? null : r.vRaw[idx]);
    if (series.includes('iRaw')) out.iRaw.push(r.iRaw[idx] === RAW_INVALID ? null : r.iRaw[idx]);
  }
  const firstIdx = idxAt(0);
  const lastIdx = idxAt(windowSamples - 1);
  return {
    ok: true,
    data: {
      rate: r.rate,
      streamMode: state.streamMode,
      windowSec,
      totalSamples: r.count,
      windowSamples,
      returned: target,
      firstSeq: r.seq[firstIdx],
      lastSeq: r.seq[lastIdx],
      ...out,
    },
  };
}

function requireCaptureData() {
  const cap = state.cap;
  if (!cap) {
    return { error: { ok: false, error: 'BUSY', message: '尚无已上传的捕获数据，请先执行 web_capture_dump' } };
  }
  if (cap.uploading) {
    return { error: { ok: false, error: 'BUSY', message: '捕获仍在上传中，请等待 CAP END' } };
  }
  if (!cap.completed) {
    return { error: { ok: false, error: 'BUSY', message: '捕获会话未完成' } };
  }
  return { cap };
}

function captureSample(cap, i) {
  const got = cap.got[i] === 1;
  return {
    index: i,
    tUs: Math.round((i - cap.trigIndex) * cap.samplePeriodUs),
    vMv: got ? cap.vMv[i] : null,
    iMa: got ? cap.iMa[i] : null,
  };
}

function buildCaptureGet(params = {}) {
  const { cap, error } = requireCaptureData();
  if (error) return error;
  let offset = params.offset === undefined ? 0 : Number(params.offset);
  let limit = params.limit === undefined ? 64 : Number(params.limit);
  if (!Number.isInteger(offset) || offset < 0 || offset >= cap.n) {
    return { ok: false, error: 'INVALID_ARG', message: `offset 必须是 0..${cap.n - 1} 的整数` };
  }
  if (!Number.isInteger(limit) || limit < 1 || limit > 256) {
    return { ok: false, error: 'INVALID_ARG', message: 'limit 必须是 1..256 的整数' };
  }
  const end = Math.min(cap.n, offset + limit);
  const samples = [];
  const vMv = [];
  const iMa = [];
  const tUs = [];
  for (let i = offset; i < end; i++) {
    const s = captureSample(cap, i);
    samples.push(s);
    vMv.push(s.vMv);
    iMa.push(s.iMa);
    tUs.push(s.tUs);
  }
  return {
    ok: true,
    data: {
      n: cap.n,
      rate: cap.rateText,
      trig: cap.trig,
      trigIndex: cap.trigIndex,
      samplePeriodUs: cap.samplePeriodUs,
      offset,
      end,
      limit,
      complete: cap.missingSamples === 0,
      missingSamples: cap.missingSamples,
      missingBlocks: cap.missingBlocks,
      vMv, iMa, tUs, samples,
    },
  };
}

function buildCaptureSummary() {
  const { cap, error } = requireCaptureData();
  if (error) return error;
  const preStart = Math.max(0, cap.trigIndex - 32);
  const preEnd = Math.min(cap.n, cap.trigIndex);
  const postStart = Math.max(0, cap.trigIndex);
  const postEnd = Math.min(cap.n, cap.trigIndex + 32);
  const pre = [];
  const post = [];
  for (let i = preStart; i < preEnd; i++) pre.push(captureSample(cap, i));
  for (let i = postStart; i < postEnd; i++) post.push(captureSample(cap, i));
  let count = 0;
  let vMin = null;
  let vMax = null;
  let vSum = 0;
  let iMin = null;
  let iMax = null;
  let iSum = 0;
  for (let i = 0; i < cap.n; i++) {
    if (!cap.got[i]) continue;
    const v = cap.vMv[i];
    const cu = cap.iMa[i];
    count++;
    vSum += v;
    iSum += cu;
    if (vMin === null || v < vMin) vMin = v;
    if (vMax === null || v > vMax) vMax = v;
    if (iMin === null || cu < iMin) iMin = cu;
    if (iMax === null || cu > iMax) iMax = cu;
  }
  const r1 = (x) => Math.round(x * 10) / 10;
  return {
    ok: true,
    data: {
      n: cap.n,
      rate: cap.rateText,
      trig: cap.trig,
      trigIndex: cap.trigIndex,
      samplePeriodUs: cap.samplePeriodUs,
      gotSamples: cap.gotSamples,
      missingSamples: cap.missingSamples,
      missingBlocks: cap.missingBlocks,
      complete: cap.missingSamples === 0,
      validation: cap.completed && cap.missingSamples === 0
        ? `完整 ${cap.n} 点，块 ${cap.blocks}/${cap.blockCount}`
        : `缺块/缺点：缺 ${cap.missingBlocks} 块、${cap.missingSamples} 样本`,
      pre,
      post,
      stats: {
        count,
        vMv: count ? { min: vMin, max: vMax, avg: r1(vSum / count) } : null,
        iMa: count ? { min: iMin, max: iMax, avg: r1(iSum / count) } : null,
      },
    },
  };
}

function buildExportNote() {
  const cap = state.cap;
  const frames = state.rec.seq.length;
  const capComplete = !!(cap && cap.completed && cap.missingSamples === 0);
  return {
    ok: true,
    data: {
      streamRecording: { active: state.recording, frames },
      capture: {
        state: cap && cap.uploading ? 'UPLOADING' : state.captureState,
        n: cap ? cap.n : 0,
        gotSamples: cap ? cap.gotSamples : 0,
        complete: !!(cap && cap.completed && cap.missingSamples === 0),
        missingBlocks: cap ? (cap.missingBlocks ?? 0) : 0,
        missingSamples: cap ? (cap.missingSamples ?? 0) : 0,
      },
      export: {
        streamCsvAvailable: frames > 0,
        captureCsvAvailable: capComplete && cap.gotSamples > 0,
        note: 'CSV 由页面本地 Blob 生成并下载，桥不读取浏览器文件系统',
      },
    },
  };
}

async function aiCaptureStatus() {
  const res = await commandBus.send('cap status', { origin: 'ai', timeoutMs: state.uploading ? 3000 : 2000 });
  if (!res.ok) {
    return { ok: false, error: res.error, message: res.message, lines: res.lines || [] };
  }
  const lines = res.lines || [];
  const line = lines.find((l) => l === 'CAP IDLE' || l === 'CAP ARMED' || l.startsWith('CAP DONE ')) ||
    (lines.length ? lines[lines.length - 1] : '');
  let data;
  if (line === 'CAP IDLE') {
    data = { state: 'IDLE', n: 0, rate: null, trig: null, rawLine: line };
  } else if (line === 'CAP ARMED') {
    data = { state: 'ARMED', n: null, rate: null, trig: null, rawLine: line };
  } else {
    const m = line.match(/^CAP DONE (\d+) (\S+) (\S+)/);
    if (m) {
      data = { state: 'DONE', n: parseInt(m[1], 10), rate: m[2], trig: m[3], rawLine: line };
    } else {
      data = { state: 'UNKNOWN', n: null, rate: null, trig: null, rawLine: line };
    }
  }
  return { ok: true, data };
}

async function aiCaptureDump(timeoutMs) {
  const t = Number.isFinite(Number(timeoutMs)) ? Number(timeoutMs) : 8000;
  const res = await commandBus.send('cap dump', { origin: 'ai', timeoutMs: t });
  const cap = state.cap;
  if (!res.ok) {
    return { ok: false, error: res.error, message: res.message, lines: res.lines || [] };
  }
  if (!cap || !cap.completed) {
    return { ok: false, error: 'BUSY', message: 'CAP END 后页面未形成完整捕获会话', lines: res.lines || [] };
  }
  const complete = cap.missingSamples === 0;
  const data = {
    n: cap.n,
    rate: cap.rateText,
    trig: cap.trig,
    trigIndex: cap.trigIndex,
    blocks: cap.blocks,
    blockCount: cap.blockCount,
    gotSamples: cap.gotSamples,
    missingSamples: cap.missingSamples,
    missingBlocks: cap.missingBlocks,
    complete,
    elapsedMs: res.elapsedMs,
  };
  if (!complete) {
    return {
      ok: false,
      error: 'BUSY',
      message: `捕获上传不完整：缺 ${cap.missingBlocks} 块 / ${cap.missingSamples} 样本（可能被 cap abort 中止或串口丢块）`,
      data,
    };
  }
  return { ok: true, data };
}

let lastBridgeErrorText = null;
function updateBridgeUi(st) {
  const s = st || { connected: false, replaced: false, lastError: null, lastAiCommand: null };
  state.bridge = {
    connected: !!s.connected,
    replaced: !!s.replaced,
    lastError: s.lastError || null,
    lastAiCommand: s.lastAiCommand || null,
  };
  const label = $('bridgeStatus');
  const note = $('bridgeMsg');
  const noteText = $('bridgeMsgText');
  const retry = $('btnBridgeRetry');
  const takeover = $('btnBridgeTakeover');
  if (label) {
    if (s.replaced) {
      label.textContent = '已被接管';
      label.title = '已被其他页面接管，本页已停止与桥通信';
      setPill(label, 'warn');
    } else if (s.connected) {
      label.textContent = '已连接';
      label.title = `已连接本地桥 ${s.baseUrl || ''}`;
      setPill(label, 'ok');
    } else {
      label.textContent = '未连接';
      label.title = s.lastError || '本地桥未启动（可选组件）';
      setPill(label, 'neutral');
    }
  }
  if (note && noteText) {
    if (s.replaced) {
      note.classList.remove('hidden');
      note.classList.add('warn');
      noteText.textContent = '本页已被另一个页面接管，AI 请求不会发到本页。';
      if (retry) retry.classList.add('hidden');
      if (takeover) takeover.classList.remove('hidden');
    } else if (s.lastError) {
      note.classList.remove('hidden');
      note.classList.remove('warn');
      noteText.textContent = `${s.lastError}（桥为可选组件）`;
      if (retry) retry.classList.remove('hidden');
      if (takeover) takeover.classList.add('hidden');
      if (s.lastError !== lastBridgeErrorText) {
        lastBridgeErrorText = s.lastError;
        logEvent(s.lastError, true, 'SYS');
      }
    } else {
      note.classList.add('hidden');
      note.classList.remove('warn');
      lastBridgeErrorText = null;
    }
  }
  applyUiState();
}

function setAiArmed(on, reason = '', source = 'SYS') {
  const p = state.permissions;
  if (on) {
    p.aiArmed = true;
    p.expiresAt = null;
    state.aiConfirmOpen = false;
    logEvent('AI 控制授权开启（不限时）', false, source);
    notify('warn', 'AI 控制已开启', `AI 可控制电源，设定上限 ${(p.aiMaxVrefMv / 1000).toFixed(2)} V；可随时在顶部授权条撤销`);
  } else {
    const was = p.aiArmed === true;
    p.aiArmed = false;
    p.expiresAt = null;
    state.aiConfirmOpen = false;
    if (was) {
      logEvent(`AI 控制授权关闭：${reason || '手动撤销'}`, false, source);
      notify('info', 'AI 控制已关闭', reason || '手动撤销');
    }
  }
  applyUiState();
  publishNow();
}

function disarmAi(reason, { cancelPending = true, source = 'SYS' } = {}) {
  if (cancelPending && commandBus) {
    commandBus.cancelPendingAI('NOT_ARMED', `AI 控制授权已关闭：${reason}`);
  }
  setAiArmed(false, reason, source);
}

let unloadHandled = false;
function handlePageUnload() {
  if (unloadHandled) return;
  unloadHandled = true;
  if (state.permissions.aiArmed) {
    state.permissions.aiArmed = false;
    state.permissions.expiresAt = null;
  }
  if (commandBus) commandBus.abortAll('DISCONNECTED', '页面已关闭');
  if (bridgeClient) bridgeClient.finalBeacon(buildSnapshot());
}

commandBus = new CommandBus({
  sendText: (cmd) => link.sendCommand(cmd),
  defaultTimeoutMs: 2000,
  getUploading: () => state.uploading === true,
  onAudit: (ev) => {
    const source = ev.origin === 'ai' ? 'AI' : (ev.origin === 'user' ? 'USER' : 'SYS');
    if (ev.phase === 'send') {
      logEvent(`命令 ${ev.command}`, false, source);
    } else {
      const flag = ev.userOverride ? ' [USER_OVERRIDE]' : '';
      logEvent(`${ev.command} -> ${ev.ok ? 'OK' : ev.error}${flag} (${ev.elapsedMs} ms)`, !ev.ok, source);
    }
  },
  onEvent: (name, detail) => {
    logEvent(`${name}: AI 请求 #${detail.id} ${detail.command} 执行期间用户执行 ${detail.by}`, false, 'SYS');
  },
});

bridgeClient = new BridgeClient({
  baseUrl: safeStorageGet('buck_bridge_url') || DEFAULT_BRIDGE_URL,
  pageVersion: PAGE_VERSION,
  getSnapshot: () => buildSnapshot(),
  onStatusChange: (st) => updateBridgeUi(st),
  onAudit: ({ source, text }) => logEvent(text, false, source),
  api: {
    getSamples: (params) => buildSamples(params),
    sendCommand: (cmd, opts) => {
      logConsole('sent', `> [AI] ${cmd}`);
      return commandBus.send(cmd, { origin: 'ai', timeoutMs: opts && opts.timeoutMs });
    },
    captureStatus: () => aiCaptureStatus(),
    captureDump: (timeoutMs) => aiCaptureDump(timeoutMs),
    captureGet: (params) => buildCaptureGet(params),
    captureSummary: () => buildCaptureSummary(),
    getExportNote: () => buildExportNote(),
  },
});

function handleLinkState(info) {
  const connected = !!(info && info.connected);
  const port = info && info.port ? info.port : null;
  state.connected = connected;
  state.portLabel = connected && port ? SerialLink.portLabel(port) : null;
  applyUiState();
  if (connected) {
    logEvent('串口已打开：115200-8-N-1，等待文本/二进制帧');
    notify('ok', '串口已连接', state.portLabel || '已授权串口');
    // 状态行不含 VREF，连接后自动查询一次 raw 刷新设定值（回复仍按普通文本日志显示）
    setTimeout(() => {
      if (link.isConnected()) sendCommand('raw', { silent: true });
    }, 0);
    clearWavePlaceholder();
    clearCapturePlaceholder();
    publishNow();
  } else {
    logEvent('串口已关闭');
    notify('info', '串口已断开', '控制已禁用，重新连接后才能操作');
    if (state.permissions.aiArmed) disarmAi('串口断开', { cancelPending: true, source: 'SYS' });
    if (commandBus) commandBus.abortAll('DISCONNECTED', '串口已断开');
    setUploadingUi(false);
    if (state.cap && state.cap.uploading) {
      state.cap = null;
      capChart.clear('连接断开，未完成捕获上传');
      capPlaceholderKey = null;
      $('capValidation').textContent = '连接断开：捕获上传未完成';
      $('capProgressText').textContent = '上传中断';
    } else {
      clearCapturePlaceholder();
    }
    state.streamMode = 0;
    state.captureState = 'IDLE';
    state.captureDone = null;
    state.lastStatusAt = 0;
    state.lastFrameAt = 0;
    state.recording = false;
    updateStreamStateUi();
    clearWavePlaceholder();
    applyUiState();
    publishNow();
  }
}

function resetSessionOnConnect() {
  protocol.reset();
  resetStreamBuffer(500);
  state.streamMode = 0;
  state.lastStatusLine = '';
  state.lastVrefMv = null;
  state.lastVMv = null;
  state.firmwareVersion = null;
  state.latestFrame = null;
  state.status = {
    state: null, fault: null, fc: null, retry: null, as: null, i0: null, iv: null,
    vg: null, ig: null, vMv: null, iMa: null, duty: null, ntcRaw: null,
  };
  state.captureState = 'IDLE';
  state.captureDone = null;
  state.recording = false;
  state.rec = { seq: [], time: [], v: [], i: [], d: [], vr: [], ir: [] };
  state.cap = null;
  state.capAxis = 'time';
  $('btnCapAxisTime').classList.add('active');
  $('btnCapAxisTime').setAttribute('aria-pressed', 'true');
  $('btnCapAxisIdx').classList.remove('active');
  $('btnCapAxisIdx').setAttribute('aria-pressed', 'false');
  state.diag = { txdrop: null, rxdrop: null, capdrop: null, tickloss: null, textdrop: null };
  state.drawFps = 0;
  state.framesDrawn = 0;
  $('stVersion').textContent = '--';
  $('fwVersion').textContent = '固件 --';
  $('fwVersion').title = '固件版本（来自启动横幅）';
  $('stState').textContent = '--';
  $('stState').classList.remove('fault');
  $('stFault').textContent = '--';
  $('stFault').classList.remove('fault');
  $('stFaultCount').textContent = '--';
  $('stRetry').textContent = '--';
  $('stAS').textContent = '--';
  $('stIV').textContent = '--';
  $('stI0').textContent = '--';
  $('stVG').textContent = '--';
  $('stIG').textContent = '--';
  $('stRaw').textContent = '--';
  $('dashV').textContent = '--';
  $('dashI').textContent = '--';
  $('dashP').textContent = '--';
  $('dashD').textContent = '--';
  $('dashVref').textContent = '--';
  $('dashTemp').textContent = '--';
  $('dashTemp').classList.remove('hot');
  $('dashSource').textContent = '--';
  $('dashSource').title = '';
  const kpiState = $('kpiState');
  if (kpiState) {
    kpiState.textContent = '运行 未知';
    kpiState.title = '设备运行态（等待固件状态）';
    setPill(kpiState, 'neutral');
  }
  const faultBanner = $('faultBanner');
  if (faultBanner) faultBanner.classList.add('hidden');
  const faultBannerText = $('faultBannerText');
  if (faultBannerText) faultBannerText.textContent = '';
  const faultStale = $('faultStale');
  if (faultStale) { faultStale.textContent = ''; faultStale.classList.add('hidden'); }
  state.capRawLine = 'CAP IDLE';
  const capRaw = $('capRaw');
  if (capRaw) capRaw.textContent = 'CAP IDLE';
  $('capMeta').textContent = '--';
  $('capProgress').style.width = '0%';
  const cv = $('capValidation');
  if (cv) { cv.textContent = '尚未上传捕获数据'; cv.classList.remove('error'); }
  $('capCursor').textContent = '光标读数：--';
  state.recStartedAt = 0;
  state.lastStatusAt = 0;
  state.lastFrameAt = 0;
  clearWavePlaceholder(true);
  clearCapturePlaceholder(true);
  updateStreamStateUi();
  updateDiagUi();
  applyUiState();
}

async function refreshPorts(selectPort = null) {
  try {
    const list = await link.listPorts();
    state.portList = list;
    const sel = $('portSelect');
    sel.innerHTML = '';
    const ph = document.createElement('option');
    ph.value = '';
    ph.textContent = list.length ? `已授权串口（${list.length}）` : '无已授权串口';
    sel.appendChild(ph);
    list.forEach((item, idx) => {
      const opt = document.createElement('option');
      opt.value = String(idx);
      opt.textContent = item.label;
      sel.appendChild(opt);
    });
    if (selectPort) {
      const idx = list.findIndex((x) => x.port === selectPort);
      if (idx >= 0) sel.value = String(idx);
    }
  } catch (err) {
    logEvent(`读取已授权串口失败：${err.message || err}`, true);
  }
}

async function connectPort(port) {
  if (!port) {
    logEvent('未选择串口', true);
    return;
  }
  try {
    resetSessionOnConnect();
    await link.connect(port);
  } catch (err) {
    const msg = err && err.message ? err.message : String(err);
    logConsole('err', `打开串口失败：${msg}`);
    logEvent(`打开串口失败：${msg}（排查：about://device-log）`, true);
    handleLinkState({ connected: false });
  }
}

function sendCommand(cmd, opts = {}) {
  const raw = cmd == null ? '' : String(cmd);
  if (!raw.trim()) {
    notify('err', '命令为空', '请输入要发送的命令');
    return Promise.resolve({ ok: false, error: 'INVALID_ARG', message: '空命令' });
  }
  if (!link.isConnected()) {
    logConsole('err', '串口未连接，无法发送命令');
    logEvent('串口未连接，无法发送命令', true);
    notify('err', `${raw.trim()} · 未发送`, '串口未连接：先在右上角连接串口');
    return Promise.resolve({ ok: false, error: 'DISCONNECTED', message: '串口未连接' });
  }
  const origin = opts.origin || 'user';
  const silent = opts.silent === true;
  const trimmed = raw.trim();
  const isUserSafety = origin === 'user' && (trimmed === 'stop' || trimmed === 'reset');
  logConsole('sent', `> ${trimmed}`);
  const p = commandBus.send(trimmed, { origin, ...opts });
  if (isUserSafety) {
    // 用户 stop/reset：CommandBus 已写优先命令并取消未发送的 AI 控制命令；此处同步撤销授权并上报
    disarmAi(`用户执行 ${trimmed}`, { cancelPending: false, source: 'USER' });
  }
  if (origin === 'user' && !silent) {
    p.then((res) => notifyCommandResult(res));
  }
  if (origin === 'user' && (trimmed === 'start' || trimmed === 'stop' || trimmed === 'reset')) {
    // 流期间固件暂停 1 Hz 状态行：状态类命令成功后立即查询一次状态，
    // 避免运行态胶囊 / 故障条 / 温度停留在命令执行前的旧值
    p.then((res) => {
      if (res.ok && link.isConnected()) sendCommand('stat', { silent: true });
    });
  }
  return p;
}

function stamp() {
  const d = new Date();
  const p = (n) => String(n).padStart(2, '0');
  return `${d.getFullYear()}${p(d.getMonth() + 1)}${p(d.getDate())}_${p(d.getHours())}${p(d.getMinutes())}${p(d.getSeconds())}`;
}

function downloadBlob(blob, filename) {
  const url = URL.createObjectURL(blob);
  const a = document.createElement('a');
  a.href = url;
  a.download = filename;
  document.body.appendChild(a);
  a.click();
  a.remove();
  setTimeout(() => URL.revokeObjectURL(url), 2000);
}

async function exportStreamCsv() {
  const rec = state.rec;
  const n = rec.seq.length;
  if (n === 0) {
    logEvent('没有可导出的实时流记录', true);
    logConsole('err', '没有可导出的实时流记录，请先开始记录');
    notify('err', '导出实时流 CSV 失败', '没有已记录的数据：先开启实时流并点击「开始记录」');
    return;
  }
  const parts = ['seq,pc_time_ms,V_mV,I_mA,D,V_raw,I_raw\n'];
  const CHUNK = 2000;
  for (let i = 0; i < n; i += CHUNK) {
    const end = Math.min(n, i + CHUNK);
    let s = '';
    for (let j = i; j < end; j++) {
      const vr = rec.vr[j] >= 0 ? rec.vr[j] : '';
      const ir = rec.ir[j] >= 0 ? rec.ir[j] : '';
      s += `${rec.seq[j]},${rec.time[j]},${rec.v[j]},${rec.i[j]},${rec.d[j]},${vr},${ir}\n`;
    }
    parts.push(s);
    await new Promise((resolve) => setTimeout(resolve, 0));
  }
  downloadBlob(new Blob(parts, { type: 'text/csv;charset=utf-8' }), `buck_stream_${stamp()}.csv`);
  logEvent(`已导出实时流 CSV：${n} 行`);
  notify('ok', '已导出实时流 CSV', `${n} 行`);
}

async function exportCaptureCsv() {
  const cap = state.cap;
  if (!cap || !cap.completed || cap.gotSamples === 0) {
    logEvent('没有可导出的完整捕获数据', true);
    notify('err', '导出捕获 CSV 失败', '查看器内没有已上传完成的捕获数据');
    return;
  }
  if (cap.missingSamples > 0) {
    logEvent('捕获数据缺块，无法导出完整 CSV', true);
    notify('err', '导出捕获 CSV 失败', `捕获缺 ${cap.missingBlocks} 块 / ${cap.missingSamples} 样本`);
    return;
  }
  const parts = ['index,time_rel_us,V_mV,I_mA\n'];
  const CHUNK = 2000;
  for (let i = 0; i < cap.n; i += CHUNK) {
    const end = Math.min(cap.n, i + CHUNK);
    let s = '';
    for (let j = i; j < end; j++) {
      const tUs = (j - cap.trigIndex) * cap.samplePeriodUs;
      s += `${j},${tUs},${cap.vMv[j]},${cap.iMa[j]}\n`;
    }
    parts.push(s);
    await new Promise((resolve) => setTimeout(resolve, 0));
  }
  downloadBlob(new Blob(parts, { type: 'text/csv;charset=utf-8' }),
    `buck_capture_${cap.trig}_${cap.n}_${stamp()}.csv`);
  logEvent(`已导出捕获 CSV：${cap.n} 行`);
  notify('ok', '已导出捕获 CSV', `${cap.n} 行`);
}

function wireUi() {
  $('btnConnectNew').addEventListener('click', async () => {
    try {
      const port = await link.requestPort();
      await refreshPorts(port);
      await connectPort(port);
    } catch (err) {
      const msg = err && err.message ? err.message : String(err);
      if (err && err.name === 'NotFoundError') {
        logEvent('用户取消了串口选择');
      } else {
        logEvent(`requestPort 失败：${msg}`, true);
        notify('err', '授权串口失败', msg);
      }
    }
  });

  $('btnConnectSelected').addEventListener('click', async () => {
    const idx = parseInt($('portSelect').value, 10);
    if (!Number.isFinite(idx) || !state.portList[idx]) {
      logEvent('请先在已授权串口列表中选择端口，或点击「授权新串口」', true);
      notify('warn', '未选择串口', '在下拉列表中选择已授权串口，或点击「授权新串口」');
      return;
    }
    await connectPort(state.portList[idx].port);
  });

  $('btnDisconnect').addEventListener('click', async () => {
    try {
      await link.disconnect();
    } catch (err) {
      logEvent(`断开失败：${err.message || err}`, true);
      notify('err', '断开串口失败', err && err.message ? err.message : String(err));
    }
  });

  document.querySelectorAll('[data-cmd]').forEach((btn) => {
    btn.addEventListener('click', () => sendCommand(btn.getAttribute('data-cmd')));
  });

  // 设定电压：范围校验就地标红、回车提交、±100 mV 步进、快捷档
  const setInput = $('setInput');
  const setError = $('setError');
  const showSetError = (msg) => {
    if (setError) {
      setError.textContent = msg || '';
      setError.classList.toggle('hidden', !msg);
    }
    if (setInput) setInput.classList.toggle('invalid', !!msg);
  };
  const readSetValue = () => {
    const raw = setInput ? setInput.value.trim() : '';
    if (!/^-?\d+$/.test(raw)) return { ok: false, message: '请输入整数毫伏值（3300–5000）' };
    const v = parseInt(raw, 10);
    if (v < 3300 || v > 5000) {
      return { ok: false, message: `超出 3300–5000 mV：固件会钳位到边界，请改成范围内数值` };
    }
    return { ok: true, value: v };
  };
  const submitSet = () => {
    const r = readSetValue();
    if (!r.ok) {
      logEvent(`set 参数非法：${r.message}`, true);
      showSetError(r.message);
      notify('err', '设定电压未发送', r.message);
      return;
    }
    showSetError('');
    sendCommand(`set ${r.value}`);
  };
  $('btnSet').addEventListener('click', submitSet);
  if (setInput) {
    setInput.addEventListener('keydown', (ev) => {
      if (ev.key === 'Enter') {
        ev.preventDefault();
        submitSet();
      }
    });
    setInput.addEventListener('input', () => {
      const r = readSetValue();
      showSetError(r.ok ? '' : r.message);
    });
  }
  const stepSet = (delta) => {
    if (!setInput) return;
    const cur = parseInt(setInput.value, 10);
    const base = Number.isFinite(cur) ? cur : 5000;
    setInput.value = String(Math.max(3300, Math.min(5000, base + delta)));
    showSetError('');
  };
  $('btnSetDown').addEventListener('click', () => stepSet(-100));
  $('btnSetUp').addEventListener('click', () => stepSet(100));
  document.querySelectorAll('.chip[data-set]').forEach((chip) => {
    chip.addEventListener('click', () => {
      if (!setInput) return;
      setInput.value = chip.getAttribute('data-set');
      showSetError('');
      submitSet();
    });
  });

  $('btnCapArm').addEventListener('click', () => {
    sendCommand(`cap arm ${$('capTrig').value} 20k`);
  });
  $('btnCapDump').addEventListener('click', () => sendCommand('cap dump'));
  $('btnCapAbort').addEventListener('click', () => sendCommand('cap abort'));

  // 通道显隐：只保留暗屏图例点击一个入口（卡头不再重复放橙色选中态）
  const toggleChannel = (kind) => {
    if (kind === 'v') state.showV = !state.showV;
    else state.showI = !state.showI;
    updateChannelUi();
    state.dirtyWave = true;
  };
  const bindLegendToggle = (legendId, kind) => {
    const lg = $(legendId);
    if (!lg) return;
    lg.addEventListener('click', () => toggleChannel(kind));
    lg.addEventListener('keydown', (ev) => {
      if (ev.key === 'Enter' || ev.key === ' ') {
        ev.preventDefault();
        toggleChannel(kind);
      }
    });
  };
  bindLegendToggle('waveLegendV', 'v');
  bindLegendToggle('waveLegendI', 'i');

  const setWindow = (sec) => {
    state.waveWindowSec = sec;
    $('btnWin10').classList.toggle('active', sec === 10);
    $('btnWin10').setAttribute('aria-pressed', sec === 10 ? 'true' : 'false');
    $('btnWin30').classList.toggle('active', sec === 30);
    $('btnWin30').setAttribute('aria-pressed', sec === 30 ? 'true' : 'false');
    $('waveWindowLabel').textContent = String(sec);
    state.dirtyWave = true;
    if (state.ring.count === 0) clearWavePlaceholder();
  };
  $('btnWin10').addEventListener('click', () => setWindow(10));
  $('btnWin30').addEventListener('click', () => setWindow(30));

  const setCapAxis = (axis) => {
    state.capAxis = axis;
    $('btnCapAxisTime').classList.toggle('active', axis === 'time');
    $('btnCapAxisTime').setAttribute('aria-pressed', axis === 'time' ? 'true' : 'false');
    $('btnCapAxisIdx').classList.toggle('active', axis === 'idx');
    $('btnCapAxisIdx').setAttribute('aria-pressed', axis === 'idx' ? 'true' : 'false');
    renderCaptureChart();
  };
  $('btnCapAxisTime').addEventListener('click', () => setCapAxis('time'));
  $('btnCapAxisIdx').addEventListener('click', () => setCapAxis('idx'));

  $('btnViewLive').addEventListener('click', () => setWaveView('live'));
  $('btnViewCap').addEventListener('click', () => setWaveView('cap'));

  // 录制：单一开关 + 实时摘要
  $('btnRecToggle').addEventListener('click', () => {
    if (state.recording) {
      state.recording = false;
      logEvent(`停止记录实时流 CSV，共 ${state.rec.seq.length} 帧`);
      notify('ok', '已停止记录', `${state.rec.seq.length} 帧，可导出实时流 CSV`);
    } else {
      state.rec = { seq: [], time: [], v: [], i: [], d: [], vr: [], ir: [] };
      state.recording = true;
      state.recStartedAt = performance.now();
      logEvent('开始记录实时流 CSV');
      notify('info', '开始记录', '再次点击停止记录后即可导出 CSV');
    }
    updateRecSummary();
    applyUiState();
  });
  $('btnRecExport').addEventListener('click', exportStreamCsv);
  $('btnCapCsv').addEventListener('click', exportCaptureCsv);

  $('btnClearLog').addEventListener('click', () => { $('consoleLog').innerHTML = ''; });
  $('btnClearEvent').addEventListener('click', () => { $('eventLog').innerHTML = ''; });
  $('eventFilter').addEventListener('change', applyEventFilter);

  const sendFromInput = () => {
    const input = $('cmdInput');
    const cmd = input.value.trim();
    if (!cmd) return;
    sendCommand(cmd);
    input.value = '';
  };
  $('btnCmdSend').addEventListener('click', sendFromInput);
  $('cmdInput').addEventListener('keydown', (ev) => {
    if (ev.key === 'Enter') {
      ev.preventDefault();
      sendFromInput();
    }
  });

  $('btnBridgeApply').addEventListener('click', () => {
    const url = ($('bridgeUrl').value || DEFAULT_BRIDGE_URL).trim().replace(/\/+$/, '');
    safeStorageSet('buck_bridge_url', url);
    bridgeClient.configure({ baseUrl: url });
    logEvent(`AI 桥配置已更新（地址 ${url}）`, false, 'SYS');
    notify('info', '已保存桥地址', '正在重新连接本地桥');
    updateBridgeUi(bridgeClient.status);
  });
  $('btnBridgeRetry').addEventListener('click', () => {
    bridgeClient.reconnect();
    notify('info', '正在重连本地桥', bridgeClient.baseUrl || '');
  });
  $('btnBridgeTakeover').addEventListener('click', () => {
    bridgeClient.reconnect();
    notify('info', '正在重新接管', '本页将重新向桥注册为活动页面');
  });

  // AI 授权：开启前做一次轻量确认（列出可执行命令类别），撤销立即生效
  $('btnAiArm').addEventListener('click', () => {
    const armed = state.permissions.aiArmed === true;
    if (armed) {
      disarmAi('用户点击撤销', { cancelPending: true, source: 'USER' });
      return;
    }
    state.aiConfirmOpen = true;
    applyUiState();
  });
  $('btnAiConfirm').addEventListener('click', () => setAiArmed(true, '', 'USER'));
  $('btnAiCancel').addEventListener('click', () => {
    state.aiConfirmOpen = false;
    applyUiState();
  });
  $('btnAiRevoke').addEventListener('click', () => {
    disarmAi('用户在授权条撤销', { cancelPending: true, source: 'USER' });
  });

  $('aiMaxVref').addEventListener('change', () => {
    let v = parseInt($('aiMaxVref').value, 10);
    if (!Number.isFinite(v)) v = 5000;
    v = Math.max(3300, Math.min(5000, v));
    $('aiMaxVref').value = String(v);
    state.permissions.aiMaxVrefMv = v;
    logEvent(`AI 电压上限设为 ${v} mV（仅限制 AI 的 set 目标，固件 3300~5000 钳位不变）`, false, 'SYS');
    applyUiState();
    publishNow();
  });
}

function animationLoop(now) {
  requestAnimationFrame(animationLoop);
  if (document.hidden) return;
  if (state.dirtyWave && (now - state.lastWaveDrawTime) >= 32) {
    // 刷新限 ~30 fps；状态面板更新按 250 ms 节流
    state.lastWaveDrawTime = now;
    state.dirtyWave = false;
    drawRealtimeChart();
    state.framesDrawn++;
  }
  if (now - state.lastUiUpdate >= 250) {
    state.lastUiUpdate = now;
    updateDiagUi();
    updateFreshnessUi();
    if (state.recording) updateRecSummary();
  }
  if (now - state.lastFpsUpdate >= 1000) {
    const dt = now - state.lastFpsUpdate;
    state.drawFps = (state.framesDrawn * 1000) / dt;
    state.framesDrawn = 0;
    state.lastFpsUpdate = now;
    updateDiagUi();
  }
}

/* ---------- 示波屏高度：外壳固定，内容区吃掉剩余高度（Betaflight/QGC 式单窗外壳） ---------- */

/* 可用高度 = 视口 − 顶栏/读数条 − 布局内边距 − 诊断抽屉摘要 − 页脚。
   示波屏直接取这个值：页面高度恒等于视口，不会出现"一页放不下"或底部空白；
   左操作台分到的高度不足时在面板内滚动（底部渐隐），而不是把波形压扁。 */
const STAGE_MIN = 360;

let stageDrawerH = 0;

function syncStageHeight() {
  const layout = document.querySelector('.layout');
  const drawer = $('diagDrawer');
  const foot = document.querySelector('.foot');
  if (!layout || !drawer || !foot) return;
  const cs = getComputedStyle(layout);
  const padT = parseFloat(cs.paddingTop) || 0;
  const padB = parseFloat(cs.paddingBottom) || 0;
  /* 诊断抽屉展开时页面允许滚动，不再据此压缩波形高度 */
  if (!drawer.open) stageDrawerH = drawer.offsetHeight + 10;
  const chrome = layout.offsetTop + padT + padB + stageDrawerH + foot.offsetHeight;
  const root = document.documentElement;
  const h = Math.max(STAGE_MIN, root.clientHeight - chrome - 2);
  const cur = parseFloat(getComputedStyle(root).getPropertyValue('--stage-h'));
  if (Math.abs(cur - h) >= 1.5) root.style.setProperty('--stage-h', `${h}px`);
  /* 左栏内容高于分到的高度时给底部渐隐，提示面板内还能滚动 */
  updateLeftScrollHint();
  requestAnimationFrame(updateLeftScrollHint);
}

function updateLeftScrollHint() {
  const left = document.querySelector('.col.left');
  if (!left) return;
  left.classList.toggle('is-scroll', left.scrollHeight > left.clientHeight + 2);
}

function watchStageHeight() {
  syncStageHeight();
  window.addEventListener('resize', syncStageHeight);
  const drawer = $('diagDrawer');
  if (drawer) drawer.addEventListener('toggle', syncStageHeight);
  if (typeof ResizeObserver === 'undefined') return;
  const ro = new ResizeObserver(() => {
    syncStageHeight();
    updateLeftScrollHint();
  });
  /* AI 授权条 / 故障条 / 顶栏换行改变吸顶区高度；左栏分组随紧凑密度/内容变化 */
  const watched = [
    document.querySelector('.sticky-head'),
    document.querySelector('.kpi-strip'),
    ...document.querySelectorAll('.col.left .group'),
  ];
  watched.forEach((el) => { if (el) ro.observe(el); });
}

async function init() {
  wireUi();
  // AI 桥控件初始值（仅桥地址持久化，无需鉴权输入）
  $('bridgeUrl').value = bridgeClient.baseUrl || DEFAULT_BRIDGE_URL;
  $('aiMaxVref').value = String(state.permissions.aiMaxVrefMv);
  updateChannelUi();
  updateBridgeUi(bridgeClient.status);
  bridgeClient.start();
  window.addEventListener('pagehide', handlePageUnload);
  window.addEventListener('beforeunload', handlePageUnload);
  document.addEventListener('visibilitychange', () => {
    state.lastFpsUpdate = performance.now();
    state.framesDrawn = 0;
    updateDiagUi();
  });
  if (!SerialLink.isSupported()) {
    $('unsupportedHint').classList.remove('hidden');
    $('btnConnectNew').disabled = true;
    $('btnConnectSelected').disabled = true;
    logEvent('浏览器不支持 Web Serial API（请用桌面 Chrome/Edge ≥89，localhost 或 HTTPS）', true);
    notify('err', '浏览器不支持 Web Serial', '请使用桌面版 Chrome / Edge（≥89），并通过 localhost 或 HTTPS 访问');
  } else {
    await refreshPorts();
    navigator.serial.addEventListener('connect', () => refreshPorts());
    navigator.serial.addEventListener('disconnect', (ev) => {
      refreshPorts();
      if (link.port && ev.target === link.port) {
        logEvent('串口设备已移除，自动释放端口', true);
        notify('err', '串口设备已移除', '已自动释放端口并禁用控制');
        link.disconnect().catch((err) => logEvent(`断开清理失败：${err.message || err}`, true));
      }
    });
  }
  updateDiagUi();
  updateVrefUi();
  updateStreamStateUi();
  updateFreshnessUi();
  applyUiState();
  clearWavePlaceholder(true);
  clearCapturePlaceholder(true);
  watchStageHeight();
  setWaveView('live', { force: true });
  requestAnimationFrame(animationLoop);
}

init();
