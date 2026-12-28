#ifndef PC_GAMEID_H
#define PC_GAMEID_H

#ifdef PLATFORM_PC
/* The game's identity (port/src/system/gameid.c): a random 32-bit id each
 * game gets at its first save, kept in the save block's free tail (block
 * +0x1F00, after the game data at +0x100..+0x1C5B and inside the checksum;
 * the PS1 game ignores it) so records of the player's own, such as the
 * extras' bestiary, can belong to one game and follow it from save to
 * save. A game the kernel starts has none until it saves; a loaded save
 * gives its own, or none when it was written without one. */

/* The tail's layout, the one place both of its readers take it from
 * (gameid.c, which writes and loads it, and card/saves.c, which reads it
 * from saves on the cards): the magic, then the id, 4 bytes little-endian. */
#define PC_GAMEID_TAIL_BLOCK 0x1F00                            /* in the 8 KB save block */
#define PC_GAMEID_TAIL_DATA (PC_GAMEID_TAIL_BLOCK - 0x100)     /* in the save's data (block +0x100) */
#define PC_GAMEID_MAGIC "XGID"
#define PC_GAMEID_MAGIC_BYTES 4
#define PC_GAMEID_ID_AT PC_GAMEID_MAGIC_BYTES                  /* the id, after the magic */

/* The clear record, right after the id (block +0x1F08): 8 bytes, only in the
 * saves of a game that was cleared: its magic, a version, the flags and two
 * zero bytes. */
#define PC_GAMEID_CLEAR_AT 8                                   /* in the tail */
#define PC_GAMEID_CLEAR_BYTES 8
#define PC_GAMEID_CLEAR_MAGIC "XGCL"
#define PC_GAMEID_CLEAR_MAGIC_BYTES 4
#define PC_GAMEID_CLEAR_VERSION_AT 4                           /* in the record */
#define PC_GAMEID_CLEAR_VERSION 1
#define PC_GAMEID_CLEAR_FLAGS_AT 5                             /* in the record */
#define PC_GAMEID_CLEAR_FLAG_CLEARED 0x01

void pcGameIdNewGame(void);              /* kernel boot or New Game at the title, no id until the first save */
void pcGameIdLoadTail(const u8* data);   /* a save's data (block +0x100) is loaded */
void pcGameIdSaveTail(u8* data);         /* a save's data is about to be summed and written */
#endif

#endif
