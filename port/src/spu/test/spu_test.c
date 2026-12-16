/*
 * Unit tests of the SPU core (port/src/spu) and the XA decoder
 * (port/src/cd/xa.c) against psx-spx's numbers. Build and run:
 *
 *   sh port/src/spu/test/build.sh && build/pc/spu-test/spu_test
 *
 * Expected values are worked out from psx-spx's formulas in the comments,
 * not taken from the code under test, or measured with PCSX-Redux and Beetle
 * PSX as black boxes where a comment says so (workloads under
 * work/clean-room/measure/spu); testCdImpulse's are measured (see there).
 * Where the arithmetic switch SPU_MEASURED_ARITHMETIC (spu.h) matters, both
 * expectations are given.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "spu/spu_internal.h"
#include "spu/binaural.h"
#include "cd/cd_internal.h"

static SpuRegs regs;
static int failures;
static int checks;

#include "test/check.h"

/* ---- stubs for what the core calls outside itself ---- */

static uint8_t mix[4] = {0x80, 0, 0x80, 0};

void cdGetAudioMix(uint8_t atv[4]) {
    memcpy(atv, mix, 4);
}

void spuCdSubmit(const int16_t* lr, int frames, int rate) {
    spuCdQueue(lr, frames, rate);
}

void cdSwapBytes(void* a, void* b, size_t n) {
    unsigned char* x = a; unsigned char* y = b;
    for (size_t i = 0; i < n; i++) { unsigned char t = x[i]; x[i] = y[i]; y[i] = t; }
}

/* ---- helpers ---- */

static void reset(void) {
    spuReset(&regs);
    spuCdReset();
    regs.m1AA_control = 0xC000; /* on, unmuted */
    regs.m1AC_transferCtrl = 4;
    spuLatch(&regs);
}

/* An ADPCM block: header (shift | filter << 4), flags, 28 nibbles. */
static void putBlock(uint32_t addr, int shift, int filter, int flags, const int8_t nibbles[28]) {
    uint8_t b[16] = {(uint8_t)(shift | filter << 4), (uint8_t)flags};
    for (int i = 0; i < 28; i++) {
        b[2 + i / 2] |= (uint8_t)((nibbles[i] & 0xF) << (4 * (i & 1)));
    }
    spuRamWrite(addr, b, 16);
}

static void putConstBlock(uint32_t addr, int nibble, int flags) {
    int8_t n[28];
    memset(n, nibble, sizeof(n));
    putBlock(addr, 0, 0, flags, n);
}

static void run(uint32_t samples) {
    spuRun(NULL, samples);
}

/* Samples from the latch that sees a key on until the voice starts with the
 * next sample, and samples of the first block already in the interpolation
 * window at the start (SPU_MEASURED_KEY_ON, spu.h): 4 and 3 by default, as
 * measured on Beetle PSX (workloads E1, E2: the voice starts in the fifth
 * sample after the write); 0 and 0 with the switch 0 (psx-spx "Unstable and
 * Delayed I/O": a written value acts within one 44.1 kHz cycle). After
 * keyOn() both settings behave alike, sample for sample, apart from those
 * first samples. */
#define KEY_ON_LATENCY (SPU_MEASURED_KEY_ON ? 4 : 0)
#define START_SAMPLES (SPU_MEASURED_KEY_ON ? 3 : 0)
#define FIRST_BLOCK (SPU_BLOCK_SAMPLES - START_SAMPLES) /* samples until the second block at pitch 1000h */

/* Key on `mask` (direct writes) and run until the voices have started. */
static void keyOnMask(uint32_t mask) {
    regs.m188_keyOn[0] = (uint16_t)mask;
    regs.m188_keyOn[1] = (uint16_t)(mask >> 16);
    spuLatch(&regs);
    run(KEY_ON_LATENCY);
}

static void keyOn(int voice) {
    keyOnMask(1u << voice);
}

/* ---- tests ---- */

/* psx-spx "4-Point Gaussian Interpolation": each four taps sum to
 * 0x7F7F..0x7F81; the ends of the table. */
static void testGaussTable(void) {
    for (int i = 0; i < 256; i++) {
        int sum = spuGauss[i] + spuGauss[0xFF - i] + spuGauss[0x100 + i] + spuGauss[0x1FF - i];
        EXPECTF(sum >= 0x7F7F && sum <= 0x7F81, "tap sum at %d = %#x", i, sum);
    }
    EXPECTF(spuGauss[0] == -1 && spuGauss[0x1FF] == 0x59B3 && spuGauss[0x100] == 0x1307, "table ends");
    /* The reverb FIR: centre tap 0x4000, the rest sum to 0x3FFE; zigzag
     * tables (psx-spx: their sums are all close to 0x7400). */
    int fir = 0;
    for (int i = 0; i < 39; i++) {
        fir += spuReverbFir[i];
    }
    EXPECTF(spuReverbFir[19] == 0x4000 && fir == 0x7FFE, "reverb FIR sum %#x", fir);
    for (int t = 0; t < 7; t++) {
        int sum = 0;
        for (int i = 0; i < 29; i++) {
            sum += spuZigzag[t][i];
        }
        EXPECTF(sum > 0x73D0 && sum < 0x7420, "zigzag table %d sum %#x", t + 1, sum);
    }
}

/* Envelope clocks after key on until ENVX reaches 0x7FFF. */
static int attackSamples(uint16_t adsr1) {
    reset();
    putConstBlock(0x2000, 0, 7);
    regs.m0_voice[0].m6_addr = 0x2000 >> 3;
    regs.m0_voice[0].m4_pitch = 0x1000;
    regs.m0_voice[0].m8_adsr1 = adsr1;
    regs.m0_voice[0].mA_adsr2 = 0;
    keyOn(0);
    for (int n = 1; n < 1000000; n++) {
        run(1);
        if (spu.voices[0].level >= 0x7FFF) {
            return n;
        }
    }
    return -1;
}

/* psx-spx "Envelope Operation". */
static void testAttack(void) {
    int n;
    /* Linear, shift 11, step +7: +7 every sample: ceil(0x7FFF / 7) = 4681. */
    n = attackSamples(11 << 10 | 0 << 8);
    EXPECTF(n == 4681, "linear shift 11: %d samples", n);
    /* Linear, shift 13, step +4: +4 every 4 samples: ceil(0x7FFF / 4) * 4 = 32768. */
    n = attackSamples(13 << 10 | 3 << 8);
    EXPECTF(n == 32768, "linear shift 13 step 3: %d samples", n);
    /* Linear, shift 0, step +7: 7 << 11 = 14336 a sample: 3 samples. */
    n = attackSamples(0);
    EXPECTF(n == 3, "fastest: %d samples", n);
    /* Exponential, shift 8, step +7: 7 << 3 = 56 a sample while ENVX <= 0x6000
     * (439 samples to 24584), then 56 / 4 = 14: ceil((0x7FFF - 24584) / 14)
     * = 585 more. */
    n = attackSamples(0x8000 | 8 << 10);
    EXPECTF(n == 439 + 585, "exponential shift 8: %d samples", n);
}

/* psx-spx "Flag Bits": a block with loop start + end + repeat loops on
 * itself; end without repeat releases the voice with ENVX 0. Both set ENDX. */
static void testLoops(void) {
    reset();
    putConstBlock(0x2000, 3, 7); /* one-block loop */
    regs.m0_voice[0].m6_addr = 0x2000 >> 3;
    regs.m0_voice[0].m4_pitch = 0x1000;
    regs.m0_voice[0].m8_adsr1 = 0x00FF;       /* attack fastest, one slow decay step to 0x7FF7 */
    regs.m0_voice[0].mA_adsr2 = 0x7F << 6; /* sustain hold */
    keyOn(0);
    run(28 * 50);
    spuLatch(&regs);
    EXPECTF(spu.voices[0].level == 0x7FF7 && spu.voices[0].phase == ENV_SUSTAIN, "one-block loop keeps playing (%#x)", spu.voices[0].level);
    EXPECTF(regs.m19C_endx[0] & 1, "ENDX on loop end");
    EXPECTF(regs.m0_voice[0].mE_loopAddr == 0x2000 >> 3, "repeat address from the loop start flag (%#x)",
          regs.m0_voice[0].mE_loopAddr);

    reset();
    putConstBlock(0x2000, 3, 0);
    putConstBlock(0x2010, 3, 1); /* end + mute */
    regs.m0_voice[0].m6_addr = 0x2000 >> 3;
    regs.m0_voice[0].m4_pitch = 0x1000;
    regs.m0_voice[0].mA_adsr2 = 0x7F << 6;
    keyOn(0);
    run(28);
    EXPECTF(spu.voices[0].level > 0, "plays the first block");
    run(56);
    spuLatch(&regs);
    EXPECTF(spu.voices[0].level == 0 && spu.voices[0].phase == ENV_RELEASE, "one-shot end mutes");
    EXPECTF(regs.m19C_endx[0] & 1, "ENDX on one-shot end");
    keyOn(0);
    EXPECTF(!(regs.m19C_endx[0] & 1), "key on clears ENDX");
}

/* A voice playing `addr` at `pitch` with the given envelope registers. */
static void setVoice(int v, uint32_t addr, uint16_t pitch, uint16_t adsr1, uint16_t adsr2) {
    regs.m0_voice[v].m6_addr = (uint16_t)(addr >> 3);
    regs.m0_voice[v].m4_pitch = pitch;
    regs.m0_voice[v].m8_adsr1 = adsr1;
    regs.m0_voice[v].mA_adsr2 = adsr2;
}

/* psx-spx "CDROM XA Audio ADPCM Compression" decode_28_nibbles, which "SPU
 * ADPCM Samples" refers to. Shift 8, filter 2 (115, -52), nibbles 7, -8, 3,
 * 0, 5, -1: (n << 12) >> 8 plus the prediction:
 *   112; -128 + (112 * 115 + 32) >> 6 = -128 + 201 = 73;
 *   48 + (73 * 115 - 112 * 52 + 32) >> 6 = 48 + 40 = 88;
 *   0 + (88 * 115 - 73 * 52 + 32) >> 6 = 99  (each product >> 6: 158 - 60 = 98);
 *   80 + (99 * 115 - 88 * 52 + 32) >> 6 = 186  (measured: 184);
 *   -16 + (186 * 115 - 99 * 52 + 32) >> 6 = 238 (measured: 234).
 * Filters 5-15 act as filter 0 (measured with Beetle PSX as a black box,
 * workload E4) and shifts 13-15 as 9 (psx-spx "XA-ADPCM Header Bytes"). */
