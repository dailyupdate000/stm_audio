[English](testpoints.md) | 简体中文

# <a id="scope-test-points-tp1-tp2"></a>示波器测试点（TP1、TP2）

两个空闲引脚：**某段代码运行期间，固件把它们驱动为高电平**。这样就能用示波器在真实电路板上看到：音频补充需要多长时间、还剩多少余量，以及 USB 中断是否妨碍了它。它们默认关闭，关闭时不占用任何资源。

代码：[`sys/testpoint.h`](../firmware/stm32/src/sys/testpoint.h)、[`sys/testpoint.c`](../firmware/stm32/src/sys/testpoint.c)，引脚定义在 [`board/board.h`](../firmware/stm32/src/board/board.h)。

![双通道示波器上的 TP1 和 TP2](images/testpoints_timing.svg)

## <a id="1-what-they-show"></a>1. 它们显示什么

| 测试点 | 何时为高电平 | 代码位置 | 频率 |
|---|---|---|---|
| **TP1** | 编解码器端口的音频缓冲区补充期间：从引擎的环形缓冲区复制下一个半缓冲区（240 个立体声帧）；录音时还把麦克风的半缓冲区传递出去 | [`drv/i2s_audio.c`](../firmware/stm32/src/drv/i2s_audio.c) 中的 `half_done()`，由编解码器 I2S 接收 stream 的 DMA 中断调用（优先级 1） | 每半个缓冲区一次：240 帧 ÷ 采样率（见第 5 节的表） |
| **TP2** | USB 中断运行期间（U盘 *或* USB 键盘/鼠标） | [`drv/usb_otg.c`](../firmware/stm32/src/drv/usb_otg.c) 中的 `OTG_FS_IRQHandler()`（优先级 6） | 只在 USB 忙时出现：复制文件时有许多短脉冲；接键盘时每个轮询周期有几个；没接 USB 线时没有 |

为什么选这两处：音频补充是固件绝不能错过的期限（补充迟了就是咔嗒声或噼啪声）；而改用 HAL 之后，主机模式下的 USB 变成了中断驱动（见[设计决策 D6](design_decisions.zh-CN.md)）。音频的优先级更高（1 对 6），所以 USB 永远无法推迟一次补充的开始；示波器可以证实这一点。

TP2 的脉冲包含回调前后 HAL 自己的中断代码（整个 `OTG_FS_IRQHandler`），但不包含 CPU 在执行第一条指令之前进入中断的那几个周期。

## <a id="2-pins"></a>2. 引脚

| 电路板 | TP1 | TP2 | 地 |
|---|---|---|---|
| **Audio Buddy PCB**（STM32F429VIT6） | **PB3** = SWO 线，位于 **J1 第 6 脚**（10 针 SWD 插座；网表：`SWO = U1.89(PB3) J1.6`） | **PE13**，芯片第 44 脚：没有走线，也没有焊盘。用尖头探针直接接触芯片引脚，或在引脚上焊一根细导线（例如 0.1 mm 漆包线） | J1 第 3、5 或 9 脚，或测试点 TP3 |
| **STM32F407G-DISC1** | **PE13**，插针 **P1 第 31 脚**（MCU 第 44 脚） | **PE14**，插针 **P1 第 32 脚**（MCU 第 45 脚） | P1 第 23 脚（最近），或第 1、2、5、49、50 脚 |

**PCB 的插座 J1**（TP1 在第 6 脚，地在第 3、5 或 9 脚）：

![PCB SWD 插座 J1：第 6 脚 = TP1，第 3、5、9 脚 = GND](images/testpoints_pcb_j1.svg)

**PCB 的 TP2 以及 Discovery 的 TP1 / TP2 都在 MCU 本身上**（第 44 脚 = PE13，第 45 脚 = PE14；PCB 上第 44 脚没有焊盘，所以要靠这张图找到它）：

![LQFP-100 俯视图：第 44 脚 = PE13，第 45 脚 = PE14，第 89 脚 = PB3](images/testpoints_lqfp100.svg)

**Discovery 的插针 P1**（TP1 在第 31 脚，TP2 在第 32 脚，最近的地在第 23 脚）：

![STM32F407G-DISC1 插针 P1：第 31 脚 = PE13 = TP1，第 32 脚 = PE14 = TP2，GND 引脚](images/testpoints_disco_p1.svg)

这三张图由 [`tools/docs/gen_testpoint_pictures.py`](../tools/docs/gen_testpoint_pictures.py) 生成（标准 Python，可离线运行）；其文件头列出了每个引脚号的来源。

