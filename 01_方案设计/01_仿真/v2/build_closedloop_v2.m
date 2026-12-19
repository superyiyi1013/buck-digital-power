function [mdl, p] = build_closedloop_v2(cfg)
%BUILD_CLOSEDLOOP_V2  生成口径对齐的 200 kHz 数字闭环 Buck 模型 buck_closedloop_v2.slx
%
%   [mdl, p] = build_closedloop_v2(cfg)
%
%   用途：程序化搭建同步 Buck 功率级（Simscape 物理域）+ 数字电压 PI 闭环
%   （信号域）仿真模型，运行后在本脚本所在目录生成 buck_closedloop_v2.slx。
%   运行方法：build_closedloop_v2()（默认口径），或
%   build_closedloop_v2(struct('Kp',0.06,'Tss',12e-3))（cfg 字段覆盖默认值）。
%
%   口径声明（唯一基准：01_方案设计/00_项目口径.md）：
%     额定输出 5 V / 3 A，开关频率 200 kHz，同步 Buck（理想 MOSFET + 续流
%     二极管）。负载两路各 R_load=3.333 Ohm，6 ms 阶跃投入第二路后
%     5 V 下总电流约 3 A（两路并联 1.667 Ohm）。
%
%   时序说明（StopTime = 20 ms）：
%     0～10 ms  软启动：Vref 斜坡 0→5 V（Tss = 10 ms，口径"初始约 10 ms"）
%     6 ms      负载阶跃：第二路 3.333 Ohm 投入。落在软启动中段是
%               "负载 6 ms 阶跃到 3 A"与 10 ms 软启动的自然组合；
%               如需"稳态后阶跃"，可用 cfg.StepTime 自行调整。
%     10～20 ms 5 V / 3 A 稳态观察窗
%
%   本脚本仅建模，未运行仿真：所有波形与数值结论均未验证，须由用户在
%   自己的 MATLAB（R2025b）中运行本脚本生成 .slx 后自行 sim() 验证。
%
%   v2 相对 v1（closedloop/build_closedloop.m，R2025b 实测通过）的三处
%   口径修正，其余块清单、参数名与连线拓扑与 v1 一致：
%     1) PI 控制更新频率 f_ctrl = 20 kHz（口径"PI 初始 20 kHz"）：
%        PI 与一拍延迟 DutyDelay 的 SampleTime = 1/f_ctrl；
%        反馈 ADC 的 ZOH 仍为 200 kHz PWM 中点采样
%        （[1/f_sw 1/(2*f_sw)]，对应 TIM1 硬件触发 ADC）；
%     2) 软启动 Tss = 10 ms（v1 为 2 ms）；
%     3) StopTime = 20 ms（v1 为 14 ms）。
%
%   cfg 可覆盖字段（默认值）：
%     Vref=5  f_sw=200e3  f_ctrl=20e3  Kp=0.048  Ki=90.5  Tss=10e-3
%     I_oc=3.6  I_sc=4.5  Kp_ilim=0.6  Vin_nom=12
%     R_load=3.333  StepTime=6e-3  outDir=本脚本所在目录
%
%   返回：mdl = 'buck_closedloop_v2'；
%         p 含 Kp/Ki/Tss/f_sw/f_ctrl/Vref/I_oc/I_sc（取 cfg 值）。
%   建模失败时抛 buck_closedloop_v2:build，并关闭未保存的内存模型、
%   删除半成品 .slx；重复运行覆盖同名 .slx 属预期行为（幂等重跑）。
%
%   排版约定（power-electronics.md §4 与经验库）：
%     全部块 Position 四值取 5 的倍数（教训 L-14：位置吸附 5 px 网格）；
%     Q_HS/D_FW/C_220uF/R_load1/R_load2 先 set Orientation 再回填
%     Position 终值（教训 L-25：朝向重算会顶掉 add_block 的坐标）；
%     不调用 arrangeSystem；线形由 autorouting 生成，多分支网络
%     （地线 7 分叉等）残留折角属正常。

if nargin < 1 || isempty(cfg)
    cfg = struct();
