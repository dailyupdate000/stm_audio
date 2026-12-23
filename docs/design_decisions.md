English | [简体中文](design_decisions.zh-CN.md)

# Design decisions

This file records **why** the system is built the way it is. Read it before
changing the architecture. Each item says what was decided and why.

## D1. The STM32F4 has no radio: a Bluetooth-only module, no Wi-Fi

The STM32F4 (F429 on the PCB, F407 on the Discovery board) has no Bluetooth hardware. Audio to a headset needs **Bluetooth
Classic** (A2DP for music, HFP for the microphone). BLE alone cannot do it on
today's headsets: LE Audio support is still rare.

**Requirement (since 2.0): the module must not have Wi-Fi.** Firmware 1.x
used an ESP32-WROOM-32E, which has Wi-Fi + Bluetooth.

Options considered:

| Option | Pros | Cons |
|---|---|---|
| **Feasycom FSC-BT1036C (chosen, 2.0)** | Bluetooth 5.2 only, no Wi-Fi. A2DP **source**, HFP **audio gateway**, AVRCP target and a BLE transparent service, all in the stock firmware. I2S slave. Controlled by AT commands, so **no second firmware** and everything is built in Keil. About 6 mA. 13 × 26.9 mm | Closed firmware. Some behaviour is not documented (headset key events in source mode, I2S source selection): see [bt_module.md](bt_module.md) section 7. Single source (Feasycom) |
| Infineon CYBT-423060-02 (CYW20721) | BT 5.0 dual mode, no Wi-Fi, good RF, FCC/CE | No ready A2DP-source + HFP-AG application. We would have to write and maintain a second firmware in ModusToolbox (the same drawback as the ESP32) |
| Microchip BM83 / IS2083 | Well documented | Made for *speakers and headphones* (A2DP sink, HFP hands-free): it cannot be the side that *sends* audio to a headset |
| Qualcomm QCC30xx | Best audio | ADK under NDA, expensive, needs its own firmware |
| ESP32-WROOM-32E (1.x) | Open SDK, flexible | **Has Wi-Fi** (the reason for the change). Needs a second ESP-IDF firmware and toolchain. ~250 mA |

So: **all application logic runs on the STM32 (Keil)**, and the FSC-BT1036C
is a "Bluetooth modem" controlled by AT commands over UART, with audio over
I2S. The undocumented points are listed in bt_module.md section 7. Check
them on an evaluation board before ordering PCBs.

## D2. A Bluetooth headset microphone means HFP, which is voice quality

A2DP carries audio one way only, to the headset. A headset's microphone is
available **only** through HFP (SCO/eSCO link), at 16 kHz (mSBC) or 8 kHz (CVSD).
While the mic is open, playback also goes through the same narrowband link.
Every phone works this way when you take a call while playing music.

So the device has two Bluetooth modes:
* **A2DP (music mode)**: stereo playback (48 kHz into the module, SBC to the
  headset), no headset mic. `AT+AUDROUTE=1`.
* **HFP (practice mode)**: mono voice playback and mic, used for shadowing
  practice. `AT+AUDROUTE=2`. The firmware switches mode automatically when
  practice starts, and the user can force a mode (BT button double-click).

The module's I2S stays at **48 kHz** in both modes (`AT+I2SCFG=3`,
`AT+HFPSR=48000`), because changing its format needs a module restart, which
drops the headset. The practice pipeline works at 16 kHz, so the STM32
converts ×3 in the I2S interrupts (`audio/rate3.c`, 48-tap FIR).

With a **wired headset** (3.5 mm TRRS), the WM8960 codec gives full quality in
both directions at the same time.

## D3. "Double click = stop" follows how headsets actually send buttons

* A Bluetooth headset sends AVRCP pass-through keys (PLAY / PAUSE / NEXT...)
  in A2DP mode, and HFP commands (answer, hang up, redial) in HFP mode.
* The FSC-BT1036C does not report these keys as events when it is the
  *source*. It reports what they cause: the stream pauses or resumes
  (`+PLAYSTAT`, `+A2DPSTAT`), or the voice link closes (`+HFPAUDIO=0`).
  The driver turns every such change that the STM32 did not ask for into a
  key press ([bt_module.md](bt_module.md) section 6).
* The firmware treats **two key presses within the double-click time + 0.25 s**
  as a double click = stop. The extra 0.25 s covers the radio delay.
* Headsets that turn a double press into NEXT themselves cannot be detected
  this way, because no stream change follows. Verify with your headset; the
  device buttons always work.
* A wired 4-pole headset button shorts the mic line. The STM32 reads it with
  the ADC on `HS_BTN_SENSE` and runs it through the same click detector.
* The device's own buttons use the same detector: single, double, long.

One click detector (`app/click.c`) feeds all inputs, so the behaviour is the
same everywhere.

## D4. Speed change without pitch change: WSOLA

