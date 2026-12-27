/*
 * SPU voices: ADPCM decoding, the pitch counter and the 4-point Gaussian
 * interpolation (psx-spx "SPU ADPCM Samples", "SPU ADPCM Pitch"), noise
 * (psx-spx "SPU Noise Generator"), key on and off, loops and ENDX (psx-spx
 * "SPU Voice Flags"), the voices' SPU RAM reads and the interrupt (psx-spx
 * "SPU Interrupt"), the ADSR envelope and the volume sweeps (psx-spx "SPU
 * Volume and ADSR Generator").
 *
 * A voice plays one 16-byte block at a time: a shift/filter byte, a flag byte
 * and 28 4-bit samples. Its pitch counter steps by the pitch each 44.1 kHz
 * sample; bits 12 and up select the newest sample of the block, bits 4-11 the
 * interpolation phase. When the counter passes the block's last sample the
 * voice moves on to the next block, or, at a loop end flag, to the repeat
 * address. Like the hardware (psx-spx "SPU Internal State Machine"), every
 * voice keeps reading SPU RAM each sample, playing or not: the block's header
 * word and the data word it is in.
 */

#include <string.h>

#include "spu_internal.h"

/* ---- envelope and sweep rates ---- */

/* One envelope/sweep step at `level` (psx-spx "Envelope Operation"): the step
 * added and the counter increment. `rate` is shift << 2 | step (7 bits);
 * `invert` negates the step (decreasing, or a sweep's negative phase);
 * `noStep` is the rate whose all-ones bits never step (0x7F, or 0x7C for the
 * decay and release rates, which have no step bits). */
static inline uint32_t rateInc(int rate, int expIncHigh, int noStep) {
    int shift = rate >> 2;
    uint32_t inc = shift < 11 ? 0x8000u : (shift < 27 ? 0x8000u >> (shift - 11) : 0u);
    if (expIncHigh) {
        if (shift >= 11) {
            inc >>= 2;
        } else if (shift == 10) {
            inc >>= 1;
        }
    }
    if (inc == 0 && rate != noStep) {
        inc = 1;
    }
    return inc;
}

static inline int32_t rateDelta(int rate, int invert, int decrease, int exponential, int32_t level) {
    int shift = rate >> 2;
    int32_t s = 7 - (rate & 3);
    if (invert) {
        s = ~s; /* +7..+4 -> -8..-5 */
    }
    if (shift < 11) {
        s *= 1 << (11 - shift);
    }
    if (exponential) {
        if (decrease) {
            s = (s * level) >> 15;
        } else if (level > 0x6000) {
            if (shift < 10) {
                s >>= 2;
            } else if (shift == 10) {
                s >>= 1;
            }
        }
    }
    return s;
}

void spuEnvelopeClock(SpuVoice* v, const SpuVoiceRegs* r) {
    uint16_t a1 = r->m8_adsr1;
    uint16_t a2 = r->mA_adsr2;
    int rate;
    int decrease;
    int exponential;
    int noStep = 0x7F;

    if (v->phase == ENV_ATTACK && v->level >= 0x7FFF) {
        v->phase = ENV_DECAY;
    }
    switch (v->phase) {
    case ENV_ATTACK:
        rate = (a1 >> 8) & 0x7F;
        decrease = 0;
        exponential = a1 >> 15;
        break;
    case ENV_DECAY:
        rate = ((a1 >> 4) & 0xF) << 2;
        decrease = 1;
        exponential = 1;
        noStep = 0x7C;
        break;
    case ENV_SUSTAIN:
        rate = (a2 >> 6) & 0x7F;
        decrease = (a2 >> 14) & 1;
        exponential = a2 >> 15;
        break;
    default:
        rate = (a2 & 0x1F) << 2;
        decrease = 1;
        exponential = (a2 >> 5) & 1;
        noStep = 0x7C;
        break;
    }
    uint32_t inc = rateInc(rate, exponential && !decrease && v->level > 0x6000, noStep);
    v->divider += inc;
    if (!(v->divider & 0x8000)) {
        return;
    }
    v->divider = 0;
    v->level += rateDelta(rate, decrease, decrease, exponential, v->level);
    if (v->level > 0x7FFF) {
        v->level = 0x7FFF;
    } else if (v->level < 0) {
        v->level = 0;
    }
    if (v->phase == ENV_DECAY && v->level < (((a1 & 0xF) + 1) << 11)) {
        v->phase = ENV_SUSTAIN;
    }
}

