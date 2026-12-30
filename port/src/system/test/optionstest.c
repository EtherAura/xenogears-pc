/* XG_PARTY, XG_FIELD and XG_PRESET (system/options.c portStartState): what
 * each writes into a zeroed gameState, and that a value out of its range or
 * with junk in it writes nothing. A refused value also gets options.c's own
 * line on stderr, which this test does not read.
 *
 * And the F1 menu's soft reset request (portRequestSoftReset): pending until
 * portTakeSoftReset takes it, once, or portStartPrepare clears it after the
 * reset it caused. */
#include <stdio.h>
#include <string.h>

#include "common.h"
#include "main/game_state.h"
#include "pc_host.h"
#include "system/start.h"
#include "test/env.h"

GameState gameState;
int cdBootDiscNumber(void) { return 1; }
int cdSwapForReset(void) { return 0; }
void cdBootTablesReload(void) {}
static int online, waiting, replaying, writing, keptGame;
int cardSaveActive(void) { return writing; }
int netplayActive(void) { return online; }
int netplayRefuses(const char* what) { return online || waiting; }
int stateKept(void) { return keptGame; }
static int practice;
int pcArenaPractice(void) { return practice; }
int slowdownLogVBlank(int64_t* vblank) {
    if (vblank) *vblank = 0;
    return replaying;
}
void portStartPrepare(void);
void portRequestSoftReset(void);
int portTakeSoftReset(void);

static int checks, failures;
#include "test/check.h"

static int ps1, card, gauntlet, heroes, arena, prepared, cardPrepared, taken;
int ps1StartPending(void) { return ps1; }
int loadSavePending(void) { return card; }
void ps1StartPrepare(void) { if (ps1) prepared++; }
void loadSavePrepare(void) { taken = 0; if (card) cardPrepared++; }
int ps1StartBootMode(void) { return ps1 || taken == 42 ? 1 : -1; }
int loadSaveBootMode(void) { return card || taken == 43 ? 3 : -1; }
int pcGauntletBootMode(void) { return gauntlet || taken == 44 ? 2 : -1; }
int pcHeroMenuBootMode(void) { return heroes || taken == 45 ? 5 : -1; }
int pcArenaBootMode(void) { return arena || taken == 46 ? 4 : -1; }

static int take(int* pending, int field) {
    if (!*pending) return 0;
    *pending = 0;
    taken = field;
    gameState.m231A_fieldID = field;
    return 1;
}

int ps1StartState(void) { return take(&ps1, 42); }
int loadSaveStartState(void) { return take(&card, 43); }
int pcGauntletStartState(void) { return take(&gauntlet, 44); }
int pcHeroMenuStartState(void) { return take(&heroes, 45); }
int pcArenaStartState(void) { return take(&arena, 46); }

static void startOrder(void) {
    PortStartRequest scene = {.field = 41, .disc = 1, .party = {0, 255, 255}};
    EXPECT(portRequestStart(&scene));
    writing = 1;
    EXPECT(!portStartPending() && portStartWaiting());
    EXPECT(!portRequestStart(&scene) && !portRequestDebugMenu());
    writing = 0;
    /* Force all hooks on to check priority independently of the request guard. */
    ps1 = card = gauntlet = heroes = arena = 1;
    const int modes[] = {1, 1, 3, 2, 5, 4};
    for (int i = 0; i < 6; i++) {
        portStartPrepare();
        EXPECT(portBootMode() == modes[i]);
        portStartState();
        EXPECT(portBootMode() == modes[i]);
        EXPECT(gameState.m231A_fieldID == 41 + i);
        EXPECT(prepared == (i != 0));
        EXPECT(cardPrepared == (i < 3 ? i + 1 : 3));
        EXPECT(portSceneReplayActive() == (i == 0));
    }
    portStartPrepare();
    EXPECT(portBootMode() == -1);
}

#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

/* A development start from a zeroed gameState with this one option set. */
static void startWith(const char* name, const char* value) {
    memset(&gameState, 0, sizeof gameState);
    testSetEnv(name, value);
    portStartPrepare();
    portStartState();
    testSetEnv(name, ""); /* empty reads as unset */
}

static const struct {
    const char* value;
    u8 party[3]; /* m1D34_currentParty afterwards, 255 an empty slot */
    u16 members; /* m1D30_partyMemberBitField afterwards, bit n for character n */
} parties[] = {
    {"0,,2", {0, 255, 2}, 0x5},  /* an empty item is an empty slot */
    {"0x3", {3, 255, 255}, 0x8}, /* the missing slots are empty */
    {"1,1", {0, 0, 0}, 0},       /* refused from here on: one id twice */
    {"255,1", {0, 0, 0}, 0},     /* no leader */
    {"11", {0, 0, 0}, 0},        /* past the last character */
    {"0,1,2,3", {0, 0, 0}, 0},   /* a fourth id */
    {"1x", {0, 0, 0}, 0},        /* junk after the id */
};

