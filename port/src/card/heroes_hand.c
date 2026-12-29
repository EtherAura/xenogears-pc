/* The same choices for a ready-made hero's menu and party record. */
#include "heroes.h"

#include <string.h>

#include "menu/menu.h"

enum { BILLY = 4 };
enum { FIRST_ROUNDS = 50, SHOTGUN = 5 }; /* a weapon id; the first slot type past the hand guns' */

/* Visit ids in order. Insert after all ties, so the lower id goes first. */
static void add(XgHeroList* list, int id, int value) {
    int i = list->count++;
    while (i && list->things[i - 1].value > value) {
        list->things[i] = list->things[i - 1];
        i--;
    }
    list->things[i] = (XgHeroThing){id, value};
}

static int allowed(unsigned mask, int gear) {
    return gear >= 0 && gear < XG_HERO_GEARS && (mask & (1u << gear));
}

/* Billy's two Gears hold guns as he does: a hand gun and a shotgun, each with
 * its rounds. The level leaves them as such a Gear starts. */
static int holdsRounds(int gear) {
    return gear == 5 || gear == 13;
}

static MenuGearWeapon gearWeapon(const XgHeroTables* t, int id) {
    MenuGearWeapon w = {0};
    if (id > 0 && id < XG_HERO_GEAR_WEAPONS) memcpy(&w, t->gearWeapons[id], sizeof(w));
    return w;
}

static int gearGunRounds(const XgHeroTables* t, int gear, int gun, int level);

/* xgHeroGearOffer, and what it leaves out: the hand gun of these Gears and
 * all rounds. gun: the hand gun that rounds are for, 0 for any. */
static int offerGear(const XgHeroTables* t, int gear, int gun, int place, int id, int* value) {
    int rounds = place == XG_HERO_GEAR_ROUNDS || place == XG_HERO_GEAR_SHOTGUN_ROUNDS;
    if (!holdsRounds(gear) || (!rounds && place != XG_HERO_GEAR_WEAPON)) {
        return rounds ? XG_HERO_FORBIDDEN : xgHeroGearOffer(t, gear, place, id, value);
    }
    MenuGearWeapon w = gearWeapon(t, id);
    if (!(w.m4_gearMask & (1u << gear))) return XG_HERO_FORBIDDEN;
    if (rounds != (id >= FIRST_ROUNDS) || (!rounds && !gearGunRounds(t, gear, id, XG_HERO_EVERYTHING))) return XG_HERO_STALE;
    uint8_t start[XG_PARTY_GEAR_EQUIP];
    memcpy(start, t->game + offsetof(GameState, m978_gears) + gear * sizeof(GameStateGear), sizeof(start));
    if (place == XG_HERO_GEAR_SHOTGUN_ROUNDS) gun = start[offsetof(GameStateGear, mC_weapon[3])];
    if (rounds && gun ? w.mF_slotType != gearWeapon(t, gun).mF_slotType : w.mF_slotType >= SHOTGUN) return XG_HERO_STALE;
    *value = rounds ? w.mE_power : w.m8_price;
    if (id == *xgHeroSlot(NULL, start, place) || (w.m8_price && t->soldGearWeapons[id])) return XG_HERO_REAL;
    return w.m8_price ? XG_HERO_UNSOLD : XG_HERO_STALE;
}

/* The strongest that the level's shops sell, or else the weakest there are. */
static int gearGunRounds(const XgHeroTables* t, int gear, int gun, int level) {
    int best = 0, power = -1, weakest = 0, least = 0, value;
    for (int id = FIRST_ROUNDS; id < XG_HERO_GEAR_WEAPONS; id++) {
        if (offerGear(t, gear, gun, XG_HERO_GEAR_ROUNDS, id, &value) <= 0) continue;
        int sold = level == XG_HERO_EVERYTHING || (t->soldGearWeapons[id] && t->soldGearWeapons[id] <= level);
        if (sold && value > power) best = id, power = value;
        if (!weakest || value < least) weakest = id, least = value;
    }
    return best ? best : weakest;
}

