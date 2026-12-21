/* features.c -- log-mel + energy + pitch per 20 ms frame. See features.h. */
/*
 * First stage of the practice pipeline:
 *   audio (16 kHz mono) -> feat_push() HERE -> feat_frame_t[] -> vad.c ->
 *   compare.c (DTW on the bands) -> intonation.c (uses the pitch bytes).
 * The reference phrase is analysed while it plays (a tap in the audio
 * engine) and the user's attempt while it is recorded, so no audio is ever
 * stored for the comparison: only these 22-byte frames (~1.1 KB/s).
 *
 * Per frame (400 samples = 25 ms, every 320 samples = 20 ms):
 *   1. frame energy in dBFS (mean square of the raw samples),
 *   2. YIN pitch on the raw samples (needs no window),
 *   3. Hamming window, zero-pad to 512, FFT, power spectrum,
 *   4. 20 triangular mel bands (100..7600 Hz), each converted to dB,
 *   5. all three stored as bytes: q = (dB + 100) * 2 (0.5 dB per step).
 *
 * Memory: FFT tables + Hamming window in CCM (~3.6 KB), the 512-point re/im
 * work arrays in SRAM (4 KB). Everything is static; there is one extractor,
 * so feat_frame() is not re-entrant (do not call it from two contexts).
 */
#include "features.h"
#include "fft.h"
#include <math.h>
#include <string.h>

static AB_CCM fft_t  s_fft;
static AB_CCM float  s_hamming[FEAT_WIN];
static float         s_re[FEAT_FFT], s_im[FEAT_FFT];   /* SRAM: CCM budget is used by the stack.
                                                         * s_im doubles as YIN scratch (d'(tau))
                                                         * before the FFT needs it. */
static uint16_t      s_edge[FEAT_BANDS + 2u];      /* FFT bin of each mel edge */
static int           s_ready;

/* Standard (HTK-style) mel scale: roughly linear below 1 kHz, logarithmic
 * above, like the ear's frequency resolution. */
static float hz_to_mel(float hz) { return 2595.0f * log10f(1.0f + hz / 700.0f); }
static float mel_to_hz(float m)  { return 700.0f * (powf(10.0f, m / 2595.0f) - 1.0f); }

/*
 * Build the tables: FFT twiddles, Hamming window and the mel band edges.
 * Called once at boot, and lazily by feat_frame()/feat_init() if forgotten.
 *
 * Mel edges: 20 triangular bands need 22 edge points, spaced evenly in mel
 * between 100 Hz and 7600 Hz (about 126 mel apart). Band b rises from
 * edge b to edge b+1 and falls to edge b+2, so neighbouring triangles
 * overlap by half. Each edge is rounded to the nearest FFT bin
 * (16000 / 512 = 31.25 Hz per bin).
 */
void feat_global_init(void)
{
    fft_init(&s_fft, FEAT_FFT);
    /* Hamming window: 0.54 - 0.46 cos(2 pi n / (N-1)). Lower side lobes than
     * a rectangle, so a strong low formant does not leak into higher bands. */
    for (uint32_t n = 0; n < FEAT_WIN; n++)
        s_hamming[n] = 0.54f - 0.46f * cosf(2.0f * 3.14159265f * (float)n / (float)(FEAT_WIN - 1u));

    /* 100 Hz: below that there is mostly hum and the voice fundamental, not
     * the formants. 7600 Hz: just under Nyquist (8 kHz) of 16 kHz audio. */
    float m0 = hz_to_mel(100.0f), m1 = hz_to_mel(7600.0f);
    for (uint32_t i = 0; i < FEAT_BANDS + 2u; i++) {
        float hz = mel_to_hz(m0 + (m1 - m0) * (float)i / (float)(FEAT_BANDS + 1u));
        uint32_t bin = (uint32_t)(hz * (float)FEAT_FFT / (float)FEAT_FS + 0.5f);
        if (i && bin <= s_edge[i - 1u]) bin = s_edge[i - 1u] + 1u;   /* keep bands >= 1 bin wide */
        s_edge[i] = (uint16_t)bin;
    }
    s_ready = 1;
}

