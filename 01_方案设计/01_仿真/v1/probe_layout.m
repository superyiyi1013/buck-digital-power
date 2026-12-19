%PROBE_LAYOUT 只读检查 buck_closedloop.slx (不仿真不保存)
% 分步打印定位卡点; 完全不用 find_system, 只用单块 get_param
here = fileparts(mfilename('fullpath'));
mdl = 'buck_closedloop';

fprintf('S0 start\n');
load_system(fullfile(here, 'buck_closedloop.slx'));
fprintf('S1 model loaded\n');

p = get_param([mdl '/Vin_12V'], 'Position');
fprintf('S2 get_param Position ok\n');

pcv = get_param([mdl '/Vin_12V'], 'PortConnectivity');
fprintf('S3 PortConnectivity ok: %d ports\n', numel(pcv));

% ===== 23 条基准物理连线验证: 端口Type匹配 + 线树爬根 =====
pw = { ...
 'Vin_12V/LConn1','Q_HS/RConn1';   'Q_HS/RConn2','L_10uH/LConn1';  'Q_HS/RConn2','D_FW/RConn1'; ...
 'L_10uH/RConn1','IL_sen/LConn1';  'IL_sen/RConn2','C_220uF/LConn1'; 'IL_sen/RConn2','R_shunt/LConn1'; ...
 'R_shunt/RConn1','Iout_sen/LConn1'; 'Iout_sen/RConn2','R_load1/LConn1'; 'Iout_sen/RConn2','SW_load/RConn1'; ...
 'SW_load/LConn2','R_load2/LConn1'; 'Iout_sen/RConn2','Vout_sen/LConn1'; 'Vin_12V/RConn1','GND/LConn1'; ...
 'D_FW/LConn1','GND/LConn1';  'C_220uF/RConn1','GND/LConn1'; 'R_load1/RConn1','GND/LConn1'; ...
 'R_load2/RConn1','GND/LConn1'; 'Vout_sen/RConn2','GND/LConn1'; 'Solver/RConn1','GND/LConn1'; ...
 'Vout_sen/RConn1','Vout_conv/LConn1'; 'IL_sen/RConn1','IL_conv/LConn1'; 'Iout_sen/RConn1','Iout_conv/LConn1'; ...
 'SW_ctrl/RConn1','SW_load/LConn1'; 'Gate_conv/RConn1','Q_HS/LConn1'};

rootOf = containers.Map('KeyType', 'double', 'ValueType', 'double');
fprintf('S4 verifying %d physical wires\n', size(pw,1));
nOK = 0; nBad = 0;
for k = 1:size(pw,1)
    ra = portroot(mdl, pw{k,1}, rootOf);
    rb = portroot(mdl, pw{k,2}, rootOf);
    if ra == -1 || rb == -1
        fprintf('[PHY-BROKEN] %-20s -> %-18s : 端口未挂线\n', pw{k,1}, pw{k,2});
        nBad = nBad + 1;
    elseif ra == rb
        nOK = nOK + 1;
    else
        fprintf('[REWIRED?] %-20s -> %-18s : 线树根不同, 不在同一电气网络\n', pw{k,1}, pw{k,2});
        nBad = nBad + 1;
    end
end
fprintf('S5 physical wires: 电气同网 %d / %d, 异常 %d\n', nOK, size(pw,1), nBad);

% ===== 器件尺寸/朝向检查 =====
fprintf('S6 size/orientation\n');
sz = { ...
 'Vin_12V',[40 100];'Q_HS',[60 91];'D_FW',[100 50];'L_10uH',[50 40];'IL_sen',[40 20]; ...
 'C_220uF',[60 50];'R_shunt',[60 50];'Iout_sen',[40 20];'Vout_sen',[40 80];'R_load1',[60 50]; ...
 'R_load2',[60 50];'SW_load',[40 40];'GND',[40 30];'Solver',[40 30]};
for k = 1:size(sz,1)
    pos = reshape(double(get_param([mdl '/' sz{k,1}],'Position')),1,4);
    w = pos(3) - pos(1); h = pos(4) - pos(2);
    if w ~= sz{k,2}(1) || h ~= sz{k,2}(2)
        fprintf('[RESIZED] %-10s 基准 %dx%d -> 当前 %dx%d\n', sz{k,1}, sz{k,2}(1), sz{k,2}(2), w, h);
    end
end
ori = {'Q_HS','right';'D_FW','up';'C_220uF','down';'R_load1','down';'R_load2','down'};
for k = 1:size(ori,1)
    o = get_param([mdl '/' ori{k,1}], 'Orientation');
    if ~strcmp(o, ori{k,2})
        fprintf('[ORI-CHANGED] %s: 基准 %s -> 当前 %s\n', ori{k,1}, ori{k,2}, o);
    end
end
fprintf('S7 ALL DONE (只读, 未保存未关闭未仿真)\n');

% ================= 局部函数 (必须在文件末尾) =================
function r = portroot(mdl, spec, rootOf)
% 端点 '块/端口名' -> 该端口所挂线的树根句柄; 未挂线返回 -1
parts = strsplit(spec, '/');
blk = [mdl '/' parts{1}];
pt  = parts{2};
ph  = get_param(blk, 'PortHandles');
idx = str2double(pt(6:end));
h   = -1;
if numel(pt) >= 6 && strcmp(pt(1:5), 'LConn') && idx >= 1 && idx <= numel(ph.LConn)
    h = double(ph.LConn(idx));
elseif numel(pt) >= 6 && strcmp(pt(1:5), 'RConn') && idx >= 1 && idx <= numel(ph.RConn)
    h = double(ph.RConn(idx));
end
if h == -1
    r = -1; return;  % 端口名不存在
end
lh = get_param(h, 'Line');   % 端口句柄 -> 所挂线句柄 (-1=未连)
if isempty(lh) || (isnumeric(lh) && all(lh(:) == -1))
    r = -1;  % 端口存在但未连线
else
    r = linroot(double(lh), rootOf);
end
end

function r = linroot(h, rootOf)
% 线句柄 -> 线树根 (沿 LineParent 上爬, 带 memo; 主干 LineParent=-1/0/空 视为根)
if isKey(rootOf, h), r = rootOf(h); return; end
r = h;
try
    par = get_param(h, 'LineParent');
    if ~isempty(par) && isnumeric(par) && all(par(:) > 0)
        r = linroot(double(par(1)), rootOf);
    end
catch
    % 查询异常时视为根
end
rootOf(h) = r;
end