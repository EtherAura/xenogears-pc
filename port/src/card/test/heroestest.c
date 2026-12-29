/* Ready-made heroes (card/heroes.h) on made-up tables: no disc, and no number
 * of the disc's here. Off Windows the averages are held against careers rolled
 * with the game's own level-ups, and the moves against what the game's own
 * functions teach (gameplay_reward_code). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "battle/battle.h"
#include "battle_result/battle_result.h"
#include "card/heroes.h"
#include "card/savecheck.h"
#include "card/saves.h"
#include "main/game_state.h"

int cardBusy(int slot) { return 0; } /* image.c's: no game here */
/* mcs.c's import check asks for the disc's tables (card/savecheck.h): none here. */
int cardSaveGameTables(CardSaveTables* out) {
    memset(out, 0, sizeof(*out));
    return 0;
}

static int checks, failures;
static int nowId = -1, nowLevel;
#define CHECK_CONTEXT ((void)(nowId < 0 || fprintf(stderr, "hero %d at level %d: ", nowId, nowLevel)))
#include "test/check.h"

/* ---- made-up tables ---- */

enum { FORMS = 11, FIRST_FORMS = 9 };
static const int startLevels[FORMS] = {1, 1, 3, 1, 1, 10, 1, 1, 1, 3, 1};
static const int gears[FORMS] = {0, 2, 3, 4, 5, 6, 9, 7, 8, 3, 9};
static int recordOf(int id) { return id == 9 ? 2 : id == 10 ? 6 : id; }
static int formAt(int id, int level) { return id == 10 && level <= 60 ? 6 : id; }

static GameState newGame;
static sLevelUpData growth;
static uint8_t bundle[0x2000];
static size_t bundleSize;
static XgHeroTables tables;
static uint8_t codes[XG_PARTY_CODE_TABLE];

/* Code c is the byte 0x0F + c up to the first pair's; 0x000F is a glyph too,
 * so a name read past its end shows. */
static void makeCodes(void) {
    int lead = cardGameRegion() == 'J' ? 0xF8 : 0xFE;
    memset(codes, 0, sizeof(codes));
    for (int c = 1; 0x0F + c < lead; c++) codes[2 * c + 1] = (uint8_t)(0x0F + c);
}
static int nameCodes(int id) { return id == 8 ? 10 : 1 + id % 9; } /* Maria's fills the name: no end code */

static void makeNewGame(void) {
    uint8_t* all = (uint8_t*)&newGame;
    for (size_t i = 0; i < sizeof(newGame); i++) all[i] = (uint8_t)(i * 7 + i / 0xA4);
    for (int c = 0; c < FORMS; c++) {
        for (int i = 0; i < XG_PARTY_NAME / 2; i++) {
            newGame.m0_names[c][2 * i] = (uint8_t)(i < nameCodes(c) ? 0x30 + c + i : 0x0F);
            newGame.m0_names[c][2 * i + 1] = 0;
        }
        GameStateCharacter* r = &newGame.m26C_party[c];
        GameStateSize20* a = &newGame.m16C0_abilities[c];
        if (c >= FIRST_FORMS) { /* placeholders: nothing of theirs may show */
            memset(r, 0xEE, sizeof(*r));
            memset(a, 0xEE, sizeof(*a));
            continue;
        }
        r->m4C_HP = r->m4E_MaxHP = c == 2 ? 170 : c == 5 ? 130 : 40 + 9 * c;
        r->m50_MP = r->m52_MaxMP = 6 + 5 * c % 13;
        u8* const stats[] = {&r->m58_attack, &r->m59_defence, &r->m5E_hitPercentage, &r->m5F_evadePercentage,
                             &r->m5B_ether, &r->m5C_etherDefence};
        for (int s = 0; s < 6; s++) *stats[s] = 5 + (3 * c + 5 * s) % 14;
        r->m5A_agility = 7 + c;
        r->m62_Level = r->m63_Level2 = startLevels[c];
        r->m3C_experience = 0;
        for (int i = 0; i < startLevels[c] - 1; i++) r->m3C_experience += growth.mBB0_expTable[i];
        r->m40_experience2 = r->m3C_experience;
        r->m44_expToNextLevel = r->m48_expToNextLevel2 = growth.mBB0_expTable[startLevels[c] - 1];
        r->m56_battleCommandLoadout = c;
        r->mA0_gearNum = gears[c];
        if (c == 4) r->m6F_equipment[0] = 0x33, r->m6F_equipment[3] = 0x40;
        /* bits no battle teaches, and Bart's first deathblow with the Gear attack it brings */
        a->m0_unlockedAbilitiesBitField[0] = c == 3 ? 0x8001 : 1;
        a->m0_unlockedAbilitiesBitField[1] = 2;
        a->m0_unlockedAbilitiesBitField[2] = c == 3 ? 0x1001 : 1;
        a->m0_unlockedAbilitiesBitField[3] = 2;
        a->m17_energyPerTurn = 3;
        a->m1A_unlockedGearAbilities = 0x0100 + c;
    }
    for (int i = 0; i < XG_PARTY_AMMO_TABLE; i++) newGame.m22B8_ammoCounts[i] = (u8)(i % 101);
}

static void row16(u8* out, const u8* levels, int n, int end) { /* what follows the end code is no entry */
    for (int i = 0; i < 16; i++) out[i] = (u8)(i < n ? levels[i] : i == n ? end : 1);
}

static const u8 deathblows[13] = {14, 17, 17, 25, 33, 41, 48, 50, 52, 58, 64, 71, 83};
static const u8 ethers[5] = {12, 30, 21, 30, 45};    /* in no order: each comes at its level */
static const u8 gearAttacks[6] = {1, 3, 15, 5, 7, 12}; /* the 15th deathblow is none */
static const u8 mariaLevels[4] = {13, 254, 26, 38};
static const u8 gearEthers[4] = {2, 1, 4, 5};

