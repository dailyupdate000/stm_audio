#!/usr/bin/env python3
"""Generate the INITIAL KiCad 8 starter project for Audio Buddy.
为 Audio Buddy 生成初始（INITIAL）的 KiCad 8 起步工程。

WARNING: this overwrites hardware/kicad/AudioBuddy.*. Run it only to recreate the
starter (board outline, stackup, mounting holes, keep-out, placement notes).
Once you edit the board or schematic in KiCad, do not run it again.

警告：这会覆盖 hardware/kicad/AudioBuddy.*。只在需要重新创建起步工程
（板框、层叠结构、安装孔、禁布区、布局说明）时运行它。
一旦你在 KiCad 中编辑过 PCB 或原理图，就不要再运行它。

Usage:  py hardware/tools/gen_kicad.py [--force]
用法：  py hardware/tools/gen_kicad.py [--force]
"""
import json
import os
import sys
import uuid

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.normpath(os.path.join(HERE, "..", "kicad"))
NS = uuid.UUID("7a6d0000-5b3f-4c2a-9a8e-41c2d0a1b000")
DATE = "2026-12-22"
OX, OY = 100.0, 80.0          # board origin on the KiCad page (mm) / 电路板在 KiCad 页面上的原点（mm）
BW, BH, R = 65.0, 45.0, 3.0   # board size and corner radius / 电路板尺寸和圆角半径
HOLES = [(3.5, 3.5), (61.5, 3.5), (3.5, 41.5), (61.5, 41.5)]
KEEPOUT = (57.0, 11.0, 65.0, 34.0)

_n = 0


def uid():
    global _n
    _n += 1
    return str(uuid.uuid5(NS, f"audio-buddy-{_n}"))


def q(s):
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


def P(x, y):
    return f"{OX + x:.4f} {OY + y:.4f}"


# (zone label, x, y, w, h, layer) - placement guide rectangles (mm, board coords)
# （区域标签, x, y, w, h, 层）—— 布局指引矩形（mm，电路板坐标）
ZONES = [
    ("DS1 OLED", 7, 3, 34.5, 23, "Dwgs.User"), ("SW7 EC11", 44, 3, 12, 12, "Dwgs.User"),
    ("SW5 MENU", 43, 19, 6, 6, "Dwgs.User"), ("SW6 BT", 50, 19, 6, 6, "Dwgs.User"),
    ("SW2 PREV", 7, 31, 6, 6, "Dwgs.User"), ("SW1 PLAY", 17, 31, 6, 6, "Dwgs.User"),
    ("SW3 NEXT", 27, 31, 6, 6, "Dwgs.User"), ("SW4 PRACT", 37, 31, 6, 6, "Dwgs.User"),
    ("D1", 57.5, 6, 1.6, 1.5, "Dwgs.User"),
    ("U1 STM32 (bottom)", 20, 13, 16, 16, "Cmts.User"), ("U3 WM8960 (bottom)", 8, 16, 5, 5, "Cmts.User"),
    ("U4 FSC-BT1036C (bottom)", 38.1, 15, 26.9, 13, "Cmts.User"), ("J4 TRRS (bottom)", 0, 7, 12, 6, "Cmts.User"),
    ("J5 USB-C (bottom)", 26, 0, 9, 7.5, "Cmts.User"), ("U9 USB ESD", 22, 3, 3, 3, "Cmts.User"), ("J3 microSD (bottom)", 7, 31, 14, 14, "Cmts.User"),
    ("J6 BAT (bottom)", 50, 2, 6, 4.5, "Cmts.User"), ("U2 LDO (bottom)", 42, 1, 6.5, 7, "Cmts.User"),
    ("U6 CHG", 36.5, 2.5, 3, 3, "Cmts.User"), ("Y1", 15.5, 14.5, 3.2, 2.5, "Cmts.User"),
    ("U10 TUSB320", 26.5, 8.2, 2, 2, "Cmts.User"), ("U12 5V SW", 29.2, 8.2, 3, 3, "Cmts.User"),
    ("Q2 Q3 CHG OFF", 32.6, 8.2, 3, 3, "Cmts.User"), ("U11 L1 5V BOOST", 36.5, 6.5, 5, 6, "Cmts.User"),
    ("Y2", 15.5, 18.5, 3.2, 1.5, "Cmts.User"), ("J1 SWD", 23, 33, 10, 4, "Cmts.User"),
    ("J2 UART", 23, 39, 10, 2.5, "Cmts.User"), ("J7 BT test", 41, 38, 10.2, 2.5, "Cmts.User"),
    ("M1 vib", 34, 33, 6, 6, "Cmts.User"), ("SW9 PWR", 14, 0, 7, 3, "Cmts.User"),
]


