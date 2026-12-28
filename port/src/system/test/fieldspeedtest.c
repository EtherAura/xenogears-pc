/* Field speed (xg-mrj.6): the controller (fieldspeed.c), battlespeed.c's
 * vblank that picks the factor and hw.c's stepped clock under it, linked
 * whole, with the field's own movie calls as the game makes them
 * (port/src/game/field/wide.c pcFieldMovieBlock and pcFieldWideExit, the
 * production file). The screen is the wide picture's kind (include/pc_wide.h),
 * kept here as gpu/wide.c keeps it. No disc, GPU or wall clock.
 *
 *   - off and 1x: nothing changes (the factor, the audio clock's anchor, the
 *     pictures shown, battlespeed.c's state);
 *   - 2x and 4x on the field and the world map; 1x in their menus, the movie
 *     mode, a battle's loading and every other kind, from the first vblank;
 *   - a soft reset from either puts the kernel back at 1x with every
 *     picture shown and neither speed control active;
 *   - battles run by battle_speed alone, the field by field_speed alone;
 *   - a field movie is at 1x from pcFieldMovieBlock(1) to pcFieldMovieBlock(0)
 *     with no CD audio queued, whatever the wide picture does with it; the
 *     flag ends with the field mode and travels in a state;
 *   - online, the slowdown replay and CD audio hold 1x as in battles;
 *   - the control: Tab and Select+R2 step field_speed on the field and the
 *     world map with it on, battle_speed's in a battle, nothing elsewhere;
 *   - Select as the port's chord button there (selectchord.c, linked
 *     whole): a chord with a shoulder button is kept from the game, a lone
 *     Select reaches it as it is let go, and with the option off, on other
 *     screens, online or with Start held the buttons go through as they are;
 *   - Speedup transitions (xg-htn.35.157): the main menu's way in and out
 *     and a room change, as the game marks them (include/pc_speedup.h), at
 *     HW_GAME_SPEED_MAX with the setting on, whatever the screen's kind; the
 *     menu's loop, the field and other menus at their own speed; off, the
 *     marks change nothing; the rules above hold; the marks travel in a
 *     state and a reset clears them.
 *
 * With arguments it is the setting in a process of its own
 * (tools/test_field_speed.py: XG_SETTINGS names the file):
 *   --show            "field_speed=<n> battle_speed=<n>"
 *   --set-field N     fieldSpeedSetChosen(N), then --show
 *   --set-battle N    battleSpeedSetChosen(N), then --show
 *   --seed-field-choice              save 2x for both field speed keys
 *   --select-field-off pin|override   select Off while 4x is active
 *   --expect-field N LAST_FAST       check the saved choice and last fast speed
 *   --transition-settings-cache     check direct settings changes during a room transition
 */
#include <math.h>
#include <stdarg.h>
#include <string.h>

#include "../hw.c"
#include "../battlespeed.c"
#include "../selectchord.c"
#include "../reset.c"
#include "../fieldspeed.h"
#include "../storyend.h"
#include "common.h"
#include "field/field.h"
#include "pc_speedup.h"
#include "pc_wide.h"

static int checks;
static const char* section = "start";
#define CHECK_CONTEXT fprintf(stderr, "[%s] ", section)
#include "test/check.h"

/* hw.c's and battlespeed.c's callees outside the clock. */
int cpuTimingOn; /* (hw.c's weak data reference) */
int16_t musicStatusFlag;
void etcVBlank(void) {}
int pcPhotoDrawing(void) { return 0; }
int photoActive(void) { return 0; }
void padInit(void) {}
void padVBlank(void) {}
void quitInit(void) {}
void quitPoll(int pump) { (void)pump; }
void stallInit(void) {}
void invariantVBlank(void) {}
void slowdownSafePoint(void) {}
static int replaying;
int slowdownLogVBlank(int64_t* vblank) { (void)vblank; return replaying; }
static int online;
int netplayActive(void) { return online; }
static uint32_t cdQueued;
uint32_t spuCdQueued(void) { return cdQueued; }
void spuSync(double now) { (void)now; }

/* reset.c's hooks outside the screen and the transition marks. */
void regionalMovieEnd(void) {}
void portClearModuleBss(const char* name) { (void)name; }
void portResetModule(const char* name) { (void)name; }
void memorySoftReset(void) {}
void etcSoftReset(void) {}
void apiSoftReset(void) {}
void portStartPrepare(void) {}
void pcArenaSoftReset(void) {}

/* The notice (gpu/present.c presentNotice; fieldspeed.c and battlespeed.c
 * declare it weak, so these are the ones both call): how many, and the last
 * one's format, reason and first argument. Every caller in those two files
 * passes one int. */
static int notes;
static const char* noteFmt;
static const char* noteWhy;
static int noteArg;
static void noteClear(void) {
    notes = 0;
    noteFmt = noteWhy = NULL;
    noteArg = -1;
}
void presentNotice(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    notes++;
    noteFmt = fmt;
    noteWhy = NULL;
    noteArg = va_arg(ap, int);
    va_end(ap);
}
void presentNoticeWhy(const char* why, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    notes++;
    noteFmt = fmt;
    noteWhy = why;
    noteArg = va_arg(ap, int);
    va_end(ap);
}
/* Exactly one notice since noteClear: fmt with arg, and why (NULL: none). */
static int noteIs(const char* fmt, const char* why, int arg) {
    return notes == 1 && noteFmt != NULL && strcmp(noteFmt, fmt) == 0 &&
           (why == NULL ? noteWhy == NULL : noteWhy != NULL && strcmp(noteWhy, why) == 0) && noteArg == arg;
}

/* What the game shows (gpu/wide.c's pcWideSetMode and pcWideBlock). */
static int kind = PC_WIDE_KERNEL;
static unsigned wideBlocked;
void pcFirstPersonEnd(void) {} /* the field also leaves its look mode on a transition */
int pcWideGetMode(void) { return kind; }
int pcWideSetMode(int k) {
    int old = kind;
    if (k >= 0 && k < PC_WIDE_KINDS) kind = k;
    return old;
}
void pcWideBlock(unsigned int reason, int on) {
    if (on) wideBlocked |= reason;
    else wideBlocked &= ~reason;
}

