/* The bosses of a gauntlet at the party's level (boss_level.c, boss_level_game.c) on made-up parties, bosses and attack
 * rows: the numbers against the battle's own formulas (src/battle/b_800941A4.c), the difficulty on top of them, what a
 * battle script reads and writes (gameplay.c), and which two parties a fight compares. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../boss_level_game.c"
#include "main/game_state.h"
#include "menu/menu.h"
#include "system/gameplay.h"
#include "test/env.h"

static int checks;
#include "test/check.h"

GameState gameState;

static unsigned dice = 1;
static int from(int low, int high) {
    dice ^= dice << 13, dice ^= dice >> 17, dice ^= dice << 5;
    return low + (int)(dice % (unsigned)(high - low + 1));
}

/* ---- a made-up world ---- */

enum { WEAK = 0, STRONG = 6, FIRST = 7, SECOND = 8, GEAR_HIT = 0, GEAR_BLOW = 3, ENERGY = 6 };
static XgHeroTables tables;

static sBattle800CDD40Sub rowOf(int power, int formula, int flags) {
    return (sBattle800CDD40Sub){.m10_weaponMask = 0x80, .m11_power = power, .m1A_attackFormula = formula,
                                .m1B_defenceFormula = (flags & 0x100) != 0, .mA_attackFlags = flags};
}

/* Everybody's hits and deathblows are the same here, and each better deathblow is a stronger one. */
static sBattle800CDD40Sub footRow(int row) {
    return row == WEAK ? rowOf(12, 0, 0) : row < FIRST ? rowOf(20, 0, 0) : rowOf(26 + 4 * (row - FIRST), 2, 0);
}
static sBattle800CDD40Sub gearRow(int row) {
    return row < GEAR_BLOW ? rowOf(20, 0, 0) : rowOf(40 + 10 * (row - GEAR_BLOW), 2, 0);
}

/* The parts of a Gear of level n have the number n. */
static void makeTables(void) {
    for (int n = 1; n < 100; n++) {
        MenuGearFrame frame = {.m4_hp = 900 + 160 * n, .m15_etherAmp = 4 + n / 12};
        MenuGearEngine engine = {.mC_output = 8 + n};
        MenuGearArmor armor = {.m8_defence = 40 + 6 * n, .mA_etherDefence = 10 + 2 * n};
        MenuGearWeapon weapon = {.mE_power = 5 + n / 2};
        MenuGearAccessory part = {.mD_defence = n / 2, .mE_etherDefence = n / 4, .m15_type = n % 3 ? 9 : 1, .m16_value = 1,
                                  .m1B_etherAmp = n / 50};
        memcpy(tables.frames[n], &frame, sizeof frame);
        memcpy(tables.engines[n], &engine, sizeof engine);
        memcpy(tables.armors[n], &armor, sizeof armor);
        memcpy(tables.gearWeapons[n], &weapon, sizeof weapon);
        memcpy(tables.gearParts[n], &part, sizeof part);
    }
    for (int gear = 0; gear < XG_HERO_GEARS; gear++) {
        GameStateGear g = {.m74_baseAttackMultiplier = 7 + gear % 5};
        memcpy(tables.game + offsetof(GameState, m978_gears) + (size_t)gear * sizeof g, &g, sizeof g);
    }
}

/* Somebody at a level: every number grows, and what they wear with it (worn: other equipment than the level's). */
static void person(int id, int level, int worn, GameStateCharacter* c, GameStateSize20* moves,
                   uint8_t parts[XG_PARTY_GEAR_EQUIP]) {
    GameStateGear gear = {.m2_frame = worn, .m3_engine = worn, .m8_armor = worn, .m9_accessorySlots = {worn, worn, 0},
                          .m4_slotItem = {worn, 0, 0, worn}, .mC_weapon = {worn}};
    *c = (GameStateCharacter){.m56_battleCommandLoadout = id, .mA0_gearNum = id, .m62_Level = level,
                              .m4E_MaxHP = 40 + 9 * level + id, .m30_maxHpBonus = id % 3,
                              .m58_attack = 6 + level + id, .m28_attackBonus = id % 4, .m59_defence = 4 + level * 3 / 5,
                              .m29_defenceBonus = id % 2, .m2D_accessoryDefence = 2 + worn / 2, .m5B_ether = 5 + level * 4 / 5,
                              .m2B_etherBonus = id % 5, .m5C_etherDefence = 3 + level * 3 / 5, .m2C_etherDefenceBonus = id % 3,
                              .m5E_hitPercentage = 90 + level / 9, .m2E_hitBonus = id % 7, .m5F_evadePercentage = 4 + level / 7,
                              .m2F_evadeBonus = id % 6, .m32_accessoryFlags = id % 2 ? 0x100 : 0};
    c->m4C_HP = c->m4E_MaxHP;
    c->m4_weaponSlots[0].m0_weaponPower = 3 + worn / 2;
    *moves = (GameStateSize20){.m17_energyPerTurn = ENERGY};
    moves->m0_unlockedAbilitiesBitField[0] = 0xC000;                 /* the first two deathblows */
    moves->m0_unlockedAbilitiesBitField[2] = 0x8000 >> GEAR_BLOW;    /* and the first in a Gear */
    memcpy(parts, &gear, XG_PARTY_GEAR_EQUIP);
}

