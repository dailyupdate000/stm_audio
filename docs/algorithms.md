English | [简体中文](algorithms.zh-CN.md)

# Algorithms

This page explains the signal processing in `firmware/stm32/src/audio` and
`firmware/stm32/src/practice`: what each step does, why it was chosen, its
parameters, and how it was tested. All the code is plain C with no hardware
access, so every part runs on a PC through `tests/host` and `tools/abtool`.

## 1. Speed change without pitch change: WSOLA (`audio/timestretch.c`)

**Goal:** play at 0.5×–2.0× while voices keep their pitch, with the speed
changeable at any moment.

**Method:** Waveform-Similarity Overlap-Add (Verhelst & Roelands, 1993).

* The output is built from grains of N = 20 ms with a Hann window, overlapped
  by 50 % (hop H = 10 ms). Hann windows at 50 % overlap sum to exactly 1, so
  the level stays constant.
* For each output grain the nominal input position moves forward by
  `speed × H`. Faster playback skips input; slower playback reuses it.
* Plain OLA at that position would break the waveform's period and sound
  rough. WSOLA instead searches ±5 ms around the nominal position for the
  grain start that best matches the *natural continuation* of the previous
  grain (the input just after where the last grain was taken). The match
  measure is normalised cross-correlation on the mono mix, using every k-th
  sample to keep it cheap.
  Periodic sounds (vowels, notes) therefore join in phase.
* At speed exactly 1.00 the search is skipped (each grain continues the
  previous one exactly), and the output is bit-identical to the input with
  no delay, except that the first hop (10 ms) is faded in by the window.
  The PC test (`test_timestretch`) checks this from the second hop on.
* The speed can change between any two grains (every 10 ms), so the knob
  responds immediately and without clicks.

| Parameter | Value | Why |
|---|---|---|
| Grain | 20 ms | long enough for voice pitch periods down to 50 Hz; short enough to avoid echo |
| Overlap | 50 %, Hann | constant gain, low cost |
| Search | ±5 ms | covers one pitch period of voices above 100 Hz |
| Buffer | `TS_BUF_FRAMES` (≥ grain + search + 2 × max speed × hop, at 48 kHz) | |

Limits: very fast music can sound slightly "phasey" (transients get doubled
or dropped). Phase-vocoder methods handle music better but cost more RAM and
CPU and blur speech; for a speech-practice device WSOLA is the usual choice.

**Tested** (`tests/host`, synthetic speech and tones):

* length ±0.7 % at 0.5…2.0×,
* pitch of a 440 Hz tone 439–441 Hz at every speed,
* bit-exact at 1.0×.

## 2. Sample-rate conversion (`audio/resampler.c`)

* Used when the file rate differs from the engine rate: 48 kHz for Bluetooth
  music, 16 kHz for voice mode and practice, or a rate the I2S clock cannot make.
* Cubic Hermite (Catmull-Rom) interpolation, 4 taps, on a fractional step.
* When downsampling, a 4th-order Butterworth low-pass (two biquads) at 0.45 ×
  the output rate runs first, against aliasing.

Test: a 12 kHz tone converted from 48 kHz to 16 kHz must disappear (it would
fold to 4 kHz). The remaining RMS is 376 against a 7071 input, about −25 dB.
This is a compromise for speech: the mel features used for comparison stop at
7.6 kHz anyway.

### 2.1 Fixed ×3 conversion for the Bluetooth module (`audio/rate3.c`)

The Bluetooth module's I2S runs at a fixed 48 kHz (why: design_decisions.md
D2). During practice the engine runs at 16 kHz, so the DMA interrupts convert:

* **Up (to the headset), polyphase interpolation.** For each 16 kHz input
  sample *x[m]*, three outputs:
  *y[3m+p] = Σₖ h[3k+p] · x[m−k]*, p = 0, 1, 2, k = 0…15.
  Each phase uses 16 of the 48 taps, so the cost is 16 multiply-adds per output
  sample and channel.
* **Down (headset microphone), decimation.** One output per three inputs:
  *y[m] = ⅓ Σⱼ h[j] · x[3m−j]*, j = 0…47. Only the left I2S slot is used.
