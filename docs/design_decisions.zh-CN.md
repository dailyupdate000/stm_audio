[English](design_decisions.md) | 简体中文

# <a id="design-decisions"></a>设计决策

本文件记录系统 **为什么** 这样构建。修改架构前请先阅读。每一项都说明了决定了什么以及原因。

## <a id="d1-the-stm32f4-has-no-radio-a-bluetooth-only-module-no-wi-fi"></a>D1. STM32F4 没有射频：采用纯蓝牙模块，不用 Wi-Fi

STM32F4（PCB 上为 F429，Discovery 板上为 F407）没有蓝牙硬件。向耳机传输音频需要 **经典蓝牙**（A2DP 用于音乐，HFP 用于麦克风）。在当今的耳机上，仅靠 BLE 做不到：支持 LE Audio 的耳机仍然很少。

**要求（自 2.0 起）：模块不能带 Wi-Fi。** 固件 1.x 使用的是 ESP32-WROOM-32E，它带有 Wi-Fi + 蓝牙。

考虑过的方案：

| 方案 | 优点 | 缺点 |
|---|---|---|
| **Feasycom FSC-BT1036C（已选用，2.0）** | 仅蓝牙 5.2，无 Wi-Fi。A2DP **source（音源）**、HFP **audio gateway（音频网关）**、AVRCP target 以及 BLE 透传服务，全部包含在出厂固件中。I2S 从机。通过 AT 命令控制，因此 **不需要第二套固件**，所有东西都在 Keil 中编译。约 6 mA。13 × 26.9 mm | 固件闭源。部分行为没有文档说明（source 模式下的耳机按键事件、I2S 音源选择）：见 [蓝牙模块](bt_module.zh-CN.md) 第 7 节。单一来源（Feasycom） |
| Infineon CYBT-423060-02（CYW20721） | BT 5.0 双模，无 Wi-Fi，射频性能好，FCC/CE 认证 | 没有现成的 A2DP-source + HFP-AG 应用。我们必须在 ModusToolbox 中编写并维护第二套固件（与 ESP32 的缺点相同） |
| Microchip BM83 / IS2083 | 文档完善 | 为 *音箱和耳机* 设计（A2DP sink、HFP hands-free）：它不能作为向耳机 *发送* 音频的一方 |
| Qualcomm QCC30xx | 音质最好 | ADK 需签署 NDA，价格贵，需要自己的固件 |
| ESP32-WROOM-32E（1.x） | SDK 开放，灵活 | **带有 Wi-Fi**（更换的原因）。需要第二套 ESP-IDF 固件和工具链。约 250 mA |

因此：**所有应用逻辑都运行在 STM32（Keil）上**，FSC-BT1036C 是一个通过 UART 上的 AT 命令控制、音频走 I2S 的 "蓝牙调制解调器"。未文档化的要点列在 bt_module.md 第 7 节。在订购 PCB 之前，请先在评估板上验证它们。

## <a id="d2-a-bluetooth-headset-microphone-means-hfp-which-is-voice-quality"></a>D2. 蓝牙耳机麦克风意味着 HFP，即语音音质

A2DP 只能单向传输音频，即传到耳机。耳机的麦克风 **只能** 通过 HFP（SCO/eSCO 链路）使用，采样率为 16 kHz（mSBC）或 8 kHz（CVSD）。麦克风打开期间，播放也走同一条窄带链路。每部手机在播放音乐时接听电话都是这样工作的。

因此设备有两种蓝牙模式：
* **A2DP（音乐模式）**：立体声播放（以 48 kHz 送入模块，以 SBC 送到耳机），无耳机麦克风。`AT+AUDROUTE=1`。
* **HFP（练习模式）**：单声道语音播放和麦克风，用于跟读（shadowing）练习。`AT+AUDROUTE=2`。练习开始时固件自动切换模式，用户也可以强制选择模式（双击 BT 按键）。

模块的 I2S 在两种模式下都保持 **48 kHz**（`AT+I2SCFG=3`、`AT+HFPSR=48000`），因为更改其格式需要重启模块，而这会断开耳机。练习处理链工作在 16 kHz，因此 STM32 在 I2S 中断中进行 ×3 的采样率转换（`audio/rate3.c`，48 抽头 FIR）。

使用 **有线耳机**（3.5 mm TRRS）时，WM8960 编解码器可同时在两个方向上提供完整音质。

## <a id="d3-double-click--stop-follows-how-headsets-actually-send-buttons"></a>D3. "双击 = 停止" 遵循耳机实际发送按键的方式

