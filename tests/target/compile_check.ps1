# compile_check.ps1 -- compile every STM32 firmware source for Cortex-M4F
# WITHOUT Keil, to catch errors early (e.g. in CI or on a PC without Keil).
# The STM32Cube HAL (third_party/stm32f4xx_hal_driver) is compiled too. At
# the end, link_check.py links everything for the board's real flash / SRAM /
# CCM sizes: duplicate or missing symbols and RAM overflow fail the check.
# It does not produce a .hex: Keil does that.
# compile_check.ps1 —— 不用 Keil，把每个 STM32 固件源文件都为 Cortex-M4F
# 编译一遍，以便尽早发现错误（例如在 CI 中，或在没有 Keil 的电脑上）。
# STM32Cube HAL（third_party/stm32f4xx_hal_driver）也会一起编译。最后由
# link_check.py 按本板子真实的闪存 / SRAM / CCM 大小把所有目标文件链接起来：
# 符号重复或缺失、RAM 溢出都会使检查失败。它不生成 .hex：那是 Keil 的工作。
#
# Needs: a C compiler that targets ARM. Default: "python -m ziglang cc".
#        CMSIS headers: vendored in firmware\stm32\third_party\cmsis (default).
#        -Cmsis <dir> uses another folder holding all of them instead.
# 需要：一个面向 ARM 的 C 编译器。默认："python -m ziglang cc"。
#        CMSIS 头文件：已随仓库放在 firmware\stm32\third_party\cmsis（默认）。
#        -Cmsis <dir> 改用另一个包含全部头文件的文件夹。
#
# Usage: powershell -ExecutionPolicy Bypass -File tests\target\compile_check.ps1 [-Discovery] [-Cmsis <dir>]
#          [-Only a.c,b.c] [-Out <dir>]
#   -Only        compile only these firmware files (no HAL, no link step)
#   -Out         folder for the .o files (default build\compile_check[_disco])
#   -Define      extra defines, e.g. -Define AB_TESTPOINTS=1 (scope test points)
#   (no switch)  Audio Buddy PCB:   STM32F429VIT6, -DSTM32F429xx -DBOARD_DISCOVERY=0
#   -Discovery   STM32F407G-DISC1:  STM32F407VGT6, -DSTM32F407xx -DBOARD_DISCOVERY=1
# Same MCU per board as the two Keil targets (tools/keil/gen_keil_project.py).
# 用法：见上面的命令行。
#   -Only        只编译这些固件文件（不编译 HAL，不做链接检查）
#   -Out         .o 文件的输出文件夹（默认 build\compile_check[_disco]）
#   -Define      额外的宏定义，例如 -Define AB_TESTPOINTS=1（示波器测试点）
#   （不加开关）  Audio Buddy PCB：  STM32F429VIT6，-DSTM32F429xx -DBOARD_DISCOVERY=0
#   -Discovery    STM32F407G-DISC1：STM32F407VGT6，-DSTM32F407xx -DBOARD_DISCOVERY=1
# 每块板子使用的 MCU 与两个 Keil 目标相同（tools/keil/gen_keil_project.py）。
param([string]$Cmsis = '', [switch]$Discovery, [string[]]$Only = @(), [string]$Out = '', [string[]]$Define = @())
$ErrorActionPreference = 'Stop'
$root = Resolve-Path "$PSScriptRoot\..\.."
$fw = Join-Path $root 'firmware\stm32'
$py = if ($env:AB_PYTHON) { $env:AB_PYTHON } else { 'python' }
$cc = if ($env:CC_ARM) { $env:CC_ARM -split ' ' } else { @($py, '-m', 'ziglang', 'cc') }

$cmsisInc = if ($Cmsis) { @("-I$Cmsis") } else {
    @("-I$fw\third_party\cmsis\Core\Include", "-I$fw\third_party\cmsis\Device\ST\STM32F4xx\Include") }
$inc = $cmsisInc + @("-I$fw\src\board", "-I$fw\src\sys", "-I$fw\src\drv", "-I$fw\src\bsp", "-I$fw\src\audio",
         "-I$fw\src\practice", "-I$fw\src\app", "-I$fw\src\port", "-I$fw\third_party\fatfs",
         "-I$fw\third_party\minimp3", "-I$fw\third_party\stm32f4xx_hal_driver\Inc", "-I$root\shared")
