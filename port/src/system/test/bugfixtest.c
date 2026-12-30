/* Exercise native equipment, item, save and battle paths for original-game fixes. */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "menu/menu.h"
#if defined(PLATFORM_PC) && !defined(_WIN32)
#include "menu/shop.h"
#endif
#include "main/game_state.h"
#include "main/sound.h"
#include "battle/battle.h"
#include "battle_loader/battle_loader.h"
#include "battle/pc_gear_cost.h"
#include "field/field.h"
#include "pc_game.h"
#include "pc_gameplay.h"
#include "pc_perfectworks.h"
#include "pc_pwrules.h"
#include "system/gameplay.h"
#include "system/settings.h"
#include "test/env.h"

GameState gameState;
u8 gearShopGearPilotIds[20];
u8 gearPilotIds[20];
BattleBss_800CCCE8 battleEntities;
BattleBss_800CCCE8* pBattleEntities = &battleEntities;
u8 battleCharacters[4];
u8 battlePartyMemberCount, startBattleAttackAnimationVar2, startBattleAttackAnimationVar4;
u8 equipCandidateIds[256];
sBattleEntity* battleGetSlotStatusSub_currentBattleEntity;
GameStateGear* battleGetSlotStatusSub_currentBattleEntityGear;
sBattleEntity* startBattleAttackAnimationVar5;
sBattle800CDD40Sub* currentEntityBattleStats;
GameStateGear* startBattleAttackAnimationVar6;
MenuContext menuContext;
MenuContext* gMenuContext = &menuContext;
u16 computeGearBattleDamageSub1(void);
s16 computeBattleDamageSub1(void);
void computeBattleDamageSub3(u16*, u16*, s8*);
void spendBillyAmmo(void);
static int practice;
int pcArenaPractice(void) { return practice; }
int pcVersusMirrorSlot(int entity) { (void)entity; return 0; }
int pcVersusPartyRules(int entity) { (void)entity; return 0; }
void initPartyBattleStats(void);
void backupEquipment(u8, u8);
void restoreEquipment(u8, u8);
void setEquipmentSlotItem(u8, s32, s32, s32, u8, u8);
void applyAllGearPartStats(MenuContext_330*, u8);
void computeGearStatusStats(MenuContext_330*, u8);
void save_computeGearStatusStats(MenuContext_330*, u8);
static MenuContext_330 context;
static MenuGearAccessory accessories[4];
static MenuGearFrame frame;
static MenuGearEngine engines[2];
static MenuGearArmor armor;
static MenuGearWeapon weapon;
static MenuSaveGame nativeSave, fixedSave, loadedSave;
static sBattle800CDD40Sub attack;
static int checks;
#include "test/check.h"

#ifndef _WIN32
void computeShopPreviewStats(MenuContext_330*, u8);
void refuelGearShopGear(void);
void completeGearShopPurchase(u32 gold);
u8 isNewerGearPart(s32 idx);
u8 gearShopGearId;

static struct {
    int promptCalls, totalCalls;
    struct {
        u8 message, selector, mode;
    } prompts[2];
    u8 answers[2];
    u32 total;
    u8 totalMode;
} refuelUi;

u8 gearShopTest_askYesNoQuestion(u8 message, u8 selector, u8 mode) {
    int prompt = refuelUi.promptCalls++;
    if (prompt >= 2) {
        return 0;
    }
    refuelUi.prompts[prompt].message = message;
    refuelUi.prompts[prompt].selector = selector;
    refuelUi.prompts[prompt].mode = mode;
    return refuelUi.answers[prompt];
}

void gearShopTest_setupShopTotalNumber(u32 total, u8 mode) {
    ++refuelUi.totalCalls;
    refuelUi.total = total;
    refuelUi.totalMode = mode;
}

void gearShopTest_iniMenuContext364And380(u8 index, u16 x, u16 y, u16 width, u16 height,
                                        u8 animate, u8 transformDisabled, s32 arg7, u8 arg8) {}
void setupGearShopGoldNumber(u32 gold) {}
void gearShopTest_menuDraw(void) {}
void gearShopTest_setupDraw428(u8 mode) {}
void gearShopTest_disableDraw428(void) {}
void gearShopTest_processLoadSaveMenuSub7Sub0(u8 index) {}
void gearShopTest_playMenuSoundEffect(u8 sfx) {}

static int testGearShopRefuel(void) {
    const struct {
        int initialFuel, initialHp, initialGold;
        u8 answers[2];
        int promptCalls;
        u8 messages[2], promptMode;
        int totalCalls;
        u32 total;
        int finalFuel, finalHp, finalGold;
    } cases[] = {
        /* Initial state, answers, prompts, quote, final state. */
        {1000, 5000, 37, {0},    1, {0xB8},       0, 0,  0, 1000, 5000, 37},
        {1000, 4500, 37, {1},    1, {0xB5},       1, 1, 10, 1000, 5000, 37},
        {1000, 4500, 37, {0},    1, {0xB5},       1, 1, 10, 1000, 4500, 37},
        { 650, 4500, 30, {1},    1, {0xA6},       1, 1, 30, 1000, 5000,  0},
        { 650, 4500, 27, {1, 1}, 2, {0xA6, 0xA9}, 1, 1, 30,  850, 5000,  7},
        { 650, 4500, 27, {1, 0}, 2, {0xA6, 0xA9}, 1, 1, 30,  650, 4500, 27},
        { 650, 4500,  0, {1, 1}, 2, {0xA6, 0xA9}, 1, 1, 30,  650, 4500,  0},
        { 975, 4500, 10, {1},    1, {0xA6},       1, 1, 10, 1000, 5000,  0},
    };
    GameState savedState = gameState;
    MenuContext* savedMenu = gMenuContext;
    u8 savedGearId = gearShopGearId;

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        MenuContext_33C drawFlags = {0};
        MenuContext fixture = { .m33C_drawFlags = &drawFlags };
        gMenuContext = &fixture;
        gearShopGearId = 2;
        memset(&gameState, 0, sizeof(gameState));
        GameStateGear* gear = &gameState.m978_gears[2];
        gear->m38_fuel = cases[i].initialFuel;
        gear->m3A_maxFuel = 1000;
        gear->m60_hp = cases[i].initialHp;
        gear->m64_maxHp = 5000;
        gameState.m1924_gold = cases[i].initialGold;
        memset(&refuelUi, 0, sizeof(refuelUi));
        memcpy(refuelUi.answers, cases[i].answers, sizeof(refuelUi.answers));

        refuelGearShopGear();

        int fuel = gear->m38_fuel;
        int hp = gear->m60_hp;
        s32 gold = gameState.m1924_gold;
        gameState = savedState;
        gMenuContext = savedMenu;
        gearShopGearId = savedGearId;

        CHECK(refuelUi.promptCalls == cases[i].promptCalls);
        for (int prompt = 0; prompt < cases[i].promptCalls; ++prompt) {
            CHECK(refuelUi.prompts[prompt].message == cases[i].messages[prompt]);
            CHECK(refuelUi.prompts[prompt].selector == 0xFF);
            CHECK(refuelUi.prompts[prompt].mode == cases[i].promptMode);
        }
        CHECK(refuelUi.totalCalls == cases[i].totalCalls);
        if (cases[i].totalCalls) {
            CHECK(refuelUi.total == cases[i].total);
            CHECK(refuelUi.totalMode == 1);
        }
        CHECK(fuel == cases[i].finalFuel);
        CHECK(hp == cases[i].finalHp);
        CHECK(gold == cases[i].finalGold);
    }
    return 0;
}

static int testGearShopPurchaseGold(void) {
    const struct {
        u32 suppliedGold;
        s32 expectedGold;
    } cases[] = {
        {0, 0},
        {9999998, 9999998},
        {9999999, 9999999},
        {10000000, 9999999},
    };
    static const unsigned char emptyState[sizeof(GameState)] = {0};
    GameState savedState = gameState;
    MenuContext* savedMenu = gMenuContext;
    u8 savedGearId = gearShopGearId;

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        MenuShop shop = {0};
        MenuContext fixture = { .m450_shop = &shop };
        gMenuContext = &fixture;
        gearShopGearId = 2;
        memset(&gameState, 0, sizeof(gameState));
        gameState.m1924_gold = 37;

        completeGearShopPurchase(cases[i].suppliedGold);

        s32 gold = gameState.m1924_gold;
        gameState.m1924_gold = 0;
        int stateUnchanged = memcmp(&gameState, emptyState, sizeof(gameState)) == 0;
        gameState = savedState;
        gMenuContext = savedMenu;
        gearShopGearId = savedGearId;

        CHECK(gold == cases[i].expectedGold);
        CHECK(stateUnchanged);
    }
    return 0;
}

static int testGearShopPurchaseStacks(void) {
    MenuShop shop = { .m4654_buyQuantities = { 4, 2 } };
    MenuContext fixture = {
        .m450_shop = &shop,
        .m1E30_shopItemIds = { 17, 23 },
        .m1E60_shopItemKinds = { 4, 3 },
    };
    GameState savedState = gameState;
    MenuContext* savedMenu = gMenuContext;
    u8 savedGearId = gearShopGearId;

    gMenuContext = &fixture;
    gearShopGearId = 2;
    memset(&gameState, 0, sizeof(gameState));
    gameState.m2120_inventory3Ids[2] = 17;
    gameState.m20BC_inventory3Counts[2] = 96;
    gameState.m2120_inventory3Ids[99] = 17;
    gameState.m20BC_inventory3Counts[99] = 4;
    gameState.m221A_inventory4Ids[3] = 23;
    gameState.m2184_inventory4Counts[3] = 97;
    gameState.m221A_inventory4Ids[149] = 23;
    gameState.m2184_inventory4Counts[149] = 1;
    gameState.m1924_gold = 100;

    completeGearShopPurchase(80);

    GameState purchasedState = gameState;
    gameState = savedState;
    gMenuContext = savedMenu;
    gearShopGearId = savedGearId;

    CHECK(purchasedState.m20BC_inventory3Counts[2] == 99);
    CHECK(purchasedState.m20BC_inventory3Counts[99] == 8);
    CHECK(purchasedState.m2184_inventory4Counts[3] == 99);
    CHECK(purchasedState.m2184_inventory4Counts[149] == 3);
    CHECK(purchasedState.m2120_inventory3Ids[2] == 17);
    CHECK(purchasedState.m2120_inventory3Ids[99] == 17);
    CHECK(purchasedState.m221A_inventory4Ids[3] == 23);
    CHECK(purchasedState.m221A_inventory4Ids[149] == 23);
    CHECK(purchasedState.m2120_inventory3Ids[0] == 0);
    CHECK(purchasedState.m20BC_inventory3Counts[0] == 0);
    CHECK(purchasedState.m221A_inventory4Ids[0] == 0);
    CHECK(purchasedState.m2184_inventory4Counts[0] == 0);
    CHECK(purchasedState.m1924_gold == 80);
    return 0;
}

static int testGearShopPurchaseInventory(void) {
    GameState savedState = gameState;
    MenuContext* savedMenu = gMenuContext;

    for (int hasHoles = 1; hasHoles >= 0; --hasHoles) {
        MenuShop shop = { .m4654_buyQuantities = { 4, 2 } };
        MenuContext fixture = {
            .m450_shop = &shop,
            .m1E30_shopItemIds = { 17, 23 },
            .m1E60_shopItemKinds = { 4, 3 },
        };
        gMenuContext = &fixture;
        memset(&gameState, 0, sizeof(gameState));
        memset(gameState.m2120_inventory3Ids, 50, sizeof(gameState.m2120_inventory3Ids));
        memset(gameState.m20BC_inventory3Counts, 2, sizeof(gameState.m20BC_inventory3Counts));
        memset(gameState.m221A_inventory4Ids, 60, sizeof(gameState.m221A_inventory4Ids));
        memset(gameState.m2184_inventory4Counts, 3, sizeof(gameState.m2184_inventory4Counts));
        gameState.m1924_gold = 100;
        if (hasHoles) {
            gameState.m2120_inventory3Ids[7] = 0;
            gameState.m20BC_inventory3Counts[7] = 0;
            gameState.m2120_inventory3Ids[99] = 0;
            gameState.m20BC_inventory3Counts[99] = 0;
            gameState.m221A_inventory4Ids[9] = 0;
            gameState.m2184_inventory4Counts[9] = 0;
            gameState.m221A_inventory4Ids[149] = 0;
            gameState.m2184_inventory4Counts[149] = 0;
        }

        GameState expectedState = gameState;
        if (hasHoles) {
            expectedState.m2120_inventory3Ids[7] = 17;
            expectedState.m20BC_inventory3Counts[7] = 4;
            expectedState.m221A_inventory4Ids[9] = 23;
            expectedState.m2184_inventory4Counts[9] = 2;
        }

        completeGearShopPurchase(80);

        GameState purchasedState = gameState;
        gameState = savedState;
        gMenuContext = savedMenu;

        CHECK(purchasedState.m1924_gold == 80);
        CHECK(memcmp(purchasedState.m2120_inventory3Ids, expectedState.m2120_inventory3Ids,
                     sizeof(expectedState.m2120_inventory3Ids)) == 0);
        CHECK(memcmp(purchasedState.m20BC_inventory3Counts, expectedState.m20BC_inventory3Counts,
                     sizeof(expectedState.m20BC_inventory3Counts)) == 0);
        CHECK(memcmp(purchasedState.m221A_inventory4Ids, expectedState.m221A_inventory4Ids,
                     sizeof(expectedState.m221A_inventory4Ids)) == 0);
        CHECK(memcmp(purchasedState.m2184_inventory4Counts, expectedState.m2184_inventory4Counts,
                     sizeof(expectedState.m2184_inventory4Counts)) == 0);
    }
    return 0;
}

static int testGearShopPurchaseParts(void) {
    MenuShop shop = { .m4654_buyQuantities = { [0] = 1, [1] = 1, [46] = 1, [47] = 1 } };
    MenuContext fixture = {
        .m450_shop = &shop,
        .m1E30_shopItemIds = { [0] = 5, [1] = 6, [45] = 8, [47] = 7 },
        .m1E60_shopItemKinds = { [1] = 1, [46] = 1, [47] = 2 },
    };
    GameState savedState = gameState;
    MenuContext* savedMenu = gMenuContext;
    u8 savedGearId = gearShopGearId;

    gMenuContext = &fixture;
    gearShopGearId = 2;
    memset(&gameState, 0, sizeof(gameState));
    gameState.m978_gears[2] = (GameStateGear){ .m8_armor = 2, .m2_frame = 3, .m3_engine = 4 };
    gameState.m978_gears[0] = (GameStateGear){ .m8_armor = 12, .m2_frame = 13, .m3_engine = 14 };
    gameState.m1924_gold = 500;

    completeGearShopPurchase(321);

    GameStateGear selectedGear = gameState.m978_gears[2];
    GameStateGear otherGear = gameState.m978_gears[0];
    s32 gold = gameState.m1924_gold;
    gameState = savedState;
    gMenuContext = savedMenu;
    gearShopGearId = savedGearId;

    CHECK(selectedGear.m8_armor == 5);
    CHECK(selectedGear.m2_frame == 6);
    CHECK(selectedGear.m3_engine == 7);
    CHECK(otherGear.m8_armor == 12);
    CHECK(otherGear.m2_frame == 13);
    CHECK(otherGear.m3_engine == 14);
    CHECK(gold == 321);
    return 0;
}

static int testGearShopNewerPart(void) {
    MenuContext fixture = {
        .m1E30_shopItemIds = { 4, 5, 6, 8, 9, 10, 12, 13, 14, 1, 1 },
        .m1E60_shopItemKinds = { 0, 0, 0, 1, 1, 1, 2, 2, 2, 3, 4 },
    };
    const u8 expected[] = { 0, 0, 1, 0, 0, 1, 0, 0, 1, 1, 1 };
    u8 actual[sizeof(expected)];
    GameState savedState = gameState;
    MenuContext* savedMenu = gMenuContext;
    u8 savedGearId = gearShopGearId;

    gMenuContext = &fixture;
    gearShopGearId = 2;
    memset(&gameState, 0, sizeof(gameState));
    gameState.m978_gears[2] = (GameStateGear){ .m8_armor = 5, .m2_frame = 9, .m3_engine = 13 };
    gameState.m978_gears[0] = (GameStateGear){ .m8_armor = 20, .m2_frame = 20, .m3_engine = 20 };

    for (s32 row = 0; row < (s32)sizeof(expected); row++) {
        actual[row] = isNewerGearPart(row);
    }

    gameState = savedState;
    gMenuContext = savedMenu;
    gearShopGearId = savedGearId;

    for (s32 row = 0; row < (s32)sizeof(expected); row++) {
        CHECK(actual[row] == expected[row]);
    }
    return 0;
}

#ifdef PLATFORM_PC
void applyGearPartStats(MenuContext_330*, u8);

static int testMenuGearPartStats(void) {
    enum { GEAR_ID = 1, FRAME = 2, SMALL_ENGINE = 3, ARMOR = 4, LARGE_ENGINE = 5, ROWS = 7 };
    const u8 swaps[] = { SMALL_ENGINE, LARGE_ENGINE };
    MenuGearFrame frames[ROWS];
    MenuGearEngine engineTable[ROWS];
    MenuGearArmor armors[ROWS];
    MenuContext_330 itemData = {
        .m8_gearFrames = frames, .mC_gearEngines = engineTable, .m10_gearArmors = armors,
    };
    GameStateGear* gear = &gameState.m978_gears[GEAR_ID];
    GameStateGear savedGear = *gear;

    /* Each part index and its neighbours select distinct values in all three tables. */
    for (int i = 0; i < ROWS; ++i) {
        frames[i] = (MenuGearFrame){ .m4_hp = 1000 + i, .m14_agility = 10 + i,
                                     .m15_etherAmp = 20 + i, .m16 = 30 + i, .m17_response = 40 + i };
        engineTable[i] = (MenuGearEngine){ .m6_fuel = 500 + i, .mC_output = 70 + i,
                                           .mD = 50 + i, .mE_attackMultiplier = 2 + i };
        armors[i] = (MenuGearArmor){ .m8_defence = 300 + i, .mA_etherDefence = 400 + i };
    }
    frames[FRAME].m4_hp = 5000;
    engineTable[SMALL_ENGINE].m6_fuel = 700;
    engineTable[LARGE_ENGINE].m6_fuel = 1200;
    *gear = (GameStateGear){ .m2_frame = FRAME, .m8_armor = ARMOR, .m60_hp = 4500,
                             .m64_maxHp = 4800, .m38_fuel = 900, .m3A_maxFuel = 1000 };

    for (size_t i = 0; i < sizeof(swaps) / sizeof(swaps[0]); ++i) {
        const MenuGearEngine* engine = &engineTable[swaps[i]];
        gear->m3_engine = swaps[i];
        applyGearPartStats(&itemData, GEAR_ID);

        CHECK(gear->m60_hp == 5000);
        CHECK(gear->m64_maxHp == 5000);
        CHECK(gear->m98_agility == frames[FRAME].m14_agility);
        CHECK(gear->m9E_etherAmp == frames[FRAME].m15_etherAmp);
        CHECK(gear->m9D == frames[FRAME].m16);
        CHECK(gear->m9F_response == frames[FRAME].m17_response);
        CHECK(gear->m38_fuel == 700);
        CHECK(gear->m3A_maxFuel == engine->m6_fuel);
        CHECK(gear->m3C_engineOutput == engine->mC_output);
        CHECK(gear->m3D[0] == engine->mD);
        CHECK(gear->m3D[1] == engine->mE_attackMultiplier);
        CHECK(gear->m3F_attackMultiplier == engine->mE_attackMultiplier);
        CHECK(gear->m70_defence == armors[ARMOR].m8_defence);
        CHECK(gear->m72_etherDefence == armors[ARMOR].mA_etherDefence);
    }
    *gear = savedGear;
    return 0;
}

