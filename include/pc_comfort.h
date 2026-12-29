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
/* The strongest number among the rows (powers and allowed go by row), or 0 when none is stronger than the
 * one in use. The lower number wins a tie. No weapon in use (0) counts as power 0. */
u8 pcComfortStrongest(const u8* ids, const u8* counts, const u8* powers, const u8* allowed, s32 slots,
                      u8 inUse, u8 inUsePower);
/* Square on the Equipment page: the strongest weapon owned that the member in this party slot, or the
 * member's Gear, can carry. 0 when none is stronger, and always for member 4, who carries guns. */
u8 pcComfortStrongestWeapon(u8 slot, u8 isGear);

/* The button and what it does, on both pages while Comfort buttons are on. */
enum { PC_COMFORT_ITEM = 1, PC_COMFORT_EQUIP };
/* Item page: into the free half of the selected item's description image, before its upload. NULL: the slot is
 * empty and has no image. */
void pcComfortItemHint(u16* image);
/* Equipment page, every frame: in the description's box while it is empty and Square works there. */
void pcComfortEquipHint(u8 slot, u8 listMode);
void pcComfortHintClear(void);        /* the page is left, or a description takes the box */
void pcComfortHintShade(u8 mode);     /* setItemMenuShadeMode */
void pcComfortHintDraw(s32 page);
#endif

#endif
