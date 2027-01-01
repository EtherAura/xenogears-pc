/* A card save written by the menu, restored for play or for the gauntlet. */
#include <stdlib.h>
#include <string.h>
#include "card/card.h"
#include "card/savecheck.h"
#include "card/saves.h"
#include "main/dialog.h"
#include "main/filesystem.h"
#include "main/memory.h"
#include "menu/menu.h"
#include "pc_card.h"
#include "pc_gameid.h"
#include "pc_gameplay.h"
#include "pc_retail_heap.h"
#include "system/gameid.h"

static int checks, failures;
#include "test/check.h"

enum { BOOT_ID = 0x12345678, SAVE_ID = 0x76543210 };
static u8 boot[CARD_BLOCK], room[CARD_BLOCK];

static void putId(u8* block, u32 id) {
    u8* tail = block + PC_GAMEID_TAIL_BLOCK;
    memcpy(tail, PC_GAMEID_MAGIC, PC_GAMEID_MAGIC_BYTES);
    memcpy(tail + PC_GAMEID_ID_AT, &id, sizeof id);
}

#ifndef _WIN32
/* xg_gameplay_test links the game objects on hosts with section GC. */
GameState gameState;
s16 battleScriptGameStateVars[20];
s32 g_playTimeInVsync, fieldBootedOnce;
u8 menuReturnState0, gearPilotIds[20], discChangeSaveActive;
static MenuContext_33C drawFlags;
static MenuContext menu = {.m33C_drawFlags = &drawFlags};
MenuContext* gMenuContext = &menu;
#if VERSION_JP
void buildSaveSummary(MenuSaveSummary* summary);
#else
void buildSaveSummary(MenuSaveSummary* summary, s32 unused, u8 slot);
#endif
s32 getCurrentDiscNumber(void) { return 1; }

static int taken, freed, takenBefore, freedBefore;
static s32 dir = 4, sub = 2;
static int readTicks;

s32 pcHeapRequestBytes(s32 size) { return size; }
s32 pcHeapRequest(s32 size, s32 retail) { return size; }
s32 pcHeapRequestType(const char* name, s32 size) { return size; }
void flagAllocation(void* p) {}
void unflagAllocation(void* p) {}
void traceNextAlloc(s32 type) {}
void pcGameTextInit(void) {}

void* allocateHeap(s32 size, s32 flags) {
    void* p = calloc(1, size);
    if (!p) abort();
    taken++;
    return p;
}

s32 freeHeap(void* p) {
    EXPECT(p != NULL);
    free(p);
    freed++;
    return 0;
}

/* Bank 27 gives the game's encoder and decoder one short and one wide glyph. */
static const u8 codes[0x144 * 2] = {[2 * 5 + 1] = 0x31, [2 * 0x120] = 0x91, [2 * 0x120 + 1] = 0x45};
static const u8 pilotName[] = {0x31, 0x91, 0x45, 0};
static const u8 gearName[] = {0x91, 0x45, 0x31, 0};
static u8 continuedNames[sizeof gameState.m0_names];

static void initNames(void) {
    static u16 font[7] = {[2] = 0x80};
    u32* text = allocateHeap(29 * sizeof(u32) + sizeof codes, 1);
    text[0] = 28;
    text[28] = 29 * sizeof(u32);
    memcpy(text + 29, codes, sizeof codes);
    initFontAndTextBundle((u8*)font, text);
}

/* Run the card's range checks with unknown part limits, so the loader must
 * also check every part against the sizes it reads from the item bundle. */
s32 pcCardSaveLoadOk(const u8* block) {
    const CardSaveTables tables = {.codes = codes};
    return cardSaveCheck(block, &tables, NULL);
}

s32 getCurrentDirectory(s32* d, s32* s) { *d = dir; *s = sub; return 0; }
s32 setCurrentDirectory(s32 d, s32 s) { dir = d; sub = s; return 0; }
s32 getFileSizeAligned(s32 file) { return 0x800; }
s32 waitReadCompletion(s32 mode) {
    g_playTimeInVsync += readTicks; /* the wait can yield to vsyncCallback */
    return 0;
}

