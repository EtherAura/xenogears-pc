/* Reward settings, the random/scripted battle class, plus the actual native
 * EXP sharing/bonus calculation. */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "battle/battle.h"
#include "battle_loader/battle_loader.h"
#include "battle_result/battle_result.h"
#include "main/dialog.h"
#include "main/memory.h"
#include "pc_gameplay.h"
#include "system/gameplay.h"
#include "test/env.h"

static GameState state;
static BattleBss_800CCCE8 entities;
GameState* pResultGameState = &state;
BattleBss_800CCCE8* pResultBattleEntities = &entities;
GameStateCharacter* pLevelUpCharacter = &state.m26C_party[0];
u32 characterExpGain, characterEtherExpGain;
void computeExperienceToAdd(u32 exp, s16 slot, s16 mode);
static int checks, draws;
#if !defined(_WIN32) && defined(PLATFORM_PC)
static const int* drawScript;
#endif
int rand(void) {
#if !defined(_WIN32) && defined(PLATFORM_PC)
    if (drawScript && draws < 2) return drawScript[draws++];
#endif
    ++draws;
    return 0;
}
#include "test/check.h"

#ifndef _WIN32
GameState gameState;
BattleBss_800CCCE8 battleEntities;
static sBattleResultScreen rewardScreen;
sBattleResultScreen* battleResultScreen = &rewardScreen;
s32 battleOddOrEven;
void setupRewardsItemList(void);
void collectItemDrops(u8* ids, u8* counts, u8* categories);
void addItemDropsToInventory(u8* ids, u8* counts, u8* categories);

/* These host stubs let the native reward setup reach the inventory batch. */
static u8 itemName[] = {0xff};
static u16 textImage;
u8* getWeaponName(s32 id) { return itemName; }
u8* getAccessoryName(s32 id) { return itemName; }
u8* getUsableItemName(s32 id) { return itemName; }
u8* getGearWeaponName(s32 id) { return itemName; }
u8* getGearAccessoryName(s32 id) { return itemName; }
void battleInitPoly4(POLY_FT4* p, u8 odd, u8 mode) {}
u16* allocateTextureRamForText(s32 n) { return &textImage; }
s32 renderString(u8* text, u16* image, s16 width, s32 odd) { return 0; }
void loadImageSync(RECT* rect, void* data) {}
void repositionTextRenderingPlanePrim(POLY_FT4* p, u16 x, u16 y, u8 u, u8 v, u8 width) {}
s32 freeHeap(void* ptr) { return 0; }

#ifdef PLATFORM_PC
u8 battleCharacters[4];
u8 levelsBeforeExp[3][2];
sLevelUpData* pLevelUpData;
void distributeBattleExperience(void);
void rollItemDrops(void);

#ifdef XG_REWARD_WALLET_TEST
sBattleConfig currentBattleConfig;
BattleBss_800D2DCC isBattleSlotFilled;
sBattleVisualEntity battleVisualEntities[11];
sUnkMonsterStatus unknownMonsterStatus0[8];
u16 bitmaskCharacter[16] = {1};
u8 isBattleAnEvent, battleEventIsRunningFlag, battleForceOnGear;

void processBattleRewards(void);
void updateCharacterBlinkingTask(u16 mask) {}
void rewardtestRunBattleResultScreen(u32 gold) {}

static int checkStoryBattleWallet(u32 initialGold, u32 expectedGold) {
    memset(&gameState, 0, sizeof(gameState));
    memset(&battleEntities, 0, sizeof(battleEntities));
    memset(&isBattleSlotFilled, 0, sizeof(isBattleSlotFilled));
    memset(battleVisualEntities, 0, sizeof(battleVisualEntities));
    memset(unknownMonsterStatus0, 0, sizeof(unknownMonsterStatus0));
    memset(battleCharacters, 0xff, sizeof(battleCharacters));
    gameState.m1924_gold = initialGold;

    /* Take the native all-KO party guard and the no-results-screen flag. */
    for (int i = 0; i < 3; ++i) {
        battleEntities.m0_entities[i].m0_base.m7C_statusFlags[0] = 0x8000;
    }
    currentBattleConfig = (sBattleConfig){.m1_flags = 8};

    isBattleSlotFilled.m0_isBattleSlotFilled[3] = 1;
    battleEntities.m0_entities[3].m0_base.m7C_statusFlags[0] = 0x8000;
    battleEntities.m0_entities[3].m156_gold = 2;

    processBattleRewards();
    CHECK(gameState.m1924_gold == expectedGold);
    return 0;
}

/* Only a filled, shown, KO'd and not removed enemy pays out. Each other slot
 * fails exactly one of those four conditions and carries its own rewards. */
