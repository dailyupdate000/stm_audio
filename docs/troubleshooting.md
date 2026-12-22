English | [简体中文](troubleshooting.zh-CN.md)

# Troubleshooting

First step for any problem: open the debug UART (115200 8N1, header J2 on the
PCB, PB6/PB7 on the Discovery board) and type `status`. The boot log ends
with `app: ready. SD ok, codec ok, display ok`; anything `MISSING` there is
the first thing to fix. More detail: build with `LOG_LEVEL=3` added to the
Keil defines (0 off, 1 errors, 2 info = default, 3 verbose).

## Start-up

| Symptom | Likely cause | What to do |
|---|---|---|
| Nothing on the UART | wrong pins or baud rate; firmware not running | Check TX/RX crossing. Use the Keil debugger: does it reach `main`? |
| `ASSERT ... HardFault (stack overflow? ...)` right after an MP3 starts | Stack_Size not 0x6000 (a startup file in `keil/RTE/Device/` was replaced) | [keil_setup.md](keil_setup.md#3-stack-size-0x6000-already-set-nothing-to-do) |
| `ASSERT ... HardFault` elsewhere | bug: a bad pointer, or a DMA buffer in CCM | Decode CFSR (RM0090 / ARM ARM): `PRECISERR` + BFAR shows the address. In Keil, *Peripherals → Fault Reports*, and *Call Stack* at the breakpoint. |
| Resets every few seconds | brown-out: battery low, or LDO overloaded (speaker at full volume + motor) | Measure 3V3 with a scope while the speaker plays loud; see "Note on the LDO" in `hardware/README.md`. |
| `codec MISSING` | WM8960 not on I2C | `i2c` scan: 0x1A should be listed. Check the pull-ups, power, and MCLK (the codec needs MCLK before it answers on some boards). |
| `display MISSING` | OLED address 0x3D, or not connected | `i2c` scan. Change `I2C_ADDR_SSD1306` in `board/board.h` if needed. |
| Picture shifted by 2 pixels / garbage column | SH1106 vs SSD1306 | Add `OLED_SH1106=1` (1.3" modules) or `OLED_SH1106=0` (0.96") to the Keil defines; see `bsp/oled.h`. |

## SD card

| Symptom | Cause | Fix |
|---|---|---|
| `SD MISSING` in the boot log | exFAT/NTFS format (only FAT32/FAT16 work); bad contact; SPI too fast for long wires | Format FAT32 (Windows: `format X: /FS:FAT32`, or *guiformat* for > 32 GB). On the Discovery prototype keep the SD wires short (< 10 cm). |
| Files missing from the list | more than 64 entries in the folder; not .mp3/.wav | Use sub-folders. |
| Playback stutters only on some cards | slow card (random reads) | `status` → `underruns` grows. Use a class 10 / A1 card. |
| Practice recording has gaps (`mic overruns` > 0) | slow SD writes | A1/A2 card; `keep_attempts=0` |
| *Card not readable* after inserting a card | exFAT/NTFS, or a bad contact | Format FAT32; reinsert. The device tries 3 times, then waits for the next insertion. |
| Discovery prototype: SD never found, or "Card removed" right after start | `SD_HAS_DETECT 1` but the breakout has no card-detect pin (PC4 floats high = "no card") | Set `SD_HAS_DETECT 0` in `board/board.h` (the DISC1 default), or wire CD to PC4. |
| Voice memo: *Cannot create file* | card full, write-protected, or removed | Free some space; check the lock switch on SD adapters. |

## USB drive

More detail (console fields, enumeration and SCSI errors, tools): [usb_drive.md section 11](usb_drive.md#11-debugging).

| Symptom | Cause | Fix |
|---|---|---|
| Nothing happens when the cable is plugged in | charge-only cable; device switched off; `usb_drive = 0`; VBUS not seen | Try another cable. `status` → `usb: vbus 1 link 1` expected. `vbus 0`: check R35/R36 and PA8 (PCB) or that you use CN5, not the ST-LINK socket (Discovery). |
| Windows: "USB device not recognized" / "descriptor request failed" | no 48 MHz USB clock, D+/D- swapped or open, FIFO setup | Check PLLQ = 7 in `sys/clock.c`, the D+/D- wiring through U9. `status`: `link 1 conf 0` means it never got configured. |
| Drive appears, but "Please insert a disk" / no files | card not readable by the device | `status` → `drive 1`; reinsert the card. Card must be FAT32/FAT16 for the device afterwards (the computer may offer to format: choose FAT32). |
| Copying stops or is very slow | card slow at writes; long SPI wires (Discovery) | Copy big collections with a card reader. Linux `dmesg` shows the SCSI error codes ([usb_msc.c](../firmware/stm32/src/drv/usb_msc.c) explains them). |
| Files copied but missing / damaged on the device | cable pulled before *Eject* | Always eject on the computer first; the device shows *Ejected* when it has the card back. |
| Playback stops when charging from a laptop | expected: the laptop opened the drive | Eject the drive, or set Settings → *USB drive* off. |

## USB keyboard / mouse

More detail (messages, console fields, bench checks): [usb_keyboard.md sections 8–10](usb_keyboard.md#10-troubleshooting).

| Symptom | Cause | Fix |
|---|---|---|
| Nothing happens when the keyboard is plugged in | no OTG adapter (a plain cable or an A-plug → C-socket adapter); setting off; PCB: TUSB320 not answering | Use an OTG adapter (USB-C plug → USB-A socket, or micro-USB OTG on the Discovery CN5). Settings → *USB keyboard* on. `status` → `usbhost: role HOST` expected; `tc MISSING` = check U10 and its I2C joints. |
| "USB: USB hubs are not supported" | a hub, or a keyboard with a built-in hub / USB socket | Plug the keyboard directly; use a simpler keyboard. |
| "USB: not a keyboard or mouse" | a USB drive, phone, game pad, headset | Only keyboards, mice and their receivers are supported. |
| "USB: device does not answer" / "device refused setup" | dead device, bad adapter, unusual device | Try another keyboard; replug. Report the VID:PID from `status`. |
| "USB: too much current, 5 V off" | the device draws over 0.6–1.0 A, or a short | Unplug the adapter (resets the fault); use a device without backlight / hub. |
| Single Space acts late | the device waits to see if a double click (stop) follows | Expected; lower Settings → *2x click ms* if needed. |
| Letters in the wrong place (A, Q, Z, M, ...) | non-US layout: keys are read by position | Use the US positions shown in the key map. |
| Battery does not charge | expected while a keyboard is plugged in (one port, it powers the keyboard) | Unplug the keyboard to charge. |

## Audio

| Symptom | Cause | Fix |
|---|---|---|
| No sound, wired | volume 0; jack detect inverted; codec not configured | `vol 60`. Plug and unplug: the speaker/headphone switch must follow (`g_app.jack` in the debugger). |
| Crackles every ~50 ms | output FIFO underruns: the main loop blocks too long | `status` → underruns. Look for a new blocking call (SD in an ISR, long `delay_ms`). [architecture.md](architecture.md#3-execution-model) |
| Sound too fast/slow or at the wrong pitch | PLLI2S table vs rate | `status` shows the output rate. Check `k_i2s_clk` in `sys/clock.c` against RM0090 Table 128 (p. 904). |
| MP3 does not play, WAV does | stack (see above); unusual MP3 (free format, layer II) | `abtool info file.mp3` on the PC. |
| Clicks when changing speed | very fast music at > 1.5×: an algorithm limit | Normal for WSOLA, see [algorithms.md](algorithms.md). |

## Bluetooth

Most Bluetooth problems become clear in the module log: type `bt log on`
and repeat the action. Every line the module sends is printed. The commands
and events are explained in [bt_module.md](bt_module.md).

| Symptom | Cause | Fix |
|---|---|---|
| BT screen says "module not answering"; no `bt: module ready` in the boot log | UART TX/RX swapped; RESET held low; no 3.3 V on pad 33; module flow control (RTS) blocking | `bt log on`, `reboot`: are there any lines from the module? Check the wiring table in bt_module.md section 2. On the PCB, PA0 (CTS) must see the module's RTS low. |
| `bt: 'AT+...' -> ERR00x` in the log | command not supported by this module firmware, or wrong state | `bt at AT+VER` and compare the version with the AT manual. ERR codes: AT manual chapter 2. |
| `AT+PROFILE is …, setting AT+PROFILE=339` at every start | the module does not keep the setting | Look for a module restart (`+PWRSTAT=1`) after the command. Try `bt at AT+RESTORE`, then reboot. |
| Pairing finds nothing ("No headset found") | headset not in pairing mode; it is a phone or speaker with another device class; scan too short | Put the headset in pairing mode (usually: hold the power key until the LED flashes red/blue). `bt log on` shows every `+SCAN=` line with its class of device; only major class 4 (audio) is chosen. |
| Headset pairs but no sound | route not opened; I2S3 not running; check 1 of bt_module.md section 7 | `status`: `route BT`, I2S 48000 Hz. Log: `AT+AUDROUTE=1` answered OK, then `+A2DPSTAT=5`. If all is fine but silent, I2S_DI may not be the send source in this firmware (ask Feasycom). |
| Sound at the wrong pitch over BT | the module's I2S rate is not 48 kHz | `bt at AT+I2SCFG` must answer `+I2SCFG=3`. |
| Sound but crackles over BT | radio interference or 2.4 GHz congestion | Keep the antenna area clear of copper and metal (PCB keep-out). Try another headset. `status`: underruns must stay 0. |
| Headset mic silent | not in voice mode; voice link not open | Double-click BT ("voice + mic"). Log: `+HFPAUDIO=1`. If HFP is not connected (`+HFPSTAT=1`), `bt at AT+HFPCONN`. |
| Headset keys do nothing | this headset/firmware reports keys differently | `bt log on`, press the key: copy the line the module prints into `k_key_lines[]` in `drv/bt_module.c` (bt_module.md section 6). |
| Double click on the headset does nothing | the headset turns a double press into its own command (NEXT, voice assistant) | As above: find the line in the log and map it. The device's own PLAY double click always works. |
| Phone / watch cannot find the device | scanning by service UUID; another phone is connected | Scan by the name `AudioBuddy`. Only one BLE connection at a time. |
| Phone connects but nothing updates | notifications not enabled, or the app does not send `H` | See [ble_gatt.md](ble_gatt.md) → Testing checklist. The About screen counts damaged messages ("app err"). |

## Practice / comparison

| Symptom | Cause | Fix |
|---|---|---|
| "No voice heard" | mic not working / wrong source | Voice memo test. `mic_source`, `mic_gain_db`. With a BT headset, voice mode must be on (it switches automatically). |
| Everything marked wrong | strong noise; very different mic (BT CVSD 4 kHz band) | Quieter room; Strictness 70; see the limits in [algorithms.md](algorithms.md#49-parameters-cmp_default_config-in-comparec). |
| Errors never marked | Strictness too low | Settings → Strictness 120–150. |
| Phrase cut in the middle | the speaker paused inside the sentence | Press NEXT/PREV in practice to move phrase by phrase, or increase `min_pause` in `phrase_init` (`practice/vad.c`, 15 blocks = 300 ms). |
| "Analyzing" takes > 1 s | very long phrase (> 10 s) | Phrases are capped at 12 s. Use shorter ones. |
| Result shows the timeline, not the sentence with wrong words | the phrase is not exactly one subtitle line (A-B over several lines, no subtitles, line longer than 12 s) | Practise by subtitle line (NEXT/PREV); see [practice_features.md](practice_features.md#which-word-was-wrong). |
| `est` on the result, or the marked word is the neighbour of the wrong one | the subtitle file has no word times, so they are estimated | Make a word-timed LRC with `tools/subtitles/words_to_lrc.py` (WhisperX / aeneas). |
| No **mel** score / "Melody: too little voice" | whispered, very short, or very noisy attempt; fewer than 200 ms of voiced speech on either side | Speak with voice; practise a longer phrase. Settings → Melody check must be *on*. |
| Melody score low although it sounded right | pitch tracker octave errors on a creaky or very low voice | Speak a little higher; the check ignores jumps > 9 semitones but a creaky voice can still confuse it. Tuning: `practice/intonation.h`. |
| Review list empty or too short | no practice yet, or the clock is not set: then every phrase looks as if practised today, and only failed ones are due | Practise a few phrases; set the clock (Settings → Clock hour / Clock min, or `time YYYY-MM-DD hh:mm` on the console). |
| Review: "File not found" | the file was renamed or moved since it was practised | The list uses the path stored in `stats.csv`. Move the file back, or delete that file's lines from `stats.csv` on a PC. |

## Subtitles and gap mode

| Symptom | Cause | Fix |
|---|---|---|
| No subtitles shown | name does not match, or the setting is off | The subtitle file must have the audio file's name: `unit3.mp3` + `unit3.srt`. Settings → Subtitles *on*. `sub` on the console shows what was found. |
| Subtitles early or late | the .srt was made for another cut of the audio | For LRC add `[offset:+500]` (positive = earlier). For SRT, shift it on a PC (e.g. Subtitle Edit). |
| `?` instead of letters | the font is ASCII only; Cyrillic, Greek, CJK cannot be shown | Accented Latin letters are shown without accents; other scripts need a bigger font (roadmap). |
| "Subtitles: first 512 lines" | very long file | Split the audio and the subtitles into parts. |
| Gap mode pauses in the middle of sentences | without subtitles, the pause detector splits at breaths | Use subtitles (exact boundaries), or raise *Gap length %*; turn gap mode off for fast speech. |
| Gap mode never pauses | music or no pauses in the speech | Gap mode needs pauses or subtitles. |

## Keil build errors

See [keil_setup.md](keil_setup.md#7-common-problems).

## Collecting information for a bug report

1. The output of `status` and `config`.
2. The UART log from boot until the problem.
3. The firmware version (`About` screen), the board (PCB or Discovery), the
   headset model.
4. For a comparison problem: the reference file, the attempt WAV
   (`keep_attempts=1`) and the `stats.csv` line.
