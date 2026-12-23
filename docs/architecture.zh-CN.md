[English](architecture.md) | 简体中文

# <a id="architecture"></a>架构（Architecture）

本固件运行于 STM32F4（PCB 上为 STM32F429VIT6，Discovery 原型板上为 STM32F407VGT6；两者共用同一套源码），另配一个纯蓝牙模块（Feasycom
FSC-BT1036C，无 Wi-Fi），由 STM32 通过 AT 命令控制。本页介绍模块框图结构、执行线程、音频通路、
存储器，以及修改各项功能时应改动的位置。修改固件之前请先阅读本页。

## <a id="1-system"></a>1. 系统

```
                    +--------- STM32F429VI (PCB) / STM32F407VG (168 MHz, FPU) ----------+
 microSD --SPI1---> | FatFs -> source (WAV / MP3) -> resampler -> time-stretch -> gain  |
                    |                                                      |            |
 buttons, knob ---> | app (state, UI, practice, timer)             output FIFO          |
 USB (OTG_FS) <---> | USB drive (device) or keyboard / mouse (host)                     |
 OLED <---I2C1----- |                                        I2S2 DMA /   \ I2S3 DMA   |
 vibration <-TIM3-- |                                               v       v           |
                    +-----------------------------------------------|-------|-----------+
                                                                    |       |  + USART2 115200 (AT commands, events)
                                                          WM8960 codec      FSC-BT1036C (no Wi-Fi), I2S slave 48 kHz
                                                          HP jack / speaker  A2DP source  -> BT headset
                                                          mic (headset/MEMS) HFP AG (mic) <- BT headset
                                                                             AVRCP target <- headset keys
                                                                             BLE FFF0     <-> smartwatch / phone
```

