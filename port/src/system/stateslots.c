/*
 * Save states: the files written in the background, and the slots
 * (savestate.h; savestate_internal.h). A save's state is captured on the
 * game's side of the park (savestate.c) and handed to a worker thread here,
 * which packs it, makes a portable slot's trailer (stateportable.h) and
 * writes the file (statefile.h). A save over a slot keeps the state it
 * replaced (slot<n>.replaced.xgs, "before the last save") until the next such
 * save. The slot list (F1 > Save states, the corner note) reads the files'
 * headers here.
 */

#define XG_STATE_DEFINE /* this file defines some: not weak here (savestate.h) */
#include "savestate.h"
#include "savestate_internal.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../gpu/gpu.h"
#include "cores.h"
#include "engine.h"
#include "l10n.h" /* N_: the notices (gpu.h presentNotice) */
#include "statecodec.h"
#include "stateportable.h"

static int selected = 1;

/* ---- writing files (a worker thread) ----------------------------------------------- */

typedef struct {
    char path[1100];
    char what[64]; /* "slot 3", "undo" */
    StateHeader header;
    uint8_t* thumb;
    uint8_t* body;
    int portable; /* require a portable trailer (stateportable.h) */
    int slot;     /* a slot's save (1..STATE_SLOTS): the state it replaces is kept (replacedPath); else 0 */
    uint8_t* exact; /* a slot saved between safe points: the moment itself (body: the anchor, the safe point before) */
    StateHeader exactHeader;
} Job;

static SDL_AtomicInt serial; /* stateSerial */
static SDL_Thread* worker;
static Job* job;
static SDL_AtomicInt jobDone;
static SDL_AtomicInt undone; /* undo direction when the two saves' timestamps are equal */
static SDL_AtomicInt jobGivenUp; /* the quit stopped waiting for the job (stateWriteQuit): it writes no file */
static char jobNote[400];
static int jobSaved, jobOutOfMemory; /* how the last write ended: its notice (finishJob) */

/* How long quitting waits for a write under way (stateWriteQuit): inside quit.c's QUIT_GRACE_MS (3 s),
 * which each step of the shutdown has to itself, with time to spare for the rest of this step. */
#define QUIT_WAIT_MS 2000

/* The state the last save over a slot replaced ("before the last save", STATE_REPLACED): one
 * file, slot<n>.replaced.xgs, its name saying the slot it was in. 0 without a slots' folder, or when
 * the name does not fit out's size: cut, it would name another file. */
static int replacedName(int slot, char* out, size_t size) {
    const char* dir = stateDir();
    if (dir == NULL) {
        return 0;
    }
    int n = snprintf(out, size, "%s/slot%d.replaced.xgs", dir, slot);
    return n >= 0 && (size_t)n < size;
}

/* The slot the kept state was in, with its path; 0 when none is kept. */
static int replacedPath(char* out, size_t size) {
    for (int slot = 1; slot <= STATE_SLOTS; slot++) {
        if (replacedName(slot, out, size) && SDL_GetPathInfo(out, NULL)) {
            return slot;
        }
    }
    return 0;
}

/* A slot's file, or the kept state's (STATE_REPLACED). */
static int slotFile(int slot, char* out, size_t size) {
    stateSlotsRecover();
    if (slot == STATE_REPLACED) {
        return replacedPath(out, size) != 0;
    }
    return stateSlotPath(slot, out, size);
}

/* After a save over a slot's state, the new state written and flushed beside the slot (fresh): the
 * slot's state becomes the kept one (STATE_REPLACED), the new one takes the slot, and a state kept
 * before from another slot goes. Nothing is removed before the new state is on disk (xg-89ft.32): a
 * crash or a power loss meanwhile leaves the slot's state, or the kept one and the new one. 0 with
 * why when the slot could not be switched (the slot then holds its state as before). */
