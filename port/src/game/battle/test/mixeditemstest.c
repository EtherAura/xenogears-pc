/* A mixed match's item lists (port/src/game/battle/mixeditems.c) on synthetic counts and ids: using an item, and
 * the per-id inventory the enemy fighters' Item menu reads. */
#include <stdio.h>
#include <string.h>
#include "common.h"
#include "game/battle/versus.h"
#include "system/arena_roster.h"

static int checks;
#include "test/check.h"

static u8 counts[ARENA_ROSTER_ITEMS];
static u8 ids[ARENA_ROSTER_ITEMS];

static void clear(void) {
    memset(counts, 0, sizeof(counts));
    memset(ids, 0, sizeof(ids));
}

static int lastUnit(void) {
    /* The last unit used: count and id both 0, as the game's own use leaves a slot (executeItem). */
    clear();
    ids[0] = 5;
    counts[0] = 2;
    ids[1] = 7;
    counts[1] = 1;
    pcVersusMixedListUse(counts, ids, 7);
    CHECK(counts[1] == 0 && ids[1] == 0);
    CHECK(counts[0] == 2 && ids[0] == 5);
    pcVersusMixedListUse(counts, ids, 5);
    CHECK(counts[0] == 1 && ids[0] == 5);
    pcVersusMixedListUse(counts, ids, 5);
    CHECK(counts[0] == 0 && ids[0] == 0);
    return 0;
}

static int nothingToUse(void) {
    u8 before[2][ARENA_ROSTER_ITEMS];

    /* An entry at count 0 that kept its id, and an item absent from the list: nothing changes. */
    clear();
    ids[3] = 9;
    counts[3] = 0;
    ids[4] = 2;
    counts[4] = 3;
    memcpy(before[0], counts, sizeof(counts));
    memcpy(before[1], ids, sizeof(ids));
    pcVersusMixedListUse(counts, ids, 9);
    CHECK(memcmp(before[0], counts, sizeof(counts)) == 0 && memcmp(before[1], ids, sizeof(ids)) == 0);
    pcVersusMixedListUse(counts, ids, 0x11);
    CHECK(memcmp(before[0], counts, sizeof(counts)) == 0 && memcmp(before[1], ids, sizeof(ids)) == 0);
    return 0;
}

static int repeatedIds(void) {
    /* The same id in three entries, the first empty: only the first with a count loses one. */
    clear();
    ids[2] = 4;
    counts[2] = 0;
    ids[6] = 4;
    counts[6] = 2;
    ids[10] = 4;
    counts[10] = 5;
    pcVersusMixedListUse(counts, ids, 4);
    CHECK(counts[2] == 0 && counts[6] == 1 && counts[10] == 5);
    CHECK(ids[2] == 4 && ids[6] == 4 && ids[10] == 4);
    pcVersusMixedListUse(counts, ids, 4);
    CHECK(counts[6] == 0 && ids[6] == 0 && counts[10] == 5 && ids[10] == 4);
    pcVersusMixedListUse(counts, ids, 4);
    CHECK(counts[10] == 4 && ids[10] == 4);
    return 0;
}

static int inventory(void) {
    u8 inv[ARENA_ROSTER_ITEMS];
    int i;

    clear();
    memset(inv, 0xAA, sizeof(inv)); /* cleared first */
    ids[0] = 1;
    counts[0] = 3;
    ids[1] = 1;
    counts[1] = 4; /* summed: 7 */
    ids[2] = 0x30;
    counts[2] = 60;
    ids[3] = 0x30;
    counts[3] = 60; /* 120, capped at 99 */
    ids[4] = 0;
    counts[4] = 9; /* id 0: skipped */
    ids[5] = 0x31;
    counts[5] = 8; /* above ARENA_ROSTER_ITEMS: skipped */
    ids[6] = 0xFF;
    counts[6] = 8;
    ids[7] = 0x10;
    counts[7] = 0; /* listed, none left */
    pcVersusMixedListItems(counts, ids, inv);
    CHECK(inv[0] == 7);
    CHECK(inv[0x30 - 1] == 99);
    CHECK(inv[0x10 - 1] == 0);
    for (i = 0; i < ARENA_ROSTER_ITEMS; i++) {
        if (i != 0 && i != 0x30 - 1) CHECK(inv[i] == 0);
    }
    /* The lists are read only. */
    CHECK(counts[0] == 3 && ids[5] == 0x31 && counts[4] == 9);
    return 0;
}

int main(void) {
    if (lastUnit() || nothingToUse() || repeatedIds() || inventory()) {
        return 1;
    }
    printf("mixeditems: %d checks passed\n", checks);
    return 0;
}
