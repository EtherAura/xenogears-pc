/*
 * The Battle arena, the platform's side (arena.h, include/pc_arena.h;
 * xg-htn.35.16): the request the menu makes (F1 > Extras > Battle arena,
 * port/src/ui/arena.cpp), what it shows, and player 2's keyboard.
 *
 * Battling's PLAYER1 VS PLAYER2 reads pad 1 for gear 1 and pad 2 for gear 2.
 * Port 2 is the second gamepad (pad.c); with only one gamepad, the setting
 * arena_player2_keyboard (default 0) puts the keyboard on port 2 while
 * Battling, a versus battle or a minigame match for two players runs (pad.c
 * padSetKeyboardPort), so player 1 plays on the gamepad and player 2 on the
 * keyboard. padSetKeyboardPort is weak: a pad.c without it still builds, port
 * 2 then only from a second gamepad.
 *
 * The setting arena_all_gears (default 0) offers every Gear in the arena's
 * Gear select (buildBattlingGearList), not only those the story has reached.
 *
 * XG_ARENA=1: asked from the start (headless runs): the arena starts at the
 * first moment the player walks free in a field.
 *
 * Versus battles (include/pc_arena.h): the menu asks for a formation, a
 * battle table and a config (port/src/extras/versus_list.c lists them from
 * the disc); XG_VERSUS=<table>,<config> asks from the start (headless).
 *
 * Matches from anywhere (xg-htn.35.144): the menu's Go to the arena and
 * Fight work wherever the game is (the title, a menu, a battle, the world
 * map, a field). At the next vblank the game is kept in memory, a whole
 * state as a save takes it (savestate.c stateRequestRestart, never on disk),
 * and starts again by a soft reset into the match's canonical start, the one
 * an online session boots into (netplay.c):
 *   - Battling: kernel mode 4, Battling's main menu (BONUS BATTLING >
 *     PLAYER1 VS PLAYER2), or the Gear select of the BONUS BATTLING mode
 *     the menu chose (PLAYER1 VS COM, PLAYER1 VS PLAYER2, COM VS COM; its
 *     COM level; pcArenaBattlingModeAsked, xg-9rjj.1), with the kept game's
 *     story progress (field
 *     variable 0: the Gear list) and Battling's records and bonus settings
 *     (gameState + 0x2344); Every Gear as in a field's session; no boot
 *     logo, and asked from the menu its first start shatters the menu's
 *     picture as a battle's start does (pcBattleShatterMenu, src/battle);
 *   - a versus battle: field 22 at the story's start (field variable 0 = 0),
 *     the party chosen, the formation asked for at once, as XG_VERSUS asks:
 *     the battle starts when the field first lets the party walk (on disc 1
 *     when its image is at hand). The party: the current one, Fei and Citan
 *     as a new game makes them, or members picked; the kept game's members
 *     come as its save has them (their records, abilities, names and Gears),
 *     HP, EP and Gear HP and fuel full; a new game's otherwise, and always
 *     before a game was loaded (the title);
 *   - a minigame (xg-4zrl; minigame.h): its field at the entrance its terms
 *     name, the kept game's party to play it (minigame.c pcMinigameStartState);
 *     no boot logo and no shatter: the field fades in as the story's does.
 * The player keeps the picture they came from until the match's first one,
 * and what lies between runs as fast as the machine can (matchwait.h).
 * Each soft reset while the match runs (a Rematch, the player's own
 * Start+Select+L1+R1) starts it again the same way; for a rematch Battling
 * goes straight into the same two Gears in the same mode (its entry bytes,
 * port/src/game/battling/arena.c). Leave at the match's end (the game's side:
 * port/src/game/main/arena.c), EXIT in Battling's menu, a versus battle
 * that ends without the prompt, or Leave the match in the menu: the kept
 * game is put back at the next vblank, exactly as it was. Save states (and
 * rewind) are off meanwhile (savestate.c stateAvailable). For online matches
 * netplay.c owns the kept game and the negotiated start.
 * XG_ARENA_MATCH=<vblank>:battling[,<mode>[,<level>]] | <vblank>:versus,<table>,<config>[,current|new|a.b.c]
 * | <vblank>:practice,<table>,<config>[,current|new|a.b.c] | <vblank>:fight,<64 hex digits>[,gears]
 * | <vblank>:mirror[,current|new|a.b.c] | <vblank>:party,<save>,<save> asks for
 * a match at that vblank (headless runs). Practice is a local versus battle
 * with one player, idle enemies and no damage or costs. A fight takes the
 * running game's party against the enemies as they act in the story. The
 * digits give the 32 config bytes in order, including the stage. Append
 * ,gears to start in Gears where the formation allows. Battling's
 * <mode> is 1 PLAYER1 VS COM, 2 PLAYER1 VS PLAYER2, 3 COM VS COM (0, the
 * default: its main menu), <level> the COM level 0..2. A party vs party
 * <save> is <card>.<number>[.<id>[.<id>[.<id>]]]: card 1 or 2, the save's
 * number (No.12 in its title), then the members' character ids in order (the
 * save's own party without them), player 1's first: party,2.12.0.2.4,1.2
 * is card 2's No.12 with Fei, Citan and Billy against card 1's No.02 as it
 * was saved. Or a <save> is hero.<level>.<id>[.<id>[.<id>]]: ready-made heroes
 * (card/heroes.h), one to three characters 0..10 all at that level 1..99, who
 * need no save: party,hero.50.0.2.4,hero.50.1.6.8. A mirror match or party
 * vs party takes ,arena=<n> at the end:
 * stage n (the game's number, 0..74, one of the stage list's below), else
 * the setting arena_stage's: 800:mirror,0.2.4,arena=23 and
 * 800:party,2.12.0.2.4,1.2,arena=23 are fought on stage 23 (the Zeboim
 * ruins); a stage not in the list is refused (the match not asked).
 * <vblank>:minigame,<minigame>[,<opponent>[,<seats>[,<character 1>[,
 * <character 2>]]]] asks for a minigame (minigame.h: cards, its opponent
 * 0..4; rps and metronome, their opponent 0; pop and balloons, their level
 * 0..1; the seats: 1 for player 1 with the minigame's own second side, 2 for
 * two players, or a letter a side, p a player, c the COM, n nobody on the
 * second, as in pc or cc; the settings' without them; who plays, a
 * character 0..10 each, the party's own without them).
 * <vblank>:online,host,<port>,minigame,<minigame>[,<opponent>[,<character>[,
 * <seats>[,<character 2>]]]] and <vblank>:online,join,<host:port>,minigame[,
 * <character>] ask for an online session as the menu's Host and Join do
 * (netplay_launch.c: this game kept, and back at the session's end), with
 * XG_NETPLAY_CODE's code; the character (0..10) is that side's own, the
 * seats two letters as above (pp without them), and the second character
 * the host's choice for a second side the COM plays.
 * <vblank>:roster,<team>,<team> asks for custom enemy teams, each
 * BANK.TYPE[+BANK.TYPE...] (an enemy set and its type; "party" or
 * "party=a.b.c" for player 1's is a character party against the other team),
 * and <vblank>:roster,mixed,<save>[+BANK.TYPE...],<save>[+BANK.TYPE...] for
 * mixed teams: each side a save's party, as party vs party's, with its
 * enemies (at least one enemy in all; player 1's side holds three fighters,
 * player 2's five): 600:roster,mixed,2.11.0.1+1.0,2.10.0.2+1.1+1.1 is
 * card 2's No.11 with Fei, Elly and a Jackal against No.10's Fei, Citan and
 * two Hobgobs. One side's <save> may be "none": that side is its enemies
 * only (600:roster,mixed,2.12.7+47.0+8.0,none+45.1+45.2), and may end with
 * /<card>.<number> for its items, that save's. An enemy's stat
 * percentages follow its type, BANK.TYPE*HP.ATTACK.ETHER.DEFENCE.ETHERDEFENCE.AGILITY
 * (the Review enemy stats page's rows, 25 to 400): 47.0*100.300.100.100.100.100
 * is Big Joe with three times his physical attack. A request longer than
 * envMatch's buffer, or whose party is none of the words above, starts no
 * match and is told on stderr.
 *
 * Mirror matches (xg-htn.35.143; the battle's side: port/src/game/battle/
 * mirror.c): a versus battle where player 2 commands a copy of player 1's
 * party, the mirror's formation (include/pc_arena.h VERSUS_MIRROR_TABLE and
 * CONFIG) on the stage the players chose (the stage list below, Blackmoon
 * Forest by default: pcVersusStage);
 * from the menu as a match (ARENA_MATCH_MIRROR), XG_VERSUS=mirror from the
 * start. Local only for now: online sessions offer none.
 *
 * Party vs party (xg-htn.35.143, ARENA_MATCH_PARTY): a mirror match whose
 * two sides each come from a party record (port/src/card/party.h: a memory
 * card save's members, packed and checked), player 1's in slots 0-2 and
 * player 2's in 3-5. The two records are the match's only input from the
 * saves (online, the two the session exchanged: below): player 1's is
 * applied here at each canonical start (pcArenaPartyFromRecord: its members'
 * records, abilities and names, HP and EP full, its items and rounds; its
 * Gear numbers and their saved parts when Gears are allowed (call Gear or
 * versus Gears: pcVersusApplySavedGears), else on foot (Gear 0xFF); nothing
 * else of the save), player 2's by the battle the same way
 * (port/src/game/battle/mirror.c, pcVersusPartyRecord). A rematch applies
 * both again from the same bytes: the same parties, fresh.
 *
 * Online party vs party (xg-htn.35.143, step 2.4; netplay.c): the session's
 * process is handed both records once its handshake is over
 * (pcArenaSessionParties: the host's as player 1, the joiner's as player 2,
 * each checked by both machines), and each of its boots starts the match
 * the way a local one starts (pcArenaStartState: the same code, player 1's
 * record applied the same way), player 2's taken by the battle as above. A
 * rematch (the session's soft reset) applies them again; nothing is sent
 * again.
 *
 * A minigame online (xg-4zrl.11; netplay.c): the session is handed the
 * minigame and its two-player terms (pcArenaSessionMinigame), and each of
 * its boots writes that minigame's start with no kept game (the players'
 * own games differ, and the start is part of the state both sides hash):
 * the characters its terms name, else Fei's party, as before a game is loaded. Player 2 is the other machine's pad, so
 * the match runs as the two-player one does here (pcMinigameMatch answers
 * for the session), Rematch is the session's soft reset and Leave its end.
 */
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>

#include "common.h"
#include "psyq.h"
#include "main/game_state.h"
#include "arena.h"
#include "arena_roster.h"
#include "card/heroes.h"
#include "card/party.h"
#include "card/saves.h"
#include "cd/cd.h"
#include "fieldspeed.h"
#include "gauntlet.h"
#include "hw.h"
#include "gpu/gpu.h"
#include "matchwait.h"
#include "minigame.h"
#include "netplay.h"
#include "pc_arena.h"
#include "pc_minigame.h"
#include "pc_photo.h"
#include "pc_wide.h"
#include "savestate.h"
#include "settings.h"
#include "start.h"
#include "env.h"
#include "stateimage.h"

_Static_assert((int)ARENA_PHASE_IDLE == (int)PC_ARENA_IDLE && (int)ARENA_PHASE_STARTING == (int)PC_ARENA_STARTING &&
                   (int)ARENA_PHASE_LEAVING == (int)PC_ARENA_LEAVING && (int)ARENA_PHASE_IN == (int)PC_ARENA_IN,
               "the menu's phases are the session's");
_Static_assert((int)ARENA_PHASE_LEAVING == (int)PC_VERSUS_LEAVING && (int)ARENA_PHASE_IN == (int)PC_VERSUS_IN,
               "the menu's phases are the versus session's");

void padSetKeyboardPort(int port) __attribute__((weak));

/* Party vs party reads the on-foot part of the record (pc_arena.h). */
_Static_assert(offsetof(XgPartyRecord, m3B8_gearEquip) == PC_PARTY_BYTES &&
                   offsetof(XgPartyRecord, m3_count) == PC_PARTY_COUNT &&
                   offsetof(XgPartyRecord, m4_members) == PC_PARTY_MEMBERS &&
                   offsetof(XgPartyRecord, m10_characters) == PC_PARTY_CHARACTERS &&
                   offsetof(XgPartyRecord, m1FC_abilities) == PC_PARTY_ABILITIES &&
                   offsetof(XgPartyRecord, m25C_names) == PC_PARTY_NAMES &&
                   offsetof(XgPartyRecord, m298_itemIds) == PC_PARTY_ITEM_IDS &&
                   offsetof(XgPartyRecord, m2C8_itemCounts) == PC_PARTY_ITEM_COUNTS &&
                   offsetof(XgPartyRecord, m2F8_ammoIds) == PC_PARTY_AMMO_IDS &&
                   offsetof(XgPartyRecord, m328_ammoCounts) == PC_PARTY_AMMO_COUNTS &&
                   offsetof(XgPartyRecord, m358_ammoTable) == PC_PARTY_AMMO_TABLE,
               "the party record's layout as pc_arena.h gives it to the game");
