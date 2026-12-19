function [mdl, p] = build_closedloop_v3(cfg)
%BUILD_CLOSEDLOOP_V3  200 kHz 同步 Buck 数字闭环模型（只建模，不跑仿真）
%
%   v3 相对 v2 的 8 项修正：
%    1) 同步 Buck：增加低边 Q_LS + 体二极管 D_BODY，互补门极 + 200 ns 死区
%    2) 负载阶跃移到 12 ms（10 ms 软启动结束后），默认 1.5 A→3 A
%    3) 增加 16 ms 故障测试支路（R_fault 拉 4.5 A），让限流/封锁真正动作
%    4) 增加快速过流支路：Iout 瞬时值 → 100 ns 延迟 → 4.5 A 比较器；
%       与 16 kHz 滤波后的软件后备并联
%    5) 输出电容改为硬件值 374 µF（330 µF + 2×22 µF）
%    6) PI 增加限流抗饱和：PI 输出高于限流支路时，外部复位积分器
%    7) 故障逻辑：快/慢过流 + 过压 → 3 次重试计数 → 锁存；门极统一封锁
%    8) 口径修正：Q_HS/Q_LS Rds=27 mΩ、门极 10 V、200 ns 死区、
%       PWM 360 计数、ADC 12 位量化；支持 3.3 V/5 V、11.4/12.6 V 通过 cfg 重建
%
%   仍然简化（不能当已验证）：
%     - 门极驱动用理想 10 V 逻辑，不含 LM5109B/自举；
%     - 电流采样用理想电流传感器，不含 INA180 增益/失调；
%     - NTC/热模型、F1/TVS、LDO 不在本模型范围；
%     - 死区/比较器延迟用 Transport Delay 近似。
%
%   本脚本只建模，不调用 sim()。先生成 .slx，再由用户自行 sim()。
%
%   默认工况：Vin=12 V、Vref=5 V、3 A；0～10 ms 软启动，12 ms 负载阶跃，
%   16 ms 故障支路投入，20 ms 停止。
%
%   常用覆盖：
%     build_closedloop_v3(struct('Vref',3.3))       % 3.3 V/3 A（R_load 自动 2.2 Ω）
%     build_closedloop_v3(struct('Vin',11.4))       % 低线电压
%     build_closedloop_v3(struct('FaultTime',1))    % 关闭故障测试
%     build_closedloop_v3(struct('StepTime',15e-3)) % 更晚的负载阶跃
%
%   坐标基线：2026-11-23 用户 GUI 手工排版后的 buck_closedloop_v3.slx
%   （只读 dump 审计确认：35 顶层块/62 Ctrl 内部块、器件参数、掩码、
%   求解器均与脚本一致，仅布局变化）。重跑本脚本按该基线重建块位；
%   线形由 autorouting 重新生成，与手工拖线有细微差异属正常
%   （Simscape 布线器把多分支网络画成树，见 power-electronics.md §4.6）。
%
%   返回：mdl='buck_closedloop_v3'；p 含主要参数。

if nargin < 1 || isempty(cfg)
    cfg = struct();
end
dflt = struct( ...
    'Vref', 5, 'Vin', 12, 'f_sw', 200e3, 'f_ctrl', 20e3, ...
    'Kp', 0.048, 'Ki', 90.5, 'Tss', 10e-3, ...
    'I_oc', 3.6, 'I_sc', 4.5, 'I_sc_fast', 4.5, 'V_ov', [], ...
    'Kp_ilim', 0.6, 'Vin_nom', [], ...
    'R_load', [], 'StepTime', 12e-3, 'FaultTime', 16e-3, 'R_fault', [], ...
    'StopTime', 20e-3, 't_dead', 200e-9, 't_fast', 100e-9, 'RetryMax', 3, ...
    'VoutStep', 2.467e-3, 'IoutStep', 1.343e-3, 'DutyStep', 1/360, ...
    'outDir', fileparts(mfilename('fullpath')));
fn = fieldnames(dflt);
for k = 1:numel(fn)
    if ~isfield(cfg, fn{k}) || isempty(cfg.(fn{k}))
        cfg.(fn{k}) = dflt.(fn{k});
    end
end
if isempty(cfg.V_ov),     cfg.V_ov = 1.1 * cfg.Vref; end
if isempty(cfg.Vin_nom),  cfg.Vin_nom = cfg.Vin; end
if isempty(cfg.R_load),   cfg.R_load = 2 * cfg.Vref / 3; end
if isempty(cfg.R_fault),  cfg.R_fault = cfg.Vref / cfg.I_sc; end

mdl = 'buck_closedloop_v3';
slx = fullfile(cfg.outDir, [mdl '.slx']);
if bdIsLoaded(mdl), close_system(mdl, 0); end
% new_system 前删目标目录旧 slx（限定完整路径，不用裸文件名）：
% 路径上存在同名文件会触发 "model name shadowing" 警告，
% 且旧文件有被 load_system 误命中的风险（L-11 / api-gotchas §4）
if exist(slx, 'file'), delete(slx); end