* 蓝牙耳机在 A2DP 模式下发送 AVRCP 透传按键（PLAY / PAUSE / NEXT...），在 HFP 模式下发送 HFP 命令（接听、挂断、重拨）。
* FSC-BT1036C 作为 *source（音源）* 时，不会把这些按键作为事件上报。它上报的是按键造成的结果：音频流暂停或恢复（`+PLAYSTAT`、`+A2DPSTAT`），或语音链路关闭（`+HFPAUDIO=0`）。驱动把每一个并非 STM32 请求的此类变化转换为一次按键（[蓝牙模块](bt_module.zh-CN.md) 第 6 节）。
* 固件把 **在双击时间 + 0.25 s 内的两次按键** 视为双击 = 停止。额外的 0.25 s 用于覆盖无线延迟。
* 有些耳机会自行把双击转换为 NEXT，这种情况无法用此方法检测，因为之后没有音频流变化。请用你的耳机验证；设备自身的按键始终有效。
* 有线四段耳机的按键会短接麦克风线。STM32 用 `HS_BTN_SENSE` 上的 ADC 读取它，并交给同一个点击检测器处理。
* 设备自身的按键使用同一个检测器：单击、双击、长按。

一个点击检测器（`app/click.c`）处理所有输入，因此各处的行为一致。

## <a id="d4-speed-change-without-pitch-change-wsola"></a>D4. 变速不变调：WSOLA

波形相似叠加（Waveform-Similarity Overlap-Add，WSOLA）在时域运行，不需要 FFT，在 168 MHz Cortex-M4F 上处理 44.1 kHz 立体声约占 15 % 的 CPU，并且对语音（主要用途：语言和讲座练习）听起来很干净。范围为 0.50x–2.00x，步进 0.05。可以在音频播放时改变速度：新速度从下一个 20 ms 帧开始生效，不会产生咔嗒声。

相位声码器（phase vocoder）在复音音乐上效果更好，但需要约 4 倍的 CPU 和 RAM。接口（`timestretch.h`）允许以后替换成它。

## <a id="d5-comparing-the-users-speech-with-the-original-features--banded-dtw"></a>D5. 比较用户语音与原声：特征 + 带状 DTW

1. 语音活动检测（VAD）去除两端的静音。
2. 对数梅尔特征（20 个频带，25 ms 窗，20 ms 帧移，均值归一化）。这些特征不依赖音高，因此用户的声音可以与不同说话人的声音比较。
3. 全局速度比 = 去除静音后的用户长度 ÷ 去除静音后的参考长度。
4. **动态时间规整（Dynamic Time Warping）** 在经速度校正的对角线周围的带内运行。这可以同时处理整体和局部的速度差异。内存：每个单元 2 bit，位于一个 16 KB 的工作区中，该工作区在播放暂停时借用变速缓冲区（不单独占用 SRAM）。带宽为 n/6（0.3–2.4 s）；对最长的短语（12 s），带宽会缩小以适应内存，约为 ±1.1 s。
5. 路径上的代价被映射回 **参考时间**。超过自适应阈值的连续段成为 "错误片段"。路径中长的水平或垂直段表示 "遗漏" 或 "多余" 的语音。
6. 结果是 0 到 100 的分数以及最多 8 个片段（起止时间以 ms 计，类型）。它显示在 OLED 时间轴上，发送到智能手表，用户还可以重放每个错误片段（`RC_REPLAY_ERROR`）。

这不需要任何语言模型，因此可以在 MCU 上离线运行，并适用于任何语言。它能发现 "这部分听起来不一样"（读错词、发音错误、漏读或多读词）。它不识别单词。

## <a id="d6-drivers-on-the-stm32cube-hal"></a>D6. 驱动基于 STM32Cube HAL

*决定：* `drv/` 和 `sys/` 中的驱动使用 ST 的 **STM32Cube HAL**（stm32f4xx-hal-driver **v1.8.6**）。它们最初是基于 CMSIS 的寄存器级代码，后来应要求进行了转换，每个驱动都保留了其公共 API。仓库中只收录了 HAL 驱动组件，未作修改，位于 `firmware/stm32/third_party/stm32f4xx_hal_driver/`（约 3.8 MB，BSD-3-Clause，来自 github.com/STMicroelectronics/stm32f4xx-hal-driver 的 tag v1.8.6）。STM32CubeF4 v1.29.0 正是把这个版本与 `third_party/cmsis` 中已有的 CMSIS 器件头文件 v2.6.12 配套使用（ST 要求 CMSIS core、器件头文件和 HAL 的版本相互匹配）。不使用代码生成器（CubeMX）：配置文件是手写的 `firmware/stm32/src/board/stm32f4xx_hal_conf.h`。

