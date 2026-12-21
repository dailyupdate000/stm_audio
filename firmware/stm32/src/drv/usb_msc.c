/* usb_msc.c -- see usb_msc.h
 *
 * State machine (msc_poll), one step per call:
 *
 *   ARM_CBW --(EP1 OUT armed)--> CBW --(31 bytes in)--> run SCSI command
 *      ^                                    |
 *      |              +---------------------+---------------------+
 *      |              v                     v                     v
 *      |          DATA_IN               DATA_OUT              (no data)
 *      |   (sectors / reply out)   (sectors in -> SD)             |
 *      |              |                     |                     |
 *      |              +----> WAIT_HALT -----+                     |
 *      |              |   (IN stalled: wait until the computer    |
 *      |              |    clears it, then send the status)       |
 *      |              v                     v                     v
 *      +---------- CSW (13-byte status sent) <--------------------+
 *
 * Length mismatches ("the 13 cases", BOT 6.7): the CBW says how many bytes
 * the computer expects (H) and in which direction; the command decides how
 * many the device has (D).
 *   H == D             normal
 *   H >  D             send/accept D, then STALL that endpoint, report the
 *                      difference as "residue" in the CSW
 *   H <  D, or the     "phase error" (CSW status 2): the computer then does
 *   direction differs  a reset recovery (class reset + clear both halts)
 * An invalid CBW (wrong size or signature) stalls BOTH endpoints until that
 * reset recovery (BOT 6.6.1); msc_on_clear_halt() keeps them stalled.
 *
 * Errors are reported the SCSI way: CSW status 1 ("failed"), then the
 * computer asks REQUEST SENSE and gets key / ASC / ASCQ, e.g.
 *     02/3A/00 not ready, medium not present  (no card, ejected)
 *     03/11/00 unrecovered read error          (SD read failed)
 *     03/0C/00 write error                     (SD write failed)
 *     05/20/00 invalid command,  05/21/00 LBA out of range,  05/24/00 bad field
 *     06/28/00 unit attention: medium may have changed (card (re)inserted)
 *
 * HINT: on Linux, `dmesg -w` while plugging in shows every SCSI error with
 *       its sense code; on Windows, USBPcap + Wireshark decodes the CBW/CSW.
 */
#include "usb_msc.h"
#include "usb_std.h"
#include "sdcard.h"
#include <string.h>

#define CBW_SIG     0x43425355u     /* "USBC" */
#define CSW_SIG     0x53425355u     /* "USBS" */
#define CSW_OK      0u
#define CSW_FAILED  1u
#define CSW_PHASE   2u

enum { ST_ARM_CBW = 0, ST_CBW, ST_DATA_IN, ST_DATA_OUT, ST_WAIT_HALT, ST_CSW, ST_NEED_RESET };

static uint8_t  s_buf[MSC_BUF_BYTES] __attribute__((aligned(4)));
static uint8_t  s_csw[13] __attribute__((aligned(4)));

static volatile uint8_t s_reset_req = 1;    /* start with a clean transport */
static volatile uint8_t s_need_reset;       /* invalid CBW: keep both endpoints stalled */
static uint8_t  s_state;

/* current command */
static uint32_t s_tag, s_hlen;              /* host's tag and expected data length */
static uint8_t  s_hin;                      /* host direction: 1 = IN (device -> host) */
static uint32_t s_done;                     /* data bytes moved so far */
static uint8_t  s_status;
static uint32_t s_lba, s_left;              /* READ/WRITE: next sector, sectors still to go */
static uint32_t s_chunk;                    /* sectors in the current OUT chunk */
static uint8_t  s_small;                    /* DATA_IN carries a small reply, not sectors */

/* SCSI state */
static uint8_t  s_key, s_asc, s_ascq;       /* sense data for REQUEST SENSE */
static uint8_t  s_medium, s_ejected, s_eject_req, s_was_ready, s_ua;

/* statistics */
static uint32_t s_rd_bytes, s_wr_bytes, s_rd_kib, s_wr_kib, s_cmds;

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint16_t be16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
static uint32_t le32(const uint8_t *p) { return (uint32_t)p[3] << 24 | (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0]; }
static void put_be32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static void put_le32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

static void sense(uint8_t key, uint8_t asc, uint8_t ascq) { s_key = key; s_asc = asc; s_ascq = ascq; }

/* The card is usable by the computer: lent by the app, not ejected, in the
 * slot and initialised (re-initialised here after a swap). A change from
 * "not ready" to "ready" raises a UNIT ATTENTION, so the computer re-reads
 * the partition table instead of trusting its cache of the old card. */
