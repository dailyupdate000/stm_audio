[English](offline_setup.md) | 简体中文

# <a id="working-offline"></a>离线工作

工具安装好之后，本仓库中的一切都可以在没有网络连接的情况下编译和测试。
源代码、库（FatFs、minimp3、CMSIS
头文件、STM32Cube HAL）、FatFs 手册、全部设计说明和全部生成器都已在
仓库中，包括**所有器件的数据手册**（`docs/datasheets/`）。
只有**工具**需要在联网时下载一次；下面的离线工具包
会获取它们（并可选择从制造商处重新下载数据手册）。本流程最后一次验证于 2026-12-21，见
[第 7 节](#7-verified)。

## <a id="1-what-is-already-in-the-repository"></a>1. 仓库中已有的内容

| 项目 | 位置 | 许可证 |
|---|---|---|
| FatFs R0.15a 及其 HTML 手册 | `firmware/stm32/third_party/fatfs`、`docs/vendor/fatfs/00index_e.html` | FatFs（BSD 风格） |
| minimp3 | `firmware/stm32/third_party/minimp3` | CC0 |
| CMSIS-Core + STM32F4 器件头文件 v2.6.12（供编译检查使用；由于排在头文件路径的最前面，Keil 也使用它们：见 [Keil 设置](keil_setup.zh-CN.md#2-open-and-build) 第 6 步） | `firmware/stm32/third_party/cmsis` | Apache-2.0 |
| STM32Cube HAL 驱动 v1.8.6（ST stm32f4xx-hal-driver，tag v1.8.6，commit 6ef30cf；未作修改，与 STM32CubeF4 v1.29.0 配套），附 ST 的发布说明 | `firmware/stm32/third_party/stm32f4xx_hal_driver`（`LICENSE.md`、`Release_Notes.html`） | BSD-3-Clause |
| 手机 / 手表消息协议 | `shared/remote_protocol.h` | 本项目 |
| 所有器件的数据手册和 USB 标准（仓库中 23 个文件，另有 6 份 STM32 的 ST 文档由离线工具包下载：蓝牙模块 + AT 命令 + 应用指南、MCU、参考手册、编解码器、……、USB 2.0、USB 大容量存储 BOT 和 UFI、SCSI 命令和 T10 sense code 列表、AN4879、USBLC6-2、Discovery 原理图；USB 键盘相关：HID 1.11、HID usage tables、TUSB320、TPS61023、2N7002），附来源和 SHA-256 校验和 | `docs/datasheets/`（见其 README） | 各制造商 |
| 逐词计时字幕转换器 | `tools/subtitles/words_to_lrc.py`（标准 Python） | 本项目 |
| 引脚分配表、BOM、网表、图纸、KiCad 文件 | `hardware/` | 本项目 |
| BLE GATT 说明、设计决策、算法 | `docs/` | 本项目 |
| Web Bluetooth 遥控器（单个 HTML 文件，无 CDN） | `tools/ble_remote/index.html` | 本项目 |

## <a id="2-make-an-offline-kit-once-while-online"></a>2. 制作离线工具包（只需一次，在联网时进行）

```powershell
powershell -ExecutionPolicy Bypass -File tools\offline\fetch_offline_kit.ps1
```

这会创建 `offline_kit\`，git 会忽略该目录。将它复制到 U盘或
网络共享目录：

| 文件夹 | 内容 | 大小 |
|---|---|---|
| `packs\` | `ARM.CMSIS.5.9.0.pack`、`Keil.STM32F4xx_DFP.2.17.1.pack` | 34 MB + 290 MB |
| `python\` | 适用于你的 Python 版本的 `ziglang` 和 `numpy` wheel 包 | ~60 MB |
| `datasheets\` | RM0090 参考手册、STM32F429 和 STM32F407 数据手册、Discovery 手册 UM1472、FSC-BT1036 数据手册 + AT 命令集、WM8960、SSD1306、MCP73831、AP7361C、TPD4E05U06、AO3400A，以及 U盘功能的资料（USBLC6-2、STMPS2141、Discovery 原理图 MB997、AN4879、MSC BOT 1.0、MSC overview 1.4、MSC UFI 1.0、Seagate SCSI 手册、T10 ASC/ASCQ 列表、包含 USB 2.0 和 OTG 规范的 USB 2.0 zip 包、GCT USB4105 图纸），以及 USB 键盘的资料（HID 1.11、HID Usage Tables 1.5、TUSB320、TPS61023、2N7002）：即 `docs/datasheets/` 中 29 个文件里 26 个的全新副本，与之逐字节相同，外加该 zip 包和 GCT 图纸（`-SkipDocs` 会跳过此项） | ~75 MB |
| `SHA256SUMS.txt` | 以上所有文件的校验和 | |

选项：`-SkipPacks`（Keil 已经装有这些 pack）、`-SkipDocs`、`-Out <folder>`。

以下内容需要手动下载，因为无法用脚本完成：

* 数据手册无需手动下载：23 个在 `docs/datasheets/` 中，另外 6 份 STM32 的 ST 文档（RM0090、两款 MCU 的数据手册、UM1472、MB997、AN4879）不在仓库中，由工具包下载。（工具包
  无法重新下载其余文件之一，即中文版 FSC-BT1036 应用指南，
  因为 Feasycom 以网页形式发布它：
  https://document.feasycom.com/docs/audio/BT1036_CN/latest/user-instructions.html。）

* **Keil MDK 安装程序**（`MDK5xx.exe`）：keil.arm.com，需要登录。
* 可选：**官方 WM8960 数据手册**，来自 https://www.cirrus.com/products/wm8960/
  （该网站阻止脚本下载；工具包会获取同一
  版本的副本）。
* 可选：蓝牙模块的 **Feasycom PC 工具**（固件
  升级、AT 测试）：向 Feasycom 技术支持索取或从 feasycom.com 下载。
  正常使用时模块不需要任何工具：由 STM32 对其进行配置。
* 可选：来自 kicad.org 的 **KiCad 8** 安装程序，用于打开 `hardware/kicad`。
* 可选：来自 python.org 的 **Python 3.10+** 安装程序，如果离线 PC 上
  没有 Python。`python\` 中的 wheel 包与运行该脚本的
  Python 版本相匹配。

## <a id="3-install-on-the-offline-pc"></a>3. 在离线 PC 上安装

### <a id="keil"></a>Keil

1. 安装 MDK。
2. *Pack Installer → File → Import...*（Pack 安装器 → 文件 → 导入...）→ 选择两个 `.pack` 文件。
3. 继续阅读 [keil_setup.md](keil_setup.zh-CN.md)。

### <a id="pc-tests-and-arm-compile-check-no-keil-needed"></a>PC 测试和 ARM 编译检查（无需 Keil）

```powershell
python -m venv .venv
.venv\Scripts\python -m pip install --no-index --find-links offline_kit\python ziglang numpy
$env:AB_PYTHON = "$PWD\.venv\Scripts\python.exe"
powershell -ExecutionPolicy Bypass -File tests\host\build.ps1
powershell -ExecutionPolicy Bypass -File tests\target\compile_check.ps1
```

`.venv` 已被 git 忽略。如果 PATH 中已有 gcc 或 clang（MSYS2、LLVM），
`tests\host\build.ps1` 会使用它，完全不需要 zig。

### <a id="bluetooth-module"></a>蓝牙模块

无需安装任何东西：FSC-BT1036C 运行 Feasycom 的固件，STM32
在每次启动时对其进行配置（[bt_module.md](bt_module.zh-CN.md)）。不存在
第二套固件，也不需要第二套工具链。

## <a id="4-check-a-copied-kit"></a>4. 检查复制过来的工具包

```powershell
Get-Content offline_kit\SHA256SUMS.txt | ForEach-Object {
  $h, $f = $_ -split '  ', 2
  if ((Get-FileHash -Algorithm SHA256 "offline_kit\$f").Hash.ToLower() -ne $h) { "BAD $f" }
}
```

没有输出表示每个文件都完好无损（否则会对损坏的文件打印 `BAD <文件名>`）。

## <a id="5-offline-documentation-map"></a>5. 离线文档索引

| 问题 | 查阅 |
|---|---|
| 寄存器细节（DMA、I2S、RCC...） | `offline_kit\datasheets\RM0090_STM32F407_reference_manual.pdf`，由工具包下载；不在仓库中（RM0090 同样涵盖 STM32F429；RCC 对 F429 是第 6 章，对 F407 是第 7 章）。代码注释中引用了章节号。 |
| 引脚复用功能 | STM32F429 数据手册（PCB）表 12，或 STM32F407 数据手册（Discovery）表 9，"Alternate function mapping"（复用功能映射）；我们的选择见 `hardware/pinout.csv` |
| FatFs API | `docs/vendor/fatfs/00index_e.html` |
| STM32Cube HAL API | `firmware/stm32/third_party/stm32f4xx_hal_driver/Src/` 中每个文件开头的注释块（"How to use this driver"，如何使用本驱动）以及各函数的头部注释；启用了哪些模块：`firmware/stm32/src/board/stm32f4xx_hal_conf.h` |
| 编解码器寄存器 | WM8960 数据手册；寄存器的用法在 `firmware/stm32/src/bsp/wm8960.c` 中有注释 |
| 蓝牙模块命令和事件 | `docs/datasheets/FSC-BT1036_AT_command_set_r6.2.pdf`；我们所用内容的摘要见 [bt_module.md](bt_module.zh-CN.md) |
| 逐词计时字幕 | [practice_features.md](practice_features.zh-CN.md#which-word-was-wrong) |
| 固件各部分如何协同工作 | [architecture.md](architecture.zh-CN.md) |
| 变速不变调和比较的数学原理 | [algorithms.md](algorithms.zh-CN.md) |

## <a id="6-word-timed-subtitles-without-internet"></a>6. 无网络环境下的逐词计时字幕

`tools/subtitles/words_to_lrc.py` 只需要 Python。而生成单词时间的
对齐工具则不同：

* **WhisperX** 在首次使用时会下载其语音模型（几百 MB
  到几 GB）。要离线使用它，请先安装，并**在联网时对任意文件运行一次**，
  使模型被缓存下来；之后它就能在那台 PC 上离线运行。
* **aeneas** 需要安装 Python、`espeak` 和 `ffmpeg`，但安装完成后
  不需要模型，也不需要网络。

设备本身和固件编译都不需要这两个工具。你也可以
在联网的 PC 上生成 `.lrc` 文件，再将其复制到 SD 卡上。

## <a id="7-verified"></a>7. 验证记录

于 2026-12-21（Windows 11，Python 3.13），在全新环境中：

| 步骤 | 结果 |
|---|---|
| `fetch_offline_kit.ps1 -SkipPacks` | 11 份数据手册 + `ziglang 0.17.1` 和 `numpy 2.5.5` wheel 包；全部 11 份数据手册与 `docs/datasheets/SHA256SUMS` 逐字节一致 |
| 在加入 U盘功能资料后再次执行同样操作 | 18 个 PDF + USB 2.0 zip 包 + GCT USB4105 图纸；全部 18 个 PDF 与 `docs/datasheets/` 中的副本逐字节一致（UFI 规范和 T10 列表是之后加入的，取自脚本所用的相同 URL） |
| 新建 venv，`pip install --no-index --find-links offline_kit\python ziglang numpy` | 仅从工具包安装（`--no-index` 从不使用网络） |
| 使用该 venv 运行 `tests\host\build.ps1`，zig 缓存为空，PATH 中无其他编译器，HTTP(S) 代理指向一个无效端口 | 179 通过，0 失败 |
| `tests\target\compile_check.ps1` 和 `-Discovery` | 49 个文件，0 失败，0 警告（STM32F429 和 STM32F407） |
| `gen_drawings.py`、`gen_kicad.py --force`、`gen_pictures.py`、`gen_keil_project.py`、`words_to_lrc.py` | 已运行；重新生成的文件与仓库中的一致 |
| Web 遥控器 `tools/ble_remote/index.html` | 不从互联网加载任何内容（无 CDN） |

此处未验证：Keil pack（本次检查未下载，324 MB）以及
Keil 编译本身（检查用的 PC 上未安装 Keil）；见
[keil_setup.md](keil_setup.zh-CN.md)。
