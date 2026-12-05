/* Exercise the native Item list, recipient picker and Skills page with synthetic state. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "main/dialog.h"
#include "main/game_state.h"
#include "main/memory.h"
#include "menu/menu.h"
#include "pc_perfectworks.h"
#include "pc_retail_heap.h"
#include "pc_state.h"

enum {
    ITEM_ID = 1, INVENTORY_SLOT = 1, TARGET_SLOT = 2, TARGET_ID = 5, CONTROL_ID = 3,
    WOUNDED_HP = 40, MAX_HP = 200, CONTROL_HP = 70,
    IDLE = 0, RIGHT = 0, DOWN = 1, LEFT = 2, CONFIRM = 4, CANCEL = 5,
    LIST_ITEMS = 17, FIRST_LIST_ID = 20,
    SKILL_ROWS = 13, COMBO_WIDTH = 5, LEARNED_ENTRY_BASE = 7,
};

void setupSkillMenuPage(u8 slot);

GameState gameState;
static MenuContext menu;
MenuContext* gMenuContext = &menu;
static MenuContext_33C drawFlags;
static MenuContext_428 cursors;
static MenuContext_42C itemMenu;
static MenuContext_43C scrollThumb;
static MenuContext_444 pointers[2];
static MenuUsableItem items[ITEM_ID + 1];
static MenuContext_330 itemData = { .m1C_usableItems = items };

/* Synthetic bit tables for the native party and Skills mask helpers. */
u16 menu2Bitmask[] = { 1, 2, 4 };
u16 menu2BitmaskMsbFirst[SKILL_ROWS];
u8 skillComboGlyphs[SKILL_ROWS * COMBO_WIDTH];
u8 g_menuOpenArg, partyCardsAllocated;
s32 partyCardLayoutX[3], partyCardLayoutY[3], gearCardLayoutX[3], gearCardLayoutY[3];
s32 saveGameMainMenuConfig5[8];
u8 listMenuLabelConfig[2][8];
u16 textSpriteMode0, textSpriteMode1;
u16 itemListScrollThumbHeight, itemListScrollStep;
s32 itemListMaxPage;
/* Blank layout and texture coordinates for the native character-name label. */
s32 characterNameLabelX[3], characterNameLabelY[3];
s32 infocardNameU[19], infocardNameV[19];

static const char* scenario;
static const u8* inputs;
static size_t inputCount, nextInput;
static u8 idAfterConfirm, countAfterConfirm;
static const u8 listScript[] = {
    DOWN, DOWN, DOWN, DOWN, DOWN, DOWN, DOWN,
    DOWN, DOWN, RIGHT, RIGHT, LEFT, CANCEL,
};
static s32 descriptionId;
static struct {
    size_t frame;
    s32 cursor, page, id;
    u8 showSelected;
} listSelections[sizeof(listScript)];
static size_t selectionCount;
static int checks;
#define CHECK_DETAIL scenario
#include "test/check.h"

void __wrap_menuDraw(void) {
    if (nextInput == inputCount) {
        fprintf(stderr, "%s: input script exhausted at menuDraw frame %zu\n", scenario, nextInput + 1);
        exit(EXIT_FAILURE);
    }
    if (nextInput > 0 && inputs[nextInput - 1] == CONFIRM) {
        /* Observe depletion before setupItemMenuPage can normalize the slot. */
        idAfterConfirm = gameState.m2026_inventory0Ids[INVENTORY_SLOT];
        countAfterConfirm = gameState.m1F90_inventory0Counts[INVENTORY_SLOT];
    }
    menu.m325_menuButton = inputs[nextInput++];
}

/* Host storage for the picker's temporary presentation buffers. */
void* allocateHeap(s32 size, s32 flags) {
    void* storage = calloc(1, (size_t)size);
    if (storage == NULL) {
        fprintf(stderr, "%s: could not allocate %d bytes for menu presentation\n", scenario, size);
        exit(EXIT_FAILURE);
    }
    return storage;
}

s32 freeHeap(void* storage) {
    free(storage);
    return 0;
}

s32 pcHeapRequest(s32 nativeSize, s32 retailSize) { return nativeSize; }
s32 pcHeapRequestBytes(s32 size) { return size; }
s32 pcHeapRequestType(const char* name, s32 size) { return size; }
void* pcAllocTextImage(s32 size) { return allocateHeap(size, 0); }

