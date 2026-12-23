English | [简体中文](architecture.zh-CN.md)

# Architecture

Firmware for an STM32F4 (STM32F429VIT6 on the PCB, STM32F407VGT6 on the
Discovery prototype; one source for both), plus a Bluetooth-only module (Feasycom
FSC-BT1036C, no Wi-Fi) that the STM32 controls with AT commands. This page
covers the block structure, the threads of execution, the audio path,
memory, and where to change what. Read it before changing the firmware.

## 1. System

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

* **STM32F429** (PCB) or **STM32F407** (Discovery) does all the audio work:
  decoding, speed change, mixing, recording and the comparison. It also runs
  the UI and the settings. Both run at 168 MHz with the same code; see
  [section 6a](#two-chips) for what differs.
* **FSC-BT1036C** runs the Bluetooth stacks with Feasycom's own firmware:
  there is no second firmware to write. Over I2S3 (always 48 kHz) it receives
  PCM to send to the headset (A2DP/SBC or HFP voice), and sends back the
  headset microphone (HFP). Over USART2 the STM32 sends AT commands and
  receives events (connection state, stream state, phone/watch data). Driver:
  `drv/bt_module.c`. Module guide: [bt_module.md](bt_module.md). Phone/watch
  messages: `shared/remote_protocol.h`. Why this module:
  [design_decisions.md](design_decisions.md).
* **WM8960** is the wired path: headphones or a 4-pole headset (with mic and
  button), the speaker, and the on-board MEMS mic.
* **USB (OTG_FS, PA11/PA12)**: with a computer on the cable the microSD card
  becomes a USB drive (mass storage, Bulk-Only + SCSI). See
  [USB drive](#usb-drive) below.

## 2. Source tree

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

Layering: `app → practice/audio → drv/bsp → sys → STM32Cube HAL → CMSIS`.
Pin names stay `GPIOx, n` pairs in `board.h`; `AB_GPIO_PORT()` / `AB_GPIO_MASK()` /
`AB_GPIO_NUM()` turn them into HAL arguments, so the drivers call `HAL_GPIO_*` directly. The modules in
`audio/` and `practice/` do not touch hardware. They use `afile.h` for files
and plain buffers for samples, which is why the same code builds on a PC for
the unit tests and for `tools/abtool` (`HOST_BUILD`, `tests/host/afile_stdio.c`).

## 3. Execution model

There is no RTOS. One main loop and a few short interrupts:

| Context | Priority | Work | Must finish within |
|---|---|---|---|
| DMA1 Stream3/2 (I2S RX half/full) | 1 | copy DMA half-buffer → mic FIFO, then refill the same TX half: output FIFO → DMA half-buffer, or silence on underrun | a few µs |
| DMA1 Stream4/7 (I2S TX) | 2 | errors only: in full duplex the HAL reports half/full from the RX stream | |
| USART2 + DMA1 Stream5 (Bluetooth module) | 5 | TX: next bytes (HAL_UART interrupt); RX is circular DMA into a ring buffer, its interrupt only serves the HAL | |
| OTG_FS (USB drive or keyboard) | 6 | device: HAL_PCD_IRQHandler, enumeration (EP0), copy bulk packets FIFO ↔ buffer; host: HAL_HCD_IRQHandler, channel and port events | a few µs per packet |
| SysTick | 6 | `HAL_IncTick()`: ms counter | |
| USART1 (debug) | 7 | TX ring buffer, RX bytes (HAL_UART interrupt) | |
| **main loop** | — | everything else | — |

The main loop (`app_loop` in `app/app.c`, called forever from `main`):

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

Rule: **no main-loop step may block longer than the output FIFO lasts**
(2048 frames = 43 ms at 48 kHz). Long jobs are split: the OLED flushes one
page per pass and the recorder writes in 4 KB blocks. The one exception is the
practice analysis (`compare_run`, 100–300 ms). It runs while playback is
paused, and it borrows the time-stretch buffer as DTW workspace
(`engine_scratch()`). Playback rebuilds that buffer before it resumes.

Underruns (FIFO empty when the DMA needs data) play silence and are counted:
the `status` console command shows `underruns`. Mic FIFO overflows are counted
as `mic overruns`.

## 4. Audio path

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

The engine rate and the I2S rate depend on the route (both I2S ports share PLLI2S):

| Route | Engine | I2S | Why |
|---|---|---|---|
| Bluetooth music (A2DP) | 48000 Hz | 48000 Hz | the module's I2S format is fixed at 48 kHz (`AT+I2SCFG=3`) |
| Bluetooth practice / recording | 16000 Hz | 48000 Hz | features are computed at 16 kHz; `audio/rate3.c` converts ×3 up (to the headset) and down (headset mic) in the DMA interrupts |
| Wired practice / recording | 16000 Hz | 16000 Hz | |
| Wired music | the file's rate if PLLI2S can make it (8/16/22.05/32/44.1/48 kHz), else 44.1 kHz | same | no resampling in the common case |

Keeping the Bluetooth I2S at one rate means switching between music and
practice never restarts the module's audio clock.

Changing the route or rate stops the I2S, reprograms PLLI2S and restarts it,
then re-seeks the source, which causes a short silence.

The algorithms are described in [algorithms.md](algorithms.md).

## 5. Practice (compare with the original)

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

Features are computed on the fly (in both directions), so no second pass over
the audio is needed, and the analysis works on ~1 KB/s of features rather than
32 KB/s of PCM.

## 6. Memory

| Chip | Flash | SRAM (DMA-capable) | CCM (CPU only) |
|---|---|---|---|
| STM32F429VIT6 (PCB) | 2 MB | 192 KB | 64 KB |
| STM32F407VGT6 (Discovery) | 1 MB | 128 KB | 64 KB |

Measured by the link step of `tests/target/compile_check.ps1` (see
[testing.md](testing.md); zig / ld.lld, close to Keil's figures but not
equal). The numbers are almost the same for both chips, because the code is
the same:

| Region | Used | Main users |
|---|---|---|
| Flash | ~246 KiB (251 912 B) of 2048 on the PCB, ~243 KiB (249 288 B) of 1024 on the Discovery board | code, STM32Cube HAL (~31 KB), minimp3 tables, font |
| SRAM | 126.6 KiB (129 652 B, 0.5 KB heap included): ≈ 65.4 KiB (66 956 B) free of 192 on the PCB, 1436 B free of 128 on the Discovery board | audio_engine (source/decoder, time-stretch, mic FIFO 16 KB (8192 samples), out FIFO, stage buffers), compare 9 KB, I2S DMA buffers 7.5 KB, subtitles `sub_t` 5.2 KB, recorder 4.7 KB, Bluetooth driver 2.7 KB (UART DMA ring 1 KB, TX ring 0.5 KB, line and message buffers), USB drive 2.3 KB (2 KB sector buffer), USB keyboard state 0.6 KB, HAL handles (2 I2S, 5 DMA, 2 UART, SPI, I2C, ADC, 2 timers, RTC) |
| CCM | 39.8 KiB + 24 KiB stack of 64 (216 B free) | practice feature arrays with pitch byte (32 KB), words of the practised line 0.4 KB, review list 2.1 KB, FFT tables (3.6 KB), Bluetooth command queue 1 KB, USB keyboard descriptor and report buffers 0.4 KB, the HAL's USB device / host handles (one union, 1.2 KB; OTG_FS has no DMA), stack |

(Bytes as printed by the compile check's link step, v2.0 + USB drive + USB
keyboard, on the STM32Cube HAL. The Keil
map file (`keil/Listings/<target>/AudioBuddy.map`) is the final word.)

Rules:

* **DMA buffers must be in SRAM.** `AB_CCM` (CCM) is for CPU-only data.
* The stack is 24 KB because minimp3 uses 16.7 KB of stack per frame.
* The DTW back-pointer matrix (16 KB) has no memory of its own. It borrows the
  time-stretch input buffer during analysis (`engine_scratch()`,
  `dtw_set_workspace()`). On a PC it uses a static array.
* There is no `malloc`. All memory is static, so the build output shows the
  whole budget.
* The PCB (STM32F429) has ≈ 65 KB of SRAM left. The Discovery board
  (STM32F407) has only ≈ 1.4 KB, so a feature that must also run there needs
  room. (The console `config` command already prints line by line from a
  160-byte stack buffer; that freed 1.8 KB for the HAL.) Before raising
  anything, first look at:
  the USB sector buffer (`MSC_BUF_BYTES`, 2 KB; 1 KB still works, a little
  slower), the
  subtitle cue limit (`SUB_MAX_CUES`, 8 bytes per cue), or moving `sub_t` to
  CCM (allowed, the SD driver does not use DMA; CCM then needs the stack
  reduced, which is safe only if minimp3's worst case is re-measured).

## <a id="two-chips"></a>6a. Two chips: STM32F429 (PCB) and STM32F407 (Discovery)

The PCB (hardware rev 0.3) has an **STM32F429VIT6**. The Discovery prototype
keeps the **STM32F407VGT6** of the STM32F407G-DISC1 board. One source tree
builds for both. The Keil target, or the `-Discovery` switch of the compile
check, picks the chip.

| | STM32F429VIT6 (PCB) | STM32F407VGT6 (Discovery) | Source |
|---|---|---|---|
| Package, pins | LQFP-100 | LQFP-100, **same pin numbers and names** | DS9405 figure 11 and table 10 vs. DS8626 |
| Alternate functions used here | same AF numbers | same AF numbers | DS9405 table 12 (pp. 75–79) |
| Flash / SRAM / CCM | 2 MB / 192 KB / 64 KB | 1 MB / 128 KB / 64 KB | DS9405 figure 19 (p. 86); RM0090 2.3.1 (p. 68) |
| Clock used | 168 MHz | 168 MHz | `sys/clock.c` |
| RCC chapter in RM0090 | 6 (p. 151) | 7 (p. 214) | RM0090 rev 23 |
| CMSIS header | `stm32f429xx.h` | `stm32f407xx.h` | `third_party/cmsis`, ST v2.6.12 |
| Keil device | STM32F429VITx | STM32F407VGTx | [keil_setup.md](keil_setup.md#4-project-settings-for-reference) |

What had to change in the code:

* `sys/clock.c`: the F429's `RCC_PLLI2SCFGR` has an extra field, PLLI2SQ
  (bits 27:24, the SAI clock divider). Writing 0 there is a "wrong
  configuration" (RM0090 6.3.23, p. 205), so the code keeps it at 4, its
  reset value: on the F429 it calls `HAL_RCCEx_PeriphCLKConfig()` with
  `RCC_PERIPHCLK_PLLI2S` and `PLLI2SQ = 4`, because the HAL's plain I2S path
  would leave Q = 0. On the F407 these bits are reserved.
* `PWR_CR_VOS` is one bit on the F407 and two bits on the F429. The CMSIS
  header of each chip gives the right mask, so
  `__HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1)` selects
  scale 1 on both.
* `board/board.h` checks that the device define matches the board and sets
  `MCU_NAME`, which the console banner prints.

**Why still 168 MHz?** The F429 can run at 180 MHz, but USB needs exactly
48 MHz from the same PLL (VCO / Q). With HSE 8 MHz: 336 MHz / 7 = 48 MHz at
168 MHz. At 180 MHz the VCO is 360 MHz, and 360 / 7.5 is not a valid Q.
168 MHz is also the F429's limit in voltage scale 1 *without* over-drive
(RM0090 3.5.1, p. 80), so no over-drive sequence is needed. Timing, the
PLLI2S audio table and the 5 flash wait states (RM0090 p. 81, tables 11 and
12) are therefore identical on both chips.

**Not used (yet):** the F429's SAI, LCD-TFT controller, DMA2D and SDRAM
controller (FMC). Their pins are already taken on this board: SAI1 block A
is on PE2–PE6 (the buttons), and the FMC data lines are on port D (LEDs,
encoder, USB-C control), see DS9405 table 12.

## <a id="usb-drive"></a>6b. USB drive

```
computer --USB FS--> OTG_FS IRQ -> HAL_PCD_IRQHandler -> callbacks (drv/usb_otg.c)
                       EP0: usb_std_setup() -> descriptors, SET_ADDRESS, SET_CONFIGURATION, ...
                       EP1 OUT/IN: packets <-> 2 KB buffer
                     main loop: msc_poll() (drv/usb_msc.c)
                       CBW -> SCSI command -> sd_read()/sd_write() 4 sectors at a time -> CSW
```

* **Cable sense**: VBUS on a GPIO (PCB: PA8 via a 33k/82k divider; Discovery: PA9),
  debounced 50 ms. The peripheral is powered only with a cable, and its
  D+ pull-up is on only while `usb_drive = 1`.
* **One owner for the card.** FatFs and the computer must never use the card
  at the same time. The app hands it over when the computer configures the
  device (`usb_enter()` in app.c: stop practice / recording / playback, save
  position and settings, unmount) and takes it back on eject, unplug, MENU
  hold, or 3 s without configuration (`usb_leave()`: mount, reopen the last
  file). A charger never configures the device, so charging alone does not
  stop playback.
* **SD access stays in the main loop**: the interrupt only moves 64-byte
  packets; `msc_poll()` does the slow card reads/writes, a few steps per
  pass. Enumeration still works while the main loop is busy.
* **Removal is sticky** in `sd_present()`: if the slot is seen empty, the
  next access re-initialises the card, and the computer gets a SCSI
  "medium changed" unit attention.
* Full description, with page references into RM0090 and the USB / SCSI
  standards in `datasheets/`: [usb_drive.md](usb_drive.md).
* Tested on a PC with a fake host and a RAM disk (`tests/host/test_usb.c`);
  the HAL_PCD driver (`usb_otg.c`) is only compile- and link-checked so far.

## <a id="usb-keyboard"></a>6c. USB keyboard and mouse (host mode)

```
OTG adapter + keyboard -> usb_port_poll(): host cable? (PCB: TUSB320 ID pin, Discovery: PA10)
                            -> charger off, boost on, 5 V switch on; usbh_start() (OTG_FS host mode)
                          usbh_port_poll(): attach, reset, speed            (drv/usb_host.c)
                          hid_poll(): enumerate, then poll the interrupt IN pipes   (drv/usb_hid.c)
                          app.c poll_usb_input(): key / button / wheel events -> virtual buttons
```

* **Same port, two roles**: `usb_port.c` decides between the USB drive
  (device) and a keyboard (host). Only one runs at a time.
* **Interrupt-driven transfers, polled results**: HAL_HCD works only through
  its interrupt handler, so the OTG interrupt is on in host mode too
  (priority 6, below audio and Bluetooth); it moves the packets and reports
  each transfer's result. `usb_port_poll()` runs on every main loop pass,
  `poll_usb_input()` every 2 ms; they start transfers and read the results.
  The port reset is timed by the driver (60 ms, non-blocking) instead of
  `HAL_HCD_ResetPort()`, which busy-waits. Nothing in the main loop blocks.
* **Keys become buttons**: keys that stand for a device button (Space =
  PLAY, ...) feed their own click detectors, so double click = stop works
  the same; other keys call the actions directly.
* **Safe defaults**: every new pin's reset state gives the rev 0.1
  behaviour (sink only, charging, no 5 V out).
* `usb_hid.c` has no register access and is tested on a PC
  (`tests/host/test_hid.c`); `usb_host.c` (HAL_HCD) and `usb_port.c` are
  only compile- and link-checked so far.
* Full description: [usb_keyboard.md](usb_keyboard.md).

## 7. Bluetooth module (STM32 ↔ FSC-BT1036C)

* USART2, 115200 8N1, RTS/CTS on the PCB. Plain-text AT commands, one in
  flight at a time. Each ends with `OK` or `ERRnnn` (2 s timeout). The
  module also sends events such as `+A2DPSTAT=5` at any time.
* At start-up the driver resets the module, checks the stored settings
  (`AT+PROFILE=339`, `AT+I2SCFG=3`), sets the rest, and reports
  `BT_EVT_READY`. Details and the full command list: [bt_module.md](bt_module.md).
* I2S3 (STM32 master, 48 kHz 16-bit stereo) carries audio both ways. The
  module is the slave.
* Headset keys are derived from stream state changes the STM32 did not
  request (bt_module.md section 6).
* Phone / watch: BLE transparent service FFF0. Text messages with a checksum,
  `AT+GATTSEND` out, `+GATTDATA` in: [ble_gatt.md](ble_gatt.md).
* Module firmware updates: the console command `bt bridge` turns the STM32
  into a UART bridge for Feasycom's PC tool.

## 8. Power

* Off = STOP mode (board current still to be measured). Before it,
  settings and the position are saved, the codec is powered down and the
  Bluetooth module is held in reset (RESET low, its lowest-current state; to be measured).
* Wake-up comes from the PLAY button (EXTI) or the RTC wake-up timer (vibration
  timer events). PLAY must be held for 1 s to power on (then a clean reset).
  After an RTC wake-up the device vibrates if a timer event is due, then sleeps
  again. `clock_init()` restores the PLL after every wake-up.
* Auto-off after `auto_off_min` idle minutes. Below 3.40 V the state is saved
  and the device switches off.

## 9. Where to change what

| Task | Where |
|---|---|
| Move a pin / new board | `board/board.h` (one place), and `hardware/pinout.csv` |
| New button action | `on_player_button` / `on_practice_button` in `app/app.c` |
| New remote command (watch / console) | `enum remote_cmd` in `shared/remote_protocol.h` → `app_remote()` in `app/app.c` → button in `tools/ble_remote/index.html` |
| New setting | `settings_t` + `settings_defaults()` + `k_keys[]` in `app/settings.c`; optionally `k_set[]` in `app/ui.c` |
| New screen | `SCR_*` in `app/app.h`, `draw_*` + list handling in `app/ui.c` |
| New file format | `audio/source.c` (dispatcher) + a reader with the same interface as `wav.c` |
| Comparison tuning | `cmp_default_config()` in `practice/compare.c`; check with `tools/abtool compare` and the PC tests |
| New Bluetooth module command / event | `drv/bt_module.c` (`on_line()` for events, `queue_cmd()` for commands); test it in `tests/host/test_main.c` `test_bt_module()` |
| Vibration pattern | `bsp/vibra.c` |
| Key / mouse button for an action | `hid_key()` / `on_hid_event()` in `app/app.c` ([usb_keyboard.md section 12](usb_keyboard.md#12-changing-the-code)) |
