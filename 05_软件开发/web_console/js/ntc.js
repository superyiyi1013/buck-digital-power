/* NTC 原始码 -> 温度（0.1 ℃），表与固件 Service/calib/calib.c 一致
 * （v3.8/v4.0：-20~110 ℃、5 ℃ 步进、共 27 点；raw 升序，线性插值）。
 * 仅用于界面显示，不参与保护判决；保护仍以原始码为准。 */

export const NTC_INVALID = null;

const NTC_TABLE = [
  [1417, 1100],
  [1546, 1050],
  [1683, 1000],
  [1827, 950],
  [1977, 900],
  [2133, 850],
  [2291, 800],
  [2452, 750],
  [2611, 700],
  [2768, 650],
  [2920, 600],
  [3066, 550],
  [3202, 500],
  [3329, 450],
  [3445, 400],
  [3549, 350],
  [3642, 300],
  [3723, 250],
  [3792, 200],
  [3852, 150],
  [3902, 100],
  [3943, 50],
  [3977, 0],
  [4004, -50],
  [4026, -100],
  [4043, -150],
  [4057, -200],
];

export function ntcTempDeciC(raw) {
  const r = Number(raw);
  if (!Number.isFinite(r)) return NTC_INVALID;
  if (r >= 4000 || r <= 41) return NTC_INVALID; // 开路 / 短路
  if (r <= NTC_TABLE[0][0]) return NTC_TABLE[0][1];
  const last = NTC_TABLE[NTC_TABLE.length - 1];
  if (r >= last[0]) return last[1];
  for (let i = 0; i < NTC_TABLE.length - 1; i++) {
    const r0 = NTC_TABLE[i][0];
    const r1 = NTC_TABLE[i + 1][0];
    if (r >= r0 && r <= r1) {
      const t0 = NTC_TABLE[i][1];
      const t1 = NTC_TABLE[i + 1][1];
      const num = (t1 - t0) * (r - r0);
      // 与 C 整数除法一致，向零截断
      const q = num >= 0 ? Math.floor(num / (r1 - r0)) : Math.ceil(num / (r1 - r0));
      return t0 + q;
    }
  }
  return NTC_INVALID;
}

export function formatNtc(raw) {
  const deci = ntcTempDeciC(raw);
  if (deci === NTC_INVALID) return `无效 (${raw})`;
  return `${(deci / 10).toFixed(1)} ℃`;
}