* **Filter *h*:** 48-tap linear-phase low-pass, windowed sinc with a Kaiser
  window (β = 8), cut-off 7 kHz at 48 kHz.
  * Q15 coefficients with gain 3, each phase corrected to sum to exactly
    32768, so a constant passes unchanged.
  * Pass band: flat within 0.0002 dB to 3.4 kHz, −1.3 dB at 6 kHz.
  * Above 10 kHz: ≥ 81 dB down (the images of the 16 kHz signal, and anything
    that would alias in the decimator).
  * Group delay 23.5 samples at 48 kHz = 0.49 ms.

  Design (numpy):

  ```python
  n = np.arange(48) - 23.5
  h = 2*7000/48000 * np.sinc(2*7000/48000 * n) * np.kaiser(48, 8)
  h /= h.sum(); q = np.round(h * 3 * 32768)   # then fix each phase sum to 32768
  ```
* **Block sizes.** `I2S_HALF_FRAMES` = 240 is a multiple of 3, so each DMA
  half-buffer is exactly 80 engine frames. The filter state carries over
  between blocks, so the blocks join without a seam.
* **Cost.** About 1.5 M (up, stereo) + 0.8 M (down) multiply-adds per second,
  roughly 3–6 % of the CPU at 168 MHz (estimate at 3–4 cycles per tap, not yet
  measured).

Tests (`test_rate3`): each phase sums to 1.0; a 1 kHz tone keeps its frequency
and level within 1 % both ways; the error after ×3 up is below −50 dB; a
20 kHz tone at 48 kHz is attenuated by more than 70 dB in the decimator.

## 3. Phrase detection (`practice/vad.c`, live tracker)

While a file plays, a tracker on the mono mix measures energy in 20 ms
blocks. It tracks the noise floor (fast down, slow up) and marks *speech*
when a block is clearly above it. A phrase ends after 300 ms of quiet.
Up to 256 phrase starts are stored per file. They drive:

* PREV/NEXT, which jump sentence by sentence,
* practice, where "the phrase" means the stretch between two pauses around
  the current position.

## 4. Comparing the user with the original (`practice/features.c`, `dtw.c`, `compare.c`)

### 4.1 Problem

The user repeats a phrase. We must say *where* it was wrong while allowing
for:

* a different voice: pitch, timbre, microphone, room,
* a different overall speed (0.6× … 1.6× is normal for learners),
* local speed differences (a long pause, a stretched word),
* silence before and after.

Full speech recognition is far beyond an MCU. It is also not needed: we only
compare against one known reference. The method below, features + alignment
+ local distance, is the classic template matching used in early speech
recognisers and in pronunciation trainers.

### 4.2 Features: log-mel spectra

From 16 kHz mono, frames of 25 ms (400 samples, Hamming window) every 20 ms
(320 samples):

1. 512-point real FFT → power spectrum,
2. 20 triangular mel bands, 100–7600 Hz,
3. 10·log10 → dB, stored as one byte per band in 0.5 dB steps
   (`q = (dB + 100) × 2`),
4. plus the frame energy (same scale) for voice-activity decisions.

This takes 21 bytes per 20 ms, about 1 KB/s. The reference is computed while
it plays (a tap in the audio engine) and the user's attempt while it is
recorded. No second pass over audio files is needed.

Why log-mel: the band envelope carries *what* is said (vowel formants,
fricative noise) and mostly ignores the pitch. Log scale turns loudness and
microphone colour into additive offsets, which step 4.4 removes.

### 4.3 Trim silence (VAD)

The energy threshold for each recording comes from percentiles of its own
energy histogram (between the noise floor and the speech level). Leading and trailing
silence is cut. If no speech is found in the attempt, the result is
`CMP_NO_SPEECH_USER`, and the display shows "No voice heard".

### 4.4 Normalise the voice

For each band, the mean over the speech region is subtracted (cepstral mean
normalisation in the mel domain). This removes the constant differences
between voices, microphones and rooms. What remains is how the spectrum
*moves*, which is what the words are.

### 4.5 Remove the global speed difference

The user's frames are mapped linearly onto the reference length
(`umap()`): a user who is 1.4× slower is first squeezed uniformly. The ratio
is reported as `speed_ratio` ("you 0.71×"). After this step only local
timing differences remain, which keeps the DTW band narrow and cheap.

### 4.6 Align: banded DTW

