"""gen_testpoint_pictures.py -- the three "where to probe" pictures of docs/testpoints.md.

  python tools/docs/gen_testpoint_pictures.py      (standard library only, works offline)

Writes into docs/images/:
  testpoints_pcb_j1.svg     PCB: SWD header J1, pin 6 = TP1 (PB3/SWO), GND pins
  testpoints_lqfp100.svg    MCU package: pin 44 = PE13 (PCB TP2 / Discovery TP1),
                            45 = PE14 (Discovery TP2), 89 = PB3 (PCB TP1)
  testpoints_disco_p1.svg   STM32F407G-DISC1 header P1: 31 = PE13, 32 = PE14, GND
Sources of every pin number (checked):
  J1: hardware/netlist.csv (3V3 J1.1, SWDIO J1.2, GND J1.3/5/9, SWCLK J1.4,
      SWO = U1.89(PB3) J1.6, NRST J1.10; 7 and 8 not connected); J1 is on the
      bottom side (hardware/bom.csv).
  LQFP100: DS9405 rev 14 table 10 p. 60 (PE13 = LQFP100 pin 44), figure 11
      p. 45; same pinout as the STM32F407 (MB997 E01 schematic: PE13 44, PE14 45).
  P1: UM1472 rev 9 table 7 pp. 30-31 (PE13 = P1 31, PE14 = P1 32, both
      "Free I/O"); MB997 E01 schematic sheet 2 (P1 = Header 25X2, rows 1-2,
      3-4 ...; GND on 1, 2, 5, 23, 49, 50; NRST on 6); UM1472 figure 3 note:
      pin 1 of P1 is marked by a red square on the board.
The scope timing picture (testpoints_timing.svg) is drawn by hand.

gen_testpoint_pictures.py —— 生成 docs/testpoints.md 中三张"在哪里测量"的图。
  用法见上（只用标准库，可离线运行）。写入 docs/images/ 的三张图及每个引脚号的来源
  见上面的列表（均已核对）：J1 来自 hardware/netlist.csv（J1 在电路板背面，见
  hardware/bom.csv）；LQFP100 来自 DS9405 rev 14 表 10 第 60 页和图 11 第 45 页，与
  STM32F407 引脚相同；P1 来自 UM1472 rev 9 表 7 第 30-31 页和 MB997 E01 原理图第 2 页
  （GND 在 1、2、5、23、49、50；P1 的第 1 脚在板上用红色方块标出）。
  示波器时序图（testpoints_timing.svg）是手工绘制的。
"""
import os

OUT = os.path.join(os.path.dirname(__file__), '..', '..', 'docs', 'images')
FONT = 'Segoe UI, Microsoft YaHei, Arial, sans-serif'
RED, BLUE, GND_C, GREY, TXT = '#c0392b', '#2471a3', '#222222', '#b9b9b9', '#333333'


def svg(w, h, title, body):
    return ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 %d %d" font-family="%s" font-size="13">\n'
            '  <title>%s</title>\n  <rect width="%d" height="%d" fill="#ffffff"/>\n%s</svg>\n'
            % (w, h, FONT, title, w, h, body))


def text(x, y, s, fill=TXT, size=13, weight='normal', anchor='start'):
    return ('  <text x="%g" y="%g" fill="%s" font-size="%d" font-weight="%s" text-anchor="%s">%s</text>\n'
            % (x, y, fill, size, weight, anchor, s))


def write(name, data):
    p = os.path.normpath(os.path.join(OUT, name))
    with open(p, 'w', encoding='utf-8', newline='\n') as f:
        f.write(data)
    print('wrote', p)


