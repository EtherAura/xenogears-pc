/* Changing equipment by hand, on made-up tables. No disc or running game. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "battle_result/battle_result.h"
#include "card/heroes.h"
#include "card/saves.h"
#include "menu/menu.h"
#include "pc_heromenu.h"
#include "system/arena.h"
#include "system/gametext.h"
#include "system/heromenu.h"
#include "system/hw.h"
#include "system/settings.h"
#include "system/stateimage.h"
#include "system/uihooks.h"

static int checks, failures;
#include "test/check.h"

enum { FEI = 0, ELLY = 1, BART = 3, BILLY = 4, CHU = 7, SWORD = 9, ADULT = 10 };
enum { ALL = 0x7FF, GUN = 1 << BILLY };
static XgHeroTables tables;
static uint8_t codes[XG_PARTY_CODE_TABLE];

/* ---- Name banks. Read the compressed data once, then take the image away. ---- */

enum { BANK = 32, BANKS = 53 };
static int reads, missing;

const char* gtImageRegion(const GtImage* im) { (void)im; return cardGameRegion() == 'J' ? "JP" : "US"; }

static uint8_t glyph(unsigned ch) {
    int g = gtUnicodeGlyph(gtImageRegion(NULL), ch, NULL);
    if (g < 0 || g >= 232) abort();
    return 0x10 + g;
}

static void makeBank(uint8_t* bank, int digit) {
    uint8_t blank = glyph(cardGameRegion() == 'J' ? 0x3000 : ' ');
    /* Zero, a padded name, a blank, an offset into the next bank, an
     * offset into the header, a bad code, and a good final name. */
    uint8_t data[BANK] = {6, 0, 0, 0, 18, 0, 19, 0, 25, 0, BANK + 19, 0, 2, 0, 28, 0, 30, 0,
                          0, blank, glyph('A'), 1, glyph('0' + digit), blank, 0, blank, 1, 0,
                          2, 0, glyph('C'), 0};
    memcpy(bank, data, BANK);
}

static uint8_t* packed(const uint8_t* data, int bytes, int* size) {
    uint8_t* p = calloc(1, 4 + bytes + (bytes + 7) / 8 + GT_MEMBER_SLACK);
    if (!p) abort();
    p[0] = bytes;
    p[1] = bytes >> 8;
    int at = 4;
    for (int i = 0; i < bytes; i++) {
        if (!(i % 8)) at++;
        p[at++] = data[i];
    }
    *size = at;
    return p;
}

uint8_t* gtImageFile(GtImage* im, int dir, int file, int* size) {
    (void)im;
    reads++;
    if (missing || dir != 1 || file != 7) return NULL;
    enum { HEADER = 4 + 4 * BANKS };
    uint8_t text[HEADER + (BANKS - 1) * BANK + XG_PARTY_CODE_TABLE] = {BANKS};
    int at = HEADER;
    for (int i = 0; i < BANKS; i++) {
        text[4 + 4 * i] = at;
        text[5 + 4 * i] = at >> 8;
        if (i == 27) {
            text[at + 3] = glyph('C');
            at += XG_PARTY_CODE_TABLE;
        } else {
            makeBank(text + at, i % 10);
            if (i == 17) text[at + 25] = text[at + 26] = 0xFF; /* missing glyph */
            at += BANK;
        }
    }
    return packed(text, sizeof(text), size);
}

uint8_t* gtImageMember(GtImage* im, int dir, int file, int which, int* size) {
    (void)im;
    reads++;
    if (missing || dir != 0x10 || file != 2 || which < 45 || which > 47) return NULL;
    uint8_t bank[BANK];
    makeBank(bank, which % 10);
    uint8_t* out = packed(bank, sizeof(bank), size);
    *size -= 2; /* the last glyph needs the member's slack */
    return out;
}

static void testNames(void) {
    const char* want[] = {"A 3", "A 3", "A 3", "A 3", "A 3", "A 7", "A 7", "A 7", "",
                          "A 6", "A 7", "A 5", "A 1", "A 1", "A 1", "A 0", "A 0", "A 0"};
    xgHeroReadNames(&tables, NULL);
    missing = 1;
    EXPECT(!strcmp(xgHeroName(&tables, XG_HERO_GEAR, 0), "C"));
    for (int p = 0; p < XG_HERO_PLACES; p++) {
        EXPECT(!strcmp(xgHeroName(&tables, p, 1), want[p]));
        EXPECT(!strcmp(xgHeroName(&tables, p, 6), p == XG_HERO_GEAR ? "" : "C"));
        for (int id = -1; id <= 7; id++) {
            if (p == XG_HERO_GEAR && id == 0) continue;
            if (id != 1 && id != 6) EXPECT(!*xgHeroName(&tables, p, id));
        }
        EXPECT(!*xgHeroName(&tables, p, 65535));
    }
    EXPECT(reads == 4);
    xgHeroReadNames(&tables, NULL);
    EXPECT(tables.ready && !*xgHeroName(&tables, XG_HERO_FRAME, 1) && !*xgHeroName(&tables, XG_HERO_WEAPON, 6));
    missing = 0;
    xgHeroReadNames(&tables, NULL);
}

static void weapon(int id, int mask, int price, int power, int type, int sold) {
    MenuWeaponStats w = {.m0_equipMask = mask, .m4_price = price, .mC_power = power, .m6_slotType = {type}};
    memcpy(tables.weapons[id], &w, sizeof(w));
    tables.soldWeapons[id] = sold;
}

static void accessory(int id, int mask, int price, int group, int def, int flags, int sold) {
    MenuAccessoryStats a = {.m0_equipMask = mask, .m2_price = price, .mE_exclusiveGroup = group,
                            .m8_defence = def, .mC_flags = flags};
    memcpy(tables.accessories[id], &a, sizeof(a));
    tables.soldAccessories[id] = sold;
}