_Static_assert(sizeof(GameStateCharacter) == XG_PARTY_RECORD && sizeof(GameStateSize20) == XG_PARTY_ABILITY &&
                   sizeof(gameState.m0_names[0]) == XG_PARTY_NAME &&
                   sizeof(gameState.m22B8_ammoCounts) == XG_PARTY_AMMO_TABLE,
               "the party record holds the game's own records");

static int pending;
static int envRead;
static int keyboardOn; /* the keyboard is on port 2 now */
static int keyboardPlace; /* something runs that the keyboard can be player 2's in, chosen or not (pcArenaKeyboard) */
typedef struct {
    int onePlayer;
    int solo;
    const PcArenaFight* fight;
} MatchTerms;
static int matchOnline(void);
static MatchTerms matchTerms(void);
static int minigamePlayer2(void);

static int versusPending;
int pcVersusSessionBusy(void);

int netplayRefuses(const char* what) __attribute__((weak)); /* system/netplay.c */

int pcArenaRequest(void) {
    if (netplayRefuses != NULL && netplayRefuses("the arena")) return 0; /* the session's own game only */
    if (pcArenaSession() != PC_ARENA_IDLE || pcVersusSessionBusy()) {
        return 0;
    }
    pending = 1;
    return 1;
}

void pcArenaCancel(void) {
    pending = 0;
}

static unsigned char directParams[6]; /* XG_ARENA=2,GEAR1,GEAR2[,WINS[,COM]]: a match without the menus */
static int directAsked;

/* main: Battling's entry bytes, battlingEntryParams[0..5] and the result [6]
 * on the PS1; on the PC each an object of its own (pc_link: separate names),
 * so each is written by its name (port/src/game/battling/arena.c too) */
extern u8 battlingEntryParams, battlingEntryMatchType, battlingEntryGear1, battlingEntryGear2;
extern u8 battlingEntryWinsNeeded, battlingEntryComLevel;

int pcArenaPending(void) {
    if (!envRead) {
        const char* s = envText("XG_ARENA");
        envRead = 1;
        if (s != NULL && atoi(s) != 0) {
            pending = 1;
            if (atoi(s) == 2) {
                /* the entry block Battling reads: mode 2 (an event fight, the Gear
                 * select skipped), match type, the two Gears, wins needed, COM level
                 * (headless oracle runs, work/battling60) */
                int v[4] = {0, 1, 2, 3};
                const char* p = s;
                int n = 0;
                while (n < 4 && (p = strchr(p, ',')) != NULL) {
                    v[n++] = atoi(++p);
                }
                directParams[0] = 2;
                directParams[1] = 0;
                directParams[2] = (unsigned char)v[0];
                directParams[3] = (unsigned char)v[1];
                directParams[4] = (unsigned char)v[2];
                directParams[5] = (unsigned char)v[3];
                directAsked = 1;
            }
        }
    }
    return pending;
}

/* The field's session (arena_field.c), in place of the main menu's entry. */
int pcArenaDirectEntry(void) {
    if (!directAsked) {
        return 0;
    }
    battlingEntryParams = directParams[0];
    battlingEntryMatchType = directParams[1];
    battlingEntryGear1 = directParams[2];
    battlingEntryGear2 = directParams[3];
    battlingEntryWinsNeeded = directParams[4];
    battlingEntryComLevel = directParams[5];
    directAsked = 0;
    return 1;
}

void pcArenaTaken(void) {
    pending = 0;
}

int pcArenaPhase(void) {
    int session = pcArenaSession();
    return session != PC_ARENA_IDLE ? session : pending ? ARENA_PHASE_PENDING : ARENA_PHASE_IDLE;
}

int pcArenaKeyboardOffered(void) {
    return padSetKeyboardPort != NULL;
}

int pcArenaPlayer2Keyboard(void) {
    settingsDescribe("arena_player2_keyboard", "Battle arena: player 2 plays on the keyboard, player 1 on the first "
                                               "gamepad, in Battling, a versus battle or a minigame for two (0/1)");
    return settingsBool("arena_player2_keyboard", 0);
}

/* At once where the keyboard has a place now; an online session keeps the port its match started with. */
void pcArenaSetPlayer2Keyboard(int on) {
    settingsSetInt("arena_player2_keyboard", on != 0);
    settingsSave();
    if (keyboardPlace && !matchOnline()) {
        pcArenaKeyboard(1);
    }
}

int pcArenaAllGearsSetting(void) {
    settingsDescribe("arena_all_gears", "Battle arena: every Gear to choose from, whatever the story has reached (0/1)");
    return settingsBool("arena_all_gears", 0);
}

void pcArenaSetAllGears(int on) {
    settingsSetInt("arena_all_gears", on != 0);
    settingsSave();
}

/* ---- the battle music (xg-htn.35.146) ----
 *
 * The players choose the song of arena battles from the jukebox's list
 * (port/src/ui/arena.cpp); the game starts it where it starts the battle's
 * music: a versus battle's as the field starts a random battle's (the
 * field's own load, arena_field.c), Battling's as the field loads it before
 * op 0xBF (a field's session) or, in a match (started from the kernel, no
 * field), as the field would (port/src/game/battling/arena.c). Online the
 * setting is one of those that change the game: the host's, sent in the
 * handshake and held on both sides (netplay.c), so both games load the same
 * song at the same frame. */

int pcArenaMusicSetting(void) {
    settingsDescribe("arena_music", "Battle arena: the battle music, 0 the game's own, n the game's music ID n - 1 "
                                    "(F1 > Extras > Battle arena lists them by title)");
    int v = settingsInt("arena_music", 0);
    return v >= 0 && v <= ARENA_MUSIC_IDS ? v : 0;
}

void pcArenaSetMusic(int value) {
    settingsSetInt("arena_music", value >= 0 && value <= ARENA_MUSIC_IDS ? value : 0);
    settingsSave();
}

int pcArenaBattlingModeSetting(void) {
    settingsDescribe("arena_battling_mode", "Battle arena: the match Battling starts at, 0 its main menu, 1 Player 1 "
                                            "vs COM, 2 Player 1 vs Player 2, 3 COM vs COM (their Gear select)");
    int v = settingsInt("arena_battling_mode", 0);
    return v >= 0 && v <= 3 ? v : 0;
}

void pcArenaSetBattlingMode(int mode) {
    settingsSetInt("arena_battling_mode", mode >= 0 && mode <= 3 ? mode : 0);
    settingsSave();
}

int pcArenaComLevelSetting(void) {
    settingsDescribe("arena_com_level", "Battle modes and minigames: the COM's level, 0 Easy, 1 Normal, 2 Hard");
    int v = settingsInt("arena_com_level", 1);
    return v >= 0 && v <= 2 ? v : 1;
}

void pcArenaSetComLevel(int level) {
    settingsSetInt("arena_com_level", level >= 0 && level <= 2 ? level : 1);
    settingsSave();
}

/* ---- COM sides (xg-9rjj; include/pc_arena.h) ----
 *
 * Each side of a versus battle is a player's or the COM's (arena_p1_com,
 * arena_p2_com); an Auto boss gauntlet's party is the COM's (gauntlet_auto).
 * The game asks while the battle runs (port/src/game/battle/com.c, versus.c):
 * online the settings are the host's, held for the session (netplay.c's
 * list), so both games give the same answers. */
static const char* comKey(int side) {
    return side ? "arena_p2_com" : "arena_p1_com";
}

int pcVersusComSetting(int side) {
    settingsDescribe("arena_p1_com", "Versus battles: player 1's side is the COM's (0/1)");
    settingsDescribe("arena_p2_com", "Versus battles: player 2's side is the COM's (0/1)");
    return settingsBool(comKey(side != 0), 0);
}

void pcVersusSetCom(int side, int on) {
    settingsSetInt(comKey(side != 0), on != 0);
    settingsSave();
}

int pcArenaComShowSetting(void) {
    settingsDescribe("arena_com_show", "Battle modes: a COM's turns show its command ring, lists and cursor at a "
                                       "player's pace (1), or it simply acts (0)");
    return settingsBool("arena_com_show", 0);
}

void pcArenaSetComShow(int on) {
    settingsSetInt("arena_com_show", on != 0);
    settingsSave();
}

int pcGauntletState(void); /* gauntlet.c (include/pc_gameplay.h) */

int pcComSide(int side) {
    if (side < 0 || side > 1) return 0;
    MatchTerms terms = matchTerms();
    if (terms.onePlayer) return side == 1 && terms.solo;
    if (pcVersusSession() == PC_VERSUS_IN) return pcVersusComSetting(side);
    return side == 0 && pcGauntletState() == PC_GAUNTLET_RUNNING && pcGauntletAutoSetting();
}

int pcComLevel(void) {
    return pcArenaComLevelSetting();
}

int pcComShow(void) {
    return matchTerms().solo ? 0 : pcArenaComShowSetting();
}

int pcArenaMusic(int def) {
    const PcArenaFight* fight = matchTerms().fight;
    int v = fight != NULL ? fight->music + 1 : pcArenaMusicSetting();
    int id = v > 0 ? v - 1 : def;
    pcArenaLog("battle music: %d%s", id, v > 0 ? " (chosen)" : " (the game's)");
    return id;
}

/* The field's data, as the disc has it (constant: the field never writes it). */
extern unsigned char musicLookupTable[];

int pcArenaMusicSelector(int id, int* wave, int* flags) {
    if (id < 0 || id >= ARENA_MUSIC_IDS) return 0;
    *wave = musicLookupTable[2 * id];
    *flags = musicLookupTable[2 * id + 1];
    return 1;
}

/* ---- the stage of a mirror match or party vs party (xg-htn.35.143) ----
 *
 * The players choose the battle's stage (its arena: the config's +2,
 * m2_arenaId; directory 0x0F files 2n + 6 and 2n + 7, the model bundle and
 * the stage data with its slot positions and cameras) from this list; the
 * formation stays the mirror's (its enemy set loads as before). Each one is
 * checked by a run (work/agents/BD/PVP/NOTES.md, the stage section): player
 * 2's sprites (their VRAM column, x 0x180, y 0x1C0: no upload of the stage's
 * there), all six places 3 v 3 and 1 v 3, the camera. The slot bytes are a
 * real battle's of that stage (the field's or world map's table the game
 * reads; named beside each): the party's position slots (+4..+6) and player
 * 2's places, as the first three enemies (+0x18..+0x1A), so each side
 * stands where the game puts a party and its enemies there. The menu names
 * them (port/src/ui/arena.cpp). Online (step 2.4) the host's choice will be
 * one of the session's terms, as arena_music: the setting below, which a
 * session pins. */
static const struct {
    unsigned char id;        /* the stage */
    unsigned char party[3];  /* the config's +4..+6 */
    unsigned char places[3]; /* +0x18..+0x1A */
} stages[] = {
    {3, {0, 0, 0}, {0, 0, 0}},  /* Mountain Path: field 15 config 7 (random; places of its 2nd-4th enemies) */
    {1, {0, 0, 0}, {0, 0, 0}},  /* Blackmoon Forest: field 22 config 3 (random) */
    {7, {0, 0, 0}, {0, 0, 0}},  /* Duneman Isle: field 47 config 0 (random) */
    {14, {0, 0, 0}, {0, 0, 0}}, /* Nisan: field 474 config 0 (the town gate's battle) */
    {13, {0, 0, 0}, {0, 0, 0}}, /* Aveh Castle: field 147 config 8 (random) */
    {9, {1, 1, 1}, {1, 1, 1}},  /* Nortune sewers: field 239 config 1 (random) */
    {10, {0, 0, 0}, {0, 0, 0}}, /* Nortune Gear dock: field 256 config 1 (random) */
    {50, {0, 0, 0}, {0, 0, 0}}, /* Ethos headquarters: field 339 config 0 (random) */
    {71, {0, 0, 0}, {0, 0, 0}}, /* Ethos transport, on deck: field 333 config 0 (random) */
    {23, {0, 0, 0}, {0, 0, 0}}, /* Zeboim: field 363 config 7 (the dig site's; the ruins' slot 2 cuts player 1 off) */
    {30, {0, 0, 0}, {1, 1, 1}}, /* Lighthouse: field 403 config 0 (random) */
    {35, {0, 0, 0}, {0, 0, 0}}, /* Shevat: field 449 config 1 (random) */
    {38, {0, 0, 0}, {0, 0, 0}}, /* Grahf's on-foot battle: table 14 config 3 */
    {59, {0, 0, 0}, {0, 0, 0}}, /* Solaris: field 546 config 0 (random) */
    {32, {1, 1, 1}, {1, 1, 1}}, /* Anima Relic 1: field 632 config 0 (random) */
    {44, {0, 0, 0}, {0, 0, 0}}, /* world map grassland: world map 0 area 2 config 0 */
    {47, {0, 0, 0}, {0, 0, 0}}, /* world map badlands: world map 0 area 8 config 4 */
    {43, {0, 0, 0}, {0, 0, 0}}, /* world map snowfield: world map 0 area 13 config 3 */
};
#define STAGES ((int)(sizeof stages / sizeof stages[0]))
/* The default (a setting's value: stage n is n + 1): Blackmoon Forest, the
 * mirror match's stage before there was a list, with the places of a real
 * battle there (the old ones put player 2's third member at the back, by
 * the status bar). */
