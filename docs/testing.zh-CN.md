[English](testing.md) | 简体中文

# <a id="testing"></a>测试

测试分为三个层级。前两级不需要硬件，在任何 Windows PC 上一分钟内即可完成；每次提交（commit）之前都要运行。

| 层级 | 命令 | 检查内容 | 所需条件 |
|---|---|---|---|
| 1. PC 单元测试 | `tests\host\build.ps1` | 算法和协议，按数值检验 | 任一 C 编译器（gcc/clang/zig） |
| 2. ARM 编译检查 | `tests\target\compile_check.ps1 [-Discovery]` | 每个固件文件都能以 `-Wall -Wextra` 为 Cortex-M4F 编译通过，且无警告；STM32Cube HAL 能编译通过；所有文件都能链接进本板子的闪存 / SRAM / CCM | zig（或其他 clang） |
| 3. 硬件实测 | 见下方检查清单 | 驱动、时序、音频、蓝牙 | 板子、耳机、SD 卡 |

如果 PATH 中没有 gcc/clang，请将 `$env:AB_PYTHON` 设置为已安装 `ziglang` 的 Python（参见 [offline_setup.md](offline_setup.zh-CN.md)）。

## <a id="1-pc-unit-tests-testshost"></a>1. PC 单元测试（`tests/host`）

```powershell
powershell -ExecutionPolicy Bypass -File tests\host\build.ps1
```

该脚本用与固件相同的源代码构建 `build\host\unit_tests.exe` 和 `build\host\abtool.exe`（定义了 `HOST_BUILD`，文件层使用 `tests/host/afile_stdio.c`），然后运行测试。预期结果：`320 passed, 0 failed`（v2.0 + U盘 + USB 键盘 / 鼠标）。

| 测试 | 证明的内容 |
|---|---|
| `test_timestretch` | 在 0.5…2.0× 下，输出长度 = 输入 / 速度（测试限值 ±2 %，实测 ±0.7 %）；440 Hz 音调保持在 440 Hz（限值 ±6 Hz，实测 439–441）；1.0× 时逐位一致（bit-exact）；运行中改变速度正常 |
| `test_resampler` | 输出长度与采样率之比相符；1 kHz 音调保持为 1 kHz；48→16 kHz 能滤除 12 kHz 音调（混叠 < −20 dB） |
| `test_wav_roundtrip` | WAV 写入器 + 读取器返回相同的采样和格式（22.05 kHz 立体声）；定位（seek）落在正确的采样上 |
| `test_wav_malformed` | 手工构造的损坏 WAV 文件：数据大小为 0、0xFFFFFFFF、大于文件 → 视为"到文件末尾"，采样仍然正确；会发生回绕的块长度（0xFFFFFFF8 / 0xFFFFFFFF）→ 返回错误 -7，而不是死循环；`fmt ` 之前的空块会被跳过 |
| `test_click` | 在接近实际的时序下检测单击、双击、长按（+ 重复 + 释放）；触点抖动不会被当成双击 |
| `test_remote_protocol` | 手机/手表消息：编码 → 解码往返一致；垃圾数据和改动过一位数字的消息会被拒绝（校验和）；手工输入的、以 `\n` 结尾的小写消息可被接受；最长的消息（结果）放得下；打包结构体的大小（`link_status` 48、`link_alert` 36），以及 `link_result` 的大小（158）和字节偏移——BLE 文档和网页都依赖这些值 |
| `test_bt_module` | 与模拟模块的 AT 对话，无需硬件：启动配置（错误的 `+I2SCFG` 会被纠正，然后重启并再次检查）；`BT_EVT_READY`；手机数据拆分在两条 `+GATTDATA` 行中；错误消息被丢弃；`AT+GATTSEND` 携带可解码的消息；连接 → `AT+AUDROUTE=1`；我们自己发起的路由变化**不**算按键，耳机的暂停/恢复各**算**一次按键；HFP 缺失时会补连；语音路由；耳机挂断 → 按键 + 重新打开语音链路；模块意外重启 → 等待后重新配置；配对时选择最近的**音频**设备（按设备类别），而不是手机；`ERR` 被计数 |
| `test_rate3` | 为模块进行的 16 ↔ 48 kHz 转换：每个滤波器相位增益为 1；1 kHz 音调在两个方向上都保持频率和电平（±1 %），按中断大小的块处理时也是如此；×3 上采样后的镜像 + 误差 < −50 dB；48 kHz 下的 20 kHz 音调经 ÷3 下采样后衰减 > 70 dB |
| `test_compare` | 合成语音：由另一种"嗓音"、以其他速度并带静音所做的正确尝试 → 分数 ≥ 75 且至多一个错误片段（实际为 94–100 且没有片段）；错误音节 → 有片段覆盖它，且其 "your voice"（你的声音）范围一直延伸到该音节末尾（该音节拖长 2.5 倍时也是如此）；无声的尝试 → `NO_SPEECH_USER` |
| `test_phrase_tracker` | 三个带停顿的口语短语 → 恰好 3 个开始和 3 个结束 |
| `test_pitch` | YIN 测量 85、120、210 和 330 Hz 的合成嗓音，误差在 3 % 以内；静音判定为清音（unvoiced） |
| `test_intonation` | 相同的旋律 → 语调分 100，结尾相同；本应上扬的疑问句说成下降 → 低分（14）和 "falls"（下降）；单调 → 居中（55），"flat"（平）；25 分的结尾错误扣分在 100 分封顶之后扣除（在手工构造的音高曲线上精确得 75 分） |
| `test_subtitles` | SRT/VTT 时间解析；文本折叠（UTF-8 和 Windows-1252、标签、引号）；带 BOM、CRLF、两行字幕和空字幕条目的 SRT；每行含多个标签及 `[offset:]` 的 LRC；下一条/上一条字幕 |
| `test_subtitle_words` | 来自增强型 LRC 和 WebVTT 逐词标签的逐词时间、LRC 偏移、缺失的第一个标签；基于长度的估算（精确数值）；破折号和 HTML 标签不算单词；超过 24 个单词；错误部分标记了哪些单词（在单词内部、在单词边界、整行、在范围之外）；一个真实的 `.lrc` 文件，标签在显示时被隐藏 |
| `test_review` | 跨月和闰年的天数计算；Leitner 间隔；一个同时含旧格式（6 个数字）和新格式（7 个数字）行、且文件名中含逗号的 `stats.csv` → 正确的短语按正确的顺序到期；通过规则与练习界面相同（分数 ≥ 及格线**且**没有错误部分：95 分但有一处错误的仍然到期） |

