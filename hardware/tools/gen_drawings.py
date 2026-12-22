#!/usr/bin/env python3
"""Generate the Audio Buddy hardware drawings (SVG).

Usage:  py hardware/tools/gen_drawings.py
Writes: hardware/drawings/*.svg

生成 Audio Buddy 硬件图纸（SVG）。
用法：py hardware/tools/gen_drawings.py
输出：hardware/drawings/*.svg

Standard library only, so it runs offline. Edit the tables in this file, not the
SVG output. The drawings are reference documentation. The design of record is
pinout.csv + netlist.csv (and, later, the KiCad schematic).

只依赖标准库，因此可离线运行。请修改本文件中的表格，而不是直接修改
SVG 输出。这些图纸只是参考文档。正式设计依据是
pinout.csv + netlist.csv（以及之后的 KiCad 原理图）。
"""
import os
from html import escape

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.normpath(os.path.join(HERE, "..", "drawings"))
DATE = "2026-12-22"
REV = "0.3"

STYLE = """
text{font-family:'DejaVu Sans',Arial,Helvetica,sans-serif;fill:#1a1a1a}
.mono{font-family:'DejaVu Sans Mono',Consolas,monospace}
.box{fill:#fffbea;stroke:#1a1a1a;stroke-width:1.6}
.wire{stroke:#1a1a1a;stroke-width:1.2;fill:none}
.net{font-family:'DejaVu Sans Mono',Consolas,monospace;font-size:11px;fill:#b3261e}
.pinno{font-size:9px;fill:#555}
.pinname{font-family:'DejaVu Sans Mono',Consolas,monospace;font-size:11px}
.ref{font-size:13px;font-weight:bold}
.val{font-size:11px;fill:#333}
.title{font-size:22px;font-weight:bold}
.h2{font-size:15px;font-weight:bold}
.note{font-size:12px;fill:#333}
.grid{stroke:#eef2f7;stroke-width:1}
.frame{fill:none;stroke:#1a1a1a;stroke-width:2}
.halo{paint-order:stroke;stroke:#ffffff;stroke-width:4px;stroke-linejoin:round}
"""


class Svg:
    def __init__(self, w, h, grid=True, bg="#ffffff"):
        self.w, self.h = w, h
        self.e = []
        self.defs = []
        self.e.append(f'<rect x="0" y="0" width="{w}" height="{h}" fill="{bg}"/>')
        if grid:
            for x in range(0, w, 20):
                self.e.append(f'<line class="grid" x1="{x}" y1="0" x2="{x}" y2="{h}"/>')
            for y in range(0, h, 20):
                self.e.append(f'<line class="grid" x1="0" y1="{y}" x2="{w}" y2="{y}"/>')

    def add(self, s):
        self.e.append(s)

    def text(self, x, y, s, cls="", anchor="start", size=None, weight=None, fill=None, rot=None):
        a = [f'x="{x:.1f}"', f'y="{y:.1f}"']
        if cls:
            a.append(f'class="{cls}"')
        if anchor != "start":
            a.append(f'text-anchor="{anchor}"')
        st = []
        if size:
            st.append(f"font-size:{size}px")
        if weight:
            st.append(f"font-weight:{weight}")
        if fill:
            st.append(f"fill:{fill}")
        if st:
            a.append(f'style="{";".join(st)}"')
        if rot is not None:
            a.append(f'transform="rotate({rot} {x:.1f} {y:.1f})"')
        self.e.append(f'<text {" ".join(a)}>{escape(s)}</text>')

    def line(self, x1, y1, x2, y2, cls="wire", extra=""):
        self.e.append(f'<line class="{cls}" x1="{x1:.1f}" y1="{y1:.1f}" x2="{x2:.1f}" y2="{y2:.1f}" {extra}/>')

    def rect(self, x, y, w, h, cls="", style="", rx=0):
        c = f'class="{cls}"' if cls else ""
        s = f'style="{style}"' if style else ""
        self.e.append(f'<rect x="{x:.1f}" y="{y:.1f}" width="{w:.1f}" height="{h:.1f}" rx="{rx}" {c} {s}/>')

    def circle(self, x, y, r, style):
        self.e.append(f'<circle cx="{x:.1f}" cy="{y:.1f}" r="{r:.1f}" style="{style}"/>')

    def path(self, d, style):
        self.e.append(f'<path d="{d}" style="{style}"/>')

    def save(self, name, title):
        os.makedirs(OUT, exist_ok=True)
        body = "\n".join(self.e)
        defs = "\n".join(self.defs)
        svg = (f'<?xml version="1.0" encoding="UTF-8"?>\n'
               f'<svg xmlns="http://www.w3.org/2000/svg" width="{self.w}" height="{self.h}" '
               f'viewBox="0 0 {self.w} {self.h}">\n<title>{escape(title)}</title>\n'
               f'<defs><style>{STYLE}</style>\n'
               f'<marker id="arr" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="7" markerHeight="7" orient="auto-start-reverse">'
               f'<path d="M0,0 L10,5 L0,10 z" fill="#1a1a1a"/></marker>\n'
               f'<pattern id="hatch" width="8" height="8" patternUnits="userSpaceOnUse" patternTransform="rotate(45)">'
               f'<line x1="0" y1="0" x2="0" y2="8" stroke="#d93025" stroke-width="2"/></pattern>\n'
               f'{defs}</defs>\n{body}\n</svg>\n')
        with open(os.path.join(OUT, name), "w", encoding="utf-8", newline="\n") as f:
            f.write(svg)
        print("wrote", os.path.join(OUT, name))


# ----------------------------------------------------------------------------
# Schematic primitives
# 原理图基本图元
# ----------------------------------------------------------------------------
def frame(s, title, sheet, nsheets=5):
    s.rect(10, 10, s.w - 20, s.h - 20, cls="frame")
    s.text(30, 45, title, cls="title")
    bw, bh = 470, 96
    x, y = s.w - bw - 10, s.h - bh - 10
    s.rect(x, y, bw, bh, style="fill:#ffffff;stroke:#1a1a1a;stroke-width:2")
    s.line(x, y + 32, x + bw, y + 32)
    s.line(x, y + 64, x + bw, y + 64)
    s.line(x + 300, y + 32, x + 300, y + bh)
    s.text(x + 8, y + 22, f"Audio Buddy - {title}", size=14, weight="bold")
    s.text(x + 8, y + 54, "STM32F429 + FSC-BT1036C audio practice player", size=12)
    s.text(x + 308, y + 54, f"Sheet {sheet} of {nsheets}", size=12)
    s.text(x + 8, y + 86, "Reference drawing - verify vs datasheets before fab", size=11, fill="#b3261e")
    s.text(x + 308, y + 86, f"Rev {REV}   {DATE}", size=12)


def ic(s, x, y, w, ref, name, left, right, pitch=18, stub=26, sub=None):
    """Box with pins. left/right: list of (pin_no, pin_name, net). net '' = no label.

    带引脚的方框。left/right：(pin_no, pin_name, net) 列表。net 为 '' 表示不标网络名。"""
    n = max(len(left), len(right))
    h = (n + 1) * pitch
    s.rect(x, y, w, h, cls="box")
    s.text(x + w / 2, y - 22, ref, cls="ref", anchor="middle")
    s.text(x + w / 2, y - 8, name, cls="val", anchor="middle")
    if sub:
        s.text(x + w / 2, y + h + 16, sub, cls="note", anchor="middle", size=10)
    for i, (no, pn, net) in enumerate(left):
        py = y + pitch * (i + 1)
        s.line(x - stub, py, x, py)
        s.text(x - stub + 2, py - 3, str(no), cls="pinno")
        s.text(x + 5, py + 4, pn, cls="pinname")
        if net:
            netlabel(s, x - stub, py, net, "left")
    for i, (no, pn, net) in enumerate(right):
        py = y + pitch * (i + 1)
        s.line(x + w, py, x + w + stub, py)
        s.text(x + w + stub - 2, py - 3, str(no), cls="pinno", anchor="end")
        s.text(x + w - 5, py + 4, pn, cls="pinname", anchor="end")
        if net:
            netlabel(s, x + w + stub, py, net, "right")
    return h


def netlabel(s, x, y, net, side):
    if net == "NC":
        s.text(x + (-4 if side == "left" else 4), y + 4, "x NC", cls="net",
               anchor="end" if side == "left" else "start", fill="#888")
        return
    if side == "left":
        s.text(x - 4, y + 4, net, cls="net", anchor="end")
    elif side == "right":
        s.text(x + 4, y + 4, net, cls="net")
    elif side == "up":
        s.text(x, y - 4, net, cls="net", anchor="middle")
    else:
        s.text(x, y + 13, net, cls="net", anchor="middle")


