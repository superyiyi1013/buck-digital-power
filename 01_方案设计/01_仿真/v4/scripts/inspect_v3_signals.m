% inspect_v3_signals.m — v4 只读检查：查看 v3 已保存信号的量程与采样口径
%
% 用途：确认 PWM_H/PWM_L 是 0–10 V 门极信号，避免后处理把幅值口径弄错。
% 输入：../v3/out/db/cases/long_steady_5V.mat（只读）
% 输出：命令行摘要；不写文件。

scriptDir = fileparts(mfilename('fullpath'));
v4Dir = fileparts(scriptDir);
simRoot = fileparts(v4Dir);
baseDir = fullfile(simRoot, 'v3', 'out', 'db', 'cases');
S = load(fullfile(baseDir, 'long_steady_5V.mat'));
sig = S.signals;
fn = fieldnames(sig);
fprintf('signals: %s\n', strjoin(fn', ', '));
for k = 1:numel(fn)
    d = sig.(fn{k}).Data;
    t = sig.(fn{k}).Time;
    fprintf('%s: n=%d min=%.4g max=%.4g mean=%.4g tEnd=%.6g\n', ...
        fn{k}, numel(d), min(d), max(d), mean(d), t(end));
end
% 打印 20.5 ms 附近 PWM_H/PWM_L 采样
t = sig.PWM_H_ts.Time; vh = sig.PWM_H_ts.Data;
idx = find(t >= 20.5e-3, 1, 'first');
fprintf('PWM_H samples around 20.5ms:\n');
disp([t(idx:idx+9)*1e3, vh(idx:idx+9)]);
tl = sig.PWM_L_ts.Time; vl = sig.PWM_L_ts.Data;
idx = find(tl >= 20.5e-3, 1, 'first');
fprintf('PWM_L samples around 20.5ms:\n');
disp([tl(idx:idx+9)*1e3, vl(idx:idx+9)]);
