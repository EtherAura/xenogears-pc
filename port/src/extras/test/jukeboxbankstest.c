/* The jukebox's sample bank lists (jukebox_banks.c) on made-up SMDS and SEDS
 * data, with made-up driver tables: no disc, sandbox or driver. */
#include "jukebox.h"
#include <stdio.h>
#include <string.h>

/* The driver's tables, the test's own values: every op two bytes long but
 * 0xA0 (three) and 0x91 (none listed: the walker steps one byte); a note's
 * length byte is followed by one more byte when its entry is 0 (entry 5). */
unsigned char opcodeSizes[0x80];
unsigned char noteDeltaTimeTable[12 * 19];

static int checks;
#include "test/check.h"

static void put(uint8_t* d, int at, const uint8_t* bytes, int count) {
    memcpy(d + at, bytes, (size_t)count);
}

static void put16(uint8_t* d, int at, int v) {
    d[at] = (uint8_t)(v & 0xFF);
    d[at + 1] = (uint8_t)(v >> 8);
}

/* An SMDS of `tracks` tracks at `offsets`, default bank `bank`. */
static void smds(uint8_t* d, int size, int bank, int tracks, const int* offsets) {
    memset(d, 0, (size_t)size);
    memcpy(d, "smds", 4);
    d[0x14] = (uint8_t)tracks;
    put16(d, 0x16, bank);
    for (int t = 0; t < tracks; t++) {
        put16(d, 0x22 + 2 * t, offsets[t]);
    }
}

static void fill(int* banks, int count) {
    for (int i = 0; i < count; i++) {
        banks[i] = -1;
    }
}

