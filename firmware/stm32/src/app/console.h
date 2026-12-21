/*
 * console.h -- text commands on the debug UART (115200 8N1). Type "help".
 * Handy for bring-up and automated tests: every remote action is reachable.
 */
#ifndef CONSOLE_H
#define CONSOLE_H

void console_init(void);
void console_poll(void);
void console_exec(char *line);

#endif
