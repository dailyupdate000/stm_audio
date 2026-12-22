[English](README.md) | 简体中文

# <a id="keil-rte-configuration-files"></a>Keil RTE 配置文件

µVision 的 Run-Time Environment（运行时环境）从软件包 `Keil.STM32F4xx_DFP` 2.17.1（组件 *Device:Startup* 2.6.3，文件版本 2.6.8，来自 `Drivers/CMSIS/Device/ST/STM32F4xx/Source/Templates/`）复制这些文件。将它们提交到仓库，是为了让任何人都不必手动设置栈大小。

| 文件 | 目标 | 相对软件包副本的改动 |
|---|---|---|
| `Device/STM32F429VITx/startup_stm32f429xx.s` | AudioBuddy_PCB (STM32F429VIT6) | `Stack_Size` 0x400 → **0x6000**，并在其下方加了一行注释 |
| `Device/STM32F429VITx/system_stm32f4xx.c` | AudioBuddy_PCB | 未改动 |
| `Device/STM32F407VGTx/startup_stm32f407xx.s` | Discovery (STM32F407VGT6) | `Stack_Size` 0x400 → **0x6000**，并在其下方加了一行注释 |
| `Device/STM32F407VGTx/system_stm32f4xx.c` | Discovery | 未改动 |

为什么是 0x6000，以及 µVision 提示更新这些文件时该怎么做：
[`docs/keil_setup.zh-CN.md` 第 3 节](../../docs/keil_setup.zh-CN.md#3-stack-size-0x6000-already-set-nothing-to-do)。
如果栈更小，分散加载文件会使链接失败（区域 `RW_STACK` 上的 `ScatterAssert`）；`tests/target/compile_check.ps1` 会检查该值；固件在启动时也会打印链接后的栈大小。

`system_stm32f4xx.c` 不用于时钟配置（`sys/clock.c` 自行配置 PLL），但启动代码会调用其中的 `SystemInit()`。

Copyright (c) 2017 STMicroelectronics，采用 Apache License 2.0 许可（与随仓库附带的 CMSIS 器件头文件许可相同：
[`firmware/stm32/third_party/cmsis/Device/ST/STM32F4xx/LICENSE.md`](../../firmware/stm32/third_party/cmsis/Device/ST/STM32F4xx/LICENSE.md)）。
这些文件逐字节原样保存（CRLF），参见 `.gitattributes`。
