/*
 * PC start options that the game code asks for.
 *
 *   XG_BOOT_MODE=n   start in game mode n after the boot logo instead of the
 *                    opening movie (src/main/kernel.c gameModes): 0 is the
 *                    kernel's debug boot menu, 1 field, 2 battle, 3 worldmap,
 *                    4 battling, 5 menu, 6 movie
 *
 * A development start (XG_BOOT_MODE, or XG_FIELD alone) can also preset the
 * game state. The kernel applies these to gameState (0x8006D634 on the US
 * PS1; its layout is the PS1's) after initGameState and the boot logo, just
 * before the first mode starts (portStartState), in this order:
 *
 *   XG_PRESET=a,b    named presets (below)
 *   XG_PARTY=a,b,c   the party: character ids in m1D34_currentParty (255 =
 *                    empty slot), also added to the m1D30 member bits; ids
 *                    0-10, each once, the first not empty (as portRequestStart
 *                    takes them); fewer than three leave the rest empty
 *   XG_GAMESTATE=... any fields: "OFF[:SIZE]=VALUE" items separated by
 *                    commas; OFF is the byte offset in gameState, SIZE 1, 2
 *                    (default) or 4 bytes, numbers decimal or 0x hex. Field
 *                    script variable n is at 0x1930 + 2n.
 *   XG_FIELD=n       start the field mode in field n (0-729, m231A_fieldID); on
 *                    its own it implies XG_BOOT_MODE=1
 *   XG_MUSIC=n       the music (id 0-254) already playing as that first field
 *                    starts, as if the field before had played it: a field
 *                    whose script plays none keeps it (field 13 plays 0, the
 *                    Lahan theme, in the story). Unset: none, the game's own
 *                    silence after a cold start (portStartMusic, xg-xukn).
 *
 * A party, field or music that is not a number in its range is named on
 * stderr and left out (the game keeps its own value), never cut to the
 * field's width.
 *
 * Presets:
 *   disc2            field variable 82 (the current disc, 0 or 1) = 1, as the
 *                    game sets it from the inserted disc when a save loads;
 *                    start the run on disc 2 too (XG_DISC=<disc 2 .cue>)
 *
 * PCSX-Redux gets the same state with tools/start_state.py, which reads the
 * same variables and writes the same fields there.
 *
 * The extras' cutscene replay (port/src/extras/gallery.cpp) asks for such a
 * start from inside the program (portRequestStart): a field, its entrance
 * (gameState m2320, which the field takes as its variable 2), the story
 * progress (field variable 0) and the disc. It is applied once, by the next
 * kernelMain: the first one after `xenogears --extras`, or the soft reset
 * the game does for it at its next checkSoftReboot (kernel.c), as for
 * Start+Select+L1+R1; the disc it wants is put in first (portStartPrepare).
 *
 * A Battle arena match (system/arena.c pcArenaBootMode, pcArenaStartState)
 * arms its own start the same way, for the soft resets of the match: its
 * mode and game state then take the place of these options.
 *
 * An online session (system/netplay.c) sets its start (start.h
 * PortSessionStart: the mode, field, party, story progress and versus battle
 * its terms decide) in place of XG_BOOT_MODE, XG_FIELD, XG_PARTY,
 * XG_GAMESTATE and XG_VERSUS, with no music, for every boot until it lets go.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "main/game_state.h"
#include "pc_host.h"
#include "start.h"
#include "savestate.h"
#include "env.h"

/* Texture-dump context only; the renderer does not depend on game structs. */
int gpuTextureField(void) { return gameState.m231A_fieldID; }

/* The text of a start option, or NULL when it is unset or empty (for game-side
 * option readers compiled without libc, e.g. port/src/game/worldmap/start.c). */
const char* portOption(const char* name) {
    return envText(name);
}

/* An online session's start (start.h), in place of the environment's options while set. */
static struct {
    int set;
    PortSessionStart s;
} session;

int portSessionStart(PortSessionStart* out) {
    if (session.set && out != NULL) *out = session.s;
    return session.set;
}