static void makeTables(void) {
    GameState game = {0};
    sLevelUpData levels = {0};
    codes[3] = 0x20;
    for (int n = 0; n < 99; n++) levels.mBB0_expTable[n] = n + 1;
    for (int i = 0; i <= ADULT; i++) {
        game.m0_names[i][0] = 1;
        game.m0_names[i][2] = 15;
        game.m26C_party[i].m4E_MaxHP = 40;
        game.m26C_party[i].m52_MaxMP = 6;
        game.m16C0_abilities[i].m17_energyPerTurn = 3;
        levels.m0_chars[i].mB8_maxHpGoal99 = 500;
    }
    game.m0_names[11][0] = 1; /* Gear zero */
    game.m0_names[11][2] = 15;
    game.m26C_party[ELLY].m6A_weaponModifier[0] = 2;
    game.m26C_party[SWORD].m6A_weaponModifier[0] = 7;
    game.m26C_party[6].m74_accessorySlots[2] = 8;
    GameStateCharacter* b = &game.m26C_party[BILLY];
    memcpy(b->m6A_weaponModifier, (uint8_t[]){20, 26, 27, 28}, 4);
    memcpy(b->m6F_equipment, (uint8_t[]){50, 64, 65, 60}, 4);
    memcpy(tables.game, &game, sizeof(game));
    memcpy(tables.levels, &levels, sizeof(levels));
    tables.ready = tables.haveEquipment = 1;

    int mask = 1 << ELLY;
    weapon(1, mask, 50000, 25, 0, 0); /* unsold with a name */
    weapon(2, mask, 0, 4, 0, 0);     /* starting weapon */
    weapon(3, mask, 5000, 99, 0, 0); /* unsold and nameless */
    weapon(4, mask, 3000, 16, 0, 50); /* (the last number: the level at which it is on sale) */
    weapon(5, mask, 80, 9, 0, 1);
    weapon(6, mask, 0, 50, 0, 1);    /* a name and a shop, no price */
    weapon(7, 1 << SWORD, 0, 7, 0, 0);
    weapon(8, mask, 2000, 16, 0, 50);
    weapon(9, 1 << FEI, 40, 8, 0, 1);
    weapon(20, GUN, 0, 0, 1, 0);
    weapon(21, GUN, 3000, 0, 2, 0);
    weapon(22, GUN, 3000, 0, 3, 0); /* no rounds */
    weapon(23, GUN, 0, 0, 2, 0);
    weapon(24, GUN, 1000, 0, 2, 0);
    weapon(26, GUN, 0, 0, 5, 0);
    weapon(27, GUN, 0, 0, 5, 0);
    weapon(28, GUN, 1000, 0, 7, 1);
    weapon(50, GUN, 0, 10, 1, 0);
    weapon(51, GUN, 25, 18, 1, 30);
    weapon(52, GUN, 500, 22, 2, 50);
    weapon(53, GUN, 600, 20, 2, 60);
    weapon(54, mask, 20, 24, 2, 1);
    weapon(55, GUN, 20, 25, 2, 0);
    weapon(60, GUN, 30, 14, 7, 1);
    weapon(61, GUN, 30, 30, 7, 40);
    weapon(64, GUN, 0, 11, 5, 0);
    weapon(65, GUN, 0, 12, 5, 0);
    weapon(66, GUN, 1000, 13, 5, 30);
    weapon(73, GUN, 10, 33, 7, 1); /* outside the boxes of rounds */

    accessory(1, ALL, 60000, 1, 50, 0, 0);
    accessory(2, ALL, 100, 1, 80, 0, 0);
    accessory(3, ALL, 2000, 1, 30, 0, 1);
    accessory(4, ALL, 90, 2, 12, 0, 50);
    accessory(5, ALL, 75, 0, 0, 0x8009, 1);
    accessory(6, ALL, 3000, 0, 0, 0x1005, 0);
    accessory(7, mask, 80, 2, 7, 0, 1);
    accessory(8, 1 << ADULT, 0, 2, 1, 0, 0);
    accessory(9, ALL, 0, 2, 24, 0, 1);
    accessory(10, ALL, 60, 1, 30, 0, 1);
    accessory(11, ALL, 60, 3, 30, 0, 1);
}

static void choices(int member, int place, int owner, int empty, int count, const XgHeroThing* want) {
    XgHeroList list;
    xgHeroList(&tables, member, place, owner, &list);
    EXPECTF(list.count == count && list.empty == empty, "member %d place %d: %d choices, empty %d",
            member, place, list.count, list.empty);
    for (int i = 0; i < list.count && i < count; i++) {
        EXPECTF(list.things[i].id == want[i].id && list.things[i].value == want[i].value,
                "member %d place %d entry %d: id %d, value %d", member, place, i, list.things[i].id, list.things[i].value);
    }
}

static void testLists(void) {
    choices(ELLY, XG_HERO_WEAPON, 0, 0, 5, (XgHeroThing[]){{2, 4}, {5, 9}, {4, 16}, {8, 16}, {1, 25}});
    choices(ELLY, XG_HERO_ROUNDS, 20, 0, 0, NULL);
    choices(FEI, XG_HERO_WEAPON, 0, 0, 0, NULL);
    choices(SWORD, XG_HERO_WEAPON, 0, 0, 1, (XgHeroThing[]){{7, 7}});
    choices(BILLY, XG_HERO_WEAPON, 0, 0, 3, (XgHeroThing[]){{20, 0}, {24, 1000}, {21, 3000}});
    choices(BILLY, XG_HERO_ROUNDS, 20, 0, 2, (XgHeroThing[]){{50, 10}, {51, 18}});
    choices(BILLY, XG_HERO_ROUNDS, 21, 0, 2, (XgHeroThing[]){{53, 20}, {52, 22}});
    choices(BILLY, XG_HERO_ROUNDS, 500, 0, 0, NULL);
    choices(BILLY, XG_HERO_ROUNDS, 28, 0, 0, NULL); /* not a hand gun */
    choices(BILLY, XG_HERO_ETHER_ROUNDS_1, 21, 0, 2, (XgHeroThing[]){{64, 11}, {66, 13}}); /* one gun's own rounds */
    choices(BILLY, XG_HERO_ETHER_ROUNDS_2, 21, 0, 2, (XgHeroThing[]){{65, 12}, {66, 13}});
    choices(ELLY, XG_HERO_ETHER_ROUNDS_1, 21, 0, 0, NULL);
    choices(BILLY, XG_HERO_SHOTGUN_ROUNDS, 21, 0, 2, (XgHeroThing[]){{60, 14}, {61, 30}});
    choices(ELLY, XG_HERO_CLOTHES, 0, 1, 3, (XgHeroThing[]){{3, 30}, {10, 30}, {1, 50}});
    choices(ELLY, XG_HERO_HAT, 0, 1, 2, (XgHeroThing[]){{7, 7}, {4, 12}});
    choices(BART, XG_HERO_HAT, 0, 1, 1, (XgHeroThing[]){{4, 12}});
    choices(ADULT, XG_HERO_HAT, 0, 1, 2, (XgHeroThing[]){{8, 1}, {4, 12}});
    choices(FEI, XG_HERO_RING, 0, 1, 2, (XgHeroThing[]){{6, 5}, {5, 9}});
    choices(11, XG_HERO_RING, 0, 0, 0, NULL);
    choices(ELLY, -1, 0, 0, 0, NULL);
}

static GameStateCharacter make(const XgHeroLoadout* ask, int member, XgPartyRecord* r) {
    XgPartyWhy why;
    GameStateCharacter c = {0};
    int reason = xgHeroMakeLoadout(r, &tables, ask, codes, &why);
    EXPECTF(reason == XG_PARTY_OK, "%s", why.text);
    EXPECT(xgPartyCheck(r, codes, NULL) == XG_PARTY_OK);
    memcpy(&c, r->m10_characters[member], sizeof(c));
    return c;
}

