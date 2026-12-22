/*
 * platform.h -- the only place where target vs. host (PC test) builds differ.
 * platform.h —— 目标板构建与主机（PC 测试）构建之间存在差异的唯一位置。
 *
 * Portable modules (audio/, practice/, app/click.c, ...) include this file
 * instead of stm32f4xx.h, so they also build on a PC for unit tests and for
 * the tools/abtool command-line program. Define HOST_BUILD for PC builds.
 * 可移植模块（audio/、practice/、app/click.c 等）包含本文件而不是
 * stm32f4xx.h，因此它们也能在 PC 上编译，用于单元测试和 tools/abtool
 * 命令行程序。PC 构建时请定义 HOST_BUILD。
 */
#ifndef PLATFORM_H
#define PLATFORM_H

#include <stdint.h>
#include <stddef.h>

#if defined(HOST_BUILD)
  #define AB_CCM                    /* plain RAM on the PC / PC 上就是普通 RAM */
  #define AB_FAST
  #define AB_CRITICAL_ENTER()       ((void)0)
  #define AB_CRITICAL_EXIT()        ((void)0)
#else
  /* Core Coupled Memory: 64 KB, zero wait state, NOT reachable by DMA.
   * Use it for large DSP work buffers only (never for I2S/SPI DMA buffers).
   * The ".bss." prefix makes armclang treat it as zero-initialised data;
   * keil/AudioBuddy_F429.sct / _F407.sct place .bss.ccmram in RW_IRAM2
   * (0x10000000); the stack follows in RW_STACK.
   * 内核耦合存储器（Core Coupled Memory，CCM）：64 KB，零等待周期，DMA 无法访问。
   * 只用于大型 DSP 工作缓冲区（绝不能用于 I2S/SPI 的 DMA 缓冲区）。
   * ".bss." 前缀使 armclang 将其视为零初始化数据；分散加载文件
   * keil/AudioBuddy_F429.sct / _F407.sct 把 .bss.ccmram 放在 RW_IRAM2
   * （0x10000000）；栈紧随其后，位于 RW_STACK。 */
  #define AB_CCM  __attribute__((section(".bss.ccmram")))
  #define AB_FAST                   /* per-function optimisation is set in Keil per file / 按函数的优化级别在 Keil 中按文件设置 */
  #include "cmsis_compiler.h"
  #define AB_CRITICAL_ENTER()       uint32_t _pm = __get_PRIMASK(); __disable_irq()
  #define AB_CRITICAL_EXIT()        __set_PRIMASK(_pm)
#endif

#define AB_ARRAY_LEN(a)     (sizeof(a) / sizeof((a)[0]))
#define AB_MIN(a, b)        ((a) < (b) ? (a) : (b))
#define AB_MAX(a, b)        ((a) > (b) ? (a) : (b))
#define AB_CLAMP(x, lo, hi) ((x) < (lo) ? (lo) : (x) > (hi) ? (hi) : (x))

static inline int16_t ab_sat16(int32_t x)
{
    return (int16_t)(x > 32767 ? 32767 : x < -32768 ? -32768 : x);
}

#endif
