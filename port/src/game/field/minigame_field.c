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
 * The card table's looks: the match's terms name who sits at each side, one
 * of the eleven characters or of the table's five card players. The field
 * has an actor for every character (1 to 11, a sprite only for those in the
 * party), the dealer (12) and the opponent (13), whose init takes one of the
 * field's five models by the opponent's number. cardsLooks, once the field
 * is up:
 *   - a character across the table: the match's start put them in the party
 *     beside the near side's (system/minigame.c), so the game has loaded
 *     their sprites, and the opponent's actor takes them as the game's own
 *     op for a party member on another actor does (FE 21). The script's
 *     count of the party is made one: it asks nobody "Who will play?";
 *   - a card player across who is not the opponent's own number: that
 *     model, as the opponent's init takes it;
 *   - a card player on the near side: the model on the leader's actor, which
 *     the player walks. The script runs a character about the table by that
 *     character's run animation (routine 9, while a direction is held),
 *     whose own speed is the pace. A model has a stand and a walk (the
 *     fourth has nothing else), so the walk shows in the run's place, as
 *     when the game's COM takes a model about, at the run's speed: that
 *     speed is the same for every character, and the pace differs by the
 *     time scale the script gives each, so the leader is Fei then and the
 *     five move at his. The end's poses (routines 5 and 6) are animations a
 *     model has not: they end where they start.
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
 * The metronome for two players: one turn each at the same arm, player 1's
 * first. A turn lasts until its first stop outside the middle, and the
 * longer run of stops in the middle wins. The stop stays the game's own for
 * both: the press that starts the bank's talk is the dialogue's confirm in
 * the frame's pad word, so on player 2's turn that word carries the second
 * pad's confirm in place of the first's (the game reads both pads into the
 * same words), and the script finds, tests and pays player 2's stop as it
 * does player 1's; the pages of what the bank then says turn on the same
 * press. The script counts one run (variable 0x20A), its longest (0x208)
 * and what it has paid (0x206), and its messages go by the run, so each
 * player has their own three, put into the variables when their turn begins
 * (metroTurns): "5 in a row!" is that player's five. After a stop the bank
 * asks whether to go on, and in a match that is not one player's to say: a
 * window of the port's opens under the question and takes its cursor and its
 * presses, as on rock-paper-scissors' choice of a throw, with each player's
 * run and whose stop is next, and that player's confirm answers "Once more"
 * as a confirm on that line does: the arm swings on from where it stopped.
 * After a stop in the middle the next stop is the same player's; after
 * player 1's miss it is player 2's; after player 2's miss either player's
 * press answers "Stop already!", which ends the talk and the match.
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
 *
 * Seats (the terms' bits 5 and 6): a side of a match can be the port's COM's,
 * as a side of a versus battle can. A COM plays through the frame's pad
 * words, the ones its side's controller fills (comPlay, before the scripts
 * and everything above read them: the first side's held, pressed and field
 * words, the second pad's two), so it does what a player's buttons do and
 * nothing else; a controller on a COM's side is not read. What it draws
 * comes from a generator of its own, seeded from the field's variables (and
 * off line the vblank), so an online session's two games draw alike. Its
 * level is the versus battles' (pcComLevel). The end's prompt is then one
 * player's (pcArenaPromptBegin's solo), and the windows name a COM's side
 * "COM" ("COM 1" and "COM 2" where it plays both).
 *   - Rock-paper-scissors, the first side: a confirm now and then takes the
 *     husband's lines, and the throw is drawn while the choice is up, as a
 *     player's direction gives one (against the game's own husband with no
 *     notice: there is nobody to hide it from).
 *   - The metronome, either side: on its turn a confirm now and then turns
 *     the bank's pages and answers the notice; while the arm swings it waits
 *     a moment, then presses where the stop it drew will be found: in the
 *     middle for a hit (by the level: 30, 55 or 80 stops of a hundred), else
 *     a step or more off.
 *   - The card game, the first side (cardsCom): a confirm now and then takes
 *     "Start!" and "One-two". In play it chooses as the game's own COM
 *     across the table does (the opponent's routine 1): a draw of a range
 *     decides between a blind try (a place and a pile, whatever lies there),
 *     a wait, and a look at the cards, which is the rest of the range and so
 *     the skill: a card that goes on a pile (the nearest), else an empty
 *     place to draw at. The range is the level's (32, 128 or 1280: the
 *     game's five have 32 to 32767). What it chose it does with player 1's
 *     buttons: a direction until the character stands at the place (with
 *     the run button at the highest level), then the pile's button, and a
 *     rest before the next. A card it meant is looked at again once there:
 *     the piles may have changed on the way. The far side stays the game's
 *     own COM, or player 2.
 *   - Merry Go Pop, either side (popCom): it goes for a balloon in flight
 *     that a jump from the floor will still reach when it gets there (each
 *     balloon's climb is watched), never a white one: the nearest, and at
 *     the highest level the one that scores most for its distance. It walks
 *     by the pad's eight directions (comSteer: each as the "update
 *     character" op turns it by the camera), running, round the ring's lane
 *     to a balloon further round and then straight at it, and jumps under
 *     one above its head. From the middle level up it keeps clear of the
 *     white ones on its way, and leaves a balloon with a white one beside
 *     it; the lowest runs into them. After a balloon it rests (by the
 *     level); one it has not reached in a while it gives up. A confirm
 *     turns the barker's pages while a window is up.
 *   - Whose Balloons, either side (balloonsCom): with no balloon it goes for
 *     the nearest one let go that the other side does not hold and whose
 *     child is on the floor, the same way, and comes down from the jump
 *     beside that child; holding one it walks to that balloon's child (by
 *     the script's numbers), stops in the talk's reach turned towards
 *     the child, and talks with a confirm. The lowest
 *     level walks, and takes one balloon in three to another child first,
 *     who says it is not theirs; the others run, the middle one with a
 *     short rest after a catch.
 *   A fair game's COM that comes down on an actor (the engine takes one for
 *   floor) jumps off it: nobody talks to the one they stand on.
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
#define CARDS_PARTY_SECOND 0x40  /* the party's second member, as the script counts the party (255: none) */
#define CARDS_LOST 5             /* a character's routines at the game's end: the loser's pose, */
#define CARDS_WON 6              /* the winner's (an animation of that character's own), */
#define CARDS_NOTHING 2          /* and one that does nothing (its talk) */
#define CARDS_LARGE 4            /* the card player the script draws larger (its fifth) */
#define CARDS_RUN 2              /* the animation the script plays on a character while a direction is held, */
#define CARDS_WALK 1             /* a model's walk, */
#define CARDS_RUN_SPEED 0x100000 /* and the sprite speed every character's run sets at the table (measured: all eleven) */
#define CARDS_PILES 0x414        /* the piles' top cards: the left's, and two words on the right's (-1: none yet) */
#define CARDS_PLACES 0x422       /* the near side's four places, left to right: the card at each (-1: none), */
#define CARDS_PLACE_BUSY 0x43C   /* whether that card is on its way (a word a place), */
#define CARDS_STOCK 0x430        /* the cards that side has yet to draw, */
#define CARDS_STOOD_AT 0x46C     /* and the place player 1 stands at, as the script finds it: 6 to 9 (0: none) */
#define CARDS_RANKS 0x1FFF       /* a card is its rank's bit of thirteen, the suit above them */
#define CARDS_COM_NEAR 20        /* the COM stops walking this near a place's middle (a step is up to 25; a place 55 either side) */
#define CARDS_COM_PRESS 4        /* frames it holds a pile's button (the reader takes the first, and waits three) */
#define CARDS_COM_LOST 150       /* frames after which a walk that has not arrived is given up */
#define PAD_LEFT 0x8000          /* the script's pad word */
#define PAD_RIGHT 0x2000
#define PAD_L1 0x04              /* (in both releases' pile masks) */
#define PAD_R1 0x08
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
#define FAIR_COM_JUMP 110   /* a fair game's COM reaches this far above its head by a jump (measured: 119), */
#define FAIR_COM_UP 16      /* is that high this many vblanks into it, */
#define FAIR_COM_RUN 7      /* runs this far a vblank (measured), */
#define FAIR_COM_AHEAD 48   /* jumps this far before the touch's reach, */
#define FAIR_COM_OTHERS 200 /* goes this much further for a balloon the other COM is not after, */
#define FAIR_COM_STEP 40    /* takes floor this much higher or lower than its own for another floor, */
#define BALLOONS_COM_BESIDE 56 /* Whose Balloons' COM comes down this far from the child it brings a balloon, */
#define BALLOONS_COM_CLOSE 20  /* steps back from a child it is this near, */
#define BALLOONS_COM_WITHIN 16 /* stands this far inside the talk's reach of the child, */
#define BALLOONS_COM_TURNED 600 /* turned this nearly towards it (the talk takes 700 of the circle's 4096), */
#define POP_COM_INSIDE 100  /* leaves a Merry Go Pop balloon alone while it is this near the middle, */
#define POP_COM_LANE 300    /* goes round the ring this far from the middle (the balloons fly up nearer in), */
#define POP_COM_TURN 0x180  /* a part of the ring at a time, */
#define POP_COM_CLEAR 16    /* keeps this far clear of a white balloon's touch, */
#define POP_COM_GUARD 24    /* and leaves a balloon alone with a white one this near where it would touch it, */
#define FAIR_COM_LOST 120   /* and gives a balloon up after this many frames on its way to it */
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
#define NUMBER_CHARS 11 /* the longest number: an s32's ten digits and a minus */
#define SCORE_LINE (8 + 2 + NUMBER_CHARS + 3 + NUMBER_CHARS + 2 + 8 + 1) /* a score's line: two names (8 at most), two numbers, what stands between them, its end */
#define FADE_IN 30 /* frames */

extern DialogWindow gDialogWindows[4];
extern s32 g_frameOddOrEven;
extern u16 padButtonForScriptsPad1; /* the second pad's buttons, in the script's pad word */
extern u16 padButtonForScripts;     /* this frame's pad words: held, */
extern u16 padButtonForDialogs;     /* newly pressed, */
extern u16 padButtonForDialogs2;    /* (the second pad's) */
extern u16 g_padButtonForField;     /* and pressed with its repeat */
extern s32 g_playerControlledActor;
extern u8 updateCharacterVar4;               /* which of the two the "update character" op reads the pad by: */
extern u16 updateCharacterRotationOrder1[16]; /* a course for each set of directions (0x8000: none), */
extern u16 updateCharacterRotationOrder2[16]; /* turned by the camera's */
s32 length2d(s32 x, s32 y);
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
/* an actor's sprite made anew: from one of the field's models, or from a party member's sprites */
void resetFieldScriptEntityGraphicEntity(s32 actorId, s32 vramSlot, void* setup, s32 clutBank, s32 clutX, s32 m126, s32 m134_4);
void updateScriptActor3dRotation(s32 actor);
u16 getScriptEntryPoint(s32 entityId, s32 scriptIndex);
extern void* partyCharacterBuffers[3]; /* the party's sprites, a member each */
extern u8* fieldActorSetupParams;      /* the field's models */
extern s32 currentParty[3];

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
static s32 metroNext;       /* whose stop the next is, as the last was counted (2: nobody's, the match's last is made) */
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
static u16 comWas[2];    /* a COM's side: its buttons a frame ago (the script's pad word), */
static s32 comWait[2];   /* frames since its last tap, */
static u32 comSeed;      /* and the COM's draws (0: none drawn yet) */
static s32 rpsComAt;     /* rock-paper-scissors: frames until the COM throws */
static s32 cardsLooked;  /* the card table: the sides' looks are on (once a load of the field) */
static s32 cardsNear;      /* the near side's actor where it wears a card player's look (0: it wears none) */
static s32 cardsWalkOwn;   /* that actor's walk is chosen here, the script having chosen no animation yet */
static s32 cardsNearAt[2]; /* its place a frame ago (x, z), */
static s32 cardsNearLogged; /* 1 once that is read, 2 once its first step is logged */
static s32 cardsComDoes;   /* the card table's COM: 0 it chooses, 1 it walks to a place, 2 it presses there */
static s32 cardsComPlace;  /* the place it chose (0..3), */
static s32 cardsComPile;   /* the pile (0 the left, 1 the right), */
static s32 cardsComSees;   /* whether by the cards (1 a card to play, 2 a place to draw at; 0 blind), */
static s32 cardsComFrames; /* and the frames it still rests, has walked, or has pressed */
static s32 fairComFor[2];    /* a fair game's COM, by side: the actor it goes for (0: none), */
static s32 fairComFrames[2]; /* the frames it has gone for it, */
static s32 fairComLeft[2];   /* an actor it gave up on (until it has gone for another), */
static s32 fairComRest[2];   /* the frames it still rests, */
static s32 fairComChild[2];  /* Whose Balloons: the child it takes the balloon it holds to (0: none chosen), */
static s32 fairComHead[2];   /* the height of its head when it last stood on the floor, */
static s16 popComY[29];      /* Merry Go Pop: each balloon's height a frame ago, */
static s16 popComRise[29];   /* how fast it climbs (16ths a vblank), */
static u32 popComAt;         /* and that frame's vblank */
static s32 metroComAim;  /* the metronome: the step the COM's stop is to be found at (0: none drawn) */
static s32 metroComHold; /* and the frames it lets the arm swing first */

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
    s32 own[12 + BALLOONS_OWN];
    s32 i;

    own[11 + BALLOONS_OWN] = (s32)comSeed;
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
    minigameMarkClear(); /* a script can end the match after the field's tick */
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

/* The port's COM plays that side of the match (0 the first, 1 the second). */
static s32 comSeat(s32 side) {
    s32 terms = 0;

    return pcMinigameMatch(&terms) >= 0 && MINIGAME_TERMS_COM(terms, side) != 0 &&
           (side == 0 || MINIGAME_TERMS_TWO_PLAYERS(terms));
}

/* A side's name in the match's windows: a player's, or "COM" where a COM plays it (the port's, or on the
 * second side the game's own); "COM 1" and "COM 2" where both are. `full`: the result line's (the JP one
 * spells the player out). */
static const char* sideName(s32 side, s32 full) {
#if VERSION_JP
    static const char* const players[2][2] = {{"1P", "PLAYER 1"}, {"2P", "PLAYER 2"}};
#else
    static const char* const players[2][2] = {{"Player 1", "Player 1"}, {"Player 2", "Player 2"}};
#endif
    static const char* const coms[2] = {"COM 1", "COM 2"};
    s32 com[2];

    com[0] = comSeat(0);
    com[1] = !twoPlayers() || comSeat(1);
    return !com[side] ? players[side][full] : com[!side] ? coms[side] : "COM";
}

/* Two words in a row at `to`, which has room for both (the game C's headers declare no strcpy). */
static void twoWords(char* to, const char* first, const char* second) {
    while (*first != 0) {
        *to++ = *first++;
    }
    while (*second != 0) {
        *to++ = *second++;
    }
    *to = 0;
}

/* A draw of the COM's, 0..n-1 (the story above). */
static s32 comDraw(s32 n) {
    if (comSeed == 0) {
        comSeed = hashBytes(pcArenaMatchOn() == 2 ? 2166136261u : 2166136261u ^ hwVSyncCount(), fieldVars, 0x800) | 1;
    }
    comSeed = comSeed * 1664525u + 1013904223u;
    return (s32)((comSeed >> 16) % (u32)n);
}

/* A COM's tap of a button: one frame, every `every` frames. */
static s32 comTap(s32 side, s32 button, s32 every) {
    if (++comWait[side] < every) {
        return 0;
    }
    comWait[side] = 0;
    return button;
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
 * the fair asks; for two players (and for a COM in player 1's place) the
 * throw's (rock-paper-scissors: three lines from the husband's second), or
 * for two the bank's question after a stop (the metronome: its two lines).
 * -1: none. */
static s32 matchChoice(void) {
    s32 game = pcMinigameMatch(NULL);

    if (game == MINIGAME_POP) {
        return choiceUp(POP_BARKER, POP_LEVEL_LINE, 3); /* the level: the menu's */
    }
    if (game == MINIGAME_BALLOONS) {
        return choiceUp(BALLOONS_BARKER, BALLOONS_LEVEL_LINE, 3);
    }
    if (game == MINIGAME_RPS && (twoPlayers() || comSeat(0))) {
        return choiceUp(RPS_HUSBAND, RPS_THROW_LINE, 3);
    }
    if (!twoPlayers()) {
        return -1;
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

/* A number at `to`, with all its digits and the text's end (room for
 * NUMBER_CHARS and that end). Its length. */
static s32 putNumber(char* to, s32 value) {
    u32 rest = value < 0 ? 0u - (u32)value : (u32)value;
    u32 more;
    s32 n = 1;
    s32 i;

    if (value < 0) {
        to[0] = '-';
        n = 2;
    }
    for (more = rest; more >= 10; more /= 10) {
        n++;
    }
    to[n] = 0;
    i = n;
    do {
        to[--i] = '0' + rest % 10;
        rest /= 10;
    } while (rest != 0);
    return n;
}

/* A count in the result's line, from its place n: the word, a space, the
 * number. The line's length with it. */
static s32 headCount(s32 n, const char* word, s32 value) {
    char count[1 + NUMBER_CHARS + 1];

    n += pcArenaPromptWord(text + n, HEAD - n, word);
    count[0] = ' ';
    putNumber(count + 1, value);
    return n + pcArenaPromptWord(text + n, HEAD - n, count);
}

/* The window's text: the result's line, if there was one, then the prompt's. */
static void buildText(void) {
    char head[24]; /* the winner's side, by its name: "Player 1 wins" (JP: PLAYER 1, the narrow font's letters) */
    s32 pick[2];
    s32 ready[2];
    s32 players;
    s32 n;
    s32 p;

    head[0] = 0;
    if (result == RESULT_DRAW) {
        twoWords(head, "Draw", "");
    } else if (result != RESULT_NONE) {
#if VERSION_JP
        twoWords(head, sideName(result == RESULT_OPPONENT, 1), "");
#else
        twoWords(head, sideName(result == RESULT_OPPONENT, 1), " wins");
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
        /* a counted match: the winner's throws (the metronome: stops in the middle) to the loser's */
        char count[2 + NUMBER_CHARS + 1 + NUMBER_CHARS + 1];
        s32 winner = result == RESULT_OPPONENT;
        s32 at = 2;

        count[0] = ' ';
        count[1] = ' ';
        at += putNumber(count + at, score[winner]);
        count[at++] = '-';
        putNumber(count + at, score[!winner]);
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
    if (window < 0 || window >= 4) {
        window = 0;
        return;
    }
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
    pcArenaPromptBegin(!twoPlayers() || comSeat(0) || comSeat(1)); /* a COM's side has no player: the one alone */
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
 * (JP: 1P, as the prompt's; the sides by their names.) `line` has room for
 * SCORE_LINE. Its length. */
static s32 scoreLine(char* line) {
    s32 n = 0;
    s32 i;
    const char* first = sideName(0, 0);
    const char* second = sideName(1, 0);

    for (i = 0; first[i] != 0; i++) {
        line[n++] = first[i];
    }
    line[n++] = ' ';
    line[n++] = ' ';
    n += putNumber(line + n, score[0]);
    line[n++] = ' ';
    line[n++] = '-';
    line[n++] = ' ';
    n += putNumber(line + n, score[1]);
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
    char line[SCORE_LINE];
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
        if (window >= 0 && window < 4) {
            releaseDialogWindow(window);
        }
        notice = 0;
    }
}

/* The port's window is open and its last text printed: a new text may go in. */
static s32 printed(void) {
    if (window < 0 || window >= 4) {
        return 0;
    }
    return gDialogWindows[window].m408_openAnimationCounter == 0 && (gDialogWindows[window].m18_text.m10_flags & 8) != 0;
}

/* The port's window with `text` as it is now, at once (the story above). */
static void printAgain(void) {
    DialogWindow18* p;
    OTag scratch = 0; /* the steps' sprites go here; the frame's draw links them again */
    s32 i;

    if (window < 0 || window >= 4) {
        return;
    }
    p = &gDialogWindows[window].m18_text;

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

/* A card goes on a pile whose top card is one rank above or below it (the highest and the lowest meet), and on
 * a pile with no card yet: the piles' own test (actors 35 and 36, routine 5). */
static s32 cardFits(s32 card, s32 pile) {
    s32 rank = card & CARDS_RANKS;

    return (s16)pile == -1 || (pile & ((rank << 1 | rank >> 1 | (rank & 1) << 12 | rank >> 12) & CARDS_RANKS)) != 0;
}

/* A card's rank, 1 to 13 (0: no card), for the log. */
static s32 cardRank(s32 card) {
    s32 rank = 0;

    if ((s16)card == -1) {
        return 0;
    }
    for (card &= CARDS_RANKS; card != 0; card >>= 1) {
        rank++;
    }
    return rank;
}

/* What the near side can do at a place now: 1 its card goes on that pile, 2 the place is empty and there is a
 * card to draw, 0 nothing (or the place's card is on its way). */
static s32 cardsComCan(s32 place, s32 pile) {
    s32 card = (s16)getVariable(CARDS_PLACES + place * 2);

    if (getVariable(CARDS_PLACE_BUSY + place * 2) != 0) {
        return 0;
    }
    if (card == -1) {
        return (s16)getVariable(CARDS_STOCK) > 0 ? 2 : 0;
    }
    return cardFits(card, getVariable(CARDS_PILES + pile * 4)) ? 1 : 0;
}

/* The card game, the COM's first side this frame: its buttons (the story above). */
static s32 cardsCom(void) {
    static const s16 cardX[4] = {-231, -77, 77, 231};
    static const u16 range[3] = {32, 128, 1280}; /* the draw's range, by the COM's level */
    static const u8 rest[3] = {24, 12, 4};       /* frames it rests after a press, and as many more at most */
    s32 level = pcComLevel();
    s32 x;
    s32 d;
    s32 r;
    s32 place;
    s32 pile;
    s32 can;
    s32 best = 0;

    if ((fieldMapNumber & 0xFFF) != CARDS_FIELD || g_totalActors < CARDS_OPPONENT_CARDS + 4) {
        return 0;
    }
    level = level < 0 ? 0 : level > 2 ? 2 : level;
    if (getVariable(CARDS_PHASE) != 3) {
        cardsComDoes = 0;
        cardsComFrames = rest[level];
        return comTap(0, PAD_CONFIRM, 14); /* "Start!", "One-two", and what is said at the end */
    }
    x = fieldSceneState.m290_actorArray[g_playerControlledActor].m4C_scriptEntity->m20_position.vx >> 16;
    if (cardsComDoes == 0) {
        if (cardsComFrames > 0) {
            cardsComFrames--;
            return 0;
        }
        r = comDraw(range[level]);
        if (r < 8) {
            cardsComPlace = r >> 1; /* blind, as the game's COM's first eight */
            cardsComPile = r & 1;
            cardsComSees = 0;
        } else if (r < 14) {
            cardsComFrames = 30; /* its next six: a wait */
            return 0;
        } else {
            /* by the cards: one that goes on a pile before a place to draw at, the nearest of each */
            for (place = 0; place < 4; place++) {
                for (pile = 0; pile < 2; pile++) {
                    can = cardsComCan(place, pile);
                    d = cardX[place] - x;
                    d = (can == 1 ? 1 : 0x1000) + (d < 0 ? -d : d);
                    if (can != 0 && (best == 0 || d < best)) {
                        best = d;
                        cardsComPlace = place;
                        cardsComPile = pile;
                        cardsComSees = can;
                    }
                }
            }
            if (best == 0) {
                cardsComFrames = 10; /* nothing to do: the dealer's "One-two" comes */
                return 0;
            }
        }
        cardsComDoes = 1;
        cardsComFrames = 0;
    }
    if (cardsComDoes == 1) {
        if (cardsComPlace < 0 || cardsComPlace >= 4) {
            cardsComDoes = 0;
            return 0;
        }
        d = cardX[cardsComPlace] - x;
        if (d > CARDS_COM_NEAR || d < -CARDS_COM_NEAR || getVariable(CARDS_STOOD_AT) != 6 + cardsComPlace) {
            if (++cardsComFrames > CARDS_COM_LOST) {
                cardsComDoes = 0;
                cardsComFrames = rest[level];
                return 0;
            }
            if (d > CARDS_COM_NEAR || d < -CARDS_COM_NEAR) {
                return (d > 0 ? PAD_RIGHT : PAD_LEFT) | (level == 2 ? PAD_RUN : 0);
            }
            return 0; /* there: the script finds it at the place a frame on */
        }
        if (cardsComSees != 0 && cardsComCan(cardsComPlace, cardsComPile) != cardsComSees) {
            cardsComDoes = 0; /* what it came for is no longer so */
            cardsComFrames = rest[level] / 2;
            return 0;
        }
        cardsComDoes = 2;
        cardsComFrames = 0;
        if (cardsComSees == 1) {
            pcArenaLog("minigame: the COM (side 1) plays card %d (rank %d) to the %s pile (rank %d) at vblank %u",
                       cardsComPlace + 1, cardRank(getVariable(CARDS_PLACES + cardsComPlace * 2)),
                       cardsComPile ? "right" : "left", cardRank(getVariable(CARDS_PILES + cardsComPile * 4)),
                       hwVSyncCount());
        } else {
            pcArenaLog("minigame: the COM (side 1) %s place %d, %s pile, at vblank %u",
                       cardsComSees == 2 ? "draws at" : "tries", cardsComPlace + 1, cardsComPile ? "right" : "left",
                       hwVSyncCount());
        }
    }
    if (++cardsComFrames <= CARDS_COM_PRESS) {
        return cardsComPile ? PAD_R1 : PAD_L1;
    }
    cardsComDoes = 0;
    cardsComFrames = rest[level] + comDraw(rest[level]);
    return 0;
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
    static const char* const states[2] = {"...  ", "READY"};
#else
    static const char* const states[2] = {"...  ", "ready"};
#endif
    char line[40];
    s32 n = 0;
    s32 p;
    s32 i;

    for (p = 0; p < 2; p++) {
        const char* name = sideName(p, 0);
        const char* state = states[rpsPick[p] >= 0];

        for (i = 0; i < 3 * p; i++) {
            line[n++] = ' ';
        }
        for (i = 0; name[i] != 0; i++) {
            line[n++] = name[i];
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

/* A side's buttons as the match reads them outside the frame's pad words: its pad's, or the COM's. */
static s32 sideHeld(s32 side) {
    return comSeat(side) ? comWas[side] : pcPadHeldRemappedPort(side);
}

/* Each frame of a talk whose throw the match takes: two players, who both
 * choose unseen, or the COM in player 1's place (the story above). */
static void rpsThrowTick(sFieldScriptEntity* husband) {
    static const u16 pads[3] = RPS_PADS;
    static const char* const names[3] = {"rock", "scissors", "paper"};
    s32 two = twoPlayers(); /* else the husband's throw is the script's own draw */
    s32 choice = matchChoice(); /* the throw's */
    s32 held;
    s32 pressed;
    s32 p;
    s32 i;

    for (i = 0; two && i < 3; i++) {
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
            rpsHeld[p] = (u16)sideHeld(p);
        }
        rpsComAt = 6 + comDraw(14);
        if (two && findFreeDialogWindow() == 0) {
            buildThrowText();
            openWindow(noticeChars, 1, RPS_NOTICE_Y);
            notice = 1;
        }
    }
    for (p = 0; p < (two ? 2 : 1); p++) {
        if (comSeat(p)) {
            /* the COM's: drawn a moment after the choice went up */
            if (rpsPick[p] < 0 && --rpsComAt <= 0) {
                rpsPick[p] = comDraw(3);
                pcArenaLog("minigame: the COM (side %d) throws %s at vblank %u", p + 1, names[rpsPick[p]], hwVSyncCount());
            }
            continue;
        }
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
    if (two && rpsPick[1] >= 0) {
        setVar(RPS_THROW, rpsPick[1]);
    } else if (two && rpsPick[0] >= 0) {
        setVar(RPS_THROW, (rpsPick[0] + 1) % 3);
    }
    if (notice && window >= 0 && window < 4) {
        gDialogWindows[window].m40A_waitIconDelay = 0x40; /* (no press closes this window: no wait icon) */
        if (rpsShown != ((rpsPick[0] >= 0) | (rpsPick[1] >= 0) << 1) && printed()) {
            buildThrowText();
            printAgain();
        }
    }
    if (rpsPick[0] >= 0 && (!two || rpsPick[1] >= 0)) {
        /* all are in: the window closes as player 1's confirm closes it (addDialogWindowsToOT) */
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
        if (window >= 0 && window < 4) {
            gDialogWindows[window].m40A_waitIconDelay = 0x40;
        } /* (no press closes this window: no wait icon) */
        if (--rpsFrames <= 0) {
            closeNotice();
            rps = 0;
        }
        return;
    }
    if (isScriptAlreadyRunning(husband, RPS_TALK) == -1) {
        if (twoPlayers() || comSeat(0)) {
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

/* The two players' notice under the bank's question: each player's run so
 * far, and whose stop is next:
 *   Player 1  3 - 0  Player 2
 *   Next: Player 1
 * (JP: 1P  3 - 0  2P, NEXT 1P.) After the last stop (next -1) the first line
 * alone. */
static void openTurn(s32 next) {
    char line[SCORE_LINE];
    char word[24];
    s32 chars;
    s32 n;

    if (findFreeDialogWindow() != 0) {
        return; /* (no free window: the presses answer all the same) */
    }
    chars = scoreLine(line);
    n = pcArenaPromptWord(text, (s32)sizeof(text), line);
    if (next >= 0) {
        text[n++] = 1; /* a new line */
#if VERSION_JP
        twoWords(word, "NEXT ", sideName(next, 0));
#else
        twoWords(word, "Next: ", sideName(next, 0));
#endif
        pcArenaPromptWord(text + n, (s32)sizeof(text) - n, word);
    }
    openWindow(next >= 0 ? chars : chars + 2, next >= 0 ? 2 : 1, METRO_NOTICE_Y); /* (room for the wait icon after the line) */
    notice = 1;
}

/* Two players, each frame the bank asks whether to go on after a stop (the
 * story above): the stop is counted for the player whose turn it is, the
 * notice opens under the question, and a press answers it. A stop in the
 * middle keeps the arm: that player's own press is the "Once more". Player
 * 1's miss passes the arm, and player 2's press is the "Once more" that
 * begins the other turn; player 2's miss is the match's last stop, and either
 * player's press answers "Stop already!". `confirm`: each pad's new confirm
 * press this frame. */
static void metroTurns(sFieldScriptEntity* bank, const s32* confirm) {
    static const u16 vars[3] = {METRO_RUN, METRO_BEST, METRO_PAID};
    s32 choice = matchChoice(); /* the bank's question */
    s32 i;

    metroTurn = metroTurn != 0;
    if (choice < 0) {
        return;
    }
    if (metroCounted != metroStops) {
        /* the stop's talk has counted it: the script's counters are this player's */
        s32 hit;

        metroCounted = metroStops;
        metroTaken[metroTurn]++;
        for (i = 0; i < 3; i++) {
            metroKept[metroTurn][i] = getVariable(vars[i]) & 0xFFFF;
        }
        hit = metroKept[metroTurn][0] != 0; /* a run: the stop was in the middle */
        score[metroTurn] += hit;
        metroLog();
        pcArenaLog("minigame: player %d's stop %d: %s, runs %d-%d, at vblank %u", metroTurn + 1, metroTaken[metroTurn],
                   hit ? "a hit" : "a miss", score[0], score[1], hwVSyncCount());
        metroNext = hit ? metroTurn : metroTurn + 1; /* (2: nobody's, both have missed) */
        metroAsks = 0;
        openTurn(metroNext < 2 ? metroNext : -1);
        return;
    }
    if (++metroAsks <= METRO_ASK_FRAMES || !(metroNext >= 0 && metroNext < 2 ? confirm[metroNext] : confirm[0] | confirm[1])) {
        return;
    }
    /* the answer, as a confirm on its line gives it (addDialogWindowsToOT) */
    bank->m81_selectedMultichoiceLine = metroNext >= 0 && metroNext < 2 ? METRO_ONCE_MORE : METRO_ASKS;
    gDialogWindows[choice].m37C_cursor.m0_state = -1;
    addDialogWindowsToOTSub1(&gDialogWindows[choice].m18_text);
    closeNotice();
    padButtonForDialogs &= ~PAD_CONFIRM; /* (the press is used) */
    if (metroNext >= 0 && metroNext < 2 && metroNext != metroTurn) {
        metroTurn = metroNext;
        for (i = 0; i < 3; i++) {
            setVar(vars[i], metroKept[metroTurn][i]);
        }
        pcArenaLog("minigame: player %d's turn, at vblank %u", metroTurn + 1, hwVSyncCount());
    }
}

/* The metronome, a COM's side this frame: its confirm (the story above). */
static s32 metroCom(s32 side) {
    static const u8 hits[3] = {30, 55, 80}; /* stops in the middle of a hundred, by the COM's level */
    static const u8 middle[3] = {12, 26, 27}; /* a stop found there ends in the middle, two steps on */
    s32 level = pcComLevel();
    s32 arm;

    if (!metro) {
        return 0;
    }
    if (metroWaits) {
        /* the arm swings and the bank waits for the stop */
        if (metroTurn != side) {
            return 0;
        }
        if (metroComAim == 0) {
            metroComAim = middle[comDraw(3)];
            if (comDraw(100) >= hits[level < 0 ? 0 : level > 2 ? 2 : level]) {
                /* a miss: one to three steps to either side of the middle's */
                metroComAim = (comDraw(2) ? 12 : 26) + (comDraw(2) ? 1 : -1) * (1 + comDraw(3));
                if (metroComAim == 27) {
                    metroComAim = 25;
                }
            }
            metroComHold = 16 + comDraw(40);
        }
        if (metroComHold > 0) {
            metroComHold--;
            return 0;
        }
        /* the press is found a step on from where the arm is now */
        arm = metroArm();
        if ((arm == 29 ? 1 : arm + 1) != metroComAim) {
            return 0;
        }
        pcArenaLog("minigame: the COM (side %d) presses with the arm at step %d, for step %d, at vblank %u", side + 1,
                   arm, metroComAim, hwVSyncCount());
        metroComAim = 0;
        comWait[side] = 0;
        return PAD_CONFIRM;
    }
    metroComAim = 0;
    /* the bank talks: the pages of a stop's talk are that side's to turn (the first talk's: side 1's), and the
     * notice under its question is the next side's to answer, or after the last stop either's */
    if (notice ? metroNext == side || metroNext == 2 : metroTurn == side) {
        return comTap(side, PAD_CONFIRM, 14);
    }
    return 0;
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
        metroTurn = metroTurn != 0;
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
    pcArenaLog("minigame: %d stops, runs %d-%d", metroStops, score[0], score[1]);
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

    if (cardsNear > 0 && cardsNear < g_totalActors && actor == cardsNear && pcMinigameMatch(NULL) == MINIGAME_CARDS) {
        /* A card player's look on the leader's actor (the story above). */
        e = fieldSceneState.m290_actorArray[actor].m4C_scriptEntity;
        if (runs) {
            /* the end's poses are the character's own animations, which a card player has none of: those
             * routines end where they start (the card players across the table have no pose either) */
            routine = e->m8C_scriptSlots[e->mCE_currentScriptSlot].m3_scriptIndex;
            if (routine == CARDS_LOST || routine == CARDS_WON) {
                e->mCC_scriptPC = getScriptEntryPoint(actor, CARDS_NOTHING);
            }
            return;
        }
        /* The script runs a character about the table: its run animation while a direction is held, whose
         * own speed is the pace. A card player's model has a walk, with a walk's speed (and the fourth
         * card player's has no third animation at all): the walk shows in the run's place, as it does
         * when the game's COM takes these models about, at the run's speed. Before the script has chosen
         * any animation the engine would choose one itself, a run with the run button held: the walk is
         * chosen here for as long as the actor has a direction. */
        if (e->mEA_forcedAnimation == CARDS_RUN) {
            e->mEA_forcedAnimation = CARDS_WALK;
            cardsWalkOwn = 0;
        } else if (e->mEA_forcedAnimation == 0xFF && !(e->m104_rotation & 0x8000)) {
            e->mEA_forcedAnimation = CARDS_WALK;
            cardsWalkOwn = 1;
        } else if (cardsWalkOwn && (e->mEA_forcedAnimation != CARDS_WALK || (e->m104_rotation & 0x8000))) {
            if (e->mEA_forcedAnimation == CARDS_WALK) {
                e->mEA_forcedAnimation = 0xFF;
            }
            cardsWalkOwn = 0;
        }
        if (e->mEA_forcedAnimation == CARDS_WALK) {
            fieldSceneState.m290_actorArray[actor].m4_pVramSpriteSheet->m18_moveSpeed = CARDS_RUN_SPEED;
        }
        return;
    }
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
    fairSwapped = fairSwapped != 0;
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

/* The directions (the script's pad word) that take a player's actor most nearly towards a place: of the pad's
 * eight, the one whose course lies nearest, each course made as the "update character" op makes it of the pad
 * and the camera (src/field/f_8009DA1C.c). A course r steps by (cos r, -sin r): measured, a walk by each of
 * the four directions on the fair's floor. */
static s32 comSteer(const sFieldScriptEntity* walker, s32 x, s32 z) {
    static const u16 pads[8] = {0x1000, 0x3000, 0x2000, 0x6000, 0x4000, 0xC000, 0x8000, 0x9000};
    const u16* order = updateCharacterVar4 == 0 ? updateCharacterRotationOrder1 : updateCharacterRotationOrder2;
    s32 want = ratan2(FP_INT(walker->m20_position.vz) - z, x - FP_INT(walker->m20_position.vx)) & 0xFFF;
    s32 best = 0;
    s32 nearest = 0x1000;
    s32 course;
    s32 off;
    s32 i;

    for (i = 0; i < 8; i++) {
        course = order[(pads[i] >> 12) ^ 0xF];
        if (course & 0x8000) {
            continue;
        }
        off = (course - fieldSceneState.m10C_camera2Tan - want) & 0xFFF;
        if (off > 0x800) {
            off = 0x1000 - off;
        }
        if (off < nearest) {
            nearest = off;
            best = pads[i];
        }
    }
    return best;
}

/* A dialogue window is up (a barker's page, a child's answer, a balloon's points). */
static s32 windowUp(void) {
    s32 i;

    for (i = 0; i < 4; i++) {
        if (gDialogWindows[i].m410_priority != 0xFFFF) {
            return 1;
        }
    }
    return 0;
}

/* A fair game's COM: the actor that side walks (-1: none). */
static s32 fairComActor(s32 side) {
    return side == 0 ? g_playerControlledActor : secondWalker();
}

/* How far apart two actors stand on the floor. */
static s32 fairComApart(const sFieldScriptEntity* a, const sFieldScriptEntity* b) {
    return length2d(FP_INT(a->m20_position.vx) - FP_INT(b->m20_position.vx),
                    FP_INT(a->m20_position.vz) - FP_INT(b->m20_position.vz));
}

/* An actor is over floor the walker can stand on: the walk mesh of the walker's own layer has a triangle under
 * it, at about the height of the one under the walker. */
static s32 fairComOverFloor(const sFieldScriptEntity* walker, const sFieldScriptEntity* e) {
    SVECTOR here;
    SVECTOR there;
    VECTOR normal;
    s32 apart;

    findTriangleInWalkMesh(FP_INT(e->m20_position.vx) + e->m60_interactionOffset.vx,
                           FP_INT(e->m20_position.vz) + e->m60_interactionOffset.vz, walker->m10_walkmeshId, &there,
                           &normal);
    if (normal.vy == 0) {
        return 0; /* none found */
    }
    findTriangleInWalkMesh(FP_INT(walker->m20_position.vx), FP_INT(walker->m20_position.vz), walker->m10_walkmeshId,
                           &here, &normal);
    apart = there.vy - here.vy;
    return normal.vy == 0 || (apart < FAIR_COM_STEP && apart > -FAIR_COM_STEP);
}

/* The height of an actor's lower edge as the touch test takes it (heights grow downwards). */
static s32 fairComEdge(const sFieldScriptEntity* e) {
    return FP_INT(e->m20_position.vy) + e->m60_interactionOffset.vy;
}

/* A fair game's COM, each frame it plays: the height of its head while it stands on the floor (not in a
 * jump, and not on an actor). */
static void fairComStands(s32 side, const sFieldScriptEntity* walker) {
    if (!(walker->m0_fieldScriptFlags & 0x1800) && walker->m74_touchedActor == 0xFF) {
        fairComHead[side] = FP_INT(walker->m20_position.vy) - (u16)walker->m18_boundingVolume[1];
    }
}

/* An actor's lower edge will be above a jump's reach from the floor when the walker, `far` from it, can be
 * under it and up: `rise` is how fast it climbs, in 16ths a vblank (0: it keeps its height). */
static s32 fairComTooHigh(s32 side, const sFieldScriptEntity* e, s32 rise, s32 far) {
    s32 late = far / FAIR_COM_RUN + FAIR_COM_UP;

    return fairComEdge(e) - (rise > 0 ? rise * late / 16 : 0) < fairComHead[side] - FAIR_COM_JUMP;
}

/* A fair game's COM on its way to an actor: its directions, with `runs` the run button as the game reads it
 * for a run (the setting that runs without it turns it round: autorun.c), and with `jumps` a jump once it is a
 * few steps from the touch's reach of it (startScriptsForCollisions: the two radii and 8; it goes on through
 * the air) and the actor's lower edge is above its head. */
static s32 fairComGoes(s32 side, const sFieldScriptEntity* walker, const sFieldScriptEntity* to, s32 jumps, s32 runs) {
    s32 held = comSteer(walker, FP_INT(to->m20_position.vx) + to->m60_interactionOffset.vx,
                        FP_INT(to->m20_position.vz) + to->m60_interactionOffset.vz) |
               (!pcGameplayAutoRun() == !runs ? 0 : PAD_RUN);
    s32 head = FP_INT(walker->m20_position.vy) - (u16)walker->m18_boundingVolume[1];

    if (jumps && fairComApart(walker, to) < walker->m1E_collisionRadius + 8 + to->m1E_collisionRadius + FAIR_COM_AHEAD &&
        fairComEdge(to) < head && !(walker->m0_fieldScriptFlags & 0x1800) && !(comWas[side] & PAD_JUMP)) {
        held |= PAD_JUMP;
    }
    return held;
}

/* A fair game's COM stands on an actor (the engine takes one for floor, and carries whoever stands on it; the
 * one stood on cannot be talked to): its buttons to get off, a jump away from it (0: it stands on none). */
static s32 fairComOff(s32 side, const sFieldScriptEntity* walker) {
    const sFieldScriptEntity* on;
    s32 x = FP_INT(walker->m20_position.vx);
    s32 z = FP_INT(walker->m20_position.vz);

    if (walker->m74_touchedActor == 0xFF || walker->m74_touchedActor >= g_totalActors) {
        return 0;
    }
    on = fieldSceneState.m290_actorArray[walker->m74_touchedActor].m4C_scriptEntity;
    if (FP_INT(on->m20_position.vx) == x && FP_INT(on->m20_position.vz) == z) {
        x++; /* (right over it: any way off) */
    }
    return comSteer(walker, 2 * x - FP_INT(on->m20_position.vx), 2 * z - FP_INT(on->m20_position.vz)) |
           (pcGameplayAutoRun() ? 0 : PAD_RUN) | (comWas[side] & PAD_JUMP ? 0 : PAD_JUMP);
}

/* A fair game's COM has an actor to go for (`best`, 0 none) this frame: 1 it goes on, 0 it does nothing this
 * frame (it rests after the one it went for is gone, or it has just given this one up). */
static s32 fairComChooses(s32 side, s32 best, s32 level) {
    static const u8 rests[3] = {40, 12, 0}; /* frames it rests after a balloon, and as many more at most */
    sFieldScriptEntity* e;
    s32 was = fairComFor[side];

    if (fairComLeft[side] < 0 || fairComLeft[side] >= g_totalActors) {
        fairComLeft[side] = 0;
    }
    if (fairComLeft[side] != 0 &&
        (fieldSceneState.m290_actorArray[fairComLeft[side]].m4C_scriptEntity->m0_fieldScriptFlags & 1)) {
        fairComLeft[side] = 0; /* the one it gave up is gone: its next flight is another matter */
    }
    if (best == was) {
        if (best != 0 && ++fairComFrames[side] > FAIR_COM_LOST) {
            fairComLeft[side] = best;
            fairComFor[side] = 0;
            return 0;
        }
        return best != 0;
    }
    fairComFor[side] = best;
    fairComFrames[side] = 0;
    if (was > 0 && was < g_totalActors && rests[level] != 0) {
        e = fieldSceneState.m290_actorArray[was].m4C_scriptEntity;
        if ((e->m0_fieldScriptFlags & 1) || isScriptAlreadyRunning(e, 2) == -1 || isScriptAlreadyRunning(e, 3) == -1) {
            fairComRest[side] = rests[level] + comDraw(rests[level] + 1);
            return 0;
        }
    }
    return best != 0;
}

/* Merry Go Pop with a COM, once a frame before its sides play: how fast each balloon climbs. */
static void popComSees(void) {
    u32 now = hwVSyncCount();
    s32 frames = (s32)(now - popComAt);
    s32 b;
    s32 y;

    if ((fieldMapNumber & 0xFFF) != POP_FIELD || g_totalActors < POP_BALLOONS + POP_BALLOON_COUNT) {
        return;
    }
    for (b = 0; b < POP_BALLOON_COUNT; b++) {
        y = FP_INT(fieldSceneState.m290_actorArray[POP_BALLOONS + b].m4C_scriptEntity->m20_position.vy);
        popComRise[b] = frames > 0 && frames < 8 ? (popComY[b] - y) * 16 / frames : 0;
        popComY[b] = y;
    }
    popComAt = now;
}

/* How far a place is round Merry Go Pop's ring from the walker (in the ring's own angle, signed: the way the
 * angle of ratan2(z, x) grows). */
static s32 popComTurn(const sFieldScriptEntity* walker, s32 x, s32 z) {
    s32 turn = (ratan2(z, x) - ratan2(FP_INT(walker->m20_position.vz), FP_INT(walker->m20_position.vx))) & 0xFFF;

    return turn > 0x800 ? turn - 0x1000 : turn;
}

/* How far the walker has to go to a balloon: round the ring (at the lane's distance from the middle) and
 * across it. */
static s32 popComFar(const sFieldScriptEntity* walker, const sFieldScriptEntity* e) {
    s32 x = FP_INT(e->m20_position.vx);
    s32 z = FP_INT(e->m20_position.vz);
    s32 turn = popComTurn(walker, x, z);
    s32 across = length2d(x, z) - length2d(FP_INT(walker->m20_position.vx), FP_INT(walker->m20_position.vz));

    return (turn < 0 ? -turn : turn) * 15 / 32 + (across < 0 ? -across : across); /* (an angle of 4096 is 2 pi) */
}

/* A balloon can be touched now: shown, its touch on, and not popping. */
static s32 popComThere(const sFieldScriptEntity* e) {
    return !(e->m0_fieldScriptFlags & 0xA20001) && isScriptAlreadyRunning((sFieldScriptEntity*)e, 2) != -1 &&
           isScriptAlreadyRunning((sFieldScriptEntity*)e, 3) != -1;
}

/* A white balloon within `reach` of a place on the floor, no higher than `top`: its actor (0: none). */
static s32 popComWhite(s32 x, s32 z, s32 reach, s32 top) {
    sFieldScriptEntity* e;
    s32 b;

    for (b = 0; b < POP_BALLOON_COUNT; b++) {
        e = fieldSceneState.m290_actorArray[POP_BALLOONS + b].m4C_scriptEntity;
        if (getVariable(POP_DRAWS + 2 * b) == 0 && popComThere(e) && fairComEdge(e) >= top &&
            length2d(FP_INT(e->m20_position.vx) - x, FP_INT(e->m20_position.vz) - z) < reach) {
            return POP_BALLOONS + b;
        }
    }
    return 0;
}

/* Merry Go Pop, a COM's side this frame: its buttons (the story above). */
static s32 popCom(s32 side) {
    static const u8 points[4] = {10, 20, 40, 80};
    s32 level = pcComLevel();
    s32 actor = fairComActor(side);
    sFieldScriptEntity* walker;
    sFieldScriptEntity* e;
    s32 held;
    s32 best = 0;
    s32 least = 0;
    s32 cost;
    s32 touch;
    s32 head;
    s32 turn;
    s32 x;
    s32 z;
    s32 far;
    s32 b;

    if ((fieldMapNumber & 0xFFF) != POP_FIELD || actor < 0 || g_totalActors < POP_BALLOONS + POP_BALLOON_COUNT) {
        return 0;
    }
    level = level < 0 ? 0 : level > 2 ? 2 : level;
    held = windowUp() ? comTap(side, PAD_CONFIRM, 10) : 0; /* the barker's pages */
    if (fairComRest[side] > 0) {
        fairComRest[side]--;
        return held;
    }
    walker = fieldSceneState.m290_actorArray[actor].m4C_scriptEntity;
    x = FP_INT(walker->m20_position.vx);
    z = FP_INT(walker->m20_position.vz);
    head = FP_INT(walker->m20_position.vy) - (u16)walker->m18_boundingVolume[1];
    touch = walker->m1E_collisionRadius + 8 + fieldSceneState.m290_actorArray[POP_BALLOONS].m4C_scriptEntity->m1E_collisionRadius;
    fairComStands(side, walker);
    b = fairComOff(side, walker);
    if (b != 0) {
        return held | b;
    }
    if (level > 0) {
        /* a white one at its own height within a step of its touch: away from it */
        b = popComWhite(x, z, touch + POP_COM_CLEAR, head - POP_COM_CLEAR);
        if (b != 0) {
            e = fieldSceneState.m290_actorArray[b].m4C_scriptEntity;
            return held | comSteer(walker, 2 * x - FP_INT(e->m20_position.vx), 2 * z - FP_INT(e->m20_position.vz)) |
                   (pcGameplayAutoRun() ? 0 : PAD_RUN);
        }
    }
    for (b = 0; b < POP_BALLOON_COUNT; b++) {
        e = fieldSceneState.m290_actorArray[POP_BALLOONS + b].m4C_scriptEntity;
        if (!popComThere(e) || POP_BALLOONS + b == fairComLeft[side] ||
            length2d(FP_INT(e->m20_position.vx), FP_INT(e->m20_position.vz)) < POP_COM_INSIDE ||
            !fairComOverFloor(walker, e)) {
            continue; /* not in flight, popped (no touch), given up, or not over the floor */
        }
        far = popComFar(walker, e);
        if (fairComTooHigh(side, e, popComRise[b], far)) {
            continue; /* it will be out of a jump's reach */
        }
        if (getVariable(POP_DRAWS + 2 * b) == 0) {
            continue; /* a white one */
        }
        if (level > 0 &&
            popComWhite(FP_INT(e->m20_position.vx), FP_INT(e->m20_position.vz), touch + POP_COM_GUARD,
                        fairComHead[side] - (fairComEdge(e) < fairComHead[side] ? FAIR_COM_JUMP + POP_COM_CLEAR
                                                                                 : POP_COM_CLEAR)) != 0) {
            continue; /* a white one where it would go, or jump, for this one */
        }
        cost = far;
        if (level == 2) {
            cost = (cost + 100) * 80 / points[b < 16 ? 0 : b < 23 ? 1 : b < 27 ? 2 : 3]; /* the highest weighs the points */
        }
        if (comSeat(1 - side) && fairComFor[1 - side] == POP_BALLOONS + b) {
            cost += FAIR_COM_OTHERS; /* the other COM is after it */
        }
        if (best == 0 || cost < least) {
            best = POP_BALLOONS + b;
            least = cost;
        }
    }
    if (!fairComChooses(side, best, level)) {
        return held;
    }
    e = fieldSceneState.m290_actorArray[best].m4C_scriptEntity;
    turn = popComTurn(walker, FP_INT(e->m20_position.vx), FP_INT(e->m20_position.vz));
    if (turn > POP_COM_TURN || turn < -POP_COM_TURN) {
        /* further round the ring: along its lane, a part at a time (the walker's place turned by that much) */
        far = length2d(x, z);
        cost = turn > 0 ? 2276 : -2276; /* (the sine and cosine of the part's angle, in 4096ths) */
        b = (x * 3406 - z * cost) >> 12;
        z = (x * cost + z * 3406) >> 12;
        x = b;
        if (far > 0) {
            x = x * POP_COM_LANE / far;
            z = z * POP_COM_LANE / far;
        }
        return held | comSteer(walker, x, z) | (pcGameplayAutoRun() ? 0 : PAD_RUN);
    }
    return held | fairComGoes(side, walker, e, 1, 1);
}

/* Whose Balloons: a child is on the floor, to be given its balloon (the level's children drop in; the others
 * wait high above the middle, and so does a child still on its way down). */
static s32 balloonsComChild(s32 side, const sFieldScriptEntity* walker, s32 actor) {
    const sFieldScriptEntity* c = fieldSceneState.m290_actorArray[actor].m4C_scriptEntity;

    return !(c->m0_fieldScriptFlags & 1) &&
           FP_INT(c->m20_position.vy) > fairComHead[side] + (u16)walker->m18_boundingVolume[1] - FAIR_COM_STEP;
}

/* Whose Balloons' COM with the balloon it holds, on its way to a child: its buttons. The talk wants it within
 * the two radii and 32 of the child and turned towards it (startScriptsForCollisions). A walk straight at the
 * child gives both where the child stops the walker, as it stops the leader; player 2's actor walks through
 * the others, and on top of a child no course lies towards it. So it stops inside the talk's reach, turned to
 * the child, and presses there; too near, it steps back first. */
static s32 balloonsComTalks(s32 side, const sFieldScriptEntity* walker, const sFieldScriptEntity* child, s32 runs) {
    s32 x = FP_INT(walker->m20_position.vx);
    s32 z = FP_INT(walker->m20_position.vz);
    s32 cx = FP_INT(child->m20_position.vx) + child->m60_interactionOffset.vx;
    s32 cz = FP_INT(child->m20_position.vz) + child->m60_interactionOffset.vz;
    s32 apart = length2d(cx - x, cz - z);
    s32 reach = walker->m1E_collisionRadius + 0x20 + child->m1E_collisionRadius;
    s32 off = ((walker->m106_currentRotation & 0xFFF) - ratan2(z - cz, cx - x)) & 0xFFF;

    if (off > 0x800) {
        off = 0x1000 - off;
    }
    if (apart < BALLOONS_COM_CLOSE) {
        return comSteer(walker, 2 * x - cx + (apart == 0), 2 * z - cz) | (pcGameplayAutoRun() ? PAD_RUN : 0);
    }
    if (apart >= reach - BALLOONS_COM_WITHIN || off >= BALLOONS_COM_TURNED) {
        return fairComGoes(side, walker, child, 0, runs && apart >= reach);
    }
    return windowUp() ? 0 : comTap(side, PAD_CONFIRM, 4);
}

/* Whose Balloons, a COM's side this frame: its buttons (the story above). */
static s32 balloonsCom(s32 side) {
    /* a child's balloon, by the number the script gives the one held (the children's threes in the actors' order) */
    static const u8 ids[BALLOONS_TRIPLES] = {8, 9, 6, 10, 5, 3, 1, 7, 12, 4, 2};
    s32 level = pcComLevel();
    s32 actor = fairComActor(side);
    s32 holds;
    s32 others;
    sFieldScriptEntity* walker;
    sFieldScriptEntity* e;
    s32 held;
    s32 best = 0;
    s32 least = 0;
    s32 cost;
    s32 own = 0;
    s32 apart;
    s32 x;
    s32 z;
    s32 t;

    if ((fieldMapNumber & 0xFFF) != BALLOONS_FIELD || actor < 0 ||
        g_totalActors < BALLOONS_CHILDREN + 3 * BALLOONS_TRIPLES) {
        return 0;
    }
    level = level < 0 ? 0 : level > 2 ? 2 : level;
    holds = (side == 0 ? getVariable(BALLOONS_HELD) : fairOwn[0]) & 0xFFFF;
    others = !twoPlayers() ? 0 : (side == 0 ? fairOwn[0] : getVariable(BALLOONS_HELD)) & 0xFFFF;
    held = windowUp() ? comTap(side, PAD_CONFIRM, 6) : 0; /* a child's answer, the barker's pages */
    if (fairComRest[side] > 0) {
        fairComRest[side]--;
        return held;
    }
    walker = fieldSceneState.m290_actorArray[actor].m4C_scriptEntity;
    fairComStands(side, walker);
    t = fairComOff(side, walker);
    if (t != 0) {
        return held | t;
    }
    if (holds == 0) {
        /* the nearest balloon let go that nobody holds, of a child who is there to take it */
        fairComChild[side] = 0;
        for (t = 0; t < BALLOONS_TRIPLES; t++) {
            e = fieldSceneState.m290_actorArray[BALLOONS_CHILDREN + 3 * t + 1].m4C_scriptEntity;
            if ((e->m0_fieldScriptFlags & 0xA20001) || ids[t] == others ||
                BALLOONS_CHILDREN + 3 * t + 1 == fairComLeft[side] ||
                !balloonsComChild(side, walker, BALLOONS_CHILDREN + 3 * t) ||
                fairComTooHigh(side, e, 0, fairComApart(walker, e)) || !fairComOverFloor(walker, e)) {
                continue;
            }
            cost = fairComApart(walker, e);
            if (comSeat(1 - side) && fairComFor[1 - side] == BALLOONS_CHILDREN + 3 * t + 1) {
                cost += FAIR_COM_OTHERS; /* the other COM is after it */
            }
            if (best == 0 || cost < least) {
                best = BALLOONS_CHILDREN + 3 * t + 1;
                least = cost;
            }
        }
        if (!fairComChooses(side, best, level)) {
            return held;
        }
        return held | fairComGoes(side, walker, fieldSceneState.m290_actorArray[best].m4C_scriptEntity, 1, level > 0);
    }
    /* it holds one: to its child, by a talk (the lowest level takes one in three to another child first) */
    for (t = 0; t < BALLOONS_TRIPLES; t++) {
        if (ids[t] == holds) {
            own = BALLOONS_CHILDREN + 3 * t;
        }
    }
    if (own == 0) {
        return held;
    }
    if (fairComChild[side] == 0) {
        fairComChild[side] = own;
        fairComFor[side] = 0;
        fairComFrames[side] = 0;
        if (level == 0 && comDraw(3) == 0) {
            t = BALLOONS_CHILDREN + 3 * comDraw(BALLOONS_TRIPLES);
            if (balloonsComChild(side, walker, t)) {
                fairComChild[side] = t;
            }
        }
        fairComRest[side] = level == 2 ? 0 : level == 1 ? 6 + comDraw(7) : 20 + comDraw(21);
        return held;
    }
    if (fairComChild[side] <= 0 || fairComChild[side] >= g_totalActors || ++fairComFrames[side] > FAIR_COM_LOST) {
        fairComChild[side] = own; /* not its balloon, or it has not come near: the right child now */
        fairComFrames[side] = 0;
    }
    e = fieldSceneState.m290_actorArray[fairComChild[side]].m4C_scriptEntity;
    apart = fairComApart(walker, e);
    if (walker->m0_fieldScriptFlags & 0x1800) {
        /* in the air (the jump that caught it): down beside the child, not on its head */
        x = FP_INT(walker->m20_position.vx) - FP_INT(e->m20_position.vx);
        z = FP_INT(walker->m20_position.vz) - FP_INT(e->m20_position.vz);
        if (apart == 0) {
            x = apart = 1;
        }
        return held | (!pcGameplayAutoRun() == !(level > 0) ? 0 : PAD_RUN) |
               comSteer(walker, FP_INT(e->m20_position.vx) + x * BALLOONS_COM_BESIDE / apart,
                        FP_INT(e->m20_position.vz) + z * BALLOONS_COM_BESIDE / apart);
    }
    return held | balloonsComTalks(side, walker, e, level > 0);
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

/* The COM's sides, each frame of a match before anything reads the frame's pad words: its buttons in place of
 * that side's controller's (the story above). */
static void comPlay(s32 game) {
    s32 side;
    s32 held;
    s32 pressed;

    if (game == MINIGAME_POP && (comSeat(0) || comSeat(1))) {
        popComSees();
    }
    for (side = 0; side < 2; side++) {
        if (!comSeat(side)) {
            continue;
        }
        held = 0;
        if (game == MINIGAME_RPS) {
            held = comTap(side, PAD_CONFIRM, 14); /* the husband's lines; the throw is drawn (rpsThrowTick) */
        } else if (game == MINIGAME_METRONOME) {
            held = metroCom(side);
        } else if (game == MINIGAME_CARDS && side == 0) {
            held = cardsCom();
        } else if (game == MINIGAME_POP) {
            held = popCom(side);
        } else if (game == MINIGAME_BALLOONS) {
            held = balloonsCom(side);
        }
        pressed = held & ~comWas[side];
        comWas[side] = (u16)held;
        if (side == 0) {
            padButtonForScripts = (u16)held;
            padButtonForDialogs = (u16)pressed;
            g_padButtonForField = (u16)(pressed & ~(PAD_MENU | PAD_MAP));
        } else {
            padButtonForScriptsPad1 = (u16)held;
            padButtonForDialogs2 = (u16)pressed;
        }
    }
}

/* The card table's looks (the story above): an actor's sprite made anew as
 * `look`, a character (0..10; `slot` its place in the party, whose sprites
 * the game has loaded) or one of the table's own card players (11..15). */
static void cardsLook(s32 actor, s32 look, s32 slot) {
    sFieldEntity* e = &fieldSceneState.m290_actorArray[actor];
    sFieldScriptEntity* script = e->m4C_scriptEntity;
    SpriteActorCore* sprite;
    s32 player = look - MINIGAME_CHARACTERS;
    s32 model = player + 1; /* the field's models 1 to 5, in the opponents' order */

    if (player < 0) {
        /* as the game shows a party member on an actor that is not that member's own (its op FE 21): the
         * sprites' second place in VRAM, and no player's setup */
        resetFieldScriptEntityGraphicEntity(actor, slot, partyCharacterBuffers[slot], 2, 0, slot, 1);
    } else {
        /* as the opponent's own init takes them: the fourth under its second palette */
        resetFieldScriptEntityGraphicEntity(actor, model, (void*)(((s32*)fieldActorSetupParams)[model + 1] + (sptr)fieldActorSetupParams),
                                            0, player == 3, model | 0x80, player == 3);
    }
    sprite = e->m4_pVramSpriteSheet;
    sprite->m0_position.vx = script->m20_position.vx;
    sprite->m0_position.vy = script->m20_position.vy;
    sprite->m0_position.vz = script->m20_position.vz;
    sprite->mC_step.vy = 0;
    script->m72_elevation = sprite->m84_maxY = script->m20_position.vy >> 16;
    /* the scale the scripts give every actor at the table (0xC00), but the fifth card player, drawn larger */
    sprite->m2C_scale = player == CARDS_LARGE ? 0xC00 : 0x900;
    script->mF4_scale3d[0] = 0xC00;
    script->mF4_scale3d[1] = script->mF4_scale3d[2] = player == CARDS_LARGE ? 0x8E0 : 0xC00;
    updateScriptActor3dRotation(actor);
    spriteActorSetTimeScale(sprite, (u16)script->m76_timeScale);
}

/* The match's looks, once the field is up: the far side's on the opponent's
 * actor, a card player's for the near side on the leader's. */
static void cardsLooks(void) {
    s32 terms;
    s32 near;
    s32 far;
    s32 slot;

    if (cardsLooked) {
        return;
    }
    cardsLooked = 1;
    pcMinigameMatch(&terms);
    near = MINIGAME_TERMS_CHARACTER(terms, 0);
    far = MINIGAME_TERMS_CHARACTER(terms, 1);
    if (far >= 0 && far < MINIGAME_CHARACTERS) {
        for (slot = 0; slot < 3 && currentParty[slot] != far; slot++) {
        }
        if (slot < 3) {
            cardsLook(CARDS_OPPONENT, far, slot);
            /* the party is the two sides' (minigame.c): the script counts one member, and asks nobody who plays */
            setVar(CARDS_PARTY_SECOND, 255);
            pcArenaLog("minigame: the far side looks like character %d (the party's place %d)", far, slot);
        }
    } else if (far >= MINIGAME_CHARACTERS && far - MINIGAME_CHARACTERS != MINIGAME_TERMS_OPPONENT(terms)) {
        cardsLook(CARDS_OPPONENT, far, 0);
        pcArenaLog("minigame: the far side looks like card player %d", far - MINIGAME_CHARACTERS);
    }
    if (near >= MINIGAME_CHARACTERS && partyFieldActorIds[0] != 0xFF) {
        cardsNear = partyFieldActorIds[0];
        cardsLook(cardsNear, near, 0);
        pcArenaLog("minigame: the near side (actor %d) looks like card player %d", cardsNear, near - MINIGAME_CHARACTERS);
    }
}


/* A card player's look on the near side: its first step under the player's
 * pad, for the log (a character's run at the table, which the look moves
 * at: minigame.c gives it Fei's actor). */
static void cardsNearStep(void) {
    sFieldScriptEntity* e;
    s32 dx;
    s32 dz;

    if (cardsNear <= 0 || cardsNear >= g_totalActors || fieldSceneState.m290_actorArray == NULL || cardsNearLogged == 2) {
        return;
    }
    e = fieldSceneState.m290_actorArray[cardsNear].m4C_scriptEntity;
    dx = e->m20_position.vx - cardsNearAt[0];
    dz = e->m20_position.vz - cardsNearAt[1];
    cardsNearAt[0] = e->m20_position.vx;
    cardsNearAt[1] = e->m20_position.vz;
    if (cardsNearLogged == 1 && e->mEA_forcedAnimation == CARDS_WALK && (dx != 0 || dz != 0)) {
        cardsNearLogged = 2;
        pcArenaLog("minigame: the near side's card player steps %d,%d (1/256), at vblank %u", dx / 256, dz / 256, hwVSyncCount());
    }
    if (cardsNearLogged == 0) {
        cardsNearLogged = 1; /* the place is read */
    }
}

/* This screen's player (1 or 2). With no second controller the other side
 * is the game's own COM or nobody. The metronome has one actor for both. */
static s32 minigameMarkActor(s32 side) {
    s32 terms;
    s32 game;
    s32 field = fieldMapNumber & 0xFFF;
    s32 actor;
    const sFieldEntity* e;

    if (side != 1 && side != 2) {
        return -1;
    }
    game = pcMinigameMatch(&terms);
    if (game < 0 || MINIGAME_TERMS_COM(terms, side - 1) || (side == 2 && !MINIGAME_TERMS_TWO_PLAYERS(terms))) {
        return -1;
    }
    if (game == MINIGAME_CARDS && field == CARDS_FIELD) {
        actor = side == 1 ? g_playerControlledActor : CARDS_OPPONENT;
    } else if (game == MINIGAME_RPS && field == RPS_FIELD) {
        actor = side == 1 ? g_playerControlledActor : RPS_HUSBAND;
    } else if ((game == MINIGAME_POP && field == POP_FIELD) || (game == MINIGAME_BALLOONS && field == BALLOONS_FIELD)) {
        actor = side == 1 ? g_playerControlledActor : secondWalker();
    } else {
        return -1;
    }
    if (actor < 0 || actor >= g_totalActors || fieldSceneState.m290_actorArray == NULL) {
        return -1;
    }
    e = &fieldSceneState.m290_actorArray[actor];
    return (e->m58_flags & 0x20) || e->m4C_scriptEntity == NULL ? -1 : actor;
}

/* Project the head here: a point that differs between the two screens
 * must never touch the game's GTE registers. */
static void minigameMark(void) {
    s32 actor = minigameMarkActor(pcVersusPerspective());
    const MATRIX* view = &fieldSceneState.m1E4_projectionMatrix;
    const sFieldEntity* e;
    double x, y, z, camera[3], scale;
    s32 i;

    if (actor < 0) {
        minigameMarkClear();
        return;
    }
    e = &fieldSceneState.m290_actorArray[actor];
    x = e->mC_matrix.t[0];
    y = (double)e->mC_matrix.t[1] - (u16)e->m4C_scriptEntity->m18_boundingVolume[1];
    z = e->mC_matrix.t[2];
    for (i = 0; i < 3; i++) {
        camera[i] = (view->m[i][0] * x + view->m[i][1] * y + view->m[i][2] * z) / 4096.0 + view->t[i];
    }
    if (camera[2] <= 0) {
        minigameMarkClear();
        return;
    }
    scale = fieldSceneState.m178_sceneSCRZ / camera[2];
    minigameMarkSet((float)(SCREEN_W / 2 + camera[0] * scale), (float)(SCREEN_H / 2 + camera[1] * scale),
                    hwVSyncCount());
}

void pcMinigameFieldTick(void) {
    s32 game;
    s32 sound;
    s32 d;

    if (over == 0) {
        game = pcMinigameMatch(NULL);
        comPlay(game);
        if (game == MINIGAME_CARDS) {
            cardsLooks();
            cardsNearStep();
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
        if (over == 0) {
            minigameMark();
        }
        return;
    }
    minigameMarkClear();
    if (over == 1) {
        if (!openPrompt()) {
            return;
        }
        over = 2;
    }
    if (window >= 0 && window < 4) {
        gDialogWindows[window].m40A_waitIconDelay = 0x40; /* the wait icon's delay never runs out: no press closes this window */
    }
    promptUpdate();
    d = pcArenaPromptStep(&sound); /* (the field's own choices make no sound either) */
    if (d == PC_PROMPT_REMATCH) {
        pcArenaMatchRematch();
        softReboot();
    } else if (d == PC_PROMPT_LEAVE) {
        pcArenaMatchLeave(); /* the game is taken back at a vblank: the field draws on until then */
    }
}
