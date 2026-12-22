#!/usr/bin/env python3
"""Generate the Altium Designer 15 import package for Audio Buddy.
为 Audio Buddy 生成 Altium Designer 15 导入包。

Reads the sources of truth (hardware/bom.csv, hardware/netlist.csv) plus
hardware/altium/pin_map.csv (pin name -> pad number, each with its
datasheet page) and writes into hardware/altium/:
读取唯一可信来源（hardware/bom.csv、hardware/netlist.csv）以及
hardware/altium/pin_map.csv（引脚名 -> 焊盘编号，每项都注明其数据手册页码），
并写入 hardware/altium/：

  AudioBuddy.NET          Protel netlist (Protel 1 format, CRLF). Brought into
                          a PcbDoc with Project >> Show Differences (Advanced
                          Mode: netlist against PCB) >> Create Engineering
                          Change Order; see hardware/altium/README.md.
  AudioBuddy_board.dxf    Board outline, mounting holes, antenna keep-out and
                          placement guide, AutoCAD R12 DXF in millimetres,
                          origin = bottom-left board corner, Y up (top view).
  footprints.csv          Every footprint name the netlist uses: package, how
                          to make it in AD15, the pads the netlist needs.
  net_classes.csv         Net class of every net (from netlist.csv).
  bom_altium.csv          BOM with one row per line of bom.csv, designators
                          comma-separated, footprint names as in the netlist.
  report.txt              What the generator checked and what it could not map.

各输出文件说明：
  AudioBuddy.NET：Protel 网表（Protel 1 格式，CRLF）。通过 Project >> Show
    Differences（高级模式：网表对比 PCB）>> Create Engineering Change Order
    导入 PcbDoc；参见 hardware/altium/README.md。
  AudioBuddy_board.dxf：板框、安装孔、天线禁布区和布局指引，AutoCAD R12 DXF，
    单位为毫米，原点 = 板子左下角，Y 轴向上（顶视图）。
  footprints.csv：网表用到的每个封装名称：封装类型、在 AD15 中如何制作、
    网表需要的焊盘。
  net_classes.csv：每个网络的网络类（来自 netlist.csv）。
  bom_altium.csv：BOM，bom.csv 的每一行对应一行，位号以逗号分隔，
    封装名称与网表中一致。
  report.txt：生成器检查了什么，以及哪些内容无法映射。

Format of the netlist, as written by Altium's own example script
"ScripterProtelNetlist.pas" (Altium Designer examples, (c) 2004 Altium,
procedures WriteComponent_Version1 / WriteNet_Version1):
    [ / designator / footprint / part type / 3 empty lines / ]
    ( / net name / DESIGNATOR-PIN lines / )
and nets with fewer than 2 pins are left out, as that script does.
网表格式与 Altium 自带示例脚本 "ScripterProtelNetlist.pas"（Altium Designer
示例，(c) 2004 Altium，过程 WriteComponent_Version1 / WriteNet_Version1）
所写的一致（格式见上）：元件块依次为位号、封装、器件类型和 3 个空行；
网络块依次为网络名和若干 DESIGNATOR-PIN 行；与该脚本一样，少于 2 个引脚的
网络会被省略。

Standard library only; works offline.
Usage:  py hardware/tools/gen_altium.py
只使用标准库；可离线运行。
用法：py hardware/tools/gen_altium.py
"""
import csv
import math
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
HW = os.path.normpath(os.path.join(HERE, ".."))
OUT = os.path.join(HW, "altium")

# Board geometry: the same numbers as gen_kicad.py and hardware/README.md
# ("PCB specification"). KiCad coordinates have Y down from the top-left
# corner; the DXF uses Y up from the bottom-left corner: y_dxf = BH - y.
# 板子几何尺寸：与 gen_kicad.py 和 hardware/README.md（"PCB specification"）
# 中的数值相同。KiCad 坐标以左上角为原点、Y 轴向下；DXF 以左下角为原点、
# Y 轴向上：y_dxf = BH - y。
BW, BH, R = 65.0, 45.0, 3.0
HOLES = [(3.5, 3.5), (61.5, 3.5), (3.5, 41.5), (61.5, 41.5)]   # M2, 2.2 mm drill, 4.4 mm pad / M2，钻孔 2.2 mm，焊盘 4.4 mm
KEEPOUT = (57.0, 11.0, 65.0, 34.0)                              # x0, y0, x1, y1 (KiCad coords) / x0, y0, x1, y1（KiCad 坐标）

