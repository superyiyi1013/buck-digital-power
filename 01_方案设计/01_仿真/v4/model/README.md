# v4 / model

> 本目录只放**模型 + 生成/修改模型的脚本 + 模型参数读写函数**。
> 运行仿真和数据分析的脚本在 [`../scripts/`](../scripts/README.md)。

## 目录内容

| 文件 | 作用 |
|---|---|
| `buck_closedloop_v4_ao4800vb.slx` | v4 模型（2026-12-21 由 `gen_v4_model` 生成，固化 AO4800-VB 最小集参数）。 |
| `gen_v4_model.m` | 生成模型：从 `../v3/buck_closedloop_v3_simfix.slx` 复制，调用 `apply_v4_min`，再用 `v4_check_params` 复核，最后 `save_system`。 |
| `apply_v4_min.m` | 最小仿真集参数入口：AO4800-VB + 反馈滤波 + 电容 ESR + 保护等效延迟。 |
| `apply_ao4800vb.m` | 只写 AO4800-VB 的 Q_HS/Q_LS/体二极管参数；被 `apply_v4_min` 调用。 |
| `apply_csd87588n.m` | 历史：只写 CSD87588N 的参数；仅供历史脚本 `run_csd87588n`/`run_boundary_cases` 使用。 |
| `v4_check_params.m` | 校验 Q/C/L/Rshunt/滤波/量化/控制基线是否与现行设计一致；不一致直接报错。 |
| `v4_read_applied.m` | 读取模型当前生效参数（Ctrl 掩码、Q/C/L/Rshunt/量化/滤波、负载/故障/求解器）。 |
| `v4_apply_baseline.m` | 把基线参数写回模型，供各工况覆盖前复位。 |

## 最小集参数

| 参数 | v3 原值 | v4 最小集 |
|---|---:|---:|
| `Q_HS` Rds | 27 mΩ | **22 mΩ**（AO4800-VB，VGS=10 V） |
| `Q_LS` Rds | 27 mΩ | **22 mΩ**（AO4800-VB，VGS=10 V） |
| `D_BODY` | 0.7 V / 27 mΩ | **0.8 V / 22 mΩ**（VSD 0.8 V typ，Ron 按 Rds 近似） |
| `VoutFilt` 极点 | 1.3 kHz | **71.7 kHz（τ=2.22 µs）** |
| `IoutFilt` 极点 | 16 kHz | **48.2 kHz（τ=3.30 µs）** |
| `C_374uF` | 374 µF / 10 mΩ | 374 µF / **10 mΩ 基线，50 mΩ 上界** |
| `L_10uH` / `R_shunt` | 10 µH/68 mΩ / 30 mΩ | 保持 v3，`v4_check_params` 校验 |
| `t_fast` | 100 ns | **1.0 µs 基线，2.0 µs 上界** |
| `R_fault` | 1.111 Ω | **0.1 Ω（仅短路工况）** |

其余保持 v3/现行口径：Vin=12 V、fsw=200 kHz、f_ctrl=20 kHz、Kp=0.048、Ki=90.5、Tss=10 ms、I_oc=3.6 A、I_sc=4.5 A、V_ov=5.5 V（3.3 V 档 3.8 V）、死区 200 ns、Duty 1/360。

## 生成/修改流程

```matlab
cd 04_设计/00_仿真/v4/model
gen_v4_model          % 复制 v3 → 写最小集参数 → 保存 v4 模型
```

- `gen_v4_model` 只读 v3，不修改 v3。
- 若只想临时改参数、不保存模型，可 `load_system` 后调用：
  ```matlab
  apply_v4_min(mdl);                              % 默认 10 mΩ / 1 µs
  apply_v4_min(mdl, struct('Cesr',0.05,'t_fast',2e-6));  % 边界工况
  ```
- `run_min_cases` 运行时也会再调用一次 `apply_v4_min`，并用 `v4_check_params` 复核；模型参数不一致会直接报错。
- `gen_v4_model` 在保存前也会调用 `v4_check_params`，避免把错误参数固化进 `.slx`。
- 若正式修改 Kp/Ki、Tss、保护阈值或器件参数，先同步 `v4_check_params` 的期望值并记录变更，否则会在开跑前报错。

## 当前状态

2026-11-26：脚本已按最小仿真集改造，并加入 `v4_check_params` 参数校验；本轮未运行 MATLAB。
2026-12-21：器件参数由 CSD87588N 切换为 **AO4800-VB**（Q_HS/Q_LS 22 mΩ，体二极管 VSD 0.8 V typ / Ron 22 mΩ），`apply_v4_min` 改调 `apply_ao4800vb`，`v4_check_params` 期望值同步更新；历史脚本仍调用 `apply_csd87588n`。尚未运行 MATLAB 仿真。
