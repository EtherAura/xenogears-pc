/*
 * The Android app's platform parts (system/android.c; xg-mrj.3.7): the packs
 * folder and the activity's own actions (port/android XgActivity: the folder
 * pickers, which the system shows, and copying packs in).
 */
#ifndef XG_SYSTEM_ANDROID_H
#define XG_SYSTEM_ANDROID_H

#include <stddef.h>

#include <SDL3/SDL.h>

#ifdef __cplusplus
extern "C" {
#endif

/* A picture's way into the phone's gallery (picturefile.c). Declared on every system: test/picturefiletest.c
 * answers for the activity on a computer.
 * The app's cache folder, where a picture waits for the gallery; NULL without one. */
const char* androidPictureFolder(void);
/* Hands the activity a PNG file in that folder (XgActivity.savePicture: a copy goes into the gallery, on a thread
 * of its own, then the file is removed). 1 when it took the file: one answer follows. From any thread. */
int androidPictureSave(const char* path);
/* The next answer, one for each file it took and in their order: 1 the gallery has the picture, -1 it does not
 * (the file is still there), 0 nothing yet. */
int androidPictureTake(void);

#ifdef __ANDROID__
/* The folder that holds the pack folders (texture-packs/, ui-packs/...). */
const char* androidPacksRoot(void);
/* XgActivity's method() (no arguments, no result): e.g. "chooseDiscFolder". */
void androidActivityAction(const char* method);
/* The game has quit: the activity finishes and leaves the recent apps (XgActivity.endTask).
 * Called while SDL is still up; the process ends right after (system/quit.c). */
void androidEndTask(void);

/* The app's Preparing screen over the game's (XgActivity.showPreparing, hidePreparing): a first start's
 * pipelines compiling before its first picture (port/src/gpu/vk.c preparingShow, xg-kdpyg). */
void androidPreparing(int on);
/* The app again, in a new process (XgActivity.restartApp; engine.c, a change of engine): the
 * loader then picks the game library anew. Returns only when the activity cannot do it. */
void androidRestart(void);
/* The display cutouts' rectangles (x0 y0 x1 y1 each, at most max) in the pixels of the app's
 * view, *w x *h (XgActivity.cutoutRects); their count, or -1 before the activity has had its
 * window's insets. For the touch pad (touch.c). */
int androidCutouts(float* rects, int max, float* w, float* h);
/* XgActivity's method(String arg), no result: e.g. "copyPack", "texture". 1 when the activity has
 * the method and it returned without an exception (it took arg), else 0. */
int androidActivityActionText(const char* method, const char* arg);
/* Start the session Activity and give its status file's path. */
int androidStartNetplay(const char* const* args, const char* const options[4], const char* region,
                        char* status, size_t size);
/* The packs copied into the app's packs folder: each library's folders. */
typedef struct {
    char library[16]; /* texture-packs, ui-packs, portrait-packs, sprite-packs, glyph-packs */
    char name[128];   /* SLUS-00664, cel-4x, a portrait set's name... */
    unsigned long long bytes;
} AndroidPack;
int androidListPacks(AndroidPack* out, int max);
/* Removes <packs folder>/<library>/<name> (a library above, a name with no "/"): 1 when gone. */
int androidRemovePack(const char* library, const char* name);
/* At the start, with the discs open: when the app's version changed since the last start and there are save
 * states that only another version loads (savestate.h stateUpdateNote), says so once (a message box). */
void androidUpdateCheck(SDL_Window* window);
/* XgActivity's String method() into out ("" when there is none). */
const char* androidActivityText(const char* method, char* out, size_t size);
/* The window that the game draws in, now, with a reference of the caller's own: it stays valid until
 * androidWindowRelease even when the activity's thread destroys the surface meanwhile. NULL when there
 * is none (something covers the app). */
struct ANativeWindow* androidWindowHold(void);
void androidWindowRelease(struct ANativeWindow* window);
/* A file the activity opened is read through its descriptor's path, /proc/self/fd/FD: that
 * path as the file's name (the loader's XG_ANDROID_NAME_<FD>, from "--image FD:NAME"), for
 * the settings menu. Other paths, and descriptors with no name, as they are. */
const char* androidPathName(const char* path);
/* At a start with no disc the game can use (main.c, before the setup screen): the disc folder's images that a game of
 * `region` (NULL: any) cannot use, each by its name with why (cd/setup.h cdSetupLeftOut, from the loader's
 * XG_ANDROID_IMAGES), in a message box and the log. Nothing when there are none. */
void androidImagesLeftOut(SDL_Window* window, const char* region);
/* The BIOS image for the kanji font (system/krom.c), chosen through the activity: a file from
 * the system's picker, the disc folder's, or none (that one at once). The picker's and the
 * folder's answer comes later: androidBiosTake returns 1 when an image was read (message: its
 * name), -1 when not (message "CODE|ARG": notbios|NAME, open|NAME, nofolder|FOLDER (the glyphs
 * are blanked then), nopicker|), 2 when the picker was left, 0 while nothing has come. */
void androidBiosChoose(void);
void androidBiosFromFolder(void);
void androidBiosNone(void);
int androidBiosTake(char* message, size_t size);
/* Each vblank: takes an answer that came while no menu row asked for it. */
void androidBiosVBlank(void);
/* The other disc's image (xg-ve5y), chosen through the activity when the disc folder lacks it: the
 * system's file picker opens, and its answer comes later. androidDiscTake returns 1 with the file
 * opened (path: its descriptor's /proc path; its name is the one androidPathName shows), -1 when
 * not (message "CODE|ARG": cue|NAME, open|NAME, nopicker|), 2 when the picker was left, 0 while
 * nothing has come. Then androidDiscDone(path): kept for the next starts when the drive has it as
 * one of its discs (cd.h cdSwapSetOther took it), else closed. */
void androidDiscChoose(void);
int androidDiscTake(char* path, size_t pathSize, char* message, size_t size);
void androidDiscDone(const char* path);
/* Each vblank: an answer that came while no menu screen asked for it goes to cdSwapSetOther (the
 * automatic swap puts it in when the game asks). */
void androidDiscVBlank(void);
/* At the start (main.c): no BIOS image in the disc folder and nothing chosen, the player asked
 * to choose one or to go on without (not asked again). */
void androidBiosAsk(SDL_Window* window);
/* Once per vblank on the game thread: its work since the last one, reported to
 * Android's performance hint session (performance_hints; android.c). */
void androidPerfVBlank(void);
/* Cross-device save-state sharing (xg-htn.60.20.4): device kind (1 phone, 2 tablet, 3 TV),
 * cache staging directory for shared states, Android share sheet (ACTION_SEND via StateShareProvider),
 * Save as file (ACTION_CREATE_DOCUMENT), and streaming import (ACTION_OPEN_DOCUMENT, <= 64 MiB cap). */
int androidDeviceKind(void);
int androidShareCacheDir(char* out, size_t size);
int androidShareState(const char* stagedPath, const char* displayName);
int androidSaveStateAs(const char* stagedPath, const char* displayName);
void androidImportState(void);
/* Returns 1 with staged file path in outPath (caller deletes after import), -1 with error message
 * in outMsg, 2 if cancelled, 0 while nothing has arrived yet. */
int androidStateImportTake(char* outPath, size_t pathSize, char* outMsg, size_t msgSize);
#endif

#ifdef __cplusplus
}
#endif

#endif
