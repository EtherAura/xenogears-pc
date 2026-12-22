/*
 * Minigames, the field's side (include/pc_minigame.h; the match and each
 * minigame's start: port/src/system/arena.c and minigame.c).
 *
 * A minigame match runs the minigame's own field script from its canonical
 * start. Its end is where that script leaves the field, after the game's own
 * result: the ops that change the field ask here first (src/field/
 * f_80091944.c), and in a match they do nothing and run again next frame, as
 * they do while the field cannot leave yet. The field goes on as the script
 * left it (its music, its result's pose; a fade to black is faded in again,
 * since it covers the windows too), and the players choose Rematch or Leave
 * in one of the field's dialogue windows (the prompt and its lines: port/src/
 * game/main/arena.c): the game's soft reset into the same start, or the kept
 * game back as it was.
 *
 * The window is the field's own (createDialogWindow, as a script's dialogue
 * op makes one), with the prompt's text in place of a dialogue's. Nothing
 * closes it: while the prompt is up the dialogue's confirm press reaches no
 * window (addDialogWindowsToOT asks pcMinigamePromptOn). The text is printed
 * again when a pick or a ready changes, at once: the printer takes a line a
 * step and clears the window first, so its steps run here, into an ordering
 * table nothing draws (the frame's own draw then shows the whole text).
 *
 * The card game (field 321): its result handler (actor 17) sets field
 * variable 0x456 when the player's cards are gone and 0x454 when the
 * opponent's are (both: a draw), plays the result's music and pose, fades to
 * black and changes field; "Really quit?" (Select) changes field with
 * neither set. XG_MINIGAME_END (port/src/system/minigame.h) makes the end
 * test's writes for a harness.
 *
 * The card game for two players (the match's terms): the second controller
 * plays the opponent's side, with everything else the game's own. The COM is
 * one routine of the opponent's actor (13, its routine 1): each pass it
 * walks the opponent to one of its four cards and starts that card's routine
 * to a pile, which is all player 1's own reader does for the cards on the
 * near side. So in a two-player match that routine never runs (the script's
 * table of routines names the actor's empty one in its place), and
 * cardsPlayer2 does the same from the second pad:
 *   - Left and Right walk the opponent to the next card that way, by the
 *     actor's own "walk to" routine (5; the script's rules lesson uses it),
 *     which reads its target every frame, so a turn takes at once; a
 *     direction still held at a card walks on to the next. It walks about
 *     as fast as player 1 runs (CARDS_PLAYER2_TIME);
 *   - the pile buttons (player 1's: L1 or Square for the left pile, R1 or
 *     Triangle for the right; the JP release's R1 or Circle) play the card
 *     the opponent stands at, under the rules player 1's reader keeps: a
 *     press counts once the button was let go since the last, waits three
 *     frames for a card, and takes a card that is not already on its way. A
 *     card is "stood at" over the same width as player 1's (55 either side).
 * The rules, the draw on an empty place, "one-two" and the end are the
 * script's for both sides. The result reads the same way round: the game's
 * music and pose are player 1's win or loss, and the window names the winner.
 *
 * Rock-paper-scissors (field 7, the Lahan house): the husband's talk (actor
 * 3, routine 2) is the whole game. The first talk asks ("It's 50G per
 * challenge": "No thanks!" ends it there); each talk then plays to one
 * decided throw (a tie throws again) and ends where it began, the field
 * unchanged. A match is the first to MINIGAME_RPS_WINS throws, so the talks
 * follow each other here (rpsTick): the talk is started as a press at the
 * husband starts it, and once it has ended the throw is read from the gold
 * the script moved (50G to the winner; the 15G it takes from a player who
 * chose too late is the opponent's throw here), the score shows for a
 * moment, and the next talk starts. The gold is put back before each talk.
 * Player 1 starts at the table, where the talk's own walk takes him: the
 * script walks him there in a straight line (a player who talks stands next
 * to the husband), and from the door the room's furniture is in the way.
 * Between two talks the player stays where the script left him (the lock
 * its own START_CINEMATIC makes), and no press starts a talk in the room
 * (the script's own "no talk" flag on the husband and the wife). "No
 * thanks!" moves no gold: the match is left with no result.
 *
 * Rock-paper-scissors for two players: player 2 is the husband. The script
 * draws his throw (field variable 0x408) before it asks player 1's, and the
 * question is a choice in the husband's window: one a second player would
 * watch being made. So while that choice is up (rpsThrowTick) a window of
 * the port's stands on top of it, which takes the choice's cursor and its
 * presses away (the dialogue gives both to the top window only), and each
 * player chooses unseen, by where the throw stands in the window: Up the
 * first, Left or Right the second, Down the third. The port's window says
 * who has chosen, never what. Player 1's throw goes where the choice's
 * confirm puts it (the line the script reads once the window has closed),
 * player 2's into the variable; with both in, the window closes as a confirm
 * closes it, and the script shows both throws, the shouts and the result as
 * it always does. A player who chooses nothing before the count ends loses
 * the throw: player 1 by the script's own "You were late!", player 2 by a
 * throw player 1's beats; if neither chose, nothing is counted. The husband's
 * answer to a throw repeated four times (three counters the script keeps) is
 * off.
 *
 * The metronome (field 237, the "Metronome Piggy Bank", actor 23): its talk
 * (routine 2) is the whole game. The first talk explains and asks: "Try it"
 * starts the arm (actor 21: a swing of 29 steps, a step a frame, in the
 * middle at steps 14, 28 and 29), "Forget it" ends the match there with no
 * result. While the arm swings the story lets the player go, and a press at
 * the bank starts the talk again: the stop. The arm takes two more steps
 * before the talk tests it, so a hit is pressed two steps before the middle.
 * The talk pays, counts the run of hits and its messages, and asks whether
 * to go on: "Once more" lets the arm swing on from where it stopped, "Stop
 * already!" ends the talk, and here the match, whose result is the longest
 * run (the script's own count, variable 0x208).
 * Nothing of that is done here: the press is found, the talk started and
 * the arm tested by the game's own code, as in the story. The match only
 * starts the first talk, stands the player at the bank, facing it, and keeps
 * him there: the frame's buttons to walk, jump, board a Gear and open the
 * menu or the map are taken out of the field's pad words before the scripts
 * read them (metronomeTick), and no other actor's talk starts (the script's
 * own "no talk" flag).
 *
 * The metronome for two players: turns at the same arm, MINIGAME_METRONOME_
 * STOPS each, player 1's first, and the one with more stops in the middle
 * wins. The stop stays the game's own for both: the press that starts the
 * bank's talk is the dialogue's confirm in the frame's pad word, so on
 * player 2's turn that word carries the second pad's confirm in place of the
 * first's (the game reads both pads into the same words), and the script
 * finds, tests and pays player 2's stop as it does player 1's; the pages of
 * what the bank then says turn on the same press. The script counts one run
 * (variable 0x20A), its longest (0x208) and what it has paid (0x206), and
 * its messages go by the run, so each player has their own three, put into
 * the variables when their turn begins (metroTurns): "5 in a row!" is that
 * player's five. After a stop the bank asks whether to go on, and in a
 * match that is not one player's to say: a window of the port's opens under
 * the question and takes its cursor and its presses, as on rock-paper-
 * scissors' choice of a throw, with the stops in the middle each has made
 * and whose stop is next, and that player's confirm answers "Once more" as
 * a confirm on that line does: the arm swings on from where it stopped, for
 * them. After the last stop either player's press answers "Stop already!",
 * which ends the talk and the match.
 *
 * Merry Go Pop (field 127, the fair's tent): the field's barker (actor 3)
 * runs the whole game from its update routine, so loading the field is the
 * start, as in the story. Nothing of the game is done here: the balloons,
 * what popping one scores (the script's variable 0x400), the time (eight
 * waits of 180 frames, counted in 0x40A), "Time's up", the score and the
 * prize are the script's, and the match ends where it leaves for the tent
 * (the change of field held, as the card game's). The one thing the match
 * takes is the level: the barker asks it of a player who has played before
 * ("Easy", "Hard", "Explain rules"), and a match has its level from the
 * menu, so the question shows a moment with the cursor on that level and
 * is then answered as a confirm there answers it (popTick). The result is
 * the score.
 *
 * Merry Go Pop for two players: both walk the tent. The field has an actor
 * for every character, each moved by the script's own "update character"
 * op, which gives the pad to the party's leader and makes every other member
 * a follower. In a match the party's second member is player 2's: the op
 * asks here (pcMinigameSecondPlayer; src/field/f_8009DA1C.c) and moves that
 * actor by the second pad's directions, run and jump under the leader's own
 * conditions, and it follows nobody. A balloon pops where its talk or touch
 * routine starts, and the engine starts those for what the leader touches;
 * after the leader's pass the same pass runs for player 2's actor
 * (pcMinigameSecondPlayerTouches), with the second pad's confirm as the
 * talk's press. The script keeps one score for all the balloons popped; who
 * popped which is counted here, where the routine starts
 * (pcMinigameTouched): the points are the script's own for that balloon (by
 * its actor: 16 at 10, 7 at 20, 4 at 40, 2 at 80; minus 100 where this
 * flight's draw made it white), and a balloon both players reach in one
 * frame is the first's alone. The result is who has more points.
 *
 * Whose Balloons (field 128, the tent's other game): the same shape, its
 * barker actor 1. Children drop in and let their balloons go; a balloon is
 * caught by a jump into it (it floats overhead), and given back by a talk to
 * its child; each one returned (variable 0x404) lights or darkens a random
 * panel of the floor, the bingo board, and a line of lit ones is a bingo
 * (0x406). All of it is the script's; the match takes the
 * level's question as Merry Go Pop's, and its result is both counts. The
 * bingos are read until the script has chosen the prize (balloonsTick):
 * right after that it turns their variable into the number of prizes.
 *
 * Whose Balloons for two players: player 2 walks, jumps, touches and talks
 * as in Merry Go Pop, and each player holds a balloon of their own. The
 * script knows one holder: the balloon held is one variable (0x400), a
 * caught balloon's routine eases it towards the leader's place (which the
 * engine writes into three variables each frame) by seven more it keeps
 * (0x4D2 on), and a child's talk takes the balloon whose number that
 * variable has. So player 2 has those eight variables apart: a routine a
 * touch or a talk of player 2's started (pcMinigameTouched knows whose)
 * runs with player 2's eight in the script's variables and player 2's place
 * in the leader's three, and the script's own are back when the actor's
 * turn is over (pcMinigameScriptRun, around each actor's turn of the
 * frame's script pass; src/field/f_800A19B0.c). Everything else is the
 * script's for both: the catch (a balloon is the first toucher's, none for
 * a player who holds one), the child's three answers, the board. A balloon
 * given back counts for the player whose talk it was, and the result is who
 * gave back more. A child's window is closed by either player's confirm
 * (pcMinigameSecondConfirm): no talk starts while one is up, so neither
 * player waits for the other's press.
 */
