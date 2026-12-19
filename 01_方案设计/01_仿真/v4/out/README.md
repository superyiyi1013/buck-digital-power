# v4 / out

> v4 仿真输出目录。**当前新结果尚未生成**（本轮未运行 MATLAB）；`out/` 里 2026-11-25 的试点是旧口径，只作历史。

## 当前口径的输出（运行 `run_min_cases` 后生成）

| 文件 | 作用 |
|---|---|
| `summary_min.csv` | 11 个最小工况汇总：稳态/启动/跳载/限流/短路。 |
| `run_info_min.json` | 运行时间、模型 checksum、CSD/滤波/ESR/延迟参数、工况清单。 |
| `cases_min/*.mat` | 各工况 `meta`/`signals`/`metrics`。 |

## 历史试点（旧口径，不得引用）

| 文件 | 说明 |
|---|---|
| `summary_csd87588n.csv` | 旧 CSD 试点：1.3 kHz/16 kHz 滤波、单 C 10 mΩ、1.111 Ω 故障。 |
| `summary_boundary_csd87588n.csv` | 旧边界试点。 |
| `cases/*.mat` | 旧工况数据。 |

旧试点里的 14.7 mV 纹波、−5.9%/−8.3% 跳载、19 A 短路 IL 都是旧模型口径，不能写进现行 102/51 设计结论。

## 使用边界

- 所有数字都是模型趋势/逻辑证据，不是实测；纹波绝对值、效率、温升、调整率、短路安全以实测为准。
- `cases_min/*.mat` 体积较大；如仓库空间紧张，可只保留 `summary_min.csv`，需要时用 `../scripts/run_min_cases.m` 重新生成。
- 重新生成：`cd ../scripts; run_all`（会先调用 `../model/gen_v4_model.m`）。
