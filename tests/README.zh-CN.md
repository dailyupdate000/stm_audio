[English](README.md) | 简体中文

# <a id="tests"></a>测试

| 文件夹 | 内容 | 运行方式 |
|---|---|---|
| `host/` | 算法单元测试（变速不变调、重采样器、WAV、点击检测器、链路协议、比对、短语跟踪器），以及 `abtool` 的构建 | `powershell -ExecutionPolicy Bypass -File tests\host\build.ps1` |
| `target/` | 针对 Cortex-M4F 编译全部 STM32 源文件（无需 Keil） | `powershell -ExecutionPolicy Bypass -File tests\target\compile_check.ps1 [-Discovery]` |

结果输出到 `build/`（已被 git 忽略）。完整说明、预期结果以及硬件上电调试检查清单见：[../docs/testing.zh-CN.md](../docs/testing.zh-CN.md)。
