#ifndef PC_ARENA_H
#define PC_ARENA_H

/*
 * The Battle arena (F1 > Extras > Battle arena; xg-htn.35.16): Battling's
 * own PLAYER1 VS PLAYER2, from wherever the player walks, and back.
 *
 *   port/src/system/arena.c (.h)     the request, the menu's side, player 2's
 *                                    keyboard (platform layer)
 *   port/src/game/main/arena.c       the session and what it puts back (main)
 *   port/src/game/field/arena_field.c the field's side: the start as the
 *                                    arena's reception does it, the return
 *   port/src/game/battling/thread.c  Battling's task: pcArenaBattlingStart
 *   port/src/game/battle/versus.c    versus battles: player 2's choices
 *   port/src/game/battle/practice.c  enemy turn dispatch and practice responses
 *   port/src/game/battle/mirror.c    mirror matches: player 2's copy of the party,
 *                                    or party vs party: player 2's own party
 *   port/src/game/battling/arena.c   Battling's side of a match: its music,
 *                                    its end's Rematch / Leave
 *   port/src/ui/arena.cpp            the menu block
 */

#ifdef __cplusplus
extern "C" {
#endif

/* Custom arena formation and its per-actor retail resources. */
int pcArenaRosterActive(void);
int pcArenaRosterConfig(unsigned char* config);
int pcArenaRosterStage(void);
void pcArenaRosterClear(void);
int pcArenaRosterSide(int entity);
int pcArenaRosterEnemyTeams(void);
int pcArenaRosterMixed(void);
int pcVersusRosterOpponentHud(void);
int pcArenaRosterFirstEnemy(void);
void pcVersusRosterSpaceTeams(void);
void pcVersusGearPools(void); /* startBattleLoader: movement tracks for every Gear of a match */
void pcVersusPartySelection(int player); /* 0 outside the party's command loop */
int pcVersusPrivateSelection(void);
int pcArenaRosterMultiplier(int slot, int stat);
const unsigned char* pcArenaRosterBank(int slot, int* bank, int* type);
#define PC_ARENA_BATTLE_PORTRAIT_SIZE 24
#define PC_ARENA_BATTLE_PORTRAIT_RIM 1
const unsigned char* pcArenaRosterPortrait(int slot, const unsigned short** palette);
const unsigned char* pcArenaRosterVisuals(int* bytes);
int pcArenaRosterSpriteLocation(int type, int* x, int* y);
void* pcVersusRosterVisuals(void* stock);
unsigned char* pcVersusEnemyText(int entity, int name);
unsigned char* pcVersusMoveText(int entity, int idx);
void pcVersusRosterHideParty(void);
int pcVersusRosterResult(unsigned mask);
void pcVersusRevivePlace(int slot); /* item or ability, before it clears the knockout */
int pcVersusInitCommandTargets(unsigned char actor, unsigned short flags, int attackRange);
unsigned short pcVersusGroupTargets(unsigned char selected, unsigned short eligible, int rowOnly);
int pcVersusRosterTargetOp(const unsigned char* op, int actor);
int pcArenaRosterGear(int slot, const unsigned char** controls, const unsigned char** model, int* x, int* position);
void pcArenaRosterGearActivated(int slot);
void pcArenaRosterGearDeactivated(int slot);
int pcArenaRosterStartInGear(void);
int pcArenaRosterCanExitGear(int slot);
/* The native party's reversible Gear commands in Versus. */
int pcVersusPartyExitEnabled(void);
int pcVersusPartyCanExitGear(int slot);
void pcVersusPartyGearMenu(int slot);
int pcVersusPartyGearTextureSlot(int slot);
void pcVersusDeployMirrorGears(void);
int pcVersusCallPartyGear(int slot);
int pcVersusDeployEnemyGear(int slot);
int pcVersusEnemyTurnResolved(void);

/* The session (pcArenaSession; port/src/system/arena.h's phases, which add
 * PENDING for a request not taken yet). */
enum {
    PC_ARENA_IDLE = 0,
    PC_ARENA_STARTING = 2, /* taken: the arena's music loads in the field */
    PC_ARENA_LEAVING = 3,  /* op 0xBF written: the field leaves for Battling */
    PC_ARENA_IN = 4,       /* in Battling (or back in the field, before the music) */
};

/* Platform, for the game. */
void pcArenaLog(const char* fmt, ...); /* XG_ARENA_LOG=1 */
int pcArenaHoldBattleIntro(void); /* kernelMain: 1 for an arena match's boot (no boot logo) */
void pcArenaGlassShatterStarted(void);
int pcArenaUploadMenuShatter(void); /* texture at 0x2c0,0x100 and its wide margin, or -1 */
/* Battle (src/battle/b_800B6F0C.c), for battlingMain: a Battling match from the
 * menu starts with the menu's picture shattered, as a battle starts. */
void pcBattleShatterMenu(void);
int pcArenaPending(void);       /* asked (or XG_ARENA), not taken yet */
void pcArenaTaken(void);        /* the field takes it now */
void pcArenaKeyboard(int arena); /* 1 in Battling: player 2's keyboard, if chosen */

/* Main (port/src/game/main/arena.c). */
int pcArenaSession(void); /* PC_ARENA_IDLE or PC_ARENA_STARTING.. */
void pcArenaBegin(int music, int field);
int pcArenaStartField(void);   /* the field it started in */
void pcArenaLeaving(void);
void pcArenaBattlingStart(void); /* battlingMainTask */
int pcArenaEnd(void);          /* back in the field: the music to play again */
int pcArenaAbort(void);        /* the player left the field first: its music */

/* Versus battles: player 2 commands an enemy formation (a battle table of
 * the battle debug selector, directory 0x20/3 file table + 7, and a config
 * in it) in a normal battle, the party the player's.
 *   platform (port/src/system/arena.c): the request (the menu, XG_VERSUS) */
enum {
    PC_VERSUS_IDLE = 0,
    PC_VERSUS_LEAVING = 3, /* the field starts the battle */
    PC_VERSUS_IN = 4,      /* in the battle */
};
int pcVersusPending(int* table, int* config);
int pcVersusGears(void); /* the party starts in its Gears */
void pcVersusTaken(void);
/*   main (port/src/game/main/arena.c): the session and the checkpoint */
int pcVersusSession(void);
int pcVersusTable(void);
int pcVersusConfig(void);
void pcVersusBegin(int table, int config);
int pcVersusCheckpoint(void); /* battleMain's start: 1 for a versus battle */
void pcVersusRestore(void);   /* battleMain's end */
void pcVersusAbort(void);
/*   battle (port/src/game/battle/versus.c): battleMain and battleTickMain's
 *   hooks, randomInRange/getRandomValueInRange's plan */
void pcVersusBattleSetup(void);
void pcVersusMonsterTurn(unsigned char entity, int status);
void pcVersusBattleOver(void);
int pcVersusLastResult(void); /* 0x81 player 2 won, 0x40 bit player 1 escaped, else player 1 won; 0 none */
void pcVersusBattleEnd(void);
void pcVersusDraw(void);
/* player 2's enemy item menu (b_800728B8.c, b_80089B50.c, b_8008B478.c
 * useItemInSlot): its ring shown, its menu open, its pad, a legal target */
int pcVersusEnemyRing(void);
int pcVersusEnemyItemMenu(void);
int pcVersusEnemyItemPad2(void);
int pcVersusEnemyItemTarget(unsigned char entity, unsigned short flags);
/* player 2 owns a prompt: the mouse's targeting stays with the party
 * (port/src/system/mouse_battle.c) */
int pcVersusChoosing(void);
int pcVersusAttackNameRowsAfter(int label);
void pcVersusFitAttackNames(void);
int pcVersusRandom(int lo, int hi, int* out);

/* COM sides (xg-9rjj): a side of a versus battle, or the party of an Auto
 * boss gauntlet, fights by itself. Its enemies take their own turns (their
 * scripts); its party-style fighters are com.c's.
 *   platform (port/src/system/arena.c): the running battle's side (0 player
 *   1's, 1 player 2's) is the COM's; the COM's level (0 Easy, 1 Normal, 2
 *   Hard); its turns are shown (the ring, the lists and the cursor at a
 *   player's pace) or not (it simply acts). The settings arena_p1_com,
 *   arena_p2_com, arena_com_level and arena_com_show (online the host's);
 *   gauntlet_auto for a gauntlet's party. */
int pcComSide(int side);
int pcComLevel(void);
int pcComShow(void);
/*   battle (port/src/game/battle/com.c): a party-style fighter's command
 *   loop begins (setupTurnRenderLoop, mirror.c's turnLoop) and ends; while a
 *   COM's runs, battleHandleInput takes the frame's button from it; its
 *   selection is hidden when its turns are not shown */
void pcComTurnBegin(int entity);
void pcComTurnEnd(void);
int pcComTurnOn(void);
int pcComTurnHidden(void);
unsigned char pcComBattleButton(unsigned char button);

/* Mirror match (xg-htn.35.143): a versus battle where player 2 commands a copy
 * of player 1's party (its members in enemy slots 3-5, on foot), with the
 * party's own commands, in the mirror's stage (VERSUS_MIRROR_TABLE/CONFIG);
 * or party vs party (below), the same with each side's own party.
 *   platform (port/src/system/arena.c): the request is a mirror match (or
 *   party vs party: VERSUS_KIND_*), 0 not */
#define VERSUS_MIRROR_TABLE 2  /* the stage: Jackal x2, Hobgob x2 (set 1, on foot) */
#define VERSUS_MIRROR_CONFIG 1
int pcVersusMirrorAsked(void);
/*   main (port/src/game/main/arena.c): this versus battle is a mirror match */
int pcVersusMirror(void);
/*   battle (port/src/game/battle/mirror.c): battleMain, battleTickMain,
 *   battleHandleInput and the battle loader's hooks */
void pcVersusBattleLoaded(void);
int pcVersusMirrorTurn(unsigned char entity);
int pcVersusMirrorPad2(void);
int pcVersusMirrorSlot(int entity);
/* Equal party rules: the host's setting, then the battle's choice for a
 * player 2 character (on-foot bonuses and reserved formation positions). */
int pcVersusPartyRulesSetting(void);
int pcVersusPartyRules(int entity);
void pcVersusMirrorSprites(void);
/* drawBattleMode1 (versus.c): player 2's status bar built in a mirror match */
void pcVersusMirrorGearHud(int slot, int inGear);
/* What each player sees (display only; mirror.c's header): their own side's
 * status bar, and the opponent's HP and EP only when the match lets them.
 *   platform: whose this machine shows: 0 one screen (the side whose turn
 *   began last), 1 or 2 that player's (online netplay's player number; for
 *   tests XG_VERSUS_VIEW=1|2); the Enemy info window of a versus battle lists
 *   the opponent's HP and EP (arena_opponent_hp, 0 by default; online the
 *   host's) */
int pcVersusPerspective(void);
int pcVersusOpponentHpSetting(void);
/*   battle (mirror.c): the status bar's hooks (src/battle/b_800728B8.c:
 *   HUD_SLOT, drawBattleMode1, battleDrawAPBar, wideBattleHud; b_8008A274.c,
 *   b_80070E2C.c) and Billy's reload (b_800941A4.c AMMO_SLOT) */
int pcBattleHudSlot(int slot);
int pcVersusViewBar(void);
void pcVersusViewSwap(int in);
void pcVersusViewTick(void);
void pcVersusViewTurn(unsigned char entity);
void pcVersusViewHpShown(void);
int pcVersusPartySlot(int slot);
void pcVersusSpeedLog(int entity, int wait); /* battleGetSlotStatusSub (b_800941A4.c PARTY_SPEED) */

/* Party vs party (xg-htn.35.143): a mirror match whose two sides each come
 * from a party record (port/src/card/party.h XgPartyRecord, packed from a
 * memory-card save and checked), its bytes the match's only input for that
 * side: player 1's applied to the game at the match's canonical start
 * (platform: pcArenaStartState), player 2's built into slots 3-5 by mirror.c.
 *   platform: the kind a mirror-match request is (pcVersusMirrorAsked), and
 *   the match's records (player 1 or 2; NULL without one) */
#define VERSUS_KIND_MIRROR 1 /* player 2 commands a copy of the party */
#define VERSUS_KIND_PARTY 2  /* party vs party: each side from its record */
const unsigned char* pcVersusPartyRecord(int player);
/*   battle (mirror.c): online, player 2's side as mirror.c keeps it, for
 *   the session's state hash (netplay.c; 0 outside party vs party) */
unsigned int pcVersusPartyHash(void);
/* The record's layout for the game's C, which has no <stdint.h> (party.h
 * has the fields; system/arena.c asserts these against it). */
#define PC_PARTY_BYTES 0x3B8
#define PC_PARTY_COUNT 0x003      /* members, 1-3 */
#define PC_PARTY_MEMBERS 0x004    /* their character ids, in order */
#define PC_PARTY_CHARACTERS 0x010 /* 3 x 0xA4: gameState.m26C_party[id] as saved */
#define PC_PARTY_ABILITIES 0x1FC  /* 3 x 0x20: gameState.m16C0_abilities[id] */
#define PC_PARTY_NAMES 0x25C      /* 3 x 0x14: gameState.m0_names[id] */
#define PC_PARTY_ITEM_IDS 0x298   /* 0x30: battleEffectBF.m42_ids */
#define PC_PARTY_ITEM_COUNTS 0x2C8
#define PC_PARTY_AMMO_IDS 0x2F8   /* 0x30: battleAmmoItemIds */
#define PC_PARTY_AMMO_COUNTS 0x328
#define PC_PARTY_AMMO_TABLE 0x358 /* 0x60: gameState.m22B8_ammoCounts */
/*   main: this versus battle is party vs party */
int pcVersusPartyMatch(void);
/*   battle (mirror.c): the battle loader's hook (loadPartyMembers, its
 *   character file's table relocated): player 2's attack rows and the
 *   portraits, read from the files the party's are */
void pcVersusPartyFiles(unsigned char** reloc);
/*   platform: the checked record applied as the battle loads its party
 *   (versus.c, after the staging field's own set-up); a versus battle's
 *   party may call its Gears, and leave them (the settings) */
int pcArenaApplyMatchParty(void);
int pcVersusCallGearSetting(void);
int pcVersusExitGearSetting(void);

/* The stage (xg-htn.35.143): a mirror match or party vs party fought on a
 * stage the players chose from a list (port/src/system/arena.c: each one
 * checked by a run), the formation the same. The config's stage (+2,
 * m2_arenaId) and its slot bytes from a real battle of that stage: the
 * party's position slots (+4..+6) and player 2's members' places, as the
 * first three enemies' (+0x18..+0x1A).
 *   platform: the stage chosen (0..74), and those bytes; -1 the match's own
 *   (its formation's stage and places, unchanged) */
int pcVersusStage(unsigned char party[3], unsigned char places[3]);

/* Field (port/src/game/field/arena_field.c): fieldEntryPoint, where the
 * player could open the menu. */
void pcArenaFieldTick(void);
/* Platform: XG_ARENA=2,GEAR1,GEAR2[,WINS[,COM]] (the oracle's runs): 1 when
 * it wrote Battling's entry bytes for that match (each by its name). */
int pcArenaDirectEntry(void);

/* The battle music (xg-htn.35.146): the music ID the players chose for an
 * arena battle (the setting arena_music; online the host's, held for the
 * session), else `def`, the game's own (a versus battle's 0x1D, Battling's
 * 0x0B). Read where the battle's music starts, so both games of a session
 * start the same song at the same frame.
 *   platform: */
int pcArenaMusic(int def);
/* The field's music selector for music ID `id` (src/field/f_8008083C.c
 * playMusic, musicLookupTable): its sample bank file's number (0xFF: the
 * resident banks do) and flags (1: the second resident bank makes room);
 * 0 for an ID past the table. */
int pcArenaMusicSelector(int id, int* wave, int* flags);
/*   main (port/src/game/main/sound_pc.c): music `id` started by itself, its
 *   sample bank and flags as pcArenaMusicSelector gives them; 1 when it plays */
int pcStartIsolatedMusic(int id, int wave, int flags);
/*   battling (port/src/game/battling/arena.c): a match's Battling starts
 *   from the kernel, without the field that loads its song: the song then,
 *   as the field loads it (thread.c, before battlingMainTask takes pMusic).
 *   pcArenaBattlingSongChosen: 1 while the players' chosen song plays, not
 *   Battling's own theme (a match or a field's session): Battling then leaves
 *   out its own theme's speed-up while the Gears load (bl_80083DCC.c). */
void pcArenaBattlingMusic(void);
int pcArenaBattlingSongChosen(void);

/* Matches (xg-htn.35.144, .142): started from anywhere, from their canonical
 * start, and ended by Rematch / Leave (port/src/system/arena.c has the
 * story; online: port/src/system/netplay.c).
 *   platform: */
int pcArenaMatchOn(void);       /* 1 a local match (the game kept), 2 an online session; 0 none */
int pcArenaPractice(void);      /* the local match on is a one-player practice battle */
/* A match can supply a single formation with its own stage and places.
 * Its terms apply from the request through each rematch. */
typedef struct {
    unsigned char config[0x20];
    int gears; /* members with a Gear start in it, where the formation allows */
    int music; /* music ID, -1 for the battle theme */
} PcArenaFight;
int pcArenaMatchFight(PcArenaFight* out); /* 1 with a copy of the supplied formation, else 0 */
int pcArenaMatchSolo(void); /* one player against the enemies' own scripts */
enum { PC_GEAR_RIDE = 1, PC_GEAR_CALL = 2, PC_GEAR_EXIT = 4 };
int pcArenaMatchGear(int actions); /* the match allows any of these actions */
void pcArenaMatchRematch(void); /* both chose Rematch: the game's softReboot comes next (the same start) */
void pcArenaMatchLeave(void);   /* a player chose Leave: the platform takes the game back at a vblank */
/*   main (port/src/game/main/arena.c): the end's prompt, each player on their
 *   own pad (both pads' bytes: online, the exchanged ones) */
enum { PC_PROMPT_WAIT, PC_PROMPT_REMATCH, PC_PROMPT_LEAVE };
enum { PC_PROMPT_SOUND_NONE, PC_PROMPT_SOUND_MOVE, PC_PROMPT_SOUND_CONFIRM, PC_PROMPT_SOUND_CANCEL };
void pcArenaPromptBegin(int solo); /* solo: one player decides alone, on either pad (a side was the COM's) */
int pcArenaPromptActive(void);
int pcArenaPromptStep(int* sound); /* each frame: PC_PROMPT_*, once; the sound to play */
/* The prompt as it is now: 0 none, 1 choosing, 2 Leave decided, 3 Rematch
 * decided; each player's pick (0 Rematch, 1 Leave) and whether they are
 * ready; players: 1 when player 1 decides alone (no second pad), else 2.
 * The game draws it (versus.c in the battle's dialogue window, battling/
 * arena.c in Battling's own text). */
int pcArenaPromptState(int* pick, int* ready, int* players);
/* The same as the game's text, for a window that prints it (the narrow
 * font's codes): a word, and the prompt's lines, one for each player who
 * chooses, each after a new line. Both end the text with 0 and return its
 * length. pcArenaPromptChars: the widest line this release prints (a ready
 * player's), never more than PC_PROMPT_CHARS. */
#define PC_PROMPT_CHARS 31
int pcArenaPromptWord(unsigned char* out, int size, const char* s);
int pcArenaPromptLines(unsigned char* out, int size);
int pcArenaPromptChars(void);
/* A solo fight's result (battleRunningVar1) in the prompt's font. Returns
 * the length written, or 0 with out untouched for any other match. */
int pcArenaFightEnding(unsigned char* out, int size, int result);
/*   battling (port/src/game/battling/arena.c): battlingMainTask, once a Gear
 *   has the wins needed (com: it is the COM's): 1 the winner's screen comes
 *   next, 0 none, the fight is over at once, as the game has it after the
 *   COM's win. A match has that screen whoever won, for its prompt (xg-l7i33) */
int pcArenaBattlingWinnerScreen(int com);
/*   battling: updateBattlingVictoryScreen */
int pcArenaBattlingVictory(void); /* 1: the prompt holds the screen (its confirm ends nothing) */
/*   battling: pad 2 has a player in Battling (PLAYER1 VS PLAYER2, or a
 *   PRACTICE with USER on Gear 2); the platform asks only while Battling runs
 *   (port/src/system/arena.c pcArenaPad2Playing: pad.c keeps each pad's
 *   controller then) */
int pcBattlingPad2Playing(void);
/*   battling: battlingMainTask at its main menu's entry: a match asked for one
 *   of BONUS BATTLING's modes opens that mode's Gear select (xg-9rjj.1) */
void pcArenaBattlingOpenMode(void);
/*   battling: battlingMainTask, a rematch's start: its two Gears are the ones
 *   chosen in the Gear select's list (loadBattlingPortraitPair takes a Gear's
 *   number for its place there, which holds for a story fight's full list) */
void pcArenaBattlingRematchGears(void);
/*   platform: buildBattlingGearList (bl_8007E528.c): every Gear in the Gear
 *   select, in a Battle arena session with the setting on */
int pcArenaAllGears(void);
/*   platform: that mode (1 PLAYER1 VS COM, 2 PLAYER1 VS PLAYER2, 3 COM VS
 *   COM) and its COM level (0..2), once per match start; 0 none (the menu) */
int pcArenaBattlingModeAsked(int* comLevel);

#ifdef __cplusplus
}
#endif

#endif /* PC_ARENA_H */