static void makeGrowth(void) {
    memset(&growth, 0, sizeof(growth));
    for (int c = 0; c < FORMS; c++) {
        sLevelUpCharData* g = &growth.m0_chars[c];
        for (int i = 0; i < 13; i++) {
            for (int j = 0; j < 7; j++) g->m0_deathblowUses[i][j] = 10 + i + j;
        }
        g->mB8_maxHpGoal99 = 600 + 39 * c;
        g->mBA_maxHpGoal200 = 5000;
        for (int s = 0; s < 6; s++) {
            g->mBC_statGoals[s][0] = 25 + (37 * c + 23 * s) % 111;
            g->mBC_statGoals[s][1] = 222;
        }
        g->mC8_maxMpGoal99 = 25 + (47 * c + 60) % 111;
        g->mC9_maxMpGoal200 = 222;
        g->mCC_energyLevels[0] = 11 + c % 4;
        g->mCC_energyLevels[1] = 23 + c;
        g->mCC_energyLevels[2] = 37 + c;
        row16(g->m100_deathblowLevels, deathblows, c == 0 ? 13 : 10, c == 0 ? 1 : 0xFF);
        row16(g->mF0_learnLevels, ethers, 5, 0xFF);
        row16(g->mD0_gearAttackRequirements, c == 8 ? mariaLevels : gearAttacks, c == 8 ? 4 : 6, 0xFF);
        row16(g->mE0_gearChiRequirements, gearEthers, 4, 0);
    }
    for (int i = 0; i < 16; i++) growth.m0_chars[1].mF0_learnLevels[i] = 12 + i; /* Elly's list never ends */
    growth.m0_chars[4].m100_deathblowLevels[1] = 30; /* Billy's third (17) waits for his second */
    growth.m0_chars[6].m100_deathblowLevels[5] = 0xFF;
    growth.m0_chars[6].mF0_learnLevels[4] = 61; /* the child's, not the adult's */
    growth.m0_chars[10].m100_deathblowLevels[5] = 62;
    growth.m0_chars[10].m100_deathblowLevels[6] = 75;
    growth.m0_chars[10].mF0_learnLevels[0] = 5;
    for (int i = 0; i < 99; i++) growth.mBB0_expTable[i] = 20 + 7 * i + 3 * i * i;
}

static void put32(uint8_t* p, uint32_t v) {
    for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> 8 * i);
}

/* n bytes as an LZSS stream of literals; its size. */
static size_t literals(uint8_t* out, const void* data, size_t n) {
    size_t o = 4;
    put32(out, (uint32_t)n);
    for (size_t i = 0; i < n; i++) {
        if (i % 8 == 0) out[o++] = 0;
        out[o++] = ((const uint8_t*)data)[i];
    }
    return o;
}

/* Three members; the level data's is the first offset's, not the first in the file. */
static void makeBundle(void) {
    static const char other[] = "another member";
    memset(bundle, 0, sizeof(bundle));
    size_t at = 16 + literals(bundle + 16, other, sizeof(other));
    put32(bundle, 3);
    put32(bundle + 4, (uint32_t)at);
    put32(bundle + 8, 16);
    put32(bundle + 12, 16);
    bundleSize = at + literals(bundle + at, &growth, sizeof(growth));
}

/* ---- one hero ---- */

static XgPartyRecord record;
static GameStateCharacter hero;
static GameStateSize20 moves;

static int makeHero(int id, int level) {
    XgHeroAsk ask = {{id, XG_PARTY_NONE, XG_PARTY_NONE}, level};
    XgPartyWhy why;
    nowId = id, nowLevel = level;
    int reason = xgHeroMake(&record, &tables, &ask, codes, &why);
    EXPECTF(reason == XG_PARTY_OK && why.reason == reason, "%s", why.text);
    EXPECT(xgPartyCheck(&record, codes, NULL) == XG_PARTY_OK);
    memcpy(&hero, record.m10_characters[0], sizeof(hero));
    memcpy(&moves, record.m1FC_abilities[0], sizeof(moves));
    return reason == XG_PARTY_OK;
}

enum { NUMBERS = 8 };
static void numbersOf(const GameStateCharacter* c, int v[NUMBERS]) {
    const int all[NUMBERS] = {c->m4E_MaxHP,          c->m52_MaxMP,           c->m58_attack, c->m59_defence,
                              c->m5E_hitPercentage, c->m5F_evadePercentage, c->m5B_ether,  c->m5C_etherDefence};
    memcpy(v, all, sizeof(all));
}

static unsigned word(int id, int level, int w) {
    makeHero(id, level);
    return moves.m0_unlockedAbilitiesBitField[w];
}
/* The bit is there from this level on, and not the level before. */
static void comesAt(int id, int w, unsigned bit, int level) {
    EXPECTF(!(word(id, level - 1, w) & bit), "word %d bit 0x%04x too early", w, bit);
    EXPECTF(word(id, level, w) & bit, "word %d bit 0x%04x missing", w, bit);
    EXPECT(word(id, 99, w) & bit);
}

/* ---- the checks ---- */

static void testStart(void) {
    for (int id = 0; id < FORMS; id++) {
        GameStateCharacter want = newGame.m26C_party[recordOf(id)];
        want.m56_battleCommandLoadout = id;
        if (!makeHero(id, startLevels[id])) continue;
        EXPECT(!memcmp(&hero, &want, sizeof(want)));
        EXPECT(!memcmp(&moves, &newGame.m16C0_abilities[recordOf(id)], sizeof(moves)));
        EXPECT(!memcmp(record.m3B8_gearEquip[0], &newGame.m978_gears[gears[id]], XG_PARTY_GEAR_EQUIP));
        uint8_t name[XG_PARTY_NAME] = {0};
        for (int i = 0; i < nameCodes(id); i++) name[i] = (uint8_t)(0x0F + 0x30 + id + i);
        EXPECT(!memcmp(record.m25C_names[0], name, sizeof(name)));
    }
}