try
    new_system(mdl);
    load_system('ee_lib');
    load_system('nesl_utility');
    load_system('fl_lib');

    buildPowerStage(mdl, cfg);
    buildController(mdl, cfg);
    buildRecorders(mdl);
    configureModel(mdl, cfg);

    save_system(mdl, slx);
catch err
    if bdIsLoaded(mdl), close_system(mdl, 0); end
    if exist(slx, 'file'), delete(slx); end
    e = MException('buck_closedloop_v3:build', '建模失败: %s', err.message);
    throw(e);
end

p = struct('Kp', cfg.Kp, 'Ki', cfg.Ki, 'Tss', cfg.Tss, ...
    'f_sw', cfg.f_sw, 'f_ctrl', cfg.f_ctrl, 'Vref', cfg.Vref, ...
    'Vin', cfg.Vin, 'I_oc', cfg.I_oc, 'I_sc', cfg.I_sc, ...
    'I_sc_fast', cfg.I_sc_fast, 'V_ov', cfg.V_ov, ...
    'R_load', cfg.R_load, 'R_fault', cfg.R_fault, ...
    'StepTime', cfg.StepTime, 'FaultTime', cfg.FaultTime, ...
    't_dead', cfg.t_dead, 't_fast', cfg.t_fast, 'RetryMax', cfg.RetryMax);
fprintf('[build_closedloop_v3] 模型已保存: %s (%d 个顶层块)\n', slx, ...
    numel(find_system(mdl, 'SearchDepth', 1, 'Type', 'Block')));
end

% ============================ 功率级 ============================
function buildPowerStage(mdl, cfg)

add_block('ee_lib/Sources/Voltage Source', [mdl '/Vin_12V'], 'Position', [150 220 170 250]);
add_block('ee_lib/Semiconductors & Converters/MOSFET (Ideal, Switching)', ...
    [mdl '/Q_HS'], 'Position', [219 110 266 130]);
add_block('ee_lib/Semiconductors & Converters/MOSFET (Ideal, Switching)', ...
    [mdl '/Q_LS'], 'Position', [295 194 315 236]);
add_block('ee_lib/Semiconductors & Converters/Diode', [mdl '/D_BODY'], 'Position', [423 230 447 265]);
add_block('ee_lib/Passive/Inductor', [mdl '/L_10uH'], 'Position', [465 115 515 155]);
add_block('fl_lib/Electrical/Electrical Sensors/Current Sensor', [mdl '/IL_sen'], 'Position', [565 125 590 145]);
add_block('ee_lib/Passive/Capacitor', [mdl '/C_374uF'], 'Position', [619 230 661 275]);
add_block('ee_lib/Passive/Resistor', [mdl '/R_shunt'], 'Position', [735 151 775 179]);
add_block('fl_lib/Electrical/Electrical Sensors/Current Sensor', [mdl '/Iout_sen'], 'Position', [820 95 845 115]);
add_block('fl_lib/Electrical/Electrical Sensors/Voltage Sensor', [mdl '/Vout_sen'], 'Position', [977 170 1008 195]);
add_block('ee_lib/Passive/Resistor', [mdl '/R_load1'], 'Position', [880 205 920 235]);
add_block('ee_lib/Passive/Resistor', [mdl '/R_load2'], 'Position', [1314 235 1346 285]);
add_block('ee_lib/Switches & Breakers/SPST Switch', [mdl '/SW_load'], 'Position', [1320 145 1360 185]);
add_block('simulink/Sources/Step', [mdl '/Step_load'], 'Position', [1480 130 1505 150]);
add_block('nesl_utility/Simulink-PS Converter', [mdl '/SW_ctrl'], 'Position', [1435 130 1450 150]);
add_block('ee_lib/Passive/Resistor', [mdl '/R_fault'], 'Position', [1164 235 1186 270]);
add_block('ee_lib/Switches & Breakers/SPST Switch', [mdl '/SW_fault'], 'Position', [1165 145 1205 185]);
add_block('simulink/Sources/Step', [mdl '/Step_fault'], 'Position', [1480 195 1505 215]);
add_block('nesl_utility/Simulink-PS Converter', [mdl '/SW_fault_ctrl'], 'Position', [1435 195 1450 215]);
add_block('fl_lib/Electrical/Electrical Elements/Electrical Reference', [mdl '/GND'], 'Position', [270 355 310 385]);
add_block('nesl_utility/Solver Configuration', [mdl '/Solver'], 'Position', [130 360 190 380]);
add_block('nesl_utility/PS-Simulink Converter', [mdl '/Vout_conv'], 'Position', [1055 195 1075 225]);
add_block('nesl_utility/PS-Simulink Converter', [mdl '/IL_conv'], 'Position', [645 110 665 130]);
add_block('nesl_utility/PS-Simulink Converter', [mdl '/Iout_conv'], 'Position', [920 -5 945 25]);
add_block('nesl_utility/Simulink-PS Converter', [mdl '/GateH_conv'], 'Position', [230 20 260 40]);
add_block('nesl_utility/Simulink-PS Converter', [mdl '/GateL_conv'], 'Position', [345 206 360 224]);

