/* Exercise the native equipment menu's on-foot candidate builder and weapon confirmation. */
#ifdef PLATFORM_PC
#include <string.h>
#include "main/dialog.h"
#include "main/game_state.h"
#include "main/memory.h"
#include "menu/menu.h"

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
void* pcAllocTextImage(s32 size) { return textImage; }
s32 freeHeap(void* ptr) { return 0; }
u8* getWeaponName(s32 idx) { return emptyName; }
u8* getAccessoryName(s32 idx) { return emptyName; }
u8* getGearWeaponName(s32 idx) { return emptyName; }
u8* getGearAccessoryName(s32 idx) { return emptyName; }
void decodeCharacterCodes(u16* codes, u8* out, u32 count) { out[0] = 0; }
s32 renderString(u8* text, u16* image, s16 width, s32 odd) { return 0; }
void LoadImage(RECT* rect, void* data) {}
s32 DrawSync(s32 mode) { return 0; }
void initMenuContext_1DE0(MenuContext_4E0* label, s32 index, s32 startY, u8 mode) {}
void setupCharacterNameLabel(MenuContext_4E0* label, u8 slot, u8 isGear, u8 pos) {}

static int checks;
#include "test/check.h"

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
    static const u8 accessoryIds[CANDIDATE_CAPACITY] = { 0, 9 };
    static const u8 accessoryCounts[CANDIDATE_CAPACITY] = { 0, 2 };
    static const u8 accessoryPage0Enabled[] = { 0, 1, 0, 0, 0, 0, 0, 0 };
    static const u8 confirmedIds[sizeof(gameState.m1D9C_inventory1Ids)] = { 0, 13 };
    static const u8 confirmedCounts[sizeof(gameState.m1D38_inventory1Counts)] = { 0, 99 };

    memcpy(gameState.m1D9C_inventory1Ids, inventoryIds, sizeof(inventoryIds));
    memcpy(gameState.m1D38_inventory1Counts, inventoryCounts, sizeof(inventoryCounts));

    CHECK(buildEquipCandidateList(PARTY_SLOT, 0, 0, 0, 0) == 0);
    CHECK(memcmp(equipCandidateIds, weaponIds, sizeof(weaponIds)) == 0);
    CHECK(memcmp(equipCandidateCounts, weaponCounts, sizeof(weaponCounts)) == 0);

    CHECK(buildEquipCandidateList(PARTY_SLOT, 0, SUBSLOT, 1, 0) == 1);
    CHECK(memcmp(equipCandidateIds, subslotIds, sizeof(subslotIds)) == 0);
    CHECK(memcmp(equipCandidateCounts, subslotCounts, sizeof(subslotCounts)) == 0);
    CHECK(memcmp(equipMenu.mA10_enabled, subslotPage0Enabled, sizeof(subslotPage0Enabled)) == 0);

    /* Reuse the enabled rows from page 0 so page 2 has to clear the last row. */
    CHECK(buildEquipCandidateList(PARTY_SLOT, 2, SUBSLOT, 1, 0) == 1);
    CHECK(memcmp(equipMenu.mA10_enabled, subslotPage2Enabled, sizeof(subslotPage2Enabled)) == 0);

    memset(gameState.m1D9C_inventory1Ids, 0, sizeof(gameState.m1D9C_inventory1Ids));
    memset(gameState.m1D38_inventory1Counts, 0, sizeof(gameState.m1D38_inventory1Counts));
    CHECK(buildEquipCandidateList(PARTY_SLOT, 0, SUBSLOT, 1, 0) == 0);
    CHECK(memcmp(equipCandidateIds, empty, sizeof(empty)) == 0);
    CHECK(memcmp(equipCandidateCounts, empty, sizeof(empty)) == 0);

    drawFlags.m30_partyMemberId[PARTY_SLOT] = OTHER_CHARACTER;
    equipment.m2A6_backup74[0] = 7;
    equipment.m2A6_backup74[1] = 8;
    equipment.m2A6_backup74[2] = 0;
    gameState.m1EC8_inventory2Ids[0] = 10;
    gameState.m1E00_inventory2Counts[0] = 4;
    gameState.m1EC8_inventory2Ids[2] = 9;
    gameState.m1E00_inventory2Counts[2] = 2;

    /* The middle slot can replace its own group while the neighboring group is blocked. */
    CHECK(buildEquipCandidateList(PARTY_SLOT, 0, MIDDLE_ACCESSORY_KIND, 0, 0) == 0);
    CHECK(memcmp(equipCandidateIds, accessoryIds, sizeof(accessoryIds)) == 0);
    CHECK(memcmp(equipCandidateCounts, accessoryCounts, sizeof(accessoryCounts)) == 0);
    CHECK(memcmp(equipMenu.mA10_enabled, accessoryPage0Enabled, sizeof(accessoryPage0Enabled)) == 0);

    /* Confirming the last copy clears its row and returns the displaced weapon to a full stack. */
    memset(gameState.m1D9C_inventory1Ids, 0, sizeof(gameState.m1D9C_inventory1Ids));
    memset(gameState.m1D38_inventory1Counts, 0, sizeof(gameState.m1D38_inventory1Counts));
    gameState.m1D9C_inventory1Ids[0] = 12;
    gameState.m1D9C_inventory1Ids[1] = 13;
    gameState.m1D38_inventory1Counts[0] = 1;
    gameState.m1D38_inventory1Counts[1] = 99;

    drawFlags.m30_partyMemberId[PARTY_SLOT] = OTHER_CHARACTER;
    GameStateCharacter* character = &gameState.m26C_party[OTHER_CHARACTER];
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

    printf("equip candidates: %d checks passed\n", checks);
    return 0;
}
#endif