static int testRefreshGearEquipment(void) {
    enum { GEAR_COUNT = sizeof(gameState.m978_gears) / sizeof(GameStateGear), NO_PARTNER = -1 };
    const struct {
        int source, partner;
        u8 etherAmp;
    } cases[] = {
        {0,  1,   7},
        {1, 15,  19},
        {2, 10,  31},
        {3, 11,  43},
        {4, 12,  55},
        {5, 13,  67},
        {6, 14,  79},
        {8, NO_PARTNER, 103},
    };
    MenuGearAccessory parts[1 + 11 * GEAR_COUNT] = {0};
    MenuGearWeapon weapons[1 + 11 * GEAR_COUNT] = {0};
    MenuContext_330 itemData = { .m14_gearAccessories = parts, .m18_gearWeapons = weapons };
    GameState savedState = gameState;
    GameStateGear before[GEAR_COUNT], after[GEAR_COUNT];

    /* Each Gear has three accessory IDs, four weapon IDs and four distinct slot items.
     * Even the unused weapon and slot item indices lead to different powers. */
    for (int id = 0; id < GEAR_COUNT; ++id) {
        int base = 1 + 11 * id;
        GameStateGear* gear = &before[id];
        memset(gear, 230 + id, sizeof(*gear));
        for (int slot = 0; slot < 3; ++slot) {
            gear->m9_accessorySlots[slot] = base + slot;
            parts[base + slot].m1B_etherAmp = 4 * id + (1 << slot);
        }
        for (int slot = 0; slot < 4; ++slot) {
            gear->mC_weapon[slot] = base + 3 + slot;
            gear->m4_slotItem[slot] = base + 7 + slot;
        }
    }
    for (size_t item = 0; item < sizeof(weapons) / sizeof(weapons[0]); ++item) {
        weapons[item].mE_power = 5 + item;
    }

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        int source = cases[i].source, partner = cases[i].partner;
        const GameStateGear* from = &before[source];
        memcpy(gameState.m978_gears, before, sizeof(before));
        refreshGearEquipment(&itemData, source);
        memcpy(after, gameState.m978_gears, sizeof(after));
        gameState = savedState;

        for (int id = 0; id < GEAR_COUNT; ++id) {
            const GameStateGear* gear = &after[id];
            if (id != source && id != partner) {
                CHECK(!memcmp(gear, &before[id], sizeof(*gear)));
                continue;
            }
            CHECK(!memcmp(gear->m9_accessorySlots, from->m9_accessorySlots, sizeof(gear->m9_accessorySlots)));
            CHECK(gear->m54_accessoryEtherAmp == cases[i].etherAmp);

            GameStateGear expected = before[id];
            if (id == partner && (source == 4 || source == 5)) {
                expected.mC_weapon[0] = from->mC_weapon[0];
            }
            if (id == partner && source == 5) {
                expected.mC_weapon[3] = from->mC_weapon[3];
                expected.m4_slotItem[0] = from->m4_slotItem[0];
                expected.m4_slotItem[3] = from->m4_slotItem[3];
            }
            CHECK(!memcmp(gear->mC_weapon, expected.mC_weapon, sizeof(gear->mC_weapon)));
            CHECK(!memcmp(gear->m4_slotItem, expected.m4_slotItem, sizeof(gear->m4_slotItem)));

            if (source == 5) {
                /* Gear 13 keeps its own middle weapon. The third power uses item 3. */
                CHECK(gear->m12_slots[0].m0_weaponPower == weapons[from->m4_slotItem[0]].mE_power);
                CHECK(gear->m12_slots[1].m0_weaponPower == weapons[before[id].m4_slotItem[1]].mE_power);
                CHECK(gear->m12_slots[2].m0_weaponPower == weapons[from->m4_slotItem[3]].mE_power);
            } else if (id == source || source == 4) {
                CHECK(gear->m12_slots[0].m0_weaponPower == weapons[from->mC_weapon[0]].mE_power);
            } else {
                CHECK(!memcmp(gear->m12_slots, before[id].m12_slots, sizeof(gear->m12_slots)));
            }
        }
    }
    return 0;
}

static int testGearAccessoryResistances(void) {
    enum { GEAR_ID = 8 };
    MenuGearAccessory parts[3] = {
        [1] = { .m15_type = 4, .m16_value = 0x8001, .m1A_resistanceAmount = 3 },
        [2] = { .m15_type = 4, .m16_value = 0x0081, .m1A_resistanceAmount = 5 },
    };
    MenuGearWeapon noWeapon = {0};
    MenuContext_330 itemData = { .m14_gearAccessories = parts, .m18_gearWeapons = &noWeapon };
    const u8 combined[16] = { [0] = 3, [8] = 5, [15] = 8 };
    const u8 remaining[16] = { [8] = 5, [15] = 5 };
    GameState savedState = gameState;
    GameStateGear* gear = &gameState.m978_gears[GEAR_ID];

    memset(&gameState, 0, sizeof(gameState));
    gear->m9_accessorySlots[0] = 1;
    gear->m9_accessorySlots[1] = 2;
    refreshGearEquipment(&itemData, GEAR_ID);
    GameStateGear both = *gear;
    refreshGearEquipment(&itemData, GEAR_ID);
    GameStateGear repeated = *gear;
    gear->m9_accessorySlots[0] = 0;
    refreshGearEquipment(&itemData, GEAR_ID);
    GameStateGear secondOnly = *gear;
    gear->m9_accessorySlots[1] = 0;
    refreshGearEquipment(&itemData, GEAR_ID);
    GameStateGear empty = *gear;
    gameState = savedState;

    CHECK(both.m6E_elementResistanceMask == 0x8081);
    CHECK(repeated.m6E_elementResistanceMask == 0x8081);
    CHECK(secondOnly.m6E_elementResistanceMask == 0x0081);
    CHECK(empty.m6E_elementResistanceMask == 0);
    for (int i = 0; i < 16; ++i) {
        CHECK(both.m88_elementResistances[i] == combined[i]);
        CHECK(repeated.m88_elementResistances[i] == combined[i]);
        CHECK(secondOnly.m88_elementResistances[i] == remaining[i]);
        CHECK(empty.m88_elementResistances[i] == 0);
    }
    return 0;
}

static int testGearAccessoryAttackBonuses(void) {
    enum { GEAR_ID = 8 };
    MenuGearAccessory parts[4] = {
        [1] = { .m15_type = 9, .m16_value = 0x1203 },
        [2] = { .m15_type = 10, .m16_value = 0x3404 },
        [3] = { .m15_type = 11, .m16_value = 0x5605 },
    };
    MenuGearWeapon gearWeapon = { .mE_power = 11 };
    MenuContext_330 itemData = { .m14_gearAccessories = parts, .m18_gearWeapons = &gearWeapon };
    const struct {
        u8 slots[3];
        u16 mask;
        u8 bonuses[3];
        u16 attack;
    } cases[] = {
        /* Type 9 sets the full mask and falls through to type 10's low-byte addition. */
        {{1, 2, 3}, 0x1203, {0, 7, 5}, 101},
        {{0, 2, 3},      0, {0, 4, 5},  71},
        {{0, 0, 0},      0, {0, 0, 0},  31},
    };
    GameState savedState = gameState;
    GameStateGear* gear = &gameState.m978_gears[GEAR_ID];

    CHECK(!pcPerfectWorks(PW_GEAR_PARTS));
    memset(&gameState, 0, sizeof(gameState));
    gear->m3C_engineOutput = 10;
    gear->m74_baseAttackMultiplier = 2;
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        memcpy(gear->m9_accessorySlots, cases[i].slots, sizeof(cases[i].slots));
        refreshGearEquipment(&itemData, GEAR_ID);
        save_computeGearStatusStats(&itemData, GEAR_ID);

        CHECK(gear->m48 == cases[i].mask);
        CHECK(!memcmp(gear->m55_accessoryBonuses, cases[i].bonuses, sizeof(cases[i].bonuses)));
        CHECK(itemData.m9C_gearStats.m14_attack == cases[i].attack);
    }
    gameState = savedState;
    return 0;
}
#endif

static int testAccessoryPreview(void) {
    enum { CURRENT = 1, OTHER = 2, CANDIDATE = 3, ACCESSORY_KIND = 2 };
    MenuWeaponStats weapons[2] = {0};
    MenuAccessoryStats characterAccessories[CANDIDATE + 1] = {
        [CURRENT] = { .m8_defence = 2 },
        [OTHER] = { .m8_defence = 3 },
        [CANDIDATE] = { .m8_defence = 7 },
    };
    MenuContext_330 itemData = {
        .m0_weaponStats = weapons,
        .m4_accessoryData = characterAccessories,
    };
    MenuContext_360 equipment = {0};
    MenuContext_33C drawFlags = { .m30_partyMemberId = {0, 0xFF, 0xFF} };
    MenuContext fixture = {
        .m330_itemData = &itemData,
        .m360_equipment = &equipment,
        .m33C_drawFlags = &drawFlags,
    };
    MenuContext* savedMenu = gMenuContext;
    GameState savedState = gameState;
    u8 savedCandidate = equipCandidateIds[0];
    GameStateCharacter* character = &gameState.m26C_party[0];
    const u8 expectedAccessories[] = {OTHER, CANDIDATE, 0};
    const u8 restoredAccessories[] = {OTHER, CURRENT, 0};
    const size_t inventoryStart = offsetof(GameState, m1D38_inventory1Counts);
    const size_t inventorySize = offsetof(GameState, m22B0) - inventoryStart;

    CHECK(!pcGameplayOriginalBugFixes());
    gMenuContext = &fixture;
    memset(&gameState, 0, sizeof(gameState));
    character->m59_defence = 20;
    character->m6A_weaponModifier[0] = 1;
    character->m6F_equipment[0] = 1;
    character->m74_accessorySlots[0] = OTHER;
    character->m74_accessorySlots[1] = CURRENT;
    gameState.m1EC8_inventory2Ids[0] = CANDIDATE;
    gameState.m1E00_inventory2Counts[0] = 2;
    gameState.m1EC8_inventory2Ids[1] = OTHER;
    gameState.m1E00_inventory2Counts[1] = 4;

    setupStatusMenuForCharacter1(&itemData, 0);
    setupStatusMenuForCharacter2(&itemData, 0);
    CHECK(itemData.mB8_computedStats[2] == 25);
    GameState beforePreview = gameState;

    backupEquipment(0, 0);
    equipCandidateIds[0] = CANDIDATE;
    setEquipmentSlotItem(0, ACCESSORY_KIND, 0, 0, 0, 0);
    setupStatusMenuForCharacter1(&itemData, 0);
    setupStatusMenuForCharacter2(&itemData, 0);
    CHECK(itemData.mB8_computedStats[2] == 30);
    CHECK(!memcmp(character->m74_accessorySlots, expectedAccessories, sizeof(expectedAccessories)));
    CHECK(!memcmp(character->m6A_weaponModifier, beforePreview.m26C_party[0].m6A_weaponModifier,
                  sizeof(character->m6A_weaponModifier)));
    CHECK(!memcmp(character->m6F_equipment, beforePreview.m26C_party[0].m6F_equipment,
                  sizeof(character->m6F_equipment)));
    CHECK(!memcmp((const u8*)&gameState + inventoryStart,
                  (const u8*)&beforePreview + inventoryStart, inventorySize));

    restoreEquipment(0, 0);
    setupStatusMenuForCharacter1(&itemData, 0);
    setupStatusMenuForCharacter2(&itemData, 0);
    CHECK(!memcmp(character->m74_accessorySlots, restoredAccessories, sizeof(restoredAccessories)));
    CHECK(character->m2D_accessoryDefence == 5);
    CHECK(itemData.mB8_computedStats[2] == 25);
    CHECK(gameState.m1EC8_inventory2Ids[0] == CANDIDATE);
    CHECK(gameState.m1E00_inventory2Counts[0] == 2);
    CHECK(gameState.m1EC8_inventory2Ids[1] == OTHER);
    CHECK(gameState.m1E00_inventory2Counts[1] == 4);
    CHECK(!memcmp((const u8*)&gameState + inventoryStart,
                  (const u8*)&beforePreview + inventoryStart, inventorySize));

    equipCandidateIds[0] = savedCandidate;
    gameState = savedState;
    gMenuContext = savedMenu;
    puts("Ordinary accessory preview raised defence from 25 to 30, cancel restored 25, inventory unchanged");
    return 0;
}

#if !VERSION_JP
u8 swapEquippedItem(u8, u8, u8, u8);

static int testAccessoryBlankConfirm(void) {
    enum { ACCESSORY = 7, ACCESSORY_KIND = 1 };
    MenuContext_330 itemData = {0};
    MenuContext_360 equipment = {0};
    MenuContext_33C drawFlags = { .m30_partyMemberId = {0, 0xFF, 0xFF} };
    MenuContext fixture = {
        .m330_itemData = &itemData,
        .m360_equipment = &equipment,
        .m33C_drawFlags = &drawFlags,
    };
    MenuContext* savedMenu = gMenuContext;
    GameState savedState = gameState;
    u8 savedCandidate = equipCandidateIds[0];

    CHECK(!pcGameplayOriginalBugFixes());
    gMenuContext = &fixture;
    memset(&gameState, 0, sizeof(gameState));
    memcpy(gameState.m1D34_currentParty, drawFlags.m30_partyMemberId,
           sizeof(gameState.m1D34_currentParty));
    gameState.m1D30_partyMemberBitField = 1;
    u8* slot = &gameState.m26C_party[0].m74_accessorySlots[0];
    *slot = ACCESSORY;

    backupEquipment(0, 0);
    equipCandidateIds[0] = 0; /* The leading blank is already selected. */
    setEquipmentSlotItem(0, ACCESSORY_KIND, 0, 0, 0, 0);
    u8 previewItem = *slot;
    swapEquippedItem(0, ACCESSORY_KIND, 0, 0);
    u8 confirmedItem = *slot;
    int stacks = 0;
    int quantity = 0;
    for (size_t i = 0; i < sizeof(gameState.m1EC8_inventory2Ids); ++i) {
        if (gameState.m1EC8_inventory2Ids[i] == ACCESSORY) {
            ++stacks;
            quantity += gameState.m1E00_inventory2Counts[i];
        }
    }

    equipCandidateIds[0] = savedCandidate;
    gameState = savedState;
    gMenuContext = savedMenu;

    CHECK(previewItem == 0);
    CHECK(confirmedItem == 0);
    CHECK(stacks == 1 && quantity == 1);
    puts("US one-member accessory blank confirm: empty slot and one accessory returned");
    return 0;
}

#ifdef PLATFORM_PC
static int testAccessorySingletonConfirm(void) {
    enum { DISPLACED = 7, CANDIDATE = 10, BYSTANDER = 11, ACCESSORY_KIND = 2 };
    MenuContext_330 itemData = {0};
    MenuContext_360 equipment = {0};
    MenuContext_33C drawFlags = { .m30_partyMemberId = {0, 0xFF, 0xFF} };
    MenuContext fixture = {
        .m330_itemData = &itemData,
        .m360_equipment = &equipment,
        .m33C_drawFlags = &drawFlags,
    };
    MenuContext* savedMenu = gMenuContext;
    GameState savedState = gameState;
    u8 savedCandidate = equipCandidateIds[1];
    GameStateCharacter* character = &gameState.m26C_party[0];
    const u8 initialAccessories[] = {8, DISPLACED, 9};
    const u8 expectedAccessories[] = {8, CANDIDATE, 9};
    const u8 expectedIds[sizeof(gameState.m1EC8_inventory2Ids)] = {0, BYSTANDER, DISPLACED};
    const u8 expectedCounts[sizeof(gameState.m1E00_inventory2Counts)] = {0, 4, 1};

    CHECK(!pcGameplayOriginalBugFixes());
    gMenuContext = &fixture;
    memset(&gameState, 0, sizeof(gameState));
    memcpy(gameState.m1D34_currentParty, drawFlags.m30_partyMemberId,
           sizeof(gameState.m1D34_currentParty));
    gameState.m1D30_partyMemberBitField = 1;
    memcpy(character->m74_accessorySlots, initialAccessories, sizeof(initialAccessories));
    gameState.m1EC8_inventory2Ids[0] = CANDIDATE;
    gameState.m1E00_inventory2Counts[0] = 1;
    gameState.m1EC8_inventory2Ids[1] = BYSTANDER;
    gameState.m1E00_inventory2Counts[1] = 4;

    backupEquipment(0, 0);
    equipCandidateIds[1] = CANDIDATE; /* The first item follows the leading blank. */
    setEquipmentSlotItem(0, ACCESSORY_KIND, 0, 1, 0, 0);
    swapEquippedItem(0, ACCESSORY_KIND, 0, 0);
    int equippedMatch = !memcmp(character->m74_accessorySlots, expectedAccessories, sizeof(expectedAccessories));
    int idsMatch = !memcmp(gameState.m1EC8_inventory2Ids, expectedIds, sizeof(expectedIds));
    int countsMatch = !memcmp(gameState.m1E00_inventory2Counts, expectedCounts, sizeof(expectedCounts));

    equipCandidateIds[1] = savedCandidate;
    gameState = savedState;
    gMenuContext = savedMenu;

    CHECK(equippedMatch);
    CHECK(idsMatch);
    CHECK(countsMatch);
    puts("US singleton accessory confirm: middle slot replaced, displaced item returned to first empty entry");
    return 0;
}
#endif
#endif

static int testFieldItemHealing(int enabled) {
    enum { FIRST_ITEM = 57, LAST_ITEM = 59, MAX_HP = 800, LOW_HP = 200 };
    MenuUsableItem items[LAST_ITEM + 1] = {
        [57] = { .m8_amount = 1, .mA_flags = 0x8000 },
        [58] = { .m8_amount = 2, .mA_flags = 0x8000 },
        [59] = { .m8_amount = 3, .mA_flags = 0x8000 },
    };
    const int expectedHealing[] = {50, enabled ? 150 : 100, enabled ? 500 : 150};
    MenuContext_330 itemData = { .m1C_usableItems = items };
    GameStateCharacter* character = &gameState.m26C_party[0];
    GameStateCharacter savedCharacter = *character;

    CHECK(pcGameplayOriginalBugFixes() == enabled);
    for (u8 itemId = FIRST_ITEM; itemId <= LAST_ITEM; ++itemId) {
        *character = (GameStateCharacter){ .m4C_HP = LOW_HP, .m4E_MaxHP = MAX_HP };
        applyItemToCharacter(&itemData, 0, itemId);
        int healed = character->m4C_HP - LOW_HP;

        character->m4C_HP = MAX_HP - 25;
        applyItemToCharacter(&itemData, 0, itemId);
        int cappedHp = character->m4C_HP;
        int maxHp = character->m4E_MaxHP;

        character->m4E_MaxHP = 65535;
        character->m4C_HP = 65510;
        applyItemToCharacter(&itemData, 0, itemId);
        int cappedWideHp = character->m4C_HP;
        *character = savedCharacter;

        CHECK(healed == expectedHealing[itemId - FIRST_ITEM]);
        CHECK(cappedHp == MAX_HP && maxHp == MAX_HP);
        CHECK(cappedWideHp == 65535);
    }
    printf("Hob items with original bug fixes %s: healed %d/%d/%d HP and capped each at max HP\n",
           enabled ? "on" : "off", expectedHealing[0], expectedHealing[1], expectedHealing[2]);
    return 0;
}