/* The field's data wide.c's movie call reads, and its two calls. */
MovieParams fieldMovieParams;
s32 onlyUpdateDirector;
s32 fieldMapNumber;
static int movieEnds, endedDisc, endedRoom, endedMovie;
s32 getCurrentDiscNumber(void) { return 2; }
void storyEndMovie(int disc, int room, int movie) {
    movieEnds++;
    endedDisc = disc;
    endedRoom = room;
    endedMovie = movie;
}
void pcFieldMovieBlock(s32 on);
void pcFieldWideExit(void);

/* A state: the bytes in the order the files give them (savestate.c's). */
struct XgState {
    int loading;
    size_t at;
    unsigned char bytes[256];
};
void xgStateIo(XgState* s, const char* tag, void* p, size_t n) {
    (void)tag;
    if (s->at + n > sizeof s->bytes) abort();
    if (s->loading) memcpy(p, s->bytes + s->at, n);
    else memcpy(s->bytes + s->at, p, n);
    s->at += n;
}
static void stateSave(XgState* s) {
    memset(s, 0, sizeof *s);
    battleSpeedStateIo(s);
}
static void stateLoad(XgState* s) {
    s->loading = 1;
    s->at = 0;
    battleSpeedStateIo(s);
}

/* One vblank: the factor of the frame it starts. */
static int vblank(void) {
    hwWaitVSync();
    return hwGameSpeed();
}

/* n vblanks, each at `factor`, one picture in `factor` shown. */
static int steady(int n, int factor) {
    int shown = 0;
    for (int i = 0; i < n; i++) {
        if (vblank() != factor) {
            fprintf(stderr, "vblank %d of %d: %dx, not %dx\n", i, n, hwGameSpeed(), factor);
            return 0;
        }
        shown += !battleSpeedHidden();
    }
    return factor <= 1 ? shown == n : abs(shown * factor - n) <= factor;
}

/* n battle frames (battleRender's call, then its VSync), each at `factor`. */
static int battle(int n, int wait, int factor) {
    for (int i = 0; i < n; i++) {
        battleSpeedBattleFrame(wait, 0);
        if (vblank() != factor) {
            fprintf(stderr, "battle frame %d of %d: %dx, not %dx\n", i, n, hwGameSpeed(), factor);
            return 0;
        }
    }
    return 1;
}

/* Nothing of the speed's happened so far: the clock was never re-anchored
 * (hwSetGameSpeed never acted) and no picture is withheld. */
static int inert(void) {
    double now = hwNow();
    return gameSpeed == 1 && audioBaseA == 0 && audioBaseV == 0 && hwAudioTime(now) == now && !hidden && sinceShown == 0 &&
           !seenCdAudio;
}

/* The C runtime's environment too: on Windows getenv does not see SDL's. */
static void setEnv(const char* key, const char* value) {
#ifdef _WIN32
    _putenv_s(key, value);
#endif
    if (value[0] != '\0') SDL_setenv_unsafe(key, value, 1);
    else SDL_unsetenv_unsafe(key);
}

static int show(void) {
    printf("field_speed=%d battle_speed=%d\n", fieldSpeedChosen(), battleSpeedChosen());
    return 0;
}

static int expectSetting(const char* key, int expected) {
    int actual = settingsInt(key, -1);
    if (actual == expected) return 1;
    fprintf(stderr, "%s: expected %d, got %d (-1 means missing or invalid)\n", key, expected, actual);
    return 0;
}

static int selectFieldOff(int pin) {
    /* Distinguish the held 4x from the remembered 2x. */
    if (pin) settingsPin("field_speed", "4");
    if (!expectSetting("field_speed", 4)) return 1;
    fieldSpeedSetChosen(0);
    return expectSetting("field_speed", pin ? 4 : 0) ? 0 : 1;
}

static int expectTransitionSpeed(const char* step, int expectedChoice) {
    int chosen = transitionSpeedChosen();
    int wanted = transitionSpeedWanted();
    int expectedFactor = expectedChoice ? HW_GAME_SPEED_MAX : 1;
    if (chosen == expectedChoice && wanted == expectedFactor) return 1;
    fprintf(stderr, "%s: expected transition choice %d and factor %dx, got %d and %dx\n",
            step, expectedChoice, expectedFactor, chosen, wanted);
    return 0;
}

static int testTransitionSettingsCache(void) {
    pcTransitionRoom(1);
    if (!expectTransitionSpeed("prime cache", 0)) return 1;
    settingsSetInt("speedup_transitions", 1);
    if (!expectTransitionSpeed("settingsSetInt", 1)) return 1;
    settingsPin("speedup_transitions", "0");
    if (!expectTransitionSpeed("settingsPin", 0)) return 1;
    settingsUnpinAll();
    if (!expectTransitionSpeed("settingsUnpinAll", 1)) return 1;
    settingsUnset("speedup_transitions");
    return expectTransitionSpeed("settingsUnset", 0) ? 0 : 1;
}

static const int others[] = {PC_WIDE_KERNEL, PC_WIDE_BATTLE, PC_WIDE_BATTLING, PC_WIDE_MENU, PC_WIDE_MOVIE};
static const int places[] = {PC_WIDE_FIELD, PC_WIDE_WORLDMAP};
static const int fast[] = {2, 4};

