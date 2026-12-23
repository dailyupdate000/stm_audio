English | [简体中文](keil_setup.zh-CN.md)

# Keil MDK setup

How to build, flash and debug the STM32 firmware in Keil µVision, including
with no internet connection.

## 1. What you need

| Item | Version used / tested against | Note |
|---|---|---|
| Keil MDK (µVision 5) | 5.38 or newer | MDK-Community (free, non-commercial) or MDK-Essential. Code size is above the 32 KB MDK-Lite limit, so **Lite will not link**. |
| ARM Compiler | 6.19 or newer (armclang) | Comes with MDK. ARM Compiler 5 is not supported. |
| Pack `ARM.CMSIS` | 5.9.0 | CMSIS-Core headers |
| Pack `Keil.STM32F4xx_DFP` | 2.17.1 | startup file, system file, SVD, flash algorithm (it covers both chips: STM32F429 and STM32F407) |
| Debug probe | ST-LINK/V2 or V2-1 | The Discovery board has one built in. J-Link and CMSIS-DAP also work. |

Offline: download the two `.pack` files once, while online, and keep them with
the project (see [offline_setup.md](offline_setup.md)). Then use
*Pack Installer → File → Import...*.

## 2. Open and build

1. Open `keil/AudioBuddy.uvprojx`.
   The source comments are in English and Chinese and the files are UTF-8.
   If the Chinese shows as garbled characters, set *Edit → Configuration →
   Editor → Encoding* to **Encode in UTF-8 without signature** and reopen
   the file. This only changes how the editor shows the text; the compiler
   reads UTF-8 comments either way.
2. If µVision says that a pack version is missing, open
   *Project → Manage → Select Software Packs*, untick "Use latest versions",
   and pick the CMSIS and STM32F4xx_DFP versions you have installed.
   Any CMSIS 5.x and any STM32F4xx_DFP 2.x will work.
3. Pick the target in the toolbar drop-down. The two targets use **different
   chips**, and each target already has the right device selected:
   * **AudioBuddy_PCB**: the custom board (`hardware/`), MCU **STM32F429VIT6**,
     `BOARD_DISCOVERY=0`.
   * **Discovery**: STM32F407G-DISC1 prototype, MCU **STM32F407VGT6**,
     `BOARD_DISCOVERY=1`.
     The wiring is described in `hardware/README.md`, "Prototype without a PCB".
4. Nothing to set up: the stack size (0x6000) is already in the committed
   startup files (section 3).
5. Build with F7. Output goes to `keil/Objects/<target>/AudioBuddy.axf`, `.hex`
   and `.bin` (the `.bin` is made by `fromelf` as an after-build step).
6. **Once, after the first build: check which CMSIS headers were used.** The
   firmware uses the STM32Cube HAL v1.8.6 (group `hal`), which belongs with
   the CMSIS device headers **v2.6.12** vendored in
   `firmware/stm32/third_party/cmsis`. The pack 2.17.1 ships the older
   v2.6.8. The project therefore lists the repository's CMSIS Core and Device
   include paths **first** (section 4). uVision is expected to pass these
   user paths to the compiler before the RTE / pack paths, but this has not
   been confirmed in a real uVision build yet. To check:
   * *Options for Target → C/C++ (AC6)*: the *Compiler control string* box
     at the bottom shows the command line; the three `-I` paths ending in
     `third_party/cmsis/Core/Include`, `third_party/cmsis/Device/ST/STM32F4xx/Include`
     and `third_party/stm32f4xx_hal_driver/Inc` must come before any path
     into the pack folder (`...\Arm\Packs\Keil\STM32F4xx_DFP\...`) or
     `RTE\_<target>`;
   * or open a dependency file of the build (`keil/Objects/<target>/*.d`, for
     example `main.d`): the line with `stm32f4xx.h` must point into
     `firmware/stm32/third_party/cmsis/Device/...`, not into the pack.

   If the pack's headers are picked instead, the build uses headers the HAL
   was not checked with. Move the three repository paths to the top of
   *Include Paths* in the same tab; if uVision still puts the pack path in
   front, please report it together with the compiler control string, so
   that the generator can be changed. Do not untick CMSIS:CORE or
   Device:Startup in the RTE: the startup and system files come from there.

