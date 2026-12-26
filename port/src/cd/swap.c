/*
 * Disc swaps (cd.h). Xenogears has two discs: the game asks for the other one
 * at the disc 1 to 2 transition and when a save from the other disc is
 * loaded. It asks the way it would on a PS1 (the menu's checkInsertedDisc,
 * the movie debug menu's disc change test): it stops the drive, shows
 * "insert disc N", then polls Getstat until the shell opens, until it closes
 * again and until the motor is on, and reads the disc's ID sector ("_XEN"
 * and the disc digit at LBA 0x17). The drive models the shell
 * (cdChangeDisc), so the game's own check runs unchanged.
 *
 * The other disc: disc2 (settings.ini, XG_DISC2 overrides; when the run did
 * not start on it; of a .pbp of several discs, the one that is the pair),
 * else the image beside the first one with "Disc 1" and
 * "Disc 2" exchanged in its path (bin/Xenogears (USA) (Disc 2)/Xenogears
 * (USA) (Disc 2).cue) or its file name's disc suffix ("-cd1" and "-cd2",
 * "_disc1" and "_disc2": a patched image's preset kept, verify.h
 * cdImageSibling), else any image of the same release and the other disc
 * number near it, whatever its name (verify.h cdFindImageBeside: its folder,
 * the folder above and the folders in that). On Android the loader picks
 * descriptors (/proc/self/fd/N) from the player's disc folder by what is
 * on them. The other image must pair with the disc in the drive (same
 * region, other disc number), both when chosen and again just before it
 * goes in, including at a reset.
 *
 * When the swap happens:
 *   - automatically (disc_swap=auto in settings.ini or XG_DISC_SWAP, the
 *     default) while the game waits for the shell to open: a Stop, then only
 *     Getstat polls, from the AUTO_POLLS-th on. With no other disc then, it
 *     is looked for once more (the player may have put it there since).
 *     If none is found or the image fails to verify or open, cdSwapTakeMissing
 *     tells the settings menu (port/src/ui) to ask for the image. Another disc
 *     chosen during the wait (that question, the menu, cdSwapSetOther) goes in
 *     at the game's next poll;
 *   - with the swap key (F2, pad.c) or the settings menu (port/src/ui), but
 *     only while the game waits for a disc (cdSwapRequest). Any other time a
 *     new disc under the running game makes its next read come from the
 *     wrong disc and the game breaks, as a PS1 does when the lid is opened
 *     mid-game;
 *   - disc_swap=manual: only with the key or the menu.
 * Each swap puts in the other disc, so a wrong disc is fixed by the game's
 * next request.
 */

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cd.h"
#include "cd_internal.h"
#include "verify.h"
#include "system/hw.h"
#include "system/settings.h"
#include "system/l10n.h" /* N_: the notice (presentNotice) */
#include "../system/savestate.h"
#ifndef __ANDROID__
#include "setup.h"

/* Available only during the startup drive open, which calls cdSwapInit. */
static const CdPlaylist* openingPlaylist;

int cdSwapOpenPlaylist(const CdPlaylist* pair, int (*openDisc)(const char*)) {
    openingPlaylist = pair;
    int ok = openDisc(pair->paths[0]);
    openingPlaylist = NULL;
    return ok;
}
#endif

#define AUTO_POLLS 4 /* the game polls every 1 to 3 vblanks: 4 polls are 70-200 ms */
#define MAX_PATH_LEN 4096

/* gpu/present.c: a notice (gpu.h; weak: the cd tests link this file without it). */
unsigned presentNoticeInTurn(int seconds, const char* why, const char* fmt, ...)
    __attribute__((weak, format(printf, 3, 4)));
/* system/achievements.c: disc change notification (weak: the cd tests link this file without it). */
void achievementsDiscChanged(void) __attribute__((weak));

static char paths[2][MAX_PATH_LEN]; /* [0] the disc in the drive, [1] the other one ("" if none) */
static CdImageInfo images[2];       /* verified identities in path order (disc 0 means unknown) */
static int manualOnly;
static int afterStop;  /* the last command other than Getstat was Stop */
static int polls;      /* Getstat polls since */
static int pending;
static int settled;    /* no usable image this wait, so wait for the player to choose one */
static int missing;    /* that, for the menu's question (cdSwapTakeMissing) */

static int readable(const char* path) {
    char file[MAX_PATH_LEN];
    FILE* f = fopen(path, "rb");
    if (f == NULL && cdImagePathDisc(path, file, sizeof file) > 0 && strcmp(file, path) != 0) {
        f = fopen(file, "rb"); /* "<file>#2": a .pbp's second disc (container.c) */
    }
    if (f == NULL) {
        return 0;
    }
    fclose(f);
    return 1;
}

/* The drive still has its image open even if paths[0] was moved or replaced.
 * Check only the incoming image against the identity we kept. */
