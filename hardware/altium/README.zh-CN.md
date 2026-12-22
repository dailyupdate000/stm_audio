[English](README.md) | 简体中文

# <a id="audio-buddy-in-altium-designer-15"></a>在 Altium Designer 15 中使用 Audio Buddy

本文件夹让你可以在 **Altium
Designer 15**（AD15.0 / 15.1）中完成 Audio Buddy 电路板（rev 0.3，U1 =
STM32F429VIT6）的 PCB 布局。它与 `../kicad/` 中的 KiCad 起步工程并列；两者都由同一组唯一可信来源生成：
`../netlist.csv`、`../bom.csv`、`../pinout.csv`。

下文中的每一条 Altium 菜单命令都引自 **AD15.1 帮助**（Altium 在
https://www.altium.com/documentation/other_installers 的 *Legacy Documentation*（旧版文档）下提供的
"Altium Designer 15.1 Documentation" 快照）。
文中给出了帮助页面名称，方便你在自己的 AD15 中按 F1 查找。
这里的内容还没有在真正的 AD15 中打开验证过。**请先在副本上执行第 3 步**，
并在执行 ECO 之前通读 ECO 列表。

| 文件 | 说明 | 生成方式 |
|---|---|---|
| `AudioBuddy.NET` | 网表，**Protel 格式**：143 个元件，100 个网络 | `../tools/gen_altium.py` |
| `AudioBuddy_board.dxf` | 板框（65 × 45 mm，R 3 mm）、4 个孔、天线禁布区、布局指引；AutoCAD R12 DXF，单位 mm | `../tools/gen_altium.py` |
| `footprints.csv` | 网表用到的 37 个封装名称：封装类型、在 AD15 中如何制作、必须具备哪些焊盘 | `../tools/gen_altium.py` |
| `net_classes.csv` | 每个网络所属的网络类（Power、Audio、I2S、USB、Default） | `../tools/gen_altium.py` |
| `bom_altium.csv` | 采用 Altium 风格列（Designator、Quantity、Comment、Footprint）的 BOM | `../tools/gen_altium.py` |
| `pin_map.csv` | `netlist.csv` 中的引脚**名称** → 焊盘**编号**，每项附数据手册页码 | 根据数据手册手工编写 |
| `report.txt` | 生成器检查了哪些内容；需要**命名**焊盘的封装 | `../tools/gen_altium.py` |

修改任何 CSV 之后请重新生成（仅用标准库，可离线运行）：

```
py hardware/tools/gen_altium.py
```

---

## <a id="1-what-you-get-and-what-you-still-make-yourself"></a>1. 你能得到什么，以及还需要自己做什么

AD15 无法打开 KiCad 文件（Altium 的 KiCad 导入器是后来才加入的插件），
而它自己的 `.SchDoc` / `.PcbDoc` 格式也不是脚本能够安全写出的。因此本资料包只提供 Altium **能够**导入的内容，
其余部分由本指南说明：

| 内容 | 如何导入 AD15 |
|---|---|
| 元件和连接 | `AudioBuddy.NET` → Show Differences → ECO（第 3 步） |
| 板形、孔、禁布区、布局指引 | `AudioBuddy_board.dxf` → File » Import（第 2 步） |
| 封装 | **由你自己制作**，放在 PcbLib 中（第 1 步）：大多数用 IPC Compliant Footprint Wizard，连接器和模块按其图纸绘制 |
| 网络类、设计规则、叠层 | 按第 4–5 步中的表格手工输入（AD15 的 `.rul` 规则文件格式没有公开文档，因此不生成） |
| 原理图 | 不生成：参考原理图为 `../drawings/schematic_*.svg`（5 页）+ `netlist.csv`。由网表驱动的 PCB 无需原理图也能工作。如果你想要 Altium 原理图，可据此录入，然后用 Design » Update PCB Document 代替第 3 步。 |

---

## <a id="2-board-shape-from-the-dxf"></a>2. 从 DXF 导入板形

AD15.1 帮助页面 *Defining the Board Shape*（定义板形）。

