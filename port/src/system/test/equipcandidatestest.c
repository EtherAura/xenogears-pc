/* Exercise the native equipment menu's on-foot candidate builder and weapon confirmation. */
#ifdef PLATFORM_PC
#include <stdlib.h>
#include <string.h>
#include "main/dialog.h"
#include "main/game_state.h"
#include "main/memory.h"
#include "menu/menu.h"
#include "pc_comfort.h"
#include "pc_pad.h"
#include "pc_perfectworks.h"
#include "pc_pwrules.h"
#include "pc_retail_heap.h"
#include "pc_state.h"
#include "system/gameplay.h"
#include "system/settings.h"

enum {
    PARTY_SLOT = 1, BILLY = 4, OTHER_CHARACTER = 1,
    BILLY_MASK = 1 << BILLY, OTHER_MASK = 1 << OTHER_CHARACTER,
    SUBSLOT = 1, MATCHING_TYPE = 4, OTHER_TYPE = 3,
    EQUIPPED_ID = 70, OTHER_EQUIPPED_ID = 71, CANDIDATE_CAPACITY = 200,
    MIDDLE_ACCESSORY_KIND = 2,
};

static MenuWeaponStats weapons[OTHER_EQUIPPED_ID + 1] = {
    [12] = { .m0_equipMask = BILLY_MASK | OTHER_MASK, .m6_slotType = { MATCHING_TYPE } },
    [13] = { .m0_equipMask = OTHER_MASK, .m6_slotType = { MATCHING_TYPE } },
    [14] = { .m0_equipMask = BILLY_MASK, .m6_slotType = { 5 } },
    [49] = { .m0_equipMask = BILLY_MASK, .m6_slotType = { MATCHING_TYPE } },
    [50] = { .m0_equipMask = BILLY_MASK, .m6_slotType = { MATCHING_TYPE } },
    [51] = { .m0_equipMask = BILLY_MASK, .m6_slotType = { MATCHING_TYPE } },
    [52] = { .m0_equipMask = BILLY_MASK, .m6_slotType = { MATCHING_TYPE } },
    [53] = { .m0_equipMask = BILLY_MASK, .m6_slotType = { MATCHING_TYPE } },
    [54] = { .m0_equipMask = BILLY_MASK, .m6_slotType = { MATCHING_TYPE } },
    [55] = { .m0_equipMask = BILLY_MASK, .m6_slotType = { MATCHING_TYPE } },
    [56] = { .m0_equipMask = BILLY_MASK, .m6_slotType = { MATCHING_TYPE } },
    [57] = { .m0_equipMask = BILLY_MASK, .m6_slotType = { MATCHING_TYPE } },
    [58] = { .m0_equipMask = OTHER_MASK, .m6_slotType = { MATCHING_TYPE } },
    [59] = { .m0_equipMask = BILLY_MASK, .m6_slotType = { OTHER_TYPE, MATCHING_TYPE } },
    [60] = { .m0_equipMask = BILLY_MASK | OTHER_MASK, .m6_slotType = { MATCHING_TYPE } },
    [EQUIPPED_ID] = { .m6_slotType = { MATCHING_TYPE } },
    [OTHER_EQUIPPED_ID] = { .m6_slotType = { OTHER_TYPE } },
};
static MenuAccessoryStats accessories[] = {
    [7] = { .mE_exclusiveGroup = 2 },
    [8] = { .mE_exclusiveGroup = 1 },
    [9] = { .m0_equipMask = OTHER_MASK, .mE_exclusiveGroup = 1 },
    [10] = { .m0_equipMask = OTHER_MASK, .mE_exclusiveGroup = 2 },
    [11] = { .m0_equipMask = OTHER_MASK, .mE_exclusiveGroup = 0 },
    [12] = { .m0_equipMask = OTHER_MASK, .mE_exclusiveGroup = 4 },
};
static MenuContext_330 itemData = { .m0_weaponStats = weapons, .m4_accessoryData = accessories };
static MenuContext_33C drawFlags = { .m30_partyMemberId = { 0, BILLY, 0 } };
static MenuContext_360 equipment = { .m29C_backup6A = { OTHER_EQUIPPED_ID, EQUIPPED_ID } };
static MenuContext_434 equipMenu;
static MenuContext menuContext = {
    .m330_itemData = &itemData,
    .m33C_drawFlags = &drawFlags,
    .m360_equipment = &equipment,
    .m434_equipMenu = &equipMenu,
};

GameState gameState;
MenuContext* gMenuContext = &menuContext;
u8 equipCandidateIds[CANDIDATE_CAPACITY];
u8 equipCandidateCounts[CANDIDATE_CAPACITY];
u16 menu2Bitmask[16] = { [BILLY] = BILLY_MASK, [OTHER_CHARACTER] = OTHER_MASK };
u32 menu2Bitmask32[32];

s32 buildEquipCandidateList(u8 slot, s32 page, s32 kind, u8 isSlot, u8 isGear);
void backupEquipment(u8 slot, u8 isGear);
void setEquipmentSlotItem(u8 slot, s32 kind, s32 page, s32 index, u8 isSlot, u8 isGear);
u8 swapEquippedItem(u8 slot, u8 kind, u8 isSlot, u8 isGear);
void unequipWeaponToInventory(u8 slot, u8 isGear);

/* The builder draws the page after filtering. Supply headless presentation stubs. */
static u16 textImage[0x3F6 / sizeof(u16)];
static u8 emptyName[1];
static int previewEntries = -1;
static int invalidLookup;
void* pcAllocTextImage(s32 size) { return textImage; }
s32 freeHeap(void* ptr) { return 0; }
u8* getWeaponName(s32 idx) {
    if (previewEntries >= 0 && (idx < 20 || idx >= 20 + previewEntries)) invalidLookup = 1;
    return emptyName;
}
u8* getAccessoryName(s32 idx) { return emptyName; }
u8* getGearWeaponName(s32 idx) { return emptyName; }
u8* getGearAccessoryName(s32 idx) { return emptyName; }
void decodeCharacterCodes(u16* codes, u8* out, u32 count) { out[0] = 0; }
static int descriptionWidth;
s32 renderString(u8* text, u16* image, s16 width, s32 odd) { return text == emptyName ? descriptionWidth : 8; }
void LoadImage(RECT* rect, void* data) {}
s32 DrawSync(s32 mode) { return 0; }
void __wrap_initMenuContext_1DE0(MenuContext_4E0* label, s32 index, s32 startY, u8 mode) {}

static struct NameLabelRecord {
    int calls;
    MenuContext_4E0* label;
    u8 slot, isGear, pos;
} nameLabel;

void setupCharacterNameLabel(MenuContext_4E0* label, u8 slot, u8 isGear, u8 pos) {
    nameLabel.calls++;
    nameLabel.label = label;
    nameLabel.slot = slot;
    nameLabel.isGear = isGear;
    nameLabel.pos = pos;
}

static int checks;
#include "test/check.h"

static int checkNameLabel(void) {
    CHECK(nameLabel.calls == 1);
    CHECK(nameLabel.label == &equipMenu.m800_characterName);
    CHECK(nameLabel.slot == PARTY_SLOT);
    CHECK(nameLabel.isGear == 0);
    CHECK(nameLabel.pos == 0);
    return 0;
}

enum { NO_INPUT = 0xFF, DOWN = 1, UP = 3, ENTER = 4, CANCEL = 5, R1 = 9, L1 = 10 };

struct EquipPreview {
    s32 row, page;
    u16 attack;
    u8 weapon, pointerVisible, slotCursorEnabled;
    int idsUnchanged, countsUnchanged;
};
static const u8* previewButtons;
static struct EquipPreview* previewFrames;
static size_t previewFrame, previewLength;
static s32 pointerRow, pointerPage;
static u8 previewInventoryIds[sizeof(gameState.m1D9C_inventory1Ids)];
static u8 previewInventoryCounts[sizeof(gameState.m1D38_inventory1Counts)];
static MenuContext_428 previewCursors;
static MenuContext_35C previewStats;

