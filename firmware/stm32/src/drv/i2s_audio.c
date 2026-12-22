/* i2s_audio.c -- see i2s_audio.h
 * i2s_audio.c —— 见 i2s_audio.h
 *
 * Two full-duplex I2S ports, both STM32 = master, both fed by circular DMA:
 *   CODEC: SPI2/I2S2 TX  PB12 WS, PB13 CK, PB15 SD, PC6 MCK (AF5)
 *          I2S2ext  RX  PB14 SD (AF6)                       <-> WM8960
 *   BT:    SPI3/I2S3 TX  PA15 WS, PC10 CK, PC12 SD (AF6)
 *          I2S3ext  RX  PC11 SD (AF5)                       <-> FSC-BT1036C
 * The "ext" block is a second I2S unit that shares the master's CK/WS: it
 * only adds a data line, so it is configured as a slave receiver.
 * 两个全双工 I2S 端口，STM32 均为主机（master），均由循环 DMA 供数（引脚见上表）。
 * "ext" 块是第二个 I2S 单元，与主机共用 CK/WS：它只多出一根数据线，因此配置为
 * 从机接收器。
 *
 * DMA1 streams / channels / IRQs (RM0090 DMA1 request map):
 *   SPI2_TX     Stream4 Ch0  DMA1_Stream4_IRQn  prio 1
 *   I2S2ext_RX  Stream3 Ch3  DMA1_Stream3_IRQn  prio 2
 *   SPI3_TX     Stream7 Ch0  DMA1_Stream7_IRQn  prio 1
 *   I2S3ext_RX  Stream2 Ch2  DMA1_Stream2_IRQn  prio 2
 * DMA1 的 stream / 通道 / 中断号（依据 RM0090 DMA1 request map），见上表。
 *
 * Buffering ("ping-pong" in one circular buffer): each DMA buffer holds two
 * halves of I2S_HALF_FRAMES stereo frames. The half-transfer interrupt fires
 * when the DMA moves into the 2nd half, so the CPU refills / consumes the 1st
 * half; transfer-complete does the same for the 2nd half. The callbacks
 * i2s_tx_fill() / i2s_rx_data() therefore run in INTERRUPT context and have
 * one half-buffer time (5 ms at 48 kHz) to finish.
 * 缓冲方式（在一个循环缓冲区内实现"乒乓"）：每个 DMA 缓冲区分为两半，每半有
 * I2S_HALF_FRAMES 个立体声帧。DMA 进入后半部分时触发半传输中断，CPU 随即填充 /
 * 消费前半部分；传输完成中断对后半部分做同样的事。因此回调 i2s_tx_fill() /
 * i2s_rx_data() 运行在"中断"上下文中，必须在半个缓冲区的时间内（48 kHz 时为 5 ms）
 * 完成。
 *
 * Clock: PLLI2S (sys/clock.c) is shared by both ports, and both use the same
 * I2SDIV/ODD, so they always run at exactly the same sample rate.
 * 时钟：两个端口共用 PLLI2S（sys/clock.c），且使用相同的 I2SDIV/ODD，因此二者
 * 始终以完全相同的采样率运行。
 *
 * HINT: no sound at all -> scope PB13 (BCLK = 32 * fs = 1.536 MHz at 48 kHz)
 * and PC6 (MCLK = 256 * fs = 12.288 MHz). Clocks OK but silence -> the codec
 * (wm8960.c) or the callbacks. Clicks/crackle -> a callback is too slow or a
 * higher-priority ISR blocks it; toggle a GPIO around i2s_tx_fill() and scope.
 * 提示：完全没有声音 -> 用示波器看 PB13（BCLK = 32 * fs，48 kHz 时为 1.536 MHz）
 * 和 PC6（MCLK = 256 * fs = 12.288 MHz）。时钟正常但无声 -> 检查 codec（wm8960.c）
 * 或回调。有咔嗒声/噼啪声 -> 回调太慢，或被更高优先级的中断阻塞；在 i2s_tx_fill()
 * 前后翻转一个 GPIO 并用示波器观察。
 * HINT: the buffers must stay in normal SRAM. If someone moves them into CCM
 * (0x10000000, AB_CCM) the DMA raises a transfer error and the stream stops.
 * 提示：缓冲区必须放在普通 SRAM 中。如果有人把它们移到 CCM（0x10000000，AB_CCM），
 * DMA 会产生传输错误，数据流随之停止。
 */
