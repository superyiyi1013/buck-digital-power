/* 波形图封装：本地 vendored uPlot 1.6.32（MIT，vendor/uplot.min.js + uplot.min.css）。
 * - 实时流（decimate=true）：相对时间轴、左右 Y 轴同分割对齐 + niceRange 自适应小数位/最小跨度、
 *   均值线 + min/max 半透明包络带、设定值线、Tooltip、图例由页面 HTML 提供；
 * - 捕获查看器（decimate=false）：2048/3072 点全量绘制、光标读数按原始索引、TRIG 标记；
 * - 不使用 CDN；未加载到 uPlot 时显示明确提示而不是静默失败。 */

import { niceRange, formatTick, formatXTick, decimateToBuckets } from './chart_math.js';

export const CHART_COLORS = {
  screen: '#111418',
  v: '#5CC8F2',
  i: '#FFB454',
  iOrange: '#C2410C',
  trig: '#FF6B5E',
  text: '#E7E9EB',
  axis: '#7E8A95',
  grid: '#222A31',
};

const KIND_CONFIG = {
  v: { minSpan: 0.04, clampMin: 0, unit: 'V' },
  i: { minSpan: 0.02, clampMin: 0, unit: 'A' },
};

function hexToRgba(hex, alpha) {
  const m = /^#([0-9a-f]{6})$/i.exec(String(hex || ''));
  if (!m) return `rgba(92,200,242,${alpha})`;
  const n = parseInt(m[1], 16);
  return `rgba(${(n >> 16) & 255},${(n >> 8) & 255},${n & 255},${alpha})`;
}

export class UplotChart {
  constructor(container, options = {}) {
    this.container = container;
    this.options = options;
    this.onCursor = options.onCursor || null;
    this.xUnit = options.xUnit || 's';
    this.decimate = options.decimate !== false;
    this.tooltipEnabled = options.tooltip === true;
    this.placeholder = options.placeholder || '暂无数据';
    this.markerX = null;
    this.markerLabel = 'TRIG';
    this.xRange = null;
    this.setpoint = null;
    this.u = null;
    this._sig = '';
    this._orig = null;
    this._plot = null;
    this._ranges = { y: null, y2: null };
    this._bands = [];
    this._lastCursor = -1;
    this._markerEl = null;
    this._setpointEl = null;
    this._tooltipEl = null;
    this._placeholderAction = null;

    this.container.innerHTML = '';
    this.container.style.position = 'relative';
    this.host = document.createElement('div');
    this.host.className = 'chart-host-inner';
    this.host.style.width = '100%';
    this.host.style.height = '100%';
    this.container.appendChild(this.host);

    this.placeholderEl = document.createElement('div');
    this.placeholderEl.className = 'chart-placeholder';
    const textEl = document.createElement('span');
    textEl.className = 'placeholder-text';
    const btnEl = document.createElement('button');
    btnEl.type = 'button';
    btnEl.className = 'placeholder-action hidden';
    this.placeholderEl.appendChild(textEl);
    this.placeholderEl.appendChild(btnEl);
    this.container.appendChild(this.placeholderEl);
    btnEl.addEventListener('click', (ev) => {
      ev.preventDefault();
      const action = this._placeholderAction;
      if (action && typeof action.onAction === 'function') action.onAction();
    });
    this._showPlaceholder(this.placeholder, null);

    this._ro = null;
    if (typeof ResizeObserver !== 'undefined') {
      this._ro = new ResizeObserver(() => this._handleResize());
      this._ro.observe(this.host);
    } else {
      window.addEventListener('resize', () => this._handleResize());
    }
  }

  _containerSize() {
    const rect = this.host.getBoundingClientRect();
    return {
      width: Math.max(240, Math.floor(rect.width || 600)),
      height: Math.max(140, Math.floor(rect.height || 260)),
    };
  }

  _handleResize() {
    if (!this.u) return;
    /* 视图切换时面板可能 display:none（尺寸为 0），此时不重排，等重新显示再量 */
    const rect = this.host.getBoundingClientRect();
    if (rect.width < 1 || rect.height < 1) return;
    const { width, height } = this._containerSize();
    try {
      this.u.setSize({ width, height });
    } catch (_) { /* ignore */ }
  }

