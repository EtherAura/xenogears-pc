/* A Battling match's end (game/battling/arena.c): whose win brings the winner's screen, in every game mode, with and
 * without a Battle arena match; the screens that ask Rematch / Leave, and their sounds; what Rematch hands to Battling's
 * next start, and in what order, and where that start finds its two Gears in the Gear select's list; that the question's
 * words stand clear of the result's; and that drawing them leaves the game's own text as it was, with polygons of their
 * own for each display buffer. Also a match's start in the mode the menu asked for, and the modes where pad 2 has a
 * player. The question itself is main/arena.c's (arenaprompttest), a stand-in here; the match's music is
 * battlingsongtest's. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "common.h"
#include "psyq.h"
#include "battling/battling.h"
#include "pc_arena.h"

static int checks, failures;
static int mode, match, com; /* the case, for a failure's line */
#define CHECK_CONTEXT fprintf(stderr, "mode %d, match %d, COM %d: ", mode, match, com)
#include "test/check.h"

/* ---- the game's data ---- */

u8 battlingEntryParams, battlingEntryMatchType, battlingEntryGear1, battlingEntryGear2;
u8 battlingEntryWinsNeeded, battlingEntryComLevel;
s32 battlingGameMode;
u8 battlingRubberBandMode;
BattlingGear battlingGear1, battlingGear2;
BattlingSettings battlingSettings;
BattlingMenu battlingMenus[8];
BattlingGearEntry battlingGearEntries[49];
BattlingGearEntry** battlingGearList;
s32 battlingGearListCount;
u8 battlingBonusGearUnlocked;
s32 battlingSelectedGear1, battlingSelectedGear2, battlingPrevSelectedGear1, battlingPrevSelectedGear2;
POLY_FT4* battlingGlyphPolys[2];
s32 battlingGlyphCount;
s32 battlingTextScale;
s16 battlingTextX, battlingTextY;
u8 battlingTextR, battlingTextG, battlingTextB;
u8 battlingBufferIndex;
OTag* battlingCurrentOt;

/* ---- the game's functions, and the question ---- */

static int asking, asked, solo;  /* the question is up; how often it was asked; one player decides alone */
static int decision;             /* the players' next answer, PC_PROMPT_* */
static int stepSound = PC_PROMPT_SOUND_NONE; /* and that step's sound */
static int state = 1;            /* the question's: 1 they choose, 2 and 3 it is decided */
static int players = 1;
static int picks[2], readies[2];
static int askedMode, askedLevel; /* the mode the menu asked for, and its COM level */
static int rematches, leaves, resets;
static u8 told[6];               /* the six entry bytes, as they were when the platform was told of a rematch */
static char calls[80];           /* what was asked of the game and the platform, in order */
#define CALLED(...) snprintf(calls + strlen(calls), sizeof calls - strlen(calls), __VA_ARGS__)
static int lowest;               /* the lowest line of the question's words */

enum { ROOM = 101 };             /* a frame's glyphs at most (drawBattlingChar), and the question's own polygons */
static POLY_FT4* gamePolys;      /* the game's polygons, as the question's drawing found them, */
static int gameRoom;             /* and how many of them the case has */
static void *added[ROOM], *addedTo[ROOM]; /* the polygons drawn, and their ordering tables */
static int addedCount;

int pcArenaMatchOn(void) { return match; }
void pcArenaLog(const char* fmt, ...) { (void)fmt; }
void pcArenaMatchRematch(void) { /* an online session's platform keeps the entry bytes here */
    const u8 now[6] = {battlingEntryParams, battlingEntryMatchType,  battlingEntryGear1,
                       battlingEntryGear2,  battlingEntryWinsNeeded, battlingEntryComLevel};

    memcpy(told, now, sizeof told);
    rematches++;
    CALLED("rematch;");
}
void pcArenaMatchLeave(void) {
    leaves++;
    CALLED("leave;");
}
void softReboot(void) {
    resets++;
    CALLED("reboot;");
}
void playBattlingSfx(s32 id) { CALLED("sound %#x;", id); }
void startBattlingGearSelect(s32 m) { CALLED("Gear select %d;", m); }
int pcArenaBattlingModeAsked(int* level) {
    *level = askedLevel;
    return askedMode;
}

