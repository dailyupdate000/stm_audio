/*
 * test_main.c -- unit tests for the portable firmware modules, run on a PC.
 * Build + run:  powershell -File tests/host/build.ps1   (see tests/README.md)
 *
 * How it works
 *   The same .c files that run on the STM32 are compiled for the PC with
 *   HOST_BUILD defined (no registers, no DMA; files go through afile_stdio.c).
 *   Each test_xxx() feeds a known input -- usually a synthetic signal from
 *   synth.c -- and CHECK()s a property of the output. main() runs them all and
 *   the exit code is the number of failures, so a script or CI can gate on it.
 *
 * HINT: adding a test
 *   1. write  static void test_mything(void) { printf("mything\n"); CHECK(...); }
 *   2. call it from main();  3. add any new .c file to build.ps1.
 *   CHECK(cond, fmt, ...) counts a pass or prints "FAIL file:line: <msg>";
 *   put the measured value in the message so a failure explains itself.
 * HINT: test properties (frequency kept, score falls, duration ratio), not
 *   exact sample values -- the DSP may be tuned later and should not break
 *   tests that still describe correct behaviour.
 *
 * test_main.c —— 可移植固件模块的单元测试，在电脑上运行。
 * 构建并运行：命令见上（参见 tests/README.md）。
 *
 * 工作原理
 *   在 STM32 上运行的同一批 .c 文件，在定义 HOST_BUILD 的情况下为电脑编译
 *   （没有寄存器、没有 DMA；文件读写经过 afile_stdio.c）。每个 test_xxx()
 *   输入一个已知的信号 —— 通常是 synth.c 生成的合成信号 —— 并用 CHECK()
 *   检查输出的某个性质。main() 运行全部测试，退出码就是失败数，因此脚本或
 *   CI 可以据此判断是否通过。
 *
 * 提示：添加一个测试
 *   1. 按上面第 1 步的格式写一个 static 测试函数；
 *   2. 在 main() 中调用它；  3. 把新增的 .c 文件加入 build.ps1。
 *   CHECK(cond, fmt, ...) 统计一次通过，或者打印 "FAIL file:line: <msg>"；
 *   把测得的值写进消息里，这样失败信息本身就能说明问题。
 * 提示：测试性质（频率保持不变、得分下降、时长比例），而不是精确的采样值
 *   —— DSP 以后可能会调参，不应让仍然描述正确行为的测试因此失败。
 */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "timestretch.h"
#include "resampler.h"
#include "wav.h"
#include "features.h"
#include "vad.h"
#include "compare.h"
#include "intonation.h"
#include "subtitle.h"
#include "review.h"
#include "click.h"
#include "remote_protocol.h"
#include "bt_module.h"
#include "rate3.h"
#include "synth.h"

/* pass/fail counters, printed by main() */
/* 通过/失败计数，由 main() 打印 */
static int g_fail, g_pass;
#define CHECK(cond, ...) do { if (cond) g_pass++; else { g_fail++; printf("  FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* big buffers are static: 2 x 30 s at 16 kHz would overflow a default stack */
/* 大缓冲区用 static：2 x 30 s 的 16 kHz 数据会撑爆默认大小的栈 */
static ts_t g_ts;
static int16_t g_a[16000 * 30], g_b[16000 * 30];

/* zero-crossing based frequency estimate of a mono signal */
/* 基于过零点的单声道信号频率估计 */
static float est_freq(const int16_t *x, uint32_t n, uint32_t step, float fs)
{
    uint32_t zc = 0, first = 0, last = 0;
    for (uint32_t i = 1; i < n; i++) {
        if (x[(i - 1) * step] < 0 && x[i * step] >= 0) {
            if (!zc) first = i;
            last = i;
            zc++;
        }
    }
    return zc > 1 ? (float)(zc - 1) * fs / (float)(last - first) : 0.0f;
}

/* WSOLA time-stretch: a 440 Hz (+1234 Hz) stereo tone is played at several
 * speeds. Checks: output length scales as 1/speed, speed 1.0 is bit-exact,
 * the frequency (= pitch) stays 440 Hz, and changing speed while running works.
 * HINT: if this fails after tuning TS_* constants, look at the printed
 * measured frequency first -- a pitch error means overlap-add phase errors.
 * WSOLA 变速不变调（time-stretch）：以多种速度播放 440 Hz（+1234 Hz）的
 * 立体声音调。检查：输出长度按 1/speed 缩放，速度 1.0 时逐位一致，频率
 * （= 音高）保持 440 Hz，以及运行中改变速度能正常工作。
 * 提示：如果调整 TS_* 常量后此测试失败，先看打印出的实测频率 —— 音高错误
 * 意味着重叠相加（overlap-add）的相位有误。 */
static void test_timestretch(void)
{
    printf("timestretch\n");
    const uint32_t fs = 44100, n = fs * 3;
    int16_t *in = malloc(n * 2 * sizeof(int16_t)), *out = malloc(n * 5 * sizeof(int16_t));
    for (uint32_t i = 0; i < n; i++) {
        float t = (float)i / fs;
        in[2 * i]     = (int16_t)(8000 * sinf(2 * 3.14159265f * 440.0f * t) + 3000 * sinf(2 * 3.14159265f * 1234.0f * t));
        in[2 * i + 1] = (int16_t)(8000 * sinf(2 * 3.14159265f * 440.0f * t));
    }
    float speeds[] = { 1.0f, 0.5f, 0.75f, 1.25f, 1.5f, 2.0f };
    for (unsigned s = 0; s < sizeof speeds / sizeof speeds[0]; s++) {
        ts_init(&g_ts, fs, 2);
        ts_set_speed(&g_ts, speeds[s]);
        uint32_t ip = 0, op = 0;
        while (op < n * 2) {
            ip += ts_push(&g_ts, in + 2 * ip, AB_MIN(n - ip, 512u));
            if (ip >= n) ts_flush(&g_ts);
            uint32_t got = ts_pull(&g_ts, out + 2 * op, AB_MIN(1024u, n * 2 - op));
            op += got;
            if (!got && ip >= n) break;
        }
        float expect = (float)n / speeds[s];
        float ratio = (float)op / expect;
        CHECK(fabsf(ratio - 1.0f) < 0.02f, "speed %.2f: output %u frames, expected %.0f", speeds[s], op, expect);

        if (speeds[s] == 1.0f) {
            uint32_t hop = g_ts.hop, mism = 0;
            for (uint32_t i = hop; i < n - 2 * g_ts.N; i++)
                if (abs(out[2 * i] - in[2 * i]) > 1 || abs(out[2 * i + 1] - in[2 * i + 1]) > 1) mism++;
            CHECK(mism == 0, "speed 1.0 must be transparent, %u samples differ", mism);
        }
        /* pitch must not change: right channel is a pure 440 Hz tone */
        /* 音高不能改变：右声道是纯 440 Hz 音调 */
        float f = est_freq(out + 2 * 2000 + 1, op - 4000, 2, (float)fs);
        CHECK(fabsf(f - 440.0f) < 6.0f, "speed %.2f: pitch %.1f Hz (want 440)", speeds[s], f);
        printf("  speed %.2f -> %u frames (ratio %.4f), pitch %.1f Hz\n", speeds[s], op, ratio, f);
    }

    /* speed change while running must not glitch the length accounting */
    /* 运行中改变速度不能打乱长度统计 */
    ts_init(&g_ts, fs, 2);
    uint32_t ip = 0, op = 0, steps = 0;
    while (ip < n) {
        ts_set_speed(&g_ts, (steps++ / 20) % 2 ? 1.5f : 0.8f);
        ip += ts_push(&g_ts, in + 2 * ip, AB_MIN(n - ip, 441u));
        op += ts_pull(&g_ts, out + 2 * op, 4096);
    }
    CHECK(op > n / 2 && op < n * 2, "dynamic speed: %u frames", op);
    free(in); free(out);
}

/* Sample-rate converter 44.1 kHz -> 16 kHz: a 1 kHz sine must come out with
 * the right number of samples and still measure 1 kHz, and a 12 kHz tone
 * (above the new 8 kHz Nyquist) must be suppressed by at least 20 dB.
 * 采样率转换器 44.1 kHz -> 16 kHz：1 kHz 正弦波输出的采样数必须正确，且测得
 * 频率仍为 1 kHz；12 kHz 音调（高于新的 8 kHz 奈奎斯特频率）必须被抑制至少
 * 20 dB。 */
static void test_resampler(void)
{
    printf("resampler\n");
    static resampler_t rs;
    const uint32_t fin = 44100, fout = 16000, n = fin * 2;
    int16_t *in = malloc(n * sizeof(int16_t)), *out = malloc(n * sizeof(int16_t));
    for (uint32_t i = 0; i < n; i++) in[i] = (int16_t)(10000 * sinf(2 * 3.14159265f * 1000.0f * i / fin));
    rs_init(&rs, fin, fout, 1);
    uint32_t used_total = 0, produced = 0;
    while (used_total < n) {
        uint32_t used;
        produced += rs_process(&rs, in + used_total, AB_MIN(1000u, n - used_total), out + produced, n - produced, &used);
        used_total += used;
    }
    float expect = (float)n * fout / fin;
    CHECK(fabsf(produced - expect) < 4.0f, "produced %u, expected %.1f", produced, expect);
    float f = est_freq(out + 100, produced - 200, 1, (float)fout);
    CHECK(fabsf(f - 1000.0f) < 5.0f, "freq after resampling %.1f", f);
    /* alias test: 12 kHz tone must be strongly attenuated at 16 kHz output */
    /* 混叠测试：在 16 kHz 输出中 12 kHz 音调必须被大幅衰减 */
    for (uint32_t i = 0; i < n; i++) in[i] = (int16_t)(10000 * sinf(2 * 3.14159265f * 12000.0f * i / fin));
    rs_init(&rs, fin, fout, 1);
    uint32_t used;
    produced = rs_process(&rs, in, n, out, n, &used);
    double e = 0;
    for (uint32_t i = 1000; i < produced; i++) e += (double)out[i] * out[i];
    float rms = (float)sqrt(e / (produced - 1000));
    CHECK(rms < 10000 * 0.707f * 0.1f, "12 kHz alias rms %.1f should be < -20 dB", rms);
    printf("  1 kHz ok, 12 kHz alias rms %.1f (input 7071)\n", rms);
    free(in); free(out);
}

