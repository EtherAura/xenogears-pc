// Stand-ins for a test of the party pickers' saves (ui/arena_saves.cpp): nothing is kept in the settings, and the
// ready-made heroes are never asked for.
#ifndef PORT_UI_TEST_ARENA_NOHEROES_H
#define PORT_UI_TEST_ARENA_NOHEROES_H

#include "card/heroes.h"
#include "ui/options.h"
#include "ui/skin.h"

#include <cstdio>
#include <cstdlib>

[[noreturn]] inline void heroesAsked(const char* what) {
    std::fprintf(stderr, "the saves' picker asked for the ready-made heroes: %s\n", what);
    std::exit(1);
}

int xgHeroTextRead(const char*, XgHeroLoadout* out, int* chosen) {
    *out = {};
    *chosen = 0;
    return 0;
}
void xgHeroTextWrite(char*, const XgHeroLoadout*, int) { heroesAsked("their setting"); }
int xgHeroLevelOf(const XgHeroLoadout*, int) { heroesAsked("a level"); }
int xgHeroShopLevel(int, XgHeroShops) { heroesAsked("their shops"); }
int xgHeroAverageLevel(const XgPartyRecord*) { heroesAsked("the other side's level"); }
const XgHeroTables* xgHeroGameTables() { heroesAsked("the disc's tables"); }
void xgHeroRefitParty(const XgHeroTables*, XgHeroLoadout*) { heroesAsked("equipment"); }
int xgHeroFitting(const XgHeroTables*, int, int, const XgHeroHand*, int*) { heroesAsked("fitting equipment"); }
void xgHeroList(const XgHeroTables*, int, int, int, XgHeroList*) { heroesAsked("equipment list"); }
const char* xgHeroName(const XgHeroTables*, int, int) { heroesAsked("equipment name"); }
int xgHeroEngineFuel(const XgHeroTables*, int) { heroesAsked("an engine's tank"); }
int xgHeroMakeLoadout(XgPartyRecord*, const XgHeroTables*, const XgHeroLoadout*, const uint8_t*, XgPartyWhy*) {
    heroesAsked("a party");
}
int xgPartyMemberInfo(const XgPartyRecord*, int, XgPartyMember*) { heroesAsked("a member's numbers"); }

extern "C" {
const char* settingsGet(const char*) { return nullptr; }
void settingsSet(const char*, const char*) { heroesAsked("a setting"); }
void settingsDescribe(const char*, const char*) {}
int settingsSave() { return 1; }
}

namespace menu {
void textLines(const char*) { heroesAsked("a line about their level"); }
unsigned heroPageReturns(int) { return 0; }
int heroMenuButtons(int, bool, const XgHeroLoadout&) { heroesAsked("the game's menu"); }
void heroMenuAsk(int, int, const char*, const XgHeroLoadout&, const char*) { heroesAsked("the game's menu"); }
}

namespace menu::opt {
bool actionButton(const char*, float) { heroesAsked("equipment button"); }
void plainValue(const char*, bool) { heroesAsked("their level"); }
int listChoice(const char*, const char* const*, int, int, unsigned, float) { heroesAsked("their items"); }
}

namespace skin {
const ImVec4 textHint(1, 1, 1, 1);
bool comboItemName(const char*, int, bool) { heroesAsked("equipment list"); }
float valueWidth() { heroesAsked("their level"); }
bool sliderInt(const char*, int*, int, int, const char*, ImGuiSliderFlags, int, bool, const char*) {
    heroesAsked("their level");
}
}

#endif