/* The menu's four tables, each stored as a size and plain records. */
static const MenuGearFrame frames[2] = {[1] = {.m4_hp = 5200}};
static const MenuGearArmor armors[3] = {[2] = {.m8_defence = 310}};
static const MenuGearEngine engines[4] = {[3] = {.m6_fuel = 1200}};
static const MenuGearAccessory accessories[5] = {[4] = {.mD_defence = 17}};

s32 readFile(s32 file, void* dest, s32 a2, s32 a3) {
    static const struct { const void* data; size_t size; } parts[] = {
        {frames, sizeof frames}, {armors, sizeof armors}, {engines, sizeof engines}, {accessories, sizeof accessories}
    };
    EXPECT(dir == 0x10 && sub == 0 && file == 2);
    u32* bundle = dest;
    u32* part = bundle + 21;
    bundle[0] = 20;
    for (int i = 0; i < 4; i++) {
        bundle[17 + i] = (u8*)part - (u8*)dest;
        *part++ = parts[i].size;
        memcpy(part, parts[i].data, parts[i].size);
        part += parts[i].size / sizeof(u32);
    }
    return 0;
}

u8* mallocAndDecompress(void* src, s32 flags) {
    u32* part = src;
    return memcpy(allocateHeap(*part, flags), part + 1, *part);
}

static void checksum(u8* block) {
    u8 sum = 0;
    for (int i = CARD_SAVE_DATA; i < CARD_BLOCK - 1; i++) sum += block[i];
    block[CARD_BLOCK - 1] = sum;
}

static void makeSave(u8* block, u16 field) {
    MenuSaveGame save = {0};
    memset(&gameState, 0, sizeof gameState);
    for (int i = 0; i < 11; i++) {
        gameState.m26C_party[i] = (GameStateCharacter){
            .m62_Level = 20 + i, .m63_Level2 = 10 + i, .m4C_HP = 800 + i,
            .m44_expToNextLevel = 400, .m48_expToNextLevel2 = 300, .mA0_gearNum = i
        };
        gameState.m16C0_abilities[i].m17_energyPerTurn = 5;
    }
    memcpy(gameState.m0_names[0], pilotName, sizeof pilotName);
    gameState.m0_names[1][0] = 0x31; /* shorter than the name before it */
    memcpy(gameState.m0_names[30], gearName, sizeof gearName);
    gameState.m978_gears[19] = (GameStateGear){
        .m2_frame = 1, .m8_armor = 2, .m3_engine = 3, .m9_accessorySlots = {0, 0, 4},
        .m60_hp = 2700, .m38_fuel = 450
    };
    gameState.m1D34_currentParty[1] = 3;
    gameState.m1D34_currentParty[2] = 10;
    memcpy(drawFlags.m30_partyMemberId, gameState.m1D34_currentParty, 3);
    gameState.m2026_inventory0Ids[7] = 18;
    gameState.m1F90_inventory0Counts[7] = 9;
    gameState.m1924_gold = 123456;
    gameState.m1930_fieldVarsBackup[42] = 13;
    gameState.m1930_fieldVarsBackup[511] = 0xCAFE;
    gameState.m231A_fieldID = field;
    gameState.m231C_cameraYaw = 0xA00;
    gameState.m2320_worldmapMode = 6;
    gameState.m1820_worldmapPosition[0] = 0x3456;
    gameState.m2322_previouslyPlayingMusic = 27;
    for (int i = 0; i < 16; i++) battleScriptGameStateVars[i] = i + 100;
    g_playTimeInVsync = 654321;
    /* The menu encodes the names, calls buildSaveGameData, then decodes them. */
#if VERSION_JP
    buildSaveSummary(&save.m0_summary);
#else
    buildSaveSummary(&save.m0_summary, 0, 1);
#endif
    /* The menu just ran the same decoder as Continue, including the bytes
     * after the terminator that are part of a save state's gameState. */
    memcpy(continuedNames, gameState.m0_names, sizeof continuedNames);
    memcpy(block + CARD_SAVE_DATA, &save, sizeof save);
    checksum(block);
}

