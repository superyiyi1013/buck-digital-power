%CHECK_LAYOUT 只读检查 buck_closedloop.slx 相对基准的改动 (不仿真不保存)
% 基准 = build_closedloop.m (2026-11-22 构建, 见 build_log.txt)
here = fileparts(mfilename('fullpath'));
mdl  = 'buck_closedloop';
slx  = fullfile(here, 'buck_closedloop.slx');

if bdIsLoaded(mdl)
    fprintf('模型已在会话中 (Dirty=%s), 以内存态检查\n', get_param(mdl,'Dirty'));
else
    load_system(slx);
    fprintf('模型从磁盘加载 (只读)\n');
end

% ===== 1. 收集全部线(含分支), 按线树分组 =====
topLines = find_system(mdl,'FindAll','on','LookUnderMasks','all','FollowLinks','off','Type','line');
allLines = zeros(0,1);
stack = topLines(:);
while ~isempty(stack)
    ln = stack(1); stack(1) = [];
    allLines(end+1,1) = double(ln); %#ok<AGROW>
    ch = get_param(ln,'LineChildren');
    if ~isempty(ch), stack = [stack; double(reshape(ch,[],1))]; end
end
n = numel(allLines);
srcTree = zeros(n,1);
dsts = cell(n,1);
for i = 1:n
    sp = get_param(allLines(i),'SrcPortHandle');
    if ~isempty(sp), srcTree(i) = double(sp(1)); end
    dp = get_param(allLines(i),'DstPortHandle');
    if ~isempty(dp)
        dsts{i} = double(reshape(dp,1,[]));
    else
        dsts{i} = zeros(1,0);
    end
end
% 分支线从 LineParent 继承树源 (迭代至稳定, 上限 20 轮)
for r = 1:20
    changed = false;
    for i = 1:n
        if srcTree(i) ~= 0, continue; end
        par = get_param(allLines(i),'LineParent');
        if ~isempty(par)
            pi = find(allLines == double(par(1)), 1);
            if ~isempty(pi) && srcTree(pi) ~= 0
                srcTree(i) = srcTree(pi);
                changed = true;
            end
        end
    end
    if ~changed, break; end
end
% (端口句柄, 组键) 对: dst 端口->组=树源端口; 树源自身->组=自身
GP = zeros(0,1); GG = zeros(0,1);
for i = 1:n
    g = srcTree(i);
    if g == 0, g = -i; end
    d = dsts{i};
    GP = [GP; d(:)];        %#ok<AGROW>
    GG = [GG; repmat(g,numel(d),1)]; %#ok<AGROW>
    if srcTree(i) ~= 0
        GP = [GP; g]; GG = [GG; g]; %#ok<AGROW>
    end
end
fprintf('线对象总数(含分支): %d (基准主干口径 82)\n', n);

% ===== 2. 23 条基准物理连线验证 (同组=电气连通) =====
pw = { ...
 'Vin_12V/LConn1','Q_HS/RConn1';   'Q_HS/RConn2','L_10uH/LConn1';  'Q_HS/RConn2','D_FW/RConn1'; ...
 'L_10uH/RConn1','IL_sen/LConn1';  'IL_sen/RConn2','C_220uF/LConn1'; 'IL_sen/RConn2','R_shunt/LConn1'; ...
 'R_shunt/RConn1','Iout_sen/LConn1'; 'Iout_sen/RConn2','R_load1/LConn1'; 'Iout_sen/RConn2','SW_load/RConn1'; ...
 'SW_load/LConn2','R_load2/LConn1'; 'Iout_sen/RConn2','Vout_sen/LConn1'; 'Vin_12V/RConn1','GND/LConn1'; ...
 'D_FW/LConn1','GND/LConn1';  'C_220uF/RConn1','GND/LConn1'; 'R_load1/RConn1','GND/LConn1'; ...
 'R_load2/RConn1','GND/LConn1'; 'Vout_sen/RConn2','GND/LConn1'; 'Solver/RConn1','GND/LConn1'; ...
 'Vout_sen/RConn1','Vout_conv/LConn1'; 'IL_sen/RConn1','IL_conv/LConn1'; 'Iout_sen/RConn1','Iout_conv/LConn1'; ...
 'SW_ctrl/RConn1','SW_load/LConn1'; 'Gate_conv/RConn1','Q_HS/LConn1'};

