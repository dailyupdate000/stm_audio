[English](keil_setup.md) | 简体中文

# <a id="keil-mdk-setup"></a>Keil MDK 设置

如何在 Keil µVision 中编译、烧录和调试 STM32 固件，包括在没有网络连接的情况下。

## <a id="1-what-you-need"></a>1. 所需条件

| 项目 | 使用 / 测试的版本 | 说明 |
|---|---|---|
| Keil MDK (µVision 5) | 5.38 或更新 | MDK-Community（免费，非商业用途）或 MDK-Essential。代码大小超过 MDK-Lite 的 32 KB 限制，因此 **Lite 版无法链接**。 |
| ARM Compiler | 6.19 或更新（armclang） | 随 MDK 提供。不支持 ARM Compiler 5。 |
| 软件包 `ARM.CMSIS` | 5.9.0 | CMSIS-Core 头文件 |
| 软件包 `Keil.STM32F4xx_DFP` | 2.17.1 | 启动文件、系统文件、SVD、闪存烧录算法（同时覆盖两款芯片：STM32F429 和 STM32F407） |
| 调试器 | ST-LINK/V2 或 V2-1 | Discovery 板自带一个。J-Link 和 CMSIS-DAP 也可以使用。 |

离线使用：在联网时把这两个 `.pack` 文件下载一次，并与工程一起保存（见 [离线设置](offline_setup.zh-CN.md)）。之后使用 *Pack Installer → File → Import...*（软件包安装器 → 文件 → 导入）。

## <a id="2-open-and-build"></a>2. 打开并编译

1. 打开 `keil/AudioBuddy.uvprojx`。
   源代码注释为英文和中文双语，文件编码为 UTF-8。如果中文显示为乱码，请把 *Edit → Configuration → Editor → Encoding*（编辑 → 配置 → 编辑器 → 编码）设为 **Encode in UTF-8 without signature**（UTF-8 无签名），然后重新打开文件。这只影响编辑器的显示方式；无论如何设置，编译器都能正确读取 UTF-8 注释。
2. 如果 µVision 提示缺少某个软件包版本，打开 *Project → Manage → Select Software Packs*（项目 → 管理 → 选择软件包），取消勾选 "Use latest versions"（使用最新版本），然后选择你已安装的 CMSIS 和 STM32F4xx_DFP 版本。任何 CMSIS 5.x 和任何 STM32F4xx_DFP 2.x 都可以使用。
3. 在工具栏下拉框中选择目标。两个目标使用 **不同的芯片**，每个目标都已选好正确的器件：
   * **AudioBuddy_PCB**：定制电路板（`hardware/`），MCU 为 **STM32F429VIT6**，`BOARD_DISCOVERY=0`。
   * **Discovery**：STM32F407G-DISC1 原型，MCU 为 **STM32F407VGT6**，`BOARD_DISCOVERY=1`。
     接线方法见 `hardware/README.md` 中的 "Prototype without a PCB"（无 PCB 的原型）一节。