int pcArenaPromptActive(void) { return asking; }
void pcArenaPromptBegin(int alone) {
    asking = 1;
    asked++;
    solo = alone;
}
int pcArenaPromptStep(int* sound) {
    *sound = stepSound;
    return decision;
}
int pcArenaPromptState(int* pick, int* ready, int* count) {
    memcpy(pick, picks, sizeof picks);
    memcpy(ready, readies, sizeof readies);
    *count = players;
    gamePolys = battlingGlyphPolys[battlingBufferIndex & 1];
    return state;
}

void setBattlingTextPos(s32 x, s32 y) {
    battlingTextX = (s16)x;
    battlingTextY = (s16)y;
}
void setBattlingTextScale(s32 scale) { battlingTextScale = scale; }
void setBattlingTextBlinkYellow(s32 on) { /* a yellow of the blink, or white */
    battlingTextR = on ? 0x80 : 0xFF;
    battlingTextG = 0xFF;
    battlingTextB = on ? 0 : 0xFF;
}
s32 getBattlingTextWidth(u8* str) { return (s32)strlen((char*)str) * 20; }
void printBattlingText(u8* str) { /* the font's glyphs are 18 lines high, its lines 20 apart */
    POLY_FT4* polys = battlingGlyphPolys[battlingBufferIndex & 1];
    int room = polys == gamePolys ? gameRoom : ROOM;

    for (; *str != 0; str++) {
        if (battlingGlyphCount < 0 || battlingGlyphCount >= room) {
            EXPECTF(0, "no room for glyph %d", battlingGlyphCount);
            break;
        }
        polys[battlingGlyphCount++].u0 = *str; /* the character itself, to be read back */
    }
    if (battlingTextY + 18 > lowest) lowest = battlingTextY + 18;
    battlingTextY += 20;
}
void pcWideBattlingGlyphs(s32 first, s32 count, s32 side) { (void)first; (void)count; (void)side; }
void AddPrim(void* ot, void* p) {
    if (addedCount < ROOM) {
        added[addedCount] = p;
        addedTo[addedCount] = ot;
    }
    addedCount++;
}

/* ---- the checks ---- */

enum { MENU, P1_VS_COM, P1_VS_P2, COM_VS_COM, PRACTICE, TUTORIAL, DEMO, MODES }; /* battlingGameMode */

/* What a win brings, by game mode and match (0 none, 1 a local match, 2 an online session): the winner's screen for
 * the COM's Gear too, or a person's alone, as on the PlayStation. */
static const u8 comShown[MODES][3] = {
    [MENU] = {0, 0, 0},     [P1_VS_COM] = {0, 1, 1}, [P1_VS_P2] = {0, 1, 1}, [COM_VS_COM] = {0, 1, 1},
    [PRACTICE] = {0, 0, 0}, [TUTORIAL] = {0, 0, 0},  [DEMO] = {0, 0, 0},
};

static void winner(void) {
    for (mode = 0; mode < MODES; mode++) {
        for (match = 0; match < 3; match++) {
            battlingGameMode = mode;
            com = 0;
            EXPECT(pcArenaBattlingWinnerScreen(com) == 1);
            com = 1;
            EXPECT(pcArenaBattlingWinnerScreen(com) == comShown[mode][match]);
            /* the winner's screen asks in the same cases, so no COM's Gear stands there without the question */
            asking = asked = 0;
            decision = PC_PROMPT_WAIT;
            EXPECT(pcArenaBattlingVictory() == comShown[mode][match]);
            EXPECT(asked == comShown[mode][match]);
            if (asked) EXPECT(solo == (mode != P1_VS_P2));
        }
    }
}

/* Rematch: the same match, whoever won it, and again after it (its entry 4 with RUBBER BAND on, else 3), all six entry
 * bytes written before the platform is told, and that before the soft reset; Leave: the platform's, no new start, and
 * no entry byte written. */
