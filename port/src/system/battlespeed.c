/*
 * Battle speed (xg-mrj.2; battlespeed.h): character and Gear battles at 1x,
 * 2x or 4x.
 *
 * The game's own frame stays the unit: at 2x or 4x it runs 2 or 4 vblanks of
 * its time per picture shown (hw.c hwSetGameSpeed), each vblank as on the PS1
 * (its pad input read, its callbacks run, its CD sectors and other interrupts
 * at their times), and every frame drawn into VRAM; only the picture of every
 * second or fourth vblank is presented (vk.c, battleSpeedHidden), so the game
 * thread never waits for the display in between. The audio clock keeps real
 * time: the sound driver's 240 Hz tick and the SPU's samples follow it, so the
 * music keeps its tempo and pitch, and a sound effect plays at its own pitch
 * and length from the moment the game starts it (more of them per second, as
 * the battle goes faster). On the stepped clock (XG_CLOCK=step) the game's
 * timeline is the same at every speed; only the audio clock's share of it
 * changes.
 *
 * When it applies: while battle frames come (battleRender calls
 * battleSpeedBattleFrame each frame, port/src/game/battle/speed.c), so the
 * field's transition into a battle, the battle's loading before its first
 * frame and the way back run at 1x (the way in is Speedup transitions',
 * fieldspeed.c), and Battling (the arena, a fighting game of its own) is
 * never touched. Inside a battle it runs at 1x while the
 * battle waits for the player (menus, target arrows, a page waiting for the
 * confirm button, event dialogue: the D-pad's auto-repeat, the cursors and
 * the menus' animation are per frame) and for the first TEXT_HOLD frames of
 * each new name the battle puts up (the attack or deathblow banner, the
 * acting enemy's name; they stay up for the rest of the turn, which then goes
 * at speed). Also at 1x: online (netplay paces both sides in real time), the
 * slowdown replay (its frame boundaries are the log's) and CD audio
 * streaming (XA arrives with the CD's sectors, on the game's clock, and would
 * overrun the SPU's input queue).
 *
 * Its decisions are part of save states (battleSpeedStateIo): a state taken
 * at 4x loads at 4x with the audio clock where it was (hw.c saves the clock).
 *
 * Story battles (xg-mrj.7): only a battle the encounter roll started runs at
 * the saved speed. A scripted one (gameplay.c's class: bosses, story fights,
 * battles a script starts, chains) starts at 1x with a note, and the control
 * steps a speed of its own that ends with it and is never saved (`story`,
 * below). XG_BATTLE_SPEED, the environment's choice for one run, holds every
 * battle at its speed as before (tools/test_battle_speed.py, statecheck.py).
 *
 * XG_BATTLE_SPEED_LOG=<file>: a line per vblank in a battle and at each
 * change of the factor, "<vblank>
 * <factor> <hidden> <wait> <text> <textHold> <game time> <audio time>"
 * (tools/test_battle_speed.py).
 */

#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "battlespeed.h"
#include "gameplay.h"
#include "netplay.h"
#include "settings.h"
#include "spu/spu.h"
#include "system.h"
#include "pc_host.h"
#include "pc_photo.h"
#include "photo.h"
#include "env.h"
#include "l10n.h" /* N_: the notices */

/* gpu/present.c: a notice (gpu.h; weak: battlespeedtest links this file without it). */
void presentNotice(const char* fmt, ...) __attribute__((weak, format(printf, 1, 2)));
void presentNoticeWhy(const char* why, const char* fmt, ...) __attribute__((weak, format(printf, 2, 3)));
/* fieldspeed.c: the field's and the world map's factor, and its part of a state. */
extern int fieldSpeedChosen(void) __attribute__((weak));
extern void fieldSpeedStoreChosen(int speed) __attribute__((weak));
extern int fieldSpeedWanted(void) __attribute__((weak));
extern int fieldSpeedOnScreen(void) __attribute__((weak));
extern int fieldSpeedStep(void) __attribute__((weak));
extern void fieldSpeedStateIo(XgState* s) __attribute__((weak));
/* fieldspeed.c too: Speedup transitions, the main menu's way in and out. */
extern int transitionSpeedChosen(void) __attribute__((weak));
extern int transitionSpeedWanted(void) __attribute__((weak));
/* selectchord.c is absent from tests of the speed controller alone. */
extern void selectChordStateLoaded(void) __attribute__((weak));
/* gameplay.c: the class of the battle that started last (weak: fieldspeedtest
 * links this file without it, and every battle is then the saved speed's). */
