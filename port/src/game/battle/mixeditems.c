/*
 * A mixed match's item lists (mirror.c pcVersusMixedItems, pcVersusMixedUseItem): the battle's own layout, a
 * count and an id per entry (battleEffectBF.m12_counts and m42_ids), ARENA_ROSTER_ITEMS entries. Nothing here
 * reads or writes the game: mirror.c passes the side's lists, and mixeditemstest.c links this file alone.
 */
#include "common.h"
#include "versus.h"
#include "../../system/arena_roster.h"

/* Per-id inventory: counts summed by id (id 1 at inventory[0]), each capped at 99; ids 0 and above
 * ARENA_ROSTER_ITEMS skipped. */
void pcVersusMixedListItems(const u8* counts, const u8* ids, u8* inventory) {
    int i;
    for (i = 0; i < ARENA_ROSTER_ITEMS; i++) inventory[i] = 0;
    for (i = 0; i < ARENA_ROSTER_ITEMS; i++) {
        if (ids[i] > 0 && ids[i] <= ARENA_ROSTER_ITEMS) {
            int count = inventory[ids[i] - 1] + counts[i];
            inventory[ids[i] - 1] = count < 99 ? count : 99;
        }
    }
}

/* One unit of an item used: the first entry with that id and a count loses one, and its id is cleared when
 * the count reaches 0, as the game's own use does (executeItem, src/battle/b_8008B478.c), so the item menu
 * (useItemInSlot: any slot with an id) no longer offers it and its count cannot wrap to 255. */
void pcVersusMixedListUse(u8* counts, u8* ids, int item) {
    int i;
    for (i = 0; i < ARENA_ROSTER_ITEMS; i++) {
        if (ids[i] == item && counts[i] != 0) {
            if (--counts[i] == 0) ids[i] = 0;
            return;
        }
    }
}
