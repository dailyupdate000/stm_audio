English | [简体中文](README.zh-CN.md)

# Audio Buddy

A pocket audio player and speech-practice trainer built on the STM32F4: an
**STM32F429VIT6** on the PCB (rev 0.3), or the STM32F407 of a Discovery board
for a prototype. One firmware source builds for both.
Its Bluetooth radio is the **Feasycom FSC-BT1036C**, a Bluetooth-only module
with **no Wi-Fi** (since firmware 2.0; versions 1.x used an ESP32). All
firmware is one Keil project: the module needs no firmware of its own.

* Plays **MP3 and WAV** from a microSD card to a **Bluetooth headset**, to
  wired headphones or headsets, or to the speaker.
* **Speed 0.5×–2.0× without pitch change**, adjustable with a knob while it plays.
* **Shadowing practice:** listen to a phrase and repeat it. The device
  records you through the headset microphone (Bluetooth or wired), compares
  your attempt with the original, and shows **which parts were wrong**,
  missing or extra. It works even when you speak at a different speed.
  With subtitles it marks **the wrong words in the sentence** (exact with
  word-timed subtitles, estimated otherwise).
* Controls: buttons and a knob, headset buttons (**double click = stop**, as
  on phones), and a **smartwatch or phone** over BLE.
* **Vibration timer**: interval, countdown, pomodoro and daily alarm. It also
  runs while the device is off.
* **Learning tools** (v1.1): subtitles (.srt/.vtt/.lrc) on the display,
  **gap mode** (pause after each phrase to repeat it), practice on an A-B range
  or a subtitle line, a **melody (intonation) check** with a question /
  statement ending test, a **review list** of weak phrases (spaced
  repetition), and the **full result on the phone**.