static int checkVictoryEnemyFilter(void) {
    memset(&gameState, 0, sizeof(gameState));
    memset(&battleEntities, 0, sizeof(battleEntities));
    memset(&isBattleSlotFilled, 0, sizeof(isBattleSlotFilled));
    memset(battleVisualEntities, 0, sizeof(battleVisualEntities));
    memset(unknownMonsterStatus0, 0, sizeof(unknownMonsterStatus0));
    memset(battleCharacters, 0xff, sizeof(battleCharacters));
    gameState.m1924_gold = 1000;

    /* Same all-KO party guard and no-results-screen flag as the wallet case. */
    for (int i = 0; i < 3; ++i) {
        battleEntities.m0_entities[i].m0_base.m7C_statusFlags[0] = 0x8000;
    }
    currentBattleConfig = (sBattleConfig){.m1_flags = 8};

    static const struct {
        u16 gold, exp;
        u8 filled, hidden, ko, removed;
    } enemies[] = {
        {2, 5, 1, 0, 1, 0},   /* slot 3: qualifies */
        {10, 50, 1, 1, 1, 0}, /* slot 4: hidden */
        {20, 60, 1, 0, 1, 1}, /* slot 5: removed */
        {40, 70, 1, 0, 0, 0}, /* slot 6: alive */
        {80, 90, 0, 0, 1, 0}, /* slot 7: slot not filled */
    };
    for (int i = 0; i < (int)(sizeof(enemies) / sizeof(enemies[0])); ++i) {
        sBattleEntity* enemy = &battleEntities.m0_entities[i + 3];
        isBattleSlotFilled.m0_isBattleSlotFilled[i + 3] = enemies[i].filled;
        battleVisualEntities[i + 3].m3_hidden = enemies[i].hidden;
        enemy->m0_base.m7C_statusFlags[0] = enemies[i].ko ? 0x8000 : 0;
        unknownMonsterStatus0[i].m3_removed = enemies[i].removed;
        enemy->m156_gold = enemies[i].gold;
        enemy->m14C_experience = enemies[i].exp;
    }

    processBattleRewards();
    CHECK(gameState.m1924_gold == 1002);
    CHECK(battleEntities.m5F9C_experience == 5);
    CHECK(battleEntities.m5FB4_defeatedEnemies == 1);
    return 0;
}
#endif

static int checkDropRoll(const int script[2], u8 expectedId, u8 expectedCategory, int expectedDraws) {
    /* Fresh entities clear player accessory flags and both drop output arrays. */
    BattleBss_800CCCE8 dropEntities = {0};
    sBattleEntity* enemy = &dropEntities.m0_entities[3];
    dropEntities.m5FB4_defeatedEnemies = 1;
    enemy->m150_dropChance1 = 40;
    enemy->m152_dropItem1 = 11;
    enemy->m154_dropCategory1 = 2;
    enemy->m151_dropChance2 = 60;
    enemy->m153_dropItem2 = 22;
    enemy->m155_dropCategory2 = 4;

    BattleBss_800CCCE8* savedEntities = pResultBattleEntities;
    GameStateCharacter* savedCharacter = pLevelUpCharacter;
    const int* savedScript = drawScript;
    int savedDraws = draws;
    pResultBattleEntities = &dropEntities;
    drawScript = script;
    draws = 0;
    rollItemDrops();
    int actualDraws = draws;
    draws = savedDraws;
    drawScript = savedScript;
    pLevelUpCharacter = savedCharacter;
    pResultBattleEntities = savedEntities;

    CHECK(dropEntities.m1014_itemDropIds[0] == expectedId);
    CHECK(dropEntities.m100C_itemDropCategories[0] == expectedCategory);
    CHECK(actualDraws == expectedDraws);
    return 0;
}

static void distributeTestVictoryExp(GameState* victoryState, BattleBss_800CCCE8* victoryEntities,
                                     const u8 slots[3]) {
    GameState* savedState = pResultGameState;
    BattleBss_800CCCE8* savedEntities = pResultBattleEntities;
    GameStateCharacter* savedCharacter = pLevelUpCharacter;
    u32 savedExpGain = characterExpGain;
    u32 savedEtherExpGain = characterEtherExpGain;
    u8 savedCharacters[sizeof(battleCharacters)];
    u8 savedLevels[sizeof(levelsBeforeExp)];
    memcpy(savedCharacters, battleCharacters, sizeof(savedCharacters));
    memcpy(savedLevels, levelsBeforeExp, sizeof(savedLevels));

    memcpy(battleCharacters, slots, 3);
    pResultGameState = victoryState;
    pResultBattleEntities = victoryEntities;
    distributeBattleExperience();
    pResultGameState = savedState;
    pResultBattleEntities = savedEntities;
    pLevelUpCharacter = savedCharacter;
    characterExpGain = savedExpGain;
    characterEtherExpGain = savedEtherExpGain;
    memcpy(battleCharacters, savedCharacters, sizeof(savedCharacters));
    memcpy(levelsBeforeExp, savedLevels, sizeof(savedLevels));
}

static int checkVictoryExpExclusion(void) {
    GameState victoryState = {0};
    BattleBss_800CCCE8 victoryEntities = {0};
    const u8 slots[] = {0, 1, 2};

    victoryEntities.m5F9C_experience = 120;
    for (int i = 0; i < 3; ++i) {
        sBattleEntity* entity = &victoryEntities.m0_entities[i];
        entity->m0_base.m56_battleCommandLoadout = i;
        entity->m158_expShares[0] = 1;
        entity->m158_expShares[1] = 1;
        victoryState.m26C_party[i].m56_battleCommandLoadout = i;
        victoryState.m26C_party[i].m3C_experience = 1000 * (i + 1);
    }
    victoryEntities.m0_entities[1].m0_base.m7C_statusFlags[0] = 0x4000;
    /* Reserve members also reach the EXP application path. */
    for (int i = 0; i < 11; ++i) {
        victoryState.m26C_party[i].m44_expToNextLevel = 1000;
        victoryState.m26C_party[i].m48_expToNextLevel2 = 1000;
    }

    distributeTestVictoryExp(&victoryState, &victoryEntities, slots);

    CHECK(victoryState.m26C_party[0].m3C_experience == 1030);
    CHECK(victoryState.m26C_party[1].m3C_experience == 2000);
    CHECK(victoryState.m26C_party[2].m3C_experience == 3030);
    return 0;
}

