/*
 * stackcheck.c -- how big is the stack that was actually linked?
 * stackcheck.c -- 实际链接进来的栈有多大？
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
 * 分散加载文件（keil/AudioBuddy_F429.sct / _F407.sct）把启动文件的 STACK 区域
 * 单独放入 CCM 中的执行区域 RW_STACK。因此：
 * bottom（底）为 Image$$RW_STACK$$Base（armlink 为每个执行区域生成的区域符号；
 * armlink User Guide 100070_0611，table 6-1，p. 6-89）；
 * top（顶）为 __initial_sp，即向量表的第 0 个字，映像中位于 FLASH_BASE
 * （0x08000000，参见分散加载文件）；
 * 栈大小为 top - bottom（由于 STACK 按 8 字节对齐，其中可能包含最多 4 字节的
 * 对齐填充）。
 *
 * The symbol is referenced WEAK: linked without our scatter file it reads
 * as 0 and the size is reported as unknown, instead of a link error.
 * 该符号以弱引用（WEAK）方式引用：若链接时未使用我们的分散加载文件，它读作 0，
 * 栈大小报告为未知，而不会产生链接错误。
 *
 * Context: main loop, once at boot.
 * 上下文：主循环，启动时调用一次。
 */
#include "stackcheck.h"
#include "board.h"
#include "debug.h"

extern char ab_rw_stack_base[] __asm("Image$$RW_STACK$$Base") __attribute__((weak));

uint32_t stackcheck_bytes(void)
{
    uint32_t base = (uint32_t)(uintptr_t)ab_rw_stack_base;
    uint32_t top  = *(const volatile uint32_t *)FLASH_BASE;       /* initial MSP / 初始 MSP */
    if (base == 0u || top <= base || top - base > 0x10000u) return 0u; /* not inside 64 KB CCM / 不在 64 KB CCM 内 */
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
         * link first. HINT: if it does, the scatter file was changed too.
         * 正常情况下不会发生：分散加载文件中的 ScatterAssert 会先让链接失败。
         * 提示（HINT）：如果真的发生了，说明分散加载文件也被改动过。 */
        LOGE("stack", "ONLY 0x%lx bytes, needs 0x%lx: MP3 will crash. Fix Stack_Size in "
             "keil/RTE/Device/.../startup_*.s (docs/keil_setup.md section 3)",
             (unsigned long)n, (unsigned long)STACK_NEEDED_BYTES);
    }
}
