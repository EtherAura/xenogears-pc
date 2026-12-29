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
enum {
    XG_HERO_FRAMES = 180, XG_HERO_ENGINES = 150, XG_HERO_ARMORS = 150,
    XG_HERO_GEAR_WEAPONS = 100, XG_HERO_GEAR_PARTS = 150, XG_HERO_GEAR_SHOPS = 20, XG_HERO_GEARS = 20
};
enum { XG_HERO_NAME_BANKS = 7, XG_HERO_NAME_BYTES = 64 };

/* The tables a hero is made from, copied out of the caller's buffers. sold*:
 * the lowest level at which a party of the story finds a shop that sells a
 * thing, 0 if none does. */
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
    int haveGear;
    uint8_t frames[XG_HERO_FRAMES][0x18];
    uint8_t engines[XG_HERO_ENGINES][0x10];
    uint8_t armors[XG_HERO_ARMORS][0x14];
    uint8_t gearWeapons[XG_HERO_GEAR_WEAPONS][0x14];
    uint8_t gearParts[XG_HERO_GEAR_PARTS][0x1C]; /* MenuGearAccessory */
    uint8_t soldFrames[XG_HERO_FRAMES];
    uint8_t soldEngines[XG_HERO_ENGINES];
    uint8_t soldArmors[XG_HERO_ARMORS];
    uint8_t soldGearWeapons[XG_HERO_GEAR_WEAPONS];
    uint8_t soldGearParts[XG_HERO_GEAR_PARTS];
    char names[XG_HERO_NAME_BANKS][XG_HERO_ACCESSORIES][XG_HERO_NAME_BYTES];
    char gearNames[XG_HERO_GEARS][XG_HERO_NAME_BYTES];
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
 * three members of 10/02 and index the shops (10/01 member 7) here. A hero
 * has the best that is on sale by their level, or their own. Without these
 * tables the growth calculation keeps the starting equipment. */
void xgHeroStock(XgHeroTables* t, const uint8_t shops[XG_HERO_SHOPS][92]);

/* After filling the Gear tables from 10/02, index shops 1-19 of 10/01
 * member 8. Without them a hero keeps the first Gear and its own parts. */
void xgHeroGearStock(XgHeroTables* t, const uint8_t shops[XG_HERO_GEAR_SHOPS][100]);

/* Whom to make: character ids 0-10, XG_PARTY_NONE for nobody, all at one level. */
typedef struct {
    int members[XG_PARTY_MEMBERS];
    int level;
} XgHeroAsk;

/* The places of a hero's equipment, in the order a menu shows them. The
 * rounds are Billy's alone, one for each of his guns in their order (his hand
 * gun is the weapon). From XG_HERO_GEAR on they belong to the Gear. */
enum {
    XG_HERO_WEAPON,
    XG_HERO_ROUNDS,         /* the hand gun's */
    XG_HERO_ETHER_ROUNDS_1,
    XG_HERO_ETHER_ROUNDS_2,
    XG_HERO_SHOTGUN_ROUNDS,
    XG_HERO_CLOTHES,        /* these three each hold any accessory, at most one */
    XG_HERO_HAT,            /* of a kind (rings: as many as fit), as in the game's */
    XG_HERO_RING,           /* menu; the lists and what fits have one kind for each */
    XG_HERO_GEAR,           /* a Gear's number, 0-19 */
    XG_HERO_FRAME,
    XG_HERO_ENGINE,
    XG_HERO_ARMOR,
    XG_HERO_GEAR_WEAPON,
    XG_HERO_GEAR_ROUNDS,    /* those of Billy's Gears, for the hand gun and the shotgun */
    XG_HERO_GEAR_SHOTGUN_ROUNDS,
    XG_HERO_PART_1,
    XG_HERO_PART_2,
    XG_HERO_PART_3,
    XG_HERO_PLACES
};

/* What was chosen by hand for one hero: XG_HERO_FITTING (0, so that zeroed
 * memory asks for nothing) where the level chooses, else XG_HERO_THING(id),
 * id 0 for an empty place where allowed. For XG_HERO_GEAR, id 0 is
 * the first Gear. */
#define XG_HERO_FITTING 0
#define XG_HERO_THING(id) ((id) + 1)
typedef struct {
    uint16_t place[XG_HERO_PLACES];
} XgHeroHand;

/* Equipment names in UTF-8. Read once with the tables. No name (also for
 * an id outside the bank) gives "", so the menu can show the number. */
struct GtImage;
void xgHeroReadNames(XgHeroTables* t, struct GtImage* image);
const char* xgHeroName(const XgHeroTables* t, int place, int id);

/* One place, weakest first, ties by id. The entries are plain ids, without
 * "Fitting" or "None". empty says whether "None" may be chosen. For hand
 * gun rounds give the gun's id as owner, for Gear parts the Gear's number.
 * Other places ignore owner. For Billy's hand guns value is the price,
 * used for ordering only: the rounds give the power. */
