/* 主机单测：web_console/js/chart_math.js（零依赖，node:test）
 * 运行：node --test 05_软件开发/web_console/test/chart_math.test.mjs */

import test from 'node:test';
import assert from 'node:assert/strict';
import {
  niceRange, formatTick, formatXTick, decimateToBuckets,
} from '../js/chart_math.js';

test('niceRange：5V 稳态小跨度扩到最小跨度且刻度标签唯一', () => {
  const r = niceRange(4.996, 5.003, { minSpan: 0.04, splits: 4, clampMin: 0 });
  assert.ok(r.max - r.min >= 0.04 - 1e-9, `span=${r.max - r.min}`);
  assert.equal(r.ticks.length, 5);
  assert.equal(r.decimals >= 3, true);
  const labels = r.ticks.map((v) => formatTick(v, r.decimals));
  assert.equal(new Set(labels).size, 5, `labels=${labels.join(',')}`);
  assert.ok(r.min <= 4.996 && r.max >= 5.003);
  assert.ok(r.min >= 0);
});

test('niceRange：1A 稳态最小跨度 0.02 与 5 个不同标签', () => {
  const r = niceRange(1.022, 1.026, { minSpan: 0.02, splits: 4 });
  assert.ok(r.max - r.min >= 0.02 - 1e-9, `span=${r.max - r.min}`);
  assert.equal(r.ticks.length, 5);
  const labels = r.ticks.map((v) => formatTick(v, r.decimals));
  assert.equal(new Set(labels).size, 5, `labels=${labels.join(',')}`);
  assert.ok(r.min <= 1.022 && r.max >= 1.026);
});

test('niceRange：常数数据以中点扩到最小跨度', () => {
  const r = niceRange(5.0, 5.0, { minSpan: 0.04, splits: 4 });
  assert.ok(r.max - r.min >= 0.04 - 1e-9);
  assert.equal(r.ticks.length, 5);
  assert.ok(r.min <= 5.0 && r.max >= 5.0);
  assert.ok(Math.abs((r.min + r.max) / 2 - 5.0) <= 0.02, `mid=${(r.min + r.max) / 2}`);
  assert.equal(new Set(r.ticks.map((v) => formatTick(v, r.decimals))).size, 5);
});

test('niceRange：clampMin=0 不出现负下限且仍覆盖最小跨度', () => {
  const r = niceRange(0, 0, { minSpan: 0.04, splits: 4, clampMin: 0 });
  assert.equal(r.min, 0);
  assert.ok(r.max >= 0.04 - 1e-9, `max=${r.max}`);
  assert.equal(r.ticks.length, 5);
  assert.equal(r.ticks[0], 0);
  assert.equal(new Set(r.ticks.map((v) => formatTick(v, r.decimals))).size, 5);
});

test('niceRange：大跨度覆盖数据且标签互不重复；min>max 自动交换；非有限按 0', () => {
  const r = niceRange(0, 5.2, { minSpan: 0, splits: 4 });
  assert.ok(r.min <= 0 && r.max >= 5.2);
  assert.equal(r.ticks.length, 5);
  assert.equal(new Set(r.ticks.map((v) => formatTick(v, r.decimals))).size, 5);
  assert.equal(new Set(r.ticks.map((v) => formatTick(v, r.decimals))).size, 5);
  const swapped = niceRange(5.2, 0, { splits: 4 });
  assert.ok(swapped.min <= 0 && swapped.max >= 5.2);
  const nonFinite = niceRange(NaN, Infinity, { minSpan: 0.04, splits: 4 });
  assert.equal(nonFinite.ticks.length, 5);
  assert.ok(Number.isFinite(nonFinite.min) && Number.isFinite(nonFinite.max));
});

test('formatTick / formatXTick：小数位与相对秒/毫秒/索引格式', () => {
  assert.equal(formatTick(5.0, 3), '5.000');
  assert.equal(formatTick(-0.0001, 3), '0.000');
  assert.equal(formatTick(NaN, 3), '');
  assert.equal(formatXTick(-10, 'relS'), '-10s');
  assert.equal(formatXTick(-7.5, 'relS'), '-7.5s');
  assert.equal(formatXTick(-5, 'relS'), '-5s');
  assert.equal(formatXTick(-2.5, 'relS'), '-2.5s');
  assert.equal(formatXTick(-0.00001, 'relS'), '0s');
  assert.equal(formatXTick(0, 'relS'), '0s');
  assert.equal(formatXTick(-0.128, 'ms'), '-0.13');
  assert.equal(formatXTick(12.345, 's'), '12.35');
  assert.equal(formatXTick(511.6, 'idx'), '512');
});

