% run_csd87588n.m — 【历史脚本】v4 早期 CSD 试点，不作为当前口径
%
% 当前最小仿真集请用 run_min_cases.m；本脚本保留仅作历史对照。
% 它保留旧工况和旧指标窗口，且不经过 apply_v4_min，结果不能代表现行 102/51 设计。
%
% 用法（MATLAB 命令行）：
%   cd 04_设计/00_仿真/v4/scripts
%   run_csd87588n
%
% 前置：先运行 model/gen_v4_model.m 生成 v4 模型（或确认 model/ 下已有
%       buck_closedloop_v4_csd87588n.slx）。
%
% 输入：../model/buck_closedloop_v4_csd87588n.slx
% 输出：../out/cases/*.mat、../out/summary_csd87588n.csv、../out/run_info.json
%       ../logs/run_*.log
%
% 器件参数：CSD87588N（TI SLPS384D），由 model/apply_csd87588n.m 在运行时设置。
% 其余参数与 v3 一致：Vin=12 V、fsw=200 kHz、f_ctrl=20 kHz、Kp=0.048、Ki=90.5、
% Tss=10 ms、I_oc=3.6 A、I_sc=4.5 A、V_ov=5.5 V、死区 200 ns、ode23tb。

scriptDir = fileparts(mfilename('fullpath'));
v4Dir = fileparts(scriptDir);
modelDir = fullfile(v4Dir, 'model');
outDir = fullfile(v4Dir, 'out');
caseDir = fullfile(outDir, 'cases');
logDir = fullfile(v4Dir, 'logs');
mdlPath = fullfile(modelDir, 'buck_closedloop_v4_csd87588n.slx');
v3Dir = fullfile(fileparts(v4Dir), 'v3');
srcMdl = fullfile(v3Dir, 'buck_closedloop_v3_simfix.slx');  % 仅写入 meta 溯源

for d = {outDir, caseDir, logDir}
    if ~isfolder(d{1}), mkdir(d{1}); end
end
if ~isfile(mdlPath)
    error('V4_MODEL_NOT_FOUND %s（先运行 model/gen_v4_model.m）', mdlPath);
end

logFile = fullfile(logDir, ['run_' datestr(now, 'yyyymmdd_HHMMSS') '.log']);
diary(logFile);
diary on;
cleanup = onCleanup(@() diary('off')); %#ok<NASGU>

fprintf('=== v4_run_csd87588n start %s ===\n', datestr(now, 31));
fprintf('MODEL=%s\n', mdlPath);
fprintf('SOURCE_V3=%s\n', srcMdl);

addpath(scriptDir);
addpath(modelDir);
bdclose('all');
load_system(mdlPath);
[~, mdl] = fileparts(mdlPath);
apply_csd87588n(mdl);
baseline = v4_read_applied(mdl);
fprintf('BASELINE Vref=%g Vin=%g fsw=%g fctrl=%g\n', ...
    baseline.Vref, baseline.Vin, baseline.f_sw, baseline.mask.f_ctrl);

names = {'Vout_ts','IL_ts','Iout_ts','Duty_ts','Fault_ts','Vref_ts','PWM_H_ts','PWM_L_ts'};

cases = struct([]);
% 1) 5 V 长稳态：1.5 A→3 A @20 ms，30 ms 结束；稳态窗口在 22–29 ms 由后处理统计
c = struct(); c.id = 'csd_5V_long'; c.Vref = 5; c.Vin = 12; c.V_ov = 5.5;
c.R_load1 = 3.333333333333333; c.R_load2 = 3.333333333333333;
c.R_fault = 1.111111111111111; c.StepTime = 20e-3; c.FaultTime = 1; c.StopTime = 30e-3;
cases = [cases; c];
% 2) 3.3 V 长稳态：1.5 A→3 A @20 ms，30 ms 结束
c = struct(); c.id = 'csd_3V3_long'; c.Vref = 3.3; c.Vin = 12; c.V_ov = 3.8;
c.R_load1 = 2.2; c.R_load2 = 2.2;
c.R_fault = 0.733333333333333; c.StepTime = 20e-3; c.FaultTime = 1; c.StopTime = 30e-3;
cases = [cases; c];
% 3) 5 V 短路工况：只用于看 IL 峰值与锁存；不能证明短路安全
c = struct(); c.id = 'csd_5V_fault'; c.Vref = 5; c.Vin = 12; c.V_ov = 5.5;
c.R_load1 = 3.333333333333333; c.R_load2 = 3.333333333333333;
c.R_fault = 1.111111111111111; c.StepTime = 12e-3; c.FaultTime = 16e-3; c.StopTime = 20e-3;
cases = [cases; c];

summary = table();
for k = 1:numel(cases)
    c = cases(k);
    v4_apply_baseline(mdl, baseline);
    set_param([mdl '/Ctrl'], 'Vref', num2str(c.Vref, '%.10g'));
    set_param([mdl '/Ctrl'], 'V_ov', num2str(c.V_ov, '%.10g'));
    set_param([mdl '/Vin_12V'], 'dc_voltage', num2str(c.Vin, '%.10g'));
    set_param([mdl '/R_load1'], 'R', num2str(c.R_load1, '%.10g'));
    set_param([mdl '/R_load2'], 'R', num2str(c.R_load2, '%.10g'));
    set_param([mdl '/R_fault'], 'R', num2str(c.R_fault, '%.10g'));
    set_param([mdl '/Step_load'], 'Time', num2str(c.StepTime, '%.10g'));
    set_param([mdl '/Step_fault'], 'Time', num2str(c.FaultTime, '%.10g'));
    set_param(mdl, 'StopTime', num2str(c.StopTime, '%.10g'), ...
        'MaxStep', '1e-7', 'RelTol', '1e-3', 'Solver', 'ode23tb');

    fprintf('CASE_START %s\n', c.id);
    t0 = tic;
    out = sim(mdl, 'ReturnWorkspaceOutputs', 'on');
    simSeconds = toc(t0);
    signals = struct();
    for j = 1:numel(names)
        ts = out.get(names{j});
        signals.(names{j}) = struct('Time', double(ts.Time(:)), ...
            'Data', squeeze(double(ts.Data)));
    end
    metrics = v4_metrics_from_signals(signals, c.Vref, baseline.f_sw, ...
        c.StepTime, c.FaultTime, c.StopTime);
    ILmax = max(signals.IL_ts.Data);
    fprintf('CASE_DONE %s seconds=%.2f Vout_ss=%.4f ripple=%.2f mV dIL=%.3f A ILmax=%.3f A\n', ...
        c.id, simSeconds, metrics.Vout_ss_V, metrics.ripple_mV, metrics.dIL_A, ILmax);

    meta = struct('caseId', c.id, 'request', c, 'modelFile', mdlPath, ...
        'sourceModel', srcMdl, ...
        'modelChecksum', Simulink.getFileChecksum(mdlPath), 'simSeconds', simSeconds, ...
        'q_hs_rds', 0.008, 'q_ls_rds', 0.0029, 'body_diode_vf', 0.8, ...
        'body_diode_ron', 0.0029);
    save(fullfile(caseDir, [c.id '.mat']), 'meta', 'signals', 'metrics', '-v7');

    row = table({c.id}, c.Vref, metrics.Vout_ss_V, metrics.Vout_dev_mV, ...
        metrics.ripple_mV, metrics.dIL_A, metrics.Duty_ss, metrics.IL_ss_A, ...
        metrics.Iout_ss_A, ILmax, metrics.Vout_min_step_V, metrics.t_recover_ms, ...
        metrics.Vout_overshoot_V, metrics.f_sw_meas_Hz, metrics.deadtime_ns, ...
        'VariableNames', {'caseId','Vref','Vout_ss_V','Vout_dev_mV','ripple_mV', ...
        'dIL_A','Duty_ss','IL_ss_A','Iout_ss_A','ILmax_A','Vout_min_step_V', ...
        't_recover_ms','Vout_overshoot_V','f_sw_meas_Hz','deadtime_ns'});
    summary = [summary; row];
end
writetable(summary, fullfile(outDir, 'summary_csd87588n.csv'));

runInfo = struct();
runInfo.version = 'v4';
runInfo.created = datestr(now, 31);
runInfo.matlabVersion = version;
runInfo.model = mdlPath;
runInfo.sourceModel = srcMdl;
runInfo.modelChecksum = Simulink.getFileChecksum(mdlPath);
runInfo.q_hs_rds = 0.008;
runInfo.q_ls_rds = 0.0029;
runInfo.body_diode_vf = 0.8;
runInfo.body_diode_ron = 0.0029;
runInfo.note = 'CSD87588N parameter update of v3; trend reference only, not measured.';
runInfo.cases = cases;
fid = fopen(fullfile(outDir, 'run_info.json'), 'w', 'n', 'utf-8');
fprintf(fid, '%s\n', jsonencode(runInfo));
fclose(fid);

close_system(mdl, 0);
fprintf('ALL_DONE\n');