static PcBossFighter fighter(int id, int level, int worn, int gears) {
    GameStateCharacter c;
    GameStateSize20 moves;
    GameStateGear gear;
    uint8_t parts[XG_PARTY_GEAR_EQUIP];
    PcBossFighter f = {0};
    person(id, level, worn, &c, &moves, parts);
    if (!pcBossGear(&gear, &tables, id, parts) || !pcBossFighter(&f, &c, &moves, gears ? &gear : NULL, &attacks)) f.hp = -1;
    return f;
}

static const unsigned char trio[3] = {0, 3, 6};
static PcBossMatch matchOf(int then, int now, int gears) {
    PcBossMatch m = {.count = 3};
    for (int k = 0; k < 3; k++) {
        m.then[k] = fighter(trio[k], then, then, gears);
        m.now[k] = fighter(trio[k], now, now, gears);
    }
    return m;
}

/* ---- the disc, the hero maker and the gauntlet, as boss_level_game.c asks them ---- */

static int discs = 3, reads; /* which discs are there */
int gtCurrentDisc(void) { return 1; }
GtImage* gtRetailImage(int disc) { return discs & disc ? (GtImage*)&discs : NULL; }
const char* gtImageRegion(const GtImage* image) { (void)image; return cardGameRegion() == 'J' ? "JP" : "US"; }
int cardGameRegion(void) { return 'U'; }
uint8_t* gtImageMember(GtImage* image, int dir, int file, int member, int* size) {
    uint8_t* m = malloc(1 + GT_MEMBER_SLACK);
    (void)image;
    if (dir != 0x0C || file != 3) abort();
    *m = (uint8_t)member;
    *size = 1;
    reads++;
    return m;
}
uint8_t* gtLzss(const uint8_t* src, int size, int* outSize) {
    int gear = *src >= 17;
    sBattle800CDD40Sub* rows = calloc(42, sizeof *rows);
    (void)size;
    for (int i = 0; i < 42; i++) rows[i] = gear ? gearRow(i) : footRow(i);
    *outSize = 42 * (int)sizeof *rows;
    return (uint8_t*)rows;
}

const XgHeroTables* xgHeroGameTables(void) { return &tables; }
int xgPartyGameCodes(uint8_t codes[XG_PARTY_CODE_TABLE]) { (void)codes; return 0; }
int xgHeroStoryLevel(int progress) { return progress < 99 ? progress + 1 : 99; } /* step 30: level 31 */

/* A hero's equipment is their level's, better by 20 levels from other shops and by 40 where a hand chose. */
static int makerFails;
int xgHeroMakeLoadout(XgPartyRecord* out, const XgHeroTables* t, const XgHeroLoadout* ask, const uint8_t* codes,
                      XgPartyWhy* why) {
    (void)t, (void)codes, (void)why;
    memset(out, 0, sizeof *out);
    if (makerFails) return XG_PARTY_BAD_SAVE;
    for (int k = 0; k < XG_PARTY_MEMBERS; k++) {
        GameStateCharacter c;
        GameStateSize20 moves;
        if (ask->party.members[k] == XG_PARTY_NONE) continue;
        int level = ask->levels[k] ? ask->levels[k] : ask->party.level, n = out->m3_count++;
        int worn = level + 20 * (ask->shops != XG_HERO_STORY) + 40 * (ask->hand[k].place[XG_HERO_WEAPON] != 0);
        out->m4_members[n] = ask->party.members[k];
        person(ask->party.members[k], level, worn < 99 ? worn : 99, &c, &moves, out->m3B8_gearEquip[n]);
        memcpy(out->m10_characters[n], &c, sizeof c);
        memcpy(out->m1FC_abilities[n], &moves, sizeof moves);
    }
    return XG_PARTY_OK;
}

static struct {
    int level, gear;
    unsigned char party[3];
    const XgHeroLoadout* heroes;
} fight; /* level 0: the bosses are as in the story */
int pcGauntletBossLevel(unsigned char party[3], int* gear, const XgHeroLoadout** heroes) {
    if (!fight.level) return 0;
    memcpy(party, fight.party, 3);
    *gear = fight.gear;
    *heroes = fight.heroes;
    return fight.level;
}

/* ---- the difficulty ---- */

static const int boosts[] = {25, 50, 100, 150, 400};
static void difficulty(int hard, int percent) {
    char text[8];
    snprintf(text, sizeof text, "%d", percent);
    testSetEnv("XG_DIFFICULTY", hard ? "hard" : "normal");
    for (int i = 0; i < GAMEPLAY_ENEMY_STAT_COUNT; i++) {
        static const char* const names[] = {"XG_ENEMY_HP", "XG_ENEMY_ATTACK", "XG_ENEMY_ETHER", "XG_ENEMY_DEFENCE",
                                            "XG_ENEMY_ETHER_DEFENCE", "XG_ENEMY_AGILITY"};
        testSetEnv(names[i], text);
    }
}

enum { SET = 200, TYPE = 1 }; /* no enemy with a profile of its own */