static int keepReplaced(const Job* j, const char* fresh, char* why, size_t whySize) {
    char kept[1100], old[1100];
    if (!replacedName(j->slot, kept, sizeof kept)) {
        snprintf(why, whySize, "no folder for save states, or its path is too long to keep the slot's state");
        return 0;
    }
    if (!SDL_RenamePath(j->path, kept)) { /* (a state kept from this slot before is replaced) */
        snprintf(why, whySize, "cannot keep the slot's state as %.200s: %.60s", kept, SDL_GetError());
        return 0;
    }
    if (!SDL_RenamePath(fresh, j->path)) {
        snprintf(why, whySize, "cannot replace %.200s: %.60s", j->path, SDL_GetError());
        SDL_RenamePath(kept, j->path); /* the slot as it was */
        return 0;
    }
    for (int slot = 1; slot <= STATE_SLOTS; slot++) { /* one kept state: another slot's goes */
        if (slot != j->slot && replacedName(slot, old, sizeof old) && SDL_GetPathInfo(old, NULL)) {
            SDL_RemovePath(old);
        }
    }
    stateFileSyncFolder(j->path);
    return 1;
}

static int workerMain(void* arg) {
    Job* j = arg;
    char why[300], fresh[1110];
    StatePortable portable;
    if (j->exact != NULL) {
        j->header.bodyHash = stateHash(j->body, (size_t)j->header.bodySize, 0); /* the anchor's, left for here */
    }
    int carried = j->portable && statePortableMake(j->body, (size_t)j->header.bodySize, &portable, why, sizeof why);
    /* A slot that holds a state: the new one is written beside it first, and only then takes its
     * place (keepReplaced). */
    int over = j->slot >= 1 && SDL_GetPathInfo(j->path, NULL);
    snprintf(fresh, sizeof fresh, "%s.new", j->path);
    int givenUp = SDL_GetAtomicInt(&jobGivenUp) != 0; /* (no file begun once the quit has stopped waiting) */
    if (givenUp) {
        snprintf(why, sizeof why, "the game quit before it was written");
    }
    int ok = (!j->portable || carried) && !givenUp &&
             stateFileWriteExact(over ? fresh : j->path, &j->header, j->thumb, j->body, carried ? &portable : NULL,
                                 j->exact != NULL ? &j->exactHeader : NULL, j->exact, why, sizeof why);
    if (ok && over) {
        if (keepReplaced(j, fresh, why, sizeof why)) {
            SDL_SetAtomicInt(&undone, 0);
        } else {
            SDL_RemovePath(fresh);
            ok = 0;
        }
    }
    if (ok) {
        if (j->exact != NULL) {
            /* The moment loads where this build's addresses are: in this run alone when they move (and
             * any later start loads the safe point before it, as another version does). Each fits the
             * corner note's 63 characters (present.c). */
            int earlier = j->exactHeader.vblank > j->header.vblank
                              ? (int)(((uint64_t)(j->exactHeader.vblank - j->header.vblank) + 59) / 60)
                              : 0;
            if (stateAddressesMove()) {
                snprintf(jobNote, sizeof jobNote, "State saved (%s). A restart loads it from %d s earlier", j->what,
                         earlier);
            } else {
                snprintf(jobNote, sizeof jobNote, "State saved (%s). Other versions load it from %d s earlier",
                         j->what, earlier);
            }
        } else {
            snprintf(jobNote, sizeof jobNote, "State saved (%s)", j->what);
        }
    } else {
        snprintf(jobNote, sizeof jobNote, "State not saved (%s): %s", j->what, why);
    }
    jobSaved = ok;
    jobOutOfMemory = !ok && strcmp(why, "out of memory") == 0;
    if (carried) {
        statePortableFree(&portable);
    }
    SDL_AddAtomicInt(&serial, 1);
    SDL_SetAtomicInt(&jobDone, 1);
    return 0;
}

/* A save that did not happen: its notice, reason a few words marked N_(). */
static void notSaved(int slot, const char* reason) {
    if (slot > 0) {
        presentNoticeWhy(reason, N_("Cannot save to slot %d"), slot);
    } else {
        presentNoticeWhy(reason, N_("State not saved"));
    }
}

