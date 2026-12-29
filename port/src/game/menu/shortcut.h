#ifndef PORT_MENU_SHORTCUT_H
#define PORT_MENU_SHORTCUT_H

#include "common.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Game thread only, including its UI and vblank callbacks. Entries are the
 * main menu's own: Save/Load, Gears, Ether, Items, Equipment, Status (1..6). */
int menuShortcutAllowed(void);
void menuShortcutAsk(int entry);
unsigned menuShortcutPress(void); /* once per live pad sample, before regional controls */
int pcMenuShortcutTake(u8* entry); /* mainMenuExecute, after menuDraw */
void menuShortcutClear(void); /* menu closed or state loaded */

int menuShortcutScripted(void); /* pad.c */
int menuShortcutInMenu(void);   /* fieldspeed.c: from the start of the fade until play resumes */

#ifdef __cplusplus
}
#endif
#endif
