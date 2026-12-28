/* Ready-made heroes on invented tables. The image stands in for the disc
 * down to the compressed members. Off Windows the game's menu calculates
 * the effects of the same equipment in a separate character record. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "battle_result/battle_result.h"
#include "card/heroes.h"
#include "card/savecheck.h"
#include "card/saves.h"
#include "menu/menu.h"
#include "system/gametext.h"
#include "system/gameplay.h"
#include "test/env.h"

int cardBusy(int slot) { (void)slot; return 0; }
int cardSaveGameTables(CardSaveTables* out) {
    memset(out, 0, sizeof(*out));
    return 0;
}

static int checks, failures;
static int member, level;
#define CHECK_CONTEXT fprintf(stderr, "hero %d, level %d: ", member, level)
#include "test/check.h"

enum { FEI, ELLY, CITAN, BART, BILLY, RICO, EMERALDA, CHU_CHU, MARIA, SWORD, ADULT, FORMS };
enum { ALL = (1 << FORMS) - 1, GUN = 1 << BILLY, TIERS = 10 };
static const int starts[TIERS] = {1, 8, 18, 28, 36, 43, 50, 58, 66, 75};
static const int prices[TIERS] = {80, 150, 600, 1500, 2200, 3000, 4500, 7000, 15000, 35000};
static GameState initial;
static sLevelUpData growth;
static uint8_t codes[XG_PARTY_CODE_TABLE];
static XgHeroTables tables;

/* Each member expands to one extra record. The extra shop offers things
 * that none of the 40 shops sells. */
static MenuUsableItem items[151];
static MenuWeaponStats weapons[101];
static MenuAccessoryStats accessories[201];
static uint8_t shops[41][92];
static int shortMember;

int gtCurrentDisc(void) { return 1; }
GtImage* gtRetailImage(int disc) { return disc == 1 ? (GtImage*)&initial : NULL; }
const char* gtImageRegion(const GtImage* im) { (void)im; return cardGameRegion() == 'J' ? "JP" : "US"; }

/* A stream of literals, optionally as the sole member of a bundle. */
static uint8_t* packed(const void* src, int bytes, int bundle, int* size) {
    int at = bundle ? 8 : 0;
    uint8_t* p = calloc(1, at + 4 + bytes + (bytes + 7) / 8 + GT_MEMBER_SLACK);
    if (!p) abort();
    if (bundle) p[0] = 1, p[4] = 8;
    for (int i = 0; i < 4; i++) p[at++] = (uint8_t)(bytes >> (8 * i));
    for (int i = 0; i < bytes; i++) {
        if (i % 8 == 0) at++;
        p[at++] = ((const uint8_t*)src)[i];
    }
    *size = bundle ? at : at - 3; /* last three bytes in the slack */
    return p;
}

uint8_t* gtImageFile(GtImage* im, int dir, int file, int* size) {
    (void)im;
    if (dir == 0x12 && file == 2) return packed(&growth, sizeof(growth), 1, size);
    if (dir != 0x10 || file != 3) return NULL;
    *size = sizeof(initial);
    uint8_t* data = malloc(sizeof(initial));
    if (!data) abort();
    return memcpy(data, &initial, sizeof(initial));
}

uint8_t* gtImageMember(GtImage* im, int dir, int file, int which, int* size) {
    (void)im;
    if (dir != 0x10) return NULL;
    int cut = which == shortMember;
    if (file == 1 && which == 7) return packed(shops, sizeof(shops) - cut * 93, 0, size);
    if (file != 2) return NULL;
    if (which == 1) return packed(items, sizeof(items) - cut * 17, 0, size);
    if (which == 2) return packed(weapons, sizeof(weapons) - cut * 17, 0, size);
    if (which == 3) return packed(accessories, sizeof(accessories) - cut * 17, 0, size);
    return NULL;
}

enum { WEAPON = 0, ACCESSORY = 30, ITEM = 60 };
static void sell(int column, int id) {
    for (int shop = 39; shop >= 0; shop--) {
        for (int i = 29; i >= 0; i--) {
            if (shops[shop][column + i]) continue;
            shops[shop][column + i] = id;
            return;
        }
    }
    abort();
}

static void addWeapon(int id, int mask, int price, int power, int type, int sold) {
    weapons[id] = (MenuWeaponStats){.m0_equipMask = mask, .m4_price = price, .m6_slotType = {type}, .mC_power = power};
    if (sold) sell(WEAPON, id);
}

