/* Auto-run (xg-hdtr): port/src/game/field/autorun.c's reading of the run
 * button under the setting, the game's own masks and a blanked pad, the
 * setting off in an online session, and the setting across processes. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "field/field.h"
#include "pc_gameplay.h"
#include "system/gameplay.h"
#include "test/env.h"

static int checks;
#include "test/check.h"

/* gameplay.c asks (weak there): an online session holds the setting off. */
static int online;
int netplayActive(void) {
    return online;
}

#ifndef _WIN32
u16 padButtonForScripts;
u16 inputAllowedMask;
u16 inputAllowedMask2;
s32 g_updateAllEntitiesSub2Var0;

/* The field's pad word as updateFieldInputs leaves it: what is held, through
 * the room script's mask and the field's own, or nothing in a field's first
 * frames. */
static int runs(int held, int scriptMask, int fieldMask, int blank) {
    inputAllowedMask2 = (u16)scriptMask;
    inputAllowedMask = (u16)fieldMask;
    g_updateAllEntitiesSub2Var0 = blank;
    padButtonForScripts = blank ? 0 : (u16)(held & scriptMask & fieldMask);
    return pcFieldRunHeld();
}

static int decisions(void) {
    /* Off: the original, the button as the pad word has it. */
    testSetEnv("XG_AUTO_RUN", "0");
    CHECK(!runs(0, 0xFFFF, 0xFFFF, 0));
    CHECK(runs(0x40, 0xFFFF, 0xFFFF, 0));
    CHECK(runs(0x1040, 0xFFFF, 0xFFFF, 0));  /* with a direction */
    CHECK(!runs(0xFFBF, 0xFFFF, 0xFFFF, 0)); /* every other button is not it */
    CHECK(!runs(0x40, 0xFFBF, 0xFFFF, 0));   /* the room's script took it out */
    CHECK(!runs(0x40, 0xFFFF, 0xFFFF, 4));   /* a field's first frames */

    /* On: the other way round. */
    testSetEnv("XG_AUTO_RUN", "1");
    CHECK(runs(0, 0xFFFF, 0xFFFF, 0));
    CHECK(runs(0x1000, 0xFFFF, 0xFFFF, 0));
    CHECK(!runs(0x40, 0xFFFF, 0xFFFF, 0));
    CHECK(!runs(0x1040, 0xFFFF, 0xFFFF, 0));
    CHECK(runs(0xFFBF, 0xFFFF, 0xFFFF, 0));
    /* The field's own mask without the directions (0xFFF) still has the button. */
    CHECK(runs(0, 0xFFFF, 0x0FFF, 0));
    CHECK(!runs(0x40, 0xFFFF, 0x0FFF, 0));
    /* Where the game does not listen to the button, the character walks, as
     * it does there on the PS1: the room's script took the button out (the
     * Goliath Factory's FFBF), either mask did, or the pad is blank. */
    CHECK(!runs(0, 0xFFBF, 0xFFFF, 0));
    CHECK(!runs(0x40, 0xFFBF, 0xFFFF, 0));
    CHECK(!runs(0, 0xFFFF, 0xFFBF, 0));
    CHECK(!runs(0, 0x0000, 0xFFFF, 0));
    CHECK(!runs(0, 0xFFFF, 0xFFFF, 4));
    CHECK(!runs(0, 0xFFFF, 0xFFFF, 1));
    /* ... and runs again once the script gives the button back. */
    CHECK(runs(0, 0xFFFF, 0xFFFF, 0));

    /* Online: the original on both sides, whatever each has set. */
    online = 1;
    CHECK(!runs(0, 0xFFFF, 0xFFFF, 0));
    CHECK(runs(0x40, 0xFFFF, 0xFFFF, 0));
    online = 0;
    CHECK(runs(0, 0xFFFF, 0xFFFF, 0));
    return 0;
}
#endif

int main(int argc, char** argv) {
    if (argc != 3) return 2;
    char path[1200];
    snprintf(path, sizeof(path), "%s/autorun.ini", argv[1]);
    testSetEnv("XG_SETTINGS", path);
    if (!strcmp(argv[2], "write")) {
        CHECK(!pcGameplayAutoRunSetting());
        pcGameplaySetAutoRun(1);
        CHECK(pcGameplayAutoRunSetting());
        CHECK(pcGameplayAutoRun());
    } else if (!strcmp(argv[2], "read")) {
        CHECK(pcGameplayAutoRunSetting());
        CHECK(pcGameplayAutoRun());
        pcGameplaySetAutoRun(0);
        CHECK(!pcGameplayAutoRunSetting());
    } else {
        CHECK(!pcGameplayAutoRunSetting()); /* off by default */
        CHECK(!pcGameplayAutoRun());
        testSetEnv("XG_AUTO_RUN", "on");
        CHECK(pcGameplayAutoRunSetting());
        CHECK(pcGameplayAutoRun());
        online = 1; /* the setting stays; the game goes by the original */
        CHECK(pcGameplayAutoRunSetting());
        CHECK(!pcGameplayAutoRun());
        online = 0;
        testSetEnv("XG_AUTO_RUN", "0");
        CHECK(!pcGameplayAutoRun());
#ifndef _WIN32
        if (decisions()) return 1;
#endif
    }
    printf("auto-run %s: %d checks passed\n", argv[2], checks);
    return 0;
}