static void testAdpcmDecode(void) {
    static const int8_t nibbles[28] = {7, -8, 3, 0, 5, -1};
#if SPU_MEASURED_ARITHMETIC
    static const int16_t expect[6] = {112, 73, 88, 98, 184, 234};
#else
    static const int16_t expect[6] = {112, 73, 88, 99, 186, 238};
#endif
    reset();
    putBlock(0x2000, 8, 2, 0, nibbles);
    setVoice(0, 0x2000, 0x1000, 0x00FF, 0x7F << 6);
    keyOn(0);
    run(8); /* decodes at least the first six samples */
    int ok = 1;
    for (int i = 0; i < 6; i++) {
        ok &= spu.voices[0].window[3 + i] == expect[i];
    }
    EXPECTF(ok, "decoded %d %d %d %d %d %d", spu.voices[0].window[3], spu.voices[0].window[4], spu.voices[0].window[5],
          spu.voices[0].window[6], spu.voices[0].window[7], spu.voices[0].window[8]);

    /* Filter 5 with history: acts as filter 0; shift 13: (7 << 12) >> 9 = 56. */
    static const int8_t sevens[28] = {7, 7, 7, 7};
    reset();
    putBlock(0x2000, 13, 5, 0, sevens);
    setVoice(0, 0x2000, 0x1000, 0x00FF, 0x7F << 6);
    keyOn(0);
    run(8);
    EXPECTF(spu.voices[0].window[3] == 56 && spu.voices[0].window[4] == 56 && spu.voices[0].window[7] == 0,
          "filter 5 as 0, shift 13 as 9: %d %d %d", spu.voices[0].window[3], spu.voices[0].window[4],
          spu.voices[0].window[7]);
}

/* psx-spx "Pitch Counter" and "4-Point Gaussian Interpolation". A constant
 * 4096 (nibble 1, shift 0) at phase 0 gives taps 12C7h, 59B3h, 1307h, -1:
 * each product >> 15: 600 + 2870 + 608 - 1 = 4077 (summed first: 32640 *
 * 4096 >> 15 = 4080); after ENVX 7FFEh (written; an attack that never steps
 * holds it): 4076 (4079). The counter steps by the pitch; steps above 3FFFh
 * clip to 4000h (measured: 3FFFh). */
static void testPitchAndInterpolation(void) {
#if SPU_MEASURED_ARITHMETIC
    const int32_t dc = 4079;
    const uint32_t maxStep = 0x3FFF;
#else
    const int32_t dc = 4076;
    const uint32_t maxStep = 0x4000;
#endif
    reset();
    putConstBlock(0x2000, 1, 7);
    setVoice(0, 0x2000, 0x1000, 0x7F00, 0x7F << 6); /* attack never steps */
    keyOn(0);
    run(1);
    regs.m0_voice[0].mC_envx = 0x7FFE;
    spuLatch(&regs);
    run(40);
    EXPECTF(spu.voices[0].out == dc, "DC through the interpolation: %d", spu.voices[0].out);

    reset();
    putConstBlock(0x2000, 1, 7);
    setVoice(0, 0x2000, 0x0800, 0x7F00, 0x7F << 6);
    keyOn(0);
    run(5);
    EXPECTF(spu.voices[0].counter == (START_SAMPLES << 12) + 5 * 0x800, "half pitch: counter %#x", spu.voices[0].counter);
    run(51);
    EXPECTF(spu.voices[0].counter == START_SAMPLES << 12 && spu.voices[0].addr == 0x2000 >> 1,
          "56 half steps loop the one-block sample: %#x %#x", spu.voices[0].counter, spu.voices[0].addr);

    reset();
    putConstBlock(0x2000, 1, 7);
    setVoice(0, 0x2000, 0xFFFF, 0x7F00, 0x7F << 6);
    keyOn(0);
    run(1);
    EXPECTF(spu.voices[0].counter == (START_SAMPLES << 12) + maxStep, "pitch FFFFh: step %#x", spu.voices[0].counter);
}

/* psx-spx "Pitch Counter": the step is pitch * (VxOUTX(x - 1) + 8000h) >> 15,
 * the pitch sign-extended and the product cut to 16 bits. Voice 0 holds
 * 4076 (see above; 4079 measured arithmetic, the same step): voice 1 at
 * pitch 1000h steps 4096 * (8000h + 4076) >> 15 = 4605; at pitch 8000h,
 * -8000h * 36844 >> 15 = -36844, cut to 16 bits 28692, clipped. Measured on Beetle PSX as a black
 * box (workload E9): the modulator is the previous voice's output after its
 * envelope in the same sample, at six carrier pitches. */
static void testPitchModulation(void) {
    for (int glitch = 0; glitch < 2; glitch++) {
        reset();
        putConstBlock(0x2000, 1, 7);
        setVoice(0, 0x2000, 0x1000, 0x7F00, 0x7F << 6);
        setVoice(1, 0x2000, glitch ? 0x8000 : 0x1000, 0x7F00, 0x7F << 6);
        regs.m190_fm[0] = 2;
        keyOnMask(3);
        run(1);
        regs.m0_voice[0].mC_envx = 0x7FFE;
        spuLatch(&regs);
        run(40);
        uint32_t before = spu.voices[1].counter;
        run(1);
        uint32_t step = (spu.voices[1].counter + (SPU_BLOCK_SAMPLES << 12) - before) % (SPU_BLOCK_SAMPLES << 12);
        uint32_t expect = glitch ? (SPU_MEASURED_ARITHMETIC ? 0x3FFF : 0x4000) : 4605;
        EXPECTF(step == expect, "modulated step %u (pitch %#x)", step, glitch ? 0x8000 : 0x1000);
    }
}

/* psx-spx "Envelope Operation": decay and release. Exponential release,
 * shift 0: the step -8 << 11 times ENVX / 8000h halves the level each sample:
 * 7FFFh -> 3FFFh -> 1FFFh -> FFFh. Linear release shift 0: -4000h a sample.
 * Decay shift 0 to sustain level 3 (2000h): one exponential step from 7FFFh
 * to 3FFFh, a second to 1FFFh below 2000h, then sustain. */
static void testDecaySustainRelease(void) {
    reset();
    putConstBlock(0x2000, 1, 7);
    setVoice(0, 0x2000, 0x1000, 0x7F00, 0x0020); /* release exponential, shift 0 */
    keyOn(0);
    run(1);
    regs.m0_voice[0].mC_envx = 0x7FFF;
    spuLatch(&regs);
    regs.m18C_keyOff[0] = 1;
    spuLatch(&regs);
    int32_t seen[3];
    for (int i = 0; i < 3; i++) {
        run(1);
        seen[i] = spu.voices[0].level;
    }
    EXPECTF(seen[0] == 0x3FFF && seen[1] == 0x1FFF && seen[2] == 0xFFF, "exponential release %x %x %x", seen[0], seen[1],
          seen[2]);

    reset();
    putConstBlock(0x2000, 1, 7);
    setVoice(0, 0x2000, 0x1000, 0x7F00, 0x0000); /* release linear, shift 0 */
    keyOn(0);
    run(1);
    regs.m0_voice[0].mC_envx = 0x7FF7;
    spuLatch(&regs);
    regs.m18C_keyOff[0] = 1;
    spuLatch(&regs);
    run(1);
    seen[0] = spu.voices[0].level;
    run(1);
    seen[1] = spu.voices[0].level;
    EXPECTF(seen[0] == 0x3FF7 && seen[1] == 0, "linear release %x %x", seen[0], seen[1]);

    reset();
    putConstBlock(0x2000, 1, 7);
    setVoice(0, 0x2000, 0x1000, 0x0003, 0x7F << 6); /* attack fastest, decay shift 0, sustain level 3 */
    keyOn(0);
    run(3);
    EXPECTF(spu.voices[0].level == 0x7FFF && spu.voices[0].phase == ENV_ATTACK, "attack done (%x)", spu.voices[0].level);
    run(1);
    EXPECTF(spu.voices[0].level == 0x3FFF && spu.voices[0].phase == ENV_DECAY, "first decay step (%x)",
          spu.voices[0].level);
    run(1);
    EXPECTF(spu.voices[0].level == 0x1FFF && spu.voices[0].phase == ENV_SUSTAIN, "below the sustain level (%x)",
          spu.voices[0].level);
}

/* Key off timing. Direct writes (spuLatch): the release starts with the first
 * sample after the latch (psx-spx "Unstable and Delayed I/O"; measured, workload
 * E2: Beetle PSX releases from the next sample period, PCSX-Redux 0.75
 * samples after the write). A key on and a key off in one direct latch: the
 * voice starts and releases from ENVX 0, silent. The driver path
 * (spuLatchDriver) keeps the key off DRIVER_KEY_OFF_DELAY (10) samples. */
static void testKeyOffTiming(void) {
    reset();
    putConstBlock(0x2000, 1, 7);
    setVoice(0, 0x2000, 0x1000, 0x00FF, 0x7F << 6);
    keyOn(0);
    run(20);
    regs.m18C_keyOff[0] = 1;
    spuLatch(&regs);
    EXPECTF(spu.voices[0].phase == ENV_RELEASE, "direct key off acts at the latch");

    reset();
    putConstBlock(0x2000, 1, 7);
    setVoice(0, 0x2000, 0x1000, 0x00FF, 0x7F << 6);
    regs.m188_keyOn[0] = 1;
    regs.m18C_keyOff[0] = 1;
    spuLatch(&regs);
    run(20);
#if SPU_MEASURED_KEY_ON
    /* Beetle PSX drops a key off written with the key on (workload E6). */
    EXPECTF(spu.voices[0].level == 0x7FFF, "key on and off together (direct): plays (%x)", spu.voices[0].level);
#else
    EXPECTF(spu.voices[0].level == 0, "key on and off together (direct): silent (%x)", spu.voices[0].level);
#endif

    /* The driver path: the voice plays on through the 10 samples after the
     * first one after the latch, and releases at the end of the 11th. */
    reset();
    putConstBlock(0x2000, 1, 7);
    setVoice(0, 0x2000, 0x1000, 0x00FF, 0x7F << 6);
    regs.m188_keyOn[0] = 1;
    regs.m18C_keyOff[0] = 1;
    spuLatchDriver(&regs);
    run(10);
    EXPECTF(spu.voices[0].phase != ENV_RELEASE, "driver key off waits");
    run(1);
    EXPECTF(spu.voices[0].phase == ENV_RELEASE, "driver key off after the delay");
}

/* Repeat addresses (psx-spx "LSAX"; measured with PCSX-Redux and Beetle PSX as
 * black boxes, workloads E3 and E3R). Blocks at 2000h (loop start), 2010h,
 * 2020h (loop start), 2030h (end + repeat); a silent loop at 3000h. */
static void putFourBlocks(int start0, int start2) {
    putConstBlock(0x2000, 1, start0 ? 4 : 0);
    putConstBlock(0x2010, 2, 0);
    putConstBlock(0x2020, 3, start2 ? 4 : 0);
    putConstBlock(0x2030, 4, 3);
    putConstBlock(0x3000, 0, 7);
}

