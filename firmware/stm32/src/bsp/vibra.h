/*
 * vibra.h -- vibration patterns on the coin motor (non-blocking).
 * Pattern ids are also sent to the smartwatch (struct link_alert.pattern),
 * so a watch app can reproduce the same rhythm on the wrist.
 * vibra.h —— 纽扣振动马达上的振动模式（非阻塞）。
 * 模式 id 也会发送给智能手表（struct link_alert.pattern），
 * 这样手表应用可以在手腕上重现同样的节奏。
 */
#ifndef VIBRA_H
#define VIBRA_H

#include <stdint.h>

typedef enum {
    VIB_TICK = 0,       /* 30 ms: button / encoder feedback / 30 ms：按键/编码器反馈 */
    VIB_SHORT,          /* 120 ms                                     */
    VIB_DOUBLE,         /* 2 x 120 ms: "stopped", "your turn" / 2 x 120 ms：“已停止”、“轮到你了” */
    VIB_LONG,           /* 600 ms                                     */
    VIB_TRIPLE,         /* 3 x 150 ms: interval timer / 3 x 150 ms：间隔定时器 */
    VIB_SUCCESS,        /* long-short: good practice score / 一长一短：练习得分良好 */
    VIB_ERROR,          /* 5 x 60 ms: wrong parts found / error / 5 x 60 ms：发现错误部分/出错 */
    VIB_TIMER,          /* 3 x 400 ms: countdown / alarm finished / 3 x 400 ms：倒计时/闹钟结束 */
    VIB_HEARTBEAT,      /* soft double pulse: low battery / 轻柔的双脉冲：电量低 */
    VIB_COUNT
} vib_pattern_t;

void vibra_init(void);
void vibra_play(vib_pattern_t p);
void vibra_stop(void);
void vibra_update(uint32_t now_ms);      /* call from the main loop / 在主循环中调用 */
void vibra_set_strength(uint32_t pct);   /* 30..100, user setting / 30..100，用户设置 */
void vibra_enable(int on);               /* global on/off (silent mode) / 全局开关（静音模式） */
int  vibra_busy(void);
const char *vibra_name(vib_pattern_t p);

#endif