Dynamic Time Warping finds the cheapest monotonic path through the
reference × user frame grid.

* Local distance: mean absolute difference over the 20 normalised bands,
  plus 6 (= 3 dB) when one side speaks and the other is silent. Two silent
  frames cost 1.
* Step pattern *symmetric2*: the diagonal costs 2·d, horizontal and
  vertical steps cost d + `step_penalty`. The penalty stops the path from
  "waiting" cheaply in a wrong region.
* Band (Sakoe–Chiba): radius = n/6, clamped to 15…120 frames (0.3…2.4 s), so
  the cost is O(n·r) rather than O(n²).
* Back-pointers use 2 bits per cell, in a 16 KB workspace (64 K cells),
  borrowed from the audio engine. If a long phrase does not fit, the radius
  shrinks.

### 4.7 Find the wrong parts

For each reference frame along the path:

* `cost[i]`: the mean distance of the path cells at row i, smoothed over ±2
  frames.
* **Threshold:** `thr = max(1.6 × median(cost on speech), 9.0) / sensitivity`.
  * The relative part adapts to this speaker and microphone: a uniformly
    "different" voice does not make everything red.
  * The absolute floor (9 = 4.5 dB mean band difference) stops a perfect
    attempt from producing errors out of noise.
  * Anything above `bad_cost / sensitivity` (14) is always wrong.
* Frame classes:
  * **MISSING**: the reference speaks, and for most of the path cells at this
    frame the user was silent.
  * **MISMATCH**: both speak, cost above the threshold.
  * **EXTRA**: the reference is silent, the user speaks, cost above the
    threshold.
* Bad frames closer than 5 frames (100 ms) are merged. Runs shorter than 8
  frames (160 ms) are ignored, since a single phoneme slip is often a false
  alarm.
* At most 8 segments are kept (the most severe ones), then sorted by time.
  Each one reports its time in the reference *and* in the user's recording,
  so the device can replay either.

### 4.8 Score

```
good_frac = 1 − (speech frames inside wrong segments) / (speech frames)
quality   = clamp((14 − mean_cost) / (14 − 4), 0, 1)
score     = round(100 × (0.6 × good_frac + 0.4 × quality))
```

`good_frac` answers "how much was right". `quality` answers "how close was
it overall", so a heavily accented but complete attempt does not reach 100.

### 4.9 Parameters (`cmp_default_config` in compare.c)

| Name | Default | Effect |
|---|---|---|
| `sensitivity` | 1.0 (setting `sensitivity_x100`) | > 1 stricter, < 1 more lenient (divides the thresholds) |
| `rel_threshold` | 1.6 | relative to this attempt's median cost |
| `abs_threshold` | 9.0 | floor, in 0.5 dB units |
| `good_cost`, `bad_cost` | 4.0, 14.0 | score scale and hard "always wrong" level |
| `min_seg_frames` | 8 | shortest reported error (160 ms) |
| `merge_gap_frames` | 5 | join errors closer than 100 ms |
| `step_penalty` | 2.0 | DTW non-diagonal step penalty |
| `smooth_radius` | 2 | ±frames of cost smoothing |

These were tuned with a parameter sweep over 12 synthetic cases
(`tests/host`). The cases cover correct attempts by a different "voice",
at 0.6–1.6× speed and with leading and trailing silence, plus attempts with a
substituted, missing or extra word. The chosen values gave 0 false alarms
and 0 misses on that set:

* correct attempts score 94–100 with no segments,
* errors are located within about ±50 ms of the true position.

**Limits, to be honest about:**

* Tuned on synthetic speech (formant synthesis). Real voices, accents and
  headset microphones need a re-check. Record a few real attempts
  (`keep_attempts=1`) and run `abtool compare ref.wav attempt.wav` on a PC to
  see the per-frame costs.
* It compares sound, not meaning: a correct but different wording is
  reported as wrong.
* Very short phrases (< 0.5 s of speech) give unstable scores.
* Bluetooth HFP microphones are band-limited (8 kHz CVSD: up to 4 kHz;
  mSBC: up to 8 kHz). With CVSD the upper mel bands are empty for the user
  but not for the reference. Band-mean normalisation partly absorbs this;
  if it causes false alarms, limit the comparison to bands below 3.8 kHz for
  narrowband links (a possible improvement, see the roadmap).