#ifdef PLATFORM_PC
static int testStatItemCaps(void) {
    GameStateCharacter character = { .m58_attack = 190 };
    pcPwStatItem(&character, 70, 0x8000); /* The sum exceeds the 8-bit stat's range. */
    CHECK(character.m58_attack == 200);

    character = (GameStateCharacter){ .m58_attack = 50 };
    pcPwStatItem(&character, 5, 0x8000);
    CHECK(character.m58_attack == 55);

    character = (GameStateCharacter){ .m4E_MaxHP = 990 };
    pcPwStatItem(&character, 25, 0x800);
    CHECK(character.m4E_MaxHP == 999);

    character = (GameStateCharacter){ .m52_MaxMP = 95 };
    pcPwStatItem(&character, 10, 0x400);
    CHECK(character.m52_MaxMP == 99);

    character = (GameStateCharacter){ .m5A_agility = 15 };
    pcPwStatItem(&character, 2, 0x200);
    CHECK(character.m5A_agility == 16);

    character = (GameStateCharacter){ .m55_deathblowLearnRate = 11 };
    pcPwStatItem(&character, 2, 0x100);
    CHECK(character.m55_deathblowLearnRate == 12);

    character = (GameStateCharacter){ .m58_attack = 50, .m52_MaxMP = 110 };
    pcPwStatItem(&character, 5, 0x8000);
    CHECK(character.m58_attack == 55);
    CHECK(character.m52_MaxMP == 99);
    return 0;
}
#endif

/* Called with the option off, before the equipment cases populate gameState. */
static int testFrameRepairFuelCost(void) {
    enum { FRAME_HP_COMMAND = 37 };
    BattleBss_800CCCE8 fixture = {0};
    BattleBss_800CCCE8* savedBattleEntities = pBattleEntities;
    sBattleEntity* savedEntity = battleGetSlotStatusSub_currentBattleEntity;
    GameStateGear* savedGear = battleGetSlotStatusSub_currentBattleEntityGear;
    u8 savedPartyCount = battlePartyMemberCount;
    u8 savedCharacters[sizeof(battleCharacters)];
    memcpy(savedCharacters, battleCharacters, sizeof(savedCharacters));

    pBattleEntities = &fixture;
    memset(battleCharacters, 0x7f, sizeof(battleCharacters));
    battleCharacters[0] = 0;
    const sBattleEntity gear = {
        .mA4_gear = { .m64_maxHp = 36000, .m4F_frameRepairLevel = 27 },
    };
    fixture.m0_entities[0] = gear;
    initPartyBattleStats();
    u16 costOff = fixture.m2228_mechaBattleStats[0][FRAME_HP_COMMAND].m24_fuelCost;

    int enabled = testSetEnv("XG_ORIGINAL_BUG_FIXES", "on") == 0 && pcGameplayOriginalBugFixes();
    memset(&fixture, 0, sizeof(fixture));
    fixture.m0_entities[0] = gear;
    initPartyBattleStats();
    u16 costOn = fixture.m2228_mechaBattleStats[0][FRAME_HP_COMMAND].m24_fuelCost;

    int restored = testSetEnv("XG_ORIGINAL_BUG_FIXES", "off");
    memcpy(battleCharacters, savedCharacters, sizeof(savedCharacters));
    battlePartyMemberCount = savedPartyCount;
    battleGetSlotStatusSub_currentBattleEntityGear = savedGear;
    battleGetSlotStatusSub_currentBattleEntity = savedEntity;
    pBattleEntities = savedBattleEntities;

    CHECK(restored == 0);
    CHECK(enabled);
    CHECK(costOff == 21600);
    CHECK(costOn == costOff);
    puts("Frame HP fuel cost: 21600 with original bug fixes off and on");
    return 0;
}

#ifdef PLATFORM_PC
/* The digits setupGearSpecialMenu drew before the rows 1-3 guard: the game's
 * loop, with slot 0's earlier handling of 10000 or more. */
static u16 gearCostGlyphsBefore(u16 cost, int row, int used, int wide, int glyph[5]) {
    static const u16 div[3] = {1000, 100, 10};
    int started = 0;

    glyph[0] = PC_GEAR_COST_BLANK;
    if (row == 0 && used && cost >= 10000) {
        if (wide) {
            glyph[0] = cost / 10000;
        }
        started = 1;
        cost %= 10000;
    }
    for (int j = 0; j < 3; j++) {
        u8 d = cost / div[j];
        if (d != 0 || started) {
            glyph[j + 1] = d;
            started = 1;
            cost -= d * div[j];
        } else {
            glyph[j + 1] = PC_GEAR_COST_BLANK;
        }
    }
    glyph[4] = used ? cost % 10 : PC_GEAR_COST_BLANK;
    return cost;
}

/* Gear special-device rows 1-3 with a fuel cost of 10000 or more draw its
 * four low digits and never index a digit glyph of 10 or more; every other
 * cost, and slot 0, draws what it drew before. */
static int testGearCostRowDigits(void) {
    static const struct {
        u16 cost;
        s8 glyph[5];
    } wideRows[] = {
        {10000, {PC_GEAR_COST_BLANK, 0, 0, 0, 0}},
        {10005, {PC_GEAR_COST_BLANK, 0, 0, 0, 5}},
        {12345, {PC_GEAR_COST_BLANK, 2, 3, 4, 5}},
        {21600, {PC_GEAR_COST_BLANK, 1, 6, 0, 0}},
        {65535, {PC_GEAR_COST_BLANK, 5, 5, 3, 5}},
    };
    s8 glyph[5];
    int before[5];

    for (int row = 1; row < 4; ++row) {
        for (int wide = 0; wide < 2; ++wide) {
            for (size_t k = 0; k < sizeof(wideRows) / sizeof(wideRows[0]); ++k) {
                u16 left = pcGearCostGlyphs(wideRows[k].cost, row, 1, wide, glyph);
                CHECK(memcmp(glyph, wideRows[k].glyph, sizeof(glyph)) == 0);
                CHECK(left == wideRows[k].cost % 10);
            }
        }
    }
    for (u32 cost = 0; cost <= 0xFFFF; ++cost) {
        for (int row = 0; row < 4; ++row) {
            for (int used = 0; used < 2; ++used) {
                for (int wide = 0; wide < 2; ++wide) {
                    u16 left = pcGearCostGlyphs((u16)cost, row, used, wide, glyph);
                    if (row != 0 || used) {
                        for (int j = 0; j < 5; ++j) {
                            CHECK(glyph[j] == PC_GEAR_COST_BLANK || (glyph[j] >= 0 && glyph[j] <= 9));
                        }
                    }
                    if (cost >= 10000 && row != 0) {
                        continue;
                    }
                    u16 leftBefore = gearCostGlyphsBefore((u16)cost, row, used, wide, before);
                    for (int j = 0; j < 5; ++j) {
                        CHECK(glyph[j] == before[j]);
                    }
                    CHECK(left == leftBefore);
                }
            }
        }
    }
    puts("Gear special-device costs: rows 1-3 at 10000 or more draw the four low digits (12345 as 2345), "
         "no digit glyph past 9; below 10000 and slot 0 unchanged");
    return 0;
}
#endif

static int testLoadGearWeightAllowance(void) {
    const struct {
        const char* fixes;
        u8 priorAllowance, penalty, agility;
    } cases[] = {
        {"off", 0, 3, 7},
        {"off", 6, 0, 10},
        {"on",  0, 2, 8},
        {"on",  6, 2, 8},
    };
    const u8 gearId = 2;
    GameStateGear* gear = &gameState.m978_gears[gearId];
    memset(&gameState, 0, sizeof(gameState));
    *gear = (GameStateGear){ .m9_accessorySlots = {1, 2, 3}, .m75_weightAllowance = 2 };
    buildSaveGameData(&fixedSave);

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        CHECK(testSetEnv("XG_ORIGINAL_BUG_FIXES", cases[i].fixes) == 0);
        *gear = (GameStateGear){ .m75_weightAllowance = cases[i].priorAllowance };
        restoreSaveGameData(&fixedSave, &context);
        CHECK(gear->m44_accessoryWeight == 720);
        CHECK(gear->m75_weightAllowance == 2);
        CHECK(gear->m98_agility == 10);
        CHECK(gear->m4A_agilityPenalty == cases[i].penalty);
        save_computeGearStatusStats(&context, gearId);
        CHECK(context.m9C_gearStats.m17_agility == cases[i].agility);
        buildSaveGameData(&loadedSave);
        CHECK(!memcmp(&fixedSave, &loadedSave, sizeof(loadedSave)));
    }
    return 0;
}

static int testShopAttackPreview(void) {
    MenuContext_330 shop = {0}, status = {0};
    const GameStateCharacter stats = {
        .m4_weaponSlots = { [0].m0_weaponPower = 31, [3].m0_weaponPower = 47 },
        .m56_battleCommandLoadout = 4,
        .m58_attack = 23,
        .m28_attackBonus = 5,
        .m59_defence = 19,
        .m29_defenceBonus = 7,
        .m2D_accessoryDefence = 3,
    };
    int was = pcGameplayOriginalBugFixes();
    gameState.m26C_party[4] = stats;
    gameState.m26C_party[0] = stats;
    gameState.m26C_party[0].m56_battleCommandLoadout = 0;
    setupStatusMenuForCharacter2(&status, 4);
    CHECK(status.mB8_computedStats[0] == 46); /* (31 + 47) * 6 / 10 truncates 46.8. */
    for (int enabled = 0; enabled < 2; ++enabled) {
        testSetEnv("XG_ORIGINAL_BUG_FIXES", enabled ? "on" : "off");
        computeShopPreviewStats(&shop, 4);
        CHECK(shop.mB8_computedStats[0] == (enabled ? status.mB8_computedStats[0] : 59));
        CHECK(shop.mB8_computedStats[2] == 29);
        computeShopPreviewStats(&shop, 0);
        CHECK(shop.mB8_computedStats[0] == 59); /* 31 + 23 + 5 */
        CHECK(shop.mB8_computedStats[2] == 29);
    }
    testSetEnv("XG_ORIGINAL_BUG_FIXES", was ? "on" : "off");
    return 0;
}

sBattleConfig currentBattleConfig;
u8 battleCameraVar0;
s32 battleCameraMode, battleCameraModeInterpolation;
SVECTOR battleCameraEye, battleCameraAt;
BattleCamera_800D309C battleCameraBlock;
FP_VEC3 previousCameraEye2, previousCameraAt2;
SpriteTask* battleCameraModeCallback1;
SpriteTask* battleCameraModeCallback2;
void setBattleCameraMode4IfAllowed(void);

static int testDeusCamera(void) {
    /* Camera state at the reproduced side-target stall, from the native run.
     * The effect's camera wait cannot finish once mode 4 stops interpolation. */
    const SVECTOR eye = {1347, -1049, 963, 123};
    const SVECTOR at = {1347, -430, 2991, 456};
    const SVECTOR eyeTarget = {1340, -1042, 984, 789};
    const SVECTOR atTarget = {1340, -430, 3000, 321};
    /* Neither the old camera override nor the optional original-game
     * fixes switch can leave the attack waiting for the camera. */
    const char* const overrides[] = {"", "off", "on"};
    for (size_t setting = 0; setting < sizeof(overrides) / sizeof(overrides[0]); ++setting)
    for (int scenario = 0; scenario < 8; ++scenario) {
        testSetEnv("XG_DEUS_CAMERA_FIX", overrides[setting]);
        testSetEnv("XG_ORIGINAL_BUG_FIXES", setting == 1 ? "on" : "off");
        memset(&currentBattleConfig, 0, sizeof(currentBattleConfig));
        currentBattleConfig.m0_battleId = scenario == 1 ? 0x41 : 0x40;
        currentBattleConfig.m2_arenaId = scenario == 2 ? 0x32 : 0x33;
        battleCameraVar0 = scenario == 5;
        battleCameraMode = scenario == 3 ? 2 : scenario == 7 ? 4 : 1;
        battleCameraModeInterpolation = scenario == 4 ? 5 : 1;
        battleCameraEye = eye; battleCameraAt = at;
        battleCameraBlock.m4_eyeTarget = eyeTarget; battleCameraBlock.mC_atTarget = atTarget;
        if (scenario == 6) { /* An already arrived camera needs no change. */
            battleCameraEye.vx = eyeTarget.vx; battleCameraEye.vy = eyeTarget.vy;
            battleCameraEye.vz = eyeTarget.vz;
            battleCameraAt.vx = atTarget.vx; battleCameraAt.vy = atTarget.vy;
            battleCameraAt.vz = atTarget.vz;
        }
        SVECTOR expectedEye = battleCameraEye, expectedAt = battleCameraAt;
        int mode = battleCameraMode, interpolation = battleCameraModeInterpolation;
        sBattleConfig config = currentBattleConfig;
        BattleBss_800CCCE8 entities = battleEntities;
        if (scenario == 0) {
            expectedEye.vx = eyeTarget.vx; expectedEye.vy = eyeTarget.vy; expectedEye.vz = eyeTarget.vz;
            expectedAt.vx = atTarget.vx; expectedAt.vy = atTarget.vy; expectedAt.vz = atTarget.vz;
        }
        setBattleCameraMode4IfAllowed();
        CHECK(battleCameraMode == (battleCameraVar0 ? mode : 4));
        CHECK(battleCameraModeInterpolation == (battleCameraVar0 ? interpolation : 5));
        CHECK(!memcmp(&battleCameraEye, &expectedEye, sizeof(expectedEye)));
        CHECK(!memcmp(&battleCameraAt, &expectedAt, sizeof(expectedAt)));
        CHECK(!memcmp(&battleCameraBlock.m4_eyeTarget, &eyeTarget, sizeof(eyeTarget)));
        CHECK(!memcmp(&battleCameraBlock.mC_atTarget, &atTarget, sizeof(atTarget)));
        CHECK(!memcmp(&currentBattleConfig, &config, sizeof(config)));
        CHECK(!memcmp(&battleEntities, &entities, sizeof(entities)));
    }
    return 0;
}