#define STAGE_DEFAULT (1 + 1)

/* The list's entry for a setting's value (n stage n - 1), -1 none. */
static int stageEntry(int value) {
    for (int i = 0; i < STAGES; i++) {
        if (value == stages[i].id + 1) return i;
    }
    return -1;
}

int pcArenaStageCount(void) {
    return STAGES;
}

int pcArenaStageId(int i) {
    return i >= 0 && i < STAGES ? stages[i].id : -1;
}

int pcArenaStageSetting(void) {
    settingsDescribe("arena_stage", "Battle arena: the stage of a mirror match or party vs party, n stage n - 1 of "
                                    "those F1 > Extras > Battle arena lists (default 2, Blackmoon Forest; online the "
                                    "host's)");
    int v = settingsInt("arena_stage", STAGE_DEFAULT);
    return stageEntry(v) >= 0 ? v : STAGE_DEFAULT;
}

void pcArenaSetStage(int value) {
    settingsSetInt("arena_stage", stageEntry(value) >= 0 ? value : STAGE_DEFAULT);
    settingsSave();
}

/* buildBattlingGearList (src/battling/bl_8007E528.c), as Battling starts:
 * only a Battle arena session, never the reception's own Bonus Battling. */
int pcArenaAllGears(void) {
    return (pcArenaSession() == PC_ARENA_IN || pcArenaMatchKind() == ARENA_MATCH_BATTLING) && pcArenaAllGearsSetting();
}

int pcVersusPartyRulesSetting(void) { return settingsBool("arena_versus_party_rules", 0); }

void pcVersusSetPartyRules(int on) {
    settingsSetInt("arena_versus_party_rules", on != 0);
    settingsSave();
}

int pcVersusGearsSetting(void) {
    settingsDescribe("arena_versus_gears", "Battle arena: in a versus battle the party fights in its Gears (0/1)");
    return settingsBool("arena_versus_gears", 0);
}

void pcVersusSetGears(int on) {
    settingsSetInt("arena_versus_gears", on != 0);
    settingsSave();
}

int pcVersusCallGearSetting(void) { return settingsBool("arena_versus_call_gear", 0); }

void pcVersusSetCallGear(int on) {
    settingsSetInt("arena_versus_call_gear", on != 0);
    settingsSave();
}

int pcVersusExitGearSetting(void) { return settingsBool("arena_versus_exit_gear", 0); }

void pcVersusSetExitGear(int on) {
    settingsSetInt("arena_versus_exit_gear", on != 0);
    settingsSave();
}

int pcArenaMatchGear(int actions) {
    const PcArenaFight* fight = matchTerms().fight;
    if (fight != NULL) return (actions & PC_GEAR_RIDE) && fight->gears;
    return ((actions & PC_GEAR_RIDE) && pcVersusGearsSetting()) ||
           ((actions & PC_GEAR_CALL) && pcVersusCallGearSetting()) ||
           ((actions & PC_GEAR_EXIT) && pcVersusExitGearSetting());
}

/* pcVersusBattleSetup (port/src/game/battle/versus.c): a versus battle's
 * party in its Gears. */
int pcVersusGears(void) {
    return pcVersusSession() == PC_VERSUS_IN && pcArenaMatchGear(PC_GEAR_RIDE);
}

/* ---- what each player sees (xg-htn.35.143) ----
 *
 * Each player sees their own side's status bar, as though they were player 1
 * (port/src/game/battle/mirror.c); the opponent's HP and EP only when the
 * match lets them (the Enemy info window, port/src/game/battle/enemyinfo.c).
 * Both are pictures only: the two games of a session stay the same whatever
 * each shows. */

static int perspective;         /* this machine's player online (netplay.c), 0 one screen */
static int perspectiveEnv = -1; /* XG_VERSUS_VIEW: -1 not read yet */

int pcVersusPerspective(void) {
    if (perspectiveEnv < 0) {
        long view = envInt("XG_VERSUS_VIEW", 0);
        perspectiveEnv = view == 1 || view == 2 ? (int)view : 0;
    }
    return perspectiveEnv != 0 ? perspectiveEnv : perspective;
}

void pcVersusSetPerspective(int player) {
    perspective = player == 1 || player == 2 ? player : 0;
}

int pcVersusOpponentHpSetting(void) {
    settingsDescribe("arena_opponent_hp", "Battle arena: in a versus battle the Enemy info window (Select) lists the "
                                          "opponent's HP and EP (0/1; online the host's)");
    return settingsBool("arena_opponent_hp", 0);
}

void pcVersusSetOpponentHp(int on) {
    settingsSetInt("arena_opponent_hp", on != 0);
    settingsSave();
}

/* arena: 1 as Battling, a versus battle or a minigame match for two starts, 0 at its end and on every frame of a
 * field without a session (arena_field.c). A minigame match is played in such a field: while one for two players
 * is on, 0 leaves the keyboard player 2's. */
void pcArenaKeyboard(int arena) {
    keyboardPlace = !matchTerms().onePlayer && (arena || minigamePlayer2());
    int on = keyboardPlace && pcArenaKeyboardOffered() && pcArenaPlayer2Keyboard();
    if (on != keyboardOn && padSetKeyboardPort != NULL) {
        keyboardOn = on;
        padSetKeyboardPort(on);
    }
}

/* ---- versus battles ---- */

static int versusTable;
static int versusConfig;
static int versusEnvRead;
static int versusMirror; /* the request is a mirror match or party vs party (VERSUS_KIND_*), 0 not */

/* a versus battle asked for or running */
int pcVersusSessionBusy(void) {
    return versusPending || pcVersusSession() != PC_VERSUS_IDLE;
}

int pcVersusRequest(int table, int config) {
    if (table < 0 || table > 252 || config < 0 || config > 15 || pcVersusSession() != PC_VERSUS_IDLE ||
        pcArenaSession() != PC_ARENA_IDLE || pending) {
        return 0;
    }
    versusTable = table;
    versusConfig = config;
    versusPending = 1;
    versusMirror = 0;
    return 1;
}

int pcVersusRequestMirror(void) {
    if (!pcVersusRequest(VERSUS_MIRROR_TABLE, VERSUS_MIRROR_CONFIG)) {
        return 0;
    }
    versusMirror = VERSUS_KIND_MIRROR;
    return 1;
}

int pcVersusMirrorAsked(void) {
    return versusMirror;
}

void pcVersusCancel(void) {
    versusPending = 0;
}

int pcVersusPending(int* table, int* config) {
    if (!versusEnvRead) {
        int t, c, asked = portStartVersus(&t, &c); /* XG_VERSUS, or an online session's (options.c) */
        versusEnvRead = 1;
        if (asked == 2) {
            pcVersusRequestMirror();
        } else if (asked == 1) {
            pcVersusRequest(t, c);
        }
    }
    if (versusPending) {
        *table = versusTable;
        *config = versusConfig;
    }
    return versusPending;
}

void pcVersusTaken(void) {
    versusPending = 0;
}

int pcVersusPhase(int* table, int* config) {
    int session = pcVersusSession();
    *table = session != PC_VERSUS_IDLE ? pcVersusTable() : versusTable;
    *config = session != PC_VERSUS_IDLE ? pcVersusConfig() : versusConfig;
    return session != PC_VERSUS_IDLE ? session : versusPending ? ARENA_PHASE_PENDING : ARENA_PHASE_IDLE;
}

/* A session's steps on stderr with XG_ARENA_LOG=1 (versus battles: each
 * enemy turn's outcomes and player 2's choices). */
void pcArenaLog(const char* fmt, ...) {
    static int on = -1;
    va_list ap;

    if (pcPhotoDrawing()) return;
    if (on < 0) {
        on = envFlag("XG_ARENA_LOG");
    }
    if (!on) {
        return;
    }
    fputs("arena: ", stderr);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}

/* ---- matches from anywhere (xg-htn.35.144; the header above) ---- */

#define VERSUS_FIELD 22     /* a versus battle's start, as netplay.c's */
#define TITLE_FIELD 490     /* the title screen's field (the logo scene; the extras' field_locations.cpp) */
#define BATTLING_RECORDS 0x2344 /* Battling's records and bonus settings in gameState (12 bytes) */
#define BATTLING_RECORDS_SIZE 12

enum { MATCH_IDLE, MATCH_ASKED, MATCH_ON, MATCH_RETURNING };

void softReboot(void);           /* src/main/kernel.c: the game's soft reset */
int pcWideGetMode(void);         /* include/pc_wide.h */
int portGameMode(void);          /* memory.c: the mode bootGame started last (kernel.c's numbers) */
void xgVisitField(void) __attribute__((weak)); /* extras/save_vars.c */
int netplayActive(void) __attribute__((weak));
int netplayMenuStartingBattle(void) __attribute__((weak));
void netplayLeave(void) __attribute__((weak));
void netplaySoftReset(void) __attribute__((weak));
#pragma weak gpuCaptureGame15 /* (tests that link this file alone have no picture) */
/* matchwait.h (the same tests have no clock to run) */
#pragma weak matchWaitBegin
#pragma weak matchWaitBooted
#pragma weak matchWaitFrames
#pragma weak matchWaitVBlank
#pragma weak matchWaitEnd
#pragma weak matchWaitHeld
void pcVersusApplySavedGears(const XgPartyRecord* party);

static struct {
    int phase;        /* MATCH_* */
    int kind;         /* ARENA_MATCH_* */
    int table, config; /* versus: the formation; Battling: the mode (0 its menu, 1..3 BONUS BATTLING's) and COM level;
                        * a minigame: which, and its terms (minigame.h) */
    int party[3];     /* versus: character ids, 255 none */
    int fromSave;     /* versus: the members as the kept game has them */
    int hasRecord;    /* versus: an explicitly selected memory-card party */
    int practice;     /* local versus: one player against idle enemies, including rematches */
    int solo;         /* local versus: one player against the formation's own enemies */
    PcArenaFight fight;
    int armed;        /* 1: the next kernel boot starts the match; 2: this boot did */
    int rematch;      /* Battling: the game set its entry bytes for the rematch */
    int seen;         /* the match's mode reached since the start (Battling; the versus battle) */
    uint32_t askedAt; /* the vblank asked at */
    XgPartyRecord records[2]; /* party vs party: player 1's and player 2's parties (checked) */
    int stage;        /* mirror match, party vs party: the stage as arena_stage gives it (0 the match's own) */
    int intro;        /* Battling: its first start, which shatters the menu's picture (pcArenaHoldBattleIntro) */
} M;
/* The checked online match records, reapplied on every session boot (a minigame: which, and its terms). */
static struct {
    int kind, table, config;
    XgPartyRecord records[2];
    int party[3]; /* player 1's members (character ids, 255 none) */
} S;
static GameState keptState; /* the kept game's gameState, as the match was asked for */
static int gameSeen;        /* a field past the title, the world map or a battle since the boot: a game is loaded */
static int holdMenuIntro; /* shatter buffers left to draw before revealing the battle */
enum { MENU_PICTURE_W = 512, MENU_PICTURE_H = 288 };
static uint16_t menuPicture[MENU_PICTURE_W * MENU_PICTURE_H];
static int menuPictureW = MENU_PICTURE_W, menuPictureH = MENU_PICTURE_H; /* ... of which it fills this much */
static int haveMenuPicture;

static int matchOnline(void) {
    return netplayActive != NULL && netplayActive();
}

int pcArenaPractice(void) {
    return M.practice && M.phase == MATCH_ON && !matchOnline();
}

/* Controls may be assigned before pcArenaStartState marks the match on.
 * Online sessions always use their agreed settings. */
static MatchTerms matchTerms(void) {
    if ((M.phase != MATCH_ASKED && M.phase != MATCH_ON) || matchOnline()) return (MatchTerms){0};
    return (MatchTerms){M.practice || M.solo, M.solo, M.solo ? &M.fight : NULL};
}

int pcArenaMatchFight(PcArenaFight* out) {
    const PcArenaFight* fight = matchTerms().fight;
    if (fight == NULL || out == NULL) return 0;
    *out = *fight;
    return 1;
}

int pcArenaMatchSolo(void) {
    return matchTerms().solo;
}

/* A local minigame match is on, its second side a player's. */
static int minigamePlayer2(void) {
    return M.phase == MATCH_ON && M.kind == ARENA_MATCH_MINIGAME && !matchOnline() &&
           pcMinigameSeat(M.table, M.config, 1) == MINIGAME_SEAT_PLAYER;
}

/* Pad 2 has a player of its own (arena.h; pad.c then keeps each pad's controller, xg-zag0g): a versus battle
 * whose player 2 is not the COM, a minigame match for two players, or Battling's own two-player play while
 * Battling runs (battlingGameMode is the last Battling's outside it). Weak: a link without Battling's game C
 * has none. */
int pcBattlingPad2Playing(void) __attribute__((weak));

