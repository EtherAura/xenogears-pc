/* Only a complete number in 0-6 selects a boot mode. An absent mode
 * lets XG_FIELD imply field mode, but an invalid one must be refused. */
#include <stdio.h>
#include "common.h"
#include "main/game_state.h"
#include "pc_host.h"
#include "system/start.h"
#include "test/env.h"

GameState gameState;
int cdBootDiscNumber(void) { return 1; }
int cdSwapForReset(void) { return 0; }
void cdBootTablesReload(void) {}

static int checks, failures;
#include "test/check.h"

static int bootMode(const char* text) {
    EXPECT(testSetEnv("XG_BOOT_MODE", text) == 0);
    return portBootMode();
}

int main(void) {
    CHECK(testSetEnv("XG_FIELD", "") == 0);
    EXPECT(bootMode("3") == 3);
    EXPECT(bootMode("0") == 0);
    EXPECT(bootMode("0x2") == 2);
    EXPECT(bootMode("6") == 6);
    EXPECT(bootMode("7") == -1);
    EXPECT(bootMode("-1") == -1);
    EXPECT(bootMode("field") == -1); /* atoi selected the debug boot menu */
    EXPECT(bootMode("1x") == -1);    /* atoi read 1 */
    EXPECT(bootMode("4294967297") == -1); /* narrowing to int first could yield 1 */
    EXPECT(bootMode("999999999999999999999999999999") == -1);
    EXPECT(bootMode("") == -1);

    CHECK(testSetEnv("XG_FIELD", "14") == 0);
    EXPECT(bootMode("") == 1);
    EXPECT(bootMode("3") == 3);
    EXPECT(bootMode("field") == -1);

    PortSessionStart session = {.mode = 5, .field = -1};
    portSetSessionStart(&session);
    EXPECT(portBootMode() == 5);
    portSetSessionStart(NULL);
    EXPECT(portBootMode() == -1);

    /* Offline in-game button reset bypasses the splash without affecting XG_BOOT_MODE. */
    EXPECT(portBypassBootSplash() == 0);
    portNotePlayerSoftReset();
    EXPECT(portBypassBootSplash() == 1);
    EXPECT(bootMode("2") == 2);
    EXPECT(bootMode("") == 1); /* XG_FIELD is still "14" from above */
    CHECK(testSetEnv("XG_FIELD", "") == 0);
    EXPECT(bootMode("") == -1);
    printf("XG_BOOT_MODE: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