static int checkVictoryExpEmptySlot(void) {
    GameState victoryState = {0};
    BattleBss_800CCCE8 victoryEntities = {0};
    const u8 slots[] = {6, 4, 0xff};
    const u32 initialExp = 100;
    const u32 initialEtherExp = 200;

    victoryEntities.m5F9C_experience = 120;
    victoryEntities.m0_entities[0].m0_base.m56_battleCommandLoadout = 6;
    victoryEntities.m0_entities[0].m0_base.m7C_statusFlags[0] = 0x4000;
    victoryEntities.m0_entities[1].m0_base.m56_battleCommandLoadout = 4;
    victoryEntities.m0_entities[1].m0_base.m4C_HP = 1;
    victoryEntities.m0_entities[1].m158_expShares[0] = 2;
    victoryEntities.m0_entities[1].m158_expShares[1] = 3;
    /* The empty slot still holds a KO'd entity for reserve ID 7. */
    victoryEntities.m0_entities[2].m0_base.m56_battleCommandLoadout = 7;
    victoryEntities.m0_entities[2].m0_base.m7C_statusFlags[0] = 0x4000;

    for (int i = 0; i < 11; ++i) {
        GameStateCharacter* record = &victoryState.m26C_party[i];
        record->m56_battleCommandLoadout = i;
        record->m3C_experience = initialExp;
        record->m40_experience2 = initialEtherExp;
        record->m44_expToNextLevel = 1000;
        record->m48_expToNextLevel2 = 1000;
    }

    distributeTestVictoryExp(&victoryState, &victoryEntities, slots);

    CHECK(victoryState.m26C_party[4].m3C_experience == initialExp + 48);
    CHECK(victoryState.m26C_party[4].m40_experience2 == initialEtherExp + 72);
    CHECK(victoryState.m26C_party[7].m3C_experience == initialExp + 30);
    CHECK(victoryState.m26C_party[7].m40_experience2 == initialEtherExp + 30);
    CHECK(victoryState.m26C_party[6].m3C_experience == initialExp);
    CHECK(victoryState.m26C_party[6].m40_experience2 == initialEtherExp);
    return 0;
}

/* The EXP penalty removes exp/4 per step from the pool before it is shared:
 * party[0] is the one active member, party[1] a reserve. */
static int checkVictoryExpPenalty(s32 penalty, u32 exp, u32 expectedActive, u32 expectedActiveEther,
                                  u32 expectedReserve, u32 expectedReserveEther) {
    GameState victoryState = {0};
    BattleBss_800CCCE8 victoryEntities = {0};
    const u8 slots[] = {0, 0xff, 0xff};
    const u32 initialExp = 100;
    const u32 initialEtherExp = 200;

    victoryEntities.m5F9C_experience = exp;
    victoryEntities.m5FC4_expPenalty = penalty;
    victoryEntities.m0_entities[0].m0_base.m56_battleCommandLoadout = 0;
    victoryEntities.m0_entities[0].m158_expShares[0] = 1;
    victoryEntities.m0_entities[0].m158_expShares[1] = 1;
    for (int i = 0; i < 11; ++i) {
        GameStateCharacter* record = &victoryState.m26C_party[i];
        record->m56_battleCommandLoadout = i;
        record->m3C_experience = initialExp;
        record->m40_experience2 = initialEtherExp;
        record->m44_expToNextLevel = 1000;
        record->m48_expToNextLevel2 = 1000;
    }

    distributeTestVictoryExp(&victoryState, &victoryEntities, slots);

    CHECK(victoryState.m26C_party[0].m3C_experience == initialExp + expectedActive);
    CHECK(victoryState.m26C_party[0].m40_experience2 == initialEtherExp + expectedActiveEther);
    CHECK(victoryState.m26C_party[1].m3C_experience == initialExp + expectedReserve);
    CHECK(victoryState.m26C_party[1].m40_experience2 == initialEtherExp + expectedReserveEther);
    return 0;
}