/* The last write done: its notice shown, its memory freed. */
static void finishJob(int wait) {
    if (job == NULL || (!wait && SDL_GetAtomicInt(&jobDone) == 0)) {
        return;
    }
    if (worker != NULL) {
        SDL_WaitThread(worker, NULL);
        worker = NULL;
    }
    fprintf(stderr, "state: %s\n", jobNote);
    if (strcmp(job->what, "undo") != 0) {
        if (jobSaved && job->slot > 0) {
            presentNotice(N_("Saved to slot %d"), job->slot);
        } else if (jobSaved) {
            presentNotice(N_("State saved"));
        } else {
            notSaved(job->slot, jobOutOfMemory ? N_("Out of memory") : N_("The file cannot be written"));
        }
    }
    free(job->thumb);
    free(job->body);
    free(job->exact);
    free(job);
    job = NULL;
    SDL_SetAtomicInt(&jobDone, 0);
}

/* Quitting while a write is under way (a slot saved just before the quit: its portable trailer, its
 * packing and its flush to the disk can take a second or more on a busy machine). The quit waits for
 * it, at most QUIT_WAIT_MS, so that the slot holds the whole new state or still the one before. Run
 * at exit (finishAtExit; a shutdown step before SDL_Quit may call it first), polling the job: quit.c
 * has run SDL_Quit by then, after which SDL3 treats the thread as an invalid object and SDL_WaitThread
 * returns at once (workers.c). That is how the exit used to cut a slot's write short, leaving only its
 * .tmp, after printing the job's note before the worker had written it (an empty "state: " line) and
 * freeing the job under it. A write still under way when the wait ends is given up: it begins no
 * file, its partial one goes (the worker's rename of it then fails, or came first and the slot is
 * whole; a .tmp left anyway, open on Windows or begun just after, goes at the next start:
 * stateSlotsRecover), and the slot keeps what it held. */
void stateWriteQuit(void) {
    if (job == NULL) {
        return;
    }
    if (SDL_GetAtomicInt(&jobDone) == 0) {
        fprintf(stderr, "state: quitting while %s is being written: waiting for it (at most %d ms)\n", job->what,
                QUIT_WAIT_MS);
        uint64_t t0 = SDL_GetTicks(); /* (both readings on one side of SDL_Quit: it resets the count) */
        while (SDL_GetAtomicInt(&jobDone) == 0 && SDL_GetTicks() - t0 < QUIT_WAIT_MS) {
            SDL_Delay(5);
        }
        unsigned long long waited = (unsigned long long)(SDL_GetTicks() - t0);
        if (SDL_GetAtomicInt(&jobDone) == 0) {
            SDL_SetAtomicInt(&jobGivenUp, 1);
            char part[1120];
            snprintf(part, sizeof part, "%s.tmp", job->path);
            SDL_RemovePath(part);
            snprintf(part, sizeof part, "%s.new.tmp", job->path);
            SDL_RemovePath(part);
            fprintf(stderr, "state: %s still being written after %llu ms: given up\n", job->what, waited);
            if (strcmp(job->what, "undo") != 0) {
                stateLog("State not saved (%s): the game quit before it was written", job->what);
            }
            job = NULL; /* (the worker's until the process ends: never freed under it) */
            worker = NULL;
            return;
        }
        fprintf(stderr, "state: %s written %llu ms into the quit\n", job->what, waited);
    }
    finishJob(1);
}

static void finishAtExit(void) {
    stateWriteQuit();
}

/* A write's job, the one before finished first; NULL when out of memory. */
static Job* newJob(const char* path, const char* what) {
    static int registered;
    stateSlotsRecover(); /* (before the first job: what it finds is no job's) */
    finishJob(1);
    if (!registered) {
        registered = 1;
        atexit(finishAtExit);
    }
    Job* j = calloc(1, sizeof(Job));
    if (j != NULL) {
        snprintf(j->path, sizeof j->path, "%s", path);
        snprintf(j->what, sizeof j->what, "%s", what);
    }
    return j;
}