static void answers(void) {
    static const u8 matchTypes[MODES] = {[P1_VS_COM] = 4, [P1_VS_P2] = 3, [COM_VS_COM] = 5};
    static u8* const afterKind[5] = {&battlingEntryMatchType, &battlingEntryGear1, &battlingEntryGear2,
                                     &battlingEntryWinsNeeded, &battlingEntryComLevel};
    int k, i;

    for (mode = P1_VS_COM; mode <= COM_VS_COM; mode++) {
        for (match = 1; match < 3; match++) {
            for (k = 0; k < 4; k++) { /* three rematches, the winner another each time; then Leave */
                com = k & 1;
                battlingGameMode = mode;
                battlingGear1.m909_gearId = 7;
                battlingGear2.m909_gearId = 48;
                battlingGear1.mF2_wins = com ? 1 : 2;
                battlingGear2.mF2_wins = com ? 2 : 1;
                battlingSettings.m5_p1Com = mode == COM_VS_COM;
                battlingSettings.m6_p2Com = mode != P1_VS_P2;
                battlingSettings.m7_winsNeeded = 2;
                battlingSettings.m0_comLevel = 1;
                battlingRubberBandMode = k > 0;
                battlingEntryParams = 1; /* the menu's, a rematch's too once taken */
                battlingEntryMatchType = battlingEntryGear1 = battlingEntryGear2 = 0;
                battlingEntryWinsNeeded = battlingEntryComLevel = 0;
                asking = rematches = leaves = resets = 0;
                decision = PC_PROMPT_WAIT;
                EXPECT(pcArenaBattlingVictory() == 1 && !rematches && !leaves && !resets && battlingEntryParams == 1);
                for (i = 0; i < 5; i++) *afterKind[i] = 101 + i; /* values no answer writes */
                memset(told, 0xEE, sizeof told);                 /* nor this one */
                calls[0] = 0;
                decision = k < 3 ? PC_PROMPT_REMATCH : PC_PROMPT_LEAVE;
                EXPECT(pcArenaBattlingVictory() == 1);
                EXPECTF(!strcmp(calls, k < 3 ? "rematch;reboot;" : "leave;"), "calls: %s", calls);
                if (k < 3) {
                    const u8 entry[6] = {k > 0 ? 4 : 3, matchTypes[mode], 7, 48, 2, 1};

                    for (i = 0; i < 6; i++) EXPECTF(told[i] == entry[i], "entry byte %d told as %d", i, told[i]);
                    EXPECT(rematches == 1 && resets == 1 && leaves == 0);
                    EXPECT(battlingEntryParams == (k > 0 ? 4 : 3) && battlingEntryMatchType == matchTypes[mode]);
                    EXPECT(battlingEntryGear1 == 7 && battlingEntryGear2 == 48);
                    EXPECT(battlingEntryWinsNeeded == 2 && battlingEntryComLevel == 1);
                } else {
                    EXPECT(leaves == 1 && rematches == 0 && resets == 0 && battlingEntryParams == 1);
                    for (i = 0; i < 5; i++) EXPECTF(*afterKind[i] == 101 + i, "entry byte %d is %d", i + 1, *afterKind[i]);
                }
            }
        }
    }
}

