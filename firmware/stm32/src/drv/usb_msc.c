/* usb_msc.c -- see usb_msc.h
 * usb_msc.c —— 见 usb_msc.h
 *
 * State machine (msc_poll), one step per call:
 * 状态机（msc_poll），每次调用执行一步：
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
 * 上图：ARM_CBW（EP1 OUT 已准备接收）-> CBW（收到 31 字节）-> 执行 SCSI 命令，
 * 然后进入 DATA_IN（发出扇区 / 应答）、DATA_OUT（收到扇区 -> 写入 SD）或无数据
 * 阶段；数据提前结束时可能进入 WAIT_HALT（IN 端点已 STALL：等电脑清除后再发送
 * 状态）；最后进入 CSW（已发送 13 字节状态）并回到 ARM_CBW。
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
 * 长度不匹配（"13 种情况"，BOT 6.7）：CBW 说明电脑期望多少字节（H）以及方向；
 * 命令本身决定设备实际有多少字节（D）。
 *   H == D             正常
 *   H >  D             发送/接收 D 字节，然后 STALL 该端点，并在 CSW 中把差值
 *                      报告为 "residue"（剩余量）
 *   H <  D，或方向     "phase error"（相位错误，CSW 状态 2）：电脑随后执行
 *   不一致             复位恢复（类复位 + 清除两个端点的 halt）
 * 无效的 CBW（大小或签名错误）会让两个端点都 STALL，直到该复位恢复完成
 * （BOT 6.6.1）；在此期间 msc_on_clear_halt() 让它们保持 STALL。
 *
 * Errors are reported the SCSI way: CSW status 1 ("failed"), then the
 * computer asks REQUEST SENSE and gets key / ASC / ASCQ, e.g.
 *     02/3A/00 not ready, medium not present  (no card, ejected)
 *     03/11/00 unrecovered read error          (SD read failed)
 *     03/0C/00 write error                     (SD write failed)
 *     05/20/00 invalid command,  05/21/00 LBA out of range,  05/24/00 bad field
 *     06/28/00 unit attention: medium may have changed (card (re)inserted)
 * 错误按 SCSI 的方式报告：CSW 状态 1（"failed"），然后电脑发送 REQUEST SENSE，
 * 得到 key / ASC / ASCQ，例如：
 *     02/3A/00 未就绪，介质不存在          （无卡、已弹出）
 *     03/11/00 无法恢复的读错误            （SD 读取失败）
 *     03/0C/00 写错误                      （SD 写入失败）
 *     05/20/00 无效命令，05/21/00 LBA 超出范围，05/24/00 字段错误
 *     06/28/00 unit attention：介质可能已更换（卡被（重新）插入）
 *
 * HINT: on Linux, `dmesg -w` while plugging in shows every SCSI error with
 *       its sense code; on Windows, USBPcap + Wireshark decodes the CBW/CSW.
 * 提示：在 Linux 上，插入时运行 `dmesg -w` 可看到每个 SCSI 错误及其 sense 码；
 *       在 Windows 上，USBPcap + Wireshark 可以解码 CBW/CSW。
 *
 * Sources (all in docs/datasheets/, page = PDF page):
 *   BOT   USB_MSC_Bulk_Only_Transport_1.0.pdf: CBW 5.1 (p. 13), CSW 5.2
 *         (p. 14), reset recovery 5.3.4 (p. 16), 13 cases 6.7 (pp. 18-21)
 *   SCSI  SCSI_Commands_Reference_Manual_Seagate_RevJ.pdf: one section per
 *         command (page given at each command below), sense data table 27
 *         (p. 56), sense keys table 28 (p. 59)
 *   ASC   T10_SCSI_ASC_ASCQ_list.txt: the meaning of every ASC/ASCQ pair
 *   UFI   USB_MSC_UFI_Command_Specification_1.0.pdf: READ FORMAT CAPACITIES
 * Explained with pictures: docs/usb_drive.md sections 7-8,
 * docs/images/usb_bot_sequence.svg.
 * 参考资料（都在 docs/datasheets/ 中，页码 = PDF 页码）：
 *   BOT   USB_MSC_Bulk_Only_Transport_1.0.pdf：CBW 5.1（p. 13），CSW 5.2
 *         （p. 14），复位恢复 5.3.4（p. 16），13 种情况 6.7（pp. 18-21）
 *   SCSI  SCSI_Commands_Reference_Manual_Seagate_RevJ.pdf：每条命令一节
 *         （页码在下文各命令处给出），sense 数据 table 27（p. 56），
 *         sense key table 28（p. 59）
 *   ASC   T10_SCSI_ASC_ASCQ_list.txt：每个 ASC/ASCQ 组合的含义
 *   UFI   USB_MSC_UFI_Command_Specification_1.0.pdf：READ FORMAT CAPACITIES
 * 图解说明：docs/usb_drive.md 第 7-8 节，docs/images/usb_bot_sequence.svg。
 *
 * Byte order: BOT wrappers (CBW, CSW) are little-endian like all of USB;
 * SCSI command blocks and SCSI replies are big-endian. Hence le32 / be32.
 * 字节序：BOT 封装（CBW、CSW）与整个 USB 一样是小端；SCSI 命令块和 SCSI 应答
 * 是大端。因此有 le32 / be32。
 *
 * Threads: everything here runs in the main loop, except msc_reset() and
 * msc_on_clear_halt(), which the USB interrupt calls (they only set flags).
 * 线程：这里的一切都在主循环中运行，只有 msc_reset() 和 msc_on_clear_halt()
 * 由 USB 中断调用（它们只设置标志）。
 */