static void startJob(Job* j, int sync);

void stateWrite(const char* path, const char* what, uint8_t* body, size_t size, int sync, uint32_t flags,
                int slot) {
    if (body == NULL) {
        if (strcmp(what, "undo") != 0) {
            stateLog("State not saved (%s): out of memory", what);
            notSaved(slot, N_("Out of memory"));
        } else {
            fprintf(stderr, "state: the undo state not saved: out of memory\n");
        }
        return;
    }
    Job* j = newJob(path, what);
    if (j == NULL) {
        free(body);
        stateLog("State not saved (%s): out of memory", what);
        notSaved(slot, N_("Out of memory"));
        return;
    }
    stateFillHeader(&j->header, size, body);
    j->thumb = stateThumbnail();
    j->body = body;
    j->portable = (flags & STATE_FLAG_PORTABLE) != 0;
    j->slot = slot;
    j->header.flags |= flags;
    fprintf(stderr, "state: saving %s at vblank %u (audio dump frame %llu)\n", path, j->header.vblank,
            (unsigned long long)j->header.dumpFrames);
    startJob(j, sync);
}

static void startJob(Job* j, int sync) {
    job = j;
    if (sync) {
        workerMain(j);
        finishJob(1);
        return;
    }
    worker = hostThreadCreate(workerMain, "state write", j);
    if (worker == NULL) {
        workerMain(j);
        finishJob(1);
    }
}

void stateWriteExact(const char* path, int slot, int sync, const StateHeader* safe, uint8_t* body, size_t size,
                     uint64_t t0) {
    char what[64];
    snprintf(what, sizeof what, "slot %d", slot);
    Job* j = body != NULL ? newJob(path, what) : NULL;
    if (j == NULL) {
        free(body);
        stateLog("State not saved (%s): out of memory", what);
        notSaved(slot, N_("Out of memory"));
        return;
    }
    size_t now;
    j->exact = stateCapture(&now, 0);
    if (j->exact == NULL) {
        free(body);
        free(j); /* (never started: newJob finished the job before) */
        stateLog("State not saved (%s): out of memory", what);
        notSaved(slot, N_("Out of memory"));
        return;
    }
    stateFillHeader(&j->exactHeader, now, j->exact);
    j->thumb = stateThumbnail(); /* the picture at the save */
    j->header = *safe;
    j->header.savedAt = j->exactHeader.savedAt;
    j->header.bodySize = size;
    j->body = body;
    j->portable = 1;
    j->slot = slot;
    fprintf(stderr, "state: saving %s at vblank %u (audio dump frame %llu), with the safe point of vblank %u\n",
            path, j->exactHeader.vblank, (unsigned long long)j->exactHeader.dumpFrames, j->header.vblank);
    if (stateLogOn()) {
        fprintf(stderr, "state: captured %zu bytes in %.2f ms\n", now, (double)(SDL_GetTicksNS() - t0) * 1e-6);
    }
    startJob(j, sync);
}

const char* stateWritePending(void) {
    return job != NULL && SDL_GetAtomicInt(&jobDone) == 0 ? job->what : NULL;
}

void stateWriteFinish(int wait) {
    finishJob(wait);
}

/* ---- a save a crash cut short ---------------------------------------------------------------- */

/* A save over a slot writes the new state beside it (slot<n>.xgs.new, whole and flushed before it
 * takes that name), then renames the slot's state to the kept one and the new one into the slot
 * (keepReplaced). A crash or a power loss between those steps leaves the new state beside the slot:
 * with the slot's state still there, or with the slot empty and its state already kept. Either way
 * the save is finished now (the slot's state, if still there, becomes the kept one: Shift+F7 brings
 * it back), once per run before the slots are first looked at or written. Nothing is removed: a .new
 * that is no state file stays (the next save over the slot replaces it), and so does a state kept
 * from another slot (the next save over a slot drops it). 1 when the slot changed. */
