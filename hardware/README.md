English | [简体中文](README.zh-CN.md)

# Audio Buddy — hardware

Reference hardware (rev 0.3, MCU **STM32F429VIT6**) for the STM32 audio practice player with the
**FSC-BT1036C Bluetooth-only module** (no Wi-Fi; replaces the ESP32 of
hardware 1.x). Module details: [`docs/bt_module.md`](../docs/bt_module.md).
Datasheets: [`docs/datasheets/`](../docs/datasheets/README.md).
The pin map in [`pinout.csv`](pinout.csv) is the **single source of truth**. The
firmware (`firmware/stm32/.../board.h`), the netlist and every drawing follow it.

> **Status: reference design, not ready for fabrication.**
> The schematic drawings, netlist and placement here are a complete *reference
> design*. They have **not** been captured in a KiCad schematic, run through ERC/DRC,
> or routed. Before ordering boards, an electronics engineer must:
> 1. capture the schematic in KiCad from `netlist.csv` and `drawings/schematic_*.svg`,
> 2. check every pin number against the current datasheets (WM8960, AP7361C, the USB-C
>    receptacle, the OLED pinout and the FSC-BT1036C footprint and antenna end in
>    particular; see "Things to verify"),
> 3. route the board and run DRC,
> 4. review the result.
>
> The KiCad project in `kicad/` holds only the board outline, the 2-layer stackup, the GND pours,
> the mounting holes, net classes, the antenna keep-out and placement notes, ready
> for that capture.

## Files

| Path | What it is |
|---|---|
| `pinout.csv` | STM32 pin → function → net → destination. Source of truth. |
| `netlist.csv` | Every net with every component pin on it (`REF.PIN`). Use it to capture the schematic and to check the layout. |
| `bom.csv` | Bill of materials. Part numbers are **examples**: check stock and the datasheet before buying. |
| `drawings/block_diagram.svg` | System block diagram. |
| `drawings/schematic_mcu.svg` | Sheet 1: STM32F429, crystals, reset/boot, SWD, debug UART, decoupling. |
| `drawings/schematic_audio.svg` | Sheet 2: WM8960 codec, TRRS headset jack, headset-button sense, speaker, onboard mic. |
| `drawings/schematic_power.svg` | Sheet 3: USB-C (charging + USB drive data), USB ESD and cable sense, MCP73831 charger, LiPo, power switch, 3.3 V LDO, battery sense. |
| `drawings/schematic_usb_host.svg` | Sheet 5 (rev 0.2): USB-C dual role for a keyboard / mouse: TUSB320 CC controller, TPS61023 5 V boost, STMPS2141 5 V switch, charger enable (Q2/Q3). |
| `drawings/schematic_bt_ui.svg` | Sheet 4: FSC-BT1036C Bluetooth module, microSD, OLED, buttons, encoder, vibration motor, RGB LED. |
| `drawings/pcb_top_placement.svg` | Board placement at 10 px/mm, both sides, keep-outs, mounting holes. |
| `drawings/pcb_stackup.svg` | 2-layer stackup and what each layer carries. |
| `drawings/product_concept.svg` | Product concept sketch, front and side views. |
| `drawings/enclosure_sketch.svg` | Enclosure with dimensions. |
| `kicad/AudioBuddy.kicad_pro/.kicad_pcb/.kicad_sch` | KiCad 8 starter project (see status above). |
| `tools/gen_drawings.py` | Regenerates all SVGs (`py hardware/tools/gen_drawings.py`). Standard library only; works offline. |
| `altium/` | **Altium Designer 15** package: Protel netlist, board DXF, footprint list, net classes, BOM, pin map and a step-by-step guide ([`altium/README.md`](altium/README.md)). |
| `tools/gen_altium.py` | Regenerates `altium/` from the CSVs (`py hardware/tools/gen_altium.py`). Standard library only; works offline; safe to re-run. |
| `tools/gen_kicad.py` | Generated the **initial** KiCad files (regenerated for 2.0 with `--force`). Do **not** re-run it after you start editing in KiCad: it overwrites the files. |

## System summary

