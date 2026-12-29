/* A new game, Gear tables and shops invented for the ready-made heroes. */
#include <stdio.h>
#include <string.h>

#include "battle_result/battle_result.h"
#include "card/heroes.h"
#include "card/savecheck.h"
#include "menu/menu.h"

int cardBusy(int slot) { (void)slot; return 0; }
int cardSaveGameTables(CardSaveTables* out) {
    memset(out, 0, sizeof(*out));
    return 0;
}

static int checks, failures, member, level;
#define CHECK_CONTEXT fprintf(stderr, "hero %d, level %d: ", member, level)
#include "test/check.h"

enum { FEI, ELLY, CITAN, BART, BILLY, RICO, EMERALDA, CHU_CHU, MARIA, SWORD, ADULT, FORMS };
enum { ALL = 0xFFFF, TIERS = 12, LAST = 15 };
/* Shops and the levels at which the story reaches them, the last one's past its end. */
static const int starts[TIERS] = {14, 17, 18, 23, 32, 36, 46, 54, 60, 66, 73, 76};
static const int shopAt[TIERS] = {2, 1, 3, 5, 6, 8, 9, 10, 11, 16, 19, LAST};
static GameState initial;
static uint8_t codes[XG_PARTY_CODE_TABLE];
static XgHeroTables tables;
static MenuGearFrame frames[XG_HERO_FRAMES];
static MenuGearEngine engines[XG_HERO_ENGINES];
static MenuGearArmor armors[XG_HERO_ARMORS];
static MenuGearWeapon weapons[XG_HERO_GEAR_WEAPONS];
static MenuGearAccessory parts[XG_HERO_GEAR_PARTS];
static uint8_t shops[XG_HERO_GEAR_SHOPS][100];

static int expectedGear(void) {
    static const int first[FORMS] = {0, 2, 3, 4, 5, 6, 9, 7, 8, 3, 9};
    static const int later[FORMS] = {1, 2, 3, 12, 13, 14, 9, 7, 8, 11, 9};
    static const int when[FORMS] = {66, 0, 0, 60, 66, 66, 0, 0, 0, 66, 0};
    if (member == FEI && level >= 74) return 15;
    return level < when[member] ? first[member] : later[member];
}

static void makeGame(void) {
    codes[3] = 0x2A;
    sLevelUpData growth = {0};
    for (int i = 0; i < 99; i++) growth.mBB0_expTable[i] = 10;
    for (int id = 0; id < FORMS; id++) {
        initial.m0_names[id][0] = 1;
        initial.m0_names[id][2] = 15;
        initial.m26C_party[id].m4E_MaxHP = 80;
        initial.m16C0_abilities[id].m17_energyPerTurn = 3;
    }
    initial.m26C_party[BILLY].m6F_equipment[0] = 50;
    initial.m26C_party[BILLY].m6F_equipment[3] = 60;
    for (int i = 0; i < 16; i++) {
        GameStateGear* g = &initial.m978_gears[i];
        g->m0[0] = i;
        g->m0[1] = 100 + i;
        g->m2_frame = g->m3_engine = g->m8_armor = g->mC_weapon[0] = 1;
        if (i == 5 || i == 13 || i == 7) {
            for (int j = 0; j < 4; j++) {
                g->mC_weapon[j] = 40 + i + j;
                g->m4_slotItem[j] = 60 + i + j;
            }
        }
    }
    initial.m978_gears[7].m9_accessorySlots[1] = 1;
    initial.m978_gears[3].m2_frame = 2;
    memcpy(tables.game, &initial, sizeof(initial));
    memcpy(tables.levels, &growth, sizeof(growth));
    tables.ready = 1;
}

/* One of each kind. Higher armor scores come partly from Ether defence,
 * while a tank of 501 just clears half of 1001. */
static void setRow(int id, int mask, int price, int strength) {
    frames[id] = (MenuGearFrame){.m0_gearMask = mask, .mA_price = price, .m4_hp = strength * 100};
    engines[id] = (MenuGearEngine){.m0_gearMask = mask, .mA_price = price, .m6_fuel = 501, .mC_output = strength};
    armors[id] = (MenuGearArmor){.m0_gearMask = mask, .m4_price = price, .m8_defence = 1, .mA_etherDefence = strength};
    weapons[id] = (MenuGearWeapon){.m4_gearMask = mask, .m8_price = price, .mE_power = strength};
    parts[id] = (MenuGearAccessory){.m0_gearMask = mask, .m4_price = price, .mD_defence = strength};
}

static void sell(int shop, int id) {
    for (int column = 0; column < 100; column += 20) {
        int i = 0;
        while (shops[shop][column + i]) i++;
        shops[shop][column + i] = id;
    }
}

static void sellPart(int shop, int id) {
    int i = 99;
    while (shops[shop][i]) i--;
    shops[shop][i] = id;
}

