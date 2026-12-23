/* usb_port.c -- see usb_port.h
 *
 * Role of the USB port, 5 V switching, and the glue between the USB drive
 * (usb_otg.c), the host driver (usb_host.c) and the keyboard / mouse layer
 * (usb_hid.c).
 * usb_port.c —— 见 usb_port.h
 * USB 口的角色、5 V 开关，以及U盘（usb_otg.c）、主机驱动（usb_host.c）和
 * 键盘 / 鼠标层（usb_hid.c）之间的粘合逻辑。
 *
 *            +-------------------------- adapter out, or setting off ---------+
 *            v                                                                |
 *   USBP_DEVICE --host cable 50 ms, setting on, drive stack off--> USBP_HOST --+
 *     (usb_enable/usb_poll:                                (5 V on, usbh_*, hid_*)
 *      the USB drive as before)                                   |
 *            ^                                   over-current 10 ms
 *            +------------- adapter out -------- USBP_FAULT <-----+
 *
 * 上图为状态转换：USBP_DEVICE（usb_enable/usb_poll：像以前一样作为U盘）在检测到
 * 主机线缆持续 50 ms、设置已开启且U盘协议栈已关闭时进入 USBP_HOST（5 V 打开，
 * 运行 usbh_*、hid_*）；拔出转接头或关闭设置时回到 USBP_DEVICE；过流持续 10 ms
 * 时进入 USBP_FAULT，拔出转接头后才回到 USBP_DEVICE。
 *
 * "Host cable" means:
 *   Discovery  CN5 ID pin (PA10) low for 50 ms: a micro-USB OTG adapter
 *              ties ID to GND (USB OTG 2.0 supplement, ID pin; MB997 E01
 *              sheet 6: PA10 = OTG_FS_ID)
 *   PCB        TUSB320 ID pin low for 50 ms: the chip found Rd (5.1k to
 *              GND) on CC, i.e. a USB-C OTG adapter / keyboard cable, and
 *              attached as source = DFP = host (TUSB320 datasheet ID pin
 *              table 5-1 p. 4, ATTACHED_STATE register 0x09 p. 18)
 * "主机线缆"的含义：
 *   Discovery  CN5 ID 引脚（PA10）持续低电平 50 ms：micro-USB OTG 转接头会把
 *              ID 接到 GND（USB OTG 2.0 supplement，ID pin；MB997 E01
 *              sheet 6：PA10 = OTG_FS_ID）
 *   PCB        TUSB320 ID 引脚持续低电平 50 ms：芯片在 CC 上检测到 Rd（5.1k
 *              接 GND），即 USB-C OTG 转接头 / 键盘线缆，并以 source = DFP =
 *              主机身份连接（TUSB320 数据手册 ID pin table 5-1 p. 4，
 *              ATTACHED_STATE 寄存器 0x09 p. 18）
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
 * TUSB320（仅 PCB）。它的 EN_N 引脚在芯片内部上拉：MCU 不驱动它时，芯片处于
 * 关断状态，只在 CC 上呈现 Rd（数据手册 7.4.4 p. 15），与旧板上的两个 5.1k
 * 电阻完全相同，因此即使 MCU 断电，充电和U盘功能也能正常工作。打开键盘设置后，
 * 它被使能为双角色端口（PORT 引脚悬空 = DRP）：此时它也会提供 Rp，可以成为主机。
 * 启动过程：
 *   EN_N 拉低 -> 等待 100 ms（tI2C_EN，table 6.6 p. 7）-> 通过 I2C 检查芯片 ID
 *   （0x00..0x07 = "023BSUT\0"，即倒序的名称，p. 16）
 *   -> 向 0x45 写入 0x04，等待 30 ms，再写入 0x00（退出 dead-battery 模式，
 *   使其呈现 Rp，7.4.3 p. 14）-> 运行
 * 只有在没有 VBUS 时才使能该芯片，因此线缆上的电脑或充电器永远不会受到干扰。
 *
 * 5 V (host role), PCB: CHG_DIS high (charger off, it would charge the
 * battery from its own boost), BOOST_EN high (TPS61023, VBAT -> 5 V, soft
 * start 0.7 ms, datasheet tSS p. 5), 5 ms later (next passes, no delay
 * loop) VBUS_OUT_EN low (STMPS2141: 0.5 A rated, trips at 0.6-1.0 A,
 * datasheet p. 14). Off: the same steps backwards, at once. Discovery: PC0
 * low switches the board's own STMPS2141 (CN5 VBUS), PD5 low = its
 * over-current flag.
 * 5 V（主机角色），PCB：CHG_DIS 置高（关闭充电器，否则它会用自己的升压输出给
 * 电池充电），BOOST_EN 置高（TPS61023，VBAT -> 5 V，软启动 0.7 ms，数据手册
 * tSS p. 5），5 ms 后（在后续轮次中处理，不使用延时循环）VBUS_OUT_EN 拉低
 * （STMPS2141：额定 0.5 A，在 0.6-1.0 A 时跳闸，数据手册 p. 14）。关闭：按相反
 * 顺序立即执行同样的步骤。Discovery：PC0 拉低打开板载的 STMPS2141（CN5 VBUS），
 * PD5 为低 = 其过流标志。
 *
 * After the 5 V goes off, the VBUS sense pin still sees it for a while
 * (capacitors): the USB drive is held off for 500 ms so it does not start
 * on our own fading 5 V.
 * 5 V 关闭后，VBUS 检测引脚在一段时间内仍能看到电压（电容放电）：因此U盘功能
 * 会被禁止 500 ms，以免它因我们自己正在衰减的 5 V 而启动。
 *
 * HINT: the "usbhost:" line of console "status" shows the role, TUSB320
 *       state, port speed, VID:PID, the report counter (grows while you
 *       type) and errors.
 * 提示：控制台 "status" 命令输出的 "usbhost:" 行显示角色、TUSB320 状态、端口
 *       速度、VID:PID、报告计数（打字时会增长）以及错误。
 */
