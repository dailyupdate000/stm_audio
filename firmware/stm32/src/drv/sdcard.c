/* sdcard.c -- see sdcard.h
 *
 * microSD card in SPI mode on SPI1, polled and blocking (no DMA, no IRQ).
 *   PA5 SCK, PA6 MISO, PA7 MOSI (AF5); CS = PA4 (PCB) / PE7 (DISC1), plain GPIO;
 *   PC4 card detect (low = card present, internal pull-up).
 * SPI clock: 328 kHz during init (cards must be initialised at 100-400 kHz),
 * then 21 MHz (SD default-speed limit is 25 MHz).
 * Supports SDSC v1, SDSC v2 (byte addressing) and SDHC/SDXC (block addressing).
 * Caller: FatFs via diskio.c, main loop only.
 *
 * SPI-mode protocol in short:
 *   command = 6 bytes: 0x40|cmd, 32-bit arg (MSB first), CRC7<<1|1.
 *   response R1 arrives within 8 bytes; bit7 = 0 marks it. R1 = 0x01 means
 *   "idle" (still initialising), 0x00 = ok, other bits = errors.
 *   data blocks start with a token (0xFE read/single write, 0xFC multi write,
 *   0xFD = stop multi write) and end with a 16-bit CRC (ignored here).
 *   While the card is busy (programming flash) it holds MISO low: 0xFF = ready.
 *
 * HINT: on a scope, CS must go low around each command and SCK must only run
 * while MOSI idles high (0xFF). If CMD0 never returns 0x01: check CS pin, MISO
 * pull-up and 3.3 V at the card. Random read errors at 21 MHz but not at the
 * slow speed -> long wires / missing series resistors: lower spi_speed(1) to
 * BR=2 (10.5 MHz) as a test.
 *
 * sdcard.c —— 参见 sdcard.h
 *
 * microSD 卡工作在 SPI 模式，接在 SPI1 上，轮询且阻塞（无 DMA，无中断）。
 *   PA5 SCK，PA6 MISO，PA7 MOSI（AF5）；CS = PA4（PCB）/ PE7（DISC1），普通 GPIO；
 *   PC4 卡检测（低电平 = 有卡，内部上拉）。
 * SPI 时钟：初始化期间 328 kHz（卡必须在 100-400 kHz 下初始化），之后 21 MHz
 * （SD 默认速度上限为 25 MHz）。
 * 支持 SDSC v1、SDSC v2（字节寻址）和 SDHC/SDXC（块寻址）。
 * 调用者：经 diskio.c 的 FatFs，仅在主循环中。
 *
 * SPI 模式协议简述：
 *   命令 = 6 字节：0x40|cmd，32 位参数（高位在前），CRC7<<1|1。
 *   R1 响应在 8 个字节内到达；以 bit7 = 0 作为标志。R1 = 0x01 表示
 *   "idle"（仍在初始化），0x00 = 正常，其他位 = 错误。
 *   数据块以一个令牌开头（0xFE 读/单块写，0xFC 多块写，0xFD = 停止多块写），
 *   以 16 位 CRC 结尾（此处忽略）。
 *   卡忙（正在编程闪存）时会把 MISO 拉低：0xFF = 就绪。
 *
 * 提示：用示波器看时，每条命令前后 CS 必须为低，并且 SCK 只能在 MOSI 空闲为高（0xFF）
 * 时运行。如果 CMD0 一直不返回 0x01：检查 CS 引脚、MISO 上拉以及卡上的 3.3 V。
 * 在 21 MHz 下随机出现读错误、低速下却没有 -> 导线过长 / 缺少串联电阻：作为测试，
 * 把 spi_speed(1) 降到 BR=2（10.5 MHz）。
 */
#include "sdcard.h"
#include "board.h"
#include "gpio.h"
#include "systime.h"

#define CMD0   0u   /* GO_IDLE_STATE */
#define CMD8   8u   /* SEND_IF_COND */
#define CMD9   9u   /* SEND_CSD */
#define CMD12 12u   /* STOP_TRANSMISSION */
#define CMD16 16u   /* SET_BLOCKLEN */
#define CMD17 17u   /* READ_SINGLE_BLOCK */
#define CMD18 18u   /* READ_MULTIPLE_BLOCK */
#define CMD24 24u   /* WRITE_BLOCK */
#define CMD25 25u   /* WRITE_MULTIPLE_BLOCK */
#define CMD55 55u   /* APP_CMD */
#define CMD58 58u   /* READ_OCR */
#define ACMD41 41u  /* SD_SEND_OP_COND */
/* Pass ACMDs to send_cmd() as (0x80 | n): it sends CMD55 first.
 * 把 ACMD 以 (0x80 | n) 的形式传给 send_cmd()：它会先发送 CMD55。 */