void spuSweepClockSlow(SpuSweep* s, uint16_t reg) {
    int exponential = (reg >> 14) & 1;
    int decrease = (reg >> 13) & 1;
    int negative = (reg >> 12) & 1;
    int rate = reg & 0x7F;

    uint32_t inc = rateInc(rate, exponential && !decrease && s->level > 0x6000, 0x7F);
    s->divider += inc;
    if (!(s->divider & 0x8000)) {
        return;
    }
    s->divider = 0;
    /* A negative phase inverts the step (psx-spx). */
    s->level += rateDelta(rate, decrease ^ negative, decrease, exponential, s->level);
    if (!decrease) {
        s->level = spuClamp16(s->level);
    } else if (negative) {
        s->level = s->level > 0 ? 0 : s->level < -0x8000 ? -0x8000 : s->level;
    } else if (s->level < 0) {
        s->level = 0;
    }
}

/* A volume register's level for this sample, then one sweep clock. */
void spuSweepClock(SpuSweep* s, uint16_t reg) {
    spuSweepClockInline(s, reg);
}

/* The envelope to release (psx-spx "KOFF"). */
static void release(SpuVoice* v) {
    if (v->phase != ENV_RELEASE) {
        v->phase = ENV_RELEASE;
        v->divider = 0;
    }
}

/* ---- ADPCM ---- */

/* psx-spx "SPU ADPCM Samples" ("reportedly same as for CD-XA") and "CDROM XA
 * Audio ADPCM Compression" ("Pos/neg Tables"): filters 0-4. */
static const int8_t filterPos[16] = {0, 60, 115, 98, 122};
static const int8_t filterNeg[16] = {0, 0, -52, -55, -60};

/* Decode this block's samples up to and including sample `n` (the hardware
 * reads one data word, four samples, at a time). psx-spx "CDROM XA Audio
 * ADPCM Compression" decode_28_nibbles: the nibble shifted to the top of 16
 * bits, shifted right by the shift (13-15 act as 9, "XA-ADPCM Header Bytes"),
 * plus the prediction from the last two samples, saturated. The prediction
 * is by default the measured one, each product shifted on its own (both
 * PCSX-Redux and Beetle PSX, workloads E1/E1R); psx-spx's single rounded
 * shift with SPU_MEASURED_ARITHMETIC 0 (spu.h). */