| `test_usb` (`test_usb.c`) | 无需硬件测试 **U盘**功能。控制请求：设备 / 配置 / 字符串描述符（VID/PID、大容量存储接口、批量端点、UTF-16 序列号），应答按 wLength 截断，SET_ADDRESS / SET_CONFIGURATION，GET_STATUS 的停止（halt）位，CLEAR/SET_FEATURE，Get Max LUN，Bulk-Only 复位，未知请求返回 STALL。使用模拟计算机和 RAM 盘测试大容量存储：无介质 → NOT READY；卡出现后以及换卡后（卡重新初始化）各报告一次 unit attention；INQUIRY、READ CAPACITY、READ FORMAT CAPACITIES、MODE SENSE；跨缓冲块写入后读取 10 个扇区，相邻扇区不受影响；LBA 超出范围；BOT 长度的各种情况（主机期望更多 → 剩余量 + STALL；更少或方向错误 → 阶段错误（phase error）；多余的 OUT 数据 → STALL）；SD 读写错误 → 相应的 sense 码；无效的 CBW → 两个端点都保持 STALL，直到复位恢复；SYNCHRONIZE CACHE；弹出（在其状态发送之后才报告） |
| `test_hid` (`test_hid.c`) | 无需硬件测试 **USB 键盘 / 鼠标**，使用由 HID 1.11 附录 B 描述符构造的模拟设备、一个滚轮鼠标和一个无线接收器（键盘 + 鼠标，报告 ID 2，16 个按键，12 位 X/Y，滚轮，水平滚动）：配置解析器（接口、端点、截断的描述符）；报告描述符解析器（按键 / 滚轮的位位置、报告 ID、boot 协议后备）；精确的枚举请求顺序（SET_ADDRESS、SET_CONFIGURATION、SET_PROTOCOL、SET_IDLE）；按键按下 / 抬起 / 自动重复（500 ms，然后 80 ms）、修饰键、忽略 ErrorRollOver；鼠标按键和滚轮；拒绝的情况：集线器、U盘、无响应设备、运行中失效的设备 → "device stopped answering"（设备停止应答）。主机驱动 `usb_host.c`（HAL_HCD）仅做编译和链接检查 |

