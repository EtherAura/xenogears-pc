/* Ready-made heroes (card/heroes.h) from the real disc images: the tables and the name codes as the game's build
 * reads them (heroes_game.c, party_game.c), and the real maker on them.
 *   heroesdisctest <disc 1> <disc 2> [<a disc of the other release>]
 * The first two are the discs of this build's release. Check the numbers and equipment the heroes come out with.
 * heroestest holds the maker against the game's own level-ups. */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "common.h"
#include "main/game_state.h"
#include "menu/menu.h"
#include "card/heroes.h"
#include "card/party.h"
#include "card/savecheck.h"
#include "card/saves.h"
#include "system/gametext.h"

int cardBusy(int slot) { (void)slot; return 0; } /* image.c's: no game here */
/* mcs.c's import check asks for the disc's tables (card/savecheck.h): none here. */
int cardSaveGameTables(CardSaveTables* out) {
    memset(out, 0, sizeof(*out));
    return 0;
}

/* The running game's images and disc: system/gametext.c's, which much of the game stands behind. */
static GtImage* running[2];
static int runningDisc = 1;
int gtCurrentDisc(void) { return runningDisc; }
GtImage* gtRetailImage(int disc) { return disc == 1 || disc == 2 ? running[disc - 1] : NULL; }

static int checks, failures;
static int nowId = -1, nowLevel;
#define CHECK_CONTEXT ((void)(nowId < 0 || fprintf(stderr, "hero %d at level %d: ", nowId, nowLevel)))
#include "test/check.h"

enum { HEROES = 11, LEVELS = 99 };
enum { FEI = 0, ELLY = 1, BILLY = 4, CHU_CHU = 7, FEI_LEVEL = 50, FEI_HP = 392, FEI_EP = 55 };

/* What one disc of the release gives. */
typedef struct {
    const char* path;
    XgHeroTables tables;
    uint8_t codes[XG_PARTY_CODE_TABLE];
} Disc;
static Disc discs[2];

static int readDisc(Disc* d, const char* path) {
    d->path = path;
    CHECK(xgPartyImageCodes(path, d->codes) == 1);
    const XgHeroTables* t = xgHeroImageTables(path);
    CHECK(t != NULL && t->ready && t->haveEquipment && t->haveGear);
    d->tables = *t; /* (the next image's take its place) */
    return 0;
}

static int make(XgPartyRecord* out, const XgHeroTables* t, const uint8_t* codes, int id, int level) {
    XgHeroAsk ask = {{id, XG_PARTY_NONE, XG_PARTY_NONE}, level};
    XgPartyWhy why = {0};
    int reason = xgHeroMake(out, t, &ask, codes, &why);
    EXPECTF(reason == XG_PARTY_OK, "%s", why.text);
    return reason == XG_PARTY_OK;
}

static GameStateCharacter character(const XgPartyRecord* r) {
    GameStateCharacter c;
    memcpy(&c, r->m10_characters[0], sizeof(c));
    return c;
}

/* ---- the checks ---- */

static int feiHp, feiEp; /* what he came out at */

static void testFei(void) {
    XgPartyRecord r;
    nowId = FEI, nowLevel = FEI_LEVEL;
    if (!make(&r, &discs[0].tables, discs[0].codes, FEI, FEI_LEVEL)) return;
    GameStateCharacter c = character(&r);
    feiHp = c.m4E_MaxHP, feiEp = c.m52_MaxMP;
    EXPECTF(feiHp == FEI_HP, "max HP %d, not %d", feiHp, FEI_HP);
    EXPECTF(feiEp == FEI_EP, "max EP %d, not %d", feiEp, FEI_EP);
    EXPECTF(c.m4C_HP == feiHp && c.m50_MP == feiEp, "HP %d, EP %d", c.m4C_HP, c.m50_MP);
}

