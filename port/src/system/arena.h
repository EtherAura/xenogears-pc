#ifndef PORT_ARENA_H
#define PORT_ARENA_H

/*
 * The Battle arena, for the menu (F1 > Extras > Battle arena, port/src/ui/
 * arena.cpp; xg-htn.35.16): Battling's own PLAYER1 VS PLAYER2 from any
 * field, and back. The game's side and the whole story: include/pc_arena.h,
 * port/src/game/main/arena.c.
 *
 * Settings (settings.ini, XG_<KEY>):
 *   arena_player2_keyboard  1: while Battling runs, the keyboard plays on
 *                           port 2 (player 2) and port 1 is the first
 *                           gamepad's (player 1); 0 (default): port 2 is
 *                           the second gamepad
 *   arena_versus_gears      1: in a versus battle the party fights in its
 *                           Gears (the members who have one); 0 (default):
 *                           on foot or in Gears as it walks
 *   netplay_port, netplay_delay, netplay_address
 *                           Online (port/src/ui/arena.cpp): the port and
 *                           input delay to host with, the last host joined
 *   arena_all_gears         1: every Gear (Argento too) in the arena's Gear
 *                           select; 0 (default): those the story has
 *                           reached, as the game lists them
 *   arena_music             the battle music of arena battles (Battling,
 *                           versus battles; online the host's): 0 (default)
 *                           the game's own, n the game's music ID n - 1
 *                           (1..ARENA_MUSIC_IDS; the menu lists the
 *                           jukebox's songs by title)
 *   arena_battling_mode     the match Go to the arena starts: 0 (default)
 *                           Battling's main menu, 1 PLAYER1 VS COM, 2
 *                           PLAYER1 VS PLAYER2, 3 COM VS COM (BONUS
 *                           BATTLING's modes, at their Gear select)
 *   arena_com_level         the COM's level in the battle modes and the
 *                           minigames: 0 Easy, 1 (default) Normal, 2 Hard
 *                           (Battling's COM LEVEL)
 *   arena_p1_com, arena_p2_com
 *                           1: that side of a versus battle is the COM's
 *                           (its enemies by their own scripts, its party
 *                           fighters by port/src/game/battle/com.c); 0
 *                           (default) the player's (online the host's)
 *   arena_com_show          1: a COM's turns show its command ring, lists
 *                           and cursor at a player's pace; 0 (default) it
 *                           simply acts (online the host's)
 *   gauntlet_auto           1: the COM fights a boss gauntlet with the
 *                           party; 0 (default) the player does
 *   arena_opponent_hp       1: in a versus battle the Enemy info window
 *                           (Select) lists the opponent's HP and EP, whatever
 *                           the Enemy info setting; 0 (default): no window
 *                           there (online the host's)
 *   arena_stage             the stage of a mirror match or party vs party:
 *                           0 (default) the match's own (the mirror's
 *                           formation, in Blackmoon Forest), n stage n - 1 of
 *                           the list (pcArenaStageId; any other value is 0);
 *                           a match keeps the one it was asked with
 *   arena_heroes_p1, arena_heroes_p2, arena_heroes_online,
 *   arena_heroes_gauntlet   the ready-made heroes of a party picker (player 1,
 *                           player 2, online, the boss gauntlet), as
 *                           "heroes 50 few 0 1:62 2": whether they or a save
 *                           are chosen ("save" first), their level, what they
 *                           carry (none, few, plenty) and three character ids,
 *                           "-" for nobody, each with a level of their own if
 *                           any; after them "strong" or "best" for other
 *                           equipment, "other" (players 1 and 2) or "boss"
 *                           (the gauntlet) for the level of whom they meet
 *                           (card/heroes.h xgHeroTextRead)
 * XG_ARENA=1: asked from the start (headless runs).
 * XG_VERSUS=<table>,<config>: a versus battle asked from the start;
 * XG_VERSUS=mirror: a mirror match.
 * XG_ARENA_MATCH=<vblank>:practice,<table>,<config>[,current|new|a.b.c]:
 * a local versus battle with one player and idle enemies.
 * XG_ARENA_MATCH=<vblank>:fight,<64 hex digits>[,gears]
 * One player fights with the running game's party. The 32 config bytes
 * include the stage. Append ,gears to start in Gears where allowed.
 * XG_ARENA_MATCH=<vblank>:party,<card>.<number>[.<id>...],<card>.<number>[.<id>...]:
 * party vs party from those saves (system/arena.c's header); a mirror match
 * or party vs party ends with ,arena=<n> for stage n (one of the list's).
 * hero.<level>.<id>[.<id>[.<id>]] in a save's place: ready-made heroes of that
 * level (card/heroes.h), without a save.
 * XG_VERSUS_VIEW=1|2: this window shows that player's side in a mirror match
 * (as an online session's player does), not the side whose turn it is.
 */