/* A made-up boss, on foot or a Gear. */
static sBattleEntity bossOf(int gear) {
    sBattleEntity e;
    for (size_t i = 0; i < sizeof e; i++) ((u8*)&e)[i] = (u8)from(0, 255); /* what the level has no part in stays */
    e.m15A_flags = gear ? 0x80 : 0;
    e.m0_base.m4E_MaxHP = from(300, 6000);
    e.m0_base.m4C_HP = e.m0_base.m4E_MaxHP;
    e.mA4_gear.m64_maxHp = gear ? from(3000, 60000) : 0;
    e.mA4_gear.m60_hp = e.mA4_gear.m64_maxHp;
    e.m0_base.m58_attack = from(20, 90);
    e.m0_base.m5B_ether = from(10, 80);
    e.m0_base.m59_defence = from(5, 60);
    e.m0_base.m2D_accessoryDefence = from(0, 9);
    e.m0_base.m5C_etherDefence = from(5, 60);
    e.m0_base.m5A_agility = from(4, 16);
    e.m0_base.m5E_hitPercentage = from(80, 120);
    e.m0_base.m5F_evadePercentage = from(5, 60);
    e.m0_base.m4_weaponSlots[0].m0_weaponPower = from(0, 20);
    e.mA4_gear.m3C_engineOutput = from(10, 60);
    e.mA4_gear.m3F_attackMultiplier = 10;
    e.mA4_gear.m12_slots[0].m0_weaponPower = from(0, 20);
    e.mA4_gear.m70_defence = gear ? from(30, 500) : 0;
    e.mA4_gear.m72_etherDefence = gear ? from(10, 200) : 0;
    e.mA4_gear.m9E_etherAmp = from(0, 9);
    return e;
}

static int same(const sBattleEntity* a, const sBattleEntity* b) { return memcmp(a, b, sizeof *a) == 0; }

/* The numbers of a boss under the difficulty alone, as this has always been. */
static int alone(int value, int percent, int most) {
    long long result = ((long long)value * percent + 5000) / 10000;
    return percent == 10000 || value <= 0 ? value : result < 1 ? 1 : result > most ? most : (int)result;
}
static sBattleEntity aloneOf(sBattleEntity e, int hard, int percent) {
    int hp = percent * (hard ? 200 : 100), attack = percent * (hard ? 150 : 100), other = percent * 100;
    GameStateCharacter* c = &e.m0_base;
    GameStateGear* g = &e.mA4_gear;
    c->m4E_MaxHP = alone(c->m4E_MaxHP, hp, 32767);
    c->m4C_HP = alone(c->m4C_HP, hp, 32767);
    g->m64_maxHp = alone(g->m64_maxHp, hp, INT32_MAX);
    g->m60_hp = alone(g->m60_hp, hp, INT32_MAX);
    c->m58_attack = alone(c->m58_attack, attack, 255);
    c->m5B_ether = alone(c->m5B_ether, attack, 255);
    c->m59_defence = alone(c->m59_defence, other, 255);
    c->m5C_etherDefence = alone(c->m5C_etherDefence, other, 255);
    c->m5A_agility = alone(c->m5A_agility, other, c->m5A_agility > 16 ? c->m5A_agility : 16);
    g->m3F_attackMultiplier = alone(g->m3F_attackMultiplier, attack, 255);
    g->m70_defence = alone(g->m70_defence, other, 65535);
    g->m72_etherDefence = alone(g->m72_etherDefence, other, 65535);
    return e;
}

/* With the setting off, and at the story's own level, a boss has the bytes that the difficulty alone gives it, and its
 * script reads and sets the same numbers. */
static int unchanged(void) {
    static const unsigned char bytes[] = {0, 2, 3, 4, 5, 6, 9, 10, 11, 12}, words[] = {0, 1, 3, 13, 14};
    for (int i = 0; i < 4000; i++) {
        int hard = i & 1, percent = boosts[i / 2 % 5], gears = from(0, 1), level = from(1, 99);
        sBattleEntity boss = bossOf(from(0, 1)), off = boss, on = boss;
        difficulty(hard, percent);
        sBattleEntity expected = aloneOf(boss, hard, percent);
        fight.level = 0;
        pcGameplayBattleStart(1, 0);
        pcGameplayEnemyLoaded(&off, 3, SET, TYPE);
        CHECK(same(&off, &expected));
        PcBossMatch m = matchOf(level, level, gears);
        pcBossLevelSet(&m);
        pcGameplayEnemyLoaded(&on, 4, SET, TYPE);
        CHECK(same(&on, &expected) && pcBossLevelOn(4) && !pcBossLevelOn(3));
        for (int k = 0; k < (int)(sizeof bytes + sizeof words); k++) {
            int kind = k >= (int)sizeof bytes, value = from(0, kind ? 5000 : 255);
            int field = kind ? words[k - (int)sizeof bytes] : bytes[k];
            if (!hard && percent == 100) CHECK(pcGameplayEnemyScriptValue(4, kind, field, value, 1) == value);
            int set = pcGameplayEnemyScriptValue(3, kind, field, value, 0);
            CHECK(pcGameplayEnemyScriptValue(4, kind, field, value, 0) == set);
        }
    }
    /* Off, a number that the difficulty has no part in goes through as it is. */
    CHECK(pcGameplayEnemyScriptValue(3, 0, 2, 200, 0) == 200 && pcGameplayEnemyScriptValue(3, 0, 12, 90, 1) == 90);
    difficulty(0, 100);
    return 0;
}

