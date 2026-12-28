/* Equipment and supplies for a ready-made party. The price limits and the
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

static int limitAt(int level) {
    static const struct {
        int level, price;
    } limits[] = {
        {1, 80}, {8, 150}, {18, 600}, {28, 1500}, {36, 2200},
        {43, 3000}, {50, 4500}, {58, 7000}, {66, 15000}, {75, 35000},
    };
    int price = 0;
    for (size_t i = 0; i < sizeof(limits) / sizeof(limits[0]) && level >= limits[i].level; i++) {
        price = limits[i].price;
    }
    return price;
}

/* Each shop has three lists of 30 ids and two spare bytes. Keep just the
 * union of the shops' stock, excluding empty places and ids past a table. */
void xgHeroStock(XgHeroTables* t, const uint8_t shops[XG_HERO_SHOPS][92]) {
    memset(t->soldWeapons, 0, sizeof(t->soldWeapons));
    memset(t->soldAccessories, 0, sizeof(t->soldAccessories));
    memset(t->soldItems, 0, sizeof(t->soldItems));
    for (int s = 0; s < XG_HERO_SHOPS; s++) {
        for (int i = 0; i < 30; i++) {
            int w = shops[s][i], a = shops[s][30 + i], u = shops[s][60 + i];
            if (w && w < XG_HERO_WEAPONS) t->soldWeapons[w] = 1;
            if (a && a < XG_HERO_ACCESSORIES) t->soldAccessories[a] = 1;
            if (u && u < XG_HERO_ITEMS) t->soldItems[u] = 1;
        }
    }
    t->haveEquipment = 1;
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

static int chooseAccessory(const XgHeroTables* t, const GameStateCharacter* c, int group, int ringFlag, int limit) {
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
        if (a.mE_exclusiveGroup != group || !(a.m0_equipMask & mask) || a.m2_price > limit) continue;
        if (id != own && (!t->soldAccessories[id] || !a.m2_price)) continue;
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

static int chooseWeapon(const XgHeroTables* t, int member, int own, int limit) {
    unsigned mask = 1u << member;
    int best = 0, power = -1;
    for (int id = 1; id < FIRST_ROUND; id++) {
        MenuWeaponStats w = weapon(t, id);
        if (!(w.m0_equipMask & mask) || w.m4_price > limit) continue;
        if (id != own && (!t->soldWeapons[id] || !w.m4_price)) continue;
        if (w.mC_power > power) {
            best = id;
            power = w.mC_power;
        }
    }
    if (!best && own < FIRST_ROUND && (weapon(t, own).m0_equipMask & mask)) return own;
    return best;
}

/* Rank rounds by power within one gun's slot type. There can be fewer
 * strengths than ranks. Keep the lowest id at each strength. */
typedef struct {
    int id, sold;
} Rounds;

static Rounds chooseRounds(const XgHeroTables* t, int type, int own, int level, int limit) {
    Rounds result = {0};
    uint8_t byPower[256] = {0};
    for (int id = FIRST_ROUND; id <= LAST_ROUND; id++) {
        MenuWeaponStats w = weapon(t, id);
        if (w.m6_slotType[0] != type || !(w.m0_equipMask & (1u << BILLY))) continue;
        if (t->soldWeapons[id] && w.m4_price) result.sold = 1;
        else if (id != own) continue;
        if (id == own) result.id = id; /* fallback even above the limit */
        if (w.m4_price <= limit && !byPower[w.mC_power]) byPower[w.mC_power] = id;
    }
    int rank = level < 20 ? 1 : level < 35 ? 2 : level < 50 ? 3 : 256;
    for (int power = 0; power < 256; power++) {
        if (!byPower[power]) continue;
        result.id = byPower[power];
        if (--rank == 0) break;
    }
    return result;
}

static int equipBilly(GameStateCharacter* c, const XgHeroTables* t, int limit) {
    /* The two Ether pistols, their rounds and the shotgun stay as given.
     * Bound these too, even though the battle checks only the rounds it spends. */
    for (int i = 1; i <= 3; i++) {
        if (c->m6A_weaponModifier[i] >= FIRST_ROUND) return 0;
    }
    for (int i = 1; i <= 2; i++) {
        int id = c->m6F_equipment[i];
        if (id && (id < FIRST_ROUND || id >= XG_HERO_WEAPONS)) return 0;
    }

    /* Handguns are found. A shop selling rounds for one establishes that
     * type exists, even when the gun itself never appears in stock. */
    int own = c->m6A_weaponModifier[0], gun = 0, loaded = 0, price = -1;
    for (int id = 1; id < FIRST_ROUND; id++) {
        MenuWeaponStats w = weapon(t, id);
        int type = w.m6_slotType[0];
        if (type < 1 || type > 4 || !(w.m0_equipMask & (1u << BILLY))) continue;
        if (id != own && (!w.m4_price || w.m4_price > limit)) continue;
        Rounds rounds = chooseRounds(t, type, c->m6F_equipment[0], c->m62_Level, limit);
        if (!rounds.id || (id != own && !rounds.sold)) continue;
        int cost = w.m4_price <= limit ? w.m4_price : 0;
        if (cost > price) {
            gun = id;
            loaded = rounds.id;
            price = cost;
        }
    }
    c->m6A_weaponModifier[0] = gun;
    c->m6F_equipment[0] = loaded;
    int shotgun = c->m6A_weaponModifier[3];
    int type = weapon(t, shotgun).m6_slotType[0];
    c->m6F_equipment[3] = chooseRounds(t, type, c->m6F_equipment[3], c->m62_Level, limit).id;
    return 1;
}

int xgHeroEquip(GameStateCharacter* c, const XgHeroTables* t, int preferEther) {
    int limit = limitAt(c->m62_Level);
    int member = c->m56_battleCommandLoadout;
    /* All three choices look at the starting slots, in their original order. */
    uint8_t slots[3] = {chooseAccessory(t, c, CLOTHES, 0, limit),
                        chooseAccessory(t, c, HAT, 0, limit),
                        chooseAccessory(t, c, RING, preferEther ? ETHER_RING : ATTACK_RING, limit)};
    memcpy(c->m74_accessorySlots, slots, sizeof(slots));
    if (member == BILLY) {
        if (!equipBilly(c, t, limit)) return 0;
    } else if (member == ELLY || member == BART || member == CITAN_SWORD) {
        c->m6A_weaponModifier[0] = chooseWeapon(t, member, c->m6A_weaponModifier[0], limit);
    } else {
        c->m6A_weaponModifier[0] = 0;
    }
    xgHeroWear(c, t);
    return 1;
}

/* ---- shared supplies ---- */

enum {
    AQUASOL = 1, ALPHASOL = 4, ROSESOL = 6, SIGMASOL = 9, ZETASOL = 10, PHYSIMENTSOL = 14,
    FIRST_ELEMENT = 28, LAST_ELEMENT = 31
};

static int dearest(const XgHeroTables* t, int first, int last, int limit) {
    int best = 0, price = 0;
    for (int id = first; id <= last; id++) {
        MenuUsableItem item;
        memcpy(&item, t->items[id], sizeof(item));
        if (t->soldItems[id] && item.m2_price > price && item.m2_price <= limit) {
            best = id;
            price = item.m2_price;
        }
    }
    return best;
}

void xgHeroSupply(XgPartyRecord* out, const XgHeroTables* t, int level, XgHeroItems items) {
    if (items == XG_HERO_ITEMS_NONE) return;
    int count = items == XG_HERO_ITEMS_PLENTY ? 9 : 3;
    int limit = limitAt(level);
    uint8_t kinds[8] = {dearest(t, AQUASOL, ALPHASOL, limit), dearest(t, ROSESOL, SIGMASOL, limit),
                        dearest(t, ZETASOL, ZETASOL, limit), dearest(t, PHYSIMENTSOL, PHYSIMENTSOL, limit)};
    if (limit >= 1200) {
        for (int id = FIRST_ELEMENT; id <= LAST_ELEMENT; id++) kinds[4 + id - FIRST_ELEMENT] = dearest(t, id, id, limit);
    }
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
