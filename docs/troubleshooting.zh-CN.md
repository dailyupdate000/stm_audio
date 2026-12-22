[English](troubleshooting.md) | 简体中文

# <a id="troubleshooting"></a>故障排除

遇到任何问题，第一步：打开调试 UART（115200 8N1，PCB 上为排针 J2，Discovery 板上为 PB6/PB7），输入 `status`。启动日志以 `app: ready. SD ok, codec ok, display ok` 结尾；其中任何显示 `MISSING`（缺失）的项目都是首先要解决的。需要更多细节时：在 Keil 的预处理宏定义（defines）中加入 `LOG_LEVEL=3` 后重新编译（0 关闭，1 错误，2 信息 = 默认，3 详细）。

## <a id="start-up"></a>启动

| 现象 | 可能原因 | 处理方法 |
|---|---|---|
| UART 上什么都没有 | 引脚或波特率错误；固件未运行 | 检查 TX/RX 是否交叉。使用 Keil 调试器：程序能运行到 `main` 吗？ |
| 开始播放 MP3 后立即出现 `ASSERT ... HardFault (stack overflow? ...)` | Stack_Size 不是 0x6000（`keil/RTE/Device/` 中的启动文件被替换了） | [keil_setup.md](keil_setup.zh-CN.md#3-stack-size-0x6000-already-set-nothing-to-do) |
| 其他情况下出现 `ASSERT ... HardFault` | 程序缺陷：错误的指针，或 DMA 缓冲区位于 CCM 中 | 解码 CFSR（RM0090 / ARM ARM）：`PRECISERR` + BFAR 给出出错地址。在 Keil 中使用 *Peripherals → Fault Reports*（外设 → 故障报告），并在断点处查看 *Call Stack*（调用栈）。 |
| 每隔几秒复位一次 | 欠压（brown-out）：电池电量低，或 LDO 过载（扬声器满音量 + 振动马达） | 在扬声器大声播放时用示波器测量 3V3；参见 `hardware/README.md` 中的 "Note on the LDO"（关于 LDO 的说明）。 |
| `codec MISSING` | I2C 上找不到 WM8960 | 执行 `i2c` 扫描：应列出 0x1A。检查上拉电阻、电源和 MCLK（在某些板上，编解码器在有 MCLK 之后才会应答）。 |
| `display MISSING` | OLED 地址为 0x3D，或未连接 | 执行 `i2c` 扫描。如有需要，修改 `board/board.h` 中的 `I2C_ADDR_SSD1306`。 |
| 画面偏移 2 个像素 / 出现乱码列 | SH1106 与 SSD1306 的差异 | 在 Keil 宏定义中加入 `OLED_SH1106=1`（1.3" 模块）或 `OLED_SH1106=0`（0.96"）；参见 `bsp/oled.h`。 |

## <a id="sd-card"></a>SD 卡

| 现象 | 原因 | 解决方法 |
|---|---|---|
| 启动日志中出现 `SD MISSING` | exFAT/NTFS 格式（只支持 FAT32/FAT16）；接触不良；连线较长时 SPI 速度过快 | 格式化为 FAT32（Windows：`format X: /FS:FAT32`，> 32 GB 的卡用 *guiformat*）。在 Discovery 原型上保持 SD 连线较短（< 10 cm）。 |
| 列表中缺少文件 | 文件夹中超过 64 个条目；不是 .mp3/.wav | 使用子文件夹。 |
| 只在某些卡上播放卡顿 | 卡速度慢（随机读取） | `status` → `underruns` 不断增加。使用 Class 10 / A1 卡。 |
| 练习录音有断续（`mic overruns` > 0） | SD 写入慢 | 使用 A1/A2 卡；`keep_attempts=0` |
| 插卡后显示 *Card not readable*（无法读取卡） | exFAT/NTFS，或接触不良 | 格式化为 FAT32；重新插卡。设备会尝试 3 次，然后等待下一次插卡。 |
| Discovery 原型：始终找不到 SD 卡，或启动后立刻显示 "Card removed"（卡已移除） | 设置了 `SD_HAS_DETECT 1`，但转接板没有卡检测引脚（PC4 浮空为高 = "无卡"） | 在 `board/board.h` 中设置 `SD_HAS_DETECT 0`（DISC1 的默认值），或将 CD 连接到 PC4。 |
| 语音备忘录：*Cannot create file*（无法创建文件） | 卡已满、写保护或已拔出 | 释放一些空间；检查 SD 卡套上的写保护开关。 |

## <a id="usb-drive"></a>U盘（USB 大容量存储）

更多细节（控制台字段、枚举和 SCSI 错误、工具）：[usb_drive.md 第 11 节](usb_drive.zh-CN.md#11-debugging)。

| 现象 | 原因 | 解决方法 |
|---|---|---|
| 插上线缆后毫无反应 | 仅充电线；设备已关机；`usb_drive = 0`；未检测到 VBUS | 换一根线。`status` → 应显示 `usb: vbus 1 link 1`。若为 `vbus 0`：检查 R35/R36 和 PA8（PCB），或确认使用的是 CN5 而不是 ST-LINK 插座（Discovery）。 |
| Windows："USB device not recognized"（无法识别的 USB 设备）/ "descriptor request failed"（设备描述符请求失败） | 没有 48 MHz USB 时钟，D+/D- 接反或开路，FIFO 设置问题 | 检查 `sys/clock.c` 中 PLLQ = 7，以及经过 U9 的 D+/D- 接线。`status`：`link 1 conf 0` 表示设备从未被配置。 |
| 驱动器出现，但提示 "Please insert a disk"（请将磁盘插入驱动器）/ 没有文件 | 设备无法读取该卡 | `status` → `drive 1`；重新插卡。之后设备要使用该卡，卡必须是 FAT32/FAT16（计算机可能会提示格式化：选择 FAT32）。 |
| 复制中断或非常慢 | 卡写入慢；SPI 连线过长（Discovery） | 大批量文件请用读卡器复制。Linux 下 `dmesg` 会显示 SCSI 错误码（[usb_msc.c](../firmware/stm32/src/drv/usb_msc.c) 中有解释）。 |
| 文件已复制，但在设备上缺失 / 损坏 | 在 *Eject*（弹出）之前拔掉了线缆 | 务必先在计算机上弹出；设备收回卡后会显示 *Ejected*（已弹出）。 |
| 用笔记本电脑充电时播放停止 | 正常现象：笔记本电脑打开了该驱动器 | 弹出驱动器，或将 Settings → *USB drive*（设置 → U盘）设为关闭。 |

## <a id="usb-keyboard--mouse"></a>USB 键盘 / 鼠标

更多细节（提示信息、控制台字段、台架检查）：[usb_keyboard.md 第 8–10 节](usb_keyboard.zh-CN.md#10-troubleshooting)。

| 现象 | 原因 | 解决方法 |
|---|---|---|
| 插上键盘后毫无反应 | 没有 OTG 转接头（普通线缆，或 A 型插头 → C 型插座的转接头）；设置已关闭；PCB：TUSB320 无应答 | 使用 OTG 转接头（USB-C 插头 → USB-A 插座，或 Discovery CN5 上的 micro-USB OTG）。Settings → *USB keyboard*（设置 → USB 键盘）打开。`status` → 应显示 `usbhost: role HOST`；`tc MISSING` = 检查 U10 及其 I2C 焊点。 |
| "USB: USB hubs are not supported"（不支持 USB 集线器） | 集线器，或内置集线器 / USB 插座的键盘 | 将键盘直接插入；改用更简单的键盘。 |
| "USB: not a keyboard or mouse"（不是键盘或鼠标） | U盘、手机、游戏手柄、耳机 | 只支持键盘、鼠标及其无线接收器。 |
| "USB: device does not answer"（设备无应答）/ "device refused setup"（设备拒绝设置） | 设备损坏、转接头不良、特殊设备 | 换一个键盘试试；重新插拔。报告 `status` 中显示的 VID:PID。 |
| "USB: too much current, 5 V off"（电流过大，5 V 已关闭） | 设备电流超过 0.6–1.0 A，或短路 | 拔下转接头（可清除故障）；使用不带背光 / 集线器的设备。 |
| 单击空格键反应滞后 | 设备在等待看是否会跟着第二次按下（双击 = 停止） | 正常现象；如有需要，调低 Settings → *2x click ms*（设置 → 双击间隔毫秒数）。 |
| 字母位置不对（A、Q、Z、M 等） | 非美式布局：按键按物理位置读取 | 按键位图所示的美式键位使用。 |
| 电池不充电 | 插着键盘时属正常现象（只有一个端口，它在给键盘供电） | 拔下键盘再充电。 |

## <a id="audio"></a>音频

| 现象 | 原因 | 解决方法 |
|---|---|---|
| 有线连接时没有声音 | 音量为 0；耳机插孔检测极性反了；编解码器未配置 | `vol 60`。插拔耳机：扬声器/耳机切换必须随之变化（在调试器中查看 `g_app.jack`）。 |
| 大约每 50 ms 出现一次噼啪声 | 输出 FIFO 欠载（underrun）：主循环阻塞时间过长 | `status` → underruns。查找新增的阻塞调用（在 ISR 中访问 SD、长时间的 `delay_ms`）。[architecture.md](architecture.zh-CN.md#3-execution-model) |
| 声音过快/过慢或音高不对 | PLLI2S 表与采样率不匹配 | `status` 显示输出采样率。对照 RM0090 Table 128（p. 904）检查 `sys/clock.c` 中的 `k_i2s_clk`。 |
| MP3 不能播放，WAV 可以 | 栈（见上文）；特殊的 MP3（free format、layer II） | 在 PC 上运行 `abtool info file.mp3`。 |
| 改变速度时有咔嗒声 | 速度 > 1.5× 时播放很快的音乐：算法本身的限制 | 对 WSOLA 来说属正常，参见 [algorithms.md](algorithms.zh-CN.md)。 |

## <a id="bluetooth"></a>蓝牙

大多数蓝牙问题在模块日志中都能看清楚：输入 `bt log on`，然后重复该操作。模块发送的每一行都会被打印出来。指令和事件的说明见 [bt_module.md](bt_module.zh-CN.md)。

| 现象 | 原因 | 解决方法 |
|---|---|---|
| BT 界面显示 "module not answering"（模块无应答）；启动日志中没有 `bt: module ready` | UART TX/RX 接反；RESET 被拉低；焊盘 33 上没有 3.3 V；模块流控（RTS）阻塞 | `bt log on`，`reboot`：有没有来自模块的任何行？对照 bt_module.md 第 2 节的接线表检查。在 PCB 上，PA0（CTS）必须看到模块的 RTS 为低电平。 |
| 日志中出现 `bt: 'AT+...' -> ERR00x` | 该模块固件不支持此指令，或状态不对 | `bt at AT+VER`，将版本号与 AT 手册对照。ERR 错误码：AT 手册第 2 章。 |
| 每次启动都出现 `AT+PROFILE is …, setting AT+PROFILE=339` | 模块没有保存该设置 | 查看该指令之后是否有模块重启（`+PWRSTAT=1`）。尝试 `bt at AT+RESTORE`，然后重启。 |
| 配对时什么也找不到（"No headset found"，未找到耳机） | 耳机未处于配对模式；对方是设备类别不同的手机或音箱；扫描时间太短 | 让耳机进入配对模式（通常：按住电源键直到 LED 红/蓝交替闪烁）。`bt log on` 会显示每一条 `+SCAN=` 行及其设备类别；只会选择主设备类别为 4（音频）的设备。 |
| 耳机已配对但没有声音 | 路由未打开；I2S3 未运行；见 bt_module.md 第 7 节检查 1 | `status`：`route BT`，I2S 48000 Hz。日志：`AT+AUDROUTE=1` 应答 OK，然后出现 `+A2DPSTAT=5`。如果一切正常却仍无声，可能是该固件中 I2S_DI 不是发送音频源（请咨询 Feasycom）。 |
| 通过蓝牙播放时音高不对 | 模块的 I2S 采样率不是 48 kHz | `bt at AT+I2SCFG` 必须返回 `+I2SCFG=3`。 |
| 通过蓝牙有声音但有噼啪声 | 无线干扰或 2.4 GHz 频段拥塞 | 保持天线区域无铜、无金属（PCB 禁布区）。换一副耳机试试。`status`：underruns 必须保持为 0。 |
| 耳机麦克风无声 | 不在语音模式；语音链路未打开 | 双击 BT（"voice + mic"，语音 + 麦克风）。日志：`+HFPAUDIO=1`。如果 HFP 未连接（`+HFPSTAT=1`），执行 `bt at AT+HFPCONN`。 |
| 耳机按键无效 | 该耳机/固件以不同方式报告按键 | `bt log on`，按下按键：把模块打印出的那一行复制到 `drv/bt_module.c` 的 `k_key_lines[]` 中（bt_module.md 第 6 节）。 |
| 在耳机上双击无效 | 耳机把双击转换成了它自己的命令（NEXT、语音助手） | 同上：在日志中找到对应行并加以映射。设备自身 PLAY 键的双击始终有效。 |
| 手机 / 手表找不到设备 | 按服务 UUID 扫描；已有另一部手机连接 | 按名称 `AudioBuddy` 扫描。同一时间只能有一个 BLE 连接。 |
| 手机已连接但没有任何更新 | 未启用通知（notification），或应用没有发送 `H` | 参见 [ble_gatt.md](ble_gatt.zh-CN.md) → Testing checklist（测试清单）。About（关于）界面会统计损坏的消息数（"app err"）。 |

## <a id="practice--comparison"></a>练习 / 比较

| 现象 | 原因 | 解决方法 |
|---|---|---|
| "No voice heard"（未听到语音） | 麦克风不工作 / 音源选错 | 做语音备忘录测试。检查 `mic_source`、`mic_gain_db`。使用蓝牙耳机时，必须处于语音模式（会自动切换）。 |
| 全部被标为错误 | 噪声大；麦克风差异很大（蓝牙 CVSD 4 kHz 带宽） | 换个安静的房间；Strictness（严格度）设为 70；参见 [algorithms.md](algorithms.zh-CN.md#49-parameters-cmp_default_config-in-comparec) 中的限制说明。 |
| 从不标出错误 | Strictness 太低 | Settings → Strictness（设置 → 严格度）设为 120–150。 |
| 短语在中间被切断 | 说话人在句子中间停顿了 | 在练习中按 NEXT/PREV 逐个短语移动，或增大 `phrase_init` 中的 `min_pause`（`practice/vad.c`，15 块 = 300 ms）。 |
| "Analyzing"（分析中）超过 1 s | 短语很长（> 10 s） | 短语上限为 12 s。请使用较短的短语。 |
| 结果显示的是时间轴，而不是标出错词的句子 | 该短语不恰好是一行字幕（A-B 跨越多行、无字幕、字幕行长于 12 s） | 按字幕行练习（NEXT/PREV）；参见 [practice_features.md](practice_features.zh-CN.md#which-word-was-wrong)。 |
| 结果上显示 `est`，或被标出的词是错词的相邻词 | 字幕文件没有逐词时间，因此是估算的 | 用 `tools/subtitles/words_to_lrc.py`（WhisperX / aeneas）制作带逐词时间的 LRC。 |
| 没有 **mel** 分数 / "Melody: too little voice"（语调：有声部分太少） | 耳语、过短或噪声很大的尝试；任一方的浊音语音少于 200 ms | 出声说话；练习较长的短语。Settings → Melody check（设置 → 语调检查）必须为 *on*（开）。 |
| 听起来正确但语调分数低 | 嗓音沙哑（气泡音）或很低时，音高跟踪器出现八度错误 | 稍微提高一点音调说话；检查会忽略 > 9 个半音的跳变，但沙哑的嗓音仍可能干扰它。调参：`practice/intonation.h`。 |
| 复习列表为空或太短 | 尚未练习，或未设置时钟：此时每个短语都像是今天刚练习过，只有失败的才会到期 | 练习几个短语；设置时钟（Settings → Clock hour / Clock min（设置 → 时钟小时 / 时钟分钟），或在控制台输入 `time YYYY-MM-DD hh:mm`）。 |
| 复习："File not found"（找不到文件） | 练习之后文件被重命名或移动了 | 列表使用 `stats.csv` 中保存的路径。把文件移回原处，或在 PC 上从 `stats.csv` 中删除该文件对应的行。 |

## <a id="subtitles-and-gap-mode"></a>字幕与间隔模式（gap mode）

| 现象 | 原因 | 解决方法 |
|---|---|---|
| 不显示字幕 | 文件名不匹配，或设置已关闭 | 字幕文件必须与音频文件同名：`unit3.mp3` + `unit3.srt`。Settings → Subtitles（设置 → 字幕）设为 *on*。在控制台输入 `sub` 可查看找到的内容。 |
| 字幕过早或过晚 | 该 .srt 是为另一个剪辑版本的音频制作的 | 对于 LRC，加入 `[offset:+500]`（正值 = 提前）。对于 SRT，在 PC 上平移时间（例如用 Subtitle Edit）。 |
| 字母显示为 `?` | 字体只含 ASCII；无法显示西里尔文、希腊文、中日韩文字 | 带重音的拉丁字母显示为不带重音的形式；其他文字需要更大的字体（见路线图）。 |
| "Subtitles: first 512 lines"（字幕：仅前 512 行） | 文件很长 | 把音频和字幕拆分成几部分。 |
| 间隔模式在句子中间暂停 | 没有字幕时，停顿检测器会在换气处切分 | 使用字幕（边界准确），或调高 *Gap length %*（间隔长度 %）；语速快的内容请关闭间隔模式。 |
| 间隔模式从不暂停 | 是音乐，或语音中没有停顿 | 间隔模式需要停顿或字幕。 |

## <a id="keil-build-errors"></a>Keil 编译错误

参见 [keil_setup.md](keil_setup.zh-CN.md#7-common-problems)。

## <a id="collecting-information-for-a-bug-report"></a>为错误报告收集信息

1. `status` 和 `config` 的输出。
2. 从启动到出现问题为止的 UART 日志。
3. 固件版本（`About` 界面）、板子（PCB 或 Discovery）、耳机型号。
4. 对于比较功能的问题：参考文件、尝试录音的 WAV（`keep_attempts=1`）以及 `stats.csv` 中对应的行。