end
dflt = struct( ...
    'Vref', 5, 'f_sw', 200e3, 'f_ctrl', 20e3, ...
    'Kp', 0.048, 'Ki', 90.5, 'Tss', 10e-3, ...
    'I_oc', 3.6, 'I_sc', 4.5, 'Kp_ilim', 0.6, 'Vin_nom', 12, ...
    'R_load', 3.333, 'StepTime', 6e-3, ...
    'outDir', fileparts(mfilename('fullpath')));
fn = fieldnames(dflt);
for k = 1:numel(fn)
    if ~isfield(cfg, fn{k}) || isempty(cfg.(fn{k}))
        cfg.(fn{k}) = dflt.(fn{k});
    end
end

mdl = 'buck_closedloop_v2';
slx = fullfile(cfg.outDir, [mdl '.slx']);
if bdIsLoaded(mdl), close_system(mdl, 0); end

try
    new_system(mdl);
    load_system('ee_lib');
    load_system('nesl_utility');
    load_system('fl_lib');

    buildPowerStage(mdl, cfg);
    buildController(mdl, cfg);
    buildRecorders(mdl);
    configureModel(mdl);

    save_system(mdl, slx);
catch err
    if bdIsLoaded(mdl), close_system(mdl, 0); end
    if exist(slx, 'file'), delete(slx); end
    e = MException('buck_closedloop_v2:build', '建模失败: %s', err.message);
    throw(e);
end

p = struct('Kp', cfg.Kp, 'Ki', cfg.Ki, 'Tss', cfg.Tss, 'f_sw', cfg.f_sw, ...
    'f_ctrl', cfg.f_ctrl, 'Vref', cfg.Vref, 'I_oc', cfg.I_oc, 'I_sc', cfg.I_sc);
fprintf('[build_closedloop_v2] 模型已保存: %s (%d 个顶层块)\n', slx, ...
    numel(find_system(mdl, 'SearchDepth', 1, 'Type', 'Block')));
end

% ============================ 功率级 ============================
function buildPowerStage(mdl, cfg)
% 坐标基线沿用 v1 用户手工排版（经只读审计确认电气连接与参数一致），
% 全部四值取整到 5 的倍数（教训 L-14：非 5 倍数坐标会被网格吸附走）。

add_block('ee_lib/Sources/Voltage Source', [mdl '/Vin_12V'], 'Position', [150 210 180 250]);
add_block('ee_lib/Semiconductors & Converters/MOSFET (Ideal, Switching)', ...
    [mdl '/Q_HS'], 'Position', [280 120 340 145]);
add_block('ee_lib/Semiconductors & Converters/Diode', [mdl '/D_FW'], 'Position', [405 215 435 250]);
add_block('ee_lib/Passive/Inductor', [mdl '/L_10uH'], 'Position', [465 130 515 170]);
add_block('fl_lib/Electrical/Electrical Sensors/Current Sensor', [mdl '/IL_sen'], 'Position', [560 140 585 160]);
add_block('ee_lib/Passive/Capacitor', [mdl '/C_220uF'], 'Position', [620 205 670 265]);
add_block('ee_lib/Passive/Resistor', [mdl '/R_shunt'], 'Position', [735 145 795 195]);
add_block('fl_lib/Electrical/Electrical Sensors/Current Sensor', [mdl '/Iout_sen'], 'Position', [825 85 850 105]);
add_block('fl_lib/Electrical/Electrical Sensors/Voltage Sensor', [mdl '/Vout_sen'], 'Position', [995 140 1025 165]);
add_block('ee_lib/Passive/Resistor', [mdl '/R_load1'], 'Position', [885 205 915 240]);
add_block('ee_lib/Passive/Resistor', [mdl '/R_load2'], 'Position', [1315 215 1335 250]);
add_block('ee_lib/Switches & Breakers/SPST Switch', [mdl '/SW_load'], 'Position', [1265 80 1305 120]);
add_block('simulink/Sources/Step', [mdl '/Step_load'], 'Position', [1485 80 1510 100]);
add_block('nesl_utility/Simulink-PS Converter', [mdl '/SW_ctrl'], 'Position', [1425 80 1440 100]);
add_block('fl_lib/Electrical/Electrical Elements/Electrical Reference', [mdl '/GND'], 'Position', [400 330 440 360]);
add_block('nesl_utility/Solver Configuration', [mdl '/Solver'], 'Position', [240 260 290 280]);
add_block('nesl_utility/PS-Simulink Converter', [mdl '/Vout_conv'], 'Position', [1055 195 1075 225]);
add_block('nesl_utility/PS-Simulink Converter', [mdl '/IL_conv'], 'Position', [645 110 665 130]);
add_block('nesl_utility/PS-Simulink Converter', [mdl '/Iout_conv'], 'Position', [920 -5 945 25]);
add_block('nesl_utility/Simulink-PS Converter', [mdl '/Gate_conv'], 'Position', [300 20 320 50]);