static int medium_ready(void)
{
    int r = s_medium && !s_ejected && !s_eject_req && sd_present() && (sd_is_ready() || sd_init() == 0);
    if (r && !s_was_ready) s_ua = 1;
    s_was_ready = (uint8_t)r;
    return r;
}

/* ------------------------------------------------------------ CSW / stalls */
static void send_csw(void)
{
    uint32_t residue = s_hlen > s_done ? s_hlen - s_done : 0;
    put_le32(s_csw, CSW_SIG);
    put_le32(s_csw + 4, s_tag);
    put_le32(s_csw + 8, residue);
    s_csw[12] = s_status;
    usbd_in_start(s_csw, sizeof s_csw);
    s_state = ST_CSW;
}

/* The data phase ends early (nothing, or less than the computer expects):
 * STALL the data endpoint so the computer stops waiting, then the CSW.
 * IN: the CSW also goes on IN, so wait until the computer clears the halt.
 * OUT: the CSW goes on IN, which is free, so send it now. */
static void end_data_early(void)
{
    if (s_hlen <= s_done) { send_csw(); return; }
    if (s_hin) {
        usbd_stall(USB_EP_MSC_IN);
        s_state = ST_WAIT_HALT;
    } else {
        usbd_stall(USB_EP_MSC_OUT);
        send_csw();
    }
}

/* Command without data (or failed before its data): status + early end. */
static void no_data(uint8_t status)
{
    s_status = status;
    end_data_early();
}

/* Small reply prepared in s_buf (INQUIRY, REQUEST SENSE, ...), len bytes. */
static void reply(uint32_t len)
{
    s_status = CSW_OK;
    if (s_hlen == 0) { s_status = CSW_PHASE; send_csw(); return; }   /* case 2: computer expects nothing */
    if (!s_hin)      { no_data(CSW_PHASE); return; }                  /* case 10: wrong direction */
    if (len > s_hlen) len = s_hlen;                                   /* allocation length rules */
    if (len == 0) { end_data_early(); return; }
    s_small = 1;
    s_done = len;
    usbd_in_start(s_buf, len);
    s_state = ST_DATA_IN;
}

/* ------------------------------------------------------------ READ / WRITE */
static void read_chunk(void)
{
    uint32_t k = s_left < MSC_BUF_BYTES / MSC_BLOCK ? s_left : MSC_BUF_BYTES / MSC_BLOCK;
    if (sd_read(s_buf, s_lba, k) != 0) {
        sense(0x03, 0x11, 0x00);                    /* medium error: unrecovered read error */
        no_data(CSW_FAILED);
        return;
    }
    s_lba += k;
    s_left -= k;
    s_done += k * MSC_BLOCK;
    s_rd_bytes += k * MSC_BLOCK;
    usbd_in_start(s_buf, k * MSC_BLOCK);
    s_state = ST_DATA_IN;
}

static void write_arm(void)
{
    s_chunk = s_left < MSC_BUF_BYTES / MSC_BLOCK ? s_left : MSC_BUF_BYTES / MSC_BLOCK;
    usbd_out_start(s_buf, s_chunk * MSC_BLOCK);
    s_state = ST_DATA_OUT;
}

static void write_chunk(uint32_t got)
{
    s_done += got;
    if (got != s_chunk * MSC_BLOCK) {               /* computer sent a short packet: confused */
        no_data(CSW_PHASE);
        return;
    }
    if (sd_write(s_buf, s_lba, s_chunk) != 0) {
        sense(0x03, 0x0C, 0x00);                    /* medium error: write error */
        no_data(CSW_FAILED);                        /* stalls OUT if more data was coming */
        return;
    }
    s_lba += s_chunk;
    s_left -= s_chunk;
    s_wr_bytes += got;
    if (s_left) write_arm();
    else { s_status = CSW_OK; end_data_early(); }    /* H > D: stall the rest */
}

/* READ(10) / WRITE(10): LBA cdb[2..5], count cdb[7..8]. */
static void rw10(const uint8_t *cdb, int is_write)
{
    uint32_t lba = be32(cdb + 2), n = be16(cdb + 7);
    uint32_t bytes = n * MSC_BLOCK;

    if (!medium_ready()) { sense(0x02, 0x3A, 0x00); no_data(CSW_FAILED); return; }
    if (lba >= sd_sector_count() || n > sd_sector_count() - lba) {
        sense(0x05, 0x21, 0x00);                    /* LBA out of range */
        no_data(CSW_FAILED);
        return;
    }
    if (n == 0) { no_data(CSW_OK); return; }
    /* direction and length checks (BOT cases 2, 3, 7, 8, 10, 13) */
    if (s_hlen == 0 || (int)s_hin == is_write || s_hlen < bytes) { no_data(CSW_PHASE); return; }

    s_lba = lba;
    s_left = n;
    s_status = CSW_OK;
    if (is_write) write_arm();
    else read_chunk();
}