int pcArenaPad2Playing(void) {
    if (matchTerms().onePlayer) return 0;
    if (pcVersusSession() != PC_VERSUS_IDLE && !pcVersusComSetting(1)) {
        return 1;
    }
    if ((M.phase == MATCH_ASKED || M.phase == MATCH_ON) && M.kind == ARENA_MATCH_MINIGAME &&
        pcMinigameSeat(M.table, M.config, 1) == MINIGAME_SEAT_PLAYER) {
        return 1;
    }
    if (S.kind == ARENA_MATCH_MINIGAME && matchOnline()) {
        return 1; /* the other machine's player */
    }
    return portGameMode() == 4 && pcBattlingPad2Playing != NULL && pcBattlingPad2Playing();
}

static void menuPictureSize(int w, int h) {
    menuPictureW = w;
    menuPictureH = h;
}

void pcArenaCaptureMenuPicture(void) {
    menuPictureSize(MENU_PICTURE_W, MENU_PICTURE_H);
    haveMenuPicture = gpuCaptureMenu15(menuPicture, MENU_PICTURE_W, MENU_PICTURE_H);
}

/* The glass: the retail shatter's texture, and at most this many columns more on each side of it. */
enum { GLASS_W = 320, GLASS_H = 224, GLASS_MARGIN = 384 };

static int glassMargin(void) {
    return pcWideView < 0 || pcWideView > GLASS_MARGIN ? 0 : pcWideView;
}

/* The game's own picture, for a match that starts again out of it (a rematch, the player's reset): the glass's size,
 * a pixel for a pixel (only a view more than twice as wide as the PS1's has more of them than fit). */
static void captureGamePicture(void) {
    enum { MOST_W = MENU_PICTURE_W * MENU_PICTURE_H / GLASS_H };
    if (gpuCaptureGame15 == NULL) return;
    int w = GLASS_W + 2 * glassMargin();
    menuPictureSize(w < MOST_W ? w : MOST_W, GLASS_H);
    haveMenuPicture = gpuCaptureGame15(menuPicture, menuPictureW, menuPictureH);
}

char* pcArenaWriteMenuPicture(void) {
    if (!haveMenuPicture) return NULL;
    char* directory = userFolder();
    char* path = NULL;
    if (directory != NULL) {
        SDL_asprintf(&path, "%s.xg-arena-%016llx-%08x.rgb555", directory,
                     (unsigned long long)SDL_GetTicksNS(), SDL_rand_bits());
        SDL_free(directory);
    }
    if (path != NULL && !SDL_SaveFile(path, menuPicture, sizeof menuPicture)) {
        SDL_RemovePath(path);
        SDL_free(path);
        path = NULL;
    }
    haveMenuPicture = 0;
    return path;
}

static void readMenuPicture(void) {
    const char* path = envTextOf(SDL_getenv("XG_NETPLAY_INTRO_FILE"));
    if (path == NULL) return;
    size_t size = 0;
    void* data = SDL_LoadFile(path, &size);
    if (data != NULL && size == sizeof menuPicture) {
        memcpy(menuPicture, data, size);
        menuPictureSize(MENU_PICTURE_W, MENU_PICTURE_H);
        haveMenuPicture = 1;
    }
    SDL_free(data);
}

/* Upload the menu (or the picture a rematch was chosen on) as the same
 * texture the retail shatter would sample, including the side columns when
 * the battle uses widescreen. */
int pcArenaUploadMenuShatter(void) {
    if (!holdMenuIntro) return -1;
    static uint16_t picture[(2 * GLASS_W + 2 * GLASS_MARGIN) * GLASS_H];
    int margin = glassMargin();
    int width = GLASS_W + 2 * margin;
    uint16_t* center = picture + width * GLASS_H;
    for (int y = 0; y < GLASS_H; y++) {
        const uint16_t* row = menuPicture + y * menuPictureH / GLASS_H * menuPictureW;
        for (int x = 0; x < width; x++) {
            picture[y * width + x] = haveMenuPicture ? row[x * menuPictureW / width] : 0x8000;
        }
        memcpy(center + y * GLASS_W, picture + y * width + margin, GLASS_W * sizeof *picture);
    }
    RECT texture = {0x2C0, 0x100, GLASS_W, GLASS_H};
    LoadImage(&texture, center);
    pcWideCaptureLoad(&texture, picture, margin, 0);
    DrawSync(0);
    pcArenaLog("arena intro: glass shatter uses %s", !haveMenuPicture ? "a blank backdrop"
                                                     : menuPictureH == GLASS_H ? "the game's last picture" : "the menu");
    return margin;
}

/* kernelMain, where the boot logo would show: 1 when this boot is an arena
 * match's (it shows none: the match opens on its own start). Hold the settings
 * page on screen until the new mode can draw its shatter: a versus battle's
 * own start, or Battling's first start from the menu (pcBattleShatterMenu, the
 * menu's picture captured as the menu closed); a Battling rematch or reset
 * goes straight back in. */
int pcArenaHoldBattleIntro(void) {
    int versus = portStartVersus(NULL, NULL) != 0; /* XG_VERSUS, or an online session's */
    int battling = M.armed && M.kind == ARENA_MATCH_BATTLING;
    /* a minigame's field fades in: nothing to hold (a local match's, or an online session's) */
    int minigame = (M.armed && M.kind == ARENA_MATCH_MINIGAME) || (S.kind == ARENA_MATCH_MINIGAME && matchOnline());
    int battlingIntro = battling && M.intro && haveMenuPicture;
    int wantsIntro = (M.armed && !battling && !minigame) || battlingIntro || pcGauntletMenuIntroActive() ||
                     (matchOnline() && !minigame && (S.kind || versus));
    if (battling) M.intro = 0;
    /* The first draw fills only the back buffer. Keep the staging field
     * hidden until the shatter has drawn into both buffers. */
    holdMenuIntro = wantsIntro ? 2 : 0;
    if (holdMenuIntro && !haveMenuPicture && matchOnline()) readMenuPicture();
    if (holdMenuIntro) pcArenaLog("arena intro: holding the picture during %s setup", battling ? "Battling's" : "battle");
    else if (battling && matchWaitFrames) matchWaitFrames();
    else if (matchWaitEnd) matchWaitEnd(); /* a minigame's field fades in, Battling online opens on the boot logo */
    return wantsIntro || battling || minigame;
}

int pcArenaBattleIntroHidden(void) {
    if (netplayMenuStartingBattle && netplayMenuStartingBattle()) return 1;
    if (matchWaitHeld && matchWaitHeld()) return 1; /* since the match was asked for */
    return holdMenuIntro && (M.armed || matchOnline() || pcGauntletMenuIntroActive());
}

/* The staging field can open an invisible menu. Keep both pads quiet
 * through the shatter and loader too, up to the first battle frame. */
int pcArenaPadsHeld(void) {
    extern u8 battleInitVar0; /* the next fight in a chain, before its loader */
    if (matchOnline()) {
        if (!S.kind || S.kind == ARENA_MATCH_MINIGAME) return 0;
        /* Either player may have joined without going through the menu. */
        if (pcVersusSession() != PC_VERSUS_IN) return 1;
    }
    if (pcArenaBattleIntroHidden()) return 1;
    if (transitionBattleActive() && pcVersusSession() != PC_VERSUS_IDLE) return 1;
    return (transitionBattleActive() || battleInitVar0) &&
           pcGauntletStatus(NULL, NULL, NULL, NULL, NULL) == PC_GAUNTLET_RUNNING;
}

void pcArenaGlassShatterStarted(void) {
    if (pcPhotoDrawing()) return;
    if (!holdMenuIntro) return;
    if (--holdMenuIntro == 0) {
        pcArenaLog("arena intro: showing the glass shatter at vblank %u", hwVSyncCount());
        if (matchWaitEnd) matchWaitEnd();
    }
}

static int gameLoaded(void) {
    return gameSeen && !(portGameMode() == 1 && gameState.m231A_fieldID == TITLE_FIELD);
}

int pcArenaGameLoaded(void) {
    return gameLoaded();
}

int pcArenaGameParty(XgPartyRecord* out, XgPartyWhy* why) {
    if (!pcArenaGameLoaded()) {
        if (why != NULL) *why = (XgPartyWhy){XG_PARTY_BAD_SAVE, -1, "no game loaded"};
        return 0;
    }
    int members[XG_PARTY_MEMBERS] = {XG_PARTY_NONE, XG_PARTY_NONE, XG_PARTY_NONE};
    for (int k = 0, n = 0; k < XG_PARTY_MEMBERS; k++) {
        int id = gameState.m1D34_currentParty[k];
        if (id != XG_PARTY_NONE) members[n++] = id; /* leave invalid ids for the packer to refuse */
    }
    uint8_t codes[XG_PARTY_CODE_TABLE];
    return xgPartyPackGame(out, &gameState, members, xgPartyGameCodes(codes) ? codes : NULL, why) == XG_PARTY_OK;
}

int pcArenaMatchKind(void) {
    return M.phase != MATCH_IDLE ? M.kind : 0;
}

int pcArenaMatchPhase(int* kind) {
    if (kind != NULL) *kind = M.kind;
    switch (M.phase) {
    case MATCH_ASKED: return ARENA_PHASE_PENDING;
    case MATCH_ON: return ARENA_PHASE_IN;
    case MATCH_RETURNING: return ARENA_PHASE_LEAVING;
    default: return ARENA_PHASE_IDLE;
    }
}

int pcArenaMatchAvailable(const char** why) {
    if (why) *why = NULL;
    if (matchOnline()) {
        if (why) *why = "Not in an online session's window.";
        return 0;
    }
    if (M.phase != MATCH_IDLE || pcArenaSession() != PC_ARENA_IDLE || pcVersusSessionBusy() || pending) {
        if (why) *why = "A match is on.";
        return 0;
    }
    return stateRestartAvailable(why);
}

int pcArenaMinigameReady(int game) {
    return !pcMinigameDisc1(game) || cdBootDiscNumber() == 1 || (cdSwapOtherNumber() == 1 && cdSwapPath(1) != NULL);
}

static int matchStart(int kind, int table, int config, const int party[3], int fromSave, int stage,
                      const XgPartyRecord* record, int practice, const PcArenaFight* fight) {
    if (!pcArenaMatchAvailable(NULL) || (kind != ARENA_MATCH_BATTLING && kind != ARENA_MATCH_VERSUS &&
                                         kind != ARENA_MATCH_MIRROR && kind != ARENA_MATCH_PARTY && kind != ARENA_MATCH_ROSTER &&
                                         kind != ARENA_MATCH_MINIGAME)) {
        return 0;
    }
    if (kind == ARENA_MATCH_MINIGAME && !pcMinigameValid(table, config)) {
        return 0;
    }
    if (kind == ARENA_MATCH_MINIGAME && !pcArenaMinigameReady(table)) {
        pcArenaLog("match not asked: minigame %s is played from disc 1, and no image of that disc is at hand",
                   pcMinigameId(table));
        return 0;
    }
    if (kind == ARENA_MATCH_MIRROR || kind == ARENA_MATCH_PARTY) {
        table = VERSUS_MIRROR_TABLE;
        config = VERSUS_MIRROR_CONFIG;
    }
    if (kind == ARENA_MATCH_BATTLING && (table < 0 || table > 3 || config < 0 || config > 2)) {
        return 0;
    }
    if (kind != ARENA_MATCH_BATTLING && kind != ARENA_MATCH_MINIGAME) {
        int members = 0;
        if (table < 0 || table > 252 || config < 0 || config > 15 || party == NULL || party[0] < 0 || party[0] > 10) {
            return 0;
        }
        for (int i = 0; i < 3; i++) {
            if (party[i] == 255) continue;
            if (party[i] < 0 || party[i] > 10 || (members & (1 << party[i]))) return 0;
            members |= 1 << party[i];
        }
        for (int i = 0; i < 3; i++) M.party[i] = party[i];
    }
    M.kind = kind;
    M.practice = practice;
    M.solo = fight != NULL;
    M.fight = fight != NULL ? *fight : (PcArenaFight){0};
    M.hasRecord = record != NULL;
    if (M.hasRecord) M.records[0] = *record;
    M.table = table;
    M.config = config;
    M.fromSave = fromSave && gameLoaded() && kind != ARENA_MATCH_PARTY;
    M.stage = kind != ARENA_MATCH_MIRROR && kind != ARENA_MATCH_PARTY ? 0 : stageEntry(stage) >= 0 ? stage : STAGE_DEFAULT;
    M.rematch = 0;
    M.seen = 0;
    M.armed = 1;
    M.intro = kind == ARENA_MATCH_BATTLING;
    if (kind == ARENA_MATCH_BATTLING) haveMenuPicture = 0; /* only the menu's, captured after this ask */
    M.askedAt = hwVSyncCount();
    M.phase = MATCH_ASKED;
    __builtin_memcpy(&keptState, &gameState, sizeof keptState);
    /* (a record: of a save or of ready-made heroes) */
    const char* from = M.hasRecord ? "its record" : M.fromSave ? "from a save" : "a new game's";
    if (kind == ARENA_MATCH_MINIGAME) {
        pcArenaLog("match asked at vblank %u in mode %d (a game %s): minigame %s, terms %d", M.askedAt, portGameMode(),
                   gameSeen ? "loaded" : "not loaded", pcMinigameId(table), config);
    } else if (kind == ARENA_MATCH_PARTY) {
        pcArenaLog("match asked at vblank %u in mode %d (a game %s): party vs party table %d config %d, player 1 %d,%d,%d, "
                   "player 2 %d,%d,%d (their records)",
                   M.askedAt, portGameMode(), gameSeen ? "loaded" : "not loaded", table, config, M.party[0], M.party[1],
                   M.party[2], M.records[1].m4_members[0], M.records[1].m4_members[1], M.records[1].m4_members[2]);
    } else if (fight != NULL) {
        const char* digits = "0123456789abcdef";
        char hex[2 * sizeof fight->config + 1] = {0};
        for (size_t i = 0; i < sizeof fight->config; i++) {
            hex[2 * i] = digits[fight->config[i] >> 4];
            hex[2 * i + 1] = digits[fight->config[i] & 15];
        }
        pcArenaLog("match asked at vblank %u in mode %d (a game %s): fight,%s%s, party %d,%d,%d (%s)",
                   M.askedAt, portGameMode(), gameSeen ? "loaded" : "not loaded", hex, fight->gears ? ",gears" : "",
                   M.party[0], M.party[1], M.party[2], from);
        if (fight->music != -1) pcArenaLog("match music: %d", fight->music);
    } else if (kind != ARENA_MATCH_BATTLING) {
        pcArenaLog("match asked at vblank %u in mode %d (a game %s): %s table %d config %d, party %d,%d,%d (%s)",
                   M.askedAt, portGameMode(), gameSeen ? "loaded" : "not loaded",
                   kind == ARENA_MATCH_MIRROR ? "mirror match" : practice ? "practice" : "versus battle", table,
                   config, M.party[0], M.party[1], M.party[2], from);
    } else {
        pcArenaLog("match asked at vblank %u in mode %d, field %d (a game %s): Battling, story progress %d", M.askedAt,
                   portGameMode(), keptState.m231A_fieldID, gameSeen ? "loaded" : "not loaded",
                   keptState.m1930_fieldVarsBackup[0]);
    }
    if (M.stage != 0) pcArenaLog("match stage: %d", M.stage - 1);
    stateRequestRestart(1, softReboot);
    if (matchWaitBegin) matchWaitBegin();
    return 1;
}