/* dB -> stored byte, (dB + 100) * 2 rounded, clamped to 0..255.
 * So 0 = -100 dB (or quieter) and 255 = +27.5 dB. */
static uint8_t db_to_q(float db)
{
    int q = FEAT_DB_TO_Q(db);
    return (uint8_t)AB_CLAMP(q, 0, 255);
}

/* ---------------------------------------------------------------- pitch --
 * YIN pitch estimator on one 25 ms frame (400 samples at 16 kHz).
 *
 *  1. Difference function   d(tau) = mean over j of (x[j] - x[j+tau])^2
 *     A periodic signal repeats after one period T, so d(T) is close to 0.
 *     (Plain autocorrelation would also peak at 2T, 3T...; the difference
 *     form plus step 2 makes the first true period stand out.)
 *     The mean runs over the 400 - tau samples that exist, so long lags
 *     are not penalised for having fewer terms.
 *  2. Cumulative mean normalisation
 *        d'(tau) = d(tau) / ((1/tau) * sum_{k=1..tau} d(k)),   d'(0) = 1
 *     d' is ~1 for noise and dips towards 0 at the period. This removes the
 *     dependence on loudness and suppresses the trivial dip at tau = 0.
 *  3. Absolute threshold: take the FIRST tau (shortest period) where d' falls
 *     below 0.15 and follow the dip to its minimum. Taking the first dip,
 *     not the global minimum, avoids "octave too low" errors.
 *  4. Parabolic interpolation around the minimum gives a sub-sample period,
 *     so the result is not quantised to 16 kHz / tau.
 *  5. Unvoiced (s, t, breath, silence): no dip below the threshold, or the
 *     frame is too quiet -> FEAT_PITCH_NONE.
 *
 * Cost: sum over tau = 1..229 of (400 - tau) = ~65 k multiply-adds per
 * frame, ~3.3 M/s at 50 frames/s: well within
 * the Cortex-M4F budget while practising (the player runs at 16 kHz mono then).
 */
/* HINT: YIN_THRESHOLD trades voiced coverage against octave errors. Raise it
 * (0.20) if quiet or breathy endings come out unvoiced and the melody check
 * says "not measured"; lower it (0.10, the paper's value) if the contour
 * shows octave jumps. Check with tests/host test_pitch after any change. */
#define YIN_THRESHOLD   0.15f
#define YIN_MIN_DB      (-50.0f)        /* quieter frames are not analysed */

/* Pitch byte -> Hz. q = 1 is 50 Hz, each step is 1/4 semitone, so
 * f = 50 * 2^((q-1) / 48). Example: q = 49 -> 100 Hz, q = 97 -> 200 Hz. */
float feat_pitch_hz(uint8_t q)
{
    if (q == FEAT_PITCH_NONE) return 0.0f;
    return FEAT_PITCH_REF_HZ * powf(2.0f, ((float)q - 1.0f) / (12.0f * FEAT_PITCH_STEPS));
}

/* Pitch byte -> semitones above 50 Hz (only differences matter downstream).
 * Do not call it with FEAT_PITCH_NONE: that would give -0.25, not "none". */
float feat_pitch_semitones(uint8_t q)
{
    return ((float)q - 1.0f) / FEAT_PITCH_STEPS;
}

/* Hz -> pitch byte, rounded to the nearest quarter semitone, clamped to
 * 1..255 (50 Hz .. ~1.2 kHz). 0 Hz or less -> FEAT_PITCH_NONE. */
uint8_t feat_pitch_quantise(float hz)
{
    if (hz <= 0.0f) return FEAT_PITCH_NONE;
    float q = 1.0f + 12.0f * FEAT_PITCH_STEPS * log2f(hz / FEAT_PITCH_REF_HZ) + 0.5f;
    return (uint8_t)AB_CLAMP(q, 1.0f, 255.0f);
}