/* Presentation and audio endpoints. */
static u8 emptyText[2];
u8* getUsableItemName(s32 id) { return emptyText; }
u8* getDeathblowName(s32 bank, s32 idx) { return emptyText; }
s32 setupStringInPolyFT4(struct Font* font, s32 glyph, void* polys, s32 oddOrEven, s16 x, s16 y, u16 scale) {
    return 1; /* One rendered quad per glyph submitted by the native code. */
}
u8* getDialogParamPointer(u8* data, s32 id) {
    descriptionId = id;
    return emptyText;
}
void decodeCharacterCodes(u16* codes, u8* out, u32 count) { out[0] = 0; }
s32 renderString(u8* text, u16* image, s16 width, s32 odd) { return 0; }
void LoadImage(RECT* rect, void* data) {}
s32 DrawSync(s32 mode) { return 0; }
void SetSemiTrans(void* poly, s32 enabled) {}
u16 GetTPage(s32 type, s32 blend, s32 x, s32 y) { return 0; }
void initMemoryCardTransparentPoly(POLY_FT4* poly) {}
void setupMenuPolyFT4(POLY_FT4* poly, u16 x, u16 y, u8 u, u8 v, u16 w, u16 h) {}
void countField33C_C(u8 count, u8* flags) {}
void updateMenuSelection2(s32 count, MenuContext_4E0* rows, void* unused, s32* xOffsets,
                          u8* flags, u8 sel, u8 base, u8 mode) {}
void setMenuPolyShadeMode(POLY_FT4* poly, u8 mode) {}
void setMenuBoxShadeMode(u8 box, u8 mode) {}
void setupPartyCard(MenuContext_1E08* card, u8 id, u8 row, s32* x, s32* y, u8 mode) {}
void __wrap_iniMenuContext364And380(u8 index, u16 x, u16 y, u16 width, u16 height,
                                   u8 animate, u8 transformDisabled, s32 arg7, u8 arg8) {}
void __wrap_processLoadSaveMenuSub7Sub0(u8 index) {}
void processLoadSaveMenuSub1(void) {}
void processLoadSaveMenuSub2(u8 show, u8 hideGold) {}
void setupScrollBarThumb(s32 x, s32 y, s32 height) {}
void disableDraw428(void) {}
void playSoundEffect(s32 id) {}

/* runItemList supplies the storage normally loaded by initItemMenu. */
void __wrap_initItemMenu(void) {}

void __real_setupItemMenuSelection(s32 cursor, s32 page);
void __wrap_setupItemMenuSelection(s32 cursor, s32 page) {
    if (selectionCount == sizeof(listSelections) / sizeof(listSelections[0])) {
        fprintf(stderr, "%s: unexpected selection at frame %zu\n", scenario, nextInput);
        exit(EXIT_FAILURE);
    }
    descriptionId = -1;
    __real_setupItemMenuSelection(cursor, page);
    listSelections[selectionCount].frame = nextInput;
    listSelections[selectionCount].cursor = cursor;
    listSelections[selectionCount].page = page;
    listSelections[selectionCount].id = descriptionId;
    listSelections[selectionCount].showSelected = menu.m42C_itemMenu->m1194_showSelected;
    selectionCount++;
}

/* The fixture enters a fresh picker with no save or resume in progress. */
s32 pcResumeMenu(void) { return 0; }
void pcMenuKeep(s32 sub, s32 count, ...) {}
s32 pcMenuSafeId(s32 sub) { return sub; }
void pcSafePoint(s32 where) {}
void pcMenuTake(s32 sub, s32 count, ...) { abort(); }
void pcResumeDone(void) { abort(); }

/* The synthetic HP item has no stat-drive effect. */
int pcPerfectWorks(int feature) { abort(); }