/* A mirror match's or party vs party's stage: the setting's (arena_stage), as
 * the menu shows it when the match is asked; kept for its rematches. */
int pcArenaMatchStart(int kind, int table, int config, const int party[3], int fromSave) {
    return kind != ARENA_MATCH_PARTY &&
           matchStart(kind, table, config, party, fromSave, pcArenaStageSetting(), NULL, 0, NULL);
}

static void recordMembers(const XgPartyRecord* record, int party[3]) {
    for (int i = 0; i < 3; i++) party[i] = record->m4_members[i];
}

static int matchStartSaved(int kind, int table, int config, const XgPartyRecord* record, int practice,
                           const PcArenaFight* fight) {
    uint8_t codes[XG_PARTY_CODE_TABLE];
    int party[3];
    if (kind != ARENA_MATCH_MIRROR && kind != ARENA_MATCH_VERSUS && kind != ARENA_MATCH_ROSTER) return 0;
    if (record == NULL || !xgPartyGameCodes(codes) || xgPartyCheck(record, codes, NULL) != XG_PARTY_OK) return 0;
    recordMembers(record, party);
    return matchStart(kind, table, config, party, 0, pcArenaStageSetting(), record, practice, fight);
}

int pcArenaMatchStartSaved(int kind, int table, int config, const XgPartyRecord* record) {
    return matchStartSaved(kind, table, config, record, 0, NULL);
}

int pcArenaMatchStartPractice(int table, int config, const XgPartyRecord* record) {
    return matchStartSaved(ARENA_MATCH_VERSUS, table, config, record, 1, NULL);
}

int pcArenaMatchStartFight(const PcArenaFight* fight, const XgPartyRecord* party) {
    if (fight == NULL || (fight->config[1] & 0x20) || fight->music < -1 || fight->music >= ARENA_MUSIC_IDS) return 0;
    for (int i = 8; i < 16; i++) {
        if ((fight->config[i] & 0x7F) != 0x7F) {
            return matchStartSaved(ARENA_MATCH_VERSUS, 0, 0, party, 0, fight);
        }
    }
    return 0;
}

/* The FNV-1a of a record's bytes, for the log: the same on every machine. */
static uint32_t recordHash(const XgPartyRecord* r) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < sizeof *r; i++) h = (h ^ ((const uint8_t*)r)[i]) * 16777619u;
    return h;
}

static int matchStartParty(const XgPartyRecord* p1, const XgPartyRecord* p2, int stage, const char** why) {
    uint8_t codes[XG_PARTY_CODE_TABLE];
    XgPartyWhy refused;
    int party[3];
    if (why) *why = NULL;
    if (p1 == NULL || p2 == NULL || !pcArenaMatchAvailable(why)) return 0;
    int haveCodes = xgPartyGameCodes(codes);
    for (int p = 0; p < 2; p++) {
        /* the browser checked them; checked again here, as a peer's will be */
        if (xgPartyCheck(p ? p2 : p1, haveCodes ? codes : NULL, &refused) != XG_PARTY_OK) {
            pcArenaLog("party vs party: player %d's party refused: %s", p + 1, refused.text);
            if (why) *why = "A party could not be used.";
            return 0;
        }
    }
    recordMembers(p1, party);
    M.records[0] = *p1;
    M.records[1] = *p2;
    pcArenaLog("party vs party: player 1's record fnv1a %08x, player 2's %08x", (unsigned)recordHash(p1),
               (unsigned)recordHash(p2));
    return matchStart(ARENA_MATCH_PARTY, 0, 0, party, 0, stage, NULL, 0, NULL);
}

int pcArenaMatchStartParty(const XgPartyRecord* p1, const XgPartyRecord* p2, const char** why) {
    return matchStartParty(p1, p2, pcArenaStageSetting(), why);
}

int pcVersusStage(unsigned char party[3], unsigned char places[3]) {
    if (matchTerms().fight != NULL) return -1;
    /* a local match's own (as asked); else the setting (XG_VERSUS=mirror, and
     * online, where the session pins it to the host's) */
    int local = M.phase == MATCH_ON && (M.kind == ARENA_MATCH_MIRROR || M.kind == ARENA_MATCH_PARTY);
    int custom = pcArenaRosterStage();
    int i = stageEntry(custom ? custom : local ? M.stage : pcArenaStageSetting());
    if (i < 0) return -1;
    for (int k = 0; k < 3; k++) {
        party[k] = stages[i].party[k];
        places[k] = stages[i].places[k];
    }
    return stages[i].id;
}

const unsigned char* pcVersusPartyRecord(int player) {
    if (player != 1 && player != 2) return NULL;
    if (player == 2 && pcArenaRosterMixed()) return (const unsigned char*)pcArenaRosterSecondParty();
    if (S.kind == ARENA_MATCH_PARTY && matchOnline()) return (const unsigned char*)&S.records[player - 1];
    if (M.phase != MATCH_ON || M.kind != ARENA_MATCH_PARTY) return NULL;
    return (const unsigned char*)&M.records[player - 1];
}

void pcArenaSessionParties(const XgPartyRecord* player1, const XgPartyRecord* player2) {
    if (player1 == NULL || player2 == NULL) {
        memset(&S, 0, sizeof S);
        return;
    }
    S.records[0] = *player1;
    S.records[1] = *player2;
    recordMembers(player1, S.party);
    S.kind = ARENA_MATCH_PARTY;
    S.table = VERSUS_MIRROR_TABLE;
    S.config = VERSUS_MIRROR_CONFIG;
    pcArenaLog("party vs party online: player 1's record fnv1a %08x, player 2's %08x", (unsigned)recordHash(player1),
               (unsigned)recordHash(player2));
}

void pcArenaSessionVersus(int kind, int table, int config, const int members[3], const XgPartyRecord* party) {
    S.kind = kind;
    S.table = table;
    S.config = config;
    if (party) {
        S.records[0] = *party;
        recordMembers(party, S.party);
    } else {
        memset(&S.records[0], 0, sizeof S.records[0]);
        memcpy(S.party, members, sizeof S.party);
    }
}

void pcArenaSessionMinigame(int game, int terms) {
    memset(&S, 0, sizeof S);
    S.kind = ARENA_MATCH_MINIGAME;
    S.table = game;
    S.config = terms;
    pcArenaLog("minigame online: %s, terms %d", pcMinigameId(game), terms);
}

int pcMinigameMatch(int* terms) {
    if (S.kind == ARENA_MATCH_MINIGAME && matchOnline()) { /* the session's (the same on both machines) */
        if (terms != NULL) *terms = S.config;
        return S.table;
    }
    if (M.phase != MATCH_ON || M.kind != ARENA_MATCH_MINIGAME) return -1;
    if (terms != NULL) *terms = M.config;
    return M.table;
}

/* A Battling match's mode for its first start (pcArenaStartState): taken once,
 * by battlingMainTask at its main menu's entry (include/pc_arena.h). A match
 * left before that menu clears it (matchReturn), so the kept game's next
 * Battling opens its own main menu. */
static int battlingModeAsked, battlingLevelAsked;

/* Back to the kept game (at the next vblank). */
static void matchReturn(const char* why) {
    if (M.phase != MATCH_ON && M.phase != MATCH_ASKED) return;
    pcArenaLog("match over (%s): back to the kept game", why);
    M.phase = MATCH_RETURNING;
    M.armed = 0;
    battlingModeAsked = 0;
    holdMenuIntro = 0;
    if (matchWaitEnd) matchWaitEnd();
    pcArenaKeyboard(0);
    stateRequestReturn();
}

void pcArenaMatchQuit(void) {
    matchReturn("left from the menu");
}

int pcArenaMatchOn(void) {
    if (matchOnline()) return 2;
    return M.phase == MATCH_ON ? 1 : 0;
}

/* An online Battling rematch's entry bytes. The game sets them before its soft reset (battling/arena.c), and a
 * session's reset puts main's data back as the session found it (reset.c), these bytes too: kept here over that one
 * reset, the same on both machines. */
static u8 sessionEntry[6];
static int sessionEntryKept;

static void sessionEntryBytes(int keep) {
    u8* const bytes[6] = {&battlingEntryParams, &battlingEntryMatchType,  &battlingEntryGear1,
                          &battlingEntryGear2,  &battlingEntryWinsNeeded, &battlingEntryComLevel};
    for (int i = 0; i < 6; i++) {
        if (keep) {
            sessionEntry[i] = *bytes[i];
        } else {
            *bytes[i] = sessionEntry[i];
        }
    }
}

/* The match starts again, by the game's soft reset, out of the picture it is on (reset while it still starts, out of
 * the one it already had). */
static void matchAgain(void) {
    if (!pcArenaBattleIntroHidden()) captureGamePicture();
    if (matchWaitBegin) matchWaitBegin();
}

void pcArenaPlayerReset(void) {
    if (M.phase == MATCH_ON || (matchOnline() && (S.kind || portStartVersus(NULL, NULL)))) matchAgain();
}

void pcArenaMatchRematch(void) {
    if (pcPhotoDrawing()) return;
    pcArenaLog("rematch at vblank %u", hwVSyncCount());
    if (matchOnline()) {
        sessionEntryKept = portGameMode() == 4;
        if (sessionEntryKept) sessionEntryBytes(1);
    } else if (M.phase == MATCH_ON) {
        M.rematch = M.kind == ARENA_MATCH_BATTLING; /* Battling's entry bytes are the game's (battling/arena.c) */
    }
    matchAgain();
}

void pcArenaMatchLeave(void) {
    if (pcPhotoDrawing()) return;
    pcArenaLog("leave at vblank %u", hwVSyncCount());
    if (matchOnline()) {
        if (netplayLeave != NULL) netplayLeave();
        return;
    }
    matchReturn("Leave");
}

/* port/src/system/reset.c: a soft reset while the match runs starts it
 * again; one without a match ends the loaded game. Online the session's own
 * start comes again (its options are still set: netplay.c). */
