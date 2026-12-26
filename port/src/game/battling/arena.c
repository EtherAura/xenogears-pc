/*
 * A Battle arena match in Battling (include/pc_arena.h): its music, and its
 * end's Rematch / Leave.
 *
 * The music (xg-htn.35.146). A field's session starts Battling as the
 * reception does, after the field has loaded the song (arena_field.c); a
 * match (one from the menu, which keeps the game it came from, or an online
 * session) starts it from the kernel (mode 4), where no field loads one, so
 * pMusic, which Battling plays (battlingMainTask: battlingPlaysOwnMusic is 0),
 * would be none. Here, before battlingMainTask (thread.c), the song is
 * loaded and started the way the field does it (src/field/f_8008083C.c
 * playMusic, updateMusicState2, playMusicSub): the field's music selector
 * for the song (its sample bank file 1C/13 + 2n, or none for one the
 * resident banks play; flag 1: the second resident bank, wdsFile3 here as
 * the kernel loaded it, makes room first), the bank, the score 1C/14 + 2n in
 * battleMusic, its instance started at full volume. The song is Battling's
 * own 0x0B unless the players chose another (pcArenaMusic). All of it reads
 * the disc and runs the game's own sound driver in the game's memory: both
 * games of a session do the same at the same frame.
 *
 * The end (xg-htn.35.142, .150): the winner's screen
 * (src/battling/bl_800725B0.c updateBattlingVictoryScreen) holds the players'
 * Rematch / Leave (port/src/game/main/arena.c) in a local match or an online
 * session, in place of the winner's confirm that ends it: the winning Gear
 * turns on, the result stays up, and the choice is drawn as that screen
 * draws its result (its 640-pixel-wide picture): Battling's font and text
 * (printBattlingText, the result's scale 0x1C0), left-aligned at the
 * result's edge, above it and left of the Gear: each player's name, then
 * REMATCH and LEAVE, the pick blinking yellow as a Battling menu's selected
 * item does (setBattlingTextBlinkYellow); a player who is ready has READY
 * after their name and the pick steady. Battling's text holds 100
 * glyphs a frame, which the result's text nearly fills: the prompt's glyphs
 * are polygons of their own, put in place of battlingGlyphPolys while it
 * prints, so the game's text is drawn as before. Only drawing: the choice is
 * the game's memory and pads. The game has that screen for a player's Gear
 * alone; after the COM's win it is back at its main menu at once
 * (battlingMainTask). A match has the screen for the COM's Gear too, so it
 * asks whoever won (pcArenaBattlingWinnerScreen, xg-l7i33).
 *
 * Rematch: the same two Gears again, as many wins needed, the same COM
 * level and RUBBER BAND, from the match's start: the game's soft reset into
 * Battling, its entry bytes (battlingEntryParams and the five after it,
 * main's data, which a soft reset keeps, as on the PS1, or in an online
 * session the platform keeps over it: port/src/system/arena.c; on the PC each
 * is an object of its own, so each is written by its name) asking for the
 * PC's own entry 3 (4 with RUBBER BAND on), the bout's mode without the menus
 * (src/battling/bl_80083DCC.c battlingMainTask, match type 3 PLAYER1 VS
 * PLAYER2, 4 PLAYER1 VS COM, 5 COM VS COM). Once taken it is the main menu's
 * entry (1), as in the match before it: the same Gears to choose from
 * (buildBattlingGearList; the two of the match are found there by
 * pcArenaBattlingRematchGears), the 4th and 5th rounds in their own light, and
 * GIVE UP back to the main menu.
 * Leave: the platform takes the game back (the kept game, or the session's
 * end). Against the COM, or COM against COM, player 1 decides alone. Without
 * a match, or in another mode than BONUS BATTLING's three, nothing changes.
 *
 * The mode (xg-9rjj.1): a match the menu asked for one of BONUS BATTLING's
 * modes (PLAYER1 VS COM, PLAYER1 VS PLAYER2, COM VS COM) starts at that
 * mode's Gear select, as BONUS BATTLING opens it, with the COM level the menu
 * chose; cancelling it goes back to BONUS BATTLING, on that mode. Otherwise
 * Battling starts at its main menu, as the reception starts it.
 */
#include "common.h"
#include "pc_retail_heap.h"
#include "psyq.h"
#include "main/filesystem.h"
#include "main/memory.h"
#include "main/sound.h"
#include "battling/battling.h"
#include "pc_arena.h"

