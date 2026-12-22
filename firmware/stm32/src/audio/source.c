/* source.c -- see source.h / 参见 source.h */
/*
 * The format dispatcher: one interface (open / read / seek / close) in front
 * of the WAV and MP3 readers, so audio_engine.c never cares which it is.
 * Output is always int16 interleaved, s->ch = 1 or 2 channels at s->fs Hz.
 * Main loop only.
 * 格式分发器：在 WAV 和 MP3 读取器前面提供统一接口（open / read / seek / close），
 * 因此 audio_engine.c 无需关心具体是哪种格式。
 * 输出始终为 int16 交错格式，s->ch = 1 或 2 个声道，采样率为 s->fs Hz。
 * 仅在主循环中使用。
 *
 * Detection is by content, not by name: "RIFF" at offset 0 -> WAV, anything
 * else is tried as MP3 (minimp3 searches for a frame sync, and an "ID3" tag
 * at the start is skipped by mp3r_open).
 * 按内容而不是按文件名识别格式：偏移 0 处为 "RIFF" -> WAV，其他一律
 * 尝试按 MP3 处理（minimp3 会搜索帧同步字，开头的 "ID3" 标签
 * 由 mp3r_open 跳过）。
 *
 * Memory: the readers share one union in source_t, so the RAM cost is the
 * larger of the two (the MP3 reader: 4 KB input buffer, one decoded frame
 * of 4.5 KB and the minimp3 state), not the sum.
 * 内存：各读取器共用 source_t 中的一个 union，因此 RAM 占用取两者中
 * 较大的那个（MP3 读取器：4 KB 输入缓冲区、一个 4.5 KB 的已解码帧
 * 以及 minimp3 状态），而不是两者之和。
 *
 * HINT: to add a format (docs/architecture.md section 9): write a reader with
 *       the same shape as wav.c (open / read int16 frames / seek), add it to
 *       the union and to src_type_t in source.h, detect it here by its magic
 *       bytes, add a case to each switch, and add the extension to
 *       source_is_audio_name() so the file browser lists it. Keep the decoder
 *       stack use in mind (minimp3 already needs ~16.7 KB).
 * 提示：如需添加一种格式（docs/architecture.md 第 9 节）：按照 wav.c 的
 *       结构编写读取器（open / 读取 int16 帧 / seek），把它加入 source.h 中的
 *       union 和 src_type_t，在这里通过其魔数字节识别，在每个 switch 中
 *       添加一个 case，并把扩展名加入 source_is_audio_name()，使文件浏览器
 *       能列出它。注意解码器的栈占用（minimp3 已需要约 16.7 KB）。
 */
#include "source.h"
#include <string.h>
#include <ctype.h>

/* Case-insensitive "does s end with suffix" (FAT names come in any case).
 * 不区分大小写地判断 s 是否以 suffix 结尾（FAT 文件名大小写不定）。 */
static int ends_with_ci(const char *s, const char *suffix)
{
    size_t a = strlen(s), b = strlen(suffix);
    if (b > a) return 0;
    for (size_t i = 0; i < b; i++)
        if (tolower((unsigned char)s[a - b + i]) != tolower((unsigned char)suffix[i])) return 0;
    return 1;
}

/* Used by the file browser to decide which files to list (by extension only;
 * the actual format check happens in source_open).
 * 供文件浏览器决定列出哪些文件（只看扩展名；
 * 真正的格式检查在 source_open 中进行）。 */
int source_is_audio_name(const char *name)
{
    return ends_with_ci(name, ".wav") || ends_with_ci(name, ".mp3");
}

/*
 * Open `path`, detect the format and fill fs / ch / duration_ms.
 * Returns 0, -1 (file cannot be opened) or -2 (not a supported file; the
 * file is closed again). A RIFF file that wav_open rejects (e.g. ADPCM) is
 * not retried as MP3.
 * 打开 `path`，识别格式并填写 fs / ch / duration_ms。
 * 返回 0、-1（文件无法打开）或 -2（不是支持的文件；文件会被
 * 重新关闭）。被 wav_open 拒绝的 RIFF 文件（例如 ADPCM）不会
 * 再尝试按 MP3 打开。
 */
int source_open(source_t *s, const char *path)
{
    uint8_t magic[4] = { 0 };
    memset(s, 0, sizeof *s);
    if (afile_open(&s->file, path, AFILE_READ)) return -1;
    /* a short read leaves zeros in magic[], which then simply is not "RIFF";
     * both readers seek back to 0 themselves
     * 读取不足时 magic[] 中留下的是 0，自然不会是 "RIFF"；
     * 两个读取器都会自己 seek 回到 0 */
    afile_read(&s->file, magic, 4);

    int is_wav = !memcmp(magic, "RIFF", 4);
    if (is_wav) {
        if (wav_open(&s->u.wav, &s->file) == 0) {
            s->type = SRC_WAV;
            s->fs = s->u.wav.fs;
            s->ch = s->u.wav.ch_out;
            s->duration_ms = (uint32_t)((uint64_t)s->u.wav.total_frames * 1000u / s->fs);
            return 0;
        }
    } else if (mp3r_open(&s->u.mp3, &s->file) == 0) {
        s->type = SRC_MP3;
        s->fs = s->u.mp3.fs;
        s->ch = s->u.mp3.ch;
        s->duration_ms = s->u.mp3.duration_ms;
        return 0;
    }
    afile_close(&s->file);
    return -2;
}

/* Up to max_frames frames into out (s->ch channels). 0 = end of file.
 * 向 out 写入最多 max_frames 帧（s->ch 个声道）。返回 0 表示文件结束。 */
uint32_t source_read(source_t *s, int16_t *out, uint32_t max_frames)
{
    switch (s->type) {
    case SRC_WAV: return wav_read(&s->u.wav, out, max_frames);
    case SRC_MP3: return mp3r_read(&s->u.mp3, out, max_frames);
    default:      return 0;
    }
}

/* Seek in ms of file time. WAV: converted to an exact frame index.
 * MP3: estimated (see mp3r_seek_ms).
 * 按文件时间（ms）定位。WAV：换算为精确的帧索引。
 * MP3：估算位置（见 mp3r_seek_ms）。 */
int source_seek_ms(source_t *s, uint32_t ms)
{
    switch (s->type) {
    case SRC_WAV: return wav_seek(&s->u.wav, (uint32_t)((uint64_t)ms * s->fs / 1000u));
    case SRC_MP3: return mp3r_seek_ms(&s->u.mp3, ms);
    default:      return -1;
    }
}

/* Decoder read position in ms. Note the engine does not use this for its
 * display position (it uses the time-stretch position, which also accounts
 * for audio still buffered in the pipeline).
 * 解码器的读取位置（ms）。注意引擎显示的位置并不使用这个值
 * （它使用变速不变调模块的位置，该位置还考虑了仍缓存在
 * 处理流水线中的音频）。 */
uint32_t source_pos_ms(const source_t *s)
{
    switch (s->type) {
    case SRC_WAV: return (uint32_t)((uint64_t)s->u.wav.pos_frames * 1000u / s->fs);
    case SRC_MP3: return mp3r_pos_ms(&s->u.mp3);
    default:      return 0;
    }
}

/* Safe to call twice; afterwards source_read returns 0.
 * 重复调用是安全的；之后 source_read 返回 0。 */
void source_close(source_t *s)
{
    if (s->type != SRC_NONE) afile_close(&s->file);
    s->type = SRC_NONE;
}