static void testEveryLevel(void) {
    for (int id = 0; id < FORMS; id++) {
        const GameStateCharacter* own = &newGame.m26C_party[recordOf(id)];
        int before[NUMBERS] = {0}, v[NUMBERS], earned = 0;
        for (int level = 1; level <= 99; level++) {
            if (!makeHero(id, level)) continue;
            numbersOf(&hero, v);
            for (int n = 0; n < NUMBERS; n++) EXPECTF(v[n] >= before[n], "number %d: %d after %d", n, v[n], before[n]);
            memcpy(before, v, sizeof(v));
            EXPECT(hero.m4C_HP == hero.m4E_MaxHP && hero.m50_MP == hero.m52_MaxMP);
            EXPECT(hero.m62_Level == level && hero.m63_Level2 == level && hero.m5A_agility == own->m5A_agility);
            EXPECT(hero.m3C_experience == earned && hero.m40_experience2 == earned);
            earned += growth.mBB0_expTable[level - 1];
            EXPECT(hero.m44_expToNextLevel == growth.mBB0_expTable[level - 1]);
            EXPECT(hero.m48_expToNextLevel2 == growth.mBB0_expTable[level - 1]);
            EXPECT(hero.m56_battleCommandLoadout == id && hero.mA0_gearNum == gears[id]);
            EXPECT(hero.m7A_commandEnabledBF == own->m7A_commandEnabledBF);
            EXPECT(moves.m1A_unlockedGearAbilities == newGame.m16C0_abilities[recordOf(id)].m1A_unlockedGearAbilities);
            EXPECT(!memcmp(hero.m6F_equipment, own->m6F_equipment, sizeof(hero.m6F_equipment)));
        }
    }
}

/* Citan's levels 1 and 2 and Rico's 1 to 9, the port's own rule. */
static void testBelowStart(void) {
    static const int beginners[] = {0, 1, 3, 4, 7, 8}, late[] = {2, 5, 9};
    int sum[NUMBERS] = {0}, smaller = 0;
    for (int i = 0; i < 6; i++) {
        int v[NUMBERS];
        numbersOf(&newGame.m26C_party[beginners[i]], v);
        for (int n = 0; n < NUMBERS; n++) sum[n] += v[n];
    }
    for (int i = 0; i < 3; i++) {
        int id = late[i], start = startLevels[id], own[NUMBERS], first[NUMBERS], v[NUMBERS];
        numbersOf(&newGame.m26C_party[recordOf(id)], own);
        if (!makeHero(id, 1)) continue;
        numbersOf(&hero, first);
        for (int n = 0; n < NUMBERS; n++) {
            if (own[n] * 6 < sum[n]) {
                smaller++;
                EXPECTF(first[n] == own[n], "number %d: %d, not the own %d", n, first[n], own[n]);
            } else {
                EXPECTF(abs(6 * first[n] - sum[n]) <= 3, "number %d: %d, the average is %d/6", n, first[n], sum[n]);
            }
        }
        for (int level = 2; level < start; level++) {
            if (!makeHero(id, level)) continue;
            numbersOf(&hero, v);
            for (int n = 0; n < NUMBERS; n++) { /* on the line, both ends rounded */
                int line = first[n] * (start - level) + own[n] * (level - 1);
                EXPECTF(abs(v[n] * (start - 1) - line) <= start - 1, "number %d: %d", n, v[n]);
            }
        }
    }
    nowId = -1;
    EXPECT(smaller > 0); /* the made-up rows have such a number */
}

static void testMoves(void) {
    for (int i = 0; i < 13; i++) { /* the last six not before the story is at level 60 */
        comesAt(0, 0, 0x8000 >> i, i >= 7 && deathblows[i] < 60 ? 60 : deathblows[i]);
    }
    EXPECT(word(0, 99, 0) == 0xFFF9);
    EXPECT(word(3, 1, 0) == 0x8001); /* Bart's own first, his second in its time */
    comesAt(3, 0, 0x4000, deathblows[1]);
    EXPECT(word(3, 99, 0) == 0xFFC1);  /* ten, then the end code */
    comesAt(4, 0, 0x4000, 30);         /* Billy's third is not learned before his second */
    comesAt(4, 0, 0x2000, 30);
    EXPECT(word(7, 99, 0) == 1 && word(8, 99, 0) == 1); /* Chu-Chu and Maria: none */

    for (int i = 0; i < 5; i++) comesAt(0, 1, 0x8000 >> i, ethers[i]);
    EXPECT(word(0, 99, 1) == 0xF802);
    EXPECT(word(1, 99, 1) == 0xFFF2); /* twelve at most */

    for (int i = 0; i < 6; i++) {
        int blow = gearAttacks[i] - 1;
        if (blow != 14) comesAt(0, 2, 0x1000 >> i, blow >= 7 && deathblows[blow] < 60 ? 60 : deathblows[blow]);
    }
    EXPECT(word(0, 99, 2) == (0x1B80 | 0x000F));
    EXPECT(word(7, 99, 2) == 0x000F); /* Chu-Chu: those of the levels alone */
    comesAt(8, 2, 0x1000, 13);
    comesAt(8, 2, 0x0400, 26);
    comesAt(8, 2, 0x0200, 38);
    EXPECT(word(8, 99, 2) == (0x1600 | 0x000F));
    for (int id = 0; id < FORMS; id++) {
        comesAt(id, 2, 8, 50);
        comesAt(id, 2, 4, 60);
        comesAt(id, 2, 2, 70);
    }

    for (int i = 0; i < 4; i++) comesAt(0, 3, 0x8000 >> i, ethers[gearEthers[i] - 1]);
    EXPECT(word(0, 99, 3) == 0xF002);
    EXPECT(word(8, 99, 3) == 2 && word(9, 99, 3) == 2); /* the game gives Maria and the sword Citan none */

    for (int id = 0; id < FORMS; id++) {
        const u8* at = growth.m0_chars[id == 10 ? 6 : id].mCC_energyLevels;
        const int when[4] = {at[0], at[1], at[2], 60};
        for (int i = 0; i < 4; i++) {
            makeHero(id, when[i] - 1);
            EXPECT(moves.m17_energyPerTurn == 3 + i);
            makeHero(id, when[i]);
            EXPECT(moves.m17_energyPerTurn == 4 + i);
        }
        makeHero(id, 99);
        EXPECT(moves.m17_energyPerTurn == 7);
    }
}