#include "common.h"
#include "psyq.h"
#include "field/field.h"
#include "main/dialog.h"
#include "main/game_state.h"
#include "pc_arena.h"
#include "pc_backlog.h"
#include "pc_game.h"
#include "pc_gameplay.h"
#include "pc_host.h"
#include "pc_minigame.h"

#define CARDS_FIELD 321
#define CARDS_PHASE 0x42E /* 3 play, 6 the game is over (the result handler runs) */
#define CARDS_PLAYER_OUT 0x456
#define CARDS_OPPONENT_OUT 0x454
#define CARDS_OPPONENT 13        /* the opponent's actor: routine 1 the COM, 2 nothing, 5 a walk to the target */
#define CARDS_OPPONENT_WALK 5
#define CARDS_TARGET_X 0x474     /* the "walk to" routines' target */
#define CARDS_TARGET_Z 0x476
#define CARDS_OPPONENT_CARDS 27  /* its four cards' actors, left to right */
#define CARDS_OPPONENT_BUSY 0x434 /* a card of its hand is on its way (a word a card) */
#define CARDS_TO_LEFT 6          /* a card's routines: to the left pile, to the right (an empty place draws) */
#define CARDS_TO_RIGHT 5
#define CARDS_ROW_Z 260          /* where the opponent stands to play (it waits at 0, 310) */
#define CARDS_NEAR_Z 132         /* a card is stood at between these, */
#define CARDS_FAR_Z 308
#define CARDS_REACH 55           /* this far either side of it: player 1's own widths, on the far side */
#define CARDS_PRESS_FRAMES 3     /* a press waits this long for a card (the readers' WAIT 3) */
/* The opponent's time scale under player 2: Queenie's, the fastest of the game's walking opponents.
 * Measured in the field's frames: a script's walk moves 1280 / the time scale a frame (20 at 64) after
 * a first frame of that squared / 6.25 (64), player 1's character 4096 / its own (17.3 walking at 236;
 * 24.6 with the run button, at 166). So from the middle of one card player 2 is at the next (in its
 * reach, 99 away) in 3 frames where player 1 runs that far in 5, though player 1 may wait between two
 * cards, whose reaches are 44 apart; the row's length takes player 2 18 frames and player 1 19. */
#define CARDS_PLAYER2_TIME 64
#define PAD_LEFT 0x8000          /* the script's pad word */
#define PAD_RIGHT 0x2000
#if VERSION_JP
#define PAD_LEFT_PILE 0x84       /* L1 or Square */
#define PAD_RIGHT_PILE 0x28      /* R1 or Circle */
#else
#define PAD_LEFT_PILE 0x14       /* L1 or Square */
#define PAD_RIGHT_PILE 0x88      /* R1 or Triangle */
#endif

#define RPS_FIELD 7
#define RPS_PLAYER 1
#define RPS_PLAYER_X 196 /* where the talk's own walk takes player 1 */
#define RPS_PLAYER_Z (-52)
#define RPS_WIFE 2
#define RPS_HUSBAND 3        /* the opponent: his talk (routine 2) is the game */
#define RPS_TALK 2
#define RPS_TALK_PRIORITY 3  /* a talk's, as a press starts one (startScriptsForCollisions) */
#define RPS_GOLD 1000        /* before each talk: the stake is 50G (minigame.c's start has the same) */
#define RPS_SCORE_FRAMES 45  /* the score between two talks */
#define RPS_LATE 15          /* what the script takes from a player 1 who chose too late */
#define RPS_THROW 0x408      /* the husband's throw: 0 rock, 1 scissors, 2 paper */
#define RPS_REPEATS 0x40C    /* three words: player 1's same throws in a row, a throw each */
#define RPS_THROW_LINE 1     /* the throw's choice: three lines from the window's second */
#define RPS_NOTICE_Y 168     /* the two players' notice, under the table */
/* A throw's directions, by where the throw stands in the window: Up, Left or Right, Down. No face
 * button is one: player 1's confirm answers the husband's lines up to the throw. */
#define RPS_PADS {0x1000, 0xA000, 0x4000}
#define METRO_FIELD 237
#define METRO_BANK 23       /* the "Metronome Piggy Bank": its talk (routine 2) is the game */
#define METRO_TALK 2
#define METRO_SWINGS 0x400  /* 1 while the arm swings */
#define METRO_RUN 0x20A     /* the hits in a row */
#define METRO_BEST 0x208    /* the longest run */
#define METRO_OUT 0x408     /* the arm's four counters, seven steps each: out, */
#define METRO_BACK 0x404    /* back to the middle, */
#define METRO_OUT2 0x40A    /* out the other way, */
#define METRO_BACK2 0x406   /* and back to the middle */
#define METRO_PAID 0x206    /* what the bank has paid */
#define METRO_ASKS 0        /* its question after a stop, two lines from the window's first: "Stop already!", */
#define METRO_ONCE_MORE 1   /* and "Once more" */
#if VERSION_JP
#define METRO_NOTICE_Y 126  /* the two players' notice, under that question (seven lines on the JP disc) */
#else
#define METRO_NOTICE_Y 100  /* the two players' notice, under that question (five lines) */
#endif
#define METRO_ASK_FRAMES 10 /* the notice is up this long before a press answers */
#define METRO_X (-43)       /* where the player stands: in front of the bank (at -43, 125) */
#define METRO_Z 100
#define POP_FIELD 127
#define POP_BARKER 3        /* its update routine is the game */
#define POP_LEVEL_LINE 1    /* its question "Choose the level": three lines from the window's second */
#define POP_SCORE 0x400     /* the score (signed) */
#define POP_TIMER 0x40A     /* the game's time: it counts eight waits of 180 frames here */
#define POP_TIME 8
#define POP_BALLOONS 7      /* the balloons' actors: 29 from here, */
#define POP_BALLOON_COUNT 29
#define POP_DRAWS 0x426     /* and a word each: this flight's draw (0: white, minus 100) */
#define PAD_RUN 0x40        /* the run button */
#define BALLOONS_FIELD 128
#define BALLOONS_BARKER 1   /* its update routine is the game */
#define BALLOONS_LEVEL_LINE 1 /* its question "Choose a level": three lines from the window's second */
#define BALLOONS_HELD 0x400 /* the balloon the player holds (its number; 0 none) */
#define BALLOONS_FOLLOW 0x4D2 /* seven words a held balloon's routine keeps: its place on the way to the holder */
#define BALLOONS_OWN 8      /* a holder's own variables: the balloon held and those seven */
#define BALLOONS_CHILDREN 4 /* the children's actors: eleven threes from here, a child, its balloon, the shadow */
#define BALLOONS_TRIPLES 11
#define LEADER_PLACE 0x1E   /* the leader's place, as the engine writes it each frame: x, z, y */
#define BALLOONS_RETURNED 0x404 /* the balloons given back */
#define BALLOONS_BINGOS 0x406 /* the bingos (at the end: the number of prizes) */
#define BALLOONS_PRIZE 0x412 /* the prize, chosen at the end before that number is */
#define BALLOONS_TIMER 0x40E /* the game's time: sixteen waits of 180 frames */
#define BALLOONS_TIME 16
#define FAIR_ASK_FRAMES 20  /* a barker's question about the level shows this long before the match answers */
#define PAD_CONFIRM 0x20    /* the field's pad words: the dialogue's confirm (a talk's start too), */
#define PAD_WALK 0xF000     /* the directions, */
#define PAD_JUMP 0x80       /* the jump, */
#define PAD_GEARS 0x3       /* L2 and R2 (together: the Gears), */
#define PAD_MENU 0x10       /* the menu */
#define PAD_MAP 0x100       /* and the map */

#define FP_INT(x) ((x) >> 16) /* a position's whole part (16.16) */
#define NO_TALK 0x20000      /* an actor's script flag: no press starts its talk (the script's op 0x2A sets it) */
#define PLAYER_LOCKED 0xC000 /* the camera flags START_CINEMATIC sets and ENABLE_PLAYER_CONTROLS clears */

enum { RESULT_NONE, RESULT_PLAYER1, RESULT_OPPONENT, RESULT_DRAW };

#define SCREEN_W 0x140
#define SCREEN_H 0xE0
#define HEAD 28 /* the result's line */
#define FADE_IN 30 /* frames */

