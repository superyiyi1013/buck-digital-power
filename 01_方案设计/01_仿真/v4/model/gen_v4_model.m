% gen_v4_model.m — 从 v3 生成 v4 最小仿真模型，并固化现行设计参数
%
% 用法：
%   cd 04_设计/00_仿真/v4/model
%   gen_v4_model
%
% 输入：../v3/buck_closedloop_v3_simfix.slx（只读）
% 输出：./buck_closedloop_v4_ao4800vb.slx（覆盖生成）
%
% 说明：
%   - 只复制 v3 模型；v3 原文件不修改。
%   - 生成后调用 apply_v4_min 写入 AO4800-VB、反馈滤波、电容 ESR 和保护延迟参数，
%     再用 v4_check_params 复核，最后 save_system。
%   - 运行本脚本会实际启动 MATLAB/Simulink；本轮施工不执行。

scriptDir = fileparts(mfilename('fullpath'));
modelDir = scriptDir;
v4Dir = fileparts(modelDir);
v3Dir = fullfile(fileparts(v4Dir), 'v3');
srcMdl = fullfile(v3Dir, 'buck_closedloop_v3_simfix.slx');
dstMdl = fullfile(modelDir, 'buck_closedloop_v4_ao4800vb.slx');
[~, mdl] = fileparts(dstMdl);

if ~isfile(srcMdl)
    error('V3_MODEL_NOT_FOUND %s', srcMdl);
end
addpath(modelDir);

% 只关闭目标模型，避免误关用户其他模型；关闭后再覆盖复制。
if bdIsLoaded(mdl)
    close_system(mdl, 0);
end
[ok, msg] = copyfile(srcMdl, dstMdl, 'f');
if ~ok
    error('V4_COPY_FAILED %s -> %s：%s', srcMdl, dstMdl, msg);
end
fprintf('COPIED %s -> %s\n', srcMdl, dstMdl);

load_system(dstMdl);
apply_v4_min(mdl);
A = v4_check_params(mdl);
save_system(mdl, dstMdl);
fprintf('V4_MODEL_SAVED %s\n', dstMdl);
fprintf('  AO4800-VB: Q_HS Rds=%.6g, Q_LS Rds=%.6g, D_BODY %.4gV/%.6g\n', ...
    A.q_hs_rds, A.q_ls_rds, A.body_vf, A.body_ron);
fprintf('  MIN: VoutDen=%s, IoutDen=%s, C=%.6g/ESR=%.6g, t_fast=%.6gus\n', ...
    A.VoutDen, A.IoutDen, A.Cfarad, A.Cesr, A.mask.t_fast * 1e6);
close_system(mdl, 0);
