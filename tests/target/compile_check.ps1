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
# The Keil startup file of this board (committed in keil/RTE/Device/) must
# give a 24 KB stack: minimp3 needs ~16.7 KB, the worst chain ~19 KB. The
# pack default is 0x400, which hard-faults on the first MP3 frame.
$dev = if ($Discovery) { 'STM32F407VGTx\startup_stm32f407xx.s' } else { 'STM32F429VITx\startup_stm32f429xx.s' }
$startup = Join-Path $root "keil\RTE\Device\$dev"
if (-not (Test-Path $startup)) { $fail++; Write-Host "FAIL $startup is missing (docs/keil_setup.md section 3)" }
elseif (-not (Select-String -Path $startup -Pattern '^Stack_Size\s+EQU\s+0x0*6000\b' -Quiet)) {
    $fail++; Write-Host "FAIL $startup`: Stack_Size is not 0x6000 (docs/keil_setup.md section 3)" }
else { Write-Host "ok   Stack_Size 0x6000 in keil\RTE\Device\$dev" }
# ...and the board's scatter file must still make armlink check it (link error if < 0x6000)
$sct = Join-Path $root ("keil\" + $(if ($Discovery) { 'AudioBuddy_F407.sct' } else { 'AudioBuddy_F429.sct' }))
if (-not (Select-String -Path $sct -Pattern '^\s*ScatterAssert\(ImageLength\(RW_STACK\)\s*>=\s*0x6000\)' -Quiet)) {
    $fail++; Write-Host "FAIL $sct`: the ScatterAssert on RW_STACK (>= 0x6000) is missing" }
else { Write-Host "ok   ScatterAssert(ImageLength(RW_STACK) >= 0x6000) in $(Split-Path $sct -Leaf)" }

Write-Host "`n$mcu, BOARD_DISCOVERY=$([int]$Discovery.IsPresent): $($srcs.Count) files, $fail failed, $warn with warnings"
if ($fail) { exit 1 }
