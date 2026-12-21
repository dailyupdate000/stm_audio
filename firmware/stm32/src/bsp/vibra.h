/*
 * vibra.h -- vibration patterns on the coin motor (non-blocking).
 * Pattern ids are also sent to the smartwatch (struct link_alert.pattern),
 * so a watch app can reproduce the same rhythm on the wrist.
 */
#ifndef VIBRA_H
#define VIBRA_H

#include <stdint.h>

typedef enum {
    VIB_TICK = 0,       /* 30 ms: button / encoder feedback          */
    VIB_SHORT,          /* 120 ms                                     */
    VIB_DOUBLE,         /* 2 x 120 ms: "stopped", "your turn"         */
    VIB_LONG,           /* 600 ms                                     */
    VIB_TRIPLE,         /* 3 x 150 ms: interval timer                 */
    VIB_SUCCESS,        /* long-short: good practice score            */
    VIB_ERROR,          /* 5 x 60 ms: wrong parts found / error       */
    VIB_TIMER,          /* 3 x 400 ms: countdown / alarm finished     */
    VIB_HEARTBEAT,      /* soft double pulse: low battery             */
    VIB_COUNT
} vib_pattern_t;

void vibra_init(void);
void vibra_play(vib_pattern_t p);
void vibra_stop(void);
void vibra_update(uint32_t now_ms);      /* call from the main loop */
void vibra_set_strength(uint32_t pct);   /* 30..100, user setting */
void vibra_enable(int on);               /* global on/off (silent mode) */
int  vibra_busy(void);
const char *vibra_name(vib_pattern_t p);

#endif