4. 无需任何设置：栈大小（0x6000）已写在已提交的启动文件中（第 3 节）。
5. 按 F7 编译。输出为 `keil/Objects/<target>/AudioBuddy.axf`、`.hex` 和 `.bin`（`.bin` 由 `fromelf` 作为编译后步骤生成）。
6. **第一次编译后检查一次：实际使用的是哪套 CMSIS 头文件。** 固件使用 STM32Cube HAL v1.8.6（`hal` 组），它与 `firmware/stm32/third_party/cmsis` 中随仓库提供的 CMSIS 器件头文件 **v2.6.12** 配套。软件包 2.17.1 自带的是较旧的 v2.6.8。因此工程把仓库中的 CMSIS Core 和 Device 头文件路径排在**最前面**（第 4 节）。预计 µVision 会先把这些用户路径传给编译器，再传 RTE / 软件包路径，但这一点尚未在真实的 µVision 编译中得到确认。检查方法：
   * *Options for Target → C/C++ (AC6)*（目标选项 → C/C++）：底部的 *Compiler control string*（编译器控制字符串）框显示命令行；以 `third_party/cmsis/Core/Include`、`third_party/cmsis/Device/ST/STM32F4xx/Include` 和 `third_party/stm32f4xx_hal_driver/Inc` 结尾的三个 `-I` 路径，必须排在任何指向软件包文件夹（`...\Arm\Packs\Keil\STM32F4xx_DFP\...`）或 `RTE\_<target>` 的路径之前；
   * 或者打开本次编译的一个依赖文件（`keil/Objects/<target>/*.d`，例如 `main.d`）：包含 `stm32f4xx.h` 的那一行必须指向 `firmware/stm32/third_party/cmsis/Device/...`，而不是软件包。

   如果选用的是软件包的头文件，编译用的就是 HAL 没有经过检查的头文件。请在同一个选项卡的 *Include Paths*（头文件路径）中把这三个仓库路径移到最前面；如果 µVision 仍把软件包路径放在前面，请连同编译器控制字符串一起报告此问题，以便修改生成器。不要在 RTE 中取消勾选 CMSIS:CORE 或 Device:Startup：启动文件和系统文件来自那里。

## <a id="3-stack-size-0x6000-already-set-nothing-to-do"></a>3. 栈大小 0x6000（已设置，无需操作）

固件需要 24 KB 的栈。软件包的启动文件只给出 1 KB（0x400），因此仓库中已经包含两个启动文件，其中栈设为 **0x6000**：

| 目标 | 启动文件（已提交） |
|---|---|
| AudioBuddy_PCB | `keil/RTE/Device/STM32F429VITx/startup_stm32f429xx.s` |
| Discovery | `keil/RTE/Device/STM32F407VGTx/startup_stm32f407xx.s` |

每个文件夹中还有 `system_stm32f4xx.c`。这四个文件都是软件包 2.17.1 中的副本（`Drivers/CMSIS/Device/ST/STM32F4xx/Source/Templates/`，版本 2.6.8），除 `Stack_Size` 这一行及其下方的一条注释外逐字节相同。`AudioBuddy.uvprojx` 在其 RTE 部分把它们列为组件 *Device:Startup* 的配置文件，方式与 Keil 自己的软件包示例相同。因此 µVision 会使用这些文件，而不会重新生成 0x400 的副本。堆保持软件包默认的 `0x200`（固件不使用 `malloc`；MicroLIB 需要少量堆）。

为什么是 24 KB：MP3 解码器（minimp3）在栈上保留 16.7 KB 的临时区，最坏的调用链（包括一次中断）约为 19 KB。分散加载文件把栈放在 64 KB 的 CCM RAM 中，因此不占用普通 SRAM。

有三项检查确保它保持这样；都不需要手动打开 Keil：

| 检查 | 时机 | 栈不是 0x6000 时会发生什么 |
|---|---|---|
| 两个分散加载文件中的 `ScatterAssert(ImageLength(RW_STACK) >= 0x6000)`。栈有自己的 CCM 执行区 `RW_STACK`，因此 armlink 可以测量它（armlink User Guide 100070_0611, 8.6.4, p. 8-188） | 每次 Keil 编译，在链接时 | **编译失败**，armlink 报告 `ScatterAssert` 失败的错误；不会生成映像 |
| `tests/target/compile_check.ps1` | 运行它时 | 对启动文件（以及缺少该断言的分散加载文件）报告 FAIL |
| `sys/stackcheck.c` | 每次启动 | 调试 UART 打印 `[    0.0xx] I stack: 0x6000 bytes in CCM, ok (needs 0x6000)`（如果更小，则打印一行 E 错误信息） |

第二个 `ScatterAssert` 检查 CCM 数据加上栈是否仍能放进 64 KB 的 CCM。（你仍然可以手动查看：打开启动文件并点击 *Configuration Wizard*（配置向导）标签页；*Stack Configuration → Stack Size*（栈配置 → 栈大小）显示 `0x00006000`。）