static int checkVictoryExpCutoff(u32 remaining, u8 expectedLevel, u32 expectedRemaining,
                                 u16 expectedMaxHp) {
    GameState victoryState = {0};
    BattleBss_800CCCE8 victoryEntities = {0};
    sLevelUpData growth = {0};
    GameState* savedState = pResultGameState;
    BattleBss_800CCCE8* savedEntities = pResultBattleEntities;
    GameStateCharacter* savedCharacter = pLevelUpCharacter;
    sLevelUpData* savedGrowth = pLevelUpData;
    u32 savedExpGain = characterExpGain;
    u32 savedEtherExpGain = characterEtherExpGain;
    u8 savedCharacters[sizeof(battleCharacters)];
    u8 savedLevels[sizeof(levelsBeforeExp)];
    memcpy(savedCharacters, battleCharacters, sizeof(savedCharacters));
    memcpy(savedLevels, levelsBeforeExp, sizeof(savedLevels));

    /* Two active participants split 20 EXP, then each splits their share
     * equally between regular and ether EXP. */
    victoryEntities.m5F9C_experience = 20;
    battleCharacters[2] = 0xff;
    for (int i = 0; i < 2; ++i) {
        sBattleEntity* entity = &victoryEntities.m0_entities[i];
        battleCharacters[i] = i;
        entity->m0_base.m56_battleCommandLoadout = i;
        entity->m158_expShares[0] = 1;
        entity->m158_expShares[1] = 1;
        victoryState.m26C_party[i].m56_battleCommandLoadout = i;
    }
    /* Keep ether and reserve growth out of both cases. */
    for (int i = 0; i < 11; ++i) {
        victoryState.m26C_party[i].m44_expToNextLevel = 1000;
        victoryState.m26C_party[i].m48_expToNextLevel2 = 1000;
    }
    GameStateCharacter* first = &victoryState.m26C_party[0];
    GameStateCharacter* second = &victoryState.m26C_party[1];
    first->m3C_experience = 1000;
    first->m44_expToNextLevel = remaining;
    first->m62_Level = 5;
    first->m4E_MaxHP = 100;
    second->m62_Level = 7;
    second->m4E_MaxHP = 140;
    victoryEntities.m0_entities[0].m0_base.m62_Level = first->m62_Level;
    victoryEntities.m0_entities[1].m0_base.m62_Level = second->m62_Level;
    growth.mBB0_expTable[5] = 30;
    growth.m0_chars[0].mB8_maxHpGoal99 = 300;

    pResultGameState = &victoryState;
    pResultBattleEntities = &victoryEntities;
    pLevelUpData = &growth;
    distributeBattleExperience();
    pResultGameState = savedState;
    pResultBattleEntities = savedEntities;
    pLevelUpCharacter = savedCharacter;
    pLevelUpData = savedGrowth;
    characterExpGain = savedExpGain;
    characterEtherExpGain = savedEtherExpGain;
    memcpy(battleCharacters, savedCharacters, sizeof(savedCharacters));
    memcpy(levelsBeforeExp, savedLevels, sizeof(savedLevels));

    CHECK(first->m3C_experience == 1005);
    CHECK(first->m62_Level == expectedLevel);
    CHECK(first->m44_expToNextLevel == expectedRemaining);
    CHECK(first->m4E_MaxHP == expectedMaxHp);
    CHECK(second->m62_Level == 7);
    CHECK(second->m4E_MaxHP == 140);
    return 0;
}

/* At level 99 (and ether level 99) the award still adds to the totals, but
 * the gains are zeroed before the next-level counters, so no level-up runs.
 * party[1] at 98/98 is the control: its counters still drop. Run first with
 * capped counters of 1000: a missing cap then drops one to 990 without
 * growth. Only then try 5, where a missing cap would level past 99. */
static int checkVictoryExpLevel99(u32 cappedCounter) {
    GameState victoryState = {0};
    BattleBss_800CCCE8 victoryEntities = {0};
    /* Zeroed growth, so a regressed level-up reads this fixture rather than
     * whatever pLevelUpData held before. */
    sLevelUpData growth = {0};
    const u8 slots[] = {0, 1, 0xff};
    sLevelUpData* savedGrowth = pLevelUpData;

    /* Two active members split 40 EXP: 20 each, 10 regular and 10 ether. */
    victoryEntities.m5F9C_experience = 40;
    for (int i = 0; i < 2; ++i) {
        sBattleEntity* entity = &victoryEntities.m0_entities[i];
        entity->m0_base.m56_battleCommandLoadout = i;
        entity->m158_expShares[0] = 1;
        entity->m158_expShares[1] = 1;
    }
    /* Keep reserve growth out of the case. */
    for (int i = 0; i < 11; ++i) {
        GameStateCharacter* record = &victoryState.m26C_party[i];
        record->m56_battleCommandLoadout = i;
        record->m44_expToNextLevel = 1000;
        record->m48_expToNextLevel2 = 1000;
    }
    GameStateCharacter* capped = &victoryState.m26C_party[0];
    GameStateCharacter* control = &victoryState.m26C_party[1];
    capped->m62_Level = 99;
    capped->m63_Level2 = 99;
    capped->m3C_experience = 1000;
    capped->m40_experience2 = 2000;
    capped->m44_expToNextLevel = cappedCounter;
    capped->m48_expToNextLevel2 = cappedCounter;
    control->m62_Level = 98;
    control->m63_Level2 = 98;
    for (int i = 0; i < 2; ++i) {
        victoryEntities.m0_entities[i].m0_base.m62_Level = victoryState.m26C_party[i].m62_Level;
        victoryEntities.m0_entities[i].m0_base.m63_Level2 = victoryState.m26C_party[i].m63_Level2;
    }

    pLevelUpData = &growth;
    distributeTestVictoryExp(&victoryState, &victoryEntities, slots);
    pLevelUpData = savedGrowth;

    if (cappedCounter == 1000) {
        /* The precheck's own lines: a missing cap stops the run here. */
        CHECK(capped->m44_expToNextLevel == 1000);
        CHECK(capped->m48_expToNextLevel2 == 1000);
    }
    CHECK(victoryState.m22B6_gameFlags == 0);
    CHECK(capped->m3C_experience == 1010);
    CHECK(capped->m40_experience2 == 2010);
    CHECK(capped->m44_expToNextLevel == cappedCounter);
    CHECK(capped->m48_expToNextLevel2 == cappedCounter);
    CHECK(capped->m62_Level == 99);
    CHECK(capped->m63_Level2 == 99);
    CHECK(control->m44_expToNextLevel == 990);
    CHECK(control->m48_expToNextLevel2 == 990);
    CHECK(control->m62_Level == 98);
    CHECK(control->m63_Level2 == 98);
    return 0;
}
#endif