def gen_pcb():
    o = []
    a = o.append
    a('(kicad_pcb')
    a('  (version 20240108)')
    a('  (generator "pcbnew")')
    a('  (generator_version "8.0")')
    a('  (general (thickness 1.6) (legacy_teardrops no))')
    a('  (paper "A4")')
    a(f'  (title_block (title "Audio Buddy main board") (date {q(DATE)}) (rev "0.3")'
      ' (company "Audio Buddy project")'
      ' (comment 1 "STARTER: outline, stackup, holes, keep-out, placement guide only")'
      ' (comment 2 "Capture schematic from hardware/netlist.csv, then import netlist and route"))')
    a('  (layers')
    # 2-layer board: F.Cu = UI parts + GND plane (mixed), B.Cu = electronics + signals
    # 双层板：F.Cu = UI 元件 + GND 平面（混合），B.Cu = 电子元件 + 信号
    for ln in ['(0 "F.Cu" mixed)', '(31 "B.Cu" signal)',
               '(32 "B.Adhes" user "B.Adhesive")', '(33 "F.Adhes" user "F.Adhesive")',
               '(34 "B.Paste" user)', '(35 "F.Paste" user)',
               '(36 "B.SilkS" user "B.Silkscreen")', '(37 "F.SilkS" user "F.Silkscreen")',
               '(38 "B.Mask" user)', '(39 "F.Mask" user)',
               '(40 "Dwgs.User" user "User.Drawings")', '(41 "Cmts.User" user "User.Comments")',
               '(42 "Eco1.User" user "User.Eco1")', '(43 "Eco2.User" user "User.Eco2")',
               '(44 "Edge.Cuts" user)', '(45 "Margin" user)',
               '(46 "B.CrtYd" user "B.Courtyard")', '(47 "F.CrtYd" user "F.Courtyard")',
               '(48 "B.Fab" user)', '(49 "F.Fab" user)']:
        a('    ' + ln)
    a('  )')
    a('  (setup')
    a('    (stackup')
    a('      (layer "F.SilkS" (type "Top Silk Screen"))')
    a('      (layer "F.Paste" (type "Top Solder Paste"))')
    a('      (layer "F.Mask" (type "Top Solder Mask") (thickness 0.01))')
    a('      (layer "F.Cu" (type "copper") (thickness 0.035))')
    a('      (layer "dielectric 1" (type "core") (thickness 1.51) (material "FR4") (epsilon_r 4.5) (loss_tangent 0.02))')
    a('      (layer "B.Cu" (type "copper") (thickness 0.035))')
    a('      (layer "B.Mask" (type "Bottom Solder Mask") (thickness 0.01))')
    a('      (layer "B.Paste" (type "Bottom Solder Paste"))')
    a('      (layer "B.SilkS" (type "Bottom Silk Screen"))')
    a('      (copper_finish "ENIG")')
    a('      (dielectric_constraints no)')
    a('    )')
    a('    (pad_to_mask_clearance 0)')
    a('    (allow_soldermask_bridges_in_footprints no)')
    a('  )')
    a('  (net 0 "")')
    a('  (net 1 "GND")')

    # Mounting holes
    # 安装孔
    for i, (hx, hy) in enumerate(HOLES, 1):
        a('  (footprint "MountingHole:MountingHole_2.2mm_M2_Pad"')
        a('    (layer "F.Cu")')
        a(f'    (uuid {q(uid())})')
        a(f'    (at {P(hx, hy)})')
        a('    (descr "Mounting Hole 2.2mm, M2, plated, connected to GND")')
        a(f'    (property "Reference" "H{i}" (at 0 -3.2 0) (layer "F.SilkS") (uuid {q(uid())})'
          ' (effects (font (size 1 1) (thickness 0.15))))')
        a(f'    (property "Value" "MountingHole_M2" (at 0 3.2 0) (layer "F.Fab") (uuid {q(uid())})'
          ' (effects (font (size 1 1) (thickness 0.15))))')
        a('    (attr exclude_from_pos_files exclude_from_bom)')
        a(f'    (fp_circle (center 0 0) (end 2.2 0) (stroke (width 0.15) (type solid)) (fill none)'
          f' (layer "Cmts.User") (uuid {q(uid())}))')
        a(f'    (fp_circle (center 0 0) (end 2.45 0) (stroke (width 0.05) (type solid)) (fill none)'
          f' (layer "F.CrtYd") (uuid {q(uid())}))')
        a(f'    (pad "1" thru_hole circle (at 0 0) (size 4.4 4.4) (drill 2.2) (layers "*.Cu" "*.Mask")'
          f' (remove_unused_layers no) (net 1 "GND") (uuid {q(uid())}))')
        a('  )')

    # Board outline with rounded corners
    # 带圆角的板框
    def line(x1, y1, x2, y2, layer="Edge.Cuts", w=0.1, typ="default"):
        a(f'  (gr_line (start {P(x1, y1)}) (end {P(x2, y2)}) (stroke (width {w}) (type {typ}))'
          f' (layer {q(layer)}) (uuid {q(uid())}))')

    def arc(sx, sy, mx, my, ex, ey):
        a(f'  (gr_arc (start {P(sx, sy)}) (mid {P(mx, my)}) (end {P(ex, ey)}) (stroke (width 0.1) (type default))'
          f' (layer "Edge.Cuts") (uuid {q(uid())}))')

    k = R * (1 - 0.70710678)
    line(R, 0, BW - R, 0)
    line(BW, R, BW, BH - R)
    line(BW - R, BH, R, BH)
    line(0, BH - R, 0, R)
    arc(0, R, k, k, R, 0)
    arc(BW - R, 0, BW - k, k, BW, R)
    arc(BW, BH - R, BW - k, BH - k, BW - R, BH)
    arc(R, BH, k, BH - k, 0, BH - R)

    # Bluetooth module antenna keep-out rule area (all copper layers)
    # 蓝牙模块天线禁布规则区（所有铜层）
    x0, y0, x1, y1 = KEEPOUT
    a('  (zone (net 0) (net_name "") (layers "F.Cu" "B.Cu")')
    a(f'    (uuid {q(uid())})')
    a('    (name "BT_ANTENNA_KEEPOUT")')
    a('    (hatch edge 0.5)')
    a('    (connect_pads (clearance 0))')
    a('    (min_thickness 0.25) (filled_areas_thickness no)')
    a('    (keepout (tracks not_allowed) (vias not_allowed) (pads not_allowed) (copperpour not_allowed) (footprints allowed))')
    a('    (fill (thermal_gap 0.5) (thermal_bridge_width 0.5))')
    a(f'    (polygon (pts (xy {P(x0, y0)}) (xy {P(x1, y0)}) (xy {P(x1, y1)}) (xy {P(x0, y1)})))')
    a('  )')

    # GND pours. F.Cu: the main ground plane (whole board; UI pads and the few
    # short jumpers cut small holes in it). B.Cu: ground fill between the parts
    # and tracks, priority 0 so tracks always win. Both are left unfilled here:
    # press B in KiCad to fill. The keep-out above removes copper at the antenna.
    # GND 铺铜。F.Cu：主地平面（整板；UI 焊盘和少量短跳线会在其上开小孔）。
    # B.Cu：元件和走线之间的地填充，优先级 0，因此走线总是优先。两者在这里
    # 都保持未填充状态：在 KiCad 中按 B 进行填充。上面的禁布区会去掉天线处的铜。
    for zname, zlayer in (("GND_TOP_PLANE", "F.Cu"), ("GND_BOTTOM_FILL", "B.Cu")):
        a(f'  (zone (net 1) (net_name "GND") (layer {q(zlayer)})')
        a(f'    (uuid {q(uid())})')
        a(f'    (name {q(zname)})')
        a('    (hatch edge 0.5)')
        a('    (priority 0)')
        a('    (connect_pads (clearance 0.25))')
        a('    (min_thickness 0.25) (filled_areas_thickness no)')
        a('    (fill (thermal_gap 0.3) (thermal_bridge_width 0.4) (island_removal_mode 1)'
          ' (island_area_min 4))')
        a(f'    (polygon (pts (xy {P(0, 0)}) (xy {P(BW, 0)}) (xy {P(BW, BH)}) (xy {P(0, BH)})))')
        a('  )')

    # Placement guide
    # 布局指引
    for label, x, y, w, h, layer in ZONES:
        a(f'  (gr_rect (start {P(x, y)}) (end {P(x + w, y + h)}) (stroke (width 0.1) (type dash)) (fill none)'
          f' (layer {q(layer)}) (uuid {q(uid())}))')
        a(f'  (gr_text {q(label)} (at {P(x + 0.4, y + 1.2)} 0) (layer {q(layer)}) (uuid {q(uid())})'
          ' (effects (font (size 0.8 0.8) (thickness 0.12)) (justify left bottom)))')

    notes = [
        "AUDIO BUDDY STARTER BOARD - NOT ROUTED, NOT FOR FAB",
        "Dwgs.User = TOP side (UI) placement, Cmts.User = BOTTOM side (electronics) placement",
        "Red rule area = BT module antenna keep-out: no copper on any layer",
        "2 LAYERS: F.Cu = UI parts + solid GND plane (jumpers < 10 mm only), B.Cu = parts + signals + power",
        "1.6 mm FR-4, 1 oz both sides, ENIG. Stitch GND vias every 5 mm and around U4 / the board edge",
        "Source of truth: hardware/pinout.csv + hardware/netlist.csv; see hardware/README.md",
    ]
    for i, t in enumerate(notes):
        a(f'  (gr_text {q(t)} (at {P(0, BH + 6 + i * 2.2)} 0) (layer "Cmts.User") (uuid {q(uid())})'
          ' (effects (font (size 1.2 1.2) (thickness 0.15)) (justify left bottom)))')
    a(')')
    return "\n".join(o) + "\n"