/* The session's value of an option, or PORT_START_ENVIRONMENT: the environment's. */
static int sessionOr(const int* value) {
    return session.set ? *value : PORT_START_ENVIRONMENT;
}

int portStartVersus(int* table, int* config) {
    int t = sessionOr(&session.s.table), c = session.s.config;
    if (t == PORT_START_ENVIRONMENT) {
        const char* s = envText("XG_VERSUS");
        if (s == NULL) return 0;
        if (strcmp(s, "mirror") == 0) return 2;
        if (sscanf(s, "%d,%d", &t, &c) != 2) return -1;
    } else if (t < 0) {
        return 0;
    }
    if (table != NULL) *table = t;
    if (config != NULL) *config = c;
    return 1;
}

/* A start's field ids and party character ids (the extras' starts and XG_FIELD, XG_PARTY). */
#define START_FIELD_MAX 729
#define START_PARTY_MAX 10

/* A party's three ids: each 0-10 once, or 255 for an empty slot; and a leader, as
 * portRequestStart asks (slot 0 carries the field's player actor). */
static int partyValid(const int party[3]) {
    int members = 0;
    for (int i = 0; i < 3; i++) {
        int id = party[i];
        if (id == 255) {
            continue;
        }
        if (id < 0 || id > START_PARTY_MAX || (members & (1 << id))) {
            return 0;
        }
        members |= 1 << id;
    }
    return party[0] != 255;
}

/* XG_PARTY's ids: 1 when s holds one to three of them (a valid party), with the missing
 * slots empty (255); an empty item is an empty slot too ("0,,2"). */
static int parseParty(const char* s, int party[3]) {
    for (int i = 0; i < 3; i++) {
        party[i] = 255;
    }
    for (int i = 0; i < 3 && *s != '\0'; i++) {
        if (*s == ',') {
            s++;
            continue;
        }
        char* end;
        long id = strtol(s, &end, 0);
        if (end == s || (*end != ',' && *end != '\0') || id < 0 || id > 255) {
            return 0;
        }
        party[i] = (int)id;
        s = *end == ',' ? end + 1 : end;
    }
    return *s == '\0' && partyValid(party); /* no fourth id */
}

/* The extras' start request (see above). */
static struct {
    int pending; /* asked for: the next kernelMain applies it */
    int active;  /* this boot applied it: field mode until the next reset */
    PortStartRequest request;
    int music; /* the start's music for its first field boot, 1 + id; 0 none or taken (portStartMusic) */
} start;

/* system/netplay.c and system/slowdown.c (weak: tests link this file without them). */
int netplayRefuses(const char* what) __attribute__((weak)); /* system/netplay.c: not in an online session */
int netplayActive(void) __attribute__((weak));              /* system/netplay.c: online match in progress */
int slowdownLogVBlank(int64_t* vblank) __attribute__((weak)); /* system/slowdown.c: PS1 timing replay active */
void pcArenaPlayerReset(void) __attribute__((weak));       /* system/arena.c: in a match, the match starts again */

/* The kernel reads the mode both before and after portStartState. Keep it
 * stable for this boot, give just this invocation of kernelBootMenu a way
 * back, and remember that this run came from Extras > Debug menu until the
 * next reset or normal save-state load. */
static struct {
    int pending; /* asked for: the next portStartPrepare enters mode 0 */
    int boot;    /* this boot chose mode 0; cleared once kernelBootMenu takes it */
    int active;  /* this run came from Extras > Debug menu */
    int card;    /* pcCardSaveLoadOk passed a save; taken at the next mode entry */
} debugMenu;

int ps1StartPending(void) __attribute__((weak));
int loadSavePending(void) __attribute__((weak));

int portStartWaiting(void) {
    /* portStartPending masks a scene during a card write. It still owns the next start. */
    return start.pending || debugMenu.pending || debugMenu.boot ||
           (ps1StartPending && ps1StartPending()) || (loadSavePending && loadSavePending());
}