static int recoverSlot(int slot) {
    char path[1100], fresh[1110], kept[1100];
    if (!stateSlotPath(slot, path, sizeof path) || !replacedName(slot, kept, sizeof kept)) {
        return 0;
    }
    snprintf(fresh, sizeof fresh, "%s.new", path);
    if (!SDL_GetPathInfo(fresh, NULL)) {
        return 0;
    }
    StateFileImage img;
    char why[300];
    if (!stateFileImageRead(fresh, &img, why, sizeof why)) {
        return 0;
    }
    if (!img.trusted) {
        fprintf(stderr, "state: %s: not saved by this installation, left aside\n", fresh);
        stateFileImageFree(&img);
        return 0;
    }
    StateHeader h;
    uint8_t* body = NULL;
    int ok = stateFileImageStored(&img, &h, &body, why, sizeof why);
    free(body);
    /* The stored body ends before the trailer needed for conversion. */
    if (ok && (h.flags & STATE_FLAG_PORTABLE)) {
        StatePortable trailer;
        ok = stateFileImagePortable(&img, &trailer, why, sizeof why);
        statePortableFree(&trailer);
    }
    stateFileImageFree(&img);
    if (!ok) {
        fprintf(stderr, "state: %s: cannot finish the save a crash cut short: %s\n", fresh, why);
        return 0;
    }
    int had = SDL_GetPathInfo(path, NULL);
    if (had && !SDL_RenamePath(path, kept)) {
        fprintf(stderr, "state: %s: the save a crash cut short stays beside it: %s\n", path, SDL_GetError());
        return 0;
    }
    if (!SDL_RenamePath(fresh, path)) {
        fprintf(stderr, "state: %s: cannot finish the save a crash cut short: %s\n", path, SDL_GetError());
        if (had) {
            SDL_RenamePath(kept, path); /* the slot as it was */
        }
        return 0;
    }
    stateFileSyncFolder(path);
    fprintf(stderr, "state: slot %d: the save a crash cut short is finished (%s)\n", slot,
            had ? "the state it replaced is kept" : "its state was already kept");
    return 1;
}

/* A write a crash, a power loss or a quit that stopped waiting cut short (stateWriteQuit) leaves its
 * partial file, slot<n>.xgs.tmp (slot<n>.xgs.new.tmp for a save over a state; undo.xgs.tmp): never
 * renamed into place, it is no state, and it goes here, before this run writes any. */
static void dropPartial(int slot) {
    char path[1100], part[1120];
    if (!stateSlotPath(slot, path, sizeof path)) {
        return;
    }
    for (int k = 0; k < 2; k++) {
        snprintf(part, sizeof part, k == 0 ? "%s.tmp" : "%s.new.tmp", path);
        if (SDL_GetPathInfo(part, NULL) && SDL_RemovePath(part)) {
            fprintf(stderr, "state: removed %s, a write cut short\n", part);
        }
    }
}

void stateSlotsRecover(void) {
    static int done;
    if (done) {
        return;
    }
    done = 1;
    int changed = 0;
    dropPartial(0); /* (the undo state's) */
    for (int slot = 1; slot <= STATE_SLOTS; slot++) {
        dropPartial(slot);
        changed |= recoverSlot(slot);
    }
    if (changed) {
        SDL_AddAtomicInt(&serial, 1);
    }
}

/* ---- the slots ------------------------------------------------------------------------- */

/* What the slot list found in a state file by reading it whole: kept per file while its size and time
 * stay, and only when it was good, as a read that failed may pass the next time. A load checks the bytes
 * it loads itself (serveLoad); this only says what the list shows. */
typedef struct {
    char path[1100];
    int64_t size;
    SDL_Time modified;
    int trusted, whole; /* trustedFile, wholeFile: whole 0 unknown, 1 intact, -1 damaged */
    char wholeWhy[160];
} FileSeen;

