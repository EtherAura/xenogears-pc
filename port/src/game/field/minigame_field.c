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
 */
#include "common.h"
#include "psyq.h"
#include "field/field.h"
#include "main/dialog.h"
#include "pc_arena.h"
#include "pc_backlog.h"
#include "pc_game.h"
#include "pc_host.h"
#include "pc_minigame.h"

#define CARDS_PHASE 0x42E /* 3 play, 6 the game is over (the result handler runs) */
#define CARDS_PLAYER_OUT 0x456
#define CARDS_OPPONENT_OUT 0x454

enum { RESULT_NONE, RESULT_PLAYER1, RESULT_OPPONENT, RESULT_DRAW };

#define SCREEN_W 0x140
#define SCREEN_H 0xE0
#define HEAD 20 /* the result's line */
#define FADE_IN 30 /* frames */

extern DialogWindow gDialogWindows[4];
extern s32 g_frameOddOrEven;
s32 getVariable(s32 varIndex);
void setVar(s32 varIndex, s32 value);
s32 findFreeDialogWindow(void);
s32 allocateDialogWindow(void);
s32 createDialogWindow(s16 x, s16 y, s32 dialogIndex, s32 windowIndex, s32 width, s32 height, s32 fieldActorId,
                       s32 actorId, s32 mode, u32 flags, u32 flags2);
void flagWindowOpenBF(s32 bit);
void setupRGBFaderSlot0_fadeIn(s32 steps);
void softReboot(void); /* src/main/kernel.c */

static s32 over;   /* the script asked to leave the field: 1 the prompt is due, 2 it is up */
static s32 result; /* RESULT_* */
static s32 window; /* the prompt's dialogue window */
static u8 text[HEAD + 2 * (PC_PROMPT_CHARS + 1) + 2];
static s32 shownPick[2];
static s32 shownReady[2];

/* The minigame's result as its script left it. */
static s32 readResult(s32 game) {
    if (game == MINIGAME_CARDS) {
        s32 player = getVariable(CARDS_PLAYER_OUT) == 1;
        s32 opponent = getVariable(CARDS_OPPONENT_OUT) == 1;
        return player && opponent ? RESULT_DRAW : player ? RESULT_PLAYER1 : opponent ? RESULT_OPPONENT : RESULT_NONE;
    }
    return RESULT_NONE;
}

int pcMinigameHoldsFieldChange(void) {
    s32 game = pcMinigameMatch(NULL);

    if (game < 0) {
        return 0;
    }
    if (over == 0) {
        over = 1;
        result = readResult(game);
        pcArenaLog("minigame over at vblank %u: result %d (1 player 1, 2 the opponent, 3 a draw, 0 none)",
                   hwVSyncCount(), result);
    }
    return 1;
}

int pcMinigamePromptOn(void) {
    return over == 2;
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
    s32 pick[2];
    s32 ready[2];
    s32 players;
    s32 n;
    s32 p;

    n = pcArenaPromptWord(text, HEAD, heads[result]);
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

/* The prompt begins in a free window, in the middle of the screen. */
static s32 openPrompt(void) {
    s32 pick[2];
    s32 ready[2];
    s32 players;
    s32 lines;
    s32 units;
    s32 x;
    s32 y;

    if (findFreeDialogWindow() != 0) {
        return 0; /* the script's own windows hold all four: once one closes */
    }
    pcArenaPromptBegin(1); /* against the COM: player 1 alone */
    pcArenaPromptState(pick, ready, &players);
    buildText();
    lines = players + (result != RESULT_NONE);
    units = pcArenaPromptChars() * 2 + 1; /* a narrow character is 2 of the window's 4-pixel units */
    x = (SCREEN_W - (units * 4 + 0x10)) / 2;
    y = (SCREEN_H - (lines * 14 + 0x10)) / 2;
    window = allocateDialogWindow();
    gDialogWindows[window].m40C_flags = 1;
    /* placed (mode 3), by the field's first actor, with no portrait (2) and never closed for its speaker (1) */
    createDialogWindow(x, y + 8, 0, window, units, lines, 0, 0, 3, 3, 0);
    flagWindowOpenBF(window);
    pcFieldDialogWide(window, x, x, units);
    gDialogWindows[window].mA8_dialogPointer = text;
    gDialogWindows[window].m18_text.m68_charsPerStep = 0xFF; /* a whole line a step */
    if (pcBacklogIgnore) pcBacklogIgnore(&gDialogWindows[window].m18_text); /* the port's prompt: not the game's text */
    setupRGBFaderSlot0_fadeIn(FADE_IN); /* a result's fade to black covers the windows too: the field as the game ended it, back */
    return 1;
}

/* The window again with the lines as they are now, when they changed and the
 * last text is printed. */
static void promptUpdate(void) {
    DialogWindow18* p = &gDialogWindows[window].m18_text;
    OTag scratch = 0; /* the steps' sprites go here; the frame's draw links them again */
    s32 pick[2];
    s32 ready[2];
    s32 players;
    s32 i;
    s32 changed = 0;

    if (pcArenaPromptState(pick, ready, &players) != 1 || gDialogWindows[window].m408_openAnimationCounter != 0 ||
        !(p->m10_flags & 8)) {
        return;
    }
    for (i = 0; i < players; i++) {
        changed |= pick[i] != shownPick[i] || ready[i] != shownReady[i];
    }
    if (!changed) {
        return;
    }
    buildText();
    resetDialogWindow18(p);
    if (p->m82_queueCount == 0) {
        addDialogWindowsToOTSub2(p, text);
    }
    for (i = 0; i < 8 && !(p->m10_flags & 8); i++) {
        updateAndRenderTextForDialogWindow(p, &scratch, g_frameOddOrEven);
    }
}

/* XG_MINIGAME_END: the game's end as its own script writes it (the card
 * game's end test, actor 16: whose cards are gone, then the phase), once the
 * game is being played, where that test runs ("Start!" waits for a press). */
static void endAsked(void) {
    s32 r;

    if (pcMinigameMatch(NULL) != MINIGAME_CARDS || getVariable(CARDS_PHASE) != 3 || (r = pcMinigameEndAsked()) == 0) {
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

void pcMinigameFieldTick(void) {
    s32 sound;
    s32 d;

    if (over == 0) {
        endAsked();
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
