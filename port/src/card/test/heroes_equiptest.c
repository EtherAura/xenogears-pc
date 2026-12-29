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
enum { ALL = (1 << FORMS) - 1, GUN = 1 << BILLY, TIERS = 10, LAST = 33 };
/* Shops and the levels at which the story reaches them, the last one's past its end. */
static const int starts[TIERS] = {1, 8, 18, 25, 32, 40, 54, 64, 70, 75};
static const int shopAt[TIERS] = {1, 3, 34, 6, 13, 14, 19, 35, 28, LAST};
static GameState initial;
static sLevelUpData growth;
static uint8_t codes[XG_PARTY_CODE_TABLE];
static XgHeroTables tables;

/* The item tables and shops expand to one extra record. The extra shop offers things
 * that none of the 40 shops sells. */
static MenuUsableItem items[151];
static MenuWeaponStats weapons[101];
static MenuAccessoryStats accessories[201];
static uint8_t shops[41][92];
static MenuGearFrame frames[XG_HERO_FRAMES];
static MenuGearEngine engines[XG_HERO_ENGINES];
static MenuGearArmor armors[XG_HERO_ARMORS];
static MenuGearWeapon gearWeapons[XG_HERO_GEAR_WEAPONS];
static MenuGearAccessory gearParts[XG_HERO_GEAR_PARTS];
static uint8_t gearShops[XG_HERO_GEAR_SHOPS + 1][100];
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
    if (file == 1 && which == 8) return packed(gearShops, sizeof(gearShops) - cut * 101, 0, size);
    if (file != 2) return NULL;
    if (which == 1) return packed(items, sizeof(items) - cut * 17, 0, size);
    if (which == 2) return packed(weapons, sizeof(weapons) - cut * 17, 0, size);
    if (which == 3) return packed(accessories, sizeof(accessories) - cut * 17, 0, size);
    if (which == 17) return packed(frames, sizeof(frames) - cut, 0, size);
    if (which == 18) return packed(armors, sizeof(armors) - cut, 0, size);
    if (which == 19) return packed(engines, sizeof(engines) - cut, 0, size);
    if (which == 20) return packed(gearParts, sizeof(gearParts) - cut, 0, size);
    if (which == 43) return packed(gearWeapons, sizeof(gearWeapons) - cut, 0, size);
    return NULL;
}

enum { WEAPON = 0, ACCESSORY = 30, ITEM = 60, NOWHERE = -1 };
static void sell(int shop, int column, int id) {
    if (shop == NOWHERE) return;
    for (int i = 29; i >= 0; i--) {
        if (shops[shop][column + i]) continue;
        shops[shop][column + i] = id;
        return;
    }
    abort();
}

static void addWeapon(int id, int mask, int price, int power, int type, int shop) {
    weapons[id] = (MenuWeaponStats){.m0_equipMask = mask, .m4_price = price, .m6_slotType = {type}, .mC_power = power};
    sell(shop, WEAPON, id);
}

static void addAccessory(int id, int mask, int price, int group, int defence, int flags, int shop) {
    accessories[id] = (MenuAccessoryStats){.m0_equipMask = mask, .m2_price = price, .m8_defence = defence,
                                          .mC_flags = flags, .mE_exclusiveGroup = group};
    sell(shop, ACCESSORY, id);
}

static void addItem(int id, int price, int shop) {
    items[id].m2_price = price;
    sell(shop, ITEM, id);
}

static int ether(int id) {
    /* Bart too in this table, to catch a hard-coded list. */
    return id == ELLY || id == BILLY || id == MARIA || id == BART;
}

