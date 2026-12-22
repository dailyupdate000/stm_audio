[English](bt_module.md) | 简体中文

# <a id="the-bluetooth-module-feasycom-fsc-bt1036c"></a>蓝牙模块：Feasycom FSC-BT1036C

Audio Buddy 2.0 使用 **FSC-BT1036C**，这是一款蓝牙 5.2 双模模块（经典蓝牙 + 低功耗蓝牙 BLE）。它**没有 Wi-Fi**。它取代了固件 1.1 及以前版本所用的 ESP32-WROOM-32E。

本页内容包括：

* 模块的功能及其连接方式；
* 固件使用的 AT 指令及其原因；
* 文档**没有**承诺、必须在第一块板上验证的内容（第 7 节）；
* 逐步上电调试（bring-up）流程。

数据手册位于 [`docs/datasheets/`](datasheets/README.zh-CN.md)。诸如 "AT 3.1.30" 的章节编号指 `FSC-BT1036_AT_command_set_r6.2.pdf`。"Guide 4.3" 指中文应用指南 `FSC-BT1036_application_guide_CN_r6.2.pdf`。本页是我们所用部分的英文摘要（此处为其中文译本）。

驱动：[`firmware/stm32/src/drv/bt_module.c`](../firmware/stm32/src/drv/bt_module.c) / `.h`。
手机和手表协议：[`ble_gatt.md`](ble_gatt.zh-CN.md)。

## <a id="1-why-this-module"></a>1. 为什么选用这款模块

| 需求 | FSC-BT1036C |
|---|---|
| 无 Wi-Fi | 仅蓝牙（BR/EDR + BLE 5.2） |
| 将音乐**发送到**耳机 | A2DP **信源（source）**（SBC） |
| 耳机麦克风 | HFP **音频网关（audio gateway）**（即手机所扮演的角色） |
| 耳机按键 | AVRCP 目标端（target）、HFP（见第 7 节） |
| 智能手表 / 手机遥控 | BLE GATT 服务器，"transparent"（透传）服务 FFF0 |
| 向 STM32 传输数字音频 | I2S，从模式，48 kHz 16 bit |
| 无需编写第二套固件 | Feasycom 固件，通过 UART 上的 AT 指令控制 |
| 小尺寸、低功耗 | 13 × 26.9 × 1.8 mm，流传输时约 6 mA（数据手册），3.3 V |

ESP32 需要自己的 ESP-IDF 固件工程（`firmware/esp32_bt`，现已删除）、第二套工具链和第二道烧录步骤。使用 FSC-BT1036C 后，**全部**代码都在 Keil 工程中。模块在每次启动时由 STM32 进行配置。其设置保存在模块的闪存中，驱动在每次启动时检查这些设置。

曾考虑过的替代方案：[`design_decisions.md`](design_decisions.zh-CN.md)。

## <a id="2-wiring"></a>2. 接线

![原理图第 4 页](../hardware/drawings/schematic_bt_ui.svg)

| BT1036C 焊盘 | 信号 | STM32 | 说明 |
|---|---|---|---|
| 33 | VDD | +3V3 | 3.1–4.35 V。在焊盘附近放置 10 µF + 100 nF |
| 1, 22, 32, 50, 52 | GND | GND | 全部都要接 |
| 8 | RESET (P15) | PC0 (PCB) / PD8 (Discovery) | 低电平 ≥ 15 ms = 复位。10 kΩ 上拉电阻 R14 |
| 14 | UART_RX | PA2 USART2_TX | AT 指令，115200 8N1 |
| 13 | UART_TX | PA3 USART2_RX | 应答和事件（DMA 环形缓冲区） |
| 15 | UART_CTS | PA1 USART2_RTS | 流控（仅 PCB） |
| 16 | UART_RTS | PA0 USART2_CTS | 流控（仅 PCB） |
| 4 | I2S_BCLK | PC10 I2S3_CK（经 33 Ω R33） | STM32 为主机 |
| 7 | I2S_WS | PA15 I2S3_WS（经 33 Ω R34） | 48 kHz |
| 5 | I2S_DI | PC12 I2S3_SD | 音频**送往**耳机 |
| 6 | I2S_DO | PC11 I2S3ext_SD | 耳机**麦克风**送往 STM32 |
| 39 | +5V | – | 悬空 |
| 37, 38 | 第二路 UART 焊盘 | – | 悬空 |
| 51 | EXT_ANT | – | 悬空：使用 PCB 天线 |
| 9, 17, 18, 其他 | MCLK, LED, STATUS, NC | – | 悬空 |

