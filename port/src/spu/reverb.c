/*
 * The reverb unit (psx-spx "SPU Reverb Registers", "SPU Reverb Formula").
 *
 * It runs at 22.05 kHz on a work area in SPU RAM (ESA up to the end), every
 * address relative to a current address that moves on one halfword per step
 * and wraps within the area, and resamples input and output with a 39-tap FIR
 * ("Reverb Buffer Resampling"). Both sides of a step take their input at the
 * same 44.1 kHz sample, and both outputs go back to 44.1 kHz through the same
 * FIR on zero-stuffed sequences of the same phase, as the formula shows them
 * ("left/right ... simultaneously at 22050Hz"). psx-spx's "Notes" say the
 * hardware spends one 44.1 kHz cycle on the left side and the next on the
 * right; that is how it uses its cycles, and the output does not show it:
 * Beetle PSX's reverb tails (workloads E10 Room, E11 Studio Large, the game's
 * mode 4, through its audio output, work/clean-room/measure/spu/raw; the
 * port's core with SPU_MEASURED_KEY_ON, so that the voice feeding the reverb
 * starts as it does there) match this to 0.26-0.39 levels RMS on both sides,
 * while a left side computed one cycle earlier, at its own input sample and
 * output phase, was off by 5.1-5.6 levels RMS, a tenth of the tail, mostly
 * near 11 kHz (xg-htn.44, work/agents/BD/AUDIO/NOTES.md).
 * Values written to memory saturate to 16 bits ("Notes"); the saturation in
 * between and the rounding of each product are the port's choice. ATTR bit 7
 * off stops the writes, not the reads ("Reverb Disable").
 *
 * The arithmetic is psx-spx's formula as written (SPEC SPU-F option a). Beetle
 * PSX, measured as a black box (work/clean-room/measure/spu workload E8),
 * rounds the reflections differently in about a quarter of the values, by one
 * level; PCSX-Redux writes nothing to the work area, so it gives no second
 * measurement. In game audio that choice is inaudible: the single rounding E8
 * fits for vIIR 4000h/8001h changes field 4's mix (reverb at -4 dB of it) by
 * 0.76 levels RMS, 77 dB below it (xg-htn.44).
 *
 * Not modelled: vIIR = -0x8000, which the hardware handles as a special case
 * (psx-spx "Bug"; on Beetle PSX it is not a plain negation either); no LIBSPU
 * preset uses it.
 */

#include <string.h>

#include "spu_internal.h"

enum {
    dAPF1, dAPF2, vIIR, vCOMB1, vCOMB2, vCOMB3, vCOMB4, vWALL, vAPF1, vAPF2,
    mLSAME, mRSAME, mLCOMB1, mRCOMB1, mLCOMB2, mRCOMB2, dLSAME, dRSAME, mLDIFF, mRDIFF,
    mLCOMB3, mRCOMB3, mLCOMB4, mRCOMB4, dLDIFF, dRDIFF, mLAPF1, mRAPF1, mLAPF2, mRAPF2,
    vLIN, vRIN,
};

#define HISTORY 64 /* power of two, more than the FIR's 39 taps */

void spuReverbReset(void) {
    memset(spu.reverbIn, 0, sizeof(spu.reverbIn));
    memset(spu.reverbOut, 0, sizeof(spu.reverbOut));
    spu.reverbAddr = 0;
}

/* A work area address: `offset` halfwords from `cur`, wrapped into start..0x3FFFF. */
static inline uint32_t area(uint32_t cur, uint32_t start, uint32_t offset) {
    uint32_t a = cur + (offset & SPU_ADDR_MASK);

    if (a > SPU_ADDR_MASK) {
        a = a - SPU_RAM_HALFWORDS + start;
    }
    return a & SPU_ADDR_MASK;
}

static inline int32_t rd(uint32_t cur, uint32_t start, int irqOn, uint32_t offset) {
    uint32_t a = area(cur, start, offset);
    if (irqOn) {
        spuCheckIrqSlow(a);
    }
    return (int16_t)spu.ram[a];
}