static int runPicker(const char* name, const u8* script, size_t frames, u16 startHP,
                     u16 expectedHP, u8 expectedMask, u8 expectedId, u8 expectedCount) {
    scenario = name;
    inputs = script;
    inputCount = frames;
    nextInput = 0;
    idAfterConfirm = countAfterConfirm = 0xFF;

    memset(&gameState, 0, sizeof(gameState));
    memset(&cursors, 0, sizeof(cursors));
    memset(&itemMenu, 0, sizeof(itemMenu));
    memset(&scrollThumb, 0, sizeof(scrollThumb));
    memset(pointers, 0, sizeof(pointers));
    drawFlags = (MenuContext_33C){ .m30_partyMemberId = { CONTROL_ID, 0xFF, TARGET_ID } };
    menu = (MenuContext){
        .m330_itemData = &itemData,
        .m33C_drawFlags = &drawFlags,
        .m428_cardCursors = &cursors,
        .m42C_itemMenu = &itemMenu,
        .m43C_scrollBarThumb = &scrollThumb,
        .m444_pointerGlyphs = { &pointers[0], &pointers[1] },
    };
    items[ITEM_ID] = (MenuUsableItem){ .m6_flags = 0x80, .m8_amount = 1, .mA_flags = 0x8000 };
    gameState.m26C_party[TARGET_ID] = (GameStateCharacter){ .m4C_HP = startHP, .m4E_MaxHP = MAX_HP };
    gameState.m26C_party[CONTROL_ID] = (GameStateCharacter){ .m4C_HP = CONTROL_HP, .m4E_MaxHP = MAX_HP };
    gameState.m2026_inventory0Ids[INVENTORY_SLOT] = ITEM_ID;
    gameState.m1F90_inventory0Counts[INVENTORY_SLOT] = 1;

    u8 mask = useItemOnParty(0, INVENTORY_SLOT);
    CHECK(nextInput == inputCount);
    CHECK(mask == expectedMask);
    CHECK(gameState.m26C_party[TARGET_ID].m4C_HP == expectedHP);
    CHECK(gameState.m26C_party[CONTROL_ID].m4C_HP == CONTROL_HP);
    CHECK(gameState.m2026_inventory0Ids[INVENTORY_SLOT] == expectedId);
    CHECK(gameState.m1F90_inventory0Counts[INVENTORY_SLOT] == expectedCount);
    if (script[1] == CONFIRM) {
        CHECK(idAfterConfirm == expectedId);
        CHECK(countAfterConfirm == expectedCount);
    }
    return 0;
}

static int checkSkillRows(const MenuContext_438* skills, int learnedRow) {
    for (int row = 0; row < SKILL_ROWS; row++) {
        CHECK(skills->m2596_enabled[row] == (row == learnedRow));
        CHECK(skills->m257C_glyphCount[row] == (row == learnedRow));
        CHECK(skills->m25A3_showBar[row] == 0);
    }
    return 0;
}

static int runSkillsSwitch(void) {
    static MenuStatTable requirements[11];
    static MenuEtherData controlEntries[LEARNED_ENTRY_BASE + 7] = { [LEARNED_ENTRY_BASE] = { .m17_glyph = 1 } };
    static MenuEtherData targetEntries[LEARNED_ENTRY_BASE + 7] = { [LEARNED_ENTRY_BASE + 1] = { .m17_glyph = 2 } };
    static MenuContext_438 skills = { .m2578_skillRequirements = requirements };
    static MenuContext_330 skillData = {
        .m20_perCharacter = { [CONTROL_ID] = controlEntries, [TARGET_ID] = targetEntries },
    };

    memset(&gameState, 0, sizeof(gameState));
    drawFlags = (MenuContext_33C){ .m30_partyMemberId = { CONTROL_ID, 0xFF, TARGET_ID } };
    menu = (MenuContext){ .m330_itemData = &skillData, .m33C_drawFlags = &drawFlags, .m438_skillMenu = &skills };
    gameState.m16C0_abilities[CONTROL_ID].m0_unlockedAbilitiesBitField[0] = 0x8000;
    gameState.m16C0_abilities[TARGET_ID].m0_unlockedAbilitiesBitField[0] = 0x4000;
    memset(skillComboGlyphs, 0xFF, sizeof(skillComboGlyphs));
    for (int row = 0; row < SKILL_ROWS; row++) {
        menu2BitmaskMsbFirst[row] = 0x8000u >> row;
        skillComboGlyphs[row * COMBO_WIDTH] = row + 1;
    }

    scenario = "Skills before switch (slot 0, ID 3)";
    setupSkillMenuPage(0);
    if (checkSkillRows(&skills, 0)) {
        return 1;
    }

    scenario = "Skills after switch (slot 2, ID 5)";
    setupSkillMenuPage(TARGET_SLOT);
    return checkSkillRows(&skills, 1);
}