#include "usb_msc.h"
#include "usb_std.h"
#include "sdcard.h"
#include <string.h>

/* CBW (31 bytes, computer -> device), BOT 5.1:
 *   0  dCBWSignature 43425355h "USBC"    8  dCBWDataTransferLength (H)
 *   4  dCBWTag (echoed in the CSW)      12  bmCBWFlags: bit 7 = 1 data IN
 *  13  bCBWLUN (we have only LUN 0)     14  bCBWCBLength 1..16
 *  15  CBWCB: the SCSI command block (16 bytes, unused tail ignored)
 * CSW (13 bytes, device -> computer), BOT 5.2:
 *   0  dCSWSignature 53425355h "USBS"    4  dCSWTag = dCBWTag
 *   8  dCSWDataResidue = H - bytes moved 12 bCSWStatus 0 ok, 1 failed, 2 phase error
 * CBW（31 字节，电脑 -> 设备），BOT 5.1：偏移 0 为签名 43425355h "USBC"，
 * 4 为 dCBWTag（在 CSW 中原样返回），8 为数据传输长度（H），12 为标志：bit 7 = 1
 * 表示数据 IN，13 为 LUN（我们只有 LUN 0），14 为命令块长度 1..16，15 起为
 * SCSI 命令块（16 字节，未使用的尾部忽略）。
 * CSW（13 字节，设备 -> 电脑），BOT 5.2：偏移 0 为签名 53425355h "USBS"，
 * 4 为 dCSWTag = dCBWTag，8 为 dCSWDataResidue = H - 已传输字节数，12 为
 * bCSWStatus：0 成功，1 失败，2 相位错误。 */
#define CBW_SIG     0x43425355u     /* "USBC" */
#define CSW_SIG     0x53425355u     /* "USBS" */
#define CSW_OK      0u              /* command passed / 命令成功 */
#define CSW_FAILED  1u              /* command failed: the computer asks REQUEST SENSE / 命令失败：电脑会发送 REQUEST SENSE */
#define CSW_PHASE   2u              /* phase error: the computer does a reset recovery / 相位错误：电脑会执行复位恢复 */

/* See the picture at the top of this file.
 * 见本文件开头的示意图。 */
enum { ST_ARM_CBW = 0, ST_CBW, ST_DATA_IN, ST_DATA_OUT, ST_WAIT_HALT, ST_CSW, ST_NEED_RESET };

/* One buffer for everything: the CBW as it arrives, then the reply or 4
 * sectors of READ / WRITE data. Must be in normal SRAM (not CCM) in case DMA
 * is ever used for the SD card.
 * 一个缓冲区通用：先存放到达的 CBW，再存放应答或 4 个扇区的 READ / WRITE 数据。
 * 必须位于普通 SRAM（而非 CCM）中，以备将来 SD 卡使用 DMA。 */