static inline void wr(uint32_t cur, uint32_t start, int writeOn, int irqOn, uint32_t offset, int32_t value) {
    if (writeOn) {
        uint32_t a = area(cur, start, offset);
        if (irqOn) {
            spuCheckIrqSlow(a);
        }
        spu.ram[a] = (uint16_t)spuClamp16(value);
    }
}

static inline int32_t mul(int32_t a, int32_t v) {
    return (a * v) >> 15;
}

#define ADDR(reg) ((uint32_t)spu.regs.m1C0_reverb[reg] << 2)
#define VOL(reg) ((int32_t)(int16_t)spu.regs.m1C0_reverb[reg])

/* One reflection: (input + [src] * vWALL) * vIIR + [dst - 1] * (1 - vIIR). */
static inline int32_t reflection(uint32_t cur, uint32_t start, int irqOn, int32_t in, int src, int dst) {
    int32_t iir = VOL(vIIR);
    int32_t x = spuClamp16(in + mul(rd(cur, start, irqOn, ADDR(src)), VOL(vWALL)));
    int32_t old = rd(cur, start, irqOn, ADDR(dst) - 1);
    return spuClamp16(mul(x, iir) + (int32_t)(((int64_t)old * (0x8000 - iir)) >> 15));
}

/* One side's step at 22.05 kHz (c: 0 left, 1 right). */
static int32_t step(int c, int32_t input, uint32_t cur, uint32_t start, int writeOn, int irqOn) {
    int32_t in = mul(input, VOL(vLIN + c));

    wr(cur, start, writeOn, irqOn, ADDR(mLSAME + c), reflection(cur, start, irqOn, in, dLSAME + c, mLSAME + c));
    wr(cur, start, writeOn, irqOn, ADDR(mLDIFF + c), reflection(cur, start, irqOn, in, dLDIFF + (c ^ 1), mLDIFF + c));

    int32_t comb = mul(rd(cur, start, irqOn, ADDR(mLCOMB1 + c)), VOL(vCOMB1)) +
                   mul(rd(cur, start, irqOn, ADDR(mLCOMB2 + c)), VOL(vCOMB2)) +
                   mul(rd(cur, start, irqOn, ADDR(mLCOMB3 + c)), VOL(vCOMB3)) +
                   mul(rd(cur, start, irqOn, ADDR(mLCOMB4 + c)), VOL(vCOMB4));
    int32_t fa = rd(cur, start, irqOn, ADDR(mLAPF1 + c) - ADDR(dAPF1));
    int32_t fb = rd(cur, start, irqOn, ADDR(mLAPF2 + c) - ADDR(dAPF2));
    int32_t apf1 = spuClamp16(comb - mul(fa, VOL(vAPF1)));
    int32_t apf2 = spuClamp16(fa + mul(apf1, VOL(vAPF1)) - mul(fb, VOL(vAPF2)));
    wr(cur, start, writeOn, irqOn, ADDR(mLAPF1 + c), apf1);
    wr(cur, start, writeOn, irqOn, ADDR(mLAPF2 + c), apf2);
    return spuClamp16(fb + mul(apf2, VOL(vAPF2)));
}

/* Symmetric even taps of spuReverbFir (k and 38 - k share one coefficient);
 * the caller adds the centre tap (16384, multiplied and not shifted: the
 * sample can be negative) when non-zero. */
static inline int32_t firEven(const int16_t* h, uint32_t now) {
    int32_t sum = 0;
    for (int k = 0; k < 19; k += 2) {
        sum += (int32_t)spuReverbFir[k] * ((int32_t)h[(now - k) & (HISTORY - 1)] +
                                           (int32_t)h[(now - (38 - k)) & (HISTORY - 1)]);
    }
    return sum;
}

static inline int32_t fir(const int16_t* h, uint32_t now) {
    return (int32_t)h[(now - 19) & (HISTORY - 1)] * 16384 + firEven(h, now);
}

