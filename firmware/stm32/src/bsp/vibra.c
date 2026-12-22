/* vibra.c -- see vibra.h
 * vibra.c —— 参见 vibra.h
 *
 * Haptic patterns for the coin vibration motor (ERM). Hardware: TIM3 CH4 PWM
 * on PB1 -> Q1 MOSFET -> motor (drv/periph.c, vib_pwm_*).
 * 纽扣振动马达（ERM，偏心转子马达）的触感振动模式。硬件：PB1 上的 TIM3 CH4
 * PWM -> Q1 MOSFET -> 马达（drv/periph.c，vib_pwm_*）。
 *
 * A pattern is a list of {duration ms, level %} steps ending with {0, 0}.
 * vibra_play() starts the first step; vibra_update(now) must be called from
 * the main loop (every few ms) to advance the steps. Nothing blocks and no
 * interrupt is used, so step timing jitters by one main-loop pass -- fine
 * for a motor that needs ~20 ms to spin up anyway.
 * 一个模式是由若干 {持续时间 ms, 强度 %} 步骤组成的列表，以 {0, 0} 结尾。
 * vibra_play() 启动第一步；必须在主循环中（每隔几 ms）调用
 * vibra_update(now) 来推进各步。整个过程不阻塞、不使用中断，因此每步的
 * 时间会有一次主循环周期的抖动 —— 对一个本来就需要约 20 ms 才能转起来的
 * 马达来说，这完全没问题。
 *
 * HINT: patterns shorter than ~30 ms ("tick") may not be felt with a weak
 * motor; raise the strength setting before lengthening the pattern.
 * 提示：短于约 30 ms 的模式（"tick"）在马达较弱时可能感觉不到；先调高强度
 * 设置，再考虑加长模式。
 * HINT: if the motor keeps running after a pattern, vibra_update() is not
 * being called (main loop stuck or the call was removed).
 * 提示：如果模式结束后马达仍在转，说明 vibra_update() 没有被调用（主循环
 * 卡住了，或者这个调用被删掉了）。
 */
#include "vibra.h"
#include "periph.h"
#include "systime.h"

typedef struct { uint16_t ms; uint8_t level; } step_t;   /* level in % of strength, 0 = off / level 为强度的百分比，0 = 关 */

/* Pattern tables, indexed by vib_pattern_t (order must match vibra.h). */
/* 模式表，以 vib_pattern_t 为索引（顺序必须与 vibra.h 一致）。 */
#define END {0, 0}
static const step_t p_tick[]      = { {30, 100}, END };
static const step_t p_short[]     = { {120, 100}, END };
static const step_t p_double[]    = { {120, 100}, {120, 0}, {120, 100}, END };
static const step_t p_long[]      = { {600, 100}, END };
static const step_t p_triple[]    = { {150, 100}, {120, 0}, {150, 100}, {120, 0}, {150, 100}, END };
static const step_t p_success[]   = { {400, 100}, {150, 0}, {120, 100}, END };
static const step_t p_error[]     = { {60, 100}, {60, 0}, {60, 100}, {60, 0}, {60, 100}, {60, 0}, {60, 100}, {60, 0}, {60, 100}, END };
static const step_t p_timer[]     = { {400, 100}, {250, 0}, {400, 100}, {250, 0}, {400, 100}, END };
static const step_t p_heartbeat[] = { {80, 60}, {100, 0}, {80, 60}, END };

static const step_t *const k_patterns[VIB_COUNT] = {
    p_tick, p_short, p_double, p_long, p_triple, p_success, p_error, p_timer, p_heartbeat,
};
static const char *const k_names[VIB_COUNT] = {           /* printed by the console "vib" command / 由控制台 "vib" 命令打印 */
    "tick", "short", "double", "long", "triple", "success", "error", "timer", "heartbeat",
};

static const step_t *s_cur;                               /* current step, 0 = idle / 当前步骤，0 = 空闲 */
static uint32_t s_step_t0, s_strength = 80;               /* step start (ms), max duty % / 步骤开始时间（ms），最大占空比 % */
static int s_enabled = 1;

void vibra_init(void) { vib_pwm_init(); s_cur = 0; }

/* Set the PWM for a step level 0..100 %. */
/* 按步骤强度 0..100 % 设置 PWM。 */
static void apply(uint8_t level)
{
    /* ERM motors need ~30 % duty to start spinning: map 1..100 -> 30..strength */
    /* ERM 马达需要约 30 % 占空比才能转起来：把 1..100 映射到 30..strength */
    vib_pwm_set(level ? 30u + (s_strength - 30u) * level / 100u : 0u);
}

/* Start pattern p, replacing any pattern in progress. Ignored when disabled. */
/* 启动模式 p，替换正在进行的模式。振动被禁用时忽略。 */
void vibra_play(vib_pattern_t p)
{
    if (!s_enabled || (unsigned)p >= VIB_COUNT) return;
    s_cur = k_patterns[p];
    s_step_t0 = millis();
    apply(s_cur->level);
}

void vibra_stop(void) { s_cur = 0; vib_pwm_set(0); }
int  vibra_busy(void) { return s_cur != 0; }

/* Advance to the next step when the current one has lasted long enough.
 * `now` = millis(); unsigned subtraction keeps it correct across wrap-around.
 * 当前步骤持续足够长时间后，前进到下一步。
 * `now` = millis()；无符号减法保证计数回绕时仍然正确。 */
void vibra_update(uint32_t now)
{
    if (!s_cur) return;
    if ((uint32_t)(now - s_step_t0) < s_cur->ms) return;
    s_cur++;
    s_step_t0 = now;
    if (s_cur->ms == 0) { vibra_stop(); return; }         /* END marker reached / 到达 END 结束标记 */
    apply(s_cur->level);
}

/* Maximum duty in %, clamped to 30..100 (below 30 the motor would not start). */
/* 最大占空比（%），限制在 30..100（低于 30 马达无法启动）。 */
void vibra_set_strength(uint32_t pct)
{
    if (pct < 30u) pct = 30u;
    if (pct > 100u) pct = 100u;
    s_strength = pct;
}

void vibra_enable(int on) { s_enabled = on; if (!on) vibra_stop(); }
const char *vibra_name(vib_pattern_t p) { return (unsigned)p < VIB_COUNT ? k_names[p] : "?"; }