extern int pcGameplayBattleClass(void) __attribute__((weak));

/* Battle frames at most this many vblanks apart are one battle: battleRender
 * waits 1 vblank a frame; its loads (battleLoadFileFrom0xC) take a few more. */
#define BATTLE_GAP 8
/* CD audio seen this many vblanks ago still holds 1x (XA arrives in bursts). */
#define CD_AUDIO_HOLD 120
/* A stream's last few input samples wait in the SPU's CD input for ones that
 * never come (cdin.c: the resampler starves until more arrive), so a queue
 * this short is what a stream left, not one playing (xg-htn.35.157: the boot
 * movie left 3 frames, and every speed held 1x for the rest of the session).
 * A playing stream keeps a sector's 2016 frames and more. */
#define CD_AUDIO_RESIDUE 32
/* A new name on the screen: its first battle frames at 1x (0.75 s). */
#define TEXT_HOLD 45

/* ---- the setting (host) ---- */

static int cachedChosen, cachedValid;
static unsigned cachedRevision;

/* A scripted battle's own speed (host: a choice of the player's like the
 * setting, never in a state and never saved). It ends at the next battle
 * start (even a retry), a soft reset or a state load (the battle loaded
 * may be another one). Returning from an extra mode resumes the same
 * battle. Read and written on the game's thread only. */
static struct {
    int speed;  /* 2 or 4 once the control stepped it there; else 1x */
    int noted;  /* the battle's corner note was asked for */
    int exempt; /* XG_BATTLE_SPEED holds every battle at its speed (read with cachedChosen) */
} story;

/* The environment override belongs to the current settings cache. */
BattleSpeedKept battleSpeedKeep(void) {
    return (BattleSpeedKept){story.speed, story.noted};
}

void battleSpeedReturn(BattleSpeedKept kept) {
    story.speed = kept.speed;
    story.noted = kept.noted;
}

static int clampChosen(int v) {
    return v <= 0 ? 0 : v == 1 ? 1 : v <= 3 ? 2 : 4;
}

static void describe(void) {
    settingsDescribe("battle_speed", "battle_speed: 0 off (default); 1, 2 or 4: battles at that speed (music at its tempo), "
                                     "stepped in a battle with battle_speed_key or the gamepad's Select+R2");
    settingsDescribe("battle_speed_key", "battle_speed_key: the in-battle battle speed control on the keyboard (default Tab; "
                                         "Shift+, Ctrl+, Alt+ or none)");
    settingsDescribe("battle_speed_button", "battle_speed_button: the in-battle battle speed control on the pad: a button or a "
                                            "chord of them joined by + (l1, r1, l2, r2, select; battles never read them), or "
                                            "none (default select+r2)");
}

int battleSpeedChosen(void) {
    if (!cachedValid || cachedRevision != settingsRevision()) {
        cachedChosen = clampChosen(settingsInt("battle_speed", 0));
        cachedRevision = settingsRevision(); /* after the read: the first one loads the file */
        cachedValid = 1;
        const char* env = settingsOverride("battle_speed"); /* (until the key is set in the run) */
        story.exempt = env != NULL && env[0] != '\0';
    }
    return cachedChosen;
}

/* The battle that started last runs at a speed of its own: the option is on,
 * the encounter roll did not start it, and the environment does not choose. */
static int storyBattle(void) {
    return battleSpeedChosen() > 0 && !story.exempt && pcGameplayBattleClass != NULL &&
           pcGameplayBattleClass() != GAMEPLAY_BATTLE_RANDOM;
}

static void storyNote(void) {
    if (presentNoticeWhy) {
        presentNoticeWhy(N_("This story battle only"), N_("Battle speed %dx"), story.speed > 1 ? story.speed : 1);
    }
}

void battleSpeedBattleStart(void) {
    if (pcPhotoDrawing()) return;
    story.speed = 1;
    story.noted = 0;
}