set_param([mdl '/Q_HS'], 'Orientation', 'down');
set_param([mdl '/D_FW'], 'Orientation', 'up');
set_param([mdl '/C_220uF'], 'Orientation', 'down');
set_param([mdl '/R_load1'], 'Orientation', 'down');
set_param([mdl '/R_load2'], 'Orientation', 'down');

% ---- 朝向重算后回填终值坐标（教训 L-25）----
% set Orientation 会触发 Simulink 重算块几何、顶掉 add_block 时给的坐标
% （v1 verify 实测：Q_HS 偏 20px、R_load2 偏 10px、其余 5px），因此必须
% "先朝向、后坐标"；终值取 v1 建模后回读的实测稳态几何并取整到 5 的倍数：
set_param([mdl '/Q_HS'],    'Position', [300 105 325 165]);  % down 后自然几何约 25x60（不压扁）
set_param([mdl '/D_FW'],    'Position', [400 220 440 250]);
set_param([mdl '/C_220uF'], 'Position', [615 210 675 260]);
set_param([mdl '/R_load1'], 'Position', [880 210 920 240]);
set_param([mdl '/R_load2'], 'Position', [1305 225 1345 245]);
set_param([mdl '/Solver'],  'Position', [240 260 290 280]);

% ---- 器件参数（与 v1 一致：块路径/参数名均为 R2025b 实测字面值，
%      另含 68 mΩ 电感 DCR 与 30 mΩ 输出采样电阻）----
set_param([mdl '/Vin_12V'], 'dc_voltage', '12');
set_param([mdl '/Q_HS'], 'port_option', 'ee.enum.controlport.ps', ...
    'Rds', '0.01', 'Vth', '2');
set_param([mdl '/D_FW'], 'Vf', '1e-6', 'Ron', '1e-3', 'Goff', '1e-8');
set_param([mdl '/L_10uH'], 'l', '10e-6', 'r', '0.068');
set_param([mdl '/C_220uF'], 'c', '220e-6', 'r', '0.01');
set_param([mdl '/R_shunt'], 'R', '0.03');
set_param([mdl '/R_load1'], 'R', num2str(cfg.R_load, 10));
set_param([mdl '/R_load2'], 'R', num2str(cfg.R_load, 10));

set_param([mdl '/SW_load'], 'R_closed', '1e-3', 'G_open', '1e-9', ...
    'Threshold', '0.5', 'initial_vT', '0');
set_param([mdl '/Step_load'], 'Time', num2str(cfg.StepTime, 10), ...
    'Before', '0', 'After', '1');

% ---- 物理域连线（主拓扑 11 条 + 对地 7 条，与 v1 相同拓扑）----
wire(mdl, 'Vin_12V/LConn1',   'Q_HS/RConn1');       % Vin+ → 漏极
wire(mdl, 'Q_HS/RConn2',      'L_10uH/LConn1');     % 源极 → 开关节点 → 电感
wire(mdl, 'Q_HS/RConn2',      'D_FW/RConn1');       % 开关节点 → 二极管阴极
wire(mdl, 'L_10uH/RConn1',    'IL_sen/LConn1');     % 电感 → 电流传感器
wire(mdl, 'IL_sen/RConn2',    'C_220uF/LConn1');    % 传感器 → 电容节点 A
wire(mdl, 'IL_sen/RConn2',    'R_shunt/LConn1');    % 节点 A → 采样电阻
wire(mdl, 'R_shunt/RConn1',   'Iout_sen/LConn1');   % 采样电阻 → 输出电流传感器
wire(mdl, 'Iout_sen/RConn2',  'R_load1/LConn1');    % 输出节点 B → 负载 1
wire(mdl, 'Iout_sen/RConn2',  'SW_load/RConn1');    % 节点 B → 负载开关
wire(mdl, 'SW_load/LConn2',   'R_load2/LConn1');    % 开关 → 负载 2
wire(mdl, 'Iout_sen/RConn2',  'Vout_sen/LConn1');   % 节点 B → 电压检测（开尔文）