static int checkFullInventoryAward(void) {
    u8 savedIds[sizeof(gameState.m2026_inventory0Ids)];
    u8 savedCounts[sizeof(gameState.m1F90_inventory0Counts)];
    for (size_t i = 0; i < sizeof(savedIds); ++i) {
        gameState.m2026_inventory0Ids[i] = i + 1;
        gameState.m1F90_inventory0Counts[i] = 1 + i % 99;
    }

    /* The first drop has no matching ID or free slot. The next goes to the
     * empty weapon inventory, which is separate from category 2. */
    const u8 absentId = sizeof(savedIds) + 1;
    const u8 weaponId = 7;
    battleEntities.m1014_itemDropIds[0] = absentId;
    battleEntities.m100C_itemDropCategories[0] = 2;
    battleEntities.m1014_itemDropIds[1] = weaponId;
    battleEntities.m100C_itemDropCategories[1] = 0;
    memcpy(savedIds, gameState.m2026_inventory0Ids, sizeof(savedIds));
    memcpy(savedCounts, gameState.m1F90_inventory0Counts, sizeof(savedCounts));

    setupRewardsItemList();
    CHECK(memcmp(savedIds, gameState.m2026_inventory0Ids, sizeof(savedIds)) == 0);
    CHECK(memcmp(savedCounts, gameState.m1F90_inventory0Counts, sizeof(savedCounts)) == 0);
    CHECK(gameState.m1D9C_inventory1Ids[0] == weaponId);
    CHECK(gameState.m1D38_inventory1Counts[0] == 1);
    return 0;
}

static int checkInventoryList(const u8* ids, const u8* counts, size_t size,
                              u8 firstId, u8 firstCount, u8 secondId, u8 secondCount) {
    CHECK(ids[0] == firstId && counts[0] == firstCount);
    CHECK(ids[1] == secondId && counts[1] == secondCount);
    for (size_t i = 2; i < size; ++i) {
        CHECK(ids[i] == 0 && counts[i] == 0);
    }
    return 0;
}

static int checkDeterminedItemAwards(void) {
    /* Category 3's ID 7 repeats after category 0 has dropped the same ID.
     * The empty input slot has a category that would otherwise be valid. */
    const u8 dropIds[8] =        {7, 0, 19, 7, 31, 43, 7, 47};
    const u8 dropCategories[8] = {3, 2,  4, 0,  2,  1, 3,  4};
    const u8 expectedIds[8] =    {7, 19, 7, 31, 43, 47, 0, 0};
    const u8 expectedCounts[8] = {2,  1, 1,  1,  1,  1, 0, 0};
    const u8 expectedCategories[] = {3, 4, 0, 2, 1, 4};
    u8 ids[8], counts[8], categories[8];
    memset(ids, 0xff, sizeof(ids));
    memset(counts, 0xff, sizeof(counts));
    memset(categories, 0xff, sizeof(categories));
    memcpy(battleEntities.m1014_itemDropIds, dropIds, sizeof(dropIds));
    memcpy(battleEntities.m100C_itemDropCategories, dropCategories, sizeof(dropCategories));

    /* Start fresh after the full-inventory scenario. Seed one stack so the
     * batch has to increment it as well as insert into empty slots. */
    memset(&gameState, 0, sizeof(gameState));
    gameState.m1D9C_inventory1Ids[0] = 7;
    gameState.m1D38_inventory1Counts[0] = 4;

    collectItemDrops(ids, counts, categories);
    CHECK(memcmp(ids, expectedIds, sizeof(ids)) == 0);
    CHECK(memcmp(counts, expectedCounts, sizeof(counts)) == 0);
    CHECK(memcmp(categories, expectedCategories, sizeof(expectedCategories)) == 0);
    addItemDropsToInventory(ids, counts, categories);

    if (checkInventoryList(gameState.m1D9C_inventory1Ids, gameState.m1D38_inventory1Counts,
                           sizeof(gameState.m1D9C_inventory1Ids), 7, 5, 0, 0)) return 1;
    if (checkInventoryList(gameState.m1EC8_inventory2Ids, gameState.m1E00_inventory2Counts,
                           sizeof(gameState.m1EC8_inventory2Ids), 43, 1, 0, 0)) return 1;
    if (checkInventoryList(gameState.m2026_inventory0Ids, gameState.m1F90_inventory0Counts,
                           sizeof(gameState.m2026_inventory0Ids), 31, 1, 0, 0)) return 1;
    if (checkInventoryList(gameState.m2120_inventory3Ids, gameState.m20BC_inventory3Counts,
                           sizeof(gameState.m2120_inventory3Ids), 7, 2, 0, 0)) return 1;
    if (checkInventoryList(gameState.m221A_inventory4Ids, gameState.m2184_inventory4Counts,
                           sizeof(gameState.m221A_inventory4Ids), 19, 1, 47, 1)) return 1;
    return 0;
}

