/* i2s_audio.c -- see i2s_audio.h
 *
 * Two full-duplex I2S ports, both STM32 = master, both fed by circular DMA:
 *   CODEC: SPI2/I2S2 TX  PB12 WS, PB13 CK, PB15 SD, PC6 MCK (AF5)
 *          I2S2ext  RX  PB14 SD (AF6)                       <-> WM8960
 *   BT:    SPI3/I2S3 TX  PA15 WS, PC10 CK, PC12 SD (AF6)
 *          I2S3ext  RX  PC11 SD (AF5)                       <-> FSC-BT1036C
 * The "ext" block is a second I2S unit that shares the master's CK/WS: it
 * only adds a data line, so it is configured as a slave receiver.
 *
 * DMA1 streams / channels / IRQs (RM0090 DMA1 request map):
 *   SPI2_TX     Stream4 Ch0  DMA1_Stream4_IRQn  prio 1
 *   I2S2ext_RX  Stream3 Ch3  DMA1_Stream3_IRQn  prio 2
 *   SPI3_TX     Stream7 Ch0  DMA1_Stream7_IRQn  prio 1
 *   I2S3ext_RX  Stream2 Ch2  DMA1_Stream2_IRQn  prio 2
 *
 * Buffering ("ping-pong" in one circular buffer): each DMA buffer holds two
 * halves of I2S_HALF_FRAMES stereo frames. The half-transfer interrupt fires
 * when the DMA moves into the 2nd half, so the CPU refills / consumes the 1st
 * half; transfer-complete does the same for the 2nd half. The callbacks
 * i2s_tx_fill() / i2s_rx_data() therefore run in INTERRUPT context and have
 * one half-buffer time (5 ms at 48 kHz) to finish.
 *
 * Clock: PLLI2S (sys/clock.c) is shared by both ports, and both use the same
 * I2SDIV/ODD, so they always run at exactly the same sample rate.
 *
 * HINT: no sound at all -> scope PB13 (BCLK = 32 * fs = 1.536 MHz at 48 kHz)
 * and PC6 (MCLK = 256 * fs = 12.288 MHz). Clocks OK but silence -> the codec
 * (wm8960.c) or the callbacks. Clicks/crackle -> a callback is too slow or a
 * higher-priority ISR blocks it; toggle a GPIO around i2s_tx_fill() and scope.
 * HINT: the buffers must stay in normal SRAM. If someone moves them into CCM
 * (0x10000000, AB_CCM) the DMA raises a transfer error and the stream stops.
 */
#include "i2s_audio.h"
#include "board.h"
#include "gpio.h"
#include "clock.h"
#include <string.h>

#define BUF_SAMPLES (I2S_HALF_FRAMES * 2u * 2u)       /* two halves, stereo */

/* DMA buffers MUST be in normal SRAM (DMA cannot reach CCM). */
/* Layout: L,R,L,R... int16 interleaved; [0 .. BUF_SAMPLES/2) = 1st half. */
static int16_t s_tx[I2S_PORT_COUNT][BUF_SAMPLES] __attribute__((aligned(4)));
static int16_t s_rx[I2S_PORT_COUNT][BUF_SAMPLES] __attribute__((aligned(4)));
static uint32_t s_rate;

/* Everything that differs between the two ports. */
typedef struct {
    SPI_TypeDef *spi, *ext;                 /* master TX block, slave RX ext block */
    DMA_Stream_TypeDef *tx_dma, *rx_dma;
    uint32_t tx_ch, rx_ch;                  /* DMA channel (CHSEL) of each request */
    IRQn_Type tx_irq, rx_irq;
} port_hw_t;

static const port_hw_t k_hw[I2S_PORT_COUNT] = {
    { SPI2, I2S2ext, DMA1_Stream4, DMA1_Stream3, 0u, 3u, DMA1_Stream4_IRQn, DMA1_Stream3_IRQn },
    { SPI3, I2S3ext, DMA1_Stream7, DMA1_Stream2, 0u, 2u, DMA1_Stream7_IRQn, DMA1_Stream2_IRQn },
};

/* Default callbacks (silence out, discard in), overridden by audio_engine.c.
 * If the speaker plays silence and the engine seems idle, check that the
 * engine's strong definitions are actually linked. */