def part(s, x, y, kind, ref, val, top, bot):
    """Vertical 2-terminal part, 60 px tall, top-left anchor at (x, y) = top terminal.

    竖直放置的两端元件，高 60 px，锚点 (x, y) = 上端引脚。"""
    s.line(x, y, x, y + 16)
    s.line(x, y + 44, x, y + 60)
    st = "fill:#fffbea;stroke:#1a1a1a;stroke-width:1.5"
    if kind == "R":
        s.rect(x - 6, y + 16, 12, 28, style=st)
    elif kind == "L":
        s.rect(x - 6, y + 16, 12, 28, style="fill:#1a1a1a;stroke:#1a1a1a")
    elif kind == "C":
        s.line(x, y + 16, x, y + 27)
        s.line(x, y + 33, x, y + 44)
        s.line(x - 10, y + 27, x + 10, y + 27, extra='style="stroke-width:2.4"')
        s.line(x - 10, y + 33, x + 10, y + 33, extra='style="stroke-width:2.4"')
    elif kind == "CP":
        s.line(x, y + 16, x, y + 27)
        s.line(x, y + 33, x, y + 44)
        s.line(x - 10, y + 27, x + 10, y + 27, extra='style="stroke-width:2.4"')
        s.path(f"M{x-10},{y+36} Q{x},{y+30} {x+10},{y+36}", "fill:none;stroke:#1a1a1a;stroke-width:2.4")
        s.text(x - 16, y + 25, "+", size=11)
    elif kind == "D":  # anode top, cathode bottom / 阳极在上，阴极在下
        s.path(f"M{x-8},{y+20} L{x+8},{y+20} L{x},{y+36} Z", st)
        s.line(x - 8, y + 36, x + 8, y + 36, extra='style="stroke-width:2"')
        s.line(x, y + 36, x, y + 44)
    elif kind == "SW":
        s.circle(x, y + 18, 2.5, "fill:#1a1a1a")
        s.circle(x, y + 42, 2.5, "fill:#1a1a1a")
        s.line(x, y + 42, x + 10, y + 20)
        s.line(x + 5, y + 30, x + 14, y + 30)
    elif kind == "M":
        s.circle(x, y + 30, 13, st)
        s.text(x, y + 35, "M", anchor="middle", size=13, weight="bold")
    s.text(x + 14, y + 28, ref, cls="ref", size=12)
    s.text(x + 14, y + 42, val, cls="val", size=10)
    if top:
        netlabel(s, x, y, top, "up")
    if bot:
        netlabel(s, x, y + 60, bot, "down")


def parts_row(s, x, y, items, dx=90):
    for i, it in enumerate(items):
        part(s, x + i * dx, y, *it)


def note_box(s, x, y, w, lines, title=None, color="#f4f8ff"):
    h = 18 * len(lines) + (34 if title else 14)
    s.rect(x, y, w, h, style=f"fill:{color};stroke:#5f6b7a;stroke-width:1", rx=6)
    yy = y + 22
    if title:
        s.text(x + 10, yy, title, cls="h2")
        yy += 22
    for ln in lines:
        s.text(x + 10, yy, ln, cls="note")
        yy += 18
    return h


def section(s, x, y, label):
    s.text(x, y, label, cls="h2", fill="#2c4a7a")


# ----------------------------------------------------------------------------
# Sheet 1: MCU
# 第 1 页：MCU
# ----------------------------------------------------------------------------
def sheet_mcu():
    s = Svg(1680, 1188)
    frame(s, "Sheet 1: MCU core", 1)
    left = [
        (6, "VBAT", "+3V3"), (11, "VDD", "+3V3"), (19, "VDD", "+3V3"), (28, "VDD", "+3V3"),
        (50, "VDD", "+3V3"), (75, "VDD", "+3V3"), (100, "VDD", "+3V3"),
        (22, "VDDA", "+3V3A"), (21, "VREF+", "+3V3A"),
        (10, "VSS", "GND"), (20, "VSSA", "GND"), (27, "VSS", "GND"), (74, "VSS", "GND"), (99, "VSS", "GND"),
        (49, "VCAP_1", "VCAP1"), (73, "VCAP_2", "VCAP2"),
        (12, "PH0-OSC_IN", "OSC_IN"), (13, "PH1-OSC_OUT", "OSC_OUT"),
        (8, "PC14-OSC32_IN", "OSC32_IN"), (9, "PC15-OSC32_OUT", "OSC32_OUT"),
        (14, "NRST", "NRST"), (94, "BOOT0", "BOOT0"),
        (72, "PA13 SWDIO", "SWDIO"), (76, "PA14 SWCLK", "SWCLK"), (89, "PB3 SWO", "SWO"),
        (68, "PA9 USART1_TX", "DBG_TX"), (69, "PA10 USART1_RX", "DBG_RX"),
        (70, "PA11 OTG_FS_DM", "USB_DM"), (71, "PA12 OTG_FS_DP", "USB_DP"),
        (67, "PA8 GPIO", "USB_VBUS_SENSE"),
    ]
    right = [
        (52, "PB13 I2S2_CK", "CODEC_BCLK_S"), (51, "PB12 I2S2_WS", "CODEC_LRCK_S"),
        (54, "PB15 I2S2_SD", "CODEC_DACDAT"), (53, "PB14 I2S2ext_SD", "CODEC_ADCDAT"),
        (63, "PC6 I2S2_MCK", "CODEC_MCLK_S"),
        (78, "PC10 I2S3_CK", "BT_I2S_BCK_S"), (77, "PA15 I2S3_WS", "BT_I2S_WS_S"),
        (80, "PC12 I2S3_SD", "BT_I2S_TO_MOD"), (79, "PC11 I2S3ext_SD", "BT_I2S_FROM_MOD"),
        (95, "PB8 I2C1_SCL", "I2C_SCL"), (96, "PB9 I2C1_SDA", "I2C_SDA"),
        (30, "PA5 SPI1_SCK", "SD_SCK"), (31, "PA6 SPI1_MISO", "SD_MISO"),
        (32, "PA7 SPI1_MOSI", "SD_MOSI"), (29, "PA4 GPIO", "SD_CS"), (33, "PC4 GPIO", "SD_DETECT"),
        (25, "PA2 USART2_TX", "BT_UART_TX"), (26, "PA3 USART2_RX", "BT_UART_RX"),
        (23, "PA0 USART2_CTS", "BT_UART_CTS"), (24, "PA1 USART2_RTS", "BT_UART_RTS"),
        (15, "PC0 GPIO", "BT_RESET"),
        (97, "PE0 GPIO/EXTI0", "BTN_PLAY"), (98, "PE1 GPIO", "BTN_PREV"), (1, "PE2 GPIO", "BTN_NEXT"),
        (2, "PE3 GPIO", "BTN_PRACTICE"), (3, "PE4 GPIO", "BTN_MENU"), (4, "PE5 GPIO", "BTN_BT"),
        (59, "PD12 TIM4_CH1", "ENC_A"), (60, "PD13 TIM4_CH2", "ENC_B"), (61, "PD14 GPIO", "ENC_SW"),
        (36, "PB1 TIM3_CH4", "VIB_PWM"),
        (17, "PC2 ADC_IN12", "VBAT_SENSE"), (18, "PC3 ADC_IN13", "HS_BTN_SENSE"),
        (34, "PC5 GPIO", "JACK_DETECT"), (81, "PD0 GPIO", "CHG_STAT"),
        (55, "PD8 GPIO", "LED_R"), (56, "PD9 GPIO", "LED_G"), (57, "PD10 GPIO", "LED_B"),
        (82, "PD1 GPIO", "TC_INT"), (83, "PD2 GPIO", "VBUS_OUT_EN"), (84, "PD3 GPIO", "BOOST_EN"),
        (85, "PD4 GPIO", "CHG_DIS"), (86, "PD5 GPIO", "OTG_OC"), (87, "PD6 GPIO", "TC_EN"),
        (88, "PD7 GPIO", "TC_ID"),
    ]
    ic(s, 520, 110, 250, "U1", "STM32F429VIT6 (LQFP-100)", left, right, pitch=19,
       sub="Unused GPIOs: no connection, firmware sets them to analog mode")

    x0 = 1060
    section(s, x0, 100, "Decoupling (one 100 nF at each VDD pin)")
    parts_row(s, x0 + 10, 130, [
        ("C", "C1", "100n", "+3V3", "GND"), ("C", "C2", "100n", "+3V3", "GND"),
        ("C", "C3", "100n", "+3V3", "GND"), ("C", "C4", "100n", "+3V3", "GND"),
        ("C", "C5", "100n", "+3V3", "GND"), ("C", "C6", "100n", "+3V3", "GND")], dx=90)
    parts_row(s, x0 + 10, 250, [
        ("C", "C7", "100n VBAT", "+3V3", "GND"), ("C", "C8", "4.7u", "+3V3", "GND"),
        ("C", "C9", "2.2u X5R", "VCAP1", "GND"), ("C", "C10", "2.2u X5R", "VCAP2", "GND"),
        ("L", "FB1", "600R@100M", "+3V3", "+3V3A"), ("C", "C11", "1u", "+3V3A", "GND")], dx=90)
    parts_row(s, x0 + 10, 370, [("C", "C12", "10n", "+3V3A", "GND"),
                                ("C", "C17", "100n", "NRST", "GND"),
                                ("R", "R1", "10k", "BOOT0", "GND"),
                                ("SW", "SW8", "RESET", "NRST", "GND")], dx=90)

    section(s, x0, 490, "Clocks")
    ic(s, x0 + 90, 530, 90, "Y1", "8 MHz, CL 10 pF", [(1, "1", "OSC_IN"), (2, "GND", "GND")],
       [(3, "3", "OSC_OUT"), (4, "GND", "GND")])
    parts_row(s, x0 + 330, 520, [("C", "C13", "15p C0G", "OSC_IN", "GND"),
                                 ("C", "C14", "15p C0G", "OSC_OUT", "GND")], dx=90)
    ic(s, x0 + 90, 640, 90, "Y2", "32.768 kHz, CL 6 pF", [(1, "1", "OSC32_IN")], [(2, "2", "OSC32_OUT")])
    parts_row(s, x0 + 330, 620, [("C", "C15", "6.8p C0G", "OSC32_IN", "GND"),
                                 ("C", "C16", "6.8p C0G", "OSC32_OUT", "GND")], dx=90)

    section(s, x0, 740, "Debug connectors")
    ic(s, x0 + 100, 780, 120, "J1", "SWD 2x5 1.27 mm",
       [(1, "VTref", "+3V3"), (3, "GND", "GND"), (5, "GND", "GND"), (7, "KEY", "NC"), (9, "GNDdet", "GND")],
       [(2, "SWDIO", "SWDIO"), (4, "SWCLK", "SWCLK"), (6, "SWO", "SWO"), (8, "NC", "NC"), (10, "nRESET", "NRST")])
    ic(s, x0 + 380, 780, 80, "J2", "UART 1x4",
       [(1, "3V3", "+3V3"), (2, "TX", "DBG_TX"), (3, "RX", "DBG_RX"), (4, "GND", "GND")], [])

    note_box(s, 40, 900, 440, [
        "- VCAP_1/VCAP_2: 2.2 uF low-ESR ceramic, required.",
        "- BOOT0 = 0 -> boot from flash. System bootloader:",
        "  hold BOOT0 high (pad) during reset.",
        "- HSE 8 MHz -> PLL 168 MHz; PLLI2S for audio clocks.",
        "- LSE drive: firmware sets LSEDRV medium-high.",
        "- Nets with the same name are connected.",
    ], title="Notes")
    s.save("schematic_mcu.svg", "Audio Buddy schematic sheet 1 - MCU")