static int startFree(void) {
    if (!portStartWaiting()) return 1;
    fprintf(stderr, "options: %s\n", PORT_START_WAITING);
    return 0;
}

int portRequestDebugMenu(void) {
    if (netplayRefuses != NULL && netplayRefuses("the debug menu")) return 0;
    if (session.set || !startFree()) return 0;
    debugMenu.pending = 1;
    return 1;
}

int portDebugMenuPending(void) {
    return debugMenu.pending && !start.pending;
}

int portTakeDebugMenu(void) {
    if (!debugMenu.boot) return 0;
    debugMenu.boot = 0;
    return 1;
}

int portDebugMenuActive(void) {
    return debugMenu.active;
}

void portDebugMenuClear(void) {
    debugMenu.boot = 0;
    debugMenu.active = 0;
    debugMenu.card = 0;
}

void portDebugMenuCardLoaded(void) {
    debugMenu.card = 1;
}

int stateKept(void) __attribute__((weak)); /* system/savestate.c: suspended game kept in memory */

int pcArenaPractice(void) __attribute__((weak));

/* Asked before portDebugMenuOnMode clears the mark on the way back to the title. */
int portTitleWithoutMovie(int prevMode, int mode) {
    if (mode != PC_WIDE_FIELD || (gameState.m231A_fieldID & 0x3FFF) != 490) return 0;
    if (prevMode == PC_WIDE_MENU) return debugMenu.active && !debugMenu.card;
    /* A defeat can lead straight from a battle start to the first field too. */
    return prevMode == PC_WIDE_BATTLE && (debugMenu.active || portBootMode() == PC_WIDE_BATTLE ||
                                         (pcArenaPractice != NULL && pcArenaPractice()));
}

void portDebugMenuOnMode(int prevMode, int mode) {
    int card = debugMenu.card;
    debugMenu.card = 0;
    if (!debugMenu.active) return;
    if (stateKept != NULL && stateKept()) return;
    /* Entering the title screen (mode 1, field 490: Game Over, opening movie,
     * Debug menu > Field, or cancelling Load Game) or loading a card save from
     * Debug menu > Menu > Load Game starts a normal run. */
    int title = mode == 1 && (gameState.m231A_fieldID & 0x3FFF) == 490;
    int cardLoad = card && prevMode == 5 && (mode == 1 || mode == 3);
    if (title || cardLoad) {
        portDebugMenuClear();
    }
}

int portRequestStart(const PortStartRequest* request) {
    if (netplayRefuses != NULL && netplayRefuses("a start from the extras")) return 0; /* one side alone: apart */
    if (!startFree()) return 0;
    if (request == NULL || request->field < 0 || request->field > START_FIELD_MAX ||
        request->entry < 0 || request->entry > 255 || request->progress < 0 || request->progress > 0x7fff ||
        request->disc < 1 || request->disc > 2 || request->variableCount < 0 ||
        request->variableCount > PORT_START_VARIABLES || request->music < 0 || request->music > 0xFF) return 0;
    /* OP_INIT_ENTITY_PC assigns the player/camera actor only to party slot
     * zero. An empty leader leaves that setup missing, even with followers. */
    if (!partyValid(request->party)) return 0;
    for (int i = 0; i < request->variableCount; i++) {
        const PortStartVariable* v = &request->variables[i];
        if (v->index < 2 || v->index >= 512 || v->index == 82 || v->value < -32768 || v->value > 65535) return 0;
        for (int k = 0; k < i; k++) if (request->variables[k].index == v->index) return 0;
    }
    start.request = *request;
    start.pending = 1;
    fprintf(stderr, "options: start field %d, entrance %d, story %d, disc %d, party %d,%d,%d, %d variables, music %d requested\n",
            request->field, request->entry, request->progress, request->disc,
            request->party[0], request->party[1], request->party[2], request->variableCount, request->music - 1);
    return 1;
}

/* Only a start requested in setup crosses an engine change. Pass the values, never a
 * saved game or a structure's bytes. The receiving engine checks them as for Extras. */
