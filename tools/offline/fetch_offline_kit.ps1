# fetch_offline_kit.ps1 -- download, ONCE while online, everything needed to
# build, test and debug Audio Buddy without internet access afterwards.
# fetch_offline_kit.ps1 —— 在联网时"一次性"下载所需的全部内容，之后无需联网即可
# 构建、测试和调试 Audio Buddy。
#
# Usage (from the repository root):
#   powershell -ExecutionPolicy Bypass -File tools\offline\fetch_offline_kit.ps1 [-Out offline_kit] [-SkipDocs] [-SkipPacks]
# 用法（在仓库根目录下运行）：见上一行命令。
#
# Result: offline_kit\ (ignored by git; copy it to a USB stick or a NAS)
#   packs\      ARM.CMSIS (34 MB) + Keil.STM32F4xx_DFP (290 MB) -> Keil Pack Installer: File > Import
#   python\     ziglang wheel (C compiler for the PC tests and compile check) + numpy
#   datasheets\ STM32F4 reference manual, STM32F429 + STM32F407 datasheets, Discovery manual, FSC-BT1036
#               datasheet + AT command set, WM8960, SSD1306, power and ESD parts,
#               USB drive sources (USB 2.0 zip, MSC BOT + UFI, SCSI + T10 ASC list, AN4879, USBLC6-2,
#               STMPS2141, Discovery schematic, GCT USB4105 drawing)
#               (the same files, except the zip and the GCT drawing, are also in
#               docs\datasheets\)
#   SHA256SUMS.txt
# 结果：offline_kit\（被 git 忽略；可复制到 U 盘或 NAS）
#   packs\      ARM.CMSIS（34 MB）+ Keil.STM32F4xx_DFP（290 MB）-> Keil Pack Installer：File > Import
#   python\     ziglang wheel（用于 PC 测试和编译检查的 C 编译器）+ numpy
#   datasheets\ STM32F4 参考手册、STM32F429 + STM32F407 数据手册、Discovery 手册、FSC-BT1036
#               数据手册 + AT 命令集、WM8960、SSD1306、电源和 ESD 器件，以及 U盘 功能的资料
#               （USB 2.0 zip、MSC BOT + UFI、SCSI + T10 ASC 列表、AN4879、USBLC6-2、
#               STMPS2141、Discovery 原理图、GCT USB4105 图纸）
#               （除 zip 和 GCT 图纸外，同样的文件也在 docs\datasheets\ 中）
#   SHA256SUMS.txt
#
# Each download is skipped if the file already exists. A failed download is
# reported at the end and does not stop the others. See docs/offline_setup.md.
# 文件已存在时跳过该下载。下载失败会在最后报告，且不会中断其他下载。
# 见 docs/offline_setup.md。
[CmdletBinding()]
param(
    [string]$Out = 'offline_kit',
    [switch]$SkipDocs,
    [switch]$SkipPacks      # Keil already has the packs / Keil 中已有这些 pack
)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'          # Invoke-WebRequest is 10x faster without the progress bar / 不显示进度条时 Invoke-WebRequest 快 10 倍
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

$root = Resolve-Path "$PSScriptRoot\..\.."
if (-not [IO.Path]::IsPathRooted($Out)) { $Out = Join-Path $root $Out }
$failed = @()