/* What one frame of a Square script finds: all of the game's state, and what the page shows. */
struct SquareFrame {
    GameState game;
    s32 cursorY, row, page;
    int sounds, sound;
    u16 attack;
    u8 backup, pointerVisible, slotCursorEnabled;
    int hintQuads, hintPicture; /* the hint for Square: its button and lines, 0 when it is not drawn */
};
static struct SquareFrame* squareFrames;
static int squareButton = 7, soundCount, lastSound;
static u16 drawnAttack;

int pcPadMenuSquare(void) { return squareButton; }
/* Square is the menu's button 6 with Japanese controls, 7 with US ones; the other release's controls swap the pairs. */
#if VERSION_JP
enum { OWN_SQUARE = 6 };
#else
enum { OWN_SQUARE = 7 };
#endif
int pcPadPromptSlot(int slot) { return squareButton == OWN_SQUARE ? slot : slot ^ 1; }
static int hintQuads, hintPicture, flipSquareAt = -1;
s32 setupStringInPolyFT4(struct Font* font, s32 glyph, void* polys, s32 oddOrEven, s16 x, s16 y, u16 scale) {
    if (polys) ((POLY_FT4*)polys)[oddOrEven].u0 = (u8)glyph;
    return 1;
}
void transformAndAddPrim(s32 count, SVECTOR* verts, POLY_FT4* polys, s32 oddOrEven) {
    if (hintQuads == 0 && polys) hintPicture = polys[oddOrEven].u0;
    hintQuads += count;
}
void __wrap_playMenuSoundEffect(u8 sfx) {
    soundCount++;
    lastSound = sfx;
}

static void recordSquareFrame(struct SquareFrame* frame) {
    frame->game = gameState;
    frame->cursorY = previewCursors.m0_polys[0][previewCursors.m148_oddOrEven[0]].y0;
    frame->row = pointerRow;
    frame->page = pointerPage;
    frame->sounds = soundCount;
    frame->sound = lastSound;
    frame->attack = drawnAttack;
    frame->backup = equipment.m29C_backup6A[0];
    frame->pointerVisible = drawFlags.m50_draw444[0];
    frame->slotCursorEnabled = previewCursors.m140_enabled[0];
    hintQuads = 0;
    pcComfortHintDraw(PC_COMFORT_ITEM);
    if (hintQuads) abort();
    pcComfortHintDraw(PC_COMFORT_EQUIP);
    frame->hintQuads = hintQuads;
    frame->hintPicture = hintQuads ? hintPicture : 0;
}

void __wrap_menuDraw(void) {
    if (previewFrame >= previewLength) {
        fprintf(stderr, "Equip menu continued past the last scripted input\n");
        abort();
    }
    if (squareFrames) {
        if (previewFrame == flipSquareAt) squareButton = squareButton == 7 ? 6 : 7;
        menuContext.m308_oddOrEven = previewFrame & 1;
        recordSquareFrame(&squareFrames[previewFrame]);
        menuContext.m325_menuButton = previewButtons[previewFrame++];
        return;
    }
    previewFrames[previewFrame] = (struct EquipPreview){
        .row = pointerRow,
        .page = pointerPage,
        .weapon = gameState.m26C_party[OTHER_CHARACTER].m6A_weaponModifier[0],
        .attack = itemData.mB8_computedStats[0],
        .pointerVisible = drawFlags.m50_draw444[0],
        .slotCursorEnabled = previewCursors.m140_enabled[0],
        .idsUnchanged = memcmp(gameState.m1D9C_inventory1Ids, previewInventoryIds, sizeof(previewInventoryIds)) == 0,
        .countsUnchanged = memcmp(gameState.m1D38_inventory1Counts, previewInventoryCounts, sizeof(previewInventoryCounts)) == 0,
    };
    menuContext.m325_menuButton = previewButtons[previewFrame++];
}

/* Equip init, labels and descriptions live with the loop. Stub their external
 * presentation dependencies and give init a real work area to clear. */
u8 equipMenuLabelConfig[6];
s32 equipMenuCursorY[8];
s32 saveGameMainMenuConfig5[6];
s32 pcHeapRequest(s32 nativeSize, s32 retailSize) { return nativeSize; }
s32 pcHeapRequestType(const char* name, s32 size) { return size; }
s32 pcHeapRequestBytes(s32 size) { return size; }
void setupMenuPolyFT4(POLY_FT4* poly, u16 x, u16 y, u8 u, u8 v, u16 w, u16 h) {}
void setMenuPolyShadeMode(POLY_FT4* poly, u8 mode) {}
void* allocateHeap(s32 size, s32 flags) {
    if (size != sizeof(equipMenu)) {
        abort();
    }
    return &equipMenu;
}
void j_setupMenuContext4E0(u8 count, MenuContext_4E0* p, void* config, u8* flags) {}
void __wrap_loadSharedMenuData2(u8 mode) {}
void setupDraw428(u8 mode) {}
void disableDraw428(void) {}
void allocMenuPointerGlyph(u8 slot) {}
void freeMenuPointerGlyph(u8 slot) {}
void initStatusMenuSub1(u8 which, u8 mode) {}
void updateMenuSelection2(s32 count, MenuContext_4E0* labels, void* config, s32* xOffsets,
                          u8* flags, u8 sel, u8 base, u8 mode) {}
void processLoadSaveMenuSub7Sub0(u8 index) {}
void processLoadSaveMenuSub1(void) {}
void processLoadSaveMenuSub2(u8 show, u8 hideGold) {}
void iniMenuContext364And380(u8 index, u16 x, u16 y, u16 width, u16 height, u8 animate,
                            u8 transformDisabled, s32 arg7, u8 arg8) {}
void setupStatusScreenEquipNames(u8 slot, u8 mode, u8 compare, u8 isGear) {}
void setupStatusMenuForCharacter3Sub2(u8 slot, u8 alt, u8 compare, u8 hidden) {
    drawnAttack = itemData.mB8_computedStats[0];
}
void setupScrollBarThumb(s32 x, s32 y, s32 h) {}
u8* getDialogParamPointer(u8* buf, s32 idx) {
    /* Three lines per weapon. The equipped weapon (13) also has a description. */
    s32 id = idx / 3;
    if (id != 13 && (id < 20 || id >= 20 + previewEntries)) invalidLookup = 1;
    return emptyName;
}
void updateMenuPointerGlyph(s32 row, s32 page, u8 mode, u8 slot) {
    pointerRow = row;
    pointerPage = page;
}

/* Only the R1 script of Square has a next member. */
enum { NEXT_SLOT = 2 };
static int nextMember, nextMode;
s32 findNextPartySlot(s32 slot, u8 direction, u8 mode) {
    if (!nextMember || direction != 0 || mode != nextMode) abort();
    return slot == PARTY_SLOT ? NEXT_SLOT : PARTY_SLOT;
}
u8 gearPilotIds[20];
/* Link dependencies of the gear branch that no script enters. */
s32 pcPwGearArmour(MenuGearAccessory* acc, s32 ether) { abort(); }
void pcPwDeathblowerPart(GameStateGear* gear, u16* abilities, MenuGearAccessory* acc) { abort(); }

int pcPerfectWorks(int feature) { return 0; }
s32 pcResumeMenu(void) { return 0; }
s32 pcMenuChildNow(void) { return PC_SAFE_SUB_EQUIP; }
s32 pcMenuSafeId(s32 sub) { return sub; }
void pcMenuKeep(s32 sub, s32 count, ...) {}
void pcMenuTake(s32 sub, s32 count, ...) { abort(); }
void pcResumeDone(void) { abort(); }
void pcSafePoint(s32 where) {}

