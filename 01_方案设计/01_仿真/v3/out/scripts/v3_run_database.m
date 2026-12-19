scriptDir = fileparts(mfilename('fullpath'));
outDir = fileparts(scriptDir);
v3Dir = fileparts(outDir);
origPath = fullfile(v3Dir, 'buck_closedloop_v3.slx');
mdlPath = fullfile(v3Dir, 'buck_closedloop_v3_simfix.slx');
dbDir = fullfile(outDir, 'db');
caseDir = fullfile(dbDir, 'cases');
logDir = fullfile(outDir, 'logs');
if ~isfolder(caseDir), mkdir(caseDir); end
if ~isfolder(logDir), mkdir(logDir); end
addpath(scriptDir);

SKIP_EXISTING = true;
FORCE_RERUN = false;
names = {'Vout_ts','IL_ts','Iout_ts','Duty_ts','Fault_ts', ...
    'Vref_ts','PWM_H_ts','PWM_L_ts'};

logFile = fullfile(logDir, ['run_' datestr(now, 'yyyymmdd_HHMMSS') '.log']);
diary(logFile);
diary on;
fprintf('=== v3_run_database start %s ===\n', datestr(now, 31));
fprintf('MODEL=%s\n', mdlPath);
if ~isfile(mdlPath)
    error('FIX_MODEL_NOT_FOUND %s (run v3_make_simfix.m first)', mdlPath);
end

try
    modelChecksum = Simulink.getFileChecksum(mdlPath);
catch
    modelChecksum = '';
end
try
    origChecksum = Simulink.getFileChecksum(origPath);
catch
    origChecksum = '';
end
fprintf('MODEL_CHECKSUM=%s\n', modelChecksum);
fprintf('ORIG_CHECKSUM=%s\n', origChecksum);

bdclose('all');
load_system(mdlPath);
[~, mdl] = fileparts(mdlPath);
fprintf('LOADED=%s\n', mdl);

if getSimulinkBlockHandle([mdl '/Ctrl/CmpLon']) < 0
    error('FIX_MODEL_MISSING_CmpLon %s (rerun v3_make_simfix.m)', mdlPath);
end
fprintf('FIX_MODEL_OK CmpLon present\n');

baseline = v3_read_applied(mdl);
fprintf('BASELINE Vref=%g Vin=%g f_sw=%g f_ctrl=%g StopTime=%g\n', ...
    baseline.Vref, baseline.Vin, baseline.f_sw, baseline.mask.f_ctrl, ...
    baseline.StopTime);

set_param(mdl, 'StopTime', '1e-3');
fprintf('SMOKE_START\n');
tSmoke = tic;
smoke = sim(mdl, 'ReturnWorkspaceOutputs', 'on');
smokeSeconds = toc(tSmoke);
for k = 1:numel(names)
    try
        ts = smoke.get(names{k});
        ok = ~isempty(ts);
    catch
        ok = false;
    end
    if ~ok
        error('SMOKE_MISSING_SIGNAL %s', names{k});
    end
end
fprintf('SMOKE_OK seconds=%.2f\n', smokeSeconds);
clear smoke;

indexMat = fullfile(dbDir, 'index.mat');
indexCsv = fullfile(dbDir, 'index.csv');
if isfile(indexMat)
    S = load(indexMat);
    idxAll = S.idxAll;
else
    idxAll = [];
end

cases = v3_case_defs();
for k = 1:numel(cases)
    c = cases(k);
    caseFile = fullfile(caseDir, [c.id '.mat']);
    if isfile(caseFile) && SKIP_EXISTING && ~FORCE_RERUN
        fprintf('SKIP_EXISTING %s\n', c.id);
        continue;
    end

    fprintf('CASE_START %s\n', c.id);
    v3_apply_baseline(mdl, baseline);
    v3_apply_case(mdl, c);
    applied = v3_read_applied(mdl);
    fprintf('APPLIED Vref=%g Vin=%g V_ov=%g R_load1=%g R_fault=%g Step=%g Fault=%g Stop=%g\n', ...
        applied.Vref, applied.Vin, applied.mask.V_ov, applied.R_load1, ...
        applied.R_fault, applied.StepTime, applied.FaultTime, applied.StopTime);

    t0 = tic;
    out = sim(mdl, 'ReturnWorkspaceOutputs', 'on');
    simSeconds = toc(t0);

    signals = struct();
    for j = 1:numel(names)
        ts = out.get(names{j});
        signals.(names{j}) = struct('Time', double(ts.Time(:)), ...
            'Data', squeeze(double(ts.Data)));
    end
    fprintf('SIM_DONE %s seconds=%.2f n=%d\n', c.id, simSeconds, ...
        numel(signals.Vout_ts.Time));

    metrics = v3_metrics_from_signals(signals, applied.Vref, applied.f_sw, ...
        applied.StepTime, applied.FaultTime, applied.StopTime);

    meta = struct();
    meta.caseId = c.id;
    meta.note = c.note;
    meta.created = datestr(now, 31);
    meta.matlabVersion = version;
    meta.modelFile = mdlPath;
    meta.modelChecksum = modelChecksum;
    meta.originalModelFile = origPath;
    meta.originalModelChecksum = origChecksum;
    meta.runtimeFixes = { ...
        'DetectRise_D + RetryCnt_sum: counter chain to double'; ...
        'LimitReset_D: 0/1 -> boolean for PI external reset'; ...
        'sampled edge detector ORFault_z/EdgeCmp/Edge_z at 1/f_ctrl'; ...
        'carrier-based low-side dead time H=Carrier<D, L=(Carrier>D+td*fs)&(Carrier<1-td*fs)'; ...
        'ResetDelay 1/f_ctrl between LimitReset_D and PI reset'};
    meta.logFile = logFile;
    meta.caseFile = caseFile;
    meta.request = c;
    meta.applied = applied;
    meta.signalNames = names;
    meta.nSamples = numel(signals.Vout_ts.Time);
    meta.smokeSeconds = smokeSeconds;

    save(caseFile, 'meta', 'signals', 'metrics', '-v7');
    d = dir(caseFile);
    fprintf('SAVED %s bytes=%d\n', caseFile, d.bytes);

    idx = v3_make_idx(meta, metrics, caseFile, d.bytes, simSeconds);
    if isempty(idxAll)
        idxAll = idx;
    else
        pos = find(strcmp({idxAll.caseId}, idx.caseId), 1, 'first');
        if isempty(pos)
            idxAll(end+1) = idx; %#ok<SAGROW>
        else
            idxAll(pos) = idx;
        end
    end
    save(indexMat, 'idxAll');
    writetable(struct2table(idxAll), indexCsv);
    fprintf('INDEX_UPDATED rows=%d\n', numel(idxAll));
    fprintf('CASE_DONE %s Vout_ss=%.5f V ripple=%.3f mV dIL=%.4f A\n', ...
        c.id, metrics.Vout_ss_V, metrics.ripple_mV, metrics.dIL_A);
end

close_system(mdl, 0);
fprintf('=== v3_run_database end %s ===\n', datestr(now, 31));
diary off;