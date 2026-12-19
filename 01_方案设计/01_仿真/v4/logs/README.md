# v4 / logs

> v4 仿真运行日志目录。当前为空——本轮只改造脚本，没有运行 MATLAB。

## 说明

- 当前口径 `scripts/run_min_cases.m` 运行时通过 `diary` 生成 `run_min_YYYYMMDD_HHMMSS.log`。
- 历史脚本 `run_csd87588n.m` 生成 `run_YYYYMMDD_HHMMSS.log`，仅作历史对照。
- 日志记录运行时间、模型路径、基线参数、各工况的 `CASE_START` / `CASE_DONE` 摘要，便于回溯。
- 日志不是电气证据，也不是实测记录；正式证据以 `../out/summary_min.csv` 和任务 manifest 为准。
- 日志可以定期清理，不影响 `../out/` 的结果文件。