/* ------------------------------------------------------------ SCSI commands */
static void inquiry(const uint8_t *cdb)
{
    uint16_t alloc = be16(cdb + 3);
    memset(s_buf, 0, 36);
    if (cdb[1] & 1u) {                              /* EVPD: vital product data pages */
        if (cdb[2] != 0x00) { sense(0x05, 0x24, 0x00); no_data(CSW_FAILED); return; }
        s_buf[3] = 1;                               /* page 0: list of pages = {0x00} */
        reply(alloc < 5u ? alloc : 5u);
        return;
    }
    s_buf[0] = 0x00;                                /* direct-access block device */
    s_buf[1] = 0x80;                                /* removable medium */
    s_buf[2] = 0x04;                                /* SPC-2 */
    s_buf[3] = 0x02;                                /* response data format 2 */
    s_buf[4] = 36 - 5;                              /* additional length */
    memcpy(s_buf + 8,  "AudioBud", 8);              /* vendor, 8 chars */
    memcpy(s_buf + 16, "SD card         ", 16);     /* product, 16 chars */
    memcpy(s_buf + 32, "2.0 ", 4);                  /* revision, 4 chars */
    reply(alloc < 36u ? alloc : 36u);
}

static void request_sense(const uint8_t *cdb)
{
    memset(s_buf, 0, 18);
    s_buf[0] = 0x70;                                /* current error, fixed format */
    s_buf[2] = s_key;
    s_buf[7] = 10;                                  /* additional length */
    s_buf[12] = s_asc;
    s_buf[13] = s_ascq;
    sense(0, 0, 0);                                 /* reading the sense clears it */
    reply(cdb[4] < 18u ? cdb[4] : 18u);
}

static void scsi(const uint8_t *cdb)
{
    uint8_t op = cdb[0];
    s_cmds++;

    /* INQUIRY and REQUEST SENSE always work; everything else first reports
     * a pending unit attention (card changed) once. */
    if (op == 0x12) { inquiry(cdb); return; }
    if (op == 0x03) { request_sense(cdb); return; }
    int ready = medium_ready();
    if (s_ua) { s_ua = 0; sense(0x06, 0x28, 0x00); no_data(CSW_FAILED); return; }

    switch (op) {
    case 0x00:                                      /* TEST UNIT READY */
        if (!ready) { sense(0x02, 0x3A, 0x00); no_data(CSW_FAILED); }
        else no_data(CSW_OK);
        return;

    case 0x1A:                                      /* MODE SENSE(6): header only, not write-protected */
        memset(s_buf, 0, 4);
        s_buf[0] = 3;
        reply(cdb[4] < 4u ? cdb[4] : 4u);
        return;

    case 0x5A: {                                    /* MODE SENSE(10) */
        uint16_t alloc = be16(cdb + 7);
        memset(s_buf, 0, 8);
        s_buf[1] = 6;
        reply(alloc < 8u ? alloc : 8u);
        return;
    }

    case 0x23: {                                    /* READ FORMAT CAPACITIES (Windows asks) */
        uint16_t alloc = be16(cdb + 7);
        memset(s_buf, 0, 12);
        s_buf[3] = 8;                               /* capacity list length */
        put_be32(s_buf + 4, ready ? sd_sector_count() : 0u);
        s_buf[8] = ready ? 0x02 : 0x03;             /* 2 = formatted media, 3 = no media */
        s_buf[10] = (uint8_t)(MSC_BLOCK >> 8);
        s_buf[11] = (uint8_t)MSC_BLOCK;
        reply(alloc < 12u ? alloc : 12u);
        return;
    }

    case 0x25:                                      /* READ CAPACITY(10) */
        if (!ready) { sense(0x02, 0x3A, 0x00); no_data(CSW_FAILED); return; }
        put_be32(s_buf, sd_sector_count() - 1u);    /* last LBA */
        put_be32(s_buf + 4, MSC_BLOCK);
        reply(8);
        return;

    case 0x28: rw10(cdb, 0); return;                /* READ(10) */
    case 0x2A: rw10(cdb, 1); return;                /* WRITE(10) */

    case 0x1B:                                      /* START STOP UNIT */
        if ((cdb[4] & 0x03u) == 0x02u) {            /* LoEj=1, Start=0: eject */
            if (ready) sd_sync();
            s_eject_req = 1;                        /* msc_ejected() after this CSW is sent */
        }
        no_data(CSW_OK);
        return;

    case 0x1E:                                      /* PREVENT/ALLOW MEDIUM REMOVAL: nothing to lock */
    case 0x2F:                                      /* VERIFY(10): the card checks its own ECC */
        no_data(CSW_OK);
        return;

    case 0x35:                                      /* SYNCHRONIZE CACHE(10) */
        if (ready) sd_sync();
        no_data(CSW_OK);
        return;

    default:
        sense(0x05, 0x20, 0x00);                    /* invalid command operation code */
        no_data(CSW_FAILED);
        return;
    }
}

