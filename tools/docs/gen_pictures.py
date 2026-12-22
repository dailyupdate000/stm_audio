#!/usr/bin/env python3
"""
gen_pictures.py -- draw the pictures in docs/images/ (SVG, no dependencies).

    python tools/docs/gen_pictures.py            # writes docs/images/*.svg

Two kinds of pictures:

1. OLED screens (screen_*.svg). A small 128x64 frame buffer with the same
   drawing calls as firmware/stm32/src/bsp/oled.c (text, hline, rect,
   invert, progress) and the *real* font, read from bsp/font5x7.h. The
   coordinates are copied from app/ui.c, so the pictures show what the
   display really looks like. If you change a screen in ui.c, change the
   matching function here and run the script again.

2. Diagrams that explain an idea (gap mode, phrase choice, intonation,
   Leitner review, subtitle index, phone result page, the USB drive
   pictures usb_*.svg). Plain SVG drawn by
   hand-written helpers below.

Only the Python standard library is used, so this runs offline anywhere.

gen_pictures.py —— 绘制 docs/images/ 中的图片（SVG，无依赖）。

    python tools/docs/gen_pictures.py            # 写出 docs/images/*.svg

两类图片：

1. OLED 屏幕（screen_*.svg）。一个 128x64 的小帧缓冲区，其绘图调用与
   firmware/stm32/src/bsp/oled.c 相同（text、hline、rect、invert、progress），
   并使用从 bsp/font5x7.h 读取的*真实*字体。坐标从 app/ui.c 复制而来，因此
   图片展示的就是显示屏的真实样子。如果你修改了 ui.c 中的某个界面，请修改
   这里对应的函数并重新运行本脚本。

2. 解释某个概念的示意图（间隔模式、短语选择、语调、莱特纳复习、字幕索引、
   手机结果页、U盘相关图片 usb_*.svg）。由下面手写的辅助函数绘制的普通 SVG。

只使用 Python 标准库，因此可以在任何地方离线运行。
"""
import math
import os
import re
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
OUT = os.path.join(ROOT, "docs", "images")
FONT_H = os.path.join(ROOT, "firmware", "stm32", "src", "bsp", "font5x7.h")

# ---------------------------------------------------------------- colours --
INK = "#1b1f24"
MUTED = "#5b6470"
LINE = "#d0d5dc"
BG = "#ffffff"
ACCENT = "#1f6feb"
OK = "#1a7f37"
BAD = "#cf222e"
WARN = "#9a6700"
PURPLE = "#8250df"
OLED_ON = "#9be7ff"        # light blue OLED pixels / 浅蓝色 OLED 像素
OLED_OFF = "#0b1220"
FONT = "font-family:system-ui,-apple-system,'Segoe UI',Roboto,sans-serif"


# ============================================================ OLED model ==
def load_font():
    """Parse k_font5x7[95][5] from font5x7.h: column-major, bit 0 = top row.
    从 font5x7.h 解析 k_font5x7[95][5]：按列存储，bit 0 = 最上面一行。"""
    src = open(FONT_H, encoding="utf-8").read()
    body = src[src.index("k_font5x7"):]
    groups = re.findall(r"\{\s*(0x[0-9A-Fa-f]{2})\s*,\s*(0x[0-9A-Fa-f]{2})\s*,\s*(0x[0-9A-Fa-f]{2})\s*,"
                        r"\s*(0x[0-9A-Fa-f]{2})\s*,\s*(0x[0-9A-Fa-f]{2})\s*\}", body)
    if len(groups) < 95:
        sys.exit(f"font5x7.h: expected 95 glyphs, found {len(groups)}")
    return [[int(v, 16) for v in g] for g in groups[:95]]


GLYPHS = load_font()
W, H = 128, 64


