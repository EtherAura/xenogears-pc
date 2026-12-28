/* Ready-made heroes (heroes.h): the new game's characters grown to a level by
 * the game's own rules, with the average of its dice. The rules are
 * src/battle_result/br_801DE5C4.c's; the comments name the functions. */

#include "heroes.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "battle_result/battle_result.h"
#include "common.h"
#include "main/game_state.h"
#include "saves.h"
#include "system/gametext.h"

_Static_assert(sizeof(GameState) == XG_HERO_GAME_BYTES, "the game state is 0x2358 bytes on the PS1");
_Static_assert(sizeof(sLevelUpData) == XG_HERO_LEVEL_BYTES && sizeof(sLevelUpCharData) == 0x110,
               "the level data's layout");

enum { FEI, ELLY, CITAN, BART, BILLY, RICO, EMERALDA, CHU_CHU, MARIA, CITAN_SWORD, EMERALDA_ADULT, HEROES };

#define LEVEL_MAX 99
#define EMERALDA_GROWS_UP 60 /* the last level the adult Emeralda grew as the child */

/* Whose record a hero starts from, the level that record is at, and the Gear.
 * The new game's records and abilities of the second forms (9 and 10) are
 * placeholders: the game copies the first form's over them when the form
 * changes (field opcode EX 0xD0), and so does this. */
static const struct {
    uint8_t record, start, gear;
} heroes[HEROES] = {
    [FEI] = {FEI, 1, 0},           [ELLY] = {ELLY, 1, 2},
    [CITAN] = {CITAN, 3, 3},       [BART] = {BART, 1, 4},
    [BILLY] = {BILLY, 1, 5},       [RICO] = {RICO, 10, 6},
    [EMERALDA] = {EMERALDA, 1, 9}, [CHU_CHU] = {CHU_CHU, 1, 7},
    [MARIA] = {MARIA, 1, 8},       [CITAN_SWORD] = {CITAN, 3, 3},
    [EMERALDA_ADULT] = {EMERALDA, 1, 9},
};

/* The id a hero has at a level: the level data's row, and the game's rules by id. */
static int formAt(int id, int level) {
    return id == EMERALDA_ADULT && level <= EMERALDA_GROWS_UP ? EMERALDA : id;
}

static int refuse(XgPartyWhy* why, int reason, int member, const char* fmt, ...) __attribute__((format(printf, 4, 5)));
static int refuse(XgPartyWhy* why, int reason, int member, const char* fmt, ...) {
    if (why != NULL) {
        va_list ap;
        va_start(ap, fmt);
        why->reason = reason;
        why->member = member;
        vsnprintf(why->text, sizeof(why->text), fmt, ap);
        va_end(ap);
    }
    return reason;
}

/* ---- the tables ---- */

static uint32_t rd32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static int32_t experienceAt(const XgHeroTables* t, int i) {
    return (int32_t)rd32(t->levels + offsetof(sLevelUpData, mBB0_expTable) + 4 * i);
}

static void levelRow(const XgHeroTables* t, int form, sLevelUpCharData* row) {
    memcpy(row, t->levels + offsetof(sLevelUpData, m0_chars) + form * sizeof(*row), sizeof(*row));
}

static void newGameCharacter(const XgHeroTables* t, int id, GameStateCharacter* c) {
    memcpy(c, t->game + offsetof(GameState, m26C_party) + id * sizeof(*c), sizeof(*c));
}

/* The level data out of its bundle: the member at the first offset. */
static int unpackLevels(uint8_t out[XG_HERO_LEVEL_BYTES], const uint8_t* bundle, size_t size) {
    if (bundle == NULL || size < 8 || size > INT32_MAX) return 0;
    uint32_t count = rd32(bundle);
    if (count < 1 || count > (size - 4) / 4) return 0;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t at = rd32(bundle + 4 + 4 * i);
        if (at < 4 + 4 * count || at >= size) return 0;
    }
    /* to the bundle's end: a stream may read a little into what follows it */
    uint32_t at = rd32(bundle + 4);
    int got = 0;
    uint8_t* data = gtLzss(bundle + at, (int)(size - at), &got);
    int ok = data != NULL && got >= XG_HERO_LEVEL_BYTES;
    if (ok) memcpy(out, data, XG_HERO_LEVEL_BYTES);
    free(data);
    return ok;
}

