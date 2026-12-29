/* Ready-made heroes in the game's own menu (heromenu.h). The game's side is
 * port/src/game/main/heromenu.c. */
#include "system/heromenu.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "main/game_state.h"
#include "pc_arena.h"
#include "pc_heromenu.h"
#include "card/party.h"
#include "system/arena.h"
#include "system/env.h"
#include "system/hw.h"
#include "system/savestate.h"
#include "system/settings.h"
#include "system/stateimage.h"
#include "system/uihooks.h"

/* The request survives the restart and the kept game's return. */
enum { MENU_IDLE, MENU_ASKED, MENU_OPEN, MENU_RETURNING };
static struct {
    int phase, which;
    XgHeroLoadout heroes; /* packed: in the record's order */
    XgPartyRecord party;
    char setting[32];     /* "": nobody keeps what they wear */
    int worn[XG_PARTY_MEMBERS][XG_HERO_PLACES]; /* as the menu opened */
} H;

enum { MENU_MODE = 5 }; /* kernel.c gameModes[] */
enum { ENOUGH = 9 };    /* of each thing: three heroes can wear three */
enum { GOLD = 9000000 }; /* for the Gear shop: with what it pays for old parts still seven digits */
enum { CHU_CHU = 7 };   /* fights at a Gear's size herself: the Gear shop leaves her out */
enum { SHOP_ROWS = 48 };

int pcHeroMenuAvailable(const char** why) {
    return pcArenaMatchAvailable(why); /* no match, no online session's window, no kept game yet */
}

static int makeParty(XgPartyRecord* party) {
    uint8_t codes[XG_PARTY_CODE_TABLE];
    XgPartyWhy why;
    if (!xgPartyGameCodes(codes)) return 0;
    if (xgHeroMakeLoadout(party, xgHeroGameTables(), &H.heroes, codes, &why) == XG_PARTY_OK) return 1;
    fprintf(stderr, "heroes' menu: %s\n", why.text);
    return 0;
}

int pcHeroMenuGears(const XgHeroLoadout* heroes) {
    for (int k = 0; k < XG_PARTY_MEMBERS; k++) {
        int member = heroes->party.members[k];
        if (member != XG_PARTY_NONE && member != CHU_CHU) return 1;
    }
    return 0;
}

int pcHeroMenuStart(const XgHeroLoadout* heroes, const char* setting, int which) {
    if (H.phase != MENU_IDLE || !pcHeroMenuAvailable(NULL)) return 0;
    if (which == XG_HERO_MENU_GEARS && !pcHeroMenuGears(heroes)) return 0;
    H.which = which;
    H.heroes = *heroes;
    xgHeroPack(&H.heroes, NULL);
    if (!makeParty(&H.party)) return 0;
    snprintf(H.setting, sizeof H.setting, "%s", setting ? setting : "");
    H.phase = MENU_ASKED;
    stateRequestRestart(1, pcHeroMenuBoot);
    pcArenaLog("heroes' menu: asked at vblank %u", hwVSyncCount());
    return 1;
}

int pcHeroMenuActive(void) {
    return H.phase != MENU_IDLE;
}

int pcHeroMenuBootMode(void) {
    return (H.phase == MENU_ASKED || H.phase == MENU_OPEN) && stateKept() ? MENU_MODE : -1;
}

int pcHeroMenuOpen(void) {
    return H.phase == MENU_OPEN;
}

int pcHeroMenuShop(void) {
    return H.which == XG_HERO_MENU_GEARS;
}

int pcHeroMenuHidden(void) {
    if (H.phase == MENU_IDLE || !stateKept()) return 0;
    return H.phase != MENU_OPEN || !pcHeroMenuDrawn();
}

static void put(u8* ids, u8* counts, int slots, int id) {
    for (int i = 0; i < slots; i++) {
        if (ids[i] == id) return;
        if (ids[i] != 0) continue;
        ids[i] = (u8)id;
        counts[i] = ENOUGH;
        return;
    }
}

static void putAll(const XgHeroTables* t, int member, int place, int owner, u8* ids, u8* counts, int slots) {
    XgHeroList list;
    xgHeroList(t, member, place, owner, &list);
    for (int i = 0; i < list.count; i++) put(ids, counts, slots, list.things[i].id);
}

/* Everything the heroes may wear or fit. The game's lists have a slot for
 * every id there is. */
