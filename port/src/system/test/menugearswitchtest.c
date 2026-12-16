#ifdef PLATFORM_PC

#include <stdlib.h>
#include <string.h>

#include "main/game_state.h"
#include "menu/menu.h"
#include "pc_state.h"

enum { SLOT = 1, MEMBER = 5, DOWN = 3, CONFIRM = 4, CANCEL = 5 };

static const u8 buttons[] = { DOWN, DOWN, DOWN, CONFIRM, CANCEL };
static MenuContext_33C drawFlags;
static MenuContext menuContext = { .m33C_drawFlags = &drawFlags };
MenuContext* gMenuContext = &menuContext;
GameState gameState;
u8 gearSwitchDisabled;
u8 gearMenuLabelConfig[12];
s32 gearMenuLabelOffsetsX[10];

static size_t nextButton;
static int statusCalls;
static u8 statusSlot, statusShow, statusOnGear;
static int soundCalls;
static u8 soundId;
static int restoreCalls;
static const void* restoredConfig;
static const void* selectionConfig;
static const s32* selectionOffsets;

static int checks;
#define CHECK_CONTEXT fprintf(stderr, "%s: ", testName)
#include "test/check.h"

void menuDraw(void) {
    if (nextButton == sizeof(buttons)) {
        fputs("Gear menu requested input after cancel\n", stderr);
        exit(EXIT_FAILURE);
    }
    menuContext.m325_menuButton = buttons[nextButton++];
}

u8 initGearStatusMenu(void) {
    menuContext.m33A_numMenuEntries = 4;
    drawFlags.m30_partyMemberId[SLOT] = MEMBER;
    drawFlags.m4_drawCursor = 1;
    drawFlags.m3_drawSelectionBox = 1;
    return SLOT;
}

void updateMenuSelection2(s32 count, MenuContext_4E0* labels, void* config,
                          s32* offsets, u8* flags, u8 sel, u8 base, u8 mode) {
    selectionConfig = config;
    selectionOffsets = offsets;
}

void j_setupMenuContext4E0(u8 count, MenuContext_4E0* labels, void* config, u8* flags) {
    restoreCalls++;
    restoredConfig = config;
}

void setupStatusMenuForCharacter3Sub1(u8 slot, u8 show, u8 onGear) {
    statusCalls++;
    statusSlot = slot;
    statusShow = show;
    statusOnGear = onGear;
}

void playMenuSoundEffect(u8 sfx) {
    soundCalls++;
    soundId = sfx;
}

s32 findNextPartySlot(s32 cur, u8 dir, u8 mode) { return cur; }
void computeGearMenuStats(u8 slot) {}
void setupStatusMenuForCharacter3(u8 slot, u8 show) {}
void setupGearMenuLabels(u8 index) {}
void processLoadSaveMenuSub1(void) {}
void processLoadSaveMenuSub2(u8 show, u8 hideGold) {}
void processLoadSaveMenuSub3(u8 row) {}
void processLoadSaveMenuSub8(u8 row) {}
void resetCursorState(void) {}
void countField33C_C(u8 count, u8* arr) {}
void runEquipMenu(u8 slot, u8 mode, u8 isGear) {}
void freeEquipMenu(void) {}
void setupStatusMenuForCharacter3Sub2(u8 slot, u8 alt, u8 compare, u8 hidden) {}
void setupStatusScreenEquipNames(u8 slot, u8 mode, u8 compare, u8 isGear) {}
void runEtherListMenu(u8 slot, u8 flag, u8 mode) {}
void freeEtherListMenu(u8 mode) {}
void updateCursorPolysLocation(s32 idx, u8 draw) {}
void initStatusMenuSub1(u8 which, u8 mode) {}

s32 pcResumeMenu(void) { return 0; }
void pcMenuTake(s32 sub, s32 n, ...) {}
void pcResumeDone(void) {}
void pcMenuKeep(s32 sub, s32 n, ...) {}
s32 pcMenuSafeId(s32 sub) { return sub; }
void pcSafePoint(s32 where) {}
void pcMenuChild(s32 sub) {}

static int checkSwitch(const char* testName, u8 disabled, u8 assignedGear,
                       u8 startsOnGear, u8 endsOnGear) {
    const u8 before[] = { 1, startsOnGear, 0 };
    const int labelOffset = endsOnGear ? 6 : 0;

    memset(&gameState, 0, sizeof(gameState));
    memset(&drawFlags, 0, sizeof(drawFlags));
    menuContext = (MenuContext){ .m33C_drawFlags = &drawFlags };
    memcpy(gameState.m22B1_isOnGear, before, sizeof(before));
    gearSwitchDisabled = disabled;
    gameState.m26C_party[MEMBER].mA0_gearNum = assignedGear;
    /* Make the slot index give the opposite answer to the member lookup. */
    gameState.m26C_party[SLOT].mA0_gearNum = assignedGear == 0xFF ? 2 : 0xFF;
    nextButton = 0;
    statusCalls = 0;
    soundCalls = 0;
    restoreCalls = 0;
    restoredConfig = NULL;
    selectionConfig = NULL;
    selectionOffsets = NULL;

    CHECK(openGearMenu() == 1);
    CHECK(nextButton == sizeof(buttons));
    CHECK(gameState.m22B1_isOnGear[SLOT] == endsOnGear);
    CHECK(gameState.m22B1_isOnGear[0] == before[0]);
    CHECK(gameState.m22B1_isOnGear[2] == before[2]);
    CHECK(statusCalls == (disabled ? 0 : 1));
    if (!disabled) {
        CHECK(statusSlot == SLOT);
        CHECK(statusShow == 1);
        CHECK(statusOnGear == endsOnGear);
    }
    CHECK(soundCalls == (disabled ? 1 : 0));
    if (disabled) {
        CHECK(soundId == 4);
    }
    CHECK(restoreCalls == 1);
    CHECK(restoredConfig == gearMenuLabelConfig + labelOffset);
    CHECK(selectionConfig == gearMenuLabelConfig + 6);
    CHECK(selectionOffsets == gearMenuLabelOffsetsX + labelOffset);
    CHECK(drawFlags.m4_drawCursor == 0);
    CHECK(drawFlags.m3_drawSelectionBox == 0);
    return 0;
}

int main(void) {
    if (checkSwitch("board assigned Gear", 0, 2, 0, 1) ||
        checkSwitch("leave assigned Gear", 0, 2, 1, 0) ||
        checkSwitch("no assigned Gear", 0, 0xFF, 0, 0) ||
        checkSwitch("switching disabled", 1, 2, 0, 0)) {
        return 1;
    }

    printf("menu Gear switch: %d checks passed\n", checks);
    return 0;
}

#endif