static const struct {
    const char* value;
    u16 field; /* m231A_fieldID afterwards */
} fields[] = {
    {"729", 729},   /* the last field */
    {"0x2D9", 729}, /* the same in hex */
    {"730", 0},     /* refused from here on */
    {"-1", 0},
    {"13x", 0},
};

static const struct {
    const char* value;
    u16 disc; /* field variable 82 afterwards */
} presets[] = {
    {"disc2", 1},
    {"bogus,disc2", 1}, /* an unknown name does not stop the list */
    {"bogus", 0},
};

static void debugMenuBoot(void) {
    online = 1;
    EXPECT(!portRequestDebugMenu());
    online = 0;
    portStartPrepare();
    EXPECT(portBootMode() == -1 && !portTakeDebugMenu());

    /* A launch before play: the kernel asks twice, then enters the menu. */
    EXPECT(portRequestDebugMenu() && !portStartPending() && !portDebugMenuActive());
    EXPECT(portStartWaiting() && !portRequestDebugMenu());
    portStartPrepare();
    EXPECT(portBypassBootSplash() && portBootMode() == 0 && portDebugMenuActive());
    portStartState();
    EXPECT(portBootMode() == 0 && !portSceneReplayActive() && portDebugMenuActive());
    EXPECT(portTakeDebugMenu()); /* Cancel is available to that invocation only. */
    EXPECT(!portStartWaiting());
    EXPECT(!portTakeDebugMenu() && portDebugMenuActive());
    /* Re-requesting while already active keeps the session marked until reset. */
    EXPECT(portRequestDebugMenu() && portDebugMenuPending() && portDebugMenuActive());
    /* Loading a normal save state clears it via portDebugMenuClear. */
    portDebugMenuClear();
    EXPECT(!portDebugMenuActive());
    portStartPrepare();
    EXPECT(portDebugMenuActive());
    /* Starting an extra mode over a kept Debug-menu run must keep it marked so
     * returning to the kept game does not re-enable achievements or save states,
     * and any card-load flag raised during that kept mode is dropped on entry. */
    keptGame = 1;
    portStartPrepare();
    gameState.m231A_fieldID = 490;
    portDebugMenuCardLoaded();
    portDebugMenuOnMode(5, 1); /* kept game: neither title nor card load clears the mark */
    EXPECT(portDebugMenuActive() && !portTakeDebugMenu());
    keptGame = 0;
    gameState.m231A_fieldID = 2;
    portDebugMenuOnMode(5, 1); /* the flag was dropped above: no stale card load */
    EXPECT(portDebugMenuActive());

    /* Staying inside Debug-menu modes keeps the mark active, and a stray card
     * flag is consumed at the very next mode entry rather than lingering. */
    gameState.m231A_fieldID = 2;
    portDebugMenuCardLoaded();
    portDebugMenuOnMode(0, 5); /* consumed here, not a card load exit */
    portDebugMenuOnMode(5, 1); /* non-title field without a fresh card load */
    portDebugMenuOnMode(0, 1); /* non-title field */
    portDebugMenuOnMode(0, 2); /* Battle */
    portDebugMenuOnMode(0, 3); /* Worldmap */
    portDebugMenuOnMode(0, 4); /* Battling */
    portDebugMenuOnMode(0, 5); /* Menu */
    portDebugMenuOnMode(5, 0); /* Shop/etc. back to kernel menu */
    portDebugMenuOnMode(0, 6); /* Movie */
    EXPECT(portDebugMenuActive());

    /* Entering the title screen (mode 1, field 490: Game Over, Movie, Field, or
     * cancelled Load Game) clears the mark for normal play. */
    gameState.m231A_fieldID = 490 | 0x4000;
    EXPECT(portTitleWithoutMovie(5, 1) && !portTitleWithoutMovie(5, 3));
    EXPECT(!portTitleWithoutMovie(6, 1) && portTitleWithoutMovie(2, 1));
    portDebugMenuOnMode(6, 1);
    EXPECT(!portTitleWithoutMovie(5, 1) && !portTitleWithoutMovie(2, 1));
    practice = 1;
    EXPECT(portTitleWithoutMovie(2, 1) && !portTitleWithoutMovie(6, 1));
    practice = 0;
    EXPECT(!portDebugMenuActive());

    /* A card load outside the Debug menu (e.g. Gauntlet) does not survive into
     * a later Debug menu boot or mode entry. */
    portDebugMenuCardLoaded();
    portDebugMenuOnMode(0, 2); /* cleared even with !active */
    EXPECT(portRequestDebugMenu());
    portDebugMenuCardLoaded();
    portStartPrepare(); /* cleared at boot too */
    EXPECT(portDebugMenuActive());
    gameState.m231A_fieldID = 2;
    EXPECT(!portTitleWithoutMovie(5, 1));
    portDebugMenuOnMode(5, 1);
    EXPECT(portDebugMenuActive());

    /* Loading a memory card save from Menu > Load Game clears it for both field
     * (mode 1) and world map (mode 3) saves, only when the mode actually starts. */
    portDebugMenuCardLoaded();
    EXPECT(portDebugMenuActive()); /* still active until mode transition */
    gameState.m231A_fieldID = 490;
    EXPECT(!portTitleWithoutMovie(5, 1)); /* a card load, not Cancel */
    gameState.m231A_fieldID = 2;
    portDebugMenuOnMode(5, 1);
    EXPECT(!portDebugMenuActive());

    EXPECT(portRequestDebugMenu());
    portStartPrepare();
    EXPECT(portDebugMenuActive());
    gameState.m231A_fieldID = 0x400;
    portDebugMenuCardLoaded();
    EXPECT(portDebugMenuActive());
    portDebugMenuOnMode(5, 3);
    EXPECT(!portDebugMenuActive());
    gameState.m231A_fieldID = 0;

    portStartPrepare();
    EXPECT(portBootMode() == -1 && !portBypassBootSplash() && !portDebugMenuActive());

    /* An F1 launch over a running game, reset again even before menu entry. */
    testSetEnv("XG_BOOT_MODE", "2");
    writing = 1; /* between erasing the old slot and renaming the new one */
    EXPECT(portRequestDebugMenu());
    portRequestSoftReset();
    EXPECT(portDebugMenuPending() && !portDebugMenuActive());
    EXPECT(!portSoftResetPending() && !portTakeSoftReset());
    writing = 0;
    EXPECT(portSoftResetPending());
    portStartPrepare();
    EXPECT(!portDebugMenuPending() && portDebugMenuActive());
    EXPECT(!portSoftResetPending() && portBootMode() == 0);
    portStartPrepare();
    EXPECT(portBootMode() == 2 && !portTakeDebugMenu() && !portDebugMenuActive());
    gameState.m231A_fieldID = 490;
    EXPECT(portTitleWithoutMovie(2, 1) && !portTitleWithoutMovie(5, 1));

    testSetEnv("XG_BOOT_MODE", "0");
    portStartPrepare();
    EXPECT(portBootMode() == 0 && !portBypassBootSplash() && !portTakeDebugMenu() && !portDebugMenuActive());
    portStartPrepare();
    EXPECT(portBootMode() == 0 && !portTakeDebugMenu() && !portDebugMenuActive());
    testSetEnv("XG_BOOT_MODE", "");
}

