#ifndef PORT_CARD_HEROES_H
#define PORT_CARD_HEROES_H

/*
 * Ready-made heroes: a party record (party.h) of any characters at one level
 * from 1 to 99, without a save. A hero is the new game's character grown as
 * the game grows it (battle_result, levelUpCharacterStats to
 * unlockGearAttacksByLevel), with the average of the game's dice in place of
 * a roll: the same ask makes the same bytes on every machine.
 *
 * The tables are the disc's, given by the caller: no number of theirs is
 * here. heroes_game.c reads them from the disc.
 */

#include <stddef.h>
#include <stdint.h>

#include "main/game_state.h"
#include "party.h"

#ifdef __cplusplus
extern "C" {
#endif

#define XG_HERO_GAME_BYTES 0x2358 /* the new game's GameState (10/03) */
#define XG_HERO_LEVEL_BYTES 0xD3C /* sLevelUpData: 11 rows of 0x110 bytes, then 99 s32 of experience */

enum { XG_HERO_ITEMS = 150, XG_HERO_WEAPONS = 100, XG_HERO_ACCESSORIES = 200, XG_HERO_SHOPS = 40 };

/* The tables a hero is made from, copied out of the caller's buffers. */
typedef struct {
    int ready;
    uint8_t game[XG_HERO_GAME_BYTES];
    uint8_t levels[XG_HERO_LEVEL_BYTES];
    int haveEquipment;
    uint8_t items[XG_HERO_ITEMS][0x10];
    uint8_t weapons[XG_HERO_WEAPONS][0x10];
    uint8_t accessories[XG_HERO_ACCESSORIES][0x10];
    uint8_t soldItems[XG_HERO_ITEMS];
    uint8_t soldWeapons[XG_HERO_WEAPONS];
    uint8_t soldAccessories[XG_HERO_ACCESSORIES];
} XgHeroTables;

/* Takes the tables. game: the new game's GameState, its first
 * XG_HERO_GAME_BYTES at least. bundle: the result screen's file (12/02 as
 * stored): a u32 count, u32 offsets, and at the first offset the LZSS stream
 * of the level data, unpacked here. 1, or 0 (and tables that make no hero)
 * when a buffer is short, an offset is outside it, the stream is cut or holds
 * too little, or the experience is no table (an entry below 1, a sum past an
 * s32). */
int xgHeroTablesInit(XgHeroTables* t, const uint8_t* game, size_t gameSize, const uint8_t* bundle, size_t bundleSize);

/* After xgHeroTablesInit, fill items, weapons and accessories from the first
 * three members of 10/02 and index the shops (10/01 member 7) here. Without
 * these tables the growth calculation keeps the starting equipment. */
void xgHeroStock(XgHeroTables* t, const uint8_t shops[XG_HERO_SHOPS][92]);

/* Whom to make: character ids 0-10, XG_PARTY_NONE for nobody, all at one level. */
typedef struct {
    int members[XG_PARTY_MEMBERS];
    int level;
} XgHeroAsk;

/* The developer switch supplies just the party above. A full request can
 * also choose the party's supplies, shared by its members. */
typedef enum { XG_HERO_ITEMS_NONE, XG_HERO_ITEMS_FEW, XG_HERO_ITEMS_PLENTY } XgHeroItems;
typedef struct {
    XgHeroAsk party;
    XgHeroItems items;
} XgHeroLoadout;

/* Why a party cannot be (xgHeroParty). */
enum {
    XG_HERO_PARTY_OK = 0,
    XG_HERO_PARTY_UNKNOWN,       /* an id that is neither 0-10 nor XG_PARTY_NONE */
    XG_HERO_PARTY_TWICE,         /* somebody twice */
    XG_HERO_PARTY_BOTH_CITAN,    /* 2 and 9, one person */
    XG_HERO_PARTY_BOTH_EMERALDA, /* 6 and 10, one person */
    XG_HERO_PARTY_NOBODY
};

/* The party rule: moves the empty places to the end (the others keep their
 * order) and returns the number of members, 1-3; or 0 with members left as
 * they were. *why (may be NULL): XG_HERO_PARTY_*. */
int xgHeroParty(int members[XG_PARTY_MEMBERS], int* why);

/* Makes the party of ask, in the order xgHeroParty leaves it, and checks it
 * (xgPartyCheck). codes: the code table, as for xgPartyPack. Every member has
 * full HP and EP, the new game's Gear parts, and the equipment and moves of
 * their level. xgHeroMake asks for a few items. Returns XG_PARTY_OK or
 * why not (why may be NULL): XG_PARTY_BAD_SAVE when t was refused,
 * XG_PARTY_BAD_MEMBERS for a party that cannot be, XG_PARTY_BAD_LEVEL, or
 * what the check found. */
int xgHeroMake(XgPartyRecord* out, const XgHeroTables* t, const XgHeroAsk* ask, const uint8_t* codes, XgPartyWhy* why);
int xgHeroMakeLoadout(XgPartyRecord* out, const XgHeroTables* t, const XgHeroLoadout* ask, const uint8_t* codes,
                      XgPartyWhy* why);

/* heroes_equip.c works on the character being packed, never the running game.
 * Wear refreshes just the bonuses, weapon powers and status fields. Equip
 * returns 0 if a starting gun or round we must keep is outside the table. */
void xgHeroWear(GameStateCharacter* c, const XgHeroTables* t);
int xgHeroEquip(GameStateCharacter* c, const XgHeroTables* t, int preferEther);
void xgHeroSupply(XgPartyRecord* out, const XgHeroTables* t, int level, XgHeroItems items);

/* heroes_game.c (the game's build only): the running release's tables, read
 * from its disc image (never the drive's state) at the first ask that can
 * read them, and kept. Never NULL: tables that are not ready, which
 * xgHeroMake refuses, where no image of this region gives them (the next ask
 * tries again). */
const XgHeroTables* xgHeroGameTables(void);
/* The same from the disc image at `path` (a .cue or .bin of this region's
 * release), read and closed again: for an online session's process, before
 * the game has opened its disc (netplay.c). They are the ones kept from then on. */
const XgHeroTables* xgHeroImageTables(const char* path);

#ifdef __cplusplus
}
#endif
#endif
