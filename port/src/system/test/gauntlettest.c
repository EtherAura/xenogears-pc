/* Gauntlets: the plan, settings and records (port/src/system/gauntlet.c) and
 * the game's side (port/src/game/main/gauntlet.c) with synthetic game state:
 * the parties, the skips, the chain from fight to fight, a retry, the run's
 * end putting everything back, the recoveries, items and loaded rounds. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "common.h"
#include "main/game_state.h"
#include "pc_gameplay.h"
#include "pc_photo.h"
#include "system/arena.h"
#include "system/gameplay.h"
#include "system/gauntlet.h"
#include "system/settings.h"
#include "system/stateimage.h"
#include "card/saves.h"
#include "test/env.h"

static int checks;
#include "test/check.h"

static uint32_t clock_;
static unsigned clockReads;
static int drawing;
int pcPhotoDrawing(void) { return drawing; }
uint32_t hwVSyncCount(void) { clockReads++; return clock_; }
/* Give the headless start the same made-up bosses as the menu. */
static PcGauntletBoss bosses[4];
static int scans;
struct XgGauntletScan { int count; };
XgGauntletScan* xgGauntletScanBegin(void) {
    static XgGauntletScan scan = {4};
    scans++;
    return &scan;
}
int xgGauntletScanStep(XgGauntletScan* s, int budget) {
    (void)s, (void)budget;
    return 1;
}
int xgGauntletScanResult(XgGauntletScan* s, PcGauntletBoss** out) {
    *out = malloc(sizeof bosses);
    if (!*out) return 0;
    memcpy(*out, bosses, sizeof bosses);
    return s->count;
}
void xgGauntletScanFree(XgGauntletScan* s) { (void)s; }
#ifdef _WIN32
int pcGauntletGameRoster(unsigned char* ids, unsigned char* hasGear, unsigned char* names, unsigned char* party) {
    (void)ids, (void)hasGear, (void)names, (void)party;
    return 0;
}
#endif

#ifndef _WIN32
#include "statehostile.h" /* the waiting game's gauntlet state, loaded unchanged */

static int notices;
static char notice[128];
void presentNotice(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(notice, sizeof notice, fmt, ap);
    va_end(ap);
    notices++;
}

GameState gameState;
u8 overlayStateSaveBlock[0x8000];
s32 savedPartyIsOnGear[3];
u8 battleConfigs[0x220];
u8 requestedBattleConfig, battleTransitionEffect, battleInitVar0, battleInitVar1;
u16 D_8006F94E;
static int armed;
s32 pcRetryArmed(void) { return armed; }
void pcGauntletCarry(GameState* g, const GameState* now, s32 recovery, u32 knockedOut);
int pcGauntletStartState(void);
int pcGauntletBootMode(void);

static int kept, restart, resume, online;
int netplayActive(void) { return online; }
int stateKept(void) { return kept; }
int stateBusy(void) { return restart || resume; }
int stateRestartAvailable(const char** why) {
    if (why) *why = NULL;
    return !stateBusy() && !kept;
}
void softReboot(void) {}
void stateRequestRestart(int keep, void (*entry)(void)) { restart = keep && entry == softReboot; }
void stateRequestReturn(void) { resume = kept; }
static int waiting; /* for the first fight's picture (matchwait.h) */
void matchWaitBegin(void) { waiting = 1; }
void matchWaitEnd(void) { waiting = 0; }
int cardGameSaveRead(const uint8_t* block, CardGameSave* save) {
    if (block[0] != 1) return 0;
    save->disc = block[3];
    save->progress = block[2];
    save->joined = (1 << 4) | (1 << 2);
    save->party[0] = 4;
    save->party[1] = save->party[2] = 255;
    return 1;
}
static int restores, applies, withGears, noCodes;
static XgPartyRecord applied;
int pcGauntletRestoreSave(const unsigned char* block) {
    restores++;
    gameState.m26C_party[4].m4C_HP = block[1];
    gameState.m1930_fieldVarsBackup[0] = block[2];
    return block[0] == 1;
}
int xgPartyGameCodes(uint8_t codes[XG_PARTY_CODE_TABLE]) {
    codes[0] = 42;
    return !noCodes;
}
int xgPartyCheck(const XgPartyRecord* party, const uint8_t* codes, XgPartyWhy* why) {
    (void)why;
    if (!codes || codes[0] != 42) return XG_PARTY_NO_CODES;
    return party->m0_format == XG_PARTY_FORMAT ? XG_PARTY_OK : XG_PARTY_BAD_HEADER;
}
/* As the port's own: the members and the item lists. A hero's Gear (heroHas) has 100 HP and 10 fuel a level. */
void pcArenaPartyFromRecord(const XgPartyRecord* party, int gears) {
    applies++;
    applied = *party;
    withGears = gears;
    memcpy(gameState.m1D34_currentParty, party->m4_members, 3);
    memcpy(gameState.m22B8_ammoCounts, party->m358_ammoTable, sizeof gameState.m22B8_ammoCounts);
    memset(gameState.m22B1_isOnGear, 0, 3);
    memset(gameState.m1D9C_inventory1Ids, 0, sizeof gameState.m1D9C_inventory1Ids);
    memset(gameState.m1D38_inventory1Counts, 0, sizeof gameState.m1D38_inventory1Counts);
    for (int i = 0; i < XG_PARTY_ITEMS; i++) {
        gameState.m2026_inventory0Ids[i] = party->m298_itemIds[i];
        gameState.m1F90_inventory0Counts[i] = party->m2C8_itemCounts[i];
        gameState.m1D9C_inventory1Ids[i] = party->m2F8_ammoIds[i];
        gameState.m1D38_inventory1Counts[i] = party->m328_ammoCounts[i];
    }
    for (int k = 0; k < party->m3_count; k++) {
        GameStateCharacter* c = &gameState.m26C_party[party->m4_members[k]];
        const GameStateCharacter* made = (const GameStateCharacter*)party->m10_characters[k];
        if (made->m62_Level == 0) continue; /* a record of launchRecord's: world's members stay */
        *c = *made;
        if (c->mA0_gearNum >= 20) continue;
        GameStateGear* gear = &gameState.m978_gears[c->mA0_gearNum];
        memcpy(gear, party->m3B8_gearEquip[k], XG_PARTY_GEAR_EQUIP);
        gear->m60_hp = gear->m64_maxHp = c->m62_Level * 100;
        gear->m38_fuel = gear->m3A_maxFuel = c->m62_Level * 10;
    }
}

/* Made-up heroes. A boss at story step s is met at level 10 + s. At level L a member has 10 HP a level and one EP;
 * member 2 has Gear 2 and from level 30 Gear 12, member 4 (the one with rounds) Gear 4 from level 40. Item 1 is on sale
 * from the start, 4 in its place from level 20, 6 from 30; the rounds of the first gun are 0x32, from level 30 0x33,
 * those of the last 0x40. Weapon 9 goes with level 30 and up. */
static int cannotMake; /* a level at which there is no party */
static XgHeroTables heroTables;
const XgHeroTables* xgHeroGameTables(void) { return &heroTables; }
int xgHeroStoryLevel(int progress) { return 10 + progress; }
int xgHeroShopLevel(int level, XgHeroShops shops) { return shops == XG_HERO_BEST ? 99 : level; }
int xgHeroLevelOf(const XgHeroLoadout* loadout, int k) {
    return loadout->levels[k] ? loadout->levels[k] : loadout->party.level;
}
int xgHeroRefit(const XgHeroTables* t, int member, int level, XgHeroHand* hand) {
    (void)t, (void)member;
    if (hand->place[XG_HERO_WEAPON] != XG_HERO_THING(9) || level >= 30) return 0;
    hand->place[XG_HERO_WEAPON] = XG_HERO_FITTING;
    return 1;
}
int xgHeroSupplyKind(int id) { return id == 1 || id == 4 ? 0 : id == 6 ? 1 : -1; }
int xgHeroMakeLoadout(XgPartyRecord* out, const XgHeroTables* t, const XgHeroLoadout* loadout, const uint8_t* codes,
                      XgPartyWhy* why) {
    int highest = 0, items = 0, boxes = 0, number = loadout->items == XG_HERO_ITEMS_PLENTY ? 9 : 3;
    memset(out, 0, sizeof *out);
    snprintf(why->text, sizeof why->text, "none at this level");
    if (t != &heroTables || codes == NULL || codes[0] != 42) return XG_PARTY_NO_CODES;
    if (loadout->party.level == cannotMake || loadout->party.members[0] == loadout->party.members[1]) return XG_PARTY_BAD_MEMBERS;
    out->m0_format = XG_PARTY_FORMAT;
    memset(out->m4_members, XG_PARTY_NONE, sizeof out->m4_members);
    for (int k = 0; k < XG_PARTY_MEMBERS && loadout->party.members[k] != XG_PARTY_NONE; k++) {
        int id = loadout->party.members[k], level = xgHeroLevelOf(loadout, k), weapon = loadout->hand[k].place[XG_HERO_WEAPON];
        GameStateCharacter* c = (GameStateCharacter*)out->m10_characters[k];
        if (weapon && level < 30) return XG_PARTY_BAD_LOADOUT;
        if (level > highest) highest = level;
        out->m4_members[out->m3_count++] = (unsigned char)id;
        c->m62_Level = (u8)level;
        c->m4C_HP = c->m4E_MaxHP = (u16)(level * 10);
        c->m50_MP = c->m52_MaxMP = (u16)level;
        c->m6A_weaponModifier[0] = weapon ? 9 : 0;
        c->mA0_gearNum = id == 2 ? (level < 30 ? 2 : 12) : id == 4 && level >= 40 ? 4 : 0xFF;
        if (id != 4) continue;
        c->m6F_equipment[0] = out->m2F8_ammoIds[boxes++] = level < 30 ? 0x32 : 0x33;
        c->m6F_equipment[3] = out->m2F8_ammoIds[boxes++] = 0x40;
        out->m3B8_gearEquip[k][offsetof(GameStateGear, m4_slotItem[0])] = 0x34;
        out->m3B8_gearEquip[k][offsetof(GameStateGear, m4_slotItem[3])] = 0x3a;
        memset(out->m358_ammoTable, 100, sizeof out->m358_ammoTable);
    }
    out->m298_itemIds[items++] = highest < 20 ? 1 : 4;
    if (highest >= 30) out->m298_itemIds[items++] = 6;
    if (loadout->items == XG_HERO_ITEMS_NONE) memset(out->m298_itemIds, items = 0, sizeof out->m298_itemIds);
    memset(out->m2C8_itemCounts, number, (size_t)items);
    memset(out->m328_ammoCounts, 9, (size_t)boxes);
    return XG_PARTY_OK;
}
void pcGauntletStartMusic(int id) { (void)id; }