static void testRepeatAddress(void) {
    /* The voice address walks the blocks and loops to the last loop start. */
    reset();
    putFourBlocks(1, 1);
    setVoice(0, 0x2000, 0x1000, 0x00FF, 0x7F << 6);
    keyOn(0);
    run(1);
    EXPECTF(spu.voices[0].addr == 0x2000 >> 1 && spu.voices[0].loopAddr == 0x2000 >> 1, "key on: block 0");
    run(FIRST_BLOCK - 1);
    EXPECTF(spu.voices[0].addr == 0x2010 >> 1, "block 1 (%#x)", spu.voices[0].addr << 1);
    run(28);
    EXPECTF(spu.voices[0].addr == 0x2020 >> 1 && spu.voices[0].loopAddr == 0x2020 >> 1, "block 2 sets the repeat address");
    run(56);
    EXPECTF(spu.voices[0].addr == 0x2020 >> 1 && (spu.endx & 1), "loops to block 2, ENDX (%#x)",
          spu.voices[0].addr << 1);

    /* Written after key on: kept over the loop start flag of block 2. */
    reset();
    putFourBlocks(1, 1);
    setVoice(0, 0x2000, 0x1000, 0x00FF, 0x7F << 6);
    keyOn(0);
    run(10);
    regs.m0_voice[0].mE_loopAddr = 0x3000 >> 3;
    spuLatch(&regs);
    run(112 - START_SAMPLES);
    EXPECTF(spu.voices[0].addr == 0x3000 >> 1, "written repeat address survives (%#x)", spu.voices[0].addr << 1);
    spuLatch(&regs);
    EXPECTF(regs.m0_voice[0].mE_loopAddr == 0x3000 >> 3, "and reads back");

    /* Written before key on: the loop start flags replace it. */
    reset();
    putFourBlocks(1, 1);
    setVoice(0, 0x2000, 0x1000, 0x00FF, 0x7F << 6);
    regs.m0_voice[0].mE_loopAddr = 0x3000 >> 3;
    keyOn(0);
    run(112 - START_SAMPLES);
    EXPECTF(spu.voices[0].addr == 0x2020 >> 1, "loop start flags win before key on (%#x)", spu.voices[0].addr << 1);

    /* Written before key on, no loop start flag: where the sample loops. */
    reset();
    putFourBlocks(0, 0);
    setVoice(0, 0x2000, 0x1000, 0x00FF, 0x7F << 6);
    regs.m0_voice[0].mE_loopAddr = 0x3000 >> 3;
    keyOn(0);
    run(112 - START_SAMPLES);
    EXPECTF(spu.voices[0].addr == 0x3000 >> 1, "one-shot redirected (%#x)", spu.voices[0].addr << 1);
}

/* psx-spx "SPU Interrupt": a voice reading the IRQ address raises the
 * interrupt once until acknowledged (ATTR bit 6 cleared); so do capture
 * writes when SPU RAM control bits 2-3 are not both zero. */
static void testIrq(void) {
    reset();
    putFourBlocks(1, 1);
    setVoice(0, 0x2000, 0x1000, 0x00FF, 0x7F << 6);
    regs.m1A4_irqAddr = 0x2020 >> 3;
    regs.m1AA_control |= 0x40;
    keyOn(0);
    EXPECTF(spuRun(NULL, 55 - START_SAMPLES) == 0, "not before block 2");
    EXPECTF(spuRun(NULL, 2) == 1, "voice reads block 2's header");
    spuLatch(&regs);
    EXPECTF(regs.m1AE_status & 0x40, "SPUSTAT bit 6");
    EXPECTF(spuRun(NULL, 200) == 0, "once until acknowledged");
    regs.m1AA_control &= ~0x40;
    spuLatch(&regs);
    spuLatch(&regs);
    EXPECTF(!(regs.m1AE_status & 0x40), "acknowledged");

    /* A capture write: voice 1's buffer, index 10. */
    reset();
    regs.m1A4_irqAddr = (0x800 + 2 * 10) >> 3;
    regs.m1AA_control |= 0x40;
    spuLatch(&regs);
    EXPECTF(spuRun(NULL, 8) == 0 && spuRun(NULL, 4) == 1, "capture write at index 8..11");
    reset();
    regs.m1AC_transferCtrl = 0;
    regs.m1A4_irqAddr = (0x800 + 2 * 10) >> 3;
    regs.m1AA_control |= 0x40;
    spuLatch(&regs);
    EXPECTF(spuRun(NULL, 20) == 0, "no capture IRQ with RAM control bits 2-3 zero");
}

/* psx-spx "SPU Memory layout", "STATX": voices 1 and 3 (counted from 0) after
 * their envelope go to 0x800 and 0xC00, one index for all four buffers, STATX
 * bit 11 for the half. Measured with Beetle PSX (workload E1): the second and
 * fourth voices are the captured ones. */
static void testCapture(void) {
    reset();
    putConstBlock(0x2000, 1, 7);
    setVoice(1, 0x2000, 0x1000, 0x7F00, 0x7F << 6);
    keyOnMask(2);
    run(1);
    regs.m0_voice[1].mC_envx = 0x7FFE;
    spuLatch(&regs);
    run(40);
    int16_t cap[4];
    spuRamRead(0x800 + 2 * 38, cap, 4);
    spuRamRead(0xC00 + 2 * 38, cap + 2, 4);
    EXPECTF(cap[1] == spu.voices[1].out && cap[2] == 0, "voice 1 captured at its index (%d, %d), voice 3 silent",
          cap[1], cap[2]);
    spuLatch(&regs);
    int half0 = (regs.m1AE_status >> 11) & 1;
    run(256);
    spuLatch(&regs);
    EXPECTF(((regs.m1AE_status >> 11) & 1) != half0, "STATX bit 11 changes every 256 samples");
}

/* ATTR (psx-spx "SPU Control and Status Register"): bit 14 clear mutes the
 * voices; bit 15 clear stops them, released with ENVX 0 (measured with Beetle
 * PSX as a black box, workload E7; PCSX-Redux leaves them). The voice sum
 * saturates to 16 bits before the main volume (E7: four voices at 7000h and
 * main volume 1000h give 7FFFh / 4 on Beetle). */
static void testControl(void) {
    int16_t out[2 * 64];
    reset();
    putConstBlock(0x2000, 7, 7);
    for (int v = 0; v < 4; v++) {
        setVoice(v, 0x2000, 0x1000, 0x00FF, 0x7F << 6);
        regs.m0_voice[v].m0_volL = regs.m0_voice[v].m2_volR = 0x3FFF;
    }
    regs.m180_mainVolL = regs.m182_mainVolR = 0x1000;
    regs.m188_keyOn[0] = 0xF;
    spuLatch(&regs);
    spuRun(out, 64);
    /* 7FFFh (saturated) * 2000h >> 15 = 1FFFh */
    EXPECTF(out[2 * 63] == 0x1FFF, "voice sum saturates before the main volume (%d)", out[2 * 63]);
    regs.m1AA_control &= ~0x4000;
    spuLatch(&regs);
    spuRun(out, 4);
    EXPECTF(out[2 * 3] == 0 && spu.voices[0].level != 0, "muted, still playing");
    regs.m1AA_control &= ~0x8000;
    spuLatch(&regs);
    run(1);
    regs.m1AA_control |= 0xC000;
    spuLatch(&regs);
    run(10);
    EXPECTF(spu.voices[0].level == 0 && spu.voices[0].phase == ENV_RELEASE, "switched off: released, ENVX 0");
}

/* psx-spx "SPU Noise Generator" with shift 11, step 5: the timer loses 5 a
 * sample and is reloaded with 20000h >> 11 = 40h when it goes below 0. From
 * 0 the level changes in samples 1, 13, 26, 39, 52, 65, 77. (Instruments
 * disagree: Beetle PSX changes every 16 or 8 samples, PCSX-Redux every 8,
 * workloads E5/E5R; psx-spx's formula is kept.) */
static void testNoiseCadence(void) {
    static const int expect[7] = {1, 13, 26, 39, 52, 65, 77};
    reset();
    regs.m1AA_control = 0xC000 | 0x2D << 8;
    spuLatch(&regs);
    int got[7];
    int n = 0;
    uint16_t last = spu.noise;
    for (int i = 1; i <= 80 && n < 7; i++) {
        run(1);
        if (spu.noise != last) {
            got[n++] = i;
            last = spu.noise;
        }
    }
    EXPECTF(n == 7 && memcmp(got, expect, sizeof(got)) == 0, "noise changes at %d %d %d .. %d", got[0], got[1], got[2],
          got[6]);
}

/* psx-spx "SPU Noise Generator", shift 15 step 4: a new bit every sample;
 * from 0 the parity (bits 15, 12, 11, 10 xor 1) shifts in ones: 1, 3, 7,
 * ... 0x7FF (bit 10 set), then 0xFFE. */
static void testNoise(void) {
    reset();
    regs.m1AA_control = 0xC000 | 0x3C << 8;
    spuLatch(&regs);
    uint16_t seen[12];
    for (int i = 0; i < 12; i++) {
        run(1);
        seen[i] = spu.noise;
    }
    EXPECTF(seen[0] == 1 && seen[1] == 3 && seen[9] == 0x3FF && seen[10] == 0x7FF && seen[11] == 0xFFE,
          "LFSR %x %x .. %x %x %x", seen[0], seen[1], seen[9], seen[10], seen[11]);
}

/* ENVX writes and the native driver's allowance for collapsed KON/KOFF. */
static void testLatch(void) {
    reset();
    putConstBlock(0x2000, 0, 7);
    regs.m0_voice[0].m6_addr = 0x2000 >> 3;
    regs.m0_voice[0].m4_pitch = 0x1000;
    regs.m0_voice[0].m8_adsr1 = 0x7F00; /* attack never steps */
    keyOn(0);
    run(10);
    EXPECTF(spu.voices[0].level == 0, "attack 0x7F holds");
    regs.m0_voice[0].mC_envx = 0x1234;
    spuLatch(&regs);
    EXPECTF(spu.voices[0].level == 0x1234, "ENVX write");
    run(1);
    spuLatch(&regs);
    EXPECTF(regs.m0_voice[0].mC_envx == 0x1234, "ENVX written back");
    /* Key on and off in one latch: the voice starts, then releases. */
    regs.m0_voice[0].m8_adsr1 = 0;
    regs.m188_keyOn[0] = 1;
    regs.m18C_keyOff[0] = 1;
    spuLatchDriver(&regs);
    EXPECTF(regs.m188_keyOn[0] == 0 && regs.m18C_keyOff[0] == 0, "key registers consumed");
    run(8);
    EXPECTF(spu.voices[0].phase != ENV_RELEASE && spu.voices[0].level > 0, "sounds before the key off");
    run(10);
    EXPECTF(spu.voices[0].phase == ENV_RELEASE, "key off after the delay");
}

/* Reverb: the work area is written only with SPUCNT bit 7, and only within
 * SPUESA..0x7FFFF; an impulse comes back after the configured delay. */