static void battleSpeedStoreChosen(int speed) {
    describe();
    speed = clampChosen(speed);
    if (settingsPinned("battle_speed")) return;
    int previous = settingsOverride("battle_speed") == NULL ? battleSpeedChosen() : 0;
    if (speed > 1 || previous > 1) {
        settingsSetInt("battle_speed_last_fast", speed > 1 ? speed : previous);
    }
    settingsSetInt("battle_speed", speed);
    cachedValid = 0;
}

void battleSpeedSetChosen(int speed) {
    battleSpeedStoreChosen(speed);
    settingsSave();
}

/* ---- the game's side (state) ---- */

static uint32_t lastBattleFrame; /* hwVSyncCount() at the latest battle frame */
static int seenBattle;           /* a battle frame came since the start (lastBattleFrame is one) */
static int battleWait;           /* the latest battle frame: the battle waits for the player */
static unsigned battleText;      /* ... and the text it shows (speed.c's bits) */
static int textHold;             /* battle frames still at 1x for a new text */
static uint32_t lastCdAudio;     /* hwVSyncCount() when CD audio was last queued */
static int seenCdAudio;
static int sinceShown;           /* vblanks since the last picture shown */
static int hidden;               /* this vblank's picture is withheld */

/* A soft reset can leave a name up. CD audio carries on and the vblank
 * already decided whether to show this picture. */
void battleSpeedReset(void) {
    lastBattleFrame = 0;
    seenBattle = 0;
    battleWait = 0;
    battleText = 0;
    textHold = 0;
    battleSpeedBattleStart();
}

/* XG_BATTLE_SPEED_LOG (host). */
static FILE* logFile;
static int logChecked;
static int loggedFactor = 1;

void battleSpeedBattleFrame(int wait, unsigned text) {
    if (pcPhotoDrawing()) return;
    if (hwInWorld()) {
        return; /* the extras' battle scenes (a world of their own): not the game's battle */
    }
    if (text & ~battleText) {
        textHold = TEXT_HOLD; /* a name came up */
    } else if (textHold > 0) {
        textHold--;
    }
    lastBattleFrame = hwVSyncCount();
    seenBattle = 1;
    battleWait = wait != 0;
    battleText = text;
    if (!story.noted && storyBattle() && !netplayActive()) {
        story.noted = 1; /* a scripted battle's first frame: 1x, whatever the saved speed */
        storyNote();
    }
}

int battleSpeedInBattle(void) {
    return seenBattle && (uint32_t)(hwVSyncCount() - lastBattleFrame) <= BATTLE_GAP;
}

int battleSpeedFactor(void) {
    return hwGameSpeed();
}

int battleSpeedHidden(void) {
    return hidden;
}

/* The factor the next frame runs at: a battle's by battle_speed, and outside
 * battles the field's and the world map's by field_speed (fieldspeed.c, 1
 * when the screen is neither), or the main menu's way in and out by
 * speedup_transitions, whichever is faster. Neither speed setting reaches the
 * other's frames. With all off or at 1x nothing here is touched; with any on,
 * CD audio is watched on every screen, so its hold is known when a fast one
 * comes. */
static int wanted(void) {
    int chosen = battleSpeedChosen();
    int fieldOn = fieldSpeedChosen != NULL && fieldSpeedChosen() > 1;
    int transitionOn = transitionSpeedChosen != NULL && transitionSpeedChosen();
    if (chosen > 0 && battleSpeedInBattle() && storyBattle()) {
        chosen = story.speed > 1 ? story.speed : 1; /* a scripted battle: its own speed, not the saved one */
    }
    if (chosen <= 1 && !fieldOn && !transitionOn) {
        return 1;
    }
    uint32_t now = hwVSyncCount();
    if (spuCdQueued() > CD_AUDIO_RESIDUE) {
        lastCdAudio = now;
        seenCdAudio = 1;
    }
    int factor;
    if (battleSpeedInBattle()) {
        factor = battleWait || textHold > 0 ? 1 : chosen;
    } else {
        factor = fieldOn ? fieldSpeedWanted() : 1;
        if (transitionOn && transitionSpeedWanted() > factor) {
            factor = transitionSpeedWanted();
        }
    }
    if (factor <= 1 || netplayActive()) {
        return 1;
    }
    if (seenCdAudio && (uint32_t)(now - lastCdAudio) <= CD_AUDIO_HOLD) {
        return 1;
    }
    int64_t replay;
    if (slowdownLogVBlank(&replay)) {
        return 1;
    }
    return factor;
}