/* The party's level first, the difficulty on top, the field's limit last. */
static int order(void) {
    PcBossFighter then = {.hp = 100, .plain = 100, .blow = 200, .chip = 20, .ether = 50, .guard = 20, .etherGuard = 20,
                          .hit = 90, .evade = 5}, now = then;
    now.hp = 400, now.plain = 400, now.blow = 800, now.ether = 100;
    PcBossMatch m = {.count = 1, .then = {then}, .now = {now}};
    sBattleEntity boss = {.m0_base = {.m4E_MaxHP = 10000, .m4C_HP = 10000, .m58_attack = 50, .m59_defence = 0}}, e;
    pcBossLevelSet(&m);
    static const struct { int hard, percent, hp; } cases[] = {{0, 100, 32767}, {0, 50, 20000}, {0, 25, 10000},
                                                              {1, 50, 32767}, {1, 25, 20000}, {1, 100, 32767}};
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) { /* the level asks for 40000 HP: four times the damage */
        difficulty(cases[i].hard, cases[i].percent);
        e = boss;
        pcGameplayEnemyLoaded(&e, 3, SET, TYPE);
        CHECK(e.m0_base.m4E_MaxHP == cases[i].hp && e.m0_base.m4C_HP == cases[i].hp);
        /* the script's half is half of what the boss has, also where its HP are full */
        CHECK(pcGameplayEnemyScriptValue(3, 1, 1, cases[i].hp, 1) == 10000);
        CHECK(abs(pcGameplayEnemyScriptValue(3, 1, 1, (cases[i].hp + 1) / 2, 1) - 5000) <= 1);
    }
    /* 4 * 50 - 3 * 20 = 140 of 100 HP before, so 560 of 400 now: an attack of 155, and Hard adds a half to that. */
    difficulty(0, 100);
    e = boss;
    pcGameplayEnemyLoaded(&e, 3, SET, TYPE);
    CHECK(e.m0_base.m58_attack == 155);
    difficulty(1, 100);
    e = boss;
    pcGameplayEnemyLoaded(&e, 3, SET, TYPE);
    CHECK(e.m0_base.m58_attack == 233);
    CHECK(pcGameplayEnemyScriptValue(3, 0, 4, 233, 1) == 50);
    difficulty(1, 400); /* 930: full */
    e = boss;
    pcGameplayEnemyLoaded(&e, 3, SET, TYPE);
    CHECK(e.m0_base.m58_attack == 255 && pcGameplayEnemyScriptValue(3, 0, 4, 255, 1) == 50);
    difficulty(0, 100);
    return 0;
}

/* A boss's HP make up for a defence that is full, and count no more than 9999 for a blow. */
static int limits(void) {
    PcBossFighter then = {.hp = 100, .plain = 100, .blow = 200, .chip = 20}, now = then;
    PcBossMatch m = {.count = 1, .then = {then}};
    sBattleEntity boss = {.m0_base = {.m4E_MaxHP = 1000, .m4C_HP = 1000, .m59_defence = 60, .m2D_accessoryDefence = 20}}, e = boss;
    now.plain = 600, now.blow = 1200;
    m.now[0] = now;
    pcBossLevelSet(&m);
    pcGameplayEnemyLoaded(&e, 3, SET, TYPE);
    /* 160 and 560 a turn before; 1275 and 3675 against 255 and 120, where six times the defences would leave 960 and 3360 */
    CHECK(e.m0_base.m59_defence == 255 && e.m0_base.m2D_accessoryDefence == 120 && e.m0_base.m4E_MaxHP == 6875);
    then.plain = then.blow = 1000, now.plain = now.blow = 5000;
    m.then[0] = then, m.now[0] = now;
    boss.m0_base.m59_defence = boss.m0_base.m2D_accessoryDefence = 0;
    pcBossLevelSet(&m);
    e = boss;
    pcGameplayEnemyLoaded(&e, 3, SET, TYPE);
    CHECK(e.m0_base.m4E_MaxHP == 2500); /* 4000 before, 9999 now */
    /* No hit gets through, then as now: the ethers count, 5 * 30 - 4 * 10 = 110 before, 5 * 90 - 4 * 30 = 330 now. */
    then.plain = then.blow = now.plain = now.blow = 100, then.ether = 4 * 30, now.ether = 4 * 90;
    m.then[0] = then, m.now[0] = now;
    boss.m0_base.m59_defence = 200, boss.m0_base.m5C_etherDefence = 10;
    pcBossLevelSet(&m);
    e = boss;
    pcGameplayEnemyLoaded(&e, 3, SET, TYPE);
    CHECK(e.m0_base.m59_defence == 200 && e.m0_base.m5C_etherDefence == 30 && e.m0_base.m4E_MaxHP == 3000);
    return 0;
}

/* A blow is as heavy for the member it hits, on average, also where their HP are far apart. */
static int apart(void) {
    PcBossFighter one = {.hp = 100, .plain = 100, .blow = 100, .chip = 20, .ether = 50};
    PcBossMatch m = {.count = 3, .then = {one, one, one}, .now = {one, one, one}};
    sBattleEntity boss = {.m0_base = {.m4E_MaxHP = 1000, .m4C_HP = 1000, .m58_attack = 10}}, e = boss;
    m.now[0].hp = 50, m.now[2].hp = 300;
    pcBossLevelSet(&m);
    pcGameplayEnemyLoaded(&e, 3, SET, TYPE);
    CHECK(e.m0_base.m58_attack == 9); /* 40 of 100 before; 36 is 72, 36 and 12 in a hundred */
    /* 4 of 1000 before, and now nothing up to 75: the least that gets through */
    boss.m0_base.m58_attack = 1;
    for (int k = 0; k < 3; k++) m.then[k].hp = 1000, m.now[k].hp = 50, m.now[k].guard = 100;
    pcBossLevelSet(&m);
    e = boss;
    pcGameplayEnemyLoaded(&e, 3, SET, TYPE);
    CHECK(e.m0_base.m58_attack == 76);
    return 0;
}

