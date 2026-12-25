/* New Game+ on synthetic states. The save offsets here are independent of
 * the field names the carry code uses. */
#include <stdio.h>
#include <string.h>

#include "system/newgameplus.h"

static int checks;
#include "test/check.h"

#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

enum {
    STATE_SIZE = 0x2358,
    ALL = NGPLUS_LEVELS | NGPLUS_ITEMS | NGPLUS_GOLD | NGPLUS_EQUIPMENT |
          NGPLUS_DEATHBLOWS | NGPLUS_ETHER | NGPLUS_GEARS
};

typedef struct {
    int first, last;
    unsigned what;
} Range;

static const Range weapon[] = {
    {0x00, 0x23, NGPLUS_EQUIPMENT}, {0x6A, 0x73, NGPLUS_EQUIPMENT}
};
static const Range member[] = {
    {0x3A, 0x53, NGPLUS_LEVELS},    {0x55, 0x55, NGPLUS_LEVELS},
    {0x58, 0x5F, NGPLUS_LEVELS},    {0x62, 0x63, NGPLUS_LEVELS},
    {0x77, 0x79, NGPLUS_LEVELS},
    {0x28, 0x33, NGPLUS_EQUIPMENT}, {0x74, 0x76, NGPLUS_EQUIPMENT},
    {0x7E, 0x7F, NGPLUS_EQUIPMENT}, {0x82, 0x83, NGPLUS_EQUIPMENT},
    {0x86, 0x87, NGPLUS_EQUIPMENT}, {0x8A, 0x8B, NGPLUS_EQUIPMENT},
    {0x8E, 0x8F, NGPLUS_EQUIPMENT}, {0xA1, 0xA1, NGPLUS_EQUIPMENT},
    {0x90, 0x9F, NGPLUS_DEATHBLOWS}
};
static const Range abilities[] = {
    {0x00, 0x01, NGPLUS_DEATHBLOWS}, {0x04, 0x05, NGPLUS_DEATHBLOWS},
    {0x02, 0x03, NGPLUS_ETHER},      {0x06, 0x07, NGPLUS_ETHER},
    {0x17, 0x17, NGPLUS_LEVELS}
};
static const Range state[] = {
    {0x0978, 0x0DF3, NGPLUS_GEARS},
    {0x0DF4, 0x0E97, NGPLUS_LEVELS}, /* Gear 7 */
    {0x0E98, 0x1647, NGPLUS_GEARS},
    {0x1924, 0x1927, NGPLUS_GOLD},
    {0x1D38, 0x1F8F, NGPLUS_EQUIPMENT},
    {0x1F90, 0x20BB, NGPLUS_ITEMS},
    {0x20BC, 0x22AF, NGPLUS_GEARS},
    {0x22B8, 0x2317, NGPLUS_EQUIPMENT | NGPLUS_GEARS}
};

typedef struct {
    u8 owner[STATE_SIZE];
    u8 value[STATE_SIZE];
} Carry;

static void ranges(Carry* out, const GameState* old, int dst, int src, const Range* list, int count) {
    for (int r = 0; r < count; r++) {
        for (int i = list[r].first; i <= list[r].last; i++) {
            out->owner[dst + i] |= list[r].what;
            out->value[dst + i] = ((const u8*)old)[src + i];
        }
    }
}

static int compare(const char* name, const GameState* got, const GameState* want) {
    const u8* a = (const u8*)got;
    const u8* b = (const u8*)want;
    for (int i = 0; i < STATE_SIZE; i++) {
        if (a[i] != b[i]) {
            fprintf(stderr, "%s at 0x%04X: got 0x%02X, expected 0x%02X\n", name, i, a[i], b[i]);
            return 1;
        }
    }
    return 0;
}

static int carry(const char* name, GameState* now, const GameState* old, unsigned what, const GameState* want) {
    GameState before = *old;
    newGamePlusCarry(now, old, what);
    if (compare("old changed", old, &before) || compare(name, now, want)) {
        fprintf(stderr, "%s, mask 0x%02X, old flags 0x%04X\n", name, what, before.m22B6_gameFlags);
        return 1;
    }
    return 0;
}