* **天线。** 将天线一端放在板边，其下方任何层都不得有铜（禁布区 x 57–65 mm，见 `hardware/drawings/pcb_top_placement.svg`）。在订购 PCB 之前，请对照数据手册中的机械图核对天线端的位置。
* **流控。** 数据手册（4.5.1）建议使用 RTS/CTS，并警告模块缓冲区溢出时可能崩溃。PCB 上已连接流控。在 STM32F407G-DISC1 上，PA0 是蓝色用户按键，因此那里 `BT_FLOW_CONTROL` 为 0。驱动任何时候最多只有一条指令在执行中（每条最多约 350 字节），从而把风险降到很低。尽管如此，测试期间请不要按蓝色按键。
* **Discovery 接线**（模块装在转接板上）：信号相同，RESET 使用 PD8。I2S 连线尽量短（小于 10 cm），并在 BCLK 旁边加一根 GND 线。

## <a id="3-settings-stored-in-the-module-checked-at-every-start"></a>3. 保存在模块中的设置（每次启动都检查）

| 指令 | 值 | 含义 | 手册 |
|---|---|---|---|
| `AT+PROFILE=339` | 1 + 2 + 16 + 64 + 256 | SPP、GATT 服务器、**HFP-AG**、**A2DP 信源**、**AVRCP 目标端**。该值改变时模块会自行重启 | AT 3.1.12, Guide 4.3 |
| `AT+I2SCFG=3` | bit 0 使能，bit 1 从模式，bit 2 = 0：48 kHz、标准 I2S、16 bit | 模块为 I2S 从机；时钟由 STM32 产生 | AT 3.1.6 |

如果读回的值（`AT+PROFILE`、`AT+I2SCFG`）不同，驱动会设置该值、重启模块并再次检查，最多 3 次。之后无论结果如何都继续运行，并记录一次错误。

然后，每次启动时（这些设置不保存，或重复发送无害）：

| 指令 | 原因 |
|---|---|
| `AT+HFPSR=48000` | 语音（HFP）音频在 I2S 上也使用 48 kHz，因此 I2S 时钟永不改变 |
| `AT+HFPCFG=1` | bit 0：断线后重连。bit 1 = 0：**不做回声消除**（练习功能需要原始人声） |
| `AT+AUTOCONN=0` | 由 STM32 决定何时连接（设置项 `bt_auto_connect`） |
| `AT+TPMODE=0` | 关闭吞吐量模式（throughput mode）：手机应用连接期间 AT 指令仍然可用 |
| `AT+NAME=<name>,0` / `AT+LENAME=<name>,0` | 经典蓝牙和 BLE 名称，取自设置项 `bt_name`，不带 "-XXXX" 后缀 |
| `AT+A2DPSTAT`, `AT+HFPSTAT`, `AT+GATTSTAT` | 读取当前状态，然后发出 `BT_EVT_READY` |

## <a id="4-using-the-module"></a>4. 使用模块

### <a id="connecting-a-headset"></a>连接耳机

