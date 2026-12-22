#!/usr/bin/env python3
"""Make an enhanced LRC file with word times for Audio Buddy.
为 Audio Buddy 生成带逐词时间的增强型 LRC 文件。

The practice result can name the wrong WORDS exactly when the subtitle file
has a time tag before every word (docs/practice_features.md, "Which word was
wrong"). Forced-alignment tools give those times; this script turns their
JSON output into the format the device reads:
只有当字幕文件在每个单词前都有时间标签时，练习结果才能准确指出读错的单词
（docs/practice_features.md，"Which word was wrong"）。强制对齐（forced alignment）
工具会给出这些时间；本脚本把它们的 JSON 输出转换成设备能读取的格式：

    [00:12.00]<00:12.00>Where <00:12.40>is <00:12.55>the <00:12.80>station?

Supported input (detected automatically):
支持的输入（自动识别）：

  WhisperX JSON   {"segments": [{"start", "end", "text",
                                 "words": [{"word", "start", "end"}, ...]}]}
                  one LRC line per segment.
  aeneas JSON     {"fragments": [{"begin", "end", "lines": ["word"]}, ...]}
                  (one fragment per word: text file with one word per line);
                  words are joined into lines at . ! ? or after --max-words.

  WhisperX JSON：每个 segment 生成一行 LRC。
  aeneas JSON  ：每个单词一个 fragment（文本文件每行一个单词）；
                 单词在 . ! ? 处或达到 --max-words 个之后合并成一行。

Usage:
用法：
    python words_to_lrc.py lesson.json lesson.lrc [--max-words 14]

Put lesson.lrc next to lesson.mp3 on the SD card. Standard library only.
把 lesson.lrc 放在 SD 卡上 lesson.mp3 的旁边。只使用标准库。
"""
import argparse
import json
import sys


def ts(sec):
    """seconds -> mm:ss.xx (LRC time, centiseconds)
    秒 -> mm:ss.xx（LRC 时间，单位为百分之一秒）"""
    cs = int(round(max(sec, 0.0) * 100))
    m, cs = divmod(cs, 6000)
    return f"{m:02d}:{cs / 100:05.2f}"


def line_text(words, line_start=None):
    """[(start_s or None, word), ...] -> one LRC line with a tag before each
    word. A word without a time gets no tag: the device estimates it between
    its neighbours (subtitle.c, sub_words_parse).
    [(start_s 或 None, word), ...] -> 一行 LRC，每个单词前带一个时间标签。
    没有时间的单词不加标签：设备会根据前后相邻单词估算它的时间
    （subtitle.c，sub_words_parse）。"""
    t0 = words[0][0] if words[0][0] is not None else (line_start or 0.0)
    return f"[{ts(t0)}]" + " ".join(w if t is None else f"<{ts(t)}>{w}" for t, w in words)


def from_whisperx(data):
    lines = []
    for seg in data.get("segments", []):
        words = []
        for w in seg.get("words", []):
            text = str(w.get("word", "")).strip()
            if not text:
                continue
            # WhisperX leaves "start" out for words it could not align
            # (numbers, symbols): no tag, the device estimates that word
            # WhisperX 对无法对齐的单词（数字、符号）不给出 "start"：
            # 这类单词不加标签，由设备估算其时间
            words.append((w.get("start"), text))
        if words:
            lines.append(line_text(words, seg.get("start", 0.0)))
    return lines


def from_aeneas(data, max_words):
    lines, cur = [], []
    for fr in data.get("fragments", []):
        text = " ".join(fr.get("lines", [])).strip()
        if not text:
            continue
        cur.append((float(fr.get("begin", 0.0)), text))
        if text[-1] in ".!?" or len(cur) >= max_words:
            lines.append(line_text(cur))
            cur = []
    if cur:
        lines.append(line_text(cur))
    return lines


def convert(data, max_words=14):
    if "segments" in data:
        return from_whisperx(data)
    if "fragments" in data:
        return from_aeneas(data, max_words)
    raise ValueError("unknown JSON: expected WhisperX 'segments' or aeneas 'fragments'")


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("json_in")
    ap.add_argument("lrc_out")
    ap.add_argument("--max-words", type=int, default=14,
                    help="aeneas: start a new line after this many words (default 14)")
    a = ap.parse_args(argv)
    with open(a.json_in, encoding="utf-8") as f:
        lines = convert(json.load(f), a.max_words)
    with open(a.lrc_out, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines) + "\n")
    print(f"wrote {a.lrc_out}: {len(lines)} lines")
    return 0


if __name__ == "__main__":
    sys.exit(main())