$items = @()
if (-not $SkipPacks) {
    $items += @(
        @{ dir = 'packs'; url = 'https://www.keil.com/pack/ARM.CMSIS.5.9.0.pack' },
        @{ dir = 'packs'; url = 'https://www.keil.com/pack/Keil.STM32F4xx_DFP.2.17.1.pack' }
    )
}
if (-not $SkipDocs) {
    $items += @(
        @{ dir = 'datasheets'; name = 'RM0090_STM32F407_reference_manual.pdf'
           url = 'https://www.st.com/resource/en/reference_manual/rm0090-stm32f405415-stm32f407417-stm32f427437-and-stm32f429439-advanced-armbased-32bit-mcus-stmicroelectronics.pdf' },
        @{ dir = 'datasheets'; name = 'STM32F429VI_datasheet.pdf'          # PCB MCU (rev 0.3) / PCB 上的 MCU（rev 0.3）
           url = 'https://www.st.com/resource/en/datasheet/stm32f429vi.pdf' },
        @{ dir = 'datasheets'; name = 'STM32F407VG_datasheet.pdf'          # Discovery board MCU / Discovery 板上的 MCU
           url = 'https://www.st.com/resource/en/datasheet/stm32f407vg.pdf' },
        @{ dir = 'datasheets'; name = 'UM1472_STM32F407G-DISC1_user_manual.pdf'
           url = 'https://www.st.com/resource/en/user_manual/um1472-discovery-kit-with-stm32f407vg-mcu-stmicroelectronics.pdf' },
        # The same files are already in docs/datasheets/ (see its README.md);
        # these lines fetch them again if that folder was removed.
        # 同样的文件已在 docs/datasheets/ 中（见其中的 README.md）；
        # 如果该文件夹被删除，这几行会重新下载它们。
        @{ dir = 'datasheets'; name = 'FSC-BT1036_datasheet.pdf'
           url = 'https://www.feasycom.com/datasheet/fsc-bt1036.pdf' },
        @{ dir = 'datasheets'; name = 'FSC-BT1036_AT_command_set_r6.2.pdf'
           url = 'https://document.feasycom.com/docs/audio/BT1036_EN/latest/_downloads/f6512bcbc1b97dadeab8961807f4f69a/FSC-BT1036-AT-Command-Set.pdf' },
        @{ dir = 'datasheets'; name = 'WM8960_datasheet.pdf'
           url = 'https://www.waveshare.com/w/upload/1/18/WM8960_v4.2.pdf' },
        @{ dir = 'datasheets'; name = 'SSD1306_datasheet.pdf'
           url = 'https://cdn-shop.adafruit.com/datasheets/SSD1306.pdf' },
        @{ dir = 'datasheets'; name = 'MCP73831_datasheet.pdf'
           url = 'https://ww1.microchip.com/downloads/en/DeviceDoc/MCP73831-Family-Data-Sheet-DS20001984H.pdf' },
        @{ dir = 'datasheets'; name = 'AP7361C_datasheet.pdf'
           url = 'https://www.diodes.com/assets/Datasheets/AP7361C.pdf' },
        @{ dir = 'datasheets'; name = 'TPD4E05U06_datasheet.pdf'
           url = 'https://www.ti.com/lit/ds/symlink/tpd4e05u06.pdf' },
        @{ dir = 'datasheets'; name = 'AO3400A_datasheet.pdf'
           url = 'https://www.aosmd.com/res/datasheets/AO3400A.pdf' },
        # USB drive feature (docs/usb_drive.md). Also already in docs/datasheets/,
        # except the GCT drawing (its owner forbids copying it) and the zip, which
        # holds USB_2.0_specification.pdf (usb_20.pdf) and the OTG supplement.
        # U盘 功能（docs/usb_drive.md）。这些也已在 docs/datasheets/ 中，
        # 但 GCT 图纸（其所有者禁止复制）和 zip 除外；该 zip 包含
        # USB_2.0_specification.pdf（usb_20.pdf）和 OTG 补充规范。
        @{ dir = 'datasheets'; name = 'USBLC6-2_datasheet.pdf'
           url = 'https://www.st.com/resource/en/datasheet/usblc6-2.pdf' },
        @{ dir = 'datasheets'; name = 'STMPS2141_datasheet.pdf'
           url = 'https://www.st.com/resource/en/datasheet/stmps2141.pdf' },
        @{ dir = 'datasheets'; name = 'MB997_STM32F407G-DISC1_schematic_E01.pdf'
           url = 'https://www.st.com/resource/en/schematic_pack/mb997-f407vgt6-e01_schematic.pdf' },
        @{ dir = 'datasheets'; name = 'AN4879_STM32_USB_hardware_and_PCB_guidelines.pdf'
           url = 'https://www.st.com/resource/en/application_note/an4879-introduction-to-usb-hardware-and-pcb-guidelines-using-stm32-mcus-stmicroelectronics.pdf' },
        @{ dir = 'datasheets'; name = 'USB_MSC_Bulk_Only_Transport_1.0.pdf'
           url = 'https://www.usb.org/sites/default/files/usbmassbulk_10.pdf' },
        @{ dir = 'datasheets'; name = 'USB_MSC_Specification_Overview_1.4.pdf'
           url = 'https://www.usb.org/sites/default/files/Mass_Storage_Specification_Overview_v1.4_2-19-2010.pdf' },
        @{ dir = 'datasheets'; name = 'SCSI_Commands_Reference_Manual_Seagate_RevJ.pdf'
           url = 'https://www.seagate.com/files/staticfiles/support/docs/manual/Interface%20manuals/100293068j.pdf' },
        @{ dir = 'datasheets'; name = 'USB_MSC_UFI_Command_Specification_1.0.pdf'
           url = 'https://www.usb.org/sites/default/files/usbmass-ufi10.pdf' },
        @{ dir = 'datasheets'; name = 'T10_SCSI_ASC_ASCQ_list.txt'
           url = 'https://www.t10.org/lists/asc-num.txt' },
        # USB keyboard / mouse feature (docs/usb_keyboard.md, PCB rev 0.2).
        # Also already in docs/datasheets/.
        # USB 键盘 / 鼠标功能（docs/usb_keyboard.md，PCB rev 0.2）。
        # 这些也已在 docs/datasheets/ 中。
        @{ dir = 'datasheets'; name = 'USB_HID_1.11_specification.pdf'
           url = 'https://www.usb.org/sites/default/files/hid1_11.pdf' },
        @{ dir = 'datasheets'; name = 'USB_HID_Usage_Tables_1.5.pdf'
           url = 'https://www.usb.org/sites/default/files/hut1_5.pdf' },
        @{ dir = 'datasheets'; name = 'TUSB320_datasheet.pdf'
           url = 'https://www.ti.com/lit/ds/symlink/tusb320.pdf' },
        @{ dir = 'datasheets'; name = 'TPS61023_datasheet.pdf'
           url = 'https://www.ti.com/lit/ds/symlink/tps61023.pdf' },
        @{ dir = 'datasheets'; name = '2N7002_datasheet.pdf'
           url = 'https://www.onsemi.com/download/data-sheet/pdf/nds7002a-d.pdf' },
        @{ dir = 'datasheets'; name = 'usb_20_20250603.zip'
           url = 'https://www.usb.org/sites/default/files/usb_20_20250603.zip' },
        @{ dir = 'datasheets'; name = 'GCT_USB4105_drawing.pdf'
           url = 'https://gct.co/files/drawings/usb4105.pdf' }
    )
}