Waveform-Similarity Overlap-Add (WSOLA) runs in the time domain, needs no FFT,
uses about 15 % of the CPU at 44.1 kHz stereo on a 168 MHz Cortex-M4F, and
sounds clean on speech, which is the main use case (language and lecture
practice). Range is 0.50x–2.00x in 0.05 steps. The speed can change while
audio is playing: the new speed applies to the next 20 ms frame, with no
click.

A phase vocoder sounds better on polyphonic music but needs about 4x the CPU
and RAM. The interface (`timestretch.h`) allows swapping it in later.

## D5. Comparing the user's speech with the original: features + banded DTW

1. Voice activity detection trims the silence at both ends.
2. Log-mel features (20 bands, 25 ms window, 20 ms hop, mean-normalised).
   These do not depend on pitch, so a user's voice can be compared with a
   different speaker's.
3. The global speed ratio is the trimmed user length divided by the trimmed
   reference length.
4. **Dynamic Time Warping** runs inside a band around the speed-corrected
   diagonal. This handles both overall and local speed differences. Memory:
   2 bits per cell in a 16 KB workspace that is borrowed from the
   time-stretch buffer while playback is paused (no SRAM of its own). The
   band is n/6 (0.3–2.4 s); for the longest phrase (12 s) it shrinks to fit,
   to about ±1.1 s.
5. The cost along the path is mapped back to **reference time**. Runs above an
   adaptive threshold become "incorrect segments". Long horizontal or vertical
   runs in the path mean "missing" or "extra" speech.
6. The result is a score from 0 to 100 and up to 8 segments (start/end in ms,
   type). It is shown on the OLED timeline, sent to the smartwatch, and the
   user can replay each wrong segment (`RC_REPLAY_ERROR`).

This works without any language model, so it runs offline on the MCU and
works in any language. It finds "this part sounds different" (wrong word,
mispronunciation, skipped or extra word). It does not recognise words.

## D6. Drivers on the STM32Cube HAL

*Decision:* the drivers in `drv/` and `sys/` use ST's **STM32Cube HAL**
(stm32f4xx-hal-driver **v1.8.6**). They were first written register-level
against CMSIS and later converted on request. Every
driver kept its public API. Only the HAL
driver component is vendored, unchanged, in
`firmware/stm32/third_party/stm32f4xx_hal_driver/` (about 3.8 MB, BSD-3-Clause,
from github.com/STMicroelectronics/stm32f4xx-hal-driver tag v1.8.6). It is the
version that STM32CubeF4 v1.29.0 pairs with the CMSIS device headers v2.6.12
already in `third_party/cmsis` (ST wants CMSIS core, device and HAL as a
matching set). No code generator (CubeMX) is used: the configuration is the
hand-written `firmware/stm32/src/board/stm32f4xx_hal_conf.h`.

*Why:*
* The HAL is maintained and tested by ST, and widely known: a reader who has
  used any STM32 project recognises `HAL_I2C_Mem_Write()` faster than a
  sequence of register writes.
* Code is easier to move to another STM32 family.
* The old reason against it ("no 150 MB Cube package to download") no longer
  applies: only the 3.8 MB driver folder is in the repository, so the
  project still builds offline.

