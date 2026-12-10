#ifndef PORT_SYSTEM_PERFECTWORKS_H
#define PORT_SYSTEM_PERFECTWORKS_H

/*
 * Perfect Works Build on the player's disc (perfectworks.c; the game's side: include/pc_perfectworks.h).
 *
 * gamedata.c, once a disc's modules are read, asks which of PW's parts the disc carries (each part's marker,
 * pwsig.c); the settings perfect_works (on by default: a PW disc plays as PW) and perfect_works_fixes (off: PW's
 * defects as PW ships them) decide the rest. Without a PW disc nothing here is on and F1 shows no rows.
 */

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* A module's file as loaded (module: config/us/disc.yaml's name), or its copy at dir/file (dir -1: the module's
 * own); NULL if it was not read. */
typedef const unsigned char* (*PwModuleBytes)(const char* module, int dir, int file, unsigned* size, void* ctx);

/* The parts the disc carries, from its modules: called by gamedata.c for each disc it fills the game's data
 * from (a disc without PW leaves none). */
void perfectWorksDetect(PwModuleBytes get, void* ctx);

/* Whether a part (perfectworks_internal.h enum PwPart) is on the disc; how many parts there are. */
int perfectWorksPartOnDisc(int part);
int perfectWorksParts(void);
/* Any part: the disc carries the gameplay mod (its parts above). */
int gameplayModOnDisc(void);
/* Its JPN controls' pictures: the font's, the menus' and the battle's face-button pictures swapped in pairs
 * (circle/cross, triangle/square), whether those controls apply or not (pad.h padDiscControlsFollowed). */
int perfectWorksJapaneseControlsData(void);
/* Whether the disc's parts change how the game plays (not only how it looks or reads). */
int perfectWorksPlaysDifferently(void);

/* The settings (settings.ini perfect_works, perfect_works_fixes). */
int perfectWorksSetting(void);
void perfectWorksSetSetting(int on);
int perfectWorksFixesSetting(void);
void perfectWorksSetFixes(int on);
/* settings.ini perfect_works_original_words: the menus' and battles' word pictures as the release has them, read from
 * the player's unpatched US disc (wordpictures.c), not as PW redrew them (0, default). */
int perfectWorksOriginalWords(void);
void perfectWorksSetOriginalWords(int on);
/* The original release's disc of the disc number in use is found beside the discs in use, for those words
 * (wordpictures.c). */
int pcWordPicturesRelease(void);

#ifdef __cplusplus
}
#endif

#endif /* PORT_SYSTEM_PERFECTWORKS_H */
