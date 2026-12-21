/*
 * ui.h -- OLED screens (128x64). Drawing only reads application state;
 * list screens (menu, files, settings, timer, Bluetooth...) also handle
 * their own navigation keys here.
 */
#ifndef UI_H
#define UI_H

#include <stdint.h>
#include "click.h"

enum { UI_KEY_NONE = 0, UI_KEY_UP, UI_KEY_DOWN, UI_KEY_OK, UI_KEY_BACK, UI_KEY_ALT };

void ui_splash(void);
void ui_render(void);                          /* ~10 times per second */
void ui_list_button(int key, click_event_t e);
void ui_list_encoder(int32_t delta);
void ui_process(void);                         /* every main-loop pass: background work of a screen */
/* Open the Review list (phrases due for practice, practice/review.h).
 * autostart = 1: start practising the most urgent one as soon as it is loaded. */
void ui_review_open(int autostart);
void ui_card_released(void);                    /* card removed / lent over USB: drop file jobs */

#endif
