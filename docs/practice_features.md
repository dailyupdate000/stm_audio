English | [简体中文](practice_features.zh-CN.md)

# Learning features: subtitles, gap mode, A-B practice, melody check, review list, phone results

This guide explains the six learning features added in firmware 1.1 (since
2.0 the phone results travel over remote protocol v3, through the
Bluetooth-only module): what each one does, how to use it, how it works inside, and
where the code is. All pictures are in `docs/images/` and are drawn by
`tools/docs/gen_pictures.py`. The OLED pictures use the device's own 5×7 font
and the coordinates from `app/ui.c`, so they show the real display.

| Feature | One-line summary | Main code |
|---|---|---|
| [Subtitles](#1-subtitles) | the line being spoken is shown on the display | `audio/subtitle.c` |
| [Wrong words](#which-word-was-wrong) | the result names the words you said wrong | `audio/subtitle.c` (`sub_words`), `app/practice.c` (`map_words`) |
| [Gap mode](#2-gap-mode-listen--pause--repeat) | the player pauses after each phrase so you can repeat it | `app/app.c` (`gap_process`) |
| [A-B and subtitle-line practice](#3-which-phrase-is-practised) | practise exactly the range you chose, or one subtitle line | `app/practice.c` (`practice_start`) |
| [Melody check](#4-melody-intonation-check) | your pitch curve is compared with the original's | `practice/features.c` (YIN), `practice/intonation.c` |
| [Review list](#5-review-list-spaced-repetition) | weak phrases come back at growing intervals | `practice/review.c` |
| [Phone results](#6-detailed-results-on-the-phone) | the full result, with timeline and melody, on the phone | BLE message `R` (protocol v3), `tools/ble_remote/index.html` |

---

## 1. Subtitles

![Player with subtitles](images/screen_player_subtitles.svg)

### Use

Copy a subtitle file with the **same name** as the audio file into the same
folder:

```
/ENGLISH/unit3.mp3
/ENGLISH/unit3.srt      <- or unit3.vtt, or unit3.lrc
```

Open the audio file and the player shows the current line (three lines of 21
characters, word-wrapped; `~` at the end means the line was longer). Between
lines it shows the file name. Settings → **Subtitles** (`subtitles=1`) turns
the display on or off.

With subtitles, **PREV / NEXT jump line by line**, which is more exact than
the pause detector. PREV works like a CD player: one press goes back to the
start of the current line; a second press within 1.5 s goes to the line
before it.

Supported formats:

| Format | Example | Notes |
|---|---|---|
| SRT | `00:01:02,500 --> 00:01:05,000` + text | the usual format of film and course subtitles |
| WebVTT | `00:01:02.500 --> 00:01:05.000` | `WEBVTT` header, cue settings after the time are ignored |
| LRC | `[01:02.50]text` | song lyrics; several tags per line and `[offset:+300]` are supported. A line lasts until the next one, at most 10 s |

UTF-8 (with or without BOM) and Latin-1 files both work. The display can only
show ASCII, so accents are dropped (`é` → `e`) and typographic quotes become
plain ones. HTML tags such as `<i>` and ASS tags such as `{\an8}` are removed.

### Which word was wrong

![Result screen with the wrong words marked](images/screen_practice_words.svg)

When you practise a subtitle line, the result screen shows **the sentence
itself** instead of the timeline. Words you said wrong, or left out, are in
**inverse video**; the words of the error selected with the knob are
**underlined**. The alert on the phone or watch names them too, for example
`Score 74 - check: station?, bank.`

How precise this is depends on the subtitle file:

| Subtitle file | Word times | On screen |
|---|---|---|
| with **word time tags** (karaoke style) | exact | — |
| normal lines only | estimated | `est` next to your speed |

Word time tags look like this:

```
enhanced LRC:  [00:12.00]<00:12.00>Where <00:12.40>is <00:12.55>the <00:12.80>station?
WebVTT:        00:00:12.000 --> 00:00:14.000
               Where <00:00:12.400>is <00:00:12.550>the <00:00:12.800>station?
```

You do not have to type them. Free "forced alignment" tools find the time
of every word on a PC, and `tools/subtitles/words_to_lrc.py` (standard
Python, works offline) turns their JSON output into an enhanced LRC file:

```
whisperx lesson.mp3 --output_format json          # -> lesson.json (segments with words)
python tools/subtitles/words_to_lrc.py lesson.json lesson.lrc
```

or, if you already have the exact text, with aeneas (one word per line in
`lesson.txt`; the script joins the words into lines at `. ! ?`):

```
python -m aeneas.tools.execute_task lesson.mp3 lesson.txt "task_language=eng|is_text_type=plain|os_task_file_format=json" lesson.json
python tools/subtitles/words_to_lrc.py lesson.json lesson.lrc
```

Copy `lesson.lrc` next to `lesson.mp3`. Words the aligner could not time
(WhisperX skips some numbers and symbols) get no tag; the device estimates
them. Check the tool's own documentation for its current options.

A line without tags still works: its words are spread over the part of the
line where the original really speaks, in proportion to their length, with a
little extra after a comma or full stop. This is usually right to within one
word; short lines are more exact than long ones. A tag on only some words is
fine: the words between tags are estimated between them.

Limits:

* only when the practised phrase is **one subtitle line** (a phrase chosen
  with the line, by NEXT/PREV, or an A-B range that contains exactly one
  line). Otherwise the timeline is shown as before;
* it says which **word** sounded different, not which sound inside it (for
  example "th" said as "s"): the device compares sounds and does no speech
  recognition;
* up to 24 words per line are marked separately; the rest of a longer line
  counts as its last word.

How it works:

1. `compare_run()` finds the wrong parts as times in the original, as before,
   and also reports where the original's speech starts (`ref_speech_start_ms`).
2. `sub_words()` reads the line from the file once, removes the tags while
   noting every `<time>` tag and the word it belongs to, and splits the text
   into words (tokens with no letter or digit, such as `-`, are skipped).
3. Words without a tag get estimated start times (weights: letters + 2, +3
   after `, ; :`, +5 after `. ! ?`); each word ends where the next begins.
4. `sub_words_in_range()` marks a word when a wrong part covers at least half
   of it, or 100 ms of it, or when the word contains the middle of the wrong
   part. A word takes the strongest severity of the parts that mark it.
5. `draw_result_words()` in `ui.c` draws the line with the same word wrap as
   the player and keeps the selected error in view (3 lines of 21 characters).

### How it works

![Subtitle index](images/subtitle_index.svg)

A one-hour course easily has 1000 lines and 60 KB of text, but there are only
about 5 KB of RAM to spare. So the text stays on the SD card, and the device
keeps only an **index**: for every line its start time, its length and where
its text begins in the file. That is 8 bytes per line, and up to 512 lines fit
in 4 KB.

* `sub_open()` only opens the file. Playback starts at once.
* `sub_process()` is called on every pass of the main loop. It reads 256 bytes
  and adds the lines it finds to the index, so indexing never blocks the audio.
  A one-hour SRT is indexed in about one second.
* `sub_text_at(pos)` does a binary search over the index for the line at
  `pos`, reads that one line from the file and cleans it up. The result is
  cached, so the file is read once per line, not ten times a second.
* LRC lines may be out of order (repeated refrains have several time tags), so
  new entries are inserted in sorted order.

Limits: 512 lines per file (a toast *Subtitles: first 512 lines* says so;
later lines are ignored); 120 characters of text per line. Files that are not
valid UTF-8 are read as Windows-1252 / Latin-1, one byte per letter.

---

## 2. Gap mode: listen – pause – repeat

![Gap mode timeline](images/gap_mode.svg)

![Gap mode on the display](images/screen_gap.svg)

### Use

**Triple-click the knob** (or Settings → Gap mode, the phone button
*Gap mode*, or `gap on` on the console). After every phrase the player
pauses, shows **Repeat now** with a countdown bar and gives a short vibration
(handy when the device is in a pocket). Repeat the phrase aloud
(*shadowing*); the player then continues by itself.

* Pause length = phrase length × **Gap length %** + 0.5 s. Default 120 %, so
  a 2 s phrase gives a 2.9 s pause. Range 50–300 %; the pause is always
  1–20 s.
* PLAY skips the rest of the pause. PREV / NEXT jump and continue playing.
* Gap mode does nothing during practice or a voice memo, so it never gets in
  the way.

Gap mode is for fast, relaxed repetition without a score. PRACTICE is for
checking one phrase carefully.

### How it works

`gap_process()` in `app/app.c` runs in the main loop.

* **With subtitles**, a phrase ends at the end time of its subtitle line. The
  function remembers the end of the line being played and pauses when the
  position reaches it. The boundary is exact.
* **Without subtitles**, it uses the pause detector that already runs during
  playback (`practice/vad.c`, also used by PREV/NEXT). When it reports
  `PH_END` (300 ms of quiet after speech), the player pauses. That is 300 ms
  after the speaker stopped, which feels natural. The phrase length comes
  from the start of the phrase, which the detector stored.

---

## 3. Which phrase is practised?

![Phrase choice](images/phrase_choice.svg)

PRACTICE now chooses the phrase in this order. The practice screen title shows
which choice was made:

| Title | Source | When |
|---|---|---|
| `A-B 12.3s` | the A-B repeat range | A and B are set (double-click PRACTICE twice). Longer ranges are cut to 12 s, the recording limit |
| `Line 12.3s` | a subtitle line | the file has subtitles and a line is being spoken, or ended less than 3 s ago. 120 ms before and 200 ms after the line are added, because subtitle times are often a little tight |
| `Practice 12.3s` | the pause detector | otherwise, as before |
| `Review 12.3s` | the review list | started from the Review list; uses the stored start and length |

While you practise, the A-B loop is switched off, because it would fight with
the practice player. When you leave practice it comes back. During practice,
NEXT / PREV go to the next or previous subtitle line if there are subtitles
(except for an A-B range, which has no "next").

![Practising a subtitle line](images/screen_practice_line.svg)

When the phrase is a subtitle line, its text is shown at the bottom of the
practice screen while you listen and while you speak.

The console command `range 12.5 15.0` practises any range in seconds.

---

## 4. Melody (intonation) check

![Result screen, words view](images/screen_practice_result.svg)
![Result screen, melody view](images/screen_melody.svg)

### Use

The result screen still shows the **word score** (the sounds). If the melody
check is on (Settings → **Melody check**, `pitch_feedback=1`, the default), it
also shows **mel NN** at the top right. Press **MENU** on the result to switch
to the **melody view**:

* dotted line: the melody of the original;
* solid line: your melody;
* ticks under the plot: places where you are more than 3 semitones off;
* last line: whether the **ending** rises or falls as it should.

The ending matters most: in many languages it is what makes a sentence a
question (↗) or a statement (↘). "Ending: should rise" means you said a
question like a statement.

Press MENU again to go back to the words view. A long MENU press leaves
practice. If there was too little voiced speech to measure a melody (whispering,
a very short phrase), a toast says so and the view does not change.

### How it works

![Intonation pipeline](images/intonation.svg)

1. **Pitch (YIN).** For each feature frame (a 25 ms window every 20 ms, the
   same frames as the word comparison) `features.c` runs the YIN pitch
   detector:
   * the *difference function* d(τ) compares the frame with itself shifted by
     τ samples;
   * the *cumulative mean normalised* d′(τ) makes the decision independent of
     loudness;
   * the first τ where d′ falls below 0.15 is taken, refined by parabolic
     interpolation.

   The search covers 70–400 Hz, so men, women and children are all covered.
   Quiet frames (below −50 dB) and frames with no clear period are
   **unvoiced**. The result is stored in one byte per frame, in steps of a
   quarter semitone above 50 Hz (0 = unvoiced), which keeps the cost small:
   1 byte per frame, about 1.4 KB in total.
2. **Your own scale.** A man copying a woman speaks an octave lower, and that
   is correct. So every contour is converted to semitones relative to *that
   speaker's own median pitch*. Values more than 9 semitones from the median
   are pitch-tracking errors (octave jumps) and are dropped.
3. **Align.** The word check has already found which of your frames belongs to
   which frame of the original (the DTW path). The melody check reuses that
   path, so speaking faster or slower does not matter.
4. **Compare.** For every frame pair where both voices are voiced, the
   distance in semitones is taken. The mean distance gives the melody score:
   ≤ 1 semitone = 100, ≥ 5 semitones = 0, linear in between. At least 10
   voiced pairs are needed; otherwise the melody is "not measured".
5. **Ending.** The ending is the last 35 % of the original's speech. A
   straight line is fitted (least squares) to the original's melody there,
   and another to yours at the same moments of the aligned path (where both
   voices are voiced), so both endings cover the same words. A change of
   more than 1.5 semitones over that part counts as *rises* or *falls*; less
   is *flat*. If the original rises or falls and yours does something else,
   the melody score loses 25 points (always the full 25: the penalty comes
   after the score is capped at 100).

The numbers are constants in `practice/intonation.h`. Their
reasons are written next to them. The host test `test_intonation` checks that
the same melody scores high, a falling ending on a rising question scores low,
and a monotone voice lands in between.

Limits: pitch tracking needs voiced sound, so whispering cannot be judged. The
melody score measures *movement*, not accent or the exact pitch. It was tuned
on synthetic speech; with real voices you may want to adjust `INTO_GOOD_DEV_ST` and
`INTO_BAD_DEV_ST`.

---

## 5. Review list (spaced repetition)

![Review list](images/screen_review.svg)

### Use

**MENU → Review (due today)** lists the phrases you should practise again
today, the most urgent first:

```
unit3     1:12  41 B0      file, position, last score, box
```

Select one and Audio Buddy opens the file and starts practice on exactly that
phrase. The phone button **Review due** (or the console command `review`)
starts the most urgent one straight away.

Nothing needs to be set up. The list is built from the practice log
`/AUDIOBUDDY/stats.csv`, which every practice attempt already writes. The
clock must be set (Settings → Clock hour / Clock min, or `time` on the
console) for "due today" to mean today.

### How it works

![Leitner boxes](images/review_leitner.svg)

This is the **Leitner system** used by flash-card apps.

* Each phrase (same file and same start time) has a **box**: the number
  of passed attempts in a row. An attempt passes when its score is ≥ **Pass
  score** (`pass_score`, default 80) *and* no wrong part was found, the same
  rule the device uses for its success vibration (the log's `score` and
  `wrong_parts` columns).
* A phrase in box *b* is due again after 0, 1, 2, 4, 8, 16, 32, 64 days
  (box 0 = today). A failed attempt puts it back in box 0.
* Order of the due list: lowest box first, then lowest last score, then the
  phrase not practised for the longest time.

`review.c` reads `stats.csv` in small steps (four 128-byte blocks per
main-loop pass) while the screen shows *Reading history…*, so a long log
never blocks the audio. It keeps up to 32 different phrases, found by a hash
of the file name plus the start time. If the log has more, the phrase you know
best (highest box, then highest score) makes room, because it is the least
urgent. All due phrases are sorted, and the 16 most urgent are listed.

The log line is parsed from both ends: the date and time at the front, 6 or 7
numbers at the end, and the file name in between. So file names with commas
work, and logs written by the old firmware (without the `pitch_score` column)
are read too.

---

## 6. Detailed results on the phone

![Phone result page](images/phone_result.svg)

Open `tools/ble_remote/index.html` in Chrome or Edge (Android, Windows,
macOS, ChromeOS) and connect. The **Last practice result** card is updated
after every attempt:

* word score, melody score and your speed;
* the timeline in colour: right, wrong, missing, extra, pause;
* the two melody curves, larger than on the 128×64 display;
* the ending, in a sentence;
* the list of wrong parts with their times in the phrase.

The buttons under *Practice* send the new remote commands: **Gap mode**
(toggle), **Review due**, **Words / melody** (switches the device's result
view).

### How it works

After each analysis the STM32 packs the result into `struct link_result`
(158 bytes, `shared/remote_protocol.h`). It sends it to the phone as an `R`
message, through the Bluetooth module's BLE transparent service
(`AT+GATTSEND`, see [ble_gatt.md](ble_gatt.md)). The last result is kept, and
sent again when an app connects and says hello (`H`). To fit in 158 bytes:

* the 64 timeline cells use 4 bits each (32 bytes);
* the melody is sent at 32 points instead of 64, in half-semitones (one
  signed byte each, −128 = unvoiced);
* up to 8 wrong parts are sent, with times in milliseconds from the start of
  the phrase.

As text, the result is a 321-character message (`R`, 316 hex digits, a
2-digit checksum and `;`). The module splits it into as many notifications
as the MTU needs, and the web page joins them up to the `;`. The byte layout
is in [ble_gatt.md](ble_gatt.md#r-result-struct-link_result-158-bytes-device--phone).

---

## 7. Memory and cost

| Item | RAM | Where |
|---|---|---|
| Pitch byte in the feature frames (600 reference + 850 attempt frames) | 1.4 KB | CCM (`s_ref`, `s_user`) |
| Words of the practised line + their marks (`s_words`, `s_word_bad`) | 0.4 KB | CCM |
| Subtitle index + file object + line cache (`sub_t`) | 5.2 KB | SRAM |
| Review table + file object (`review_t`) | 2.1 KB | CCM |
| Result packet on the stack while sending | 158 B | stack |

Measured from the object files after these features
(`tests/target/compile_check.ps1`, firmware 2.0 with the Bluetooth module
driver; the final Keil link may differ by a few hundred bytes): SRAM
126 587 of 131 072 bytes (about 4.4 KB free; 128 860 after the USB drive was
added), CCM 39 100 bytes + 24 576 bytes
of stack of 65 536 (about 1.8 KB free), flash about 191 KB of 1 MB. See [architecture.md](architecture.md#6-memory) for the full
table and for what to move if you add more.

CPU: YIN works on 400 samples with lags up to 229, about 65 000
multiply-adds per frame (the sum of 400 − τ for τ = 1…229). At 168 MHz with the FPU that should be well under
1 ms per 25 ms frame; this is an estimate, not yet measured on hardware. Analysis happens after you stop speaking,
so it only makes the result appear a little later. Subtitle indexing reads
256 bytes per loop pass; the review scan reads 512 bytes per pass.

## 8. Testing these features

| What | How |
|---|---|
| Pitch, intonation, subtitles, review, result layout | `tests\host\build.ps1`: `test_pitch`, `test_intonation`, `test_subtitles`, `test_subtitle_words`, `test_review`, `test_remote_protocol` (246 checks in the whole suite) |
| Firmware compiles for both boards | `tests\target\compile_check.ps1` and `-Discovery` |
| Screens | `python tools/docs/gen_pictures.py`, then look at `docs/images/screen_*.svg` |
| On the device | the checklist in [testing.md](testing.md#3-on-hardware-bring-up-checklist), items 21–26 |
