/* Equipment and supplies for a ready-made party. A hero has what a party of
 * that level can have bought: the best the story's shops sell by then. The
 * choices between purchases are the port's. The effects of wearing them
 * follow setupStatusMenuForCharacter1 in src/menu/m_801E3088.c. */
#ifdef PLATFORM_PC
#include "heroes.h"

#include <string.h>

#include "menu/menu.h"

_Static_assert(sizeof(MenuUsableItem) == 0x10 && sizeof(MenuWeaponStats) == 0x10 &&
                   sizeof(MenuAccessoryStats) == 0x10, "item table entry sizes");

enum { ELLY = 1, BART = 3, BILLY = 4, CITAN_SWORD = 9 };
enum { RING = 0, CLOTHES = 1, HAT = 2 };
enum { ATTACK_RING = 0x8000, ETHER_RING = 0x1000 };
/* The battle inventory takes these weapon ids as boxes of rounds (party.c). */
enum { FIRST_ROUND = 0x32, LAST_ROUND = 0x48 };

/* The level of a party when the story first opens a shop: which rooms open it
 * comes from their scripts (field opcode EX 0x59), the levels from played
 * games. No room opens 16, 17, 20-25, 29 and 33. Shop 17 sells the rounds of
 * a gun found at about 48; when the whole world is open (75) a hero has the
 * best of all the others. */
static const uint8_t openAt[XG_HERO_SHOPS] = {
    75, 1,  8,  8,  18, 18, 25, 25, 20, 20, /* Lahan, Dazil 2-3, Bledavik 4-5, Nisan 6-7, the Yggdrasil 8-9 */
    32, 32, 32, 32, 40, 40, 75, 48, 54, 54, /* Nortune 10-13, Thames 14-15, Shevat 18-19 */
    75, 75, 75, 75, 75, 75, 64, 70, 70, 75, /* Solaris 26, the Yggdrasil 27-28 */
    68, 68, 73, 75, 18, 64, 75, 75, 75, 75, /* the Anima Relics 30-31, Zeboim 32, Bledavik 34, Solaris 35 */
};

static void stock(uint8_t* sold, int count, const uint8_t ids[30], int level) {
    for (int i = 0; i < 30; i++) {
        int id = ids[i];
        if (id && id < count && (!sold[id] || level < sold[id])) sold[id] = level;
    }
}

/* Each shop has three lists of 30 ids and two spare bytes. Keep the first
 * level at which anybody sells a thing, leaving out empty places and ids past
 * a table. */
void xgHeroStock(XgHeroTables* t, const uint8_t shops[XG_HERO_SHOPS][92]) {
    memset(t->soldWeapons, 0, sizeof(t->soldWeapons));
    memset(t->soldAccessories, 0, sizeof(t->soldAccessories));
    memset(t->soldItems, 0, sizeof(t->soldItems));
    for (int s = 0; s < XG_HERO_SHOPS; s++) {
        stock(t->soldWeapons, XG_HERO_WEAPONS, shops[s], openAt[s]);
        stock(t->soldAccessories, XG_HERO_ACCESSORIES, shops[s] + 30, openAt[s]);
        stock(t->soldItems, XG_HERO_ITEMS, shops[s] + 60, openAt[s]);
    }
    t->haveEquipment = 1;
}

/* What can only be found counts for the best there is. The callers ask for a price: a thing without one is not to be had. */
static int onSale(const uint8_t* sold, int id, int level) {
    return level == XG_HERO_EVERYTHING || (sold[id] && sold[id] <= level);
}

static MenuWeaponStats weapon(const XgHeroTables* t, unsigned id) {
    MenuWeaponStats w = {0};
    if (id < XG_HERO_WEAPONS) memcpy(&w, t->weapons[id], sizeof(w));
    return w;
}

static MenuAccessoryStats accessory(const XgHeroTables* t, unsigned id) {
    MenuAccessoryStats a = {0};
    if (id < XG_HERO_ACCESSORIES) memcpy(&a, t->accessories[id], sizeof(a));
    return a;
}