static void makeGame(void) {
    codes[3] = 0x2A;
    for (int i = 0; i < 20; i++) {
        initial.m978_gears[i].m2_frame = 1;
        initial.m978_gears[i].m3_engine = 2;
        initial.m978_gears[i].m8_armor = 3;
    }
    frames[1] = (MenuGearFrame){.m0_gearMask = 0xFFFFF, .m4_hp = 100};
    engines[2].m0_gearMask = armors[3].m0_gearMask = 0xFFFFF;
    gearWeapons[4].mE_power = 5;
    gearParts[5].mD_defence = 6;
    gearShops[19][99] = 5;
    gearShops[20][99] = 6;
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
    memcpy(b->m6F_equipment, (uint8_t[]){50, 67, 68, 60}, 4);
    memset(initial.m22B8_ammoCounts, 17, sizeof(initial.m22B8_ammoCounts));
}

static void makeStock(void) {
    int armed = (1 << ELLY) | (1 << BART) | (1 << SWORD), first = shopAt[0];
    addWeapon(1, 1 << ELLY, 0, 2, 0, NOWHERE);
    addWeapon(2, 1 << BART, 0, 3, 0, NOWHERE);
    addWeapon(3, 1 << SWORD, 50000, 4, 0, NOWHERE);
    addAccessory(1, ALL, 40000, 1, 8, 0, NOWHERE);
    addAccessory(2, ALL, 0, 2, 6, 0, NOWHERE);
    addAccessory(3, ALL, 0, 0, 0, 0x4005, NOWHERE);
    addAccessory(4, ALL, 50000, 0, 0, 0x101F, NOWHERE);
    for (int i = 0; i < TIERS; i++) {
        /* The price says nothing: the first things are the dearest. */
        int mask = (1 << ELLY) | (i >= 1 ? 1 << SWORD : 0) | (i >= 2 ? 1 << BART : 0), price = 65000 - 7000 * i;
        addWeapon(10 + i, mask, price, 5 + 2 * i, 0, shopAt[i]);
        addAccessory(10 + i, ALL, price, 1, 4 + 4 * i, 0, shopAt[i]);
        addAccessory(20 + i, i ? ALL : ALL ^ (1 << ELLY), price, 2, 3 + i, 0, shopAt[i]);
        addAccessory(30 + i, ALL, price, 0, 0, 0x8002 + i, shopAt[i]);
        addAccessory(40 + i, ALL, price, 0, 0, 0x1002 + i, shopAt[i]);
    }
    /* Two shops that open last sell these too, one listed before the first to open and one after. */
    for (int shop = 0; shop <= 39; shop += 39) {
        sell(shop, WEAPON, 14);
        sell(shop, ACCESSORY, 14);
        sell(shop, ITEM, 2);
    }
    /* Ties, a cheap weapon with the wrong mask, and equipment only the
     * second forms may use. */
    addWeapon(20, armed, 35000, 23, 0, LAST);
    addWeapon(21, 1 << CITAN, 1, 230, 0, first);
    addAccessory(60, 1 << SWORD, 1, 1, 13, 0, first);
    addAccessory(61, 1 << ADULT, 1, 2, 9, 0, first);
    addAccessory(62, ALL, 35000, 1, 40, 0, LAST);
    addAccessory(63, ALL, 35000, 0, 0, 0x900B, LAST);
    addAccessory(64, ALL, 1, 0, 0, 0x40FF, first);
    addAccessory(65, ALL, 1, 3, 200, 0x90FF, first);

    /* Unsold, free, or past the table. */
    addWeapon(22, armed, 1, 240, 0, NOWHERE);
    addWeapon(23, armed, 0, 240, 0, first);
    addWeapon(98, armed, 1, 240, 0, first); /* beyond the weapons, even with a mask */
    addWeapon(100, ALL, 1, 240, 1, first);
    addAccessory(66, ALL, 1, 1, 240, 0, NOWHERE);
    addAccessory(67, ALL, 0, 2, 240, 0, first);
    addAccessory(200, ALL, 1, 1, 240, 0, first);
    shops[40][WEAPON] = 22;
    shops[40][ACCESSORY] = 66;
    shops[39][90] = 22;
    shops[39][91] = 66;

    addWeapon(30, GUN, 300, 0, 1, NOWHERE);
    addWeapon(31, GUN, 1500, 0, 2, NOWHERE);
    addWeapon(32, GUN, 4500, 0, 3, NOWHERE);
    addWeapon(33, GUN, 35000, 0, 4, NOWHERE); /* no shop sells rounds */
    addWeapon(34, GUN, 1500, 0, 3, NOWHERE);  /* takes the same rounds as 32 */
    addWeapon(35, GUN, 0, 0, 2, NOWHERE);
    addWeapon(36, 1 << FEI, 35000, 0, 3, NOWHERE);
    addWeapon(37, GUN, 0, 0, 5, NOWHERE);
    addWeapon(38, GUN, 0, 0, 5, NOWHERE);
    addWeapon(39, GUN, 0, 0, 6, NOWHERE);
    static const uint8_t rounds[][3] = {{1, 4, 0}, {1, 6, 2},  {1, 5, 1},  {1, 7, 5},  {2, 8, 3},  {2, 9, 4},
                                        {3, 3, 1}, {3, 12, 5}, {3, 12, 6}, {3, 16, 8}, {6, 17, 0}, {6, 18, 2},
                                        {6, 19, 5}, {6, 20, 7}}; /* type, power, tier */
    for (int i = 0; i < 14; i++) addWeapon(50 + i, GUN, 20, rounds[i][1], rounds[i][0], shopAt[rounds[i][2]]);
    addWeapon(67, GUN, 0, 4, 5, NOWHERE);
    addWeapon(68, GUN, 0, 8, 5, NOWHERE);
    addWeapon(69, GUN, 1, 254, 4, NOWHERE);
    addWeapon(70, GUN, 0, 254, 3, first);
    addWeapon(71, 1 << FEI, 1, 254, 3, first);

    addItem(1, 80, shopAt[0]); addItem(2, 600, shopAt[2]); addItem(3, 150, shopAt[1]); addItem(4, 4500, shopAt[6]);
    addItem(5, 80, first); /* never an eligible kind, even if offered */
    addItem(6, 150, shopAt[1]); addItem(7, 600, shopAt[2]); addItem(8, 600, shopAt[2]); addItem(9, 35000, shopAt[9]);
    addItem(10, 1500, shopAt[3]); addItem(14, 2200, shopAt[4]);
    for (int i = 28; i <= 31; i++) addItem(i, i == 28 ? 80 : 1200, shopAt[i == 28 ? 3 : 5]);
    addItem(150, 1, first);
}

