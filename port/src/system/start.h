#ifndef PORT_SYSTEM_START_H
#define PORT_SYSTEM_START_H

#include "l10n.h"

/* One isolated field start, applied after the disc's initial game state is
 * loaded. Variable indices are u16 slots in m1930_fieldVarsBackup; story,
 * entrance and disc are specified separately. No retail state blob is kept. */
#define PORT_START_VARIABLES 8
typedef struct { int index, value; } PortStartVariable;
typedef struct {
    int field, entry, progress, disc;
    int party[3]; /* IDs 0..10; slot 0 is required, slots 1/2 may be 255 (empty) */
    int variableCount;
    PortStartVariable variables[PORT_START_VARIABLES];
    /* The music the story has playing as the field is entered, 1 + its id; 0
     * none. A field whose script plays no music keeps the one before it, which
     * a start has not got (xg-xukn: field 13 plays the Lahan theme, id 0). */
    int music;
} PortStartRequest;

/* A netplay session's start (system/netplay.c): the boot's options for the
 * session, in place of the environment's XG_BOOT_MODE, XG_FIELD, XG_PARTY,
 * XG_GAMESTATE and XG_VERSUS (system/options.c), applied at every boot while
 * it is set, as those are. The music is none (XG_MUSIC: a start's music reads
 * the disc, and one side's alone would part the two). -1 is none, as the
 * option set empty; PORT_START_ENVIRONMENT keeps the environment's option. */
#define PORT_START_ENVIRONMENT (-2)
typedef struct {
    int mode;     /* the game mode, 0-6 (XG_BOOT_MODE) */
    int field;    /* the field, 0-729 (XG_FIELD) */
    int party[3]; /* character ids, 255 an empty slot (XG_PARTY): party[0] -1 or PORT_START_ENVIRONMENT */
    int progress; /* field variable 0, the story's progress (XG_GAMESTATE 0x1930) */
    int table, config; /* the versus battle asked for (XG_VERSUS): table -1 or PORT_START_ENVIRONMENT */
} PortSessionStart;

#ifdef __cplusplus
extern "C" {
#endif
/* NULL: the environment's options again. */
void portSetSessionStart(const PortSessionStart* start);
/* 1 and the one set (into *out unless NULL), or 0. */
int portSessionStart(PortSessionStart* out);
/* The versus battle asked for from the start (system/arena.c): 0 none; 1 and *table, *config
 * (unless NULL); 2 a mirror match (XG_VERSUS=mirror); -1 one asked that cannot be read. */
int portStartVersus(int* table, int* config);
/* An extra mode's start, as it writes its state (its pcArenaStartState): the
 * music the story has playing as its field is entered, where that field's
 * script plays none. */
void portStartKeepMusic(int music);
/* A scene, debug menu, PS1 state or card save waiting for its boot. */
#define PORT_START_WAITING N_("Another start is already waiting.")
int portStartWaiting(void);
void portStartPrepare(void);
/* A change of engine in setup: a pending Debug menu or scene, or NULL for a normal start. */
enum { PORT_START_TEXT = 128 + PORT_START_VARIABLES * 16 };
const char* portStartHandoff(void);
int portRestoreStart(const char* text);
int portRequestStart(const PortStartRequest* request);
/* Extras > Debug menu: mode 0 on the next boot, without a scene to replay. */
int portRequestDebugMenu(void);
int portDebugMenuPending(void);
/* Remains active after entering the Extras debug menu, until the next reset, load or title/card return. */
int portDebugMenuActive(void);
void portDebugMenuClear(void);
void portDebugMenuCardLoaded(void);
void portDebugMenuOnMode(int prevMode, int mode);
void portRequestSoftReset(void);
/* Remains active across the replay's field changes, until the next reset. */
int portSceneReplayActive(void);
#ifdef __cplusplus
}
#endif
#endif
