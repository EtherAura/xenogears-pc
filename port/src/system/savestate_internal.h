#ifndef PORT_SYSTEM_SAVESTATE_INTERNAL_H
#define PORT_SYSTEM_SAVESTATE_INTERNAL_H

/*
 * Between the save states' own files (internal; savestate.h is what the rest
 * of the port calls):
 *   savestate.c     a state's contents (its chunks, the parts, the game's stack
 *                   and its guard, device pixels read late), capture and
 *                   restore, the requests and their serving at the park
 *   stateusable.c   whether a state loads here, and why not
 *   stateslots.c    the files written in the background, and the slots
 *   stateanchor.c   the anchor: the last safe point's state, kept in memory
 *   stateharness.c  the headless harness (savestate.h "Harness")
 * All of them run on the host side, the game parked, but for the writer
 * thread (stateslots.c), which only packs and writes what it is handed.
 */

#include <stddef.h>
#include <stdint.h>

#include "savestate.h"
#include "stateabout.h"
#include "statefile.h"

/* system/netplay.c (weak: tests link the state files without it). */
int netplayActive(void) __attribute__((weak));

/* ---- savestate.c ---- */

/* A line in the log ("state: ..."; tools/state_corpus.py and test_state_compat.py read some). What
 * the player sees is a short notice beside it (gpu.h presentNotice). */
