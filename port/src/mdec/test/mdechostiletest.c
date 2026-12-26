/* The MDEC's and the bitstream decoder's saved numbers (mdec.c, vlc.c) from a hostile state (system/test/statehostile.h):
 * what they make of them, then a macroblock, a table's upload and a frame's rest decoded with them. */
#include "../mdec.c"
#include "../vlc.c"

#include "system/test/statehostile.h"
#include "cd/test/statesame.h"

static int checks, failures;
#define CHECK_CONTEXT fprintf(stderr, "seed %llu, %s changed: ", (unsigned long long)seed, hostileChanged)
static uint64_t seed;
#include "test/check.h"

static u32 memory[8192]; /* the game's: the fed words, a frame's stream and its codes */

/* A frame's codes for the MDEC: DC-only blocks, then an end. */
static void feedDecode(uint32_t cmd, uint32_t words) {
    for (uint32_t i = 0; i < words; i++) memory[i] = 0xFE000400u + i % 16;
    mdecCommand(cmd | words);
    mdecFeed(memory, words);
}

static void decode(void) {
    uint8_t out[16 * 16 * 3];
    for (int i = 0; i < 4; i++) {
        memset(out, 0x5A, sizeof out);
        uint32_t n = mdecDecode(out);
        EXPECT(n <= sizeof out);
        mdecSkipPadding();
        mdecStatus();
    }
}

static void decoderChecks(void) {
    static const uint32_t commands[] = {0x30000000, 0x38000000, 0x20000000, 0x28000000};
    for (size_t k = 0; k < 6; k++) {
        uint8_t out[16 * 16 * 3];
        mdecControl(MDEC_CTL_RESET);
        if (k < 4) {
            feedDecode(commands[k], 64);
            mdecDecode(out); /* a macroblock out, the next begun */
            mdecFeed(memory, 5);
            mdecDecode(out);
        } else {
            mdecCommand(k == 4 ? 0x40000001 : 0x60000000);
            mdecFeed(memory, 7); /* a table half uploaded */
        }
        EXPECT(stateSame(mdecStateIo));
        hostileTake(mdecStateIo);
        EXPECT(hostileLoad(mdecStateIo, 0));
        for (int i = 0; i < 1500; i++) {
            seed = (uint64_t)i + 10000 * k + 1;
            if (!hostileLoad(mdecStateIo, seed)) continue;
            EXPECT(blockNo >= 0 && blockNo < 6 && coefIndex >= 0 && coefIndex < 64 && depth >= 0 && depth < 4);
            EXPECT(tableIndex < (kind == CMD_SCALE ? 64u : 128u) && qscale >= 0 && qscale < 64);
            EXPECT(kind == CMD_DECODE ? colour == (depth >= 2) : (highNext == 0 && (!colour || depth >= 2)));
            EXPECT(feedLeft == 0 || (feed >= memory && feed + feedLeft <= memory + sizeof memory / sizeof memory[0]));
            decode();
            mdecFeed(memory, 33);
            decode();
            mdecControl(MDEC_CTL_RESET);
            feedDecode(0x30000000, 40);
            decode();
        }
    }

    /* Targeted check: depth=2 with forged colour=0 must not leak 736 untouched stack bytes. */
    seed = 0;
    mdecControl(MDEC_CTL_RESET);
    feedDecode(0x30000000, 16);
    hostileTake(mdecStateIo);
    {
        int zero = 0, one = 1;
        uint8_t out[16 * 16 * 3];
        int untouched = 0;
        EXPECT(stateWith(mdecStateIo, "colour", 0, &zero, sizeof zero));
        EXPECT(colour == 1);
        memset(out, 0x5A, sizeof out);
        uint32_t n = mdecDecode(out);
        EXPECT(n == 768);
        for (uint32_t i = 32; i < n; i++) untouched += out[i] == 0x5A;
        EXPECT(untouched < 100);

        /* Also kind=CMD_NONE with forged highNext=1, depth=2, colour=0 must clear highNext. */
        statePut("kind", 0, &zero, NULL, sizeof zero);
        statePut("colour", 0, &zero, NULL, sizeof zero);
        statePut("highNext", 0, &one, NULL, sizeof one);
        statePut("coefIndex", 0, &one, NULL, sizeof one);
        EXPECT(hostileLoad(mdecStateIo, 0));
        EXPECT(highNext == 0);
        EXPECT(mdecDecode(out) == 0);

        /* Misaligned interior feed pointer (+1 byte) must be cleared rather than dereferenced. */
        {
            const uint32_t* oddFeed = (const uint32_t*)((const uint8_t*)memory + 1);
            uint32_t four = 4;
            hostileTake(mdecStateIo);
            statePut("feed", 0, &oddFeed, NULL, sizeof oddFeed);
            statePut("feedLeft", 0, &four, NULL, sizeof four);
            EXPECT(hostileLoad(mdecStateIo, 0));
            EXPECT(feed == NULL && feedLeft == 0);
        }
    }
}

