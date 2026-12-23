English | [简体中文](testing.zh-CN.md)

# Testing

There are three levels. The first two need no hardware and run in under a
minute on any Windows PC; run them before every commit.

| Level | Command | Checks | Needs |
|---|---|---|---|
| 1. PC unit tests | `tests\host\build.ps1` | algorithms and protocol, numerically | any C compiler (gcc/clang/zig) |
| 2. ARM compile check | `tests\target\compile_check.ps1 [-Discovery]` | every firmware file compiles for Cortex-M4F with `-Wall -Wextra`, no warnings; the STM32Cube HAL compiles; everything links into the board's flash / SRAM / CCM | zig (or another clang) |
| 3. On hardware | checklist below | drivers, timing, audio, Bluetooth | board, headset, SD card |

Set `$env:AB_PYTHON` to a Python that has `ziglang` installed (see
[offline_setup.md](offline_setup.md)) if no gcc/clang is on PATH.

## 1. PC unit tests (`tests/host`)

```powershell
powershell -ExecutionPolicy Bypass -File tests\host\build.ps1
```

This builds `build\host\unit_tests.exe` and `build\host\abtool.exe` from the
same sources as the firmware (with `HOST_BUILD` defined, the file layer is
`tests/host/afile_stdio.c`), then runs the tests. Expected result:
`320 passed, 0 failed` (v2.0 + USB drive + USB keyboard / mouse).

| Test | What it proves |
|---|---|
| `test_timestretch` | output length = input / speed (test limit ±2 %, measured ±0.7 %) at 0.5…2.0×; a 440 Hz tone stays at 440 Hz (limit ±6 Hz, measured 439–441); 1.0× is bit-exact; changing speed while running works |
| `test_resampler` | output length matches the rate ratio; a 1 kHz tone stays at 1 kHz; 48→16 kHz removes a 12 kHz tone (alias < −20 dB) |
| `test_wav_roundtrip` | the WAV writer + reader return the same samples and format (22.05 kHz stereo); seeking lands on the right sample |
| `test_wav_malformed` | hand-made broken WAV files: data size 0, 0xFFFFFFFF, larger than the file → "to the end of the file", samples still right; a chunk length that would wrap around (0xFFFFFFF8 / 0xFFFFFFFF) → error -7 instead of an endless loop; an empty chunk before `fmt ` is skipped |
| `test_click` | single, double, long (+ repeat + release) with realistic timings; contact bounce is not a double click |
| `test_remote_protocol` | phone/watch messages: encode → decode round trip; garbage and a changed digit are rejected (checksum); a hand-typed lower-case message ending in `\n` is accepted; the longest message (result) fits; packed struct sizes (`link_status` 48, `link_alert` 36) and the size (158) and byte offsets of `link_result`, which the BLE docs and the web page rely on |
| `test_bt_module` | the AT dialogue with a fake module, no hardware: start-up configuration (a wrong `+I2SCFG` is fixed, then reboot and check again); `BT_EVT_READY`; phone data split over two `+GATTDATA` lines; a bad message is dropped; `AT+GATTSEND` carries a decodable message; connect → `AT+AUDROUTE=1`; our own route changes are **not** keys, a headset pause/resume **is** one key each; HFP connected if missing; voice route; headset hang-up → key + voice link reopened; unexpected module restart → wait, configure again; pairing picks the nearest **audio** device (class of device), not the phone; `ERR` counted |
| `test_rate3` | 16 ↔ 48 kHz conversion for the module: each filter phase has gain 1; a 1 kHz tone keeps its frequency and level (±1 %) both ways, also when processed in interrupt-sized blocks; images + error after ×3 up < −50 dB; a 20 kHz tone at 48 kHz is attenuated > 70 dB by ÷3 down |
| `test_compare` | synthetic speech: a correct attempt by another "voice", at other speeds and with silence → score ≥ 75 and at most one segment (in practice 94–100 and none); a wrong syllable → a segment covering it, and its "your voice" range reaches the end of that syllable (also when it is held 2.5× longer); a silent attempt → `NO_SPEECH_USER` |
| `test_phrase_tracker` | three spoken phrases with pauses → exactly 3 starts and 3 ends |
| `test_pitch` | YIN measures synthetic voices at 85, 120, 210 and 330 Hz within 3 %; silence is unvoiced |
| `test_intonation` | same melody → melody 100 and the same ending; a rising question spoken falling → low score (14) and "falls"; monotone → in between (55), "flat"; the 25-point wrong-ending penalty is taken after the 100 cap (exact score 75 on hand-made contours) |
| `test_subtitles` | SRT/VTT time parsing; text folding (UTF-8 and Windows-1252, tags, quotes); an SRT with BOM, CRLF, a two-line and an empty cue; an LRC with several tags per line and `[offset:]`; next/previous cue |
| `test_subtitle_words` | word times from enhanced-LRC and WebVTT word tags, the LRC offset, a missing first tag; the length-based estimate (exact numbers); dashes and HTML tags are not words; more than 24 words; which words a wrong part marks (inside a word, at a word edge, whole line, outside); a real `.lrc` file, tags hidden on the display |
| `test_review` | day numbers across months and leap years; Leitner intervals; a `stats.csv` with old (6-number) and new (7-number) lines and a comma in a file name → the right phrases are due, in the right order; the pass rule is the practice screen's (score ≥ pass **and** no wrong parts: a 95 with one wrong part stays due) |