wire(mdl, 'Vin_12V/RConn1',   'GND/LConn1');
wire(mdl, 'D_FW/LConn1',      'GND/LConn1');
wire(mdl, 'C_220uF/RConn1',   'GND/LConn1');
wire(mdl, 'R_load1/RConn1',   'GND/LConn1');
wire(mdl, 'R_load2/RConn1',   'GND/LConn1');
wire(mdl, 'Vout_sen/RConn2',  'GND/LConn1');
wire(mdl, 'Solver/RConn1',    'GND/LConn1');

% ---- 信号域接线（传感器输出、负载投切与门极驱动）----
wire(mdl, 'Vout_sen/RConn1',  'Vout_conv/LConn1');
wire(mdl, 'IL_sen/RConn1',    'IL_conv/LConn1');
wire(mdl, 'Iout_sen/RConn1',  'Iout_conv/LConn1');
wire(mdl, 'Step_load/1',      'SW_ctrl/1');
wire(mdl, 'SW_ctrl/RConn1',   'SW_load/LConn1');
wire(mdl, 'Gate_conv/RConn1', 'Q_HS/LConn1');
end

% ============================ 控制级 ============================
function buildController(mdl, cfg)
ctrl = [mdl '/Ctrl'];
add_block('built-in/Subsystem', ctrl, 'Position', [1250 -210 1320 -10]);
add_block('simulink/Ports & Subsystems/In1', [ctrl '/Vout'], 'Position', [20 40 50 60]);
add_block('simulink/Ports & Subsystems/In1', [ctrl '/Iout'], 'Position', [20 460 50 480]);
add_block('simulink/Ports & Subsystems/Out1', [ctrl '/Gate'], 'Position', [1120 250 1150 270]);
add_block('simulink/Ports & Subsystems/Out1', [ctrl '/Duty'], 'Position', [1120 140 1150 160]);
add_block('simulink/Ports & Subsystems/Out1', [ctrl '/Fault'], 'Position', [1120 350 1150 370]);
add_block('simulink/Ports & Subsystems/Out1', [ctrl '/VrefSoft'], 'Position', [1120 190 1150 210]);

% 掩码统一管理 Vref/f_sw/f_ctrl/Kp/Ki/Tss/I_oc/I_sc/Kp_ilim/Vin_nom
% （f_ctrl 为 v2 新增：PI 控制更新频率 20 kHz，口径"PI 初始 20 kHz"）
mask = Simulink.Mask.create(ctrl);
mask.Type = 'Buck closed-loop digital controller (v2)';
mask.Description = '20 kHz 控制更新、200 kHz PWM 中点采样：一拍延迟、占空比限幅、软启动、过流限幅与短路封锁';
prm = { ...
    'Vref',    num2str(cfg.Vref, 10),    '输出电压基准 Vref [V]'; ...
    'f_sw',    num2str(cfg.f_sw, 10),    '开关频率 f_sw [Hz]'; ...
    'f_ctrl',  num2str(cfg.f_ctrl, 10),  '控制更新频率 f_ctrl [Hz]'; ...
    'Kp',      num2str(cfg.Kp, 10),      '电压环比例增益 Kp'; ...
    'Ki',      num2str(cfg.Ki, 10),      '电压环积分增益 Ki [1/s]'; ...
    'Tss',     num2str(cfg.Tss, 10),     '软启动时间 Tss [s]'; ...
    'I_oc',    num2str(cfg.I_oc, 10),    '过流限幅阈值 I_oc [A]'; ...
    'I_sc',    num2str(cfg.I_sc, 10),    '短路封锁阈值 I_sc [A]'; ...
    'Kp_ilim', num2str(cfg.Kp_ilim, 10), '电流限幅支路增益 Kp_ilim [1/Ohm]'; ...
    'Vin_nom', num2str(cfg.Vin_nom, 10), '输入电压标称值 Vin_nom [V]'};
