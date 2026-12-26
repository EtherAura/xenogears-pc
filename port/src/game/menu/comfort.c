/* Square on the Item page moves the same pairs of bytes as swapInventorySlots. */
#include "pc_comfort.h"
#include "main/dialog.h"
#include "main/game_state.h"
#include "pc_gametext.h"

s32 pcComfortItemsByKind(const u8* ids, s32 slots) {
    s32 i;
    for (i = 1; i < slots; i++) {
        if (ids[i] && (!ids[i - 1] || ids[i] < ids[i - 1])) return 0;
    }
    return 1;
}

void pcComfortSortSlots(u8* ids, u8* counts, s32 slots, const u8 rank[256]) {
    s32 i, j;
    for (i = 1; i < slots; i++) {
        u8 id = ids[i], count = counts[i];
        if (!id) continue;
        for (j = i; j > 0; j--) {
            u8 prev = ids[j - 1];
            if (prev && (rank[prev] < rank[id] || (rank[prev] == rank[id] && prev <= id))) break;
            ids[j] = prev;
            counts[j] = counts[j - 1];
        }
        ids[j] = id;
        counts[j] = count;
    }
}

s32 pcComfortSortItems(void) {
    u8* ids = gameState.m2026_inventory0Ids;
    s32 slots = sizeof(gameState.m2026_inventory0Ids);
    u8 rank[256] = {0}; /* All ranks equal gives the disc's kind order by item number. */

    /* The list itself decides the next order, including after a load or a manual move. */
    if (pcComfortItemsByKind(ids, slots)) {
        const u8* names[256] = {0};
        s32 i, other;
        if (!ids[0]) return 0;
        /* Rank each distinct id by the number of names that precede it. */
        for (i = 0; i < slots && ids[i]; i++) {
            u8 id = ids[i];
            if (names[id]) continue;
            names[id] = getUsableItemName(id);
            for (other = 1; other < id; other++) {
                s32 order;
                if (!names[other]) continue;
                order = pcGameTextCompare(names[id], names[other]);
                if (order > 0) rank[id]++;
                if (order < 0) rank[other]++;
            }
        }
    }
    pcComfortSortSlots(ids, gameState.m1F90_inventory0Counts, slots, rank);
    return 1;
}