/* What may only rise with the level. */
enum { NUMBERS = 10 };
static void numbersOf(const XgPartyRecord* r, int v[NUMBERS]) {
    GameStateCharacter c = character(r);
    const int all[NUMBERS] = {c.m4E_MaxHP,
                              c.m52_MaxMP,
                              c.m58_attack,
                              c.m59_defence,
                              c.m5E_hitPercentage,
                              c.m5F_evadePercentage,
                              c.m5B_ether,
                              c.m5C_etherDefence,
                              c.m3C_experience,
                              r->m1FC_abilities[0][offsetof(GameStateSize20, m17_energyPerTurn)]};
    memcpy(v, all, sizeof(all));
}

typedef struct {
    int clothes, hat, weapon, shotgun;
    int gear, hp, output, armor, plain, gearPower; /* armor with its Ether armor, and without */
} Equipment;

/* Results of outfitting a hero, common to both releases. */
static void checkExamples(const GameStateCharacter* c, Equipment e) {
    static const struct {
        int level;
        int clothes, hat, gear, hp, output, armor; /* Fei */
        int weapon, gearPower;                    /* Elly */
        int gun, hand, shot;                      /* Billy */
    } cases[] = {
        {1,   2,  1,  0,  1800,  4,   30,  4,  2, 31, 50, 57},
        {28, 10,  6,  0,  3000,  9,   90,  6,  2, 31, 50, 57},
        {50, 40, 10,  0,  8700, 28,  400, 14, 24, 32, 54, 58},
        {60, 52, 20,  0, 14800, 40,  500, 22, 80, 32, 54, 58},
        {67, 64, 28,  1, 21200, 55,  850, 22, 80, 34, 61, 59},
        {75, 90, 45, 15, 30400, 70, 1000, 26, 80, 33, 56, 60},
        {90, 90, 45, 15, 30400, 70, 1000, 26, 80, 33, 56, 60},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        if (nowLevel != cases[i].level) continue;
        if (nowId == FEI) {
            EXPECTF(e.clothes == cases[i].clothes && e.hat == cases[i].hat, "clothes %d, hat %d", e.clothes, e.hat);
            EXPECTF(e.gear == cases[i].gear && e.hp == cases[i].hp && e.output == cases[i].output &&
                    e.armor == cases[i].armor, "Gear %d, HP %d, output %d, armor %d", e.gear, e.hp, e.output, e.armor);
        } else if (nowId == ELLY) {
            EXPECTF(e.weapon == cases[i].weapon && e.gearPower == cases[i].gearPower, "power %d, Gear power %d",
                    e.weapon, e.gearPower);
        } else if (nowId == BILLY) {
            EXPECTF(c->m6A_weaponModifier[0] == cases[i].gun && c->m6F_equipment[0] == cases[i].hand &&
                    c->m6F_equipment[3] == cases[i].shot, "gun %d, rounds %d and %d", c->m6A_weaponModifier[0],
                    c->m6F_equipment[0], c->m6F_equipment[3]);
        }
    }
}

/* Read the chosen entries directly, independently of the maker's predicates. */
static int gearWeapon(const XgHeroTables* t, int gear, int id) {
    if (!id) return 0;
    EXPECT(id < XG_HERO_GEAR_WEAPONS);
    if (id >= XG_HERO_GEAR_WEAPONS) return 0;
    MenuGearWeapon w;
    memcpy(&w, t->gearWeapons[id], sizeof(w));
    EXPECTF(w.m4_gearMask & (1u << gear), "Gear %d, weapon or round %d", gear, id);
    return w.mE_power;
}

