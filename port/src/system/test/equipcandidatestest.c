/* Exercise the native equipment menu's on-foot candidate builder and weapon confirmation. */
#ifdef PLATFORM_PC
#include <stdlib.h>
#include <string.h>
#include "main/dialog.h"
#include "main/game_state.h"
#include "main/memory.h"
#include "menu/menu.h"
#include "pc_perfectworks.h"
#include "pc_pwrules.h"
#include "pc_retail_heap.h"
#include "pc_state.h"
#include "system/gameplay.h"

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
s32 renderString(u8* text, u16* image, s16 width, s32 odd) { return 0; }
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

void __wrap_menuDraw(void) {
    if (previewFrame >= previewLength) {
        fprintf(stderr, "Equip menu continued past the last scripted input\n");
        abort();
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
void setupStatusMenuForCharacter3Sub2(u8 slot, u8 alt, u8 compare, u8 hidden) {}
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

s32 findNextPartySlot(s32 slot, u8 direction, u8 mode) { abort(); }
/* Link dependencies of the gear branch, which this on-foot script never enters. */
u8 gearPilotIds[20];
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

    if (checkWeaponPreviewScroll() != 0 || checkEquipPages() != 0) {
        return 1;
    }
    printf("equip candidates: %d checks passed\n", checks);
    return 0;
}
#endif
