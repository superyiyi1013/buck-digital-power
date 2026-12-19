function apply_baseline(mdl, A)
fn = fieldnames(A.mask);
for k = 1:numel(fn)
    set_param([mdl '/Ctrl'], fn{k}, num2str(A.mask.(fn{k}), '%.10g'));
end
set_param([mdl '/Vin_12V'], 'dc_voltage', num2str(A.Vin, '%.10g'));
set_param([mdl '/R_load1'], 'R', num2str(A.R_load1, '%.10g'));
set_param([mdl '/R_load2'], 'R', num2str(A.R_load2, '%.10g'));
set_param([mdl '/R_fault'], 'R', num2str(A.R_fault, '%.10g'));
set_param([mdl '/Step_load'], 'Time', num2str(A.StepTime, '%.10g'));
set_param([mdl '/Step_fault'], 'Time', num2str(A.FaultTime, '%.10g'));
set_param(mdl, 'StopTime', num2str(A.StopTime, '%.10g'), ...
    'MaxStep', num2str(A.MaxStep, '%.10g'), ...
    'RelTol', num2str(A.RelTol, '%.10g'), ...
    'Solver', A.Solver);
end