static void boss(int i, int disc, int field, int config, int gear, int fill) {
    PcGauntletBoss* b = &bosses[i];
    memset(b, 0, sizeof *b);
    b->disc = disc, b->field = field, b->config = config, b->gear = gear, b->story = i * 10;
    b->music = i == 0 ? 29 : -1;
    memset(b->table, fill, sizeof b->table);
    snprintf(b->name, sizeof b->name, "Boss %d", i);
}

/* Characters 0, 2 and 4 with the party; 0 and 2 with a Gear (4 without). */
static void world(void) {
    memset(&gameState, 0, sizeof gameState);
    gameState.m1D30_partyMemberBitField = 1 << 0 | 1 << 2 | 1 << 4;
    gameState.m1D32_partyFrameMask = 0x7FF;
    gameState.m1D34_currentParty[0] = 0, gameState.m1D34_currentParty[1] = 2, gameState.m1D34_currentParty[2] = 4;
    for (int c = 0; c < 11; c++) {
        gameState.m26C_party[c].mA0_gearNum = c == 4 ? 0xFF : c;
        gameState.m26C_party[c].m4E_MaxHP = 1000, gameState.m26C_party[c].m4C_HP = 600;
        gameState.m26C_party[c].m52_MaxMP = 100, gameState.m26C_party[c].m50_MP = 40;
        gameState.m26C_party[c].m3C_experience = 5000;
    }
    for (int g = 0; g < 20; g++) {
        gameState.m978_gears[g].m64_maxHp = 10000, gameState.m978_gears[g].m60_hp = 7000;
        gameState.m978_gears[g].m3A_maxFuel = 2000, gameState.m978_gears[g].m38_fuel = 900;
    }
    gameState.m2026_inventory0Ids[0] = 1, gameState.m1F90_inventory0Counts[0] = 5;
    gameState.m2026_inventory0Ids[1] = 7, gameState.m1F90_inventory0Counts[1] = 2;
    gameState.m1924_gold = 300;
    gameState.m22B1_isOnGear[0] = 0;
    memset(overlayStateSaveBlock, 0x5A, sizeof overlayStateSaveBlock);
    memset(battleConfigs, 0x77, sizeof battleConfigs);
    requestedBattleConfig = 3, battleTransitionEffect = 2, battleInitVar0 = 0, battleInitVar1 = 0;
    D_8006F94E = 22;
}

static int autostart(void) {
    int order[] = {2, 1};
    pcGauntletSetCustom(bosses, order, 2);
    testSetEnv("XG_GAUNTLET_AUTOSTART", "0");
    testSetEnv("XG_GAUNTLET_MAX", "1");
    pcGauntletSetTimer(1);
    CHECK(!pcGauntletClock(NULL, NULL) && scans == 0); /* looking must not poll the test start */
    pcGauntletSetTimer(0);
    drawing = 1;
    CHECK(pcGauntletState() == PC_GAUNTLET_IDLE && scans == 0);
    drawing = 0;
    CHECK(pcGauntletState() == PC_GAUNTLET_WAITING && scans == 1);
    CHECK(pcGauntletStartBattle() && requestedBattleConfig == 15 && !restart && !pcGauntletLaunchActive());
    pcGauntletBattleSetup();
    CHECK(!memcmp(gameState.m1D34_currentParty, (u8[]){0, 2, 4}, 3) && !applies && !restores);
    CHECK(pcGauntletFight(1, NULL, NULL, NULL) < 0);
    CHECK(pcGauntletOver(0x40, 0, 0, 0) && pcGauntletBattleEnd() == 1 && !resume);
    CHECK(pcGauntletState() == PC_GAUNTLET_IDLE && scans == 1);
    return 0;
}

/* Compare every byte of the standalone fight and the gauntlet's setup.
 * Only the gauntlet adds the flag that skips the rewards window. */
static int standalone(void) {
    static const struct {
        u8 set, flags, event, first, expectedFlags, rankar;
    } cases[] = {
        {12, 0xC1, 4, 0x80, 0xC1, 0},
        {11, 0x90, 4, 0x80, 0x80, 0}, /* the right set and event number, no event flag */
        {12, 0xB8, 4, 0x80, 0x88, 0},
        {11, 0xA0, 3, 0x80, 0x80, 0},
        {11, 0xA0, 4, 0x81, 0x80, 0},
        {11, 0xA0, 4, 0x80, 0x80, 1},
        {11, 0xF7, 4, 0x80, 0xC7, 1},
    };
    PcGauntletRoster roster;
    pcGauntletRoster(&roster);
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        PcGauntletBoss b = bosses[0];
        u8* cfg = b.table + 0x20 * b.config;
        for (int j = 0; j < 0x20; j++) cfg[j] = (u8)(j + 1);
        cfg[0] = cases[i].set;
        cfg[1] = cases[i].flags;
        cfg[3] = cases[i].event;
        cfg[8] = cases[i].first;
        u8 alone[0x20], want[0x20];
        memcpy(alone, cfg, sizeof alone);
        memcpy(want, cfg, sizeof want);
        want[1] = cases[i].expectedFlags;
        if (cases[i].rankar) {
            want[8] = 0x84;
            want[9] = want[10] = want[11] = 0xFF;
        }
        pcGauntletAlone(alone);
        CHECK(!memcmp(alone, want, sizeof want));
        CHECK(pcGauntletBegin("story", &b, (int[]){0}, 1, &roster) == 1 && pcGauntletStartBattle());
        pcGauntletBattleSetup();
        want[1] |= 0x08;
        CHECK(!memcmp(battleConfigs + 0x20 * b.config, want, sizeof want));
        CHECK(pcGauntletOver(0x40, 0, 0, 0) && pcGauntletBattleEnd() == 1);
    }
    return 0;
}

static int plan(void) {
    PcGauntletRoster r;
    unsigned char p[3];
    int picks[8];
    pcGauntletRoster(&r);
    CHECK(r.count == 3 && r.ids[0] == 0 && r.ids[1] == 2 && r.ids[2] == 4);
    CHECK(r.hasGear[0] && r.hasGear[1] && !r.hasGear[2]);
    CHECK(r.party[0] == 0 && r.party[1] == 2 && r.party[2] == 4);
    /* Presets: story is every boss in order; character and gear filter. */
    CHECK(pcGauntletSelect(PC_GAUNTLET_STORY, bosses, 4, picks, 8) == 4 && picks[3] == 3);
    CHECK(pcGauntletSelect(PC_GAUNTLET_GEAR, bosses, 4, picks, 8) == 2 && picks[0] == 1 && picks[1] == 3);
    CHECK(pcGauntletSelect(PC_GAUNTLET_CHARACTER, bosses, 4, picks, 8) == 2 && picks[0] == 0 && picks[1] == 2);
    /* Story values 0, 10, unknown, 30. The last boss is on disc two. */
    bosses[2].story = -1;
    CHECK(pcGauntletUpTo(bosses, 4, 0, picks, 8) == 1 && picks[0] == 0);
    CHECK(pcGauntletUpTo(bosses, 4, 29, picks, 8) == 2 && picks[1] == 1);
    CHECK(pcGauntletUpTo(bosses, 4, 30, picks, 8) == 3 && picks[2] == 3);
    CHECK(pcGauntletUpTo(bosses, 4, 30, picks, 1) == 1 && picks[0] == 0);
    bosses[2].story = 20;
    static PcGauntletBoss many[PC_GAUNTLET_MAX + 1];
    int all[PC_GAUNTLET_MAX + 1];
    CHECK(pcGauntletUpTo(many, PC_GAUNTLET_MAX + 1, 0, all, PC_GAUNTLET_MAX + 1) == PC_GAUNTLET_MAX);
    int order[3] = {2, 0, 3};
    pcGauntletSetCustom(bosses, order, 3);
    CHECK(strcmp(settingsGet("gauntlet_custom"), "1-024-15,1-002-2,2-654-12") == 0);
    CHECK(pcGauntletSelect(PC_GAUNTLET_CUSTOM, bosses, 4, picks, 8) == 3 && picks[0] == 2 && picks[2] == 3);
    /* Parties: picked, else the current one; a Gear fight only members with a Gear. */
    CHECK(!pcGauntletPartyFor(&bosses[0], p));
    CHECK(pcGauntletFightParty(&bosses[0], &r, p) == 3 && p[2] == 4);
    CHECK(pcGauntletFightParty(&bosses[1], &r, p) == 2 && p[0] == 0 && p[1] == 2 && p[2] == 0xFF);
    unsigned char pick[3] = {4, 0xFF, 2};
    pcGauntletSetPartyFor(&bosses[0], pick);
    unsigned char only4[3] = {4, 0xFF, 0xFF};
    pcGauntletSetPartyFor(&bosses[3], only4);
    pcGauntletSetPartyFor(&bosses[0], pick); /* replaced, not repeated */
    CHECK(strcmp(settingsGet("gauntlet_parties"), "2-654-12=4.x.x;1-002-2=4.x.2") == 0);
    CHECK(pcGauntletPartyFor(&bosses[0], p) && p[0] == 4 && p[1] == 0xFF && p[2] == 2);
    CHECK(pcGauntletFightParty(&bosses[0], &r, p) == 2 && p[0] == 4 && p[1] == 2);
    CHECK(pcGauntletFightParty(&bosses[3], &r, p) == 0); /* a Gear fight, nobody with a Gear: skipped */
    return 0;
}