static int online;
int netplayActive(void) { return online; }

static int runWeaponPreview(int entries, const u8* buttons, size_t length, struct EquipPreview* frames) {
    GameStateCharacter* character = &gameState.m26C_party[OTHER_CHARACTER];

    previewEntries = entries;
    invalidLookup = 0;
    previewButtons = buttons;
    previewFrames = frames;
    previewLength = length;
    previewFrame = 0;
    pointerRow = pointerPage = 0;
    *character = (GameStateCharacter){ .m58_attack = 20, .m6A_weaponModifier = { 13 } };
    weapons[13].mC_power = 3;
    memset(gameState.m1D9C_inventory1Ids, 0, sizeof(gameState.m1D9C_inventory1Ids));
    memset(gameState.m1D38_inventory1Counts, 0, sizeof(gameState.m1D38_inventory1Counts));
    for (u8 i = 0; i < entries; i++) {
        weapons[20 + i] = (MenuWeaponStats){
            .m0_equipMask = OTHER_MASK, .m6_slotType = { MATCHING_TYPE }, .mC_power = 4 + i,
        };
        gameState.m1D9C_inventory1Ids[i] = 20 + i;
        gameState.m1D38_inventory1Counts[i] = 1;
    }
    memcpy(previewInventoryIds, gameState.m1D9C_inventory1Ids, sizeof(previewInventoryIds));
    memcpy(previewInventoryCounts, gameState.m1D38_inventory1Counts, sizeof(previewInventoryCounts));
    drawFlags = (MenuContext_33C){ .m30_partyMemberId = { [PARTY_SLOT] = OTHER_CHARACTER } };
    menuContext.m428_cardCursors = &previewCursors;
    menuContext.m35C_selectedStats = &previewStats;

    /* Draw runs before recomputation and input handling. Idle frames around
     * cancel capture the final preview and then the restored attack. */
    runEquipMenu(PARTY_SLOT, 0, 0);
    previewEntries = -1;
    previewButtons = NULL;
    previewFrames = NULL;
    CHECK(previewFrame == length);
    CHECK(!invalidLookup);
    for (size_t i = 0; i < previewFrame; i++) {
        CHECK(frames[i].idsUnchanged);
        CHECK(frames[i].countsUnchanged);
    }
    CHECK(character->m6A_weaponModifier[0] == 13);
    CHECK(itemData.mB8_computedStats[0] == 23);
    CHECK(memcmp(gameState.m1D9C_inventory1Ids, previewInventoryIds, sizeof(previewInventoryIds)) == 0);
    CHECK(memcmp(gameState.m1D38_inventory1Counts, previewInventoryCounts, sizeof(previewInventoryCounts)) == 0);
    return 0;
}

static int checkWeaponPreviewScroll(void) {
    static const u8 buttons[] = {
        NO_INPUT, ENTER, DOWN, DOWN, DOWN, DOWN, DOWN, DOWN, DOWN, DOWN,
        UP, NO_INPUT, CANCEL, NO_INPUT, CANCEL,
    };
    static const struct {
        size_t frame;
        u8 row, page, weapon, attack, listOpen;
    } expected[] = {
        { 1,  0, 0, 13, 23, 0 }, /* baseline */
        { 3,  0, 0, 20, 24, 1 }, /* Enter */
        { 4,  1, 0, 21, 25, 1 },
        { 5,  2, 0, 22, 26, 1 },
        { 6,  3, 0, 23, 27, 1 },
        { 7,  4, 0, 24, 28, 1 },
        { 8,  5, 0, 25, 29, 1 },
        { 9,  6, 0, 26, 30, 1 },
        { 10, 7, 0, 27, 31, 1 }, /* seventh Down */
        { 11, 7, 1, 28, 32, 1 }, /* eighth Down */
        { 12, 6, 1, 27, 31, 1 }, /* Up */
        { 14, 0, 0, 13, 23, 0 }, /* list cancel */
    };
    struct EquipPreview frames[sizeof(buttons)];
    CHECK(runWeaponPreview(9, buttons, sizeof(buttons), frames) == 0);
    for (size_t i = 0; i < sizeof(expected) / sizeof(expected[0]); i++) {
        const struct EquipPreview* frame = &frames[expected[i].frame];
        CHECK(frame->weapon == expected[i].weapon);
        CHECK(frame->attack == expected[i].attack);
        CHECK(frame->pointerVisible == expected[i].listOpen);
        CHECK(frame->slotCursorEnabled == !expected[i].listOpen);
        if (expected[i].listOpen) {
            CHECK(frame->row == expected[i].row);
            CHECK(frame->page == expected[i].page);
        }
    }
    return 0;
}

static int checkWeaponPages(int entries, int moves) {
    const u8 buttons[] = {
        NO_INPUT, ENTER, entries ? DOWN : NO_INPUT, R1, R1, R1, L1, L1, L1,
        NO_INPUT, CANCEL, NO_INPUT, CANCEL,
    };
    static const u8 pages[] = { 0, 8, 12, 12, 4, 0, 0 };
    struct EquipPreview frames[sizeof(buttons)];
    CHECK(runWeaponPreview(entries, buttons, sizeof(buttons), frames) == 0);
    /* Frame 4 shows the starting row, then one frame per shoulder press. */
    for (size_t i = 0; i < sizeof(pages); i++) {
        const struct EquipPreview* frame = &frames[4 + i];
        int page = moves ? pages[i] : 0;
        int row = entries ? 1 : 0;
        CHECK(frame->pointerVisible && !frame->slotCursorEnabled);
        CHECK(frame->page == page);
        CHECK(frame->row == row);
        CHECK(frame->weapon == (entries ? 20 + page + row : 0));
        CHECK(frame->attack == (entries ? 24 + page + row : 20));
    }
    return 0;
}

static int checkEquipPages(void) {
    CHECK(!pcGameplayEquipPagesSetting() && !pcGameplayEquipPages());
    CHECK(pcListPage(4, 12, R1) == 4 && pcListPage(4, 12, L1) == 4);
    CHECK(checkWeaponPages(20, 0) == 0);
    pcGameplaySetEquipPages(1);
    CHECK(pcGameplayEquipPagesSetting() && pcGameplayEquipPages());
    CHECK(pcListPage(4, 12, DOWN) == 4);
    CHECK(checkWeaponPages(20, 1) == 0);
    CHECK(checkWeaponPages(5, 0) == 0);
    CHECK(checkWeaponPages(0, 0) == 0);
    online = 1;
    CHECK(pcGameplayEquipPagesSetting() && !pcGameplayEquipPages());
    CHECK(pcListPage(4, 12, R1) == 4 && pcListPage(4, 12, L1) == 4);
    CHECK(checkWeaponPages(20, 0) == 0);
    online = 0;
    CHECK(pcGameplayEquipPages());
    pcGameplaySetEquipPages(0);
    CHECK(!pcGameplayEquipPagesSetting() && !pcGameplayEquipPages());
    return 0;
}

static int checkMenuComfort(void) {
    CHECK(!pcGameplayMenuComfort());
    pcGameplaySetMenuComfort(1);
    CHECK(pcGameplayMenuComfort() == 1 && settingsBool("menu_comfort", 0));
    pcGameplaySetMenuComfort(0);
    CHECK(!pcGameplayMenuComfort() && !settingsBool("menu_comfort", 1));
    pcGameplaySetMenuComfort(7);
    CHECK(pcGameplayMenuComfort() == 1);
    settingsSet("menu_comfort", "7"); /* no yes or no: the default */
    CHECK(!pcGameplayMenuComfort());
    settingsUnset("menu_comfort");
    CHECK(!pcGameplayMenuComfort());
    return 0;
}