void stateLog(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
/* XG_STATE_LOG: a line per park served. */
int stateLogOn(void);

/* A state's header for this build, the disc in the drive and the game now. body NULL: its hash is
 * left for later (the anchor's, hashed when a save writes it). */
void stateFillHeader(StateHeader* h, size_t bodySize, const uint8_t* body);
/* The description beside a state, taken with its picture while the game is parked. */
void stateFillAbout(StateAbout* about);
/* The display as the TV shows it (4:3), box-filtered to the thumbnail, from the VRAM the capture
 * just took: RGB888, malloc'd (NULL when out of memory). */
uint8_t* stateThumbnail(void);
/* The identity of the disc a state is made on (StateHeader.discId): path NULL, the disc in the
 * drive. 0 when it cannot be read. */
uint64_t stateDiscIdentity(const char* path);

/* The game as it is now (parked): the body, malloc'd; NULL when memory ran out. flags: a
 * portable save's STATE_FLAG_WIDE_FULL. */
uint8_t* stateCapture(size_t* size, uint32_t flags);
/* The same into *body (cap bytes, grown as needed: the anchor's buffer, reused), the device's
 * pixels copied behind the frame: they land in the body at the next stateLateBodyFinish (or
 * stateLateFinish, which also completes a rewind capture's), which stateLateBodyOwed says is still
 * to come. 0 with why (the buffer kept). A rewind capture still owed its own pixels is left as it
 * is: the two kinds' copies are apart, in the device and here. */
int stateCaptureLate(uint8_t** body, size_t* cap, size_t* size, int wideFull, char* why, size_t whySize);
int stateLateBodyOwed(void);
void stateLateBodyFinish(void);
/* 1 when neither set (a rewind capture's, the anchor body's) still has device copies in flight, so
 * stateLateFinish would not wait for the device; 0 while either does. */
int stateLateReady(void);
/* stateCapture, leaving the captures still owed their device pixels (the anchor, a rewind capture)
 * as they are: the checks' second capture at the same park (XG_TEST_STATE_ANCHOR_CHECK,
 * XG_TEST_REWIND_CHECK), beside what a run without the check has in flight there. Only in a build
 * with the test hooks (env.h XG_TEST_HOOKS). */
uint8_t* stateCaptureBeside(size_t* size, uint32_t flags);

/* A body checked chunk by chunk against what this build reads; 0 with why. */
int stateVerified(const StateHeader* h, const uint8_t* body, char* why, size_t size);

/* A save (load 0) or load of a file for the harness, written or loaded before the game goes on;
 * safe: at the first safe point. 0 when refused (with a note). */
int stateRequestFile(int load, const char* path, int safe);
/* A pending save to the slot dropped (the slot was deleted). */
void stateRequestDropSave(int slot);
/* Drop a pending save/anchor/rewind request, the old anchor, and rewind history on soft reset. */
void stateSoftReset(void);

/* ---- stateusable.c ---- */

/* In the drive or available as the other image of this release. */
int discAvailable(int disc);

/* Whether a state loads here (stateUsable): as it is, by conversion, or not at all. */
enum { LOADS_NOT, LOADS_RAW, LOADS_CONVERTED };
/* Checks a state against this build and the discs: LOADS_RAW when it loads as it is (with a body:
 * verified chunk by chunk), LOADS_CONVERTED when it is another build's, or one this installation
 * did not write, that this one converts (stateportable.h: its body is checked once converted),
 * LOADS_NOT with why. path: the state's file (the trailer of another build's). trusted: the file
 * carries this installation's MAC (statefile.h): a raw state is the game's memory and stack as they
 * were, as trusted as a program, so the raw path takes no other (xg-89ft.5). */
int stateUsable(const StateHeader* h, const uint8_t* body, const char* path, int trusted, char* why, size_t size);
/* The same with an already-read StateFileImage (serveLoad: reads the file once). */
int stateUsableImage(const StateHeader* h, const uint8_t* body, const StateFileImage* file, const char* path,
                     int trusted, char* why, size_t size);
/* Header-only check for untrusted slots in the slot list (T-04): checks engine, region, disc,
 * discId, and STATE_FLAG_PORTABLE without reading the XGCANON trailer or any schema file. */
int stateUsableHeaderOnly(const StateHeader* h, char* why, size_t size);
/* Whether a state of the other engine passes region, disc and discId checks (so switching engines
 * to load it makes sense). */
int stateUsableForOtherEngine(const StateHeader* h);
/* The last LOADS_NOT's reason in a few words, marked N_() (a notice's second line). */
const char* stateUsableRefusal(void);
/* The same for a state's file that could not be read (why: statefile.h's). */
const char* stateUnreadable(const char* why);
/* Whether this version of the port made a state: this build, another of the same version, or this one at another
 * load address (each has its own build id, statefile.h). One from before versions were recorded is another's. */
int stateThisVersions(const StateHeader* h);
/* Whether the last LOADS_NOT was for this alone: another version of the port made the state, and it has no trailer
 * (STATE_FLAG_PORTABLE) to convert it by, so only that version ever loads it. Its body is not looked at. 0 when
 * anything else refused it (the other engine or region, a disc that is not there, another disc image, a damaged
 * trailer), and when this version made it, or its version's schema is missing from the save folder, damaged or
 * not trusted: put back, that one converts it. */
int stateUsableOtherVersionOnly(void);

/* ---- stateslots.c ---- */

/* Writes a state in the background (sync: here, before going on). Takes the body (NULL: out of
 * memory, said). flags: the header's STATE_FLAG_* (PORTABLE: a trailer is required). slot: a slot's
 * save (1..STATE_SLOTS), whose state the new one replaces is kept (STATE_REPLACED); else 0. */
void stateWrite(const char* path, const char* what, uint8_t* body, size_t size, int sync, uint32_t flags, int slot);
/* A slot saved between safe points: the safe point's state (its header and body, taken: NULL is
 * out of memory, said) as the file's state, the game as it is now captured as the moment of the
 * save (statefile.h STATE_FLAG_EXACT). t0: when the save began, for the log. */
void stateWriteExact(const char* path, int slot, int sync, const StateHeader* safe, uint8_t* body, size_t size,
                     uint64_t t0);
/* What the write in the background is ("slot 3"), while it runs; else NULL. */
const char* stateWritePending(void);
/* The last write done (wait: waited for), its note shown, its memory freed. */
void stateWriteFinish(int wait);
/* A save over a slot a crash cut short, finished (once per run; before any slot is looked at). */
void stateSlotsRecover(void);

/* ---- stateanchor.c ---- */

/* Whether portable saves use anchors. Also used to prepare the readback buffer at boot. */
int stateAnchorEnabled(void);
/* On the host side of a park at a safe point: the anchor taken (stateServe REQ_ANCHOR). */
void stateAnchorTake(void);
/* A safe point passed (stateSafePark): 1 when the anchor is to be taken at it. */
int stateAnchorSafePoint(void);
/* Whether a slot saved now is saved at once with the anchor: one is held, and no safe point was
 * passed lately (the game is between them: a movie, an event, a prompt). */
int stateAnchorBetween(void);
/* A slot saved between safe points with the anchor (stateWriteExact). 0 when the anchor is gone
 * after all: the save goes on waiting for a safe point. */
int stateAnchorSaveExact(const char* path, int slot, int sync);
/* The game is on another timeline (a restart, a load): its anchors are not this one's past. */
void stateAnchorDrop(void);
/* The game went back to vblank `now` (a rewind): the anchors taken after it are its future. */
void stateAnchorRewound(uint32_t now);
/* After a raw load: the loaded file's own safe-point state is the anchor (a slot saved between safe
 * points puts the game back there, and a save may follow before any safe point). From the bytes the
 * load read and checked (file): a later save writes the anchor under this installation's MAC.
 * exact: the moment of the save was loaded (the game is between safe points). */
void stateAnchorFromFile(const StateFileImage* file, int exact);

/* ---- stateharness.c ---- */

/* At each vblank park: the harness's save or load due at this vblank asked for. */
void stateHarnessCheck(uint32_t vblank);
/* XG_STATE_RELOAD: each harness save loaded right back. */
int stateHarnessReload(void);

#endif /* PORT_SYSTEM_SAVESTATE_INTERNAL_H */
