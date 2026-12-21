# Working offline

Everything in this repository builds and tests with no internet connection
once the tools are installed. Source code, libraries (FatFs, minimp3, CMSIS
headers), the FatFs manual and all design notes are already in the repository.
Only the tools themselves have to be downloaded once.

## 1. What is already in the repository

| Item | Where | License |
|---|---|---|
| FatFs R0.15a + its HTML manual | `firmware/stm32/third_party/fatfs`, `docs/vendor/fatfs/00index_e.html` | FatFs (BSD-style) |
| minimp3 | `firmware/stm32/third_party/minimp3` | CC0 |
| CMSIS-Core + STM32F4 device headers (only for the compile check; Keil uses its packs) | `firmware/stm32/third_party/cmsis` | Apache-2.0 |
| Phone / watch message protocol | `shared/remote_protocol.h` | project |
| Datasheets of every part (Bluetooth module, MCU, codec, ...) | `docs/datasheets/` (see its README) | manufacturers' |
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
| `datasheets\` | RM0090 reference manual, STM32F407 datasheet, Discovery manual UM1472, FSC-BT1036 datasheet + AT command set, WM8960, SSD1306, MCP73831, AP7361C, TPD4E05U06, AO3400A (also in `docs/datasheets/`) | ~35 MB |
| `SHA256SUMS.txt` | checksums of all of the above | |

Options: `-SkipPacks` (Keil already has the packs), `-SkipDocs`, `-Out <folder>`.

Download these by hand, because they cannot be scripted:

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
| Bluetooth module commands and events | `docs/datasheets/FSC-BT1036_AT_command_set_r6.2.pdf`; English summary of what we use in [bt_module.md](bt_module.md) |
| How the firmware fits together | [architecture.md](architecture.md) |
| Time-stretch and comparison maths | [algorithms.md](algorithms.md) |
