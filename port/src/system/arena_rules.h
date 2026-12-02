#ifndef XG_ARENA_RULES_H
#define XG_ARENA_RULES_H

/*
 * The arena's match rules for custom teams, as the menu applies them (F1 >
 * Extras, port/src/ui/arena.cpp draws them and calls these): what each side
 * holds, the teams a loadout needs before its review, whether the disc in the
 * drive can field a loadout, the players' confirmation on one machine, and the
 * online lobby's outcome. The loadout's review itself (pcArenaLoadoutChanged,
 * pcArenaLoadoutReady, pcArenaLoadoutApprove) is declared in arena_roster.h and
 * kept in arena_rules.c with them.
 *
 * No drawing and no disc: the disc's battle records come in as a catalog; the
 * stage list (arena.c), the controller profile (pad.c), the COM sides
 * (arena.c) and the lobby (netplay_launch.c) are called, and the unit test
 * (test/arenarulestest.c) stands in for them.
 */

#include "arena_roster.h"
#include "extras/bestiary_data.h"
#include "netplay.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The battle records a custom team chooses from (extras/bestiary_data.h, read
 * from the disc in the drive): the enemies that fight on foot, and the Gears
 * an enemy can be assigned. pcArenaCatalogTakes says which records belong in
 * which list (gear 0: the enemies, 1: the Gears). */
typedef struct {
    const XgBeast* enemies;
    int enemyCount;
    const XgBeast* gears;
    int gearCount;
} ArenaCatalog;

int pcArenaCatalogTakes(const XgBeast* record, int gear);
/* The record of an enemy (or Gear) id in a list: its set and type; NULL when not there. */
const XgBeast* pcArenaCatalogFind(const XgBeast* list, int count, ArenaEnemy id);
/* 1 when the disc can field the loadout: its stage is one of the stage list's,
 * every enemy is in the catalog, and with Gears in use every assigned Gear is
 * too. The review's Confirm (locally, and on each peer online) waits for it. */
int pcArenaLoadoutPlayable(const ArenaLoadout* loadout, const ArenaCatalog* catalog);

/* The enemies a side may hold beside the saved party's `members` on it (mixed
 * teams; 0 otherwise): player 1's side (0) has three battle slots, player 2's
 * (1) five. */
int pcArenaSideCap(int side, int members);
/* `copies` of an enemy at the end of a team, each with every stat at 100%:
 * 1 when the team holds them under `cap` (pcArenaSideCap), else 0 and nothing added. */
int pcArenaTeamAdd(ArenaEnemyTeam* team, ArenaEnemy enemy, int copies, int cap);
/* The enemy in `slot` taken out: the ones after it move up with their Gears and
 * stats; an empty team's items go too. */
void pcArenaTeamRemove(ArenaEnemyTeam* team, int slot);
/* 1 when a draft's teams can go to review: each side within its cap (members[]:
 * the saved characters on each side, as for pcArenaSideCap), and
 *   - enemy teams against a character party: player 2 has enemies, and with
 *     `both` (enemy teams on both sides) player 1 too;
 *   - mixed teams (loadout->mixed): online, each player's own side as it
 *     stands; on one machine, at least one enemy in all and each side someone
 *     (its saved characters or an enemy).
 * The saves the mode needs are the menu's to check. */
int pcArenaTeamsReady(const ArenaLoadout* loadout, int both, int online, const int members[2]);

/* Confirming on one machine (the review's Confirm): each player presses Select
 * on their own controller (pad.h: the profile's device for their port) to
 * confirm the loadout, or to take it back. A press counts when the button was
 * up the frame before, and a controller connected, taken away or swapped takes
 * that player's confirmation back and waits for its button to be let go. A
 * COM's side (pcVersusComSetting) is ready with the loadout as it stands.
 * Nothing is confirmed while canApprove is 0 (pcArenaLoadoutPlayable). */
typedef struct {
    unsigned device[2];     /* each player's controller (SDL_JoystickID) last frame; 0 none */
    unsigned char held[2];  /* its Select was down last frame */
} ArenaConfirmPads;

#define ARENA_CONFIRM_BUTTON 13 /* Select in the controller profile (pad.h padGamepadHeld) */

/* The review opens: a Select already down is no confirmation. */
void pcArenaConfirmBegin(ArenaConfirmPads* pads);
/* Once a frame while the review shows: the controllers read, the review's approvals changed. */
void pcArenaConfirmPoll(ArenaLoadoutReview* review, ArenaConfirmPads* pads, int canApprove);

/* The online loadout lobby (netplay.h netplayRosterLobby*) as the menu shows
 * it: its state, what goes with it, and when both players confirmed the same
 * loadout (NETPLAY_ROSTER_READY) the lobby closed and 1: both peers launch the
 * agreed match, `agreed`. 0 otherwise. */
typedef struct {
    int state;                         /* NETPLAY_ROSTER_* */
    NetplayStart agreed;               /* the session's start (review: the records under review) */
    char proposal[ARENA_LOADOUT_CODE]; /* the loadout under review ("" none yet) */
    char detail[200];                  /* why it failed */
} ArenaLobby;

int pcArenaLobbyPoll(ArenaLobby* lobby);

#ifdef __cplusplus
}
#endif
#endif
