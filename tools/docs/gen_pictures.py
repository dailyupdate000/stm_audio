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
   Leitner review, subtitle index, phone result page). Plain SVG drawn by
   hand-written helpers below.

Only the Python standard library is used, so this runs offline anywhere.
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
OLED_ON = "#9be7ff"        # light blue OLED pixels
OLED_OFF = "#0b1220"
FONT = "font-family:system-ui,-apple-system,'Segoe UI',Roboto,sans-serif"


# ============================================================ OLED model ==
def load_font():
    """Parse k_font5x7[95][5] from font5x7.h: column-major, bit 0 = top row."""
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
    """Same primitives as bsp/oled.c, on a Python frame buffer."""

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
        """Same algorithm as draw_wrapped() in ui.c."""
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
        """The display in a dark bezel. Pixels are merged into runs per row."""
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
LINE_TEXT = "Excuse me, is this the right train to the airport?"


def screen_player_subtitles():
    """draw_player_subtitles() in ui.c."""
    o = Oled()
    o.status_bar("BT W", "82%")
    o.wrapped(LINE_TEXT, 12, 3)
    o.progress(0, 40, W, 4, 72, 220)
    xe = o.text(0, 47, "0.85x")
    o.text(xe + 6, 47, "> 1:12/3:40")
    return o


def screen_gap():
    """Player with subtitles while gap mode waits for the user (draw_gap)."""
    o = screen_player_subtitles()
    o.rect(0, 55, W, 9, 1, 0)
    x = o.text(0, 56, "Repeat now") + 4
    o.progress(x, 56, W - x, 7, 1800, 3900)
    return o


def screen_practice_line():
    """Practice, LISTEN state, phrase taken from a subtitle line."""
    o = Oled()
    o.title("Line 72.4s")
    o.text(W - o.width("0.85x"), 0, "0.85x")
    o.center(22, "Listen", 2)
    o.progress(4, 44, W - 8, 6, 900, 2600)
    o.wrapped(LINE_TEXT, 52, 1)
    return o


def example_result():
    """A plausible result: one wrong word, one missing syllable, question ending."""
    tl = [0] * 64
    for b in range(0, 4): tl[b] = 4                    # pause before speech
    for b in range(22, 30): tl[b] = 1                  # wrong word
    for b in range(44, 48): tl[b] = 2                  # missing syllable
    for b in range(60, 64): tl[b] = 4
    # melody in half-semitones relative to the speaker's median
    ref, usr = [], []
    for k in range(64):
        t = k / 63
        if k < 4 or k >= 60:
            ref.append(None); usr.append(None); continue
        base = 7 * math.sin(t * 11) + (4 if t < .3 else 0)              # word stress
        if t > .72:                                                      # the ending
            ref.append(min(20, base + 22 * (t - .72) / .25))             # question: rises
            usr.append(max(-20, base * .8 - 14 * (t - .72) / .25))       # spoken as a statement
        else:
            ref.append(base)
            usr.append(base * .8 + 1.5)
    return tl, ref, usr


def screen_practice_result():
    """draw_practice() RESULT state, words view."""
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
    o.hline(44, y + 11, 17)                             # selected segment underline
    o.text(0, 46, "1/2 wrong 0.9s")
    o.text(0, 56, "REC:hear 2x:mine")
    return o


def screen_practice_words():
    """draw_practice() RESULT state with subtitle words (draw_result_words()):
    wrong words inverted, the selected error underlined. Same wrapping as ui.c."""
    o = Oled()
    o.title("Line 72.4s")
    o.text(W - o.width("0.85x"), 0, "0.85x")
    o.text(0, 12, "74", 2)
    o.text(40, 12, "2 to fix")
    o.text(40, 21, "you 0.92x")
    o.text(W - o.width("mel 48"), 12, "mel 48")
    t = "Where is the station? It's next to the bank."
    bad, sel = {"station?", "bank."}, "station?"
    lines, p, cols = [], 0, 21                         # greedy wrap as in ui.c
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
    """draw_melody() in ui.c."""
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
    """draw_review() in ui.c."""
    o = Oled()
    o.title("Review: 4 due")
    rows = [("unit3.mp3", "1:12", 41, 0), ("unit3.mp3", "2:05", 58, 0),
            ("podcast", "0:44", 66, 1), ("unit1.mp3", "0:12", 83, 3)]
    for i, (n, t, s, b) in enumerate(rows):
        n = n.rsplit(".", 1)[0]                                  # extension removed
        o.row(i, f"{n:<7.7} {t:>5.5} {s:>3} B{b}", i == 0)      # "%-7.7s %5.5s %3u B%u"
    return o


def screen_usb():
    """draw_usb() in ui.c: the computer has the card."""
    o = Oled()
    o.title("USB drive  *")
    o.center(14, "Copy files on the PC")
    o.text(16, 25, "Read  3.4 MB")
    o.text(16, 35, "Wrote 57.9 MB")
    o.center(46, "Eject on PC, unplug")
    o.center(56, "Hold MENU: stop USB")
    return o


def screen_settings():
    """Settings list with the new entries."""
    o = Oled()
    o.title("Settings")
    rows = [f"{lab:<13} {val}" for lab, val in            # "%-13s %s" as in ui.c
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
    """Listen - pause - repeat, on a time axis."""
    s = Svg(860, 300)
    s.text(20, 32, "Gap mode: the player stops after every phrase so you can repeat it", 18, INK, weight="600")
    s.text(20, 56, "pause = phrase length × Gap length % + 0.5 s  (default 120 %, limited to 1…20 s)", 13, MUTED)
    y, x = 110, 30
    seq = [("phrase 1", 2.0, "p"), ("you repeat", 2.9, "g"), ("phrase 2", 1.4, "p"),
           ("you", 2.2, "g"), ("phrase 3", 2.6, "p"), ("you repeat", 3.6, "g")]
    k = 50                                              # px per second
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
    """Which phrase does PRACTICE take? (practice_start in app/practice.c)"""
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
    """From voice to melody score."""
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
    """Leitner boxes."""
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
    """How a subtitle file is indexed in 5 KB of RAM."""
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
    """Mock-up of the results card in tools/ble_remote/index.html."""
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


# ================================================================= output ==
def write(name, text):
    os.makedirs(OUT, exist_ok=True)
    with open(os.path.join(OUT, name), "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    print("  docs/images/" + name)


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


if __name__ == "__main__":
    main()
