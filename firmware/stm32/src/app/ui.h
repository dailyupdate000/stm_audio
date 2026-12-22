/*
 * ui.h -- OLED screens (128x64). Drawing only reads application state;
 * list screens (menu, files, settings, timer, Bluetooth...) also handle
 * their own navigation keys here.
 * ui.h —— OLED 屏幕界面（128x64）。绘制只读取应用状态；
 * 列表类屏幕（菜单、文件、设置、定时器、蓝牙……）也在这里处理
 * 各自的导航按键。
 */
#ifndef UI_H
#define UI_H

#include <stdint.h>
#include "click.h"

enum { UI_KEY_NONE = 0, UI_KEY_UP, UI_KEY_DOWN, UI_KEY_OK, UI_KEY_BACK, UI_KEY_ALT };

void ui_splash(void);
void ui_render(void);                          /* ~10 times per second / 每秒约 10 次 */
void ui_list_button(int key, click_event_t e);
void ui_list_encoder(int32_t delta);
void ui_process(void);                         /* every main-loop pass: background work of a screen / 每次主循环都调用：执行屏幕的后台工作 */
/* Open the Review list (phrases due for practice, practice/review.h).
 * autostart = 1: start practising the most urgent one as soon as it is loaded.
 * 打开复习列表（到期需要练习的短语，见 practice/review.h）。
 * autostart = 1：列表加载完成后立即开始练习最紧急的一条。 */
void ui_review_open(int autostart);
void ui_card_released(void);                    /* card removed / lent over USB: drop file jobs / 卡被拔出或通过 USB 借出：放弃文件任务 */

#endif
