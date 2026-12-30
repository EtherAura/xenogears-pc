#ifndef PORT_EXTRAS_BATTLING_GEARS_H
#define PORT_EXTRAS_BATTLING_GEARS_H

#include "disc.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char name[24];
    char model[16];
    int unlock;
} XgBattlingGear;

/* The disc's Battling roster by Gear id. Returns 49, or 0 if either table
 * is missing. An unreadable name or model leaves just that field empty. */
int xgBattlingGears(XgDisc* disc, XgBattlingGear out[49]);
int xgBattlingGearOpen(const XgBattlingGear* gear, int progress, int all);

/* The model viewer needs only the program's names, even on a disc without
 * the unlock table. Returns 49 or 0 as above, with unlock left at zero. */
int xgBattlingGearNames(XgDisc* disc, XgBattlingGear out[49]);

#ifdef __cplusplus
}
#endif

#endif /* PORT_EXTRAS_BATTLING_GEARS_H */