static int readTables(void) {
    makeGame();
    makeStock();
    const int members[] = {1, 2, 3, 7, 8, 17, 18, 19, 20, 43};
    for (size_t i = 0; i < sizeof(members) / sizeof(members[0]); i++) {
        shortMember = members[i];
        CHECK(!xgHeroGameTables()->ready);
    }
    shortMember = 0;
    tables = *xgHeroGameTables();
    CHECK(tables.ready && tables.haveEquipment && tables.haveGear);
    CHECK(!memcmp(tables.items, items, sizeof(tables.items)));
    CHECK(!memcmp(tables.weapons, weapons, sizeof(tables.weapons)));
    CHECK(!memcmp(tables.accessories, accessories, sizeof(tables.accessories)));
    CHECK(!memcmp(tables.frames, frames, sizeof(frames)));
    CHECK(!memcmp(tables.engines, engines, sizeof(engines)));
    CHECK(!memcmp(tables.armors, armors, sizeof(armors)));
    CHECK(!memcmp(tables.gearWeapons, gearWeapons, sizeof(gearWeapons)));
    CHECK(!memcmp(tables.gearParts, gearParts, sizeof(gearParts)));
    CHECK(tables.soldGearParts[5] && !tables.soldGearParts[6]);
    CHECK(!tables.soldWeapons[22] && !tables.soldAccessories[66]);
    CHECK(tables.soldWeapons[14] == starts[4] && tables.soldAccessories[14] == starts[4] && tables.soldItems[2] == starts[2]);
    CHECK(!tables.soldItems[0] && !tables.soldWeapons[0] && !tables.soldAccessories[0]);
    return 0;
}

