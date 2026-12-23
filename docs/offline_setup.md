English | [简体中文](offline_setup.zh-CN.md)

# Working offline

Everything in this repository builds and tests with no internet connection
once the tools are installed. Source code, libraries (FatFs, minimp3, CMSIS
headers, the STM32Cube HAL), the FatFs manual, all design notes and all generators are already in
the repository, including the **datasheets of every part** (`docs/datasheets/`).
Only the **tools** have to be downloaded once, while online; the offline kit
below fetches them (and, optionally, the datasheets again from the makers). This procedure was last checked on 2026-12-21, see
[section 7](#7-verified).

## 1. What is already in the repository

| Item | Where | License |
|---|---|---|
| FatFs R0.15a + its HTML manual | `firmware/stm32/third_party/fatfs`, `docs/vendor/fatfs/00index_e.html` | FatFs (BSD-style) |
| minimp3 | `firmware/stm32/third_party/minimp3` | CC0 |
| CMSIS-Core + STM32F4 device headers v2.6.12 (used by the compile check and, listed first in the include paths, by Keil too: [keil_setup.md](keil_setup.md#2-open-and-build) step 6) | `firmware/stm32/third_party/cmsis` | Apache-2.0 |
| STM32Cube HAL driver v1.8.6 (ST stm32f4xx-hal-driver, tag v1.8.6, commit 6ef30cf; unchanged, the set of STM32CubeF4 v1.29.0), with ST's release notes | `firmware/stm32/third_party/stm32f4xx_hal_driver` (`LICENSE.md`, `Release_Notes.html`) | BSD-3-Clause |
| Phone / watch message protocol | `shared/remote_protocol.h` | project |
| Datasheets of every part and the USB standards (23 files in the repository, plus 6 ST documents for the STM32 that the offline kit downloads: Bluetooth module + AT commands + application guide, MCU, reference manual, codec, ..., USB 2.0, USB mass storage BOT and UFI, SCSI commands and the T10 sense code list, AN4879, USBLC6-2, Discovery schematic; for the USB keyboard: HID 1.11, HID usage tables, TUSB320, TPS61023, 2N7002), with sources and SHA-256 checksums | `docs/datasheets/` (see its README) | manufacturers' |
| Converter for word-timed subtitles | `tools/subtitles/words_to_lrc.py` (standard Python) | project |
| Pin map, BOM, netlist, drawings, KiCad files | `hardware/` | project |
| BLE GATT description, design decisions, algorithms | `docs/` | project |
| Web Bluetooth remote (one HTML file, no CDN) | `tools/ble_remote/index.html` | project |

## 2. Make an offline kit (once, while online)

```powershell
powershell -ExecutionPolicy Bypass -File tools\offline\fetch_offline_kit.ps1
```

This creates `offline_kit\`, which git ignores. Copy it to a USB stick or a
network share:

| Folder | Contents | Size |
|---|---|---|
| `packs\` | `ARM.CMSIS.5.9.0.pack`, `Keil.STM32F4xx_DFP.2.17.1.pack` | 34 MB + 290 MB |
| `python\` | `ziglang` and `numpy` wheels for your Python version | ~60 MB |
| `datasheets\` | RM0090 reference manual, STM32F429 and STM32F407 datasheets, Discovery manual UM1472, FSC-BT1036 datasheet + AT command set, WM8960, SSD1306, MCP73831, AP7361C, TPD4E05U06, AO3400A, and the USB drive sources (USBLC6-2, STMPS2141, Discovery schematic MB997, AN4879, MSC BOT 1.0, MSC overview 1.4, MSC UFI 1.0, Seagate SCSI manual, T10 ASC/ASCQ list, the USB 2.0 zip that holds the USB 2.0 and OTG specifications, the GCT USB4105 drawing), and the USB keyboard sources (HID 1.11, HID Usage Tables 1.5, TUSB320, TPS61023, 2N7002): a fresh copy of 26 of the 29 files in `docs/datasheets/`, byte-identical to them, plus the zip and the GCT drawing (`-SkipDocs` skips this) | ~75 MB |
| `SHA256SUMS.txt` | checksums of all of the above | |

Options: `-SkipPacks` (Keil already has the packs), `-SkipDocs`, `-Out <folder>`.

Download these by hand, because they cannot be scripted:

* Nothing for the datasheets: 23 are in `docs/datasheets/`, and the kit
  downloads the 6 ST documents for the STM32 (RM0090, the two MCU datasheets,
  UM1472, MB997, AN4879), which are not in the repository. (The kit
  cannot re-download one of the others, the Chinese FSC-BT1036 application guide,
  because Feasycom publishes it as a web page:
  https://document.feasycom.com/docs/audio/BT1036_CN/latest/user-instructions.html.)

* **Keil MDK installer** (`MDK5xx.exe`): keil.arm.com, login needed.
* Optional: the **official WM8960 datasheet** from https://www.cirrus.com/products/wm8960/
  (the site blocks scripted downloads; the kit fetches a copy of the same
  revision).
* Optional: **Feasycom's PC tools** for the Bluetooth module (firmware
  update, AT test): ask Feasycom support or download them from feasycom.com.
  The module needs no tools for normal use: the STM32 configures it.
* Optional: **KiCad 8** installer from kicad.org, to open `hardware/kicad`.
* Optional: **Python 3.10+** installer from python.org, if the offline PC has
  no Python. The wheels in `python\` match the Python version that ran the
  script.

## 3. Install on the offline PC

### Keil

1. Install MDK.
2. *Pack Installer → File → Import...* → pick both `.pack` files.
3. Continue with [keil_setup.md](keil_setup.md).

### PC tests and ARM compile check (no Keil needed)

```powershell
python -m venv .venv
.venv\Scripts\python -m pip install --no-index --find-links offline_kit\python ziglang numpy
$env:AB_PYTHON = "$PWD\.venv\Scripts\python.exe"
powershell -ExecutionPolicy Bypass -File tests\host\build.ps1
powershell -ExecutionPolicy Bypass -File tests\target\compile_check.ps1
```

`.venv` is git-ignored. If gcc or clang is already on PATH (MSYS2, LLVM),
`tests\host\build.ps1` uses it and does not need zig at all.

### Bluetooth module

Nothing to install: the FSC-BT1036C runs Feasycom's firmware, and the STM32
configures it at every start ([bt_module.md](bt_module.md)). There is no
second firmware and no second toolchain.

## 4. Check a copied kit

```powershell
Get-Content offline_kit\SHA256SUMS.txt | ForEach-Object {
  $h, $f = $_ -split '  ', 2
  if ((Get-FileHash -Algorithm SHA256 "offline_kit\$f").Hash.ToLower() -ne $h) { "BAD $f" }
}
```

No output means every file is intact.

## 5. Offline documentation map

| Question | Look in |
|---|---|
| Register details (DMA, I2S, RCC...) | `offline_kit\datasheets\RM0090_STM32F407_reference_manual.pdf`, downloaded by the kit; not in the repository (RM0090 covers the STM32F429 too; RCC is chapter 6 for the F429, chapter 7 for the F407). The code comments quote the section numbers. |
| Pin alternate functions | STM32F429 datasheet (PCB) table 12, or STM32F407 datasheet (Discovery) table 9, "Alternate function mapping"; our choice is in `hardware/pinout.csv` |
| FatFs API | `docs/vendor/fatfs/00index_e.html` |
| STM32Cube HAL API | the comment blocks at the top of each file in `firmware/stm32/third_party/stm32f4xx_hal_driver/Src/` ("How to use this driver") and the function headers; which modules are on: `firmware/stm32/src/board/stm32f4xx_hal_conf.h` |
| Codec registers | WM8960 datasheet; the register use is commented in `firmware/stm32/src/bsp/wm8960.c` |
| Bluetooth module commands and events | `docs/datasheets/FSC-BT1036_AT_command_set_r6.2.pdf`; English summary of what we use in [bt_module.md](bt_module.md) |
| Word-timed subtitles | [practice_features.md](practice_features.md#which-word-was-wrong) |
| How the firmware fits together | [architecture.md](architecture.md) |
| Time-stretch and comparison maths | [algorithms.md](algorithms.md) |

## 6. Word-timed subtitles without internet

`tools/subtitles/words_to_lrc.py` needs nothing but Python. The aligners
that produce the word times are different:

* **WhisperX** downloads its speech models on first use (several hundred MB
  to a few GB). To use it offline, install it and run it **once on any file
  while online**, so the models are cached; then it runs offline on that PC.
* **aeneas** needs Python, `espeak` and `ffmpeg` installed, but no models and
  no internet once installed.

Neither tool is needed on the device or for building the firmware. You can
also make the `.lrc` files on an online PC and copy them to the SD card.

## 7. Verified

On 2026-12-21 (Windows 11, Python 3.13), on a clean setup:

| Step | Result |
|---|---|
| `fetch_offline_kit.ps1 -SkipPacks` | 11 datasheets + `ziglang 0.17.1` and `numpy 2.5.5` wheels; all 11 datasheets byte-identical to `docs/datasheets/SHA256SUMS` |
| Same, again after the USB drive sources were added | 18 PDFs + the USB 2.0 zip + the GCT USB4105 drawing; all 18 PDFs byte-identical to the copies in `docs/datasheets/` (the UFI spec and the T10 list were added afterwards and taken from the same URLs the script uses) |
| New venv, `pip install --no-index --find-links offline_kit\python ziglang numpy` | installed from the kit only (`--no-index` never uses the network) |
| `tests\host\build.ps1` with that venv, an empty zig cache, no other compiler on PATH, HTTP(S) proxy pointed at a dead port | 179 passed, 0 failed |
| `tests\target\compile_check.ps1` and `-Discovery` | 49 files, 0 failed, 0 warnings (STM32F429 and STM32F407) |
| `gen_drawings.py`, `gen_kicad.py --force`, `gen_pictures.py`, `gen_keil_project.py`, `words_to_lrc.py` | ran; regenerated files identical to the repository |
| Web remote `tools/ble_remote/index.html` | loads nothing from the internet (no CDN) |

Not verified here: the Keil packs (not downloaded in this check, 324 MB) and
the Keil build itself (Keil is not installed on the checking PC); see
[keil_setup.md](keil_setup.md).