class Oled:
    """Same primitives as bsp/oled.c, on a Python frame buffer.
    与 bsp/oled.c 相同的绘图原语，作用于 Python 帧缓冲区。"""

    def __init__(self):
        self.px = [[0] * W for _ in range(H)]

    def pixel(self, x, y, on=1):
        if 0 <= x < W and 0 <= y < H:
            self.px[y][x] = on

    def hline(self, x, y, w, on=1):
        for i in range(w):
            self.pixel(x + i, y, on)

    def vline(self, x, y, h, on=1):
        for i in range(h):
            self.pixel(x, y + i, on)

    def rect(self, x, y, w, h, fill, on=1):
        if fill:
            for j in range(h):
                self.hline(x, y + j, w, on)
        else:
            self.hline(x, y, w, on); self.hline(x, y + h - 1, w, on)
            self.vline(x, y, h, on); self.vline(x + w - 1, y, h, on)

    def invert(self, x, y, w, h):
        for j in range(y, y + h):
            for i in range(x, x + w):
                if 0 <= i < W and 0 <= j < H:
                    self.px[j][i] ^= 1

    def text(self, x, y, s, scale=1):
        for ch in s:
            c = ord(ch)
            g = GLYPHS[c - 32] if 32 <= c < 127 else GLYPHS[ord("?") - 32]
            for col in range(5):
                for row in range(7):
                    if g[col] >> row & 1:
                        self.rect(x + col * scale, y + row * scale, scale, scale, 1)
            x += 6 * scale
        return x

    @staticmethod
    def width(s, scale=1):
        return len(s) * 6 * scale - scale

    def center(self, y, s, scale=1):
        self.text((W - self.width(s, scale)) // 2, y, s, scale)

    def progress(self, x, y, w, h, num, den):
        self.rect(x, y, w, h, 0)
        fill = int((w - 2) * min(num, den) / den) if den else 0
        self.rect(x + 1, y + 1, fill, h - 2, 1)

    # -- ui.c helpers ------------------------------------------------------
    def title(self, t):
        self.text(0, 0, t)
        self.hline(0, 9, W)

    def row(self, i, text, sel):
        y = 12 + i * 10
        self.text(4, y + 1, text)
        if sel:
            self.invert(0, y, W, 10)

    def status_bar(self, left="BT", batt="82%"):
        x = 0
        for item in left.split():
            x = self.text(x, 0, item) + 4
        self.text(W - self.width(batt), 0, batt)
        self.hline(0, 9, W)

    def wrapped(self, s, y, max_lines, cols=21):
        """Same algorithm as draw_wrapped() in ui.c.
        与 ui.c 中 draw_wrapped() 相同的算法。"""
        lines = 0
        while s and lines < max_lines:
            s = s.lstrip(" ")
            n, last_space = 0, 0
            while n < len(s) and n < cols:
                if s[n] == " ":
                    last_space = n
                n += 1
            if n < len(s) and last_space:
                n = last_space
            line, s = s[:n], s[n:].lstrip(" ")
            if s and lines == max_lines - 1:
                line = line[:cols - 1] + "~" if len(line) >= cols else line + "~"
            self.text(0, y + lines * 9, line)
            lines += 1
        return lines

    def svg(self, caption=None, scale=4):
        """The display in a dark bezel. Pixels are merged into runs per row.
        带深色边框的显示屏。每行的像素被合并为连续段。"""
        pad = 14
        cap_h = 26 if caption else 0
        sw, sh = W * scale + 2 * pad, H * scale + 2 * pad + cap_h
        out = [f'<svg xmlns="http://www.w3.org/2000/svg" width="{sw}" height="{sh}" viewBox="0 0 {sw} {sh}">',
               f'<rect width="{sw}" height="{sh - cap_h}" rx="14" fill="#202833"/>',
               f'<rect x="{pad - 2}" y="{pad - 2}" width="{W * scale + 4}" height="{H * scale + 4}" rx="3" fill="{OLED_OFF}"/>',
               f'<g fill="{OLED_ON}">']
        for y in range(H):
            x = 0
            while x < W:
                if self.px[y][x]:
                    x0 = x
                    while x < W and self.px[y][x]:
                        x += 1
                    out.append(f'<rect x="{pad + x0 * scale}" y="{pad + y * scale}" '
                               f'width="{(x - x0) * scale - 0.6:.1f}" height="{scale - 0.6:.1f}"/>')
                else:
                    x += 1
        out.append("</g>")
        if caption:
            out.append(f'<text x="{sw / 2}" y="{sh - 8}" text-anchor="middle" font-size="14" fill="{MUTED}" '
                       f'style="{FONT}">{esc(caption)}</text>')
        out.append("</svg>")
        return "\n".join(out)


def esc(s):
    return s.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")


# ================================================================ screens ==
# Example data shared by the screens: an English listening exercise.
# 各界面共用的示例数据：一段英语听力练习。
LINE_TEXT = "Excuse me, is this the right train to the airport?"


def screen_player_subtitles():
    """draw_player_subtitles() in ui.c.
    对应 ui.c 中的 draw_player_subtitles()。"""
    o = Oled()
    o.status_bar("BT W", "82%")
    o.wrapped(LINE_TEXT, 12, 3)
    o.progress(0, 40, W, 4, 72, 220)
    xe = o.text(0, 47, "0.85x")
    o.text(xe + 6, 47, "> 1:12/3:40")
    return o


def screen_gap():
    """Player with subtitles while gap mode waits for the user (draw_gap).
    间隔模式等待用户跟读时带字幕的播放器界面（draw_gap）。"""
    o = screen_player_subtitles()
    o.rect(0, 55, W, 9, 1, 0)
    x = o.text(0, 56, "Repeat now") + 4
    o.progress(x, 56, W - x, 7, 1800, 3900)
    return o


def screen_practice_line():
    """Practice, LISTEN state, phrase taken from a subtitle line.
    练习，LISTEN（聆听）状态，短语取自一行字幕。"""
    o = Oled()
    o.title("Line 72.4s")
    o.text(W - o.width("0.85x"), 0, "0.85x")
    o.center(22, "Listen", 2)
    o.progress(4, 44, W - 8, 6, 900, 2600)
    o.wrapped(LINE_TEXT, 52, 1)
    return o


def example_result():
    """A plausible result: one wrong word, one missing syllable, question ending.
    一个合理的结果：一个错词、一个漏掉的音节、疑问句结尾。"""
    tl = [0] * 64
    for b in range(0, 4): tl[b] = 4                    # pause before speech / 说话前的停顿
    for b in range(22, 30): tl[b] = 1                  # wrong word / 错词
    for b in range(44, 48): tl[b] = 2                  # missing syllable / 漏掉的音节
    for b in range(60, 64): tl[b] = 4
    # melody in half-semitones relative to the speaker's median
    # 旋律，单位为相对于说话人中位音高的半个半音
    ref, usr = [], []
    for k in range(64):
        t = k / 63
        if k < 4 or k >= 60:
            ref.append(None); usr.append(None); continue
        base = 7 * math.sin(t * 11) + (4 if t < .3 else 0)              # word stress / 单词重音
        if t > .72:                                                      # the ending / 句尾
            ref.append(min(20, base + 22 * (t - .72) / .25))             # question: rises / 疑问句：上扬
            usr.append(max(-20, base * .8 - 14 * (t - .72) / .25))       # spoken as a statement / 说成了陈述句
        else:
            ref.append(base)
            usr.append(base * .8 + 1.5)
    return tl, ref, usr


def screen_practice_result():
    """draw_practice() RESULT state, words view.
    draw_practice() 的 RESULT（结果）状态，单词视图。"""
    o = Oled()
    o.title("Line 72.4s")
    o.text(W - o.width("0.85x"), 0, "0.85x")
    o.text(0, 12, "74", 2)
    o.text(40, 12, "2 to fix")
    o.text(40, 21, "you 0.92x")
    o.text(W - o.width("mel 48"), 12, "mel 48")
    tl, _, _ = example_result()
    y = 31
    for b, k in enumerate(tl):                          # draw_timeline()
        x = b * 2
        if k == 0: o.hline(x, y + 4, 2)
        elif k == 1: o.rect(x, y, 2, 9, 1)
        elif k == 2:
            for j in range(0, 9, 2): o.pixel(x + (1 if j & 2 else 0), y + j)
        elif k == 3: o.rect(x, y + 2, 2, 5, 1)
    o.hline(44, y + 11, 17)                             # selected segment underline / 选中片段的下划线
    o.text(0, 46, "1/2 wrong 0.9s")
    o.text(0, 56, "REC:hear 2x:mine")
    return o


def screen_practice_words():
    """draw_practice() RESULT state with subtitle words (draw_result_words()):
    wrong words inverted, the selected error underlined. Same wrapping as ui.c.
    draw_practice() 带字幕单词的 RESULT（结果）状态（draw_result_words()）：
    错词反色显示，选中的错误加下划线。换行方式与 ui.c 相同。"""
    o = Oled()
    o.title("Line 72.4s")
    o.text(W - o.width("0.85x"), 0, "0.85x")
    o.text(0, 12, "74", 2)
    o.text(40, 12, "2 to fix")
    o.text(40, 21, "you 0.92x")
    o.text(W - o.width("mel 48"), 12, "mel 48")
    t = "Where is the station? It's next to the bank."
    bad, sel = {"station?", "bank."}, "station?"
    lines, p, cols = [], 0, 21                         # greedy wrap as in ui.c / 与 ui.c 相同的贪心换行
    while p < len(t):
        while p < len(t) and t[p] == " ": p += 1
        if p >= len(t): break
        n, last = 0, 0
        while p + n < len(t) and n < cols:
            if t[p + n] == " ": last = n
            n += 1
        if p + n < len(t) and last: n = last
        lines.append((p, p + n)); p += n
    y = 30
    for li, (a, b) in enumerate(lines[:3]):
        ly = y + li * 9
        o.text(0, ly, t[a:b])
        for m in re.finditer(r"\S+", t[a:b]):
            x, wd = m.start() * 6, m.group()
            if wd in bad: o.invert(max(x - 1, 0), ly - 1, len(wd) * 6 + 1, 9)
            if wd == sel: o.hline(x, ly + 8, len(wd) * 6 - 1)
    o.text(W - o.width("est"), 21, "est")
    o.text(0, 57, "REC:hear 2x:mine")
    return o


def screen_melody():
    """draw_melody() in ui.c.
    对应 ui.c 中的 draw_melody()。"""
    o = Oled()
    o.title("Melody 48")
    o.text(W - o.width("words 74"), 0, "words 74")
    y0, y1 = 11, 47
    mid = (y0 + y1) // 2
    for x in range(0, W, 8): o.pixel(x, mid)
    _, ref, usr = example_result()

    def my(v):
        y = mid - int(round(v)) * (y1 - y0) // 48
        return max(y0, min(y1, y))
    prev = None
    for k in range(64):
        x = k * 2
        if ref[k] is not None: o.pixel(x, my(ref[k]))
        if usr[k] is not None:
            y = my(usr[k])
            if prev is not None: o.vline(x, min(y, prev), abs(y - prev) + 1)
            o.hline(x, y, 2)
            prev = y
        else:
            prev = None
        if ref[k] is not None and usr[k] is not None and abs(round(ref[k]) - round(usr[k])) > 6:
            o.hline(x, y1 + 2, 2)
    o.text(0, 54, "Ending: should rise")
    return o


def screen_review():
    """draw_review() in ui.c.
    对应 ui.c 中的 draw_review()。"""
    o = Oled()
    o.title("Review: 4 due")
    rows = [("unit3.mp3", "1:12", 41, 0), ("unit3.mp3", "2:05", 58, 0),
            ("podcast", "0:44", 66, 1), ("unit1.mp3", "0:12", 83, 3)]
    for i, (n, t, s, b) in enumerate(rows):
        n = n.rsplit(".", 1)[0]                                  # extension removed / 去掉扩展名
        o.row(i, f"{n:<7.7} {t:>5.5} {s:>3} B{b}", i == 0)      # "%-7.7s %5.5s %3u B%u"
    return o


def screen_usb():
    """draw_usb() in ui.c: the computer has the card.
    对应 ui.c 中的 draw_usb()：存储卡由电脑使用。"""
    o = Oled()
    o.title("USB drive  *")
    o.center(14, "Copy files on the PC")
    o.text(16, 25, "Read  3.4 MB")
    o.text(16, 35, "Wrote 57.9 MB")
    o.center(46, "Eject on PC, unplug")
    o.center(56, "Hold MENU: stop USB")
    return o


def screen_settings():
    """Settings list with the new entries.
    包含新条目的设置列表。"""
    o = Oled()
    o.title("Settings")
    rows = [f"{lab:<13} {val}" for lab, val in            # "%-13s %s" as in ui.c / 与 ui.c 中相同
            [("Beep", "off"), ("Melody check", "on"), ("Gap mode", "on"), ("Gap length %", "120"), ("Subtitles", "on")]]
    for i, r in enumerate(rows):
        o.row(i, r, i == 2)
    return o


# =============================================================== diagrams ==
class Svg:
    def __init__(self, w, h):
        self.w, self.h = w, h
        self.items = []

    def add(self, s):
        self.items.append(s)

    def rect(self, x, y, w, h, fill=BG, stroke=LINE, rx=8, sw=1.5, extra=""):
        self.add(f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="{rx}" fill="{fill}" '
                 f'stroke="{stroke}" stroke-width="{sw}" {extra}/>')

    def text(self, x, y, s, size=14, fill=INK, anchor="start", weight="normal", italic=False):
        st = ' font-style="italic"' if italic else ""
        self.add(f'<text x="{x}" y="{y}" font-size="{size}" fill="{fill}" text-anchor="{anchor}" '
                 f'font-weight="{weight}"{st} style="{FONT}">{esc(s)}</text>')

    def lines(self, x, y, rows, size=13, fill=INK, anchor="start", gap=None):
        gap = gap or size + 4
        for i, r in enumerate(rows):
            self.text(x, y + i * gap, r, size, fill, anchor)

    def line(self, x1, y1, x2, y2, stroke=INK, sw=1.5, dash=None, arrow=False):
        d = f' stroke-dasharray="{dash}"' if dash else ""
        a = ' marker-end="url(#arrow)"' if arrow else ""
        self.add(f'<line x1="{x1}" y1="{y1}" x2="{x2}" y2="{y2}" stroke="{stroke}" stroke-width="{sw}"{d}{a}/>')

    def path(self, d, stroke=INK, sw=2, fill="none", dash=None, arrow=False):
        da = f' stroke-dasharray="{dash}"' if dash else ""
        a = ' marker-end="url(#arrow)"' if arrow else ""
        self.add(f'<path d="{d}" stroke="{stroke}" stroke-width="{sw}" fill="{fill}"{da}{a} '
                 f'stroke-linecap="round" stroke-linejoin="round"/>')

    def box(self, x, y, w, h, title, rows=(), fill=BG, stroke=LINE, tcol=INK):
        self.rect(x, y, w, h, fill, stroke)
        self.text(x + w / 2, y + 22, title, 14, tcol, "middle", "600")
        self.lines(x + w / 2, y + 42, rows, 12, MUTED, "middle", 16)

    def save(self, name):
        head = (f'<svg xmlns="http://www.w3.org/2000/svg" width="{self.w}" height="{self.h}" '
                f'viewBox="0 0 {self.w} {self.h}">\n'
                '<defs><marker id="arrow" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="7" '
                f'markerHeight="7" orient="auto-start-reverse"><path d="M0,0 L10,5 L0,10 z" fill="{INK}"/></marker></defs>\n'
                f'<rect width="{self.w}" height="{self.h}" fill="{BG}"/>\n')
        write(name, head + "\n".join(self.items) + "\n</svg>\n")


def diagram_gap_mode():
    """Listen - pause - repeat, on a time axis.
    聆听 - 暂停 - 跟读，画在时间轴上。"""
    s = Svg(860, 300)
    s.text(20, 32, "Gap mode: the player stops after every phrase so you can repeat it", 18, INK, weight="600")
    s.text(20, 56, "pause = phrase length × Gap length % + 0.5 s  (default 120 %, limited to 1…20 s)", 13, MUTED)
    y, x = 110, 30
    seq = [("phrase 1", 2.0, "p"), ("you repeat", 2.9, "g"), ("phrase 2", 1.4, "p"),
           ("you", 2.2, "g"), ("phrase 3", 2.6, "p"), ("you repeat", 3.6, "g")]
    k = 50                                              # px per second / 每秒的像素数
    for label, sec, kind in seq:
        w = sec * k
        if kind == "p":
            s.rect(x, y, w, 46, "#ddeafe", ACCENT, 6)
            s.text(x + w / 2, y + 28, label, 13, ACCENT, "middle", "600")
        else:
            s.rect(x, y, w, 46, "#eef8f0", OK, 6, 1.5, 'stroke-dasharray="5 4"')
            s.text(x + w / 2, y + 28, label, 13, OK, "middle", "600")
        x += w
    s.line(30, 176, x + 10, 176, MUTED, 1.2, arrow=True)
    s.text(x + 14, 180, "time", 12, MUTED)
    s.text(30, 200, "audio plays", 12, ACCENT)
    s.text(30 + 2.0 * k, 200, "player paused, countdown on the display, short vibration", 12, OK)
    s.lines(30, 236, ["Where does a phrase end?  With subtitles: at the end time of the line (exact).",
                      "Without subtitles: when the pause detector reports 300 ms of quiet after speech (practice/vad.c).",
                      "PLAY = skip the rest of the pause · PREV/NEXT = jump and play · knob triple click = gap mode on/off"],
            13, INK, gap=20)
    s.save("gap_mode.svg")


def diagram_phrase_choice():
    """Which phrase does PRACTICE take? (practice_start in app/practice.c)
    PRACTICE 会选取哪个短语？（app/practice.c 中的 practice_start）"""
    s = Svg(860, 330)
    s.text(20, 32, "Which phrase is practised when you press PRACTICE?", 18, INK, weight="600")
    qs = [("A-B range set?", "yes → practise A…B (max. 12 s)", "title “A-B”"),
          ("Subtitle line now (or < 3 s ago)?", "yes → that line, 120 ms before … 200 ms after", "title “Line”"),
          ("Otherwise", "the phrase found by the pause detector", "title “Practice”")]
    y = 60
    for i, (q, a, t) in enumerate(qs):
        s.rect(20, y, 300, 56, "#f6f7f9", LINE)
        s.text(170, y + 34, q, 14, INK, "middle", "600")
        s.line(320, y + 28, 400, y + 28, INK, 1.5, arrow=True)
        s.rect(402, y, 330, 56, "#ddeafe" if i < 2 else "#eef8f0", ACCENT if i < 2 else OK)
        s.text(567, y + 25, a, 13, INK, "middle")
        s.text(567, y + 44, t, 12, MUTED, "middle")
        if i < 2:
            s.line(170, y + 56, 170, y + 82, INK, 1.5, arrow=True)
            s.text(178, y + 74, "no", 12, MUTED)
        y += 84
    s.rect(750, 60, 96, 224, "#fff8e6", WARN)
    s.lines(798, 90, ["From the", "Review list", "the stored", "range is", "used directly", "(title", "“Review”)."], 12, INK, "middle", 18)
    s.text(20, 318, "NEXT / PREV in practice follow subtitle lines when the file has them, otherwise detected phrases.", 13, MUTED)
    s.save("phrase_choice.svg")


def diagram_intonation():
    """From voice to melody score.
    从语音到旋律得分。"""
    s = Svg(900, 480)
    s.text(20, 32, "Intonation (melody) check — practice/intonation.c", 18, INK, weight="600")
    steps = [("1  Pitch", ["YIN per 25 ms frame", "70…400 Hz, 0 = unvoiced", "stored as 1 byte"]),
             ("2  Own scale", ["semitones relative to", "the speaker's median", "(men ≈ women)"]),
             ("3  Align", ["follow the DTW path", "from the word check", "(speed does not matter)"]),
             ("4  Compare", ["mean distance in", "semitones: ≤1 → 100", "≥5 → 0"]),
             ("5  Ending", ["slope of the last 35 %", "rise / fall if ≥ 1.5 st", "wrong ending: −25"])]
    x = 20
    for i, (t, rows) in enumerate(steps):
        s.box(x, 54, 160, 96, t, rows, "#f6f7f9")
        if i < 4:
            s.line(x + 160, 102, x + 178, 102, INK, 1.5, arrow=True)
        x += 176
    # example plot
    # 示例曲线图
    px, py, pw, ph = 60, 190, 780, 200
    s.rect(px, py, pw, ph, BG, LINE, 6)
    mid = py + ph / 2
    s.line(px, mid, px + pw, mid, LINE, 1, "4 4")
    s.text(px + 6, mid - 6, "speaker's usual pitch (0 st)", 11, MUTED)
    _, ref, usr = example_result()

    def pts(vals):
        segs, cur = [], []
        for k, v in enumerate(vals):
            if v is None:
                if cur: segs.append(cur); cur = []
                continue
            cur.append((px + 10 + k * (pw - 20) / 63, mid - v * (ph / 2 - 10) / 24))
        if cur: segs.append(cur)
        return " ".join("M" + " L".join(f"{x:.1f},{y:.1f}" for x, y in c) for c in segs)
    s.path(pts(ref), MUTED, 3, dash="2 6")
    s.path(pts(usr), ACCENT, 3)
    s.rect(px + pw * .72, py + 4, pw * .28 - 6, ph - 8, "none", WARN, 4, 1.2, 'stroke-dasharray="6 4"')
    s.text(px + pw * .86, py + ph - 30, "ending (last 35 %)", 12, WARN, "middle", "600")
    s.text(px + pw * .72 - 8, py + 24, "original rises ↗", 12, MUTED, "end")
    s.text(px + pw * .72 - 8, py + ph - 12, "you fall ↘", 12, ACCENT, "end")
    s.text(px, py + ph + 24, "· · ·  original (reference)        ——  your voice", 13, INK)
    s.text(px, py + ph + 46, "Result: melody 48, “Ending: should rise” — a question was spoken like a statement. "
           "Shown on the device (MENU) and the phone.", 13, MUTED)
    s.save("intonation.svg")


def diagram_review():
    """Leitner boxes.
    莱特纳盒。"""
    s = Svg(900, 360)
    s.text(20, 32, "Review list — spaced repetition with Leitner boxes (practice/review.c)", 18, INK, weight="600")
    s.text(20, 56, "Every practised phrase is in the history (stats.csv). Its box = how many times in a row you passed it.", 13, MUTED)
    days = [0, 1, 2, 4, 8, 16, 32, 64]
    x = 20
    for b, d in enumerate(days):
        fill = "#fde7e9" if b == 0 else "#eef8f0" if b >= 4 else "#f6f7f9"
        s.rect(x, 90, 96, 84, fill, LINE)
        s.text(x + 48, 116, f"Box {b}", 14, INK, "middle", "600")
        s.text(x + 48, 140, "today" if d == 0 else f"after {d} day" + ("s" if d > 1 else ""), 12, MUTED, "middle")
        if b < 7:
            s.line(x + 96, 132, x + 108, 132, OK, 2, arrow=True)
        x += 108
    s.text(470, 200, "passed (score ≥ Pass score): one box to the right → seen less often", 13, OK, "middle")
    s.path("M 806 178 C 760 280, 140 280, 68 180", BAD, 2, dash="6 5", arrow=True)
    s.text(436, 272, "failed: back to Box 0 → due again today", 13, BAD, "middle")
    s.lines(20, 318, ["Due list order: lowest box first, then lowest score, then oldest.  MENU > Review (due today), or",
                      "the phone button “Review due” starts the most urgent phrase at once (exact start and length are stored)."], 13, INK, gap=20)
    s.save("review_leitner.svg")


def diagram_subtitle_index():
    """How a subtitle file is indexed in 5 KB of RAM.
    如何在 5 KB RAM 中为字幕文件建立索引。"""
    s = Svg(900, 330)
    s.text(20, 32, "Subtitles in 5 KB of RAM — audio/subtitle.c", 18, INK, weight="600")
    s.box(20, 60, 230, 150, "unit3.srt / .vtt / .lrc", ["next to unit3.mp3", "any size", "read 256 bytes per", "main-loop pass"], "#f6f7f9")
    s.line(250, 135, 300, 135, INK, 1.5, arrow=True)
    s.box(302, 60, 250, 150, "Cue index (RAM)", ["max. 512 cues × 8 bytes:", "start (24 bit, 10 ms units)", "text offset (24 bit)", "duration (16 bit, 10 ms)"], "#ddeafe", ACCENT)
    s.line(552, 135, 602, 135, INK, 1.5, arrow=True)
    s.box(604, 60, 276, 150, "Display", ["binary search: which cue", "contains the position?", "→ read that one line from", "the file, fold to ASCII"], "#eef8f0", OK)
    s.lines(20, 248, ["The text itself stays on the card: only where each line starts is kept. Playback starts at once;",
                      "the index grows in the background (a 1-hour .srt is indexed in about a second).",
                      "LRC: several [mm:ss.xx] tags per line and [offset:] are handled; HTML/ASS tags are removed;",
                      "é → e, ’ → ' so the 5×7 font can show it."], 13, INK, gap=20)
    s.save("subtitle_index.svg")


def diagram_phone_result():
    """Mock-up of the results card in tools/ble_remote/index.html.
    tools/ble_remote/index.html 中结果卡片的示意图。"""
    s = Svg(460, 560)
    s.rect(10, 10, 440, 540, "#f6f7f9", LINE, 22)
    s.rect(30, 40, 400, 490, BG, LINE, 12)
    s.text(48, 70, "Last practice result", 14, MUTED, weight="600")
    for i, (lab, val, col) in enumerate([("Words", "74", WARN), ("Melody", "48", BAD), ("Your speed", "0.92×", INK)]):
        s.text(48 + i * 125, 98, lab, 12, MUTED)
        s.text(48 + i * 125, 126, val, 26, col, weight="700")
    s.text(48, 150, "Phrase at 1:12, 2.6 s long", 12, MUTED)
    tl, ref, usr = example_result()
    cw = 364 / 64
    cols = [OK, BAD, WARN, PURPLE, LINE]
    for b, k in enumerate(tl):
        s.add(f'<rect x="{48 + b * cw:.1f}" y="164" width="{cw + .3:.1f}" height="16" fill="{cols[k]}"/>')
    top, bot = 194, 330
    mid = (top + bot) / 2
    s.line(48, mid, 412, mid, LINE, 1, "2 4")

    def pts(vals):
        segs, cur = [], []
        for k in range(0, 64, 2):
            v = vals[k]
            if v is None:
                if cur: segs.append(cur); cur = []
                continue
            cur.append((48 + (k / 2 + .5) * 364 / 32, max(top, min(bot, mid - v / 24 * (bot - top) / 2))))
        if cur: segs.append(cur)
        return " ".join("M" + " L".join(f"{x:.1f},{y:.1f}" for x, y in c) for c in segs)
    s.path(pts(ref), MUTED, 2.5, dash="2 4")
    s.path(pts(usr), ACCENT, 2.5)
    lx = 48
    for lab, col in [("right", OK), ("wrong", BAD), ("missing", WARN), ("extra", PURPLE), ("pause", LINE)]:
        s.add(f'<rect x="{lx}" y="343" width="11" height="10" rx="2" fill="{col}"/>')
        s.text(lx + 15, 352, lab, 11, MUTED)
        lx += 22 + len(lab) * 6.5
    s.text(lx + 4, 352, "· · · original  — you", 11, MUTED)
    s.text(48, 384, "✘ The original rises at the end (question or", 13, INK)
    s.text(48, 402, "   statement?) - yours falls.", 13, INK)
    s.lines(64, 432, ["1.  0.9–1.3 s: wrong (strong)", "2.  1.8–2.0 s: missing (light)"], 13, INK, gap=20)
    for i, b in enumerate(["Gap mode", "Review due", "Words / melody"]):
        s.rect(48 + i * 124, 478, 116, 36, "#f6f7f9", LINE, 8)
        s.text(106 + i * 124, 501, b, 12, INK, "middle")
    s.save("phone_result.svg")


# ================================================================ USB drive ==
# Pictures for docs/usb_drive.md. Names of functions, files and pins are the
# real ones in the firmware; if you rename something there, rename it here.
# 用于 docs/usb_drive.md 的图片。函数、文件和引脚的名称与固件中的真实名称
# 一致；如果你在固件中改了名，这里也要改。
BLUE_BG = "#ddeafe"
GREEN_BG = "#eef8f0"
GREY_BG = "#f6f7f9"
YELLOW_BG = "#fff8e6"
RED_BG = "#ffebe9"


def diagram_usb_system():
    """Where each part of the USB drive runs (docs/usb_drive.md section 3).
    U盘功能的各部分分别在哪里运行（docs/usb_drive.md 第 3 节）。"""
    s = Svg(960, 450)
    s.text(20, 32, "USB drive: who does what", 18, INK, weight="600")
    s.text(20, 54, "The interrupt only moves 64-byte packets; the SD card is used only by the main loop.", 13, MUTED)
    # computer
    # 电脑
    s.box(20, 90, 160, 190, "Computer (host)", ["Windows / macOS /", "Linux / Android", "", "built-in USB", "mass storage driver", "(no install)"],
          GREY_BG, LINE)
    # STM32 frame
    # STM32 外框
    s.rect(270, 70, 480, 340, "#fbfcfd", MUTED, 10, 1.2, 'stroke-dasharray="6 4"')
    s.text(284, 92, "STM32F429 (PCB) / STM32F407 (Discovery)", 13, MUTED, weight="600")
    s.box(290, 105, 200, 62, "VBUS sense (GPIO)", ["PA8 (PCB) / PA9 (Discovery)", "debounced 50 ms"], YELLOW_BG, WARN)
    s.box(290, 185, 200, 78, "OTG_FS core + PHY", ["PA11 = D-, PA12 = D+", "1.25 KB FIFO RAM", "48 MHz from PLLQ"], BLUE_BG, ACCENT)
    s.box(530, 105, 200, 158, "OTG_FS_IRQHandler", ["usb_otg.c, priority 6", "", "EP0: usb_std_setup()", "descriptors, address,", "configuration", "", "EP1: 64-byte packets", "<-> 2 KB buffer"],
          BLUE_BG, ACCENT)
    s.box(290, 285, 440, 110, "Main loop: usb_process()  (app.c)", [
        "usb_poll(): switch the core on / off with VBUS (usb_otg.c)",
        "msc_poll(): up to 8 steps per pass (usb_msc.c)",
        "CBW -> SCSI command -> sd_read / sd_write 4 sectors -> CSW",
        "usb_enter() / usb_leave(): hand the card over and back"], GREEN_BG, OK)
    # right side
    # 右侧
    s.box(790, 105, 150, 110, "FatFs + player", ["unmounted while", "the computer", "has the card"], GREY_BG, LINE)
    s.box(790, 285, 150, 110, "microSD card", ["SPI1, sdcard.c", "512-byte sectors"], YELLOW_BG, WARN)
    # cable
    # 线缆
    s.line(180, 136, 288, 136, WARN, 2, arrow=True)
    s.text(234, 128, "VBUS 5 V", 12, WARN, "middle", "600")
    s.line(180, 214, 288, 214, ACCENT, 2, arrow=True)
    s.line(288, 234, 180, 234, ACCENT, 2, arrow=True)
    s.text(234, 206, "D+ / D-", 12, ACCENT, "middle", "600")
    s.text(234, 252, "12 Mbit/s", 11, MUTED, "middle")
    # inside
    # 内部
    s.line(490, 214, 528, 214, ACCENT, 1.8, arrow=True)
    s.line(630, 263, 630, 283, INK, 1.8, arrow=True)
    s.line(390, 167, 390, 183, MUTED, 1.2)
    s.line(730, 340, 788, 340, OK, 2, arrow=True)
    s.line(865, 215, 865, 283, MUTED, 1.5, dash="5 4")
    s.text(872, 255, "only when", 11, MUTED)
    s.text(872, 269, "not in USB mode", 11, MUTED)
    s.text(20, 436, "Why: an SD write can take milliseconds, but the USB core must answer the computer within microseconds.", 13, INK)
    s.save("usb_system.svg")


def diagram_usb_connect():
    """Connect / disconnect states in usb_poll() (docs/usb_drive.md section 5).
    usb_poll() 中的连接 / 断开状态（docs/usb_drive.md 第 5 节）。"""
    s = Svg(940, 400)
    s.text(20, 32, "USB connection: from cable to drive and back", 18, INK, weight="600")
    s.text(20, 54, "usb_poll() in usb_otg.c, called on every main loop pass; nothing here blocks the player", 13, MUTED)
    boxes = [("PH_OFF", ["core + clock off", "D+ pull-up off", "computer sees nothing"], GREY_BG, LINE),
             ("PH_MODE_WAIT", ["core_start(): reset,", "force device mode,", "wait 30 ms (>= 25)"], YELLOW_BG, WARN),
             ("PH_ON", ["core_init(): FIFOs,", "interrupts, pull-up on", "computer enumerates"], BLUE_BG, ACCENT),
             ("Configured", ["SET_CONFIGURATION 1", "app: usb_enter()", "card -> computer"], GREEN_BG, OK)]
    x0, w, gap = 20, 180, 60
    for i, (t, rows, f, c) in enumerate(boxes):
        x = x0 + i * (w + gap)
        s.box(x, 90, w, 92, t, rows, f, c, c if c != LINE else INK)
        if i < 3:
            s.line(x + w + 2, 136, x + w + gap - 4, 136, INK, 1.8, arrow=True)
            s.add(f'<circle cx="{x + w + gap / 2}" cy="118" r="11" fill="{INK}"/>')
            s.text(x + w + gap / 2, 122.5, str(i + 1), 12, BG, "middle", "700")
    # way back
    # 返回路径
    last_mid = x0 + 3 * (w + gap) + w / 2
    s.path(f"M{last_mid},182 L{last_mid},228 L{x0 + w / 2},228 L{x0 + w / 2},186", BAD, 2, dash="6 4", arrow=True)
    s.add(f'<circle cx="{(last_mid + x0 + w / 2) / 2}" cy="228" r="11" fill="{BAD}"/>')
    s.text((last_mid + x0 + w / 2) / 2, 232.5, "4", 12, BG, "middle", "700")
    s.lines(20, 272, [
        "1  VBUS high for 50 ms, and usb_drive = 1, and not held off  ->  core_start()",
        "2  30 ms later (RM0090: wait at least 25 ms after FDMOD)  ->  core_init(), D+ pull-up on",
        "3  the computer resets the bus, reads the descriptors, sets the address and configuration 1",
        "4  core_stop(), pull-up off, the drive vanishes: VBUS low for 50 ms, usb_drive = 0, MENU hold,",
        "    eject (both hold USB off until the cable is unplugged), or power off (usb_shutdown())"], 13, INK, gap=22)
    s.save("usb_connect.svg")


def diagram_usb_bot():
    """One READ(10) over Bulk-Only Transport (docs/usb_drive.md section 7).
    通过 Bulk-Only Transport 进行的一次 READ(10)（docs/usb_drive.md 第 7 节）。"""
    s = Svg(900, 520)
    s.text(20, 32, "One SCSI command over Bulk-Only Transport: READ(10) of 8 sectors", 18, INK, weight="600")
    s.text(20, 54, "Every command has the same three phases: command (CBW), data, status (CSW).", 13, MUTED)
    hx, dx = 170, 600
    s.box(hx - 80, 70, 160, 40, "Computer", [], GREY_BG, LINE)
    s.box(dx - 80, 70, 160, 40, "Audio Buddy", [], GREEN_BG, OK)
    s.line(hx, 110, hx, 470, MUTED, 1.2, dash="4 4")
    s.line(dx, 110, dx, 470, MUTED, 1.2, dash="4 4")

    def msg(y, right, label, sub, col):
        if right:
            s.line(hx + 2, y, dx - 4, y, col, 2.2, arrow=True)
        else:
            s.line(dx - 2, y, hx + 4, y, col, 2.2, arrow=True)
        s.text((hx + dx) / 2, y - 8, label, 13, col, "middle", "600")
        s.text((hx + dx) / 2, y + 17, sub, 11, MUTED, "middle")

    def note(y, rows, fill=YELLOW_BG, col=WARN):
        s.rect(dx + 14, y - 16, 250, 18 * len(rows) + 12, fill, col, 6)
        s.lines(dx + 24, y, rows, 12, INK, gap=18)

    s.rect(20, 128, 60, 34, BLUE_BG, ACCENT, 6)
    s.text(50, 150, "command", 11, ACCENT, "middle", "600")
    msg(150, True, "CBW, 31 bytes, EP1 OUT", "\"USBC\", tag 7, 4096 bytes IN, READ(10) LBA 2048, 8 blocks", ACCENT)
    note(150, ["check size + signature,", "H = 4096 in, D = 4096 in"])
    s.rect(20, 210, 60, 150, GREEN_BG, OK, 6)
    s.text(50, 290, "data", 11, OK, "middle", "600")
    note(205, ["sd_read(2048, 4 sectors)", "into the 2 KB buffer"])
    msg(250, False, "data, 2048 bytes, EP1 IN", "32 packets of 64 bytes, refilled by the interrupt", OK)
    note(290, ["sd_read(2052, 4 sectors)"])
    msg(330, False, "data, 2048 bytes, EP1 IN", "32 packets of 64 bytes", OK)
    s.rect(20, 380, 60, 34, BLUE_BG, ACCENT, 6)
    s.text(50, 402, "status", 11, ACCENT, "middle", "600")
    msg(400, False, "CSW, 13 bytes, EP1 IN", "\"USBS\", tag 7, residue 0, status 0 = passed", ACCENT)
    s.lines(20, 488, ["Errors: status 1 = failed -> the computer sends REQUEST SENSE and gets key / ASC / ASCQ (e.g. 03/11/00 read error).",
                      "Length mismatch (BOT 6.7): host wants more -> data, STALL, residue in the CSW; host wants less or other direction -> status 2, reset."],
            12, INK, gap=18)
    s.save("usb_bot_sequence.svg")


def diagram_usb_handover():
    """Card ownership between player and computer (docs/usb_drive.md section 9).
    存储卡在播放器和电脑之间的归属（docs/usb_drive.md 第 9 节）。"""
    s = Svg(940, 470)
    s.text(20, 32, "One owner for the SD card: the player or the computer, never both", 18, INK, weight="600")
    s.text(20, 54, "app.c: usb_enter() / usb_leave(). Two file systems writing the same FAT would corrupt it.", 13, MUTED)
    s.box(20, 100, 210, 220, "Player mode", ["FatFs owns the card", "play, record, practise", "", "drive answers", "\"no medium\" (02/3A/00)", "if a computer asks"],
          BLUE_BG, ACCENT, ACCENT)
    s.box(710, 100, 210, 220, "USB mode", ["the computer owns the card", "screen \"USB drive\"", "", "volume, speed, timers,", "charging still work", "", "play / record / open file", "-> \"USB drive: eject first\""],
          GREEN_BG, OK, OK)
    # enter
    # 进入
    s.line(232, 118, 706, 118, OK, 2.2, arrow=True)
    s.text(470, 110, "usb_enter(): the computer configured the device", 13, OK, "middle", "600")
    s.lines(260, 142, ["1  stop playback / practice / recording",
                       "2  save position and settings, unmount FatFs (release_card)",
                       "3  msc_set_medium(1): computer gets 06/28/00 once, then the card",
                       "4  short vibration, USB screen"], 12, INK, gap=17)
    # leave
    # 离开
    s.line(706, 238, 232, 238, ACCENT, 2.2, arrow=True)
    s.text(470, 230, "usb_leave(why)", 13, ACCENT, "middle", "600")
    s.lines(260, 262, ["1  msc_set_medium(0): computer gets 02/3A/00 from now on",
                       "2  mount FatFs, open the start folder",
                       "3  reopen the last file at its position, paused",
                       "4  toast with the reason"], 12, INK, gap=17)
    s.text(20, 360, "Reasons for usb_leave():", 14, INK, weight="600")
    rows = [("Ejected", "eject on the computer (START STOP UNIT), after its CSW was sent", True),
            ("USB unplugged", "VBUS gone for 50 ms", False),
            ("USB drive off", "setting usb_drive = 0", False),
            ("USB stopped", "configuration lost for 3 s (the computer gave up)", False),
            ("MENU hold", "long press on the device", True)]
    for i, (k, v, hold) in enumerate(rows):
        y = 384 + i * 17
        s.text(36, y, k, 12, ACCENT, weight="600")
        s.text(150, y, v + ("   [USB stays off until the cable is unplugged]" if hold else ""), 12, INK)
    s.save("usb_handover.svg")


def diagram_usb_wiring():
    """USB wiring on the PCB and on the Discovery board (docs/usb_drive.md section 10).
    PCB 和 Discovery 板上的 USB 接线（docs/usb_drive.md 第 10 节）。"""
    s = Svg(1000, 500)
    s.text(20, 32, "USB wiring: PCB (left) and STM32F407G-DISC1 prototype (right)", 18, INK, weight="600")
    s.text(20, 54, "Sources: netlist.csv, GCT USB4105 drawing, USBLC6-2 datasheet, MB997 E01 schematic sheet 6, STMPS2141 datasheet", 12, MUTED)
    # ---------- PCB
    s.rect(10, 68, 480, 412, "#fbfcfd", LINE, 10)
    s.text(24, 90, "PCB", 14, INK, weight="600")
    s.box(30, 104, 110, 250, "J5 USB-C", [], GREY_BG, LINE)
    s.box(190, 104, 120, 96, "U9 USBLC6-2", ["at J5, before vias"], YELLOW_BG, WARN)
    s.box(370, 104, 100, 250, "STM32", [], BLUE_BG, ACCENT, ACCENT)
    for y, l, pin, col in ((146, "A6/B6 D+", "PA12", ACCENT), (180, "A7/B7 D-", "PA11", ACCENT)):
        s.text(38, y + 4, l, 12, col, weight="600")
        s.line(140, y, 190, y, col, 2)
        s.line(310, y, 370, y, col, 2)
        s.text(378, y + 4, pin, 12, col, weight="600")
    s.text(250, 146 + 18, "1 -> 6", 11, MUTED, "middle")
    s.text(250, 180 + 16, "3 -> 4", 11, MUTED, "middle")
    s.text(38, 254, "A4/B4/A9/B9", 11, WARN, weight="600")
    s.text(38, 268, "VBUS", 12, WARN, weight="600")
    s.line(140, 262, 180, 262, WARN, 2)
    s.rect(180, 249, 80, 26, YELLOW_BG, WARN, 4)
    s.text(220, 267, "R35 33k", 12, INK, "middle")
    s.line(260, 262, 370, 262, WARN, 2)
    s.add(f'<circle cx="300" cy="262" r="4" fill="{WARN}"/>')
    s.text(378, 266, "PA8", 12, WARN, weight="600")
    s.line(300, 262, 300, 296, WARN, 2)
    s.rect(260, 296, 80, 26, YELLOW_BG, WARN, 4)
    s.text(300, 314, "R36 82k", 12, INK, "middle")
    s.line(300, 322, 300, 340, INK, 2)
    s.text(300, 352, "GND", 11, MUTED, "middle")
    s.text(38, 316, "A5/B5 CC", 12, MUTED, weight="600")
    s.text(38, 332, "R6/R7 5.1k", 11, MUTED)
    s.text(38, 346, "to GND", 11, MUTED)
    s.lines(30, 384, ["D+ / D-: net class USB, side by side, one layer, over GND",
                      "PA8 = VBUS x 82/115: 3.6 V at 5 V, 3.1 V at 4.4 V",
                      "(tested input-high level 2.31 V; PA8 is 5 V tolerant)",
                      "VBUS also feeds the charger (MCP73831) and D3 TVS"], 12, INK, gap=18)
    # ---------- Discovery
    s.rect(510, 68, 480, 412, "#fbfcfd", LINE, 10)
    s.text(524, 90, "STM32F407G-DISC1 (MB997)", 14, INK, weight="600")
    s.box(530, 104, 110, 250, "CN5 micro-USB", [], GREY_BG, LINE)
    s.box(690, 104, 120, 96, "U8 EMIF02", ["+ R58 / R60 22 R"], YELLOW_BG, WARN)
    s.box(870, 104, 100, 250, "STM32", [], BLUE_BG, ACCENT, ACCENT)
    for y, l, pin in ((146, "D+", "PA12"), (180, "D-", "PA11")):
        s.text(538, y + 4, l, 12, ACCENT, weight="600")
        s.line(640, y, 690, y, ACCENT, 2)
        s.line(810, y, 870, y, ACCENT, 2)
        s.text(878, y + 4, pin, 12, ACCENT, weight="600")
    s.text(538, 236, "VBUS", 12, WARN, weight="600")
    s.line(640, 232, 870, 232, WARN, 2)
    s.text(755, 225, "VBUS_FS (green LD7)", 11, WARN, "middle")
    s.text(878, 236, "PA9", 12, WARN, weight="600")
    s.box(690, 270, 120, 70, "U6 STMPS2141", ["EN active low"], RED_BG, BAD, BAD)
    s.line(870, 300, 812, 300, BAD, 2, arrow=True)
    s.text(878, 304, "PC0 = 1", 12, BAD, weight="600")
    s.line(690, 305, 642, 305, BAD, 2, dash="5 4", arrow=True)
    s.text(666, 330, "OFF", 11, BAD, "middle", "600")
    s.text(538, 309, "5 V out", 11, MUTED)
    s.lines(530, 384, ["board_init() drives PC0 high: the board's 5 V switch stays off,",
                       "so it never feeds 5 V into the computer's port and PA9",
                       "really shows the cable. PA9 uses the internal pull-down.",
                       "Use CN5, not the ST-LINK socket. PA10 (ID), PD5 not used."], 12, INK, gap=18)
    s.save("usb_wiring.svg")


# ================================================================= output ==
def write(name, text):
    os.makedirs(OUT, exist_ok=True)
    with open(os.path.join(OUT, name), "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    print("  docs/images/" + name)


# ====================================================== USB keyboard / mouse ==
# Pictures for docs/usb_keyboard.md. Function, file, pin and register names
# are the real ones in the firmware and hardware files.
# 用于 docs/usb_keyboard.md 的图片。函数、文件、引脚和寄存器的名称与固件
# 及硬件文件中的真实名称一致。
def diagram_usbkb_system():
    """Who does what for a USB keyboard / mouse (docs/usb_keyboard.md section 4).
    USB 键盘 / 鼠标功能中各部分分别负责什么（docs/usb_keyboard.md 第 4 节）。"""
    s = Svg(980, 470)
    s.text(20, 32, "USB keyboard and mouse: who does what", 18, INK, weight="600")
    s.text(20, 54, "Audio Buddy is the USB host here: it powers the keyboard and asks it for key presses. All polled from the main loop.", 13, MUTED)
    s.box(20, 90, 150, 70, "USB keyboard", ["low speed 1.5 Mbit/s", "boot protocol"], GREY_BG, LINE)
    s.box(20, 175, 150, 70, "USB mouse", ["buttons, wheel", "report descriptor"], GREY_BG, LINE)
    s.box(20, 260, 150, 70, "2.4 GHz receiver", ["keyboard + mouse", "in one plug"], GREY_BG, LINE)
    s.box(200, 150, 110, 120, "OTG adapter", ["USB-C plug:", "Rd 5.1k on CC", "", "micro-USB plug:", "ID to GND"], YELLOW_BG, WARN)
    for y in (125, 210, 295):
        s.line(170, y, 198, 210 if y != 210 else 210, MUTED, 1.4)
    s.rect(340, 70, 620, 375, "#fbfcfd", MUTED, 10, 1.2, 'stroke-dasharray="6 4"')
    s.text(354, 92, "Audio Buddy", 13, MUTED, weight="600")
    s.box(360, 105, 240, 92, "USB-C port (PCB)", ["U10 TUSB320: Rd or Rp on CC,", "ID pin low = keyboard side", "U11 boost + U12 0.5 A switch: 5 V"], YELLOW_BG, WARN)
    s.box(360, 215, 240, 70, "OTG_FS core (host mode)", ["PA11 D-, PA12 D+", "6 MHz PHY clock for low speed"], BLUE_BG, ACCENT)
    s.box(630, 105, 310, 92, "usb_port.c: role + 5 V", ["DEVICE (USB drive) / HOST / FAULT", "charger off, boost on, switch on", "over-current -> everything off"], GREEN_BG, OK)
    s.box(630, 215, 310, 70, "usb_host.c: port + channels", ["reset 60 ms, speed, control and", "interrupt IN transfers (polled)"], BLUE_BG, ACCENT)
    s.box(630, 300, 310, 62, "usb_hid.c: enumeration + reports", ["descriptors -> keyboard / mouse", "report bytes -> key / button / wheel events"], BLUE_BG, ACCENT)
    s.box(360, 300, 240, 130, "app.c: poll_usb_input()", ["every 2 ms:", "keys -> PLAY / PREV / NEXT /", "PRACTICE / MENU / BT / knob", "same click rules as buttons", "(double click = stop)", "wheel = the knob"], GREEN_BG, OK)
    s.box(630, 378, 310, 52, "Discovery board", ["CN5 micro-USB: ID = PA10, 5 V = PC0, fault = PD5"], GREY_BG, LINE)
    s.line(310, 210, 358, 210, WARN, 2, arrow=True)
    s.text(334, 202, "5 V", 11, WARN, "middle", "600")
    s.line(358, 240, 312, 240, ACCENT, 2, arrow=True)
    s.text(334, 256, "D+/D-", 11, ACCENT, "middle", "600")
    s.line(600, 150, 628, 150, OK, 1.8, arrow=True)
    s.line(600, 250, 628, 250, ACCENT, 1.8, arrow=True)
    s.line(785, 285, 785, 298, INK, 1.8, arrow=True)
    s.line(628, 335, 602, 335, INK, 1.8, arrow=True)
    s.text(20, 458, "Bluetooth keyboards cannot be used: the FSC-BT1036C can only BE a keyboard (for a phone), not connect to one.", 13, INK)
    s.save("usbkb_system.svg")


def diagram_usbkb_roles():
    """Port roles and the 5 V sequence (docs/usb_keyboard.md section 3).
    端口角色和 5 V 上电时序（docs/usb_keyboard.md 第 3 节）。"""
    s = Svg(980, 520)
    s.text(20, 32, "Port role and 5 V: drv/usb_port.c", 18, INK, weight="600")
    s.text(20, 54, "usb_port_poll() on every main loop pass decides who owns the USB port", 13, MUTED)
    s.box(40, 90, 250, 110, "USBP_DEVICE", ["USB drive as before", "(usb_enable / usb_poll)", "no 5 V out, charger on", "also: nothing plugged in"], GREEN_BG, OK, OK)
    s.box(440, 90, 250, 110, "USBP_HOST", ["5 V on (unless VBUS was", "already there), usbh_port_poll,", "hid_attach / hid_poll"], BLUE_BG, ACCENT, ACCENT)
    s.box(780, 90, 170, 110, "USBP_FAULT", ["5 V off", "until the adapter", "is unplugged"], RED_BG, BAD, BAD)
    s.line(292, 125, 436, 125, INK, 1.8, arrow=True)
    s.text(364, 112, "host cable 50 ms", 12, INK, "middle")
    s.text(364, 142, "+ setting 'USB keyboard'", 11, MUTED, "middle")
    s.line(436, 175, 292, 175, INK, 1.8, arrow=True)
    s.text(364, 192, "unplugged / setting off", 12, INK, "middle")
    s.line(692, 145, 776, 145, BAD, 1.8, arrow=True)
    s.text(734, 135, "FAULT low", 11, BAD, "middle")
    s.text(734, 162, "10 ms", 11, BAD, "middle")
    s.path("M865,200 L865,235 L165,235 L165,204", BAD, 1.6, dash="5 4", arrow=True)
    s.text(515, 230, "adapter unplugged", 11, BAD, "middle")
    s.lines(40, 275, [
        "Host cable:  PCB  = TUSB320 ID pin (PD7) low: it found the adapter's Rd and attached as DFP (host)",
        "             Discovery = CN5 ID pin (PA10) low: a micro-USB OTG adapter ties ID to GND"], 13, INK, gap=20)
    # power timeline
    # 电源时间线
    s.text(40, 340, "5 V sequence on the PCB (all pins' reset states = off / charging)", 14, INK, weight="600")
    rows = [("CHG_DIS  PD4", "high = charger off", 0, 640, OK), ("BOOST_EN  PD3", "high = TPS61023 on", 0, 640, ACCENT),
            ("VBUS_OUT_EN  PD2", "low = 5 V to the port", 60, 640, WARN)]
    for i, (n, d, a, b, c) in enumerate(rows):
        y = 370 + i * 36
        s.text(40, y + 14, n, 12, INK, weight="600")
        s.text(40, y + 28, d, 11, MUTED)
        x0 = 230
        s.line(x0, y + 22, x0 + 700, y + 22, LINE, 1)
        s.rect(x0 + 40 + a, y + 8, b - a, 16, c, c, 3, 1)
    s.line(270, 478, 270, 490, INK, 1)
    s.text(270, 504, "role HOST", 11, INK, "middle")
    s.line(330, 478, 330, 490, INK, 1)
    s.text(330, 504, "+5 ms (soft start 0.7 ms)", 11, INK, "start")
    s.line(870, 478, 870, 490, INK, 1)
    s.text(870, 504, "unplug: all off at once", 11, INK, "middle")
    s.save("usbkb_roles.svg")


def diagram_usbkb_enum():
    """From plug-in to the first key press (docs/usb_keyboard.md section 5).
    从插入到第一次按键（docs/usb_keyboard.md 第 5 节）。"""
    s = Svg(900, 760)
    s.text(20, 32, "From plug-in to the first key press", 18, INK, weight="600")
    s.text(20, 54, "usb_host.c (port) and usb_hid.c (requests); each line = one control transfer: SETUP, data, status", 13, MUTED)
    hx, dx = 170, 640
    s.box(hx - 90, 70, 180, 40, "Audio Buddy (host)", [], GREEN_BG, OK)
    s.box(dx - 90, 70, 180, 40, "Keyboard", [], GREY_BG, LINE)
    s.line(hx, 110, hx, 735, MUTED, 1.2, dash="4 4")
    s.line(dx, 110, dx, 735, MUTED, 1.2, dash="4 4")

    def msg(y, right, label, sub, col=ACCENT):
        if right:
            s.line(hx + 2, y, dx - 4, y, col, 2, arrow=True)
        else:
            s.line(dx - 2, y, hx + 4, y, col, 2, arrow=True)
        s.text((hx + dx) / 2, y - 7, label, 12.5, col, "middle", "600")
        if sub:
            s.text((hx + dx) / 2, y + 15, sub, 11, MUTED, "middle")

    msg(140, False, "attach: 1.5k pull-up on D- (low speed) or D+ (full speed)", "HPRT.PCSTS = 1", WARN)
    s.text(hx - 12, 182, "wait 100 ms", 11, INK, "end")
    msg(200, True, "port reset: SE0 for 60 ms (root port: >= 50 ms)", "then read HPRT.PSPD; low speed -> 6 MHz PHY clock + reset again", WARN)
    s.text(hx - 12, 242, "wait 20 ms", 11, INK, "end")
    steps = [
        ("GET_DESCRIPTOR device, 8 bytes, address 0", "byte 7 = bMaxPacketSize0 (8 for low speed)"),
        ("SET_ADDRESS 1", "10 ms pause (device needs 2 ms)"),
        ("GET_DESCRIPTOR device, 18 bytes", "VID, PID; class 9 = hub -> refused"),
        ("GET_DESCRIPTOR configuration, 9 then wTotalLength", "interfaces (class 3 = HID), HID descriptor, interrupt IN endpoint"),
        ("SET_CONFIGURATION 1", "the device is now active"),
        ("keyboard: SET_PROTOCOL boot, SET_IDLE 0", "mouse: GET report descriptor -> where buttons / X / Y / wheel are"),
    ]
    y = 270
    for a, b in steps:
        msg(y, True, a, b)
        y += 52
    s.text(hx - 12, y - 6, "every bInterval ms", 11, INK, "end")
    msg(y + 8, True, "IN token (interrupt endpoint)", "", OK)
    msg(y + 44, False, "NAK = nothing new", "", MUTED)
    msg(y + 82, True, "IN token", "", OK)
    msg(y + 118, False, "DATA0: 00 00 2C 00 00 00 00 00  = Space down (first data: DATA0)", "-> HID_EV_KEY_DOWN 0x2C -> PLAY click -> play / pause", OK)
    s.save("usbkb_enum.svg")


def diagram_usbkb_reports():
    """Report bytes (docs/usb_keyboard.md section 6).
    报告字节（docs/usb_keyboard.md 第 6 节）。"""
    s = Svg(940, 470)
    s.text(20, 32, "What the reports look like", 18, INK, weight="600")
    s.text(20, 54, "HID 1.11 appendix B: boot keyboard (8 bytes) and boot mouse (3 bytes); other mice describe their own layout", 13, MUTED)
    s.text(20, 92, "Keyboard (boot protocol): Shift + A held", 14, INK, weight="600")
    cells = [("02", "modifiers"), ("00", "reserved"), ("04", "key 1 'a'"), ("00", "key 2"), ("00", "key 3"),
             ("00", "key 4"), ("00", "key 5"), ("00", "key 6")]
    for i, (v, lab) in enumerate(cells):
        x = 20 + i * 104
        s.rect(x, 104, 98, 44, YELLOW_BG if i == 0 else BLUE_BG if i >= 2 else GREY_BG, WARN if i == 0 else ACCENT if i >= 2 else LINE, 4)
        s.text(x + 49, 132, v, 16, INK, "middle", "600")
        s.text(x + 49, 166, lab, 11, MUTED, "middle")
    s.lines(20, 196, ["modifier bits: 0 L-Ctrl  1 L-Shift  2 L-Alt  3 L-GUI  4 R-Ctrl  5 R-Shift  6 R-Alt  7 R-GUI",
                      "a key in the list that was not there before = KEY_DOWN; gone = KEY_UP; six times 01 = too many keys (ignored)"], 12, INK, gap=18)
    s.text(20, 256, "Mouse of a 2.4 GHz receiver (report protocol, report ID 2): bit offsets found by hid_parse_mouse()", 14, INK, weight="600")
    fields = [("ID 02", 8, GREY_BG, LINE), ("buttons 1-16", 16, YELLOW_BG, WARN), ("X 12 bit", 12, BLUE_BG, ACCENT),
              ("Y 12 bit", 12, BLUE_BG, ACCENT), ("wheel 8", 8, GREEN_BG, OK), ("pan 8", 8, GREY_BG, LINE)]
    x = 20
    off = -8
    for lab, bits, f, c in fields:
        w = bits * 13
        s.rect(x, 270, w - 4, 44, f, c, 4)
        s.text(x + (w - 4) / 2, 297, lab, 12.5, INK, "middle", "600")
        if off >= 0:
            s.text(x + 2, 330, f"bit {off}", 10.5, MUTED)
        x += w
        off += bits
    s.lines(20, 362, [
        "The report descriptor says, item by item: Usage Page Button, Usage 1..16, Report Size 1, Count 16, Input ...",
        "then Usage X, Y, Report Size 12, Count 2, Input (relative), then Wheel, Report Size 8, Input (relative).",
        "Boot mouse instead: byte 0 = buttons (bits 0-2), byte 1 = X, byte 2 = Y, no wheel.",
        "Used: buttons 1-5 and the wheel. X / Y movement is ignored: the OLED has no pointer."], 12, INK, gap=18)
    s.save("usbkb_reports.svg")


def diagram_usbkb_keymap():
    """Keyboard and mouse controls (docs/usb_keyboard.md section 7).
    键盘和鼠标操作（docs/usb_keyboard.md 第 7 节）。"""
    s = Svg(1000, 520)
    s.text(20, 32, "Keyboard and mouse controls", 18, INK, weight="600")
    s.text(20, 54, "Yellow keys = the device buttons (click, double click, hold work the same).  Blue keys = act at once, repeat while held.", 13, MUTED)

    def key(x, y, w, cap, act, col, fill):
        s.rect(x, y, w, 46, fill, col, 6, 1.6)
        s.text(x + w / 2, y + 20, cap, 13, INK, "middle", "700")
        s.text(x + w / 2, y + 37, act, 10, MUTED, "middle")

    Y, B = (WARN, YELLOW_BG), (ACCENT, BLUE_BG)          # (border, fill) / （边框, 填充）
    key(20, 80, 60, "Esc", "menu / back", *Y)
    key(90, 80, 60, "1", "speed 1.0x", *B)
    key(160, 80, 60, "- _", "volume -", *B)
    key(230, 80, 60, "= +", "volume +", *B)
    key(300, 80, 80, "Backsp.", "menu / back", *Y)
    key(20, 136, 70, "Tab", "knob push", *Y)
    key(100, 136, 50, "A", "A-B", *B)
    key(160, 136, 50, "S", "stop", *B)
    key(220, 136, 50, "R", "record", *B)
    key(280, 136, 50, "P", "practice", *Y)
    key(340, 136, 50, "[", "slower", *B)
    key(400, 136, 50, "]", "faster", *B)
    key(100, 192, 50, "G", "gap mode", *B)
    key(160, 192, 50, "K", "bookmark", *B)
    key(220, 192, 50, "M", "menu", *Y)
    key(280, 192, 50, "B", "Bluetooth", *Y)
    key(340, 192, 110, "Enter", "play / OK", *Y)
    key(100, 248, 300, "Space", "PLAY: play / pause, double = stop", *Y)
    key(520, 80, 70, "Home", "to start", *B)
    key(600, 80, 70, "PgUp", "prev file", *B)
    key(600, 136, 70, "PgDn", "next file", *B)
    key(580, 192, 60, "Up", "faster / up", *B)
    key(510, 248, 60, "Left", "PREV", *Y)
    key(580, 248, 60, "Down", "slower/down", *B)
    key(650, 248, 60, "Right", "NEXT", *Y)
    s.text(510, 316, "Shift + Left / Right: jump back / forward", 11, MUTED)
    # mouse
    # 鼠标
    mx, my = 790, 90
    s.path(f"M{mx},{my + 60} Q{mx},{my} {mx + 70},{my} Q{mx + 140},{my} {mx + 140},{my + 60} L{mx + 140},{my + 170} "
           f"Q{mx + 140},{my + 240} {mx + 70},{my + 240} Q{mx},{my + 240} {mx},{my + 170} Z", INK, 2, GREY_BG)
    s.line(mx + 70, my, mx + 70, my + 90, INK, 1.5)
    s.line(mx, my + 90, mx + 140, my + 90, INK, 1.5)
    s.rect(mx + 62, my + 26, 16, 38, BLUE_BG, ACCENT, 6, 1.6)
    s.text(mx + 34, my + 58, "L", 15, WARN, "middle", "700")
    s.text(mx + 106, my + 58, "R", 15, WARN, "middle", "700")
    s.lines(mx - 20, my + 270, ["left = PLAY (play / pause / OK)", "right = MENU (menu / back)", "wheel click = PRACTICE",
                                "wheel = the knob (speed / volume,", "  move in menus)", "side buttons = PREV / NEXT"], 11.5, INK, gap=17)
    s.lines(20, 352, [
        "In menus and lists: Up / Down move, Enter = OK, Esc / Backspace = back, Left / Right = turn the knob (change a value).",
        "Hold Tab (= hold the knob) to lock or unlock all controls.  On the player, holding Space (= PLAY) for 2 s powers off.",
        "Keys go through the same click detector as the buttons: a single Space press acts after the double-click time",
        "(Settings → '2x click ms', 350 ms by default), because a second press within that time means 'stop'.",
        "Caps Lock / Num Lock lights stay off (no LED report is sent). Media keys (volume, play) on special keyboards are not read."], 12.5, INK, gap=20)
    s.save("usbkb_keymap.svg")


def main():
    screens = [
        ("screen_player_subtitles.svg", screen_player_subtitles, "Player with subtitles"),
        ("screen_gap.svg", screen_gap, "Gap mode: your turn to repeat"),
        ("screen_practice_line.svg", screen_practice_line, "Practice a subtitle line"),
        ("screen_practice_result.svg", screen_practice_result, "Result: words view"),
        ("screen_practice_words.svg", screen_practice_words, "Result: wrong words (subtitles)"),
        ("screen_melody.svg", screen_melody, "Result: melody view (MENU)"),
        ("screen_review.svg", screen_review, "Review list"),
        ("screen_settings_new.svg", screen_settings, "New settings"),
        ("screen_usb.svg", screen_usb, "USB drive: the computer has the card"),
    ]
    for name, fn, cap in screens:
        write(name, fn().svg(cap))
    diagram_gap_mode()
    diagram_phrase_choice()
    diagram_intonation()
    diagram_review()
    diagram_subtitle_index()
    diagram_phone_result()
    diagram_usb_system()
    diagram_usb_connect()
    diagram_usb_bot()
    diagram_usb_handover()
    diagram_usb_wiring()
    diagram_usbkb_system()
    diagram_usbkb_roles()
    diagram_usbkb_enum()
    diagram_usbkb_reports()
    diagram_usbkb_keymap()


if __name__ == "__main__":
    main()