static void checkBilly(const GameStateCharacter* c, int tier) {
    int gun = tier < 3 ? 30 : tier < 5 ? 31 : 32;
    int hand = tier == 0 ? 50 : tier == 1 ? 52 : tier == 2 ? 51 : tier == 3 ? 54 : tier == 4 ? 55 : tier < 8 ? 57 : 59;
    int shot = tier < 2 ? 60 : tier < 5 ? 61 : tier < 7 ? 62 : 63;
    EXPECT(c->m6A_weaponModifier[0] == gun);
    EXPECT(c->m6F_equipment[0] == hand && c->m6F_equipment[3] == shot);
    EXPECT(!memcmp(c->m6A_weaponModifier + 1, initial.m26C_party[BILLY].m6A_weaponModifier + 1, 3));
    EXPECT(c->m6F_equipment[1] == 67 && c->m6F_equipment[2] == 68);
    for (int i = 0; i < 4; i++) {
        int w = c->m6A_weaponModifier[i], r = c->m6F_equipment[i];
        EXPECT(w > 0 && w < 50 && r >= 50 && r < 100);
        if (w >= 50 || r >= 100) continue;
        EXPECT((weapons[w].m0_equipMask & GUN) && (weapons[r].m0_equipMask & GUN));
        EXPECT(w == initial.m26C_party[BILLY].m6A_weaponModifier[i] || weapons[w].m4_price);
        EXPECT(r == initial.m26C_party[BILLY].m6F_equipment[i] ||
               (tables.soldWeapons[r] && weapons[r].m4_price && tables.soldWeapons[r] <= level));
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
                                   tables.soldAccessories[id] <= level));
            }
            if (member == BILLY) {
                checkBilly(&c, tier);
            } else {
                int w = 0;
                if (member == ELLY) w = 10 + tier;
                if (member == BART) w = tier < 2 ? 2 : 10 + tier;
                if (member == SWORD) w = tier < 1 ? 3 : 10 + tier;
                EXPECT(c.m6A_weaponModifier[0] == w && c.m4_weaponSlots[0].m0_weaponPower == weapons[w].mC_power);
                EXPECT(!w || (weapons[w].m0_equipMask & (1 << member)));
                EXPECT(w <= 3 || (tables.soldWeapons[w] && weapons[w].m4_price && tables.soldWeapons[w] <= level));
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

/* Stronger: what is worn, flown and carried is a later level's, and the rest
 * of the record this level's. */
static void testShops(void) {
#define FROM(first, end) {offsetof(GameStateCharacter, first), offsetof(GameStateCharacter, end)}
    static const size_t worn[][2] = {FROM(m0_weaponStatusMask, m34_monsterFlags), FROM(m6A_weaponModifier, m77_baseWeight),
                                     FROM(m7C_statusFlags, m90_deathblowProgress), FROM(mA0_gearNum, mA2)};
#undef FROM
    for (member = 0; member < FORMS; member++) {
        for (level = 1; level <= 99; level++) {
            for (int shops = XG_HERO_STORY; shops <= XG_HERO_STRONGER; shops++) {
                int later = shops == XG_HERO_STORY ? level : level < 84 ? level + 15 : 99;
                EXPECT(xgHeroShopLevel(level, shops) == later);
                XgHeroLoadout ask = {.party = {{member, XG_PARTY_NONE, XG_PARTY_NONE}, level}, .items = XG_HERO_ITEMS_PLENTY};
                XgPartyRecord want, then, r;
                EXPECT(xgHeroMakeLoadout(&want, &tables, &ask, codes, NULL) == XG_PARTY_OK);
                ask.party.level = later;
                EXPECT(xgHeroMakeLoadout(&then, &tables, &ask, codes, NULL) == XG_PARTY_OK);
                ask.party.level = level;
                ask.shops = shops;
                EXPECT(xgHeroMakeLoadout(&r, &tables, &ask, codes, NULL) == XG_PARTY_OK);
                for (size_t i = 0; i < sizeof(worn) / sizeof(worn[0]); i++) {
                    memcpy(want.m10_characters[0] + worn[i][0], then.m10_characters[0] + worn[i][0], worn[i][1] - worn[i][0]);
                }
                memcpy(want.m298_itemIds, then.m298_itemIds, offsetof(XgPartyRecord, m3B8_gearEquip) - offsetof(XgPartyRecord, m298_itemIds));
                memcpy(want.m3B8_gearEquip, then.m3B8_gearEquip, sizeof(want.m3B8_gearEquip));
                EXPECT(!memcmp(&r, &want, sizeof(r)));
            }
        }
    }
}

/* The best there is, at any level: things with a price that no shop sells, too. The hero's own numbers stay. */
static void testEverything(void) {
    for (member = 0; member < FORMS; member++) {
        for (level = 1; level <= 99; level += 49) {
            XgHeroLoadout ask = {.party = {{member, XG_PARTY_NONE, XG_PARTY_NONE}, level}, .items = XG_HERO_ITEMS_PLENTY};
            XgPartyRecord story, last, r;
            GameStateCharacter own, then, c;
            EXPECT(xgHeroShopLevel(level, XG_HERO_BEST) == XG_HERO_EVERYTHING);
            EXPECT(xgHeroMakeLoadout(&story, &tables, &ask, codes, NULL) == XG_PARTY_OK);
            ask.shops = XG_HERO_BEST;
            EXPECT(xgHeroMakeLoadout(&r, &tables, &ask, codes, NULL) == XG_PARTY_OK);
            ask.shops = XG_HERO_STORY;
            ask.party.level = 99;
            EXPECT(xgHeroMakeLoadout(&last, &tables, &ask, codes, NULL) == XG_PARTY_OK);
            memcpy(&own, story.m10_characters[0], sizeof(own));
            memcpy(&then, last.m10_characters[0], sizeof(then));
            memcpy(&c, r.m10_characters[0], sizeof(c));
            EXPECT(c.m62_Level == level && c.m4E_MaxHP == own.m4E_MaxHP && c.m58_attack == own.m58_attack);
            EXPECT(c.m74_accessorySlots[0] == 66 && c.m74_accessorySlots[1] == then.m74_accessorySlots[1]);
            EXPECT(c.m74_accessorySlots[2] == (ether(member) ? 4 : then.m74_accessorySlots[2])); /* Elly's own ring for all */
            int weapon = member == ELLY || member == BART || member == SWORD ? 22 : member == BILLY ? 33 : 0;
            EXPECT(c.m6A_weaponModifier[0] == weapon);
            EXPECT(c.m6F_equipment[0] == (member == BILLY ? 69 : then.m6F_equipment[0]));
            EXPECT(c.m6F_equipment[3] == then.m6F_equipment[3] && c.mA0_gearNum == then.mA0_gearNum);
            EXPECT(!memcmp(r.m298_itemIds, last.m298_itemIds, sizeof(r.m298_itemIds)));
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
    t.soldWeapons[56] = 1; /* rounds for a gun that hits less hard */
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
                for (int id = 28; id <= 31; id++) {
                    if (tier >= (id == 28 ? 3 : 5)) want[n++] = id;
                }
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
            unsigned kinds = 0; /* each is for something, no two for the same, and the first heals HP at every level */
            for (int i = 0; i < XG_PARTY_ITEMS && r.m298_itemIds[i] != 0; i++) {
                int kind = xgHeroSupplyKind(r.m298_itemIds[i]);
                EXPECT(kind >= 0 && kind < 32 && !(kinds & 1u << (kind & 31)));
                EXPECT((i == 0) == (kind == xgHeroSupplyKind(1)));
                kinds |= 1u << (kind & 31);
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
    const int others[] = {0, 5, 11, 13, 15, 27, 32, 149};
    for (size_t i = 0; i < sizeof(others) / sizeof(others[0]); i++) EXPECT(xgHeroSupplyKind(others[i]) == -1);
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
    testShops();
    testEverything();
    testStartingIds();
    testItems();
#ifndef _WIN32
    testWear();
#endif
    printf("heroes_equiptest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
