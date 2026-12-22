/*
 * console.h -- text commands on the debug UART (115200 8N1). Type "help".
 * Handy for bring-up and automated tests: every remote action is reachable.
 * console.h —— 调试 UART（115200 8N1）上的文本命令。输入 "help" 查看帮助。
 * 便于板卡调试（bring-up）和自动化测试：每个遥控器操作都能通过它触发。
 */
#ifndef CONSOLE_H
#define CONSOLE_H

void console_init(void);
void console_poll(void);
void console_exec(char *line);

#endif