/* ---- the menu's calculation, on this record alone ---- */

void xgHeroWear(GameStateCharacter* c, const XgHeroTables* t) {
    /* In descending flag order, 0x8000 down to 0x0100. */
    uint8_t* bonus[] = {&c->m28_attackBonus, &c->m29_defenceBonus, &c->m2A_agilityBonus, &c->m2B_etherBonus,
                        &c->m2C_etherDefenceBonus, &c->m2E_hitBonus, &c->m2F_evadeBonus, &c->m2D_accessoryDefence};
    for (int b = 0; b < 8; b++) *bonus[b] = 0;
    c->m30_maxHpBonus = c->m31_maxMpBonus = c->mA1_deathblowLearnBonus = 0;
    c->m32_accessoryFlags = 0;
    c->m7C_statusFlags[1] = c->m7C_statusFlags[3] = 0;
    c->m84_statusFlags2[1] = c->m84_statusFlags2[3] = c->m84_statusFlags2[5] = 0;
    for (int i = 0; i < 3; i++) {
        MenuAccessoryStats a = accessory(t, c->m74_accessorySlots[i]);
        c->m2D_accessoryDefence += a.m8_defence;
        switch (a.m9_type) {
        case 1: c->m7C_statusFlags[1] |= a.mA_value; break;
        case 2: c->m7C_statusFlags[3] |= a.mA_value; break;
        case 3: c->m84_statusFlags2[1] |= a.mA_value; break;
        case 4: c->m84_statusFlags2[3] |= a.mA_value; break;
        case 5: c->m32_accessoryFlags |= a.mA_value; break;
        case 7: c->m84_statusFlags2[5] |= a.mA_value; break;
        case 8:
        case 9: c->m30_maxHpBonus += a.mA_value; break;
        case 10: c->mA1_deathblowLearnBonus += a.mA_value; break;
        }
        for (int b = 0; b < 8; b++) {
            if (a.mC_flags & (0x8000 >> b)) *bonus[b] += (uint8_t)a.mC_flags;
        }
    }
    int billy = c->m56_battleCommandLoadout == BILLY;
    MenuWeaponStats w = weapon(t, billy ? c->m6F_equipment[0] : c->m6A_weaponModifier[0]);
    c->m4_weaponSlots[0].m0_weaponPower = w.mC_power;
    c->m0_weaponStatusMask = w.m8_statusMask;
    c->m2_weaponStatusChance = w.mA_statusChance;
    c->m3_weaponStatusType = w.mB_statusType;
    if (billy) {
        /* Always refresh both pistols, independent of the local fixes setting.
         * The shotgun's status bytes sit at the end of the preceding slot. */
        c->m4_weaponSlots[1].m0_weaponPower = weapon(t, c->m6F_equipment[1]).mC_power;
        c->m4_weaponSlots[2].m0_weaponPower = weapon(t, c->m6F_equipment[2]).mC_power;
        w = weapon(t, c->m6F_equipment[3]);
        c->m4_weaponSlots[3].m0_weaponPower = w.mC_power;
        c->m4_weaponSlots[2].m4_nextWeaponStatusMask = w.m8_statusMask;
        c->m4_weaponSlots[2].m6_nextWeaponStatusChance = w.mA_statusChance;
        c->m4_weaponSlots[2].m7_nextWeaponStatusType = w.mB_statusType;
    }
    if (c->m3_weaponStatusType == 100) c->m84_statusFlags2[5] |= c->m0_weaponStatusMask;
}

/* ---- what to wear ---- */

static int accessoryValue(MenuAccessoryStats a) {
    return a.mE_exclusiveGroup == RING ? (uint8_t)a.mC_flags : a.m8_defence;
}

