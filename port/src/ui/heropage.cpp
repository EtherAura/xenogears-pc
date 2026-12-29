// The ready-made heroes' page and the game's own menu (heropage.h).
#include "heropage.h"

#include <string>

#include "imgui.h"
#include "l10n.h"
#include "menu.h"
#include "options.h"
#include "sfx.h"
#include "system/heromenu.h"
#include "system/uihooks.h"

namespace menu {
namespace {

enum { PICKERS = 4 }; // arena_saves.cpp heroSettings: local players 1 and 2, online, gauntlet

// The page that asked, until the player's game is back.
struct {
    bool asked = false;      // the page may close
    bool returning = false;  // the Extras open again for it
    int picker = -1;         // whose button has the cursor again...
    int owner = -1;          // ...and whose setting may have changed
    int which = 0;
    int until = 0;           // ...if it is drawn by this frame (0: the player's game is not back yet)
    std::string target;      // the Extras' page
    opt::OpenSubmenu submenu;
    unsigned returns[PICKERS] = {};
} page;

enum { DRAWN_BY = 60 }; // frames

} // namespace

// The cursor's place is the button that was pressed, once.
static bool menuButton(int picker, int which, const char* label, bool enabled) {
    if (page.until && page.picker == picker && page.which == which && !opt::rowsOnly()) {
        if (ImGui::GetFrameCount() <= page.until) ImGui::SetKeyboardFocusHere();
        page.picker = -1;
    }
    ImGui::BeginDisabled(!enabled);
    const bool pressed = opt::actionButton(label, ImGui::GetContentRegionAvail().x);
    ImGui::EndDisabled();
    return pressed;
}

int heroMenuButtons(int picker, bool party, const XgHeroLoadout& heroes) {
    const char* why = nullptr;
    const bool available = pcHeroMenuAvailable(&why) != 0;
    int pressed = -1;
    opt::plain();
    markBlock();
    if (menuButton(picker, XG_HERO_MENU_EQUIP, tr("Change equipment"), available && party)) pressed = XG_HERO_MENU_EQUIP;
    hint("The game's own menu opens with these heroes, and everything they can use is in the bag. What you change on "
         "its Equip and Gear pages stays with them. Your game waits as it is.");
    markBlock();
    if (menuButton(picker, XG_HERO_MENU_GEARS, tr("Change Gear frames, engines and armor"),
                   available && party && pcHeroMenuGears(&heroes))) {
        pressed = XG_HERO_MENU_GEARS;
    }
    hint("The game's Gear shop opens with these heroes' Gears. It sells everything that fits them, and you have more "
         "gold than you can spend. The Gears' weapons and parts are under Change equipment.");
    if (!available && why != nullptr) textLines(why);
    return pressed;
}

void heroMenuAsk(int picker, int which, const char* target, const XgHeroLoadout& heroes, const char* setting) {
    if (!pcHeroMenuStart(&heroes, setting, which)) {
        sfx::play(sfx::BUZZ);
        return;
    }
    sfx::play(sfx::CHOOSE);
    page.asked = true;
    page.picker = picker;
    page.owner = picker;
    page.which = which;
    page.until = 0;
    page.target = target;
    page.submenu = opt::openedSubmenu(EXTRAS);
}

bool heroPageLeft() {
    const bool left = page.asked;
    page.asked = false;
    return left;
}

void heroPageOpened() {
    if (!page.returning) return;
    page.returning = false;
    page.until = ImGui::GetFrameCount() + DRAWN_BY;
    opt::openSubmenu(EXTRAS, page.submenu);
}

unsigned heroPageReturns(int picker) {
    return picker >= 0 && picker < PICKERS ? page.returns[picker] : 0;
}

} // namespace menu

extern "C" void uiHeroMenuBack(void) {
    menu::page.returning = true;
    if (menu::page.owner >= 0 && menu::page.owner < menu::PICKERS) {
        menu::page.returns[menu::page.owner]++;
    } else {
        for (unsigned& r : menu::page.returns) r++;
    }
    menu::page.owner = -1;
    menu::openExtrasNext(menu::page.target.c_str());
}