选择依据：
* PCB：`hardware/pinout.csv` / `netlist.csv` 没有使用 PE13；PB3 只连到 J1（SWO，用于可选的跟踪输出，固件并未使用）。测试点打开期间，Keil 中不能使用 SWO 跟踪；**SWD 调试仍然可用**（它用的是 PA13 / PA14）。
* Discovery：在 MB997 E01 原理图（ST 提供，其 SHA-256 记录在 [datasheets/README.zh-CN.md](datasheets/README.zh-CN.md#stm32-documents-not-in-the-repository) 中）里，PE13 和 PE14 只连到 MCU 和插针 P1。这块板上不使用 PB3，因为它连到板载 ST-LINK 的 SWO。
* 在相应电路板上，这些引脚都没有被固件的其他部分使用（已与 board.h 中的每个 `PIN_...` 核对）。

## <a id="3-turning-them-on"></a>3. 打开测试点

1. 在 Keil 中：*Project → Options for Target → C/C++ → Define*（项目 → 目标选项 → C/C++ → 宏定义），为要编译的目标加上 `AB_TESTPOINTS=1`（与其他宏定义之间用空格隔开）。或者把 `board/board.h` 中的 `#define AB_TESTPOINTS 0` 改为 `1`。
2. 重新编译（F7）并烧录。
3. 串口控制台上的启动日志会确认这一点：
   ```
   I tp: test points on: TP1 PB3 (J1 pin 6) = audio refill, TP2 PE13 (IC pin 44) = USB interrupt
   ```
   （Discovery 板上为：`TP1 PE13 (P1) ... TP2 PE14 (P1)`。）没有这一行 = 宏定义没有进入这次编译。

没有这个宏定义时，每个 `TP1_HIGH()` / `TP2_LOW()` …… 都是空宏：不产生代码，引脚保持复位状态。编译检查会两种方式都编译（`-Define AB_TESTPOINTS=1`，见 [testing.zh-CN.md](testing.zh-CN.md)）；打开测试点后固件约大 350 字节，不额外占用 RAM。

## <a id="4-connecting-the-scope"></a>4. 连接示波器

* 通道 1 → TP1，通道 2 → TP2，探头的地接电路板的地（第 2 节）。如果有短接地弹簧就用它：边沿很快。
* 3.3 V 逻辑电平：两个通道都用 1 V/div，直流耦合。
* 触发：通道 1（TP1），上升沿，电平约 1.6 V，模式 *Normal*（正常）。
* 时基：先用 1 ms/div（44.1 kHz 时大约每 5 ms 看到一个脉冲），然后放大到一个脉冲上（10-50 µs/div）读出它的宽度。
* 如果有第三个通道：接编解码器的 I2S 字时钟 **PB12**（两块板相同）。它以采样率运行，为第 7 节提供固定的时间参考。
* 通过有线耳机播放一个 MP3（大多数是 44.1 kHz）；测试点只在 I2S 端口运行时才有脉冲，也就是从第一次播放开始。

## <a id="5-measurement-1-refill-time-and-margin"></a>5. 测量 1：补充耗时与余量

在 TP1 上测量：

| 数值 | 方法 | 含义 |
|---|---|---|
| **周期** T | 上升沿到上升沿 | 必须与下表一致；不一致 = 采样率错误或漏掉了中断 |
| **宽度** w | 上升沿到下降沿；用示波器的 *max*（最大值）测量，或在播放一分钟期间开余辉 | 补充需要多长时间 |
| **余量** | T − w | 补充变得太迟之前还剩的时间 |

预期周期（每半个缓冲区 240 帧，即 `drv/i2s_audio.h` 中的 `I2S_HALF_FRAMES`）：

| 采样率 | 8 kHz | 16 kHz | 22.05 kHz | 32 kHz | 44.1 kHz | 48 kHz |
|---|---|---|---|---|---|---|
| 周期 T | 30.0 ms | 15.0 ms | 10.88 ms | 7.50 ms | **5.44 ms** | **5.00 ms** |

补充必须在 DMA 回到它正在写入的那一半之前完成：这几乎是整整一个周期 T（驱动注释中写的是：半个缓冲区减去约 10 µs）。补充是一次 480 个样本的复制（录音时再加上麦克风数据的复制），所以 **宽度应当只占 T 的一小部分**，通常为几十微秒；这是预期值，尚未实测。也要在变速播放和录音（练习模式）时读取最大宽度，因为这些模式会在主循环中增加工作，可能干扰时序。

经验规则：
* 宽度 < T 的 10 %：正常。
* 宽度变化很大，或逐渐接近 T：有东西让 CPU 在中断中停留太久（查看该模式下 `audio/audio_engine.c` 中 `i2s_tx_fill()` / `i2s_rx_data()` 做了什么）。
* 周期跳变（少一个脉冲，接着两个脉冲靠得很近）：某个同级或更高优先级的中断把 DMA 中断阻塞了整整半个缓冲区。只有优先级 0 更高：唤醒按键和 RTC 唤醒中断（RTC 中断会等待约 61 µs 让日历重新同步）。

## <a id="6-measurement-2-does-usb-delay-the-audio"></a>6. 测量 2：USB 会延误音频吗？

把 USB 线接到电脑并向设备复制一个大文件（U盘模式），或插上 USB 键盘并打字（主机模式）。在键盘模式下保持音乐播放。在 U盘模式下播放会停止（存储卡归电脑使用），但 I2S 端口会继续以静音运行（它们只在关机时停止），所以 TP1 保持节奏，仍然能显示 USB 是否延误了它。

需要观察：
* **TP2 脉冲很短**（每次中断处理一个 FIFO 条目或几个 64 字节的数据包）：是微秒级，而不是毫秒级。
* **TP1 出现在 TP2 之内是正常的**：音频（优先级 1）打断 USB 处理函数（优先级 6），所以 TP2 为高时 TP1 可能上升；TP2 只是会持续得更久。TP1 的周期必须与第 5 节完全一致。
* **TP2 绝不能长时间保持高电平**（毫秒级）：那样会让主循环得不到运行，而主循环负责填充音频环形缓冲区和读写 SD 卡；这会在之后表现为欠载（控制台的 `status` 会打印欠载计数）。
* 在键盘模式下，TP2 脉冲应当有稳定的节奏（键盘的轮询周期，通常 8-10 ms，再加上端口事件）。没有按键时出现成串的脉冲，说明主机驱动在重试某次传输（NAK/错误）：记下来，并查看 `status` 中的 `usbh_errors`。

## <a id="7-measurement-3-latency-and-jitter-with-the-i2s-word-clock"></a>7. 测量 3：延迟与抖动（配合 I2S 字时钟）

把字时钟 PB12 接到第三个通道，示波器以 TP1 触发：
* 打开余辉（或无限余辉），在一分钟内观察 TP1 上升沿旁边的字时钟边沿。TP1 上升沿相对于字时钟的分散程度就是 **中断延迟抖动**。
* 几微秒的分散是正常的（其他中断、闪存等待周期）。几十微秒或更多，说明有东西在这么长时间内关闭了中断或运行在优先级 0。

## <a id="8-what-the-readings-mean"></a>8. 读数的含义

| 示波器上看到的现象 | 可能原因 | 查看位置 |
|---|---|---|
| TP1 没有脉冲，启动日志中有 `tp` 行 | I2S 端口没有运行（还没播放过，或启动失败） | 控制台日志 `engine` / `i2s`；[troubleshooting.zh-CN.md](troubleshooting.zh-CN.md) |
| 两个引脚都没有脉冲，也没有 `tp` 行 | 这个目标的宏定义中没有 `AB_TESTPOINTS=1` | 第 3 节 |
| TP1 周期不对 | 采样率错误：PLLI2S / I2S 分频 | `sys/clock.c`（`clock_set_audio_rate`）、`drv/i2s_audio.c` |
| TP1 宽度接近周期 | 该模式下补充太慢 | `audio/audio_engine.c`（`i2s_tx_fill`、`i2s_rx_data`） |
| TP1 少一个脉冲，接着两个靠得很近 | 某个优先级 0 的中断，或一段长时间关中断的代码 | `drv/rtc.c`（唤醒）、`app/app.c`（EXTI）、所有 `__disable_irq` |
| TP2 高电平持续数毫秒 | USB 处理函数卡在循环中，或 FIFO 有问题 | `drv/usb_otg.c`、`drv/usb_host.c` |
| 键盘空闲时 TP2 成串出现 | 主机在重试（NAK / 传输错误） | `drv/usb_host.c`、`status` → `usbh_errors` |
| TP1 看起来完美但仍有咔嗒声 | 主循环没能让环形缓冲区保持充满（SD 卡太慢、解码太慢）：这是欠载，不是中断问题 | `status` → 欠载计数；[testing.zh-CN.md](testing.zh-CN.md) |

## <a id="9-moving-a-test-point-to-other-code"></a>9. 把测试点移到其他代码

这些宏在任何地方都能用，包括中断中（通过 `HAL_GPIO_WritePin` 对 GPIO 的 BSRR 寄存器做一次存储）：

```c
#include "testpoint.h"
...
TP2_HIGH();
something_to_measure();
TP2_LOW();
```

有用的位置：`drv/diskio.c` 中 `sd_read()` 调用的前后，或 `drv/sdcard.c` 中 `sd_read()` 函数内部（SD 扇区耗时，参见[设计决策 D6](design_decisions.zh-CN.md) 中的估算）；`audio/mp3_reader.c` 中 `mp3dec_decode_frame()` 调用的前后（每帧 MP3 解码耗时；在主循环中，所以音频中断会出现在脉冲内部）；或 `drv/bt_module.c` 中蓝牙 DMA 中断的前后。如果改作他用，请把 `OTG_FS_IRQHandler` 中的 TP2 两行删掉，让一个引脚只表示一件事。

## <a id="10-turning-them-off-again"></a>10. 再次关闭

删除 `AB_TESTPOINTS=1`（或在 board.h 中改回 `0`）并重新编译。引脚回到复位状态（输入），PCB 上 J1 第 6 脚的 SWO 跟踪也重新可用。正常使用时保持关闭：那时它们不占用任何资源。