const char* portStartHandoff(void) {
    if (portDebugMenuPending()) return "debug";
    if (!start.pending) return NULL;
    const PortStartRequest* r = &start.request;
    static char text[PORT_START_TEXT]; /* index up to 511, value -32768..65535 */
    int n = snprintf(text, sizeof text, "scene,%d,%d,%d,%d,%d,%d,%d,%d", r->field, r->entry, r->progress,
                     r->disc, r->party[0], r->party[1], r->party[2], r->music);
    for (int i = 0; i < r->variableCount; i++)
        n += snprintf(text + n, sizeof text - n, ",%d,%d", r->variables[i].index, r->variables[i].value);
    return text;
}

int portRestoreStart(const char* text) {
    if (!text || session.set) return 0;
    if (!strcmp(text, "debug")) return portRequestDebugMenu();
    if (strncmp(text, "scene,", 6)) return 0;
    text += 5;
    int fields[8 + 2 * PORT_START_VARIABLES], n = 0;
    while (*text) {
        if (*text++ != ',' || n >= 8 + 2 * PORT_START_VARIABLES) return 0;
        char* end;
        long v = strtol(text, &end, 10);
        if (end == text || v < -32768 || v > 65535) return 0;
        fields[n++] = (int)v;
        text = end;
    }
    if (n < 8 || n % 2) return 0;
    PortStartRequest r = {.field = fields[0], .entry = fields[1], .progress = fields[2], .disc = fields[3],
                          .party = {fields[4], fields[5], fields[6]}, .music = fields[7], .variableCount = (n - 8) / 2};
    for (int i = 0; i < r.variableCount; i++)
        r.variables[i] = (PortStartVariable){fields[8 + i * 2], fields[9 + i * 2]};
    return portRequestStart(&r);
}

int cardSaveActive(void) __attribute__((weak)); /* card/bu.c, absent from standalone tools */

int portStartPending(void) {
    return start.pending && !(cardSaveActive && cardSaveActive());
}

/* The F1 menu asked for the soft reset (Start+Select+L1+R1's, without the
 * chord): the game's next checkSoftReboot (kernel.c) does it at its own safe
 * point, never inside a callback, where a longjmp would strand the clock. */
static int softResetPending;

void portSetSessionStart(const PortSessionStart* match) {
    session.set = match != NULL;
    if (match != NULL) {
        session.s = *match;
        /* A local command confirmed just before the match must not
         * choose this side's boot or reset it after the first frame. */
        debugMenu.pending = 0;
        debugMenu.boot = 0;
        debugMenu.card = 0;
        softResetPending = 0;
        start.pending = 0;
    }
}

/* Process-lifetime flag (host only, never stored in save states): once the
 * player triggers an offline soft reset (Start+Select+L1+R1 or F1 > Reset),
 * subsequent boots in this process skip the boot logo and opening splash until
 * the game is quit and restarted. */
static int bootSplashBypassed;

static int keepOriginalBootSplash(void) {
    int64_t unused;
    return (netplayActive != NULL && netplayActive()) ||
           (slowdownLogVBlank != NULL && slowdownLogVBlank(&unused));
}

void portNotePlayerSoftReset(void) {
    if (!keepOriginalBootSplash()) {
        bootSplashBypassed = 1;
    }
    if (pcArenaPlayerReset != NULL) {
        pcArenaPlayerReset();
    }
}

int portBypassBootSplash(void) {
    return debugMenu.boot || (!keepOriginalBootSplash() && bootSplashBypassed);
}

void portRequestSoftReset(void) {
    if (netplayRefuses && netplayRefuses("a restart from the menu")) return;
    softResetPending = 1;
    fprintf(stderr, "options: soft reset requested from the menu\n");
}

int portSoftResetPending(void) {
    return softResetPending && !(cardSaveActive && cardSaveActive());
}

/* hw.c's vblank wait, for the loops that never call checkSoftReboot (the
 * title's New Game / Continue / Sound menu): the request, once. */
