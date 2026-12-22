/*
 * stackcheck.h -- report at boot how big the linked stack really is
 * (target builds only).
 *
 * The stack size is not set in C. It comes from Stack_Size in the Keil
 * startup file (keil/RTE/Device/<device>/startup_stm32f4xxxx.s, committed
 * with 0x6000 = 24 KB; minimp3 needs ~16.7 KB, the worst chain ~19 KB).
 * The scatter files already make the LINK fail if the stack is smaller
 * (ScatterAssert on region RW_STACK). This report is the visible
 * confirmation on the debug UART, so nobody has to open the startup file's
 * Configuration Wizard to check it.
 *
 * Caller: main(), once, right after the boot line.
 */
#ifndef STACKCHECK_H
#define STACKCHECK_H

#include <stdint.h>

#define STACK_NEEDED_BYTES  0x6000u     /* the same value as the ScatterAssert in keil/AudioBuddy_F429.sct and _F407.sct */

uint32_t stackcheck_bytes(void);        /* size of the linked stack, 0 = could not be determined */
void     stackcheck_report(void);       /* one log line on the debug UART */

#endif