/* A run of bosses 0 (character), 1 (Gear), 3 (Gear: skipped): two fights. */
static int run(int recovery) {
    PcGauntletRoster r;
    int picks[3] = {0, 1, 3};
    pcGauntletSetRecovery(recovery);
    world();
    pcGauntletRoster(&r);
    CHECK(pcGauntletBegin("custom", bosses, picks, 3, &r) == 2);
    CHECK(pcGauntletBegin("again", bosses, picks, 3, &r) == 0); /* one at a time */
    int current, count, retries, skipped, quitting;
    CHECK(pcGauntletStatus(&current, &count, &retries, &skipped, &quitting) == PC_GAUNTLET_WAITING);
    CHECK(count == 2 && skipped == 1 && pcGauntletState() == 1);
    GameState before = gameState;
    u8 configs[0x220];
    memcpy(configs, battleConfigs, sizeof configs);
    /* The field starts it: fight 0's table and config. */
    clock_ = 1000;
    CHECK(pcGauntletStartBattle());
    CHECK(pcGauntletState() == 2 && requestedBattleConfig == 2 && battleConfigs[0] == 0x10 && battleInitVar1 == 0);
    drawing = 1;
    pcGauntletFinish(1);
    drawing = 0;
    CHECK(pcGauntletState() == PC_GAUNTLET_RUNNING); /* records() checks the file too */
    CHECK(pcGauntletFightMusic(0) == 29 && pcGauntletFightMusic(1) == -1 && pcGauntletFightMusic(2) == -1);
    CHECK(!pcGauntletStartBattle()); /* once */
    /* The field saves itself for the battle; battleMain sets the fight up. */
    memset(overlayStateSaveBlock, 0x33, 64);
    pcGauntletBattleSetup();
    CHECK(gameState.m1D34_currentParty[0] == 4 && gameState.m1D34_currentParty[1] == 2 &&
          gameState.m1D34_currentParty[2] == 0xFF);
    CHECK(gameState.m22B1_isOnGear[0] == 0 && gameState.m22B1_isOnGear[1] == 0);
    /* The battle: damage, an item used, a drop, EXP; character 4 knocked out. */
    gameState.m26C_party[4].m4C_HP = 1, gameState.m26C_party[2].m4C_HP = 900, gameState.m26C_party[2].m50_MP = 0;
    gameState.m1F90_inventory0Counts[0] = 3, gameState.m2026_inventory0Ids[2] = 9, gameState.m1F90_inventory0Counts[2] = 1;
    gameState.m26C_party[2].m3C_experience = 9999, gameState.m1924_gold = 900;
    gameState.m978_gears[2].m60_hp = 100;
    /* Won, a fight to come: the chain. */
    CHECK(pcGauntletOver(1, 0, 0, 1 << 4) == 1 && battleInitVar0 == 6); /* fight 1's config 5 + 1 */
    CHECK(pcGauntletBattleEnd() == 2 && pcGauntletCurrent() == 1);
    /* Nothing won; the items used stay used; the recovery. */
    CHECK(gameState.m26C_party[2].m3C_experience == 5000 && gameState.m1924_gold == 300);
    CHECK(gameState.m1F90_inventory0Counts[0] == 3 && gameState.m1F90_inventory0Counts[1] == 2 &&
          gameState.m1F90_inventory0Counts[2] == 0);
    CHECK(gameState.m1D34_currentParty[0] == 0); /* the party of before, until the next set-up */
    switch (recovery) {
    case PC_GAUNTLET_FULL:
        CHECK(gameState.m26C_party[4].m4C_HP == 1000 && gameState.m26C_party[2].m50_MP == 100);
        CHECK(gameState.m978_gears[2].m60_hp == 10000 && gameState.m978_gears[2].m38_fuel == 2000);
        break;
    case PC_GAUNTLET_NONE:
        CHECK(gameState.m26C_party[4].m4C_HP == 1 && gameState.m26C_party[2].m4C_HP == 900);
        CHECK(gameState.m26C_party[2].m50_MP == 0 && gameState.m978_gears[2].m60_hp == 100);
        break;
    case PC_GAUNTLET_25:
        CHECK(gameState.m26C_party[4].m4C_HP == 251 && gameState.m26C_party[2].m4C_HP == 1000);
        CHECK(gameState.m26C_party[2].m50_MP == 25 && gameState.m978_gears[2].m60_hp == 2600);
        CHECK(gameState.m978_gears[2].m38_fuel == 1400);
        break;
    case PC_GAUNTLET_50:
        CHECK(gameState.m26C_party[4].m4C_HP == 501 && gameState.m26C_party[2].m50_MP == 50);
        CHECK(gameState.m978_gears[2].m60_hp == 5100);
        break;
    case PC_GAUNTLET_REVIVE:
        CHECK(gameState.m26C_party[4].m4C_HP == 100 && gameState.m26C_party[2].m4C_HP == 900);
        CHECK(gameState.m26C_party[2].m50_MP == 0 && gameState.m978_gears[2].m60_hp == 100);
        break;
    }
    CHECK(!memcmp(overlayStateSaveBlock, "\x33\x33", 2)); /* the save block as the field left it */
    /* Fight 1 (a Gear fight): Gears for 0 and 2. */
    requestedBattleConfig = battleInitVar0 - 1, battleInitVar0 = 0;
    pcGauntletBattleSetup();
    CHECK(battleConfigs[0] == 0x11 && gameState.m1D34_currentParty[0] == 0 && gameState.m1D34_currentParty[1] == 2);
    CHECK(gameState.m22B1_isOnGear[0] == 1 && gameState.m22B1_isOnGear[1] == 1 && gameState.m22B1_isOnGear[2] == 0);
    /* A wipe and Retry: the retry's path, the run goes on. */
    armed = 1;
    CHECK(pcGauntletOver(0x81, 0, 1, 0) == 1);
    CHECK(pcGauntletBattleEnd() == -1);
    pcGauntletStatus(NULL, NULL, &retries, NULL, NULL);
    CHECK(retries == 1 && pcGauntletCurrent() == 1);
    armed = 0;
    battleInitVar0 = 0;
    pcGauntletBattleSetup();
    /* A battle event chains another battle of the fight: it goes on. */
    battleInitVar0 = 9;
    CHECK(pcGauntletOver(1, 0, 1, 0) == 1 && pcGauntletBattleEnd() == -1 && pcGauntletCurrent() == 1);
    battleInitVar0 = 0;
    /* Won the last: cleared; everything back, back to the field. */
    gameState.m1924_gold = 12345;
    clock_ = 1600;
    CHECK(pcGauntletOver(1, 0, 0, 0) == 1);
    CHECK(gameState.m1D34_currentParty[0] == 0 && gameState.m1D34_currentParty[2] == 4); /* finishBattle's preload */
    CHECK(pcGauntletBattleEnd() == 1);
    CHECK(!memcmp(&gameState, &before, sizeof before));
    CHECK(!memcmp(battleConfigs, configs, sizeof configs) && requestedBattleConfig == 3);
    CHECK(battleTransitionEffect == 2 && battleInitVar0 == 0 && battleInitVar1 == 0);
    CHECK(overlayStateSaveBlock[0] == 0x33); /* the field's save block from the battle's start */
    CHECK(pcGauntletState() == 0 && pcGauntletLastResult() == 1);
    return 0;
}

/* Game over (or an escape) ends the run: everything back, no record. */
static int ended(int running) {
    PcGauntletRoster r;
    int picks[2] = {0, 2};
    world();
    D_8006F94E = 0x405; /* the world map */
    pcGauntletRoster(&r);
    CHECK(pcGauntletBegin("story", bosses, picks, 2, &r) == 2);
    GameState before = gameState;
    CHECK(pcGauntletStartBattle());
    pcGauntletBattleSetup();
    gameState.m1924_gold = 1;
    armed = 0;
    CHECK(pcGauntletOver(running, 0, 0, 0) == 1 && battleInitVar0 == 0);
    CHECK(pcGauntletBattleEnd() == 3);
    CHECK(!memcmp(&gameState, &before, sizeof before) && pcGauntletLastResult() == 0);
    /* Quit after this fight, with one to come: the run ends after it, not cleared. */
    CHECK(pcGauntletBegin("story", bosses, picks, 2, &r) == 2);
    CHECK(pcGauntletStartBattle());
    pcGauntletBattleSetup();
    pcGauntletCancel();
    CHECK(pcGauntletOver(1, 0, 0, 0) == 1 && battleInitVar0 == 0 && pcGauntletBattleEnd() == 3);
    CHECK(pcGauntletLastResult() == 0);
    /* A story loss (a battle event's own outcome) counts as cleared. */
    CHECK(pcGauntletBegin("story", bosses, picks, 2, &r) == 2);
    CHECK(pcGauntletStartBattle());
    pcGauntletBattleSetup();
    CHECK(pcGauntletOver(0x81, 1, 0, 0) == 1 && battleInitVar0 == 16); /* boss 2's config 15 + 1 */
    CHECK(pcGauntletBattleEnd() == 2);
    pcGauntletBattleSetup();
    battleInitVar0 = 0;
    CHECK(pcGauntletOver(1, 0, 0, 0) == 1 && pcGauntletBattleEnd() == 3 && pcGauntletLastResult() == 1);
    /* Not in a run: the game's own. */
    CHECK(pcGauntletOver(1, 0, 0, 0) == 0 && pcGauntletBattleEnd() == -1);
    /* A waiting run can be cancelled. */
    CHECK(pcGauntletBegin("story", bosses, picks, 2, &r) == 2);
    pcGauntletCancel();
    CHECK(pcGauntletState() == 0 && !pcGauntletStartBattle());
    return 0;
}

static int records(const char* dir) {
    char path[1200];
    snprintf(path, sizeof path, "%s/gauntlets.json", dir);
    /* One per run cleared: the five recoveries' custom runs, then two story ones. */
    PcGauntletRecord rec[8];
    CHECK(pcGauntletRecords(rec, 8) == 7);
    CHECK(pcGauntletRecords(rec, 4) == 4);
    CHECK(strcmp(rec[0].gauntlet, "story") == 0 && rec[0].fights == 2 && strcmp(rec[1].gauntlet, "story") == 0);
    CHECK(strcmp(rec[2].gauntlet, "custom") == 0 && rec[2].vblanks == 600 && rec[2].retries == 1);
    CHECK(strcmp(rec[2].recovery, "revive") == 0 && strcmp(rec[2].difficulty, "normal") == 0 && rec[2].skipped == 1);
    CHECK(strcmp(rec[3].recovery, "50") == 0);
    FILE* f = fopen(path, "rb");
    CHECK(f != NULL);
    char text[8192];
    size_t got = fread(text, 1, sizeof text - 1, f);
    fclose(f);
    text[got] = 0;
    CHECK(text[0] == '[' && strstr(text, "\"bosses\":[\"1-002-2\",\"1-020-5\"]") != NULL);
    CHECK(strstr(text, "\"parties\":[[4,2],[0,2]]") != NULL);
    return 0;
}

#define BEST_REC(g, f, s, t, v, r, d, w)                                                                               \
    "{\"gauntlet\":\"" g "\",\"fights\":" #f ",\"skipped\":" #s ",\"retries\":" #t ",\"vblanks\":" #v                  \
    ",\"seconds\":1.0,\"recovery\":\"" r "\",\"difficulty\":\"" d "\",\"when\":\"" w "\",\"bosses\":[],\"parties\":[]}"

static int writeText(const char* path, const char* text) {
    FILE* f = fopen(path, "wb");
    CHECK(f != NULL);
    fputs(text, f);
    CHECK(fclose(f) == 0);
    return 0;
}

static int bestIs(const PcGauntletRecord* r, const char* g, int fights, unsigned vblanks, const char* recovery,
                  const char* difficulty, const char* when) {
    return strcmp(r->gauntlet, g) == 0 && r->fights == fights && r->vblanks == vblanks && r->skipped == 0 &&
           strcmp(r->recovery, recovery) == 0 && strcmp(r->difficulty, difficulty) == 0 && strcmp(r->when, when) == 0;
}

