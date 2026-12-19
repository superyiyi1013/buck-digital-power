function apply_v4_min(mdl, opts)
% apply_v4_min — 最小仿真集参数：CSD87588N + 现行反馈滤波 + 输出电容 ESR + 保护等效延迟
%
% 用法：
%   apply_v4_min('buck_closedloop_v4_csd87588n');
%   apply_v4_min(mdl, struct('Cesr', 0.05, 't_fast', 2e-6));
%
% 说明：
%   - 只改模型参数，不保存；需要固化时由调用方 save_system。
%   - 不改 v3 模型。
%   - Cesr/t_fast 是边界工况入口；默认 10 mΩ / 1 µs。
%   - 反馈滤波按现行设计：Vout 71.7 kHz（R16/R17/C123），Iout 48.2 kHz（R65/C127）。

if nargin < 2 || isempty(opts)
    opts = struct();
end
if ~isfield(opts, 'Cesr') || isempty(opts.Cesr)
    opts.Cesr = 0.01;          % 374 µF 集总电容的等效 ESR 基线
end
if ~isfield(opts, 't_fast') || isempty(opts.t_fast)
    opts.t_fast = 1e-6;        % 硬件过流等效链延迟基线
end
if ~isfield(opts, 'VoutFc') || isempty(opts.VoutFc)
    opts.VoutFc = 71.7e3;      % 输出电压采样滤波极点
end
if ~isfield(opts, 'IoutFc') || isempty(opts.IoutFc)
    opts.IoutFc = 48.2e3;      % 输出电流采样滤波极点
end

if opts.Cesr <= 0
    error('V4_BAD_CESR: Cesr must be > 0, got %g', opts.Cesr);
end
if opts.t_fast <= 0
    error('V4_BAD_TFAST: t_fast must be > 0, got %g', opts.t_fast);
end
if opts.VoutFc <= 0 || opts.IoutFc <= 0
    error('V4_BAD_FC: VoutFc/IoutFc must be > 0, got %g/%g', ...
        opts.VoutFc, opts.IoutFc);
end

required = {'/C_374uF', '/Ctrl/VoutFilt', '/Ctrl/IoutFilt'};
for k = 1:numel(required)
    if getSimulinkBlockHandle([mdl required{k}]) < 0
        error('V4_BLOCK_NOT_FOUND: %s%s', mdl, required{k});
    end
end

apply_csd87588n(mdl);

set_param([mdl '/C_374uF'], 'r', num2str(opts.Cesr, '%.10g'));
set_param([mdl '/Ctrl/VoutFilt'], 'Denominator', ...
    sprintf('[%.10g 1]', 1 / (2 * pi * opts.VoutFc)));
set_param([mdl '/Ctrl/IoutFilt'], 'Denominator', ...
    sprintf('[%.10g 1]', 1 / (2 * pi * opts.IoutFc)));
set_param([mdl '/Ctrl'], 't_fast', num2str(opts.t_fast, '%.10g'));
end