extern DialogWindow gDialogWindows[4];
extern s32 g_frameOddOrEven;
extern u16 padButtonForScriptsPad1; /* the second pad's buttons, in the script's pad word */
extern u16 padButtonForScripts;     /* this frame's pad words: held, */
extern u16 padButtonForDialogs;     /* newly pressed, */
extern u16 padButtonForDialogs2;    /* (the second pad's) */
extern u16 g_padButtonForField;     /* and pressed with its repeat */
extern s32 g_playerControlledActor;
extern s32 playerCanRun;
extern s32 fieldMapNumber;
extern FieldBss_800AF880 fieldSceneState; /* its actors: m290_actorArray */
extern GameState* pKernelGameState;
extern u8 g_menuDisabled[]; /* [0] the menu, [1] the compass */
extern s16 fieldRandomBattleVar; /* -1: a scene has the player (no walk, no jump, no talk started) */
s32 isScriptAlreadyRunning(sFieldScriptEntity* entity, s32 scriptIndex); /* -1: it is */
void setCurrentActor2DPosition(s32 posX, s32 posZ);
s32 pcPadHeldRemappedPort(s32 port); /* src/main/pad.c */
void spriteActorSetTimeScale(SpriteActorCore* actor, s32 timeScale);
s32 getVariable(s32 varIndex);
void setVar(s32 varIndex, s32 value);
s32 findFreeDialogWindow(void);
s32 allocateDialogWindow(void);
s32 createDialogWindow(s16 x, s16 y, s32 dialogIndex, s32 windowIndex, s32 width, s32 height, s32 fieldActorId,
                       s32 actorId, s32 mode, u32 flags, u32 flags2);
void flagWindowOpenBF(s32 bit);
s32 releaseDialogWindow(s16 index);
void setupRGBFaderSlot0_fadeIn(s32 steps);
void softReboot(void); /* src/main/kernel.c */
void startScriptsForCollisions(s32 index, sFieldEntity* pEntity, sFieldScriptEntity* pScript);
s32 CheckCollisionWithMesh(s32 actorId, ModelBlock* pModel, s32 stepX, s32 stepZ, s32* outputY, VECTOR* outputNormal);
extern s32 startScriptsForCollisionsVar0;

static s32 over;   /* the match's game is over: 1 the prompt is due, 2 it is up */
static s32 result; /* RESULT_* */
static s32 window; /* the port's dialogue window: the prompt's, a counted match's score, the two players' notice */
static s32 notice; /* the score's or the notice's window is up */
static s32 score[2]; /* a counted match: the throws player 1 won, the opponent's */
static s32 rps;       /* rock-paper-scissors: 0 a talk is due, 1 it runs, 2 the score shows */
static s32 rpsFrames; /* frames the score still shows */
static s32 rpsPlaced; /* player 1 stands at the table */
static s32 rpsThrow;  /* two players: a throw's choice is up */
static s32 rpsPick[2]; /* each player's throw: 0 rock, 1 scissors, 2 paper, -1 none yet */
static u16 rpsHeld[2]; /* each pad's buttons a frame ago */
static s32 rpsShown;   /* the notice as printed: bit p once player p + 1 had chosen */
static s32 noticeChars; /* the notice's width in narrow characters */
static s32 metro;        /* the metronome: 1 its first talk was started */
static s32 metroSwings;  /* the arm swung a frame ago */
static s32 metroWaits;   /* the arm swings and no talk runs: the bank waits for a press */
static s32 metroStops;   /* the stops made */
static s32 metroStopped; /* the step the arm stopped at */
static s32 metroLogged;  /* the stops whose outcome is logged */
static s32 metroTurn;       /* two players: whose stop the swing is (0 player 1's) */
static s32 metroTaken[2];   /* the stops each has made */
static s32 metroKept[2][3]; /* each player's run, longest run and pay: the script's three counters */
static s32 metroCounted;    /* the stops counted for their player */
static s32 metroLast;       /* the last stop is made */
static s32 metroAsks;       /* frames the notice has stood on the bank's question */
static s32 fairAsks;        /* the fair's games: frames the barker's question about the level has shown */
static s32 fairScore;       /* the score as last logged */
static s32 fairHeld;        /* Whose Balloons: the balloon held as last logged */
static s32 fairBingos;      /* the bingos while the game was played */
static s32 fairPoints[2];   /* a fair game for two: each player's points (Merry Go Pop), balloons given back (Whose Balloons) */
static u8 fairBy[3 * BALLOONS_TRIPLES]; /* Whose Balloons for two: 1 where player 2 started the actor's routine (a child's talk, a balloon's catch) */
static s16 fairOwn[BALLOONS_OWN];  /* player 2's own variables (BALLOONS_OWN), */
static s16 fairKept[BALLOONS_OWN]; /* the script's (player 1's) while player 2's stand in their place, */
static s16 fairPlace[3];           /* and the leader's place with them */
static s32 fairSwapped;            /* player 2's stand there: an actor's turn runs */
static s32 fairHolding[2];         /* the balloon each player held as last logged */
static s32 fairReturned;           /* the balloons given back as last counted */
static u8 text[HEAD + 2 * (PC_PROMPT_CHARS + 1) + 2];
static s32 headChars; /* the result's line: its width in narrow characters */
static s32 shownPick[2];
static s32 shownReady[2];
static s32 pressFree[2]; /* player 2's pile buttons (left, right): let go since the last press */
static s32 pressAsks[2]; /* frames a press still waits for a card */

/* An online match's two games agree on the field's variables (include/pc_minigame.h): all 0x400 of them, the
 * story's and the field's own; and on what the match counts here beside them (its end and result, a counted
 * match's score, the throws chosen, the turn and its stops). */
static u32 hashBytes(u32 h, const void* bytes, s32 count) {
    const u8* p = (const u8*)bytes;
    s32 i;

    for (i = 0; i < count; i++) {
        h = (h ^ p[i]) * 16777619u;
    }
    return h;
}

unsigned int pcMinigameStateHash(void) {
    s32 own[11 + BALLOONS_OWN];
    s32 i;

    own[0] = over;
    own[1] = result;
    own[2] = score[0];
    own[3] = score[1];
    own[4] = rpsPick[0];
    own[5] = rpsPick[1];
    own[6] = metroTurn;
    own[7] = metroTaken[0];
    own[8] = metroTaken[1];
    own[9] = fairPoints[0];
    own[10] = fairPoints[1];
    for (i = 0; i < BALLOONS_OWN; i++) {
        own[11 + i] = fairOwn[i];
    }
    return hashBytes(hashBytes(2166136261u, fieldVars, 0x800), own, sizeof own);
}

/* The minigame's result as its script left it. */
static s32 readResult(s32 game) {
    if (game == MINIGAME_CARDS) {
        s32 player = getVariable(CARDS_PLAYER_OUT) == 1;
        s32 opponent = getVariable(CARDS_OPPONENT_OUT) == 1;
        return player && opponent ? RESULT_DRAW : player ? RESULT_PLAYER1 : opponent ? RESULT_OPPONENT : RESULT_NONE;
    }
    if (game == MINIGAME_POP) {
        s32 terms = 0;

        pcArenaLog("minigame: the score is %d", (s16)getVariable(POP_SCORE));
        pcMinigameMatch(&terms);
        if (!MINIGAME_TERMS_TWO_PLAYERS(terms)) {
            return RESULT_PLAYER1; /* one player and a score */
        }
        pcArenaLog("minigame: player 1 popped %d, player 2 %d", fairPoints[0], fairPoints[1]);
        return fairPoints[0] > fairPoints[1] ? RESULT_PLAYER1 : fairPoints[0] < fairPoints[1] ? RESULT_OPPONENT : RESULT_DRAW;
    }
    if (game == MINIGAME_BALLOONS) {
        s32 terms = 0;

        pcArenaLog("minigame: balloons returned %d, bingos %d", getVariable(BALLOONS_RETURNED) & 0xFFFF, fairBingos);
        pcMinigameMatch(&terms);
        if (!MINIGAME_TERMS_TWO_PLAYERS(terms)) {
            return RESULT_PLAYER1; /* one player and both counts */
        }
        pcArenaLog("minigame: player 1 returned %d, player 2 %d", fairPoints[0], fairPoints[1]);
        return fairPoints[0] > fairPoints[1] ? RESULT_PLAYER1 : fairPoints[0] < fairPoints[1] ? RESULT_OPPONENT : RESULT_DRAW;
    }
    return RESULT_NONE;
}

/* The match's game is over with this result: the prompt is due. */
static void matchOver(s32 r) {
    over = 1;
    result = r;
    pcArenaLog("minigame over at vblank %u: result %d (1 player 1, 2 the opponent, 3 a draw, 0 none)", hwVSyncCount(),
               result);
}

int pcMinigameHoldsFieldChange(void) {
    s32 game = pcMinigameMatch(NULL);

    if (game < 0) {
        return 0;
    }
    if (over == 0) {
        matchOver(readResult(game));
    }
    return 1;
}

/* The match is for two players. */
static s32 twoPlayers(void) {
    s32 terms = 0;

    return pcMinigameMatch(&terms) >= 0 && MINIGAME_TERMS_TWO_PLAYERS(terms);
}

/* An actor's window with a choice being made: `count` lines from line
 * `first`. -1: none is up. */
static s32 choiceUp(s32 actor, s32 first, s32 count) {
    s32 i;

    for (i = 0; i < 4; i++) {
        if (gDialogWindows[i].m410_priority != 0xFFFF && gDialogWindows[i].m40E_state == 0 &&
            gDialogWindows[i].m416_fieldActorId == actor && gDialogWindows[i].m37C_cursor.m0_state == 0 &&
            gDialogWindows[i].m37C_cursor.m2_startOfMultiChoice == first &&
            gDialogWindows[i].m37C_cursor.m4_numMaxMultiChoiceSelection == count) {
            return i;
        }
    }
    return -1;
}