int portTakeSoftReset(void) {
    if (!portSoftResetPending()) return 0;
    softResetPending = 0;
    portNotePlayerSoftReset();
    return 1;
}

int portSceneReplayActive(void) {
    return start.active;
}

/* port/src/cd (cd.h): the disc the start wants, put in as before a reset. */
int cdBootDiscNumber(void);
int cdSwapForReset(void);
void cdBootTablesReload(void);

/* system/ps1start.c and loadsave.c, absent from tests of the other starts. */
void ps1StartPrepare(void) __attribute__((weak));
int ps1StartBootMode(void) __attribute__((weak));
int ps1StartState(void) __attribute__((weak));
void ps1StartCancel(void) __attribute__((weak));
void loadSavePrepare(void) __attribute__((weak));
int loadSaveBootMode(void) __attribute__((weak));
int loadSaveStartState(void) __attribute__((weak));
void loadSaveCancel(void) __attribute__((weak));

void portStartPrepare(void) {
    softResetPending = 0; /* a soft reset served by checkSoftReboot is now done */
    int debug = portDebugMenuPending();
    debugMenu.pending = 0;
    debugMenu.boot = debug;
    debugMenu.card = 0;
    /* Starting an extra mode over a suspended game (stateKept) must not clear
     * debugMenu.active, or returning to a kept Debug-menu run would re-enable
     * achievements, story completion and save states. */
    if (stateKept == NULL || !stateKept()) {
        debugMenu.active = debug;
    }
    start.active = 0;
    if (loadSavePrepare != NULL) loadSavePrepare();
    if (!start.pending) {
        if (ps1StartPrepare != NULL) ps1StartPrepare();
        return;
    }
    if (cdBootDiscNumber() != start.request.disc && !cdSwapForReset()) {
        fprintf(stderr, "options: disc %d is not at hand; the start uses the disc in the drive\n", start.request.disc);
        start.request.disc = cdBootDiscNumber();
    }
    cdBootTablesReload(); /* kernelMain takes the file tables of the disc in the drive */
}

/* system/arena.c (weak: tests link this file without it): a Battle arena
 * match's start, armed for this boot (its mode; then its game state). */
int pcArenaBootMode(void) __attribute__((weak));
int pcArenaStartState(void) __attribute__((weak));
int pcGauntletBootMode(void) __attribute__((weak));
int pcGauntletStartState(void) __attribute__((weak));
/* system/heromenu.c: ready-made heroes in the game's own menu */
int pcHeroMenuBootMode(void) __attribute__((weak));
int pcHeroMenuStartState(void) __attribute__((weak));

int portBootMode(void) {
    if (debugMenu.boot) return 0;
    if (start.pending || start.active) {
        return 1;
    }
    if (ps1StartBootMode != NULL) {
        int mode = ps1StartBootMode();
        if (mode >= 0) return mode;
    }
    if (loadSaveBootMode != NULL) {
        int mode = loadSaveBootMode();
        if (mode >= 0) return mode;
    }
    if (pcGauntletBootMode != NULL && pcGauntletBootMode() >= 0) {
        return pcGauntletBootMode();
    }
    if (pcHeroMenuBootMode != NULL && pcHeroMenuBootMode() >= 0) {
        return pcHeroMenuBootMode();
    }
    if (pcArenaBootMode != NULL && pcArenaBootMode() >= 0) {
        return pcArenaBootMode();
    }
    int mode = sessionOr(&session.s.mode);
    if (mode == PORT_START_ENVIRONMENT) {
        const char* s = envText("XG_BOOT_MODE");
        if (s != NULL) {
            char* end;
            long n = strtol(s, &end, 0);
            return end != s && *end == '\0' && n >= 0 && n <= 6 ? (int)n : -1;
        }
        mode = -1;
    }
    if (mode < 0) { /* none: a field asked for implies the field mode */
        int field = sessionOr(&session.s.field);
        return (field == PORT_START_ENVIRONMENT ? envText("XG_FIELD") != NULL : field >= 0) ? 1 : -1;
    }
    return mode <= 6 ? mode : -1;
}