static int      s_ready;
static int      s_block_addr;      /* SDHC/SDXC: sector addressing / SDHC/SDXC：按扇区寻址 */
static uint32_t s_sectors;

/* SPI1 baud rate: CR1.BR divides PCLK2 (84 MHz) by 2^(BR+1). SPE must be 0
 * while BR changes.
 * SPI1 波特率：CR1.BR 把 PCLK2（84 MHz）除以 2^(BR+1)。修改 BR 时 SPE 必须为 0。 */
static void spi_speed(int fast)
{
    SPI1->CR1 &= ~SPI_CR1_SPE;
    SPI1->CR1 = (SPI1->CR1 & ~SPI_CR1_BR) | (fast ? (1u << SPI_CR1_BR_Pos)    /* 84/4  = 21 MHz  */
                                                  : (7u << SPI_CR1_BR_Pos));  /* 84/256 = 328 kHz */
    SPI1->CR1 |= SPI_CR1_SPE;
}

/* Full-duplex exchange of one byte. DR is accessed as 8 bits (on the F4 a
 * 16-bit access works too, but STM32s with an SPI FIFO need 8-bit: port-safe).
 * No timeout: if SPI1 is not clocked/enabled this spins forever.
 * 全双工交换一个字节。DR 按 8 位访问（在 F4 上 16 位访问也可以，但带 SPI FIFO 的
 * STM32 需要 8 位访问：便于移植）。没有超时：若 SPI1 未开时钟/未使能，这里会永远空转。 */
static uint8_t xfer(uint8_t b)
{
    while (!(SPI1->SR & SPI_SR_TXE)) { }
    *(volatile uint8_t *)&SPI1->DR = b;
    while (!(SPI1->SR & SPI_SR_RXNE)) { }
    return *(volatile uint8_t *)&SPI1->DR;
}

static void cs(int active) { gpio_write(PIN_SD_CS, !active); }   /* CS is active low / CS 低电平有效 */

/* Clock 0xFF until the card releases MISO (reads 0xFF) or `ms` passes. 1 = ready.
 * 持续发送 0xFF，直到卡释放 MISO（读到 0xFF）或经过 `ms` 毫秒。1 = 就绪。 */
static int wait_ready(uint32_t ms)
{
    uint32_t t0 = millis();
    do { if (xfer(0xFF) == 0xFF) return 1; } while ((uint32_t)(millis() - t0) < ms);
    return 0;
}

/* CS high plus one extra byte: SD cards only release MISO on the next clock.
 * CS 拉高再多发一个字节：SD 卡要到下一个时钟才释放 MISO。 */
static void deselect(void) { cs(0); xfer(0xFF); }

/* CS low and wait (max 500 ms) until the card is not busy. 1 = ok.
 * CS 拉低并等待（最多 500 ms）直到卡不忙。1 = 成功。 */
static int select_card(void)
{
    cs(1);
    xfer(0xFF);
    if (wait_ready(500)) return 1;
    deselect();
    return 0;
}

/* Send one command, return the R1 response (0xFF = no answer / card busy).
 * Leaves CS LOW so the caller can read extra response bytes (R3/R7) or data;
 * the caller must deselect(). For R3/R7 (CMD58/CMD8) the 4 trailing bytes
 * are read by the caller.
 * 发送一条命令，返回 R1 响应（0xFF = 无应答 / 卡忙）。CS 保持为低，以便调用者读取额外的
 * 响应字节（R3/R7）或数据；调用者必须调用 deselect()。对于 R3/R7（CMD58/CMD8），
 * 后面的 4 个字节由调用者读取。 */
static uint8_t send_cmd(uint8_t cmd, uint32_t arg)
{
    if (cmd & 0x80u) {                         /* ACMD: CMD55 first / ACMD：先发 CMD55 */
        cmd &= 0x7Fu;
        uint8_t r = send_cmd(CMD55, 0);
        if (r > 1u) return r;
    }
    /* CMD12 is sent in the middle of a multi-block read: no re-select there.
     * CMD12 是在多块读的中途发送的：此时不重新选中。 */
    if (cmd != CMD12) { deselect(); if (!select_card()) return 0xFF; }
    xfer((uint8_t)(0x40u | cmd));              /* start bit 0, transmission bit 1, index / 起始位 0，传输位 1，命令索引 */
    xfer((uint8_t)(arg >> 24)); xfer((uint8_t)(arg >> 16)); xfer((uint8_t)(arg >> 8)); xfer((uint8_t)arg);
    xfer(cmd == CMD0 ? 0x95 : cmd == CMD8 ? 0x87 : 0x01);   /* valid CRC only needed for CMD0/8 / 只有 CMD0/8 需要有效的 CRC */
    if (cmd == CMD12) xfer(0xFF);              /* skip the stuff byte after CMD12 / 跳过 CMD12 之后的填充字节 */
    uint8_t r, n = 10;
    do { r = xfer(0xFF); } while ((r & 0x80u) && --n);      /* R1 has bit7 = 0 / R1 的 bit7 = 0 */
    return r;
}