static int runItemList(void) {
    /* Selection is presented before processing each frame's button. */
    static const struct {
        s32 cursor, offset, id;
    } expected[] = {
        { 0, 0, 20 }, { 2, 0, 22 }, { 4, 0, 24 }, { 6, 0, 26 },
        { 8, 0, 28 }, { 10, 0, 30 }, { 12, 0, 32 }, { 14, 0, 34 },
        { 14, 2, 36 }, { 14, 2, 36 }, { 15, 2, -1 }, { 15, 2, -1 }, { 14, 2, 36 },
    };
    static MenuUsableItem listItems[FIRST_LIST_ID + LIST_ITEMS];
    static MenuContext_330 listData = { .m1C_usableItems = listItems };
    static MenuContext_42C listMenu;
    u8 initialIds[sizeof(gameState.m2026_inventory0Ids)] = { 0 };
    u8 initialCounts[sizeof(gameState.m1F90_inventory0Counts)] = { 0 };
    char frameDetail[64];

    scenario = "Item list last row";
    inputs = listScript;
    inputCount = sizeof(listScript);
    nextInput = selectionCount = 0;
    for (int slot = 0; slot < LIST_ITEMS; slot++) {
        initialIds[slot] = FIRST_LIST_ID + slot;
        initialCounts[slot] = slot + 1;
    }
    gameState = (GameState){ 0 };
    memcpy(gameState.m2026_inventory0Ids, initialIds, sizeof(initialIds));
    memcpy(gameState.m1F90_inventory0Counts, initialCounts, sizeof(initialCounts));
    drawFlags = (MenuContext_33C){ 0 };
    listMenu = (MenuContext_42C){ 0 };
    menu = (MenuContext){ .m330_itemData = &listData, .m33C_drawFlags = &drawFlags, .m42C_itemMenu = &listMenu };

    CHECK(openItemMenu() == 1);
    CHECK(nextInput == inputCount);
    CHECK(selectionCount == sizeof(expected) / sizeof(expected[0]));
    for (size_t frame = 0; frame < selectionCount; frame++) {
        snprintf(frameDetail, sizeof(frameDetail), "Item list last row, frame %zu", frame + 1);
        scenario = frameDetail;
        CHECK(listSelections[frame].frame == frame + 1);
        CHECK(listSelections[frame].cursor == expected[frame].cursor);
        CHECK(listSelections[frame].page * 2 == expected[frame].offset);
        CHECK(listSelections[frame].id == expected[frame].id);
        CHECK(listSelections[frame].showSelected == (expected[frame].id >= 0));
    }
    scenario = "Item list inventory after Cancel";
    CHECK(memcmp(gameState.m2026_inventory0Ids, initialIds, sizeof(initialIds)) == 0);
    CHECK(memcmp(gameState.m1F90_inventory0Counts, initialCounts, sizeof(initialCounts)) == 0);
    return 0;
}

int main(void) {
    /* The last idle frame is cleanup. Exhaustion draws one extra loop frame. */
    static const u8 cancel[] = { DOWN, CANCEL, IDLE };
    static const u8 confirm[] = { DOWN, CONFIRM, IDLE, IDLE };
    static const u8 fullHP[] = { DOWN, CONFIRM, CANCEL, IDLE };

    if (runPicker("wounded recipient cancel", cancel, sizeof(cancel), WOUNDED_HP, WOUNDED_HP, 0, ITEM_ID, 1) ||
        runPicker("last item confirm", confirm, sizeof(confirm), WOUNDED_HP, 90, 1u << TARGET_SLOT, 0, 0) ||
        runPicker("full HP confirm then cancel", fullHP, sizeof(fullHP), MAX_HP, MAX_HP, 0, ITEM_ID, 1) ||
        runSkillsSwitch() || runItemList()) {
        return 1;
    }
    printf("menu item picker: %d checks passed\n", checks);
    return 0;
}