/* A script goes on in the disc's numbers at any level and difficulty. */
static int scripts(void) {
    for (int i = 0; i < 6000; i++) {
        int gear = from(0, 1);
        PcBossMatch m = matchOf(from(1, 99), from(1, 99), gear);
        sBattleEntity boss = bossOf(gear), e = boss;
        const GameStateCharacter *was = &boss.m0_base, *now = &e.m0_base;
        difficulty(i & 1, boosts[i / 2 % 5]);
        pcBossLevelSet(&m);
        pcGameplayEnemyLoaded(&e, 5, SET, TYPE);
        /* what it had at the start */
        CHECK(pcGameplayEnemyScriptValue(5, 1, 0, now->m4E_MaxHP, 1) == was->m4E_MaxHP);
        CHECK(pcGameplayEnemyScriptValue(5, 1, 1, now->m4C_HP, 1) == was->m4C_HP);
        CHECK(pcGameplayEnemyScriptValue(5, 0, 2, e.mA4_gear.m3C_engineOutput, 1) == boss.mA4_gear.m3C_engineOutput);
        CHECK(pcGameplayEnemyScriptValue(5, 0, 4, now->m58_attack, 1) == was->m58_attack);
        CHECK(pcGameplayEnemyScriptValue(5, 0, 5, now->m59_defence, 1) == was->m59_defence);
        CHECK(pcGameplayEnemyScriptValue(5, 0, 6, now->m5A_agility, 1) == was->m5A_agility);
        CHECK(pcGameplayEnemyScriptValue(5, 0, 9, now->m5B_ether, 1) == was->m5B_ether);
        CHECK(pcGameplayEnemyScriptValue(5, 0, 11, now->m5E_hitPercentage, 1) == was->m5E_hitPercentage);
        CHECK(pcGameplayEnemyScriptValue(5, 0, 12, now->m5F_evadePercentage, 1) == was->m5F_evadePercentage);
        CHECK(pcGameplayEnemyScriptValue(5, 2, 0, e.mA4_gear.m64_maxHp, 1) == boss.mA4_gear.m64_maxHp);
        /* it waits until a third is left: that third is a third of what it has */
        int third = now->m4C_HP / 3, sees = pcGameplayEnemyScriptValue(5, 1, 1, third, 1);
        CHECK(third == 0 || abs(sees * 3 - was->m4C_HP) <= was->m4C_HP / 50 + 3 * was->m4C_HP / now->m4C_HP + 3);
        /* a new form: 400 at the most, 350 of them left */
        int most = pcGameplayEnemyScriptValue(5, 1, 0, 400, 0), left = pcGameplayEnemyScriptValue(5, 1, 1, 350, 0);
        CHECK(left <= most && pcGameplayEnemyScriptValue(5, 1, 0, most, 1) == 400);
        CHECK(pcGameplayEnemyScriptValue(5, 1, 1, left, 1) == 350);
        CHECK(pcGameplayEnemyScriptValue(5, 1, 1, 0, 0) == 0 && pcGameplayEnemyScriptValue(5, 1, 1, 1, 0) == 1);
        /* literal numbers, set and read again; a copy of the boss reads the same */
        static const unsigned char fields[] = {2, 4, 5, 9, 10, 11, 12};
        for (size_t k = 0; k < sizeof fields; k++) {
            int value = from(1, 250), set = pcGameplayEnemyScriptValue(5, 0, fields[k], value, 0);
            CHECK(set >= 0 && set <= 255 && pcGameplayEnemyScriptValue(5, 0, fields[k], set, 1) == value);
            pcGameplayEnemyCopied(9, 5);
            CHECK(pcGameplayEnemyScriptValue(9, 0, fields[k], set, 1) == value);
        }
        CHECK(pcGameplayEnemyScriptValue(5, 1, 3, 0xABCD, 0) == 0xABCD); /* no number of its strength */
    }
    difficulty(0, 100);
    return 0;
}

/* ---- against the battle itself ---- */

