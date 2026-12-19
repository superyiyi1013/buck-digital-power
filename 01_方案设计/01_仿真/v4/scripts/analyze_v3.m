% analyze_v3.m — v4 只读分析：读取 v3 已保存工况，不修改模型
%
% 用途：在不重跑仿真的前提下，补看 v3 的 IL 峰值、跳载偏差等指标。
% 输入：../v3/out/db/cases/*.mat（只读）
% 输出：命令行摘要；不写文件。
%
% 注意：模型没有保存输入电流信号，本脚本不计算效率；
% 效率只能按导通/死区/辅助电源粗算，不能写成实测。

scriptDir = fileparts(mfilename('fullpath'));
v4Dir = fileparts(scriptDir);
simRoot = fileparts(v4Dir);
baseDir = fullfile(simRoot, 'v3', 'out', 'db', 'cases');
cases = {'base_5V_opt', 'long_steady_5V'};
for k = 1:numel(cases)
    cid = cases{k};
    S = load(fullfile(baseDir, [cid '.mat']));
    sig = S.signals; m = S.metrics; meta = S.meta;
    t  = sig.Vout_ts.Time(:);  v  = sig.Vout_ts.Data(:);
    ti = sig.IL_ts.Time(:);    iL = sig.IL_ts.Data(:);
    to = sig.Iout_ts.Time(:);  io = sig.Iout_ts.Data(:);
    Vin = meta.applied.Vin; Vref = meta.applied.Vref;
    StepTime = meta.applied.StepTime; FaultTime = meta.applied.FaultTime;
    StopTime = meta.applied.StopTime;

    % 统一到 1 us 栅格
    tq = (0:1e-6:StopTime).';
    Vq  = interp1(t, v, tq, 'linear', 'extrap');
    Iq  = interp1(ti, iL, tq, 'linear', 'extrap');
    Ioq = interp1(to, io, tq, 'linear', 'extrap');

    ILmax_all = max(Iq);
    if FaultTime < StopTime
        wf = tq >= FaultTime & tq <= StopTime;
        ILmax_fault = max(Iq(wf));
    else
        ILmax_fault = NaN;
    end

    if isfinite(StepTime) && StepTime < StopTime
        wstep = tq >= StepTime & tq <= min(StopTime, FaultTime);
        Vmin = min(Vq(wstep));
        Vmax = max(Vq(wstep));
        dev_min_pct = (Vmin - Vref) / Vref * 100;
        dev_max_pct = (Vmax - Vref) / Vref * 100;
    else
        Vmin = NaN; Vmax = NaN; dev_min_pct = NaN; dev_max_pct = NaN;
    end

    fprintf('CASE %s\n', cid);
    fprintf('  Vout_ss=%.4f V (dev %.1f mV), ripple=%.2f mV, dIL=%.3f A\n', ...
        m.Vout_ss_V, m.Vout_dev_mV, m.ripple_mV, m.dIL_A);
    fprintf('  IL_ss=%.3f A, Iout_ss=%.3f A, Duty=%.4f, fsw=%.0f Hz, dead=%.0f ns\n', ...
        m.IL_ss_A, m.Iout_ss_A, m.Duty_ss, m.f_sw_meas_Hz, m.deadtime_ns);
    fprintf('  ILmax_all=%.3f A, ILmax_fault=%.3f A\n', ILmax_all, ILmax_fault);
    fprintf('  step: Vmin=%.4f V (%.2f %%), Vmax=%.4f V (%.2f %%)\n', ...
        Vmin, dev_min_pct, Vmax, dev_max_pct);
    fprintf('  efficiency: not computed (model has no input-current signal; Vin=%g V)\n', Vin);
end
