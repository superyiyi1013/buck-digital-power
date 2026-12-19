scriptDir = fileparts(mfilename('fullpath'));
outDir = fileparts(scriptDir);
v3Dir = fileparts(outDir);
origPath = fullfile(v3Dir, 'buck_closedloop_v3.slx');
fixPath = fullfile(v3Dir, 'buck_closedloop_v3_simfix.slx');
logDir = fullfile(outDir, 'logs');
if ~isfolder(logDir), mkdir(logDir); end

logFile = fullfile(logDir, ['make_simfix_' datestr(now, 'yyyymmdd_HHMMSS') '.log']);
diary(logFile);
diary on;
fprintf('=== v3_make_simfix start %s ===\n', datestr(now, 31));
if ~isfile(origPath)
    error('ORIG_NOT_FOUND %s', origPath);
end
fprintf('ORIG=%s\n', origPath);
fprintf('FIX=%s\n', fixPath);

bdclose('all');
load_system(origPath);
[~, origMdl] = fileparts(origPath);
fprintf('LOADED_ORIG=%s\n', origMdl);

if isfile(fixPath)
    fprintf('FIX_EXISTS_REUSE %s\n', fixPath);
    close_system(origMdl, 0);
else
    try
        save_system(origMdl, fixPath);
        fprintf('COPY_SAVED %s\n', fixPath);
    catch err
        close_system(origMdl, 0);
        fprintf('COPY_FAIL %s\n', err.message);
        error('COPY_FAILED');
    end
    close_system(origMdl, 0);
end

load_system(fixPath);
[~, fixMdl] = fileparts(fixPath);
fprintf('LOADED_FIX=%s\n', fixMdl);
ctrl = [fixMdl '/Ctrl'];

if getSimulinkBlockHandle([ctrl '/DelayL']) > 0 && ...
        getSimulinkBlockHandle([ctrl '/NOT1_D']) < 0
    ph = get_param([ctrl '/DelayL'], 'PortHandles');
    h = get_param(ph.Inport(1), 'Line');
    if h > 0
        delete_line(h);
    end
    ph = get_param([ctrl '/SwitchL'], 'PortHandles');
    h = get_param(ph.Inport(2), 'Line');
    if h > 0
        delete_line(h);
    end

    add_block('simulink/Signal Attributes/Data Type Conversion', ...
        [ctrl '/NOT1_D'], 'Position', [1190 250 1210 270]);
    set_param([ctrl '/NOT1_D'], 'OutDataTypeStr', 'double');
    add_line(ctrl, 'NOT1/1', 'NOT1_D/1', 'autorouting', 'on');
    add_line(ctrl, 'NOT1_D/1', 'DelayL/1', 'autorouting', 'on');
    add_line(ctrl, 'NOT1_D/1', 'SwitchL/2', 'autorouting', 'on');
    save_system(fixMdl);
    fprintf('FIX_APPLIED NOT1 -> NOT1_D(double) -> DelayL/SwitchL\n');
else
    fprintf('FIX_ALREADY_PRESENT\n');
end

if getSimulinkBlockHandle([ctrl '/DetectRise_D']) < 0
    ph = get_param([ctrl '/RetryCnt_sum'], 'PortHandles');
    h = get_param(ph.Inport(1), 'Line');
    if h > 0
        delete_line(h);
    end
    add_block('simulink/Signal Attributes/Data Type Conversion', ...
        [ctrl '/DetectRise_D'], 'Position', [615 520 635 540]);
    set_param([ctrl '/DetectRise_D'], 'OutDataTypeStr', 'double');
    add_line(ctrl, 'DetectRise/1', 'DetectRise_D/1', 'autorouting', 'on');
    add_line(ctrl, 'DetectRise_D/1', 'RetryCnt_sum/1', 'autorouting', 'on');
    fprintf('FIX_APPLIED DetectRise -> DetectRise_D(double) -> RetryCnt_sum\n');
end
set_param([ctrl '/RetryCnt_sum'], 'OutDataTypeStr', 'double');
fprintf('FIX_APPLIED RetryCnt_sum -> double, RetryCnt_z inherits\n');

