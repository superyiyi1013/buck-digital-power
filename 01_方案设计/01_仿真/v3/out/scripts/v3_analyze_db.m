scriptDir = fileparts(mfilename('fullpath'));
outDir = fileparts(scriptDir);
addpath(scriptDir);
caseDir = fullfile(outDir, 'db', 'cases');
derivedDir = fullfile(outDir, 'derived');
if ~isfolder(derivedDir), mkdir(derivedDir); end

files = dir(fullfile(caseDir, '*.mat'));
if isempty(files)
    error('NO_CASES %s', caseDir);
end

rows = [];
for k = 1:numel(files)
    S = load(fullfile(caseDir, files(k).name));
    A = S.meta.applied;
    m = v3_metrics_from_signals(S.signals, A.Vref, A.f_sw, ...
        A.StepTime, A.FaultTime, A.StopTime);
    m.caseId = S.meta.caseId;
    if isempty(rows)
        rows = m;
    else
        rows(end+1) = m; %#ok<SAGROW>
    end
end

T = struct2table(rows);
writetable(T, fullfile(derivedDir, 'metrics.csv'));
save(fullfile(derivedDir, 'metrics.mat'), 'rows');

indexMat = fullfile(outDir, 'db', 'index.mat');
indexCsv = fullfile(outDir, 'db', 'index.csv');
if isfile(indexMat)
    S = load(indexMat);
    idxAll = S.idxAll;
    keep = ismember({idxAll.caseId}, {rows.caseId});
    idxAll = idxAll(keep);
    fields = {'nSamples','Vout_ss_V','Vout_dev_mV','Vout_std_mV', ...
        'ripple_mV','dIL_A','Duty_ss','Duty_min','Duty_max','IL_ss_A', ...
        'Iout_ss_A','Vout_min_step_V','t_Vmin_step_ms','t_recover_ms', ...
        'Vout_3A_V','Vout_overshoot_V','t_softstart_ms', ...
        'Iout_max_fault_A','fault_first_ms','fault_final', ...
        'f_sw_meas_Hz','deadtime_ns'};
    for k = 1:numel(idxAll)
        p = find(strcmp({rows.caseId}, idxAll(k).caseId), 1, 'first');
        if ~isempty(p)
            for q = 1:numel(fields)
                idxAll(k).(fields{q}) = rows(p).(fields{q});
            end
        end
    end
    save(indexMat, 'idxAll');
    writetable(struct2table(idxAll), indexCsv);
    fprintf('INDEX_REFRESHED rows=%d\n', numel(idxAll));
end

fprintf('ANALYZE_OK cases=%d\n', numel(files));
disp(T);
diary off;