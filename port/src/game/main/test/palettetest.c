/* The palette fades (game/main/palette.c) on the software GTE: the edge
 * behaviour their comments state. GPF there is sf=1, lm=0 with IR0 = level << 7,
 * so each in-place field becomes (field * (level << 7)) >> 12 (an arithmetic
 * shift: a negative product stays negative), masked back into its field
 * (red 0x1F, green 0x3E0, blue 0x7C00). Every expected value below is worked
 * out by hand from that arithmetic, beside its check. No game data. */
#include <stdio.h>
#include <string.h>
#include "common.h"
#include "gte_pc.h"

void fadePaletteColors(s32 count, s32 level, u16* dst, u16* src);
void lerpPaletteColors(s32 count, s32 level, u16* dst, u16* from, u16* to);

static int checks, failures;
static const char* currentCase;
#define CHECK_CONTEXT fprintf(stderr, "case \"%s\": ", currentCase)
#include "../../../test/check.h" /* no port/src on this test's include path */

/* dst with GUARD sentinel words before and after the count words written. */
#define GUARD 4
#define SENTINEL 0xA55A
#define MAXN 8
static u16 buf[GUARD + MAXN + GUARD];
#define DST (buf + GUARD)

static void resetGte(void) {
    GteState s;
    memset(&s, 0, sizeof(s));
    gteLoad(&s);
}

static void fillGuarded(void) {
    for (int i = 0; i < GUARD + MAXN + GUARD; i++) buf[i] = SENTINEL;
}

/* The words outside [0, n) of DST still hold the sentinel. */
static void expectGuards(int n) {
    for (int i = -GUARD; i < 0; i++)
        EXPECTF(DST[i] == SENTINEL, "word %d before dst written: 0x%04X", i, DST[i]);
    for (int i = n; i < MAXN + GUARD; i++)
        EXPECTF(DST[i] == SENTINEL, "word %d past count %d written: 0x%04X", i, n, DST[i]);
}

static void fade(const char* name, s32 level, int n, const u16* src, const u16* want) {
    u16 in[MAXN];
    currentCase = name;
    memcpy(in, src, n * sizeof(u16));
    resetGte();
    fillGuarded();
    fadePaletteColors(n, level, DST, in);
    for (int i = 0; i < n; i++)
        EXPECTF(DST[i] == want[i], "fade level %d src 0x%04X: got 0x%04X, want 0x%04X", (int)level, src[i],
                DST[i], want[i]);
    EXPECTF(memcmp(in, src, n * sizeof(u16)) == 0, "src changed");
    expectGuards(n);
}

static void lerp(const char* name, s32 level, int n, const u16* from, const u16* to, const u16* want) {
    u16 a[MAXN], b[MAXN];
    currentCase = name;
    memcpy(a, from, n * sizeof(u16));
    memcpy(b, to, n * sizeof(u16));
    resetGte();
    fillGuarded();
    lerpPaletteColors(n, level, DST, a, b);
    for (int i = 0; i < n; i++)
        EXPECTF(DST[i] == want[i], "lerp level %d 0x%04X -> 0x%04X: got 0x%04X, want 0x%04X", (int)level,
                from[i], to[i], DST[i], want[i]);
    expectGuards(n);
}

/* Several distinct colours: all fields full, the lowest bit of each field,
 * a mixed colour, and colours with bit 15 (semi-transparency). */
static const u16 colours[] = {0x7FFF, 0x0421, 0x5294, 0x801F, 0x0000, 0x8000};
#define NCOL ((int)(sizeof(colours) / sizeof(colours[0])))

static void fadeCases(void) {
    /* Level 32: IR0 = 0x1000, field * 0x1000 >> 12 = field: src unchanged,
     * except 0x8000: its fields are 0 but the colour is not, so it becomes
     * 0x8001 at every level (the "not 0 becomes 1" rule tests the whole colour). */
    static const u16 full[] = {0x7FFF, 0x0421, 0x5294, 0x801F, 0x0000, 0x8001};
    fade("fade level 32 returns src", 32, NCOL, colours, full);
    /* Level 40 counts as 32 (level >= 0x20 -> 0x20): the same. */
    fade("fade level 40 clamps to 32", 40, NCOL, colours, full);

    /* Level 0: IR0 = 0, every field 0. A colour that was not 0 becomes 1, bit 15
     * kept: 0x7FFF -> 0x0001, 0x0421 -> 0x0001, 0x5294 -> 0x0001,
     * 0x801F -> 0x8000 | 1 = 0x8001, 0x0000 stays 0. 0x8000 is not 0 either
     * (the check is on the whole colour, bit 15 included): 0x8000 | 1 = 0x8001. */
    static const u16 level0[] = {0x0001, 0x0001, 0x0001, 0x8001, 0x0000, 0x8001};
    fade("fade level 0 to 1, bit 15 kept, 0 stays 0", 0, NCOL, colours, level0);

    /* Level 16: IR0 = 0x800, field * 0x800 >> 12 = field >> 1, masked:
     *   0x7FFF: 0x1F->0x0F, 0x3E0->0x1F0&0x3E0=0x1E0, 0x7C00->0x3E00&0x7C00=0x3C00 = 0x3DEF
     *   0x0421: 0x01->0x00, 0x020->0x010&0x3E0=0, 0x0400->0x0200&0x7C00=0 -> 0, not 0 before -> 0x0001
     *   0x5294: 0x14->0x0A, 0x280->0x140, 0x5000->0x2800 = 0x294A
     *   0x801F: 0x1F->0x0F, bit 15 kept = 0x800F
     *   0x0000: 0
     *   0x8000: fields 0 -> 0, colour not 0 -> 0x8000 | 1 = 0x8001 */
    static const u16 level16[] = {0x3DEF, 0x0001, 0x294A, 0x800F, 0x0000, 0x8001};
    fade("fade level 16 halves each field rounding down", 16, NCOL, colours, level16);

    /* Count 0 writes nothing (every dst word keeps its sentinel). */
    fade("fade count 0 writes nothing", 16, 0, colours, colours);
    /* Count 1 writes exactly one word (the next keeps its sentinel). */
    static const u16 one[] = {0x3DEF};
    fade("fade count 1 writes one word", 16, 1, colours, one);
}

