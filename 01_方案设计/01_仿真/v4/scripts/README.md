# v4 / scripts

> 本目录只放**运行仿真 + 数据分析**的脚本。
> 模型生成/修改、模型参数读写函数在 [`../model/`](../model/README.md)。

## 目录内容

| 文件 | 作用 |
|---|---|
| `run_all.m` | 总入口：`gen_v4_model` → `run_min_cases`。 |
| `run_min_cases.m` | **当前口径**：11 个最小工况，输出 `summary_min.csv`。 |
| `metrics_min.m` | **当前口径**：稳态/启动/跳载/保护指标，稳态窗口显式给出。 |
| `run_csd87588n.m` | 历史脚本，旧工况/旧窗口，不经过 `apply_v4_min`，不作为当前结论。 |
| `run_boundary_cases.m` | 历史脚本，旧工况/旧窗口，不经过 `apply_v4_min`，不作为当前结论。 |
| `v4_metrics_from_signals.m` | 历史指标口径，旧稳态窗口在阶跃前。 |
| `analyze_v3.m` | 只读分析 v3 已保存工况（IL 峰值、跳载偏差）。 |
| `inspect_v3_signals.m` | 只读检查 v3 信号量程（PWM 0–10 V）。 |

## 怎么跑

```matlab
cd 04_设计/00_仿真/v4/scripts
run_all
```

或先手动生成模型，再单独跑：

```matlab
cd 04_设计/00_仿真/v4/model
gen_v4_model
cd ../scripts
run_min_cases
```

## 11 个最小工况

| # | caseId | 目的 |
|---|---|---|
| 1 | `min_5V_start_3A` | 5 V/3 A 满载启动 |
| 2 | `min_5V_11V4` | 5 V/3 A，最大占空比 |
| 3 | `min_5V_12V6` | 5 V/3 A，最大纹波/峰值 |
| 4 | `min_5V_12V6_esr50` | 5 V/3 A，ESR 50 mΩ 纹波上界 |
| 5 | `min_3V3_12V6` | 3.3 V/3 A，最差纹波 |
| 6 | `min_3V3_11V4` | 3.3 V/3 A，最大占空比 |
| 7 | `min_5V_stepdown` | 5 V 3→1.5 A 卸载/OVP |
| 8 | `min_5V_ilim_3p9A` | 5 V 3.9 A 负载，3.6 A 限流 |
| 9 | `min_5V_short_1us` | 5 V 0.1 Ω 短路，链路 1.0 µs |
| 10 | `min_5V_short_2us` | 5 V 0.1 Ω 短路，链路 2.0 µs |
| 11 | `min_5V_2A` | 5 V/2 A 稳态参考 |

## 输入与输出

- 输入模型：`../model/buck_closedloop_v4_csd87588n.slx`
- 输出数据：`../out/cases_min/*.mat`、`../out/summary_min.csv`、`../out/run_info_min.json`
- 运行日志：`../logs/run_min_*.log`

## 边界

- 所有结果都是**仿真趋势/逻辑证据**，不是实测；不能写成“达标”。
- `run_min_cases` 开跑前调用 `../model/v4_check_params.m`；模型参数不一致会直接报错。
- 效率、温升、NTC、输入热插拔不在本仿真范围。
- 历史脚本保留仅作对照；`run_all` 不会调用它们。