typedef struct {
    int id, value;
} XgHeroThing;
typedef struct {
    int count, empty;
    XgHeroThing things[XG_HERO_ACCESSORIES];
} XgHeroList;
void xgHeroList(const XgHeroTables* t, int member, int place, int owner, XgHeroList* list);
int xgHeroThingCount(int place); /* size of the disc's table, including unused ids */

/* The plain ids that the shops of `level` give (xgHeroShopLevel), taking
 * account of a hand-picked gun when fitting rounds and a hand-picked Gear
 * when fitting parts. Returns 0 if the tables, hero or level cannot be used.
 * Refit clears just the choices that no longer fit, returning 1 for a change.
 * Call it after changing the hero, gun or Gear, before making the party. */
int xgHeroFitting(const XgHeroTables* t, int member, int level, const XgHeroHand* hand, int ids[XG_HERO_PLACES]);
int xgHeroRefit(const XgHeroTables* t, int member, int level, XgHeroHand* hand);

/* Where a place's id is kept: in the character or, from the frame on, in the
 * first bytes of the Gear (GameStateGear, a record's m3B8_gearEquip). */
uint8_t* xgHeroSlot(GameStateCharacter* c, uint8_t* gear, int place);
/* What somebody wears, by place; and what they wore before and after the
 * game's own menu as choices by hand. Only a place that changed there becomes
 * one, and a gun left without rounds takes fitting ones. */
void xgHeroWorn(const GameStateCharacter* c, const uint8_t gear[XG_PARTY_GEAR_EQUIP], int ids[XG_HERO_PLACES]);
void xgHeroTakeWorn(XgHeroHand* hand, const int before[XG_HERO_PLACES], const int after[XG_HERO_PLACES]);

/* The developer switch supplies just the party above. A full request can
 * also choose the party's supplies, shared by its members, whose shops equip
 * it, and for single members a level of their own and things by hand:
 * levels[k] and hand[k] belong to party.members[k] and move with that member. */
typedef enum { XG_HERO_ITEMS_NONE, XG_HERO_ITEMS_FEW, XG_HERO_ITEMS_PLENTY } XgHeroItems;
/* Whose shops equip the party (and sell its items): those that a party of the
 * story has reached at this level, or a few chapters later, or every one and
 * what can only be found besides. */
typedef enum { XG_HERO_STORY, XG_HERO_STRONGER, XG_HERO_BEST } XgHeroShops;
/* Where the party's level comes from: a number, the party it meets, or the
 * place in the story of the boss it meets. Whoever starts the battle finds
 * that level and puts it in party.level: the maker looks only there. */
typedef enum { XG_HERO_LEVEL_SET, XG_HERO_LEVEL_OTHER_SIDE, XG_HERO_LEVEL_BOSS } XgHeroLevelFrom;
typedef struct {
    XgHeroAsk party;
    XgHeroItems items;
    XgHeroShops shops;
    XgHeroLevelFrom levelFrom;
    int levels[XG_PARTY_MEMBERS]; /* 1-99, or 0 for party.level */
    XgHeroHand hand[XG_PARTY_MEMBERS];
} XgHeroLoadout;

/* The level, 1-99, at which the story has reached those shops, or
 * XG_HERO_EVERYTHING. */
enum { XG_HERO_EVERYTHING = 100 };
int xgHeroShopLevel(int level, XgHeroShops shops);
/* The level of party.members[k]: their own, or the party's. */
int xgHeroLevelOf(const XgHeroLoadout* loadout, int k);
/* xgHeroRefit for every member, by those levels and the loadout's shops. */
void xgHeroRefitParty(const XgHeroTables* t, XgHeroLoadout* loadout);
/* XG_HERO_LEVEL_OTHER_SIDE: the average level of that party's members, a half
 * rounded up, whether they are heroes or a save's; 0 for nobody. */
int xgHeroAverageLevel(const XgPartyRecord* party);
/* The level, 1-99, of a story party at that story progress (gameState
 * m1930_fieldVarsBackup[0], PcGauntletBoss.story). Never falls as the story
 * goes on. */
int xgHeroStoryLevel(int progress);

/* A menu's choice as one line of text for the settings: "heroes 50 few 0 1 2"
 * (the ready-made heroes are chosen) or "save 50 few 0 1 2" (a save is; the
 * heroes are kept for later). An empty place is "-", a member with a level of
 * their own "0:30": "heroes 50 few 4:62 - -". What is not the first choice
 * follows as words of its own: "strong" or "best" (the shops), "other" or
 * "boss" (where the level comes from); words it does not know are passed over.
 * "hand" is the last: one id for each equipment place, in the order of
 * heroes.c textPlaces, for each member present, "-" where the level chooses.
 * Read returns 1, or 0 and the first use (a save; Fei, Elly and Citan at
 * level 50 with a few items) for anything that is not such a line or no party
 * (xgHeroParty). chosen: 1 for the heroes. */
