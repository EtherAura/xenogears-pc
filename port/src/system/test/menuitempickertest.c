/* Exercise the native Item list, recipient picker, Skills and Status with synthetic state. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "main/dialog.h"
#include "main/game_state.h"
#include "main/memory.h"
#include "menu/menu.h"
#include "pc_gameplay.h"
#include "pc_perfectworks.h"
#include "pc_retail_heap.h"
#include "pc_state.h"

enum {
    ITEM_ID = 1, INVENTORY_SLOT = 1, TARGET_SLOT = 2, TARGET_ID = 5, CONTROL_ID = 3,
    WOUNDED_HP = 40, MAX_HP = 200, CONTROL_HP = 70,
    IDLE = 0, RIGHT = 0, DOWN = 1, LEFT = 2, CONFIRM = 4, CANCEL = 5, NEXT_MEMBER = 9,
    LIST_ITEMS = 17, FIRST_LIST_ID = 20,
    QUANTITY_CELLS = 3,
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
static const u8 statusScript[] = { NEXT_MEMBER, CANCEL };
static u8 idAfterConfirm, countAfterConfirm;
static const u8 listScript[] = {
    DOWN, DOWN, DOWN, DOWN, DOWN, DOWN, DOWN,
    DOWN, DOWN, RIGHT, RIGHT, LEFT, CANCEL,
};
static const u8 quantityScript[] = { RIGHT, RIGHT, CANCEL };
static s32 descriptionId;
static struct {
    size_t frame;
    s32 cursor, page, id;
    u8 showSelected;
    u8 nameTag, countTag;
} listSelections[sizeof(listScript)];
static size_t selectionCount;
static int checks;
#define CHECK_DETAIL scenario
#include "test/check.h"

static int checkStatusSnapshot(const u16 expected[7], u8 targetPower) {
    for (size_t stat = 0; stat < 7; stat++) {
        CHECK(menu.m330_itemData->mB8_computedStats[stat] == expected[stat]);
    }
    CHECK(gameState.m26C_party[TARGET_ID].m4_weaponSlots[0].m0_weaponPower == targetPower);
    return 0;
}

void __wrap_menuDraw(void) {
    if (nextInput == inputCount) {
        fprintf(stderr, "%s: input script exhausted at menuDraw frame %zu\n", scenario, nextInput + 1);
        exit(EXIT_FAILURE);
    }
    if (inputs == statusScript && nextInput == 1) {
        /* The first member has been refreshed. The second draw precedes the next refresh. */
        static const u16 expected[] = { 39, 80, 20, 12, 15, 11, 8 };
        scenario = "Status at second draw (before refreshing ID 5)";
        if (checkStatusSnapshot(expected, 55)) {
            exit(EXIT_FAILURE);
        }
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
static u8 taggedItemName[2];
u8* getUsableItemName(s32 id) {
    if (inputs == quantityScript) {
        taggedItemName[0] = id;
        return taggedItemName;
    }
    return emptyText;
}
u8* getDeathblowName(s32 bank, s32 idx) { return emptyText; }
s32 setupStringInPolyFT4(struct Font* font, s32 glyph, void* polys, s32 oddOrEven, s16 x, s16 y, u16 scale) {
    return 1; /* One rendered quad per glyph submitted by the native code. */
}
u8* getDialogParamPointer(u8* data, s32 id) {
    descriptionId = id;
    return emptyText;
}
void decodeCharacterCodes(u16* codes, u8* out, u32 count) {
    out[0] = 0;
    if (inputs == quantityScript && count == 2) {
        const u8* bytes = (const u8*)codes;
        int tens = bytes[0] == 0xC3 ? 0 : bytes[0] - 0x10;
        int ones = bytes[2] - 0x10;
        if (bytes[1] == 0 && bytes[3] == 0 && tens >= 0 && tens <= 9 && ones >= 0 && ones <= 9) {
            out[0] = 10 * tens + ones;
        }
    }
}
s32 renderString(u8* text, u16* image, s16 width, s32 odd) {
    /* Carry the submitted item ID and decoded quantity in the label widths. */
    if (inputs == quantityScript && (text == taggedItemName || odd == 1)) {
        return text[0];
    }
    return 0;
}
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