*原因：*
* HAL 由 ST 维护和测试，并且广为人知：用过任何 STM32 项目的读者，认出 `HAL_I2C_Mem_Write()` 要比读懂一串寄存器写操作快得多。
* 代码更容易移植到其他 STM32 系列。
* 以前反对它的理由（"不需要下载 150 MB 的 Cube 软件包"）已不再成立：仓库中只有 3.8 MB 的驱动文件夹，因此项目仍然可以离线编译。

*代价：*
* 约 **+31 KB 闪存**，HAL 句柄约占 **2.6 KB RAM**（大小见 [测试，编译检查](testing.zh-CN.md#2-arm-compile-check-teststarget)）。Discovery 板（F407）只剩约 1.4 KB SRAM；为腾出空间，控制台 `config` 命令现在用一个 160 字节的栈缓冲区逐行打印，而不是使用一个 1800 字节的静态缓冲区。
* 几处行为差异：
  * 如果音频 PLL 在 HAL 的 2 ms 超时内没有锁定，`clock_set_audio_rate()` 返回 -1（以前：无限等待）。
  * I2C：总线卡死时，最多需要 25 ms（HAL 固定的忙标志等待时间）才返回 -1，以前约 2 ms。
  * SD 卡：每个 512 字节块一次 HAL 调用；估算（未实测）每读一个扇区约 330 µs，以前约 250 µs，仍远低于 44.1 kHz 立体声一个扇区所能播放的 2.9 ms。SPI 调用现在带有超时。
  * I2S 全双工：HAL 只从 RX DMA 流报告半满/全满，因此 TX 的补充数据移到了 RX 回调中，并且两者的优先级互换（RX 流为 1，TX 流为 2）。
  * USB 主机模式现在由中断驱动（OTG 中断，优先级 6），因为 HAL_HCD 只能通过其中断处理函数工作；以前是关闭中断、轮询运行（[USB 键盘](usb_keyboard.zh-CN.md)）。
  * 蓝牙 UART：接收出错后 HAL 会停止 RX DMA；驱动在 `bt_poll()` 中重新启动它。在 Discovery 板上（没有 RTS/CTS），模块在这段短暂间隙中发送的字节可能丢失。
* 在 HAL 没有相应函数、或只有阻塞式函数的地方，仍直接读写寄存器，每处都有注释说明原因：SCB 故障寄存器（`main.c`）、FPU 使能 `SCB->CPACR`（`clock.c`）、DWT 周期计数器（`systime.c`、`debug.c`）、读取 RCC BDCR 的一个位（`rtc.c`）、少数 OTG 内核步骤（`usb_otg.c`、`usb_host.c`：无需 25 ms 忙等即可强制模式、非阻塞的端口复位、强制停止通道）、I2S 预分频的安全网（`i2s_audio.c`），以及读一次 I2C DR 以丢弃残留字节（`i2c.c`）。
* 与寄存器级版本一样，尚未在硬件上测试。见 [测试](testing.zh-CN.md) 中的硬件调试检查清单。

## <a id="d7-sd-card-over-spi-not-sdio"></a>D7. SD 卡使用 SPI，而不是 SDIO

21 MHz 的 SPI 模式提供约 2 MB/s，是 44.1 kHz 立体声 WAV 所需速率（176 KB/s）的 10 倍以上。驱动约 300 行，而不是 1500 行以上。

## <a id="d8-vibration"></a>D8. 振动

板上一个硬币型 ERM 电机，由 MOSFET 以 PWM 驱动：强度和模式由软件设置。定时器由 RTC（LSE 晶振）驱动，因此在 STOP 模式下仍保持准确。每次提醒也会通过 BLE 发送到智能手表，因此手表应用可以在手腕上振动。

## <a id="d9-a-2-layer-pcb"></a>D9. 两层 PCB

*决定：* 2 层铜（原为 4 层）。顶层铜 = 用户界面器件 + 一整块不间断的 GND 平面；底层铜 = 所有电子器件、所有信号和电源走线，GND 铺铜通过过孔缝合到顶层平面。

*原因：* 器件本来就按面分开（UI 在顶面，电子器件在底面），因此顶层铜几乎可以全部作为地平面，而这正是 4 层板的主要好处。FSC-BT1036C 约消耗 6 mA，而 ESP32 为 250 mA，因此射频突发对音频的干扰比 v1 小得多。2 层板更便宜，每个创客都能做。

*代价：* 地平面距离为 1.5 mm 而不是 0.1 mm，没有电源平面，LQFP100 更难布线。应对措施见 `hardware/README.md`（"Why 2 layers work here, and the price"，为什么这里两层可行，以及代价）。如果原型有嗡嗡声，同样的布局可以改为 4 层，无需修改原理图。

## <a id="d10-naming-the-wrong-words-from-the-subtitles-not-by-speech-recognition"></a>D10. 根据字幕而不是语音识别来指出读错的词

*决定：* 比较仍然是声音对声音（D5）。为了指出具体的词，把出错的时间范围映射到字幕行的词上：如果文件带有逐词时间标签则是精确的，否则按词长估算。

*原因：* 语音识别需要几十到几百 MB 的模型，并且需要选择语言；STM32F429 只有 256 KB RAM（F407 为 192 KB）。字幕本身已经包含文本，PC 上的强制对齐（forced-alignment）工具可以免费给出精确的词时间，而映射只需 0.4 KB RAM，CPU 开销无法测出。这也让设备保持与语言无关。

*代价：* 只有当短语是一行字幕时才能指出词，并且设备说的是哪个词听起来不同，而不是词中哪个音。手机应用以后可以加入识别功能；结果消息中已经带有它所需的片段时间。

## <a id="d11-usb-drive-with-the-stm32s-own-usb-card-handed-over-as-a-whole"></a>D11. 用 STM32 自带的 USB 实现 U 盘，整张卡整体交出

*决定：* USB-C 数据线接到 STM32 自带的全速 USB（OTG_FS）。设备是一个标准的 USB 大容量存储设备（Bulk-Only Transport + SCSI），与其他驱动一样基于 HAL 的 PCD 驱动（D6）。电脑使用存储卡期间，设备自身的文件系统处于卸载状态。

*原因：* 大容量存储在 Windows、macOS 或 Linux 上都不需要驱动或应用，并且可以离线使用。STM32（F429 或 F407）本来就有 USB 外设和 48 MHz 时钟，因此硬件成本只是一颗 ESD 芯片和两个电阻。把整张卡交出去是唯一安全的方法：两个 FAT 驱动同时写一张卡会把它损坏。MTP 可以共享，但需要大得多的协议栈。蓝牙文件传输会慢 20-50 倍。

*代价：* 电脑占用存储卡期间无法播放（音量、速度和定时器仍可使用）；约 12 KB 闪存和 2.3 KB SRAM（以前的寄存器级驱动的数值；HAL 会使其增加，见 D6）；基于 SPI 的全速传输约为 0.5-0.9 MB/s，比读卡器慢（估算值，尚未实测）。

## <a id="d12-stm32f429vit6-on-the-pcb-stm32f407-kept-for-the-discovery-prototype"></a>D12. PCB 使用 STM32F429VIT6，Discovery 原型保留 STM32F407

*决定：* PCB rev 0.3 使用 **STM32F429VIT6** 代替 STM32F407VGT6。Discovery 原型仍使用 STM32F407G-DISC1。一份固件源码可为两者编译；由 Keil 目标选择芯片。

*原因：* 对本板用到的所有部分（引脚、复用功能、VCAP 电容、耐 5 V 的 PA8，均已在 DS9405 中核对），F429 在 LQFP-100 封装下与 F407 引脚完全兼容，并且共用参考手册 RM0090。它的闪存翻倍（2 MB），SRAM 多出 64 KB。rev 0.2 的固件只剩下约 1.5 KB 的 SRAM，因此这就是后续功能的空间。电路板布局不变。

*代价：* 器件更贵，并且有两个使用不同器件和分散加载文件的 Keil 目标。时钟仍为 168 MHz，而不是 F429 的 180 MHz，因为 USB 需要从同一个 PLL 得到精确的 48 MHz。原型没有选用 STM32F429I-DISC1 板：它的 LCD 和 SDRAM 占用了我们的许多引脚，而且它的 USB 插座接在 OTG_HS 上，这意味着需要第二套引脚映射和 USB 驱动。必须在 Discovery 原型上运行的功能仍然要放进 F407 的 128 KB SRAM。详情：[架构，第 6a 节](architecture.zh-CN.md#two-chips)。