/* Best times (xg-b4db): the fastest unskipped run of each gauntlet, recovery, difficulty and fight count. */
static int bestTimes(const char* dir, const char* records_) {
    char path[1200];
    snprintf(path, sizeof path, "%s/best.json", dir);
    testSetEnv("XG_GAUNTLET_RECORDS", path);
    PcGauntletRecord best[16];
    remove(path);
    CHECK(pcGauntletBestTimes(best, 8) == 0); /* no file */
    if (writeText(path, "")) return 1;
    CHECK(pcGauntletBestTimes(best, 8) == 0); /* empty */
    if (writeText(path, "[\n]\n")) return 1;
    CHECK(pcGauntletBestTimes(best, 8) == 0); /* no records */
    if (writeText(path, "[\n"
                        BEST_REC("story", 2, 0, 0, 1000, "full", "normal", "A") ",\n"
                        BEST_REC("story", 2, 0, 0, 1200, "full", "normal", "slower") ",\n"
                        BEST_REC("story", 2, 0, 3, 900, "full", "normal", "B") ",\n"
                        BEST_REC("story", 2, 0, 0, 900, "full", "normal", "tie") ",\n"
                        BEST_REC("story", 2, 1, 0, 500, "full", "normal", "skipped") ",\n"
                        BEST_REC("story", 2, 0, 0, 1500, "full", "hard", "C") ",\n"
                        BEST_REC("story", 2, 0, 0, 800, "none", "normal", "D") ",\n"
                        "{garbage\n"
                        "not a record\n"
                        BEST_REC("story", 3, 0, 0, 2000, "full", "normal", "E") ",\n"
                        BEST_REC("gear", 1, 2, 0, 100, "50", "custom", "skipped") ",\n"
                        BEST_REC("custom", 2, 0, 0, 700, "revive", "normal", "F") ",\n"
                        BEST_REC("gear", 1, 0, 0, 300, "50", "custom", "G") ",\n"
                        BEST_REC("gear", 1, 0, 0, 350, "50", "custom", "slower") "\n"
                        "]\n")) return 1;
    CHECK(pcGauntletRecords(best, 8) == 8); /* the Cleared list reads the same file as before */
    CHECK(pcGauntletBestTimes(best, 8) == 6);
    CHECK(bestIs(&best[0], "story", 2, 900, "full", "normal", "B"));
    CHECK(best[0].retries == 3); /* the later tie had no retries */
    CHECK(bestIs(&best[1], "story", 3, 2000, "full", "normal", "E"));
    CHECK(bestIs(&best[2], "story", 2, 1500, "full", "hard", "C"));
    CHECK(bestIs(&best[3], "story", 2, 800, "none", "normal", "D"));
    CHECK(bestIs(&best[4], "gear", 1, 300, "50", "custom", "G"));
    CHECK(bestIs(&best[5], "custom", 2, 700, "revive", "normal", "F"));
    memset(best, 0, sizeof best);
    CHECK(pcGauntletBestTimes(best, 3) == 3); /* the first in that order */
    CHECK(bestIs(&best[0], "story", 2, 900, "full", "normal", "B"));
    CHECK(bestIs(&best[1], "story", 3, 2000, "full", "normal", "E"));
    CHECK(bestIs(&best[2], "story", 2, 1500, "full", "hard", "C"));
    CHECK(pcGauntletBestTimes(best, 0) == 0 && pcGauntletBestTimes(NULL, 8) == 0);

    /* The menu's run comes first. Unknown names sort last within each choice, by their bytes. */
    if (writeText(path, "[\n"
                        BEST_REC("saved-story-two", 1, 0, 0, 100, "full", "normal", "two") ",\n"
                        BEST_REC("arcade", 1, 0, 0, 100, "full", "normal", "arcade") ",\n"
                        BEST_REC("custom", 1, 0, 0, 100, "full", "normal", "custom") ",\n"
                        BEST_REC("gear", 1, 0, 0, 100, "full", "normal", "gear") ",\n"
                        BEST_REC("character", 1, 0, 0, 100, "full", "normal", "character") ",\n"
                        BEST_REC("story", 1, 0, 0, 100, "full", "normal", "story") ",\n"
                        BEST_REC("saved-story", 1, 0, 0, 100, "all", "normal", "all") ",\n"
                        BEST_REC("saved-story", 1, 0, 0, 100, "revive", "normal", "revive") ",\n"
                        BEST_REC("saved-story", 1, 0, 0, 100, "50", "normal", "50") ",\n"
                        BEST_REC("saved-story", 1, 0, 0, 100, "25", "normal", "25") ",\n"
                        BEST_REC("saved-story", 1, 0, 0, 100, "none", "normal", "none") ",\n"
                        BEST_REC("saved-story", 1, 0, 0, 100, "full", "easy", "easy") ",\n"
                        BEST_REC("saved-story", 1, 0, 0, 100, "full", "custom", "custom") ",\n"
                        BEST_REC("saved-story", 1, 0, 0, 100, "full", "hard", "hard") ",\n"
                        BEST_REC("saved-story", 1, 0, 0, 100, "full", "normal", "normal") "\n]\n")) return 1;
    CHECK(pcGauntletBestTimes(best, 16) == 15);
    CHECK(bestIs(&best[0], "saved-story", 1, 100, "full", "normal", "normal"));
    CHECK(bestIs(&best[1], "saved-story", 1, 100, "full", "hard", "hard"));
    CHECK(bestIs(&best[2], "saved-story", 1, 100, "full", "custom", "custom"));
    CHECK(bestIs(&best[3], "saved-story", 1, 100, "full", "easy", "easy"));
    CHECK(bestIs(&best[4], "saved-story", 1, 100, "none", "normal", "none"));
    CHECK(bestIs(&best[5], "saved-story", 1, 100, "25", "normal", "25"));
    CHECK(bestIs(&best[6], "saved-story", 1, 100, "50", "normal", "50"));
    CHECK(bestIs(&best[7], "saved-story", 1, 100, "revive", "normal", "revive"));
    CHECK(bestIs(&best[8], "saved-story", 1, 100, "all", "normal", "all"));
    CHECK(bestIs(&best[9], "story", 1, 100, "full", "normal", "story"));
    CHECK(bestIs(&best[10], "character", 1, 100, "full", "normal", "character"));
    CHECK(bestIs(&best[11], "gear", 1, 100, "full", "normal", "gear"));
    CHECK(bestIs(&best[12], "custom", 1, 100, "full", "normal", "custom"));
    CHECK(bestIs(&best[13], "arcade", 1, 100, "full", "normal", "arcade"));
    CHECK(bestIs(&best[14], "saved-story-two", 1, 100, "full", "normal", "two"));
    remove(path);
    testSetEnv("XG_GAUNTLET_RECORDS", records_);
    return 0;
}

static int clock(const char* dir, const char* records_) {
    char path[1200];
    snprintf(path, sizeof path, "%s/clock.json", dir);
    testSetEnv("XG_GAUNTLET_RECORDS", path);
    if (writeText(path, "[\n"
                        BEST_REC("story", 2, 0, 0, 1000, "full", "normal", "slower") ",\n"
                        BEST_REC("story", 2, 0, 0, 900, "full", "normal", "best") ",\n"
                        BEST_REC("story", 2, 1, 0, 100, "full", "normal", "skipped") ",\n"
                        BEST_REC("story", 2, 0, 0, 500, "full", "hard", "hard") ",\n"
                        BEST_REC("story", 2, 0, 0, 800, "none", "normal", "none") ",\n"
                        BEST_REC("story", 3, 0, 0, 700, "full", "normal", "three") ",\n"
                        BEST_REC("custom", 2, 0, 0, 400, "full", "normal", "custom") "\n]\n")) return 1;

    PcGauntletRoster r;
    int picks[] = {0, 1, 3};
    unsigned elapsed, best;
    world();
    pcGauntletRoster(&r);
    pcGauntletSetRecovery(PC_GAUNTLET_FULL);
    pcGauntletSetTimer(1);
    CHECK(!pcGauntletClock(&elapsed, &best)); /* idle */
    CHECK(pcGauntletBegin("story", bosses, picks, 2, &r) == 2);
    CHECK(!pcGauntletClock(&elapsed, &best)); /* waiting */
    clock_ = 1000;
    CHECK(pcGauntletTakeStart());
    CHECK(pcGauntletClock(&elapsed, NULL) && elapsed == 0);
    pcGauntletSetTimer(0);
    CHECK(!pcGauntletClock(&elapsed, &best));
    clock_ += 240;
    pcGauntletRetried();
    clock_ += 360;
    pcGauntletSetTimer(1);
    pcGauntletSetRecovery(PC_GAUNTLET_NONE); /* for the next run */
    CHECK(pcGauntletClock(NULL, NULL));
    CHECK(pcGauntletClock(&elapsed, &best) && elapsed == 600 && best == 900);
    clock_ -= 120; /* the hardware count can go back with a rewind */
    CHECK(pcGauntletClock(&elapsed, NULL) && elapsed == 480);
    clock_ += 120;
    pcGameplaySetHardMode(1);
    CHECK(pcGauntletClock(NULL, &best) && best == 500);
    pcGauntletSetAuto(1);
    CHECK(pcGauntletClock(&elapsed, &best) && elapsed == 600 && best == 0);
    pcGauntletSetAuto(0);
    CHECK(pcGauntletClock(NULL, &best) && best == 500);
    pcGameplaySetCheat(PC_CHEAT_KEEP_ITEMS, 1);
    CHECK(pcGauntletClock(NULL, &best) && best == 0);
    pcGameplaySetCheat(PC_CHEAT_KEEP_ITEMS, 0);
    CHECK(pcGauntletClock(NULL, &best) && best == 500);

    /* Cache a miss as well as a hit. Only a different group or a record
     * written by the game makes the clock read the file again. */
    pcGameplaySetHardMode(0);
    pcGameplaySetEnemyMultiplier(GAMEPLAY_ENEMY_HP, 150);
    CHECK(pcGauntletClock(NULL, &best) && best == 0);
    if (writeText(path, "[\n"
                        BEST_REC("story", 2, 0, 0, 200, "full", "custom", "new") ",\n"
                        BEST_REC("story", 2, 0, 0, 850, "full", "normal", "new") "\n]\n")) return 1;
    CHECK(pcGauntletClock(NULL, &best) && best == 0);
    pcGameplaySetEnemyMultiplier(GAMEPLAY_ENEMY_HP, 100);
    CHECK(pcGauntletClock(NULL, &best) && best == 850);
    if (writeText(path, "[\n" BEST_REC("story", 2, 0, 0, 450, "full", "normal", "faster") "\n]\n")) return 1;
    CHECK(pcGauntletClock(NULL, &best) && best == 850);
    pcGauntletFinish(1);
    CHECK(!pcGauntletClock(&elapsed, &best));
    pcGauntletSetRecovery(PC_GAUNTLET_FULL);
    CHECK(pcGauntletBegin("story", bosses, picks, 2, &r) == 2 && pcGauntletTakeStart());
    CHECK(pcGauntletClock(NULL, &best) && best == 450);
    pcGauntletFinish(0);
    CHECK(!pcGauntletClock(NULL, NULL));
    CHECK(pcGauntletBegin("story", bosses, picks, 3, &r) == 2 && pcGauntletTakeStart());
    CHECK(pcGauntletClock(NULL, &best) && best == 0); /* same group, but boss 3 was skipped */
    pcGauntletFinish(0);
    pcGauntletSetTimer(0);
    remove(path);
    testSetEnv("XG_GAUNTLET_RECORDS", records_);
    return 0;
}

