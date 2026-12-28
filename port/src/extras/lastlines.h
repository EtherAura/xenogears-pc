#ifndef PORT_EXTRAS_LASTLINES_H
#define PORT_EXTRAS_LASTLINES_H

/*
 * The last texts of each of the player's games, kept after the game is closed.
 *
 * They come from the dialogue backlog (system/backlog.h), so only while that
 * option is on, and only those of the player's own story (BacklogEntry.story
 * is not -1). The newest LASTLINES_TEXTS stay, of LASTLINES_ROWS rows at most
 * in all; a text the same as the one before it counts once.
 *
 * Each game (system/gameid.h) has its list in lastlines-<id>.bin beside
 * settings.ini. A game without a number has it in memory only. The list is in
 * no save state: a state, the rewind or an older save takes nothing back.
 *
 * The file, every number little-endian:
 *   4 bytes "XGLT", 2 the version (1), 2 the number of texts; then each text:
 *   4 bytes the length of what follows, then 2 each: the kind (BACKLOG_*), the
 *   story's step, the room (0xFFFF: none), the rows, the width, the letters'
 *   colour and the outline's; then the pixels, two bits each from the lowest
 *   up, each pixel line in whole bytes; or a film's caption in UTF-8 without
 *   an end (its rows and width are 0).
 *
 * All of it on the game's thread, as the backlog.
 */

#include <stdint.h>

#include "system/backlog.h"

#ifdef __cplusplus
extern "C" {
#endif

#define LASTLINES_TEXTS 24
#define LASTLINES_ROWS 120

/* The running game is `id`, 0 without a number. `begins`: a new game starts,
 * with no texts. `assigned`: the running game was just given `id`; its list
 * goes on under it. A match that runs while the player's game waits in memory
 * (stateimage.h stateKept) changes nothing. */
void lastLinesGame(unsigned id, int begins, int assigned);

/* Each vblank: takes the texts shown, and writes the file ten seconds after
 * the last letter. `now` in nanoseconds, of any clock that only rises. */
void lastLinesTick(uint64_t now);
void lastLinesWrite(void); /* now, when something is new */

/* The texts up to the story step `story`, the oldest first, as backlog entries
 * without a portrait: how many. Their pointers stay good until the next call
 * of any function here. */
int lastLinesHere(int story, BacklogEntry out[LASTLINES_TEXTS]);             /* the running game's */
int lastLinesOf(unsigned id, int story, BacklogEntry out[LASTLINES_TEXTS]); /* game `id`'s; 0 has none */

/* Whether a text of `kind` that begins now is of the player's own story: 1 with
 * its step and its room (-1 on the world map and in a film), else 0 and -1 for
 * both. */
int lastLinesStamp(int kind, int* story, int* room);

#ifdef __cplusplus
}
#endif
#endif