static void makeStock(void) {
    setRow(1, ALL, 65535, 2); /* own, never sold */
    setRow(2, ALL, 0, 50);    /* only Gear 3 has this frame */
    for (int i = 0; i < TIERS; i++) {
        /* The price says nothing: the first parts are the dearest. */
        int price = 65000 - 5000 * i;
        setRow(10 + i, ALL, price, 3 + i);
        sell(shopAt[i], 10 + i);
        parts[30 + i] = (MenuGearAccessory){.m0_gearMask = ALL, .m4_price = price, .m15_type = 5, .m16_value = 300 + i};
        sellPart(shopAt[i], 30 + i);
    }
    sell(4, 14); /* shops that open last, before and after the one that sells it first */
    sell(13, 14);
    setRow(22, ALL, 1, 3 + TIERS - 1); /* tie */
    sell(LAST, 22);
    setRow(23, ALL, 2, 200); /* shop zero only */
    shops[0][0] = shops[0][20] = shops[0][40] = shops[0][60] = shops[0][80] = 23;
    setRow(24, ALL, 0, 200);
    setRow(25, 1 << 18, 2, 200);
    setRow(26, 1 << 19, 2, 200);
    setRow(27, ALL, 2, 1);
    frames[27].m4_hp = 0;
    engines[27].m6_fuel = 1001;
    setRow(28, ALL, 2, 1);
    engines[28].m6_fuel = 500;
    engines[28].mC_output = 254;
    armors[28].m8_defence = 3;
    armors[28].mA_etherDefence = 0;
    engines[25].m6_fuel = engines[26].m6_fuel = 50000; /* must not set the fuel floor */
    for (int id = 24; id <= 28; id++) sell(1, id);
    for (int column = 0; column < 100; column += 20) shops[17][column + 19] = 255; /* past each table */
    shops[19][79] = XG_HERO_GEAR_WEAPONS;
    for (int id = 40; id <= 79; id++) weapons[id].m4_gearMask = ALL;
    parts[50] = (MenuGearAccessory){.m0_gearMask = ALL, .m4_price = 750, .m15_type = 11, .m16_value = 90};
    parts[51] = (MenuGearAccessory){.m0_gearMask = ALL, .m4_price = 1250, .m15_type = 10, .m16_value = 2};
    parts[52] = (MenuGearAccessory){.m0_gearMask = ALL, .m4_price = 1750, .m15_type = 10, .m16_value = 3};
    parts[53] = parts[52];
    sellPart(shopAt[1], 50);
    sellPart(shopAt[2], 51);
    sellPart(shopAt[3], 52);
    sellPart(shopAt[3], 53);
    memcpy(tables.frames, frames, sizeof(frames));
    memcpy(tables.engines, engines, sizeof(engines));
    memcpy(tables.armors, armors, sizeof(armors));
    memcpy(tables.gearWeapons, weapons, sizeof(weapons));
    memcpy(tables.gearParts, parts, sizeof(parts));
    xgHeroGearStock(&tables, shops);
    EXPECT(tables.soldFrames[14] == starts[4] && tables.soldGearParts[14] == starts[4]);
}

static void testLists(void) {
    const int counts[] = {180, 150, 150, 100, 0, 0, 150, 150, 150};
    for (int p = XG_HERO_FRAME; p <= XG_HERO_PART_3; p++) {
        if (p == XG_HERO_GEAR_ROUNDS || p == XG_HERO_GEAR_SHOTGUN_ROUNDS) continue; /* no parts of a Gear */
        EXPECT(!xgHeroGearReal(&tables, 0, p, 0));
        EXPECT(!xgHeroGearReal(&tables, 0, p, 23));
        EXPECT(!xgHeroGearReal(&tables, 0, p, 24));
        EXPECT(xgHeroGearReal(&tables, 0, p, 21)); /* sold last, real at every level */
        EXPECT(xgHeroGearReal(&tables, 0, p, 26) && !xgHeroGearFits(&tables, 0, p, 26));
        EXPECT(xgHeroGearFits(&tables, 19, p, 26));
        EXPECT(!xgHeroGearFits(&tables, 20, p, 26));
        EXPECT(!xgHeroGearFits(&tables, -1, p, 26));
        EXPECT(!xgHeroGearFits(&tables, 0, p, -1));
        EXPECT(!xgHeroGearReal(&tables, 0, p, counts[p - XG_HERO_FRAME]));
        EXPECT(!xgHeroGearFits(&tables, 0, p, counts[p - XG_HERO_FRAME]));
    }
    EXPECT(!xgHeroGearReal(&tables, 0, XG_HERO_FRAME, 27));
    EXPECT(xgHeroEngineFuel(&tables, 27) == 1001 && xgHeroEngineFuel(&tables, 28) == 500);
    EXPECT(!xgHeroEngineFuel(&tables, 0) && !xgHeroEngineFuel(&tables, -1) && !xgHeroEngineFuel(&tables, XG_HERO_ENGINES));
    EXPECT(xgHeroGearReal(&tables, 3, XG_HERO_FRAME, 2));
    EXPECT(!xgHeroGearReal(&tables, 0, XG_HERO_FRAME, 2));
    EXPECT(xgHeroGearReal(&tables, 7, XG_HERO_PART_3, 1));
    EXPECT(!xgHeroGearReal(&tables, 0, XG_HERO_PART_1, 1));
}