/* A rematch's start: the Gear select's list as Battling built it, and the two Gears' places in it. */
static void gears(void) {
    /* the Gears the story allows at its start (both discs), and every one */
    static const u8 story[] = {0, 1, 2, 3, 5, 17, 18, 19, 20, 21, 23, 24, 25, 26, 27, 28, 29};
    static const struct {
        u8 gear1, gear2;   /* the match's */
        u8 all;            /* every Gear is listed */
        u8 place1, place2; /* where the Gear select has them */
        u8 count;          /* the list then */
        u8 bonus;          /* Argento counts as listed */
    } c[] = {
        {0, 1, 0, 0, 1, 17, 0},      /* a number is its place at the list's start only */
        {17, 5, 0, 5, 4, 17, 0},
        {29, 29, 0, 16, 16, 17, 0},  /* the same Gear on both sides */
        {48, 17, 1, 48, 17, 49, 1},
        {22, 0, 1, 22, 0, 49, 1},
        {48, 3, 0, 17, 3, 18, 0},    /* not listed any more: at the end */
        {30, 48, 0, 17, 18, 19, 0},
        {48, 48, 0, 17, 17, 18, 0},
        {22, 1, 0, 17, 1, 18, 1},    /* Argento too, and it is not listed again */
    };
    static BattlingGearEntry* list[49 + 1];
    int i, k;

    mode = COM_VS_COM;
    match = 1;
    com = 0;
    for (i = 0; i < 49; i++) {
        battlingGearEntries[i].m0_id = i;
    }
    for (k = 0; k < (int)(sizeof c / sizeof c[0]); k++) {
        memset(list, 0, sizeof list);
        battlingGearList = list;
        battlingGearListCount = c[k].all ? 49 : (int)sizeof story;
        battlingBonusGearUnlocked = c[k].all;
        for (i = 0; i < battlingGearListCount; i++) {
            list[i] = &battlingGearEntries[c[k].all ? i : story[i]];
        }
        battlingEntryGear1 = c[k].gear1;
        battlingEntryGear2 = c[k].gear2;
        battlingSelectedGear1 = battlingPrevSelectedGear1 = c[k].gear1; /* loadBattlingPortraitPair */
        battlingSelectedGear2 = battlingPrevSelectedGear2 = c[k].gear2;
        pcArenaBattlingRematchGears();
        EXPECTF(battlingSelectedGear1 == c[k].place1 && battlingSelectedGear2 == c[k].place2, "Gears %d and %d at %d and %d",
                c[k].gear1, c[k].gear2, battlingSelectedGear1, battlingSelectedGear2);
        EXPECT(battlingPrevSelectedGear1 == battlingSelectedGear1 && battlingPrevSelectedGear2 == battlingSelectedGear2);
        EXPECT(battlingGearListCount == c[k].count && battlingBonusGearUnlocked == c[k].bonus);
        EXPECT(list[c[k].place1] == &battlingGearEntries[c[k].gear1] && list[c[k].place2] == &battlingGearEntries[c[k].gear2]);
        EXPECT(list[c[k].count] == NULL);
    }
}

/* The question's words end above the result (updateBattlingVictoryScreen: its first line at 0x86 against the COM, where
 * it has a LEVEL line, else 0x9A), one player's and two players'. */
static void words(void) {
    POLY_FT4 sentinel;
    decision = PC_PROMPT_WAIT;
    com = 0;
    for (mode = P1_VS_COM; mode <= COM_VS_COM; mode++) {
        for (match = 1; match < 3; match++) {
            for (players = 1; players <= 2; players++) {
                battlingGameMode = mode;
                battlingGlyphPolys[0] = &sentinel;
                battlingGlyphCount = 40; /* the game's own so far: they stay */
                lowest = 0;
                EXPECT(pcArenaBattlingVictory() == 1);
                EXPECTF(lowest < (mode == P1_VS_COM ? 0x86 : 0x9A), "%d players' words end at line %d", players, lowest);
                EXPECT(battlingGlyphPolys[0] == &sentinel);
                EXPECT(battlingGlyphCount == 40);
            }
        }
    }
    players = 1;
}

/* Hostile restored values (Gear IDs >= 49, full/invalid Gear list count, NULL list, buffer index >= 2)
 * must not index past battlingGearEntries, battlingGearList, or promptGlyphs. */