static void testReverb(void) {
    reset();
    putConstBlock(0x2000, 7, 7);
    regs.m0_voice[0].m6_addr = 0x2000 >> 3;
    regs.m0_voice[0].m4_pitch = 0x1000;
    regs.m0_voice[0].m0_volL = 0x3FFF;
    regs.m0_voice[0].m2_volR = 0x3FFF;
    regs.m0_voice[0].m8_adsr1 = 0x00FF;
    regs.m0_voice[0].mA_adsr2 = 0x7F << 6;
    regs.m198_reverbOn[0] = 1;
    regs.m180_mainVolL = regs.m182_mainVolR = 0x3FFF;
    regs.m1A2_revWorkAddr = (0x80000 - 0x1000) >> 3;
    /* An echo: the same-side reflection writes the input 0x80 halfwords
     * ahead, comb 1 reads it back at the current address (0x80 steps later),
     * and the all-pass stages with volume 0 only delay it: the wet signal is
     * the input, about 6 ms late. */
    uint16_t* r = regs.m1C0_reverb;
    memset(r, 0, 64);
    r[0] = r[1] = 1;        /* dAPF1, dAPF2: each all-pass stage delays 4 steps (volumes 0) */
    r[2] = 0x7FFF;          /* vIIR */
    r[3] = 0x7FFF;          /* vCOMB1 */
    r[10] = r[11] = 0x80 >> 2; /* mLSAME, mRSAME: 0x80 halfwords ahead */
    r[12] = r[13] = 0;      /* mLCOMB1 */
    r[26] = r[27] = 0x10 >> 2; /* mLAPF1 */
    r[28] = r[29] = 0x20 >> 2; /* mLAPF2 */
    r[30] = r[31] = 0x7FFF; /* vLIN, vRIN */
    keyOn(0);
    run(2000);
    spuLatch(&regs);
    int16_t below[0x800];
    spuRamRead(0x80000 - 0x2000, below, sizeof(below)); /* just below SPUESA */
    int written = 0;
    for (int i = 0; i < 0x800; i++) {
        written |= below[i] != 0;
    }
    EXPECTF(!written, "nothing written below the work area");
    int16_t area[0x800];
    spuRamRead(0x80000 - 0x1000, area, sizeof(area));
    int any = 0;
    for (int i = 0; i < 0x800; i++) {
        any |= area[i] != 0;
    }
    EXPECTF(!any, "reverb disabled (SPUCNT bit 7 off): no writes");
    regs.m1AA_control |= 0x80;
    regs.m184_revVolL = regs.m186_revVolR = 0x7FFF;
    spuLatch(&regs);
    int16_t out[2 * 4096];
    spuRun(out, 4096);
    spuRamRead(0x80000 - 0x1000, area, sizeof(area));
    any = 0;
    for (int i = 0; i < 0x800; i++) {
        any |= area[i] != 0;
    }
    EXPECTF(any, "reverb enabled: the work area is written");
    /* The dry voice alone: about 7 << 12 = 0x7000 times the window; the wet
     * part adds to it. */
    EXPECTF(out[2 * 4000] > 0x7000, "wet output adds (%d)", out[2 * 4000]);
}

/* One reverb step on chosen words (psx-spx "SPU Reverb Formula"), with
 * volumes of one half so that every product is exact: same side
 * [mLSAME] = ([dLSAME] * vWALL - [mLSAME-2]) * vIIR + [mLSAME-2] =
 * (1000h - 800h) / 2 + 800h = C00h; different side [mLDIFF] from [dRDIFF]
 * 4000h and [mLDIFF-2] 0: 1000h; comb 3000h / 2 = 1800h; all-pass 1:
 * 1800h - 400h / 2 = 1600h written, 1600h / 2 + 400h = F00h on; all-pass 2:
 * F00h - 200h / 2 = E00h written. The left side runs in one 44.1 kHz cycle
 * and the right in the other ("Notes"), so the left words land at the base
 * address or one after it. Work area at 70000h; offsets in halfwords. */
static void testReverbStep(void) {
    reset();
    uint16_t* r = regs.m1C0_reverb;
    memset(r, 0, 64);
    r[0] = r[1] = 0x100 / 4;              /* dAPF1, dAPF2 */
    r[2] = r[3] = r[7] = r[8] = r[9] = 0x4000; /* vIIR, vCOMB1, vWALL, vAPF1, vAPF2 */
    r[10] = 0x400 / 4;  r[11] = 0x440 / 4;  /* mLSAME, mRSAME */
    r[12] = 0xC00 / 4;  r[13] = 0xC40 / 4;  /* mLCOMB1, mRCOMB1 */
    r[16] = 0x800 / 4;  r[17] = 0x840 / 4;  /* dLSAME, dRSAME */
    r[18] = 0x480 / 4;  r[19] = 0x4C0 / 4;  /* mLDIFF, mRDIFF */
    r[24] = 0x880 / 4;  r[25] = 0x8C0 / 4;  /* dLDIFF, dRDIFF */
    r[26] = 0x600 / 4;  r[27] = 0x640 / 4;  /* mLAPF1, mRAPF1 */
    r[28] = 0x680 / 4;  r[29] = 0x6C0 / 4;  /* mLAPF2, mRAPF2 */
    regs.m1A2_revWorkAddr = 0x70000 >> 3;
    const uint32_t base = 0x70000;
    static const struct { uint32_t at; int16_t v; } words[] = {
        {0x800, 0x2000}, {0x801, 0x2000}, {0x3FF, 0x800}, {0x400, 0x800},
        {0x8C0, 0x4000}, {0x8C1, 0x4000}, {0xC00, 0x3000}, {0xC01, 0x3000},
        {0x500, 0x400}, {0x501, 0x400}, {0x580, 0x200}, {0x581, 0x200},
    };
    for (unsigned i = 0; i < sizeof(words) / sizeof(words[0]); i++) {
        spuRamWrite(base + 2 * words[i].at, &words[i].v, 2);
    }
    regs.m1AA_control |= 0x80;
    spuLatch(&regs);
    run(2);
    int16_t w[4][2];
    spuRamRead(base + 2 * 0x400, w[0], 4);
    spuRamRead(base + 2 * 0x480, w[1], 4);
    spuRamRead(base + 2 * 0x600, w[2], 4);
    spuRamRead(base + 2 * 0x680, w[3], 4);
    int k = w[1][0] == 0x1000 ? 0 : 1;
    EXPECTF(w[1][k] == 0x1000, "different side %x %x", w[1][0], w[1][1]);
    EXPECTF(w[0][k] == 0xC00, "same side %x", w[0][k]);
    EXPECTF(w[2][k] == 0x1600 && w[3][k] == 0xE00, "all-pass %x %x", w[2][k], w[3][k]);
}

/* XA: build a mono 4-bit sector of known nibbles and a stereo one. */
static void testXa(void) {
    static uint8_t sector[2352];
    static int16_t lr[18 * 8 * 28 * 2];
    int rate;

    memset(sector, 0, sizeof(sector));
    sector[16 + 2] = 0x64;
    sector[16 + 3] = 0x00; /* mono, 37800, 4-bit */
    for (int g = 0; g < 18; g++) {
        uint8_t* grp = sector + 24 + g * 128;
        for (int u = 0; u < 8; u++) {
            grp[4 + u] = 8; /* shift 8, filter 0 */
        }
        for (int j = 0; j < 28; j++) {
            /* unit u's nibble j: (u + j) & 7 */
            for (int u = 0; u < 8; u++) {
                grp[16 + j * 4 + (u >> 1)] |= (uint8_t)(((u + j) & 7) << (4 * (u & 1)));
            }
        }
    }
    int frames = xaDecodeSector(sector, lr, &rate);
    EXPECTF(frames == 18 * 8 * 28 && rate == 37800, "mono frames %d rate %d", frames, rate);
    /* Unit 3, sample 5: nibble (3 + 5) & 7 = 0 -> 0; unit 2 sample 4 = 6 << 12 >> 8 = 96. */
    EXPECTF(lr[2 * (3 * 28 + 5)] == 0 && lr[2 * (2 * 28 + 4)] == 96 && lr[2 * (2 * 28 + 4) + 1] == 96,
          "mono order: %d %d", lr[2 * (3 * 28 + 5)], lr[2 * (2 * 28 + 4)]);

    sector[16 + 3] = 0x05; /* stereo, 18900 */
    frames = xaDecodeSector(sector, lr, &rate);
    EXPECTF(frames == 18 * 4 * 28 && rate == 18900, "stereo frames %d rate %d", frames, rate);
    /* Frame 28 + 1 = unit 2 (left) and 3 (right), sample 1: (2 + 1) & 7 = 3,
     * (3 + 1) & 7 = 4. */
    EXPECTF(lr[2 * 29] == 3 << 4 && lr[2 * 29 + 1] == 4 << 4, "stereo L/R %d %d", lr[2 * 29], lr[2 * 29 + 1]);
}

/* XA sectors built from psx-spx's layout ("CDROM XA Audio ADPCM Compression"):
 * coding byte raw[16 + 3] (bits 0-1 == 1 stereo, bit 2 18.9 kHz, bits 4-5 == 1
 * 8-bit), 18 groups of 128 bytes from raw + 24, unit u's shift | filter << 4
 * at group[4 + u], data word j at group + 16 + 4 * j: 4-bit unit u in byte
 * u >> 1 (low nibble for even u), 8-bit unit u in byte u. */
static uint8_t xaRaw[2352];
static int16_t xaLr[18 * 8 * 28 * 2];

static void xaBlank(uint8_t coding) {
    memset(xaRaw, 0, sizeof(xaRaw));
    xaRaw[16 + 2] = 0x64;
    xaRaw[16 + 3] = coding;
}

static void xaHeader(int g, int u, int shift, int filter) {
    xaRaw[24 + g * 128 + 4 + u] = (uint8_t)(shift | filter << 4);
}

static void xaNibble(int g, int u, int j, int nibble) {
    uint8_t* b = xaRaw + 24 + g * 128 + 16 + j * 4 + (u >> 1);
    int at = 4 * (u & 1);
    *b = (uint8_t)((*b & ~(0xF << at)) | (nibble & 0xF) << at);
}

static int xaRun(int* rate) {
    return xaDecodeSector(xaRaw, xaLr, rate);
}

/* A 4-bit filter-0 sector (its samples don't depend on the history) whose
 * last two samples per channel are given: the decoder's history becomes
 * {last, before} per channel. Mono uses left's. Shift 0: nibble n -> n * 4096;
 * shift 1: n * 2048. */
static void xaPrime(int stereo, int shiftL, int beforeL, int lastL, int shiftR, int beforeR, int lastR) {
    int rate;
    xaBlank(stereo ? 0x01 : 0x00);
    int uL = stereo ? 6 : 7; /* the last unit of each channel in group 17 */
    xaHeader(17, uL, shiftL, 0);
    xaNibble(17, uL, 26, beforeL);
    xaNibble(17, uL, 27, lastL);
    if (stereo) {
        xaHeader(17, 7, shiftR, 0);
        xaNibble(17, 7, 26, beforeR);
        xaNibble(17, 7, 27, lastR);
    }
    xaRun(&rate);
}