__attribute__((weak)) void i2s_tx_fill(i2s_port_t port, int16_t *dst, uint32_t frames)
{
    (void)port;
    memset(dst, 0, frames * 4u);                      /* 4 bytes per stereo 16-bit frame */
}
__attribute__((weak)) void i2s_rx_data(i2s_port_t port, const int16_t *src, uint32_t frames)
{
    (void)port; (void)src; (void)frames;
}

/* Alternate functions per board.h. Note the ext data pins use a different AF
 * number than their master (I2S2ext_SD = AF6, I2S3ext_SD = AF5) -- easy to get
 * wrong when porting. */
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
    gpio_af(PIN_I2S3EXT_SD, 5, GPIO_PULLDOWN);        /* idle low while the module is in reset */
}

/* Program one DMA stream (left disabled; port_start() enables it):
 * circular, 16-bit <-> 16-bit, memory increments, HT + TC interrupts on. */
static void dma_setup(DMA_Stream_TypeDef *s, uint32_t ch, volatile void *periph, int16_t *mem, int to_periph)
{
    s->CR &= ~DMA_SxCR_EN;
    while (s->CR & DMA_SxCR_EN) { }                   /* EN reads 1 until the stream really stops */
    s->PAR  = (uint32_t)periph;                       /* SPIx->DR */
    s->M0AR = (uint32_t)mem;
    s->NDTR = BUF_SAMPLES;                            /* 16-bit items */
    s->FCR  = 0;                                      /* direct mode */
    /* CHSEL = request channel, PL = 10 (high priority), MSIZE = PSIZE = 01 (half-word),
     * MINC, CIRC (wraps forever), HTIE + TCIE, DIR = 01 mem->periph or 00 periph->mem.
     * TEIE: a transfer error disables the stream (audio stops for good), so it is
     * reported at once; it can fire only once per start. DMEIE stays off: a
     * direct-mode error does not stop the stream and could repeat at the sample
     * rate; DMEIF is still counted whenever HT/TC fires. */
    s->CR   = (ch << DMA_SxCR_CHSEL_Pos) | DMA_SxCR_PL_1 | DMA_SxCR_MSIZE_0 | DMA_SxCR_PSIZE_0 |
              DMA_SxCR_MINC | DMA_SxCR_CIRC | DMA_SxCR_HTIE | DMA_SxCR_TCIE | DMA_SxCR_TEIE |
              (to_periph ? DMA_SxCR_DIR_0 : 0u);
}

/* Configure and start one full-duplex port. div/odd come from the PLLI2S
 * table in sys/clock.c: fs = PLLI2S_R_clk / (256 * (2*div + odd)) with MCKOE=1.
 * Example 48 kHz: 1 MHz * 258 / 3 = 86 MHz; 86 MHz / (256 * 7) = 47.991 kHz. */
static void port_start(i2s_port_t p, uint32_t div, uint32_t odd)
{
    const port_hw_t *h = &k_hw[p];
    h->spi->I2SCFGR = 0;                              /* off while configuring */
    h->ext->I2SCFGR = 0;

    memset(s_tx[p], 0, sizeof s_tx[p]);               /* start with silence */
    dma_setup(h->tx_dma, h->tx_ch, &h->spi->DR, s_tx[p], 1);
    dma_setup(h->rx_dma, h->rx_ch, &h->ext->DR, s_rx[p], 0);

    /* master TX (I2SCFG=10), Philips, 16-bit data, 16-bit channel */
    /* I2SPR: I2SDIV = bits 7:0, ODD = bit 8, MCKOE = bit 9 (MCK output on).
     * MCKOE is also set on I2S3, which has no MCK pin routed: it only selects
     * the same fs formula as I2S2 so one div/odd pair fits both ports. */
    h->spi->I2SPR   = div | (odd << 8) | SPI_I2SPR_MCKOE;
    /* I2SMOD = I2S mode (not SPI); I2SSTD = 00 Philips, DATLEN = 00 16-bit,
     * CHLEN = 0 16-bit slot -> 32 BCLK per stereo frame. */
    h->spi->I2SCFGR = SPI_I2SCFGR_I2SMOD | SPI_I2SCFGR_I2SCFG_1;
    /* slave RX (I2SCFG=01), same format; clocks come from the master internally */
    h->ext->I2SPR   = 2;                              /* reset value; unused in slave */
    h->ext->I2SCFGR = SPI_I2SCFGR_I2SMOD | SPI_I2SCFGR_I2SCFG_0;

    h->spi->CR2 = SPI_CR2_TXDMAEN;                    /* TXE -> DMA request */
    h->ext->CR2 = SPI_CR2_RXDMAEN;                    /* RXNE -> DMA request */

    /* TX gets the higher priority: a late TX refill is audible, a late RX
     * only delays the recording a little (the DMA keeps running). */
    NVIC_SetPriority(h->tx_irq, 1);
    NVIC_SetPriority(h->rx_irq, 2);
    NVIC_EnableIRQ(h->tx_irq);
    NVIC_EnableIRQ(h->rx_irq);
    h->tx_dma->CR |= DMA_SxCR_EN;
    h->rx_dma->CR |= DMA_SxCR_EN;
    h->ext->I2SCFGR |= SPI_I2SCFGR_I2SE;              /* slave first (RM0090 28.4.4) */
    h->spi->I2SCFGR |= SPI_I2SCFGR_I2SE;              /* master starts the clocks: audio runs now */
}

