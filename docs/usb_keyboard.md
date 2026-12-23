English | [简体中文](usb_keyboard.zh-CN.md)

# USB keyboard and mouse (USB host mode)

A normal USB keyboard, a USB mouse, or the 2.4 GHz receiver of a wireless
keyboard / mouse set can control Audio Buddy: plug it into the USB port
through an **OTG adapter**. Space plays and pauses, the arrow keys jump
phrase by phrase, `[` and `]` change the speed, the mouse wheel turns the
knob, and so on.

This guide covers the feature from the shop shelf down to the registers. It
is written for a developer who will build, test or change it, possibly
**offline**: every standard and datasheet it relies on is in
[`datasheets/`](datasheets/) as the original file, and references give the
file, the section and the **PDF page** (the page number your PDF viewer
shows). The list is in [section 13](#13-sources).

| If you want to... | read |
|---|---|
| use it | section 2 and the key map in section 7 ([user_manual.md](user_manual.md#usb-keyboard) has the short version) |
| know why it is USB and not Bluetooth | section 1 |
| build or check the hardware | section 3 and [`../hardware/README.md`](../hardware/README.md) |
| understand or debug the driver | sections 4–6, 8 and 10 |
| test it on the bench | section 9 |
| change keys or add a device type | section 12 |

**Status:** the keyboard / mouse layer (`usb_hid.c`) passes 74 PC checks
against a simulated keyboard, mouse and wireless receiver
(`tests/host/test_hid.c`). The host driver (`usb_host.c`, on HAL_HCD), the port
logic (`usb_port.c`) and the rev 0.2 hardware are compile-checked and
reviewed against the datasheets, but **nothing has run on real hardware
yet**. The bench checklist in section 9 is still to be done.

---

## 1. Why USB, and not a Bluetooth keyboard

The first idea was a Bluetooth keyboard, since the device already has a
Bluetooth module. It cannot work:

* To use a keyboard, the device must be the **HID host**: the side that
  connects to the keyboard and receives its key reports.
* The FSC-BT1036C can only be the other side, a **HID device**. Its HID
  commands (AT command set, section 3.7, PDF pp. 43–45:
  `AT+HIDCONN`, `AT+HIDSEND` "Send HID Keyboard Report", `AT+HIDCMD`) make the
  module *act as* a keyboard towards a phone. None of them receive key
  presses from a keyboard.
* The module is used for the headset (A2DP / HFP) and the phone / watch
  (BLE), so a second Bluetooth chip would be needed. That is more cost,
  more power and a much bigger job.

The STM32 itself (F429 on the PCB, F407 on the Discovery board) can be a **USB host**: its OTG_FS controller has a host
mode (RM0090 chapter 34; host initialization 34.17.2, PDF p. 1324).
Every USB keyboard and mouse, including the small receiver of most wireless
sets, speaks the same simple USB HID protocol. That is the route taken here.

![Who does what](images/usbkb_system.svg)

---

## 2. Using it

**What you need**

| Board | Adapter | Plug the keyboard into |
|---|---|---|
| PCB (rev 0.2, USB-C) | a **USB-C OTG adapter**: USB-C plug → USB-A socket. Any adapter sold for phones works: inside it is a 5.1 kΩ resistor from CC to GND, which tells the port "a device is plugged in, please give it 5 V". | the adapter's USB-A socket |
| Discovery (STM32F407G-DISC1) | a **micro-USB OTG adapter** (micro-B plug → USB-A socket); inside, the ID pin is tied to GND | CN5 (the micro-USB socket at the bottom), with the board powered over CN1 |

Things that work:
* a wired USB keyboard;
* a wired USB mouse;
* the receiver of a wireless keyboard + mouse set (one receiver with both
  is fine);
* a keyboard with a built-in touchpad that is reported as a mouse.

Things that do **not** work:
* Bluetooth keyboards (section 1);
* anything behind a USB hub, including keyboards with a built-in hub or
  USB socket;
* a USB drive or a second device on the adapter.

**Steps**

1. Settings → **USB keyboard** must be *on* (the default; setting
   `usb_keys`).
2. Plug the adapter with the keyboard into the USB port.
3. After about half a second the display shows **"Keyboard ready"**,
   **"Mouse ready"** or **"Keyboard + mouse ready"**.
4. Use the keys in [section 7](#7-key-map). The device's own buttons keep
   working at the same time.
5. Unplug: **"Keyboard / mouse removed"**.

**While a keyboard is plugged in:**
* the battery powers the keyboard, so it does **not charge** (one USB port);
* the **USB drive is off** (the port is busy with the keyboard).

A typical wired keyboard draws 20–100 mA at 5 V; a backlit one can draw
more. Example: a 50 mA keyboard takes about 50 mA × 5 V / (3.7 V × 0.9) ≈
**75 mA from the battery**, assuming the boost converter is 90 % efficient
(the value the TPS61023 datasheet suggests for most applications, 8.2.2.2,
PDF p. 13; not measured here). That is a noticeable extra load on the
1000 mAh battery: unplug the keyboard when it is not needed.

---

## 3. Hardware and safety

### 3.1 The problem with the rev 0.1 board

Rev 0.1 of the PCB could only be a USB **device**:
* R6 / R7 (5.1 kΩ from CC1 / CC2 to GND) said "I am a sink";
* the MCP73831 charger was fed from VBUS;
* nothing could put 5 V **onto** VBUS.

A keyboard needs three things that board could not give:
1. **5 V** on VBUS, generated from the battery.
2. **Rp** on CC instead of Rd, so that a USB-C adapter sees a power source.
3. **D+/D−** with the STM32 in host mode. The data lines are already there,
   the same pins as for the USB drive.

### 3.2 Rev 0.2 additions

![USB host sheet](../hardware/drawings/schematic_usb_host.svg)

| Part | What it does | Source |
|---|---|---|
| **U10 TUSB320** (TI, X2QFN-12) | USB-C CC logic. Replaces R6 / R7. PORT pin open = dual-role (DRP): it toggles between Rd (sink) and Rp (source). It reports "attached as DFP" (we are host) on its **ID** pin and in register 0x09. I2C address 0x60 (ADDR to GND). | `TUSB320_datasheet.pdf`: pins p. 4, EN_N / shutdown 7.4.4 p. 15, dead battery 7.4.3 p. 14, registers pp. 16–19 |
| **U11 TPS61023** (TI) + **L1** 1 µH | Boost converter: battery (3.0–4.2 V) → 4.95 V. Feedback R40 = 732 k / R41 = 100 k: V<sub>OUT</sub> = 0.595 V × (1 + 732/100) = 4.95 V. Values, inductor and capacitors as in the datasheet's typical application. When off, its output is disconnected from the battery. | `TPS61023_datasheet.pdf`: fig. 8-1, inductor table 8-2 p. 14, t<sub>SS</sub> p. 5 |
| **U12 STMPS2141** (ST, SOT23-5) | 5 V switch to VBUS. Rated 0.5 A; it limits the current at 0.6–1.0 A and pulls FAULT low. When off it blocks reverse current, so a computer's VBUS cannot flow back into the boost. | `STMPS2141_datasheet.pdf`: pins table 2 p. 8, reverse blocking 3.4 p. 10, FAULT blanking p. 9, current limit table p. 14 |
| **Q2 AO3400A**, **Q3 2N7002** | Charger enable. The MCP73831 PROG resistor R5 goes to GND through Q2. VBUS turns Q2 on through R42, so charging works as before. CHG_DIS high turns Q3 on, which pulls Q2's gate low: PROG is left open and the **charger is off**. | `MCP73831_datasheet.pdf` p. 13 ("If the PROG pin is open or floating, the MCP73831/2 are disabled"); `2N7002_datasheet.pdf`; `AO3400A_datasheet.pdf` |

Why the charger must be off in host mode: the charger is fed from VBUS. With
our own 5 V on VBUS it would charge the battery from the battery, through the
boost, and only waste energy and heat.

### 3.3 New MCU pins (PCB)

All on port D, all on pins that were unused in rev 0.1 (`board/board.h`,
`hardware/pinout.csv`).

| Pin | Net | Reset / MCU-off state (pull) | Active |
|---|---|---|---|
| PD1 | TC_INT | 200 k pull-up | low = CC state changed (not used yet; polled instead) |
| PD2 | VBUS_OUT_EN | R43 100 k pull-**up** → switch off | low = 5 V to the port |
| PD3 | BOOST_EN | R44 100 k pull-**down** → boost off | high = boost on |
| PD4 | CHG_DIS | R46 100 k pull-down → charger on | high = charger off |
| PD5 | OTG_OC | R45 10 k pull-up | low = over-current |
| PD6 | TC_EN | TUSB320 internal pull-up → shutdown, Rd only | low = TUSB320 on (DRP) |
| PD7 | TC_ID | 200 k pull-up | low = we are the host |

### 3.4 Safety rules, and how each is met

![Roles and 5 V sequence](images/usbkb_roles.svg)

1. **MCU off, in reset, or crashed = the old board.** Every pull resistor in
   the table above holds the safe state:
   * TUSB320 in shutdown, which keeps Rd on CC (datasheet 7.4.4, p. 15);
   * boost off, 5 V switch off, charger on.

   A charger or computer works exactly as with rev 0.1.
2. **Never drive 5 V against someone else's 5 V.** The TUSB320 is enabled
   only while VBUS is absent (`tc_poll()`). The 5 V is switched on only if
   VBUS was absent when the host role started (`usb_port_ext_vbus()`). The
   STMPS2141 blocks reverse current when it is off.
3. **Charger off before the boost goes on, and back on after.** The order is
   in `power_5v()` / `power_step()`:
   * on: CHG_DIS high and BOOST_EN high, then VBUS_OUT_EN low 5 ms later
     (the boost's soft start is 0.7 ms);
   * off: all three at once.
4. **Over-current switches everything off.** If FAULT is low for 10 ms
   (ignored for the first 30 ms after switching on, because of the inrush
   current into the keyboard's capacitors), the port goes to
   `USBP_FAULT`:
   * the 5 V is switched off;
   * the display shows "USB: too much current, 5 V off";
   * the port stays off until the adapter is unplugged.

   The STMPS2141 already limits the current by itself and filters short
   load spikes (under 10 ms typical, datasheet p. 9).
5. **No surprise USB drive on our own 5 V.** After the 5 V goes off, the
   VBUS sense divider still sees the voltage falling for a while. The USB
   drive is held off for 500 ms so it does not start on that.

### 3.5 Discovery board (no hardware change)

The STM32F407G-DISC1 already has a complete host port on CN5 (MB997 E01
schematic sheet 6 "USB_OTG_FS", PDF p. 6):

* PA10 = OTG_FS_ID: low when an OTG adapter is plugged in (it ties ID to
  GND).
* PC0 drives the board's own STMPS2141 (U6): low = 5 V on CN5. Its 5 V comes
  from the board supply, so power the board through CN1 (ST-LINK USB).
* PD5 = its FAULT output (R51 47 k pull-up), which also lights the red LED
  LD8.

`BOARD_DISCOVERY=1` uses these pins (`board/board.h`); there are no TUSB320,
boost or charger pins.

---

## 4. Software layers

```
app.c            poll_usb_input(): events -> virtual buttons / knob / actions   (section 7)
  |
usb_port.c       role: DEVICE (USB drive) / HOST / FAULT, 5 V, TUSB320            (section 3)
  |                \
usb_hid.c        enumeration, report parsing,     usb_otg.c + usb_msc.c: USB drive
  |              key / button / wheel events       (docs/usb_drive.md)
usb_host.c       OTG_FS host on HAL_HCD: port reset timing, channels, control and interrupt transfers
```

* **The OTG interrupt moves the packets, the main loop does the rest.**
  `HAL_HCD` works only through its interrupt handler, so the OTG interrupt
  is on in host mode (priority 6, below audio and Bluetooth). It runs the
  channels and stores each transfer's result; the main loop starts transfers
  and reads the results (`usb_port_poll()` every pass, `poll_usb_input()`
  every 2 ms). Each interrupt is short (a few bytes of a keyboard report),
  and the main loop masks it while it calls the HAL. The earlier
  register-level driver kept the interrupt off and polled everything
  ([design decision D6](design_decisions.md#d6-drivers-on-the-stm32cube-hal)).
* **`usb_hid.c` is portable C.** It talks to the hardware only through the
  small transfer API in `usb_hid.h` (`usbh_ctrl_start/poll`,
  `usbh_intr_open/start/poll`, `usbh_xfer_abort`). `usb_host.c` implements it
  on the STM32. `tests/host/test_hid.c` implements it with a fake device on
  the PC, which is how the 74 checks run.
* **Memory:** about +17.5 KB flash, +0.7 KB SRAM, +0.4 KB CCM (PCB build:
  225,576 / 129,537 / 39,484 bytes, measured with the register-level driver;
  the HAL's HCD handle now shares a 1.2 KB union in CCM with the device
  driver's PCD handle). The descriptor buffer (256 B) and the
  two report buffers (2 × 64 B) are in CCM; the USB core never touches them
  by DMA, because the FIFOs are read by the CPU.

---

## 5. The host driver (`usb_host.c`) and enumeration

![From plug-in to the first key press](images/usbkb_enum.svg)

### 5.1 Starting the core in host mode (`usbh_start()`)

The same OTG_FS core runs the USB drive in device mode (see
[usb_drive.md section 4.3](usb_drive.md#43-start-up-sequence-core_start--30-ms--core_init)).
`usb_host.c` drives it through ST's HCD driver (`stm32f4xx_hal_hcd.c`, core
layer `stm32f4xx_ll_usb.c`). For host mode `usbh_start()`:
1. switches the OTG_FS clock on and resets the whole peripheral (RCC);
2. puts PA11 / PA12 on AF10;
3. selects the internal PHY and forces host mode (`GUSBCFG.PHYSEL`,
   `FHMOD`), a direct register write as in device mode: no HAL call selects
   the mode without busy-waiting 25 ms for it;
4. waits 30 ms without blocking (`PH_MODE_WAIT`, ended by `usbh_port_poll()`);
5. then `host_init()` calls `HAL_HCD_Init()` (core soft reset, transceiver
   on, `NOVBUSSENS`, host mode, FIFO sizes, channel and global interrupt
   masks), sets the 48 MHz PHY clock (`USB_InitFSLSPClkSel()`, core layer),
   masks the SOF interrupt (it would fire every 1 ms and is not needed),
   enables the OTG interrupt at priority 6 and calls `HAL_HCD_Start()`.

| Register | Value | Set by | Why |
|---|---|---|---|
| `HCFG.FSLSPCS` | 1 (48 MHz PHY clock), 2 (6 MHz) for low speed | `host_init()`; the HAL switches it when a port is enabled, and back to 48 MHz on disconnect | RM0090 HCFG, PDF p. 1280 |
| `HFIR` | 48000, or 6000 for low speed | same | one frame = 1 ms at the PHY clock (HFIR, p. 1280) |
| `GRXFSIZ` | 128 words | `HAL_HCD_Init()` | received data |
| `HNPTXFSIZ` | 96 words | `HAL_HCD_Init()` | SETUP and OUT data |
| `HPTXFSIZ` | 64 words | `HAL_HCD_Init()` | periodic OUT (unused, but must not overlap) |
| `HPRT.PPWR` | 1 | `HAL_HCD_Start()` | port power (the 5 V itself is switched by `usb_port.c`) |

The FIFO RAM is 1.25 KB = 320 words; 288 are used. This is the HAL's fixed
split for OTG_FS (the HAL has no call to change it); the register-level
driver used 128 / 64 / 64 words.

### 5.2 Port: attach, reset, speed (`usbh_port_poll()`)

| Step | Time | Source |
|---|---|---|
| connect seen (`HAL_HCD_Connect_Callback()`, from `HPRT.PCDET`) → debounce | 100 ms | USB 2.0 7.1.7.3, T<sub>ATTDB</sub> (PDF p. 178) |
| port reset (`HPRT.PRST` = 1) | 60 ms | USB 2.0 7.1.7.5: a root port drives reset at least 50 ms (T<sub>DRSTR</sub>, PDF p. 181) |
| wait for the port to be enabled (`HAL_HCD_PortEnabled_Callback()`, from `HPRT.PENCHNG`), speed from `HAL_HCD_GetCurrentSpeed()` | | RM0090 HPRT, PDF p. 1283 |
| low speed: the HAL has just switched the PHY clock to 6 MHz; the driver resets the port again | | RM0090 34.17.2 host initialization, step 11, PDF p. 1324 |
| reset recovery | 20 ms | USB 2.0 T<sub>RSTRCY</sub> = 10 ms (PDF p. 179) |

Keyboards and simple mice are usually **low speed** (1.5 Mbit/s). Wireless
receivers and gaming devices are often full speed (12 Mbit/s). Both work.
After more than 3 failed resets the port gives up until the device is
unplugged.

**The port reset is still done by the driver.** `HAL_HCD_ResetPort()` writes
the same bit but busy-waits about 110 ms (100 ms + 10 ms) in between, far too
long for the main loop while audio plays. So `port_reset_bit()` writes
`HPRT.PRST` itself (with the OTG interrupt masked, because the HAL's port
handler writes `HPRT` too) and `usbh_port_poll()` times the 60 ms without
blocking.

`HPRT` has four write-1-to-clear bits (`PENA`, `PCDET`, `PENCHNG`,
`POCCHNG`). A careless read-modify-write would clear them, and writing 1 to
`PENA` even **disables the port**. `port_reset_bit()` masks them out
(`HPRT_W1C`).

### 5.3 Channels and transfers

The core has 8 host channels; 4 are used.

| Channel | Use |
|---|---|
| 0 | control OUT: SETUP stage, OUT status stage |
| 1 | control IN: data stage, IN status stage |
| 2, 3 | interrupt IN: the two report pipes (keyboard, mouse) |

**Interrupt-driven.** `HAL_HCD` works only through its interrupt handler,
so in host mode the OTG interrupt is on (priority 6, below the audio DMA
and the Bluetooth UART). The register-level driver kept it off and polled
everything. The work is split like this:

* **Main loop** (`usb_host.c`, called by `usb_hid.c`): `ch_start()` stores the
  channel parameters in the HAL handle and calls `HAL_HCD_HC_Init()` (`HCCHAR`:
  device address, endpoint, direction, type, MPS; channel interrupt masks)
  and `HAL_HCD_HC_SubmitRequest()` (`HCTSIZ`: bytes, packets, PID; `ODDFRM`
  for interrupt channels, so the transfer goes out in the next frame;
  `CHENA`; OUT data into the FIFO). `ch_poll()` later reads the result.
  Every HAL call from the main loop runs with the OTG interrupt masked.
* **Interrupt** (`HAL_HCD_IRQHandler()`; its `HCD_HC_IN_IRQHandler` /
  `HCD_HC_OUT_IRQHandler` implement the pseudo-code of RM0090 34.17.4,
  PDF pp. 1325–1336): reads IN data from the RX FIFO, re-enables the channel
  after each full packet (fig. 399, p. 1331), halts it after `XFRC`, NAK,
  STALL or an error, and calls `HAL_HCD_HC_NotifyURBChange_Callback()`, which
  stores the result for `ch_poll()`.

The rules:
* **NAK** ("nothing yet"):
  * control IN: the HAL enables the channel again by itself; the driver
    stops it after the stage's time limit of 600 ms (a device may NAK for up
    to 500 ms, USB 2.0 9.2.6.4);
  * control OUT (SETUP, status): the HAL halts and reports "not ready"; the
    driver sends the same packet again until the time limit;
  * interrupt IN: reported as `UH_NAK`, meaning the keyboard has nothing new.
* **Stopping** a channel for good (time limit, abort): `ch_kill()` marks the
  channel halted in the HAL handle and leaves only `CHH` unmasked in
  `HCINTMSK` (a direct write: no HAL call for that mask), then calls
  `HAL_HCD_HC_Halt()` (`CHDIS` + `CHENA`). Without that, the HAL's handler
  would restart the channel when `CHH` arrives. The driver then waits up to
  20 ms for `HCCHAR.CHENA` to clear (read directly: the HAL has no call that
  returns it).
* **Data toggle:** SETUP uses PID SETUP. Data and status stages start with
  DATA1. Interrupt pipes start with DATA0 after SET_CONFIGURATION (USB 2.0
  9.1.1.5, PDF p. 271); the HAL flips the toggle after every report and not
  on a NAK.
* **Errors:** the HAL retries a control transfer after a transaction error
  3 times, then reports an error. For an OUT packet the driver puts the data
  back into the FIFO for each retry (`USB_WritePacket()`), because the HAL
  does not. On an interrupt pipe an error is reported at once (the next
  poll is a new try anyway). Errors and STALL end the transfer with
  `UH_ERR` / `UH_STALL`; `usbh_errors()` counts the errors for the console.

### 5.4 Enumeration (`usb_hid.c`, state machine)

| Step | Request | What we learn / check | USB 2.0 |
|---|---|---|---|
| 1 | GET_DESCRIPTOR device, 8 bytes, address 0 | `bMaxPacketSize0` (byte 7) | table 9-8, PDF p. 290 |
| 2 | SET_ADDRESS 1, then 10 ms | the device needs 2 ms (9.2.6.3, PDF p. 274) | |
| 3 | GET_DESCRIPTOR device, 18 bytes | VID, PID; class 9 = **hub → refused** | |
| 4 | GET_DESCRIPTOR configuration, 9 bytes, then `wTotalLength` (max 256) | interfaces, HID descriptors, endpoints | tables 9-10, 9-12, 9-13, PDF pp. 293–297 |
| 5 | pick up to 2 HID interfaces: boot keyboard first, then boot mouse, then other HID interfaces tried as mice | each needs an interrupt IN endpoint | HID 1.11 4.2, 4.3 (PDF pp. 18–19) |
| 6 | SET_CONFIGURATION | | |
| 7a | keyboard: SET_PROTOCOL 0 (boot), SET_IDLE 0 | fixed 8-byte reports; reports only on change | HID 1.11 7.2, PDF pp. 60–64 |
| 7b | mouse: GET_DESCRIPTOR report (type 0x22), parse it, SET_PROTOCOL 1 (report) if it is a boot mouse, SET_IDLE 0 | where buttons, X, Y, wheel are | HID 1.11 7.1.1, PDF p. 59 |

* A failing step is tried 3 times, 20 ms apart.
* STALL on SET_PROTOCOL or SET_IDLE is accepted, because many devices do
  not support them.
* If a mouse's report descriptor cannot be parsed, a boot mouse falls back
  to the fixed 3-byte boot format with SET_PROTOCOL 0.

**Why keyboards use the boot protocol.** Every keyboard that works in a PC's
BIOS must support it. Its report is always the same 8 bytes (HID 1.11
appendix B.1, PDF p. 69), so no report descriptor parser is needed for
keyboards.

**Why mice use their own report format.** The boot mouse report has no
wheel (appendix B.2, PDF p. 71). The real report includes it, but its layout
differs from mouse to mouse, so it is read from the report descriptor.

### 5.5 Running

* Each pipe is polled every max(`bInterval`, 2) ms.
* After 25 errors in a row a pipe is dropped. When all pipes are gone, the
  state becomes "failed" with **"device stopped answering"**.
* Unplugging is reported by the HAL (`HAL_HCD_Disconnect_Callback()`,
  from `GINTSTS.DISCINT`): `hid_detach()` runs,
  every virtual button is released, and "Keyboard / mouse removed" is shown.

---

## 6. Reports

![Report layouts](images/usbkb_reports.svg)

### 6.1 Keyboard

* **Report:** byte 0 = modifier bits, byte 1 = reserved, bytes 2–7 = up to
  six key codes (HID 1.11 B.1, PDF p. 69). The codes are the "Keyboard /
  Keypad" usages (HID Usage Tables 1.5, page 0x07, PDF pp. 90–92). They
  name the **key position**, not the letter: on a French AZERTY keyboard
  the key labelled "A" sends the code for "Q". The letter keys in section 7
  are US key positions.
* **Events:** `usb_hid.c` compares each report with the previous one:
  * a code that is new → `HID_EV_KEY_DOWN`;
  * a code that is gone → `HID_EV_KEY_UP`.

  Six times `01` (ErrorRollOver, too many keys pressed) is ignored.
* **Auto-repeat:** the newest key held repeats like on a PC, first after
  500 ms, then every 80 ms (`HID_EV_KEY_REPEAT`). The keyboard itself sends
  nothing while a key is held (SET_IDLE 0), so the repeat is timed here.

### 6.2 Mouse

`hid_parse_mouse()` walks the report descriptor's items (HID 1.11 6.2.2,
PDF pp. 33–52) and records:
* the report ID;
* the bit position of buttons 1–5;
* X, Y and wheel position and size.

It understands Usage Page / Usage / Usage Min-Max, Report Size / Count /
ID, Input, and Push / Pop. Generic Desktop usages are X 0x30, Y 0x31 and
Wheel 0x38 (Usage Tables, PDF p. 33).

**Events:**
* a button changes → `HID_EV_BTN_DOWN` / `HID_EV_BTN_UP`;
* the wheel moves → `HID_EV_WHEEL` with the count, clamped to ±127.

X / Y movement is ignored, because the OLED has no pointer.

**Wireless receivers** usually present a keyboard and a mouse (two
interfaces) and use report IDs, for example ID 2 for the mouse. The test
receiver in `test_hid.c` has 16 buttons, 12-bit X / Y, a wheel and a
horizontal "pan" field, like common receivers.

---

## 7. Key map

![Keyboard and mouse controls](images/usbkb_keymap.svg)

Keys and mouse buttons fall into two groups:

* **Device button keys** (yellow in the picture). They stand for one of the
  device's buttons and go through their own click detector, so *click*,
  *double click* and *hold* mean exactly what they mean on that button (see
  [user_manual.md section 2](user_manual.md#2-buttons)). Space is PLAY, so a
  double tap on Space is **stop**, and holding it about 2 s powers off. A
  single click acts after the double-click time (Settings → *2x click ms*,
  350 ms by default), because the detector has to wait and see whether a
  second click follows.
* **Direct keys** (blue). They act at once and repeat while held.

| Key | Player screen | Menus and lists |
|---|---|---|
| **Space** | PLAY: play / pause; double = stop; triple = practice | PLAY: select |
| **Enter** (also keypad) | PLAY | OK |
| **Esc**, **Backspace** | MENU: menu; double = bookmark | back |
| **M** | MENU | MENU |
| **Left / Right** | PREV / NEXT: phrase; double = file; hold = rewind / forward | change the value (like turning the knob) |
| **Shift + Left / Right** | jump back / forward `skip_s` seconds | |
| **Up / Down** | speed + / − (on the practice result: choose a wrong part) | move |
| **[** / **]** | speed − / + | |
| **1** | normal speed (1.00×) | |
| **−** / **=** (also keypad − / +) | volume − / + (steps of 5) | volume |
| **PgUp / PgDn** | previous / next file | |
| **Home** | back to the start of the file | |
| **P** | PRACTICE: start / stop practice; double = A-B; hold = voice memo | PRACTICE |
| **A** | A-B repeat | |
| **R** | record | |
| **S** | stop | |
| **K** | bookmark | |
| **G** | gap mode on / off | |
| **B** | BT: reconnect; double = quality ↔ voice; hold = pairing | BT |
| **Tab** | knob push: speed ↔ volume; hold = **lock / unlock** | knob push |
| mouse **left** | PLAY | PLAY |
| mouse **right** | MENU | MENU |
| mouse **middle** (wheel click) | PRACTICE | PRACTICE |
| mouse **back / forward** (buttons 4 / 5) | PREV / NEXT | PREV / NEXT |
| mouse **wheel** | the knob: speed or volume (up = faster / louder) | move (up = up the list) |

On the practice screen the device-button keys follow the practice table in
the user manual. The direct keys that need the player (PgUp, Home, S, R, …)
do nothing there.

When the controls are locked (Tab or the knob held), direct keys show
"Locked: hold Tab or the knob" and do nothing. Device-button keys behave like
the locked buttons.

Keys not in the table are ignored. Special keys are not read:
* Caps Lock and Num Lock lights stay off, because no LED report is sent;
* media keys (volume, play) live in a separate "consumer" interface, which
  is not read (section 11).

---

## 8. Settings, messages and console

**Setting:** `usb_keys` (Settings → *USB keyboard*, on / off, default on;
`config.ini` key `usb_keys`, 0 / 1). Off means:
* the port never becomes host;
* on the PCB, the TUSB320 stays in shutdown (Rd only, exactly like
  rev 0.1).

**Messages on the display**

| Message | Meaning |
|---|---|
| Keyboard ready / Mouse ready / Keyboard + mouse ready | enumeration finished, keys work |
| Keyboard / mouse removed | unplugged |
| USB: device does not answer | no reply to the first request: dead device, bad cable or adapter |
| USB: device refused setup | a later enumeration step failed 3 times |
| USB: short device descriptor / short config descriptor / bad config descriptor | the device sent broken descriptors |
| USB: USB hubs are not supported | a hub, or a keyboard with a built-in hub |
| USB: not a keyboard or mouse | e.g. a USB drive, a game pad without a mouse interface, a headset |
| USB: no keyboard or mouse | HID interfaces found, but none could be set up |
| USB: device stopped answering | 25 errors in a row on every pipe while running |
| USB: too much current, 5 V off | over-current; unplug the adapter to reset |

**Console** (USB-serial, [user_manual.md](user_manual.md#serial-console)): `status` prints a
`usbhost:` line, for example:

```
usbhost: role HOST  tc on (DRP)  port ready LS  dev 046D:C31C ready kbd 1 mouse 0  reports 42  errors 0
```

| Field | Values |
|---|---|
| role | `device`, `HOST`, `FAULT (over-current)`; `(ext 5V)` = VBUS came from elsewhere |
| tc (PCB) | `off (Rd only)`, `starting`, `on (DRP)`, `MISSING` (no answer at 0x60) |
| port | `off`, `waiting` (nothing attached yet), `ready`; then `LS` / `FS` |
| dev | VID:PID, then `none` / `enumerating` / `ready` / `failed` |
| reports | reports received; it should grow as you type |
| errors | transfer errors since start |
| last text | the failure message, if any |

The log (`LOGI`) also records every state change, with VID:PID.

---

## 9. Bench checks (to do: nothing below has been run yet)

Discovery board first: it needs no new hardware.

| # | Check | Expected |
|---|---|---|
| 1 | Discovery, OTG adapter + wired keyboard in CN5, board powered over CN1 | "Keyboard ready" within 1 s; `status`: `role HOST`, `port ready LS`, `kbd 1` |
| 2 | Type | `reports` grows; every key in section 7 does what the table says, both on the player and in the menu |
| 3 | Space: single, double, hold | play / pause, stop, power off. Compare with the PLAY button |
| 4 | Hold Right, then Up | Right: fast-forward while held. Up: speed keeps rising every 80 ms after 0.5 s |
| 5 | Wired mouse; then a wireless set receiver | buttons, wheel. Receiver: "Keyboard + mouse ready" |
| 6 | Unplug and replug 20 times, also while typing | always "removed" / "ready", no hang, no stuck key |
| 7 | USB hub, USB drive, a phone | refused with the matching message; the device keeps running |
| 8 | Over-current: a 5 Ω / 5 W resistor across VBUS–GND through the adapter (1 A) | LD8 red, "too much current", 5 V off; normal after unplugging |
| 9 | Discovery: micro-B cable to a computer instead | USB drive works as before |
| 10 | PCB: MCU held in reset (BOOT/RESET), charger on the USB-C port | charges (CHG_STAT low): the TUSB320 in shutdown shows Rd |
| 11 | PCB: power on, nothing plugged | log "TUSB320 on (dual role)"; `tc on (DRP)` |
| 12 | PCB: adapter alone, no keyboard | J5 VBUS 4.8–5.0 V; CHG_STAT high (not charging) |
| 13 | PCB: keyboard | as 1–6; battery current with and without the keyboard (expect +~75 mA for a 50 mA keyboard) |
| 14 | PCB: computer on the port | USB drive as before; `tc off (Rd only)` while VBUS is present |
| 15 | PCB: setting *USB keyboard* off, adapter + keyboard | nothing happens, no 5 V |
| 16 | PCB: scope on VBUS when switching on | a clean rise, no overshoot above 5.25 V, no FAULT during inrush |

Record the results in [testing.md](testing.md) (bring-up step 28).

---

## 10. Troubleshooting

| Symptom | Check |
|---|---|
| Nothing at all when plugging in | Setting *USB keyboard* on? `status`: is `role` still `device`? Discovery: is the adapter an OTG one (ID to GND)? Some "USB-C to A" adapters are for the other direction (A plug → C socket). PCB: `tc` must be `on (DRP)`; `MISSING` = the TUSB320 does not answer on I2C (solder joints, address pin) |
| `role HOST`, `port waiting` | no D+/D− pull-up seen: no power on VBUS (measure), dead device, or a charge-only adapter without data lines |
| "device does not answer" | try another keyboard; a full-speed device with a long cable; reset timing (section 5.2) |
| "device refused setup" | look at the log for the step; some devices dislike SET_IDLE (a STALL there is already accepted) |
| Keys work, the mouse wheel does not | the report descriptor parser did not find the wheel (unusual layout); log the descriptor (section 12) |
| Wrong letters for A, R, S, … | non-US layout: the codes are key positions (section 6.1) |
| Single Space acts late | that is the double-click wait; lower *2x click ms* if needed |
| "too much current" | the device draws more than 0.6–1.0 A, or there is a short. Backlit keyboards with USB hubs are a common cause |
| Battery drains fast | the keyboard's own draw ×1.5 from the battery (section 2) |
| USB drive does not start right after unplugging the keyboard | it is held off for 500 ms; replug the computer cable after that |

---

## 11. Limits

* **Not tested on hardware yet** (section 9).
* **No hubs**: one device per port. Supporting hubs means split
  transactions for low-speed devices behind them (`HCSPLT`, `LSDEV`) and the
  hub class: a big step.
* **At most 2 pipes**: keyboard + mouse. A third interface (for example
  media keys) is ignored.
* **No media / consumer keys** (Usage Page 0x0C), **no keyboard LEDs** (no
  SET_REPORT output), **no X / Y pointer use**.
* **No USB drive and no charging** while a keyboard is plugged in (one
  port). Powered OTG "Y" cables are not supported. The firmware only makes
  sure it never adds its own 5 V when VBUS is already present.
* **Key positions are US layout** (section 6.1).
* **`bMaxPower` is not checked.** A device asking for more than the port
  can give is stopped by the current limit only.

---

## 12. Changing the code

* **Change a key:** edit `hid_key()` in `app/app.c`. Key codes are the
  `HID_KEY_*` constants in `drv/usb_hid.h` (letters with
  `HID_KEY_LETTER('x')`); add a new constant from the Usage Tables, PDF
  pp. 90–92. If a key should behave like a device button, map it to an
  `HB_*` in the first `switch`. Update the comment above it, this guide's
  section 7, `diagram_usbkb_keymap()` in `tools/docs/gen_pictures.py`, and
  the user manual.
* **Mouse buttons:** `k_mouse_hb[]` in `on_hid_event()`.
* **A new device type** (e.g. a game pad, consumer keys):
  1. add a parser next to `hid_parse_mouse()`;
  2. choose the interface in the S_CFG step;
  3. emit new event types;
  4. add a fake device and checks in `tests/host/test_hid.c` first.
* **Debugging enumeration:** add a `LOGI` with `s_cbuf` after the
  descriptor steps in `usb_hid.c`. Keep it out of the 2 ms polling path.
* **Run the tests:** `tests/host/build.ps1` (all PC tests, including HID),
  then `tests/target/compile_check.ps1` for both boards. See
  [testing.md](testing.md).
* **Rules:**
  * keep `usb_hid.c` free of register access, so the PC tests keep covering
    it;
  * never block in `usb_port.c` (the audio runs in the same loop);
  * keep the safe pin defaults (section 3.4).

---

## 13. Sources

All in [`datasheets/`](datasheets/), checksummed in `datasheets/SHA256SUMS`,
with download URLs in [`datasheets/README.md`](datasheets/README.md), except
the ST documents for the STM32 (RM0090, the STM32F429 / STM32F407 datasheets,
UM1472, MB997, AN4879): those are not in the repository; download them from
the links in that README.

| File | What it is | Used in sections |
|---|---|---|
| `FSC-BT1036_AT_command_set_r6.2.pdf` | Feasycom AT commands r6.2, section 3.7 HID (pp. 43–45) | 1 |
| `RM0090_STM32F407_reference_manual.pdf` | ST RM0090 rev 23, chapter 34 OTG_FS: host registers (pp. 1274–1289), host initialization and programming model 34.17.2–34.17.4 (pp. 1324–1336) | 1, 5 |
| `USB_2.0_specification.pdf` | USB 2.0: 7.1.7 timing (pp. 178–181), chapter 9 requests and descriptors (pp. 271–297) | 5 |
| `USB_HID_1.11_specification.pdf` | HID 1.11: report descriptor items 6.2.2 (pp. 33–52), class requests 7.2 (pp. 60–64), boot reports appendix B (pp. 69–71) | 5, 6 |
| `USB_HID_Usage_Tables_1.5.pdf` | HID Usage Tables 1.5: Generic Desktop (p. 33), Keyboard / Keypad (pp. 90–92) | 6, 7, 12 |
| `USB_OTG_and_Embedded_Host_supplement_2.0.pdf` | OTG 2.0: ID pin, Micro-A plug = ID FALSE (pp. 13, 24) | 2, 3.5 |
| `TUSB320_datasheet.pdf` | TI TUSB320: pins (p. 4), dead battery (7.4.3, p. 14), shutdown (7.4.4, p. 15), registers (pp. 16–19), t<sub>I2C_EN</sub> (p. 7) | 3 |
| `TPS61023_datasheet.pdf` | TI TPS61023 boost: typical application fig. 8-1, inductor table 8-2 (p. 14), soft start (p. 5) | 3 |
| `STMPS2141_datasheet.pdf` | ST STMPS2141: pins (p. 8), FAULT (p. 9), reverse blocking 3.4 (p. 10), current limit (p. 14) | 3 |
| `MCP73831_datasheet.pdf` | Microchip MCP73831: PROG open = charger off (p. 13) | 3 |
| `2N7002_datasheet.pdf` | onsemi NDS7002A / 2N7002 (Q3) | 3 |
| `AO3400A_datasheet.pdf` | AOS AO3400A (Q2) | 3 |
| `MB997_STM32F407G-DISC1_schematic_E01.pdf` | Discovery schematic, sheet 6 USB_OTG_FS (PA10 ID, PC0, PD5, LD8) | 3.5 |
| `UM1472_STM32F407G-DISC1_user_manual.pdf` | Discovery user manual, USB OTG section | 3.5 |
