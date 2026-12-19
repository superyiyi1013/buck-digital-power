function A = v3_read_applied(mdl)
A = struct();
A.mask = struct();
names = {'Vref','f_sw','f_ctrl','Kp','Ki','Tss','I_oc','I_sc', ...
    'I_sc_fast','V_ov','Kp_ilim','Vin_nom','t_dead','t_fast','RetryMax'};
for k = 1:numel(names)
    A.mask.(names{k}) = str2double(get_param([mdl '/Ctrl'], names{k}));
end
A.Vref = A.mask.Vref;
A.f_sw = A.mask.f_sw;
A.Vin = str2double(get_param([mdl '/Vin_12V'], 'dc_voltage'));
A.R_load1 = str2double(get_param([mdl '/R_load1'], 'R'));
A.R_load2 = str2double(get_param([mdl '/R_load2'], 'R'));
A.R_fault = str2double(get_param([mdl '/R_fault'], 'R'));
A.StepTime = str2double(get_param([mdl '/Step_load'], 'Time'));
A.FaultTime = str2double(get_param([mdl '/Step_fault'], 'Time'));
A.StopTime = str2double(get_param(mdl, 'StopTime'));
A.MaxStep = str2double(get_param(mdl, 'MaxStep'));
A.RelTol = str2double(get_param(mdl, 'RelTol'));
A.Solver = get_param(mdl, 'Solver');
end