/* A ready-made hero's Gear, with the best parts that the story's shops sell
 * by the hero's level. The choices between parts are the port's. The parts and
 * who can use them come from the disc. */
#include "heroes.h"

#include <string.h>

#include "menu/menu.h"

_Static_assert(sizeof(MenuGearFrame) == 0x18 && sizeof(MenuGearEngine) == 0x10 && sizeof(MenuGearArmor) == 0x14 &&
                   sizeof(MenuGearWeapon) == 0x14 && sizeof(MenuGearAccessory) == 0x1C,
               "Gear table entry sizes");

enum { FEI = 0, BART = 3, BILLY = 4, RICO = 5, CITAN_SWORD = 9 };
enum { REPAIR = 5, ATTACK = 10 };

/* The level of a party when the story first opens a Gear shop (field opcode EX
 * 0x5A), as in heroes_equip.c. Shop 0 is unused, and no room opens 4, 12, 13
 * and 15. */
static const uint8_t openAt[XG_HERO_GEAR_SHOPS] = {
    0,  17, 14, 18, 76, 23, 32, 34, 36, 46, /* Dazil, Balthasar, Bart's Lair, Nisan 5, Kislev 6-7, Thames, the Yggdrasil */
    54, 60, 76, 76, 70, 76, 66, 75, 73, 73, /* Shevat, Thames later, the Yggdrasil 14, the Anima Relics, Zeboim, Merkava 18-19 */
};

/* A pilot's later Gears, each from the level at which the story hands it over.
 * No room gives Elly another one, though the disc has Gear 10 for her: no
 * save has it, and it never ends its entrance, so no fight with it begins. */
static const struct {
    int pilot, level, gear;
} changes[] = {
    {FEI, 66, 1}, {CITAN_SWORD, 66, 11}, {BART, 60, 12},
    {BILLY, 66, 13}, {RICO, 66, 14}, {FEI, 74, 15},
};

unsigned xgHeroGears(int member, int first) {
    if (first < 0 || first >= XG_HERO_GEARS) return 0;
    unsigned mask = 1u << first;
    for (size_t i = 0; i < sizeof(changes) / sizeof(changes[0]); i++) {
        if (member == changes[i].pilot) mask |= 1u << changes[i].gear;
    }
    return mask;
}

static int gearAt(int id, int first, int level) {
    int gear = first;
    for (size_t i = 0; i < sizeof(changes) / sizeof(changes[0]); i++) {
        if (id == changes[i].pilot && level >= changes[i].level) gear = changes[i].gear;
    }
    return gear;
}

/* Stock is five lists of 20 ids. Keep the first level at which a shop sells a part. */
static void indexStock(uint8_t* sold, int count, const uint8_t shops[XG_HERO_GEAR_SHOPS][100], int column) {
    memset(sold, 0, count);
    for (int s = 1; s < XG_HERO_GEAR_SHOPS; s++) {
        for (int i = 0; i < 20; i++) {
            int id = shops[s][column + i];
            if (id && id < count && (!sold[id] || openAt[s] < sold[id])) sold[id] = openAt[s];
        }
    }
}

void xgHeroGearStock(XgHeroTables* t, const uint8_t shops[XG_HERO_GEAR_SHOPS][100]) {
    indexStock(t->soldFrames, XG_HERO_FRAMES, shops, 0);
    indexStock(t->soldArmors, XG_HERO_ARMORS, shops, 20);
    indexStock(t->soldEngines, XG_HERO_ENGINES, shops, 40);
    indexStock(t->soldGearWeapons, XG_HERO_GEAR_WEAPONS, shops, 60);
    indexStock(t->soldGearParts, XG_HERO_GEAR_PARTS, shops, 80);
    t->haveGear = 1;
}

static const uint8_t* startingParts(const XgHeroTables* t, int gear) {
    return t->game + offsetof(GameState, m978_gears) + gear * sizeof(GameStateGear);
}

/* Compare the same fields for the automatic choice and the menu. A part
 * given to a different Gear has no claim here, even if its mask fits.
 * from: the first level at which it can be had, 1 for the Gear's own.
 * score: what the automatic choice goes by. */
typedef struct {
    int real, fits, from, price, strength, score, fuel, type, value;
} Part;

static void offer(Part* p, int own, int sold) {
    p->real = own || (sold && p->price);
    p->from = own ? 1 : sold;
}

/* The shops of that level have it. Of everything there is, weapons and
 * accessories no shop sells count too: those can be found. */
static int canHave(const Part* p, int place, int level) {
    if (!p->fits) return 0;
    if (level == XG_HERO_EVERYTHING && place >= XG_HERO_GEAR_WEAPON && p->price) return 1;
    return p->real && p->from <= level;
}

