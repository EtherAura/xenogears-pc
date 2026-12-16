/* Exercise native info card slide transitions with an empty middle party slot. */
#include <stdio.h>
#include <stdlib.h>
#include "menu/menu.h"

enum { DRAW_COUNT = 22 };

static MenuContext menu;
MenuContext* gMenuContext = &menu;
static MenuContext_33C drawFlags;
u8 mainMenuConfig2[8];

static const char* scenario;
static const u8 party[] = { 2, 255, 5 };
static int draws, refreshes[3], labelShows, labelHides, sounds, goldUpdates;
static u8 lastSound;

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "%s, line %d: %s\n", scenario, __LINE__, #condition); \
        exit(EXIT_FAILURE); \
    } \
} while (0)

void __wrap_menuDraw(void) {
    /* Bound the test even if an animation stops advancing. */
    CHECK(++draws <= DRAW_COUNT);
}

void __wrap_updateCharacterInfoCard(u8 slot, u8 characterId) {
    CHECK(slot < 3);
    CHECK(characterId == party[slot]);
    refreshes[slot]++;
}

void __wrap_j_setupMenuContext4E0(u8 count, MenuContext_4E0* labels, void* config, u8* flags) {
    CHECK(count == 8);
    CHECK(labels == menu.m6E0_mainMenuLabels);
    CHECK(config == mainMenuConfig2);
    CHECK(flags == drawFlags.mC_drawMainMenuLabels);
    labelShows++;
}

void __wrap_countField33C_C(u8 count, u8* flags) {
    CHECK(count == 8);
    CHECK(flags == drawFlags.mC_drawMainMenuLabels);
    labelHides++;
}

void __wrap_playMenuSoundEffect(u8 sound) {
    sounds++;
    lastSound = sound;
}

void __wrap_updateGoldDisplay(void) {
    goldUpdates++;
}

static void resetFixture(const char* name) {
    scenario = name;
    menu = (MenuContext){ .m33C_drawFlags = &drawFlags };
    drawFlags = (MenuContext_33C){ 0 };
    draws = labelShows = labelHides = sounds = goldUpdates = 0;
    lastSound = 0;
    for (int slot = 0; slot < 3; slot++) {
        drawFlags.m30_partyMemberId[slot] = party[slot];
        refreshes[slot] = 0;
    }
}

static void checkCalls(int occupiedRefreshes, int show) {
    CHECK(draws == DRAW_COUNT);
    CHECK(refreshes[0] == occupiedRefreshes);
    CHECK(refreshes[1] == 0);
    CHECK(refreshes[2] == occupiedRefreshes);
    CHECK(labelShows == show);
    CHECK(labelHides == !show);
}

static void testShow(void) {
    static const s32 start[][2] = { { 96, 6 }, { 104, 62 }, { 112, 118 } };
    resetFixture("show with gold");
    processLoadSaveMenuSub2(1, 0);

    checkCalls(22, 1);
    for (int slot = 0; slot < 3; slot++) {
        const MenuContextSub0* animation = &menu.m0_infoCardAnimations[slot];
        CHECK(animation->m0_startX == start[slot][0]);
        CHECK(animation->m8_startY == start[slot][1]);
        CHECK(animation->m18_XOffset == 0);
        CHECK(animation->m1C_YOffset == 0);
    }
    CHECK(sounds == 1);
    CHECK(lastSound == 0x5D);
    CHECK(goldUpdates == 1);
    CHECK(drawFlags.m6_drawPlayTime == 1);
    CHECK(drawFlags.m20_menuBoxEnabled[1] == 1);
}

static void testHide(const char* name, u8 hideGold) {
    resetFixture(name);
    for (int slot = 0; slot < 3; slot++) {
        drawFlags.m0_isInfoCardEnabled[slot] = 1;
    }
    drawFlags.m20_menuBoxEnabled[0] = 1;
    drawFlags.m5_drawGold = 1;
    processLoadSaveMenuSub2(0, hideGold);

    checkCalls(21, 0);
    for (int slot = 0; slot < 3; slot++) {
        CHECK(drawFlags.m0_isInfoCardEnabled[slot] == 0);
    }
    CHECK(goldUpdates == 0);
    CHECK(drawFlags.m20_menuBoxEnabled[0] == hideGold);
    CHECK(drawFlags.m5_drawGold == hideGold);
}

int main(void) {
    testShow();
    testHide("hide and clear gold", 0);
    testHide("hide and keep gold", 1);
    puts("menu info card state: 3 scenarios passed");
    return 0;
}
