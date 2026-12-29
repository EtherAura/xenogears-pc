#ifndef PORT_SYSTEM_HEROMENU_H
#define PORT_SYSTEM_HEROMENU_H

/*
 * Ready-made heroes in the game's own menu (xg-htn.63.12.12): the player's
 * game waits in memory (stateimage.h), the menu mode starts with the heroes
 * as the party and everything they may wear in the bag. When the menu is
 * left, what the player changed there becomes their choices by hand in the
 * setting that keeps the heroes, the kept game comes back and the page they
 * were chosen on opens again (uihooks.h uiHeroMenuBack).
 *
 * The Gear shop opens the same way for what only it changes: a Gear's frame,
 * engine and armor.
 *
 * XG_HERO_MENU=<vblank>:<level>.<id>[.<id>[.<id>]][:gears]: opened from the
 * start with those heroes, with :gears the Gear shop (headless runs).
 */

#include "card/heroes.h"

#ifdef __cplusplus
extern "C" {
#endif

int pcHeroMenuAvailable(const char** why); /* 0 with why (a sentence) where it cannot open now */
/* Asks for the menu with those heroes, as the page's record is made of them
 * (nothing by hand that does not fit). setting: the settings key that keeps
 * them, NULL for none (no page either). 1 when asked. */
enum { XG_HERO_MENU_EQUIP, XG_HERO_MENU_GEARS };
int pcHeroMenuStart(const XgHeroLoadout* heroes, const char* setting, int which);
int pcHeroMenuGears(const XgHeroLoadout* heroes); /* somebody's Gear can go to the Gear shop */
int pcHeroMenuActive(void); /* asked for, open or on its way back */
/* The two loads around the menu: no picture of them is shown (gpu/vk_present.c)
 * and nobody waits for the disc (cd/drive.c). */
int pcHeroMenuHidden(void);
int pcHeroMenuStartState(void); /* options.c portStartState: its game, 1 when this boot is the menu's */
/* The game's reset by its buttons (reset.c) ends the menu; what was changed
 * in it since it opened is dropped, as a reset drops what was not saved. */
void pcHeroMenuSoftReset(void);
void pcHeroMenuVBlank(void); /* every vblank (netplay.c netplayPace) */

#ifdef __cplusplus
}
#endif

#endif