static int testBilly(void) {
    /* Element masks and ammo IDs verified independently on both retail discs. */
    static const u8 elements[] = {8, 4, 2, 1, 32, 16};
    MenuWeaponStats weapons[100] = {0};
    MenuAccessoryStats characterAccessory = {0};
    MenuContext_360 equipment = {0};
    MenuContext_33C drawFlags = {0};
    context.m0_weaponStats = weapons; context.m4_accessoryData = &characterAccessory;
    menuContext.m330_itemData = &context; menuContext.m360_equipment = &equipment;
    menuContext.m33C_drawFlags = &drawFlags; drawFlags.m30_partyMemberId[0] = 4;
    weapons[50].mC_power = 30; weapons[57].mC_power = 50;
    weapons[50].m8_statusMask = 0x1234; weapons[50].mA_statusChance = 13;
    weapons[57].m8_statusMask = 0x4321; weapons[57].mA_statusChance = 17;
    for (int i = 0; i < 6; ++i) weapons[67 + i].mC_power = elements[i];
    for (int loadout = 0; loadout < 11; ++loadout) {
        for (int first = 0; first < 6; ++first) for (int second = 0; second < 6; ++second) {
            memset(&gameState, 0, sizeof(gameState));
            GameStateCharacter* billy = &gameState.m26C_party[4];
            billy->m56_battleCommandLoadout = loadout;
            billy->m6F_equipment[0] = 50; billy->m6F_equipment[3] = 57;
            billy->m6F_equipment[1] = 67 + first; billy->m6F_equipment[2] = 67 + second;
            billy->m4_weaponSlots[1].m0_weaponPower = 4; billy->m4_weaponSlots[2].m0_weaponPower = 1;
            billy->m58_attack = 35; billy->m5B_ether = 50;
            GameState before = gameState;
            testSetEnv("XG_ORIGINAL_BUG_FIXES", "off");
            setupStatusMenuForCharacter1(&context, 4);
            CHECK(billy->m4_weaponSlots[1].m0_weaponPower == 4 && billy->m4_weaponSlots[2].m0_weaponPower == 1);
            GameState native = gameState;
            gameState = before;
            testSetEnv("XG_ORIGINAL_BUG_FIXES", "on");
            for (int repeat = 0; repeat < 3; ++repeat) {
                setupStatusMenuForCharacter1(&context, 4);
                CHECK(billy->m4_weaponSlots[1].m0_weaponPower == (loadout == 4 ? elements[first] : 4));
                CHECK(billy->m4_weaponSlots[2].m0_weaponPower == (loadout == 4 ? elements[second] : 1));
                GameState comparison = gameState;
                comparison.m26C_party[4].m4_weaponSlots[1].m0_weaponPower = 4;
                comparison.m26C_party[4].m4_weaponSlots[2].m0_weaponPower = 1;
                CHECK(!memcmp(&comparison, &native, sizeof(native)));
            }
            if (loadout != 4) continue;
            /* Real equipment preview/cancel restores the elements on refresh. */
            for (int slot = 1; slot <= 2; ++slot) {
                int selected = slot == 1 ? first : second;
                backupEquipment(0, 0);
                equipCandidateIds[0] = 67 + (selected + 1) % 6;
                setEquipmentSlotItem(0, slot, 0, 0, 1, 0);
                setupStatusMenuForCharacter1(&context, 4);
                CHECK(billy->m4_weaponSlots[slot].m0_weaponPower == elements[(selected + 1) % 6]);
                CHECK(billy->m4_weaponSlots[3 - slot].m0_weaponPower == elements[slot == 1 ? second : first]);
                restoreEquipment(0, 0); setupStatusMenuForCharacter1(&context, 4);
                CHECK(billy->m6F_equipment[slot] == 67 + selected && billy->m4_weaponSlots[slot].m0_weaponPower == elements[selected]);
            }
            buildSaveGameData(&fixedSave);
            memset(billy, 0, sizeof(*billy)); restoreSaveGameData(&fixedSave, &context);
            CHECK(!memcmp(billy, &fixedSave.m290_party[4], sizeof(*billy)));
            buildSaveGameData(&loadedSave);
            CHECK(!memcmp(&fixedSave, &loadedSave, sizeof(fixedSave)));
            /* Off keeps the retail refresh semantics, including already saved masks. */
            testSetEnv("XG_ORIGINAL_BUG_FIXES", "off");
            setupStatusMenuForCharacter1(&context, 4);
            CHECK(billy->m4_weaponSlots[1].m0_weaponPower == elements[first] && billy->m4_weaponSlots[2].m0_weaponPower == elements[second]);
            testSetEnv("XG_ORIGINAL_BUG_FIXES", "on");
            memset(&battleEntities, 0, sizeof(battleEntities));
            battleGetSlotStatusSub_currentBattleEntity = &battleEntities.m0_entities[0];
            battleGetSlotStatusSub_currentBattleEntity->m0_base = *billy;
            battleGetSlotStatusSub_currentBattleEntityGear = &battleEntities.m0_entities[0].mA4_gear;
            startBattleAttackAnimationVar2 = 0; startBattleAttackAnimationVar4 = 3;
            startBattleAttackAnimationVar5 = &battleEntities.m0_entities[3];
            startBattleAttackAnimationVar6 = &battleEntities.m0_entities[3].mA4_gear;
            currentEntityBattleStats = &attack;
            for (int slot = 1; slot <= 2; ++slot) {
                memset(&attack, 0, sizeof(attack));
                attack.mA_attackFlags = 0x100; attack.m1A_attackFormula = 2; attack.m11_power = 20;
                attack.m22_elementFlags = billy->m4_weaponSlots[slot].m0_weaponPower;
                startBattleAttackAnimationVar5->m0_base.m38_weaknessFlags = 0;
                CHECK(computeBattleDamageSub1() == 50);
                battleGetSlotStatusSub_currentBattleEntity->m0_base.m5B_ether = 80;
                CHECK(computeBattleDamageSub1() == 80);
                battleGetSlotStatusSub_currentBattleEntity->m0_base.m5B_ether = 50;
                for (int weak = 0; weak < 6; ++weak) {
                    u16 power = 100, defence = 40; s8 result = 0;
                    startBattleAttackAnimationVar5->m0_base.m38_weaknessFlags = elements[weak];
                    computeBattleDamageSub3(&power, &defence, &result);
                    CHECK(power == (elements[weak] == attack.m22_elementFlags ? 150 : 100));
                    CHECK(defence == 40 && result == 0);
                }
                startBattleAttackAnimationVar5->m0_base.m38_weaknessFlags = 0;
                /* Native armour resistance/absorption covers the four basic elements. */
                if (attack.m22_elementFlags <= 8) for (int mode = 0; mode < 3; ++mode) {
                    u16 power = 100, defence = 40; s8 result = 0;
                    startBattleAttackAnimationVar5->m0_base.m84_statusFlags2[4] =
                        (attack.m22_elementFlags << 8) | (mode == 1 ? 4 : mode == 2 ? 8 : 0);
                    computeBattleDamageSub3(&power, &defence, &result);
                    CHECK(power == (mode == 1 ? 40 : 70));
                    CHECK(defence == 40 && result == (mode == 2 ? 4 : 0));
                }
                startBattleAttackAnimationVar5->m0_base.m84_statusFlags2[4] = 0;
            }
            /* Changing the two element bytes leaves gun damage and ammo spending native. */
            memset(&attack, 0, sizeof(attack));
            attack.m1A_attackFormula = 2; attack.m11_power = 20; attack.m10_weaponMask = 0x90;
            CHECK(computeBattleDamageSub1() == 83);
            for (int enabled = 0; enabled < 2; ++enabled)
            for (int command = 0; command < 20; ++command) for (int empty = 0; empty < 2; ++empty) {
                testSetEnv("XG_ORIGINAL_BUG_FIXES", enabled ? "on" : "off");
                memset(&gameState.m22B8_ammoCounts, 0, sizeof(gameState.m22B8_ammoCounts));
                gameStateAmmoByWeaponItem[50] = gameStateAmmoByWeaponItem[57] = empty ? 0 : 7;
                pBattleEntities->m5FC2_battleGetSlotStatusSub_current28Index = command;
                practice = 1;
                spendBillyAmmo();
                CHECK(gameStateAmmoByWeaponItem[50] == (empty ? 0 : 7));
                CHECK(gameStateAmmoByWeaponItem[57] == (empty ? 0 : 7));
                practice = 0;
                spendBillyAmmo();
                CHECK(gameStateAmmoByWeaponItem[50] == (empty ? 0 : command < 4 || command >= 7 ? 6 : 7));
                CHECK(gameStateAmmoByWeaponItem[57] == (empty ? 0 : command >= 6 ? 6 : 7));
            }
        }
    }
    {
        /* Def UP (m84[0] 0x4000, e.g. battle item 21) never raised physical
         * defence: retail tests 0x100. The option adds Def UP's half; the
         * 0x100 case, ether defence and Eth Def UP stay native. */
        s16 computeBattleDamageSub2(void);
        memset(&battleEntities, 0, sizeof(battleEntities));
        startBattleAttackAnimationVar4 = 3;
        startBattleAttackAnimationVar5 = &battleEntities.m0_entities[3];
        startBattleAttackAnimationVar6 = &battleEntities.m0_entities[3].mA4_gear;
        currentEntityBattleStats = &attack;
        startBattleAttackAnimationVar5->m0_base.m59_defence = 40;
        startBattleAttackAnimationVar5->m0_base.m2D_accessoryDefence = 10;
        startBattleAttackAnimationVar5->m0_base.m5C_etherDefence = 30;
        for (int enabled = 0; enabled < 2; ++enabled) {
            testSetEnv("XG_ORIGINAL_BUG_FIXES", enabled ? "on" : "off");
            memset(&attack, 0, sizeof(attack));
            startBattleAttackAnimationVar5->m0_base.m84_statusFlags2[0] = 0;
            CHECK(computeBattleDamageSub2() == 50);
            startBattleAttackAnimationVar5->m0_base.m84_statusFlags2[0] = 0x4000;
            CHECK(computeBattleDamageSub2() == (enabled ? 70 : 50));
            startBattleAttackAnimationVar5->m0_base.m84_statusFlags2[1] = 0x4000; /* its lock word too */
            startBattleAttackAnimationVar5->m0_base.m84_statusFlags2[0] = 0;
            CHECK(computeBattleDamageSub2() == (enabled ? 70 : 50));
            startBattleAttackAnimationVar5->m0_base.m84_statusFlags2[1] = 0;
            startBattleAttackAnimationVar5->m0_base.m84_statusFlags2[0] = 0x100;
            CHECK(computeBattleDamageSub2() == 70);
            attack.m1B_defenceFormula = 2; /* accessory defence only */
            startBattleAttackAnimationVar5->m0_base.m84_statusFlags2[0] = 0x4000;
            CHECK(computeBattleDamageSub2() == 10);
            attack.mA_attackFlags = 0x100; attack.m1B_defenceFormula = 1;
            CHECK(computeBattleDamageSub2() == 30);
            startBattleAttackAnimationVar5->m0_base.m84_statusFlags2[2] = 0x4000;
            CHECK(computeBattleDamageSub2() == 45);
            startBattleAttackAnimationVar5->m0_base.m84_statusFlags2[2] = 0;
        }
    }
    return 0;
}
#endif

#ifndef _WIN32
/* The item shop's cursor rows (retail menu_shop data: Exit, Sell, Buy, then
 * the submenu rows) and main's font call, which only records the arrow. */
s32 shopCursorPosXTable[7] = {73, 72, 67, 37, 36, 31, 24};
#if VERSION_JP
s32 shopCursorPosYTable[7] = {205, 185, 166, 205, 185, 166, 148};
#else
s32 shopCursorPosYTable[7] = {205, 185, 166, 201, 181, 162, 144};
#endif
static int arrowX, arrowY;
/* While the party card test records, every call's arguments, up to the buffer. */
typedef struct { s32 glyph; void* polys; void* font; s32 oddOrEven; s16 x, y; u16 scale; } LabelCall;
static int partyLabelRecording, partyLabelCalls;
static LabelCall partyLabelCall[16];
s32 setupStringInPolyFT4(struct Font* font, s32 glyphIndex, void* polys, s32 oddOrEven, s16 x, s16 y, u16 scale) {
    (void)font; (void)polys; (void)oddOrEven; (void)scale;
    if (glyphIndex == 0x108) { arrowX = x; arrowY = y; }
    if (partyLabelRecording) {
        if (partyLabelCalls < (int)(sizeof(partyLabelCall) / sizeof(partyLabelCall[0])))
            partyLabelCall[partyLabelCalls] = (LabelCall){glyphIndex, polys, font, oddOrEven, x, y, scale};
        ++partyLabelCalls;
    }
    return 1;
}
void updateCursorPolysLocation(s32 idx, u8 draw);

/* The US raised every menu's cursor 4 pixels (JP minus 4) but the shop's
 * Buy/Sell/Exit rows, whose arrow covered the label; the option raises them. */
static int testShopCursor(void) {
    static MenuContext_348 cursor;
    static MenuContext_33C flags;
    gMenuContext->m348_cursor = &cursor;
    gMenuContext->m33C_drawFlags = &flags;
    cursor.m15B_selectionWidth = 0x40;
    for (int enabled = 0; enabled < 2; ++enabled) {
        testSetEnv("XG_ORIGINAL_BUG_FIXES", enabled ? "on" : "off");
        for (int idx = 0; idx < 7; ++idx) {
#if VERSION_JP
            int y = shopCursorPosYTable[idx];
#else
            int y = shopCursorPosYTable[idx] - (enabled && idx < 3 ? 4 : 0);
#endif
            updateCursorPolysLocation(idx, 1);
            CHECK(arrowX == shopCursorPosXTable[idx] && arrowY == y);
            CHECK(cursor.m50_polyG4[0].y0 == y - 0x24 && cursor.m50_polyG4[0].y2 == y - 0x14);
            CHECK(cursor.mC8_lines[0].y0 == y - 0x24 && cursor.mF8_lines[0].y2 == y - 0x14);
            CHECK(cursor.m50_polyG4[0].x0 == shopCursorPosXTable[idx] + 0x14);
        }
    }
    return 0;
}

#ifdef PLATFORM_PC
u8 quoteShopBuyRow(s32 row, s32 gold, s32* price);
u8 canAddShopBuyItem(s32 row, s32 ownedCount);
void completeShopPurchase(u32 gold);
void shop_completeShopSale(u32 gold, u8* ids, u8* counts, s32 count,
                           u8* invIds, u8* invCounts, u8* kinds, u8 fromInventory, u8 character);

/* The shop overlay links its sound helper, but this fixture has no audio backend. */
void playSoundEffect(s32 id) {
    fprintf(stderr, "Unexpected shop sound request: %d\n", id);
    abort();
}

static int checkConsumableQuotes(s32 row) {
    const s32 remainingGold[] = {7, 6};
    const u8 expectedFlags[] = {0x80, 0};
    const s32 savedGold = gameState.m1924_gold;
    u8 savedIds[sizeof(gameState.m2026_inventory0Ids)];
    u8 savedCounts[sizeof(gameState.m1F90_inventory0Counts)];
    memcpy(savedIds, gameState.m2026_inventory0Ids, sizeof(savedIds));
    memcpy(savedCounts, gameState.m1F90_inventory0Counts, sizeof(savedCounts));

    for (int i = 0; i < 2; i++) {
        s32 price = 0;
        CHECK(quoteShopBuyRow(row, remainingGold[i], &price) == expectedFlags[i]);
        CHECK(price == 7);
        CHECK(gameState.m1924_gold == savedGold);
        CHECK(memcmp(gameState.m2026_inventory0Ids, savedIds, sizeof(savedIds)) == 0);
        CHECK(memcmp(gameState.m1F90_inventory0Counts, savedCounts, sizeof(savedCounts)) == 0);
    }
    return 0;
}

static int testConsumableQuote(void) {
    enum { ROW = 3, ITEM_ID = 17, CONSUMABLE_KIND = 2 };
    MenuUsableItem items[ITEM_ID + 1] = { [ITEM_ID] = { .m2_price = 7 } };
    MenuContext_330 itemData = { .m1C_usableItems = items };
    MenuShop shop = {0};
    MenuContext fixture = { .m330_itemData = &itemData, .m450_shop = &shop };
    MenuContext* savedMenu = gMenuContext;
    GameState savedState = gameState;

    fixture.m1E30_shopItemIds[ROW] = ITEM_ID;
    fixture.m1E60_shopItemKinds[ROW] = CONSUMABLE_KIND;
    gMenuContext = &fixture;
    memset(gameState.m2026_inventory0Ids, 0, sizeof(gameState.m2026_inventory0Ids));
    memset(gameState.m1F90_inventory0Counts, 0, sizeof(gameState.m1F90_inventory0Counts));
    gameState.m2026_inventory0Ids[0] = ITEM_ID;
    gameState.m1F90_inventory0Counts[0] = 2;
    gameState.m1924_gold = 7;

    int failed = checkConsumableQuotes(ROW);

    gameState = savedState;
    gMenuContext = savedMenu;
    return failed;
}

static int runConsumablePurchase(MenuShop* shop) {
    enum { CONTROL_SLOT = 0, FIRST_EMPTY_SLOT = 1, STACK_SLOT = 41,
           CONTROL_ID = 29, STACK_ID = 17, NEW_ID = 23, UNQUEUED_ID = 31,
           CONSUMABLE_KIND = 2, UNQUEUED_ROW = 2,
           INVENTORY_SIZE = sizeof(gameState.m2026_inventory0Ids) };
    u8* stockIds = gMenuContext->m1E30_shopItemIds;
    u8* stockKinds = gMenuContext->m1E60_shopItemKinds;
    u8* invIds = gameState.m2026_inventory0Ids;
    u8* invCounts = gameState.m1F90_inventory0Counts;
    const u8 expectedIds[INVENTORY_SIZE] = {
        [CONTROL_SLOT] = CONTROL_ID, [FIRST_EMPTY_SLOT] = NEW_ID, [STACK_SLOT] = STACK_ID,
    };
    const u8 expectedCounts[INVENTORY_SIZE] = {
        [CONTROL_SLOT] = 4, [FIRST_EMPTY_SLOT] = 1, [STACK_SLOT] = 5,
    };

    memset(stockIds, 0, sizeof(gMenuContext->m1E30_shopItemIds));
    memset(stockKinds, 0, sizeof(gMenuContext->m1E60_shopItemKinds));
    stockIds[0] = STACK_ID;
    stockIds[1] = NEW_ID;
    stockIds[UNQUEUED_ROW] = UNQUEUED_ID;
    stockKinds[0] = stockKinds[1] = stockKinds[UNQUEUED_ROW] = CONSUMABLE_KIND;
    shop->m4654_buyQuantities[0] = 2;
    shop->m4654_buyQuantities[1] = 1;
    memset(invIds, 0, sizeof(gameState.m2026_inventory0Ids));
    memset(invCounts, 0, sizeof(gameState.m1F90_inventory0Counts));
    invIds[CONTROL_SLOT] = CONTROL_ID;
    invCounts[CONTROL_SLOT] = 4;
    invIds[STACK_SLOT] = STACK_ID;
    invCounts[STACK_SLOT] = 3;
    gameState.m1924_gold = 100;

    completeShopPurchase(79);
    CHECK(gameState.m1924_gold == 79);
    CHECK(memcmp(invIds, expectedIds, sizeof(expectedIds)) == 0);
    CHECK(memcmp(invCounts, expectedCounts, sizeof(expectedCounts)) == 0);
    CHECK(stockIds[UNQUEUED_ROW] == UNQUEUED_ID);
    CHECK(stockKinds[UNQUEUED_ROW] == CONSUMABLE_KIND);
    CHECK(shop->m4654_buyQuantities[UNQUEUED_ROW] == 0);
    return 0;
}

static int runConsumableSlotReservation(MenuShop* shop) {
    enum { FIRST_ROW, SECOND_ROW, STACK_ROW, CONSUMABLE_KIND = 2,
           FIRST_ID = 151, SECOND_ID = 152, STACK_ID = 17,
           INVENTORY_SIZE = sizeof(gameState.m2026_inventory0Ids),
           FREE_SLOT = INVENTORY_SIZE - 1, STACK_SLOT = STACK_ID - 1 };
    u8* stockIds = gMenuContext->m1E30_shopItemIds;
    u8* stockKinds = gMenuContext->m1E60_shopItemKinds;
    u8* quantities = shop->m4654_buyQuantities;
    u8* invIds = gameState.m2026_inventory0Ids;
    u8* invCounts = gameState.m1F90_inventory0Counts;
    GameState beforeAdmission;

    memset(stockIds, 0, sizeof(gMenuContext->m1E30_shopItemIds));
    memset(stockKinds, 0, sizeof(gMenuContext->m1E60_shopItemKinds));
    memset(quantities, 0, sizeof(shop->m4654_buyQuantities));
    stockIds[FIRST_ROW] = FIRST_ID;
    stockIds[SECOND_ROW] = SECOND_ID;
    stockIds[STACK_ROW] = STACK_ID;
    stockKinds[FIRST_ROW] = stockKinds[SECOND_ROW] = stockKinds[STACK_ROW] = CONSUMABLE_KIND;
    for (int i = 0; i < FREE_SLOT; i++) {
        invIds[i] = i + 1;
        invCounts[i] = 1;
    }
    invIds[FREE_SLOT] = invCounts[FREE_SLOT] = 0;
    invCounts[STACK_SLOT] = 98;
    gameState.m1924_gold = 100;
    memcpy(&beforeAdmission, &gameState, sizeof(beforeAdmission));

    CHECK(canAddShopBuyItem(FIRST_ROW, 0));
    quantities[FIRST_ROW]++;
    CHECK(!canAddShopBuyItem(SECOND_ROW, 0));
    CHECK(canAddShopBuyItem(FIRST_ROW, 0));
    quantities[FIRST_ROW]++;
    CHECK(canAddShopBuyItem(STACK_ROW, 98));
    quantities[STACK_ROW]++;
    CHECK(!canAddShopBuyItem(STACK_ROW, 98));

    quantities[FIRST_ROW]--;
    CHECK(!canAddShopBuyItem(SECOND_ROW, 0));
    quantities[FIRST_ROW]--;
    CHECK(canAddShopBuyItem(SECOND_ROW, 0));
    quantities[SECOND_ROW]++;
    CHECK(memcmp(&gameState, &beforeAdmission, sizeof(gameState)) == 0);

    completeShopPurchase(21);
    CHECK(gameState.m1924_gold == 21);
    CHECK(invIds[FREE_SLOT] == SECOND_ID && invCounts[FREE_SLOT] == 1);
    CHECK(invIds[STACK_SLOT] == STACK_ID && invCounts[STACK_SLOT] == 99);

    // Reuse the three consumable rows with two free slots and an empty cart.
    const int duplicateRow = STACK_ROW;
    stockIds[duplicateRow] = FIRST_ID;
    invIds[FREE_SLOT] = invCounts[FREE_SLOT] = 0;
    invIds[FREE_SLOT - 1] = invCounts[FREE_SLOT - 1] = 0;
    memset(quantities, 0, sizeof(shop->m4654_buyQuantities));
    memcpy(&beforeAdmission, &gameState, sizeof(beforeAdmission));

    CHECK(canAddShopBuyItem(FIRST_ROW, 0));
    quantities[FIRST_ROW]++;
    CHECK(canAddShopBuyItem(duplicateRow, 0));
    quantities[duplicateRow]++;
    CHECK(canAddShopBuyItem(SECOND_ROW, 0));
    quantities[SECOND_ROW]++;
    CHECK(memcmp(&gameState, &beforeAdmission, sizeof(gameState)) == 0);
    return 0;
}

static int testConsumablePurchase(void) {
    MenuShop shop = {0};
    GameState savedState = gameState;
    MenuShop* savedShop = gMenuContext->m450_shop;
    u8 savedSoundEnabled = gMenuContext->m32A_soundEnabled;
    u8 savedStockIds[sizeof(gMenuContext->m1E30_shopItemIds)];
    u8 savedStockKinds[sizeof(gMenuContext->m1E60_shopItemKinds)];
    memcpy(savedStockIds, gMenuContext->m1E30_shopItemIds, sizeof(savedStockIds));
    memcpy(savedStockKinds, gMenuContext->m1E60_shopItemKinds, sizeof(savedStockKinds));
    gMenuContext->m450_shop = &shop;
    gMenuContext->m32A_soundEnabled = 0;

    int failed = runConsumablePurchase(&shop);
    if (!failed) {
        failed = runConsumableSlotReservation(&shop);
    }

    memcpy(gMenuContext->m1E30_shopItemIds, savedStockIds, sizeof(savedStockIds));
    memcpy(gMenuContext->m1E60_shopItemKinds, savedStockKinds, sizeof(savedStockKinds));
    gMenuContext->m450_shop = savedShop;
    gMenuContext->m32A_soundEnabled = savedSoundEnabled;
    gameState = savedState;
    return failed;
}