/* Status presentation. The native loop, party cycling and stat refresh run as linked. */
void initStatusMenu(void) {}
void initStatusMenuSub0(u8 show) {}
void initStatusMenuSub1(u8 which, u8 mode) {}
void setupStatusMenuForCharacter3(u8 slot, u8 mode) {}
void setupStatusMenuForCharacter4(void) {}
void processLoadSaveMenuSub3(u8 row) {}
void processLoadSaveMenuSub8(u8 row) {}
void updateCursorPolysLocation(s32 idx, u8 draw) {}
void resetCursorState(void) {}
void hideSubMenuLabels(void) {}
void __wrap_setupStatusMenuForCharacter3Sub2(u8 slot, u8 alt, u8 compare, u8 hidden) {}
void __wrap_setupStatusScreenEquipNames(u8 slot, u8 mode, u8 compare, u8 isGear) {}

/* Child menus are outside the input script. */
void pcMenuChild(s32 sub) { abort(); }
void runEquipMenu(u8 slot, u8 arg1, u8 mode) { abort(); }
void freeEquipMenu(void) { abort(); }
void __wrap_runEtherListMenu(u8 slot, u8 flag, u8 mode) { abort(); }
void __wrap_freeEtherListMenu(u8 mode) { abort(); }
u8 __wrap_runSkillMenu(u8 slot) { abort(); }
int pcGameplayOriginalBugFixes(void) { abort(); }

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
    listSelections[selectionCount].nameTag = menu.m42C_itemMenu->m1000_selectedName.m7E_stringWidth;
    listSelections[selectionCount].countTag = menu.m42C_itemMenu->m1080_selectedCount.m7E_stringWidth;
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
/* Cheats (F1 > Battles > Cheats): Items not used up, for the scenario that turns it on. */
static int keepItems;
int pcGameplayCheat(int cheat) { return cheat == PC_CHEAT_KEEP_ITEMS && keepItems; }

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

/* Unlearned on-foot deathblows: 50% shows the percentage bar, 49% stays hidden. */
static int runSkillsThreshold(void) {
    enum { SHOWN_ROW = 2, HIDDEN_ROW = 3, BAR_X = 0xD4, BAR_AT_50 = 27 };
    static MenuStatTable requirements[11];
    static MenuContext_438 skills;
    static MenuContext_330 skillData;
    char rowDetail[64];

    memset(&gameState, 0, sizeof(gameState));
    memset(requirements, 0, sizeof(requirements));
    memset(&skills, 0, sizeof(skills));
    memset(&skillData, 0, sizeof(skillData));
    /* Every per-row flag must be written by the page setup, not left over. */
    memset(skills.m2596_enabled, 0xFF, sizeof(skills.m2596_enabled));
    memset(skills.m25A3_showBar, 0xFF, sizeof(skills.m25A3_showBar));
    memset(skills.m257C_glyphCount, 0xFF, sizeof(skills.m257C_glyphCount));
    memset(skills.m25B0_barOddOrEven, 0xFF, sizeof(skills.m25B0_barOddOrEven));
    skills.m2578_skillRequirements = requirements;
    drawFlags = (MenuContext_33C){ .m30_partyMemberId = { CONTROL_ID, 0xFF, TARGET_ID } };
    menu = (MenuContext){ .m330_itemData = &skillData, .m33C_drawFlags = &drawFlags, .m438_skillMenu = &skills };
    gameState.m16C0_abilities[TARGET_ID].m0_unlockedAbilitiesBitField[0] = 0;
    gameState.m26C_party[TARGET_ID].m90_deathblowProgress[0] = 50;
    requirements[TARGET_ID].m0_requirements[SHOWN_ROW][0] = 100;
    requirements[TARGET_ID].m0_requirements[HIDDEN_ROW][0] = 101;
    memset(skillComboGlyphs, 0xFF, sizeof(skillComboGlyphs));
    for (int row = 0; row < SKILL_ROWS; row++) {
        menu2BitmaskMsbFirst[row] = 0x8000u >> row;
        skillComboGlyphs[row * COMBO_WIDTH] = row + 1;
    }

    scenario = "Skills threshold, 50% row (slot 2, ID 5)";
    setupSkillMenuPage(TARGET_SLOT);
    CHECK(skills.m2596_enabled[SHOWN_ROW] == 1);
    CHECK(skills.m25A3_showBar[SHOWN_ROW] == 1);
    CHECK(skills.m257C_glyphCount[SHOWN_ROW] == 0);
    CHECK(skills.m25B0_barOddOrEven[SHOWN_ROW] == 0);
    CHECK(skills.m21D0_bars[SHOWN_ROW][0].x0 == BAR_X);
    CHECK(skills.m21D0_bars[SHOWN_ROW][0].x1 == BAR_X + BAR_AT_50);
    CHECK(skills.m21D0_bars[SHOWN_ROW][0].x3 == BAR_X + BAR_AT_50);
    for (int row = 0; row < SKILL_ROWS; row++) {
        if (row == SHOWN_ROW) {
            continue;
        }
        snprintf(rowDetail, sizeof(rowDetail), "Skills threshold, hidden row %d (49%% at row 3)", row);
        scenario = rowDetail;
        CHECK(skills.m2596_enabled[row] == 0);
        CHECK(skills.m25A3_showBar[row] == 0);
        CHECK(skills.m257C_glyphCount[row] == 0);
    }
    scenario = "Skills threshold";
    return 0;
}