static void testHand(void) {
    XgHeroLoadout ask = {.party = {{XG_PARTY_NONE, ELLY, BART}, 1}};
    XgHeroHand* hand = &ask.hand[1];
    int fit[XG_HERO_PLACES];
    XgPartyRecord r, same;
    ask.hand[0].place[XG_HERO_WEAPON] = UINT16_MAX; /* nobody here */
    hand->place[XG_HERO_WEAPON] = XG_HERO_THING(1);
    hand->place[XG_HERO_CLOTHES] = XG_HERO_THING(1);
    hand->place[XG_HERO_HAT] = XG_HERO_THING(0);
    hand->place[XG_HERO_RING] = XG_HERO_THING(6);
    ask.hand[2].place[XG_HERO_HAT] = XG_HERO_THING(4);
    for (int level = 1; level <= 99; level += 98) {
        ask.party.level = level;
        EXPECT(!xgHeroRefit(&tables, ELLY, level, hand));
        EXPECT(xgHeroFitting(&tables, ELLY, level, hand, fit));
        EXPECT(fit[XG_HERO_WEAPON] == (level == 1 ? 5 : 4));
        EXPECT(fit[XG_HERO_HAT] == (level == 1 ? 7 : 4));
        GameStateCharacter c = make(&ask, 0, &r);
        EXPECT(r.m3_count == 2 && r.m4_members[0] == ELLY && r.m4_members[1] == BART);
        EXPECT(c.m6A_weaponModifier[0] == 1 && c.m4_weaponSlots[0].m0_weaponPower == 25);
        EXPECT(!memcmp(c.m74_accessorySlots, (uint8_t[]){1, 0, 6}, 3));
        EXPECT(c.m2D_accessoryDefence == 50 && c.m2B_etherBonus == 5 && !c.m28_attackBonus);
        memcpy(&c, r.m10_characters[1], sizeof(c));
        EXPECT(c.m74_accessorySlots[1] == 4 && c.m74_accessorySlots[2] == 5);
    }
    /* With shops further on in the story the same choices are fitted by theirs. */
    XgHeroLoadout ahead = {.party = {{ELLY, XG_PARTY_NONE, XG_PARTY_NONE}, 40}};
    EXPECT(make(&ahead, 0, &r).m6A_weaponModifier[0] == 5);
    ahead.shops = XG_HERO_STRONGER;
    EXPECT(make(&ahead, 0, &r).m6A_weaponModifier[0] == 4);
    ahead.hand[0].place[XG_HERO_WEAPON] = XG_HERO_THING(5);
    GameStateCharacter weaker = make(&ahead, 0, &r);
    EXPECT(weaker.m6A_weaponModifier[0] == 5 && weaker.m74_accessorySlots[1] == 4 && weaker.m62_Level == 40);
    ask.party.level = 99;
    make(&ask, 0, &r); /* (what the next test compares with) */

    /* Names decide what is offered, never the bytes of a party. */
    missing = 1;
    xgHeroReadNames(&tables, NULL);
    choices(ELLY, XG_HERO_WEAPON, 0, 0, 4, (XgHeroThing[]){{2, 4}, {5, 9}, {4, 16}, {8, 16}});
    EXPECT(!xgHeroRefit(&tables, ELLY, 99, hand));
    make(&ask, 0, &same);
    EXPECT(!memcmp(&r, &same, sizeof(r)));

    /* An edited request cannot put a forbidden weapon on a hero. The
     * page can still switch heroes, keeping everything that fits. */
    XgPartyWhy why;
    ask.party.members[1] = SWORD;
    EXPECT(xgHeroMakeLoadout(&r, &tables, &ask, codes, &why) == XG_PARTY_BAD_LOADOUT && why.member == 0);
    EXPECT(xgHeroRefit(&tables, SWORD, 99, hand));
    EXPECT(hand->place[XG_HERO_WEAPON] == XG_HERO_FITTING && hand->place[XG_HERO_RING] == XG_HERO_THING(6));
    GameStateCharacter c = make(&ask, 0, &r);
    EXPECT(c.m6A_weaponModifier[0] == 7);
    hand->place[XG_HERO_HAT] = XG_HERO_THING(7);
    EXPECT(xgHeroMakeLoadout(&r, &tables, &ask, codes, NULL) == XG_PARTY_BAD_LOADOUT);
    hand->place[XG_HERO_HAT] = UINT16_MAX;
    EXPECT(xgHeroMakeLoadout(&r, &tables, &ask, codes, NULL) == XG_PARTY_BAD_LOADOUT);
    hand->place[XG_HERO_HAT] = XG_HERO_THING(1); /* no second coat */
    EXPECT(xgHeroRefit(&tables, SWORD, 99, hand) && hand->place[XG_HERO_HAT] == XG_HERO_FITTING);
    EXPECT(!xgHeroFitting(&tables, -1, 99, hand, fit) && !xgHeroFitting(&tables, SWORD, 0, hand, fit));
}

static void testGuns(void) {
    XgHeroLoadout ask = {.party = {{BILLY, XG_PARTY_NONE, XG_PARTY_NONE}, 1}, .items = XG_HERO_ITEMS_FEW};
    XgHeroHand* hand = &ask.hand[0];
    int fit[XG_HERO_PLACES];
    XgPartyRecord r;
    hand->place[XG_HERO_WEAPON] = XG_HERO_THING(21);
    hand->place[XG_HERO_ROUNDS] = XG_HERO_THING(51); /* old gun */
    hand->place[XG_HERO_SHOTGUN_ROUNDS] = XG_HERO_THING(61);
    EXPECT(xgHeroFitting(&tables, BILLY, 1, hand, fit));
    EXPECT(fit[XG_HERO_WEAPON] == 20 && fit[XG_HERO_ROUNDS] == 53 && fit[XG_HERO_SHOTGUN_ROUNDS] == 60);
    GameStateCharacter c = make(&ask, 0, &r);
    EXPECT(c.m6A_weaponModifier[0] == 21 && c.m6F_equipment[0] == 53 && c.m6F_equipment[3] == 61);
    EXPECT(c.m4_weaponSlots[0].m0_weaponPower == 20 && c.m4_weaponSlots[3].m0_weaponPower == 30);
    EXPECT(r.m2F8_ammoIds[0] == 53 && r.m2F8_ammoIds[1] == 61 && r.m358_ammoTable[3] == 100);
    EXPECT(xgHeroRefit(&tables, BILLY, 1, hand) && hand->place[XG_HERO_ROUNDS] == XG_HERO_FITTING);
    hand->place[XG_HERO_ROUNDS] = XG_HERO_THING(52);
    c = make(&ask, 0, &r);
    EXPECT(c.m6F_equipment[0] == 52);
    hand->place[XG_HERO_WEAPON] = XG_HERO_FITTING;
    c = make(&ask, 0, &r);
    EXPECT(c.m6A_weaponModifier[0] == 20 && c.m6F_equipment[0] == 50);
    ask.party.level = 99;
    EXPECT(!xgHeroRefit(&tables, BILLY, 99, hand));
    c = make(&ask, 0, &r);
    EXPECT(c.m6A_weaponModifier[0] == 21 && c.m6F_equipment[0] == 52);
    hand->place[XG_HERO_ETHER_ROUNDS_2] = XG_HERO_THING(66);
    c = make(&ask, 0, &r);
    EXPECT(c.m6F_equipment[1] == 64 && c.m6F_equipment[2] == 66);
    EXPECT(c.m4_weaponSlots[1].m0_weaponPower == 11 && c.m4_weaponSlots[2].m0_weaponPower == 13);
    hand->place[XG_HERO_ROUNDS] = XG_HERO_THING(54);
    EXPECT(xgHeroMakeLoadout(&r, &tables, &ask, codes, NULL) == XG_PARTY_BAD_LOADOUT);
    hand->place[XG_HERO_ROUNDS] = XG_HERO_THING(0);
    EXPECT(xgHeroMakeLoadout(&r, &tables, &ask, codes, NULL) == XG_PARTY_BAD_LOADOUT);
}

