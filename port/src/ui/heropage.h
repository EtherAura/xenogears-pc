#ifndef PORT_UI_HEROPAGE_H
#define PORT_UI_HEROPAGE_H

/* From the page of the ready-made heroes into the game's own menu, where they
 * change their equipment, and back to the same page (system/heromenu.h). */

#include "card/heroes.h"

namespace menu {

// The two buttons, at the row's place: which one was pressed (XG_HERO_MENU_*), else -1. picker: the caller's own
// number for this place; party: its heroes make one.
int heroMenuButtons(int picker, bool party, const XgHeroLoadout& heroes);
// Asks for the menu with what the picker's record is made of. target: the Extras' page the picker is on; setting:
// the settings key that keeps the heroes, written already. The page then lets the game go on (heroPageLeft).
void heroMenuAsk(int picker, int which, const char* target, const XgHeroLoadout& heroes, const char* setting);
// Whether the menu was asked for since the last call: the page that holds the picker closes.
bool heroPageLeft();
// The Extras were opened (extras/shell.cpp): back from the game's menu, the page as it was left.
void heroPageOpened();
// How often the menu was left for this picker: it reads its heroes again when this changes.
unsigned heroPageReturns(int picker);

} // namespace menu

#endif