#include "usb_port.h"
#include "usb_otg.h"
#include "usb_host.h"
#include "usb_hid.h"
#include "board.h"                  /* pins, and stm32f4xx_hal.h (HAL_GPIO_xxx) / 引脚定义，以及 stm32f4xx_hal.h（HAL_GPIO_xxx） */
#include "i2c.h"
#include "systime.h"
#include "debug.h"

#define ID_DEBOUNCE_MS  50u
#define OC_DEBOUNCE_MS  10u     /* the STMPS2141 already deglitches FAULT; 10 ms more / STMPS2141 已对 FAULT 去毛刺；再加 10 ms */
#define OC_BLANK_MS     30u     /* ignore FAULT while the 5 V starts (inrush) / 5 V 启动期间（浪涌电流）忽略 FAULT */
#define DRIVE_HOLD_MS   500u

/* Pin access through the HAL (stm32f4xx_hal_gpio.c). The pins are
 * "GPIOx, n" pairs from board.h; AB_GPIO_PORT / AB_GPIO_MASK split them.
 * The GPIO port clocks are already on (board_init()).
 * 通过 HAL 访问引脚（stm32f4xx_hal_gpio.c）。引脚是 board.h 中的
 * "GPIOx, n" 对，由 AB_GPIO_PORT / AB_GPIO_MASK 拆开。GPIO 端口时钟已由
 * board_init() 打开。 */
static int pin_read(GPIO_TypeDef *port, uint16_t mask)
{
    return HAL_GPIO_ReadPin(port, mask) == GPIO_PIN_SET;
}

