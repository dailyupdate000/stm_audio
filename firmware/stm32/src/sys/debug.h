/*
 * debug.h -- debug console on USART1 (115200 8N1, interrupt driven TX ring).
 * debug.h —— USART1 上的调试控制台（115200 8N1，中断驱动的 TX 环形缓冲区）。
 *
 * LOG(...) prints "[  12.345] module: text\r\n". Set LOG_LEVEL in Keil
 * (Options > C/C++ > Define) to 0 to remove all logging from the build.
 * LOG(...) 输出 "[  12.345] module: text\r\n"。在 Keil 中
 * （Options > C/C++ > Define）将 LOG_LEVEL 设为 0，即可从构建中移除所有日志。
 *
 * Typed commands (end with Enter) go to app_console_command() in app/console.c.
 * Type "help" in a terminal (PuTTY / Tera Term / Keil Debug (printf) Viewer).
 * 键入的命令（以回车结束）交给 app/console.c 中的 app_console_command() 处理。
 * 在终端（PuTTY / Tera Term / Keil Debug (printf) Viewer）中输入 "help" 查看帮助。
 */
#ifndef DEBUG_H
#define DEBUG_H

#include <stdint.h>

#ifndef LOG_LEVEL
#define LOG_LEVEL 2     /* 0 off, 1 errors, 2 info, 3 verbose / 0 关闭，1 错误，2 信息，3 详细 */
#endif

void debug_init(void);
void debug_write(const char *s, uint32_t n);
void debug_printf(const char *fmt, ...);
/* Polls the RX ring; returns a complete line (without CR/LF) or 0. */
/* 轮询 RX 环形缓冲区；返回一整行（不含 CR/LF），没有则返回 0。 */
const char *debug_poll_line(void);

#if LOG_LEVEL >= 1
#define LOGE(tag, ...) debug_log('E', tag, __VA_ARGS__)
#else
#define LOGE(tag, ...) ((void)0)
#endif
#if LOG_LEVEL >= 2
#define LOGI(tag, ...) debug_log('I', tag, __VA_ARGS__)
#else
#define LOGI(tag, ...) ((void)0)
#endif
#if LOG_LEVEL >= 3
#define LOGV(tag, ...) debug_log('V', tag, __VA_ARGS__)
#else
#define LOGV(tag, ...) ((void)0)
#endif

void debug_log(char level, const char *tag, const char *fmt, ...);

#define ASSERT(x) do { if (!(x)) debug_assert_fail(__FILE__, __LINE__, #x); } while (0)
void debug_assert_fail(const char *file, int line, const char *expr);

#endif
