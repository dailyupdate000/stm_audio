/* rtc.c -- see rtc.h
 *
 * The on-chip RTC (calendar in BCD registers TR/DR) in the backup domain.
 * Clock: LSE 32.768 kHz crystal (PC14/PC15, Y2 on the PCB) if it starts
 * within 2 s, otherwise the internal LSI (~32 kHz, but it drifts by several
 * percent -- vibration timers and file times will be off). With a backup
 * battery on VBAT the RTC keeps running through resets and power-off, and
 * rtc_init() then leaves it untouched.
 *
 * Wake-up timer -> EXTI line 22 -> RTC_WKUP_IRQn; used to wake the CPU
 * from sleep/stop for the vibration timer (app/vibtimer.c).
 *
 * Write protection: most RTC registers are locked after reset. Writing them
 * needs PWR_CR.DBP = 1 (backup-domain access) and the key 0xCA, 0x53 in
 * RTC_WPR; any other value re-locks. Calendar writes also need INIT mode.
 *
 * HINT: if the clock is "stuck" at 2026-01-01 after every power cycle, there
 * is no VBAT backup (or the backup domain was reset). If rtc_init() takes 2 s
 * at boot, the LSE crystal is not oscillating (check load caps / layout, or
 * that the crystal is fitted at all on a DISC1 board).
 */
#include "rtc.h"
#include "board.h"
#include "systime.h"

static int s_lsi;                                       /* 1 = running from LSI (less accurate) */

static uint8_t bcd2bin(uint32_t v) { return (uint8_t)((v >> 4) * 10u + (v & 0xFu)); }
static uint32_t bin2bcd(uint32_t v) { return ((v / 10u) << 4) | (v % 10u); }

/* Unlock RTC registers for writing (see the top of the file). */
static void unlock(void)
{
    PWR->CR |= PWR_CR_DBP;
    RTC->WPR = 0xCA;
    RTC->WPR = 0x53;
}
static void lock(void) { RTC->WPR = 0xFF; }             /* any wrong key re-enables protection */

/* RSF = the shadow registers that TR/DR reads come from have been refreshed
 * from the calendar. RM0090 (RTC "Reading the calendar"): after a system
 * reset, after leaving init mode and after waking from STOP, software must
 * clear RSF and wait for it to be set again before reading TR/DR, or it may
 * get a stale time. Takes 2 RTCCLK periods (~61 us). The guard is an
 * iteration count, not millis(), because this also runs in the wake-up ISR
 * (still on the 16 MHz HSI after STOP). */
static void wait_sync(void)
{
    unlock();
    RTC->ISR &= ~RTC_ISR_RSF;                           /* rc_w0: needs the unlock */
    lock();
    for (uint32_t guard = 0; !(RTC->ISR & RTC_ISR_RSF) && guard < 200000u; guard++) { }
}

/* Start the RTC if it is not already running. Returns 1 if it uses LSI.
 * Blocking: up to 2 s waiting for the LSE crystal on a cold start. */
int rtc_init(void)
{
    RCC->APB1ENR |= RCC_APB1ENR_PWREN;
    PWR->CR |= PWR_CR_DBP;                              /* backup domain write access */

    /* INITS = the calendar has been initialised at least once (year != 0). */
    if ((RCC->BDCR & RCC_BDCR_RTCEN) && (RTC->ISR & RTC_ISR_INITS)) {
        s_lsi = (RCC->BDCR & RCC_BDCR_RTCSEL) == RCC_BDCR_RTCSEL_1;
        wait_sync();                                    /* after a system reset (RM0090) */
        return s_lsi;                                   /* already running (kept by VBAT) */
    }

    RCC->BDCR |= RCC_BDCR_LSEON;
    uint32_t t0 = millis();
    while (!(RCC->BDCR & RCC_BDCR_LSERDY) && (uint32_t)(millis() - t0) < 2000u) { }
    uint32_t prediv_s;
    /* Note: RTCSEL can be written only once after a backup-domain reset
     * (RCC_BDCR.BDRST); later writes are ignored by the hardware. */
    if (RCC->BDCR & RCC_BDCR_LSERDY) {
        RCC->BDCR = (RCC->BDCR & ~RCC_BDCR_RTCSEL) | RCC_BDCR_RTCSEL_0;   /* LSE */
        prediv_s = 255u;                                /* 32768 / 128 / 256 = 1 Hz */
        s_lsi = 0;
    } else {
        RCC->BDCR &= ~RCC_BDCR_LSEON;
        RCC->CSR |= RCC_CSR_LSION;
        while (!(RCC->CSR & RCC_CSR_LSIRDY)) { }
        RCC->BDCR = (RCC->BDCR & ~RCC_BDCR_RTCSEL) | RCC_BDCR_RTCSEL_1;   /* LSI ~32 kHz */
        prediv_s = 249u;                                /* 32000 / 128 / 250 = 1 Hz */
        s_lsi = 1;
    }
    RCC->BDCR |= RCC_BDCR_RTCEN;

    unlock();
    RTC->ISR |= RTC_ISR_INIT;                           /* enter init mode: calendar stops */
    while (!(RTC->ISR & RTC_ISR_INITF)) { }             /* INITF = registers may be written */
    /* PRER: PREDIV_A (bits 22:16) = 127 -> /128, PREDIV_S (bits 14:0) -> 1 Hz ck_spre. */
    RTC->PRER = (127u << 16) | prediv_s;
    RTC->TR = 0;                                        /* 00:00:00 */
    /* DR fields (BCD): YT/YU bits 23:16, WDU bits 15:13 (1 = Monday .. 7 = Sunday),
     * MT/MU bits 12:8, DT/DU bits 5:0. */
    RTC->DR = (bin2bcd(26) << 16) | (4u << 13) | (bin2bcd(1) << 8) | bin2bcd(1);   /* 2026-01-01, Thursday */
    RTC->CR &= ~RTC_CR_FMT;                             /* 24 h */
    RTC->ISR &= ~RTC_ISR_INIT;                          /* leave init mode: calendar runs */
    lock();
    wait_sync();                                        /* shadow registers valid again */
    return s_lsi;
}

