[English](usb_keyboard.md) | 简体中文

# <a id="usb-keyboard-and-mouse-usb-host-mode"></a>USB 键盘和鼠标（USB 主机模式）

普通的 USB 键盘、USB 鼠标，或者无线键鼠套装的 2.4 GHz 接收器，都可以用来控制 Audio Buddy：通过 **OTG 转接头**插入 USB 口即可。空格键播放和暂停，方向键逐句跳转，`[` 和 `]` 调节速度，鼠标滚轮相当于旋钮，等等。

本指南从"货架上买到的配件"一直讲到寄存器。它面向需要构建、测试或修改该功能的开发者，并且可能是在**离线**状态下工作：所依赖的每一份标准和数据手册都以原始文件形式放在
[`datasheets/`](datasheets/) 中，引用时会给出文件、章节和 **PDF 页码**（即 PDF 阅读器中显示的页码）。完整列表见[第 13 节](#13-sources)。

| 如果你想…… | 请阅读 |
|---|---|
| 使用它 | 第 2 节和第 7 节的按键映射（[user_manual.md](user_manual.zh-CN.md#usb-keyboard) 中有简短版本） |
| 了解为什么用 USB 而不是蓝牙 | 第 1 节 |
| 制作或检查硬件 | 第 3 节和 [`../hardware/README.md`](../hardware/README.zh-CN.md) |
| 理解或调试驱动 | 第 4–6、8 和 10 节 |
| 在工作台上测试 | 第 9 节 |
| 修改按键或增加设备类型 | 第 12 节 |

**状态：** 键盘 / 鼠标层（`usb_hid.c`）在模拟的键盘、鼠标和无线接收器上通过了 74 项 PC 检查
（`tests/host/test_hid.c`）。主机驱动（`usb_host.c`，基于 HAL_HCD）、端口逻辑（`usb_port.c`）和 rev 0.2 硬件已通过编译检查，并对照数据手册做过审查，但**尚未在真实硬件上运行过**。第 9 节的工作台检查清单仍有待完成。

---

## <a id="1-why-usb-and-not-a-bluetooth-keyboard"></a>1. 为什么用 USB，而不是蓝牙键盘

最初的想法是用蓝牙键盘，因为设备已经有蓝牙模块。但这行不通：

* 要使用键盘，设备必须是 **HID 主机（HID host）**：即连接键盘并接收其按键报告的一方。
* FSC-BT1036C 只能作为另一方，即 **HID 设备（HID device）**。它的 HID 命令（AT 命令集，第 3.7 节，PDF pp. 43–45：
  `AT+HIDCONN`、`AT+HIDSEND` "Send HID Keyboard Report"（发送 HID 键盘报告）、`AT+HIDCMD`）是让模块对手机*充当*一个键盘。它们都不能从键盘接收按键。
* 该模块已用于耳机（A2DP / HFP）和手机 / 手表（BLE），因此还需要第二颗蓝牙芯片。这意味着更高的成本、更大的功耗以及大得多的工作量。

STM32 本身（PCB 上是 F429，Discovery 板上是 F407）可以作为 **USB 主机**：它的 OTG_FS 控制器具有主机模式（RM0090 第 34 章；主机初始化 34.17.2，PDF p. 1324）。
所有 USB 键盘和鼠标，包括大多数无线套装的小接收器，都使用同样简单的 USB HID 协议。这里采用的就是这条路线。

![谁负责做什么](images/usbkb_system.svg)

---

## <a id="2-using-it"></a>2. 使用方法

**需要准备的东西**

| 板子 | 转接头 | 键盘插在 |
|---|---|---|
| PCB（rev 0.2，USB-C） | 一个 **USB-C OTG 转接头**：USB-C 插头 → USB-A 插座。任何为手机出售的转接头都可以：其内部有一个从 CC 接到 GND 的 5.1 kΩ 电阻，它告诉端口"插入了一个设备，请给它 5 V"。 | 转接头的 USB-A 插座 |
| Discovery（STM32F407G-DISC1） | 一个 **micro-USB OTG 转接头**（micro-B 插头 → USB-A 插座）；其内部 ID 引脚接 GND | CN5（底部的 micro-USB 插座），板子通过 CN1 供电 |

可以使用的：
* 有线 USB 键盘；
* 有线 USB 鼠标；
* 无线键盘 + 鼠标套装的接收器（一个接收器同时带键盘和鼠标也可以）；
* 内置触摸板、且触摸板被报告为鼠标的键盘。

**不能**使用的：
* 蓝牙键盘（第 1 节）；
* 任何经过 USB 集线器（hub）连接的设备，包括内置集线器或 USB 插座的键盘；
* 转接头上的 U盘或第二个设备。

**步骤**

1. 设置 → **USB keyboard**（USB 键盘）必须为*开*（默认值；设置项
   `usb_keys`）。
2. 将接好键盘的转接头插入 USB 口。
3. 大约半秒后，显示屏显示 **"Keyboard ready"**（键盘就绪）、
   **"Mouse ready"**（鼠标就绪）或 **"Keyboard + mouse ready"**（键盘 + 鼠标就绪）。
4. 使用[第 7 节](#7-key-map)中的按键。设备自身的按键同时仍可使用。
5. 拔出：显示 **"Keyboard / mouse removed"**（键盘 / 鼠标已移除）。

**插着键盘时：**
* 由电池给键盘供电，因此**不会充电**（只有一个 USB 口）；
* **U盘功能关闭**（端口被键盘占用）。

典型的有线键盘在 5 V 下消耗 20–100 mA；带背光的可能更多。例如：一个 50 mA 的键盘大约消耗 50 mA × 5 V / (3.7 V × 0.9) ≈
**75 mA 的电池电流**，这里假设升压转换器效率为 90 %（TPS61023 数据手册对大多数应用建议的数值，8.2.2.2，
PDF p. 13；本项目未实测）。这对 1000 mAh 电池来说是相当可观的额外负载：不需要时请拔下键盘。

---

## <a id="3-hardware-and-safety"></a>3. 硬件与安全

### <a id="31-the-problem-with-the-rev-01-board"></a>3.1 rev 0.1 板的问题

PCB 的 rev 0.1 只能作为 USB **设备**：
* R6 / R7（从 CC1 / CC2 到 GND 的 5.1 kΩ 电阻）表明"我是受电端（sink）"；
* MCP73831 充电器由 VBUS 供电；
* 没有任何电路能把 5 V **送到** VBUS 上。

键盘需要三样东西，而那块板子都给不了：
1. VBUS 上的 **5 V**，由电池产生。
2. CC 上接 **Rp** 而不是 Rd，这样 USB-C 转接头才会看到一个供电端（source）。
3. STM32 处于主机模式下的 **D+/D−**。数据线已经有了，与 U盘功能使用的是同样的引脚。

### <a id="32-rev-02-additions"></a>3.2 rev 0.2 新增部分

![USB 主机原理图页](../hardware/drawings/schematic_usb_host.svg)

| 器件 | 作用 | 来源 |
|---|---|---|
| **U10 TUSB320**（TI，X2QFN-12） | USB-C CC 逻辑。取代 R6 / R7。PORT 引脚悬空 = 双角色（DRP）：在 Rd（受电端）和 Rp（供电端）之间切换。它通过 **ID** 引脚和寄存器 0x09 报告"attached as DFP"（作为 DFP 连接，即我们是主机）。I2C 地址 0x60（ADDR 接 GND）。 | `TUSB320_datasheet.pdf`：引脚 p. 4，EN_N / 关断 7.4.4 p. 15，电池耗尽（dead battery）7.4.3 p. 14，寄存器 pp. 16–19 |
| **U11 TPS61023**（TI）+ **L1** 1 µH | 升压转换器：电池（3.0–4.2 V）→ 4.95 V。反馈电阻 R40 = 732 k / R41 = 100 k：V<sub>OUT</sub> = 0.595 V × (1 + 732/100) = 4.95 V。阻值、电感和电容均按数据手册的典型应用选取。关闭时其输出与电池断开。 | `TPS61023_datasheet.pdf`：图 8-1，电感表 8-2 p. 14，t<sub>SS</sub> p. 5 |
| **U12 STMPS2141**（ST，SOT23-5） | 通往 VBUS 的 5 V 开关。额定 0.5 A；在 0.6–1.0 A 时限流并将 FAULT 拉低。关闭时阻断反向电流，因此电脑的 VBUS 不会倒灌进升压电路。 | `STMPS2141_datasheet.pdf`：引脚表 2 p. 8，反向阻断 3.4 p. 10，FAULT 消隐 p. 9，限流表 p. 14 |
| **Q2 AO3400A**、**Q3 2N7002** | 充电器使能。MCP73831 的 PROG 电阻 R5 通过 Q2 接 GND。VBUS 经 R42 使 Q2 导通，因此充电功能与以前一样。CHG_DIS 为高时 Q3 导通，将 Q2 栅极拉低：PROG 悬空，**充电器关闭**。 | `MCP73831_datasheet.pdf` p. 13（"If the PROG pin is open or floating, the MCP73831/2 are disabled"（如果 PROG 引脚开路或悬空，MCP73831/2 被禁用））；`2N7002_datasheet.pdf`；`AO3400A_datasheet.pdf` |

为什么在主机模式下必须关闭充电器：充电器由 VBUS 供电。当 VBUS 上是我们自己产生的 5 V 时，它就会用电池经升压电路给电池充电，只会白白浪费能量并发热。

### <a id="33-new-mcu-pins-pcb"></a>3.3 新增的 MCU 引脚（PCB）

全部位于端口 D，全部使用 rev 0.1 中未用的引脚（`board/board.h`、
`hardware/pinout.csv`）。

| 引脚 | 网络 | 复位 / MCU 断电时的状态（上下拉） | 有效状态 |
|---|---|---|---|
| PD1 | TC_INT | 200 k 上拉 | 低 = CC 状态改变（暂未使用；改用轮询） |
| PD2 | VBUS_OUT_EN | R43 100 k **上拉** → 开关关闭 | 低 = 向端口输出 5 V |
| PD3 | BOOST_EN | R44 100 k **下拉** → 升压关闭 | 高 = 升压开启 |
| PD4 | CHG_DIS | R46 100 k 下拉 → 充电器开启 | 高 = 充电器关闭 |
| PD5 | OTG_OC | R45 10 k 上拉 | 低 = 过流 |
| PD6 | TC_EN | TUSB320 内部上拉 → 关断，仅 Rd | 低 = TUSB320 开启（DRP） |
| PD7 | TC_ID | 200 k 上拉 | 低 = 我们是主机 |

### <a id="34-safety-rules-and-how-each-is-met"></a>3.4 安全规则及其实现方式

![角色与 5 V 时序](images/usbkb_roles.svg)

1. **MCU 断电、处于复位或死机 = 旧板子。** 上表中的每个上下拉电阻都保持安全状态：
   * TUSB320 处于关断，此时 CC 上保持 Rd（数据手册 7.4.4，p. 15）；
   * 升压关闭，5 V 开关关闭，充电器开启。

   充电器或电脑的工作方式与 rev 0.1 完全相同。
2. **绝不用 5 V 去顶别人的 5 V。** 只有在 VBUS 不存在时才使能 TUSB320（`tc_poll()`）。只有在进入主机角色时 VBUS 不存在，才会打开 5 V（`usb_port_ext_vbus()`）。STMPS2141 关闭时会阻断反向电流。
3. **升压开启前先关充电器，升压关闭后再开充电器。** 顺序在
   `power_5v()` / `power_step()` 中实现：
   * 开启：CHG_DIS 置高、BOOST_EN 置高，5 ms 后 VBUS_OUT_EN 置低
     （升压的软启动时间为 0.7 ms）；
   * 关闭：三者同时操作。
4. **过流时全部关闭。** 如果 FAULT 持续为低 10 ms（开启后的前 30 ms 内忽略，因为有流入键盘电容的浪涌电流），端口进入
   `USBP_FAULT`：
   * 关闭 5 V；
   * 显示屏显示 "USB: too much current, 5 V off"（USB：电流过大，5 V 已关闭）；
   * 端口保持关闭，直到拔出转接头。

   STMPS2141 本身已经会限流，并会滤除短暂的负载尖峰（典型值小于 10 ms，数据手册 p. 9）。
5. **不会在我们自己的 5 V 上意外启动 U盘功能。** 5 V 关闭后，VBUS 检测分压器在一段时间内仍能看到正在下降的电压。U盘功能会被暂停 500 ms，以免因此误启动。

### <a id="35-discovery-board-no-hardware-change"></a>3.5 Discovery 板（无需改动硬件）

STM32F407G-DISC1 在 CN5 上已经有一个完整的主机端口（MB997 E01
原理图第 6 页 "USB_OTG_FS"，PDF p. 6）：

* PA10 = OTG_FS_ID：插入 OTG 转接头时为低（转接头将 ID 接 GND）。
* PC0 驱动板载的 STMPS2141（U6）：低 = CN5 上输出 5 V。这个 5 V 来自板子的电源，因此请通过 CN1（ST-LINK USB）给板子供电。
* PD5 = 其 FAULT 输出（R51 47 k 上拉），同时点亮红色 LED
  LD8。

`BOARD_DISCOVERY=1` 使用这些引脚（`board/board.h`）；没有 TUSB320、升压或充电器相关引脚。

---

## <a id="4-software-layers"></a>4. 软件分层

```
app.c            poll_usb_input(): events -> virtual buttons / knob / actions   (section 7)
  |
usb_port.c       role: DEVICE (USB drive) / HOST / FAULT, 5 V, TUSB320            (section 3)
  |                \
usb_hid.c        enumeration, report parsing,     usb_otg.c + usb_msc.c: USB drive
  |              key / button / wheel events       (docs/usb_drive.md)
usb_host.c       OTG_FS host on HAL_HCD: port reset timing, channels, control and interrupt transfers
```

* **OTG 中断搬运数据包，其余工作由主循环完成。** `HAL_HCD` 只能通过其中断处理函数工作，因此在主机模式下 OTG 中断是打开的（优先级 6，低于音频和蓝牙）。它运行各个通道并保存每次传输的结果；主循环启动传输并读取结果（`usb_port_poll()` 每轮运行，`poll_usb_input()` 每 2 ms 运行一次）。每次中断都很短（键盘报告只有几个字节），并且主循环在调用 HAL 时会屏蔽该中断。以前的寄存器级驱动一直关闭该中断，一切都靠轮询（[设计决策 D6](design_decisions.zh-CN.md#d6-drivers-on-the-stm32cube-hal)）。
* **`usb_hid.c` 是可移植的 C 代码。** 它只通过 `usb_hid.h` 中的小型传输 API 与硬件交互（`usbh_ctrl_start/poll`、
  `usbh_intr_open/start/poll`、`usbh_xfer_abort`）。`usb_host.c` 在 STM32 上实现了它；`tests/host/test_hid.c` 在 PC 上用一个模拟设备实现了它，74 项检查就是这样运行的。
* **内存：** 约增加 17.5 KB 闪存、0.7 KB SRAM、0.4 KB CCM（PCB 构建：
  225,576 / 129,537 / 39,484 字节，为寄存器级驱动的测量值；现在 HAL 的 HCD 句柄与设备驱动的 PCD 句柄共用 CCM 中一个 1.2 KB 的 union）。描述符缓冲区（256 B）和两个报告缓冲区（2 × 64 B）位于 CCM 中；USB 内核从不通过 DMA 访问它们，因为 FIFO 由 CPU 读取。

---

## <a id="5-the-host-driver-usb_hostc-and-enumeration"></a>5. 主机驱动（`usb_host.c`）与枚举

![从插入到第一次按键](images/usbkb_enum.svg)

### <a id="51-starting-the-core-in-host-mode-usbh_start"></a>5.1 以主机模式启动内核（`usbh_start()`）

同一个 OTG_FS 内核在设备模式下运行 U盘功能（参见
[usb_drive.md 第 4.3 节](usb_drive.zh-CN.md#43-start-up-sequence-core_start--30-ms--core_init)）。
`usb_host.c` 通过 ST 的 HCD 驱动（`stm32f4xx_hal_hcd.c`，内核层 `stm32f4xx_ll_usb.c`）驱动它。在主机模式下，`usbh_start()`：
1. 打开 OTG_FS 时钟并复位整个外设（RCC）；
2. 把 PA11 / PA12 设为 AF10；
3. 选择内部 PHY 并强制主机模式（`GUSBCFG.PHYSEL`、`FHMOD`），与设备模式一样直接写寄存器：HAL 没有只选择模式而不忙等 25 ms 的函数；
4. 非阻塞地等待 30 ms（`PH_MODE_WAIT`，由 `usbh_port_poll()` 结束）；
5. 然后 `host_init()` 调用 `HAL_HCD_Init()`（内核软复位，打开收发器，`NOVBUSSENS`，主机模式，FIFO 大小，通道和全局中断屏蔽），设置 48 MHz PHY 时钟（内核层的 `USB_InitFSLSPClkSel()`），屏蔽 SOF 中断（它每 1 ms 触发一次，并不需要），以优先级 6 使能 OTG 中断，并调用 `HAL_HCD_Start()`。

| 寄存器 | 值 | 由谁设置 | 原因 |
|---|---|---|---|
| `HCFG.FSLSPCS` | 1（48 MHz PHY 时钟），低速时为 2（6 MHz） | `host_init()`；端口使能时由 HAL 切换，断开时由 HAL 切回 48 MHz | RM0090 HCFG，PDF p. 1280 |
| `HFIR` | 48000，低速时为 6000 | 同上 | 一帧 = PHY 时钟下的 1 ms（HFIR，p. 1280） |
| `GRXFSIZ` | 128 字 | `HAL_HCD_Init()` | 接收的数据 |
| `HNPTXFSIZ` | 96 字 | `HAL_HCD_Init()` | SETUP 和 OUT 数据 |
| `HPTXFSIZ` | 64 字 | `HAL_HCD_Init()` | 周期性 OUT（未使用，但不能重叠） |
| `HPRT.PPWR` | 1 | `HAL_HCD_Start()` | 端口供电（5 V 本身由 `usb_port.c` 开关） |

FIFO RAM 为 1.25 KB = 320 字；使用了 288 字。这是 HAL 为 OTG_FS 固定的划分（HAL 没有修改它的函数）；寄存器级驱动使用的是 128 / 64 / 64 字。

### <a id="52-port-attach-reset-speed-usbh_port_poll"></a>5.2 端口：连接、复位、速度（`usbh_port_poll()`）

| 步骤 | 时间 | 来源 |
|---|---|---|
| 检测到连接（`HAL_HCD_Connect_Callback()`，来自 `HPRT.PCDET`）→ 去抖 | 100 ms | USB 2.0 7.1.7.3，T<sub>ATTDB</sub>（PDF p. 178） |
| 端口复位（`HPRT.PRST` = 1） | 60 ms | USB 2.0 7.1.7.5：根端口驱动复位至少 50 ms（T<sub>DRSTR</sub>，PDF p. 181） |
| 等待端口被使能（`HAL_HCD_PortEnabled_Callback()`，来自 `HPRT.PENCHNG`），用 `HAL_HCD_GetCurrentSpeed()` 读取速度 | | RM0090 HPRT，PDF p. 1283 |
| 低速：HAL 刚把 PHY 时钟切换到 6 MHz；驱动再次复位端口 | | RM0090 34.17.2 主机初始化，第 11 步，PDF p. 1324 |
| 复位恢复 | 20 ms | USB 2.0 T<sub>RSTRCY</sub> = 10 ms（PDF p. 179） |

键盘和简单的鼠标通常是**低速**（1.5 Mbit/s）。无线接收器和游戏设备通常是全速（12 Mbit/s）。两者都能工作。
复位失败超过 3 次后，端口放弃，直到设备被拔出。

**端口复位仍由驱动自己完成。** `HAL_HCD_ResetPort()` 写的是同一个位，但在两次写入之间忙等约 110 ms（100 ms + 10 ms），这对正在播放音频的主循环来说太长了。因此 `port_reset_bit()` 自己写 `HPRT.PRST`（写时屏蔽 OTG 中断，因为 HAL 的端口处理函数也会写 `HPRT`），并由 `usbh_port_poll()` 非阻塞地计时 60 ms。

`HPRT` 有四个写 1 清零位（`PENA`、`PCDET`、`PENCHNG`、
`POCCHNG`）。粗心的读-改-写会清除它们，而向
`PENA` 写 1 甚至会**禁用端口**。`port_reset_bit()` 会把它们屏蔽掉（`HPRT_W1C`）。

### <a id="53-channels-and-transfers"></a>5.3 通道与传输

内核有 8 个主机通道；使用了 4 个。

| 通道 | 用途 |
|---|---|
| 0 | 控制 OUT：SETUP 阶段、OUT 状态阶段 |
| 1 | 控制 IN：数据阶段、IN 状态阶段 |
| 2, 3 | 中断 IN：两条报告管道（键盘、鼠标） |

**由中断驱动。** `HAL_HCD` 只能通过其中断处理函数工作，因此在主机模式下 OTG 中断是打开的（优先级 6，低于音频 DMA 和蓝牙 UART）。寄存器级驱动关闭了该中断，一切都靠轮询。现在的分工如下：

* **主循环**（`usb_host.c`，由 `usb_hid.c` 调用）：`ch_start()` 把通道参数存入 HAL 句柄，并调用 `HAL_HCD_HC_Init()`（`HCCHAR`：设备地址、端点、方向、类型、MPS；通道中断屏蔽）和 `HAL_HCD_HC_SubmitRequest()`（`HCTSIZ`：字节数、包数、PID；中断通道设置 `ODDFRM`，使传输在下一帧发出；`CHENA`；把 OUT 数据写入 FIFO）。之后由 `ch_poll()` 读取结果。主循环中的每次 HAL 调用都在屏蔽 OTG 中断的情况下进行。
* **中断**（`HAL_HCD_IRQHandler()`；其中的 `HCD_HC_IN_IRQHandler` / `HCD_HC_OUT_IRQHandler` 实现了 RM0090 34.17.4 的伪代码，PDF pp. 1325–1336）：从 RX FIFO 读取 IN 数据，每收到一个完整的包后重新使能通道（fig. 399，p. 1331），在 `XFRC`、NAK、STALL 或出错后停止通道，并调用 `HAL_HCD_HC_NotifyURBChange_Callback()`，由它为 `ch_poll()` 保存结果。

规则：
* **NAK**（"暂时没有数据"）：
  * 控制 IN：HAL 自己重新使能通道；驱动在该阶段的时限 600 ms 后将其停止（设备可能 NAK 长达 500 ms，USB 2.0 9.2.6.4）；
  * 控制 OUT（SETUP、状态）：HAL 停止通道并报告"未就绪"；驱动重新发送同一个包，直到时限；
  * 中断 IN：报告为 `UH_NAK`，表示键盘没有新数据。
* **彻底停止**通道（超时、中止）：`ch_kill()` 在 HAL 句柄中把通道标记为已停止，并在 `HCINTMSK` 中只保留 `CHH` 不屏蔽（直接写寄存器：HAL 没有设置该屏蔽的函数），然后调用 `HAL_HCD_HC_Halt()`（`CHDIS` + `CHENA`）。否则，HAL 的处理函数会在 `CHH` 到来时重新启动通道。随后驱动最多等待 20 ms，直到 `HCCHAR.CHENA` 清零（直接读取：HAL 没有返回它的函数）。
* **数据翻转（data toggle）：** SETUP 使用 PID SETUP。数据阶段和状态阶段从
  DATA1 开始。中断管道在 SET_CONFIGURATION 之后从 DATA0 开始（USB 2.0
  9.1.1.5，PDF p. 271）；HAL 在每次收到报告后翻转，NAK 时不翻转。
* **错误：** 发生传输错误时，HAL 对控制传输重试 3 次，然后报告错误。对于 OUT 包，驱动在每次重试时把数据重新放入 FIFO（`USB_WritePacket()`），因为 HAL 不会这样做。在中断管道上，错误会立即报告（反正下一次轮询就是一次新的尝试）。错误和 STALL 会以 `UH_ERR` / `UH_STALL` 结束传输；`usbh_errors()` 对错误计数，供控制台显示。

### <a id="54-enumeration-usb_hidc-state-machine"></a>5.4 枚举（`usb_hid.c`，状态机）

| 步骤 | 请求 | 获得 / 检查的信息 | USB 2.0 |
|---|---|---|---|
| 1 | GET_DESCRIPTOR 设备描述符，8 字节，地址 0 | `bMaxPacketSize0`（第 7 字节） | 表 9-8，PDF p. 290 |
| 2 | SET_ADDRESS 1，然后等 10 ms | 设备需要 2 ms（9.2.6.3，PDF p. 274） | |
| 3 | GET_DESCRIPTOR 设备描述符，18 字节 | VID、PID；类 9 = **集线器 → 拒绝** | |
| 4 | GET_DESCRIPTOR 配置描述符，9 字节，然后读 `wTotalLength`（最大 256） | 接口、HID 描述符、端点 | 表 9-10、9-12、9-13，PDF pp. 293–297 |
| 5 | 最多选择 2 个 HID 接口：先选启动键盘，再选启动鼠标，然后把其他 HID 接口当作鼠标尝试 | 每个接口都需要一个中断 IN 端点 | HID 1.11 4.2、4.3（PDF pp. 18–19） |
| 6 | SET_CONFIGURATION | | |
| 7a | 键盘：SET_PROTOCOL 0（启动协议），SET_IDLE 0 | 固定 8 字节报告；仅在变化时报告 | HID 1.11 7.2，PDF pp. 60–64 |
| 7b | 鼠标：GET_DESCRIPTOR 报告描述符（类型 0x22），解析它；如果是启动鼠标则 SET_PROTOCOL 1（报告协议），SET_IDLE 0 | 按键、X、Y、滚轮的位置 | HID 1.11 7.1.1，PDF p. 59 |

* 失败的步骤会重试 3 次，间隔 20 ms。
* SET_PROTOCOL 或 SET_IDLE 返回 STALL 是可以接受的，因为许多设备不支持它们。
* 如果无法解析鼠标的报告描述符，启动鼠标会退回到固定的 3 字节启动格式，并使用 SET_PROTOCOL 0。

**为什么键盘使用启动协议（boot protocol）。** 每个能在 PC BIOS 中使用的键盘都必须支持它。其报告始终是同样的 8 字节（HID 1.11
附录 B.1，PDF p. 69），因此键盘不需要报告描述符解析器。

**为什么鼠标使用其自己的报告格式。** 启动鼠标报告中没有滚轮（附录 B.2，PDF p. 71）。真实报告中包含滚轮，但其布局因鼠标而异，所以要从报告描述符中读取。

### <a id="55-running"></a>5.5 运行

* 每条管道每隔 max(`bInterval`, 2) ms 轮询一次。
* 连续出现 25 次错误后，该管道被丢弃。当所有管道都丢弃后，状态变为"失败"，并显示 **"device stopped answering"**（设备停止响应）。
* 拔出由 HAL 报告（`HAL_HCD_Disconnect_Callback()`，来自 `GINTSTS.DISCINT`）：运行 `hid_detach()`，释放所有虚拟按键，并显示 "Keyboard / mouse removed"（键盘 / 鼠标已移除）。

---

## <a id="6-reports"></a>6. 报告

![报告布局](images/usbkb_reports.svg)

### <a id="61-keyboard"></a>6.1 键盘

* **报告：** 第 0 字节 = 修饰键位，第 1 字节 = 保留，第 2–7 字节 = 最多六个键码（HID 1.11 B.1，PDF p. 69）。这些键码是 "Keyboard /
  Keypad"（键盘 / 小键盘）用法（HID Usage Tables 1.5，page 0x07，PDF pp. 90–92）。它们表示的是**按键位置**，而不是字母：在法语 AZERTY 键盘上，标着 "A" 的键发送的是 "Q" 的键码。第 7 节中的字母键指的是美式键盘的按键位置。
* **事件：** `usb_hid.c` 将每个报告与上一个报告比较：
  * 新出现的键码 → `HID_EV_KEY_DOWN`；
  * 消失的键码 → `HID_EV_KEY_UP`。

  六个 `01`（ErrorRollOver，同时按下的键太多）会被忽略。
* **自动重复：** 最新按住的键会像在 PC 上一样重复，先在
  500 ms 后触发，之后每 80 ms 一次（`HID_EV_KEY_REPEAT`）。按住键时键盘本身不发送任何内容（SET_IDLE 0），因此重复的计时在这里完成。

### <a id="62-mouse"></a>6.2 鼠标

`hid_parse_mouse()` 遍历报告描述符中的条目（HID 1.11 6.2.2，
PDF pp. 33–52），并记录：
* 报告 ID；
* 按键 1–5 的位位置；
* X、Y 和滚轮的位置与大小。

它能理解 Usage Page / Usage / Usage Min-Max、Report Size / Count /
ID、Input 以及 Push / Pop。Generic Desktop（通用桌面）用法为 X 0x30、Y 0x31 和
Wheel 0x38（Usage Tables，PDF p. 33）。

**事件：**
* 按键状态变化 → `HID_EV_BTN_DOWN` / `HID_EV_BTN_UP`；
* 滚轮转动 → `HID_EV_WHEEL`，附带计数值，限制在 ±127 以内。

X / Y 移动被忽略，因为 OLED 上没有指针。

**无线接收器**通常同时呈现一个键盘和一个鼠标（两个接口），并使用报告 ID，例如鼠标的 ID 为 2。`test_hid.c` 中的测试接收器有 16 个按键、12 位 X / Y、一个滚轮和一个水平 "pan"（横向滚动）字段，与常见接收器一样。

---

## <a id="7-key-map"></a>7. 按键映射

![键盘和鼠标控制](images/usbkb_keymap.svg)

按键和鼠标按钮分为两组：

* **设备按键类键**（图中黄色）。它们代表设备上的某个按键，并经过该按键自己的点击检测器，因此*单击*、*双击*和*长按*的含义与在那个按键上完全相同（参见
  [user_manual.md 第 2 节](user_manual.zh-CN.md#2-buttons)）。空格是 PLAY，所以双击空格是**停止**，按住约 2 s 则关机。单击要在双击时间（设置 → *2x click ms*，默认 350 ms）之后才生效，因为检测器必须等一等，看是否还有第二次点击。
* **直接键**（蓝色）。它们立即生效，并在按住时重复。

| 按键 | 播放器界面 | 菜单和列表 |
|---|---|---|
| **Space** | PLAY：播放 / 暂停；双击 = 停止；三击 = 跟读练习 | PLAY：选择 |
| **Enter**（含小键盘） | PLAY | 确定 |
| **Esc**、**Backspace** | MENU：菜单；双击 = 书签 | 返回 |
| **M** | MENU | MENU |
| **Left / Right** | PREV / NEXT：句子；双击 = 文件；长按 = 快退 / 快进 | 修改数值（相当于转动旋钮） |
| **Shift + Left / Right** | 后退 / 前进 `skip_s` 秒 | |
| **Up / Down** | 速度 + / −（在练习结果界面：选择错误的部分） | 移动 |
| **[** / **]** | 速度 − / + | |
| **1** | 正常速度（1.00×） | |
| **−** / **=**（含小键盘 − / +） | 音量 − / +（步长 5） | 音量 |
| **PgUp / PgDn** | 上一个 / 下一个文件 | |
| **Home** | 回到文件开头 | |
| **P** | PRACTICE：开始 / 停止跟读练习；双击 = A-B；长按 = 语音备忘 | PRACTICE |
| **A** | A-B 复读 | |
| **R** | 录音 | |
| **S** | 停止 | |
| **K** | 书签 | |
| **G** | 间隔模式开 / 关 | |
| **B** | BT：重新连接；双击 = 音质 ↔ 语音；长按 = 配对 | BT |
| **Tab** | 旋钮按下：速度 ↔ 音量；长按 = **锁定 / 解锁** | 旋钮按下 |
| 鼠标**左键** | PLAY | PLAY |
| 鼠标**右键** | MENU | MENU |
| 鼠标**中键**（滚轮按下） | PRACTICE | PRACTICE |
| 鼠标**后退 / 前进**（按键 4 / 5） | PREV / NEXT | PREV / NEXT |
| 鼠标**滚轮** | 旋钮：速度或音量（向上 = 更快 / 更响） | 移动（向上 = 列表向上） |

在练习界面中，设备按键类键遵循用户手册中的练习按键表。需要播放器的直接键（PgUp、Home、S、R、……）在那里不起作用。

当控制被锁定时（长按 Tab 或旋钮），直接键会显示
"Locked: hold Tab or the knob"（已锁定：长按 Tab 或旋钮解锁）且不起作用。设备按键类键的行为与被锁定的按键相同。

表中未列出的按键被忽略。特殊按键不读取：
* Caps Lock 和 Num Lock 指示灯保持熄灭，因为不发送 LED 报告；
* 媒体键（音量、播放）位于单独的 "consumer"（消费类控制）接口中，不读取该接口（第 11 节）。

---

## <a id="8-settings-messages-and-console"></a>8. 设置、消息和控制台

**设置：** `usb_keys`（设置 → *USB keyboard*，开 / 关，默认开；
`config.ini` 键名 `usb_keys`，0 / 1）。关闭意味着：
* 端口永远不会成为主机；
* 在 PCB 上，TUSB320 保持关断（仅 Rd，与
  rev 0.1 完全相同）。

**显示屏上的消息**

| 消息 | 含义 |
|---|---|
| Keyboard ready / Mouse ready / Keyboard + mouse ready | 枚举完成，按键可用 |
| Keyboard / mouse removed | 已拔出 |
| USB: device does not answer | 对第一个请求无应答：设备损坏、线缆或转接头不良 |
| USB: device refused setup | 枚举的后续某一步失败了 3 次 |
| USB: short device descriptor / short config descriptor / bad config descriptor | 设备发送的描述符有误 |
| USB: USB hubs are not supported | 集线器，或内置集线器的键盘 |
| USB: not a keyboard or mouse | 例如 U盘、没有鼠标接口的游戏手柄、耳机 |
| USB: no keyboard or mouse | 找到了 HID 接口，但都无法完成设置 |
| USB: device stopped answering | 运行时所有管道均连续出现 25 次错误 |
| USB: too much current, 5 V off | 过流；拔出转接头以复位 |

**控制台**（USB 串口，[user_manual.md](user_manual.zh-CN.md#serial-console)）：`status` 命令会输出一行
`usbhost:`，例如：

```
usbhost: role HOST  tc on (DRP)  port ready LS  dev 046D:C31C ready kbd 1 mouse 0  reports 42  errors 0
```

| 字段 | 取值 |
|---|---|
| role | `device`、`HOST`、`FAULT (over-current)`；`(ext 5V)` = VBUS 来自外部 |
| tc（PCB） | `off (Rd only)`、`starting`、`on (DRP)`、`MISSING`（地址 0x60 无应答） |
| port | `off`、`waiting`（尚未连接任何设备）、`ready`；然后是 `LS` / `FS` |
| dev | VID:PID，然后是 `none` / `enumerating` / `ready` / `failed` |
| reports | 收到的报告数；打字时应不断增加 |
| errors | 启动以来的传输错误数 |
| last text | 失败消息（如有） |

日志（`LOGI`）也会记录每一次状态变化，并附带 VID:PID。

---

## <a id="9-bench-checks-to-do-nothing-below-has-been-run-yet"></a>9. 工作台检查（待完成：以下各项均尚未执行）

先用 Discovery 板：它不需要新硬件。

| # | 检查 | 预期结果 |
|---|---|---|
| 1 | Discovery，OTG 转接头 + 有线键盘插入 CN5，板子通过 CN1 供电 | 1 s 内显示 "Keyboard ready"；`status`：`role HOST`、`port ready LS`、`kbd 1` |
| 2 | 打字 | `reports` 增加；第 7 节中的每个按键在播放器界面和菜单中都按表中所述工作 |
| 3 | 空格：单击、双击、长按 | 播放 / 暂停、停止、关机。与 PLAY 按键对比 |
| 4 | 按住 Right，然后按住 Up | Right：按住期间快进。Up：0.5 s 后速度每 80 ms 持续上升 |
| 5 | 有线鼠标；然后是无线套装的接收器 | 按键、滚轮。接收器："Keyboard + mouse ready" |
| 6 | 拔插 20 次，包括在打字过程中 | 始终显示 "removed" / "ready"，不死机，没有卡住的按键 |
| 7 | USB 集线器、U盘、手机 | 被拒绝并显示对应消息；设备继续正常运行 |
| 8 | 过流：通过转接头在 VBUS–GND 之间接一个 5 Ω / 5 W 电阻（1 A） | LD8 红灯亮，显示 "too much current"，5 V 关闭；拔出后恢复正常 |
| 9 | Discovery：改用 micro-B 线连接电脑 | U盘功能与以前一样工作 |
| 10 | PCB：MCU 保持在复位状态（BOOT/RESET），USB-C 口接充电器 | 正常充电（CHG_STAT 为低）：处于关断的 TUSB320 呈现 Rd |
| 11 | PCB：上电，不插任何东西 | 日志 "TUSB320 on (dual role)"；`tc on (DRP)` |
| 12 | PCB：只插转接头，不接键盘 | J5 VBUS 4.8–5.0 V；CHG_STAT 为高（不充电） |
| 13 | PCB：键盘 | 同 1–6；测量接与不接键盘时的电池电流（50 mA 键盘预计增加约 75 mA） |
| 14 | PCB：端口接电脑 | U盘功能与以前一样；VBUS 存在时为 `tc off (Rd only)` |
| 15 | PCB：设置 *USB keyboard* 为关，插转接头 + 键盘 | 无任何反应，没有 5 V |
| 16 | PCB：开启时用示波器观察 VBUS | 上升干净，无超过 5.25 V 的过冲，浪涌期间无 FAULT |

将结果记录到 [testing.md](testing.zh-CN.md)（调试上电步骤 28）。

---

## <a id="10-troubleshooting"></a>10. 故障排除

| 现象 | 检查 |
|---|---|
| 插入后完全没有反应 | 设置 *USB keyboard* 是否为开？`status`：`role` 是否仍为 `device`？Discovery：转接头是否为 OTG 转接头（ID 接 GND）？有些 "USB-C to A" 转接头是反方向用的（A 插头 → C 插座）。PCB：`tc` 必须为 `on (DRP)`；`MISSING` = TUSB320 在 I2C 上无应答（检查焊点、地址引脚） |
| `role HOST`，`port waiting` | 未检测到 D+/D− 上拉：VBUS 无电（请测量）、设备损坏，或是没有数据线的纯充电转接头 |
| "device does not answer" | 换一个键盘试试；全速设备配长线缆；复位时序（第 5.2 节） |
| "device refused setup" | 查看日志确定是哪一步；有些设备不喜欢 SET_IDLE（该处的 STALL 已被接受） |
| 按键可用，鼠标滚轮不可用 | 报告描述符解析器没有找到滚轮（布局不常见）；将描述符输出到日志（第 12 节） |
| A、R、S…… 等字母键对应错误 | 非美式布局：键码表示的是按键位置（第 6.1 节） |
| 单击空格反应迟缓 | 那是在等待可能的双击；如有需要可调低 *2x click ms* |
| "too much current" | 设备电流超过 0.6–1.0 A，或存在短路。带 USB 集线器的背光键盘是常见原因 |
| 电池耗电快 | 从电池消耗的电流约为键盘自身电流 ×1.5（第 2 节） |
| 拔下键盘后 U盘功能没有立即启动 | 它会被暂停 500 ms；之后再重新插入电脑线缆 |

---

## <a id="11-limits"></a>11. 限制

* **尚未在硬件上测试**（第 9 节）。
* **不支持集线器**：每个端口只能接一个设备。支持集线器意味着要为其后面的低速设备实现分离事务（split transaction，`HCSPLT`、`LSDEV`）以及集线器类：这是一大步。
* **最多 2 条管道**：键盘 + 鼠标。第三个接口（例如媒体键）被忽略。
* **不支持媒体 / 消费类按键**（Usage Page 0x0C），**不支持键盘指示灯**（不发送
  SET_REPORT 输出），**不使用 X / Y 指针**。
* 插着键盘时**无法使用 U盘功能，也无法充电**（只有一个端口）。不支持带供电的 OTG "Y" 线。固件只保证在 VBUS 已存在时绝不再加上自己的 5 V。
* **按键位置为美式布局**（第 6.1 节）。
* **不检查 `bMaxPower`。** 请求电流超过端口供电能力的设备只会被限流电路制止。

---

## <a id="12-changing-the-code"></a>12. 修改代码

* **修改按键：** 编辑 `app/app.c` 中的 `hid_key()`。键码是
  `drv/usb_hid.h` 中的 `HID_KEY_*` 常量（字母使用
  `HID_KEY_LETTER('x')`）；新常量从 Usage Tables（PDF
  pp. 90–92）中查找添加。如果某个键应表现得像设备按键，就在第一个 `switch` 中把它映射到一个
  `HB_*`。同时更新其上方的注释、本指南第 7 节、`tools/docs/gen_pictures.py` 中的 `diagram_usbkb_keymap()` 以及用户手册。
* **鼠标按键：** `on_hid_event()` 中的 `k_mouse_hb[]`。
* **新的设备类型**（例如游戏手柄、消费类按键）：
  1. 在 `hid_parse_mouse()` 旁边添加一个解析器；
  2. 在 S_CFG 步骤中选择接口；
  3. 发出新的事件类型；
  4. 先在 `tests/host/test_hid.c` 中添加模拟设备和检查。
* **调试枚举：** 在 `usb_hid.c` 的描述符步骤之后添加带 `s_cbuf` 的 `LOGI`。不要把它放在 2 ms 的轮询路径中。
* **运行测试：** `tests/host/build.ps1`（全部 PC 测试，包括 HID），然后对两种板子运行 `tests/target/compile_check.ps1`。参见
  [testing.md](testing.zh-CN.md)。
* **规则：**
  * `usb_hid.c` 中不要有寄存器访问，这样 PC 测试才能继续覆盖它；
  * `usb_port.c` 中绝不阻塞（音频在同一个循环中运行）；
  * 保持安全的引脚默认状态（第 3.4 节）。

---

## <a id="13-sources"></a>13. 资料来源

全部位于 [`datasheets/`](datasheets/) 中，校验和见 `datasheets/SHA256SUMS`，
下载地址见 [`datasheets/README.md`](datasheets/README.zh-CN.md)。其中 STM32 的 ST 文档（RM0090、STM32F429 / STM32F407 数据手册、UM1472、MB997、AN4879）除外：它们不在仓库中，请从该 README 中的链接下载。

| 文件 | 内容 | 使用于章节 |
|---|---|---|
| `FSC-BT1036_AT_command_set_r6.2.pdf` | Feasycom AT 命令集 r6.2，第 3.7 节 HID（pp. 43–45） | 1 |
| `RM0090_STM32F407_reference_manual.pdf` | ST RM0090 rev 23，第 34 章 OTG_FS：主机寄存器（pp. 1274–1289），主机初始化和编程模型 34.17.2–34.17.4（pp. 1324–1336） | 1, 5 |
| `USB_2.0_specification.pdf` | USB 2.0：7.1.7 时序（pp. 178–181），第 9 章请求和描述符（pp. 271–297） | 5 |
| `USB_HID_1.11_specification.pdf` | HID 1.11：报告描述符条目 6.2.2（pp. 33–52），类请求 7.2（pp. 60–64），启动报告附录 B（pp. 69–71） | 5, 6 |
| `USB_HID_Usage_Tables_1.5.pdf` | HID Usage Tables 1.5：Generic Desktop（p. 33），Keyboard / Keypad（pp. 90–92） | 6, 7, 12 |
| `USB_OTG_and_Embedded_Host_supplement_2.0.pdf` | OTG 2.0：ID 引脚，Micro-A 插头 = ID FALSE（pp. 13, 24） | 2, 3.5 |
| `TUSB320_datasheet.pdf` | TI TUSB320：引脚（p. 4），电池耗尽（7.4.3，p. 14），关断（7.4.4，p. 15），寄存器（pp. 16–19），t<sub>I2C_EN</sub>（p. 7） | 3 |
| `TPS61023_datasheet.pdf` | TI TPS61023 升压：典型应用图 8-1，电感表 8-2（p. 14），软启动（p. 5） | 3 |
| `STMPS2141_datasheet.pdf` | ST STMPS2141：引脚（p. 8），FAULT（p. 9），反向阻断 3.4（p. 10），限流（p. 14） | 3 |
| `MCP73831_datasheet.pdf` | Microchip MCP73831：PROG 开路 = 充电器关闭（p. 13） | 3 |
| `2N7002_datasheet.pdf` | onsemi NDS7002A / 2N7002（Q3） | 3 |
| `AO3400A_datasheet.pdf` | AOS AO3400A（Q2） | 3 |
| `MB997_STM32F407G-DISC1_schematic_E01.pdf` | Discovery 原理图，第 6 页 USB_OTG_FS（PA10 ID、PC0、PD5、LD8） | 3.5 |
| `UM1472_STM32F407G-DISC1_user_manual.pdf` | Discovery 用户手册，USB OTG 章节 | 3.5 |
