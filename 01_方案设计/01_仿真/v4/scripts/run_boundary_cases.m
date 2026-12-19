% run_boundary_cases.m — 【历史脚本】v4 早期边界试点，不作为当前口径
%
% 当前最小仿真集请用 run_min_cases.m；本脚本保留仅作历史对照。
% 它保留旧工况和旧指标窗口，且不经过 apply_v4_min，结果不能代表现行 102/51 设计。
%
% 用法（MATLAB 命令行）：
%   cd 04_设计/00_仿真/v4/scripts
%   run_boundary_cases
%
% 前置：先运行 model/gen_v4_model.m 生成 v4 模型。
% 工况：1.5 A→3 A 在 20 ms 切换，22–29 ms 作为满载稳态窗口。
% 输出：../out/cases/*.mat、../out/summary_boundary_csd87588n.csv

scriptDir = fileparts(mfilename('fullpath'));
v4Dir = fileparts(scriptDir);
modelDir = fullfile(v4Dir, 'model');
outDir = fullfile(v4Dir, 'out');
caseDir = fullfile(outDir, 'cases');
if ~isfolder(caseDir), mkdir(caseDir); end
mdlPath = fullfile(modelDir, 'buck_closedloop_v4_csd87588n.slx');
if ~isfile(mdlPath)
    error('V4_MODEL_NOT_FOUND %s（先运行 model/gen_v4_model.m）', mdlPath);
end
addpath(scriptDir);
addpath(modelDir);
bdclose('all');
load_system(mdlPath);
[~, mdl] = fileparts(mdlPath);
apply_csd87588n(mdl);
baseline = v4_read_applied(mdl);
names = {'Vout_ts','IL_ts','Iout_ts','Duty_ts','Fault_ts','Vref_ts','PWM_H_ts','PWM_L_ts'};

cases = struct([]);
c = struct(); c.id='csd_5V_full_12V';   c.Vref=5;   c.Vin=12;   c.V_ov=5.5; c.R1=3.3333333333; c.R2=3.3333333333; c.Stop=30e-3; cases=[cases;c];
c = struct(); c.id='csd_5V_full_11V4';  c.Vref=5;   c.Vin=11.4; c.V_ov=5.5; c.R1=3.3333333333; c.R2=3.3333333333; c.Stop=30e-3; cases=[cases;c];
c = struct(); c.id='csd_5V_full_12V6';  c.Vref=5;   c.Vin=12.6; c.V_ov=5.5; c.R1=3.3333333333; c.R2=3.3333333333; c.Stop=30e-3; cases=[cases;c];
c = struct(); c.id='csd_3V3_full_12V';  c.Vref=3.3; c.Vin=12;   c.V_ov=3.8; c.R1=2.2;          c.R2=2.2;          c.Stop=30e-3; cases=[cases;c];
c = struct(); c.id='csd_3V3_full_11V4'; c.Vref=3.3; c.Vin=11.4; c.V_ov=3.8; c.R1=2.2;          c.R2=2.2;          c.Stop=30e-3; cases=[cases;c];

summary = table();
for k = 1:numel(cases)
    c = cases(k);
    v4_apply_baseline(mdl, baseline);
    set_param([mdl '/Ctrl'], 'Vref', num2str(c.Vref,'%.10g'));
    set_param([mdl '/Ctrl'], 'V_ov', num2str(c.V_ov,'%.10g'));
    set_param([mdl '/Vin_12V'],'dc_voltage', num2str(c.Vin,'%.10g'));
    set_param([mdl '/R_load1'],'R', num2str(c.R1,'%.10g'));
    set_param([mdl '/R_load2'],'R', num2str(c.R2,'%.10g'));
    set_param([mdl '/R_fault'],'R', '1.111111111');
    set_param([mdl '/Step_load'],'Time','20e-3');
    set_param([mdl '/Step_fault'],'Time','1');
    set_param(mdl,'StopTime',num2str(c.Stop,'%.10g'),'MaxStep','1e-7','RelTol','1e-3','Solver','ode23tb');

    fprintf('CASE_START %s\n', c.id);
    out = sim(mdl,'ReturnWorkspaceOutputs','on');
    signals = struct();
    for j=1:numel(names)
        ts = out.get(names{j});
        signals.(names{j}) = struct('Time',double(ts.Time(:)),'Data',squeeze(double(ts.Data)));
    end

    t = signals.Vout_ts.Time; v = signals.Vout_ts.Data;
    ti = signals.IL_ts.Time; iL = signals.IL_ts.Data;
    to = signals.Iout_ts.Time; io = signals.Iout_ts.Data;
    td = signals.Duty_ts.Time; d = signals.Duty_ts.Data;
    w = t >= 22e-3 & t <= 29e-3;
    wi = ti >= 22e-3 & ti <= 29e-3;
    wo = to >= 22e-3 & to <= 29e-3;
    wd = td >= 22e-3 & td <= 29e-3;
    Vss = mean(v(w)); Ioss = mean(io(wo)); Dss = mean(d(wd));
    % 逐周期纹波与 dIL（中值）
    edges = 22e-3:(1/200e3):29e-3;
    rp = nan(numel(edges)-1,1); di = rp;
    for j=1:numel(edges)-1
        mm = t>=edges(j) & t<edges(j+1);
        if sum(mm)>5, rp(j)=max(v(mm))-min(v(mm)); end
        mi = ti>=edges(j) & ti<edges(j+1);
        if sum(mi)>5, di(j)=max(iL(mi))-min(iL(mi)); end
    end
    ripple = median(rp(~isnan(rp)))*1e3;
    dIL = median(di(~isnan(di)));
    ILmax = max(iL(wi));
    % 跳载下冲（20 ms 处）
    wstep = t >= 20e-3 & t <= 25e-3;
    Vmin = min(v(wstep));

    meta = struct('caseId', c.id, 'request', c, 'modelFile', mdlPath, ...
        'modelChecksum', Simulink.getFileChecksum(mdlPath), ...
        'q_hs_rds', 0.008, 'q_ls_rds', 0.0029, ...
        'body_diode_vf', 0.8, 'body_diode_ron', 0.0029, ...
        'steadyWindow', [22e-3 29e-3]);
    metrics = struct('Vout_ss_V', Vss, 'Vout_dev_mV', (Vss-c.Vref)*1e3, ...
        'ripple_mV', ripple, 'dIL_A', dIL, 'Duty_ss', Dss, ...
        'Iout_ss_A', Ioss, 'ILmax_A', ILmax, ...
        'Vout_min_step_V', Vmin, 'step_dev_pct', (Vmin-c.Vref)/c.Vref*100);
    save(fullfile(caseDir,[c.id '.mat']),'meta','signals','metrics','-v7');

    row = table({c.id}, c.Vref, c.Vin, Vss, (Vss-c.Vref)*1e3, ripple, dIL, ...
        Dss, Ioss, ILmax, Vmin, (Vmin-c.Vref)/c.Vref*100, ...
        'VariableNames',{'caseId','Vref','Vin','Vout_ss_V','Vout_dev_mV','ripple_mV', ...
        'dIL_A','Duty_ss','Iout_ss_A','ILmax_A','Vout_min_step_V','step_dev_pct'});
    summary=[summary;row];
    fprintf('CASE_DONE %s Vout=%.4f ripple=%.2f dIL=%.3f ILmax=%.3f D=%.3f\n', ...
        c.id, Vss, ripple, dIL, ILmax, Dss);
end
writetable(summary, fullfile(outDir,'summary_boundary_csd87588n.csv'));
close_system(mdl,0);
fprintf('ALL_DONE\n');