static void checkEquipment(const XgHeroTables* t, const GameStateCharacter* c, const uint8_t* parts, Equipment* last) {
    Equipment e = {.gear = c->mA0_gearNum, .weapon = c->m4_weaponSlots[0].m0_weaponPower};
    if (nowId == BILLY) e.shotgun = c->m4_weaponSlots[3].m0_weaponPower;
    for (int i = 0; i < 3; i++) {
        int id = c->m74_accessorySlots[i];
        if (!id) continue;
        EXPECT(id < XG_HERO_ACCESSORIES);
        if (id >= XG_HERO_ACCESSORIES) continue;
        MenuAccessoryStats a;
        memcpy(&a, t->accessories[id], sizeof(a));
        EXPECT(a.m0_equipMask & (1u << nowId));
        if (i == 0) e.clothes = a.m8_defence;
        if (i == 1) e.hat = a.m8_defence;
    }
    EXPECT(e.clothes >= last->clothes && e.hat >= last->hat);
    EXPECT(e.weapon >= last->weapon && e.shotgun >= last->shotgun);

    GameStateGear g;
    memcpy(&g, parts, XG_PARTY_GEAR_EQUIP);
    int valid = e.gear < 20 && g.m2_frame < XG_HERO_FRAMES && g.m3_engine < XG_HERO_ENGINES &&
                g.m8_armor < XG_HERO_ARMORS;
    EXPECT(valid);
    if (!valid) return;
    unsigned mask = 1u << e.gear;
    MenuGearFrame frame;
    MenuGearEngine engine;
    MenuGearArmor armor;
    memcpy(&frame, t->frames[g.m2_frame], sizeof(frame));
    memcpy(&engine, t->engines[g.m3_engine], sizeof(engine));
    memcpy(&armor, t->armors[g.m8_armor], sizeof(armor));
    EXPECT(frame.m4_hp > 0 && (frame.m0_gearMask & mask));
    EXPECT(engine.m0_gearMask & mask);
    EXPECT(armor.m0_gearMask & mask);
    for (int i = 0; i < 3; i++) {
        int id = g.m9_accessorySlots[i];
        if (!id) continue;
        EXPECT(id < XG_HERO_GEAR_PARTS);
        if (id >= XG_HERO_GEAR_PARTS) continue;
        MenuGearAccessory a;
        memcpy(&a, t->gearParts[id], sizeof(a));
        EXPECT(a.m0_gearMask & mask);
    }
    e.hp = frame.m4_hp;
    e.output = engine.mC_output;
    e.armor = armor.m8_defence + armor.mA_etherDefence;
    e.plain = armor.m8_defence;
    e.gearPower = gearWeapon(t, e.gear, g.mC_weapon[0]);
    const uint8_t* own = t->game + offsetof(GameState, m978_gears) + e.gear * sizeof(GameStateGear);
    if (nowId == CHU_CHU) EXPECT(!memcmp(parts, own, XG_PARTY_GEAR_EQUIP));
    if (nowId == BILLY) {
        EXPECT(!memcmp(g.mC_weapon, own + offsetof(GameStateGear, mC_weapon), sizeof(g.mC_weapon)));
        EXPECT(!memcmp(g.m4_slotItem, own + offsetof(GameStateGear, m4_slotItem), sizeof(g.m4_slotItem)));
        for (int i = 1; i < 4; i++) gearWeapon(t, e.gear, g.mC_weapon[i]);
        /* applyGearWeaponStats reads the power from the rounds. */
        e.gearPower = gearWeapon(t, e.gear, g.m4_slotItem[0]);
        gearWeapon(t, e.gear, g.m4_slotItem[1]);
        gearWeapon(t, e.gear, g.m4_slotItem[3]);
    }
    if (last->gear == e.gear) {
        EXPECT(e.hp >= last->hp && e.plain >= last->plain);
        EXPECT(e.output >= last->output && e.gearPower >= last->gearPower);
    }
    checkExamples(c, e);
    *last = e;
}

/* A pilot can take a later Gear early. Even then, a match needs a
 * working frame. Check every Gear seen over the ordinary level range. */