$mcu = if ($Discovery) { 'STM32F407xx' } else { 'STM32F429xx' }
$flags = @('-target', 'arm-linux-musleabihf', '-mcpu=cortex_m4', '-mthumb', '-mfloat-abi=hard',
           '-std=c11', '-O2', '-c', '-Wall', '-Wextra', '-Wno-unused-parameter', '-Wno-missing-field-initializers',
           '-ffreestanding', '-ffunction-sections', '-fdata-sections',
           "-D$mcu", '-DUSE_HAL_DRIVER', '-DHSE_VALUE=8000000', "-DBOARD_DISCOVERY=$([int]$Discovery.IsPresent)")
$flags += @($Define | ForEach-Object { $_ -split ',' } | Where-Object { $_ } | ForEach-Object { "-D$($_.Trim())" })
# Same defines as the Keil targets (USE_HAL_DRIVER HSE_VALUE=8000000). One
# section per function / object, like armclang, so the link step can drop
# what is not used the way armlink does.
# 与 Keil 目标相同的宏定义（USE_HAL_DRIVER HSE_VALUE=8000000）。与 armclang
# 一样，每个函数 / 对象单独一个段，这样链接检查就能像 armlink 那样去掉未用部分。

$srcs = Get-ChildItem -Recurse "$fw\src" -Filter *.c | Where-Object { $_.Name -ne 'afile_stdio.c' }
$srcs += Get-Item "$fw\third_party\fatfs\ff.c", "$fw\third_party\fatfs\ffunicode.c"
# Keil's system_stm32f4xx.c of this board (SystemInit, SystemCoreClock), from keil/RTE.
# 本板子的 Keil system_stm32f4xx.c（SystemInit、SystemCoreClock），来自 keil/RTE。
$srcs += Get-Item (Join-Path $root ("keil\RTE\Device\" + $(if ($Discovery) { 'STM32F407VGTx' } else { 'STM32F429VITx' }) + "\system_stm32f4xx.c"))
$hal = @(Get-ChildItem "$fw\third_party\stm32f4xx_hal_driver\Src" -Filter *.c)
if ($Only.Count) {
    $want = $Only | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim() } | Where-Object { $_ }
    $srcs = @($srcs | Where-Object { $want -contains $_.Name })
    $hal = @()
    if ($srcs.Count -ne $want.Count) { Write-Host "FAIL -Only: some files not found: $($want -join ', ')"; exit 1 }
}
# -Out may be relative: make it absolute (the compiler runs as a child process
# whose working folder is not PowerShell's current location).
# -Out 可以是相对路径：把它转成绝对路径（编译器作为子进程运行，其工作目录不是
# PowerShell 的当前位置）。
if ($Out -and -not [IO.Path]::IsPathRooted($Out)) { $Out = Join-Path (Get-Location).Path $Out }
$out = if ($Out) { $Out } else { Join-Path $root $(if ($Discovery) { 'build\compile_check_disco' } else { 'build\compile_check' }) }
if (Test-Path $out) { Get-ChildItem $out -Filter *.o | Remove-Item -Force }
New-Item -ItemType Directory -Force $out | Out-Null
$fail = 0; $warn = 0
# Run the compiler as a child process and read its stdout + stderr directly:
# with "& cc 2>&1", Windows PowerShell 5.1 loses the warnings when the caller
# redirects this script's output (*> file, | ...).
# 以子进程方式运行编译器并直接读取其 stdout + stderr：使用 "& cc 2>&1" 时，
# 一旦调用者重定向本脚本的输出（*> 文件、| ...），Windows PowerShell 5.1 会丢失警告。
function Invoke-CC([string[]]$ccArgs) {
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $cc[0]
    $psi.Arguments = (($cc[1..($cc.Length - 1)] + $ccArgs) | ForEach-Object { '"' + ($_ -replace '"', '\"') + '"' }) -join ' '
    $psi.UseShellExecute = $false; $psi.RedirectStandardError = $true; $psi.RedirectStandardOutput = $true
    $p = [System.Diagnostics.Process]::Start($psi)
    $errTask = $p.StandardError.ReadToEndAsync()
    $stdout = $p.StandardOutput.ReadToEnd(); $p.WaitForExit()
    [pscustomobject]@{ Code = $p.ExitCode; Text = ($stdout + $errTask.Result).Trim() }
}
foreach ($s in $srcs) {
    $o = Join-Path $out ($s.BaseName + '.o')
    $r = Invoke-CC ($flags + $inc + @($s.FullName, '-o', $o))
    $text = $r.Text
    if ($r.Code -ne 0) { $fail++; Write-Host "FAIL $($s.Name)"; Write-Host $text }
    elseif ($text) { $warn++; Write-Host "WARN $($s.Name)"; Write-Host $text }
    else { Write-Host "ok   $($s.Name)" }
}
# ST's HAL: vendored unchanged, so its warnings are counted apart and do not
# fail the check. / ST 的 HAL：原样随仓库提供，其警告单独计数，不会使检查失败。
$halWarn = 0
foreach ($s in $hal) {
    $o = Join-Path $out ('hal_' + $s.BaseName + '.o')
    $r = Invoke-CC ($flags + $inc + @($s.FullName, '-o', $o))
    if ($r.Code -ne 0) { $fail++; Write-Host "FAIL HAL $($s.Name)"; Write-Host $r.Text }
    elseif ($r.Text) { $halWarn++ }
}
if ($hal.Count) { Write-Host "ok   HAL v1.8.6: $($hal.Count) files compiled ($halWarn with warnings from ST's code)" }
# The Keil startup file of this board (committed in keil/RTE/Device/) must
# give a 24 KB stack: minimp3 needs ~16.7 KB, the worst chain ~19 KB. The
# pack default is 0x400, which hard-faults on the first MP3 frame.
# 本板子的 Keil 启动文件（已提交在 keil/RTE/Device/ 中）必须提供 24 KB 的栈：
# minimp3 需要约 16.7 KB，最深的调用链约 19 KB。器件包的默认值是 0x400，
# 会在解码第一个 MP3 帧时产生 HardFault。
$dev = if ($Discovery) { 'STM32F407VGTx\startup_stm32f407xx.s' } else { 'STM32F429VITx\startup_stm32f429xx.s' }
$startup = Join-Path $root "keil\RTE\Device\$dev"
if (-not (Test-Path $startup)) { $fail++; Write-Host "FAIL $startup is missing (docs/keil_setup.md section 3)" }
elseif (-not (Select-String -Path $startup -Pattern '^Stack_Size\s+EQU\s+0x0*6000\b' -Quiet)) {
    $fail++; Write-Host "FAIL $startup`: Stack_Size is not 0x6000 (docs/keil_setup.md section 3)" }
else { Write-Host "ok   Stack_Size 0x6000 in keil\RTE\Device\$dev" }
# ...and the board's scatter file must still make armlink check it (link error if < 0x6000)
# ……并且本板子的分散加载文件必须仍然让 armlink 检查它（小于 0x6000 时链接报错）
$sct = Join-Path $root ("keil\" + $(if ($Discovery) { 'AudioBuddy_F407.sct' } else { 'AudioBuddy_F429.sct' }))
if (-not (Select-String -Path $sct -Pattern '^\s*ScatterAssert\(ImageLength\(RW_STACK\)\s*>=\s*0x6000\)' -Quiet)) {
    $fail++; Write-Host "FAIL $sct`: the ScatterAssert on RW_STACK (>= 0x6000) is missing" }
else { Write-Host "ok   ScatterAssert(ImageLength(RW_STACK) >= 0x6000) in $(Split-Path $sct -Leaf)" }

# Link step: whole firmware + HAL against the board's memory sizes (not with -Only).
# 链接检查：整个固件 + HAL，对照本板子的存储器大小（使用 -Only 时不做）。
if (-not $Only.Count -and -not $fail) {
    $lk = & $py "$PSScriptRoot\link_check.py" --objs $out --board $(if ($Discovery) { 'discovery' } else { 'pcb' }) --startup $startup 2>&1
    $lk | ForEach-Object { Write-Host $_ }
    if ($LASTEXITCODE -ne 0) { $fail++ }
}

$extra = if ($Define.Count) { ' ' + ($Define -join ' ') } else { '' }
Write-Host "`n$mcu, BOARD_DISCOVERY=$([int]$Discovery.IsPresent)$($extra): $($srcs.Count) files, $fail failed, $warn with warnings"
if ($fail) { exit 1 }
