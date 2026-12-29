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
#define STRONGER 15 /* levels ahead of the story, for XG_HERO_STRONGER */
#define LATE_MOVES 60 /* a party's level when the story sets game flag 0x4000, which the last moves wait for */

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
    t->haveGear = 0;
    memset(t->names, 0, sizeof(t->names));
    memset(t->gearNames, 0, sizeof(t->gearNames));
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

int xgHeroPack(XgHeroLoadout* loadout, int* why) {
    XgHeroLoadout packed = *loadout;
    int count = xgHeroParty(packed.party.members, why);
    if (count == 0) return 0;
    memset(packed.levels, 0, sizeof(packed.levels));
    memset(packed.hand, 0, sizeof(packed.hand));
    for (int k = 0, n = 0; k < XG_PARTY_MEMBERS; k++) {
        if (loadout->party.members[k] == XG_PARTY_NONE) continue;
        packed.levels[n] = loadout->levels[k];
        packed.hand[n++] = loadout->hand[k];
    }
    *loadout = packed;
    return count;
}

int xgHeroLevelOf(const XgHeroLoadout* loadout, int k) {
    return loadout->levels[k] ? loadout->levels[k] : loadout->party.level;
}

int xgHeroAverageLevel(const XgPartyRecord* party) {
    XgPartyMember m;
    int count = 0, sum = 0;
    while (xgPartyMemberInfo(party, count, &m)) {
        sum += m.level;
        count++;
    }
    return count ? (2 * sum + count) / (2 * count) : 0;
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
 * unlockGearAttacksByLevel), every attack practised as often as asked. The last
 * six deathblows and the seventh AP come when the story is that far too. Whom
 * each rule leaves out is learnSkillsAfterBattle's. */