static FileSeen fileSeen[STATE_SLOTS + 2];

/* The file's entry, nothing found yet when it is new or has changed; NULL when there is no file. */
static FileSeen* seenFile(const char* path) {
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(path, &info)) {
        return NULL;
    }
    int at = -1;
    for (int i = 0; i < (int)(sizeof fileSeen / sizeof fileSeen[0]); i++) {
        if (strcmp(fileSeen[i].path, path) == 0) {
            if (fileSeen[i].size == (int64_t)info.size && fileSeen[i].modified == info.modify_time) {
                return &fileSeen[i];
            }
            at = i;
            break;
        }
        if (at < 0 && fileSeen[i].path[0] == '\0') {
            at = i;
        }
    }
    FileSeen* s = &fileSeen[at < 0 ? 0 : at];
    snprintf(s->path, sizeof s->path, "%s", path);
    s->size = (int64_t)info.size;
    s->modified = info.modify_time;
    s->trusted = s->whole = 0;
    s->wholeWhy[0] = '\0';
    return s;
}

/* Whether a state file carries this installation's MAC. */
static int trustedFile(const char* path) {
    FileSeen* s = seenFile(path);
    if (s != NULL && !s->trusted) {
        s->trusted = stateFileTrusted(path);
    }
    return s != NULL && s->trusted;
}

/* Whether its body is there and undamaged; 0 with why. Checks streaming one block
 * at a time so untrusted non-portable slots never allocate a 128 MiB body buffer,
 * and caches deterministic format/damage refusals while the file stays as it is. */
static int wholeFile(const char* path, char* why, size_t size) {
    FileSeen* s = seenFile(path);
    if (s != NULL && s->whole == 1) {
        return 1;
    }
    if (s != NULL && s->whole < 0) {
        snprintf(why, size, "%s", s->wholeWhy);
        return 0;
    }
    int whole = stateFileCheckStored(path, why, size);
    if (s != NULL) {
        if (whole) {
            s->whole = 1;
        } else if (strcmp(why, "the file cannot be read") != 0 && strcmp(why, "out of memory") != 0) {
            s->whole = -1;
            snprintf(s->wholeWhy, sizeof s->wholeWhy, "%s", why);
        }
    }
    return whole;
}

/* Show the location and game clock of the moment this build loads. The slot list also
 * shows how much earlier the safe point is, even when only that safe point can load. */
static int selectSlotMoment(const char* path, StateHeader* h, int trusted, int* earlier) {
    StateHeader moment;
    if (!(h->flags & STATE_FLAG_EXACT) || !stateFileReadExactHeader(path, &moment)) {
        return 0;
    }
    if (earlier != NULL) {
        *earlier = moment.vblank > h->vblank ? (int)(((uint64_t)(moment.vblank - h->vblank) + 59) / 60) : 0;
    }
    if (!trusted || memcmp(moment.buildId, stateBuildId(), sizeof moment.buildId) != 0) {
        return 0;
    }
    h->vblank = moment.vblank;
    h->playTime = moment.playTime;
    memcpy(h->label, moment.label, sizeof h->label);
    return 1;
}

void stateDateText(int64_t savedAt, char* out, size_t size) {
    time_t t = (time_t)savedAt;
    struct tm tmv;
#ifdef _WIN32
    int ok = localtime_s(&tmv, &t) == 0;
#else
    int ok = localtime_r(&t, &tmv) != NULL;
#endif
    if (!ok || strftime(out, size, "%Y-%m-%d %H:%M", &tmv) == 0) {
        snprintf(out, size, "-");
    }
}

/* The selected slot (the slot keys, pad.c): its place and when it was saved, or why it cannot load, as the
 * slot list has them, for its notice; the log has the whole. */
