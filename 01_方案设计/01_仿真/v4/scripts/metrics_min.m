function m = metrics_min(sig, c, f_sw)
% metrics_min — 最小仿真集的稳态/启动/跳载/保护指标。
%
% sig : 包含 Vout_ts/IL_ts/Iout_ts/Duty_ts/Fault_ts/PWM_H_ts/PWM_L_ts
% c   : 工况结构体（Vref/SteadyStart/SteadyEnd/StepTime/FaultTime/StopTime/DoStep/DoFault）
% f_sw: 开关频率 [Hz]
%
% 口径：
%   - 稳态窗口由 c.SteadyStart/c.SteadyEnd 明确给出，不再用“阶跃前 1.5 ms”；
%   - 纹波/ΔIL 取逐周期中值；
%   - 保护指标只看首次关断前，不把重试后的电流尖峰当短路峰值。

if nargin < 3 || isempty(f_sw)
    f_sw = 200e3;
end

[tV, v] = get_ts(sig, 'Vout_ts');
[tI, iL] = get_ts(sig, 'IL_ts');
[tO, iO] = get_ts(sig, 'Iout_ts');
[tD, d] = get_ts(sig, 'Duty_ts');
[tF, f] = get_ts(sig, 'Fault_ts');
[tH, vh] = get_ts(sig, 'PWM_H_ts');
[tL, vl] = get_ts(sig, 'PWM_L_ts');

m = struct( ...
    'Vout_ss_V', NaN, 'Vout_dev_mV', NaN, 'ripple_mV', NaN, ...
    'dIL_A', NaN, 'Duty_ss', NaN, 'IL_ss_A', NaN, 'Iout_ss_A', NaN, ...
    'ILmax_ss_A', NaN, 'ILmax_run_A', NaN, ...
    'Vout_min_step_V', NaN, 'Vout_max_step_V', NaN, ...
    'step_dev_pct', NaN, 'step_over_pct', NaN, 't_recover_ms', NaN, ...
    't_softstart_ms', NaN, 'Vout_overshoot_mV', NaN, 'ILmax_start_A', NaN, ...
    'f_sw_meas_Hz', NaN, 'deadtime_ns', NaN, ...
    'fault_first_ms', NaN, 'trip_delay_us', NaN, 'IL_at_trip_A', NaN, ...
    'ILmax_before_trip_A', NaN, 'IL_gt_5p5_before_trip', NaN, ...
    'fault_final', NaN, 'fault_count', NaN);

ssStart = c.SteadyStart;
ssEnd = min(c.SteadyEnd, c.StopTime);

% ---- 稳态 ----
wV = tV >= ssStart & tV <= ssEnd;
wI = tI >= ssStart & tI <= ssEnd;
wO = tO >= ssStart & tO <= ssEnd;
wD = tD >= ssStart & tD <= ssEnd;
if any(wV)
    m.Vout_ss_V = mean(v(wV));
    m.Vout_dev_mV = (m.Vout_ss_V - c.Vref) * 1e3;
end
if any(wI)
    m.IL_ss_A = mean(iL(wI));
    m.ILmax_ss_A = max(iL(wI));
end
if any(wO)
    m.Iout_ss_A = mean(iO(wO));
end
if any(wD)
    m.Duty_ss = mean(d(wD));
end
if ~isempty(iL)
    m.ILmax_run_A = max(iL);
end

% ---- 逐周期纹波与 ΔIL ----
edges = ssStart:(1 / f_sw):ssEnd;
if numel(edges) >= 2
    rp = nan(numel(edges) - 1, 1);
    di = rp;
    for k = 1:numel(edges) - 1
        mm = tV >= edges(k) & tV < edges(k + 1);
        if sum(mm) > 5
            rp(k) = max(v(mm)) - min(v(mm));
        end
        mi = tI >= edges(k) & tI < edges(k + 1);
        if sum(mi) > 5
            di(k) = max(iL(mi)) - min(iL(mi));
        end
    end
    if any(~isnan(rp))
        m.ripple_mV = median(rp(~isnan(rp))) * 1e3;
    end
    if any(~isnan(di))
        m.dIL_A = median(di(~isnan(di)));
    end
end

% ---- 启动 ----
startEnd = ssStart;
if isfield(c, 'DoStep') && c.DoStep
    startEnd = min(startEnd, c.StepTime - 0.1e-3);