#include "i2s_audio.h"
#include "board.h"
#include "gpio.h"
#include "clock.h"
#include <string.h>

#define BUF_SAMPLES (I2S_HALF_FRAMES * 2u * 2u)       /* two halves, stereo / 两半，立体声 */

/* DMA buffers MUST be in normal SRAM (DMA cannot reach CCM).
 * DMA 缓冲区"必须"位于普通 SRAM（DMA 无法访问 CCM）。 */
/* Layout: L,R,L,R... int16 interleaved; [0 .. BUF_SAMPLES/2) = 1st half.
 * 布局：L,R,L,R... int16 交织；[0 .. BUF_SAMPLES/2) = 前半部分。 */
static int16_t s_tx[I2S_PORT_COUNT][BUF_SAMPLES] __attribute__((aligned(4)));
static int16_t s_rx[I2S_PORT_COUNT][BUF_SAMPLES] __attribute__((aligned(4)));
static uint32_t s_rate;

/* Everything that differs between the two ports.
 * 两个端口之间所有不同的部分。 */
typedef struct {
    SPI_TypeDef *spi, *ext;                 /* master TX block, slave RX ext block / 主机 TX 块，从机 RX ext 块 */
    DMA_Stream_TypeDef *tx_dma, *rx_dma;
    uint32_t tx_ch, rx_ch;                  /* DMA channel (CHSEL) of each request / 各请求对应的 DMA 通道（CHSEL） */
    IRQn_Type tx_irq, rx_irq;
} port_hw_t;

static const port_hw_t k_hw[I2S_PORT_COUNT] = {
    { SPI2, I2S2ext, DMA1_Stream4, DMA1_Stream3, 0u, 3u, DMA1_Stream4_IRQn, DMA1_Stream3_IRQn },
    { SPI3, I2S3ext, DMA1_Stream7, DMA1_Stream2, 0u, 2u, DMA1_Stream7_IRQn, DMA1_Stream2_IRQn },
};

/* Default callbacks (silence out, discard in), overridden by audio_engine.c.
 * If the speaker plays silence and the engine seems idle, check that the
 * engine's strong definitions are actually linked.
 * 默认回调（输出静音，丢弃输入），会被 audio_engine.c 覆盖。如果扬声器只放出
 * 静音且引擎看似空闲，请检查引擎的强定义是否真的被链接进来。 */
__attribute__((weak)) void i2s_tx_fill(i2s_port_t port, int16_t *dst, uint32_t frames)
{
    (void)port;
    memset(dst, 0, frames * 4u);                      /* 4 bytes per stereo 16-bit frame / 每个 16 位立体声帧 4 字节 */
}
__attribute__((weak)) void i2s_rx_data(i2s_port_t port, const int16_t *src, uint32_t frames)
{
    (void)port; (void)src; (void)frames;
}

/* Alternate functions per board.h. Note the ext data pins use a different AF
 * number than their master (I2S2ext_SD = AF6, I2S3ext_SD = AF5) -- easy to get
 * wrong when porting.
 * 复用功能依据 board.h。注意 ext 数据引脚的 AF 编号与其主机不同
 * （I2S2ext_SD = AF6，I2S3ext_SD = AF5）——移植时很容易弄错。 */
static void pins_init(void)
{
    gpio_af(PIN_I2S2_WS, 5, GPIO_SPEED_HIGH);
    gpio_af(PIN_I2S2_CK, 5, GPIO_SPEED_HIGH);
    gpio_af(PIN_I2S2_SD, 5, GPIO_SPEED_HIGH);
    gpio_af(PIN_I2S2EXT_SD, 6, 0);
    gpio_af(PIN_I2S2_MCK, 5, GPIO_SPEED_HIGH);
    gpio_af(PIN_I2S3_WS, 6, GPIO_SPEED_HIGH);
    gpio_af(PIN_I2S3_CK, 6, GPIO_SPEED_HIGH);
    gpio_af(PIN_I2S3_SD, 6, GPIO_SPEED_HIGH);
    gpio_af(PIN_I2S3EXT_SD, 5, GPIO_PULLDOWN);        /* idle low while the module is in reset / 模块复位期间保持低电平空闲 */
}