static void describe(int slot) {
    XgStateInfo s;
    if (!stateSlotInfo(slot, &s)) {
        fprintf(stderr, "state: slot %d: empty\n", slot);
        presentNotice(N_("Slot %d: Empty"), slot);
        return;
    }
    stateInfoFree(&s); /* (its picture is the list's) */
    char when[32];
    stateDateText(s.savedAt, when, sizeof when);
    fprintf(stderr, "state: slot %d: %s, Disc %d, %s%s%s\n", slot, when, s.disc, s.label,
            !s.usable ? ": cannot load: " : s.otherBuild ? ": it converts" : "", s.why);
    if (s.usable) {
        presentNotice(N_("Slot %d: %s\n%s"), slot, s.label, when);
    } else {
        presentNoticeWhy(s.refusal, NC_("save state", "Slot %d: %s"), slot, s.label); /* (a card's is another) */
    }
}

int stateSelectedSlot(void) {
    return selected;
}

void stateSelectSlot(int slot) {
    while (slot < 1) {
        slot += STATE_SLOTS;
    }
    selected = (slot - 1) % STATE_SLOTS + 1;
}

void stateNoteSlot(void) {
    describe(selected);
}

int stateSerial(void) {
    return SDL_GetAtomicInt(&serial);
}

int stateSlotInfo(int slot, XgStateInfo* out) {
    char path[1100];
    StateHeader h;
    memset(out, 0, sizeof(*out));
    if (!slotFile(slot, path, sizeof path) || !stateFileReadHeader(path, &h, &out->thumb)) {
        return 0;
    }
    out->exists = 1;
    int same = memcmp(h.buildId, stateBuildId(), 16) == 0;
    int trusted = same && trustedFile(path);
    out->usable = stateUsable(&h, NULL, path, trusted, out->why, sizeof out->why) != LOADS_NOT;
    if (!out->usable) {
        out->refusal = stateUsableRefusal();
        out->otherVersionOnly = slot != STATE_UNDO && stateUsableOtherVersionOnly();
        if (out->otherVersionOnly && !wholeFile(path, out->why, sizeof out->why)) {
            out->otherVersionOnly = 0; /* (its version cannot load it either: the file is why) */
            out->refusal = stateUnreadable(out->why);
        }
    }
    /* A state of this build that this installation did not write converts as another build's does
     * (its list entry says so as for another build's) */
    out->otherBuild = !trusted;
    out->portable = (h.flags & STATE_FLAG_PORTABLE) != 0;
    out->exact = selectSlotMoment(path, &h, trusted, &out->earlier);
    snprintf(out->appVersion, sizeof out->appVersion, "%s", h.appVersion);
    out->savedAt = h.savedAt;
    out->disc = (int)h.disc;
    out->vblank = h.vblank;
    out->playTime = h.playTime;
    snprintf(out->label, sizeof out->label, "%s", h.label);
    out->thumbW = out->thumb != NULL ? (int)h.thumbW : 0;
    out->thumbH = out->thumb != NULL ? (int)h.thumbH : 0;
    return 1;
}

void stateInfoFree(XgStateInfo* info) {
    free(info->thumb);
    info->thumb = NULL;
}

/* The states that only another version loads (XgStateInfo.otherVersionOnly): how many there are, or with
 * `remove` how many were deleted. */
static int otherVersionStates(int remove) {
    int count = 0;
    for (int slot = 0; slot <= STATE_REPLACED; slot++) {
        XgStateInfo info;
        int only = stateSlotInfo(slot, &info) && info.otherVersionOnly;
        stateInfoFree(&info);
        count += only && (!remove || stateDeleteSlot(slot));
    }
    return count;
}

int stateDeleteOtherVersions(void) {
    finishJob(1); /* (a save over one of them: the new state is no other version's) */
    return otherVersionStates(1);
}