static void addAccessory(int id, int mask, int price, int group, int defence, int flags, int sold) {
    accessories[id] = (MenuAccessoryStats){.m0_equipMask = mask, .m2_price = price, .m8_defence = defence,
                                          .mC_flags = flags, .mE_exclusiveGroup = group};
    if (sold) sell(ACCESSORY, id);
}

static void addItem(int id, int price) {
    items[id].m2_price = price;
    sell(ITEM, id);
}

static int ether(int id) {
    /* Bart too in this table, to catch a hard-coded list. */
    return id == ELLY || id == BILLY || id == MARIA || id == BART;
}

static void makeGame(void) {
    codes[3] = 0x2A;
    for (int i = 0; i < 99; i++) growth.mBB0_expTable[i] = 20 + i;
    for (int id = 0; id < FORMS; id++) {
        initial.m0_names[id][0] = 1;
        initial.m0_names[id][2] = 15;
        initial.m16C0_abilities[id].m17_energyPerTurn = 3;
        sLevelUpCharData* row = &growth.m0_chars[id];
        row->mB8_maxHpGoal99 = 500;
        row->mBC_statGoals[0][0] = 50;
        row->mBC_statGoals[4][0] = ether(id) ? 51 : id == RICO ? 50 : 49;
        GameStateCharacter* c = &initial.m26C_party[id];
        c->m4E_MaxHP = 40;
        c->m52_MaxMP = 8;
        c->m5A_agility = 7 + id;
        c->m74_accessorySlots[0] = 3; /* ring first */
        c->m74_accessorySlots[1] = 1;
        c->m74_accessorySlots[2] = id == ELLY ? 4 : 2;
    }
    initial.m26C_party[ELLY].m6A_weaponModifier[0] = 1;
    initial.m26C_party[BART].m6A_weaponModifier[0] = 2;
    memset(&initial.m26C_party[SWORD], 0xEF, sizeof(GameStateCharacter));
    memset(&initial.m26C_party[ADULT], 0xEF, sizeof(GameStateCharacter));
    initial.m26C_party[SWORD].m6A_weaponModifier[0] = 3;
    GameStateCharacter* b = &initial.m26C_party[BILLY];
    memcpy(b->m6A_weaponModifier, (uint8_t[]){30, 37, 38, 39}, 4);
    memcpy(b->m6F_equipment, (uint8_t[]){50, 67, 68, 63}, 4);
    memset(initial.m22B8_ammoCounts, 17, sizeof(initial.m22B8_ammoCounts));
}