static int checkCategory2StackingAndInsertion(void) {
    u8* ids = gameState.m2026_inventory0Ids;
    u8* counts = gameState.m1F90_inventory0Counts;
    const size_t size = sizeof(gameState.m2026_inventory0Ids);
    u8 awardIds[8] = {23};
    u8 awardCounts[8] = {5};
    u8 categories[8] = {2};
    const struct {
        u8 initialCount, expectedCount;
    } stacking[] = {{12, 17}, {97, 99}};

    for (size_t i = 0; i < sizeof(stacking) / sizeof(stacking[0]); ++i) {
        memset(&gameState, 0, sizeof(gameState));
        ids[1] = 23;
        counts[1] = stacking[i].initialCount;

        addItemDropsToInventory(awardIds, awardCounts, categories);

        if (checkInventoryList(ids, counts, size, 0, 0, 23, stacking[i].expectedCount)) return 1;
    }

    /* Fill the list except for two separated holes. ID 23 is absent. */
    u8 expectedIds[sizeof(gameState.m2026_inventory0Ids)];
    u8 expectedCounts[sizeof(gameState.m1F90_inventory0Counts)];
    const size_t firstHole = 1, laterHole = 4;
    for (size_t i = 0; i < size; ++i) {
        expectedIds[i] = 24 + i;
        expectedCounts[i] = 1 + i % 99;
    }
    expectedIds[firstHole] = expectedCounts[firstHole] = 0;
    expectedIds[laterHole] = expectedCounts[laterHole] = 0;
    memset(&gameState, 0, sizeof(gameState));
    memcpy(ids, expectedIds, sizeof(expectedIds));
    memcpy(counts, expectedCounts, sizeof(expectedCounts));

    addItemDropsToInventory(awardIds, awardCounts, categories);

    expectedIds[firstHole] = 23;
    expectedCounts[firstHole] = 5;
    CHECK(memcmp(ids, expectedIds, sizeof(expectedIds)) == 0);
    CHECK(memcmp(counts, expectedCounts, sizeof(expectedCounts)) == 0);
    return 0;
}
#endif

static void rate(const char* key, int percent) {
    char text[32]; snprintf(text, sizeof(text), "%d", percent);
    testSetEnv(key, text);
}