static Part partAt(const XgHeroTables* t, int gear, int place, int id) {
    Part p = {0};
    if (!t->ready || !t->haveGear || gear < 0 || gear >= XG_HERO_GEARS || id <= 0) return p;
    const uint8_t* own = startingParts(t, gear);
    unsigned mask = 1u << gear;
    if (place == XG_HERO_FRAME && id < XG_HERO_FRAMES) {
        MenuGearFrame f;
        memcpy(&f, t->frames[id], sizeof(f));
        p.price = f.mA_price;
        p.strength = f.m4_hp;
        p.fits = (f.m0_gearMask & mask) != 0;
        offer(&p, own[offsetof(GameStateGear, m2_frame)] == id, t->soldFrames[id]);
        p.real &= f.m4_hp > 0;
    } else if (place == XG_HERO_ENGINE && id < XG_HERO_ENGINES) {
        MenuGearEngine e;
        memcpy(&e, t->engines[id], sizeof(e));
        p.price = e.mA_price;
        p.strength = e.mC_output;
        p.fuel = e.m6_fuel;
        p.fits = (e.m0_gearMask & mask) != 0;
        offer(&p, own[offsetof(GameStateGear, m3_engine)] == id, t->soldEngines[id]);
    } else if (place == XG_HERO_ARMOR && id < XG_HERO_ARMORS) {
        MenuGearArmor a;
        memcpy(&a, t->armors[id], sizeof(a));
        p.price = a.m4_price;
        p.strength = a.m8_defence + a.mA_etherDefence;
        p.score = p.strength + a.m8_defence; /* or armor falls where a shop first sells ether armor */
        p.fits = (a.m0_gearMask & mask) != 0;
        offer(&p, own[offsetof(GameStateGear, m8_armor)] == id, t->soldArmors[id]);
    } else if (place == XG_HERO_GEAR_WEAPON && id < XG_HERO_GEAR_WEAPONS) {
        MenuGearWeapon w;
        memcpy(&w, t->gearWeapons[id], sizeof(w));
        p.price = w.m8_price;
        p.strength = w.mE_power;
        p.fits = (w.m4_gearMask & mask) != 0;
        offer(&p, own[offsetof(GameStateGear, mC_weapon)] == id, t->soldGearWeapons[id]);
    } else if (place >= XG_HERO_PART_1 && place <= XG_HERO_PART_3 && id < XG_HERO_GEAR_PARTS) {
        MenuGearAccessory a;
        memcpy(&a, t->gearParts[id], sizeof(a));
        p.price = a.m4_price;
        p.strength = a.mD_defence;
        p.type = a.m15_type;
        p.value = a.m16_value;
        p.fits = (a.m0_gearMask & mask) != 0;
        offer(&p, memchr(own + offsetof(GameStateGear, m9_accessorySlots), id, 3) != NULL, t->soldGearParts[id]);
    }
    if (!p.score) p.score = p.strength;
    return p;
}

int xgHeroGearReal(const XgHeroTables* t, int gear, int place, int id) {
    return partAt(t, gear, place, id).real;
}

int xgHeroGearFits(const XgHeroTables* t, int gear, int place, int id) {
    return partAt(t, gear, place, id).fits;
}

/* Only weapons and accessories can also be found outside the shops.
 * The weapon table includes rounds and the fixed guns, as for people. */
int xgHeroGearOffer(const XgHeroTables* t, int gear, int place, int id, int* value) {
    if (gear == 7 || ((gear == 5 || gear == 13) && place == XG_HERO_GEAR_WEAPON)) return XG_HERO_STALE;
    if (!id && place >= XG_HERO_PART_1 && place <= XG_HERO_PART_3) return XG_HERO_REAL;
    Part p = partAt(t, gear, place, id);
    if (!p.fits) return XG_HERO_FORBIDDEN;
    if (place == XG_HERO_GEAR_WEAPON &&
        (id >= 50 || t->gearWeapons[id][offsetof(MenuGearWeapon, mF_slotType)] >= 5)) return XG_HERO_STALE;
    *value = p.strength;
    if (p.real) return XG_HERO_REAL;
    return place >= XG_HERO_GEAR_WEAPON && p.price ? XG_HERO_UNSOLD : XG_HERO_STALE;
}

int xgHeroEngineFuel(const XgHeroTables* t, int id) {
    MenuGearEngine e;
    if (!t->ready || !t->haveGear || id <= 0 || id >= XG_HERO_ENGINES) return 0;
    memcpy(&e, t->engines[id], sizeof(e));
    return e.m6_fuel;
}

/* The highest-output engines can run dry in a few turns. Compare their
 * tanks with the largest tank this Gear can have, rounding half up. */