end
wStart = tV <= startEnd;
i0 = find(tV <= startEnd & v >= 0.98 * c.Vref, 1, 'first');
if ~isempty(i0)
    m.t_softstart_ms = tV(i0) * 1e3;
end
if any(wStart)
    m.Vout_overshoot_mV = (max(v(wStart)) - c.Vref) * 1e3;
end
if any(tI <= startEnd)
    m.ILmax_start_A = max(iL(tI <= startEnd));
end

% ---- 跳载 ----
if isfield(c, 'DoStep') && c.DoStep
    stepEnd = min(c.StepTime + 5e-3, c.StopTime);
    wS = tV >= c.StepTime & tV <= stepEnd;
    if any(wS)
        m.Vout_min_step_V = min(v(wS));
        m.Vout_max_step_V = max(v(wS));
        m.step_dev_pct = (m.Vout_min_step_V - c.Vref) / c.Vref * 100;
        m.step_over_pct = (m.Vout_max_step_V - c.Vref) / c.Vref * 100;
        outside = find(tV >= c.StepTime & tV <= stepEnd & ...
            abs(v - c.Vref) > 0.01 * c.Vref);
        if isempty(outside)
            m.t_recover_ms = 0;
        else
            m.t_recover_ms = (tV(outside(end)) - c.StepTime) * 1e3;
        end
    end
end

% ---- 开关频率/死区（稳态窗口）----
riseH = find(vh(1:end-1) < 5 & vh(2:end) >= 5);
trH = tH(riseH);
trH = trH(trH >= ssStart & trH <= ssEnd);
if numel(trH) > 2
    m.f_sw_meas_Hz = 1 / median(diff(trH));
end

fallH = find(vh(1:end-1) >= 5 & vh(2:end) < 5);
tfH = tH(fallH);
tfH = tfH(tfH >= ssStart & tfH <= ssEnd);
riseL = find(vl(1:end-1) < 5 & vl(2:end) >= 5);
trL = tL(riseL);
dt = [];
for k = 1:numel(tfH)
    j = find(trL > tfH(k), 1, 'first');
    if ~isempty(j)
        dt(end + 1) = trL(j) - tfH(k); %#ok<AGROW>
    end
end
dt = dt(dt > 0 & dt < 1e-6);
if ~isempty(dt)
    m.deadtime_ns = median(dt) * 1e9;
end

% ---- 首次硬件关断 ----
if isfield(c, 'DoFault') && c.DoFault
    iF = find(tF >= c.FaultTime & f >= 0.5, 1, 'first');
    if ~isempty(iF)
        m.fault_first_ms = tF(iF) * 1e3;
    end

    vlOnH = interp1(tL, vl, tH, 'linear', 0);
    off = (vh < 5) & (vlOnH < 5);
    dtH = median(diff(tH));
    if isnan(dtH) || dtH <= 0
        nHold = 5;
    else
        nHold = max(1, ceil(1e-6 / dtH));
    end
    startIdx = find(tH >= c.FaultTime, 1, 'first');
    tripIdx = NaN;
    if ~isempty(startIdx)
        for k = startIdx:numel(off) - nHold + 1
            if all(off(k:k + nHold - 1))
                tripIdx = k;
                break;
            end
        end
    end
    if ~isnan(tripIdx)
        m.trip_delay_us = (tH(tripIdx) - c.FaultTime) * 1e6;
        m.IL_at_trip_A = interp1(tI, iL, tH(tripIdx), 'linear', NaN);
        wPre = tI >= c.FaultTime & tI <= tH(tripIdx);
        if any(wPre)
            m.ILmax_before_trip_A = max(iL(wPre));
            m.IL_gt_5p5_before_trip = double(m.ILmax_before_trip_A > 5.5);
        end
    end

    if ~isempty(f)
        m.fault_final = f(end);
        riseF = find(diff(f >= 0.5) > 0);
        if isempty(riseF)
            m.fault_count = 0;
        else
            m.fault_count = sum(tF(min(riseF + 1, numel(tF))) >= c.FaultTime);
        end
    end
end
end

% -------------------------------------------------------------------------
function [t, y] = get_ts(sig, name)
ts = sig.(name);
t = double(ts.Time(:));
y = squeeze(double(ts.Data));
y = y(:);
end