/* Repeat OPX_D0 and OPX_E1 on carried records. Compare the whole result
 * of each assignment with the expected source, including the fresh bytes. */
static int storyCopies(GameState* now, const GameState* want) {
    now->m26C_party[9] = now->m26C_party[2];
    now->m16C0_abilities[9] = now->m16C0_abilities[2];
    now->m26C_party[10] = now->m26C_party[6];
    now->m16C0_abilities[10] = now->m16C0_abilities[6];
    now->m978_gears[10] = now->m978_gears[2];
    CHECK(memcmp(&now->m26C_party[9], &want->m26C_party[2], 0xA4) == 0);
    CHECK(memcmp(&now->m16C0_abilities[9], &want->m16C0_abilities[2], 0x20) == 0);
    CHECK(memcmp(&now->m26C_party[10], &want->m26C_party[6], 0xA4) == 0);
    CHECK(memcmp(&now->m16C0_abilities[10], &want->m16C0_abilities[6], 0x20) == 0);
    CHECK(memcmp(&now->m978_gears[10], &want->m978_gears[2], 0xA4) == 0);
    return 0;
}

static int masks(u16 flags, int source2, int source6) {
    GameState fresh, old;
    Carry expected = {0};
    u8 changed[STATE_SIZE] = {0};
    /* Disjoint patterns, with different bytes in the same field of each record. */
    for (int i = 0; i < STATE_SIZE; i++) {
        ((u8*)&fresh)[i] = 128 + i % 127;
        ((u8*)&old)[i] = 1 + i % 127;
    }
    fresh.m22B6_gameFlags = 0;
    old.m22B6_gameFlags = flags;
    memset(fresh.m2026_inventory0Ids, 5, 150);
    fresh.m2026_inventory0Ids[149] = 108;
    fresh.m1F90_inventory0Counts[149] = 1;
    memset(old.m2026_inventory0Ids, 1, 150);
    old.m2026_inventory0Ids[0] = 75;
    old.m1F90_inventory0Counts[0] = 2;
    for (int i = 0; i < 100; i++) old.m2120_inventory3Ids[i] = i + 1;

    ranges(&expected, &old, 0, 0, state, COUNT(state));
    for (int i = 0; i < 9; i++) {
        int src = i == 2 ? source2 : i == 6 ? source6 : i;
        int base = 0x26C + i * 0xA4;
        ranges(&expected, &old, base, base, weapon, COUNT(weapon));
        ranges(&expected, &old, base, 0x26C + src * 0xA4, member, COUNT(member));
        ranges(&expected, &old, 0x16C0 + i * 0x20, 0x16C0 + src * 0x20, abilities, COUNT(abilities));
        memcpy(expected.value + base + 0x4C, expected.value + base + 0x4E, 2);
        memcpy(expected.value + base + 0x50, expected.value + base + 0x52, 2);
    }
    for (int i = 0; i < 20; i++) {
        int base = 0x978 + i * 0xA4;
        memcpy(expected.value + base + 0x38, expected.value + base + 0x3A, 2);
        memcpy(expected.value + base + 0x60, expected.value + base + 0x64, 4);
    }
    memset(expected.value + 0x1F90, 0, 300);
    const u8 ids[] = {108, 75, 1}, counts[] = {1, 2, 99};
    memcpy(expected.value + 0x2026, ids, sizeof ids);
    memcpy(expected.value + 0x1F90, counts, sizeof counts);
    expected.value[0x2120 + 42] = 0;
    expected.value[0x20BC + 42] = 0;

    for (unsigned what = 0; what <= ALL; what++) {
        GameState now = fresh, want = fresh;
        for (int i = 0; i < STATE_SIZE; i++) {
            if (expected.owner[i] & what) ((u8*)&want)[i] = expected.value[i];
        }
        CHECK(carry("pattern", &now, &old, what, &want) == 0);
        if (what && !(what & (what - 1))) {
            for (int i = 0; i < STATE_SIZE; i++) {
                if (((u8*)&now)[i] != ((u8*)&fresh)[i]) changed[i] |= what;
            }
        }
        if (what == ALL) CHECK(storyCopies(&now, &want) == 0);
    }
    /* Every carried byte differs from fresh. Only ammo changes under two single switches. */
    for (int i = 0; i < STATE_SIZE; i++) {
        int ammo = i >= 0x22B8 && i <= 0x2317;
        if (changed[i] != expected.owner[i] || (!ammo && (changed[i] & (changed[i] - 1)))) {
            fprintf(stderr, "owners at 0x%04X: got 0x%02X, expected 0x%02X\n", i, changed[i], expected.owner[i]);
            return 1;
        }
    }
    return 0;
}

