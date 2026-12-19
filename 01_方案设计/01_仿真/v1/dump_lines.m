%DUMP_LINES 全量打印 buck_closedloop 所有线对象两端 '块/端口' (只读)
here = fileparts(mfilename('fullpath'));
mdl = 'buck_closedloop';
load_system(fullfile(here, 'buck_closedloop.slx'));
lines = find_system(mdl, 'FindAll', 'on', 'LookUnderMasks', 'all', 'FollowLinks', 'off', 'Type', 'line');
fprintf('LINES=%d (base 82)\n', numel(lines));
for i = 1:numel(lines)
    sp = get_param(lines(i), 'SrcPortHandle');
    dp = get_param(lines(i), 'DstPortHandle');
    fprintf('%s -> %s\n', portlabel(sp), portlabel(dp));
end
fprintf('DUMP DONE\n');

function s = portlabel(ph)
% 端口句柄 -> '块名/LConn#|RConn#|in#|out#'; 空或 -1 -> [BRANCH]
if isempty(ph) || any(double(ph(:)) == -1)
    s = '[BRANCH]'; return;
end
ph = double(ph(1));
try
    blk = get_param(ph, 'Parent');
    nm  = get_param(blk, 'Name');
    phh = get_param(blk, 'PortHandles');
    for k = 1:numel(phh.LConn)
        if double(phh.LConn(k)) == ph, s = sprintf('%s/LConn%d', nm, k); return; end
    end
    for k = 1:numel(phh.RConn)
        if double(phh.RConn(k)) == ph, s = sprintf('%s/RConn%d', nm, k); return; end
    end
    for k = 1:numel(phh.Inport)
        if double(phh.Inport(k)) == ph, s = sprintf('%s/in%d', nm, k); return; end
    end
    for k = 1:numel(phh.Outport)
        if double(phh.Outport(k)) == ph, s = sprintf('%s/out%d', nm, k); return; end
    end
    s = sprintf('%s/?h%g', nm, ph);
catch
    s = sprintf('[H%g]', ph);
end
end