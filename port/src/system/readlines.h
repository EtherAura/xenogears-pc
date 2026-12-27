#ifndef PORT_SYSTEM_READLINES_H
#define PORT_SYSTEM_READLINES_H

/*
 * The lines the player has read, for each game of theirs (XG_TALK_SIGNS=1;
 * without it no list is kept and no file made).
 *
 * A line is known by its words, not by its place: a 64-bit number made from
 * the disc's own bytes of the text. Copies of a room share their lines, and
 * the text language the player chose changes nothing. No text is kept.
 *
 * Each game (gameid.h) has its list, in lines-<id>.txt beside settings.ini
 * (lines.txt for the saves without a number): a line starting with #, then 16
 * hex digits a line, each added as it is read. A new game's list is in memory
 * until its first save. The list only grows: it is in no save state, and a
 * state, the rewind or an older save takes nothing back.
 *
 * All of it on the game's thread.
 */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The number of the text at `text`, up to and including its end code; 0 when
 * there is no end within `size` bytes (or the text has an escape the printer
 * does not know: it never gets to that end). `lead`: the first byte that
 * starts a two-byte letter, the 16-bit number at +4 of the game's own font. */
uint64_t readLinesHash(const unsigned char* text, int size, int lead);

int readLinesOn(void); /* XG_TALK_SIGNS */

/* The running game's list. A match that runs while the player's game waits in
 * memory (stateimage.h stateKept) adds nothing to it. */
void readLinesNote(uint64_t line); /* read now; 0 is no line */
int readLinesHas(uint64_t line);
int readLinesCount(void);

/* gameid.c: which game runs. `fresh` as portGameFresh. */
enum {
    READLINES_NEW_GAME, /* the kernel's new game: the one call that empties an unnumbered game's list */
    READLINES_LOADED,   /* a save or a state was loaded, often the running game's own */
    READLINES_NUMBERED  /* the running game was just given `id`, at its first save */
};
void readLinesGame(unsigned id, int fresh, int event);

#ifdef __cplusplus
}
#endif
#endif