/* Square with Comfort buttons on. The same made-up weapons serve the member's page and the Gear's. */
enum {
    NEXT_CHARACTER = 2, SQUARE_GEAR = 8, NEXT_GEAR = 9, SQUARE_ATTACK = 20, NEXT_ATTACK = 40,
    WEAPON_ROWS = sizeof(gameState.m1D9C_inventory1Ids), CASE_ROWS = 4, SQUARE_FRAMES = 16,
    SOUND_TAKEN = 2, SOUND_NOTHING = 4,
};
static const struct {
    u8 id, power, slotType, someoneElses;
} squareTable[] = {
    { 0, 250, 0, 0 }, /* an empty row or hand must never count with this power */
    { 7, 0, 4, 0 }, { 8, 3, 0, 0 }, { 9, 5, 0, 0 }, { 10, 5, 0, 0 }, { 11, 9, 4, 0 }, { 12, 14, 0, 0 },
    { 13, 14, 0, 0 }, { 14, 5, 0, 0 }, { 20, 200, 0, 1 }, { 21, 201, 5, 0 }, { 49, 30, 0, 0 }, { 50, 202, 0, 0 },
};
static MenuWeaponStats squareWeapons[256];
static MenuGearWeapon squareGearWeapons[256];
static MenuAccessoryStats squareAccessories[4];
static MenuGearAccessory squareGearAccessories[4];
static struct SquareFrame squareRuns[2][SQUARE_FRAMES];

struct WeaponRow { u8 id, count; };
struct SquareCase {
    const char* name;
    u8 inUse, want; /* the same number: nothing stronger */
    struct WeaponRow before[CASE_ROWS], after[CASE_ROWS];
};
static const struct SquareCase squareCases[] = {
    { "the strongest, the old one's row still there", 10, 12,
      { { 11, 2 }, { 10, 3 }, { 12, 2 }, { 8, 1 } }, { { 11, 2 }, { 10, 4 }, { 12, 1 }, { 8, 1 } } },
    { "a full stack of the old one", 10, 10, { { 10, 99 }, { 12, 2 } }, { { 10, 99 }, { 12, 2 } } },
    { "ninety-eight spares of the old one", 10, 12, { { 10, 98 }, { 12, 2 } }, { { 10, 99 }, { 12, 1 } } },
    { "the old one's row gone", 10, 12, { { 11, 1 }, { 12, 2 } }, { { 11, 1 }, { 12, 1 }, { 10, 1 } } },
    { "the last of its kind", 10, 12, { { 10, 1 }, { 12, 1 }, { 11, 1 } }, { { 10, 2 }, { 0, 0 }, { 11, 1 } } },
    { "the last of its kind, the old one's row gone", 10, 12,
      { { 11, 1 }, { 12, 1 } }, { { 11, 1 }, { 0, 0 }, { 10, 1 } } },
    { "no weapon in use", 0, 11, { { 8, 1 }, { 11, 2 } }, { { 8, 1 }, { 11, 1 } } },
    { "no weapon in use, one without power", 0, 0, { { 7, 1 } }, { { 7, 1 } } },
    { "another member's", 10, 11, { { 20, 1 }, { 11, 1 } }, { { 20, 1 }, { 0, 0 }, { 10, 1 } } },
    { "slot type 5", 10, 11, { { 21, 1 }, { 11, 1 } }, { { 21, 1 }, { 0, 0 }, { 10, 1 } } },
    { "number 50", 10, 11, { { 50, 1 }, { 11, 1 } }, { { 50, 1 }, { 0, 0 }, { 10, 1 } } },
    { "number 49", 10, 49, { { 49, 1 }, { 11, 1 } }, { { 0, 0 }, { 11, 1 }, { 10, 1 } } },
    { "only ones the member may not carry", 10, 10,
      { { 20, 1 }, { 21, 1 }, { 50, 1 } }, { { 20, 1 }, { 21, 1 }, { 50, 1 } } },
    { "a row with count 0", 10, 10, { { 12, 0 }, { 8, 1 } }, { { 12, 0 }, { 8, 1 } } },
    { "nothing owned", 10, 10, { { 0, 0 } }, { { 0, 0 } } },
    { "a tie, the lower number first", 10, 12, { { 12, 1 }, { 13, 1 } }, { { 0, 0 }, { 13, 1 }, { 10, 1 } } },
    { "a tie, the lower number last", 10, 12, { { 13, 1 }, { 12, 1 } }, { { 13, 1 }, { 0, 0 }, { 10, 1 } } },
    { "equal power, a lower and a higher number", 10, 10, { { 9, 1 }, { 14, 1 } }, { { 9, 1 }, { 14, 1 } } },
    { "weaker ones and its own kind", 10, 10, { { 8, 3 }, { 10, 2 } }, { { 8, 3 }, { 10, 2 } } },
};

static void setupSquareWeapons(void) {
    for (size_t i = 0; i < sizeof(squareTable) / sizeof(squareTable[0]); i++) {
        u8 id = squareTable[i].id;
        squareWeapons[id] = (MenuWeaponStats){
            .m0_equipMask = squareTable[i].someoneElses ? 1 : BILLY_MASK | OTHER_MASK | 1 << NEXT_CHARACTER,
            .m6_slotType = { squareTable[i].slotType },
            .mC_power = squareTable[i].power,
        };
        squareGearWeapons[id] = (MenuGearWeapon){
            .m4_gearMask = squareTable[i].someoneElses ? 1 : 1 << SQUARE_GEAR | 1 << NEXT_GEAR,
            .mF_slotType = squareTable[i].slotType,
            .mE_power = squareTable[i].power,
        };
    }
    itemData.m0_weaponStats = squareWeapons;
    itemData.m18_gearWeapons = squareGearWeapons;
    itemData.m4_accessoryData = squareAccessories;
    itemData.m14_gearAccessories = squareGearAccessories;
    menu2Bitmask[0] = 1;
    menu2Bitmask[NEXT_CHARACTER] = 1 << NEXT_CHARACTER;
    for (int i = 0; i < 32; i++) {
        menu2Bitmask32[i] = 1u << i;
    }
    for (int i = 0; i < 8; i++) {
        equipMenuCursorY[i] = 11 + i * 16;
    }
}

/* Both pages start with the same weapons, so a mix-up of the two lists shows. */
static void startSquareGame(u8 member, u8 inUse, const struct WeaponRow* rows) {
    memset(&gameState, 0, sizeof(gameState));
    gameState.m26C_party[member] = (GameStateCharacter){
        .m58_attack = SQUARE_ATTACK, .m6A_weaponModifier = { inUse }, .m74_accessorySlots = { 1, 2, 3 },
        .mA0_gearNum = SQUARE_GEAR,
    };
    gameState.m978_gears[SQUARE_GEAR] = (GameStateGear){
        .mC_weapon = { inUse }, .m9_accessorySlots = { 1, 2, 3 },
        .m3C_engineOutput = SQUARE_ATTACK, .m74_baseAttackMultiplier = 1,
    };
    gameState.m26C_party[NEXT_CHARACTER] = (GameStateCharacter){
        .m58_attack = NEXT_ATTACK, .m6A_weaponModifier = { 8 }, .mA0_gearNum = NEXT_GEAR,
    };
    gameState.m978_gears[NEXT_GEAR] = (GameStateGear){
        .mC_weapon = { 8 }, .m3C_engineOutput = NEXT_ATTACK, .m74_baseAttackMultiplier = 1,
    };
    for (int i = 0; i < CASE_ROWS; i++) {
        gameState.m1D9C_inventory1Ids[i] = gameState.m2120_inventory3Ids[i] = rows[i].id;
        gameState.m1D38_inventory1Counts[i] = gameState.m20BC_inventory3Counts[i] = rows[i].count;
    }
    drawFlags = (MenuContext_33C){ .m30_partyMemberId = { 0, member, NEXT_CHARACTER } };
}