如果 µVision 提示要 **更新** 这些配置文件（软件包更新后会这样），新副本中的栈又会是 0x400。要么保留当前文件，要么在新文件中把 *Stack Size* 设为 `0x6000` 后提交。`.gitignore` 保留 `keil/RTE/Device/`，只忽略自动生成的 `RTE/_<target>/` 文件夹。

> 如果栈保持默认的 0x400，器件会在第一个 MP3 帧时发生 HardFault（硬故障）。此时调试 UART 打印
> `ASSERT ...main.c:NN: HardFault CFSR=... HFSR=...`，然后器件复位。

## <a id="4-project-settings-for-reference"></a>4. 工程设置（供参考）

生成器 `tools/keil/gen_keil_project.py` 会写入以下所有设置。添加或删除 `.c` 文件后请重新运行：`python tools/keil/gen_keil_project.py`。也可以在 µVision 中手动添加文件。

两个目标只在芯片相关设置上不同。器件名称、存储器大小、闪存烧录算法和 SVD 文件均复制自软件包自己的描述文件（软件包 2.17.1 中的 `Keil.STM32F4xx_DFP.pdsc`，器件 `STM32F429VI` 和 `STM32F407VG`）：

| 设置 | AudioBuddy_PCB | Discovery |
|---|---|---|
| 器件 | STM32F429VITx | STM32F407VGTx |
| 宏定义 | `STM32F429xx` | `STM32F407xx` |
| 闪存（IROM1） | 0x08000000, 2 MB | 0x08000000, 1 MB |
| SRAM（IRAM1） | 0x20000000, 192 KB | 0x20000000, 128 KB |
| CCM（IRAM2） | 0x10000000, 64 KB | 0x10000000, 64 KB |
| 闪存烧录算法 | `STM32F4xx_2048.FLM` | `STM32F4xx_1024.FLM` |
| SVD（System Viewer） | `STM32F429.svd` | `STM32F407.svd` |
| 分散加载文件 | `keil/AudioBuddy_F429.sct` | `keil/AudioBuddy_F407.sct` |

如果某个目标的宏定义与其电路板不匹配（例如 `STM32F407xx` 配 `BOARD_DISCOVERY=0`），`firmware/stm32/src/board/board.h` 会用 `#error` 终止编译。

两个目标共用的设置：

| 设置 | 值 |
|---|---|
| 编译器 | ARM Compiler 6，`-O2`（Optimization: `-O2`），语言 `gnu11`，警告 "AC5-like" |
| 宏定义（两者） | `USE_HAL_DRIVER HSE_VALUE=8000000 BOARD_DISCOVERY=0/1`，再加上上面的器件宏定义 |
| 头文件路径 | 按此顺序：`firmware/stm32/third_party/cmsis/Core/Include`、`firmware/stm32/third_party/cmsis/Device/ST/STM32F4xx/Include`、`firmware/stm32/third_party/stm32f4xx_hal_driver/Inc`（排在最前，见第 2 节第 6 步），然后是 `firmware/stm32/src/{board,sys,drv,bsp,audio,practice,app,port}`、`firmware/stm32/third_party/{fatfs,minimp3}`、`shared` |
| 库 | 启用 **MicroLIB**（`printf` 输出到 `fputc` → 调试 UART，见 `sys/debug.c`） |
| 链接器 | 目标对应的分散加载文件（见上），`--map --info sizes,totals,unused,stack --callgraph` |
| 源文件组 | `main`、`board`、`sys`、`drv`、`bsp`、`audio`、`practice`、`app`、`port`、`fatfs`，以及 **`hal`**：`firmware/stm32/third_party/stm32f4xx_hal_driver/Src` 中的 29 个 `.c` 文件（ST 的代码，未作修改；由 `firmware/stm32/src/board/stm32f4xx_hal_conf.h` 配置） |
| RTE | CMSIS:CORE, Device:Startup |
| 编译后 | `fromelf --bin` → `AudioBuddy.bin` |
| 不编译 | `third_party/fatfs/ffsystem.c`（此配置下不需要）、`port/afile_stdio.c`（仅用于 PC 编译） |