static int runStatusSwitch(void) {
    static MenuWeaponStats weapons[] = { [1] = { .mC_power = 9 }, [2] = { .mC_power = 2 } };
    static MenuAccessoryStats accessories[1];
    static MenuContext_330 statusData = { .m0_weaponStats = weapons, .m4_accessoryData = accessories };
    static const u16 expected[] = { 12, 60, 6, 4, 3, 2, 5 };

    scenario = "Status opening on slot 0, ID 3";
    inputs = statusScript;
    inputCount = sizeof(statusScript);
    nextInput = 0;
    memset(&gameState, 0, sizeof(gameState));
    drawFlags = (MenuContext_33C){ .m30_partyMemberId = { CONTROL_ID, 0xFF, TARGET_ID } };
    menu = (MenuContext){
        .m330_itemData = &statusData,
        .m33C_drawFlags = &drawFlags,
        .m4DC_currentlySelectedCharacter = 0,
    };
    gameState.m26C_party[CONTROL_ID] = (GameStateCharacter){
        .m56_battleCommandLoadout = 0, .m6A_weaponModifier = { 1 },
        .m58_attack = 30, .m5E_hitPercentage = 80, .m59_defence = 20, .m5F_evadePercentage = 12,
        .m5B_ether = 15, .m5C_etherDefence = 11, .m5A_agility = 8,
    };
    gameState.m26C_party[TARGET_ID] = (GameStateCharacter){
        .m56_battleCommandLoadout = 0, .m6A_weaponModifier = { 2 },
        .m58_attack = 10, .m5E_hitPercentage = 60, .m59_defence = 6, .m5F_evadePercentage = 4,
        .m5B_ether = 3, .m5C_etherDefence = 2, .m5A_agility = 5,
    };
    gameState.m26C_party[TARGET_ID].m4_weaponSlots[0].m0_weaponPower = 55;
    memset(statusData.mB8_computedStats, 0xFF, sizeof(expected));

    CHECK(openStatusMenu() == 1);
    CHECK(nextInput == inputCount);
    scenario = "Status after Cancel (slot 2, ID 5)";
    return checkStatusSnapshot(expected, 2);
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

static int runItemQuantities(const char* name, const u8 ids[QUANTITY_CELLS],
                             const u8 quantities[QUANTITY_CELLS], const u8 enabled[QUANTITY_CELLS]) {
    static MenuUsableItem quantityItems[FIRST_LIST_ID + LIST_ITEMS];
    static MenuContext_330 quantityData = { .m1C_usableItems = quantityItems };
    char cellDetail[80];

    scenario = name;
    inputs = quantityScript;
    inputCount = sizeof(quantityScript);
    nextInput = selectionCount = 0;
    gameState = (GameState){ 0 };
    memcpy(gameState.m2026_inventory0Ids, ids, QUANTITY_CELLS);
    memcpy(gameState.m1F90_inventory0Counts, quantities, QUANTITY_CELLS);
    drawFlags = (MenuContext_33C){ 0 };
    itemMenu = (MenuContext_42C){ 0 };
    menu = (MenuContext){ .m330_itemData = &quantityData, .m33C_drawFlags = &drawFlags, .m42C_itemMenu = &itemMenu };

    CHECK(openItemMenu() == 1);
    CHECK(nextInput == inputCount);
    CHECK(selectionCount == QUANTITY_CELLS);
    for (size_t cell = 0; cell < selectionCount; cell++) {
        snprintf(cellDetail, sizeof(cellDetail), "%s, cell %zu", name, cell);
        scenario = cellDetail;
        CHECK(itemMenu.m1184_enabled[cell] == enabled[cell]);
        CHECK(itemMenu.m0_names[cell].m7E_stringWidth == ids[cell]);
        CHECK(itemMenu.m800_counts[cell].m7E_stringWidth == quantities[cell]);
        CHECK(listSelections[cell].frame == cell + 1);
        CHECK(listSelections[cell].cursor == (s32)cell);
        CHECK(listSelections[cell].page == 0);
        CHECK(listSelections[cell].id == (enabled[cell] ? ids[cell] : -1));
        CHECK(listSelections[cell].showSelected == enabled[cell]);
        if (enabled[cell]) {
            CHECK(listSelections[cell].nameTag == ids[cell]);
            CHECK(listSelections[cell].countTag == quantities[cell]);
        }
    }
    for (size_t cell = selectionCount; cell < sizeof(itemMenu.m1184_enabled); cell++) {
        snprintf(cellDetail, sizeof(cellDetail), "%s, cell %zu", name, cell);
        CHECK(itemMenu.m1184_enabled[cell] == 0);
    }
    scenario = name;
    return 0;
}

int main(void) {
    /* The last idle frame is cleanup. Exhaustion draws one extra loop frame. */
    static const u8 cancel[] = { DOWN, CANCEL, IDLE };
    static const u8 confirm[] = { DOWN, CONFIRM, IDLE, IDLE };
    static const u8 fullHP[] = { DOWN, CONFIRM, CANCEL, IDLE };

    if (runPicker("wounded recipient cancel", cancel, sizeof(cancel), WOUNDED_HP, WOUNDED_HP, 0, ITEM_ID, 1) ||
        runPicker("last item confirm", confirm, sizeof(confirm), WOUNDED_HP, 90, 1u << TARGET_SLOT, 0, 0) ||
        /* Items not used up: the last one heals and stays, so the list waits for Cancel. */
        (keepItems = 1, runPicker("last item confirm, Items not used up", fullHP, sizeof(fullHP), WOUNDED_HP, 90, 0,
                                  ITEM_ID, 1)) || (keepItems = 0) ||
        runPicker("full HP confirm then cancel", fullHP, sizeof(fullHP), MAX_HP, MAX_HP, 0, ITEM_ID, 1) ||
        runSkillsSwitch() || runSkillsThreshold() || runItemList() ||
        runItemQuantities("Item quantities in adjacent cells", (const u8[]){ 29, 20, 0 },
                          (const u8[]){ 7, 42, 0 }, (const u8[]){ 1, 1, 0 }) ||
        runItemQuantities("Item quantities across a hole", (const u8[]){ 29, 0, 20 },
                          (const u8[]){ 7, 0, 42 }, (const u8[]){ 1, 0, 1 }) ||
        runStatusSwitch()) {
        return 1;
    }
    printf("menu item picker: %d checks passed\n", checks);
    return 0;
}