/* The game's own menu puts any accessory in any of the three places, and only what was changed there is by hand. */
static void wear(XgHeroLoadout* ask, int coat, int hat, int ring) {
    XgPartyRecord r;
    int before[XG_HERO_PLACES], after[XG_HERO_PLACES];
    GameStateCharacter c = make(ask, 0, &r);
    xgHeroWorn(&c, r.m3B8_gearEquip[0], before);
    memcpy(c.m74_accessorySlots, (uint8_t[]){coat, hat, ring}, 3);
    xgHeroWorn(&c, r.m3B8_gearEquip[0], after);
    xgHeroTakeWorn(&ask->hand[0], before, after);
}

static void testWorn(void) {
    static const XgHeroHand none;
    XgHeroLoadout ask = {.party = {{BART, XG_PARTY_NONE, XG_PARTY_NONE}, 1}};
    XgHeroHand* hand = &ask.hand[0];
    XgPartyRecord r;
    int fit[XG_HERO_PLACES], ids[XG_HERO_PLACES];
    GameStateCharacter c = make(&ask, 0, &r);
    EXPECT(!memcmp(c.m74_accessorySlots, (uint8_t[]){3, 0, 5}, 3));
    wear(&ask, 3, 0, 5);
    EXPECT(!memcmp(hand, &none, sizeof(none)));
    wear(&ask, 3, 6, 5); /* a ring in the hat's place: the others still follow the level */
    EXPECT(hand->place[XG_HERO_HAT] == XG_HERO_THING(6) && !hand->place[XG_HERO_CLOTHES] && !hand->place[XG_HERO_RING]);
    EXPECT(!xgHeroRefit(&tables, BART, 1, hand));
    c = make(&ask, 0, &r);
    EXPECT(!memcmp(c.m74_accessorySlots, (uint8_t[]){3, 6, 5}, 3) && c.m2B_etherBonus == 5 && c.m28_attackBonus == 9);
    wear(&ask, 0, 6, 1); /* the coat in the ring's place: it stays, whatever coat the level has */
    EXPECT(hand->place[XG_HERO_CLOTHES] == XG_HERO_THING(0) && hand->place[XG_HERO_RING] == XG_HERO_THING(1));
    for (int level = 1; level <= 99; level += 98) {
        ask.party.level = level;
        EXPECT(!xgHeroRefit(&tables, BART, level, hand));
        c = make(&ask, 0, &r);
        EXPECT(!memcmp(c.m74_accessorySlots, (uint8_t[]){0, 6, 1}, 3) && c.m2D_accessoryDefence == 50);
    }
    hand->place[XG_HERO_CLOTHES] = XG_HERO_FITTING; /* the level's coat gives way to the one by hand */
    EXPECT(!xgHeroRefit(&tables, BART, 99, hand));
    EXPECT(xgHeroFitting(&tables, BART, 99, hand, fit) && !fit[XG_HERO_CLOTHES] && fit[XG_HERO_RING] == 5);
    c = make(&ask, 0, &r);
    EXPECT(!memcmp(c.m74_accessorySlots, (uint8_t[]){0, 6, 1}, 3) && c.m2D_accessoryDefence == 50);
    hand->place[XG_HERO_CLOTHES] = XG_HERO_THING(3); /* two coats: the first counts */
    EXPECT(xgHeroRefit(&tables, BART, 99, hand) && hand->place[XG_HERO_CLOTHES] && !hand->place[XG_HERO_RING]);
    wear(&ask, 6, 6, 6); /* rings of one kind go together */
    EXPECT(!xgHeroRefit(&tables, BART, 99, hand));
    c = make(&ask, 0, &r);
    EXPECT(!memcmp(c.m74_accessorySlots, (uint8_t[]){6, 6, 6}, 3) && c.m2B_etherBonus == 15);

    /* A gun left without rounds gets fitting ones. */
    ask = (XgHeroLoadout){.party = {{BILLY, XG_PARTY_NONE, XG_PARTY_NONE}, 1}};
    c = make(&ask, 0, &r);
    xgHeroWorn(&c, r.m3B8_gearEquip[0], fit);
    EXPECT(fit[XG_HERO_WEAPON] == 20 && fit[XG_HERO_ROUNDS] == 50 && fit[XG_HERO_ETHER_ROUNDS_1] == 64 &&
           fit[XG_HERO_ETHER_ROUNDS_2] == 65 && fit[XG_HERO_SHOTGUN_ROUNDS] == 60);
    c.m6A_weaponModifier[0] = 21;
    c.m6F_equipment[0] = 0;
    c.m6F_equipment[1] = 66;
    xgHeroWorn(&c, r.m3B8_gearEquip[0], ids);
    xgHeroTakeWorn(hand, fit, ids);
    EXPECT(hand->place[XG_HERO_WEAPON] == XG_HERO_THING(21) && !hand->place[XG_HERO_ROUNDS] &&
           hand->place[XG_HERO_ETHER_ROUNDS_1] == XG_HERO_THING(66) && !hand->place[XG_HERO_ETHER_ROUNDS_2]);
    c = make(&ask, 0, &r);
    EXPECT(c.m6F_equipment[0] == 53 && c.m6F_equipment[1] == 66 && c.m6F_equipment[2] == 65);
    uint8_t gear[XG_PARTY_GEAR_EQUIP];
    for (int i = 0; i < XG_PARTY_GEAR_EQUIP; i++) gear[i] = 100 + i;
    xgHeroWorn(&c, gear, ids);
    static const int at[] = {2, 3, 8, 12, 4, 7, 9, 10, 11}; /* the save's bytes, from the frame on */
    for (int p = XG_HERO_FRAME; p < XG_HERO_PLACES; p++) EXPECT(ids[p] == 100 + at[p - XG_HERO_FRAME]);
}

static void stock(int id, int mask, int price, int power, int sold) {
    MenuGearFrame f = {.m0_gearMask = mask, .mA_price = price, .m4_hp = power * 100};
    MenuGearEngine e = {.m0_gearMask = mask, .mA_price = price, .m6_fuel = 300, .mC_output = power};
    MenuGearArmor a = {.m0_gearMask = mask, .m4_price = price, .m8_defence = power, .mA_etherDefence = 1};
    MenuGearWeapon w = {.m4_gearMask = mask, .m8_price = price, .mE_power = power};
    MenuGearAccessory p = {.m0_gearMask = mask, .m4_price = price, .mD_defence = power};
    memcpy(tables.frames[id], &f, sizeof(f));
    memcpy(tables.engines[id], &e, sizeof(e));
    memcpy(tables.armors[id], &a, sizeof(a));
    memcpy(tables.gearWeapons[id], &w, sizeof(w));
    memcpy(tables.gearParts[id], &p, sizeof(p));
    tables.soldFrames[id] = tables.soldEngines[id] = tables.soldArmors[id] = sold;
    tables.soldGearWeapons[id] = tables.soldGearParts[id] = sold;
}