/* A record supplies the party even for bosses with a party in the settings.
 * Start with a Gear fight on disc two, then one on foot on disc one. */
static int launchRecord(const char* dir, const char* records_) {
    char path[1200], name[64];
    snprintf(path, sizeof path, "%s/heroes.json", dir);
    testSetEnv("XG_GAUNTLET_RECORDS", path);
    remove(path);
    XgHeroLoadout heroes = {.party = {{7, 2, 5}, 1}, .items = XG_HERO_ITEMS_NONE};
    pcGauntletHeroName(&heroes, name, sizeof name);
    CHECK(!strcmp(name, "heroes-1-none"));
    heroes.party.level = 99;
    heroes.items = XG_HERO_ITEMS_PLENTY;
    heroes.hand[2].place[XG_HERO_PART_3] = XG_HERO_THING(0); /* even choosing an empty place counts */
    pcGauntletHeroName(&heroes, name, sizeof name);
    CHECK(!strcmp(name, "heroes-99-plenty-changed"));
    heroes.shops = XG_HERO_STRONGER;
    pcGauntletHeroName(&heroes, name, sizeof name);
    CHECK(!strcmp(name, "heroes-99-plenty-strong-changed"));
    heroes.shops = XG_HERO_STORY;
    XgHeroLoadout best = {.party = {{0, 1, 2}, 7}, .items = XG_HERO_ITEMS_FEW, .shops = XG_HERO_BEST};
    pcGauntletHeroName(&best, name, sizeof name);
    CHECK(!strcmp(name, "heroes-7-few-best"));
    best.levels[2] = 8; /* a level of one hero's own counts as a change */
    pcGauntletHeroName(&best, name, sizeof name);
    CHECK(!strcmp(name, "heroes-7-few-best-changed"));
    heroes.hand[2].place[XG_HERO_PART_3] = XG_HERO_FITTING;
    heroes.items = XG_HERO_ITEMS_FEW;

    int picks[] = {3, 0};
    XgPartyRecord party = {.m3_count = 3, .m4_members = {7, 2, 5}, .m298_itemIds = {6}, .m2C8_itemCounts = {3}};
    CHECK(!pcGauntletLaunchRecord(bosses, picks, 2, &party, 321, name)); /* bad header */
    party.m0_format = XG_PARTY_FORMAT;
    noCodes = 1;
    CHECK(!pcGauntletLaunchRecord(bosses, picks, 2, &party, 321, name));
    noCodes = 0;
    online = 1;
    CHECK(!pcGauntletLaunchRecord(bosses, picks, 2, &party, 321, name));
    online = 0;
    CHECK(!pcGauntletLaunchRecord(bosses, picks, 2, &party, 321, "bad\"name"));
    CHECK(!pcGauntletLaunchRecord(bosses, picks, 2, &party, -1, name));
    for (int k = 0; k < 3; k++) party.m10_characters[k][offsetof(GameStateCharacter, mA0_gearNum)] = 0xFF;
    CHECK(!pcGauntletLaunchRecord(bosses, picks, 1, &party, 321, name)); /* no pilot */
    CHECK(!restart && !pcGauntletLaunchActive() && !pcGauntletStartState() && !applies && !restores);

    enum { SKIP, CLEAR, HIGHER, CHANGED, COM, CHEAT, LOSS, ESCAPE, QUIT, LEAVE };
    pcGauntletSetRecovery(PC_GAUNTLET_25);
    for (int kind = SKIP; kind <= LEAVE; kind++) {
        int skip = kind == SKIP;
        if (!skip) {
            party.m10_characters[1][offsetof(GameStateCharacter, mA0_gearNum)] = 0;
            party.m10_characters[2][offsetof(GameStateCharacter, mA0_gearNum)] = 19;
        }
        heroes.party.level = kind == HIGHER ? 51 : 50;
        heroes.hand[0].place[XG_HERO_WEAPON] = kind == CHANGED ? XG_HERO_THING(2) : XG_HERO_FITTING;
        pcGauntletHeroName(&heroes, name, sizeof name);
        pcGauntletSetAuto(kind == COM);
        pcGameplaySetCheat(PC_CHEAT_KEEP_ITEMS, kind == CHEAT);
        XgPartyRecord chosen = party;
        int before = applies;
        CHECK(pcGauntletLaunchRecord(bosses, picks, 2, &chosen, 321, name) == 2 - skip && restart);
        CHECK(!pcGauntletLaunchRecord(bosses, picks, 2, &chosen, 321, name));
        CHECK(!pcGauntletStartState() && applies == before); /* still waiting for the kept game */
        memset(&chosen, 0, sizeof chosen);
        hostileTake(gauntletStateIo);
        kept = 1;
        restart = 0;
        world();
        CHECK(pcGauntletBootMode() == 2 && pcGauntletStartState());
        CHECK(applies == before + 1 && withGears && !restores && !memcmp(&applied, &party, sizeof party));
        CHECK(gameState.m1930_fieldVarsBackup[0] == 321 && !strcmp(pcGauntletName(), name));
        int skipped, retries;
        CHECK(pcGauntletStatus(NULL, NULL, NULL, &skipped, NULL) == PC_GAUNTLET_RUNNING && skipped == skip);
        CHECK(requestedBattleConfig == (skip ? 2 : 12) && battleTransitionEffect == 4);
        CHECK(gameState.m1F90_inventory0Counts[0] == 3 && gameState.m2026_inventory0Ids[0] == 6);
        clock_ += 100 + kind;
        pcGauntletBattleSetup();
        if (!skip) {
            CHECK(!memcmp(gameState.m1D34_currentParty, (u8[]){2, 5, 255}, 3));
            CHECK(!memcmp(gameState.m22B1_isOnGear, (u8[]){1, 1, 0}, 3));
        }
        if (kind == LEAVE) {
            pcGauntletLeave();
        } else if (kind == LOSS || kind == ESCAPE || kind == QUIT) {
            if (kind == QUIT) pcGauntletCancel();
            CHECK(pcGauntletOver(kind == LOSS ? 0x81 : kind == ESCAPE ? 0x40 : 1, 0, 0, 0));
            CHECK(pcGauntletBattleEnd() == 1);
        } else {
            if (!skip) {
                armed = 1;
                CHECK(pcGauntletOver(0x81, 0, 0, 0) && pcGauntletBattleEnd() == -1);
                armed = 0;
                pcGauntletStatus(NULL, NULL, &retries, NULL, NULL);
                CHECK(retries == 1 && pcGauntletCurrent() == 0);
                pcGauntletBattleSetup();
                gameState.m1F90_inventory0Counts[0]--;
                gameState.m978_gears[0].m60_hp = 100;
                CHECK(pcGauntletOver(1, 0, 0, 0) && battleInitVar0 == 3 && pcGauntletBattleEnd() == 2);
                CHECK(gameState.m1F90_inventory0Counts[0] == 2 && gameState.m978_gears[0].m60_hp == 2600);
                CHECK(gameState.m1930_fieldVarsBackup[0] == 321 && pcGauntletCurrent() == 1);
                battleInitVar0 = 0;
                pcGauntletBattleSetup();
            }
            CHECK(!memcmp(gameState.m1D34_currentParty, party.m4_members, 3));
            CHECK(!memcmp(gameState.m22B1_isOnGear, (u8[]){0, 0, 0}, 3));
            CHECK(pcGauntletOver(1, 0, 0, 0) && pcGauntletBattleEnd() == 1);
        }
        CHECK(resume && pcGauntletLaunchActive() && !pcGauntletStartState());
        CHECK(hostileLoad(gauntletStateIo, 0));
        kept = resume = 0;
        pcGauntletVBlank();
        CHECK(!pcGauntletLaunchActive() && pcGauntletLastResult() == (kind <= CHEAT));
        CHECK(pcGauntletState() == PC_GAUNTLET_IDLE && scans == 1);
    }
    PcGauntletRecord rec[10];
    CHECK(pcGauntletRecords(rec, 10) == 4); /* none for COM, cheats or unfinished runs */
    CHECK(rec[3].skipped == 1 && rec[3].fights == 1);
    CHECK(pcGauntletBestTimes(rec, 10) == 3);
    CHECK(!strcmp(rec[0].gauntlet, "heroes-50-few") && rec[0].vblanks == 101 && rec[0].retries == 1);
    CHECK(!strcmp(rec[1].gauntlet, "heroes-50-few-changed") && rec[1].vblanks == 103);
    CHECK(!strcmp(rec[2].gauntlet, "heroes-51-few") && rec[2].vblanks == 102);
    remove(path);
    testSetEnv("XG_GAUNTLET_RECORDS", records_);
    return 0;
}

/* Win the fight on hand: the next one is set up. */
static int nextFight(u32 knockedOut) {
    u8 ammo[sizeof gameState.m22B8_ammoCounts];
    memcpy(ammo, gameState.m22B8_ammoCounts, sizeof ammo);
    CHECK(pcGauntletOver(1, 0, 0, knockedOut) == 1 && pcGauntletBattleEnd() == 2);
    CHECK(!memcmp(gameState.m22B8_ammoCounts, ammo, sizeof ammo)); /* before fitting can change ammo ids */
    battleInitVar0 = 0;
    pcGauntletBattleSetup();
    return 0;
}

static int member(int id, int hp, int maxHp, int ep) {
    const GameStateCharacter* c = &gameState.m26C_party[id];
    if (c->m4C_HP == hp && c->m4E_MaxHP == maxHp && c->m50_MP == ep) return 1;
    fprintf(stderr, "member %d: HP %d/%d, EP %d; not %d/%d, %d\n", id, c->m4C_HP, c->m4E_MaxHP, c->m50_MP, hp, maxHp, ep);
    return 0;
}

static int item(int at, int id, int count) {
    return gameState.m2026_inventory0Ids[at] == id && gameState.m1F90_inventory0Counts[at] == count;
}

static int rounds(int at, int id, int count) {
    return gameState.m1D9C_inventory1Ids[at] == id && gameState.m1D38_inventory1Counts[at] == count;
}

/* Heroes whose level fits the boss: four fights at levels 10, 20, 30 and 40 with members 4, 2 and 7, the last always at
 * 25. The second and the fourth are Gear fights. */
