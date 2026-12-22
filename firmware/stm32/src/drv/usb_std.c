/* usb_std.c -- see usb_std.h
 *
 * A SETUP packet is 8 bytes:
 *     [0] bmRequestType  bit7 = direction (1 = device->host),
 *                        bits6..5 = type (0 standard, 1 class, 2 vendor),
 *                        bits4..0 = recipient (0 device, 1 interface, 2 endpoint)
 *     [1] bRequest   [2..3] wValue   [4..5] wIndex   [6..7] wLength
 *
 * Supported (everything else is STALLed, which is the correct USB answer to
 * an unknown request; the OS then simply stops asking):
 *   standard: GET_STATUS, CLEAR_FEATURE / SET_FEATURE (endpoint halt),
 *             SET_ADDRESS, GET_DESCRIPTOR (device, configuration, string),
 *             GET/SET_CONFIGURATION, GET/SET_INTERFACE
 *   class   : Bulk-Only Mass Storage Reset (0xFF), Get Max LUN (0xFE)
 * DEVICE_QUALIFIER is STALLed on purpose: a full-speed-only device must do
 * that (USB 2.0 9.6.2), and it tells the host not to try high speed.
 *
 * HINT: if Windows shows "Device descriptor request failed", the problem is
 *       in usb_otg.c (EP0 FIFO handling) or the 48 MHz clock, not here: this
 *       file is covered by the host unit tests.
 *
 * Why a separate file: this is pure logic (8 bytes in, a decision out) with
 * no registers, so tests/host/test_usb.c can feed it real SETUP packets on a
 * PC. usb_otg.c applies the decision to the hardware.
 *
 * Sources (docs/datasheets/, page = PDF page):
 *   USB_2.0_specification.pdf  chapter 9: requests 9.4 (p. 278), table 9-4
 *     request codes, GET_STATUS 9.4.5 (p. 282), descriptors 9.6 (p. 289)
 *   USB_MSC_Bulk_Only_Transport_1.0.pdf  class requests 3.1 / 3.2 (p. 7),
 *     descriptors 4.1-4.4 (pp. 9-12)
 *   USB_MSC_Specification_Overview_1.4.pdf  subclass 06h (p. 11),
 *     protocol 50h (p. 12)
 * More: docs/usb_drive.md section 6.
 */
#include "usb_std.h"
#include <string.h>

/* bmRequestType fields */
#define RT_DIR_IN       0x80u
#define RT_TYPE(x)      (((x) >> 5) & 3u)
#define RT_RECIP(x)     ((x) & 0x1Fu)
#define TYPE_STD        0u
#define TYPE_CLASS      1u
#define RECIP_DEVICE    0u
#define RECIP_IFACE     1u
#define RECIP_EP        2u

/* standard bRequest codes (USB 2.0 table 9-4) */
#define GET_STATUS          0x00u
#define CLEAR_FEATURE       0x01u
#define SET_FEATURE         0x03u
#define SET_ADDRESS         0x05u
#define GET_DESCRIPTOR      0x06u
#define GET_CONFIGURATION   0x08u
#define SET_CONFIGURATION   0x09u
#define GET_INTERFACE       0x0Au
#define SET_INTERFACE       0x0Bu
#define FEAT_ENDPOINT_HALT  0x00u

/* Mass storage Bulk-Only class requests (BOT 1.0 section 3) */
#define MSC_GET_MAX_LUN     0xFEu
#define MSC_RESET           0xFFu

/* descriptor types */
#define DT_DEVICE           1u
#define DT_CONFIG           2u
#define DT_STRING           3u

#define LO(x) (uint8_t)((x) & 0xFFu)
#define HI(x) (uint8_t)(((x) >> 8) & 0xFFu)

/* Device descriptor (USB 2.0 9.6.1, p. 289): who we are. The host reads it
 * first, at address 0, often asking for only 8 or 64 bytes. */
static const uint8_t k_dev_desc[18] = {
    18, DT_DEVICE,
    0x00, 0x02,                 /* bcdUSB 2.00 */
    0x00, 0x00, 0x00,           /* class/subclass/protocol: defined by the interface */
    USB_EP0_SIZE,
    LO(USB_VID), HI(USB_VID), LO(USB_PID), HI(USB_PID),
    0x00, 0x02,                 /* bcdDevice 2.00 (firmware 2.x) */
    1, 2, 3,                    /* string indexes: manufacturer, product, serial */
    1                           /* one configuration */
};

/* Configuration descriptor + everything below it, sent as one block
 * (USB 2.0 9.6.3, p. 292): 9 bytes configuration, 9 interface, 7 + 7 for
 * the two endpoints = 32. The host first asks for 9 bytes to learn
 * wTotalLength, then for all 32. */