/* The choice a match answers itself, while it is up: the level a barker of
 * the fair asks; for two players the throw's (rock-paper-scissors: three
 * lines from the husband's second), or the bank's question after a stop
 * (the metronome: its two lines). -1: none. */
static s32 matchChoice(void) {
    s32 game = pcMinigameMatch(NULL);

    if (game == MINIGAME_POP) {
        return choiceUp(POP_BARKER, POP_LEVEL_LINE, 3); /* the level: the menu's */
    }
    if (game == MINIGAME_BALLOONS) {
        return choiceUp(BALLOONS_BARKER, BALLOONS_LEVEL_LINE, 3);
    }
    if (!twoPlayers()) {
        return -1;
    }
    if (game == MINIGAME_RPS) {
        return choiceUp(RPS_HUSBAND, RPS_THROW_LINE, 3);
    }
    if (game == MINIGAME_METRONOME && metroStops != 0) {
        return choiceUp(METRO_BANK, METRO_ASKS, 2); /* (before the first stop it asks whether to try: player 1's own) */
    }
    return -1;
}

/* The dialogue's confirm reaches no window while the prompt or a notice is
 * up, nor while a choice of the match's is: the script sets a choice up in
 * the frame's script pass and the dialogue reads the press after it, so a
 * press in that very frame would answer the choice before the match's
 * window stands on it. */
int pcMinigamePromptOn(void) {
    return over == 2 || notice || matchChoice() >= 0;
}

/* A count in the result's line, from its place n: the word, a space, the
 * number. The line's length with it. */
static s32 headCount(s32 n, const char* word, s32 value) {
    char count[12];
    s32 at = 1;
    s32 digits = 0;
    s32 i;

    n += pcArenaPromptWord(text + n, HEAD - n, word);
    count[0] = ' ';
    if (value < 0) {
        count[at++] = '-';
        value = -value;
    }
    for (i = value; i != 0 || digits == 0; i /= 10) {
        digits++;
    }
    count[at + digits] = 0;
    for (i = value; digits != 0; i /= 10) {
        count[at + --digits] = '0' + i % 10;
    }
    return n + pcArenaPromptWord(text + n, HEAD - n, count);
}

/* The window's text: the result's line, if there was one, then the prompt's. */
static void buildText(void) {
    static const char* const heads[] = {
#if VERSION_JP
        "", "PLAYER 1", "COM", "Draw", /* the narrow font's letters (pcArenaPromptWord) */
#else
        "", "Player 1 wins", "COM wins", "Draw",
#endif
    };
    const char* head = heads[result];
    s32 pick[2];
    s32 ready[2];
    s32 players;
    s32 n;
    s32 p;

    if (result == RESULT_OPPONENT && twoPlayers()) {
#if VERSION_JP
        head = "PLAYER 2";
#else
        head = "Player 2 wins";
#endif
    }
    if (result != RESULT_NONE && pcMinigameMatch(NULL) == MINIGAME_METRONOME && !twoPlayers()) {
        /* one player and the arm: the result is the longest run */
#if VERSION_JP
        n = headCount(0, "RECORD ", getVariable(METRO_BEST) & 0xFFFF);
#else
        n = headCount(0, "Longest run ", getVariable(METRO_BEST) & 0xFFFF);
#endif
    } else if (result != RESULT_NONE && twoPlayers() &&
               (pcMinigameMatch(NULL) == MINIGAME_POP || pcMinigameMatch(NULL) == MINIGAME_BALLOONS)) {
        /* two players at the fair: the winner, then the winner's points (balloons given back) to the loser's */
        char count[4];
        s32 winner = result == RESULT_OPPONENT;

        count[0] = ' ';
        count[1] = 0;
        n = pcArenaPromptWord(text, HEAD, head);
        n = headCount(n, count, fairPoints[winner]);
        count[1] = '-';
        count[2] = 0;
        n = headCount(n, count, fairPoints[!winner]);
    } else if (result != RESULT_NONE && pcMinigameMatch(NULL) == MINIGAME_POP) {
        /* one player and the balloons: the result is the score */
#if VERSION_JP
        n = headCount(0, "SCORE ", (s16)getVariable(POP_SCORE));
#else
        n = headCount(0, "Score ", (s16)getVariable(POP_SCORE));
#endif
    } else if (result != RESULT_NONE && pcMinigameMatch(NULL) == MINIGAME_BALLOONS) {
        /* the balloons given back, and the bingos (the JP font has no capital B) */
#if VERSION_JP
        n = headCount(0, "returned", getVariable(BALLOONS_RETURNED) & 0xFFFF);
        n = headCount(n, "  bingo", fairBingos);
#else
        n = headCount(0, "Returned", getVariable(BALLOONS_RETURNED) & 0xFFFF);
        n = headCount(n, "  Bingo", fairBingos);
#endif
    } else {
        n = pcArenaPromptWord(text, HEAD, head);
    }
    headChars = n;
    if (n != 0 && score[0] + score[1] != 0) {
        /* a counted match: the winner's throws to the loser's */
        char count[8];
        s32 winner = result == RESULT_OPPONENT;

        count[0] = ' ';
        count[1] = ' ';
        count[2] = '0' + score[winner];
        count[3] = '-';
        count[4] = '0' + score[!winner];
        count[5] = 0;
        n += pcArenaPromptWord(text + n, HEAD - n, count);
    }
    pcArenaPromptLines(text + n, (s32)sizeof(text) - n);
    if (n == 0) {
        /* no result: the first line is the first player's (its new line goes) */
        for (p = 0; text[p + 1] != 0; p++) {
            text[p] = text[p + 1];
        }
        text[p] = 0;
    }
    pcArenaPromptState(pick, ready, &players);
    for (p = 0; p < 2; p++) {
        shownPick[p] = pick[p];
        shownReady[p] = ready[p];
    }
}

/* A window for `text`, `chars` narrow characters wide, centred across the
 * screen with its top at y. */
static void openWindow(s32 chars, s32 lines, s32 y) {
    s32 units = chars * 2 + 1; /* a narrow character is 2 of the window's 4-pixel units */
    s32 x = (SCREEN_W - (units * 4 + 0x10)) / 2;

    window = allocateDialogWindow();
    gDialogWindows[window].m40C_flags = 1;
    /* placed (mode 3), by the field's first actor, with no portrait (2) and never closed for its speaker (1) */
    createDialogWindow(x, y + 8, 0, window, units, lines, 0, 0, 3, 3, 0);
    flagWindowOpenBF(window);
    pcFieldDialogWide(window, x, x, units);
    gDialogWindows[window].mA8_dialogPointer = text;
    gDialogWindows[window].m18_text.m68_charsPerStep = 0xFF; /* a whole line a step */
    if (pcBacklogIgnore) pcBacklogIgnore(&gDialogWindows[window].m18_text); /* the port's text: not the game's */
}

/* The prompt begins in a free window, in the middle of the screen. */
static s32 openPrompt(void) {
    s32 pick[2];
    s32 ready[2];
    s32 players;
    s32 lines;

    if (findFreeDialogWindow() != 0) {
        return 0; /* the script's own windows hold all four: once one closes */
    }
    pcArenaPromptBegin(!twoPlayers()); /* against the COM: player 1 alone */
    pcArenaPromptState(pick, ready, &players);
    buildText();
    lines = players + (result != RESULT_NONE);
    openWindow(pcArenaPromptChars() > headChars ? pcArenaPromptChars() : headChars, lines,
               (SCREEN_H - (lines * 14 + 0x10)) / 2);
    setupRGBFaderSlot0_fadeIn(FADE_IN); /* a result's fade to black covers the windows too: the field as the game ended it, back */
    return 1;
}

/* A counted match's score:
 *   Player 1  2 - 1  COM
 * (JP: 1P, as the prompt's.) Its length. */
static s32 scoreLine(char* line) {
    s32 n = 0;
    s32 i;
#if VERSION_JP
    static const char first[] = "1P";
    const char* second = twoPlayers() ? "2P" : "COM";
#else
    static const char first[] = "Player 1";
    const char* second = twoPlayers() ? "Player 2" : "COM";
#endif

    for (i = 0; first[i] != 0; i++) {
        line[n++] = first[i];
    }
    line[n++] = ' ';
    line[n++] = ' ';
    line[n++] = '0' + score[0];
    line[n++] = ' ';
    line[n++] = '-';
    line[n++] = ' ';
    line[n++] = '0' + score[1];
    line[n++] = ' ';
    line[n++] = ' ';
    for (i = 0; second[i] != 0; i++) {
        line[n++] = second[i];
    }
    line[n] = 0;
    return n;
}

/* That score between two throws, in a window near the top. 1 once it is up. */
static s32 openScore(void) {
    char line[32];
    s32 n;

    if (findFreeDialogWindow() != 0) {
        return 0;
    }
    n = scoreLine(line);
    pcArenaPromptWord(text, (s32)sizeof(text), line);
    openWindow(n, 1, 24);
    notice = 1;
    return 1;
}

static void closeNotice(void) {
    if (notice) {
        releaseDialogWindow(window);
        notice = 0;
    }
}

/* The port's window is open and its last text printed: a new text may go in. */
static s32 printed(void) {
    return gDialogWindows[window].m408_openAnimationCounter == 0 && (gDialogWindows[window].m18_text.m10_flags & 8) != 0;
}