% ---- 朝向（用户 2026-11-23 手工基线：19 块非默认朝向）----
set_param([mdl '/Vin_12V'],       'Orientation', 'down');
set_param([mdl '/Q_HS'],          'Orientation', 'down');
set_param([mdl '/Q_LS'],          'Orientation', 'left');
set_param([mdl '/D_BODY'],        'Orientation', 'up');
set_param([mdl '/C_374uF'],       'Orientation', 'down');
set_param([mdl '/R_load1'],       'Orientation', 'down');
set_param([mdl '/R_load2'],       'Orientation', 'down');
set_param([mdl '/R_fault'],       'Orientation', 'down');
set_param([mdl '/Vout_sen'],      'Orientation', 'down');
set_param([mdl '/SW_load'],       'Orientation', 'up');
set_param([mdl '/SW_fault'],      'Orientation', 'up');
set_param([mdl '/Step_load'],     'Orientation', 'left');
set_param([mdl '/Step_fault'],    'Orientation', 'left');
set_param([mdl '/SW_ctrl'],       'Orientation', 'left');
set_param([mdl '/SW_fault_ctrl'], 'Orientation', 'left');
set_param([mdl '/GateH_conv'],    'Orientation', 'down');
set_param([mdl '/GateL_conv'],    'Orientation', 'left');
set_param([mdl '/GND'],           'Orientation', 'down');
set_param([mdl '/Solver'],        'Orientation', 'up');

% ---- 朝向重算后回填终值坐标（L-25：set Orientation 会顶掉 add_block 的
%      Position，设过朝向的块必须在其后回填；终值取用户手工版的 dump 实测）----
set_param([mdl '/Vin_12V'],       'Position', [150 220 170 250]);
set_param([mdl '/Q_HS'],          'Position', [219 110 266 130]);
set_param([mdl '/Q_LS'],          'Position', [295 194 315 236]);
set_param([mdl '/D_BODY'],        'Position', [423 230 447 265]);
set_param([mdl '/C_374uF'],       'Position', [619 230 661 275]);
set_param([mdl '/R_load1'],       'Position', [880 205 920 235]);
set_param([mdl '/R_load2'],       'Position', [1314 235 1346 285]);
set_param([mdl '/R_fault'],       'Position', [1164 235 1186 270]);
set_param([mdl '/Vout_sen'],      'Position', [977 170 1008 195]);
set_param([mdl '/SW_load'],       'Position', [1320 145 1360 185]);
set_param([mdl '/SW_fault'],      'Position', [1165 145 1205 185]);
set_param([mdl '/Step_load'],     'Position', [1480 130 1505 150]);
set_param([mdl '/Step_fault'],    'Position', [1480 195 1505 215]);
set_param([mdl '/SW_ctrl'],       'Position', [1435 130 1450 150]);
set_param([mdl '/SW_fault_ctrl'], 'Position', [1435 195 1450 215]);
set_param([mdl '/GateH_conv'],    'Position', [230 20 260 40]);
set_param([mdl '/GateL_conv'],    'Position', [345 206 360 224]);
set_param([mdl '/GND'],           'Position', [270 355 310 385]);
set_param([mdl '/Solver'],        'Position', [130 360 190 380]);

set_param([mdl '/Vin_12V'], 'dc_voltage', num2str(cfg.Vin, 10));
set_param([mdl '/Q_HS'], 'port_option', 'ee.enum.controlport.ps', 'Rds', '0.027', 'Vth', '2');
set_param([mdl '/Q_LS'], 'port_option', 'ee.enum.controlport.ps', 'Rds', '0.027', 'Vth', '2');
set_param([mdl '/D_BODY'], 'Vf', '0.7', 'Ron', '0.027', 'Goff', '1e-8');
set_param([mdl '/L_10uH'], 'l', '10e-6', 'r', '0.068');
set_param([mdl '/C_374uF'], 'c', '374e-6', 'r', '0.01');
set_param([mdl '/R_shunt'], 'R', '0.03');
set_param([mdl '/R_load1'], 'R', num2str(cfg.R_load, 10));
set_param([mdl '/R_load2'], 'R', num2str(cfg.R_load, 10));
set_param([mdl '/R_fault'], 'R', num2str(cfg.R_fault, 10));

set_param([mdl '/SW_load'], 'R_closed', '1e-3', 'G_open', '1e-9', ...
    'Threshold', '0.5', 'initial_vT', '0');
set_param([mdl '/SW_fault'], 'R_closed', '1e-3', 'G_open', '1e-9', ...
    'Threshold', '0.5', 'initial_vT', '0');
set_param([mdl '/Step_load'], 'Time', num2str(cfg.StepTime, 10), ...
    'Before', '0', 'After', '1');
set_param([mdl '/Step_fault'], 'Time', num2str(cfg.FaultTime, 10), ...
    'Before', '0', 'After', '1');