1. File » New » Project » **PCB Project**（新建 PCB 工程），保存为 `AudioBuddy.PrjPcb`。
   向其中添加一个新的 PCB（`AudioBuddy.PcbDoc`）和一个新的 PCB 库
   （`AudioBuddy.PcbLib`）。
2. 在 PcbDoc 中：Design » Board Options（板选项）→ 单位设为 **metric**（公制）。
3. File » Import，文件类型选 **AutoCAD (*.DXF, *.DWG)**，打开
   `AudioBuddy_board.dxf`。在 *Import from AutoCAD*（从 AutoCAD 导入）对话框中：
   * Scale（比例）：**1 AutoCAD unit = 1 mm**（DXF 的单位是 mm）；
   * Default line width（默认线宽）：0.1 mm；
   * Layer mappings（层映射）：

     | DXF 层 | PCB 层 |
     |---|---|
     | `BOARD_OUTLINE` | Mechanical 1 |
     | `MOUNTING_HOLES` | Mechanical 2（作为指引：在其上放置孔焊盘，见第 3.4 步） |
     | `ANTENNA_KEEPOUT` | Mechanical 3（作为指引：在第 4 步中绘制禁布区） |
     | `PLACE_TOP` | Mechanical 13 |
     | `PLACE_BOTTOM` | Mechanical 15 |
     | `NOTES` | Mechanical 16（或 Not Imported） |
     | `0` | Not Imported |

   DXF 原点位于**板子左下角**，Y 轴向上，从顶面看。把 PCB 原点设在这里（Edit » Origin » Set）。
4. View » 2D Layout Mode，然后 Edit » Select » All on Layer（Mechanical 1），
   再执行 **Design » Board Shape » Define from selected objects**（根据所选对象定义板形）。
   板框由 4 条直线和 4 段圆角弧组成，它们的端点精确相接
   （已检查：16 个端点，每个由 2 段共用），这正是该命令所要求的；帮助中说明，否则它会提供描边（tracing）的备用方式。

---

## <a id="3-parts-and-connections-from-the-netlist"></a>3. 从网表导入元件和连接

### <a id="31-footprints-first"></a>3.1 先做封装

ECO "typically fail because ... the specified PCB footprint does not exist in
the Available Libraries, or the specified pad does not exist on the footprint"
（通常失败的原因是……指定的 PCB 封装在可用库中不存在，或封装上不存在指定的焊盘）
（AD15.1 帮助，*Keeping the Schematics & PCB Synchronized*）。因此在
导入之前，请在 `AudioBuddy.PcbLib` 中制作 `footprints.csv` 里的每一个封装，
**名称必须完全一致**，并且**具备** `pads_the_netlist_uses` 列中**列出的焊盘**：

* 大多数封装：在 PCB Library 编辑器中使用 **Tools » IPC Compliant Footprint Wizard**
  （AD15.1 帮助中有同名页面；它支持 CHIP、SOT23
  3/5/6 引脚、SOTFL、SOT223、SODFL、MOLDED、QFN、SON、PQFP 等）。根据
  `../../docs/datasheets/` 中该器件的数据手册输入本体尺寸。
  然后把生成结果重命名为 `footprints.csv` 中的名称。
* 连接器、蓝牙模块、麦克风、晶振和电感：
  按厂家图纸绘制（见 `how_to_make_in_AD15` 列）。
* **命名焊盘。** 有七个封装按焊盘**名称**而非编号连接，
  因为它们的引脚编号取决于你具体采购的器件（列在
  `report.txt` 中），例如 USB-C 插座（`A1` … `B12`、`SHIELD`）、
  TRRS 插座（`TIP`、`RING1`、`RING2`、`SLEEVE`、`DET`、`DET_COM`）、
  编码器（`A` `B` `C` `D` `E`）、OLED 排针（`GND` `VCC` `SCL` `SDA`，
  按**你的**模块的顺序）、麦克风（`VDD` `OUT` `GND`）、RGB LED
  （`R` `G` `B` `K`）以及 microSD 检测开关（`CD` `CD_COM`）。把这些
  名称填写为封装焊盘的 *Designator*（标号）。
