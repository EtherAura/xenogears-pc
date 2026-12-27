/* Game identity state (system/gameid.c, included whole) from a hostile state (system/test/statehostile.h): every
 * saved value is an unsigned id or a boolean, so nothing needs holding. */
#include <stdio.h>
#include <string.h>

#include "../gameid.c"
#include "statehostile.h"
#include "cd/test/statesame.h"

static int checks, failures;
static uint64_t seed;
#define CHECK_CONTEXT fprintf(stderr, "seed %llu, %s changed: ", (unsigned long long)seed, hostileChanged)
#include "test/check.h"

static int changes;
void pcBestiaryGameChanged(unsigned id, int fresh, int assigned) {
    (void)id, (void)fresh, (void)assigned;
    changes++;
}
const char* settingsPath(void) { return NULL; } /* no record's file here */

int main(void) {
    static u8 saveData[0x2000];

    memset(saveData, 0, sizeof saveData);
    pcGameIdSaveTail(saveData);
    EXPECT(portGameId() != 0 && portGameFresh() == 0);
    EXPECT(stateSame(gameIdStateIo));
    hostileTake(gameIdStateIo);

    for (int i = 1; i <= 5000; i++) {
        seed = (uint64_t)i;
        EXPECT(hostileLoad(gameIdStateIo, seed));
        (void)portGameId();
        (void)portGameFresh();
        pcGameIdSaveTail(saveData);
        pcGameIdLoadTail(saveData);
        if ((i & 31) == 0) {
            pcGameIdNewGame();
        }
    }

    printf("gameidhostiletest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
