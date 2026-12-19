/* 图表数学纯函数（无 DOM/window 依赖，可 Node 单测）：
 * - niceRange：按数据范围与最小跨度生成对齐的 Y 轴范围/步长/小数位/刻度；
 * - formatTick / formatXTick：坐标轴刻度格式化；
 * - decimateToBuckets：按像素桶计算均值线 + min/max 包络（仅显示用，不改原始缓冲）。 */

export function formatTick(v, decimals = 3) {
  if (!Number.isFinite(v)) return '';
  const d = Math.max(0, Math.min(10, Number.isFinite(Number(decimals)) ? Math.floor(Number(decimals)) : 3));
  const s = Number(v).toFixed(d);
  return /^-0(\.0+)?$/.test(s) ? s.slice(1) : s;
}

export function formatXTick(v, xUnit) {
  if (!Number.isFinite(v)) return '';
  if (xUnit === 'idx' || xUnit === 'us') return String(Math.round(v));
  if (xUnit === 'relS') {
    const r = Math.round(v * 10) / 10;
    if (Math.abs(r) < 1e-9) return '0s';
    const s = r.toFixed(1).replace(/\.0$/, '');
    return `${s}s`;
  }
  if (xUnit === 'ms' || xUnit === 's') return Number(v).toFixed(2);
  return Number(v).toFixed(2);
}

function niceStepAtLeast(rawStep) {
  if (!(rawStep > 0) || !Number.isFinite(rawStep)) return 1;
  const pow = Math.pow(10, Math.floor(Math.log10(rawStep)));
  const frac = rawStep / pow;
  let mult;
  if (frac <= 1 + 1e-12) mult = 1;
  else if (frac <= 2 + 1e-12) mult = 2;
  else if (frac <= 2.5 + 1e-12) mult = 2.5;
  else if (frac <= 5 + 1e-12) mult = 5;
  else mult = 10;
  return mult * pow;
}

function nextNiceStep(step) {
  const pow = Math.pow(10, Math.floor(Math.log10(step)));
  const frac = step / pow;
  if (frac < 1.5) return 2 * pow;
  if (frac < 2.2) return 2.5 * pow;
  if (frac < 3.5) return 5 * pow;
  if (frac < 7.5) return 10 * pow;
  return 20 * pow;
}

function decimalsForStep(step, minDecimals, maxDecimals) {
  let d = 0;
  let s = step;
  while (d < 12 && Math.abs(s - Math.round(s)) > 1e-6) {
    s *= 10;
    d++;
  }
  d = Math.max(minDecimals, Math.min(maxDecimals, d));
  return d;
}

export function niceRange(dataMin, dataMax, {
  minSpan = 0,
  splits = 4,
  clampMin = null,
  minDecimals = 3,
  maxDecimals = 4,
} = {}) {
  let lo0 = Number.isFinite(dataMin) ? dataMin : 0;
  let hi0 = Number.isFinite(dataMax) ? dataMax : 0;
  if (lo0 > hi0) {
    const t = lo0;
    lo0 = hi0;
    hi0 = t;
  }
  const nSplits = Math.max(1, Math.floor(Number.isFinite(splits) ? splits : 4));
  const spanMin = Math.max(0, Number.isFinite(minSpan) ? minSpan : 0);
  if (hi0 - lo0 < spanMin) {
    const mid = (lo0 + hi0) / 2;
    lo0 = mid - spanMin / 2;
    hi0 = mid + spanMin / 2;
  }
  let span = hi0 - lo0;
  if (!(span > 0)) {
    lo0 -= 0.5;
    hi0 += 0.5;
    span = 1;
  }
  let step = niceStepAtLeast(span / nSplits);
  const eps = 1e-9;
  let lo = Math.floor(lo0 / step + eps) * step;
  // 保证 [lo, lo + step*splits] 覆盖数据；否则提升步长重算
  for (let guard = 0; guard < 16; guard++) {
    if (clampMin != null && Number.isFinite(clampMin) && lo < clampMin) {
      lo = clampMin;
    }
    if (lo + step * nSplits >= hi0 - 1e-9) break;
    step = nextNiceStep(step);
    lo = Math.floor(lo0 / step + eps) * step;
  }
  if (clampMin != null && Number.isFinite(clampMin) && lo < clampMin) lo = clampMin;
  const decimals = decimalsForStep(step, minDecimals, maxDecimals);
  const round = (v) => Number(v.toFixed(decimals));
  const ticks = [];
  for (let i = 0; i <= nSplits; i++) ticks.push(round(lo + i * step));
  const min = ticks[0];
  const max = ticks[nSplits];
  return { min, max, step, decimals, ticks };
}

/* 像素桶抽点：返回 { xs, series: [{ mean, min, max }] }。
 * n <= bucketCount*2 时原样返回 n 点（min=mean=max）；否则按桶聚合，忽略非有限值。 */
export function decimateToBuckets(xs, seriesArrays, bucketCount) {
  const n = xs ? xs.length : 0;
  const seriesList = Array.isArray(seriesArrays) ? seriesArrays : [];
  const buckets = Math.max(1, Math.floor(Number.isFinite(bucketCount) ? bucketCount : 1));

  if (n <= buckets * 2) {
    const xOut = new Float64Array(n);
    for (let i = 0; i < n; i++) {
      const xv = xs[i];
      xOut[i] = Number.isFinite(xv) ? xv : NaN;
    }
    const series = seriesList.map((ys) => {
      const mean = new Float64Array(n);
      const min = new Float64Array(n);
      const max = new Float64Array(n);
      for (let i = 0; i < n; i++) {
        const v = ys && i < ys.length ? ys[i] : NaN;
        const val = Number.isFinite(v) ? v : NaN;
        mean[i] = val;
        min[i] = val;
        max[i] = val;
      }
      return { mean, min, max };
    });
    return { xs: xOut, series };
  }

  const m = buckets;
  const xOut = new Float64Array(m);
  const series = seriesList.map(() => ({
    mean: new Float64Array(m),
    min: new Float64Array(m),
    max: new Float64Array(m),
  }));
  for (let b = 0; b < m; b++) {
    const i0 = Math.floor((b * n) / m);
    const i1 = Math.min(n, Math.floor(((b + 1) * n) / m));
    xOut[b] = xs[(i0 + i1 - 1) >> 1];
    for (let s = 0; s < seriesList.length; s++) {
      const ys = seriesList[s];
      let sum = 0;
      let cnt = 0;
      let mn = Infinity;
      let mx = -Infinity;
      for (let i = i0; i < i1; i++) {
        const v = ys[i];
        if (!Number.isFinite(v)) continue;
        sum += v;
        cnt++;
        if (v < mn) mn = v;
        if (v > mx) mx = v;
      }
      if (cnt === 0) {
        series[s].mean[b] = NaN;
        series[s].min[b] = NaN;
        series[s].max[b] = NaN;
      } else {
        const mean = sum / cnt;
        series[s].mean[b] = Math.min(mx, Math.max(mn, mean));
        series[s].min[b] = mn;
        series[s].max[b] = mx;
      }
    }
  }
  return { xs: xOut, series };
}
