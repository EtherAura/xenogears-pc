#ifndef PORT_GAUNTLET_H
#define PORT_GAUNTLET_H

/*
 * Gauntlets (xg-htn.35.17): F1 > Extras > Boss gauntlet runs the story's
 * bosses one after another, then puts the game back as it was.
 *
 *   - the bosses: the battles the field scripts start (ops 71, FE 84) with an
 *     enemy no random battle has and no way to escape, on both discs
 *     (port/src/extras/gauntlet_bosses.c, through the bestiary's readers); a
 *     Gear battle when an enemy is a Gear and Gears can be called there, or
 *     the battle puts the party in Gears;
 *   - a memory-card save supplies the party, inventory and story cutoff,
 *     or a party record supplies the members and items for a list of fights.
 *     The disc scan estimates each boss's story progress from its field
 *     scripts. Gear fights use the pilots and are skipped when nobody has a Gear;
 *   - recovery between fights: full (HP, EP, Gear HP and fuel), none (as
 *     the battle left them), 25% or 50% of each maximum, or revive only (a
 *     member knocked out comes back at 10% HP); items used stay used for the
 *     rest of the run, nothing is won: each fight starts from the state
 *     before the run with the HP and items carried over;
 *   - ready-made heroes keep one level for the run, or their level fits the
 *     boss: before each fight they are made again at the level of a story
 *     party that meets it (pcGauntletBossFits). They keep their share of each
 *     maximum and as many items of each kind as they have left;
 *   - or the bosses follow the party's level (boss_level.h): each is as hard
 *     for the party as it is for such a story party;
 *   - a lost fight: the Retry / Game over choice (port/src/game/battle/
 *     retryprompt.c); Game over ends the run;
 *   - the end (all cleared, Game over, an escape, or "Quit after this
 *     fight"): everything is put back as before the first fight (the
 *     memory checkpoint) and play resumes on the original screen; nothing
 *     touches a memory card;
 *   - records: each cleared gauntlet in gauntlets.json beside settings.ini
 *     (XG_GAUNTLET_RECORDS=file another file; none with XG_SETTINGS=none).
 *
 * The gauntlet_recovery setting is full (default), none, 25, 50 or revive,
 * gauntlet_bosses is story (default) or level.
 * XG_GAUNTLET_AUTOSTART=<vsync> is a headless test entry point. It accepts
 * XG_GAUNTLET_MAX=n (run the first n fights) and these settings:
 *   gauntlet_preset    story (default), character, gear or custom
 *   gauntlet_custom    the custom list: boss keys "D-FFF-C" (disc, field,
 *                      config) separated by commas
 *   gauntlet_parties   the parties picked: "D-FFF-C=a.b.c" separated by
 *                      semicolons (character ids, x for none)
 */

#include "card/heroes.h"
#include "extras/bestiary_data.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PC_GAUNTLET_MAX 160
#define PC_GAUNTLET_TABLE 0x200 /* a field's 16 battle configs (0x20 bytes each) */

enum { PC_GAUNTLET_FULL, PC_GAUNTLET_NONE, PC_GAUNTLET_25, PC_GAUNTLET_50, PC_GAUNTLET_REVIVE, PC_GAUNTLET_RECOVERIES };
enum { PC_GAUNTLET_STORY, PC_GAUNTLET_CHARACTER, PC_GAUNTLET_GEAR, PC_GAUNTLET_CUSTOM, PC_GAUNTLET_PRESETS };
enum { PC_GAUNTLET_IDLE, PC_GAUNTLET_WAITING, PC_GAUNTLET_RUNNING };

/* A boss: where the story starts it and what it is. */
typedef struct {
    int disc, field, config; /* disc 1 or 2, field number, config index in its table */
    int story;               /* story progress estimate, -1 unknown */
    int match;               /* the story progress of a party that is a match for it, where it is far too strong for
                              * the one at its own place; 0: story */
    int dated;               /* the story from its own battle's script (a progress test or set) */
    int gear;                /* a Gear battle */
    int set;                 /* the enemy set (m0) */
    int music;               /* the theme the story plays before it (a field music id), -1 none */
    unsigned char table[PC_GAUNTLET_TABLE];
    char name[160];          /* its enemies' names, UTF-8 */
} PcGauntletBoss;