#define XG_HERO_TEXT 288
int xgHeroTextRead(const char* text, XgHeroLoadout* out, int* chosen);
void xgHeroTextWrite(char out[XG_HERO_TEXT], const XgHeroLoadout* loadout, int chosen);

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
/* The same for a whole request: what belongs to a member moves with them. */
int xgHeroPack(XgHeroLoadout* loadout, int* why);

/* Makes the party of ask, in the order xgHeroParty leaves it, and checks it
 * (xgPartyCheck). codes: the code table, as for xgPartyPack. Every member has
 * full HP and EP and the Gear, equipment and moves of their level.
 * xgHeroMake asks for a few items and one level. Returns XG_PARTY_OK or
 * why not (why may be NULL): XG_PARTY_BAD_SAVE when t was refused,
 * XG_PARTY_BAD_MEMBERS for a party that cannot be, XG_PARTY_BAD_LEVEL,
 * XG_PARTY_BAD_LOADOUT for a forbidden choice, or what the check found. */
int xgHeroMake(XgPartyRecord* out, const XgHeroTables* t, const XgHeroAsk* ask, const uint8_t* codes, XgPartyWhy* why);
int xgHeroMakeLoadout(XgPartyRecord* out, const XgHeroTables* t, const XgHeroLoadout* ask, const uint8_t* codes,
                      XgPartyWhy* why);

/* heroes_equip.c works on the character being packed, never the running game.
 * Wear refreshes just the bonuses, weapon powers and status fields. Equip
 * returns 0 if a starting gun or round we must keep is outside the table.
 * level, here and for the Gear: the shops' (xgHeroShopLevel), not the hero's. */
void xgHeroWear(GameStateCharacter* c, const XgHeroTables* t);
int xgHeroEquip(GameStateCharacter* c, const XgHeroTables* t, int level, int preferEther);
void xgHeroSupply(XgPartyRecord* out, const XgHeroTables* t, int level, XgHeroItems items);
/* What a supply is for, from 0 (-1 for an item that is none): a party has one
 * item of each kind, a dearer one at a higher level. */
int xgHeroSupplyKind(int id);

/* For XG_HERO_FRAME through XG_HERO_PART_3, independent of level. Real
 * requires an entry with a price and a shop that sells it, or one the new
 * game gives this Gear (in any of the three slots for accessories). Frames
 * must have HP. Fits checks just the mask. Both reject empty or missing ids. */
int xgHeroGearReal(const XgHeroTables* t, int gear, int place, int id);
int xgHeroGearFits(const XgHeroTables* t, int gear, int place, int id);

/* Shared by the maker and the equipment lists. Start gives the new game's
 * record and first Gear for this form, Dress the same with what the shops of
 * `level` give, ApplyHand what was chosen by hand and the Gear with its parts;
 * it returns a party check code. */
int xgHeroNewName(const XgHeroTables* t, int id, const uint8_t* codes, uint8_t out[XG_PARTY_NAME]);
int xgHeroStart(const XgHeroTables* t, int member, GameStateCharacter* c);
int xgHeroDress(const XgHeroTables* t, int member, int level, GameStateCharacter* c);
int xgHeroApplyHand(const XgHeroTables* t, GameStateCharacter* c, int level, const XgHeroHand* hand,
                    uint8_t parts[XG_PARTY_GEAR_EQUIP]);
/* The rounds for a hand gun: the best on sale, or the weakest of any shop
 * where none are yet. */
int xgHeroGunRounds(const XgHeroTables* t, int gun, int level);
/* An unsold choice needs a name to appear in a menu. The maker uses
 * only the equipment tables, even if a bank of names could not be read. */
enum { XG_HERO_FORBIDDEN = -1, XG_HERO_STALE, XG_HERO_REAL, XG_HERO_UNSOLD };
int xgHeroOffer(const XgHeroTables* t, const GameStateCharacter* start, int place, int owner, int id, int* value);
int xgHeroSameKind(const XgHeroTables* t, int id, int other); /* two accessories that nobody wears together */
int xgHeroGearOffer(const XgHeroTables* t, int gear, int place, int id, int* value);
int xgHeroEngineFuel(const XgHeroTables* t, int id); /* its tank; 0 for an id the disc does not have */

/* A bit for every Gear the pilot can take. GearParts fits a Gear chosen
 * by hand, using its cheapest legal frame if none is on sale at this level.
 * Returns its number, or -1 as xgHeroGear does. */
unsigned xgHeroGears(int member, int first);
int xgHeroGearParts(const XgHeroTables* t, int gear, int level, uint8_t parts[XG_PARTY_GEAR_EQUIP]);

/* heroes_gear.c: the Gear hero `id` pilots at `level` (GameStateCharacter
 * mA0_gearNum) and its part numbers, the start of that Gear's GameStateGear.
 * first: the Gear the hero starts with. Returns -1 for invalid Gear data. */
int xgHeroGear(const XgHeroTables* t, int id, int first, int level, uint8_t parts[XG_PARTY_GEAR_EQUIP]);

/* heroes_game.c: the running release's tables, read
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