static void decode(SpuVoice* v, int n) {
    int d = v->decoded;
    if (d > n) {
        return;
    }
    int shift = v->header & 0xF;
    int filter = v->header >> 4;
    int32_t f0 = filterPos[filter];
    int32_t f1 = filterNeg[filter];
    uint32_t addr = v->addr + 1;
    int32_t h0 = v->history[0];
    int32_t h1 = v->history[1];
    int16_t* win = v->window + 3;

    if (shift > 12) {
        shift = 9;
    }
    uint16_t word = spu.ram[(addr + (uint32_t)(d >> 2)) & SPU_ADDR_MASK];
    if (f0 == 0 && f1 == 0) {
        for (;;) {
            int nibble = (word >> ((d & 3) * 4)) & 0xF;
            int16_t s = (int16_t)((int16_t)(nibble << 12) >> shift);
            h1 = h0;
            h0 = s;
            win[d] = s;
            if (++d > n) {
                break;
            }
            if ((d & 3) == 0) {
                word = spu.ram[(addr + (uint32_t)(d >> 2)) & SPU_ADDR_MASK];
            }
        }
    } else if (f1 == 0) {
        for (;;) {
            int nibble = (word >> ((d & 3) * 4)) & 0xF;
            int32_t s = (int16_t)(nibble << 12) >> shift;
#if SPU_MEASURED_ARITHMETIC
            s += (h0 * f0) >> 6;
#else
            s += (h0 * f0 + 32) >> 6;
#endif
            s = spuClamp16(s);
            h1 = h0;
            h0 = s;
            win[d] = (int16_t)s;
            if (++d > n) {
                break;
            }
            if ((d & 3) == 0) {
                word = spu.ram[(addr + (uint32_t)(d >> 2)) & SPU_ADDR_MASK];
            }
        }
    } else {
        for (;;) {
            int nibble = (word >> ((d & 3) * 4)) & 0xF;
            int32_t s = (int16_t)(nibble << 12) >> shift;
#if SPU_MEASURED_ARITHMETIC
            s += ((h0 * f0) >> 6) + ((h1 * f1) >> 6);
#else
            s += (h0 * f0 + h1 * f1 + 32) >> 6;
#endif
            s = spuClamp16(s);
            h1 = h0;
            h0 = s;
            win[d] = (int16_t)s;
            if (++d > n) {
                break;
            }
            if ((d & 3) == 0) {
                word = spu.ram[(addr + (uint32_t)(d >> 2)) & SPU_ADDR_MASK];
            }
        }
    }
    v->history[0] = (int16_t)h0;
    v->history[1] = (int16_t)h1;
    v->decoded = (uint8_t)d;
}

/* Start playing the block at v->addr: its header, and a loop start flag
 * copies its address to the repeat address (psx-spx "LSAX"), unless the game
 * wrote the repeat address since the key on: then that address stays.
 * Measured with PCSX-Redux and Beetle PSX as black boxes (workloads E3 and
 * E3R: a repeat address written after key on survives later loop start
 * flags; one written before key on gives way to them; one written before key
 * on with no loop start flag in the sample is where the sample loops, as
 * psx-spx "LSAX" describes, on Beetle). */
static void enterBlock(SpuVoice* v) {
    uint16_t h = spu.ram[v->addr & SPU_ADDR_MASK];

    v->header = (uint8_t)h;
    v->decoded = 0;
    if ((h & 0x400) && !v->loopWritten) {
        v->loopAddr = v->addr;
    }
}

/* The counter passed the block's last sample: the next block, or at a loop
 * end flag the repeat address, setting ENDX; "End+Mute" (code 1) also
 * releases the voice with ENVX 0 (psx-spx "Flag Bits"). */
static void leaveBlock(int i) {
    SpuVoice* v = &spu.voices[i];
    uint16_t flags = spu.ram[v->addr & SPU_ADDR_MASK] >> 8;

    if (v->decoded < SPU_BLOCK_SAMPLES) {
        decode(v, SPU_BLOCK_SAMPLES - 1);
    }
    for (int k = 0; k < 3; k++) {
        v->window[k] = v->window[SPU_BLOCK_SAMPLES + k];
    }
    if (flags & 1) {
        spu.endx |= 1u << i;
        v->addr = v->loopAddr;
        if (!(flags & 2)) {
            release(v);
            v->level = 0;
        }
    } else {
        v->addr = (v->addr + 8) & SPU_ADDR_MASK;
    }
    enterBlock(v);
}

/* ---- per sample ---- */

/* psx-spx "4-Point Gaussian Interpolation": the four most recent samples
 * weighed by the table at the counter's phase. By default the products are
 * summed and shifted once, as both instruments measure; psx-spx shifts each
 * product (SPU_MEASURED_ARITHMETIC 0, spu.h). */
static int32_t interpolate(const SpuVoice* v) {
    int n = (int)(v->counter >> 12);
    int g = (v->counter >> 4) & 0xFF;
    const int16_t* w = &v->window[n]; /* oldest, older, old, new */

#if SPU_MEASURED_ARITHMETIC
    return (spuGauss[0x0FF - g] * w[0] + spuGauss[0x1FF - g] * w[1] + spuGauss[0x100 + g] * w[2] +
            spuGauss[g] * w[3]) >> 15;
#else
    return ((spuGauss[0x0FF - g] * w[0]) >> 15) + ((spuGauss[0x1FF - g] * w[1]) >> 15) +
           ((spuGauss[0x100 + g] * w[2]) >> 15) + ((spuGauss[g] * w[3]) >> 15);
#endif
}