static void testHandGears(const Disc* disc, int id, unsigned seen) {
    static const int levels[] = {1, 37, 55, 99};
    const XgHeroTables* t = &disc->tables;
    XgHeroList list;
    xgHeroList(t, id, XG_HERO_GEAR, 0, &list);
    for (int i = 0; i < list.count; i++) {
        int gear = list.things[i].id;
        EXPECT((unsigned)gear < XG_HERO_GEARS);
        if ((unsigned)gear >= XG_HERO_GEARS) continue;
        unsigned mask = 1u << gear;
        EXPECT(seen & mask);
        seen &= ~mask;
        XgHeroLoadout ask = {.party = {{id, XG_PARTY_NONE, XG_PARTY_NONE}, 1}};
        ask.hand[0].place[XG_HERO_GEAR] = XG_HERO_THING(gear);
        for (size_t k = 0; k < sizeof(levels) / sizeof(levels[0]); k++) {
            nowLevel = ask.party.level = levels[k];
            XgPartyRecord r;
            XgPartyWhy why = {0};
            int result = xgHeroMakeLoadout(&r, t, &ask, disc->codes, &why);
            EXPECTF(result == XG_PARTY_OK, "Gear %d: %s", gear, why.text);
            if (result != XG_PARTY_OK) continue;
            EXPECT(character(&r).mA0_gearNum == gear);
            int f = r.m3B8_gearEquip[0][offsetof(GameStateGear, m2_frame)];
            EXPECT(f < XG_HERO_FRAMES);
            if (f >= XG_HERO_FRAMES) continue;
            MenuGearFrame frame;
            memcpy(&frame, t->frames[f], sizeof(frame));
            EXPECTF(frame.m4_hp > 0 && (frame.m0_gearMask & mask), "Gear %d, frame %d", gear, f);
        }
    }
    EXPECT(seen == 0);
}

static void testEveryHero(void) {
    for (int id = 0; id < HEROES; id++) {
        unsigned seen = 0;
        int before[NUMBERS] = {0}, v[NUMBERS];
        Equipment last[2] = {{.gear = -1}, {.gear = -1}};
        for (int level = 1; level <= LEVELS; level++) {
            XgPartyRecord r, other;
            XgPartyWhy why = {0};
            nowId = id, nowLevel = level;
            if (!make(&r, &discs[0].tables, discs[0].codes, id, level)) continue;
            EXPECTF(xgPartyCheck(&r, discs[0].codes, &why) == XG_PARTY_OK, "%s", why.text);
            EXPECT(r.m3_count == 1 && r.m4_members[0] == id);
            EXPECT(r.m25C_names[0][0] != 0);
            GameStateCharacter c = character(&r);
            EXPECT(c.m62_Level == level && c.m63_Level2 == level);
            EXPECT(c.m4C_HP == c.m4E_MaxHP && c.m50_MP == c.m52_MaxMP);
            checkEquipment(&discs[0].tables, &c, r.m3B8_gearEquip[0], &last[0]);
            if (c.mA0_gearNum < XG_HERO_GEARS) seen |= 1u << c.mA0_gearNum;
            numbersOf(&r, v);
            for (int n = 0; n < NUMBERS; n++) EXPECTF(v[n] >= before[n], "number %d: %d after %d", n, v[n], before[n]);
            memcpy(before, v, sizeof(v));
            /* Equipped further on in the story they pass the check too. */
            for (int shops = XG_HERO_STRONGER; shops <= XG_HERO_BEST; shops++) {
                XgHeroLoadout ask = {.party = {{id, XG_PARTY_NONE, XG_PARTY_NONE}, level}, .items = XG_HERO_ITEMS_FEW, .shops = shops};
                EXPECTF(xgHeroMakeLoadout(&other, &discs[0].tables, &ask, discs[0].codes, &why) == XG_PARTY_OK, "%s", why.text);
            }
            /* the other disc's hero is the same one */
            if (make(&other, &discs[1].tables, discs[1].codes, id, level)) {
                EXPECT(!memcmp(&r, &other, sizeof(r)));
                c = character(&other);
                checkEquipment(&discs[1].tables, &c, other.m3B8_gearEquip[0], &last[1]);
            }
        }
        for (int d = 0; d < 2; d++) testHandGears(&discs[d], id, seen);
    }
    nowId = -1;
}

