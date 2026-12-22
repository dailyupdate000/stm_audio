/*
 * platform.h -- the only place where target vs. host (PC test) builds differ.
 *
 * Portable modules (audio/, practice/, app/click.c, ...) include this file
 * instead of stm32f4xx.h, so they also build on a PC for unit tests and for
 * the tools/abtool command-line program. Define HOST_BUILD for PC builds.
 */
#ifndef PLATFORM_H
#define PLATFORM_H

#include <stdint.h>
#include <stddef.h>

#if defined(HOST_BUILD)
  #define AB_CCM                    /* plain RAM on the PC */
  #define AB_FAST
  #define AB_CRITICAL_ENTER()       ((void)0)
  #define AB_CRITICAL_EXIT()        ((void)0)
#else
  /* Core Coupled Memory: 64 KB, zero wait state, NOT reachable by DMA.
   * Use it for large DSP work buffers only (never for I2S/SPI DMA buffers).
   * The ".bss." prefix makes armclang treat it as zero-initialised data;
   * keil/AudioBuddy_F429.sct / _F407.sct place .bss.ccmram in RW_IRAM2
   * (0x10000000); the stack follows in RW_STACK. */
  #define AB_CCM  __attribute__((section(".bss.ccmram")))
  #define AB_FAST                   /* per-function optimisation is set in Keil per file */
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