# Footprint name used in the netlist for each "footprint" text of bom.csv,
# and how to make it in AD15 (IPC Compliant Footprint Wizard families as
# listed in the AD15.1 help, "IPC Compliant Footprint Wizard" page).
# Passives get a prefix per kind, because the IPC land patterns for chip
# resistors and chip capacitors differ.
# bom.csv 中每个 "footprint" 文本在网表中使用的封装名称，以及在 AD15 中如何
# 制作它（IPC Compliant Footprint Wizard 的封装系列，见 AD15.1 帮助中的
# "IPC Compliant Footprint Wizard" 页面）。无源器件按种类加前缀，因为片式电阻
# 和片式电容的 IPC 焊盘图形不同。
FOOTPRINTS = {
    "LQFP-100_14x14mm_P0.5mm": ("LQFP100_14X14_P0.5", "IPC wizard: PQFP (14 x 14 mm body, 0.5 mm pitch, 100 leads)"),
    "SOT-223-3": ("SOT223", "IPC wizard: SOT223 (3 leads + tab)"),
    "QFN-32_5x5mm_P0.5mm_EP": ("QFN32_5X5_P0.5_EP", "IPC wizard: QFN (5 x 5 mm, 0.5 mm pitch, 32 + exposed pad = pad 33)"),
    "FSC-BT1036C 13x26.9mm 52-pad stamp hole": ("FSC-BT1036C", "by hand from FSC-BT1036_datasheet.pdf (mechanical drawing, 52 stamp-hole pads)"),
    "SOT-23-5": ("SOT23-5", "IPC wizard: SOT23, 5 leads"),
    "USON-10_2.5x1mm (DQA)": ("USON10_2.5X1_DQA", "IPC wizard: SON (or by hand from TPD4E05U06 datasheet, DQA land pattern)"),
    "SOT-23-6": ("SOT23-6", "IPC wizard: SOT23, 6 leads"),
    "X2QFN-12 1.6x1.6mm (RWB)": ("X2QFN12_1.6X1.6_RWB", "by hand from TUSB320_datasheet.pdf (RWB land pattern); IPC wizard QFN as a start"),
    "SOT-563 (DRL)": ("SOT563_DRL", "IPC wizard: SOTFL, 6 leads (or TPS61023 datasheet DRL land pattern)"),
    "4-pin 2.54mm header": ("HDR1X4_2.54_OLED", "by hand: 1 x 4 header, 2.54 mm, pads named GND VCC SCL SDA in the order of YOUR OLED module"),
    "Knowles SPU0410 3.76x2.95mm bottom port": ("SPU0410LR5H", "by hand from the Knowles SPU0410LR5H-QB datasheet (not in the repo), pads named VDD OUT GND"),
    "SOT-23": ("SOT23-3", "IPC wizard: SOT23, 3 leads (1 G, 2 S, 3 D for Q1-Q3)"),
    "LED_RGB_1615 (1.6x1.5mm)": ("LED_RGB_1615", "by hand from the LED datasheet, pads named R G B K"),
    "SOD-123": ("SOD123", "from the diode datasheet land pattern (pad 1 = cathode, pad 2 = anode)"),
    "SOD-123F": ("SOD123F", "IPC wizard: SODFL (pad 1 = cathode, pad 2 = anode)"),
    "4.1x4.1mm": ("IND_4.1X4.1", "from the inductor datasheet (Cyntec HBME042A / Coilcraft XEL4030 / Wurth 74438357010 land pattern)"),
    "Crystal_SMD_3225-4Pin": ("XTAL_3225_4P", "from the crystal datasheet (3.2 x 2.5 mm, 4 pads)"),
    "Crystal_SMD_3215-2Pin": ("XTAL_3215_2P", "from the crystal datasheet (3.2 x 1.5 mm, 2 pads)"),
    "Samtec FTSH-105-01-F-DV-K (or Tag-Connect TC2030-NL pads)": ("FTSH-105-01-DV", "from the Samtec FTSH drawing (2 x 5, 1.27 mm)"),
    "PinHeader_1x04_P2.54mm (pads only)": ("HDR1X4_2.54", "by hand: 1 x 4 pads, 2.54 mm pitch"),
    "Hirose DM3AT-SF-PEJM5": ("DM3AT-SF-PEJM5", "from the Hirose DM3AT drawing; pads CD and CD_COM = the detect switch"),
    "CUI SJ-43514-SMT (or equivalent 4-pole + switch)": ("SJ-43514-SMT", "from the CUI SJ-43514 drawing; pads named TIP RING1 RING2 SLEEVE DET DET_COM"),
    "GCT USB4105-GF-A": ("USB4105-GF-A", "from the GCT USB4105 drawing (fetched by the offline kit); pads A1..B12 as on the drawing, shell pads named SHIELD"),
    "JST_PH_S2B-PH-SM4-TB": ("JST_PH_S2B-PH-SM4", "from the JST PH drawing"),
    "JST_SH_SM02B-SRSS-TB": ("JST_SH_SM02B-SRSS", "from the JST SH drawing"),
    "SW_SPST_TS-1187A": ("SW_TS-1187A", "from the switch drawing (5.1 x 5.1 mm)"),
    "RotaryEncoder_Alps_EC11E-Switch_Vertical_H20mm": ("EC11E_SW", "from the Alps EC11E drawing; pads named A B C (encoder) D E (push switch)"),
    "SW_SPST_TS-1088": ("SW_TS-1088", "from the switch drawing (3 x 4 mm)"),
    "MSK12C02": ("MSK12C02", "from the switch drawing (SPDT slide)"),
    "10x2.7mm pads + adhesive": ("MOTOR_10MM_PADS", "by hand: two solder pads for the motor leads"),
    "Tantalum case B (3528) or 1206 polymer": ("CAP_3528_POL", "IPC wizard: MOLDED, capacitor, 3528 (case B); pad 1 = positive"),
    "TestPoint_Pad_D1.0mm": ("TP_1.0MM", "by hand: one 1.0 mm round SMD pad"),
}
CHIP = {"R": "RES", "C": "CAP", "FB": "FB"}          # 0402 / 0603 / 0805 parts / 0402 / 0603 / 0805 器件
NOT_ON_BOARD = {"LS1", "BT1", "H1", "H2", "H3", "H4"}  # off-board, or holes drawn in the DXF / 不在板上，或是在 DXF 中绘制的孔


