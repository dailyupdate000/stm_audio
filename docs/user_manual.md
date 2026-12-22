English | [简体中文](user_manual.zh-CN.md)

# Audio Buddy: user manual

Audio Buddy is a pocket player for language and speech practice. It plays MP3
and WAV files to a Bluetooth headset, wired headphones or its speaker. You can
change the speed while it plays without changing the pitch. It can also
listen to you repeat a phrase and show which parts were different from the
original.

## 1. Quick start

1. Copy `.mp3` or `.wav` files to a microSD card formatted **FAT32** (or
   FAT16). exFAT is not supported, so reformat 64 GB+ cards as FAT32. Folders are fine.
   Later you can copy files without taking the card out: connect the device
   to a computer with a USB cable ([USB drive](#usb-drive)).
2. Insert the card and hold **PLAY** for 1 s to switch on.
3. Press **PLAY**: the first file starts.
4. Turn the **knob** to change the speed (0.50×–2.00×). Press the knob once
   to switch the knob between *speed* and *volume*.
5. **Double-click PLAY** (or the headset button) to stop.

Bluetooth headset: hold **BT** for 1 s (pairing), put the headset in pairing
mode, and wait for "Headset connected" plus a short vibration. Later, it
reconnects by itself at power on, or with a single press of **BT**.

## 2. Buttons

Six buttons and a push knob. *Click* = short press. *Double* = two clicks
within 350 ms (setting `double_click_ms`). *Long* = hold for 700 ms
(`long_press_ms`). A tiny vibration confirms each press.

### Player screen

| Button | Click | Double click | Long press |
|---|---|---|---|
| **PLAY** | play / pause | **stop** | keep holding (about 2 s in total) → power off |
| (PLAY) | triple click: start practice | | |
| **PREV** | previous phrase (or rewind `skip_s`) | previous file | rewind while held |
| **NEXT** | next phrase (or forward `skip_s`) | next file | fast-forward while held |
| **PRACTICE** | start / stop practice | A-B repeat (A, B, off) | voice memo start / stop |
| **MENU** | open menu | add bookmark | (in lists: back to player) |
| **BT** | reconnect last headset | toggle *music quality* / *voice + mic* | pairing |
| **Knob** turn | speed or volume | | |
| **Knob** press | switch knob speed ↔ volume | reset speed to 1.00× | **lock / unlock all buttons** |
| (Knob) | triple click: **gap mode** on / off | | |

"Phrase" means a stretch of speech between pauses. The player finds the
phrases while it plays, so PREV/NEXT jump sentence by sentence in speech
recordings. If the file has subtitles, they jump **subtitle line by line**
instead. Where no phrase is known yet (or in music), they skip `skip_s`
seconds.

### Headset button (Bluetooth or wired 4-pole headset)

The same simple map as on most phones:

| Headset button | Wired 4-pole headset | Bluetooth headset |
|---|---|---|
| click | play / pause | play / pause |
| **double click** | **stop** | **stop** |
| triple click | start / stop practice | start / stop practice |
| long press | next phrase (in practice: replay the next wrong part) | – |
| volume keys | – | the headset's own volume |

How the Bluetooth module reports keys: it tells Audio Buddy that the headset
paused or resumed the music, or ended the voice link, and Audio Buddy counts
these as presses. Allow a little more time between the two presses of a
double click than on the device buttons (the double-click setting + 0.25 s).
Some headsets turn a double press into "next track" or the voice assistant
by themselves. Then the double click cannot be seen; use the device's PLAY
button instead. See [bt_module.md](bt_module.md#6-headset-buttons).

### Practice screen

| Button | Click | Double click | Long press |
|---|---|---|---|
| **PLAY** | while listening: skip to *your turn*; on the result: **retry** | stop practice | |
| **NEXT** | next phrase | | |
| **PREV** | hear the original phrase again | previous phrase | |
| **PRACTICE** | replay the next wrong part (original) | hear your own attempt | stop practice |
| **Knob** turn | on the result: select a wrong part; otherwise: speed of the original | | |
| **Knob** press | replay the selected wrong part | | |
| **MENU** | on the result: switch **words ↔ melody** view; otherwise stop practice | | stop practice |

### Menus and lists

PREV / NEXT or the knob move the cursor. PLAY or the knob press selects. MENU
goes back. A long MENU press returns to the player.

## 3. Shadowing practice: "compare with the original"

1. Play a file and pause on (or just before) the phrase you want to practise.
2. Press **PRACTICE**. Audio Buddy:
   * plays the phrase (**LISTEN**), at the current speed,
   * beeps and vibrates twice (**YOUR TURN**),
   * records you until you are silent for `end_silence_ms` (default 1.2 s),
   * analyses for about 0.1–0.3 s,
   * shows the **RESULT**.
3. The result screen shows:
   * a **score** from 0 to 100,
   * **mel NN**: the melody (intonation) score, see 3.1,
   * a **timeline** of the phrase, with the wrong parts marked; or, when
     you practise a subtitle line, **the sentence with the wrong words in
     inverse video** (`est` = word positions estimated, because the subtitle
     file has no word time tags; see
     [practice_features.md](practice_features.md#which-word-was-wrong)),
   * the list of wrong parts:
     * **wrong**: you said something different, or unclear,
     * **missing**: a part of the original that you left out,
     * **extra**: something you added.
4. Use the knob to pick a wrong part and press the knob to hear that part of
   the original. Press PRACTICE twice to hear yourself.

**Your speed does not need to match.** The comparison first stretches your
attempt to the length of the original, then aligns the two in time
(dynamic time warping). Speaking 0.6× or 1.6× as fast as the original is fine.
Pauses at the start and end are ignored. The display also shows how fast you
spoke compared with the original.

Tips:

* Use a headset microphone (wired or Bluetooth) in a quiet room.
* With a Bluetooth headset, Audio Buddy switches it to *voice mode* (HFP) for
  the microphone during practice. Sound quality drops to phone quality in that
  mode; this is a Bluetooth limit. After practice it switches back.
* The comparison checks *sound*, not grammar. It catches wrong, missing and
  extra sounds and words. It cannot judge accent fine points as a teacher
  would.
* Too strict or too lenient? Change **Strictness** (`sensitivity_x100`) in
  Settings. 100 is the default; 70 is lenient and 150 is strict.
* With **Auto next** on, a score ≥ `pass_score` goes on to the next phrase
  automatically.

Every attempt is logged to `/AUDIOBUDDY/stats.csv`, which you can open in a
spreadsheet. With **Keep attempts** on, each attempt is also saved as a WAV in
`/AUDIOBUDDY/PRACTICE/`.

The new learning features are explained in full, with pictures, in
[practice_features.md](practice_features.md). In short:

### 3.1 Melody check

![Melody view](images/screen_melody.svg)

Press **MENU** on the result to see your melody (solid line) over the
original's (dotted). The last line says whether the sentence **ending** rises
or falls like the original. That is the difference between a question and a
statement. Both melodies are measured relative to each speaker's own voice, so
a low voice can copy a high one. Settings → **Melody check** turns it off.

### 3.2 Which phrase is practised

The title of the practice screen tells you:

* **A-B**: the A-B repeat range is set, and exactly that range is practised
  (at most 12 s);
* **Line**: the file has subtitles, and the current line is practised. Its text
  is shown while you listen and speak;
* **Practice**: the phrase found by the pause detector;
* **Review**: started from the review list.

### 3.3 Review list

**MENU → Review (due today)** lists the phrases you should practise again,
most urgent first. A phrase you fail comes back today; a phrase you pass comes
back after 1, 2, 4, 8… days (Leitner boxes). Select one to practise it. The
list is built from `stats.csv`, so it needs no setup, but the clock must be
set.

## 4. Speed control

* 0.50× to 2.00× in steps of `speed_step` (default 0.05). Change it any time
  while playing; the pitch does not change.
* Double-click the knob to go back to 1.00×.
* The speed is kept for the next file and after power off.
* Best quality is for speech. Very fast music (above 1.5×) can sound
  "phasey"; this is normal for time-stretching.

## 5. Vibration timer (menu → Vibration timer)

| Mode | What it does |
|---|---|
| **Interval** | vibrates every N minutes, e.g. "say it aloud again", posture, drink |
| **Countdown** | vibrates once after N minutes (study session) |
| **Pomodoro** | N minutes work → 5 min break → ...; a 15 min break after every 4th round |
| **Alarm** | every day at HH:MM (`alarm_hour`, `alarm_min`) |

Choose the mode and minutes, then select *Start*. Select *Stop* (or pick the
timer again) to end it. The timer keeps running while the device is switched
off: it wakes up to vibrate. A connected smartwatch also gets the alert.
Set the clock first: Settings → *Clock hour* / *Clock min*.

## 6. Other functions

* **Subtitles**: put `name.srt`, `name.vtt` or `name.lrc` next to `name.mp3`.
  The player shows the current line, and PREV/NEXT jump line by line.
  Settings → **Subtitles** turns the display off.
* **Gap mode** (knob triple click): after every phrase the player pauses so
  you can repeat it aloud, then continues by itself. The display shows
  *Repeat now* with a countdown. The pause is the phrase length × **Gap
  length %** (default 120 %) + 0.5 s. PLAY skips the rest of a pause.
* **A-B repeat**: double-click PRACTICE at A, again at B. The part between
  them loops; a third double click turns it off. PRACTICE while A-B is set
  practises exactly that range.
* **Bookmarks**: double-click MENU. The list is under menu → Bookmarks; select
  one to jump there. Stored in `/AUDIOBUDDY/bookmarks.csv`.
* **Voice memo**: long press PRACTICE, or menu → Voice memo. It records to
  `/RECORD/MMDD_hhmmss.WAV`. Press PLAY or MENU to stop. "Cannot create
  file" means the card is full, write-protected or missing.
* **Resume**: when switched on, playback continues where you stopped (`resume=1`).
  The position and any changed settings are written to the card about 5 s
  after playback stops (pause, stop, end of file, unplugging, ...) and when you
  switch off. Nothing is written while audio plays, so that the card never
  interrupts the sound: if the battery dies or the device resets during
  playback, it resumes at the last pause.
* **Repeat / shuffle**: Settings → Repeat: off, file, folder or shuffle.
* **Button lock**: long press on the knob, for the pocket.
* **Auto off**: after `auto_off_min` idle minutes (default 15; 0 = never).
* **Statistics**: menu → Statistics shows today's attempts, average score and
  minutes practised, plus all-time attempts.

## 7. Outputs and inputs

| Output | How | Notes |
|---|---|---|
| Bluetooth headset or speaker | BT button | *Music quality* (A2DP, SBC) or *voice + mic* (HFP, 8 or 16 kHz). Module: FSC-BT1036C, Bluetooth only (no Wi-Fi) |
| Wired headphones / headset | 3.5 mm jack | Plugging in switches over; 4-pole (CTIA) headsets give a mic and a button |
| Speaker | built in | Used when nothing else is connected |

Microphone: the Bluetooth headset mic (in voice mode), the wired headset mic,
or the on-board mic (`mic_source`: 0 auto, 1 headset, 2 on-board).

If the Bluetooth headset disconnects, playback **pauses**; it never switches
to the speaker loudly.

## 8. Smartwatch and phone remote

Audio Buddy is also a Bluetooth LE device ("AudioBuddy" by default, setting
`bt_name`). A watch or phone can:

* play / pause / stop / next / previous, change speed and volume,
* start practice, replay wrong parts, add bookmarks, start the vibration timer,
* show the file, position, speed, last score and battery,
* receive alerts (timer, practice result, low battery) and vibrate,
* show the **full practice result**: the coloured timeline, both melody
  curves, the ending and the list of wrong parts,
* switch gap mode, start the most urgent review phrase, and switch the
  device's result view.

Ready to use without writing an app: open `tools/ble_remote/index.html` in
Chrome or Edge on a phone or PC (Web Bluetooth). Developers of watch apps
(Wear OS, watchOS, Garmin...) find the full protocol in
[ble_gatt.md](ble_gatt.md).

## 9. SD card layout

```
/                       your audio (any folders), with optional subtitles:
                        unit3.mp3 + unit3.srt (or .vtt / .lrc) in the same folder
/AUDIOBUDDY/config.ini  settings (created on first start)
/AUDIOBUDDY/stats.csv   practice log
/AUDIOBUDDY/bookmarks.csv
/AUDIOBUDDY/PRACTICE/   attempts (ATTEMPT.WAV, or A00001.WAV... with keep_attempts=1)
/RECORD/                voice memos
```

Supported files: **MP3** (MPEG-1/2/2.5 layer III, 8–48 kHz, CBR or VBR, mono
or stereo) and **WAV** (PCM 8/16/24/32-bit or float, any channel count, of
which the first two are used). File names may be long and in UTF-8 (FAT
LFN). The display font is ASCII only, so other letters show as `?`. At most 64 entries are listed per
folder (sorted A–Z), so use sub-folders for large collections.

**Changing the card while switched on** is allowed. On removal the device
stops playback, practice or recording, shows *Card removed* and leaves the
Files screen; a recording is closed with what was written so far. When a
card is inserted it is mounted (*Card inserted*, the list shows its root);
*Card not readable* means it is not FAT32/FAT16 or has a bad contact. The
last file is not reopened by itself: pick it in Files. This needs the card
socket's card-detect switch; on the Discovery prototype with a breakout
without one (the default `SD_HAS_DETECT 0` in `board/board.h`) swap the card
only while switched off.

### <a id="usb-drive"></a>Copy files from a computer (USB drive)

The device can act as a USB drive, so you can add, delete or rename files
without taking the card out.

![USB drive screen](images/screen_usb.svg)

1. Switch the device on and connect it to the computer with a USB data cable
   (PCB: the USB-C port; Discovery prototype: the micro-USB socket **CN5**,
   not the ST-LINK socket). Some cheap cables only charge: use another one if
   nothing happens.
2. After 1–2 seconds the device stops playback (the position is saved),
   vibrates briefly and shows **USB drive**. The computer shows a new drive
   (Windows: in Explorer under *This PC*; macOS: on the desktop / in Finder;
   Linux: in the file manager). No driver or app is needed.
3. Copy files as with any USB stick. The screen shows how much was read and
   written; `*` in the title blinks while the computer works on the card.
4. **Eject the drive on the computer** (Windows: right-click → *Eject*;
   macOS: drag to the bin / ⏏; Linux: *Eject* or *Unmount*). The device then
   gets the card back at once (toast *Ejected*), reopens the last file paused
   and lists the folder. Unplug the cable whenever you like.

While the computer has the card, the device cannot play, record or practise
(buttons and the phone/watch answer *USB drive: eject first*); volume, speed
and timers still work, and the battery charges. Unplugging without ejecting
also gives the card back, but files the computer was still writing can be
damaged, the same as pulling a USB stick out too early.

* **Leave USB mode without unplugging**: hold **MENU** (long press). Eject on
  the computer first. USB stays off until you unplug the cable.
* **Charge only, no USB drive**: Settings → *USB drive* → off (`usb_drive = 0`).
  A wall charger never starts USB mode anyway, so playback continues while
  charging from a charger.
* The device must be switched on. Switched off, the cable only charges.
* Speed (estimated, not measured yet): about 0.5–0.9 MB/s reading, less for
  writing, depending on the card. A 60-minute 128 kbit/s MP3 (≈ 58 MB) takes
  roughly 1–2 minutes. Copy big collections with a card reader.
* Settings in `config.ini` edited on the computer are read at the next
  start, not when USB mode ends.
* How it works and how to debug it: [usb_drive.md](usb_drive.md).

### <a id="usb-keyboard"></a>USB keyboard and mouse

A normal USB keyboard, a USB mouse or the receiver of a wireless keyboard /
mouse set can control the player: plug it into the USB port through an
**OTG adapter** (PCB: USB-C plug → USB-A socket, the kind sold for phones;
Discovery prototype: a micro-USB OTG adapter in **CN5**). After about half a
second the display shows *Keyboard ready*, *Mouse ready* or *Keyboard +
mouse ready*.

![Keyboard and mouse controls](images/usbkb_keymap.svg)

* **Space** works like PLAY: click = play / pause, **double = stop**.
  **Left / Right** work like PREV / NEXT, **Esc** like MENU, **P** like
  PRACTICE, **B** like BT and **Tab** like pressing the knob. Click, double
  click and hold mean the same as on the buttons (section 2).
* **Up / Down** or **[ / ]**: speed. **− / +**: volume. **1**: normal speed.
  **PgUp / PgDn**: previous / next file. **Home**: back to the start.
  **Shift + Left / Right**: jump back / forward. **S** stop, **R** record,
  **A** A-B repeat, **K** bookmark, **G** gap mode.
* In menus: arrows move or change a value, **Enter** = OK, **Esc** = back.
* Mouse: left = PLAY, right = MENU, wheel click = PRACTICE, the side
  buttons = PREV / NEXT, the **wheel turns the knob**.
* While the keyboard is plugged in, the battery powers it: the device does
  **not charge**, and the USB drive is off. A keyboard costs roughly 1.5×
  its own current from the battery; unplug it when not needed.
* Not possible: Bluetooth keyboards (the Bluetooth module cannot connect to
  one), USB hubs or keyboards with a built-in hub, media keys, Caps Lock
  light.
* Off: Settings → *USB keyboard* (`usb_keys = 0`).
* Full key table, messages and troubleshooting:
  [usb_keyboard.md](usb_keyboard.md).

## 10. config.ini

Edit it on a PC, or with `set <key> <value>` on the serial console. Unknown
keys are ignored; values out of range are clamped. Lines starting with `;` or
`#` are comments.

| Key | Range | Default | Meaning |
|---|---|---|---|
| `speed_x100` | 50–200 | 100 | playback speed ×100, pitch unchanged |
| `speed_step` | 1–25 | 5 | speed change per knob click |
| `volume` | 0–100 | 60 | volume % |
| `repeat_mode` | 0–3 | 0 | 0 off, 1 file, 2 folder, 3 shuffle |
| `resume` | 0/1 | 1 | continue where you stopped |
| `skip_s` | 1–60 | 5 | rewind / fast-forward step, seconds |
| `double_click_ms` | 150–800 | 350 | max gap between the clicks of a double click |
| `long_press_ms` | 300–2000 | 700 | hold time for a long press |
| `vib_enabled` | 0/1 | 1 | vibration on/off |
| `vib_strength` | 30–100 | 80 | vibration strength % |
| `vib_mode` | 0–4 | 0 | timer: 0 off, 1 interval, 2 countdown, 3 pomodoro, 4 daily alarm |
| `vib_minutes` | 1–600 | 25 | timer minutes (interval / countdown / pomodoro work time) |
| `alarm_hour`, `alarm_min` | 0–23, 0–59 | 7, 0 | daily alarm time |
| `sensitivity_x100` | 50–200 | 100 | practice strictness (50 lenient … 200 strict) |
| `end_silence_ms` | 500–4000 | 1200 | your attempt ends after this much silence |
| `practice_auto_next` | 0/1 | 0 | next phrase after a passing score |
| `pass_score` | 0–100 | 80 | score needed to pass |
| `keep_attempts` | 0/1 | 0 | keep every attempt as a WAV |
| `mic_source` | 0–2 | 0 | wired mic: 0 auto, 1 headset, 2 on-board |
| `mic_gain_db` | 0–29 | 20 | mic boost dB: 0, 13, 20 or 29 (other values are rounded down) |
| `beep` | 0/1 | 1 | beep before recording |
| `pitch_feedback` | 0/1 | 1 | also judge the melody (intonation) |
| `gap_mode` | 0/1 | 0 | pause after every phrase so you can repeat it |
| `gap_percent` | 50–300 | 120 | gap length in % of the phrase length (+0.5 s) |
| `subtitles` | 0/1 | 1 | show the .srt/.vtt/.lrc file with the audio's name |
| `bt_auto_connect` | 0/1 | 1 | reconnect the last headset at power on |
| `bt_name` | text | AudioBuddy | Bluetooth / BLE name |
| `auto_off_min` | 0–120 | 15 | power off after N idle minutes (0 = never) |
| `contrast` | 1–255 | 143 | display contrast |
| `usb_drive` | 0/1 | 1 | a computer on the USB cable opens the card as a USB drive (0 = charge only) |
| `usb_keys` | 0/1 | 1 | a USB keyboard / mouse on an OTG adapter controls the player ([details](usb_keyboard.md)) |
| `last_file`, `last_pos_ms` | | | state, written by the device |

The exact defaults are in `settings_defaults()` in
`firmware/stm32/src/app/settings.c`. Delete `config.ini` to go back to them.

## 11. Lights and vibration

| LED | Meaning |
|---|---|
| green | playing or recording |
| blue | Bluetooth headset connected (also: steady blue during start-up) |
| red | battery below 10 % |

| Vibration | Meaning |
|---|---|
| tick | button press |
| two short | stopped / your turn to speak / headset disconnected |
| long–short | good practice score |
| five quick | wrong parts found |
| three long | timer or alarm finished |
| soft double pulse | battery low |

## 12. Battery

* The battery is shown in the status bar. At 3.55 V, "Battery low" appears and
  the watch is told. At 3.40 V the device saves its state and switches off.
* Charge over USB-C, from a charger or a computer (with a computer the card
  also becomes a USB drive, see [USB drive](#usb-drive)).
* Runtime has not been measured yet. Measure it on your build and note it here.

## <a id="serial-console"></a>13. Serial console (for developers and power users)

Use a 115200 8N1 terminal on the debug header (J2 on the PCB, PB6/PB7 on the
Discovery prototype). Type `help`.

```
ls [dir]            list audio files          play <path>   open + play
p                   play/pause                stop          stop
next | prev         next/prev phrase          seek <s>      jump to second
speed <50..200>     speed x100                vol <0..100>  volume
ab                  A-B repeat                bm            bookmark
practice            start/stop practice       err           replay next wrong part
rec                 voice memo start/stop     status        state dump
timer <mode> <min>  mode: off|interval|countdown|pomodoro; timer alarm [hh:mm]
vib <0..8>          test a vibration pattern  time [YYYY-MM-DD hh:mm]
bt pair|last|off|forget|a2dp|hfp              set <key> <value> / config
bt at <command>     send an AT command to the Bluetooth module (answer in the log)
bt log on|off       print every line the module sends
bt bridge           PC <-> module UART (Feasycom tools; reset to leave)
gap [on|off]        pause after each phrase   review        practise the most urgent phrase
range <a_s> <b_s>   practise a..b seconds     sub           subtitle status / current line
melody              result: words <-> melody view
i2c                 scan the I2C bus
reboot
```
