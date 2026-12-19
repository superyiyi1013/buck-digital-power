function S = v3_db_load(caseId)
scriptDir = fileparts(mfilename('fullpath'));
caseFile = fullfile(fileparts(scriptDir), 'db', 'cases', [caseId '.mat']);
if ~isfile(caseFile)
    error('CASE_NOT_FOUND %s', caseFile);
end
S = load(caseFile);
end