def expand(refs):
    """'C1-C7 C24' -> ['C1', ..., 'C7', 'C24']"""
    out = []
    for tok in refs.split():
        m = re.fullmatch(r"([A-Z]+)(\d+)-([A-Z]+)(\d+)", tok)
        if m:
            out += [f"{m.group(1)}{i}" for i in range(int(m.group(2)), int(m.group(4)) + 1)]
        else:
            out.append(tok)
    return out


def footprint_name(ref, fp):
    if fp in FOOTPRINTS:
        return FOOTPRINTS[fp]
    if fp in ("0402", "0603", "0805"):
        kind = re.match(r"[A-Z]+", ref).group(0)
        return (f"{CHIP[kind]}_{fp}", f"IPC wizard: CHIP, {'resistor' if kind == 'R' else 'capacitor' if kind == 'C' else 'inductor/ferrite'} {fp}")
    raise SystemExit(f"no Altium footprint name for {ref}: {fp!r} (add it to FOOTPRINTS)")


def load():
    parts = {}
    for row in csv.DictReader(open(os.path.join(HW, "bom.csv"), encoding="utf-8")):
        for ref in expand(row["reference"]):
            if ref in NOT_ON_BOARD:
                continue
            name, how = footprint_name(ref, row["footprint"])
            parts[ref] = {"fp": name, "how": how, "bom_fp": row["footprint"], "value": row["value"],
                          "mpn": row["manufacturer_part"], "side": row["side"], "line": row["reference"]}
    nets = []
    for row in csv.DictReader(open(os.path.join(HW, "netlist.csv"), encoding="utf-8")):
        if row["net"] == "NC":
            continue
        pins = []
        for tok in row["nodes"].split():
            m = re.fullmatch(r"([A-Z]+\d+)\.([^()]+)(?:\(.*\))?", tok)
            if not m:
                raise SystemExit(f"cannot read node {tok!r} in net {row['net']}")
            pins.append(m.groups())
        nets.append((row["net"], row["net_class"], pins))
    pmap = {}
    for row in csv.DictReader(open(os.path.join(OUT, "pin_map.csv"), encoding="utf-8")):
        pmap[(row["ref"], row["pin_name"])] = row["pad"].split()
    return parts, nets, pmap


