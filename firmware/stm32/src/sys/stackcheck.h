/*
 * stackcheck.h -- report at boot how big the linked stack really is
 * (target builds only).
 * stackcheck.h —— 启动时报告链接后的栈实际有多大（仅目标板构建）。
 *
 * The stack size is not set in C. It comes from Stack_Size in the Keil
 * startup file (keil/RTE/Device/<device>/startup_stm32f4xxxx.s, committed
 * with 0x6000 = 24 KB; minimp3 needs ~16.7 KB, the worst chain ~19 KB).
 * The scatter files already make the LINK fail if the stack is smaller
 * (ScatterAssert on region RW_STACK). This report is the visible
 * confirmation on the debug UART, so nobody has to open the startup file's
 * Configuration Wizard to check it.
 * 栈大小不是在 C 中设置的。它来自 Keil 启动文件中的 Stack_Size
 * （keil/RTE/Device/<device>/startup_stm32f4xxxx.s，提交的值为
 * 0x6000 = 24 KB；minimp3 需要约 16.7 KB，最深的调用链约 19 KB）。
 * 如果栈更小，分散加载文件已经会让链接失败（对区域 RW_STACK 的
 * ScatterAssert）。这个报告是在调试 UART 上可见的确认，这样就没人需要打开
 * 启动文件的 Configuration Wizard 去检查了。
 *
 * Caller: main(), once, right after the boot line.
 * 调用者：main()，紧接在启动信息行之后调用一次。
 */
#ifndef STACKCHECK_H
#define STACKCHECK_H

#include <stdint.h>

#define STACK_NEEDED_BYTES  0x6000u     /* the same value as the ScatterAssert in keil/AudioBuddy_F429.sct and _F407.sct / 与 keil/AudioBuddy_F429.sct 和 _F407.sct 中 ScatterAssert 的值相同 */

uint32_t stackcheck_bytes(void);        /* size of the linked stack, 0 = could not be determined / 链接后的栈大小，0 = 无法确定 */
void     stackcheck_report(void);       /* one log line on the debug UART / 在调试 UART 上输出一行日志 */

#endif
