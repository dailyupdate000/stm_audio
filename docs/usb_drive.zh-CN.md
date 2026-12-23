[English](usb_drive.md) | 简体中文

# <a id="usb-drive-mass-storage-and-the-stm32-otg_fs-peripheral"></a>U盘（USB 大容量存储）与 STM32 OTG_FS 外设

本指南从插头到寄存器全面介绍 U盘功能。将设备插入电脑后，microSD 卡会显示为一个普通的 U盘，因此无需取出存储卡即可从笔记本电脑复制音频文件。

本文面向需要构建、调试或修改该功能的开发者，他们可能处于**离线**环境。本文所依据的每一份标准和数据手册都以原始 PDF 形式存放在 [`datasheets/`](datasheets/) 中。引用会给出文件名、章节号和 **PDF 页码**（即 PDF 阅读器显示的页码），方便直接跳转。完整清单见[第 13 节](#13-sources)。

| 如果你想…… | 请阅读 |
|---|---|
| 使用该功能 | [user_manual.zh-CN.md](user_manual.zh-CN.md#usb-drive)（简要），或本文第 1 节 |
| 理解设计 | 第 2–3 节 |
| 调试枚举 / 寄存器驱动 | 第 4–6 节和第 11 节 |
| 调试文件复制 / SCSI 错误 | 第 7–8 节和第 11 节 |
| 修改 PCB | 第 10 节和 [`../hardware/README.zh-CN.md`](../hardware/README.zh-CN.md) |
| 安全地修改代码 | 第 12 节 |

状态：协议层通过了 67 项主机端检查（`tests/host/test_usb.c`）。寄存器驱动已针对两块板子通过编译检查。**目前尚未在硬件上运行过**：下文的速度均为估计值，[testing.zh-CN.md](testing.zh-CN.md) 中硬件检查清单的第 27 步仍有待完成。

---

## <a id="1-what-the-user-sees"></a>1. 用户看到的情况

1. 设备已开机。用一根 USB **数据**线连接电脑（PCB：USB-C；Discovery：micro-USB **CN5**，不是 ST-LINK 插座）。
2. 大约 1 s 后，电脑完成对设备的枚举。固件停止播放、练习或录音，保存播放位置和设置，卸载存储卡，振动一次，并显示 **USB drive**（U盘）界面。
3. 电脑挂载该驱动器（"AudioBuddy SD card"）。无需安装驱动：Windows、macOS、Linux 和 Android 都内置了该类驱动。
4. 用户在电脑上弹出驱动器。固件收回存储卡并重新挂载，重新打开上一个文件（暂停状态），并显示 *Ejected*（已弹出）。

![U盘界面](images/screen_usb.svg)

其他退出方式：拔出数据线（*USB unplugged*，USB 已拔出）；长按 **MENU**（在拔出数据线之前 USB 保持关闭）；设置 `usb_drive = 0`；或者电脑停止与设备通信达 3 s（*USB stopped*，USB 已停止）。墙插充电器永远不会配置设备，因此单纯充电绝不会打断播放。

## <a id="2-words-used-here"></a>2. 本文术语

| 术语 | 含义 |
|---|---|
| **OTG_FS** | "USB on-the-go full-speed"，STM32 内置的 USB 控制器，自带 PHY（PCB 上的 STM32F429 与 Discovery 板上的 STM32F407 中是同一个模块）（RM0090 第 34 章，PDF p. 1228）。它既可作主机，也可作设备。 |
| **OTG** | USB-IF 的补充规范，允许同一端口在主机与设备角色之间切换（[`USB_OTG_and_Embedded_Host_supplement_2.0.pdf`](datasheets/USB_OTG_and_Embedded_Host_supplement_2.0.pdf)）。**U盘功能只使用设备角色。** 作为 U盘时，STM32 被强制为设备模式（FDMOD），没有 SRP / HNP / ADP。按该补充规范的说法，此时设备是一个 "peripheral-only B-device"（仅外设 B 设备）（第 2.3 节）。主机角色用于 USB 键盘或鼠标，是另一个独立功能，它改为强制主机模式（FHMOD）：[usb_keyboard.zh-CN.md](usb_keyboard.zh-CN.md)。 |
| **Device / peripheral（设备 / 外设）** | USB 中应答的一方。这里指 Audio Buddy。 |
| **Host（主机）** | 电脑。它提供 VBUS 供电，发起每一次传输，并掌控总线。 |
| **Full speed (FS)（全速）** | 12 Mbit/s。OTG_FS 在设备模式下无法更快（AN4879 table 7，PDF p. 8）。 |
| **Endpoint (EP)（端点）** | 设备中带编号的数据通道。EP0 = 控制（setup、描述符）。EP1 IN (0x81) 和 EP1 OUT (0x01) = U盘的批量数据。 |
| **Enumeration（枚举）** | 主机读取描述符、分配地址并选择配置（USB 2.0 第 9.1.2 节，PDF p. 271）。 |
| **MSC** | Mass Storage Class，大容量存储类（类代码 08h）。 |
| **BOT** | Bulk-Only Transport，仅批量传输：MSC 命令如何通过两个批量端点传送（CBW → 数据 → CSW）。 |
| **SCSI** | BOT 内部使用的命令集（READ(10)、WRITE(10)、INQUIRY……）。接口子类 06h = "SCSI transparent command set"（SCSI 透明命令集）。 |
| **CBW / CSW** | Command Block Wrapper，命令块封装（31 字节，主机 → 设备）和 Command Status Wrapper，命令状态封装（13 字节，设备 → 主机）。 |
| **LBA** | 逻辑块地址 = 存储卡上的扇区号（512 字节块）。 |
| **Sense data（检测数据）** | SCSI 设备对 REQUEST SENSE 返回的错误详情：key / ASC / ASCQ。 |

## <a id="3-the-design-in-one-picture"></a>3. 一张图看懂设计

![U盘：各部分分工](images/usb_system.svg)

<details><summary>同一张图的文本版（供纯文本编辑器查看）</summary>

```
  computer (host)                               Audio Buddy (STM32F429)
  ───────────────                               ──────────────────────────────────────────────
                     VBUS 5 V ─────────────────> PA8 (PCB, R35/R36 divider) / PA9 (Discovery)
                                                   │ usb_poll(): 50 ms debounce
                     D+ / D- (12 Mbit/s) <───────> PA12 / PA11 (AF10)  ── OTG_FS core + PHY
                                                   │
  EP0 control  ──── SETUP / IN / OUT ─────────────>│ OTG_FS_IRQHandler (priority 6) -> HAL_PCD_IRQHandler
                                                   │   HAL_PCD_SetupStageCallback() -> usb_std_setup()
                                                   │     descriptors, SET_ADDRESS, SET_CONFIGURATION,
                                                   │     GET_STATUS, CLEAR_FEATURE(HALT), MSC reset, Get Max LUN
                                                   │
  EP1 OUT bulk ──── CBW, WRITE data ──────────────>│ HAL: RX FIFO -> 2 KB buffer, then DataOutStageCallback
  EP1 IN  bulk <─── READ data, replies, CSW ───────│ HAL: buffer -> TX FIFO (refilled when half empty), DataInStageCallback
                                                   │
                                                   │ main loop: usb_process() in app.c
                                                   │   usb_poll() -> msc_poll() up to 8 steps per pass
                                                   │     CBW -> SCSI command -> sd_read()/sd_write()
                                                   │        (4 sectors = 2 KB at a time) -> CSW
                                                   │
                                                   └─ microSD on SPI1 (FatFs unmounted while USB has it)
```

</details>

三个文件，分为三层：

| 文件 | 层次 | 交互对象 | 可移植？ |
|---|---|---|---|
| `firmware/stm32/src/drv/usb_otg.c` / `.h` | 通过 STM32Cube HAL 的 PCD 驱动操作 OTG_FS：FIFO 划分、中断与 HAL 回调、VBUS、连接 / 断开 | 硬件（经由 `HAL_PCD`） | 否（仅限 STM32F4） |
| `firmware/stm32/src/drv/usb_std.c` / `.h` | USB 第 9 章：描述符和标准请求、MSC 类请求 | 无（仅是 8 字节 SETUP 的纯函数） | 是，有单元测试 |
| `firmware/stm32/src/drv/usb_msc.c` / `.h` | BOT 状态机和 SCSI 命令 | `usbd_*()` 端点调用（由 usb_otg.c 提供）和 `sd_*()` | 是，有单元测试 |

由应用层（`app/app.c`：`usb_process`、`usb_enter`、`usb_leave`）决定存储卡归谁所有（第 9 节）。

设计遵循两条原则：

* **中断从不访问 SD 卡。** 一次 SD 写入可能耗时数毫秒，而 USB 内核必须在微秒级时间内应答 EP0。因此中断只在 FIFO 与缓冲区之间搬运 64 字节的数据包，存储卡访问由主循环中的 `msc_poll()` 完成。即使主循环正忙，枚举也能正常进行。
* **存储卡只有一个所有者。** FatFs（播放器）和电脑绝不能同时使用存储卡。两者各自维护对 FAT 和目录的认知，两个写入方会把它写坏。存储卡要么完整移交，要么完整收回。

## <a id="4-otg_fs-on-the-stm32f429--stm32f407"></a>4. STM32F429 / STM32F407 上的 OTG_FS

主要参考：[`RM0090_STM32F407_reference_manual.pdf`](https://www.st.com/resource/en/reference_manual/rm0090-stm32f405415-stm32f407417-stm32f427437-and-stm32f429439-advanced-armbased-32bit-mcus-stmicroelectronics.pdf)，第 34 章（PDF pp. 1228–1368）。

自从改用 STM32Cube HAL（[设计决策 D6](design_decisions.zh-CN.md#d6-drivers-on-the-stm32cube-hal)）以来，`usb_otg.c` 通过 ST 的 PCD 驱动（`stm32f4xx_hal_pcd.c`、`stm32f4xx_hal_pcd_ex.c`）及其内核层 `stm32f4xx_ll_usb.c` 驱动内核，这些文件都在 `firmware/stm32/third_party/stm32f4xx_hal_driver/` 中。因此下文的大部分寄存器步骤都在 HAL 内部完成；RM0090 的引用仍然说明了发生了什么以及原因。只有在 HAL 没有合适函数的地方，`usb_otg.c` 才直接操作内核：无需 25 ms 忙等即可强制设备模式（4.3），以及在没有数据阶段的请求之后重新让 EP0 准备接收 SETUP（内核层的 `USB_EP0_OutStart()`，4.5）。

| 主题 | RM0090 章节 | PDF 页码 |
|---|---|---|
| 概述、特性、引脚 | 34.1–34.3 | 1228–1232 |
| 外设（设备）模式、端点 | 34.5 | 1234–1237 |
| 数据 FIFO、设备 FIFO 架构 | 34.10–34.11 | 1246–1248 |
| FIFO RAM 分配，设备模式 | 34.13.1 | 1249–1250 |
| 中断 | 34.15 | 1251 |
| 寄存器映射（CSR 存储器映射） | 34.16.1 | 1254 |
| 全局寄存器（GUSBCFG、GRSTCTL、GINTSTS、GRXSTSP、GCCFG……） | 34.16.2 | 1259–1279 |
| GUSBCFG：FDMOD（强制设备模式，等待 25 ms） | 34.16.2 | 1263 |
| TRDT 取值（table 204） | 34.16.2 | 1264 |
| 设备寄存器（DCFG、DCTL、DIEPCTL、DOEPCTL……） | 34.16.4 | 1290–1312 |
| DCTL：SDIS、SGONAK / CGONAK | 34.16.4 | 1291 |
| DIEPCTL0：收到 SETUP 时内核自动清除 STALL | 34.16.4 | 1298 |
| 内核初始化 | 34.17.1 | 1323 |
| 设备初始化 | 34.17.3 | 1324 |
| 设备编程模型：复位时的端点初始化、SetAddress、SetConfiguration | 34.17.5 | 1341–1342 |
| 操作模型：读取数据包、禁用 OUT 端点 | 34.17.6 | 1343–1348 |

### <a id="41-pins-and-clock"></a>4.1 引脚与时钟

| 信号 | 引脚 | 设置 |
|---|---|---|
| D- | PA11 | AF10，最高速（`HAL_GPIO_Init`） |
| D+ | PA12 | AF10，最高速 |
| VBUS 检测（PCB） | PA8 | GPIO 输入，**无上下拉**（33k/82k 分压，第 10 节） |
| VBUS 检测（Discovery） | PA9 | GPIO 输入，下拉 |
| ID | PA10 | 未使用 |

* USB 内核需要**精确的 48 MHz**：全速设备必须以 12.000 Mbit/s ±0.25 % 的速率发送（USB 2.0 7.1.11，PDF p. 187）。`clock_init()` 从主 PLL 获取该时钟（`HAL_RCC_OscConfig()`）：HSE 8 MHz，PLLM = 8，PLLN = 336，PLLQ = 7 → 336 MHz / 7 = 48 MHz。同一个 PLL 还提供 SYSCLK 168 MHz（PLLP = 2）。AN4879 第 2.4 节（PDF p. 10）：使用 PLL 时，时钟必须来自晶振（HSE），而不能来自 RC 振荡器。
* AHB 为 168 MHz，远高于 OTG_FS 所需的 14.2 MHz 最低值（AN4879，PDF p. 11）。因此 **TRDT = 6**，即 AHB ≥ 32 MHz 时的取值（RM0090 table 204，PDF p. 1264）。HAL 在 `ENUMDNE` 时根据读到的 HCLK 自行设置它。
* **内核中的 VBUS 检测已关闭**（`Init.vbus_sensing_enable = 0`，于是 HAL 设置 `GCCFG.NOVBUSSENS = 1`）。固件改为通过普通 GPIO 读取 VBUS。在 Discovery 板上，这样可以空出 PA9；在 PCB 上，VBUS 只经过分压器才接到 STM32。启用 NOVBUSSENS 后，内核会认为 VBUS 始终有效，因此由固件自己负责整体开启和关闭内核（第 5 节），HAL 的连接 / 断开回调也永远不会触发。

### <a id="42-fifo-ram-125-kb--320-words"></a>4.2 FIFO RAM（1.25 KB = 320 字）

OTG_FS 有 1.25 KB 数据包 RAM，由一个接收 FIFO 和每个 IN 端点各一个发送 FIFO 共享（RM0090 34.10，PDF p. 1246）。我们的布局在 `core_init()` 中用 `HAL_PCDEx_SetRxFiFo()` 和 `HAL_PCDEx_SetTxFiFo()` 设置：

| FIFO | 大小（32 位字） | 起始地址 | 满足的规则（RM0090 34.13.1，PDF p. 1249） |
|---|---|---|---|
| RX（所有 OUT 端点 + SETUP） | 128 (512 B) | 0 | ≥ SETUP 所需 10 + 全局 OUT NAK 所需 1 + 两个背靠背数据包所需 2 × (64/4 + 1) + 每个 OUT 端点 1 = 47 |
| TX EP0 | 16 (64 B) | 128 | ≥ EP0 最大包长（64 B） |
| TX EP1 | 128 (512 B) | 144 | ≥ 64 B；空间越大，重新填充次数越少（RM0090："results in better performance"（性能更好）） |
| 未使用 | 48 | 272 | |

HAL 把各个 TX FIFO 依次排在 RX FIFO 之后，因此起始地址由大小决定。这些大小与寄存器级驱动中的相同。

### <a id="43-start-up-sequence-core_start--30-ms--core_init"></a>4.3 启动顺序（`core_start()` → 30 ms → `core_init()`）

按照 RM0090 34.17.1 内核初始化（PDF p. 1323）和 34.17.3 设备初始化（PDF p. 1324）进行。大部分寄存器操作都在 `HAL_PCD_Init()` 内部完成（`stm32f4xx_ll_usb.c` 中的 `USB_CoreInit`、`USB_SetCurrentMode`、`USB_DevInit`）：

| 步骤 | 调用 | 发生了什么，以及原因 |
|---|---|---|
| 1 | `__HAL_RCC_USB_OTG_FS_CLK_ENABLE()`，`__HAL_RCC_USB_OTG_FS_FORCE_RESET()` / `RELEASE_RESET()` | 打开时钟；整个模块恢复到复位状态（清除上一次会话或主机模式遗留的状态） |
| 2 | `usb_pins(1)`：PA11 / PA12 设为 AF10 | 将 PHY 连接到引脚 |
| 3 | **直接写** `GUSBCFG`：`PHYSEL = 1`，`FDMOD = 1`，`FHMOD = 0` | 使用内置全速 PHY，强制设备模式。之所以手动写，是因为 HAL 没有只选择模式而不忙等其生效的函数 |
| 4 | **等待 ≥ 25 ms**（非阻塞：`PH_MODE_WAIT`，30 ms） | RM0090 FDMOD 位说明（PDF p. 1263）："the application must wait at least 25 ms before the change takes effect"（应用程序必须至少等待 25 ms，更改才会生效）。`HAL_PCD_Init()` 会再次设置该模式，并忙等直到 `GINTSTS.CMOD` 显示该模式；过了这 30 ms 之后，那次等待会立即结束，而不会让音频循环停顿 25 ms |
| 5 | `HAL_PCD_Init()`：4 个端点，全速，不用 DMA，内置 PHY，关闭 SOF，关闭 VBUS 检测 | 内核软复位（先等待 `AHBIDL`，再 `CSRST`），打开收发器（`GCCFG.PWRDWN`），`NOVBUSSENS`，设备模式，`DCFG` 设为全速，禁用所有端点并清除其标志，设置中断屏蔽；D+ 上拉保持**关闭**（`DCTL.SDIS = 1`）：在准备就绪之前，电脑不能看到我们 |
| 6 | `HAL_PCDEx_SetRxFiFo()`、`HAL_PCDEx_SetTxFiFo(0)`、`HAL_PCDEx_SetTxFiFo(1)`，然后对 EP0 IN、EP1 IN 和 EP0 OUT 调用 `HAL_PCD_EP_Flush()` | FIFO 大小（4.2）；重新划分后清空 FIFO |
| 7 | `HAL_NVIC_SetPriority(OTG_FS_IRQn, 6, 0)`，清除挂起，使能 | 低于音频 DMA（1/2）和蓝牙 UART（5）；不留另一角色遗留的中断 |
| 8 | `HAL_PCD_Start()` | 打开全局中断（`GAHBCFG.GINT`），`DCTL.SDIS = 0`：D+ 上拉开启，电脑此时检测到一个全速设备 |

第 4 步的等待是 `usb_poll()` 中的一个状态，而不是延时，因此等待期间播放器仍在运行。

`core_stop()` 执行相反的操作：关闭中断，`HAL_PCD_Stop()`（关闭全局中断，关闭上拉：U盘从电脑上消失，清空 TX FIFO），然后对该外设做一次 RCC 复位，把所有 OTG 寄存器恢复为复位值，从而也关闭了收发器（HAL 没有单独的函数做这件事），关闭时钟，PA11/PA12 恢复为输入。

### <a id="44-the-interrupt-otg_fs_irqhandler"></a>4.4 中断（`OTG_FS_IRQHandler`）

两个角色共用一个 OTG_FS 中断，`OTG_FS_IRQHandler` 只在 `usb_otg.c` 中定义。它询问内核当前运行的角色（`USB_GetMode()`，`GINTSTS.CMOD`），然后调用 `HAL_PCD_IRQHandler()`（设备，即本驱动）或 `HAL_HCD_IRQHandler()`（主机，`usb_host.c`）。在设备模式下，由 HAL 处理各个标志，并回调 `usb_otg.c` 中的函数。这些回调是 HAL 的弱函数（`USE_HAL_PCD_REGISTER_CALLBACKS = 0`）；没有其他文件定义它们。

| 标志 | 由 HAL 完成 | usb_otg.c 中的回调 |
|---|---|---|
| `USBRST` | 电脑复位了总线：所有 OUT 端点回 NAK，解除 EP0 中断屏蔽，地址归 0，为接收 SETUP 准备好 EP0（`STUPCNT = 3`，RM0090 34.17.5 "Endpoint initialization on USB reset"（USB 复位时的端点初始化），PDF p. 1341） | |
| `ENUMDNE` | 速度协商完成；EP0 最大包长 = 64，按我们的 HCLK 设置 TRDT | `HAL_PCD_ResetCallback()`：把 EP0 打开为 64 字节控制端点，关闭 EP1，回到未配置状态，调用 `msc_reset()` |
| `RXFLVL` | 从 GRXSTSP 弹出一个状态字，然后读取数据包：SETUP → `hpcd->Setup`，OUT 数据 → 当前传输的缓冲区（弹出期间屏蔽 RXFLVL，正如 RM0090 34.17.6 "Packet read from FIFO"（从 FIFO 读取数据包）所要求，PDF p. 1343） | |
| `OEPINT` | EP0 `STUP`；OUT 端点上的 `XFRC` | `HAL_PCD_SetupStageCallback()`（4.5）；`HAL_PCD_DataOutStageCallback()`：EP1 批量 OUT 传输完成 |
| `IEPINT` | `TXFE`：把缓冲区中的后续数据包复制到 TX FIFO；IN 端点上的 `XFRC` | `HAL_PCD_DataInStageCallback()`：EP0 应答已发出 → 接收 OUT 状态包；EP1 整个 IN 传输已被确认 → `usbd_in_done()` |
| `USBSUSP` / `WKUPINT` | | `HAL_PCD_SuspendCallback()` / `HAL_PCD_ResumeCallback()`：电脑休眠 / 唤醒（在屏幕上显示） |

SOF、连接和断开回调定义为空函数：SOF 没有打开，内核的 VBUS 检测也已关闭。

**主循环与中断。** 主循环（下文的 `usbd_*()`）只在屏蔽 `OTG_FS_IRQn` 时调用 `HAL_PCD_*` 函数（`irq_off()` / `irq_on()`）：HAL 句柄有一个锁（`__HAL_LOCK`），否则中断可能发现它已被占用，而且双方会修改同一组端点寄存器。

### <a id="45-ep0-and-hal_pcd_setupstagecallback"></a>4.5 EP0 与 `HAL_PCD_SetupStageCallback()`

`HAL_PCD_SetupStageCallback()` 将 8 个 SETUP 字节传给 `usb_std_setup()`。该函数是纯函数：它填写一个 `usb_ctrl_t`，指明 **stall**（停止）、**发送这些字节**或**仅状态阶段**，外加一个动作（设置地址、配置、清除 halt、MSC 复位）。随后回调函数用 HAL 调用按其指示执行：

* 被中止的控制传输遗留的过时 EP0 IN 应答会先被丢弃（对 EP0 IN 调用 `HAL_PCD_EP_Abort()` + `HAL_PCD_EP_Flush()`），否则下一个应答会使 64 字节的 FIFO 溢出。
* 数据 IN 应答（描述符）用 `HAL_PCD_EP_Transmit()` 以**单个数据包**发出。长于 `wLength` 的应答会被截断。每个应答都能放进一个数据包（最大的是 50 字节的序列号字符串），且没有一个恰好是 64 字节，因此永远不需要零长度包（USB 2.0 8.5.3.2 "Variable-length Data Stage"（可变长度数据阶段），PDF p. 256）。应答发出后，`HAL_PCD_DataInStageCallback()` 启动零长度的 OUT 状态阶段（长度为 0 的 `HAL_PCD_EP_Receive()`）；收到后，HAL 自己重新让 EP0 准备接收 SETUP。**如果你添加了长于 64 字节的描述符**，请注意 `USB_EPStartXfer()` 会把 EP0 IN 传输截成一个数据包，因此剩余部分必须在 `HAL_PCD_DataInStageCallback()` 中发送。
* 没有数据阶段的请求以零长度的状态 IN 包应答，并用内核层函数 `USB_EP0_OutStart()` 重新让 EP0 准备接收 SETUP：`HAL_PCD` 只在总线复位、STALL 和 OUT 状态阶段之后自己这样做。
* `SET_ADDRESS`：`HAL_PCD_SetAddress()` 立即写入 `DCFG.DAD`，即在状态阶段**之前**。OTG 内核会在状态 IN 发出之前保持旧地址，所以这样做是正确的（RM0090 34.17.5 "Endpoint initialization on SetAddress command"（SetAddress 命令时的端点初始化），PDF p. 1342）。
* `SET_CONFIGURATION 1` 用 `HAL_PCD_EP_Open()` 打开 EP1 IN/OUT（批量，64 字节，DATA0，EP1 IN 使用 TX FIFO 1），`SET_CONFIGURATION 0` 关闭它们（RM0090 PDF p. 1342）。
* 不支持的请求以 EP0 IN 和 OUT 上的 STALL 应答（`HAL_PCD_EP_SetStall()`）。下一个 SETUP 到来时，内核会自行清除该 STALL（DIEPCTL0.STALL，RM0090 PDF p. 1298）。

### <a id="46-bulk-endpoints-usbd_-used-by-usb_mscc"></a>4.6 批量端点（`usbd_*`，供 usb_msc.c 使用）

usb_msc.c 只看到六个调用，全部定义在 usb_otg.c 中：

| 调用 | 含义 | 底层的 HAL |
|---|---|---|
| `usbd_out_start(buf, len)` / `usbd_out_done(&got)` | 在 EP1 OUT 上接收最多 `len` 字节；收满 `len` 字节或收到短包后完成 | `HAL_PCD_EP_Receive()`；`got` 来自 `HAL_PCD_EP_GetRxCount()`。如果 EP1 OUT 仍处于就绪状态（某次传输因复位恢复而中断），则只更换 HAL 句柄中的缓冲区：下一个 CBW 是短包，无论如何都会结束那次传输 |
| `usbd_in_start(buf, len)` / `usbd_in_done()` | 在 EP1 IN 上以 64 字节数据包发送 `len` 字节 | `HAL_PCD_EP_Transmit()`；每当 TX FIFO 半空时由 HAL 补充数据 |
| `usbd_stall(ep)` / `usbd_halted(ep)` | 设置 halt；查询电脑是否已将其清除 | `HAL_PCD_EP_SetStall()` |
| `usbd_abort()` | 停止两个方向（MSC 复位） | 对 EP1 IN 调用 `HAL_PCD_EP_Abort()` + `HAL_PCD_EP_Flush()` |

关闭 EP1（`SET_CONFIGURATION 0`、总线复位、断电）：EP1 IN 用 `HAL_PCD_EP_Abort()` 停止（`SNAK` + `EPDIS`，然后等待端点被禁用，最长 `HAL_USB_TIMEOUT`），用 `HAL_PCD_EP_Close()` 关闭，并刷新 TX FIFO 1。EP1 OUT 只用 `HAL_PCD_EP_Close()` 关闭（`SNAK` + `EPDIS`，关闭 `USBAEP`）：对 OUT 端点调用 `HAL_PCD_EP_Abort()` 会等待一个 RX FIFO 条目并把它弹出，这可能会吞掉一个 SETUP。（寄存器级驱动使用的是 RM0090 34.17.6 "Disabling an OUT endpoint"（禁用 OUT 端点）中的全局 OUT NAK 顺序，PDF p. 1347；ST 自己的 USB 设备协议栈就是按现在这种方式关闭端点的。）

`CLEAR_FEATURE(ENDPOINT_HALT)`：`HAL_PCD_EP_ClrStall()` 清除 STALL 位，并将批量端点的数据翻转位复位为 DATA0（`SD0PID`）。USB 2.0 第 9.4.5 节（PDF p. 284）要求"always"（始终）这样做，即使该端点并未处于 halt 状态。

## <a id="5-vbus-connect-disconnect-usb_poll"></a>5. VBUS、连接、断开（`usb_poll()`）

![USB 连接状态](images/usb_connect.svg)

<details><summary>同一张图的文本版（供纯文本编辑器查看）</summary>

```
            cable in (VBUS high 50 ms)      30 ms later          host: SET_CONFIGURATION
  PH_OFF ────────────────────────────> PH_MODE_WAIT ─────────> PH_ON ─────────────────────> configured
     ^          and usb_drive = 1        core_start()       core_init()                  (app: usb_enter)
     |          and not held off                            pull-up on
     └──────────────── VBUS low 50 ms, usb_drive = 0, MENU hold, power off: core_stop() ──────────┘
```

</details>

* **50 ms 去抖**，因为数据线插入时触点会抖动。
* 内核**仅在接有数据线时**上电。这样既省电，也保证电脑只会在固件准备就绪时看到设备。
* D+ 上拉（`SDIS = 0`，由 `HAL_PCD_Start()` 设置；`HAL_PCD_Stop()` 将其去掉）就是"我在这里"的信号（USB 2.0 7.1.7.3 连接与断开信令，PDF p. 177）。去掉上拉会让 U盘立即消失，效果如同拔线。
* `usb_shutdown()`（在 `app_power_off()` 中最先调用）在进入 STOP 模式之前关闭一切。

## <a id="6-descriptors-usb_stdc"></a>6. 描述符（`usb_std.c`）

| 描述符 | 关键取值 | 参考 |
|---|---|---|
| Device（设备） | USB 2.00，class 0（按接口定义），EP0 64 B，**VID 0x1209 / PID 0x0001**（pid.codes 测试 ID；在销售设备之前请申请你自己的 ID），字符串 1/2/3 | USB 2.0 9.6.1，PDF p. 289 |
| Configuration（配置） | 1 个接口，`bmAttributes = 0xC0`（**自供电**），`bMaxPower = 250`（= 500 mA） | USB 2.0 9.6.3，PDF p. 292–293 |
| Interface（接口） | class **08h**（大容量存储），subclass **06h**（SCSI 透明），protocol **50h**（Bulk-Only） | MSC overview tables 1 and 2，PDF pp. 11–12；BOT 4.3，PDF p. 11 |
| Endpoints（端点） | 0x81 批量 IN 64 B，0x01 批量 OUT 64 B | BOT 4.4，PDF pp. 11–12 |
| Strings（字符串） | "AudioBuddy"、"AudioBuddy SD card"，序列号 = STM32 96 位唯一 ID（`UID_BASE`），表示为 24 位十六进制数字 | BOT 4.1.1 要求序列号至少为 12 位十六进制数字（PDF p. 9） |
| Device qualifier（设备限定符） | **stall** | USB 2.0 9.6.2（PDF p. 292）：仅支持全速的设备 "must respond with a request error"（必须以请求错误应答） |

**为什么是自供电且声明 500 mA。** 设备有自己的电池，但也从 VBUS 充电。USB 2.0 9.6.3 恰好涵盖这种情况（PDF p. 293）："A device configuration that uses power from the bus and a local source reports a non-zero value in bMaxPower to indicate the amount of bus power required and sets D6."（同时使用总线电源和本地电源的设备配置，应在 bMaxPower 中报告非零值以表明所需的总线电流，并置位 D6。）充电器（MCP73831，R5 = 2.0k）最多吸取 500 mA。在配置之前，USB 只允许 100 mA（USB 2.0 7.2.1，PDF p. 199）。参见硬件 README 验证清单中的 "USB current"（USB 电流）一项。

## <a id="7-bulk-only-transport-usb_mscc"></a>7. Bulk-Only Transport（仅批量传输，`usb_msc.c`）

参考：[`USB_MSC_Bulk_Only_Transport_1.0.pdf`](datasheets/USB_MSC_Bulk_Only_Transport_1.0.pdf)。

| 主题 | BOT 章节 | PDF 页码 |
|---|---|---|
| Bulk-Only Mass Storage Reset（类请求 FFh） | 3.1 | 7 |
| Get Max LUN（类请求 FEh），应答 0 = 一个驱动器 | 3.2 | 7 |
| CBW 格式（签名 43425355h "USBC"、tag、长度、标志、LUN、CDB） | 5.1 | 13 |
| CSW 格式（签名 53425355h "USBS"、tag、residue、状态 0/1/2） | 5.2 | 14 |
| 数据传输条件、阶段错误、复位恢复 | 5.3 | 15–16 |
| 有效且有意义的 CBW | 6.2 | 17 |
| CBW 无效 → 两个端点都 stall，直到复位恢复 | 6.6.1 | 18 |
| **十三种情况** | 6.7 | 18–21 |

### <a id="71-one-command"></a>7.1 一条命令

![通过 Bulk-Only Transport 执行一次 READ(10)](images/usb_bot_sequence.svg)

<details><summary>同一张图的文本版（供纯文本编辑器查看）</summary>

```
 host                                   device (msc_poll states)
 ────                                   ─────────────────────────
 CBW (31 B) on EP1 OUT  ─────────────>  ST_ARM_CBW -> ST_CBW: check size, signature
                                         run the SCSI command (section 8)
 data:  READ  <── EP1 IN  ────────────  ST_DATA_IN : sd_read 4 sectors -> send 2 KB -> repeat
        WRITE ─── EP1 OUT ───────────>  ST_DATA_OUT: receive 2 KB -> sd_write 4 sectors -> repeat
 CSW (13 B) on EP1 IN  <─────────────  ST_CSW: tag copied from the CBW, residue, status
```

</details>

tag 从 CBW 复制到对应的 CSW 中，以便主机将两者匹配。residue（剩余量）是主机请求了但未收到的字节数（或主机发送了但设备未使用的字节数）。

### <a id="72-length-mismatches-the-13-cases"></a>7.2 长度不匹配：13 种情况

CBW 说明主机期望多少字节（**H**）以及传输方向。命令决定设备实际有多少字节（**D**）。BOT 6.7 列出了所有组合。`usb_msc.c` 将其归纳为三条规则：

| 情形 | BOT 情况 | 设备的处理 |
|---|---|---|
| H = D，方向相同 | 1 (Hn = Dn)，6 (Hi = Di)，12 (Ho = Do) | 正常；CSW 状态 0（命令失败则为 1） |
| H > D（主机期望的多于设备拥有的，包括 D = 0） | 4 (Hi > Dn)，5 (Hi > Di)，9 (Ho > Dn)，11 (Ho > Do) | 发送 / 接收 D 字节，然后 **STALL** 该批量端点；CSW 携带 residue H − D，在主机清除 stall 后发出（`ST_WAIT_HALT`） |
| H < D，或方向不同 | 2, 3, 7, 8, 10, 13 | CSW 状态 **2 = 阶段错误**；主机随后执行复位恢复 |

复位恢复（BOT 5.3.4，PDF p. 16）是指：发送类请求 *Bulk-Only Mass Storage Reset*，然后对 EP1 IN 和 EP1 OUT 发送 `CLEAR_FEATURE(HALT)`。收到**无效** CBW（长度或签名错误）后，BOT 6.6.1 规定设备将两个端点都 stall，"until a Reset Recovery"（直到复位恢复）。因此在该状态（`ST_NEED_RESET`）下，`msc_on_clear_halt()` 会拒绝单独的 CLEAR_FEATURE，只有类复位才能解除锁定。

## <a id="8-scsi-commands"></a>8. SCSI 命令

参考资料：

* [`SCSI_Commands_Reference_Manual_Seagate_RevJ.pdf`](datasheets/SCSI_Commands_Reference_Manual_Seagate_RevJ.pdf)：命令及检测数据格式。
* [`T10_SCSI_ASC_ASCQ_list.txt`](datasheets/T10_SCSI_ASC_ASCQ_list.txt)：每个 ASC/ASCQ 的标准含义。
* [`USB_MSC_UFI_Command_Specification_1.0.pdf`](datasheets/USB_MSC_UFI_Command_Specification_1.0.pdf)：READ FORMAT CAPACITIES。

| 操作码 | 命令 | 设备应答 | 参考（PDF 页码） |
|---|---|---|---|
| 00h | TEST UNIT READY | 成功；无卡时返回 NOT READY | Seagate 3.53 (p. 230) |
| 03h | REQUEST SENSE | 18 字节固定格式检测数据，随后将其清除 | Seagate 3.37 (p. 195)；格式见 table 27 (p. 56) |
| 12h | INQUIRY | 36 字节：直接访问（00h），**可移动**（RMB = 80h），SPC-2，厂商 "AudioBud"，产品 "SD card"，版本 "2.0"；仅支持 EVPD 页 00h | Seagate 3.6 (p. 92) |
| 1Ah / 5Ah | MODE SENSE(6) / (10) | 仅头部，**未写保护**（WP = 0） | Seagate 3.11 (p. 111)，3.12 (p. 114) |
| 1Bh | START STOP UNIT | LoEj + Start = 0 → **弹出**：CSW 发出后，应用层收回存储卡 | Seagate 3.49 (p. 223) |
| 1Eh | PREVENT ALLOW MEDIUM REMOVAL | 成功（无需锁定） | Seagate 手册中没有（硬盘没有可移动介质）；SPC / SBC 命令 1Eh，6 字节 CDB |
| 23h | READ FORMAT CAPACITIES | 一个描述符：卡容量，512 B 块。Windows 会请求它 | UFI 4.10 (p. 33) |
| 25h | READ CAPACITY(10) | 最后一个 LBA，512 | Seagate 3.22 (p. 155) |
| 28h | READ(10) | 卡 → 主机，每次 SD 访问 4 个扇区 | Seagate 3.16 (p. 136) |
| 2Ah | WRITE(10) | 主机 → 卡，每次 SD 访问 4 个扇区 | Seagate 3.60 (p. 249) |
| 2Fh | VERIFY(10) | 成功（卡自己校验 ECC） | Seagate 3.55 (p. 234) |
| 35h | SYNCHRONIZE CACHE(10) | 成功（无写缓存；每 2 KB 写完后才接收下一块） | Seagate 3.51 (p. 227) |
| 其他 | | CHECK CONDITION，ILLEGAL REQUEST / 无效命令 | |

### <a id="81-errors-sense-key--asc--ascq"></a>8.1 错误：sense key / ASC / ASCQ

失败的命令得到 CSW 状态 1。主机随后发送 REQUEST SENSE。Sense key 见 Seagate table 28（PDF p. 59）。ASC/ASCQ 含义见 T10 列表（.txt 文件中的行号）。

| Key / ASC / ASCQ | T10 含义 | 何时出现 |
|---|---|---|
| 2 / 3Ah / 00h | NOT READY — MEDIUM NOT PRESENT（未就绪——介质不存在） | 无卡、卡启动失败，或应用层尚未移交存储卡（`msc_set_medium(0)`） |
| 3 / 11h / 00h | MEDIUM ERROR — UNRECOVERED READ ERROR（介质错误——不可恢复的读错误） | `sd_read()` 失败 |
| 3 / 0Ch / 00h | MEDIUM ERROR — WRITE ERROR（介质错误——写错误） | `sd_write()` 失败 |
| 5 / 20h / 00h | ILLEGAL REQUEST — INVALID COMMAND OPERATION CODE（非法请求——无效命令操作码） | 操作码不在上表中 |
| 5 / 21h / 00h | ILLEGAL REQUEST — LOGICAL BLOCK ADDRESS OUT OF RANGE（非法请求——逻辑块地址越界） | READ/WRITE 超出卡的末尾 |
| 5 / 24h / 00h | ILLEGAL REQUEST — INVALID FIELD IN CDB（非法请求——CDB 中字段无效） | 例如对不支持的 VPD 页发出 INQUIRY |
| 6 / 28h / 00h | UNIT ATTENTION — NOT READY TO READY CHANGE, MEDIUM MAY HAVE CHANGED（单元注意——由未就绪变为就绪，介质可能已更换） | 在卡变为就绪时（移交、插入、更换）报告**一次**，使主机重新读取 FAT 而不是信任其缓存 |

## <a id="9-card-ownership-appc"></a>9. 存储卡所有权（app.c）

![存储卡在播放器与电脑之间的移交](images/usb_handover.svg)

<details><summary>同一张图的文本版（供纯文本编辑器查看）</summary>

```
                 usb_configured() and not held
   PLAYER  ───────────────────────────────────────>  USB MODE  (screen SCR_USB)
   (FatFs owns   usb_enter():                         (the computer owns the card)
    the card)      release_card(1): stop playback /
                   practice / recording, save position
                   and settings, unmount FatFs
                   msc_set_medium(1)  -> host sees 06/28/00, then the card
                   vibrate, show the USB screen

   PLAYER  <───────────────────────────────────────  USB MODE
                 usb_leave(why):                      why = "Ejected"      (msc_ejected(), sets hold)
                   msc_set_medium(0)  -> host sees      "USB unplugged" (VBUS gone)
                     02/3A/00 from now on               "USB drive off" (usb_drive = 0)
                   mount FatFs, open the start          "USB stopped"   (3 s not configured)
                   folder, reopen the last file         MENU long press (sets hold)
                   (paused), toast <why>
```

</details>

* **Hold（保持关闭）**（`s_usb_hold`）：弹出或长按 MENU 之后，USB 保持关闭，直到拔出数据线。否则电脑会立即再次看到设备，存储卡又会马上回到电脑手中。
* **弹出时序**：START STOP UNIT（弹出）会设置一个请求。只有在该命令的 CSW 发出之后才设置 `s_ejected`。如果应用层先关闭上拉，电脑看到的将是一个错误，而不是干净的弹出。
* **USB 模式下仍可用的功能**：音量、速度、振动定时器、充电。播放、录音、练习和打开文件会提示 *USB drive: eject first*（U盘：请先弹出）（`app_open_file`、`app_remote`）。自动关机暂停。
* **USB 模式下拔出存储卡**：`sd_present()` 是*粘滞*的。一旦卡槽读到为空，下一次访问就会重新初始化存储卡。主机先得到 02/3A/00，卡重新插入后得到 06/28/00。
* 从电脑上编辑的 **`config.ini`** 在下次启动时读取，而不是在 USB 模式结束时读取。

## <a id="10-hardware"></a>10. 硬件

![PCB 和 Discovery 板上的 USB 接线](images/usb_wiring.svg)

### <a id="101-pcb-usb-c-j5"></a>10.1 PCB（USB-C，J5）

![电源与 USB 原理图页](../hardware/drawings/schematic_power.svg)

| 网络 | 路径 |
|---|---|
| USB_DP | J5.A6 / J5.B6 → U9 (USBLC6-2SC6) 引脚 1/6 → U1.71 (PA12) |
| USB_DM | J5.A7 / J5.B7 → U9 引脚 3/4 → U1.70 (PA11) |
| VBUS | J5.A4/B4/A9/B9 → 充电器、D3 TVS、U9.5、R35 |
| USB_VBUS_SENSE | R35（33k，接 VBUS）/ R36（82k，接 GND）→ U1.67 (PA8) |
| CC1 / CC2 | J5.A5 / J5.B5 → rev 0.1：R6 / R7 5.1k 接 GND（受电端，"给我 5 V"）。Rev 0.2：U10 TUSB320，它在关断状态或连接到电脑时呈现相同的 Rd（[usb_keyboard.zh-CN.md 第 3 节](usb_keyboard.zh-CN.md#3-hardware-and-safety)） |

* **J5 引脚定义**：GCT USB4105 图纸，第 1 页上的引脚表：A6 = Dp1，A7 = Dn1，B6 = Dp2，B7 = Dn2，A5 = CC1，B5 = CC2，A4/A9/B4/B9 = VBUS，A1/A12/B1/B12 = GND。USB-C 插头正反都能插，因此两个 D+ 引脚和两个 D− 引脚分别连在一起。图纸本身不在仓库中：GCT 标注其 "must not be copied or disclosed without written consent"（未经书面同意不得复制或披露）。离线工具包会从 https://gct.co/files/drawings/usb4105.pdf 下载它。
* **U9 USBLC6-2SC6** ESD 保护：[`USBLC6-2_datasheet.pdf`](datasheets/USBLC6-2_datasheet.pdf)，功能框图见 PDF p. 1（SOT23-6L：1/6 = I/O1，3/4 = I/O2，2 = GND，5 = VBUS）。D+ 走引脚 1→6，D− 走 3→4（"flow-through"，直通式），因此差分对不交叉。AN4879 table 11（PDF p. 10）为 OTG_FS 端口指定的正是这个器件。将其放置在**紧靠 J5 处**，位于任何过孔之前（AN4879 2.3，PDF p. 10）。
* D+/D− 上**不加串联电阻**。OTG_FS PHY 自带驱动阻抗和 D+ 上的 1.5 k 上拉（AN4879 3.1，PDF p. 14）。
* **布线**：网络类 `USB`（0.25 mm 线宽，0.2 mm 间距），两根线并排走在同一层，下方是完整的地平面，中间不走其他信号，尽可能不打过孔、不留短截线。在 12 Mbit/s 且走线短于 3 cm 时，无需 90 Ω 阻抗控制。见硬件 README 规则 11。
* **VBUS 分压 R35/R36 = 33k/82k**：这是 AN4879 第 2.6.1 节针对 VDD 3.0–3.6 V 推荐的取值（PDF p. 12）。PA8 上的电压为 VBUS × 82/115：

  | VBUS | PA8 | 与 STM32F429 输入高电平比较 |
  |---|---|---|
  | 5.25 V（最大） | 3.74 V | PA8 耐 5 V（FT），没问题 |
  | 5.00 V | 3.57 V | 高 |
  | 4.40 V（USB 2.0 7.2.1，PDF pp. 201–203：设备在 4.40 V 时仍必须能枚举） | 3.14 V | 高于实测 V<sub>IH</sub> = 0.7 × VDD = 2.31 V |
  | 0 V | 0 V | 低（R36 下拉） |

  V<sub>IH</sub>：STM32F429 数据手册（PCB rev 0.3），table 57 "I/O static characteristics"（I/O 静态特性），PDF p. 135；rev 0.2 所用的 STM32F407 取值相同（table 48，PDF p. 116）。
  早期草稿使用 100k/100k，在 4.4 V 时只能得到 2.2 V：高于设计限值（0.45 × VDD + 0.3 = 1.79 V），但低于实测值 2.31 V。正因如此才做了修改。请保持内部上下拉关闭（`USB_VBUS_PULL 0`）：40 k 的下拉会给分压器带来负载。
* **USB 电流**：见第 6 节和硬件 README。

### <a id="102-discovery-prototype-stm32f407g-disc1-cn5"></a>10.2 Discovery 原型（STM32F407G-DISC1，CN5）

资料来源：[`MB997_STM32F407G-DISC1_schematic_E01.pdf`](https://www.st.com/resource/en/schematic_pack/mb997-f407vgt6-e01_schematic.pdf) 第 6 页 "USB_OTG_FS"（PDF p. 6），[`UM1472_STM32F407G-DISC1_user_manual.pdf`](https://www.st.com/resource/en/user_manual/um1472-discovery-kit-with-stm32f407vg-mcu-stmicroelectronics.pdf) 第 7.8 节 "USB OTG supported"（支持 USB OTG）及引脚表（PDF pp. 21–22, 26–28），[`STMPS2141_datasheet.pdf`](datasheets/STMPS2141_datasheet.pdf)。

| 信号 | Discovery 接线 | 固件 |
|---|---|---|
| D− / D+ | PA11 / PA12 经 22 Ω（R58、R60）和 EMIF02-USB03F2 滤波器（U8）接到 CN5 | 与 PCB 相同 |
| VBUS | CN5 VBUS → PA9（`VBUS_FS`），同时点亮绿色 LD7 | `PIN_USB_VBUS GPIOA,9`，下拉 |
| VBUS 电源开关 | U6 **STMPS2141**，EN = PC0（`OTG_FS_PowerSwitchOn`） | `board_init()` 将 **PC0 拉高** |
| 过流 | U6 FAULT → PD5（红色 LD8） | 未使用 |
| ID | PA10 | 未使用 |

**为什么 PC0 必须为高。** STMPS2141 开关让板子在作为 USB 主机时在 CN5 上*提供* 5 V。它的使能是**低电平有效**（STMPS2141 数据手册 table 1 "Device summary"（器件概要）：STMPS2141 = 500 mA，*active low*（低电平有效））。如果 PC0 为低，板子会向电脑的端口输出 5 V，而 PA9 将始终读到"已接数据线"。PC0 在最初的 Discovery 引脚分配中是 BT_RESET 引脚，这就是 BT_RESET 改到 PD8 的原因（见硬件 README 中的 Discovery 表）。

较早的板子版本（MB997 B-01、C-01）尚未对照其各自的原理图进行核对。

## <a id="11-debugging"></a>11. 调试

### <a id="111-console"></a>11.1 控制台

```
> status
usb    : vbus 1 link 1 conf 1 suspended 0 drive 1  read 5120 KiB  wrote 58368 KiB  cmds 2210
```

| 字段 | 含义 | 若不正确 |
|---|---|---|
| `vbus` | 检测到带 5 V 的数据线（去抖后） | 接了线却为 0：仅充电线、插的是 ST-LINK 插座而不是 CN5、R35/R36 或 PA8 问题、PC0 未拉高（Discovery） |
| `link` | 内核开启，上拉开启 | vbus 为 1 时却为 0：`usb_drive = 0`，或在弹出/长按 MENU 后处于保持关闭状态（拔一次线即可） |
| `conf` | 电脑已对设备完成配置 | 一直为 0：枚举失败，见 11.2 |
| `drive` | 应用层已移交存储卡 | conf 为 1 时却为 0：无卡，或应用层拒绝 |
| `read` / `wrote` / `cmds` | 流量计数器 | 电脑复制时不变化：SCSI 错误，见 11.3 |

日志（`LOGI usb` / `LOGI app`）会打印 "connected (pull-up on)"（已连接（上拉开启））、"disconnected"（已断开）以及 "USB drive: card handed to the computer / ..., card back"（U盘：存储卡已移交给电脑 / ……，存储卡已收回）。

### <a id="112-enumeration-problems"></a>11.2 枚举问题

| 现象 | 可能原因 |
|---|---|
| Windows："Device descriptor request failed"（设备描述符请求失败）/ Linux：`device descriptor read/64, error -71` | 48 MHz 不正确（PLLQ、HSE 晶振），D+/D− 接反，RX FIFO 太小，EP0 未重新准备接收 SETUP |
| 设备出现后每隔几秒又消失 | VBUS 去抖抖动（用示波器观察 PA8/PA9），或主循环阻塞时间过长，导致 `usb_poll()` 停止了内核 |
| Linux `dmesg`：`device not accepting address` | SET_ADDRESS 处理问题（DCFG.DAD 写入时机错误） |
| 完全没有反应，`link 1` | D+ 上拉没有到达连接器（U9 方向、J5 焊接） |

工具：**Linux** 插入时运行 `dmesg -w`，`lsusb -v -d 1209:0001`。**Windows** 用 USBPcap + Wireshark（过滤器 `usb.idVendor == 0x1209`，或用 `usbms` 查看 BOT 层），用 USBTreeView 查看描述符。**macOS** System Information → USB（系统信息 → USB）。

### <a id="113-file-copy-problems"></a>11.3 文件复制问题

| 现象 | 可能原因 |
|---|---|
| 驱动器出现，但提示 "Please insert a disk"（请插入磁盘）/ 无容量 | READ CAPACITY 失败：存储卡未初始化（02/3A/00） |
| 复制因 I/O 错误中断 | 03/11/00 或 03/0C/00：存储卡读/写失败。把卡放到读卡器里试试；重新格式化为 FAT32 |
| Linux：反复出现 `reset full-speed USB device`，`Sense Key : Illegal Request` | 某种 CBW/CSW 长度情况应答错误；对照第 7.2 节 |
| 弹出后播放器显示的是旧文件 | 电脑在弹出前没有刷新缓存。务必先弹出；unit attention 只告诉主机重新读取，而不会让它写入 |

在 Linux 上，`sudo sg_inq /dev/sdX`、`sg_readcap` 和 `sg_turs`（sg3_utils）每次发送一条 SCSI 命令并解码应答。

### <a id="114-pc-tests"></a>11.4 PC 端测试

`tests\host\build.ps1` 在 246 项检查中运行 `test_usb.c`：一个模拟主机通过模拟端点向 `usb_msc.c` 发送真实的 CBW，后端是一个 300 扇区的 RAM 盘；`usb_std_setup()` 则接收真实的 SETUP 数据包。要复现某个主机抓包记录，可把 Wireshark 中的 CBW 字节作为新用例添加到该文件中。

## <a id="12-changing-the-code"></a>12. 修改代码

| 修改内容 | 位置 | 注意事项 |
|---|---|---|
| 使用你自己的 VID/PID | `usb_std.c` 设备描述符 | 0x1209:0x0001 是测试 ID |
| 电脑上显示的名称 | `usb_std.c` 字符串，`usb_msc.c` INQUIRY | INQUIRY 厂商名 8 字符，产品名 16 字符，版本 4 字符（以空格填充） |
| 更快的传输 | `MSC_BUF_BYTES`（目前 2 KB = 每条多块 SD 命令 4 个扇区；PCB 上 SRAM 约剩 65 KB 空闲，Discovery 板上只剩约 1.4 KB）；存储卡使用更快的 SPI 时钟 | 缓冲区要放在普通 SRAM 中：CCM 可用于 CPU 复制，但如果以后加入 DMA 则不可用 |
| 只读驱动器 | MODE SENSE：置位 WP（设备专用字节的 bit 7）；WRITE(10)：以 07/27/00（写保护）失败返回 | |
| 新增 SCSI 命令 | `usb_msc.c` 中的 `scsi()` + `test_usb.c` 中的一个用例 | 针对每个 H 决定 D（第 7.2 节） |
| 其他板子 | `board.h` 中的 `PIN_USB_*` 和 `USB_VBUS_PULL` | VBUS 输入必须耐 5 V，或经过分压 |

速度估计：64 字节全速批量包在实际中最多提供约 1 MB/s 的有效载荷。每个 2 KB 数据块都要等待经 SPI 访问的 SD 卡，因此预计读取约 0.5–0.9 MB/s，写入更慢（尚未实测）。对于大量文件，读卡器更快。

内存：约 2.3 KB SRAM（2 KB 缓冲区加上状态），另有 HAL 的 PCD 句柄位于 CCM，它与主机驱动的 HCD 句柄共用一个 1.2 KB 的 union（`usb_otg.h` 中的 `usb_core`；OTG_FS 没有 DMA，因此放在 CCM 没有问题）。

## <a id="13-sources"></a>13. 资料来源

全部位于 [`datasheets/`](datasheets/) 中，校验和记录在 `datasheets/SHA256SUMS`，下载地址见 [`datasheets/README.zh-CN.md`](datasheets/README.zh-CN.md)。其中 STM32 的 ST 文档（RM0090、STM32F429 / STM32F407 数据手册、UM1472、MB997、AN4879）除外：它们不在仓库中，请从该 README 中的链接下载。

| 文件 | 内容 | 使用章节 |
|---|---|---|
| `RM0090_STM32F407_reference_manual.pdf` | ST RM0090 rev 23，第 34 章 OTG_FS | 4, 5 |
| `STM32F429VI_datasheet.pdf` | ST DS9405 rev 14，PCB 所用 MCU 的 I/O 电平（V<sub>IH</sub>） | 10.1 |
| `STM32F407VG_datasheet.pdf` | ST DS8626，I/O 电平（V<sub>IH</sub>），rev 0.2 和 Discovery | 10.1 |
| `USB_2.0_specification.pdf` | USB 2.0，第 5、7、8、9 章 | 4.5, 4.6, 5, 6 |
| `USB_OTG_and_Embedded_Host_supplement_2.0.pdf` | USB OTG & EH supplement 2.0 v1.1a | 2 |
| `USB_MSC_Specification_Overview_1.4.pdf` | MSC 类、子类和协议代码 | 6 |
| `USB_MSC_Bulk_Only_Transport_1.0.pdf` | BOT 1.0 | 6, 7 |
| `USB_MSC_UFI_Command_Specification_1.0.pdf` | UFI 1.0，READ FORMAT CAPACITIES | 8 |
| `SCSI_Commands_Reference_Manual_Seagate_RevJ.pdf` | SCSI 命令、检测数据格式、sense key | 8 |
| `T10_SCSI_ASC_ASCQ_list.txt` | T10 ASC/ASCQ 列表（2024-11-28） | 8.1 |
| `AN4879_STM32_USB_hardware_and_PCB_guidelines.pdf` | ST AN4879 rev 13，时钟 / ESD / VBUS 分压 / 布局 | 4.1, 10.1 |
| `USBLC6-2_datasheet.pdf` | ST DS4260 rev 7，U9 | 10.1 |
| `STMPS2141_datasheet.pdf` | ST STMPS2141 rev 7，Discovery VBUS 开关 | 10.2 |
| `MB997_STM32F407G-DISC1_schematic_E01.pdf` | Discovery 原理图，第 6 页 USB_OTG_FS | 10.2 |
| `UM1472_STM32F407G-DISC1_user_manual.pdf` | Discovery 用户手册 rev 9 | 10.2 |
| *（未存储）* GCT USB4105 图纸 | J5 引脚表；不允许复制，由离线工具包下载 | 10.1 |
