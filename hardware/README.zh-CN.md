[English](README.md) | 简体中文

# <a id="audio-buddy--hardware"></a>Audio Buddy — 硬件

STM32 音频练习播放器的参考硬件（rev 0.3，MCU 为 **STM32F429VIT6**），采用
**FSC-BT1036C 纯蓝牙模块**（无 Wi-Fi；取代硬件 1.x 中的 ESP32）。模块详情：[`docs/bt_module.md`](../docs/bt_module.zh-CN.md)。
数据手册：[`docs/datasheets/`](../docs/datasheets/README.zh-CN.md)。
[`pinout.csv`](pinout.csv) 中的引脚表是**唯一可信来源**。固件（`firmware/stm32/.../board.h`）、网表以及所有图纸都以它为准。

> **状态：参考设计，尚不能投板生产。**
> 此处的原理图图纸、网表和布局构成一份完整的*参考设计*。它们**尚未**在 KiCad 中录入为原理图，未经过 ERC/DRC，
> 也未布线。在订购电路板之前，电子工程师必须：
> 1. 根据 `netlist.csv` 和 `drawings/schematic_*.svg` 在 KiCad 中录入原理图，
> 2. 对照最新的数据手册检查每一个引脚编号（尤其是 WM8960、AP7361C、USB-C
>    插座、OLED 引脚排列，以及 FSC-BT1036C 的封装和天线端；见“需要核实的事项”），
> 3. 完成 PCB 布线并运行 DRC，
> 4. 评审结果。
>
> `kicad/` 中的 KiCad 工程只包含板框、2 层叠层结构、GND 铺铜、安装孔、网络类、天线禁布区和布局说明，
> 为上述原理图录入做好了准备。

## <a id="files"></a>文件

| 路径 | 说明 |
|---|---|
| `pinout.csv` | STM32 引脚 → 功能 → 网络 → 去向。唯一可信来源。 |
| `netlist.csv` | 每个网络及其上的每个元件引脚（`REF.PIN`）。用于录入原理图和检查布局。 |
| `bom.csv` | 物料清单。料号仅为**示例**：购买前请确认库存并查阅数据手册。 |
| `drawings/block_diagram.svg` | 系统框图。 |
| `drawings/schematic_mcu.svg` | 第 1 页：STM32F429、晶振、复位/启动、SWD、调试 UART、去耦。 |
| `drawings/schematic_audio.svg` | 第 2 页：WM8960 编解码器、TRRS 耳机插座、耳机按键检测、扬声器、板载麦克风。 |
| `drawings/schematic_power.svg` | 第 3 页：USB-C（充电 + U盘数据）、USB ESD 与线缆检测、MCP73831 充电器、锂聚合物电池、电源开关、3.3 V LDO、电池电压检测。 |
| `drawings/schematic_usb_host.svg` | 第 5 页（rev 0.2）：用于键盘/鼠标的 USB-C 双角色：TUSB320 CC 控制器、TPS61023 5 V 升压、STMPS2141 5 V 开关、充电器使能（Q2/Q3）。 |
| `drawings/schematic_bt_ui.svg` | 第 4 页：FSC-BT1036C 蓝牙模块、microSD、OLED、按键、编码器、振动电机、RGB LED。 |
| `drawings/pcb_top_placement.svg` | 板上布局，比例 10 px/mm，双面、禁布区、安装孔。 |
| `drawings/pcb_stackup.svg` | 2 层叠层结构及各层承载的内容。 |
| `drawings/product_concept.svg` | 产品概念草图，正视图和侧视图。 |
| `drawings/enclosure_sketch.svg` | 带尺寸的外壳图。 |
| `kicad/AudioBuddy.kicad_pro/.kicad_pcb/.kicad_sch` | KiCad 8 起步工程（见上文状态说明）。 |
| `tools/gen_drawings.py` | 重新生成所有 SVG（`py hardware/tools/gen_drawings.py`）。仅用标准库；可离线运行。 |
| `altium/` | **Altium Designer 15** 资料包：Protel 网表、板框 DXF、封装清单、网络类、BOM、引脚映射和分步指南（[`altium/README.md`](altium/README.zh-CN.md)）。 |
| `tools/gen_altium.py` | 根据 CSV 重新生成 `altium/`（`py hardware/tools/gen_altium.py`）。仅用标准库；可离线运行；可安全地重复运行。 |
| `tools/gen_kicad.py` | 生成了**初始**的 KiCad 文件（2.0 版用 `--force` 重新生成过）。开始在 KiCad 中编辑后**不要**再运行它：它会覆盖这些文件。 |

## <a id="system-summary"></a>系统概要