% 主功率拓扑
wire(mdl, 'Vin_12V/LConn1',   'Q_HS/RConn1');       % Vin+ → 高边漏极
wire(mdl, 'Q_HS/RConn2',      'Q_LS/RConn1');       % 高边源极 → SW → 低边漏极
wire(mdl, 'Q_HS/RConn2',      'D_BODY/RConn1');     % SW → 体二极管阴极
wire(mdl, 'Q_HS/RConn2',      'L_10uH/LConn1');     % SW → 电感
wire(mdl, 'Q_LS/RConn2',      'GND/LConn1');        % 低边源极 → GND
wire(mdl, 'D_BODY/LConn1',    'GND/LConn1');        % 体二极管阳极 → GND
wire(mdl, 'L_10uH/RConn1',    'IL_sen/LConn1');
wire(mdl, 'IL_sen/RConn2',    'C_374uF/LConn1');    % 电感 → 输出电容节点
wire(mdl, 'IL_sen/RConn2',    'R_shunt/LConn1');
wire(mdl, 'R_shunt/RConn1',   'Iout_sen/LConn1');   % 采样电阻 → 输出电流传感器
wire(mdl, 'Iout_sen/RConn2',  'R_load1/LConn1');
wire(mdl, 'Iout_sen/RConn2',  'SW_load/RConn1');
wire(mdl, 'Iout_sen/RConn2',  'Vout_sen/LConn1');   % 反馈取在 R_shunt 之后
wire(mdl, 'Iout_sen/RConn2',  'SW_fault/RConn1');   % 故障支路
wire(mdl, 'SW_load/LConn2',   'R_load2/LConn1');
wire(mdl, 'SW_fault/LConn2',  'R_fault/LConn1');

wire(mdl, 'Vin_12V/RConn1',   'GND/LConn1');
wire(mdl, 'C_374uF/RConn1',   'GND/LConn1');
wire(mdl, 'R_load1/RConn1',   'GND/LConn1');
wire(mdl, 'R_load2/RConn1',   'GND/LConn1');
wire(mdl, 'R_fault/RConn1',   'GND/LConn1');
wire(mdl, 'Vout_sen/RConn2',  'GND/LConn1');
wire(mdl, 'Solver/RConn1',    'GND/LConn1');

% 信号域
wire(mdl, 'Vout_sen/RConn1',  'Vout_conv/LConn1');
wire(mdl, 'IL_sen/RConn1',    'IL_conv/LConn1');
wire(mdl, 'Iout_sen/RConn1',  'Iout_conv/LConn1');
wire(mdl, 'Step_load/1',      'SW_ctrl/1');
wire(mdl, 'SW_ctrl/RConn1',   'SW_load/LConn1');
wire(mdl, 'Step_fault/1',     'SW_fault_ctrl/1');
wire(mdl, 'SW_fault_ctrl/RConn1', 'SW_fault/LConn1');
wire(mdl, 'GateH_conv/RConn1','Q_HS/LConn1');
wire(mdl, 'GateL_conv/RConn1','Q_LS/LConn1');
end

% ============================ 控制级 ============================
function buildController(mdl, cfg)
ctrl = [mdl '/Ctrl'];
% 外框沿用用户 2026-11-23 手工基线的小框风格（约 90x240）：
% 端口沿框边分布即可，框体过大会罩住功率级块并拉乱布线（L-29）
add_block('built-in/Subsystem', ctrl, 'Position', [1230 -250 1340 -20]);

add_block('simulink/Ports & Subsystems/In1', [ctrl '/Vout'], 'Position', [20 40 50 60]);
add_block('simulink/Ports & Subsystems/In1', [ctrl '/Iout'], 'Position', [20 460 50 480]);
add_block('simulink/Ports & Subsystems/Out1', [ctrl '/GateH'], 'Position', [1500 190 1530 210]);
add_block('simulink/Ports & Subsystems/Out1', [ctrl '/Duty'], 'Position', [1500 130 1530 150]);
set_param([ctrl '/Duty'], 'Port', '2');
add_block('simulink/Ports & Subsystems/Out1', [ctrl '/Fault'], 'Position', [1500 370 1530 390]);
set_param([ctrl '/Fault'], 'Port', '3');
add_block('simulink/Ports & Subsystems/Out1', [ctrl '/VrefSoft'], 'Position', [1500 230 1530 250]);
set_param([ctrl '/VrefSoft'], 'Port', '4');
add_block('simulink/Ports & Subsystems/Out1', [ctrl '/GateL'], 'Position', [1500 310 1530 330]);
set_param([ctrl '/GateL'], 'Port', '5');