static int minimumFuel(const XgHeroTables* t, int gear, int level) {
    int most = 0;
    for (int id = 1; id < XG_HERO_ENGINES; id++) {
        Part p = partAt(t, gear, XG_HERO_ENGINE, id);
        if (canHave(&p, XG_HERO_ENGINE, level) && p.fuel > most) most = p.fuel;
    }
    return (most + 1) / 2;
}

/* In id order only a strict improvement wins, so equal scores go to the
 * lower id. The Gear's own engine stays whatever its tank. */
static int bestPart(const XgHeroTables* t, int gear, int place, int count, int own, int level) {
    int fuel = place == XG_HERO_ENGINE ? minimumFuel(t, gear, level) : 0;
    int best = 0, score = -1;
    for (int id = 1; id < count; id++) {
        Part p = partAt(t, gear, place, id);
        if (!canHave(&p, place, level) || (id != own && p.fuel < fuel)) continue;
        if (p.score > score) {
            best = id;
            score = p.score;
        }
    }
    return best;
}

static void accessories(const XgHeroTables* t, int gear, uint8_t slots[3], int level) {
    int shield = 0, repair = 0, attack = 0;
    int defence = 0, heal = 0, boost = 0;
    for (int id = 1; id < XG_HERO_GEAR_PARTS; id++) {
        Part p = partAt(t, gear, XG_HERO_PART_1, id);
        if (!canHave(&p, XG_HERO_PART_1, level)) continue;
        if (p.strength > defence) shield = id, defence = p.strength;
        if (p.type == REPAIR && p.value > heal) repair = id, heal = p.value;
        if (p.type == ATTACK && p.value > boost) attack = id, boost = p.value;
    }
    slots[0] = shield;
    slots[1] = attack && level == XG_HERO_EVERYTHING ? attack : repair; /* two boosts add up, as real parties wear them */
    slots[2] = attack ? attack : shield;
}

static int fitGear(const XgHeroTables* t, int gear, int level, int byHand, uint8_t parts[XG_PARTY_GEAR_EQUIP]) {
    if (gear < 0 || gear >= XG_HERO_GEARS) return -1;
    GameStateGear g;
    memcpy(&g, startingParts(t, gear), XG_PARTY_GEAR_EQUIP);
    if (!t->haveGear || gear == 7) { /* the battle derives Chu-Chu's stats from her own */
        memcpy(parts, &g, XG_PARTY_GEAR_EQUIP);
        return gear;
    }

    g.m2_frame = bestPart(t, gear, XG_HERO_FRAME, XG_HERO_FRAMES, g.m2_frame, level);
    if (byHand && !g.m2_frame) {
        /* In JP, Gear 13 starts with another Gear's frame. Take the cheapest that fits, ties by id. */
        int price = UINT16_MAX + 1;
        for (int id = 1; id < XG_HERO_FRAMES; id++) {
            Part p = partAt(t, gear, XG_HERO_FRAME, id);
            if (p.real && p.fits && p.price < price) {
                g.m2_frame = id;
                price = p.price;
            }
        }
    }
    g.m3_engine = bestPart(t, gear, XG_HERO_ENGINE, XG_HERO_ENGINES, g.m3_engine, level);
    g.m8_armor = bestPart(t, gear, XG_HERO_ARMOR, XG_HERO_ARMORS, g.m8_armor, level);
    if (!g.m2_frame || !g.m3_engine || !g.m8_armor) return -1;
    if (gear == 5 || gear == 13) {
        /* Keep Billy's guns and rounds. Check all indices the battle reads. */
        if (g.mC_weapon[0] >= XG_HERO_GEAR_WEAPONS || g.m4_slotItem[0] >= XG_HERO_GEAR_WEAPONS ||
            g.m4_slotItem[1] >= XG_HERO_GEAR_WEAPONS || g.m4_slotItem[3] >= XG_HERO_GEAR_WEAPONS) return -1;
    } else {
        g.mC_weapon[0] = bestPart(t, gear, XG_HERO_GEAR_WEAPON, XG_HERO_GEAR_WEAPONS, g.mC_weapon[0], level);
    }
    accessories(t, gear, g.m9_accessorySlots, level);
    memcpy(parts, &g, XG_PARTY_GEAR_EQUIP);
    return gear;
}

int xgHeroGear(const XgHeroTables* t, int id, int first, int level, uint8_t parts[XG_PARTY_GEAR_EQUIP]) {
    int gear = t->haveGear ? gearAt(id, first, level) : first;
    return fitGear(t, gear, level, 0, parts);
}

int xgHeroGearParts(const XgHeroTables* t, int gear, int level, uint8_t parts[XG_PARTY_GEAR_EQUIP]) {
    return fitGear(t, gear, level, 1, parts);
}