  /* 面板由隐藏恢复显示后主动重排一次（ResizeObserver 之外的兜底） */
  refresh() {
    this._handleResize();
  }

  _showPlaceholder(message, action = null) {
    const textEl = this.placeholderEl.querySelector('.placeholder-text');
    const btn = this.placeholderEl.querySelector('.placeholder-action');
    if (textEl) textEl.textContent = message || '';
    const hasAction = !!(action && action.label);
    if (btn) {
      if (hasAction) {
        btn.textContent = action.label;
        btn.classList.remove('hidden');
        btn.disabled = false;
      } else {
        btn.textContent = '';
        btn.classList.add('hidden');
      }
    }
    this._placeholderAction = hasAction ? action : null;
    this.placeholderEl.style.display = 'flex';
    this.host.style.visibility = 'hidden';
    /* 空态标记（外层 .chart-wrap 用），供样式区分占位状态 */
    const wrap = this.container.parentElement;
    if (wrap && wrap.classList) wrap.classList.add('is-empty');
  }

  _hidePlaceholder() {
    this.placeholderEl.style.display = 'none';
    this.host.style.visibility = 'visible';
    const wrap = this.container.parentElement;
    if (wrap && wrap.classList) wrap.classList.remove('is-empty');
  }

  _destroyPlot() {
    if (this.u) {
      try { this.u.destroy(); } catch (_) { /* ignore */ }
      this.u = null;
    }
    this.host.innerHTML = '';
    this._markerEl = null;
    this._setpointEl = null;
    this._tooltipEl = null;
    this._sig = '';
    this._lastCursor = -1;
    this._orig = null;
    this._plot = null;
  }

  clear(message = '暂无数据', action = null) {
    this.placeholder = message;
    this._destroyPlot();
    this.markerX = null;
    this.xRange = null;
    this.setpoint = null;
    this._ranges = { y: null, y2: null };
    this._showPlaceholder(message, action);
  }

  _visibleSeries(series) {
    return (series || []).filter((s) => s.visible !== false && s.ys);
  }

  _toArray(arr, n) {
    const out = new Array(n);
    for (let i = 0; i < n; i++) out[i] = arr[i];
    return out;
  }

  _computeRanges(series) {
    const ranges = { y: null, y2: null };
    const groups = { y: [], y2: [] };
    for (const s of series) {
      const key = s.axis === 'right' ? 'y2' : 'y';
      groups[key].push(s);
    }
    for (const key of ['y', 'y2']) {
      const list = groups[key];
      if (!list.length) continue;
      const kind = key === 'y2'
        ? 'i'
        : (list.some((s) => (s.kind || 'v') === 'v') ? 'v' : 'i');
      const cfg = KIND_CONFIG[kind] || KIND_CONFIG.v;
      let mn = Infinity;
      let mx = -Infinity;
      for (const s of list) {
        const ys = s.ys;
        if (!ys) continue;
        for (let i = 0; i < ys.length; i++) {
          const v = ys[i];
          if (!Number.isFinite(v)) continue;
          if (v < mn) mn = v;
          if (v > mx) mx = v;
        }
      }
      if (!(mn <= mx)) { mn = 0; mx = 1; }
      ranges[key] = niceRange(mn, mx, {
        minSpan: cfg.minSpan,
        splits: 4,
        clampMin: cfg.clampMin,
        minDecimals: 3,
        maxDecimals: 4,
      });
    }
    return ranges;
  }

  _prepareDecimated(xs, series) {
    const width = this._containerSize().width;
    const plotWidth = Math.max(240, Math.floor(width - 130));
    const bucketCount = Math.max(240, plotWidth);
    const res = decimateToBuckets(xs, series.map((s) => s.ys), bucketCount);
    const m = res.xs.length;
    const data = [res.xs];
    const plotSeries = [];
    const bands = [];
    for (let i = 0; i < series.length; i++) {
      const s = series[i];
      const b = res.series[i];
      const meanIdx = data.length;
      data.push(b.mean);
      const maxIdx = data.length;
      data.push(b.max);
      const minIdx = data.length;
      data.push(b.min);
      plotSeries.push({
        label: s.label || '',
        color: s.color,
        axis: s.axis === 'right' ? 'right' : 'left',
        kind: s.kind || 'v',
        mean: b.mean,
        min: b.min,
        max: b.max,
        meanIdx,
        maxIdx,
        minIdx,
      });
      if (m > 0) {
        const alpha = (s.kind === 'i') ? 0.14 : 0.16;
        bands.push({ series: [maxIdx, minIdx], fill: hexToRgba(s.color, alpha) });
      }
    }
    this._plot = { xs: res.xs, series: plotSeries };
    this._bands = bands;
    return data;
  }