static int runSquare(struct SquareFrame* frames, u8 isGear, int on, const u8* buttons, size_t length) {
    CHECK(length <= SQUARE_FRAMES);
    previewCursors = (MenuContext_428){ 0 };
    equipment = (MenuContext_360){ 0 };
    menuContext.m428_cardCursors = &previewCursors;
    menuContext.m35C_selectedStats = &previewStats;
    previewButtons = buttons;
    previewLength = length;
    previewFrame = 0;
    pointerRow = pointerPage = 0;
    soundCount = lastSound = 0;
    drawnAttack = 0;
    pcGameplaySetMenuComfort(on);
    squareFrames = frames;
    runEquipMenu(PARTY_SLOT, 0, isGear);
    squareFrames = NULL;
    previewButtons = NULL;
    pcGameplaySetMenuComfort(0);
    CHECK(previewFrame == length);
    return 0;
}

static u8 weaponInUse(const GameState* game, u8 member, u8 isGear) {
    const GameStateCharacter* character = &game->m26C_party[member];
    return isGear ? game->m978_gears[character->mA0_gearNum].mC_weapon[0] : character->m6A_weaponModifier[0];
}

static int hasRows(const GameState* game, u8 isGear, const struct WeaponRow* rows) {
    const u8* ids = isGear ? game->m2120_inventory3Ids : game->m1D9C_inventory1Ids;
    const u8* counts = isGear ? game->m20BC_inventory3Counts : game->m1D38_inventory1Counts;
    for (int i = 0; i < WEAPON_ROWS; i++) {
        if (ids[i] != (i < CASE_ROWS ? rows[i].id : 0) || counts[i] != (i < CASE_ROWS ? rows[i].count : 0)) return 0;
    }
    return 1;
}

static int hasAccessories(const GameState* game, u8 member) {
    static const u8 worn[3] = { 1, 2, 3 };
    return memcmp(game->m26C_party[member].m74_accessorySlots, worn, sizeof(worn)) == 0 &&
           memcmp(game->m978_gears[SQUARE_GEAR].m9_accessorySlots, worn, sizeof(worn)) == 0;
}

static int checkSameFrames(const struct SquareFrame* a, const struct SquareFrame* b, size_t length) {
    for (size_t i = 0; i < length; i++) {
        CHECK(memcmp(&a[i].game, &b[i].game, sizeof(a[i].game)) == 0);
        CHECK(a[i].cursorY == b[i].cursorY && a[i].row == b[i].row && a[i].page == b[i].page);
        CHECK(a[i].sounds == b[i].sounds && a[i].attack == b[i].attack && a[i].backup == b[i].backup);
        CHECK(a[i].pointerVisible == b[i].pointerVisible && a[i].slotCursorEnabled == b[i].slotCursorEnabled);
    }
    return 0;
}

/* Square, then Square again: the second press never finds a stronger one. */
static int checkSquareCase(const struct SquareCase* test, u8 member, u8 isGear) {
    const u8 square = squareButton, other = square == 7 ? 6 : 7;
    const u8 idle[] = { NO_INPUT, NO_INPUT, NO_INPUT, NO_INPUT, NO_INPUT, CANCEL };
    const u8 pressed[] = { NO_INPUT, square, NO_INPUT, square, NO_INPUT, CANCEL };
    const u8 otherPressed[] = { NO_INPUT, other, NO_INPUT, other, NO_INPUT, CANCEL };
    enum { LENGTH = sizeof(idle) };
    struct SquareFrame *still = squareRuns[0], *frames = squareRuns[1];
    int taken = test->want != test->inUse;

    startSquareGame(member, test->inUse, test->before);
    CHECK(runSquare(still, isGear, 1, idle, LENGTH) == 0);
    CHECK(still[LENGTH - 1].sounds == 0 && hasRows(&still[LENGTH - 1].game, isGear, test->before));
    startSquareGame(member, test->inUse, test->before);
    CHECK(runSquare(frames, isGear, 0, pressed, LENGTH) == 0);
    CHECK(checkSameFrames(frames, still, LENGTH) == 0);
    startSquareGame(member, test->inUse, test->before);
    CHECK(runSquare(frames, isGear, 1, otherPressed, LENGTH) == 0);
    CHECK(checkSameFrames(frames, still, LENGTH) == 0);

    startSquareGame(member, test->inUse, test->before);
    CHECK(runSquare(frames, isGear, 1, pressed, LENGTH) == 0);
    for (int i = 0; i < LENGTH; i++) {
        const GameState* game = &frames[i].game;
        int after = i >= 2; /* the press of frame 1 shows from frame 2, its numbers from frame 3 */
        u8 weapon = after ? test->want : test->inUse;
        CHECK(weaponInUse(game, member, isGear) == weapon);
        CHECK(hasRows(game, isGear, after ? test->after : test->before));
        CHECK(weaponInUse(game, member, !isGear) == test->inUse && hasRows(game, !isGear, test->before));
        CHECK(hasAccessories(game, member));
        CHECK(frames[i].sounds == i / 2);
        if (after) {
            CHECK(frames[i].sound == (i < 4 && taken ? SOUND_TAKEN : SOUND_NOTHING));
            CHECK(frames[i].backup == test->want);
        }
        if (!taken) {
            CHECK(memcmp(game, &still[i].game, sizeof(*game)) == 0);
            CHECK(frames[i].attack == still[i].attack);
        }
    }
    if (test->inUse) {
        CHECK(frames[1].attack == SQUARE_ATTACK + squareWeapons[test->inUse].mC_power);
    }
    if (test->want) {
        CHECK(frames[3].attack == SQUARE_ATTACK + squareWeapons[test->want].mC_power);
        CHECK(frames[LENGTH - 1].attack == frames[3].attack);
    }
    CHECK(memcmp(&gameState, &frames[LENGTH - 1].game, sizeof(gameState)) == 0);
    return 0;
}

/* From each row the weapon changes and the row stays marked. A list opened there and
 * cancelled goes back to the new weapon. */
static int checkSquareRows(u8 isGear) {
    static const struct WeaponRow before[CASE_ROWS] = { { 11, 1 }, { 12, 2 } };
    static const struct WeaponRow after[CASE_ROWS] = { { 11, 1 }, { 12, 1 }, { 10, 1 } };
    for (int row = 0; row < 4; row++) {
        u8 buttons[SQUARE_FRAMES];
        size_t length = 0, press;
        struct SquareFrame* frames = squareRuns[0];
        buttons[length++] = NO_INPUT;
        for (int i = 0; i < row; i++) {
            buttons[length++] = DOWN;
        }
        press = length;
        buttons[length++] = squareButton;
        buttons[length++] = NO_INPUT;
        buttons[length++] = ENTER;
        buttons[length++] = NO_INPUT;
        buttons[length++] = CANCEL;
        buttons[length++] = NO_INPUT;
        buttons[length++] = CANCEL;
        startSquareGame(OTHER_CHARACTER, 10, before);
        CHECK(runSquare(frames, isGear, 1, buttons, length) == 0);
        CHECK(weaponInUse(&frames[press].game, OTHER_CHARACTER, isGear) == 10);
        for (size_t i = press + 1; i <= press + 2; i++) {
            CHECK(weaponInUse(&frames[i].game, OTHER_CHARACTER, isGear) == 12);
            CHECK(hasRows(&frames[i].game, isGear, after) && hasAccessories(&frames[i].game, OTHER_CHARACTER));
            CHECK(frames[i].cursorY == equipMenuCursorY[row] && frames[i].slotCursorEnabled);
            CHECK(!frames[i].pointerVisible && frames[i].sounds == 1 && frames[i].sound == SOUND_TAKEN);
        }
        CHECK(frames[press + 2].attack == SQUARE_ATTACK + 14);
        CHECK(frames[press + 4].pointerVisible && !frames[press + 4].slotCursorEnabled);
        CHECK(weaponInUse(&gameState, OTHER_CHARACTER, isGear) == 12);
        CHECK(hasRows(&gameState, isGear, after) && hasAccessories(&gameState, OTHER_CHARACTER));
        CHECK(frames[length - 1].attack == SQUARE_ATTACK + 14);
        CHECK(frames[length - 1].cursorY == equipMenuCursorY[row] && frames[length - 1].sounds == 1);
    }
    return 0;
}