void battleSpeedVBlank(void) {
    hwSetGameSpeed(wanted());
    int factor = hwGameSpeed();
    if (factor <= 1) {
        hidden = 0;
        sinceShown = 0;
    } else {
        hidden = ++sinceShown < factor;
        if (!hidden) {
            sinceShown = 0;
        }
    }
    if (!logChecked) {
        const char* path = envText("XG_BATTLE_SPEED_LOG");
        logChecked = 1;
        logFile = path != NULL ? fopen(path, "w") : NULL;
    }
    if (logFile != NULL && (battleSpeedInBattle() || factor != loggedFactor)) {
        loggedFactor = factor; /* (and the vblank the factor goes back to 1 after a battle) */
        double now = hwNow();
        fprintf(logFile, "%u %d %d %d %x %d %.9f %.9f\n", hwVSyncCount(), factor, hidden, battleWait, battleText, textHold,
                now, hwAudioTime(now));
    }
}

/* ---- the control (host) ---- */

int battleSpeedStep(void) {
    int chosen = battleSpeedChosen();
    if (chosen == 0 || !battleSpeedInBattle()) {
        return 0;
    }
    if (netplayActive()) {
        if (presentNoticeWhy) presentNoticeWhy(N_("Online play stays at 1x"), N_("Battle speed %dx"), 1);
        return 1;
    }
    if (storyBattle()) {
        /* A scripted battle: this battle's speed alone; the setting and its file are not touched. */
        int now = story.speed > 1 ? story.speed : 1;
        story.speed = now == 1 ? 2 : now == 2 ? 4 : 1;
        story.noted = 1;
        storyNote();
        return 1;
    }
    int next = chosen == 1 ? 2 : chosen == 2 ? 4 : 1;
    battleSpeedSetChosen(next);
    story.speed = next; /* (XG_BATTLE_SPEED's hold ends with this write: a scripted battle goes on from here) */
    story.noted = 1;
    if (presentNotice) {
        presentNotice(N_("Battle speed %dx"), next);
    }
    return 1;
}

static struct {
    unsigned revision;
    int valid;
    GameControl battle; /* battle_speed_key, battle_speed_button: in a battle */
    GameControl field;  /* field_speed_key, field_speed_button: on the field and the world map (fieldspeed.c) */
    GameControl toggle; /* speed_key: both saved speeds */
} control;

/* "Tab", "Shift+Tab", "none" (as port/src/ui/diagnostics.cpp's hotkeys). */
static void parseKey(GameControl* c, const char* s, const char* fallback) {
    char buf[64];
    SDL_strlcpy(buf, s != NULL && s[0] != '\0' ? s : fallback, sizeof buf);
    char* name = buf;
    c->mods = 0;
    for (;;) {
        char* plus = strchr(name, '+');
        if (plus == NULL || plus[1] == '\0') break;
        *plus = '\0';
        if (!SDL_strcasecmp(name, "shift")) c->mods |= CONTROL_SHIFT;
        else if (!SDL_strcasecmp(name, "ctrl") || !SDL_strcasecmp(name, "control")) c->mods |= CONTROL_CTRL;
        else if (!SDL_strcasecmp(name, "alt")) c->mods |= CONTROL_ALT;
        else {
            *plus = '+'; /* part of a key name such as Keypad +/-, or a bad prefix */
            break;
        }
        name = plus + 1;
    }
    c->key = SDL_strcasecmp(name, "none") == 0 ? SDL_SCANCODE_UNKNOWN : SDL_GetScancodeFromName(name);
    if (c->key == SDL_SCANCODE_UNKNOWN && SDL_strcasecmp(name, "none") != 0 && s != fallback)
        parseKey(c, fallback, fallback); /* the default itself can have modifiers */
}

/* The pad's control: a button or a chord ("select+r2", either order) of the
 * shoulders and Select, which character and Gear battles never read
 * (battleHandleInput, b_80089B50.c: only the debug kit's), or none. Not a
 * known name: the default chord. On the field and the world map Select is
 * the game's too (the area map, the minimap): there selectchord.c keeps a
 * chord of it from the game. */
