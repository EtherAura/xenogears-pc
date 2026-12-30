/* The start's notes on a new version, on a texture pack in use for more pictures, and on how to open the settings
 * (startnotes.h). */

#include <SDL3/SDL.h>

#include "startnotes.h"
#include "env.h"
#include "gpu/gpu.h"
#include "l10n.h" /* N_: the notes' text */
#include "release.h"
#include "settings.h"
#include "uihooks.h" /* uiPlayerInput, uiPackGiveOnce */
#ifdef XG_UPDATER
#include "update/update_manifest.h" /* updateVersionCompare */
#endif

#define STARTS "3" /* that say how to open the settings, at most */
#define SECONDS 8  /* each: more than its length asks for, as nobody waits for it */
#define PACK_SECONDS 10 /* each of the two on a pack: what the player did not ask for and may want to undo */

static int due;        /* how to open the settings comes with the game's first picture */
static unsigned howTo; /* its number (presentNoticeEnd); 0: not said yet, or over */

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
    settingsDescribe("menu_note", "menu_note: how many more starts show the note that says how to open the settings "
                                  "(3 for a new player, 0 once they were opened)");
    settingsDescribe("version_seen", "version_seen: the newest version of the port that was started (the first start "
                                     "of a newer one says so in a note)");
    if (unattended()) return;
    /* Saved with the next setting, at the latest as the game ends: a setup that hands over to the other release's or
     * engine's part has saved it by then, and that part knows a new player too. */
    if (settingsGet("menu_note") == NULL) settingsSet("menu_note", settingsFirstRun() ? STARTS : "0");
    if (settingsGet("version_seen") == NULL && settingsFirstRun() && releaseKind() != RELEASE_DEV) {
        settingsSet("version_seen", releaseVersion()); /* the first start ever is no update */
    }
}

/* Those of the version and of the settings. */
static void postOwn(void) {
    const int starts = settingsInt("menu_note", 0), updated = newVersion();
    if (starts <= 0 && !updated) return;
    if (starts > 0) settingsSetInt("menu_note", starts - 1);
    if (updated) settingsSet("version_seen", releaseVersion());
    if (!settingsSave()) return; /* where no setting is kept, every start would say them */
    due = starts > 0;
    if (updated) {
        presentNoticeInTurn(0, N_("What changed: F1 > System > Engine and updates"), N_("Updated to %s"),
                            releaseVersion());
    }
}

void startNotesPost(int plain) {
    if (!plain) return;
    int resolution;
    const int given = uiPackGiveOnce(&resolution); /* (in a run nobody sits at too: it shows what a player's shows) */
    if (unattended()) return;
    postOwn();
    if (given) {
        presentNoticeInTurn(PACK_SECONDS, N_("To change this: F1 > Display > Textures and art"),
                            N_("Your texture pack is now on for the pictures that were still on Original"));
    }
    if (resolution != 0) {
        presentNoticeInTurn(PACK_SECONDS, N_("To change this: F1 > Display > Quality"),
                            N_("Resolution is now %dx, so the pack shows"), resolution);
    }
}

void startNotesPicture(void) {
    if (!due) return;
    due = 0;
    int input = uiPlayerInput();
    howTo = presentNoticeInTurn(SECONDS, N_("Picture, speed, save states and more"),
                                input == UI_INPUT_PAD     ? N_("Both stick clicks: settings")
                                : input == UI_INPUT_TOUCH ? N_("Menu button: settings")
                                                          : N_("F1: settings"));
}

void startNotesMenuOpened(void) {
    due = 0;
    presentNoticeEnd(howTo);
    howTo = 0;
    if (!unattended() && settingsInt("menu_note", 0) != 0) settingsSetInt("menu_note", 0); /* saved as the menu closes */
}
