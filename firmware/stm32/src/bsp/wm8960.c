/*
 * wm8960.c -- register names/values from the WM8960 datasheet (Rev 4.x), "Register Map".
 * Registers are 9 bits wide: I2C bytes = { (reg << 1) | bit8, bits7..0 }.
 * The codec is write-only over I2C, so a shadow copy is kept for read-modify-write.
 *
 * Connections: control on I2C1 (0x1A, drv/i2c.c); audio on I2S2 (drv/i2s_audio.c),
 * the STM32 is master and supplies MCLK = 256 fs on PC6, so the codec PLL is
 * not used and SYSCLK = MCLK. All calls are blocking I2C writes (~70 us each),
 * main loop only.
 *
 * Signal paths set up here:
 *   playback: I2S -> DACL/DACR -> left/right output mixer -> LOUT1/ROUT1
 *             (headphones) or SPK_L/SPK_R (class-D speaker); the unused output
 *             is set to its mute volume.
 *   record:   LINPUT1 (headset mic) or RINPUT1 (on-board mic) -> input PGA ->
 *             boost mixer (0/13/20/29 dB) -> ADC -> left I2S slot.
 *
 * HINT: wm8960_init() fails with "no ACK at 0x1A" -> run the console "i2c"
 * scan. If 0x1A is missing: codec power (AVDD/DCVDD), SDA/SCL swapped, or the
 * I2C pull-ups. Codec ACKs but silence: scope MCLK (PC6), BCLK (PB13), LRCLK
 * (PB12) and DACDAT (PB15) -- without MCLK the codec DAC/ADC do not run.
 * HINT: the shadow s_reg[] starts at 0, not at the chip's reset defaults; only
 * registers written here first may be read back from it.
 */
#include "wm8960.h"
#include "board.h"
#include "i2c.h"
#include "systime.h"
#include "debug.h"

#define R_LINVOL    0x00
#define R_RINVOL    0x01
#define R_LOUT1     0x02
#define R_ROUT1     0x03
#define R_CLOCK1    0x04
#define R_DACCTL1   0x05
#define R_DACCTL2   0x06
#define R_IFACE1    0x07
#define R_LDAC      0x0A
#define R_RDAC      0x0B
#define R_RESET     0x0F
#define R_LADC      0x15
#define R_RADC      0x16
#define R_ADDCTL1   0x17
#define R_POWER1    0x19
#define R_POWER2    0x1A
#define R_ADDCTL3   0x1B
#define R_LINPATH   0x20
#define R_RINPATH   0x21
#define R_LOUTMIX   0x22
#define R_ROUTMIX   0x25
#define R_LSPK      0x28
#define R_RSPK      0x29
#define R_POWER3    0x2F
#define R_CLASSD1   0x31
#define R_CLASSD3   0x33

static uint16_t s_reg[0x38];            /* shadow of every register we wrote */
static int      s_hp = 1;               /* 1 = headphones active, 0 = speaker */
static uint32_t s_vol = 60;             /* volume in %, applied to the active output */
static uint16_t s_boost;                /* mic boost bits 5:4 for R32/R33, kept across mic
                                         * switches (the inactive path register is 0) */

/* Write one 9-bit register (7-bit address + 9-bit value packed in 2 bytes). */
static int wr(uint8_t reg, uint16_t val)
{
    uint8_t b[2] = { (uint8_t)((reg << 1) | ((val >> 8) & 1u)), (uint8_t)val };
    s_reg[reg] = val;
    return i2c_write(I2C_ADDR_WM8960, b, 2, 0, 0);
}

/* Reset the codec and configure power, clocking, interface and paths.
 * Only the first write is checked: if the codec ACKs that, the rest will too.
 * The "...VU" (volume update) bit 8 in the volume registers makes a
 * left/right pair take effect together. */
