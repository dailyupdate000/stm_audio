# Datasheets

The manufacturer documents this design was made from. The PDFs are kept in
this folder on the development PC but are **not in the public GitHub
repository** (they belong to their manufacturers; `.gitignore` excludes
them). Get them with `tools/offline/fetch_offline_kit.ps1`, which downloads 11
of the 12 into `offline_kit\datasheets\` (see
[offline_setup.md](../offline_setup.md)), or from the links below. Section numbers quoted in code comments and docs
refer to these exact revisions. `SHA256SUMS` lets you check that a file is
the one that was used (`sha256sum -c SHA256SUMS`, or `Get-FileHash` on
Windows).

| File | Part / document | Used for | Source (downloaded 2026-12-21) |
|---|---|---|---|
| `FSC-BT1036_datasheet.pdf` | Feasycom FSC-BT1036A/B/C, Bluetooth 5.2 dual-mode module, datasheet v1.2 | Bluetooth radio: pinout, I2S pins, UART, power, footprint | https://www.feasycom.com/datasheet/fsc-bt1036.pdf |
| `FSC-BT1036_AT_command_set_r6.2.pdf` | FSC-BT1036 AT command set, release 6.2 | every command and event the STM32 driver sends and parses | https://document.feasycom.com/docs/audio/BT1036_EN/latest/at-cmd-set.html (PDF download on that page) |
| `FSC-BT1036_application_guide_CN_r6.2.pdf` | FSC-BT1036 application guide (应用说明, Chinese), release 6.2 | **transmit mode** (A2DP source + HFP AG) command sequence, `+AUDMODE`, BLE transparent service UUIDs FFF0/FFF1/FFF2, BT1036C pin table. English summary of the relevant parts: `docs/bt_module.md` | https://document.feasycom.com/docs/audio/BT1036_CN/latest/user-instructions.html |
| `STM32F407VG_datasheet.pdf` | ST DS8626, STM32F405/407 datasheet | pinout, alternate functions, electrical limits | https://www.st.com/resource/en/datasheet/stm32f407vg.pdf |
| `RM0090_STM32F407_reference_manual.pdf` | ST RM0090 reference manual | all register-level drivers (RCC, I2S/SPI, DMA, USART, ADC, RTC...) | https://www.st.com (RM0090) |
| `UM1472_STM32F407G-DISC1_user_manual.pdf` | ST UM1472, STM32F407G-DISC1 board | the Discovery prototype wiring | https://www.st.com (UM1472) |
| `WM8960_datasheet.pdf` | Cirrus Logic (Wolfson) WM8960 audio codec | codec registers, clocking, headphone / speaker / mic paths | copy from https://www.waveshare.com/w/upload/1/18/WM8960_v4.2.pdf (official site: cirrus.com) |
| `SSD1306_datasheet.pdf` | Solomon Systech SSD1306 OLED controller | display init and commands (the SH1106 differs only in a 2-column offset) | https://cdn-shop.adafruit.com/datasheets/SSD1306.pdf |
| `MCP73831_datasheet.pdf` | Microchip MCP73831 Li-Po charger | charge current resistor, status pin | https://ww1.microchip.com/downloads/en/DeviceDoc/MCP73831-Family-Data-Sheet-DS20001984H.pdf |
| `AP7361C_datasheet.pdf` | Diodes AP7361C 1 A LDO | 3.3 V regulator, pin order per package | https://www.diodes.com/assets/Datasheets/AP7361C.pdf |
| `TPD4E05U06_datasheet.pdf` | TI TPD4E05U06 ESD array | headset jack ESD protection | https://www.ti.com/lit/ds/symlink/tpd4e05u06.pdf |
| `AO3400A_datasheet.pdf` | AOS AO3400A N-MOSFET | vibration motor switch | https://www.aosmd.com/res/datasheets/AO3400A.pdf |

Not included (no reliable direct download; get them from the maker's site):
the Knowles SPU0410LR5H-QB microphone, the Hirose DM3AT microSD socket, the
CUI SJ-43514 headset jack, the Alps EC11 encoder and the GCT USB4105
connector. Their footprints in `hardware/` are marked "verify".

**Copyright.** These documents belong to their manufacturers. They are here
for your own offline use. Before putting the project in a *public* repository,
remove this folder (or add `docs/datasheets/*.pdf` to `.gitignore`) and link to
the sources above instead. `tools/offline/fetch_offline_kit.ps1` can download
them again.