  _prepareFull(xs, series) {
    const n = xs.length;
    const data = [this._toArray(xs, n)];
    for (const s of series) data.push(this._toArray(s.ys, n));
    this._plot = {
      xs,
      series: series.map((s) => ({
        label: s.label || '',
        color: s.color,
        axis: s.axis === 'right' ? 'right' : 'left',
        kind: s.kind || 'v',
        mean: s.ys,
        min: null,
        max: null,
      })),
    };
    this._bands = [];
    return data;
  }

  _makeMarkerPlugin() {
    return {
      hooks: {
        draw: [(u) => {
          if (!this._markerEl || !this._markerEl.isConnected) {
            const el = document.createElement('div');
            el.className = 'chart-marker-line';
            const lbl = document.createElement('span');
            lbl.className = 'chart-marker-label';
            el.appendChild(lbl);
            u.over.appendChild(el);
            this._markerEl = el;
          }
          const x = this.markerX;
          if (x === null || x === undefined || !Number.isFinite(x)) {
            this._markerEl.style.display = 'none';
            return;
          }
          const left = u.valToPos(x, 'x');
          if (!Number.isFinite(left)) {
            this._markerEl.style.display = 'none';
            return;
          }
          this._markerEl.style.display = 'block';
          this._markerEl.style.left = `${left}px`;
          const lbl = this._markerEl.firstChild;
          if (lbl) lbl.textContent = this.markerLabel || 'TRIG';
        }],
      },
    };
  }

  _makeSetpointPlugin() {
    return {
      hooks: {
        draw: [(u) => {
          if (!this._setpointEl || !this._setpointEl.isConnected) {
            const el = document.createElement('div');
            el.className = 'chart-setpoint-line';
            const lbl = document.createElement('span');
            lbl.className = 'chart-setpoint-label';
            el.appendChild(lbl);
            u.over.appendChild(el);
            this._setpointEl = el;
          }
          const el = this._setpointEl;
          const sp = this.setpoint;
          if (!sp || !Number.isFinite(Number(sp.value))) {
            el.style.display = 'none';
            return;
          }
          const y = u.valToPos(Number(sp.value), 'y');
          if (!Number.isFinite(y) || y < 0 || y > u.bbox.height) {
            el.style.display = 'none';
            return;
          }
          el.style.display = 'block';
          el.style.top = `${y}px`;
          const lbl = el.firstChild;
          if (lbl) lbl.textContent = sp.label || 'SET';
        }],
      },
    };
  }

  _updateTooltip(u) {
    if (!this.tooltipEnabled) return;
    if (!this._tooltipEl || !this._tooltipEl.isConnected) {
      if (!u || !u.over) return;
      const tip = document.createElement('div');
      tip.className = 'chart-tooltip';
      u.over.appendChild(tip);
      this._tooltipEl = tip;
    }
    const tip = this._tooltipEl;
    const plot = this._plot;
    const idx = u.cursor.idx;
    const left = u.cursor.left;
    const top = u.cursor.top;
    if (idx == null || idx < 0 || !plot || idx >= plot.xs.length ||
        left == null || left < 0 || top == null || top < 0) {
      tip.style.display = 'none';
      return;
    }
    const x = plot.xs[idx];
    const parts = [];
    for (const s of plot.series) {
      const val = s.mean[idx];
      if (!Number.isFinite(val)) continue;
      const kind = s.kind === 'i' ? 'i' : 'v';
      const name = kind === 'i' ? 'I' : 'V';
      const unit = kind === 'i' ? 'A' : 'V';
      parts.push(`${name} ${val.toFixed(3)} ${unit}`);
    }
    if (!parts.length) {
      tip.style.display = 'none';
      return;
    }
    let xText;
    if (this.xUnit === 'relS') {
      xText = `${formatXTick(x, 'relS').replace(/s$/, '')} s`;
    } else if (this.xUnit === 'idx') {
      xText = formatXTick(x, 'idx');
    } else {
      xText = formatXTick(x, this.xUnit);
    }
    tip.textContent = `${xText} · ${parts.join(' · ')}`;
    tip.style.display = 'block';
    const plotWidth = (u.bbox && u.bbox.width) || this._containerSize().width;
    const tw = tip.offsetWidth || 0;
    const tx = Math.max(4, Math.min(left + 12, Math.max(4, plotWidth - tw - 4)));
    const ty = Math.max(6, top - 28);
    tip.style.left = `${tx}px`;
    tip.style.top = `${ty}px`;
  }