static int verifyOther(const char* path, const char* what) {
    CdImageInfo other;
    char why[1024];
    if (cdVerifyImage(path, &other, why, sizeof why)) {
        if (!strcmp(other.region, images[0].region) && other.disc != images[0].disc) {
            images[1] = other;
            return 1;
        }
        snprintf(why, sizeof why, "expected %s disc %d, found %s disc %d", images[0].region, 3 - images[0].disc,
                 other.region, other.disc);
    }
    fprintf(stderr, "cd: %s %s ignored: %s\n", what, path, why);
    return 0;
}

/* `other` as the other disc, if it is the pair of the disc in the drive (the
 * reason on stderr if not); `what` names where it came from. */
static int takeOther(const char* other, const char* what) {
    if (images[0].disc == 0) {
        CdImageInfo pair[2];
        char why[1024];
        if (!cdVerifyPair(paths[0], other, NULL, pair, why, sizeof why)) {
            fprintf(stderr, "cd: %s %s ignored: %s\n", what, other, why);
            return 0;
        }
        memcpy(images, pair, sizeof images);
    } else if (!verifyOther(other, what)) {
        return 0;
    }
    snprintf(paths[1], sizeof paths[1], "%s", other);
    return 1;
}

/* `path` as the other disc (takeOther, `what` too), or, a .pbp of several discs given as itself, whichever of its
 * discs is the pair of the one in the drive. */
static int takeOtherOf(const char* path, const char* what) {
    FILE* f = fopen(path, "rb");
    int discs = 1;
    if (f != NULL) {
        fclose(f);
        discs = cdImageDiscs(path);
    }
    if (discs <= 1) return takeOther(path, what);
    char found[MAX_PATH_LEN];
    for (int k = 1; k <= discs; k++) {
        if (snprintf(found, sizeof found, k == 1 ? "%s" : "%s#%d", path, k) >= (int)sizeof found) return 0;
        if (takeOther(found, k == 1 ? what : "the image's other disc")) return 1;
    }
    return 0;
}

/* Another disc in the file of the one in the drive: a .pbp of several ("<file>#2" its second, container.c). */
static int otherInFile(void) {
    char file[MAX_PATH_LEN - 8], found[MAX_PATH_LEN];
    FILE* f = fopen(paths[0], "rb");
    int mine = 1;
    if (f != NULL) {
        fclose(f);
        if (strlen(paths[0]) >= sizeof file) return 0;
        snprintf(file, sizeof file, "%.*s", (int)sizeof file - 1, paths[0]);
    } else {
        mine = cdImagePathDisc(paths[0], file, sizeof file);
    }
    int discs = mine > 0 ? cdImageDiscs(file) : 0;
    for (int k = 1; k <= discs; k++) {
        if (k == mine) continue;
        snprintf(found, sizeof found, k == 1 ? "%s" : "%s#%d", file, k);
        if (takeOther(found, "the image's other disc")) return 1;
    }
    return 0;
}

/* The other disc found where it usually is (in the same .pbp, the name with its disc number exchanged, else by
 * what is on the images near the one in the drive). */
static int findOther(void) {
    char found[MAX_PATH_LEN];
    paths[1][0] = '\0';
    images[1] = (CdImageInfo){0};
    if (otherInFile()) {
        return 1;
    }
    if (cdImageSibling(paths[0], found, sizeof found) && readable(found) && takeOther(found, "the image")) {
        return 1;
    }
#ifndef __ANDROID__
    int wanted = cdSwapOtherNumber();
    if (wanted && cdFindImageBeside(paths[0], images[0].region, wanted, found, sizeof found) &&
        takeOther(found, "the image")) {
        return 1;
    }
#endif
    return 0;
}

void cdSwapInit(const char* firstDisc) {
    settingsDescribe("disc2", "disc2: the other disc's image (empty: the image of the other disc found beside the first one)");
    settingsDescribe("disc_swap", "disc_swap: auto (swap discs when the game asks) or manual (F2 or the menu only)");
    const char* how = settingsGet("disc_swap");

    manualOnly = how != NULL && strcmp(how, "manual") == 0;
    snprintf(paths[0], sizeof paths[0], "%s", firstDisc);
    paths[1][0] = '\0';
    memset(images, 0, sizeof images);
    settled = missing = 0;
#ifndef __ANDROID__
    if (openingPlaylist) {
        snprintf(paths[1], sizeof paths[1], "%s", openingPlaylist->paths[1]);
        memcpy(images, openingPlaylist->info, sizeof images);
    } else
#endif
    {
        const char* env = settingsGet("disc2");
        if (env == NULL || env[0] == '\0' || strcmp(env, firstDisc) == 0 || !takeOtherOf(env, "disc2")) {
            findOther();
        }
    }
    if (paths[1][0] != '\0') {
        fprintf(stderr, "cd: the other disc: %s\n", paths[1]);
    }
}

const char* cdSwapPath(int which) {
    return paths[which != 0][0] != '\0' ? paths[which != 0] : NULL;
}

int cdSwapOtherNumber(void) {
    if (images[0].disc == 0 && paths[0][0] != '\0') {
        char why[256];
        if (!cdVerifyImage(paths[0], &images[0], why, sizeof why)) return 0;
    }
    return images[0].disc == 1 || images[0].disc == 2 ? 3 - images[0].disc : 0;
}

