/*
 * main.c -- Audio Buddy firmware entry point.
 * main.c —— Audio Buddy 固件入口。
 *
 * Super-loop design (no RTOS): DMA + interrupts move audio, everything else
 * runs cooperatively in app_loop(). No function in the loop may block for
 * more than ~20 ms (the output FIFO holds ~46 ms at 44.1 kHz).
 * See docs/architecture.md for the module map.
 * 超级循环设计（无 RTOS）：DMA + 中断负责搬运音频，其余一切都在
 * app_loop() 中协作运行。循环中的任何函数阻塞都不得超过约 20 ms
 * （输出 FIFO 在 44.1 kHz 下只能容纳约 46 ms）。
 * 模块关系图见 docs/architecture.md。
 *
 * Boot order:
 *   1. Reset_Handler (startup file) -> SystemInit() (CMSIS) -> main().
 *   2. board_init() (board/board.c): HAL_Init() (NVIC grouping, flash
 *      caches, HAL tick), clock_init() (PLL, 168 MHz), systime_init()
 *      (SysTick 1 ms at priority 6 + DWT), GPIO port clocks, Discovery-board part
 *      parking, then debug_init() (USART1 log). LOGx works only after this.
 *   3. app_init(): settings, drivers, audio engine, UI (app/app.c).
 *   4. app_loop() forever. It returns after one pass; all waiting is done by
 *      polling timestamps, never by blocking.
 * 启动顺序：
 *   1. Reset_Handler（启动文件）-> SystemInit()（CMSIS）-> main()。
 *   2. board_init()（board/board.c）：HAL_Init()（NVIC 分组、闪存缓存、HAL 节拍）、
 *      clock_init()（PLL，168 MHz）、systime_init()（优先级 6 的 SysTick 1 ms + DWT）、
 *      GPIO 端口时钟、将 Discovery 板上的器件置于
 *      安全状态，然后 debug_init()（USART1 日志）。此后 LOGx 才可用。
 *   3. app_init()：设置、驱动、音频引擎、UI（app/app.c）。
 *   4. 永远循环调用 app_loop()。它每执行一遍就返回；所有等待都通过
 *      轮询时间戳完成，绝不阻塞。
 *
 * This file also holds the Cortex-M4 fault handlers. They override the weak
 * default handlers of the startup file (which would just spin forever) so a
 * crash prints the fault status registers on the debug UART and then resets.
 * 本文件还包含 Cortex-M4 的故障处理函数。它们覆盖启动文件中的弱定义
 * 默认处理函数（那些函数只会原地死循环），使得崩溃时会在调试 UART 上
 * 打印故障状态寄存器，然后复位。
 *
 * HINT: if the device resets "randomly", connect the debug UART (115200 8N1)
 *       and look for an "ASSERT ...main.c:..." line with CFSR/HFSR. Decode CFSR
 *       with the ARM Cortex-M4 Generic User Guide or with Keil's
 *       Peripherals > Core Peripherals > Fault Reports window.
 * 提示：如果设备“随机”复位，请连接调试 UART（115200 8N1），
 *       查找带有 CFSR/HFSR 的 "ASSERT ...main.c:..." 行。可借助
 *       ARM Cortex-M4 Generic User Guide 或 Keil 的
 *       Peripherals > Core Peripherals > Fault Reports 窗口解读 CFSR。
 */
#include "board.h"
#include "app.h"
#include "debug.h"
#include "stackcheck.h"

int main(void)
{
    board_init();
    /* SystemCoreClock is set by clock_init() to SYSCLK_HZ (168 MHz), so this
     * line also confirms the PLL setup ran.
     * SystemCoreClock 由 clock_init() 设为 SYSCLK_HZ（168 MHz），因此这一行
     * 也能确认 PLL 配置已经执行。 */
    LOGI("main", "boot, core %lu Hz", (unsigned long)SystemCoreClock);
    stackcheck_report();        /* "stack 0x6000 bytes in CCM, ok": see sys/stackcheck.h / 输出 "stack 0x6000 bytes in CCM, ok"：见 sys/stackcheck.h */
    app_init();
    /* HINT: never put a long blocking call here or inside app_loop(): the
     *       audio output FIFO drains in tens of ms and underruns are audible.
     * 提示：切勿在这里或 app_loop() 内部放置长时间阻塞的调用：
     *       音频输出 FIFO 在几十 ms 内就会耗尽，欠载（underrun）是能听出来的。 */
    for (;;) app_loop();
}

