# Roadmap and feature ideas

Done in v1.0: everything in the [user manual](user_manual.md).

Done in v2.0: the ESP32 (Wi-Fi + Bluetooth) is replaced by the Bluetooth-only
module FSC-BT1036C, with no Wi-Fi and no second firmware
([bt_module.md](bt_module.md)). It adds remote protocol v3 (text messages over the
module's BLE service) and 16 ↔ 48 kHz conversion for practice over Bluetooth.

Done in v1.1, see [practice_features.md](practice_features.md):

| Feature | Where |
|---|---|
| Practice on the A-B range (and on one subtitle line) | `app/practice.c` `practice_start()` |
| Gap mode (listen – pause – repeat) | `app/app.c` `gap_process()` |
| Spaced repetition: Review list with Leitner boxes | `practice/review.c`, `ui.c` `draw_review()` |
| Subtitles / transcript (.srt, .vtt, .lrc) | `audio/subtitle.c` |
| Pitch / intonation contour, sentence-ending check | `practice/features.c` (YIN), `practice/intonation.c` |
| Detailed results on the phone (`R` message since 2.0) | `shared/remote_protocol.h`, `app/practice.c` `send_result()`, `tools/ble_remote/index.html` |

Below are the remaining suggestions, ordered by value for a language and
speech learner against effort. Each entry says where in the code it would go.

## First: confirm the Bluetooth module on real hardware

Before any new feature, run the 7 checks of [bt_module.md](bt_module.md)
section 7 on an FSC-BT1036 evaluation board or the first prototype:

* the I2S input as the send source;
* the microphone on I2S output;
* voice route without a call;
* headset key events;
* codec;
* the 48 kHz format in both routes.

Fallback if the I2S paths do not work as needed: feed the module's analog
line input from the WM8960 line output and take its analog output back
(hardware change; costs some audio quality). Ask Feasycom first: a firmware
setting may solve it.

## Next (small effort, high value)

| Feature | Why | How / where |
|---|---|---|
| **Narrowband mode for BT CVSD mics** | the upper mel bands are empty with 8 kHz HFP, which can cause false alarms | `compare.c`: skip the bands above 3.8 kHz when the headset uses CVSD. The module's `+CODEC=` event (AT manual 4.1.5) should tell which voice codec is in use: parse it in `bt_module.c` into `link_bt_state.codec` (kept in `g_app.bt_codec`, today always 0) |
| **Per-file speed memory** | slow podcasts, normal audiobooks | store `speed_x100` next to `last_pos_ms` in a small `/AUDIOBUDDY/files.csv` |
| **Sleep timer** | listening in bed | reuse the vibration timer's COUNTDOWN: fade out and power off |
| **Battery percentage on the watch** | already sent in `link_status`; just show it | watch app only |

## Later (medium effort)

| Feature | Why | How / where |
|---|---|---|
| **Tone-language feedback** | Chinese, Vietnamese, Thai: the tone of each syllable carries meaning | the pitch contour is already there (v1.1). Add syllable segmentation (energy peaks) and compare the tone shape per syllable instead of the whole phrase |
| **Subtitle text in the review list and on the phone** | see which sentence a weak phrase was | look up the cue at `start_ms` when the list is shown; add a short text field to `link_result` (protocol v3) |
| **Unicode subtitles** | Cyrillic, Greek, CJK | needs a larger font in flash (a 12×12 CJK subset is ~200 KB) and a UTF-8 renderer in `oled.c` |
| **Fluency metrics** | pauses, speaking rate, hesitations | from the VAD of the attempt: count pauses > 300 ms, syllable-rate estimate from energy peaks |
| **Equaliser / voice boost** | clearer speech on cheap earbuds | WM8960 has a 5-band EQ; or a biquad shelf in `audio_engine.c` |
| **Loudness normalisation** | files at very different levels | ReplayGain tags in MP3 (ID3 TXXX), or measure RMS over the first seconds |
| **USB mass storage** | copy files without removing the card | the STM32F407 has USB OTG FS; needs a USB-C with data lines (PCB rev B) and a USB MSC class over the SD driver |
| **Folder playlists / M3U** | course structure | parse `.m3u` in `files.c` |
| **AAC / Opus / FLAC** | other formats | FLAC: dr_flac fits (RAM ~10 KB). AAC: licensing and RAM are a problem on the F407. |

## Bigger (needs hardware or a lot of work)

| Feature | Why | Notes |
|---|---|---|
| **Keyword-level feedback** ("you said X instead of Y") | the feedback a learner really wants | needs a phoneme recogniser; too big for the F407. Option: a phone app over BLE doing the recognition, while Audio Buddy keeps the timing and the UI. |
| **Phone app** (Android) | sync of stats, history charts | the BLE messages, including the practice result, are defined in [ble_gatt.md](ble_gatt.md); the web page already shows results. A native app would add history and charts |
| **LE Audio (LC3)** | lower latency, better mic quality than HFP | needs a BLE-audio-capable radio (nRF5340; the FSC-BT1036C is Bluetooth 5.2 Classic + BLE, without LE Audio) |
| **Two-way "conversation" mode** | practise dialogues: device plays role A, the user speaks role B | needs a dialogue file format (two-track WAV or a cue list) |
| **Hearing-protection limiter** | children, long sessions | WHO safe-listening: limit dB × time; needs per-headset calibration |

## Engineering backlog

* Measure on hardware: CPU load per pipeline stage (DWT cycle counter around
  `engine_process`), the STOP current, and the battery runtime. Write the
  results into [architecture.md](architecture.md).
* Tune the melody check (`INTO_GOOD_DEV_ST`, `INTO_BAD_DEV_ST`, `INTO_END_CHANGE_ST`
  in `practice/intonation.h`) with real voices; it was tuned on synthetic
  speech only.
* Measure the YIN cost per frame on hardware (DWT cycle counter around
  `yin_pitch()`).
* Tune the comparison with real voices: collect 20–50 attempts with
  `keep_attempts=1`, then re-run the parameter sweep on them (the sweep
  method is in `tests/host/test_main.c` / `abtool compare`).
* CI: run `tests/host/build.ps1` and both compile checks on every push
  (GitHub Actions `windows-latest`, `pip install ziglang`).
* Measure the Bluetooth module's current in RESET (power-off) and while
  streaming; update the power budget in `hardware/README.md`.
* A HAL-free I2S + DMA unit test on the Discovery board: loop I2S2 TX → RX
  with a jumper and check for bit-exact data (catches slot and format errors).