#define CFG_TOTAL 32u
static const uint8_t k_cfg_desc[CFG_TOTAL] = {
    /* configuration */
    9, DT_CONFIG, LO(CFG_TOTAL), HI(CFG_TOTAL),
    1,                          /* one interface */
    1,                          /* bConfigurationValue */
    0,                          /* no string */
    0xC0,                       /* self-powered (battery) ... */
    250,                        /* ... but the charger takes up to 500 mA (2 mA units) */
    /* USB 2.0 9.6.3 (p. 293): "A device configuration that uses power from
     * the bus and a local source reports a non-zero value in bMaxPower ...
     * and sets D6." That is us: battery + charging from VBUS. */
    /* interface 0: mass storage, SCSI transparent, Bulk-Only
     * length, type 4, number 0, alt setting 0, 2 endpoints,
     * class 08h mass storage, subclass 06h SCSI transparent command set,
     * protocol 50h Bulk-Only (BBB), no string */
    9, 4, 0, 0, 2, 0x08, 0x06, 0x50, 0,
    /* EP1 IN bulk 64: length, type 5, address 0x81, attributes 2 = bulk,
     * max packet 64 (little-endian), interval 0 (unused for bulk) */
    7, 5, USB_EP_MSC_IN, 0x02, LO(USB_BULK_SIZE), HI(USB_BULK_SIZE), 0,
    /* EP1 OUT bulk 64: address 0x01 */
    7, 5, USB_EP_MSC_OUT, 0x02, LO(USB_BULK_SIZE), HI(USB_BULK_SIZE), 0,
};

/* String 0 is not text but the list of languages (USB 2.0 9.6.7, p. 301):
 * 0409h = English (US). Strings 1..3 are UTF-16LE text, built on demand. */
static const uint8_t k_lang[4] = { 4, DT_STRING, 0x09, 0x04 };   /* English (US) */
static const char   *const k_strings[3] = { "AudioBuddy", "AudioBuddy SD card", 0 /* serial */ };

static char    s_serial[25] = "000000000000";
static uint8_t s_str[2 + 2 * 24];      /* UTF-16LE string descriptor being sent */
static uint8_t s_two[2];               /* GET_STATUS / GET_CONFIGURATION / GET_INTERFACE reply */

/* Set the serial number string (24 hex digits of the chip ID, from
 * usb_init()). The computer uses it to recognise the same device on the next
 * plug-in (BOT 4.1.1: its last 12 digits must be unique per VID/PID). */
void usb_std_init(const char *serial)
{
    if (!serial || !serial[0]) return;
    strncpy(s_serial, serial, sizeof s_serial - 1u);
    s_serial[sizeof s_serial - 1u] = 0;
}

/* ASCII -> USB string descriptor (UTF-16LE), at most 24 characters. */
static uint16_t make_string(const char *s)
{
    uint16_t n = 0;
    while (s[n] && n < 24u) {
        s_str[2u + 2u * n] = (uint8_t)s[n];
        s_str[3u + 2u * n] = 0;
        n++;
    }
    s_str[0] = (uint8_t)(2u + 2u * n);
    s_str[1] = DT_STRING;
    return s_str[0];
}

/* Answer with a data stage. wLength is the most the host will accept;
 * sending fewer bytes is normal (the short packet ends the transfer). */
static void reply(usb_ctrl_t *o, const uint8_t *d, uint16_t len, uint16_t wlength)
{
    o->kind = USBC_DATA_IN;
    o->data = d;
    o->len  = len < wlength ? len : wlength;   /* never send more than asked */
}

/* Endpoint addresses a request may name besides EP0. */
static int valid_ep(uint8_t ep) { return ep == USB_EP_MSC_IN || ep == USB_EP_MSC_OUT; }

/* GET_DESCRIPTOR (USB 2.0 9.4.3, p. 281): wValue high byte = type,
 * low byte = index. Anything we do not have is answered with a STALL. */
static void get_descriptor(uint16_t wvalue, uint16_t wlength, usb_ctrl_t *o)
{
    uint8_t type = HI(wvalue), index = LO(wvalue);
    if (type == DT_DEVICE) reply(o, k_dev_desc, sizeof k_dev_desc, wlength);
    else if (type == DT_CONFIG && index == 0) reply(o, k_cfg_desc, sizeof k_cfg_desc, wlength);
    else if (type == DT_STRING) {
        if (index == 0) reply(o, k_lang, sizeof k_lang, wlength);
        else if (index <= 3u) reply(o, s_str, make_string(index == 3u ? s_serial : k_strings[index - 1u]), wlength);
        /* other indexes (e.g. 0xEE, the Microsoft OS string): stall */
    }
    /* DEVICE_QUALIFIER (6), OTHER_SPEED_CONFIG (7), BOS (15), ...: stall */
}

/* Standard requests (USB 2.0 9.4, p. 278). Every request is checked for the
 * exact bmRequestType / wValue / wIndex / wLength the spec allows; anything
 * else is a "request error" = STALL (9.2.7, p. 275). Returning without
 * touching *o means STALL (usb_std_setup cleared it). */