if getSimulinkBlockHandle([ctrl '/LimitReset_D']) < 0
    ph = get_param([ctrl '/PI'], 'PortHandles');
    h = get_param(ph.Inport(2), 'Line');
    if h > 0
        delete_line(h);
    end
    add_block('simulink/Signal Attributes/Data Type Conversion', ...
        [ctrl '/LimitReset_D'], 'Position', [790 45 810 65]);
    set_param([ctrl '/LimitReset_D'], 'OutDataTypeStr', 'boolean');
    add_line(ctrl, 'LimitReset/1', 'LimitReset_D/1', 'autorouting', 'on');
    add_line(ctrl, 'LimitReset_D/1', 'PI/2', 'autorouting', 'on');
    fprintf('FIX_APPLIED LimitReset -> LimitReset_D(boolean) -> PI reset\n');
end
if getSimulinkBlockHandle([ctrl '/ORFault_z']) < 0
    if getSimulinkBlockHandle([ctrl '/DetectRise']) > 0
        ph = get_param([ctrl '/DetectRise'], 'PortHandles');
        h = get_param(ph.Inport(1), 'Line');
        if h > 0
            delete_line(h);
        end
        h = get_param(ph.Outport(1), 'Line');
        if h > 0
            delete_line(h);
        end
        delete_block([ctrl '/DetectRise']);
    end

    add_block('simulink/Discrete/Unit Delay', [ctrl '/ORFault_z'], ...
        'Position', [545 470 575 490]);
    set_param([ctrl '/ORFault_z'], 'SampleTime', '1/f_ctrl', ...
        'InitialCondition', '0');
    add_block('simulink/Logic and Bit Operations/Relational Operator', ...
        [ctrl '/EdgeCmp'], 'Position', [585 520 605 540]);
    set_param([ctrl '/EdgeCmp'], 'Operator', '>');
    add_block('simulink/Discrete/Unit Delay', [ctrl '/Edge_z'], ...
        'Position', [620 470 650 490]);
    set_param([ctrl '/Edge_z'], 'SampleTime', '1/f_ctrl', ...
        'InitialCondition', '0');

    add_line(ctrl, 'ORFault/1', 'ORFault_z/1', 'autorouting', 'on');
    add_line(ctrl, 'ORFault/1', 'EdgeCmp/1', 'autorouting', 'on');
    add_line(ctrl, 'ORFault_z/1', 'EdgeCmp/2', 'autorouting', 'on');
    add_line(ctrl, 'EdgeCmp/1', 'Edge_z/1', 'autorouting', 'on');
    add_line(ctrl, 'Edge_z/1', 'DetectRise_D/1', 'autorouting', 'on');
    set_param([ctrl '/RetryCnt_sum'], 'SampleTime', '1/f_ctrl');
    fprintf('FIX_APPLIED sampled edge detector: ORFault_z/EdgeCmp/Edge_z at 1/f_ctrl\n');
end

if getSimulinkBlockHandle([ctrl '/ResetDelay']) < 0
    ph = get_param([ctrl '/PI'], 'PortHandles');
    h = get_param(ph.Inport(2), 'Line');
    if h > 0
        delete_line(h);
    end
    add_block('simulink/Discrete/Unit Delay', [ctrl '/ResetDelay'], ...
        'Position', [815 45 835 65]);
    set_param([ctrl '/ResetDelay'], 'SampleTime', '1/f_ctrl', ...
        'InitialCondition', '0');
    add_line(ctrl, 'LimitReset_D/1', 'ResetDelay/1', 'autorouting', 'on');
    add_line(ctrl, 'ResetDelay/1', 'PI/2', 'autorouting', 'on');
    fprintf('FIX_APPLIED LimitReset_D -> ResetDelay(1/f_ctrl) -> PI reset\n');
end