测试用语音由 `tests/host/synth.c` 生成（对元音/辅音序列进行共振峰合成），因此测试不需要任何音频文件。

### <a id="abtool-run-the-algorithms-on-real-files"></a>abtool：在真实文件上运行算法

```
build\host\abtool.exe info     <file>
build\host\abtool.exe decode   <in.mp3|wav> <out.wav>
build\host\abtool.exe stretch  <in> <out.wav> <speed 0.5..2.0>
build\host\abtool.exe phrases  <in>
build\host\abtool.exe compare  <reference> <attempt> [sensitivity=1.0] [ref_start_ms ref_end_ms]
```

`compare` 会打印分数、错误片段和逐帧代价表。这是用真实人声调校比较算法的方法：

1. 在设备上设置 `keep_attempts=1`，然后练习一些短语。
2. 将 `/AUDIOBUDDY/PRACTICE/A*.WAV` 和原始文件复制到 PC。短语的时间保存在 `stats.csv` 中。
3. 运行 `abtool compare original.mp3 A00012.WAV 1.0 12340 15120`，观察代价在哪里升高。
4. 修改 `practice/compare.c` 中的 `cmp_default_config`，重新构建，然后重复。重新运行单元测试，确保合成用例仍然通过。

## <a id="2-arm-compile-check-teststarget"></a>2. ARM 编译检查（`tests/target`）

```powershell
powershell -ExecutionPolicy Bypass -File tests\target\compile_check.ps1
powershell -ExecutionPolicy Bypass -File tests\target\compile_check.ps1 -Discovery
```

它做的事情：

1. 以 `-Wall -Wextra` 和与 Keil 相同的宏定义（`USE_HAL_DRIVER HSE_VALUE=8000000`、器件宏、`BOARD_DISCOVERY`）编译 50 个固件文件（`firmware/stm32/src` 下的所有文件、FatFs，以及来自 `keil/RTE/Device/` 的本板子的 Keil `system_stm32f4xx.c`）。任何警告都会计数；
2. 编译 STM32Cube HAL 的 29 个文件（`firmware/stm32/third_party/stm32f4xx_hal_driver/Src`）。它们是 ST 的代码，未作修改，因此其警告单独计数，不会使检查失败；
3. 检查启动文件的 `Stack_Size` 和分散加载文件中的 `ScatterAssert`（见 [Keil 设置](keil_setup.zh-CN.md) 第 3 节）；
4. 运行 `tests/target/link_check.py`：用 ld.lld（来自 zig）把所有目标文件链接进本板子真实的闪存、SRAM 和 CCM，布局与 `.sct` 文件相同（CCM = `AB_CCM` 数据 + 0x6000 的栈，SRAM = 其余部分 + 0x200 的堆），中断向量表取自启动文件。遇到符号重复定义、符号被使用却没有定义（C 库函数除外：这里不链接 C 库，Keil 链接的是 MicroLIB）或溢出时就会失败，并打印各部分大小。

预期结果，先是 PCB 版构建（STM32F429），然后是 `-Discovery`（STM32F407）：

```
ok   HAL v1.8.6: 29 files compiled (0 with warnings from ST's code)
ok   link STM32F429VIT6 (100 vectors): flash 251912 of 2097152, SRAM 129652 of 196608 (66956 free, heap included), CCM 65320 of 65536 (216 free, stack 0x6000 included)
STM32F429xx, BOARD_DISCOVERY=0: 50 files, 0 failed, 0 with warnings

ok   HAL v1.8.6: 29 files compiled (0 with warnings from ST's code)
ok   link STM32F407VGT6 (91 vectors): flash 249288 of 1048576, SRAM 129636 of 131072 (1436 free, heap included), CCM 65320 of 65536 (216 free, stack 0x6000 included)
STM32F407xx, BOARD_DISCOVERY=1: 50 files, 0 failed, 0 with warnings
```

