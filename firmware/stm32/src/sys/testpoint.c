/*
 * testpoint.c -- set up the two scope test points (see testpoint.h and
 * docs/testpoints.md). Empty unless AB_TESTPOINTS=1.
 * testpoint.c —— 设置两个示波器测试点（见 testpoint.h 和
 * docs/testpoints.zh-CN.md）。除非 AB_TESTPOINTS=1，否则为空。
 */
#include "testpoint.h"

#if AB_TESTPOINTS
#include "debug.h"

void testpoint_init(void)
{
    /* Port clocks are already on (board_init). Low first, then output, so the
     * pin never shows a false pulse. Very high speed: sharp edges for the
     * scope (the pin drives only a probe).
     * 端口时钟已打开（board_init）。先写低电平再设为输出，这样引脚不会出现
     * 假脉冲。最高速度：给示波器陡峭的边沿（该引脚只驱动探头）。 */
    GPIO_InitTypeDef g = {0};
    g.Mode  = GPIO_MODE_OUTPUT_PP;
    g.Pull  = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    TP1_LOW();
    g.Pin = AB_GPIO_MASK(PIN_TP1);
    HAL_GPIO_Init(AB_GPIO_PORT(PIN_TP1), &g);
    TP2_LOW();
    g.Pin = AB_GPIO_MASK(PIN_TP2);
    HAL_GPIO_Init(AB_GPIO_PORT(PIN_TP2), &g);
}

void testpoint_report(void)
{
    LOGI("tp", "test points on: TP1 %s = audio refill, TP2 %s = USB interrupt", TP1_WHERE, TP2_WHERE);
}
#endif
