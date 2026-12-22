English | [简体中文](README.zh-CN.md)

# Tests

| Folder | What | Run |
|---|---|---|
| `host/` | unit tests of the algorithms (time-stretch, resampler, WAV, click detector, link protocol, comparison, phrase tracker), plus the `abtool` build | `powershell -ExecutionPolicy Bypass -File tests\host\build.ps1` |
| `target/` | compile every STM32 source for Cortex-M4F (no Keil) | `powershell -ExecutionPolicy Bypass -File tests\target\compile_check.ps1 [-Discovery]` |

Results go to `build/` (ignored by git). Full description, expected results
and the hardware bring-up checklist: [../docs/testing.md](../docs/testing.md).