static void beforeLoad(void) {
    memset(&gameState, 0xA5, sizeof gameState);
    memset(battleScriptGameStateVars, 0x55, sizeof battleScriptGameStateVars);
    gameState.m231A_fieldID = 4;
    g_playTimeInVsync = 123;
    fieldBootedOnce = 0;
    menuReturnState0 = 1;
    pcGameIdLoadTail(boot + CARD_SAVE_DATA);
    takenBefore = taken;
    freedBefore = freed;
}

static void checkCleanup(int blocks) {
    EXPECT(taken - takenBefore == blocks);
    EXPECT(freed - freedBefore == blocks);
    EXPECT(dir == 4 && sub == 2);
}

static void checkBoot(void) {
    EXPECT(gameState.m231A_fieldID == 4);
    EXPECT(g_playTimeInVsync == 123);
    EXPECT(portGameId() == BOOT_ID && !portGameCleared() && !portGameFresh());
    EXPECT(fieldBootedOnce == 0 && menuReturnState0 == 1);
}

static void roomLoad(void) {
    static const u16 pilotCodes[] = {5, 0x120, 0}, gearCodes[] = {0x120, 5, 0};
    EXPECT(!memcmp(room + CARD_SAVE_NAMES, pilotCodes, sizeof pilotCodes));
    EXPECT(!memcmp(room + CARD_SAVE_DATA + offsetof(MenuSaveGame, m100_gearNames) + 19 * sizeof(MenuName),
                   gearCodes, sizeof gearCodes));
    beforeLoad();
    EXPECT(pcLoadSaveState(room) == 1);
    checkCleanup(6);
    EXPECT(gameState.m1D34_currentParty[2] == 10 && gameState.m26C_party[10].m4C_HP == 810);
    EXPECT(gameState.m26C_party[0].m62_Level == 20 && gameState.m16C0_abilities[0].m17_energyPerTurn == 5);
    const GameStateGear* gear = &gameState.m978_gears[19];
    EXPECT(gear->m2_frame == 1 && gear->m8_armor == 2 && gear->m3_engine == 3 && gear->m9_accessorySlots[2] == 4);
    EXPECT(gear->m60_hp == 2700 && gear->m64_maxHp == 5200);
    EXPECT(gear->m38_fuel == 450 && gear->m3A_maxFuel == 1200);
    EXPECT(gear->m70_defence == 310 && gear->m40_accessoryDefence == 17);
    EXPECT(gameState.m2026_inventory0Ids[7] == 18 && gameState.m1F90_inventory0Counts[7] == 9);
    EXPECT(gameState.m1924_gold == 123456 && gameState.m1930_fieldVarsBackup[511] == 0xCAFE);
    EXPECT(!memcmp(gameState.m0_names[0], pilotName, sizeof pilotName));
    EXPECT(!memcmp(gameState.m0_names[30], gearName, sizeof gearName));
    EXPECT(!memcmp(gameState.m0_names, continuedNames, sizeof continuedNames));
    for (int i = 0; i < 16; i++) EXPECT(battleScriptGameStateVars[i] == i + 100);
    EXPECT(battleScriptGameStateVars[16] == 0x5555);
    EXPECT(g_playTimeInVsync == 654321 && portGameId() == SAVE_ID && portGameCleared());
    EXPECT(gameState.m231A_fieldID == 0xC123 && gameState.m2320_worldmapMode == 13);
    EXPECT(gameState.m2322_previouslyPlayingMusic == 27 && gameState.m231C_cameraYaw == 0xA00);
    EXPECT(fieldBootedOnce == 1 && menuReturnState0 == 2);
}