/* Program one DMA stream (left disabled; port_start() enables it):
 * circular, 16-bit <-> 16-bit, memory increments, HT + TC interrupts on.
 * 配置一个 DMA stream（保持禁用；由 port_start() 使能）：
 * 循环模式，16 位 <-> 16 位，内存地址递增，开启 HT + TC 中断。 */
static void dma_setup(DMA_Stream_TypeDef *s, uint32_t ch, volatile void *periph, int16_t *mem, int to_periph)
{
    s->CR &= ~DMA_SxCR_EN;
    while (s->CR & DMA_SxCR_EN) { }                   /* EN reads 1 until the stream really stops / stream 真正停止前 EN 读出为 1 */
    s->PAR  = (uint32_t)periph;                       /* SPIx->DR */
    s->M0AR = (uint32_t)mem;
    s->NDTR = BUF_SAMPLES;                            /* 16-bit items / 16 位数据项 */
    s->FCR  = 0;                                      /* direct mode / 直接模式 */
    /* CHSEL = request channel, PL = 10 (high priority), MSIZE = PSIZE = 01 (half-word),
     * MINC, CIRC (wraps forever), HTIE + TCIE, DIR = 01 mem->periph or 00 periph->mem.
     * TEIE: a transfer error disables the stream (audio stops for good), so it is
     * reported at once; it can fire only once per start. DMEIE stays off: a
     * direct-mode error does not stop the stream and could repeat at the sample
     * rate; DMEIF is still counted whenever HT/TC fires.
     * CHSEL = 请求通道，PL = 10（高优先级），MSIZE = PSIZE = 01（半字），
     * MINC，CIRC（无限循环），HTIE + TCIE，DIR = 01 内存->外设 或 00 外设->内存。
     * TEIE：传输错误会禁用 stream（音频彻底停止），因此要立即报告；每次启动最多
     * 触发一次。DMEIE 保持关闭：直接模式错误不会停止 stream，且可能以采样率的频率
     * 反复出现；不过每当 HT/TC 触发时仍会统计 DMEIF。 */
    s->CR   = (ch << DMA_SxCR_CHSEL_Pos) | DMA_SxCR_PL_1 | DMA_SxCR_MSIZE_0 | DMA_SxCR_PSIZE_0 |
              DMA_SxCR_MINC | DMA_SxCR_CIRC | DMA_SxCR_HTIE | DMA_SxCR_TCIE | DMA_SxCR_TEIE |
              (to_periph ? DMA_SxCR_DIR_0 : 0u);
}

/* Configure and start one full-duplex port. div/odd come from the PLLI2S
 * table in sys/clock.c: fs = PLLI2S_R_clk / (256 * (2*div + odd)) with MCKOE=1.
 * Example 48 kHz: 1 MHz * 258 / 3 = 86 MHz; 86 MHz / (256 * 7) = 47.991 kHz.
 * 配置并启动一个全双工端口。div/odd 来自 sys/clock.c 中的 PLLI2S 表：
 * MCKOE=1 时 fs = PLLI2S_R_clk / (256 * (2*div + odd))。
 * 例如 48 kHz：1 MHz * 258 / 3 = 86 MHz；86 MHz / (256 * 7) = 47.991 kHz。 */