/* The port's window with `text` as it is now, at once (the story above). */
static void printAgain(void) {
    DialogWindow18* p = &gDialogWindows[window].m18_text;
    OTag scratch = 0; /* the steps' sprites go here; the frame's draw links them again */
    s32 i;

    resetDialogWindow18(p);
    if (p->m82_queueCount == 0) {
        addDialogWindowsToOTSub2(p, text);
    }
    for (i = 0; i < 8 && !(p->m10_flags & 8); i++) {
        updateAndRenderTextForDialogWindow(p, &scratch, g_frameOddOrEven);
    }
}

/* The window again with the lines as they are now, when they changed and the
 * last text is printed. */
static void promptUpdate(void) {
    s32 pick[2];
    s32 ready[2];
    s32 players;
    s32 i;
    s32 changed = 0;

    if (pcArenaPromptState(pick, ready, &players) != 1 || !printed()) {
        return;
    }
    for (i = 0; i < players; i++) {
        changed |= pick[i] != shownPick[i] || ready[i] != shownReady[i];
    }
    if (!changed) {
        return;
    }
    buildText();
    printAgain();
}

/* XG_MINIGAME_END: the game's end as its own script writes it (the card
 * game's end test, actor 16: whose cards are gone, then the phase), once the
 * game is being played, where that test runs ("Start!" waits for a press). */
static void endAsked(void) {
    s32 r;

    if (getVariable(CARDS_PHASE) != 3 || (r = pcMinigameEndAsked()) == 0) {
        return;
    }
    if (r != RESULT_OPPONENT) {
        setVar(CARDS_PLAYER_OUT, 1);
    }
    if (r != RESULT_PLAYER1) {
        setVar(CARDS_OPPONENT_OUT, 1);
    }
    setVar(CARDS_PHASE, 6);
}

/* A routine of an actor started as the script's RUN ASYNC starts one
 * (OP_RUN_ENTITY_SCRIPT_ASYNC): in a free slot of the actor's, unless the
 * routine runs already. 1 started. */
static s32 runRoutine(s32 actor, s32 routine, s32 priority) {
    sFieldScriptEntity* e = fieldSceneState.m290_actorArray[actor].m4C_scriptEntity;
    s32 i;

    if ((e->m4_flags & 0x100000) || isScriptAlreadyRunning(e, routine) == -1) {
        return 0;
    }
    for (i = 0; i < 8; i++) {
        if (e->m8C_scriptSlots[i].m4_x12_priority == 0xF && !e->m8C_scriptSlots[i].m4_x16) {
            e->m8C_scriptSlots[i].m0_scriptPC = getScriptEntryPoint(actor, routine);
            e->m8C_scriptSlots[i].m4_x12_priority = priority;
            e->m8C_scriptSlots[i].m3_scriptIndex = routine;
            return 1;
        }
    }
    return 0;
}

/* The card game's second player, each frame of a two-player match (the
 * story above). */
static void cardsPlayer2(void) {
    static const s16 cardX[4] = {-231, -77, 77, 231};
    static const u16 pile[2] = {PAD_LEFT_PILE, PAD_RIGHT_PILE};
    static const u8 routine[2] = {CARDS_TO_LEFT, CARDS_TO_RIGHT};
    sFieldScriptEntity* e;
    s32 pad = padButtonForScriptsPad1;
    s32 walking;
    s32 x;
    s32 z;
    s32 at = -1; /* the card stood at */
    s32 i;

    if ((fieldMapNumber & 0xFFF) != CARDS_FIELD || g_totalActors < CARDS_OPPONENT_CARDS + 4) {
        return;
    }
    e = fieldSceneState.m290_actorArray[CARDS_OPPONENT].m4C_scriptEntity;
    /* the COM's routine: the actor's empty one in its place, from the field's start */
    ((u16*)rawFieldScriptData->m84_actors)[CARDS_OPPONENT * 0x20 + 1] =
        ((u16*)rawFieldScriptData->m84_actors)[CARDS_OPPONENT * 0x20 + 2];
    if (e->m76_timeScale != CARDS_PLAYER2_TIME) {
        e->m76_timeScale = CARDS_PLAYER2_TIME;
        spriteActorSetTimeScale(fieldSceneState.m290_actorArray[CARDS_OPPONENT].m4_pVramSpriteSheet, CARDS_PLAYER2_TIME);
    }
    if (getVariable(CARDS_PHASE) != 3) {
        pressAsks[0] = pressAsks[1] = 0;
        return;
    }
    x = e->m20_position.vx >> 16; /* (16.16) */
    z = e->m20_position.vz >> 16;
    walking = isScriptAlreadyRunning(e, CARDS_OPPONENT_WALK) == -1;
    if (pad & (PAD_LEFT | PAD_RIGHT)) {
        s32 to; /* the next card that way from where it is */

        if (pad & PAD_LEFT) {
            to = 0;
            for (i = 0; i < 4; i++) {
                if (cardX[i] < x) to = i;
            }
        } else {
            to = 3;
            for (i = 3; i >= 0; i--) {
                if (cardX[i] > x) to = i;
            }
        }
        if (walking || x != cardX[to] || z != CARDS_ROW_Z) {
            setVar(CARDS_TARGET_X, cardX[to]);
            setVar(CARDS_TARGET_Z, CARDS_ROW_Z);
            if (!walking && runRoutine(CARDS_OPPONENT, CARDS_OPPONENT_WALK, 1)) {
                pcArenaLog("minigame: player 2 walks from %d,%d to card %d at vblank %u", x, z, to + 1, hwVSyncCount());
            }
        }
    }
    for (i = 0; i < 4; i++) {
        if (z > CARDS_NEAR_Z && z < CARDS_FAR_Z && x > cardX[i] - CARDS_REACH && x < cardX[i] + CARDS_REACH) {
            at = i;
        }
    }
    for (i = 0; i < 2; i++) {
        if (!(pad & pile[i])) {
            pressFree[i] = 1;
        } else if (pressFree[i]) {
            pressFree[i] = 0;
            pressAsks[i] = CARDS_PRESS_FRAMES;
        }
    }
    for (i = 1; i >= 0; i--) { /* the right pile first, as player 1's reader */
        if (pressAsks[i] == 0) {
            continue;
        }
        pressAsks[i]--;
        if (at >= 0 && getVariable(CARDS_OPPONENT_BUSY + at * 2) == 0 &&
            runRoutine(CARDS_OPPONENT_CARDS + at, routine[i], 1)) {
            setVar(CARDS_OPPONENT_BUSY + at * 2, 1);
            pressAsks[i] = 0;
            pcArenaLog("minigame: player 2 plays card %d to the %s pile at vblank %u", at + 1, i ? "right" : "left",
                       hwVSyncCount());
        }
    }
}

/* The player held as a script's START_CINEMATIC holds him: no walk, no jump,
 * no talk started, no menu, the camera kept. */
static void lockPlayer(void) {
    fieldRandomBattleVar = -1;
    fieldSceneState.m158_op99Var7 |= PLAYER_LOCKED;
    g_menuDisabled[0] = 1;
    g_menuDisabled[1] = 1;
}

/* An actor put at a place, as a script's SET_POS puts its own. */
static void placeActor(s32 actor, s32 x, s32 z) {
    sFieldScriptEntity* keptActor = pCurrentFieldScriptActor;
    s32 keptId = currentFieldActorId;

    currentFieldActorId = actor;
    pCurrentFieldScriptActor = fieldSceneState.m290_actorArray[actor].m4C_scriptEntity;
    setCurrentActor2DPosition(x, z);
    pCurrentFieldScriptActor->m4_flags &= ~0x200000;
    pCurrentFieldScriptActor->m0_fieldScriptFlags &= ~0x10000;
    pCurrentFieldScriptActor = keptActor;
    currentFieldActorId = keptId;
}

/* The two players' notice while a throw is chosen: who has chosen, never what.
 *   Player 1 ready   Player 2 ...
 * (JP: 1P READY   2P ..., the narrow font's letters.) */
static void buildThrowText(void) {
#if VERSION_JP
    static const char* const words[4] = {"1P", "2P", "...  ", "READY"};
#else
    static const char* const words[4] = {"Player 1", "Player 2", "...  ", "ready"};
#endif
    char line[40];
    s32 n = 0;
    s32 p;
    s32 i;

    for (p = 0; p < 2; p++) {
        const char* state = words[2 + (rpsPick[p] >= 0)];

        for (i = 0; i < 3 * p; i++) {
            line[n++] = ' ';
        }
        for (i = 0; words[p][i] != 0; i++) {
            line[n++] = words[p][i];
        }
        line[n++] = ' ';
        for (i = 0; state[i] != 0; i++) {
            line[n++] = state[i];
        }
    }
    line[n] = 0;
    pcArenaPromptWord(text, (s32)sizeof(text), line);
    rpsShown = (rpsPick[0] >= 0) | (rpsPick[1] >= 0) << 1;
    noticeChars = n;
}

/* Two players, each frame of a talk: the throw both choose unseen (the story
 * above). */
