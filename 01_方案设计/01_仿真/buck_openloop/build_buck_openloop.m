projDir = 'C:\Users\11236\Desktop\2026-2027学年\通信原理\buck_openloop';
if ~isfolder(projDir), mkdir(projDir); end
mdl = 'buck_openloop';
if bdIsLoaded(mdl), close_system(mdl,0); end
new_system(mdl);
load_system('ee_lib'); load_system('nesl_utility');

add_block('ee_lib/Sources/Voltage Source',[mdl '/VS'],'Position',[60 200 100 240]);
add_block('ee_lib/Semiconductors & Converters/MOSFET (Ideal, Switching)',[mdl '/M'],'Position',[200 150 250 215]);
add_block('ee_lib/Semiconductors & Converters/Diode',[mdl '/D'],'Position',[200 300 250 340]);
add_block('ee_lib/Passive/Inductor',[mdl '/L'],'Position',[330 180 380 220]);
add_block('ee_lib/Passive/Capacitor',[mdl '/C'],'Position',[450 260 495 300]);
add_block('ee_lib/Passive/Resistor',[mdl '/R'],'Position',[450 350 495 390]);
add_block('ee_lib/Sensors & Transducers/Voltage Sensor',[mdl '/Vsen'],'Position',[560 200 600 270]);
add_block('ee_lib/Connectors & References/Electrical Reference',[mdl '/GND'],'Position',[300 460 340 490]);
add_block('nesl_utility/Solver Configuration',[mdl '/SC'],'Position',[400 460 440 490]);
add_block('nesl_utility/PS-Simulink Converter',[mdl '/PSC'],'Position',[660 220 700 250]);
add_block('simulink/Sinks/To Workspace',[mdl '/Vout'],'Position',[760 220 810 250]);
add_block('simulink/Sources/Pulse Generator',[mdl '/PWM'],'Position',[40 70 100 110]);
add_block('nesl_utility/Simulink-PS Converter',[mdl '/SPC'],'Position',[140 70 200 110]);

set_param([mdl '/VS'],'dc_voltage','12');
set_param([mdl '/M'],'Rds','0.01','Vth','2');
set_param([mdl '/L'],'l','100e-6','r','0.02');
set_param([mdl '/C'],'c','30e-6');
set_param([mdl '/R'],'R','2.5');
set_param([mdl '/PWM'],'PulseType','Time based','Amplitude','5','Period','20e-6','PulseWidth','41.67','PhaseDelay','0');
set_param([mdl '/Vout'],'VariableName','vout','SaveFormat','Array','MaxDataPoints','inf');

add_line(mdl,'VS/LConn1','M/RConn1','autorouting','on');
add_line(mdl,'VS/RConn1','GND/LConn1','autorouting','on');
add_line(mdl,'M/RConn2','D/RConn1','autorouting','on');
add_line(mdl,'GND/LConn1','D/LConn1','autorouting','on');
add_line(mdl,'M/RConn2','L/LConn1','autorouting','on');
add_line(mdl,'L/RConn1','C/LConn1','autorouting','on');
add_line(mdl,'L/RConn1','R/LConn1','autorouting','on');
add_line(mdl,'L/RConn1','Vsen/LConn1','autorouting','on');
add_line(mdl,'C/RConn1','GND/LConn1','autorouting','on');
add_line(mdl,'R/RConn1','GND/LConn1','autorouting','on');
add_line(mdl,'Vsen/RConn2','GND/LConn1','autorouting','on');
add_line(mdl,'Vsen/RConn1','PSC/LConn1','autorouting','on');
add_line(mdl,'PSC/1','Vout/1','autorouting','on');
add_line(mdl,'SC/RConn1','GND/LConn1','autorouting','on');
add_line(mdl,'PWM/1','SPC/1','autorouting','on');
add_line(mdl,'SPC/RConn1','M/LConn1','autorouting','on');

set_param(mdl,'StopTime','5e-3','Solver','ode23tb','RelTol','1e-3','MaxStep','1e-6', ...
          'ReturnWorkspaceOutputs','on','SaveTime','on');
save_system(mdl, fullfile(projDir,[mdl '.slx']));
out = sim(mdl);
t = out.tout; v = out.vout;
mask1 = t >= t(end)-1e-3;
mask2 = t >= t(end)-1e-4;
m = mean(v(mask1)); pp = max(v(mask2))-min(v(mask2));
fprintf('\n==== 实测结果 ====\n');
fprintf('Vout 平均(最后1ms) = %.4f V\n', m);
fprintf('纹波峰峰(最后100us) = %.4f V\n', pp);
fprintf('理论: Vout=5.0000 V, 纹波=%.4f V, 电感纹波=0.6 A\n', 0.6/(8*50e3*30e-6));
fprintf('数据点数 = %d, 仿真步数 = %d\n', numel(t), numel(t));

T = table(t, v, 'VariableNames', {'t_s','Vout_V'});
writetable(T, fullfile(projDir,'buck_vout.csv'));

fig = figure('Visible','off','Color','w','Position',[100 100 900 650]);
subplot(2,1,1);
plot(t*1e3, v, 'b', 'LineWidth', 1.2); grid on;
xlabel('t (ms)'); ylabel('V_{out} (V)'); title('Buck 开环启动全过程');
ylim([0 6.2]);
subplot(2,1,2);
plot(t(mask2)*1e3, v(mask2), 'b', 'LineWidth', 1.2); grid on;
xlabel('t (ms)'); ylabel('V_{out} (V)'); title('稳态末 0.1 ms（5 个开关周期）');
exportgraphics(fig, fullfile(projDir,'buck_vout_wave.png'), 'Resolution', 200);
close(fig);
fprintf('已保存: %s\n', fullfile(projDir,'buck_vout_wave.png'));