int main(int argc, char** argv) {
    if (argc > 1) {
        if (!SDL_Init(0)) return 2;
        if (argc == 2 && strcmp(argv[1], "--show") == 0) return show();
        if (argc == 2 && strcmp(argv[1], "--transition-settings-cache") == 0) {
            int result = testTransitionSettingsCache();
            SDL_Quit();
            return result;
        }
        if (argc == 3 && strcmp(argv[1], "--set-field") == 0) {
            fieldSpeedSetChosen(atoi(argv[2]));
            return show();
        }
        if (argc == 3 && strcmp(argv[1], "--set-battle") == 0) {
            battleSpeedSetChosen(atoi(argv[2]));
            return show();
        }
        if (argc == 2 && strcmp(argv[1], "--seed-field-choice") == 0) {
            settingsSetInt("field_speed", 2);
            settingsSetInt("field_speed_last_fast", 2);
            if (settingsSave()) return 0;
            fprintf(stderr, "could not save the field speed fixture\n");
            return 1;
        }
        if (argc == 3 && strcmp(argv[1], "--select-field-off") == 0) {
            if (strcmp(argv[2], "pin") == 0) return selectFieldOff(1);
            if (strcmp(argv[2], "override") == 0) return selectFieldOff(0);
        }
        if (argc == 4 && strcmp(argv[1], "--expect-field") == 0) {
            int choice = expectSetting("field_speed", atoi(argv[2]));
            int lastFast = expectSetting("field_speed_last_fast", atoi(argv[3]));
            return choice && lastFast ? 0 : 1;
        }
        fprintf(stderr, "usage: fieldspeedtest [--show | --set-field N | --set-battle N | "
                        "--seed-field-choice | --select-field-off pin|override | --expect-field N LAST_FAST | "
                        "--transition-settings-cache]\n");
        return 2;
    }
    setEnv("XG_CLOCK", "step");
    setEnv("XG_SETTINGS", "none");
    setEnv("XG_BATTLE_SPEED", "");
    setEnv("XG_FIELD_SPEED", "");
    setEnv("XG_SPEEDUP_TRANSITIONS", "");
    setEnv("XG_BATTLE_SPEED_LOG", "");
    CHECK(SDL_Init(0));
    CHECK(hwInit() && stepClock);
    XgState before, after;

    /* The defaults: both off. */
    section = "defaults";
    CHECK(fieldSpeedChosen() == 0 && battleSpeedChosen() == 0);
    CHECK(fieldSpeedWanted() == 1);

    /* Off, then 1x: every kind, CD audio and a movie leave the clock and
     * battlespeed.c's state as they were. */
    for (int pass = 0; pass < 2; pass++) {
        section = pass == 0 ? "off" : "1x";
        if (pass == 1) {
            fieldSpeedSetChosen(1);
            CHECK(fieldSpeedChosen() == 1 && battleSpeedChosen() == 0);
        }
        stateSave(&before);
        uint32_t c0 = hwVSyncCount();
        for (int k = 0; k < PC_WIDE_KINDS; k++) {
            pcWideSetMode(k);
            CHECK(steady(40, 1) && inert());
        }
        pcWideSetMode(PC_WIDE_FIELD);
        cdQueued = 100;
        CHECK(steady(40, 1) && inert());
        cdQueued = 0;
        pcFieldMovieBlock(1);
        CHECK(steady(40, 1) && inert());
        pcFieldMovieBlock(0);
        pcWideSetMode(PC_WIDE_WORLDMAP);
        CHECK(steady(40, 1) && inert());
        CHECK(hwVSyncCount() - c0 == 40u * (PC_WIDE_KINDS + 3));
        stateSave(&after);
        CHECK(before.at == after.at && memcmp(before.bytes, after.bytes, before.at) == 0);
        CHECK(fieldSpeedWanted() == 1);
    }

    /* The setting's values: 0, 1, 2, 4; battle_speed is not its business. */
    section = "normalize";
    static const int given[] = {-3, 0, 1, 2, 3, 4, 5, 99}, kept[] = {0, 0, 1, 2, 2, 4, 4, 4};
    for (int i = 0; i < 8; i++) {
        fieldSpeedSetChosen(given[i]);
        CHECK(fieldSpeedChosen() == kept[i] && battleSpeedChosen() == 0);
    }
    battleSpeedSetChosen(2);
    CHECK(fieldSpeedChosen() == 4 && battleSpeedChosen() == 2);
    fieldSpeedSetChosen(2);
    CHECK(fieldSpeedChosen() == 2 && battleSpeedChosen() == 2);
    battleSpeedSetChosen(0);
    CHECK(fieldSpeedChosen() == 2 && battleSpeedChosen() == 0);
    section = "contexts";
    pcWideSetMode(PC_WIDE_KERNEL);
    CHECK(steady(4, 1) && inert()); /* on, on another screen: still nothing happened */

    /* 2x and 4x on the field and the world map: the vblanks keep their period
     * on the game's clock, the audio clock gets a half or a quarter of it,
     * one picture in two or four is shown. */
    section = "field and world map";
    for (int f = 0; f < 2; f++) {
        for (int p = 0; p < 2; p++) {
            fieldSpeedSetChosen(fast[f]);
            pcWideSetMode(places[p]);
            CHECK(vblank() == fast[f]); /* from the first vblank */
            CHECK(steady(fast[f] * 4 - 1, fast[f]));
            double g0 = hwNow(), a0 = hwAudioTime(g0), period = hwVSyncPeriod();
            uint32_t c0 = hwVSyncCount();
            CHECK(steady(240, fast[f]));
            double g1 = hwNow(), a1 = hwAudioTime(g1);
            CHECK(hwVSyncCount() - c0 == 240 && fabs((g1 - g0) - 240 * period) < 2 * period);
            CHECK(fabs((a1 - a0) - (g1 - g0) / fast[f]) < 1e-9);
            pcWideSetMode(PC_WIDE_KERNEL);
            CHECK(vblank() == 1 && !battleSpeedHidden());
        }
    }

    /* Every other kind is at 1x from its first vblank, as a mode of its own
     * (bootGame) and nested (a menu over the field: set, then the old kind
     * put back), and the field's speed is back with the field. A battle
     * mode without battle frames is the battle's loading. */
    section = "contexts";
    for (int f = 0; f < 2; f++) {
        fieldSpeedSetChosen(fast[f]);
        for (int p = 0; p < 2; p++) {
            pcWideSetMode(places[p]);
            CHECK(vblank() == fast[f]);
            for (int o = 0; o < 5; o++) {
                int old = pcWideSetMode(others[o]);
                CHECK(old == places[p]);
                CHECK(fieldSpeedWanted() == 1);
                CHECK(steady(40, 1));
                pcWideSetMode(old);
                CHECK(vblank() == fast[f]);
                CHECK(steady(8, fast[f]));
            }
        }
    }

    /* Battles: battle_speed alone decides them, field_speed the field. */
    section = "battles";
    fieldSpeedSetChosen(4);
    pcWideSetMode(PC_WIDE_FIELD);
    CHECK(vblank() == 4);
    pcWideSetMode(PC_WIDE_BATTLE);
    CHECK(steady(30, 1));       /* loading */
    CHECK(battle(60, 0, 1));    /* battle speed off: 1x, whatever the field's */
    battleSpeedSetChosen(1);
    CHECK(battle(60, 0, 1) && fieldSpeedChosen() == 4);
    battleSpeedSetChosen(2);
    CHECK(fieldSpeedChosen() == 4 && battleSpeedChosen() == 2);
    CHECK(battle(60, 0, 2));    /* its own 2x, not the field's 4x */
    CHECK(battle(20, 1, 1));    /* waiting for the player */
    CHECK(battle(20, 0, 2));
    CHECK(battleSpeedStep() == 1 && battleSpeedChosen() == 4 && fieldSpeedChosen() == 4); /* the battle's control */
    fieldSpeedSetChosen(2);
    CHECK(battle(40, 0, 4) && battleSpeedChosen() == 4); /* 4x in the battle, the field's at 2x */
    pcWideSetMode(PC_WIDE_FIELD);
    CHECK(steady(BATTLE_GAP - 1, 4)); /* battle frames up to BATTLE_GAP vblanks ago: still the battle's */
    CHECK(vblank() == 2 && steady(40, 2));
    pcWideSetMode(PC_WIDE_BATTLE);
    CHECK(steady(30, 1));
    CHECK(battle(40, 0, 4));
    fieldSpeedSetChosen(0);     /* the field's off: the battle's stays */
    CHECK(battle(40, 0, 4) && battleSpeedChosen() == 4);
    pcWideSetMode(PC_WIDE_FIELD);
    hwWaitVSync();
    for (int i = 0; i < BATTLE_GAP + 1; i++) hwWaitVSync();
    CHECK(steady(40, 1));       /* ... and the field at 1x */
    fieldSpeedSetChosen(4);
    battleSpeedSetChosen(0);
    CHECK(fieldSpeedChosen() == 4 && battleSpeedChosen() == 0);
    CHECK(vblank() == 4);
    CHECK(battleSpeedStep() == 0 && fieldSpeedChosen() == 4); /* the battle's control: nothing on the field */

    /* A field movie, through the field's own calls, with no CD audio queued:
     * 1x from the first vblank after its start to its end, time after time. */
    section = "movie";
    cdQueued = 0;
    onlyUpdateDirector = 0;
    memset(&fieldMovieParams, 0, sizeof fieldMovieParams);
    for (int f = 0; f < 2; f++) {
        fieldSpeedSetChosen(fast[f]);
        pcWideSetMode(PC_WIDE_FIELD);
        CHECK(vblank() == fast[f] && steady(CD_AUDIO_HOLD + 8, fast[f])); /* (no CD audio holds it) */
        for (int rep = 0; rep < 4; rep++) {
            pcFieldMovieBlock(1);
            CHECK(kind == PC_WIDE_FIELD && spuCdQueued() == 0);
            CHECK(vblank() == 1 && !battleSpeedHidden()); /* the first vblank of the movie */
            CHECK((wideBlocked & PC_WIDE_BLOCK_MOVIE) != 0);
            CHECK(steady(rep == 0 ? 400 : 30, 1)); /* a silent movie */
            pcFieldMovieBlock(0);
            CHECK(vblank() == fast[f] && (wideBlocked & PC_WIDE_BLOCK_MOVIE) == 0);
            CHECK(steady(8, fast[f]));
        }
        /* The movie beside a running field, outside the frame buffers: the
         * wide picture is not blocked; the speed is held all the same. */
        onlyUpdateDirector = 2;
        fieldMapNumber = 0x4000 | 41;
        fieldMovieParams.m0_movieId = 5;
        movieEnds = 0;
        fieldMovieParams.m2_buffer0X = fieldMovieParams.m6_buffer1X = 0x200;
        fieldMovieParams.m10_modeAndSize[1] = fieldMovieParams.m10_modeAndSize[2] = 64;
        pcFieldMovieBlock(1);
        CHECK(movieEnds == 0); /* wide.c changes on to 0 for this picture */
        CHECK((wideBlocked & PC_WIDE_BLOCK_MOVIE) == 0);
        CHECK(vblank() == 1 && steady(60, 1));
        pcFieldMovieBlock(0);
        CHECK(movieEnds == 1 && endedDisc == 2 && endedRoom == 41 && endedMovie == 5);
        onlyUpdateDirector = 0;
        memset(&fieldMovieParams, 0, sizeof fieldMovieParams);
        CHECK(vblank() == fast[f]);
        /* A movie with XA audio: the CD audio rule holds on after its end. */
        pcFieldMovieBlock(1);
        cdQueued = 100;
        CHECK(steady(50, 1));
        pcFieldMovieBlock(0);
        cdQueued = 0;
        CHECK(steady(CD_AUDIO_HOLD, 1));
        CHECK(steady(8, fast[f]));
        /* The setting changed inside a movie: the movie is known all along. */
        fieldSpeedSetChosen(0);
        CHECK(vblank() == 1);
        pcFieldMovieBlock(1);
        CHECK(steady(4, 1));
        fieldSpeedSetChosen(fast[f]);
        CHECK(steady(20, 1));
        pcFieldMovieBlock(0);
        CHECK(vblank() == fast[f]);
        /* Started twice, ended once (a flag, as the wide picture's block);
         * ended with none playing. */
        pcFieldMovieBlock(1);
        pcFieldMovieBlock(1);
        CHECK(steady(4, 1));
        pcFieldMovieBlock(0);
        CHECK(vblank() == fast[f]);
        pcFieldMovieBlock(0);
        CHECK(steady(4, fast[f]));
    }

    /* The flag's life: it ends with the field mode (pcFieldWideExit, the
     * field's start and end), means nothing on the world map, and a soft
     * reset in a movie leaves nothing behind for the next field. */
    section = "movie lifecycle";
    for (int f = 0; f < 2; f++) {
        fieldSpeedSetChosen(fast[f]);
        pcWideSetMode(PC_WIDE_FIELD);
        CHECK(vblank() == fast[f]);
        pcFieldMovieBlock(1);
        CHECK(steady(4, 1));
        pcFieldWideExit(); /* the field ends in the movie (a mode change) */
        pcWideSetMode(PC_WIDE_BATTLE);
        CHECK(steady(4, 1));
        pcWideSetMode(PC_WIDE_FIELD);
        CHECK(vblank() == fast[f] && (wideBlocked & PC_WIDE_BLOCK_MOVIE) == 0);
        pcFieldMovieBlock(1);
        CHECK(steady(4, 1));
        portSoftReset(); /* no call of the field's */
        CHECK(steady(4, 1));
        pcWideSetMode(PC_WIDE_WORLDMAP); /* a save loaded on the world map */
        CHECK(vblank() == fast[f] && steady(8, fast[f]));
        pcWideSetMode(PC_WIDE_FIELD);
        pcFieldWideExit(); /* the field's start */
        CHECK(vblank() == fast[f] && steady(8, fast[f]));
    }

    /* Save states and rewind: the flag is in battleSpeedStateIo's part. A
     * state from inside a movie loads into the movie; one from before it
     * leaves none. */
    section = "state";
    for (int f = 0; f < 2; f++) {
        fieldSpeedSetChosen(fast[f]);
        pcWideSetMode(PC_WIDE_FIELD);
        CHECK(vblank() == fast[f]);
        stateSave(&before); /* no movie */
        pcFieldMovieBlock(1);
        CHECK(steady(6, 1));
        stateSave(&after); /* in the movie */
        CHECK(after.at == before.at && after.at > 0);
        stateLoad(&before); /* rewound to before it */
        CHECK(vblank() == fast[f] && steady(8, fast[f]));
        stateLoad(&after); /* and into it again */
        CHECK(vblank() == 1 && steady(30, 1));
        pcFieldMovieBlock(0);
        CHECK(vblank() == fast[f]);
        stateLoad(&after); /* after its end, back into it */
        CHECK(vblank() == 1 && steady(30, 1));
        stateLoad(&before);
        CHECK(vblank() == fast[f]);
    }

    /* battlespeed.c's rules hold over the field's speed too. */
    section = "safeguards";
    fieldSpeedSetChosen(4);
    pcWideSetMode(PC_WIDE_WORLDMAP);
    CHECK(vblank() == 4);
    online = 1;
    CHECK(steady(20, 1));
    online = 0;
    CHECK(vblank() == 4);
    replaying = 1;
    CHECK(steady(20, 1));
    replaying = 0;
    CHECK(vblank() == 4);
    cdQueued = 100;
    CHECK(steady(20, 1));
    cdQueued = 0;
    CHECK(steady(CD_AUDIO_HOLD, 1));
    CHECK(vblank() == 4);
    cdQueued = 3; /* what a stream leaves in the CD input (cdin.c starves on it): no hold */
    CHECK(steady(20, 4));
    cdQueued = CD_AUDIO_RESIDUE + 1;
    CHECK(steady(20, 1));
    cdQueued = 0;
    CHECK(steady(CD_AUDIO_HOLD, 1));
    CHECK(vblank() == 4);

    /* Turned off and changed over and over: each vblank has the factor of
     * the setting then, and at 1x the audio clock is the game's rate again. */
    section = "transitions";
    static const int seq[] = {4, 2, 1, 4, 0, 2, 4, 2, 0, 4, 1, 2, 0};
    for (int p = 0; p < 2; p++) {
        pcWideSetMode(places[p]);
        for (int i = 0; i < (int)(sizeof seq / sizeof seq[0]); i++) {
            int want = seq[i] <= 1 ? 1 : seq[i];
            fieldSpeedSetChosen(seq[i]);
            CHECK(vblank() == want);
            double g0 = hwNow(), a0 = hwAudioTime(g0);
            CHECK(steady(16, want));
            double g1 = hwNow(), a1 = hwAudioTime(g1);
            CHECK(fabs((a1 - a0) - (g1 - g0) / want) < 1e-9);
            if (want == 1) CHECK(!battleSpeedHidden() && sinceShown == 0);
            int old = pcWideSetMode(PC_WIDE_MENU); /* its menu, at every setting */
            CHECK(steady(6, 1));
            pcWideSetMode(old);
        }
    }
    CHECK(fieldSpeedChosen() == 0 && battleSpeedChosen() == 0 && hwGameSpeed() == 1);

    /* Speedup transitions: off, the game's marks change nothing; on, the
     * main menu's way in (the field's or the world map's fade and load, then
     * the menu's opening) and its way out run at HW_GAME_SPEED_MAX, the
     * menu's loop at 1x, the audio clock a quarter of the game's meanwhile. */
    section = "menu transitions";
    {
        const int T = HW_GAME_SPEED_MAX;
        CHECK(transitionSpeedChosen() == 0 && transitionSpeedWanted() == 1);
        for (int p = 0; p < 2; p++) {
            pcWideSetMode(places[p]);
            pcTransitionMenu(1); /* off */
            CHECK(steady(6, 1));
            int old = pcWideSetMode(PC_WIDE_MENU);
            CHECK(steady(6, 1));
            pcTransitionMenuIdle(1);
            CHECK(steady(6, 1));
            pcTransitionMenuIdle(0);
            CHECK(steady(6, 1));
            pcWideSetMode(old);
            pcTransitionMenu(0);
            CHECK(steady(6, 1));

            transitionSpeedSetChosen(1); /* on */
            CHECK(transitionSpeedChosen() == 1);
            CHECK(steady(8, 1)); /* the field or the world map itself */
            pcTransitionMenu(1); /* the way in */
            CHECK(vblank() == T);
            double g0 = hwNow(), a0 = hwAudioTime(g0);
            CHECK(steady(16, T));
            double g1 = hwNow(), a1 = hwAudioTime(g1);
            CHECK(fabs((a1 - a0) - (g1 - g0) / T) < 1e-9);
            old = pcWideSetMode(PC_WIDE_MENU); /* the menu's opening */
            CHECK(steady(16, T));
            pcTransitionMenuIdle(1); /* its loop waits for the player */
            CHECK(vblank() == 1 && steady(30, 1));
            pcTransitionMenuIdle(0); /* the way out */
            CHECK(vblank() == T && steady(16, T));
            pcWideSetMode(old); /* the reload and the fade back */
            CHECK(steady(16, T));
            pcTransitionMenu(0); /* the screen is the field's again */
            CHECK(vblank() == 1 && steady(8, 1));

            pcTransitionMenu(0); /* another menu (a shop, the party): not marked */
            old = pcWideSetMode(PC_WIDE_MENU);
            CHECK(steady(12, 1));
            pcWideSetMode(old);

            fieldSpeedSetChosen(2); /* with Field speed: the faster of the two */
            CHECK(vblank() == 2 && steady(8, 2));
            pcTransitionMenu(1);
            CHECK(vblank() == T && steady(8, T));
            pcTransitionMenuIdle(1);
            old = pcWideSetMode(PC_WIDE_MENU);
            CHECK(vblank() == 1 && steady(8, 1)); /* the menu: Field speed's 1x, not the field's */
            pcWideSetMode(old);
            pcTransitionMenu(0);
            CHECK(vblank() == 2);
            fieldSpeedSetChosen(0);

            pcTransitionMenu(1); /* the rules hold */
            CHECK(vblank() == T);
            online = 1;
            CHECK(steady(10, 1));
            online = 0;
            CHECK(vblank() == T);
            replaying = 1;
            CHECK(steady(10, 1));
            replaying = 0;
            CHECK(vblank() == T);
            cdQueued = 100;
            CHECK(steady(10, 1));
            cdQueued = 0;
            CHECK(steady(CD_AUDIO_HOLD, 1));
            CHECK(vblank() == T);

            stateSave(&before); /* the marks in a state: on the way in */
            pcTransitionMenuIdle(1);
            stateSave(&after); /* in the menu's loop */
            CHECK(after.at == before.at && after.at > 0);
            CHECK(vblank() == 1);
            stateLoad(&before);
            CHECK(vblank() == T && steady(8, T));
            stateLoad(&after);
            CHECK(vblank() == 1 && steady(8, 1));
            pcTransitionMenu(0);
            CHECK(vblank() == 1);
            stateLoad(&before); /* back onto the way in from the field */
            CHECK(vblank() == T);
            pcTransitionMenu(0);
            transitionSpeedSetChosen(0); /* off again: the marks are ignored */
            pcTransitionMenu(1);
            CHECK(vblank() == 1 && steady(8, 1));
            pcTransitionMenu(0);
        }

        /* A way in that starts while the last stretch was left idle (after a
         * state load, say, with no way out between): the new way in clears
         * the idle mark and runs at T. */
        transitionSpeedSetChosen(1);
        pcTransitionMenu(1);
        pcTransitionMenuIdle(1);
        CHECK(vblank() == 1);
        pcTransitionMenu(1);
        CHECK(vblank() == T && steady(8, T));
        pcTransitionMenu(0);
        transitionSpeedSetChosen(0);

        /* A room change (transitionFields): its stretch at T; the new room's
         * fade-in after it, the player in control, at the field's own speed. */
        pcWideSetMode(PC_WIDE_FIELD);
        pcTransitionRoom(1); /* off */
        CHECK(steady(6, 1));
        pcTransitionRoom(0);
        transitionSpeedSetChosen(1);
        CHECK(steady(4, 1));
        pcTransitionRoom(1);
        CHECK(vblank() == T && steady(12, T));
        pcTransitionRoom(0);
        CHECK(vblank() == 1 && steady(6, 1));
        fieldSpeedSetChosen(2); /* with Field speed: T in the change, 2 after it */
        CHECK(vblank() == 2);
        pcTransitionRoom(1);
        CHECK(vblank() == T && steady(8, T));
        pcTransitionRoom(0);
        CHECK(vblank() == 2 && steady(8, 2));
        fieldSpeedSetChosen(0);
        pcTransitionRoom(1); /* in a state */
        stateSave(&before);
        pcTransitionRoom(0);
        CHECK(vblank() == 1);
        stateLoad(&before);
        CHECK(vblank() == T);
        transitionSpeedReset(); /* a soft reset: every mark off */
        CHECK(vblank() == 1 && steady(6, 1));
        pcTransitionMenu(1);
        CHECK(vblank() == T);
        transitionSpeedReset();
        CHECK(vblank() == 1);
        pcTransitionRoom(1); /* an exit to the world map: the field mode ends without transitionFields */
        CHECK(vblank() == T);
        pcFieldWideExit();
        CHECK(vblank() == 1 && steady(6, 1));

        /* A battle's way in (xg-g87xt): from the encounter's roll on the field
         * or the world map, across the field's mode end and the loader (the
         * shatter, no battle frames yet), at T; from the battle's first frame
         * on, Battle speed's: 1x with it off, its own speed with it on. */
        section = "battle transitions";
        for (int p = 0; p < 2; p++) {
            pcWideSetMode(places[p]);
            transitionSpeedSetChosen(0);
            pcTransitionBattle(1); /* off: the mark changes nothing */
            CHECK(steady(6, 1));
            pcTransitionBattle(0);
            transitionSpeedSetChosen(1);
            CHECK(steady(4, 1)); /* the field or the world map itself */
            pcTransitionBattle(1); /* the encounter: the field waits for the battle's module and music */
            CHECK(vblank() == T);
            double g0 = hwNow(), a0 = hwAudioTime(g0);
            CHECK(steady(12, T));
            double g1 = hwNow(), a1 = hwAudioTime(g1);
            CHECK(fabs((a1 - a0) - (g1 - g0) / T) < 1e-9); /* the music at its tempo */
            pcFieldWideExit(); /* the mode's end: the room's mark goes, the battle's stays */
            pcWideSetMode(PC_WIDE_BATTLE);
            CHECK(steady(30, T)); /* the shatter and the loads */
            stateSave(&before); /* in a state */
            pcTransitionBattle(0); /* the battle's first frame */
            CHECK(battle(20, 0, 1)); /* Battle speed off: 1x */
            stateLoad(&before);
            CHECK(vblank() == T && steady(8, T));
            pcTransitionBattle(0);
            battleSpeedSetChosen(2);
            CHECK(battle(20, 0, 2) && battle(10, 1, 1) && battle(5, 0, 2)); /* its own speed; the player's turn at 1x */
            pcTransitionBattle(1); /* a chained battle's loader: the battle's speed until its frames are BATTLE_GAP old */
            CHECK(steady(BATTLE_GAP - 1, 2) && vblank() == T && steady(8, T));
            pcTransitionBattle(0);
            CHECK(battle(10, 0, 2));
            battleSpeedSetChosen(0);
            for (int i = 0; i < BATTLE_GAP + 1; i++) hwWaitVSync();
            pcWideSetMode(places[p]);
            CHECK(steady(6, 1));
        }
        pcTransitionBattle(1); /* the rules hold */
        CHECK(vblank() == T);
        online = 1;
        CHECK(steady(10, 1));
        online = 0;
        replaying = 1;
        CHECK(steady(10, 1));
        replaying = 0;
        CHECK(vblank() == T);
        transitionSpeedReset(); /* a soft reset */
        CHECK(vblank() == 1 && steady(6, 1));
        transitionSpeedSetChosen(0);
        CHECK(transitionSpeedChosen() == 0 && hwGameSpeed() == 1);
    }

    /* The control: Tab and Select+R2 step field_speed on the field and the
     * world map, with the option on; nowhere else, and in a battle they are
     * battle_speed's. */
    section = "control";
    enum { L2 = 0x0001, R2 = 0x0002, L1 = 0x0004, R1 = 0x0008, CROSS = 0x0040, SEL = 0x0100, START = 0x0800 };
    static const int cycle[] = {2, 4, 1, 2, 4};
    for (int p = 0; p < 2; p++) {
        pcWideSetMode(places[p]);
        fieldSpeedSetChosen(0);
        CHECK(fieldSpeedStep() == 0 && battleSpeedKey(SDL_SCANCODE_TAB, 0) == 0 && fieldSpeedChosen() == 0); /* off */
        battleSpeedPad(0);
        battleSpeedPad(SEL | R2);
        CHECK(fieldSpeedChosen() == 0);
        battleSpeedPad(0);
        fieldSpeedSetChosen(1);
        for (int i = 0; i < 5; i++) {
            CHECK(battleSpeedKey(SDL_SCANCODE_TAB, 0) == 1 && fieldSpeedChosen() == cycle[i] && battleSpeedChosen() == 0);
        }
        CHECK(battleSpeedKey(SDL_SCANCODE_TAB, SDL_KMOD_SHIFT) == 0 && fieldSpeedChosen() == 4); /* not the key */
        fieldSpeedSetChosen(1);
        battleSpeedPad(SEL); /* Select, then R2 */
        CHECK(fieldSpeedChosen() == 1);
        battleSpeedPad(SEL | R2);
        CHECK(fieldSpeedChosen() == 2);
        battleSpeedPad(SEL | R2); /* held: once */
        CHECK(fieldSpeedChosen() == 2);
        battleSpeedPad(0);
        battleSpeedPad(R2); /* R2, then Select */
        battleSpeedPad(R2 | SEL);
        CHECK(fieldSpeedChosen() == 4);
        battleSpeedPad(0);
        battleSpeedPad(SEL | R2); /* together */
        CHECK(fieldSpeedChosen() == 1);
        battleSpeedPad(L1 | R1 | START);
        battleSpeedPad(L1 | R1 | START | SEL | R2); /* inside the soft reset's buttons: nothing */
        CHECK(fieldSpeedChosen() == 1);
        battleSpeedPad(0);
        online = 1; /* online: a note, and 1x stays */
        CHECK(fieldSpeedStep() == 1 && fieldSpeedChosen() == 1);
        online = 0;
        /* The notices: the new speed, or online the reason and 1x with the
         * chosen speed kept; off, none. */
        fieldSpeedSetChosen(0);
        noteClear();
        CHECK(fieldSpeedStep() == 0 && notes == 0);
        fieldSpeedSetChosen(1);
        noteClear();
        CHECK(fieldSpeedStep() == 1 && fieldSpeedChosen() == 2 && noteIs("Field speed %dx", NULL, 2));
        fieldSpeedSetChosen(4);
        noteClear();
        CHECK(fieldSpeedStep() == 1 && fieldSpeedChosen() == 1 && noteIs("Field speed %dx", NULL, 1));
        online = 1;
        for (int s = 2; s <= 4; s += 2) {
            fieldSpeedSetChosen(s);
            noteClear();
            CHECK(fieldSpeedStep() == 1 && fieldSpeedChosen() == s &&
                  noteIs("Field speed %dx", "Online play stays at 1x", 1));
        }
        online = 0;
        fieldSpeedSetChosen(1);
    }
    for (int o = 0; o < 5; o++) { /* the menus over them, a battle's loading, the kernel's screens, the movie mode */
        pcWideSetMode(others[o]);
        noteClear();
        CHECK(fieldSpeedStep() == 0 && notes == 0); /* off the screen: no notice */
        CHECK(fieldSpeedStep() == 0 && battleSpeedKey(SDL_SCANCODE_TAB, 0) == 0);
        battleSpeedPad(SEL | R2);
        battleSpeedPad(0);
        CHECK(fieldSpeedChosen() == 1 && battleSpeedChosen() == 0);
    }
    pcWideSetMode(PC_WIDE_BATTLE); /* in a battle: battle speed's control */
    battleSpeedSetChosen(1);
    battleSpeedBattleFrame(0, 0);
    CHECK(battleSpeedKey(SDL_SCANCODE_TAB, 0) == 1 && battleSpeedChosen() == 2 && fieldSpeedChosen() == 1);
    battleSpeedPad(SEL | R2);
    battleSpeedPad(0);
    CHECK(battleSpeedChosen() == 4 && fieldSpeedChosen() == 1);
    battleSpeedSetChosen(0);
    for (int i = 0; i < BATTLE_GAP + 2; i++) hwWaitVSync();
    settingsSet("field_speed_key", "F7"); /* the keys of its own */
    settingsSet("field_speed_button", "l1+r1");
    pcWideSetMode(PC_WIDE_FIELD);
    CHECK(battleSpeedKey(SDL_SCANCODE_TAB, 0) == 0 && fieldSpeedChosen() == 1);
    CHECK(battleSpeedKey(SDL_SCANCODE_F7, 0) == 1 && fieldSpeedChosen() == 2);
    battleSpeedPad(SEL | R2);
    battleSpeedPad(0);
    CHECK(fieldSpeedChosen() == 2);
    battleSpeedPad(L1 | R1);
    battleSpeedPad(0);
    CHECK(fieldSpeedChosen() == 4);

    /* Select as the port's chord button on the field and the world map. */
    section = "select chord";
    CHECK(speedControlHoldsSelect() == 0); /* field_speed_button without Select: */
    CHECK(selectChordFilter(SEL) == SEL && selectChordFilter(SEL | R2) == (SEL | R2) && selectChordFilter(0) == 0);
    settingsUnset("field_speed_key");
    settingsUnset("field_speed_button");
    for (int p = 0; p < 2; p++) {
        pcWideSetMode(places[p]);
        fieldSpeedSetChosen(0); /* off: as they are */
        static const unsigned plain[] = {SEL, SEL | R2, R2, 0, SEL | L1, SEL, 0};
        for (int i = 0; i < 7; i++) CHECK(selectChordFilter(plain[i]) == plain[i]);
        fieldSpeedSetChosen(1);
        CHECK(speedControlHoldsSelect() == 1);
        /* A lone Select: kept while held, the game's as it is let go. */
        CHECK(selectChordFilter(0) == 0);
        for (int i = 0; i < 5; i++) CHECK(selectChordFilter(SEL) == 0);
        for (int i = 0; i < SELECT_TAP; i++) CHECK(selectChordFilter(0) == SEL);
        CHECK(selectChordFilter(0) == 0);
        /* Select, then R2: neither reaches the game, R2 until let go. */
        CHECK(selectChordFilter(SEL) == 0 && selectChordFilter(SEL | R2) == 0 && selectChordFilter(SEL | R2) == 0);
        CHECK(selectChordFilter(R2) == 0 && selectChordFilter(0) == 0 && selectChordFilter(0) == 0);
        /* R2 held, then Select: R2 the game's all along, Select never. */
        CHECK(selectChordFilter(R2) == R2 && selectChordFilter(R2 | SEL) == R2 && selectChordFilter(R2) == R2);
        CHECK(selectChordFilter(0) == 0);
        /* Together (rewind's Select+L2 as well), and an L1 joining later. */
        CHECK(selectChordFilter(SEL | L2) == 0 && selectChordFilter(SEL | L2 | L1) == 0 && selectChordFilter(L1) == 0);
        CHECK(selectChordFilter(0) == 0 && selectChordFilter(0) == 0);
        /* Another button with Select: the game's; Select comes as it is let go. */
        CHECK(selectChordFilter(SEL | CROSS) == CROSS && selectChordFilter(CROSS) == (CROSS | SEL));
        for (int i = 1; i < SELECT_TAP; i++) CHECK(selectChordFilter(0) == SEL);
        CHECK(selectChordFilter(0) == 0);
        /* Pressed again while handed over: kept again. */
        CHECK(selectChordFilter(SEL) == 0 && selectChordFilter(0) == SEL && selectChordFilter(SEL) == 0);
        CHECK(selectChordFilter(SEL | R2) == 0 && selectChordFilter(0) == 0);
        /* Start: the soft reset's buttons go through as they are. */
        CHECK(selectChordFilter(SEL) == 0 && selectChordFilter(SEL | START) == (SEL | START));
        CHECK(selectChordFilter(SEL | START | L1 | R1) == (SEL | START | L1 | R1) && selectChordFilter(0) == 0);
        CHECK(selectChordFilter(0) == 0);
        /* Online, and on a menu over the screen: as they are. */
        online = 1;
        CHECK(selectChordFilter(SEL) == SEL && selectChordFilter(SEL | R2) == (SEL | R2) && selectChordFilter(0) == 0);
        online = 0;
        int old = pcWideSetMode(PC_WIDE_MENU);
        CHECK(selectChordFilter(SEL) == SEL && selectChordFilter(0) == 0);
        /* Select held as the menu closes: the game has it already, so it stays
         * held, and its release hands nothing over. */
        CHECK(selectChordFilter(SEL) == SEL);
        pcWideSetMode(old);
        CHECK(selectChordFilter(SEL) == SEL && selectChordFilter(0) == 0 && selectChordFilter(0) == 0);
        /* ... and as the menu opens: the game's at once. */
        CHECK(selectChordFilter(SEL) == 0);
        pcWideSetMode(PC_WIDE_MENU);
        CHECK(selectChordFilter(SEL) == SEL && selectChordFilter(0) == 0);
        pcWideSetMode(old);
        CHECK(selectChordFilter(0) == 0);
    }
    fieldSpeedSetChosen(0);
    CHECK(fieldSpeedChosen() == 0 && battleSpeedChosen() == 0);

    /* A soft reset leaves the kernel's loads and logo at 1x until bootGame
     * names the next screen. Neither control may change the saved speeds. */
    battleSpeedSetChosen(2);
    for (int p = 0; p < 2; p++) {
        section = places[p] == PC_WIDE_FIELD ? "soft reset from field" : "soft reset from world map";
        pcWideSetMode(places[p]);
        fieldSpeedSetChosen(4);
        CHECK(!battleSpeedInBattle() && spuCdQueued() == 0);
        CHECK(vblank() == 4);
        uint32_t n = hwVSyncCount();
        noteClear();
        portSoftReset();
        CHECK(pcWideGetMode() == PC_WIDE_KERNEL);
        CHECK(hwVSyncCount() == n);
        for (uint32_t i = 1; i <= 8; i++) {
            CHECK(vblank() == 1 && !battleSpeedHidden());
            CHECK(hwVSyncCount() == n + i);
            CHECK(battleSpeedKey(SDL_SCANCODE_TAB, 0) == 0);
            CHECK(notes == 0 && fieldSpeedChosen() == 4 && battleSpeedChosen() == 2);
            battleSpeedPad(0);
            battleSpeedPad(SEL | R2);
            CHECK(notes == 0 && fieldSpeedChosen() == 4 && battleSpeedChosen() == 2);
        }
        battleSpeedPad(0);
        pcWideSetMode(PC_WIDE_FIELD);
        CHECK(vblank() == 4 && hwVSyncCount() == n + 9);
    }
    fieldSpeedSetChosen(0);
    battleSpeedSetChosen(0);
    CHECK(vblank() == 1 && !battleSpeedHidden());

    section = "toggle";
    pcWideSetMode(PC_WIDE_FIELD);
    settingsUnset("field_speed_last_fast");
    settingsUnset("battle_speed_last_fast");
    fieldSpeedSetChosen(1);
    CHECK(gameSpeedToggleKey(SDL_SCANCODE_SPACE, 0) == 1);
    CHECK(fieldSpeedChosen() == 2 && battleSpeedChosen() == 2 && vblank() == 2);
    fieldSpeedSetChosen(4);
    CHECK(gameSpeedToggleKey(SDL_SCANCODE_SPACE, 0) == 1);
    CHECK(fieldSpeedChosen() == 0 && battleSpeedChosen() == 0 && vblank() == 1);
    CHECK(gameSpeedToggleKey(SDL_SCANCODE_SPACE, 0) == 1);
    CHECK(fieldSpeedChosen() == 4 && battleSpeedChosen() == 2 && vblank() == 4);
    CHECK(battleSpeedKey(SDL_SCANCODE_TAB, 0) == 1 && fieldSpeedChosen() == 1);
    CHECK(gameSpeedToggleKey(SDL_SCANCODE_SPACE, 0) == 1 && fieldSpeedChosen() == 0);
    CHECK(gameSpeedToggleKey(SDL_SCANCODE_SPACE, 0) == 1 && fieldSpeedChosen() == 4);
    settingsPin("field_speed", "2");
    CHECK(gameSpeedToggleKey(SDL_SCANCODE_SPACE, 0) == 1 && fieldSpeedChosen() == 2 && battleSpeedChosen() == 0);
    settingsUnpinAll();
    CHECK(fieldSpeedChosen() == 4 && settingsInt("field_speed_last_fast", 0) == 4);
    fieldSpeedSetChosen(0);

    SDL_Quit();
    printf("Field speed: %d checks passed\n", checks);
    return 0;
}
