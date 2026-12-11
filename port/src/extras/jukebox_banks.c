/*
 * The sample banks a score (SMDS) or effect bank (SEDS) uses (jukebox.h,
 * xgJbScoreBanks and xgJbEffectBanks): a read of the data alone, with no
 * sandbox, world or driver call, so a test links it with tables of its own
 * (test/jukeboxbankstest.c).
 */

#include "jukebox.h"

#include <string.h>

/* The sound driver's tables (src/main/sound_data.c). */
extern unsigned char opcodeSizes[0x80];         /* an op's length with its operands */
extern unsigned char noteDeltaTimeTable[12 * 19]; /* a note's length; 0: a byte follows */

static uint16_t rd16(const uint8_t* p) {
    return (uint16_t)(p[0] | p[1] << 8);
}

static void addBank(int* banks, int* n, int max, int bank) {
    for (int i = 0; i < *n && i < max; i++) {
        if (banks[i] == bank) {
            return;
        }
    }
    if (*n < max) {
        banks[*n] = bank;
    }
    (*n)++;
}

/* One track's events, from `at` to its end (op 0x90): the banks it switches
 * to. The operand sizes are the driver's own (opcodeSizes, op byte
 * included); a note is a velocity, a length-and-key byte and, for the
 * lengths the table has as 0, a byte of its own. A length past the table
 * (damaged or modified data) ends the walk, as scoreLoops does
 * (tables_sound.c). */
static void walkTrack(const uint8_t* d, int size, int at, int* banks, int* n, int max) {
    int p = at;
    for (int steps = 0; p < size && steps < 100000; steps++) {
        int op = d[p];
        if (op < 0x80) {
            if (p + 1 >= size || d[p + 1] >= sizeof(noteDeltaTimeTable)) {
                return;
            }
            p += noteDeltaTimeTable[d[p + 1]] == 0 ? 3 : 2;
            continue;
        }
        if (op == 0x90) {
            return;
        }
        if ((op == 0xFC || op == 0xFE) && p + 1 < size) {
            addBank(banks, n, max, d[p + 1]);
        }
        int len = opcodeSizes[op - 0x80];
        p += len > 0 ? len : 1;
    }
}

int xgJbScoreBanks(const uint8_t* d, int size, int* banks, int max) {
    int n = 0;
    if (size >= 0x24 && memcmp(d, "smds", 4) == 0) {
        addBank(banks, &n, max, rd16(d + 0x16));
        int tracks = d[0x14];
        for (int t = 0; t < tracks && 0x22 + 2 * t + 2 <= size; t++) {
            int at = rd16(d + 0x22 + 2 * t);
            if (at != 0) {
                walkTrack(d, size, at, banks, &n, max);
            }
        }
    } else if (size >= 0x20 && memcmp(d, "seds", 4) == 0) {
        addBank(banks, &n, max, rd16(d + 0x16));
        int effects = rd16(d + 0x12);
        for (int i = 0; i < effects * 2 && 0x20 + 2 * i + 2 <= size; i++) {
            int at = rd16(d + 0x20 + 2 * i);
            if (at != 0) {
                walkTrack(d, size, at, banks, &n, max);
            }
        }
    }
    return n < max ? n : max;
}

int xgJbEffectBanks(const uint8_t* d, int size, int effect, int* banks, int max) {
    int n = 0;
    if (size < 0x20 || memcmp(d, "seds", 4) != 0 || effect < 0 || effect >= rd16(d + 0x12)) {
        return 0;
    }
    addBank(banks, &n, max, rd16(d + 0x16));
    for (int i = 0; i < 2 && 0x20 + 4 * effect + 2 * i + 2 <= size; i++) {
        int at = rd16(d + 0x20 + 4 * effect + 2 * i);
        if (at != 0) {
            walkTrack(d, size, at, banks, &n, max);
        }
    }
    return n < max ? n : max;
}