/* Writes a WAV with wav_write_*, reads it back with the player's parser, and
 * compares header fields, every sample, and seeking. test_tmp.wav is removed.
 * 用 wav_write_* 写一个 WAV，再用播放器的解析器读回，比较文件头字段、每个
 * 采样以及定位（seek）。最后删除 test_tmp.wav。 */
static void test_wav_roundtrip(void)
{
    printf("wav\n");
    afile_t f;
    wav_writer_t w;
    int16_t pcm[2000];
    for (int i = 0; i < 2000; i++) pcm[i] = (int16_t)(i * 13 - 9000);
    CHECK(afile_open(&f, "test_tmp.wav", AFILE_WRITE) == 0, "open for write");
    wav_write_begin(&w, &f, 22050, 2);
    wav_write(&w, pcm, 1000);
    wav_write_end(&w);
    afile_close(&f);

    wav_reader_t r;
    int16_t back[2000];
    CHECK(afile_open(&f, "test_tmp.wav", AFILE_READ) == 0, "open for read");
    CHECK(wav_open(&r, &f) == 0, "parse header");
    CHECK(r.fs == 22050 && r.ch_out == 2 && r.total_frames == 1000, "format %u Hz %u ch %u frames", r.fs, r.ch_out, r.total_frames);
    uint32_t got = wav_read(&r, back, 1000);
    CHECK(got == 1000 && !memcmp(back, pcm, sizeof pcm), "data roundtrip (%u frames)", got);
    wav_seek(&r, 500);
    wav_read(&r, back, 10);
    CHECK(back[0] == pcm[1000], "seek");
    afile_close(&f);
    remove("test_tmp.wav");
}

/* Writes test_bad.wav by hand: [optional junk chunk with length junk_len]
 * "fmt " (PCM, mono, 16 bit, 8 kHz), "data" with the size field data_len,
 * then `frames` real samples (value i). Returns wav_open's result.
 * 手工写出 test_bad.wav：[可选的 junk 块，长度为 junk_len]、"fmt "（PCM，
 * 单声道，16 位，8 kHz）、大小字段为 data_len 的 "data"，然后是 `frames`
 * 个真实采样（值为 i）。返回 wav_open 的结果。 */
static int wav_open_crafted(int junk, uint32_t junk_len, uint32_t data_len, uint32_t frames,
                            wav_reader_t *r, afile_t *f)
{
    static const uint8_t fmt[24] = { 'f','m','t',' ', 16,0,0,0, 1,0, 1,0, 0x40,0x1F,0,0,
                                     0x80,0x3E,0,0, 2,0, 16,0 };
    uint8_t le[4];
    FILE *fp = fopen("test_bad.wav", "wb");
    if (!fp) return 99;
    fwrite("RIFF\0\0\0\0WAVE", 1, 12, fp);
    if (junk) {
        fwrite("junk", 1, 4, fp);
        for (int i = 0; i < 4; i++) le[i] = (uint8_t)(junk_len >> (8 * i));
        fwrite(le, 1, 4, fp);
    }
    fwrite(fmt, 1, sizeof fmt, fp);
    fwrite("data", 1, 4, fp);
    for (int i = 0; i < 4; i++) le[i] = (uint8_t)(data_len >> (8 * i));
    fwrite(le, 1, 4, fp);
    for (uint32_t i = 0; i < frames; i++) { int16_t s = (int16_t)i; fwrite(&s, 2, 1, fp); }
    fclose(fp);
    if (afile_open(f, "test_bad.wav", AFILE_READ) != 0) return 98;
    return wav_open(r, f);
}

/* wav_open on broken headers: a data size of 0 or 0xFFFFFFFF, or one larger
 * than the file, means "to the end of the file"; a chunk length that would
 * wrap the 32-bit offset must end the walk (this used to loop forever).
 * 对损坏文件头调用 wav_open：数据大小为 0、0xFFFFFFFF 或大于文件本身时，
 * 表示"直到文件末尾"；会使 32 位偏移回绕的块长度必须终止块遍历（以前这里
 * 会死循环）。 */
static void test_wav_malformed(void)
{
    printf("wav malformed\n");
    static const uint32_t sizes[] = { 0u, 0xFFFFFFFFu, 1000000u, 0xFFFFFFF0u };
    afile_t f = { 0 };
    wav_reader_t r;
    int16_t back[100];
    for (unsigned k = 0; k < sizeof sizes / sizeof sizes[0]; k++) {
        int rc = wav_open_crafted(0, 0, sizes[k], 100, &r, &f);
        CHECK(rc == 0 && r.total_frames == 100, "data size 0x%08X: rc %d, %u frames (want 100)",
              (unsigned)sizes[k], rc, (unsigned)r.total_frames);
        uint32_t got = rc == 0 ? wav_read(&r, back, 100) : 0;
        CHECK(got == 100 && back[0] == 0 && back[99] == 99, "data size 0x%08X: read %u frames",
              (unsigned)sizes[k], (unsigned)got);
        afile_close(&f);
    }
    /* 12 + 8 + 0xFFFFFFF8 wraps to 12: the old walk went back to the start */
    /* 12 + 8 + 0xFFFFFFF8 回绕为 12：旧的遍历会回到开头 */
    int rc = wav_open_crafted(1, 0xFFFFFFF8u, 200, 100, &r, &f);
    CHECK(rc == -7, "junk chunk with wrapping length: rc %d (want -7, no hang)", rc);
    afile_close(&f);
    rc = wav_open_crafted(1, 0xFFFFFFFFu, 200, 100, &r, &f);
    CHECK(rc == -7, "junk chunk with length 0xFFFFFFFF: rc %d (want -7)", rc);
    afile_close(&f);
    /* a normal junk chunk before fmt is still skipped */
    /* fmt 之前的正常 junk 块仍然会被跳过 */
    rc = wav_open_crafted(1, 0, 200, 100, &r, &f);
    CHECK(rc == 0 && r.total_frames == 100, "empty junk chunk: rc %d, %u frames", rc, (unsigned)r.total_frames);
    afile_close(&f);
    remove("test_bad.wav");
}

/* Button gesture detector (click.c): feeds 1 ms samples of a pressed/released
 * key and counts the single, double and long-press events it reports, and
 * checks that contact bounce is not mistaken for a double click.
 * Time is simulated, so the test is exact and runs instantly.
 * 按键手势检测器（click.c）：以 1 ms 为间隔输入按下/松开的按键采样，统计它
 * 报告的单击、双击和长按事件，并检查触点抖动不会被误判为双击。
 * 时间是模拟的，因此测试结果精确，并且瞬间完成。 */
static void test_click(void)
{
    printf("click detector\n");
    click_t c;
    click_init(&c, 2);
    uint32_t t = 0;
    int singles = 0, doubles = 0, longs = 0;
    /* single click: press 80 ms */
    /* 单击：按下 80 ms */
    for (; t < 80; t++)   { click_event_t e = click_update(&c, 1, t); (void)e; }
    for (; t < 1000; t++) { click_event_t e = click_update(&c, 0, t); singles += e == CLICK_SINGLE; doubles += e == CLICK_DOUBLE; }
    CHECK(singles == 1 && doubles == 0, "single: %d singles %d doubles", singles, doubles);
    /* double click */
    /* 双击 */
    singles = doubles = 0;
    uint32_t t0 = t;
    for (; t < t0 + 1500; t++) {
        uint32_t r = t - t0;
        int p = (r < 80) || (r >= 200 && r < 280);
        click_event_t e = click_update(&c, p, t);
        singles += e == CLICK_SINGLE; doubles += e == CLICK_DOUBLE;
    }
    CHECK(singles == 0 && doubles == 1, "double: %d singles %d doubles", singles, doubles);
    /* long press */
    /* 长按 */
    t0 = t; singles = 0;
    int rel = 0, reps = 0;
    for (; t < t0 + 2000; t++) {
        click_event_t e = click_update(&c, t - t0 < 1200, t);
        longs += e == CLICK_LONG; rel += e == CLICK_LONG_RELEASE; reps += e == CLICK_REPEAT; singles += e == CLICK_SINGLE;
    }
    CHECK(longs == 1 && rel == 1 && singles == 0 && reps >= 2, "long: %d long %d release %d repeat %d single", longs, rel, reps, singles);
    /* bouncing contact must still be one click */
    /* 有抖动的触点仍必须算作一次单击 */
    t0 = t; singles = doubles = 0;
    for (; t < t0 + 1000; t++) {
        uint32_t r = t - t0;
        int p = (r < 5) ? (r & 1) : (r < 90);
        click_event_t e = click_update(&c, p, t);
        singles += e == CLICK_SINGLE; doubles += e == CLICK_DOUBLE;
    }
    CHECK(singles == 1 && doubles == 0, "bounce: %d singles %d doubles", singles, doubles);
}