* 仓库中的数据手册**已经**确定的引脚名称，在 `pin_map.csv` 中映射为
  编号（WM8960、AP7361C、TPD4E05U06，附页码）。
  有极性的两脚器件使用焊盘 1 = +（C40、C41、M1）和焊盘 1 = 阴极
  （D2、D3）：在焊盘 1 处加上极性标记。

然后让该库可用：Design » Add/Remove Library，或把
PcbLib 保留在工程中。

### <a id="32-add-the-netlist-to-the-project"></a>3.2 将网表加入工程

把 `AudioBuddy.NET` 复制到工程旁边并加入工程（右键单击工程
» Add Existing to Project）。它会出现在 Projects 面板中。

### <a id="33-compare-and-create-the-ecos"></a>3.3 比较并生成 ECO

AD15.1 帮助，*Keeping the Schematics & PCB Synchronized*：

> Run the Project » Show Differences command to open the Choose Documents to
> Compare dialog ... You can also use this dialog to compare any document to
> any document by ticking the Advanced Mode option. For example, you might be
> comparing a netlist to a PCB ...
>
> （运行 Project » Show Differences 命令打开 Choose Documents to Compare 对话框……勾选 Advanced Mode 选项后，
> 也可以用此对话框比较任意两个文档。例如，你可以将网表与 PCB 进行比较……）

1. Project » **Show Differences**，勾选 **Advanced Mode**，一侧选
   `AudioBuddy.NET`，另一侧选 `AudioBuddy.PcbDoc`。
2. 在 *Differences between* 中：在任意位置右键单击，选择方向朝向 PCB 文档的 **Update
   All** 命令（帮助原文：
   "right-click anywhere in the dialog and select the required Update All
   command"（在对话框中任意位置右键单击，并选择所需的 Update All 命令））。
3. **Create Engineering Change Order**（创建工程变更单）→ **Validate Changes**（验证变更）。每一行
   都应得到绿色对勾。"Add component" 上出现红叉 = 库中缺少该封装名称；
   "Add pin to net" 上出现红叉 = 封装中缺少该焊盘标号。修正库后，再次运行 Show Differences。
4. **Execute Changes**（执行变更）。元件会放到板子旁边，并带有连接
   飞线（ratsnest）。

这条路径在 AD15 中有文档说明。帮助中没有给出网表文件格式本身；本文件遵循 Altium 自己的示例脚本
`ScripterProtelNetlist.pas`（AD 示例，Protel 1 格式）：元件块
`[` 标号 / 封装 / 注释 / 3 个空行 `]`，网络块 `(` 名称 /
`REF-PAD` 行 `)`。如果你的 AD15 在 Show
Differences 中不接受该 `.NET` 文件，备用方案是录入原理图（第 1 节）。

### <a id="34-mounting-holes"></a>3.4 安装孔

这 4 个孔不在网表中。在 Mechanical 2 的圆上，于 (3.5, 3.5)、(61.5, 3.5)、(3.5, 41.5)、
(61.5, 41.5) mm 处放置 4 个焊盘（2.2 mm 孔，4.4 mm 圆形，
金属化），并把它们分配到网络 GND。

---

## <a id="4-net-classes-and-keep-out"></a>4. 网络类和禁布区

**网络类**（Design » Classes，或在 PCB 面板中选中网络后使用
Design » Netlist » Create NetClass from Selected Nets；AD15.1 帮助 *NetClasses*）。
成员列表：`net_classes.csv`。

| 类 | 网络 |
|---|---|
| Power | GND, VBUS, VBAT, VBAT_SW, +3V3, +3V3A, VBOOST, BOOST_SW, VIB_DRAIN |
| Audio | HP_L, HP_R, HPL_OUT, HPR_OUT, HS_MIC, MIC_HS_IN, MIC_OB, MIC_OB_IN, MICBIAS, VMID, SPK_P, SPK_N |
| I2S | CODEC_*（8 个网络），BT_I2S_*（6 个网络） |
| USB | USB_DP, USB_DM |

**天线禁布区**：在 Keep-Out 层上按 Mechanical
3 的矩形绘制（x 57–65 mm，y 11–34 mm），并在两个铜层的该位置添加多边形挖空（polygon cut-out），
使蓝牙模块天线下方没有任何形式的铜
（`../README.md`，布局规则 1）。