static void testGearLists(void) {
    missing = 0;
    xgHeroReadNames(&tables, NULL);
    tables.haveGear = 1;
    for (int i = 0; i < XG_HERO_GEARS; i++) {
        GameStateGear g = {.m2_frame = 2, .m3_engine = 2, .m8_armor = 2, .mC_weapon = {2},
                           .m4_slotItem = {i, 41, 0, 58}, .m9_accessorySlots = {0, 2, 0}};
        memcpy(tables.game + offsetof(GameState, m978_gears) + i * sizeof(g), &g, sizeof(g));
    }
    stock(1, 0xFFFF, 900, 9, 0); /* unsold with a name */
    stock(2, 0xFFFF, 0, 2, 0);   /* given */
    stock(3, 0xFFFF, 2000, 8, 50);
    stock(4, 0xFFFF, 3000, 8, 50);
    stock(5, 1, 200, 5, 1);      /* Gear zero alone */
    stock(6, 0xFFFF, 0, 6, 1);   /* no price */
    stock(7, 0xFFFF, 100, 7, 0); /* no name */
    MenuGearFrame f = {.m0_gearMask = 1, .mA_price = 1}; /* no HP */
    memcpy(tables.frames[8], &f, sizeof(f));
    tables.soldFrames[8] = 1;
    MenuGearWeapon w = {.m4_gearMask = 1, .m8_price = 1, .mF_slotType = 5};
    memcpy(tables.gearWeapons[8], &w, sizeof(w));
    w.mF_slotType = 1;
    memcpy(tables.gearWeapons[50], &w, sizeof(w));
    tables.soldGearWeapons[8] = tables.soldGearWeapons[50] = 1;

    choices(FEI, XG_HERO_GEAR, 0, 0, 3, (XgHeroThing[]){{0, 0}, {1, 0}, {15, 0}});
    choices(SWORD, XG_HERO_GEAR, 0, 0, 2, (XgHeroThing[]){{3, 0}, {11, 0}});
    choices(2, XG_HERO_GEAR, 0, 0, 1, (XgHeroThing[]){{3, 0}});
    choices(FEI, XG_HERO_FRAME, 0, 0, 4, (XgHeroThing[]){{2, 200}, {5, 500}, {3, 800}, {4, 800}});
    choices(FEI, XG_HERO_ENGINE, 15, 0, 3, (XgHeroThing[]){{2, 2}, {3, 8}, {4, 8}});
    choices(FEI, XG_HERO_ARMOR, 0, 0, 4, (XgHeroThing[]){{2, 3}, {5, 6}, {3, 9}, {4, 9}});
    XgHeroThing want[] = {{2, 2}, {5, 5}, {3, 8}, {4, 8}, {1, 9}};
    choices(FEI, XG_HERO_GEAR_WEAPON, 0, 0, 5, want);
    for (int p = XG_HERO_PART_1; p <= XG_HERO_PART_3; p++) choices(FEI, p, 0, 1, 5, want);
    choices(ELLY, XG_HERO_PART_1, 0, 0, 0, NULL);
    choices(FEI, XG_HERO_PART_1, 100, 0, 0, NULL);
    choices(BILLY, XG_HERO_GEAR_WEAPON, 5, 0, 0, NULL);
    choices(BILLY, XG_HERO_GEAR_WEAPON, 13, 0, 0, NULL);
    for (int p = XG_HERO_FRAME; p <= XG_HERO_PART_3; p++) choices(CHU, p, 7, 0, 0, NULL);
}

static void testGearHand(void) {
    XgHeroLoadout ask = {.party = {{XG_PARTY_NONE, XG_PARTY_NONE, FEI}, 1}};
    XgHeroHand* hand = &ask.hand[2];
    int fit[XG_HERO_PLACES];
    XgPartyRecord r;
    GameStateGear g;
    hand->place[XG_HERO_GEAR] = XG_HERO_THING(0); /* a Gear, not an empty place */
    hand->place[XG_HERO_FRAME] = XG_HERO_THING(5);
    hand->place[XG_HERO_ENGINE] = XG_HERO_THING(4);
    hand->place[XG_HERO_ARMOR] = XG_HERO_THING(2);
    hand->place[XG_HERO_GEAR_WEAPON] = XG_HERO_THING(1);
    hand->place[XG_HERO_PART_1] = hand->place[XG_HERO_PART_2] = XG_HERO_THING(1);
    hand->place[XG_HERO_PART_3] = XG_HERO_THING(0);
    for (int level = 1; level <= 99; level += 98) {
        ask.party.level = level;
        EXPECT(!xgHeroRefit(&tables, FEI, level, hand));
        EXPECT(xgHeroFitting(&tables, FEI, level, hand, fit));
        EXPECT(fit[XG_HERO_GEAR] == (level == 1 ? 0 : 15) && fit[XG_HERO_FRAME] == (level == 1 ? 5 : 3));
        GameStateCharacter c = make(&ask, 0, &r);
        memcpy(&g, r.m3B8_gearEquip[0], XG_PARTY_GEAR_EQUIP);
        EXPECT(!c.mA0_gearNum && g.m2_frame == 5 && g.m3_engine == 4 && g.m8_armor == 2 && g.mC_weapon[0] == 1);
        EXPECT(!memcmp(g.m9_accessorySlots, (uint8_t[]){1, 1, 0}, 3));
    }
    /* A Gear can be chosen before its level, using its own starting
     * equipment. The old frame cannot follow it, but the engine can. */
    ask.party.level = 1;
    hand->place[XG_HERO_GEAR] = XG_HERO_THING(15);
    EXPECT(xgHeroMakeLoadout(&r, &tables, &ask, codes, NULL) == XG_PARTY_BAD_LOADOUT);
    EXPECT(xgHeroRefit(&tables, FEI, 1, hand));
    EXPECT(hand->place[XG_HERO_FRAME] == XG_HERO_FITTING && hand->place[XG_HERO_ENGINE] == XG_HERO_THING(4));
    EXPECT(xgHeroFitting(&tables, FEI, 1, hand, fit) && fit[XG_HERO_GEAR] == 0 && fit[XG_HERO_FRAME] == 2);
    GameStateCharacter c = make(&ask, 0, &r);
    memcpy(&g, r.m3B8_gearEquip[0], XG_PARTY_GEAR_EQUIP);
    EXPECT(c.mA0_gearNum == 15 && g.m4_slotItem[0] == 15 && g.m2_frame == 2 && g.m3_engine == 4);
    for (int p = XG_HERO_FRAME; p < XG_HERO_PLACES; p++) {
        hand->place[p] = XG_HERO_THING(5); /* mask */
        EXPECT(xgHeroMakeLoadout(&r, &tables, &ask, codes, NULL) == XG_PARTY_BAD_LOADOUT);
        hand->place[p] = UINT16_MAX;
        EXPECT(xgHeroMakeLoadout(&r, &tables, &ask, codes, NULL) == XG_PARTY_BAD_LOADOUT);
        hand->place[p] = XG_HERO_FITTING;
    }
    hand->place[XG_HERO_GEAR] = XG_HERO_THING(3);
    EXPECT(xgHeroMakeLoadout(&r, &tables, &ask, codes, NULL) == XG_PARTY_BAD_LOADOUT);
    EXPECT(xgHeroRefit(&tables, FEI, 1, hand) && hand->place[XG_HERO_GEAR] == XG_HERO_FITTING);
    hand->place[XG_HERO_FRAME] = XG_HERO_THING(8);
    EXPECT(xgHeroRefit(&tables, FEI, 1, hand) && hand->place[XG_HERO_FRAME] == XG_HERO_FITTING);

    ask.party.members[2] = BILLY;
    hand->place[XG_HERO_GEAR] = XG_HERO_THING(13);
    hand->place[XG_HERO_GEAR_WEAPON] = XG_HERO_THING(1);
    hand->place[XG_HERO_ENGINE] = XG_HERO_THING(4);
    /* Its given frame fits only Gear zero. Neither replacement is on sale
     * yet. The cheapest wins, then the lower id, even with less HP. */
    tables.game[offsetof(GameState, m978_gears[13].m2_frame)] = 5;
    for (int id = 9; id <= 10; id++) {
        MenuGearFrame f = {.m0_gearMask = 1 << 13, .mA_price = 1000, .m4_hp = id * 100};
        memcpy(tables.frames[id], &f, sizeof(f));
        tables.soldFrames[id] = 50;
    }
    EXPECT(xgHeroFitting(&tables, BILLY, 1, hand, fit) && fit[XG_HERO_FRAME] == 9);
    c = make(&ask, 0, &r);
    memcpy(&g, r.m3B8_gearEquip[0], XG_PARTY_GEAR_EQUIP);
    EXPECT(c.mA0_gearNum == 13 && g.mC_weapon[0] == 2 && g.m4_slotItem[0] == 13 && g.m3_engine == 4);
    EXPECT(g.m2_frame == 9);
    EXPECT(xgHeroRefit(&tables, BILLY, 1, hand) && hand->place[XG_HERO_GEAR_WEAPON] == XG_HERO_FITTING);
    ask.party.members[2] = CHU;
    EXPECT(xgHeroRefit(&tables, CHU, 1, hand) && hand->place[XG_HERO_ENGINE] == XG_HERO_FITTING);
    c = make(&ask, 0, &r);
    EXPECT(c.mA0_gearNum == 7 && !memcmp(r.m3B8_gearEquip[0], tables.game + offsetof(GameState, m978_gears[7]),
                                        XG_PARTY_GEAR_EQUIP));
}