static void softResetRequest(void) {
    EXPECT(portSoftResetPending() == 0);
    EXPECT(portBypassBootSplash() == 0); /* fresh process shows the boot splash */
    portStartPrepare();                  /* a start with no request makes none */
    EXPECT(portSoftResetPending() == 0);
    EXPECT(portBypassBootSplash() == 0);

    /* Online matches and PS1 slowdown replays keep the original boot path. */
    online = 1;
    portNotePlayerSoftReset();
    EXPECT(portBypassBootSplash() == 0);
    portRequestSoftReset();
    EXPECT(portTakeSoftReset() == 0);
    EXPECT(portBypassBootSplash() == 0);
    online = 0;
    EXPECT(portBypassBootSplash() == 0);

    replaying = 1;
    portNotePlayerSoftReset();
    EXPECT(portBypassBootSplash() == 0);
    replaying = 0;
    EXPECT(portBypassBootSplash() == 0);

    /* An offline F1 > Reset marks the process so the splash is skipped. */
    portRequestSoftReset();
    EXPECT(portSoftResetPending() == 1);
    EXPECT(portSoftResetPending() == 1); /* asking does not take it */
    EXPECT(portTakeSoftReset() == 1);
    EXPECT(portTakeSoftReset() == 0); /* once */
    EXPECT(portSoftResetPending() == 0);
    EXPECT(portBypassBootSplash() == 1);

    /* A second reset keeps it bypassed for this process, while online and
     * slowdown replays still keep the original boot path. */
    portRequestSoftReset();
    EXPECT(portSoftResetPending() == 1); /* a second request counts again */
    portStartPrepare();                  /* the reset it caused */
    EXPECT(portSoftResetPending() == 0);
    EXPECT(portTakeSoftReset() == 0);
    EXPECT(portBypassBootSplash() == 1);
    online = 1;
    EXPECT(portBypassBootSplash() == 0);
    online = 0;
    replaying = 1;
    EXPECT(portBypassBootSplash() == 0);
    replaying = 0;
    EXPECT(portBypassBootSplash() == 1);
}