int wm8960_init(void)
{
    if (wr(R_RESET, 0x000)) { LOGE("wm8960", "no ACK at 0x1A: check I2C wiring / power"); return -1; }
    delay_ms(5);

    /* R25 bits: 8:7 VMIDSEL (01 = 2x50k), 6 VREF, 5 AINL, 4 AINR, 3 ADCL, 2 ADCR, 1 MICB */
    wr(R_POWER1, 0x0FE);   /* VMID 2x50k, VREF, AINL, AINR, ADCL, ADCR, MICB */
    /* R26 bits: 8 DACL, 7 DACR, 6 LOUT1, 5 ROUT1, 4 SPKL, 3 SPKR, 0 PLL_EN (off) */
    wr(R_POWER2, 0x1F8);   /* DACL, DACR, LOUT1, ROUT1, SPKL, SPKR */
    /* R47 bits: 5 LMIC (left PGA), 4 RMIC, 3 LOMIX, 2 ROMIX (output mixers) */
    wr(R_POWER3, 0x03C);   /* LMIC, RMIC, LOMIX, ROMIX */
    wr(R_CLOCK1, 0x000);   /* SYSCLK = MCLK, DAC/ADC fs = SYSCLK / 256 */
    /* R7: FORMAT (1:0) = 10 I2S, WL (3:2) = 00 16 bit, MS (bit 6) = 0 slave */
    wr(R_IFACE1, 0x002);   /* slave, I2S format, 16-bit */
    wr(R_ADDCTL1, 0x1C0);  /* thermal shutdown on, VSEL 3.3 V */
    wr(R_ADDCTL3, 0x000);
    /* R34/R37 bit 8 = LD2LO / RD2RO; the line-input bypass (LI2LO/RI2RO) stays off */
    wr(R_LOUTMIX, 0x100);  /* left DAC -> left output mixer */
    wr(R_ROUTMIX, 0x100);
    /* DAC digital volume: 0xFF = 0 dB (0.5 dB steps down to 0x01 = -127 dB), bit 8 DACVU */
    wr(R_LDAC, 0x1FF);     /* 0 dB, update */
    wr(R_RDAC, 0x1FF);
    /* R51: DCGAIN (5:3) = ACGAIN (2:0) = 000 = 1.00x (bit 7 reserved, default 1).
     * Datasheet: peak output = AVDD * (DCGAIN + ACGAIN) / 2 must not exceed
     * SPKVDD. SPKVDD is the battery rail VBAT_SW (3.3 V at cut-off .. 4.2 V) and
     * AVDD is 3.3 V, so only 1.0x is clip-free over the whole battery range
     * (1.52x would need 5.0 V). Written before SPK_OP_EN (R49) turns the
     * speaker outputs on: the datasheet says not to change the gains while on. */
    wr(R_CLASSD3, 0x080);  /* speaker boost 1.0x: no clipping on VBAT_SW */
    /* R49: SPK_OP_EN (7:6) = 11, low bits keep their reserved default 11_0111 */
    wr(R_CLASSD1, 0x0F7);  /* both speaker channels on */
    /* ADC digital volume: 0xC3 = 0 dB (0.5 dB steps), bit 8 ADCVU */
    wr(R_LADC, 0x1C3);     /* ADC 0 dB */
    wr(R_RADC, 0x1C3);
    wr(R_DACCTL1, 0x000);  /* unmute DAC */
    wr(R_DACCTL2, 0x000);
    wm8960_select_mic(WM_MIC_HEADSET);
    wm8960_set_mic_gain(20);
    wm8960_select_output(1);
    LOGI("wm8960", "codec ready");
    return 0;
}

/* Write s_vol to the active output, mute volume to the other one. */
static void apply_volume(void)
{
    /* 0x30..0x7F: -73 dB..+6 dB in 1 dB steps; <= 0x2F mutes */
    /* 100 % maps to 0x79 = 0 dB, so the analogue stage never adds gain. */
    uint16_t v = s_vol ? (uint16_t)(0x30u + (s_vol * (0x79u - 0x30u)) / 100u) : 0u;
    uint16_t hp = s_hp ? v : 0u, spk = s_hp ? 0u : v;
    wr(R_LOUT1, hp);           wr(R_ROUT1, 0x100u | hp);      /* OUT1VU on the 2nd write */
    wr(R_LSPK, spk);           wr(R_RSPK, 0x100u | spk);      /* SPKVU on the 2nd write */
}