mask = Simulink.Mask.create(ctrl);
mask.Type = 'Buck closed-loop digital controller (v3)';
mask.Description = '20 kHz PI + 200 kHz ADC；同步互补门极/200 ns 死区；快慢过流+OVP；3 次重试后锁存';
prm = { ...
    'Vref',      num2str(cfg.Vref, 10),      '输出电压基准 Vref [V]'; ...
    'f_sw',      num2str(cfg.f_sw, 10),      '开关频率 f_sw [Hz]'; ...
    'f_ctrl',    num2str(cfg.f_ctrl, 10),    '控制更新频率 f_ctrl [Hz]'; ...
    'Kp',        num2str(cfg.Kp, 10),        '电压环比例增益 Kp'; ...
    'Ki',        num2str(cfg.Ki, 10),        '电压环积分增益 Ki [1/s]'; ...
    'Tss',       num2str(cfg.Tss, 10),       '软启动时间 Tss [s]'; ...
    'I_oc',      num2str(cfg.I_oc, 10),      '软件限流阈值 I_oc [A]'; ...
    'I_sc',      num2str(cfg.I_sc, 10),      '慢速短路阈值 I_sc [A]'; ...
    'I_sc_fast', num2str(cfg.I_sc_fast, 10), '快速比较器阈值 I_sc_fast [A]'; ...
    'V_ov',      num2str(cfg.V_ov, 10),      '过压阈值 V_ov [V]'; ...
    'Kp_ilim',   num2str(cfg.Kp_ilim, 10),   '电流限幅支路增益 Kp_ilim [1/Ohm]'; ...
    'Vin_nom',   num2str(cfg.Vin_nom, 10),   '输入电压标称值 Vin_nom [V]'; ...
    't_dead',    num2str(cfg.t_dead, 10),    '互补死区 t_dead [s]'; ...
    't_fast',    num2str(cfg.t_fast, 10),    '快速过流滤波/延迟 t_fast [s]'; ...
    'RetryMax',  num2str(cfg.RetryMax, 10),  '故障重试次数上限'};
for k = 1:size(prm, 1)
    mask.addParameter('Type', 'edit', 'Name', prm{k, 1}, ...
        'Value', prm{k, 2}, 'Prompt', prm{k, 3});
end

% ---- 反馈滤波 + 200 kHz ADC + 12 位量化 ----
tauV = 1 / (2 * pi * 1300);
tauI = 1 / (2 * pi * 16000);
add_tf(ctrl, 'VoutFilt', [90 50 150 70], tauV);
add_zoh(ctrl, 'VoutADC', [190 50 230 70], '[1/f_sw 1/(2*f_sw)]');
add_quant(ctrl, 'VoutQ', 250, 50, cfg.VoutStep);

add_tf(ctrl, 'IoutFilt', [90 450 150 470], tauI);
add_zoh(ctrl, 'IoutADC', [190 450 230 470], '[1/f_sw 1/(2*f_sw)]');
add_quant(ctrl, 'IoutQ', 250, 450, cfg.IoutStep);

% ---- 软启动 ----
add_block('simulink/Sources/Ramp', [ctrl '/Ramp'], 'Position', [90 120 140 140]);
set_param([ctrl '/Ramp'], 'Slope', 'Vref/Tss', 'Start', '0', 'InitialOutput', '0');
add_block('simulink/Discontinuities/Saturation', [ctrl '/VrefSat'], 'Position', [190 120 230 140]);
set_param([ctrl '/VrefSat'], 'UpperLimit', 'Vref', 'LowerLimit', '0');

% ---- 电压 PI（20 kHz）----
add_sum(ctrl, 'SumErr', [380 55 410 85], '+-');
add_block('simulink/Discrete/Discrete PID Controller', [ctrl '/PI'], 'Position', [450 47 540 98]);
set_param([ctrl '/PI'], 'Controller', 'PI', 'Form', 'Parallel', ...
    'TimeDomain', 'Discrete', 'SampleTime', '1/f_ctrl', ...
    'IntegratorMethod', 'Forward Euler', ...
    'P', 'Kp', 'I', 'Ki', 'D', '0', 'UseKiTs', 'off', ...
    'LimitOutput', 'on', 'UpperSaturationLimit', '0.95', 'LowerSaturationLimit', '0', ...
    'AntiWindupMode', 'clamping', 'LimitIntegrator', 'on', ...
    'UpperIntegratorSaturationLimit', '0.95', 'LowerIntegratorSaturationLimit', '0', ...
    'InitialConditionForIntegrator', '0', 'ExternalReset', 'level');

% ---- 电流限幅支路 ----
add_gain(ctrl, 'Dff', [400 160 440 180], '1/Vin_nom');
add_const(ctrl, 'C_Ioc', [400 240 440 260], 'I_oc');
add_sum(ctrl, 'SumIoc', [480 235 510 265], '+-');
add_gain(ctrl, 'KpIlim', [550 240 590 260], 'Kp_ilim');
add_sum(ctrl, 'SumDlim', [640 175 670 205], '++');
add_block('simulink/Discontinuities/Saturation', [ctrl '/DlimSat'], 'Position', [710 170 750 190]);
set_param([ctrl '/DlimSat'], 'UpperLimit', '0.95', 'LowerLimit', '0');
add_block('simulink/Math Operations/MinMax', [ctrl '/MinDuty'], 'Position', [790 120 820 160]);
set_param([ctrl '/MinDuty'], 'Function', 'min', 'Inputs', '2');

% ---- 限流抗饱和：PI 高于限流支路时复位积分器 ----
add_sum(ctrl, 'DlimErr', [680 45 710 75], '+-');
add_relay(ctrl, 'LimitReset', [740 45 780 85], '0.02', '0', '1', '0');

% ---- PWM 360 计数量化 + 20 kHz 一拍延迟 ----
add_quant(ctrl, 'DutyQ', 850, 130, cfg.DutyStep);
add_block('simulink/Discrete/Unit Delay', [ctrl '/DutyDelay'], 'Position', [960 130 1000 150]);
set_param([ctrl '/DutyDelay'], 'SampleTime', '1/f_ctrl', 'InitialCondition', '0');

