/* 串口协议解析：文本行 + 自描述二进制帧（A5 5A / A5 5C / A5 5B）字节状态机。
 * 二进制帧数据不按文本解释；CRC 失败丢弃当前帧并从下一字节重扫。
 * 不依赖当前模式，页面刷新/重连后可直接按同步字恢复解析。 */

export const SYNC0 = 0xA5;
export const TYPE_500 = 0x5A;   // 16 B 全量帧
export const TYPE_1000 = 0x5C;  // 10 B 紧凑帧
export const TYPE_CAPTURE = 0x5B; // 捕获块

export function crc16CcittFalse(data, start = 0, end = data.length) {
  let crc = 0xFFFF;
  for (let i = start; i < end; i++) {
    crc ^= (data[i] & 0xFF) << 8;
    for (let b = 0; b < 8; b++) {
      if (crc & 0x8000) {
        crc = ((crc << 1) ^ 0x1021) & 0xFFFF;
      } else {
        crc = (crc << 1) & 0xFFFF;
      }
    }
  }
  return crc & 0xFFFF;
}

export function crc8Poly07(data, start = 0, end = data.length) {
  let crc = 0x00;
  for (let i = start; i < end; i++) {
    crc ^= data[i] & 0xFF;
    for (let b = 0; b < 8; b++) {
      if (crc & 0x80) {
        crc = ((crc << 1) ^ 0x07) & 0xFF;
      } else {
        crc = (crc << 1) & 0xFF;
      }
    }
  }
  return crc & 0xFF;
}

function u16le(data, off) {
  return (data[off] | (data[off + 1] << 8)) & 0xFFFF;
}

export class ProtocolParser {
  constructor() {
    this.onLine = null;
    this.onFrame = null;
    this.onCaptureBegin = null;
    this.onCaptureBlock = null;
    this.onCaptureDone = null;
    this.onCaptureEnd = null;
    this.onCrcError = null;
    this.reset();
  }

  reset() {
    this._buf = new Uint8Array(0);
    this._text = [];
    this._resync = false;
    this._seqPaused = false;
    this._seqBasePending = true;
    this._lastSeq = null;
    this._captureActive = false;
    this.stats = {
      frames: 0,
      frames500: 0,
      frames1000: 0,
      crcErrors: 0,
      seqJumps: 0,
      seqLost: 0,
      textLines: 0,
      captureBlocks: 0,
    };
  }

  resetSeqBaseline() {
    this._seqBasePending = true;
  }

  setSeqPaused(paused) {
    this._seqPaused = !!paused;
    if (!paused) {
      this._seqBasePending = true;
    }
  }

  feed(chunk) {
    if (!chunk || chunk.length === 0) return;
    const merged = new Uint8Array(this._buf.length + chunk.length);
    merged.set(this._buf, 0);
    merged.set(chunk, this._buf.length);
    this._buf = merged;
    this._process();
  }

  _emitLine(line) {
    if (!line) return;
    this.stats.textLines++;
    this._handleControlLine(line);
    if (this.onLine) this.onLine(line);
  }

  _handleControlLine(line) {
    // 捕获上传区间暂停序号统计；解析 CAP 结构行并通知上层
    if (line.startsWith('CAP BEGIN ')) {
      const m = line.match(/^CAP BEGIN (\d+) (\S+) (\S+)/);
      this._captureActive = true;
      this.setSeqPaused(true);
      if (m && this.onCaptureBegin) {
        this.onCaptureBegin({ n: parseInt(m[1], 10), rate: m[2], trig: m[3] });
      }
    } else if (line === 'CAP END') {
      this._captureActive = false;
      this.setSeqPaused(false);
      this._seqBasePending = true;
      if (this.onCaptureEnd) this.onCaptureEnd();
    } else if (line.startsWith('CAP DONE ')) {
      const m = line.match(/^CAP DONE (\d+) (\S+) (\S+)/);
      if (m && this.onCaptureDone) {
        this.onCaptureDone({ n: parseInt(m[1], 10), rate: m[2], trig: m[3] });
      }
    } else if (line.startsWith('OK STREAM ')) {
      this.resetSeqBaseline();
    }
  }

