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
 * Driven through the STM32Cube HAL: one I2S_HandleTypeDef per port in
 * full-duplex mode (Init.FullDuplexMode = ENABLE: HAL_I2S_Init also sets up the
 * ext block as slave RX, stm32f4xx_hal_i2s.c), two circular DMA_HandleTypeDef
 * linked as hdmatx / hdmarx, started with HAL_I2SEx_TransmitReceive_DMA
 * (stm32f4xx_hal_i2s_ex.c).
 * 通过 STM32Cube HAL 驱动：每个端口一个全双工模式的 I2S_HandleTypeDef
 * （Init.FullDuplexMode = ENABLE：HAL_I2S_Init 同时把 ext 块配置为从机接收，
 * 见 stm32f4xx_hal_i2s.c），两个循环模式的 DMA_HandleTypeDef 分别链接为
 * hdmatx / hdmarx，用 HAL_I2SEx_TransmitReceive_DMA（stm32f4xx_hal_i2s_ex.c）启动。
 *
 * DMA1 streams / channels / IRQs (RM0090 Table 42, DMA1 request mapping):
 *   SPI2_TX     Stream4 Ch0  DMA1_Stream4_IRQn  prio 2
 *   I2S2ext_RX  Stream3 Ch3  DMA1_Stream3_IRQn  prio 1
 *   SPI3_TX     Stream7 Ch0  DMA1_Stream7_IRQn  prio 2
 *   I2S3ext_RX  Stream2 Ch2  DMA1_Stream2_IRQn  prio 1
 * DMA1 的 stream / 通道 / 中断号（依据 RM0090 Table 42，DMA1 请求映射），见上表。
 * The priorities are swapped compared with the register version: in full
 * duplex the HAL reports half / full transfer only from the RX stream
 * (HAL_I2SEx_TransmitReceive_DMA sets hdmatx->XferHalfCpltCallback and
 * XferCpltCallback to NULL), so the TX refill now runs in the RX stream's
 * interrupt, and that one gets priority 1, the TX refill priority of before.
 * The TX stream IRQ only handles errors (and an empty TC per buffer turn).
 * 与寄存器版本相比，优先级对调了：全双工模式下 HAL 只从 RX stream 报告半传输 /
 * 传输完成（HAL_I2SEx_TransmitReceive_DMA 把 hdmatx->XferHalfCpltCallback 和
 * XferCpltCallback 设为 NULL），因此 TX 补充数据现在在 RX stream 的中断中进行，
 * 该中断取得优先级 1，即以前 TX 补充数据的优先级。TX stream 中断只处理错误
 * （以及每轮缓冲一次的空 TC）。
 *
 * Buffering ("ping-pong" in one circular buffer): each DMA buffer holds two
 * halves of I2S_HALF_FRAMES stereo frames. When the RX DMA has filled the
 * 1st half (half-transfer, TxRxHalfCpltCallback) the CPU consumes the 1st
 * RX half and refills the 1st TX half; transfer-complete (TxRxCpltCallback)
 * does the same for the 2nd halves. This works because TX and RX run on the
 * same bit clock and the TX DMA is always one or two samples AHEAD of the RX
 * DMA (TX loads a sample before it is shifted out, RX stores it after it was
 * shifted in): when RX finishes a half, TX has already left that half. The
 * refill window is one half-buffer minus about two sample slots (~10 us).
 * The callbacks i2s_tx_fill() / i2s_rx_data() therefore run in INTERRUPT
 * context and have one half-buffer time (5 ms at 48 kHz) to finish.
 * 缓冲方式（在一个循环缓冲区内实现"乒乓"）：每个 DMA 缓冲区分为两半，每半有
 * I2S_HALF_FRAMES 个立体声帧。RX DMA 填满前半部分时（半传输，
 * TxRxHalfCpltCallback），CPU 消费 RX 前半部分并补充 TX 前半部分；传输完成
 * （TxRxCpltCallback）对后半部分做同样的事。这样可行是因为 TX 与 RX 使用同一个
 * 位时钟，而且 TX DMA 总是比 RX DMA "超前"一到两个采样（TX 在移出之前装入采样，
 * RX 在移入之后才存储）：RX 完成某一半时，TX 早已离开那一半。补充窗口为半个
 * 缓冲区时间减去约两个采样时隙（约 10 us）。因此回调 i2s_tx_fill() /
 * i2s_rx_data() 运行在"中断"上下文中，必须在半个缓冲区的时间内（48 kHz 时为
 * 5 ms）完成。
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
#include "clock.h"
#include "testpoint.h"
#include <string.h>

