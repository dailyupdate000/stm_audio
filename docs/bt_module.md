English | [简体中文](bt_module.zh-CN.md)

# The Bluetooth module: Feasycom FSC-BT1036C

Audio Buddy 2.0 uses the **FSC-BT1036C**, a Bluetooth 5.2 dual-mode module
(Bluetooth Classic + Bluetooth Low Energy). It has **no Wi-Fi**. It replaces
the ESP32-WROOM-32E used up to firmware 1.1.

This page covers:

* what the module does and how it is wired;
* the AT commands the firmware uses, and why;
* what the documentation does **not** promise, which you must check on the
  first board (section 7);
* bring-up step by step.

Datasheets are in [`docs/datasheets/`](datasheets/README.md). Section numbers
such as "AT 3.1.30" refer to `FSC-BT1036_AT_command_set_r6.2.pdf`. "Guide 4.3"
refers to the Chinese application guide `FSC-BT1036_application_guide_CN_r6.2.pdf`.
This page is the English summary of the parts we use.

Driver: [`firmware/stm32/src/drv/bt_module.c`](../firmware/stm32/src/drv/bt_module.c) / `.h`.
Phone and watch protocol: [`ble_gatt.md`](ble_gatt.md).

## 1. Why this module

| Requirement | FSC-BT1036C |
|---|---|
| No Wi-Fi | Bluetooth only (BR/EDR + BLE 5.2) |
| Send music **to** a headset | A2DP **source** (SBC) |
| Headset microphone | HFP **audio gateway** (the role a phone plays) |
| Headset buttons | AVRCP target, HFP (see section 7) |
| Smartwatch / phone remote | BLE GATT server, "transparent" service FFF0 |
| Digital audio to the STM32 | I2S, slave mode, 48 kHz 16 bit |
| No second firmware to write | Feasycom firmware, controlled by AT commands over UART |
| Small, low power | 13 × 26.9 × 1.8 mm, about 6 mA while streaming (datasheet), 3.3 V |

The ESP32 needed its own ESP-IDF firmware project (`firmware/esp32_bt`,
now removed), a second toolchain and a second flashing step. With the
FSC-BT1036C, **all** code is in the Keil project. The module is configured
at every start-up by the STM32. Its settings live in the module's flash, and
the driver checks them on each boot.

Alternatives that were considered: [`design_decisions.md`](design_decisions.md).

## 2. Wiring

![schematic sheet 4](../hardware/drawings/schematic_bt_ui.svg)

| BT1036C pad | Signal | STM32 | Notes |
|---|---|---|---|
| 33 | VDD | +3V3 | 3.1–4.35 V. 10 µF + 100 nF close to the pad |
| 1, 22, 32, 50, 52 | GND | GND | all of them |
| 8 | RESET (P15) | PC0 (PCB) / PD8 (Discovery) | low ≥ 15 ms = reset. 10 kΩ pull-up R14 |
| 14 | UART_RX | PA2 USART2_TX | AT commands, 115200 8N1 |
| 13 | UART_TX | PA3 USART2_RX | answers and events (DMA ring) |
| 15 | UART_CTS | PA1 USART2_RTS | flow control (PCB only) |
| 16 | UART_RTS | PA0 USART2_CTS | flow control (PCB only) |
| 4 | I2S_BCLK | PC10 I2S3_CK (via 33 Ω R33) | STM32 is master |
| 7 | I2S_WS | PA15 I2S3_WS (via 33 Ω R34) | 48 kHz |
| 5 | I2S_DI | PC12 I2S3_SD | audio **to** the headset |
| 6 | I2S_DO | PC11 I2S3ext_SD | headset **microphone** to the STM32 |
| 39 | +5V | – | leave open |
| 37, 38 | second UART pads | – | leave open |
| 51 | EXT_ANT | – | open: the PCB antenna is used |
| 9, 17, 18, other | MCLK, LED, STATUS, NC | – | open |