static int chooseAccessory(const XgHeroTables* t, const GameStateCharacter* c, int level, int group, int ringFlag) {
    unsigned mask = 1u << c->m56_battleCommandLoadout;
    int own = 0;
    for (int i = 0; i < 3; i++) {
        int id = c->m74_accessorySlots[i];
        MenuAccessoryStats a = accessory(t, id);
        if (id && a.mE_exclusiveGroup == group && (a.m0_equipMask & mask)) {
            own = id;
            break;
        }
    }
    /* Scan in id order, replacing a purchase only with a strictly better one. */
    int best = 0, score = -1;
    for (int id = 1; id < XG_HERO_ACCESSORIES; id++) {
        MenuAccessoryStats a = accessory(t, id);
        if (a.mE_exclusiveGroup != group || !(a.m0_equipMask & mask)) continue;
        if (id != own && (!a.m2_price || !onSale(t->soldAccessories, id, level))) continue;
        if (group == RING && !(a.mC_flags & ringFlag)) continue;
        if (accessoryValue(a) > score) {
            best = id;
            score = accessoryValue(a);
        }
    }
    /* A ring of equal strength may change the stat it helps. A coat or hat
     * must actually improve on the character's own. */
    if (own) {
        int start = accessoryValue(accessory(t, own));
        if (score < start || (group != RING && score == start)) return own;
    }
    return best;
}

static int chooseWeapon(const XgHeroTables* t, int member, int own, int level) {
    unsigned mask = 1u << member;
    int best = 0, power = -1;
    for (int id = 1; id < FIRST_ROUND; id++) {
        MenuWeaponStats w = weapon(t, id);
        if (!(w.m0_equipMask & mask)) continue;
        if (id != own && (!w.m4_price || !onSale(t->soldWeapons, id, level))) continue;
        if (w.mC_power > power) {
            best = id;
            power = w.mC_power;
        }
    }
    return best;
}

/* The strongest rounds of one gun's slot type, the lower id on a tie. */
static int chooseRounds(const XgHeroTables* t, int type, int own, int level) {
    int best = 0, power = -1;
    for (int id = FIRST_ROUND; id <= LAST_ROUND; id++) {
        MenuWeaponStats w = weapon(t, id);
        if (w.m6_slotType[0] != type || !(w.m0_equipMask & (1u << BILLY))) continue;
        if (id != own && (!w.m4_price || !onSale(t->soldWeapons, id, level))) continue;
        if (w.mC_power > power) {
            best = id;
            power = w.mC_power;
        }
    }
    return best;
}

/* The weakest rounds that any shop sells for a gun of this type, 0 for none. */
static int weakestRounds(const XgHeroTables* t, int type) {
    int best = 0, power = 256;
    for (int id = FIRST_ROUND; id <= LAST_ROUND; id++) {
        MenuWeaponStats w = weapon(t, id);
        if (w.m6_slotType[0] != type || !(w.m0_equipMask & (1u << BILLY)) || !w.m4_price || !t->soldWeapons[id]) continue;
        if (w.mC_power < power) {
            best = id;
            power = w.mC_power;
        }
    }
    return best;
}

int xgHeroGunRounds(const XgHeroTables* t, int gun, int level) {
    int type = weapon(t, gun).m6_slotType[0];
    int own = t->game[offsetof(GameState, m26C_party[BILLY].m6F_equipment[0])];
    int rounds = chooseRounds(t, type, own, level);
    return rounds ? rounds : weakestRounds(t, type);
}

