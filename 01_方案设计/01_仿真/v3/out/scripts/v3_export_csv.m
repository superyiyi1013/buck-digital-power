scriptDir = fileparts(mfilename('fullpath'));
outDir = fileparts(scriptDir);
addpath(scriptDir);
if ~exist('caseId', 'var') || isempty(caseId)
    caseId = 'base_5V_opt';
end
S = v3_db_load(caseId);
sig = S.signals;
Tend = S.meta.applied.StopTime;
derivedDir = fullfile(outDir, 'derived');
if ~isfolder(derivedDir), mkdir(derivedDir); end

tq = (0:1e-6:Tend).';
Vq = interp1(sig.Vout_ts.Time, sig.Vout_ts.Data, tq, 'linear', 'extrap');
Iq = interp1(sig.IL_ts.Time, sig.IL_ts.Data, tq, 'linear', 'extrap');
Ioq = interp1(sig.Iout_ts.Time, sig.Iout_ts.Data, tq, 'linear', 'extrap');
Dq = interp1(sig.Duty_ts.Time, sig.Duty_ts.Data, tq, 'linear', 'extrap');
Fq = interp1(sig.Fault_ts.Time, sig.Fault_ts.Data, tq, 'previous', 'extrap');
Vrq = interp1(sig.Vref_ts.Time, sig.Vref_ts.Data, tq, 'linear', 'extrap');
PHq = interp1(sig.PWM_H_ts.Time, sig.PWM_H_ts.Data, tq, 'previous', 'extrap');
PLq = interp1(sig.PWM_L_ts.Time, sig.PWM_L_ts.Data, tq, 'previous', 'extrap');

T = table(tq, Vq, Iq, Ioq, Dq, Fq, Vrq, PHq, PLq, ...
    'VariableNames', {'t_s','Vout_V','IL_A','Iout_A','Duty', ...
    'Fault','Vref_V','PWM_H_V','PWM_L_V'});
csvFile = fullfile(derivedDir, [caseId '_1us.csv']);
writetable(T, csvFile);
fprintf('CSV_OK %s rows=%d\n', csvFile, height(T));
diary off;