int32_t spuVoiceSample(int i) {
    SpuVoice* v = &spu.voices[i];
    int n = (int)(v->counter >> 12);

    /* This sample's reads: the block's header word and the data word of
     * the newest sample (psx-spx "SPU Internal State Machine", "Voice
     * Interrupt"). */
    spuCheckIrq(v->addr);
    spuCheckIrq((v->addr + 1 + (n >> 2)) & SPU_ADDR_MASK);
    if (v->decoded <= n) {
        decode(v, n);
    }
    if (v->level == 0) {
        v->out = 0;
        return 0;
    }
    int32_t x;
    if ((spu.regs.m194_noise[i >> 4] >> (i & 15)) & 1) {
        x = (int16_t)spu.noise;
    } else {
        x = interpolate(v);
    }
    v->out = (x * v->level) >> 15;
    return v->out;
}

static void start(int i);

static inline void advanceVoice(int i, uint32_t fmMask, int spuOn) {
    SpuVoice* v = &spu.voices[i];
    const SpuVoiceRegs* r = &spu.regs.m0_voice[i];
    uint32_t step;

    if (v->keyOnIn > 0 && --v->keyOnIn == 0) {
        start(i);
    }
    step = r->m4_pitch;

    /* psx-spx "Pitch Counter": pitch modulation by the previous voice's
     * output, then the step clipped: to 3FFFh by default, as both instruments
     * measure; to psx-spx's 4000h with SPU_MEASURED_ARITHMETIC 0 (spu.h). */
    if (i > 0 && (fmMask & (1u << i))) {
        int32_t factor = spu.voices[i - 1].out + 0x8000;
        step = (uint32_t)(((int32_t)(int16_t)step * factor) >> 15) & 0xFFFF;
    }
    if (step > 0x3FFF) {
        step = SPU_MEASURED_ARITHMETIC ? 0x3FFF : 0x4000;
    }
    v->counter += step;
    if (v->counter >= SPU_BLOCK_SAMPLES << 12) {
        v->counter -= SPU_BLOCK_SAMPLES << 12;
        leaveBlock(i);
    }

    spuEnvelopeClock(v, r);
    spuSweepClockInline(&v->volume[0], r->m0_volL);
    spuSweepClockInline(&v->volume[1], r->m2_volR);
    /* A key off from the driver path (core.c DRIVER_KEY_OFF_DELAY): the
     * voice plays on with its envelope through that many samples after the
     * first one after the latch, then releases, as the port did before this
     * rewrite (the settings menu's sound effects render the same). */
    if (v->keyOffIn >= 0 && v->keyOffIn-- == 0) {
        spuVoiceKeyOff(i);
    }
    /* ATTR bit 15 clear (psx-spx "SPU Enable"): the voices stop, released
     * with ENVX 0. Measured with Beetle PSX as a black box (workload E7: a
     * voice is silent and its ENVX 0 after the SPU is switched off and on
     * again); PCSX-Redux leaves the voices alone. */
    if (!spuOn) {
        release(v);
        v->level = 0;
    }
}

void spuVoiceAdvance(int i) {
    uint32_t fmMask = (uint32_t)spu.regs.m190_fm[0] | ((uint32_t)spu.regs.m190_fm[1] << 16);
    advanceVoice(i, fmMask, (spu.regs.m1AA_control & 0x8000) != 0);
}