int xgHeroTablesInit(XgHeroTables* t, const uint8_t* game, size_t gameSize, const uint8_t* bundle, size_t bundleSize) {
    t->ready = 0;
    t->haveEquipment = 0;
    if (game == NULL || gameSize < XG_HERO_GAME_BYTES || !unpackLevels(t->levels, bundle, bundleSize)) return 0;
    int64_t sum = 0;
    for (int i = 0; i < LEVEL_MAX; i++) {
        if (experienceAt(t, i) < 1) return 0;
        sum += experienceAt(t, i);
    }
    if (sum > INT32_MAX) return 0;
    memcpy(t->game, game, XG_HERO_GAME_BYTES);
    t->ready = 1;
    return 1;
}

/* ---- the party rule ---- */

int xgHeroParty(int members[XG_PARTY_MEMBERS], int* why) {
    int ignored;
    if (why == NULL) why = &ignored;
    int packed[XG_PARTY_MEMBERS] = {XG_PARTY_NONE, XG_PARTY_NONE, XG_PARTY_NONE};
    int count = 0;
    unsigned here = 0;
    for (int k = 0; k < XG_PARTY_MEMBERS; k++) {
        int id = members[k];
        if (id == XG_PARTY_NONE) continue;
        if (id < 0 || id >= HEROES) return *why = XG_HERO_PARTY_UNKNOWN, 0;
        if (here & 1u << id) return *why = XG_HERO_PARTY_TWICE, 0;
        here |= 1u << id;
        packed[count++] = id;
    }
    if (here & 1u << CITAN && here & 1u << CITAN_SWORD) return *why = XG_HERO_PARTY_BOTH_CITAN, 0;
    if (here & 1u << EMERALDA && here & 1u << EMERALDA_ADULT) return *why = XG_HERO_PARTY_BOTH_EMERALDA, 0;
    if (count == 0) return *why = XG_HERO_PARTY_NOBODY, 0;
    memcpy(members, packed, sizeof(packed));
    *why = XG_HERO_PARTY_OK;
    return count;
}

/* ---- the numbers ---- */

/* The numbers that grow, in hundredths while they do. From ATTACK on they
 * are in the order of sLevelUpCharData.mBC_statGoals. */
enum { MAX_HP, MAX_EP, ATTACK, DEFENCE, HIT, EVADE, ETHER, ETHER_DEFENCE, NUMBERS };

static void newGameNumbers(const XgHeroTables* t, int id, int v[NUMBERS]) {
    GameStateCharacter c;
    newGameCharacter(t, id, &c);
    v[MAX_HP] = c.m4E_MaxHP * 100;
    v[MAX_EP] = c.m52_MaxMP * 100;
    v[ATTACK] = c.m58_attack * 100;
    v[DEFENCE] = c.m59_defence * 100;
    v[HIT] = c.m5E_hitPercentage * 100;
    v[EVADE] = c.m5F_evadePercentage * 100;
    v[ETHER] = c.m5B_ether * 100;
    v[ETHER_DEFENCE] = c.m5C_etherDefence * 100;
}

static int whole(int hundredths) { return (hundredths + 50) / 100; }
static int atMost(int v, int cap) { return v < cap ? v : cap; }

/* rollStatGrowth, rollMaxMpGrowth: one point when the chance - 50 and a die
 * of 0-99 come above 49, so on that many of the 100 faces. The division is the
 * console's: max EP's `left` is 0 at level 99, where it answers -1, or 1 for a
 * number above its goal. */
static int pointChance(int goal, int now, int left) {
    int chance = R3000_DIV((goal - now) * 100, left);
    return chance < 0 ? 0 : atMost(chance, 100);
}