void pcArenaSoftReset(void) {
    holdMenuIntro = 0;
    if (M.phase == MATCH_ASKED || M.phase == MATCH_ON) {
        M.armed = 1;
        M.seen = 0;
        if (matchWaitBegin) matchWaitBegin(); /* (on already, unless the game was long in stopping for it) */
        /* Battling and the card game play from either disc. A versus battle plays from disc 1 where its
         * image is at hand, and so do the other minigames, whose fields disc 2 keeps only as placeholders
         * (minigame.h pcMinigameDisc1: asked only with disc 1 at hand, pcArenaMinigameReady). */
        int disc1 = M.kind == ARENA_MATCH_MINIGAME ? pcMinigameDisc1(M.table) : M.kind != ARENA_MATCH_BATTLING;
        if (disc1 && cdBootDiscNumber() != 1 && cdSwapForReset()) {
            if (cdBootDiscNumber() == 1) {
                cdBootTablesReload(); /* the field is disc 1's: its tables (the kept game's disc comes back with it) */
            } else {
                cdSwapForReset(); /* not disc 1 either: the one before */
            }
        }
    } else {
        M.armed = 0;
        if (!stateKept()) gameSeen = 0; /* a gauntlet also boots with the original game parked */
    }
    if (matchOnline()) {
        versusEnvRead = 0; /* XG_VERSUS asked again */
        if (sessionEntryKept) sessionEntryBytes(0); /* a Battling rematch: the same two Gears */
        if (netplaySoftReset != NULL) netplaySoftReset();
    } else if (M.phase != MATCH_ASKED && M.phase != MATCH_ON && battlingEntryParams > 2) {
        /* A dropped online rematch before Battling ran: clear its entry bytes so the main menu starts cleanly. */
        battlingEntryParams = 1;
        battlingEntryMatchType = battlingEntryGear1 = battlingEntryGear2 = 0;
        battlingEntryWinsNeeded = battlingEntryComLevel = 0;
    }
    sessionEntryKept = 0;
    if (matchWaitBooted) matchWaitBooted();
}

int pcArenaBootMode(void) {
    if (!M.armed) return -1;
    return M.kind == ARENA_MATCH_BATTLING ? 4 : 1;
}

/* A member as the kept game has them: their record, abilities, name and
 * Gear; HP, EP, the Gear's HP and fuel full. */
static void memberFromSave(int c) {
    GameStateCharacter* m = &gameState.m26C_party[c];
    *m = keptState.m26C_party[c];
    gameState.m16C0_abilities[c] = keptState.m16C0_abilities[c];
    __builtin_memcpy(gameState.m0_names[c], keptState.m0_names[c], sizeof gameState.m0_names[c]);
    m->m4C_HP = m->m4E_MaxHP;
    m->m50_MP = m->m52_MaxMP;
    if (m->mA0_gearNum < 20) {
        GameStateGear* g = &gameState.m978_gears[m->mA0_gearNum];
        *g = keptState.m978_gears[m->mA0_gearNum];
        __builtin_memcpy(gameState.m0_names[11 + m->mA0_gearNum], keptState.m0_names[11 + m->mA0_gearNum],
                         sizeof gameState.m0_names[0]);
        g->m60_hp = g->m64_maxHp;
        g->m38_fuel = g->m3A_maxFuel;
    }
}

/* What the story keeps beside its party, in the game's flags: that Citan or Emeralda has their second form (field
 * opcode EX 0xD0). A record has no flags, but its party shows them. The menus read them: whose numbers count in
 * Emeralda's Gear. */
enum { SECOND_CITAN = 0x2000, SECOND_EMERALDA = 0x1000, STORY_FLAGS = 0x3000 };

static u16 recordFlags(const XgPartyRecord* r) {
    u16 flags = 0;
    for (int k = 0; k < r->m3_count && k < XG_PARTY_MEMBERS; k++) {
        if (r->m4_members[k] == 9) flags |= SECOND_CITAN;
        if (r->m4_members[k] == 10) flags |= SECOND_EMERALDA;
    }
    return flags;
}

static void storyFlags(u16 flags) {
    gameState.m22B6_gameFlags = (u16)((gameState.m22B6_gameFlags & ~STORY_FLAGS) | (flags & STORY_FLAGS));
}

/* Copy Player 1's battle data into the fresh game. Party vs party applies
 * Player 2's record separately in mirror.c. */
void pcArenaPartyFromRecord(const XgPartyRecord* r, int allowGears) {
    storyFlags(recordFlags(r));
    memcpy(gameState.m1D34_currentParty, r->m4_members, XG_PARTY_MEMBERS);
    for (int k = 0; k < r->m3_count && k < XG_PARTY_MEMBERS; k++) {
        int c = r->m4_members[k];
        GameStateCharacter* m = &gameState.m26C_party[c];
        memcpy(m, r->m10_characters[k], sizeof *m);
        m->m4C_HP = m->m4E_MaxHP;
        m->m50_MP = m->m52_MaxMP;
        if (!allowGears) m->mA0_gearNum = 0xFF;
        m->m56_battleCommandLoadout = (u8)c;
        memcpy(&gameState.m16C0_abilities[c], r->m1FC_abilities[k], sizeof gameState.m16C0_abilities[c]);
        memcpy(gameState.m0_names[c], r->m25C_names[k], sizeof gameState.m0_names[c]);
        gameState.m1D30_partyMemberBitField |= 1 << c;
        gameState.m1D32_partyFrameMask |= 1 << c; /* as the field's join op */
    }
    memset(gameState.m2026_inventory0Ids, 0, sizeof gameState.m2026_inventory0Ids);
    memset(gameState.m1F90_inventory0Counts, 0, sizeof gameState.m1F90_inventory0Counts);
    memset(gameState.m1D9C_inventory1Ids, 0, sizeof gameState.m1D9C_inventory1Ids);
    memset(gameState.m1D38_inventory1Counts, 0, sizeof gameState.m1D38_inventory1Counts);
    for (int i = 0; i < XG_PARTY_ITEMS && r->m298_itemIds[i] != 0; i++) {
        gameState.m2026_inventory0Ids[i] = r->m298_itemIds[i];
        gameState.m1F90_inventory0Counts[i] = r->m2C8_itemCounts[i];
    }
    for (int i = 0; i < XG_PARTY_ITEMS && r->m2F8_ammoIds[i] != 0; i++) {
        gameState.m1D9C_inventory1Ids[i] = r->m2F8_ammoIds[i];
        gameState.m1D38_inventory1Counts[i] = r->m328_ammoCounts[i];
    }
    memcpy(gameState.m22B8_ammoCounts, r->m358_ammoTable, sizeof gameState.m22B8_ammoCounts);
    for (int i = 0; i < 3; i++) gameState.m22B1_isOnGear[i] = 0;
    if (allowGears) pcVersusApplySavedGears(r);
}

/* The staging field may fill vacant slots during initialization. Apply the
 * checked record immediately before the battle loads its party. */
int pcArenaApplyMatchParty(void) {
    const XgPartyRecord* record;
    int kind;
    if (S.kind && matchOnline()) {
        if (!S.records[0].m3_count) return 0;
        record = &S.records[0];
        kind = S.kind;
    } else if (M.phase == MATCH_ON && (M.hasRecord || M.kind == ARENA_MATCH_PARTY)) {
        record = &M.records[0];
        kind = M.kind;
    } else {
        return 0;
    }
    int allowGears = kind == ARENA_MATCH_ROSTER
                         ? pcArenaRosterCallGear() || pcArenaRosterStartInGear()
                         : pcArenaMatchGear(PC_GEAR_CALL | PC_GEAR_RIDE);
    pcArenaPartyFromRecord(record, allowGears);
    return 1;
}

/* A match boots straight into its field, with no opening movie before it. The field makes its first picture from the
 * movie's last frame, 320x224 24-bit pixels in VRAM columns 0-479 (convert24BitScreenTo15Bit), and fades it out
 * over the room. The restart clears columns 0-383 (kernelMain); the others still hold the textures of the game the
 * match was asked in, which that picture would show as a strip 64 pixels wide. Black, as from power-on. The kept
 * game has its own VRAM (savestate.c), and the field loads its textures after this. */
static void clearMovieColumns(void) {
    RECT rest = {384, 0, 96, 224};
    ClearImage(&rest, 0, 0, 0);
}

static void versusStart(int kind, const int party[3], int table, int config, int hasRecord, int fromSave) {
    clearMovieColumns();
    gameState.m1930_fieldVarsBackup[0] = 0;
    gameState.m231A_fieldID = VERSUS_FIELD;
    if (!hasRecord) {
        for (int i = 0; i < 3; i++) {
            gameState.m1D34_currentParty[i] = (u8)party[i];
            if (party[i] == 255) continue;
            gameState.m1D30_partyMemberBitField |= 1 << party[i];
            if (fromSave) memberFromSave(party[i]);
        }
    }
    versusTable = table;
    versusConfig = config;
    versusPending = 1;
    versusMirror = kind == ARENA_MATCH_MIRROR ? VERSUS_KIND_MIRROR : kind == ARENA_MATCH_PARTY ? VERSUS_KIND_PARTY : 0;
    versusEnvRead = 1;
    pcArenaLog("match start: %s table %d config %d in field %d, party %d,%d,%d",
               kind == ARENA_MATCH_PARTY ? "party vs party" : versusMirror ? "mirror match" : "versus battle", table,
               config, VERSUS_FIELD, party[0], party[1], party[2]);
}

int pcArenaBattlingModeAsked(int* comLevel) {
    int mode = battlingModeAsked;
    *comLevel = battlingLevelAsked;
    battlingModeAsked = 0;
    return mode;
}

/* options.c portStartState: the match's start, applied to the fresh game. */
int pcArenaStartState(void) {
    if (S.kind == ARENA_MATCH_MINIGAME && matchOnline()) {
        clearMovieColumns();
        pcMinigameStartState(S.table, S.config, NULL); /* no kept game: the same start on both machines */
        return 1;
    }
    if (S.kind && matchOnline()) {
        versusStart(S.kind, S.party, S.table, S.config, S.records[0].m3_count != 0, 0);
        return 1;
    }
    if (!M.armed) return 0;
    if (M.kind == ARENA_MATCH_BATTLING) {
        gameState.m1930_fieldVarsBackup[0] = keptState.m1930_fieldVarsBackup[0];
        __builtin_memcpy((u8*)&gameState + BATTLING_RECORDS, (const u8*)&keptState + BATTLING_RECORDS,
                         BATTLING_RECORDS_SIZE);
        if (!M.rematch) {
            battlingEntryParams = 1; /* Battling's main menu, as the field's op 0xBF asks */
            battlingEntryMatchType = battlingEntryGear1 = battlingEntryGear2 = 0;
            battlingEntryWinsNeeded = battlingEntryComLevel = 0;
            battlingModeAsked = M.table; /* and from it the mode's Gear select (battling/arena.c) */
            battlingLevelAsked = M.config;
        }
        pcArenaLog("match start: Battling%s (entry %d: match type %d, Gears %d and %d, wins %d; mode %d, COM level %d)",
                   M.rematch ? ", a rematch" : "", battlingEntryParams, battlingEntryMatchType, battlingEntryGear1,
                   battlingEntryGear2, battlingEntryWinsNeeded, M.rematch ? 0 : M.table,
                   M.rematch ? battlingEntryComLevel : M.config);
        M.rematch = 0;
    } else if (M.kind == ARENA_MATCH_MINIGAME) {
        clearMovieColumns();
        pcMinigameStartState(M.table, M.config, M.fromSave ? &keptState : NULL);
        /* player 2's keyboard, if chosen (off again as the match returns) */
        pcArenaKeyboard(pcMinigameSeat(M.table, M.config, 1) == MINIGAME_SEAT_PLAYER);
        if (pcMinigameSeat(M.table, M.config, 1) == MINIGAME_SEAT_PLAYER) {
            pcArenaLog("match: player 2 plays on %s", keyboardOn ? "the keyboard" : "the second controller");
        }
    } else {
        versusStart(M.kind, M.party, M.table, M.config, M.hasRecord || M.kind == ARENA_MATCH_PARTY, M.fromSave);
    }
    M.armed = 2;
    M.phase = MATCH_ON;
    return 1;
}

/* A number of a heroes' word at *text: one to three digits and nothing else; *text past it. -1: none. */
static int heroNumber(const char** text) {
    size_t digits = strspn(*text, "0123456789");
    if (digits == 0 || digits > 3) return -1;
    int v = atoi(*text);
    *text += digits;
    return v;
}

/* hero.<level>.<id>[.<id>[.<id>]], the whole word. 0: none (who may fight together is xgHeroParty's to say). */
static int heroWord(const char* word, XgHeroAsk* ask) {
    for (int k = 0; k < XG_PARTY_MEMBERS; k++) ask->members[k] = XG_PARTY_NONE;
    if (strncmp(word, "hero.", 5) != 0) return 0;
    word += 5;
    ask->level = heroNumber(&word);
    if (ask->level < 1 || ask->level > 99) return 0;
    for (int k = 0; k < XG_PARTY_MEMBERS && *word == '.'; k++) {
        word++;
        ask->members[k] = heroNumber(&word);
        if (ask->members[k] < 0 || ask->members[k] > 10) return 0;
    }
    return ask->members[0] != XG_PARTY_NONE && *word == '\0';
}

/* Ready-made heroes in the log, "Fei, Citan (0,2)": the port's own names of the ids 0-10 (a record's are the game's
 * character codes). Empty places are left out. */