/* Read one data block of `len` bytes after a read command / CMD9.
 * Waits max 200 ms for the 0xFE start token. 1 = ok.
 * 在读命令 / CMD9 之后读取一个 `len` 字节的数据块。最多等待 200 ms 的 0xFE 起始令牌。
 * 1 = 成功。 */
static int rx_block(uint8_t *buf, uint32_t len)
{
    uint8_t token;
    uint32_t t0 = millis();
    do { token = xfer(0xFF); } while (token == 0xFF && (uint32_t)(millis() - t0) < 200u);
    if (token != 0xFE) return 0;               /* 0x0X here would be a data-error token / 此处若为 0x0X 则是数据错误令牌 */
    for (uint32_t i = 0; i < len; i++) buf[i] = xfer(0xFF);
    xfer(0xFF); xfer(0xFF);                    /* CRC */
    return 1;
}

/* Send one 512-byte block with `token` (0xFE single, 0xFC multi), or only the
 * 0xFD stop token (buf unused). 1 = the card accepted the data. The card then
 * goes busy; the NEXT select_card()/wait_ready() waits for it.
 * 用 `token`（0xFE 单块，0xFC 多块）发送一个 512 字节的块，或者只发送 0xFD 停止令牌
 * （不使用 buf）。1 = 卡已接受数据。随后卡进入忙状态；由下一次
 * select_card()/wait_ready() 等待它。 */
static int tx_block(const uint8_t *buf, uint8_t token)
{
    if (!wait_ready(500)) return 0;
    xfer(token);
    if (token == 0xFD) return 1;               /* stop-tran token / 停止传输令牌 */
    for (uint32_t i = 0; i < 512u; i++) xfer(buf[i]);
    xfer(0xFF); xfer(0xFF);                    /* dummy CRC (CRC is off in SPI mode) / 虚设 CRC（SPI 模式下 CRC 关闭） */
    return (xfer(0xFF) & 0x1Fu) == 0x05u;      /* data accepted / 数据已被接受 */
}

/* PC4 pull-up is configured in board_init(), so this is valid before sd_init().
 * PC4 上拉在 board_init() 中配置，因此在 sd_init() 之前此函数就有效。 */
/* SD_HAS_DETECT 0 (board.h): no card-detect switch wired, so the card is
 * assumed present; removal is then noticed only through failed accesses.
 * Seeing the slot empty clears "ready" for good: a card pushed back in (or
 * a different one) has lost power and must get the full sd_init() again.
 * app.c polls this every second and usb_msc.c on every pass, so a swap is
 * noticed even when nothing reads the card meanwhile.
 * SD_HAS_DETECT 为 0（board.h）：没有接卡检测开关，因此假定卡存在；此时只能通过访问失败
 * 来发现卡被拔出。一旦看到卡槽为空就永久清除 "ready"：重新插入的卡（或换了一张卡）
 * 已经断过电，必须重新完整执行 sd_init()。app.c 每秒轮询一次，usb_msc.c 每一轮都轮询，
 * 因此即使期间没有读卡也能发现换卡。 */
int sd_present(void)
{
#if SD_HAS_DETECT
    int p = !gpio_read(PIN_SD_DETECT);
    if (!p) s_ready = 0;
    return p;
#else
    return 1;
#endif
}

/* A removed card is never "ready": the next disk_status() then reports
 * STA_NOINIT and FatFs re-initialises a newly inserted card on its own.
 * 拔出的卡永远不是 "ready"：下一次 disk_status() 会报告 STA_NOINIT，FatFs 会自行
 * 重新初始化新插入的卡。 */
int sd_is_ready(void)
{
    if (!sd_present()) s_ready = 0;
    return s_ready;
}
uint32_t sd_sector_count(void) { return s_sectors; }