/* 9 grows by its own row from Citan's record; 10 is the child up to level 60. */
static void testSecondForms(void) {
    for (int level = 1; level <= 60; level++) {
        makeHero(6, level);
        GameStateCharacter child = hero;
        GameStateSize20 childMoves = moves;
        child.m56_battleCommandLoadout = 10;
        makeHero(10, level);
        EXPECT(!memcmp(&hero, &child, sizeof(child)) && !memcmp(&moves, &childMoves, sizeof(moves)));
    }
    comesAt(10, 0, 0x0400, 62);
    comesAt(10, 0, 0x0200, 75);
    comesAt(6, 1, 0x0800, 61);
    EXPECT(!(word(6, 99, 0) & 0x0400) && !(word(10, 99, 1) & 0x0800));
    makeHero(6, 99);
    int childHp = hero.m4E_MaxHP;
    makeHero(10, 99);
    EXPECT(hero.m4E_MaxHP > childHp + 50); /* row 10 asks for 156 more */
    makeHero(2, 99);
    int citanHp = hero.m4E_MaxHP;
    makeHero(9, 99);
    EXPECT(hero.m4E_MaxHP > citanHp + 100); /* and row 9 for 273 more than row 2 */
}

static int partyIs(int a, int b, int c, int want, int count, int x, int y, int z) {
    int m[3] = {a, b, c}, why = -1;
    int got = xgHeroParty(m, &why);
    return got == count && why == want && m[0] == x && m[1] == y && m[2] == z;
}

static void testParty(void) {
    enum { NO = XG_PARTY_NONE };
    nowId = -1;
    EXPECT(partyIs(0, 1, 2, XG_HERO_PARTY_OK, 3, 0, 1, 2));
    EXPECT(partyIs(NO, 10, NO, XG_HERO_PARTY_OK, 1, 10, NO, NO));
    EXPECT(partyIs(4, NO, 9, XG_HERO_PARTY_OK, 2, 4, 9, NO));
    EXPECT(partyIs(NO, 9, 6, XG_HERO_PARTY_OK, 2, 9, 6, NO));
    EXPECT(partyIs(2, 10, NO, XG_HERO_PARTY_OK, 2, 2, 10, NO));
    /* refused, and left as they were */
    EXPECT(partyIs(NO, NO, NO, XG_HERO_PARTY_NOBODY, 0, NO, NO, NO));
    EXPECT(partyIs(NO, 11, 3, XG_HERO_PARTY_UNKNOWN, 0, NO, 11, 3));
    EXPECT(partyIs(0, -1, NO, XG_HERO_PARTY_UNKNOWN, 0, 0, -1, NO));
    EXPECT(partyIs(5, NO, 5, XG_HERO_PARTY_TWICE, 0, 5, NO, 5));
    EXPECT(partyIs(9, 0, 2, XG_HERO_PARTY_BOTH_CITAN, 0, 9, 0, 2));
    EXPECT(partyIs(NO, 6, 10, XG_HERO_PARTY_BOTH_EMERALDA, 0, NO, 6, 10));
    int some[3] = {1, 1, 1}, alone[3] = {NO, NO, 1};
    EXPECT(xgHeroParty(some, NULL) == 0 && xgHeroParty(alone, NULL) == 1);
}

static void textReads(const char* text, int ok, int chosen, int level, int items, int a, int b, int c) {
    XgHeroLoadout l;
    static const int none[XG_PARTY_MEMBERS];
    static const XgHeroHand byLevel[XG_PARTY_MEMBERS];
    int got, which = -1;
    memset(&l, 0x55, sizeof(l));
    got = xgHeroTextRead(text, &l, &which);
    EXPECTF(got == ok && which == chosen && l.party.level == level && (int)l.items == items &&
                l.party.members[0] == a && l.party.members[1] == b && l.party.members[2] == c &&
                !memcmp(l.levels, none, sizeof(none)) && l.shops == XG_HERO_STORY && l.levelFrom == XG_HERO_LEVEL_SET &&
                !memcmp(l.hand, byLevel, sizeof(byLevel)),
            "\"%s\" read as %d: %d, level %d, items %d, %d %d %d", text ? text : "(none)", got, which, l.party.level,
            (int)l.items, l.party.members[0], l.party.members[1], l.party.members[2]);
}

/* The same with levels of the members' own and the words after them; written again it is `again`. */
static void moreReads(const char* text, int a, int b, int c, int shops, int from, const char* again) {
    XgHeroLoadout l;
    int which = -1, got = xgHeroTextRead(text, &l, &which);
    char out[XG_HERO_TEXT];
    xgHeroTextWrite(out, &l, which);
    EXPECTF(got && l.levels[0] == a && l.levels[1] == b && l.levels[2] == c && (int)l.shops == shops &&
                (int)l.levelFrom == from && !strcmp(out, again),
            "\"%s\" read as %d: levels %d %d %d, shops %d, level from %d; written \"%s\"", text, got, l.levels[0],
            l.levels[1], l.levels[2], (int)l.shops, (int)l.levelFrom, out);
}