#ifndef _WIN32
BattleBss_800CCCE8 battleEntities;
BattleBss_800CCCE8* pBattleEntities = &battleEntities;
BattleBss_800C3EB0 battleBssBlock;
u8 battleCharacters[4];
/* The battle overlay's state the attack resolution reads (b_800941A4.c). */
u8 startBattleAttackAnimationVar0, startBattleAttackAnimationVar1, startBattleAttackAnimationVar2;
u8 startBattleAttackAnimationVar3, startBattleAttackAnimationVar4;
sBattleEntity* startBattleAttackAnimationVar5;
GameStateGear* startBattleAttackAnimationVar6;
u8* startBattleAttackAnimationVar7;
sBattleEntity* battleGetSlotStatusSub_currentBattleEntity;
GameStateGear* battleGetSlotStatusSub_currentBattleEntityGear;
sBattle800CDD40Sub* currentEntityBattleStats;
u8* pAttackerGearMode;
u8 battlePartyMemberCount;
u16 partySavedCommandEnabledBF[16];
s32 damageDonePerAttack[11];
u8 initBattleAttackStatusArray0[11];
s32 rand(void) { return 0; } /* everything hits, for the least damage */
void spendBillyGearAmmo(void) {}
void setGearStatusEffectMessage(u8 type, u16 mask) { (void)type, (void)mask; }
int pcArenaRosterMixed(void) { return 0; }
int pcArenaRosterActive(void) { return 0; }
int pcArenaPractice(void) { return 0; }
int pcArenaRosterSide(int entity) { (void)entity; return 0; }
int pcVersusMirrorSlot(int entity) { (void)entity; return 0; }
int pcVersusPartyRules(int entity) { (void)entity; return 0; }
int pcCheatShielded(int entity) { (void)entity; return 0; }
sBattle800CDD40Sub* pcVersusMirrorRows(int entity, int gear) { (void)entity, (void)gear; return NULL; }

void initPartyBattleStats(void);
u8 startBattleAttackAnimation(void);
void startBattleAttackAnimationVar8_0(void);
void startGearAttackAnimationVar8_0(void);
void (*startBattleAttackAnimationVar8[8])(void) = {startBattleAttackAnimationVar8_0};
void (*startGearAttackAnimationVar8[8])(void) = {startGearAttackAnimationVar8_0};

enum { HIT, SPELL }; /* the enemies' two rows, */
enum { CAST = 30 };  /* and the heroes' ether */

/* The three at a level as the loader and the battle's start leave them. */
static void enter(int level, int gears) {
    memset(&battleEntities, 0, sizeof battleEntities);
    memset(&gameState, 0, sizeof gameState);
    for (int k = 0; k < 3; k++) {
        sBattleEntity* e = &battleEntities.m0_entities[k];
        uint8_t parts[XG_PARTY_GEAR_EQUIP];
        person(trio[k], level, level, &e->m0_base, &gameState.m16C0_abilities[trio[k]], parts);
        pcBossGear(&e->mA4_gear, &tables, trio[k], parts);
        battleCharacters[k] = trio[k];
        for (int i = 0; i < 38; i++) battleEntities.m1058_partyBattleStats[k][i] = footRow(i);
        for (int i = 0; i < 42; i++) battleEntities.m2228_mechaBattleStats[k][i] = gearRow(i);
        battleEntities.m1058_partyBattleStats[k][CAST] = battleEntities.m2228_mechaBattleStats[k][CAST] = rowOf(20, 1, 0x100);
    }
    battleEntities.m35D8_enemiesBattleStats[HIT] = rowOf(20, 0, 0);
    battleEntities.m35D8_enemiesBattleStats[SPELL] = rowOf(20, 1, 0x100);
    initPartyBattleStats();
    for (int k = 0; k < 3; k++) battleEntities.m0_entities[k].m15A_flags = gears ? 0x80 : 0;
}

static int blow(int attacker, int row, int target) {
    battleEntities.m5FC1_performAttackSub3_attacker = attacker;
    battleEntities.m5FC2_battleGetSlotStatusSub_current28Index = row;
    battleEntities.m5FAC_entitiesHitInCurrentAttackBF = 1 << target;
    startBattleAttackAnimation();
    return battleEntities.m5F6C_damageDonePerAttack[target];
}

/* What four turns of everybody take off the boss in slot 3: on foot the hits, then one of the two deathblows; in Gears
 * a hit more every fourth turn, for the attack level that a deathblow needs. Or an ether each turn where that does more. */
static int fourTurns(int gears, int* casts) {
    int all = 0;
    for (int k = 0; k < 3; k++) {
        int hits = gears ? 5 * blow(k, GEAR_HIT, 3) + 4 * blow(k, GEAR_BLOW, 3)
                         : 4 * (ENERGY - 3) * blow(k, WEAK, 3) + 2 * blow(k, FIRST, 3) + 2 * blow(k, SECOND, 3);
        int ether = 4 * blow(k, CAST, 3);
        *casts += ether > hits;
        all += ether > hits ? ether : hits;
    }
    return all;
}

/* What the boss's hit or spell takes off everybody, as shares of their HP; point: what one HP more of each would be. */
static double atAll(int row, int gears, int* most, double* point) {
    double all = *most = *point = 0;
    for (int k = 0; k < 3; k++) {
        const sBattleEntity* e = &battleEntities.m0_entities[k];
        int hp = gears ? e->mA4_gear.m64_maxHp : e->m0_base.m4E_MaxHP, one = blow(3, row, k);
        if (one > *most) *most = one;
        *point += 1.0 / hp;
        all += 1.0 * one / hp;
    }
    return all;
}