## 3. Stack size 0x6000 (already set, nothing to do)

The firmware needs a 24 KB stack. The pack's startup files give only 1 KB
(0x400), so the repository already contains both startup files with the
stack set to **0x6000**:

| Target | Startup file (committed) |
|---|---|
| AudioBuddy_PCB | `keil/RTE/Device/STM32F429VITx/startup_stm32f429xx.s` |
| Discovery | `keil/RTE/Device/STM32F407VGTx/startup_stm32f407xx.s` |

Each folder also holds `system_stm32f4xx.c`. All four files are the pack
2.17.1 copies (`Drivers/CMSIS/Device/ST/STM32F4xx/Source/Templates/`,
version 2.6.8), byte for byte, except the `Stack_Size` line and a comment
under it. `AudioBuddy.uvprojx` lists them in its RTE section as the
configuration files of component *Device:Startup*, the same way Keil's own
pack examples do. So µVision uses these files and does not make fresh 0x400
copies. Heap stays at the pack's `0x200` (the firmware does not use
`malloc`; MicroLIB needs a little).

Why 24 KB: the MP3 decoder (minimp3) keeps a 16.7 KB scratch area on the
stack, and the worst call chain, including an interrupt, is about 19 KB.
The scatter file puts the stack in the 64 KB CCM RAM, so it costs no normal
SRAM.

Three checks make sure it stays that way; none needs Keil to be opened by
hand:

| Check | When | What happens if the stack is not 0x6000 |
|---|---|---|
| `ScatterAssert(ImageLength(RW_STACK) >= 0x6000)` in both scatter files. The stack has its own CCM execution region `RW_STACK`, so armlink can measure it (armlink User Guide 100070_0611, 8.6.4, p. 8-188) | every Keil build, at link time | **the build fails** with an error from armlink about the failed `ScatterAssert`; no image is made |
| `tests/target/compile_check.ps1` | when you run it | it reports FAIL for the startup file (and for a scatter file without the assert) |
| `sys/stackcheck.c` | at every boot | the debug UART prints `[    0.0xx] I stack: 0x6000 bytes in CCM, ok (needs 0x6000)` (an E line instead if it were smaller) |

A second `ScatterAssert` checks that the CCM data plus the stack still fit
in the 64 KB CCM. (You can still look by hand: open the startup file and
click the *Configuration Wizard* tab; *Stack Configuration → Stack Size*
shows `0x00006000`.)

If µVision ever offers to **update** these configuration files (it does
that after a pack update), the new copy comes with 0x400 again. Either
keep the current file, or set *Stack Size* to `0x6000` in the new one and
commit it. `.gitignore` keeps `keil/RTE/Device/` and ignores only the
generated `RTE/_<target>/` folders.

> If the stack is left at the default 0x400, the device hard-faults on the
> first MP3 frame. The debug UART then prints
> `ASSERT ...main.c:NN: HardFault CFSR=... HFSR=...` and the device resets.

## 4. Project settings, for reference

The generator `tools/keil/gen_keil_project.py` writes all of these. Run it
again after adding or removing a `.c` file: `python tools/keil/gen_keil_project.py`.
Alternatively, add the file in µVision by hand.

The two targets differ only in the chip settings. The device names, memory
sizes, flash algorithms and SVD files were copied from the pack's own
description file (`Keil.STM32F4xx_DFP.pdsc` in pack 2.17.1, devices
`STM32F429VI` and `STM32F407VG`):

| Setting | AudioBuddy_PCB | Discovery |
|---|---|---|
| Device | STM32F429VITx | STM32F407VGTx |
| Define | `STM32F429xx` | `STM32F407xx` |
| Flash (IROM1) | 0x08000000, 2 MB | 0x08000000, 1 MB |
| SRAM (IRAM1) | 0x20000000, 192 KB | 0x20000000, 128 KB |
| CCM (IRAM2) | 0x10000000, 64 KB | 0x10000000, 64 KB |
| Flash algorithm | `STM32F4xx_2048.FLM` | `STM32F4xx_1024.FLM` |
| SVD (System Viewer) | `STM32F429.svd` | `STM32F407.svd` |
| Scatter file | `keil/AudioBuddy_F429.sct` | `keil/AudioBuddy_F407.sct` |

