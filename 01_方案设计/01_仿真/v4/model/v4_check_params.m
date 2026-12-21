function A = v4_check_params(mdl, opts)
% v4_check_params — 校验 v4 最小仿真集参数是否与现行设计一致
%
% 用法：
%   A = v4_check_params('buck_closedloop_v4_ao4800vb');
%
% 说明：
%   - 只校验“模型身份”参数（Q/C/L/Rshunt/滤波/量化/控制基线），
%     不校验随工况变化的 Vref/V_ov/Vin/负载；Cesr/t_fast 只允许 0.01/0.05
%     与 1/2 µs 两个边界值。
%   - 不一致时汇总报错，避免带着错误模型跑完 11 个工况。
%   - 不修改模型，返回 v4_read_applied 的结构体。

if nargin < 2 || isempty(opts)
    opts = struct();
end
if ~isfield(opts, 'RelTol') || isempty(opts.RelTol)
    opts.RelTol = 0.02;        % 2% 相对容差
end

A = v4_read_applied(mdl);
msgs = {};

% AO4800-VB（VBsemi 手册）：两管 Rds(on)=22 mΩ @VGS=10V；
% 体二极管 VSD=0.8 V typ（1.2 V max）；Ron 未单列，按 22 mΩ 近似。
msgs = chk(msgs, 'Q_HS Rds', A.q_hs_rds, 0.022, opts.RelTol);
msgs = chk(msgs, 'Q_LS Rds', A.q_ls_rds, 0.022, opts.RelTol);
msgs = chk(msgs, 'D_BODY Vf', A.body_vf, 0.8, opts.RelTol);
msgs = chk(msgs, 'D_BODY Ron', A.body_ron, 0.022, opts.RelTol);

tauV = den_tau(A.VoutDen);
tauI = den_tau(A.IoutDen);
msgs = chk(msgs, 'VoutFilt tau', tauV, 1 / (2 * pi * 71.7e3), opts.RelTol);
msgs = chk(msgs, 'IoutFilt tau', tauI, 1 / (2 * pi * 48.2e3), opts.RelTol);

msgs = chk(msgs, 'C_374uF', A.Cfarad, 374e-6, opts.RelTol);
msgs = chk(msgs, 'L_10uH', A.L, 10e-6, opts.RelTol);
msgs = chk(msgs, 'L DCR', A.Ldcr, 0.068, opts.RelTol);
msgs = chk(msgs, 'R_shunt', A.Rshunt, 0.03, opts.RelTol);

msgs = chk(msgs, 'f_sw', A.mask.f_sw, 200e3, opts.RelTol);
msgs = chk(msgs, 'f_ctrl', A.mask.f_ctrl, 20e3, opts.RelTol);
msgs = chk(msgs, 't_dead', A.mask.t_dead, 200e-9, opts.RelTol);
msgs = chk(msgs, 'Kp', A.mask.Kp, 0.048, opts.RelTol);
msgs = chk(msgs, 'Ki', A.mask.Ki, 90.5, opts.RelTol);
msgs = chk(msgs, 'Tss', A.mask.Tss, 0.01, opts.RelTol);
msgs = chk(msgs, 'I_oc', A.mask.I_oc, 3.6, opts.RelTol);
msgs = chk(msgs, 'I_sc', A.mask.I_sc, 4.5, opts.RelTol);
msgs = chk(msgs, 'I_sc_fast', A.mask.I_sc_fast, 4.5, opts.RelTol);
msgs = chk(msgs, 'Kp_ilim', A.mask.Kp_ilim, 0.6, opts.RelTol);
msgs = chk(msgs, 'Vin_nom', A.mask.Vin_nom, 12, opts.RelTol);
msgs = chk(msgs, 'RetryMax', A.mask.RetryMax, 3, opts.RelTol);

msgs = chk(msgs, 'VoutStep', A.VoutStep, 2.467e-3, opts.RelTol);
msgs = chk(msgs, 'IoutStep', A.IoutStep, 1.343e-3, opts.RelTol);
msgs = chk(msgs, 'DutyStep', A.DutyStep, 1 / 360, opts.RelTol);

esrOk = abs(A.Cesr - 0.01) <= opts.RelTol * 0.01 || ...
    abs(A.Cesr - 0.05) <= opts.RelTol * 0.05;
if ~esrOk
    msgs{end + 1} = sprintf('Cesr actual=%g, expected 0.01 or 0.05', A.Cesr); %#ok<AGROW>
end
tfastOk = abs(A.mask.t_fast - 1e-6) <= opts.RelTol * 1e-6 || ...
    abs(A.mask.t_fast - 2e-6) <= opts.RelTol * 2e-6;
if ~tfastOk
    msgs{end + 1} = sprintf('t_fast actual=%g, expected 1e-6 or 2e-6', ...
        A.mask.t_fast); %#ok<AGROW>
end

if ~isempty(msgs)
    error('V4_PARAM_CHECK_FAILED:\n%s', strjoin(msgs, '\n'));
end

fprintf(['PARAM_CHECK_OK Q=%.4g/%.4g VoutTau=%.4g IoutTau=%.4g ' ...
    'C=%.4g L=%.4g Rsh=%.4g\n'], ...
    A.q_hs_rds, A.q_ls_rds, tauV, tauI, A.Cfarad, A.L, A.Rshunt);
end

% -------------------------------------------------------------------------
function tau = den_tau(denStr)
den = str2num(denStr); %#ok<ST2NM>
if numel(den) ~= 2 || abs(den(2) - 1) > 1e-9
    tau = NaN;
else
    tau = den(1);
end
end

function msgs = chk(msgs, name, actual, expected, relTol)
if ~isfinite(actual) || abs(actual - expected) > relTol * max(abs(expected), eps)
    msgs{end + 1} = sprintf('%s actual=%g expected=%g', name, actual, expected); %#ok<AGROW>
end
end
