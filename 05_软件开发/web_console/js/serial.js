/* Web Serial 生命周期封装：
 * - requestPort 由用户手势触发；getPorts 列出已授权端口；
 * - 嵌套 while(port.readable) + 读循环 try/catch + finally releaseLock；
 * - 关闭顺序：停止标志 → reader.cancel() → 有界等待读循环 → 释放锁 → port.close()；
 * - 单一 writer + 一条串行写入队列，禁止并发 getWriter()。 */

export class SerialLink {
  constructor({ onData, onStateChange, onError, onLog } = {}) {
    this.onData = onData || (() => {});
    this.onStateChange = onStateChange || (() => {});
    this.onError = onError || (() => {});
    this.onLog = onLog || (() => {});
    this.port = null;
    this.reader = null;
    this.writer = null;
    this.closing = false;
    this._readLoopPromise = null;
    this._writeChain = Promise.resolve();
    this._unexpectedClosing = false;
    this._disconnectPromise = null;
  }

  static isSupported() {
    return typeof navigator !== 'undefined' && 'serial' in navigator;
  }

  static portLabel(port, index = 0) {
    try {
      const info = port.getInfo ? port.getInfo() : {};
      if (info.usbVendorId != null || info.usbProductId != null) {
        const vid = info.usbVendorId != null ? info.usbVendorId.toString(16).padStart(4, '0').toUpperCase() : '????';
        const pid = info.usbProductId != null ? info.usbProductId.toString(16).padStart(4, '0').toUpperCase() : '????';
        return `USB VID:PID ${vid}:${pid}`;
      }
    } catch (_) { /* ignore */ }
    return `已授权串口 ${index + 1}`;
  }

  async listPorts() {
    if (!SerialLink.isSupported()) return [];
    const ports = await navigator.serial.getPorts();
    return ports.map((port, i) => ({ port, label: SerialLink.portLabel(port, i) }));
  }

  async requestPort() {
    if (!SerialLink.isSupported()) throw new Error('浏览器不支持 Web Serial API');
    return navigator.serial.requestPort();
  }

  isConnected() {
    return !!this.port && this.writer !== null && this.port.readable !== null && !this.closing;
  }

  async connect(port) {
    if (!port) throw new Error('未选择串口');
    if (this.port) await this.disconnect();
    this.closing = false;
    this._unexpectedClosing = false;
    await port.open({
      baudRate: 115200,
      dataBits: 8,
      stopBits: 1,
      parity: 'none',
      flowControl: 'none',
      bufferSize: 4096,
    });
    this.port = port;
    try {
      this.writer = port.writable.getWriter();
    } catch (err) {
      try { await port.close(); } catch (_) { /* ignore */ }
      this.port = null;
      throw err;
    }
    this._readLoopPromise = this._readLoop(port)
      .then(() => {
        if (!this.closing && !this._unexpectedClosing) {
          this._handleUnexpectedClose(port);
        }
      })
      .catch((err) => {
        if (!this.closing) this.onError(err, 'read');
        if (!this.closing && !this._unexpectedClosing) {
          this._handleUnexpectedClose(port);
        }
      });
    this.onStateChange({ connected: true, port });
  }

  async _readLoop(port) {
    while (port.readable) {
      let reader = null;
      try {
        reader = port.readable.getReader();
        this.reader = reader;
        while (true) {
          const { value, done } = await reader.read();
          if (done) break;
          if (value && value.length && !this.closing) this.onData(value);
        }
      } catch (err) {
        // 非致命错误（如帧错误/校验错误）后浏览器会重建 ReadableStream，继续外层循环；
        // 致命错误（USB 拔出）时 port.readable 变为 null，外层结束。
        if (!this.closing) this.onError(err, 'read');
      } finally {
        if (reader) {
          try { reader.releaseLock(); } catch (_) { /* ignore */ }
        }
        if (this.reader === reader) this.reader = null;
      }
    }
  }

  _handleUnexpectedClose(port) {
    if (this._unexpectedClosing) return;
    this._unexpectedClosing = true;
    this.onLog('串口读循环已结束（可能设备被拔出），正在清理端口');
    this.disconnect().catch((err) => this.onError(err, 'cleanup')).finally(() => {
      this._unexpectedClosing = false;
    });
  }

  async disconnect() {
    if (this._disconnectPromise) return this._disconnectPromise;
    this._disconnectPromise = this._doDisconnect().finally(() => {
      this._disconnectPromise = null;
    });
    return this._disconnectPromise;
  }

  async _doDisconnect() {
    const port = this.port;
    if (!port) {
      this.onStateChange({ connected: false, port: null });
      return;
    }
    this.closing = true;
    const reader = this.reader;

    if (port.readable !== null && reader) {
      try { await reader.cancel(); } catch (err) { this.onError(err, 'cancel'); }
    }

    let loopTimedOut = false;
    if (this._readLoopPromise) {
      const loop = this._readLoopPromise;
      let timer = null;
      const timeout = new Promise((resolve) => {
        timer = setTimeout(() => {
          loopTimedOut = true;
          resolve();
        }, 1000);
      });
      await Promise.race([loop.catch(() => {}), timeout]);
      if (timer !== null) clearTimeout(timer);
      if (loopTimedOut) {
        this.onError(new Error('读循环关闭超时（可能有挂起的 ReadableStream 读取）'), 'close-timeout');
      }
      if (!loopTimedOut) this._readLoopPromise = null;
    }

    let readerKept = false;
    if (this.reader) {
      try { this.reader.releaseLock(); } catch (err) {
        readerKept = loopTimedOut;
        this.onError(err, 'release-reader');
      }
      if (!readerKept) this.reader = null;
    }
    if (this.writer) {
      try { this.writer.releaseLock(); } catch (err) {
        this.onError(err, 'release-writer');
      }
      this.writer = null;
    }

    let closeFailed = false;
    try {
      if (port.readable !== null || port.writable !== null) {
        await port.close();
      }
    } catch (err) {
      closeFailed = true;
      // 设备已拔出时 port.close() 可能 reject：记录错误并清理本地引用，不阻塞
      this.onError(err, 'close');
    }

    // 超时且仍有挂起读取/关闭失败时保留相关引用供后续排查，但连接状态对外视为断开
    if (!readerKept) this.reader = null;
    this.port = closeFailed ? port : null;
    this.closing = false;
    if (!loopTimedOut) this._readLoopPromise = null;
    this._writeChain = Promise.resolve();
    this.onStateChange({ connected: false, port: null, closeFailed, loopTimedOut });
  }

  sendText(text) {
    if (!this.port || !this.writer) {
      return Promise.reject(new Error('串口未连接'));
    }
    const data = new TextEncoder().encode(text);
    const job = this._writeChain.then(async () => {
      if (!this.port || !this.writer) throw new Error('串口已断开');
      await this.writer.write(data);
    });
    this._writeChain = job.catch(() => {});
    return job;
  }

  sendCommand(cmd) {
    const s = String(cmd || '').replace(/[\r\n]+$/g, '').trim();
    if (!s) return Promise.reject(new Error('空命令'));
    return this.sendText(s + '\r\n');
  }
}