fprintf('\n=== 23 条物理连线验证 ===\n');
nOK = 0; nBad = 0; nGrp = 0;
for k = 1:size(pw,1)
    a = 0; b = 0; okp = true;
    for s = 1:2
        parts = strsplit(pw{k,s},'/');
        blk = [mdl '/' parts{1}];
        pt  = parts{2};
        ph  = get_param(blk,'PortHandles');
        idx = str2double(pt(6:end));
        if numel(pt) >= 6 && strcmp(pt(1:5),'LConn') && idx >= 1 && idx <= numel(ph.LConn)
            h = double(ph.LConn(idx));
        elseif numel(pt) >= 6 && strcmp(pt(1:5),'RConn') && idx >= 1 && idx <= numel(ph.RConn)
            h = double(ph.RConn(idx));
        else
            h = -1; okp = false;
        end
        if s == 1, a = h; else, b = h; end
    end
    if ~okp
        fprintf('[PORT-ERR] %s -> %s : 端口不存在\n', pw{k,1}, pw{k,2});
        nBad = nBad + 1; continue;
    end
    ga = GG(GP == a);
    gb = GG(GP == b);
    if isempty(ga) || isempty(gb)
        fprintf('[PHY-BROKEN] %-20s -> %-18s : 端口未挂线\n', pw{k,1}, pw{k,2});
        nBad = nBad + 1;
    elseif any(ismember(ga, gb))
        nOK = nOK + 1;
    else
        fprintf('[REWIRED?] %-20s -> %-18s : 两端口挂线但不在同一电气组\n', pw{k,1}, pw{k,2});
        nGrp = nGrp + 1;
    end
end
fprintf('物理连线汇总: 电气连通 %d / %d, 断开 %d, 异组 %d\n', nOK, size(pw,1), nBad, nGrp);

% ===== 3. GND 电气组交叉验证 =====
phG = get_param([mdl '/GND'],'PortHandles');
hG  = double(phG.LConn(1));
ga  = GG(GP == hG);
if isempty(ga)
    fprintf('[GND-ERR] GND 端口未挂线!\n');
else
    sameG = unique(GP(GG == ga(1)));
    fprintf('GND 电气组内端口数: %d (基准: GND+Vin负+D_FW+C_220uF+R_load1+R_load2+Vout_sen+Solver = 8)\n', numel(sameG));
end
phQ = get_param([mdl '/Q_HS'],'PortHandles');
q1 = ~isempty(GG(GP == double(phQ.LConn(1))));
q2 = ~isempty(GG(GP == double(phQ.RConn(1))));
q3 = ~isempty(GG(GP == double(phQ.RConn(2))));
fprintf('Q_HS 端口挂线: LConn1(门极)=%s  RConn1(漏极)=%s  RConn2(源极)=%s\n', yn(q1), yn(q2), yn(q3));

% ===== 4. 器件尺寸/朝向检查 =====
fprintf('\n=== 器件尺寸检查 (基准宽x高 -> 当前) ===\n');
sz = { ...
 'Vin_12V',[40 100];'Q_HS',[60 91];'D_FW',[100 50];'L_10uH',[50 40];'IL_sen',[40 20]; ...
 'C_220uF',[60 50];'R_shunt',[60 50];'Iout_sen',[40 20];'Vout_sen',[40 80];'R_load1',[60 50]; ...
 'R_load2',[60 50];'SW_load',[40 40];'GND',[40 30];'Solver',[40 30]};
for k = 1:size(sz,1)
    p = reshape(double(get_param([mdl '/' sz{k,1}],'Position')),1,4);
    w = p(3) - p(1); h = p(4) - p(2);
    if w ~= sz{k,2}(1) || h ~= sz{k,2}(2)
        fprintf('[RESIZED] %-10s 基准 %dx%d -> 当前 %dx%d\n', sz{k,1}, sz{k,2}(1), sz{k,2}(2), w, h);
    end
end
fprintf('=== 朝向检查 ===\n');
ori = {'Q_HS','right';'D_FW','up';'C_220uF','down';'R_load1','down';'R_load2','down'};
for k = 1:size(ori,1)
    o = get_param([mdl '/' ori{k,1}],'Orientation');
    if ~strcmp(o, ori{k,2})
        fprintf('[ORI-CHANGED] %s: 基准 %s -> 当前 %s\n', ori{k,1}, ori{k,2}, o);
    end
end
fprintf('\n[CHECK DONE] 只读检查全部完成: 未保存未关闭未仿真\n');

function s = yn(b)
if b, s = '已连线'; else, s = '未连线!'; end
end