/* ---------- phone/watch remote protocol v3 (shared/remote_protocol.h) ---- */
/* 手机/手表遥控协议 v3（shared/remote_protocol.h） */
static void test_remote_protocol(void)
{
    printf("remote protocol\n");
    char line[REMOTE_MAX_LINE];
    struct link_remote_cmd cmd = { RC_SPEED_SET, 125 };
    size_t n = remote_encode(MSG_COMMAND, &cmd, sizeof cmd, line, sizeof line);
    CHECK(n == 1u + 2u * sizeof cmd + 2u + 1u && line[0] == 'C' && line[n - 1u] == ';', "encode '%.*s'", (int)n, line);
    struct remote_decoder d;
    remote_decoder_init(&d);
    int ok = 0;
    for (const char *g = "xyz\n"; *g; g++) ok |= remote_decoder_feed(&d, *g);   /* garbage line / 垃圾行 */
    CHECK(!ok && d.errors == 1, "garbage rejected (errors %u)", (unsigned)d.errors);
    for (size_t i = 0; i < n; i++) ok |= remote_decoder_feed(&d, line[i]);
    struct link_remote_cmd back;
    memcpy(&back, d.payload, sizeof back);
    CHECK(ok && d.type == MSG_COMMAND && d.len == sizeof cmd && back.cmd == RC_SPEED_SET && back.arg == 125, "decode");
    line[3] = line[3] == '0' ? '1' : '0';                          /* corrupt one digit / 篡改一位数字 */
    ok = 0;
    for (size_t i = 0; i < n; i++) ok |= remote_decoder_feed(&d, line[i]);
    CHECK(!ok && d.errors == 2, "checksum error detected");
    /* typed by hand in a BLE test app: lower case, '\n' instead of ';' */
    /* 在 BLE 测试 App 中手工输入：小写字母，用 '\n' 代替 ';' */
    char hand[16];
    size_t m = remote_encode(MSG_HELLO, 0, 0, hand, sizeof hand);
    hand[m - 1u] = '\n';
    ok = 0;
    for (size_t i = 0; i < m; i++) ok |= remote_decoder_feed(&d, (char)(hand[i] >= 'A' && hand[i] <= 'F' ? hand[i] + 32 : hand[i]));
    CHECK(ok && d.type == MSG_HELLO && d.len == 0, "hello by hand '%.*s'", (int)m - 1, hand);
    /* the result is the longest message: must fit */
    /* 结果消息是最长的消息：必须放得下 */
    struct link_result r;
    memset(&r, 0xA5, sizeof r);
    CHECK(remote_encode(MSG_RESULT, &r, sizeof r, line, sizeof line) == 1u + 2u * sizeof r + 3u, "result fits");
    CHECK(sizeof(struct link_status) == 48 && sizeof(struct link_alert) == 36, "packed sizes %zu %zu",
          sizeof(struct link_status), sizeof(struct link_alert));
    /* the result byte offsets are written into docs/ble_gatt.md and
     * tools/ble_remote/index.html, so they must never move silently
     * 结果结构的字节偏移写在 docs/ble_gatt.md 和
     * tools/ble_remote/index.html 中，因此绝不能悄悄改变 */
    CHECK(sizeof(struct link_result) == 158 && offsetof(struct link_result, user_speed_x100) == 6 &&
          offsetof(struct link_result, phrase_start_ms) == 8 && offsetof(struct link_result, timeline) == 14 &&
          offsetof(struct link_result, seg) == 46 && offsetof(struct link_result, melody_ref) == 94 &&
          offsetof(struct link_result, melody_user) == 126 && sizeof(struct link_result) <= REMOTE_MAX_PAYLOAD,
          "link_result layout (size %zu)", sizeof(struct link_result));
}

/* ---------- Bluetooth module driver: AT dialogue without hardware -------- */
/* 蓝牙模块驱动：无硬件情况下的 AT 对话 */
static struct { int n[16]; uint8_t last[16][64]; uint8_t len[16]; } g_ev;

static void on_ev(uint8_t type, const uint8_t *p, uint8_t len)
{
    if (type >= 16) return;
    g_ev.n[type]++;
    g_ev.len[type] = len;
    memcpy(g_ev.last[type], p, len > 64 ? 64 : len);
}

static int tx_is(const char *want) { return !strcmp(bt_test_last_tx(), want); }

/* FSC-BT1036C driver without hardware: bt_test_feed() plays the module's
 * side of the AT dialogue, bt_test_last_tx() shows what the driver sent, and
 * bt_test_advance() moves the fake clock. Covers configuration, the
 * set-and-reboot path, BLE remote data, connect, headset keys, an unexpected
 * module restart, scan-and-pair, and ERR counting.
 * HINT: when you add a command to cfg_rest in bt_module.c, add its expected
 * line here in the same order, or the dialogue will stall at that step.
 * 无硬件测试 FSC-BT1036C 驱动：bt_test_feed() 扮演 AT 对话中模块的一方，
 * bt_test_last_tx() 显示驱动发出的内容，bt_test_advance() 推进模拟时钟。
 * 覆盖配置、设置后重启的流程、BLE 遥控数据、连接、耳机按键、模块意外重启、
 * 扫描并配对，以及 ERR 计数。
 * 提示：在 bt_module.c 的 cfg_rest 中新增命令时，要按相同顺序在这里加上它
 * 预期的那一行，否则对话会卡在那一步。 */
