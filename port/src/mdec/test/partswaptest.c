/*
 * The MDEC decoder's and the VLC decoder's world parts (mdec.c
 * mdecDecoderPartInit/Swap, vlc.c vlcPartInit/Swap; mdec.h "a world of its
 * own"): a fresh part is the power-on state, and a swap is its own inverse.
 *
 *   partswaptest
 *
 * The tables uploaded and the size limits set are the test's own values.
 */

#include "common.h"
#include "mdec/mdec.h"
#include "mdec/vlc.h"

#include <stdlib.h>
#include <string.h>

static int checks;
static int failures;

#include "test/check.h"

s32 DecDCTvlcSize(s32 size); /* vlc.c (the game's LIBPRESS header has it) */

static uint32_t words[32];

/* MDEC(2) with both quant tables, then MDEC(3) with the scale table, as
 * LIBPRESS uploads them (psx-spx "MDEC Commands"). */
static void tables(const uint8_t iq[2][64], const int16_t scale[64]) {
    memcpy(words, iq, 128);
    mdecCommand(0x40000001);
    mdecFeed(words, 32);
    memcpy(words, scale, 128);
    mdecCommand(0x60000000);
    mdecFeed(words, 32);
}

static void testDecoderPart(void) {
    uint8_t iq[2][64], gotIq[2][64], zeroIq[2][64];
    int16_t scale[64], gotScale[64], zeroScale[64];
    for (int i = 0; i < 64; i++) {
        iq[0][i] = (uint8_t)(i + 1);
        iq[1][i] = (uint8_t)(250 - 3 * i);
        scale[i] = (int16_t)(0x1234 + 0x101 * i - (i & 1) * 0x4000);
    }
    memset(zeroIq, 0, sizeof(zeroIq));
    memset(zeroScale, 0, sizeof(zeroScale));

    tables(iq, scale);
    mdecControl(MDEC_CTL_DMA0 | MDEC_CTL_DMA1);
    mdecGetTables(gotIq, gotScale);
    EXPECT(memcmp(gotIq, iq, sizeof(iq)) == 0);
    EXPECT(memcmp(gotScale, scale, sizeof(scale)) == 0);

    size_t size = mdecDecoderPartSize();
    EXPECT(size > 0);
    unsigned char* blob = malloc(size);
    unsigned char* fresh = malloc(size);
    if (blob == NULL || fresh == NULL) {
        EXPECT(!"out of memory");
        free(blob);
        free(fresh);
        return;
    }
    mdecDecoderPartInit(blob);
    mdecDecoderPartInit(fresh);
    EXPECT(memcmp(blob, fresh, size) == 0);

    /* Swapped in, the fresh part is the decoder at power-on. */
    mdecDecoderPartSwap(blob);
    mdecGetTables(gotIq, gotScale);
    EXPECT(memcmp(gotIq, zeroIq, sizeof(zeroIq)) == 0);
    EXPECT(memcmp(gotScale, zeroScale, sizeof(zeroScale)) == 0);
    EXPECT(mdecControlBits() == 0);
    EXPECT(!mdecBusy() && !mdecDecoding());
    EXPECT(memcmp(blob, fresh, size) != 0); /* it holds the uploaded state */

    /* Swapped back: the uploaded tables again, and the blob as fresh. */
    mdecDecoderPartSwap(blob);
    mdecGetTables(gotIq, gotScale);
    EXPECT(memcmp(gotIq, iq, sizeof(iq)) == 0);
    EXPECT(memcmp(gotScale, scale, sizeof(scale)) == 0);
    EXPECT(mdecControlBits() == (MDEC_CTL_DMA0 | MDEC_CTL_DMA1));
    EXPECT(memcmp(blob, fresh, size) == 0);

    /* A table uploaded inside the swapped-in part stays with that part. */
    uint8_t iq2[2][64];
    int16_t scale2[64];
    for (int i = 0; i < 64; i++) {
        iq2[0][i] = (uint8_t)(7 * i + 2);
        iq2[1][i] = (uint8_t)(i ^ 0x5A);
        scale2[i] = (int16_t)(-0x2000 + 0x77 * i);
    }
    mdecDecoderPartSwap(blob);
    tables(iq2, scale2);
    mdecDecoderPartSwap(blob);
    mdecGetTables(gotIq, gotScale);
    EXPECT(memcmp(gotIq, iq, sizeof(iq)) == 0);
    EXPECT(memcmp(gotScale, scale, sizeof(scale)) == 0);
    mdecDecoderPartSwap(blob);
    mdecGetTables(gotIq, gotScale);
    EXPECT(memcmp(gotIq, iq2, sizeof(iq2)) == 0);
    EXPECT(memcmp(gotScale, scale2, sizeof(scale2)) == 0);
    mdecDecoderPartSwap(blob);
    mdecGetTables(gotIq, gotScale);
    EXPECT(memcmp(gotIq, iq, sizeof(iq)) == 0);
    EXPECT(memcmp(gotScale, scale, sizeof(scale)) == 0);

    free(blob);
    free(fresh);
}

static void testVlcPart(void) {
    /* The part is two VlcStates and two u32 limits with no padding between
     * or after them, so a whole-blob memcmp compares only real fields. */
    EXPECT(vlcPartSize() == 2 * sizeof(VlcState) + 2 * sizeof(u32));

    /* The game's own limits: 5 and 7 words, stored as halfwords. */
    EXPECT(DecDCTvlcSize(5) == 0xFFFFFF);
    EXPECT(DecDCTvlcSize2(7) == 0xFFFFFF);

    size_t size = vlcPartSize();
    unsigned char* blob = malloc(size);
    unsigned char* fresh = malloc(size);
    if (blob == NULL || fresh == NULL) {
        EXPECT(!"out of memory");
        free(blob);
        free(fresh);
        return;
    }
    vlcPartInit(blob);
    vlcPartInit(fresh);
    EXPECT(memcmp(blob, fresh, size) == 0);

    /* Swapped in, a fresh part's limits are 0xFFFFFF (no limit). Setting 0
     * stores 0xFFFFFF again, so the part is left as it was. */
    vlcPartSwap(blob);
    EXPECT(DecDCTvlcSize(0) == 0xFFFFFF);
    EXPECT(DecDCTvlcSize2(0) == 0xFFFFFF);
    EXPECT(memcmp(blob, fresh, size) != 0); /* it holds the limits 10 and 14 */

    /* Swapped back: the game's limits again, and the blob as fresh. */
    vlcPartSwap(blob);
    EXPECT(DecDCTvlcSize(5) == 10);
    EXPECT(DecDCTvlcSize2(7) == 14);
    EXPECT(memcmp(blob, fresh, size) == 0);

    /* Limits set inside the swapped-in part stay with that part. */
    vlcPartSwap(blob);
    EXPECT(DecDCTvlcSize(3) == 0xFFFFFF);
    vlcPartSwap(blob);
    EXPECT(DecDCTvlcSize(5) == 10);
    vlcPartSwap(blob);
    EXPECT(DecDCTvlcSize(0) == 6);
    vlcPartSwap(blob);
    EXPECT(memcmp(blob, fresh, size) == 0);
    EXPECT(DecDCTvlcSize(0) == 10);
    EXPECT(DecDCTvlcSize2(0) == 14);

    free(blob);
    free(fresh);
}

int main(void) {
    testDecoderPart();
    testVlcPart();
    printf("partswaptest: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