---

## <a id="5-stackup-and-design-rules"></a>5. 叠层和设计规则

**Layer Stack Manager**（Design » Layer Stack Manager，层叠管理器）：2 层，1.6 mm FR-4
芯板，双面 1 oz（35 µm）铜，双面阻焊，ENIG。
顶层 = 用户界面元件 + 一整块 GND 平面；底层 = 所有
其他元件和走线（`../README.md`，"PCB specification"（PCB 规格））。

**规则**（Design » Rules，*PCB Rules and Constraints Editor*；用诸如 `InNetClass('Power')` 的查询
限定每条规则的作用范围，AD15.1 帮助 *Defining, Scoping &
Managing PCB Design Rules*）。数值与 KiCad 工程相同：

| 规则（类别） | 作用范围 | 数值 |
|---|---|---|
| Clearance（Electrical） | All | 0.15 mm |
| Clearance | `InNetClass('Power')` | 0.20 mm |
| Clearance | `InNetClass('Audio')` | 0.25 mm |
| Clearance | `InNetClass('I2S')` / `InNetClass('USB')` | 0.20 mm |
| Width（Routing） | All | 最小 0.15，首选 0.20，最大 1.0 mm |
| Width | `InNetClass('Power')` | 首选 0.50 mm（BOOST_SW：短而宽） |
| Width | `InNetClass('Audio')` / `InNetClass('USB')` | 首选 0.25 mm |
| Routing Via Style | All | 0.3 mm 孔 / 0.6 mm 直径 |
| Differential Pairs Routing | USB_DP / USB_DM（在 PCB 面板中定义差分对） | 线宽 0.25 mm，间距 0.20 mm |
| Polygon Connect Style | GND 焊盘 | 花焊盘（relief），0.4 mm 辐条（热焊盘），与 KiCad 中的覆铜区一致 |

让各网络类规则的优先级高于 "All" 规则。规则调通后，
在规则树中右键单击 » **Export Rules**（导出规则）即可将其保存为可复用的 `.rul`
文件（同一帮助页面）。

---

## <a id="6-layout-and-checks"></a>6. 布局与检查

遵循 `../README.md` 中的布局规则 1–11（天线、单一 GND 平面、I2S、
晶振、去耦、USB 差分对、rev 0.2 USB 主机部分的升压环路）。
Mechanical 13（顶层）和 15（底层）上的布局指引与
KiCad 起步工程及 `../drawings/pcb_top_placement.svg` 相同。

订购之前：
* Tools » Design Rule Check：无错误；
* 再次对 `AudioBuddy.NET` 执行 Project » Show Differences：无差异；
* 对照数据手册检查每一个引脚编号（`../README.md` 中的
  "Things to verify"（需要核实的事项））。

---

## <a id="7-sources"></a>7. 资料来源

| 内容 | 出处 |
|---|---|
| AD15 菜单命令（Show Differences / Advanced Mode、ECO、DXF 导入、Board Shape from selected objects、网络类、规则导出/导入、IPC Compliant Footprint Wizard） | AD15.1 帮助：*Keeping the Schematics & PCB Synchronized*、*Defining the Board Shape*、*Import from AutoCAD* 对话框、*NetClasses*、*Defining, Scoping & Managing PCB Design Rules*、*IPC Compliant Footprint Wizard*。Altium "Altium Designer 15.1 Documentation" zip 包，位于 https://www.altium.com/documentation/other_installers 的 Legacy Documentation 部分（1.4 GB；因 Altium 版权原因未复制到本仓库） |
| Protel 网表格式 | AD 示例中的 Altium 示例脚本 `Scripts/Delphiscript Scripts/WSM/Protel Netlister/ScripterProtelNetlist.pas`（同一下载中的 `AD10-Examples/Examples.zip`） |
| 引脚编号 | `../../docs/datasheets/`：WM8960（p. 4）、AP7361C（pp. 1–2, 13）、TPD4E05U06（p. 4）；见 `pin_map.csv` |
| 电路板、规则、网络类 | `../README.md`、`../netlist.csv`、`../tools/gen_kicad.py` |