/* rollMaxHpGrowth: the sum over the die's 100 faces, the average in hundredths. */
static int hpGain(int goal, int now, int level) {
    int sum = 0;
    for (int die = 0; die < 100; die++) {
        int gain = die * (goal - (level - 99) - now) / ((100 - level) * 100) + 2;
        if (gain > 0) sum += gain;
    }
    return sum;
}

/* One level-up, to `level` (levelUpCharacterStats, levelUpCharacterEtherStats). */
static void levelUp(const sLevelUpCharData* row, int level, int v[NUMBERS]) {
    v[MAX_HP] = atMost(v[MAX_HP] + hpGain(row->mB8_maxHpGoal99, whole(v[MAX_HP]), level), 99900);
    v[MAX_EP] = atMost(v[MAX_EP] + pointChance(row->mC8_maxMpGoal99, whole(v[MAX_EP]), 99 - level), 9900);
    for (int n = ATTACK; n < NUMBERS; n++) {
        v[n] = atMost(v[n] + pointChance(row->mBC_statGoals[n - ATTACK][0], whole(v[n]), 100 - level), 20000);
    }
}

/* Below the level a character starts at (Citan 1-2, Rico 1-9) the game has
 * nothing to follow. This is the port's own rule: a straight line up to the
 * character's own number at the start level, from the average at level 1 of
 * those who start there (Emeralda, who starts far above them, left out), or
 * from the character's own number where that is smaller. */
static void numbersBelowStart(const XgHeroTables* t, int level, int start, int v[NUMBERS]) {
    static const uint8_t beginners[] = {FEI, ELLY, BART, BILLY, CHU_CHU, MARIA};
    const int count = (int)sizeof(beginners);
    int sum[NUMBERS] = {0};
    for (int i = 0; i < count; i++) {
        int one[NUMBERS];
        newGameNumbers(t, beginners[i], one);
        for (int n = 0; n < NUMBERS; n++) sum[n] += one[n];
    }
    for (int n = 0; n < NUMBERS; n++) {
        int first = atMost(sum[n] / count, v[n]);
        v[n] = first + (v[n] - first) * (level - 1) / (start - 1);
    }
}

static void numbersAt(const XgHeroTables* t, int id, int level, int v[NUMBERS]) {
    int start = heroes[id].start;
    newGameNumbers(t, heroes[id].record, v);
    if (level < start) {
        numbersBelowStart(t, level, start, v);
        return;
    }
    for (int l = start + 1; l <= level; l++) {
        sLevelUpCharData row;
        levelRow(t, formAt(id, l), &row);
        levelUp(&row, l, v);
    }
}

/* ---- the moves ---- */

/* Bit `n` (from 1) of an ability word, as the requirement lists count them;
 * the console's shift takes the count's low five bits. */
static int hasBit(unsigned word, int n) { return (word & 0x8000u >> ((n - 1) & 31)) != 0; }

/* What battles at `level` teach (learnSkillsAfterBattle, updateEnergyPerTurn,
 * unlockGearAttacksByLevel), every attack practised as often as asked and the
 * story far enough for the last six deathblows and the seventh AP. Whom each
 * rule leaves out is learnSkillsAfterBattle's. */
