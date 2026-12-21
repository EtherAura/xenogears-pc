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
    IDLE = 0, RIGHT = 0, DOWN = 1, LEFT = 2, UP = 3, CONFIRM = 4, CANCEL = 5, NEXT_MEMBER = 9,
    R2 = 9, L2 = 10, /* openItemMenu's page jumps: page += 8 and page -= 8, clamped */
    LIST_ITEMS = 17, FIRST_LIST_ID = 20,
    QUANTITY_CELLS = 3,
    SKILL_ROWS = 13, COMBO_WIDTH = 5, LEARNED_ENTRY_BASE = 7,
};

u32 computeSkillLearnPercent(u8 slot, u8 index);
void setupSkillEntryProgress(u8 index, u8 state, u16* image, u32 pct);
void setupSkillMenuPage(u8 slot);
void setupStatusMenuForCharacter3Sub2Sub1(s32 max, s32 x, s32 y, u8 compare, u8 hidden);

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
u8 skillPageLabelConfig[2 * 8];
u16 textSpriteMode0, textSpriteMode1;
u16 itemListScrollThumbHeight, itemListScrollStep;
s32 itemListMaxPage;
/* Blank layout and texture coordinates for the native character-name label. */
s32 characterNameLabelX[3], characterNameLabelY[3];
s32 infocardNameU[19], infocardNameV[19];
/* Scratch and zero layout offsets for the native Status gauges. */
s32 scaledStatsVar0, scaledStatsVar1, scaledStatsVar2, scaledStatsVar3, scaledStatsVar4;
u8 scaledStatsVar5, scaledStatsVar6;
s32 statusStatGaugePositionX, statusStatGaugePositionY;
s32 statusStatValuePositionX, statusStatValuePositionY;