| 用户操作 | 指令 | 模块发出的事件 |
|---|---|---|
| 长按 BT 键：**配对** | `AT+SCAN=1`（经典蓝牙设备，12.8 s） | `+SCAN=<i>,<rssi>,<type>,<MAC>,<name>,<class>` …，然后 `+SCAN=E` |
|  | 驱动选出主设备类别（major class）为 4（音频/视频）且信号最强的设备，然后发送 `AT+A2DPCONN=<MAC>` | `+A2DPSTAT=2` → `3`，`+A2DPDEV=<MAC>,<name>`，通常还有 `+HFPSTAT=3`、`+AVRCPSTAT=…` |
| 单击 BT 键：**上次的耳机** | `AT+A2DPCONN`（不带地址 = 上次的设备，AT 3.3.2） | 同上 |
| A2DP 连接 2.5 s 后 HFP 仍未连接 | `AT+HFPCONN=<MAC>` | `+HFPSTAT=3` |
| 断开连接 | `AT+AUDROUTE=0`, `AT+DSCA` | `+A2DPSTAT=1`, `+HFPSTAT=1` |
| 忘记全部 | 另外发送 `AT+PLIST=0` | – |

设备类别（Class of device）：在 `240404` 中，主设备类别为 `(0x240404 >> 8) & 0x1F = 4`，表示音频/视频。手机（2）、计算机（1）及其他类别会被跳过。

### <a id="music-and-voice-the-audio-route"></a>音乐和语音：音频路由

连接后，模块**不会**自行启动任何音频（Guide 4.3）。驱动通过 `AT+AUDROUTE` 请求音频：

| 模式 | 指令 | 耳机 | 事件 |
|---|---|---|---|
| 音乐（A2DP） | `AT+AUDROUTE=1` | 立体声音乐，**无麦克风** | `+A2DPSTAT=5`（流传输中），`+PLAYSTAT=1` |
| 语音（HFP） | `AT+AUDROUTE=2` | 单声道语音 + **麦克风** | `+HFPAUDIO=1` |
| 关闭 | `AT+AUDROUTE=0` | – | `+A2DPSTAT=4` / `+HFPAUDIO=0` |

切换模式时，驱动会先发送 `AT+AUDROUTE=0`，与指南中的做法一致。练习功能会切换到语音模式（它需要麦克风）。普通播放使用音乐模式。双击 BT 键可手动在两者之间切换。

某些固件版本还会报告 `+AUDMODE=<n>`。AT 手册 6.2 中没有列出该事件，因此驱动不依赖它。驱动会记住自己请求的路由，并在收到 `+AUDMODE` 时将其纳入考虑。

### <a id="audio-format-on-i2s"></a>I2S 上的音频格式

送入模块的始终是 48 kHz、16 bit 立体声、Philips I2S 格式：

* 音乐：音频引擎以 48 kHz 运行。模块为耳机进行 SBC 编码。
* 语音 / 练习：练习流水线以 16 kHz 运行。在 DMA 中断中，`audio/rate3.c` 将送往模块的音频从 16 → 48 kHz 转换，并将麦克风音频从 48 → 16 kHz 转换（48 抽头 FIR，镜像抑制 ≥ 81 dB）。模块本身再转换为耳机的语音采样率（8 kHz CVSD 或 16 kHz mSBC）。
* 麦克风取自 I2S_DO 的**左**声道时隙。

### <a id="phone--watch-remote-ble"></a>手机 / 手表遥控（BLE）

模块的 GATT 服务器提供 "transparent"（透传）服务：

| UUID | 方向 | 用途 |
|---|---|---|
| `FFF0` | – | 服务 |
| `FFF2` | 写，手机 → 模块 | 以 `+GATTDATA=<len>,<bytes>` 的形式到达 STM32 |
| `FFF1` | 通知（notify），模块 → 手机 | 由 STM32 通过 `AT+GATTSEND=<len>,<bytes>` 发送（1–492 字节） |

`+GATTSTAT=3` 表示手机已连接。Audio Buddy 通过这条通道发送简短的文本消息：[`ble_gatt.md`](ble_gatt.zh-CN.md)。

## <a id="5-how-the-driver-works"></a>5. 驱动的工作原理

