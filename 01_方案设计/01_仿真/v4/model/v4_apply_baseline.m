function v4_apply_baseline(mdl, A)
% v4_apply_baseline — 把基线参数写回模型；写入前由调用方决定工况覆盖。
% v4 自包含副本，源自 v3/out/scripts/v3_apply_baseline.m，并加入最小仿真集参数。

fn = fieldnames(A.mask);
for k = 1:numel(fn)
    set_param([mdl '/Ctrl'], fn{k}, num2str(A.mask.(fn{k}), '%.10g'));
end

set_param([mdl '/Q_HS'], 'Rds', num2str(A.q_hs_rds, '%.10g'));
set_param([mdl '/Q_LS'], 'Rds', num2str(A.q_ls_rds, '%.10g'));
set_param([mdl '/D_BODY'], 'Vf', num2str(A.body_vf, '%.10g'), ...
    'Ron', num2str(A.body_ron, '%.10g'));
set_param([mdl '/C_374uF'], 'c', num2str(A.Cfarad, '%.10g'), ...
    'r', num2str(A.Cesr, '%.10g'));
set_param([mdl '/L_10uH'], 'l', num2str(A.L, '%.10g'), ...
    'r', num2str(A.Ldcr, '%.10g'));
set_param([mdl '/R_shunt'], 'R', num2str(A.Rshunt, '%.10g'));
set_param([mdl '/Ctrl/VoutQ_g1'], 'Gain', num2str(1 / A.VoutStep, '%.10g'));
set_param([mdl '/Ctrl/VoutQ_g2'], 'Gain', num2str(A.VoutStep, '%.10g'));
set_param([mdl '/Ctrl/IoutQ_g1'], 'Gain', num2str(1 / A.IoutStep, '%.10g'));
set_param([mdl '/Ctrl/IoutQ_g2'], 'Gain', num2str(A.IoutStep, '%.10g'));
set_param([mdl '/Ctrl/DutyQ_g1'], 'Gain', num2str(1 / A.DutyStep, '%.10g'));
set_param([mdl '/Ctrl/DutyQ_g2'], 'Gain', num2str(A.DutyStep, '%.10g'));
set_param([mdl '/Ctrl/VoutFilt'], 'Denominator', A.VoutDen);
set_param([mdl '/Ctrl/IoutFilt'], 'Denominator', A.IoutDen);

set_param([mdl '/Vin_12V'], 'dc_voltage', num2str(A.Vin, '%.10g'));
set_param([mdl '/R_load1'], 'R', num2str(A.R_load1, '%.10g'));
set_param([mdl '/R_load2'], 'R', num2str(A.R_load2, '%.10g'));
set_param([mdl '/R_fault'], 'R', num2str(A.R_fault, '%.10g'));
set_param([mdl '/Step_load'], 'Time', num2str(A.StepTime, '%.10g'), ...
    'Before', A.StepLoadBefore, 'After', A.StepLoadAfter);
set_param([mdl '/Step_fault'], 'Time', num2str(A.FaultTime, '%.10g'), ...
    'Before', A.StepFaultBefore, 'After', A.StepFaultAfter);
set_param(mdl, 'StopTime', num2str(A.StopTime, '%.10g'), ...
    'MaxStep', num2str(A.MaxStep, '%.10g'), ...
    'RelTol', num2str(A.RelTol, '%.10g'), ...
    'Solver', A.Solver);
end
