#ifndef PORT_CARD_SAVECHECK_H
#define PORT_CARD_SAVECHECK_H

/*
 * The range check of a whole Xenogears save (xg-89ft.8). Every field of an
 * 8 KB save block (saves.h) that the game uses after loading it as a table
 * index, a pointer offset, a count or a loop bound must stay inside what it
 * indexes. A save the check refuses would make the game read or write past
 * its tables and around gameState. Only a crafted or corrupt save does that;
 * the game never writes one. Values that are only unusual for play (much
 * money, odd items, high stats) pass. The check keeps memory safe; it does
 * not judge the game. savecheck.c lists each rule and the game code it
 * protects.
 *
 * Where the check runs:
 *   - the menu's load (src/menu/m_801C8D78.c loadGameFromMemoryCard, through
 *     pc_card.h pcCardSaveLoadOk), before restoreSaveGameData copies
 *     anything. A refused save fails the way a save with a bad checksum
 *     fails, and the log names the field;
 *   - the menu's card scan (readSaveTitleFrame, pcCardSaveTitleRead): each
 *     file's title frame and this game's save summaries, which the save
 *     screen reads before any load. A summary the check refuses is left off
 *     the screen, and the log names the field;
 *   - an import (mcs.c cardImportSave: the settings menu and --card import).
 *     The import is refused, and the message names the field.
 */

#include <stddef.h>
#include <stdint.h>
#include "party_record.h"

#ifndef __cplusplus
#include "main/game_state.h"
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* The ids a save holds, each bounded by every disc table it indexes: the
 * table itself and the name and description banks that print it. A limit
 * is the number of ids that are in range (ids 0 to limit - 1). */
enum {
    CARD_LIMIT_ITEMS,            /* inventory 0: usable items, names, descriptions */
    CARD_LIMIT_WEAPONS,          /* inventory 1, m6A_weaponModifier[0], Billy's m6F_equipment */
    CARD_LIMIT_ACCESSORIES,      /* inventory 2, m74_accessorySlots */
    CARD_LIMIT_GEAR_WEAPONS,     /* inventory 3, a Gear's mC_weapon and m4_slotItem */
    CARD_LIMIT_GEAR_ACCESSORIES, /* inventory 4, a Gear's m9_accessorySlots */
    CARD_LIMIT_GEAR_FRAMES,      /* m2_frame */
    CARD_LIMIT_GEAR_ARMORS,      /* m8_armor */
    CARD_LIMIT_GEAR_ENGINES,     /* m3_engine */
    CARD_LIMIT_LOCATIONS,        /* field variable 0: the save screen's location lines */
    CARD_LIMITS
};

/* The running disc's tables. A limit of 0 or a NULL code table means unknown,
 * and the rules that need it are left out. An import of the other region's
 * save does not know them; the load checks again with this disc's. */
typedef struct {
    int limit[CARD_LIMITS];
    const uint8_t* codes; /* the character-code table, XG_PARTY_CODE_TABLE bytes (party_record.h) */
} CardSaveTables;

/* Why a save was refused: the field, e.g. "gameState.m1D34_currentParty[1]",
 * and a whole English line for the log or the import's message. */
typedef struct {
    char field[64];
    char text[240];
} CardSaveWhy;

/* 1 when the save block passes every rule, else 0 with why filled (why may
 * be NULL). The checksum is not one of the rules (saves.c cardGameSaveRead). */
int cardSaveCheck(const uint8_t* block, const CardSaveTables* tables, CardSaveWhy* why);

#ifndef __cplusplus
/* The same record checks for live data, without a card summary or encoded
 * names. Check the game's decoded names with xgPartyGameNamesOk. */
int cardSaveCheckGame(const GameState* game, const CardSaveTables* tables, CardSaveWhy* why);
#endif

/* The summary alone (the block's +0x100..+0x1FF, the part the save screen
 * reads before a load): the rules of cardSaveCheck that concern it. */
int cardSaveSummaryCheck(const uint8_t* block, const CardSaveTables* tables, CardSaveWhy* why);

/* 'U' or 'J' for a directory name of a Xenogears save of that region
 * (BASLUS-00664..., BISLPS-01160...), else 0. */
int cardSaveRegionOfName(const char* name);

/* Whether an 8 KB save block has a valid checksum. */
int cardSaveBlockChecksumOk(const uint8_t* block);

/* An import's check (mcs.c). name is the save's directory name; blocks is
 * its nblocks blocks of 8 KB. Saves of other games pass. A Xenogears save
 * is refused when its title frame's block count is not its size. Its first
 * block is checked when its checksum holds (else the game never restores
 * it): with this game's tables (cardSaveGameTables) for a save of this
 * build's region, without the disc's for the other region's. Returns 1 to
 * import, else 0 with the reason in err. */
int cardSaveImportOk(const char* name, const uint8_t* blocks, int nblocks, char* err, size_t errSize);

/* A text bank as the game reads it (getDialogParamPointer: a u32, then u16
 * offsets from the bank's start). The u32 is the last entry's index: the
 * bank has that many entries plus one. The entries whose index id * per + per
 * - 1 is inside, for a bank read per entries an id (the equipment menu's
 * descriptions: 3). 0 if the bank is too short to say. */
int cardSaveBankIds(const uint8_t* bank, size_t size, int per);

/* The kernel text's bank k. The text is disc file 01/07 decompressed: a u32
 * count, then u32 offsets from its start. Bank k is the game's
 * printDialogTextVar[k] (setupPrintDialogTextVar skips the count). *bytes is
 * what is left from the bank to the end of the text. NULL, with *bytes left
 * alone, when the text has no such bank or its offset is not inside it. */
const uint8_t* cardSaveKernelBank(const uint8_t* text, int size, int k, int* bytes);

/* Field variable 0's limit from the location file (dir 0x11 file 1): the
 * save screen skips that many lines (newline-ended, 2-byte codes from 0x80
 * on) and copies 30 bytes; the values whose 30 bytes end inside the file's
 * text (up to its last newline). */
int cardSaveLocationLimit(const uint8_t* file, size_t size);

/* savecheck_game.c (the game's build; a test brings its own): the running
 * release's tables, read once per disc from its image (system/gametext.h).
 * 1 when every one was read; otherwise those read are set and the others 0. */
int cardSaveGameTables(CardSaveTables* out);

/* Before opening the drive, read just this image's tables. The caller
 * keeps codes alive for as long as it uses out. */
int cardSaveImageTables(const char* path, CardSaveTables* out, uint8_t codes[XG_PARTY_CODE_TABLE]);

#ifdef __cplusplus
}
#endif
#endif
