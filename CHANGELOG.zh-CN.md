[English](CHANGELOG.md) | 简体中文

# <a id="changelog"></a>更新日志

变更内容，最新的在前。详情见所链接的文档；提交信息列出了每个文件。

## <a id="unreleased-after-20"></a>未发布（2.0 之后）

固件版本仍为 `2.0`（`board/board.h` 中的 `FW_VERSION`）。以下内容均尚未在硬件上运行过；全部通过了 PC 测试（320 项）以及两块电路板的编译检查。

### <a id="new"></a>新增

* **概念图。** 五张 AI 生成的概念海报（`Audio_Buddy_JPEG_Concept_Images.zip`，图片在 `docs/images/concept/` 中）显示在 README 的新章节中，并标注为概念图：有些细节与真实设计不同 → [README](README.zh-CN.md#concept-images)
* **示波器测试点。** 用 `AB_TESTPOINTS=1` 编译时，编解码器音频缓冲区补充期间 TP1 为高电平，USB 中断运行期间 TP2 为高电平，因此示波器可以显示补充耗时、出现咔嗒声之前的余量，以及 USB 是否延误了音频。PCB：TP1 = PB3，位于 J1 第 6 脚，TP2 = PE13；Discovery：PE13 / PE14，位于插针 P1。默认关闭（不产生代码，不动引脚）；打开后约占 350 字节闪存。编译检查新增 `-Define` 选项。含示波器设置和时序图的说明 → [示波器测试点](docs/testpoints.zh-CN.md)
* **中文文档。** 每个 Markdown 文档旁边都新增了完整的简体中文版本（`NAME.zh-CN.md`，共 22 个文件），首行带有 English | 简体中文 切换链接。中文页面中的链接指向中文页面，所有英文锚点在中文页面中同样有效。→ [README.zh-CN.md](README.zh-CN.md)
  * 以 `{#id}` 写法给出的标题 id（GitHub 不支持）改为 `<a id="id"></a>`，因此 `user_manual.md#usb-drive` 这类链接在 GitHub 上可以正常跳转。
* **中文代码注释。** 固件、测试和工具中的所有注释（115 个文件）现在都是英文在前、简体中文在后。只改动了注释：去掉注释后，代码与之前完全相同。PowerShell 脚本以带 BOM 的 UTF-8 保存，以便 Windows PowerShell 5.1 正确读取。Keil 编辑器的编码设为 UTF-8 后即可正常显示中文 → [Keil 设置](docs/keil_setup.zh-CN.md#2-open-and-build)。分散加载文件（`keil/*.sct`）仍只使用 ASCII。
* **从仓库中移除 STM32 文档。** STM32 的六份 ST 文档（RM0090、STM32F429VI 和 STM32F407VG 数据手册、UM1472、MB997 原理图、AN4879）不再保存在 `docs/datasheets/` 中。它们的链接现在指向 st.com，离线工具包仍会下载它们，其 SHA-256 值见 [datasheets/README.zh-CN.md](docs/datasheets/README.zh-CN.md#stm32-documents-not-in-the-repository)。
* **U 盘。** 连接到电脑时，设备把 microSD 卡显示为一个 U 盘（大容量存储；无需驱动）。电脑占用存储卡期间，播放停止并保存播放位置；弹出（或拔出，或按住 MENU）即可把卡交还给设备。设置项 `usb_drive`（Settings → *USB drive*，设置 → U 盘）可关闭此功能，仅用于充电。→ [用户手册](docs/user_manual.zh-CN.md#usb-drive)、[架构](docs/architecture.zh-CN.md#usb-drive)
  * 固件：`drv/usb_otg.c`（OTG_FS 寄存器）、`drv/usb_std.c`（描述符、EP0）、`drv/usb_msc.c`（Bulk-Only + SCSI）；USB 界面；控制台 `status` 命令增加了一行 `usb`。
  * PCB：USB-C D+/D- 经 USBLC6-2SC6（U9）接到 PA12/PA11，VBUS 检测分压电阻 R35/R36 接到 PA8；网络类 `USB`。Discovery：micro-USB CN5，VBUS 接 PA9，其 VBUS 开关保持关断（PC0 为高）。
  * 测试：`tests/host/test_usb.c`，67 项检查（模拟电脑 + RAM 盘）。寄存器驱动只做了编译检查。
  * **[docs/usb_drive.md](docs/usb_drive.zh-CN.md)**：整个功能，从用户操作步骤一直到 OTG_FS 寄存器（枚举、FIFO、BOT 及其 13 种情况、SCSI 命令和 sense 码、存储卡交接、PCB 和 Discovery 接线、调试）。每一条陈述都指向 `docs/datasheets/` 中某份源文档的章节和页码。五张图片（`docs/images/usb_*.svg`，由 `tools/docs/gen_pictures.py` 绘制）：谁负责什么、连接状态、一条 SCSI 命令、存储卡交接、PCB 和 Discovery 接线。
  * **仓库中的参考资料**（`docs/datasheets/`，现为 23 个文件）：USB 2.0 规范、USB OTG & Embedded Host 补充规范、MSC Bulk-Only Transport 1.0、MSC 概述 1.4、MSC UFI 1.0、Seagate SCSI 命令手册、T10 ASC/ASCQ 列表、ST AN4879、USBLC6-2、STMPS2141、Discovery 原理图 MB997 E01。离线工具包也会下载它们，另外还有 GCT USB4105 图纸，该图纸不得复制到仓库中。
  * 根据这些资料核对后改动了一个器件：VBUS 检测分压电阻 R35/R36 现为 **33k/82k**（ST AN4879 2.6.1），而不是 100k/100k。在 USB 最低电压 4.40 V 时，100k/100k 只给 PA8 提供 2.2 V，低于 STM32 经测试的输入高电平 2.31 V。使用 33k/82k 时为 3.1 V。

* **USB 键盘和鼠标。** 通过 OTG 转接头插入普通的 USB 键盘、鼠标或无线套装的接收器，即可控制播放器：Space = PLAY（双击 = 停止），方向键 = PREV / NEXT 和速度，`[ ]` 调速度，`- =` 调音量，Esc = MENU，鼠标滚轮 = 旋钮，等等。代表设备按键的键使用相同的单击 / 双击 / 长按规则。设置项 `usb_keys`（Settings → *USB keyboard*，设置 → USB 键盘）。无法支持蓝牙键盘：FSC-BT1036C 只能作为键盘，不能连接键盘。
  → [用户手册](docs/user_manual.zh-CN.md#usb-keyboard)、[架构](docs/architecture.zh-CN.md#usb-keyboard)
  * 固件：`drv/usb_host.c`（OTG_FS 主机模式：端口复位、速度、控制传输和中断传输，轮询方式）、`drv/usb_hid.c`（枚举、引导键盘、鼠标的报告描述符解析器、按键重复；不访问寄存器）、`drv/usb_port.c`（端口角色、5 V、TUSB320、过流），`i2c_read_reg()`；控制台 `status` 命令增加了一行 `usbhost`。
  * PCB **rev 0.2**：R6/R7 由 TUSB320 双角色 CC 控制器（U10）替代；TPS61023 5 V 升压（U11、L1）；带过流标志的 STMPS2141 5 V 开关（U12）；主机模式下禁用充电器（Q2、Q3）；PD1–PD7。每个引脚的复位状态都保持 rev 0.1 的行为。新增第 5 页 `hardware/drawings/schematic_usb_host.svg`；BOM、网表、引脚分配、布局和 KiCad 文件均已更新。Discovery：无变化（CN5、PA10 ID、PC0 5 V、PD5 故障）。
  * 测试：`tests/host/test_hid.c`，74 项检查（模拟键盘、鼠标、无线接收器、集线器、U 盘、无响应设备）。寄存器驱动和端口逻辑只做了编译检查。
  * **[docs/usb_keyboard.md](docs/usb_keyboard.zh-CN.md)**：为什么不用蓝牙、硬件和安全规则、主机驱动和枚举、报告格式、键位映射、消息、16 项台架检查、故障排除、限制。五张图片（`docs/images/usbkb_*.svg`）。
  * **仓库中的参考资料**（`docs/datasheets/`，现为 28 个文件）：HID 1.11、HID Usage Tables 1.5、TUSB320、TPS61023、2N7002（onsemi NDS7002A）；离线工具包中也有。

* **Altium Designer 15 资料包**（`hardware/altium/`，由 `hardware/tools/gen_altium.py` 根据 CSV 生成，与 KiCad 起始工程并列）：Protel 网表（143 个器件，100 个网络）、带安装孔、天线禁布区和布局指引的板框 DXF、封装列表及每个封装在 AD15 中的制作方法、网络类、BOM，以及一份指南，其中的菜单步骤取自 AD15.1 帮助。尚未在真实的 AD15 中试用。
  → [hardware/altium/README.md](hardware/altium/README.zh-CN.md)
  * `pin_map.csv`：WM8960、AP7361C 和 TPD4E05U06 的引脚名 → 焊盘号，取自它们的数据手册。
  * 在此过程中发现：网表把一个 **不存在的 WM8960 引脚 HPVDD** 连到了 +3V3（已删除；C33 现为第二个 AVDD 电容）；第 2 页原理图现在标出了 WM8960 的引脚号；升压网络 VBOOST 和 BOOST_SW 现在与网表一样归入 KiCad 的 Power 类。

* **练习时指出读错的词。** 当练习的短语是一行字幕时，结果界面显示该句子，读错的词以反色显示，当前选中的错误加下划线，手机/手表上的提醒也会指出这些词。使用逐词计时字幕时词时间是精确的（增强型 LRC `<mm:ss.xx>`、WebVTT `<hh:mm:ss.mmm>`），否则为估算值（界面上显示 `est`）。→ [练习功能](docs/practice_features.zh-CN.md#which-word-was-wrong)
* **`tools/subtitles/words_to_lrc.py`**：WhisperX 或 aeneas 的输出 → 逐词计时的 LRC。
* **开机状态下更换 SD 卡**（需要卡座的插卡检测开关）。
  → [用户手册](docs/user_manual.zh-CN.md#9-sd-card-layout)
* **`SD_HAS_DETECT`** 电路板选项：Discovery 原型现在可以使用没有插卡检测引脚的 microSD 转接板（在该板上为默认）。
* 控制台：`timer alarm hh:mm`。

### <a id="changed"></a>变更

* **驱动改用 STM32Cube HAL**（取代设计决策 D6）→ [设计决策](docs/design_decisions.zh-CN.md)、[架构](docs/architecture.zh-CN.md)。
  * HAL v1.8.6（ST 的 stm32f4xx-hal-driver，BSD-3-Clause，即 STM32CubeF4 v1.29.0 与 CMSIS device 头文件 v2.6.12 配套的版本）原样放在 `firmware/stm32/third_party/stm32f4xx_hal_driver/`；配置在 `board/stm32f4xx_hal_conf.h`；Keil 和编译检查都定义了 `USE_HAL_DRIVER`。
  * 每个驱动都保持原有 API：时钟、SysTick、GPIO（删除了 sys/gpio.c，引脚通过 board.h 中的 `AB_GPIO_PORT` / `AB_GPIO_MASK` 使用）、I2S + DMA、I2C、SPI（SD 卡）、ADC、定时器、RTC、两个 UART（+ 蓝牙接收 DMA）、USB 设备（HAL_PCD）和主机（HAL_HCD，现在由中断驱动）。共 361 处 HAL 调用；只在 HAL 没有对应功能的地方保留直接寄存器访问（故障寄存器、FPU 使能、DWT、少数 USB 内核步骤），每处都有注释说明。
  * 行为差异（均已写入文档）：音频缓冲区的填充现在在 RX DMA 中断中进行（优先级 1/2 互换），I2C 总线卡死时最多 25 ms 才报告，SD 扇区读取约 330 µs 而不是约 250 µs（估算值），蓝牙接收 DMA 有自己的中断（优先级 5），USB 主机 FIFO 划分为 128/96/64 字。
  * 存储器：闪存增加 31 KB；STM32F407 板上仍有 1436 字节 SRAM 空闲（控制台 `config` 命令改为逐行输出，不再使用 1800 字节的缓冲区）；USB 设备/主机句柄共用 1256 字节 CCM。
  * 编译检查：同时编译 HAL，并为每块电路板链接全部目标文件（`tests/target/link_check.py`：符号重复 / 缺失，闪存 / SRAM / CCM 大小）；新增 `-Only` / `-Out`；可靠地捕获警告 → [测试](docs/testing.zh-CN.md)。
  * Keil：新增 "hal" 组；仓库中的 CMSIS 头文件排在包含路径最前（pack 中的版本较旧）→ [Keil 设置](docs/keil_setup.zh-CN.md)。
* **PCB rev 0.3：MCU 改为 STM32F429VIT6**，替代 STM32F407VGT6（闪存 2 MB 而不是 1 MB，SRAM 192 KB 而不是 128 KB；SRAM 余量从约 1.5 KB 增加到约 65 KB）。LQFP-100 封装、引脚和网络均相同：每个引脚、复用功能、VCAP 电容以及耐 5 V 的 PA8 都已对照新的 `docs/datasheets/STM32F429VI_datasheet.pdf`（DS9405 rev 14）核对。Discovery 原型保留其 STM32F407。
  → [hardware/README.md](hardware/README.zh-CN.md#revision-03-stm32f429vit6-instead-of-stm32f407vgt6)、[架构](docs/architecture.zh-CN.md#two-chips)、设计决策 D12
  * 固件：两款芯片共用一份源码。`board.h` 检查器件宏定义是否与电路板匹配，并设置 `MCU_NAME`（显示在启动横幅中）；`clock.c` 保持 F429 的 PLLI2SQ 字段有效。仍为 168 MHz（USB 需要精确的 48 MHz）。
  * Keil：目标 AudioBuddy_PCB = STM32F429VITx（2 MB 算法，`AudioBuddy_F429.sct`），Discovery = STM32F407VGTx（`AudioBuddy_F407.sct`，由 `AudioBuddy.sct` 改名而来）。器件字符串取自 2.17.1 软件包的 `.pdsc`。
  * Keil：栈大小不再需要手动设置。两个启动文件（`keil/RTE/Device/<device>/`，软件包 2.17.1 的副本）以 Stack_Size = 0x6000 提交，并列在工程的 RTE 部分；如果其中任何一个变回其他值，编译检查会失败。
  * 链接时的栈检查：在两个分散加载文件中，栈都有自己的 CCM 区域 `RW_STACK`，如果某个启动文件以后带着更小的栈回来，`ScatterAssert(ImageLength(RW_STACK) >= 0x6000)` 会使 Keil 链接失败（第二个断言确保数据 + 栈不超出 64 KB 的 CCM）。新增的 `sys/stackcheck.c` 在启动时打印链接后的栈大小。
  * CMSIS：加入 ST 的 `stm32f429xx.h`，与已纳入的 `stm32f407xx.h` 同为 v2.6.12 版本。
  * 编译检查：PCB 版本编译使用 `-DSTM32F429xx`。
  * 图纸、KiCad、Altium 网表和 BOM：U1 = STM32F429VIT6，rev 0.3。
* SD 卡：检测到卡槽为空后，现在总是强制对下一张卡进行完整的重新初始化（`sd_present()`）；以前，更换后的卡只有在读取失败并重试挂载之后才会重新初始化。

* **PCB：2 层代替 4 层**（板框和布局相同）。顶层铜 = UI 器件 + GND 平面，底层 = 器件和所有走线。
  → [hardware/README.md](hardware/README.zh-CN.md)、[设计决策 D9](docs/design_decisions.zh-CN.md)
* 统一的通过规则：分数 ≥ 及格分 **并且** 没有错误部分。复习列表（Leitner 盒子）现在与练习界面一致。
* 设置只在不播放音频时写入存储卡；每次播放停止时保存位置。播放中复位后，会从上一次暂停处继续。→ [用户手册](docs/user_manual.zh-CN.md)
* 双击和长按时间立即生效（无需重启）。
* 菜单：双击 UP/DOWN 移动 2 行，三击移动 3 行。
* 语音备忘录命名为 `MMDD_hhmmss.WAV`（增加了秒）。
* `mic_gain_db` 对齐到编解码器的档位 0 / 13 / 20 / 29 dB。
* 扬声器功放增益 1.0×（原为 1.52×，在 3.3–4.2 V 电池供电下会削波）。
* `FF_USE_FASTSEEK` 关闭（之前开启但从未使用）。
* 代码：每个固件源文件中都有详细注释和 `HINT:` 提示。
* 全部 12 份数据手册 PDF 都在仓库中（`docs/datasheets/`，原始文件，附来源和校验和），因此新克隆的仓库可以离线使用。
  → [离线设置](docs/offline_setup.zh-CN.md)

### <a id="fixed"></a>修复

* Keil：SVD（System Viewer）文件名原为 `STM32F40x.svd`，而 2.17.1 软件包中没有该文件；现为 `STM32F407.svd` / `STM32F429.svd`。
* 引用：RM0090 中的 PLLI2S 音频表是 Table 128（p. 904），不是 126；闪存等待周期表是 11（F407）和 12（F429），不是 10。分散加载文件中关于存储器预算的注释已过时（117 KB → 126.5 KB）。
* 暂停和定时停止现在会有可听见的淡出（之前淡出被截断），恢复播放时不会播放残留音频。
* 欠载计数器不再把定位（seek）之后的重新填充计为欠载。
* 在耳机麦克风和板载麦克风之间切换时，麦克风增益提升（boost）会丢失。
* 自动关机可能在按下按键后立即触发。
* "Practise the last subtitle line"（练习上一行字幕）从该行的开始而不是结束计算 3 s。
* 每日闹钟运行期间，闹钟时间的修改被忽略。
* 格式错误的 WAV 文件：遇到损坏的 chunk 大小时不再无限循环；大小为 0 / 0xFFFFFFFF / 过大表示 "直到文件末尾"。
* MP3：一段垃圾数据不再导致曲目结束。
* 录音机：SD 写入错误后关闭文件并写入文件头；语音备忘录报告 "Cannot create file"（无法创建文件）。
* SD：更换卡或访问失败后重新初始化；无法读取容量的卡会被拒绝；首次使用前设置插卡检测上拉。
* RTC：在复位、初始化和唤醒后等待日历寄存器同步；默认日期 2026-01-01 是星期四。
* 旋律评分：结尾错误的扣分在 100 以上时部分丢失。
* "Listen to yourself"（听自己的录音）可能截掉错误部分的结尾。
* 控制台：`seek` / `range` 的负值，`timer` 分钟数范围。
* 调试：断言和日志消息不再可能读越其缓冲区。

## <a id="20"></a>2.0

纯蓝牙设计：ESP32（Wi-Fi + 蓝牙）被 Feasycom FSC-BT1036C（蓝牙 5.2，无 Wi-Fi）取代，通过 UART 以 AT 命令驱动；手机/手表遥控协议 v3 走 BLE。
→ [蓝牙模块](docs/bt_module.zh-CN.md)、[设计决策 D1–D3](docs/design_decisions.zh-CN.md)

## <a id="11"></a>1.1

字幕、间隔模式、A-B 和字幕行练习、旋律（语调）检查、复习列表、手机上的详细结果。
→ [练习功能](docs/practice_features.zh-CN.md)

## <a id="10"></a>1.0

播放器（MP3/WAV，变速不变调）、带比较的跟读练习、按键和耳机按键、振动定时器、Keil 工程、PC 测试。