static void learnAt(const XgHeroTables* t, int form, int level, GameStateSize20* a) {
    u16* moves = a->m0_unlockedAbilitiesBitField;
    sLevelUpCharData row;
    levelRow(t, form, &row);

    if (form != CHU_CHU && form != MARIA) { /* learnDeathblow: in order, none past one still to come */
        for (int i = 0; i < 13; i++) {
            if (moves[0] & 0x8000 >> i) continue;
            if (row.m100_deathblowLevels[i] > level || (i >= 7 && level < LATE_MOVES)) break;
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
    while (*energy >= 3 && *energy <= 6 &&
           level >= (*energy < 6 ? row.mCC_energyLevels[*energy - 3] : LATE_MOVES)) ++*energy;
}

/* ---- the record ---- */

/* The new game's name of an id. Its codes end at the first 0x000F, a save's at a 0. */
int xgHeroNewName(const XgHeroTables* t, int id, const uint8_t* codes, uint8_t out[XG_PARTY_NAME]) {
    if (id < 0 || id >= HEROES + XG_HERO_GEARS) return 0; /* the Gears' names follow the pilots' */
    uint8_t name[XG_PARTY_NAME] = {0};
    const uint8_t* src = t->game + offsetof(GameState, m0_names) + id * XG_PARTY_NAME;
    for (int i = 0; i < XG_PARTY_NAME && (src[i] | src[i + 1] << 8) != 0x000F; i += 2) memcpy(name + i, src + i, 2);
    return xgPartyDecodeName(name, codes, out);
}

int xgHeroShopLevel(int level, XgHeroShops shops) {
    if (shops == XG_HERO_BEST) return XG_HERO_EVERYTHING;
    return atMost(level + (shops == XG_HERO_STRONGER ? STRONGER : 0), LEVEL_MAX);
}

/* The average level of the party at that point of the story in the saves of
 * played games, rounded; between these points it rises evenly. */
static const struct {
    uint16_t progress;
    uint8_t level;
} storyLevels[] = {
    {8, 1},    {16, 2},   {24, 7},   {52, 17},  {64, 23},  {87, 28},  {120, 33}, {152, 38},
    {165, 44}, {171, 49}, {187, 56}, {209, 62}, {249, 65}, {288, 68}, {325, 71}, {350, 75},
};

int xgHeroStoryLevel(int progress) {
    enum { COUNT = sizeof(storyLevels) / sizeof(storyLevels[0]) };
    int k = 0;
    while (k < COUNT && progress >= storyLevels[k].progress) k++;
    if (k == 0) return storyLevels[0].level;
    if (k == COUNT) return storyLevels[COUNT - 1].level;
    int from = storyLevels[k - 1].progress, level = storyLevels[k - 1].level;
    return level + (storyLevels[k].level - level) * (progress - from) / (storyLevels[k].progress - from);
}

int xgHeroStart(const XgHeroTables* t, int id, GameStateCharacter* c) {
    if (!t->ready || id < 0 || id >= HEROES) return 0;
    newGameCharacter(t, heroes[id].record, c);
    c->m56_battleCommandLoadout = id;
    c->mA0_gearNum = heroes[id].gear;
    if (t->haveEquipment && id == CITAN_SWORD) {
        /* The sword alone comes from the second form's placeholder. */
        c->m6A_weaponModifier[0] = t->game[offsetof(GameState, m26C_party[CITAN_SWORD].m6A_weaponModifier)];
    }
    return 1;
}

int xgHeroDress(const XgHeroTables* t, int id, int level, GameStateCharacter* c) {
    if (level < 1 || level > XG_HERO_EVERYTHING || !xgHeroStart(t, id, c)) return 0;
    if (!t->haveEquipment) return 1;
    sLevelUpCharData row;
    levelRow(t, id, &row);
    return xgHeroEquip(c, t, level, row.mBC_statGoals[ETHER - ATTACK][0] > row.mBC_statGoals[0][0]);
}

static int heroCharacter(const XgHeroTables* t, int id, int level, int shopLevel, GameStateCharacter* c) {
    if (!xgHeroDress(t, id, shopLevel, c)) return 0;
    int v[NUMBERS];
    numbersAt(t, id, level, v);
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
    return 1;
}

static void heroAbilities(const XgHeroTables* t, int id, int level, GameStateSize20* a) {
    memcpy(a, t->game + offsetof(GameState, m16C0_abilities) + heroes[id].record * sizeof(*a), sizeof(*a));
    for (int l = 1; l <= level; l++) learnAt(t, formAt(id, l), l, a);
}

int xgHeroMake(XgPartyRecord* out, const XgHeroTables* t, const XgHeroAsk* ask, const uint8_t* codes, XgPartyWhy* why) {
    XgHeroLoadout loadout = {.party = *ask, .items = XG_HERO_ITEMS_FEW};
    return xgHeroMakeLoadout(out, t, &loadout, codes, why);
}

int xgHeroMakeLoadout(XgPartyRecord* out, const XgHeroTables* t, const XgHeroLoadout* loadout, const uint8_t* codes,
                      XgPartyWhy* why) {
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
    XgHeroLoadout ask = *loadout;
    int highest = 1, rule;
    if (ask.party.level < 1 || ask.party.level > LEVEL_MAX) {
        return refuse(why, XG_PARTY_BAD_LEVEL, -1, "level %d, not 1-99", ask.party.level);
    }
    const int* members = ask.party.members;
    int count = xgHeroPack(&ask, &rule);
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
        int id = members[k], level = xgHeroLevelOf(&ask, k);
        out->m4_members[k] = (uint8_t)id;
        if (id == XG_PARTY_NONE) continue;
        if (level < 1 || level > LEVEL_MAX) {
            return refuse(why, XG_PARTY_BAD_LEVEL, k, "member %d (id %d): level %d, not 1-99", k + 1, id, level);
        }
        if (level > highest) highest = level;
        int shopLevel = xgHeroShopLevel(level, ask.shops);
        GameStateCharacter c;
        GameStateSize20 a;
        if (!heroCharacter(t, id, level, shopLevel, &c)) {
            return refuse(why, XG_PARTY_BAD_SAVE, k, "member %d (id %d): invalid starting equipment", k + 1, id);
        }
        int result = xgHeroApplyHand(t, &c, shopLevel, &ask.hand[k], out->m3B8_gearEquip[k]);
        if (result == XG_PARTY_BAD_SAVE) return refuse(why, result, k, "member %d (id %d): invalid Gear parts", k + 1, id);
        if (result != XG_PARTY_OK) return refuse(why, result, k, "member %d (id %d): cannot use that equipment", k + 1, id);
        heroAbilities(t, id, level, &a);
        memcpy(out->m10_characters[k], &c, sizeof(c));
        memcpy(out->m1FC_abilities[k], &a, sizeof(a));
        if (!xgHeroNewName(t, id, codes, out->m25C_names[k])) {
            return refuse(why, XG_PARTY_BAD_NAME, k, "member %d (id %d): a name the code table cannot decode", k + 1, id);
        }
    }
    memcpy(out->m358_ammoTable, t->game + offsetof(GameState, m22B8_ammoCounts), XG_PARTY_AMMO_TABLE);
    if (t->haveEquipment) xgHeroSupply(out, t, xgHeroShopLevel(highest, ask.shops), ask.items);
    return xgPartyCheck(out, codes, why);
}

/* ---- a menu's choice as text ---- */

static const char* const itemWords[] = {
    [XG_HERO_ITEMS_NONE] = "none", [XG_HERO_ITEMS_FEW] = "few", [XG_HERO_ITEMS_PLENTY] = "plenty"};
/* Written where they are not the first choice. */
static const char* const shopWords[] = {
    [XG_HERO_STORY] = "story", [XG_HERO_STRONGER] = "strong", [XG_HERO_BEST] = "best"};
static const char* const levelWords[] = {
    [XG_HERO_LEVEL_SET] = "set", [XG_HERO_LEVEL_OTHER_SIDE] = "other", [XG_HERO_LEVEL_BOSS] = "boss"};
#define NOBODY_WORD "-" /* an empty place: what follows the third one stays where it is */
/* The ids after "hand". Lines from before Billy's other rounds could be chosen end with the first fourteen. */
enum { EARLIER_PLACES = 14 };
static const uint8_t textPlaces[XG_HERO_PLACES] = {
    XG_HERO_WEAPON, XG_HERO_ROUNDS, XG_HERO_SHOTGUN_ROUNDS, XG_HERO_CLOTHES, XG_HERO_HAT, XG_HERO_RING,
    XG_HERO_GEAR, XG_HERO_FRAME, XG_HERO_ENGINE, XG_HERO_ARMOR, XG_HERO_GEAR_WEAPON,
    XG_HERO_PART_1, XG_HERO_PART_2, XG_HERO_PART_3,
    XG_HERO_ETHER_ROUNDS_1, XG_HERO_ETHER_ROUNDS_2, XG_HERO_GEAR_ROUNDS, XG_HERO_GEAR_SHOTGUN_ROUNDS,
};
#define WORD 8

/* The next word of a line: "" at its end, "?" for one longer than any of ours. */
static const char* nextWord(const char* p, char word[WORD]) {
    p += strspn(p, " \t");
    size_t n = strcspn(p, " \t");
    if (n < WORD) {
        memcpy(word, p, n);
        word[n] = '\0';
    } else {
        memcpy(word, "?", 2);
    }
    return p + n;
}

/* A word that is a number from lo to hi, else -1. */
static int numberWord(const char* word, int lo, int hi) {
    if (word[0] == '\0' || word[strspn(word, "0123456789")] != '\0') return -1;
    int v = atoi(word);
    return v >= lo && v <= hi ? v : -1;
}

/* Which of three words it is, else -1. */
static int choiceWord(const char* word, const char* const words[3]) {
    for (int i = 0; i < 3; i++) {
        if (strcmp(word, words[i]) == 0) return i;
    }
    return -1;
}

/* The rest of the line after "hand": a number or "-" for every place of every member, and no more. */
static int readHand(const char* p, XgHeroLoadout* out, int count) {
    char word[WORD];
    int words = 0;
    for (const char* q = nextWord(p, word); word[0] != '\0'; q = nextWord(q, word)) words++;
    int places = words == count * EARLIER_PLACES ? EARLIER_PLACES : XG_HERO_PLACES;
    if (words != count * places) return 0;
    for (int k = 0; k < count; k++) {
        for (int i = 0; i < places; i++) {
            p = nextWord(p, word);
            if (strcmp(word, "-") == 0) continue;
            int id = numberWord(word, 0, xgHeroThingCount(textPlaces[i]) - 1);
            if (id < 0) return 0;
            out->hand[k].place[textPlaces[i]] = XG_HERO_THING(id);
        }
    }
    return 1;
}

/* "heroes 50 few 0 1:62 2 strong": the words after the third member in any order, "hand" and its ids last. */
static int readChoice(const char* p, XgHeroLoadout* out, int* chosen) {
    char word[WORD];
    p = nextWord(p, word);
    *chosen = strcmp(word, "heroes") == 0;
    if (!*chosen && strcmp(word, "save") != 0) return 0;
    p = nextWord(p, word);
    out->party.level = numberWord(word, 1, LEVEL_MAX);
    if (out->party.level < 0) return 0;
    p = nextWord(p, word);
    int items = choiceWord(word, itemWords);
    if (items < 0) return 0;
    out->items = (XgHeroItems)items;
    for (int k = 0; k < XG_PARTY_MEMBERS; k++) {
        p = nextWord(p, word);
        out->party.members[k] = XG_PARTY_NONE;
        if (word[0] == '\0' || strcmp(word, NOBODY_WORD) == 0) continue;
        char* own = strchr(word, ':');
        if (own != NULL) {
            *own = '\0';
            out->levels[k] = numberWord(own + 1, 1, LEVEL_MAX);
            if (out->levels[k] < 0) return 0;
        }
        out->party.members[k] = numberWord(word, 0, HEROES - 1);
    }
    int count = xgHeroPack(out, NULL);
    if (count == 0) return 0; /* (it refuses a -1 too) */
    for (p = nextWord(p, word); word[0] != '\0'; p = nextWord(p, word)) {
        if (strcmp(word, "hand") == 0) return readHand(p, out, count);
        int shops = choiceWord(word, shopWords), from = choiceWord(word, levelWords);
        if (shops >= 0) out->shops = (XgHeroShops)shops;
        if (from >= 0) out->levelFrom = (XgHeroLevelFrom)from;
    }
    return 1;
}

int xgHeroTextRead(const char* text, XgHeroLoadout* out, int* chosen) {
    memset(out, 0, sizeof(*out)); /* the first choice of everything the line does not name */
    if (text != NULL && readChoice(text, out, chosen)) return 1;
    *out = (XgHeroLoadout){.party = {{FEI, ELLY, CITAN}, 50}, .items = XG_HERO_ITEMS_FEW};
    *chosen = 0;
    return 0;
}

void xgHeroTextWrite(char out[XG_HERO_TEXT], const XgHeroLoadout* loadout, int chosen) {
    _Static_assert(56 + XG_PARTY_MEMBERS * XG_HERO_PLACES * 4 <= XG_HERO_TEXT, "room for three-digit ids");
    int byHand = 0;
    int n = snprintf(out, XG_HERO_TEXT, "%s %d %s", chosen ? "heroes" : "save", loadout->party.level,
                     itemWords[loadout->items]);
    for (int k = 0; k < XG_PARTY_MEMBERS; k++) {
        int id = loadout->party.members[k];
        if (id == XG_PARTY_NONE) {
            n += snprintf(out + n, (size_t)(XG_HERO_TEXT - n), " " NOBODY_WORD);
            continue;
        }
        n += snprintf(out + n, (size_t)(XG_HERO_TEXT - n), " %d", id);
        if (loadout->levels[k]) n += snprintf(out + n, (size_t)(XG_HERO_TEXT - n), ":%d", loadout->levels[k]);
        for (int p = 0; p < XG_HERO_PLACES; p++) byHand |= loadout->hand[k].place[p];
    }
    if (loadout->shops) n += snprintf(out + n, (size_t)(XG_HERO_TEXT - n), " %s", shopWords[loadout->shops]);
    if (loadout->levelFrom) n += snprintf(out + n, (size_t)(XG_HERO_TEXT - n), " %s", levelWords[loadout->levelFrom]);
    if (!byHand) return;
    n += snprintf(out + n, (size_t)(XG_HERO_TEXT - n), " hand");
    for (int k = 0; k < XG_PARTY_MEMBERS; k++) {
        if (loadout->party.members[k] == XG_PARTY_NONE) continue;
        for (int i = 0; i < XG_HERO_PLACES; i++) {
            int id = loadout->hand[k].place[textPlaces[i]] - 1;
            if (id < 0 || id >= xgHeroThingCount(textPlaces[i])) n += snprintf(out + n, (size_t)(XG_HERO_TEXT - n), " -");
            else n += snprintf(out + n, (size_t)(XG_HERO_TEXT - n), " %d", id);
        }
    }
}