/* ---- fault handlers: print where it happened, then reset ---------------- */
/* ---- 故障处理函数：打印出错位置，然后复位 ---- */
#include <stdio.h>

/*
 * Common body of all four fault handlers.
 *   what : short text naming the fault type (printed first).
 * Never returns: debug_assert_fail() prints synchronously, halts at a
 * breakpoint if a debugger is attached, then calls NVIC_SystemReset().
 * 四个故障处理函数的公共主体。
 *   what：说明故障类型的简短文字（最先打印）。
 * 永不返回：debug_assert_fail() 同步打印，如果连接了调试器则停在
 * 断点处，然后调用 NVIC_SystemReset()。
 *
 * Registers printed (all in the System Control Block). The HAL has no API
 * for the fault status / address registers, so they are read directly
 * through the CMSIS SCB structure (core_cm4.h).
 *   CFSR  - Configurable Fault Status: MemManage (bits 7:0), BusFault (15:8),
 *           UsageFault (31:16) cause flags. The most useful one.
 *   HFSR  - HardFault Status: FORCED (bit 30) = a lower fault escalated.
 *   BFAR  - BusFault address (valid only if CFSR.BFARVALID, bit 15).
 *   MMFAR - MemManage fault address (valid only if CFSR.MMARVALID, bit 7).
 * 打印的寄存器（都位于系统控制块 System Control Block 中）。HAL 没有读取故障状态 /
 * 地址寄存器的接口，因此通过 CMSIS 的 SCB 结构体（core_cm4.h）直接读取：
 *   CFSR  - 可配置故障状态：MemManage（bits 7:0）、BusFault（15:8）、
 *           UsageFault（31:16）的原因标志。最有用的一个。
 *   HFSR  - HardFault 状态：FORCED（bit 30）= 由较低级故障升级而来。
 *   BFAR  - BusFault 地址（仅当 CFSR.BFARVALID，bit 15 置位时有效）。
 *   MMFAR - MemManage 故障地址（仅当 CFSR.MMARVALID，bit 7 置位时有效）。
 *
 * The buffer is static so the message is not built in a possibly broken
 * stack (a stack overflow is a likely HardFault cause here: minimp3 needs
 * ~17 KB of stack per frame, see docs/architecture.md section 6).
 * 缓冲区是静态的，这样消息就不会在可能已损坏的栈上构建
 * （栈溢出是这里 HardFault 的常见原因：minimp3 每帧需要约 17 KB 栈，
 * 见 docs/architecture.md 第 6 节）。
 */
static void fault(const char *what)
{
    /* interrupts do not run inside a fault, so print synchronously via debug_assert_fail */
    /* 故障处理中中断不会运行，因此通过 debug_assert_fail 同步打印 */
    static char msg[160];
    snprintf(msg, sizeof msg, "%s CFSR=%08lx HFSR=%08lx BFAR=%08lx MMFAR=%08lx", what,
             (unsigned long)SCB->CFSR, (unsigned long)SCB->HFSR, (unsigned long)SCB->BFAR, (unsigned long)SCB->MMFAR);
    /* __FILE__/__LINE__ point here, not at the faulting code: use the CFSR
     * flags plus the stacked PC (read it in the debugger) to find the culprit.
     * __FILE__/__LINE__ 指向这里，而不是出错的代码：请结合 CFSR 标志和
     * 压栈的 PC（在调试器中读取）找出元凶。 */
    debug_assert_fail(__FILE__, __LINE__, msg);        /* prints, breakpoint, reset / 打印、断点、复位 */
}

/* Names must match the vector table entries of the startup file exactly,
 * otherwise the weak defaults stay in use. MemManage/BusFault/UsageFault
 * reach their own handler only if enabled in SCB->SHCSR (this firmware does
 * not enable them), else they escalate to HardFault with HFSR.FORCED set.
 * 函数名必须与启动文件向量表中的条目完全一致，否则仍会使用弱定义的
 * 默认函数。MemManage/BusFault/UsageFault 只有在 SCB->SHCSR 中使能后
 * 才会进入各自的处理函数（本固件没有使能），否则会升级为 HardFault，
 * 并置位 HFSR.FORCED。 */
void HardFault_Handler(void)  { fault("HardFault (stack overflow? see docs/troubleshooting.md)"); }
void MemManage_Handler(void)  { fault("MemManage"); }
void BusFault_Handler(void)   { fault("BusFault"); }
void UsageFault_Handler(void) { fault("UsageFault"); }