static void port_start(i2s_port_t p, uint32_t div, uint32_t odd)
{
    const port_hw_t *h = &k_hw[p];
    h->spi->I2SCFGR = 0;                              /* off while configuring / 配置期间关闭 */
    h->ext->I2SCFGR = 0;

    memset(s_tx[p], 0, sizeof s_tx[p]);               /* start with silence / 以静音开始 */
    dma_setup(h->tx_dma, h->tx_ch, &h->spi->DR, s_tx[p], 1);
    dma_setup(h->rx_dma, h->rx_ch, &h->ext->DR, s_rx[p], 0);

    /* master TX (I2SCFG=10), Philips, 16-bit data, 16-bit channel
     * 主机发送（I2SCFG=10），Philips 格式，16 位数据，16 位声道 */
    /* I2SPR: I2SDIV = bits 7:0, ODD = bit 8, MCKOE = bit 9 (MCK output on).
     * MCKOE is also set on I2S3, which has no MCK pin routed: it only selects
     * the same fs formula as I2S2 so one div/odd pair fits both ports.
     * I2SPR：I2SDIV = bits 7:0，ODD = bit 8，MCKOE = bit 9（开启 MCK 输出）。
     * I2S3 上也设置了 MCKOE，尽管它没有引出 MCK 引脚：这只是为了选用与 I2S2 相同的
     * fs 公式，使同一组 div/odd 适用于两个端口。 */
    h->spi->I2SPR   = div | (odd << 8) | SPI_I2SPR_MCKOE;
    /* I2SMOD = I2S mode (not SPI); I2SSTD = 00 Philips, DATLEN = 00 16-bit,
     * CHLEN = 0 16-bit slot -> 32 BCLK per stereo frame.
     * I2SMOD = I2S 模式（而非 SPI）；I2SSTD = 00 Philips，DATLEN = 00 16 位，
     * CHLEN = 0 16 位时隙 -> 每个立体声帧 32 个 BCLK。 */
    h->spi->I2SCFGR = SPI_I2SCFGR_I2SMOD | SPI_I2SCFGR_I2SCFG_1;
    /* slave RX (I2SCFG=01), same format; clocks come from the master internally
     * 从机接收（I2SCFG=01），格式相同；时钟在芯片内部来自主机 */
    h->ext->I2SPR   = 2;                              /* reset value; unused in slave / 复位值；从机模式下不使用 */
    h->ext->I2SCFGR = SPI_I2SCFGR_I2SMOD | SPI_I2SCFGR_I2SCFG_0;

    h->spi->CR2 = SPI_CR2_TXDMAEN;                    /* TXE -> DMA request / TXE -> DMA 请求 */
    h->ext->CR2 = SPI_CR2_RXDMAEN;                    /* RXNE -> DMA request / RXNE -> DMA 请求 */

    /* TX gets the higher priority: a late TX refill is audible, a late RX
     * only delays the recording a little (the DMA keeps running).
     * TX 优先级更高：TX 补充数据迟了会听得出来，RX 迟了只会让录音稍有延迟
     * （DMA 会继续运行）。 */
    NVIC_SetPriority(h->tx_irq, 1);
    NVIC_SetPriority(h->rx_irq, 2);
    NVIC_EnableIRQ(h->tx_irq);
    NVIC_EnableIRQ(h->rx_irq);
    h->tx_dma->CR |= DMA_SxCR_EN;
    h->rx_dma->CR |= DMA_SxCR_EN;
    h->ext->I2SCFGR |= SPI_I2SCFGR_I2SE;              /* slave first (RM0090 28.4.4) / 先使能从机（RM0090 28.4.4） */
    h->spi->I2SCFGR |= SPI_I2SCFGR_I2SE;              /* master starts the clocks: audio runs now / 主机启动时钟：音频开始运行 */
}

/* (Re)start both ports at `rate`. Stops them first, reprograms PLLI2S
 * (busy-waits for PLL lock, well under a millisecond), then starts CODEC and
 * BT. Returns -1 if clock.c has no table entry for the rate. Main loop only.
 * 以 `rate` 采样率（重新）启动两个端口。先停止它们，重新配置 PLLI2S（忙等待 PLL
 * 锁定，远少于 1 毫秒），然后启动 CODEC 和 BT 端口。如果 clock.c 的表中没有该
 * 采样率则返回 -1。仅限主循环调用。 */
int i2s_audio_start(uint32_t rate)
{
    uint32_t div, odd;
    i2s_audio_stop();
    if (clock_set_audio_rate(rate, &div, &odd)) return -1;

    RCC->AHB1ENR |= RCC_AHB1ENR_DMA1EN;
    RCC->APB1ENR |= RCC_APB1ENR_SPI2EN | RCC_APB1ENR_SPI3EN;
    pins_init();
    port_start(I2S_PORT_CODEC, div, odd);
    port_start(I2S_PORT_BT, div, odd);
    s_rate = rate;
    return 0;
}

/* Disable I2S, DMA and IRQs of both ports. Abrupt: the bus stops mid-frame,
 * so mute the codec first if a click matters.
 * 禁用两个端口的 I2S、DMA 和中断。这是突然停止：总线会在帧中间停下，因此如果
 * 在意咔嗒声，请先把 codec 静音。 */
void i2s_audio_stop(void)
{
    for (int p = 0; p < I2S_PORT_COUNT; p++) {
        const port_hw_t *h = &k_hw[p];
        h->spi->I2SCFGR &= ~SPI_I2SCFGR_I2SE;
        h->ext->I2SCFGR &= ~SPI_I2SCFGR_I2SE;
        h->tx_dma->CR &= ~DMA_SxCR_EN;
        h->rx_dma->CR &= ~DMA_SxCR_EN;
        NVIC_DisableIRQ(h->tx_irq);
        NVIC_DisableIRQ(h->rx_irq);
    }
    s_rate = 0;
}