static void makeStock(void) {
    int armed = (1 << ELLY) | (1 << BART) | (1 << SWORD);
    addWeapon(1, 1 << ELLY, 0, 2, 0, 0);
    addWeapon(2, 1 << BART, 0, 3, 0, 0);
    addWeapon(3, 1 << SWORD, 50000, 4, 0, 0);
    addAccessory(1, ALL, 40000, 1, 8, 0, 0);
    addAccessory(2, ALL, 0, 2, 6, 0, 0);
    addAccessory(3, ALL, 0, 0, 0, 0x4005, 0);
    addAccessory(4, ALL, 50000, 0, 0, 0x101F, 0);
    for (int i = 0; i < TIERS; i++) {
        int mask = (1 << ELLY) | (i >= 1 ? 1 << SWORD : 0) | (i >= 2 ? 1 << BART : 0);
        addWeapon(10 + i, mask, prices[i], 5 + 2 * i, 0, 1);
        addAccessory(10 + i, ALL, prices[i], 1, 4 + 4 * i, 0, 1);
        addAccessory(20 + i, i ? ALL : ALL ^ (1 << ELLY), prices[i], 2, 3 + i, 0, 1);
        addAccessory(30 + i, ALL, prices[i], 0, 0, 0x8002 + i, 1);
        addAccessory(40 + i, ALL, prices[i], 0, 0, 0x1002 + i, 1);
    }
    /* Ties, a cheap weapon with the wrong mask, and equipment only the
     * second forms may use. */
    addWeapon(20, armed, 35000, 23, 0, 1);
    addWeapon(21, 1 << CITAN, 1, 230, 0, 1);
    addAccessory(60, 1 << SWORD, 1, 1, 13, 0, 1);
    addAccessory(61, 1 << ADULT, 1, 2, 9, 0, 1);
    addAccessory(62, ALL, 35000, 1, 40, 0, 1);
    addAccessory(63, ALL, 35000, 0, 0, 0x900B, 1);
    addAccessory(64, ALL, 1, 0, 0, 0x40FF, 1);
    addAccessory(65, ALL, 1, 3, 200, 0x90FF, 1);

    /* Unsold, free, too dear (unsigned), or past the table. */
    addWeapon(22, armed, 1, 240, 0, 0);
    addWeapon(23, armed, 0, 240, 0, 1);
    addWeapon(24, armed, 35001, 240, 0, 1);
    addWeapon(98, armed, 1, 240, 0, 1); /* beyond the weapons, even with a mask */
    addWeapon(100, ALL, 1, 240, 1, 1);
    addAccessory(66, ALL, 1, 1, 240, 0, 0);
    addAccessory(67, ALL, 0, 2, 240, 0, 1);
    addAccessory(68, ALL, 35001, 0, 0, 0x90FE, 1);
    addAccessory(200, ALL, 1, 1, 240, 0, 1);
    shops[40][WEAPON] = 22;
    shops[40][ACCESSORY] = 66;
    shops[39][90] = 22;
    shops[39][91] = 66;

    addWeapon(30, GUN, 300, 0, 1, 0);
    addWeapon(31, GUN, 1500, 0, 2, 0);
    addWeapon(32, GUN, 4500, 0, 3, 0);
    addWeapon(33, GUN, 35000, 0, 4, 0); /* no shop sells rounds */
    addWeapon(34, GUN, 1500, 0, 3, 0);
    addWeapon(35, GUN, 0, 0, 3, 0);
    addWeapon(36, 1 << FEI, 35000, 0, 3, 0);
    addWeapon(37, GUN, 0, 0, 5, 0);
    addWeapon(38, GUN, 0, 0, 5, 0);
    addWeapon(39, GUN, 0, 0, 6, 0);
    for (int i = 0; i < 17; i++) {
        int type = i < 4 ? 1 : i < 8 ? 2 : i < 13 ? 3 : 6;
        addWeapon(50 + i, GUN, 20, 4 + i, type, 1);
    }
    weapons[51].mC_power = 6;
    weapons[52].mC_power = 5; /* id order differs from power order */
    addWeapon(67, GUN, 0, 4, 5, 0);
    addWeapon(68, GUN, 0, 8, 5, 0);
    addWeapon(69, GUN, 1, 254, 4, 0);
    addWeapon(70, GUN, 0, 254, 3, 1);
    addWeapon(71, 1 << FEI, 1, 254, 3, 1);
    addWeapon(72, GUN, 35001, 254, 3, 1);

    addItem(1, 80); addItem(2, 600); addItem(3, 150); addItem(4, 4500);
    addItem(5, 80); /* never an eligible kind, even if offered */
    addItem(6, 150); addItem(7, 600); addItem(8, 600); addItem(9, 35000);
    addItem(10, 1500); addItem(14, 2200);
    for (int i = 28; i <= 31; i++) addItem(i, i == 28 ? 80 : 1200);
    addItem(150, 1);
}

static int readTables(void) {
    makeGame();
    makeStock();
    const int members[] = {1, 2, 3, 7};
    for (int i = 0; i < 4; i++) {
        shortMember = members[i];
        CHECK(!xgHeroGameTables()->ready);
    }
    shortMember = 0;
    tables = *xgHeroGameTables();
    CHECK(tables.ready && tables.haveEquipment);
    CHECK(!memcmp(tables.items, items, sizeof(tables.items)));
    CHECK(!memcmp(tables.weapons, weapons, sizeof(tables.weapons)));
    CHECK(!memcmp(tables.accessories, accessories, sizeof(tables.accessories)));
    CHECK(!tables.soldWeapons[22] && !tables.soldAccessories[66]);
    CHECK(!tables.soldItems[0] && !tables.soldWeapons[0] && !tables.soldAccessories[0]);
    return 0;
}