static void poke(unsigned long off, int size, unsigned long value) {
    /* off is the user's number: compared with what is left after `size` bytes,
     * since off + size wraps for an offset near ULONG_MAX (e.g. "-2"). */
    if (size < 1 || (size_t)size > sizeof(GameState) || off > sizeof(GameState) - (size_t)size) {
        fprintf(stderr, "options: gameState offset 0x%lX (%d bytes) is past its end\n", off, size);
        return;
    }
    u8* p = (u8*)&gameState + off;
    for (int i = 0; i < size; i++) {
        p[i] = (u8)(value >> (8 * i)); /* little-endian, as on the PS1 */
    }
}

/* "OFF[:SIZE]=VALUE,..." */
static void pokeList(const char* s) {
    while (s != NULL && *s != '\0') {
        char* end;
        unsigned long off = strtoul(s, &end, 0);
        long size = 2;
        if (end != s && *end == ':') {
            size = strtol(end + 1, &end, 0);
        }
        if (end == s || *end != '=' || (size != 1 && size != 2 && size != 4)) {
            fprintf(stderr, "options: XG_GAMESTATE: expected OFF[:SIZE]=VALUE at '%s'\n", s);
            return;
        }
        const char* text = end + 1;
        unsigned long value = strtoul(text, &end, 0);
        if (end == text || (*end != ',' && *end != '\0')) { /* no digits, or junk after them */
            fprintf(stderr, "options: XG_GAMESTATE: expected OFF[:SIZE]=VALUE at '%s'\n", s);
            return;
        }
        poke(off, (int)size, value);
        s = *end == ',' ? end + 1 : NULL;
    }
}

static void preset(const char* name, size_t len) {
    if (len == 5 && strncmp(name, "disc2", 5) == 0) {
        gameState.m1930_fieldVarsBackup[82] = 1;
    } else {
        fprintf(stderr, "options: unknown XG_PRESET '%.*s'\n", (int)len, name);
    }
}

