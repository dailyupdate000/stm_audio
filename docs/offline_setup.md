# Working offline

Everything in this repository builds and tests with no internet connection
once the tools are installed. Source code, libraries (FatFs, minimp3, CMSIS
headers), the FatFs manual, all design notes and all generators are already in
the repository. Two things have to be downloaded once, while online: the
**tools** and the **vendor datasheets** (the PDFs are not in the public
repository, because they belong to their manufacturers). The offline kit
below fetches both. This procedure was last checked on 2026-12-21, see
[section 7](#7-verified).

## 1. What is already in the repository

| Item | Where | License |
|---|---|---|
| FatFs R0.15a + its HTML manual | `firmware/stm32/third_party/fatfs`, `docs/vendor/fatfs/00index_e.html` | FatFs (BSD-style) |
| minimp3 | `firmware/stm32/third_party/minimp3` | CC0 |
| CMSIS-Core + STM32F4 device headers (only for the compile check; Keil uses its packs) | `firmware/stm32/third_party/cmsis` | Apache-2.0 |
| Phone / watch message protocol | `shared/remote_protocol.h` | project |
| List of the datasheets, with download links and SHA-256 checksums (the PDFs themselves come with the offline kit) | `docs/datasheets/README.md`, `docs/datasheets/SHA256SUMS` | project |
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
| `datasheets\` | RM0090 reference manual, STM32F407 datasheet, Discovery manual UM1472, FSC-BT1036 datasheet + AT command set, WM8960, SSD1306, MCP73831, AP7361C, TPD4E05U06, AO3400A: 11 of the 12 files listed in `docs/datasheets/README.md`, byte-identical to the ones the design used | ~35 MB |
| `SHA256SUMS.txt` | checksums of all of the above | |

Options: `-SkipPacks` (Keil already has the packs), `-SkipDocs`, `-Out <folder>`.

Download these by hand, because they cannot be scripted:

* **FSC-BT1036 application guide** (Chinese, the 12th datasheet): it is a web
  page, https://document.feasycom.com/docs/audio/BT1036_CN/latest/user-instructions.html.
  Save it as PDF (browser → Print → Save as PDF). The parts this project uses
  are summarised in English in [bt_module.md](bt_module.md), so it is optional.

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
| Register details (DMA, I2S, RCC...) | `offline_kit\datasheets\RM0090...pdf`. The code comments quote the section numbers. |
| Pin alternate functions | STM32F407 datasheet, table "Alternate function mapping"; our choice is in `hardware/pinout.csv` |
| FatFs API | `docs/vendor/fatfs/00index_e.html` |
| Codec registers | WM8960 datasheet; the register use is commented in `firmware/stm32/src/bsp/wm8960.c` |
| Bluetooth module commands and events | `offline_kit\datasheets\FSC-BT1036_AT_command_set_r6.2.pdf`; English summary of what we use in [bt_module.md](bt_module.md) |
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
| New venv, `pip install --no-index --find-links offline_kit\python ziglang numpy` | installed from the kit only (`--no-index` never uses the network) |
| `tests\host\build.ps1` with that venv, an empty zig cache, no other compiler on PATH, HTTP(S) proxy pointed at a dead port | 179 passed, 0 failed |
| `tests\target\compile_check.ps1` and `-Discovery` | 43 files, 0 failed, 0 warnings |
| `gen_drawings.py`, `gen_kicad.py --force`, `gen_pictures.py`, `gen_keil_project.py`, `words_to_lrc.py` | ran; regenerated files identical to the repository |
| Web remote `tools/ble_remote/index.html` | loads nothing from the internet (no CDN) |

Not verified here: the Keil packs (not downloaded in this check, 324 MB) and
the Keil build itself (Keil is not installed on the checking PC); see
[keil_setup.md](keil_setup.md).