void wm8960_set_volume(uint32_t pct) { s_vol = pct > 100u ? 100u : pct; apply_volume(); }
void wm8960_select_output(int hp)    { s_hp = hp; apply_volume(); }

/* Route one microphone to the ADC and mute the other (keeps the boost gain). */
void wm8960_select_mic(wm_mic_t mic)
{
    /* LINPUT1 (headset) or RINPUT1 (on-board mic) -> inverting PGA input ->
     * boost mixer -> ADC. The other input is muted. The audio engine reads the
     * LEFT I2S slot only, so R23 DATSEL (bits 3:2) puts the active ADC there:
     *   00 = left slot <- left ADC,  10 = left slot <- right ADC.
     * (Datasheet "Additional Control (1)"; verify DATSEL on first bring-up:
     *  if the on-board mic is silent, try 0x1C4 / 0x1CC.) */
    /* The boost comes from s_boost, not from a path register: the inactive
     * path register is written 0, so reading it back would lose the gain. */
    uint16_t boost = s_boost;
    if (mic == WM_MIC_HEADSET) {
        /* R32: bit 8 LMN1 = LINPUT1 to PGA "-" input, bit 3 LMIC2B = PGA to boost mixer */
        wr(R_LINPATH, 0x108u | boost);          /* LMN1, LMIC2B */
        wr(R_RINPATH, 0x000u);
        /* R0: bit 8 IPVU, bit 7 LINMUTE, 5:0 LINVOL (0x17 = 0 dB, 0.75 dB steps) */
        wr(R_LINVOL, 0x117u);                   /* PGA 0 dB, unmuted, IPVU */
        wr(R_RINVOL, 0x180u);                   /* muted */
    } else {
        wr(R_RINPATH, 0x108u | boost);
        wr(R_LINPATH, 0x000u);
        wr(R_RINVOL, 0x117u);
        wr(R_LINVOL, 0x180u);
    }
    wr(R_ADDCTL1, 0x1C0u | (mic == WM_MIC_HEADSET ? 0x000u : 0x008u));   /* TSDEN, VSEL, DATSEL */
}

/* Mic boost (LMICBOOST/RMICBOOST, bits 5:4 of R32/R33): 00 = 0 dB, 01 = +13 dB,
 * 10 = +20 dB, 11 = +29 dB. `db` is rounded down to one of those steps. */
void wm8960_set_mic_gain(uint32_t db)
{
    uint16_t b = db >= 29u ? 0x030u : db >= 20u ? 0x020u : db >= 13u ? 0x010u : 0x000u;
    s_boost = b;                        /* remembered for the next wm8960_select_mic() */
    /* Update only the active path (non-zero register); before any select_mic
     * both are 0 and the stored value is applied when a mic is selected. */
    if (s_reg[R_LINPATH]) wr(R_LINPATH, (uint16_t)((s_reg[R_LINPATH] & ~0x030u) | b));
    if (s_reg[R_RINPATH]) wr(R_RINPATH, (uint16_t)((s_reg[R_RINPATH] & ~0x030u) | b));
}

/* R5 bit 3 DACMU: DAC digital soft mute (the I2S stream keeps running). */
void wm8960_mute(int mute) { wr(R_DACCTL1, mute ? 0x008u : 0x000u); }

/* Mute, then switch off outputs, mixers/PGAs, and finally VMID/VREF/ADCs.
 * Call before STOP mode; wm8960_init() is needed to come back. */
void wm8960_power_down(void)
{
    wm8960_mute(1);
    wr(R_POWER2, 0x000);
    wr(R_POWER3, 0x000);
    wr(R_POWER1, 0x000);
}