static void test_bt_module(void)
{
    printf("bt module (AT dialogue)\n");
    memset(&g_ev, 0, sizeof g_ev);
    bt_init("Buddy");
    bt_test_advance(1300);                                         /* boot wait after the reset pulse / 复位脉冲后的启动等待 */
    bt_test_feed("", on_ev);
    CHECK(tx_is("AT+VER"), "first command '%s'", bt_test_last_tx());
    bt_test_feed("\r\n+VER=BT1036,V2.1.4,20240719\r\n\r\nOK\r\n", on_ev);
    CHECK(tx_is("AT+PROFILE") && !strcmp(bt_version(), "BT1036,V2.1.4,20240719"), "version '%s'", bt_version());
    bt_test_feed("\r\n+PROFILE=339\r\n\r\nOK\r\n", on_ev);         /* already right / 已经正确 */
    CHECK(tx_is("AT+I2SCFG"), "after profile: '%s'", bt_test_last_tx());
    bt_test_feed("\r\n+I2SCFG=0\r\n\r\nOK\r\n", on_ev);            /* wrong: must be set + reboot / 不对：必须设置并重启 */
    CHECK(tx_is("AT+I2SCFG=3"), "set i2s: '%s'", bt_test_last_tx());
    bt_test_feed("OK\r\n", on_ev);
    CHECK(tx_is("AT+REBOOT"), "reboot: '%s'", bt_test_last_tx());
    bt_test_feed("OK\r\n", on_ev);
    bt_test_advance(2600);
    bt_test_feed("+PWRSTAT=1\r\n", on_ev);                         /* module up again: config restarts / 模块重新启动：配置从头开始 */
    CHECK(tx_is("AT+VER"), "config again: '%s'", bt_test_last_tx());
    const char *answers[] = { "+VER=BT1036,V2.1.4,20240719\r\nOK\r\n", "+PROFILE=339\r\nOK\r\n", "+I2SCFG=3\r\nOK\r\n" };
    for (int i = 0; i < 3; i++) bt_test_feed(answers[i], on_ev);
    int seen_name = 0, seen_sr = 0;
    for (int i = 0; i < 20 && !g_ev.n[BT_EVT_READY]; i++) {
        seen_name |= tx_is("AT+NAME=Buddy,0");
        seen_sr |= tx_is("AT+HFPSR=48000");
        bt_test_feed("OK\r\n", on_ev);
    }
    CHECK(g_ev.n[BT_EVT_READY] == 1 && bt_ready() && seen_name && seen_sr && bt_errors() == 0,
          "ready %d name %d sr %d errors %u", g_ev.n[BT_EVT_READY], seen_name, seen_sr, (unsigned)bt_errors());

    /* phone app connects and sends a command, split over two notifications */
    /* 手机 App 连接并发送一条命令，命令被拆分在两次通知中 */
    bt_test_feed("\r\n+GATTSTAT=3\r\n", on_ev);
    CHECK(g_ev.n[BT_EVT_BLE_STATE] == 1 && g_ev.last[BT_EVT_BLE_STATE][0] == 1 && bt_ble_connected(), "ble up");
    char msg[REMOTE_MAX_LINE], in[300];
    struct link_remote_cmd cmd = { RC_VOLUME_SET, -7 };
    size_t n = remote_encode(MSG_COMMAND, &cmd, sizeof cmd, msg, sizeof msg);
    snprintf(in, sizeof in, "\r\n+GATTDATA=4,%.4s\r\n\r\n+GATTDATA=%u,%s\r\n", msg, (unsigned)(n - 4u), msg + 4);
    bt_test_feed(in, on_ev);
    struct link_remote_cmd got;
    memcpy(&got, g_ev.last[BT_EVT_REMOTE_CMD], sizeof got);
    CHECK(g_ev.n[BT_EVT_REMOTE_CMD] == 1 && got.cmd == RC_VOLUME_SET && got.arg == -7, "remote command (%d)", g_ev.n[BT_EVT_REMOTE_CMD]);
    bt_test_feed("+GATTDATA=3,H00\r\n+GATTDATA=1,;\r\n", on_ev);   /* wrong checksum / 校验和错误 */
    CHECK(bt_remote_errors() == 1 && g_ev.n[BT_EVT_HELLO] == 0, "bad message dropped");
    n = remote_encode(MSG_HELLO, 0, 0, msg, sizeof msg);
    snprintf(in, sizeof in, "+GATTDATA=%u,%s\r\n", (unsigned)n, msg);
    bt_test_feed(in, on_ev);
    CHECK(g_ev.n[BT_EVT_HELLO] == 1, "hello");

    /* device -> phone: AT+GATTSEND=<len>,<message> */
    /* 设备 -> 手机：AT+GATTSEND=<len>,<message> */
    struct link_alert al;
    memset(&al, 0, sizeof al);
    al.kind = 2;
    strcpy(al.text, "Break, 25 min");
    CHECK(bt_remote_send(MSG_ALERT, &al, sizeof al) == 0, "queued");
    bt_test_feed("", on_ev);
    const char *tx = bt_test_last_tx();
    unsigned len = 0;
    int ok = sscanf(tx, "AT+GATTSEND=%u,", &len) == 1;
    const char *body = strchr(tx, ',');
    struct remote_decoder d;
    remote_decoder_init(&d);
    int dec = 0;
    for (const char *c = body ? body + 1 : ""; *c; c++) dec |= remote_decoder_feed(&d, *c);
    CHECK(ok && body && len == strlen(body + 1) && dec && d.type == MSG_ALERT && d.len == sizeof al &&
          !strcmp(((struct link_alert *)d.payload)->text, "Break, 25 min"), "gattsend '%.40s...'", tx);
    bt_test_feed("OK\r\n", on_ev);

    /* headset connects: music route opens; our own route changes are not keys */
    /* 耳机连接：打开音乐通路；我们自己引起的通路变化不算按键 */
    bt_test_feed("+A2DPDEV=AABBCCDDEEFF,My Headset\r\n+A2DPSTAT=3\r\n", on_ev);
    struct link_bt_state st;
    memcpy(&st, g_ev.last[BT_EVT_STATE], sizeof st);
    CHECK(st.conn == BT_CONNECTED && !strcmp(st.name, "My Headset") && st.bda[0] == 0xAA && st.bda[5] == 0xFF,
          "connected state (conn %u name '%s')", st.conn, st.name);
    CHECK(tx_is("AT+AUDROUTE=1"), "music route: '%s'", bt_test_last_tx());
    bt_test_feed("OK\r\n+PLAYSTAT=1\r\n+A2DPSTAT=5\r\n+AUDMODE=1\r\n", on_ev);
    memcpy(&st, g_ev.last[BT_EVT_STATE], sizeof st);
    CHECK(st.conn == BT_STREAMING && st.mode == LINK_MODE_A2DP && g_ev.n[BT_EVT_AVRC_KEY] == 0, "streaming, no key");
    bt_test_advance(1600);                                         /* past the 1.5 s "our own change" window / 越过 1.5 s 的"自身变化"窗口 */
    bt_test_feed("+PLAYSTAT=2\r\n+A2DPSTAT=4\r\n", on_ev);          /* headset key: pause / 耳机按键：暂停 */
    CHECK(g_ev.n[BT_EVT_AVRC_KEY] == 1 && g_ev.last[BT_EVT_AVRC_KEY][0] == AVRC_KEY_PAUSE, "pause key x%d", g_ev.n[BT_EVT_AVRC_KEY]);
    bt_test_advance(300);
    bt_test_feed("+PLAYSTAT=1\r\n+A2DPSTAT=5\r\n", on_ev);          /* second press: play / 第二次按下：播放 */
    CHECK(g_ev.n[BT_EVT_AVRC_KEY] == 2 && g_ev.last[BT_EVT_AVRC_KEY][0] == AVRC_KEY_PLAY, "play key x%d", g_ev.n[BT_EVT_AVRC_KEY]);
    /* HFP was not connected 2.5 s after A2DP: the driver connects it */
    /* A2DP 连接 2.5 s 后 HFP 仍未连接：由驱动去连接它 */
    bt_test_advance(700);
    bt_test_feed("", on_ev);
    CHECK(tx_is("AT+HFPCONN=AABBCCDDEEFF"), "hfp connect: '%s'", bt_test_last_tx());
    bt_test_feed("OK\r\n+HFPSTAT=3\r\n", on_ev);

    /* voice mode for practice; the headset button closes the voice link */
    /* 练习用的语音模式；耳机按键会关闭语音链路 */
    bt_set_mode(LINK_MODE_HFP);
    bt_test_feed("", on_ev);
    CHECK(tx_is("AT+AUDROUTE=0"), "route 0 first: '%s'", bt_test_last_tx());
    bt_test_feed("OK\r\n", on_ev);                                  /* (no +AUDMODE: not in AT manual 6.2) / （没有 +AUDMODE：AT 手册 6.2 中没有它） */
    CHECK(tx_is("AT+AUDROUTE=2"), "voice route: '%s'", bt_test_last_tx());
    bt_test_feed("OK\r\n+HFPAUDIO=1\r\n", on_ev);
    memcpy(&st, g_ev.last[BT_EVT_STATE], sizeof st);
    CHECK(st.conn == BT_SCO_OPEN && st.mode == LINK_MODE_HFP && g_ev.n[BT_EVT_HFP_KEY] == 0, "voice open");
    bt_test_advance(1600);
    bt_test_feed("+HFPAUDIO=0\r\n", on_ev);
    CHECK(g_ev.n[BT_EVT_HFP_KEY] == 1 && g_ev.last[BT_EVT_HFP_KEY][0] == HFP_KEY_HANGUP, "hang-up key");
    bt_test_advance(700);
    bt_test_feed("", on_ev);
    CHECK(tx_is("AT+AUDROUTE=2"), "voice reopened: '%s'", bt_test_last_tx());
    bt_test_feed("OK\r\n+HFPAUDIO=1\r\n", on_ev);

    /* the module restarts on its own: wait, then configure again */
    /* 模块自行重启：等待，然后重新配置 */
    bt_test_feed("+PWRSTAT=1\r\n", on_ev);
    CHECK(!bt_ready(), "not ready while booting");
    bt_test_advance(1300);
    bt_test_feed("", on_ev);
    CHECK(tx_is("AT+VER"), "re-configure after restart: '%s'", bt_test_last_tx());
    const char *again[] = { "+VER=BT1036,V2.1.4,20240719\r\nOK\r\n", "+PROFILE=339\r\nOK\r\n", "+I2SCFG=3\r\nOK\r\n" };
    for (int i = 0; i < 3; i++) bt_test_feed(again[i], on_ev);
    for (int i = 0; i < 20 && !bt_ready(); i++) bt_test_feed("OK\r\n", on_ev);
    CHECK(bt_ready() && g_ev.n[BT_EVT_READY] == 2, "ready again");

    /* pairing: the best audio device (class of device major 4) wins */
    /* 配对：选中最好的音频设备（设备类别 major 为 4） */
    bt_pair();
    bt_test_feed("", on_ev);
    CHECK(tx_is("AT+SCAN=1"), "scan: '%s'", bt_test_last_tx());
    bt_test_feed("OK\r\n+SCAN=0,-40,0,112233445566,Phone,5A020C\r\n+SCAN=1,-75,0,A1B2C3D4E5F6,Far Buds,240404\r\n"
                 "+SCAN=2,-58,0,0A0B0C0D0E0F,Near Buds,240418\r\n+SCAN=E\r\n", on_ev);
    CHECK(g_ev.n[BT_EVT_SCAN_DONE] == 1 && g_ev.last[BT_EVT_SCAN_DONE][0] == 1 && tx_is("AT+A2DPCONN=0A0B0C0D0E0F"),
          "pair picks the nearest headset: '%s'", bt_test_last_tx());
    bt_test_feed("ERR005\r\n", on_ev);
    CHECK(bt_errors() == 1, "ERR counted (%u)", (unsigned)bt_errors());
}

/* ---------- 16 <-> 48 kHz conversion for the Bluetooth module ----------- */
/* 用于蓝牙模块的 16 <-> 48 kHz 转换 */
static double rms(const int16_t *x, uint32_t n, uint32_t step)
{
    double s = 0;
    for (uint32_t i = 0; i < n; i++) s += (double)x[i * step] * x[i * step];
    return sqrt(s / n);
}

/* 16 <-> 48 kHz x3 converter used for Bluetooth practice mode: every filter
 * phase must sum to 1.0 (32768 in Q15) so DC gain is exact; a tone must pass
 * up (images below -50 dB) and back down with unity gain; a 20 kHz tone must
 * be attenuated by more than 70 dB when going down to 16 kHz.
 * 蓝牙练习模式使用的 16 <-> 48 kHz x3 转换器：每个滤波器相位之和必须为 1.0
 * （Q15 中的 32768），以保证直流增益精确；一个音调必须能以单位增益上变换
 * （镜像低于 -50 dB）再下变换回来；下变换到 16 kHz 时，20 kHz 音调必须被
 * 衰减 70 dB 以上。 */