static int runConsumableSales(void) {
    enum { SALE_SLOT = 41, CONTROL_SLOT = 137, SALE_ID = 17, CONTROL_ID = 29,
           CONTROL_COUNT = 4, CONSUMABLE_KIND = 2,
           INVENTORY_SIZE = sizeof(gameState.m2026_inventory0Ids) };
    u8* invIds = gameState.m2026_inventory0Ids;
    u8* invCounts = gameState.m1F90_inventory0Counts;
    /* The sell list compacts occupied slots and leaves the control row unselected. */
    u8 ids[INVENTORY_SIZE] = {SALE_ID, CONTROL_ID};
    u8 counts[INVENTORY_SIZE] = {2};
    u8 kinds[INVENTORY_SIZE];
    memset(kinds, CONSUMABLE_KIND, sizeof(kinds));
    memset(invIds, 0, sizeof(gameState.m2026_inventory0Ids));
    memset(invCounts, 0, sizeof(gameState.m1F90_inventory0Counts));
    invIds[SALE_SLOT] = SALE_ID;
    invCounts[SALE_SLOT] = 3;
    invIds[CONTROL_SLOT] = CONTROL_ID;
    invCounts[CONTROL_SLOT] = CONTROL_COUNT;
    gameState.m1924_gold = 100;

    /* Final gold supplied by the caller, at a synthetic value of 7 per item. */
    shop_completeShopSale(114, ids, counts, INVENTORY_SIZE, invIds, invCounts, kinds, 1, 0);
    CHECK(invIds[SALE_SLOT] == SALE_ID);
    CHECK(invCounts[SALE_SLOT] == 1);
    CHECK(invIds[CONTROL_SLOT] == CONTROL_ID);
    CHECK(invCounts[CONTROL_SLOT] == CONTROL_COUNT);
    CHECK(gameState.m1924_gold == 114);

    counts[0] = 1;
    shop_completeShopSale(121, ids, counts, INVENTORY_SIZE, invIds, invCounts, kinds, 1, 0);
    CHECK(invIds[SALE_SLOT] == 0);
    CHECK(invCounts[SALE_SLOT] == 0);
    CHECK(invIds[CONTROL_SLOT] == CONTROL_ID);
    CHECK(invCounts[CONTROL_SLOT] == CONTROL_COUNT);
    CHECK(gameState.m1924_gold == 121);
    return 0;
}

static int testConsumableSales(void) {
    GameState savedState = gameState;
    u8 savedSoundEnabled = gMenuContext->m32A_soundEnabled;
    gMenuContext->m32A_soundEnabled = 0;
    int failed = runConsumableSales();
    gMenuContext->m32A_soundEnabled = savedSoundEnabled;
    gameState = savedState;
    return failed;
}

/* The sale stores the caller's final gold, capped at 9999999. At exactly
 * 9999999 a > or >= cap stores the same value, so that sale only shows the
 * gold stays put; the 10000000 sale is the one that exercises the cap. */
static int runConsumableSaleGoldCap(void) {
    enum { SALE_SLOT = 41, CONTROL_SLOT = 137, SALE_ID = 17, CONTROL_ID = 29,
           CONTROL_COUNT = 4, CONSUMABLE_KIND = 2, GOLD_CAP = 9999999,
           INVENTORY_SIZE = sizeof(gameState.m2026_inventory0Ids) };
    u8* invIds = gameState.m2026_inventory0Ids;
    u8* invCounts = gameState.m1F90_inventory0Counts;
    u8 ids[INVENTORY_SIZE] = {SALE_ID, CONTROL_ID};
    u8 counts[INVENTORY_SIZE] = {1};
    u8 kinds[INVENTORY_SIZE];
    memset(kinds, CONSUMABLE_KIND, sizeof(kinds));
    memset(invIds, 0, sizeof(gameState.m2026_inventory0Ids));
    memset(invCounts, 0, sizeof(gameState.m1F90_inventory0Counts));
    invIds[SALE_SLOT] = SALE_ID;
    invCounts[SALE_SLOT] = 3;
    invIds[CONTROL_SLOT] = CONTROL_ID;
    invCounts[CONTROL_SLOT] = CONTROL_COUNT;
    gameState.m1924_gold = 9999990;

    shop_completeShopSale(10000000, ids, counts, INVENTORY_SIZE, invIds, invCounts, kinds, 1, 0);
    CHECK(gameState.m1924_gold == GOLD_CAP);
    CHECK(invIds[SALE_SLOT] == SALE_ID);
    CHECK(invCounts[SALE_SLOT] == 2);
    CHECK(invIds[CONTROL_SLOT] == CONTROL_ID);
    CHECK(invCounts[CONTROL_SLOT] == CONTROL_COUNT);

    shop_completeShopSale(GOLD_CAP, ids, counts, INVENTORY_SIZE, invIds, invCounts, kinds, 1, 0);
    CHECK(gameState.m1924_gold == GOLD_CAP);
    CHECK(invIds[SALE_SLOT] == SALE_ID);
    CHECK(invCounts[SALE_SLOT] == 1);
    CHECK(invIds[CONTROL_SLOT] == CONTROL_ID);
    CHECK(invCounts[CONTROL_SLOT] == CONTROL_COUNT);
    return 0;
}

static int testConsumableSaleGoldCap(void) {
    GameState savedState = gameState;
    u8 savedSoundEnabled = gMenuContext->m32A_soundEnabled;
    gMenuContext->m32A_soundEnabled = 0;
    int failed = runConsumableSaleGoldCap();
    gMenuContext->m32A_soundEnabled = savedSoundEnabled;
    gameState = savedState;
    return failed;
}

/* Selling equipped accessories (fromInventory 0) clears only the selected
 * character's slots whose row has a nonzero count; the inventory arrays and
 * other characters stay put. Synthetic accessory IDs 40/41/42. */
static int runEquippedAccessorySale(void) {
    enum { SELLER = 2, CONTROL_CHARACTER = 0, ACC_A = 40, ACC_B = 41, ACC_C = 42,
           CONTROL_SLOT = 0, CONTROL_COUNT = 3, ACCESSORY_KIND = 1, ROWS = 8 };
    u8* invIds = gameState.m1EC8_inventory2Ids;
    u8* invCounts = gameState.m1E00_inventory2Counts;
    u8* sellerSlots = gameState.m26C_party[SELLER].m74_accessorySlots;
    u8* controlSlots = gameState.m26C_party[CONTROL_CHARACTER].m74_accessorySlots;
    u8 ids[ROWS] = {ACC_A, ACC_B, ACC_C};
    u8 counts[ROWS] = {1, 0, 1, 1, 1, 1, 1, 1};
    u8 kinds[ROWS];
    u8 savedIds[sizeof(gameState.m1EC8_inventory2Ids)];
    u8 savedCounts[sizeof(gameState.m1E00_inventory2Counts)];
    memset(kinds, ACCESSORY_KIND, sizeof(kinds));
    sellerSlots[0] = ACC_A;
    sellerSlots[1] = ACC_B;
    sellerSlots[2] = ACC_C;
    controlSlots[0] = ACC_A;
    memset(invIds, 0, sizeof(gameState.m1EC8_inventory2Ids));
    memset(invCounts, 0, sizeof(gameState.m1E00_inventory2Counts));
    invIds[CONTROL_SLOT] = ACC_A;
    invCounts[CONTROL_SLOT] = CONTROL_COUNT;
    memcpy(savedIds, invIds, sizeof(savedIds));
    memcpy(savedCounts, invCounts, sizeof(savedCounts));
    gameState.m1924_gold = 100;

    /* The equipped-sale path hands the selection-row ids in both ID positions. */
    shop_completeShopSale(500, ids, counts, ROWS, ids, invCounts, kinds, 0, SELLER);
    CHECK(sellerSlots[0] == 0);
    CHECK(sellerSlots[1] == ACC_B);
    CHECK(sellerSlots[2] == 0);
    CHECK(controlSlots[0] == ACC_A);
    CHECK(memcmp(invIds, savedIds, sizeof(savedIds)) == 0);
    CHECK(memcmp(invCounts, savedCounts, sizeof(savedCounts)) == 0);
    CHECK(gameState.m1924_gold == 500);
    puts("Equipped accessory sale: character 2 slots 40/41/42 became 0/41/0, character 0 and inventory2 unchanged, gold 500");
    return 0;
}

static int testEquippedAccessorySale(void) {
    GameState savedState = gameState;
    u8 savedSoundEnabled = gMenuContext->m32A_soundEnabled;
    gMenuContext->m32A_soundEnabled = 0;
    int failed = runEquippedAccessorySale();
    gMenuContext->m32A_soundEnabled = savedSoundEnabled;
    gameState = savedState;
    return failed;
}
#endif

/* The party menu's info card labels (menu_party setupPartyCardLabels): nine
 * glyph entries, 0xFFFF skipped, then the name. Entry 6 reads MP/ where every
 * other menu says EP; the option draws glyph 0x0E there. Synthetic tables. */
s32 partyMenuCardLabelGlyphs[9];
s32 partyMenuInfocardNameU[6], partyMenuInfocardNameV[6];
u16 textSpriteMode0, textSpriteMode1;
void setupPartyCardLabels(MenuContext_1E08* p, u8 slot, u8 row, s32* xTable, s32* yTable, s32 rowStep);

static int partyLabelsRun(const s32* glyphs) {
    static MenuContext_1E08 card;
    s32 xTable[17], yTable[17];
    for (int i = 0; i < 17; ++i) { xTable[i] = 100 + 7 * i; yTable[i] = 30 + 3 * i; }
    const u8 slot = 3, row = 2;
    const s32 rowStep = 40;
    memcpy(partyMenuCardLabelGlyphs, glyphs, sizeof(partyMenuCardLabelGlyphs));
    for (int enabled = 0; enabled < 2; ++enabled) {
        testSetEnv("XG_ORIGINAL_BUG_FIXES", enabled ? "on" : "off");
        memset(&card, 0, sizeof(card));
        memset(partyLabelCall, 0, sizeof(partyLabelCall));
        partyLabelCalls = 0;
        partyLabelRecording = 1;
        setupPartyCardLabels(&card, slot, row, xTable, yTable, rowStep);
        partyLabelRecording = 0;
        CHECK(!memcmp(partyMenuCardLabelGlyphs, glyphs, sizeof(partyMenuCardLabelGlyphs)));
        int n = 0;
        for (int i = 0; i < 9; ++i) {
            if (glyphs[i] == 0xFFFF) continue;
            CHECK(n < partyLabelCalls);
            const LabelCall* c = &partyLabelCall[n];
            CHECK(c->glyph == (enabled && i == 6 ? 0x0E : glyphs[i]));
            CHECK(c->x == xTable[i] && c->y == rowStep * row + yTable[i]);
            CHECK(c->polys == &card.m0_polys[n * 2] && c->scale == 0x1000);
            CHECK(c->font == gMenuContext->m2DC_font && c->oddOrEven == gMenuContext->m308_oddOrEven);
            ++n;
        }
        CHECK(card.mBE8_0Length == n);
        CHECK(partyLabelCalls == n + 1);
        const LabelCall* name = &partyLabelCall[n];
        CHECK(name->glyph == slot + 0x14E && name->polys == card.m460_poly);
        CHECK(name->x == xTable[9] && name->y == rowStep * row + yTable[9]);
    }
    return 0;
}

static int testPartyCardLabels(void) {
    static const s32 shown[9] = {0x41, 0x42, 0xFFFF, 0x16, 0x43, 0x44, 0x16, 0x45, 0xFFFF};
    static const s32 skipped[9] = {0x41, 0x42, 0xFFFF, 0x16, 0x43, 0x44, 0xFFFF, 0x45, 0x46};
    void* font = gMenuContext->m2DC_font;
    s32 oddOrEven = gMenuContext->m308_oddOrEven;
    int enabled = pcGameplayOriginalBugFixes();
    static int fontStandIn;
    gMenuContext->m2DC_font = &fontStandIn;
    int failed = 0;
    for (int odd = 0; odd < 2 && !failed; ++odd) {
        gMenuContext->m308_oddOrEven = odd;
        failed = partyLabelsRun(shown) || partyLabelsRun(skipped);
    }
    partyLabelRecording = 0;
    partyLabelCalls = 0;
    memset(partyMenuCardLabelGlyphs, 0, sizeof(partyMenuCardLabelGlyphs));
    gMenuContext->m2DC_font = font;
    gMenuContext->m308_oddOrEven = oddOrEven;
    testSetEnv("XG_ORIGINAL_BUG_FIXES", enabled ? "on" : "off");
    return failed;
}

/* A field's looping sound effect that a menu's sounds cut starts again:
 * the sound effect tracks and main's start/stop, as far as sfxkeep.c looks. */
SoundInstance* pSoundEffectsInstances;
static int sfxStarts, sfxLastId, sfxLastChannel, sfxLastVolume, sfxLastPan;
static u8 sfxLoopPoint;
static SoundTrack* sfxTracks(int ch) { return &pSoundEffectsInstances->m94_tracks[(ch & 0xFE) ^ 8]; }
void StopSoundEffect(s32 ch) {
    for (int i = 0; i < 2; ++i) sfxTracks(ch)[i].m0_flags = 0;
}
static void sfxStart(int id, int ch, int volume, int pan, int loops) {
    for (int i = 0; i < 2; ++i) {
        SoundTrack* t = &sfxTracks(ch)[i];
        t->m0_flags = 0x409; t->m8.m8_id = id; t->m18_loopStart = loops ? &sfxLoopPoint : NULL;
        t->m76_volume = volume << 8; t->m74_pan = pan << 8; t->m2_update = 0x170;
    }
}
void PlaySoundEffect2(s32 id, s32 ch, s32 vol, s32 pan) {
    ++sfxStarts; sfxLastId = id; sfxLastChannel = ch; sfxLastVolume = vol; sfxLastPan = pan;
    sfxStart(id, ch, vol, pan, 1);
}

static int testFieldSfx(void) {
    pSoundEffectsInstances = calloc(1, sizeof(SoundInstance) + 16 * sizeof(SoundTrack));
    for (int enabled = 0; enabled < 2; ++enabled) {
        testSetEnv("XG_ORIGINAL_BUG_FIXES", enabled ? "on" : "off");
        memset(pSoundEffectsInstances->m94_tracks, 0, 16 * sizeof(SoundTrack));
        /* Field 103's crowd: sound 409 on channel 3 (tracks 14, 15), then the
         * script's volume (OPX_62); channel 1 a one-shot. */
        sfxStart(409, 6, 0x7F, 0x40, 1); pcFieldSfxPlayed(409, 0x7F, 0x40, 3);
        for (int i = 0; i < 2; ++i) sfxTracks(6)[i].m76_volume = 0x6F2 + i;
        sfxStart(77, 2, 0x7F, 0x40, 0); pcFieldSfxPlayed(77, 0x7F, 0x40, 1);
        unsigned mask = pcFieldSfxLoopingMask();
        CHECK(mask == (enabled ? 1u << 3 : 0u));
        CHECK(&pSoundEffectsInstances->m94_tracks[14] == sfxTracks(6));
        /* The menu's sound takes tracks 14 and 15 (playSoundEffect), the
         * one-shot ends. */
        sfxStart(94, 6, 0x60, 0x40, 0); StopSoundEffect(2);
        sfxStarts = 0;
        pcFieldSfxRestore(mask);
        CHECK(sfxStarts == (enabled ? 1 : 0));
        if (enabled) {
            CHECK(sfxLastId == 409 && sfxLastChannel == 6 && sfxLastVolume == 0x7F && sfxLastPan == 0x40);
            for (int i = 0; i < 2; ++i) {
                CHECK(sfxTracks(6)[i].m8.m8_id == 409 && sfxTracks(6)[i].m76_volume == 0x6F2 + i);
                CHECK(sfxTracks(6)[i].m74_pan == 0x4000 && (sfxTracks(6)[i].m2_update & 0x100));
            }
            CHECK(sfxTracks(2)[0].m0_flags == 0); /* the one-shot stays ended */
            /* Still playing: nothing restarts. */
            sfxStarts = 0; pcFieldSfxRestore(pcFieldSfxLoopingMask()); CHECK(sfxStarts == 0);
        }
    }
    free(pSoundEffectsInstances); pSoundEffectsInstances = NULL;
    return 0;
}

/* scriptfix.c's game state and calls: the current music, the field, the
 * script variables and the music instance's pitch and tempo. */
s32 currentlyPlayingMusic;
s32 fieldMapNumber;
static int scriptVariableReads, musicPitchCalls, musicTempoCalls;
static s32 scriptVariableValue, scriptVariableIndex; /* what getVariable returns, the index it was given */
/* pcFieldMusicStarted's reads: while scriptVariablesSplit is set, variable
 * 0x102 and variable 0 answer apart (anything else a marker); the first reads'
 * indices are kept in order. The pitch and tempo calls keep their arguments. */
static int scriptVariablesSplit;
static s32 scriptVariable102, scriptVariable0;
static s32 scriptVariableIndices[4];
typedef struct {
    SoundInstance* inst;
    s32 value, dur;
    int order; /* 1: the first of the pitch and tempo calls */
} MusicCall;
static MusicCall musicPitch, musicTempo;
static int musicCallOrder;
s32 getVariable(s32 varIndex) {
    if (scriptVariableReads < 4) scriptVariableIndices[scriptVariableReads] = varIndex;
    scriptVariableIndex = varIndex; ++scriptVariableReads;
    if (!scriptVariablesSplit) return scriptVariableValue;
    return varIndex == 0x102 ? scriptVariable102 : varIndex == 0 ? scriptVariable0 : 0x5A5A5A5A;
}
void setMusicInstancePitch(SoundInstance* inst, s32 val, s32 dur) {
    musicPitch = (MusicCall){inst, val, dur, ++musicCallOrder};
    ++musicPitchCalls;
}
void setMusicInstanceTempo(SoundInstance* inst, s32 tempo, s32 dur) {
    musicTempo = (MusicCall){inst, tempo, dur, ++musicCallOrder};
    ++musicTempoCalls;
}

/* Field 87's inn routine as scriptfix.c documents it: OP_PLAY_MUSIC 0D, OPX_A2,
 * OP_WAIT 0A, OP_START_FADE_TO_BLACK 3C, OP_WAIT 46, OP_RESTORE_HP,
 * OP_RESTORE_MP, OP_WAIT 1E, OP_START_FADE_IN 3C, OP_WAIT 46,
 * OP_SHOW_DIALOG_WINDOW_MODE0 0E, OP_WAIT_DIALOG, OP_WAIT 0A,
 * OP_DISABLE_RANDOM_BATTLES. Synthetic: no script from the disc. */
static const u8 innRoutine[] = {
    0x75, 0x0D, 0x80, 0xFE, 0xA2, 0x26, 0x0A, 0x80, 0xB4, 0x3C, 0x80, 0x26, 0x46, 0x80, 0x79, 0x7A, 0x26,
    0x1E, 0x80, 0xB3, 0x3C, 0x80, 0x26, 0x46, 0x80, 0xD2, 0x0E, 0x00, 0x10, 0x9C, 0x26, 0x0A, 0x80, 0x14,
};
#define INN_LAST_WAIT 30 /* the OP_WAIT 0A after the morning line */
#define INN_SCRIPT 96

/* A filler script around the routine; none of its bytes are 0x75. */
static void innScript(u8* code, int at) {
    for (int i = 0; i < INN_SCRIPT; ++i) code[i] = (u8)(0x30 + i % 0x40);
    if (at >= 0) memcpy(code + at, innRoutine, sizeof(innRoutine));
}

/* Runs the fix and checks the whole buffer against the expected one, and that
 * the music state and the stubs saw nothing else. */
