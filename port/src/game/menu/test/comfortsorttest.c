/* Inventory order after Square, independent of the page and button layout. */
#include <string.h>
#include "main/dialog.h"
#include "main/game_state.h"
#include "pc_comfort.h"
#include "pc_gametext.h"
#include "test/check.h"

static int checks;
GameState gameState;
enum { SLOTS = sizeof(gameState.m2026_inventory0Ids) };

static u8 names[256][2] = { [1] = "Z", [2] = "A", [3] = "A", [4] = "B", [5] = "C" };
u8* getUsableItemName(s32 id) { return names[id]; }
s32 pcGameTextCompare(const u8* a, const u8* b) { return a[0] - b[0]; }

static int sortAndExpect(int filled, const u8* ids, const u8* counts) {
    CHECK(pcComfortSortItems() == (filled != 0));
    for (int i = 0; i < SLOTS; i++) {
        CHECK(gameState.m2026_inventory0Ids[i] == (i < filled ? ids[i] : 0));
        CHECK(gameState.m1F90_inventory0Counts[i] == (i < filled ? counts[i] : 0));
    }
    return 0;
}

static int successivePresses(void) {
    u8* ids = gameState.m2026_inventory0Ids;
    u8* counts = gameState.m1F90_inventory0Counts;
    CHECK(sortAndExpect(0, NULL, NULL) == 0);
    ids[SLOTS - 1] = 1;
    counts[SLOTS - 1] = 99;
    CHECK(!pcComfortItemsByKind(ids, SLOTS));
    CHECK(sortAndExpect(1, (u8[]){1}, (u8[]){99}) == 0);
    CHECK(pcComfortItemsByKind(ids, SLOTS));
    CHECK(sortAndExpect(1, (u8[]){1}, (u8[]){99}) == 0);

    /* Even increasing ids need a kind sort when a slot is empty between them. */
    ids[1] = 2;
    counts[1] = 17;
    ids[3] = 3;
    counts[3] = 6;
    ids[10] = 4;
    counts[10] = 31;
    CHECK(!pcComfortItemsByKind(ids, SLOTS));
    const u8 kind[] = {1, 2, 3, 4}, byName[] = {2, 3, 4, 1}; /* 2 and 3 share a name. */
    const u8 kindCounts[] = {99, 17, 6, 31}, nameCounts[] = {17, 6, 31, 99};
    CHECK(sortAndExpect(4, kind, kindCounts) == 0);
    CHECK(pcComfortItemsByKind(ids, SLOTS));
    CHECK(sortAndExpect(4, byName, nameCounts) == 0);
    CHECK(!pcComfortItemsByKind(ids, SLOTS));
    CHECK(sortAndExpect(4, kind, kindCounts) == 0);
    CHECK(sortAndExpect(4, byName, nameCounts) == 0);
    ids[4] = 5;
    counts[4] = 8;
    CHECK(sortAndExpect(5, (u8[]){1, 2, 3, 4, 5}, (u8[]){99, 17, 6, 31, 8}) == 0);
    return 0;
}

static int fullInventory(void) {
    u8 ids[SLOTS], counts[SLOTS];
    for (int i = 0; i < SLOTS; i++) {
        ids[i] = i + 1;
        counts[i] = i % 99 + 1;
        names[ids[i]][0] = SLOTS - i;
        gameState.m2026_inventory0Ids[SLOTS - 1 - i] = ids[i];
        gameState.m1F90_inventory0Counts[SLOTS - 1 - i] = counts[i];
    }
    CHECK(sortAndExpect(SLOTS, ids, counts) == 0);
    CHECK(pcComfortSortItems() == 1);
    for (int i = 0; i < SLOTS; i++) {
        CHECK(gameState.m2026_inventory0Ids[i] == ids[SLOTS - 1 - i]);
        CHECK(gameState.m1F90_inventory0Counts[i] == counts[SLOTS - 1 - i]);
    }
    return 0;
}

static unsigned draw(void) {
    static u32 state = 1;
    state = state * 1664525u + 1013904223u;
    return state >> 16;
}

/* Consume one original pair per output slot. This also catches merging or losing duplicate ids. */
static int mixedLists(void) {
    u8 pairs[256][256] = {0};
    for (int trial = 0; trial < 4096; trial++) {
        u8 rank[256], ids[SLOTS], counts[SLOTS];
        for (int i = 0; i < 256; i++) rank[i] = draw() % 16;
        for (int i = 0; i < SLOTS; i++) {
            ids[i] = draw() % 4 ? (u8)draw() : 0;
            counts[i] = ids[i] ? draw() % 99 + 1 : 0;
            pairs[ids[i]][counts[i]]++;
        }
        pcComfortSortSlots(ids, counts, SLOTS, rank);
        for (int i = 0; i < SLOTS; i++) {
            u8 id = ids[i];
            CHECK(pairs[id][counts[i]] > 0);
            pairs[id][counts[i]]--;
            if (i && id) {
                u8 prev = ids[i - 1];
                CHECK(prev != 0);
                CHECK(rank[prev] < rank[id] || (rank[prev] == rank[id] && prev <= id));
            }
        }
    }
    return 0;
}

int main(void) {
    if (successivePresses() || fullInventory() || mixedLists()) return 1;
    printf("comfortsorttest: %d checks passed\n", checks);
    return 0;
}