/* Full card initialisation. Blocking, up to ~1 s (ACMD41 loop) plus a few ms.
 * Returns 0 ok, -1 no card, -2 no answer to CMD0, -3 voltage check failed,
 * -4/-6 ACMD41 timeout (v2/v1), -5 CMD58 failed, -7 CMD16 failed,
 * -8 CSD (CMD9) could not be read.
 * Sequence: 80 clocks with CS high -> CMD0 (enter SPI mode, idle) ->
 * CMD8 (v2 cards echo 0x1AA) -> ACMD41 until not idle -> CMD58 (read CCS:
 * block or byte addressing) -> CMD9 (CSD -> card size) -> switch to fast clock.
 * 完整的卡初始化。阻塞，最长约 1 s（ACMD41 循环）再加几 ms。
 * 返回 0 成功，-1 无卡，-2 CMD0 无应答，-3 电压检查失败，-4/-6 ACMD41 超时（v2/v1），
 * -5 CMD58 失败，-7 CMD16 失败，-8 无法读取 CSD（CMD9）。
 * 流程：CS 为高时发 80 个时钟 -> CMD0（进入 SPI 模式，idle）-> CMD8（v2 卡回显 0x1AA）
 * -> 反复 ACMD41 直到不再 idle -> CMD58（读取 CCS：块寻址还是字节寻址）
 * -> CMD9（CSD -> 卡容量）-> 切换到高速时钟。 */
int sd_init(void)
{
    s_ready = 0;
    RCC->APB2ENR |= RCC_APB2ENR_SPI1EN;
    gpio_af(PIN_SPI1_SCK, 5, GPIO_SPEED_HIGH);
    gpio_af(PIN_SPI1_MISO, 5, GPIO_PULLUP);    /* idle reads 0xFF when nothing drives MISO / 无器件驱动 MISO 时空闲读到 0xFF */
    gpio_af(PIN_SPI1_MOSI, 5, GPIO_SPEED_HIGH);
    gpio_out(PIN_SD_CS, GPIO_PP);
    gpio_in(PIN_SD_DETECT, GPIO_PULLUP);
    cs(0);
    /* SSM + SSI: NSS handled in software and held "high", so master mode
     * does not fault (MODF); CS is the separate GPIO above.
     * SSM + SSI：NSS 由软件处理并保持为"高"，使主模式不会出错（MODF）；
     * CS 是上面那个独立的 GPIO。 */
    SPI1->CR1 = SPI_CR1_MSTR | SPI_CR1_SSM | SPI_CR1_SSI;   /* mode 0, 8-bit, MSB first / 模式 0，8 位，高位在前 */
    spi_speed(0);

    if (!sd_present()) return -1;
    for (int i = 0; i < 10; i++) xfer(0xFF);  /* >= 74 clocks with CS high / CS 为高时 >= 74 个时钟 */

    if (send_cmd(CMD0, 0) != 1u) { deselect(); return -2; }
    uint32_t t0 = millis();
    uint8_t ocr[4];
    /* CMD8 arg 0x1AA: VHS = 1 (2.7-3.6 V), check pattern 0xAA.
     * CMD8 参数 0x1AA：VHS = 1（2.7-3.6 V），校验模式 0xAA。 */
    if (send_cmd(CMD8, 0x1AA) == 1u) {        /* SD v2 */
        for (int i = 0; i < 4; i++) ocr[i] = xfer(0xFF);
        if (ocr[2] != 0x01 || ocr[3] != 0xAA) { deselect(); return -3; }
        while (send_cmd(0x80u | ACMD41, 1uL << 30)) {        /* HCS */
            if ((uint32_t)(millis() - t0) > 1000u) { deselect(); return -4; }
        }
        if (send_cmd(CMD58, 0)) { deselect(); return -5; }
        for (int i = 0; i < 4; i++) ocr[i] = xfer(0xFF);
        s_block_addr = (ocr[0] & 0x40u) != 0;                  /* CCS */
    } else {                                                    /* SD v1 */
        /* CMD8 rejected (illegal command): old SDSC card. MMC is not supported.
         * CMD8 被拒绝（非法命令）：老式 SDSC 卡。不支持 MMC。 */
        while (send_cmd(0x80u | ACMD41, 0)) {
            if ((uint32_t)(millis() - t0) > 1000u) { deselect(); return -6; }
        }
        s_block_addr = 0;
        if (send_cmd(CMD16, 512)) { deselect(); return -7; }
    }

    /* Card size from the 16-byte CSD register. A card that cannot answer CMD9
     * is not trusted: init fails (-8) rather than reporting a 0-sector card.
     * 从 16 字节的 CSD 寄存器得到卡容量。无法应答 CMD9 的卡不被信任：
     * 初始化失败（-8），而不是报告一张 0 扇区的卡。 */
    uint8_t csd[16];
    s_sectors = 0;
    if (send_cmd(CMD9, 0) != 0 || !rx_block(csd, 16)) { deselect(); return -8; }
    {
        if ((csd[0] >> 6) == 1u) {                              /* CSD v2 */
            /* C_SIZE = bits 69:48; capacity = (C_SIZE + 1) * 512 KiB = * 1024 sectors
             * C_SIZE = 位 69:48；容量 = (C_SIZE + 1) * 512 KiB = 乘以 1024 个扇区 */
            uint32_t c_size = ((uint32_t)(csd[7] & 0x3Fu) << 16) | ((uint32_t)csd[8] << 8) | csd[9];
            s_sectors = (c_size + 1u) << 10;
        } else {                                                /* CSD v1 */
            /* blocks = (C_SIZE + 1) * 2^(C_SIZE_MULT + 2), block = 2^READ_BL_LEN bytes;
             * the "- 9" converts to 512-byte sectors.
             * 块数 = (C_SIZE + 1) * 2^(C_SIZE_MULT + 2)，块大小 = 2^READ_BL_LEN 字节；
             * 其中 "- 9" 用于换算成 512 字节扇区。 */
            uint32_t read_bl = csd[5] & 0x0Fu;
            uint32_t c_size = ((uint32_t)(csd[6] & 3u) << 10) | ((uint32_t)csd[7] << 2) | (csd[8] >> 6);
            uint32_t mult = ((csd[9] & 3u) << 1) | (csd[10] >> 7);
            s_sectors = (c_size + 1u) << (mult + 2u + read_bl - 9u);
        }
    }
    deselect();
    spi_speed(1);
    s_ready = 1;
    return 0;
}