static void learnAt(const XgHeroTables* t, int form, int level, GameStateSize20* a) {
    u16* moves = a->m0_unlockedAbilitiesBitField;
    sLevelUpCharData row;
    levelRow(t, form, &row);

    if (form != CHU_CHU && form != MARIA) { /* learnDeathblow: in order, none past one still to come */
        for (int i = 0; i < 13; i++) {
            if (moves[0] & 0x8000 >> i) continue;
            if (row.m100_deathblowLevels[i] > level) break;
            moves[0] |= 0x8000 >> i;
        }
    }
    if (form != EMERALDA_ADULT) { /* learnChiAbility */
        for (int i = 0; i < 12 && row.mF0_learnLevels[i] != 0xFF; i++) {
            if (level >= row.mF0_learnLevels[i]) moves[1] |= 0x8000 >> i;
        }
    }
    if (form != CHU_CHU && form != MARIA && form != EMERALDA_ADULT) { /* unlockGearAttacksFromDeathblows */
        for (int i = 0; i < 9 && row.mD0_gearAttackRequirements[i] != 0xFF; i++) {
            if (hasBit(moves[0], row.mD0_gearAttackRequirements[i])) moves[2] |= 0x8000 >> (i + 3);
        }
    }
    if (form != MARIA && form != CITAN_SWORD && form != EMERALDA_ADULT) { /* unlockGearChiAbilities */
        for (int i = 0; i < 13 && row.mE0_gearChiRequirements[i] != 0; i++) {
            if (hasBit(moves[1], row.mE0_gearChiRequirements[i])) moves[3] |= 0x8000 >> i;
        }
    }
    if (form == MARIA) { /* unlockMariaGearAttacks: levels in the same list */
        for (int i = 0; i < 9 && row.mD0_gearAttackRequirements[i] != 0xFF; i++) {
            if (level >= row.mD0_gearAttackRequirements[i]) moves[2] |= 0x1000 >> i;
        }
    }
    if (level >= 50) moves[2] |= 8;
    if (level >= 60) moves[2] |= 4;
    if (level >= 70) moves[2] |= 2;

    u8* energy = &a->m17_energyPerTurn;
    while (*energy >= 3 && *energy <= 6 && level >= (*energy < 6 ? row.mCC_energyLevels[*energy - 3] : 50)) ++*energy;
}

/* ---- the record ---- */

/* The new game's name of an id. Its codes end at the first 0x000F, a save's at a 0. */
static int heroName(const XgHeroTables* t, int id, const uint8_t* codes, uint8_t out[XG_PARTY_NAME]) {
    uint8_t name[XG_PARTY_NAME] = {0};
    const uint8_t* src = t->game + offsetof(GameState, m0_names) + id * XG_PARTY_NAME;
    for (int i = 0; i < XG_PARTY_NAME && (src[i] | src[i + 1] << 8) != 0x000F; i += 2) memcpy(name + i, src + i, 2);
    return xgPartyDecodeName(name, codes, out);
}

static int heroCharacter(const XgHeroTables* t, int id, int level, GameStateCharacter* c) {
    int v[NUMBERS];
    numbersAt(t, id, level, v);
    newGameCharacter(t, heroes[id].record, c);
    c->m4C_HP = c->m4E_MaxHP = whole(v[MAX_HP]);
    c->m50_MP = c->m52_MaxMP = whole(v[MAX_EP]);
    c->m58_attack = whole(v[ATTACK]);
    c->m59_defence = whole(v[DEFENCE]);
    c->m5E_hitPercentage = whole(v[HIT]);
    c->m5F_evadePercentage = whole(v[EVADE]);
    c->m5B_ether = whole(v[ETHER]);
    c->m5C_etherDefence = whole(v[ETHER_DEFENCE]);
    c->m62_Level = c->m63_Level2 = level;
    int32_t earned = 0;
    for (int i = 0; i < level - 1; i++) earned += experienceAt(t, i);
    c->m3C_experience = c->m40_experience2 = earned;
    c->m44_expToNextLevel = c->m48_expToNextLevel2 = experienceAt(t, level - 1);
    c->m56_battleCommandLoadout = id;
    c->mA0_gearNum = heroes[id].gear;
    if (t->haveEquipment) {
        sLevelUpCharData row;
        levelRow(t, id, &row);
        if (id == CITAN_SWORD) {
            /* The sword alone comes from the second form's placeholder. */
            c->m6A_weaponModifier[0] = t->game[offsetof(GameState, m26C_party[CITAN_SWORD].m6A_weaponModifier)];
        }
        return xgHeroEquip(c, t, row.mBC_statGoals[ETHER - ATTACK][0] > row.mBC_statGoals[0][0]);
    }
    return 1;
}

