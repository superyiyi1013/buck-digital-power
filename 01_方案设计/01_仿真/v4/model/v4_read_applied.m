function A = v4_read_applied(mdl)
% v4_read_applied — 读取 Ctrl 掩码、主回路与最小仿真集参数。
% 只读，不修改模型。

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
A.StepLoadBefore = get_param([mdl '/Step_load'], 'Before');
A.StepLoadAfter = get_param([mdl '/Step_load'], 'After');
A.StepFaultBefore = get_param([mdl '/Step_fault'], 'Before');
A.StepFaultAfter = get_param([mdl '/Step_fault'], 'After');
A.StopTime = str2double(get_param(mdl, 'StopTime'));
A.MaxStep = str2double(get_param(mdl, 'MaxStep'));
A.RelTol = str2double(get_param(mdl, 'RelTol'));
A.Solver = get_param(mdl, 'Solver');

% 最小仿真集的功率级/滤波参数，便于逐工况复位和写入 meta。
A.q_hs_rds = str2double(get_param([mdl '/Q_HS'], 'Rds'));
A.q_ls_rds = str2double(get_param([mdl '/Q_LS'], 'Rds'));
A.body_vf = str2double(get_param([mdl '/D_BODY'], 'Vf'));
A.body_ron = str2double(get_param([mdl '/D_BODY'], 'Ron'));
A.Cesr = str2double(get_param([mdl '/C_374uF'], 'r'));
A.Cfarad = str2double(get_param([mdl '/C_374uF'], 'c'));
A.L = str2double(get_param([mdl '/L_10uH'], 'l'));
A.Ldcr = str2double(get_param([mdl '/L_10uH'], 'r'));
A.Rshunt = str2double(get_param([mdl '/R_shunt'], 'R'));
A.VoutStep = str2double(get_param([mdl '/Ctrl/VoutQ_g2'], 'Gain'));
A.IoutStep = str2double(get_param([mdl '/Ctrl/IoutQ_g2'], 'Gain'));
A.DutyStep = str2double(get_param([mdl '/Ctrl/DutyQ_g2'], 'Gain'));
A.VoutDen = get_param([mdl '/Ctrl/VoutFilt'], 'Denominator');
A.IoutDen = get_param([mdl '/Ctrl/IoutFilt'], 'Denominator');
end