[architecture.md](architecture.zh-CN.md#6-memory) 中的 RAM 数据来自这一链接步骤。它们与 Keil 的数字接近但不完全相同（编译器不同，也没有 C 库）：闪存少几 KB，RAM 相差在几百字节以内。这不能替代 Keil 构建：armlink、分散加载文件本身和真正的启动代码只有在 Keil 中才会真正用到。

选项：

| 选项 | 作用 |
|---|---|
| `-Discovery` | 构建 STM32F407G-DISC1 版本（STM32F407VGT6），而不是 PCB 版本（STM32F429VIT6） |
| `-Only a.c,b.c` | 只编译这些固件文件：修改少数文件后做快速检查（不编译 HAL，不做链接检查） |
| `-Out <dir>` | `.o` 文件的输出文件夹（默认 `build\compile_check`，使用 `-Discovery` 时为 `build\compile_check_disco`），例如可同时检查两块板子 |
| `-Define <name=value>` | 额外的宏定义，例如 `-Define AB_TESTPOINTS=1`：打开[示波器测试点](testpoints.zh-CN.md)进行编译 |
| `-Cmsis <dir>` | 改用另一个包含全部 CMSIS 头文件的文件夹，而不是 `firmware/stm32/third_party/cmsis` |

即使脚本的输出被重定向（`*> 文件`、`| ...`），编译器消息也会被捕获，因此警告不会在日志中丢失。

## <a id="3-on-hardware-bring-up-checklist"></a>3. 硬件实测：上电调试检查清单

请按此顺序进行。每一步只依赖前面的步骤。全程保持调试 UART 打开（115200）。

遇到时序问题（咔嗒声、噼啪声、USB 干扰音频）时，打开示波器测试点进行编译：TP1 显示每次音频补充，TP2 显示 USB 中断。引脚、示波器设置以及读数的含义见 [testpoints.zh-CN.md](testpoints.zh-CN.md)。

驱动现在基于 STM32Cube HAL（[设计决策 D6](design_decisions.zh-CN.md#d6-drivers-on-the-stm32cube-hal)），而这个版本还没有在板子上运行过。请首先关注：启动日志（第 1 步：没有 `HAL_PCD_Init failed` / `HAL_HCD_Init failed`；第 2 步：`core 168000000 Hz`），**两个** I2S 端口上的音频（第 7 步和第 14–15 步：有线和蓝牙；出现 `E engine: rate ... not supported` 表示音频 PLL 没有锁定），SD 卡读取速度（第 6–8 步：MP3 播放时 `underruns 0`；HAL 版本估算为每个扇区约 330 µs，尚未实测），U盘枚举（第 27 步）以及 USB 键盘（第 28 步：主机模式现在由中断驱动）。

| # | 步骤 | 通过条件 |
|---|---|---|
| 1 | 电源、SWD、烧录 | Keil 下载成功（STM32F429 板选目标 AudioBuddy_PCB，STM32F407G-DISC1 选 Discovery）；UART 显示 `I stack: 0x6000 bytes in CCM, ok (needs 0x6000)` 和 `AudioBuddy v2.0 (Audio Buddy PCB, STM32F429VIT6) - type 'help'`（Discovery：`(STM32F407G-DISC1, STM32F407VGT6)`） |
| 2 | 时钟 | 启动日志显示 `core 168000000 Hz`；`time` 按真实秒数递增 |
| 3 | I2C | `i2c` 列出 0x1A（WM8960）和 0x3C（OLED） |
| 4 | 显示屏 | 显示启动画面；左边缘没有乱码（SH1106 与 SSD1306 的偏移差异） |
| 5 | 按键、旋钮 | 每次按键都有一次轻触振动；在播放界面上旋钮可改变速度 |
| 6 | SD 卡 | `ls` 列出文件；`/AUDIOBUDDY/config.ini` 被创建 |
| 7 | WAV，有线 | `play /test.wav`：耳机中声音干净；一分钟后 `status` 显示 `underruns 0` |
| 8 | MP3 | MP3 能播放；`status`：underruns 保持为 0（CPU 余量充足） |
| 9 | 速度 | 播放时转动旋钮：音高不变、无咔嗒声；0.5× 和 2.0× 下都能听清 |
| 10 | 扬声器 / 耳机插孔 | 拔出耳机 → 切到扬声器；插入 → 切到耳机 |
| 11 | 有线麦克风 | 菜单 → Voice memo（语音备忘录）；`/RECORD` 中的 WAV 听起来正常；尝试 `mic_source` 1 和 2 |
| 12 | 耳机按键 | 4 极耳机：单击 = 播放/暂停，双击 = 停止 |
| 13 | 蓝牙模块 | 启动日志显示 `bt: module ready: <version>`；`status` 显示模块版本和 `errors 0/0`；然后完成 [bt_module.md](bt_module.zh-CN.md) 第 7–8 节中的上电调试和 7 项检查 |
| 14 | A2DP | 配对耳机（按住 BT）：播放音乐；耳机按键可用（`bt log on` 显示模块报告的内容）；双击停止 |
| 15 | HFP + 麦克风 | 双击 BT（语音模式）：日志中出现 `+HFPAUDIO=1`；Voice memo（语音备忘录）以正确音高录下耳机麦克风（16 ↔ 48 kHz 转换正常） |
| 16 | 练习 | 播放语音，按 PRACTICE，正确复述 → 高分；说错一个词 → 该词被标出 |
| 17 | BLE 手表 | 在 Chrome 中打开 `tools/ble_remote/index.html`：连接、控制播放、状态更新 |
| 18 | 振动定时器 | 间隔 1 min：每分钟振动一次，设备关机时也是如此 |
| 19 | 电源 | 关机/开机后保持播放位置；用电表检查关机电流 |
| 20 | 耐久性 | 通过蓝牙播放 MP3 一小时：无欠载、无断连、无复位 |
| 21 | 字幕 | 复制 `x.mp3` + `x.srt`（再试一次 `.lrc`）：字幕行按时出现，PREV/NEXT 按行跳转，控制台上的 `sub` 显示字幕条目数 |
| 22 | 间隔模式 | 旋钮三击：播放器在每个短语后暂停，*Repeat now*（现在跟读）倒计时，然后继续播放；PLAY 跳过暂停 |
| 23 | A-B / 按行练习 | 设置 A-B，按 PRACTICE：标题显示 `A-B`；在有字幕的文件上标题显示 `Line`，并显示文本 |
| 24 | 语调 | 用上扬的结尾说一个疑问句，再用下降的结尾说一遍：在结果界面按 MENU 显示两条曲线，第二次显示 "Ending: should rise"（结尾：应上扬） |
| 25 | 复习 | 设置时钟，让一个短语失败、另一个通过：MENU → Review（复习）把失败的那个列在最前；选择它会打开该文件并练习该短语 |
| 26 | 手机端结果 | 网页遥控器已连接：每次尝试后 *Last practice result*（上次练习结果）卡片更新；Gap mode / Review / Words-melody（间隔模式 / 复习 / 单词-语调）按钮可用 |
| 27 | U盘 | 接上线缆时 `status` 显示 `usb: vbus 1`；在计算机上：驱动器在 2 s 内出现（界面显示 *USB drive*）；复制一个 50 MB 的 MP3，计时，并比较文件（Windows `fc /b`，Linux `cmp`）；弹出 → 提示 *Ejected*（已弹出），设备可播放新文件。在 Windows、macOS 和 Linux 上重复；不弹出直接拔出 → 卡归还设备；墙插充电器不会中断播放；`usb_drive 0` → 仅充电 |
| 28 | USB 键盘 / 鼠标 | 完成 [usb_keyboard.md 第 9 节](usb_keyboard.zh-CN.md#9-bench-checks-to-do-nothing-below-has-been-run-yet)中的 16 项检查，先在 Discovery 板上做（无需新硬件）：键盘、鼠标和无线接收器在 1 s 内被识别；每个按键的作用与键位图一致；插拔 20 次无卡键；集线器或 U盘被拒绝；1 A 负载测试会关断 5 V。PCB：`i2c` 还应列出 0x60（TUSB320）；MCU 保持在复位状态时仍能充电；接上键盘时测量电池电流 |

将结果（以及测得的电流）记录在提交信息中，或记录在 `hardware/README.md` 中。