static void heroAbilities(const XgHeroTables* t, int id, int level, GameStateSize20* a) {
    memcpy(a, t->game + offsetof(GameState, m16C0_abilities) + heroes[id].record * sizeof(*a), sizeof(*a));
    for (int l = 1; l <= level; l++) learnAt(t, formAt(id, l), l, a);
}

int xgHeroMake(XgPartyRecord* out, const XgHeroTables* t, const XgHeroAsk* ask, const uint8_t* codes, XgPartyWhy* why) {
    XgHeroLoadout loadout = {*ask, XG_HERO_ITEMS_FEW};
    return xgHeroMakeLoadout(out, t, &loadout, codes, why);
}

int xgHeroMakeLoadout(XgPartyRecord* out, const XgHeroTables* t, const XgHeroLoadout* loadout, const uint8_t* codes,
                      XgPartyWhy* why) {
    const XgHeroAsk* ask = &loadout->party;
    static const char* const rules[] = {
        [XG_HERO_PARTY_UNKNOWN] = "an id that is not 0-10",
        [XG_HERO_PARTY_TWICE] = "somebody twice",
        [XG_HERO_PARTY_BOTH_CITAN] = "both forms of Citan",
        [XG_HERO_PARTY_BOTH_EMERALDA] = "both forms of Emeralda",
        [XG_HERO_PARTY_NOBODY] = "nobody",
    };
    memset(out, 0, sizeof(*out));
    if (codes == NULL) return refuse(why, XG_PARTY_NO_CODES, -1, "no character-code table to decode the names with");
    if (!t->ready) return refuse(why, XG_PARTY_BAD_SAVE, -1, "no new game's tables to make a hero from");
    int level = ask->level;
    if (level < 1 || level > LEVEL_MAX) return refuse(why, XG_PARTY_BAD_LEVEL, -1, "level %d, not 1-99", level);
    int members[XG_PARTY_MEMBERS], rule;
    memcpy(members, ask->members, sizeof(members));
    int count = xgHeroParty(members, &rule);
    if (count == 0) {
        return refuse(why, XG_PARTY_BAD_MEMBERS, -1, "members %d, %d, %d: %s", members[0], members[1], members[2],
                      rules[rule]);
    }

    out->m0_format = XG_PARTY_FORMAT;
    out->m1_region = (uint8_t)cardGameRegion();
    out->m3_count = (uint8_t)count;
    out->m8_size[0] = XG_PARTY_BYTES & 0xFF;
    out->m8_size[1] = XG_PARTY_BYTES >> 8;
    for (int k = 0; k < XG_PARTY_MEMBERS; k++) {
        int id = members[k];
        out->m4_members[k] = (uint8_t)id;
        if (id == XG_PARTY_NONE) continue;
        GameStateCharacter c;
        GameStateSize20 a;
        if (!heroCharacter(t, id, level, &c)) {
            return refuse(why, XG_PARTY_BAD_SAVE, k, "member %d (id %d): invalid starting equipment", k + 1, id);
        }
        heroAbilities(t, id, level, &a);
        memcpy(out->m10_characters[k], &c, sizeof(c));
        memcpy(out->m1FC_abilities[k], &a, sizeof(a));
        memcpy(out->m3B8_gearEquip[k], t->game + offsetof(GameState, m978_gears) + heroes[id].gear * sizeof(GameStateGear),
               XG_PARTY_GEAR_EQUIP);
        if (!heroName(t, id, codes, out->m25C_names[k])) {
            return refuse(why, XG_PARTY_BAD_NAME, k, "member %d (id %d): a name the code table cannot decode", k + 1, id);
        }
    }
    memcpy(out->m358_ammoTable, t->game + offsetof(GameState, m22B8_ammoCounts), XG_PARTY_AMMO_TABLE);
    if (t->haveEquipment) xgHeroSupply(out, t, level, loadout->items);
    return xgPartyCheck(out, codes, why);
}
