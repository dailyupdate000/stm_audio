English | [简体中文](CHANGELOG.zh-CN.md)

# Changelog

What changed, newest first. Details are in the linked docs; the commit
messages list every file.

## Unreleased (after 2.0)

Firmware version is still `2.0` (`FW_VERSION` in `board/board.h`). Nothing
below has run on hardware yet; all of it passes the PC tests (320) and the
compile check for both boards.

### New

* **Concept images.** Five AI-generated concept posters
  (`Audio_Buddy_JPEG_Concept_Images.zip`, images in `docs/images/concept/`)
  shown in a new README section, marked as concept art: some details differ
  from the real design → [README.md](README.md#concept-images)
* **Scope test points.** With `AB_TESTPOINTS=1`, TP1 is high while the codec's
  audio buffer is refilled and TP2 while the USB interrupt runs, so an
  oscilloscope shows the refill time, the margin before a click, and whether
  USB delays audio. PCB: TP1 = PB3 on J1 pin 6, TP2 = PE13; Discovery: PE13 /
  PE14 on header P1. Off by default (no code, pins untouched); about 350 bytes
  of flash when on. Compile check option `-Define`. Guide with scope settings
  and a timing picture → [testpoints.md](docs/testpoints.md)
* **Chinese documentation.** Every Markdown document now has a full Simplified
  Chinese version next to it (`NAME.zh-CN.md`, 22 files), with an
  English | 简体中文 switch on the first line. Links in the Chinese pages go to
  the Chinese pages, and every English anchor also works there.
  → [README.zh-CN.md](README.zh-CN.md)
  * Heading ids written as `{#id}` (not supported by GitHub) are now
    `<a id="id"></a>`, so links such as `user_manual.md#usb-drive` work on GitHub.
* **Chinese code comments.** Every comment in the firmware, tests and tools
  (115 files) is now in English followed by Simplified Chinese. Only comments
  changed: with the comments removed, the code is the same as before. The
  PowerShell scripts are saved as UTF-8 with BOM so Windows PowerShell 5.1
  reads them correctly. Keil shows the Chinese once its editor is set to
  UTF-8 → [keil_setup.md](docs/keil_setup.md#2-open-and-build). The scatter
  files (`keil/*.sct`) stay ASCII-only.
* **STM32 documents removed from the repository.** The six ST documents for
  the STM32 (RM0090, STM32F429VI and STM32F407VG datasheets, UM1472, MB997
  schematic, AN4879) are no longer stored in `docs/datasheets/`. Their links
  now go to st.com, the offline kit still downloads them, and their SHA-256
  values are in [datasheets/README.md](docs/datasheets/README.md#stm32-documents-not-in-the-repository).
* **USB drive.** Connected to a computer, the device shows the microSD card
  as a USB drive (mass storage; no driver needed). Playback stops and the
  position is saved while the computer has the card; eject (or unplug, or
  hold MENU) gives it back. Setting `usb_drive` (Settings → *USB drive*) turns
  it off for charge-only. → [user_manual.md](docs/user_manual.md#usb-drive),
  [architecture.md](docs/architecture.md#usb-drive)
  * firmware: `drv/usb_otg.c` (OTG_FS registers), `drv/usb_std.c`
    (descriptors, EP0), `drv/usb_msc.c` (Bulk-Only + SCSI); USB screen;
    console `status` has a `usb` line.
  * PCB: USB-C D+/D- through a USBLC6-2SC6 (U9) to PA12/PA11, VBUS sense
    divider R35/R36 to PA8; net class `USB`. Discovery: micro-USB CN5, VBUS
    on PA9, its VBUS switch held off (PC0 high).
  * tests: `tests/host/test_usb.c`, 67 checks (fake computer + RAM disk).
    The register driver is compile-checked only.
  * **[docs/usb_drive.md](docs/usb_drive.md)**: the whole feature, from the
    user's steps down to the OTG_FS registers (enumeration, FIFOs, BOT and
    the 13 cases, SCSI commands and sense codes, card hand-over, PCB and
    Discovery wiring, debugging). Every statement points to a section and
    page of a source document in `docs/datasheets/`. Five pictures
    (`docs/images/usb_*.svg`, drawn by `tools/docs/gen_pictures.py`): who does
    what, connection states, one SCSI command, card hand-over, PCB and
    Discovery wiring.
  * **Sources in the repository** (`docs/datasheets/`, now 23 files): USB 2.0
    specification, USB OTG & Embedded Host supplement, MSC Bulk-Only
    Transport 1.0, MSC overview 1.4, MSC UFI 1.0, Seagate SCSI commands
    manual, T10 ASC/ASCQ list, ST AN4879, USBLC6-2, STMPS2141, Discovery
    schematic MB997 E01. The offline kit downloads them too, plus the GCT
    USB4105 drawing, which may not be copied into the repository.
  * Checking against those sources changed one part: the VBUS sense divider
    R35/R36 is now **33k/82k** (ST AN4879 2.6.1) instead of 100k/100k. At the
    USB minimum of 4.40 V, 100k/100k gave PA8 only 2.2 V, below the STM32's
    tested input-high level of 2.31 V. With 33k/82k it gets 3.1 V.

* **USB keyboard and mouse.** A normal USB keyboard, mouse or the receiver
  of a wireless set, plugged in through an OTG adapter, controls the player:
  Space = PLAY (double = stop), arrows = PREV / NEXT and speed, `[ ]` speed,
  `- =` volume, Esc = MENU, mouse wheel = the knob, and more. Keys that stand
  for a device button use the same click / double / hold rules. Setting
  `usb_keys` (Settings → *USB keyboard*). Bluetooth keyboards cannot be
  supported: the FSC-BT1036C can only be a keyboard, not connect to one.
  → [user_manual.md](docs/user_manual.md#usb-keyboard),
  [architecture.md](docs/architecture.md#usb-keyboard)
  * firmware: `drv/usb_host.c` (OTG_FS host mode: port reset, speed,
    control and interrupt transfers, polled), `drv/usb_hid.c` (enumeration,
    boot keyboard, report-descriptor parser for mice, key repeat; no
    register access), `drv/usb_port.c` (port role, 5 V, TUSB320, over-current),
    `i2c_read_reg()`; console `status` has a `usbhost` line.
  * PCB **rev 0.2**: R6/R7 replaced by a TUSB320 dual-role CC controller
    (U10); TPS61023 5 V boost (U11, L1); STMPS2141 5 V switch with
    over-current flag (U12); charger disabled in host mode (Q2, Q3); PD1–PD7.
    Every pin's reset state keeps the rev 0.1 behaviour. New sheet 5
    `hardware/drawings/schematic_usb_host.svg`; BOM, netlist, pinout,
    placement and KiCad files updated. Discovery: no change (CN5, PA10 ID,
    PC0 5 V, PD5 fault).
  * tests: `tests/host/test_hid.c`, 74 checks (fake keyboard, mouse,
    wireless receiver, hub, USB drive, dead device). The register driver
    and the port logic are compile-checked only.
  * **[docs/usb_keyboard.md](docs/usb_keyboard.md)**: why not Bluetooth,
    hardware and safety rules, host driver and enumeration, report formats,
    key map, messages, 16 bench checks, troubleshooting, limits. Five
    pictures (`docs/images/usbkb_*.svg`).
  * **Sources in the repository** (`docs/datasheets/`, now 28 files): HID
    1.11, HID Usage Tables 1.5, TUSB320, TPS61023, 2N7002 (onsemi
    NDS7002A); also in the offline kit.

* **Altium Designer 15 package** (`hardware/altium/`, made by
  `hardware/tools/gen_altium.py` from the CSVs, beside the KiCad starter):
  Protel netlist (143 parts, 100 nets), board outline DXF with holes,
  antenna keep-out and placement guide, footprint list with how to make each
  in AD15, net classes, BOM, and a guide whose menu steps are taken from the
  AD15.1 help. Not yet tried in a real AD15.
  → [hardware/altium/README.md](hardware/altium/README.md)
  * `pin_map.csv`: pin names → pad numbers for the WM8960, AP7361C and
    TPD4E05U06, from their datasheets.
  * Found while doing it: the netlist connected a **non-existent WM8960
    pin HPVDD** to +3V3 (removed; C33 is now a second AVDD capacitor);
    sheet 2 now shows the WM8960 pin numbers; the boost nets VBOOST and
    BOOST_SW are now in the KiCad Power class like in the netlist.

* **Practice names the wrong words.** When the practised phrase is one
  subtitle line, the result screen shows the sentence with the wrong words
  in inverse video and the selected error underlined, and the alert on the
  phone/watch names them. Word times are exact with word-timed subtitles
  (enhanced LRC `<mm:ss.xx>`, WebVTT `<hh:mm:ss.mmm>`), estimated otherwise
  (`est` on screen). → [practice_features.md](docs/practice_features.md#which-word-was-wrong)
* **`tools/subtitles/words_to_lrc.py`**: WhisperX or aeneas output →
  word-timed LRC.
* **SD card swap while switched on** (needs the socket's card-detect switch).
  → [user_manual.md](docs/user_manual.md#9-sd-card-layout)
* **`SD_HAS_DETECT`** board option: the Discovery prototype now works with
  microSD breakouts that have no card-detect pin (default there).
* Console: `timer alarm hh:mm`.

### Changed

* **Drivers now use the STM32Cube HAL** (design decision D6 replaced) →
  [design_decisions.md](docs/design_decisions.md), [architecture.md](docs/architecture.md).
  * HAL v1.8.6 (ST's stm32f4xx-hal-driver, BSD-3-Clause, the set STM32CubeF4
    v1.29.0 pairs with the CMSIS device headers v2.6.12) vendored unchanged in
    `firmware/stm32/third_party/stm32f4xx_hal_driver/`; configuration in
    `board/stm32f4xx_hal_conf.h`; `USE_HAL_DRIVER` in Keil and the compile check.
  * Every driver keeps its API: clock, SysTick, GPIO (sys/gpio.c removed, pins
    via `AB_GPIO_PORT` / `AB_GPIO_MASK` in board.h), I2S + DMA, I2C, SPI (SD),
    ADC, timers, RTC, both UARTs (+ Bluetooth RX DMA), USB device (HAL_PCD) and
    host (HAL_HCD, now interrupt-driven). 361 HAL calls; direct register access
    is left only where the HAL has no equivalent (fault registers, FPU enable,
    DWT, a few USB core steps), each with a comment.
  * Behaviour differences, all in the docs: audio refill now runs in the RX DMA
    interrupt (priorities 1/2 swapped), a stuck I2C bus takes up to 25 ms to
    report, SD sector reads ~330 µs instead of ~250 µs (estimate), the BT RX DMA
    has its own interrupt (priority 5), USB host FIFO split 128/96/64 words.
  * Memory: +31 KB flash; on the STM32F407 board 1436 bytes of SRAM stay free
    (the console `config` command now prints line by line instead of using an
    1800-byte buffer); the USB device/host handles share 1256 bytes of CCM.
  * Compile check: also compiles the HAL and links everything for each board
    (`tests/target/link_check.py`: duplicate / missing symbols, flash / SRAM /
    CCM sizes); new `-Only` / `-Out`; warnings captured reliably →
    [testing.md](docs/testing.md).
  * Keil: new "hal" group; the repository's CMSIS headers come first in the
    include path (the pack has older ones) → [keil_setup.md](docs/keil_setup.md).
* **PCB rev 0.3: MCU STM32F429VIT6** instead of the STM32F407VGT6 (2 MB
  flash instead of 1 MB, 192 KB SRAM instead of 128 KB; the SRAM headroom
  goes from ~1.5 KB to ~65 KB). Same LQFP-100 footprint, pins and nets:
  every pin, alternate function, VCAP capacitor and the 5 V tolerant PA8
  were checked against the new `docs/datasheets/STM32F429VI_datasheet.pdf`
  (DS9405 rev 14). The Discovery prototype keeps its STM32F407.
  → [hardware/README.md](hardware/README.md#revision-03-stm32f429vit6-instead-of-stm32f407vgt6),
  [architecture.md](docs/architecture.md#two-chips), design decision D12
  * firmware: one source for both chips. `board.h` checks that the device
    define matches the board and sets `MCU_NAME` (shown in the start-up
    banner); `clock.c` keeps the F429's PLLI2SQ field valid. Still 168 MHz
    (USB needs exactly 48 MHz).
  * Keil: target AudioBuddy_PCB = STM32F429VITx (2 MB algorithm,
    `AudioBuddy_F429.sct`), Discovery = STM32F407VGTx
    (`AudioBuddy_F407.sct`, renamed from `AudioBuddy.sct`). Device strings
    from the 2.17.1 pack's `.pdsc`.
  * Keil: the stack size no longer has to be set by hand. Both startup
    files (`keil/RTE/Device/<device>/`, pack 2.17.1 copies) are committed
    with Stack_Size = 0x6000 and listed in the project's RTE section; the
    compile check fails if either goes back to another value.
  * Stack check at link time: the stack has its own CCM region `RW_STACK` in
    both scatter files, and `ScatterAssert(ImageLength(RW_STACK) >= 0x6000)`
    makes the Keil link fail if a startup file ever comes back with a
    smaller stack (a second assert keeps data + stack inside the 64 KB CCM).
    New `sys/stackcheck.c` prints the linked stack size at boot.
  * CMSIS: ST's `stm32f429xx.h` added, the same v2.6.12 release as the
    vendored `stm32f407xx.h`.
  * compile check: the PCB build uses `-DSTM32F429xx`.
  * drawings, KiCad, Altium netlist and BOM: U1 = STM32F429VIT6, rev 0.3.
* SD card: seeing the slot empty now always forces a full re-initialisation
  of the next card (`sd_present()`); before, a swapped card was only
  re-initialised after a failed read and a mount retry.

* **PCB: 2 layers instead of 4** (same outline and placement). Top copper =
  UI parts + GND plane, bottom = parts and all tracks.
  → [hardware/README.md](hardware/README.md), [design_decisions.md D9](docs/design_decisions.md)
* One pass rule everywhere: score ≥ pass score **and** no wrong parts. The
  review list (Leitner boxes) now agrees with the practice screen.
* Settings are written to the card only when audio is not playing; the
  position is saved whenever playback stops. A reset during playback
  resumes at the last pause. → [user_manual.md](docs/user_manual.md)
* Double-click and long-press times apply at once (no restart).
* Menus: a double press of UP/DOWN moves 2 rows, a triple press 3.
* Voice memos are named `MMDD_hhmmss.WAV` (seconds added).
* `mic_gain_db` snaps to the codec's steps 0 / 13 / 20 / 29 dB.
* Speaker amplifier gain 1.0× (was 1.52×, which clipped on a 3.3–4.2 V battery).
* `FF_USE_FASTSEEK` off (it was on but never used).
* Code: rich comments and `HINT:` notes in every firmware source file.
* All 12 datasheet PDFs are in the repository (`docs/datasheets/`, original
  files with sources and checksums), so a fresh clone works offline.
  → [offline_setup.md](docs/offline_setup.md)

### Fixed

* Keil: the SVD (System Viewer) file name was `STM32F40x.svd`, which the
  2.17.1 pack does not have; it is now `STM32F407.svd` / `STM32F429.svd`.
* Citations: RM0090's PLLI2S audio table is Table 128 (p. 904), not 126;
  the flash wait-state tables are 11 (F407) and 12 (F429), not 10. The
  scatter file's memory budget comment was out of date (117 KB → 126.5 KB).
* Pause and stop-at now fade out audibly (the fade was cut off), and resume
  starts without stale audio.
* Underrun counter no longer counts the refill after a seek.
* Mic boost was lost when switching between headset and on-board mic.
* Auto power-off could trigger right after a button press.
* "Practise the last subtitle line" measured 3 s from the line's start, not its end.
* Alarm time changes were ignored while the daily alarm was running.
* Malformed WAV files: no endless loop on a corrupt chunk size; size 0 /
  0xFFFFFFFF / too large means "to the end of the file".
* MP3: a block of junk no longer ends the track.
* Recorder: file closed and header written after an SD write error;
  voice memo reports "Cannot create file".
* SD: re-initialised after a card swap or a failed access; a card whose size
  cannot be read is rejected; card-detect pull-up set before first use.
* RTC: waits for the calendar registers to sync after reset, init and wake-up;
  default date 2026-01-01 is a Thursday.
* Melody score: the wrong-ending penalty was partly lost above 100.
* "Listen to yourself" could cut off the end of a wrong part.
* Console: negative `seek` / `range` values, `timer` minutes range.
* Debug: assert and log messages can no longer read past their buffer.

## 2.0

Bluetooth-only design: the ESP32 (Wi-Fi + Bluetooth) was replaced by the
Feasycom FSC-BT1036C (Bluetooth 5.2, no Wi-Fi), driven over UART with AT
commands; phone/watch remote protocol v3 over BLE.
→ [bt_module.md](docs/bt_module.md), [design_decisions.md D1–D3](docs/design_decisions.md)

## 1.1

Subtitles, gap mode, A-B and subtitle-line practice, melody (intonation)
check, review list, detailed results on the phone.
→ [practice_features.md](docs/practice_features.md)

## 1.0

Player (MP3/WAV, speed without pitch change), shadowing practice with
comparison, buttons and headset keys, vibration timer, Keil project, PC tests.