static int checkSquareInList(u8 isGear) {
    static const struct WeaponRow rows[CASE_ROWS] = { { 11, 2 }, { 8, 1 }, { 12, 1 } };
    const u8 square = squareButton;
    const u8 idle[] = { NO_INPUT, ENTER, DOWN, NO_INPUT, NO_INPUT, UP, CANCEL, NO_INPUT, CANCEL };
    const u8 pressed[] = { NO_INPUT, ENTER, DOWN, square, square, UP, CANCEL, NO_INPUT, CANCEL };
    startSquareGame(OTHER_CHARACTER, 10, rows);
    CHECK(runSquare(squareRuns[0], isGear, 1, idle, sizeof(idle)) == 0);
    startSquareGame(OTHER_CHARACTER, 10, rows);
    CHECK(runSquare(squareRuns[1], isGear, 1, pressed, sizeof(pressed)) == 0);
    CHECK(checkSameFrames(squareRuns[1], squareRuns[0], sizeof(idle)) == 0);
    /* The list was open: its second row shows as the weapon tried on. */
    CHECK(squareRuns[1][4].pointerVisible && weaponInUse(&squareRuns[1][4].game, OTHER_CHARACTER, isGear) == 8);
    CHECK(weaponInUse(&gameState, OTHER_CHARACTER, isGear) == 10 && hasRows(&gameState, isGear, rows));
    return 0;
}

/* The next member gets the strongest of what the first one left. */
static int checkSquareNextMember(u8 isGear) {
    static const struct WeaponRow before[CASE_ROWS] = { { 12, 1 }, { 11, 1 } };
    static const struct WeaponRow between[CASE_ROWS] = { { 0, 0 }, { 11, 1 }, { 10, 1 } };
    static const struct WeaponRow after[CASE_ROWS] = { { 8, 1 }, { 0, 0 }, { 10, 1 } };
    const u8 square = squareButton;
    const u8 buttons[] = { NO_INPUT, square, NO_INPUT, R1, NO_INPUT, square, NO_INPUT, CANCEL };
    const struct SquareFrame* frames = squareRuns[0];
    startSquareGame(OTHER_CHARACTER, 10, before);
    nextMember = 1;
    nextMode = isGear;
    CHECK(runSquare(squareRuns[0], isGear, 1, buttons, sizeof(buttons)) == 0);
    nextMember = 0;
    CHECK(weaponInUse(&frames[5].game, OTHER_CHARACTER, isGear) == 12);
    CHECK(weaponInUse(&frames[5].game, NEXT_CHARACTER, isGear) == 8);
    CHECK(hasRows(&frames[5].game, isGear, between) && frames[5].attack == NEXT_ATTACK + 3);
    CHECK(weaponInUse(&frames[7].game, OTHER_CHARACTER, isGear) == 12);
    CHECK(weaponInUse(&frames[7].game, NEXT_CHARACTER, isGear) == 11);
    CHECK(hasRows(&frames[7].game, isGear, after) && frames[7].attack == NEXT_ATTACK + 9);
    CHECK(frames[7].sounds == 2 && frames[7].sound == SOUND_TAKEN);
    return 0;
}

/* The page says what Square does: from the first frame on, not while a list is open, not in place of the
 * description of what is worn, not for the member with the guns, and not with Comfort buttons off. */
static int checkSquareHint(u8 isGear) {
    static const struct WeaponRow rows[CASE_ROWS] = { { 11, 2 }, { 12, 1 } };
#if VERSION_JP
    enum { TEXT_LINES = 1 };
#else
    enum { TEXT_LINES = 2 };
#endif
    const u8 buttons[] = { NO_INPUT, NO_INPUT, ENTER, NO_INPUT, CANCEL, NO_INPUT, squareButton, NO_INPUT, DOWN, NO_INPUT, CANCEL };
    enum { LENGTH = sizeof(buttons) };
    /* The menu font's square and triangle on the US discs, its triangle and square on the Japanese ones. */
    const int picture = squareButton == 7 ? 0xFB : 0xFA;
    struct SquareFrame* frames = squareRuns[0];

    startSquareGame(OTHER_CHARACTER, 10, rows);
    CHECK(runSquare(frames, isGear, 1, buttons, LENGTH) == 0);
    for (int i = 1; i < LENGTH; i++) {
        int list = i == 3 || i == 4, away = i == 4 || i == 5; /* the page follows the button a frame later */
        CHECK(frames[i].pointerVisible == list);
        CHECK(frames[i].hintQuads == (away ? 0 : 1 + TEXT_LINES));
        CHECK(frames[i].hintPicture == (away ? 0 : picture));
    }
    for (int off = 0; off < 3; off++) {
        startSquareGame(off == 0 ? BILLY : OTHER_CHARACTER, 10, rows);
        descriptionWidth = off == 1 ? 40 : 0;
        CHECK(runSquare(frames, isGear, off != 2, buttons, LENGTH) == 0);
        descriptionWidth = 0;
        for (int i = 0; i < LENGTH; i++) CHECK(frames[i].hintQuads == 0);
    }
    /* Changing the button scheme with the Equip page open updates the pictured button on both buffers. */
    {
        /* The pending Triangle was decoded before the layout changed. */
        const u8 stay[] = { NO_INPUT, NO_INPUT, squareButton == 7 ? 6 : 7, NO_INPUT, CANCEL };
        const int savedSquare = squareButton;
        const int otherPicture = picture == 0xFB ? 0xFA : 0xFB;
        startSquareGame(OTHER_CHARACTER, 10, rows);
        flipSquareAt = 2;
        CHECK(runSquare(frames, isGear, 1, stay, sizeof(stay)) == 0);
        flipSquareAt = -1;
        squareButton = savedSquare;
        CHECK(frames[3].sounds == 0 && weaponInUse(&frames[3].game, OTHER_CHARACTER, isGear) == 10);
        CHECK(frames[1].hintQuads == 1 + TEXT_LINES && frames[1].hintPicture == picture);
        CHECK(frames[2].hintQuads == 1 + TEXT_LINES && frames[2].hintPicture == otherPicture);
        CHECK(frames[3].hintQuads == 1 + TEXT_LINES && frames[3].hintPicture == otherPicture);
    }
    return 0;
}