#define DEFAULT_CHORD 0x0102u /* Select + R2 */
#define PAD_SELECT 0x0100u
static unsigned parseButton(const char* s, unsigned fallback) {
    char buf[64];
    if (s == NULL || s[0] == '\0' || strlen(s) >= sizeof buf) return fallback;
    if (!SDL_strcasecmp(s, "none")) return 0;
    SDL_strlcpy(buf, s, sizeof buf);
    unsigned chord = 0;
    for (char* name = buf; name != NULL;) {
        char* plus = strchr(name, '+');
        if (plus != NULL) *plus = '\0';
        while (*name == ' ') name++;
        for (char* end = name + strlen(name); end > name && end[-1] == ' ';) *--end = '\0';
        size_t i = 0;
        for (; i < SDL_arraysize(gameControlButtons) && SDL_strcasecmp(name, gameControlButtons[i].name) != 0; i++) {
        }
        /* Triangle is a game button. Only the language swap takes it. */
        if (i == SDL_arraysize(gameControlButtons) ||
            (gameControlButtons[i].bit == CONTROL_TRIANGLE && !(fallback & CONTROL_TRIANGLE))) return fallback;
        chord |= gameControlButtons[i].bit;
        name = plus != NULL ? plus + 1 : NULL;
    }
    return chord;
}

GameControl gameControlParse(const char* key, const char* button, const char* defaultKey, unsigned defaultButton) {
    GameControl c;
    parseKey(&c, key, defaultKey);
    c.button = parseButton(button, defaultButton);
    return c;
}

static void loadControl(void) {
    if (!control.valid || control.revision != settingsRevision()) {
        describe();
        settingsDescribe("field_speed_key", "field_speed_key: the field speed control on the keyboard, on the field and the "
                                            "world map (default Tab; Shift+, Ctrl+, Alt+ or none)");
        settingsDescribe("field_speed_button", "field_speed_button: the field speed control on the pad, as battle_speed_button "
                                               "(default select+r2; there the game does not see a Select pressed with a "
                                               "shoulder button)");
        settingsDescribe("speed_key", "speed_key: toggle Battle speed and Field speed (default Space; "
                                      "Shift+, Ctrl+, Alt+ or none)");
        parseKey(&control.toggle, settingsGet("speed_key"), "Space");
        control.battle = gameControlParse(settingsGet("battle_speed_key"), settingsGet("battle_speed_button"),
                                          "Tab", DEFAULT_CHORD);
        control.field = gameControlParse(settingsGet("field_speed_key"), settingsGet("field_speed_button"),
                                         "Tab", DEFAULT_CHORD);
        control.revision = settingsRevision();
        control.valid = 1;
    }
}

static int keyMods(int mod) {
    return (mod & SDL_KMOD_SHIFT ? CONTROL_SHIFT : 0) | (mod & SDL_KMOD_CTRL ? CONTROL_CTRL : 0) |
           (mod & SDL_KMOD_ALT ? CONTROL_ALT : 0);
}

int gameControlKey(const GameControl* c, int scancode, int mod) {
    return c->key != SDL_SCANCODE_UNKNOWN && scancode == c->key && keyMods(mod) == c->mods;
}

static int enabledFactor(const char* key) {
    return settingsInt(key, 2) == 4 ? 4 : 2;
}

int gameSpeedToggleKey(int scancode, int mod) {
    loadControl();
    if ((mod & SDL_KMOD_GUI) || !gameControlKey(&control.toggle, scancode, mod)) return 0;
    return gameSpeedToggle();
}

