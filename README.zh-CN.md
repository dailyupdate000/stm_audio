[English](README.md) | 简体中文

# <a id="audio-buddy"></a>Audio Buddy

一款基于 STM32F4 的口袋音频播放器兼口语跟读训练器：PCB（rev 0.3）上使用
**STM32F429VIT6**，原型机则使用 Discovery 开发板上的 STM32F407。同一套固件源码可为两者编译。
蓝牙射频采用 **Feasycom FSC-BT1036C**，这是一款纯蓝牙模块，
**不带 Wi-Fi**（自固件 2.0 起；1.x 版本使用 ESP32）。全部固件都在同一个
Keil 工程中：该模块不需要单独的固件。

* 从 microSD 卡播放 **MP3 和 WAV**，输出到**蓝牙耳机**、有线耳机或带麦耳机，
  或者扬声器。
* **0.5×–2.0× 变速不变调**，播放过程中可用旋钮调节。
* **跟读（shadowing）练习：**听一个短句并跟着复述。设备通过耳机麦克风
  （蓝牙或有线）录下你的声音，将你的复述与原音比较，并显示**哪些部分有误**、
  遗漏或多余。即使你的语速与原音不同也能工作。
  配合字幕时，它会标出**句子中读错的单词**（使用逐词计时字幕时精确定位，
  否则为估计值）。
* 操作方式：按键和旋钮、耳机按键（**双击 = 停止**，与手机相同），
  以及通过 BLE 连接的**智能手表或手机**。
* **振动定时器**：间隔提醒、倒计时、番茄钟和每日闹钟。设备关机时
  它也会继续运行。
* **学习工具**（v1.1）：在显示屏上显示字幕（.srt/.vtt/.lrc）、
  **间隙模式**（gap mode，每个短句后暂停以便复述）、针对 A-B 区间
  或某一行字幕进行练习、带有疑问句 / 陈述句句尾测试的**旋律（语调）检查**、
  薄弱短句的**复习列表**（间隔重复），以及**在手机上查看完整结果**。