static void fillBag(const XgHeroTables* t, const XgPartyRecord* r) {
    GameState* g = &gameState;
    memset(g->m1EC8_inventory2Ids, 0, sizeof g->m1EC8_inventory2Ids);
    memset(g->m1E00_inventory2Counts, 0, sizeof g->m1E00_inventory2Counts);
    memset(g->m2120_inventory3Ids, 0, sizeof g->m2120_inventory3Ids);
    memset(g->m20BC_inventory3Counts, 0, sizeof g->m20BC_inventory3Counts);
    memset(g->m221A_inventory4Ids, 0, sizeof g->m221A_inventory4Ids);
    memset(g->m2184_inventory4Counts, 0, sizeof g->m2184_inventory4Counts);
    for (int k = 0; k < r->m3_count; k++) {
        int member = r->m4_members[k];
        int gear = g->m26C_party[member].mA0_gearNum;
        XgHeroList guns;
        putAll(t, member, XG_HERO_WEAPON, 0, g->m1D9C_inventory1Ids, g->m1D38_inventory1Counts, 100);
        xgHeroList(t, member, XG_HERO_WEAPON, 0, &guns);
        for (int i = 0; i < guns.count; i++) {
            putAll(t, member, XG_HERO_ROUNDS, guns.things[i].id, g->m1D9C_inventory1Ids, g->m1D38_inventory1Counts, 100);
        }
        for (int p = XG_HERO_ETHER_ROUNDS_1; p <= XG_HERO_SHOTGUN_ROUNDS; p++) {
            putAll(t, member, p, 0, g->m1D9C_inventory1Ids, g->m1D38_inventory1Counts, 100);
        }
        for (int p = XG_HERO_CLOTHES; p <= XG_HERO_RING; p++) {
            putAll(t, member, p, 0, g->m1EC8_inventory2Ids, g->m1E00_inventory2Counts, 200);
        }
        for (int p = XG_HERO_GEAR_WEAPON; p <= XG_HERO_GEAR_SHOTGUN_ROUNDS; p++) {
            putAll(t, member, p, gear, g->m2120_inventory3Ids, g->m20BC_inventory3Counts, 100);
        }
        putAll(t, member, XG_HERO_PART_1, gear, g->m221A_inventory4Ids, g->m2184_inventory4Counts, 150);
    }
}

int pcHeroShopList(int gear, int kind, unsigned char* ids, unsigned char* kinds) {
    static const uint8_t places[] = {XG_HERO_ARMOR, XG_HERO_FRAME, XG_HERO_ENGINE};
    XgHeroList list;
    int rows = 0;
    memset(ids, 0, SHOP_ROWS);
    memset(kinds, 0, SHOP_ROWS);
    if (kind < 0 || kind >= (int)(sizeof places)) return 0;
    for (int k = 0; k < H.party.m3_count; k++) {
        if (gameState.m26C_party[H.party.m4_members[k]].mA0_gearNum != gear) continue;
        xgHeroList(xgHeroGameTables(), H.party.m4_members[k], places[kind], gear, &list);
        for (int i = 0; i < list.count && rows < SHOP_ROWS; i++, rows++) {
            ids[rows] = (unsigned char)list.things[i].id;
            kinds[rows] = (unsigned char)kind;
        }
        break;
    }
    return rows;
}

/* What the k-th hero wears in the running game. */
static void wornNow(int k, int ids[XG_HERO_PLACES]) {
    const GameStateCharacter* c = &gameState.m26C_party[H.party.m4_members[k]];
    const uint8_t* parts = H.party.m3B8_gearEquip[k];
    if (c->mA0_gearNum < 20) parts = (const uint8_t*)&gameState.m978_gears[c->mA0_gearNum];
    xgHeroWorn(c, parts, ids);
}

int pcHeroMenuStartState(void) {
    if (pcHeroMenuBootMode() < 0) return 0;
    H.phase = MENU_OPEN;
    pcArenaPartyFromRecord(&H.party, 1);
    fillBag(xgHeroGameTables(), &H.party);
    gameState.m1924_gold = GOLD;
    for (int k = 0; k < H.party.m3_count; k++) wornNow(k, H.worn[k]);
    pcArenaLog("heroes' menu: opens at vblank %u", hwVSyncCount());
    return 1;
}

/* What changed becomes a choice by hand. The heroes are made again from it, as a battle will make them, and
 * wear the same; the log says where they would not. */
static int takeChanges(int now[][XG_HERO_PLACES]) {
    const XgHeroTables* t = xgHeroGameTables();
    int changed = 0;
    for (int k = 0; k < H.party.m3_count; k++) {
        wornNow(k, now[k]);
        if (!memcmp(now[k], H.worn[k], sizeof now[k])) continue;
        changed = 1;
        xgHeroTakeWorn(&H.heroes.hand[k], H.worn[k], now[k]);
    }
    if (!changed) return 0;
    xgHeroRefitParty(t, &H.heroes);
    XgPartyRecord again;
    if (!makeParty(&again)) return 0;
    for (int k = 0; k < H.party.m3_count; k++) {
        int made[XG_HERO_PLACES];
        GameStateCharacter c;
        memcpy(&c, again.m10_characters[k], sizeof c);
        xgHeroWorn(&c, again.m3B8_gearEquip[k], made);
        for (int p = 0; p < XG_HERO_PLACES; p++) {
            if (now[k][p] != H.worn[k][p]) {
                pcArenaLog("heroes' menu: member %d, place %d: %d, was %d", H.party.m4_members[k], p, now[k][p],
                           H.worn[k][p]);
            }
            if (made[p] != now[k][p]) {
                pcArenaLog("heroes' menu: member %d, place %d: %d is not kept, but %d", H.party.m4_members[k], p,
                           now[k][p], made[p]);
            }
        }
    }
    return 1;
}