int stateUpdateNote(const char* before, const char* now, char* out, size_t size,
                    const char* (*translate)(const char* english)) {
#define T(s) (translate != NULL ? translate(s) : (s))
    int only = otherVersionStates(0);
    out[0] = '\0';
    if (only == 1) {
        snprintf(out, size,
                 T(N_("The app's version changed (%s to %s).\n\nOne save state loads only in the version that made "
                      "it: it was saved during a movie, a prompt or a memory card access, or before save states "
                      "carried over to later versions. It is kept; F1 > Save states can delete it.\n\nMemory card "
                      "saves are not affected.")),
                 before, now);
    } else if (only > 1) {
        snprintf(out, size,
                 T(N_("The app's version changed (%s to %s).\n\n%d save states load only in the versions that made "
                      "them: they were saved during a movie, a prompt or a memory card access, or before save states "
                      "carried over to later versions. They are kept; F1 > Save states can delete them.\n\nMemory card "
                      "saves are not affected.")),
                 before, now, only);
    }
    return only;
#undef T
}

int stateDeleteSlot(int slot) {
    char path[1100];
    if (!slotFile(slot, path, sizeof path)) {
        return 0;
    }
    stateRequestDropSave(slot);
    if (job != NULL && strcmp(job->path, path) == 0) {
        finishJob(1);
    }
    int ok = SDL_RemovePath(path);
    if (!ok && slot >= 1 && slot <= STATE_SLOTS) {
        stateLog("Cannot delete slot %d: %s", slot, SDL_GetError());
        presentNoticeWhy(N_("The file cannot be written"), N_("Slot %d"), slot);
    }
    SDL_AddAtomicInt(&serial, 1);
    return ok;
}

int stateReplacedSlot(void) {
    char path[1100];
    stateSlotsRecover();
    return replacedPath(path, sizeof path);
}

#ifdef XG_STATE_SLOTS_TEST
bool stateSlotsTestRename(const char* from, const char* to);
#define undoRename stateSlotsTestRename
#else
#define undoRename SDL_RenamePath
#endif

int stateUndoSave(void) {
    char kept[1100], path[1100], aside[1108];
    finishJob(1);
    stateSlotsRecover();
    int slot = replacedPath(kept, sizeof kept);
    if (slot == 0 || !stateSlotPath(slot, path, sizeof path)) {
        stateLog("No save to undo");
        presentNotice(N_("No save to undo"));
        return 0;
    }
    /* The two change places, so the same again puts the newer state back. */
    snprintf(aside, sizeof aside, "%s.aside", kept);
    int both = SDL_GetPathInfo(path, NULL);
    int movedAside = both && undoRename(path, aside);
    int installed = (!both || movedAside) && undoRename(kept, path);
    int ok = installed && (!both || undoRename(aside, kept));
    SDL_AddAtomicInt(&serial, 1);
    if (!ok) {
        char why[256];
        SDL_strlcpy(why, SDL_GetError(), sizeof why);
        if (movedAside && !installed) {
            undoRename(aside, path);
        } else if (installed && both) {
            /* The third rename failed: the slot holds the older state and the newer one is at
             * .aside, where nothing looks. Put both back. */
            if (undoRename(path, kept)) {
                undoRename(aside, path);
            }
        }
        stateLog("Cannot undo the save to slot %d: %s", slot, why);
        presentNoticeWhy(N_("The file cannot be written"), N_("Cannot undo the save to slot %d"), slot);
        return 0;
    }
    StateHeader now, other;
    int older = !SDL_GetAtomicInt(&undone);
    if (!both) {
        older = 1;
    } else if (stateFileReadHeader(path, &now, NULL) && stateFileReadHeader(kept, &other, NULL) &&
               now.savedAt != other.savedAt) {
        older = now.savedAt < other.savedAt;
    }
    SDL_SetAtomicInt(&undone, older && both);
    if (!older) {
        stateLog("Slot %d has its newer state again (Shift+F7 again: the one before)", slot);
        presentNotice(N_("Save to slot %d redone"), slot);
        return -slot;
    }
    if (both) {
        stateLog("Slot %d is as it was before the last save over it (Shift+F7 again: the newer state)", slot);
    } else {
        stateLog("Slot %d is as it was before the last save over it", slot);
    }
    presentNotice(N_("Save to slot %d undone"), slot);
    return slot;
}