* **Antenna.** Place the antenna end at the board edge, with no copper on any
  layer under it (keep-out x 57–65 mm, `hardware/drawings/pcb_top_placement.svg`).
  Check the antenna end against the mechanical drawing in the datasheet
  before ordering the PCB.
* **Flow control.** The datasheet (4.5.1) recommends RTS/CTS and warns that
  the module can crash if its buffer overflows. On the PCB it is wired.
  On the STM32F407G-DISC1, PA0 is the blue user button, so
  `BT_FLOW_CONTROL` is 0 there. The driver never has more than one command
  in flight (each is at most about 350 bytes), which keeps the risk low.
  Still, do not press the blue button during tests.
* **Discovery wiring** (module on a breakout board): the same signals, with
  PD8 as RESET. Keep the I2S wires short (under 10 cm) and add a GND wire
  next to BCLK.

## 3. Settings stored in the module (checked at every start)

| Command | Value | Meaning | Manual |
|---|---|---|---|
| `AT+PROFILE=339` | 1 + 2 + 16 + 64 + 256 | SPP, GATT server, **HFP-AG**, **A2DP source**, **AVRCP target**. The module restarts by itself when this changes | AT 3.1.12, Guide 4.3 |
| `AT+I2SCFG=3` | bit 0 enable, bit 1 slave, bit 2 = 0: 48 kHz, standard I2S, 16 bit | the module is the I2S slave; the STM32 makes the clocks | AT 3.1.6 |

If the value read back (`AT+PROFILE`, `AT+I2SCFG`) differs, the driver sets
it, restarts the module and checks again, at most 3 times. Then it goes on
regardless and counts an error.

Then, every start (not stored, or harmless to repeat):

| Command | Why |
|---|---|
| `AT+HFPSR=48000` | voice (HFP) audio also uses 48 kHz on I2S, so the I2S clock never changes |
| `AT+HFPCFG=1` | bit 0: reconnect after a drop. Bit 1 = 0: **no echo cancellation** (the practice feature wants the raw voice) |
| `AT+AUTOCONN=0` | the STM32 decides when to connect (setting `bt_auto_connect`) |
| `AT+TPMODE=0` | throughput mode off: AT commands keep working while the phone app is connected |
| `AT+NAME=<name>,0` / `AT+LENAME=<name>,0` | Classic and BLE name from the setting `bt_name`, without the "-XXXX" suffix |
| `AT+A2DPSTAT`, `AT+HFPSTAT`, `AT+GATTSTAT` | read the current state, then `BT_EVT_READY` |

## 4. Using the module

### Connecting a headset

| User action | Commands | Events from the module |
|---|---|---|
| BT button long press: **pair** | `AT+SCAN=1` (Classic devices, 12.8 s) | `+SCAN=<i>,<rssi>,<type>,<MAC>,<name>,<class>` …, then `+SCAN=E` |
|  | the driver picks the strongest device with major class 4 (audio/video), then `AT+A2DPCONN=<MAC>` | `+A2DPSTAT=2` → `3`, `+A2DPDEV=<MAC>,<name>`, usually also `+HFPSTAT=3`, `+AVRCPSTAT=…` |
| BT button click: **last headset** | `AT+A2DPCONN` (no address = the last device, AT 3.3.2) | as above |
| HFP not connected 2.5 s after A2DP | `AT+HFPCONN=<MAC>` | `+HFPSTAT=3` |
| Disconnect | `AT+AUDROUTE=0`, `AT+DSCA` | `+A2DPSTAT=1`, `+HFPSTAT=1` |
| Forget all | also `AT+PLIST=0` | – |

Class of device: in `240404`, the major class is `(0x240404 >> 8) & 0x1F = 4`,
which means audio/video. Phones (2), computers (1) and others are skipped.

### Music and voice: the audio route

After connecting, the module does **not** start any audio by itself (Guide 4.3).
The driver asks for it with `AT+AUDROUTE`:

| Mode | Command | Headset | Events |
|---|---|---|---|
| Music (A2DP) | `AT+AUDROUTE=1` | stereo music, **no microphone** | `+A2DPSTAT=5` (streaming), `+PLAYSTAT=1` |
| Voice (HFP) | `AT+AUDROUTE=2` | mono voice + **microphone** | `+HFPAUDIO=1` |
| Off | `AT+AUDROUTE=0` | – | `+A2DPSTAT=4` / `+HFPAUDIO=0` |

When the mode changes, the driver sends `AT+AUDROUTE=0` first, as the guide
does. The practice feature switches to voice mode (it needs the microphone).
Normal playback uses music mode. The BT button double click toggles the two
by hand.

Some firmware versions also report `+AUDMODE=<n>`. It is not listed in the
AT manual 6.2, so the driver does not depend on it. It remembers the route it
asked for, and takes `+AUDMODE` into account when it arrives.

### Audio format on I2S

The module is always fed 48 kHz, 16 bit stereo, Philips I2S:

* Music: the audio engine runs at 48 kHz. The module encodes SBC for the headset.
* Voice / practice: the practice pipeline runs at 16 kHz. In the DMA
  interrupts, `audio/rate3.c` converts 16 → 48 kHz towards the module and
  48 → 16 kHz for the microphone (48-tap FIR, ≥ 81 dB image rejection). The
  module itself converts to the headset's voice rate (8 kHz CVSD or 16 kHz mSBC).
* The microphone is taken from the **left** slot of I2S_DO.

### Phone / watch remote (BLE)

The module's GATT server has the "transparent" service:

| UUID | Direction | Use |
|---|---|---|
| `FFF0` | – | service |
| `FFF2` | write, phone → module | arrives at the STM32 as `+GATTDATA=<len>,<bytes>` |
| `FFF1` | notify, module → phone | sent by the STM32 with `AT+GATTSEND=<len>,<bytes>` (1–492 bytes) |

`+GATTSTAT=3` means the phone is connected. Audio Buddy sends short text
messages over this pipe: [`ble_gatt.md`](ble_gatt.md).

## 5. How the driver works

```
 USART2 RX (DMA ring 1 KB) -> line assembler -> "OK" / "ERRnnn"  -> finishes the command in flight
                                     |          "+XXX=..."        -> state, events to app.c
                                     +-- "+GATTDATA=<n>," : next n bytes -> remote message decoder
 queue (1 KB, CCM) -> one command at a time -> USART2 TX (interrupt ring) -> wait for OK/ERR (2 s)
```

* **Non-blocking.** `bt_poll()` runs in the main loop. Nothing waits for the
  module.
* **One command in flight.** The next command is sent only after `OK`,
  `ERRnnn` or the 2 s timeout. `bt_errors()` counts ERR answers and timeouts.
* **Restarts.**
  * After `AT+PROFILE` or `AT+REBOOT` the driver waits 2.5 s. After the
    reset pulse it waits 1.2 s.
  * An unexpected `+PWRSTAT=1` (the module rebooted on its own) means: wait,
    then configure again. The manual says not to send commands while it boots.
  * Nothing received for 25 s means a reset pulse and a new configuration.
    The driver polls `AT+GATTSTAT` every 10 s, so a silent module is noticed.
* **Phone data** arrives in pieces (one `+GATTDATA` per BLE write). The
  remote decoder joins them until `;`.

## 6. Headset buttons

| What the user does | What the module reports | What Audio Buddy does |
|---|---|---|
| Press play/pause while music streams | headset sends AVRCP pause → `+PLAYSTAT=2`, `+A2DPSTAT=4` | key press → the click detector: 1 press = play/pause |
| Press again within 0.6 s (the double-click setting + 0.25 s for the radio delay) | `+PLAYSTAT=1`, `+A2DPSTAT=5` | 2 presses = **double click = stop** (as on phones) |
| Press during practice (voice mode) | headset ends the "call" → `+HFPAUDIO=0` | hang-up key: 1 press = play/pause, 2 = stop. The voice link is reopened 0.6 s later, because practice still needs the microphone |

