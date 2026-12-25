#ifndef PORT_UPDATE_INSTALL_H
#define PORT_UPDATE_INSTALL_H

/* The one-click update (xg-4oq.14.4, Android's xg-4oq.14.5), in a build with
 * the updater: a copy that installs itself (release.h releaseUpdatesItself: the
 * Linux tarball, the Windows zip and setup, the Android app) fetches the newer release's
 * own asset, checks it, installs it and starts again in it.
 *
 *   1. checking: the manifest again (update_check.c: its signature, the
 *      release newer than this copy), and in it the asset of this copy's kind
 *      for this platform;
 *   2. downloading: into <pref folder>/update/ (the size the manifest gives,
 *      then its SHA-512; a different file is deleted). The bytes hashed are the
 *      bytes used (xg-89ft.13): a tarball or zip is read once, hashed and
 *      unpacked from memory; the setup (Windows opens it by its path later)
 *      or APK (Android is handed the held file itself, xg-89ft.78) is held
 *      open from its hash to its use (on Windows without write or delete
 *      sharing) and checked again just before: the path still names the held
 *      file, its bytes still the manifest's;
 *   3. unpacking (tarball, zip): every file of the archive written beside the
 *      installed one as <name>.new (update_archive.c), after the archive's own
 *      release.txt is found to name that version and this copy's kind, and the
 *      running executable is found in it; setup: nothing;
 *      Android: the APK, as it is (XgActivity installs it);
 *   4. finishing (the game's thread): each installed file renamed to
 *      <name>.old, each .new to its name; a failure puts every one back and
 *      nothing has changed, or, when one cannot be put back (another program
 *      holds it), leaves the old or the new file under each name where it can,
 *      and the next start finishes the install. Then the game quits and starts
 *      again in the new executable with the same arguments. Setup: the new
 *      setup.exe is started silently ("/S /UPDATE=<executable>": Windows asks
 *      for admin), the game quits, and the setup starts it again when it is
 *      done.
 *      Android: the APK handed to XgActivity.updateInstall as a duplicate of
 *      the held file's descriptor, never by its path (a PackageInstaller
 *      session): Android asks the player, checks the APK's signing key is the
 *      app's own, and replaces the app, ending this process; a refusal or a
 *      failure comes back as a corner note (XgActivity.updateInstallState);
 *   5. at the next start (updateInstallCleanup): the .old files and the
 *      download deleted.
 *
 * Steps 1-3 run on a thread of their own, F1 > System > Updates showing their
 * progress; the player can cancel them, and nothing installed has changed
 * before step 4. update/files.txt in the pref folder lists the files of steps
 * 3-5 with the copy's folder, so a start after a crash finishes or undoes
 * them; only a copy in that folder acts on it (its root= is this copy's, as
 * updateInstallPlace finds it), so the list never moves or deletes files
 * elsewhere. The settings, memory cards and saves are in the pref folder, which an
 * install never touches; files of the old release that the new one no longer
 * has are left as they are. */

#include <stddef.h>
#include <stdint.h>

#include "update/update_check.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Where and what this copy is, and what an install uses. */
typedef struct {
    char root[1024];      /* the copy's folder: what its archive's top folder holds, ending in a separator */
    char exe[256];        /* the running executable, relative to root ("bin/xenogears", "xenogears.exe") */
    char downloads[1024]; /* where the asset goes, ending in a separator */
    ReleaseKind kind;
    char version[16];
    char platform[32];    /* what the manifest lists this copy's archive under */
    char own[32];         /* release.txt's platform= where the archive is one system's own (release.h), else "" */
    char base[512];       /* the manifest's folder (updateBaseUrl) */
    char fallback[512];   /* asked when base has no answer (updateFallbackUrl); "": none */
    UpdateFetch fetch;
    UpdateDownload download;
    const uint8_t (*keys)[32]; /* NULL: the build's own */
    int keyCount;
    long long seen;       /* the newest manifest date this copy has read (updateSeenDate): an older one is refused */
    void (*hashed)(const char* path); /* the tests': called once the download at path is hashed, before its use */
    int (*move)(const char* from, const char* to); /* the tests': step 4's renames and their undo, 1 when it
                                                    * moved; NULL: SDL_RenamePath */
} UpdateInstallPlace;