/* (Re)start both ports at `rate`. Stops them first, reprograms PLLI2S
 * (busy-waits for PLL lock, well under a millisecond), then starts CODEC and
 * BT. Returns -1 if clock.c has no table entry for the rate. Main loop only. */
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
 * so mute the codec first if a click matters. */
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
 * audio/audio_engine.c, which is what the `status` command prints. */
static uint32_t s_underruns;
uint32_t i2s_audio_underruns(void) { return s_underruns; }

/* DMA flag registers: streams 0..3 in LISR/LIFCR, 4..7 in HISR/HIFCR, with
 * per-stream bit offsets 0, 6, 16, 22. */
/* Within each 6-bit group: bit0 FEIF, bit2 DMEIF, bit3 TEIF, bit4 HTIF, bit5 TCIF. */
static const uint8_t k_flag_shift[4] = { 0, 6, 16, 22 };

/* Common DMA ISR body: read + clear this stream's flags, then hand the half
 * that the DMA has just left to the audio engine. If the ISR was late and
 * both HT and TC are pending, both halves are processed (in order). */
static void dma_irq(uint32_t stream, int is_tx, i2s_port_t p)
{
    volatile uint32_t *isr = stream < 4u ? &DMA1->LISR : &DMA1->HISR;
    volatile uint32_t *ifcr = stream < 4u ? &DMA1->LIFCR : &DMA1->HIFCR;
    uint32_t sh = k_flag_shift[stream & 3u];
    uint32_t flags = (*isr >> sh) & 0x3Du;            /* 0x3D = TCIF|HTIF|TEIF|DMEIF|FEIF */
    *ifcr = flags << sh;                              /* write-1-to-clear */

    int16_t *base = is_tx ? s_tx[p] : s_rx[p];
    if (flags & 0x10u) {                              /* HTIF: first half done */
        if (is_tx) i2s_tx_fill(p, base, I2S_HALF_FRAMES);
        else       i2s_rx_data(p, base, I2S_HALF_FRAMES);
    }
    if (flags & 0x20u) {                              /* TCIF: second half done */
        if (is_tx) i2s_tx_fill(p, base + I2S_HALF_FRAMES * 2u, I2S_HALF_FRAMES);
        else       i2s_rx_data(p, base + I2S_HALF_FRAMES * 2u, I2S_HALF_FRAMES);
    }
    if (flags & 0x0Cu) s_underruns++;                 /* TEIF / DMEIF */
}

/* Vector table entries: names must match the device startup file exactly,
 * a typo silently leaves the default handler (infinite loop) in place. */
void DMA1_Stream4_IRQHandler(void) { dma_irq(4, 1, I2S_PORT_CODEC); }
void DMA1_Stream3_IRQHandler(void) { dma_irq(3, 0, I2S_PORT_CODEC); }
void DMA1_Stream7_IRQHandler(void) { dma_irq(7, 1, I2S_PORT_BT); }
void DMA1_Stream2_IRQHandler(void) { dma_irq(2, 0, I2S_PORT_BT); }