static void testXaFormat(void) {
    int rate, frames, bad;

    /* 8-bit mono (0x10): 4 units per group, unit u at shift u, byte b ->
     * (int8_t)b * 256 >> u. Frame g * 112 + u * 28 + j, the same on both sides. */
    xaBlank(0x10);
    for (int g = 0; g < 18; g++) {
        for (int u = 0; u < 4; u++) {
            xaHeader(g, u, u, 0);
            for (int j = 0; j < 28; j++) xaRaw[24 + g * 128 + 16 + j * 4 + u] = (uint8_t)(g * 7 + u * 29 + j * 3 + 0x70);
        }
    }
    frames = xaRun(&rate);
    EXPECTF(frames == 18 * 4 * 28 && rate == 37800, "8-bit mono frames %d rate %d", frames, rate);
    bad = -1;
    for (int g = 0; g < 18 && bad < 0; g++) {
        for (int u = 0; u < 4 && bad < 0; u++) {
            for (int j = 0; j < 28; j++) {
                int f = g * 112 + u * 28 + j;
                int want = (int8_t)(uint8_t)(g * 7 + u * 29 + j * 3 + 0x70) * (256 >> u);
                if (xaLr[2 * f] != want || xaLr[2 * f + 1] != want) {
                    bad = f;
                    break;
                }
            }
        }
    }
    EXPECTF(bad < 0, "8-bit mono layout: frame %d is %d/%d", bad, bad < 0 ? 0 : xaLr[2 * bad],
            bad < 0 ? 0 : xaLr[2 * bad + 1]);

    /* 8-bit stereo (0x15, 18.9 kHz): units 0 and 2 left, 1 and 3 right; frame
     * g * 56 + (u >> 1) * 28 + j. */
    xaRaw[16 + 3] = 0x15;
    frames = xaRun(&rate);
    EXPECTF(frames == 18 * 2 * 28 && rate == 18900, "8-bit stereo frames %d rate %d", frames, rate);
    bad = -1;
    for (int g = 0; g < 18 && bad < 0; g++) {
        for (int u = 0; u < 4 && bad < 0; u++) {
            for (int j = 0; j < 28; j++) {
                int f = g * 56 + (u >> 1) * 28 + j;
                int want = (int8_t)(uint8_t)(g * 7 + u * 29 + j * 3 + 0x70) * (256 >> u);
                if (xaLr[2 * f + (u & 1)] != want) {
                    bad = 2 * f + (u & 1);
                    break;
                }
            }
        }
    }
    EXPECTF(bad < 0, "8-bit stereo layout: sample %d is %d", bad, bad < 0 ? 0 : xaLr[bad]);

    /* Reserved shifts 13-15 act as 9 (psx-spx): units 0-3 at shift 9, 13, 14,
     * 15, filter 0, nibble j & 15 -> signed nibble * 8. */
    xaBlank(0x00);
    for (int u = 0; u < 4; u++) {
        xaHeader(0, u, u == 0 ? 9 : 12 + u, 0);
        for (int j = 0; j < 28; j++) xaNibble(0, u, j, j & 15);
    }
    xaRun(&rate);
    for (int u = 1; u < 4; u++) {
        bad = -1;
        for (int j = 0; j < 28; j++) {
            int n = j & 15;
            if (xaLr[2 * (u * 28 + j)] != (n >= 8 ? n - 16 : n) * 8) {
                bad = j;
                break;
            }
        }
        EXPECTF(bad < 0, "shift %d as 9: sample %d is %d", 12 + u, bad, bad < 0 ? 0 : xaLr[2 * (u * 28 + bad)]);
    }
}

/* Prediction: s = sample + h0 * pos / 64 + h1 * neg / 64, filters (pos, neg)
 * 0 (0, 0), 1 (60, 0), 2 (115, -52), 3 (98, -55) (psx-spx). Histories here are
 * multiples of 64, so every product divides exactly and the result is the same
 * under both SPU_MEASURED_ARITHMETIC settings. */
static void testXaPrediction(void) {
    int rate;

    /* Filters 0-3 on the first sample after a mono sector ending on 2048,
     * 4096 (h0 = 4096, h1 = 2048), sample 0:
     * 0; 4096 * 60 / 64 = 3840; 7360 - 1664 = 5696; 6272 - 1760 = 4512. */
    static const int16_t want[4] = {0, 3840, 5696, 4512};
    for (int f = 0; f < 4; f++) {
        xaPrime(0, 1, 1, 2, 0, 0, 0);
        xaBlank(0x00);
        xaHeader(0, 0, 0, f);
        xaRun(&rate);
        EXPECTF(xaLr[0] == want[f] && xaLr[1] == want[f], "filter %d after a sector: %d (want %d)", f, xaLr[0],
                want[f]);
    }

    /* Stereo keeps a history per channel: left ends on 2048, 4096 (shift 1,
     * nibbles 1, 2), right on 8192, -4096 (shift 0, nibbles 2, 15). Next
     * sector, left filter 2: 4096 * 115 / 64 - 2048 * 52 / 64 = 5696; right
     * filter 3: -4096 * 98 / 64 - 8192 * 55 / 64 = -6272 - 7040 = -13312. */
    xaPrime(1, 1, 1, 2, 0, 2, 15);
    xaBlank(0x01);
    xaHeader(0, 0, 0, 2);
    xaHeader(0, 1, 0, 3);
    xaRun(&rate);
    EXPECTF(xaLr[0] == 5696 && xaLr[1] == -13312, "stereo history L/R %d %d", xaLr[0], xaLr[1]);
    /* The same the other way round: left filter 3: 6272 - 1760 = 4512; right
     * filter 2: -4096 * 115 / 64 - 8192 * 52 / 64 = -7360 - 6656 = -14016. */
    xaPrime(1, 1, 1, 2, 0, 2, 15);
    xaBlank(0x01);
    xaHeader(0, 0, 0, 3);
    xaHeader(0, 1, 0, 2);
    xaRun(&rate);
    EXPECTF(xaLr[0] == 4512 && xaLr[1] == -14016, "stereo history swapped L/R %d %d", xaLr[0], xaLr[1]);
    /* 8-bit stereo carries the same per-channel history: left filter 1:
     * 3840; right filter 1: -4096 * 60 / 64 = -3840. */
    xaPrime(1, 1, 1, 2, 0, 2, 15);
    xaBlank(0x11);
    xaHeader(0, 0, 0, 1);
    xaHeader(0, 1, 0, 1);
    xaRun(&rate);
    EXPECTF(xaLr[0] == 3840 && xaLr[1] == -3840, "8-bit stereo history L/R %d %d", xaLr[0], xaLr[1]);

    /* Clamping, from a zero history: unit 0 filter 1 shift 0, nibble 7 ->
     * 28672, then 28672 + 28672 * 60 / 64 = 55552 -> 32767 (and so on); unit 1
     * all zero (filter 0) clears the history; unit 2 filter 1 nibble 9 (-7) ->
     * -28672, then -55552 -> -32768. */
    xaPrime(0, 0, 0, 0, 0, 0, 0);
    xaBlank(0x00);
    xaHeader(0, 0, 0, 1);
    xaHeader(0, 2, 0, 1);
    for (int j = 0; j < 28; j++) {
        xaNibble(0, 0, j, 7);
        xaNibble(0, 2, j, 9);
    }
    xaRun(&rate);
    EXPECTF(xaLr[0] == 28672 && xaLr[2] == 32767 && xaLr[4] == 32767, "clamp high %d %d %d", xaLr[0], xaLr[2],
            xaLr[4]);
    EXPECTF(xaLr[2 * 56] == -28672 && xaLr[2 * 57] == -32768 && xaLr[2 * 58] == -32768, "clamp low %d %d %d",
            xaLr[2 * 56], xaLr[2 * 57], xaLr[2 * 58]);

    /* Leave the decoder's history at zero for whatever runs next. */
    xaPrime(1, 0, 0, 0, 0, 0, 0);
}

/* CD input impulse responses at 37.8 and 18.9 kHz, from the start of the
 * stream. Expected values: black-box outputs of a reference emulator (Beetle
 * PSX 4815633) for the same input, read back through the SPU's CD capture
 * buffers by an MMIO workload. psx-spx's zigzag tables reproduce all but four
 * values; those four come out one level further from zero (cdin.c), and are
 * allowed that one level here. */
static int cdImpulseMatch(int32_t got, int16_t want, int rate, int sample) {
    int known = rate == 37800 ? sample == 314 : (sample == 621 || sample == 628);
    return got == want || (known && got - want == (want > 0 ? 1 : want < 0 ? -1 : 0));
}

static void testCdImpulse(void) {
    int16_t pcm[2016 * 2] = {0};
    const int positions[4] = {240, 241, 245, 253};
    const int16_t values[4][2] = {{32767, -32768}, {-32768, 32767}, {9021, -10001}, {2222, -3333}};
    for (int i = 0; i < 4; i++) for (int c = 0; c < 2; c++) pcm[positions[i] * 2 + c] = values[i][c];
    {
        static const int16_t reference[50][2] = {
            {0, 0}, {0, 0}, {0, 0}, {2, -2}, {-5, 4},
            {13, -14}, {-33, 32}, {77, -78}, {-93, 92}, {135, -136},
            {-389, 388}, {1089, -1090}, {-2352, 2351}, {4594, -4596}, {-8685, 8683},
            {20028, -20028}, {17481, -17484}, {-32768, 32767}, {2463, -2436}, {1232, -1307},
            {-2946, 3124}, {7094, -7736}, {5045, -5691}, {-1190, 1372}, {502, -583},
            {-178, 218}, {65, -105}, {-61, 113}, {149, -244}, {-301, 458},
            {611, -919}, {2028, -3043}, {-100, 148}, {-41, 61}, {68, -104},
            {-57, 85}, {43, -65}, {-25, 37}, {11, -17}, {-6, 7},
            {4, -7}, {-3, 3}, {1, -2}, {-1, 0}, {0, -1},
            {-1, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0},
        };
        reset();
        spuCdQueue(pcm, 2016, 37800);
        for (int i = 0; i < 330; i++) {
            int32_t out[2];
            spuCdNext(out);
            if (i >= 280) {
                int at = i - 280;
                EXPECTF(cdImpulseMatch(out[0], reference[at][0], 37800, i) &&
                          cdImpulseMatch(out[1], reference[at][1], 37800, i),
                      "CD impulse 37800 sample %d: %d,%d", i, out[0], out[1]);
            }
        }
    }
    {
        static const int16_t reference[95][2] = {
            {0, 0}, {0, 0}, {0, 0}, {-1, 1}, {0, 0},
            {3, -4}, {2, -2}, {-10, 9}, {-5, 4}, {21, -22},
            {13, -14}, {-44, 43}, {-33, 32}, {78, -79}, {77, -78},
            {-106, 105}, {-93, 92}, {193, -194}, {135, -136}, {-475, 474},
            {-389, 388}, {874, -875}, {1089, -1090}, {-1196, 1196}, {-2352, 2351},
            {1307, -1310}, {4594, -4596}, {-569, 570}, {-8685, 8683}, {-2669, 2663},
            {20028, -20028}, {32767, -32768}, {17481, -17484}, {-17247, 17220}, {-32768, 32767},
            {-20420, 20459}, {2463, -2436}, {9259, -9321}, {1232, -1307}, {-5330, 5408},
            {-2946, 3124}, {3240, -3337}, {7094, -7736}, {7454, -8384}, {5045, -5691},
            {1276, -1372}, {-1190, 1372}, {-867, 943}, {502, -583}, {644, -699},
            {-178, 218}, {-427, 455}, {65, -105}, {248, -265}, {-61, 113},
            {-136, 150}, {149, -244}, {140, -190}, {-301, 458}, {-330, 485},
            {611, -919}, {1815, -2717}, {2028, -3043}, {1032, -1553}, {-100, 148},
            {-395, 593}, {-41, 61}, {202, -305}, {68, -104}, {-99, 148},
            {-57, 85}, {46, -70}, {43, -65}, {-16, 23}, {-25, 37},
            {3, -6}, {11, -17}, {-2, 2}, {-6, 7}, {2, -5},
            {4, -7}, {-2, 1}, {-3, 3}, {0, -1}, {1, -2},
            {-1, 0}, {-1, 0}, {0, 0}, {0, -1}, {0, 0},
            {-1, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0},
        };
        reset();
        spuCdQueue(pcm, 2016, 18900);
        for (int i = 0; i < 655; i++) {
            int32_t out[2];
            spuCdNext(out);
            if (i >= 560) {
                int at = i - 560;
                EXPECTF(cdImpulseMatch(out[0], reference[at][0], 18900, i) &&
                          cdImpulseMatch(out[1], reference[at][1], 18900, i),
                      "CD impulse 18900 sample %d: %d,%d", i, out[0], out[1]);
            }
        }
    }
}