int32_t spuVoicesStep(int32_t dry[2], int32_t wet[2], int splitCenter) {
    uint32_t fmMask = (uint32_t)spu.regs.m190_fm[0] | ((uint32_t)spu.regs.m190_fm[1] << 16);
    uint32_t noiseMask = (uint32_t)spu.regs.m194_noise[0] | ((uint32_t)spu.regs.m194_noise[1] << 16);
    uint32_t revMask = (uint32_t)spu.regs.m198_reverbOn[0] | ((uint32_t)spu.regs.m198_reverbOn[1] << 16);
    uint16_t cnt = spu.regs.m1AA_control;
    int irqOn = (cnt & 0x40) != 0;
    int spuOn = (cnt & 0x8000) != 0;
    int32_t dry0 = 0, dry1 = 0, wet0 = 0, wet1 = 0, center = 0;

    for (int i = 0; i < 24; i++) {
        SpuVoice* v = &spu.voices[i];
        int n = (int)(v->counter >> 12);
        uint32_t bit = 1u << i;

        if (irqOn && !spu.irq) {
            spuCheckIrqSlow(v->addr);
            if (!spu.irq) {
                spuCheckIrqSlow((v->addr + 1 + (n >> 2)) & SPU_ADDR_MASK);
            }
        }
        if (v->decoded <= n) {
            decode(v, n);
        }
        int32_t x;
        if (v->level == 0) {
            x = 0;
            v->out = 0;
        } else {
            int32_t s = (noiseMask & bit) ? (int16_t)spu.noise : interpolate(v);
            x = (s * v->level) >> 15;
            v->out = x;
        }
        if (x != 0) {
            int32_t l = (x * v->volume[0].level) >> 15;
            int32_t r = (x * v->volume[1].level) >> 15;
            dry0 += l;
            dry1 += r;
            if (revMask & bit) {
                wet0 += l;
                wet1 += r;
            }
            if (splitCenter && (l ^ r) >= 0) {
                center += l < 0 ? (l > r ? l : r) : (l < r ? l : r);
            }
        }
        advanceVoice(i, fmMask, spuOn);
    }
    dry[0] = dry0;
    dry[1] = dry1;
    wet[0] = wet0;
    wet[1] = wet1;
    return center;
}

static inline void fastReleaseDivider(SpuVoice* v, uint16_t adsr2, uint32_t frames) {
    int rate = (adsr2 & 0x1F) << 2;
    uint32_t inc = rateInc(rate, 0, 0x7C);
    if (inc == 0) {
        return;
    }
    if (v->divider < 0x8000u) {
        if (inc == 0x8000u) {
            v->divider = 0;
            return;
        }
        uint32_t rem = (0x8000u - v->divider + inc - 1u) / inc;
        if (frames < rem) {
            v->divider += frames * inc;
        } else {
            uint32_t period = (0x8000u + inc - 1u) / inc;
            v->divider = ((frames - rem) % period) * inc;
        }
        return;
    }
    for (uint32_t s = 0; s < frames; s++) {
        v->divider += inc;
        if (v->divider & 0x8000u) {
            v->divider = 0;
        }
    }
}

static inline void fastSilentFinish(SpuVoice* v, const SpuVoiceRegs* r, uint32_t frames) {
    uint16_t regL = r->m0_volL;
    uint16_t regR = r->m2_volR;
    if (!(regL & 0x8000)) {
        v->volume[0].level = (int16_t)(regL << 1);
    } else {
        for (uint32_t s = 0; s < frames; s++) {
            spuSweepClockSlow(&v->volume[0], regL);
        }
    }
    if (!(regR & 0x8000)) {
        v->volume[1].level = (int16_t)(regR << 1);
    } else {
        for (uint32_t s = 0; s < frames; s++) {
            spuSweepClockSlow(&v->volume[1], regR);
        }
    }
    if (v->keyOffIn >= 0) {
        v->keyOffIn = v->keyOffIn >= (int)frames ? v->keyOffIn - (int)frames : -1;
    }
}

