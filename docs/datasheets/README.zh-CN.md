[English](README.md) | 简体中文

# <a id="datasheets"></a>数据手册

本设计所依据的厂商文档和标准。其中 23 份保存在此文件夹（以及仓库）中，因此克隆后即可 **离线** 开展项目工作。STM32 本身的六份 ST 文档（RM0090、STM32F429 和 STM32F407 数据手册、UM1472、MB997 原理图和 AN4879）**不**保存在仓库中：请从表中的链接或用离线工具包下载，并用[最后一节](#stm32-documents-not-in-the-repository)中的 SHA-256 值核对。它们是从下列来源下载的原始文件，未作任何修改；版权仍归其所有者。离线工具包（`tools/offline/fetch_offline_kit.ps1`）可以重新下载其中所有文件，但中文的 FSC-BT1036 应用说明除外。代码注释和文档中引用的章节号均对应这些确切版本。`SHA256SUMS` 可用来检查仓库中保存的某个文件是否就是当时所用的那份（`sha256sum -c SHA256SUMS`，或在 Windows 上使用 `Get-FileHash`）。

| 文件 | 器件 / 文档 | 用途 | 来源（下载于 2026-12-21） |
|---|---|---|---|
| `FSC-BT1036_datasheet.pdf` | Feasycom FSC-BT1036A/B/C，蓝牙 5.2 双模模块，数据手册 v1.2 | 蓝牙射频：引脚分配、I2S 引脚、UART、电源、封装 | https://www.feasycom.com/datasheet/fsc-bt1036.pdf |
| `FSC-BT1036_AT_command_set_r6.2.pdf` | FSC-BT1036 AT 命令集，release 6.2 | STM32 驱动发送和解析的每一条命令和事件 | https://document.feasycom.com/docs/audio/BT1036_EN/latest/at-cmd-set.html （该页面提供 PDF 下载） |
| `FSC-BT1036_application_guide_CN_r6.2.pdf` | FSC-BT1036 应用说明（中文），release 6.2 | **发射模式**（A2DP source + HFP AG）命令序列、`+AUDMODE`、BLE 透传服务 UUID FFF0/FFF1/FFF2、BT1036C 引脚表。相关部分的英文摘要：`docs/bt_module.md` | https://document.feasycom.com/docs/audio/BT1036_CN/latest/user-instructions.html |
| `STM32F429VI_datasheet.pdf`（不在仓库中，请从右侧链接下载） | ST DS9405 rev 14（October 2026），STM32F427/429 数据手册（下载于 2026-12-22） | **PCB 的 MCU（rev 0.3，STM32F429VIT6）**：LQFP-100 引脚分配（figure 11, table 10）、复用功能（table 12）、存储器映射（figure 19）、VCAP（table 19）、供电电流（table 24）、I/O 电平（table 57）。与 F407 的逐引脚对比见 `hardware/README.md` 中的 "Revision 0.3" | https://www.st.com/resource/en/datasheet/stm32f429vi.pdf |
| `STM32F407VG_datasheet.pdf`（不在仓库中，请从右侧链接下载） | ST DS8626，STM32F405/407 数据手册 | Discovery 板的 MCU 以及 PCB rev 0.1/0.2：引脚分配、复用功能、电气极限 | https://www.st.com/resource/en/datasheet/stm32f407vg.pdf |
| `RM0090_STM32F407_reference_manual.pdf`（不在仓库中，请从右侧链接下载） | ST RM0090 参考手册，rev 23（涵盖 STM32F405/407/415/417 **以及** F427/429/437/439；文件名是历史遗留） | 所有寄存器级驱动（RCC、I2S/SPI、DMA、USART、ADC、RTC...）；RCC 对 F429 是第 6 章，对 F407 是第 7 章 | https://www.st.com/resource/en/reference_manual/rm0090-stm32f405415-stm32f407417-stm32f427437-and-stm32f429439-advanced-armbased-32bit-mcus-stmicroelectronics.pdf |
| `UM1472_STM32F407G-DISC1_user_manual.pdf`（不在仓库中，请从右侧链接下载） | ST UM1472，STM32F407G-DISC1 开发板 | Discovery 原型的接线 | https://www.st.com/resource/en/user_manual/um1472-discovery-kit-with-stm32f407vg-mcu-stmicroelectronics.pdf |
| `WM8960_datasheet.pdf` | Cirrus Logic（Wolfson）WM8960 音频编解码器 | 编解码器寄存器、时钟、耳机 / 扬声器 / 麦克风通路 | 副本来自 https://www.waveshare.com/w/upload/1/18/WM8960_v4.2.pdf （官方网站：cirrus.com） |
| `SSD1306_datasheet.pdf` | Solomon Systech SSD1306 OLED 控制器 | 显示屏初始化和命令（SH1106 只差一个 2 列偏移） | https://cdn-shop.adafruit.com/datasheets/SSD1306.pdf |
| `MCP73831_datasheet.pdf` | Microchip MCP73831 锂聚合物电池充电器 | 充电电流电阻、状态引脚 | https://ww1.microchip.com/downloads/en/DeviceDoc/MCP73831-Family-Data-Sheet-DS20001984H.pdf |
| `AP7361C_datasheet.pdf` | Diodes AP7361C 1 A LDO | 3.3 V 稳压器、各封装的引脚顺序 | https://www.diodes.com/assets/Datasheets/AP7361C.pdf |
| `TPD4E05U06_datasheet.pdf` | TI TPD4E05U06 ESD 保护阵列 | 耳机插座的 ESD 保护 | https://www.ti.com/lit/ds/symlink/tpd4e05u06.pdf |
| `AO3400A_datasheet.pdf` | AOS AO3400A N 沟道 MOSFET | 振动电机开关 | https://www.aosmd.com/res/datasheets/AO3400A.pdf |

### <a id="usb-drive-mass-storage-sources"></a>U 盘（大容量存储）参考资料

U 盘功能编写时依据的全部资料。每份文档的使用方式（含章节和页码）见 [`../usb_drive.md`](../usb_drive.zh-CN.md#13-sources)。STM32 方面，上面 `RM0090_STM32F407_reference_manual.pdf` 中的 OTG_FS 章节（第 34 章）是主要参考。

| 文件 | 文档 | 用途 | 来源（下载于 2026-12-21） |
|---|---|---|---|
| `USB_2.0_specification.pdf` | USB-IF, Universal Serial Bus Specification Revision 2.0（650 页；zip 中的 `usb_20.pdf`） | 第 9 章：设备状态、标准请求、描述符；7.1.7 信号；7.2.1 供电类别 | https://www.usb.org/sites/default/files/usb_20_20250603.zip 中的 `usb_20.pdf` |
| `USB_OTG_and_Embedded_Host_supplement_2.0.pdf` | USB-IF, On-The-Go and Embedded Host Supplement to USB 2.0, rev 2.0 v1.1a（同一个 zip） | "OTG" 的含义，以及为什么 U 盘只使用设备（B-peripheral）角色；Micro-A 插头的 ID 引脚（Discovery 板上的 USB 键盘） | 同一个 zip |
| `USB_MSC_Bulk_Only_Transport_1.0.pdf` | USB-IF, Mass Storage Class Bulk-Only Transport 1.0 | CBW / CSW、13 种情况、复位恢复、类请求 | https://www.usb.org/sites/default/files/usbmassbulk_10.pdf |
| `USB_MSC_Specification_Overview_1.4.pdf` | USB-IF, Mass Storage Class Specification Overview 1.4 | 接口子类 06h（SCSI transparent）和协议 50h（BOT）代码 | https://www.usb.org/sites/default/files/Mass_Storage_Specification_Overview_v1.4_2-19-2010.pdf |
| `SCSI_Commands_Reference_Manual_Seagate_RevJ.pdf` | Seagate SCSI Commands Reference Manual 100293068 Rev J（SPC / SBC 命令合为一册） | 设备响应的每一条 SCSI 命令（READ FORMAT CAPACITIES 除外）、固定格式 sense 数据、sense key | https://www.seagate.com/files/staticfiles/support/docs/manual/Interface%20manuals/100293068j.pdf |
| `T10_SCSI_ASC_ASCQ_list.txt` | T10（INCITS），SCSI ASC/ASCQ 分配，数字列表，截至 2024-11-28（纯文本） | 设备报告的每个 ASC/ASCQ 的标准含义；Seagate 的表只列出其硬盘使用的代码，缺少 3Ah/00h 和 28h/00h | https://www.t10.org/lists/asc-num.txt |
| `USB_MSC_UFI_Command_Specification_1.0.pdf` | USB-IF, Mass Storage Class UFI Command Specification 1.0 | READ FORMAT CAPACITIES（opcode 23h，section 4.10），Windows 会发送此命令，尽管它不是 SBC 命令 | https://www.usb.org/sites/default/files/usbmass-ufi10.pdf |
| `AN4879_STM32_USB_hardware_and_PCB_guidelines.pdf`（不在仓库中，请从右侧链接下载） | ST AN4879，使用 STM32 MCU 的 USB 硬件和 PCB 设计指南 | 48 MHz 时钟精度、VBUS 检测分压、ESD、D+/D- 布线 | https://www.st.com/resource/en/application_note/an4879-introduction-to-usb-hardware-and-pcb-guidelines-using-stm32-mcus-stmicroelectronics.pdf |
| `USBLC6-2_datasheet.pdf` | ST USBLC6-2（DS4260 rev 7），USB ESD 保护 | U9 引脚分配（SOT23-6L）和布局 | https://www.st.com/resource/en/datasheet/usblc6-2.pdf |
| `STMPS2141_datasheet.pdf` | ST STMPS2141/2151/2161/2171 电源开关 | Discovery 板：CN5 VBUS 开关的使能为 **低电平有效**（table 1），因此 PC0 驱动为高（仅在使用 USB 键盘时为低）。PCB rev 0.2：U12，用于 USB 键盘的 5 V 开关 |  https://www.st.com/resource/en/datasheet/stmps2141.pdf |
| `MB997_STM32F407G-DISC1_schematic_E01.pdf`（不在仓库中，请从右侧链接下载） | ST 原理图包 MB997 revision E01（STM32F407G-DISC1） | 仅用于 Discovery：第 6 页 "USB_OTG_FS" 显示 PC0 -> STMPS2141 EN，PA9 = VBUS_FS，PA11/PA12 经 22 ohm 接到 CN5 | https://www.st.com/resource/en/schematic_pack/mb997-f407vgt6-e01_schematic.pdf |

### <a id="usb-keyboard--mouse-host-mode-sources"></a>USB 键盘 / 鼠标（主机模式）参考资料

为 USB 键盘 / 鼠标功能（PCB rev 0.2）而添加。每份资料的使用方式（含章节和页码）见 [`../usb_keyboard.md`](../usb_keyboard.zh-CN.md#13-sources)。STM32 主机模式同样以 RM0090 第 34 章（见上）为主要参考。

| 文件 | 文档 | 用途 | 来源（下载于 2026-12-21） |
|---|---|---|---|
| `USB_HID_1.11_specification.pdf` | USB-IF, Device Class Definition for HID 1.11 | 引导协议、引导键盘 / 鼠标报告（appendix B）、报告描述符条目、SET_IDLE / SET_PROTOCOL | https://www.usb.org/sites/default/files/hid1_11.pdf |
| `USB_HID_Usage_Tables_1.5.pdf` | USB-IF, HID Usage Tables 1.5 | 按键码（Keyboard / Keypad 页）、Generic Desktop X / Y / Wheel | https://www.usb.org/sites/default/files/hut1_5.pdf |
| `TUSB320_datasheet.pdf` | TI TUSB320 USB Type-C 配置通道逻辑和端口控制 | U10：双角色 CC、ID 引脚、I2C 寄存器、电池耗尽（dead-battery）模式、EN_N | https://www.ti.com/lit/ds/symlink/tusb320.pdf |
| `TPS61023_datasheet.pdf` | TI TPS61023（SLVSF14B）3.7 A 升压转换器 | U11：由电池产生 5 V、电感 / 电容选型、软启动 | https://www.ti.com/lit/ds/symlink/tps61023.pdf |
| `2N7002_datasheet.pdf` | onsemi NDS7002A / 2N7002 N 沟道 MOSFET（rev 11） | Q3：充电器禁用开关 | https://www.onsemi.com/download/data-sheet/pdf/nds7002a-d.pdf |

`STMPS2141_datasheet.pdf`、`MCP73831_datasheet.pdf`（PROG 悬空 = 充电器关闭）、`AO3400A_datasheet.pdf`（Q2）以及 MB997 原理图（见上）在此功能中再次用到。

有意未收录：GCT USB4105（J5，USB-C）图纸，位于 https://gct.co/files/drawings/usb4105.pdf ，其中写明 "must not be copied or disclosed without written consent"（未经书面同意不得复制或披露）。离线工具包会为你下载它；PCB 所用的引脚表已在 `../usb_drive.md` 中引用。

未收录（没有可靠的直接下载地址；请从厂商网站获取）：Knowles SPU0410LR5H-QB 麦克风、Hirose DM3AT microSD 卡座、CUI SJ-43514 耳机插座以及 Alps EC11 编码器。它们在 `hardware/` 中的封装标记为 "verify"（待核实）。

**版权。** 这些文档归其制造商以及 USB Implementers Forum 所有。它们放在这里供你个人离线使用。在把项目放到 *公开* 仓库之前，请删除此文件夹（或把 `docs/datasheets/*.pdf` 加入 `.gitignore`），改为链接到上面的来源。`tools/offline/fetch_offline_kit.ps1` 可以重新下载它们。

### <a id="stm32-documents-not-in-the-repository"></a>STM32 文档（不在仓库中）

以下六份 ST 文档是设计所依据的资料，文档和代码注释中引用了它们的章节和页码，但它们不保存在这里。请从上面的链接下载（或运行 `tools/offline/fetch_offline_kit.ps1`），并把文件与当时所用版本的 SHA-256 进行比较：

| 文件 | 所用版本的 SHA-256 |
|---|---|
| `RM0090_STM32F407_reference_manual.pdf` | `2c60e4e199a2d7a093f6e04e05f2fb9184f2ab55918c0a33c5222a5ce2cfc9df` |
| `STM32F429VI_datasheet.pdf` | `6bc029f6d681b76cf16663e56edc4faba1d75f77b0ad91d1fd07d40631aec8bf` |
| `STM32F407VG_datasheet.pdf` | `1f41b4fa49a9960215ebb76cd0a75f20241db82eed60d308345a80463caeed22` |
| `UM1472_STM32F407G-DISC1_user_manual.pdf` | `1d4ad5f36fb9b6bed159be57461cdce5dbbb6ab602099c34da11943206abb8fd` |
| `MB997_STM32F407G-DISC1_schematic_E01.pdf` | `7e22bb651b93c90f7fa3ea0b976254fc23e0e09b3123b89c4655ae1cb700f8d4` |
| `AN4879_STM32_USB_hardware_and_PCB_guidelines.pdf` | `a5fd13b823bcc1d60c118f5320aef16bc332fccdd9b8bc3f898c6096d2251959` |