```
 USART2 RX (DMA ring 1 KB) -> line assembler -> "OK" / "ERRnnn"  -> finishes the command in flight
                                     |          "+XXX=..."        -> state, events to app.c
                                     +-- "+GATTDATA=<n>," : next n bytes -> remote message decoder
 queue (1 KB, CCM) -> one command at a time -> USART2 TX (interrupt ring) -> wait for OK/ERR (2 s)
```

（图示：USART2 接收（1 KB DMA 环形缓冲区）→ 行拼装器 → "OK" / "ERRnnn" 结束当前执行中的指令；"+XXX=..." 更新状态并向 app.c 发送事件；"+GATTDATA=<n>," 之后的 n 个字节交给遥控消息解码器。指令队列（1 KB，位于 CCM）→ 每次一条指令 → USART2 发送（中断环形缓冲区）→ 等待 OK/ERR（2 s）。）

* **非阻塞。** `bt_poll()` 在主循环中运行。没有任何代码会等待模块。
* **同一时刻只有一条指令在执行。** 只有在收到 `OK`、`ERRnnn` 或 2 s 超时之后才发送下一条指令。`bt_errors()` 统计 ERR 应答和超时次数。
* **重启。**
  * 发送 `AT+PROFILE` 或 `AT+REBOOT` 后，驱动等待 2.5 s。发出复位脉冲后等待 1.2 s。
  * 意外收到 `+PWRSTAT=1`（模块自行重启）时：先等待，再重新配置。手册说明模块启动期间不要发送指令。
  * 25 s 内未收到任何数据时：发出复位脉冲并重新配置。驱动每 10 s 轮询一次 `AT+GATTSTAT`，因此能发现无响应的模块。
* **手机数据**分段到达（每次 BLE 写入对应一条 `+GATTDATA`）。遥控解码器将它们拼接起来，直到遇到 `;`。

## <a id="6-headset-buttons"></a>6. 耳机按键

| 用户操作 | 模块报告的内容 | Audio Buddy 的动作 |
|---|---|---|
| 音乐流传输时按播放/暂停 | 耳机发送 AVRCP 暂停 → `+PLAYSTAT=2`，`+A2DPSTAT=4` | 视为按键 → 交给单击/双击检测器：按 1 次 = 播放/暂停 |
| 在 0.6 s 内再按一次（双击设置值 + 0.25 s 无线延迟） | `+PLAYSTAT=1`，`+A2DPSTAT=5` | 按 2 次 = **双击 = 停止**（与手机上一样） |
| 练习时（语音模式）按键 | 耳机结束"通话" → `+HFPAUDIO=0` | 挂断键：按 1 次 = 播放/暂停，按 2 次 = 停止。0.6 s 后重新打开语音链路，因为练习仍需要麦克风 |

AT 手册中，模块处于信源模式时**没有**"按键按下"事件。手册所记录的是按键引起的*状态变化*。因此，驱动把并非由自己请求的暂停、恢复或语音链路关闭（即过去 1.5 s 内我们没有发送 `AT+AUDROUTE`）视为一次按键。音量键改变的是耳机自身的音量，不会上报。

## <a id="7-not-promised-by-the-documentation-check-on-the-first-board"></a>7. 文档未作承诺：须在第一块板上验证

以下几点无法从 Feasycom 的公开文档中得到确认。在订购 PCB 之前，请用 FSC-BT1036 评估板测试，或咨询 Feasycom 技术支持。