static void gearGun(int id, int mask, int price, int power, int type, int sold) {
    MenuGearWeapon w = {.m4_gearMask = mask, .m8_price = price, .mE_power = power, .mF_slotType = type};
    memcpy(tables.gearWeapons[id], &w, sizeof(w));
    tables.soldGearWeapons[id] = sold;
}

/* Billy's Gears change their hand gun and both kinds of rounds, as he does. */
static void testGearGuns(void) {
    enum { HIS = 1 << 5 | 1 << 13 };
    GameStateGear g = {.m2_frame = 2, .m3_engine = 2, .m8_armor = 2, .mC_weapon = {31, 0, 0, 37}, .m4_slotItem = {50, 0, 0, 57}};
    memcpy(tables.game + offsetof(GameState, m978_gears[5]), &g, sizeof(g));
    memcpy(tables.game + offsetof(GameState, m978_gears[13]), &g, sizeof(g));
    memset(tables.gearWeapons, 0, sizeof(tables.gearWeapons));
    memset(tables.soldGearWeapons, 0, sizeof(tables.soldGearWeapons));
    gearGun(1, HIS, 500, 0, 3, 1);  /* no rounds of its type */
    gearGun(4, HIS, 700, 0, 2, 0);
    gearGun(31, HIS, 0, 0, 1, 0);   /* given, like the next */
    gearGun(37, HIS, 0, 0, 7, 0);
    gearGun(50, HIS, 0, 9, 1, 0);
    gearGun(51, HIS, 10, 12, 1, 20);
    gearGun(52, HIS, 20, 15, 2, 30);
    gearGun(53, HIS, 20, 13, 2, 40);
    gearGun(54, HIS, 90, 40, 2, 0); /* found */
    gearGun(55, 1, 10, 50, 2, 1);   /* another Gear's */
    gearGun(57, HIS, 0, 20, 7, 0);
    gearGun(58, HIS, 30, 25, 7, 45);
    for (int id = 1; id < XG_HERO_GEAR_WEAPONS; id++) strcpy(tables.names[2][id], "A");
    const int gears[] = {5, 13};
    for (int i = 0; i < 2; i++) {
        choices(BILLY, XG_HERO_GEAR_WEAPON, gears[i], 0, 2, (XgHeroThing[]){{31, 0}, {4, 700}});
        choices(BILLY, XG_HERO_GEAR_ROUNDS, gears[i], 0, 5, (XgHeroThing[]){{50, 9}, {51, 12}, {53, 13}, {52, 15}, {54, 40}});
        choices(BILLY, XG_HERO_GEAR_SHOTGUN_ROUNDS, gears[i], 0, 2, (XgHeroThing[]){{57, 20}, {58, 25}});
    }
    choices(FEI, XG_HERO_GEAR_ROUNDS, 0, 0, 0, NULL);

    XgHeroLoadout ask = {.party = {{BILLY, XG_PARTY_NONE, XG_PARTY_NONE}, 1}};
    XgHeroHand* hand = &ask.hand[0];
    XgPartyRecord r;
    int fit[XG_HERO_PLACES];
    make(&ask, 0, &r);
    memcpy(&g, r.m3B8_gearEquip[0], XG_PARTY_GEAR_EQUIP);
    EXPECT(g.mC_weapon[0] == 31 && g.m4_slotItem[0] == 50 && g.mC_weapon[3] == 37 && g.m4_slotItem[3] == 57);
    hand->place[XG_HERO_GEAR_WEAPON] = XG_HERO_THING(4);
    for (int level = 1; level <= 40; level += 39) { /* rounds that the level can buy, else the weakest */
        ask.party.level = level;
        EXPECT(!xgHeroRefit(&tables, BILLY, level, hand) && xgHeroFitting(&tables, BILLY, level, hand, fit));
        EXPECT(fit[XG_HERO_GEAR_WEAPON] == 31 && fit[XG_HERO_GEAR_ROUNDS] == (level == 1 ? 53 : 52));
        make(&ask, 0, &r);
        memcpy(&g, r.m3B8_gearEquip[0], XG_PARTY_GEAR_EQUIP);
        EXPECT(g.mC_weapon[0] == 4 && g.m4_slotItem[0] == (level == 1 ? 53 : 52) && g.m4_slotItem[3] == 57);
    }
    hand->place[XG_HERO_GEAR_ROUNDS] = XG_HERO_THING(54);
    hand->place[XG_HERO_GEAR_SHOTGUN_ROUNDS] = XG_HERO_THING(58);
    make(&ask, 0, &r);
    memcpy(&g, r.m3B8_gearEquip[0], XG_PARTY_GEAR_EQUIP);
    EXPECT(g.mC_weapon[0] == 4 && g.m4_slotItem[0] == 54 && g.m4_slotItem[3] == 58);
    hand->place[XG_HERO_GEAR_WEAPON] = XG_HERO_FITTING; /* the rounds don't fit the other gun */
    EXPECT(xgHeroRefit(&tables, BILLY, 40, hand) && !hand->place[XG_HERO_GEAR_ROUNDS] &&
           hand->place[XG_HERO_GEAR_SHOTGUN_ROUNDS] == XG_HERO_THING(58));
    static const int bad[][2] = {{XG_HERO_GEAR_WEAPON, 0}, {XG_HERO_GEAR_ROUNDS, 55}, {XG_HERO_GEAR_ROUNDS, 100},
                                 {XG_HERO_GEAR_SHOTGUN_ROUNDS, 0}};
    for (int i = 0; i < 4; i++) {
        XgHeroHand keep = *hand;
        hand->place[bad[i][0]] = XG_HERO_THING(bad[i][1]);
        EXPECT(xgHeroMakeLoadout(&r, &tables, &ask, codes, NULL) == XG_PARTY_BAD_LOADOUT);
        *hand = keep;
    }
}