# ----------------------------------------------------------------------------
# Sheet 2: audio
# 第 2 页：音频
# ----------------------------------------------------------------------------
def sheet_audio():
    s = Svg(1680, 1188)
    frame(s, "Sheet 2: Wired audio", 2)
    # pin numbers: WM8960 datasheet rev 4.2, "Pin Description", PDF p. 4 (QFN-32; 33 = ground paddle).
    # There is no HPVDD pin: the headphone drivers run from AVDD.
    # 引脚编号：WM8960 数据手册 rev 4.2，"Pin Description"，PDF p. 4（QFN-32；33 = 接地焊盘）。
    # 没有 HPVDD 引脚：耳机驱动由 AVDD 供电。
    left = [("32", "AVDD", "+3V3"), ("8", "DCVDD", "+3V3"), ("10", "DBVDD", "+3V3"),
            ("26", "SPKVDD1", "VBAT_SW"), ("21", "SPKVDD2", "VBAT_SW"),
            ("28", "AGND", "GND"), ("9", "DGND", "GND"), ("24", "SPKGND1", "GND"), ("20", "SPKGND2", "GND"),
            ("33", "EP (paddle)", "GND"),
            ("11", "MCLK", "CODEC_MCLK"), ("12", "BCLK", "CODEC_BCLK"),
            ("13", "DACLRC", "CODEC_LRCK"), ("15", "ADCLRC", "CODEC_LRCK"),
            ("14", "DACDAT", "CODEC_DACDAT"), ("16", "ADCDAT", "CODEC_ADCDAT"),
            ("17", "SCLK", "I2C_SCL"), ("18", "SDIN", "I2C_SDA")]
    right = [("31", "HP_L", "HPL_OUT"), ("29", "HP_R", "HPR_OUT"),
             ("25", "SPK_LP", "SPK_P"), ("23", "SPK_LN", "SPK_N"),
             ("22", "SPK_RP", "NC"), ("19", "SPK_RN", "NC"),
             ("4", "LINPUT1", "MIC_HS_IN"), ("5", "RINPUT1", "MIC_OB_IN"),
             ("3", "LINPUT2", "NC"), ("2", "LINPUT3/JD2", "NC"), ("6", "RINPUT2", "NC"), ("7", "RINPUT3/JD3", "NC"),
             ("1", "MICBIAS", "MICBIAS"), ("27", "VMID", "VMID"), ("30", "OUT3", "NC")]
    ic(s, 330, 120, 210, "U3", "WM8960 codec (QFN-32), I2C addr 0x1A", left, right, pitch=22,
       sub="pin numbers: WM8960 datasheet rev 4.2, PDF p. 4")

    section(s, 40, 640, "I2S series terminations (at STM32 end)")
    parts_row(s, 60, 670, [("R", "R30", "33R", "CODEC_BCLK_S", "CODEC_BCLK"),
                           ("R", "R31", "33R", "CODEC_LRCK_S", "CODEC_LRCK"),
                           ("R", "R32", "33R", "CODEC_MCLK_S", "CODEC_MCLK")], dx=140)
    section(s, 40, 790, "I2C pull-ups (shared with OLED)")
    parts_row(s, 60, 820, [("R", "R3", "4.7k", "+3V3", "I2C_SCL"), ("R", "R4", "4.7k", "+3V3", "I2C_SDA")], dx=140)

    section(s, 40, 940, "Codec supply decoupling")
    parts_row(s, 60, 970, [("C", "C30", "100n AVDD", "+3V3", "GND"), ("C", "C34", "10u AVDD", "+3V3", "GND"),
                           ("C", "C31", "100n DCVDD", "+3V3", "GND"), ("C", "C32", "100n DBVDD", "+3V3", "GND"),
                           ("C", "C33", "100n AVDD 2nd", "+3V3", "GND"), ("C", "C35", "10u SPKVDD", "VBAT_SW", "GND"),
                           ("C", "C36", "100n SPKVDD", "VBAT_SW", "GND")], dx=105)

    x0 = 900
    section(s, x0, 100, "Headphone outputs (WM8960 is not capless)")
    parts_row(s, x0 + 20, 130, [("CP", "C40", "220u 6.3V", "HPL_OUT", "HP_L"),
                                ("CP", "C41", "220u 6.3V", "HPR_OUT", "HP_R")], dx=150)
    section(s, x0, 250, "Microphones and bias")
    parts_row(s, x0 + 20, 280, [("C", "C38", "4.7u", "MICBIAS", "GND"), ("C", "C37", "4.7u", "VMID", "GND"),
                                ("R", "R11", "2.2k", "MICBIAS", "HS_MIC"),
                                ("C", "C39", "1u", "HS_MIC", "MIC_HS_IN"),
                                ("C", "C42", "1u", "MIC_OB", "MIC_OB_IN")], dx=100)
    ic(s, x0 + 640, 290, 110, "MK1", "SPU0410 analog MEMS",
       [(1, "VDD", "MICBIAS"), (2, "GND", "GND")], [(3, "OUT", "MIC_OB")])

    section(s, x0, 410, "Headset button sense (4-pole headsets)")
    parts_row(s, x0 + 20, 440, [("R", "R12", "10k", "HS_MIC", "HS_BTN_SENSE"),
                                ("C", "C43", "100n", "HS_BTN_SENSE", "GND")], dx=150)
    note_box(s, x0 + 340, 430, 400, [
        "Button pressed: mic shorted, HS_MIC ~ 0 V.",
        "Mic only: HS_MIC ~ 1.0-1.8 V (bias through R11).",
        "ADC thresholds (firmware): < 0.20 V = pressed;",
        "0.2-0.6 V = vol+ / vol- (Android-style headsets).",
        "Polled at 1 kHz and run through the click detector",
        "(single / double = STOP / long), same as BT keys.",
    ], color="#fff6e5")

    section(s, x0, 610, "Connectors")
    ic(s, x0 + 110, 650, 150, "J4", "3.5 mm TRRS (CTIA) + switch",
       [("T", "TIP (L)", "HP_L"), ("R1", "RING1 (R)", "HP_R"), ("R2", "RING2 (GND)", "GND"),
        ("S", "SLEEVE (MIC)", "HS_MIC"), ("D", "DET", "JACK_DETECT"), ("DC", "DET_COM", "GND")], [])
    ic(s, x0 + 470, 650, 140, "U8", "TPD4E05U06 ESD",
       [(1, "IO1", "HP_L"), (2, "IO2", "HP_R"), (4, "IO3", "HS_MIC"), (5, "IO4", "JACK_DETECT")],
       [("3,8", "GND", "GND")])
    ic(s, x0 + 110, 840, 120, "J8", "JST-SH 2p speaker",
       [(1, "1", "SPK_P"), (2, "2", "SPK_N")], [])
    s.text(x0 + 300, 870, "-> LS1 8 ohm 1 W speaker (off-board)", cls="note")
    note_box(s, x0, 930, 740, [
        "Old OMTP headsets (mic on RING2) work for audio; the mic reads as 'pressed' -> firmware",
        "detects a constant-low HS_MIC at plug-in and ignores the button input (shows 'OMTP?').",
        "3-pole headphones: HS_MIC is grounded by the sleeve -> same detection, mic disabled.",
    ], color="#fff6e5")
    s.save("schematic_audio.svg", "Audio Buddy schematic sheet 2 - wired audio")