static void testText(void) {
    enum { NO = XG_PARTY_NONE, NONE = XG_HERO_ITEMS_NONE, FEW = XG_HERO_ITEMS_FEW, PLENTY = XG_HERO_ITEMS_PLENTY };
    nowId = -1;
    textReads("heroes 50 few 0 1 2", 1, 1, 50, FEW, 0, 1, 2);
    textReads("save 99 plenty 9 10 4", 1, 0, 99, PLENTY, 9, 10, 4);
    textReads("heroes 1 none 7 - -", 1, 1, 1, NONE, 7, NO, NO);
    textReads("heroes 1 none 7", 1, 1, 1, NONE, 7, NO, NO); /* typed by hand: nobody else */
    textReads("  heroes\t12  few - 3 -  ", 1, 1, 12, FEW, 3, NO, NO);
    textReads("heroes 50 few 3 4 5 | anything a later version adds, however long it is", 1, 1, 50, FEW, 3, 4, 5);

    /* the first use for everything else */
    static const char* const broken[] = {
        NULL, "", " ", "heroes", "heroes 50", "heroes 50 few", "heroes 50 few - - -", "hero 50 few 0 1 2",
        "Heroes 50 few 0 1 2", "50 few 0 1 2", "heroes few 50 0 1 2", "heroes 0 few 0 1 2", "heroes 100 few 0 1 2",
        "heroes -5 few 0 1 2", "heroes 5x few 0 1 2", "heroes 99999999999999999999 few 0 1 2", "heroes 50 many 0 1 2",
        "heroes 50 1 0 1 2", "heroes 50 few 0 1 11", "heroes 50 few 0 1 -1", "heroes 50 few 0 one 2",
        "heroes 50 few 0 1 255", "heroes 50 few 3 3 4", "heroes 50 few 2 9 -", "save 50 few 10 0 6",
        "heroes 50 few 0 1 123456789012", "heroes,50,few,0,1,2", "heroes 50 few 0:0 1 2", "heroes 50 few 0 1:100 2",
        "heroes 50 few 0 1 2:", "heroes 50 few 0 1 :7", "heroes 50 few 0 1 2:7:7", "heroes 50 few 0 1 2:-7",
        "heroes 50:7 few 0 1 2", "heroes 50 few -:7 1 2",
        "heroes 50 few 0 - - hand", "save 1 none 4 - - hand 21 55 - 3 -",
        "heroes 50 few 0 - - hand - - - - - - 20 - - - - - - -",
        "heroes 50 few 0 - - hand - - - - - - 0 180 - - - - - -",
        "heroes 50 few 0 - - hand - - - - - - 0 - - - - - - -1",
        "heroes 50 few 0 - - hand - - - - - - 0 - - - - - - - 1",
        "heroes 50 few 0 - - hand - - - - - - 0 - - - - - - 999999999999999",
        "heroes 50 few 0 - - hand - - - - - - 0 - - - - - - - - - -", "heroes 50 few 0 - - hand - - - - - - 0 - - - - - - - - - - 100",
    };
    for (size_t i = 0; i < sizeof(broken) / sizeof(broken[0]); i++) textReads(broken[i], 0, 0, 50, FEW, 0, 1, 2);

    /* written and read back: every level, item choice and number of members */
    static const int parties[][XG_PARTY_MEMBERS] = {{0, 1, 2}, {10, 9, 8}, {5, 3, NO}, {7, NO, NO}};
    for (int level = 1; level <= 99; level++) {
        for (int i = 0; i < 4 * 3 * 2; i++) {
            const int* p = parties[i % 4];
            XgHeroLoadout l = {.party = {{p[0], p[1], p[2]}, level}, .items = (XgHeroItems)(i / 4 % 3)};
            char text[XG_HERO_TEXT];
            memset(text, 'x', sizeof(text));
            xgHeroTextWrite(text, &l, i / 12);
            EXPECT(memchr(text, '\0', sizeof(text)) != NULL && strchr(text, '\n') == NULL);
            textReads(text, 1, i / 12, level, (int)l.items, p[0], p[1], p[2]);
        }
    }
    XgHeroLoadout l = {.party = {{4, NO, NO}, 7}, .items = XG_HERO_ITEMS_PLENTY};
    char text[XG_HERO_TEXT];
    xgHeroTextWrite(text, &l, 0);
    EXPECT(!strcmp(text, "save 7 plenty 4 - -"));

    /* levels of their own move up with their members, the other words stand in any order */
    moreReads("heroes 50 few 0:1 10:99 2", 1, 99, 0, XG_HERO_STORY, XG_HERO_LEVEL_SET, "heroes 50 few 0:1 10:99 2");
    moreReads("save 50 few - 1:30 2", 30, 0, 0, XG_HERO_STORY, XG_HERO_LEVEL_SET, "save 50 few 1:30 2 -");
    moreReads("heroes 50 few 0 1 2 strong", 0, 0, 0, XG_HERO_STRONGER, XG_HERO_LEVEL_SET, "heroes 50 few 0 1 2 strong");
    moreReads("heroes 50 few 0 1 2 boss best", 0, 0, 0, XG_HERO_BEST, XG_HERO_LEVEL_BOSS, "heroes 50 few 0 1 2 best boss");
    moreReads("heroes 50 few 0 - - later other words", 0, 0, 0, XG_HERO_STORY, XG_HERO_LEVEL_OTHER_SIDE,
              "heroes 50 few 0 - - other");
    moreReads("heroes 50 few 0 1 2 best story", 0, 0, 0, XG_HERO_STORY, XG_HERO_LEVEL_SET, "heroes 50 few 0 1 2");
    moreReads("save 9 none - 4:62 - other strong hand 21 - - - 0 - - - - - - - - 149", 62, 0, 0, XG_HERO_STRONGER,
              XG_HERO_LEVEL_OTHER_SIDE,
              "save 9 none 4:62 - - strong other hand 21 - - - 0 - - - - - - - - 149 - - - -");
    moreReads("heroes 50 few 4 - - hand - 50 57 - - - 5 - - - - - - - 67 69 51 58", 0, 0, 0, XG_HERO_STORY,
              XG_HERO_LEVEL_SET, "heroes 50 few 4 - - hand - 50 57 - - - 5 - - - - - - - 67 69 51 58");

    /* what was chosen by hand moves up with its member too */
    XgHeroLoadout got;
    int chosen;
    l.hand[0].place[XG_HERO_WEAPON] = XG_HERO_THING(21);
    l.hand[0].place[XG_HERO_HAT] = XG_HERO_THING(0);
    l.hand[0].place[XG_HERO_PART_3] = XG_HERO_THING(149);
    xgHeroTextWrite(text, &l, 0);
    EXPECT(!strcmp(text, "save 7 plenty 4 - - hand 21 - - - 0 - - - - - - - - 149 - - - -"));
    EXPECT(xgHeroTextRead(text, &got, &chosen) && !chosen && !memcmp(l.hand, got.hand, sizeof(l.hand)));
    l.party.members[2] = 0;
    l.hand[2].place[XG_HERO_GEAR] = XG_HERO_THING(0);
    xgHeroTextWrite(text, &l, 1);
    EXPECT(xgHeroTextRead(text, &got, &chosen) && chosen && got.party.members[1] == 0 &&
           got.hand[1].place[XG_HERO_GEAR] == XG_HERO_THING(0) && !got.hand[2].place[XG_HERO_GEAR]);
    /* the longest line there is */
    l = (XgHeroLoadout){.party = {{10, 9, 3}, 99}, .items = XG_HERO_ITEMS_PLENTY, .shops = XG_HERO_STRONGER,
                        .levelFrom = XG_HERO_LEVEL_OTHER_SIDE, .levels = {99, 98, 97}};
    for (int k = 0; k < XG_PARTY_MEMBERS; k++) {
        for (int p = 0; p < XG_HERO_PLACES; p++) l.hand[k].place[p] = XG_HERO_THING(xgHeroThingCount(p) - 1 - k);
    }
    xgHeroTextWrite(text, &l, 1);
    EXPECT(xgHeroTextRead(text, &got, &chosen) && chosen && !memcmp(&l, &got, sizeof(l)));
}