| `test_usb` (`test_usb.c`) | **USB drive** without hardware. Control requests: device / configuration / string descriptors (VID/PID, mass-storage interface, bulk endpoints, UTF-16 serial), replies clipped to wLength, SET_ADDRESS / SET_CONFIGURATION, GET_STATUS halt bits, CLEAR/SET_FEATURE, Get Max LUN, Bulk-Only reset, unknown requests stalled. Mass storage with a fake computer and a RAM disk: no medium → NOT READY; unit attention once the card appears and after a swap (card re-initialised); INQUIRY, READ CAPACITY, READ FORMAT CAPACITIES, MODE SENSE; WRITE then READ 10 sectors across buffer chunks, neighbours untouched; LBA out of range; the BOT length cases (host expects more → residue + stall; less or wrong direction → phase error; extra OUT data → stall); SD read and write errors → sense codes; invalid CBW → both endpoints stay stalled until the reset recovery; SYNCHRONIZE CACHE; eject (reported only after its status is sent) |
| `test_hid` (`test_hid.c`) | **USB keyboard / mouse** without hardware, against fake devices built from the HID 1.11 appendix B descriptors, a wheel mouse and a wireless receiver (keyboard + mouse with report ID 2, 16 buttons, 12-bit X/Y, wheel, pan): configuration parser (interfaces, endpoints, truncated descriptors); report descriptor parser (bit positions of buttons / wheel, report IDs, boot fallback); the exact enumeration request sequence (SET_ADDRESS, SET_CONFIGURATION, SET_PROTOCOL, SET_IDLE); key down / up / auto-repeat (500 ms, then 80 ms), modifiers, ErrorRollOver ignored; mouse buttons and wheel; refusals: hub, USB drive, dead device, device dying while running → "device stopped answering". The host driver `usb_host.c` (HAL_HCD) is compile- and link-checked only |

The test speech is generated by `tests/host/synth.c` (formant synthesis of
vowel/consonant sequences), so the tests need no audio files.

### abtool: run the algorithms on real files

```
build\host\abtool.exe info     <file>
build\host\abtool.exe decode   <in.mp3|wav> <out.wav>
build\host\abtool.exe stretch  <in> <out.wav> <speed 0.5..2.0>
build\host\abtool.exe phrases  <in>
build\host\abtool.exe compare  <reference> <attempt> [sensitivity=1.0] [ref_start_ms ref_end_ms]
```

`compare` prints the score, the segments and a per-frame cost table. This is
the way to tune the comparison with real voices:

1. On the device, set `keep_attempts=1` and practise some phrases.
2. Copy `/AUDIOBUDDY/PRACTICE/A*.WAV` and the original file to the PC. The
   phrase times are in `stats.csv`.
3. Run `abtool compare original.mp3 A00012.WAV 1.0 12340 15120` and look at
   where the costs rise.
4. Change `cmp_default_config` in `practice/compare.c`, rebuild, and repeat.
   Re-run the unit tests so the synthetic cases still pass.

## 2. ARM compile check (`tests/target`)

```powershell
powershell -ExecutionPolicy Bypass -File tests\target\compile_check.ps1
powershell -ExecutionPolicy Bypass -File tests\target\compile_check.ps1 -Discovery
```

What it does:

1. compiles the 50 firmware files (everything under `firmware/stm32/src`,
   FatFs, and Keil's `system_stm32f4xx.c` of the board from `keil/RTE/Device/`)
   with `-Wall -Wextra`, and the same defines as Keil (`USE_HAL_DRIVER
   HSE_VALUE=8000000`, device, `BOARD_DISCOVERY`). Any warning counts;
2. compiles the 29 files of the STM32Cube HAL
   (`firmware/stm32/third_party/stm32f4xx_hal_driver/Src`). They are ST's code,
   unchanged, so their warnings are counted apart and do not fail the check;
3. checks the startup file's `Stack_Size` and the scatter file's
   `ScatterAssert` (section 3 of [keil_setup.md](keil_setup.md));
4. runs `tests/target/link_check.py`: links all objects with ld.lld (from zig)
   into the board's real flash, SRAM and CCM, with the layout of the `.sct`
   file (CCM = `AB_CCM` data + the 0x6000 stack, SRAM = the rest + the 0x200
   heap) and the vector table taken from the startup file. It fails on a
   symbol defined twice, a symbol used but defined nowhere (C library
   functions excepted: the C library is not linked here, Keil links
   MicroLIB), or an overflow, and prints the sizes.

Expected, PCB build (STM32F429) first, then `-Discovery` (STM32F407):

```
ok   HAL v1.8.6: 29 files compiled (0 with warnings from ST's code)
ok   link STM32F429VIT6 (100 vectors): flash 251912 of 2097152, SRAM 129652 of 196608 (66956 free, heap included), CCM 65320 of 65536 (216 free, stack 0x6000 included)
STM32F429xx, BOARD_DISCOVERY=0: 50 files, 0 failed, 0 with warnings

ok   HAL v1.8.6: 29 files compiled (0 with warnings from ST's code)
ok   link STM32F407VGT6 (91 vectors): flash 249288 of 1048576, SRAM 129636 of 131072 (1436 free, heap included), CCM 65320 of 65536 (216 free, stack 0x6000 included)
STM32F407xx, BOARD_DISCOVERY=1: 50 files, 0 failed, 0 with warnings
```

The RAM figures in [architecture.md](architecture.md#6-memory) come from
this link step. They are close to Keil's but not equal (another compiler, no
C library): flash is a few KB low, RAM within a few hundred bytes. This does
not replace a Keil build: armlink, the scatter file itself and the real
startup code are only exercised by Keil.

Options:

| Option | Does |
|---|---|
| `-Discovery` | STM32F407G-DISC1 build (STM32F407VGT6) instead of the PCB (STM32F429VIT6) |
| `-Only a.c,b.c` | compile only these firmware files: quick check after editing a few files (no HAL, no link step) |
| `-Out <dir>` | folder for the `.o` files (default `build\compile_check`, or `build\compile_check_disco` with `-Discovery`), e.g. to run both boards at the same time |
| `-Define <name=value>` | extra defines, e.g. `-Define AB_TESTPOINTS=1` to build with the [scope test points](testpoints.md) on |
| `-Cmsis <dir>` | use another folder holding all CMSIS headers instead of `firmware/stm32/third_party/cmsis` |

The compiler messages are captured even when the script's output is
redirected (`*> file`, `| ...`), so warnings are not lost in a log.

## 3. On hardware: bring-up checklist

Do it in this order. Each step needs only the previous ones. Keep the debug
UART open (115200) the whole time.

For timing questions (clicks, crackle, USB disturbing audio) build with the
scope test points on: TP1 shows each audio refill, TP2 the USB interrupt.
Pins, scope settings and what the readings mean: [testpoints.md](testpoints.md).

The drivers now run on the STM32Cube HAL ([design decision D6](design_decisions.md#d6-drivers-on-the-stm32cube-hal)),
and that version has not run on a board yet. Look at these first:
the boot log (step 1: no `HAL_PCD_Init failed` / `HAL_HCD_Init failed`,
`core 168000000 Hz` in step 2), audio on **both** I2S ports (steps 7 and
14–15: wired and Bluetooth; `E engine: rate ... not supported` means the
audio PLL did not lock), the SD card read speed (steps 6–8: MP3 with
`underruns 0`; the HAL version is estimated at ~330 µs per sector, not
measured), USB drive enumeration (step 27) and a USB keyboard (step 28:
host mode is now interrupt-driven).

| # | Step | Pass when |
|---|---|---|
| 1 | Power, SWD, flash | Keil downloads (target AudioBuddy_PCB for the STM32F429 board, Discovery for the STM32F407G-DISC1); UART shows `I stack: 0x6000 bytes in CCM, ok (needs 0x6000)` and `AudioBuddy v2.0 (Audio Buddy PCB, STM32F429VIT6) - type 'help'` (Discovery: `(STM32F407G-DISC1, STM32F407VGT6)`) |
| 2 | Clocks | the boot log says `core 168000000 Hz`; `time` advances in real seconds |
| 3 | I2C | `i2c` lists 0x1A (WM8960) and 0x3C (OLED) |
| 4 | Display | the start screen is shown; no garbage at the left edge (SH1106 vs SSD1306 offset) |
| 5 | Buttons, knob | each press gives a tick vibration; the knob changes speed on the player screen |
| 6 | SD card | `ls` lists the files; `/AUDIOBUDDY/config.ini` is created |
| 7 | WAV, wired | `play /test.wav`: clean sound on headphones; `status` shows `underruns 0` after a minute |
| 8 | MP3 | an MP3 plays; `status`: underruns stay 0 (CPU headroom) |
| 9 | Speed | turn the knob while playing: no pitch change, no clicks; 0.5× and 2.0× are intelligible |
| 10 | Speaker / jack | unplug headphones → speaker; plug in → headphones |
| 11 | Wired mic | menu → Voice memo; the WAV in `/RECORD` sounds right; try `mic_source` 1 and 2 |
| 12 | Headset button | 4-pole headset: click = play/pause, double = stop |
| 13 | Bluetooth module | the boot log shows `bt: module ready: <version>`; `status` shows the module version and `errors 0/0`; then do the bring-up and the 7 checks in [bt_module.md](bt_module.md) sections 7–8 |
| 14 | A2DP | pair a headset (hold BT): music plays; the headset keys work (`bt log on` shows what the module reports); double click stops |
| 15 | HFP + mic | double-click BT (voice mode): `+HFPAUDIO=1` in the log; Voice memo records the headset mic at the right pitch (the 16 ↔ 48 kHz conversion works) |
| 16 | Practice | play speech, press PRACTICE, repeat correctly → high score; say a wrong word → it is marked |
| 17 | BLE watch | `tools/ble_remote/index.html` in Chrome: connect, control playback, status updates |
| 18 | Vibration timer | interval 1 min: vibrates each minute, also while the device is off |
| 19 | Power | power off/on keeps the position; check the off-current with a meter |
| 20 | Endurance | play MP3 over BT for an hour: no underruns, no disconnects, no reset |
| 21 | Subtitles | copy `x.mp3` + `x.srt` (and once an `.lrc`): lines appear in time, PREV/NEXT jump by line, `sub` on the console shows the cue count |
| 22 | Gap mode | knob triple click: the player pauses after each phrase, *Repeat now* counts down, then playback continues; PLAY skips the pause |
| 23 | A-B / line practice | set A-B, press PRACTICE: the title says `A-B`; on a file with subtitles the title says `Line` and the text is shown |
| 24 | Melody | ask a question with a rising ending, then say it falling: MENU on the result shows the two curves, "Ending: should rise" for the second |
| 25 | Review | set the clock, fail one phrase and pass another: MENU → Review lists the failed one first; selecting it opens the file and practises that phrase |
| 26 | Phone results | web remote connected: the *Last practice result* card updates after each attempt; the Gap mode / Review / Words-melody buttons work |
| 27 | USB drive | `status` shows `usb: vbus 1` with a cable; on a computer: the drive appears within 2 s (screen *USB drive*); copy a 50 MB MP3, time it, compare the file (Windows `fc /b`, Linux `cmp`); eject → toast *Ejected*, the device plays the new file. Repeat on Windows, macOS and Linux; unplug without eject → card back; a wall charger does not stop playback; `usb_drive 0` → charge only |
| 28 | USB keyboard / mouse | the 16 checks in [usb_keyboard.md section 9](usb_keyboard.md#9-bench-checks-to-do-nothing-below-has-been-run-yet), Discovery board first (no new hardware): keyboard, mouse and a wireless receiver are found within 1 s; every key does what the key map says; unplug / replug 20× without a stuck key; a hub or a USB drive is refused; the 1 A load test switches the 5 V off. PCB: `i2c` also lists 0x60 (TUSB320); the MCU held in reset still charges; with a keyboard measure the battery current |

Record the results (and the measured current) in the commit message or in
`hardware/README.md`.