int xgHeroThingCount(int place) {
    static const int sizes[XG_HERO_PLACES] = {
        XG_HERO_WEAPONS, XG_HERO_WEAPONS, XG_HERO_WEAPONS, XG_HERO_WEAPONS, XG_HERO_WEAPONS,
        XG_HERO_ACCESSORIES, XG_HERO_ACCESSORIES, XG_HERO_ACCESSORIES,
        XG_HERO_GEARS, XG_HERO_FRAMES, XG_HERO_ENGINES, XG_HERO_ARMORS,
        XG_HERO_GEAR_WEAPONS, XG_HERO_GEAR_WEAPONS, XG_HERO_GEAR_WEAPONS,
        XG_HERO_GEAR_PARTS, XG_HERO_GEAR_PARTS, XG_HERO_GEAR_PARTS,
    };
    return (unsigned)place < XG_HERO_PLACES ? sizes[place] : 0;
}

uint8_t* xgHeroSlot(GameStateCharacter* c, uint8_t* gear, int place) {
    static const uint8_t slots[XG_HERO_PLACES] = {
        offsetof(GameStateCharacter, m6A_weaponModifier[0]), offsetof(GameStateCharacter, m6F_equipment[0]),
        offsetof(GameStateCharacter, m6F_equipment[1]), offsetof(GameStateCharacter, m6F_equipment[2]),
        offsetof(GameStateCharacter, m6F_equipment[3]), offsetof(GameStateCharacter, m74_accessorySlots[0]),
        offsetof(GameStateCharacter, m74_accessorySlots[1]), offsetof(GameStateCharacter, m74_accessorySlots[2]),
        offsetof(GameStateCharacter, mA0_gearNum),
        offsetof(GameStateGear, m2_frame), offsetof(GameStateGear, m3_engine), offsetof(GameStateGear, m8_armor),
        offsetof(GameStateGear, mC_weapon[0]), offsetof(GameStateGear, m4_slotItem[0]),
        offsetof(GameStateGear, m4_slotItem[3]), offsetof(GameStateGear, m9_accessorySlots[0]),
        offsetof(GameStateGear, m9_accessorySlots[1]), offsetof(GameStateGear, m9_accessorySlots[2]),
    };
    return (place < XG_HERO_FRAME ? (uint8_t*)c : gear) + slots[place];
}

void xgHeroWorn(const GameStateCharacter* c, const uint8_t gear[XG_PARTY_GEAR_EQUIP], int ids[XG_HERO_PLACES]) {
    GameStateCharacter character = *c;
    uint8_t parts[XG_PARTY_GEAR_EQUIP];
    memcpy(parts, gear, sizeof(parts));
    for (int p = 0; p < XG_HERO_PLACES; p++) ids[p] = *xgHeroSlot(&character, parts, p);
}

void xgHeroTakeWorn(XgHeroHand* hand, const int before[XG_HERO_PLACES], const int after[XG_HERO_PLACES]) {
    for (int p = 0; p < XG_HERO_PLACES; p++) {
        if (after[p] == before[p]) continue;
        int rounds = (p >= XG_HERO_ROUNDS && p <= XG_HERO_SHOTGUN_ROUNDS) || p == XG_HERO_GEAR_ROUNDS ||
                     p == XG_HERO_GEAR_SHOTGUN_ROUNDS;
        hand->place[p] = rounds && !after[p] ? XG_HERO_FITTING : XG_HERO_THING(after[p]);
    }
}

