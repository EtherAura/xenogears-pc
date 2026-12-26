/* A Battling match's end (game/battling/arena.c): whose win brings the winner's screen, in every game mode, with and
 * without a Battle arena match; the screens that ask Rematch / Leave; what Rematch hands to Battling's next start, and
 * where that start finds its two Gears in the Gear select's list; and that the question's words stand clear of the
 * result's. The question itself is main/arena.c's (arenaprompttest), a stand-in here. */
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
static int players = 1;
static int rematches, leaves, resets;
static int lowest;               /* the lowest line of the question's words */

int pcArenaMatchOn(void) { return match; }
void pcArenaLog(const char* fmt, ...) { (void)fmt; }
void pcArenaMatchRematch(void) { rematches++; }
void pcArenaMatchLeave(void) { leaves++; }
void softReboot(void) { resets++; }
void playBattlingSfx(s32 id) { (void)id; }

int pcArenaPromptActive(void) { return asking; }
void pcArenaPromptBegin(int alone) {
    asking = 1;
    asked++;
    solo = alone;
}
int pcArenaPromptStep(int* sound) {
    *sound = PC_PROMPT_SOUND_NONE;
    return decision;
}
int pcArenaPromptState(int* pick, int* ready, int* count) {
    memset(pick, 0, 2 * sizeof *pick);
    memset(ready, 0, 2 * sizeof *ready);
    *count = players;
    return 1;
}

void setBattlingTextPos(s32 x, s32 y) {
    battlingTextX = (s16)x;
    battlingTextY = (s16)y;
}
void setBattlingTextScale(s32 scale) { battlingTextScale = scale; }
void setBattlingTextBlinkYellow(s32 on) { (void)on; }
s32 getBattlingTextWidth(u8* str) { return (s32)strlen((char*)str) * 20; }
void printBattlingText(u8* str) { /* the font's glyphs are 18 lines high, its lines 20 apart */
    battlingGlyphCount += (s32)strlen((char*)str);
    if (battlingTextY + 18 > lowest) lowest = battlingTextY + 18;
    battlingTextY += 20;
}
void pcWideBattlingGlyphs(s32 first, s32 count, s32 side) { (void)first; (void)count; (void)side; }
void AddPrim(void* ot, void* p) { (void)ot; (void)p; }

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

/* Rematch: the same match, whoever won it, and again after it (its entry 4 with RUBBER BAND on, else 3); Leave: the
 * platform's, no new start. */
static void answers(void) {
    static const u8 matchTypes[MODES] = {[P1_VS_COM] = 4, [P1_VS_P2] = 3, [COM_VS_COM] = 5};
    int k;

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
                decision = k < 3 ? PC_PROMPT_REMATCH : PC_PROMPT_LEAVE;
                EXPECT(pcArenaBattlingVictory() == 1);
                if (k < 3) {
                    EXPECT(rematches == 1 && resets == 1 && leaves == 0);
                    EXPECT(battlingEntryParams == (k > 0 ? 4 : 3) && battlingEntryMatchType == matchTypes[mode]);
                    EXPECT(battlingEntryGear1 == 7 && battlingEntryGear2 == 48);
                    EXPECT(battlingEntryWinsNeeded == 2 && battlingEntryComLevel == 1);
                } else {
                    EXPECT(leaves == 1 && rematches == 0 && resets == 0 && battlingEntryParams == 1);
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

int main(void) {
    winner();
    answers();
    gears();
    words();
    hostile();
    if (failures) {
        fprintf(stderr, "battlingendtest: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("battlingendtest: ok, %d checks\n", checks);
    return 0;
}