static void testStartingParts(void) {
    XgHeroTables t = tables;
    XgPartyRecord r;
    member = FEI;
    level = 1;
    XgHeroAsk ask = {{member, XG_PARTY_NONE, XG_PARTY_NONE}, level};
    memset(t.soldFrames, 0, sizeof(t.soldFrames));
    EXPECT(xgHeroMake(&r, &t, &ask, codes, NULL) == XG_PARTY_OK);
    EXPECT(r.m3B8_gearEquip[0][offsetof(GameStateGear, m2_frame)] == 1);
    /* An unusable starting frame and no replacement must not make a Gear
     * the battle would have to discard. */
    t.game[offsetof(GameState, m978_gears[0].m2_frame)] = 27;
    EXPECT(xgHeroMake(&r, &t, &ask, codes, NULL) == XG_PARTY_BAD_SAVE);
    t.game[offsetof(GameState, m978_gears[0].m2_frame)] = 255;
    EXPECT(xgHeroMake(&r, &t, &ask, codes, NULL) == XG_PARTY_BAD_SAVE);
    member = ask.members[0] = BILLY;
    t.game[offsetof(GameState, m978_gears[5].m4_slotItem[3])] = XG_HERO_GEAR_WEAPONS;
    EXPECT(xgHeroMake(&r, &t, &ask, codes, NULL) == XG_PARTY_BAD_SAVE);
    /* The starting frame of a later Gear can belong to another Gear. */
    t = tables;
    level = ask.level = 68;
    t.game[offsetof(GameState, m978_gears[13].m2_frame)] = 26;
    EXPECT(xgHeroGearReal(&t, 13, XG_HERO_FRAME, 26) && !xgHeroGearFits(&t, 13, XG_HERO_FRAME, 26));
    EXPECT(xgHeroMake(&r, &t, &ask, codes, NULL) == XG_PARTY_OK);
    EXPECT(r.m3B8_gearEquip[0][offsetof(GameStateGear, m2_frame)] == 19);
}

static void testEveryLevel(void) {
    for (member = 0; member < FORMS; member++) {
        int last = -1, hp = 0, output = 0, armor = 0, power = 0, tier = -1; /* before the first shop */
        for (level = 1; level <= 99; level++) {
            if (tier + 1 < TIERS && level == starts[tier + 1]) tier++;
            int gear = expectedGear();
            XgHeroAsk ask = {{member, XG_PARTY_NONE, XG_PARTY_NONE}, level};
            XgPartyRecord r;
            XgPartyWhy why;
            int reason = xgHeroMake(&r, &tables, &ask, codes, &why);
            EXPECTF(reason == XG_PARTY_OK, "%s", why.text);
            if (reason != XG_PARTY_OK) continue;
            EXPECT(xgPartyCheck(&r, codes, NULL) == XG_PARTY_OK);
            EXPECT(r.m10_characters[0][offsetof(GameStateCharacter, mA0_gearNum)] == gear);
            const GameStateGear* own = &initial.m978_gears[gear];
            GameStateGear want = *own;
            if (gear != 7 && tier >= 0) {
                if (gear != 3) want.m2_frame = 10 + tier;
                want.m3_engine = want.m8_armor = 10 + tier;
                if (member != BILLY) want.mC_weapon[0] = 10 + tier;
                want.m9_accessorySlots[0] = 10 + tier;
                want.m9_accessorySlots[1] = 30 + tier;
                want.m9_accessorySlots[2] = tier < 2 ? 10 + tier : tier == 2 ? 51 : 52; /* never the charger, 50 */
            }
            /* Includes all guns and rounds and all sixteen bytes of Gear 7. */
            EXPECT(!memcmp(r.m3B8_gearEquip[0], &want, XG_PARTY_GEAR_EQUIP));
            GameStateGear g;
            memcpy(&g, r.m3B8_gearEquip[0], XG_PARTY_GEAR_EQUIP);
            int f = g.m2_frame, e = g.m3_engine, a = g.m8_armor, w = g.mC_weapon[0];
            int valid = f < XG_HERO_FRAMES && e < XG_HERO_ENGINES && a < XG_HERO_ARMORS && w < XG_HERO_GEAR_WEAPONS;
            EXPECTF(valid, "frame %d, engine %d, armor %d, weapon %d", f, e, a, w);
            if (!valid) continue;
            unsigned mask = 1u << gear;
            EXPECT((frames[f].m0_gearMask & mask) && frames[f].m4_hp > 0);
            EXPECT((engines[e].m0_gearMask & mask) && (armors[a].m0_gearMask & mask) && (weapons[w].m4_gearMask & mask));
            EXPECT(f == own->m2_frame || (tables.soldFrames[f] && frames[f].mA_price && tables.soldFrames[f] <= level));
            EXPECT(e == own->m3_engine || (tables.soldEngines[e] && engines[e].mA_price && tables.soldEngines[e] <= level));
            EXPECT(a == own->m8_armor || (tables.soldArmors[a] && armors[a].m4_price && tables.soldArmors[a] <= level));
            EXPECT(w == own->mC_weapon[0] ||
                   (tables.soldGearWeapons[w] && weapons[w].m8_price && tables.soldGearWeapons[w] <= level));
            for (int i = 0; i < 3; i++) {
                int p = g.m9_accessorySlots[i];
                if (!p) continue;
                EXPECT(p < XG_HERO_GEAR_PARTS && (parts[p].m0_gearMask & mask));
                EXPECT(p == own->m9_accessorySlots[i] ||
                       (p < XG_HERO_GEAR_PARTS && tables.soldGearParts[p] && parts[p].m4_price &&
                        tables.soldGearParts[p] <= level));
            }
            int defence = armors[a].m8_defence + armors[a].mA_etherDefence;
            if (gear == last) {
                EXPECT(frames[f].m4_hp >= hp && engines[e].mC_output >= output);
                EXPECT(defence >= armor && weapons[w].mE_power >= power);
            }
            last = gear;
            hp = frames[f].m4_hp;
            output = engines[e].mC_output;
            armor = defence;
            power = weapons[w].mE_power;
        }
    }
}

