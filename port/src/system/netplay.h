#ifndef PORT_SYSTEM_NETPLAY_H
#define PORT_SYSTEM_NETPLAY_H

/*
 * Netplay: two players over UDP in input-delay lockstep (netplay.c has the
 * whole story; xenogears --netplay host|join ...). The protocol and the
 * lockstep queue are netplay_core.h.
 */

#include <stddef.h>

#include "card/heroes.h"
#include "card/party.h"
#include "arena_roster.h"

#ifdef __cplusplus
extern "C" {
#endif

/* main(): "--netplay ..." taken off the arguments (1), none (0), or a usage
 * error (-1). Then netplayConnect, before hwInit: the handshake and the
 * session's start options; 0 when there is no session. `disc`: the image
 * the game will open (party vs party reads its character-code table: the
 * names' check). */
int netplayArgs(int* argc, char*** argv);
int netplayConnect(const char* disc);
int netplayActive(void);
/* A menu connection still needs the game thread to run the next poll.
 * This includes the roster lobby and the handoff to the match's boot. */
int netplayWaiting(void);
int netplayRosterLobbyBusy(void);
static inline int netplayBusy(void) { return netplayActive() || netplayWaiting(); }
/* 1 (and a note) in a session: `what` would change this side's game alone
 * (options.c starts, gauntlet.c, arena.c, the cards). */
int netplayRefuses(const char* what);

/* pad.c's padVBlank: every vblank, the pacing to real time (and the session's
 * end once Battling is left); then, where the pads are filled, this side's
 * input in and both pads out (waits for the other side's). */
void netplayPace(void);
void netplayFrame(unsigned local, unsigned* port1, unsigned* port2);
/* pad.c's padPumpEvents (also the settings menu's and a pause's loop): the
 * other side heard, and this one kept alive while no vblank comes. */
void netplayIdle(void);

/* ---- a session started from the F1 menu (netplay_launch.c) ---- */

typedef struct {
    int host;          /* 1: host (player 1), 0: join */
    char code[64];     /* the word both players type */
    int port;          /* host: its UDP port */
    char address[256]; /* join: host:port */
    int delay;         /* host: the input delay in vblanks, 1..15 */
    int progress;      /* host: the story progress the Gear list follows, 0..1000 */
    int versus;        /* host: a versus battle (else Battling) ... */
    int joinerPicks;   /* ... the formation player 2's choice, or ... */
    int table, config; /* ... this one (host); join: the formation chosen, if pick */
    int pick;          /* join: a formation chosen (for a host that lets player 2 choose) */
    int battlingOnly;  /* join: accept only a Gear Battling session */
    int minigame;      /* a minigame session (system/minigame.h): host, the two-player match of ... */
    int minigameGame, minigameTerms; /* ... this minigame with these terms; join: only such a session */
    int minigameAs;    /* ... this side's own character there, its id plus one (0: none named) */
    int minigameAs2;   /* host: the second side's character where the COM plays it, likewise */
    int party[3];      /* host: the party (character ids, 255 none) */
    int partyVsParty;  /* host: party vs party (each player brings their own) */
    int hasParty;      /* a checked save record is attached */
    char roster[ARENA_LOADOUT_CODE]; /* both players approve the same roster before launching */
    XgPartyRecord record; /* ... (checked) */
    int heroesFollow;      /* host, party vs party: the record is of ready-made heroes "As the other side" ... */
    XgHeroLoadout heroes;  /* ... these: made again at the joiner's level once its party is here */
    XgPartyRecord secondRecord; /* Player 2's saved party after a mixed roster review */
    int mixedRoster;
    uint8_t rosterHostItems[ARENA_ROSTER_ITEMS]; /* host inventory for enemy-only proposals */
} NetplayStart;
enum { NETPLAY_IDLE, NETPLAY_STARTING, NETPLAY_HOSTING, NETPLAY_JOINING, NETPLAY_LOADING, NETPLAY_CONNECTED, NETPLAY_OVER };

enum { NETPLAY_ROSTER_IDLE, NETPLAY_ROSTER_WAITING, NETPLAY_ROSTER_REVIEW, NETPLAY_ROSTER_READY, NETPLAY_ROSTER_FAILED };
uint64_t netplayCompatibilityId(void);
int netplayRosterLobbyStart(const NetplayStart* start);
int netplayRosterLobbyState(NetplayStart* start, char* proposal, char* detail, size_t detailSize);
void netplayRosterLobbyConfirm(const char* proposal, const XgPartyRecord* party, const XgPartyRecord* second);
void netplayRosterLobbyStop(void);

/* Returns 1 when the connection worker starts. */
int netplayLaunch(const NetplayStart* start);
/* Its state now (NETPLAY_*), and what goes with it: the port (hosting), the
 * host's address (joining), the other player's address (connected; and its
 * input delay), why it ended (over: netplay.c's word, "desync 1234", or
 * "exit N", "start ..."). */
int netplaySessionState(void);
const char* netplaySessionDetail(void);
int netplaySessionDelay(void);
int netplaySessionPaused(void); /* the other player paused */
int netplaySessionLost(void);   /* the connection is lost: the session waits for it (up to a minute) */
/* Host, party vs party: a player's party was refused (1, with the reason,
 * card/party.h XG_PARTY_*, and the member's character id or 255), the
 * session waiting on for another; 0 none. */
int netplaySessionRefusedParty(int* reason, int* member);
void netplaySessionStop(void);
/* The running game's story progress (field variable 0), for the host's Gears;
 * its party (a versus battle's: Fei and Citan when none). */
int netplaySessionStory(void);
/* Menu lifecycle. Poll on the game thread while the menu is open or at vblank. */
int netplayMenuConnect(const NetplayStart* start);
int netplayMenuPoll(void);
int netplayMenuStartingBattle(void);
void netplayMenuCancel(void);
void netplayMenuStatus(const char* line);

#ifdef __cplusplus
}
#endif

#endif /* PORT_SYSTEM_NETPLAY_H */