static int innRun(int field, s32 music, u8* code, int size, const u8* expected) {
    u8 guard[INN_SCRIPT + 8];
    memcpy(guard, code, INN_SCRIPT + 8);
    currentlyPlayingMusic = music;
    scriptVariableReads = musicPitchCalls = musicTempoCalls = 0;
    pcFieldScriptFixes(field, code, size);
    CHECK(!memcmp(code, expected, size));
    CHECK(!memcmp(code + size, guard + size, INN_SCRIPT + 8 - size)); /* past size: untouched */
    CHECK(currentlyPlayingMusic == music);
    CHECK(scriptVariableReads == 0 && musicPitchCalls == 0 && musicTempoCalls == 0);
    return 0;
}
#define INN_RUN(...) do { if (innRun(__VA_ARGS__)) return 1; } while (0)

static int testLahanDoorway(void) {
    sFieldScriptEntity visitor = {0};
    const u16 entrance[] = {0x305, 0x308, 0x311};
    const s32 previous = fieldMapNumber;
    fieldMapNumber = 13;
    visitor.mCC_scriptPC = entrance[0];
    visitor.m20_position.vx = 268 << 16;
    CHECK(testSetEnv("XG_ORIGINAL_BUG_FIXES", "off") == 0);
    CHECK(!pcFieldDoorwayHidden(11, &visitor));
    CHECK(testSetEnv("XG_ORIGINAL_BUG_FIXES", "on") == 0);
    for (size_t i = 0; i < sizeof(entrance) / sizeof(entrance[0]); ++i) {
        visitor.mCC_scriptPC = entrance[i];
        CHECK(pcFieldDoorwayHidden(11, &visitor));
    }
    CHECK(!pcFieldDoorwayHidden(12, &visitor));
    fieldMapNumber = 14;
    CHECK(!pcFieldDoorwayHidden(11, &visitor));
    fieldMapNumber = 13;
    visitor.mCC_scriptPC = 0x318; /* dialogue */
    CHECK(!pcFieldDoorwayHidden(11, &visitor));
    visitor.mCC_scriptPC = 0x311;
    visitor.m20_position.vx = 220 << 16;
    visitor.m20_position.vz = 5 << 16;
    CHECK(!pcFieldDoorwayHidden(11, &visitor));
    visitor.m20_position.vz = 1 << 16;
    CHECK(pcFieldDoorwayHidden(11, &visitor));
    visitor.m20_position.vx = 210 << 16;
    CHECK(!pcFieldDoorwayHidden(11, &visitor));
    visitor.m20_position.vx = 117 << 16;
    CHECK(!pcFieldDoorwayHidden(11, &visitor));
    fieldMapNumber = previous;
    return 0;
}

/* Field 87: the inn's last OP_WAIT 0A becomes OP_PLAY_MUSIC of the music that
 * played as the field loaded, only with the routine's bytes found whole. */
static int testNisanInn(void) {
    static const s32 musics[] = {0, 0x26, 0xEF, 0xF0, 0xFF, -1, 0x100};
    static const int places[] = {0, 40, INN_SCRIPT - (int)sizeof(innRoutine)};
    u8 code[INN_SCRIPT + 8], expected[INN_SCRIPT + 8];
    for (int enabled = 0; enabled < 2; ++enabled) {
        testSetEnv("XG_ORIGINAL_BUG_FIXES", enabled ? "on" : "off");
        for (int m = 0; m < (int)(sizeof(musics) / sizeof(musics[0])); ++m)
        for (int p = 0; p < 3; ++p) {
            s32 music = musics[m];
            int at = places[p];
            int fixes = enabled && music >= 0 && music < 0xF0;
            /* The routine whole: the one edit, three bytes, when on. */
            memset(code, 0xEE, sizeof(code));
            innScript(code, at);
            memcpy(expected, code, sizeof(expected));
            if (fixes) {
                expected[at + INN_LAST_WAIT] = 0x75;
                expected[at + INN_LAST_WAIT + 1] = (u8)music;
                expected[at + INN_LAST_WAIT + 2] = 0x80;
            }
            INN_RUN(87, music, code, INN_SCRIPT, expected);
            /* Fixed once, the routine no longer matches: a second pass keeps it. */
            memcpy(expected, code, sizeof(expected));
            INN_RUN(87, music, code, INN_SCRIPT, expected);
            /* Another field with the same bytes: nothing. */
            static const int fields[] = {0, 86, 88, 93, 50, 213, 282, 326};
            for (int f = 0; f < (int)(sizeof(fields) / sizeof(fields[0])); ++f) {
                memset(code, 0xEE, sizeof(code));
                innScript(code, at);
                memcpy(expected, code, sizeof(expected));
                INN_RUN(fields[f], music, code, INN_SCRIPT, expected);
            }
            /* Any one byte of the routine different: nothing. */
            for (int k = 0; k < (int)sizeof(innRoutine); ++k) {
                memset(code, 0xEE, sizeof(code));
                innScript(code, at);
                code[at + k] ^= 0x01;
                memcpy(expected, code, sizeof(expected));
                INN_RUN(87, music, code, INN_SCRIPT, expected);
            }
            /* The routine cut short by the script's end: nothing, and nothing
             * written past the size given. */
            for (int cut = 1; cut <= (int)sizeof(innRoutine); ++cut) {
                memset(code, 0xEE, sizeof(code));
                innScript(code, at);
                memcpy(expected, code, sizeof(expected));
                INN_RUN(87, music, code, at + (int)sizeof(innRoutine) - cut, expected);
            }
        }
        /* No routine at all, and an empty script. */
        memset(code, 0xEE, sizeof(code));
        innScript(code, -1);
        memcpy(expected, code, sizeof(expected));
        INN_RUN(87, 0x26, code, INN_SCRIPT, expected);
        INN_RUN(87, 0x26, code, 0, expected);
        /* Two copies: the first one found is the one edited. */
        memset(code, 0xEE, sizeof(code));
        innScript(code, 0);
        memcpy(code + 48, innRoutine, sizeof(innRoutine));
        memcpy(expected, code, sizeof(expected));
        if (enabled) {
            expected[INN_LAST_WAIT] = 0x75; expected[INN_LAST_WAIT + 1] = 0x26;
            expected[INN_LAST_WAIT + 2] = 0x80;
        }
        INN_RUN(87, 0x26, code, INN_SCRIPT, expected);
    }
    return 0;
}

/* Field 85's shopkeeper late in the story as scriptfix.c documents it:
 * OP_JUMP_IF variable 0x102 >= 0x42 (else 0x01FF), OP_FB variable 2 bit 0
 * (clear: 0x01F7, the greeting and the late shops), OP_JUMP 0x0214 (the early
 * shops' question). Synthetic: no script from the disc. */
static const u8 shopRoutine[] = {
    0x02, 0x02, 0x01, 0x42, 0x00, 0x44, 0xFF, 0x01, 0xFB, 0x20, 0x00, 0xF7, 0x01, 0x01, 0x14, 0x02,
};
#define SHOP_TEST 8 /* the OP_FB */

/* The inn's filler script (no 0x02 or 0xFB byte in it) around the routine. */
static void shopScript(u8* code, int at) {
    memset(code, 0xEE, INN_SCRIPT + 8);
    innScript(code, -1);
    if (at >= 0) memcpy(code + at, shopRoutine, sizeof(shopRoutine));
}

/* The routine fixed at `at`: the OP_FB's five bytes start with OP_JUMP 0x01F7
 * (its own clear-bit target); the last two bytes and everything else stay. */
static void shopFixed(u8* expected, int at) {
    expected[at + SHOP_TEST] = 0x01;
    expected[at + SHOP_TEST + 1] = 0xF7;
    expected[at + SHOP_TEST + 2] = 0x01;
}

/* Field 85: the entrance test becomes OP_JUMP to the walk-in path, only with
 * the routine's bytes found whole and the option on. */
static int testNisanShop(void) {
    static const int places[] = {0, 40, INN_SCRIPT - (int)sizeof(shopRoutine)};
    static const int fields[] = {0, 84, 86, 87, 93, 474, 50, 213, 282, 326};
    u8 code[INN_SCRIPT + 8], expected[INN_SCRIPT + 8];
    for (int enabled = 0; enabled < 2; ++enabled) {
        testSetEnv("XG_ORIGINAL_BUG_FIXES", enabled ? "on" : "off");
        for (int p = 0; p < (int)(sizeof(places) / sizeof(places[0])); ++p) {
            int at = places[p];
            /* The routine whole: three bytes change when on, none when off. */
            shopScript(code, at);
            memcpy(expected, code, sizeof(expected));
            if (enabled) shopFixed(expected, at);
            INN_RUN(85, 0x26, code, INN_SCRIPT, expected);
            if (enabled) {
                CHECK(code[at + SHOP_TEST] == 0x01 && code[at + SHOP_TEST + 1] == 0xF7 &&
                      code[at + SHOP_TEST + 2] == 0x01);
                CHECK(!memcmp(code + at, shopRoutine, SHOP_TEST)); /* the story test stays */
                CHECK(!memcmp(code + at + SHOP_TEST + 3, shopRoutine + SHOP_TEST + 3,
                              sizeof(shopRoutine) - SHOP_TEST - 3));
            }
            /* Fixed once, the routine no longer matches: a second pass keeps it. */
            memcpy(expected, code, sizeof(expected));
            INN_RUN(85, 0x26, code, INN_SCRIPT, expected);
            /* Another field with the same bytes: nothing. */
            for (int f = 0; f < (int)(sizeof(fields) / sizeof(fields[0])); ++f) {
                shopScript(code, at);
                memcpy(expected, code, sizeof(expected));
                INN_RUN(fields[f], 0x26, code, INN_SCRIPT, expected);
            }
            /* Any one byte of the routine different: nothing. */
            for (int k = 0; k < (int)sizeof(shopRoutine); ++k) {
                shopScript(code, at);
                code[at + k] ^= 0x01;
                memcpy(expected, code, sizeof(expected));
                INN_RUN(85, 0x26, code, INN_SCRIPT, expected);
            }
            /* The routine cut short by the script's end: nothing, and nothing
             * written past the size given. */
            for (int cut = 1; cut <= (int)sizeof(shopRoutine); ++cut) {
                shopScript(code, at);
                memcpy(expected, code, sizeof(expected));
                INN_RUN(85, 0x26, code, at + (int)sizeof(shopRoutine) - cut, expected);
            }
        }
        /* No routine at all, and an empty script. */
        shopScript(code, -1);
        memcpy(expected, code, sizeof(expected));
        INN_RUN(85, 0x26, code, INN_SCRIPT, expected);
        INN_RUN(85, 0x26, code, 0, expected);
        /* Two copies: the first one found is the one edited. */
        shopScript(code, 4);
        memcpy(code + 56, shopRoutine, sizeof(shopRoutine));
        memcpy(expected, code, sizeof(expected));
        if (enabled) shopFixed(expected, 4);
        INN_RUN(85, 0x26, code, INN_SCRIPT, expected);
    }
    return 0;
}

/* Field 213's rest after the Baptism as scriptfix.c documents it:
 * OP_FADE_MUSIC 0 over 60, OP_PLAY_MUSIC 0D, OPX_A2, OP_WAIT 240,
 * OP_SET_SCREEN_GEOMETRY; fixed, its first 14 bytes are the bed's
 * OP_PLAY_MUSIC 0D, OPX_A2, OP_WAIT 240, OP_WAIT 90, OP_WAIT 1. Synthetic. */
static const u8 wardRoutine[] = {
    0xFE, 0x0E, 0x00, 0x80, 0x3C, 0x80, 0x75, 0x0D, 0x80, 0xFE, 0xA2, 0x26, 0xF0, 0x80, 0xA0,
};
static const u8 wardRoutineFixed[] = {
    0x75, 0x0D, 0x80, 0xFE, 0xA2, 0x26, 0xF0, 0x80, 0x26, 0x5A, 0x80, 0x26, 0x01, 0x80,
};

/* The inn's filler script (no 0xFE byte in it) around the ward's routine. */
static void wardScript(u8* code, int at) {
    memset(code, 0xEE, INN_SCRIPT + 8);
    innScript(code, -1);
    if (at >= 0) memcpy(code + at, wardRoutine, sizeof(wardRoutine));
}

/* Field 213: the fade and the one OP_WAIT 240 become the bed's 14 bytes, only
 * with the routine's 15 bytes found whole; the last one stays. */
static int testWardRest(void) {
    /* Not 0x19: field 282 reads the game's progress with Emeralda's theme. */
    static const s32 musics[] = {0x0D, 0x26, 0x47, 0xFF, -1};
    static const int places[] = {0, 40, INN_SCRIPT - (int)sizeof(wardRoutine)};
    u8 code[INN_SCRIPT + 8], expected[INN_SCRIPT + 8];
    for (int enabled = 0; enabled < 2; ++enabled) {
        testSetEnv("XG_ORIGINAL_BUG_FIXES", enabled ? "on" : "off");
        for (int m = 0; m < (int)(sizeof(musics) / sizeof(musics[0])); ++m)
        for (int p = 0; p < 3; ++p) {
            s32 music = musics[m];
            int at = places[p];
            /* The routine whole: its first 14 bytes replaced when on. */
            wardScript(code, at);
            memcpy(expected, code, sizeof(expected));
            if (enabled) {
                memcpy(expected + at, wardRoutineFixed, sizeof(wardRoutineFixed));
                CHECK(expected[at + 14] == 0xA0);
            }
            INN_RUN(213, music, code, INN_SCRIPT, expected);
            /* Fixed once, the routine no longer matches: a second pass keeps it. */
            memcpy(expected, code, sizeof(expected));
            INN_RUN(213, music, code, INN_SCRIPT, expected);
            /* Another field with the same bytes: nothing. */
            static const int fields[] = {0, 212, 214, 87, 50, 282, 326, 213 + 0x1000};
            for (int f = 0; f < (int)(sizeof(fields) / sizeof(fields[0])); ++f) {
                wardScript(code, at);
                memcpy(expected, code, sizeof(expected));
                INN_RUN(fields[f], music, code, INN_SCRIPT, expected);
            }
            /* Any one byte of the routine different (the kept last one too): nothing. */
            for (int k = 0; k < (int)sizeof(wardRoutine); ++k) {
                wardScript(code, at);
                code[at + k] ^= 0x01;
                memcpy(expected, code, sizeof(expected));
                INN_RUN(213, music, code, INN_SCRIPT, expected);
            }
            /* The routine cut short by the script's end: nothing, and nothing
             * written past the size given. */
            for (int cut = 1; cut <= (int)sizeof(wardRoutine); ++cut) {
                wardScript(code, at);
                memcpy(expected, code, sizeof(expected));
                INN_RUN(213, music, code, at + (int)sizeof(wardRoutine) - cut, expected);
            }
        }
        /* No routine at all, and an empty script. */
        wardScript(code, -1);
        memcpy(expected, code, sizeof(expected));
        INN_RUN(213, 0x0D, code, INN_SCRIPT, expected);
        INN_RUN(213, 0x0D, code, 0, expected);
        /* Only the 14 bytes that are rewritten, without the last: nothing. */
        wardScript(code, 40);
        code[40 + 14] = 0x30;
        memcpy(expected, code, sizeof(expected));
        INN_RUN(213, 0x0D, code, INN_SCRIPT, expected);
        /* A partial copy before a whole one: the whole one is edited. */
        wardScript(code, 30);
        memcpy(code + 10, wardRoutine, 14);
        memcpy(expected, code, sizeof(expected));
        if (enabled) memcpy(expected + 30, wardRoutineFixed, sizeof(wardRoutineFixed));
        INN_RUN(213, 0x0D, code, INN_SCRIPT, expected);
        /* Two copies: the first one found is the one edited. */
        wardScript(code, 0);
        memcpy(code + 48, wardRoutine, sizeof(wardRoutine));
        memcpy(expected, code, sizeof(expected));
        if (enabled) memcpy(expected, wardRoutineFixed, sizeof(wardRoutineFixed));
        INN_RUN(213, 0x0D, code, INN_SCRIPT, expected);
        /* Field 87's inn routine in field 213: nothing. */
        innScript(code, 20);
        memcpy(expected, code, sizeof(expected));
        INN_RUN(213, 0x26, code, INN_SCRIPT, expected);
    }
    return 0;
}

/* Field 50's motorcycle trail as scriptfix.c documents it:
 * OP_RUN_ENTITY_SCRIPT_BLOCKING 0A 24, OP_DELETE_ENTITY 0A, OP_DELETE_ENTITY 09,
 * OP_START_FADE_TO_BLACK 15, OP_WAIT 15, OP_START_FADE_IN 15; fixed, the fade
 * and its wait come before the two deletions (same bytes). Synthetic. */
static const u8 soldierRoutine[] = {
    0x09, 0x0A, 0x24, 0x29, 0x0A, 0x29, 0x09, 0xB4, 0x0F, 0x80, 0x26, 0x0F, 0x80, 0xB3, 0x0F, 0x80,
};
static const u8 soldierRoutineFixed[] = {
    0x09, 0x0A, 0x24, 0xB4, 0x0F, 0x80, 0x26, 0x0F, 0x80, 0x29, 0x0A, 0x29, 0x09, 0xB3, 0x0F, 0x80,
};
#define SOLDIER_DELETES 3 /* the two OP_DELETE_ENTITY, 4 bytes */
#define SOLDIER_FADE 7    /* OP_START_FADE_TO_BLACK and OP_WAIT, 6 bytes */

/* The inn's filler script (no 0x09 byte in it) around the trail's routine. */
static void soldierScript(u8* code, int at) {
    memset(code, 0xEE, INN_SCRIPT + 8);
    innScript(code, -1);
    if (at >= 0) memcpy(code + at, soldierRoutine, sizeof(soldierRoutine));
}

/* Field 50: the deletions and the fade swap places, only with the routine's
 * 16 bytes found whole; the blocking call before and the fade-in after stay. */