int rtc_using_lsi(void) { return s_lsi; }

/* Read the calendar. The shadow registers latch: reading TR freezes DR until
 * DR is read, so TR must be read first to get a consistent pair. */
void rtc_get(rtc_time_t *t)
{
    uint32_t tr = RTC->TR, dr = RTC->DR;                /* reading TR locks DR until read */
    (void)RTC->DR;
    /* TR: HT/HU bits 21:16 (PM bit 22 unused in 24 h), MNT/MNU 14:8, ST/SU 6:0 */
    t->hour = bcd2bin((tr >> 16) & 0x3Fu);
    t->min  = bcd2bin((tr >> 8) & 0x7Fu);
    t->sec  = bcd2bin(tr & 0x7Fu);
    t->year = (uint16_t)(2000u + bcd2bin((dr >> 16) & 0xFFu));
    t->weekday = (uint8_t)((dr >> 13) & 7u);
    t->month = bcd2bin((dr >> 8) & 0x1Fu);
    t->day  = bcd2bin(dr & 0x3Fu);
}

/* Set date and time (console command or the UI clock screen). The caller's
 * weekday is used as-is (1..7); 0 is replaced by 1 because WDU = 0 is forbidden. */
void rtc_set(const rtc_time_t *t)
{
    unlock();
    RTC->ISR |= RTC_ISR_INIT;
    while (!(RTC->ISR & RTC_ISR_INITF)) { }
    RTC->TR = (bin2bcd(t->hour) << 16) | (bin2bcd(t->min) << 8) | bin2bcd(t->sec);
    RTC->DR = (bin2bcd(t->year % 100u) << 16) | ((uint32_t)(t->weekday ? t->weekday : 1u) << 13) |
              (bin2bcd(t->month) << 8) | bin2bcd(t->day);
    RTC->ISR &= ~RTC_ISR_INIT;
    lock();
    wait_sync();                                        /* else rtc_get() may return the old time */
}

/* Seconds since 2000-01-01 00:00:00 (valid 2000..2099; every 4th year is a
 * leap year, which is right for this range). Handy for time differences. */
uint32_t rtc_seconds(void)
{
    static const uint16_t cum[12] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334 };
    rtc_time_t t;
    rtc_get(&t);
    uint32_t y = t.year - 2000u;
    /* (y + 3) / 4 = leap days in the years before y (2000 itself was a leap year) */
    uint32_t days = y * 365u + (y + 3u) / 4u + cum[(t.month - 1u) % 12u] + t.day - 1u;
    if (t.month > 2u && (y % 4u) == 0u) days++;
    return ((days * 24u + t.hour) * 60u + t.min) * 60u + t.sec;
}

/* Arm the periodic wake-up timer: an interrupt every `seconds` (1..65536).
 * seconds = 0 only stops it. The interrupt just wakes the CPU (WFI/stop);
 * the application checks the time itself afterwards. */
void rtc_set_wakeup(uint32_t seconds)
{
    unlock();
    RTC->CR &= ~(RTC_CR_WUTE | RTC_CR_WUTIE);
    while (!(RTC->ISR & RTC_ISR_WUTWF)) { }             /* WUTWF = WUTR may be written */
    if (seconds) {
        RTC->WUTR = seconds - 1u;                       /* period = (WUTR + 1) ticks */
        RTC->CR = (RTC->CR & ~RTC_CR_WUCKSEL) | RTC_CR_WUCKSEL_2;   /* ck_spre = 1 Hz */
        RTC->ISR &= ~RTC_ISR_WUTF;
        RTC->CR |= RTC_CR_WUTE | RTC_CR_WUTIE;
        EXTI->IMR |= EXTI_IMR_MR22;                     /* RTC wakeup is EXTI line 22 */
        EXTI->RTSR |= EXTI_RTSR_TR22;
        NVIC_EnableIRQ(RTC_WKUP_IRQn);
    }
    lock();
}

/* Both the RTC flag and the EXTI pending bit must be cleared, or the
 * interrupt fires again immediately (and the CPU never sleeps).
 * This interrupt is what wakes the CPU from STOP, so it also re-syncs the
 * shadow registers before the app reads the time (vt_update()). */
void RTC_WKUP_IRQHandler(void)
{
    RTC->ISR &= ~RTC_ISR_WUTF;
    EXTI->PR = EXTI_PR_PR22;                            /* write 1 to clear */
    wait_sync();
}