/* YIN on the 400 raw samples x[]. frame_db: frame level in dBFS (gate).
 * Returns the quantised pitch byte, or FEAT_PITCH_NONE. Side effect: uses
 * s_im[0..229] as scratch for d'(tau), so the caller must clear s_im after. */
static uint8_t yin_pitch(const int16_t *x, float frame_db)
{
    /* Lag range: a period of tau samples means f0 = 16000 / tau Hz. */
    const uint32_t tau_min = (uint32_t)((float)FEAT_FS / FEAT_PITCH_MAX_HZ);         /* 40  */
    const uint32_t tau_max = (uint32_t)((float)FEAT_FS / FEAT_PITCH_MIN_HZ) + 1u;    /* 229 */
    float *dn = s_im;                                   /* d'(tau), tau = 0..tau_max */

    if (frame_db < YIN_MIN_DB) return FEAT_PITCH_NONE;

    /* steps 1 + 2 */
    /* d'(tau) = d(tau) * tau / sum_{k=1..tau} d(k): `running` is that sum.
     * All lags from 1 are needed (not just tau_min..) because the cumulative
     * mean includes the small lags. Works on int16 values directly; the
     * scale cancels in the ratio. */
    float running = 0.0f;
    dn[0] = 1.0f;
    for (uint32_t tau = 1; tau <= tau_max; tau++) {
        uint32_t n = FEAT_WIN - tau;
        float acc = 0.0f;
        for (uint32_t j = 0; j < n; j++) {
            float d = (float)(x[j] - x[j + tau]);
            acc += d * d;
        }
        float d = acc / (float)n;
        running += d;
        dn[tau] = running > 0.0f ? d * (float)tau / running : 1.0f;
    }

    /* step 3: first dip below the threshold, then walk down to its bottom */
    /* The search stops at tau_max - 1, so dn[best + 1] below always exists. */
    uint32_t best = 0;
    for (uint32_t tau = tau_min; tau < tau_max; tau++) {
        if (dn[tau] < YIN_THRESHOLD) {
            while (tau + 1u < tau_max && dn[tau + 1u] < dn[tau]) tau++;
            best = tau;
            break;
        }
    }
    if (!best) return FEAT_PITCH_NONE;                  /* step 5: unvoiced */

    /* step 4: parabola through (best-1, best, best+1) */
    /* Vertex of the parabola through three equally spaced points:
     *   shift = (a - c) / (2 (a - 2b + c)), in samples, |shift| <= 1.
     * den <= 0 would mean b is not a local minimum: use no shift. */
    float a = dn[best - 1u], b = dn[best], c = dn[best + 1u];
    float den = a - 2.0f * b + c;
    float shift = den > 1e-9f ? 0.5f * (a - c) / den : 0.0f;
    shift = AB_CLAMP(shift, -1.0f, 1.0f);
    return feat_pitch_quantise((float)FEAT_FS / ((float)best + shift));
}

/* ---------------------------------------------------------------- frame -- */
/*
 * Compute one feature frame from FEAT_WIN (400) int16 samples at 16 kHz.
 * out->energy: frame level, out->band[]: 20 log-mel values (both 0.5 dB
 * steps, q = (dB + 100) * 2), out->pitch: YIN pitch byte.
 * Uses the static s_re / s_im buffers (not re-entrant).
 */