/* A plain boss: nothing about it but the numbers, no element, weakness or status. */
static sBattleEntity plainBoss(int gear) {
    sBattleEntity from = bossOf(gear), e = {.m15A_flags = from.m15A_flags};
    e.m0_base.m4E_MaxHP = e.m0_base.m4C_HP = from.m0_base.m4E_MaxHP;
    e.m0_base.m58_attack = from.m0_base.m58_attack;
    e.m0_base.m5B_ether = from.m0_base.m5B_ether;
    e.m0_base.m59_defence = from.m0_base.m59_defence;
    e.m0_base.m2D_accessoryDefence = from.m0_base.m2D_accessoryDefence;
    e.m0_base.m5C_etherDefence = from.m0_base.m5C_etherDefence;
    e.m0_base.m5E_hitPercentage = from.m0_base.m5E_hitPercentage;
    e.m0_base.m5F_evadePercentage = from.m0_base.m5F_evadePercentage;
    e.m0_base.m4_weaponSlots[0] = from.m0_base.m4_weaponSlots[0];
    e.mA4_gear.m64_maxHp = e.mA4_gear.m60_hp = from.mA4_gear.m64_maxHp;
    e.mA4_gear.m3C_engineOutput = from.mA4_gear.m3C_engineOutput;
    e.mA4_gear.m3F_attackMultiplier = from.mA4_gear.m3F_attackMultiplier;
    e.mA4_gear.m12_slots[0] = from.mA4_gear.m12_slots[0];
    e.mA4_gear.m70_defence = from.mA4_gear.m70_defence;
    e.mA4_gear.m72_etherDefence = from.mA4_gear.m72_etherDefence;
    e.mA4_gear.m9E_etherAmp = from.mA4_gear.m9E_etherAmp;
    return e;
}

/* A fight at two levels in the battle's own arithmetic: as many turns, on average the same share of a member's HP a blow,
 * and as many misses. */
static int fights(void) {
    static int full, turns, blows, casts;
    double all[2] = {0};
    for (int i = 0; i < 6000; i++) {
        int gears = i & 1, then = from(1, 99), now = from(1, 99);
        int hp[2], most[2][2];
        double took[2][2], point[2];
        sBattleEntity boss = plainBoss(gears), *e = &battleEntities.m0_entities[3];
        PcBossMatch m = matchOf(then, now, gears);
        int quicker = 0, surer = 0; /* the three's evade and hit, now against then */
        if (i % 8 < 2) { /* one that hardly a hit gets through to */
            if (gears) boss.mA4_gear.m70_defence = from(800, 4000);
            else boss.m0_base.m59_defence = from(90, 250), boss.m0_base.m2D_accessoryDefence = from(0, 250);
            boss.m0_base.m5C_etherDefence = from(0, 9), boss.mA4_gear.m72_etherDefence = 0;
        }
        enter(then, gears);
        for (int k = 0; k < 3; k++) { /* the fighters are what the battle makes of them */
            const sBattleEntity* p = &battleEntities.m0_entities[k];
            CHECK(m.then[k].hp == (gears ? p->mA4_gear.m64_maxHp : p->m0_base.m4E_MaxHP));
            CHECK(m.then[k].hit == p->m0_base.m5E_hitPercentage && m.then[k].evade == p->m0_base.m5F_evadePercentage);
            quicker += m.now[k].evade - m.then[k].evade;
            surer += m.now[k].hit - m.then[k].hit;
        }
        *e = boss;
        int before = fourTurns(gears, &casts);
        for (int row = HIT; row <= SPELL; row++) took[0][row] = atAll(row, gears, &most[0][row], &point[0]);
        enter(now, gears);
        *e = boss;
        pcBossLevelSet(&m);
        pcGameplayEnemyLoaded(e, 3, SET, TYPE);
        hp[0] = gears ? boss.mA4_gear.m64_maxHp : boss.m0_base.m4E_MaxHP;
        hp[1] = gears ? e->mA4_gear.m64_maxHp : e->m0_base.m4E_MaxHP;
        int after = fourTurns(gears, &casts);
        for (int row = HIT; row <= SPELL; row++) took[1][row] = atAll(row, gears, &most[1][row], &point[1]);
        CHECK(abs(3 * (e->m0_base.m5E_hitPercentage - boss.m0_base.m5E_hitPercentage) - quicker) <= 3);
        CHECK(abs(3 * (e->m0_base.m5F_evadePercentage - boss.m0_base.m5F_evadePercentage) - surer) <= 3 || !e->m0_base.m5F_evadePercentage);
        full += e->m0_base.m59_defence == 255;
        /* (each hit is rounded down) */
        if (hp[1] < (gears ? INT32_MAX : 32767) && hp[1] > 100 && before > 2000 && after > 2000) {
            double was = 1.0 * hp[0] / before, is = 1.0 * hp[1] / after;
            if (is >= was * 1.03 || is <= was * 0.97) {
                fprintf(stderr, "%s %d to %d: %.2f turns, now %.2f\n", gears ? "Gears" : "foot", then, now, 4 * was, 4 * is);
            }
            CHECK(is < was * 1.03 && is > was * 0.97);
            turns++;
        }
        /* One more of the boss's attack or ether takes 4 or 5 HP more of each, and a hit takes 1 at least: no share is
         * nearer than that. */
        double step[2] = {gears ? 4 * e->mA4_gear.m3F_attackMultiplier : 5, gears ? 5 * (e->mA4_gear.m9E_etherAmp / 4 + 1) : 6};
        int number[2] = {gears ? e->mA4_gear.m3C_engineOutput : e->m0_base.m58_attack, e->m0_base.m5B_ether};
        for (int row = HIT; row <= SPELL; row++) {
            /* full; its weapon alone; no harm before; or a blow of the most there is */
            if (number[row] == 255 || number[row] == 1 || most[0][row] <= 1 || most[1][row] >= 9999) continue;
            double was = took[0][row], is = took[1][row];
            /* (a Gear's ether is rounded down by quarters) */
            double off = was * 0.03 + step[row] * point[1] + (gears ? 4 * point[0] : 0);
            if (is > was + off || is < was - off) {
                fprintf(stderr, "%s %d to %d, row %d: %.4f, now %.4f\n", gears ? "Gears" : "foot", then, now, row, was / 3, is / 3);
            }
            CHECK(is <= was + off && is >= was - off);
            blows++;
            all[0] += was;
            all[1] += is;
        }
    }
    printf("bossleveltest: %d fights with the same turns, %d by ether, %d blows with the same share (%.3f of it on average), "
           "%d full defences\n", turns, casts, blows, all[1] / all[0], full);
    CHECK(turns > 4000 && casts > 500 && blows > 5000 && full > 50);
    CHECK(all[1] > all[0] * 0.995 && all[1] < all[0] * 1.005); /* neither the harder nor the easier way */
    return 0;
}
#endif

