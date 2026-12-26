/* Boot start options (system/options.c, included whole) from a hostile state (system/test/statehostile.h): the
 * requested field variable count, variable indices, and party member ids applied by portStartState. */
#include <stdio.h>
#include <string.h>

#include "../options.c"
#include "statehostile.h"
#include "cd/test/statesame.h"

static int checks, failures;
static uint64_t seed;
static const char* caseName = "fuzz";
#define CHECK_CONTEXT fprintf(stderr, "%s seed %llu, %s changed: ", caseName, (unsigned long long)seed, hostileChanged)
#include "test/check.h"

GameState gameState;
int cdBootDiscNumber(void) { return 1; }
int cdSwapForReset(void) { return 0; }
void cdBootTablesReload(void) {}

static void exercise(void) {
    int varMax = (int)(sizeof gameState.m1930_fieldVarsBackup / sizeof gameState.m1930_fieldVarsBackup[0]) - 1;

    EXPECT(start.request.variableCount >= 0 && start.request.variableCount <= PORT_START_VARIABLES);
    for (int i = 0; i < start.request.variableCount; i++) {
        EXPECT(start.request.variables[i].index >= 0 && start.request.variables[i].index <= varMax);
    }
    for (int i = 0; i < 3; i++) {
        int id = start.request.party[i];
        EXPECT(id == 255 || (id >= 0 && id <= START_PARTY_MAX));
    }

    (void)portBootMode();
    portStartPrepare();
    memset(&gameState, 0, sizeof gameState);
    portStartState();
    (void)portStartMusic(3);
}

static void loadForged(const char* name, const void* forged) {
    uint8_t saved[sizeof start];
    caseName = name;
    seed = 0;
    memcpy(saved, hostileSaved[0].data, sizeof start);
    memcpy(hostileSaved[0].data, forged, sizeof start);
    EXPECT(hostileLoad(optionsStateIo, 0));
    memcpy(hostileSaved[0].data, saved, sizeof start);
    exercise();
}

int main(void) {
    PortStartRequest req;

    memset(&req, 0, sizeof req);
    req.field = 13;
    req.entry = 1;
    req.progress = 5;
    req.disc = 1;
    req.party[0] = 0;
    req.party[1] = 2;
    req.party[2] = 255;
    req.variableCount = 2;
    req.variables[0].index = 10;
    req.variables[0].value = 123;
    req.variables[1].index = 20;
    req.variables[1].value = 456;
    req.music = 5;
    EXPECT(portRequestStart(&req) == 1);
    EXPECT(stateSame(optionsStateIo) && start.pending == 1 && start.request.variableCount == 2);
    hostileTake(optionsStateIo);

    /* Targeted corruptions of every held field. */
    {
        typeof(start) base, forged;
        memcpy(&base, hostileSaved[0].data, sizeof base);

        forged = base;
        forged.request.variableCount = -1;
        loadForged("varcount-neg", &forged);

        forged = base;
        forged.request.variableCount = 100;
        loadForged("varcount-high", &forged);

        forged = base;
        forged.request.variables[0].index = -1;
        loadForged("varindex-neg", &forged);

        forged = base;
        forged.request.variables[0].index = 1000;
        loadForged("varindex-high", &forged);

        forged = base;
        forged.request.party[0] = 40;
        loadForged("party-shift-high", &forged);

        forged = base;
        forged.request.party[1] = -5;
        loadForged("party-neg", &forged);

        forged = base;
        forged.request.party[2] = 200;
        loadForged("party-oob", &forged);
    }

    caseName = "fuzz";
    for (int i = 1; i <= 20000; i++) {
        seed = (uint64_t)i;
        EXPECT(hostileLoad(optionsStateIo, seed));
        exercise();
    }

    /* A fresh start request applies cleanly afterwards. */
    caseName = "recovery";
    seed = 0;
    memset(&start, 0, sizeof start);
    EXPECT(portRequestStart(&req) == 1);
    memset(&gameState, 0, sizeof gameState);
    portStartPrepare();
    portStartState();
    EXPECT(gameState.m231A_fieldID == 13);
    EXPECT(gameState.m1930_fieldVarsBackup[10] == 123 && gameState.m1930_fieldVarsBackup[20] == 456);
    EXPECT(gameState.m1D30_partyMemberBitField == ((1 << 0) | (1 << 2)));

    printf("optionshostiletest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