void xgHeroList(const XgHeroTables* t, int member, int place, int owner, XgHeroList* list) {
    list->count = list->empty = 0;
    GameStateCharacter start;
    if (place < 0 || place >= XG_HERO_PLACES || !xgHeroStart(t, member, &start)) return;
    int value, limit = xgHeroThingCount(place);
    if (place >= XG_HERO_GEAR) {
        if (!t->haveGear) return;
        unsigned gears = xgHeroGears(member, start.mA0_gearNum);
        if (place == XG_HERO_GEAR) {
            for (int g = 0; g < XG_HERO_GEARS; g++) {
                if (allowed(gears, g)) add(list, g, 0);
            }
            return;
        }
        if (!allowed(gears, owner)) return;
        list->empty = xgHeroGearOffer(t, owner, place, 0, &value) == XG_HERO_REAL;
    } else {
        if (!t->haveEquipment) return;
        if (place == XG_HERO_ROUNDS && xgHeroOffer(t, &start, XG_HERO_WEAPON, 0, owner, &value) <= 0) return;
        list->empty = place >= XG_HERO_CLOTHES;
    }
    for (int id = 1; id < limit; id++) {
        int offer = place >= XG_HERO_FRAME ? offerGear(t, owner, 0, place, id, &value)
                                           : xgHeroOffer(t, &start, place, owner, id, &value);
        if (offer == XG_HERO_REAL || (offer == XG_HERO_UNSOLD && *xgHeroName(t, place, id))) add(list, id, value);
    }
}

/* The page drops choices which have gone stale. At the maker, a forbidden
 * id in the request itself is an error, even if a page never offered it. */
static int choose(XgHeroHand* hand, int place, int offer, int strict) {
    if (offer == XG_HERO_FORBIDDEN && strict) return 0;
    if (offer <= 0) hand->place[place] = XG_HERO_FITTING;
    return 1;
}

/* An accessory may be in any of its three places, but not beside another of
 * its kind that was put in an earlier one by hand. */
static int offerAccessory(const XgHeroTables* t, GameStateCharacter* c, const GameStateCharacter* start,
                          const XgHeroHand* hand, int place, int id) {
    int value, offer = XG_HERO_STALE;
    for (int p = XG_HERO_CLOTHES; p <= XG_HERO_RING && offer == XG_HERO_STALE; p++) {
        offer = xgHeroOffer(t, start, p, 0, id, &value);
    }
    for (int p = XG_HERO_CLOTHES; p < place && offer > 0; p++) {
        if (hand->place[p] && xgHeroSameKind(t, id, *xgHeroSlot(c, NULL, p))) offer = XG_HERO_STALE;
    }
    return offer;
}

/* The weapon comes first, so that a change of gun fits its own rounds. What
 * the level chose gives way to an accessory of its kind in another place. */
static int dress(const XgHeroTables* t, GameStateCharacter* c, int level, XgHeroHand* hand, int* fitting, int strict) {
    int member = c->m56_battleCommandLoadout;
    GameStateCharacter start;
    if (!xgHeroStart(t, member, &start)) return 0;
    int changed = 0;
    for (int p = 0; p < XG_HERO_GEAR; p++) {
        uint8_t* slot = xgHeroSlot(c, NULL, p);
        if (fitting && (member == BILLY || p == XG_HERO_WEAPON || p >= XG_HERO_CLOTHES)) fitting[p] = *slot;
        if (hand->place[p] == XG_HERO_FITTING) continue;
        int id = hand->place[p] - 1, value;
        int offer = !t->haveEquipment ? XG_HERO_FORBIDDEN
                    : p >= XG_HERO_CLOTHES ? offerAccessory(t, c, &start, hand, p, id)
                                           : xgHeroOffer(t, &start, p, c->m6A_weaponModifier[0], id, &value);
        if (!choose(hand, p, offer, strict)) return 0;
        if (offer <= 0) continue;
        *slot = id;
        if (p == XG_HERO_WEAPON && member == BILLY) c->m6F_equipment[0] = xgHeroGunRounds(t, id, level);
        changed = 1;
    }
    for (int p = XG_HERO_CLOTHES; p <= XG_HERO_RING; p++) {
        uint8_t* slot = xgHeroSlot(c, NULL, p);
        for (int q = XG_HERO_CLOTHES; q <= XG_HERO_RING && !hand->place[p]; q++) {
            if (!hand->place[q] || !xgHeroSameKind(t, *slot, *xgHeroSlot(c, NULL, q))) continue;
            *slot = 0;
            if (fitting) fitting[p] = 0;
        }
    }
    if (strict && changed) xgHeroWear(c, t);
    return 1;
}

/* Fit the chosen Gear from its own starting parts, never those of the
 * Gear it replaced. The record contains only the first sixteen bytes. */