/* A member with a level of their own is who they would be in a party of that level. */
static void testOwnLevels(void) {
    nowId = -1;
    XgHeroLoadout ask = {.party = {{XG_PARTY_NONE, 9, 4}, 42}, .items = XG_HERO_ITEMS_FEW, .levels = {13, 70, 0}};
    XgPartyRecord r, high, low;
    XgPartyWhy why;
    XgHeroAsk alone = {{9, XG_PARTY_NONE, XG_PARTY_NONE}, 70}, other = {{4, XG_PARTY_NONE, XG_PARTY_NONE}, 42};
    EXPECT(xgHeroMakeLoadout(&r, &tables, &ask, codes, NULL) == XG_PARTY_OK && r.m3_count == 2);
    EXPECT(xgHeroMake(&high, &tables, &alone, codes, NULL) == XG_PARTY_OK);
    EXPECT(xgHeroMake(&low, &tables, &other, codes, NULL) == XG_PARTY_OK);
    EXPECT(!memcmp(r.m10_characters[0], high.m10_characters[0], sizeof(r.m10_characters[0])));
    EXPECT(!memcmp(r.m10_characters[1], low.m10_characters[0], sizeof(r.m10_characters[0])));
    EXPECT(!memcmp(r.m1FC_abilities[0], high.m1FC_abilities[0], sizeof(r.m1FC_abilities[0])));
    EXPECT(!memcmp(r.m1FC_abilities[1], low.m1FC_abilities[0], sizeof(r.m1FC_abilities[0])));
    EXPECT(ask.party.members[0] == XG_PARTY_NONE && ask.levels[0] == 13); /* the request stays as it was */
    static const int wrong[] = {-1, 100, 256 + 42};
    for (size_t i = 0; i < sizeof(wrong) / sizeof(wrong[0]); i++) {
        ask.levels[2] = wrong[i];
        EXPECT(xgHeroMakeLoadout(&r, &tables, &ask, codes, &why) == XG_PARTY_BAD_LEVEL && why.member == 1);
    }
}

/* The level a side takes from the other one: the average of whoever is there, a half rounded up. */
static void testAverageLevel(void) {
    static const struct {
        int levels[XG_PARTY_MEMBERS]; /* 0: nobody */
        int average;
    } cases[] = {
        {{1, 0, 0}, 1},    {{99, 0, 0}, 99},  {{50, 51, 0}, 51},  {{50, 53, 0}, 52},  {{1, 2, 0}, 2},     {{50, 50, 51}, 50},
        {{50, 51, 51}, 51}, {{1, 1, 99}, 34}, {{99, 99, 99}, 99}, {{98, 99, 99}, 99}, {{98, 98, 99}, 98}, {{0, 0, 0}, 0},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        XgPartyRecord r;
        memset(&r, 0xEE, sizeof(r)); /* only its members' levels count */
        r.m3_count = 0;
        for (int k = 0; k < XG_PARTY_MEMBERS && cases[i].levels[k]; k++) {
            r.m10_characters[k][offsetof(GameStateCharacter, m62_Level)] = (uint8_t)cases[i].levels[k];
            r.m3_count++;
        }
        EXPECT(xgHeroAverageLevel(&r) == cases[i].average);
    }
    /* heroes, one of them at a level of their own */
    nowId = -1;
    XgHeroLoadout ask = {.party = {{3, 9, 4}, 42}, .levels = {0, 70, 0}};
    XgPartyRecord r;
    EXPECT(xgHeroMakeLoadout(&r, &tables, &ask, codes, NULL) == XG_PARTY_OK && xgHeroAverageLevel(&r) == 51);
}

/* A story party's level at a point of the story: the played games' averages, and in between never lower. */
static void testStoryLevel(void) {
    static const int at[][2] = {{0, 1}, {8, 1}, {24, 7}, {52, 17}, {60, 21}, {87, 28}, {171, 49}, {209, 62}, {350, 75}, {60000, 75}};
    for (size_t i = 0; i < sizeof(at) / sizeof(at[0]); i++) EXPECT(xgHeroStoryLevel(at[i][0]) == at[i][1]);
    EXPECT(xgHeroStoryLevel(-1) == 1);
    for (int p = 1; p < 400; p++) EXPECT(xgHeroStoryLevel(p) >= xgHeroStoryLevel(p - 1));
}

