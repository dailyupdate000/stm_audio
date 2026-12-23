English | [简体中文](testpoints.zh-CN.md)

# Scope test points (TP1, TP2)

Two spare pins that the firmware drives **high while a piece of code runs**.
With an oscilloscope you can then see, on the real board, how long the audio
refill takes, how much time it leaves, and whether the USB interrupt ever gets
in its way. They are off by default and cost nothing when off.

Code: [`sys/testpoint.h`](../firmware/stm32/src/sys/testpoint.h),
[`sys/testpoint.c`](../firmware/stm32/src/sys/testpoint.c), pins in
[`board/board.h`](../firmware/stm32/src/board/board.h).

![TP1 and TP2 on a two-channel scope](images/testpoints_timing.svg)

## 1. What they show

| Test point | High while ... | Where in the code | How often |
|---|---|---|---|
| **TP1** | the codec port's audio buffer is refilled: the next half buffer (240 stereo frames) is copied from the engine's ring buffer, and the microphone half buffer is passed on while recording | `half_done()` in [`drv/i2s_audio.c`](../firmware/stm32/src/drv/i2s_audio.c), called from the DMA interrupt of the codec's I2S receive stream (priority 1) | once per half buffer: 240 frames ÷ sample rate (table in section 5) |
| **TP2** | the USB interrupt runs (USB drive *or* USB keyboard/mouse) | `OTG_FS_IRQHandler()` in [`drv/usb_otg.c`](../firmware/stm32/src/drv/usb_otg.c) (priority 6) | only while USB is busy: during a file copy many short pulses; with a keyboard a few per poll interval; nothing without a USB cable |

Why these two: the audio refill is the one deadline the firmware must never
miss (a late refill is a click or crackle), and the USB interrupt became
interrupt-driven in host mode with the move to the HAL (see
[design decision D6](design_decisions.md)). Audio has the higher priority
(1 vs 6), so USB can never delay the start of a refill; the scope shows it.

The pulse also includes the HAL's own interrupt code around the callback for
TP2 (the whole `OTG_FS_IRQHandler`), but not the few cycles of the CPU's
interrupt entry before the first instruction.

## 2. Pins

| Board | TP1 | TP2 | Ground |
|---|---|---|---|
| **Audio Buddy PCB** (STM32F429VIT6) | **PB3** = SWO line, on **J1 pin 6** (10-pin SWD header; netlist: `SWO = U1.89(PB3) J1.6`) | **PE13**, IC pin 44: not routed anywhere, no pad. Touch the IC leg with a sharp probe tip, or solder a thin wire (e.g. 0.1 mm enamelled) to the leg | J1 pin 3, 5 or 9, or test point TP3 |
| **STM32F407G-DISC1** | **PE13**, header **P1 pin 31** (MCU pin 44) | **PE14**, header **P1 pin 32** (MCU pin 45) | P1 pin 23 (closest), or 1, 2, 5, 49, 50 |

**PCB, header J1** (TP1 on pin 6, ground on 3, 5 or 9):

![PCB SWD header J1: pin 6 = TP1, pins 3, 5, 9 = GND](images/testpoints_pcb_j1.svg)

**PCB TP2 and Discovery TP1 / TP2 on the MCU itself** (pin 44 = PE13, 45 =
PE14; on the PCB pin 44 has no pad, so this picture is what you need to find it):

![LQFP-100 top view: pin 44 = PE13, pin 45 = PE14, pin 89 = PB3](images/testpoints_lqfp100.svg)

**Discovery, header P1** (TP1 on pin 31, TP2 on pin 32, nearest ground on pin 23):

![STM32F407G-DISC1 header P1: pin 31 = PE13 = TP1, pin 32 = PE14 = TP2, GND pins](images/testpoints_disco_p1.svg)

The three pictures are made by
[`tools/docs/gen_testpoint_pictures.py`](../tools/docs/gen_testpoint_pictures.py)
(standard Python, offline); its header lists the source of every pin number.

Checks behind this choice:
* PCB: `hardware/pinout.csv` / `netlist.csv` do not use PE13; PB3 only goes to
  J1 (SWO, used for optional trace output, which the firmware does not use).
  While the test points are on you cannot use SWO trace in Keil; **SWD
  debugging still works** (it uses PA13 / PA14).