static void lerpCases(void) {
    static const u16 from[] = {0x0000, 0x0421, 0x7FFF, 0x5294};
    static const u16 to[] = {0x7FFF, 0x5294, 0x7FFF, 0x5294};
    /* Positive or zero steps only. */
    #define NPOS 4

    /* Level 0: IR0 = 0, every step 0: from's fields, recombined. */
    lerp("lerp level 0 returns from", 0, NPOS, from, to, from);

    /* Level 33 counts as 32 (level >= 0x21 -> 0x20): from + (to - from) = to. */
    lerp("lerp level 33 returns to on positive steps", 33, NPOS, from, to, to);
    /* Level 32 itself (not clamped) is the same. */
    lerp("lerp level 32 returns to on positive steps", 32, NPOS, from, to, to);
    /* Level 40 also counts as 32. */
    lerp("lerp level 40 clamps to 32", 40, NPOS, from, to, to);

    /* Mixed positive steps at intermediate levels.
     * Level 16 (IR0 0x800, step >> 1), 0x0000 -> 0x7FFF:
     *   red 0x1F>>1 = 0x0F; green 0x3E0>>1 = 0x1F0 & 0x3E0 = 0x1E0;
     *   blue 0x7C00>>1 = 0x3E00 & 0x7C00 = 0x3C00 -> 0x3DEF.
     * Level 8 (IR0 0x400, step * 0x400 >> 12 = step >> 2), 0x0421 -> 0x5294:
     *   red 0x14-0x01 = 0x13 = 19, >>2 = 4, 0x01+4 = 0x05;
     *   green 0x280-0x020 = 0x260 = 608, >>2 = 152 = 0x98, &0x3E0 = 0x080, 0x020+0x080 = 0x0A0;
     *   blue 0x5000-0x0400 = 0x4C00, >>2 = 0x1300, &0x7C00 = 0x1000, 0x0400+0x1000 = 0x1400
     *   -> 0x1400|0x0A0|0x05 = 0x14A5. */
    static const u16 mf16[] = {0x0000}, mt16[] = {0x7FFF}, mw16[] = {0x3DEF};
    lerp("lerp level 16 mixed positive", 16, 1, mf16, mt16, mw16);
    static const u16 mf8[] = {0x0421}, mt8[] = {0x5294}, mw8[] = {0x14A5};
    lerp("lerp level 8 mixed positive", 8, 1, mf8, mt8, mw8);

    /* A negative step's masked difference carries into the next field.
     * Level 32, 0x001F -> 0x0000: red step 0 - 0x1F = -31, * 0x1000 >> 12 = -31
     * = 0x...FFE1, & 0x1F = 0x01; 0x1F + 0x01 = 0x20 (into green's lowest bit);
     * green and blue steps 0 -> 0x0020. */
    static const u16 nf[] = {0x001F}, nt[] = {0x0000}, nw[] = {0x0020};
    lerp("lerp level 32 negative step carries", 32, 1, nf, nt, nw);
    /* Level 32, 0x7FFF -> 0x0000, each field's carry into the next:
     *   red  -0x1F  -> 0x...FFE1 & 0x1F   = 0x001, 0x001F + 0x001 = 0x0020
     *   green -0x3E0 -> 0x...FC20 & 0x3E0 = 0x020, 0x03E0 + 0x020 = 0x0400
     *   blue -0x7C00 -> 0x...8400 & 0x7C00 = 0x400, 0x7C00 + 0x400 = 0x8000
     *   -> 0x0020|0x0400|0x8000 = 0x8420. */
    static const u16 cf[] = {0x7FFF}, ct[] = {0x0000}, cw[] = {0x8420};
    lerp("lerp level 32 negative steps carry through every field", 32, 1, cf, ct, cw);
    /* Level 16, 0x001F -> 0x0000: -31 * 0x800 = -63488, >> 12 (arithmetic,
     * rounds toward minus infinity) = -16 = 0x...FFF0, & 0x1F = 0x10;
     * 0x1F + 0x10 = 0x2F -> 0x002F. */
    static const u16 hf[] = {0x001F}, ht[] = {0x0000}, hw[] = {0x002F};
    lerp("lerp level 16 negative step rounds down and carries", 16, 1, hf, ht, hw);

    /* No bit 15 handling: only the three fields are recombined, so bit 15 of
     * from (or to) is not kept. Level 0, 0x8421 -> 0x8421: 0x0421.
     * Level 32, 0x0000 -> 0x8421: steps 0x01, 0x020, 0x0400 -> 0x0421. */
    static const u16 bf[] = {0x8421, 0x0000}, bt[] = {0x8421, 0x8421};
    static const u16 bw0[] = {0x0421, 0x0000}, bw32[] = {0x0421, 0x0421};
    lerp("lerp level 0 drops bit 15 of from", 0, 2, bf, bt, bw0);
    lerp("lerp level 32 drops bit 15 of to", 32, 2, bf, bt, bw32);

    /* Count 0 writes nothing. */
    lerp("lerp count 0 writes nothing", 16, 0, from, to, from);
}

int main(void) {
    fadeCases();
    lerpCases();
    if (failures) {
        fprintf(stderr, "palettetest: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("palettetest: %d checks passed\n", checks);
    return 0;
}