static int apply(const XgHeroTables* t, GameStateCharacter* c, int level, XgHeroHand* hand, int* fitting, int strict,
                 uint8_t parts[XG_PARTY_GEAR_EQUIP]) {
    if (!dress(t, c, level, hand, fitting, strict)) return XG_PARTY_BAD_LOADOUT;
    int member = c->m56_battleCommandLoadout, first = c->mA0_gearNum;
    int gear = xgHeroGear(t, member, first, level, parts);
    if (gear < 0) return XG_PARTY_BAD_SAVE;
    if (fitting) fitting[XG_HERO_GEAR] = gear;
    if (hand->place[XG_HERO_GEAR]) {
        int id = hand->place[XG_HERO_GEAR] - 1;
        int ok = t->haveGear && allowed(xgHeroGears(member, first), id);
        if (!choose(hand, XG_HERO_GEAR, ok ? XG_HERO_REAL : XG_HERO_FORBIDDEN, strict)) return XG_PARTY_BAD_LOADOUT;
        if (ok && id != gear) {
            gear = xgHeroGearParts(t, id, level, parts);
            if (gear < 0) return XG_PARTY_BAD_SAVE;
        }
    }
    c->mA0_gearNum = gear;
    for (int p = XG_HERO_FRAME; p < XG_HERO_PLACES; p++) {
        uint8_t* slot = xgHeroSlot(c, parts, p);
        if (fitting) fitting[p] = *slot;
        if (hand->place[p] == XG_HERO_FITTING) continue;
        int id = hand->place[p] - 1, value;
        int gun = *xgHeroSlot(c, parts, XG_HERO_GEAR_WEAPON);
        int offer = t->haveGear ? offerGear(t, gear, gun, p, id, &value) : XG_HERO_FORBIDDEN;
        if (!choose(hand, p, offer, strict)) return XG_PARTY_BAD_LOADOUT;
        if (offer <= 0) continue;
        *slot = id;
        if (p == XG_HERO_GEAR_WEAPON && holdsRounds(gear)) {
            *xgHeroSlot(c, parts, XG_HERO_GEAR_ROUNDS) = gearGunRounds(t, gear, id, level);
        }
    }
    return XG_PARTY_OK;
}

int xgHeroFitting(const XgHeroTables* t, int member, int level, const XgHeroHand* hand, int ids[XG_HERO_PLACES]) {
    GameStateCharacter c;
    uint8_t parts[XG_PARTY_GEAR_EQUIP];
    memset(ids, 0, XG_HERO_PLACES * sizeof(*ids));
    if (!xgHeroDress(t, member, level, &c)) return 0;
    XgHeroHand copy = *hand;
    return apply(t, &c, level, &copy, ids, 0, parts) == XG_PARTY_OK;
}

int xgHeroRefit(const XgHeroTables* t, int member, int level, XgHeroHand* hand) {
    GameStateCharacter c;
    uint8_t parts[XG_PARTY_GEAR_EQUIP];
    if (!xgHeroDress(t, member, level, &c)) return 0;
    XgHeroHand copy = *hand;
    if (apply(t, &c, level, &copy, NULL, 0, parts) != XG_PARTY_OK || !memcmp(copy.place, hand->place, sizeof(copy.place))) return 0;
    *hand = copy;
    return 1;
}

void xgHeroRefitParty(const XgHeroTables* t, XgHeroLoadout* loadout) {
    for (int k = 0; k < XG_PARTY_MEMBERS; k++) {
        const int member = loadout->party.members[k];
        if (member == XG_PARTY_NONE) continue;
        xgHeroRefit(t, member, xgHeroShopLevel(xgHeroLevelOf(loadout, k), loadout->shops), &loadout->hand[k]);
    }
}

int xgHeroApplyHand(const XgHeroTables* t, GameStateCharacter* c, int level, const XgHeroHand* hand,
                    uint8_t parts[XG_PARTY_GEAR_EQUIP]) {
    XgHeroHand copy = *hand;
    return apply(t, c, level, &copy, NULL, 1, parts);
}