### <a id="memory-map-keilaudiobuddy_f429sct-and-audiobuddy_f407sct"></a>存储器映射（keil/AudioBuddy_F429.sct 和 AudioBuddy_F407.sct）

两个分散加载文件除闪存和 SRAM 大小外完全相同。"已用" 数据来自编译检查的链接步骤（见 [架构](architecture.zh-CN.md#6-memory)）；Keil 自己的数字会与之接近，但不完全相同。

| 区域 | 地址 | PCB（STM32F429VIT6） | Discovery（STM32F407VGT6） | 内容，已用 |
|---|---|---|---|---|
| 闪存 | 0x08000000 | 2 MB | 1 MB | 代码 + 常量，已用约 246 KB（PCB；Discovery 约 243 KB），其中 HAL 约 31 KB |
| SRAM | 0x20000000 | 192 KB（SRAM1 112 + SRAM2 16 + SRAM3 64，地址连续） | 128 KB（SRAM1 112 + SRAM2 16） | `.data`/`.bss` 以及 **所有 DMA 缓冲区**，已用约 126.6 KB |
| CCM | 0x10000000 | 64 KB | 64 KB | 栈（24 KB）+ 标记为 `AB_CCM` 的变量，已用约 63.8 KB（剩余 216 B） |

因此 PCB 约有 65 KB 空闲 SRAM，而 Discovery 板只有约 1.4 KB（1436 B）。需要可供 DMA 访问的 RAM 的新功能首先能放进 PCB 版本；如果它也必须在 Discovery 板上运行，就必须放进这 1.4 KB。

**绝不要** 把 DMA 缓冲区标记为 `AB_CCM`。DMA 无法访问 CCM：传输会悄无声息地读到全零，或者引发 DMA 传输错误。

编译后，编译日志末尾和 `keil/Listings/<target>/AudioBuddy.map`（"Image component sizes"、"Execution Region"）给出实际数字。调用图文件 `AudioBuddy.htm` 显示最大栈深度。如果你添加了大的局部数组，请检查它。

## <a id="5-flash-and-debug"></a>5. 烧录与调试

1. Options for Target（目标选项）→ **Debug**：选择 *ST-Link Debugger* → Settings：Port 选 *SW*，Max clock 4 MHz，Reset 选 *SYSRESETREQ*。
2. Options → **Utilities**：勾选 *Use Debug Driver*（使用调试驱动）。在 Settings → *Flash Download*（闪存下载）下应列出目标的算法：AudioBuddy_PCB 用 2 MB 的（`STM32F4xx_2048.FLM`），Discovery 用 1 MB 的（`STM32F4xx_1024.FLM`）。同时勾选 *Reset and Run*（复位并运行）。
3. F8（Download）烧录；Ctrl+F5 启动调试会话。
4. 调试 UART：115200 8N1。在 PCB 上位于排针 J2（1=3V3 2=TX 3=RX 4=GND）；在 Discovery 板上位于 PB6（TX）和 PB7（RX），接到一个 USB-UART 转换器。
   输入 `help` 使用控制台（见 [用户手册](user_manual.zh-CN.md#serial-console)）。

调试时有用的功能：

* *View → System Viewer → DMA1*（视图 → 系统查看器 → DMA1）在播放音频时显示各数据流的 NDTR 计数器在变化。
* HardFault 之后查看 *Peripherals → Core Peripherals → Fault Reports*（外设 → 内核外设 → 故障报告）。
* 观察表达式 `g_app`、`g_set` 和 `s_state`（在 audio_engine.c 中）覆盖了大部分状态。
* 加载 SVD 后，不使用 *Event Recorder*（事件记录器）。日志通过 UART 环形缓冲区输出，因此不需要半主机（semihosting），也不需要 ITM。

## <a id="6-without-keil-ci-or-a-quick-check"></a>6. 不使用 Keil（CI 或快速检查）

`tests/target/compile_check.ps1` 使用 clang（zig）为 Cortex-M4F 编译每个固件文件，所用 CMSIS 头文件位于 `firmware/stm32/third_party/cmsis`，同时也编译 HAL 和 Keil 的 `system_stm32f4xx.c`。然后用 ld.lld 按本板子的闪存、SRAM 和 CCM 大小把所有文件链接起来（不是用 armlink，因此大小与 Keil 的接近但不完全相同）。它可以在没有 Keil 的 PC 上发现编译错误、警告、符号重复或缺失以及 RAM 溢出。见 [测试](testing.zh-CN.md)。

## <a id="7-common-problems"></a>7. 常见问题

| 现象 | 解决方法 |
|---|---|
| `L6050U: The code size of this image exceeds the maximum allowed`（映像代码大小超过允许的最大值） | MDK-Lite（32 KB）。请使用 MDK-Community 或其他非 Lite 版本。 |
| `L6406E: No space in execution regions ... RW_IRAM1`（执行区空间不足） | 静态 SRAM 超过了 192 KB（PCB）或 128 KB（Discovery）。查看 map 文件中的 "Image component sizes"，把只由 CPU 使用的缓冲区移到 `AB_CCM`（不能是 DMA 缓冲区！）。 |
| `#error "Audio Buddy PCB needs the STM32F429xx define"`（或 Discovery 的对应错误） | 目标的器件宏定义与其电路板不匹配。重新运行 `tools/keil/gen_keil_project.py`，或修改 *Options → C/C++ → Define*。 |
| 闪存下载失败或擦除的大小不对 | 目标的器件或闪存烧录算法与板上的芯片不符：AudioBuddy_PCB 对应 STM32F429VIT6，Discovery 对应 STM32F407VGT6。 |
| `L6406E ... RW_IRAM2` | CCM 已满：`AB_CCM` 数据超过 64 KB。 |
| `ScatterAssert(ImageLength(RW_STACK) >= 0x6000)` 失败 | 启动文件中的栈小于 0x6000，通常是因为 µVision 用软件包副本替换了 `keil/RTE/Device/.../startup_*.s`。把 *Stack Size* 改回 `0x6000`（第 3 节）。 |
| `ScatterAssert(ImageLimit(RW_STACK) <= 0x10010000)` 失败 | CCM 已满：`AB_CCM` 数据加上 24 KB 栈超过 64 KB。把一个只由 CPU 使用的缓冲区从 `AB_CCM` 移到普通 SRAM（PCB 上那里约有 65 KB 空闲）。 |
| `L6218E: Undefined symbol SystemInit`（未定义符号 SystemInit） | 缺少 RTE 组件 Device:Startup。在 *Manage Run-Time Environment*（管理运行时环境）中重新选择它。 |
| `cannot open source input file "stm32f4xx.h"` 或 `"stm32f4xx_hal.h"`（无法打开源文件） | 头文件路径不完整（工程早于 HAL 转换）：重新运行 `tools/keil/gen_keil_project.py`。如果只缺少 RTE 文件，则是未安装 STM32F4xx_DFP 软件包，或 RTE 未解析。 |
| 出现未知 HAL 名称（`HAL_...`、`__HAL_RCC_...`）的错误，或未定义 `USE_HAL_DRIVER` | 缺少 `hal` 组或 `USE_HAL_DRIVER` 宏定义：重新运行 `tools/keil/gen_keil_project.py`。如果 HAL 能编译，但提示缺少寄存器名或位名，说明选用了软件包中较旧的 CMSIS 头文件（第 2 节第 6 步）。 |
| 第一个 MP3 就 HardFault | 栈大小不是 0x6000：某个启动文件被替换了，例如被 µVision 的配置文件更新替换（第 3 节）。 |
| cmsis_compiler.h 中出现 `#error "Unknown compiler"`（未知编译器） | 选择了 ARM Compiler 5。请切换到版本 6。 |
