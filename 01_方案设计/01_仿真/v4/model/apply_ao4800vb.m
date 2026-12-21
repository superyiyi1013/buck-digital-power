function apply_ao4800vb(mdl)
% apply_ao4800vb — 把 AO4800-VB（Q1，SO-8 双 N）的参数写到已加载模型（不保存）
%
% 参数来源：VBsemi AO4800-VB 数据手册（Dual N-Channel 30-V MOSFET, SOP8）
%   Q_HS / Q_LS Rds(on) = 22 mΩ @ VGS=10 V, ID=5 A（手册 0.022 Ω，两管同型）
%   Body diode VSD = 0.8 V typ（手册 0.8 V typ / 1.2 V max）
%   体二极管 Ron 手册未单列，按 Rds(on)=22 mΩ 近似（沿用 v3/v4 以 Rds(on) 近似体二极管 Ron 的约定）
%
% 用法：
%   load_system('buck_closedloop_v4_ao4800vb.slx');
%   apply_ao4800vb('buck_closedloop_v4_ao4800vb');
%   save_system('buck_closedloop_v4_ao4800vb');

required = {'Q_HS', 'Q_LS', 'D_BODY'};
for k = 1:numel(required)
    if getSimulinkBlockHandle([mdl '/' required{k}]) < 0
        error('AO4800VB_BLOCK_NOT_FOUND %s/%s', mdl, required{k});
    end
end
set_param([mdl '/Q_HS'], 'Rds', '0.022');
set_param([mdl '/Q_LS'], 'Rds', '0.022');
set_param([mdl '/D_BODY'], 'Vf', '0.8', 'Ron', '0.022');
end
