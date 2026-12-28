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
static int online, replaying;
int netplayActive(void) { return online; }
int slowdownLogVBlank(int64_t* vblank) {
    if (vblank) *vblank = 0;
    return replaying;
}
void portStartPrepare(void);
void portRequestSoftReset(void);
int portTakeSoftReset(void);

static int checks, failures;
#include "test/check.h"

static int ps1, gauntlet, arena, prepared;
void ps1StartPrepare(void) { if (ps1) prepared++; }
int ps1StartBootMode(void) { return ps1 ? 1 : -1; }
int pcGauntletBootMode(void) { return gauntlet ? 2 : -1; }
int pcArenaBootMode(void) { return arena ? 4 : -1; }

static int take(int* pending, int field) {
    if (!*pending) return 0;
    *pending = 0;
    gameState.m231A_fieldID = field;
    return 1;
}

int ps1StartState(void) { return take(&ps1, 42); }
int pcGauntletStartState(void) { return take(&gauntlet, 43); }
int pcArenaStartState(void) { return take(&arena, 44); }

static void startOrder(void) {
    PortStartRequest scene = {.field = 41, .disc = 1, .party = {0, 255, 255}};
    ps1 = gauntlet = arena = 1;
    EXPECT(portRequestStart(&scene));
    const int modes[] = {1, 1, 2, 4};
    for (int i = 0; i < 4; i++) {
        portStartPrepare();
        EXPECT(portBootMode() == modes[i]);
        portStartState();
        EXPECT(gameState.m231A_fieldID == 41 + i);
        EXPECT(prepared == (i != 0));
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
    EXPECT(portTakeSoftReset() == 1);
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
    softResetRequest();
    startOrder();
    printf("XG_PARTY, XG_FIELD, XG_PRESET, soft reset request: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