* Discovery: in the MB997 E01 schematic (ST, the revision whose SHA-256 is in
  [datasheets/README.md](datasheets/README.md#stm32-documents-not-in-the-repository))
  PE13 and PE14 connect only to the MCU and header P1. PB3 is not used on this
  board because it goes to the on-board ST-LINK's SWO.
* No pin is used by anything else in the firmware on that board (checked
  against every `PIN_...` in board.h).

## 3. Turning them on

1. In Keil: *Project → Options for Target → C/C++ → Define*, add
   `AB_TESTPOINTS=1` (separated by a space from the other defines), for the
   target you build. Or change `#define AB_TESTPOINTS 0` to `1` in
   `board/board.h`.
2. Rebuild (F7) and flash.
3. The boot log on the serial console confirms it:
   ```
   I tp: test points on: TP1 PB3 (J1 pin 6) = audio refill, TP2 PE13 (IC pin 44) = USB interrupt
   ```
   (on the Discovery board: `TP1 PE13 (P1) ... TP2 PE14 (P1)`). No such line =
   the define did not reach the build.

Without the define every `TP1_HIGH()` / `TP2_LOW()` ... is an empty macro: no
code, and the pins keep their reset state. The compile check builds both ways
(`-Define AB_TESTPOINTS=1`, see [testing.md](testing.md)); with test points on
the firmware is about 350 bytes larger and uses no extra RAM.

## 4. Connecting the scope

* Channel 1 → TP1, channel 2 → TP2, probe grounds to the board ground
  (section 2). Use the short ground spring if you have one: the edges are fast.
* 3.3 V logic: 1 V/div, DC coupling, both channels.
* Trigger: channel 1 (TP1), rising edge, level about 1.6 V, mode *Normal*.
* Time base: start at 1 ms/div (you see one pulse about every 5 ms at
  44.1 kHz), then zoom in on a pulse (10-50 µs/div) to read its width.
* A third channel, if you have one: the codec's I2S word clock **PB12**
  (both boards). It runs at the sample rate and gives a fixed time reference
  for section 7.
* Play an MP3 (most are 44.1 kHz) through the wired headset; the test points
  only pulse while the I2S ports run, i.e. from the first playback on.

## 5. Measurement 1: refill time and margin

Measure on TP1:

| Value | How | What it means |
|---|---|---|
| **period** T | rising edge to rising edge | must match the table below; anything else = wrong sample rate or missed interrupts |
| **width** w | rising to falling edge; use the scope's *max* measurement or persistence over a minute of playback | how long the refill takes |
| **margin** | T − w | time left before the refill would be too late |

Expected period (240 frames per half buffer, `I2S_HALF_FRAMES` in
`drv/i2s_audio.h`):

| Sample rate | 8 kHz | 16 kHz | 22.05 kHz | 32 kHz | 44.1 kHz | 48 kHz |
|---|---|---|---|---|---|---|
| period T | 30.0 ms | 15.0 ms | 10.88 ms | 7.50 ms | **5.44 ms** | **5.00 ms** |

The refill must finish before the DMA comes back to the half it is writing:
that is almost a whole period T (the driver comment says: half a buffer minus
about 10 µs). The refill is a copy of 480 samples (plus the mic copy while
recording), so **the width should be a small fraction of T**, typically tens of
microseconds; this is an expectation, not yet measured. Read the max width
during playback with speed change and during recording too (practice mode),
because those add work in the main loop that can disturb the timing.

Rules of thumb:
* width < 10 % of T: fine.
* width varies a lot, or grows towards T: something holds the CPU inside the
  interrupt (look at what `i2s_tx_fill()` / `i2s_rx_data()` in
  `audio/audio_engine.c` do in that mode).
* the period jumps (one pulse missing, then two close together): an interrupt
  of the same or higher priority blocked the DMA interrupt for a whole half
  buffer. Only priority 0 is higher: the wake-up buttons and the RTC wake-up
  interrupt (the RTC one waits about 61 µs for the calendar to resync).

## 6. Measurement 2: does USB delay the audio?

Plug the USB cable into a computer and copy a large file to the device (USB
drive mode), or plug in a USB keyboard and type (host mode). Keep the music
playing in keyboard mode. In USB drive mode playback stops (the computer owns
the card), but the I2S ports keep running with silence (they stop only at
power-off), so TP1 keeps its rhythm and still shows whether USB delays it.

What to look for:
* **TP2 pulses are short** (each interrupt handles one FIFO entry or a few
  64-byte packets): microseconds, not milliseconds.
* **TP1 inside TP2 is normal**: audio (priority 1) interrupts the USB handler
  (priority 6), so TP1 can rise while TP2 is high; TP2 then simply lasts
  longer. TP1's period must stay exactly as in section 5.
* **TP2 must never be high for a long stretch** (milliseconds): that would
  starve the main loop, which fills the audio ring buffer and serves the SD
  card, and shows up later as an underrun (`status` on the console prints the
  underrun count).
* In keyboard mode, TP2 pulses should come in a steady rhythm (the keyboard's
  poll interval, usually 8-10 ms, plus the port events). A burst of pulses with
  no keys pressed means the host driver retries a transfer (NAK/errors): note
  it and check `usbh_errors` in `status`.

## 7. Measurement 3: latency and jitter (with the I2S word clock)

With the word clock PB12 on a third channel and the scope triggering on TP1:
* Set persistence (or infinite persistence) and watch the word clock edges
  next to TP1's rising edge over a minute. The spread of TP1's rising edge
  relative to the word clock is the **interrupt latency jitter**.
* A few microseconds of spread is normal (other interrupts, flash wait states).
  A spread of tens of microseconds or more means something keeps interrupts
  disabled or runs at priority 0 for that long.

## 8. What the readings mean

| Seen on the scope | Likely cause | Where to look |
|---|---|---|
| no pulses on TP1, boot log has the `tp` line | the I2S ports are not running (nothing played yet, or start failed) | console log `engine` / `i2s`; [troubleshooting.md](troubleshooting.md) |
| no pulses on either pin, no `tp` line | `AB_TESTPOINTS=1` not in this target's defines | section 3 |
| TP1 period wrong | wrong sample rate: PLLI2S / I2S divider | `sys/clock.c` (`clock_set_audio_rate`), `drv/i2s_audio.c` |
| TP1 width close to the period | refill too slow in that mode | `audio/audio_engine.c` (`i2s_tx_fill`, `i2s_rx_data`) |
| TP1 missing a pulse, then two close together | a priority-0 interrupt or a long section with interrupts disabled | `drv/rtc.c` (wake-up), `app/app.c` (EXTI), any `__disable_irq` |
| TP2 high for milliseconds | USB handler stuck in a loop or a FIFO problem | `drv/usb_otg.c`, `drv/usb_host.c` |
| TP2 bursts with an idle keyboard | host retries (NAK / transfer errors) | `drv/usb_host.c`, `status` → `usbh_errors` |
| clicks although TP1 looks perfect | the main loop does not keep the ring buffer filled (SD card too slow, decode too slow): an underrun, not an interrupt problem | `status` → underruns; [testing.md](testing.md) |

## 9. Moving a test point to other code

The macros work anywhere, also in interrupts (one store to the GPIO BSRR
register via `HAL_GPIO_WritePin`):

```c
#include "testpoint.h"
...
TP2_HIGH();
something_to_measure();
TP2_LOW();
```

Useful places: around the `sd_read()` call in `drv/diskio.c` or inside
`sd_read()` in `drv/sdcard.c` (SD sector time, see the estimate in
[design decision D6](design_decisions.md)), around the
`mp3dec_decode_frame()` calls in `audio/mp3_reader.c` (MP3 decode time per
frame; main loop, so the audio interrupt will show up inside the pulse), or around the Bluetooth DMA interrupt in
`drv/bt_module.c`. Remove the TP2 lines from `OTG_FS_IRQHandler` if you reuse
TP2, so one pin shows one thing.

## 10. Turning them off again

Remove `AB_TESTPOINTS=1` (or set it back to `0` in board.h) and rebuild. The
pins return to their reset state (input), and on the PCB SWO trace on J1 pin 6
is available again. Leave them off in normal use: they cost nothing then.