/* The members with the party now (game side, port/src/game/main/gauntlet.c). */
typedef struct {
    int count;
    unsigned char ids[11];        /* character ids */
    unsigned char hasGear[11];    /* the character has a Gear */
    unsigned char rawNames[11][20]; /* gameState names, the game's text */
    unsigned char party[3];       /* the current party (0xFF none) */
} PcGauntletRoster;

/* ---- the boss list (port/src/extras/gauntlet_bosses.c, in every build: extras.cmake XG_EXTRAS_READERS) ---- */
typedef struct XgGauntletScan XgGauntletScan;
XgGauntletScan* xgGauntletScanBegin(void);       /* NULL: no disc image */
int xgGauntletScanStep(XgGauntletScan* s, int budget); /* 1 when done */
double xgGauntletScanProgress(const XgGauntletScan* s);
int xgGauntletScanDiscs(const XgGauntletScan* s);       /* bit 0 disc 1, bit 1 disc 2 */
/* The bosses in story order (malloc'd, the caller frees); the count. */
int xgGauntletScanResult(XgGauntletScan* s, PcGauntletBoss** out);
void xgGauntletScanFree(XgGauntletScan* s);
/* A gameState name (the game's text) as UTF-8, for the running version. */
int xgGauntletName(const unsigned char* text, int size, char* out, int outSize);
/* A single battle from the same discs. Remove scene actors while the event
 * flag is still set, then let pcGauntletAlone prepare the remaining fight. */
void xgGauntletDropActors(unsigned char config[0x20], int disc, const XgBeast* beasts, int count);
int xgGauntletFieldMusic(XgDisc* disc, int field, int config); /* the theme before this battle, -1 none */

/* ---- the platform (gauntlet.c) ---- */
void pcGauntletAlone(unsigned char config[0x20]);
void pcGauntletKey(const PcGauntletBoss* b, char* out, int size); /* "D-FFF-C" */
int pcGauntletPresetOf(const char* name);       /* -1 unknown */
const char* pcGauntletPresetName(int preset);   /* settings value */
const char* pcGauntletPresetLabel(int preset);
const char* pcGauntletRecoveryName(int recovery);
const char* pcGauntletRecoveryLabel(int recovery);
int pcGauntletPreset(void);
void pcGauntletSetPreset(int preset);
int pcGauntletRecoverySetting(void);
void pcGauntletSetRecovery(int recovery);
int pcGauntletBossesFollow(void); /* gauntlet_bosses: they follow the party's level; a run keeps what it began with */
void pcGauntletSetBossesFollow(int on);
int pcGauntletAutoSetting(void); /* gauntlet_auto: the COM fights with the party (xg-9rjj.3) */
void pcGauntletSetAuto(int on);
int pcGauntletTimerSetting(void); /* gauntlet_timer: show the stopwatch during a run */
void pcGauntletSetTimer(int on);
/* 1 while the timer shows. Either output may be NULL. A best of 0 means no comparable clear. */
int pcGauntletClock(unsigned* vblanks, unsigned* best);
/* The preset's bosses (indexes into bosses), the custom one from
 * gauntlet_custom; returns the count (at most max). */
int pcGauntletSelect(int preset, const PcGauntletBoss* bosses, int count, int* out, int max);
/* The custom list as indexes into bosses / from them. */
void pcGauntletSetCustom(const PcGauntletBoss* bosses, const int* list, int count);
/* The party picked for a boss (0xFF none); 0 when none was picked (then the
 * current party). */
int pcGauntletPartyFor(const PcGauntletBoss* b, unsigned char party[3]);
void pcGauntletSetPartyFor(const PcGauntletBoss* b, const unsigned char party[3]);
/* A fight's party as it will fight: picked members the roster has (a Gear
 * fight: only those with a Gear), in order; the count (0: skipped). */
int pcGauntletFightParty(const PcGauntletBoss* b, const PcGauntletRoster* roster, unsigned char out[3]);

/* The legacy headless start waits for the field or world map. */
int pcGauntletBegin(const char* name, const PcGauntletBoss* bosses, const int* picks, int count,
                    const PcGauntletRoster* roster);