if getSimulinkBlockHandle([ctrl '/CmpLon']) < 0
    old = {'DelayH','SwitchH','NOT1','NOT1_D','DelayL','SwitchL','Zero'};
    for k = 1:numel(old)
        b = [ctrl '/' old{k}];
        if getSimulinkBlockHandle(b) > 0
            ph = get_param(b, 'PortHandles');
            for p = 1:numel(ph.Inport)
                h = get_param(ph.Inport(p), 'Line');
                if h > 0
                    try
                        delete_line(h);
                    catch
                    end
                end
            end
            for p = 1:numel(ph.Outport)
                h = get_param(ph.Outport(p), 'Line');
                if h > 0
                    try
                        delete_line(h);
                    catch
                    end
                end
            end
            try
                delete_block(b);
            catch
            end
        end
    end

    add_block('simulink/Sources/Constant', [ctrl '/DffDead'], ...
        'Position', [995 255 1015 275]);
    set_param([ctrl '/DffDead'], 'Value', 't_dead*f_sw');
    add_block('simulink/Math Operations/Sum', [ctrl '/SumLon'], ...
        'Position', [1035 255 1055 275]);
    set_param([ctrl '/SumLon'], 'IconShape', 'round', 'Inputs', '++');
    add_block('simulink/Logic and Bit Operations/Relational Operator', ...
        [ctrl '/CmpLon'], 'Position', [1075 255 1105 275]);
    set_param([ctrl '/CmpLon'], 'Operator', '<');
    add_block('simulink/Sources/Constant', [ctrl '/ConstLoff'], ...
        'Position', [1035 305 1055 325]);
    set_param([ctrl '/ConstLoff'], 'Value', '1 - t_dead*f_sw');
    add_block('simulink/Logic and Bit Operations/Relational Operator', ...
        [ctrl '/CmpLoff'], 'Position', [1075 305 1105 325]);
    set_param([ctrl '/CmpLoff'], 'Operator', '<');
    add_block('simulink/Logic and Bit Operations/Logical Operator', ...
        [ctrl '/ANDL'], 'Position', [1125 280 1145 300]);
    set_param([ctrl '/ANDL'], 'Operator', 'AND', 'Inputs', '2');
    add_block('simulink/Signal Attributes/Data Type Conversion', ...
        [ctrl '/Lconv'], 'Position', [1165 280 1185 300]);
    set_param([ctrl '/Lconv'], 'OutDataTypeStr', 'double');

    add_line(ctrl, 'DutyDelay/1', 'SumLon/1', 'autorouting', 'on');
    add_line(ctrl, 'DffDead/1', 'SumLon/2', 'autorouting', 'on');
    add_line(ctrl, 'SumLon/1', 'CmpLon/1', 'autorouting', 'on');
    add_line(ctrl, 'Carrier/1', 'CmpLon/2', 'autorouting', 'on');
    add_line(ctrl, 'Carrier/1', 'CmpLoff/1', 'autorouting', 'on');
    add_line(ctrl, 'ConstLoff/1', 'CmpLoff/2', 'autorouting', 'on');
    add_line(ctrl, 'CmpLon/1', 'ANDL/1', 'autorouting', 'on');
    add_line(ctrl, 'CmpLoff/1', 'ANDL/2', 'autorouting', 'on');
    add_line(ctrl, 'ANDL/1', 'Lconv/1', 'autorouting', 'on');
    add_line(ctrl, 'Lconv/1', 'Gain10L/1', 'autorouting', 'on');
    add_line(ctrl, 'PwmConv/1', 'Gain10H/1', 'autorouting', 'on');
    fprintf('FIX_APPLIED carrier-based low-side dead time: H=Carrier<D, L=(Carrier>D+td*fs)&(Carrier<1-td*fs)\n');
end

if getSimulinkBlockHandle([ctrl '/CmpLon']) > 0
    set_param([ctrl '/CmpLon'], 'Operator', '<');
    fprintf('FIX_CORRECT CmpLon operator < (SumLon < Carrier)\n');
end

save_system(fixMdl);
fprintf('FIX_SAVED %s\n', fixPath);

set_param(fixMdl, 'StopTime', '1e-3');
names = {'Vout_ts','IL_ts','Iout_ts','Duty_ts','Fault_ts', ...
    'Vref_ts','PWM_H_ts','PWM_L_ts'};
out = sim(fixMdl, 'ReturnWorkspaceOutputs', 'on');
for k = 1:numel(names)
    try
        ts = out.get(names{k});
        ok = ~isempty(ts);
    catch
        ok = false;
    end
    if ~ok
        error('SMOKE_MISSING %s', names{k});
    end
end
fprintf('SMOKE_OK\n');
close_system(fixMdl, 0);
fprintf('=== v3_make_simfix end %s ===\n', datestr(now, 31));
diary off;