static void checkBilly(const GameStateCharacter* c, int limit) {
    int gun = level < 28 ? 30 : level < 50 ? 31 : 32;
    int hand = level < 20 ? 50 : level < 28 ? 52 : level < 35 ? 55 : level < 50 ? 56 : 62;
    int shot = level < 20 ? 63 : level < 35 ? 64 : level < 50 ? 65 : 66;
    EXPECT(c->m6A_weaponModifier[0] == gun);
    EXPECT(c->m6F_equipment[0] == hand && c->m6F_equipment[3] == shot);
    EXPECT(!memcmp(c->m6A_weaponModifier + 1, initial.m26C_party[BILLY].m6A_weaponModifier + 1, 3));
    EXPECT(c->m6F_equipment[1] == 67 && c->m6F_equipment[2] == 68);
    for (int i = 0; i < 4; i++) {
        int w = c->m6A_weaponModifier[i], r = c->m6F_equipment[i];
        EXPECT(w > 0 && w < 50 && r >= 50 && r < 100);
        if (w >= 50 || r >= 100) continue;
        EXPECT((weapons[w].m0_equipMask & GUN) && (weapons[r].m0_equipMask & GUN));
        EXPECT(w == initial.m26C_party[BILLY].m6A_weaponModifier[i] ||
               (weapons[w].m4_price && weapons[w].m4_price <= limit));
        EXPECT(r == initial.m26C_party[BILLY].m6F_equipment[i] ||
               (tables.soldWeapons[r] && weapons[r].m4_price && weapons[r].m4_price <= limit));
        EXPECT(weapons[w].m6_slotType[0] == weapons[r].m6_slotType[0]);
        EXPECT(c->m4_weaponSlots[i].m0_weaponPower == weapons[r].mC_power);
    }
}

static void testEveryLevel(void) {
    for (member = 0; member < FORMS; member++) {
        int power = 0, shotgun = 0, defence = 0, tier = 0;
        int base = member == SWORD ? CITAN : member == ADULT ? EMERALDA : member;
        for (level = 1; level <= 99; level++) {
            if (tier + 1 < TIERS && level == starts[tier + 1]) tier++;
            XgHeroAsk ask = {{member, XG_PARTY_NONE, XG_PARTY_NONE}, level};
            XgPartyRecord r;
            XgPartyWhy why;
            int reason = xgHeroMake(&r, &tables, &ask, codes, &why);
            EXPECTF(reason == XG_PARTY_OK, "%s", why.text);
            EXPECT(xgPartyCheck(&r, codes, NULL) == XG_PARTY_OK);
            if (reason != XG_PARTY_OK) continue;
            GameStateCharacter c;
            memcpy(&c, r.m10_characters[0], sizeof(c));
            EXPECT(c.m5A_agility == initial.m26C_party[base].m5A_agility);
            int clothes = tier <= 1 ? 1 : 10 + tier;
            int hat = tier <= 3 ? 2 : 20 + tier;
            int ring = tier < 3 ? 3 : (ether(member) ? 40 : 30) + tier;
            if (member == SWORD && tier <= 2) clothes = 60;
            if (member == ADULT && tier < 6) hat = 61; /* at tier 6 the equally strong 26 wins */
            if (member == ELLY) hat = tier ? 20 + tier : 0;
            EXPECT(c.m74_accessorySlots[0] == clothes && c.m74_accessorySlots[1] == hat);
            EXPECT(c.m74_accessorySlots[2] == ring);
            EXPECT(c.m2D_accessoryDefence == accessories[clothes].m8_defence + accessories[hat].m8_defence);
            EXPECT(c.m28_attackBonus == (tier >= 3 && !ether(member) ? tier + 2 : 0));
            EXPECT(c.m2B_etherBonus == (tier >= 3 && ether(member) ? tier + 2 : 0));
            for (int i = 0; i < 3; i++) {
                int id = c.m74_accessorySlots[i];
                if (!id) continue;
                EXPECT(id < 200 && (accessories[id].m0_equipMask & (1 << member)));
                EXPECT(id <= 3 || (id < 200 && tables.soldAccessories[id] && accessories[id].m2_price &&
                                   accessories[id].m2_price <= prices[tier]));
            }
            if (member == BILLY) {
                checkBilly(&c, prices[tier]);
            } else {
                int w = 0;
                if (member == ELLY) w = 10 + tier;
                if (member == BART) w = tier < 2 ? 2 : 10 + tier;
                if (member == SWORD) w = tier < 1 ? 3 : 10 + tier;
                EXPECT(c.m6A_weaponModifier[0] == w && c.m4_weaponSlots[0].m0_weaponPower == weapons[w].mC_power);
                EXPECT(!w || (weapons[w].m0_equipMask & (1 << member)));
                EXPECT(w <= 3 || (tables.soldWeapons[w] && weapons[w].m4_price && weapons[w].m4_price <= prices[tier]));
                EXPECT(!r.m2F8_ammoIds[0] && !memcmp(r.m358_ammoTable, initial.m22B8_ammoCounts, XG_PARTY_AMMO_TABLE));
            }
            EXPECT(c.m4_weaponSlots[0].m0_weaponPower >= power);
            EXPECT(c.m4_weaponSlots[3].m0_weaponPower >= shotgun);
            EXPECT(c.m2D_accessoryDefence >= defence);
            power = c.m4_weaponSlots[0].m0_weaponPower;
            shotgun = c.m4_weaponSlots[3].m0_weaponPower;
            defence = c.m2D_accessoryDefence;
        }
    }
}