#define ENTRY_REMATCH 3 /* battlingEntryParams[0]: neither the menu (1) nor a story fight (0 or 2), */
#define ENTRY_REMATCH_BAND 4 /* and with RUBBER BAND on */
#define MATCH_PVP 3     /* battlingEntryParams[1]: PLAYER1 VS PLAYER2 (the PC's) */
#define MATCH_PVC 4     /* PLAYER1 VS COM (the PC's) */
#define MATCH_CVC 5     /* COM VS COM (the PC's) */
#define MODE_PVC 1      /* battlingGameMode: BONUS BATTLING's PLAYER1 VS COM, */
#define MODE_PVP 2      /* PLAYER1 VS PLAYER2 */
#define MODE_CVC 3      /* and COM VS COM */
#define MODE_PRACTICE 4 /* PRACTICE: Gear 2 the COM's unless its settings give it to USER2 (pad 2) */
#define MENU_MAIN 3     /* battlingMenus: the main menu, */
#define MENU_BONUS 4    /* BONUS BATTLING (its first item; its modes 1-3 in order) */
#define GEAR_ARGENTO 22 /* listed once every other Gear is beaten (unlockBattlingBonusGear) */

extern u8 battlingEntryParams;     /* the entry's kind */
extern u8 battlingEntryMatchType;  /* battlingEntryParams[1] on the PS1 */
extern u8 battlingEntryGear1;      /* [2] */
extern u8 battlingEntryGear2;      /* [3] */
extern u8 battlingEntryWinsNeeded; /* [4] */
extern u8 battlingEntryComLevel;   /* [5] */
extern s32 battlingGameMode;
extern u8 battlingRubberBandMode;
extern BattlingGear battlingGear1;
extern BattlingGear battlingGear2;
extern BattlingSettings battlingSettings;
extern BattlingMenu battlingMenus[8] PORT_ALIAS;
extern BattlingGearEntry battlingGearEntries[49];
extern BattlingGearEntry** battlingGearList; /* the Gears to choose from: battlingGearListCount, room for all 49 */
extern s32 battlingGearListCount;
extern u8 battlingBonusGearUnlocked;
extern s32 battlingSelectedGear1; /* places in that list */
extern s32 battlingSelectedGear2;
extern s32 battlingPrevSelectedGear1;
extern s32 battlingPrevSelectedGear2;
void playBattlingSfx(s32 id);
void startBattlingGearSelect(s32 mode); /* src/battling/bl_8007E528.c */
void softReboot(void); /* src/main/kernel.c */

/* ---- the music ---- */

#define ARENA_SONG 0x0B /* Battling's own (the reception loads it before op 0xBF) */

/* The players chose a song other than Battling's own: Battling's speed-up of
 * its music while the Gears load (tempo 0x158 behind the fire, back to 0x100
 * at READY: bl_80083DCC.c) is its theme's, and is left out for another song
 * (user). Set where the music starts, reset with the module at
 * each Battling boot (a story fight: 0, its own theme). */
static s32 chosenSong;

int pcArenaBattlingSongChosen(void) {
    return chosenSong;
}

void pcArenaBattlingMusic(void) {
    s32 wave, flags;
    s32 session = pcArenaSession() != PC_ARENA_IDLE;

    if (pcArenaMatchOn() == 0 && !session) {
        return; /* no match: Battling's own theme, as the reception loads it */
    }
    s32 id = pcArenaMusic(ARENA_SONG); /* a field's session: the song the field loaded (arena_field.c) */
    chosenSong = id != ARENA_SONG;
    if (session) {
        return;
    }
    if (pcArenaMusicSelector(id, &wave, &flags) && pcStartIsolatedMusic(id, wave, flags)) {
        pcArenaLog("Battling's music: %d (sample bank %d, flags %d)", id, wave, flags);
    }
}

/* ---- the end's Rematch / Leave, drawn as the victory screen draws its result ---- */

#define PROMPT_GLYPHS 101 /* drawBattlingChar's limit (the prompt draws 48 at most) */
#define PROMPT_X 0x18     /* the result's left edge (updateBattlingVictoryScreen) */
#define PROMPT_INDENT 0x30
#define PROMPT_GAP 0x20
#define PROMPT_TOP 0x0C   /* above the result (from y 0x9A, against the COM 0x86) and left of the Gear */
#define ROW 0x14          /* printBattlingText's line */