### 4.10 Pitch: YIN (`practice/features.c`, `yin_pitch()`)

Every feature frame also gets one **pitch byte**. YIN (de Cheveigné &
Kawahara, 2002) was chosen because it is simple, robust on speech and needs no
training. It runs on the same 400 samples (25 ms at 16 kHz) as the mel
spectrum.

```
d(τ)  = 1/(400−τ) · Σ_j (x[j] − x[j+τ])²           difference function (mean), τ = 1 … 229
d′(τ) = d(τ) · τ / Σ_{k=1..τ} d(k),   d′(0) = 1    cumulative mean normalised
τ*    = first τ ≥ 40 with d′(τ) < 0.15, then walk down to the bottom of that dip
        (no such τ -> unvoiced)
τ̂     = parabolic interpolation through τ*−1, τ*, τ*+1
f0    = 16000 / τ̂
```

| Parameter | Value | Why |
|---|---|---|
| range | 70–400 Hz (τ = 40 … 229) | low male voices to children; higher would also catch the first formant |
| threshold | 0.15 | the paper's 0.10–0.15; 0.15 keeps more voiced frames of quiet endings |
| silence gate | −50 dB frame level | saves time, avoids "pitch" in noise |
| storage | `1 + round(48 · log2(f0 / 50 Hz))`, 1..255; 0 = unvoiced | quarter-semitone steps from 50 Hz, far more range than needed, in one byte |

The d′ array uses the FFT's imaginary-part buffer as scratch (it is cleared
again before the FFT), so YIN needs no extra RAM.

Test (`test_pitch`): synthetic voices at 85, 120, 210 and 330 Hz are measured
within 3 %; silence and noise give "unvoiced".

### 4.11 Melody comparison (`practice/intonation.c`)

![Intonation pipeline](images/intonation.svg)

1. **Normalise per speaker.** Convert each voiced frame to semitones and
   subtract the speaker's **median** (taken from a histogram, so there is no
   sort). Values more than 9 semitones from the median are octave errors and
   are dropped. Now a bass and a soprano saying the same melody give the same
   curve.
2. **Align.** `compare.c` has the DTW path; for every reference frame `i` it
   knows the matching user frame (`uidx[i]`). Pairs where both are voiced are
   used.
3. **Deviation.** `dev = mean |ref_st[i] − user_st[uidx[i]]|` over the pairs.
   At least `INTO_MIN_PAIRS` = 10 pairs (200 ms of voiced speech) are needed.
   `pitch_score = 100 · (5 − dev) / (5 − 1)`, capped at 100.
4. **Ending.** The ending is the last 35 % of the *reference* speech region,
   on the reference time axis. Over it, fit a straight line (least squares)
   to the reference's voiced frames, and another to the user's pitch at the
   aligned frames `uidx[i]` (only where both are voiced). Both lines use the
   same x axis, so the user's ending is measured on the same words as the
   original's, whatever their speed. Change over that part = slope × length.
   More than +1.5 semitones = *rises*, less than −1.5 = *falls*, otherwise
   *flat* (also when fewer than 5 frames are voiced). If the original rises
   or falls and the user does not do the same, the score loses 25 points.
   The penalty is applied after the cap at 100, so it always costs the full
   25 points; the result is then clamped to 0..100.
5. **Display data.** The contours are averaged into the same 64 bins as the
   timeline, in half-semitones (`melody_ref[]`, `melody_user[]`,
   −128 = unvoiced). The user curve is put on the *reference* time axis via the
   DTW path, so both curves line up even if the user spoke at another speed.

Why relative pitch and not absolute? Intonation is about movement: a rise at
the end, a peak on the stressed word. Absolute pitch depends on the speaker.
Why the median and not the mean? A few octave errors move the mean a lot but
the median hardly at all.

Test (`test_intonation`, synthetic speech with a per-syllable melody):

| Attempt | Words | Melody | Ending (ref / user) |
|---|---|---|---|
| same melody, other voice | 84 | 100 | rises / rises |
| question spoken as a statement (falls) | 100 | 14 | rises / falls |
| monotone | 96 | 55 | rises / flat |

### 4.12 Review scheduling (`practice/review.c`)

![Leitner boxes](images/review_leitner.svg)

