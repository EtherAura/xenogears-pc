/* The title and in-game menus share the same selection dispatcher. */
#include "menu/menu.h"
#include "pc_gameid.h"

static int checks;
#include "test/check.h"

u8 menu2_executeMainMenuSelection(u8 base);

static MenuContext_32C card;
static MenuContext_33C drawFlags;
static MenuContext_348 cursor;
static MenuContext_350 mainMenu;
static MenuContext menu = {
    .m32C_memoryCardContext = &card,
    .m33C_drawFlags = &drawFlags,
    .m348_cursor = &cursor,
    .m350_mainMenu = &mainMenu,
};
MenuContext* gMenuContext = &menu;
u8 menuToEnter, menuReturnState0, menuVarUnk0, menuVarUnk1;
u8 processLoadSaveMenuVar0, saveGameMainMenuConfig2[8];

static int calls, initialStateAt, newGameAt;
void loadInitialGameState(void) { initialStateAt = ++calls; }
void pcGameIdNewGame(void) { newGameAt = ++calls; }

static u8 loadResult;
u8 processLoadSaveMenu(u8 load, u8 arg1) { return load ? loadResult : 0; }
u8 processSoundMenu(void) { return 0; }
u8 openGearMenu(void) { return 0; }
u8 openEtherMenu(u8 slot, u8 arg1) { return 0; }
u8 openItemMenu(void) { return 0; }
u8 openEquipMenu(u8 character, u8 arg1) { return 0; }
u8 openStatusMenu(void) { return 0; }
void processLoadSaveMenuSub1Alt2(void) {}
void processLoadSaveMenuSub2(u8 show, u8 hideGold) {}
void j_setupMenuContext4E0(u8 count, MenuContext_4E0* p, void* config, u8* flags) {}
void cleanupMainMenuSelection(u8 base) {}
void freeCharacterSwitchArrows(void) {}

static u8 selectEntry(u8 entry) {
    u8 base = entry >= 7 ? 7 : 0;
    menuToEnter = base ? 2 : 0;
    menuReturnState0 = 0;
    menu.m336_menuSelectedEntry = entry - base;
    return menu2_executeMainMenuSelection(base);
}

int main(void) {
    for (u8 entry = 0; entry <= 7; entry++) {
        CHECK(selectEntry(entry) == (entry != 0));
        CHECK(calls == 0);
    }

    loadResult = 0; /* back out of Continue */
    CHECK(selectEntry(8) == 1 && menuReturnState0 == 0);
    CHECK(calls == 0);
    loadResult = 1; /* successful load */
    CHECK(selectEntry(8) == 0 && menuReturnState0 == 2);
    CHECK(calls == 0);

    CHECK(selectEntry(9) == 0);
    CHECK(initialStateAt == 1);
    CHECK(newGameAt == 2);
    CHECK(calls == 2);

    printf("titleentry: %d checks passed\n", checks);
    return 0;
}
