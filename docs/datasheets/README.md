English | [简体中文](README.zh-CN.md)

# Datasheets

The manufacturer documents and standards this design was made from. 23 of
them are kept in this folder (and in the repository) so the project can be
worked on **offline** right after a clone. The six ST documents for the STM32
itself (RM0090, the STM32F429 and STM32F407 datasheets, UM1472, the MB997
schematic and AN4879) are **not** stored in the repository: download them from
the links in the tables, or with the offline kit, and check them with the
SHA-256 values in [the last section](#stm32-documents-not-in-the-repository). They are the original files, unmodified, as
downloaded from the sources below; their copyright stays with their owners.
The offline kit (`tools/offline/fetch_offline_kit.ps1`) can download all of
them again except the Chinese FSC-BT1036 application guide. Section numbers quoted in code comments and docs
refer to these exact revisions. `SHA256SUMS` lets you check that a stored file is
the one that was used (`sha256sum -c SHA256SUMS`, or `Get-FileHash` on
Windows).

| File | Part / document | Used for | Source (downloaded 2026-12-21) |
|---|---|---|---|
| `FSC-BT1036_datasheet.pdf` | Feasycom FSC-BT1036A/B/C, Bluetooth 5.2 dual-mode module, datasheet v1.2 | Bluetooth radio: pinout, I2S pins, UART, power, footprint | https://www.feasycom.com/datasheet/fsc-bt1036.pdf |
| `FSC-BT1036_AT_command_set_r6.2.pdf` | FSC-BT1036 AT command set, release 6.2 | every command and event the STM32 driver sends and parses | https://document.feasycom.com/docs/audio/BT1036_EN/latest/at-cmd-set.html (PDF download on that page) |
| `FSC-BT1036_application_guide_CN_r6.2.pdf` | FSC-BT1036 application guide (应用说明, Chinese), release 6.2 | **transmit mode** (A2DP source + HFP AG) command sequence, `+AUDMODE`, BLE transparent service UUIDs FFF0/FFF1/FFF2, BT1036C pin table. English summary of the relevant parts: `docs/bt_module.md` | https://document.feasycom.com/docs/audio/BT1036_CN/latest/user-instructions.html |
| `STM32F429VI_datasheet.pdf` (not in the repo; download from the link) | ST DS9405 rev 14 (October 2026), STM32F427/429 datasheet (downloaded 2026-12-22) | **the PCB's MCU (rev 0.3, STM32F429VIT6)**: LQFP-100 pinout (figure 11, table 10), alternate functions (table 12), memory map (figure 19), VCAP (table 19), supply current (table 24), I/O levels (table 57). The pin-by-pin comparison with the F407 is in `hardware/README.md`, "Revision 0.3" | https://www.st.com/resource/en/datasheet/stm32f429vi.pdf |
| `STM32F407VG_datasheet.pdf` (not in the repo; download from the link) | ST DS8626, STM32F405/407 datasheet | the Discovery board's MCU and PCB rev 0.1/0.2: pinout, alternate functions, electrical limits | https://www.st.com/resource/en/datasheet/stm32f407vg.pdf |
| `RM0090_STM32F407_reference_manual.pdf` (not in the repo; download from the link) | ST RM0090 reference manual, rev 23 (covers STM32F405/407/415/417 **and** F427/429/437/439; the file name is historical) | all register-level drivers (RCC, I2S/SPI, DMA, USART, ADC, RTC...); RCC is chapter 6 for the F429, chapter 7 for the F407 | https://www.st.com/resource/en/reference_manual/rm0090-stm32f405415-stm32f407417-stm32f427437-and-stm32f429439-advanced-armbased-32bit-mcus-stmicroelectronics.pdf |
| `UM1472_STM32F407G-DISC1_user_manual.pdf` (not in the repo; download from the link) | ST UM1472, STM32F407G-DISC1 board | the Discovery prototype wiring | https://www.st.com/resource/en/user_manual/um1472-discovery-kit-with-stm32f407vg-mcu-stmicroelectronics.pdf |
| `WM8960_datasheet.pdf` | Cirrus Logic (Wolfson) WM8960 audio codec | codec registers, clocking, headphone / speaker / mic paths | copy from https://www.waveshare.com/w/upload/1/18/WM8960_v4.2.pdf (official site: cirrus.com) |
| `SSD1306_datasheet.pdf` | Solomon Systech SSD1306 OLED controller | display init and commands (the SH1106 differs only in a 2-column offset) | https://cdn-shop.adafruit.com/datasheets/SSD1306.pdf |
| `MCP73831_datasheet.pdf` | Microchip MCP73831 Li-Po charger | charge current resistor, status pin | https://ww1.microchip.com/downloads/en/DeviceDoc/MCP73831-Family-Data-Sheet-DS20001984H.pdf |
| `AP7361C_datasheet.pdf` | Diodes AP7361C 1 A LDO | 3.3 V regulator, pin order per package | https://www.diodes.com/assets/Datasheets/AP7361C.pdf |
| `TPD4E05U06_datasheet.pdf` | TI TPD4E05U06 ESD array | headset jack ESD protection | https://www.ti.com/lit/ds/symlink/tpd4e05u06.pdf |
| `AO3400A_datasheet.pdf` | AOS AO3400A N-MOSFET | vibration motor switch | https://www.aosmd.com/res/datasheets/AO3400A.pdf |

### USB drive (mass storage) sources

Everything the USB drive feature was written from. How each document is used,
with section and page numbers, is in [`../usb_drive.md`](../usb_drive.md#13-sources).
For the STM32 side, the OTG_FS chapter (34) of `RM0090_STM32F407_reference_manual.pdf`
above is the main reference.

| File | Document | Used for | Source (downloaded 2026-12-21) |
|---|---|---|---|
| `USB_2.0_specification.pdf` | USB-IF, Universal Serial Bus Specification Revision 2.0 (650 pages; `usb_20.pdf` from the zip) | chapter 9: device states, standard requests, descriptors; 7.1.7 signalling; 7.2.1 power classes | `usb_20.pdf` inside https://www.usb.org/sites/default/files/usb_20_20250603.zip |
| `USB_OTG_and_Embedded_Host_supplement_2.0.pdf` | USB-IF, On-The-Go and Embedded Host Supplement to USB 2.0, rev 2.0 v1.1a (same zip) | what "OTG" means and why the USB drive uses only the device (B-peripheral) role; the ID pin of a Micro-A plug (USB keyboard on the Discovery board) | same zip |
| `USB_MSC_Bulk_Only_Transport_1.0.pdf` | USB-IF, Mass Storage Class Bulk-Only Transport 1.0 | CBW / CSW, the 13 cases, reset recovery, class requests | https://www.usb.org/sites/default/files/usbmassbulk_10.pdf |
| `USB_MSC_Specification_Overview_1.4.pdf` | USB-IF, Mass Storage Class Specification Overview 1.4 | interface subclass 06h (SCSI transparent) and protocol 50h (BOT) codes | https://www.usb.org/sites/default/files/Mass_Storage_Specification_Overview_v1.4_2-19-2010.pdf |
| `SCSI_Commands_Reference_Manual_Seagate_RevJ.pdf` | Seagate SCSI Commands Reference Manual 100293068 Rev J (SPC / SBC commands in one book) | every SCSI command the device answers (except READ FORMAT CAPACITIES), fixed-format sense data, sense keys | https://www.seagate.com/files/staticfiles/support/docs/manual/Interface%20manuals/100293068j.pdf |
| `T10_SCSI_ASC_ASCQ_list.txt` | T10 (INCITS), SCSI ASC/ASCQ assignments, numeric list, as of 2024-11-28 (plain text) | the standard meaning of every ASC/ASCQ the device reports; Seagate's table lists only codes its disks use and lacks 3Ah/00h and 28h/00h | https://www.t10.org/lists/asc-num.txt |
| `USB_MSC_UFI_Command_Specification_1.0.pdf` | USB-IF, Mass Storage Class UFI Command Specification 1.0 | READ FORMAT CAPACITIES (opcode 23h, section 4.10), which Windows sends although it is not an SBC command | https://www.usb.org/sites/default/files/usbmass-ufi10.pdf |
| `AN4879_STM32_USB_hardware_and_PCB_guidelines.pdf` (not in the repo; download from the link) | ST AN4879, USB hardware and PCB guidelines using STM32 MCUs | 48 MHz clock accuracy, VBUS sensing divider, ESD, D+/D- routing | https://www.st.com/resource/en/application_note/an4879-introduction-to-usb-hardware-and-pcb-guidelines-using-stm32-mcus-stmicroelectronics.pdf |
| `USBLC6-2_datasheet.pdf` | ST USBLC6-2 (DS4260 rev 7), USB ESD protection | U9 pinout (SOT23-6L) and layout | https://www.st.com/resource/en/datasheet/usblc6-2.pdf |
| `STMPS2141_datasheet.pdf` | ST STMPS2141/2151/2161/2171 power switches | Discovery board: the CN5 VBUS switch's enable is **active low** (table 1), so PC0 is driven high (low only for a USB keyboard). PCB rev 0.2: U12, the 5 V switch for a USB keyboard |  https://www.st.com/resource/en/datasheet/stmps2141.pdf |
| `MB997_STM32F407G-DISC1_schematic_E01.pdf` (not in the repo; download from the link) | ST schematic pack MB997 revision E01 (STM32F407G-DISC1) | Discovery only: sheet 6 "USB_OTG_FS" shows PC0 -> STMPS2141 EN, PA9 = VBUS_FS, PA11/PA12 via 22 ohm to CN5 | https://www.st.com/resource/en/schematic_pack/mb997-f407vgt6-e01_schematic.pdf |

### USB keyboard / mouse (host mode) sources

Added for the USB keyboard / mouse feature (PCB rev 0.2). How each one is
used, with section and page numbers, is in
[`../usb_keyboard.md`](../usb_keyboard.md#13-sources). For the STM32 host
mode, RM0090 chapter 34 (above) is again the main reference.

| File | Document | Used for | Source (downloaded 2026-12-21) |
|---|---|---|---|
| `USB_HID_1.11_specification.pdf` | USB-IF, Device Class Definition for HID 1.11 | boot protocol, boot keyboard / mouse reports (appendix B), report descriptor items, SET_IDLE / SET_PROTOCOL | https://www.usb.org/sites/default/files/hid1_11.pdf |
| `USB_HID_Usage_Tables_1.5.pdf` | USB-IF, HID Usage Tables 1.5 | key codes (Keyboard / Keypad page), Generic Desktop X / Y / Wheel | https://www.usb.org/sites/default/files/hut1_5.pdf |
| `TUSB320_datasheet.pdf` | TI TUSB320 USB Type-C configuration channel logic and port control | U10: dual-role CC, ID pin, I2C registers, dead-battery mode, EN_N | https://www.ti.com/lit/ds/symlink/tusb320.pdf |
| `TPS61023_datasheet.pdf` | TI TPS61023 (SLVSF14B) 3.7 A boost converter | U11: 5 V from the battery, inductor / capacitor choice, soft start | https://www.ti.com/lit/ds/symlink/tps61023.pdf |
| `2N7002_datasheet.pdf` | onsemi NDS7002A / 2N7002 N-channel MOSFET (rev 11) | Q3: charger-disable switch | https://www.onsemi.com/download/data-sheet/pdf/nds7002a-d.pdf |

`STMPS2141_datasheet.pdf`, `MCP73831_datasheet.pdf` (PROG open = charger
off), `AO3400A_datasheet.pdf` (Q2) and the MB997 schematic (above) are used
again for this feature.

Not included on purpose: the GCT USB4105 (J5, USB-C) drawing at
https://gct.co/files/drawings/usb4105.pdf says "must not be copied or
disclosed without written consent". The offline kit downloads it for you; the
pin table the PCB uses is quoted in `../usb_drive.md`.

Not included (no reliable direct download; get them from the maker's site):
the Knowles SPU0410LR5H-QB microphone, the Hirose DM3AT microSD socket, the
CUI SJ-43514 headset jack and the Alps EC11 encoder. Their footprints in `hardware/` are marked "verify".

**Copyright.** These documents belong to their manufacturers and to the
USB Implementers Forum. They are here
for your own offline use. Before putting the project in a *public* repository,
remove this folder (or add `docs/datasheets/*.pdf` to `.gitignore`) and link to
the sources above instead. `tools/offline/fetch_offline_kit.ps1` can download
them again.

### STM32 documents not in the repository

These six ST documents were used for the design and are cited (with section and
page numbers) in the docs and code comments, but they are not stored here.
Download them from the links above (or run `tools/offline/fetch_offline_kit.ps1`)
and compare the file with the SHA-256 of the revision that was used:

| File | SHA-256 of the revision used |
|---|---|
| `RM0090_STM32F407_reference_manual.pdf` | `2c60e4e199a2d7a093f6e04e05f2fb9184f2ab55918c0a33c5222a5ce2cfc9df` |
| `STM32F429VI_datasheet.pdf` | `6bc029f6d681b76cf16663e56edc4faba1d75f77b0ad91d1fd07d40631aec8bf` |
| `STM32F407VG_datasheet.pdf` | `1f41b4fa49a9960215ebb76cd0a75f20241db82eed60d308345a80463caeed22` |
| `UM1472_STM32F407G-DISC1_user_manual.pdf` | `1d4ad5f36fb9b6bed159be57461cdce5dbbb6ab602099c34da11943206abb8fd` |
| `MB997_STM32F407G-DISC1_schematic_E01.pdf` | `7e22bb651b93c90f7fa3ea0b976254fc23e0e09b3123b89c4655ae1cb700f8d4` |
| `AN4879_STM32_USB_hardware_and_PCB_guidelines.pdf` | `a5fd13b823bcc1d60c118f5320aef16bc332fccdd9b8bc3f898c6096d2251959` |
