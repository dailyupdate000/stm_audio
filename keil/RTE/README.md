English | [简体中文](README.zh-CN.md)

# Keil RTE configuration files

µVision's Run-Time Environment copies these files from the pack
`Keil.STM32F4xx_DFP` 2.17.1 (component *Device:Startup* 2.6.3, files version
2.6.8, from `Drivers/CMSIS/Device/ST/STM32F4xx/Source/Templates/`). They are
committed so that nobody has to set the stack size by hand.

| File | Target | Changed from the pack copy |
|---|---|---|
| `Device/STM32F429VITx/startup_stm32f429xx.s` | AudioBuddy_PCB (STM32F429VIT6) | `Stack_Size` 0x400 → **0x6000**, plus a comment under it |
| `Device/STM32F429VITx/system_stm32f4xx.c` | AudioBuddy_PCB | unchanged |
| `Device/STM32F407VGTx/startup_stm32f407xx.s` | Discovery (STM32F407VGT6) | `Stack_Size` 0x400 → **0x6000**, plus a comment under it |
| `Device/STM32F407VGTx/system_stm32f4xx.c` | Discovery | unchanged |

Why 0x6000, and what to do if µVision offers to update these files:
[`docs/keil_setup.md`, section 3](../../docs/keil_setup.md#3-stack-size-0x6000-already-set-nothing-to-do).
The scatter files make the link fail if the stack is smaller
(`ScatterAssert` on region `RW_STACK`), `tests/target/compile_check.ps1`
checks the value, and the firmware prints the linked size at boot.

`system_stm32f4xx.c` is not used for the clock setup (`sys/clock.c` sets the
PLL itself), but the startup code calls its `SystemInit()`.

Copyright (c) 2017 STMicroelectronics, licensed under the Apache License 2.0
(the same license as the vendored CMSIS device headers:
[`firmware/stm32/third_party/cmsis/Device/ST/STM32F4xx/LICENSE.md`](../../firmware/stm32/third_party/cmsis/Device/ST/STM32F4xx/LICENSE.md)).
The files are stored byte for byte (CRLF), see `.gitattributes`.