/* From the Extras hub: keep the game in memory and start the selected save's
 * run. The scan is sorted by story progress. The count is -1 for an unusable
 * save. Launch returns the number of fights, or 0 if it could not start. */
int pcGauntletLaunchAvailable(const char** why);
int pcGauntletSavedFights(const PcGauntletBoss* bosses, int count, const unsigned char* block);
int pcGauntletLaunch(const PcGauntletBoss* bosses, int count, const unsigned char* block);
/* Indexes into the story-ordered scan, both discs, known progress through
 * story inclusive. Returns at most max and never more than PC_GAUNTLET_MAX. */
int pcGauntletUpTo(const PcGauntletBoss* bosses, int count, int story, int* picks, int max);
/* The records key for ready-made heroes: level ("boss" where it fits the
 * boss), supplies, other equipment than the story's, and whether one hero's
 * level or equipment was changed. */
void pcGauntletHeroName(const XgHeroLoadout* loadout, char* out, int size);
/* A run's name without the mark of one whose bosses follow the party's level
 * (*follows): the records keep such runs apart. */
const char* pcGauntletPlainName(const char* name, int* follows);
/* Launch with a checked copy of party at the given 16-bit story progress.
 * picks holds count valid indexes into bosses, in fighting order. name is a
 * records key (1-63 printable ASCII bytes, no double quotes or backslashes).
 * Returns the number of playable fights, or 0 on refusal. */
int pcGauntletLaunchRecord(const PcGauntletBoss* bosses, const int* picks, int count, const XgPartyRecord* party,
                           int story, const char* name);
/* The level of a party that is a match for this boss: a story party's at its
 * place, or a higher one where the boss is far too strong for that party. */
int pcGauntletBossFits(const PcGauntletBoss* b);
/* The same with ready-made heroes. Where their level fits the boss, each
 * fight's party is made of heroes (its party.level is not used) at
 * pcGauntletBossFits. 0 also where one of these parties cannot be made. */
int pcGauntletLaunchHeroes(const PcGauntletBoss* bosses, const int* picks, int count, const XgHeroLoadout* heroes,
                           int story, const char* name);
/* The game's side, between two fights: such heroes, full, at that fight's
 * level with what is left of their items. 0: the party stays as it is. */
int pcGauntletFitParty(int fight);
int pcGauntletFightLevel(int index); /* the heroes' level there, 0 where it does not fit the boss */
/* Where the bosses follow the party's level: the level that fits this fight's
 * boss (pcGauntletBossFits), who fights, and what ready-made heroes are made
 * of (NULL: a save's party). 0: the boss is as in the story. */
int pcGauntletBossLevel(unsigned char party[3], int* gear, const XgHeroLoadout** heroes);
int pcGauntletLaunchActive(void);
int pcGauntletMenuIntroActive(void);
void pcGauntletLeave(void);
void pcGauntletVBlank(void);
void pcGauntletCancel(void); /* waiting: no run; running: quit after this fight */
int pcGauntletStatus(int* current, int* count, int* retries, int* skipped, int* quitting);
const char* pcGauntletName(void);
const char* pcGauntletFightName(int index);
/* The last run's end: 1 completed, 0 not, -1 none yet. */
int pcGauntletLastResult(void);

/* Records (gauntlets.json). */
typedef struct {
    char gauntlet[64];
    int fights, skipped, retries;
    unsigned int vblanks;
    char recovery[8], difficulty[8], when[24];
} PcGauntletRecord;
const char* pcGauntletRecordsPath(void);
int pcGauntletRecords(PcGauntletRecord* out, int max); /* the newest first */
/* Fastest clear (fewest vblanks, no skips) per gauntlet, recovery, difficulty and fight count.
 * A tie keeps the earlier run and its retries. Sorted in menu order by gauntlet ("saved-story" first),
 * recovery and difficulty, then by increasing fight count. Unknown names come last in byte order. */
int pcGauntletBestTimes(PcGauntletRecord* out, int max);

/* The game side (port/src/game/main/gauntlet.c), for the menu. */
void pcGauntletRoster(PcGauntletRoster* out);

/* Tests: the env's autostart, the state as plain values. */
void pcGauntletPoll(void); /* each field/world-map start check: XG_GAUNTLET_AUTOSTART */

#ifdef __cplusplus
}
#endif

#endif