/* Armor counts before Ether armor; everything there is includes weapons and accessories that no shop sells. */
static void testScores(void) {
    XgHeroTables t = tables;
    uint8_t got[XG_PARTY_GEAR_EQUIP];
    member = FEI;
    level = 60;
    MenuGearArmor ether = {.m0_gearMask = ALL, .m4_price = 9, .m8_defence = 40, .mA_etherDefence = 15};
    MenuGearArmor plain = {.m0_gearMask = ALL, .m4_price = 9, .m8_defence = 50};
    memcpy(t.armors[30], &ether, sizeof(ether));
    memcpy(t.armors[31], &plain, sizeof(plain));
    t.soldArmors[30] = 60;
    t.soldArmors[31] = 54;
    EXPECT(xgHeroGear(&t, FEI, 0, level, got) == 0 && got[offsetof(GameStateGear, m8_armor)] == 31);

    setRow(29, ALL, 5, 250); /* never sold */
    memcpy(t.frames[29], &frames[29], sizeof(frames[29]));
    memcpy(t.engines[29], &engines[29], sizeof(engines[29]));
    memcpy(t.armors[29], &armors[29], sizeof(armors[29]));
    memcpy(t.gearWeapons[29], &weapons[29], sizeof(weapons[29]));
    memcpy(t.gearParts[29], &parts[29], sizeof(parts[29]));
    MenuGearAccessory boost = {.m0_gearMask = ALL, .m4_price = 9, .m15_type = 10, .m16_value = 9}, free = boost;
    free.m4_price = 0;
    free.m16_value = 10;
    memcpy(t.gearParts[54], &boost, sizeof(boost));
    memcpy(t.gearParts[55], &free, sizeof(free));
    level = 99;
    EXPECT(xgHeroGear(&t, FEI, 0, 99, got) == 15);
    GameStateGear g;
    memcpy(&g, got, sizeof(got));
    int frame = g.m2_frame, engine = g.m3_engine, armor = g.m8_armor;
    EXPECT(frame == 21 && engine == 21 && armor == 31 && g.mC_weapon[0] == 21);
    EXPECT(g.m9_accessorySlots[0] == 21 && g.m9_accessorySlots[1] == 41 && g.m9_accessorySlots[2] == 52);
    EXPECT(xgHeroGear(&t, FEI, 0, XG_HERO_EVERYTHING, got) == 15);
    memcpy(&g, got, sizeof(got));
    EXPECT(g.m2_frame == frame && g.m3_engine == engine && g.m8_armor == armor && g.mC_weapon[0] == 29);
    EXPECT(g.m9_accessorySlots[0] == 29 && g.m9_accessorySlots[1] == 54 && g.m9_accessorySlots[2] == 54);
}

int main(void) {
    makeGame();
    makeStock();
    testLists();
    testStartingParts();
    testEveryLevel();
    testScores();
    printf("heroes_geartest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