static void testRecord(void) {
    static const uint8_t nothing[XG_PARTY_RECORD];
    nowId = -1;
    XgHeroAsk ask = {{XG_PARTY_NONE, 9, 4}, 42};
    XgPartyRecord r, again;
    memset(&again, 0x55, sizeof(again));
    EXPECT(xgHeroMake(&r, &tables, &ask, codes, NULL) == XG_PARTY_OK);
    EXPECT(xgHeroMake(&again, &tables, &ask, codes, NULL) == XG_PARTY_OK && !memcmp(&r, &again, sizeof(r)));
    EXPECT(ask.members[0] == XG_PARTY_NONE && ask.members[1] == 9 && ask.members[2] == 4);
    EXPECT(r.m0_format == XG_PARTY_FORMAT && r.m1_region == cardGameRegion() && r.m3_count == 2);
    EXPECT(r.m4_members[0] == 9 && r.m4_members[1] == 4 && r.m4_members[2] == XG_PARTY_NONE);
    makeHero(4, 42); /* each as when alone */
    EXPECT(!memcmp(r.m10_characters[1], record.m10_characters[0], XG_PARTY_RECORD));
    EXPECT(!memcmp(r.m1FC_abilities[1], record.m1FC_abilities[0], XG_PARTY_ABILITY));
    EXPECT(!memcmp(r.m25C_names[1], record.m25C_names[0], XG_PARTY_NAME));
    EXPECT(!memcmp(r.m3B8_gearEquip[1], &newGame.m978_gears[5], XG_PARTY_GEAR_EQUIP));
    EXPECT(!memcmp(r.m10_characters[2], nothing, XG_PARTY_RECORD));
    EXPECT(!memcmp(r.m298_itemIds, nothing, XG_PARTY_ITEMS) && !memcmp(r.m2C8_itemCounts, nothing, XG_PARTY_ITEMS));
    EXPECT(!memcmp(r.m2F8_ammoIds, nothing, XG_PARTY_ITEMS) && !memcmp(r.m328_ammoCounts, nothing, XG_PARTY_ITEMS));
    EXPECT(!memcmp(r.m358_ammoTable, newGame.m22B8_ammoCounts, XG_PARTY_AMMO_TABLE));
}

static int askWhy(const XgHeroTables* t, int a, int b, int level, const uint8_t* table) {
    XgHeroAsk ask = {{a, b, XG_PARTY_NONE}, level};
    XgPartyRecord r;
    XgPartyWhy why;
    int reason = xgHeroMake(&r, t, &ask, table, &why);
    EXPECT(why.reason == reason && (reason == XG_PARTY_OK) == (why.text[0] == '\0'));
    return reason;
}

static int takes(size_t gameSize, size_t size) {
    static XgHeroTables t;
    int ok = xgHeroTablesInit(&t, (const uint8_t*)&newGame, gameSize, bundle, size);
    EXPECT(ok || askWhy(&t, 0, 1, 5, codes) == XG_PARTY_BAD_SAVE);
    return ok;
}

static void testRefusals(void) {
    nowId = -1;
    EXPECT(askWhy(&tables, 0, 1, 0, codes) == XG_PARTY_BAD_LEVEL);
    EXPECT(askWhy(&tables, 0, 1, 100, codes) == XG_PARTY_BAD_LEVEL);
    EXPECT(askWhy(&tables, 0, 1, -1, codes) == XG_PARTY_BAD_LEVEL);
    EXPECT(askWhy(&tables, 0, 0, 5, codes) == XG_PARTY_BAD_MEMBERS);
    EXPECT(askWhy(&tables, 2, 9, 5, codes) == XG_PARTY_BAD_MEMBERS);
    EXPECT(askWhy(&tables, 0, 1, 5, NULL) == XG_PARTY_NO_CODES);

    /* cut buffers */
    size_t full = sizeof(newGame);
    EXPECT(takes(full, bundleSize) && takes(full + 100, bundleSize) && takes(full, sizeof(bundle)));
    EXPECT(!takes(full - 1, bundleSize) && !takes(0, bundleSize));
    static const size_t cut[] = {0, 3, 7, 8, 15, 16};
    for (size_t i = 0; i < sizeof(cut) / sizeof(cut[0]); i++) EXPECT(!takes(full, cut[i]));
    EXPECT(!takes(full, bundleSize - 1) && !takes(full, bundleSize / 2));
    static XgHeroTables none;
    EXPECT(!xgHeroTablesInit(&none, NULL, full, bundle, bundleSize));
    EXPECT(!xgHeroTablesInit(&none, (const uint8_t*)&newGame, full, NULL, bundleSize));
    /* a broken bundle: no members, more than fit, offsets into the header and past the end */
    static const uint32_t counts[] = {0, 0x1000, 0x40000001, 0xFFFFFFFF};
    for (int i = 0; i < 4; i++) {
        put32(bundle, counts[i]);
        EXPECT(!takes(full, bundleSize));
    }
    makeBundle();
    const uint32_t offsets[] = {0, 15, (uint32_t)bundleSize, (uint32_t)bundleSize - 3, 0xFFFFFFF0u};
    for (int i = 0; i < 5; i++) {
        put32(bundle + 4, offsets[i]);
        EXPECT(!takes(full, bundleSize));
    }
    put32(bundle + 4, 16); /* the other member: a whole stream, but too little */
    EXPECT(!takes(full, bundleSize));
    makeBundle();
    put32(bundle + 12, 0xFFFFFFF0u); /* another member's offset */
    EXPECT(!takes(full, bundleSize));
    /* experience that is no table */
    static const s32 wrong[] = {0, -5, INT32_MAX};
    for (int i = 0; i < 3; i++) {
        growth.mBB0_expTable[98] = wrong[i];
        makeBundle();
        EXPECT(!takes(full, bundleSize));
    }
    makeGrowth();
    makeBundle();

    /* a new game whose values no record may have: refused by the check */
    static XgHeroTables t;
#define WITH(change, reason, id)                                                                          \
    do {                                                                                                  \
        change;                                                                                           \
        EXPECT(xgHeroTablesInit(&t, (const uint8_t*)&newGame, sizeof(newGame), bundle, bundleSize) == 1); \
        EXPECT(askWhy(&t, 1, id, 1, codes) == (reason));                                                  \
        makeNewGame();                                                                                    \
    } while (0)
    WITH(newGame.m26C_party[4].m6F_equipment[3] = 0, XG_PARTY_BAD_LOADED_AMMO, 4);
    WITH(newGame.m26C_party[6].m4E_MaxHP = 0, XG_PARTY_BAD_HP, 10);
    WITH(newGame.m16C0_abilities[3].m17_energyPerTurn = 0, XG_PARTY_BAD_AP, 3);
    WITH(newGame.m22B8_ammoCounts[7] = 101, XG_PARTY_BAD_AMMO_TABLE, 0);
    WITH(newGame.m0_names[9][1] = 0x7F, XG_PARTY_BAD_NAME, 9);
    WITH((void)0, XG_PARTY_OK, 9);
#undef WITH
}