add_block('simulink/Sources/Repeating Sequence', [ctrl '/Carrier'], 'Position', [960 205 1000 225]);
set_param([ctrl '/Carrier'], 'rep_seq_t', '[0 1/f_sw]', 'rep_seq_y', '[0 1]');
add_block('simulink/Logic and Bit Operations/Relational Operator', [ctrl '/CmpPWM'], ...
    'Position', [1030 195 1060 215]);
set_param([ctrl '/CmpPWM'], 'Operator', '>');
add_block('simulink/Signal Attributes/Data Type Conversion', [ctrl '/PwmConv'], ...
    'Position', [1080 195 1120 215]);
set_param([ctrl '/PwmConv'], 'OutDataTypeStr', 'double');

% ---- 互补门极 + 死区 ----
add_logic(ctrl, 'NOT1', [1160 250 1180 270], 'NOT', '1');
add_delay(ctrl, 'DelayH', [1160 190 1200 210], 't_dead');
add_delay(ctrl, 'DelayL', [1160 310 1200 330], 't_dead');
add_const(ctrl, 'Zero', [1160 370 1200 390], '0');
add_switch(ctrl, 'SwitchH', [1240 190 1270 210], '0.5');
add_switch(ctrl, 'SwitchL', [1240 310 1270 330], '0.5');
add_gain(ctrl, 'Gain10H', [1310 190 1350 210], '10');
add_gain(ctrl, 'Gain10L', [1310 310 1350 330], '10');
add_block('simulink/Math Operations/Product', [ctrl '/ProdGateH'], 'Position', [1400 190 1440 230]);
set_param([ctrl '/ProdGateH'], 'Inputs', '2');
add_block('simulink/Math Operations/Product', [ctrl '/ProdGateL'], 'Position', [1400 310 1440 350]);
set_param([ctrl '/ProdGateL'], 'Inputs', '2');

% ---- 快速/慢速过流 + 过压 + 重试锁存 ----
add_delay(ctrl, 'FastDelay', [250 510 290 530], 't_fast');
add_relay(ctrl, 'FastOC', [310 510 350 530], 'I_sc_fast', ...
    '(I_sc_fast-0.05)', '1', '0');
add_relay(ctrl, 'SlowOC', [400 450 450 490], 'I_sc', '0.5', '1', '0');
add_relay(ctrl, 'OVP', [400 550 450 590], 'V_ov', ...
    '(V_ov*0.99)', '1', '0');
add_logic(ctrl, 'ORFault', [500 524 530 556], 'OR', '3');
add_block('simulink/Logic and Bit Operations/Detect Rise Positive', ...
    [ctrl '/DetectRise'], 'Position', [560 520 600 540]);
set_param([ctrl '/DetectRise'], 'vinit', '0');
% 故障重试计数：Counter Limited 是无输入纯源块（实测 Inport=0，不能由边沿触发），
% 改用"边沿脉冲 + Sum(++) + Unit Delay"离散累加器（1/f_ctrl 采样）计故障上升沿次数
add_block('simulink/Math Operations/Sum', [ctrl '/RetryCnt_sum'], ...
    'Position', [640 515 670 545]);
set_param([ctrl '/RetryCnt_sum'], 'IconShape', 'round', 'Inputs', '++');
add_block('simulink/Discrete/Unit Delay', [ctrl '/RetryCnt_z'], ...
    'Position', [610 560 650 580]);
set_param([ctrl '/RetryCnt_z'], 'SampleTime', '1/f_ctrl', 'InitialCondition', '0');
add_block('simulink/Logic and Bit Operations/Compare To Constant', ...
    [ctrl '/LatchCmp'], 'Position', [720 510 760 530]);
set_param([ctrl '/LatchCmp'], 'relop', '>=', 'const', 'RetryMax');
add_logic(ctrl, 'NotFault', [560 560 580 580], 'NOT', '1');
add_logic(ctrl, 'NotLatch', [770 560 790 580], 'NOT', '1');
add_logic(ctrl, 'GateEnable', [800 560 820 580], 'AND', '2');
add_block('simulink/Signal Attributes/Data Type Conversion', [ctrl '/GateEnableD'], ...
    'Position', [850 560 880 580]);
set_param([ctrl '/GateEnableD'], 'OutDataTypeStr', 'double');
add_logic(ctrl, 'FaultOut', [800 510 820 530], 'OR', '2');
add_block('simulink/Signal Attributes/Data Type Conversion', [ctrl '/FaultD'], ...
    'Position', [850 510 880 530]);
set_param([ctrl '/FaultD'], 'OutDataTypeStr', 'double');

% ---- 内部连线 ----
% 注：VoutQ/IoutQ/DutyQ 量化链内部连线（g1→r→g2）已由 add_quant 完成，
%     这里只连链间，重复连输入口会报"目标端口已有信号线连接"
wire(ctrl, 'Vout/1', 'VoutFilt/1');
wire(ctrl, 'VoutFilt/1', 'VoutADC/1');
wire(ctrl, 'VoutADC/1', 'VoutQ_g1/1');
wire(ctrl, 'VoutQ_g2/1', 'SumErr/2');
wire(ctrl, 'VoutQ_g2/1', 'Dff/1');
wire(ctrl, 'VoutQ_g2/1', 'OVP/1');