# ----------------------------------------------------------------------------
# Sheet 3: power
# 第 3 页：电源
# ----------------------------------------------------------------------------
def sheet_power():
    s = Svg(1680, 1188)
    frame(s, "Sheet 3: Power", 3)
    ic(s, 140, 120, 150, "J5", "USB-C 16p (charge + data)",
       [("A4,B4,A9,B9", "VBUS", "VBUS"), ("A5", "CC1", "CC1"), ("B5", "CC2", "CC2"),
        ("A1,B1,A12,B12", "GND", "GND"), ("S", "SHIELD", "GND"),
        ("A6,B6", "D+", "USB_DP"), ("A7,B7", "D-", "USB_DM")], [], stub=60)
    parts_row(s, 420, 130, [("D", "D3", "SMF5.0A", "GND", "VBUS"), ("C", "C20", "4.7u", "VBUS", "GND")], dx=110)
    s.text(420, 240, "D3 drawn anode-top: cathode to VBUS, anode to GND", cls="note", size=10)
    s.text(420, 258, "CC1 / CC2 -> U10 TUSB320 (sheet 5): Rd like the old 5.1k R6/R7,", cls="note", size=10)
    s.text(420, 274, "or Rp when a keyboard / mouse is plugged in (host mode)", cls="note", size=10)

    section(s, 980, 100, "USB drive: data lines + cable sense")
    ic(s, 1110, 150, 120, "U9", "USBLC6-2SC6 (ESD)",
       [(1, "I/O1", "USB_DP"), (3, "I/O2", "USB_DM"), (5, "VBUS", "VBUS"), (2, "GND", "GND")],
       [(6, "I/O1", "USB_DP"), (4, "I/O2", "USB_DM")], stub=40)
    s.text(1000, 278, "flow-through: J5 -> U9 pin 1/3 -> pin 6/4 -> STM32 PA12/PA11", cls="note", size=10)
    s.text(1000, 294, "full speed (12 Mbit/s): short pair, no series resistors", cls="note", size=10)
    parts_row(s, 1000, 320, [("R", "R35", "33k", "VBUS", "USB_VBUS_SENSE"),
                             ("R", "R36", "82k", "USB_VBUS_SENSE", "GND")], dx=150)
    s.text(1000, 410, "USB_VBUS_SENSE -> PA8: 2.5 V when a cable gives 5 V", cls="note", size=10)

    ic(s, 300, 320, 160, "U6", "MCP73831T-2ACI/OT",
       [(4, "VDD", "VBUS"), (2, "VSS", "GND"), (5, "PROG", "CHG_PROG")],
       [(3, "VBAT", "VBAT"), (1, "STAT", "CHG_STAT")])
    parts_row(s, 620, 310, [("R", "R5", "2.0k = 500mA", "CHG_PROG", "CHG_PROG_LO"),
                            ("R", "R8", "10k", "+3V3", "CHG_STAT"),
                            ("C", "C21", "4.7u", "VBAT", "GND")], dx=130)

    s.text(620, 412, "CHG_PROG_LO -> GND through Q2 (sheet 5): open = charger off", cls="note", size=10)
    ic(s, 140, 520, 120, "J6", "JST-PH 2p battery",
       [(1, "+", "VBAT"), (2, "-", "GND")], [], stub=40)
    s.text(140, 600, "BT1: LiPo 3.7 V 1000 mAh with protection PCM", cls="note")
    ic(s, 470, 520, 130, "SW9", "slide switch SPDT",
       [(2, "COM", "VBAT")], [(1, "A", "VBAT_SW"), (3, "B", "NC")])

    ic(s, 900, 520, 150, "U2", "AP7361C-33E (1 A LDO)",
       [("", "IN", "VBAT_SW"), ("", "GND", "GND")], [("", "OUT", "+3V3")],
       sub="pin order depends on suffix: verify")
    parts_row(s, 1180, 510, [("C", "C22", "10u", "VBAT_SW", "GND"), ("C", "C23", "22u", "+3V3", "GND"),
                             ("C", "C24", "100n", "+3V3", "GND")], dx=110)

    section(s, 140, 690, "Battery voltage sense (ADC: VBAT_SW / 2)")
    parts_row(s, 160, 720, [("R", "R9", "100k", "VBAT_SW", "VBAT_SENSE"),
                            ("R", "R10", "100k", "VBAT_SENSE", "GND"),
                            ("C", "C25", "100n", "VBAT_SENSE", "GND")], dx=130)
    section(s, 620, 690, "Test points")
    parts_row(s, 640, 720, [("R", "TP1", "pad", "+3V3", ""), ("R", "TP2", "pad", "VBAT", ""),
                            ("R", "TP3", "pad", "GND", "")], dx=110)

    # power tree
    # 电源树
    x, y = 140, 860
    section(s, x, y - 10, "Power tree")
    boxes = [(x, y + 20, "USB-C 5V\n(+ USB drive)"), (x + 220, y + 20, "MCP73831\n500 mA"),
             (x + 440, y + 20, "LiPo 3.0-4.2V\n1000 mAh"), (x + 660, y + 20, "SW9\npower switch"),
             (x + 880, y - 40, "AP7361C-33\n+3V3 1 A"), (x + 880, y + 80, "VBAT_SW direct"),
             (x + 880, y + 160, "TPS61023 5 V\nhost mode only")]
    for bx, by, t in boxes:
        s.rect(bx, by, 170, 54, style="fill:#eef6ee;stroke:#2e7d32;stroke-width:1.5", rx=6)
        for i, ln in enumerate(t.split("\n")):
            s.text(bx + 85, by + 22 + i * 18, ln, anchor="middle", size=13)
    for (a, b) in [(0, 1), (1, 2), (2, 3)]:
        ax = boxes[a][0] + 170
        s.line(ax, y + 47, boxes[b][0], y + 47, extra='marker-end="url(#arr)"')
    s.line(x + 830, y + 47, x + 860, y + 47)
    s.line(x + 860, y - 13, x + 860, y + 187)
    s.line(x + 860, y + 187, x + 880, y + 187, extra='marker-end="url(#arr)"')
    s.line(x + 860, y - 13, x + 880, y - 13, extra='marker-end="url(#arr)"')
    s.line(x + 860, y + 107, x + 880, y + 107, extra='marker-end="url(#arr)"')
    s.text(x + 1060, y - 18, "STM32 ~60 mA, BT module ~6-15 mA (A2DP / HFP),", cls="note")
    s.text(x + 1060, y, "WM8960 ~10 mA, OLED ~20 mA, SD ~50 mA", cls="note")
    s.text(x + 1060, y + 102, "WM8960 speaker (SPKVDD) up to 300 mA,", cls="note")
    s.text(x + 1060, y + 120, "vibration motor ~80 mA (PWM)", cls="note")
    s.text(x + 1060, y + 180, "-> U12 0.5 A switch -> USB-C VBUS: keyboard / mouse", cls="note")
    s.text(x + 1060, y + 198, "(typ. 20-100 mA; charger off meanwhile, sheet 5)", cls="note")
    s.save("schematic_power.svg", "Audio Buddy schematic sheet 3 - power")


# ----------------------------------------------------------------------------
# Sheet 5: USB host (keyboard / mouse): USB-C role, 5 V boost, charger off
# 第 5 页：USB 主机模式（键盘/鼠标）：USB-C 角色、5 V 升压、关闭充电器
# ----------------------------------------------------------------------------
def sheet_usb_host():
    s = Svg(1680, 1188)
    frame(s, "Sheet 5: USB host (keyboard / mouse)", 5)

    section(s, 60, 100, "USB-C role: TUSB320 dual-role port (datasheet fig. 8-7, DRP in I2C mode)")
    ic(s, 200, 150, 150, "U10", "TUSB320RWBR (X2QFN-12)",
       [(1, "CC1", "CC1"), (2, "CC2", "CC2"), (4, "VBUS_DET", "TC_VBUS_DET"), (12, "VDD", "+3V3"),
        (10, "GND", "GND"), (5, "ADDR", "GND"), (3, "PORT", "NC")],
       [(8, "SCL/OUT2", "I2C_SCL"), (7, "SDA/OUT1", "I2C_SDA"), (6, "INT_N", "TC_INT"),
        (9, "ID", "TC_ID"), (11, "EN_N", "TC_EN")], stub=40)
    parts_row(s, 560, 150, [("R", "R37", "910k", "VBUS", "TC_VBUS_DET"), ("R", "R38", "200k", "+3V3", "TC_INT"),
                            ("R", "R39", "200k", "+3V3", "TC_ID"), ("C", "C66", "100n", "+3V3", "GND")], dx=95)
    for i, ln in enumerate(["ADDR to GND: I2C address 0x60 (pin table 5-1)",
                            "PORT open: dual-role port (DRP), toggles Rd / Rp",
                            "EN_N floating (pulled up inside): shutdown, Rd on CC =",
                            "  the old 5.1k sink: charging + USB drive with the MCU off",
                            "VBUS_DET needs 900k (910k 1 %); ID low = attached as DFP (host)"]):
        s.text(560, 268 + i * 16, ln, cls="note", size=10)

    section(s, 1000, 100, "5 V boost, host mode only (TPS61023 fig. 8-1)")
    ic(s, 1120, 150, 130, "U11", "TPS61023DRLR (SOT-563)",
       [(3, "VIN", "VBAT_SW"), (2, "EN", "BOOST_EN"), (4, "GND", "GND"), (1, "FB", "BOOST_FB")],
       [(5, "SW", "BOOST_SW"), (6, "VOUT", "VBOOST")], stub=40)
    parts_row(s, 1000, 300, [("L", "L1", "1u 5A+", "VBAT_SW", "BOOST_SW"), ("R", "R40", "732k", "VBOOST", "BOOST_FB"),
                             ("R", "R41", "100k", "BOOST_FB", "GND"), ("C", "C67", "10u", "VBAT_SW", "GND"),
                             ("C", "C68", "22u", "VBOOST", "GND"), ("C", "C69", "22u", "VBOOST", "GND"),
                             ("R", "R44", "100k", "BOOST_EN", "GND")], dx=88)
    s.text(1000, 400, "VOUT = 0.595 V x (1 + 732k / 100k) = 4.95 V; off = true disconnect (no VBAT on VBOOST)", cls="note", size=10)
    s.text(1000, 416, "keep SW node, L1, C68/C69 and GND return tight (datasheet layout section)", cls="note", size=10)

    section(s, 60, 500, "5 V to the port: 0.5 A power switch (STMPS2141)")
    ic(s, 200, 550, 130, "U12", "STMPS2141STR (SOT-23-5)",
       [(5, "IN", "VBOOST"), (4, "EN (low=on)", "VBUS_OUT_EN"), (2, "GND", "GND")],
       [(1, "OUT", "VBUS"), (3, "FAULT", "OTG_OC")], stub=40)
    parts_row(s, 560, 540, [("R", "R43", "100k", "+3V3", "VBUS_OUT_EN"), ("R", "R45", "10k", "+3V3", "OTG_OC"),
                            ("C", "C70", "10u", "VBUS", "GND")], dx=110)
    s.text(560, 640, "off: OUT isolated, no reverse current from a computer's VBUS (datasheet 3.4)", cls="note", size=10)
    s.text(560, 656, "FAULT low: over the 0.6-1.0 A limit or too hot -> firmware switches the 5 V off", cls="note", size=10)

    section(s, 1000, 500, "Charger off while we power the port (MCP73831: PROG open = off)")
    ic(s, 1080, 560, 110, "Q2", "AO3400A", [(1, "G", "CHG_EN_GATE")], [(3, "D", "CHG_PROG_LO"), (2, "S", "GND")], stub=40)
    ic(s, 1080, 660, 110, "Q3", "2N7002", [(1, "G", "CHG_DIS")], [(3, "D", "CHG_EN_GATE"), (2, "S", "GND")], stub=40)
    parts_row(s, 1400, 550, [("R", "R5", "2.0k", "CHG_PROG", "CHG_PROG_LO"), ("R", "R42", "100k", "VBUS", "CHG_EN_GATE"),
                             ("R", "R46", "100k", "CHG_DIS", "GND")], dx=88)
    s.text(1000, 760, "VBUS there -> R42 turns Q2 on -> R5 to GND -> charging (the default, MCU off too)", cls="note", size=10)
    s.text(1000, 776, "CHG_DIS high -> Q3 pulls Q2's gate low -> PROG open -> charger off", cls="note", size=10)

    note_box(s, 40, 820, 1130, [
        "Default (every MCU pin floating, firmware off or crashed): TUSB320 shutdown = Rd on CC, boost off, switch off, charging on.",
        "  This is exactly rev 0.1: a charger or a computer works as before (USB drive).",
        "Host mode (setting 'USB keyboard' on, firmware drv/usb_port.c): TC_EN low -> TUSB320 dual role. An OTG adapter / keyboard",
        "  shows Rd -> TUSB320 attaches as DFP -> ID low. Then CHG_DIS high, BOOST_EN high, 5 ms later VBUS_OUT_EN low: 5 V out.",
        "Never 5 V out while VBUS is already there (PA8 sense). Unplug or setting off: switch off, boost off, charger on again.",
        "Sources: docs/datasheets/ TUSB320, TPS61023, STMPS2141, MCP73831, 2N7002 datasheets; docs/usb_keyboard.md section 3.",
    ], title="How it works")
    s.save("schematic_usb_host.svg", "Audio Buddy schematic sheet 5 - USB host")