static void test_rate3(void)
{
    printf("rate3 (16 <-> 48 kHz)\n");
    for (int p = 0; p < 3; p++) {
        int s = 0;
        for (unsigned k = 0; k < RATE3_PHASE; k++) s += rate3_coef[3 * k + p];
        CHECK(s == 32768, "phase %d sums to %d", p, s);
    }
    static int16_t lo[1600 * 2], hi[4800 * 2], back[1700];
    for (int i = 0; i < 1600; i++) lo[2 * i] = lo[2 * i + 1] = (int16_t)(10000.0 * sin(6.283185307 * 1000.0 * i / 16000.0));
    up3_t u;
    up3_init(&u);
    for (int b = 0; b < 1600; b += 80) up3_run(&u, lo + 2 * b, 80, hi + 6 * b);   /* in interrupt-sized pieces / 按中断大小分块 */
    float f = est_freq(hi + 2 * 480, 4320, 2, 48000.0f);
    double r = rms(hi + 2 * 480, 4320, 2) / rms(lo + 2 * 160, 1440, 2);
    CHECK(fabsf(f - 1000.0f) < 5.0f && fabs(r - 1.0) < 0.01, "up: %.1f Hz, gain %.4f", f, r);
    /* image check: 16 kHz-rate content repeated would show up at 15 and 17 kHz.
     * Remove the 1 kHz tone with the ideal signal and look at what is left.
     * 镜像检查：16 kHz 采样率内容的重复会出现在 15 和 17 kHz 处。
     * 用理想信号减去 1 kHz 音调，看剩下的是什么。 */
    double err = 0, sig = 0;
    for (int i = 480; i < 4800; i++) {
        double ideal = 10000.0 * sin(6.283185307 * 1000.0 * (i - 23.5) / 48000.0);
        err += (hi[2 * i] - ideal) * (hi[2 * i] - ideal);
        sig += ideal * ideal;
    }
    CHECK(10.0 * log10(err / sig) < -50.0, "up: images + error %.1f dB", 10.0 * log10(err / sig));
    down3_t d;
    down3_init(&d);
    uint32_t n = 0;
    for (int b = 0; b < 4800; b += 240) n += down3_run(&d, hi + 2 * b, 240, back + n);
    f = est_freq(back + 160, n - 160, 1, 16000.0f);
    r = rms(back + 160, n - 160, 1) / rms(lo + 2 * 160, 1440, 2);
    CHECK(n == 1600 && fabsf(f - 1000.0f) < 5.0f && fabs(r - 1.0) < 0.01, "down: %u samples, %.1f Hz, gain %.4f", (unsigned)n, f, r);
    /* aliasing: a 20 kHz tone at 48 kHz must not come through to 16 kHz */
    /* 混叠：48 kHz 下的 20 kHz 音调不能漏到 16 kHz 输出中 */
    for (int i = 0; i < 4800; i++) hi[2 * i] = (int16_t)(10000.0 * sin(6.283185307 * 20000.0 * i / 48000.0));
    down3_init(&d);
    n = down3_run(&d, hi, 4800, back);
    double att = 20.0 * log10(rms(back + 100, n - 100, 1) / 7071.0 + 1e-9);
    CHECK(att < -70.0, "20 kHz alias %.1f dB", att);
}

/* ---------- speech comparison on synthetic speech ------------------------ */
/* 基于合成语音的语音比对 */
static feat_frame_t g_fref[FEAT_MAX_REF], g_fuser[FEAT_MAX_USER];

static uint32_t extract(const int16_t *x, uint32_t n, feat_frame_t *f, uint32_t cap)
{
    feat_stream_t fs;
    feat_init(&fs, f, cap);
    feat_push(&fs, x, n);
    return fs.count;
}

static const syl_t k_sentence[] = {
    { 'a', 't', 0.22f }, { 'i', 0, 0.18f }, { 'u', 's', 0.25f }, { 'e', 'k', 0.20f },
    { 'o', 0, 0.24f },   { 'a', 's', 0.20f }, { 'i', 't', 0.22f }, { 'o', 'k', 0.26f },
};
#define NSYL ((int)(sizeof k_sentence / sizeof k_sentence[0]))

static void run_case(const char *name, const syl_t *user_syl, float f0_user, float stretch,
                     int expect_bad_syl, int expect_good)
{
    uint32_t na = synth_render(k_sentence, NSYL, 120.0f, 1.0f, 0.04f, 0.3f, -70.0f, g_a, 16000 * 30, 1);
    uint32_t nb = synth_render(user_syl, NSYL, f0_user, stretch, 0.04f, 0.6f, -60.0f, g_b, 16000 * 30, 2);
    uint32_t fa = extract(g_a, na, g_fref, FEAT_MAX_REF);
    uint32_t fb = extract(g_b, nb, g_fuser, FEAT_MAX_USER);
    cmp_result_t r;
    int st = compare_run(g_fref, fa, g_fuser, fb, &cmp_default_config, &r);
    printf("  %-34s score %3u  speed %.2f  cost %.1f  segs %u", name, r.score, r.speed_ratio, r.mean_cost, r.n_seg);
    for (int k = 0; k < r.n_seg; k++)
        printf("  [%s %u-%u ms, user %u-%u]", cmp_kind_name(r.seg[k].kind), r.seg[k].ref_start_ms, r.seg[k].ref_end_ms,
               r.seg[k].user_start_ms, r.seg[k].user_end_ms);
    printf("\n");
    CHECK(st == CMP_OK, "%s: status %d", name, st);
    if (expect_good) {
        CHECK(r.score >= 75, "%s: score %u should be high", name, r.score);
        CHECK(r.n_seg <= 1, "%s: %u segments flagged on a correct attempt", name, r.n_seg);
    }
    if (expect_bad_syl >= 0) {
        float t0 = synth_syl_start(k_sentence, expect_bad_syl, 1.0f, 0.04f, 0.3f) * 1000.0f;
        float t1 = t0 + k_sentence[expect_bad_syl].dur_s * 1000.0f;
        int hit = 0;
        for (int k = 0; k < r.n_seg; k++)
            if ((float)r.seg[k].ref_end_ms > t0 - 60 && (float)r.seg[k].ref_start_ms < t1 + 60) hit = 1;
        CHECK(hit, "%s: wrong syllable at %.0f-%.0f ms not found", name, t0, t1);
        /* The same error in the USER's recording (lead-in 0.6 s, stretched):
         * some segment's user range must reach the end of the user's wrong
         * syllable, so "listen to yourself" plays all of it. This catches a
         * user end taken from the smallest user frame of the last row.
         * 用户录音中的同一个错误（前导 0.6 s，经过拉伸）：某个片段的用户
         * 范围必须到达用户错误音节的结尾，这样"听听自己的"才会完整播放它。
         * 这能发现"用户结束位置取自最后一行最小用户帧"这类错误。 */
        float u0 = synth_syl_start(user_syl, expect_bad_syl, stretch, 0.04f, 0.6f) * 1000.0f;
        float u1 = u0 + user_syl[expect_bad_syl].dur_s * stretch * 1000.0f;
        int uhit = 0;
        for (int k = 0; k < r.n_seg; k++)
            if ((float)r.seg[k].user_start_ms < u1 && (float)r.seg[k].user_end_ms + 80.0f >= u1 &&
                r.seg[k].user_end_ms > r.seg[k].user_start_ms) uhit = 1;
        CHECK(uhit, "%s: user range does not cover the wrong syllable (%.0f-%.0f ms)", name, u0, u1);
    }
}

/* Speech comparison end to end: the same synthetic sentence said by another
 * "voice" (different f0) and at another speed must score high; the version
 * with a wrong vowel or a missing syllable must score lower and the wrong
 * part must be reported at the right syllable. A silent attempt must give
 * CMP_NO_SPEECH_USER.
 * HINT: if scores drift after changing features.c or compare.c, print the
 * per-syllable costs -- they show which stage changed.
 * 端到端的语音比对：同一个合成句子由另一种"声音"（不同的 f0）以另一种
 * 速度说出时，必须得高分；含错误元音或缺失音节的版本必须得分较低，并且
 * 错误部分必须报告在正确的音节上。静音的尝试必须得到 CMP_NO_SPEECH_USER。
 * 提示：如果修改 features.c 或 compare.c 后得分漂移，打印每个音节的代价
 * —— 它们能显示是哪个阶段变了。 */
static void test_compare(void)
{
    printf("practice compare (synthetic speech)\n");
    syl_t wrong[NSYL], missing[NSYL];
    memcpy(wrong, k_sentence, sizeof wrong);
    wrong[4].vowel = 'i';                              /* "o" said as "i" / 把 "o" 说成了 "i" */
    memcpy(missing, k_sentence, sizeof missing);
    missing[2].vowel = 'a'; missing[2].consonant = 0;  /* "su" said as "a" / 把 "su" 说成了 "a" */

    run_case("same voice, same speed", k_sentence, 120.0f, 1.0f, -1, 1);
    run_case("other voice (f0 210 Hz)", k_sentence, 210.0f, 1.0f, -1, 1);
    run_case("other voice, 1.4x slower", k_sentence, 210.0f, 1.4f, -1, 1);
    run_case("other voice, 0.7x faster", k_sentence, 180.0f, 0.7f, -1, 1);
    run_case("wrong vowel in syllable 5", wrong, 210.0f, 1.0f, 4, 0);
    run_case("wrong vowel, 1.3x slower", wrong, 200.0f, 1.3f, 4, 0);
    run_case("syllable 3 changed, 0.8x", missing, 160.0f, 0.8f, 2, 0);
    syl_t held[NSYL];                                  /* wrong vowel, and held 2.5x as long / 元音错误，且拖长到 2.5 倍 */
    memcpy(held, wrong, sizeof held);
    held[4].dur_s *= 2.5f;
    run_case("wrong vowel held long", held, 200.0f, 1.0f, 4, 0);

    /* silence from the user must be reported, not scored */
    /* 用户静音必须被报告出来，而不是被打分 */
    memset(g_b, 0, sizeof(int16_t) * 16000 * 3);
    uint32_t na = synth_render(k_sentence, NSYL, 120.0f, 1.0f, 0.04f, 0.3f, -70.0f, g_a, 16000 * 30, 1);
    uint32_t fa = extract(g_a, na, g_fref, FEAT_MAX_REF);
    uint32_t fb = extract(g_b, 16000 * 3, g_fuser, FEAT_MAX_USER);
    cmp_result_t r;
    CHECK(compare_run(g_fref, fa, g_fuser, fb, NULL, &r) == CMP_NO_SPEECH_USER, "silent user -> NO_SPEECH_USER");
}

/* ---- pitch (YIN in features.c) ----
 * A sustained synthetic vowel at a known f0 must be measured within 3 %
 * (half a semitone); silence must be reported as unvoiced.
 * 音高（features.c 中的 YIN）：已知 f0 的持续合成元音，测量误差必须在 3 %
 * （半个半音）以内；静音必须报告为清音/无声。 */