# ---------------------------------------------------------------- J1 (PCB)
# J1（PCB）
def j1():
    sig = {1: '3V3', 2: 'SWDIO', 3: 'GND', 4: 'SWCLK', 5: 'GND', 6: 'SWO = PB3', 7: '(nc)', 8: '(nc)', 9: 'GND', 10: 'NRST'}
    b = text(20, 30, 'PCB: SWD header J1 (2x5, 1.27 mm) / PCB：SWD 插座 J1（2x5，1.27 mm）', size=17, weight='bold')
    b += text(20, 52, 'J1 is on the BOTTOM side; pin 1 is marked on the connector and the silkscreen.', fill='#555')
    b += text(20, 70, 'J1 在电路板背面；第 1 脚在插座和丝印上有标记。', fill='#555')
    x0, y0, dx, dy = 230, 130, 70, 70          # odd pins top row, even pins bottom row / 奇数脚在上排，偶数脚在下排
    b += '  <rect x="%d" y="%d" width="%d" height="%d" rx="6" fill="#f4f4f4" stroke="#888"/>\n' % (x0 - 45, y0 - 40, 5 * dx + 20, 2 * dy + 10)
    for n in range(1, 11):
        col, row = (n - 1) // 2, (n - 1) % 2
        cx, cy = x0 + col * dx, y0 + row * dy
        if n == 6:
            fill, lab = RED, RED
        elif sig[n] == 'GND':
            fill, lab = GND_C, GND_C
        else:
            fill, lab = '#ffffff', '#666'
        shape = ('  <rect x="%d" y="%d" width="22" height="22" fill="%s" stroke="#333" stroke-width="1.5"/>\n' % (cx - 11, cy - 11, fill)
                 if n == 1 else
                 '  <circle cx="%d" cy="%d" r="11" fill="%s" stroke="#333" stroke-width="1.5"/>\n' % (cx, cy, fill))
        b += shape
        b += text(cx, cy + 4, str(n), fill='#ffffff' if fill in (RED, GND_C) else TXT, size=12, weight='bold', anchor='middle')
        b += text(cx, cy + (-20 if row == 0 else 30), sig[n], fill=lab, size=12, anchor='middle')
    b += text(x0 - 60, y0 + 4, 'pin 1 ■', fill='#555', size=12, anchor='end')
    b += text(20, 305, '● TP1 = pin 6 (SWO / PB3, MCU pin 89)    ● GND = pins 3, 5, 9 (probe ground)', fill=TXT)
    b += text(20, 325, '● TP1 = 第 6 脚（SWO / PB3，MCU 第 89 脚）    ● GND = 第 3、5、9 脚（探头接地）', fill=TXT)
    b += text(20, 350, 'SWD debugging keeps working (pins 2 and 4); only SWO trace is unavailable while the test points are on.', fill='#555', size=12)
    b += text(20, 368, 'SWD 调试仍可使用（第 2、4 脚）；测试点打开期间只是不能使用 SWO 跟踪。', fill='#555', size=12)
    b += ('  <circle cx="%d" cy="%d" r="17" fill="none" stroke="%s" stroke-width="2.5"/>\n' % (x0 + 2 * dx, y0 + dy, RED))
    write('testpoints_pcb_j1.svg', svg(760, 385, 'PCB J1: TP1 on pin 6 / PCB J1：TP1 在第 6 脚', b))