  _buildOptions(series) {
    const { width, height } = this._containerSize();
    const leftSeries = series.filter((s) => (s.axis || 'left') !== 'right');
    const rightSeries = series.filter((s) => s.axis === 'right');
    const hasLeft = leftSeries.length > 0;
    const hasRight = rightSeries.length > 0;
    const leftKind = leftSeries.some((s) => (s.kind || 'v') === 'v') ? 'v' : 'i';

    const axes = [
      {
        scale: 'x',
        stroke: CHART_COLORS.axis,
        ticks: { stroke: CHART_COLORS.axis, width: 1 },
        grid: { stroke: CHART_COLORS.grid, width: 1 },
        font: '11px "Bahnschrift", Consolas, monospace',
        size: 34,
        values: (u, splits) => splits.map((v) => formatXTick(v, this.xUnit)),
      },
    ];
    if (hasLeft) {
      axes.push({
        scale: 'y',
        side: 3,
        stroke: CHART_COLORS.text,
        ticks: { stroke: CHART_COLORS.axis, width: 1 },
        grid: { stroke: CHART_COLORS.grid, width: 1 },
        font: '11px "Bahnschrift", Consolas, monospace',
        size: 58,
        label: leftKind === 'i' ? '电流 (A)' : '电压 (V)',
        labelSize: 13,
        labelFont: '10px sans-serif',
        splits: () => (this._ranges.y ? this._ranges.y.ticks : []),
        values: (u, splits) => splits.map((v) => formatTick(v, this._ranges.y ? this._ranges.y.decimals : 3)),
      });
    }
    if (hasRight) {
      axes.push({
        scale: 'y2',
        side: 1,
        stroke: CHART_COLORS.text,
        ticks: { stroke: CHART_COLORS.axis, width: 1 },
        grid: { show: false },
        font: '11px "Bahnschrift", Consolas, monospace',
        size: 58,
        label: '电流 (A)',
        labelSize: 13,
        labelFont: '10px sans-serif',
        splits: () => (this._ranges.y2 ? this._ranges.y2.ticks : []),
        values: (u, splits) => splits.map((v) => formatTick(v, this._ranges.y2 ? this._ranges.y2.decimals : 3)),
      });
    }

    const uSeries = [
      {
        label: 'x',
        value: (u, v) => (v == null ? '' : formatXTick(v, this.xUnit)),
      },
    ];
    for (const s of series) {
      const scale = s.axis === 'right' ? 'y2' : 'y';
      if (this.decimate) {
        uSeries.push({
          label: s.label || '',
          stroke: s.color || CHART_COLORS.v,
          width: s.width || 1.6,
          scale,
          points: { show: false },
          spanGaps: false,
          value: (u, v) => (v == null ? '' : Number(v).toFixed(3)),
        });
        const auxStroke = 'rgba(0,0,0,0)';
        for (let k = 0; k < 2; k++) {
          uSeries.push({
            label: '',
            stroke: auxStroke,
            width: 0,
            scale,
            points: { show: false },
            spanGaps: false,
            value: () => '',
          });
        }
      } else {
        uSeries.push({
          label: s.label || '',
          stroke: s.color || CHART_COLORS.v,
          width: s.width || 1.4,
          scale,
          points: { show: false },
          spanGaps: false,
          value: (u, v) => (v == null ? '' : Number(v).toFixed(3)),
        });
      }
    }

    return {
      width,
      height,
      padding: [12, 16, 4, 16],
      scales: {
        x: {
          time: false,
          range: (u, min, max) => {
            if (this.xRange && Number.isFinite(this.xRange[0]) && Number.isFinite(this.xRange[1])) {
              return [this.xRange[0], this.xRange[1]];
            }
            return [min, max];
          },
        },
        y: {
          range: () => (this._ranges.y ? [this._ranges.y.min, this._ranges.y.max] : [0, 1]),
        },
        y2: {
          range: () => (this._ranges.y2 ? [this._ranges.y2.min, this._ranges.y2.max] : [0, 1]),
        },
      },
      series: uSeries,
      axes,
      bands: this._bands,
      cursor: {
        drag: { x: false, y: false, setScale: false },
        points: { show: false },
      },
      legend: { show: false },
      plugins: [this._makeMarkerPlugin(), this._makeSetpointPlugin()],
      hooks: {
        setCursor: [(u) => {
          if (this.onCursor) {
            const idx = u.cursor.idx;
            if (this.decimate) {
              const plot = this._plot;
              if (idx == null || idx < 0 || !plot || idx >= plot.xs.length) {
                if (this._lastCursor !== -1) {
                  this._lastCursor = -1;
                  this.onCursor(null);
                }
              } else if (idx !== this._lastCursor) {
                this._lastCursor = idx;
                const x = plot.xs[idx];
                const values = plot.series.map((s) => s.mean[idx]);
                this.onCursor({ index: idx, x, values });
              }
            } else {
              const orig = this._orig;
              if (idx == null || idx < 0 || !orig || idx >= orig.xs.length) {
                if (this._lastCursor !== -1) {
                  this._lastCursor = -1;
                  this.onCursor(null);
                }
              } else if (idx !== this._lastCursor) {
                this._lastCursor = idx;
                const x = orig.xs[idx];
                const values = orig.series.map((s) => (s.ys ? s.ys[idx] : null));
                this.onCursor({ index: idx, x, values });
              }
            }
          }
          if (this.tooltipEnabled) this._updateTooltip(u);
        }],
      },
    };
  }

