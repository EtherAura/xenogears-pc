#ifndef PORT_EXTRAS_FINDS_H
#define PORT_EXTRAS_FINDS_H

#include "gallery.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { XG_FIND_CHEST, XG_FIND_GIFT };
#define XG_FIND_ITEMS 16

typedef struct {
    int kind;
    int room, room2;   /* second room sharing the same chest, or -1 */
    int actor;         /* in the first room */
    int variable, bit; /* saved field variable 0..511, bit 0..15 */
    int itemCount;
    uint16_t items[XG_FIND_ITEMS]; /* category in the high byte, number in the low byte */
} XgFind;

/* Field inventory order (card/savecheck.c) to the XgBeastDrop category
 * used by xgBeastItemName. Only the Gear categories have the same id. */
static inline int xgFindItemCategory(uint16_t item) {
    static const int category[] = {2, 0, 1, 3, 4};
    unsigned kind = item >> 8;
    return kind < 5 ? category[kind] : -1;
}

/* Read a room without executing it. Return the number written (up to max),
 * or -1 on error. Count each item command with unresolved contents or
 * marks once in *uncertain, if supplied. Gifts are already grouped. */
int xgFindsOfScript(const XgFieldScript* s, int room, XgFind* out, int max, int* uncertain);
/* Combine consecutive rewards for one gift mark in a room, and single-item
 * chests with the same mark and item in different rooms, in place. Return
 * the remaining count, or -1 if a gift would exceed XG_FIND_ITEMS. */
int xgFindsMerge(XgFind* finds, int count);

typedef struct XgFindsScan XgFindsScan;
typedef struct {
    int room, actor, pc, variable; /* the 8C and its item variable, -1 for a literal */
} XgFindUncertain;

/* The scan borrows Disc 1. Pointers into it last until the next step or free. */
XgFindsScan* xgFindsBegin(XgDisc* disc1);
int xgFindsStep(XgFindsScan* scan, int rooms); /* 0 more, 1 complete, -1 on error */
double xgFindsProgress(const XgFindsScan* scan); /* 0..1 */
int xgFindsCount(const XgFindsScan* scan);
const XgFind* xgFindsGet(const XgFindsScan* scan, int i);
int xgFindsUncertain(const XgFindsScan* scan);
const XgFindUncertain* xgFindsUncertainGet(const XgFindsScan* scan, int i);
void xgFindsFree(XgFindsScan* scan);

#ifdef __cplusplus
}
#endif
#endif