/* The choice alone: rows in, number out. */
static int checkStrongest(void) {
    static const u8 ids[] = { 0, 5, 3, 4, 2 }, counts[] = { 9, 1, 1, 1, 0 }, powers[] = { 90, 7, 7, 6, 80 };
    static const u8 allowed[] = { 1, 1, 1, 1, 1 }, noneAllowed[5], onlyWeak[] = { 1, 0, 0, 1, 1 };
    CHECK(pcComfortStrongest(ids, counts, powers, allowed, 5, 9, 6) == 3);
    CHECK(pcComfortStrongest(ids, counts, powers, allowed, 2, 9, 6) == 5);
    CHECK(pcComfortStrongest(ids, counts, powers, allowed, 0, 9, 6) == 0);
    CHECK(pcComfortStrongest(ids, counts, powers, allowed, 5, 9, 7) == 0);
    CHECK(pcComfortStrongest(ids, counts, powers, allowed, 5, 0, 200) == 3);
    CHECK(pcComfortStrongest(ids, counts, powers, noneAllowed, 5, 0, 0) == 0);
    CHECK(pcComfortStrongest(ids, counts, powers, onlyWeak, 5, 9, 5) == 4);
    CHECK(pcComfortStrongest(ids, counts, powers, onlyWeak, 5, 9, 6) == 0);
    static const u8 countsFull[] = { 9, 1, 1, 99, 0 }, countsAlmost[] = { 9, 1, 1, 98, 0 };
    CHECK(pcComfortStrongest(ids, countsFull, powers, allowed, 5, 4, 6) == 0);
    CHECK(pcComfortStrongest(ids, countsAlmost, powers, allowed, 5, 4, 6) == 3);
    CHECK(pcComfortStrongest(ids, countsFull, powers, allowed, 5, 0, 200) == 3);
    return 0;
}

static int checkSquare(void) {
    static const struct SquareCase guns = {
        "the member with the guns", 10, 10, { { 11, 1 }, { 12, 2 } }, { { 11, 1 }, { 12, 2 } },
    };
    static const u8 squares[] = { 7, 6 };
    CHECK(checkStrongest() == 0);
    setupSquareWeapons();
    for (size_t i = 0; i < sizeof(squares); i++) {
        squareButton = squares[i];
        for (u8 isGear = 0; isGear < 2; isGear++) {
            for (size_t j = 0; j < sizeof(squareCases) / sizeof(squareCases[0]); j++) {
                if (checkSquareCase(&squareCases[j], OTHER_CHARACTER, isGear) != 0) {
                    fprintf(stderr, "Square %d, Gear %d: %s\n", squareButton, isGear, squareCases[j].name);
                    return 1;
                }
            }
            if (checkSquareCase(&guns, BILLY, isGear) != 0) {
                fprintf(stderr, "Square %d, Gear %d: %s\n", squareButton, isGear, guns.name);
                return 1;
            }
            CHECK(checkSquareRows(isGear) == 0);
            CHECK(checkSquareInList(isGear) == 0);
            CHECK(checkSquareNextMember(isGear) == 0);
            CHECK(checkSquareHint(isGear) == 0);
        }
    }
    return 0;
}

static void previewBillySubslotItem(u8 ammo) {
    static const u8 ids[sizeof(gameState.m1D9C_inventory1Ids)] = { 51, 50 };
    static const u8 counts[sizeof(gameState.m1D38_inventory1Counts)] = { 1, 2 };

    memcpy(gameState.m1D9C_inventory1Ids, ids, sizeof(ids));
    memcpy(gameState.m1D38_inventory1Counts, counts, sizeof(counts));
    drawFlags.m30_partyMemberId[PARTY_SLOT] = BILLY;
    gameState.m26C_party[BILLY].m6F_equipment[SUBSLOT] = 50;
    backupEquipment(PARTY_SLOT, 0);
    equipCandidateIds[0] = 51;
    setEquipmentSlotItem(PARTY_SLOT, SUBSLOT, 0, 0, 1, 0);
    gameStateAmmoByWeaponItem[51] = ammo;
}

