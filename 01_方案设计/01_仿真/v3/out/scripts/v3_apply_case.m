function apply_case(mdl, c)
if isfield(c, 'mask')
    fn = fieldnames(c.mask);
    for k = 1:numel(fn)
        set_param([mdl '/Ctrl'], fn{k}, num2str(c.mask.(fn{k}), '%.10g'));
    end
end
for k = 1:size(c.blocks, 1)
    set_param([mdl '/' c.blocks{k,1}], c.blocks{k,2}, ...
        num2str(c.blocks{k,3}, '%.10g'));
end
set_param(mdl, 'StopTime', num2str(c.config.StopTime, '%.10g'), ...
    'MaxStep', num2str(c.config.MaxStep, '%.10g'), ...
    'RelTol', num2str(c.config.RelTol, '%.10g'), ...
    'Solver', c.config.Solver);
end