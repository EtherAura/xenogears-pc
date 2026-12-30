/* New release and texture pack notices (startnotes.h). */

#include <SDL3/SDL.h>

#include "startnotes.h"
#include "env.h"
#include "gpu/gpu.h"
#include "l10n.h" /* N_: the notes' text */
#include "release.h"
#include "settings.h"
#include "uihooks.h" /* uiPackGiveOnce */
#ifdef XG_UPDATER
#include "update/update_manifest.h" /* updateVersionCompare */
#endif

#define PACK_SECONDS 10 /* each of the two on a pack: what the player did not ask for and may want to undo */

/* A run nobody sits at: no window, or a file says what the player does. */
static int unattended(void) {
    return envFlagOf(SDL_getenv("XG_HEADLESS")) || envTextOf(SDL_getenv("XG_PAD_SCRIPT")) != NULL ||
           envTextOf(SDL_getenv("XG_PAD_SCRIPT2")) != NULL || envTextOf(SDL_getenv("XG_CAMERA_SCRIPT")) != NULL ||
           envTextOf(SDL_getenv("XG_TOUCH_SCRIPT")) != NULL || envTextOf(SDL_getenv("XG_UI_SCRIPT")) != NULL ||
           envTextOf(SDL_getenv("XG_SLOWDOWN")) != NULL;
}

/* A release newer than all that were started before. */
static int newVersion(void) {
#ifdef XG_UPDATER /* (without it the menu has no row to name) */
    const char* seen = settingsGet("version_seen");
    return releaseKind() != RELEASE_DEV &&
           (seen == NULL || !releaseVersionValid(seen) || updateVersionCompare(releaseVersion(), seen) > 0);
#else
    return 0;
#endif
}

void startNotesBegin(void) {
    settingsDescribe("version_seen", "version_seen: the newest version of the port that was started (the first start "
                                     "of a newer one says so in a note)");
    if (unattended()) return;
    /* Saved with the next setting, at the latest as the game ends: a setup that hands over to the other release's or
     * engine's part has saved it by then, and that part knows a new player too. */
    if (settingsGet("version_seen") == NULL && settingsFirstRun() && releaseKind() != RELEASE_DEV) {
        settingsSet("version_seen", releaseVersion()); /* the first start ever is no update */
    }
}

void startNotesPost(int plain) {
    if (!plain) return;
    int resolution;
    const int given = uiPackGiveOnce(&resolution); /* (in a run nobody sits at too: it shows what a player's shows) */
    if (unattended()) return;
    if (newVersion()) {
        settingsSet("version_seen", releaseVersion());
        if (settingsSave()) {
            presentNoticeInTurn(0, N_("What changed: F1 > System > Engine and updates"), N_("Updated to %s"),
                                releaseVersion());
        }
    }
    if (given) {
        presentNoticeInTurn(PACK_SECONDS, N_("To change this: F1 > Display > Textures and art"),
                            N_("Your texture pack is now on for the pictures that were still on Original"));
    }
    if (resolution != 0) {
        presentNoticeInTurn(PACK_SECONDS, N_("To change this: F1 > Display > Quality"),
                            N_("Resolution is now %dx, so the pack shows"), resolution);
    }
}