#define BUF_SAMPLES (I2S_HALF_FRAMES * 2u * 2u)       /* two halves, stereo / 两半，立体声 */

/* DMA buffers MUST be in normal SRAM (DMA cannot reach CCM).
 * DMA 缓冲区"必须"位于普通 SRAM（DMA 无法访问 CCM）。 */
/* Layout: L,R,L,R... int16 interleaved; [0 .. BUF_SAMPLES/2) = 1st half.
 * 布局：L,R,L,R... int16 交织；[0 .. BUF_SAMPLES/2) = 前半部分。 */
static int16_t s_tx[I2S_PORT_COUNT][BUF_SAMPLES] __attribute__((aligned(4)));
static int16_t s_rx[I2S_PORT_COUNT][BUF_SAMPLES] __attribute__((aligned(4)));
static uint32_t s_rate;

/* HAL handles: one I2S handle per port (master + its ext block), one DMA
 * handle per direction. Index = i2s_port_t.
 * HAL 句柄：每个端口一个 I2S 句柄（主机 + 其 ext 块），每个方向一个 DMA 句柄。
 * 下标 = i2s_port_t。 */
static I2S_HandleTypeDef s_hi2s[I2S_PORT_COUNT];
static DMA_HandleTypeDef s_hdma_tx[I2S_PORT_COUNT];
static DMA_HandleTypeDef s_hdma_rx[I2S_PORT_COUNT];

/* Everything that differs between the two ports (constant, in flash).
 * 两个端口之间所有不同的部分（常量，位于 flash）。 */
typedef struct {
    SPI_TypeDef *spi;                       /* master TX block; the ext block is I2SxEXT(spi) / 主机 TX 块；ext 块为 I2SxEXT(spi) */
    DMA_Stream_TypeDef *tx_dma, *rx_dma;
    uint32_t tx_ch, rx_ch;                  /* DMA channel (CHSEL) of each request / 各请求对应的 DMA 通道（CHSEL） */
    IRQn_Type tx_irq, rx_irq;
} port_hw_t;