  _process() {
    const buf = this._buf;
    let pos = 0;
    while (pos < buf.length) {
      const b = buf[pos];
      if (b === SYNC0) {
        if (pos + 1 >= buf.length) break;
        const type = buf[pos + 1];
        if (type === TYPE_500 || type === TYPE_1000) {
          const need = type === TYPE_500 ? 16 : 10;
          if (pos + need > buf.length) break;
          const frame = buf.subarray(pos, pos + need);
          const ok = type === TYPE_500
            ? crc16CcittFalse(frame, 2, 14) === u16le(frame, 14)
            : crc8Poly07(frame, 2, 9) === frame[9];
          if (ok) {
            this._resync = false;
            pos += need;
            this._handleTelemetryFrame(frame, type);
            continue;
          }
          this.stats.crcErrors++;
          if (this.onCrcError) this.onCrcError('telemetry', frame.slice());
          this._resync = true;
          pos += 1; // 丢弃当前帧并从下一字节重扫
          continue;
        }
        if (type === TYPE_CAPTURE) {
          if (pos + 5 > buf.length) break;
          const len = buf[pos + 4];
          if (len < 1 || len > 32) {
            this._resync = true;
            pos += 1;
            continue;
          }
          const need = 7 + 4 * len;
          if (pos + need > buf.length) break;
          const frame = buf.subarray(pos, pos + need);
          const ok = crc16CcittFalse(frame, 2, 5 + 4 * len) === u16le(frame, 5 + 4 * len);
          if (ok) {
            this._resync = false;
            pos += need;
            this._handleCaptureBlock(frame, len);
            continue;
          }
          this.stats.crcErrors++;
          if (this.onCrcError) this.onCrcError('capture', frame.slice());
          this._resync = true;
          pos += 1;
          continue;
        }
        // 0xA5 后不是已知类型：按噪声丢弃一个字节再扫描
        pos += 1;
        continue;
      }

      if (this._resync) {
        if (b === 0x0A) this._resync = false;
        pos += 1;
        continue;
      }

      if (b === 0x0A) {
        let s = '';
        const arr = this._text;
        let end = arr.length;
        if (end > 0 && arr[end - 1] === 0x0D) end--;
        for (let i = 0; i < end; i++) s += String.fromCharCode(arr[i]);
        this._text = [];
        pos += 1;
        this._emitLine(s);
        continue;
      }
      if (b !== 0x0D && b < 0x80) {
        if (this._text.length < 512) this._text.push(b);
        else this._text = [];
      }
      pos += 1;
    }
    if (pos > 0) this._buf = buf.slice(pos);
  }

  _handleTelemetryFrame(frame, type) {
    this.stats.frames++;
    if (type === TYPE_500) this.stats.frames500++;
    else this.stats.frames1000++;
    // 500 Hz 全量帧：offset 3 = SEQ；1000 Hz 紧凑帧：offset 2 = SEQ
    const seq = (type === TYPE_500) ? frame[3] : frame[2];
    let lost = 0;
    if (!this._seqPaused) {
      if (this._seqBasePending || this._lastSeq === null) {
        this._seqBasePending = false;
        this._lastSeq = seq;
      } else {
        const delta = (seq - ((this._lastSeq + 1) & 0xFF)) & 0xFF;
        if (delta !== 0) {
          this.stats.seqJumps++;
          if (delta < 128) {
            lost = delta;
            this.stats.seqLost += delta;
          } else {
            lost = 1;
            this.stats.seqLost += 1;
          }
        }
        this._lastSeq = seq;
      }
    }
    if (type === TYPE_500) {
      const data = {
        type: 'full500',
        rate: 500,
        seq,
        vMv: u16le(frame, 4),
        iMa: u16le(frame, 6),
        duty: u16le(frame, 8),
        vRaw: u16le(frame, 10),
        iRaw: u16le(frame, 12),
        seqLost: lost,
      };
      if (this.onFrame) this.onFrame(data);
    } else {
      const data = {
        type: 'compact1000',
        rate: 1000,
        seq,
        vMv: u16le(frame, 3),
        iMa: u16le(frame, 5),
        duty: u16le(frame, 7),
        vRaw: null,
        iRaw: null,
        seqLost: lost,
      };
      if (this.onFrame) this.onFrame(data);
    }
  }

  _handleCaptureBlock(frame, len) {
    this.stats.captureBlocks++;
    const offset = u16le(frame, 2);
    const samples = new Array(len);
    for (let i = 0; i < len; i++) {
      const off = 5 + 4 * i;
      samples[i] = {
        vMv: u16le(frame, off),
        iMa: u16le(frame, off + 2),
      };
    }
    if (this.onCaptureBlock) this.onCaptureBlock({ offset, len, samples });
  }
}
