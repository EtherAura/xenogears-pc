#ifndef PC_CARD_H
#define PC_CARD_H

#ifdef PLATFORM_PC
/* Save menu: hold a slot from before the old file goes until the new
 * one has its name (or the write failed). -1 releases it. */
void pcCardSaving(int slot);

/* The range check of memory-card saves (port/src/card/savecheck.h): a field
 * the game would use to index past its tables refuses the save, and the log
 * names the field. */

/* A save the menu has read to load (loadGameFromMemoryCard): 1 to restore it,
 * 0 to fail it as a save whose checksum fails. block: its 8 KB block as read
 * (title frame at +0, game data at +0x100). */
s32 pcCardSaveLoadOk(const u8* block);

/* A file's title frame the card scan has read (readSaveTitleFrame): path is
 * "bu00:NAME" or "bu10:NAME", frame its first 0x200 bytes. The block count is
 * held to the file's size; a summary of this game's save that fails the check
 * gets no tiles, so the save screen leaves the save off. */
void pcCardSaveTitleRead(const char* path, u8* frame);
#endif

#endif
