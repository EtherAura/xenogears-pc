/* Gauntlets: the plan, settings and records (port/src/system/gauntlet.c) and
 * the game's side (port/src/game/main/gauntlet.c) with synthetic game state:
 * the parties, the skips, the chain from fight to fight, a retry, the run's
 * end putting everything back, the recoveries and the items carried. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "common.h"
#include "main/game_state.h"
#include "pc_gameplay.h"
#include "pc_photo.h"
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
/* The boss scan (extras/gauntlet_bosses.c) is not linked here: it finds no disc. */
static int scans;
XgGauntletScan* xgGauntletScanBegin(void) { scans++; return NULL; }
int xgGauntletScanStep(XgGauntletScan* s, int budget) {
    (void)s, (void)budget;
    return 1;
}
int xgGauntletScanResult(XgGauntletScan* s, PcGauntletBoss** out) {
    (void)s;
    *out = NULL;
    return 0;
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
#if !VERSION_JP
s32 savedPartyIsOnGear[3];
#endif
u8 battleConfigs[0x220];
u8 requestedBattleConfig, battleTransitionEffect, battleInitVar0, battleInitVar1;
u16 D_8006F94E;
static int armed;
s32 pcRetryArmed(void) { return armed; }
void pcGauntletCarry(GameState* g, const GameState* now, s32 recovery, u32 knockedOut);
int pcGauntletStartState(void);
int pcGauntletBootMode(void);

static int kept, restart, resume;
int stateKept(void) { return kept; }
int stateBusy(void) { return restart || resume; }
int stateRestartAvailable(const char** why) {
    if (why) *why = NULL;
    return !stateBusy() && !kept;
}
void softReboot(void) {}
void stateRequestRestart(int keep, void (*entry)(void)) { restart = keep && entry == softReboot; }
void stateRequestReturn(void) { resume = kept; }
int cardGameSaveRead(const uint8_t* block, CardGameSave* save) {
    if (block[0] != 1) return 0;
    save->disc = block[3];
    save->progress = block[2];
    save->joined = (1 << 4) | (1 << 2);
    save->party[0] = 4;
    save->party[1] = save->party[2] = 255;
    return 1;
}
int pcGauntletRestoreSave(const unsigned char* block) {
    gameState.m26C_party[4].m4C_HP = block[1];
    return block[0] == 1;
}
void pcGauntletStartMusic(int id) { (void)id; }

static PcGauntletBoss bosses[4];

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

static int launchFromMenu(void) {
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

    CHECK(pcGauntletLaunch(bosses, 4, block) == 1 && restart);
    CHECK(pcGauntletState() == PC_GAUNTLET_IDLE && !pcGauntletLaunch(bosses, 4, block));
    CHECK(!pcGauntletStartState()); /* the original game must be kept first */
    block[1] = 0; /* the selected card was copied when Start was pressed */
    kept = 1;
    restart = 0;
    world();
    CHECK(pcGauntletBootMode() == 2 && pcGauntletStartState());
    CHECK(pcGauntletState() == PC_GAUNTLET_RUNNING && battleTransitionEffect == 4);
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
    pcGauntletLeave();
    CHECK(!pcGauntletClock(NULL, NULL));
    pcGauntletSetTimer(0);
    CHECK(resume && pcGauntletLaunchActive());
    kept = resume = 0;
    pcGauntletVBlank();
    CHECK(!pcGauntletLaunchActive() && pcGauntletLastResult() == 0);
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
        testSetEnv("XG_GAUNTLET_AUTOSTART", "0");
        pcGauntletSetTimer(1);
        CHECK(!pcGauntletClock(NULL, NULL) && scans == 0); /* looking must not poll the test start */
        pcGauntletSetTimer(0);
        drawing = 1;
        CHECK(pcGauntletState() == PC_GAUNTLET_IDLE && scans == 0);
        drawing = 0;
        CHECK(pcGauntletState() == PC_GAUNTLET_IDLE && scans == 1);
        boss(0, 1, 2, 2, 0, 0x10);
        boss(1, 1, 20, 5, 1, 0x11);
        boss(2, 1, 24, 15, 0, 0x12);
        boss(3, 2, 654, 12, 1, 0x13);
        world();
        if (plan()) return 1;
        for (int k = 0; k < PC_GAUNTLET_RECOVERIES; k++) {
            if (run(k)) return 1;
        }
        if (ended(0x81) || ended(0x40)) return 1;
        if (records(argv[1]) || bestTimes(argv[1], records_) || clock(argv[1], records_)) return 1;
        if (carry() || launchFromMenu()) return 1;
        if (clearNotices(argv[1], records_)) return 1;
#endif
    }
    printf("gauntlets %s: %d checks passed\n", argv[2], checks);
    return 0;
}