static void logHeroes(const XgPartyRecord* r, int level) {
    static const char* const heroNames[] = {"Fei",      "Elly",    "Citan", "Bart",          "Billy",           "Rico",
                                            "Emeralda", "Chu-Chu", "Maria", "Citan (sword)", "Emeralda (adult)"};
    char names[64] = "", ids[16] = "";
    for (int k = 0; k < r->m3_count; k++) {
        int id = r->m4_members[k];
        size_t n = strlen(names), i = strlen(ids);
        snprintf(names + n, sizeof names - n, "%s%s", k > 0 ? ", " : "", heroNames[id]);
        snprintf(ids + i, sizeof ids - i, "%s%d", k > 0 ? "," : "", id);
    }
    pcArenaLog("party vs party: ready-made heroes at level %d: %s (%s)", level, names, ids);
}

/* Ready-made heroes in a save's place: made with the disc's tables (pcArenaPackSave's disc), no card asked. */
static int packHeroes(const char* word, const uint8_t* codes, const char* disc, XgPartyRecord* out) {
    XgHeroAsk ask;
    XgPartyWhy why;
    if (!heroWord(word, &ask)) {
        fprintf(stderr, "arena: ready-made heroes are hero.<level 1-99>.<id 0-10>[.<id>[.<id>]], not '%s'\n", word);
        return 0;
    }
    if (codes == NULL) {
        fprintf(stderr, "arena: %s: no character-code table (the disc)\n", word);
        return 0;
    }
    if (xgHeroMake(out, disc != NULL ? xgHeroImageTables(disc) : xgHeroGameTables(), &ask, codes, &why) != XG_PARTY_OK) {
        fprintf(stderr, "arena: %s: %s\n", word, why.text);
        return 0;
    }
    logHeroes(out, ask.level);
    return 1;
}

/* A party vs party <save> (the header: XG_ARENA_MATCH's, and netplay's
 * --save): its record packed from the cards as the save browser packs it
 * (port/src/ui/arena_saves.cpp), or ready-made heroes', its names decoded
 * with `codes`. */
int pcArenaPackSave(const char* spec, const uint8_t* codes, const char* disc, XgPartyRecord* out) {
    if (strncmp(spec, "hero", 4) == 0) return packHeroes(spec, codes, disc, out);
    int v[5] = {0, 0, 255, 255, 255};
    int n = sscanf(spec, "%d.%d.%d.%d.%d", &v[0], &v[1], &v[2], &v[3], &v[4]);
    static CardGameSave envSaves[2 * 15]; /* both cards' blocks */
    XgPartyWhy why;
    int members[3] = {255, 255, 255};
    if (n < 2) {
        fprintf(stderr, "arena: a save is <card>.<number>[.<id>...], not '%s'\n", spec);
        return 0;
    }
    CardGameSave* list = envSaves;
    int count = cardGameSaves(list, (int)(sizeof envSaves / sizeof envSaves[0]), cardGameRegion());
    for (int i = 0; i < count; i++) {
        if (list[i].card != v[0] - 1 || list[i].number != v[1]) continue;
        const uint8_t* block = cardGameSaveBlock(&list[i]);
        if (n > 2) {
            for (int k = 0; k < 3; k++) members[k] = v[2 + k];
        } else {
            for (int k = 0, m = 0; k < 3; k++) { /* the save's own party, as far as its members have joined */
                int id = list[i].party[k];
                if (id < CARD_SAVE_MEMBERS && (list[i].joined & 1 << id) && (m == 0 || members[0] != id) &&
                    (m < 2 || members[1] != id)) {
                    members[m++] = id;
                }
            }
        }
        if (block == NULL || codes == NULL || xgPartyPack(out, block, members, codes, &why) != XG_PARTY_OK) {
            fprintf(stderr, "arena: card %d No.%02d: %s\n", v[0], v[1],
                    block == NULL ? "the save changed" : codes == NULL ? "no character-code table (the disc)" : why.text);
            return 0;
        }
        pcArenaLog("party vs party: card %d No.%02d (%s), members %d,%d,%d", v[0], v[1], list[i].location, members[0],
                   members[1], members[2]);
        return 1;
    }
    fprintf(stderr, "arena: no save No.%02d of this game on card %d\n", v[1], v[0]);
    return 0;
}

static int envParty(const char* spec, XgPartyRecord* out) {
    uint8_t codes[XG_PARTY_CODE_TABLE];
    return pcArenaPackSave(spec, xgPartyGameCodes(codes) ? codes : NULL, NULL, out);
}

/* An enemy's stat percentages after its BANK.TYPE, *HP.ATTACK.ETHER.DEFENCE.ETHERDEFENCE.AGILITY (the Review
 * enemy stats page's six rows, 25 to 400 each; pcArenaRosterStart refuses others); without them 100 each. */
static int envStats(const char** text, unsigned short stats[ARENA_ROSTER_STATS]) {
    int v[ARENA_ROSTER_STATS], end = 0;
    for (int i = 0; i < ARENA_ROSTER_STATS; i++) stats[i] = 100;
    if (**text != '*') return 1;
    if (sscanf(*text + 1, "%d.%d.%d.%d.%d.%d%n", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &end) != 6) return 0;
    for (int i = 0; i < ARENA_ROSTER_STATS; i++) {
        if (v[i] < 0 || v[i] > 0xFFFF) return 0;
        stats[i] = (unsigned short)v[i];
    }
    *text += 1 + end;
    return 1;
}

/* One enemy of a roster field at *text, BANK.TYPE[*stats], into the team; *text past it. */
static int envEnemy(const char** text, ArenaEnemyTeam* team) {
    int bank, type, end = 0;
    if (sscanf(*text, "%d.%d%n", &bank, &type, &end) != 2 || bank < 0 || bank > 255 || type < 0 || type >= 8 ||
        team->count == ARENA_ROSTER_SLOTS) return 0;
    int slot = team->count++;
    team->enemy[slot] = (ArenaEnemy){bank, type};
    *text += end;
    return envStats(text, team->multiplier[slot]);
}

/* A team's items for a side without a saved party, /<card>.<number>: that save's battle items, as the
 * menu's "Use this save's items" takes them; *end past the number. */
static int envItems(const char* text, unsigned char items[ARENA_ROSTER_ITEMS], int* end) {
    static CardGameSave saves[2 * 15];
    int card, number;
    if (sscanf(text, "%d.%d%n", &card, &number, end) != 2) return 0;
    int count = cardGameSaves(saves, (int)(sizeof saves / sizeof saves[0]), cardGameRegion());
    for (int i = 0; i < count; i++) {
        if (saves[i].card != card - 1 || saves[i].number != number) continue;
        const uint8_t* block = cardGameSaveBlock(&saves[i]);
        return block != NULL && xgPartyReadItems(block, items);
    }
    return 0;
}

/* roster,mixed,<save>[+BANK.TYPE...],<save>[+BANK.TYPE...]: mixed teams as the menu's Mixed teams
 * page builds them, each side a save's party (as party vs party takes one) and its enemies. */
static int envMixed(const char* text, int stage) {
    ArenaLoadoutReview review = {0};
    const char* why = "Expected roster,mixed,<save>[+bank.type...],<save>[+bank.type...].";
    review.current.loadout.mixed = 1;
    review.current.loadout.stage = stage;
    for (int side = 0; side < 2; side++) {
        char save[32];
        size_t n = strcspn(text, "+,");
        if (n == 0 || n >= sizeof save) goto refused;
        memcpy(save, text, n);
        save[n] = '\0';
        if (strcmp(save, "none") == 0) {
            /* this side brings enemies only: no saved party (arena_roster.c pcArenaRosterCheckMixed) */
        } else if (!envParty(save, side == 0 ? &review.current.record : &review.current.secondRecord)) {
            return 0;
        }
        text += n;
        while (*text == '+') {
            text++;
            if (!envEnemy(&text, &review.current.loadout.side[side])) goto refused;
        }
        if (*text == '/') { /* the team's items, a save's: /<card>.<number> */
            int end = 0;
            if (!envItems(text + 1, review.current.loadout.side[side].items, &end)) goto refused;
            text += 1 + end;
        }
        if (*text != (side == 0 ? ',' : 0)) goto refused;
        if (side == 0) text++;
    }
    for (int i = 0; i < 3; i++) review.current.party[i] = review.current.record.m4_members[i];
    if (review.current.record.m3_count == 0) { /* player 1's side enemies only: the hidden story party */
        review.current.party[0] = 0;
        review.current.party[1] = 2;
        review.current.party[2] = 255;
    }
    pcArenaLoadoutApprove(&review, 0, 1);
    pcArenaLoadoutApprove(&review, 1, 1);
    if (pcArenaRosterStart(&review, &why)) return 1;
refused:
    fprintf(stderr, "arena: XG_ARENA_MATCH roster: %s\n", why);
    return 0;
}

/* arena replay form: roster,BANK.TYPE[+BANK.TYPE...],BANK.TYPE[+...].
 * "party" or "party=0.9.3" in the first field selects Player 1's party;
 * roster,mixed,... is envMixed's. */
static int envRoster(const char* text, int stage) {
    if (strncmp(text, "mixed,", 6) == 0) return envMixed(text + 6, stage);
    ArenaLoadoutReview review = {0};
    int* party = review.current.party;
    const char* why = "Expected two enemy teams in bank.type notation.";
    party[0] = 0;
    party[1] = 2;
    party[2] = 255;
    review.current.loadout.stage = stage;
    for (int side = 0; side < 2; side++) {
        ArenaEnemyTeam* team = &review.current.loadout.side[side];
        if (side == 0 && strncmp(text, "party", 5) == 0) {
            text += 5;
            if (*text == '=') {
                int bytes = 0;
                if (sscanf(text + 1, "%d.%d.%d%n", &party[0], &party[1], &party[2], &bytes) != 3) goto refused;
                text += 1 + bytes;
            }
            if (*text++ != ',') goto refused;
            continue;
        }
        for (;;) {
            int bank, type, end = 0;
            if (sscanf(text, "%d.%d%n", &bank, &type, &end) != 2 || bank < 0 || bank > 255 ||
                type < 0 || type >= 8 || team->count == ARENA_ROSTER_SLOTS) goto refused;
            int slot = team->count++;
            team->enemy[slot] = (ArenaEnemy){bank, type};
            text += end;
            if (!envStats(&text, team->multiplier[slot])) goto refused;
            if (*text == '@') {
                if (sscanf(text + 1, "%d.%d%n", &bank, &type, &end) != 2 || bank < 0 ||
                    bank > 255 || type < 0 || type >= 8) goto refused;
                team->gear[slot] = (ArenaEnemy){bank, type};
                team->gearSlots |= 1 << slot;
                review.current.loadout.callGear = 1;
                text += end + 1;
            }
            if (*text != '+') break;
            text++;
        }
        if (*text != (side == 0 ? ',' : 0)) goto refused;
        if (side == 0) text++;
    }
    pcArenaLoadoutApprove(&review, 0, 1);
    pcArenaLoadoutApprove(&review, 1, 1);
    if (pcArenaRosterStart(&review, &why)) return 1;
refused:
    fprintf(stderr, "arena: XG_ARENA_MATCH roster: %s\n", why);
    return 0;
}

/* XG_ARENA_MATCH=<vblank>:online,... (the header): a session as the menu's Host or Join button asks for
 * one. Weak: a link without the menu's sessions has none. */
int netplayLaunch(const NetplayStart* start) __attribute__((weak));

/* A harness's seats for a minigame: "1" (player 1 and the minigame's own second side), "2" (two players), or a
 * letter a side: p a player, c the COM, n nobody (the second side's). 0: none such. */
static int envSeats(int game, const char* word, int seat[2]) {
    static const char letters[] = "pcn";
    const char* first = word[0] != '\0' ? strchr(letters, word[0]) : NULL;
    const char* second = first != NULL && word[1] != '\0' ? strchr(letters, word[1]) : NULL;
    if (strcmp(word, "1") == 0 || strcmp(word, "2") == 0) {
        seat[0] = MINIGAME_SEAT_PLAYER;
        seat[1] = word[0] == '2' ? MINIGAME_SEAT_PLAYER
                                 : pcMinigameAlone(game) ? MINIGAME_SEAT_NOBODY : MINIGAME_SEAT_COM;
        return 1;
    }
    if (first == NULL || second == NULL || word[2] != '\0') return 0;
    seat[0] = (int)(first - letters);
    seat[1] = (int)(second - letters);
    return 1;
}

