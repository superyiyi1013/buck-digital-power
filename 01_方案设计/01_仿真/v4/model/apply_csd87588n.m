function apply_csd87588n(mdl)
% apply_csd87588n — 把 CSD87588N 的典型参数写到已加载模型（不保存）
%
% 参数来源：TI SLPS384D
%   Control FET Rds(on)=8 mΩ typ @10 V
%   Sync FET    Rds(on)=2.9 mΩ typ @10 V
%   Body diode  Vf=0.8 V, Ron=2.9 mΩ
%
% 用法：
%   load_system('buck_closedloop_v4_csd87588n.slx');
%   apply_csd87588n('buck_closedloop_v4_csd87588n');
%   save_system('buck_closedloop_v4_csd87588n');

required = {'Q_HS', 'Q_LS', 'D_BODY'};
for k = 1:numel(required)
    if getSimulinkBlockHandle([mdl '/' required{k}]) < 0
        error('CSD_BLOCK_NOT_FOUND %s/%s', mdl, required{k});
    end
end
set_param([mdl '/Q_HS'], 'Rds', '0.008');
set_param([mdl '/Q_LS'], 'Rds', '0.0029');
set_param([mdl '/D_BODY'], 'Vf', '0.8', 'Ron', '0.0029');
end
