% run_all.m — v4 最小仿真集总入口
%
% 用法：
%   cd 04_设计/00_仿真/v4/scripts
%   run_all
%
% 步骤：
%   1) model/gen_v4_model：从 v3 复制并固化 CSD/滤波/ESR/保护延迟参数；
%   2) run_min_cases：跑 11 个关键工况，输出 summary_min.csv。
%
% 注意：本脚本会实际启动 MATLAB/Simulink 并运行仿真；本轮施工不执行。
%       效率、温升、NTC 与输入热插拔不在本仿真范围。

scriptDir = fileparts(mfilename('fullpath'));
v4Dir = fileparts(scriptDir);
modelDir = fullfile(v4Dir, 'model');
addpath(scriptDir);
addpath(modelDir);

gen_v4_model;          % 从 v3 复制并固化最小仿真集参数
run_min_cases;         % 11 个关键工况