typedef enum {
    INSTALL_IDLE,
    INSTALL_CHECKING,
    INSTALL_DOWNLOADING,
    INSTALL_VERIFYING,
    INSTALL_UNPACKING,
    INSTALL_READY,  /* steps 1-3 done: updateInstallFinish */
    INSTALL_FAILED, /* why says; nothing installed has changed, or the next start finishes a swap not undone */
} UpdateInstallStage;

typedef struct {
    UpdateInstallStage stage;
    uint64_t done, total; /* the download's bytes */
    char version[16];     /* the release being installed */
    long long date;       /* its manifest's date= (update_manifest_date keeps it once READY) */
    char why[256];
} UpdateInstallStatus;

/* This process's place, or 0 with why: a copy that cannot install itself (a
 * development build, a package manager's), or whose folder cannot be written
 * (a zip unpacked into Program Files). */
int updateInstallPlace(UpdateInstallPlace* place, char* why, size_t whySize);

/* Steps 1-3 on their own thread, for place (copied). 0 when one is under way already. */
int updateInstallStart(const UpdateInstallPlace* place);
/* Stop steps 1-3 (the download within a second), or a READY install the vblank has not taken yet: the stage
 * becomes FAILED, "cancelled". Once updateInstallVBlank has taken it, nothing changes. */
void updateInstallCancel(void);
/* The process is ending (update_check.c updateShutdown): steps 1-3 under way are cancelled, and their thread
 * waited for where the fetcher can stop (updateFetchAbort), else left to the process's end. An install that has
 * finished is left as it is. */
void updateInstallShutdown(void);
/* The progress now (from any thread's point of view, the game's). */
UpdateInstallStatus updateInstallStatus(void);
/* Step 4, while READY: 1 when the files are in place (then updateInstallRestart), 0 with why when not:
 * nothing changed, or a file could not be put back and the next start finishes the install (the log
 * says which). Setup: 1 always (nothing to swap). */
int updateInstallFinish(char* why, size_t whySize);
/* After updateInstallFinish: the game quits and starts again in the new executable (setup: the setup
 * starts first, Windows asking for admin). Returns only when that could not start, with why; the old
 * copy then still runs (a swap is not undone: the new files stay in place for the next start). */
void updateInstallRestart(char* why, size_t whySize);
/* At the start (main.c): what an earlier install left, finished or undone, then deleted. */
void updateInstallCleanup(void);
/* Whether this copy may install now: on Android, installs from this app must be allowed; when they
 * are not, Android's settings page for it is opened and 0 returned with why (the menu says it). */
int updateInstallAllowed(char* why, size_t whySize);
/* Why Android did not install the update, in the player's words. */
typedef struct {
    const char* notice; /* the corner note's message (presentNotice), translated there */
    const char* detail; /* its %s, in English ("" when it has none); may point into said */
    char why[sizeof(((UpdateInstallStatus*)0)->why)]; /* the status's why, which the menu shows */
} UpdateInstallRefusal;
/* said: what follows "failed:" in XgActivity.updateInstallState, either "developer-verification:<reason>" or
 * Android's own words. Used on Android only (updateInstallVBlank), built everywhere for the tests. */
void updateInstallRefusal(const char* said, UpdateInstallRefusal* r);
/* The game's vblank (gpu/libgpu.c): an install updateInstallStart began and that is READY is
 * finished and the game restarted (outside the menu's frame: the quit shuts the menu down); when
 * that fails, a corner note says why, the stage becomes FAILED with it (the menu offers the install
 * again) and the game goes on. Files in place whose new executable could not be started stay READY:
 * they are installed, and the note says to start the game again. */
void updateInstallVBlank(void);

/* The steps themselves, blocking, for the tests (and the thread): 1-3 with place, the status kept in st;
 * 4 and 5 on the files update/files.txt in place->downloads lists. */
int updateInstallPrepare(const UpdateInstallPlace* place, UpdateInstallStatus* st);
int updateInstallSwap(const UpdateInstallPlace* place, char* why, size_t whySize);
void updateInstallTidy(const UpdateInstallPlace* place);
/* A setup or APK that step 2 made READY, just before Windows opens the setup by its path or Android is handed
 * the held APK: 1 when the path still names the file held open since its hash and its bytes, read through it,
 * still hash to the manifest's SHA-512; 0 with why (then it is not used). */
int updateInstallCheckHeld(char* why, size_t whySize);

#ifdef __cplusplus
}
#endif

#endif /* PORT_UPDATE_INSTALL_H */