| 模块 | 器件 | 与 STM32 的接口 |
|---|---|---|
| MCU | **STM32F429VIT6**，LQFP100，带 FPU 的 Cortex-M4F（运行于 168 MHz，见 [architecture.md](../docs/architecture.zh-CN.md#two-chips)），2 MB 闪存，256 KB RAM（192 KB SRAM + 64 KB CCM）。Rev 0.2 使用 STM32F407VGT6；封装和引脚相同，见下文“Revision 0.3” | — |
| 有线音频 | WM8960 编解码器、3.5 mm TRRS（CTIA）耳机插座、1 W 扬声器、板载模拟 MEMS 麦克风 | I2S2 全双工 + I2C1（0x1A） |
| 蓝牙 | **Feasycom FSC-BT1036C**，蓝牙 5.2，**无 Wi-Fi**（经典蓝牙 A2DP 源、HFP AG、AVRCP 目标、BLE 透传服务） | USART2 115200 bd AT 命令，带 RTS/CTS + I2S3 全双工（模块为从机，48 kHz）+ RESET |
| 存储 | microSD（按压弹出式，带卡检测） | SPI1 @ 21 MHz |
| 显示 | 1.3" 128×64 SSD1306/SH1106 OLED 模块 | I2C1（0x3C） |
| 输入 | 6 个轻触按键 + 带按压的 EC11 旋转编码器 | GPIO + TIM4 编码器模式 |
| 触觉反馈 | 10 mm 纽扣式 ERM 电机、AO3400 低边开关、1N5819 续流二极管 | TIM3_CH4 PWM |
| 电源 | 1000 mAh 锂聚合物电池（内置保护板 PCM）、MCP73831 500 mA 充电器、USB-C、AP7361C-33 1 A LDO | ADC（VBAT/2）、CHG_STAT |
| U盘 | USB-C D+/D- 经 USBLC6-2SC6 ESD（U9）接到 STM32 自带的全速 USB；33k/82k VBUS 分压（R35/R36）用于线缆检测。电脑会把 microSD 卡识别为 U盘。设计与资料来源：[`docs/usb_drive.md`](../docs/usb_drive.zh-CN.md#10-hardware)；接线图：[`docs/images/usb_wiring.svg`](../docs/images/usb_wiring.svg)。 | OTG_FS PA11/PA12，线缆检测 PA8 |
| USB 键盘/鼠标（rev 0.2） | 同一个 USB-C 口作为**主机**：用 TUSB320（U10）双角色 CC 控制器取代 R6/R7，TPS61023（U11）电池 → 5 V 升压，STMPS2141（U12）0.5 A 开关接到 VBUS，主机模式下由 Q2/Q3 关闭充电器。设计、安全规则和资料来源：[`docs/usb_keyboard.md`](../docs/usb_keyboard.zh-CN.md#3-hardware-and-safety)。 | I2C1（0x60），PD1–PD7 |

电流预算（3.3 V 电源轨）：STM32 约 60 mA（STM32F429 数据手册 DS9405
table 24, p. 102，168 MHz 时：所有外设关闭典型值 41 mA，全部开启 89 mA；
rev 0.2 的 STM32F407 为 40 / 87 mA，DS8626 table 20,
p. 87，因此预算没有变化），蓝牙模块在 A2DP 或 HFP 流传输时约 6 mA（数据手册典型值；峰值更高，有待实测），
WM8960 约 10 mA（耳机），OLED 约 20 mA。与 ESP32（平均 250 mA，峰值 500 mA）相比，
3.3 V 电源轨在正常使用时现在只承载约 100 mA。扬声器（WM8960 SPKVDD）和振动电机直接由经开关的
电池电源轨 VBAT_SW 供电，不经过 LDO。

### <a id="note-on-the-ldo"></a>关于 LDO 的说明

AP7361C 在 1 A 时压差约 0.36 V。用锂聚合物电池供电时，它能稳压到电芯电压约 3.6 V；
在 2.0 版约 100 mA 的负载下，压差只有约 40 mV，因此能稳压到约 3.35 V。蓝牙模块
可工作到 3.1 V（数据手册）。建议的固件阈值：3.55 V 报“电量低”，3.40 V 关机。若要用尽整个电芯，
可将 U2 换成升降压芯片，例如 TPS63001（固定 3.3 V）。两者封装不同，因此需在布局前决定。

## <a id="pcb-specification"></a>PCB 规格

| 项目 | 数值 |
|---|---|
| 尺寸 | 65 × 45 mm，圆角半径 3 mm，4 个 M2 孔，距各角 3.5 mm |
| 层数 | **2 层**：F.Cu（顶层）= UI 元件 + 一整块 GND 平面；B.Cu（底层）= 电子元件、所有信号和电源走线、GND 铺铜 |
| 板厚 | 1.6 mm，FR-4，双面 1 oz 铜 |
| 表面处理 | ENIG（为 QFN-32 和 LQFP100 提供平整焊盘） |
| 最小线宽/线距 | 0.15 / 0.15 mm（Default 类），见下文网络类 |
| 过孔 | 0.3 mm 钻孔 / 0.6 mm 焊盘 |
| 组装 | 双面：UI 元件在顶层，电子元件在底层 |

### <a id="why-2-layers-work-here-and-the-price"></a>为什么这里用 2 层可行，以及代价

元件本来就分布在两面：用户界面元件在顶层，电子元件在底层。因此底层铜承载所有元件和走线，
而顶层铜只有少量按键、编码器和显示屏焊盘，成为一块几乎不间断的地平面。这样每条底层走线
正上方都有地，就像 4 层板一样，只是距离更远（1.5 mm 而非 0.1 mm）。

代价是什么，以及下面的规则如何弥补：

| 2 层板的风险 | 应对措施 |
|---|---|
| 回流电流分散，更容易拾取噪声 | 保持顶层平面完整（规则 2）；走线短而直接 |
| 蓝牙突发电流在耳机中产生嗡嗡声 | FSC-BT1036C 仅消耗约 6 mA（v1 的 ESP32 约 250 mA，所以当时 4 层更稳妥）。即便如此：在焊盘 33 处配置专用的 10 µF + 100 nF，每个 GND 焊盘都打 GND 过孔，模拟区域远离（规则 2、6） |
| 没有电源平面 | +3V3 从 U2 星形引出，线宽 0.5 mm；VDDA 经 FB1（规则 5） |
| LQFP100 更难布线 | 在底层扇出；允许少量短的顶层跳线（规则 2） |
| I2S 时钟带来更多 EMI | 33 Ω 串联电阻，时钟线尽量短并在旁边铺 GND（规则 3） |

如果样机出现无法消除的哼声或嗡嗡声，可以在不改原理图的情况下把同样的布局改为 4 层（L2 GND，L3 电源）。

### <a id="net-classes-also-in-kicadaudiobuddykicad_pro"></a>网络类（也在 `kicad/AudioBuddy.kicad_pro` 中）

| 类 | 线宽 | 间距 | 网络 |
|---|---|---|---|
| Default | 0.20 mm | 0.15 mm | 其余所有网络 |
| Power | 0.50 mm | 0.20 mm | VBUS, VBAT, VBAT_SW, +3V3, +3V3A, GND, VIB_DRAIN, VBOOST, BOOST_SW（rev 0.2 升压：BOOST_SW 要短而宽） |
| Audio | 0.25 mm | 0.25 mm | HP_L, HP_R, HPL_OUT, HPR_OUT, HS_MIC, MIC_*, SPK_P, SPK_N, VMID, MICBIAS |
| I2S | 0.20 mm | 0.20 mm | CODEC_*, BT_I2S_* |
| USB | 0.25 mm | 0.20 mm | USB_DP, USB_DM |

### <a id="layout-rules"></a>布局规则

1. **蓝牙模块天线**：FSC-BT1036C（13 × 26.9 mm，PCB 天线）沿板长方向放置，
   天线端与**板子右边缘**齐平（在数据手册的机械图中确认哪一端是天线）。禁布区（**任何**层都不得有铜，不得有其他元件；只允许模块自身的天线端）范围为 x = 57 到 65 mm，
   y = 11 到 34 mm。它在 KiCad 文件中画成了规则区域。天线下方不得铺地，
   10 mm 范围内不得有金属外壳部件。
2. **地**：顶层铜（F.Cu）是覆盖整板的一块 GND 平面
   （天线禁布区除外）。不要分割它，也不要开槽。所有走线都布在底层。
   必须交叉时，使用短于 10 mm 的顶层跳线，成直角，且不得位于模拟区域、
   晶振下方，或横跨 I2S/MCLK 走线的路径。底层空余铜皮铺 GND，
   并用过孔与顶层平面缝合：约每 5 mm 一个，每个 IC GND 引脚旁、沿板边以及蓝牙模块四周都要打。
   将编解码器的模拟元件（WM8960 VMID/MICBIAS 电容、麦克风耦合电容、HP 输出电容、
   插座）集中放在板子左侧三分之一区域。通过布局（而不是开槽）让数字回流电流
   （SD 卡、蓝牙模块、I2S 时钟）远离该区域。
3. **I2S**：每组总线（BCLK、LRCK、SD、ext_SD、MCLK）长度小于 50 mm，
   彼此并行走线，下方为完整的 GND。在每条时钟线的源端（R30–R34）靠近驱动引脚处
   串联一个 33 Ω 电阻。在这样的速率下（BCLK ≤ 2.8 MHz）不需要等长。MCLK（11.29 MHz）
   边沿最快：让它最短，并远离麦克风走线。
4. **晶振**：Y1（8 MHz）和 Y2（32.768 kHz）放在同一面、距 STM32 引脚 5 mm 以内，
   加接 GND 的保护环，任一层上都不得有其他信号在其旁边或下方走线。
   LSE 驱动能力很弱：其走线应尽可能短。
5. **去耦**：每个 VDD 引脚（6 个）及 VBAT 各一个 100 nF，紧靠引脚放置，
   其接 GND 的过孔就在旁边。MCU 附近放 4.7 µF 大电容。VCAP_1 和 VCAP_2 各需要
   2.2 µF **低 ESR 陶瓷电容**（X5R/X7R）：没有它们芯片无法启动。
   VDDA/VREF+ 在磁珠 FB1 之后接 1 µF + 10 nF 一对电容。
6. **蓝牙模块供电**：在模块 VDD 焊盘 33 处放 10 µF（C50）+ 100 nF（C51）；
   全部五个 GND 焊盘（1、22、32、50、52）各用自己的过孔接到顶层 GND 平面。
   +5V（焊盘 39）、第二组 UART 焊盘（37、38）和 EXT_ANT（51）悬空。
   RESET（焊盘 8）有 10 k 上拉（R14），因此即使 STM32 引脚悬空，模块也能运行。
7. **耳机输出**：WM8960 耳机驱动不是无电容（capless）型。C40/C41
   （220 µF）串联在 HP_L/HP_R 上。HP 回流用宽走线接到插座的 GND
   引脚，并远离扬声器的 BTL 输出。
8. **扬声器和电机**：SPK_P/SPK_N 和电机引线承载来自 VBAT_SW 的脉冲电流。
   它们要成对走线，远离 MIC_* 走线，并在编解码器处为
   SPKVDD 配置专用的 10 µF + 100 nF。
9. **ESD**：TRRS 插座和 USB-C 是用户可触及的。在插座信号线上放 U8（TPD4E05U06），
   VBUS 上放 D3（TVS），D+/D- 上放 U9（USBLC6-2SC6），各自紧靠其连接器。
10. **测试点**：TP1–TP8 分别位于 +3V3、VBAT、GND、CODEC_BCLK、CODEC_LRCK、BT_I2S_BCK、
    BT_UART_TX、BT_UART_RX（底层 1 mm 焊盘）。J7（1×4：GND、模块
    TX、模块 RX、RESET）可直接访问模块 UART。
11. **USB 数据对**：USB_DP / USB_DM 作为一对并行走线（0.25 mm，0.2 mm
    间距），从 J5 经 U9 直达 PA12 / PA11，走在同一层，下方为不间断的
    GND，尽量不打过孔、不留短截线。J5 的 A6/B6 和 A7/B7 在连接器处直接相连
    （对应插头的两种插入方向）。全速（12 Mbit/s）在这样的长度下（< 3 cm）
    不需要 90 欧姆受控阻抗，STM32 PHY 也不需要串联电阻。U9 位于 J5 和 SW9 之间
    （KiCad 起步工程中的布局区域）。R35/R36 可放在 PA8 附近任意位置。

## <a id="prototype-without-a-pcb-stm32f407g-disc1"></a>无 PCB 的原型（STM32F407G-DISC1）

在 PCB 做出来之前，你可以用现成模块搭建并测试完整固件。编译固件时使用 **`BOARD_DISCOVERY=1`**（Keil 目标
"Discovery"，或在 *Options → C/C++ → Define*（选项 → C/C++ → 宏定义）中添加该定义）；`board.h` 随后
会使用下面的引脚。

| 模块 | 示例 | 说明 |
|---|---|---|
| MCU 板 | ST **STM32F407G-DISC1**（MB997D） | 板载 ST-LINK；Keil 可直接烧录 |
| 编解码器 | **Waveshare WM8960 Audio HAT**（或任意 WM8960 转接板） | 带耳机插座、扬声器输出和麦克风 |
| 蓝牙 | Feasycom 评估板上的 **FSC-BT1036C**，或焊在 2.54 mm 转接板上 | 无需烧录固件：由 STM32 对其进行配置。需要 3.3 V，约 15 mA |
| 存储 | SPI microSD 转接板，**3.3 V 型** | |
| 显示 | 1.3" 或 0.96" SSD1306/SH1106 I2C 模块（4 针） | |
| 振动 | 带晶体管驱动的纽扣电机模块（VCC、GND、IN） | |
| 按键 | 6 个轻触开关 + EC11 编码器模块（KY-040） | 开关接到 GND；使用内部上拉 |

### <a id="why-some-pins-move-on-the-discovery-board"></a>为什么在 Discovery 板上有些引脚要改

| Discovery 板上的器件 | 其引脚 | 冲突 | Discovery 版本的处理 |
|---|---|---|---|
| CS43L22 音频 DAC | I2S3：PC7、PC10、PC12、PA4；I2C1：PB6/PB9；RESET：PD4 | PC10/PC12 是我们的 BT I2S 线；PB9 是我们的 I2C SDA | 固件将 **PD4 拉低**（使 DAC 保持复位）。其 SCK/SD 引脚为输入，因此共用 PC10/PC12 是安全的。复位状态下它不会在 I2C 上应答。 |
| LIS3DSH 加速度计 | SPI1 PA5/PA6/PA7，CS **PE3**，INT1/INT2 **PE0/PE1** | 与 SD 卡共用 SPI1；PE0–PE3 在 PCB 上是按键 | 固件将 **PE3 拉高**（加速度计脱离总线）。按键改到 PD1–PD7/PE8。SD_CS 改到 **PE7**。 |
| MP45DT02 MEMS 麦克风 | PB10（CLK）、**PC3**（DOUT） | PC3 是我们的耳机按键 ADC 输入 | 耳机按键检测改到 **PB0**（ADC12_IN8）。 |
| USB OTG 口 CN5 | **PC0**（VBUS 开关使能）、PD5、PA9（VBUS）、PA11/PA12 | PC0 是我们的 BT_RESET，PA9 是我们的调试 TX | BT_RESET → **PD8**，调试 UART → **USART1，位于 PB6/PB7**。micro-USB 插座 CN5 **就是** U盘端口：固件在 PA9 上读取 VBUS，并保持板上 VBUS 开关关闭（**PC0 拉高**）。 |
| 用户按键 B1 | **PA0** | PA0 是我们的 USART2 CTS（模块流控） | Discovery 版本运行模块 UART 时**不使用** RTS/CTS（`BT_FLOW_CONTROL 0`）；PA0/PA1 保持不接。测试时不要按蓝色按键。 |
| 用户 LED LD3–LD6 | **PD12**–**PD15** | PD12/PD13/PD14 是我们的编码器引脚 | 编码器改到 **TIM1：PE9/PE11（AF1），按压 PE10**。板载 LED 用作状态 LED。 |

### <a id="discovery-build-pin-map-board_discovery1"></a>Discovery 版本引脚表（`BOARD_DISCOVERY=1`）

| 信号 | PCB（`pinout.csv`） | **Discovery 版本** |
|---|---|---|
| BTN_PLAY | PE0 | **PD1** |
| BTN_PREV | PE1 | **PD2** |
| BTN_NEXT | PE2 | **PD3** |
| BTN_PRACTICE | PE3 | **PD6** |
| BTN_MENU | PE4 | **PD7** |
| BTN_BT | PE5 | **PE8** |
| ENC_A / ENC_B | PD12 / PD13（TIM4，AF2） | **PE9 / PE11（TIM1 CH1/CH2，AF1）** |
| ENC_SW | PD14 | **PE10** |
| LED_G / LED_R / LED_B | PD9 / PD8 / PD10 | **PD12（LD4 绿）/ PD14（LD5 红）/ PD15（LD6 蓝）** |
| SD_CS | PA4 | **PE7** |
| SD_DETECT | PC4 | PC4 |
| HS_BTN_SENSE | PC3（ADC123_IN13） | **PB0（ADC12_IN8）** |
| BT_RESET | PC0 | **PD8** |
| BT_UART_CTS / RTS | PA0 / PA1 | **不使用**（无流控） |
| 调试 UART | USART1 PA9/PA10 | **USART1 PB6（TX）/ PB7（RX），AF7** |
| CS43L22 复位 | — | **PD4 拉低** |
| LIS3DSH CS | — | **PE3 拉高** |
| 不变 | | I2S2 PB12/PB13/PB15/PB14/PC6，I2S3 PA15/PC10/PC12/PC11，I2C1 PB8/PB9，SPI1 PA5/PA6/PA7，USART2 PA2/PA3，VIB_PWM PB1，VBAT_SENSE PC2（可选），JACK_DETECT PC5 |

说明：在 Discovery 板上，PB6 同时也是 CS43L22 的 I2C 时钟线。DAC 处于复位时，
这条线空闲为高电平，这也正是 UART 的空闲电平，因此把它用作调试 TX 没有问题。PB7 空闲可用。

### <a id="prototype-wiring"></a>原型接线

```
DISC1                   Waveshare WM8960 HAT (Raspberry-Pi header pin numbers)
  3V3 ----------------- pin 1 (3V3)        5V ------------ pin 2 (5V)
  GND ----------------- pin 6 (GND)
  PB9  (I2C1 SDA) ----- pin 3 (SDA)        PB8  (I2C1 SCL) -- pin 5 (SCL)
  PB13 (I2S2_CK)  ----- pin 12 (BCLK)      PB12 (I2S2_WS)  -- pin 35 (LRCLK)
  PB15 (I2S2_SD)  ----- pin 40 (DAC data in)
  PB14 (I2S2ext_SD) --- pin 38 (ADC data out)
  PC6  (I2S2_MCK) ----- MCLK pad, see the clocking note below

DISC1                   FSC-BT1036C (pad numbers)
  3V  ----------------- 33 VDD (3.3 V)     GND -------------- 1, 22, 32, 50, 52
  PA2 (USART2 TX) ----- 14 UART_RX         PA3 (USART2 RX) -- 13 UART_TX
  PD8 (BT_RESET)  ----- 8 RESET  (+10k pull-up to 3V)
  PC10 (I2S3_CK)  ----- 4 I2S_BCLK         PA15 (I2S3_WS)  -- 7 I2S_WS
  PC12 (I2S3_SD)  ----- 5 I2S_DI           PC11 (I2S3ext_SD) - 6 I2S_DO
  (keep the I2S wires under 10 cm, with a GND wire next to I2S_BCLK)

DISC1                   microSD breakout        DISC1        SSD1306 module
  PA5 -- SCK            PA6 -- MISO             PB8 -- SCL   PB9 -- SDA
  PA7 -- MOSI           PE7 -- CS               3V3 -- VCC   GND -- GND
  PC4 -- CD (if present: then set SD_HAS_DETECT 1 in board.h)  3V3 -- VCC  GND -- GND

Vibration module : PB1 -- IN, 5V -- VCC, GND -- GND
Buttons (to GND) : PD1 PLAY, PD2 PREV, PD3 NEXT, PD6 PRACTICE, PD7 MENU, PE8 BT
Encoder KY-040   : PE9 -- CLK (A), PE11 -- DT (B), PE10 -- SW, 3V3 -- +, GND -- GND
Headset button   : PB0 -- 10k -- headset MIC line (only with a TRRS breakout; optional)
Debug console    : USB-UART adapter RX -- PB6, TX -- PB7, GND -- GND (115200 8N1)
USB drive        : micro-USB cable from CN5 (the socket next to the user button,
                   not the ST-LINK socket CN1) to the computer
```

（译注：上方代码块保持英文原样。其中英文注释的含义：I2S 连线保持在 10 cm 以内，并在 I2S_BCLK 旁边走一根 GND 线；microSD 转接板若有 CD 脚，需在 board.h 中设置 SD_HAS_DETECT 1；耳机按键接线仅在使用 TRRS 转接板时需要，可选；调试串口为 115200 8N1；U盘连接使用 CN5（用户按键旁的插座，不是 ST-LINK 插座 CN1）接到电脑。）

**WM8960 HAT 时钟**：Waveshare HAT 在 MCLK 上有自己的晶振，它没有与 STM32 的 I2S 时钟锁定。可以
(a) 断开板载晶振与 MCLK 的连接，把 PC6（MCLK）接入 HAT 的 MCLK 焊盘，这样与 PCB 设计完全一致（推荐），或
(b) 保留晶振，让 WM8960 用其内部 PLL 从该晶振得到 SYSCLK，并配置为相同的采样率，同时 STM32 仍为 I2S 主机。这样
偶尔可能丢失或多出一个采样，因为两个时钟没有锁定。
修改板子之前，请查看 HAT 原理图（Waveshare wiki），确认晶振频率和 MCLK 焊盘位置。

## <a id="revision-02-usb-keyboard--mouse-host"></a>Revision 0.2：USB 键盘/鼠标主机

Rev 0.1 只能作为 USB 设备（充电、U盘）。Rev 0.2 让同一个 USB-C 口能够为通过
OTG 转接头插入的 USB 键盘或鼠标供电并读取其输入。第 5 页（`drawings/schematic_usb_host.svg`）、`netlist.csv` 中的 `USB host`
网络以及 [`docs/usb_keyboard.md`](../docs/usb_keyboard.zh-CN.md) 第 3 节对此有说明。

| 变更 | 器件 | 原因 |
|---|---|---|
| 去掉 R6 / R7（CC1 / CC2 上的 5.1k Rd） | CC1 / CC2 上的 **U10 TUSB320RWBR**，R37 910k（VBUS_DET），R38 / R39 200k（INT_N、ID 上拉），C66 | 双角色：平时与以前一样为 Rd，检测到键盘转接头时为 Rp；ID 引脚为低 = 我们是主机 |
| 由电池提供 5 V | **U11 TPS61023DRLR**，L1 1 µH，R40 732k / R41 100k（4.95 V），C67 10 µF，C68 / C69 22 µF，R44 下拉 | 键盘需要 VBUS 上有 5 V |
| 把 5 V 送到 VBUS | **U12 STMPS2141STR**，R43 上拉（关断），R45 FAULT 上拉，C70 | 限流（0.6–1.0 A）和故障标志；关断时阻断来自电脑的 VBUS |
| 充电器使能 | **Q2 AO3400A**（有 VBUS 时将 R5 接 GND，R42 从 VBUS 上拉栅极），**Q3 2N7002** + R46 | 我们自己驱动 VBUS 时充电器必须关闭 |
| MCU 引脚 | PD1 TC_INT，PD2 VBUS_OUT_EN，PD3 BOOST_EN，PD4 CHG_DIS，PD5 OTG_OC，PD6 TC_EN，PD7 TC_ID（原先未使用） | 控制和状态 |

每个上/下拉电阻的取值都保证在 MCU 关闭或复位时，电路板的行为与 rev 0.1 完全相同：TUSB320 处于关断（仅 Rd），升压关闭，
开关关闭，充电器开启。

布局（底层，靠近 J5，见 `drawings/pcb_top_placement.svg`）：
U10 紧挨 J5 的 CC 引脚；U12、Q2/Q3 在其旁边；U11 与 L1 和 C67–C69 组成
一个紧凑的组。布局规则：升压环路（U11 SW → L1，U11 VOUT →
C68/C69 → U11 GND）尽可能小，位于同一层，下方为完整的地，
远离音频输入和蓝牙天线。

## <a id="revision-03-stm32f429vit6-instead-of-stm32f407vgt6"></a>Revision 0.3：用 STM32F429VIT6 取代 STM32F407VGT6

U1 由 STM32F407VGT6（1 MB 闪存，192 KB RAM）改为
**STM32F429VIT6**（2 MB 闪存，256 KB RAM）。板上其他部分均不变：
LQFP-100 封装相同，网络相同，电容相同。

已核查的内容，全部对照
[`STM32F429VI_datasheet.pdf`（st.com）](https://www.st.com/resource/en/datasheet/stm32f429vi.pdf)
（DS9405 rev 14）：

| 检查项 | 结果 | 出处 |
|---|---|---|
| 全部 100 个引脚的编号和名称 | 与 STM32F407 以及 `netlist.csv` 中每个 `U1.n(NAME)` 完全一致（VBAT 6, VCAP_1 49, VCAP_2 73, BOOT0 94, VSS 10/27/74/99, VDD 11/19/28/50/75/100, VSSA 20, VREF+ 21, VDDA 22） | figure 11 (p. 45), table 10 (pp. 53–71) |
| 固件使用的复用功能 | AF 编号相同：USART2 PA0–PA3 AF7, SPI1 PA5–PA7 AF5, I2S2 PB12/PB13/PB15/PC6 AF5 + I2S2ext PB14 AF6, I2S3 PA15/PC10/PC12 AF6 + I2S3ext PC11 AF5, I2C1 PB8/PB9 AF4, TIM3_CH4 PB1 AF2, TIM4 PD12/PD13 AF2, USART1 PA9/PA10 AF7, OTG_FS PA11/PA12 AF10 | table 12 (pp. 75–79) |
| VCAP_1 / VCAP_2 电容（C9、C10） | 2.2 µF，ESR < 2 Ω，与之前相同 | table 19 (p. 97) |
| PA8 线缆检测（R35/R36 分压） | PA8 为 FT（5 V 容限）；V<sub>IH</sub> 测试值 0.7 × VDD，设计保证值 0.45 × VDD + 0.3，与 F407 相同 | table 10 (p. 65), table 57 (p. 135) |
| 供电电流 | 168 MHz：典型值 41–89 mA，比 F407 多约 2 mA | table 24 (p. 102) |
| 存储器 | 闪存 0x0800 0000–0x081F FFFF，SRAM 0x2000 0000–0x2002 FFFF，CCM 64 KB | figure 19 (p. 86) |

F429 额外的模块（LCD-TFT、SDRAM 控制器、SAI、DMA2D）未被使用。固件的改动以及时钟为何仍保持 168 MHz：
[`docs/architecture.md`，第 6a 节](../docs/architecture.zh-CN.md#two-chips)。
Discovery 原型继续使用 STM32F407（STM32F429I-DISC1 板需要不同的引脚表，
而且它的 USB 插座连接的是另一个 USB 控制器 OTG_HS）。

**采购：** 请准确订购 **STM32F429VIT6**（V = 100 引脚，I = 2 MB，T =
LQFP，6 = −40…85 °C）。STM32F429**VG**T6（1 MB）目前也能运行本固件
（固件占用约 220 KB 闪存），但 Keil 目标按 2 MB 配置。

## <a id="things-to-verify-during-schematic-capture"></a>原理图录入时需要核实的事项

以下内容是凭对数据手册的记忆写成的，**必须**核实：

* **WM8960（QFN-32）引脚编号**：已对照
  `docs/datasheets/WM8960_datasheet.pdf` rev 4.2 的 "Pin Description"（引脚说明，PDF p. 4）核实，
  现已标注在第 2 页上；33 = 接地焊盘。`netlist.csv` 保留引脚名称
  （`U3.<PINNAME>`）；`altium/pin_map.csv` 给出编号。WM8960
  **没有 HPVDD 引脚**（耳机驱动由 AVDD 供电）：早先的网表连接了一个并不存在的 `U3.HPVDD`，
  现已删除，C33 改为第二个 AVDD 电容。已核实的电源范围（PDF p. 5）：DCVDD / DBVDD 1.71–3.6 V，
  AVDD 2.7–3.6 V，SPKVDD 2.7–5.5 V，因此 3.3 V 和电池电源轨都在范围内。
  仍需在该手册中核对推荐的 VMID、MICBIAS 和 HP 输出电容值。
* **AP7361C-33E（SOT-223）**："E" 后缀表示 SOT223（订购信息，
  PDF p. 13），引脚 1 IN、2 GND、3 OUT（引脚表和图纸，PDF pp. 1–2；
  后缀 "ER" 的 SOT223R 不同：1 GND、2 OUT、3 IN）。数据手册正文没有说明散热片（tab）连接到哪里。
  对于这种引脚顺序的 SOT223 器件，它通常连到中间引脚（GND）；布局前请在封装图上确认。
  网表使用名称（`U2.IN`、`U2.OUT`、
  `U2.GND`）；`altium/pin_map.csv` 给出编号。
* **USB-C 插座**：CC1 = A5，CC2 = B5，D+ = A6/B6，D- = A7/B7，与
  GCT USB4105 图纸一致（第 1 页引脚表，2026-12-21 核实；该图纸由离线工具包下载，
  见 `docs/usb_drive.md`）。其他型号的封装焊盘命名可能不同。
* **USBLC6-2SC6**：引脚排列已对照 `docs/datasheets/USBLC6-2_datasheet.pdf`
  （DS4260 rev 7，第 1 页功能框图：1/6 = I/O1，3/4 = I/O2，
  5 = VBUS，2 = GND）核实。若换用引脚排列不同的替代料，则需要修改封装。
* **USB 线缆检测分压（R35/R36）**：33k/82k，按 ST AN4879
  section 2.6.1（page 12）的推荐取值。在端口可能提供的最低 VBUS（4.4 V）下，PA8 仍能
  得到 3.1 V，高于 STM32F429 数据手册中 0.7 x VDD = 2.31 V 的输入高电平测试值
  （table 57，I/O 静态特性，p. 135；与 STM32F407 相同）；在 5.25 V 时为 3.7 V，
  像 PA8 这样的 5 V 容限（FT）引脚可以承受。100k/100k 分压在 4.4 V 时
  只有 2.2 V，因此不采用。
* **TUSB320（X2QFN-12，1.6 × 1.6 mm，0.4 mm 间距）**：引脚编号已对照
  `docs/datasheets/TUSB320_datasheet.pdf` table 5-1 核实（PDF p. 4：1 CC1，
  2 CC2，3 PORT，4 VBUS_DET，5 ADDR，6 INT_N，7 SDA，8 SCL，9 ID，10 GND，
  11 EN_N，12 VDD）。使用 TI 的焊盘图形；这种微小封装需要钢网和回流焊炉
  （或热风台并加以练习）。请核对 DRP 原理图，figure 8-7（PDF p. 21）。
* **TPS61023（SOT563）**：引脚已对照数据手册核实（PDF p. 3：1 FB，
  2 EN，3 VIN，4 GND，5 SW，6 VOUT）。按照数据手册的布局示例；
  输出电容尽量选用 16 V 耐压（22 µF 0805 电容在 5 V 下有直流偏置降额）。
  L1 的饱和电流必须高于转换器的电流限值（谷值限流最高 3.7 A，PDF p. 5，再加上纹波）：
  选用 table 8-2 中的器件（7–9.6 A，PDF p. 14）或其他 ≥ 5 A 的器件。
* **STMPS2141（SOT23-5）**：引脚已对照数据手册 table 2 核实
  （PDF p. 8：1 OUT，2 GND，3 FAULT，4 EN，5 IN）。2141 的使能为
  **低电平有效**；2151 为高电平有效，那样 R43 就需要改为下拉。
* **Q2 / Q3（SOT-23：1 G，2 S，3 D）**：请对照你购买的器件核实。Q2
  必须在栅极经 R42 接 VBUS 的情况下开关 R5（PROG 电流约 1 mA）；
  Q3（2N7002，V<sub>GS(th)</sub> ≤ 2.5 V）由 3.3 V 驱动。
* **充电器 PROG 开关**：MCP73831 在 PROG 开路时被禁用
  （数据手册 PDF p. 13）。Q2 关断时的漏电流必须远小于
  PROG 电流（AO3400A：µA 级）：在 CHG_DIS 为高时测量充电电流（必须为 0）。
* **USB 电流**：配置描述符向电脑申请 500 mA
  （充电器的最大值）。在电脑完成设备配置之前，USB 只允许 100 mA，
  但 MCP73831 会立即开始充电。笔记本电脑能容忍这一点；如果某个严格的端口因此断电，
  请降低充电电流（R5）。
* **OLED**：4 针模块有 *GND-VCC-SCL-SDA* 和 *VCC-GND-SCL-SDA*
  两种版本。1.3" 模块通常是 **SH1106**（132 列 RAM，2 像素偏移），
  而不是 SSD1306。
* **RGB LED**：图纸假定为**共阴极**（GPIO 高电平 = 点亮）。
* **FSC-BT1036C**：焊盘编号取自数据手册 v1.2 的引脚表（BT1036C 列）。
  请对照你实际采购时的数据手册核实这些编号、封装（邮票孔，13 × 26.9 mm）和天线端。
  在做 PCB 之前，先在评估板上完成
  [`docs/bt_module.md`](../docs/bt_module.zh-CN.md) 第 7 节中的 7 项检查：
  它们决定 I2S 接线能否按设计工作。
* **锂电池保护**：本设计假定电芯**带有**内置保护板 PCM
  （常见的 2 线 JST-PH 那种）。如果使用裸电芯，需要增加 DW01A +
  FS8205A 保护电路。
* **STM32F407G-DISC1**：冲突表依据 MB997 用户手册
  （UM1472）和 MB997 E01 原理图（均在 `docs/datasheets/` 中）。请对照你的板子版本核实。还要确认
  32.768 kHz 晶振（X3）是否已焊接。如果没有，RTC 必须使用 LSI，
  其漂移可达百分之几，振动定时器会因此偏慢或偏快。
  关于 CN5 上的 U盘功能：在 E01 原理图（sheet 6 "USB_OTG_FS"）中，PC0
  是 STMPS2141 VBUS 开关 U6 的使能，其数据手册（table 1）
  指出 STMPS2141 的使能为低电平有效。`board_init()` 将 PC0 拉高，使
  板子永远不会向电脑端口输出 5 V。在 USB 键盘模式下
  （`docs/usb_keyboard.md` 第 3.5 节），**只有**在 OTG 转接头将 ID 引脚（PA10）接地时，
  固件才会将 PC0 拉低；PD5 为低（U6 FAULT，同时也是
  LD8）时会再次将其关断。更早的板子版本（B-01、
  C-01）未经核实。
