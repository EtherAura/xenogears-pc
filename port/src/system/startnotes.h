#ifndef PORT_SYSTEM_STARTNOTES_H
#define PORT_SYSTEM_STARTNOTES_H

/*
 * Two of the start's notes in the corner (gpu.h presentNoticeInTurn), after its
 * others (main.c notice...):
 *   "Updated to <version>"  at the first start of a release (release.h) newer
 *                           than all that were started before (settings.ini's
 *                           version_seen), and where to read what is new
 *                           (ui/updates.cpp's row What changed);
 *   "F1: settings"          how to open the settings, or the controller's or
 *                           the touch pad's way for a player who has one. For
 *                           8 s from the game's first picture on, at a new
 *                           player's first three starts, until the settings
 *                           were opened once (menu_note counts them).
 * Never in a run nobody sits at (headless, a script, a replay), with --extras
 * or --state, or in an online session: they leave both for the next start.
 */

#ifdef __cplusplus
extern "C" {
#endif

/* main.c, before the setup: gives a new player (settingsFirstRun) the three
 * starts, and this version as the one seen. */
void startNotesBegin(void);
/* main.c, right before the game. plain: a start of the game itself, not
 * --extras, --state or an online session. */
void startNotesPost(int plain);
/* gpu/libgpu.c, at each vblank while a picture of the game is up. */
void startNotesPicture(void);
/* ui/menu.cpp: the settings were opened in the game. */
void startNotesMenuOpened(void);

#ifdef __cplusplus
}
#endif

#endif /* PORT_SYSTEM_STARTNOTES_H */