for k = 1:size(prm, 1)
    mask.addParameter('Type', 'edit', 'Name', prm{k, 1}, ...
        'Value', prm{k, 2}, 'Prompt', prm{k, 3});
end

% ---- 反馈滤波与 ADC（200 kHz PWM 中点 ZOH，对应 TIM1 硬件触发）----
tauV = 1 / (2 * pi * 1300);
tauI = 1 / (2 * pi * 16000);
add_block('simulink/Continuous/Transfer Fcn', [ctrl '/VoutFilt'], 'Position', [90 50 150 70]);
set_param([ctrl '/VoutFilt'], 'Numerator', '[1]', ...
    'Denominator', sprintf('[%.6g 1]', tauV));
add_block('simulink/Discrete/Zero-Order Hold', [ctrl '/VoutADC'], 'Position', [190 50 230 70]);
set_param([ctrl '/VoutADC'], 'SampleTime', '[1/f_sw 1/(2*f_sw)]');

add_block('simulink/Continuous/Transfer Fcn', [ctrl '/IoutFilt'], 'Position', [90 450 150 470]);
set_param([ctrl '/IoutFilt'], 'Numerator', '[1]', ...
    'Denominator', sprintf('[%.6g 1]', tauI));
add_block('simulink/Discrete/Zero-Order Hold', [ctrl '/IoutADC'], 'Position', [190 450 230 470]);
set_param([ctrl '/IoutADC'], 'SampleTime', '[1/f_sw 1/(2*f_sw)]');

% ---- 软启动（Tss = 10 ms，v2 口径）----
add_block('simulink/Sources/Ramp', [ctrl '/Ramp'], 'Position', [90 120 140 140]);
set_param([ctrl '/Ramp'], 'Slope', 'Vref/Tss', 'Start', '0', 'InitialOutput', '0');
add_block('simulink/Discontinuities/Saturation', [ctrl '/VrefSat'], 'Position', [190 120 230 140]);
set_param([ctrl '/VrefSat'], 'UpperLimit', 'Vref', 'LowerLimit', '0');

% ---- 电压 PI（控制更新 1/f_ctrl = 20 kHz，v2 口径）----
add_block('simulink/Math Operations/Sum', [ctrl '/SumErr'], 'Position', [300 55 330 85]);
set_param([ctrl '/SumErr'], 'IconShape', 'round', 'Inputs', '+-');
add_block('simulink/Discrete/Discrete PID Controller', [ctrl '/PI'], 'Position', [370 45 460 95]);
set_param([ctrl '/PI'], 'Controller', 'PI', 'Form', 'Parallel', ...
    'TimeDomain', 'Discrete', 'SampleTime', '1/f_ctrl', ...
    'IntegratorMethod', 'Forward Euler', ...
    'P', 'Kp', 'I', 'Ki', 'D', '0', 'UseKiTs', 'off', ...
    'LimitOutput', 'on', 'UpperSaturationLimit', '0.95', 'LowerSaturationLimit', '0', ...
    'AntiWindupMode', 'clamping', ...
    'LimitIntegrator', 'on', 'UpperIntegratorSaturationLimit', '0.95', ...
    'LowerIntegratorSaturationLimit', '0', 'InitialConditionForIntegrator', '0');