void spuVoiceRunBlock(int i, uint32_t frames, uint32_t noiseMask, uint32_t fmMask, uint32_t revMask,
                      const int16_t* noiseBuf, const int32_t* fmIn, int32_t* fmOut, int32_t* capOut,
                      int32_t* dry0, int32_t* dry1, int32_t* wet0, int32_t* wet1) {
    SpuVoice* v = &spu.voices[i];
    const SpuVoiceRegs* r = &spu.regs.m0_voice[i];
    uint32_t bit = 1u << i;
    int isFm = i > 0 && (fmMask & bit) != 0;
    int isNoise = (noiseMask & bit) != 0;
    int isRev = (revMask & bit) != 0;
    uint32_t maxStep = SPU_MEASURED_ARITHMETIC ? 0x3FFFu : 0x4000u;
    uint32_t constStep = r->m4_pitch;
    if (constStep > maxStep) {
        constStep = maxStep;
    }

    /* Fast path for silent released voices with no pending key-on or FM. */
    if (v->level == 0 && v->phase == ENV_RELEASE && v->keyOnIn == 0 && !isFm) {
        if (constStep == 0 && v->decoded > (int)(v->counter >> 12)) {
            v->out = 0;
            if (fmOut) memset(fmOut, 0, frames * sizeof(int32_t));
            if (capOut) memset(capOut, 0, frames * sizeof(int32_t));
            fastReleaseDivider(v, r->mA_adsr2, frames);
            fastSilentFinish(v, r, frames);
            return;
        }
        if (constStep > 0 && v->addr == v->loopAddr && v->history[0] == 0 && v->history[1] == 0) {
            uint32_t a = v->addr & SPU_ADDR_MASK;
            uint16_t h = spu.ram[a];
            if ((h & 0x0100) != 0 && v->header == (uint8_t)h && a + 7 <= SPU_ADDR_MASK &&
                (spu.ram[a + 1] | spu.ram[a + 2] | spu.ram[a + 3] | spu.ram[a + 4] |
                 spu.ram[a + 5] | spu.ram[a + 6] | spu.ram[a + 7]) == 0) {
                uint32_t wany = 0;
                for (int k = 0; k < 3 + SPU_BLOCK_SAMPLES; k++) {
                    wany |= (uint16_t)v->window[k];
                }
                if (wany == 0) {
                    const uint32_t blockSpan = SPU_BLOCK_SAMPLES << 12;
                    uint64_t total = (uint64_t)v->counter + (uint64_t)frames * constStep;
                    uint32_t wraps = (uint32_t)(total / blockSpan);
                    uint32_t newCounter = (uint32_t)(total % blockSpan);
                    uint32_t prevCounter = newCounter >= constStep ? newCounter - constStep
                                                                   : newCounter + blockSpan - constStep;
                    if (wraps > 0) {
                        spu.endx |= bit;
                        v->decoded = (newCounter < constStep) ? 0 : (uint8_t)((prevCounter >> 12) + 1);
                    } else {
                        uint8_t wd = (uint8_t)((prevCounter >> 12) + 1);
                        if (wd > v->decoded) {
                            v->decoded = wd;
                        }
                    }
                    v->counter = newCounter;
                    v->out = 0;
                    if (fmOut) memset(fmOut, 0, frames * sizeof(int32_t));
                    if (capOut) memset(capOut, 0, frames * sizeof(int32_t));
                    fastReleaseDivider(v, r->mA_adsr2, frames);
                    fastSilentFinish(v, r, frames);
                    return;
                }
            }
        }
    }

    uint16_t regL = r->m0_volL;
    uint16_t regR = r->m2_volR;
    int directL = !(regL & 0x8000);
    int directR = !(regR & 0x8000);
    int32_t directValL = (int16_t)(regL << 1);
    int32_t directValR = (int16_t)(regR << 1);
    int sustainHold = ((r->mA_adsr2 >> 6) & 0x7F) == 0x7F;
    uint16_t rawPitch = r->m4_pitch;

    for (uint32_t s = 0; s < frames; s++) {
        int n = (int)(v->counter >> 12);
        if (v->decoded <= n) {
            if (!isFm && v->keyOnIn == 0) {
                uint64_t endC = (uint64_t)v->counter + (uint64_t)(frames - 1u - s) * constStep;
                int targetN = endC >= (SPU_BLOCK_SAMPLES << 12) ? (SPU_BLOCK_SAMPLES - 1) : (int)(endC >> 12);
                decode(v, targetN);
            } else {
                decode(v, n);
            }
        }
        int32_t x;
        if (v->level == 0) {
            x = 0;
            v->out = 0;
        } else {
            int32_t samp = isNoise ? noiseBuf[s] : interpolate(v);
            x = (samp * v->level) >> 15;
            v->out = x;
        }
        if (fmOut) fmOut[s] = x;
        if (capOut) capOut[s] = x;
        if (x != 0) {
            int32_t l = (x * v->volume[0].level) >> 15;
            int32_t rv = (x * v->volume[1].level) >> 15;
            dry0[s] += l;
            dry1[s] += rv;
            if (isRev) {
                wet0[s] += l;
                wet1[s] += rv;
            }
        }
        if (v->keyOnIn > 0 && --v->keyOnIn == 0) {
            start(i);
        }
        uint32_t step = constStep;
        if (isFm) {
            int32_t factor = fmIn[s] + 0x8000;
            step = (uint32_t)(((int32_t)(int16_t)rawPitch * factor) >> 15) & 0xFFFF;
            if (step > maxStep) {
                step = maxStep;
            }
        }
        v->counter += step;
        if (v->counter >= (SPU_BLOCK_SAMPLES << 12)) {
            v->counter -= (SPU_BLOCK_SAMPLES << 12);
            leaveBlock(i);
        }
        if (!(v->phase == ENV_SUSTAIN && sustainHold && v->divider < 0x8000u)) {
            spuEnvelopeClock(v, r);
        }
        if (directL) {
            v->volume[0].level = directValL;
        } else {
            spuSweepClockSlow(&v->volume[0], regL);
        }
        if (directR) {
            v->volume[1].level = directValR;
        } else {
            spuSweepClockSlow(&v->volume[1], regR);
        }
        if (v->keyOffIn >= 0 && v->keyOffIn-- == 0) {
            spuVoiceKeyOff(i);
        }
    }
}