/* The CD input: 6 samples in, 7 out; a DC input settles at the tables' sums. */
static void testZigzag(void) {
    static int16_t dc[6000 * 2];
    int32_t s[2];

    reset();
    for (int i = 0; i < 6000 * 2; i++) {
        dc[i] = 0x4000;
    }
    spuCdQueue(dc, 6000, 37800);
    int n = 0;
    int got[7] = {0};
    int phase = 0;
    for (;;) {
        spuCdNext(s);
        n++;
        if (n > 1000 && n < 1008) {
            got[phase++] = s[0];
        }
        if (n > 10000) {
            break;
        }
    }
    /* A DC input gives each table's sum times the input, the products summed
     * before the shift (fitted to the measured responses, see cdin.c). */
    for (int t = 0; t < 7; t++) {
        int ok = 0;
        for (int k = 0; k < 7; k++) {
            int sum = 0;
            for (int i = 0; i < 29; i++) {
                sum += spuZigzag[k][i];
            }
            ok |= got[t] == (0x4000 * sum) >> 15;
        }
        EXPECTF(ok, "zigzag DC output %d (%#x) matches a table sum", t, got[t]);
    }
    /* 6000 inputs give 7000 outputs, from the first output on. */
    reset();
    spuCdQueue(dc, 6000, 37800);
    int sounding = 0;
    for (int i = 0; i < 9000; i++) {
        spuCdNext(s);
        sounding += s[0] != 0;
    }
    EXPECTF(sounding >= 6990 && sounding <= 7000, "7 out per 6 in: %d", sounding);
    /* CdMix: L->R only. */
    mix[0] = 0;
    mix[1] = 0x80;
    mix[2] = 0;
    mix[3] = 0;
    reset();
    spuCdQueue(dc, 600, 37800);
    for (int i = 0; i < 200; i++) {
        spuCdNext(s);
    }
    EXPECTF(s[0] == 0 && s[1] > 0x3000, "CdMix L->R: %d %d", s[0], s[1]);
    /* CdMix: R->L only (ATV3); a right-only input is heard on the left only. */
    static int16_t right[600 * 2];
    for (int i = 0; i < 600; i++) {
        right[2 * i] = 0;
        right[2 * i + 1] = 0x4000;
    }
    mix[0] = 0;
    mix[1] = 0;
    mix[2] = 0;
    mix[3] = 0x80;
    reset();
    spuCdQueue(right, 600, 37800);
    for (int i = 0; i < 200; i++) {
        spuCdNext(s);
    }
    EXPECTF(s[1] == 0 && s[0] > 0x3000, "CdMix R->L: %d %d", s[0], s[1]);
    /* All four ATV at 0xFF: each channel is both inputs at nearly twice
     * full volume, so full-scale DC saturates (psx-spx ATV0..ATV3). */
    static int16_t full[600 * 2];
    mix[0] = mix[1] = mix[2] = mix[3] = 0xFF;
    for (int i = 0; i < 600 * 2; i++) {
        full[i] = 0x7FFF;
    }
    reset();
    spuCdQueue(full, 600, 37800);
    for (int i = 0; i < 200; i++) {
        spuCdNext(s);
    }
    EXPECTF(s[0] == 32767 && s[1] == 32767, "CdMix 0xFF saturates high: %d %d", s[0], s[1]);
    for (int i = 0; i < 600 * 2; i++) {
        full[i] = -32768;
    }
    reset();
    spuCdQueue(full, 600, 37800);
    for (int i = 0; i < 200; i++) {
        spuCdNext(s);
    }
    EXPECTF(s[0] == -32768 && s[1] == -32768, "CdMix 0xFF saturates low: %d %d", s[0], s[1]);
    mix[0] = 0x80;
    mix[1] = 0;
    mix[2] = 0x80;
    mix[3] = 0;
    /* A rate change in the queue, no spuCdReset between streams: 3000 inputs
     * at 37.8 kHz give 3500 outputs (7 per 6), then 3000 at 18.9 kHz give
     * 7000 (7 per 3). The 10-short margin is the one the 7000 check above
     * allows: outputs whose taps still straddle the silent ring at the start
     * can round to zero; the junction itself must not lose or add any. */
    reset();
    spuCdQueue(dc, 3000, 37800);
    spuCdQueue(dc, 3000, 18900);
    sounding = 0;
    int inner = 0;
    for (int i = 0; i < 15000; i++) {
        spuCdNext(s);
        sounding += s[0] != 0;
        inner += i >= 100 && i < 10400 && s[0] != 0;
    }
    EXPECTF(sounding >= 10490 && sounding <= 10500, "37.8 then 18.9 kHz: 3500 + 7000 out: %d", sounding);
    /* The shortfall is all at the ends (the first outputs read the silent
     * ring; the last wait for inputs past the queue's end): every output
     * well inside, the junction near output 3500 included, sounds. */
    EXPECTF(inner == 10300, "37.8 then 18.9 kHz: outputs 100..10399 sounding: %d of 10300", inner);
}

/* CD input overrun (cdin.c spuCdQueue): a full queue (16384 frames) drops its
 * oldest frame for each new one. So 16384 + 1000 distinct frames queued from
 * reset leave 16384 queued, and play exactly as the newest 16384 queued alone. */
#define OVERRUN_QUEUE 16384 /* cdin.c QUEUE_FRAMES */
#define OVERRUN_EXTRA 1000
#define OVERRUN_FRAMES (OVERRUN_QUEUE + OVERRUN_EXTRA)
#define OVERRUN_OUTPUTS 2000

static void testCdOverrun(void) {
    static int16_t ramp[OVERRUN_FRAMES * 2];
    static int32_t got[OVERRUN_OUTPUTS][2];
    int32_t s[2];

    /* Distinct per frame and per channel, inside int16. */
    for (int i = 0; i < OVERRUN_FRAMES; i++) {
        ramp[2 * i] = (int16_t)(-17000 + 2 * i);
        ramp[2 * i + 1] = (int16_t)(20000 - 2 * i);
    }
    /* Straight CdMix, both channels heard. */
    mix[0] = 0x80;
    mix[1] = 0;
    mix[2] = 0x80;
    mix[3] = 0;

    /* Overrun: queued in two calls, the second past the queue's end. */
    reset();
    spuCdQueue(ramp, OVERRUN_QUEUE - 100, 37800);
    spuCdQueue(ramp + (OVERRUN_QUEUE - 100) * 2, OVERRUN_EXTRA + 100, 37800);
    EXPECTF(spuCdQueued() == OVERRUN_QUEUE, "overrun queue holds %u, want %d", (unsigned)spuCdQueued(), OVERRUN_QUEUE);
    int sounding = 0;
    for (int i = 0; i < OVERRUN_OUTPUTS; i++) {
        spuCdNext(s);
        got[i][0] = s[0];
        got[i][1] = s[1];
        sounding += s[0] != 0 && s[1] != 0;
    }
    EXPECTF(sounding > OVERRUN_OUTPUTS - 10, "overrun outputs sound: %d of %d", sounding, OVERRUN_OUTPUTS);

    /* Reference: only the newest 16384 frames. */
    reset();
    spuCdQueue(ramp + OVERRUN_EXTRA * 2, OVERRUN_QUEUE, 37800);
    int first = -1;
    int32_t want[2] = {0, 0};
    for (int i = 0; i < OVERRUN_OUTPUTS; i++) {
        spuCdNext(s);
        if (first < 0 && (s[0] != got[i][0] || s[1] != got[i][1])) {
            first = i;
            want[0] = s[0];
            want[1] = s[1];
        }
    }
    EXPECTF(first < 0, "overrun plays as the newest %d frames: first difference at output %d: %d,%d, want %d,%d",
            OVERRUN_QUEUE, first, first < 0 ? 0 : got[first][0], first < 0 ? 0 : got[first][1], want[0], want[1]);

    reset();
    mix[0] = 0x80;
    mix[1] = 0;
    mix[2] = 0x80;
    mix[3] = 0;
}

/* A world's own CD input (spuCdStateSwap, port/src/system/world.c): a zeroed
 * blob swapped in is an empty input; what the world queues and pulls stays in
 * the world; swapped back, the game's input resumes exactly where it was. So
 * 500 pulls, a world, then 1000 pulls give the outputs of 1500 pulls with no
 * world in between. Distinct values per frame make a lost or leaked frame show. */
#define SWAP_FRAMES 2016 /* one 37.8 kHz stereo sector burst; 2352 outputs */
#define SWAP_BEFORE 500
#define SWAP_AFTER 1000
#define SWAP_WORLD_FRAMES 600
#define SWAP_WORLD_PULLS 300