  setData({
    xs,
    series,
    xRange = null,
    markerX = null,
    markerLabel = 'TRIG',
    placeholder = null,
    placeholderAction = null,
    setpoint = null,
  }) {
    if (placeholder !== null) this.placeholder = placeholder;
    const visible = this._visibleSeries(series);
    this.xRange = xRange;
    this.markerX = markerX;
    this.markerLabel = markerLabel;
    this.setpoint = setpoint || null;

    if (!xs || xs.length === 0 || visible.length === 0) {
      this._destroyPlot();
      this._ranges = { y: null, y2: null };
      this._showPlaceholder(this.placeholder, placeholderAction);
      return;
    }
    if (typeof window.uPlot !== 'function') {
      this._destroyPlot();
      this._ranges = { y: null, y2: null };
      this._showPlaceholder('uPlot 未加载：检查 vendor/uplot.min.js');
      return;
    }

    const sig = JSON.stringify({
      xUnit: this.xUnit,
      decimate: this.decimate,
      series: visible.map((s) => [
        s.label, s.color, s.axis || 'left', s.width || 0, s.kind || 'v',
      ]),
    });
    const rebuild = !this.u || sig !== this._sig;
    if (rebuild) this._destroyPlot();
    this._orig = { xs, series: visible };
    this._ranges = this._computeRanges(visible);
    this._hidePlaceholder();

    const data = this.decimate
      ? this._prepareDecimated(xs, visible)
      : this._prepareFull(xs, visible);

    if (rebuild) {
      this._lastCursor = -1;
      const opts = this._buildOptions(visible);
      this.u = new window.uPlot(opts, data, this.host);
      this._sig = sig;
      this._handleResize();
    } else {
      this.u.setData(data, true);
    }
  }
}

/* 统一入口：若本地 uPlot 未加载则给出明确提示（仍不阻塞页面其余功能）。 */
export class LineChart extends UplotChart {}
