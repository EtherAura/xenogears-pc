#ifndef PORT_CD_SETUP_H
#define PORT_CD_SETUP_H
#include <SDL3/SDL.h>
#include "verify.h"
/* Before the game/GPU: the starting image `path` checked (region NULL: any).
 *   CD_SETUP_OK       it is valid: out is its complete path
 *   CD_SETUP_FOUND    it is not, but another valid image was found where
 *                     images usually are (cdSetupDiscover): out; the setup
 *                     screen is to be shown, starting from it
 *   CD_SETUP_NONE     no valid image anywhere: the setup screen without a
 *                     disc (port/src/ui: uiDiscSetup with UI_SETUP_NO_DISC)
 *   0                 an unattended run (XG_HEADLESS without XG_UI_SCRIPT):
 *                     the reason on stderr, nothing waits for anyone */
enum { CD_SETUP_OK = 1, CD_SETUP_FOUND = 2, CD_SETUP_NONE = 3 };
int cdSetupFirst(SDL_Window* window, const char* path, const char* region, char out[4096]);
/* A run that can show the setup screen: not XG_HEADLESS, or one driven by
 * XG_UI_SCRIPT. */
int cdSetupInteractive(void);

/* Discovery (the setup screen's folder search, and cdSetupFirst):
 * the valid Xenogears images in `dir` and in the folders in it, three levels
 * down (a folder per disc, per release, per game), at most `max` (those the
 * fewest levels down are kept): the .cue sheets of each folder, or its .bin,
 * .iso and .img images where it has no .cue, and either way its .chd and .pbp
 * files (each disc of a .pbp of several, "<file>#2" its second). Sorted by
 * region, then disc. Returns how many. */
typedef struct {
    char path[4096];
    CdImageInfo info;
} CdSetupImage;
int cdSetupFindImages(const char* dir, CdSetupImage* out, int max);
/* The same search for images to read text from (cdVerifyTextImage): a
 * translation's discs too, those that cannot start the game included. */
int cdSetupFindTextImages(const char* dir, CdSetupImage* out, int max);
/* Of those, the other disc of found[i]'s edition: the same release and the
 * same mod (or none), its path the most like found[i]'s (a folder for each
 * disc, or both in one); the first of equals. -1: none. */
int cdSetupPartner(const CdSetupImage* found, int count, int i);
/* Of those, the starting image (the region's Disc 1, else its Disc 2; region
 * NULL: any) and its other disc (cdSetupPartner; where its edition has none,
 * the first other disc of the same release; -1: none). 0: none. */
int cdSetupPick(const CdSetupImage* found, int count, const char* region, int* first, int* other);
/* A valid image of the region in the folders near the given paths (each
 * path's folder, the folder above it, and the folders directly in those),
 * then beside the executable and in the current folder. */
int cdSetupDiscover(const char* region, const char* const* near, int count, char out[4096]);
/* A PS1 BIOS image in `dir` (the usual file names in any letter case, the
 * build's own region first; 512 KB), or `dir` itself when it is one. The setup
 * screen's search, and port/src/system/krom.c's beside the disc. 0: none. */
int cdSetupFindBios(const char* dir, char* out, size_t size);
int cdSetupIsBios(const char* path);
int cdVerifyCommand(int argc, char** argv, const char* region);
/* At most this many left-out images are named, by the setup screen's list
 * (cdSetupSkipped) and by cdSetupLeftOut. */
enum { CD_SETUP_SKIP_MAX = 8 };
/* The interface-language text, with one %s for the file, for a kind other
 * than CD_REFUSED_OTHER (cdRefusedImageKind); NULL for CD_REFUSED_OTHER. */
const char* cdRefusedImageText(int kind);
/* A left-out image as the player is told of it, in `out` (always
 * NUL-terminated, cut to `size`): the file's name alone (after the last '/' or
 * '\\') in cdRefusedImageText(kind), or "NAME: why" for CD_REFUSED_OTHER, `why`
 * in the interface's language where a catalog has it (the whole English text is
 * looked up), else as it is. Called with a CdSetupSkip's path, kind and why, or
 * a shorter copy of the path. */
void cdSetupSkipLine(const char* path, int kind, const char* why, char* out, size_t size);
/* Why an image the player chose was refused, as the screen shows it, in `out`
 * (always NUL-terminated, cut to `size`): `why` in the interface's language, or
 * as it is when no catalog has it. `why` is that of cdVerifyPair(first, other,
 * ..., info, ...), or of cdVerifyImage(first, info, ...) with `other` NULL. The
 * disc reader's message about a .chd or .pbp, "cd: FILE: reason", is shown as
 * "NAME: reason" (cdSetupSkipLine), NAME that of the image refused: `other`
 * where `info` has the first one's identity, else `first` (`info` may be NULL
 * without `other`). nameOf gives the file's name for a path that has none
 * (android.h androidPathName); NULL: the paths' own. A caller that logs the
 * refusal logs `why`: that stays English. */
void cdSetupRefusalText(const char* first, const char* other, const CdImageInfo* info, const char* why,
                        const char* (*nameOf)(const char* path), char* out, size_t size);
/* The images an app was given as open descriptors, `list` their numbers ("41,43":
 * the Android loader's XG_ANDROID_IMAGES), that a game of `region` (NULL: any)
 * cannot use, for the player: into `out` a line for each (cdSetupSkipLine),
 * an empty one between two, for CD_SETUP_SKIP_MAX of them, then "(+N)" for the
 * rest. nameOf gives the file's name for its descriptor's path, /proc/self/fd/N
 * (android.h androidPathName), which is never shown: an image it has no name
 * for (NULL, "" or the path itself) is passed over. So are a number given
 * twice, anything in the list that is no descriptor's number, an image the game
 * can use and a .pbp with one such disc. `out` is always NUL-terminated, cut
 * to `size` between characters. Returns how many were left out, 0 (and "") for
 * none. The descriptors stay open. */
int cdSetupLeftOut(const char* list, const char* region, const char* (*nameOf)(const char* path), char* out,
                   size_t size);
#ifndef __ANDROID__
enum { PLAYLIST_PATH_SIZE = 4096 };
typedef struct CdPlaylist {
    char paths[2][PLAYLIST_PATH_SIZE];
    CdImageInfo info[2];
} CdPlaylist;
/* The images the most recent cdSetupFindImages left out with a reason, for
 * the setup screen: an .iso/.img in a folder without cue sheets, with its kind
 * (cdRefusedImageKind; for CD_REFUSED_OTHER, a damaged Xenogears image, the
 * verifier's reason in `why`, in English and without the path), and a .chd/.pbp
 * its reader refused (kind CD_REFUSED_OTHER, its reader's reason in `why`, in
 * English and without the path too); never a .bin (a BIOS is one). Each path once, at
 * most CD_SETUP_SKIP_MAX; `more` gets how many more were left out. Cleared by
 * each cdSetupFindImages call; cdSetupFindTextImages and cdSetupDiscover leave
 * it as it is. Returns how many are in *out. */
typedef struct {
    char path[4096];
    int kind;
    char why[256];
} CdSetupSkip;
int cdSetupSkipped(const CdSetupSkip** out, int* more);
int cdIsPlaylist(const char* path);
/* Resolve and verify in playlist order. A NULL region accepts either release. */
int cdResolvePlaylist(const char* path, const char* region, CdPlaylist* pair);
#endif
/* Store paths independently of the working directory on the next launch. */
int cdSetupPath(const char* path, char* out, size_t size);
#endif