static void pin_write(GPIO_TypeDef *port, uint16_t mask, int level)
{
    HAL_GPIO_WritePin(port, mask, level ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

/* mode = GPIO_MODE_INPUT or GPIO_MODE_OUTPUT_PP; pull = GPIO_NOPULL /
 * GPIO_PULLUP. Outputs: write the level first (pin_write), then call this,
 * so the pin never shows the wrong level.
 * mode = GPIO_MODE_INPUT 或 GPIO_MODE_OUTPUT_PP；pull = GPIO_NOPULL /
 * GPIO_PULLUP。输出引脚：先写电平（pin_write）再调用本函数，这样引脚
 * 永远不会出现错误的电平。 */
static void pin_mode(GPIO_TypeDef *port, uint16_t mask, uint32_t mode, uint32_t pull)
{
    GPIO_InitTypeDef g = {0};
    g.Pin = mask;
    g.Mode = mode;
    g.Pull = pull;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(port, &g);
}
/* PIN_xx(PIN_NAME, ...): PIN_NAME is already expanded to "port, n" when it
 * reaches the body, so the two-argument helpers AB_GPIO_PORT_ / AB_GPIO_MASK_
 * of board.h are used here.
 * PIN_xx(PIN_NAME, ...)：PIN_NAME 进入宏体时已经展开成 "port, n"，所以这里
 * 用 board.h 中带两个参数的 AB_GPIO_PORT_ / AB_GPIO_MASK_。 */
#define PIN_RD(pin)                 pin_read(AB_GPIO_PORT_(pin), AB_GPIO_MASK_(pin))
#define PIN_WR(pin, level)          pin_write(AB_GPIO_PORT_(pin), AB_GPIO_MASK_(pin), (level))
#define PIN_MODE(pin, mode, pull)   pin_mode(AB_GPIO_PORT_(pin), AB_GPIO_MASK_(pin), (mode), (pull))

static usbp_role_t s_role;
static uint8_t  s_id_raw, s_id, s_5v, s_ext_vbus;
static uint32_t s_id_t, s_oc_t, s_5v_t, s_drive_hold_until;

/* ------------------------------------------------------------ 5 V */
/* s_5v: 0 off, 1 boost starting (PCB), 2 on at the connector
 * s_5v：0 关闭，1 升压正在启动（PCB），2 已送到接口 */
static void power_5v(int on, uint32_t now)
{
#if BOARD_DISCOVERY
    PIN_WR(PIN_OTG_VBUS_SW, on ? 0 : 1);        /* STMPS2141 EN active low / STMPS2141 EN 低电平有效 */
    s_5v = on ? 2u : 0u;
#else
    if (on) {
        PIN_WR(PIN_CHG_DIS, 1);                 /* charger off first / 先关闭充电器 */
        PIN_WR(PIN_BOOST_EN, 1);                /* VBAT -> 5 V; the switch follows in power_step() / VBAT -> 5 V；电源开关随后在 power_step() 中打开 */
        s_5v = 1;
    } else {
        PIN_WR(PIN_VBUS_OUT_EN, 1);
        PIN_WR(PIN_BOOST_EN, 0);
        PIN_WR(PIN_CHG_DIS, 0);                 /* charger may run again / 允许充电器重新工作 */
        s_5v = 0;
    }
#endif
    s_5v_t = now;
    s_oc_t = 0;
}

/* PCB: 5 ms after the boost started (soft start 0.7 ms typ), connect it to
 * the port. Not a delay loop: the audio keeps running meanwhile.
 * PCB：升压启动 5 ms 后（典型软启动时间 0.7 ms），把它接到端口。不是延时循环：
 * 期间音频照常运行。 */
static void power_step(uint32_t now)
{
#if !BOARD_DISCOVERY
    if (s_5v == 1u && now - s_5v_t >= 5u) {
        PIN_WR(PIN_VBUS_OUT_EN, 0);             /* 5 V to the connector / 5 V 送到接口 */
        s_5v = 2;
        s_5v_t = now;
    }
#else
    (void)now;
#endif
}

/* over-current flag (open drain, active low), debounced
 * 过流标志（开漏，低电平有效），已消抖 */
static int overcurrent(uint32_t now)
{
    if (s_5v != 2u || now - s_5v_t < OC_BLANK_MS) return 0;
    if (PIN_RD(PIN_OTG_OC)) { s_oc_t = 0; return 0; }
    if (!s_oc_t) s_oc_t = now | 1u;
    return now - s_oc_t >= OC_DEBOUNCE_MS;
}

/* ------------------------------------------------------------ TUSB320 (PCB) */
#if !BOARD_DISCOVERY
enum { TC_OFF, TC_WAKE, TC_DB, TC_ON, TC_MISSING };
static uint8_t  s_tc;
static uint32_t s_tc_t;

static int tc_write(uint8_t reg, uint8_t v) { return i2c_write(TUSB320_ADDR, &reg, 1, &v, 1); }

/* 1 = the chip answers with its ID ("TUSB320" stored backwards in 0x00..0x06)
 * 1 = 芯片返回了它的 ID（"TUSB320" 倒序存放在 0x00..0x06） */
static int tc_present(void)
{
    uint8_t a = 0, b = 0;
    if (i2c_read_reg(TUSB320_ADDR, 0x06, &a) || i2c_read_reg(TUSB320_ADDR, 0x00, &b)) return 0;
    return a == 'T' && b == '0';
}

/* Runs the TUSB320 start-up; returns 1 while a host cable is attached.
 * 执行 TUSB320 的启动流程；连接着主机线缆时返回 1。 */
static int tc_poll(uint32_t now, int want)
{
    switch (s_tc) {
    case TC_OFF:
        /* switch on only with no VBUS: never disturb a computer / charger.
         * EN_N must stay high >= 50 ms after VDD is valid (pin table 5-1,
         * p. 4); +3V3 rises before the MCU starts, so 100 ms after our own
         * reset is safe.
         * 只在没有 VBUS 时打开：绝不干扰电脑 / 充电器。VDD 有效后 EN_N 必须
         * 保持高电平 >= 50 ms（pin table 5-1，p. 4）；+3V3 在 MCU 启动之前就已
         * 上升，因此在我们自己复位后 100 ms 是安全的。 */
        if (want && now >= 100u && !PIN_RD(PIN_USB_VBUS)) {
            PIN_WR(PIN_TC_EN, 0);
            s_tc_t = now;
            s_tc = TC_WAKE;
        }
        return 0;
    case TC_WAKE:
        if (now - s_tc_t < 110u) return 0;          /* tI2C_EN = 100 ms */
        if (!tc_present()) {
            PIN_WR(PIN_TC_EN, 1);               /* back to Rd only / 回到仅 Rd 状态 */
            s_tc = TC_MISSING;
            LOGE("usbp", "TUSB320 not found at 0x%02X: USB keyboard off", TUSB320_ADDR);
            return 0;
        }
        tc_write(0x45, 0x04);                       /* DISABLE_RD_RP: leave dead-battery mode / DISABLE_RD_RP：退出 dead-battery 模式 */
        s_tc_t = now;
        s_tc = TC_DB;
        return 0;
    case TC_DB:
        if (now - s_tc_t < 30u) return 0;
        tc_write(0x45, 0x00);                       /* normal: DRP toggles Rd / Rp / 正常模式：DRP 在 Rd / Rp 之间切换 */
        tc_write(0x09, 0x10);                       /* clear INTERRUPT_STATUS (flags of the steps above) / 清除 INTERRUPT_STATUS（上述步骤产生的标志） */
        s_tc = TC_ON;
        LOGI("usbp", "TUSB320 on (dual role)");
        return 0;
    case TC_ON:
        if (!want && s_role != USBP_HOST) {         /* setting off: Rd only again / 设置关闭：重新回到仅 Rd */
            PIN_WR(PIN_TC_EN, 1);
            s_tc = TC_OFF;
            return 0;
        }
        return !PIN_RD(PIN_TC_ID);               /* ID low = attached as DFP (host) / ID 为低 = 以 DFP（主机）身份连接 */
    default:                                        /* TC_MISSING: until reboot / TC_MISSING：保持到重启 */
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

/* debounced "host cable present"
 * 经消抖的"主机线缆已连接"状态 */
static int host_cable(uint32_t now, int keys_ok)
{
#if BOARD_DISCOVERY
    (void)keys_ok;
    uint8_t raw = (uint8_t)!PIN_RD(PIN_OTG_ID);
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
    usb_init();                                     /* USB drive pins, VBUS sense / U盘引脚、VBUS 检测 */
#if BOARD_DISCOVERY
    PIN_MODE(PIN_OTG_ID, GPIO_MODE_INPUT, GPIO_PULLUP);     /* micro-B cable: ID open -> high / micro-B 线缆：ID 悬空 -> 高 */
    PIN_MODE(PIN_OTG_OC, GPIO_MODE_INPUT, GPIO_NOPULL);     /* R51 47k on the board / 板上已有 R51 47k */
#else
    PIN_WR(PIN_VBUS_OUT_EN, 1); PIN_MODE(PIN_VBUS_OUT_EN, GPIO_MODE_OUTPUT_PP, GPIO_NOPULL);   /* off / 关闭 */
    PIN_WR(PIN_BOOST_EN, 0);    PIN_MODE(PIN_BOOST_EN, GPIO_MODE_OUTPUT_PP, GPIO_NOPULL);      /* off / 关闭 */
    PIN_WR(PIN_CHG_DIS, 0);     PIN_MODE(PIN_CHG_DIS, GPIO_MODE_OUTPUT_PP, GPIO_NOPULL);       /* charger allowed / 允许充电 */
    PIN_WR(PIN_TC_EN, 1);       PIN_MODE(PIN_TC_EN, GPIO_MODE_OUTPUT_PP, GPIO_NOPULL);         /* TUSB320 shutdown: Rd only / TUSB320 关断：仅 Rd */
    PIN_MODE(PIN_OTG_OC, GPIO_MODE_INPUT, GPIO_PULLUP);
    PIN_MODE(PIN_TC_ID, GPIO_MODE_INPUT, GPIO_PULLUP);
    PIN_MODE(PIN_TC_INT, GPIO_MODE_INPUT, GPIO_PULLUP);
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
        usb_poll();                                 /* also stops the drive stack when disabled / 禁用时也会停止U盘协议栈 */
        if (cable && keys_ok && !usb_connected()) {
            s_ext_vbus = (uint8_t)PIN_RD(PIN_USB_VBUS);    /* 5 V already there? then not ours / 5 V 已经存在？那就不是我们提供的 */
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
    PIN_WR(PIN_TC_EN, 1);                       /* Rd only: charging works while off / 仅 Rd：关机时仍可充电 */
    s_tc = TC_OFF;
#endif
}

usbp_role_t usb_port_role(void)     { return s_role; }
int         usb_port_ext_vbus(void) { return s_role == USBP_HOST && s_ext_vbus; }