/* The stream from the game's memory, in pieces: what is left of a frame goes on from the state's place. */
static void streamChecks(void) {
    u32* bs = memory + 4096;
    for (int i = 0; i < 4096; i++) bs[i] = 0x9A9A5555u * (u32)(i + 1);
    ((u16*)bs)[3] = 3;
    bs[600] = bs[601] = bs[602] = 0xFFFFFFFF; /* its end: ten ones in a DC's place */
    DecDCTvlcSize(40);
    DecDCTvlc(bs, memory);
    EXPECT(stateSame(vlcStateIo));
    hostileTake(vlcStateIo);

    /* Targeted checks: state1.dst near/at end of game memory and forged huge limit1. */
    seed = 0;
    {
        u16* nearEnd = (u16*)((u8*)memory + sizeof memory - 2);
        u16* tight = (u16*)((u8*)memory + sizeof memory - 130);
        u32 huge = 0xFFFFFFFFu;
        EXPECT(stateWith(vlcStateIo, "state1", offsetof(VlcState, dst), &nearEnd, sizeof nearEnd));
        EXPECT(state1.dst == NULL && state1.src == NULL);
        EXPECT(DecDCTvlc(NULL, NULL) == 0);

        EXPECT(stateWith(vlcStateIo, "state1", offsetof(VlcState, dst), &tight, sizeof tight));
        EXPECT(DecDCTvlc(NULL, NULL) == 0);

        EXPECT(stateWith(vlcStateIo, "limit1", 0, &huge, sizeof huge));
        EXPECT(limit1 <= VLC_LIMIT_MAX);

        /* Misaligned interior src/dst pointers (+1 byte) must be cleared before DecDCTvlc resumes. */
        {
            u16* oddSrc = (u16*)((u8*)memory + 1);
            u16* oddDst = (u16*)((u8*)memory + 65);
            EXPECT(stateWith(vlcStateIo, "state1", offsetof(VlcState, src), &oddSrc, sizeof oddSrc));
            EXPECT(state1.src == NULL && state1.dst == NULL);
            EXPECT(DecDCTvlc(NULL, NULL) == 0);

            EXPECT(stateWith(vlcStateIo, "state1", offsetof(VlcState, dst), &oddDst, sizeof oddDst));
            EXPECT(state1.src == NULL && state1.dst == NULL);
            EXPECT(DecDCTvlc(NULL, NULL) == 0);
        }
    }

    for (int i = 0; i < 20000; i++) {
        seed = (uint64_t)i + 1;
        if (!hostileLoad(vlcStateIo, seed)) continue;
        EXPECT(state1.used < 16 && state1.block <= 6 && state2.used < 16 && state2.block <= 6);
        EXPECT(limit1 == 0xFFFFFF || (limit1 >= 4 && limit1 <= VLC_LIMIT_MAX));
        EXPECT(limit2 == 0xFFFFFF || (limit2 >= 4 && limit2 <= VLC_LIMIT_MAX));
        EXPECT(state1.src == NULL || xgStateMemory(state1.src, sizeof(u16)));
        EXPECT(state1.dst == NULL || xgStateMemory(state1.dst, 65 * sizeof(u16)));
        EXPECT(state2.src == NULL || xgStateMemory(state2.src, sizeof(u16)));
        EXPECT(state2.dst == NULL || xgStateMemory(state2.dst, 65 * sizeof(u16)));
        if (i < 2000) {
            /* Resume directly with loaded state pointers (never overwriting src/dst). */
            DecDCTvlc(NULL, NULL);
            DecDCTvlc2(NULL, NULL, (u16*)vlcBuiltinTable());
        }
    }
}

int main(void) {
    hostileMemory(memory, sizeof memory);
    hostilePointer("feed", 0, 0);
    hostilePointer("state1", offsetof(VlcState, src), 0);
    hostilePointer("state1", offsetof(VlcState, dst), 0);
    hostilePointer("state2", offsetof(VlcState, src), 0);
    hostilePointer("state2", offsetof(VlcState, dst), 0);
    decoderChecks();
    streamChecks();
    printf("mdechostiletest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