% ---- 电流限幅支路（前馈 Dff + Kp_ilim×(I_oc−Iout)，限幅后取 min）----
add_block('simulink/Math Operations/Gain', [ctrl '/Dff'], 'Position', [300 160 340 180]);
set_param([ctrl '/Dff'], 'Gain', '1/Vin_nom');
add_block('simulink/Sources/Constant', [ctrl '/C_Ioc'], 'Position', [300 240 340 260]);
set_param([ctrl '/C_Ioc'], 'Value', 'I_oc');
add_block('simulink/Math Operations/Sum', [ctrl '/SumIoc'], 'Position', [380 235 410 265]);
set_param([ctrl '/SumIoc'], 'IconShape', 'round', 'Inputs', '+-');
add_block('simulink/Math Operations/Gain', [ctrl '/KpIlim'], 'Position', [450 240 490 260]);
set_param([ctrl '/KpIlim'], 'Gain', 'Kp_ilim');
add_block('simulink/Math Operations/Sum', [ctrl '/SumDlim'], 'Position', [540 175 570 205]);
set_param([ctrl '/SumDlim'], 'IconShape', 'round', 'Inputs', '++');
add_block('simulink/Discontinuities/Saturation', [ctrl '/DlimSat'], 'Position', [610 170 650 190]);
set_param([ctrl '/DlimSat'], 'UpperLimit', '0.95', 'LowerLimit', '0');
add_block('simulink/Math Operations/MinMax', [ctrl '/MinDuty'], 'Position', [690 120 720 160]);
set_param([ctrl '/MinDuty'], 'Function', 'min', 'Inputs', '2');

% ---- 一拍延迟（1/f_ctrl = 20 kHz）+ 200 kHz 锯齿载波比较 → 门极 ----
add_block('simulink/Discrete/Unit Delay', [ctrl '/DutyDelay'], 'Position', [770 130 810 150]);
set_param([ctrl '/DutyDelay'], 'SampleTime', '1/f_ctrl', 'InitialCondition', '0');
add_block('simulink/Sources/Repeating Sequence', [ctrl '/Carrier'], 'Position', [770 205 810 225]);
set_param([ctrl '/Carrier'], 'rep_seq_t', '[0 1/f_sw]', 'rep_seq_y', '[0 1]');
add_block('simulink/Logic and Bit Operations/Relational Operator', [ctrl '/CmpPWM'], ...
    'Position', [850 195 880 215]);
set_param([ctrl '/CmpPWM'], 'Operator', '>');
add_block('simulink/Signal Attributes/Data Type Conversion', [ctrl '/PwmConv'], ...
    'Position', [900 195 940 215]);
set_param([ctrl '/PwmConv'], 'OutDataTypeStr', 'double');
% 门极幅值 12 V（> Vth=2 V，与 Vin 同量级的驱动电平）
add_block('simulink/Math Operations/Gain', [ctrl '/Gain12'], 'Position', [970 195 1010 215]);
set_param([ctrl '/Gain12'], 'Gain', '12');

% ---- 短路保护与门极封锁（门极 × (1−Fault)）----
add_block('simulink/Discontinuities/Relay', [ctrl '/FaultRelay'], 'Position', [850 370 900 410]);
set_param([ctrl '/FaultRelay'], 'OnSwitchValue', 'I_sc', 'OffSwitchValue', '0.5', ...
    'OnOutputValue', '1', 'OffOutputValue', '0');
add_block('simulink/Sources/Constant', [ctrl '/One'], 'Position', [900 300 940 320]);
set_param([ctrl '/One'], 'Value', '1');
add_block('simulink/Math Operations/Sum', [ctrl '/SumFault'], 'Position', [970 295 1000 325]);
set_param([ctrl '/SumFault'], 'IconShape', 'round', 'Inputs', '+-');
add_block('simulink/Math Operations/Product', [ctrl '/ProdGate'], 'Position', [1040 240 1080 280]);
set_param([ctrl '/ProdGate'], 'Inputs', '2');

% ---- 内部连线 ----
wire(ctrl, 'Vout/1',       'VoutFilt/1');
wire(ctrl, 'VoutFilt/1',   'VoutADC/1');
wire(ctrl, 'Iout/1',       'IoutFilt/1');
wire(ctrl, 'IoutFilt/1',   'IoutADC/1');

wire(ctrl, 'Ramp/1',       'VrefSat/1');
wire(ctrl, 'VrefSat/1',    'SumErr/1');
wire(ctrl, 'VoutADC/1',    'SumErr/2');
wire(ctrl, 'SumErr/1',     'PI/1');