static void standard(const uint8_t *p, uint16_t wvalue, uint16_t windex, uint16_t wlength,
                     const usb_std_state_t *st, usb_ctrl_t *o)
{
    uint8_t rt = p[0], req = p[1], recip = RT_RECIP(rt);
    uint8_t ep = LO(windex);

    switch (req) {
    case GET_STATUS:
        if (!(rt & RT_DIR_IN) || wlength < 2u) return;
        s_two[0] = 0; s_two[1] = 0;
        if (recip == RECIP_DEVICE) s_two[0] = 1u;                      /* bit0: self-powered */
        else if (recip == RECIP_EP) {
            if (ep == 0x00u || ep == 0x80u) s_two[0] = 0;
            else if (!st->config || !valid_ep(ep)) return;
            else s_two[0] = (uint8_t)(ep == USB_EP_MSC_IN ? st->halt_in : st->halt_out);
        } else if (recip == RECIP_IFACE) {
            if (!st->config || windex != 0) return;
        } else return;
        reply(o, s_two, 2, wlength);
        return;

    case CLEAR_FEATURE:
    case SET_FEATURE:
        if (rt & RT_DIR_IN || wlength) return;
        if (recip == RECIP_EP && wvalue == FEAT_ENDPOINT_HALT) {
            if (ep == 0x00u || ep == 0x80u) {               /* EP0 halt: allowed, nothing to keep */
                o->kind = USBC_STATUS;
                return;
            }
            if (!st->config || !valid_ep(ep)) return;
            o->kind = USBC_STATUS;
            o->action = req == CLEAR_FEATURE ? USBA_CLEAR_HALT : USBA_SET_HALT;
            o->arg = ep;
            return;
        }
        if (recip == RECIP_DEVICE && wvalue == 1u && req == CLEAR_FEATURE) {   /* remote wakeup: not used */
            o->kind = USBC_STATUS;
            return;
        }
        return;                                             /* TEST_MODE etc.: stall */

    case SET_ADDRESS:
        if (rt != 0x00u || wvalue > 127u || windex || wlength) return;
        o->kind = USBC_STATUS;
        o->action = USBA_SET_ADDRESS;
        o->arg = (uint8_t)wvalue;
        return;

    case GET_DESCRIPTOR:
        if (!(rt & RT_DIR_IN)) return;
        get_descriptor(wvalue, wlength, o);
        return;

    case GET_CONFIGURATION:
        if (rt != 0x80u || wlength < 1u) return;
        s_two[0] = st->config;
        reply(o, s_two, 1, wlength);
        return;

    case SET_CONFIGURATION:
        if (rt != 0x00u || wvalue > 1u || wlength) return;
        o->kind = USBC_STATUS;
        o->action = USBA_SET_CONFIG;
        o->arg = (uint8_t)wvalue;
        return;

    case GET_INTERFACE:
        if (rt != 0x81u || !st->config || windex || wlength < 1u) return;
        s_two[0] = 0;                                       /* only alternate setting 0 exists */
        reply(o, s_two, 1, wlength);
        return;

    case SET_INTERFACE:
        if (rt != 0x01u || !st->config || windex || wvalue || wlength) return;
        o->kind = USBC_STATUS;
        return;

    default:
        return;
    }
}

/* Entry point, called by the OTG interrupt for every SETUP packet.
 * Class requests (BOT 3.1 / 3.2, p. 7) are only accepted once configured
 * and addressed to interface 0:
 *   Get Max LUN (A1h, FEh): one byte, 0 = one drive (LUN 0)
 *   Bulk-Only Mass Storage Reset (21h, FFh): restart the BOT state machine */
void usb_std_setup(const uint8_t setup[8], const usb_std_state_t *st, usb_ctrl_t *out)
{
    uint16_t wvalue  = (uint16_t)(setup[2] | (setup[3] << 8));
    uint16_t windex  = (uint16_t)(setup[4] | (setup[5] << 8));
    uint16_t wlength = (uint16_t)(setup[6] | (setup[7] << 8));
    uint8_t  rt = setup[0];

    memset(out, 0, sizeof *out);                            /* default: stall, no action */

    if (RT_TYPE(rt) == TYPE_STD) {
        standard(setup, wvalue, windex, wlength, st, out);
    } else if (RT_TYPE(rt) == TYPE_CLASS && RT_RECIP(rt) == RECIP_IFACE && windex == 0 && st->config) {
        if (setup[1] == MSC_GET_MAX_LUN && rt == 0xA1u && wvalue == 0 && wlength >= 1u) {
            s_two[0] = 0;                                   /* one logical unit: LUN 0 */
            reply(out, s_two, 1, wlength);
        } else if (setup[1] == MSC_RESET && rt == 0x21u && wvalue == 0 && wlength == 0) {
            out->kind = USBC_STATUS;
            out->action = USBA_MSC_RESET;
        }
    }
    /* A request with a host->device data stage (wLength > 0, direction OUT)
     * is never accepted above, so EP0 never has to receive data. */
}