/* Into the setting, whose level may be another one: the page asks with the level that counts there. */
static void keepChanges(int now[][XG_HERO_PLACES]) {
    XgHeroLoadout kept;
    int chosen;
    char text[XG_HERO_TEXT];
    if (!H.setting[0] || !xgHeroTextRead(settingsGet(H.setting), &kept, &chosen) ||
        memcmp(kept.party.members, H.heroes.party.members, sizeof kept.party.members)) {
        return;
    }
    const XgHeroTables* t = xgHeroGameTables();
    for (int k = 0; k < H.party.m3_count; k++) {
        if (!memcmp(now[k], H.worn[k], sizeof now[k])) continue;
        int member = kept.party.members[k];
        int level = xgHeroShopLevel(xgHeroLevelOf(&kept, k), kept.shops);
        int menuLevel = xgHeroShopLevel(xgHeroLevelOf(&H.heroes, k), H.heroes.shops);
        XgHeroHand* hand = &kept.hand[k];
        /* F1 can pick a different Gear while the menu is open. Leave that Gear's parts alone. */
        int gear = hand->place[XG_HERO_GEAR];
        if (gear != H.heroes.hand[k].place[XG_HERO_GEAR]) {
            int fit[XG_HERO_PLACES];
            if (!gear && xgHeroFitting(t, member, level, hand, fit)) gear = XG_HERO_THING(fit[XG_HERO_GEAR]);
            if (gear != XG_HERO_THING(H.worn[k][XG_HERO_GEAR])) {
                for (int p = XG_HERO_FRAME; p < XG_HERO_PLACES; p++) now[k][p] = H.worn[k][p];
            }
        }
        xgHeroTakeWorn(hand, H.worn[k], now[k]);
        /* Keep a choice that fits either level. The page fits it again for the level in use. */
        XgHeroHand inMenu = *hand;
        if (xgHeroRefit(t, member, level, hand) && menuLevel != level) {
            xgHeroRefit(t, member, menuLevel, &inMenu);
            for (int p = 0; p < XG_HERO_PLACES; p++) {
                if (!hand->place[p]) hand->place[p] = inMenu.place[p];
            }
        }
    }
    xgHeroTextWrite(text, &kept, chosen);
    settingsSet(H.setting, text);
    settingsSave();
}

void pcHeroMenuClosed(void) {
    if (H.phase != MENU_OPEN) return;
    int now[XG_PARTY_MEMBERS][XG_HERO_PLACES];
    if (takeChanges(now)) keepChanges(now);
    H.phase = MENU_RETURNING;
    pcArenaLog("heroes' menu: left at vblank %u", hwVSyncCount());
    stateRequestReturn();
}

void pcHeroMenuSoftReset(void) {
    if (H.phase != MENU_OPEN) return; /* the restart's own boot */
    H.phase = MENU_RETURNING;
    pcArenaLog("heroes' menu: reset at vblank %u", hwVSyncCount());
    stateRequestReturn();
}

/* XG_HERO_MENU (the header), once. */
static void envStart(void) {
    static int parsed;
    static unsigned at;
    static int which;
    static XgHeroLoadout ask;
    if (!parsed) {
        const char* s = envText("XG_HERO_MENU");
        int level = 0, id[XG_PARTY_MEMBERS] = {XG_PARTY_NONE, XG_PARTY_NONE, XG_PARTY_NONE};
        parsed = 1;
        if (s != NULL && sscanf(s, "%u:%d.%d.%d.%d", &at, &level, &id[0], &id[1], &id[2]) >= 3) {
            ask.party.level = level;
            ask.items = XG_HERO_ITEMS_FEW;
            memcpy(ask.party.members, id, sizeof id);
            which = strstr(s, ":gears") != NULL ? XG_HERO_MENU_GEARS : XG_HERO_MENU_EQUIP;
            parsed = 2;
        }
    }
    if (parsed == 2 && hwVSyncCount() >= at && pcHeroMenuAvailable(NULL)) {
        parsed = 1;
        if (!pcHeroMenuStart(&ask, NULL, which)) {
            fprintf(stderr, "heroes' menu: XG_HERO_MENU: the menu cannot open with these heroes\n");
        }
    }
}

void pcHeroMenuVBlank(void) {
    if (H.phase == MENU_RETURNING && !stateKept()) {
        H.phase = MENU_IDLE;
        pcArenaLog("heroes' menu: the kept game is back at vblank %u", hwVSyncCount());
        if (H.setting[0]) uiHeroMenuBack();
    } else if (H.phase == MENU_ASKED && !stateBusy() && !stateKept()) {
        H.phase = MENU_IDLE;
    }
    envStart();
}