static void handle_cbw(uint32_t got)
{
    if (got != 31u || le32(s_buf) != CBW_SIG) {     /* not a valid CBW: BOT 6.6.1 */
        s_need_reset = 1;
        usbd_stall(USB_EP_MSC_IN);
        usbd_stall(USB_EP_MSC_OUT);
        s_state = ST_NEED_RESET;
        return;
    }
    uint8_t cdb[16];
    s_tag  = le32(s_buf + 4);
    s_hlen = le32(s_buf + 8);
    s_hin  = (uint8_t)(s_buf[12] >> 7);
    s_done = 0;
    s_small = 0;
    s_status = CSW_OK;
    memcpy(cdb, s_buf + 15, sizeof cdb);            /* s_buf is reused for the reply */
    uint8_t lun = s_buf[13] & 0x0Fu, cblen = s_buf[14] & 0x1Fu;
    if (lun != 0 || cblen < 1u || cblen > 16u) {    /* valid but not meaningful */
        sense(0x05, 0x24, 0x00);
        no_data(CSW_FAILED);
        return;
    }
    scsi(cdb);
}

/* ------------------------------------------------------------ public */
void msc_reset(void)
{
    s_need_reset = 0;
    s_reset_req = 1;
}

int msc_on_clear_halt(uint8_t ep)
{
    (void)ep;
    return !s_need_reset;
}

void msc_set_medium(int on)
{
    s_medium = (uint8_t)(on != 0);
    if (on) {
        s_ejected = 0;
        s_eject_req = 0;
        s_rd_bytes = s_wr_bytes = s_rd_kib = s_wr_kib = 0;
    }
}

int msc_ejected(void) { return s_ejected; }
uint32_t msc_kib_read(void)    { return s_rd_kib + s_rd_bytes / 1024u; }
uint32_t msc_kib_written(void) { return s_wr_kib + s_wr_bytes / 1024u; }
uint32_t msc_commands(void)    { return s_cmds; }

int msc_poll(void)
{
    uint32_t got;

    if (!sd_present()) s_was_ready = 0;             /* card out: unit attention when it is back */
    if (s_reset_req) {                              /* set by the USB interrupt */
        s_reset_req = 0;
        usbd_abort();
        s_state = ST_ARM_CBW;
    }
    /* keep the byte counters small; KiB totals cannot overflow for 4 TB */
    if (s_rd_bytes >= 1u << 20) { s_rd_kib += s_rd_bytes / 1024u; s_rd_bytes %= 1024u; }
    if (s_wr_bytes >= 1u << 20) { s_wr_kib += s_wr_bytes / 1024u; s_wr_bytes %= 1024u; }

    switch (s_state) {
    case ST_ARM_CBW:
        if (usbd_halted(USB_EP_MSC_OUT) || usbd_halted(USB_EP_MSC_IN)) return 0;   /* computer clears first */
        usbd_out_start(s_buf, 31u);
        s_state = ST_CBW;
        return 1;

    case ST_CBW:
        if (!usbd_out_done(&got)) return 0;
        handle_cbw(got);
        return 1;

    case ST_DATA_IN:
        if (!usbd_in_done()) return 0;
        if (s_small) { s_small = 0; end_data_early(); }
        else if (s_left) read_chunk();
        else end_data_early();                      /* H > D: stall IN, else CSW */
        return 1;

    case ST_DATA_OUT:
        if (!usbd_out_done(&got)) return 0;
        write_chunk(got);
        return 1;

    case ST_WAIT_HALT:
        if (usbd_halted(USB_EP_MSC_IN)) return 0;
        send_csw();
        return 1;

    case ST_CSW:
        if (!usbd_in_done()) return 0;
        if (s_eject_req) { s_eject_req = 0; s_ejected = 1; }   /* the computer has the answer: safe to disconnect */
        s_state = ST_ARM_CBW;
        return 1;

    default:                                        /* ST_NEED_RESET: wait for msc_reset() */
        return 0;
    }
}