wire(ctrl, 'Iout/1', 'IoutFilt/1');
wire(ctrl, 'IoutFilt/1', 'IoutADC/1');
wire(ctrl, 'IoutADC/1', 'IoutQ_g1/1');

wire(ctrl, 'IoutQ_g2/1', 'SumIoc/2');
wire(ctrl, 'IoutQ_g2/1', 'SlowOC/1');

wire(ctrl, 'Ramp/1', 'VrefSat/1');
wire(ctrl, 'VrefSat/1', 'SumErr/1');
wire(ctrl, 'VrefSat/1', 'VrefSoft/1');
wire(ctrl, 'SumErr/1', 'PI/1');

wire(ctrl, 'C_Ioc/1', 'SumIoc/1');
wire(ctrl, 'SumIoc/1', 'KpIlim/1');
wire(ctrl, 'Dff/1', 'SumDlim/1');
wire(ctrl, 'KpIlim/1', 'SumDlim/2');
wire(ctrl, 'SumDlim/1', 'DlimSat/1');

wire(ctrl, 'PI/1', 'MinDuty/1');
wire(ctrl, 'PI/1', 'DlimErr/1');
wire(ctrl, 'DlimSat/1', 'MinDuty/2');
wire(ctrl, 'DlimSat/1', 'DlimErr/2');
wire(ctrl, 'DlimErr/1', 'LimitReset/1');
wire(ctrl, 'LimitReset/1', 'PI/2');

wire(ctrl, 'MinDuty/1', 'DutyQ_g1/1');

wire(ctrl, 'DutyQ_g2/1', 'DutyDelay/1');
wire(ctrl, 'DutyQ_g2/1', 'Duty/1');

wire(ctrl, 'DutyDelay/1', 'CmpPWM/1');
wire(ctrl, 'Carrier/1', 'CmpPWM/2');
wire(ctrl, 'CmpPWM/1', 'PwmConv/1');

wire(ctrl, 'PwmConv/1', 'NOT1/1');
wire(ctrl, 'PwmConv/1', 'DelayH/1');
wire(ctrl, 'PwmConv/1', 'SwitchH/2');
wire(ctrl, 'NOT1/1', 'DelayL/1');
wire(ctrl, 'NOT1/1', 'SwitchL/2');
wire(ctrl, 'DelayH/1', 'SwitchH/1');
wire(ctrl, 'DelayL/1', 'SwitchL/1');
wire(ctrl, 'Zero/1', 'SwitchH/3');
wire(ctrl, 'Zero/1', 'SwitchL/3');
wire(ctrl, 'SwitchH/1', 'Gain10H/1');
wire(ctrl, 'SwitchL/1', 'Gain10L/1');

wire(ctrl, 'Gain10H/1', 'ProdGateH/1');
wire(ctrl, 'Gain10L/1', 'ProdGateL/1');
wire(ctrl, 'ProdGateH/1', 'GateH/1');
wire(ctrl, 'ProdGateL/1', 'GateL/1');

wire(ctrl, 'Iout/1', 'FastDelay/1');
wire(ctrl, 'FastDelay/1', 'FastOC/1');
wire(ctrl, 'FastOC/1', 'ORFault/1');
wire(ctrl, 'SlowOC/1', 'ORFault/2');
wire(ctrl, 'OVP/1', 'ORFault/3');

wire(ctrl, 'ORFault/1', 'DetectRise/1');
wire(ctrl, 'DetectRise/1', 'RetryCnt_sum/1');
wire(ctrl, 'RetryCnt_z/1', 'RetryCnt_sum/2');
wire(ctrl, 'RetryCnt_sum/1', 'RetryCnt_z/1');
wire(ctrl, 'RetryCnt_sum/1', 'LatchCmp/1');
wire(ctrl, 'LatchCmp/1', 'NotLatch/1');

wire(ctrl, 'ORFault/1', 'NotFault/1');
wire(ctrl, 'NotFault/1', 'GateEnable/1');
wire(ctrl, 'NotLatch/1', 'GateEnable/2');
wire(ctrl, 'GateEnable/1', 'GateEnableD/1');
wire(ctrl, 'GateEnableD/1', 'ProdGateH/2');
wire(ctrl, 'GateEnableD/1', 'ProdGateL/2');

wire(ctrl, 'ORFault/1', 'FaultOut/1');
wire(ctrl, 'LatchCmp/1', 'FaultOut/2');
wire(ctrl, 'FaultOut/1', 'FaultD/1');
wire(ctrl, 'FaultD/1', 'Fault/1');

% ---- 顶层 Ctrl 接口 ----
wire(mdl, 'Vout_conv/1', 'Ctrl/1');
wire(mdl, 'Iout_conv/1', 'Ctrl/2');
wire(mdl, 'Ctrl/1', 'GateH_conv/1');
wire(mdl, 'Ctrl/5', 'GateL_conv/1');
end