static void testStartingIds(void) {
    member = BILLY;
    level = 1;
    XgHeroAsk ask = {{BILLY, XG_PARTY_NONE, XG_PARTY_NONE}, level};
    XgPartyRecord r;
    XgHeroTables t = tables;
    /* No stock for the starting handgun. His own rounds still count. */
    for (int i = 50; i <= 53; i++) t.soldWeapons[i] = 0;
    EXPECT(xgHeroMake(&r, &t, &ask, codes, NULL) == XG_PARTY_OK);
    GameStateCharacter c;
    memcpy(&c, r.m10_characters[0], sizeof(c));
    EXPECT(c.m6A_weaponModifier[0] == 30 && c.m6F_equipment[0] == 50);

    /* The new game's exception never admits an id beyond the table. */
    uint8_t* b = t.game + offsetof(GameState, m26C_party[BILLY]);
    b[offsetof(GameStateCharacter, m6A_weaponModifier[1])] = 100;
    EXPECT(xgHeroMake(&r, &t, &ask, codes, NULL) == XG_PARTY_BAD_SAVE);
    memcpy(b, &initial.m26C_party[BILLY], sizeof(c));
    b[offsetof(GameStateCharacter, m6F_equipment[2])] = 100;
    EXPECT(xgHeroMake(&r, &t, &ask, codes, NULL) == XG_PARTY_BAD_SAVE);
    memcpy(b, &initial.m26C_party[BILLY], sizeof(c));
    b[offsetof(GameStateCharacter, m74_accessorySlots[1])] = 200;
    EXPECT(xgHeroMake(&r, &t, &ask, codes, NULL) == XG_PARTY_OK);
    memcpy(&c, r.m10_characters[0], sizeof(c));
    EXPECT(c.m74_accessorySlots[0] == 10);
}

static void testItems(void) {
    member = BILLY;
    for (int tier = 0; tier < TIERS; tier++) {
        level = starts[tier];
        XgHeroLoadout ask = {{{ELLY, BILLY, SWORD}, level}, XG_HERO_ITEMS_NONE};
        for (int choice = XG_HERO_ITEMS_NONE; choice <= XG_HERO_ITEMS_PLENTY; choice++) {
            XgPartyRecord r;
            ask.items = choice;
            EXPECT(xgHeroMakeLoadout(&r, &tables, &ask, codes, NULL) == XG_PARTY_OK);
            EXPECT(xgPartyCheck(&r, codes, NULL) == XG_PARTY_OK);
            uint8_t want[XG_PARTY_ITEMS] = {0}, ammo[XG_PARTY_ITEMS] = {0}, left[XG_PARTY_AMMO_TABLE];
            memcpy(left, initial.m22B8_ammoCounts, sizeof(left));
            int n = 0;
            if (choice != XG_HERO_ITEMS_NONE) {
                want[n++] = tier == 0 ? 1 : tier == 1 ? 3 : tier < 6 ? 2 : 4;
                if (tier >= 1) want[n++] = tier == 1 ? 6 : tier == 9 ? 9 : 7;
                if (tier >= 3) want[n++] = 10;
                if (tier >= 4) want[n++] = 14;
                if (tier >= 3) for (int id = 28; id <= 31; id++) want[n++] = id;
                const uint8_t* loaded = r.m10_characters[1] + offsetof(GameStateCharacter, m6F_equipment);
                ammo[0] = loaded[0];
                ammo[1] = loaded[3];
                for (int i = 0; i < 2; i++) {
                    EXPECT(ammo[i] >= 50 && ammo[i] <= 72);
                    if (ammo[i] >= 50 && ammo[i] <= 72) left[ammo[i] - 50] = 100;
                }
            }
            EXPECT(!memcmp(want, r.m298_itemIds, sizeof(want)));
            EXPECT(!memcmp(ammo, r.m2F8_ammoIds, sizeof(ammo)));
            EXPECT(!memcmp(left, r.m358_ammoTable, sizeof(left)));
            for (int i = 0; i < XG_PARTY_ITEMS; i++) {
                EXPECT(r.m2C8_itemCounts[i] == (want[i] ? (choice == XG_HERO_ITEMS_FEW ? 3 : 9) : 0));
                EXPECT(r.m328_ammoCounts[i] == (ammo[i] ? 9 : 0));
            }
            if (choice == XG_HERO_ITEMS_FEW) {
                XgPartyRecord fromWord;
                EXPECT(xgHeroMake(&fromWord, &tables, &ask.party, codes, NULL) == XG_PARTY_OK);
                EXPECT(!memcmp(&fromWord, &r, sizeof(r)));
            }
        }
    }
    /* Unsold and free items. Leave out the missing kinds without gaps. */
    XgHeroTables sparse = tables;
    sparse.soldItems[4] = sparse.soldItems[14] = 0;
    memset(sparse.items[9], 0, sizeof(sparse.items[9]));
    memset(sparse.items[30], 0, sizeof(sparse.items[30]));
    XgHeroAsk ask = {{FEI, XG_PARTY_NONE, XG_PARTY_NONE}, 99};
    XgPartyRecord r;
    const uint8_t want[XG_PARTY_ITEMS] = {2, 7, 10, 28, 29, 31};
    EXPECT(xgHeroMake(&r, &sparse, &ask, codes, NULL) == XG_PARTY_OK);
    EXPECT(!memcmp(r.m298_itemIds, want, sizeof(want)));
}