static const char* scenario;
static const u8* inputs;
static size_t inputCount, nextInput;
static const u8 statusScript[] = { NEXT_MEMBER, CANCEL };
static const u8 skillScript[] = { R2, L2, CANCEL, IDLE }; /* freeSkillMenu draws once after Cancel. */
static struct {
    size_t frame;
    u8 slot;
} skillPages[3];
static size_t skillPageCount, skillUnloadFrame, skillFreeFrame;
static u8 idAfterConfirm, countAfterConfirm;
static const u8 listScript[] = {
    DOWN, DOWN, DOWN, DOWN, DOWN, DOWN, DOWN,
    DOWN, DOWN, RIGHT, RIGHT, LEFT, CANCEL,
};
/* Up and Left across the first-page boundary, with an in-page Up as the control. */
static const u8 boundaryScript[] = {
    DOWN, DOWN, DOWN, DOWN, DOWN, DOWN, DOWN, DOWN, DOWN,
    UP, UP, UP, UP, UP, UP, UP,
    UP, UP, DOWN, UP,
    DOWN, DOWN, DOWN, DOWN, DOWN, DOWN, DOWN, DOWN,
    UP, UP, UP, UP, UP, UP, UP,
    LEFT, LEFT, LEFT, CANCEL,
};
/* R2 and L2 page jumps, each pressed twice so the second clamps at the list's end. */
static const u8 pageJumpScript[] = {
    DOWN, DOWN, DOWN, DOWN, DOWN, DOWN, DOWN,
    R2, R2, L2, L2, CANCEL,
};
/* Confirm slot 16 on the second page, scroll to the first page's top row, Confirm again to swap. */
static const u8 swapScript[] = {
    DOWN, DOWN, DOWN, DOWN, DOWN, DOWN, DOWN, DOWN, DOWN,
    CONFIRM,
    UP, UP, UP, UP, UP, UP, UP,
    UP,
    CONFIRM, CANCEL,
};
static const u8 swapCancelScript[] = {
    CONFIRM, RIGHT, CANCEL, CONFIRM, RIGHT, CONFIRM, CANCEL,
};
static struct {
    u8 ids[sizeof(gameState.m2026_inventory0Ids)];
    u8 counts[sizeof(gameState.m1F90_inventory0Counts)];
} swapCancelInventoryAtDraw[sizeof(swapCancelScript)];
/* m50_draw444[1] (the swap pointer) as each menuDraw finds it: the previous frame's glyph update. */
static u8 swapGlyphAtDraw[sizeof(swapScript)];
/* useItemOnParty's recipient path: its window (index 2) and party cards. */
static int recipientWindowHits, partyCardHits;
static const u8 quantityScript[] = { RIGHT, RIGHT, CANCEL };
static s32 descriptionId;
static struct {
    size_t frame;
    s32 cursor, page, id;
    u8 showSelected;
    u8 nameTag, countTag;
} listSelections[sizeof(boundaryScript) > sizeof(listScript) ? sizeof(boundaryScript) : sizeof(listScript)];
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
    if (inputs == swapScript) {
        swapGlyphAtDraw[nextInput] = drawFlags.m50_draw444[1];
    }
    if (inputs == swapCancelScript) {
        memcpy(swapCancelInventoryAtDraw[nextInput].ids, gameState.m2026_inventory0Ids,
               sizeof(gameState.m2026_inventory0Ids));
        memcpy(swapCancelInventoryAtDraw[nextInput].counts, gameState.m1F90_inventory0Counts,
               sizeof(gameState.m1F90_inventory0Counts));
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
    if (inputs == skillScript && storage == menu.m438_skillMenu) {
        skillFreeFrame = nextInput;
    }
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
static u8 skillPercentCodes[3][2];
static const u8 skillGlyphPolyCounts[] = { 2, 1, 1 };
static struct SkillGlyphCall {
    s32 glyph;
    void* polys;
    s32 oddOrEven;
    s16 x, y;
} skillGlyphCalls[sizeof(skillGlyphPolyCounts)];
static size_t skillGlyphCallCount;
static int captureSkillGlyphs;

u8* getUsableItemName(s32 id) {
    if (inputs == quantityScript) {
        taggedItemName[0] = id;
        return taggedItemName;
    }
    return emptyText;
}
u8* getDeathblowName(s32 bank, s32 idx) { return emptyText; }
s32 setupStringInPolyFT4(struct Font* font, s32 glyph, void* polys, s32 oddOrEven, s16 x, s16 y, u16 scale) {
    if (captureSkillGlyphs) {
        size_t i = skillGlyphCallCount++;
        if (i < sizeof(skillGlyphPolyCounts)) {
            skillGlyphCalls[i] = (struct SkillGlyphCall){ glyph, polys, oddOrEven, x, y };
            return skillGlyphPolyCounts[i];
        }
    }
    return 1; /* One rendered quad per glyph submitted by the native code. */
}
u8* getDialogParamPointer(u8* data, s32 id) {
    descriptionId = id;
    return emptyText;
}
u8* pcGameTextItemDescription(u8* data, s32 id, s32 member) {
    if (member != 15) abort();
    return getDialogParamPointer(data, id);
}
void decodeCharacterCodes(u16* codes, u8* out, u32 count) {
    out[0] = 0;
    if (count == 3) {
        memcpy(skillPercentCodes, codes, sizeof(skillPercentCodes));
    }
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
void SetShadeTex(void* poly, s32 enabled) {}
void SetPolyG4(void* poly) {}
u16 GetTPage(s32 type, s32 blend, s32 x, s32 y) { return 0; }
void initMemoryCardTransparentPoly(POLY_FT4* poly) {}
void setupMenuPolyFT4(POLY_FT4* poly, u16 x, u16 y, u8 u, u8 v, u16 w, u16 h) {}
void countField33C_C(u8 count, u8* flags) {}
void j_setupMenuContext4E0(u8 count, MenuContext_4E0* labels, void* config, u8* flags) {}
void updateMenuSelection2(s32 count, MenuContext_4E0* rows, void* unused, s32* xOffsets,
                          u8* flags, u8 sel, u8 base, u8 mode) {}
void setMenuPolyShadeMode(POLY_FT4* poly, u8 mode) {}
void setMenuBoxShadeMode(u8 box, u8 mode) {}
void setupPartyCard(MenuContext_1E08* card, u8 id, u8 row, s32* x, s32* y, u8 mode) { partyCardHits++; }
void __wrap_iniMenuContext364And380(u8 index, u16 x, u16 y, u16 width, u16 height,
                                   u8 animate, u8 transformDisabled, s32 arg7, u8 arg8) {
    recipientWindowHits += index == 2;
}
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

/* The loop tests start with no learned skills, so only the requirements table is read. */
void __wrap_loadSharedMenuData2(u8 mode) {
    static MenuStatTable requirements[11];
    if (inputs != skillScript) abort();
    if (mode == 4) {
        menu.m438_skillMenu->m2578_skillRequirements = requirements;
    } else if (mode == 0x14) {
        skillUnloadFrame = nextInput;
    } else {
        abort();
    }
}

/* setupSkillMenuPage shares an object with the loop and passes its slot here once per refresh. */
void __real_setupCharacterNameLabel(MenuContext_4E0* label, u8 slot, u8 isGear, u8 pos);
void __wrap_setupCharacterNameLabel(MenuContext_4E0* label, u8 slot, u8 isGear, u8 pos) {
    if (inputs == skillScript) {
        if (skillPageCount == sizeof(skillPages) / sizeof(skillPages[0])) {
            fprintf(stderr, "%s: unexpected Skills refresh at frame %zu\n", scenario, nextInput);
            exit(EXIT_FAILURE);
        }
        skillPages[skillPageCount].frame = nextInput;
        skillPages[skillPageCount++].slot = slot;
    }
    __real_setupCharacterNameLabel(label, slot, isGear, pos);
}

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
static int drivesEnabled;
int pcPerfectWorks(int feature) {
    if (feature != PW_DRIVES) abort();
    return drivesEnabled;
}
/* Cheats (F1 > Battles > Cheats): Items not used up, for the scenario that turns it on. */
static int keepItems;
int pcGameplayCheat(int cheat) { return cheat == PC_CHEAT_KEEP_ITEMS && keepItems; }

static void setupPicker(const char* name, const u8* script, size_t frames, u16 startHP) {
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
}

static int runPicker(const char* name, const u8* script, size_t frames, u16 startHP,
                     u16 expectedHP, u8 expectedMask, u8 expectedId, u8 expectedCount) {
    setupPicker(name, script, frames, startHP);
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

static int runPartyHeal(const char* name, u16 firstHP, u16 expectedFirstHP) {
    enum { NONPARTY_ID = 4, NONPARTY_HP = 11 };
    static const u8 confirm[] = { IDLE, CONFIRM, IDLE, IDLE };

    setupPicker(name, confirm, sizeof(confirm), WOUNDED_HP);
    items[ITEM_ID].m4_target = 1;
    gameState.m26C_party[CONTROL_ID].m4C_HP = firstHP;
    gameState.m26C_party[NONPARTY_ID] = (GameStateCharacter){ .m4C_HP = NONPARTY_HP, .m4E_MaxHP = MAX_HP };

    u8 mask = useItemOnParty(0, INVENTORY_SLOT);
    CHECK(nextInput == inputCount);
    CHECK(mask == 5);
    CHECK(gameState.m26C_party[CONTROL_ID].m4C_HP == expectedFirstHP);
    CHECK(gameState.m26C_party[TARGET_ID].m4C_HP == 90);
    CHECK(gameState.m26C_party[NONPARTY_ID].m4C_HP == NONPARTY_HP);
    CHECK(idAfterConfirm == 0);
    CHECK(countAfterConfirm == 0);
    CHECK(gameState.m2026_inventory0Ids[INVENTORY_SLOT] == 0);
    CHECK(gameState.m1F90_inventory0Counts[INVENTORY_SLOT] == 0);

    items[ITEM_ID].m4_target = 0;
    memset(&gameState.m26C_party[NONPARTY_ID], 0, sizeof(gameState.m26C_party[NONPARTY_ID]));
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

u8 __real_runSkillMenu(u8 slot);
static int runSkillsLoop(void) {
    static const struct {
        const char* name;
        u8 party[3];
        u8 slots[3];
        size_t pages;
    } cases[] = {
        { "Skills skip ID 7", { 3, 7, 5 }, { 0, 2, 0 }, 3 },
        { "Skills skip ID 8", { 3, 8, 5 }, { 0, 2, 0 }, 3 },
        { "Skills switch through ID 4", { 3, 4, 5 }, { 0, 1, 0 }, 3 },
        { "Skills only slot 0 eligible", { 3, 7, 8 }, { 0 }, 1 },
    };

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        scenario = cases[i].name;
        inputs = skillScript;
        inputCount = sizeof(skillScript);
        nextInput = skillPageCount = skillUnloadFrame = skillFreeFrame = 0;
        memset(&gameState, 0, sizeof(gameState));
        drawFlags = (MenuContext_33C){ 0 };
        memcpy(drawFlags.m30_partyMemberId, cases[i].party, sizeof(cases[i].party));
        menu = (MenuContext){ .m330_itemData = &itemData, .m33C_drawFlags = &drawFlags };

        CHECK(__real_runSkillMenu(0) == 1);
        inputs = NULL;
        CHECK(nextInput == inputCount);
        CHECK(skillPageCount == cases[i].pages);
        for (size_t page = 0; page < skillPageCount; page++) {
            CHECK(skillPages[page].frame == page + 1);
            CHECK(skillPages[page].slot == cases[i].slots[page]);
        }
        CHECK(drawFlags.m4D_draw438 == 0);
        CHECK(skillUnloadFrame == inputCount);
        CHECK(skillFreeFrame == inputCount);
    }
    return 0;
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

static int runSkillsPercent(void) {
    static const u16 progress[] = { 9, 0, 0xFFFF, 11, 0, 1, 2 };
    static const u16 mixed[] = { 0, 10, 0xFFFF, 10, 0, 3, 3 };
    static MenuStatTable requirements[11];
    static MenuContext_438 skills;
    char rowDetail[64];

    memset(&gameState, 0, sizeof(gameState));
    memset(requirements, 0, sizeof(requirements));
    memset(&skills, 0, sizeof(skills));
    skills.m2578_skillRequirements = requirements;
    drawFlags = (MenuContext_33C){ .m30_partyMemberId = { CONTROL_ID, 0xFF, TARGET_ID } };
    menu = (MenuContext){ .m33C_drawFlags = &drawFlags, .m438_skillMenu = &skills };

    scenario = "Skills percentage with mixed requirements";
    memcpy(gameState.m26C_party[TARGET_ID].m90_deathblowProgress, progress, sizeof(progress));
    memcpy(requirements[TARGET_ID].m0_requirements[0], mixed, sizeof(mixed));
    /* Zero requirements drop out. The 0xFFFF marker counts for zero, giving (0 + 0 + 100 + 33 + 66) / 5. */
    CHECK(computeSkillLearnPercent(TARGET_SLOT, 0) == 39);

    scenario = "Skills percentage with no requirements";
    memset(requirements, 0, sizeof(requirements));
    CHECK(computeSkillLearnPercent(TARGET_SLOT, 0) == 0);

    memset(&gameState, 0, sizeof(gameState));
    gameState.m26C_party[TARGET_ID].m90_deathblowProgress[0] = 3;
    for (int row = 6; row < SKILL_ROWS; row++) {
        u32 withoutFlag = row == 6 ? 75 : 0;
        snprintf(rowDetail, sizeof(rowDetail), "Skills percentage, row %d", row);
        scenario = rowDetail;
        memset(requirements, 0, sizeof(requirements));
        requirements[TARGET_ID].m0_requirements[row][0] = 4;
        gameState.m22B6_gameFlags = 0;
        CHECK(computeSkillLearnPercent(TARGET_SLOT, row) == withoutFlag);
        gameState.m22B6_gameFlags = 0x2000;
        CHECK(computeSkillLearnPercent(TARGET_SLOT, row) == withoutFlag);
        gameState.m22B6_gameFlags = 0x4000;
        CHECK(computeSkillLearnPercent(TARGET_SLOT, row) == 75);
    }
    scenario = "Skills percentage";
    return 0;
}

/* Call state 2 directly so the page's 50% threshold doesn't hide the smaller values. */
static int runSkillsProgress(void) {
    enum { ROW = 2, BAR_X = 0xD4 };
    static const struct {
        u8 percent;
        u8 codes[3];
        s16 width;
    } cases[] = {
        {   0, { 0xC3, 0x10, 0x10 },  0 },
        {   5, { 0xC3, 0x10, 0x15 },  2 },
        {  42, { 0xC3, 0x14, 0x12 }, 22 },
        /* The hundreds digit consumes 100 before the bar width is calculated. */
        { 100, { 0x11, 0x10, 0x10 },  0 },
    };
    static MenuContext_438 skills;
    u16 image[0x28 * 13];
    char detail[64];

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        u8 buffer = i & 1;
        const POLY_G4* bar = &skills.m21D0_bars[ROW][buffer];
        snprintf(detail, sizeof(detail), "Skills progress, %d%% (buffer %d)", cases[i].percent, buffer);
        scenario = detail;
        memset(&skills, 0, sizeof(skills));
        skills.m25B0_barOddOrEven[ROW] = 0xFF;
        memset(skillPercentCodes, 0xFF, sizeof(skillPercentCodes));
        menu = (MenuContext){ .m308_oddOrEven = buffer, .m438_skillMenu = &skills };

        setupSkillEntryProgress(ROW, 2, image, cases[i].percent);
        for (int digit = 0; digit < 3; digit++) {
            CHECK(skillPercentCodes[digit][0] == cases[i].codes[digit]);
            CHECK(skillPercentCodes[digit][1] == 0);
        }
        CHECK(skills.m25B0_barOddOrEven[ROW] == buffer);
        CHECK(skills.m25A3_showBar[ROW] == 1);
        CHECK(bar->x0 == BAR_X);
        CHECK(bar->x2 == BAR_X);
        CHECK(bar->x1 - bar->x0 == cases[i].width);
        CHECK(bar->x3 - bar->x2 == cases[i].width);
    }
    scenario = "Skills progress";
    return 0;
}

/* Gaps preserve screen positions, while each destination follows the preceding polygons. */
static int runSkillsSparseGlyphs(void) {
    enum { ROW = 12 };
    static const struct {
        u8 position, glyph;
        s16 x;
        u8 offset;
    } expected[] = {
        { 0, 0x21, 212, 0 },
        { 2, 0x32, 244, 2 },
        { 4, 0x43, 276, 3 },
    };
    static MenuContext_438 skills;
    u16 image[0x28 * 13];

    scenario = "Skills sparse learned glyphs (row 12, buffer 1)";
    memset(&skills, 0, sizeof(skills));
    menu = (MenuContext){ .m308_oddOrEven = 1, .m438_skillMenu = &skills };
    memset(skillComboGlyphs, 0xFF, sizeof(skillComboGlyphs));
    for (size_t i = 0; i < sizeof(expected) / sizeof(expected[0]); i++) {
        skillComboGlyphs[ROW * COMBO_WIDTH + expected[i].position] = expected[i].glyph;
    }

    skillGlyphCallCount = 0;
    captureSkillGlyphs = 1;
    setupSkillEntryProgress(ROW, 1, image, 0);
    captureSkillGlyphs = 0;

    CHECK(skillGlyphCallCount == sizeof(expected) / sizeof(expected[0]));
    for (size_t i = 0; i < skillGlyphCallCount; i++) {
        CHECK(skillGlyphCalls[i].glyph == expected[i].glyph);
        CHECK(skillGlyphCalls[i].x == expected[i].x);
        CHECK(skillGlyphCalls[i].y == 187);
        CHECK(skillGlyphCalls[i].polys == &skills.mD80_glyphs[ROW][expected[i].offset]);
        CHECK(skillGlyphCalls[i].oddOrEven == 1);
    }
    CHECK(skills.m2589_glyphOddOrEven[ROW] == 1);
    for (int row = 0; row < SKILL_ROWS; row++) {
        CHECK(skills.m257C_glyphCount[row] == (row == ROW ? 4 : 0));
    }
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

static int runStatusCaps(void) {
    static const struct {
        const char* name;
        u8 agilityBonus;
        int drives;
        u16 expected[7];
    } cases[] = {
        { "Status caps, agility total 20", 2, 0, { 250, 99, 250, 99, 250, 250, 20 } },
        { "Status caps, agility total 21 with drives off", 3, 0, { 250, 99, 250, 99, 250, 250, 16 } },
        { "Status caps, agility total 21 with drives on", 3, 1, { 250, 99, 250, 99, 250, 250, 20 } },
    };
    GameStateCharacter character = {
        .m56_battleCommandLoadout = 0,
        .m4_weaponSlots = { { .m0_weaponPower = 100 } },
        .m58_attack = 180, .m59_defence = 180, .m5B_ether = 180, .m5C_etherDefence = 180,
        .m28_attackBonus = 0, .m29_defenceBonus = 80, .m2B_etherBonus = 80, .m2C_etherDefenceBonus = 80,
        .m2D_accessoryDefence = 4,
        .m5E_hitPercentage = 90, .m5F_evadePercentage = 90, .m2E_hitBonus = 12, .m2F_evadeBonus = 12,
        .m5A_agility = 18,
    };
    GameStateCharacter savedCharacter = gameState.m26C_party[TARGET_ID];
    int savedDrives = drivesEnabled;

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        MenuContext_330 statusData = { 0 };
        char statDetail[80];

        character.m2A_agilityBonus = cases[i].agilityBonus;
        gameState.m26C_party[TARGET_ID] = character;
        drivesEnabled = cases[i].drives;
        setupStatusMenuForCharacter2(&statusData, TARGET_ID);
        gameState.m26C_party[TARGET_ID] = savedCharacter;
        drivesEnabled = savedDrives;

        for (size_t stat = 0; stat < sizeof(cases[i].expected) / sizeof(cases[i].expected[0]); stat++) {
            snprintf(statDetail, sizeof(statDetail), "%s, stat %zu", cases[i].name, stat);
            scenario = statDetail;
            CHECK(statusData.mB8_computedStats[stat] == cases[i].expected[stat]);
        }
    }
    scenario = "Status caps";
    return 0;
}

typedef struct {
    s32 cursor, offset, id;
} ListExpect;

/* 17 contiguous synthetic entries (IDs 20..36); the script's selections must match expected. */
static int runListScript(const char* name, const u8* script, size_t frames,
                         const ListExpect* expected, size_t expectedCount) {
    static MenuUsableItem listItems[FIRST_LIST_ID + LIST_ITEMS];
    static MenuContext_330 listData = { .m1C_usableItems = listItems };
    static MenuContext_42C listMenu;
    u8 initialIds[sizeof(gameState.m2026_inventory0Ids)] = { 0 };
    u8 initialCounts[sizeof(gameState.m1F90_inventory0Counts)] = { 0 };
    char frameDetail[96];

    scenario = name;
    inputs = script;
    inputCount = frames;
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
    CHECK(selectionCount == expectedCount);
    for (size_t frame = 0; frame < selectionCount; frame++) {
        snprintf(frameDetail, sizeof(frameDetail), "%s, frame %zu", name, frame + 1);
        scenario = frameDetail;
        CHECK(listSelections[frame].frame == frame + 1);
        CHECK(listSelections[frame].cursor == expected[frame].cursor);
        CHECK(listSelections[frame].page * 2 == expected[frame].offset);
        CHECK(listSelections[frame].id == expected[frame].id);
        CHECK(listSelections[frame].showSelected == (expected[frame].id >= 0));
    }
    snprintf(frameDetail, sizeof(frameDetail), "%s, inventory after Cancel", name);
    scenario = frameDetail;
    CHECK(memcmp(gameState.m2026_inventory0Ids, initialIds, sizeof(initialIds)) == 0);
    CHECK(memcmp(gameState.m1F90_inventory0Counts, initialCounts, sizeof(initialCounts)) == 0);
    scenario = name;
    return 0;
}

static int runItemList(void) {
    /* Selection is presented before processing each frame's button. */
    static const ListExpect expected[] = {
        { 0, 0, 20 }, { 2, 0, 22 }, { 4, 0, 24 }, { 6, 0, 26 },
        { 8, 0, 28 }, { 10, 0, 30 }, { 12, 0, 32 }, { 14, 0, 34 },
        { 14, 2, 36 }, { 14, 2, 36 }, { 15, 2, -1 }, { 15, 2, -1 }, { 14, 2, 36 },
    };
    return runListScript("Item list last row", listScript, sizeof(listScript),
                         expected, sizeof(expected) / sizeof(expected[0]));
}

/* openItemMenu's page-- branches: Up keeps the cursor, Left lands on cursor 1. */
static int runItemListBackward(void) {
    /* Frame N shows the state after N-1 buttons; the Cancel frame shows the last. */
    static const ListExpect expected[] = {
        { 0, 0, 20 },
        /* DOWN x9: the eighth crosses to offset 2, the ninth clamps on the last page. */
        { 2, 0, 22 }, { 4, 0, 24 }, { 6, 0, 26 }, { 8, 0, 28 },
        { 10, 0, 30 }, { 12, 0, 32 }, { 14, 0, 34 }, { 14, 2, 36 }, { 14, 2, 36 },
        /* UP x7 within offset 2; the last is the in-page control from 2 to 0 (22, not 20). */
        { 12, 2, 34 }, { 10, 2, 32 }, { 8, 2, 30 }, { 6, 2, 28 },
        { 4, 2, 26 }, { 2, 2, 24 }, { 0, 2, 22 },
        /* UP crosses to the first page with cursor 0; UP again clamps. */
        { 0, 0, 20 }, { 0, 0, 20 },
        /* DOWN, then an in-page UP back to the top. */
        { 2, 0, 22 }, { 0, 0, 20 },
        /* DOWN x7 and DOWN back to offset 2, then UP x7 to its top row. */
        { 2, 0, 22 }, { 4, 0, 24 }, { 6, 0, 26 }, { 8, 0, 28 },
        { 10, 0, 30 }, { 12, 0, 32 }, { 14, 0, 34 }, { 14, 2, 36 },
        { 12, 2, 34 }, { 10, 2, 32 }, { 8, 2, 30 }, { 6, 2, 28 },
        { 4, 2, 26 }, { 2, 2, 24 }, { 0, 2, 22 },
        /* LEFT crosses to the first page with cursor 1 (21, not 20), LEFT to 0, LEFT clamps. */
        { 1, 0, 21 }, { 0, 0, 20 }, { 0, 0, 20 },
    };
    _Static_assert(sizeof(expected) / sizeof(expected[0]) == sizeof(boundaryScript),
                   "one selection per frame, Cancel included");
    return runListScript("Item list first-page boundary", boundaryScript, sizeof(boundaryScript),
                         expected, sizeof(expected) / sizeof(expected[0]));
}

/* openItemMenu's L2/R2 branches: the page jumps by 8 and clamps, the cursor stays, the selection redraws. */
static int runItemListPageJumps(void) {
    /* Frame N shows the state after N-1 buttons; the Cancel frame shows the last. */
    static const ListExpect expected[] = {
        { 0, 0, 20 },
        /* DOWN x7 to the first page's last row. */
        { 2, 0, 22 }, { 4, 0, 24 }, { 6, 0, 26 }, { 8, 0, 28 },
        { 10, 0, 30 }, { 12, 0, 32 }, { 14, 0, 34 },
        /* R2 clamps at itemListMaxPage 1 keeping cursor 14; R2 again stays. */
        { 14, 2, 36 }, { 14, 2, 36 },
        /* L2 clamps at page 0 keeping cursor 14; L2 again stays. */
        { 14, 0, 34 }, { 14, 0, 34 },
    };
    _Static_assert(sizeof(expected) / sizeof(expected[0]) == sizeof(pageJumpScript),
                   "one selection per frame, Cancel included");
    if (runListScript("Item list page jumps", pageJumpScript, sizeof(pageJumpScript),
                      expected, sizeof(expected) / sizeof(expected[0]))) {
        return 1;
    }
    CHECK(itemListMaxPage == 1);
    return 0;
}

/* openItemMenu's Confirm pair on two slots: swapInventorySlots, then the redrawn first page. */
static void setupItemListSwap(const char* name, const u8* script, size_t frames,
                              const u8* ids, const u8* counts) {
    static MenuUsableItem swapItems[FIRST_LIST_ID + LIST_ITEMS];
    static MenuContext_330 swapData = { .m1C_usableItems = swapItems };
    static MenuContext_42C swapMenu;

    scenario = name;
    inputs = script;
    inputCount = frames;
    nextInput = selectionCount = 0;
    recipientWindowHits = partyCardHits = 0;
    for (int id = FIRST_LIST_ID; id < FIRST_LIST_ID + LIST_ITEMS; id++) {
        /* Field-usable, so a same-slot Confirm would open useItemOnParty's recipient window. */
        swapItems[id] = (MenuUsableItem){ .m6_flags = 0x80, .m8_amount = 1, .mA_flags = 0x8000 };
    }
    gameState = (GameState){ 0 };
    memcpy(gameState.m2026_inventory0Ids, ids, sizeof(gameState.m2026_inventory0Ids));
    memcpy(gameState.m1F90_inventory0Counts, counts, sizeof(gameState.m1F90_inventory0Counts));
    drawFlags = (MenuContext_33C){ 0 };
    swapMenu = (MenuContext_42C){ 0 };
    menu = (MenuContext){ .m330_itemData = &swapData, .m33C_drawFlags = &drawFlags, .m42C_itemMenu = &swapMenu };
}

static int runItemListSwap(void) {
    enum { SWAP_SLOT = 16, SWAP_CONFIRM_FRAME = 10, CROSS_FRAME = 18 };
    /* Frame N shows the state after N-1 buttons. The first Confirm keeps prevCursor, so frame 11 has none. */
    static const struct {
        size_t frame;
        ListExpect at;
    } expected[] = {
        { 1, { 0, 0, 20 } }, { 2, { 2, 0, 22 } }, { 3, { 4, 0, 24 } }, { 4, { 6, 0, 26 } },
        { 5, { 8, 0, 28 } }, { 6, { 10, 0, 30 } }, { 7, { 12, 0, 32 } }, { 8, { 14, 0, 34 } },
        { 9, { 14, 2, 36 } }, { 10, { 14, 2, 36 } },
        /* UP x7 within offset 2 with the swap pending, then UP to the first page. */
        { 12, { 12, 2, 34 } }, { 13, { 10, 2, 32 } }, { 14, { 8, 2, 30 } }, { 15, { 6, 2, 28 } },
        { 16, { 4, 2, 26 } }, { 17, { 2, 2, 24 } }, { 18, { 0, 2, 22 } }, { 19, { 0, 0, 20 } },
        /* After the swap: slot 0 now holds ID 36, not the stale 20. */
        { 20, { 0, 0, 36 } },
    };
    u8 initialIds[sizeof(gameState.m2026_inventory0Ids)] = { 0 };
    u8 initialCounts[sizeof(gameState.m1F90_inventory0Counts)] = { 0 };
    char frameDetail[96];
    const char* name = "Item list swap across pages";

    memset(swapGlyphAtDraw, 0xFF, sizeof(swapGlyphAtDraw));
    for (int slot = 0; slot < LIST_ITEMS; slot++) {
        initialIds[slot] = FIRST_LIST_ID + slot;
        initialCounts[slot] = slot + 1;
    }
    setupItemListSwap(name, swapScript, sizeof(swapScript), initialIds, initialCounts);

    CHECK(openItemMenu() == 1);
    CHECK(nextInput == inputCount);
    CHECK(selectionCount == sizeof(expected) / sizeof(expected[0]));
    for (size_t i = 0; i < selectionCount; i++) {
        snprintf(frameDetail, sizeof(frameDetail), "%s, selection %zu", name, i + 1);
        scenario = frameDetail;
        CHECK(listSelections[i].frame == expected[i].frame);
        CHECK(listSelections[i].cursor == expected[i].at.cursor);
        CHECK(listSelections[i].page * 2 == expected[i].at.offset);
        CHECK(listSelections[i].id == expected[i].at.id);
        CHECK(listSelections[i].showSelected == 1);
    }
    /* The swap pointer: hidden until the first Confirm's frame updates it, shown on offset 2 through
     * the frame that crosses to offset 0, hidden by the second Confirm's frame (swap 16 still pending
     * when its glyph update ran, since swap resets after it). */
    for (size_t frame = 1; frame <= sizeof(swapScript); frame++) {
        snprintf(frameDetail, sizeof(frameDetail), "%s, swap pointer at draw %zu", name, frame);
        scenario = frameDetail;
        u8 shown = frame > SWAP_CONFIRM_FRAME + 1 && frame <= CROSS_FRAME + 1;
        CHECK(swapGlyphAtDraw[frame - 1] == shown);
    }
    scenario = name;
    CHECK(drawFlags.m50_draw444[1] == 0); /* freeMenuPointerGlyph on exit */

    snprintf(frameDetail, sizeof(frameDetail), "%s, inventory after Cancel", name);
    scenario = frameDetail;
    CHECK(gameState.m2026_inventory0Ids[0] == FIRST_LIST_ID + SWAP_SLOT);
    CHECK(gameState.m1F90_inventory0Counts[0] == SWAP_SLOT + 1);
    CHECK(gameState.m2026_inventory0Ids[SWAP_SLOT] == FIRST_LIST_ID);
    CHECK(gameState.m1F90_inventory0Counts[SWAP_SLOT] == 1);
    for (size_t slot = 1; slot < sizeof(initialIds); slot++) {
        if (slot != SWAP_SLOT) {
            CHECK(gameState.m2026_inventory0Ids[slot] == initialIds[slot]);
            CHECK(gameState.m1F90_inventory0Counts[slot] == initialCounts[slot]);
        }
    }

    /* useItemOnParty never ran: no recipient window, no party cards (pcMenuChild aborts if reached). */
    scenario = name;
    CHECK(recipientWindowHits == 0);
    CHECK(partyCardHits == 0);
    return 0;
}

static int runItemListSwapCancel(void) {
    static const u8 initialIds[sizeof(gameState.m2026_inventory0Ids)] = { 20, 21, 22 };
    static const u8 initialCounts[sizeof(gameState.m1F90_inventory0Counts)] = { 2, 4, 7 };
    static const u8 finalIds[sizeof(initialIds)] = { 20, 22, 21 };
    static const u8 finalCounts[sizeof(initialCounts)] = { 2, 7, 4 };
    const char* name = "Item list cancel and restart swap";
    char frameDetail[96];

    setupItemListSwap(name, swapCancelScript, sizeof(swapCancelScript), initialIds, initialCounts);
    CHECK(openItemMenu() == 1);
    CHECK(nextInput == inputCount);

    /* Draw runs before processing the button. The inventory changes only after input 6. */
    for (size_t frame = 0; frame < sizeof(swapCancelScript); frame++) {
        snprintf(frameDetail, sizeof(frameDetail), "%s, before input %zu", name, frame + 1);
        scenario = frameDetail;
        const u8* ids = frame == 6 ? finalIds : initialIds;
        const u8* counts = frame == 6 ? finalCounts : initialCounts;
        CHECK(memcmp(swapCancelInventoryAtDraw[frame].ids, ids, sizeof(initialIds)) == 0);
        CHECK(memcmp(swapCancelInventoryAtDraw[frame].counts, counts, sizeof(initialCounts)) == 0);
    }

    scenario = name;
    CHECK(memcmp(gameState.m2026_inventory0Ids, finalIds, sizeof(finalIds)) == 0);
    CHECK(memcmp(gameState.m1F90_inventory0Counts, finalCounts, sizeof(finalCounts)) == 0);
    CHECK(recipientWindowHits == 0);
    CHECK(partyCardHits == 0);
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

static int runStatusGauges(const char* name, u8 compare) {
    MenuContext_35C selected = { 0 };
    MenuContext_360 equipment = { .m280_stats = { 20, 40, 30, 10, 10, 10, 80 } };
    MenuContext_330 candidate = { .mB8_computedStats = { 40, 20, 30, 10, 10, 10, 100 } };
    static const s16 baseWidths[2][3] = { { 25, 12, 19 }, { 12, 25, 19 } };
    static const s16 compareWidths[] = { 12, 12, 0 };
    static const s16 compareLeft[] = { 12, 13, 19 };
    static const u8 compareLengths[] = { 3, 3, 0, 0, 0, 0 };
    char rowDetail[80];

    menu = (MenuContext){ .m308_oddOrEven = 1, .m330_itemData = &candidate,
                          .m35C_selectedStats = &selected, .m360_equipment = &equipment };
    selected.m32C0_EB0Length[6] = 7;
    selected.m32CE_1770Length[6] = 8;
    setupStatusMenuForCharacter3Sub2Sub1(0, 160, 112, compare, 1);
    menu = (MenuContext){ 0 };

    /* The hidden candidate value of 100 still sets the scale for both modes. */
    for (size_t row = 0; row < 6; row++) {
        snprintf(rowDetail, sizeof(rowDetail), "%s, row %zu", name, row);
        scenario = rowDetail;
        CHECK(selected.m32EA_rowEnabled[row] == 1);
        CHECK(selected.m32CE_1770Length[row] == (compare ? compareLengths[row] : 0));
        if (row < 3) {
            const SVECTOR* base = selected.m3100_gaugeVertex[row];
            CHECK(base[1].vx - base[0].vx == baseWidths[compare][row]);
        }
        const SVECTOR* delta = selected.m31E0_gaugeVertex[row];
        if (compare && row < 3) {
            CHECK(delta[0].vx == compareLeft[row]);
            CHECK(delta[1].vx - delta[0].vx == compareWidths[row]);
        }
        if (!compare) {
            for (size_t vertex = 0; vertex < 4; vertex++) {
                CHECK(delta[vertex].vx == 0 && delta[vertex].vy == 0 && delta[vertex].vz == 0);
            }
        }
    }
    scenario = name;
    CHECK(selected.m32EA_rowEnabled[6] == 0);
    CHECK(selected.m32C0_EB0Length[6] == 7);
    CHECK(selected.m32CE_1770Length[6] == 8);
    CHECK(selected.m32F2_drawSecondGauge == compare);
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
        runPartyHeal("party heal, both wounded", CONTROL_HP, 120) ||
        runPartyHeal("party heal, first member full", MAX_HP, MAX_HP) ||
        runSkillsSwitch() || runSkillsLoop() || runSkillsThreshold() || runSkillsPercent() || runSkillsProgress() ||
        runSkillsSparseGlyphs() || runItemList() || runItemListBackward() ||
        runItemListPageJumps() || runItemListSwap() || runItemListSwapCancel() ||
        runItemQuantities("Item quantities in adjacent cells", (const u8[]){ 29, 20, 0 },
                          (const u8[]){ 7, 42, 0 }, (const u8[]){ 1, 1, 0 }) ||
        runItemQuantities("Item quantities across a hole", (const u8[]){ 29, 0, 20 },
                          (const u8[]){ 7, 0, 42 }, (const u8[]){ 1, 0, 1 }) ||
        runStatusSwitch() || runStatusCaps() || runStatusGauges("Status compare gauges", 1) ||
        runStatusGauges("Status base gauges", 0)) {
        return 1;
    }
    printf("menu item picker: %d checks passed\n", checks);
    return 0;
}