def write_netlist(parts, nets, pmap, rep):
    lines = []
    for ref in sorted(parts, key=lambda r: (re.match(r"[A-Z]+", r).group(0), int(re.sub(r"\D", "", r)))):
        p = parts[ref]
        lines += ["[", ref, p["fp"], p["value"], "", "", "", "]"]
    used_map, pads_of = set(), {}
    for net, _, pins in nets:
        out = []
        for ref, pin in pins:
            if ref not in parts:
                raise SystemExit(f"net {net}: {ref} is not in bom.csv")
            pads = pmap.get((ref, pin))
            if pads:
                used_map.add((ref, pin))
            elif not re.fullmatch(r"\d+", pin):
                pads = [pin]                      # named pad: the footprint must use this designator / 命名焊盘：封装必须使用这个焊盘标识
                if "-" in pin or "+" in pin:
                    raise SystemExit(f"{ref}.{pin}: '+'/'-' pad names clash with the DESIGNATOR-PIN syntax; map it in pin_map.csv")
            else:
                pads = [pin]
            for pad in pads:
                out.append(f"{ref}-{pad}")
                pads_of.setdefault(parts[ref]["fp"], set()).add(pad)
        if len(out) < 2:
            rep.append(f"net {net}: only {len(out)} pin, left out of the netlist (as Altium's netlister does)")
            continue
        lines += ["(", net] + out + [")"]
    for k in pmap:
        if k not in used_map:
            rep.append(f"pin_map.csv entry {k[0]}.{k[1]} is not used by any net (check the netlist)")
    with open(os.path.join(OUT, "AudioBuddy.NET"), "w", encoding="ascii", newline="\r\n") as f:
        f.write("\n".join(lines) + "\n")
    return pads_of


def write_footprints(parts, pads_of):
    rows = {}
    for ref, p in parts.items():
        r = rows.setdefault(p["fp"], {"how": p["how"], "bom": p["bom_fp"], "refs": []})
        r["refs"].append(ref)
    with open(os.path.join(OUT, "footprints.csv"), "w", encoding="utf-8", newline="") as f:
        w = csv.writer(f)
        w.writerow(["footprint", "bom_package", "how_to_make_in_AD15", "pads_the_netlist_uses", "named_pads", "used_by"])
        for fp in sorted(rows):
            pads = sorted(pads_of.get(fp, ()), key=lambda s: (not s.isdigit(), int(s) if s.isdigit() else 0, s))
            named = [x for x in pads if not x.isdigit()]
            w.writerow([fp, rows[fp]["bom"], rows[fp]["how"], " ".join(pads), " ".join(named), " ".join(sorted(rows[fp]["refs"]))])
    return len(rows)


def write_classes(nets):
    with open(os.path.join(OUT, "net_classes.csv"), "w", encoding="utf-8", newline="") as f:
        w = csv.writer(f)
        w.writerow(["net_class", "net"])
        for net, cls, pins in sorted(nets, key=lambda n: (n[1], n[0])):
            w.writerow([cls, net])


def write_bom(parts):
    lines = {}
    for ref, p in parts.items():
        lines.setdefault(p["line"], []).append(ref)
    with open(os.path.join(OUT, "bom_altium.csv"), "w", encoding="utf-8", newline="") as f:
        w = csv.writer(f)
        w.writerow(["Designator", "Quantity", "Comment", "Footprint", "Manufacturer Part", "Side"])
        for line in sorted(lines, key=lambda s: (re.match(r"[A-Z]+", s).group(0), int(re.search(r"\d+", s).group(0)))):
            refs = lines[line]
            p = parts[refs[0]]
            w.writerow([", ".join(refs), len(refs), p["value"], p["fp"], p["mpn"], p["side"]])