static int launchHeroes(const char* dir, const char* records_) {
    char path[1200], name[64];
    snprintf(path, sizeof path, "%s/fits.json", dir);
    testSetEnv("XG_GAUNTLET_RECORDS", path);
    remove(path);
    XgHeroLoadout ask = {.party = {{4, 2, 7}, 50}, .items = XG_HERO_ITEMS_FEW, .levelFrom = XG_HERO_LEVEL_BOSS};
    pcGauntletHeroName(&ask, name, sizeof name);
    CHECK(!strcmp(name, "heroes-boss-few"));
    ask.shops = XG_HERO_BEST;
    pcGauntletHeroName(&ask, name, sizeof name);
    CHECK(!strcmp(name, "heroes-boss-few-best"));
    ask.shops = XG_HERO_STORY;
    ask.levels[2] = 25;
    ask.hand[1].place[XG_HERO_WEAPON] = XG_HERO_THING(9);
    pcGauntletHeroName(&ask, name, sizeof name);
    CHECK(!strcmp(name, "heroes-boss-few-changed"));

    int picks[] = {0, 1, 2, 3}, before = applies, skipped, retries;
    CHECK(!pcGauntletLaunchHeroes(bosses, picks, 4, NULL, 30, name));
    CHECK(!pcGauntletLaunchHeroes(bosses, picks, 4, &ask, 30, "bad\"name"));
    noCodes = 1;
    CHECK(!pcGauntletLaunchHeroes(bosses, picks, 4, &ask, 30, name));
    noCodes = 0;
    cannotMake = 40; /* the last fight's: the run doesn't begin */
    CHECK(!pcGauntletLaunchHeroes(bosses, picks, 4, &ask, 30, name));
    cannotMake = 0;
    CHECK(!restart && !pcGauntletLaunchActive() && applies == before);

    /* A Gear fight counts as skipped until somebody has a Gear at its level. */
    for (int recovery = PC_GAUNTLET_FULL; recovery <= PC_GAUNTLET_25; recovery++) {
        XgHeroLoadout chosen = ask;
        int full = recovery == PC_GAUNTLET_FULL, quarter = recovery == PC_GAUNTLET_25;
        pcGauntletSetRecovery(recovery);
        CHECK(pcGauntletLaunchHeroes(bosses, picks, 4, &chosen, 30, name) == 4 && restart);
        memset(&chosen, 0, sizeof chosen);
        kept = 1;
        restart = 0;
        world();
        before = applies;
        CHECK(pcGauntletStartState() && gameState.m1930_fieldVarsBackup[0] == 30 && pcGauntletFightLevel(0) == 10);
        CHECK(pcGauntletFightLevel(3) == 40 && !pcGauntletFightLevel(4) && !pcGauntletFightLevel(-1));
        pcGauntletBattleSetup();
        CHECK(applies == before + 1); /* the start's party is the first fight's */
        CHECK(member(4, 100, 100, 10) && member(2, 100, 100, 10) && member(7, 250, 250, 25));
        CHECK(item(0, 4, 3) && rounds(0, 0x32, 9) && rounds(1, 0x40, 9)); /* the member at 25 buys for all */
        CHECK(gameState.m26C_party[2].m6A_weaponModifier[0] == 0);

        /* Member 4 falls, 2 is hurt and gains a level, which is not theirs to keep. */
        gameState.m26C_party[4].m4C_HP = 1, gameState.m26C_party[4].m50_MP = 0;
        gameState.m26C_party[2].m4C_HP = 33, gameState.m26C_party[2].m50_MP = 1;
        gameState.m26C_party[2].m4E_MaxHP = 120, gameState.m26C_party[2].m62_Level = 11;
        gameState.m26C_party[7].m4C_HP = 7;
        gameState.m1F90_inventory0Counts[0] = 1, gameState.m1D38_inventory1Counts[0] = 5;
        if (nextFight(1 << 4)) return 1;
        CHECK(applies == before + 2 && gameState.m26C_party[2].m62_Level == 20);
        if (full) CHECK(member(4, 200, 200, 20) && member(2, 200, 200, 20) && member(7, 250, 250, 25));
        /* 1, 33 and 7 of 100, 100 and 250, then with a quarter of them more */
        else if (quarter) CHECK(member(4, 52, 200, 4) && member(2, 116, 200, 6) && member(7, 69, 250, 25));
        else CHECK(member(4, 2, 200, 0) && member(2, 66, 200, 2) && member(7, 7, 250, 25));
        CHECK(item(0, 4, 1) && !gameState.m2026_inventory0Ids[1] && rounds(0, 0x32, 5) && rounds(1, 0x40, 9));
        CHECK(!memcmp(gameState.m1D34_currentParty, (u8[]){2, 255, 255}, 3) && gameState.m22B1_isOnGear[0] == 1);

        /* A lost fight tried again: the checkpoint's game, whose party is this fight's already. */
        static GameState checkpoint;
        checkpoint = gameState;
        gameState.m26C_party[2].m4C_HP = 0, gameState.m1F90_inventory0Counts[0] = 0;
        armed = 1;
        CHECK(pcGauntletOver(0x81, 0, 0, 1 << 2) == 1 && pcGauntletBattleEnd() == -1);
        armed = 0;
        gameState = checkpoint;
        pcGauntletBattleSetup();
        CHECK(applies == before + 2 && !memcmp(&gameState, &checkpoint, sizeof checkpoint));

        /* The Gear is hurt and the last item used up. The next Gear takes over the share. */
        CHECK(gameState.m978_gears[2].m64_maxHp == 2000 && gameState.m978_gears[2].m60_hp == 2000);
        gameState.m978_gears[2].m60_hp = 333, gameState.m978_gears[2].m38_fuel = 99;
        gameState.m1F90_inventory0Counts[0] = 0, gameState.m2026_inventory0Ids[0] = 0;
        gameState.m1D38_inventory1Counts[1] = 0;
        if (nextFight(0)) return 1;
        const GameStateGear* gear = &gameState.m978_gears[12];
        CHECK(gameState.m26C_party[2].mA0_gearNum == 12 && gear->m64_maxHp == 3000 && gear->m3A_maxFuel == 300);
        if (full) CHECK(gear->m60_hp == 3000 && gear->m38_fuel == 300);
        else if (quarter) CHECK(gear->m60_hp == 1250 && gear->m38_fuel == 224); /* 833 of 2000, 149 of 200 */
        else CHECK(gear->m60_hp == 500 && gear->m38_fuel == 149);
        CHECK(item(0, 4, 0) && item(1, 6, 3)); /* none left; new in the shops: all of them */
        CHECK(rounds(0, 0x33, 5) && rounds(1, 0x40, 0)); /* the first gun's new rounds, in place of the old */
        CHECK(gameState.m26C_party[2].m6A_weaponModifier[0] == 9);
        CHECK(!memcmp(gameState.m1D34_currentParty, (u8[]){4, 2, 7}, 3));

        gameState.m1F90_inventory0Counts[1] = 2;
        if (nextFight(0)) return 1;
        CHECK(applies == before + 4 && gameState.m26C_party[4].m4E_MaxHP == 400 && gameState.m26C_party[7].m4E_MaxHP == 250);
        CHECK(item(0, 4, 0) && item(1, 6, 2));
        CHECK(!memcmp(gameState.m1D34_currentParty, (u8[]){4, 2, 255}, 3) && gameState.m22B1_isOnGear[1] == 1);
        CHECK(gameState.m978_gears[4].m60_hp == 4000); /* a first Gear is new */
        clock_ += 100;
        pcGauntletStatus(NULL, NULL, &retries, &skipped, NULL);
        CHECK(retries == 1 && skipped == 0);
        CHECK(pcGauntletOver(1, 0, 0, 0) && pcGauntletBattleEnd() == 1 && resume);
        kept = resume = 0;
        pcGauntletVBlank();
        CHECK(!pcGauntletLaunchActive() && pcGauntletLastResult() == 1);
        CHECK(!pcGauntletFitParty(0) && applies == before + 4); /* over: nobody's party changes */
    }

    /* Nobody has a Gear before level 40: the first Gear fight is skipped. */
    XgHeroLoadout alone = {.party = {{4, XG_PARTY_NONE, XG_PARTY_NONE}, 1}, .levelFrom = XG_HERO_LEVEL_BOSS};
    int gears[] = {1, 3};
    CHECK(!pcGauntletLaunchHeroes(bosses, gears, 1, &alone, 30, "one") && !restart);
    CHECK(pcGauntletLaunchHeroes(bosses, gears, 2, &alone, 30, "one") == 1);
    kept = 1;
    restart = 0;
    world();
    before = applies;
    CHECK(pcGauntletStartState() && applied.m10_characters[0][offsetof(GameStateCharacter, m62_Level)] == 40);
    CHECK(pcGauntletStatus(NULL, NULL, NULL, &skipped, NULL) == PC_GAUNTLET_RUNNING && skipped == 1);
    pcGauntletBattleSetup();
    CHECK(applies == before + 1 && gameState.m2026_inventory0Ids[0] == 0);
    pcGauntletLeave();
    kept = resume = 0;
    pcGauntletVBlank();

    /* A boss too strong for its place in the story is met at a higher level, and the next one at its own again: here at
     * 30, though the boss stands first in the story, and then at 10. Shares go to the nearest number, down too, but what
     * was left never becomes nothing. */
    PcGauntletBoss strong[3] = {bosses[0], bosses[0], bosses[0]};
    strong[0].match = strong[2].match = 20;
    CHECK(pcGauntletBossFits(&strong[0]) == 30 && pcGauntletBossFits(&strong[1]) == 10);
    int back[] = {0, 1, 2, 1, 2};
    pcGauntletSetRecovery(PC_GAUNTLET_NONE);
    CHECK(pcGauntletLaunchHeroes(strong, back, 5, &ask, 30, "back") == 5);
    kept = 1;
    restart = 0;
    world();
    CHECK(pcGauntletStartState() && pcGauntletFightLevel(0) == 30 && pcGauntletFightLevel(1) == 10);
    pcGauntletBattleSetup();
    CHECK(member(2, 300, 300, 30) && item(0, 4, 3) && item(1, 6, 3));
    gameState.m1F90_inventory0Counts[0] = 2;
    gameState.m1F90_inventory0Counts[1] = 1;
    gameState.m1D38_inventory1Counts[0] = 4;
    gameState.m1D38_inventory1Counts[1] = 0;
    gameStateAmmoByWeaponItem[0x33] = 19;
    gameStateAmmoByWeaponItem[0x40] = 0;
    gameState.m26C_party[2].m4C_HP = 100, gameState.m26C_party[2].m50_MP = 20;
    gameState.m26C_party[4].m4C_HP = 1, gameState.m26C_party[4].m50_MP = 0;
    if (nextFight(0)) return 1;
    CHECK(member(2, 33, 100, 7) && member(4, 1, 100, 0)); /* 33.3, 6.7 and 0.3 */
    CHECK(item(0, 4, 2) && !gameState.m2026_inventory0Ids[1]); /* no longer on sale */
    CHECK(rounds(0, 0x32, 4) && rounds(1, 0x40, 0));
    CHECK(gameStateAmmoByWeaponItem[0x32] == 19 && gameStateAmmoByWeaponItem[0x40] == 0);
    /* Id and Rico put the party above a shop threshold, with lower-level fights in between. */
    if (nextFight(0)) return 1;
    CHECK(item(0, 4, 2) && item(1, 6, 1));
    CHECK(rounds(0, 0x33, 4) && rounds(1, 0x40, 0));
    CHECK(gameStateAmmoByWeaponItem[0x33] == 19 && gameStateAmmoByWeaponItem[0x40] == 0);
    gameState.m1F90_inventory0Counts[1] = 0;
    gameState.m2026_inventory0Ids[1] = 0;
    gameState.m1D38_inventory1Counts[0]--; /* reload from a spare box */
    gameStateAmmoByWeaponItem[0x33] = 94;
    if (nextFight(0)) return 1;
    CHECK(rounds(0, 0x32, 3) && gameStateAmmoByWeaponItem[0x32] == 94);
    if (nextFight(0)) return 1;
    CHECK(item(1, 6, 0)); /* used up, even if the battle cleared its id */
    pcGauntletLeave();
    kept = resume = 0;
    pcGauntletVBlank();

    /* A new run first sees the item in its second fight. Billy's Gear keeps its rounds too. */
    int again[] = {0, 3, 3};
    CHECK(pcGauntletLaunchHeroes(bosses, again, 3, &ask, 30, "again") == 3);
    kept = 1;
    restart = 0;
    world();
    CHECK(pcGauntletStartState());
    pcGauntletBattleSetup();
    if (nextFight(0)) return 1;
    CHECK(item(1, 6, 3) && rounds(0, 0x33, 9) && gameStateAmmoByWeaponItem[0x33] == 100);
    gameStateAmmoByGearItem[0x34] = 7;
    gameStateAmmoByGearItem[0x3a] = 32;
    if (nextFight(0)) return 1;
    CHECK(gameStateAmmoByGearItem[0x34] == 7 && gameStateAmmoByGearItem[0x3a] == 32);
    pcGauntletLeave();
    kept = resume = 0;
    pcGauntletVBlank();

    /* The next run, of a record: its party stays. */
    XgPartyRecord party = {.m0_format = XG_PARTY_FORMAT, .m3_count = 1, .m4_members = {4, XG_PARTY_NONE, XG_PARTY_NONE}};
    CHECK(pcGauntletLaunchRecord(bosses, picks, 1, &party, 30, "record") == 1);
    kept = 1;
    restart = 0;
    CHECK(pcGauntletStartState() && !pcGauntletFightLevel(0) && !pcGauntletFitParty(0));
    pcGauntletLeave();
    kept = resume = 0;
    pcGauntletVBlank();

    PcGauntletRecord rec[4];
    CHECK(pcGauntletRecords(rec, 4) == 3 && !strcmp(rec[0].gauntlet, "heroes-boss-few-changed") && rec[0].fights == 4);
    remove(path);
    testSetEnv("XG_GAUNTLET_RECORDS", records_);
    return 0;
}