static void rpsThrowTick(sFieldScriptEntity* husband) {
    static const u16 pads[3] = RPS_PADS;
    static const char* const names[3] = {"rock", "scissors", "paper"};
    s32 choice = matchChoice(); /* the throw's */
    s32 held;
    s32 pressed;
    s32 p;
    s32 i;

    for (i = 0; i < 3; i++) {
        setVar(RPS_REPEATS + i * 2, 0); /* no answer to a throw repeated: the husband is a player */
    }
    if (choice < 0) {
        if (rpsThrow) {
            rpsThrow = 0;
            closeNotice();
        }
        return;
    }
    if (!rpsThrow) {
        /* the choice is up: a button held from before it is no throw */
        rpsThrow = 1;
        for (p = 0; p < 2; p++) {
            rpsPick[p] = -1;
            rpsHeld[p] = (u16)pcPadHeldRemappedPort(p);
        }
        if (findFreeDialogWindow() == 0) {
            buildThrowText();
            openWindow(noticeChars, 1, RPS_NOTICE_Y);
            notice = 1;
        }
    }
    for (p = 0; p < 2; p++) {
        held = pcPadHeldRemappedPort(p);
        pressed = held & ~rpsHeld[p];
        rpsHeld[p] = (u16)held;
        for (i = 0; i < 3 && rpsPick[p] < 0; i++) {
            if (pressed & pads[i]) {
                rpsPick[p] = i;
                pcArenaLog("minigame: player %d throws %s at vblank %u", p + 1, names[i], hwVSyncCount());
            }
        }
    }
    /* what the script reads once the window has closed: player 1's line (none: "You were late!"), and the
     * husband's throw: player 2's, or one player 1's beats while player 2 has chosen nothing */
    if (rpsPick[0] >= 0) {
        husband->m81_selectedMultichoiceLine = RPS_THROW_LINE + rpsPick[0];
    }
    if (rpsPick[1] >= 0) {
        setVar(RPS_THROW, rpsPick[1]);
    } else if (rpsPick[0] >= 0) {
        setVar(RPS_THROW, (rpsPick[0] + 1) % 3);
    }
    if (notice) {
        gDialogWindows[window].m40A_waitIconDelay = 0x40; /* (no press closes this window: no wait icon) */
        if (rpsShown != ((rpsPick[0] >= 0) | (rpsPick[1] >= 0) << 1) && printed()) {
            buildThrowText();
            printAgain();
        }
    }
    if (rpsPick[0] >= 0 && rpsPick[1] >= 0) {
        /* both are in: the window closes as player 1's confirm closes it (addDialogWindowsToOT) */
        gDialogWindows[choice].m37C_cursor.m0_state = -1;
        addDialogWindowsToOTSub1(&gDialogWindows[choice].m18_text);
    }
}

/* Rock-paper-scissors, each frame of a match (the story above). */
static void rpsTick(void) {
    sFieldScriptEntity* husband;
    s32 moved;
    s32 winner;
    s32 asked;

    if ((fieldMapNumber & 0xFFF) != RPS_FIELD || g_totalActors <= RPS_HUSBAND) {
        return;
    }
    husband = fieldSceneState.m290_actorArray[RPS_HUSBAND].m4C_scriptEntity;
    husband->m0_fieldScriptFlags |= NO_TALK;
    fieldSceneState.m290_actorArray[RPS_WIFE].m4C_scriptEntity->m0_fieldScriptFlags |= NO_TALK;
    if (!rpsPlaced) {
        placeActor(RPS_PLAYER, RPS_PLAYER_X, RPS_PLAYER_Z);
        rpsPlaced = 1;
    }
    if (rps == 0) {
        pKernelGameState->m1924_gold = RPS_GOLD;
        if (runRoutine(RPS_HUSBAND, RPS_TALK, RPS_TALK_PRIORITY)) {
            rps = 1;
        }
        return;
    }
    if (rps == 2) {
        gDialogWindows[window].m40A_waitIconDelay = 0x40; /* (no press closes this window: no wait icon) */
        if (--rpsFrames <= 0) {
            closeNotice();
            rps = 0;
        }
        return;
    }
    if (isScriptAlreadyRunning(husband, RPS_TALK) == -1) {
        if (twoPlayers()) {
            rpsThrowTick(husband);
        }
        return; /* the talk goes on */
    }
    /* the talk ended (its ENABLE_PLAYER_CONTROLS): the player stays put until the next, or for the prompt */
    lockPlayer();
    moved = pKernelGameState->m1924_gold - RPS_GOLD;
    asked = pcMinigameEndAsked();
    if (moved == 0 && asked == 0) {
        matchOver(RESULT_NONE); /* "No thanks!" */
        return;
    }
    if (twoPlayers() && moved == -RPS_LATE && rpsPick[1] < 0 && asked == 0) {
        pcArenaLog("minigame: neither player threw, at vblank %u", hwVSyncCount());
        rps = 0; /* nothing to count: the next talk */
        return;
    }
    winner = moved < 0; /* 0 player 1, 1 the opponent (a late choice too) */
    score[winner]++;
    pcArenaLog("minigame: throw %d to %s (%dG), score %d-%d, at vblank %u", score[0] + score[1],
               winner ? twoPlayers() ? "player 2" : "the opponent" : "player 1", moved, score[0], score[1],
               hwVSyncCount());
    if (asked != 0) {
        /* XG_MINIGAME_END: the match as if this throw had been its last (a draw is no end of this game: player 1's) */
        winner = asked == RESULT_OPPONENT;
        score[winner] = MINIGAME_RPS_WINS;
    }
    if (score[winner] >= MINIGAME_RPS_WINS) {
        matchOver(winner ? RESULT_OPPONENT : RESULT_PLAYER1);
        return;
    }
    rps = 2;
    rpsFrames = RPS_SCORE_FRAMES;
    if (!openScore()) {
        rpsFrames = 0; /* (no free window: the next talk at once) */
    }
}

/* The arm's step in its swing of 29, from its script's counters: 14, 28 and
 * 29 are the middle; 0 before it has moved. */
static s32 metroArm(void) {
    s32 out = getVariable(METRO_OUT);
    s32 out2 = getVariable(METRO_OUT2);

    if (out == 0 && out2 == 0) {
        return getVariable(METRO_BACK2) == 7 ? 29 : 0;
    }
    return out2 == 0 ? out + getVariable(METRO_BACK) : 14 + out2 + getVariable(METRO_BACK2);
}

/* The last stop's outcome, once its talk has counted it. */
static void metroLog(void) {
    s32 run = getVariable(METRO_RUN) & 0xFFFF;

    if (metroLogged == metroStops) {
        return;
    }
    metroLogged = metroStops;
    pcArenaLog("minigame: stop %d: %s, the arm at step %d, run %d, longest %d", metroStops, run != 0 ? "a hit" : "a miss",
               metroStopped, run, getVariable(METRO_BEST) & 0xFFFF);
}

/* The two players' notice under the bank's question: the stops in the middle
 * each has made, and whose stop is next, with its number of the match's:
 *   Player 1  1 - 0  Player 2
 *   Next: Player 2  3/5
 * (JP: 1P  1 - 0  2P, NEXT 2P  3/5.) After the last stop (next -1) the first
 * line alone. */
static void openTurn(s32 next) {
#if VERSION_JP
    static const char* const words[2] = {"NEXT 1P  ", "NEXT 2P  "};
#else
    static const char* const words[2] = {"Next: Player 1  ", "Next: Player 2  "};
#endif
    char line[32];
    s32 chars;
    s32 n;
    s32 m = 0;
    s32 i;

    if (findFreeDialogWindow() != 0) {
        return; /* (no free window: the presses answer all the same) */
    }
    chars = scoreLine(line);
    n = pcArenaPromptWord(text, (s32)sizeof(text), line);
    if (next >= 0) {
        for (i = 0; words[next][i] != 0; i++) {
            line[m++] = words[next][i];
        }
        line[m++] = '0' + metroTaken[next] + 1; /* (one digit each: MINIGAME_METRONOME_STOPS) */
        line[m++] = '/';
        line[m++] = '0' + MINIGAME_METRONOME_STOPS;
        line[m] = 0;
        text[n++] = 1; /* a new line */
        pcArenaPromptWord(text + n, (s32)sizeof(text) - n, line);
    }
    openWindow(next >= 0 ? chars : chars + 2, next >= 0 ? 2 : 1, METRO_NOTICE_Y); /* (room for the wait icon after the line) */
    notice = 1;
}

/* Two players, each frame the bank asks whether to go on after a stop (the
 * story above): the stop is counted for the player whose turn it was, the
 * notice opens under the question, and a press answers it: the next player's
 * "Once more", or after the last stop either player's "Stop already!".
 * `confirm`: each pad's new confirm press this frame. */
static void metroTurns(sFieldScriptEntity* bank, const s32* confirm) {
    static const u16 vars[3] = {METRO_RUN, METRO_BEST, METRO_PAID};
    s32 choice = matchChoice(); /* the bank's question */
    s32 next = !metroTurn;
    s32 i;

    if (choice < 0) {
        return;
    }
    if (metroCounted != metroStops) {
        /* the stop's talk has counted it: the script's counters are this player's */
        metroCounted = metroStops;
        metroTaken[metroTurn]++;
        for (i = 0; i < 3; i++) {
            metroKept[metroTurn][i] = getVariable(vars[i]) & 0xFFFF;
        }
        score[metroTurn] += metroKept[metroTurn][0] != 0; /* a run: the stop was in the middle */
        metroLog();
        pcArenaLog("minigame: player %d's stop %d of %d, in the middle %d-%d, at vblank %u", metroTurn + 1,
                   metroTaken[metroTurn], MINIGAME_METRONOME_STOPS, score[0], score[1], hwVSyncCount());
        metroLast = metroTaken[0] + metroTaken[1] >= 2 * MINIGAME_METRONOME_STOPS;
        metroAsks = 0;
        openTurn(metroLast ? -1 : next);
        return;
    }
    if (++metroAsks <= METRO_ASK_FRAMES || !(metroLast ? confirm[0] | confirm[1] : confirm[next])) {
        return;
    }
    /* the answer, as a confirm on its line gives it (addDialogWindowsToOT) */
    bank->m81_selectedMultichoiceLine = metroLast ? METRO_ASKS : METRO_ONCE_MORE;
    gDialogWindows[choice].m37C_cursor.m0_state = -1;
    addDialogWindowsToOTSub1(&gDialogWindows[choice].m18_text);
    closeNotice();
    padButtonForDialogs &= ~PAD_CONFIRM; /* (the press is used) */
    if (!metroLast) {
        metroTurn = next;
        for (i = 0; i < 3; i++) {
            setVar(vars[i], metroKept[next][i]);
        }
        pcArenaLog("minigame: player %d's turn, at vblank %u", next + 1, hwVSyncCount());
    }
}