static void test_pitch(void)
{
    printf("pitch tracker (YIN)\n");
    static const syl_t vowel[] = { { 'a', 0, 0.8f } };
    const float f0s[] = { 85.0f, 120.0f, 210.0f, 330.0f };
    synth_set_melody(NULL, 0);
    for (unsigned k = 0; k < sizeof f0s / sizeof f0s[0]; k++) {
        uint32_t na = synth_render(vowel, 1, f0s[k], 1.0f, 0.0f, 0.1f, -80.0f, g_a, 16000 * 30, 7);
        uint32_t fa = extract(g_a, na, g_fref, FEAT_MAX_REF);
        /* median over the voiced frames, ignoring the 0.1 s lead-in */
        /* 对浊音帧取中位数，忽略开头 0.1 s 的前导 */
        float v[64]; uint32_t nv = 0, unv = 0;
        for (uint32_t i = 8; i < fa && nv < 64; i++) {
            if (g_fref[i].pitch) v[nv++] = feat_pitch_hz(g_fref[i].pitch); else unv++;
        }
        for (uint32_t i = 1; i < nv; i++) for (uint32_t j = i; j > 0 && v[j - 1] > v[j]; j--) { float x = v[j]; v[j] = v[j - 1]; v[j - 1] = x; }
        float med = nv ? v[nv / 2] : 0.0f;
        printf("  f0 %5.1f Hz -> measured %5.1f Hz (%u voiced, %u unvoiced frames)\n", f0s[k], med, nv, unv);
        CHECK(fabsf(med / f0s[k] - 1.0f) < 0.03f, "f0 %.0f measured %.1f", f0s[k], med);
        CHECK(nv >= 25, "f0 %.0f: only %u voiced frames", f0s[k], nv);
    }
    memset(g_a, 0, 16000 * sizeof(int16_t));
    uint32_t fa = extract(g_a, 16000, g_fref, FEAT_MAX_REF), voiced = 0;
    for (uint32_t i = 0; i < fa; i++) voiced += g_fref[i].pitch != FEAT_PITCH_NONE;
    CHECK(voiced == 0, "silence: %u frames reported voiced", voiced);
    CHECK(feat_pitch_quantise(feat_pitch_hz(100)) == 100, "pitch byte round trip");
}

/* ---- intonation (intonation.c via compare_run) ----
 * Reference: a question (pitch rises on the last syllables), 120 Hz voice.
 * A different voice (210 Hz), slower, with the SAME melody must score well
 * and be recognised as rising; a statement-like fall and a monotone must be
 * told apart.
 * 语调（通过 compare_run 调用 intonation.c）：
 * 参考：一个疑问句（最后几个音节音高上升），120 Hz 的声音。
 * 另一种声音（210 Hz）、更慢、但旋律相同时，必须得高分并被识别为上升；
 * 像陈述句那样的下降以及单调平直的语调必须能被区分出来。 */
static const float k_question[NSYL]  = { 0, 0, 0, 0, 0, 1, 4, 8 };
static const float k_statement[NSYL] = { 3, 3, 2, 2, 1, 0, -2, -4 };

static cmp_result_t into_case(const char *name, float f0, float stretch, const float *melody)
{
    synth_set_melody(k_question, NSYL);
    uint32_t na = synth_render(k_sentence, NSYL, 120.0f, 1.0f, 0.04f, 0.3f, -70.0f, g_a, 16000 * 30, 1);
    synth_set_melody(melody, NSYL);
    uint32_t nb = synth_render(k_sentence, NSYL, f0, stretch, 0.04f, 0.5f, -60.0f, g_b, 16000 * 30, 2);
    synth_set_melody(NULL, 0);
    uint32_t fa = extract(g_a, na, g_fref, FEAT_MAX_REF);
    uint32_t fb = extract(g_b, nb, g_fuser, FEAT_MAX_USER);
    cmp_result_t r;
    compare_run(g_fref, fa, g_fuser, fb, &cmp_default_config, &r);
    printf("  %-30s words %3u  melody %3u (dev %.2f st)  ending ref %s / user %s\n", name, r.score,
           r.pitch_score, r.pitch_dev_st, intonation_dir_name(r.end_ref), intonation_dir_name(r.end_user));
    return r;
}

/* Melody (intonation) check: same melody in another voice passes; a falling
 * ending instead of a rising one, or a flat monotone, is caught.
 * 旋律（语调）检查：同一旋律换一种声音能通过；句尾下降而不是上升，或者
 * 平直单调，都会被发现。 */
static void test_intonation(void)
{
    printf("intonation\n");
    cmp_result_t same = into_case("same melody, other voice 1.3x", 210.0f, 1.3f, k_question);
    cmp_result_t fall = into_case("falling instead of rising", 200.0f, 1.0f, k_statement);
    cmp_result_t flat = into_case("flat (monotone)", 180.0f, 0.8f, NULL);
    CHECK(same.pitch_valid && same.pitch_score >= 70, "same melody: pitch score %u", same.pitch_score);
    CHECK(same.end_ref == 1 && same.end_user == 1, "same melody: endings %d/%d", same.end_ref, same.end_user);
    CHECK(fall.end_user == -1, "falling attempt: ending %d", fall.end_user);
    CHECK(fall.pitch_score + 25 <= same.pitch_score, "falling scores %u vs same %u", fall.pitch_score, same.pitch_score);
    CHECK(flat.end_user == 0 && flat.pitch_score + 15 <= same.pitch_score, "flat: ending %d score %u", flat.end_user, flat.pitch_score);
    /* the melody must not disturb the word comparison */
    /* 旋律不能干扰词语比对 */
    CHECK(same.n_seg <= 1 && fall.n_seg <= 1, "melody change flagged as wrong words (%u, %u segs)", same.n_seg, fall.n_seg);
    int ok_bins = 0;
    for (unsigned b = 0; b < CMP_TIMELINE_BINS; b++) ok_bins += same.melody_ref[b] != CMP_PITCH_NONE && same.melody_user[b] != CMP_PITCH_NONE;
    CHECK(ok_bins >= 20, "melody contour has only %d bins", ok_bins);

    /* Ending penalty is applied AFTER the cap at 100: hand-made contours with a
     * tiny mean deviation (0.7 st, raw score 107.5) but a falling ending where
     * the original rises must score exactly 100 - 25 = 75, not 83.
     * 句尾惩罚在封顶 100 之后才扣：手工构造的音高轮廓平均偏差很小
     * （0.7 st，原始得分 107.5），但原句上升处变成了下降，得分必须恰好是
     * 100 - 25 = 75，而不是 83。 */
    static uint16_t uidx[100];
    memset(g_fref, 0, sizeof(feat_frame_t) * 100);
    memset(g_fuser, 0, sizeof(feat_frame_t) * 100);
    for (int i = 0; i < 100; i++) {
        int k = i < 65 ? 0 : (i - 65) * 8 / 34;               /* 0..8 quarter-st = 0..2 st / 0..8 个四分之一半音 = 0..2 st */
        g_fref[i].pitch = (uint8_t)(97 + k);                  /* rises at the end / 句尾上升 */
        g_fuser[i].pitch = (uint8_t)(97 - k);                 /* falls at the end / 句尾下降 */
        uidx[i] = (uint16_t)i;
    }
    cmp_result_t pr;
    memset(&pr, 0, sizeof pr);
    intonation_analyse(g_fref, 100, 0, 100, g_fuser, 0, 100, uidx, &pr);
    printf("  hand-made: dev %.2f st, ending %s / %s, melody %u\n", pr.pitch_dev_st,
           intonation_dir_name(pr.end_ref), intonation_dir_name(pr.end_user), pr.pitch_score);
    CHECK(pr.pitch_valid && pr.pitch_dev_st < 1.0f && pr.end_ref == 1 && pr.end_user == -1,
          "hand-made contours: valid %u dev %.2f ending %d/%d", pr.pitch_valid, pr.pitch_dev_st, pr.end_ref, pr.end_user);
    CHECK(pr.pitch_score == 75, "wrong ending must cost the full 25 points: score %u (want 75)", pr.pitch_score);
}

/* ---- subtitles (audio/subtitle.c) ---- */
/* 字幕（audio/subtitle.c） */
static void write_text(const char *path, const char *text)
{
    FILE *f = fopen(path, "wb");
    if (f) { fputs(text, f); fclose(f); }
}

static sub_t g_sub;

/* Subtitle parser: SRT / VTT / LRC time stamps, text cleanup and lookup of
 * the line that is active at a given playback time.
 * 字幕解析器：SRT / VTT / LRC 时间戳、文本清理，以及查找给定播放时间处
 * 正在显示的那一行。 */
