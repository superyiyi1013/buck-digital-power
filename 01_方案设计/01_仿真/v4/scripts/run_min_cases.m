% run_min_cases.m — v4 最小仿真集：11 个关键工况
%
% 用法（MATLAB 命令行）：
%   cd 04_设计/00_仿真/v4/scripts
%   run_min_cases
%
% 前置：model/buck_closedloop_v4_csd87588n.slx 已由 model/gen_v4_model.m 生成，
%       或至少是 v3 副本（本脚本会调用 apply_v4_min 写入全部最小集参数）。
%
% 输出：
%   ../out/cases_min/<caseId>.mat
%   ../out/summary_min.csv
%   ../out/run_info_min.json
%   ../logs/run_min_*.log
%
% 口径：只验证 5 个关键命题（稳压/纹波/跳载/启动/保护逻辑），
%       效率、温升、NTC 与输入热插拔不在本仿真范围。

scriptDir = fileparts(mfilename('fullpath'));
v4Dir = fileparts(scriptDir);
modelDir = fullfile(v4Dir, 'model');
outDir = fullfile(v4Dir, 'out');
caseDir = fullfile(outDir, 'cases_min');
logDir = fullfile(v4Dir, 'logs');
mdlPath = fullfile(modelDir, 'buck_closedloop_v4_csd87588n.slx');

for d = {outDir, caseDir, logDir}
    if ~isfolder(d{1}), mkdir(d{1}); end
end
if ~isfile(mdlPath)
    error('V4_MODEL_NOT_FOUND %s（先运行 model/gen_v4_model.m）', mdlPath);
end

logFile = fullfile(logDir, ['run_min_' datestr(now, 'yyyymmdd_HHMMSS') '.log']);
diary(logFile);
diary on;
cleanup = onCleanup(@() diary('off')); %#ok<NASGU>

fprintf('=== v4_run_min_cases start %s ===\n', datestr(now, 31));
fprintf('MODEL=%s\n', mdlPath);

addpath(scriptDir);
addpath(modelDir);
[~, mdl] = fileparts(mdlPath);
if bdIsLoaded(mdl)
    close_system(mdl, 0);
end
load_system(mdlPath);
apply_v4_min(mdl);
baseline = v4_check_params(mdl);
fprintf('BASELINE Vref=%g Vin=%g fsw=%g fctrl=%g Cesr=%g t_fast=%gus\n', ...
    baseline.Vref, baseline.Vin, baseline.f_sw, baseline.mask.f_ctrl, ...
    baseline.Cesr, baseline.mask.t_fast * 1e6);

names = {'Vout_ts','IL_ts','Iout_ts','Duty_ts','Fault_ts','Vref_ts','PWM_H_ts','PWM_L_ts'};

% 统一字段，便于 cell 转 struct array 和 JSON。
base = struct('id', '', 'desc', '', 'Vref', 5, 'Vin', 12, 'V_ov', 5.5, ...
    'R1', 3.3333333333, 'R2', 3.3333333333, 'R_fault', 1.111111111, ...
    'StepTime', 20e-3, 'FaultTime', 1, 'StopTime', 30e-3, ...
    'StepBefore', '0', 'StepAfter', '1', 'FaultBefore', '0', 'FaultAfter', '1', ...
    'Cesr', 0.01, 't_fast', 1e-6, ...
    'SteadyStart', 22e-3, 'SteadyEnd', 29e-3, ...
    'DoStep', true, 'DoFault', false);

cases = {};

% 1) 5 V/3 A 满载启动：3 A 从 0 开始，看软启动/IL 峰值/稳态
c = base; c.id = 'min_5V_start_3A';
c.desc = '5V/3A 12V 满载启动';
c.R1 = 5 / 3; c.R2 = 1e9; c.StepTime = 1; c.DoStep = false;
c.SteadyStart = 20e-3; c.SteadyEnd = 29e-3; c.StopTime = 30e-3;
cases{end + 1} = c; %#ok<SAGROW>

% 2) 5 V/3 A 11.4 V：最大占空比 + 1.5->3 A
c = base; c.id = 'min_5V_11V4';
c.desc = '5V/3A 11.4V 最大占空比';
c.Vin = 11.4;
cases{end + 1} = c;

% 3) 5 V/3 A 12.6 V：最大纹波/峰值 + 1.5->3 A
c = base; c.id = 'min_5V_12V6';
c.desc = '5V/3A 12.6V 最大纹波';
c.Vin = 12.6;
cases{end + 1} = c;

% 4) 同 3，ESR 50 mΩ：纹波悲观界
c = base; c.id = 'min_5V_12V6_esr50';
c.desc = '5V/3A 12.6V ESR 50mΩ 纹波上界';
c.Vin = 12.6; c.Cesr = 0.05;
cases{end + 1} = c;