static const port_hw_t k_hw[I2S_PORT_COUNT] = {
    { SPI2, DMA1_Stream4, DMA1_Stream3, DMA_CHANNEL_0, DMA_CHANNEL_3, DMA1_Stream4_IRQn, DMA1_Stream3_IRQn },
    { SPI3, DMA1_Stream7, DMA1_Stream2, DMA_CHANNEL_0, DMA_CHANNEL_2, DMA1_Stream7_IRQn, DMA1_Stream2_IRQn },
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

/* One alternate-function pin, push-pull. GPIO port clocks are already on
 * (board_init()).
 * 配置一个复用功能引脚，推挽输出。GPIO 端口时钟已由 board_init() 打开。 */
static void pin_af(GPIO_TypeDef *port, uint16_t mask, uint32_t af, uint32_t pull, uint32_t speed)
{
    GPIO_InitTypeDef g = {0};
    g.Pin       = mask;
    g.Mode      = GPIO_MODE_AF_PP;
    g.Pull      = pull;
    g.Speed     = speed;
    g.Alternate = af;
    HAL_GPIO_Init(port, &g);
}

/* Alternate functions per board.h. Note the ext data pins use a different AF
 * number than their master (I2S2ext_SD = AF6, I2S3ext_SD = AF5) -- easy to get
 * wrong when porting. Speeds as before: VERY_HIGH (OSPEEDR = 3) for the
 * clocks and outputs, MEDIUM (1) for the ext data inputs.
 * 复用功能依据 board.h。注意 ext 数据引脚的 AF 编号与其主机不同
 * （I2S2ext_SD = AF6，I2S3ext_SD = AF5）——移植时很容易弄错。速度与以前相同：
 * 时钟和输出为 VERY_HIGH（OSPEEDR = 3），ext 数据输入为 MEDIUM（1）。 */
static void pins_init(void)
{
    pin_af(AB_GPIO_PORT(PIN_I2S2_WS),    AB_GPIO_MASK(PIN_I2S2_WS),    GPIO_AF5_SPI2,    GPIO_NOPULL, GPIO_SPEED_FREQ_VERY_HIGH);
    pin_af(AB_GPIO_PORT(PIN_I2S2_CK),    AB_GPIO_MASK(PIN_I2S2_CK),    GPIO_AF5_SPI2,    GPIO_NOPULL, GPIO_SPEED_FREQ_VERY_HIGH);
    pin_af(AB_GPIO_PORT(PIN_I2S2_SD),    AB_GPIO_MASK(PIN_I2S2_SD),    GPIO_AF5_SPI2,    GPIO_NOPULL, GPIO_SPEED_FREQ_VERY_HIGH);
    pin_af(AB_GPIO_PORT(PIN_I2S2EXT_SD), AB_GPIO_MASK(PIN_I2S2EXT_SD), GPIO_AF6_I2S2ext, GPIO_NOPULL, GPIO_SPEED_FREQ_MEDIUM);
    pin_af(AB_GPIO_PORT(PIN_I2S2_MCK),   AB_GPIO_MASK(PIN_I2S2_MCK),   GPIO_AF5_SPI2,    GPIO_NOPULL, GPIO_SPEED_FREQ_VERY_HIGH);
    pin_af(AB_GPIO_PORT(PIN_I2S3_WS),    AB_GPIO_MASK(PIN_I2S3_WS),    GPIO_AF6_SPI3,    GPIO_NOPULL, GPIO_SPEED_FREQ_VERY_HIGH);
    pin_af(AB_GPIO_PORT(PIN_I2S3_CK),    AB_GPIO_MASK(PIN_I2S3_CK),    GPIO_AF6_SPI3,    GPIO_NOPULL, GPIO_SPEED_FREQ_VERY_HIGH);
    pin_af(AB_GPIO_PORT(PIN_I2S3_SD),    AB_GPIO_MASK(PIN_I2S3_SD),    GPIO_AF6_SPI3,    GPIO_NOPULL, GPIO_SPEED_FREQ_VERY_HIGH);
    /* idle low while the module is in reset / 模块复位期间保持低电平空闲 */
    pin_af(AB_GPIO_PORT(PIN_I2S3EXT_SD), AB_GPIO_MASK(PIN_I2S3EXT_SD), GPIO_AF5_I2S3ext, GPIO_PULLDOWN, GPIO_SPEED_FREQ_MEDIUM);
}

/* Callbacks registered per handle (HAL_I2S_RegisterCallback). In full duplex
 * the HAL calls them from the RX stream's HT / TC (stm32f4xx_hal_i2s_ex.c,
 * I2SEx_TxRxDMAHalfCplt / I2SEx_TxRxDMACplt; in DMA_CIRCULAR mode the
 * transfer keeps running). If the ISR was late and both HT and TC are
 * pending, HAL_DMA_IRQHandler handles HT first, then TC (both halves, in order).
 * 按句柄注册的回调（HAL_I2S_RegisterCallback）。全双工模式下 HAL 在 RX stream
 * 的 HT / TC 中调用它们（stm32f4xx_hal_i2s_ex.c，I2SEx_TxRxDMAHalfCplt /
 * I2SEx_TxRxDMACplt；DMA_CIRCULAR 模式下传输持续进行）。如果中断处理来迟、
 * HT 和 TC 同时挂起，HAL_DMA_IRQHandler 先处理 HT，再处理 TC（按顺序处理两半）。 */
static void half_done(I2S_HandleTypeDef *hi2s, uint32_t offset)
{
    i2s_port_t p = (i2s_port_t)(hi2s - s_hi2s);
    /* Scope TP1 (AB_TESTPOINTS=1): high while the codec port refills; pulse
     * width = refill time, pulse spacing = half-buffer period.
     * 示波器 TP1（AB_TESTPOINTS=1）：编解码器端口补充数据期间为高电平；
     * 脉冲宽度 = 补充耗时，脉冲间距 = 半缓冲区周期。 */
    if (p == I2S_PORT_CODEC) TP1_HIGH();
    /* TX first: a late TX refill is audible, a late RX only delays the
     * recording a little.
     * 先处理 TX：TX 补充数据迟了会听得出来，RX 迟了只会让录音稍有延迟。 */
    i2s_tx_fill(p, s_tx[p] + offset, I2S_HALF_FRAMES);
    i2s_rx_data(p, s_rx[p] + offset, I2S_HALF_FRAMES);
    if (p == I2S_PORT_CODEC) TP1_LOW();
}
static void cb_half(I2S_HandleTypeDef *hi2s) { half_done(hi2s, 0u); }                       /* 1st half / 前半部分 */
static void cb_full(I2S_HandleTypeDef *hi2s) { half_done(hi2s, I2S_HALF_FRAMES * 2u); }     /* 2nd half / 后半部分 */

/* DMA error counter (TEIF/DMEIF events). The name is historical: this is NOT
 * an audio underrun count -- FIFO underruns are engine_underruns() in
 * audio/audio_engine.c, which is what the `status` command prints.
 * DMA 错误计数器（TEIF/DMEIF 事件）。这个名字是历史遗留：它"不是"音频欠载
 * （underrun）计数——FIFO 欠载由 audio/audio_engine.c 中的 engine_underruns()
 * 统计，`status` 命令打印的也是它。 */
static uint32_t s_underruns;
uint32_t i2s_audio_underruns(void) { return s_underruns; }

/* Transfer error (TEIF) on either stream. The hardware has already disabled
 * that stream; the HAL (I2SEx_TxRxDMAError) also clears both DMA requests,
 * so this port stays silent until the next i2s_audio_start() -- as before,
 * where a TE stopped the stream for good.
 * 任一 stream 的传输错误（TEIF）。硬件已经禁用了该 stream；HAL
 * （I2SEx_TxRxDMAError）还会清除两个 DMA 请求，因此该端口保持静音，直到下一次
 * i2s_audio_start()——与以前一样，TE 会让 stream 彻底停止。 */
static void cb_error(I2S_HandleTypeDef *hi2s)
{
    (void)hi2s;
    s_underruns++;
}

/* Initialise one circular DMA stream: 16-bit <-> 16-bit, memory increments,
 * high priority, direct mode (no FIFO). HAL_DMA_Init leaves it disabled;
 * HAL_I2SEx_TransmitReceive_DMA starts it.
 * 初始化一个循环 DMA stream：16 位 <-> 16 位，内存地址递增，高优先级，
 * 直接模式（无 FIFO）。HAL_DMA_Init 让它保持禁用；由
 * HAL_I2SEx_TransmitReceive_DMA 启动。 */
static int dma_setup(DMA_HandleTypeDef *h, DMA_Stream_TypeDef *s, uint32_t ch, uint32_t dir)
{
    h->Instance                 = s;
    h->Init.Channel             = ch;
    h->Init.Direction           = dir;
    h->Init.PeriphInc           = DMA_PINC_DISABLE;
    h->Init.MemInc              = DMA_MINC_ENABLE;
    h->Init.PeriphDataAlignment = DMA_PDATAALIGN_HALFWORD;
    h->Init.MemDataAlignment    = DMA_MDATAALIGN_HALFWORD;
    h->Init.Mode                = DMA_CIRCULAR;       /* wraps forever / 无限循环 */
    h->Init.Priority            = DMA_PRIORITY_HIGH;
    h->Init.FIFOMode            = DMA_FIFOMODE_DISABLE;
    h->Init.FIFOThreshold       = DMA_FIFO_THRESHOLD_FULL;   /* unused in direct mode / 直接模式下不使用 */
    h->Init.MemBurst            = DMA_MBURST_SINGLE;
    h->Init.PeriphBurst         = DMA_PBURST_SINGLE;
    return HAL_DMA_Init(h) == HAL_OK ? 0 : -1;
}

/* Configure and start one full-duplex port. div/odd come from the PLLI2S
 * table in sys/clock.c: fs = PLLI2S_R_clk / (256 * (2*div + odd)) with MCKOE=1.
 * Example 48 kHz: 1 MHz * 258 / 3 = 86 MHz; 86 MHz / (256 * 7) = 47.991 kHz.
 * 配置并启动一个全双工端口。div/odd 来自 sys/clock.c 中的 PLLI2S 表：
 * MCKOE=1 时 fs = PLLI2S_R_clk / (256 * (2*div + odd))。
 * 例如 48 kHz：1 MHz * 258 / 3 = 86 MHz；86 MHz / (256 * 7) = 47.991 kHz。 */
static int port_start(i2s_port_t p, uint32_t rate, uint32_t div, uint32_t odd)
{
    const port_hw_t *hw = &k_hw[p];
    I2S_HandleTypeDef *h = &s_hi2s[p];

    memset(s_tx[p], 0, sizeof s_tx[p]);               /* start with silence / 以静音开始 */
    if (dma_setup(&s_hdma_tx[p], hw->tx_dma, hw->tx_ch, DMA_MEMORY_TO_PERIPH)) return -1;
    if (dma_setup(&s_hdma_rx[p], hw->rx_dma, hw->rx_ch, DMA_PERIPH_TO_MEMORY)) return -1;
    __HAL_LINKDMA(h, hdmatx, s_hdma_tx[p]);
    __HAL_LINKDMA(h, hdmarx, s_hdma_rx[p]);

    /* Master TX (I2SCFG=10), Philips, 16-bit data in a 16-bit channel
     * (DATLEN = 00, CHLEN = 0 -> 32 BCLK per stereo frame), CPOL low; the ext
     * block becomes slave RX with the same format (HAL_I2S_Init,
     * FullDuplexMode). MCK output on: on I2S3 there is no MCK pin routed, it
     * only selects the same fs formula as I2S2 so one div/odd pair fits both.
     * 主机发送（I2SCFG=10），Philips 格式，16 位数据放在 16 位声道中
     * （DATLEN = 00，CHLEN = 0 -> 每个立体声帧 32 个 BCLK），CPOL 为低；ext 块
     * 成为相同格式的从机接收（HAL_I2S_Init，FullDuplexMode）。开启 MCK 输出：
     * I2S3 没有引出 MCK 引脚，这只是为了选用与 I2S2 相同的 fs 公式，使同一组
     * div/odd 适用于两个端口。 */
    h->Instance            = hw->spi;
    h->Init.Mode           = I2S_MODE_MASTER_TX;
    h->Init.Standard       = I2S_STANDARD_PHILIPS;
    h->Init.DataFormat     = I2S_DATAFORMAT_16B;
    h->Init.MCLKOutput     = I2S_MCLKOUTPUT_ENABLE;
    h->Init.AudioFreq      = rate;
    h->Init.CPOL           = I2S_CPOL_LOW;
    h->Init.ClockSource    = I2S_CLOCK_PLL;
    h->Init.FullDuplexMode = I2S_FULLDUPLEXMODE_ENABLE;
    /* HAL_I2S_Init computes I2SDIV/ODD itself from AudioFreq and
     * HAL_RCCEx_GetPeriphCLKFreq(RCC_PERIPHCLK_I2S) (= HSE / PLLM * PLLI2SN /
     * PLLI2SR = 1 MHz * N / R, read back from RCC): with MCK on and 16-bit data
     * tmp = ((clk / 256) * 10 / fs + 5) / 10, ODD = tmp & 1, DIV = tmp / 2.
     * For all six rates of clock.c this gives exactly the RM0090 Table 128
     * values: 8000: 25 -> 12/1, 16000: 26 -> 13/0, 22050: 19 -> 9/1,
     * 32000: 13 -> 6/1, 44100: 12 -> 6/0, 48000: 7 -> 3/1.
     * HAL_I2S_Init 根据 AudioFreq 和 HAL_RCCEx_GetPeriphCLKFreq(RCC_PERIPHCLK_I2S)
     * （= HSE / PLLM * PLLI2SN / PLLI2SR = 1 MHz * N / R，从 RCC 读回）自行计算
     * I2SDIV/ODD：开启 MCK 且为 16 位数据时 tmp = ((clk / 256) * 10 / fs + 5) / 10，
     * ODD = tmp & 1，DIV = tmp / 2。对 clock.c 的全部六个采样率，结果与 RM0090
     * Table 128 完全一致（数值见上）。 */
    if (HAL_I2S_Init(h) != HAL_OK) return -1;
    /* Safety net for rates added to clock.c later: if the HAL's rounding ever
     * picks another divider than the table, write the table's (exact) value.
     * The HAL has no API to set I2SPR directly, hence the register write
     * (I2SE is still 0 here, as RM0090 28.4.4 requires).
     * 为以后加入 clock.c 的采样率留一道保险：如果 HAL 的取整选出了与表中不同的
     * 分频值，就写入表中（精确）的值。HAL 没有直接设置 I2SPR 的 API，因此直接写
     * 寄存器（此时 I2SE 仍为 0，符合 RM0090 28.4.4 的要求）。 */
    uint32_t want = div | (odd << SPI_I2SPR_ODD_Pos) | SPI_I2SPR_MCKOE;
    if ((h->Instance->I2SPR & (SPI_I2SPR_I2SDIV | SPI_I2SPR_ODD | SPI_I2SPR_MCKOE)) != want)
        h->Instance->I2SPR = want;

    /* Register after HAL_I2S_Init: Init installs the weak defaults when the
     * handle is still in RESET state, and RegisterCallback needs READY.
     * 在 HAL_I2S_Init 之后注册：句柄仍处于 RESET 状态时 Init 会装入弱默认回调，
     * 而 RegisterCallback 需要 READY 状态。 */
    HAL_I2S_RegisterCallback(h, HAL_I2S_TX_RX_HALF_COMPLETE_CB_ID, cb_half);
    HAL_I2S_RegisterCallback(h, HAL_I2S_TX_RX_COMPLETE_CB_ID, cb_full);
    HAL_I2S_RegisterCallback(h, HAL_I2S_ERROR_CB_ID, cb_error);

    /* RX stream (carries the refill callbacks) = 1, TX stream (errors only) = 2;
     * see the top of the file.
     * RX stream（承载补充数据回调）= 1，TX stream（只处理错误）= 2；见文件开头。 */
    HAL_NVIC_SetPriority(hw->rx_irq, 1, 0);
    HAL_NVIC_SetPriority(hw->tx_irq, 2, 0);

    /* Starts RX stream, TX stream, then enables ext (slave) before the master
     * (RM0090 28.4.4): the master starts the clocks, audio runs now. Size is
     * in 16-bit items for 16-bit data (stm32f4xx_hal_i2s_ex.c).
     * 依次启动 RX stream、TX stream，然后先使能 ext（从机）再使能主机
     * （RM0090 28.4.4）：主机启动时钟，音频开始运行。16 位数据时 Size 以 16 位
     * 数据项为单位（stm32f4xx_hal_i2s_ex.c）。 */
    if (HAL_I2SEx_TransmitReceive_DMA(h, (uint16_t *)s_tx[p], (uint16_t *)s_rx[p], (uint16_t)BUF_SAMPLES) != HAL_OK)
        return -1;
    /* HAL_DMA_Start_IT always enables the direct-mode error interrupt. Turn it
     * off again, as before: a direct-mode error does not stop the stream and
     * could repeat at the sample rate, and the HAL would treat it as fatal
     * (I2SEx_TxRxDMAError clears the DMA requests). DMEIF is still counted in
     * dma_irq(). The NVIC lines are enabled only afterwards, so the HAL never
     * sees DMEIE set.
     * HAL_DMA_Start_IT 总是会开启直接模式错误中断。像以前一样再把它关掉：直接
     * 模式错误不会停止 stream，且可能以采样率的频率反复出现，而 HAL 会把它当作
     * 致命错误（I2SEx_TxRxDMAError 会清除 DMA 请求）。DMEIF 仍在 dma_irq() 中
     * 计数。NVIC 中断线在此之后才使能，因此 HAL 永远看不到 DMEIE 置位。 */
    __HAL_DMA_DISABLE_IT(&s_hdma_tx[p], DMA_IT_DME);
    __HAL_DMA_DISABLE_IT(&s_hdma_rx[p], DMA_IT_DME);
    HAL_NVIC_EnableIRQ(hw->rx_irq);
    HAL_NVIC_EnableIRQ(hw->tx_irq);
    return 0;
}

/* (Re)start both ports at `rate`. Stops them first, reprograms PLLI2S
 * (busy-waits for PLL lock, well under a millisecond), then starts CODEC and
 * BT. Returns -1 if clock.c has no table entry for the rate (or a HAL init
 * fails). Main loop only.
 * 以 `rate` 采样率（重新）启动两个端口。先停止它们，重新配置 PLLI2S（忙等待 PLL
 * 锁定，远少于 1 毫秒），然后启动 CODEC 和 BT 端口。如果 clock.c 的表中没有该
 * 采样率（或 HAL 初始化失败）则返回 -1。仅限主循环调用。 */
int i2s_audio_start(uint32_t rate)
{
    uint32_t div, odd;
    i2s_audio_stop();
    if (clock_set_audio_rate(rate, &div, &odd)) return -1;

    __HAL_RCC_DMA1_CLK_ENABLE();
    __HAL_RCC_SPI2_CLK_ENABLE();
    __HAL_RCC_SPI3_CLK_ENABLE();
    pins_init();
    if (port_start(I2S_PORT_CODEC, rate, div, odd) || port_start(I2S_PORT_BT, rate, div, odd)) {
        i2s_audio_stop();
        return -1;
    }
    s_rate = rate;
    return 0;
}

/* Disable I2S, DMA and IRQs of both ports. Abrupt: the bus stops mid-frame,
 * so mute the codec first if a click matters. HAL_I2S_DMAStop is not used on
 * purpose: it waits for TXE / BSY (up to 100 ms each, I2S_TIMEOUT_FLAG) and
 * skips the ext block when the handle is no longer BUSY_TX_RX (after a DMA
 * error). HAL_DMA_Abort waits only until the stream's EN bit reads 0.
 * 禁用两个端口的 I2S、DMA 和中断。这是突然停止：总线会在帧中间停下，因此如果
 * 在意咔嗒声，请先把 codec 静音。这里有意不用 HAL_I2S_DMAStop：它会等待 TXE /
 * BSY（每个最长 100 ms，I2S_TIMEOUT_FLAG），而且当句柄已不处于 BUSY_TX_RX 状态
 * （DMA 出错之后）时会跳过 ext 块。HAL_DMA_Abort 只等到 stream 的 EN 位读出 0。 */
void i2s_audio_stop(void)
{
    for (int p = 0; p < I2S_PORT_COUNT; p++) {
        const port_hw_t *hw = &k_hw[p];
        I2S_HandleTypeDef *h = &s_hi2s[p];
        if (h->Instance == NULL) continue;            /* never started / 从未启动过 */
        HAL_NVIC_DisableIRQ(hw->tx_irq);
        HAL_NVIC_DisableIRQ(hw->rx_irq);
        __HAL_I2S_DISABLE(h);                         /* master off: clocks stop / 关闭主机：时钟停止 */
        __HAL_I2SEXT_DISABLE(h);
        (void)HAL_DMA_Abort(&s_hdma_tx[p]);           /* HAL_ERROR if already stopped (TE): fine / 若已停止（TE）则返回 HAL_ERROR：没关系 */
        (void)HAL_DMA_Abort(&s_hdma_rx[p]);
        HAL_NVIC_ClearPendingIRQ(hw->tx_irq);
        HAL_NVIC_ClearPendingIRQ(hw->rx_irq);
    }
    s_rate = 0;
}

uint32_t i2s_audio_rate(void) { return s_rate; }

/* Common DMA ISR body. Counts a direct-mode error first (DMEIE is off, so
 * HAL_DMA_IRQHandler ignores DMEIF; the HAL has no callback for it, so the
 * flag is read and cleared with the __HAL_DMA flag macros), then lets the
 * HAL dispatch HT / TC / TE to the callbacks above.
 * 公共的 DMA 中断处理主体。先统计直接模式错误（DMEIE 已关闭，所以
 * HAL_DMA_IRQHandler 会忽略 DMEIF；HAL 也没有对应的回调，因此用 __HAL_DMA 标志
 * 宏读取并清除该标志），然后交给 HAL 把 HT / TC / TE 分派到上面的回调。 */
static void dma_irq(DMA_HandleTypeDef *h)
{
    uint32_t dme = __HAL_DMA_GET_DME_FLAG_INDEX(h);
    if (__HAL_DMA_GET_FLAG(h, dme)) {
        __HAL_DMA_CLEAR_FLAG(h, dme);
        s_underruns++;
    }
    HAL_DMA_IRQHandler(h);
}

/* Vector table entries: names must match the device startup file exactly,
 * a typo silently leaves the default handler (infinite loop) in place.
 * 向量表入口：名字必须与器件启动文件中的完全一致，拼错的话会悄无声息地保留默认
 * 处理函数（死循环）。 */
void DMA1_Stream4_IRQHandler(void) { dma_irq(&s_hdma_tx[I2S_PORT_CODEC]); }
void DMA1_Stream3_IRQHandler(void) { dma_irq(&s_hdma_rx[I2S_PORT_CODEC]); }
void DMA1_Stream7_IRQHandler(void) { dma_irq(&s_hdma_tx[I2S_PORT_BT]); }
void DMA1_Stream2_IRQHandler(void) { dma_irq(&s_hdma_rx[I2S_PORT_BT]); }
