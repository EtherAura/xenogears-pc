#ifndef PC_HEROMENU_H
#define PC_HEROMENU_H

/*
 * The ready-made heroes in the game's own menu (port/src/system/heromenu.h):
 * the menu mode runs it in place of the debug picker, with the heroes as the
 * party of a game of their own, while the player's waits in memory.
 *
 *   port/src/system/heromenu.c     the request, that game's start and what the
 *                                  heroes wear afterwards (platform)
 *   port/src/game/main/heromenu.c  what the field does around its menu (main)
 */

#ifdef __cplusplus
extern "C" {
#endif

/* Platform, for the game. */
int pcHeroMenuBootMode(void); /* the menu mode for the heroes' boot, else -1 */
int pcHeroMenuOpen(void);     /* 1 while this boot is theirs */
int pcHeroMenuShop(void);     /* 1: it is the Gear shop, for the parts that the menu's Gear page doesn't change */
/* The Gear shop's list of a kind (0 armor, 1 frame, 2 engine): all that the Gear takes. The rows' number; ids and
 * kinds have the lists' 48. */
int pcHeroShopList(int gear, int kind, unsigned char* ids, unsigned char* kinds);
void pcHeroMenuClosed(void);  /* the menu is left: read the heroes, ask for the kept game */

/* Main: the menu mode (kernel.c gameModes): the heroes' menu, else the debug
 * picker's enterMenu. The restart's entry keeps the shown picture as the
 * menu's backdrop and boots; Drawn: 1 once the menu's own picture is there. */
void pcMenuMode(void);
void pcHeroMenuBoot(void);
int pcHeroMenuDrawn(void);

#ifdef __cplusplus
}
#endif

#endif