`firmware/stm32/src/board/board.h` stops the build with an `#error` if a
target's define does not match its board (for example `STM32F407xx` with
`BOARD_DISCOVERY=0`).

Settings shared by both targets:

| Setting | Value |
|---|---|
| Compiler | ARM Compiler 6, `-O2` (Optimization: `-O2`), language `gnu11`, warnings "AC5-like" |
| Defines (both) | `USE_HAL_DRIVER HSE_VALUE=8000000 BOARD_DISCOVERY=0/1`, plus the device define above |
| Include paths | in this order: `firmware/stm32/third_party/cmsis/Core/Include`, `firmware/stm32/third_party/cmsis/Device/ST/STM32F4xx/Include`, `firmware/stm32/third_party/stm32f4xx_hal_driver/Inc` (first, see section 2 step 6), then `firmware/stm32/src/{board,sys,drv,bsp,audio,practice,app,port}`, `firmware/stm32/third_party/{fatfs,minimp3}`, `shared` |
| Library | **MicroLIB** on (`printf` goes to `fputc` → debug UART, see `sys/debug.c`) |
| Linker | the target's scatter file (above), `--map --info sizes,totals,unused,stack --callgraph` |
| Source groups | `main`, `board`, `sys`, `drv`, `bsp`, `audio`, `practice`, `app`, `port`, `fatfs`, and **`hal`**: the 29 `.c` files of `firmware/stm32/third_party/stm32f4xx_hal_driver/Src` (ST's code, unchanged; configured by `firmware/stm32/src/board/stm32f4xx_hal_conf.h`) |
| RTE | CMSIS:CORE, Device:Startup |
| After build | `fromelf --bin` → `AudioBuddy.bin` |
| Not compiled | `third_party/fatfs/ffsystem.c` (not needed with this config), `port/afile_stdio.c` (PC builds only) |

### Memory map (keil/AudioBuddy_F429.sct and AudioBuddy_F407.sct)

The two scatter files are the same except for the flash and SRAM sizes.
"Used" is from the compile check's link step (see [architecture.md](architecture.md#6-memory));
Keil's own numbers will be close but not equal.

| Region | Address | PCB (STM32F429VIT6) | Discovery (STM32F407VGT6) | Contents, used |
|---|---|---|---|---|
| Flash | 0x08000000 | 2 MB | 1 MB | code + constants, ~246 KB used (PCB; ~243 KB Discovery), of which the HAL ~31 KB |
| SRAM | 0x20000000 | 192 KB (SRAM1 112 + SRAM2 16 + SRAM3 64, contiguous) | 128 KB (SRAM1 112 + SRAM2 16) | `.data`/`.bss` and **all DMA buffers**, ~126.6 KB used |
| CCM | 0x10000000 | 64 KB | 64 KB | stack (24 KB) + variables marked `AB_CCM`, ~63.8 KB used (216 B free) |

So the PCB has about 65 KB of SRAM free, the Discovery board only about
1.4 KB (1436 B). A new feature that needs DMA-capable RAM fits on the PCB
first; if it must also run on the Discovery board, it has to fit in that
1.4 KB.

**Never** mark a DMA buffer `AB_CCM`. DMA cannot reach CCM: the transfer
would silently read zeros or raise a DMA transfer error.

After a build, the end of the build log and `keil/Listings/<target>/AudioBuddy.map`
("Image component sizes", "Execution Region") show the real numbers. The
callgraph file `AudioBuddy.htm` shows the maximum stack depth. Check it if
you add a big local array.

## 5. Flash and debug

1. Options for Target → **Debug**: select *ST-Link Debugger* → Settings:
   Port *SW*, Max clock 4 MHz, Reset *SYSRESETREQ*.
2. Options → **Utilities**: tick *Use Debug Driver*. Under Settings →
   *Flash Download*, the target's algorithm should be listed: the 2 MB one
   (`STM32F4xx_2048.FLM`) for AudioBuddy_PCB, the 1 MB one
   (`STM32F4xx_1024.FLM`) for Discovery. Also tick *Reset and Run*.
3. F8 (Download) flashes; Ctrl+F5 starts a debug session.
4. Debug UART: 115200 8N1. On the PCB it is on header J2 (1=3V3 2=TX 3=RX 4=GND); on the Discovery
   board it is on PB6 (TX) and PB7 (RX), wired to a USB-UART adapter.
   Type `help` for the console (see [user_manual.md](user_manual.md#serial-console)).

Useful while debugging:

* *View → System Viewer → DMA1* shows the stream NDTR counters moving while
  audio plays.
* *Peripherals → Core Peripherals → Fault Reports* after a HardFault.
* The watch expressions `g_app`, `g_set` and `s_state` (in audio_engine.c)
  cover most of the state.
* With the SVD loaded, *Event Recorder* is not used. Logging goes through the
  UART ring buffer, so there is no semihosting and no ITM requirement.

## 6. Without Keil (CI or a quick check)

`tests/target/compile_check.ps1` compiles every firmware file for Cortex-M4F
with clang (zig), using the CMSIS headers vendored in
`firmware/stm32/third_party/cmsis`, together with the HAL and Keil's
`system_stm32f4xx.c`. Then it links everything with ld.lld for the board's
flash, SRAM and CCM (not with armlink, so the sizes are close to Keil's but
not equal). It catches compile errors, warnings, duplicate or missing
symbols and RAM overflow on a PC without Keil. See [testing.md](testing.md).

## 7. Common problems

| Symptom | Fix |
|---|---|
| `L6050U: The code size of this image exceeds the maximum allowed` | MDK-Lite (32 KB). Use MDK-Community or another non-Lite edition. |
| `L6406E: No space in execution regions ... RW_IRAM1` | Static SRAM grew past 192 KB (PCB) or 128 KB (Discovery). Look at "Image component sizes" in the map file and move CPU-only buffers to `AB_CCM` (not DMA buffers!). |
| `#error "Audio Buddy PCB needs the STM32F429xx define"` (or the Discovery one) | The target's device define does not match its board. Run `tools/keil/gen_keil_project.py` again, or fix *Options → C/C++ → Define*. |
| Flash download fails or erases the wrong size | The target's device or flash algorithm does not match the chip on the board: AudioBuddy_PCB is for the STM32F429VIT6, Discovery for the STM32F407VGT6. |
| `L6406E ... RW_IRAM2` | CCM full: the `AB_CCM` data exceed 64 KB. |
| A failed `ScatterAssert(ImageLength(RW_STACK) >= 0x6000)` | The startup file's stack is smaller than 0x6000, usually because µVision replaced `keil/RTE/Device/.../startup_*.s` with the pack copy. Set *Stack Size* back to `0x6000` (section 3). |
| A failed `ScatterAssert(ImageLimit(RW_STACK) <= 0x10010000)` | CCM full: `AB_CCM` data plus the 24 KB stack exceed 64 KB. Move a CPU-only buffer from `AB_CCM` to normal SRAM (the PCB has ~65 KB free there). |
| `L6218E: Undefined symbol SystemInit` | The RTE component Device:Startup is missing. Re-select it in *Manage Run-Time Environment*. |
| `cannot open source input file "stm32f4xx.h"` or `"stm32f4xx_hal.h"` | The include paths are incomplete (the project is older than the HAL conversion): run `tools/keil/gen_keil_project.py` again. If only RTE files are missing, the STM32F4xx_DFP pack is not installed or the RTE is not resolved. |
| Errors about unknown HAL names (`HAL_...`, `__HAL_RCC_...`), or `USE_HAL_DRIVER` not defined | The `hal` group or the `USE_HAL_DRIVER` define is missing: run `tools/keil/gen_keil_project.py` again. If the HAL compiles but complains about missing register or bit names, the pack's older CMSIS headers were picked (section 2, step 6). |
| HardFault on the first MP3 | Stack size is not 0x6000: a startup file was replaced, e.g. by a µVision config-file update (section 3). |
| `#error "Unknown compiler"` in cmsis_compiler.h | ARM Compiler 5 is selected. Switch to version 6. |