extern POLY_FT4* battlingGlyphPolys[2];
extern s32 battlingGlyphCount;
extern s32 battlingTextScale;
extern s16 battlingTextX;
extern s16 battlingTextY;
extern u8 battlingTextR;
extern u8 battlingTextG;
extern u8 battlingTextB;
extern u8 battlingBufferIndex;
extern OTag* battlingCurrentOt;
void setBattlingTextPos(s32 x, s32 y);
void setBattlingTextScale(s32 scale);
void setBattlingTextBlinkYellow(s32 on);
void printBattlingText(u8* str);
s32 getBattlingTextWidth(u8* str);

static POLY_FT4 promptGlyphs[2][PROMPT_GLYPHS];

/* One player's three rows: who (and READY once they are), then Rematch and
 * Leave, the pick blinking while they choose, steady once they are ready. */
static void promptPlayer(s32 y, s32 player, s32 pick, s32 ready) {
    static u8 names[2][8] = {"PLAYER1", "PLAYER2"};
    static u8 words[2][8] = {"REMATCH", "LEAVE"};
    static u8 readyWord[] = "READY";
    s32 o;

    setBattlingTextBlinkYellow(0);
    if (ready) {
        setBattlingTextPos(PROMPT_X + getBattlingTextWidth(names[player]) + PROMPT_GAP, y);
        printBattlingText(readyWord);
    }
    setBattlingTextPos(PROMPT_X, y);
    printBattlingText(names[player]);
    battlingTextX += PROMPT_INDENT;
    for (o = 0; o < 2; o++) {
        setBattlingTextBlinkYellow(o == pick && !ready);
        if (o == pick && ready) {
            battlingTextR = battlingTextG = 0xFF; /* chosen: steady yellow */
            battlingTextB = 0;
        }
        printBattlingText(words[o]);
    }
    setBattlingTextBlinkYellow(0);
}

/* updateBattlingVictoryScreen, before its own text: the prompt's glyphs in
 * this frame's ordering table, the game's text state as it was. */
static void promptDraw(void) {
    s32 pick[2];
    s32 ready[2];
    s32 players;
    s32 top;
    s32 p;
    s32 i;
    s32 buf = battlingBufferIndex & 1;
    POLY_FT4* polys = battlingGlyphPolys[buf];
    s32 count = battlingGlyphCount;
    s32 scale = battlingTextScale;
    s16 x = battlingTextX;
    s16 y = battlingTextY;
    u8 r = battlingTextR;
    u8 g = battlingTextG;
    u8 b = battlingTextB;

    if (pcArenaPromptState(pick, ready, &players) != 1) {
        return;
    }
    battlingGlyphPolys[buf] = promptGlyphs[buf];
    battlingGlyphCount = 0;
    setBattlingTextScale(0x1C0); /* the result's: the screen is 640 wide */
    top = players == 2 && battlingGameMode == MODE_PVC ? 0x06 : PROMPT_TOP;
    for (p = 0; p < players; p++) {
        /* two players (online) after PLAYER1 VS COM: higher and closer, as its result starts a line higher (LEVEL) */
        promptPlayer(top + p * (3 * ROW + (battlingGameMode == MODE_PVC ? 4 : 8)), p, pick[p], ready[p]);
    }
    if (battlingGlyphCount < 0) {
        battlingGlyphCount = 0;
    } else if (battlingGlyphCount > PROMPT_GLYPHS) {
        battlingGlyphCount = PROMPT_GLYPHS;
    }
    pcWideBattlingGlyphs(0, battlingGlyphCount, 0); /* true widescreen: to the left edge, with the result */
    for (i = 0; i < battlingGlyphCount; i++) {
        AddPrim(battlingCurrentOt, &promptGlyphs[buf][i]);
    }
    battlingGlyphPolys[buf] = polys;
    battlingGlyphCount = count;
    battlingTextScale = scale;
    battlingTextX = x;
    battlingTextY = y;
    battlingTextR = r;
    battlingTextG = g;
    battlingTextB = b;
}