int main(int argc, char** argv) {
    if (argc != 3) return 2;
    char path[1200]; snprintf(path, sizeof(path), "%s/rewards.ini", argv[1]);
    testSetEnv("XG_SETTINGS", path);
    if (!strcmp(argv[2], "write")) {
        rate("XG_EXP_MULTIPLIER", 500);
        pcGameplaySetRewardMultiplier(GAMEPLAY_REWARD_EXP, 225);
        pcGameplaySetRewardMultiplier(GAMEPLAY_REWARD_GOLD, 400);
        pcGameplaySetRewardMultiplier(GAMEPLAY_REWARD_SCRIPTED_EXP, 50);
        pcGameplaySetRewardMultiplier(GAMEPLAY_REWARD_SCRIPTED_GOLD, 1000);
        CHECK(pcGameplayRewardMultiplier(GAMEPLAY_REWARD_EXP) == 225);
        CHECK(pcGameplayRewardMultiplier(GAMEPLAY_REWARD_GOLD) == 400);
        CHECK(pcGameplayRewardMultiplier(GAMEPLAY_REWARD_SCRIPTED_EXP) == 50);
        CHECK(pcGameplayRewardMultiplier(GAMEPLAY_REWARD_SCRIPTED_GOLD) == 1000);
    } else if (!strcmp(argv[2], "read")) {
        CHECK(pcGameplayRewardMultiplier(GAMEPLAY_REWARD_EXP) == 225);
        CHECK(pcGameplayRewardMultiplier(GAMEPLAY_REWARD_GOLD) == 400);
        CHECK(pcGameplayRewardMultiplier(GAMEPLAY_REWARD_SCRIPTED_EXP) == 50);
        CHECK(pcGameplayRewardMultiplier(GAMEPLAY_REWARD_SCRIPTED_GOLD) == 1000);
        CHECK(pcGameplayBattleClass() == GAMEPLAY_BATTLE_SCRIPTED); /* before any roll */
        CHECK(pcGameplayExperience(20) == 10 && pcGameplayGold(20) == 200);
        pcGameplayRandomBattle(2); pcGameplayBattleStart(2, 0);
        CHECK(pcGameplayExperience(20) == 45 && pcGameplayGold(20) == 80);
    } else {
        /* A settings file from before the split: its global values become
         * the random-battle values; scripted battles stay original. */
        snprintf(path, sizeof(path), "%s/legacy.ini", argv[1]);
        FILE* legacy = fopen(path, "w");
        CHECK(legacy != NULL);
        fputs("# Battle reward multiplier in percent, 0..1000; 100=original, independent of encounter rate\n"
              "exp_multiplier=300\ngold_multiplier=150\n", legacy);
        fclose(legacy);
        testSetEnv("XG_SETTINGS", path);
        CHECK(pcGameplayRewardMultiplier(GAMEPLAY_REWARD_EXP) == 300);
        CHECK(pcGameplayRewardMultiplier(GAMEPLAY_REWARD_GOLD) == 150);
        CHECK(pcGameplayRewardMultiplier(GAMEPLAY_REWARD_SCRIPTED_EXP) == 100);
        CHECK(pcGameplayRewardMultiplier(GAMEPLAY_REWARD_SCRIPTED_GOLD) == 100);
        CHECK(pcGameplayExperience(20) == 20 && pcGameplayGold(20) == 20);
        pcGameplayRandomBattle(0); pcGameplayBattleStart(0, 0);
        CHECK(pcGameplayBattleClass() == GAMEPLAY_BATTLE_RANDOM);
        CHECK(pcGameplayExperience(20) == 60 && pcGameplayGold(20) == 30);

        /* Classification: only the battle loading the rolled config, not
         * chained, is random; a roll is used once. */
        pcGameplayBattleStart(0, 0); CHECK(pcGameplayBattleClass() == GAMEPLAY_BATTLE_SCRIPTED);
        pcGameplayRandomBattle(3); pcGameplayBattleStart(4, 0); CHECK(pcGameplayBattleClass() == GAMEPLAY_BATTLE_SCRIPTED);
        pcGameplayBattleStart(3, 0); CHECK(pcGameplayBattleClass() == GAMEPLAY_BATTLE_SCRIPTED);
        pcGameplayRandomBattle(3); pcGameplayBattleStart(3, 1); CHECK(pcGameplayBattleClass() == GAMEPLAY_BATTLE_SCRIPTED);
        pcGameplayRandomBattle(15); pcGameplayBattleStart(15, 0); CHECK(pcGameplayBattleClass() == GAMEPLAY_BATTLE_RANDOM);
        pcGameplayBattleStart(15, 1); CHECK(pcGameplayBattleClass() == GAMEPLAY_BATTLE_SCRIPTED);
        CHECK(pcGameplayRewardKey(GAMEPLAY_REWARD_SCRIPTED_EXP) && !strcmp(pcGameplayRewardKey(GAMEPLAY_REWARD_SCRIPTED_EXP), "scripted_exp_multiplier"));
        CHECK(pcGameplayRewardKey(GAMEPLAY_REWARD_SCRIPTED_GOLD) && !strcmp(pcGameplayRewardKey(GAMEPLAY_REWARD_SCRIPTED_GOLD), "scripted_gold_multiplier"));

        /* Scripted battles take only their own keys, with the same rounding and limits. */
        rate("XG_EXP_MULTIPLIER", 100); rate("XG_GOLD_MULTIPLIER", 100);
        rate("XG_SCRIPTED_EXP_MULTIPLIER", 200); rate("XG_SCRIPTED_GOLD_MULTIPLIER", 50);
        CHECK(pcGameplayExperience(17) == 34 && pcGameplayGold(17) == 9);
        rate("XG_SCRIPTED_EXP_MULTIPLIER", 1000); rate("XG_SCRIPTED_GOLD_MULTIPLIER", 1000);
        CHECK(pcGameplayExperience(UINT32_MAX) == 9999999 && pcGameplayGold(UINT32_MAX) == 999999);
        rate("XG_SCRIPTED_EXP_MULTIPLIER", 0); rate("XG_SCRIPTED_GOLD_MULTIPLIER", 0);
        CHECK(pcGameplayExperience(17) == 0 && pcGameplayGold(17) == 0);
        rate("XG_SCRIPTED_EXP_MULTIPLIER", 100); rate("XG_SCRIPTED_GOLD_MULTIPLIER", 100);
        CHECK(pcGameplayExperience(UINT32_MAX) == UINT32_MAX && pcGameplayGold(UINT32_MAX) == UINT32_MAX);
        rate("XG_EXP_MULTIPLIER", 0); rate("XG_GOLD_MULTIPLIER", 0);
        CHECK(pcGameplayExperience(17) == 17 && pcGameplayGold(17) == 17);

        /* The original random-battle checks. */
        pcGameplaySetBattleClass(GAMEPLAY_BATTLE_RANDOM);
        rate("XG_EXP_MULTIPLIER", 100); rate("XG_GOLD_MULTIPLIER", 100);
        CHECK(pcGameplayRewardMultiplier(GAMEPLAY_REWARD_EXP) == 100);
        CHECK(pcGameplayRewardMultiplier(GAMEPLAY_REWARD_GOLD) == 100);
        CHECK(pcGameplayRewardKey(-1) == NULL && pcGameplayRewardKey(GAMEPLAY_REWARD_COUNT) == NULL);
        CHECK(pcGameplayRewardMultiplier(-1) == 100);
        pcGameplaySetRewardMultiplier(-1, 200);
        CHECK(pcGameplayExperience(UINT32_MAX) == UINT32_MAX && pcGameplayGold(UINT32_MAX) == UINT32_MAX);
        rate("XG_EXP_MULTIPLIER", 200); rate("XG_GOLD_MULTIPLIER", 400);
        CHECK(pcGameplayExperience(17) == 34 && pcGameplayGold(17) == 68);
        CHECK(pcGameplayExperience(0) == 0 && pcGameplayGold(0) == 0);
        rate("XG_EXP_MULTIPLIER", 50); rate("XG_GOLD_MULTIPLIER", 25);
        CHECK(pcGameplayExperience(17) == 9 && pcGameplayGold(17) == 4);
        CHECK(pcGameplayExperience(1) == 1 && pcGameplayGold(1) == 0);
        rate("XG_EXP_MULTIPLIER", 0); rate("XG_GOLD_MULTIPLIER", 0);
        CHECK(pcGameplayExperience(UINT32_MAX) == 0 && pcGameplayGold(UINT32_MAX) == 0);
        rate("XG_EXP_MULTIPLIER", 1000); rate("XG_GOLD_MULTIPLIER", 1000);
        CHECK(pcGameplayExperience(999999) == 9999990 && pcGameplayGold(99999) == 999990);
        CHECK(pcGameplayExperience(UINT32_MAX) == 9999999 && pcGameplayGold(UINT32_MAX) == 999999);
        rate("XG_EXP_MULTIPLIER", -1); rate("XG_GOLD_MULTIPLIER", 2000);
        CHECK(pcGameplayRewardMultiplier(GAMEPLAY_REWARD_EXP) == 0);
        CHECK(pcGameplayRewardMultiplier(GAMEPLAY_REWARD_GOLD) == 1000);
        testSetEnv("XG_EXP_MULTIPLIER", "oops"); testSetEnv("XG_GOLD_MULTIPLIER", "999999999999999999999999");
        CHECK(pcGameplayRewardMultiplier(GAMEPLAY_REWARD_EXP) == 100 && pcGameplayRewardMultiplier(GAMEPLAY_REWARD_GOLD) == 100);
        testSetEnv("XG_EXP_MULTIPLIER", "200x");
        CHECK(pcGameplayRewardMultiplier(GAMEPLAY_REWARD_EXP) == 100);

#ifndef _WIN32
        /* Neutral retains the native minimums, rounding, bonuses and reserves. */
        entities.m0_entities[0].m158_expShares[0] = 1;
        entities.m0_entities[0].m158_expShares[1] = 3;
        state.m26C_party[0].m32_accessoryFlags = 0x3000;
        rate("XG_EXP_MULTIPLIER", 100);
        computeExperienceToAdd(101, 0, 0);
        CHECK(characterExpGain == 37 && characterEtherExpGain == 168);
        CHECK(entities.mFE8_experienceToAdd[0][0] == 37 && entities.mFE8_experienceToAdd[0][1] == 168);
        for (int gear = 0; gear < 2; ++gear) {
            entities.m0_entities[0].m15A_flags = gear ? 0x80 : 0;
            rate("XG_EXP_MULTIPLIER", 200);
            computeExperienceToAdd(101, 0, 0);
            CHECK(characterExpGain == 74 && characterEtherExpGain == 336);
            CHECK(entities.mFE8_experienceToAdd[0][0] == 74 && entities.mFE8_experienceToAdd[0][1] == 336);
            computeExperienceToAdd(101, 0xff, 1);
            CHECK(characterExpGain == 150 && characterEtherExpGain == 150);
            CHECK(entities.mFE8_experienceToAdd[0][0] == 74); /* reserves do not overwrite the visible slot */
        }
        rate("XG_EXP_MULTIPLIER", 150);
        computeExperienceToAdd(101, 0, 0);
        CHECK(characterExpGain == 56 && characterEtherExpGain == 252);
        state.m22B6_gameFlags = 0x8000;
        rate("XG_EXP_MULTIPLIER", 200);
        computeExperienceToAdd(101, 0, 0);
        CHECK(characterExpGain == 302 && characterEtherExpGain == 452);
        rate("XG_EXP_MULTIPLIER", 0);
        computeExperienceToAdd(101, 0, 0);
        CHECK(characterExpGain == 0 && characterEtherExpGain == 0);
        CHECK(entities.mFE8_experienceToAdd[0][0] == 0 && entities.mFE8_experienceToAdd[0][1] == 0);
        computeExperienceToAdd(101, 0xff, 1);
        CHECK(characterExpGain == 0 && characterEtherExpGain == 0);
        state.m22B6_gameFlags = 0; state.m26C_party[0].m32_accessoryFlags = 0;
        rate("XG_EXP_MULTIPLIER", 100);
        computeExperienceToAdd(0, 0, 0);
        CHECK(characterExpGain == 1 && characterEtherExpGain == 1);
#ifdef PLATFORM_PC
        if (checkVictoryExpExclusion()) return 1;
        if (checkVictoryExpEmptySlot()) return 1;
#endif
        rate("XG_EXP_MULTIPLIER", 0);
        computeExperienceToAdd(0, 0, 0);
        CHECK(characterExpGain == 0 && characterEtherExpGain == 0); /* override native minimum at 0% */
        CHECK(state.m26C_party[0].m3C_experience == 0 && state.m26C_party[0].m40_experience2 == 0);
        if (checkFullInventoryAward()) return 1;
        if (checkDeterminedItemAwards()) return 1;
        if (checkCategory2StackingAndInsertion()) return 1;
#endif
        CHECK(draws == 0);
#if !defined(_WIN32) && defined(PLATFORM_PC)
        pcGameplaySetBattleClass(GAMEPLAY_BATTLE_SCRIPTED);
        if (checkDropRoll((const int[]){39, 59}, 11, 2, 1)) return 1;
        if (checkDropRoll((const int[]){40, 59}, 22, 4, 2)) return 1;
        rate("XG_SCRIPTED_EXP_MULTIPLIER", 100);
        if (checkVictoryExpCutoff(6, 5, 1, 100)) return 1;
        if (checkVictoryExpCutoff(5, 6, 30, 102)) return 1;
        /* Precheck first: a missing cap fails here before the 5 case. */
        if (checkVictoryExpLevel99(1000)) return 1;
        if (checkVictoryExpLevel99(5)) return 1;
        /* Control: no penalty, 122 shared whole (reserve 122/3*3/4). */
        if (checkVictoryExpPenalty(0, 122, 61, 61, 30, 30)) return 1;
        /* 122 - 122/4*2 = 62; exp*2/4 first would leave 61 and +30. */
        if (checkVictoryExpPenalty(2, 122, 31, 31, 15, 15)) return 1;
        /* 120 - 120/4*4 = 0: the active member keeps the native minimum of 1. */
        if (checkVictoryExpPenalty(4, 120, 1, 1, 0, 0)) return 1;
#ifdef XG_REWARD_WALLET_TEST
        rate("XG_SCRIPTED_GOLD_MULTIPLIER", 100);
        if (checkStoryBattleWallet(9999996, 9999998)) return 1;
        if (checkStoryBattleWallet(9999998, 9999999)) return 1;
        if (checkVictoryEnemyFilter()) return 1;
#endif
#endif
    }
    printf("rewards %s: %d checks passed\n", argv[2], checks);
    return 0;
}