/* psx-spx "KON", "SSA", "ENDX": the start address becomes the current
 * address, ENDX clears, and the envelope starts its attack from 0. The
 * counter starts at 0 with an empty interpolation history, or (measured,
 * SPU_MEASURED_KEY_ON) with the block's first four samples in the window. */
static void start(int i) {
    SpuVoice* v = &spu.voices[i];

    v->addr = ((uint32_t)spu.regs.m0_voice[i].m6_addr << 2) & SPU_ADDR_MASK;
    v->loopWritten = 0;
    v->counter = SPU_MEASURED_KEY_ON ? 3 << 12 : 0;
    v->history[0] = v->history[1] = 0;
    for (int k = 0; k < 3; k++) {
        v->window[k] = 0;
    }
    enterBlock(v);
    spu.endx &= ~(1u << i);
    v->phase = ENV_ATTACK;
    v->level = 0;
    v->divider = 0;
    if (v->keyOffAtStart) {
        v->keyOffAtStart = 0;
        release(v);
    }
}

/* The delay of a written key on (SPU_MEASURED_KEY_ON): the voice starts in
 * the advance of the fifth sample after the latch. */
#define KEY_ON_DELAY 5

void spuVoiceKeyOn(int i) {
    SpuVoice* v = &spu.voices[i];

    v->keyOffIn = -1; /* a key off from an earlier batch is older */
#if SPU_MEASURED_KEY_ON
    spu.endx &= ~(1u << i);
    v->keyOnIn = KEY_ON_DELAY;
    v->keyOffAtStart = 0;
#else
    start(i);
#endif
}

/* A key off written to the voice (psx-spx "KOFF": release from any phase).
 * While a measured key on waits (SPU_MEASURED_KEY_ON): one written with the
 * key on is dropped, a later one releases the voice as it starts (Beetle
 * PSX, workload E6). */
void spuVoiceKeyOff(int i) {
    SpuVoice* v = &spu.voices[i];

    if (v->keyOnIn == KEY_ON_DELAY) {
        return; /* written with the key on (measured: dropped) */
    }
    if (v->keyOnIn > 0) {
        v->keyOffAtStart = 1;
        return;
    }
    release(v);
}