# ---------------------------------------------------------------- DXF (R12)
class Dxf:
    """Minimal AutoCAD R12 (AC1009) ASCII DXF writer: LINE, ARC, CIRCLE, TEXT.
    最小化的 AutoCAD R12（AC1009）ASCII DXF 写入器：支持 LINE、ARC、CIRCLE、TEXT。"""
    def __init__(self):
        self.layers, self.ents, self.count = {}, [], 0

    def layer(self, name, color):
        self.layers[name] = color

    def _g(self, *pairs):
        self.count += 1                                     # one entity per call / 每次调用一个图元
        for code, val in pairs:
            self.ents.append(f"{code:>3}\n{val}")

    def line(self, layer, x1, y1, x2, y2):
        self._g((0, "LINE"), (8, layer), (10, f"{x1:.4f}"), (20, f"{y1:.4f}"), (30, "0.0"),
                (11, f"{x2:.4f}"), (21, f"{y2:.4f}"), (31, "0.0"))

    def arc(self, layer, cx, cy, r, a0, a1):          # degrees, counter-clockwise from a0 to a1 / 单位为度，从 a0 逆时针到 a1
        self._g((0, "ARC"), (8, layer), (10, f"{cx:.4f}"), (20, f"{cy:.4f}"), (30, "0.0"),
                (40, f"{r:.4f}"), (50, f"{a0:.4f}"), (51, f"{a1:.4f}"))

    def circle(self, layer, cx, cy, r):
        self._g((0, "CIRCLE"), (8, layer), (10, f"{cx:.4f}"), (20, f"{cy:.4f}"), (30, "0.0"), (40, f"{r:.4f}"))

    def rect(self, layer, x0, y0, x1, y1):
        for a, b, c, d in ((x0, y0, x1, y0), (x1, y0, x1, y1), (x1, y1, x0, y1), (x0, y1, x0, y0)):
            self.line(layer, a, b, c, d)

    def text(self, layer, x, y, h, s):
        self._g((0, "TEXT"), (8, layer), (10, f"{x:.4f}"), (20, f"{y:.4f}"), (30, "0.0"), (40, f"{h:.4f}"),
                (1, s.encode("ascii", "replace").decode()))

    def save(self, path):
        o = ["  0\nSECTION", "  2\nHEADER", "  9\n$ACADVER", "  1\nAC1009",
             "  9\n$EXTMIN", " 10\n-5.0", " 20\n-20.0", " 30\n0.0",
             "  9\n$EXTMAX", " 10\n75.0", " 20\n50.0", " 30\n0.0", "  0\nENDSEC",
             "  0\nSECTION", "  2\nTABLES",
             "  0\nTABLE", "  2\nLTYPE", " 70\n1",
             "  0\nLTYPE", "  2\nCONTINUOUS", " 70\n0", "  3\nSolid line", " 72\n65", " 73\n0", " 40\n0.0",
             "  0\nENDTAB",
             "  0\nTABLE", "  2\nLAYER", f" 70\n{len(self.layers)}"]
        for name, col in self.layers.items():
            o += ["  0\nLAYER", f"  2\n{name}", " 70\n0", f" 62\n{col}", "  6\nCONTINUOUS"]
        o += ["  0\nENDTAB", "  0\nENDSEC", "  0\nSECTION", "  2\nBLOCKS", "  0\nENDSEC",
              "  0\nSECTION", "  2\nENTITIES"] + self.ents + ["  0\nENDSEC", "  0\nEOF"]
        with open(path, "w", encoding="ascii", newline="\r\n") as f:
            f.write("\n".join(o) + "\n")


def zones():
    """Placement guide rectangles, taken from gen_kicad.py so both stay equal.
    布局指引矩形，取自 gen_kicad.py，使两者保持一致。"""
    src = open(os.path.join(HERE, "gen_kicad.py"), encoding="utf-8").read()
    block = src[src.index("ZONES = ["):src.index("]\n", src.index("ZONES = ["))]
    return [(lab, float(x), float(y), float(w), float(h), layer)
            for lab, x, y, w, h, layer in re.findall(r'\("([^"]+)",\s*([\d.]+),\s*([\d.]+),\s*([\d.]+),\s*([\d.]+),\s*"([^"]+)"\)', block)]