static void envOnline(const char* what) {
    NetplayStart start;
    char id[32] = "";
    char seats[8] = "pp";
    int opponent = 0;
    int character = -1, second = -1;
    int seat[2];
    const char* code = envText("XG_NETPLAY_CODE");
    memset(&start, 0, sizeof start);
    start.delay = 3;
    start.minigame = 1;
    if (sscanf(what, "host,%d,minigame,%31[^,],%d,%d,%7[^,],%d", &start.port, id, &opponent, &character, seats,
               &second) >= 2) {
        start.host = 1;
        start.minigameGame = pcMinigameFind(id);
        start.minigameTerms = envSeats(start.minigameGame, seats, seat)
                                  ? pcMinigameTermsSeats(start.minigameGame, opponent, seat[0], seat[1])
                                  : -1;
        if (start.minigameTerms >= 0 && seat[1] == MINIGAME_SEAT_NOBODY) start.minigameTerms = -1; /* (no session of one side) */
    } else if (sscanf(what, "join,%255[^,],minigame,%d", start.address, &character) < 1 ||
               strstr(what, ",minigame") == NULL) {
        code = NULL;
    }
    if (code == NULL || netplayLaunch == NULL || (start.host && start.minigameTerms < 0) || character < -1 ||
        character >= MINIGAME_LOOKS(MINIGAME_CARDS) || second < -1 || second >= MINIGAME_LOOKS(MINIGAME_CARDS)) {
        fprintf(stderr, "arena: XG_ARENA_MATCH: online,host,<port>,minigame,<minigame>[,<opponent>[,<character "
                        "0..%d, at the card table to %d>[,<seats: pp, pc, cp or cc>[,<the COM's character>]]]] or "
                        "online,join,<host:port>,minigame[,<character>], with XG_NETPLAY_CODE\n",
                MINIGAME_CHARACTERS - 1, MINIGAME_LOOKS(MINIGAME_CARDS) - 1);
        return;
    }
    start.minigameAs = character + 1;
    start.minigameAs2 = second + 1;
    snprintf(start.code, sizeof start.code, "%s", code);
    pcArenaLog("online session asked at vblank %u: %s", hwVSyncCount(), what);
    if (!netplayLaunch(&start)) pcArenaLog("online session not started");
}

/* A versus, practice or mirror request's party: "current" (the game's party now), "new" (a new game's Fei and Citan)
 * or one to three character ids, a[.b[.c]] (matchStart checks who they are). 0: none of these. */
static int envPartyWord(const char* word, int party[3]) {
    party[0] = 0;
    party[1] = 2;
    party[2] = 255;
    if (strcmp(word, "new") == 0) return 1;
    if (strcmp(word, "current") == 0) {
        if (gameState.m1D34_currentParty[0] > 10) return 1;
        for (int i = 0; i < 3; i++) party[i] = gameState.m1D34_currentParty[i] > 10 ? 255 : gameState.m1D34_currentParty[i];
        return 1;
    }
    party[1] = 255;
    for (int i = 0; i < 3; i++) {
        size_t digits = strspn(word, "0123456789");
        if (digits == 0 || digits > 3) return 0; /* (the longest is 255, nobody) */
        party[i] = atoi(word);
        word += digits;
        if (*word == '\0') return 1;
        if (*word++ != '.') return 0;
    }
    return 0; /* a fourth id */
}

/* XG_ARENA_MATCH (the header): a request as the menu makes it. */
static void envMatch(void) {
    static int parsed;
    static unsigned at;
    /* The whole request after its vblank. The longest form is a roster of two teams of eight enemies, each with
     * its six percentages and a Gear, and a stage: 591 characters (a session to join, its address up to 255,
     * takes 279). */
    static char what[1024];
    if (!parsed) {
        const char* s = envText("XG_ARENA_MATCH");
        int end = 0;
        parsed = 1;
        if (s == NULL || sscanf(s, "%u:%1023s%n", &at, what, &end) != 2) {
            what[0] = '\0';
        } else if (s[end] != '\0' && !isspace((unsigned char)s[end])) { /* more than what holds: never a part of it */
            fprintf(stderr, "arena: XG_ARENA_MATCH: the request is longer than %d characters\n", (int)sizeof what - 1);
            what[0] = '\0';
        } else if (s[end] != '\0' && strncmp(what, "fight,", 6) == 0) {
            fprintf(stderr, "arena: XG_ARENA_MATCH: unexpected text after the fight request\n");
            what[0] = '\0';
        }
    }
    if (what[0] == '\0' || hwVSyncCount() < at || !pcArenaMatchAvailable(NULL)) return;
    /* ,arena=<n>: a mirror match's or party vs party's stage n (one of the
     * list's), else the setting's */
    int stage = pcArenaStageSetting();
    int practice = strncmp(what, "practice,", 9) == 0;
    int isFight = strncmp(what, "fight,", 6) == 0;
    char* field = practice || isFight ? NULL : strstr(what, ",arena=");
    if (field != NULL) {
        int n = atoi(field + 7);
        char* rest = strchr(field + 1, ',');
        if (rest == NULL) rest = field + strlen(field);
        memmove(field, rest, strlen(rest) + 1);
        stage = n + 1;
        if (n < 0 || stageEntry(stage) < 0) {
            fprintf(stderr, "arena: XG_ARENA_MATCH: arena=%d is not one of the stages listed (system/arena.c)\n", n);
            what[0] = '\0';
            return;
        }
    }
    if (strncmp(what, "roster,", 7) == 0) {
        envRoster(what + 7, stage - 1);
    } else if (strncmp(what, "online,", 7) == 0) {
        envOnline(what + 7);
    } else if (strncmp(what, "minigame,", 9) == 0) {
        char id[32] = "";
        char seats[8] = "";
        int opponent = -1, who[2] = {-1, -1};
        int seat[2];
        sscanf(what + 9, "%31[^,],%d,%7[^,],%d,%d", id, &opponent, seats, &who[0], &who[1]);
        int game = pcMinigameFind(id);
        if (opponent < 0) opponent = pcMinigameOpponentSetting(game);
        /* the seats' settings without the word */
        int seated = seats[0] != '\0' ? envSeats(game, seats, seat) : 1;
        if (seats[0] == '\0') {
            seat[0] = pcMinigameSeatSetting(game, 0);
            seat[1] = pcMinigameSeatSetting(game, 1);
        }
        int terms = game < 0 || !seated ? -1
                                        : pcMinigameTermsAs(game, pcMinigameTermsSeats(game, opponent, seat[0], seat[1]),
                                                            who[0], who[1]);
        if (terms < 0) {
            fprintf(stderr, "arena: XG_ARENA_MATCH: minigame,<cards|rps|metronome|pop|balloons>[,<opponent: cards "
                            "0..%d, pop's and balloons' level 0..%d, else 0>[,<seats: 1, 2, or a letter a side, p a "
                            "player, c the COM, n nobody>[,<character 0..%d, at the card table to %d>[,<the second "
                            "side's>]]]]\n",
                    MINIGAME_CARD_OPPONENTS - 1, MINIGAME_LEVELS - 1, MINIGAME_CHARACTERS - 1,
                    MINIGAME_LOOKS(MINIGAME_CARDS) - 1);
        } else if (!pcArenaMatchStart(ARENA_MATCH_MINIGAME, game, terms, NULL, 1)) {
            fprintf(stderr, "arena: XG_ARENA_MATCH: the minigame match cannot start now\n");
        }
    } else if (strncmp(what, "battling", 8) == 0) {
        int mode = 0, level = 1;
        if (what[8] == ',') sscanf(what + 9, "%d,%d", &mode, &level);
        if (!pcArenaMatchStart(ARENA_MATCH_BATTLING, mode, level, NULL, 0)) {
            fprintf(stderr, "arena: XG_ARENA_MATCH: battling,<mode 0..3>,<COM level 0..2>\n");
        }
    } else if (isFight) {
        PcArenaFight fight = {.music = -1};
        const char* hex = what + 6;
        size_t digits = strspn(hex, "0123456789abcdefABCDEF");
        const char* tail = hex + digits;
        if (digits != 2 * sizeof fight.config || (*tail && strcmp(tail, ",gears") != 0)) {
            fprintf(stderr, "arena: XG_ARENA_MATCH: expected <vblank>:fight,<64 hex digits>[,gears]\n");
        } else {
            XgPartyRecord party;
            XgPartyWhy why;
            for (size_t i = 0; i < sizeof fight.config; i++) {
                char byte[] = {hex[2 * i], hex[2 * i + 1], '\0'};
                fight.config[i] = (unsigned char)strtoul(byte, NULL, 16);
            }
            fight.gears = *tail != '\0';
            if (!pcArenaGameParty(&party, &why)) {
                fprintf(stderr, "arena: XG_ARENA_MATCH: %s\n", why.text);
            } else if (!pcArenaMatchStartFight(&fight, &party)) {
                fprintf(stderr, "arena: XG_ARENA_MATCH: the fight needs an enemy and no story event\n");
            }
        }
    } else if (strncmp(what, "party,", 6) == 0) {
        static XgPartyRecord envSides[2];
        XgPartyRecord* sides = envSides;
        char* second = strchr(what + 6, ',');
        if (second == NULL) {
            fprintf(stderr, "arena: XG_ARENA_MATCH: expected <vblank>:party,<save>,<save>\n");
        } else {
            *second++ = '\0';
            if (envParty(what + 6, &sides[0]) && envParty(second, &sides[1])) {
                matchStartParty(&sides[0], &sides[1], stage, NULL);
            }
        }
    } else {
        int t = 0, c = 0, party[3], end = 0;
        int kind = ARENA_MATCH_VERSUS;
        if (strncmp(what, "mirror", 6) == 0) {
            kind = ARENA_MATCH_MIRROR; /* mirror[,party] */
            t = VERSUS_MIRROR_TABLE;
            c = VERSUS_MIRROR_CONFIG;
            end = 6;
        }
        if (practice) {
            sscanf(what, "practice,%9d,%9d%n", &t, &c, &end);
            if (what[end] && what[end] != ',') end = 0;
        } else if (kind == ARENA_MATCH_VERSUS) {
            sscanf(what, "versus,%d,%d%n", &t, &c, &end);
        }
        if (!end) {
            fprintf(stderr, "arena: XG_ARENA_MATCH: expected <vblank>:battling, <vblank>:versus,T,C[,party], "
                            "<vblank>:practice,T,C[,party], <vblank>:fight,<64 hex digits>[,gears], "
                            "<vblank>:mirror[,party][,arena=N] or <vblank>:party,<save>,<save>[,arena=N]\n");
        } else {
            const char* how = what[end] == ',' ? what + end + 1 : "current"; /* all that follows the comma */
            int fromSave = strcmp(how, "new") != 0;
            if (!envPartyWord(how, party)) {
                fprintf(stderr, "arena: XG_ARENA_MATCH: the party '%.40s' is not current, new or one to three character "
                                "ids, a[.b[.c]]\n", how);
            } else if (!matchStart(kind, t, c, party, fromSave, stage, NULL, practice, NULL)) {
                fprintf(stderr, "arena: XG_ARENA_MATCH: no such match: versus or practice,<table 0..252>,<config 0..15> or mirror, "
                                "with characters 0..10, none of them twice\n");
            }
        }
    }
    what[0] = '\0'; /* once */
}

/* Every vblank (netplay.c netplayPace, the pads' vblank). */
void pcArenaVBlank(void) {
    int mode = pcWideGetMode();
    int booted = portGameMode();
    if (matchWaitVBlank) matchWaitVBlank();
    switch (M.phase) {
    case MATCH_IDLE:
        if (!stateKept() && ((booted == 1 && gameState.m231A_fieldID != TITLE_FIELD) || booted == 2 || booted == 3)) {
            gameSeen = 1; /* a field past the title, a battle or the world map (not during a match: its own) */
            if (booted == 1 && mode == 1 && xgVisitField && !matchOnline()) xgVisitField();
        }
        envMatch();
        break;
    case MATCH_ASKED:
        if (!stateBusy() && !stateKept()) {
            pcArenaLog("match not started: the game could not be kept");
            M.phase = MATCH_IDLE;
            M.armed = 0;
            if (matchWaitEnd) matchWaitEnd();
        }
        break;
    case MATCH_ON:
        if (M.kind == ARENA_MATCH_BATTLING) {
            if (mode == 4) {
                M.seen = 1;
            } else if (M.seen) {
                matchReturn("Battling left");
            }
        } else if (M.kind == ARENA_MATCH_MINIGAME) {
            M.seen = 1; /* ended by its own prompt (minigame_field.c) or the menu's Leave */
        } else if (pcVersusSession() == PC_VERSUS_IN) {
            M.seen = 1;
        } else if (M.seen && pcVersusSession() == PC_VERSUS_IDLE) {
            matchReturn("the versus battle ended");
        }
        break;
    case MATCH_RETURNING:
        if (!stateKept()) {
            M.phase = MATCH_IDLE;
            if (M.kind == ARENA_MATCH_ROSTER) pcArenaRosterClear();
            pcArenaLog("match over: the kept game is back at vblank %u", hwVSyncCount());
        }
        break;
    }
}

/* ---- save states (savestate.h) ---- */

/* A session asked for (the sessions themselves are game memory). After a
 * load the keyboard goes to the port the restored session wants. */
void arenaStateIo(XgState* s) {
    XG_STATE_VAR(s, pending);
    XG_STATE_VAR(s, versusPending);
    XG_STATE_VAR(s, versusTable);
    XG_STATE_VAR(s, versusConfig);
    XG_STATE_VAR(s, versusMirror);
    XG_STATE_RANGE(s, versusTable, 0, 252);
    XG_STATE_RANGE(s, versusConfig, 0, 15);
    if (xgStateLoading(s)) {
        pcArenaKeyboard(pcArenaSession() == PC_ARENA_IN || pcVersusSession() == PC_VERSUS_IN);
    }
}
