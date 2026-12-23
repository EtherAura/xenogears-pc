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
 * down (a folder per disc, per release, per game), at most `max`: the .cue sheets of
 * each folder, or its raw .bin images where it has no .cue. Sorted by
 * region, then disc. Returns how many. */
typedef struct {
    char path[4096];
    CdImageInfo info;
} CdSetupImage;
int cdSetupFindImages(const char* dir, CdSetupImage* out, int max);
/* The same search for images to read text from (cdVerifyTextImage): a
 * translation's discs too, those that cannot start the game included. */
int cdSetupFindTextImages(const char* dir, CdSetupImage* out, int max);
/* Of those, the starting image (the region's Disc 1, else its Disc 2; region
 * NULL: any) and the other disc of the same release (-1: none). 0: none. */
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
#ifndef __ANDROID__
enum { PLAYLIST_PATH_SIZE = 4096 };
typedef struct CdPlaylist {
    char paths[2][PLAYLIST_PATH_SIZE];
    CdImageInfo info[2];
} CdPlaylist;
/* The images the most recent cdSetupFindImages left out with a reason, for
 * the setup screen: an .iso/.img in a folder without cue sheets that
 * cdRefusedImageKind tells apart (kind CD_REFUSED_COOKED, _FOREIGN or
 * _UNREADABLE), and a .chd/.pbp its reader refused (kind CD_REFUSED_OTHER, its
 * reader's reason in `why`); never a .bin (a BIOS is one). Each path once, at
 * most CD_SETUP_SKIP_MAX; `more` gets how many more were left out. Cleared by
 * each cdSetupFindImages call; cdSetupFindTextImages and cdSetupDiscover leave
 * it as it is. Returns how many are in *out. */
enum { CD_SETUP_SKIP_MAX = 8 };
typedef struct {
    char path[4096];
    int kind;
    char why[256];
} CdSetupSkip;
int cdSetupSkipped(const CdSetupSkip** out, int* more);
/* The interface-language text, with one %s for the file, for a kind other
 * than CD_REFUSED_OTHER (cdRefusedImageKind); NULL for CD_REFUSED_OTHER. */
const char* cdRefusedImageText(int kind);
/* One of those as the setup screen shows it, in `out` (always NUL-terminated,
 * cut to `size`): the file's name alone (after the last '/' or '\\') in
 * cdRefusedImageText(kind), or "NAME: why" for CD_REFUSED_OTHER. Called with a
 * CdSetupSkip's path, kind and why, or a shorter copy of them. */
void cdSetupSkipLine(const char* path, int kind, const char* why, char* out, size_t size);
int cdIsPlaylist(const char* path);
/* Resolve and verify in playlist order. A NULL region accepts either release. */
int cdResolvePlaylist(const char* path, const char* region, CdPlaylist* pair);
#endif
/* Store paths independently of the working directory on the next launch. */
int cdSetupPath(const char* path, char* out, size_t size);
#endif