static int equipBilly(GameStateCharacter* c, const XgHeroTables* t, int level) {
    /* The two Ether pistols, their rounds and the shotgun stay as given.
     * Bound these too, even though the battle checks only the rounds it spends. */
    for (int i = 1; i <= 3; i++) {
        if (c->m6A_weaponModifier[i] >= FIRST_ROUND) return 0;
    }
    for (int i = 1; i <= 2; i++) {
        int id = c->m6F_equipment[i];
        if (id && (id < FIRST_ROUND || id >= XG_HERO_WEAPONS)) return 0;
    }

    /* Handguns are found, not sold. One counts from the level at which a shop
     * sells rounds for it, and the one that hits hardest wins. */
    int own = c->m6A_weaponModifier[0], gun = 0, loaded = 0, power = -1;
    for (int id = 1; id < FIRST_ROUND; id++) {
        MenuWeaponStats w = weapon(t, id);
        int type = w.m6_slotType[0];
        if (type < 1 || type > 4 || !(w.m0_equipMask & (1u << BILLY)) || (id != own && !w.m4_price)) continue;
        int rounds = chooseRounds(t, type, c->m6F_equipment[0], level);
        if (!rounds || (id != own && !onSale(t->soldWeapons, rounds, level))) continue;
        if (weapon(t, rounds).mC_power > power) {
            gun = id;
            loaded = rounds;
            power = weapon(t, rounds).mC_power;
        }
    }
    c->m6A_weaponModifier[0] = gun;
    c->m6F_equipment[0] = loaded;
    int shotgun = c->m6A_weaponModifier[3];
    c->m6F_equipment[3] = chooseRounds(t, weapon(t, shotgun).m6_slotType[0], c->m6F_equipment[3], level);
    return 1;
}

static int usesWeapon(int member) {
    return member == ELLY || member == BART || member == CITAN_SWORD || member == BILLY;
}

int xgHeroEquip(GameStateCharacter* c, const XgHeroTables* t, int level, int preferEther) {
    int member = c->m56_battleCommandLoadout;
    /* All three choices look at the starting slots, in their original order. */
    uint8_t slots[3] = {chooseAccessory(t, c, level, CLOTHES, 0), chooseAccessory(t, c, level, HAT, 0),
                        chooseAccessory(t, c, level, RING, preferEther ? ETHER_RING : ATTACK_RING)};
    memcpy(c->m74_accessorySlots, slots, sizeof(slots));
    if (member == BILLY) {
        if (!equipBilly(c, t, level)) return 0;
    } else if (usesWeapon(member)) {
        c->m6A_weaponModifier[0] = chooseWeapon(t, member, c->m6A_weaponModifier[0], level);
    } else {
        c->m6A_weaponModifier[0] = 0;
    }
    xgHeroWear(c, t);
    return 1;
}

/* ---- what may be chosen by hand ---- */

int xgHeroOffer(const XgHeroTables* t, const GameStateCharacter* start, int place, int owner, int id, int* value) {
    int member = start->m56_battleCommandLoadout;
    if (member > 10 || place < 0 || place >= XG_HERO_GEAR) return XG_HERO_FORBIDDEN;
    unsigned mask = 1u << member;
    int own = 0, sold, price;
    *value = 0;
    if (place >= XG_HERO_CLOTHES) {
        static const int groups[] = {CLOTHES, HAT, RING};
        if (id == 0) return XG_HERO_REAL;
        if ((unsigned)id >= XG_HERO_ACCESSORIES) return XG_HERO_FORBIDDEN;
        MenuAccessoryStats a = accessory(t, id);
        if (!(a.m0_equipMask & mask)) return XG_HERO_FORBIDDEN;
        if (a.mE_exclusiveGroup != groups[place - XG_HERO_CLOTHES]) return XG_HERO_STALE;
        for (int i = 0; i < 3; i++) {
            if (start->m74_accessorySlots[i] == id) own = 1;
        }
        price = a.m2_price;
        sold = t->soldAccessories[id];
        *value = accessoryValue(a);
    } else {
        if (id <= 0 || id > LAST_ROUND) return XG_HERO_FORBIDDEN;
        MenuWeaponStats w = weapon(t, id);
        if (!(w.m0_equipMask & mask)) return XG_HERO_FORBIDDEN;
        price = w.m4_price;
        sold = t->soldWeapons[id];
        *value = w.mC_power;
        if (place == XG_HERO_WEAPON) {
            int type = w.m6_slotType[0];
            if (!usesWeapon(member) || id >= FIRST_ROUND || type > 4) return XG_HERO_STALE;
            own = id == start->m6A_weaponModifier[0];
            if (member == BILLY) {
                if (type == 0) return XG_HERO_STALE;
                sold = weakestRounds(t, type); /* the shops sell the rounds, not the gun */
                if (!sold && !chooseRounds(t, type, start->m6F_equipment[0], 0)) return XG_HERO_STALE;
                *value = price;
            }
        } else {
            if (member != BILLY || id < FIRST_ROUND) return XG_HERO_STALE;
            int slot = place - XG_HERO_ROUNDS;
            int gun = slot == 0 ? owner : start->m6A_weaponModifier[slot];
            if (gun <= 0 || gun >= FIRST_ROUND || weapon(t, gun).m6_slotType[0] != w.m6_slotType[0]) return XG_HERO_STALE;
            own = id == start->m6F_equipment[slot];
        }
    }
    if (own || (sold && price)) return XG_HERO_REAL;
    return price ? XG_HERO_UNSOLD : XG_HERO_STALE;
}

