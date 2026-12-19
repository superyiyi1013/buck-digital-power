scriptDir = fileparts(mfilename('fullpath'));
outDir = fileparts(scriptDir);
addpath(scriptDir);
if ~exist('caseId', 'var') || isempty(caseId)
    caseId = 'base_5V_opt';
end
S = v3_db_load(caseId);
sig = S.signals;
A = S.meta.applied;
stepEnd = min(A.FaultTime, A.StopTime);
figDir = fullfile(outDir, 'derived', 'figures');
if ~isfolder(figDir), mkdir(figDir); end
try
    set(groot, 'defaultAxesFontName', 'SimHei');
catch
end

t = sig.Vout_ts.Time * 1e3;
v = sig.Vout_ts.Data;
tI = sig.IL_ts.Time * 1e3;
iL = sig.IL_ts.Data;
tO = sig.Iout_ts.Time * 1e3;
iO = sig.Iout_ts.Data;
tD = sig.Duty_ts.Time * 1e3;
d = sig.Duty_ts.Data;
tF = sig.Fault_ts.Time * 1e3;
flt = sig.Fault_ts.Data;
tV = sig.Vref_ts.Time * 1e3;
vr = sig.Vref_ts.Data;
tH = sig.PWM_H_ts.Time * 1e3;
vh = sig.PWM_H_ts.Data;
tL = sig.PWM_L_ts.Time * 1e3;
vl = sig.PWM_L_ts.Data;

f1 = figure('Visible', 'off', 'Position', [0 0 1200 900]);
subplot(4,1,1);
plot(t, v, 'b'); hold on; plot(tV, vr, 'k--');
grid on; ylabel('V_{out} (V)'); title(sprintf('%s: Vout and Vref', caseId));
subplot(4,1,2);
plot(tO, iO, 'r'); grid on; ylabel('I_{out} (A)'); title('Output current');
subplot(4,1,3);
plot(tI, iL, 'Color', [0 0.5 0]); grid on; ylabel('I_L (A)'); title('Inductor current');
subplot(4,1,4);
plot(tD, d, 'b'); hold on; plot(tF, flt, 'r');
grid on; ylabel('Duty / Fault'); xlabel('t (ms)'); title('Duty and fault flag');
print(f1, '-dpng', '-r150', fullfile(figDir, [caseId '_overview.png']));
close(f1);

f2 = figure('Visible', 'off', 'Position', [0 0 1000 600]);
plot(t, v, 'b'); hold on; plot(tV, vr, 'k--');
grid on; xlim([0 A.StepTime*1e3]); ylim([0 1.15*A.Vref]);
xlabel('t (ms)'); ylabel('V_{out} (V)'); title('Soft start');
print(f2, '-dpng', '-r150', fullfile(figDir, [caseId '_softstart.png']));
close(f2);

f3 = figure('Visible', 'off', 'Position', [0 0 1000 700]);
subplot(2,1,1);
plot(t, v, 'b'); grid on; xlim([(A.StepTime-0.5)*1e3 (stepEnd+0.1)*1e3]);
xlabel('t (ms)'); ylabel('V_{out} (V)'); title('Load step: Vout');
subplot(2,1,2);
plot(tO, iO, 'r'); grid on; xlim([(A.StepTime-0.5)*1e3 (stepEnd+0.1)*1e3]);
xlabel('t (ms)'); ylabel('I_{out} (A)'); title('Load step: Iout');
print(f3, '-dpng', '-r150', fullfile(figDir, [caseId '_step.png']));
close(f3);

if A.FaultTime < A.StopTime
    f4 = figure('Visible', 'off', 'Position', [0 0 1000 700]);
    subplot(2,1,1);
    plot(tO, iO, 'r'); hold on; plot(tF, flt, 'k');
    grid on; xlim([(A.FaultTime-0.2)*1e3 A.StopTime*1e3]);
    xlabel('t (ms)'); ylabel('I_{out} (A) / Fault'); title('Fault branch');
    subplot(2,1,2);
    plot(tH, vh, 'b'); hold on; plot(tL, vl, 'r');
    grid on; xlim([(A.FaultTime-0.2)*1e3 A.StopTime*1e3]);
    xlabel('t (ms)'); ylabel('Gate (V)'); title('PWM H / L');
    print(f4, '-dpng', '-r150', fullfile(figDir, [caseId '_fault.png']));
    close(f4);
end

f5 = figure('Visible', 'off', 'Position', [0 0 1000 700]);
subplot(2,1,1);
plot(t, (v - A.Vref) * 1e3, 'b'); grid on;
xlim([(A.StepTime-1.7)*1e3 (A.StepTime-0.1)*1e3]);
xlabel('t (ms)'); ylabel('V_{out} - V_{ref} (mV)'); title('Steady-state ripple (light load)');
subplot(2,1,2);
plot(tI, iL, 'Color', [0 0.5 0]); grid on;
xlim([(A.StepTime-1.7)*1e3 (A.StepTime-0.1)*1e3]);
xlabel('t (ms)'); ylabel('I_L (A)'); title('Inductor current (light load)');
print(f5, '-dpng', '-r150', fullfile(figDir, [caseId '_ripple.png']));
close(f5);

fprintf('PLOT_OK %s\n', figDir);
diary off;