static uint8_t  s_buf[MSC_BUF_BYTES] __attribute__((aligned(4)));
static uint8_t  s_csw[13] __attribute__((aligned(4)));   /* separate: s_buf may still hold data / 单独存放：s_buf 可能仍保存着数据 */

static volatile uint8_t s_reset_req = 1;    /* start with a clean transport / 以干净的传输状态开始 */
static volatile uint8_t s_need_reset;       /* invalid CBW: keep both endpoints stalled / 无效 CBW：保持两个端点 STALL */
static uint8_t  s_state;

/* current command
 * 当前命令 */
static uint32_t s_tag, s_hlen;              /* host's tag and expected data length (H) / 主机的 tag 和期望的数据长度（H） */
static uint8_t  s_hin;                      /* host direction: 1 = IN (device -> host) / 主机方向：1 = IN（设备 -> 主机） */
static uint32_t s_done;                     /* data bytes moved so far (the CSW residue is H - this) / 目前已传输的数据字节数（CSW 的 residue 为 H 减去此值） */
static uint8_t  s_status;                   /* CSW_OK / CSW_FAILED / CSW_PHASE for the coming CSW / 即将发送的 CSW 的状态 */
static uint32_t s_lba, s_left;              /* READ/WRITE: next sector, sectors still to go / READ/WRITE：下一个扇区，剩余扇区数 */
static uint32_t s_chunk;                    /* sectors in the current OUT chunk / 当前 OUT 数据块中的扇区数 */
static uint8_t  s_small;                    /* DATA_IN carries a small reply, not sectors / DATA_IN 传送的是小应答而非扇区 */

/* SCSI state
 * SCSI 状态 */
static uint8_t  s_key, s_asc, s_ascq;       /* sense data for REQUEST SENSE / 供 REQUEST SENSE 返回的 sense 数据 */
static uint8_t  s_medium;                   /* app lent us the card (msc_set_medium) / 应用把卡借给了我们（msc_set_medium） */
static uint8_t  s_ejected;                  /* computer ejected, CSW sent: app may take the card / 电脑已弹出且 CSW 已发送：应用可以收回卡 */
static uint8_t  s_eject_req;                /* eject received, its CSW not sent yet / 已收到弹出命令，其 CSW 尚未发送 */
static uint8_t  s_was_ready;                /* medium_ready() result last time (to see changes) / 上次 medium_ready() 的结果（用于发现变化） */
static uint8_t  s_ua;                       /* unit attention pending: report 06/28/00 once / 有待报告的 unit attention：报告一次 06/28/00 */

/* statistics
 * 统计 */
static uint32_t s_rd_bytes, s_wr_bytes, s_rd_kib, s_wr_kib, s_cmds;   /* for the USB screen and `status` / 供 USB 界面和 `status` 使用 */

/* big-endian (SCSI) and little-endian (BOT) field access
 * 大端（SCSI）和小端（BOT）字段访问 */

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint16_t be16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
static uint32_t le32(const uint8_t *p) { return (uint32_t)p[3] << 24 | (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0]; }
static void put_be32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static void put_le32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

/* Remember why the current command failed, for the REQUEST SENSE that the
 * computer sends next. key = sense key (2 not ready, 3 medium error, 5 illegal
 * request, 6 unit attention), asc / ascq = details (T10 list).
 * 记住当前命令失败的原因，供电脑接下来发送的 REQUEST SENSE 使用。key = sense
 * key（2 未就绪，3 介质错误，5 非法请求，6 unit attention），asc / ascq = 细节
 * （见 T10 列表）。 */
static void sense(uint8_t key, uint8_t asc, uint8_t ascq) { s_key = key; s_asc = asc; s_ascq = ascq; }

/* The card is usable by the computer: lent by the app, not ejected, in the
 * slot and initialised (re-initialised here after a swap). A change from
 * "not ready" to "ready" raises a UNIT ATTENTION, so the computer re-reads
 * the partition table instead of trusting its cache of the old card.
 * 存储卡可以被电脑使用：已由应用借出、未被弹出、在卡槽中且已初始化（换卡后在此
 * 重新初始化）。从"未就绪"变为"就绪"时会产生 UNIT ATTENTION，使电脑重新读取
 * 分区表，而不是信任它对旧卡的缓存。 */