% 5) 3.3 V/3 A 12.6 V：3.3 V 最差纹波
c = base; c.id = 'min_3V3_12V6';
c.desc = '3.3V/3A 12.6V 最差纹波';
c.Vref = 3.3; c.V_ov = 3.8; c.Vin = 12.6; c.R1 = 2.2; c.R2 = 2.2;
cases{end + 1} = c;

% 6) 3.3 V/3 A 11.4 V：3.3 V 最大占空比
c = base; c.id = 'min_3V3_11V4';
c.desc = '3.3V/3A 11.4V 最大占空比';
c.Vref = 3.3; c.V_ov = 3.8; c.Vin = 11.4; c.R1 = 2.2; c.R2 = 2.2;
cases{end + 1} = c;

% 7) 5 V 3 A -> 1.5 A 卸载：看 OVP/过冲/恢复
c = base; c.id = 'min_5V_stepdown';
c.desc = '5V 3A->1.5A 卸载';
c.StepBefore = '1'; c.StepAfter = '0';
cases{end + 1} = c;

% 8) 5 V 3.9 A 负载：验证 3.6 A 软件限流
c = base; c.id = 'min_5V_ilim_3p9A';
c.desc = '5V 3.9A 负载 3.6A 限流';
c.R1 = 5 / 3.9; c.R2 = 1e9; c.StepTime = 1; c.DoStep = false;
c.SteadyStart = 12e-3; c.SteadyEnd = 19e-3; c.StopTime = 20e-3;
cases{end + 1} = c;

% 9) 5 V 真短路，等效链延迟 1.0 µs
c = base; c.id = 'min_5V_short_1us';
c.desc = '5V 0.1Ω 短路，链路 1.0us';
c.R1 = 3.3333333333; c.R2 = 1e9; c.R_fault = 0.1;
c.StepTime = 1; c.FaultTime = 16e-3; c.StopTime = 17e-3;
c.SteadyStart = 12e-3; c.SteadyEnd = 15.9e-3;
c.DoStep = false; c.DoFault = true; c.t_fast = 1e-6;
cases{end + 1} = c;

% 10) 5 V 真短路，等效链延迟 2.0 µs
c = base; c.id = 'min_5V_short_2us';
c.desc = '5V 0.1Ω 短路，链路 2.0us 最坏界';
c.R1 = 3.3333333333; c.R2 = 1e9; c.R_fault = 0.1;
c.StepTime = 1; c.FaultTime = 16e-3; c.StopTime = 17e-3;
c.SteadyStart = 12e-3; c.SteadyEnd = 15.9e-3;
c.DoStep = false; c.DoFault = true; c.t_fast = 2e-6;
cases{end + 1} = c;

% 11) 5 V/2 A 稳态：回答“2 A 是否更从容”
c = base; c.id = 'min_5V_2A';
c.desc = '5V/2A 稳态';
c.R1 = 2.5; c.R2 = 1e9; c.StepTime = 1; c.DoStep = false;
c.SteadyStart = 12e-3; c.SteadyEnd = 19e-3; c.StopTime = 20e-3;
cases{end + 1} = c;

