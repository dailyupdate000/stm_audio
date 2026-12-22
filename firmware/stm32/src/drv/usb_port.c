/* usb_port.c -- see usb_port.h
 *
 * Role of the USB port, 5 V switching, and the glue between the USB drive
 * (usb_otg.c), the host driver (usb_host.c) and the keyboard / mouse layer
 * (usb_hid.c).
 *
 *            +-------------------------- adapter out, or setting off ---------+
 *            v                                                                |
 *   USBP_DEVICE --host cable 50 ms, setting on, drive stack off--> USBP_HOST --+
 *     (usb_enable/usb_poll:                                (5 V on, usbh_*, hid_*)
 *      the USB drive as before)                                   |
 *            ^                                   over-current 10 ms
 *            +------------- adapter out -------- USBP_FAULT <-----+
 *
 * "Host cable" means:
 *   Discovery  CN5 ID pin (PA10) low for 50 ms: a micro-USB OTG adapter
 *              ties ID to GND (USB OTG 2.0 supplement, ID pin; MB997 E01
 *              sheet 6: PA10 = OTG_FS_ID)
 *   PCB        TUSB320 ID pin low for 50 ms: the chip found Rd (5.1k to
 *              GND) on CC, i.e. a USB-C OTG adapter / keyboard cable, and
 *              attached as source = DFP = host (TUSB320 datasheet ID pin
 *              table 5-1 p. 4, ATTACHED_STATE register 0x09 p. 18)
 *
 * TUSB320 (PCB only). Its EN_N pin is pulled up inside the chip: while the
 * MCU does not drive it, the chip is in shutdown and only shows Rd on CC
 * (datasheet 7.4.4 p. 15), exactly like the two 5.1k resistors of the old
 * board, so charging and the USB drive work even with the MCU off. With the
 * keyboard setting on, it is enabled as a dual-role port (PORT pin open =
 * DRP): it then also offers Rp and can become the host. Start-up:
 *   EN_N low -> wait 100 ms (tI2C_EN, table 6.6 p. 7) -> check the chip ID
 *   over I2C (0x00..0x07 = "023BSUT\0", the reversed name, p. 16)
 *   -> write 0x04 to 0x45, wait 30 ms, write 0x00 (leave dead-battery mode
 *   so it presents Rp, 7.4.3 p. 14) -> running
 * The chip is enabled only while no VBUS is present, so a computer or
 * charger on the cable is never disturbed.
 *
 * 5 V (host role), PCB: CHG_DIS high (charger off, it would charge the
 * battery from its own boost), BOOST_EN high (TPS61023, VBAT -> 5 V, soft
 * start 0.7 ms, datasheet tSS p. 5), 5 ms later (next passes, no delay
 * loop) VBUS_OUT_EN low (STMPS2141: 0.5 A rated, trips at 0.6-1.0 A,
 * datasheet p. 14). Off: the same steps backwards, at once. Discovery: PC0
 * low switches the board's own STMPS2141 (CN5 VBUS), PD5 low = its
 * over-current flag.
 *
 * After the 5 V goes off, the VBUS sense pin still sees it for a while
 * (capacitors): the USB drive is held off for 500 ms so it does not start
 * on our own fading 5 V.
 *
 * HINT: the "usbhost:" line of console "status" shows the role, TUSB320
 *       state, port speed, VID:PID, the report counter (grows while you
 *       type) and errors.
 */
#include "usb_port.h"
#include "usb_otg.h"
#include "usb_host.h"
#include "usb_hid.h"
#include "board.h"
#include "gpio.h"
#include "i2c.h"
#include "systime.h"
#include "debug.h"

#define ID_DEBOUNCE_MS  50u
#define OC_DEBOUNCE_MS  10u     /* the STMPS2141 already deglitches FAULT; 10 ms more */
#define OC_BLANK_MS     30u     /* ignore FAULT while the 5 V starts (inrush) */
#define DRIVE_HOLD_MS   500u

static usbp_role_t s_role;
static uint8_t  s_id_raw, s_id, s_5v, s_ext_vbus;
static uint32_t s_id_t, s_oc_t, s_5v_t, s_drive_hold_until;