/* What boss_level.c asks at a battle's start: at which level the story meets the boss, and who fights it. */
static int follows(int level, const char* party, int gears, const XgHeroLoadout* like) {
    unsigned char who[3] = {9, 9, 9};
    int gear = -1;
    const XgHeroLoadout* heroes = &(XgHeroLoadout){.party = {{1}, 1}};
    int found = pcGauntletBossLevel(who, &gear, &heroes);
    if (level == 0) return found == 0;
    return found == level && !memcmp(who, party, 3) && gear == gears &&
           (like == NULL ? heroes == NULL : heroes != NULL && !memcmp(heroes, like, sizeof *like));
}

/* The bosses follow the party's level: what every fight says of them, for heroes, for a save's party and for a run in
 * the game itself; and the records of such runs apart from the others. */
static int followingBosses(const char* dir, const char* records_) {
    char path[1200], name[64];
    unsigned char block[0x2000] = {1, 97, 40, 1};
    int picks[] = {0, 1, 2, 3}, marked;
    snprintf(path, sizeof path, "%s/follows.json", dir);
    testSetEnv("XG_GAUNTLET_RECORDS", path);
    remove(path);
    pcGauntletSetRecovery(PC_GAUNTLET_FULL);
    XgHeroLoadout ask = {.party = {{4, 2, 7}, 50}, .items = XG_HERO_ITEMS_FEW, .shops = XG_HERO_BEST, .levels = {0, 0, 60}};
    pcGauntletHeroName(&ask, name, sizeof name);
    CHECK(!pcGauntletBossesFollow()); /* off by default */
    bosses[2].story = -1; /* a boss with no known place in the story stays as it is */
    bosses[3].match = 47; /* one too strong for its place: as hard as for a party that is a match for it */
    for (int on = 0; on < 2; on++) {
        pcGauntletSetBossesFollow(on);
        CHECK(pcGauntletBossesFollow() == on && !strcmp(settingsGet("gauntlet_bosses"), on ? "level" : "story"));
        CHECK(follows(0, NULL, 0, NULL));
        CHECK(pcGauntletLaunchHeroes(bosses, picks, 4, &ask, 30, name) == 4 && restart);
        pcGauntletSetBossesFollow(!on); /* a run keeps what it began with */
        CHECK(follows(0, NULL, 0, NULL)); /* no fight yet */
        kept = 1;
        restart = 0;
        world();
        CHECK(pcGauntletStartState() && !strcmp(pcGauntletPlainName(pcGauntletName(), &marked), name) && marked == on);
        gameStateAmmoByWeaponItem[0x33] = 8;
        GameState before = gameState;
        for (int i = 0; i < 4; i++) {
            pcGauntletBattleSetup();
            CHECK(follows(on && i != 2 ? 10 + (i < 3 ? 10 * i : 47) : 0, i & 1 ? "\4\2\377" : "\4\2\7", i & 1, &ask));
            CHECK(pcGauntletFightLevel(i) == 0 && gameState.m26C_party[7].m62_Level == 60); /* the heroes stay */
            if (i == 0) {
                gameState.m1D38_inventory1Counts[0]--;
                gameStateAmmoByWeaponItem[0x33] = 91; /* loaded a spare box on foot */
            } else {
                CHECK(rounds(0, 0x33, 8) && gameStateAmmoByWeaponItem[0x33] == 91);
            }
            if (i == 1) gameStateAmmoByGearItem[0x34] = 0;
            if (i >= 2) CHECK(gameStateAmmoByGearItem[0x34] == 0);
            clock_ += 100 - 10 * on;
            CHECK(pcGauntletOver(1, 0, 0, 0) && pcGauntletBattleEnd() == (i < 3 ? 2 : 1));
            battleInitVar0 = 0;
        }
        CHECK(!memcmp(&gameState, &before, sizeof before));
        CHECK(follows(0, NULL, 0, NULL));
        kept = resume = 0;
        pcGauntletVBlank();

        /* a save's party */
        pcGauntletSetBossesFollow(on);
        CHECK(pcGauntletLaunch(bosses, 4, block) == 2);
        kept = 1;
        restart = 0;
        world();
        CHECK(pcGauntletStartState() && !strcmp(pcGauntletPlainName(pcGauntletName(), &marked), "saved-story") && marked == on);
        gameStateAmmoByWeaponItem[0x32] = 60;
        gameStateAmmoByWeaponItem[0x40] = 7;
        pcGauntletBattleSetup();
        CHECK(follows(on ? 10 : 0, "\4\377\377", 0, NULL));
        gameStateAmmoByWeaponItem[0x32] = 12;
        gameStateAmmoByWeaponItem[0x40] = 98;
        if (nextFight(0)) return 1;
        CHECK(gameStateAmmoByWeaponItem[0x32] == 12 && gameStateAmmoByWeaponItem[0x40] == 98);
        clock_ += 100;
        pcGauntletLeave();
        kept = resume = 0;
        pcGauntletVBlank();

        /* the running game's party; the same again from a save state */
        PcGauntletRoster r;
        world();
        pcGauntletRoster(&r);
        CHECK(pcGauntletBegin("story", bosses, picks, 2, &r) == 2 && pcGauntletTakeStart());
        pcGauntletBattleSetup();
        CHECK(follows(on ? 10 : 0, "\4\2\377", 0, NULL));
        hostileTake(gauntletStateIo);
        pcGauntletFinish(0);
        CHECK(follows(0, NULL, 0, NULL) && hostileLoad(gauntletStateIo, 0));
        CHECK(follows(on ? 10 : 0, "\4\2\377", 0, NULL));
        pcGauntletFinish(0);

        /* heroes who have the boss's level: nothing for the boss to follow, whatever the setting */
        XgHeroLoadout fits = ask;
        fits.levelFrom = XG_HERO_LEVEL_BOSS;
        CHECK(pcGauntletLaunchHeroes(bosses, picks, 2, &fits, 30, "fits") == 2);
        kept = 1;
        restart = 0;
        world();
        CHECK(pcGauntletStartState() && !strcmp(pcGauntletName(), "fits") && pcGauntletFightLevel(0) == 10);
        pcGauntletBattleSetup();
        CHECK(follows(0, NULL, 0, NULL));
        pcGauntletLeave();
        kept = resume = 0;
        pcGauntletVBlank();
    }
    pcGauntletSetBossesFollow(0);
    testSetEnv("XG_GAUNTLET_BOSSES", "bogus");
    CHECK(!pcGauntletBossesFollow());
    testSetEnv("XG_GAUNTLET_BOSSES", "story");
    bosses[2].story = 20;
    bosses[3].match = 0;

    PcGauntletRecord rec[4];
    CHECK(pcGauntletBestTimes(rec, 4) == 2 && !strcmp(rec[0].gauntlet, name) && rec[0].vblanks == 400);
    CHECK(!strcmp(pcGauntletPlainName(rec[1].gauntlet, &marked), name) && marked && rec[1].vblanks == 360);
    remove(path);
    testSetEnv("XG_GAUNTLET_RECORDS", records_);
    return 0;
}