def gen_sch(root_uuid):
    o = []
    a = o.append
    a('(kicad_sch')
    a('  (version 20231120)')
    a('  (generator "eeschema")')
    a('  (generator_version "8.0")')
    a(f'  (uuid {q(root_uuid)})')
    a('  (paper "A3")')
    a(f'  (title_block (title "Audio Buddy") (date {q(DATE)}) (rev "0.3") (company "Audio Buddy project")'
      ' (comment 1 "Schematic capture TODO: enter symbols from hardware/netlist.csv")'
      ' (comment 2 "Reference drawings: hardware/drawings/schematic_*.svg"))')
    a('  (lib_symbols)')
    text = [
        ("AUDIO BUDDY - SCHEMATIC CAPTURE STARTER", 4),
        ("This sheet is intentionally empty. The design of record is:", 2.2),
        ("  hardware/pinout.csv     STM32 pin map (source of truth)", 2),
        ("  hardware/netlist.csv    every net with REF.PIN nodes", 2),
        ("  hardware/bom.csv        parts and footprints", 2),
        ("Reference drawings (open in a browser):", 2.2),
        ("  drawings/schematic_mcu.svg     sheet 1 MCU core", 2),
        ("  drawings/schematic_audio.svg   sheet 2 WM8960 + TRRS + speaker + mic", 2),
        ("  drawings/schematic_power.svg   sheet 3 USB-C, charger, LiPo, LDO", 2),
        ("  drawings/schematic_bt_ui.svg   sheet 4 BT module, microSD, OLED, buttons, vibration", 2),
        ("Suggested hierarchy: 4 sub-sheets matching the drawings, global labels = net names.", 2.2),
        ("Verify WM8960, AP7361C, USB-C and OLED pinouts against current datasheets.", 2.2),
    ]
    y = 40.0
    for t, sz in text:
        a(f'  (text {q(t)} (exclude_from_sim no) (at 30 {y:.2f} 0)'
          f' (effects (font (size {sz} {sz})) (justify left bottom)) (uuid {q(uid())}))')
        y += sz * 2.6
    a('  (sheet_instances (path "/" (page "1")))')
    a(')')
    return "\n".join(o) + "\n"