* **STM32F429**（PCB）或 **STM32F407**（Discovery）承担全部音频处理：
  解码、变速、混音、录音以及对比。它还负责运行
  用户界面和设置。两者均以 168 MHz 运行同一份代码；二者的差异见
  [第 6a 节](#two-chips)。
* **FSC-BT1036C** 使用 Feasycom 自己的固件运行蓝牙协议栈：
  无需另外编写第二套固件。它通过 I2S3（固定 48 kHz）接收
  要发送给耳机的 PCM（A2DP/SBC 或 HFP 语音），并回传
  耳机麦克风的音频（HFP）。STM32 通过 USART2 发送 AT 命令并
  接收事件（连接状态、音频流状态、手机/手表数据）。驱动程序：
  `drv/bt_module.c`。模块指南：[bt_module.md](bt_module.zh-CN.md)。手机/手表
  消息：`shared/remote_protocol.h`。为何选用此模块：
  [design_decisions.md](design_decisions.zh-CN.md)。
* **WM8960** 负责有线通路：耳机或 4 极耳麦（带麦克风和
  按键）、扬声器，以及板载 MEMS 麦克风。
* **USB（OTG_FS，PA11/PA12）**：线缆另一端连接电脑时，microSD 卡
  会变成一个 U盘（大容量存储，Bulk-Only + SCSI）。见下文
  [U盘](#usb-drive)。

## <a id="2-source-tree"></a>2. 源码目录

```
firmware/stm32/src/
  main.c            init, main loop call, fault handlers
  board/            board.h = ALL pins and clocks (PCB and Discovery variants), board_init (HAL_Init first),
                    stm32f4xx_hal_conf.h (which HAL modules are on, HSE 8 MHz)
  sys/              clock (PLL, PLLI2S table), systime (HAL tick ms + DWT us), debug (UART log, assert)
  drv/              drivers on the STM32Cube HAL: i2s_audio (full-duplex DMA), sdcard (SPI) + diskio,
                    i2c, bt_module (AT command driver: UART DMA RX / IRQ TX, queue, parser), periph (ADC, encoder,
                    vibration PWM, LED), rtc (calendar + wake-up),
                    usb_otg (OTG_FS device, HAL_PCD), usb_std (descriptors, EP0 requests),
                    usb_msc (Bulk-Only Transport + SCSI over the SD card),
                    usb_port (port role, 5 V, TUSB320), usb_host (OTG_FS host, HAL_HCD),
                    usb_hid (keyboard / mouse enumeration and reports; portable)
  bsp/              chips: wm8960, oled (SSD1306/SH1106), font5x7, vibra (patterns)
  audio/            wav, mp3_reader (minimp3), source (either), resampler, timestretch (WSOLA),
                    ringbuf, audio_engine (the pipeline), recorder (mic -> WAV + features),
                    subtitle (.srt/.vtt/.lrc index + lookup)
  practice/         fft, features (log-mel + YIN pitch), vad (+ live phrase tracker), dtw, compare,
                    intonation (melody score, sentence ending), review (Leitner review list)
  app/              app (input map, events, power), ui (screens), practice (state machine),
                    settings (config.ini), files (browser), vibtimer, click (click/double/long), console
  port/             platform.h (AB_CCM, HOST_BUILD), afile.h + afile_fatfs.c (file layer)
firmware/stm32/third_party/
  cmsis/            CMSIS core + STM32F4 device headers (ST v2.6.12)
  stm32f4xx_hal_driver/  STM32Cube HAL v1.8.6 (ST, BSD-3-Clause, unchanged; 29 .c modules used)
  fatfs/, minimp3/  file system, MP3 decoder
shared/remote_protocol.h phone / watch messages (BLE), used by the firmware and documented for app makers
```

分层：`app → practice/audio → drv/bsp → sys → STM32Cube HAL → CMSIS`。
`board.h` 中的引脚仍写成 `GPIOx, n` 对；`AB_GPIO_PORT()` / `AB_GPIO_MASK()` /
`AB_GPIO_NUM()` 把它们转换为 HAL 参数，因此驱动直接调用 `HAL_GPIO_*`。
`audio/` 和 `practice/` 中的模块
不直接访问硬件。它们通过 `afile.h` 访问文件，
用普通缓冲区存放采样数据，因此同一份代码可以在 PC 上编译，
用于单元测试和 `tools/abtool`（`HOST_BUILD`，`tests/host/afile_stdio.c`）。

## <a id="3-execution-model"></a>3. 执行模型

没有 RTOS。只有一个主循环和少量短小的中断：

| 上下文 | 优先级 | 工作内容 | 必须在此时间内完成 |
|---|---|---|---|
| DMA1 Stream3/2（I2S RX 半满/全满） | 1 | 将 DMA 半缓冲区复制到麦克风 FIFO，然后补充同一个 TX 半缓冲区：输出 FIFO → DMA 半缓冲区，欠载时输出静音 | 几 µs |
| DMA1 Stream4/7（I2S TX） | 2 | 只处理错误：全双工模式下 HAL 从 RX 流报告半满/全满 | |
| USART2 + DMA1 Stream5（蓝牙模块） | 5 | TX：发送后续字节（HAL_UART 中断）；RX 由循环 DMA 写入环形缓冲区，其中断只为 HAL 服务 | |
| OTG_FS（U盘或键盘） | 6 | 设备：HAL_PCD_IRQHandler，枚举（EP0），在 FIFO 与缓冲区之间复制批量传输数据包；主机：HAL_HCD_IRQHandler，通道和端口事件 | 每包几 µs |
| SysTick | 6 | `HAL_IncTick()`：毫秒计数器 | |
| USART1（调试） | 7 | TX 环形缓冲区，RX 字节（HAL_UART 中断） | |
| **主循环** | — | 其余所有工作 | — |

主循环（`app/app.c` 中的 `app_loop`，由 `main` 无限循环调用）：

```
engine_process()      decode + stretch until the output FIFO is full   (audio first)
usb_process()         cable / connect / USB mode; SCSI commands + SD access (msc_poll)
bt_poll()             module lines -> state / key / phone events; send the next queued AT command
poll_inputs()         every 2 ms: buttons -> click detector -> actions
practice_process()    practice state machine (record, analyse, result)
rec_process()         voice memo writer
engine_process()      again: keep the FIFO topped up
vibra_update(), vibration timer, battery, UI (one OLED page per pass), auto-off
```

规则：**主循环中任何一步的阻塞时间都不得超过输出 FIFO 能维持的时长**
（2048 帧 = 48 kHz 下 43 ms）。耗时任务会被拆分：OLED 每轮只刷新一
页，录音器按 4 KB 块写入。唯一的例外是
练习分析（`compare_run`，100–300 ms）。它在播放
暂停期间运行，并借用变速不变调缓冲区作为 DTW 工作区
（`engine_scratch()`）。播放恢复之前会重建该缓冲区。

欠载（DMA 需要数据时 FIFO 为空）会输出静音并计数：
控制台命令 `status` 会显示 `underruns`。麦克风 FIFO 溢出则计入
`mic overruns`。

## <a id="4-audio-path"></a>4. 音频通路

```
afile -> source_read()          int16 interleaved, file rate, 1-2 ch
      -> resampler              cubic Hermite; 4th-order Butterworth low-pass first when the rate goes down
      -> timestretch (WSOLA)    speed 0.5..2.0, pitch unchanged, bit exact (no delay) at 1.00
      -> gain + fade            volume, 10 ms fades on pause / seek (no clicks)
      -> mix beeps (UI)
      -> output FIFO -> DMA -> I2S2 (codec) or I2S3 (Bluetooth module; x3 to 48 kHz when the engine runs at 16 kHz)
      -> taps: phrase tracker (pause detection -> phrase list for PREV/NEXT/practice)
               reference features (practice: log-mel of what is played)
```

引擎采样率和 I2S 采样率取决于输出路由（两个 I2S 端口共用 PLLI2S）：

| 路由 | 引擎 | I2S | 原因 |
|---|---|---|---|
| 蓝牙音乐（A2DP） | 48000 Hz | 48000 Hz | 模块的 I2S 格式固定为 48 kHz（`AT+I2SCFG=3`） |
| 蓝牙练习 / 录音 | 16000 Hz | 48000 Hz | 特征在 16 kHz 下计算；`audio/rate3.c` 在 DMA 中断中进行 ×3 上变换（送往耳机）和下变换（耳机麦克风） |
| 有线练习 / 录音 | 16000 Hz | 16000 Hz | |
| 有线音乐 | 若 PLLI2S 能产生文件的采样率（8/16/22.05/32/44.1/48 kHz）则用文件采样率，否则用 44.1 kHz | 相同 | 常见情况下无需重采样 |

蓝牙 I2S 保持单一采样率，意味着在音乐与
练习之间切换时，永远不会重启模块的音频时钟。

更改路由或采样率时会停止 I2S、重新配置 PLLI2S 并重新启动，
然后对音源重新定位（seek），因此会出现短暂的静音。

算法说明见 [algorithms.md](algorithms.zh-CN.md)。

## <a id="5-practice-compare-with-the-original"></a>5. 练习（与原音对比）

```
practice_start  -> phrase = A-B range, else subtitle line, else phrase list entry around the
                   current position (docs/images/phrase_choice.svg); review list: stored range
LISTEN          play phrase (voice mode 16 kHz); ref feature tap fills s_ref[] (log-mel, 20 ms hop)
YOUR TURN       beep + VIB_DOUBLE, mic on (HFP for BT headsets)
RECORD          recorder: mic -> WAV on SD + s_user[] features; stops after end_silence_ms of silence
ANALYZE         compare_run(s_ref, s_user): VAD trim -> normalise -> time-normalise -> banded DTW
                -> per-frame cost -> adaptive threshold -> segments (MISMATCH / MISSING / EXTRA) -> score
                -> intonation_analyse: pitch along the DTW path -> melody score + ending
                -> stats.csv line, 'R' message to the phone app (AT+GATTSEND, see ble_gatt.md)
RESULT          UI shows score, timeline, segments, or the melody view (MENU);
                replay ref segment (seek + stop_at), replay own attempt
```

特征是实时计算的（两个方向都是），因此无需对音频
再做第二遍处理，分析处理的是约 1 KB/s 的特征数据，而不是
32 KB/s 的 PCM。

## <a id="6-memory"></a>6. 存储器

| 芯片 | 闪存 | SRAM（可用于 DMA） | CCM（仅 CPU 可访问） |
|---|---|---|---|
| STM32F429VIT6（PCB） | 2 MB | 192 KB | 64 KB |
| STM32F407VGT6（Discovery） | 1 MB | 128 KB | 64 KB |

以下数据由 `tests/target/compile_check.ps1` 的链接步骤测得（见
[testing.md](testing.zh-CN.md)；zig / ld.lld，与 Keil 的数字接近但不完全相同）。
由于代码相同，两种芯片的数字几乎一样：

| 区域 | 已用 | 主要占用者 |
|---|---|---|
| 闪存 | PCB 上约 246 KiB（251 912 B），共 2048；Discovery 板上约 243 KiB（249 288 B），共 1024 | 代码、STM32Cube HAL（约 31 KB）、minimp3 查找表、字库 |
| SRAM | 126.6 KiB（129 652 B，含 0.5 KB 堆）：PCB 上 192 中剩余约 65.4 KiB（66 956 B），Discovery 板上 128 中剩余 1436 B | audio_engine（音源/解码器、变速不变调、麦克风 FIFO 16 KB（8192 个采样）、输出 FIFO、各级缓冲区）、compare 9 KB、I2S DMA 缓冲区 7.5 KB、字幕 `sub_t` 5.2 KB、录音器 4.7 KB、蓝牙驱动 2.7 KB（UART DMA 环形缓冲区 1 KB、TX 环形缓冲区 0.5 KB、行缓冲区和消息缓冲区）、U盘 2.3 KB（2 KB 扇区缓冲区）、USB 键盘状态 0.6 KB、HAL 句柄（2 个 I2S、5 个 DMA、2 个 UART、SPI、I2C、ADC、2 个定时器、RTC） |
| CCM | 39.8 KiB + 24 KiB 栈，共 64（剩余 216 B） | 带音高字节的练习特征数组（32 KB）、所练句子的单词 0.4 KB、复习列表 2.1 KB、FFT 表（3.6 KB）、蓝牙命令队列 1 KB、USB 键盘描述符和报告缓冲区 0.4 KB、HAL 的 USB 设备 / 主机句柄（一个 union，1.2 KB；OTG_FS 没有 DMA）、栈 |

（字节数为编译检查的链接步骤打印的结果，v2.0 + U盘 + USB 键盘，
基于 STM32Cube HAL。以 Keil
映射文件（`keil/Listings/<target>/AudioBuddy.map`）为准。）

规则：

* **DMA 缓冲区必须位于 SRAM 中。** `AB_CCM`（CCM）只用于仅 CPU 访问的数据。
* 栈为 24 KB，因为 minimp3 每帧要用 16.7 KB 的栈。
* DTW 回溯指针矩阵（16 KB）没有自己的内存。分析期间它借用
  变速不变调的输入缓冲区（`engine_scratch()`，
  `dtw_set_workspace()`）。在 PC 上它使用一个静态数组。
* 没有 `malloc`。所有内存都是静态分配的，因此编译输出能显示
  全部内存预算。
* PCB（STM32F429）还剩约 65 KB SRAM。Discovery 板
  （STM32F407）只剩约 1.4 KB，因此若某功能也必须在其上运行，就需要
  腾出空间。（控制台 `config` 命令已改为用 160 字节的栈缓冲区逐行打印，
  这为 HAL 腾出了 1.8 KB。）在增大任何东西之前，先考虑：
  USB 扇区缓冲区（`MSC_BUF_BYTES`，2 KB；1 KB 也能工作，只是稍
  慢）、
  字幕条目上限（`SUB_MAX_CUES`，每条 8 字节），或将 `sub_t` 移到
  CCM（允许，因为 SD 驱动不使用 DMA；但这样 CCM 就需要减小
  栈，只有在重新测量 minimp3 的最坏情况之后才安全）。

## <a id="6a-two-chips-stm32f429-pcb-and-stm32f407-discovery"></a><a id="two-chips"></a>6a. 两种芯片：STM32F429（PCB）和 STM32F407（Discovery）

PCB（硬件版本 rev 0.3）使用 **STM32F429VIT6**。Discovery 原型
沿用 STM32F407G-DISC1 板上的 **STM32F407VGT6**。同一套源码
可为两者编译。由 Keil 目标或编译检查的 `-Discovery` 开关
选择芯片。

| | STM32F429VIT6（PCB） | STM32F407VGT6（Discovery） | 出处 |
|---|---|---|---|
| 封装、引脚 | LQFP-100 | LQFP-100，**引脚编号和名称相同** | DS9405 figure 11 and table 10 vs. DS8626 |
| 此处使用的复用功能 | AF 编号相同 | AF 编号相同 | DS9405 table 12 (pp. 75–79) |
| 闪存 / SRAM / CCM | 2 MB / 192 KB / 64 KB | 1 MB / 128 KB / 64 KB | DS9405 figure 19 (p. 86); RM0090 2.3.1 (p. 68) |
| 所用时钟 | 168 MHz | 168 MHz | `sys/clock.c` |
| RM0090 中的 RCC 章节 | 6 (p. 151) | 7 (p. 214) | RM0090 rev 23 |
| CMSIS 头文件 | `stm32f429xx.h` | `stm32f407xx.h` | `third_party/cmsis`，ST v2.6.12 |
| Keil 器件 | STM32F429VITx | STM32F407VGTx | [keil_setup.md](keil_setup.zh-CN.md#4-project-settings-for-reference) |

代码中必须修改的地方：

* `sys/clock.c`：F429 的 `RCC_PLLI2SCFGR` 多了一个字段 PLLI2SQ
  （bits 27:24，SAI 时钟分频器）。向其写 0 属于 "wrong
  configuration"（错误配置）（RM0090 6.3.23, p. 205），因此代码将其保持为 4，即
  复位值：在 F429 上它以 `RCC_PERIPHCLK_PLLI2S` 和 `PLLI2SQ = 4` 调用
  `HAL_RCCEx_PeriphCLKConfig()`，因为 HAL 普通的 I2S 路径会让 Q = 0。
  在 F407 上这些位是保留位。
* `PWR_CR_VOS` 在 F407 上为一位，在 F429 上为两位。每种芯片的 CMSIS
  头文件都给出了正确的掩码，因此
  `__HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1)`
  在两者上都选择 scale 1（电压等级 1）。
* `board/board.h` 检查器件宏定义与电路板是否匹配，并设置
  `MCU_NAME`，控制台启动横幅会打印它。

**为何仍用 168 MHz？** F429 可以运行在 180 MHz，但 USB 需要来自同一 PLL 的精确
48 MHz（VCO / Q）。使用 HSE 8 MHz 时：在 168 MHz 下 336 MHz / 7 = 48 MHz。
在 180 MHz 下 VCO 为 360 MHz，而 360 / 7.5 不是合法的 Q 值。
168 MHz 也正是 F429 在电压等级 1 *不使用* over-drive（过驱动）时的上限
（RM0090 3.5.1, p. 80），因此无需过驱动时序。所以时序、
PLLI2S 音频表以及 5 个闪存等待周期（RM0090 p. 81, tables 11 and
12）在两种芯片上完全相同。

**（暂时）未使用：** F429 的 SAI、LCD-TFT 控制器、DMA2D 和 SDRAM
控制器（FMC）。它们的引脚在本板上已被占用：SAI1 block A
位于 PE2–PE6（按键），FMC 数据线位于端口 D（LED、
编码器、USB-C 控制），见 DS9405 table 12。

## <a id="6b-usb-drive"></a><a id="usb-drive"></a>6b. U盘

```
computer --USB FS--> OTG_FS IRQ -> HAL_PCD_IRQHandler -> callbacks (drv/usb_otg.c)
                       EP0: usb_std_setup() -> descriptors, SET_ADDRESS, SET_CONFIGURATION, ...
                       EP1 OUT/IN: packets <-> 2 KB buffer
                     main loop: msc_poll() (drv/usb_msc.c)
                       CBW -> SCSI command -> sd_read()/sd_write() 4 sectors at a time -> CSW
```

* **线缆检测**：VBUS 接到一个 GPIO（PCB：PA8，经 33k/82k 分压；Discovery：PA9），
  去抖 50 ms。仅在插入线缆时才给该外设上电，其
  D+ 上拉电阻仅在 `usb_drive = 1` 时才接通。
* **存储卡只有一个所有者。** FatFs 和电脑绝不能同时
  使用存储卡。当电脑配置设备时，应用程序把卡交出去
  （app.c 中的 `usb_enter()`：停止练习/录音/播放，保存
  位置和设置，卸载），并在弹出、拔线、长按 MENU
  或 3 s 内未完成配置时收回（`usb_leave()`：挂载，重新打开上次的
  文件）。充电器永远不会配置设备，因此仅充电不会
  停止播放。
* **SD 访问保留在主循环中**：中断只搬运 64 字节的
  数据包；`msc_poll()` 负责较慢的卡读写，每轮执行
  几步。主循环繁忙时枚举依然可以进行。
* **移除状态是粘滞的**（在 `sd_present()` 中）：一旦检测到卡槽为空，
  下次访问时会重新初始化存储卡，电脑会收到 SCSI
  "medium changed"（介质已更换）unit attention。
* 完整说明（含 RM0090 以及 `datasheets/` 中 USB / SCSI
  标准的页码引用）：[usb_drive.md](usb_drive.zh-CN.md)。
* 已在 PC 上用模拟主机和 RAM 盘测试（`tests/host/test_usb.c`）；
  HAL_PCD 驱动（`usb_otg.c`）目前仅经过编译和链接检查。

## <a id="6c-usb-keyboard-and-mouse-host-mode"></a><a id="usb-keyboard"></a>6c. USB 键盘和鼠标（主机模式）

```
OTG adapter + keyboard -> usb_port_poll(): host cable? (PCB: TUSB320 ID pin, Discovery: PA10)
                            -> charger off, boost on, 5 V switch on; usbh_start() (OTG_FS host mode)
                          usbh_port_poll(): attach, reset, speed            (drv/usb_host.c)
                          hid_poll(): enumerate, then poll the interrupt IN pipes   (drv/usb_hid.c)
                          app.c poll_usb_input(): key / button / wheel events -> virtual buttons
```

* **同一端口，两种角色**：`usb_port.c` 决定作为 U盘
  （设备）还是连接键盘（主机）。同一时间只运行其中一种。
* **传输由中断驱动，结果由轮询读取**：HAL_HCD 只能通过其中断处理函数工作，
  因此主机模式下 OTG 中断也是打开的（优先级 6，低于音频和蓝牙）；
  它搬运数据包，并报告每次传输的结果。`usb_port_poll()` 在每轮主循环中运行，
  `poll_usb_input()` 每 2 ms 运行一次；它们启动传输并读取结果。
  端口复位由驱动自己计时（60 ms，非阻塞），而不用会忙等的
  `HAL_HCD_ResetPort()`。主循环中没有任何阻塞操作。
* **按键变为设备按钮**：代表设备按钮的按键（Space =
  PLAY，……）送入各自的点击检测器，因此双击 = 停止的行为
  完全一样；其他按键则直接调用相应动作。
* **安全的默认值**：每个新增引脚的复位状态都对应 rev 0.1
  的行为（仅作受电端、充电、不输出 5 V）。
* `usb_hid.c` 不访问寄存器，已在 PC 上测试
  （`tests/host/test_hid.c`）；`usb_host.c`（HAL_HCD）和 `usb_port.c`
  目前仅经过编译和链接检查。
* 完整说明：[usb_keyboard.md](usb_keyboard.zh-CN.md)。

## <a id="7-bluetooth-module-stm32--fsc-bt1036c"></a>7. 蓝牙模块（STM32 ↔ FSC-BT1036C）

* USART2，115200 8N1，PCB 上带 RTS/CTS。纯文本 AT 命令，同一时间只有一条
  在执行。每条命令以 `OK` 或 `ERRnnn` 结束（2 s 超时）。
  模块还会随时发送事件，例如 `+A2DPSTAT=5`。
* 启动时驱动程序复位模块，检查已保存的设置
  （`AT+PROFILE=339`，`AT+I2SCFG=3`），设置其余项，然后上报
  `BT_EVT_READY`。详细信息和完整命令列表：[bt_module.md](bt_module.zh-CN.md)。
* I2S3（STM32 为主机，48 kHz 16 位立体声）双向传输音频。
  模块为从机。
* 耳机按键是从 STM32 未主动请求的音频流状态变化推断出来的
  （bt_module.md 第 6 节）。
* 手机/手表：BLE 透传服务 FFF0。带校验和的文本消息，
  发送用 `AT+GATTSEND`，接收为 `+GATTDATA`：[ble_gatt.md](ble_gatt.zh-CN.md)。
* 模块固件升级：控制台命令 `bt bridge` 会把 STM32
  变成 UART 桥，供 Feasycom 的 PC 工具使用。

## <a id="8-power"></a>8. 电源

* 关机 = STOP 模式（整板电流尚待测量）。进入之前会
  保存设置和播放位置，关闭编解码器电源，并让
  蓝牙模块保持复位（RESET 为低，这是其电流最低的状态；尚待测量）。
* 唤醒来自 PLAY 按键（EXTI）或 RTC 唤醒定时器（振动
  定时器事件）。开机须按住 PLAY 1 s（随后执行一次干净的复位）。
  RTC 唤醒后，如有到期的定时器事件，设备会振动，然后再次
  休眠。每次唤醒后 `clock_init()` 都会恢复 PLL。
* 空闲 `auto_off_min` 分钟后自动关机。电压低于 3.40 V 时保存状态
  并关机。

## <a id="9-where-to-change-what"></a>9. 修改位置速查

| 任务 | 位置 |
|---|---|
| 移动引脚 / 新电路板 | `board/board.h`（唯一位置），以及 `hardware/pinout.csv` |
| 新的按键动作 | `app/app.c` 中的 `on_player_button` / `on_practice_button` |
| 新的遥控命令（手表 / 控制台） | `shared/remote_protocol.h` 中的 `enum remote_cmd` → `app/app.c` 中的 `app_remote()` → `tools/ble_remote/index.html` 中的按钮 |
| 新的设置项 | `app/settings.c` 中的 `settings_t` + `settings_defaults()` + `k_keys[]`；可选：`app/ui.c` 中的 `k_set[]` |
| 新的界面 | `app/app.h` 中的 `SCR_*`，`app/ui.c` 中的 `draw_*` 及列表处理 |
| 新的文件格式 | `audio/source.c`（分发器）+ 一个与 `wav.c` 接口相同的读取器 |
| 对比算法调参 | `practice/compare.c` 中的 `cmp_default_config()`；用 `tools/abtool compare` 和 PC 测试验证 |
| 新的蓝牙模块命令 / 事件 | `drv/bt_module.c`（事件用 `on_line()`，命令用 `queue_cmd()`）；在 `tests/host/test_main.c` 的 `test_bt_module()` 中测试 |
| 振动模式 | `bsp/vibra.c` |
| 某个动作对应的键盘按键 / 鼠标按钮 | `app/app.c` 中的 `hid_key()` / `on_hid_event()`（[usb_keyboard.md 第 12 节](usb_keyboard.zh-CN.md#12-changing-the-code)） |