| Block | Part | Interface to STM32 |
|---|---|---|
| MCU | **STM32F429VIT6**, LQFP100, Cortex-M4F with FPU (run at 168 MHz, see [architecture.md](../docs/architecture.md#two-chips)), 2 MB flash, 256 KB RAM (192 KB SRAM + 64 KB CCM). Rev 0.2 had the STM32F407VGT6; same footprint and pins, see "Revision 0.3" below | — |
| Wired audio | WM8960 codec, 3.5 mm TRRS (CTIA) headset jack, 1 W speaker, onboard analog MEMS mic | I2S2 full duplex + I2C1 (0x1A) |
| Bluetooth | **Feasycom FSC-BT1036C**, Bluetooth 5.2, **no Wi-Fi** (Classic A2DP source, HFP AG, AVRCP target, BLE transparent service) | USART2 115200 bd AT commands with RTS/CTS + I2S3 full duplex (module = slave, 48 kHz) + RESET |
| Storage | microSD (push-push, card detect) | SPI1 @ 21 MHz |
| Display | 1.3" 128×64 SSD1306/SH1106 OLED module | I2C1 (0x3C) |
| Input | 6 tact buttons + EC11 rotary encoder with push | GPIO + TIM4 encoder mode |
| Haptics | 10 mm coin ERM motor, AO3400 low-side switch, 1N5819 flyback | TIM3_CH4 PWM |
| Power | 1000 mAh LiPo (with built-in protection PCM), MCP73831 500 mA charger, USB-C, AP7361C-33 1 A LDO | ADC (VBAT/2), CHG_STAT |
| USB drive | USB-C D+/D- through USBLC6-2SC6 ESD (U9) to the STM32's own full-speed USB; 33k/82k VBUS divider (R35/R36) as cable sense. A computer sees the microSD card as a USB drive. Design and sources: [`docs/usb_drive.md`](../docs/usb_drive.md#10-hardware); wiring picture: [`docs/images/usb_wiring.svg`](../docs/images/usb_wiring.svg). | OTG_FS PA11/PA12, cable sense PA8 |
| USB keyboard / mouse (rev 0.2) | The same USB-C port as a **host**: TUSB320 (U10) dual-role CC controller instead of R6/R7, TPS61023 (U11) battery → 5 V boost, STMPS2141 (U12) 0.5 A switch to VBUS, charger switched off by Q2/Q3 in host mode. Design, safety rules and sources: [`docs/usb_keyboard.md`](../docs/usb_keyboard.md#3-hardware-and-safety). | I2C1 (0x60), PD1–PD7 |

Current budget (3.3 V rail): STM32 ~60 mA (STM32F429 datasheet DS9405
table 24, p. 102, at 168 MHz: typ. 41 mA with all peripherals off, 89 mA
with all on; the STM32F407 of rev 0.2 was 40 / 87 mA, DS8626 table 20,
p. 87, so the budget did not change), Bluetooth module about 6 mA while
streaming A2DP or HFP (datasheet typical; peaks higher, to be measured),
WM8960 ~10 mA (headphones), OLED ~20 mA. Compared with the ESP32 (250 mA
average, 500 mA peaks), the 3.3 V rail now carries roughly 100 mA in normal use. The
speaker (WM8960 SPKVDD) and vibration motor run straight from the switched
battery rail VBAT_SW, not from the LDO.

### Note on the LDO

The AP7361C has about 0.36 V dropout at 1 A. On a LiPo it keeps regulating down
to about 3.6 V cell voltage; at the ~100 mA load of version 2.0 the dropout is
only about 40 mV, so it regulates down to about 3.35 V. The Bluetooth module
works down to 3.1 V (datasheet). Suggested firmware
thresholds: "low battery" at 3.55 V, shutdown at 3.40 V. To use the whole cell,
swap U2 for a buck-boost such as the TPS63001 (3.3 V fixed). The footprints are
different, so decide before layout.

## PCB specification

| Item | Value |
|---|---|
| Size | 65 × 45 mm, 3 mm corner radius, 4 × M2 holes 3.5 mm in from each corner |
| Layers | **2 layers**: F.Cu (top) = UI parts + one solid GND plane; B.Cu (bottom) = electronics, all signal and power tracks, GND fill |
| Thickness | 1.6 mm, FR-4, 1 oz copper both sides |
| Finish | ENIG (flat pads for the QFN-32 and LQFP100) |
| Min track/space | 0.15 / 0.15 mm (Default class), see net classes below |
| Vias | 0.3 mm drill / 0.6 mm pad |
| Assembly | Both sides: UI parts on top, electronics on bottom |

### Why 2 layers work here, and the price

The parts already sit on two sides: user-interface parts on top, electronics on
the bottom. So the bottom copper carries every part and track, and the top
copper, which has only a few button, encoder and display pads, becomes an
almost unbroken ground plane. Every bottom track then has a ground right
above it, as on a 4-layer board, only farther away (1.5 mm instead of 0.1 mm).

What that costs, and how the rules below make up for it:

| Risk on 2 layers | Counter-measure |
|---|---|
| Return currents spread out, more noise pickup | Keep the top plane whole (rule 2); short, direct tracks |
| Bluetooth burst currents buzz in the headphones | The FSC-BT1036C draws only ~6 mA (the ESP32 of v1 drew about 250 mA, which made 4 layers the safer choice then). Still: own 10 µF + 100 nF at pad 33, GND vias at every GND pad, analog corner far away (rule 2, 6) |
| No power plane | +3V3 as a star from U2 with 0.5 mm tracks; VDDA through FB1 (rule 5) |
| Harder to route the LQFP100 | Fan out on the bottom; a few short top jumpers allowed (rule 2) |
| More EMI from I2S clocks | 33 Ω series resistors, short clock tracks with GND fill beside them (rule 3) |

If a prototype shows hum or buzz you cannot fix, the same placement can be
moved to 4 layers (L2 GND, L3 power) without changing the schematic.

### Net classes (also in `kicad/AudioBuddy.kicad_pro`)

| Class | Track | Clearance | Nets |
|---|---|---|---|
| Default | 0.20 mm | 0.15 mm | everything else |
| Power | 0.50 mm | 0.20 mm | VBUS, VBAT, VBAT_SW, +3V3, +3V3A, GND, VIB_DRAIN, VBOOST, BOOST_SW (rev 0.2 boost: keep BOOST_SW short and wide) |
| Audio | 0.25 mm | 0.25 mm | HP_L, HP_R, HPL_OUT, HPR_OUT, HS_MIC, MIC_*, SPK_P, SPK_N, VMID, MICBIAS |
| I2S | 0.20 mm | 0.20 mm | CODEC_*, BT_I2S_* |
| USB | 0.25 mm | 0.20 mm | USB_DP, USB_DM |

### Layout rules

1. **Bluetooth module antenna**: the FSC-BT1036C (13 × 26.9 mm, PCB antenna) lies
   along the board with its antenna end flush with the **right board edge**
   (check which end carries the antenna in the datasheet's mechanical drawing). Keep-out (no copper on **any** layer, no other parts; only the module's own antenna end) covers x = 57 to 65 mm,
   y = 11 to 34 mm. It is drawn as a rule area in the KiCad file. No ground pour
   under the antenna, and no metal enclosure part within 10 mm of it.
2. **Ground**: the top copper (F.Cu) is one GND plane over the whole board
   (except the antenna keep-out). Do not split it and do not slot it. Route all
   tracks on the bottom. Where a crossing is unavoidable, use a top jumper
   shorter than 10 mm, at right angles, never in the analog corner, under the
   crystals, or across the path of an I2S/MCLK track. Fill the free bottom copper
   with GND and stitch it to the top plane with vias about every 5 mm, beside
   every IC GND pin, along the board edge and around the Bluetooth module.
   Keep the codec's analog parts (WM8960 VMID/MICBIAS caps, mic coupling caps, HP output caps,
   jack) together in the left third of the board. Keep digital return currents
   (SD card, Bluetooth module, I2S clocks) away from that area by placement, not by slots.
3. **I2S**: keep each bus (BCLK, LRCK, SD, ext_SD, MCLK) under 50 mm, routed
   next to each other over solid GND. Put a 33 Ω series resistor at the
   source end of every clock line (R30–R34), close to the driving pin. Length
   matching is not needed at these rates (BCLK ≤ 2.8 MHz). MCLK (11.29 MHz) has
   the fastest edges: keep it shortest and away from the mic traces.
4. **Crystals**: Y1 (8 MHz) and Y2 (32.768 kHz) within 5 mm of the STM32 pins
   on the same side, guard ring to GND, no other signal routed next to or under them on either layer.
   The LSE is very low drive: keep its traces as short as possible.
5. **Decoupling**: one 100 nF per VDD pin (6×) plus VBAT, placed at the pin with its
   via to GND right beside it. 4.7 µF bulk near the MCU. VCAP_1 and VCAP_2 each need
   2.2 µF **low-ESR ceramic** (X5R/X7R): the chip will not start without them.
   VDDA/VREF+ get a 1 µF + 10 nF pair behind ferrite FB1.
6. **Bluetooth module power**: 10 µF (C50) + 100 nF (C51) at the module's VDD pad
   33; all five GND pads (1, 22, 32, 50, 52) to the top GND plane with their own vias.
   Leave +5V (pad 39), the second UART pads (37, 38) and EXT_ANT (51) open.
   RESET (pad 8) has a 10 k pull-up (R14), so the module also runs while the
   STM32 pin floats.
7. **Headphone outputs**: the WM8960 headphone driver is not capless. C40/C41
   (220 µF) are in series with HP_L/HP_R. Route the HP return to the jack's GND
   pin with a wide trace, and keep it away from the speaker's BTL outputs.
8. **Speaker and motor**: SPK_P/SPK_N and the motor leads carry pulsed current
   from VBAT_SW. Route them as pairs, keep them away from MIC_* traces, and give
   SPKVDD its own 10 µF + 100 nF at the codec.
9. **ESD**: the TRRS jack and USB-C are user-touchable. Place U8 (TPD4E05U06) on
   the jack lines, D3 (TVS) on VBUS and U9 (USBLC6-2SC6) on D+/D-, each right
   at its connector.
10. **Test points**: TP1–TP8 on +3V3, VBAT, GND, CODEC_BCLK, CODEC_LRCK, BT_I2S_BCK,
    BT_UART_TX, BT_UART_RX (1 mm pads on the bottom side). J7 (1×4: GND, module
    TX, module RX, RESET) gives direct access to the module UART.
11. **USB data pair**: USB_DP / USB_DM run side by side as a pair (0.25 mm, 0.2 mm
    gap) from J5 through U9 straight to PA12 / PA11, on one layer, over unbroken
    GND, with no vias and no stubs if possible. J5's A6/B6 and A7/B7 are joined
    right at the connector (the two plug orientations). Full speed (12 Mbit/s)
    does not need a 90-ohm controlled impedance at these lengths (< 3 cm), and
    the STM32 PHY needs no series resistors. U9 sits between J5 and SW9
    (placement zone in the KiCad starter). R35/R36 can sit anywhere near PA8.

## Prototype without a PCB (STM32F407G-DISC1)

You can build and test the full firmware on modules from the shelf before the
PCB exists. Build the firmware with **`BOARD_DISCOVERY=1`** (Keil target
"Discovery", or add the define in *Options → C/C++ → Define*); `board.h` then
uses the pins below.

| Module | Example | Notes |
|---|---|---|
| MCU board | ST **STM32F407G-DISC1** (MB997D) | onboard ST-LINK; Keil flashes it directly |
| Codec | **Waveshare WM8960 Audio HAT** (or any WM8960 breakout) | has headphone jack, speaker outputs and mics |
| Bluetooth | **FSC-BT1036C** on a Feasycom evaluation board, or soldered onto a 2.54 mm breakout | no firmware to flash: the STM32 configures it. It needs 3.3 V, about 15 mA |
| Storage | SPI microSD breakout, **3.3 V type** | |
| Display | 1.3" or 0.96" SSD1306/SH1106 I2C module (4-pin) | |
| Vibration | Coin motor module with transistor driver (VCC, GND, IN) | |
| Buttons | 6 tact switches + EC11 encoder module (KY-040) | wire switches to GND; internal pull-ups are used |

### Why some pins move on the Discovery board

| Discovery part | Its pins | Conflict | Discovery build does |
|---|---|---|---|
| CS43L22 audio DAC | I2S3: PC7, PC10, PC12, PA4; I2C1: PB6/PB9; RESET: PD4 | PC10/PC12 are our BT I2S lines; PB9 is our I2C SDA | Firmware drives **PD4 low** (DAC held in reset). Its SCK/SD pins are inputs, so sharing PC10/PC12 is safe. In reset it does not answer on I2C. |
| LIS3DSH accelerometer | SPI1 PA5/PA6/PA7, CS **PE3**, INT1/INT2 **PE0/PE1** | Shares SPI1 with the SD card; PE0–PE3 are buttons on the PCB | Firmware drives **PE3 high** (accelerometer off the bus). Buttons move to PD1–PD7/PE8. SD_CS moves to **PE7**. |
| MP45DT02 MEMS mic | PB10 (CLK), **PC3** (DOUT) | PC3 is our headset-button ADC input | Headset-button sense moves to **PB0** (ADC12_IN8). |
| USB OTG port CN5 | **PC0** (VBUS switch enable), PD5, PA9 (VBUS), PA11/PA12 | PC0 is our BT_RESET, PA9 our debug TX | BT_RESET → **PD8**, debug UART → **USART1 on PB6/PB7**. The micro-USB socket CN5 **is** the USB drive port: firmware reads VBUS on PA9 and keeps the board's VBUS switch off (**PC0 high**). |
| User button B1 | **PA0** | PA0 is our USART2 CTS (module flow control) | Discovery build runs the module UART **without** RTS/CTS (`BT_FLOW_CONTROL 0`); leave PA0/PA1 unconnected. Do not press the blue button in tests. |
| User LEDs LD3–LD6 | **PD12**–**PD15** | PD12/PD13/PD14 are our encoder pins | Encoder moves to **TIM1: PE9/PE11 (AF1), push PE10**. The onboard LEDs become the status LED. |

### Discovery build pin map (`BOARD_DISCOVERY=1`)

| Signal | PCB (`pinout.csv`) | **Discovery build** |
|---|---|---|
| BTN_PLAY | PE0 | **PD1** |
| BTN_PREV | PE1 | **PD2** |
| BTN_NEXT | PE2 | **PD3** |
| BTN_PRACTICE | PE3 | **PD6** |
| BTN_MENU | PE4 | **PD7** |
| BTN_BT | PE5 | **PE8** |
| ENC_A / ENC_B | PD12 / PD13 (TIM4, AF2) | **PE9 / PE11 (TIM1 CH1/CH2, AF1)** |
| ENC_SW | PD14 | **PE10** |
| LED_G / LED_R / LED_B | PD9 / PD8 / PD10 | **PD12 (LD4 green) / PD14 (LD5 red) / PD15 (LD6 blue)** |
| SD_CS | PA4 | **PE7** |
| SD_DETECT | PC4 | PC4 |
| HS_BTN_SENSE | PC3 (ADC123_IN13) | **PB0 (ADC12_IN8)** |
| BT_RESET | PC0 | **PD8** |
| BT_UART_CTS / RTS | PA0 / PA1 | **not used** (no flow control) |
| Debug UART | USART1 PA9/PA10 | **USART1 PB6 (TX) / PB7 (RX), AF7** |
| CS43L22 reset | — | **PD4 driven low** |
| LIS3DSH CS | — | **PE3 driven high** |
| Unchanged | | I2S2 PB12/PB13/PB15/PB14/PC6, I2S3 PA15/PC10/PC12/PC11, I2C1 PB8/PB9, SPI1 PA5/PA6/PA7, USART2 PA2/PA3, VIB_PWM PB1, VBAT_SENSE PC2 (optional), JACK_DETECT PC5 |

Notes: PB6 is also the CS43L22 I2C clock line on the Discovery board. With the
DAC in reset, the line just idles high, which is also the UART idle level, so
using it as debug TX is fine. PB7 is free.

### Prototype wiring

```
DISC1                   Waveshare WM8960 HAT (Raspberry-Pi header pin numbers)
  3V3 ----------------- pin 1 (3V3)        5V ------------ pin 2 (5V)
  GND ----------------- pin 6 (GND)
  PB9  (I2C1 SDA) ----- pin 3 (SDA)        PB8  (I2C1 SCL) -- pin 5 (SCL)
  PB13 (I2S2_CK)  ----- pin 12 (BCLK)      PB12 (I2S2_WS)  -- pin 35 (LRCLK)
  PB15 (I2S2_SD)  ----- pin 40 (DAC data in)
  PB14 (I2S2ext_SD) --- pin 38 (ADC data out)
  PC6  (I2S2_MCK) ----- MCLK pad, see the clocking note below

DISC1                   FSC-BT1036C (pad numbers)
  3V  ----------------- 33 VDD (3.3 V)     GND -------------- 1, 22, 32, 50, 52
  PA2 (USART2 TX) ----- 14 UART_RX         PA3 (USART2 RX) -- 13 UART_TX
  PD8 (BT_RESET)  ----- 8 RESET  (+10k pull-up to 3V)
  PC10 (I2S3_CK)  ----- 4 I2S_BCLK         PA15 (I2S3_WS)  -- 7 I2S_WS
  PC12 (I2S3_SD)  ----- 5 I2S_DI           PC11 (I2S3ext_SD) - 6 I2S_DO
  (keep the I2S wires under 10 cm, with a GND wire next to I2S_BCLK)

DISC1                   microSD breakout        DISC1        SSD1306 module
  PA5 -- SCK            PA6 -- MISO             PB8 -- SCL   PB9 -- SDA
  PA7 -- MOSI           PE7 -- CS               3V3 -- VCC   GND -- GND
  PC4 -- CD (if present: then set SD_HAS_DETECT 1 in board.h)  3V3 -- VCC  GND -- GND

Vibration module : PB1 -- IN, 5V -- VCC, GND -- GND
Buttons (to GND) : PD1 PLAY, PD2 PREV, PD3 NEXT, PD6 PRACTICE, PD7 MENU, PE8 BT
Encoder KY-040   : PE9 -- CLK (A), PE11 -- DT (B), PE10 -- SW, 3V3 -- +, GND -- GND
Headset button   : PB0 -- 10k -- headset MIC line (only with a TRRS breakout; optional)
Debug console    : USB-UART adapter RX -- PB6, TX -- PB7, GND -- GND (115200 8N1)
USB drive        : micro-USB cable from CN5 (the socket next to the user button,
                   not the ST-LINK socket CN1) to the computer
```

**WM8960 HAT clocking**: the Waveshare HAT has its own crystal on MCLK, which is
not locked to the STM32's I2S clock. Either
(a) disconnect the onboard crystal from MCLK and feed PC6 (MCLK) into the HAT's
MCLK pad, which reproduces the PCB design exactly (recommended), or
(b) leave the crystal and let the WM8960 derive SYSCLK from it with its internal
PLL, configured for the same sample rate, while the STM32 stays I2S master. This
can slip a sample now and then, because the two clocks are not locked.
Check the HAT schematic (Waveshare wiki) for the crystal frequency and the MCLK
pad before you modify the board.

## Revision 0.2: USB keyboard / mouse host

Rev 0.1 could only be a USB device (charging, USB drive). Rev 0.2 lets the
same USB-C port power and read a USB keyboard or mouse plugged in through an
OTG adapter. Sheet 5 (`drawings/schematic_usb_host.svg`), the `USB host`
nets in `netlist.csv` and [`docs/usb_keyboard.md`](../docs/usb_keyboard.md)
section 3 describe it.

| Change | Parts | Why |
|---|---|---|
| R6 / R7 (5.1k Rd on CC1 / CC2) removed | **U10 TUSB320RWBR** on CC1 / CC2, R37 910k (VBUS_DET), R38 / R39 200k (INT_N, ID pull-ups), C66 | dual-role: Rd as before, Rp when a keyboard adapter is found; ID pin low = we are the host |
| 5 V from the battery | **U11 TPS61023DRLR**, L1 1 µH, R40 732k / R41 100k (4.95 V), C67 10 µF, C68 / C69 22 µF, R44 pull-down | a keyboard needs 5 V on VBUS |
| 5 V onto VBUS | **U12 STMPS2141STR**, R43 pull-up (off), R45 FAULT pull-up, C70 | current limit (0.6–1.0 A) and fault flag; blocks a computer's VBUS when off |
| Charger enable | **Q2 AO3400A** (R5 to GND while VBUS is there, R42 gate pull-up from VBUS), **Q3 2N7002** + R46 | the charger must be off while we drive VBUS ourselves |
| MCU pins | PD1 TC_INT, PD2 VBUS_OUT_EN, PD3 BOOST_EN, PD4 CHG_DIS, PD5 OTG_OC, PD6 TC_EN, PD7 TC_ID (were unused) | control and status |

Every pull resistor is chosen so that with the MCU off or in reset the board
behaves exactly like rev 0.1: TUSB320 in shutdown (Rd only), boost off,
switch off, charger on.

Placement (bottom side, near J5, see `drawings/pcb_top_placement.svg`):
U10 next to J5's CC pins; U12, Q2/Q3 beside it; U11 with L1 and C67–C69 as
one tight group. Layout rule: keep the boost loop (U11 SW → L1, U11 VOUT →
C68/C69 → U11 GND) as small as possible, on one layer, with a solid ground
under it, away from the audio inputs and the BT antenna.

## Revision 0.3: STM32F429VIT6 instead of STM32F407VGT6

U1 changes from the STM32F407VGT6 (1 MB flash, 192 KB RAM) to the
**STM32F429VIT6** (2 MB flash, 256 KB RAM). Nothing else on the board
changes: same LQFP-100 footprint, same nets, same capacitors.

What was checked, all against
[`STM32F429VI_datasheet.pdf` (st.com)](https://www.st.com/resource/en/datasheet/stm32f429vi.pdf)
(DS9405 rev 14):

| Check | Result | Where |
|---|---|---|
| Pin numbers and names, all 100 pins | identical to the STM32F407 and to every `U1.n(NAME)` in `netlist.csv` (VBAT 6, VCAP_1 49, VCAP_2 73, BOOT0 94, VSS 10/27/74/99, VDD 11/19/28/50/75/100, VSSA 20, VREF+ 21, VDDA 22) | figure 11 (p. 45), table 10 (pp. 53–71) |
| Alternate functions the firmware uses | same AF numbers: USART2 PA0–PA3 AF7, SPI1 PA5–PA7 AF5, I2S2 PB12/PB13/PB15/PC6 AF5 + I2S2ext PB14 AF6, I2S3 PA15/PC10/PC12 AF6 + I2S3ext PC11 AF5, I2C1 PB8/PB9 AF4, TIM3_CH4 PB1 AF2, TIM4 PD12/PD13 AF2, USART1 PA9/PA10 AF7, OTG_FS PA11/PA12 AF10 | table 12 (pp. 75–79) |
| VCAP_1 / VCAP_2 capacitors (C9, C10) | 2.2 µF, ESR < 2 Ω, the same as before | table 19 (p. 97) |
| PA8 cable sense (R35/R36 divider) | PA8 is FT (5 V tolerant); V<sub>IH</sub> 0.7 × VDD tested, 0.45 × VDD + 0.3 by design, the same as the F407 | table 10 (p. 65), table 57 (p. 135) |
| Supply current | 168 MHz: typ. 41–89 mA, about +2 mA over the F407 | table 24 (p. 102) |
| Memory | flash 0x0800 0000–0x081F FFFF, SRAM 0x2000 0000–0x2002 FFFF, CCM 64 KB | figure 19 (p. 86) |

The F429's extra blocks (LCD-TFT, SDRAM controller, SAI, DMA2D) are not
used. Firmware changes and why the clock stays at 168 MHz:
[`docs/architecture.md`, section 6a](../docs/architecture.md#two-chips).
The Discovery prototype keeps its STM32F407 (the STM32F429I-DISC1 board
would need a different pin map and its USB socket is on the other USB
controller, OTG_HS).

**Buying:** order exactly **STM32F429VIT6** (V = 100 pins, I = 2 MB, T =
LQFP, 6 = −40…85 °C). An STM32F429**VG**T6 (1 MB) also works with this
firmware today (it uses ~220 KB of flash), but the Keil target assumes 2 MB.

## Things to verify during schematic capture

These were written from memory of the datasheets and **must** be checked:

* **WM8960 (QFN-32) pin numbers**: checked against
  `docs/datasheets/WM8960_datasheet.pdf` rev 4.2, "Pin Description" (PDF p. 4),
  and now printed on sheet 2; 33 = the ground paddle. `netlist.csv` keeps pin
  names (`U3.<PINNAME>`); `altium/pin_map.csv` gives the numbers. The WM8960
  has **no HPVDD pin** (the headphone drivers run from AVDD): an earlier
  netlist connected a non-existent `U3.HPVDD`, now removed, and C33 became a
  second AVDD capacitor. Supplies checked (PDF p. 5): DCVDD / DBVDD 1.71–3.6 V,
  AVDD 2.7–3.6 V, SPKVDD 2.7–5.5 V, so 3.3 V and the battery rail are in
  range. Still check the recommended VMID, MICBIAS and HP output capacitor
  values there.
* **AP7361C-33E (SOT-223)**: the "E" suffix is SOT223 (ordering information,
  PDF p. 13), pins 1 IN, 2 GND, 3 OUT (pin table and drawing, PDF pp. 1–2;
  SOT223R, suffix "ER", is different: 1 GND, 2 OUT, 3 IN). The datasheet
  text does not say what the tab is connected to. On SOT223 parts with this
  pin order it is usually the middle pin (GND); confirm it on the package
  drawing before layout. The netlist uses names (`U2.IN`, `U2.OUT`,
  `U2.GND`); `altium/pin_map.csv` gives the numbers.
* **USB-C receptacle**: CC1 = A5 and CC2 = B5, D+ = A6/B6, D- = A7/B7, as in
  the GCT USB4105 drawing (pin table on sheet 1, checked 2026-12-21; the
  drawing is fetched by the offline kit, see `docs/usb_drive.md`). Another
  part may name its footprint pads differently.
* **USBLC6-2SC6**: pinout checked against `docs/datasheets/USBLC6-2_datasheet.pdf`
  (DS4260 rev 7, functional diagram on page 1: 1/6 = I/O1, 3/4 = I/O2,
  5 = VBUS, 2 = GND). A second source with a different pinout would need a
  footprint change.
* **USB cable sense divider (R35/R36)**: 33k/82k as recommended by ST AN4879
  section 2.6.1 (page 12). At the lowest VBUS a port may give (4.4 V) PA8 still
  sees 3.1 V, above the 0.7 x VDD = 2.31 V tested input-high level of the
  STM32F429 datasheet (table 57, I/O static characteristics, p. 135; the same
  as the STM32F407's); at 5.25 V it sees 3.7 V,
  which a 5 V tolerant (FT) pin such as PA8 accepts. A 100k/100k divider gives
  only 2.2 V at 4.4 V, so it is not used.
* **TUSB320 (X2QFN-12, 1.6 × 1.6 mm, 0.4 mm pitch)**: pin numbers checked
  against `docs/datasheets/TUSB320_datasheet.pdf` table 5-1 (PDF p. 4: 1 CC1,
  2 CC2, 3 PORT, 4 VBUS_DET, 5 ADDR, 6 INT_N, 7 SDA, 8 SCL, 9 ID, 10 GND,
  11 EN_N, 12 VDD). Use TI's land pattern; this tiny package needs a
  stencil and a reflow oven (or a hot-air station and practice). Check the
  DRP schematic, figure 8-7 (PDF p. 21).
* **TPS61023 (SOT563)**: pins checked against the datasheet (PDF p. 3: 1 FB,
  2 EN, 3 VIN, 4 GND, 5 SW, 6 VOUT). Follow the datasheet layout example;
  use 16 V output capacitors if possible (DC-bias derating of 22 µF 0805
  parts at 5 V). L1's saturation current must stay above the converter's
  current limit (valley limit up to 3.7 A, PDF p. 5, plus ripple): use one
  of the table 8-2 parts (7–9.6 A, PDF p. 14) or another with ≥ 5 A.
* **STMPS2141 (SOT23-5)**: pins checked against the datasheet table 2
  (PDF p. 8: 1 OUT, 2 GND, 3 FAULT, 4 EN, 5 IN). The 2141 has an
  **active-low** enable; the 2151 is active high and would need R43 as a
  pull-down instead.
* **Q2 / Q3 (SOT-23: 1 G, 2 S, 3 D)**: check against the parts you buy. Q2
  must switch R5 (≈ 1 mA PROG current) with its gate at VBUS through R42;
  Q3 (2N7002, V<sub>GS(th)</sub> ≤ 2.5 V) is driven from 3.3 V.
* **Charger PROG switching**: the MCP73831 is disabled with PROG open
  (datasheet PDF p. 13). Q2's off-state leakage must be small compared with
  the PROG current (AO3400A: µA range): measure the charge current with
  CHG_DIS high (must be 0).
* **USB current**: the configuration descriptor asks the computer for 500 mA
  (the charger's maximum). Before the computer has configured the device,
  USB allows only 100 mA, but the MCP73831 starts charging at once. Laptops
  tolerate this; if a strict port shuts off, lower the charge current (R5).
* **OLED**: 4-pin modules come in *GND-VCC-SCL-SDA* and *VCC-GND-SCL-SDA*
  variants. 1.3" modules are usually **SH1106** (132-column RAM, 2-pixel offset),
  not SSD1306.
* **RGB LED**: the drawings assume **common cathode** (GPIO high = on).
* **FSC-BT1036C**: pad numbers are from the datasheet v1.2 pin table (BT1036C
  column). Check them, the footprint (stamp holes, 13 × 26.9 mm) and the antenna
  end against the datasheet you buy with. Before the PCB, run the 7 checks of
  [`docs/bt_module.md`](../docs/bt_module.md) section 7 on an evaluation board:
  they decide whether the I2S wiring works as designed.
* **LiPo protection**: the design assumes a cell **with** a built-in protection
  PCM (the usual kind with 2-wire JST-PH). If you use a bare cell, add a DW01A +
  FS8205A protection stage.
* **STM32F407G-DISC1**: the conflict table is based on the MB997 user manual
  (UM1472) and the MB997 E01 schematic (both in `docs/datasheets/`). Check it against your board revision. Also check whether the
  32.768 kHz crystal (X3) is fitted. If it is not, the RTC must run from LSI,
  which drifts by several percent, so vibration timers will run slow or fast.
  For the USB drive on CN5: on the E01 schematic (sheet 6 "USB_OTG_FS"), PC0
  is the enable of the STMPS2141 VBUS switch U6, and its datasheet (table 1)
  says the STMPS2141 enable is active low. `board_init()` drives PC0 high so the
  board never puts 5 V on the computer's port. In USB keyboard mode
  (`docs/usb_keyboard.md` section 3.5) the firmware drives PC0 low **only**
  while an OTG adapter grounds the ID pin (PA10); PD5 low (U6 FAULT, also
  LD8) switches it off again. Older board revisions (B-01,
  C-01) are not checked.