/* ---- against the game's own functions ---- */

#ifndef _WIN32
GameState gameState;
BattleBss_800CCCE8 battleEntities;
GameState* pResultGameState = &gameState;
BattleBss_800CCCE8* pResultBattleEntities = &battleEntities;
GameStateCharacter* pLevelUpCharacter;
sLevelUpData* pLevelUpData = &growth;
void levelUpCharacterStats(void);
void levelUpCharacterEtherStats(void);
void learnSkillsAfterBattle(void);
void updateEnergyPerTurn(void);
void unlockGearAttacksByLevel(void);

static uint32_t dice = 1;
int rand(void) { /* ours: the same careers on every run */
    dice ^= dice << 13;
    dice ^= dice >> 17;
    dice ^= dice << 5;
    return (int)(dice >> 8 & 0x7FFF);
}

/* The means of 2,000 careers from the start level to 99, rolled by the
 * game's level-ups (rollMaxHpGrowth, rollMaxMpGrowth, rollStatGrowth). At 99
 * max EP divides by 0: the console's answer there is no growth. */
static void testCareers(void) {
    enum { CAREERS = 2000, STOPS = 4 };
    static const int stops[STOPS] = {2, 10, 50, 99};
    for (int id = 0; id < FORMS; id++) {
        int start = startLevels[id], grewAt99 = 0;
        long sums[STOPS][NUMBERS] = {{0}};
        for (int career = 0; career < CAREERS; career++) {
            GameStateCharacter c = newGame.m26C_party[recordOf(id)];
            int v[NUMBERS], at98 = 0;
            pLevelUpCharacter = &c;
            for (int level = start, stop = 0; level <= 99; level++) {
                if (level > start) {
                    c.m56_battleCommandLoadout = formAt(id, level);
                    c.m62_Level = c.m63_Level2 = level;
                    levelUpCharacterStats();
                    levelUpCharacterEtherStats();
                }
                if (level == 98) at98 = c.m52_MaxMP;
                if (level == 99) grewAt99 += c.m52_MaxMP != at98;
                while (stop < STOPS && stops[stop] < level) stop++; /* below the start: the port's rule, not here */
                if (stop == STOPS || stops[stop] != level) continue;
                numbersOf(&c, v);
                for (int n = 0; n < NUMBERS; n++) sums[stop][n] += v[n];
            }
        }
        nowId = id, nowLevel = 99;
        EXPECT(grewAt99 == 0);
        for (int stop = 0; stop < STOPS; stop++) {
            int v[NUMBERS];
            if (stops[stop] < start || !makeHero(id, stops[stop])) continue;
            numbersOf(&hero, v);
            for (int n = 0; n < NUMBERS; n++) {
                long sum = sums[stop][n], off = labs((long)v[n] * CAREERS - sum);
                EXPECTF(n == 0 ? off * 100 <= 2 * sum : off <= 2 * CAREERS, "number %d: %d, the careers' mean %.2f", n, v[n],
                        (double)sum / CAREERS);
            }
        }
    }
    pLevelUpCharacter = NULL;
}

/* Battles at every level from 1 to 99, the attacks practised and the story far
 * on from level 60: the maker's whole ability row is the game's. */
static void testTaught(void) {
    for (int id = 0; id < FORMS; id++) {
        gameState = newGame;
        for (int level = 1; level <= 99; level++) {
            gameState.m22B6_gameFlags = level >= 60 ? 0x4000 : 0;
            int form = formAt(id, level);
            if (form != recordOf(id) && (level == 1 || form != formAt(id, level - 1))) { /* the form changes: OPX_D0 */
                gameState.m26C_party[form] = gameState.m26C_party[recordOf(id)];
                gameState.m16C0_abilities[form] = gameState.m16C0_abilities[recordOf(id)];
            }
            gameState.m26C_party[form].m62_Level = level;
            for (int i = 0; i < 3; i++) {
                GameStateCharacter* b = &battleEntities.m0_entities[i].m0_base;
                *b = gameState.m26C_party[form];
                b->m56_battleCommandLoadout = form;
                b->m7C_statusFlags[0] = i ? 0x8000 : 0; /* the others are down */
                for (int j = 0; j < 8; j++) b->m90_deathblowProgress[j] = 0xFFFF;
            }
            for (int battle = 0; battle < 20; battle++) {
                learnSkillsAfterBattle();
                updateEnergyPerTurn();
                unlockGearAttacksByLevel();
            }
            makeHero(id, level);
            const u16* want = gameState.m16C0_abilities[form].m0_unlockedAbilitiesBitField;
            const u16* got = moves.m0_unlockedAbilitiesBitField;
            EXPECTF(!memcmp(&moves, &gameState.m16C0_abilities[form], sizeof(moves)),
                    "%04x %04x %04x %04x AP %d, the game's %04x %04x %04x %04x AP %d", got[0], got[1], got[2], got[3],
                    moves.m17_energyPerTurn, want[0], want[1], want[2], want[3],
                    gameState.m16C0_abilities[form].m17_energyPerTurn);
        }
    }
}
#endif

int main(void) {
    makeCodes();
    makeGrowth();
    makeNewGame();
    makeBundle();
    EXPECT(xgHeroTablesInit(&tables, (const uint8_t*)&newGame, sizeof(newGame), bundle, bundleSize) == 1);
    testStart();
    testEveryLevel();
    testBelowStart();
    testMoves();
    testSecondForms();
    testParty();
    testText();
    testOwnLevels();
    testAverageLevel();
    testStoryLevel();
    testRecord();
    testRefusals();
#ifndef _WIN32
    testCareers();
    testTaught();
#endif
    printf("heroestest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