int cdSwapSetOther(const char* path) {
    if (path[0] == '\0') {
        /* The default: the other disc found beside the one in the drive
         * (optional: none found is no error). */
        findOther();
    } else if (!readable(path) || !takeOtherOf(path, "the image")) {
        return 0; /* refused: the other disc as it was */
    }
    if (paths[1][0] != '\0') {
        settled = missing = 0; /* a wait goes on with it: in at the game's next poll */
    }
    /* A descriptor the Android activity opened is this run's only: the activity keeps that
     * choice itself and passes it again at the next start (system/android.c androidDiscDone). */
    if (strncmp(path, "/proc/self/fd/", 14) != 0) {
        settingsSet("disc2", path);
        settingsSave();
    }
    return 1;
}

int cdSwapAutomatic(void) {
    return !manualOnly;
}

void cdSwapSetAutomatic(int on) {
    manualOnly = !on;
    settingsSet("disc_swap", on ? "auto" : "manual");
    settingsSave();
}

/* The swap state after `next` (a copy of paths[1], taken before this
 * overwrites it) went in: the two discs exchanged, the wait over. */
static void swapExchange(const char* next) {
    snprintf(paths[1], sizeof paths[1], "%s", paths[0]);
    snprintf(paths[0], sizeof paths[0], "%s", next);
    CdImageInfo previous = images[0];
    images[0] = images[1];
    images[1] = previous;
    afterStop = 0;
    settled = missing = 0;
    if (achievementsDiscChanged != NULL) {
        achievementsDiscChanged();
    }
}

int cdSwapDisc(void) {
    char next[MAX_PATH_LEN];

    if (paths[1][0] == '\0') {
        fprintf(stderr, "cd: no other disc to swap to (set disc2: F1, System, Discs and BIOS)\n");
        return 0;
    }
    snprintf(next, sizeof next, "%s", paths[1]);
    if (!verifyOther(next, "the other disc")) {
        return 0;
    }
    if (!cdChangeDisc(next)) {
        fprintf(stderr, "cd: cannot use the disc image %s\n", next);
        return 0;
    }
    swapExchange(next);
    return 1;
}

int cdSwapForReset(void) {
    char next[MAX_PATH_LEN];

    if (paths[1][0] == '\0') {
        return 0;
    }
    snprintf(next, sizeof next, "%s", paths[1]);
    if (!verifyOther(next, "the other disc") || !cdInsertDisc(next)) {
        return 0;
    }
    swapExchange(next);
    polls = 0;
    return 1;
}

int cdSwapWanted(void) {
    return afterStop && polls > 0;
}

int cdSwapRequest(void) {
    if (!cdSwapWanted()) {
        return -1;
    }
    return cdSwapDisc();
}

int cdSwapTakeMissing(void) {
    int was = missing && cdSwapWanted();
    missing = 0;
    return was;
}

static void swapEvent(void* arg) {
    (void)arg;
    pending = 0;
    if (!cdSwapWanted() || manualOnly) {
        return; /* the wait ended, or swaps were made manual, meanwhile */
    }
    if (paths[1][0] == '\0' && !findOther()) {
        settled = missing = 1;
        fprintf(stderr, "cd: the game asks for disc %d; no image of it beside %s (choose it: F1, System, Discs and BIOS)\n",
                cdSwapOtherNumber(), paths[0]);
        return;
    }
    fprintf(stderr, "cd: the game asks for the other disc: %s\n", paths[1]);
    if (!cdSwapDisc()) {
        paths[1][0] = '\0'; /* ask the player for a usable image */
        images[1] = (CdImageInfo){0};
        settled = missing = 1;
        return;
    }
    if (presentNoticeInTurn != NULL) {
        if (images[0].disc == 1 || images[0].disc == 2) {
            presentNoticeInTurn(0, NULL, N_("Disc %d is in"), images[0].disc);
        } else {
            presentNoticeInTurn(0, NULL, N_("The other disc is in"));
        }
    }
}
HW_EVENT_HANDLER(swapEvent)

void cdSwapNoteCommand(uint8_t com) {
    if (com == CDC_STOP) {
        afterStop = 1;
        polls = 0;
        settled = 0; /* a new wait (or the next round of one: the disc was wrong) */
        return;
    }
    if (com != CDC_NOP) {
        afterStop = 0;
        return;
    }
    if (afterStop && ++polls >= AUTO_POLLS && !manualOnly && !pending && !settled) {
        /* After this command is done: the shell opens at the next safe point. */
        pending = 1;
        hwScheduleAt(hwNow(), swapEvent, NULL);
    }
}

/* ---- save states (system/savestate.h) ---- */

/* The automatic swap's watch of the game (a swapEvent may be queued). The
 * images' paths are this process's, and so is whether the player was asked
 * for a missing disc (a load during a wait looks again and asks again). */
void swapStateIo(XgState* s) {
    XG_STATE_VAR(s, afterStop);
    XG_STATE_VAR(s, polls);
    XG_STATE_VAR(s, pending);
    XG_STATE_RANGE(s, polls, 0, INT_MAX / 2); /* it counts for as long as the game waits */
}