static int testSoldierFade(void) {
    /* Not 0x19: field 282 reads the game's progress with Emeralda's theme. */
    static const s32 musics[] = {0x0D, 0x26, 0xFF, -1};
    static const int places[] = {0, 40, INN_SCRIPT - (int)sizeof(soldierRoutine)};
    u8 code[INN_SCRIPT + 8], expected[INN_SCRIPT + 8];
    /* The fixed bytes are the routine's own, reordered. */
    CHECK(!memcmp(soldierRoutineFixed, soldierRoutine, SOLDIER_DELETES));
    CHECK(!memcmp(soldierRoutineFixed + SOLDIER_DELETES, soldierRoutine + SOLDIER_FADE, 6));
    CHECK(!memcmp(soldierRoutineFixed + SOLDIER_DELETES + 6, soldierRoutine + SOLDIER_DELETES, 4));
    CHECK(!memcmp(soldierRoutineFixed + 13, soldierRoutine + 13, 3));
    for (int enabled = 0; enabled < 2; ++enabled) {
        testSetEnv("XG_ORIGINAL_BUG_FIXES", enabled ? "on" : "off");
        for (int m = 0; m < (int)(sizeof(musics) / sizeof(musics[0])); ++m)
        for (int p = 0; p < 3; ++p) {
            s32 music = musics[m];
            int at = places[p];
            /* The routine whole: its 16 bytes reordered when on. */
            soldierScript(code, at);
            memcpy(expected, code, sizeof(expected));
            if (enabled) memcpy(expected + at, soldierRoutineFixed, sizeof(soldierRoutineFixed));
            INN_RUN(50, music, code, INN_SCRIPT, expected);
            /* Fixed once, the routine no longer matches: a second pass keeps it. */
            memcpy(expected, code, sizeof(expected));
            INN_RUN(50, music, code, INN_SCRIPT, expected);
            /* Another field with the same bytes: nothing. */
            static const int fields[] = {0, 49, 51, 87, 213, 282, 326, 50 + 0x1000};
            for (int f = 0; f < (int)(sizeof(fields) / sizeof(fields[0])); ++f) {
                soldierScript(code, at);
                memcpy(expected, code, sizeof(expected));
                INN_RUN(fields[f], music, code, INN_SCRIPT, expected);
            }
            /* Any one byte of the routine different: nothing. */
            for (int k = 0; k < (int)sizeof(soldierRoutine); ++k) {
                soldierScript(code, at);
                code[at + k] ^= 0x01;
                memcpy(expected, code, sizeof(expected));
                INN_RUN(50, music, code, INN_SCRIPT, expected);
            }
            /* The routine cut short by the script's end: nothing, and nothing
             * written past the size given. */
            for (int cut = 1; cut <= (int)sizeof(soldierRoutine); ++cut) {
                soldierScript(code, at);
                memcpy(expected, code, sizeof(expected));
                INN_RUN(50, music, code, at + (int)sizeof(soldierRoutine) - cut, expected);
            }
        }
        /* No routine at all, and an empty script. */
        soldierScript(code, -1);
        memcpy(expected, code, sizeof(expected));
        INN_RUN(50, 0x26, code, INN_SCRIPT, expected);
        INN_RUN(50, 0x26, code, 0, expected);
        /* Already in the fixed order: nothing. */
        soldierScript(code, -1);
        memcpy(code + 40, soldierRoutineFixed, sizeof(soldierRoutineFixed));
        memcpy(expected, code, sizeof(expected));
        INN_RUN(50, 0x26, code, INN_SCRIPT, expected);
        /* Without the fade-in after: nothing. */
        soldierScript(code, 40);
        code[40 + 13] = 0x30;
        memcpy(expected, code, sizeof(expected));
        INN_RUN(50, 0x26, code, INN_SCRIPT, expected);
        /* A partial copy before a whole one: the whole one is edited. */
        soldierScript(code, 30);
        memcpy(code + 10, soldierRoutine, 13);
        memcpy(expected, code, sizeof(expected));
        if (enabled) memcpy(expected + 30, soldierRoutineFixed, sizeof(soldierRoutineFixed));
        INN_RUN(50, 0x26, code, INN_SCRIPT, expected);
        /* Two copies: the first one found is the one edited. */
        soldierScript(code, 0);
        memcpy(code + 48, soldierRoutine, sizeof(soldierRoutine));
        memcpy(expected, code, sizeof(expected));
        if (enabled) memcpy(expected, soldierRoutineFixed, sizeof(soldierRoutineFixed));
        INN_RUN(50, 0x26, code, INN_SCRIPT, expected);
        /* Fields 87's and 213's routines in field 50: nothing. */
        innScript(code, 20);
        memcpy(code + 60, wardRoutine, sizeof(wardRoutine));
        memcpy(expected, code, sizeof(expected));
        INN_RUN(50, 0x26, code, INN_SCRIPT, expected);
    }
    return 0;
}

/* Field 326's script start as scriptfix.c documents it: byte 0 the entrance
 * table's 0xFF, bytes 1-6 entrance 0's position, walkmesh and camera facing,
 * byte 7 its party facing (0xFF: from field variable 6). Synthetic. */
static const u8 orphanageStart[] = {0xFF, 0xFB, 0xFF, 0xFA, 0xFA, 0x00, 0xFF, 0xFF};
#define ORPHANAGE_PARTY_FACING 7

/* The inn's filler script (no 0xFF byte in it) after the orphanage's start;
 * at < 0: the filler alone. */
static void orphanageScript(u8* code, int at) {
    memset(code, 0xEE, INN_SCRIPT + 8);
    innScript(code, -1);
    if (at >= 0) memcpy(code + at, orphanageStart, sizeof(orphanageStart));
}

/* Field 326: entrance 0's party facing becomes 0 (up-screen), only with the
 * script's first 8 bytes the documented ones and the script longer than them. */
static int testOrphanageFacing(void) {
    /* Not 0x19: field 282 reads the game's progress with Emeralda's theme. */
    static const s32 musics[] = {0x0D, 0x26, 0xFF, -1};
    u8 code[INN_SCRIPT + 8], expected[INN_SCRIPT + 8];
    for (int enabled = 0; enabled < 2; ++enabled) {
        testSetEnv("XG_ORIGINAL_BUG_FIXES", enabled ? "on" : "off");
        for (int m = 0; m < (int)(sizeof(musics) / sizeof(musics[0])); ++m) {
            s32 music = musics[m];
            /* The start whole: the one facing byte, when on. */
            orphanageScript(code, 0);
            memcpy(expected, code, sizeof(expected));
            if (enabled) expected[ORPHANAGE_PARTY_FACING] = 0x00;
            INN_RUN(326, music, code, INN_SCRIPT, expected);
            /* Fixed once (facing 0), the start no longer matches: a second pass keeps it. */
            memcpy(expected, code, sizeof(expected));
            INN_RUN(326, music, code, INN_SCRIPT, expected);
            /* Another field with the same bytes (302 walks in to entrance 0 too): nothing. */
            static const int fields[] = {0, 325, 327, 302, 87, 213, 50, 282, 326 + 0x1000};
            for (int f = 0; f < (int)(sizeof(fields) / sizeof(fields[0])); ++f) {
                orphanageScript(code, 0);
                memcpy(expected, code, sizeof(expected));
                INN_RUN(fields[f], music, code, INN_SCRIPT, expected);
            }
            /* Any one byte of the start different (the facing byte too): nothing. */
            for (int k = 0; k < (int)sizeof(orphanageStart); ++k) {
                orphanageScript(code, 0);
                code[k] ^= 0x01;
                memcpy(expected, code, sizeof(expected));
                INN_RUN(326, music, code, INN_SCRIPT, expected);
            }
            /* The start found later in the script: not the entrance table, nothing. */
            for (int at = 1; at <= INN_SCRIPT - (int)sizeof(orphanageStart); at += 13) {
                orphanageScript(code, at);
                memcpy(expected, code, sizeof(expected));
                INN_RUN(326, music, code, INN_SCRIPT, expected);
            }
            /* The script's size: up to the start's 8 bytes nothing (the whole
             * start of a script of 8 bytes too), from 9 the edit; nothing
             * written past the size given. */
            for (int size = 0; size <= 16; ++size) {
                orphanageScript(code, 0);
                memcpy(expected, code, sizeof(expected));
                if (enabled && size > (int)sizeof(orphanageStart)) expected[ORPHANAGE_PARTY_FACING] = 0x00;
                INN_RUN(326, music, code, size, expected);
            }
        }
        /* No start at all, and an empty script. */
        orphanageScript(code, -1);
        memcpy(expected, code, sizeof(expected));
        INN_RUN(326, 0x26, code, INN_SCRIPT, expected);
        INN_RUN(326, 0x26, code, 0, expected);
        /* Already facing up-screen: nothing. */
        orphanageScript(code, 0);
        code[ORPHANAGE_PARTY_FACING] = 0x00;
        memcpy(expected, code, sizeof(expected));
        INN_RUN(326, 0x26, code, INN_SCRIPT, expected);
        /* A second copy later: only the script's first one is edited. */
        orphanageScript(code, 0);
        memcpy(code + 48, orphanageStart, sizeof(orphanageStart));
        memcpy(expected, code, sizeof(expected));
        if (enabled) expected[ORPHANAGE_PARTY_FACING] = 0x00;
        INN_RUN(326, 0x26, code, INN_SCRIPT, expected);
        /* Fields 87's, 213's and 50's routines after the start in field 326:
         * the facing byte only, the routines untouched. */
        orphanageScript(code, 0);
        memcpy(code + 10, innRoutine, sizeof(innRoutine));
        memcpy(code + 50, wardRoutine, sizeof(wardRoutine));
        memcpy(code + 70, soldierRoutine, sizeof(soldierRoutine));
        memcpy(expected, code, sizeof(expected));
        if (enabled) expected[ORPHANAGE_PARTY_FACING] = 0x00;
        INN_RUN(326, 0x26, code, INN_SCRIPT, expected);
    }
    return 0;
}

/* Field 282's cue after Emeralda's laugh as scriptfix.c documents it:
 * OP_WAIT 6, OP_PLAY_MUSIC 19, OP_SHOW_DIALOG_WINDOW_MODE0 1E. Synthetic. */
static const u8 emeraldaCue[] = {0x26, 0x06, 0x80, 0x75, 0x19, 0x80, 0xD2, 0x1E, 0x00, 0x11};
#define EMERALDA_THEME 0x19
#define EMERALDA_PROGRESS 207

/* The inn's filler script (no 0x26 byte in it) around the cue. */
static void emeraldaScript(u8* code, int at) {
    memset(code, 0xEE, INN_SCRIPT + 8);
    innScript(code, -1);
    if (at >= 0) memcpy(code + at, emeraldaCue, sizeof(emeraldaCue));
}

/* Runs the fix with the game's progress (variable 0) at progress: the script
 * is never written (nor past size), the current music ends as after, the
 * progress read reads times (variable 0 only) and the pitch and tempo stay. */
static int emeraldaRun(int field, s32 music, s32 progress, u8* code, int size, s32 after, int reads) {
    u8 before[INN_SCRIPT + 8];
    memcpy(before, code, sizeof(before));
    currentlyPlayingMusic = music;
    scriptVariableValue = progress;
    scriptVariableIndex = -1;
    scriptVariableReads = musicPitchCalls = musicTempoCalls = 0;
    pcFieldScriptFixes(field, code, size);
    CHECK(!memcmp(code, before, sizeof(before)));
    CHECK(currentlyPlayingMusic == after);
    CHECK(scriptVariableReads == reads);
    CHECK(scriptVariableIndex == (reads ? 0 : -1));
    CHECK(musicPitchCalls == 0 && musicTempoCalls == 0);
    scriptVariableValue = 0;
    return 0;
}
#define EMERALDA_RUN(...) do { if (emeraldaRun(__VA_ARGS__)) return 1; } while (0)

/* Field 282: with Emeralda's theme current, progress 207 and the cue in the
 * script, the current music becomes 0xFF; the script stays as it is. The
 * checks run in the hook's order: the field, the music, then the progress
 * (read only past the first two), then the cue. */
static int testEmeraldaTheme(void) {
    static const int places[] = {0, 40, INN_SCRIPT - (int)sizeof(emeraldaCue)};
    static const s32 musics[] = {0, 0x18, 0x1A, 0x1E, 0x0D, 0xF0, 0xFF, -1, 0x119, -0xE7};
    static const s32 progresses[] = {0, 206, 208, 0xCF + 0x100, 0x10000 + 207, -1, -207};
    static const int fields[] = {0, 281, 283, 505, 87, 213, 50, 326, 282 + 0x1000};
    u8 code[INN_SCRIPT + 8];
    for (int enabled = 0; enabled < 2; ++enabled) {
        testSetEnv("XG_ORIGINAL_BUG_FIXES", enabled ? "on" : "off");
        int reads = enabled; /* off: the hook returns before any guard */
        s32 fixed = enabled ? 0xFF : EMERALDA_THEME;
        for (int p = 0; p < 3; ++p) {
            int at = places[p];
            /* The cue whole: the theme forgotten when on. */
            emeraldaScript(code, at);
            EMERALDA_RUN(282, EMERALDA_THEME, EMERALDA_PROGRESS, code, INN_SCRIPT, fixed, reads);
            /* Forgotten once, 0xFF is not the theme: a second pass keeps it, no read. */
            EMERALDA_RUN(282, 0xFF, EMERALDA_PROGRESS, code, INN_SCRIPT, 0xFF, 0);
            /* The script ending right after the cue: the same. */
            EMERALDA_RUN(282, EMERALDA_THEME, EMERALDA_PROGRESS, code, at + (int)sizeof(emeraldaCue), fixed, reads);
            /* Another field with the same bytes and state: nothing, no read. */
            for (int f = 0; f < (int)(sizeof(fields) / sizeof(fields[0])); ++f)
                EMERALDA_RUN(fields[f], EMERALDA_THEME, EMERALDA_PROGRESS, code, INN_SCRIPT, EMERALDA_THEME, 0);
            /* Another current music (out of range too): nothing, no read. */
            for (int m = 0; m < (int)(sizeof(musics) / sizeof(musics[0])); ++m)
                EMERALDA_RUN(282, musics[m], EMERALDA_PROGRESS, code, INN_SCRIPT, musics[m], 0);
            /* Another progress: nothing, after the one read when on. */
            for (int g = 0; g < (int)(sizeof(progresses) / sizeof(progresses[0])); ++g)
                EMERALDA_RUN(282, EMERALDA_THEME, progresses[g], code, INN_SCRIPT, EMERALDA_THEME, reads);
            /* Any one byte of the cue different: nothing, after the read. */
            for (int k = 0; k < (int)sizeof(emeraldaCue); ++k) {
                emeraldaScript(code, at);
                code[at + k] ^= 0x01;
                EMERALDA_RUN(282, EMERALDA_THEME, EMERALDA_PROGRESS, code, INN_SCRIPT, EMERALDA_THEME, reads);
            }
            /* The cue cut short by the script's end: nothing, after the read. */
            for (int cut = 1; cut <= (int)sizeof(emeraldaCue); ++cut) {
                emeraldaScript(code, at);
                EMERALDA_RUN(282, EMERALDA_THEME, EMERALDA_PROGRESS, code, at + (int)sizeof(emeraldaCue) - cut,
                             EMERALDA_THEME, reads);
            }
        }
        /* No cue at all, and an empty script. */
        emeraldaScript(code, -1);
        EMERALDA_RUN(282, EMERALDA_THEME, EMERALDA_PROGRESS, code, INN_SCRIPT, EMERALDA_THEME, reads);
        EMERALDA_RUN(282, EMERALDA_THEME, EMERALDA_PROGRESS, code, 0, EMERALDA_THEME, reads);
        /* OP_PLAY_MUSIC 19 alone, without the laugh's wait or the dialog: nothing. */
        emeraldaScript(code, -1);
        memcpy(code + 40, emeraldaCue + 3, 3);
        EMERALDA_RUN(282, EMERALDA_THEME, EMERALDA_PROGRESS, code, INN_SCRIPT, EMERALDA_THEME, reads);
        /* A partial copy before a whole one, and two copies: forgotten once. */
        emeraldaScript(code, 30);
        memcpy(code + 10, emeraldaCue, 9);
        EMERALDA_RUN(282, EMERALDA_THEME, EMERALDA_PROGRESS, code, INN_SCRIPT, fixed, reads);
        emeraldaScript(code, 0);
        memcpy(code + 48, emeraldaCue, sizeof(emeraldaCue));
        EMERALDA_RUN(282, EMERALDA_THEME, EMERALDA_PROGRESS, code, INN_SCRIPT, fixed, reads);
        /* Fields 326's, 87's, 213's and 50's bytes around the cue in field 282:
         * the music only, the script untouched. */
        orphanageScript(code, 0);
        memcpy(code + 10, innRoutine, sizeof(innRoutine));
        memcpy(code + 50, wardRoutine, sizeof(wardRoutine));
        memcpy(code + 70, soldierRoutine, sizeof(soldierRoutine));
        memcpy(code + 86, emeraldaCue, sizeof(emeraldaCue));
        EMERALDA_RUN(282, EMERALDA_THEME, EMERALDA_PROGRESS, code, INN_SCRIPT, fixed, reads);
        /* The same without the cue: nothing, after the read. */
        code[86] = 0x30;
        EMERALDA_RUN(282, EMERALDA_THEME, EMERALDA_PROGRESS, code, INN_SCRIPT, EMERALDA_THEME, reads);
    }
    return 0;
}

/* Nisan late in the story as scriptfix.c's pcFieldMusicStarted reads it: Elly's
 * theme (0x1E) started in fields 85-100, 474 or 493 (the field number's low 12
 * bits) with variable 0x102 at 0x42 or more and progress (variable 0) above 207
 * gets pitch 1 and tempo 0x1C0, both at once (duration 0). */
#define ELLY_THEME 0x1E
#define ELLY_PITCH 1
#define ELLY_TEMPO 0x1C0
static SoundInstance ellyInstance, otherInstance;

/* Runs the hook in field with the two variables: reads is how many variables
 * it reads (0x102, then 0), applies whether pitch and tempo go to instance.
 * Nothing else changes: the current music, the field, the instances' bytes. */
static int ellyRun(s32 field, s32 music, void* instance, s32 var102, s32 progress, int reads, int applies) {
    static const MusicCall none = {NULL, -1, -1, 0};
    SoundInstance ellyBefore = ellyInstance, otherBefore = otherInstance;
    fieldMapNumber = field;
    currentlyPlayingMusic = 0x33;
    scriptVariablesSplit = 1;
    scriptVariable102 = var102;
    scriptVariable0 = progress;
    scriptVariableValue = 0x77;
    scriptVariableIndex = -1;
    for (int i = 0; i < 4; ++i) scriptVariableIndices[i] = -1;
    scriptVariableReads = musicPitchCalls = musicTempoCalls = musicCallOrder = 0;
    musicPitch = musicTempo = none;
    pcFieldMusicStarted(music, instance);
    CHECK(scriptVariableReads == reads);
    CHECK(scriptVariableIndices[0] == (reads >= 1 ? 0x102 : -1));
    CHECK(scriptVariableIndices[1] == (reads >= 2 ? 0 : -1));
    CHECK(scriptVariableIndices[2] == -1);
    CHECK(musicPitchCalls == applies && musicTempoCalls == applies);
    if (applies) {
        CHECK(musicPitch.inst == instance && musicPitch.value == ELLY_PITCH && musicPitch.dur == 0);
        CHECK(musicTempo.inst == instance && musicTempo.value == ELLY_TEMPO && musicTempo.dur == 0);
        CHECK(musicPitch.order == 1 && musicTempo.order == 2);
    } else {
        CHECK(musicPitch.inst == NULL && musicPitch.value == -1 && musicPitch.dur == -1 && musicPitch.order == 0);
        CHECK(musicTempo.inst == NULL && musicTempo.value == -1 && musicTempo.dur == -1 && musicTempo.order == 0);
    }
    CHECK(fieldMapNumber == field && currentlyPlayingMusic == 0x33 && scriptVariableValue == 0x77);
    CHECK(!memcmp(&ellyInstance, &ellyBefore, sizeof(ellyBefore)));
    CHECK(!memcmp(&otherInstance, &otherBefore, sizeof(otherBefore)));
    scriptVariablesSplit = 0;
    return 0;
}
#define ELLY_RUN(...) do { if (ellyRun(__VA_ARGS__)) return 1; } while (0)

/* The checks run in the hook's order: the option and the instance, the music,
 * the field (no read before these), variable 0x102, then the progress. */