/* ------------------------------------------------------------ 5 V */
/* s_5v: 0 off, 1 boost starting (PCB), 2 on at the connector */
static void power_5v(int on, uint32_t now)
{
#if BOARD_DISCOVERY
    gpio_write(PIN_OTG_VBUS_SW, on ? 0 : 1);        /* STMPS2141 EN active low */
    s_5v = on ? 2u : 0u;
#else
    if (on) {
        gpio_write(PIN_CHG_DIS, 1);                 /* charger off first */
        gpio_write(PIN_BOOST_EN, 1);                /* VBAT -> 5 V; the switch follows in power_step() */
        s_5v = 1;
    } else {
        gpio_write(PIN_VBUS_OUT_EN, 1);
        gpio_write(PIN_BOOST_EN, 0);
        gpio_write(PIN_CHG_DIS, 0);                 /* charger may run again */
        s_5v = 0;
    }
#endif
    s_5v_t = now;
    s_oc_t = 0;
}

/* PCB: 5 ms after the boost started (soft start 0.7 ms typ), connect it to
 * the port. Not a delay loop: the audio keeps running meanwhile. */
static void power_step(uint32_t now)
{
#if !BOARD_DISCOVERY
    if (s_5v == 1u && now - s_5v_t >= 5u) {
        gpio_write(PIN_VBUS_OUT_EN, 0);             /* 5 V to the connector */
        s_5v = 2;
        s_5v_t = now;
    }
#else
    (void)now;
#endif
}

/* over-current flag (open drain, active low), debounced */
static int overcurrent(uint32_t now)
{
    if (s_5v != 2u || now - s_5v_t < OC_BLANK_MS) return 0;
    if (gpio_read(PIN_OTG_OC)) { s_oc_t = 0; return 0; }
    if (!s_oc_t) s_oc_t = now | 1u;
    return now - s_oc_t >= OC_DEBOUNCE_MS;
}

/* ------------------------------------------------------------ TUSB320 (PCB) */
#if !BOARD_DISCOVERY
enum { TC_OFF, TC_WAKE, TC_DB, TC_ON, TC_MISSING };
static uint8_t  s_tc;
static uint32_t s_tc_t;

static int tc_write(uint8_t reg, uint8_t v) { return i2c_write(TUSB320_ADDR, &reg, 1, &v, 1); }

/* 1 = the chip answers with its ID ("TUSB320" stored backwards in 0x00..0x06) */
static int tc_present(void)
{
    uint8_t a = 0, b = 0;
    if (i2c_read_reg(TUSB320_ADDR, 0x06, &a) || i2c_read_reg(TUSB320_ADDR, 0x00, &b)) return 0;
    return a == 'T' && b == '0';
}

/* Runs the TUSB320 start-up; returns 1 while a host cable is attached. */
static int tc_poll(uint32_t now, int want)
{
    switch (s_tc) {
    case TC_OFF:
        /* switch on only with no VBUS: never disturb a computer / charger.
         * EN_N must stay high >= 50 ms after VDD is valid (pin table 5-1,
         * p. 4); +3V3 rises before the MCU starts, so 100 ms after our own
         * reset is safe. */
        if (want && now >= 100u && !gpio_read(PIN_USB_VBUS)) {
            gpio_write(PIN_TC_EN, 0);
            s_tc_t = now;
            s_tc = TC_WAKE;
        }
        return 0;
    case TC_WAKE:
        if (now - s_tc_t < 110u) return 0;          /* tI2C_EN = 100 ms */
        if (!tc_present()) {
            gpio_write(PIN_TC_EN, 1);               /* back to Rd only */
            s_tc = TC_MISSING;
            LOGE("usbp", "TUSB320 not found at 0x%02X: USB keyboard off", TUSB320_ADDR);
            return 0;
        }
        tc_write(0x45, 0x04);                       /* DISABLE_RD_RP: leave dead-battery mode */
        s_tc_t = now;
        s_tc = TC_DB;
        return 0;
    case TC_DB:
        if (now - s_tc_t < 30u) return 0;
        tc_write(0x45, 0x00);                       /* normal: DRP toggles Rd / Rp */
        tc_write(0x09, 0x10);                       /* clear INTERRUPT_STATUS (flags of the steps above) */
        s_tc = TC_ON;
        LOGI("usbp", "TUSB320 on (dual role)");
        return 0;
    case TC_ON:
        if (!want && s_role != USBP_HOST) {         /* setting off: Rd only again */
            gpio_write(PIN_TC_EN, 1);
            s_tc = TC_OFF;
            return 0;
        }
        return !gpio_read(PIN_TC_ID);               /* ID low = attached as DFP (host) */
    default:                                        /* TC_MISSING: until reboot */
        return 0;
    }
}
#endif