| # | 问题 | 为什么重要 | 如何检查 |
|---|---|---|---|
| 1 | 当 `AT+I2SCFG=3` 时，I2S_DI（焊盘 5）是否是 A2DP/HFP **发送**的音频源？ | 送往耳机的音频 | `bt at AT+AUDROUTE=1`，播放一个文件：能听到吗？ |
| 2 | 语音模式下，耳机麦克风是否从 I2S_DO（焊盘 6）左声道时隙输出？ | 通过蓝牙练习 | `bt hfp`，录一段语音备忘录，回放收听 |
| 3 | 在没有进行中电话的情况下，`AT+AUDROUTE=2` 能否打开语音链路？ | 通过蓝牙练习 | `bt hfp` 之后出现 `+HFPAUDIO=1` |
| 4 | 信源模式下，耳机按键会引起哪些事件？ | 播放/暂停，双击 = 停止 | `bt log on`，按下按键，查看日志 |
| 5 | 固件是否发送 `+AUDMODE`？ | 无影响（可选） | `bt log on` |
| 6 | A2DP 使用哪种编解码器（只有 SBC？） | 音质 | `+CODEC=` 事件（AT 4.1.5） |
| 7 | `AT+I2SCFG=3` 是否在音乐和语音**两种**路由下都保持 48 kHz？ | 固定 48 kHz 的设计 | 用示波器测量 WS，或听是否有音高错误 |

如果（4）显示有专门的按键事件，把该行添加到 `bt_module.c` 中的 `k_key_lines[]`：只需一行代码。如果（1）–（3）不成立，后备方案是使用模块的模拟线路输入（MIC 焊盘）和 WM8960 的线路输出。这属于硬件改动，详见 [`roadmap.md`](roadmap.zh-CN.md)。

## <a id="8-bring-up-step-by-step"></a>8. 逐步上电调试

控制台：调试 UART，115200（PCB 上为 J2，Discovery 板上为 PB6/PB7）。

1. 只给模块上电。测量焊盘 33 上是否为 3.3 V，RESET 是否为高电平。
2. 启动固件。日志应显示 `bt: module ready: <version>`（即 `+VER=` 的文本，例如 `FSC-BT1036-…`）。
   如果没有，运行 `bt log on` 和 `reboot`。然后检查 TX/RX（是否交叉？）、波特率和 RESET。
3. `bt at AT+PROFILE` 应返回 `+PROFILE=339`。`bt at AT+I2SCFG` 应返回 `+I2SCFG=3`。
4. 让耳机进入配对模式，长按 BT。日志显示若干 `+SCAN=` 行，然后是 `+A2DPSTAT=3`。OLED 显示耳机名称。
5. 播放一个文件。应能在耳机中听到（第 7 节检查 1）。
6. `bt hfp`，然后开始练习。语音链路打开（`+HFPAUDIO=1`）。说话：电平条随之变化（检查 2 和 3）。
7. `bt log on`，然后按耳机按键一次和两次（检查 4）。
8. 打开 `tools/ble_remote/index.html`，连接 "AudioBuddy"。状态随即显示。从手机上更改播放速度。
9. 填写 [`testing.md`](testing.zh-CN.md) 中的上电调试表格。

### <a id="updating-the-modules-firmware"></a>更新模块固件

Feasycom 通过模块 UART，使用其 PC 工具更新模块固件。在控制台输入 `bt bridge`：此后 STM32 会在调试 UART 与模块 UART 之间转发字节，直到下一次复位。将 PC 工具连接到调试 UART 的 COM 口即可。另一种方法是：让 STM32 保持在复位状态（SWD 复位或复位按键，使其引脚处于浮空状态），然后通过 J7 测试排针（GND、模块 TX、模块 RX、RESET）使用 3.3 V USB-UART 适配器。

## <a id="9-console-commands"></a>9. 控制台命令

| 命令 | 作用 |
|---|---|
| `bt pair` / `bt last` / `bt off` / `bt forget` | 与 BT 菜单相同 |
| `bt a2dp` / `bt hfp` | 音乐模式或语音模式 |
| `bt at <command>` | 发送任意 AT 指令；应答显示在日志中（会打开日志） |
| `bt log on` / `bt log off` | 打印模块发出的每一行 |
| `bt bridge` | PC ↔ 模块 UART 透传（复位后退出） |
| `status` | 模块版本、连接状态、错误计数 |