* **U盘**：用 USB 线连接电脑，microSD 卡即显示为一个驱动器：
  无需取出存储卡即可复制音频和字幕
  （[用户手册](docs/user_manual.zh-CN.md#usb-drive)；其工作原理，细致到寄存器层面，
  并附有仓库中收录的 USB 和 SCSI 标准：
  [docs/usb_drive.md](docs/usb_drive.zh-CN.md)）。
* **USB 键盘和鼠标**：通过 OTG 转接头连接的普通 USB 键盘、鼠标或无线接收器
  可以控制播放器（Space = 播放 / 暂停，
  双击 = 停止；方向键、`[ ]` 调速、鼠标滚轮 = 旋钮）。STM32 作为
  USB 主机运行；PCB rev 0.2 增加了一个 USB-C 双角色控制器和一个 5 V 升压电路
  （[用户手册](docs/user_manual.zh-CN.md#usb-keyboard)；驱动、硬件和
  相关标准：[docs/usb_keyboard.md](docs/usb_keyboard.zh-CN.md)）。
* A-B 复读、书签、按短句跳转、语音备忘、断点续播、
  统计、按键锁定和自动关机。

![产品概念图](hardware/drawings/product_concept.svg)

| 字幕 | 旋律检查 | 复习列表 |
|---|---|---|
| ![](docs/images/screen_player_subtitles.svg) | ![](docs/images/screen_melody.svg) | ![](docs/images/screen_review.svg) |

## <a id="concept-images"></a>概念图

产品的 AI 生成概念海报（来自 [`Audio_Buddy_JPEG_Concept_Images.zip`](Audio_Buddy_JPEG_Concept_Images.zip)，图片原样放在 [`docs/images/concept/`](docs/images/concept/) 中）。它们展示的是构想：外观、使用方式和功能。**它们不是工程资料**：其中的 PCB 视图和原理图只是插图，有几处细节与 [`hardware/`](hardware/README.zh-CN.md) 中的真实设计不同，例如 4 层板（实际为 2 层）、180 MHz / 256 KB SRAM（实际为 168 MHz、192 KB SRAM + 64 KB CCM）、2.4" LCD（实际为 1.3" OLED），以及其他充电芯片（实际为 MCP73831）。

![概念图：Audio Buddy 与耳机和智能手表、爆炸图、功能](docs/images/concept/concept_1_product_showcase.jpg)

| | |
|---|---|
| ![概念图：设计总览](docs/images/concept/concept_2_design_overview.jpg) | ![概念图：电源与电池](docs/images/concept/concept_3_power_and_battery.jpg) |
| 设计总览：视图、尺寸、系统框图 | 电源与电池架构 |
| ![概念图：可更换电池版本](docs/images/concept/concept_4_replaceable_battery.jpg) | ![概念图：PCB 参考图](docs/images/concept/concept_5_pcb_reference.jpg) |
| 可更换 18650 / 21700 电池版本 | PCB 参考图（标注为"不是制造资料"） |

## <a id="repository-map"></a>仓库目录

| 路径 | 内容 |
|---|---|
| `firmware/stm32/` | STM32F429 / STM32F407 固件（C 语言，基于 STM32Cube HAL v1.8.6），内置 FatFs、minimp3、CMSIS 头文件和 HAL 驱动 |
| `keil/` | Keil µVision 工程（`AudioBuddy.uvprojx`，目标 *AudioBuddy_PCB* = STM32F429VIT6 和 *Discovery* = STM32F407VGT6），以及每款芯片各一个分散加载文件 |
| `shared/` | `remote_protocol.h`：手机 / 手表消息（BLE），也供应用开发者使用 |
| `hardware/` | 引脚分配表、BOM、网表、KiCad 工程、原理图/PCB/外壳图纸、原型机制作指南 |
| `docs/` | 全部文档（见下文），以及收录所有器件数据手册的 `docs/datasheets/` |
| `tests/host/` | 在 PC 上运行的算法、遥控协议和蓝牙模块驱动的单元测试（模拟模块） |
| `tests/target/` | 无需 Keil 的 ARM 编译与链接检查 |
| `tools/abtool/` | PC 工具：对真实文件进行解码、变速不变调、短句检测和比较 |
| `tools/ble_remote/` | 用于手机或 PC 的 Web Bluetooth 遥控器（单个 HTML 文件） |
| `tools/keil/` | Keil 工程生成器 |
| `tools/offline/` | 将离线工作所需的一切下载到 `offline_kit/` |
| `tools/subtitles/` | `words_to_lrc.py`：由 WhisperX / aeneas 的输出生成逐词计时 LRC，使练习能指出读错的单词 |

## <a id="documentation"></a>文档

| 阅读此文档 | 当你想要 |
|---|---|
| [CHANGELOG.md](CHANGELOG.zh-CN.md) | 了解每个版本的变化，以及自上一版本以来的变化 |
| [docs/user_manual.md](docs/user_manual.zh-CN.md) | 使用设备：按键、练习、设置、`config.ini` |
| [docs/keil_setup.md](docs/keil_setup.zh-CN.md) | 用 Keil 编译和烧录（栈大小已在已提交的启动文件中设置好） |
| [docs/offline_setup.md](docs/offline_setup.zh-CN.md) | 准备一台无法联网的 PC（已在全新环境中验证，见其第 7 节） |
| [docs/architecture.md](docs/architecture.zh-CN.md) | 理解固件结构、时序和内存 |
| [docs/usb_drive.md](docs/usb_drive.zh-CN.md) | U盘功能：STM32 OTG_FS 寄存器、枚举、Bulk-Only / SCSI、存储卡交接、PCB 与 Discovery 接线、调试；并给出 `docs/datasheets/` 中相关标准的页码引用 |
| [hardware/altium/README.md](hardware/altium/README.zh-CN.md) | 在 **Altium Designer 15** 中进行 PCB 布局：网表导入、板框、封装、网络类和规则 |
| [docs/usb_keyboard.md](docs/usb_keyboard.zh-CN.md) | USB 键盘 / 鼠标：为什么不用蓝牙、rev 0.2 的 USB-C 主机硬件及其安全规则、OTG_FS 主机驱动、枚举、HID 报告、键位映射、台架检查；并给出 `docs/datasheets/` 中相关标准的页码引用 |
| [docs/practice_features.md](docs/practice_features.zh-CN.md) | 学习功能（字幕、间隙模式、旋律、复习、手机端结果），附图片 |
| [docs/algorithms.md](docs/algorithms.zh-CN.md) | 理解变速不变调、比较、音高、语调、字幕和复习排程 |
| [docs/testing.md](docs/testing.zh-CN.md) | 运行测试；硬件调试上电检查清单 |
| [docs/testpoints.md](docs/testpoints.zh-CN.md) | 示波器测试点 TP1 / TP2：音频补充耗时与余量、USB 中断、引脚和示波器设置 |
| [docs/troubleshooting.md](docs/troubleshooting.zh-CN.md) | 排除故障 |
| [docs/bt_module.md](docs/bt_module.zh-CN.md) | 蓝牙模块：接线、AT 命令、耳机按键、**第一块板上需要验证的内容**、调试上电 |
| [docs/ble_gatt.md](docs/ble_gatt.zh-CN.md) | 编写智能手表或手机应用 |
| [docs/datasheets/README.md](docs/datasheets/README.zh-CN.md) | 所用的数据手册（离线） |
| [docs/design_decisions.md](docs/design_decisions.zh-CN.md) | 了解设计为何如此 |
| [docs/roadmap.md](docs/roadmap.zh-CN.md) | 挑选下一个要做的功能 |
| [hardware/README.md](hardware/README.zh-CN.md) | 制作 PCB，或在 STM32F407G-DISC1 上搭建原型机 |
| [CONTRIBUTING.md](CONTRIBUTING.zh-CN.md) | 代码风格、git 工作流程 |

## <a id="quick-start-for-developers"></a>开发者快速入门

```powershell
# 1. PC tests (any C compiler; or: pip install ziglang)
powershell -ExecutionPolicy Bypass -File tests\host\build.ps1
# 2. Firmware compile check, no Keil needed
powershell -ExecutionPolicy Bypass -File tests\target\compile_check.ps1
# 3. Keil: open keil\AudioBuddy.uvprojx, pick the target, F7 (docs/keil_setup.md)
# 4. Bluetooth module: nothing to build; the STM32 configures it (docs/bt_module.md)
```

（上面代码块中的注释含义：1. PC 测试（任意 C 编译器；或执行 `pip install ziglang`）；
2. 固件编译检查，无需 Keil；3. Keil：打开 `keil\AudioBuddy.uvprojx`，选择目标，按 F7（见 docs/keil_setup.md）；
4. 蓝牙模块：无需编译任何东西，由 STM32 对其进行配置（见 docs/bt_module.md）。）

还没有定制 PCB？那就搭建 **Discovery 原型机**：一块 STM32F407G-DISC1、
一个装在评估板或转接板上的 FSC-BT1036C、一个 WM8960 音频模块、一块 SSD1306 OLED、一个 microSD
转接板、六个按键、一个旋转编码器和一个振动马达。接线见
`hardware/README.md`。在 Keil 中选择 *Discovery* 目标。

## <a id="status"></a>状态

| 部分 | 状态 |
|---|---|
| STM32 固件 | v2.0 已完成；针对 Cortex-M4F（两种板子）编译无警告；算法、遥控协议和蓝牙驱动已在 PC 上通过单元测试（320/320，包括 U盘协议以及 USB 键盘 / 鼠标层）。**尚未在 Keil 中编译，也未在硬件上运行。** |
| 蓝牙模块（FSC-BT1036C） | 驱动依据 Feasycom 的 AT 手册 6.2 编写，并针对模拟模块进行了测试。**尚未在真实模块上试验。** 文档没有明确保证的七个要点（例如耳机按键事件、I2S 音频通路）必须首先检查：[bt_module.md](docs/bt_module.zh-CN.md#7-not-promised-by-the-documentation-check-on-the-first-board) |
| 比较与旋律检查 | 已在**合成语音**上调优和测试；还需要用真人语音调优（[algorithms.md](docs/algorithms.zh-CN.md#49-parameters-cmp_default_config-in-comparec)） |
| 图片 | `docs/images/` 由 `python tools/docs/gen_pictures.py` 生成（OLED 图片使用固件自带的字体） |
| 硬件 | 原理图级设计、BOM、网表、KiCad 工程框架、图纸；**PCB 布局和布线尚待完成**；标有 "verify"（待核实）的器件型号需确认 |

[测试检查清单](docs/testing.zh-CN.md#3-on-hardware-bring-up-checklist)
是从现在走向一台可用设备的路线图。

## <a id="licenses"></a>许可证

项目代码：MIT，见 `LICENSE`。第三方代码保留其各自的许可证：FatFs（FatFs
许可证，BSD 风格）、minimp3（CC0）、CMSIS（Apache-2.0）、STM32F4 HAL 驱动（BSD-3-Clause）；许可证文件
位于 `firmware/stm32/third_party/` 下的各个文件夹中。
`docs/datasheets/` 中的数据手册 PDF 是制造商原始的、
未经修改的文档，收录以便离线工作；其版权归
各制造商所有，不受 MIT 许可证约束
（`docs/datasheets/README.md` 列出了来源和校验和）。