/* ---- The game's own menu (system/heromenu.c), the game around it made up. ---- */

static struct {
    int refused, kept, asks, returns, backs, writes, drawn;
    char setting[XG_HERO_TEXT];
} around;
GameState gameState;

const XgHeroTables* xgHeroGameTables(void) { return &tables; }
int xgPartyGameCodes(uint8_t out[XG_PARTY_CODE_TABLE]) { return memcpy(out, codes, sizeof(codes)) != NULL; }
int pcArenaMatchAvailable(const char** why) {
    if (why) *why = around.refused ? "A match is on." : NULL;
    return !around.refused && !around.kept;
}
void pcArenaLog(const char* fmt, ...) { (void)fmt; }
void stateRequestRestart(int keep, void (*entry)(void)) {
    EXPECT(keep == 1 && entry == pcHeroMenuBoot);
    around.asks++;
    around.kept = 1;
}
void stateRequestReturn(void) {
    around.returns++;
    around.kept = 0;
}
int stateKept(void) { return around.kept; }
int stateBusy(void) { return 0; }
void pcHeroMenuBoot(void) {}
int pcHeroMenuDrawn(void) { return around.drawn; }
uint32_t hwVSyncCount(void) { return 0; }
const char* settingsGet(const char* key) { return strcmp(key, "heroes") ? NULL : around.setting; }
void settingsSet(const char* key, const char* value) {
    EXPECT(!strcmp(key, "heroes"));
    snprintf(around.setting, sizeof(around.setting), "%s", value);
}
int settingsSave(void) { return ++around.writes; }
void uiHeroMenuBack(void) { around.backs++; }
void pcArenaPartyFromRecord(const XgPartyRecord* r, int allowGears) {
    EXPECT(allowGears == 1);
    memset(&gameState, 0, sizeof(gameState));
    for (int k = 0; k < r->m3_count; k++) {
        GameStateCharacter* c = &gameState.m26C_party[r->m4_members[k]];
        memcpy(c, r->m10_characters[k], sizeof(*c));
        if (c->mA0_gearNum < 20) memcpy(&gameState.m978_gears[c->mA0_gearNum], r->m3B8_gearEquip[k], XG_PARTY_GEAR_EQUIP);
    }
}

static int inBag(const u8* ids, const u8* counts, int slots, int id) {
    for (int i = 0; i < slots; i++) {
        if (ids[i] == id) return counts[i];
    }
    return 0;
}

static void open(const XgHeroLoadout* ask, int which) {
    around.asks = around.returns = around.backs = around.writes = around.drawn = 0;
    EXPECT(pcHeroMenuStart(ask, "heroes", which) && around.asks == 1 && pcHeroMenuActive() && !pcHeroMenuOpen());
    EXPECT(!pcHeroMenuStart(ask, "heroes", which) && around.asks == 1);
    EXPECT(pcHeroMenuBootMode() == 5 && pcHeroMenuHidden());
    EXPECT(pcHeroMenuStartState() && pcHeroMenuOpen() && pcHeroMenuHidden());
    around.drawn = 1;
    EXPECT(!pcHeroMenuHidden());
}

static void closed(int writes) {
    EXPECT(around.returns == 1 && !around.backs && pcHeroMenuActive() && !pcHeroMenuOpen() && around.writes == writes);
    pcHeroMenuVBlank();
    EXPECT(around.backs == 1 && !pcHeroMenuActive() && pcHeroMenuBootMode() < 0);
}