*Price:*
* About **+31 KB flash** and about **2.6 KB RAM** for the HAL handles
  (sizes: [testing.md, compile check](testing.md#2-arm-compile-check-teststarget)).
  The Discovery board (F407) has only about 1.4 KB of SRAM left; to make room,
  the console `config` command now prints line by line from a 160-byte stack
  buffer instead of a static 1800-byte buffer.
* A few behaviour differences:
  * `clock_set_audio_rate()` returns -1 if the audio PLL does not lock within
    the HAL's 2 ms timeout (before: it waited forever).
  * I2C: a stuck bus takes up to 25 ms (the HAL's fixed busy-flag wait) to
    return -1, before about 2 ms.
  * SD card: one HAL call per 512-byte block; estimated (not measured)
    ~330 µs per sector read instead of ~250 µs, still far below the 2.9 ms
    that one sector of 44.1 kHz stereo lasts. SPI calls now have timeouts.
  * I2S full duplex: the HAL reports half/full only from the RX DMA stream, so
    the TX refill moved into the RX callback and the priorities were swapped
    (RX streams 1, TX streams 2).
  * USB host mode is now interrupt-driven (OTG interrupt at priority 6),
    because HAL_HCD works only through its interrupt handler; before, it was
    polled with the interrupt off ([usb_keyboard.md](usb_keyboard.md)).
  * Bluetooth UART: the HAL stops the RX DMA after a receive error; the driver
    restarts it from `bt_poll()`. On the Discovery board (no RTS/CTS) bytes
    the module sends in that short gap can be lost.
* Registers are still written directly where the HAL has no function, or
  only a blocking one, each with a comment why: SCB fault registers
  (`main.c`), FPU enable `SCB->CPACR` (`clock.c`), the DWT cycle counter
  (`systime.c`, `debug.c`), one RCC BDCR bit read (`rtc.c`), a few OTG core
  steps (`usb_otg.c`, `usb_host.c`: forcing the mode without a 25 ms busy
  wait, the non-blocking port reset, channel kill), a safety net for the I2S
  prescaler (`i2s_audio.c`) and one stale-byte read of I2C DR (`i2c.c`).
* Not tested on hardware yet, like the register-level version. See the
  bring-up checklist in [testing.md](testing.md).

## D7. SD card over SPI, not SDIO

SPI mode at 21 MHz gives about 2 MB/s, more than 10x what 44.1 kHz stereo WAV
needs (176 KB/s). The driver is about 300 lines instead of more than 1500.

## D8. Vibration

A coin ERM motor on the board, driven by a MOSFET with PWM: strength and
patterns are set in software. Timers run from the RTC (LSE crystal), so they
stay accurate in STOP mode. Every alert is also sent to the smartwatch over
BLE, so a watch app can vibrate on the wrist.

## D9. A 2-layer PCB

*Decision:* 2 copper layers (was 4). Top copper = user-interface parts + one
unbroken GND plane; bottom copper = all electronics, all signal and power
tracks, GND fill stitched to the top plane.

*Why:* the parts were already split by side (UI on top, electronics below),
so the top copper is almost free to be a ground plane, which is what the
4-layer board mainly bought. The FSC-BT1036C draws about 6 mA instead of the
ESP32's 250 mA, so radio bursts disturb the audio much less than in v1.
2-layer boards are cheaper and every maker builds them.

*Price:* the ground is 1.5 mm away instead of 0.1 mm, there is no power
plane, and the LQFP100 is harder to route. The counter-measures are in
`hardware/README.md` ("Why 2 layers work here, and the price"). If a
prototype hums, the same placement goes to 4 layers without schematic changes.

## D10. Naming the wrong words from the subtitles, not by speech recognition

*Decision:* the comparison stays sound-to-sound (D5). To name words, the
wrong time ranges are mapped onto the words of the subtitle line: exact when
the file has word time tags, estimated by word length otherwise.

*Why:* speech recognition needs a model of tens to hundreds of MB and a
language choice; the STM32F429 has 256 KB of RAM (the F407 192 KB). Subtitles already carry
the text, forced-alignment tools on a PC give exact word times for free, and
the mapping costs 0.4 KB of RAM and no measurable CPU. It also keeps the
device language-neutral.

*Price:* words are named only for phrases that are one subtitle line, and
the device says which word sounded different, not which sound in it. A phone
app could add recognition later; the result message already carries the
segment times it would need.

## D11. USB drive with the STM32's own USB, card handed over as a whole

*Decision:* the USB-C data lines go to the STM32's own full-speed USB
(OTG_FS). The device is a standard USB mass-storage device (Bulk-Only
Transport + SCSI), on the HAL's PCD driver like the other drivers (D6). While a
computer uses the card, the device's own file system is unmounted.

*Why:* mass storage needs no driver or app on Windows, macOS or Linux, and
works offline. The STM32 (F429 or F407) already has the USB peripheral and the 48 MHz
clock, so the hardware cost is one ESD chip and two resistors. Handing the
whole card over is the only safe way: two FAT drivers writing one card would
corrupt it. MTP would allow sharing, but needs a much larger stack. Bluetooth
file transfer would be 20-50 times slower.

*Price:* no playback while the computer has the card (volume, speed and
timers still work); ~12 KB flash and 2.3 KB SRAM (measured with the earlier
register-level driver; the HAL adds to it, D6); full speed over SPI gives
roughly 0.5-0.9 MB/s, slower than a card reader (estimate, not yet measured).

## D12. STM32F429VIT6 on the PCB, STM32F407 kept for the Discovery prototype

*Decision:* PCB rev 0.3 uses the **STM32F429VIT6** instead of the
STM32F407VGT6. The Discovery prototype stays on the STM32F407G-DISC1. One
firmware source builds for both; the Keil target picks the chip.

*Why:* the F429 is pin-for-pin the same part in LQFP-100 for everything this
board uses (pins, alternate functions, VCAP capacitors, 5 V tolerant PA8,
all checked in DS9405), and shares the reference manual RM0090. It doubles
the flash (2 MB) and adds 64 KB of SRAM. The rev 0.2 build had only about
1.5 KB of SRAM left, so this is the room for the next features. The board
layout does not change.

*Price:* a dearer part, and two Keil targets with different devices and
scatter files. The clock stays at 168 MHz, not the F429's 180 MHz, because
USB needs exactly 48 MHz from the same PLL. The STM32F429I-DISC1 board was
not chosen for the prototype: its LCD and SDRAM use many of our pins and its
USB socket is on OTG_HS, which would mean a second pin map and USB driver.
A feature that must run on the Discovery prototype still has to fit in the
F407's 128 KB SRAM. Details: [architecture.md, section 6a](architecture.md#two-chips).
