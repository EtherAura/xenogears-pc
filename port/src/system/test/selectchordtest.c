/* Keep the port's Select tap and the battle's tap in step, with every
 * combination of controls that can keep Select from the game's pad. */
#include "common.h"
#include "system/gameplay.h"
#include "system/selectchord.h"

static int checks;
#include "test/check.h"

enum { SELECT = 0x100, START = 0x800, SHOULDERS = 15, SQUARE = 128, RESET = 0x90c };
static unsigned owners;
int speedControlHoldsSelect(void) { return owners & 1; }
int backlogHoldsSelect(void) { return owners & 2; }
int statePadHoldsSelect(void) { return owners & 4; }
int secondTextHoldsSelect(void) { return owners & 8; }
int photoHoldsSelect(void) { return owners & 16; }
int battleSpeedWaitsForSelect(void) { return owners & 64; }
int rewindWaitsForSelect(void) { return owners & 128; }
unsigned secondTextSwapButton(void) { return owners & 32 ? SELECT | 16 : 0; }

/* main/pad.c, as filled by the host for a digital pad. */
typedef struct {
    u8 m0_status, m1_type, m2_data[0x20];
} PadRecv;
PadRecv padReceiveBuffers[2];
extern u8 dpadButtonMapping[8];
s32 readPadButtons(s32 port);
s32 pcPadHeldRemapped(void);

static int previous, chord, taps;
static int sample(unsigned live, unsigned expected, int frames) {
    for (int i = 0; i < frames; i++) {
        unsigned out = selectChordFilter(live);
        if (out != expected) {
            fprintf(stderr, "owners %02x, buttons %04x, sample %d: got %04x, expected %04x\n",
                    owners, live, i, out, expected);
            return 1;
        }
        padReceiveBuffers[0].m2_data[0] = (u8)~(out >> 8);
        padReceiveBuffers[0].m2_data[1] = (u8)~out;
        CHECK((unsigned)readPadButtons(0) == expected);
        int held = pcPadHeldRemapped();
        taps += pcGameplaySelectTap(previous, held, &chord);
        previous = held;
    }
    return 0;
}

static int pairs(int length) {
    /* With nothing on the live word is unchanged, but the battle still
     * checks whether Select was pressed and released on its own. */
    unsigned select = owners ? 0 : SELECT;
    for (unsigned b = 1; b <= 0x8000; b <<= 1) {
        if (b == SELECT) continue;
        unsigned passed = (owners & 15) && (b & (SHOULDERS | SQUARE)) ? 0 : b;
        for (int together = 0; together < 2; together++) {
            for (int release = 0; release < 3; release++) {
                taps = 0;
                if (!together) CHECK(!sample(SELECT, select, length));
                CHECK(!sample(SELECT | b, select | passed, length));
                if (release == 1) CHECK(!sample(b, passed, length));
                if (release == 2) CHECK(!sample(SELECT, select, length));
                CHECK(!sample(0, 0, 8) && !taps);
            }
        }
        /* Partner first. Shoulders and Start work in either order. Square
         * held first belongs to the backlog when it has a filter. Movement
         * or run already in progress never costs a map press. */
        int lone = !(b & (SHOULDERS | START)) && !((owners & 15) && b == SQUARE);
        for (int release = 0; release < 3; release++) {
            taps = 0;
            CHECK(!sample(b, b, 10) && !sample(SELECT | b, select | b, length));
            if (release == 2) CHECK(!sample(SELECT, select, length));
            unsigned after = release == 1 ? b : 0;
            CHECK(!sample(after, owners && lone ? SELECT | after : after, 6));
            CHECK(!sample(0, 0, 2) && taps == lone);
        }
    }
    taps = 0;
    CHECK(!sample(SELECT, select, length) && !sample(0, owners ? SELECT : 0, 6));
    CHECK(!sample(0, 0, 2) && taps == 1);
    taps = 0;
    CHECK(!sample(SELECT, select, 1) && !sample(SELECT | START, select | START, 1));
    CHECK(!sample(RESET, RESET, 2) && !sample(0, 0, 8) && !taps);
    /* Start and the bumpers must never finish a reset with a delayed
     * Select, even if they arrive in the first sample after release. */
    for (int gap = 0; gap < 2; gap++) {
        CHECK(!sample(SELECT, select, 1));
        CHECK(!sample(0, owners ? SELECT : 0, gap));
        CHECK(!sample(RESET ^ SELECT, RESET ^ SELECT, 1) && !sample(0, 0, 8));
    }
    return 0;
}

int main(void) {
    padReceiveBuffers[0].m1_type = 0x41;
#if !VERSION_JP
    for (int i = 0; i < 4; i++) dpadButtonMapping[i] = i ^ 1;
#endif
    /* Everything off, all 16 bits and combinations keep their timing. */
    for (unsigned word = 0; word <= 0xffff; word++) CHECK(selectChordFilter(word) == word);
    CHECK(selectChordFilter(0) == 0);
    for (owners = 0; owners < 256; owners++) {
        CHECK(!pairs(1));
        CHECK(!pairs(30));
    }
    printf("selectchordtest: %d checks passed\n", checks);
    return 0;
}