static void testMenu(void) {
    XgHeroLoadout ask = {.party = {{BILLY, BART, XG_PARTY_NONE}, 1}}, kept;
    char before[XG_HERO_TEXT];
    int chosen;
    around.refused = 1;
    EXPECT(!pcHeroMenuStart(&ask, "heroes", XG_HERO_MENU_EQUIP) && !around.asks && !pcHeroMenuActive());
    around.refused = 0;
    EXPECT(pcHeroMenuBootMode() < 0 && !pcHeroMenuStartState());

    /* The setting's level is another one, as when the heroes follow the other side. */
    ask.party.level = 40;
    xgHeroTextWrite(around.setting, &ask, 1);
    ask.party.level = 1;
    strcpy(before, around.setting);
    open(&ask, XG_HERO_MENU_EQUIP);
    XgHeroList list;
    static const struct { int member, place; } bagged[] = {{BILLY, XG_HERO_WEAPON}, {BILLY, XG_HERO_ETHER_ROUNDS_1},
        {BILLY, XG_HERO_SHOTGUN_ROUNDS}, {BART, XG_HERO_CLOTHES}, {BART, XG_HERO_HAT}, {BILLY, XG_HERO_RING}};
    for (int i = 0; i < (int)(sizeof(bagged) / sizeof(*bagged)); i++) {
        xgHeroList(&tables, bagged[i].member, bagged[i].place, 0, &list);
        EXPECT(list.count > 0);
        for (int n = 0; n < list.count; n++) {
            int id = list.things[n].id;
            EXPECT((bagged[i].place < XG_HERO_CLOTHES ? inBag(gameState.m1D9C_inventory1Ids, gameState.m1D38_inventory1Counts, 100, id)
                                                      : inBag(gameState.m1EC8_inventory2Ids, gameState.m1E00_inventory2Counts, 200, id)) == 9);
        }
    }
    EXPECT(inBag(gameState.m1D9C_inventory1Ids, gameState.m1D38_inventory1Counts, 100, 50) == 9 &&
           inBag(gameState.m1D9C_inventory1Ids, gameState.m1D38_inventory1Counts, 100, 53) == 9); /* two guns' rounds */
    pcHeroMenuClosed(); /* nothing changed */
    EXPECT(!strcmp(around.setting, before));
    closed(0);

    /* What changed is by hand, the rest and the setting's own level stay. */
    open(&ask, XG_HERO_MENU_EQUIP);
    gameState.m26C_party[BART].m74_accessorySlots[2] = 1;
    gameState.m26C_party[BILLY].m6A_weaponModifier[0] = 21;
    gameState.m26C_party[BILLY].m6F_equipment[0] = 52;
    pcHeroMenuClosed();
    closed(1);
    EXPECT(xgHeroTextRead(around.setting, &kept, &chosen) && chosen == 1 && kept.party.level == 40);
    for (int k = 0; k < 2; k++) {
        for (int p = 0; p < XG_HERO_PLACES; p++) {
            int want = k == 1 && p == XG_HERO_RING ? XG_HERO_THING(1)
                       : k == 0 && p == XG_HERO_WEAPON ? XG_HERO_THING(21) : k == 0 && p == XG_HERO_ROUNDS ? XG_HERO_THING(52) : 0;
            EXPECTF(kept.hand[k].place[p] == want, "hero %d, place %d: %d", k, p, kept.hand[k].place[p]);
        }
    }

    /* The reset by its buttons drops it, and so does a setting that has other heroes by now. */
    strcpy(before, around.setting);
    open(&kept, XG_HERO_MENU_EQUIP);
    EXPECT(gameState.m26C_party[BILLY].m6A_weaponModifier[0] == 21);
    gameState.m26C_party[BART].m74_accessorySlots[0] = 0;
    pcHeroMenuSoftReset();
    closed(0);
    EXPECT(!strcmp(around.setting, before));
    pcHeroMenuSoftReset(); /* any other reset is not its own */
    EXPECT(around.returns == 1);
    kept.party.members[0] = ELLY;
    xgHeroTextWrite(around.setting, &kept, 1);
    strcpy(before, around.setting);
    kept.party.members[0] = BILLY;
    open(&kept, XG_HERO_MENU_EQUIP);
    gameState.m26C_party[BART].m74_accessorySlots[0] = 0;
    pcHeroMenuClosed();
    closed(0);
    EXPECT(!strcmp(around.setting, before));

    /* A new Gear chosen in F1 during the equipment visit must survive an unrelated change. */
    xgHeroTextWrite(around.setting, &ask, 1);
    open(&ask, XG_HERO_MENU_EQUIP);
    gameState.m26C_party[BART].m74_accessorySlots[2] = 1;
    XgHeroLoadout newer = ask;
    newer.hand[0].place[XG_HERO_GEAR] = XG_HERO_THING(13);
    newer.hand[1].place[XG_HERO_RING] = XG_HERO_THING(0); /* the menu closes last */
    EXPECT(!xgHeroRefit(&tables, BILLY, 1, &newer.hand[0]));
    xgHeroTextWrite(around.setting, &newer, 1);
    pcHeroMenuClosed();
    closed(1);
    EXPECT(xgHeroTextRead(around.setting, &kept, &chosen));
    EXPECT(kept.hand[1].place[XG_HERO_RING] == XG_HERO_THING(1));
    EXPECT(kept.hand[0].place[XG_HERO_GEAR] == XG_HERO_THING(13));

    /* A frame picked for the old Gear stays off the replacement, even when it fits both. */
    ask = (XgHeroLoadout){.party = {{FEI, XG_PARTY_NONE, XG_PARTY_NONE}, 1}};
    xgHeroTextWrite(around.setting, &ask, 1);
    open(&ask, XG_HERO_MENU_GEARS);
    EXPECT(gameState.m978_gears[0].m2_frame == 5);
    gameState.m978_gears[0].m2_frame = 3;
    newer = ask;
    newer.hand[0].place[XG_HERO_GEAR] = XG_HERO_THING(15);
    newer.hand[0].place[XG_HERO_FRAME] = XG_HERO_THING(4);
    xgHeroTextWrite(around.setting, &newer, 1);
    pcHeroMenuClosed();
    closed(1);
    EXPECT(xgHeroTextRead(around.setting, &kept, &chosen));
    EXPECT(kept.hand[0].place[XG_HERO_GEAR] == XG_HERO_THING(15) &&
           kept.hand[0].place[XG_HERO_FRAME] == XG_HERO_THING(4));

    /* The menu's level can give Fei a different Gear from the setting's. Respect choices at either level. */
    stock(17, 1 << 15, 500, 3, 50);
    for (int high = 0; high <= 1; high++) {
        ask.party.level = high ? 99 : 1;
        newer = ask;
        newer.party.level = high ? 1 : 99;
        if (!high) newer.hand[0].place[XG_HERO_FRAME] = XG_HERO_THING(17);
        xgHeroTextWrite(around.setting, &newer, 1);
        open(&ask, XG_HERO_MENU_GEARS);
        if (high) gameState.m978_gears[15].m2_frame = 17;
        else gameState.m978_gears[0].m3_engine = 4;
        pcHeroMenuClosed();
        closed(1);
        EXPECT(xgHeroTextRead(around.setting, &kept, &chosen) && kept.party.level == newer.party.level);
        EXPECT(kept.hand[0].place[XG_HERO_FRAME] == XG_HERO_THING(17));
        if (!high) EXPECT(kept.hand[0].place[XG_HERO_ENGINE] == XG_HERO_THING(4));
    }

    /* The Gear shop has what fits the Gear on its screen. */
    ask = (XgHeroLoadout){.party = {{CHU, XG_PARTY_NONE, XG_PARTY_NONE}, 1}};
    EXPECT(!pcHeroMenuGears(&ask) && !pcHeroMenuStart(&ask, "heroes", XG_HERO_MENU_GEARS));
    ask.party.members[1] = ELLY;
    EXPECT(pcHeroMenuGears(&ask));
    open(&ask, XG_HERO_MENU_GEARS);
    EXPECT(pcHeroMenuShop() && gameState.m1924_gold == 9000000);
    int gear = gameState.m26C_party[ELLY].mA0_gearNum;
    static const int kinds[] = {XG_HERO_ARMOR, XG_HERO_FRAME, XG_HERO_ENGINE};
    unsigned char ids[48], types[48];
    for (int kind = 0; kind < 3; kind++) {
        xgHeroList(&tables, ELLY, kinds[kind], gear, &list);
        EXPECT(list.count > 0 && pcHeroShopList(gear, kind, ids, types) == list.count);
        for (int i = 0; i < list.count; i++) EXPECT(ids[i] == list.things[i].id && types[i] == kind);
    }
    EXPECT(!pcHeroShopList(gear, 3, ids, types) && !pcHeroShopList(gear + 1, 0, ids, types) && !ids[0]);
    pcHeroMenuClosed();
    closed(0);
}

int main(void) {
    makeTables();
    testNames();
    testLists();
    testHand();
    testGuns();
    testWorn();
    testGearLists();
    testGearHand();
    testGearGuns();
    testMenu();
    printf("heroes_handtest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