static void testCdWorldSwap(void) {
    static int16_t game[SWAP_FRAMES * 2];
    static int16_t world[SWAP_WORLD_FRAMES * 2];
    static int32_t ref[SWAP_BEFORE + SWAP_AFTER][2];
    int32_t s[2];

    for (int i = 0; i < SWAP_FRAMES; i++) {
        game[2 * i] = (int16_t)(5000 + 3 * i);
        game[2 * i + 1] = (int16_t)(-4000 - 5 * i);
    }
    for (int i = 0; i < SWAP_WORLD_FRAMES; i++) {
        world[2 * i] = (int16_t)(-20000 + 7 * i);
        world[2 * i + 1] = (int16_t)(15000 - 11 * i);
    }

    /* Reference: no world. */
    reset();
    spuCdQueue(game, SWAP_FRAMES, 37800);
    for (int i = 0; i < SWAP_BEFORE + SWAP_AFTER; i++) {
        spuCdNext(s);
        ref[i][0] = s[0];
        ref[i][1] = s[1];
    }

    reset();
    spuCdQueue(game, SWAP_FRAMES, 37800);
    for (int i = 0; i < SWAP_BEFORE; i++) {
        spuCdNext(s);
        EXPECTF(s[0] == ref[i][0] && s[1] == ref[i][1], "pre-world output %d: %d,%d, want %d,%d", i, s[0], s[1],
                ref[i][0], ref[i][1]);
    }
    uint32_t queued = spuCdQueued();
    EXPECTF(queued > 0 && queued < SWAP_FRAMES, "game input partly drawn before the world: %u queued", (unsigned)queued);

    void* blob = calloc(1, spuCdStateSize());
    EXPECTF(blob != NULL, "world CD state allocated (%zu bytes)", spuCdStateSize());
    if (blob == NULL) {
        return;
    }
    spuCdStateSwap(blob);

    /* The world's input is empty: none of the game's audio leaks in. */
    EXPECTF(spuCdQueued() == 0, "world input empty: %u queued", (unsigned)spuCdQueued());
    for (int i = 0; i < 10; i++) {
        spuCdNext(s);
        EXPECTF(s[0] == 0 && s[1] == 0, "world output %d before queueing: %d,%d", i, s[0], s[1]);
    }

    /* The world plays audio of its own. */
    spuCdQueue(world, SWAP_WORLD_FRAMES, 37800);
    int sounding = 0;
    for (int i = 0; i < SWAP_WORLD_PULLS; i++) {
        spuCdNext(s);
        sounding += s[0] != 0 || s[1] != 0;
    }
    EXPECTF(sounding > SWAP_WORLD_PULLS - 10, "world input sounds: %d of %d", sounding, SWAP_WORLD_PULLS);
    uint32_t worldQueued = spuCdQueued();
    EXPECTF(worldQueued > 0 && worldQueued < SWAP_WORLD_FRAMES, "world input partly drawn: %u queued",
            (unsigned)worldQueued);

    /* Back to the game: its queue as it was, and the world's kept in the blob. */
    spuCdStateSwap(blob);
    EXPECTF(spuCdQueued() == queued, "game input after the world: %u queued, was %u", (unsigned)spuCdQueued(),
            (unsigned)queued);
    for (int i = SWAP_BEFORE; i < SWAP_BEFORE + SWAP_AFTER; i++) {
        spuCdNext(s);
        EXPECTF(s[0] == ref[i][0] && s[1] == ref[i][1], "post-world output %d: %d,%d, want %d,%d", i, s[0], s[1],
                ref[i][0], ref[i][1]);
    }
    /* The world's state went back into the blob, untouched by the game. */
    spuCdStateSwap(blob);
    EXPECTF(spuCdQueued() == worldQueued, "world input kept in its blob: %u queued, was %u", (unsigned)spuCdQueued(),
            (unsigned)worldQueued);
    spuCdStateSwap(blob);
    free(blob);
}

/* CD input starvation (cdin.c): sectors come one at a time (xa.c), so the
 * input can run dry between them. While the next input sample is missing the
 * output is silence and the output time does not move; when the sample comes
 * the output goes on where it stopped. So a 4032-frame ramp queued in two
 * halves, with 50 extra pulls in between, gives the same outputs as the
 * ramp queued whole, with only the starved zero frames inserted. */
#define STARVE_FRAMES 4032
#define STARVE_HALF 2016
#define STARVE_EXTRA 50
#define STARVE_OUTPUTS 4800 /* 4032 inputs make 4704 outputs; then silence */

static void testCdStarve(void) {
    static int16_t ramp[STARVE_FRAMES * 2];
    static int32_t ref[STARVE_OUTPUTS][2];
    static int32_t got[STARVE_OUTPUTS + STARVE_EXTRA + 1][2];
    int32_t s[2];

    /* Well clear of zero and of saturation, so no real output is 0. */
    for (int i = 0; i < STARVE_FRAMES; i++) {
        ramp[2 * i] = (int16_t)(6000 + i);
        ramp[2 * i + 1] = (int16_t)(-6000 - 2 * i);
    }

    /* Reference: everything queued at once. */
    reset();
    spuCdQueue(ramp, STARVE_FRAMES, 37800);
    for (int i = 0; i < STARVE_OUTPUTS; i++) {
        spuCdNext(s);
        ref[i][0] = s[0];
        ref[i][1] = s[1];
    }

    /* Starved: the first half, pulled until the first silence after sound. */
    reset();
    spuCdQueue(ramp, STARVE_HALF, 37800);
    int at = -1;
    int sound = 0;
    for (int i = 0; i < 3000; i++) {
        spuCdNext(s);
        got[i][0] = s[0];
        got[i][1] = s[1];
        if (s[0] != 0 || s[1] != 0) {
            sound = 1;
        } else if (sound) {
            at = i;
            break;
        }
    }
    EXPECTF(at > 0, "CD input starves on the first half (stopped at %d)", at);
    if (at <= 0) {
        return;
    }
    /* The output where it starved is sound in the reference. */
    EXPECTF(ref[at][0] != 0 && ref[at][1] != 0, "reference output %d is sound: %d,%d", at, ref[at][0], ref[at][1]);
    uint32_t queued = spuCdQueued();
    EXPECTF(queued < STARVE_HALF, "starved with %u frames queued", (unsigned)queued);
    /* 50 more starved pulls: silence, nothing taken. */
    for (int k = 1; k <= STARVE_EXTRA; k++) {
        spuCdNext(s);
        got[at + k][0] = s[0];
        got[at + k][1] = s[1];
        EXPECTF(s[0] == 0 && s[1] == 0, "starved pull %d: %d,%d", k, s[0], s[1]);
        EXPECTF(spuCdQueued() == queued, "starved pull %d: queued %u, was %u", k, (unsigned)spuCdQueued(),
                (unsigned)queued);
    }
    /* The second half, then on to the end. */
    spuCdQueue(ramp + STARVE_HALF * 2, STARVE_FRAMES - STARVE_HALF, 37800);
    int gap = STARVE_EXTRA + 1;
    for (int i = at + gap; i < STARVE_OUTPUTS + gap; i++) {
        spuCdNext(s);
        got[i][0] = s[0];
        got[i][1] = s[1];
    }

    /* Without the starved frames, the reference frame for frame. */
    for (int i = 0; i < STARVE_OUTPUTS; i++) {
        int j = i < at ? i : i + gap;
        EXPECTF(got[j][0] == ref[i][0] && got[j][1] == ref[i][1], "starved run output %d (reference %d): %d,%d, want %d,%d",
                j, i, got[j][0], got[j][1], ref[i][0], ref[i][1]);
    }
    /* The reference outputs every input: sound through 4704 outputs. */
    EXPECTF(ref[4703][0] != 0 && ref[STARVE_OUTPUTS - 1][0] == 0, "reference sounds 4704 outputs: %d, then %d",
            ref[4703][0], ref[STARVE_OUTPUTS - 1][0]);
}

/* Measured impulse peaks (MIT KEMAR, horizontal 0 and 60 degrees).
 * A hard pan crosses to the far ear later, and reversing the pan mirrors
 * the entire response. Centered sources feed both ears symmetrically. */
static void testHeadphoneDirections(void) {
    SpuHeadphones phones[3] = {0};
    int peaks[3][2] = {{0}};
    int times[3][2] = {{0}};
    for (int dir = 0; dir < 3; dir++) phones[dir].blend = BINAURAL_FADE;
    for (int n = 0; n <= BINAURAL_TAPS; n++) {
        int impulse = n == 0 ? 32768 : 0;
        int32_t lr[3][2] = {{impulse, 0}, {0, impulse}, {impulse, impulse}};
        for (int dir = 0; dir < 3; dir++) {
            spuBinauralMix(&phones[dir], 1, lr[dir], dir == 2 ? impulse : 0);
            for (int ear = 0; ear < 2; ear++) {
                int level = abs(lr[dir][ear]);
                if (level > peaks[dir][ear]) {
                    peaks[dir][ear] = level;
                    times[dir][ear] = n;
                }
                if (n == BINAURAL_TAPS) EXPECT(level == 0);
            }
        }
        EXPECT(lr[0][0] == lr[1][1] && lr[0][1] == lr[1][0]);
        EXPECT(lr[2][0] == lr[2][1]);
    }
    EXPECT(times[0][0] == 13 && times[0][1] == 35 && times[2][0] == 22);
    EXPECT(peaks[0][0] > peaks[0][1]);
}

/* One centered voice and two identical, oppositely panned voices have
 * identical dry stereo. Only the latter belongs at the two side sources. */
static void testHeadphoneVoiceSeparation(void) {
    int16_t pcm[2][2][256];
    for (int split = 0; split <= 1; split++) {
        for (int phones = 0; phones <= 1; phones++) {
            reset();
            putConstBlock(0x2000, 3, 7);
            for (int i = 0; i <= split; i++) {
                setVoice(i, 0x2000, 0x1000, 0x00FF, 0x7F << 6);
                regs.m0_voice[i].m0_volL = i == 0 ? 0x1000 : 0;
                regs.m0_voice[i].m2_volR = i == split ? 0x1000 : 0;
            }
            regs.m180_mainVolL = regs.m182_mainVolR = 0x3fff;
            keyOnMask(split ? 3 : 1);
            if (phones) {
                SpuHeadphones h = {.blend = BINAURAL_FADE};
                spuRunHeadphones(pcm[split][phones], 128, &h, 1);
            } else {
                spuRun(pcm[split][phones], 128);
            }
        }
    }
    EXPECT(pcm[0][0][64] != 0);
    EXPECT(memcmp(pcm[0][0], pcm[1][0], sizeof pcm[0][0]) == 0);
    EXPECT(memcmp(pcm[0][1], pcm[1][1], sizeof pcm[0][1]) != 0);
}

static void testHeadphoneSwitchPcm(void);
static void testHeadphoneSwitchOnPcm(void);

static void testHeadphoneSwitch(void) {
    SpuHeadphones h = {0};
    int32_t impulse[2] = {8192, 0};
    spuBinauralMix(&h, 1, impulse, 0);
    EXPECT(h.blend == 1 && abs(impulse[0] - 8192) <= 64 && abs(impulse[1]) <= 64);
    reset();
    spuRunHeadphones(NULL, BINAURAL_FADE, &h, 1);
    EXPECT(h.blend == BINAURAL_FADE);
    spuRunHeadphones(NULL, BINAURAL_FADE - 1, &h, 0);
    EXPECT(h.blend == 1);
    spuRunHeadphones(NULL, 8, &h, 0);
    SpuHeadphones empty = {0};
    EXPECT(memcmp(&h, &empty, sizeof h) == 0);
    testHeadphoneSwitchPcm();
    testHeadphoneSwitchOnPcm();
}

/* The PCM across the fade-out handoff (spuRunHeadphones to spuRun). From a
 * full blend, switching off fades over BINAURAL_FADE frames: frame
 * BINAURAL_FADE - 1 mixes with blend 0 (the dry stereo exactly) and clears
 * the history, and frame BINAURAL_FADE is the first spuRun frame. */
enum { SWITCH_WARM = 64, SWITCH_HANDOFF = BINAURAL_FADE, SWITCH_FRAMES = BINAURAL_FADE + 192 };

/* Every render starts here: a looping saw on voice 0 at an uneven pitch, so
 * neighbouring frames differ, panned left with some right; the headphones on
 * at full blend and warmed so their delay lines hold sound. */
static void headphoneSwitchVoice(void) {
    int8_t saw[28];
    for (int i = 0; i < 28; i++) saw[i] = (int8_t)(i % 16 - 8);
    reset();
    putBlock(0x2000, 4, 0, 7, saw);
    setVoice(0, 0x2000, 0x0D37, 0x00FF, 0x7F << 6);
    regs.m0_voice[0].m0_volL = 0x3000;
    regs.m0_voice[0].m2_volR = 0x0800;
    regs.m180_mainVolL = regs.m182_mainVolR = 0x3fff;
    keyOn(0);
}