static void sessionBoot(void) {
    PortSessionStart match = {.mode = 4};
    waiting = 1;
    EXPECT(!portRequestDebugMenu());
    portRequestSoftReset();
    EXPECT(!portSoftResetPending());
    waiting = 0;

    /* The session wins even if a local command was already queued. */
    EXPECT(portRequestDebugMenu());
    portRequestSoftReset();
    portSetSessionStart(&match);
    EXPECT(!portTakeSoftReset());
    portStartPrepare();
    EXPECT(portBootMode() == 4 && !portTakeDebugMenu());
    portSetSessionStart(NULL);
    portStartPrepare();
}

static void extraHandoff(void) {
    EXPECT(!portStartHandoff() && !portRestoreStart(NULL));
    EXPECT(!portRestoreStart("scene,1,2") && !portRestoreStart("scene,13,2,55,1,0,0,255,1"));
    EXPECT(!portRestoreStart("scene,13,2,55,1,0,1,255,1,5") && !portRestoreStart("debug!"));
    online = 1;
    EXPECT(!portRestoreStart("debug"));
    online = 0;
    EXPECT(portRestoreStart("debug") && !strcmp(portStartHandoff(), "debug"));
    portStartPrepare();
    EXPECT(!portStartHandoff() && portTakeDebugMenu());
    portStartPrepare();

    PortStartRequest scene = {.field = 13, .entry = 2, .progress = 55, .disc = 1, .party = {0, 1, 255},
                              .variableCount = 2, .variables = {{5, -2}, {511, 65535}}, .music = 1};
    EXPECT(portRequestStart(&scene));
    const char* handoff = portStartHandoff();
    EXPECT(handoff && !strcmp(handoff, "scene,13,2,55,1,0,1,255,1,5,-2,511,65535"));
    PortSessionStart match = {.mode = 4};
    portSetSessionStart(&match); // clear the outgoing start
    EXPECT(!portStartHandoff() && !portRestoreStart(handoff));
    portSetSessionStart(NULL);
    EXPECT(portRestoreStart(handoff) && !portRestoreStart("debug"));
    portStartPrepare();
    portStartState();
    EXPECT(!portStartHandoff() && portSceneReplayActive() && gameState.m231A_fieldID == 13);
    EXPECT(gameState.m1930_fieldVarsBackup[5] == 65534 && gameState.m1930_fieldVarsBackup[511] == 65535);
    portStartPrepare();
}

int main(void) {
    testSetEnv("XG_BOOT_MODE", "1");
    for (int i = 0; i < COUNT(parties); i++) {
        startWith("XG_PARTY", parties[i].value);
        const u8* party = gameState.m1D34_currentParty;
        EXPECTF(memcmp(party, parties[i].party, sizeof parties[i].party) == 0 &&
                    gameState.m1D30_partyMemberBitField == parties[i].members,
                "XG_PARTY=%s: party %d,%d,%d, members 0x%X", parties[i].value, party[0], party[1], party[2],
                gameState.m1D30_partyMemberBitField);
    }
    for (int i = 0; i < COUNT(fields); i++) {
        startWith("XG_FIELD", fields[i].value);
        EXPECTF(gameState.m231A_fieldID == fields[i].field, "XG_FIELD=%s: field %d", fields[i].value,
                gameState.m231A_fieldID);
    }
    for (int i = 0; i < COUNT(presets); i++) {
        startWith("XG_PRESET", presets[i].value);
        EXPECTF(gameState.m1930_fieldVarsBackup[82] == presets[i].disc, "XG_PRESET=%s: variable 82 is %d",
                presets[i].value, gameState.m1930_fieldVarsBackup[82]);
    }
    testSetEnv("XG_BOOT_MODE", "");
    extraHandoff();
    debugMenuBoot();
    softResetRequest();
    startOrder();
    sessionBoot();
    printf("XG_PARTY, XG_FIELD, XG_PRESET, soft reset request: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
