#ifndef PORT_SYSTEM_UIHOOKS_H
#define PORT_SYSTEM_UIHOOKS_H

/*
 * The settings menu's functions that the layers below it call (port/src/ui,
 * C++, defined there with C linkage), all in one header: a file below ui/
 * includes this, not ui/ui.h and not a declaration of its own. The menu's
 * header (ui/ui.h) includes it too, so the menu's definitions are checked
 * against the same declarations.
 *
 * Plain calls: every program that links the platform layer links the menu
 * (port/CMakeLists.txt). A unit test that links a caller without the menu
 * defines what that caller reaches (system/test: padtest.c, touchtest.c,
 * backlogtest.c, stateslotstest.c, stateusabletest.c; gpu/test/testclock.c;
 * cd/test/regionaltest.c).
 */

#ifdef __cplusplus
extern "C" {
#endif

union SDL_Event;

/* ui/menu.cpp: opening, closing and running the menu (system/pad.c, touch.c,
 * backlog.c) */
void uiRequestToggle(void);             /* F1, gamepad Guide or L3+R3, the touch pad's menu button */
void uiRequestExtras(const char* viewer); /* copy a page id for the next vblank, keeping F1's place.
                                           * Ignored while open, online or without an id. */
void portRequestExtras(void);             /* Cancel from the kernel menu opened by Extras */
void uiRequestBacklog(void);            /* the dialogue backlog (system/backlog.h): opens it, or closes it */
void uiRequestSecondText(void);         /* two languages at once (system/secondtext.h): the line in the second one,
                                         * for as long as its button is held */
int uiTextSwapBlocked(void);            /* menu, backlog or held line open or about to open */
void uiTextLanguageName(char* out, int size); /* gametext.cpp: the dialogue's language, as F1 names it */
int uiEvent(const union SDL_Event* e);  /* every event the pump takes: 1 when the menu used it */
int uiVBlank(void);                     /* after the vblank's pump: runs the menu if it was asked
                                         * for, until it closes; 1 if it ran */
int uiIsOpen(void);

/* ui/heropage.cpp: the heroes' own menu was left and the player's game is back
 * (system/heromenu.c): their page opens again at the next vblank, where the
 * player left it. */
void uiHeroMenuBack(void);

/* ui/titlecard.cpp: game thread, like the overlay that draws it. Show copies
 * the title, holding it for milliseconds between fades. One more may wait
 * (newest wins). Shown includes waiting, Drop clears both. */
void titleCardShow(const char* text, int milliseconds);
void titleCardDrop(void);
int titleCardShown(void);

/* ui/menu.cpp: how the player plays now (a controller connected counts until a
 * key is pressed), for a text that names a control (system/startnotes.c). */
enum { UI_INPUT_KEYS, UI_INPUT_PAD, UI_INPUT_TOUCH };
int uiPlayerInput(void);

/* ui/menu.cpp: online status on the last game picture, with native window art
 * (system/netplay.c). wait: show a confirmation before returning. NULL clears
 * a status. */
void uiNetplayNotice(const char* text, int wait);

/* Keys the menu's sections take ahead of the pad's own (system/pad.c); 1 when
 * the key was taken. */
int diagnosticsHotkey(int scancode, int mod);  /* ui/diagnostics.cpp: the performance overlay, its log, the
                                                * replacements' A/B comparison (settings.ini keys) */
int shaderPresetHotkey(int scancode, int mod); /* ui/shaders.cpp: the next and the previous preset in the
                                                * shader folder (present_shader_next_key, _prev_key) */

/* ui/diagnostics.cpp: the performance overlay's lines into out (size bytes), 0
 * when it is off (gpu/present.c, over the corner note). */
int diagnosticsOverlayText(char* out, int size);

/* ui/l10n.cpp (ui/l10n.h has them with the rest of the languages): the
 * interface's language, the captions' default (cd/regional.c). */
int l10nLanguage(void);               /* the chosen one: 0 English, then the catalogs */
const char* l10nLanguageCode(int i);  /* "en", "ja", ... */

/* ui/photo.cpp: photo mode's screen over a held moment. system/photo.c runs
 * the loop and draws the game's picture between two frames of it. Begin: 0
 * without a window or a menu to draw it with. kind: the frame's PC_PHOTO_*
 * value. Frame: one whole frame of the interface; it returns a PhotoStep
 * (system/photo.h). End: also after a moment that ended by itself. */
int uiPhotoBegin(int kind);
int uiPhotoFrame(void);
void uiPhotoEnd(void);

/* ui/place_names.cpp: where a save state was made ("Lahan Village", "In a
 * battle") in the interface's language into out (size bytes), the words F1 >
 * Save states has for it (system/stateslots.c, the slot keys' corner note).
 * mode, room, label, safePlace: savestate.h XgStateInfo's. label: NULL for a
 * state that is not trusted, whose own text is never shown. */
void uiPlaceOfState(int mode, int room, const char* label, const char* safePlace, char* out, int size);

/* ui/packs.cpp, at a start of the game (system/startnotes.c): the pictures still on Original take the Beetle PSX pack
 * an older version was given, only at the first start that finds one (beetle_pack_given). 1: one of them did.
 * resolution: Resolution's new factor where it was 1x, at which no pack shows; else 0. */
int uiPackGiveOnce(int* resolution);

#ifdef __cplusplus
}
#endif

#endif /* PORT_SYSTEM_UIHOOKS_H */