static int ellyThemeRuns(void) {
    static const s32 nisan[] = {85, 86, 87, 90, 93, 94, 99, 100, 474, 493, 0x1000 + 93, 0xF000 + 474, 0x7000 + 85};
    static const s32 fields[] = {0, 84, 101, 473, 475, 492, 494, 282, 213, 50, 326, 505, 0xFFF, 0x100 + 93,
                                 0x1000 + 84, 0x1000 + 101, 0x2000 + 494, -1};
    static const s32 musics[] = {0, 0x1D, 0x1F, 0x0D, 0x19, 0x26, 0xF0, 0xFF, -1, 0x11E, 0x1001E, -ELLY_THEME};
    static const s32 lates[] = {0x42, 0x43, 0xFF, 0x7FFFFFFF};
    static const s32 earlies[] = {0x41, 0x40, 0, -1, -0x42, -0x7FFFFFFF - 1};
    static const s32 afters[] = {208, 209, 0x10000, 0x7FFFFFFF};
    static const s32 befores[] = {207, 206, 0, -1, -208, -0x7FFFFFFF - 1};
#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))
    SoundInstance* instances[] = {&ellyInstance, &otherInstance};
    for (int enabled = 0; enabled < 2; ++enabled) {
        testSetEnv("XG_ORIGINAL_BUG_FIXES", enabled ? "on" : "off");
        int one = enabled, two = enabled ? 2 : 0; /* off: no read at all */
        for (int i = 0; i < 2; ++i) {
            void* inst = instances[i];
            /* Every Nisan field in the state: the pitch and tempo, when on. */
            for (int f = 0; f < COUNT(nisan); ++f) ELLY_RUN(nisan[f], ELLY_THEME, inst, 0x42, 208, two, enabled);
            /* Variable 0x102 at 0x42 or more and progress above 207: the same. */
            for (int v = 0; v < COUNT(lates); ++v)
                for (int g = 0; g < COUNT(afters); ++g)
                    ELLY_RUN(93, ELLY_THEME, inst, lates[v], afters[g], two, enabled);
            /* Another field: nothing, no read. */
            for (int f = 0; f < COUNT(fields); ++f) ELLY_RUN(fields[f], ELLY_THEME, inst, 0x42, 208, 0, 0);
            /* Another music (out of range too), in Nisan: nothing, no read. */
            for (int m = 0; m < COUNT(musics); ++m) {
                ELLY_RUN(93, musics[m], inst, 0x42, 208, 0, 0);
                ELLY_RUN(474, musics[m], inst, 0x42, 208, 0, 0);
            }
            /* Variable 0x102 below 0x42: nothing, after its read only. */
            for (int v = 0; v < COUNT(earlies); ++v)
                for (int g = 0; g < COUNT(afters); ++g)
                    ELLY_RUN(94, ELLY_THEME, inst, earlies[v], afters[g], one, 0);
            /* Progress 207 or less: nothing, after both reads. */
            for (int v = 0; v < COUNT(lates); ++v)
                for (int g = 0; g < COUNT(befores); ++g)
                    ELLY_RUN(474, ELLY_THEME, inst, lates[v], befores[g], two, 0);
            /* Neither: nothing, after the first read. */
            ELLY_RUN(493, ELLY_THEME, inst, 0x41, 207, one, 0);
        }
        /* No instance: nothing, no read, whatever the state. */
        for (int f = 0; f < COUNT(nisan); ++f) ELLY_RUN(nisan[f], ELLY_THEME, NULL, 0x42, 208, 0, 0);
        ELLY_RUN(93, 0x1D, NULL, 0x42, 208, 0, 0);
        ELLY_RUN(84, ELLY_THEME, NULL, 0x42, 208, 0, 0);
        ELLY_RUN(93, ELLY_THEME, NULL, 0x41, 207, 0, 0);
        /* The field scripts' hook in the same state, over a script without
         * field 87's inn routine: no pitch or tempo, the script kept. */
        fieldMapNumber = 93;
        scriptVariablesSplit = 1;
        scriptVariable102 = 0x42;
        scriptVariable0 = 208;
        scriptVariableReads = musicPitchCalls = musicTempoCalls = 0;
        u8 code[INN_SCRIPT + 8], before[INN_SCRIPT + 8];
        memset(code, 0xEE, sizeof(code));
        innScript(code, -1);
        memcpy(before, code, sizeof(before));
        currentlyPlayingMusic = ELLY_THEME;
        for (int f = 0; f < COUNT(nisan); ++f) pcFieldScriptFixes(nisan[f], code, INN_SCRIPT);
        CHECK(!memcmp(code, before, sizeof(before)) && currentlyPlayingMusic == ELLY_THEME);
        CHECK(scriptVariableReads == 0 && musicPitchCalls == 0 && musicTempoCalls == 0);
        scriptVariablesSplit = 0;
    }
#undef COUNT
    return 0;
}

/* The option, field, music, variables and stubs as they were before, pass or
 * fail, so the order of the tests cannot hide a failure. */
static int testEllyTheme(void) {
    int was = pcGameplayOriginalBugFixes();
    s32 music = currentlyPlayingMusic, field = fieldMapNumber;
    s32 value = scriptVariableValue, index = scriptVariableIndex;
    memset(&ellyInstance, 0xA5, sizeof(ellyInstance));
    memset(&otherInstance, 0x5A, sizeof(otherInstance));
    int failed = ellyThemeRuns();
    testSetEnv("XG_ORIGINAL_BUG_FIXES", was ? "on" : "off");
    currentlyPlayingMusic = music;
    fieldMapNumber = field;
    scriptVariableValue = value;
    scriptVariableIndex = index;
    scriptVariablesSplit = 0;
    scriptVariable102 = scriptVariable0 = 0;
    memset(scriptVariableIndices, 0, sizeof(scriptVariableIndices));
    scriptVariableReads = musicPitchCalls = musicTempoCalls = musicCallOrder = 0;
    memset(&musicPitch, 0, sizeof(musicPitch));
    memset(&musicTempo, 0, sizeof(musicTempo));
    return failed;
}
#endif

#ifndef _WIN32
int testHobDescriptions(const char* scratch);
int testPackFonts(const char* scratch);
int testStringBanks(const char* scratch);
#endif

#ifdef PLATFORM_PC
static int testGearAccessoryDefence(void) {
    MenuGearAccessory acc = {0};
    unsigned char* bytes = (unsigned char*)&acc;
    bytes[0x0C] = 0x34;
    bytes[0x0D] = 0x12;
    bytes[0x0E] = 0x78;
    bytes[0x0F] = 0x56;

    CHECK(pcPwGearArmour(&acc, 0) == 0x1234);
    CHECK(pcPwGearArmour(&acc, 1) == 0x5678);
    return 0;
}

static int testDeathblowerPart(void) {
    static const struct {
        u16 flag;
        u16 firstPrerequisite;
        u16 secondPrerequisite;
        u16 combo;
    } cases[] = {
        {1, 0x1000, 0x800, 0x400},
        {2, 0x200, 0x100, 0x80},
        {4, 0x40, 0x20, 0x10},
    };
    const u16 allPrerequisites = 0x1B60;
    const u16 gearSeed = 0x8001;
    const u8 attackSeed = 7;
    const u8 attackBonus = 0x24;
    MenuGearAccessory acc = {0};

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        GameStateGear gear = {0};
        gear.m48 = gearSeed;
        gear.m55_accessoryBonuses[1] = attackSeed;
        acc.m16_value = (cases[i].flag << 8) | attackBonus;

        u16 abilities = allPrerequisites;
        pcPwDeathblowerPart(&gear, &abilities, &acc);
        CHECK(abilities == (allPrerequisites | cases[i].combo));
        CHECK(gear.m48 == (gearSeed | acc.m16_value));
        CHECK(gear.m55_accessoryBonuses[1] == attackSeed + (u8)acc.m16_value);

        const u16 missingFirst = allPrerequisites & ~cases[i].firstPrerequisite;
        abilities = missingFirst;
        pcPwDeathblowerPart(&gear, &abilities, &acc);
        CHECK(abilities == missingFirst);

        const u16 missingSecond = allPrerequisites & ~cases[i].secondPrerequisite;
        abilities = missingSecond;
        pcPwDeathblowerPart(&gear, &abilities, &acc);
        CHECK(abilities == missingSecond);
    }

    GameStateGear gear = {0};
    u16 abilities = allPrerequisites;
    acc.m16_value = attackBonus;
    pcPwDeathblowerPart(&gear, &abilities, &acc);
    CHECK(abilities == allPrerequisites);
    return 0;
}
#endif

int main(int argc, char** argv) {
    if (argc != 3) return 2;
    char path[1200]; snprintf(path, sizeof(path), "%s/bugfixes.ini", argv[1]);
    testSetEnv("XG_SETTINGS", path);
    testSetEnv("XG_DEUS_CAMERA_FIX", "");
    if (!strcmp(argv[2], "write")) {
        testSetEnv("XG_ORIGINAL_BUG_FIXES", "off");
        pcGameplaySetOriginalBugFixes(1);
        CHECK(pcGameplayOriginalBugFixes());
        /* Simulate a preferences file saved before the switch was retired. */
        settingsSetInt("deus_camera_fix", 0);
        settingsSave();
    } else if (!strcmp(argv[2], "read")) {
        CHECK(pcGameplayOriginalBugFixes());
        CHECK(settingsInt("deus_camera_fix", 1) == 0);
        pcGameplaySetOriginalBugFixes(0);
        CHECK(!pcGameplayOriginalBugFixes());
#ifndef _WIN32
        CHECK(testDeusCamera() == 0);
#endif
    } else {
        CHECK(!pcGameplayOriginalBugFixes());
        testSetEnv("XG_ORIGINAL_BUG_FIXES", "true"); CHECK(pcGameplayOriginalBugFixes());
        testSetEnv("XG_ORIGINAL_BUG_FIXES", "yes"); CHECK(pcGameplayOriginalBugFixes());
        testSetEnv("XG_ORIGINAL_BUG_FIXES", "off"); CHECK(!pcGameplayOriginalBugFixes());
#ifdef PLATFORM_PC
        CHECK(testStatItemCaps() == 0);
#endif
#ifndef _WIN32
        CHECK(testFieldItemHealing(0) == 0);
        CHECK(testSetEnv("XG_ORIGINAL_BUG_FIXES", "on") == 0);
        CHECK(testFieldItemHealing(1) == 0);
        CHECK(testSetEnv("XG_ORIGINAL_BUG_FIXES", "off") == 0);
        CHECK(testHobDescriptions(argv[1]) == 0);
        CHECK(testPackFonts(argv[1]) == 0);
        CHECK(testStringBanks(argv[1]) == 0);
        CHECK(testAccessoryPreview() == 0);
#if !VERSION_JP
        CHECK(testAccessoryBlankConfirm() == 0);
#ifdef PLATFORM_PC
        CHECK(testAccessorySingletonConfirm() == 0);
#endif
#endif
        CHECK(testFrameRepairFuelCost() == 0);
#endif
#ifdef PLATFORM_PC
        CHECK(testGearCostRowDigits() == 0);
#endif
        testSetEnv("XG_ORIGINAL_BUG_FIXES", "invalid"); CHECK(!pcGameplayOriginalBugFixes());
#ifdef PLATFORM_PC
        CHECK(testGearAccessoryDefence() == 0);
        CHECK(testDeathblowerPart() == 0);
#endif
#ifndef _WIN32
        context.m8_gearFrames = &frame; context.mC_gearEngines = engines;
        context.m10_gearArmors = &armor; context.m14_gearAccessories = accessories;
        context.m18_gearWeapons = &weapon;
        frame.m4_hp = 5000; frame.m8_weight = 800; frame.m14_agility = 10;
        frame.m15_etherAmp = 12; frame.m17_response = 20;
        engines[0] = (MenuGearEngine){ .m6_fuel = 1200, .mC_output = 70, .mE_attackMultiplier = 5 };
        engines[1] = (MenuGearEngine){ .m6_fuel = 700, .mC_output = 70, .mE_attackMultiplier = 5 };
        armor.m8_defence = 100; armor.mA_etherDefence = 20; weapon.mE_power = 2;
        for (int i = 1; i < 4; ++i) {
            accessories[i].m1B_etherAmp = i == 1 ? 10 : i == 2 ? 10 : 5;
            accessories[i].mD_defence = i; accessories[i].mE_etherDefence = i + 1;
            accessories[i].m6_weight = 120 * i; accessories[i].m14_response = i;
            accessories[i].m10_terrainAgility[0] = i;
        }
        accessories[2].m15_type = 4; accessories[2].m16_value = 0x8000;
        accessories[2].m1A_resistanceAmount = 3;
        CHECK(testLoadGearWeightAllowance() == 0);
        for (int id = 0; id < 20; ++id) {
            for (int empty = 0; empty < 2; ++empty) {
                memset(&gameState, 0, sizeof(gameState));
                GameStateGear* gear = &gameState.m978_gears[id];
                gameState.m26C_party[0].mA0_gearNum = id;
                gear->m60_hp = 4500; gear->m38_fuel = 800; gear->m75_weightAllowance = 2;
                gear->m54_accessoryEtherAmp = 99; /* discarded by a native Parts visit */
                for (int i = 0; i < 3; ++i) gear->m9_accessorySlots[i] = empty ? 0 : i + 1;
                GameState before = gameState;
                testSetEnv("XG_ORIGINAL_BUG_FIXES", "off");
                applyAllGearPartStats(&context, id); computeGearStatusStats(&context, id);
                CHECK(gear->m54_accessoryEtherAmp == 0);
                CHECK(context.m9C_gearStats.m18_etherAmp == 12);
                GameState native = gameState;
                MenuGearStats nativeStats = context.m9C_gearStats;
                buildSaveGameData(&nativeSave);
                gameState = before;
                testSetEnv("XG_ORIGINAL_BUG_FIXES", "on");
                for (int repeat = 0; repeat < 3; ++repeat) {
                    applyAllGearPartStats(&context, id); computeGearStatusStats(&context, id);
                    CHECK(gear->m54_accessoryEtherAmp == (empty ? 0 : 25));
                    CHECK(context.m9C_gearStats.m18_etherAmp == (empty ? 12 : 37));
                    GameState comparison = gameState;
                    comparison.m978_gears[id].m54_accessoryEtherAmp = 0;
                    CHECK(!memcmp(&comparison, &native, sizeof(native)));
                    MenuGearStats stats = context.m9C_gearStats;
                    stats.m18_etherAmp = 12;
                    CHECK(!memcmp(&stats, &nativeStats, sizeof(stats)));
                }
                /* Derived Ether amp is absent from the original save format. */
                buildSaveGameData(&fixedSave);
                CHECK(!memcmp(&nativeSave, &fixedSave, sizeof(fixedSave)));
                gear->m54_accessoryEtherAmp = 99;
                gear->m60_hp = 0; gear->m38_fuel = 0;
                restoreSaveGameData(&fixedSave, &context);
                CHECK(gear->m54_accessoryEtherAmp == (empty ? 0 : 25));
                CHECK(gear->m60_hp == 4500 && gear->m38_fuel == 800);
                buildSaveGameData(&loadedSave);
                CHECK(!memcmp(&fixedSave, &loadedSave, sizeof(loadedSave)));
                /* Actual battle initialization and Ether damage consume that bonus. */
                for (int enabled = 0; enabled < 2; ++enabled) {
                    testSetEnv("XG_ORIGINAL_BUG_FIXES", enabled ? "on" : "off");
                    applyAllGearPartStats(&context, id);
                    memset(&battleEntities, 0, sizeof(battleEntities));
                    memset(battleCharacters, 0x7f, sizeof(battleCharacters));
                    battleCharacters[0] = 0;
                    battleEntities.m0_entities[0].m0_base = gameState.m26C_party[0];
                    battleEntities.m0_entities[0].mA4_gear = *gear;
                    initPartyBattleStats();
                    int amp = 12 + (enabled && !empty ? 25 : 0);
                    CHECK(battleEntities.m0_entities[0].mA4_gear.m9E_etherAmp == amp);
                    battleGetSlotStatusSub_currentBattleEntity = &battleEntities.m0_entities[0];
                    battleGetSlotStatusSub_currentBattleEntityGear = &battleEntities.m0_entities[0].mA4_gear;
                    battleGetSlotStatusSub_currentBattleEntity->m0_base.m5B_ether = 20;
                    currentEntityBattleStats = &attack;
                    attack.mA_attackFlags = 0x100; attack.m1A_attackFormula = 1;
                    CHECK(computeGearBattleDamageSub1() == amp * 5);
                }
                if (!empty) {
                    gear->m9_accessorySlots[1] = 0;
                    applyAllGearPartStats(&context, id); computeGearStatusStats(&context, id);
                    CHECK(gear->m54_accessoryEtherAmp == 15);
                    CHECK(context.m9C_gearStats.m18_etherAmp == 27);
                }
                /* Removing the accessories and refreshing clears the fixed bonus. */
                memset(gear->m9_accessorySlots, 0, 3);
                applyAllGearPartStats(&context, id); computeGearStatusStats(&context, id);
                CHECK(gear->m54_accessoryEtherAmp == 0 && context.m9C_gearStats.m18_etherAmp == 12);
            }
        }
        {
            const u8 gearId = 2;
            const struct {
                u8 engineId;
                u16 maxFuel;
            } swaps[] = { { 1, 700 }, { 0, 1200 } };
            memset(&gameState, 0, sizeof(gameState));
            GameStateGear* gear = &gameState.m978_gears[gearId];
            gear->m3A_maxFuel = 1200;
            gear->m38_fuel = 900;
            gear->m60_hp = 4500;
            gameState.m1924_gold = 37;

            for (size_t i = 0; i < sizeof(swaps) / sizeof(swaps[0]); ++i) {
                gear->m3_engine = swaps[i].engineId;
                memset(&context.m9C_gearStats, 0, sizeof(context.m9C_gearStats));
                applyAllGearPartStats(&context, gearId);
                computeGearStatusStats(&context, gearId);

                CHECK(gear->m38_fuel == 700);
                CHECK(gear->m3A_maxFuel == swaps[i].maxFuel);
                CHECK(gear->m60_hp == 4500);
                CHECK(gear->m64_maxHp == 5000);
                CHECK(gameState.m1924_gold == 37);
                CHECK(context.m9C_gearStats.m10_fuel == 700);
                CHECK(context.m9C_gearStats.m12_maxFuel == swaps[i].maxFuel);
                CHECK(context.m9C_gearStats.m0_hp == 4500);
                CHECK(context.m9C_gearStats.m4_maxHp == 5000);
            }
        }
        CHECK(testShopAttackPreview() == 0);
        CHECK(testBilly() == 0);
        CHECK(testDeusCamera() == 0);
        CHECK(testShopCursor() == 0);
        CHECK(testGearShopRefuel() == 0);
        CHECK(testGearShopPurchaseGold() == 0);
        CHECK(testGearShopPurchaseStacks() == 0);
        CHECK(testGearShopPurchaseInventory() == 0);
        CHECK(testGearShopPurchaseParts() == 0);
        CHECK(testGearShopNewerPart() == 0);
#ifdef PLATFORM_PC
        CHECK(testMenuGearPartStats() == 0);
        CHECK(testRefreshGearEquipment() == 0);
        CHECK(testGearAccessoryResistances() == 0);
        CHECK(testGearAccessoryAttackBonuses() == 0);
        CHECK(testConsumableQuote() == 0);
        CHECK(testConsumablePurchase() == 0);
        CHECK(testConsumableSales() == 0);
        CHECK(testConsumableSaleGoldCap() == 0);
        CHECK(testEquippedAccessorySale() == 0);
#endif
        CHECK(testPartyCardLabels() == 0);
        CHECK(testFieldSfx() == 0);
        CHECK(testLahanDoorway() == 0);
        CHECK(testNisanInn() == 0);
        CHECK(testNisanShop() == 0);
        CHECK(testWardRest() == 0);
        CHECK(testSoldierFade() == 0);
        CHECK(testOrphanageFacing() == 0);
        CHECK(testEmeraldaTheme() == 0);
        CHECK(testEllyTheme() == 0);
#endif
    }
    printf("original bug fixes %s: %d checks passed\n", argv[2], checks);
    return 0;
}