/* Tables that make Fei at level 50 as disc 1's do. */
static int good(const XgHeroTables* t) {
    XgPartyRecord want, r;
    return t != NULL && t->ready && make(&want, &discs[0].tables, discs[0].codes, FEI, FEI_LEVEL) &&
           make(&r, t, discs[0].codes, FEI, FEI_LEVEL) && !memcmp(&r, &want, sizeof(r));
}

/* Tables that make nobody: never NULL, not ready, and the maker says so. */
static int refused(const XgHeroTables* t) {
    XgHeroAsk ask = {{FEI, XG_PARTY_NONE, XG_PARTY_NONE}, FEI_LEVEL};
    XgPartyRecord r;
    return t != NULL && !t->ready && xgHeroMake(&r, t, &ask, discs[0].codes, NULL) == XG_PARTY_BAD_SAVE;
}

/* An image that gives nothing, right after one that did, and a good one after it. */
static void testRefusedImage(const char* path) {
    const char* name = path != NULL ? path : "(null)";
    uint8_t codes[XG_PARTY_CODE_TABLE];
    EXPECTF(good(xgHeroImageTables(discs[0].path)), "before %s", name);
    EXPECTF(refused(xgHeroImageTables(path)), "%s", name);
    EXPECTF(xgPartyImageCodes(path, codes) == 0, "%s", name);
    EXPECTF(good(xgHeroImageTables(discs[1].path)), "after %s", name);
    EXPECTF(xgPartyImageCodes(discs[1].path, codes) == 1, "after %s", name);
    EXPECTF(!memcmp(codes, discs[0].codes, sizeof(codes)), "after %s", name);
}

/* The running game's tables: from the disc in use, else its pair's; asked again until read, and then kept. */
static void testRunningGame(const char* otherRelease) {
    char why[256];
    uint8_t codes[XG_PARTY_CODE_TABLE];
    for (int d = 1; d <= 2; d++) { /* the only image there, and the disc in use */
        for (int now = 1; now <= 2; now++) {
            runningDisc = now;
            xgHeroImageTables(NULL); /* nothing is kept */
            EXPECT(refused(xgHeroGameTables()));
            EXPECT(xgPartyGameCodes(codes) == 0);
            running[d - 1] = gtImageOpen(discs[d - 1].path, why, sizeof(why));
            EXPECTF(good(xgHeroGameTables()), "disc %d's image, disc %d in use", d, now);
            EXPECT(xgPartyGameCodes(codes) == 1 && !memcmp(codes, discs[0].codes, sizeof(codes)));
            gtImageClose(running[d - 1]);
            running[d - 1] = NULL;
            EXPECT(good(xgHeroGameTables())); /* no image any more */
        }
    }
    runningDisc = 1;
    if (otherRelease == NULL) return;
    xgHeroImageTables(NULL);
    running[0] = gtImageOpen(otherRelease, why, sizeof(why));
    EXPECT(running[0] != NULL && refused(xgHeroGameTables()));
    gtImageClose(running[0]);
    running[0] = NULL;
}

int main(int argc, char** argv) {
    CHECK(argc == 3 || argc == 4);
    const char* otherRelease = argc == 4 ? argv[3] : NULL;
    for (int d = 0; d < 2; d++) {
        if (readDisc(&discs[d], argv[1 + d])) return 1;
    }
    testFei();
    testEveryHero();
    testRefusedImage(NULL);
    testRefusedImage("");
    testRefusedImage("no such image.cue");
    testRefusedImage(argv[0]); /* a file, and no image */
    if (otherRelease != NULL) testRefusedImage(otherRelease);
    testRunningGame(otherRelease);
    printf("heroesdisctest: %d checks, %d failed; Fei at %d: %d HP, %d EP; %s\n", checks, failures, FEI_LEVEL, feiHp, feiEp,
           otherRelease != NULL ? "3 discs" : "2 discs, no other release's");
    return failures != 0;
}