def write_dxf():
    d = Dxf()
    d.layer("0", 7)                                     # the standard layer every DXF has / 每个 DXF 都有的标准图层
    d.layer("BOARD_OUTLINE", 7)
    d.layer("MOUNTING_HOLES", 3)
    d.layer("ANTENNA_KEEPOUT", 1)
    d.layer("PLACE_TOP", 5)
    d.layer("PLACE_BOTTOM", 6)
    d.layer("NOTES", 8)
    # outline: 4 lines + 4 corner arcs sharing exact end points, closed
    # 板框：4 条直线 + 4 段圆角弧，端点精确重合，形成闭合轮廓
    d.line("BOARD_OUTLINE", R, 0, BW - R, 0)
    d.arc("BOARD_OUTLINE", BW - R, R, R, 270, 360)
    d.line("BOARD_OUTLINE", BW, R, BW, BH - R)
    d.arc("BOARD_OUTLINE", BW - R, BH - R, R, 0, 90)
    d.line("BOARD_OUTLINE", BW - R, BH, R, BH)
    d.arc("BOARD_OUTLINE", R, BH - R, R, 90, 180)
    d.line("BOARD_OUTLINE", 0, BH - R, 0, R)
    d.arc("BOARD_OUTLINE", R, R, R, 180, 270)
    for x, y in HOLES:
        d.circle("MOUNTING_HOLES", x, BH - y, 1.1)        # 2.2 mm drill / 钻孔 2.2 mm
        d.circle("MOUNTING_HOLES", x, BH - y, 2.2)        # 4.4 mm pad / 焊盘 4.4 mm
    x0, y0, x1, y1 = KEEPOUT
    d.rect("ANTENNA_KEEPOUT", x0, BH - y1, x1, BH - y0)
    d.text("ANTENNA_KEEPOUT", x0 + 0.5, BH - y0 - 2.0, 0.8, "BT ANTENNA")
    d.text("ANTENNA_KEEPOUT", x0 + 0.5, BH - y0 - 3.2, 0.8, "KEEP-OUT")
    for lab, x, y, w, h, layer in zones():
        lay = "PLACE_TOP" if layer == "Dwgs.User" else "PLACE_BOTTOM"
        d.rect(lay, x, BH - (y + h), x + w, BH - y)
        d.text(lay, x + 0.4, BH - y - 1.2, 0.8, lab)
    notes = ["AUDIO BUDDY rev 0.3 - 65 x 45 mm, R3 corners, units mm, origin = bottom-left corner, top view",
             "BOARD_OUTLINE -> Mechanical 1, then Design > Board Shape > Define from selected objects",
             "MOUNTING_HOLES: 2.2 mm drill / 4.4 mm pad, GND.  ANTENNA_KEEPOUT: no copper on any layer",
             "PLACE_TOP = top side (UI parts), PLACE_BOTTOM = bottom side (electronics), as seen from the top",
             "Source of truth: hardware/netlist.csv, bom.csv, pinout.csv; see hardware/altium/README.md"]
    for i, t in enumerate(notes):
        d.text("NOTES", 0, -4 - i * 2.2, 1.0, t)
    d.save(os.path.join(OUT, "AudioBuddy_board.dxf"))
    return d.count


def main():
    os.makedirs(OUT, exist_ok=True)
    rep = []
    parts, nets, pmap = load()
    pads_of = write_netlist(parts, nets, pmap, rep)
    nfp = write_footprints(parts, pads_of)
    write_classes(nets)
    write_bom(parts)
    nent = write_dxf()
    named = sorted(f"{fp}: {' '.join(sorted(p for p in pads if not p.isdigit()))}"
                   for fp, pads in pads_of.items() if any(not p.isdigit() for p in pads))
    head = [f"Audio Buddy Altium package: {len(parts)} parts, {len(nets)} nets, {nfp} footprints, {nent} DXF entities",
            f"pin_map.csv: {len(pmap)} pin names mapped to pad numbers",
            "", "Footprints whose pads must carry these NAMES as pad designators:"] + ["  " + x for x in named] + ["", "Notes:"]
    with open(os.path.join(OUT, "report.txt"), "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(head + ["  " + r for r in rep] + [""]))
    print("\n".join(head + ["  " + r for r in rep]))
    print("wrote", OUT)


if __name__ == "__main__":
    sys.exit(main())