def gen_pro(root_uuid):
    def nc(name, track, clear, prio):
        return {"name": name, "clearance": clear, "track_width": track, "via_diameter": 0.6,
                "via_drill": 0.3, "microvia_diameter": 0.3, "microvia_drill": 0.1,
                "diff_pair_width": 0.2, "diff_pair_gap": 0.25, "diff_pair_via_gap": 0.25,
                "wire_width": 6, "bus_width": 12, "line_style": 0,
                "pcb_color": "rgba(0, 0, 0, 0.000)", "schematic_color": "rgba(0, 0, 0, 0.000)",
                "priority": prio}
    patterns = []
    for n in ["VBUS", "VBAT", "VBAT_SW", "+3V3", "+3V3A", "GND", "VIB_DRAIN", "VBOOST", "BOOST_SW"]:
        patterns.append({"netclass": "Power", "pattern": n})
    for n in ["HP_L", "HP_R", "HPL_OUT", "HPR_OUT", "HS_MIC", "MIC_*", "SPK_P", "SPK_N", "VMID", "MICBIAS"]:
        patterns.append({"netclass": "Audio", "pattern": n})
    for n in ["CODEC_*", "BT_I2S_*"]:
        patterns.append({"netclass": "I2S", "pattern": n})
    for n in ["USB_DP", "USB_DM"]:
        patterns.append({"netclass": "USB", "pattern": n})
    pro = {
        "board": {"design_settings": {"defaults": {"board_outline_line_width": 0.1},
                                      "rules": {"min_clearance": 0.15, "min_track_width": 0.15,
                                                "min_via_diameter": 0.5, "min_through_hole_diameter": 0.3}}},
        "meta": {"filename": "AudioBuddy.kicad_pro", "version": 1},
        "net_settings": {
            "classes": [nc("Default", 0.2, 0.15, 2147483647), nc("Power", 0.5, 0.2, 0),
                        nc("Audio", 0.25, 0.25, 1), nc("I2S", 0.2, 0.2, 2), nc("USB", 0.25, 0.2, 3)],
            "meta": {"version": 3},
            "net_colors": None,
            "netclass_assignments": None,
            "netclass_patterns": patterns,
        },
        "pcbnew": {"last_paths": {}, "page_layout_descr_file": ""},
        "sheets": [[root_uuid, "Root"]],
        "text_variables": {"PROJECT": "Audio Buddy", "REV": "0.3"},
    }
    return json.dumps(pro, indent=2) + "\n"


def main():
    targets = [os.path.join(OUT, f"AudioBuddy.{e}") for e in ("kicad_pro", "kicad_pcb", "kicad_sch")]
    if any(os.path.exists(t) for t in targets) and "--force" not in sys.argv:
        print("KiCad files exist; refusing to overwrite (use --force).")
        return 1
    os.makedirs(OUT, exist_ok=True)
    root = str(uuid.uuid5(NS, "root-sheet"))
    for path, txt in zip(targets, (gen_pro(root), gen_pcb(), gen_sch(root))):
        with open(path, "w", encoding="utf-8", newline="\n") as f:
            f.write(txt)
        print("wrote", path)
    return 0


if __name__ == "__main__":
    sys.exit(main())