/* battlingMainTask, at the main menu's entry: the match's mode, once. */
void pcArenaBattlingOpenMode(void) {
    int level = 0;
    int mode = pcArenaBattlingModeAsked(&level);

    if (mode < MODE_PVC || mode > MODE_CVC) {
        return;
    }
    battlingSettings.m0_comLevel = (u8)level;
    battlingMenus[MENU_MAIN].m12_selected = 0;           /* BONUS BATTLING */
    battlingMenus[MENU_BONUS].m12_selected = mode - 1;   /* on this mode, back from its Gear select */
    startBattlingGearSelect(mode);
    pcArenaLog("Battling: the match's mode %d at its Gear select, COM level %d", mode, level);
}

/* A Gear's place in the Gear select's list. One that is not there any more (every Gear was switched off since it was
 * chosen) is put at its end. */
static s32 gearPlace(s32 id) {
    s32 i;
    s32 count;

    if (battlingGearList == NULL) {
        return 0;
    }
    count = battlingGearListCount;
    if (count < 0) {
        count = 0;
    } else if (count > 49) {
        count = 49;
    }
    for (i = 0; i < count; i++) {
        if (battlingGearList[i] != NULL && battlingGearList[i]->m0_id == id) {
            return i;
        }
    }
    if (id < 0 || id >= 49 || count >= 49) {
        return 0;
    }
    if (id == GEAR_ARGENTO) {
        battlingBonusGearUnlocked = 1; /* listed now: not a second time */
    }
    battlingGearList[count] = &battlingGearEntries[id];
    battlingGearListCount = count + 1;
    return count;
}

/* battlingMainTask, a rematch's start. */
void pcArenaBattlingRematchGears(void) {
    battlingSelectedGear1 = battlingPrevSelectedGear1 = gearPlace(battlingEntryGear1);
    battlingSelectedGear2 = battlingPrevSelectedGear2 = gearPlace(battlingEntryGear2);
}

int pcBattlingPad2Playing(void) {
    return battlingGameMode == MODE_PVP || (battlingGameMode == MODE_PRACTICE && battlingSettings.m6_p2Com == 0);
}

/* A match in one of BONUS BATTLING's three modes: its end asks Rematch / Leave. */
static int endAsks(void) {
    return battlingGameMode >= MODE_PVC && battlingGameMode <= MODE_CVC && pcArenaMatchOn() != 0;
}

int pcArenaBattlingWinnerScreen(int com) {
    return !com || endAsks();
}

int pcArenaBattlingVictory(void) {
    int sound;
    int d;

    if (!endAsks()) {
        return 0;
    }
    if (!pcArenaPromptActive()) {
        pcArenaPromptBegin(battlingGameMode != MODE_PVP); /* against the COM: player 1 alone */
    }
    d = pcArenaPromptStep(&sound);
    if (sound == PC_PROMPT_SOUND_MOVE) {
        playBattlingSfx(0x1E);
    } else if (sound == PC_PROMPT_SOUND_CONFIRM) {
        playBattlingSfx(0x21);
    } else if (sound == PC_PROMPT_SOUND_CANCEL) {
        playBattlingSfx(0x24);
    }
    if (d == PC_PROMPT_REMATCH) {
        battlingEntryParams = battlingRubberBandMode ? ENTRY_REMATCH_BAND : ENTRY_REMATCH;
        battlingEntryMatchType = battlingGameMode == MODE_PVP ? MATCH_PVP : battlingGameMode == MODE_PVC ? MATCH_PVC : MATCH_CVC;
        battlingEntryGear1 = battlingGear1.m909_gearId < 49 ? battlingGear1.m909_gearId : 0;
        battlingEntryGear2 = battlingGear2.m909_gearId < 49 ? battlingGear2.m909_gearId : 0;
        battlingEntryWinsNeeded = battlingSettings.m7_winsNeeded;
        battlingEntryComLevel = battlingSettings.m0_comLevel;
        pcArenaLog("rematch: mode %d, Gears %d and %d, %d wins needed, COM level %d%s", battlingGameMode,
                   battlingEntryGear1, battlingEntryGear2, battlingEntryWinsNeeded, battlingEntryComLevel,
                   battlingRubberBandMode ? ", rubber band" : "");
        pcArenaMatchRematch();
        softReboot();
    } else if (d == PC_PROMPT_LEAVE) {
        pcArenaMatchLeave(); /* the game is taken back at a vblank: the screen goes on until then */
    }
    promptDraw();
    return 1;
}
