/*
 * main.c -- Audio Buddy firmware entry point.
 *
 * Super-loop design (no RTOS): DMA + interrupts move audio, everything else
 * runs cooperatively in app_loop(). No function in the loop may block for
 * more than ~20 ms (the output FIFO holds ~46 ms at 44.1 kHz).
 * See docs/architecture.md for the module map.
 *
 * Boot order:
 *   1. Reset_Handler (startup file) -> SystemInit() (CMSIS) -> main().
 *   2. board_init() (board/board.c): clock_init() (PLL, 168 MHz), systime_init()
 *      (SysTick 1 ms + DWT), NVIC priority grouping, Discovery-board part
 *      parking, then debug_init() (USART1 log). LOGx works only after this.
 *   3. app_init(): settings, drivers, audio engine, UI (app/app.c).
 *   4. app_loop() forever. It returns after one pass; all waiting is done by
 *      polling timestamps, never by blocking.
 *
 * This file also holds the Cortex-M4 fault handlers. They override the weak
 * default handlers of the startup file (which would just spin forever) so a
 * crash prints the fault status registers on the debug UART and then resets.
 *
 * HINT: if the device resets "randomly", connect the debug UART (115200 8N1)
 *       and look for an "ASSERT ...main.c:..." line with CFSR/HFSR. Decode CFSR
 *       with the ARM Cortex-M4 Generic User Guide or with Keil's
 *       Peripherals > Core Peripherals > Fault Reports window.
 */
#include "board.h"
#include "app.h"
#include "debug.h"
#include "stackcheck.h"

int main(void)
{
    board_init();
    /* SystemCoreClock is set by clock_init() to SYSCLK_HZ (168 MHz), so this
     * line also confirms the PLL setup ran. */
    LOGI("main", "boot, core %lu Hz", (unsigned long)SystemCoreClock);
    stackcheck_report();        /* "stack 0x6000 bytes in CCM, ok": see sys/stackcheck.h */
    app_init();
    /* HINT: never put a long blocking call here or inside app_loop(): the
     *       audio output FIFO drains in tens of ms and underruns are audible. */
    for (;;) app_loop();
}

/* ---- fault handlers: print where it happened, then reset ---------------- */
#include <stdio.h>

/*
 * Common body of all four fault handlers.
 *   what : short text naming the fault type (printed first).
 * Never returns: debug_assert_fail() prints synchronously, halts at a
 * breakpoint if a debugger is attached, then calls NVIC_SystemReset().
 *
 * Registers printed (all in the System Control Block):
 *   CFSR  - Configurable Fault Status: MemManage (bits 7:0), BusFault (15:8),
 *           UsageFault (31:16) cause flags. The most useful one.
 *   HFSR  - HardFault Status: FORCED (bit 30) = a lower fault escalated.
 *   BFAR  - BusFault address (valid only if CFSR.BFARVALID, bit 15).
 *   MMFAR - MemManage fault address (valid only if CFSR.MMARVALID, bit 7).
 *
 * The buffer is static so the message is not built in a possibly broken
 * stack (a stack overflow is a likely HardFault cause here: minimp3 needs
 * ~17 KB of stack per frame, see docs/architecture.md section 6).
 */
static void fault(const char *what)
{
    /* interrupts do not run inside a fault, so print synchronously via debug_assert_fail */
    static char msg[160];
    snprintf(msg, sizeof msg, "%s CFSR=%08lx HFSR=%08lx BFAR=%08lx MMFAR=%08lx", what,
             (unsigned long)SCB->CFSR, (unsigned long)SCB->HFSR, (unsigned long)SCB->BFAR, (unsigned long)SCB->MMFAR);
    /* __FILE__/__LINE__ point here, not at the faulting code: use the CFSR
     * flags plus the stacked PC (read it in the debugger) to find the culprit. */
    debug_assert_fail(__FILE__, __LINE__, msg);        /* prints, breakpoint, reset */
}

/* Names must match the vector table entries of the startup file exactly,
 * otherwise the weak defaults stay in use. MemManage/BusFault/UsageFault
 * reach their own handler only if enabled in SCB->SHCSR (this firmware does
 * not enable them), else they escalate to HardFault with HFSR.FORCED set. */
void HardFault_Handler(void)  { fault("HardFault (stack overflow? see docs/troubleshooting.md)"); }
void MemManage_Handler(void)  { fault("MemManage"); }
void BusFault_Handler(void)   { fault("BusFault"); }
void UsageFault_Handler(void) { fault("UsageFault"); }