static void test_subtitles(void)
{
    printf("subtitles\n");
    uint32_t a, b;
    const char *e;
    CHECK(sub_parse_time("00:01:02,345", &e, &a) && a == 62345, "srt time %u", a);
    CHECK(sub_parse_time("01:02.5", &e, &a) && a == 62500, "vtt short time %u", a);
    CHECK(sub_parse_time("[x", &e, &a) == 0, "bad time accepted");
    char o[64];
    static const char k_in[] = "Caf\xC3\xA9 \xE2\x80\x9Cna\xC3\xAFve\xE2\x80\x9D <i>ok</i>\r\nnext";
    sub_fold_ascii(k_in, (uint32_t)strlen(k_in), o, sizeof o);
    CHECK(!strcmp(o, "Cafe \"naive\" ok next"), "fold: '%s'", o);
    /* the same text saved as Windows-1252 (not UTF-8): one byte per letter */
    /* 同一段文字以 Windows-1252（不是 UTF-8）保存：每个字母一个字节 */
    static const char k_cp[] = "Caf\xE9 \x93na\xEFve\x94 \x96 Sch\xF6n \xC9t\xE9";
    sub_fold_ascii(k_cp, (uint32_t)strlen(k_cp), o, sizeof o);
    CHECK(!strcmp(o, "Cafe \"naive\" - Schon Ete"), "fold latin-1: '%s'", o);

    /* SRT with a BOM, CRLF line ends, a two-line cue and an empty cue */
    /* 带 BOM、CRLF 换行、一条两行字幕和一条空字幕的 SRT */
    write_text("lesson.srt", "\xEF\xBB\xBF" "1\r\n00:00:01,000 --> 00:00:03,500\r\nWhere is the\r\n<b>station</b>?\r\n\r\n"
               "2\r\n00:00:04,000 --> 00:00:06,000\r\n\r\n"
               "3\r\n00:00:07,250 --> 00:00:09,000\r\nIt's next to the bank.\r\n");
    CHECK(sub_open(&g_sub, "lesson.mp3") == 0 && g_sub.fmt == SUB_SRT, "srt not found");
    while (sub_process(&g_sub)) { }
    CHECK(sub_count(&g_sub) == 2, "srt cues %u (want 2)", sub_count(&g_sub));
    const char *t1 = sub_text_at(&g_sub, 2000);
    CHECK(t1 && !strcmp(t1, "Where is the station?"), "srt text '%s'", t1 ? t1 : "(null)");
    CHECK(sub_text_at(&g_sub, 3600) == NULL, "text shown between cues");
    const char *t2 = sub_text_at(&g_sub, 8000);
    CHECK(t2 && !strcmp(t2, "It's next to the bank."), "srt text 2 '%s'", t2 ? t2 : "(null)");
    CHECK(sub_cue_at(&g_sub, 7000, &a, &b) && a == 7250 && b == 9000, "cue_at (300 ms lookahead) %u-%u", a, b);
    CHECK(sub_next_cue(&g_sub, 1000, &a, &b) && a == 7250, "next cue %u", a);
    CHECK(sub_prev_cue(&g_sub, 7250, &a, &b) && a == 1000, "prev cue %u", a);
    sub_close(&g_sub);
    remove("lesson.srt");

    /* LRC with metadata, offset, a repeated line (two time tags) out of order */
    /* 带元数据、偏移量、一行重复歌词（两个时间标签）且顺序打乱的 LRC */
    write_text("song.lrc", "[ti:Test]\n[offset:+200]\n[00:05.00]second\n[00:02.00][00:09.50]chorus\n[00:12.00]\n");
    CHECK(sub_open(&g_sub, "song.wav") == 0 && g_sub.fmt == SUB_LRC, "lrc not found");
    while (sub_process(&g_sub)) { }
    CHECK(sub_count(&g_sub) == 4, "lrc cues %u (want 4)", sub_count(&g_sub));
    const char *l1 = sub_text_at(&g_sub, 2000);          /* 00:02.00 - 200 ms offset = 1.8 s / 00:02.00 减去 200 ms 偏移 = 1.8 s */
    CHECK(l1 && !strcmp(l1, "chorus"), "lrc text '%s'", l1 ? l1 : "(null)");
    const char *l2 = sub_text_at(&g_sub, 6000);
    CHECK(l2 && !strcmp(l2, "second"), "lrc text 2 '%s'", l2 ? l2 : "(null)");
    CHECK(sub_cue_at(&g_sub, 9400, &a, &b) && a == 9300 && b == 11800, "lrc chorus 2: %u-%u", a, b);
    sub_close(&g_sub);
    remove("song.lrc");
    CHECK(sub_open(&g_sub, "nothing.mp3") != 0, "missing subtitle file reported as found");
}

/* ---- review / spaced repetition (practice/review.c) ---- */
/* 复习 / 间隔重复（practice/review.c） */
static review_t g_rv;

/* Words of a subtitle line with times (subtitle.c sub_words*): exact times
 * from enhanced-LRC / WebVTT word tags, the estimate by word length when
 * there are none, the LRC offset, and the overlap rule practice uses to mark
 * the wrong words.
 * 带时间信息的字幕行单词（subtitle.c 的 sub_words*）：来自增强 LRC /
 * WebVTT 单词标签的精确时间、没有标签时按单词长度估算的时间、LRC 偏移量，
 * 以及练习时用来标记错误单词的重叠规则。 */
static sub_words_t g_words;

static void test_subtitle_words(void)
{
    printf("subtitle words\n");
    sub_words_t *w = &g_words;
    const char *lrc = "<00:12.00>Where <00:12.40>is <00:12.55>the <00:12.80>station?";
    uint32_t n = sub_words_parse(lrc, (uint32_t)strlen(lrc), 0, 12000, 13600, w);
    CHECK(n == 4 && w->n_exact == 4 && !strcmp(w->text, "Where is the station?"), "lrc words %u exact %u '%s'", n, w->n_exact, w->text);
    CHECK(w->w[0].start_ms == 12000 && w->w[1].start_ms == 12400 && w->w[2].start_ms == 12550 &&
          w->w[3].start_ms == 12800 && w->w[2].end_ms == 12800 && w->w[3].end_ms == 13600,
          "lrc times %u %u %u %u end %u", w->w[0].start_ms, w->w[1].start_ms, w->w[2].start_ms, w->w[3].start_ms, w->w[3].end_ms);
    CHECK(w->w[3].off == 13 && w->w[3].len == 8, "word position %u+%u", w->w[3].off, w->w[3].len);

    /* LRC [offset:+200]: tag times move 200 ms earlier, like the line times */
    /* LRC [offset:+200]：标签时间与行时间一样提前 200 ms */
    sub_words_parse(lrc, (uint32_t)strlen(lrc), 200, 11800, 13400, w);
    CHECK(w->w[1].start_ms == 12200, "offset: %u (want 12200)", w->w[1].start_ms);

    /* WebVTT inline tags; the first word has none: it starts at the span */
    /* WebVTT 行内标签；第一个单词没有标签：它从时间段起点开始 */
    const char *vtt = "Where <00:00:12.400>is <00:00:12.550>the <00:00:12.800>station?";
    n = sub_words_parse(vtt, (uint32_t)strlen(vtt), 0, 11900, 13600, w);
    CHECK(n == 4 && w->n_exact == 3 && !w->w[0].exact && w->w[0].start_ms == 11900 && w->w[1].start_ms == 12400,
          "vtt: %u words, %u exact, first %u", n, w->n_exact, w->w[0].start_ms);

    /* no tags: weights Where 7, is 4, the 5, station? 7+2+5 = 14 (sum 30)
     * over 1000..2000 ms
     * 无标签：权重 Where 7、is 4、the 5、station? 7+2+5 = 14（总和 30），
     * 分布在 1000..2000 ms 上 */
    const char *plain = "Where is the station?";
    n = sub_words_parse(plain, (uint32_t)strlen(plain), 0, 1000, 2000, w);
    CHECK(n == 4 && w->n_exact == 0 && w->w[0].start_ms == 1000 && w->w[1].start_ms == 1233 &&
          w->w[2].start_ms == 1366 && w->w[3].start_ms == 1533 && w->w[3].end_ms == 2000,
          "estimate %u %u %u %u end %u", w->w[0].start_ms, w->w[1].start_ms, w->w[2].start_ms, w->w[3].start_ms, w->w[3].end_ms);

    /* dialogue dashes and HTML tags are not words */
    /* 对话破折号和 HTML 标签不算单词 */
    const char *dash = "- <i>Hi</i> there! -";
    n = sub_words_parse(dash, (uint32_t)strlen(dash), 0, 0, 1000, w);
    CHECK(n == 2 && w->w[0].len == 2 && w->w[1].len == 6, "dash line: %u words '%s'", n, w->text);

    /* more than SUB_MAX_WORDS words: the last one takes the rest of the line */
    /* 超过 SUB_MAX_WORDS 个单词：最后一个单词包含该行剩余的全部内容 */
    char many[200] = "";
    for (int k = 0; k < 30; k++) strcat(many, "ab ");
    n = sub_words_parse(many, (uint32_t)strlen(many), 0, 0, 3000, w);
    CHECK(n == SUB_MAX_WORDS && w->w[SUB_MAX_WORDS - 1].off + w->w[SUB_MAX_WORDS - 1].len == strlen(w->text),
          "many words: %u, last covers to the end", n);

    /* overlap rule (exact times again: the 12550..12800, station 12800..13600) */
    /* 重叠规则（再次使用精确时间：the 为 12550..12800，station 为 12800..13600） */
    sub_words_parse(lrc, (uint32_t)strlen(lrc), 0, 12000, 13600, w);
    int f, l;
    CHECK(sub_words_in_range(w, 12580, 12760, &f, &l) == 1 && f == 2 && l == 2, "inside 'the': %d..%d", f, l);
    CHECK(sub_words_in_range(w, 12900, 13500, &f, &l) == 1 && f == 3 && l == 3, "inside 'station': %d..%d", f, l);
    CHECK(sub_words_in_range(w, 12380, 12420, &f, &l) >= 1 && f <= 1 && l >= 1, "short segment at a word edge: %d..%d", f, l);
    CHECK(sub_words_in_range(w, 12000, 13600, &f, &l) == 4 && f == 0 && l == 3, "whole line: %d..%d", f, l);
    CHECK(sub_words_in_range(w, 14000, 15000, &f, &l) == 0 && f < 0, "after the line: %d", f);

    /* through a real file: enhanced LRC, the line clips the speech span */
    /* 通过真实文件：增强 LRC，字幕行裁剪语音时间段 */
    write_text("words.lrc", "[00:12.00]<00:12.00>Where <00:12.40>is <00:12.55>the <00:12.80>station?\n[00:14.00]Next line\n");
    CHECK(sub_open(&g_sub, "words.mp3") == 0, "words.lrc not found");
    while (sub_process(&g_sub)) { }
    CHECK(sub_words(&g_sub, 12500, 11000, 20000, w) && w->n == 4 && w->n_exact == 4 &&
          w->cue_start_ms == 12000 && w->cue_end_ms == 14000 && w->w[3].end_ms == 14000,
          "file words %u exact %u cue %u-%u last end %u", w->n, w->n_exact, w->cue_start_ms, w->cue_end_ms, w->w[3].end_ms);
    const char *shown = sub_text_at(&g_sub, 12500);
    CHECK(shown && !strcmp(shown, "Where is the station?"), "tags hidden on screen: '%s'", shown ? shown : "(null)");
    CHECK(!sub_words(&g_sub, 30000, 0, 0, w), "no line at 30 s");
    sub_close(&g_sub);
    remove("words.lrc");
}

