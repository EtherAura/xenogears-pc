#ifndef PORT_PARCOPY_H
#define PORT_PARCOPY_H

/*
 * Memory copied by several threads at once (parcopy.c, xg-mnkt): the save
 * states' captures. A capture copies the game's memory while the game is
 * parked, 20 to 30 MB of it, and one thread's memcpy of that took 4 to 5 ms
 * of the game thread on a quiet machine (8 to 13 beside other work): more
 * than a 60 Hz frame has to spare, so the anchor (stateanchor.c) could only
 * be taken at the price of a late vblank.
 *
 * parCopy cuts the jobs into pieces and lets the calling thread and up to
 * PARCOPY_HELPERS helper threads take them one after another until none is
 * left. The caller copies too, and at the end waits only for pieces a helper
 * has already begun: a helper the system does not run in time costs nothing
 * but its share. The bytes are the same as memcpy's, whoever copies them.
 */

#include <stddef.h>

#define PARCOPY_HELPERS 3

typedef struct {
    void* dst;
    const void* src;
    size_t n;
} ParCopyJob;

/* Every job's bytes are copied when it returns. The jobs' destinations do not
 * overlap each other or any source. Called from one thread at a time (the
 * game thread). */
void parCopy(const ParCopyJob* jobs, int count);

/* The helpers ended (quit.c); a later parCopy starts them again. */
void parCopyShutdown(void);

/* At most this many helpers from the next start of them on (0: the caller
 * alone, every call; PARCOPY_HELPERS is the most and the default). Any long
 * is taken: below 0 acts as 0, above PARCOPY_HELPERS as PARCOPY_HELPERS. */
void parCopyLimit(long helpers);

/* For XG_STATE_LOG's capture line (savestate.c) and the test: the helpers
 * parCopy has (0 before its first large call, after parCopyShutdown, or where
 * they could not be started), and all of them told apart from the caller by
 * how many pieces each kind copied in the last call. */
int parCopyHelpers(void);
void parCopyLast(int* byCaller, int* byHelpers);

#endif
