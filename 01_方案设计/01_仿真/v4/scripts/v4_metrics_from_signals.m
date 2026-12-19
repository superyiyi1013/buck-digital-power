function m = v4_metrics_from_signals(sig, Vref, f_sw, StepTime, FaultTime, StopTime)
% v4_metrics_from_signals — 【历史脚本】旧指标口径，不作为当前口径
% 当前最小仿真集请用 metrics_min.m；本函数保留仅作历史对照。
% 旧口径的稳态窗口取在 StepTime 之前，不能用于 3 A 满载统计。
% v4 自包含副本，源自 v3/out/scripts/v3_metrics_from_signals.m；
% 口径与 v3 保持一致，便于和 v3 结果对照。
if nargin < 4 || isempty(StepTime), StepTime = 12e-3; end
if nargin < 5 || isempty(FaultTime), FaultTime = 16e-3; end
if nargin < 6 || isempty(StopTime), StopTime = 20e-3; end

t = sig.Vout_ts.Time(:);
v = sig.Vout_ts.Data(:);
ti = sig.IL_ts.Time(:);
iL = sig.IL_ts.Data(:);
to = sig.Iout_ts.Time(:);
iO = sig.Iout_ts.Data(:);
td = sig.Duty_ts.Time(:);
d = sig.Duty_ts.Data(:);
tf = sig.Fault_ts.Time(:);
f = sig.Fault_ts.Data(:);
th = sig.PWM_H_ts.Time(:);
vh = sig.PWM_H_ts.Data(:);
tl = sig.PWM_L_ts.Time(:);
vl = sig.PWM_L_ts.Data(:);

m = struct();
m.nSamples = numel(t);

i0 = find(t <= StepTime & v >= 0.98 * Vref, 1, 'first');
if isempty(i0)
    m.t_softstart_ms = NaN;
else
    m.t_softstart_ms = t(i0) * 1e3;
end
m.Vout_overshoot_V = max(v(t <= StepTime - 0.1e-3)) - Vref;

ssStart = max(0.5e-3, StepTime - 1.5e-3);
ssEnd = StepTime - 0.1e-3;
w = t >= ssStart & t <= ssEnd;
wI = ti >= ssStart & ti <= ssEnd;
wO = to >= ssStart & to <= ssEnd;
wD = td >= ssStart & td <= ssEnd;

m.Vout_ss_V = mean(v(w));
m.Vout_dev_mV = (m.Vout_ss_V - Vref) * 1e3;
m.Vout_std_mV = std(v(w)) * 1e3;
m.IL_ss_A = mean(iL(wI));
m.Iout_ss_A = mean(iO(wO));
m.Duty_ss = mean(d(wD));
m.Duty_min = min(d(wD));
m.Duty_max = max(d(wD));

edges = ssStart:(1/f_sw):ssEnd;
rp = nan(max(numel(edges)-1, 0), 1);
di = rp;
for k = 1:numel(edges)-1
    mm = t >= edges(k) & t < edges(k+1);
    if sum(mm) > 5
        rp(k) = max(v(mm)) - min(v(mm));
    end
    mi = ti >= edges(k) & ti < edges(k+1);
    if sum(mi) > 5
        di(k) = max(iL(mi)) - min(iL(mi));
    end
end
if any(~isnan(rp))
    m.ripple_mV = median(rp(~isnan(rp))) * 1e3;
else
    m.ripple_mV = NaN;
end
if any(~isnan(di))
    m.dIL_A = median(di(~isnan(di)));
else
    m.dIL_A = NaN;
end

stepEnd = min(FaultTime, StopTime);
settleEnd = stepEnd;
if FaultTime < StopTime
    settleEnd = max(StepTime, FaultTime - 0.1e-3);
end
idxStep = find(t >= StepTime & t <= settleEnd);
if isempty(idxStep)
    m.Vout_min_step_V = NaN;
    m.t_Vmin_step_ms = NaN;
else
    [m.Vout_min_step_V, j] = min(v(idxStep));
    iMin = idxStep(j);
    m.t_Vmin_step_ms = t(iMin) * 1e3;
end
if isempty(idxStep)
    m.t_recover_ms = NaN;
else
    outside = find(t >= StepTime & t <= settleEnd & ...
        abs(v - Vref) > 0.01 * Vref);
    if isempty(outside)
        m.t_recover_ms = 0;
    else
        m.t_recover_ms = (t(outside(end)) - StepTime) * 1e3;
    end
end
w3 = t >= (StepTime + 0.5e-3) & t <= (settleEnd - 0.1e-3);
if any(w3)
    m.Vout_3A_V = mean(v(w3));
else
    m.Vout_3A_V = NaN;
end

if FaultTime < StopTime
    wF = to >= FaultTime & to <= StopTime;
    m.Iout_max_fault_A = max(iO(wF));
    iF = find(tf >= FaultTime & f >= 0.5, 1, 'first');
    if isempty(iF)
        m.fault_first_ms = NaN;
    else
        m.fault_first_ms = tf(iF) * 1e3;
    end
    m.fault_final = f(end);
else
    m.Iout_max_fault_A = NaN;
    m.fault_first_ms = NaN;
    m.fault_final = NaN;
end

rise = find(vh(1:end-1) < 5 & vh(2:end) >= 5);
tr = th(rise);
tr = tr(tr >= 1e-3 & tr <= ssEnd);
if numel(tr) > 2
    m.f_sw_meas_Hz = 1 / median(diff(tr));
else
    m.f_sw_meas_Hz = NaN;
end

fallH = find(vh(1:end-1) >= 5 & vh(2:end) < 5);
tfH = th(fallH);
tfH = tfH(tfH >= 1e-3 & tfH <= ssEnd);
riseL = find(vl(1:end-1) < 5 & vl(2:end) >= 5);
trL = tl(riseL);
dt = [];
for k = 1:numel(tfH)
    j = find(trL > tfH(k), 1, 'first');
    if ~isempty(j)
        dt(end+1) = trL(j) - tfH(k); %#ok<AGROW>
    end
end
dt = dt(dt > 0 & dt < 1e-6);
if isempty(dt)
    m.deadtime_ns = NaN;
else
    m.deadtime_ns = median(dt) * 1e9;
end
end