/* ---- whom a fight compares ---- */

static int whom(void) {
    static const unsigned char party[3] = {0, 9, 0xFF};
    XgHeroLoadout heroes = {.party = {{0, 9, XG_PARTY_NONE}, 60}, .shops = XG_HERO_BEST, .levels = {0, 40}};
    heroes.hand[0].place[XG_HERO_WEAPON] = XG_HERO_THING(3);
    sBattleEntity boss = bossOf(0), e;
    memset(&attacks, 0, sizeof attacks);
    memcpy(fight.party, party, 3);
    for (int gears = 0; gears < 2; gears++) {
        PcBossMatch m;
        /* heroes: their levels count, whatever they wear; of the story's party Fei stands in for one who joins later */
        CHECK(makeMatch(&m, 20, party, gears, &heroes) && m.count == 2);
        PcBossFighter want[4] = {fighter(0, 20, 20, gears), fighter(0, 20, 20, gears), fighter(0, 60, 60, gears),
                                 fighter(9, 40, 40, gears)};
        CHECK(!memcmp(&m.then[0], &want[0], sizeof *want) && !memcmp(&m.then[1], &want[1], sizeof *want));
        CHECK(!memcmp(&m.now[0], &want[2], sizeof *want) && !memcmp(&m.now[1], &want[3], sizeof *want));
        CHECK(makeMatch(&m, 99, party, gears, &heroes));
        want[1] = fighter(9, 99, 99, gears);
        CHECK(!memcmp(&m.then[1], &want[1], sizeof *want));
        /* a save's party: as it stands in the game, with what it wears */
        for (int k = 0; k < 2; k++) {
            GameStateGear* gear = &gameState.m978_gears[party[k]];
            uint8_t parts[XG_PARTY_GEAR_EQUIP];
            person(party[k], 50, 90, &gameState.m26C_party[party[k]], &gameState.m16C0_abilities[party[k]], parts);
            CHECK(pcBossGear(gear, &tables, party[k], parts));
            want[k] = fighter(party[k], 50, 90, gears);
        }
        CHECK(makeMatch(&m, 20, party, gears, NULL) && m.count == 2);
        CHECK(!memcmp(&m.now[0], &want[0], sizeof *want) && !memcmp(&m.now[1], &want[1], sizeof *want));
    }
    CHECK(reads == 11 + XG_HERO_GEARS); /* once */

    /* through a battle's start: on, and off again with the next battle */
    fight.level = 20;
    fight.heroes = &heroes;
    pcGameplayBattleStart(1, 0);
    e = boss;
    pcGameplayEnemyLoaded(&e, 3, SET, TYPE);
    CHECK(pcBossLevelOn(3) && !pcBossLevelOn(4) && e.m0_base.m4E_MaxHP > 2 * boss.m0_base.m4E_MaxHP);
    CHECK(e.m0_base.m5A_agility == boss.m0_base.m5A_agility);
    makerFails = 1; /* no party to go by: the boss stays */
    pcGameplayBattleStart(1, 0);
    e = boss;
    pcGameplayEnemyLoaded(&e, 3, SET, TYPE);
    CHECK(same(&e, &boss) && !pcBossLevelOn(3));
    makerFails = 0;
    fight.level = 0;
    pcGameplayBattleStart(1, 0);
    pcGameplayEnemyLoaded(&e, 3, SET, TYPE);
    CHECK(same(&e, &boss) && !pcBossLevelOn(3));
    /* and without a disc */
    haveAttacks = discs = 0;
    fight.level = 20;
    pcGameplayBattleStart(1, 0);
    pcGameplayEnemyLoaded(&e, 3, SET, TYPE);
    CHECK(same(&e, &boss) && !pcBossLevelOn(3));
    discs = 3;
    fight.level = 0;
    return 0;
}

int main(void) {
    testSetEnv("XG_SETTINGS", "none");
    difficulty(0, 100);
    makeTables();
    CHECK(readAttacks() == 1);
    reads = 0;
    haveAttacks = 0;
    CHECK(whom() == 0);
    CHECK(unchanged() == 0);
    CHECK(order() == 0);
    CHECK(limits() == 0);
    CHECK(apart() == 0);
    CHECK(scripts() == 0);
#ifndef _WIN32
    CHECK(fights() == 0);
#endif
    printf("bossleveltest: %d checks passed\n", checks);
    return 0;
}