wire(ctrl, 'VoutADC/1',    'Dff/1');
wire(ctrl, 'C_Ioc/1',      'SumIoc/1');
wire(ctrl, 'IoutADC/1',    'SumIoc/2');
wire(ctrl, 'SumIoc/1',     'KpIlim/1');
wire(ctrl, 'Dff/1',        'SumDlim/1');
wire(ctrl, 'KpIlim/1',     'SumDlim/2');
wire(ctrl, 'SumDlim/1',    'DlimSat/1');

wire(ctrl, 'PI/1',         'MinDuty/1');
wire(ctrl, 'DlimSat/1',    'MinDuty/2');
wire(ctrl, 'MinDuty/1',    'DutyDelay/1');
wire(ctrl, 'DutyDelay/1',  'CmpPWM/1');
wire(ctrl, 'Carrier/1',    'CmpPWM/2');
wire(ctrl, 'CmpPWM/1',     'PwmConv/1');
wire(ctrl, 'PwmConv/1',    'Gain12/1');
wire(ctrl, 'Gain12/1',     'ProdGate/1');

wire(ctrl, 'IoutADC/1',    'FaultRelay/1');
wire(ctrl, 'One/1',        'SumFault/1');
wire(ctrl, 'FaultRelay/1', 'SumFault/2');
wire(ctrl, 'SumFault/1',   'ProdGate/2');

wire(ctrl, 'ProdGate/1',   'Gate/1');
wire(ctrl, 'DutyDelay/1',  'Duty/1');
wire(ctrl, 'FaultRelay/1', 'Fault/1');
wire(ctrl, 'VrefSat/1',    'VrefSoft/1');

% ---- 顶层：Ctrl 接口（记录块在 buildRecorders 中接线）----
wire(mdl, 'Vout_conv/1', 'Ctrl/1');
wire(mdl, 'Iout_conv/1', 'Ctrl/2');
wire(mdl, 'Ctrl/1',      'Gate_conv/1');
end

% ============================ 记录 ============================
function buildRecorders(mdl)
tw = { ...
    'TW_Vout',  'Vout_ts', [1170 200 1245 220],   'Vout_conv/1'; ...
    'TW_IL',    'IL_ts',   [675 110 755 130],     'IL_conv/1'; ...
    'TW_Iout',  'Iout_ts', [990 -5 1070 25],      'Iout_conv/1'; ...
    'TW_Duty',  'Duty_ts', [1485 -145 1560 -125], 'Ctrl/2'; ...
    'TW_PWM',   'PWM_ts',  [1490 -205 1565 -185], 'Ctrl/1'; ...
    'TW_Fault', 'Fault_ts',[1485 -95 1560 -75],   'Ctrl/3'; ...
    'TW_Vref',  'Vref_ts', [1485 -45 1560 -25],   'Ctrl/4'};
for k = 1:size(tw, 1)
    add_block('simulink/Sinks/To Workspace', [mdl '/' tw{k, 1}], 'Position', tw{k, 3});
    set_param([mdl '/' tw{k, 1}], 'VariableName', tw{k, 2}, ...
        'SaveFormat', 'Timeseries', 'MaxDataPoints', 'inf');
    wire(mdl, tw{k, 4}, [tw{k, 1} '/1']);
end
end

% ============================ 模型配置 ============================
function configureModel(mdl)
% ode23tb 变步长（Simscape 刚性网络）；MaxStep = Tsw/20（200 kHz → 2.5e-7）；
% StopTime = 20e-3：0～10 ms 软启动（6 ms 负载阶跃）+ 10～20 ms 稳态观察窗。
set_param(mdl, ...
    'Solver', 'ode23tb', ...
    'RelTol', '1e-3', ...
    'MaxStep', '2.5e-7', ...
    'StopTime', '20e-3', ...
    'ReturnWorkspaceOutputs', 'on', ...
    'SaveTime', 'on', ...
    'StartTime', '0');
end

% ============================ 局部工具 ============================
function wire(parent, src, dst)
% Simscape 端口名写错时报"点输入只能创建符合相应物理建模域的连接规则"，
% 这里带上端口上下文，便于快速定位是哪根线。
try
    add_line(parent, src, dst, 'autorouting', 'on');
catch err
    error('连线失败: %s -> %s\n原始报错: %s', src, dst, err.message);
end
end