#ifndef _WIN32
GameState gameState;

static uint32_t seed;
static uint32_t roll(void) {
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed;
}

static void fill(void* p, size_t size) {
    for (size_t i = 0; i < size; i++) ((uint8_t*)p)[i] = (uint8_t)roll();
}

static void testWear(void) {
    MenuContext_330 ctx = {.m0_weaponStats = weapons, .m4_accessoryData = accessories};
    seed = 123;
    fill(weapons, sizeof(weapons));
    fill(accessories, sizeof(accessories));
    for (int i = 0; i < 100; i += 3) weapons[i].mB_statusType = 100;
    for (int i = 0; i < 200; i++) accessories[i].m9_type = i % 12;
    memcpy(tables.weapons, weapons, sizeof(tables.weapons));
    memcpy(tables.accessories, accessories, sizeof(tables.accessories));

    for (int fixes = 0; fixes < 2; fixes++) {
        EXPECT(testSetEnv("XG_ORIGINAL_BUG_FIXES", fixes ? "on" : "off") == 0);
        EXPECT(pcGameplayOriginalBugFixes() == fixes);
        seed = 456; /* identical inputs for both settings */
        for (member = 0; member < FORMS; member++) {
            GameStateCharacter* game = &gameState.m26C_party[member];
            for (int i = 0; i < 1000; i++) {
                GameStateCharacter c;
                fill(&c, sizeof(c)); /* stale bonuses, flags and untouched bytes */
                c.m56_battleCommandLoadout = member;
                c.m6A_weaponModifier[0] = roll() % 50;
                for (int j = 0; j < 4; j++) c.m6F_equipment[j] = 50 + roll() % 50;
                for (int j = 0; j < 3; j++) c.m74_accessorySlots[j] = roll() % 200;
                *game = c;
                xgHeroWear(&c, &tables);
                setupStatusMenuForCharacter1(&ctx, member);
                if (member == BILLY && !fixes) {
                    /* Only these two power bytes stay stale. Require the
                     * record to contain the correct powers even here. */
                    for (int j = 1; j <= 2; j++) {
                        game->m4_weaponSlots[j].m0_weaponPower = weapons[game->m6F_equipment[j]].mC_power;
                    }
                }
                EXPECTF(!memcmp(&c, game, sizeof(c)), "wear set %d, fixes %d", i, fixes);
            }
        }
    }
}
#endif

int main(void) {
    if (readTables()) return 1;
    testEveryLevel();
    testStartingIds();
    testItems();
#ifndef _WIN32
    testWear();
#endif
    printf("heroes_equiptest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