static int launchFromMenu(void) {
    int before = applies, loaded = restores;
    unsigned char block[0x2000] = {1, 97, 40, 1};
    unsigned char* gear = block + CARD_SAVE_PARTY + 4 * sizeof(GameStateCharacter) +
                          offsetof(GameStateCharacter, mA0_gearNum);
    *gear = 0xFF;
    CHECK(!pcGauntletLaunch(bosses, 4, NULL));
    CHECK(pcGauntletSavedFights(bosses, 4, block) == 2); /* two foot fights */
    *gear = 4;
    CHECK(pcGauntletSavedFights(bosses, 4, block) == 3); /* one more with a Gear */
    block[3] = 2;
    unsigned char party[3] = {4, 255, 255};
    pcGauntletSetPartyFor(&bosses[3], party);
    CHECK(pcGauntletSavedFights(bosses, 4, block) == 4); /* include disc 2 */
    block[2] = 0;
    CHECK(pcGauntletSavedFights(bosses, 4, block) == 1); /* only at this progress */

    CHECK(pcGauntletLaunch(bosses, 4, block) == 1 && restart && waiting);
    CHECK(pcGauntletState() == PC_GAUNTLET_IDLE && !pcGauntletLaunch(bosses, 4, block));
    CHECK(!pcGauntletStartState()); /* the original game must be kept first */
    block[1] = 0; /* the selected card was copied when Start was pressed */
    kept = 1;
    restart = 0;
    world();
    CHECK(pcGauntletBootMode() == 2 && pcGauntletStartState());
    CHECK(pcGauntletState() == PC_GAUNTLET_RUNNING && battleTransitionEffect == 4);
    CHECK(applies == before && restores == loaded + 1 && !strcmp(pcGauntletName(), "saved-story"));
    CHECK(gameState.m1930_fieldVarsBackup[0] == 0);
    CHECK(requestedBattleConfig == 2);
    pcGauntletBattleSetup();
    /* The legacy per-boss override for boss 0 included Citan. Only the
     * active party in the selected save should fight. */
    CHECK(gameState.m1D34_currentParty[0] == 4 && gameState.m1D34_currentParty[1] == 255 &&
          gameState.m26C_party[4].m4C_HP == 97);
    CHECK(pcGauntletOver(1, 0, 0, 0) && pcGauntletBattleEnd() == 1 && resume);
    kept = resume = 0;
    pcGauntletVBlank();
    CHECK(!pcGauntletLaunchActive() && pcGauntletLastResult() == 1);

    CHECK(pcGauntletLaunch(bosses, 4, block) == 1);
    kept = 1;
    restart = 0;
    world();
    CHECK(pcGauntletStartState());
    pcGauntletSetTimer(1);
    CHECK(pcGauntletClock(NULL, NULL));
    CHECK(waiting);
    pcGauntletLeave(); /* before its first picture */
    CHECK(!pcGauntletClock(NULL, NULL) && !waiting);
    pcGauntletSetTimer(0);
    CHECK(resume && pcGauntletLaunchActive());
    kept = resume = 0;
    pcGauntletVBlank();
    CHECK(!pcGauntletLaunchActive() && pcGauntletLastResult() == 0);

    /* The original game could not be kept: no gauntlet, and nothing waits for it. */
    CHECK(pcGauntletLaunch(bosses, 4, block) == 1 && waiting);
    pcGauntletVBlank();
    CHECK(pcGauntletLaunchActive() && waiting);
    restart = 0;
    pcGauntletVBlank();
    CHECK(!pcGauntletLaunchActive() && !waiting);
    return 0;
}

static int clearNotices(const char* dir, const char* records_) {
    char path[1200];
    snprintf(path, sizeof path, "%s/notices.json", dir);
    testSetEnv("XG_GAUNTLET_RECORDS", path);
    remove(path);
    pcGauntletSetRecovery(PC_GAUNTLET_FULL);
    pcGauntletSetTimer(1);
    notices = 0;

    /* The autostart path has no waiting game. Its slower time belongs
     * to another group and must not make the first menu clear a best. */
    PcGauntletRoster r;
    int pick = 0;
    world();
    pcGauntletRoster(&r);
    CHECK(pcGauntletBegin("story", bosses, &pick, 1, &r) == 1 && pcGauntletTakeStart());
    clock_ += 215784;
    unsigned reads = clockReads;
    pcGauntletFinish(1);
    CHECK(clockReads == reads + 1);
    CHECK(notices == 1 && !strcmp(notice, "Cleared in 1:00:00"));
    pcGauntletVBlank();
    CHECK(notices == 1);

    enum { CLEAR, COM, CHEAT, SKIP, LEAVE, LOSS, QUIT, TIMER_OFF };
    static const struct {
        int kind;
        unsigned vblanks;
        const char* text;
    } runs[] = {
        {CLEAR, 45195, "Cleared in 0:12:34"},
        {CLEAR, 215784, "Cleared in 1:00:00"},
        {CLEAR, 45195, "Cleared in 0:12:34"}, /* tie */
        {CLEAR, 38422, "New best time: 0:10:41"},
        {CLEAR, 38421, "New best time: 0:10:41"}, /* one vblank faster */
        {LEAVE, 600, NULL},
        {COM, 540, "Cleared in 0:00:09"},
        {CHEAT, 480, "Cleared in 0:00:08"},
        {SKIP, 420, "Cleared in 0:00:07"},
        {LOSS, 360, NULL},
        {QUIT, 300, NULL}, /* even on the last fight, which still counts as cleared */
        {TIMER_OFF, 240, NULL},
    };
    unsigned char block[0x2000] = {1, 97, 0, 1};
    block[CARD_SAVE_PARTY + 4 * sizeof(GameStateCharacter) + offsetof(GameStateCharacter, mA0_gearNum)] = 0xFF;
    PcGauntletRecord rec[1 + sizeof runs / sizeof runs[0]];
    int written = 1;
    CHECK(pcGauntletRecords(rec, 1) == 1 && rec[0].vblanks == 215784);
    for (size_t i = 0; i < sizeof runs / sizeof runs[0]; i++) {
        int kind = runs[i].kind;
        int before = notices;
        pcGauntletSetTimer(kind != TIMER_OFF);
        pcGauntletSetAuto(kind == COM);
        pcGameplaySetCheat(PC_CHEAT_KEEP_ITEMS, kind == CHEAT);
        block[2] = kind == SKIP ? 10 : 0; /* also reach boss 1, with no Gear to fight it */
        CHECK(pcGauntletLaunch(bosses, 4, block) == 1 && restart);
        hostileTake(gauntletStateIo);
        kept = 1;
        restart = 0;
        world();
        CHECK(pcGauntletStartState());
        pcGauntletBattleSetup();
        clock_ += runs[i].vblanks;
        if (kind == LEAVE) {
            pcGauntletLeave();
        } else {
            if (kind == QUIT) pcGauntletCancel();
            CHECK(pcGauntletOver(kind == LOSS ? 0x81 : 1, 0, 0, 0));
            CHECK(pcGauntletBattleEnd() == 1);
        }
        CHECK(resume && notices == before);
        int recorded = kind == CLEAR || kind == SKIP || kind == QUIT || kind == TIMER_OFF;
        written += recorded;
        CHECK(pcGauntletRecords(rec, sizeof rec / sizeof rec[0]) == written);
        if (recorded) {
            CHECK(rec[0].vblanks == runs[i].vblanks && rec[0].skipped == (kind == SKIP));
        }
        pcGauntletVBlank();
        CHECK(pcGauntletLaunchActive() && notices == before);
        CHECK(hostileLoad(gauntletStateIo, 0));
        clock_ = 1000; /* the waiting game's clock */
        kept = resume = 0;
        pcGauntletVBlank();
        int expected = before + (runs[i].text != NULL);
        CHECK(!pcGauntletLaunchActive() && notices == expected);
        if (runs[i].text) CHECK(!strcmp(notice, runs[i].text));
        pcGauntletVBlank();
        CHECK(notices == expected);
    }
    remove(path);
    testSetEnv("XG_GAUNTLET_RECORDS", records_);
    return 0;
}

/* A recovery of each kind on one member, the inventory rules alone. */
static int carry(void) {
    static GameState g, now;
    memset(&g, 0, sizeof g);
    g.m26C_party[1].m4E_MaxHP = 999, g.m26C_party[1].m4C_HP = 999, g.m26C_party[1].m52_MaxMP = 9;
    g.m2120_inventory3Ids[0] = 4, g.m20BC_inventory3Counts[0] = 2; /* a Gear item */
    g.m2120_inventory3Ids[1] = 6, g.m20BC_inventory3Counts[1] = 1;
    now = g;
    now.m26C_party[1].m4C_HP = 0; /* a story loss leaves 0 */
    now.m2120_inventory3Ids[0] = 6, now.m20BC_inventory3Counts[0] = 1; /* the list moved */
    now.m2120_inventory3Ids[1] = 8, now.m20BC_inventory3Counts[1] = 3;
    GameState out = g;
    pcGauntletCarry(&out, &now, PC_GAUNTLET_NONE, 1 << 1);
    CHECK(out.m26C_party[1].m4C_HP == 1 && out.m20BC_inventory3Counts[0] == 0 && out.m20BC_inventory3Counts[1] == 1);
    CHECK(out.m2120_inventory3Ids[1] == 6);
    out = g;
    pcGauntletCarry(&out, &now, PC_GAUNTLET_REVIVE, 1 << 1);
    CHECK(out.m26C_party[1].m4C_HP == 99);
    return 0;
}
#endif

int main(int argc, char** argv) {
    if (argc != 3) return 2;
    char path[1200], records_[1200];
    snprintf(path, sizeof path, "%s/gauntlet.ini", argv[1]);
    snprintf(records_, sizeof records_, "%s/gauntlets.json", argv[1]);
    testSetEnv("XG_SETTINGS", path);
    testSetEnv("XG_GAUNTLET_RECORDS", records_);
    if (!strcmp(argv[2], "write")) {
        pcGauntletSetPreset(PC_GAUNTLET_GEAR);
        pcGauntletSetRecovery(PC_GAUNTLET_50);
        CHECK(settingsSave());
        pcGauntletSetTimer(1);
    } else if (!strcmp(argv[2], "read")) {
        CHECK(pcGauntletPreset() == PC_GAUNTLET_GEAR && pcGauntletRecoverySetting() == PC_GAUNTLET_50);
        CHECK(pcGauntletTimerSetting());
    } else {
        CHECK(!pcGauntletTimerSetting());
        CHECK(pcGauntletPreset() == PC_GAUNTLET_STORY && pcGauntletRecoverySetting() == PC_GAUNTLET_FULL);
        testSetEnv("XG_GAUNTLET_RECOVERY", "revive");
        CHECK(pcGauntletRecoverySetting() == PC_GAUNTLET_REVIVE);
        testSetEnv("XG_GAUNTLET_RECOVERY", "bogus");
        CHECK(pcGauntletRecoverySetting() == PC_GAUNTLET_FULL);
        testSetEnv("XG_GAUNTLET_PRESET", "custom");
        CHECK(pcGauntletPreset() == PC_GAUNTLET_CUSTOM);
#ifndef _WIN32
        remove(records_);
        boss(0, 1, 2, 2, 0, 0x10);
        boss(1, 1, 20, 5, 1, 0x11);
        boss(2, 1, 24, 15, 0, 0x12);
        boss(3, 2, 654, 12, 1, 0x13);
        world();
        if (autostart() || standalone() || plan()) return 1;
        for (int k = 0; k < PC_GAUNTLET_RECOVERIES; k++) {
            if (run(k)) return 1;
        }
        if (ended(0x81) || ended(0x40)) return 1;
        if (records(argv[1]) || bestTimes(argv[1], records_) || clock(argv[1], records_)) return 1;
        if (carry() || launchRecord(argv[1], records_) || launchHeroes(argv[1], records_) || launchFromMenu()) return 1;
        if (followingBosses(argv[1], records_)) return 1;
        if (clearNotices(argv[1], records_)) return 1;
#endif
    }
    printf("gauntlets %s: %d checks passed\n", argv[2], checks);
    return 0;
}
