# compile_check.ps1 -- compile every STM32 firmware source for Cortex-M4F
# WITHOUT Keil, to catch errors early (e.g. in CI or on a PC without Keil).
# It does not link or produce a .hex: Keil (or arm-none-eabi-gcc) does that.
#
# Needs: a C compiler that targets ARM. Default: "python -m ziglang cc".
#        CMSIS headers: vendored in firmware\stm32\third_party\cmsis (default).
#        -Cmsis <dir> uses another folder holding all of them instead.
#
# Usage: powershell -ExecutionPolicy Bypass -File tests\target\compile_check.ps1 [-Discovery] [-Cmsis <dir>]
#   (no switch)  Audio Buddy PCB:   STM32F429VIT6, -DSTM32F429xx -DBOARD_DISCOVERY=0
#   -Discovery   STM32F407G-DISC1:  STM32F407VGT6, -DSTM32F407xx -DBOARD_DISCOVERY=1
# Same MCU per board as the two Keil targets (tools/keil/gen_keil_project.py).
param([string]$Cmsis = '', [switch]$Discovery)
$ErrorActionPreference = 'Stop'
$root = Resolve-Path "$PSScriptRoot\..\.."
$fw = Join-Path $root 'firmware\stm32'
$py = if ($env:AB_PYTHON) { $env:AB_PYTHON } else { 'python' }
$cc = if ($env:CC_ARM) { $env:CC_ARM -split ' ' } else { @($py, '-m', 'ziglang', 'cc') }

$cmsisInc = if ($Cmsis) { @("-I$Cmsis") } else {
    @("-I$fw\third_party\cmsis\Core\Include", "-I$fw\third_party\cmsis\Device\ST\STM32F4xx\Include") }
$inc = $cmsisInc + @("-I$fw\src\board", "-I$fw\src\sys", "-I$fw\src\drv", "-I$fw\src\bsp", "-I$fw\src\audio",
         "-I$fw\src\practice", "-I$fw\src\app", "-I$fw\src\port", "-I$fw\third_party\fatfs",
         "-I$fw\third_party\minimp3", "-I$root\shared")
$mcu = if ($Discovery) { 'STM32F407xx' } else { 'STM32F429xx' }
$flags = @('-target', 'arm-linux-musleabihf', '-mcpu=cortex_m4', '-mthumb', '-mfloat-abi=hard',
           '-std=c11', '-O2', '-c', '-Wall', '-Wextra', '-Wno-unused-parameter', '-Wno-missing-field-initializers',
           '-ffreestanding', "-D$mcu", "-DBOARD_DISCOVERY=$([int]$Discovery.IsPresent)")

$srcs = Get-ChildItem -Recurse "$fw\src" -Filter *.c | Where-Object { $_.Name -ne 'afile_stdio.c' }
$srcs += Get-Item "$fw\third_party\fatfs\ff.c", "$fw\third_party\fatfs\ffunicode.c"
$out = Join-Path $root 'build\compile_check'
New-Item -ItemType Directory -Force $out | Out-Null
$fail = 0; $warn = 0
$ErrorActionPreference = 'Continue'   # compiler warnings go to stderr; do not abort on them
foreach ($s in $srcs) {
    $o = Join-Path $out ($s.BaseName + '.o')
    $res = & $cc[0] ($cc[1..($cc.Length - 1)] + $flags + $inc + @($s.FullName, '-o', $o)) 2>&1
    $text = ($res | Out-String).Trim()
    if ($LASTEXITCODE -ne 0) { $fail++; Write-Host "FAIL $($s.Name)"; Write-Host $text }
    elseif ($text) { $warn++; Write-Host "WARN $($s.Name)"; Write-Host $text }
    else { Write-Host "ok   $($s.Name)" }
}
Write-Host "`n$mcu, BOARD_DISCOVERY=$([int]$Discovery.IsPresent): $($srcs.Count) files, $fail failed, $warn with warnings"
if ($fail) { exit 1 }