void feat_frame(const int16_t *x, feat_frame_t *out)
{
    if (!s_ready) feat_global_init();

    /* Energy of the raw (unwindowed) samples, scaled to +-1.0 full scale,
     * and the windowed copy for the FFT in the same pass. */
    float e = 0.0f;
    for (uint32_t n = 0; n < FEAT_WIN; n++) {
        float v = (float)x[n] * (1.0f / 32768.0f);
        e += v * v;
        s_re[n] = v * s_hamming[n];
        s_im[n] = 0.0f;
    }
    /* Zero-pad 400 -> 512 samples (the FFT needs a power of two). */
    for (uint32_t n = FEAT_WIN; n < FEAT_FFT; n++) { s_re[n] = 0.0f; s_im[n] = 0.0f; }
    /* Mean square in dBFS: a full-scale sine gives about -3 dB, silence
     * -100 dB (the 1e-10 avoids log10(0)). */
    float frame_db = 10.0f * log10f(e / (float)FEAT_WIN + 1e-10f);
    out->energy = db_to_q(frame_db);
    out->pitch = yin_pitch(x, frame_db);                /* uses s_im as scratch ...  */
    for (uint32_t n = 0; n < FEAT_FFT; n++) s_im[n] = 0.0f;   /* ... so clear it again */

    fft_run(&s_fft, s_re, s_im);
    /* Real input: bins 0..256 (DC .. Nyquist) hold all the information. */
    for (uint32_t k = 0; k <= FEAT_FFT / 2u; k++)          /* power spectrum in s_re */
        s_re[k] = s_re[k] * s_re[k] + s_im[k] * s_im[k];

    /* Triangular mel filter: weight rises 0 -> 1 from edge lo to mid and
     * falls 1 -> 0 from mid to hi. The weighted power sum is the band energy. */
    for (uint32_t b = 0; b < FEAT_BANDS; b++) {
        uint32_t lo = s_edge[b], mid = s_edge[b + 1u], hi = s_edge[b + 2u];
        float acc = 0.0f;
        for (uint32_t k = lo; k < hi && k <= FEAT_FFT / 2u; k++) {
            float w = k < mid ? (float)(k - lo) / (float)(mid - lo)
                              : (float)(hi - k) / (float)(hi - mid);
            acc += w * s_re[k];
        }
        /* normalise so a full-scale sine lands near 0 dB */
        /* (N/2)^2 = N^2/4 is |X|^2 of an unwindowed full-scale sine of N
         * samples at its own bin; the Hamming window and the triangle
         * weights move the real value by a few dB. Only differences between
         * frames and speakers matter later (compare.c subtracts band means),
         * so the absolute offset is harmless. */
        out->band[b] = db_to_q(10.0f * log10f(acc / (float)(FEAT_WIN * FEAT_WIN / 4u) + 1e-10f));
    }
}

/* Start a new feature stream writing into storage[0..cap-1] (e.g. s_ref for
 * the reference, s_user for the attempt). */
void feat_init(feat_stream_t *fs, feat_frame_t *storage, uint32_t cap)
{
    if (!s_ready) feat_global_init();
    fs->frames = storage;
    fs->cap = cap;
    fs->count = 0;
    fs->pend_len = 0;
    fs->dropped = 0;
}

/*
 * Feed n samples (any block size). Every time 400 samples are pending, one
 * frame is computed, then the window slides by 320 samples (the last 80
 * samples stay as the overlap with the next frame). Frames beyond `cap` are
 * counted in fs->dropped instead of stored: the phrase was longer than the
 * buffer (12 s reference / 17 s attempt).
 * Cost: one feat_frame() (FFT + YIN) per 20 ms of audio, so call it from the
 * main loop, not from an interrupt.
 */
void feat_push(feat_stream_t *fs, const int16_t *x, uint32_t n)
{
    while (n) {
        uint32_t take = AB_MIN(n, FEAT_WIN - fs->pend_len);
        memcpy(&fs->pend[fs->pend_len], x, take * sizeof(int16_t));
        fs->pend_len += take;
        x += take;
        n -= take;
        if (fs->pend_len == FEAT_WIN) {
            if (fs->count < fs->cap) feat_frame(fs->pend, &fs->frames[fs->count++]);
            else fs->dropped++;
            /* slide by one hop */
            memmove(fs->pend, &fs->pend[FEAT_HOP], (FEAT_WIN - FEAT_HOP) * sizeof(int16_t));
            fs->pend_len = FEAT_WIN - FEAT_HOP;
        }
    }
}
