English | [简体中文](README.zh-CN.md)

# Audio Buddy in Altium Designer 15

This folder lets you lay out the Audio Buddy board (rev 0.3, U1 =
STM32F429VIT6) in **Altium
Designer 15** (AD15.0 / 15.1). It sits beside the KiCad starter in
`../kicad/`; both are made from the same sources of truth:
`../netlist.csv`, `../bom.csv`, `../pinout.csv`.

Every Altium menu command below is quoted from the **AD15.1 help** (the
"Altium Designer 15.1 Documentation" snapshot that Altium offers under
*Legacy Documentation* on https://www.altium.com/documentation/other_installers).
The page names are given so you can find them with F1 in your own AD15.
Nothing here has been opened in a real AD15 yet. **Do step 3 on a copy first**
and read the ECO list before executing it.

| File | What it is | Made by |
|---|---|---|
| `AudioBuddy.NET` | Netlist, **Protel format**: 143 parts, 100 nets | `../tools/gen_altium.py` |
| `AudioBuddy_board.dxf` | Board outline (65 × 45 mm, R 3 mm), 4 holes, antenna keep-out, placement guide; AutoCAD R12 DXF, mm | `../tools/gen_altium.py` |
| `footprints.csv` | The 37 footprint names the netlist uses: package, how to make each in AD15, which pads it must have | `../tools/gen_altium.py` |
| `net_classes.csv` | Net class of every net (Power, Audio, I2S, USB, Default) | `../tools/gen_altium.py` |
| `bom_altium.csv` | BOM with Altium-style columns (Designator, Quantity, Comment, Footprint) | `../tools/gen_altium.py` |
| `pin_map.csv` | Pin **names** in `netlist.csv` → pad **numbers**, each with its datasheet page | written by hand from the datasheets |
| `report.txt` | What the generator checked; footprints that need **named** pads | `../tools/gen_altium.py` |

Regenerate after any change to the CSVs (standard library only, offline):

```
py hardware/tools/gen_altium.py
```

---

## 1. What you get, and what you still make yourself

AD15 cannot open KiCad files (Altium's KiCad importer is a later add-on), and
its own `.SchDoc` / `.PcbDoc` formats are not something a script can safely
write. So the package gives Altium what it **can** import, and the guide
covers the rest:

| Item | How it gets into AD15 |
|---|---|
| Parts and connections | `AudioBuddy.NET` → Show Differences → ECO (step 3) |
| Board shape, holes, keep-out, placement guide | `AudioBuddy_board.dxf` → File » Import (step 2) |
| Footprints | **you make them** in a PcbLib (step 1): most with the IPC Compliant Footprint Wizard, connectors and modules from their drawings |
| Net classes, design rules, stackup | entered by hand from the tables in steps 4–5 (AD15's `.rul` rule file format is not documented, so none is generated) |
| Schematic | not generated: the reference schematic is `../drawings/schematic_*.svg` (5 sheets) + `netlist.csv`. A netlist-driven PCB works without one. If you want an Altium schematic, capture it from those, then use Design » Update PCB Document instead of step 3. |

---

## 2. Board shape from the DXF

AD15.1 help page *Defining the Board Shape*.

1. File » New » Project » **PCB Project**, save it as `AudioBuddy.PrjPcb`.
   Add a new PCB (`AudioBuddy.PcbDoc`) and a new PCB library
   (`AudioBuddy.PcbLib`) to it.
2. In the PcbDoc: Design » Board Options → units **metric**.
3. File » Import, file type **AutoCAD (*.DXF, *.DWG)**, open
   `AudioBuddy_board.dxf`. In the *Import from AutoCAD* dialog:
   * Scale: **1 AutoCAD unit = 1 mm** (the DXF is in mm);
   * Default line width: 0.1 mm;
   * Layer mappings:

     | DXF layer | PCB layer |
     |---|---|
     | `BOARD_OUTLINE` | Mechanical 1 |
     | `MOUNTING_HOLES` | Mechanical 2 (a guide: place the hole pads on it, step 3.4) |
     | `ANTENNA_KEEPOUT` | Mechanical 3 (a guide: draw the keep-out in step 4) |
     | `PLACE_TOP` | Mechanical 13 |
     | `PLACE_BOTTOM` | Mechanical 15 |
     | `NOTES` | Mechanical 16 (or Not Imported) |
     | `0` | Not Imported |

   The DXF origin is the **bottom-left board corner**, Y up, seen from the
   top. Set the PCB origin there (Edit » Origin » Set).
4. View » 2D Layout Mode, then Edit » Select » All on Layer (Mechanical 1),
   then **Design » Board Shape » Define from selected objects**.
   The outline is 4 lines and 4 corner arcs whose end points meet exactly
   (checked: 16 end points, each shared by 2 segments), which is what this
   command needs; the help says it otherwise offers a tracing fallback.

---

## 3. Parts and connections from the netlist

### 3.1 Footprints first

ECOs "typically fail because ... the specified PCB footprint does not exist in
the Available Libraries, or the specified pad does not exist on the footprint"
(AD15.1 help, *Keeping the Schematics & PCB Synchronized*). So before
importing, make every footprint in `footprints.csv` in `AudioBuddy.PcbLib`,
**with exactly that name** and **with the pads listed** in the column
`pads_the_netlist_uses`:

* Most packages: **Tools » IPC Compliant Footprint Wizard** in the PCB
  Library editor (AD15.1 help page of the same name; it covers CHIP, SOT23
  3/5/6 leads, SOTFL, SOT223, SODFL, MOLDED, QFN, SON, PQFP and more). Enter
  the body dimensions from the part's datasheet in `../../docs/datasheets/`.
  Rename the result to the name in `footprints.csv`.
* Connectors, the Bluetooth module, the mic, the crystals and the inductor:
  draw them from the maker's drawing (column `how_to_make_in_AD15`).
* **Named pads.** Seven footprints connect by pad **name**, not number,
  because their pin numbers depend on the exact part you buy (listed in
  `report.txt`), for example the USB-C receptacle (`A1` … `B12`, `SHIELD`),
  the TRRS jack (`TIP`, `RING1`, `RING2`, `SLEEVE`, `DET`, `DET_COM`), the
  encoder (`A` `B` `C` `D` `E`), the OLED header (`GND` `VCC` `SCL` `SDA`,
  in the order of **your** module), the mic (`VDD` `OUT` `GND`), the RGB LED
  (`R` `G` `B` `K`) and the microSD detect switch (`CD` `CD_COM`). Type these
  names as the pad *Designator* of the footprint.
* Pin names that the datasheets in the repository **do** fix are mapped to
  numbers in `pin_map.csv` (WM8960, AP7361C, TPD4E05U06, with page numbers).
  Polarised two-pin parts use pad 1 = + (C40, C41, M1) and pad 1 = cathode
  (D2, D3): put the polarity mark on pad 1.

Then make the library available: Design » Add/Remove Library, or keep the
PcbLib in the project.

### 3.2 Add the netlist to the project

Copy `AudioBuddy.NET` next to the project and add it (right-click the project
» Add Existing to Project). It appears in the Projects panel.

### 3.3 Compare and create the ECOs

AD15.1 help, *Keeping the Schematics & PCB Synchronized*:

> Run the Project » Show Differences command to open the Choose Documents to
> Compare dialog ... You can also use this dialog to compare any document to
> any document by ticking the Advanced Mode option. For example, you might be
> comparing a netlist to a PCB ...

1. Project » **Show Differences**, tick **Advanced Mode**, pick
   `AudioBuddy.NET` on one side and `AudioBuddy.PcbDoc` on the other.
2. In *Differences between*: right-click anywhere and choose the **Update
   All** command whose direction is towards the PCB document (the help:
   "right-click anywhere in the dialog and select the required Update All
   command").
3. **Create Engineering Change Order** → **Validate Changes**. Every line
   should get a green tick. A red cross on "Add component" = footprint name
   missing from the library; on "Add pin to net" = pad designator missing
   from the footprint. Fix the library, then run Show Differences again.
4. **Execute Changes.** The parts land next to the board, with connection
   lines (ratsnest).

This route is documented for AD15. The help does not show the netlist file
format itself; the file follows Altium's own example script
`ScripterProtelNetlist.pas` (AD examples, Protel 1 format): component blocks
`[` designator / footprint / comment / 3 empty lines `]`, net blocks `(` name /
`REF-PAD` lines `)`. If your AD15 does not accept the `.NET` in Show
Differences, the fallback is to capture the schematic (section 1).

### 3.4 Mounting holes

The 4 holes are not in the netlist. Place 4 pads (2.2 mm hole, 4.4 mm round,
plated) on the circles of Mechanical 2 at (3.5, 3.5), (61.5, 3.5), (3.5, 41.5),
(61.5, 41.5) mm and assign them to net GND.

---

## 4. Net classes and keep-out

**Net classes** (Design » Classes, or select the nets in the PCB panel and use
Design » Netlist » Create NetClass from Selected Nets; AD15.1 help *NetClasses*).
Member lists: `net_classes.csv`.

| Class | Nets |
|---|---|
| Power | GND, VBUS, VBAT, VBAT_SW, +3V3, +3V3A, VBOOST, BOOST_SW, VIB_DRAIN |
| Audio | HP_L, HP_R, HPL_OUT, HPR_OUT, HS_MIC, MIC_HS_IN, MIC_OB, MIC_OB_IN, MICBIAS, VMID, SPK_P, SPK_N |
| I2S | CODEC_* (8 nets), BT_I2S_* (6 nets) |
| USB | USB_DP, USB_DM |

**Antenna keep-out**: on the Keep-Out layer, draw the rectangle of Mechanical
3 (x 57–65 mm, y 11–34 mm), and add a polygon cut-out there on both copper
layers, so no copper of any kind is under the Bluetooth module's antenna
(`../README.md`, layout rule 1).

---

## 5. Stackup and design rules

**Layer Stack Manager** (Design » Layer Stack Manager): 2 layers, 1.6 mm FR-4
core, 1 oz (35 µm) copper both sides, solder mask both sides, ENIG.
Top layer = user-interface parts + one solid GND plane; bottom layer = all
other parts and tracks (`../README.md`, "PCB specification").

**Rules** (Design » Rules, *PCB Rules and Constraints Editor*; scope each rule
with a query such as `InNetClass('Power')`, AD15.1 help *Defining, Scoping &
Managing PCB Design Rules*). Same values as the KiCad project:

| Rule (category) | Scope | Value |
|---|---|---|
| Clearance (Electrical) | All | 0.15 mm |
| Clearance | `InNetClass('Power')` | 0.20 mm |
| Clearance | `InNetClass('Audio')` | 0.25 mm |
| Clearance | `InNetClass('I2S')` / `InNetClass('USB')` | 0.20 mm |
| Width (Routing) | All | min 0.15, preferred 0.20, max 1.0 mm |
| Width | `InNetClass('Power')` | preferred 0.50 mm (BOOST_SW: short and wide) |
| Width | `InNetClass('Audio')` / `InNetClass('USB')` | preferred 0.25 mm |
| Routing Via Style | All | 0.3 mm hole / 0.6 mm diameter |
| Differential Pairs Routing | USB_DP / USB_DM (define the pair in the PCB panel) | 0.25 mm width, 0.20 mm gap |
| Polygon Connect Style | GND pads | relief, 0.4 mm spokes (thermal), as in the KiCad zones |

Give the class rules a higher priority than the "All" rules. Once the rules
work, right-click in the rule tree » **Export Rules** saves them as a `.rul`
file you can reuse (same help page).

---

## 6. Layout and checks

Follow the layout rules 1–11 in `../README.md` (antenna, one GND plane, I2S,
crystals, decoupling, USB pair, boost loop of the rev 0.2 USB host part).
The placement guide on Mechanical 13 (top) and 15 (bottom) is the same as in
the KiCad starter and `../drawings/pcb_top_placement.svg`.

Before ordering:
* Tools » Design Rule Check: no errors;
* Project » Show Differences against `AudioBuddy.NET` again: no differences;
* check every pin number against the datasheets ("Things to verify" in
  `../README.md`).

---

## 7. Sources

| What | Where |
|---|---|
| AD15 menu commands (Show Differences / Advanced Mode, ECO, DXF import, Board Shape from selected objects, net classes, rules export/import, IPC Compliant Footprint Wizard) | AD15.1 help: *Keeping the Schematics & PCB Synchronized*, *Defining the Board Shape*, *Import from AutoCAD* dialog, *NetClasses*, *Defining, Scoping & Managing PCB Design Rules*, *IPC Compliant Footprint Wizard*. Altium "Altium Designer 15.1 Documentation" zip, Legacy Documentation section of https://www.altium.com/documentation/other_installers (1.4 GB; not copied into this repository: Altium's copyright) |
| Protel netlist format | Altium example script `Scripts/Delphiscript Scripts/WSM/Protel Netlister/ScripterProtelNetlist.pas` in the AD examples (`AD10-Examples/Examples.zip` in the same download) |
| Pin numbers | `../../docs/datasheets/`: WM8960 (p. 4), AP7361C (pp. 1–2, 13), TPD4E05U06 (p. 4); see `pin_map.csv` |
| Board, rules, net classes | `../README.md`, `../netlist.csv`, `../tools/gen_kicad.py` |