static void headphoneSwitchFixture(SpuHeadphones* h) {
    static int16_t warm[2 * SWITCH_WARM];
    headphoneSwitchVoice();
    memset(h, 0, sizeof *h);
    h->blend = BINAURAL_FADE;
    spuRunHeadphones(warm, SWITCH_WARM, h, 1);
}

static void testHeadphoneSwitchPcm(void) {
    static int16_t whole[2 * SWITCH_FRAMES];
    static int16_t parts[2 * SWITCH_FRAMES];
    static int16_t plain[2 * SWITCH_FRAMES];
    static SpuHeadphones h;
    SpuHeadphones empty = {0};
    const int K = SWITCH_HANDOFF;
    const int N = SWITCH_FRAMES;

    /* The transition inside one call. */
    headphoneSwitchFixture(&h);
    EXPECT(h.blend == BINAURAL_FADE);
    spuRunHeadphones(whole, N, &h, 0);
    EXPECT(memcmp(&h, &empty, sizeof h) == 0);

    /* The plain stereo of the same fixture. */
    headphoneSwitchFixture(&h);
    spuRun(plain, N);

    /* The panned voice sounds in both channels on both sides of the handoff,
     * the headphone frames differ from the stereo ones, and the stereo frames
     * after the handoff change from frame to frame (an offset would show). */
    int sound[2][2] = {{0}}, differs[2] = {0}, moves[2] = {0};
    for (int n = 0; n < N; n++) {
        for (int ear = 0; ear < 2; ear++) {
            if (whole[2 * n + ear] != 0) sound[n >= K][ear] = 1;
            if (n < K - 1 && whole[2 * n + ear] != plain[2 * n + ear]) differs[ear] = 1;
            if (n >= K && n + 1 < N && plain[2 * n + ear] != plain[2 * n + 2 + ear]) moves[ear] = 1;
        }
    }
    EXPECT(sound[0][0] && sound[0][1] && sound[1][0] && sound[1][1]);
    EXPECT(differs[0] && differs[1]);
    EXPECT(moves[0] && moves[1]);
    long level[2] = {0, 0};
    for (int n = K; n < N; n++) {
        for (int ear = 0; ear < 2; ear++) level[ear] += abs(plain[2 * n + ear]);
    }
    EXPECTF(level[0] > 2 * level[1], "pan: left %ld, right %ld", level[0], level[1]);

    /* From the blend-0 frame on, every frame is the plain stereo frame. */
    for (int n = K - 1; n < N; n++) {
        for (int ear = 0; ear < 2; ear++) {
            if (whole[2 * n + ear] != plain[2 * n + ear]) {
                EXPECTF(0, "handoff frame %d ear %d: %d, stereo %d", n, ear,
                        whole[2 * n + ear], plain[2 * n + ear]);
                n = N;
                break;
            }
        }
    }
    EXPECT(memcmp(whole + 2 * (K - 1), plain + 2 * (K - 1), 2 * (size_t)(N - K + 1) * sizeof *whole) == 0);

    /* Calls split around the handoff: the same PCM, byte for byte. */
    const int splits[] = {1, K - 2, K - 1, K, K + 1, N - 1};
    for (size_t s = 0; s < sizeof splits / sizeof *splits; s++) {
        int at = splits[s];
        memset(parts, 0x55, sizeof parts);
        headphoneSwitchFixture(&h);
        spuRunHeadphones(parts, (uint32_t)at, &h, 0);
        if (at == K - 1) EXPECTF(h.blend == 1, "split %d: blend %d", at, h.blend);
        if (at >= K) EXPECTF(memcmp(&h, &empty, sizeof h) == 0, "split %d: history kept", at);
        spuRunHeadphones(parts + 2 * at, (uint32_t)(N - at), &h, 0);
        EXPECT(memcmp(&h, &empty, sizeof h) == 0);
        EXPECTF(memcmp(parts, whole, sizeof whole) == 0, "split at frame %d", at);
    }

    /* One frame per call. */
    memset(parts, 0x55, sizeof parts);
    headphoneSwitchFixture(&h);
    for (int n = 0; n < N; n++) spuRunHeadphones(parts + 2 * n, 1, &h, 0);
    EXPECT(memcmp(&h, &empty, sizeof h) == 0);
    EXPECT(memcmp(parts, whole, sizeof whole) == 0);
}

/* The mirror: the PCM across the fade-in (headphones switched on). From
 * blend 0 and empty delay lines, frame n of the switched-on render mixes with
 * blend n + 1, so frame BINAURAL_FADE - 1 is the first at full blend. The
 * same fixture, but warmed with the headphones off (plain spuRun frames). */
enum { SWITCH_ON_FULL = BINAURAL_FADE - 1 };

static void headphoneSwitchOnFixture(SpuHeadphones* h) {
    static int16_t warm[2 * SWITCH_WARM];
    SpuHeadphones empty = {0};
    headphoneSwitchVoice();
    memset(h, 0, sizeof *h);
    spuRunHeadphones(warm, SWITCH_WARM, h, 0);
    EXPECT(memcmp(h, &empty, sizeof *h) == 0);
}

static void testHeadphoneSwitchOnPcm(void) {
    static int16_t whole[2 * SWITCH_FRAMES];
    static int16_t parts[2 * SWITCH_FRAMES];
    static int16_t plain[2 * SWITCH_FRAMES];
    static int16_t full[2 * SWITCH_FRAMES];
    static SpuHeadphones h;
    const int F = SWITCH_ON_FULL;
    const int N = SWITCH_FRAMES;
    const int16_t sentinel = 0x5555;

    /* The transition inside one call. */
    headphoneSwitchOnFixture(&h);
    spuRunHeadphones(whole, N, &h, 1);
    EXPECT(h.blend == BINAURAL_FADE && h.enabled == 1);

    /* The plain stereo of the same fixture. */
    headphoneSwitchOnFixture(&h);
    spuRun(plain, N);

    /* The same fixture at full blend from the first frame: the delay lines
     * fill the same way, so from the first full-blend frame on the fade-in
     * render is this one exactly. */
    headphoneSwitchOnFixture(&h);
    h.blend = BINAURAL_FADE;
    spuRunHeadphones(full, N, &h, 1);

    /* Both channels sound, the fade-in departs from the plain stereo in both
     * ears, and it differs from the full-blend render while it fades. */
    int sound[2] = {0}, differs[2] = {0}, fading[2] = {0};
    for (int n = 0; n < N; n++) {
        for (int ear = 0; ear < 2; ear++) {
            if (whole[2 * n + ear] != 0) sound[ear] = 1;
            if (whole[2 * n + ear] != plain[2 * n + ear]) differs[ear] = 1;
            if (n < F && whole[2 * n + ear] != full[2 * n + ear]) fading[ear] = 1;
        }
    }
    EXPECT(sound[0] && sound[1]);
    EXPECT(differs[0] && differs[1]);
    EXPECT(fading[0] && fading[1]);
    EXPECT(memcmp(whole + 2 * F, full + 2 * F, 2 * (size_t)(N - F) * sizeof *whole) == 0);

    /* Calls split around the switch and the end of the fade: the same PCM,
     * byte for byte. The frame after the first call is still the sentinel. */
    const int splits[] = {1, F - 1, F, F + 1, N - 1};
    for (size_t s = 0; s < sizeof splits / sizeof *splits; s++) {
        int at = splits[s];
        memset(parts, 0x55, sizeof parts);
        headphoneSwitchOnFixture(&h);
        spuRunHeadphones(parts, (uint32_t)at, &h, 1);
        int blend = at < BINAURAL_FADE ? at : BINAURAL_FADE;
        EXPECTF(h.blend == blend, "split %d: blend %d", at, h.blend);
        EXPECTF(parts[2 * at] == sentinel && parts[2 * at + 1] == sentinel,
                "split %d: frame %d written early (%d %d)", at, at, parts[2 * at], parts[2 * at + 1]);
        spuRunHeadphones(parts + 2 * at, (uint32_t)(N - at), &h, 1);
        EXPECT(h.blend == BINAURAL_FADE);
        EXPECTF(memcmp(parts, whole, sizeof whole) == 0, "fade-in split at frame %d", at);
    }

    /* One frame per call. */
    memset(parts, 0x55, sizeof parts);
    headphoneSwitchOnFixture(&h);
    int early = 0;
    for (int n = 0; n < N; n++) {
        spuRunHeadphones(parts + 2 * n, 1, &h, 1);
        if (n + 1 < N && (parts[2 * n + 2] != sentinel || parts[2 * n + 3] != sentinel)) early = 1;
    }
    EXPECT(!early);
    EXPECT(h.blend == BINAURAL_FADE);
    EXPECT(memcmp(parts, whole, sizeof whole) == 0);
}

static void benchmark(void) {
    reset();
    for (int i = 0; i < 24; i++) {
        putConstBlock(0x2000 + i * 0x20, i & 7, 0);
        putConstBlock(0x2010 + i * 0x20, (i + 3) & 7, 3);
        regs.m0_voice[i].m6_addr = (uint16_t)((0x2000 + i * 0x20) >> 3);
        regs.m0_voice[i].m4_pitch = (uint16_t)(0x800 + i * 0x80);
        regs.m0_voice[i].m0_volL = regs.m0_voice[i].m2_volR = 0x800;
        regs.m0_voice[i].mA_adsr2 = 0x7F << 6;
    }
    regs.m198_reverbOn[0] = 0xFFFF;
    regs.m1AA_control |= 0x80;
    regs.m1A2_revWorkAddr = 0xF204;
    regs.m188_keyOn[0] = 0xFFFF;
    regs.m188_keyOn[1] = 0xFF;
    spuLatch(&regs);
    static int16_t out[2 * SPU_RATE];
    static SpuState initial;
    initial = spu;
    clock_t t0 = clock();
    for (int s = 0; s < 10; s++) {
        spuRun(out, SPU_RATE);
    }
    double secs = (double)(clock() - t0) / CLOCKS_PER_SEC;
    printf("benchmark: 10 s of 24 voices + reverb in %.3f s (%.1f%% of real time)\n", secs, secs * 10);
    spu = initial;
    SpuHeadphones h = {0};
    t0 = clock();
    for (int s = 0; s < 10; s++) spuRunHeadphones(out, SPU_RATE, &h, 1);
    double headphoneSecs = (double)(clock() - t0) / CLOCKS_PER_SEC;
    printf("headphones: %.3f s (%.1f percentage points of one core above stereo)\n",
           headphoneSecs, (headphoneSecs - secs) * 10);
}

int main(void) {
    testGaussTable();
    testAttack();
    testLoops();
    testAdpcmDecode();
    testPitchAndInterpolation();
    testPitchModulation();
    testDecaySustainRelease();
    testKeyOffTiming();
    testRepeatAddress();
    testIrq();
    testCapture();
    testControl();
    testNoiseCadence();
    testNoise();
    testLatch();
    testReverb();
    testReverbStep();
    testXa();
    testXaFormat();
    testXaPrediction();
    testZigzag();
    testCdOverrun();
    testCdWorldSwap();
    testCdStarve();
    testCdImpulse();
    testHeadphoneDirections();
    testHeadphoneSwitch();
    testHeadphoneVoiceSeparation();
    benchmark();
    printf("%d checks, %d failed\n", checks, failures);
    return failures != 0;
}