Leitner boxes. The box of a phrase = passes in a row, capped at 7. A pass is
score ≥ `pass_score` *and* `wrong_parts` = 0, the same rule `app/practice.c`
uses for the success vibration and auto-next. Due when `today − last_day ≥ interval(box)`, with
`interval = 0, 1, 2, 4, 8, 16, 32, 64` days. A fail resets the box to 0. The
due list is sorted by (box, last score, last day). Days are counted from
2000-01-01 (`review_day_number()`), so month and leap-year boundaries need no
special code.

The history is replayed from `stats.csv` in file order, so the box is always
recomputed from the facts; nothing else is stored. A CSV line is parsed from
both ends (date and time at the front, the numeric columns at the back), so
commas in file names are harmless. Lines are read into a 192-byte buffer;
longer lines lose their numbers and are skipped. The firmware's own lines
stay below about 185 characters (paths are limited to 127), so only a
hand-edited log can hit this. The table holds 32 phrases; when it is full,
the best-known phrase is dropped, and if it appears again later in the log
it restarts from box 0 with only the later attempts.

## 5. Click detection (`app/click.c`)

One small state machine per input: buttons, the knob push, the wired-headset
button (ADC) and the Bluetooth headset key (stream state changes reported by
the module, see bt_module.md section 6). It reports
SINGLE, DOUBLE, TRIPLE, LONG, REPEAT and LONG_RELEASE.

* 20 ms debounce.
* A single click is reported only after the double-click gap
  (`double_click_ms`, 350 ms) has passed with no second press. That delay is
  the price of having double-click = stop, as on phones and headsets.
* LONG fires while the button is still held (`long_press_ms`, 700 ms). After
  that, REPEAT fires every 150 ms (seek while held; the power-off countdown).

## 6. Subtitle index (`audio/subtitle.c`)

![Subtitle index](images/subtitle_index.svg)

* **Incremental parse.** `sub_process()` reads one 256-byte chunk, splits it
  into lines (a partial line is carried over, up to 160 bytes) and feeds a
  small state machine:
  * SRT/VTT: number → time line `a --> b` → text lines → blank line;
  * LRC: `[mm:ss.xx]` tags at the start of a line, several per line.
* **Cue record, 8 bytes (two 32-bit words):** start in 10 ms units (24 bits,
  up to 46 h), text offset in the file (24 bits, up to 16 MB), and the
  duration in 10 ms units (16 bits, up to 655 s) split over the top bytes of
  both words.
* **Lookup.** Binary search for the last cue with `start ≤ t`; it is shown if
  `t < start + duration`. `sub_cue_at()` looks 300 ms ahead, so practice
  started just before a line takes that line.
* **LRC end times.** An LRC line has no end; it lasts until the next line
  starts, at most `SUB_LRC_MAX_MS` = 10 s. `[offset:+N]` moves all lines N ms
  *earlier* (the LRC convention).
* **Text cleaning** (`sub_fold_ascii`): tags `<…>` and `{…}` removed; UTF-8
  decoded and folded to ASCII (Latin-1 letters lose their accents, curly
  quotes and dashes become plain ones, other scripts become `?`); bytes that
  are not valid UTF-8 are read as Windows-1252; runs of spaces and line breaks
  become one space.

* **Words** (`sub_words`, for the practice result): while folding, every tag
  that is just a time (`<00:12.40>` enhanced LRC, `<00:00:12.400>` WebVTT) is
  noted with its output position and gives the next word an exact start
  (minus the LRC offset). Untimed runs share the time between their known
  neighbours (or the speech span edges) by weight: letters + 2, +3 after
  `, ; :`, +5 after `. ! ?`. A word ends where the next starts.
  `sub_words_in_range()` maps a wrong part (a..b) to words: overlap ≥ half
  the word or ≥ 100 ms, or the word contains the middle of a..b.

Tests (`test_subtitles`, `test_subtitle_words`): time parsing, folding
(UTF-8 and Windows-1252), an SRT with BOM, CRLF, a two-line cue and an empty
cue, an LRC with several time tags per line and an offset; word times from
enhanced-LRC and WebVTT tags, the length-based estimate, the LRC offset,
dashes and HTML tags, more than 24 words, the overlap rule and a real file.