const char *usb_port_tc_state(void)
{
#if BOARD_DISCOVERY
    return "";
#else
    static const char *const k[] = { "off (Rd only)", "starting", "starting", "on (DRP)", "MISSING" };
    return k[s_tc];
#endif
}

/* debounced "host cable present" */
static int host_cable(uint32_t now, int keys_ok)
{
#if BOARD_DISCOVERY
    (void)keys_ok;
    uint8_t raw = (uint8_t)!gpio_read(PIN_OTG_ID);
#else
    uint8_t raw = (uint8_t)tc_poll(now, keys_ok);
#endif
    if (raw != s_id_raw) { s_id_raw = raw; s_id_t = now; }
    else if (raw != s_id && now - s_id_t >= ID_DEBOUNCE_MS) s_id = raw;
    return s_id;
}

/* ------------------------------------------------------------ public */
void usb_port_init(void)
{
    usb_init();                                     /* USB drive pins, VBUS sense */
#if BOARD_DISCOVERY
    gpio_in(PIN_OTG_ID, GPIO_PULLUP);               /* micro-B cable: ID open -> high */
    gpio_in(PIN_OTG_OC, 0);                         /* R51 47k on the board */
#else
    gpio_write(PIN_VBUS_OUT_EN, 1); gpio_out(PIN_VBUS_OUT_EN, GPIO_PP);    /* off */
    gpio_write(PIN_BOOST_EN, 0);    gpio_out(PIN_BOOST_EN, GPIO_PP);       /* off */
    gpio_write(PIN_CHG_DIS, 0);     gpio_out(PIN_CHG_DIS, GPIO_PP);        /* charger allowed */
    gpio_write(PIN_TC_EN, 1);       gpio_out(PIN_TC_EN, GPIO_PP);          /* TUSB320 shutdown: Rd only */
    gpio_in(PIN_OTG_OC, GPIO_PULLUP);
    gpio_in(PIN_TC_ID, GPIO_PULLUP);
    gpio_in(PIN_TC_INT, GPIO_PULLUP);
#endif
    s_role = USBP_DEVICE;
}

static void leave_host(uint32_t now, usbp_role_t next)
{
    hid_detach();
    usbh_stop();
    power_5v(0, now);
    s_drive_hold_until = now + DRIVE_HOLD_MS;
    s_role = next;
}

void usb_port_poll(uint32_t now, int drive_ok, int keys_ok)
{
    int cable = host_cable(now, keys_ok);

    switch (s_role) {
    case USBP_DEVICE: {
        int hold = (int32_t)(now - s_drive_hold_until) < 0;
        usb_enable(drive_ok && !hold && !(cable && keys_ok));
        usb_poll();                                 /* also stops the drive stack when disabled */
        if (cable && keys_ok && !usb_connected()) {
            s_ext_vbus = (uint8_t)gpio_read(PIN_USB_VBUS);    /* 5 V already there? then not ours */
            if (!s_ext_vbus) power_5v(1, now);
            usbh_start();
            s_role = USBP_HOST;
            LOGI("usbp", "host role%s", s_ext_vbus ? " (5 V from the cable, not switched on)" : ", 5 V on");
        }
        break;
    }
    case USBP_HOST: {
        power_step(now);
        if (overcurrent(now)) {
            LOGE("usbp", "over-current: 5 V off until the adapter is unplugged");
            leave_host(now, USBP_FAULT);
            break;
        }
        if (!cable || !keys_ok) { leave_host(now, USBP_DEVICE); LOGI("usbp", "device role"); break; }
        int ev = usbh_port_poll(now);
        if (ev == USBH_EV_ATTACHED) hid_attach(now);
        else if (ev == USBH_EV_DETACHED) hid_detach();
        hid_poll(now);
        break;
    }
    default:                                        /* USBP_FAULT */
        if (!cable) s_role = USBP_DEVICE;
        break;
    }
}

void usb_port_shutdown(void)
{
    if (s_role == USBP_HOST) leave_host(millis(), USBP_DEVICE);
    usb_shutdown();
#if !BOARD_DISCOVERY
    gpio_write(PIN_TC_EN, 1);                       /* Rd only: charging works while off */
    s_tc = TC_OFF;
#endif
}

usbp_role_t usb_port_role(void)     { return s_role; }
int         usb_port_ext_vbus(void) { return s_role == USBP_HOST && s_ext_vbus; }