int main(void) {
    static const u8 inventoryIds[] = { 60, 13, 49, 58, 50, 14, 59, 12, 57, 51, 56, 52, 55, 53, 54 };
    static const u8 inventoryCounts[] = { 9, 8, 17, 6, 15, 4, 3, 2, 19, 10, 11, 12, 13, 14, 16 };
    static const u8 weaponIds[CANDIDATE_CAPACITY] = { 49, 12 };
    static const u8 weaponCounts[CANDIDATE_CAPACITY] = { 17, 2 };
    static const u8 subslotIds[CANDIDATE_CAPACITY] = { 60, 50, 57, 51, 56, 52, 55, 53, 54 };
    static const u8 subslotCounts[CANDIDATE_CAPACITY] = { 9, 15, 19, 10, 11, 12, 13, 14, 16 };
    static const u8 subslotPage0Enabled[] = { 1, 1, 1, 1, 1, 1, 1, 1 };
    static const u8 subslotPage2Enabled[] = { 1, 1, 1, 1, 1, 1, 1, 0 };
    static const u8 empty[CANDIDATE_CAPACITY];
    static const u8 accessoryInventoryIds[sizeof(gameState.m1EC8_inventory2Ids)] = { 10, 11, 12, 9 };
    static const u8 accessoryInventoryCounts[sizeof(gameState.m1E00_inventory2Counts)] = { 4, 3, 5, 2 };
    static const u8 accessoryIds[CANDIDATE_CAPACITY] = { 0, 11, 12, 9 };
    static const u8 accessoryCounts[CANDIDATE_CAPACITY] = { 0, 3, 5, 2 };
    static const u8 accessoryPage0Enabled[] = { 0, 1, 1, 1, 0, 0, 0, 0 };
    static const u8 confirmedIds[sizeof(gameState.m1D9C_inventory1Ids)] = { 0, 13 };
    static const u8 confirmedCounts[sizeof(gameState.m1D38_inventory1Counts)] = { 0, 99 };

    memcpy(gameState.m1D9C_inventory1Ids, inventoryIds, sizeof(inventoryIds));
    memcpy(gameState.m1D38_inventory1Counts, inventoryCounts, sizeof(inventoryCounts));

    CHECK(buildEquipCandidateList(PARTY_SLOT, 0, 0, 0, 0) == 0);
    CHECK(memcmp(equipCandidateIds, weaponIds, sizeof(weaponIds)) == 0);
    CHECK(memcmp(equipCandidateCounts, weaponCounts, sizeof(weaponCounts)) == 0);

    nameLabel = (struct NameLabelRecord){ 0 };
    CHECK(buildEquipCandidateList(PARTY_SLOT, 0, SUBSLOT, 1, 0) == 1);
    CHECK(checkNameLabel() == 0);
    CHECK(memcmp(equipCandidateIds, subslotIds, sizeof(subslotIds)) == 0);
    CHECK(memcmp(equipCandidateCounts, subslotCounts, sizeof(subslotCounts)) == 0);
    CHECK(memcmp(equipMenu.mA10_enabled, subslotPage0Enabled, sizeof(subslotPage0Enabled)) == 0);

    /* Reuse the enabled rows from page 0 so page 2 has to clear the last row. */
    nameLabel = (struct NameLabelRecord){ 0 };
    CHECK(buildEquipCandidateList(PARTY_SLOT, 2, SUBSLOT, 1, 0) == 1);
    CHECK(checkNameLabel() == 0);
    CHECK(memcmp(equipMenu.mA10_enabled, subslotPage2Enabled, sizeof(subslotPage2Enabled)) == 0);

    memset(gameState.m1D9C_inventory1Ids, 0, sizeof(gameState.m1D9C_inventory1Ids));
    memset(gameState.m1D38_inventory1Counts, 0, sizeof(gameState.m1D38_inventory1Counts));
    nameLabel = (struct NameLabelRecord){ 0 };
    CHECK(buildEquipCandidateList(PARTY_SLOT, 0, SUBSLOT, 1, 0) == 0);
    CHECK(checkNameLabel() == 0);
    CHECK(memcmp(equipCandidateIds, empty, sizeof(empty)) == 0);
    CHECK(memcmp(equipCandidateCounts, empty, sizeof(empty)) == 0);

    drawFlags.m30_partyMemberId[PARTY_SLOT] = OTHER_CHARACTER;
    equipment.m2A6_backup74[0] = 7;
    equipment.m2A6_backup74[1] = 8;
    equipment.m2A6_backup74[2] = 0;
    memcpy(gameState.m1EC8_inventory2Ids, accessoryInventoryIds, sizeof(accessoryInventoryIds));
    memcpy(gameState.m1E00_inventory2Counts, accessoryInventoryCounts, sizeof(accessoryInventoryCounts));

    /* The neighboring slot blocks item 10. Item 11 has no group, 12 uses a
     * free group, and 9 can replace the middle slot's own group. */
    CHECK(buildEquipCandidateList(PARTY_SLOT, 0, MIDDLE_ACCESSORY_KIND, 0, 0) == 0);
    CHECK(memcmp(equipCandidateIds, accessoryIds, sizeof(accessoryIds)) == 0);
    CHECK(memcmp(equipCandidateCounts, accessoryCounts, sizeof(accessoryCounts)) == 0);
    CHECK(memcmp(equipMenu.mA10_enabled, accessoryPage0Enabled, sizeof(accessoryPage0Enabled)) == 0);

    /* Confirming an empty weapon row restores the backup without moving either stack. */
    static const u8 unchangedIds[sizeof(gameState.m1D9C_inventory1Ids)] = { 12, 13 };
    static const u8 unchangedCounts[sizeof(gameState.m1D38_inventory1Counts)] = { 2, 3 };
    memcpy(gameState.m1D9C_inventory1Ids, unchangedIds, sizeof(unchangedIds));
    memcpy(gameState.m1D38_inventory1Counts, unchangedCounts, sizeof(unchangedCounts));

    drawFlags.m30_partyMemberId[PARTY_SLOT] = OTHER_CHARACTER;
    GameStateCharacter* character = &gameState.m26C_party[OTHER_CHARACTER];
    character->m6A_weaponModifier[0] = 13;
    weapons[13].m0_equipMask = BILLY_MASK;
    backupEquipment(PARTY_SLOT, 0);
    CHECK(buildEquipCandidateList(PARTY_SLOT, 0, 0, 0, 0) == 0);
    CHECK(equipCandidateIds[0] == 12 && equipCandidateIds[1] == 0);
    CHECK(equipCandidateCounts[0] == 2 && equipCandidateCounts[1] == 0);
    setEquipmentSlotItem(PARTY_SLOT, 0, 0, 1, 0, 0);
    CHECK(character->m6A_weaponModifier[0] == 0);

    CHECK(swapEquippedItem(PARTY_SLOT, 0, 0, 0) == 0);
    CHECK(character->m6A_weaponModifier[0] == 13);
    CHECK(memcmp(gameState.m1D9C_inventory1Ids, unchangedIds, sizeof(unchangedIds)) == 0);
    CHECK(memcmp(gameState.m1D38_inventory1Counts, unchangedCounts, sizeof(unchangedCounts)) == 0);
    weapons[13].m0_equipMask = OTHER_MASK;

    /* Confirming the last copy clears its row and returns the displaced weapon to a full stack. */
    memset(gameState.m1D9C_inventory1Ids, 0, sizeof(gameState.m1D9C_inventory1Ids));
    memset(gameState.m1D38_inventory1Counts, 0, sizeof(gameState.m1D38_inventory1Counts));
    gameState.m1D9C_inventory1Ids[0] = 12;
    gameState.m1D9C_inventory1Ids[1] = 13;
    gameState.m1D38_inventory1Counts[0] = 1;
    gameState.m1D38_inventory1Counts[1] = 99;

    drawFlags.m30_partyMemberId[PARTY_SLOT] = OTHER_CHARACTER;
    character->m6A_weaponModifier[0] = 13;
    backupEquipment(PARTY_SLOT, 0);
    equipCandidateIds[0] = 12;
    setEquipmentSlotItem(PARTY_SLOT, 0, 0, 0, 0, 0);

    CHECK(swapEquippedItem(PARTY_SLOT, 0, 0, 0) == 0);
    CHECK(character->m6A_weaponModifier[0] == 12);
    CHECK(memcmp(gameState.m1D9C_inventory1Ids, confirmedIds, sizeof(confirmedIds)) == 0);
    CHECK(memcmp(gameState.m1D38_inventory1Counts, confirmedCounts, sizeof(confirmedCounts)) == 0);

    /* Billy's displaced weapon takes row 2 before cleanup frees row 0. */
    static const u8 billyIds[sizeof(gameState.m1D9C_inventory1Ids)] = { 0, 55, 49 };
    static const u8 billyCounts[sizeof(gameState.m1D38_inventory1Counts)] = { 0, 4, 1 };
    memset(gameState.m1D9C_inventory1Ids, 0, sizeof(gameState.m1D9C_inventory1Ids));
    memset(gameState.m1D38_inventory1Counts, 0, sizeof(gameState.m1D38_inventory1Counts));
    gameState.m1D9C_inventory1Ids[0] = 12;
    gameState.m1D9C_inventory1Ids[1] = 55;
    gameState.m1D38_inventory1Counts[0] = 1;
    gameState.m1D38_inventory1Counts[1] = 3;

    drawFlags.m30_partyMemberId[PARTY_SLOT] = BILLY;
    GameStateCharacter* billy = &gameState.m26C_party[BILLY];
    billy->m6A_weaponModifier[0] = 49;
    billy->m6F_equipment[0] = 55;
    backupEquipment(PARTY_SLOT, 0);
    equipCandidateIds[0] = 12;
    setEquipmentSlotItem(PARTY_SLOT, 0, 0, 0, 0, 0);

    CHECK(swapEquippedItem(PARTY_SLOT, 0, 0, 0) == 1);
    unequipWeaponToInventory(PARTY_SLOT, 0);
    CHECK(billy->m6A_weaponModifier[0] == 12);
    CHECK(billy->m6F_equipment[0] == 0);
    CHECK(memcmp(gameState.m1D9C_inventory1Ids, billyIds, sizeof(billyIds)) == 0);
    CHECK(memcmp(gameState.m1D38_inventory1Counts, billyCounts, sizeof(billyCounts)) == 0);

    static const u8 confirmedSubslotIds[sizeof(gameState.m1D9C_inventory1Ids)] = { 0, 50 };
    static const u8 fullAmmoCounts[sizeof(gameState.m1D38_inventory1Counts)] = { 0, 3 };
    static const u8 partialAmmoCounts[sizeof(gameState.m1D38_inventory1Counts)] = { 0, 2 };

    /* At 100 ammo, confirmation returns the displaced item to its stack. */
    previewBillySubslotItem(100);
    CHECK(swapEquippedItem(PARTY_SLOT, SUBSLOT, 1, 0) == 0);
    CHECK(billy->m6F_equipment[SUBSLOT] == 51);
    CHECK(memcmp(gameState.m1D9C_inventory1Ids, confirmedSubslotIds, sizeof(confirmedSubslotIds)) == 0);
    CHECK(memcmp(gameState.m1D38_inventory1Counts, fullAmmoCounts, sizeof(fullAmmoCounts)) == 0);
    CHECK(gameStateAmmoByWeaponItem[51] == 100);

    /* Below 100 ammo, confirmation consumes the displaced item and refills. */
    previewBillySubslotItem(40);
    CHECK(swapEquippedItem(PARTY_SLOT, SUBSLOT, 1, 0) == 0);
    CHECK(billy->m6F_equipment[SUBSLOT] == 51);
    CHECK(memcmp(gameState.m1D9C_inventory1Ids, confirmedSubslotIds, sizeof(confirmedSubslotIds)) == 0);
    CHECK(memcmp(gameState.m1D38_inventory1Counts, partialAmmoCounts, sizeof(partialAmmoCounts)) == 0);
    CHECK(gameStateAmmoByWeaponItem[51] == 100);

    if (checkWeaponPreviewScroll() != 0 || checkEquipPages() != 0 || checkMenuComfort() != 0 || checkSquare() != 0) {
        return 1;
    }
    printf("equip candidates: %d checks passed\n", checks);
    return 0;
}
#endif