test('decimateToBuckets：n=5000, buckets=400 输出 400 桶并保留包络', () => {
  const n = 5000;
  const buckets = 400;
  const xs = new Float64Array(n);
  const v = new Float64Array(n);
  const i = new Float64Array(n);
  for (let k = 0; k < n; k++) {
    xs[k] = (k - (n - 1)) / 500;
    v[k] = 5.0 + 0.004 * Math.sin(k * 0.13);
    i[k] = 1.02 + 0.002 * Math.cos(k * 0.07);
  }
  const out = decimateToBuckets(xs, [v, i], buckets);
  assert.equal(out.xs.length, buckets);
  assert.equal(out.series.length, 2);
  assert.equal(out.series[0].mean.length, buckets);
  assert.equal(out.series[0].min.length, buckets);
  assert.equal(out.series[0].max.length, buckets);
  for (let b = 1; b < buckets; b++) {
    assert.ok(out.xs[b] > out.xs[b - 1], `xs 应递增 @${b}`);
  }
  for (let b = 0; b < buckets; b++) {
    const i0 = Math.floor((b * n) / buckets);
    const i1 = Math.floor(((b + 1) * n) / buckets);
    let mn = Infinity;
    let mx = -Infinity;
    let sum = 0;
    for (let k = i0; k < i1; k++) {
      if (v[k] < mn) mn = v[k];
      if (v[k] > mx) mx = v[k];
      sum += v[k];
    }
    const mean = out.series[0].mean[b];
    assert.ok(mean >= out.series[0].min[b] - 1e-12 && mean <= out.series[0].max[b] + 1e-12, `mean 越界 @${b}`);
    assert.ok(out.series[0].min[b] <= mn + 1e-12);
    assert.ok(out.series[0].max[b] >= mx - 1e-12);
    assert.ok(Math.abs(mean - sum / (i1 - i0)) < 1e-12);
  }
  assert.ok(out.xs[buckets - 1] <= 0 && out.xs[buckets - 1] > -0.02);
});

test('decimateToBuckets：n<=2*buckets 原样返回且 min=mean=max', () => {
  const n = 500;
  const xs = Array.from({ length: n }, (_, k) => k * 0.001);
  const ys = Array.from({ length: n }, (_, k) => 5 + k * 1e-5);
  const out = decimateToBuckets(xs, [ys], 400);
  assert.equal(out.xs.length, 500);
  assert.equal(out.series[0].mean.length, 500);
  for (let k = 0; k < n; k++) {
    assert.equal(out.series[0].mean[k], ys[k]);
    assert.equal(out.series[0].min[k], ys[k]);
    assert.equal(out.series[0].max[k], ys[k]);
  }
});

test('decimateToBuckets：NaN 被跳过，全 NaN 桶输出 NaN', () => {
  const n = 1200;
  const buckets = 400;
  const xs = new Float64Array(n);
  const ys = new Float64Array(n);
  for (let k = 0; k < n; k++) {
    xs[k] = k;
    ys[k] = 5 + (k % 7) * 0.001;
  }
  ys[0] = NaN;
  ys[1] = NaN;
  ys[2] = NaN; // 第 0 桶（0..2）全 NaN
  ys[3] = 5.01;
  ys[4] = NaN;
  ys[5] = NaN; // 第 1 桶仅 5.01 一个有效值
  const out = decimateToBuckets(xs, [ys], buckets);
  assert.equal(out.xs.length, buckets);
  assert.equal(Number.isNaN(out.series[0].mean[0]), true);
  assert.equal(Number.isNaN(out.series[0].min[0]), true);
  assert.equal(Number.isNaN(out.series[0].max[0]), true);
  assert.equal(Number.isFinite(out.series[0].mean[1]), true);
  assert.equal(out.series[0].mean[1], 5.01);
  assert.equal(out.series[0].min[1], 5.01);
  assert.equal(out.series[0].max[1], 5.01);
  for (let b = 2; b < buckets; b++) {
    assert.equal(Number.isFinite(out.series[0].mean[b]), true);
    assert.ok(out.series[0].mean[b] >= out.series[0].min[b] && out.series[0].mean[b] <= out.series[0].max[b]);
  }
});