int gameSpeedToggle(void) {
    if (fieldSpeedStoreChosen == NULL) return 0;
    if (netplayActive()) {
        if (presentNoticeWhy) presentNoticeWhy(N_("Online play stays at 1x"), N_("Game speed %dx"), 1);
        return 1;
    }

    int battle = battleSpeedChosen(), field = fieldSpeedChosen();
    int battleHeld = settingsPinned("battle_speed") || settingsOverride("battle_speed") != NULL;
    int fieldHeld = settingsPinned("field_speed") || settingsOverride("field_speed") != NULL;
    int off = (!battleHeld && battle > 1) || (!fieldHeld && field > 1);
    if (!fieldHeld) {
        field = off ? 0 : enabledFactor("field_speed_last_fast");
        fieldSpeedStoreChosen(field);
    }
    if (!battleHeld) {
        battle = off ? 0 : enabledFactor("battle_speed_last_fast");
        battleSpeedStoreChosen(battle);
        if (battleSpeedInBattle()) {
            if (storyBattle() || off) {
                story.speed = battle > 1 ? battle : 1;
                story.noted = 1;
            }
            // Input can arrive after battleSpeedVBlank chose this frame's factor.
            hwSetGameSpeed(wanted());
            if (hwGameSpeed() == 1) {
                hidden = 0;
                sinceShown = 0;
            }
        }
    }
    if (!battleHeld || !fieldHeld) settingsSave();
    if (presentNotice) {
        if (battle <= 1 && field <= 1) {
            presentNotice(N_("Game speed off"));
        } else if (battle == field) {
            presentNotice(N_("Game speed %dx"), battle);
        } else {
            presentNotice(N_("Battle speed %dx / Field speed %dx"), battle > 1 ? battle : 1, field > 1 ? field : 1);
        }
    }
    return 1;
}

int battleSpeedKey(int scancode, int mod) {
    loadControl();
    if (gameControlKey(&control.battle, scancode, mod) && battleSpeedStep()) {
        return 1;
    }
    return fieldSpeedStep != NULL && gameControlKey(&control.field, scancode, mod) && fieldSpeedStep();
}

/* pad.c, each vblank: port 1's buttons (live or scripted, before the game's
 * own remapping); a control acts when its chord completes: every button of
 * it held, one of them down this vblank (in either order, or together).
 * Battles do nothing with the buttons; on the field and the world map
 * selectchord.c keeps a live Select chord from the game. */
static unsigned lastButtons;
static int chordDown(unsigned chord, unsigned buttons, unsigned down) {
    /* (not inside the soft reset's L1+R1+Select+Start) */
    return chord != 0 && (buttons & chord) == chord && (down & chord) && (buttons & 0x0900) != 0x0900;
}
unsigned battleSpeedPad(unsigned buttons) {
    loadControl();
    unsigned down = buttons & ~lastButtons;
    lastButtons = buttons;
    if (chordDown(control.battle.button, buttons, down) && battleSpeedStep()) {
        return control.battle.button;
    }
    if (fieldSpeedStep != NULL && chordDown(control.field.button, buttons, down) && fieldSpeedStep()) {
        return control.field.button;
    }
    return 0;
}

/* A press can begin and end between two reads of the battle display. */
int battleSpeedWaitsForSelect(void) {
    if (!battleSpeedInBattle() || netplayActive()) return 0;
    loadControl();
    return (control.battle.button & PAD_SELECT) && battleSpeedChosen() > 0;
}

int speedControlHoldsSelect(void) {
    if (fieldSpeedChosen == NULL || fieldSpeedOnScreen == NULL) {
        return 0;
    }
    loadControl();
    return (control.field.button & PAD_SELECT) && fieldSpeedChosen() > 0 && fieldSpeedOnScreen() && !netplayActive();
}

/* ---- save states (savestate.h) ---- */

void battleSpeedStateIo(XgState* s) {
    XG_STATE_VAR(s, lastBattleFrame);
    XG_STATE_VAR(s, seenBattle);
    XG_STATE_VAR(s, battleWait);
    XG_STATE_VAR(s, battleText);
    XG_STATE_VAR(s, textHold);
    XG_STATE_VAR(s, lastCdAudio);
    XG_STATE_VAR(s, seenCdAudio);
    XG_STATE_VAR(s, sinceShown);
    XG_STATE_VAR(s, hidden);
    XG_STATE_RANGE(s, sinceShown, 0, HW_GAME_SPEED_MAX - 1);
    if (xgStateLoading != NULL && xgStateLoading(s)) {
        /* padStateIo suppresses held input even on a photo restore. */
        if (selectChordStateLoaded != NULL) selectChordStateLoaded();
        /* A scripted battle's own speed is not in a state: the battle loaded
         * may be another one, so it is at 1x again (a note when that slows it). */
        if (!photoActive()) {
            if (story.speed > 1) story.noted = 0;
            story.speed = 1;
        }
    }
    if (fieldSpeedStateIo != NULL) {
        fieldSpeedStateIo(s); /* the field's movie flag (fieldspeed.c) */
    }
}