static void hostile(void) {
    static BattlingGearEntry* list[49];
    POLY_FT4 sentinel;
    int i;

    for (i = 0; i < 49; i++) {
        battlingGearEntries[i].m0_id = (u8)i;
        list[i] = &battlingGearEntries[i];
    }
    /* Out-of-range Gear IDs with a full 49-entry list must not overflow either table. */
    battlingGearList = list;
    battlingGearListCount = 49;
    battlingEntryGear1 = 200;
    battlingEntryGear2 = 49;
    pcArenaBattlingRematchGears();
    EXPECT(battlingSelectedGear1 == 0 && battlingSelectedGear2 == 0);
    EXPECT(battlingGearListCount == 49);

    /* Unlisted valid Gear when list is already full (49) must not append past slot 48. */
    battlingGearEntries[48].m0_id = 0;
    battlingEntryGear1 = 48;
    battlingEntryGear2 = 200;
    pcArenaBattlingRematchGears();
    EXPECT(battlingSelectedGear1 == 0 && battlingSelectedGear2 == 0);
    EXPECT(battlingGearListCount == 49);
    battlingGearEntries[48].m0_id = 48;

    /* Negative or oversized count, or NULL list, must clamp cleanly. */
    battlingGearListCount = -5;
    battlingEntryGear1 = 3;
    battlingEntryGear2 = 250;
    pcArenaBattlingRematchGears();
    EXPECT(battlingSelectedGear1 == 0 && battlingSelectedGear2 == 0);
    EXPECT(battlingGearListCount == 1 && list[0] == &battlingGearEntries[3]);

    battlingGearListCount = 999;
    battlingEntryGear1 = 200;
    battlingEntryGear2 = 200;
    pcArenaBattlingRematchGears();
    EXPECT(battlingSelectedGear1 == 0 && battlingSelectedGear2 == 0);

    battlingGearList = NULL;
    battlingGearListCount = 10;
    battlingEntryGear1 = 5;
    battlingEntryGear2 = 200;
    pcArenaBattlingRematchGears();
    EXPECT(battlingSelectedGear1 == 0 && battlingSelectedGear2 == 0);

    /* Hostile battlingGear1/2.m909_gearId on rematch clamps to 0; buffer index >= 2 stays in 0..1. */
    battlingGameMode = P1_VS_COM;
    match = 1;
    decision = PC_PROMPT_REMATCH;
    battlingGear1.m909_gearId = 200;
    battlingGear2.m909_gearId = 49;
    battlingBufferIndex = 201;
    battlingGlyphPolys[1] = &sentinel;
    battlingGlyphCount = 0;
    EXPECT(pcArenaBattlingVictory() == 1);
    EXPECT(battlingEntryGear1 == 0 && battlingEntryGear2 == 0);
    EXPECT(battlingGlyphPolys[1] == &sentinel);
    battlingBufferIndex = 0;
}

/* Each of the question's sounds is Battling's own for it; a step without one is silent. */
static void sounds(void) {
    static const char* const played[] = {
        [PC_PROMPT_SOUND_NONE] = "",
        [PC_PROMPT_SOUND_MOVE] = "sound 0x1e;",
        [PC_PROMPT_SOUND_CONFIRM] = "sound 0x21;",
        [PC_PROMPT_SOUND_CANCEL] = "sound 0x24;",
    };

    mode = battlingGameMode = P1_VS_P2;
    match = 1;
    com = 0;
    decision = PC_PROMPT_WAIT;
    for (stepSound = PC_PROMPT_SOUND_NONE; stepSound <= PC_PROMPT_SOUND_CANCEL; stepSound++) {
        calls[0] = 0;
        EXPECT(pcArenaBattlingVictory() == 1);
        EXPECTF(!strcmp(calls, played[stepSound]), "step sound %d, calls: %s", stepSound, calls);
    }
    stepSound = PC_PROMPT_SOUND_NONE;
}

/* The question's drawing at its most, both players ready: polygons of its own in this frame's ordering table, with the
 * game's polygons and text state as they were, in both display buffers, and none of one buffer's polygons in the
 * other's frame. Once it is decided, nothing is drawn. */