The AT manual has **no** "key pressed" event for a module in source mode.
What it does document are the *state changes* that the key causes. So the
driver treats a pause, resume or voice-link close that it did not ask for
(no `AT+AUDROUTE` from us in the last 1.5 s) as a key press. Volume keys
change the headset's own volume and are not reported.

## 7. Not promised by the documentation: check on the first board

These points could not be confirmed from Feasycom's public documents. Test
them with an FSC-BT1036 evaluation board, or ask Feasycom support, before
ordering PCBs.

| # | Question | Why it matters | How to check |
|---|---|---|---|
| 1 | Is I2S_DI (pad 5) the audio source for A2DP/HFP **sending** when `AT+I2SCFG=3`? | audio to the headset | `bt at AT+AUDROUTE=1`, play a file: do you hear it? |
| 2 | Does the headset microphone come out on I2S_DO (pad 6), left slot, in voice mode? | practice over Bluetooth | `bt hfp`, record a voice memo, listen to it |
| 3 | Does `AT+AUDROUTE=2` open the voice link with no phone call in progress? | practice over Bluetooth | `+HFPAUDIO=1` after `bt hfp` |
| 4 | Which events does a headset key cause in source mode? | play/pause, double click = stop | `bt log on`, press the keys, read the log |
| 5 | Does the firmware send `+AUDMODE`? | nothing (optional) | `bt log on` |
| 6 | Which codec does A2DP use (SBC only?) | sound quality | `+CODEC=` event (AT 4.1.5) |
| 7 | Does `AT+I2SCFG=3` keep 48 kHz in **both** music and voice routes? | the fixed 48 kHz design | measure WS with a scope, or listen for pitch errors |

If (4) shows a key event of its own, add the line to `k_key_lines[]` in
`bt_module.c`: one line of code. If (1)–(3) fail, the fallback is to use
the module's analog line input (MIC pads) and the WM8960 line output. That
is a hardware change, described in [`roadmap.md`](roadmap.md).

## 8. Bring-up step by step

Console: debug UART at 115200 (J2 on the PCB, PB6/PB7 on the Discovery board).

1. Power the module only. Measure 3.3 V on pad 33 and RESET high.
2. Start the firmware. The log should show `bt: module ready: <version>` (the `+VER=` text, e.g. `FSC-BT1036-…`).
   If not, run `bt log on` and `reboot`. Then check TX/RX (are they crossed?),
   the baud rate, and RESET.
3. `bt at AT+PROFILE` should answer `+PROFILE=339`. `bt at AT+I2SCFG` should
   answer `+I2SCFG=3`.
4. Put a headset in pairing mode, long-press BT. The log shows `+SCAN=` lines,
   then `+A2DPSTAT=3`. The OLED shows the headset name.
5. Play a file. You should hear it in the headset (check 1 of section 7).
6. `bt hfp`, then start practice. The voice link opens (`+HFPAUDIO=1`). Speak:
   the level bar moves (checks 2 and 3).
7. `bt log on`, then press the headset button once and twice (check 4).
8. Open `tools/ble_remote/index.html`, connect to "AudioBuddy". Status
   appears. Change the speed from the phone.
9. Fill in the bring-up table in [`testing.md`](testing.md).

### Updating the module's firmware

Feasycom updates the module with its PC tool over the module UART. Type
`bt bridge` in the console: the STM32 then copies bytes between the debug
UART and the module UART until the next reset. Connect the PC tool to the
debug UART's COM port. Alternatively, hold the STM32 in reset (SWD reset or
the reset button, so that its pins float) and use the J7 test header
(GND, module TX, module RX, RESET) with a 3.3 V USB-UART adapter.

## 9. Console commands

| Command | Does |
|---|---|
| `bt pair` / `bt last` / `bt off` / `bt forget` | as the BT menu |
| `bt a2dp` / `bt hfp` | music or voice mode |
| `bt at <command>` | send any AT command; the answer appears in the log (turns the log on) |
| `bt log on` / `bt log off` | print every line from the module |
| `bt bridge` | PC ↔ module UART pass-through (reset to leave) |
| `status` | module version, connection, error counters |