% ============================ 记录 ============================
function buildRecorders(mdl)
tw = { ...
    'TW_Vout',  'Vout_ts',  [1070 255 1160 275],  'Vout_conv/1'; ...
    'TW_IL',    'IL_ts',    [675 110 755 130],    'IL_conv/1'; ...
    'TW_Iout',  'Iout_ts',  [975 -5 1075 25],     'Iout_conv/1'; ...
    'TW_PWM_H', 'PWM_H_ts', [1405 -235 1480 -215],'Ctrl/1'; ...
    'TW_PWM_L', 'PWM_L_ts', [1405 -55 1480 -35],  'Ctrl/5'; ...
    'TW_Duty',  'Duty_ts',  [1405 -190 1480 -170],'Ctrl/2'; ...
    'TW_Fault', 'Fault_ts', [1405 -145 1480 -125],'Ctrl/3'; ...
    'TW_Vref',  'Vref_ts',  [1405 -100 1480 -80], 'Ctrl/4'};
for k = 1:size(tw, 1)
    add_block('simulink/Sinks/To Workspace', [mdl '/' tw{k, 1}], 'Position', tw{k, 3});
    set_param([mdl '/' tw{k, 1}], 'VariableName', tw{k, 2}, ...
        'SaveFormat', 'Timeseries', 'MaxDataPoints', 'inf');
    wire(mdl, tw{k, 4}, [tw{k, 1} '/1']);
end
% TW_Vout 用户手工版朝向为 down（L-25：设朝向后回填坐标）
set_param([mdl '/TW_Vout'], 'Orientation', 'down', 'Position', [1070 255 1160 275]);
end

% ============================ 模型配置 ============================
function configureModel(mdl, cfg)
set_param(mdl, ...
    'Solver', 'ode23tb', ...
    'RelTol', '1e-3', ...
    'MaxStep', '1e-7', ...
    'StopTime', num2str(cfg.StopTime, 10), ...
    'ReturnWorkspaceOutputs', 'on', ...
    'SaveTime', 'on', ...
    'StartTime', '0');
end

% ============================ 局部工具 ============================
function wire(parent, src, dst)
try
    add_line(parent, src, dst, 'autorouting', 'on');
catch err
    error('连线失败: %s -> %s\n原始报错: %s', src, dst, err.message);
end
end

function add_gain(parent, name, pos, gain)
add_block('simulink/Math Operations/Gain', [parent '/' name], 'Position', pos);
set_param([parent '/' name], 'Gain', gain);
end

function add_const(parent, name, pos, val)
add_block('simulink/Sources/Constant', [parent '/' name], 'Position', pos);
set_param([parent '/' name], 'Value', val);
end

function add_sum(parent, name, pos, inputs)
add_block('simulink/Math Operations/Sum', [parent '/' name], 'Position', pos);
set_param([parent '/' name], 'IconShape', 'round', 'Inputs', inputs);
end

function add_relay(parent, name, pos, on, off, onout, offout)
add_block('simulink/Discontinuities/Relay', [parent '/' name], 'Position', pos);
set_param([parent '/' name], 'OnSwitchValue', on, 'OffSwitchValue', off, ...
    'OnOutputValue', onout, 'OffOutputValue', offout);
end

function add_logic(parent, name, pos, op, inputs)
add_block('simulink/Logic and Bit Operations/Logical Operator', ...
    [parent '/' name], 'Position', pos);
set_param([parent '/' name], 'Operator', op, 'Inputs', inputs);
end

function add_switch(parent, name, pos, threshold)
add_block('simulink/Signal Routing/Switch', [parent '/' name], 'Position', pos);
set_param([parent '/' name], 'Criteria', 'u2 >= Threshold', 'Threshold', threshold);
end

function add_delay(parent, name, pos, delay)
add_block('simulink/Continuous/Transport Delay', [parent '/' name], 'Position', pos);
set_param([parent '/' name], 'DelayTime', delay, 'InitialOutput', '0');
end

function add_round(parent, name, pos)
add_block('simulink/Math Operations/Rounding Function', ...
    [parent '/' name], 'Position', pos);
set_param([parent '/' name], 'Operator', 'round');
end

function add_quant(parent, prefix, x, y, step)
add_gain(parent, [prefix '_g1'], [x y x+20 y+20], num2str(1/step, 10));
add_round(parent, [prefix '_r'], [x+30 y x+50 y+20]);
add_gain(parent, [prefix '_g2'], [x+60 y x+80 y+20], num2str(step, 10));
wire(parent, [prefix '_g1/1'], [prefix '_r/1']);
wire(parent, [prefix '_r/1'], [prefix '_g2/1']);
end

function add_zoh(parent, name, pos, st)
add_block('simulink/Discrete/Zero-Order Hold', [parent '/' name], 'Position', pos);
set_param([parent '/' name], 'SampleTime', st);
end

function add_tf(parent, name, pos, tau)
add_block('simulink/Continuous/Transfer Fcn', [parent '/' name], 'Position', pos);
set_param([parent '/' name], 'Numerator', '[1]', ...
    'Denominator', sprintf('[%.6g 1]', tau));
end