# ----------------------------------------------------------------------------
# Sheet 4: Bluetooth + UI
# 第 4 页：蓝牙 + UI
# ----------------------------------------------------------------------------
def sheet_bt_ui():
    s = Svg(1680, 1188)
    frame(s, "Sheet 4: Bluetooth, storage, user interface", 4)
    ic(s, 210, 130, 200, "U4", "FSC-BT1036C (BT 5.2, no Wi-Fi)",
       [(33, "VDD 3.3V", "+3V3"), (1, "GND", "GND"), (22, "GND", "GND"), (32, "GND", "GND"),
        (50, "GND", "GND"), (52, "GND", "GND"), (8, "RESET", "BT_RESET"), (39, "+5V", "NC"), (51, "EXT_ANT", "NC")],
       [(14, "UART_RX", "BT_UART_TX"), (13, "UART_TX", "BT_UART_RX"),
        (15, "UART_CTS", "BT_UART_RTS"), (16, "UART_RTS", "BT_UART_CTS"),
        (4, "I2S_BCLK", "BT_I2S_BCK"), (7, "I2S_WS", "BT_I2S_WS"),
        (5, "I2S_DI", "BT_I2S_TO_MOD"), (6, "I2S_DO", "BT_I2S_FROM_MOD"),
        (9, "I2S_MCLK", "NC"), (17, "LED", "NC")],
       sub="I2S slave 48 kHz; PCB antenna at board edge, keep-out on all layers")
    parts_row(s, 60, 400, [("R", "R14", "10k", "+3V3", "BT_RESET"), ("C", "C50", "10u", "+3V3", "GND"),
                           ("C", "C51", "100n", "+3V3", "GND")], dx=100)
    parts_row(s, 60, 520, [("R", "R33", "33R", "BT_I2S_BCK_S", "BT_I2S_BCK"),
                           ("R", "R34", "33R", "BT_I2S_WS_S", "BT_I2S_WS")], dx=150)
    ic(s, 440, 540, 100, "J7", "BT test 1x4",
       [(1, "GND", "GND"), (2, "mod TX", "BT_UART_RX"), (3, "mod RX", "BT_UART_TX"),
        (4, "RESET", "BT_RESET")], [])

    x0 = 760
    ic(s, x0 + 120, 120, 140, "J3", "microSD (SPI mode)",
       [(1, "DAT2", "SD_DAT2"), (2, "DAT3/CS", "SD_CS"), (3, "CMD/MOSI", "SD_MOSI"), (4, "VDD", "+3V3"),
        (5, "CLK", "SD_SCK"), (6, "VSS", "GND"), (7, "DAT0/MISO", "SD_MISO"), (8, "DAT1", "SD_DAT1")],
       [("CD", "DETECT", "SD_DETECT"), ("CDC", "DET_COM", "GND")])
    parts_row(s, x0 + 420, 120, [("R", "R16", "47k", "+3V3", "SD_CS"), ("R", "R17", "47k", "+3V3", "SD_MISO"),
                                 ("R", "R18", "47k", "+3V3", "SD_DAT1"), ("R", "R19", "47k", "+3V3", "SD_DAT2")], dx=100)
    parts_row(s, x0 + 420, 240, [("C", "C62", "100n", "+3V3", "GND"), ("C", "C63", "10u", "+3V3", "GND"),
                                 ("C", "C65", "100n OLED", "+3V3", "GND")], dx=100)
    ic(s, x0 + 120, 330, 140, "DS1", "OLED 1.3in I2C 0x3C",
       [(1, "GND", "GND"), (2, "VCC", "+3V3"), (3, "SCL", "I2C_SCL"), (4, "SDA", "I2C_SDA")], [],
       sub="check module pin order")

    section(s, 40, 690, "Buttons (active low, MCU pull-ups + 100 nF)")
    btn = [("SW1", "PLAY", "BTN_PLAY", "C53"), ("SW2", "PREV", "BTN_PREV", "C54"), ("SW3", "NEXT", "BTN_NEXT", "C55"),
           ("SW4", "PRACT", "BTN_PRACTICE", "C56"), ("SW5", "MENU", "BTN_MENU", "C57"), ("SW6", "BT", "BTN_BT", "C58")]
    for i, (sw, lab, net, c) in enumerate(btn):
        bx = 70 + i * 125
        part(s, bx, 720, "SW", sw, lab, net, "GND")
        part(s, bx + 55, 720, "C", c, "100n", "", "GND")
        s.line(bx, 720, bx + 55, 720)

    section(s, 40, 860, "Rotary encoder EC11 with push")
    ic(s, 140, 920, 110, "SW7", "EC11E (vertical)",
       [("A", "A", "ENC_A"), ("C", "C (com)", "GND"), ("B", "B", "ENC_B")],
       [("D", "SW", "ENC_SW"), ("E", "SW com", "GND")])
    parts_row(s, 430, 880, [("R", "R25", "10k", "+3V3", "ENC_A"), ("R", "R26", "10k", "+3V3", "ENC_B"),
                            ("C", "C60", "10n", "ENC_A", "GND"), ("C", "C61", "10n", "ENC_B", "GND"),
                            ("C", "C59", "100n", "ENC_SW", "GND")], dx=95)

    x1 = 960
    section(s, x1, 690, "Vibration motor (PWM 20 kHz from TIM3_CH4)")
    parts_row(s, x1 + 20, 720, [("R", "R20", "100R", "VIB_PWM", "VIB_GATE"), ("R", "R21", "100k", "VIB_GATE", "GND"),
                                ("M", "M1", "10mm ERM 3V", "VBAT_SW", "VIB_DRAIN"),
                                ("D", "D2", "1N5819HW", "VIB_DRAIN", "VBAT_SW"),
                                ("C", "C64", "10u", "VBAT_SW", "GND")], dx=110)
    ic(s, x1 + 120, 850, 100, "Q1", "AO3400A",
       [(1, "G", "VIB_GATE"), (2, "S", "GND")], [(3, "D", "VIB_DRAIN")])
    section(s, x1, 960, "Status LED (common cathode)")
    parts_row(s, x1 + 20, 990, [("R", "R22", "1k", "LED_R", "LED_R_A"), ("R", "R23", "470R", "LED_G", "LED_G_A"),
                                ("R", "R24", "470R", "LED_B", "LED_B_A")], dx=110)
    ic(s, x1 + 420, 990, 70, "D1", "RGB LED",
       [("R", "R", "LED_R_A"), ("G", "G", "LED_G_A"), ("B", "B", "LED_B_A")], [("K", "K", "GND")])
    s.save("schematic_bt_ui.svg", "Audio Buddy schematic sheet 4 - Bluetooth and UI")