static int medium_ready(void)
{
    int r = s_medium && !s_ejected && !s_eject_req && sd_present() && (sd_is_ready() || sd_init() == 0);
    if (r && !s_was_ready) s_ua = 1;
    s_was_ready = (uint8_t)r;
    return r;
}

/* ------------------------------------------------------------ CSW / stalls */
/* Status phase: send the 13-byte CSW on EP1 IN. Residue = bytes the computer
 * expected but did not get (or sent but we did not use).
 * 状态阶段：在 EP1 IN 上发送 13 字节的 CSW。Residue = 电脑期望但未收到（或已
 * 发送但我们未使用）的字节数。 */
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
 * OUT: the CSW goes on IN, which is free, so send it now.
 * 数据阶段提前结束（没有数据，或少于电脑期望的量）：STALL 数据端点使电脑停止
 * 等待，然后发送 CSW。
 * IN：CSW 也走 IN 端点，因此要等电脑清除 halt。
 * OUT：CSW 走空闲的 IN 端点，因此立即发送。 */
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

/* Command without data (or failed before its data): status + early end.
 * 无数据的命令（或在数据阶段前就失败）：设置状态 + 提前结束。 */
static void no_data(uint8_t status)
{
    s_status = status;
    end_data_early();
}

/* Small reply prepared in s_buf (INQUIRY, REQUEST SENSE, ...), len bytes.
 * 在 s_buf 中准备好的小应答（INQUIRY、REQUEST SENSE 等），长度 len 字节。 */
static void reply(uint32_t len)
{
    s_status = CSW_OK;
    if (s_hlen == 0) { s_status = CSW_PHASE; send_csw(); return; }   /* case 2: computer expects nothing / 情况 2：电脑不期望任何数据 */
    if (!s_hin)      { no_data(CSW_PHASE); return; }                  /* case 10: wrong direction / 情况 10：方向错误 */
    if (len > s_hlen) len = s_hlen;                                   /* allocation length rules / 以分配长度为准 */
    if (len == 0) { end_data_early(); return; }
    s_small = 1;
    s_done = len;
    usbd_in_start(s_buf, len);
    s_state = ST_DATA_IN;
}

/* ------------------------------------------------------------ READ / WRITE */
/* READ(10): read the next up to 4 sectors (2 KB) from the card into s_buf
 * and start sending them. Called again from msc_poll() each time a chunk has
 * gone out, so the card and USB take turns (no double buffer: SRAM is full).
 * READ(10)：从卡中读取接下来最多 4 个扇区（2 KB）到 s_buf 并开始发送。每当一个
 * 数据块发送完毕，msc_poll() 会再次调用它，因此存储卡和 USB 轮流工作（没有双
 * 缓冲：SRAM 已满）。 */
