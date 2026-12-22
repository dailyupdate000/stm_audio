# build.ps1 -- build and run the PC unit tests and the abtool utility.
# build.ps1 —— 编译并运行 PC 端单元测试和 abtool 工具。
#
# Needs any C compiler. Tried in this order:
# 需要任意一个 C 编译器。按以下顺序尝试：
#   1. $env:CC (e.g. "gcc", "clang", "zig cc")
#      $env:CC（例如 "gcc"、"clang"、"zig cc"）
#   2. gcc / clang on PATH (MSYS2, LLVM, MinGW)
#      PATH 中的 gcc / clang（MSYS2、LLVM、MinGW）
#   3. "python -m ziglang cc"  (pip install ziglang  -- a 50 MB self-contained compiler,
#      works offline once installed; tools/offline/ explains how to keep a copy)
#      "python -m ziglang cc"（pip install ziglang —— 一个 50 MB 的自包含编译器，
#      安装后可离线使用；tools/offline/ 说明了如何保留一份副本）
#
# Usage:  powershell -ExecutionPolicy Bypass -File tests\host\build.ps1 [-NoRun]
# 用法：  powershell -ExecutionPolicy Bypass -File tests\host\build.ps1 [-NoRun]
param([switch]$NoRun)
$ErrorActionPreference = 'Stop'
$root = Resolve-Path "$PSScriptRoot\..\.."
$out  = Join-Path $root 'build\host'
New-Item -ItemType Directory -Force $out | Out-Null

function Find-CC {
    if ($env:CC) { return $env:CC -split ' ' }
    foreach ($c in 'gcc', 'clang') { if (Get-Command $c -ErrorAction SilentlyContinue) { return @($c) } }
    foreach ($py in @("$env:AB_PYTHON", 'python', 'py')) {
        if (-not $py) { continue }
        if (Get-Command $py -ErrorAction SilentlyContinue) {
            & $py -m ziglang version 2>$null | Out-Null
            if ($LASTEXITCODE -eq 0) { return @($py, '-m', 'ziglang', 'cc') }
        }
    }
    throw "No C compiler found. Install gcc/clang, or: python -m pip install ziglang"
}

$cc = Find-CC
$fw = Join-Path $root 'firmware\stm32'
$inc = @("-I$fw\src\port", "-I$fw\src\audio", "-I$fw\src\practice", "-I$fw\src\app", "-I$fw\src\drv",
         "-I$fw\third_party\minimp3", "-I$root\shared", "-I$root\tests\host")
$flags = @('-DHOST_BUILD', '-std=c11', '-O2', '-g', '-Wall', '-Wextra', '-Wno-unused-function', '-Wno-missing-field-initializers')
$common = @("$fw\src\audio\timestretch.c", "$fw\src\audio\resampler.c", "$fw\src\audio\wav.c",
            "$fw\src\audio\mp3_reader.c", "$fw\src\audio\source.c", "$fw\src\audio\subtitle.c", "$fw\src\practice\review.c",
            "$fw\src\practice\fft.c", "$fw\src\practice\features.c", "$fw\src\practice\vad.c",
            "$fw\src\practice\dtw.c", "$fw\src\practice\compare.c", "$fw\src\practice\intonation.c",
            "$fw\src\app\click.c", "$fw\src\audio\rate3.c", "$root\tests\host\afile_stdio.c")

$exe = if ($IsWindows -or $env:OS -eq 'Windows_NT') { '.exe' } else { '' }

function Invoke-CC([string[]]$srcs, [string]$target) {
    $cmd = $cc + $flags + $inc + $srcs + @('-o', $target, '-lm')
    if ($cc -contains 'ziglang') { $cmd = $cmd | Where-Object { $_ -ne '-lm' } }
    Write-Host "cc -> $target"
    $ErrorActionPreference = 'Continue'
    & $cmd[0] $cmd[1..($cmd.Length - 1)]
    if ($LASTEXITCODE -ne 0) { throw "compile failed: $target" }
}

Invoke-CC ($common + @("$fw\src\drv\bt_module.c", "$fw\src\drv\usb_std.c", "$fw\src\drv\usb_msc.c", "$fw\src\drv\usb_hid.c",
                       "$root\tests\host\test_main.c", "$root\tests\host\test_usb.c", "$root\tests\host\test_hid.c", "$root\tests\host\synth.c")) (Join-Path $out "unit_tests$exe")
Invoke-CC ($common + @("$root\tools\abtool\abtool.c")) (Join-Path $out "abtool$exe")

if (-not $NoRun) {
    Push-Location $out
    try { & (Join-Path $out "unit_tests$exe"); if ($LASTEXITCODE -ne 0) { throw "unit tests failed" } }
    finally { Pop-Location }
}