# ----------------------------------------------------------------------------
# Block diagram
# 系统框图
# ----------------------------------------------------------------------------
def block_diagram():
    s = Svg(1400, 900, grid=False, bg="#fbfcfe")
    s.text(40, 50, "Audio Buddy - system block diagram", cls="title")
    s.text(40, 74, "STM32F429 runs the application (Keil MDK). FSC-BT1036C = Bluetooth-only module (no Wi-Fi), AT commands + I2S.", cls="note")

    def blk(x, y, w, h, title, lines, fill, stroke):
        s.rect(x, y, w, h, style=f"fill:{fill};stroke:{stroke};stroke-width:2", rx=10)
        s.text(x + w / 2, y + 24, title, anchor="middle", size=15, weight="bold")
        for i, ln in enumerate(lines):
            s.text(x + w / 2, y + 46 + i * 17, ln, anchor="middle", size=12, fill="#333")

    def arrow(x1, y1, x2, y2, label="", both=False, dy=-6, color="#1a1a1a"):
        ex = 'marker-end="url(#arr)"' + (' marker-start="url(#arr)"' if both else "")
        s.add(f'<line x1="{x1}" y1="{y1}" x2="{x2}" y2="{y2}" style="stroke:{color};stroke-width:2" {ex}/>')
        if label:
            s.text((x1 + x2) / 2, (y1 + y2) / 2 + dy, label, cls="halo", anchor="middle", size=11, fill="#2c4a7a")

    blue, bs = "#e8f0fe", "#1a73e8"
    green, gs = "#e6f4ea", "#188038"
    orange, os_ = "#fef3e0", "#e37400"
    purple, ps = "#f3e8fd", "#8430ce"
    grey, gr = "#f1f3f4", "#5f6368"

    blk(540, 300, 320, 220, "STM32F429VIT6", ["168 MHz Cortex-M4F + FPU", "WAV / MP3 decode (minimp3)",
        "WSOLA speed 0.5x-2.0x (pitch kept)", "Practice: log-mel + banded DTW", "UI, menus, timers, settings",
        "FatFs on microSD"], blue, bs)
    blk(1000, 140, 300, 150, "FSC-BT1036C (no Wi-Fi)", ["A2DP source (SBC), I2S in 48 kHz", "HFP audio gateway (headset mic)",
        "AVRCP target (headset keys)", "BLE transparent service (watch)"], purple, ps)
    blk(1080, 30, 220, 80, "BT headset", ["A2DP / HFP / AVRCP"], grey, gr)
    blk(1080, 330, 220, 80, "Smartwatch / phone", ["BLE remote + vibrate alerts"], grey, gr)
    blk(1000, 470, 300, 120, "WM8960 codec", ["24-bit stereo DAC/ADC", "headphone amp + 1 W speaker amp",
        "mic PGA + MICBIAS"], green, gs)
    blk(1140, 640, 160, 100, "3.5 mm TRRS", ["wired headset (CTIA)", "button + mic + detect"], grey, gr)
    blk(930, 750, 170, 70, "Speaker 8R 1W", ["prompts, beeps"], grey, gr)
    blk(930, 640, 170, 70, "Onboard mic", ["analog MEMS"], grey, gr)
    blk(100, 120, 250, 90, "microSD", ["SPI1 21 MHz, FAT32", "music, recordings, config"], orange, os_)
    blk(100, 240, 250, 80, "OLED 128x64", ["I2C1 (shared with codec)"], orange, os_)
    blk(100, 350, 250, 100, "Buttons + encoder", ["PLAY PREV NEXT PRACTICE", "MENU BT + EC11 knob"], orange, os_)
    blk(100, 480, 250, 80, "Vibration motor", ["TIM3 PWM -> AO3400"], orange, os_)
    blk(100, 590, 250, 60, "RGB LED", [], orange, os_)
    blk(100, 690, 250, 150, "Power + USB", ["USB-C: charge, drive, keyboard", "MCP73831 -> LiPo 1000 mAh",
        "AP7361C 3.3 V LDO", "VBAT/2 -> ADC"], green, gs)
    blk(540, 620, 320, 90, "Debug", ["SWD (ST-LINK / ULINK) + UART console", "BT module test pads (bt bridge)"], grey, gr)

    arrow(860, 330, 1000, 230, "I2S3 full duplex", both=True)
    arrow(860, 370, 1000, 270, "USART2 AT 115200", both=True, dy=16)
    arrow(1190, 140, 1190, 110, "", both=True)
    s.text(1200, 130, "BT Classic", size=11, fill="#2c4a7a")
    arrow(1190, 290, 1190, 330, "", both=True)
    s.text(1200, 316, "BLE", size=11, fill="#2c4a7a")
    arrow(860, 460, 1000, 520, "I2S2 full duplex + I2C", both=True)
    arrow(1220, 590, 1220, 640, "", both=True)
    arrow(1015, 640, 1015, 590, "")
    s.add('<polyline points="1115,590 1115,785 1100,785" style="fill:none;stroke:#1a1a1a;stroke-width:2" marker-end="url(#arr)"/>')
    arrow(350, 165, 540, 330, "SPI1", both=True)
    arrow(350, 280, 540, 360, "I2C1")
    arrow(350, 400, 540, 400, "GPIO / TIM4 / ADC")
    arrow(540, 440, 350, 520, "TIM3_CH4")
    arrow(540, 470, 350, 620, "GPIO")
    arrow(350, 760, 540, 500, "+3V3, VBAT sense")
    arrow(700, 520, 700, 620, "", both=True)
    s.save("block_diagram.svg", "Audio Buddy block diagram")


# ----------------------------------------------------------------------------
# PCB placement (10 px / mm)
# PCB 布局（10 px / mm）
# ----------------------------------------------------------------------------
BW, BH = 65.0, 45.0
HOLES = [(3.5, 3.5), (61.5, 3.5), (3.5, 41.5), (61.5, 41.5)]
KEEPOUT = (57.0, 11.0, 65.0, 34.0)
TOP = [  # ref, label, x, y, w, h (mm), color / 位号、标签、x、y、宽、高（mm）、颜色
    ("DS1", "OLED 1.3in (glass area)", 7, 3, 34.5, 23, "#d7e3fc"),
    ("SW7", "EC11 encoder", 44, 3, 12, 12, "#fde2c8"),
    ("SW5", "MENU", 43, 19, 6, 6, "#fde2c8"),
    ("SW6", "BT", 50, 19, 6, 6, "#fde2c8"),
    ("SW2", "PREV", 7, 31, 6, 6, "#fde2c8"),
    ("SW1", "PLAY", 17, 31, 6, 6, "#fde2c8"),
    ("SW3", "NEXT", 27, 31, 6, 6, "#fde2c8"),
    ("SW4", "PRACT", 37, 31, 6, 6, "#fde2c8"),
    ("D1", "RGB", 57.5, 6, 1.6, 1.5, "#ffd0d0"),
    ("C53-61", "debounce caps", 44, 28, 12, 3, "#eeeeee"),
]
BOT = [
    ("U1", "STM32F429 LQFP100", 20, 13, 16, 16, "#d7e3fc"),
    ("U3", "WM8960", 8, 16, 5, 5, "#d4f0dc"),
    ("U4", "FSC-BT1036C", 38.1, 15, 26.9, 13, "#eadcf8"),
    ("ANT", "antenna", 59, 15, 6, 13, "#c9b3e6"),
    ("J4", "TRRS jack", 0, 7, 12, 6, "#e0e0e0"),
    ("J5", "USB-C", 26, 0, 9, 7.5, "#e0e0e0"),
    ("U9", "ESD", 22, 3, 3, 3, "#d4f0dc"),
    ("J3", "microSD", 7, 31, 14, 14, "#e0e0e0"),
    ("J6", "BAT JST-PH", 50, 2, 6, 4.5, "#e0e0e0"),
    ("J8", "SPK", 2, 23, 4, 4, "#e0e0e0"),
    ("J1", "SWD", 23, 33, 10, 4, "#e0e0e0"),
    ("J2", "UART", 23, 39, 10, 2.5, "#e0e0e0"),
    ("J7", "BT test", 41, 38, 10.2, 2.5, "#e0e0e0"),
    ("U6", "CHG", 36.5, 2.5, 3, 3, "#d4f0dc"),
    ("U2", "LDO", 42, 1, 6.5, 7, "#d4f0dc"),
    ("U10", "CC", 26.5, 8.2, 2, 2, "#d4f0dc"),
    ("U12", "5V sw", 29.2, 8.2, 3, 3, "#d4f0dc"),
    ("Q2/3", "CHG off", 32.6, 8.2, 3, 3, "#d4f0dc"),
    ("U11 L1", "5V boost", 36.5, 6.5, 5, 6, "#d4f0dc"),
    ("Y1", "8M", 15.5, 14.5, 3.2, 2.5, "#fff2b3"),
    ("Y2", "32k", 15.5, 18.5, 3.2, 1.5, "#fff2b3"),
    ("M1", "vib motor", 34, 33, 6, 6, "#ffd0d0"),
    ("SW9", "PWR", 14, 0, 7, 3, "#e0e0e0"),
    ("MK1", "mic", 2, 17, 3.8, 3, "#d4f0dc"),
    ("C40/41", "220u", 2, 13.5, 5, 2.5, "#d4f0dc"),
]