void portStartState(void) {
    if (start.pending) {
        /* A fresh initial state plus this request only. Development env
         * overrides are deliberately excluded from gallery starts. */
        start.pending = 0;
        start.active = 1;
        const PortStartRequest* r = &start.request;
        gameState.m1930_fieldVarsBackup[0] = (u16)r->progress;
        gameState.m1930_fieldVarsBackup[82] = r->disc == 2;
        gameState.m2320_worldmapMode = (u16)r->entry;
        gameState.m231A_fieldID = (u16)r->field;
        gameState.m1D30_partyMemberBitField = 0;
        for (int i = 0; i < 3; i++) {
            gameState.m1D34_currentParty[i] = (u8)r->party[i];
            gameState.m22B1_isOnGear[i] = 0;
            if (r->party[i] != 255) gameState.m1D30_partyMemberBitField |= 1 << r->party[i];
        }
        for (int i = 0; i < r->variableCount; i++) {
            gameState.m1930_fieldVarsBackup[r->variables[i].index] = (u16)r->variables[i].value;
        }
        start.music = r->music;
        return;
    }
    start.music = 0;
    if ((ps1StartState != NULL && ps1StartState()) ||
        (loadSaveStartState != NULL && loadSaveStartState()) ||
        (pcGauntletStartState != NULL && pcGauntletStartState()) ||
        (pcHeroMenuStartState != NULL && pcHeroMenuStartState()) ||
        (pcArenaStartState != NULL && pcArenaStartState())) {
        return; /* the extra mode has its own start */
    }
    const char* s = session.set ? NULL : envText("XG_MUSIC"); /* a session's start plays none */
    if (s != NULL) {
        char* end;
        long id = strtol(s, &end, 0);
        if (end != s && *end == '\0' && id >= 0 && id < 0xFF) {
            start.music = (int)id + 1;
        } else {
            fprintf(stderr, "options: XG_MUSIC: expected a music id 0-254, not '%s'\n", s);
        }
    }
    s = envText("XG_PRESET");
    while (s != NULL && *s != '\0') {
        const char* end = strchr(s, ',');
        size_t len = end != NULL ? (size_t)(end - s) : strlen(s);
        preset(s, len);
        s = end != NULL ? end + 1 : NULL;
    }
    int party[3] = {session.s.party[0], session.s.party[1], session.s.party[2]};
    int partyAsked = sessionOr(&session.s.party[0]) >= 0;
    s = sessionOr(&session.s.party[0]) == PORT_START_ENVIRONMENT ? envText("XG_PARTY") : NULL;
    if (s != NULL || partyAsked) {
        if (s != NULL ? parseParty(s, party) : partyValid(party)) {
            for (int i = 0; i < 3; i++) {
                gameState.m1D34_currentParty[i] = (u8)party[i];
                if (party[i] != 255) {
                    gameState.m1D30_partyMemberBitField |= 1 << party[i];
                }
            }
        } else if (s != NULL) {
            fprintf(stderr, "options: XG_PARTY: expected one to three character ids 0-%d, each once, 255 for an "
                    "empty slot after the first, not '%s'\n", START_PARTY_MAX, s);
        } else {
            fprintf(stderr, "options: the session's party %d,%d,%d is no party\n", party[0], party[1], party[2]);
        }
    }
    int progress = sessionOr(&session.s.progress);
    if (progress == PORT_START_ENVIRONMENT) {
        pokeList(envText("XG_GAMESTATE"));
    } else if (progress >= 0) {
        poke(0x1930, 2, (unsigned long)progress); /* field variable 0, as XG_GAMESTATE=0x1930=<progress> */
    }
    int field = sessionOr(&session.s.field);
    s = field == PORT_START_ENVIRONMENT ? envText("XG_FIELD") : NULL;
    if (s != NULL || field >= 0) {
        long id = field;
        if (s != NULL) {
            char* end;
            id = strtol(s, &end, 0);
            if (end == s || *end != '\0') id = -1;
        }
        if (id >= 0 && id <= START_FIELD_MAX) {
            gameState.m231A_fieldID = (u16)id;
        } else if (s != NULL) {
            fprintf(stderr, "options: XG_FIELD: expected a field id 0-%d, not '%s'\n", START_FIELD_MAX, s);
        } else {
            fprintf(stderr, "options: the session's field %d is no field\n", field);
        }
    }
}

/* The field's first boot after a start (src/field/f_800775C0.c, as it sets the
 * music the field keeps): the start's music in place of `music`, once. The
 * field's bootField then plays it as one carried over from the field before;
 * a field whose script plays its own music replaces it as usual. */
int portStartMusic(int music) {
    if (start.music <= 0) {
        return music;
    }
    int id = start.music - 1;
    start.music = 0;
    fprintf(stderr, "options: the start keeps music %d playing\n", id);
    return id;
}

void portStartKeepMusic(int music) {
    start.music = music + 1;
}

/* Save states (savestate.h): a start asked for or applied by this boot. */
void optionsStateIo(XgState* s) {
    XG_STATE_VAR(s, start);
    if (!XG_STATE_LEFT(s)) {
        if (ps1StartCancel != NULL) ps1StartCancel();
        if (loadSaveCancel != NULL) loadSaveCancel();
        XG_STATE_RANGE(s, start.request.variableCount, 0, PORT_START_VARIABLES);
        for (int i = 0; i < start.request.variableCount; i++) {
            XG_STATE_RANGE(s, start.request.variables[i].index, 0,
                           (int)(sizeof gameState.m1930_fieldVarsBackup / sizeof gameState.m1930_fieldVarsBackup[0]) - 1);
        }
        for (int i = 0; i < 3; i++) {
            int id = start.request.party[i];
            if (id != 255 && (id < 0 || id > START_PARTY_MAX)) {
                xgStateStrange("start.request.party");
                start.request.party[i] = i == 0 ? 0 : 255;
            }
        }
    }
}