summary = table();
for k = 1:numel(cases)
    c = cases{k};
    v4_apply_baseline(mdl, baseline);

    set_param([mdl '/Ctrl'], 'Vref', num2str(c.Vref, '%.10g'), ...
        'V_ov', num2str(c.V_ov, '%.10g'), ...
        't_fast', num2str(c.t_fast, '%.10g'));
    set_param([mdl '/Vin_12V'], 'dc_voltage', num2str(c.Vin, '%.10g'));
    set_param([mdl '/R_load1'], 'R', num2str(c.R1, '%.10g'));
    set_param([mdl '/R_load2'], 'R', num2str(c.R2, '%.10g'));
    set_param([mdl '/R_fault'], 'R', num2str(c.R_fault, '%.10g'));
    set_param([mdl '/C_374uF'], 'r', num2str(c.Cesr, '%.10g'));
    set_param([mdl '/Step_load'], 'Time', num2str(c.StepTime, '%.10g'), ...
        'Before', c.StepBefore, 'After', c.StepAfter);
    set_param([mdl '/Step_fault'], 'Time', num2str(c.FaultTime, '%.10g'), ...
        'Before', c.FaultBefore, 'After', c.FaultAfter);
    set_param(mdl, 'StopTime', num2str(c.StopTime, '%.10g'), ...
        'MaxStep', '1e-7', 'RelTol', '1e-3', 'Solver', 'ode23tb');

    fprintf('CASE_START %s (%s)\n', c.id, c.desc);
    t0 = tic;
    out = sim(mdl, 'ReturnWorkspaceOutputs', 'on');
    simSeconds = toc(t0);

    signals = struct();
    for j = 1:numel(names)
        ts = out.get(names{j});
        signals.(names{j}) = struct('Time', double(ts.Time(:)), ...
            'Data', squeeze(double(ts.Data)));
    end
    m = metrics_min(signals, c, baseline.f_sw);

    fprintf(['CASE_DONE %s seconds=%.2f Vout=%.4f ripple=%.2f mV dIL=%.3f A ' ...
        'ILmax=%.3f A trip=%.2f us IL@trip=%.3f A\n'], ...
        c.id, simSeconds, m.Vout_ss_V, m.ripple_mV, m.dIL_A, ...
        m.ILmax_run_A, m.trip_delay_us, m.IL_at_trip_A);

    meta = struct('caseId', c.id, 'description', c.desc, 'case', c, ...
        'modelFile', mdlPath, 'modelChecksum', Simulink.getFileChecksum(mdlPath), ...
        'simSeconds', simSeconds, 'matlabVersion', version, ...
        'q_hs_rds', baseline.q_hs_rds, 'q_ls_rds', baseline.q_ls_rds, ...
        'body_vf', baseline.body_vf, 'body_ron', baseline.body_ron, ...
        'Cesr', c.Cesr, 't_fast', c.t_fast, ...
        'Cfarad', baseline.Cfarad, 'L', baseline.L, ...
        'Ldcr', baseline.Ldcr, 'Rshunt', baseline.Rshunt, ...
        'VoutStep', baseline.VoutStep, 'IoutStep', baseline.IoutStep, ...
        'DutyStep', baseline.DutyStep, ...
        'VoutDen', baseline.VoutDen, 'IoutDen', baseline.IoutDen);
    metrics = m; %#ok<NASGU>
    save(fullfile(caseDir, [c.id '.mat']), 'meta', 'signals', 'metrics', '-v7');

    row = table({c.id}, {c.desc}, c.Vref, c.Vin, c.Cesr, c.t_fast * 1e6, ...
        m.Vout_ss_V, m.Vout_dev_mV, m.ripple_mV, m.dIL_A, m.Duty_ss, ...
        m.IL_ss_A, m.Iout_ss_A, m.ILmax_ss_A, m.ILmax_run_A, ...
        m.Vout_min_step_V, m.step_dev_pct, m.Vout_max_step_V, m.step_over_pct, ...
        m.t_recover_ms, m.t_softstart_ms, m.Vout_overshoot_mV, m.ILmax_start_A, ...
        m.f_sw_meas_Hz, m.deadtime_ns, m.fault_first_ms, m.trip_delay_us, ...
        m.IL_at_trip_A, m.ILmax_before_trip_A, m.IL_gt_5p5_before_trip, ...
        m.fault_final, m.fault_count, ...
        'VariableNames', {'caseId','description','Vref','Vin','Cesr','t_fast_us', ...
        'Vout_ss_V','Vout_dev_mV','ripple_mV','dIL_A','Duty_ss','IL_ss_A', ...
        'Iout_ss_A','ILmax_ss_A','ILmax_run_A','Vout_min_step_V','step_dev_pct', ...
        'Vout_max_step_V','step_over_pct','t_recover_ms','t_softstart_ms', ...
        'Vout_overshoot_mV','ILmax_start_A','f_sw_meas_Hz','deadtime_ns', ...
        'fault_first_ms','trip_delay_us','IL_at_trip_A','ILmax_before_trip_A', ...
        'IL_gt_5p5_before_trip','fault_final','fault_count'});
    summary = [summary; row]; %#ok<AGROW>
end

writetable(summary, fullfile(outDir, 'summary_min.csv'));

runInfo = struct();
runInfo.version = 'v4-min';
runInfo.created = datestr(now, 31);
runInfo.matlabVersion = version;
runInfo.model = mdlPath;
runInfo.modelChecksum = Simulink.getFileChecksum(mdlPath);
runInfo.q_hs_rds = baseline.q_hs_rds;
runInfo.q_ls_rds = baseline.q_ls_rds;
runInfo.body_vf = baseline.body_vf;
runInfo.body_ron = baseline.body_ron;
runInfo.Cfarad = baseline.Cfarad;
runInfo.L = baseline.L;
runInfo.Ldcr = baseline.Ldcr;
runInfo.Rshunt = baseline.Rshunt;
runInfo.VoutStep = baseline.VoutStep;
runInfo.IoutStep = baseline.IoutStep;
runInfo.DutyStep = baseline.DutyStep;
runInfo.VoutDen = baseline.VoutDen;
runInfo.IoutDen = baseline.IoutDen;
runInfo.note = 'Minimal simulation set; trend/logic evidence only, not measured.';
runInfo.cases = [cases{:}];
fid = fopen(fullfile(outDir, 'run_info_min.json'), 'w', 'n', 'utf-8');
fprintf(fid, '%s\n', jsonencode(runInfo));
fclose(fid);

close_system(mdl, 0);
fprintf('ALL_DONE\n');