/* The metronome, each frame of a match (the story above). */
static void metronomeTick(void) {
    sFieldScriptEntity* bank;
    sFieldScriptEntity* player;
    s32 two = twoPlayers();
    s32 confirm[2] = {0, 0};
    s32 swings;
    s32 running;
    s32 asked = 0;
    s32 r;
    s32 i;

    if ((fieldMapNumber & 0xFFF) != METRO_FIELD || g_totalActors <= METRO_BANK) {
        return;
    }
    bank = fieldSceneState.m290_actorArray[METRO_BANK].m4C_scriptEntity;
    for (i = 0; i < g_totalActors; i++) {
        if (i != METRO_BANK) {
            fieldSceneState.m290_actorArray[i].m4C_scriptEntity->m0_fieldScriptFlags |= NO_TALK;
        }
    }
    /* the player stays at the bank: no walk, no jump, no Gear, no menu, no map */
    padButtonForScripts &= ~(PAD_WALK | PAD_JUMP | PAD_GEARS);
    padButtonForDialogs &= ~PAD_JUMP;
    g_padButtonForField &= ~(PAD_MENU | PAD_MAP);
    if (two) {
        /* the confirm is the player's whose turn it is: the stop, and the pages of what the bank says to it */
        confirm[0] = padButtonForDialogs & PAD_CONFIRM;
        confirm[1] = padButtonForDialogs2 & PAD_CONFIRM;
        padButtonForDialogs = (padButtonForDialogs & ~PAD_CONFIRM) | confirm[metroTurn];
    }
    if (!metro) {
        if (!runRoutine(METRO_BANK, METRO_TALK, RPS_TALK_PRIORITY)) {
            return;
        }
        metro = 1;
        /* in front of the bank, facing it (the angle a press at it is tested by: startScriptsForCollisions) */
        placeActor(g_playerControlledActor, METRO_X, METRO_Z);
        player = fieldSceneState.m290_actorArray[g_playerControlledActor].m4C_scriptEntity;
        player->m104_rotation = player->m106_currentRotation =
            -ratan2(FP_INT(bank->m20_position.vz) - METRO_Z, FP_INT(bank->m20_position.vx) - METRO_X) & 0xFFF;
        return;
    }
    swings = getVariable(METRO_SWINGS) == 1;
    running = isScriptAlreadyRunning(bank, METRO_TALK) == -1;
    if (swings && !metroSwings) {
        metroLog(); /* "Once more" */
        pcArenaLog("minigame: the arm swings from step %d, at vblank %u", metroArm(), hwVSyncCount());
    } else if (!swings && metroSwings) {
        /* the stop's talk has stopped the arm and tested it */
        metroStops++;
        metroStopped = metroArm();
    }
    metroSwings = swings;
    if (swings && !running) {
        metroWaits = 1; /* the bank waits for a press */
    } else if (swings && metroWaits) {
        /* a press at the bank started its talk in the frame before: the arm as that press found it */
        metroWaits = 0;
        pcArenaLog("minigame: stop %d pressed with the arm at step %d, at vblank %u", metroStops + 1, metroArm(),
                   hwVSyncCount());
    }
    if (two && running) {
        metroTurns(bank, confirm);
    }
    if (running || (swings && (asked = pcMinigameEndAsked()) == 0)) {
        return;
    }
    /* no talk and the arm at rest: "Forget it" or "Stop already!" (or the harness's end) */
    metroLog();
    lockPlayer();
    if (!two) {
        pcArenaLog("minigame: %d stops, longest run %d", metroStops, getVariable(METRO_BEST) & 0xFFFF);
        matchOver(metroStops != 0 ? RESULT_PLAYER1 : RESULT_NONE);
        return;
    }
    r = score[0] > score[1] ? RESULT_PLAYER1 : score[1] > score[0] ? RESULT_OPPONENT : RESULT_DRAW;
    pcArenaLog("minigame: %d stops, in the middle %d-%d", metroStops, score[0], score[1]);
    matchOver(asked != 0 ? asked : metroStops != 0 ? r : RESULT_NONE);
}

/* A barker of the fair asks the level (`choice`, its window): the match's,
 * shown a moment with the cursor on it, then taken as a confirm there takes
 * it. `first`: the choice's first line (Easy; Hard is the next). */
static void fairLevel(s32 choice, s32 first) {
    s32 terms = 0;
    s32 level;

    if (choice < 0) {
        fairAsks = 0;
        return;
    }
    pcMinigameMatch(&terms);
    level = MINIGAME_TERMS_OPPONENT(terms);
    gDialogWindows[choice].m37C_cursor.m6_currentMultiChoiceSelection = level;
    if (++fairAsks <= FAIR_ASK_FRAMES) {
        return;
    }
    fieldSceneState.m290_actorArray[gDialogWindows[choice].m416_fieldActorId].m4C_scriptEntity->m81_selectedMultichoiceLine =
        first + level;
    gDialogWindows[choice].m37C_cursor.m0_state = -1;
    addDialogWindowsToOTSub1(&gDialogWindows[choice].m18_text);
    pcArenaLog("minigame: level %s, at vblank %u", level ? "Hard" : "Easy", hwVSyncCount());
}

/* A fair game for two: the party's second member's actor, player 2's. -1: no such match, or no such actor. */
static s32 secondWalker(void) {
    s32 terms = 0;
    s32 second = partyFieldActorIds[1];
    s32 game = pcMinigameMatch(&terms);

    if ((game != MINIGAME_POP && game != MINIGAME_BALLOONS) || !MINIGAME_TERMS_TWO_PLAYERS(terms) ||
        (fieldMapNumber & 0xFFF) != (game == MINIGAME_POP ? POP_FIELD : BALLOONS_FIELD) || second < 0 ||
        second >= g_totalActors) {
        return -1;
    }
    return second;
}

/* Whose Balloons for two: an actor of the children's threes (0: a child, 1: its balloon, 2: the shadow), by
 * its place among them. -1: another actor, or no such match. */
static s32 balloonsActor(s32 actor, s32* kind) {
    if (pcMinigameMatch(NULL) != MINIGAME_BALLOONS || secondWalker() < 0 || actor < BALLOONS_CHILDREN ||
        actor >= BALLOONS_CHILDREN + 3 * BALLOONS_TRIPLES) {
        return -1;
    }
    *kind = (actor - BALLOONS_CHILDREN) % 3;
    return actor - BALLOONS_CHILDREN;
}

int pcMinigameSecondPlayer(const void* actor, int* held, int* pressed) {
    s32 second = secondWalker();

    if (second < 0 || actor != fieldSceneState.m290_actorArray[second].m4C_scriptEntity) {
        return 0;
    }
    *held = over == 0 ? padButtonForScriptsPad1 : 0;
    *pressed = over == 0 ? padButtonForDialogs2 : 0;
    return 1;
}

int pcMinigameSecondPlayerRuns(const void* actor) {
    s32 second = secondWalker();
    s32 held;

    if (second < 0 || over != 0 || actor != fieldSceneState.m290_actorArray[second].m4C_scriptEntity ||
        playerCanRun != 1) {
        return 0;
    }
    held = (padButtonForScriptsPad1 & PAD_RUN) != 0;
    return pcGameplayAutoRun() ? !held : held; /* (the setting, as player 1's run reads it: autorun.c) */
}

/* The engine's pass that starts what the leader touches or talks to, again for player 2's actor. What a
 * model's own shape decides (a balloon is one) the leader's move check leaves as a flag on that actor, for
 * the leader's place; so the same test is made here for player 2's place (the model's surface under it, and
 * the two heights overlapping), the flags stand as that test leaves them for this pass, and the leader's
 * are back after it. */
void pcMinigameSecondPlayerTouches(void) {
    u32 ran[256]; /* (the field's actors: fewer) */
    s32 second = secondWalker();
    sFieldScriptEntity* walker;
    VECTOR normal;
    s32 latch;
    s32 x;
    s32 z;
    s32 feet;
    s32 head;
    s32 y;
    u16 presses;
    s32 i;

    if (second < 0 || over != 0 || g_totalActors > (s32)(sizeof ran / sizeof ran[0])) {
        return;
    }
    walker = fieldSceneState.m290_actorArray[second].m4C_scriptEntity;
    x = FP_INT(walker->m20_position.vx);
    z = FP_INT(walker->m20_position.vz);
    feet = FP_INT(walker->m20_position.vy);
    head = feet - (u16)walker->m18_boundingVolume[1];
    for (i = 0; i < g_totalActors; i++) {
        sFieldScriptEntity* e = fieldSceneState.m290_actorArray[i].m4C_scriptEntity;

        ran[i] = e->m4_flags & 0x100;
        e->m4_flags &= ~0x100;
        if (i != second && (e->m4_flags & 0x80) && !(e->m0_fieldScriptFlags & 1) &&
            CheckCollisionWithMesh(i, fieldSceneState.m290_actorArray[i].m0_model->m4_pModelBlock, x, z, &y, &normal) == 0 &&
            y + (u16)e->m18_boundingVolume[1] >= head && feet >= y) {
            e->m4_flags |= 0x100;
        }
    }
    latch = startScriptsForCollisionsVar0; /* (the leader's: a touch's first frame) */
    presses = padButtonForDialogs;
    padButtonForDialogs = padButtonForDialogs2;
    startScriptsForCollisions(second, &fieldSceneState.m290_actorArray[second], walker);
    padButtonForDialogs = presses;
    startScriptsForCollisionsVar0 = latch;
    for (i = 0; i < g_totalActors; i++) {
        sFieldScriptEntity* e = fieldSceneState.m290_actorArray[i].m4C_scriptEntity;

        e->m4_flags = (e->m4_flags & ~0x100) | ran[i];
    }
}