def board_panel(s, ox, oy, items, title, sc=10):
    s.text(ox, oy - 14, title, cls="h2")
    s.rect(ox, oy, BW * sc, BH * sc, style="fill:#2f6f3e;stroke:#0d3317;stroke-width:2", rx=3 * sc)
    kx0, ky0, kx1, ky1 = KEEPOUT
    s.rect(ox + kx0 * sc, oy + ky0 * sc, (kx1 - kx0) * sc, (ky1 - ky0) * sc,
           style="fill:url(#hatch);stroke:#d93025;stroke-width:2;stroke-dasharray:6 4")
    for ref, lab, x, y, w, h, col in items:
        if ref == "ANT":
            s.rect(ox + x * sc, oy + y * sc, w * sc, h * sc, style=f"fill:{col};fill-opacity:0.6;stroke:#5b2d91;stroke-width:1.5")
            s.text(ox + (x + w / 2) * sc, oy + (y + h / 2) * sc, lab, anchor="middle", size=11, rot=-90)
            continue
        s.rect(ox + x * sc, oy + y * sc, w * sc, h * sc, style=f"fill:{col};stroke:#111;stroke-width:1.2", rx=2)
        fs = 12 if w * sc > 60 else 9
        s.text(ox + (x + w / 2) * sc, oy + (y + h / 2) * sc - (2 if h * sc > 30 else -3), ref,
               anchor="middle", size=fs, weight="bold")
        if h * sc > 30:
            s.text(ox + (x + w / 2) * sc, oy + (y + h / 2) * sc + 13, lab, anchor="middle", size=10)
    for hx, hy in HOLES:
        s.circle(ox + hx * sc, oy + hy * sc, 2.2 * sc, "fill:#c9a227;stroke:#6b5300;stroke-width:1")
        s.circle(ox + hx * sc, oy + hy * sc, 1.1 * sc, "fill:#ffffff")
    # dimensions
    # 尺寸标注
    s.line(ox, oy + BH * sc + 22, ox + BW * sc, oy + BH * sc + 22, extra='marker-end="url(#arr)" marker-start="url(#arr)"')
    s.text(ox + BW * sc / 2, oy + BH * sc + 40, "65.0 mm", anchor="middle", size=12)
    s.line(ox - 22, oy, ox - 22, oy + BH * sc, extra='marker-end="url(#arr)" marker-start="url(#arr)"')
    s.text(ox - 30, oy + BH * sc / 2, "45.0 mm", anchor="middle", size=12, rot=-90)


def pcb_placement():
    s = Svg(1560, 760, grid=False, bg="#ffffff")
    s.text(30, 40, "Audio Buddy PCB placement - 65 x 45 mm, scale 10 px = 1 mm", cls="title")
    s.text(30, 62, "Both views seen from the TOP (bottom side shown X-ray, not mirrored). Origin = top-left corner.", cls="note")
    board_panel(s, 70, 110, TOP, "TOP side (F.Cu) - UI parts + GND plane")
    board_panel(s, 840, 110, BOT, "BOTTOM side (B.Cu) - electronics + all routing")
    note_box(s, 70, 620, 1420, [
        "Red hatched = BT module antenna keep-out x 57-65 mm, y 11-34 mm: no copper on ANY layer and no other parts; only the module's antenna end sits there.",
        "Analog corner (left third, bottom side): WM8960, jack, HP caps, mic. SD, BT module and I2S clock routing stay right of x = 18 mm (crystals excepted).",
        "Crystals Y1/Y2 within 5 mm of U1 pins 12-13 / 8-9. Mounting holes M2 (2.2 mm plated, 4.4 mm pad) to GND. Corner radius 3 mm.",
        "2-layer board: the TOP copper is one GND plane around the UI pads; route everything on the BOTTOM, use top jumpers (< 10 mm) only where unavoidable.",
    ], title="Placement rules")
    s.save("pcb_top_placement.svg", "Audio Buddy PCB placement")


def pcb_stackup():
    s = Svg(900, 560, grid=False)
    s.text(30, 40, "2-layer stackup - 1.6 mm FR-4, 1 oz, ENIG", cls="title")
    layers = [("Top silkscreen / solder mask", 10, "#2e7d32"),
              ("F.Cu  UI parts + solid GND plane (35 um)", 26, "#c77c02"),
              ("Core 1.51 mm FR-4 (er 4.5)", 200, "#e9e2c4"),
              ("B.Cu  electronics + signals + power tracks + GND fill (35 um)", 26, "#c77c02"),
              ("Bottom solder mask / silkscreen", 10, "#2e7d32")]
    y = 80
    for name, h, col in layers:
        s.rect(60, y, 360, h, style=f"fill:{col};stroke:#333;stroke-width:0.8")
        s.text(440, y + h / 2 + 5, name, size=13)
        y += h + 4
    note_box(s, 60, 380, 780, [
        "F.Cu is the ground reference for every bottom-side track: keep it whole. Top jumpers only < 10 mm, never",
        "under the codec analog corner, the crystals or across the path of an I2S / MCLK track.",
        "B.Cu: GND fill between tracks, stitched to F.Cu with GND vias every ~5 mm, at every IC GND pin and along the edge.",
        "No RF traces needed: the BT module has its own PCB antenna. Keep-out on BOTH layers at the antenna.",
        "Via 0.3/0.6 mm. Default track/space 0.2/0.15 mm, Power 0.5 mm, Audio 0.25 mm.",
    ])
    s.save("pcb_stackup.svg", "Audio Buddy PCB stackup")


# ----------------------------------------------------------------------------
# Product concept and enclosure
# 产品概念图与外壳
# ----------------------------------------------------------------------------
def product_concept():
    s = Svg(1400, 860, grid=False, bg="#f6f7fb")
    s.text(40, 50, "Audio Buddy - product concept", cls="title")
    s.text(40, 74, "Pocket audio practice player: speed control without pitch change, shadowing practice with error feedback.", cls="note")
    sc = 6.0
    ox, oy = 340, 150
    W, H = 72 * sc, 52 * sc
    s.add(f'<rect x="{ox+6}" y="{oy+8}" width="{W}" height="{H}" rx="42" fill="#c8ccd6"/>')
    s.add(f'<rect x="{ox}" y="{oy}" width="{W}" height="{H}" rx="42" fill="#2b2f3a" stroke="#14161c" stroke-width="3"/>')
    s.add(f'<rect x="{ox+10}" y="{oy+10}" width="{W-20}" height="{H-20}" rx="34" fill="none" stroke="#3d4352" stroke-width="2"/>')
    # lanyard loop
    # 挂绳环
    s.add(f'<path d="M{ox+W-30},{oy+4} q 30,-40 60,-10" fill="none" stroke="#e37400" stroke-width="5"/>')
    s.text(ox + W + 36, oy - 10, "lanyard loop", size=12)
    # OLED
    # OLED 屏
    dx, dy, dw, dh = ox + 40, oy + 30, 34.5 * sc * 0.95, 128
    s.add(f'<rect x="{dx-6}" y="{dy-6}" width="{dw+12}" height="{dh+12}" rx="8" fill="#0d0f14"/>')
    s.add(f'<rect x="{dx}" y="{dy}" width="{dw}" height="{dh}" fill="#04121c"/>')
    c = "#8fe3ff"
    s.text(dx + 8, dy + 18, "03 Lesson_07.mp3", cls="mono", size=13, fill=c)
    s.text(dx + 8, dy + 40, "> 0.85x  vol 70%", cls="mono", size=16, fill=c, weight="bold")
    s.add(f'<rect x="{dx+8}" y="{dy+50}" width="{dw-16}" height="8" fill="none" stroke="{c}"/>')
    s.add(f'<rect x="{dx+8}" y="{dy+50}" width="{(dw-16)*0.42}" height="8" fill="{c}"/>')
    for fx in (0.55, 0.62, 0.71):
        s.add(f'<rect x="{dx+8+(dw-16)*fx}" y="{dy+48}" width="6" height="12" fill="#ff6b6b"/>')
    s.text(dx + 8, dy + 78, "01:12 / 02:51  A-B", cls="mono", size=12, fill=c)
    s.text(dx + 8, dy + 97, "Score 78: 3 to fix", cls="mono", size=12, fill="#ffd36b")
    s.text(dx + 8, dy + 116, "BT HFP  bat 82%", cls="mono", size=11, fill=c)
    # encoder
    # 编码器
    ex, ey = ox + W - 75, oy + 80
    s.circle(ex, ey, 36, "fill:#9aa0ac;stroke:#14161c;stroke-width:3")
    s.circle(ex, ey, 28, "fill:#b9bfcb")
    for i in range(24):
        import math
        a = i * math.pi / 12
        s.line(ex + 29 * math.cos(a), ey + 29 * math.sin(a), ex + 35 * math.cos(a), ey + 35 * math.sin(a),
               cls="", extra='style="stroke:#5f6368;stroke-width:2"')
    s.text(ex, ey + 5, "SPEED", anchor="middle", size=11, weight="bold")
    # buttons
    # 按键
    def btn(x, y, label, col="#454b5c"):
        s.add(f'<rect x="{x-20}" y="{y-14}" width="40" height="28" rx="8" fill="{col}" stroke="#101217" stroke-width="2"/>')
        s.text(x, y + 30, label, anchor="middle", size=11, fill="#2b2f3a", weight="bold")
    by = oy + H - 48
    for i, (lab, sym) in enumerate([("PREV", "|<"), ("PLAY", ">||"), ("NEXT", ">|"), ("PRACTICE", "mic")]):
        bx = ox + 70 + i * 72
        btn(bx, by, "")
        s.text(bx, by + 5, sym, anchor="middle", size=12, fill="#e8eaed", weight="bold")
    btn(ox + W - 105, oy + 150, "")
    s.text(ox + W - 105, oy + 155, "MENU", anchor="middle", size=9, fill="#e8eaed")
    btn(ox + W - 50, oy + 150, "")
    s.text(ox + W - 50, oy + 155, "BT", anchor="middle", size=11, fill="#8ab4f8", weight="bold")
    s.circle(ox + W - 40, oy + 30, 6, "fill:#34a853;stroke:#0b3d1a")
    # callouts
    # 引出标注
    def call(x1, y1, x2, y2, t):
        s.line(x1, y1, x2, y2, cls="", extra='style="stroke:#5f6368;stroke-width:1.2"')
        s.circle(x1, y1, 3, "fill:#5f6368")
        s.text(x2 + (6 if x2 > x1 else -6), y2 + 4, t, size=12, anchor="start" if x2 > x1 else "end")
    call(ox + 60, oy + 50, ox - 30, oy + 20, "1.3in OLED: track, speed, error map")
    call(ex + 30, ey - 20, ox + W + 40, oy + 40, "Speed knob 0.5x-2.0x (push: volume)")
    call(ox + W - 40, oy + 30, ox + W + 40, oy + 10, "Status LED")
    call(ox + 70, by, ox - 10, by + 60, "Click: prev phrase / double: prev file")
    call(ox + 142, by + 10, ox + 120, by + 80, "Click play/pause, double STOP, long OFF")
    call(ox + 286, by + 10, ox + 330, by + 80, "PRACTICE: shadow + compare")
    call(ox + W - 50, oy + 162, ox + W + 40, oy + 200, "BT: connect / pair / A2DP-HFP")
    call(ox + W - 105, oy + 162, ox + W + 40, oy + 240, "MENU: timers, settings, files")

    # side view
    # 侧视图
    sx, sy = 820, 640
    s.text(sx, sy - 40, "Bottom edge / left side", cls="h2")
    s.add(f'<rect x="{sx}" y="{sy}" width="{W}" height="{16*sc}" rx="20" fill="#2b2f3a"/>')
    s.add(f'<rect x="{sx+40}" y="{sy+30}" width="54" height="22" rx="10" fill="#0d0f14"/>')
    s.text(sx + 67, sy + 122, "USB-C", anchor="middle", size=11)
    s.add(f'<rect x="{sx+130}" y="{sy+36}" width="70" height="10" rx="3" fill="#0d0f14"/>')
    s.text(sx + 165, sy + 122, "microSD", anchor="middle", size=11)
    s.circle(sx + 250, sy + 41, 11, "fill:#0d0f14;stroke:#9aa0ac;stroke-width:3")
    s.text(sx + 250, sy + 122, "3.5 mm headset", anchor="middle", size=11)
    s.add(f'<rect x="{sx+300}" y="{sy+34}" width="40" height="14" rx="4" fill="#9aa0ac"/>')
    s.text(sx + 320, sy + 122, "power", anchor="middle", size=11)
    for i in range(6):
        s.circle(sx + 370 + i * 9, sy + 41, 2.5, "fill:#0d0f14")
    s.text(sx + 392, sy + 122, "mic", anchor="middle", size=11)
    note_box(s, 40, 640, 560, [
        "Size about 72 x 52 x 16 mm, 1000 mAh: about 10 h of BT playback.",
        "Speaker grille on the back, vibration motor glued to the case.",
        "Works with: Bluetooth headsets (A2DP + HFP mic),",
        "wired 3.5 mm headsets and headphones, onboard speaker/mic,",
        "smartwatch/phone remote over BLE.",
    ], title="Concept", color="#ffffff")
    s.save("product_concept.svg", "Audio Buddy product concept")