# ---------------------------------------------------------------- LQFP-100
# LQFP-100 封装
def lqfp():
    b = text(20, 30, 'MCU LQFP-100, top view: where pin 44 is / MCU LQFP-100 俯视图：第 44 脚的位置', size=17, weight='bold')
    b += text(20, 52, 'Same numbering on both boards (STM32F429VIT6 on the PCB, STM32F407VGT6 on Discovery).', fill='#555')
    b += text(20, 70, '两块板的编号相同（PCB 上是 STM32F429VIT6，Discovery 上是 STM32F407VGT6）。', fill='#555')
    bx, by, size, pitch = 210, 130, 350, 12.4          # body / 芯片本体
    first = bx + (size - 24 * pitch) / 2
    b += '  <rect x="%g" y="%g" width="%g" height="%g" fill="#3c3c3c" rx="4"/>\n' % (bx, by, size, size)
    b += '  <circle cx="%g" cy="%g" r="9" fill="#888"/>\n' % (bx + 24, by + 24)          # pin-1 dot / 第 1 脚圆点
    b += text(bx + size / 2, by + size / 2 - 8, 'STM32F4', fill='#ddd', size=18, anchor='middle')
    b += text(bx + size / 2, by + size / 2 + 16, 'LQFP-100', fill='#ddd', size=14, anchor='middle')
    b += text(bx + 40, by + 28, '● pin 1 dot / 第 1 脚圆点', fill='#ddd', size=11)
    hi = {44: (RED, 'PE13'), 45: (BLUE, 'PE14'), 89: ('#7d3c98', 'PB3')}
    for n in range(1, 101):
        if n <= 25:   x, y, w, h = bx - 16, first + (n - 1) * pitch - 3, 14, 6            # left, top -> bottom / 左边，从上到下
        elif n <= 50: x, y, w, h = first + (n - 26) * pitch - 3, by + size + 2, 6, 14     # bottom, left -> right / 下边，从左到右
        elif n <= 75: x, y, w, h = bx + size + 2, first + (75 - n) * pitch - 3, 14, 6     # right, bottom -> top / 右边，从下到上
        else:         x, y, w, h = first + (100 - n) * pitch - 3, by - 16, 6, 14          # top, right -> left / 上边，从右到左
        col = hi[n][0] if n in hi else GREY
        b += '  <rect x="%g" y="%g" width="%g" height="%g" fill="%s"/>\n' % (x, y, w, h, col)
    for n, lx, ly, anchor in ((1, bx - 22, first + 4, 'end'), (25, bx - 22, first + 24 * pitch + 4, 'end'),
                              (26, first, by + size + 32, 'middle'), (50, first + 24 * pitch, by + size + 32, 'middle'),
                              (51, bx + size + 22, first + 24 * pitch + 4, 'start'), (75, bx + size + 22, first + 4, 'start'),
                              (76, first + 24 * pitch, by - 22, 'middle'), (100, first, by - 22, 'middle')):
        b += text(lx, ly, str(n), fill='#666', size=11, anchor=anchor)
    # callouts / 标注
    p44 = first + 18 * pitch
    p89 = first + 11 * pitch
    b += '  <line x1="%g" y1="%g" x2="%g" y2="%g" stroke="%s" stroke-width="1.5"/>\n' % (p44, by + size + 18, p44 - 60, by + size + 95, RED)
    b += text(p44 - 64, by + size + 99, 'pin 44 = PE13: 19th from the left, 7th from the right', fill=RED, anchor='end')
    b += text(p44 - 64, by + size + 117, '第 44 脚 = PE13：左数第 19 个，右数第 7 个', fill=RED, anchor='end')
    b += text(p44 - 64, by + size + 135, 'PCB: TP2 (no pad) · Discovery: TP1', fill=RED, anchor='end')
    b += '  <line x1="%g" y1="%g" x2="%g" y2="%g" stroke="%s" stroke-width="1.5"/>\n' % (p44 + pitch, by + size + 18, p44 + 70, by + size + 95, BLUE)
    b += text(p44 + 74, by + size + 99, 'pin 45 = PE14', fill=BLUE)
    b += text(p44 + 74, by + size + 117, 'Discovery: TP2', fill=BLUE)
    b += '  <line x1="%g" y1="%g" x2="%g" y2="%g" stroke="#7d3c98" stroke-width="1.5"/>\n' % (p89 + 3, by - 18, p89 + 60, by - 40)
    b += text(p89 + 64, by - 42, 'pin 89 = PB3 (PCB TP1: probe it at J1 pin 6)', fill='#7d3c98')
    b += text(20, by + size + 170, 'Numbering: pin 1 at the dot, then counter-clockwise: left side 1-25, bottom 26-50, right 51-75, top 76-100.', fill=TXT, size=12)
    b += text(20, by + size + 188, '编号：第 1 脚在圆点处，然后逆时针：左边 1-25，下边 26-50，右边 51-75，上边 76-100。', fill=TXT, size=12)
    b += text(20, by + size + 210, 'PCB TP2: touch the leg with a sharp probe tip or solder a thin wire (0.5 mm pin pitch: do not bridge pins 43 / 45).', fill='#555', size=12)
    b += text(20, by + size + 228, 'PCB 上的 TP2：用尖头探针接触引脚，或焊一根细导线（引脚间距 0.5 mm：不要和第 43 / 45 脚短接）。', fill='#555', size=12)
    write('testpoints_lqfp100.svg', svg(800, by + size + 245, 'LQFP-100: pin 44 = PE13 / LQFP-100：第 44 脚 = PE13', b))