int xgHeroSameKind(const XgHeroTables* t, int id, int other) {
    int kind = accessory(t, id).mE_exclusiveGroup;
    return id && other && kind != RING && kind == accessory(t, other).mE_exclusiveGroup;
}

/* ---- shared supplies ---- */

enum {
    AQUASOL = 1, ALPHASOL = 4, ROSESOL = 6, SIGMASOL = 9, ZETASOL = 10, PHYSIMENTSOL = 14,
    FIRST_ELEMENT = 28, LAST_ELEMENT = 31
};

static int dearest(const XgHeroTables* t, int first, int last, int level) {
    int best = 0, price = 0;
    for (int id = first; id <= last; id++) {
        MenuUsableItem item;
        memcpy(&item, t->items[id], sizeof(item));
        if (onSale(t->soldItems, id, level) && item.m2_price > price) {
            best = id;
            price = item.m2_price;
        }
    }
    return best;
}

int xgHeroSupplyKind(int id) {
    if (id >= AQUASOL && id <= ALPHASOL) return 0;
    if (id >= ROSESOL && id <= SIGMASOL) return 1;
    if (id == ZETASOL) return 2;
    if (id == PHYSIMENTSOL) return 3;
    return id >= FIRST_ELEMENT && id <= LAST_ELEMENT ? 4 + id - FIRST_ELEMENT : -1;
}

void xgHeroSupply(XgPartyRecord* out, const XgHeroTables* t, int level, XgHeroItems items) {
    if (items == XG_HERO_ITEMS_NONE) return;
    int count = items == XG_HERO_ITEMS_PLENTY ? 9 : 3;
    uint8_t kinds[8] = {dearest(t, AQUASOL, ALPHASOL, level), dearest(t, ROSESOL, SIGMASOL, level),
                        dearest(t, ZETASOL, ZETASOL, level), dearest(t, PHYSIMENTSOL, PHYSIMENTSOL, level)};
    for (int id = FIRST_ELEMENT; id <= LAST_ELEMENT; id++) kinds[4 + id - FIRST_ELEMENT] = dearest(t, id, id, level);
    int n = 0;
    for (size_t i = 0; i < sizeof(kinds); i++) {
        if (!kinds[i]) continue;
        out->m298_itemIds[n] = kinds[i];
        out->m2C8_itemCounts[n++] = count;
    }
    for (int k = 0; k < out->m3_count; k++) {
        if (out->m4_members[k] != BILLY) continue;
        const uint8_t* loaded = out->m10_characters[k] + offsetof(GameStateCharacter, m6F_equipment);
        int boxes = 0;
        for (int slot = 0; slot <= 3; slot += 3) {
            int id = loaded[slot];
            if (id < FIRST_ROUND || id > LAST_ROUND || id == out->m2F8_ammoIds[0]) continue;
            out->m2F8_ammoIds[boxes] = id;
            out->m328_ammoCounts[boxes++] = 9;
            out->m358_ammoTable[id - FIRST_ROUND] = 100;
        }
    }
}
#endif
