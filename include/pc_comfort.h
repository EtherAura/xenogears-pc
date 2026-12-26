#ifndef PC_COMFORT_H
#define PC_COMFORT_H

#ifdef PLATFORM_PC
#include <common.h>

/* Item ids in increasing order with all empty slots (id 0) at the end. */
s32 pcComfortItemsByKind(const u8* ids, s32 slots);
/* Move each count with its id, ordered by rank[id], then id, then empty slots. */
void pcComfortSortSlots(u8* ids, u8* counts, s32 slots, const u8 rank[256]);
/* Square on the Item page. Returns 0 for an empty inventory. */
s32 pcComfortSortItems(void);
#endif

#endif
