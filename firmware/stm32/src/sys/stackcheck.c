/*
 * stackcheck.c -- how big is the stack that was actually linked?
 *
 * The scatter files (keil/AudioBuddy_F429.sct / _F407.sct) put the startup
 * file's STACK area alone into execution region RW_STACK in CCM. So:
 *   bottom = Image$$RW_STACK$$Base   (armlink region symbol, generated for
 *            every execution region; armlink User Guide 100070_0611,
 *            table 6-1, p. 6-89)
 *   top    = __initial_sp            = word 0 of the vector table, which the
 *            image has at FLASH_BASE (0x08000000, see the scatter files)
 * and the stack size is top - bottom (it may include up to 4 bytes of
 * alignment padding, as STACK is 8-byte aligned).
 *
 * The symbol is referenced WEAK: linked without our scatter file it reads
 * as 0 and the size is reported as unknown, instead of a link error.
 *
 * Context: main loop, once at boot.
 */
#include "stackcheck.h"
#include "board.h"
#include "debug.h"

extern char ab_rw_stack_base[] __asm("Image$$RW_STACK$$Base") __attribute__((weak));

uint32_t stackcheck_bytes(void)
{
    uint32_t base = (uint32_t)(uintptr_t)ab_rw_stack_base;
    uint32_t top  = *(const volatile uint32_t *)FLASH_BASE;       /* initial MSP */
    if (base == 0u || top <= base || top - base > 0x10000u) return 0u; /* not inside 64 KB CCM */
    return top - base;
}

void stackcheck_report(void)
{
    uint32_t n = stackcheck_bytes();
    if (n == 0u) {
        LOGI("stack", "size unknown (no RW_STACK region): must be >= 0x%lx, docs/keil_setup.md section 3",
             (unsigned long)STACK_NEEDED_BYTES);
    } else if (n >= STACK_NEEDED_BYTES) {
        LOGI("stack", "0x%lx bytes in CCM, ok (needs 0x%lx)", (unsigned long)n, (unsigned long)STACK_NEEDED_BYTES);
    } else {
        /* cannot normally happen: the scatter file's ScatterAssert stops the
         * link first. HINT: if it does, the scatter file was changed too. */
        LOGE("stack", "ONLY 0x%lx bytes, needs 0x%lx: MP3 will crash. Fix Stack_Size in "
             "keil/RTE/Device/.../startup_*.s (docs/keil_setup.md section 3)",
             (unsigned long)n, (unsigned long)STACK_NEEDED_BYTES);
    }
}
