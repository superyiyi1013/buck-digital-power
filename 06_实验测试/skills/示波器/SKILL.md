---
name: rigol-ds1104z-visa
description: 通过 USB VISA（visa32.dll）和 SCPI 读取 RIGOL DS1104Z Plus 示波器的设置、测量值、波形 CSV 和 BMP 截图。适用于需要用此电脑上的 Python 直接抓取示波器数据或截图的场景；不依赖任何项目文件或第三方 Python 库。
---

# RIGOL DS1104Z Plus 示波器读取

## 本机环境

- Windows Python：`py -3`（`C:\Users\11236\AppData\Local\Python\pythoncore-3.14-64\python.exe`，3.14.4）。
- 只用 Python 标准库：`ctypes`、`os`、`csv`、`math`；无需 `pip` 安装任何库。
- VISA：`C:\Windows\System32\visa32.dll`（系统已安装）。
- 示波器 VISA 资源：`USB0::0x1AB1::0x04CE::DS1ZC234706278::INSTR`
- 设备：RIGOL DS1104Z Plus，序列号 `DS1ZC234706278`，固件 `00.04.05.SP2`。
- 先发 `*IDN?` 确认连接；未接 USB 或设备被拔出时 `viOpen` 会失败。

## 快速抓取

本目录的 `scope_capture.py` 完成：读取设置、读取当前测量值、保存波形 CSV、保存屏幕 BMP。

```powershell
py -3 <SKILL目录>\scope_capture.py --outdir <输出目录> --prefix <文件名前缀>
```

常用选项：

```powershell
# 先设置屏幕底部显示的测量项（最多 5 个），再抓取
py -3 <SKILL目录>\scope_capture.py --outdir <输出目录> --prefix <前缀> --set-measure VPP,VMAX,VMIN,FREQ,VRMS

# 只看设置和测量值，不保存文件
py -3 <SKILL目录>\scope_capture.py --info-only
```

输出文件：

- `<prefix>_waveform.csv`：1200 个点，列为 `index,time_s,voltage_V,raw_byte`
- `<prefix>_screenshot.bmp`：800×480 BMP（约 1,152,054 字节）

## SCPI 命令

### 查询设置

```text
*IDN?
:TRIG:STAT?
:CHAN1:DISP? / :CHAN1:COUP? / :CHAN1:BWL? / :CHAN1:PROB?
:CHAN1:SCAL? / :CHAN1:OFFS?
:TIM:MAIN:SCAL? / :TIM:MAIN:OFFS?
:ACQ:TYPE? / :ACQ:SRAT?
:TRIG:MODE? / :TRIG:EDGE:SOUR? / :TRIG:EDGE:SLOPE? / :TRIG:EDGE:LEV?
```

### 查询测量值

```text
:MEAS:ITEM? VPP,CHAN1
:MEAS:ITEM? VMAX,CHAN1
:MEAS:ITEM? VMIN,CHAN1
:MEAS:ITEM? VAVG,CHAN1
:MEAS:ITEM? VRMS,CHAN1
:MEAS:ITEM? FREQ,CHAN1
:MEAS:ITEM? PER,CHAN1
:MEAS:ITEM? RTIME,CHAN1
:MEAS:ITEM? FTIME,CHAN1
```

`9.9E37` 表示该项当前无有效测量。支持的项名包括 `VPP/VMAX/VMIN/VAVG/VRMS/FREQ/PER/RTIME/FTIME` 等。

### 设置屏幕显示测量项（最多 5 项）

```text
:MEAS:CLEar
:MEAS:ITEM VPP,CHAN1
:MEAS:ITEM VMAX,CHAN1
:MEAS:ITEM VMIN,CHAN1
:MEAS:ITEM FREQ,CHAN1
:MEAS:ITEM VRMS,CHAN1
```

- 清空后逐项添加，每条之间等待约 0.2~0.5 s，再截屏确认底部确实显示了需要的项。
- 常见别名：`RMS`→`VRMS`，`RISE`→`RTIME`，`FALL`→`FTIME`。
- 如果屏幕出现“测量项已存在”提示，先发 `:MEAS:CLEar`，重新添加单项后再截图。

### 读取波形

```text
:WAV:SOUR CHAN1
:WAV:MODE NORM
:WAV:FORM BYTE
:WAV:PRE?
:WAV:DATA?
```

`:WAV:PRE?` 返回 10 个字段（逗号分隔）：

```text
格式, 类型, 点数, 计数, xincrement, xorigin, xreference, yincrement, yorigin, yreference
```

换算公式：

```text
voltage = (raw_byte - yorigin - yreference) * yincrement
time    = xorigin + index * xincrement
```

`:WAV:DATA?` 是 IEEE 488.2 二进制块：`#9<9位长度><数据字节>`。VISA 需要分批读取直到总字节数达到 `2 + 9 + 长度`，再剥掉头部。

### 截取屏幕 BMP

```text
:DISP:DATA?
```

返回 IEEE 488.2 块 `#9<9位长度>BM...`，剥掉头部后是完整 BMP 文件（800×480，约 1.15 MB），直接写入 `.bmp` 即可。需要查看图片时可用 PowerShell `System.Drawing` 转成 PNG。

## 注意事项

- VISA 读取属性 `VI_ATTR_TMO_VALUE`（数值 `1073676312`）建议设为 10000 ms，避免二进制块读取超时。
- 截图前先确认屏幕停在了需要的波形上，且需要的测量值已显示；不要擅自发送 `:AUTOSET`、`:RST` 或改时基/通道档位，除非用户要求。
- 1X 探头、DC 耦合且垂直档位较大时，0 V 附近常有几十 mV 的零点残余/量化误差（例如 0.78 V/div 时每码 31.2 mV，显示 62.4 mV 即 2 个码），不是真实输出；计算幅值用 `Vpp` 或 `Max-Min`。
- 屏幕显示的测量值由示波器内部计算；可用 CSV 重新计算 `Vpp/Max/Min/RMS/频率` 进行交叉核对。