# ---------------------------------------------------------------- Discovery P1
# Discovery 插针 P1
def p1():
    gnd = {1, 2, 5, 23, 49, 50}
    b = text(20, 30, 'STM32F407G-DISC1: header P1 (2x25) / 插针 P1（2x25）', size=17, weight='bold')
    b += text(20, 52, 'Pin 1 of P1 is marked by a red square on the board (UM1472 figure 3).', fill='#555')
    b += text(20, 70, 'P1 的第 1 脚在板上用红色方块标出（UM1472 图 3）。', fill='#555')
    x1, x2, y0, dy = 300, 340, 100, 17.5
    b += '  <rect x="%g" y="%g" width="%g" height="%g" rx="4" fill="#202020"/>\n' % (x1 - 16, y0 - 14, x2 - x1 + 32, 25 * dy + 10)
    for n in range(1, 51):
        row, col = (n - 1) // 2, (n - 1) % 2
        cx, cy = (x1, x2)[col], y0 + row * dy
        if n == 31:   fill = RED
        elif n == 32: fill = BLUE
        elif n in gnd: fill = '#ffffff'
        else:         fill = '#8a8a8a'
        if n == 1:
            b += '  <rect x="%g" y="%g" width="12" height="12" fill="%s" stroke="#e74c3c" stroke-width="2"/>\n' % (cx - 6, cy - 6, fill)
        else:
            b += '  <circle cx="%g" cy="%g" r="6" fill="%s"/>\n' % (cx, cy, fill)
    # row numbers / 行号
    for n in (1, 11, 21, 31, 41, 49):
        b += text(x1 - 24, y0 + ((n - 1) // 2) * dy + 4, str(n), fill='#666', size=11, anchor='end')
    for n in (2, 12, 22, 32, 42, 50):
        b += text(x2 + 24, y0 + ((n - 1) // 2) * dy + 4, str(n), fill='#666', size=11)
    yr = y0 + 15 * dy                                   # row of pins 31/32 / 第 31/32 脚所在行
    yg = y0 + 11 * dy                                   # row of pin 23 / 第 23 脚所在行
    b += '  <line x1="%g" y1="%g" x2="%g" y2="%g" stroke="%s" stroke-width="1.5"/>\n' % (x1 - 10, yr, 200, yr + 40, RED)
    b += text(196, yr + 44, 'pin 31 = PE13 = TP1', fill=RED, weight='bold', anchor='end')
    b += text(196, yr + 62, '第 31 脚 = PE13 = TP1', fill=RED, anchor='end')
    b += '  <line x1="%g" y1="%g" x2="%g" y2="%g" stroke="%s" stroke-width="1.5"/>\n' % (x2 + 10, yr, 430, yr + 40, BLUE)
    b += text(434, yr + 44, 'pin 32 = PE14 = TP2', fill=BLUE, weight='bold')
    b += text(434, yr + 62, '第 32 脚 = PE14 = TP2', fill=BLUE)
    b += '  <line x1="%g" y1="%g" x2="%g" y2="%g" stroke="#333" stroke-width="1.5"/>\n' % (x1 - 10, yg, 200, yg - 30)
    b += text(196, yg - 34, 'pin 23 = GND (closest)', fill=TXT, weight='bold', anchor='end')
    b += text(196, yg - 16, '第 23 脚 = GND（最近）', fill=TXT, anchor='end')
    ly = y0 + 25 * dy + 30
    b += '  <circle cx="30" cy="%g" r="6" fill="#ffffff" stroke="#333"/>\n' % (ly - 4)
    b += text(44, ly, 'GND: pins 1, 2, 5, 23, 49, 50  ·  pins 3, 4 = supply: not ground', fill=TXT)
    b += text(44, ly + 18, 'GND：第 1、2、5、23、49、50 脚  ·  第 3、4 脚 = 电源：不是地', fill=TXT)
    b += text(20, ly + 44, 'Sources: UM1472 rev 9 table 7 pp. 30-31; MB997 E01 schematic sheet 2. / 来源：UM1472 rev 9 表 7 第 30-31 页；MB997 E01 原理图第 2 页。', fill='#555', size=12)
    write('testpoints_disco_p1.svg', svg(760, ly + 62, 'Discovery P1: TP1 pin 31, TP2 pin 32 / Discovery P1：TP1 第 31 脚，TP2 第 32 脚', b))


if __name__ == '__main__':
    j1()
    lqfp()
    p1()