static void drawing(void) {
    static const char glyphs[] = "READYPLAYER1REMATCHLEAVEREADYPLAYER2REMATCHLEAVE";
    static POLY_FT4 game[2][ROOM], before[2][ROOM];
    OTag tables[2];
    void* first[48]; /* the polygons added for buffer 0 */
    int buf, i, k, astray, games, shared;

    mode = battlingGameMode = P1_VS_P2;
    match = 1;
    com = 0;
    decision = PC_PROMPT_WAIT;
    players = 2;
    picks[1] = readies[0] = readies[1] = 1;
    gameRoom = ROOM;
    memset(game, 0x5A, sizeof game);
    memcpy(before, game, sizeof game);
    battlingCurrentOt = &tables[1];
    for (state = 1; state <= 2; state++) {
        for (buf = 0; buf < 2; buf++) {
            char text[ROOM + 1] = "";

            battlingBufferIndex = buf;
            battlingGlyphPolys[0] = game[0];
            battlingGlyphPolys[1] = game[1];
            battlingGlyphCount = 40; /* none of these is what the drawing leaves behind */
            battlingTextScale = 0x123;
            battlingTextX = 0x155;
            battlingTextY = 0x99;
            battlingTextR = 0x11;
            battlingTextG = 0x22;
            battlingTextB = 0x33;
            addedCount = astray = games = 0;
            EXPECT(pcArenaBattlingVictory() == 1);
            for (i = 0; i < addedCount && i < ROOM; i++) {
                astray += addedTo[i] != &tables[1];
                games += (uintptr_t)added[i] - (uintptr_t)game < sizeof game;
                text[i] = ((POLY_FT4*)added[i])->u0;
            }
            EXPECTF(addedCount == (state == 1 ? 48 : 0), "state %d, buffer %d: %d glyphs", state, buf, addedCount);
            EXPECTF(!strcmp(text, state == 1 ? glyphs : ""), "state %d, buffer %d: %s", state, buf, text);
            EXPECTF(!astray && !games, "%d in another table, %d of the game's", astray, games);
            if (state == 1 && buf == 0) memcpy(first, added, sizeof first);
            if (state == 1 && buf == 1) {
                for (i = shared = 0; i < 48; i++) {
                    for (k = 0; k < 48; k++) shared += added[i] == first[k];
                }
                EXPECTF(!shared, "%d of buffer 0's polygons in buffer 1's frame", shared);
            }
            EXPECT(!memcmp(game, before, sizeof game));
            EXPECT(battlingGlyphPolys[0] == game[0] && battlingGlyphPolys[1] == game[1]);
            EXPECT(battlingGlyphCount == 40 && battlingTextScale == 0x123);
            EXPECT(battlingTextX == 0x155 && battlingTextY == 0x99);
            EXPECT(battlingTextR == 0x11 && battlingTextG == 0x22 && battlingTextB == 0x33);
        }
    }
    state = players = 1;
    picks[1] = readies[0] = readies[1] = gameRoom = 0;
    battlingBufferIndex = 0;
}

/* A match's start in one of BONUS BATTLING's three modes: its Gear select, once, with the menus behind it on that mode.
 * No mode asked for (0), or another's number: Battling's main menu, nothing changed. */
static void openMode(void) {
    static const char* const started[] = {"", "Gear select 1;", "Gear select 2;", "Gear select 3;", ""};
    BattlingMenu menus[8];
    BattlingSettings settings;
    int i;

    match = 1;
    com = 0;
    askedLevel = 2;
    for (mode = MENU; mode <= PRACTICE; mode++) {
        askedMode = mode;
        battlingGameMode = MENU;
        battlingSettings.m0_comLevel = 9;
        for (i = 0; i < 8; i++) battlingMenus[i].m12_selected = 20 + i;
        memcpy(menus, battlingMenus, sizeof menus);
        memcpy(&settings, &battlingSettings, sizeof settings);
        if (mode >= P1_VS_COM && mode <= COM_VS_COM) {
            settings.m0_comLevel = 2;
            menus[3].m12_selected = 0;        /* the main menu: BONUS BATTLING */
            menus[4].m12_selected = mode - 1; /* BONUS BATTLING: the mode */
        }
        calls[0] = 0;
        pcArenaBattlingOpenMode();
        EXPECTF(!strcmp(calls, started[mode]), "calls: %s", calls);
        EXPECT(!memcmp(&settings, &battlingSettings, sizeof settings));
        EXPECT(!memcmp(menus, battlingMenus, sizeof menus));
    }
}

/* Pad 2 has a player in PLAYER1 VS PLAYER2, and in a PRACTICE whose Gear 2 is not the COM's. */
static void pad2(void) {
    static const u8 plays[MODES][2] = {[P1_VS_P2] = {1, 1}, [PRACTICE] = {1, 0}}; /* by m6_p2Com */
    int p2Com;

    match = com = 0;
    for (mode = 0; mode < MODES; mode++) {
        for (p2Com = 0; p2Com < 2; p2Com++) {
            battlingGameMode = mode;
            battlingSettings.m6_p2Com = p2Com;
            EXPECTF(pcBattlingPad2Playing() == plays[mode][p2Com], "m6_p2Com %d", p2Com);
        }
    }
}

int main(void) {
    winner();
    answers();
    gears();
    words();
    hostile();
    sounds();
    drawing();
    openMode();
    pad2();
    if (failures) {
        fprintf(stderr, "battlingendtest: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("battlingendtest: ok, %d checks\n", checks);
    return 0;
}