void spuReverbClock(const int32_t in[2], int32_t out[2]) {
    uint32_t t = (uint32_t)spu.clock;
    uint32_t now = t & (HISTORY - 1);

    spu.reverbIn[0][now] = (int16_t)in[0];
    spu.reverbIn[1][now] = (int16_t)in[1];
    if (t & 1) {
        spu.reverbOut[0][now] = spu.reverbOut[1][now] = 0;
        /* Every even tap falls on an odd slot of reverbOut (always zero):
         * only the centre tap (16384 >> 14 == 1) contributes. */
        uint32_t mid = (t - 19) & (HISTORY - 1);
        out[0] = spu.reverbOut[0][mid];
        out[1] = spu.reverbOut[1][mid];
    } else {
        /* A step on even cycles: both sides' input from this sample, left
         * then right (the order shows only if one reads what the other
         * writes in the same step). */
        uint32_t start = ((uint32_t)spu.regs.m1A2_revWorkAddr << 2) & SPU_ADDR_MASK;
        uint32_t cur = spu.reverbAddr;
        int writeOn = (spu.regs.m1AA_control & 0x80) != 0;
        int irqOn = (spu.regs.m1AA_control & 0x40) != 0 && !spu.irq;
        int32_t down0 = spuClamp16(fir(spu.reverbIn[0], t) >> 15);
        int32_t down1 = spuClamp16(fir(spu.reverbIn[1], t) >> 15);
        spu.reverbOut[0][now] = (int16_t)step(0, down0, cur, start, writeOn, irqOn);
        spu.reverbOut[1][now] = (int16_t)step(1, down1, cur, start, writeOn, irqOn && !spu.irq);
        spu.reverbAddr = (cur + 1) & SPU_ADDR_MASK;
        if (spu.reverbAddr < start) {
            spu.reverbAddr = start;
        }
        /* The centre tap (t - 19) falls on an odd slot of reverbOut (zero). */
        out[0] = spuClamp16(firEven(spu.reverbOut[0], t) >> 14);
        out[1] = spuClamp16(firEven(spu.reverbOut[1], t) >> 14);
    }
}

/* Block reverb step for IRQ-off chunks: hoist constant reverb registers once
 * across all samples of the block while producing identical 16-bit outputs and
 * SPU RAM writes. */