$curl = (Get-Command curl.exe -ErrorAction SilentlyContinue).Source
$ErrorActionPreference = 'Continue'               # curl progress goes to stderr / curl 的进度输出到 stderr
foreach ($it in $items) {
    $dir = Join-Path $Out $it.dir
    New-Item -ItemType Directory -Force $dir | Out-Null
    $name = if ($it.name) { $it.name } else { $it.url.Split('/')[-1] }
    $dst = Join-Path $dir $name
    if (Test-Path $dst) { Write-Host "have  $($it.dir)\$name"; continue }
    Write-Host "get   $($it.dir)\$name"
    $ok = $false
    if ($curl) {
        # curl.exe (built into Windows 10+): retries and RESUMES a broken download
        # (the DFP pack is 290 MB). A partial .part file is kept for the next run.
        # curl.exe（Windows 10+ 自带）：会重试并"续传"中断的下载（DFP pack 有
        # 290 MB）。未下载完的 .part 文件会保留到下一次运行。
        for ($try = 1; $try -le 6 -and -not $ok; $try++) {
            if ($try -gt 1) { Write-Host "      retry $try (resuming)"; Start-Sleep -Seconds 5 }
            & $curl -fL --retry 3 -C - -A 'Mozilla/5.0' -o "$dst.part" $it.url
            $ok = ($LASTEXITCODE -eq 0)
        }
    } else {
        try {
            Invoke-WebRequest -UseBasicParsing -UserAgent 'Mozilla/5.0' -Uri $it.url -OutFile "$dst.part"
            $ok = $true
        } catch { Remove-Item -ErrorAction SilentlyContinue "$dst.part" }
    }
    if ($ok) { Move-Item -Force "$dst.part" $dst }
    else { $failed += "$name  ($($it.url))" }
}

# Python wheels: ziglang = self-contained clang (PC tests, ARM compile check); numpy (optional, analysis scripts)
# Python wheel：ziglang = 自包含的 clang（PC 测试、ARM 编译检查）；numpy（可选，分析脚本用）
$py = if ($env:AB_PYTHON) { $env:AB_PYTHON } else { 'python' }
$wheels = Join-Path $Out 'python'
New-Item -ItemType Directory -Force $wheels | Out-Null
Write-Host "get   python wheels (ziglang, numpy) with pip download"
$ErrorActionPreference = 'Continue'
& $py -m pip download --only-binary=:all: --dest $wheels ziglang numpy 2>&1 | Select-String -Pattern 'Saved|already|ERROR' | ForEach-Object { Write-Host "      $_" }
if ($LASTEXITCODE -ne 0) { $failed += 'python wheels (is Python 3 + pip installed?)' }
$ErrorActionPreference = 'Stop'

# checksums, so a copy on another PC can be verified
# 校验和，以便在另一台电脑上验证副本
$sums = Get-ChildItem -Recurse -File $Out | Where-Object { $_.Name -ne 'SHA256SUMS.txt' } | ForEach-Object {
    '{0}  {1}' -f (Get-FileHash -Algorithm SHA256 $_.FullName).Hash.ToLower(), $_.FullName.Substring($Out.Length + 1)
}
$sums | Set-Content -Encoding ascii (Join-Path $Out 'SHA256SUMS.txt')

Write-Host ""
Write-Host "Offline kit: $Out"
Write-Host "Not downloaded automatically (get by hand, see docs/offline_setup.md):"
Write-Host "  - Keil MDK installer (needs a login at keil.arm.com)"
Write-Host "  - official WM8960 datasheet (cirrus.com blocks scripted downloads; a copy is fetched): https://www.cirrus.com/products/wm8960/"
Write-Host "  - FSC-BT1036 application guide (Chinese): not downloadable as a file, but"
Write-Host "    already in docs\datasheets\ (with the other 22 documents)"
if ($failed.Count) {
    Write-Host "`nFAILED (run again to retry):" -ForegroundColor Yellow
    $failed | ForEach-Object { Write-Host "  $_" -ForegroundColor Yellow }
    exit 1
}