static int items(void) {
    GameState now = {0}, old = {0}, want = {0};
    /* Empty by id, empty by count, a field removal, keys and both edges of each allowed range. */
    const u8 ids[]    = {0, 69, 70, 71, 72, 73, 74, 75, 76, 108, 109, 255, 1, 0, 69, 8,  8,  9, 10};
    const u8 counts[] = {6,  4,  2,  3, 99,  0,  1,  3,  9,   6,   2,   0, 5, 0,  3, 70, 50, 255, 100};
    memcpy(old.m2026_inventory0Ids, ids, sizeof ids);
    memcpy(old.m1F90_inventory0Counts, counts, sizeof counts);
    old.m2026_inventory0Ids[149] = 73;
    old.m1F90_inventory0Counts[149] = 3;
    now.m2026_inventory0Ids[1] = 76;
    now.m1F90_inventory0Counts[1] = 1;
    now.m2026_inventory0Ids[2] = 1;
    now.m1F90_inventory0Counts[2] = 8;
    now.m2026_inventory0Ids[148] = 70;
    now.m1F90_inventory0Counts[148] = 1;
    const u8 wantIds[]    = {76, 70, 69, 72, 74, 75, 1,  8,  9, 10, 73};
    const u8 wantCounts[] = { 1,  1,  7, 99,  1,  3, 5, 99, 99, 99,  3};
    memcpy(want.m2026_inventory0Ids, wantIds, sizeof wantIds);
    memcpy(want.m1F90_inventory0Counts, wantCounts, sizeof wantCounts);
    return carry("gaps, keys and counts", &now, &old, NGPLUS_ITEMS, &want);
}

static int fullList(void) {
    GameState now = {0}, old = {0}, want = {0};
    /* Two copies of every id up to 75, with the new game's keys already present. */
    for (int i = 0; i < 150; i++) {
        old.m2026_inventory0Ids[i] = i % 75 + 1;
        old.m1F90_inventory0Counts[i] = 1;
    }
    for (int i = 0; i < 35; i++) {
        now.m2026_inventory0Ids[i] = i < 2 ? 70 + i : 74 + i;
        now.m1F90_inventory0Counts[i] = 1;
    }
    want = now;
    for (int i = 0; i < 73; i++) {
        want.m2026_inventory0Ids[35 + i] = i < 69 ? i + 1 : i + 3;
        want.m1F90_inventory0Counts[35 + i] = 2;
    }
    return carry("full inventory", &now, &old, NGPLUS_ITEMS, &want);
}

int main(void) {
    CHECK(sizeof(GameState) == STATE_SIZE);
    CHECK(ALL == 127);
    CHECK(masks(0, 2, 6) == 0);
    CHECK(masks(0x2000, 9, 6) == 0);
    CHECK(masks(0x1000, 2, 10) == 0);
    CHECK(masks(0x3000, 9, 10) == 0);
    CHECK(items() == 0);
    CHECK(fullList() == 0);
    printf("New Game+ carry: 128 masks, four flag combinations, %d checks ok\n", checks);
    return 0;
}