static void read_chunk(void)
{
    uint32_t k = s_left < MSC_BUF_BYTES / MSC_BLOCK ? s_left : MSC_BUF_BYTES / MSC_BLOCK;
    if (sd_read(s_buf, s_lba, k) != 0) {
        sense(0x03, 0x11, 0x00);                    /* medium error: unrecovered read error / 介质错误：无法恢复的读错误 */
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

/* WRITE(10): get ready to receive the next up to 4 sectors from the computer.
 * WRITE(10)：准备从电脑接收接下来最多 4 个扇区。 */
static void write_arm(void)
{
    s_chunk = s_left < MSC_BUF_BYTES / MSC_BLOCK ? s_left : MSC_BUF_BYTES / MSC_BLOCK;
    usbd_out_start(s_buf, s_chunk * MSC_BLOCK);
    s_state = ST_DATA_OUT;
}

/* WRITE(10): a chunk has arrived; write it to the card, then ask for the
 * next one or finish. Writing before accepting more data is what makes
 * SYNCHRONIZE CACHE trivial: nothing is ever held back in RAM.
 * WRITE(10)：一个数据块已到达；把它写入存储卡，然后请求下一块或结束。先写入再
 * 接收更多数据，使 SYNCHRONIZE CACHE 变得非常简单：RAM 中从不滞留任何数据。 */
static void write_chunk(uint32_t got)
{
    s_done += got;
    if (got != s_chunk * MSC_BLOCK) {               /* computer sent a short packet: confused / 电脑发来短包：状态混乱 */
        no_data(CSW_PHASE);
        return;
    }
    if (sd_write(s_buf, s_lba, s_chunk) != 0) {
        sense(0x03, 0x0C, 0x00);                    /* medium error: write error / 介质错误：写错误 */
        no_data(CSW_FAILED);                        /* stalls OUT if more data was coming / 如果还有数据要来，则 STALL OUT 端点 */
        return;
    }
    s_lba += s_chunk;
    s_left -= s_chunk;
    s_wr_bytes += got;
    if (s_left) write_arm();
    else { s_status = CSW_OK; end_data_early(); }    /* H > D: stall the rest / H > D：STALL 掉剩余部分 */
}

/* READ(10) / WRITE(10): LBA cdb[2..5], count cdb[7..8] (big-endian).
 * Seagate 3.16 READ (10) p. 136, 3.60 WRITE (10) p. 249.
 * Checks, in order: card ready (else 02/3A/00), range (else 05/21/00), then
 * that the CBW agrees with the command (H, direction) - else phase error.
 * READ(10) / WRITE(10)：LBA 在 cdb[2..5]，扇区数在 cdb[7..8]（大端）。
 * Seagate 3.16 READ (10) p. 136，3.60 WRITE (10) p. 249。
 * 依次检查：卡已就绪（否则 02/3A/00），范围合法（否则 05/21/00），然后检查 CBW
 * 与命令一致（H、方向）—— 否则为相位错误。 */
static void rw10(const uint8_t *cdb, int is_write)
{
    uint32_t lba = be32(cdb + 2), n = be16(cdb + 7);
    uint32_t bytes = n * MSC_BLOCK;

    if (!medium_ready()) { sense(0x02, 0x3A, 0x00); no_data(CSW_FAILED); return; }
    if (lba >= sd_sector_count() || n > sd_sector_count() - lba) {
        sense(0x05, 0x21, 0x00);                    /* LBA out of range / LBA 超出范围 */
        no_data(CSW_FAILED);
        return;
    }
    if (n == 0) { no_data(CSW_OK); return; }
    /* direction and length checks (BOT cases 2, 3, 7, 8, 10, 13)
     * 方向和长度检查（BOT 情况 2、3、7、8、10、13） */
    if (s_hlen == 0 || (int)s_hin == is_write || s_hlen < bytes) { no_data(CSW_PHASE); return; }

    s_lba = lba;
    s_left = n;
    s_status = CSW_OK;
    if (is_write) write_arm();
    else read_chunk();
}

/* ------------------------------------------------------------ SCSI commands */
/* INQUIRY (12h), Seagate 3.6 p. 92: "what are you?". 36-byte standard data:
 * device type, removable bit, version, vendor / product / revision strings
 * (space-padded, shown by the OS). EVPD = 1 asks for a "vital product data"
 * page; we only have page 00h, the list of pages.
 * INQUIRY（12h），Seagate 3.6 p. 92："你是什么设备？"。36 字节标准数据：设备
 * 类型、可移动位、版本、厂商 / 产品 / 修订版本字符串（以空格填充，由操作系统
 * 显示）。EVPD = 1 时请求一个 "vital product data"（重要产品数据）页；我们只有
 * 00h 页，即页列表。 */
static void inquiry(const uint8_t *cdb)
{
    uint16_t alloc = be16(cdb + 3);
    memset(s_buf, 0, 36);
    if (cdb[1] & 1u) {                              /* EVPD: vital product data pages / EVPD：重要产品数据页 */
        if (cdb[2] != 0x00) { sense(0x05, 0x24, 0x00); no_data(CSW_FAILED); return; }
        s_buf[3] = 1;                               /* page 0: list of pages = {0x00} / 第 0 页：页列表 = {0x00} */
        reply(alloc < 5u ? alloc : 5u);
        return;
    }
    s_buf[0] = 0x00;                                /* direct-access block device / 直接访问块设备 */
    s_buf[1] = 0x80;                                /* removable medium / 可移动介质 */
    s_buf[2] = 0x04;                                /* SPC-2 */
    s_buf[3] = 0x02;                                /* response data format 2 / 响应数据格式 2 */
    s_buf[4] = 36 - 5;                              /* additional length / 附加长度 */
    memcpy(s_buf + 8,  "AudioBud", 8);              /* vendor, 8 chars / 厂商，8 个字符 */
    memcpy(s_buf + 16, "SD card         ", 16);     /* product, 16 chars / 产品，16 个字符 */
    memcpy(s_buf + 32, "2.0 ", 4);                  /* revision, 4 chars / 修订版本，4 个字符 */
    reply(alloc < 36u ? alloc : 36u);
}

/* REQUEST SENSE (03h), Seagate 3.37 p. 195: return why the last command
 * failed, as 18 bytes of fixed-format sense data (table 27, p. 56): byte 2
 * key, bytes 12 / 13 ASC / ASCQ.
 * REQUEST SENSE（03h），Seagate 3.37 p. 195：以 18 字节固定格式的 sense 数据
 * （table 27，p. 56）返回上一条命令失败的原因：字节 2 为 key，字节 12 / 13 为
 * ASC / ASCQ。 */
static void request_sense(const uint8_t *cdb)
{
    memset(s_buf, 0, 18);
    s_buf[0] = 0x70;                                /* current error, fixed format / 当前错误，固定格式 */
    s_buf[2] = s_key;
    s_buf[7] = 10;                                  /* additional length / 附加长度 */
    s_buf[12] = s_asc;
    s_buf[13] = s_ascq;
    sense(0, 0, 0);                                 /* reading the sense clears it / 读取 sense 后将其清除 */
    reply(cdb[4] < 18u ? cdb[4] : 18u);
}

/* Run one SCSI command block (cdb[0] = operation code). Each case ends
 * by starting a data phase (reply, read_chunk, write_arm) or by no_data().
 * 执行一个 SCSI 命令块（cdb[0] = 操作码）。每个分支最后要么启动数据阶段
 * （reply、read_chunk、write_arm），要么调用 no_data()。 */
static void scsi(const uint8_t *cdb)
{
    uint8_t op = cdb[0];
    s_cmds++;

    /* INQUIRY and REQUEST SENSE always work; everything else first reports
     * a pending unit attention (card changed) once.
     * INQUIRY 和 REQUEST SENSE 总是可以执行；其他命令会先报告一次待处理的
     * unit attention（卡已更换）。 */
    if (op == 0x12) { inquiry(cdb); return; }
    if (op == 0x03) { request_sense(cdb); return; }
    int ready = medium_ready();
    if (s_ua) { s_ua = 0; sense(0x06, 0x28, 0x00); no_data(CSW_FAILED); return; }

    switch (op) {
    case 0x00:                                      /* TEST UNIT READY (Seagate 3.53 p. 230): the OS asks every 1-2 s / TEST UNIT READY（Seagate 3.53 p. 230）：操作系统每 1-2 s 询问一次 */
        if (!ready) { sense(0x02, 0x3A, 0x00); no_data(CSW_FAILED); }
        else no_data(CSW_OK);
        return;

    case 0x1A:                                      /* MODE SENSE(6): header only, not write-protected / MODE SENSE(6)：只有头部，未写保护 */
        /* Seagate 3.11 p. 111. 4-byte header: [0] mode data length (3 = the
         * bytes after it), [2] device-specific: bit 7 WP = 0 (writable),
         * [3] block descriptor length 0; no mode pages.
         * Seagate 3.11 p. 111。4 字节头部：[0] 模式数据长度（3 = 其后的字节数），
         * [2] 设备相关字段：bit 7 WP = 0（可写），[3] 块描述符长度 0；没有模式页。 */
        memset(s_buf, 0, 4);
        s_buf[0] = 3;
        reply(cdb[4] < 4u ? cdb[4] : 4u);
        return;

    case 0x5A: {                                    /* MODE SENSE(10), Seagate 3.12 p. 114: 8-byte header, length 6 / MODE SENSE(10)，Seagate 3.12 p. 114：8 字节头部，长度 6 */
        uint16_t alloc = be16(cdb + 7);
        memset(s_buf, 0, 8);
        s_buf[1] = 6;
        reply(alloc < 8u ? alloc : 8u);
        return;
    }

    case 0x23: {                                    /* READ FORMAT CAPACITIES (Windows asks) / READ FORMAT CAPACITIES（Windows 会询问） */
        /* UFI 4.10 (p. 33): 4-byte list header + one 8-byte descriptor:
         * number of blocks, descriptor type, block length (3 bytes).
         * UFI 4.10（p. 33）：4 字节列表头 + 一个 8 字节描述符：块数、描述符
         * 类型、块长度（3 字节）。 */
        uint16_t alloc = be16(cdb + 7);
        memset(s_buf, 0, 12);
        s_buf[3] = 8;                               /* capacity list length / 容量列表长度 */
        put_be32(s_buf + 4, ready ? sd_sector_count() : 0u);
        s_buf[8] = ready ? 0x02 : 0x03;             /* 2 = formatted media, 3 = no media / 2 = 已格式化介质，3 = 无介质 */
        s_buf[10] = (uint8_t)(MSC_BLOCK >> 8);
        s_buf[11] = (uint8_t)MSC_BLOCK;
        reply(alloc < 12u ? alloc : 12u);
        return;
    }

    case 0x25:                                      /* READ CAPACITY(10), Seagate 3.22 p. 155: last LBA + block size / READ CAPACITY(10)，Seagate 3.22 p. 155：最后一个 LBA + 块大小 */
        if (!ready) { sense(0x02, 0x3A, 0x00); no_data(CSW_FAILED); return; }
        put_be32(s_buf, sd_sector_count() - 1u);    /* last LBA / 最后一个 LBA */
        put_be32(s_buf + 4, MSC_BLOCK);
        reply(8);
        return;

    case 0x28: rw10(cdb, 0); return;                /* READ(10) */
    case 0x2A: rw10(cdb, 1); return;                /* WRITE(10) */

    case 0x1B:                                      /* START STOP UNIT, Seagate 3.49 p. 223 */
        /* cdb[4] bit 1 LoEj, bit 0 Start. "Eject" on the computer sends
         * LoEj = 1, Start = 0. Flush the card, then report the eject to the
         * app only after this command's CSW (see ST_CSW in msc_poll).
         * cdb[4] bit 1 为 LoEj，bit 0 为 Start。电脑上的"弹出"会发送 LoEj = 1、
         * Start = 0。先把数据刷入存储卡，然后只在本命令的 CSW 发送之后才向应用
         * 报告弹出（见 msc_poll 中的 ST_CSW）。 */
        if ((cdb[4] & 0x03u) == 0x02u) {            /* LoEj=1, Start=0: eject / LoEj=1，Start=0：弹出 */
            if (ready) sd_sync();
            s_eject_req = 1;                        /* msc_ejected() after this CSW is sent / 本 CSW 发送后 msc_ejected() 才生效 */
        }
        no_data(CSW_OK);
        return;

    case 0x1E:                                      /* PREVENT/ALLOW MEDIUM REMOVAL: nothing to lock / PREVENT/ALLOW MEDIUM REMOVAL：没有可锁定的东西 */
    case 0x2F:                                      /* VERIFY(10): the card checks its own ECC / VERIFY(10)：存储卡自己检查 ECC */
        no_data(CSW_OK);
        return;

    case 0x35:                                      /* SYNCHRONIZE CACHE(10), Seagate 3.51 p. 227 */
        if (ready) sd_sync();
        no_data(CSW_OK);
        return;

    default:
        sense(0x05, 0x20, 0x00);                    /* invalid command operation code / 无效的命令操作码 */
        no_data(CSW_FAILED);
        return;
    }
}

/* A packet arrived where a CBW was expected. BOT 6.2 (p. 17): "valid" =
 * exactly 31 bytes with the right signature; "meaningful" = sensible LUN and
 * command length. Not valid: stall both endpoints until a reset recovery
 * (6.6.1). Valid but not meaningful: fail the command normally.
 * 在期望 CBW 的位置收到了一个数据包。BOT 6.2（p. 17）："valid"（有效）= 恰好
 * 31 字节且签名正确；"meaningful"（有意义）= LUN 和命令长度合理。无效：STALL
 * 两个端点直到复位恢复（6.6.1）。有效但无意义：按正常方式让命令失败。 */
static void handle_cbw(uint32_t got)
{
    if (got != 31u || le32(s_buf) != CBW_SIG) {     /* not a valid CBW: BOT 6.6.1 / 不是有效的 CBW：BOT 6.6.1 */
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
    memcpy(cdb, s_buf + 15, sizeof cdb);            /* s_buf is reused for the reply / s_buf 会被复用来存放应答 */
    uint8_t lun = s_buf[13] & 0x0Fu, cblen = s_buf[14] & 0x1Fu;
    if (lun != 0 || cblen < 1u || cblen > 16u) {    /* valid but not meaningful / 有效但无意义 */
        sense(0x05, 0x24, 0x00);
        no_data(CSW_FAILED);
        return;
    }
    scsi(cdb);
}

/* ------------------------------------------------------------ public */
/* USB interrupt: bus reset, SET_CONFIGURATION, or the class request
 * "Bulk-Only Mass Storage Reset" (BOT 3.1). Only sets flags; msc_poll()
 * does the work in the main loop. Ends the "invalid CBW" lock.
 * USB 中断：总线复位、SET_CONFIGURATION，或类请求 "Bulk-Only Mass Storage
 * Reset"（BOT 3.1）。只设置标志；实际工作由 msc_poll() 在主循环中完成。解除
 * "无效 CBW" 锁定。 */
void msc_reset(void)
{
    s_need_reset = 0;
    s_reset_req = 1;
}

/* USB interrupt, CLEAR_FEATURE(ENDPOINT_HALT): may the halt be cleared?
 * Not while waiting for a reset recovery after an invalid CBW (BOT 6.6.1).
 * USB 中断，CLEAR_FEATURE(ENDPOINT_HALT)：是否允许清除 halt？在收到无效 CBW 后
 * 等待复位恢复期间不允许（BOT 6.6.1）。 */
int msc_on_clear_halt(uint8_t ep)
{
    (void)ep;
    return !s_need_reset;
}

/* App: lend the card to the computer (1) or take it back (0). While 0,
 * every access answers "medium not present" (02/3A/00).
 * 应用：把存储卡借给电脑（1）或收回（0）。为 0 时，每次访问都回答"介质不存在"
 * （02/3A/00）。 */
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

/* Main loop, called by usb_poll() up to 8 times per pass. Does at most one
 * step of the state machine (picture at the top of this file).
 * Returns 1 if it did something (call again), 0 if it is waiting.
 * 主循环中由 usb_poll() 每轮最多调用 8 次。每次最多执行状态机的一步（见本文件
 * 开头的示意图）。做了事情时返回 1（应再次调用），正在等待时返回 0。 */
int msc_poll(void)
{
    uint32_t got;

    if (!sd_present()) s_was_ready = 0;             /* card out: unit attention when it is back / 卡被拔出：插回时产生 unit attention */
    if (s_reset_req) {                              /* set by the USB interrupt / 由 USB 中断设置 */
        s_reset_req = 0;
        usbd_abort();
        s_state = ST_ARM_CBW;
    }
    /* keep the byte counters small; KiB totals cannot overflow for 4 TB
     * 让字节计数器保持较小；KiB 总数在 4 TB 以内不会溢出 */
    if (s_rd_bytes >= 1u << 20) { s_rd_kib += s_rd_bytes / 1024u; s_rd_bytes %= 1024u; }
    if (s_wr_bytes >= 1u << 20) { s_wr_kib += s_wr_bytes / 1024u; s_wr_bytes %= 1024u; }

    switch (s_state) {
    case ST_ARM_CBW:
        if (usbd_halted(USB_EP_MSC_OUT) || usbd_halted(USB_EP_MSC_IN)) return 0;   /* computer clears first / 等电脑先清除 */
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
        else end_data_early();                      /* H > D: stall IN, else CSW / H > D：STALL IN，否则发送 CSW */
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
        if (s_eject_req) { s_eject_req = 0; s_ejected = 1; }   /* the computer has the answer: safe to disconnect / 电脑已收到应答：可以安全断开 */
        s_state = ST_ARM_CBW;
        return 1;

    default:                                        /* ST_NEED_RESET: wait for msc_reset() / ST_NEED_RESET：等待 msc_reset() */
        return 0;
    }
}