/* Leitner review list: builds a stats.csv with known history and checks the
 * box number and due date of each phrase (box 0 = due today); with 20
 * phrases only REVIEW_MAX are listed, worst score first.
 * 莱特纳盒复习列表：构造一个已知历史记录的 stats.csv，检查每个句子的盒号
 * 和到期日（盒 0 = 今天到期）；有 20 个句子时只列出 REVIEW_MAX 个，得分
 * 最差的排在最前。 */
static void test_review(void)
{
    printf("review (Leitner)\n");
    CHECK(review_day_number(2000, 1, 1) == 0 && review_day_number(2000, 3, 1) == 60 &&
          review_day_number(2026, 12, 21) - review_day_number(2026, 12, 20) == 1, "day numbers");
    CHECK(review_interval_days(0) == 0 && review_interval_days(1) == 1 && review_interval_days(3) == 4, "intervals");
    write_text("stats.csv",
        "date,time,file,phrase_start_ms,phrase_len_ms,score,wrong_parts,speed_ratio_x100,playback_speed_x100\n"
        /* A: passed, then failed yesterday -> box 0, due / A：先通过，昨天失败 -> 盒 0，到期 */
        "2026-12-18,10:00:00,/EN/unit1.mp3,1000,2500,90,0,100,100\n"
        "2026-12-20,10:00:00,/EN/unit1.mp3,1000,2500,55,2,110,100\n"
        /* B: passed 3x, last today -> box 3, due in 4 days: NOT due (old 6-number format) / B：通过 3 次，最后一次在今天 -> 盒 3，4 天后到期：未到期（旧的 6 数字格式） */
        "2026-12-19,09:00:00,/EN/unit1.mp3,5000,2000,85,0,100,100\n"
        "2026-12-20,09:00:00,/EN/unit1.mp3,5000,2000,88,0,100,100\n"
        "2026-12-21,09:00:00,/EN/unit1.mp3,5000,2000,95,0,100,100,90\n"
        /* C: passed once 2 days ago -> box 1 (1 day): due; path with a comma, new 7-number format / C：2 天前通过一次 -> 盒 1（1 天）：到期；路径中含逗号，新的 7 数字格式 */
        "2026-12-19,11:00:00,/EN/a,b.mp3,300,1800,82,0,95,100,70\n");
    CHECK(review_begin(&g_rv, "stats.csv", review_day_number(2026, 12, 21), 80) == 0, "open log");
    while (review_step(&g_rv)) { }
    CHECK(g_rv.n == 3, "phrases %u (want 3)", g_rv.n);
    CHECK(g_rv.n_due == 2, "due %u (want 2)", g_rv.n_due);
    if (g_rv.n_due == 2) {
        const review_item_t *x = &g_rv.item[g_rv.due[0]], *y = &g_rv.item[g_rv.due[1]];
        CHECK(x->start_ms == 1000 && x->box == 0 && x->last_score == 55, "first due: %u box %u", x->start_ms, x->box);
        CHECK(y->start_ms == 300 && y->box == 1 && !strcmp(y->name, "a,b.mp3"), "second due: %u '%s'", y->start_ms, y->name);
        char path[64];
        CHECK(review_item_path("stats.csv", y, path, sizeof path) == 0 && !strcmp(path, "/EN/a,b.mp3"), "path '%s'", path);
    }
    remove("stats.csv");

    /* 20 due phrases: the list keeps the 16 most urgent, wherever they are in
     * the log. The two worst (score 10 and 11) are written last.
     * 20 个到期句子：无论它们在日志中的哪个位置，列表都保留最紧急的 16 个。
     * 最差的两个（得分 10 和 11）写在最后。 */
    FILE *f = fopen("stats.csv", "w");
    for (int i = 0; i < 20; i++)
        fprintf(f, "2026-12-20,10:00:00,/EN/long.mp3,%d,1500,%d,1,100,100,70\n", i * 2000, i < 18 ? 50 + i : 10 + (i - 18));
    fclose(f);
    CHECK(review_begin(&g_rv, "stats.csv", review_day_number(2026, 12, 21), 80) == 0, "open log 2");
    while (review_step(&g_rv)) { }
    CHECK(g_rv.n == 20 && g_rv.n_due == REVIEW_MAX, "due %u of %u (want %u)", g_rv.n_due, g_rv.n, REVIEW_MAX);
    CHECK(g_rv.item[g_rv.due[0]].last_score == 10 && g_rv.item[g_rv.due[1]].last_score == 11 &&
          g_rv.item[g_rv.due[2]].last_score == 50, "most urgent first: %u %u %u", g_rv.item[g_rv.due[0]].last_score,
          g_rv.item[g_rv.due[1]].last_score, g_rv.item[g_rv.due[2]].last_score);
    remove("stats.csv");

    /* Pass rule = the device's: score >= pass_score AND wrong_parts == 0. A
     * high score with a wrong part is a fail (box 0, due today); a clean pass
     * today goes to box 1 (due tomorrow).
     * 通过规则与设备相同：score >= pass_score 且 wrong_parts == 0。得分高但
     * 有一处错误算失败（盒 0，今天到期）；今天无错误地通过则进入盒 1（明天
     * 到期）。 */
    write_text("stats.csv",
        "2026-12-21,08:00:00,/EN/u2.mp3,1000,2000,95,1,100,100,80\n"   /* D: 95 but 1 wrong part / D：95 分但有 1 处错误 */
        "2026-12-21,08:05:00,/EN/u2.mp3,4000,2000,95,0,100,100,80\n"); /* E: clean pass today / E：今天无错误地通过 */
    CHECK(review_begin(&g_rv, "stats.csv", review_day_number(2026, 12, 21), 80) == 0, "open log 3");
    while (review_step(&g_rv)) { }
    CHECK(g_rv.n == 2 && g_rv.n_due == 1, "pass rule: %u phrases, %u due (want 2/1)", g_rv.n, g_rv.n_due);
    if (g_rv.n == 2 && g_rv.n_due == 1) {
        const review_item_t *d = &g_rv.item[g_rv.due[0]];
        CHECK(d->start_ms == 1000 && d->box == 0, "score 95 with a wrong part must fail: %u box %u", d->start_ms, d->box);
        CHECK(g_rv.item[1].box == 1, "clean pass: box %u (want 1)", g_rv.item[1].box);
    }
    remove("stats.csv");
}

/* Phrase tracker: three synthetic sentences separated by 0.6 s silences must
 * give exactly three phrase starts and three phrase ends.
 * 句子跟踪器：三个由 0.6 s 静音隔开的合成句子，必须恰好得到三次句子开始和
 * 三次句子结束。 */
static void test_phrase_tracker(void)
{
    printf("phrase tracker\n");
    /* three "sentences" separated by 0.6 s pauses */
    /* 三个由 0.6 s 停顿隔开的"句子" */
    uint32_t n = 0;
    for (int s = 0; s < 3; s++) {
        n += synth_render(k_sentence, 4, 130.0f, 1.0f, 0.05f, 0.0f, -80.0f, g_a + n, 16000 * 30 - n, 3 + s);
        for (int i = 0; i < 16000 * 6 / 10; i++) g_a[n++] = 0;
    }
    phrase_tracker_t pt;
    phrase_init(&pt, 16000);
    phrase_evt_t ev[8];
    int starts = 0, ends = 0;
    for (uint32_t i = 0; i < n; i += 256) {
        int k = phrase_feed(&pt, g_a + i, AB_MIN(256u, n - i), ev, 8);
        for (int j = 0; j < k; j++) { starts += ev[j].type == PHRASE_EVT_START; ends += ev[j].type == PHRASE_EVT_END; }
    }
    CHECK(starts == 3 && ends == 3, "found %d starts, %d ends (want 3/3)", starts, ends);
}

/* Runs every test. Order does not matter, except feat_global_init() (tables
 * used by features.c) must come first. Returns the failure count.
 * 运行所有测试。顺序无关紧要，但 feat_global_init()（初始化 features.c
 * 使用的查找表）必须最先调用。返回失败数。 */
void test_usb(int *pass, int *fail);        /* test_usb.c */
void test_hid(int *pass, int *fail);        /* test_hid.c */

int main(void)
{
    feat_global_init();
    test_remote_protocol();
    test_bt_module();
    test_rate3();
    test_click();
    test_wav_roundtrip();
    test_wav_malformed();
    test_resampler();
    test_timestretch();
    test_phrase_tracker();
    test_compare();
    test_pitch();
    test_intonation();
    test_subtitles();
    test_subtitle_words();
    test_review();
    test_usb(&g_pass, &g_fail);
    test_hid(&g_pass, &g_fail);
    printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