int main(void) {
    uint8_t d[0x100];
    int banks[16];
    int n;

    for (int i = 0; i < 0x80; i++) {
        opcodeSizes[i] = 2;
    }
    opcodeSizes[0xA0 - 0x80] = 3;
    opcodeSizes[0x91 - 0x80] = 0;
    for (int i = 0; i < 12 * 19; i++) {
        noteDeltaTimeTable[i] = (unsigned char)(1 + i % 7);
    }
    noteDeltaTimeTable[5] = 0;

    /* Two tracks. Track 0: a note; a note with a length byte of its own (0xFC,
     * not an op); 0xFE 9; 0xFC 3; an op with two operands (0xFC 0x20 inside);
     * a one-byte op; 0xFE 9 again; 0xFC 3 again; the end (0x90); then a 0xFC
     * past the end. Track 1: 0xFE 7 (the default bank), 0xFC 4, the end. */
    {
        static const uint8_t track0[] = {0x10, 1, 0x10, 5, 0xFC, 0xFE, 9, 0xFC, 3, 0xA0, 0xFC, 0x20, 0x91,
                                         0xFE, 9, 0xFC, 3, 0x90, 0xFC, 11, 0x90};
        static const uint8_t track1[] = {0xFE, 7, 0xFC, 4, 0x90};
        static const int offsets[] = {0x40, 0x80};
        smds(d, sizeof(d), 7, 2, offsets);
        put(d, 0x40, track0, sizeof(track0));
        put(d, 0x80, track1, sizeof(track1));
        fill(banks, 16);
        n = xgJbScoreBanks(d, sizeof(d), banks, 16);
        CHECK(n == 4);
        CHECK(banks[0] == 7 && banks[1] == 9 && banks[2] == 3 && banks[3] == 4);
        CHECK(banks[4] == -1);

        /* Truncation: at most `max` banks, none written past banks[max-1]. */
        fill(banks, 16);
        n = xgJbScoreBanks(d, sizeof(d), banks, 2);
        CHECK(n == 2 && banks[0] == 7 && banks[1] == 9 && banks[2] == -1 && banks[3] == -1);
        fill(banks, 16);
        n = xgJbScoreBanks(d, sizeof(d), banks, 1);
        CHECK(n == 1 && banks[0] == 7 && banks[1] == -1);
        fill(banks, 16);
        n = xgJbScoreBanks(d, sizeof(d), banks, 0);
        CHECK(n == 0 && banks[0] == -1);

        /* Not a score: nothing. */
        d[0] = 'x';
        CHECK(xgJbScoreBanks(d, sizeof(d), banks, 16) == 0);
        d[0] = 's';
        CHECK(xgJbScoreBanks(d, 0x23, banks, 16) == 0);
    }

    /* A note whose length byte is past the table (228 and 255) ends its track:
     * the 0xFC after it is not reached. Its last entry (227) is still a note.
     * Another track is still read. */
    {
        static const uint8_t past228[] = {0x10, 228, 0xFC, 13, 0x90};
        static const uint8_t past255[] = {0x10, 2, 0x20, 255, 0xFC, 14, 0x90};
        static const uint8_t last227[] = {0x10, 227, 0xFC, 15, 0x90};
        static const int offsets[] = {0x40, 0x60, 0x80};
        smds(d, sizeof(d), 7, 3, offsets);
        put(d, 0x40, past228, sizeof(past228));
        put(d, 0x60, past255, sizeof(past255));
        put(d, 0x80, last227, sizeof(last227));
        fill(banks, 16);
        n = xgJbScoreBanks(d, sizeof(d), banks, 16);
        CHECK(n == 2 && banks[0] == 7 && banks[1] == 15 && banks[2] == -1);
    }

    /* A note at the data's last byte, and a track offset past the data: no read past it. */
    {
        static const int offsets[] = {0xFF, 0x200};
        smds(d, sizeof(d), 7, 2, offsets);
        d[0xFF] = 0x10;
        fill(banks, 16);
        n = xgJbScoreBanks(d, sizeof(d), banks, 16);
        CHECK(n == 1 && banks[0] == 7);
    }

    /* An SEDS of two effects, two tracks each, default bank 2. Effect 0: 0xFC 5
     * and no second track; effect 1: 0xFE 6, then 0xFC 8 and 0xFC 5. */
    {
        static const uint8_t e0[] = {0xFC, 5, 0x90};
        static const uint8_t e1a[] = {0xFE, 6, 0x90};
        static const uint8_t e1b[] = {0xFC, 8, 0x10, 3, 0xFC, 5, 0x90};
        memset(d, 0, sizeof(d));
        memcpy(d, "seds", 4);
        put16(d, 0x12, 2);
        put16(d, 0x16, 2);
        put16(d, 0x20, 0x40);
        put16(d, 0x22, 0);
        put16(d, 0x24, 0x50);
        put16(d, 0x26, 0x60);
        put(d, 0x40, e0, sizeof(e0));
        put(d, 0x50, e1a, sizeof(e1a));
        put(d, 0x60, e1b, sizeof(e1b));

        fill(banks, 16);
        n = xgJbEffectBanks(d, sizeof(d), 0, banks, 16);
        CHECK(n == 2 && banks[0] == 2 && banks[1] == 5 && banks[2] == -1);
        fill(banks, 16);
        n = xgJbEffectBanks(d, sizeof(d), 1, banks, 16);
        CHECK(n == 4 && banks[0] == 2 && banks[1] == 6 && banks[2] == 8 && banks[3] == 5 && banks[4] == -1);
        fill(banks, 16);
        n = xgJbEffectBanks(d, sizeof(d), 1, banks, 2);
        CHECK(n == 2 && banks[0] == 2 && banks[1] == 6 && banks[2] == -1);

        /* Effects out of range, and a score passed as effects: nothing. */
        fill(banks, 16);
        CHECK(xgJbEffectBanks(d, sizeof(d), 2, banks, 16) == 0);
        CHECK(xgJbEffectBanks(d, sizeof(d), -1, banks, 16) == 0);
        CHECK(banks[0] == -1);

        /* The whole bank: every effect's banks, each once. */
        fill(banks, 16);
        n = xgJbScoreBanks(d, sizeof(d), banks, 16);
        CHECK(n == 4 && banks[0] == 2 && banks[1] == 5 && banks[2] == 6 && banks[3] == 8);

        memcpy(d, "smds", 4);
        CHECK(xgJbEffectBanks(d, sizeof(d), 0, banks, 16) == 0);
    }

    printf("Jukebox banks: %d checks passed\n", checks);
    return 0;
}