/* Read `count` 512-byte sectors starting at LBA `sector`. 0 ok, -1 not ready,
 * -2 card error/timeout. Multi-sector reads use CMD18 + CMD12 (faster).
 * 从 LBA `sector` 开始读取 `count` 个 512 字节扇区。0 成功，-1 未就绪，-2 卡错误/超时。
 * 多扇区读使用 CMD18 + CMD12（更快）。 */
int sd_read(uint8_t *buf, uint32_t sector, uint32_t count)
{
    if (!s_ready || !count) return -1;
    if (!s_block_addr) sector *= 512u;         /* SDSC: argument is a byte address / SDSC：参数是字节地址 */
    int ok;
    if (count == 1u) {
        ok = send_cmd(CMD17, sector) == 0 && rx_block(buf, 512);
    } else {
        ok = send_cmd(CMD18, sector) == 0;
        while (ok && count--) { ok = rx_block(buf, 512); buf += 512; }
        send_cmd(CMD12, 0);
    }
    deselect();
    if (!ok) s_ready = 0;                      /* force a re-init on the next FatFs access / 强制在下次 FatFs 访问时重新初始化 */
    return ok ? 0 : -2;
}

/* Write `count` sectors. Returns once the last block is accepted; the card may
 * still be programming (busy) -- sd_sync() or the next command waits for it.
 * Multi-sector writes use CMD25, data token 0xFC per block, stop token 0xFD.
 * 写入 `count` 个扇区。最后一个块被接受后即返回；卡可能仍在编程（忙）——
 * sd_sync() 或下一条命令会等待它。多扇区写使用 CMD25，每块数据令牌 0xFC，停止令牌 0xFD。 */
int sd_write(const uint8_t *buf, uint32_t sector, uint32_t count)
{
    if (!s_ready || !count) return -1;
    if (!s_block_addr) sector *= 512u;
    int ok;
    if (count == 1u) {
        ok = send_cmd(CMD24, sector) == 0 && tx_block(buf, 0xFE);
    } else {
        ok = send_cmd(CMD25, sector) == 0;
        while (ok && count--) { ok = tx_block(buf, 0xFC); buf += 512; }
        if (!tx_block(0, 0xFD)) ok = 0;
    }
    deselect();
    if (!ok) s_ready = 0;                      /* force a re-init on the next FatFs access / 强制在下次 FatFs 访问时重新初始化 */
    return ok ? 0 : -2;
}

/* Wait (max 500 ms) until the card has finished any pending write.
 * 等待（最多 500 ms）直到卡完成所有未完成的写入。 */
int sd_sync(void)
{
    int ok = select_card();
    deselect();
    return ok ? 0 : -1;
}