* **USB drive**: connect it to a computer with a USB cable and the microSD
  card appears as a drive: copy audio and subtitles without taking the card
  out ([user manual](docs/user_manual.md#usb-drive); how it works, down to the
  registers, with the USB and SCSI standards in the repository:
  [docs/usb_drive.md](docs/usb_drive.md)).
* **USB keyboard and mouse**: a normal USB keyboard, mouse or wireless
  receiver on an OTG adapter controls the player (Space = play / pause,
  double = stop; arrows, `[ ]` speed, mouse wheel = knob). The STM32 runs as
  a USB host; PCB rev 0.2 adds a USB-C dual-role controller and a 5 V boost
  ([user manual](docs/user_manual.md#usb-keyboard); driver, hardware and
  standards: [docs/usb_keyboard.md](docs/usb_keyboard.md)).
* A-B repeat, bookmarks, phrase-by-phrase skipping, voice memos, resume,
  statistics, button lock and auto-off.

![product concept](hardware/drawings/product_concept.svg)

| Subtitles | Melody check | Review list |
|---|---|---|
| ![](docs/images/screen_player_subtitles.svg) | ![](docs/images/screen_melody.svg) | ![](docs/images/screen_review.svg) |

## Concept images

AI-generated concept posters of the product (from
[`Audio_Buddy_JPEG_Concept_Images.zip`](Audio_Buddy_JPEG_Concept_Images.zip),
images unchanged in [`docs/images/concept/`](docs/images/concept/)). They show
the idea: look, use, features. **They are not engineering data**: the PCB views
and schematics in them are illustrations, and several details differ from the
real design in [`hardware/`](hardware/README.md), for example a 4-layer board
(real: 2 layers), 180 MHz / 256 KB SRAM (real: 168 MHz, 192 KB SRAM + 64 KB
CCM), a 2.4" LCD (real: 1.3" OLED) and other charger chips (real: MCP73831).

![Concept: Audio Buddy with headphones and smartwatch, exploded view, features](docs/images/concept/concept_1_product_showcase.jpg)

| | |
|---|---|
| ![Concept: design overview](docs/images/concept/concept_2_design_overview.jpg) | ![Concept: power and battery](docs/images/concept/concept_3_power_and_battery.jpg) |
| Design overview: views, dimensions, block diagram | Power and battery architecture |
| ![Concept: replaceable battery version](docs/images/concept/concept_4_replaceable_battery.jpg) | ![Concept: PCB reference visual](docs/images/concept/concept_5_pcb_reference.jpg) |
| Replaceable 18650 / 21700 battery version | PCB reference visual (marked "not fabrication data") |

## Repository map

| Path | Contents |
|---|---|
| `firmware/stm32/` | STM32F429 / STM32F407 firmware (C, on the STM32Cube HAL v1.8.6), with FatFs, minimp3, CMSIS headers and the HAL driver vendored |
| `keil/` | Keil µVision project (`AudioBuddy.uvprojx`, targets *AudioBuddy_PCB* = STM32F429VIT6 and *Discovery* = STM32F407VGT6) and one scatter file per chip |
| `shared/` | `remote_protocol.h`: the phone / watch messages (BLE), for app makers too |
| `hardware/` | pin map, BOM, netlist, KiCad project, schematic/PCB/enclosure drawings, prototype guide |
| `docs/` | all documentation (see below), and `docs/datasheets/` with the datasheets of every part |
| `tests/host/` | PC unit tests of the algorithms, the remote protocol and the Bluetooth module driver (fake module) |
| `tests/target/` | ARM compile and link check without Keil |
| `tools/abtool/` | PC tool: decode, time-stretch, phrase detection, comparison on real files |
| `tools/ble_remote/` | Web Bluetooth remote (one HTML file) for phone or PC |
| `tools/keil/` | generator for the Keil project |
| `tools/offline/` | downloads everything for offline work into `offline_kit/` |
| `tools/subtitles/` | `words_to_lrc.py`: word-timed LRC from WhisperX / aeneas output, so practice can name the wrong words |

## Documentation

| Read this | When you want to |
|---|---|
| [CHANGELOG.md](CHANGELOG.md) | what changed in each version, and since the last one |
| [docs/user_manual.md](docs/user_manual.md) | use the device: buttons, practice, settings, `config.ini` |
| [docs/keil_setup.md](docs/keil_setup.md) | build and flash with Keil (stack size already set in the committed startup files) |
| [docs/offline_setup.md](docs/offline_setup.md) | prepare a PC with no internet (checked on a clean setup, see its section 7) |
| [docs/architecture.md](docs/architecture.md) | understand the firmware structure, timing and memory |
| [docs/usb_drive.md](docs/usb_drive.md) | the USB drive: STM32 OTG_FS registers, enumeration, Bulk-Only / SCSI, card hand-over, PCB and Discovery wiring, debugging; page references into the standards in `docs/datasheets/` |
| [hardware/altium/README.md](hardware/altium/README.md) | lay out the PCB in **Altium Designer 15**: netlist import, board outline, footprints, net classes and rules |
| [docs/usb_keyboard.md](docs/usb_keyboard.md) | USB keyboard / mouse: why not Bluetooth, the rev 0.2 USB-C host hardware and its safety rules, the OTG_FS host driver, enumeration, HID reports, key map, bench checks; page references into the standards in `docs/datasheets/` |
| [docs/practice_features.md](docs/practice_features.md) | the learning features (subtitles, gap mode, melody, review, phone results), with pictures |
| [docs/algorithms.md](docs/algorithms.md) | understand time-stretching, the comparison, pitch, intonation, subtitles and review scheduling |
| [docs/testing.md](docs/testing.md) | run the tests; hardware bring-up checklist |
| [docs/testpoints.md](docs/testpoints.md) | oscilloscope test points TP1 / TP2: audio refill time and margin, USB interrupt, pins and scope settings |
| [docs/troubleshooting.md](docs/troubleshooting.md) | fix a problem |
| [docs/bt_module.md](docs/bt_module.md) | the Bluetooth module: wiring, AT commands, headset keys, **what to verify on the first board**, bring-up |
| [docs/ble_gatt.md](docs/ble_gatt.md) | write a smartwatch or phone app |
| [docs/datasheets/README.md](docs/datasheets/README.md) | the datasheets used, offline |
| [docs/design_decisions.md](docs/design_decisions.md) | know why the design is as it is |
| [docs/roadmap.md](docs/roadmap.md) | pick the next feature |
| [hardware/README.md](hardware/README.md) | build the PCB, or the prototype on an STM32F407G-DISC1 |
| [CONTRIBUTING.md](CONTRIBUTING.md) | code style, git workflow |

## Quick start for developers

```powershell
# 1. PC tests (any C compiler; or: pip install ziglang)
powershell -ExecutionPolicy Bypass -File tests\host\build.ps1
# 2. Firmware compile check, no Keil needed
powershell -ExecutionPolicy Bypass -File tests\target\compile_check.ps1
# 3. Keil: open keil\AudioBuddy.uvprojx, pick the target, F7 (docs/keil_setup.md)
# 4. Bluetooth module: nothing to build; the STM32 configures it (docs/bt_module.md)
```

No custom PCB yet? Build the **Discovery prototype**: an STM32F407G-DISC1,
an FSC-BT1036C on an evaluation or breakout board, a WM8960 audio module, an SSD1306 OLED, a microSD
breakout, six buttons, a rotary encoder and a vibration motor. The wiring is
in `hardware/README.md`. Select the *Discovery* target in Keil.

## Status

| Part | State |
|---|---|
| STM32 firmware | v2.0 complete; compiles without warnings for Cortex-M4F (both boards); algorithms, remote protocol and Bluetooth driver unit-tested on a PC (320/320, including the USB drive protocol and the USB keyboard / mouse layer). **Not yet built in Keil or run on hardware.** |
| Bluetooth module (FSC-BT1036C) | driver written from Feasycom's AT manual 6.2 and tested against a simulated module. **Not yet tried on a real module.** Seven points the documentation does not promise (e.g. headset key events, the I2S audio paths) must be checked first: [bt_module.md](docs/bt_module.md#7-not-promised-by-the-documentation-check-on-the-first-board) |
| Comparison and melody check | tuned and tested on **synthetic speech**; need tuning with real voices ([algorithms.md](docs/algorithms.md#49-parameters-cmp_default_config-in-comparec)) |
| Pictures | `docs/images/` is generated by `python tools/docs/gen_pictures.py` (the OLED pictures use the firmware's own font) |
| Hardware | schematic-level design, BOM, netlist, KiCad project skeleton, drawings; **PCB layout and routing still to do**; part numbers marked "verify" |

The [testing checklist](docs/testing.md#3-on-hardware-bring-up-checklist) is
the path from here to a working device.

## Licenses

Project code: MIT, see `LICENSE`. Third-party code keeps its own license: FatFs (FatFs
license, BSD-style), minimp3 (CC0), CMSIS (Apache-2.0), STM32F4 HAL driver (BSD-3-Clause); the license files are
in the folders under `firmware/stm32/third_party/`.
The datasheet PDFs in `docs/datasheets/` are the manufacturers' original,
unmodified documents, included for offline work; their copyright stays with
the manufacturers and they are not covered by the MIT license
(`docs/datasheets/README.md` lists the sources and checksums).