void spuReverbClockBlock(const int32_t* in0, const int32_t* in1, int32_t* out0, int32_t* out1, uint32_t frames) {
    uint32_t start = ((uint32_t)spu.regs.m1A2_revWorkAddr << 2) & SPU_ADDR_MASK;
    uint32_t cur = spu.reverbAddr;
    int writeOn = (spu.regs.m1AA_control & 0x80) != 0;
    int32_t rVIIR = VOL(vIIR);
    int32_t rVWALL = VOL(vWALL);
    int32_t rVCOMB1 = VOL(vCOMB1);
    int32_t rVCOMB2 = VOL(vCOMB2);
    int32_t rVCOMB3 = VOL(vCOMB3);
    int32_t rVCOMB4 = VOL(vCOMB4);
    int32_t rVAPF1 = VOL(vAPF1);
    int32_t rVAPF2 = VOL(vAPF2);
    int32_t rVLIN[2] = {VOL(vLIN), VOL(vRIN)};
    int64_t invIIR = 0x8000 - rVIIR;
    uint32_t aMLSame[2] = {ADDR(mLSAME), ADDR(mRSAME)};
    uint32_t aDLSame[2] = {ADDR(dLSAME), ADDR(dRSAME)};
    uint32_t aMLDiff[2] = {ADDR(mLDIFF), ADDR(mRDIFF)};
    uint32_t aDLDiff[2] = {ADDR(dRDIFF), ADDR(dLDIFF)}; /* c ^ 1 */
    uint32_t aComb1[2] = {ADDR(mLCOMB1), ADDR(mRCOMB1)};
    uint32_t aComb2[2] = {ADDR(mLCOMB2), ADDR(mRCOMB2)};
    uint32_t aComb3[2] = {ADDR(mLCOMB3), ADDR(mRCOMB3)};
    uint32_t aComb4[2] = {ADDR(mLCOMB4), ADDR(mRCOMB4)};
    uint32_t aApf1[2] = {ADDR(mLAPF1), ADDR(mRAPF1)};
    uint32_t aApf2[2] = {ADDR(mLAPF2), ADDR(mRAPF2)};
    uint32_t aApf1Src[2] = {ADDR(mLAPF1) - ADDR(dAPF1), ADDR(mRAPF1) - ADDR(dAPF1)};
    uint32_t aApf2Src[2] = {ADDR(mLAPF2) - ADDR(dAPF2), ADDR(mRAPF2) - ADDR(dAPF2)};
    uint32_t t = (uint32_t)spu.clock;

    for (uint32_t s = 0; s < frames; s++, t++) {
        uint32_t now = t & (HISTORY - 1);
        spu.reverbIn[0][now] = (int16_t)in0[s];
        spu.reverbIn[1][now] = (int16_t)in1[s];
        if (t & 1) {
            spu.reverbOut[0][now] = spu.reverbOut[1][now] = 0;
            uint32_t mid = (t - 19) & (HISTORY - 1);
            out0[s] = spu.reverbOut[0][mid];
            out1[s] = spu.reverbOut[1][mid];
        } else {
            int32_t down[2];
            down[0] = spuClamp16(fir(spu.reverbIn[0], t) >> 15);
            down[1] = spuClamp16(fir(spu.reverbIn[1], t) >> 15);
            for (int c = 0; c < 2; c++) {
                int32_t in = mul(down[c], rVLIN[c]);
                {
                    int32_t x = spuClamp16(in + mul((int16_t)spu.ram[area(cur, start, aDLSame[c])], rVWALL));
                    int32_t old = (int16_t)spu.ram[area(cur, start, aMLSame[c] - 1)];
                    int32_t val = spuClamp16(mul(x, rVIIR) + (int32_t)(((int64_t)old * invIIR) >> 15));
                    if (writeOn) spu.ram[area(cur, start, aMLSame[c])] = (uint16_t)val;
                }
                {
                    int32_t x = spuClamp16(in + mul((int16_t)spu.ram[area(cur, start, aDLDiff[c])], rVWALL));
                    int32_t old = (int16_t)spu.ram[area(cur, start, aMLDiff[c] - 1)];
                    int32_t val = spuClamp16(mul(x, rVIIR) + (int32_t)(((int64_t)old * invIIR) >> 15));
                    if (writeOn) spu.ram[area(cur, start, aMLDiff[c])] = (uint16_t)val;
                }
                int32_t comb = mul((int16_t)spu.ram[area(cur, start, aComb1[c])], rVCOMB1) +
                               mul((int16_t)spu.ram[area(cur, start, aComb2[c])], rVCOMB2) +
                               mul((int16_t)spu.ram[area(cur, start, aComb3[c])], rVCOMB3) +
                               mul((int16_t)spu.ram[area(cur, start, aComb4[c])], rVCOMB4);
                int32_t fa = (int16_t)spu.ram[area(cur, start, aApf1Src[c])];
                int32_t fb = (int16_t)spu.ram[area(cur, start, aApf2Src[c])];
                int32_t apf1 = spuClamp16(comb - mul(fa, rVAPF1));
                int32_t apf2 = spuClamp16(fa + mul(apf1, rVAPF1) - mul(fb, rVAPF2));
                if (writeOn) {
                    spu.ram[area(cur, start, aApf1[c])] = (uint16_t)apf1;
                    spu.ram[area(cur, start, aApf2[c])] = (uint16_t)apf2;
                }
                spu.reverbOut[c][now] = (int16_t)spuClamp16(fb + mul(apf2, rVAPF2));
            }
            cur = (cur + 1) & SPU_ADDR_MASK;
            if (cur < start) cur = start;
            out0[s] = spuClamp16(firEven(spu.reverbOut[0], t) >> 14);
            out1[s] = spuClamp16(firEven(spu.reverbOut[1], t) >> 14);
        }
    }
    spu.reverbAddr = cur;
}