int pcMinigameTouched(int by, int actor, int routine) {
    s32 second = secondWalker();
    sFieldScriptEntity* balloon;
    s32 player;
    s32 points;
    s32 kind;
    s32 at;
    s32 j;

    at = balloonsActor(actor, &kind);
    if (at >= 0) {
        /* Whose Balloons: whose talk a child's is, whose catch a balloon's (its talk and its touch are one
         * routine in two of the actor's places: with either started, the balloon is caught) */
        balloon = fieldSceneState.m290_actorArray[actor].m4C_scriptEntity;
        for (j = 0; kind == 1 && j < 8; j++) {
            if (balloon->m8C_scriptSlots[j].m3_scriptIndex == 2 || balloon->m8C_scriptSlots[j].m3_scriptIndex == 3) {
                return 0;
            }
        }
        if (kind == 1 || (kind == 0 && routine == 2)) {
            fairBy[at] = by == second;
        }
        return 1;
    }
    if (second < 0 || pcMinigameMatch(NULL) != MINIGAME_POP || actor < POP_BALLOONS ||
        actor >= POP_BALLOONS + POP_BALLOON_COUNT) {
        return 1;
    }
    /* a balloon's talk and touch are one routine in two of the actor's places: with either started, the
     * balloon is popped (the script's own "no second touch" is set once the routine runs, a frame on) */
    balloon = fieldSceneState.m290_actorArray[actor].m4C_scriptEntity;
    for (j = 0; j < 8; j++) {
        if (balloon->m8C_scriptSlots[j].m3_scriptIndex == 2 || balloon->m8C_scriptSlots[j].m3_scriptIndex == 3) {
            return 0;
        }
    }
    player = by == second;
    actor -= POP_BALLOONS;
    points = getVariable(POP_DRAWS + 2 * actor) == 0 ? -100 : actor < 16 ? 10 : actor < 23 ? 20 : actor < 27 ? 40 : 80;
    fairPoints[player] += points;
    pcArenaLog("minigame: player %d popped balloon %d: %+d, %d - %d, at vblank %u", player + 1, actor + POP_BALLOONS,
               points, fairPoints[0], fairPoints[1], hwVSyncCount());
    return 1;
}

/* Whose Balloons for two, around an actor's turn of the frame's script pass (`runs`: 1 before it, 0 after).
 * Before a turn that runs a routine of player 2's (a child's talk, a balloon's catch and its way after its
 * holder), player 2's own variables go into the script's and player 2's place into the leader's; after it
 * they are kept again and the script's are back. What a turn changed is counted for the player whose
 * variables it ran with: the balloon held, and a balloon given back (the script counts those in one
 * variable, a child's talk alone adding to it). */
void pcMinigameScriptRun(int actor, int runs) {
    sFieldScriptEntity* e;
    sFieldScriptEntity* walker;
    s32 second;
    s32 kind;
    s32 held;
    s32 returned;
    s32 routine;
    s32 at;
    s32 i;

    at = balloonsActor(actor, &kind);
    if (at < 0) {
        return;
    }
    if (runs) {
        e = fieldSceneState.m290_actorArray[actor].m4C_scriptEntity;
        routine = e->m8C_scriptSlots[e->mCE_currentScriptSlot].m3_scriptIndex;
        fairSwapped = 0;
        if (!fairBy[at] || !((kind == 0 && routine == 2) || (kind == 1 && (routine == 2 || routine == 3)))) {
            return;
        }
        second = secondWalker();
        walker = fieldSceneState.m290_actorArray[second].m4C_scriptEntity;
        for (i = 0; i < BALLOONS_OWN; i++) {
            s32 var = i == 0 ? BALLOONS_HELD : BALLOONS_FOLLOW + 2 * (i - 1);

            fairKept[i] = (s16)getVariable(var);
            setVar(var, fairOwn[i]);
        }
        for (i = 0; i < 3; i++) {
            fairPlace[i] = (s16)getVariable(LEADER_PLACE + 2 * i);
        }
        setVar(LEADER_PLACE, FP_INT(walker->m20_position.vx));
        setVar(LEADER_PLACE + 2, FP_INT(walker->m20_position.vz));
        setVar(LEADER_PLACE + 4, FP_INT(walker->m20_position.vy));
        fairSwapped = 1;
        return;
    }
    held = getVariable(BALLOONS_HELD) & 0xFFFF;
    returned = getVariable(BALLOONS_RETURNED) & 0xFFFF;
    if (held != fairHolding[fairSwapped]) {
        if (held != 0) {
            pcArenaLog("minigame: player %d caught balloon %d, at vblank %u", fairSwapped + 1, held, hwVSyncCount());
        }
        fairHolding[fairSwapped] = held;
    }
    if (returned > fairReturned) {
        fairPoints[fairSwapped] += returned - fairReturned;
        pcArenaLog("minigame: player %d returned a balloon: %d - %d, at vblank %u", fairSwapped + 1, fairPoints[0],
                   fairPoints[1], hwVSyncCount());
    }
    fairReturned = returned;
    if (fairSwapped) {
        for (i = 0; i < BALLOONS_OWN; i++) {
            s32 var = i == 0 ? BALLOONS_HELD : BALLOONS_FOLLOW + 2 * (i - 1);

            fairOwn[i] = (s16)getVariable(var);
            setVar(var, fairKept[i]);
        }
        for (i = 0; i < 3; i++) {
            setVar(LEADER_PLACE + 2 * i, fairPlace[i]);
        }
        fairSwapped = 0;
    }
}

int pcMinigameSecondConfirm(void) {
    return pcMinigameMatch(NULL) == MINIGAME_BALLOONS && secondWalker() >= 0 && over == 0 &&
           (padButtonForDialogs2 & PAD_CONFIRM) != 0;
}

/* Merry Go Pop, each frame of a match (the story above). */
static void popTick(void) {
    s32 now;

    if ((fieldMapNumber & 0xFFF) != POP_FIELD || g_totalActors <= POP_BARKER) {
        return;
    }
    fairLevel(matchChoice(), POP_LEVEL_LINE);
    now = (s16)getVariable(POP_SCORE);
    if (now != fairScore) {
        pcArenaLog("minigame: a balloon popped: %+d, score %d, at vblank %u", now - fairScore, now, hwVSyncCount());
        fairScore = now;
    }
    if (pcMinigameEndAsked() != 0) {
        /* XG_MINIGAME_END: the time is up at the game's next test of it */
        setVar(POP_TIMER, POP_TIME);
        pcArenaLog("minigame: the time is up, at vblank %u", hwVSyncCount());
    }
}

/* Whose Balloons, each frame of a match (the story above). */
static void balloonsTick(void) {
    s32 held;
    s32 returned;

    if ((fieldMapNumber & 0xFFF) != BALLOONS_FIELD || g_totalActors <= BALLOONS_BARKER) {
        return;
    }
    fairLevel(matchChoice(), BALLOONS_LEVEL_LINE);
    held = getVariable(BALLOONS_HELD) & 0xFFFF;
    returned = getVariable(BALLOONS_RETURNED) & 0xFFFF;
    if (held != fairHeld && held != 0 && !twoPlayers()) { /* (two players: pcMinigameScriptRun says whose) */
        pcArenaLog("minigame: balloon %d caught, at vblank %u", held, hwVSyncCount());
    }
    fairHeld = held;
    if (returned != fairScore) {
        pcArenaLog("minigame: a balloon returned: %d, at vblank %u", returned, hwVSyncCount());
        fairScore = returned;
    }
    if (getVariable(BALLOONS_PRIZE) == 0) {
        /* no prize chosen yet: the variable still counts bingos */
        s32 bingos = getVariable(BALLOONS_BINGOS) & 0xFFFF;

        if (bingos != fairBingos) {
            pcArenaLog("minigame: bingo: %d, at vblank %u", bingos, hwVSyncCount());
            fairBingos = bingos;
        }
    }
    if (pcMinigameEndAsked() != 0) {
        setVar(BALLOONS_TIMER, BALLOONS_TIME);
        pcArenaLog("minigame: the time is up, at vblank %u", hwVSyncCount());
    }
}

void pcMinigameFieldTick(void) {
    s32 game;
    s32 sound;
    s32 d;

    if (over == 0) {
        game = pcMinigameMatch(NULL);
        if (game == MINIGAME_CARDS) {
            if (twoPlayers()) {
                cardsPlayer2();
            }
            endAsked();
        } else if (game == MINIGAME_RPS) {
            rpsTick();
        } else if (game == MINIGAME_METRONOME) {
            metronomeTick();
        } else if (game == MINIGAME_POP) {
            popTick();
        } else if (game == MINIGAME_BALLOONS) {
            balloonsTick();
        }
        return;
    }
    if (over == 1) {
        if (!openPrompt()) {
            return;
        }
        over = 2;
    }
    gDialogWindows[window].m40A_waitIconDelay = 0x40; /* the wait icon's delay never runs out: no press closes this window */
    promptUpdate();
    d = pcArenaPromptStep(&sound); /* (the field's own choices make no sound either) */
    if (d == PC_PROMPT_REMATCH) {
        pcArenaMatchRematch();
        softReboot();
    } else if (d == PC_PROMPT_LEAVE) {
        pcArenaMatchLeave(); /* the game is taken back at a vblank: the field draws on until then */
    }
}