static void worldMapLoad(void) {
    u8 map[CARD_BLOCK] = {0}; /* a save without a port tail */
    makeSave(map, 0x400);
    beforeLoad();
    EXPECT(pcLoadSaveState(map) == 1);
    checkCleanup(6);
    EXPECT(gameState.m231A_fieldID == 0x400 && gameState.m1930_fieldVarsBackup[42] == 13);
    EXPECT(gameState.m2320_worldmapMode == 6);
    EXPECT(gameState.m1820_worldmapPosition[0] == 0x3456 && gameState.m231C_cameraYaw == 0xA00);
    EXPECT(g_playTimeInVsync == 654321 && fieldBootedOnce == 1 && menuReturnState0 == 2);
    EXPECT(portGameId() == 0 && !portGameFresh() && !portGameCleared());
}

static void gauntletLoad(void) {
    beforeLoad();
    EXPECT(pcGauntletRestoreSave(room) == 1);
    checkCleanup(6);
    checkBoot();
    EXPECT(gameState.m2320_worldmapMode == 6 && gameState.m978_gears[19].m64_maxHp == 5200);
    EXPECT(!memcmp(gameState.m0_names[0], pilotName, sizeof pilotName));
    EXPECT(battleScriptGameStateVars[15] == 115);
}

static void refused(const u8* block, int blocks) {
    beforeLoad();
    GameState before;
    s16 vars[20];
    memcpy(&before, &gameState, sizeof before);
    memcpy(vars, battleScriptGameStateVars, sizeof vars);
    EXPECT(pcLoadSaveState(block) == 0);
    checkCleanup(blocks);
    checkBoot();
    EXPECT(!memcmp(&before, &gameState, sizeof before));
    EXPECT(!memcmp(vars, battleScriptGameStateVars, sizeof vars));
}

static void damagedSaves(void) {
    u8 bad[CARD_BLOCK];
    refused(NULL, 0);
    memcpy(bad, room, sizeof bad);
    bad[CARD_BLOCK - 1] ^= 1;
    refused(bad, 0);
    bad[CARD_SAVE_PARTY + offsetof(GameStateCharacter, m62_Level)] = 0;
    checksum(bad);
    refused(bad, 0);
    static const struct { size_t offset; u8 limit; } parts[] = {
        {offsetof(GameStateGear, m2_frame), 2}, {offsetof(GameStateGear, m8_armor), 3},
        {offsetof(GameStateGear, m3_engine), 4}, {offsetof(GameStateGear, m9_accessorySlots[0]), 5},
        {offsetof(GameStateGear, m9_accessorySlots[1]), 5}, {offsetof(GameStateGear, m9_accessorySlots[2]), 5}
    };
    for (size_t i = 0; i < sizeof parts / sizeof parts[0]; i++) {
        memcpy(bad, room, sizeof bad);
        bad[CARD_SAVE_DATA + offsetof(MenuSaveGame, m99C_gears[19].m0_equip) + parts[i].offset] = parts[i].limit;
        checksum(bad);
        refused(bad, 2); /* raw file and relocated table only */
    }
}
#endif

int main(void) {
    putId(boot, BOOT_ID);
    putId(room, SAVE_ID);
    pcGameIdLoadTail(room + CARD_SAVE_DATA);
    pcGameIdSetCleared(1);
    pcGameIdSaveTail(room + CARD_SAVE_DATA);
    pcGameIdLoadTail(boot + CARD_SAVE_DATA);
    CHECK(portGameId() == BOOT_ID && !portGameCleared());
    pcGameIdLoadTail(room + CARD_SAVE_DATA);
    CHECK(portGameId() == SAVE_ID && portGameCleared());
#ifndef _WIN32
    initNames();
    makeSave(room, 0xC123);
    gauntletLoad();
    readTicks = 3;
    roomLoad();
    worldMapLoad();
    damagedSaves();
    freeTextBundle();
    EXPECT(taken == freed);
#endif
    printf("loadsave: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