uint32_t i2s_audio_rate(void) { return s_rate; }

/* DMA error counter (TEIF/DMEIF events). The name is historical: this is NOT
 * an audio underrun count -- FIFO underruns are engine_underruns() in
 * audio/audio_engine.c, which is what the `status` command prints.
 * DMA 错误计数器（TEIF/DMEIF 事件）。这个名字是历史遗留：它"不是"音频欠载
 * （underrun）计数——FIFO 欠载由 audio/audio_engine.c 中的 engine_underruns()
 * 统计，`status` 命令打印的也是它。 */
static uint32_t s_underruns;
uint32_t i2s_audio_underruns(void) { return s_underruns; }

/* DMA flag registers: streams 0..3 in LISR/LIFCR, 4..7 in HISR/HIFCR, with
 * per-stream bit offsets 0, 6, 16, 22.
 * DMA 标志寄存器：stream 0..3 在 LISR/LIFCR 中，4..7 在 HISR/HIFCR 中，
 * 各 stream 的位偏移为 0、6、16、22。 */
/* Within each 6-bit group: bit0 FEIF, bit2 DMEIF, bit3 TEIF, bit4 HTIF, bit5 TCIF.
 * 每个 6 位组内：bit0 FEIF，bit2 DMEIF，bit3 TEIF，bit4 HTIF，bit5 TCIF。 */
static const uint8_t k_flag_shift[4] = { 0, 6, 16, 22 };

/* Common DMA ISR body: read + clear this stream's flags, then hand the half
 * that the DMA has just left to the audio engine. If the ISR was late and
 * both HT and TC are pending, both halves are processed (in order).
 * 公共的 DMA 中断处理主体：读取并清除本 stream 的标志，然后把 DMA 刚离开的那一半
 * 交给音频引擎。如果中断处理来迟、HT 和 TC 同时挂起，则（按顺序）处理两半。 */
static void dma_irq(uint32_t stream, int is_tx, i2s_port_t p)
{
    volatile uint32_t *isr = stream < 4u ? &DMA1->LISR : &DMA1->HISR;
    volatile uint32_t *ifcr = stream < 4u ? &DMA1->LIFCR : &DMA1->HIFCR;
    uint32_t sh = k_flag_shift[stream & 3u];
    uint32_t flags = (*isr >> sh) & 0x3Du;            /* 0x3D = TCIF|HTIF|TEIF|DMEIF|FEIF */
    *ifcr = flags << sh;                              /* write-1-to-clear / 写 1 清除 */

    int16_t *base = is_tx ? s_tx[p] : s_rx[p];
    if (flags & 0x10u) {                              /* HTIF: first half done / HTIF：前半部分完成 */
        if (is_tx) i2s_tx_fill(p, base, I2S_HALF_FRAMES);
        else       i2s_rx_data(p, base, I2S_HALF_FRAMES);
    }
    if (flags & 0x20u) {                              /* TCIF: second half done / TCIF：后半部分完成 */
        if (is_tx) i2s_tx_fill(p, base + I2S_HALF_FRAMES * 2u, I2S_HALF_FRAMES);
        else       i2s_rx_data(p, base + I2S_HALF_FRAMES * 2u, I2S_HALF_FRAMES);
    }
    if (flags & 0x0Cu) s_underruns++;                 /* TEIF / DMEIF */
}

/* Vector table entries: names must match the device startup file exactly,
 * a typo silently leaves the default handler (infinite loop) in place.
 * 向量表入口：名字必须与器件启动文件中的完全一致，拼错的话会悄无声息地保留默认
 * 处理函数（死循环）。 */
void DMA1_Stream4_IRQHandler(void) { dma_irq(4, 1, I2S_PORT_CODEC); }
void DMA1_Stream3_IRQHandler(void) { dma_irq(3, 0, I2S_PORT_CODEC); }
void DMA1_Stream7_IRQHandler(void) { dma_irq(7, 1, I2S_PORT_BT); }
void DMA1_Stream2_IRQHandler(void) { dma_irq(2, 0, I2S_PORT_BT); }
