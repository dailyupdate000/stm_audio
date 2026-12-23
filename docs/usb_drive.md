English | [简体中文](usb_drive.zh-CN.md)

# USB drive (mass storage) and the STM32 OTG_FS peripheral

This guide covers the USB drive feature from the plug to the register. Plug
the device into a computer and the microSD card appears as a normal USB drive,
so audio files can be copied from a laptop without taking the card out.

It is written for a developer who will build, debug or change the feature,
possibly **offline**. Every standard and datasheet it relies on is in
[`datasheets/`](datasheets/) as the original PDF. References give the file,
the section and the **PDF page** (the page number your PDF viewer shows),
so you can jump straight there. The list is in [section 13](#13-sources).

| If you want to... | read |
|---|---|
| use the feature | [user_manual.md](user_manual.md#usb-drive) (short), or section 1 here |
| understand the design | sections 2–3 |
| debug enumeration / the register driver | sections 4–6 and 11 |
| debug file copying / SCSI errors | sections 7–8 and 11 |
| change the PCB | section 10 and [`../hardware/README.md`](../hardware/README.md) |
| change the code safely | section 12 |

Status: the protocol layers pass 67 host-side checks (`tests/host/test_usb.c`).
The register driver is compile-checked for both boards. **Nothing has run on
hardware yet**: speeds below are estimates, and the hardware checklist step 27
in [testing.md](testing.md) is still to be done.

---

## 1. What the user sees

1. The device is switched on. A USB **data** cable goes to the computer
   (PCB: USB-C; Discovery: micro-USB **CN5**, not the ST-LINK socket).
2. After about 1 s the computer has enumerated the device. The firmware
   stops playback, practice or recording, saves the position and settings,
   unmounts the card, vibrates once and shows the **USB drive** screen.
3. The computer mounts the drive ("AudioBuddy SD card"). No driver is needed:
   Windows, macOS, Linux and Android all have the class driver built in.
4. The user ejects the drive on the computer. The firmware takes the card
   back, mounts it, reopens the last file (paused) and shows *Ejected*.

![USB drive screen](images/screen_usb.svg)

The other ways out: unplug the cable (*USB unplugged*), hold **MENU**
(USB stays off until the cable is unplugged), set `usb_drive = 0`, or the
computer stops talking to the device for 3 s (*USB stopped*). A wall
charger never configures the device, so charging alone never interrupts
playback.

## 2. Words used here

| Term | Meaning |
|---|---|
| **OTG_FS** | "USB on-the-go full-speed", the STM32's built-in USB controller with its own PHY (the same block in the STM32F429 of the PCB and the STM32F407 of the Discovery board) (RM0090 chapter 34, PDF p. 1228). It can be a host or a device. |
| **OTG** | The USB-IF supplement that lets one port switch between host and device roles ([`USB_OTG_and_Embedded_Host_supplement_2.0.pdf`](datasheets/USB_OTG_and_Embedded_Host_supplement_2.0.pdf)). **The USB drive uses only the device role.** For the drive the STM32 is forced into device mode (FDMOD), and there is no SRP / HNP / ADP. In the supplement's words the device is then a "peripheral-only B-device" (section 2.3). The host role, for a USB keyboard or mouse, is a separate feature that forces host mode (FHMOD) instead: [usb_keyboard.md](usb_keyboard.md). |
| **Device / peripheral** | The USB side that answers. Here: Audio Buddy. |
| **Host** | The computer. It powers VBUS, starts every transfer and owns the bus. |
| **Full speed (FS)** | 12 Mbit/s. OTG_FS can do nothing faster in device mode (AN4879 table 7, PDF p. 8). |
| **Endpoint (EP)** | A numbered data channel in the device. EP0 = control (setup, descriptors). EP1 IN (0x81) and EP1 OUT (0x01) = bulk data for the drive. |
| **Enumeration** | The host reads the descriptors, gives an address and selects a configuration (USB 2.0 section 9.1.2, PDF p. 271). |
| **MSC** | Mass Storage Class (class code 08h). |
| **BOT** | Bulk-Only Transport: how MSC commands travel over two bulk endpoints (CBW → data → CSW). |
| **SCSI** | The command set inside BOT (READ(10), WRITE(10), INQUIRY...). Interface subclass 06h = "SCSI transparent command set". |
| **CBW / CSW** | Command Block Wrapper (31 bytes, host → device) and Command Status Wrapper (13 bytes, device → host). |
| **LBA** | Logical block address = sector number on the card (512-byte blocks). |
| **Sense data** | The error detail a SCSI device returns to REQUEST SENSE: key / ASC / ASCQ. |

## 3. The design in one picture

![USB drive: who does what](images/usb_system.svg)

<details><summary>Same picture as text (for a plain-text editor)</summary>

```
  computer (host)                               Audio Buddy (STM32F429)
  ───────────────                               ──────────────────────────────────────────────
                     VBUS 5 V ─────────────────> PA8 (PCB, R35/R36 divider) / PA9 (Discovery)
                                                   │ usb_poll(): 50 ms debounce
                     D+ / D- (12 Mbit/s) <───────> PA12 / PA11 (AF10)  ── OTG_FS core + PHY
                                                   │
  EP0 control  ──── SETUP / IN / OUT ─────────────>│ OTG_FS_IRQHandler (priority 6) -> HAL_PCD_IRQHandler
                                                   │   HAL_PCD_SetupStageCallback() -> usb_std_setup()
                                                   │     descriptors, SET_ADDRESS, SET_CONFIGURATION,
                                                   │     GET_STATUS, CLEAR_FEATURE(HALT), MSC reset, Get Max LUN
                                                   │
  EP1 OUT bulk ──── CBW, WRITE data ──────────────>│ HAL: RX FIFO -> 2 KB buffer, then DataOutStageCallback
  EP1 IN  bulk <─── READ data, replies, CSW ───────│ HAL: buffer -> TX FIFO (refilled when half empty), DataInStageCallback
                                                   │
                                                   │ main loop: usb_process() in app.c
                                                   │   usb_poll() -> msc_poll() up to 8 steps per pass
                                                   │     CBW -> SCSI command -> sd_read()/sd_write()
                                                   │        (4 sectors = 2 KB at a time) -> CSW
                                                   │
                                                   └─ microSD on SPI1 (FatFs unmounted while USB has it)
```

</details>

Three files, in three layers:

| File | Layer | Talks to | Portable? |
|---|---|---|---|
| `firmware/stm32/src/drv/usb_otg.c` / `.h` | OTG_FS through the STM32Cube HAL PCD driver: FIFO split, interrupt and HAL callbacks, VBUS, connect / disconnect | hardware (via `HAL_PCD`) | no (STM32F4 only) |
| `firmware/stm32/src/drv/usb_std.c` / `.h` | USB chapter 9: descriptors and standard requests, MSC class requests | nothing (pure function of the 8-byte SETUP) | yes, unit-tested |
| `firmware/stm32/src/drv/usb_msc.c` / `.h` | BOT state machine and SCSI commands | `usbd_*()` endpoint calls (provided by usb_otg.c) and `sd_*()` | yes, unit-tested |

The app (`app/app.c`: `usb_process`, `usb_enter`, `usb_leave`) decides who owns
the card (section 9).

Two rules shaped the design:

* **The interrupt never touches the SD card.** An SD write can take
  milliseconds, and the USB core must answer EP0 within microseconds. So the
  interrupt only moves 64-byte packets between the FIFOs and a buffer.
  `msc_poll()` in the main loop does the card access. Enumeration works even
  while the main loop is busy.
* **One owner for the card.** FatFs (the player) and the computer must never
  use the card at the same time. Each has its own idea of the FAT and
  directory, and two writers corrupt it. The card is handed over completely
  and taken back completely.

## 4. OTG_FS on the STM32F429 / STM32F407

Main reference: [`RM0090_STM32F407_reference_manual.pdf`](https://www.st.com/resource/en/reference_manual/rm0090-stm32f405415-stm32f407417-stm32f427437-and-stm32f429439-advanced-armbased-32bit-mcus-stmicroelectronics.pdf),
chapter 34 (PDF pp. 1228–1368).

Since the move to the STM32Cube HAL ([design decision D6](design_decisions.md#d6-drivers-on-the-stm32cube-hal)),
`usb_otg.c` drives the core through ST's PCD driver (`stm32f4xx_hal_pcd.c`,
`stm32f4xx_hal_pcd_ex.c`) and its core layer `stm32f4xx_ll_usb.c`, all in
`firmware/stm32/third_party/stm32f4xx_hal_driver/`. Most register steps
below are therefore done inside the HAL; the RM0090 references still say
what happens and why. `usb_otg.c` touches the core directly only where the
HAL has no suitable call: forcing device mode without a 25 ms busy wait
(4.3) and re-arming EP0 for SETUP after a request without data stage
(`USB_EP0_OutStart()` of the core layer, 4.5).

| Topic | RM0090 section | PDF page |
|---|---|---|
| Overview, features, pins | 34.1–34.3 | 1228–1232 |
| Peripheral (device) mode, endpoints | 34.5 | 1234–1237 |
| Data FIFOs, device FIFO architecture | 34.10–34.11 | 1246–1248 |
| FIFO RAM allocation, device mode | 34.13.1 | 1249–1250 |
| Interrupts | 34.15 | 1251 |
| Register map (CSR memory map) | 34.16.1 | 1254 |
| Global registers (GUSBCFG, GRSTCTL, GINTSTS, GRXSTSP, GCCFG...) | 34.16.2 | 1259–1279 |
| GUSBCFG: FDMOD (force device mode, wait 25 ms) | 34.16.2 | 1263 |
| TRDT values (table 204) | 34.16.2 | 1264 |
| Device registers (DCFG, DCTL, DIEPCTL, DOEPCTL...) | 34.16.4 | 1290–1312 |
| DCTL: SDIS, SGONAK / CGONAK | 34.16.4 | 1291 |
| DIEPCTL0: STALL cleared by the core on SETUP | 34.16.4 | 1298 |
| Core initialization | 34.17.1 | 1323 |
| Device initialization | 34.17.3 | 1324 |
| Device programming model: endpoint init on reset, SetAddress, SetConfiguration | 34.17.5 | 1341–1342 |
| Operational model: packet read, disabling an OUT endpoint | 34.17.6 | 1343–1348 |

### 4.1 Pins and clock

| Signal | Pin | Setting |
|---|---|---|
| D- | PA11 | AF10, very high speed (`HAL_GPIO_Init`) |
| D+ | PA12 | AF10, very high speed |
| VBUS sense (PCB) | PA8 | GPIO input, **no pull** (33k/82k divider, section 10) |
| VBUS sense (Discovery) | PA9 | GPIO input, pull-down |
| ID | PA10 | not used |

* The USB core needs **exactly 48 MHz**: a full-speed device must send at 12.000 Mbit/s ±0.25 % (USB 2.0 7.1.11, PDF p. 187). `clock_init()`
  takes it from the main PLL (`HAL_RCC_OscConfig()`): HSE 8 MHz, PLLM = 8,
  PLLN = 336, PLLQ = 7 → 336 MHz / 7 = 48 MHz. The same PLL gives SYSCLK
  168 MHz (PLLP = 2).
  AN4879 section 2.4 (PDF p. 10): the clock must come from a crystal (HSE)
  when the PLL is used, not from the RC oscillator.
* AHB is 168 MHz, well above the 14.2 MHz minimum for OTG_FS (AN4879, PDF p. 11).
  So **TRDT = 6**, the value for AHB ≥ 32 MHz (RM0090 table 204, PDF p. 1264).
  The HAL sets it itself at `ENUMDNE`, from the HCLK it reads.
* **VBUS sensing is off in the core** (`Init.vbus_sensing_enable = 0`, so the
  HAL sets `GCCFG.NOVBUSSENS = 1`). The firmware reads VBUS on a plain GPIO
  instead. On the Discovery board this keeps PA9 free. On the PCB VBUS
  reaches the STM32 only through a divider. With NOVBUSSENS the core acts as
  if VBUS were always valid, so the firmware turns the whole core on and off
  itself (section 5), and the HAL's connect / disconnect callbacks never fire.

### 4.2 FIFO RAM (1.25 KB = 320 words)

OTG_FS has 1.25 KB of packet RAM shared by one receive FIFO and one transmit
FIFO per IN endpoint (RM0090 34.10, PDF p. 1246). Our layout, set in
`core_init()` with `HAL_PCDEx_SetRxFiFo()` and `HAL_PCDEx_SetTxFiFo()`:

| FIFO | Size (32-bit words) | Start | Rule it meets (RM0090 34.13.1, PDF p. 1249) |
|---|---|---|---|
| RX (all OUT endpoints + SETUP) | 128 (512 B) | 0 | ≥ 10 for SETUP + 1 for global OUT NAK + 2 × (64/4 + 1) for two back-to-back packets + 1 per OUT endpoint = 47 |
| TX EP0 | 16 (64 B) | 128 | ≥ max packet of EP0 (64 B) |
| TX EP1 | 128 (512 B) | 144 | ≥ 64 B; more space = fewer refills (RM0090: "results in better performance") |
| unused | 48 | 272 | |

The HAL places the TX FIFOs one after the other behind the RX FIFO, so the
start addresses follow from the sizes. The sizes are the same as in the
register-level driver.

### 4.3 Start-up sequence (`core_start()` → 30 ms → `core_init()`)

Following RM0090 34.17.1 core initialization (PDF p. 1323) and 34.17.3 device
initialization (PDF p. 1324). Most of the register work is inside
`HAL_PCD_Init()` (`USB_CoreInit`, `USB_SetCurrentMode`, `USB_DevInit` in
`stm32f4xx_ll_usb.c`):

| Step | Call | What happens, and why |
|---|---|---|
| 1 | `__HAL_RCC_USB_OTG_FS_CLK_ENABLE()`, `__HAL_RCC_USB_OTG_FS_FORCE_RESET()` / `RELEASE_RESET()` | clock on; the whole block back to reset state (state left by a previous session or by host mode) |
| 2 | `usb_pins(1)`: PA11 / PA12 to AF10 | connect the PHY to the pins |
| 3 | **direct write** `GUSBCFG`: `PHYSEL = 1`, `FDMOD = 1`, `FHMOD = 0` | embedded full-speed PHY, force device mode. Done by hand because no HAL call selects the mode without busy-waiting for it |
| 4 | **wait ≥ 25 ms** (non-blocking: `PH_MODE_WAIT`, 30 ms) | RM0090 FDMOD bit description (PDF p. 1263): "the application must wait at least 25 ms before the change takes effect". `HAL_PCD_Init()` sets the mode again and busy-waits until `GINTSTS.CMOD` shows it; after these 30 ms that wait ends at once instead of stopping the audio loop for 25 ms |
| 5 | `HAL_PCD_Init()` with 4 endpoints, full speed, no DMA, embedded PHY, SOF off, VBUS sensing off | core soft reset (waits for `AHBIDL`, then `CSRST`), transceiver on (`GCCFG.PWRDWN`), `NOVBUSSENS`, device mode, `DCFG` full speed, every endpoint disabled and its flags cleared, interrupt masks; the D+ pull-up stays **off** (`DCTL.SDIS = 1`): the computer must not see us before we are ready |
| 6 | `HAL_PCDEx_SetRxFiFo()`, `HAL_PCDEx_SetTxFiFo(0)`, `HAL_PCDEx_SetTxFiFo(1)`, then `HAL_PCD_EP_Flush()` of EP0 IN, EP1 IN and EP0 OUT | FIFO sizes (4.2); empty FIFOs after the new split |
| 7 | `HAL_NVIC_SetPriority(OTG_FS_IRQn, 6, 0)`, clear pending, enable | below audio DMA (1/2) and the Bluetooth UART (5); nothing left over from the other role |
| 8 | `HAL_PCD_Start()` | global interrupt on (`GAHBCFG.GINT`), `DCTL.SDIS = 0`: D+ pull-up on, the computer now detects a full-speed device |

The wait in step 4 is a state in `usb_poll()`, not a delay, so the player keeps
running during it.

`core_stop()` reverses this: interrupt off, `HAL_PCD_Stop()` (global
interrupt off, pull-up off: the drive disappears from the computer, TX FIFOs
flushed), then an RCC reset of the peripheral, which puts every OTG register
back to its reset value and so also switches the transceiver off (the HAL
has no separate call for that), clock off, PA11/PA12 back to inputs.

### 4.4 The interrupt (`OTG_FS_IRQHandler`)

There is one OTG_FS interrupt for both roles, and `OTG_FS_IRQHandler` is
defined only in `usb_otg.c`. It asks the core which role it runs
(`USB_GetMode()`, `GINTSTS.CMOD`) and calls `HAL_PCD_IRQHandler()` (device,
this driver) or `HAL_HCD_IRQHandler()` (host, `usb_host.c`). In device mode
the HAL handles the flags and calls back into `usb_otg.c`. The callbacks are
the HAL's weak functions (`USE_HAL_PCD_REGISTER_CALLBACKS = 0`); no other
file defines them.

| Flag | Done by the HAL | Callback in usb_otg.c |
|---|---|---|
| `USBRST` | the computer reset the bus: NAK on all OUT endpoints, EP0 interrupts unmasked, address 0, EP0 armed for SETUP (`STUPCNT = 3`, RM0090 34.17.5 "Endpoint initialization on USB reset", PDF p. 1341) | |
| `ENUMDNE` | speed negotiated; EP0 max packet = 64, TRDT for our HCLK | `HAL_PCD_ResetCallback()`: EP0 opened as a 64-byte control endpoint, EP1 closed, unconfigured, `msc_reset()` |
| `RXFLVL` | pops one status word from GRXSTSP, then the packet: SETUP → `hpcd->Setup`, OUT data → the buffer of the running transfer (RXFLVL masked while popping, as RM0090 34.17.6 "Packet read from FIFO" asks, PDF p. 1343) | |
| `OEPINT` | EP0 `STUP`; `XFRC` on an OUT endpoint | `HAL_PCD_SetupStageCallback()` (4.5); `HAL_PCD_DataOutStageCallback()`: EP1 bulk OUT transfer done |
| `IEPINT` | `TXFE`: copies the next packets from the buffer into the TX FIFO; `XFRC` on an IN endpoint | `HAL_PCD_DataInStageCallback()`: EP0 reply sent → receive the OUT status; EP1 whole IN transfer acknowledged → `usbd_in_done()` |
| `USBSUSP` / `WKUPINT` | | `HAL_PCD_SuspendCallback()` / `HAL_PCD_ResumeCallback()`: computer asleep / awake (shown on the screen) |

The SOF, connect and disconnect callbacks are defined empty: SOF is not
enabled and the core's VBUS sensing is off.

**Main loop and interrupt.** The main loop (`usbd_*()` below) calls
`HAL_PCD_*` functions only with `OTG_FS_IRQn` masked (`irq_off()` /
`irq_on()`): the HAL handle has a lock (`__HAL_LOCK`) that the interrupt
would otherwise find taken, and both sides change the same endpoint
registers.

### 4.5 EP0 and `HAL_PCD_SetupStageCallback()`

`HAL_PCD_SetupStageCallback()` passes the 8 SETUP bytes to `usb_std_setup()`.
That function is pure: it fills in a `usb_ctrl_t` that says **stall**, **send
these bytes** or **status only**, plus an action (set address, configure,
clear halt, MSC reset). The callback then does what it says with HAL calls:

* A stale EP0 IN reply from an aborted control transfer is dropped first
  (`HAL_PCD_EP_Abort()` + `HAL_PCD_EP_Flush()` on EP0 IN), or the next reply
  would overflow the 64-byte FIFO.
* Data IN replies (descriptors) go out with `HAL_PCD_EP_Transmit()` as **one
  packet**. A reply longer than `wLength` is clipped. Every reply fits in one
  packet (the largest is the 50-byte serial number string), and none is
  exactly 64 bytes, so a zero-length packet is never needed (USB 2.0 8.5.3.2
  "Variable-length Data Stage", PDF p. 256). When the reply has gone,
  `HAL_PCD_DataInStageCallback()` starts the zero-length OUT status stage
  (`HAL_PCD_EP_Receive()` with length 0); when that arrives, the HAL re-arms
  EP0 for SETUP itself. **If you add a descriptor longer than 64 bytes**,
  note that `USB_EPStartXfer()` cuts an EP0 IN transfer to one packet, so the
  rest must be sent from `HAL_PCD_DataInStageCallback()`.
* A request without data stage is answered with a zero-length status IN, and
  EP0 is re-armed for SETUP with the core-layer call `USB_EP0_OutStart()`:
  `HAL_PCD` does that by itself only after a bus reset, a stall and an OUT
  status stage.
* `SET_ADDRESS`: `HAL_PCD_SetAddress()` writes `DCFG.DAD` at once, i.e.
  **before** the status stage. The OTG core keeps the old address until the
  status IN has gone, so this is correct (RM0090 34.17.5 "Endpoint
  initialization on SetAddress command", PDF p. 1342).
* `SET_CONFIGURATION 1` opens EP1 IN/OUT with `HAL_PCD_EP_Open()` (bulk,
  64 bytes, DATA0, EP1 IN on TX FIFO 1) and `SET_CONFIGURATION 0` closes them
  (RM0090 PDF p. 1342).
* An unsupported request is answered with a STALL on EP0 IN and OUT
  (`HAL_PCD_EP_SetStall()`). The core clears that STALL itself when the next
  SETUP arrives (DIEPCTL0.STALL, RM0090 PDF p. 1298).

### 4.6 Bulk endpoints (`usbd_*`, used by usb_msc.c)

usb_msc.c sees six calls, all defined in usb_otg.c:

| Call | Meaning | HAL underneath |
|---|---|---|
| `usbd_out_start(buf, len)` / `usbd_out_done(&got)` | receive up to `len` bytes on EP1 OUT; done after `len` bytes or a short packet | `HAL_PCD_EP_Receive()`; `got` from `HAL_PCD_EP_GetRxCount()`. If EP1 OUT is still armed (a transfer cut short by a reset recovery), only the buffer in the HAL handle changes: the next CBW is a short packet that ends that transfer anyway |
| `usbd_in_start(buf, len)` / `usbd_in_done()` | send `len` bytes on EP1 IN, as 64-byte packets | `HAL_PCD_EP_Transmit()`; the HAL refills the TX FIFO whenever it is half empty |
| `usbd_stall(ep)` / `usbd_halted(ep)` | set a halt; ask whether the computer has cleared it yet | `HAL_PCD_EP_SetStall()` |
| `usbd_abort()` | stop both directions (MSC reset) | `HAL_PCD_EP_Abort()` + `HAL_PCD_EP_Flush()` on EP1 IN |

Closing EP1 (`SET_CONFIGURATION 0`, bus reset, power-down): EP1 IN is
stopped with `HAL_PCD_EP_Abort()` (`SNAK` + `EPDIS`, then a wait for the
endpoint to be disabled, bounded by `HAL_USB_TIMEOUT`), closed with
`HAL_PCD_EP_Close()`, and TX FIFO 1 is flushed. EP1 OUT is only closed with
`HAL_PCD_EP_Close()` (`SNAK` + `EPDIS`, `USBAEP` off): `HAL_PCD_EP_Abort()`
on an OUT endpoint waits for an RX FIFO entry and pops it, which could
swallow a SETUP. (The register-level driver used the global OUT NAK
sequence of RM0090 34.17.6 "Disabling an OUT endpoint", PDF p. 1347; ST's own
USB device stack closes the endpoint the way it is done now.)

`CLEAR_FEATURE(ENDPOINT_HALT)`: `HAL_PCD_EP_ClrStall()` clears the STALL bit
and resets the data toggle of a bulk endpoint to DATA0 (`SD0PID`). USB 2.0
section 9.4.5 (PDF p. 284) requires this "always", even if the endpoint was
not halted.

## 5. VBUS, connect, disconnect (`usb_poll()`)

![USB connection states](images/usb_connect.svg)

<details><summary>Same picture as text (for a plain-text editor)</summary>

```
            cable in (VBUS high 50 ms)      30 ms later          host: SET_CONFIGURATION
  PH_OFF ────────────────────────────> PH_MODE_WAIT ─────────> PH_ON ─────────────────────> configured
     ^          and usb_drive = 1        core_start()       core_init()                  (app: usb_enter)
     |          and not held off                            pull-up on
     └──────────────── VBUS low 50 ms, usb_drive = 0, MENU hold, power off: core_stop() ──────────┘
```

</details>

* **50 ms debounce**, because a cable bounces as it slides in.
* The core is powered **only while a cable is present**. This saves current
  and means a computer only ever sees the device when the firmware is ready.
* The D+ pull-up (`SDIS = 0`, set by `HAL_PCD_Start()`; `HAL_PCD_Stop()` removes it) is the "I am here" signal (USB 2.0 7.1.7.3
  connect and disconnect signalling, PDF p. 177). Removing it makes the drive
  vanish at once, like pulling the cable.
* `usb_shutdown()` (called first in `app_power_off()`) turns everything off
  before STOP mode.

## 6. Descriptors (`usb_std.c`)

| Descriptor | Key values | Reference |
|---|---|---|
| Device | USB 2.00, class 0 (defined per interface), EP0 64 B, **VID 0x1209 / PID 0x0001** (pid.codes test ID; get your own before you sell devices), strings 1/2/3 | USB 2.0 9.6.1, PDF p. 289 |
| Configuration | 1 interface, `bmAttributes = 0xC0` (**self-powered**), `bMaxPower = 250` (= 500 mA) | USB 2.0 9.6.3, PDF p. 292–293 |
| Interface | class **08h** (mass storage), subclass **06h** (SCSI transparent), protocol **50h** (Bulk-Only) | MSC overview tables 1 and 2, PDF pp. 11–12; BOT 4.3, PDF p. 11 |
| Endpoints | 0x81 bulk IN 64 B, 0x01 bulk OUT 64 B | BOT 4.4, PDF pp. 11–12 |
| Strings | "AudioBuddy", "AudioBuddy SD card", serial = STM32 96-bit unique ID (`UID_BASE`) as 24 hex digits | BOT 4.1.1 requires a serial number of at least 12 hex digits (PDF p. 9) |
| Device qualifier | **stalled** | USB 2.0 9.6.2 (PDF p. 292): a full-speed-only device "must respond with a request error" |

**Why self-powered with 500 mA.** The device has its own battery, but it also
charges from VBUS. USB 2.0 9.6.3 covers exactly this case (PDF p. 293): "A device
configuration that uses power from the bus and a local source reports a
non-zero value in bMaxPower to indicate the amount of bus power required and
sets D6." The charger (MCP73831, R5 = 2.0k) draws up to 500 mA. Before
configuration USB allows only 100 mA (USB 2.0 7.2.1, PDF p. 199). See the
"USB current" item in the hardware README's verify list.

## 7. Bulk-Only Transport (`usb_msc.c`)

Reference: [`USB_MSC_Bulk_Only_Transport_1.0.pdf`](datasheets/USB_MSC_Bulk_Only_Transport_1.0.pdf).

| Topic | BOT section | PDF page |
|---|---|---|
| Bulk-Only Mass Storage Reset (class request FFh) | 3.1 | 7 |
| Get Max LUN (class request FEh), answered 0 = one drive | 3.2 | 7 |
| CBW format (signature 43425355h "USBC", tag, length, flags, LUN, CDB) | 5.1 | 13 |
| CSW format (signature 53425355h "USBS", tag, residue, status 0/1/2) | 5.2 | 14 |
| Data transfer conditions, phase error, reset recovery | 5.3 | 15–16 |
| Valid and meaningful CBW | 6.2 | 17 |
| CBW not valid → stall both endpoints until reset recovery | 6.6.1 | 18 |
| **The thirteen cases** | 6.7 | 18–21 |

### 7.1 One command

![One READ(10) over Bulk-Only Transport](images/usb_bot_sequence.svg)

<details><summary>Same picture as text (for a plain-text editor)</summary>

```
 host                                   device (msc_poll states)
 ────                                   ─────────────────────────
 CBW (31 B) on EP1 OUT  ─────────────>  ST_ARM_CBW -> ST_CBW: check size, signature
                                         run the SCSI command (section 8)
 data:  READ  <── EP1 IN  ────────────  ST_DATA_IN : sd_read 4 sectors -> send 2 KB -> repeat
        WRITE ─── EP1 OUT ───────────>  ST_DATA_OUT: receive 2 KB -> sd_write 4 sectors -> repeat
 CSW (13 B) on EP1 IN  <─────────────  ST_CSW: tag copied from the CBW, residue, status
```

</details>

The tag is copied from the CBW to its CSW so the host can match them. The
residue is the number of bytes the host asked for but did not get (or sent
but the device did not use).

### 7.2 Length mismatches: the 13 cases

The CBW says how many bytes the host expects (**H**) and in which direction.
The command decides how many the device has (**D**). BOT 6.7 lists every
combination. `usb_msc.c` reduces them to three rules:

| Situation | BOT cases | Device does |
|---|---|---|
| H = D, same direction | 1 (Hn = Dn), 6 (Hi = Di), 12 (Ho = Do) | normal; CSW status 0 (or 1 if the command failed) |
| H > D (host expects more than the device has, including D = 0) | 4 (Hi > Dn), 5 (Hi > Di), 9 (Ho > Dn), 11 (Ho > Do) | send / accept D bytes, then **STALL** that bulk endpoint; the CSW carries residue H − D and goes out after the host clears the stall (`ST_WAIT_HALT`) |
| H < D, or the directions differ | 2, 3, 7, 8, 10, 13 | CSW status **2 = phase error**; the host then does a reset recovery |

Reset recovery (BOT 5.3.4, PDF p. 16) means: class request *Bulk-Only Mass
Storage Reset*, then `CLEAR_FEATURE(HALT)` on EP1 IN and EP1 OUT. After an
**invalid** CBW (wrong length or signature), BOT 6.6.1 says the device stalls
both endpoints "until a Reset Recovery". So `msc_on_clear_halt()` refuses a
plain CLEAR_FEATURE in that state (`ST_NEED_RESET`), and only the class reset
unlocks it.

## 8. SCSI commands

References:

* [`SCSI_Commands_Reference_Manual_Seagate_RevJ.pdf`](datasheets/SCSI_Commands_Reference_Manual_Seagate_RevJ.pdf): the commands and the sense data format.
* [`T10_SCSI_ASC_ASCQ_list.txt`](datasheets/T10_SCSI_ASC_ASCQ_list.txt): the standard meaning of every ASC/ASCQ.
* [`USB_MSC_UFI_Command_Specification_1.0.pdf`](datasheets/USB_MSC_UFI_Command_Specification_1.0.pdf): READ FORMAT CAPACITIES.

| Opcode | Command | Device answers | Reference (PDF page) |
|---|---|---|---|
| 00h | TEST UNIT READY | good, or NOT READY if no card | Seagate 3.53 (p. 230) |
| 03h | REQUEST SENSE | 18-byte fixed-format sense, then clears it | Seagate 3.37 (p. 195); format table 27 (p. 56) |
| 12h | INQUIRY | 36 bytes: direct-access (00h), **removable** (RMB = 80h), SPC-2, vendor "AudioBud", product "SD card", rev "2.0"; EVPD page 00h only | Seagate 3.6 (p. 92) |
| 1Ah / 5Ah | MODE SENSE(6) / (10) | header only, **not write-protected** (WP = 0) | Seagate 3.11 (p. 111), 3.12 (p. 114) |
| 1Bh | START STOP UNIT | LoEj + Start = 0 → **eject**: the app takes the card back after the CSW has been sent | Seagate 3.49 (p. 223) |
| 1Eh | PREVENT ALLOW MEDIUM REMOVAL | good (nothing to lock) | not in the Seagate manual (disks have no removable medium); SPC / SBC command 1Eh, 6-byte CDB |
| 23h | READ FORMAT CAPACITIES | one descriptor: card size, 512 B blocks. Windows asks for it | UFI 4.10 (p. 33) |
| 25h | READ CAPACITY(10) | last LBA, 512 | Seagate 3.22 (p. 155) |
| 28h | READ(10) | card → host, 4 sectors per SD access | Seagate 3.16 (p. 136) |
| 2Ah | WRITE(10) | host → card, 4 sectors per SD access | Seagate 3.60 (p. 249) |
| 2Fh | VERIFY(10) | good (the card checks its own ECC) | Seagate 3.55 (p. 234) |
| 35h | SYNCHRONIZE CACHE(10) | good (no write cache; each 2 KB is written before the next is taken) | Seagate 3.51 (p. 227) |
| other | | CHECK CONDITION, ILLEGAL REQUEST / invalid command | |

### 8.1 Errors: sense key / ASC / ASCQ

A failed command gets CSW status 1. The host then sends REQUEST SENSE. Sense
keys: Seagate table 28 (PDF p. 59). ASC/ASCQ meanings: T10 list (line numbers
in the .txt file).

| Key / ASC / ASCQ | T10 meaning | When |
|---|---|---|
| 2 / 3Ah / 00h | NOT READY — MEDIUM NOT PRESENT | no card, card failed to start, or the app has not handed the card over (`msc_set_medium(0)`) |
| 3 / 11h / 00h | MEDIUM ERROR — UNRECOVERED READ ERROR | `sd_read()` failed |
| 3 / 0Ch / 00h | MEDIUM ERROR — WRITE ERROR | `sd_write()` failed |
| 5 / 20h / 00h | ILLEGAL REQUEST — INVALID COMMAND OPERATION CODE | opcode not in the table above |
| 5 / 21h / 00h | ILLEGAL REQUEST — LOGICAL BLOCK ADDRESS OUT OF RANGE | READ/WRITE past the end of the card |
| 5 / 24h / 00h | ILLEGAL REQUEST — INVALID FIELD IN CDB | e.g. INQUIRY for an unsupported VPD page |
| 6 / 28h / 00h | UNIT ATTENTION — NOT READY TO READY CHANGE, MEDIUM MAY HAVE CHANGED | reported **once** when the card becomes ready (handed over, inserted, swapped), so the host rereads the FAT instead of trusting its cache |

## 9. Card ownership (app.c)

![Card hand-over between player and computer](images/usb_handover.svg)

<details><summary>Same picture as text (for a plain-text editor)</summary>

```
                 usb_configured() and not held
   PLAYER  ───────────────────────────────────────>  USB MODE  (screen SCR_USB)
   (FatFs owns   usb_enter():                         (the computer owns the card)
    the card)      release_card(1): stop playback /
                   practice / recording, save position
                   and settings, unmount FatFs
                   msc_set_medium(1)  -> host sees 06/28/00, then the card
                   vibrate, show the USB screen

   PLAYER  <───────────────────────────────────────  USB MODE
                 usb_leave(why):                      why = "Ejected"      (msc_ejected(), sets hold)
                   msc_set_medium(0)  -> host sees      "USB unplugged" (VBUS gone)
                     02/3A/00 from now on               "USB drive off" (usb_drive = 0)
                   mount FatFs, open the start          "USB stopped"   (3 s not configured)
                   folder, reopen the last file         MENU long press (sets hold)
                   (paused), toast <why>
```

</details>

* **Hold** (`s_usb_hold`): after an eject or a MENU hold, USB stays off until
  the cable is unplugged. Otherwise the computer would see the device again
  at once and the card would go straight back to it.
* **Eject timing**: START STOP UNIT (eject) sets a request. `s_ejected` is
  set only after that command's CSW has been sent. If the app turned the
  pull-up off first, the computer would see an error instead of a clean
  eject.
* **What still works in USB mode**: volume, speed, vibration timers, charging.
  Play, record, practise and file opening answer *USB drive: eject first*
  (`app_open_file`, `app_remote`). Auto-off is suspended.
* **Card removed while in USB mode**: `sd_present()` is *sticky*. Once the
  slot reads empty, the next access re-initialises the card. The host gets
  02/3A/00, then 06/28/00 when a card is back.
* **`config.ini`** edited from the computer is read at the next start, not
  when USB mode ends.

## 10. Hardware

![USB wiring on the PCB and on the Discovery board](images/usb_wiring.svg)

### 10.1 PCB (USB-C, J5)

![power and USB sheet](../hardware/drawings/schematic_power.svg)

| Net | Path |
|---|---|
| USB_DP | J5.A6 / J5.B6 → U9 (USBLC6-2SC6) pins 1/6 → U1.71 (PA12) |
| USB_DM | J5.A7 / J5.B7 → U9 pins 3/4 → U1.70 (PA11) |
| VBUS | J5.A4/B4/A9/B9 → charger, D3 TVS, U9.5, R35 |
| USB_VBUS_SENSE | R35 (33k, from VBUS) / R36 (82k, to GND) → U1.67 (PA8) |
| CC1 / CC2 | J5.A5 / J5.B5 → rev 0.1: R6 / R7 5.1k to GND (sink, "give me 5 V"). Rev 0.2: U10 TUSB320, which shows the same Rd while it is in shutdown or attached to a computer ([usb_keyboard.md section 3](usb_keyboard.md#3-hardware-and-safety)) |

* **J5 pinout**: GCT USB4105 drawing, pin table on sheet 1: A6 = Dp1, A7 = Dn1,
  B6 = Dp2, B7 = Dn2, A5 = CC1, B5 = CC2, A4/A9/B4/B9 = VBUS, A1/A12/B1/B12 =
  GND. A USB-C plug fits both ways round, so both D+ pins and both D− pins are
  tied together. The drawing itself is not in the repository: GCT marks it
  "must not be copied or disclosed without written consent". The offline
  kit downloads it from https://gct.co/files/drawings/usb4105.pdf.
* **U9 USBLC6-2SC6** ESD protection: [`USBLC6-2_datasheet.pdf`](datasheets/USBLC6-2_datasheet.pdf),
  functional diagram on PDF p. 1 (SOT23-6L: 1/6 = I/O1, 3/4 = I/O2, 2 = GND,
  5 = VBUS). D+ goes through pins 1→6 and D− through 3→4 ("flow-through"), so
  the pair does not cross. AN4879 table 11 (PDF p. 10) names exactly this part
  for an OTG_FS port. Place it **right at J5**, before any via (AN4879 2.3, PDF p. 10).
* **No series resistors** on D+/D−. The OTG_FS PHY has its own driver
  impedance and the 1.5 k pull-up on D+ (AN4879 3.1, PDF p. 14).
* **Routing**: net class `USB` (0.25 mm tracks, 0.2 mm gap), the two lines
  side by side on one layer over unbroken ground, no other signal between
  them, no vias or stubs if possible. At 12 Mbit/s and under 3 cm, no 90 Ω
  controlled impedance is needed. Hardware README rule 11.
* **VBUS divider R35/R36 = 33k/82k**: the values AN4879 section 2.6.1
  recommends for VDD 3.0–3.6 V (PDF p. 12). PA8 sees VBUS × 82/115:

  | VBUS | PA8 | Compared with the STM32F429 input-high level |
  |---|---|---|
  | 5.25 V (max) | 3.74 V | PA8 is 5 V tolerant (FT), fine |
  | 5.00 V | 3.57 V | high |
  | 4.40 V (USB 2.0 7.2.1, PDF pp. 201–203: devices must still enumerate at 4.40 V) | 3.14 V | above the tested V<sub>IH</sub> = 0.7 × VDD = 2.31 V |
  | 0 V | 0 V | low (R36 pulls down) |

  V<sub>IH</sub>: STM32F429 datasheet (PCB rev 0.3), table 57 "I/O static
  characteristics", PDF p. 135; the STM32F407 of rev 0.2 has the same values
  (table 48, PDF p. 116).
  An earlier draft used 100k/100k, which gives only 2.2 V at 4.4 V: above the
  design limit (0.45 × VDD + 0.3 = 1.79 V) but below the tested 2.31 V. It was
  changed for that reason. Leave the internal pull off (`USB_VBUS_PULL 0`):
  a 40 k pull-down would load the divider.
* **USB current**: see section 6 and the hardware README.

### 10.2 Discovery prototype (STM32F407G-DISC1, CN5)

Sources: [`MB997_STM32F407G-DISC1_schematic_E01.pdf`](https://www.st.com/resource/en/schematic_pack/mb997-f407vgt6-e01_schematic.pdf)
sheet 6 "USB_OTG_FS" (PDF p. 6), [`UM1472_STM32F407G-DISC1_user_manual.pdf`](https://www.st.com/resource/en/user_manual/um1472-discovery-kit-with-stm32f407vg-mcu-stmicroelectronics.pdf)
section 7.8 "USB OTG supported" and the pin table (PDF pp. 21–22, 26–28), [`STMPS2141_datasheet.pdf`](datasheets/STMPS2141_datasheet.pdf).

| Signal | Discovery wiring | Firmware |
|---|---|---|
| D− / D+ | PA11 / PA12 via 22 Ω (R58, R60) and the EMIF02-USB03F2 filter (U8) to CN5 | same as PCB |
| VBUS | CN5 VBUS → PA9 (`VBUS_FS`), also lights green LD7 | `PIN_USB_VBUS GPIOA,9`, pull-down |
| VBUS power switch | U6 **STMPS2141**, EN = PC0 (`OTG_FS_PowerSwitchOn`) | `board_init()` drives **PC0 high** |
| Over-current | U6 FAULT → PD5 (red LD8) | not used |
| ID | PA10 | not used |

**Why PC0 must be high.** The STMPS2141 switch lets the board *supply* 5 V on
CN5 when it is a USB host. Its enable is **active low** (STMPS2141 datasheet
table 1, "Device summary": STMPS2141 = 500 mA, *active low*). If PC0 were low,
the board would drive 5 V into the computer's port, and PA9 would always read
"cable present". PC0 was the BT_RESET pin in the first Discovery pin map, which
is why BT_RESET moved to PD8 (hardware README, Discovery table).

Older board revisions (MB997 B-01, C-01) have not been checked against their
own schematics.

## 11. Debugging

### 11.1 Console

```
> status
usb    : vbus 1 link 1 conf 1 suspended 0 drive 1  read 5120 KiB  wrote 58368 KiB  cmds 2210
```

| Field | Meaning | If wrong |
|---|---|---|
| `vbus` | cable with 5 V seen (after debounce) | 0 with a cable: charge-only cable, ST-LINK socket instead of CN5, R35/R36 or PA8, PC0 not high (Discovery) |
| `link` | core on, pull-up on | 0 with vbus 1: `usb_drive = 0`, or held after eject/MENU (unplug once) |
| `conf` | the computer configured us | stays 0: enumeration fails, see 11.2 |
| `drive` | the app handed the card over | 0 with conf 1: no card, or the app refused |
| `read` / `wrote` / `cmds` | traffic counters | not moving while the PC copies: SCSI errors, see 11.3 |

The log (`LOGI usb` / `LOGI app`) prints "connected (pull-up on)",
"disconnected" and "USB drive: card handed to the computer / ..., card back".

### 11.2 Enumeration problems

| Symptom | Likely cause |
|---|---|
| Windows: "Device descriptor request failed" / Linux: `device descriptor read/64, error -71` | 48 MHz wrong (PLLQ, HSE crystal), D+/D− swapped, RX FIFO too small, EP0 not re-armed for SETUP |
| Device appears then disappears every few seconds | VBUS debounce bouncing (look at PA8/PA9 with a scope), or the main loop blocks so long that `usb_poll()` stops the core |
| Linux `dmesg`: `device not accepting address` | SET_ADDRESS handling (DCFG.DAD written at the wrong time) |
| Nothing at all, `link 1` | D+ pull-up not reaching the connector (U9 orientation, J5 soldering) |

Tools: **Linux** `dmesg -w` while plugging in, `lsusb -v -d 1209:0001`.
**Windows** USBPcap + Wireshark (filter `usb.idVendor == 0x1209`, or
`usbms` for the BOT layer), USBTreeView for descriptors. **macOS**
System Information → USB.

### 11.3 File copy problems

| Symptom | Likely cause |
|---|---|
| Drive appears but "Please insert a disk" / no size | READ CAPACITY failing: card not initialised (02/3A/00) |
| Copy stops with an I/O error | 03/11/00 or 03/0C/00: card read/write failed. Try the card in a reader; reformat FAT32 |
| Linux: `reset full-speed USB device` repeats, `Sense Key : Illegal Request` | a CBW/CSW length case answered wrongly; compare with section 7.2 |
| The player shows old files after eject | the computer did not flush before the eject. Always eject; the unit attention only tells the host to reread, not to write |

On Linux, `sudo sg_inq /dev/sdX`, `sg_readcap` and `sg_turs` (sg3_utils) send
one SCSI command at a time and decode the answer.

### 11.4 PC tests

`tests\host\build.ps1` runs `test_usb.c` among the 246 checks: a fake host
sends real CBWs to `usb_msc.c` over fake endpoints backed by a 300-sector RAM
disk, and `usb_std_setup()` gets real SETUP packets. To reproduce a host trace,
add the CBW bytes from Wireshark as a new case there.

## 12. Changing the code

| Change | Where | Watch out |
|---|---|---|
| Your own VID/PID | `usb_std.c` device descriptor | 0x1209:0x0001 is a test ID |
| Names shown on the PC | `usb_std.c` strings, `usb_msc.c` INQUIRY | INQUIRY vendor is 8 chars, product 16, revision 4 (space-padded) |
| Faster transfers | `MSC_BUF_BYTES` (2 KB = 4 sectors per multi-block SD command now; SRAM has ~65 KB free on the PCB, only ~1.4 KB on the Discovery board); a faster SPI clock for the card | keep the buffer in normal SRAM: CCM works for CPU copies, but not for DMA if it is added later |
| Read-only drive | MODE SENSE: set WP (bit 7 of the device-specific byte); WRITE(10): fail with 07/27/00 (write protected) | |
| New SCSI command | `scsi()` in `usb_msc.c` + a case in `test_usb.c` | decide D for every H (section 7.2) |
| Another board | `PIN_USB_*` and `USB_VBUS_PULL` in `board.h` | VBUS input must tolerate 5 V or be divided |

Speed estimate: 64-byte full-speed bulk packets give at most about 1 MB/s
of payload in practice. Each 2 KB chunk waits for the SD card over SPI, so
expect about 0.5–0.9 MB/s reading and less writing (not measured yet). For
big collections, a card reader is faster.

Memory: about 2.3 KB SRAM (the 2 KB buffer plus state), plus the HAL's PCD
handle in CCM, which shares one 1.2 KB union with the host driver's HCD handle
(`usb_core` in `usb_otg.h`; OTG_FS has no DMA, so CCM is fine).

## 13. Sources

All in [`datasheets/`](datasheets/), checksummed in `datasheets/SHA256SUMS`,
with download URLs in [`datasheets/README.md`](datasheets/README.md), except
the ST documents for the STM32 (RM0090, the STM32F429 / STM32F407 datasheets,
UM1472, MB997, AN4879): those are not in the repository; download them from
the links in that README.

| File | What it is | Used in sections |
|---|---|---|
| `RM0090_STM32F407_reference_manual.pdf` | ST RM0090 rev 23, chapter 34 OTG_FS | 4, 5 |
| `STM32F429VI_datasheet.pdf` | ST DS9405 rev 14, I/O levels (V<sub>IH</sub>) of the PCB's MCU | 10.1 |
| `STM32F407VG_datasheet.pdf` | ST DS8626, I/O levels (V<sub>IH</sub>), rev 0.2 and Discovery | 10.1 |
| `USB_2.0_specification.pdf` | USB 2.0, chapters 5, 7, 8, 9 | 4.5, 4.6, 5, 6 |
| `USB_OTG_and_Embedded_Host_supplement_2.0.pdf` | USB OTG & EH supplement 2.0 v1.1a | 2 |
| `USB_MSC_Specification_Overview_1.4.pdf` | MSC class, subclass and protocol codes | 6 |
| `USB_MSC_Bulk_Only_Transport_1.0.pdf` | BOT 1.0 | 6, 7 |
| `USB_MSC_UFI_Command_Specification_1.0.pdf` | UFI 1.0, READ FORMAT CAPACITIES | 8 |
| `SCSI_Commands_Reference_Manual_Seagate_RevJ.pdf` | SCSI commands, sense format, sense keys | 8 |
| `T10_SCSI_ASC_ASCQ_list.txt` | T10 ASC/ASCQ list (2024-11-28) | 8.1 |
| `AN4879_STM32_USB_hardware_and_PCB_guidelines.pdf` | ST AN4879 rev 13, clock / ESD / VBUS divider / layout | 4.1, 10.1 |
| `USBLC6-2_datasheet.pdf` | ST DS4260 rev 7, U9 | 10.1 |
| `STMPS2141_datasheet.pdf` | ST STMPS2141 rev 7, Discovery VBUS switch | 10.2 |
| `MB997_STM32F407G-DISC1_schematic_E01.pdf` | Discovery schematic, sheet 6 USB_OTG_FS | 10.2 |
| `UM1472_STM32F407G-DISC1_user_manual.pdf` | Discovery user manual rev 9 | 10.2 |
| *(not stored)* GCT USB4105 drawing | J5 pin table; copying not permitted, fetched by the offline kit | 10.1 |