#include "card/party.h"
#include "pc_arena.h"

#ifdef __cplusplus
extern "C" {
#endif

/* pcArenaPhase (the same values as include/pc_arena.h's session). */
enum {
    ARENA_PHASE_IDLE,     /* nothing asked */
    ARENA_PHASE_PENDING,  /* asked: starts at the next moment the player walks free in a field */
    ARENA_PHASE_STARTING, /* taken: the arena's music loads in the field */
    ARENA_PHASE_LEAVING,  /* the field leaves for Battling */
    ARENA_PHASE_IN,       /* in Battling (or back in the field, before the music) */
};

int pcArenaRequest(void); /* 1: asked */
void pcArenaCaptureMenuPicture(void);
char* pcArenaWriteMenuPicture(void); /* SDL-allocated path, owned by the session launcher */
void pcArenaCancel(void); /* a request not taken yet */
int pcArenaPhase(void);
int pcArenaKeyboardOffered(void); /* the keyboard can play as player 2 (pad.c padSetKeyboardPort) */
/* Pad 2 has a player of its own now: Battling's PLAYER1 VS PLAYER2 or a PRACTICE with USER on Gear 2, a
 * versus battle whose player 2 is not the COM, or a minigame match for two players. pad.c (weak there) then
 * keeps each pad's controller; otherwise the controller played last is pad 1 (xg-zag0g). */
int pcArenaPad2Playing(void);
int pcArenaPadsHeld(void); /* a fight is starting behind the menu or its shatter */
int pcArenaPlayer2Keyboard(void);
void pcArenaSetPlayer2Keyboard(int on);
int pcArenaAllGearsSetting(void); /* every Gear in the arena's Gear select */
void pcArenaSetAllGears(int on);
/* Battling's match (arena_battling_mode, xg-9rjj.1): ARENA_BATTLING_MENU, or
 * one of BONUS BATTLING's modes, started at its Gear select. */
enum {
    ARENA_BATTLING_MENU = 0,
    ARENA_BATTLING_PVC = 1, /* PLAYER1 VS COM */
    ARENA_BATTLING_PVP = 2, /* PLAYER1 VS PLAYER2 */
    ARENA_BATTLING_CVC = 3, /* COM VS COM */
};
int pcArenaBattlingModeSetting(void);
void pcArenaSetBattlingMode(int mode);
int pcArenaComLevelSetting(void); /* arena_com_level: 0 Easy, 1 Normal, 2 Hard */
void pcArenaSetComLevel(int level);
/* COM sides (xg-9rjj; include/pc_arena.h): a versus battle's side (0 player
 * 1's, 1 player 2's) is the COM's; a COM's turns are shown. (A boss
 * gauntlet's party: gauntlet.h pcGauntletAutoSetting.) */
int pcVersusComSetting(int side);
void pcVersusSetCom(int side, int on);
int pcArenaComShowSetting(void);
void pcArenaSetComShow(int on);
#define ARENA_MUSIC_IDS 74 /* the game's music IDs 0..73 (the field's music selector, US and JP) */
int pcArenaMusicSetting(void); /* arena_music: 0 the game's own, else music ID + 1 */
void pcArenaSetMusic(int value);
/* The stages a mirror match or party vs party can be fought on (system/arena.c
 * lists them, each checked by a run): the list's i-th stage's number (0..74;
 * -1 past the list); arena_stage (0 the match's own, else stage number + 1,
 * one of the list's), as pcArenaMusicSetting gives arena_music. */
int pcArenaStageCount(void);
int pcArenaStageId(int i);
int pcArenaStageSetting(void);
void pcArenaSetStage(int value);

/* Versus battles (player 2 commands an enemy formation; include/pc_arena.h):
 * battle table 0..252 (the debug selector's), config 0..15. pcVersusPhase:
 * ARENA_PHASE_IDLE, PENDING, LEAVING (the field starts the battle) or IN, and
 * the formation asked for or running. */
int pcVersusRequest(int table, int config);
int pcVersusRequestMirror(void); /* a mirror match (include/pc_arena.h): player 2 commands a copy of the party */
int pcVersusPartyRulesSetting(void);
void pcVersusSetPartyRules(int on);
int pcVersusGearsSetting(void); /* the party in its Gears (those who have one) */
void pcVersusSetGears(int on);
int pcVersusCallGearSetting(void);
void pcVersusSetCallGear(int on);
int pcVersusExitGearSetting(void);
void pcVersusSetExitGear(int on);
/* What each player sees (include/pc_arena.h): this machine's player, set by
 * netplay (1 host, 2 joiner; 0 one screen); the opponent's HP and EP. */
void pcVersusSetPerspective(int player);
int pcVersusPerspective(void);
int pcVersusOpponentHpSetting(void);
void pcVersusSetOpponentHp(int on);
void pcVersusCancel(void);
int pcVersusPhase(int* table, int* config);

/* Matches from anywhere (xg-htn.35.144; system/arena.c has the story): the
 * game kept in memory, the match from its canonical start, then back.
 * pcArenaMatchStart: Battling (table: ARENA_BATTLING_*, its menu or the
 * mode whose Gear select it starts at; config: the COM level 0..2; party
 * unused) or a versus
 * battle (the formation; the party's character ids 0..10, 255 none, the
 * first someone; fromSave: the members as the save has them, else as a new
 * game makes them; ignored before a game is loaded) or a minigame (table:
 * minigame.h's MINIGAME_*; config: its terms, pcMinigameTerms; party unused;
 * fromSave: the kept game's party plays). pcArenaMatchPhase:
 * ARENA_PHASE_IDLE, PENDING (asked: at the next vblank), IN (the match runs)
 * or LEAVING (the kept game comes back), and the match's kind. */
enum {
    ARENA_MATCH_BATTLING = 1,
    ARENA_MATCH_VERSUS = 2,
    ARENA_MATCH_MIRROR = 3, /* a versus battle against a copy of the party */
    ARENA_MATCH_ROSTER = 5, /* a player-built enemy roster */
    ARENA_MATCH_PARTY = 4,  /* party vs party: each player's own party (pcArenaMatchStartParty) */
    ARENA_MATCH_MINIGAME = 6, /* a field minigame (minigame.h): table the minigame, config its terms */
};
int pcArenaMatchAvailable(const char** why); /* 0 with why (a sentence) where a match cannot start now */
int pcArenaGameLoaded(void); /* 1: a game is being played (its party is what a match from the save starts with) */
/* The loaded game's current party in order, empty places left out. Returns
 * 1 with a checked record, or 0 with the reason (why may be NULL). */
int pcArenaGameParty(XgPartyRecord* out, XgPartyWhy* why);
/* Apply a checked record to a fresh game, rebuilding the Gears from their
 * saved parts when allowed. */
void pcArenaPartyFromRecord(const XgPartyRecord* record, int allowGears);
/* A minigame whose field is Disc 1's alone (minigame.h pcMinigameDisc1): 1 when a match of it can start, with
 * that disc in the drive or its image at hand (it is put in for the match, and the kept game's disc comes back
 * with the kept game); 0 where neither is so: the match is not asked. Every other minigame: 1. */
int pcArenaMinigameReady(int game);
int pcArenaMatchStart(int kind, int table, int config, const int party[3], int fromSave); /* not ARENA_MATCH_PARTY */
int pcArenaMatchStartSaved(int kind, int table, int config, const XgPartyRecord* party);
int pcArenaMatchStartPractice(int table, int config, const XgPartyRecord* party);
/* One player with a checked party against a formation that needs no story event. */
int pcArenaMatchStartFight(const PcArenaFight* fight, const XgPartyRecord* party);
/* Party vs party (system/arena.c's header): player 1's party against player
 * 2's, each a checked party record (card/party.h; they may be the same save,
 * the same members). 1 when asked; 0 with why where not (a match cannot
 * start now, or a record fails xgPartyCheck). */
int pcArenaMatchStartParty(const XgPartyRecord* player1, const XgPartyRecord* player2, const char** why);
/* A save's party as XG_ARENA_MATCH gives it (<card>.<number>[.<id>...]),
 * packed from the cards with the code table `codes`, or ready-made heroes
 * (hero.<level>.<id>[.<id>[.<id>]]), which no card is read for: 1 when packed
 * and checked (the reason on stderr where not). disc: the image the heroes'
 * tables are read from, NULL for the running game's. */
int pcArenaPackSave(const char* spec, const unsigned char* codes, const char* disc, XgPartyRecord* out);
/* Online party vs party (netplay.c): the session's two records, player 1's
 * (the host's) and player 2's, checked; each of the session's boots starts
 * the match with them (system/arena.c's header). NULL, NULL: none. */
void pcArenaSessionParties(const XgPartyRecord* player1, const XgPartyRecord* player2);
void pcArenaSessionVersus(int kind, int table, int config, const int members[3], const XgPartyRecord* party);
/* An online minigame (netplay.c): the session's minigame (minigame.h's MINIGAME_*) and its two-player terms;
 * each of its boots writes that minigame's start with no kept game. */
void pcArenaSessionMinigame(int game, int terms);
int pcArenaMatchPhase(int* kind);
int pcArenaMatchKind(void); /* the match's kind while one is asked or runs, else 0 */
void pcArenaMatchQuit(void); /* the menu's Leave the match: the kept game back */
void pcArenaVBlank(void);    /* every vblank (netplay.c netplayPace) */

#ifdef __cplusplus
}
#endif

#endif /* PORT_ARENA_H */
