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

#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif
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
#include "filewrite.h"
#include "l10n.h" /* N_: the notices (gpu.h presentNotice) */
#include "release.h"
#include "statecodec.h"
#include "stateportable.h"
#include "uihooks.h" /* the settings menu: uiPlaceOfState */
#ifdef __ANDROID__
#include "android.h"
#endif

#ifdef VERSION_JP
#define SLOT_REGION "JP"
#else
#define SLOT_REGION "US"
#endif

static int selected = 1;

/* ---- writing files (a worker thread) ----------------------------------------------- */

typedef struct {
    char path[1100];
    char what[64]; /* "slot 3", "undo" */
    StateHeader header;
    StateAbout about;
    uint8_t* thumb;
    uint8_t* body;
    int portable; /* require a portable trailer (stateportable.h) */
    int slot;     /* a slot's save (1..STATE_SLOTS): the state it replaces is kept (replacedPath); else 0 */
    uint8_t* exact; /* a slot saved between safe points: the moment itself (body: the anchor, the safe point before) */
    StateHeader exactHeader;
    const char* failure; /* a notice key for the game thread, NULL on success */
    int showFolder;
} Job;

static SDL_AtomicInt serial; /* stateSerial */
static SDL_Thread* worker;
static Job* job;
static SDL_AtomicInt jobDone;
static SDL_AtomicInt undone; /* undo direction when the two saves' timestamps are equal */
static SDL_AtomicInt jobGivenUp; /* the quit stopped waiting for the job (stateWriteQuit): it writes no file */
static char jobNote[400];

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
        snprintf(why, whySize, "%s", stateDir() ? STATE_PATH_LONG : "no folder for save states");
        return 0;
    }
    if (!writeReplace(j->path, kept)) { /* (a state kept from this slot before is replaced) */
        const char* problem = stateWriteProblem(errno);
        if (problem) snprintf(why, whySize, "%s", problem);
        else snprintf(why, whySize, "cannot keep the slot's state as %.200s: %.60s", kept, SDL_GetError());
        return 0;
    }
    if (!writeReplace(fresh, j->path)) {
        const char* problem = stateWriteProblem(errno);
        if (problem) snprintf(why, whySize, "%s", problem);
        else snprintf(why, whySize, "cannot replace %.200s: %.60s", j->path, SDL_GetError());
        writeReplace(kept, j->path); /* the slot as it was */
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

/* Undo and the single kept state span slots. All their writers, including
 * recovery, use one lock for the folder. No lock across a worker join. */
static int lockSlots(WriteLock* lock) {
    const char* dir = stateDir();
    char path[1120];
    if (dir == NULL) return 0;
    snprintf(path, sizeof path, "%s/slots.lock", dir);
    return writeLock(lock, path, 1);
}

static int cancelled(void) {
    return SDL_GetAtomicInt(&jobGivenUp) != 0;
}

static int recoverSlot(int slot);

/* Never pass the worker's diagnostic to the overlay. It may include a path,
 * an image ID, or system text in a different language from the game. */
static const char* saveFailure(Job* j, const char* why, int preparing) {
    if (!strcmp(why, "out of memory")) return N_("Out of memory");
    if (!strcmp(why, STATE_NO_SPACE)) return N_("Not enough disk space");
    if (!strcmp(why, STATE_NO_ACCESS) || !strcmp(why, STATE_READ_ONLY)) {
        j->showFolder = 1;
        return !strcmp(why, STATE_READ_ONLY) ? N_("The drive is read-only") : N_("Write access denied");
    }
    if (!strcmp(why, STATE_IN_USE)) return N_("The save file is in use");
    if (!strcmp(why, STATE_PATH_LONG) || !strcmp(why, "the schema's path is too long"))
        return N_("The file's path is too long");
    if (!strcmp(why, "no folder for save states")) return N_("No folder for save states");
    if (!strcmp(why, "cannot lock the save state folder")) return N_("Cannot lock the save folder");
    if (!strcmp(why, "cannot finish the earlier save")) return N_("Could not finish the previous save");
    if (!strcmp(why, "the game quit before it was written")) return N_("The game is closing");
    if (!strcmp(why, "the save state is too large")) return N_("This save state file is too large.");
    if (!strcmp(why, "cannot sign the save state")) return N_("Could not sign the save state");
    if (preparing) {
        if (strstr(why, "does not describe it:") || strstr(why, "it was read from another image"))
            return N_("The save schema does not match this build");
        if (strstr(why, "this build has no state schema")) return N_("This build has no state schema");
        if (!strcmp(why, "it was not saved at a safe point")) return N_("No safe point to save at");
        if (strncmp(why, "cannot write ", 13) && strncmp(why, "cannot replace ", 15))
            return N_("Could not prepare the save state");
    }
    return N_("The file cannot be written");
}

static int workerMain(void* arg) {
    Job* j = arg;
    char why[300], fresh[1110];
    StatePortable portable;
    if (j->exact != NULL) {
        j->header.bodyHash = stateHash(j->body, (size_t)j->header.bodySize, 0); /* the anchor's, left for here */
    }
    int carried = j->portable && statePortableMake(j->body, (size_t)j->header.bodySize, &portable, why, sizeof why);
    /* A named file outside the slots folder can still be saved with
     * settings disabled. Only a slot or the undo state needs the lock. */
    WriteLock lock;
    const char* dir = stateDir();
    int managed = j->slot > 0 || (dir && !strncmp(j->path, dir, strlen(dir)) && j->path[strlen(dir)] == '/');
    int ok = !j->portable || carried;
    int locked = ok && managed && lockSlots(&lock);
    if (ok && managed && !locked) {
        const char* problem = dir ? stateWriteProblem(errno) : "no folder for save states";
        snprintf(why, sizeof why, "%s", problem ? problem : "cannot lock the save state folder");
        ok = 0;
    }
    if (cancelled()) {
        snprintf(why, sizeof why, "the game quit before it was written");
        ok = 0;
    }
    /* A different process may have crashed since our startup recovery. */
    if (ok && j->slot > 0 && recoverSlot(j->slot) < 0) {
        snprintf(why, sizeof why, "cannot finish the earlier save");
        ok = 0;
    }
    int over = ok && j->slot > 0 && SDL_GetPathInfo(j->path, NULL);
    snprintf(fresh, sizeof fresh, "%s.new", j->path);
    StateSlotWrite written = {.cancelled = cancelled};
    ok = ok && stateFileWriteSlot(over ? fresh : j->path, &j->header, j->thumb, j->body, carried ? &portable : NULL,
                                 j->exact ? &j->exactHeader : NULL, j->exact, &written, why, sizeof why);
    if (ok && over) {
        if (keepReplaced(j, fresh, why, sizeof why)) {
            SDL_SetAtomicInt(&undone, 0);
        } else {
            SDL_RemovePath(fresh);
            ok = 0;
        }
    }
    if (ok && managed && !cancelled() && !stateAboutWrite(dir, j->path, stateAboutKey(written.header), &j->about)) {
        fprintf(stderr, "state: cannot write the description for %s\n", j->what);
    }
    if (locked) writeUnlock(lock);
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
        j->failure = saveFailure(j, why, j->portable && !carried);
        snprintf(jobNote, sizeof jobNote, "State not saved (%s): %s", j->what, why);
    }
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

/* The notice is logged too. Name states/US or states/JP, or just a custom
 * folder's last component. Keep account names and parent directories out. */
static void folderFailure(const Job* j) {
    char dir[sizeof j->path], name[64];
    size_t n = writeFolderLength(j->path);
    memcpy(dir, j->path, n);
    while (n && (dir[n - 1] == '/' || dir[n - 1] == '\\')) --n;
    dir[n] = 0;
    const char* leaf = dir + writeFolderLength(dir);
    if (n >= 9 && !strcmp(dir + n - 9, "states/" SLOT_REGION) &&
        (n == 9 || dir[n - 10] == '/' || dir[n - 10] == '\\')) leaf = "states/" SLOT_REGION;
    SDL_utf8strlcpy(name, *leaf ? leaf : ".", sizeof name);
    for (char* p = name; *p; ++p) {
        if ((unsigned char)*p < ' ') *p = ' ';
    }
    if (j->slot > 0) presentNoticeWhy(j->failure, N_("Cannot save to slot %d (%s)"), j->slot, name);
    else presentNoticeWhy(j->failure, N_("State not saved (%s)"), name);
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
        if (job->showFolder) {
            folderFailure(job);
        } else if (job->failure) {
            notSaved(job->slot, job->failure);
        } else if (job->slot > 0) {
            presentNotice(N_("Saved to slot %d"), job->slot);
        } else {
            presentNotice(N_("State saved"));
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
 * freeing the job under it. The worker checks for cancellation again after
 * flushing. Only it knows its staging name. Recovery drops a leftover. */
static void exportQuitWait(void);

void stateWriteQuit(void) {
    if (job == NULL) {
        exportQuitWait();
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
            fprintf(stderr, "state: %s still being written after %llu ms: given up\n", job->what, waited);
            if (strcmp(job->what, "undo") != 0) {
                stateLog("State not saved (%s): the game quit before it was written", job->what);
            }
            job = NULL; /* (the worker's until the process ends: never freed under it) */
            worker = NULL;
            exportQuitWait();
            return;
        }
        fprintf(stderr, "state: %s written %llu ms into the quit\n", job->what, waited);
    }
    finishJob(1);
    exportQuitWait();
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
    stateFillAbout(&j->about);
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
    stateFillAbout(&j->about);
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
 * it back), before first use and again before changing a slot. Nothing is removed: a .new
 * that is no state file stays (the next save over the slot replaces it), and so does a state kept
 * from another slot (the next save over a slot drops it). 1 when the slot changed, -1 if a whole save
 * could not be installed: never overwrite it while it is waiting to be recovered. */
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
    if (had && !writeReplace(path, kept)) {
        fprintf(stderr, "state: %s: the save a crash cut short stays beside it: %s\n", path, SDL_GetError());
        return -1;
    }
    if (!writeReplace(fresh, path)) {
        fprintf(stderr, "state: %s: cannot finish the save a crash cut short: %s\n", path, SDL_GetError());
        if (had) {
            writeReplace(kept, path); /* the slot as it was */
        }
        return -1;
    }
    stateFileSyncFolder(path);
    fprintf(stderr, "state: slot %d: the save a crash cut short is finished (%s)\n", slot,
            had ? "the state it replaced is kept" : "its state was already kept");
    return 1;
}

/* The folder lock excludes live slot writers. Remove just their staging
 * names (including those used before unique names), never an export. */
static SDL_EnumerationResult SDLCALL dropPartial(void* unused, const char* dir, const char* name) {
    (void)unused;
    const char* p = name;
    if (!strncmp(p, "undo.xgs", 8)) {
        p += 8;
    } else {
        if (strncmp(p, "slot", 4)) return SDL_ENUM_CONTINUE;
        p += 4;
        size_t n = strspn(p, "0123456789");
        if (!n || n > 2 || p[0] == '0' || atoi(p) > STATE_SLOTS || strncmp(p + n, ".xgs", 4)) return SDL_ENUM_CONTINUE;
        p += n + 4;
    }
    if (!strncmp(p, ".new", 4)) p += 4;
    if (!strncmp(p, ".saving.", 8)) {
        p += 8;
        size_t n = strspn(p, "0123456789");
        if (!n || p[n] != '.') return SDL_ENUM_CONTINUE;
        p += n + 1;
        n = strspn(p, "0123456789");
        if (!n) return SDL_ENUM_CONTINUE;
        p += n;
    }
    if (strcmp(p, ".tmp")) return SDL_ENUM_CONTINUE;
    char part[1200];
    int n = snprintf(part, sizeof part, "%s%s", dir, name);
    SDL_PathInfo info;
    if (n > 0 && (size_t)n < sizeof part && SDL_GetPathInfo(part, &info) && info.type == SDL_PATHTYPE_FILE &&
        SDL_RemovePath(part)) {
        fprintf(stderr, "state: removed %s, a write cut short\n", part);
    }
    return SDL_ENUM_CONTINUE;
}

/* Cleanup runs once. A second copy may have died in keepReplaced since
 * then. Check again under the lock before choosing an empty slot or
 * changing either half of the saved pair, even for a delete or Undo. */
static int recovered;
static int lockForChange(WriteLock* lock) {
    if (!lockSlots(lock)) return 0;
    int cleanup = !recovered && *lock != WRITE_UNLOCKED;
    recovered = 1;
    if (cleanup) SDL_EnumerateDirectory(stateDir(), dropPartial, NULL);
    int changed = 0, ok = 1;
    for (int slot = 1; slot <= STATE_SLOTS; slot++) {
        int result = recoverSlot(slot);
        if (result < 0) ok = 0;
        if (result > 0) changed = 1;
    }
    if (cleanup) stateAboutSweep(stateDir());
    if (changed) SDL_AddAtomicInt(&serial, 1);
    if (!ok) writeUnlock(*lock);
    return ok;
}

void stateSlotsRecover(void) {
    WriteLock lock;
    if (!recovered && !job && lockForChange(&lock)) writeUnlock(lock);
}

/* ---- the slots ------------------------------------------------------------------------- */

/* What the slot list found in a state file by reading it whole: kept per file while its size and time
 * stay, and only when it was good, as a read that failed may pass the next time. A load checks the bytes
 * it loads itself (serveLoad); this only says what the list shows. */
typedef struct {
    char path[1100];
    int64_t size;
    SDL_Time modified;
    int scanned;        /* metadata populated from one StateFileImage read */
    StateHeader h;
    uint64_t aboutKey;  /* from the same bytes as h, even after a concurrent save */
    int hasExact;
    StateHeader exact;
    int hasMac;
    int signStatus;
    int signMalformed;
    uint32_t signKind;
    uint8_t signPk[STATE_PK_SIZE];
    size_t signSchemaLen;
    int trusted, whole; /* trustedFile, wholeFile: whole 0 unknown, 1 intact, -1 damaged */
    int trustEpoch;     /* devices cache epoch */
    int deviceAccepted;
    uint8_t rawDigest[STATE_MAC_SIZE];
    char wholeWhy[160];
} FileSeen;

static FileSeen fileSeen[STATE_SLOTS + 2];
static SDL_AtomicInt trustEpochCounter;

void stateSlotsInvalidateTrust(void) {
    SDL_AddAtomicInt(&trustEpochCounter, 1);
    SDL_AddAtomicInt(&serial, 1);
}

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
    memset(s, 0, sizeof *s);
    snprintf(s->path, sizeof s->path, "%s", path);
    s->size = (int64_t)info.size;
    s->modified = info.modify_time;
    s->trustEpoch = -1;
    return s;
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
static int selectSlotMoment(int hasExact, const StateHeader* moment, StateHeader* h, int trusted, int* earlier) {
    if (!(h->flags & STATE_FLAG_EXACT) || !hasExact || moment == NULL) {
        return 0;
    }
    if (earlier != NULL) {
        *earlier = moment->vblank > h->vblank ? (int)(((uint64_t)(moment->vblank - h->vblank) + 59) / 60) : 0;
    }
    if (!trusted || memcmp(moment->buildId, stateBuildId(), sizeof moment->buildId) != 0) {
        return 0;
    }
    h->vblank = moment->vblank;
    h->playTime = moment->playTime;
    h->mode = moment->mode;
    h->place = moment->place;
    memcpy(h->label, moment->label, sizeof h->label);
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

void stateFormatSafePlace(int32_t mode, int32_t place, char* out, size_t size) {
    static const char* const safeModes[7] = {
        N_("Title"), N_("Field"), N_("Battle"), N_("World map"), N_("Gear arena"), N_("Menu"), N_("Movie"),
    };
    int madeMode, room; /* (the room without the flags above it) */
    stateMadeIn(mode, place, &madeMode, &room);
    if (room >= 0 && room <= 729) {
        snprintf(out, size, "Field %d", room);
    } else if (mode >= 0 && mode < 7) {
        snprintf(out, size, "%s", safeModes[mode]);
    } else {
        snprintf(out, size, "%s", N_("Unknown"));
    }
}

/* The header's place in the field is the game's field id: the room in its low 12 bits with flags above them
 * (0xC000 more for a room walked through in a Gear), and 0x400 and more in the low 14 bits is the world map, on
 * the way there (card/savecheck.c reads a memory card's so). */
void stateMadeIn(int32_t headerMode, int32_t headerPlace, int* mode, int* room) {
    *mode = headerMode;
    *room = -1;
    if (headerMode != 1 || headerPlace < 0 || headerPlace > 0xFFFF) {
        return;
    }
    if ((headerPlace & 0x3FFF) >= 0x400) {
        *mode = 3;
    } else {
        *room = headerPlace & 0xFFF;
    }
}

void stateSuggestedFilename(const XgStateInfo* info, char* out, size_t size) {
    char place[64] = "Save";
    if (info != NULL && info->safePlace[0] != '\0') {
        size_t o = 0;
        for (const char* p = info->safePlace; *p != '\0' && o + 1 < sizeof place; p++) {
            unsigned char c = (unsigned char)*p;
            if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == ' ' || c == '-') {
                place[o++] = (char)c;
            }
        }
        place[o] = '\0';
        if (o == 0) snprintf(place, sizeof place, "Save");
    }
    if (info != NULL && info->playTime < 36000000u) {
        unsigned h = info->playTime / 3600u;
        unsigned m = (info->playTime / 60u) % 60u;
        snprintf(out, size, "Xenogears - %s, %uh%02u.xgs", place, h, m);
    } else {
        snprintf(out, size, "Xenogears - %s.xgs", place);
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
    const int trusted = s.ownMac || s.deviceAccepted;
    fprintf(stderr, "state: slot %d: %s, Disc %d, %s%s%s\n", slot, when, s.disc, trusted ? s.label : s.safePlace,
            !s.usable ? ": cannot load: " : s.otherBuild ? ": it converts" : "", s.why);
    char place[128];
    uiPlaceOfState(s.mode, s.room, trusted ? s.label : NULL, s.safePlace, place, sizeof place);
    if (s.usable) {
        presentNotice(N_("Slot %d: %s\n%s"), slot, place, when);
    } else {
        presentNoticeWhy(s.refusal, NC_("save state", "Slot %d: %s"), slot, place); /* (a card's is another) */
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
    char path[1100], imgWhy[128];
    StateHeader h;
    memset(out, 0, sizeof(*out));
    out->room = -1;
    out->aboutRoom = out->step = -1;
    for (int i = 0; i < 3; i++) out->party[i] = -1;
    if (!slotFile(slot, path, sizeof path)) {
        return 0;
    }
    FileSeen* seen = seenFile(path);
    StateFileImage img;
    int haveImg = 0;
    uint64_t aboutKey;
    uint32_t thumbW = 0, thumbH = 0;
    if (seen == NULL || !seen->scanned || (!seen->signMalformed && seen->signStatus == STATE_SIGN_VALID)) {
        if (!stateFileImageRead(path, &img, imgWhy, sizeof imgWhy)) {
            return 0;
        }
        haveImg = 1;
        h = img.header;
        aboutKey = stateAboutKey(img.bytes);
        if (seen != NULL) {
            seen->h = img.header;
            seen->aboutKey = aboutKey;
            seen->hasExact = img.hasExact;
            seen->exact = img.exact;
            seen->hasMac = img.hasMac;
            seen->trusted = img.trusted;
            seen->signStatus = img.signStatus;
            seen->signMalformed = img.signMalformed;
            seen->signKind = img.signKind;
            memcpy(seen->signPk, img.signPk, STATE_PK_SIZE);
            seen->signSchemaLen = img.signSchemaLen;
            memcpy(seen->rawDigest, img.rawDigest, STATE_MAC_SIZE);
            seen->scanned = 1;
        }
        if (stateFileImageThumb(&img, &out->thumb)) {
            thumbW = img.header.thumbW;
            thumbH = img.header.thumbH;
        }
    } else {
        h = seen->h;
        aboutKey = seen->aboutKey;
        if (!seen->signMalformed && seen->signStatus != STATE_SIGN_INVALID) {
            StateHeader tmpH;
            if (!stateFileReadHeader(path, &tmpH, &out->thumb)) {
                return 0;
            }
            if (out->thumb != NULL) {
                thumbW = tmpH.thumbW;
                thumbH = tmpH.thumbH;
            }
            if (!seen->trusted && seen->hasMac) {
                seen->trusted = stateFileTrusted(path);
            }
        }
    }
    out->exists = 1;
    int signMalformed = haveImg ? img.signMalformed : seen->signMalformed;
    int signStatus = haveImg ? img.signStatus : seen->signStatus;
    int hasMac = haveImg ? img.hasMac : seen->hasMac;
    int hasExact = haveImg ? img.hasExact : seen->hasExact;
    const StateHeader* exactH = haveImg ? &img.exact : &seen->exact;
    uint32_t signKind = haveImg ? img.signKind : seen->signKind;
    const uint8_t* signPk = haveImg ? img.signPk : seen->signPk;
    size_t signSchemaLen = haveImg ? img.signSchemaLen : seen->signSchemaLen;

    int ownMac = haveImg ? img.trusted : seen->trusted;
    int epoch = SDL_GetAtomicInt(&trustEpochCounter);
    int deviceAccepted = 0;
    if (!ownMac && signStatus == STATE_SIGN_VALID) {
        if (seen != NULL && seen->trustEpoch == epoch) {
            deviceAccepted = seen->deviceAccepted;
        } else {
            deviceAccepted = stateSignerAccepted(signPk);
            if (seen != NULL) {
                seen->trustEpoch = epoch;
                seen->deviceAccepted = deviceAccepted;
            }
        }
    }
    int same = memcmp(h.buildId, stateBuildId(), 16) == 0;
    int trusted = same && ownMac;

    out->ownMac = ownMac;
    out->signStatus = signStatus;
    out->deviceKind = signKind;
    if (signStatus == STATE_SIGN_VALID) {
        memcpy(out->devicePk, signPk, STATE_PK_SIZE);
    }
    out->deviceAccepted = deviceAccepted;
    if (!ownMac && !signMalformed && signStatus == STATE_SIGN_NONE) {
        out->fileAccepted = stateAcceptedFile(haveImg ? img.rawDigest : seen->rawDigest);
    }
    stateFormatSafePlace(h.mode, h.place, out->safePlace, sizeof out->safePlace);

    if (signMalformed || signStatus == STATE_SIGN_INVALID) {
        out->usable = 0;
        out->otherVersionOnly = 0;
        free(out->thumb);
        out->thumb = NULL;
        thumbW = 0;
        thumbH = 0;
        snprintf(out->why, sizeof out->why,
                 "This save state is damaged or was changed after it was saved, and cannot be loaded.");
        out->refusal = N_("The file is damaged");
    } else if (ownMac || deviceAccepted) {
        if (deviceAccepted && !haveImg) {
            haveImg = stateFileImageRead(path, &img, imgWhy, sizeof imgWhy);
        }
        int how = haveImg ? stateUsableImage(&h, NULL, &img, path, trusted, out->why, sizeof out->why)
                          : stateUsable(&h, NULL, path, trusted, out->why, sizeof out->why);
        out->usable = how != LOADS_NOT;
        if (!out->usable) {
            out->refusal = stateUsableRefusal();
            out->otherVersionOnly = ownMac && slot != STATE_UNDO && stateUsableOtherVersionOnly();
            if (out->otherVersionOnly && !wholeFile(path, out->why, sizeof out->why)) {
                out->otherVersionOnly = 0; /* (its version cannot load it either: the file is why) */
                out->refusal = stateUnreadable(out->why);
            }
        }
    } else {
        /* Untrusted foreign slot (T-04): NEVER read XGCANON trailer or schema files in the slot list.
         * Check header fields only; trailer/schema validation runs after user confirmation in serveLoad(). */
        out->usable = stateUsableHeaderOnly(&h, out->why, sizeof out->why) != LOADS_NOT;
        if (!out->usable) {
            out->refusal = stateUsableRefusal();
        }
        out->otherVersionOnly = 0;
    }

    /* A state of this build that this installation did not write converts as another build's does
     * (its list entry says so as for another build's) */
    out->otherBuild = !trusted;
    out->portable = (h.flags & STATE_FLAG_PORTABLE) != 0;
    out->exact = selectSlotMoment(hasExact, exactH, &h, trusted, &out->earlier);
    stateMadeIn(h.mode, h.place, &out->mode, &out->room);
    StateAbout about;
    if (stateAboutRead(stateDir(), aboutKey, &about)) {
        out->aboutRoom = about.room;
        out->aboutWorld = about.room == -1;
        out->step = about.step;
        memcpy(out->party, about.party, sizeof out->party);
        memcpy(out->level, about.level, sizeof out->level);
    }
    if (haveImg) {
        stateFileImageFree(&img);
    }
    out->otherEngine = h.engine != (uint32_t)engineThis() && h.engine <= 1;
    out->canSwitchEngine = out->otherEngine && !signMalformed && signStatus != STATE_SIGN_INVALID &&
                           stateUsableForOtherEngine(&h) && engineExecutable((int)h.engine) != NULL;
    out->canShare = !signMalformed && signStatus != STATE_SIGN_INVALID &&
                    ((ownMac && out->portable) ||
                     (!ownMac && signStatus == STATE_SIGN_VALID && signSchemaLen > 0 && !hasExact && !hasMac &&
                      out->portable));
    if (ownMac || (h.appVersion[0] != '\0' && releaseVersionValid(h.appVersion))) {
        snprintf(out->appVersion, sizeof out->appVersion, "%s", h.appVersion);
    } else {
        out->appVersion[0] = '\0';
    }
    out->savedAt = h.savedAt;
    out->disc = (int)h.disc;
    out->vblank = h.vblank;
    out->playTime = h.playTime;
    if (ownMac || deviceAccepted) {
        snprintf(out->label, sizeof out->label, "%s", h.label);
    } else {
        out->label[0] = '\0';
    }
    out->thumbW = out->thumb != NULL ? (int)thumbW : 0;
    out->thumbH = out->thumb != NULL ? (int)thumbH : 0;
    return 1;
}

static int stateSlotExportNoJoin(int slot, const char* destPath, char* why, size_t whySize) {
    char path[1100];
    if (slot < 1 || slot > STATE_SLOTS || destPath == NULL || destPath[0] == '\0' ||
        !slotFile(slot, path, sizeof path)) {
        snprintf(why, whySize, "%s", N_("This file is not a valid save state for this version of the game."));
        return 0;
    }
    StateFileImage img;
    char err[256];
    if (!stateFileImageRead(path, &img, err, sizeof err)) {
        snprintf(why, whySize, "%s",
                 N_("This save state is damaged or was changed after it was saved, and cannot be loaded."));
        return 0;
    }
    int ok = statePortableExport(&img, destPath, why, whySize);
    stateFileImageFree(&img);
    return ok;
}

int stateSlotExport(int slot, const char* destPath, char* why, size_t whySize) {
    finishJob(1);
    return stateSlotExportNoJoin(slot, destPath, why, whySize);
}

typedef struct {
    int slot;
    int androidAction;
    char destPath[1100];
    char displayName[128];
} ExportJob;

static SDL_SpinLock exportLock;
static SDL_Thread* exportWorker;
static int exportRunning;
static int exportError;
static char exportText[256];

static int SDLCALL exportWorkerMain(void* arg) {
    ExportJob* ej = (ExportJob*)arg;
    char why[256] = "";
    int ok = stateSlotExportNoJoin(ej->slot, ej->destPath, why, sizeof why);
#ifdef __ANDROID__
    if (ok && ej->androidAction == 1) {
        if (!androidShareState(ej->destPath, ej->displayName)) {
            SDL_RemovePath(ej->destPath);
            ok = 0;
            snprintf(why, sizeof why, "%s", N_("Could not open Android's share sheet."));
        }
    } else if (ok && ej->androidAction == 2) {
        if (!androidSaveStateAs(ej->destPath, ej->displayName)) {
            SDL_RemovePath(ej->destPath);
            ok = 0;
            snprintf(why, sizeof why, "%s", N_("Could not open Android's file picker."));
        }
    }
#endif
    SDL_LockSpinlock(&exportLock);
    exportError = !ok;
    if (ok) {
        snprintf(exportText, sizeof exportText, "%s",
                 ej->androidAction == 0 ? N_("Save state shared.") : "");
    } else {
        snprintf(exportText, sizeof exportText, "%s", why[0] ? why : N_("Could not share this save state."));
    }
    exportRunning = 0;
    SDL_UnlockSpinlock(&exportLock);
    free(ej);
    return 0;
}

static void exportQuitWait(void) {
    SDL_LockSpinlock(&exportLock);
    SDL_Thread* t = exportWorker;
    exportWorker = NULL;
    SDL_UnlockSpinlock(&exportLock);
    if (t != NULL) {
        SDL_WaitThread(t, NULL);
    }
}

int stateSlotExportStart(int slot, const char* destPath, int androidAction, const char* displayName) {
    if (slot < 1 || slot > STATE_SLOTS || destPath == NULL || destPath[0] == '\0' ||
        strlen(destPath) >= sizeof(((ExportJob*)0)->destPath)) {
        return 0;
    }
    /* Finish any pending slot write and lazy-init slot state on the main thread before spawning worker. */
    finishJob(1);
    stateSlotsRecover();
    SDL_Thread* prev = NULL;
    SDL_LockSpinlock(&exportLock);
    if (exportRunning) {
        SDL_UnlockSpinlock(&exportLock);
        return 0;
    }
    prev = exportWorker;
    exportWorker = NULL;
    exportRunning = 1;
    exportError = 0;
    exportText[0] = '\0';
    SDL_UnlockSpinlock(&exportLock);
    if (prev != NULL) {
        SDL_WaitThread(prev, NULL);
    }
    ExportJob* ej = calloc(1, sizeof(ExportJob));
    if (ej == NULL) {
        SDL_LockSpinlock(&exportLock);
        exportRunning = 0;
        exportError = 1;
        snprintf(exportText, sizeof exportText, "%s", N_("Out of memory"));
        SDL_UnlockSpinlock(&exportLock);
        return 0;
    }
    ej->slot = slot;
    ej->androidAction = androidAction;
    snprintf(ej->destPath, sizeof ej->destPath, "%s", destPath);
    if (displayName != NULL) snprintf(ej->displayName, sizeof ej->displayName, "%s", displayName);
    SDL_Thread* t = hostThreadCreate(exportWorkerMain, "state export", ej);
    if (t == NULL) {
        exportWorkerMain(ej);
        return 1;
    }
    SDL_LockSpinlock(&exportLock);
    exportWorker = t;
    SDL_UnlockSpinlock(&exportLock);
    return 1;
}

int stateSlotExportStatus(char* text, size_t size, int* error) {
    SDL_LockSpinlock(&exportLock);
    if (text != NULL && size > 0) snprintf(text, size, "%s", exportText);
    if (error != NULL) *error = exportError;
    int r = exportRunning;
    SDL_UnlockSpinlock(&exportLock);
    return r;
}

void stateSlotExportClear(void) {
    SDL_LockSpinlock(&exportLock);
    if (!exportRunning) {
        exportText[0] = '\0';
        exportError = 0;
    }
    SDL_UnlockSpinlock(&exportLock);
}

int stateSlotImport(const char* srcPath, int targetSlot, int* outSlot, char* why, size_t whySize) {
    if (outSlot != NULL) *outSlot = 0;
    if (srcPath == NULL || srcPath[0] == '\0') {
        snprintf(why, whySize, "%s", N_("This file is not a valid save state for this version of the game."));
        return 0;
    }
    finishJob(1);
    stateSlotsRecover();
    StateFileImage img;
    char err[256];
    if (!stateFileImageRead(srcPath, &img, err, sizeof err)) {
        if (strcmp(err, "the file is too large") == 0) {
            snprintf(why, whySize, "%s", N_("This save state file is too large."));
        } else {
            snprintf(why, whySize, "%s", N_("This file is not a valid save state for this version of the game."));
        }
        return 0;
    }
    if (img.signMalformed || img.signStatus == STATE_SIGN_INVALID || !stateFileImageBoundsOk(&img)) {
        stateFileImageFree(&img);
        snprintf(why, whySize, "%s", N_("This save state is damaged or was changed after it was saved."));
        return 0;
    }
    if (strcmp(img.header.region, SLOT_REGION) != 0) {
        stateFileImageFree(&img);
        snprintf(why, whySize, "%s", N_("This file is not a valid save state for this version of the game."));
        return 0;
    }
    WriteLock lock;
    if (!lockForChange(&lock)) {
        stateFileImageFree(&img);
        snprintf(why, whySize, "%s", N_("The file cannot be written"));
        return 0;
    }
    int chosen = targetSlot;
    if (chosen < 1 || chosen > STATE_SLOTS) {
        chosen = 0;
        for (int s = 1; s <= STATE_SLOTS; s++) {
            char p[1100];
            if (stateSlotPath(s, p, sizeof p) && !SDL_GetPathInfo(p, NULL)) {
                chosen = s;
                break;
            }
        }
        if (chosen == 0) {
            writeUnlock(lock);
            stateFileImageFree(&img);
            snprintf(why, whySize, "%s", N_("All save state slots are full. Delete a slot first."));
            return 0;
        }
    }
    char dest[1100];
    if (!stateSlotPath(chosen, dest, sizeof dest)) {
        writeUnlock(lock);
        stateFileImageFree(&img);
        snprintf(why, whySize, "%s", N_("No folder for save states."));
        return 0;
    }
    char writeErr[256] = "";
    int ok = stateFileWriteRawBytes(dest, img.bytes, img.size, writeErr, sizeof writeErr);
    writeUnlock(lock);
    stateFileImageFree(&img);
    if (ok) {
        if (outSlot != NULL) *outSlot = chosen;
        SDL_AddAtomicInt(&serial, 1);
    } else {
        fprintf(stderr, "state: import write failed: %s\n", writeErr);
        snprintf(why, whySize, "%s", N_("The file cannot be written"));
    }
    return ok;
}

void stateInfoFree(XgStateInfo* info) {
    free(info->thumb);
    info->thumb = NULL;
}

/* The states that only another version loads (XgStateInfo.otherVersionOnly): how many there are, or with
 * `remove` how many were deleted. */
static int deleteSlotLocked(int slot);

static int otherVersionStates(int remove) {
    int count = 0;
    for (int slot = 0; slot <= STATE_REPLACED; slot++) {
        XgStateInfo info;
        int only = stateSlotInfo(slot, &info) && info.otherVersionOnly;
        stateInfoFree(&info);
        count += only && (!remove || deleteSlotLocked(slot));
    }
    return count;
}

int stateDeleteOtherVersions(void) {
    finishJob(1); /* (a save over one of them: the new state is no other version's) */
    WriteLock lock;
    if (!lockForChange(&lock)) return 0;
    int count = otherVersionStates(1);
    writeUnlock(lock);
    return count;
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
    finishJob(1);
    WriteLock lock;
    if (!lockForChange(&lock)) return 0;
    int ok = deleteSlotLocked(slot);
    writeUnlock(lock);
    return ok;
}

static int deleteSlotLocked(int slot) {
    char path[1100];
    if (!slotFile(slot, path, sizeof path)) {
        return 0;
    }
    stateRequestDropSave(slot);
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
#define undoRename writeReplace
#endif

static int undoSaveLocked(void) {
    char kept[1100], path[1100], aside[1108];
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

int stateUndoSave(void) {
    finishJob(1);
    WriteLock lock;
    if (!lockForChange(&lock)) {
        presentNotice(N_("The file cannot be written"));
        return 0;
    }
    int slot = undoSaveLocked();
    writeUnlock(lock);
    return slot;
}