def enclosure_sketch():
    s = Svg(1300, 820, grid=False, bg="#ffffff")
    s.text(40, 50, "Enclosure sketch - 2-part shell, PC/ABS, 1.6 mm wall (dimensions in mm)", cls="title")
    sc = 7.0
    ox, oy = 100, 120
    W, H, T = 72, 52, 16

    def dim_h(x1, x2, y, t):
        s.line(x1, y, x2, y, extra='marker-end="url(#arr)" marker-start="url(#arr)"')
        s.text((x1 + x2) / 2, y - 6, t, anchor="middle", size=12)

    def dim_v(x, y1, y2, t):
        s.line(x, y1, x, y2, extra='marker-end="url(#arr)" marker-start="url(#arr)"')
        s.text(x - 8, (y1 + y2) / 2, t, anchor="middle", size=12, rot=-90)

    s.text(ox, oy - 30, "TOP VIEW (front shell)", cls="h2")
    s.rect(ox, oy, W * sc, H * sc, style="fill:#f1f3f4;stroke:#1a1a1a;stroke-width:2", rx=6 * sc)
    # cut-outs (board origin offset by 3.5 mm wall/gap)
    # 开孔（电路板原点因 3.5 mm 壁厚/间隙而偏移）
    bx, by = ox + 3.5 * sc, oy + 3.5 * sc
    s.rect(bx, by, 65 * sc, 45 * sc, style="fill:none;stroke:#888;stroke-dasharray:6 4", rx=3 * sc)
    s.text(bx + 65 * sc - 6, by + 45 * sc - 8, "PCB 65 x 45", anchor="end", size=11, fill="#666")
    s.rect(bx + 9 * sc, by + 5 * sc, 30 * sc, 15.5 * sc, style="fill:#cfe0fc;stroke:#1a73e8;stroke-width:1.5")
    s.text(bx + 24 * sc, by + 13 * sc, "OLED window 30 x 15.5", anchor="middle", size=11)
    s.circle(bx + 50 * sc, by + 9 * sc, 3.6 * sc, "fill:#fde2c8;stroke:#e37400;stroke-width:1.5")
    s.text(bx + 50 * sc, by + 9 * sc + 4, "D7.2", anchor="middle", size=10)
    for cx, cy in [(10, 34), (20, 34), (30, 34), (40, 34), (46, 22), (53, 22)]:
        s.rect(bx + (cx - 3) * sc, by + (cy - 3) * sc, 6 * sc, 6 * sc, style="fill:#fde2c8;stroke:#e37400", rx=6)
    s.circle(bx + 58.3 * sc, by + 6.75 * sc, 1.0 * sc, "fill:#ffd0d0;stroke:#d93025")
    dim_h(ox, ox + W * sc, oy + H * sc + 30, "72")
    dim_v(ox - 30, oy, oy + H * sc, "52")
    s.text(ox, oy + H * sc + 60, "Buttons: 6.2 x 6.2 cut-outs for 5.1 mm caps; encoder hole D7.2 for EC11 bushing; LED light pipe D2.", cls="note")
    s.text(ox, oy + H * sc + 78, "Corner radius 6. Snap-fit + 4 x M2x6 screws into PCB holes (bosses 4.5 OD).", cls="note")

    sx, sy = 720, 120
    s.text(sx, sy - 30, "SIDE VIEW (bottom edge)", cls="h2")
    s.rect(sx, sy, W * sc * 0.7, T * sc, style="fill:#f1f3f4;stroke:#1a1a1a;stroke-width:2", rx=4 * sc)
    k = 0.7 * sc
    for i, (x, w, h, lab) in enumerate([(10, 9.5, 3.6, "USB-C 9.5x3.6"), (22, 12, 1.6, "microSD 12x1.6"),
                         (38, 6.5, 6.5, "jack D6.5"), (49, 8, 3.5, "switch 8x3.5")]):
        s.rect(sx + x * k, sy + (T * sc - h * sc) / 2, w * k, h * sc, style="fill:#ffffff;stroke:#e37400;stroke-width:1.5", rx=3)
        s.text(sx + (x + w / 2) * k, sy + T * sc + 18 + (i % 2) * 16, lab, anchor="middle", size=10)
    dim_v(sx - 26, sy, sy + T * sc, "16")
    s.line(sx, sy + 0.45 * T * sc, sx + W * k, sy + 0.45 * T * sc, cls="", extra='style="stroke:#888;stroke-dasharray:5 4"')
    s.text(sx + W * k + 10, sy + 0.45 * T * sc + 4, "split line", size=11, fill="#666")

    sx2, sy2 = 720, 380
    s.text(sx2, sy2 - 20, "SECTION (not to scale)", cls="h2")
    rows = [("front shell 1.6", 12, "#dadce0"), ("OLED + caps 3.0", 22, "#cfe0fc"), ("PCB 1.6", 12, "#2f6f3e"),
            ("bottom parts 3.5", 26, "#eadcf8"), ("LiPo 503450 5.0", 34, "#fef3e0"),
            ("back shell + speaker 1.6", 12, "#dadce0")]
    y = sy2
    for lab, h, col in rows:
        s.rect(sx2, y, 320, h, style=f"fill:{col};stroke:#333;stroke-width:0.8")
        s.text(sx2 + 330, y + h / 2 + 4, lab, size=12)
        y += h
    note_box(s, 100, 640, 1100, [
        "Keep 10 mm around the BT module antenna (right edge, middle) free of metal: no metal screws, labels or paint there.",
        "Speaker on the back shell with a 20 x 30 grille; MEMS mic port: 1 mm hole + gasket aligned with MK1.",
        "Reset button through a 1 mm pin hole; SWD reachable after removing the back shell.",
    ], title="Notes")
    s.save("enclosure_sketch.svg", "Audio Buddy enclosure sketch")


if __name__ == "__main__":
    sheet_mcu()
    sheet_audio()
    sheet_power()
    sheet_bt_ui()
    sheet_usb_host()
    block_diagram()
    pcb_placement()
    pcb_stackup()
    product_concept()
    enclosure_sketch()
