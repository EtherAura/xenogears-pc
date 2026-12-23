/* XG_GAMESTATE (system/options.c pokeList): an item whose value has no digits
 * or is followed by junk, or whose offset cannot be read, is refused with one
 * line on stderr naming it, and nothing is poked from it on; the items before
 * it stay poked. A good list prints nothing. Each case's stderr goes to a
 * scratch file in the working directory, read back and removed at the end, so
 * the failures are told on stdout. */
#include <stdio.h>
#include <string.h>

#include "common.h"
#include "main/game_state.h"
#include "test/env.h"

GameState gameState;
int cdBootDiscNumber(void) { return 1; }
int cdSwapForReset(void) { return 0; }
void cdBootTablesReload(void) {}
void portStartState(void);

#define SCRATCH "options_gamestatetest.stderr.txt"

static const struct {
    const char* items;
    u16 before;          /* field variable 0 at the start (the rest of gameState is 0) */
    u16 var0, var1;      /* field variables 0 and 1 (0x1930, 0x1932) afterwards */
    const char* refused; /* what the refusal names; NULL: nothing is printed */
} cases[] = {
    {"0x1930=7", 0, 7, 0, NULL},
    {"0x1930=2,0x1932:1=0x104", 0, 2, 4, NULL},                  /* a size, little-endian */
    {"0x1930=abc", 9, 9, 0, "0x1930=abc"},                       /* no digits */
    {"0x1930=", 9, 9, 0, "0x1930="},                             /* no value */
    {"0x1930=5x,0x1932=1", 0, 0, 0, "0x1930=5x,0x1932=1"},       /* junk after the value */
    {"0x1932=3,abc=1", 0, 0, 3, "abc=1"},                        /* an unreadable offset after a good item */
};
#define CASES ((int)(sizeof cases / sizeof cases[0]))

int main(void) {
    const u16* vars = gameState.m1930_fieldVarsBackup;
    int failures = 0;
    testSetEnv("XG_BOOT_MODE", "1");
    for (int i = 0; i < CASES; i++) {
        memset(&gameState, 0, sizeof gameState);
        gameState.m1930_fieldVarsBackup[0] = cases[i].before;
        testSetEnv("XG_GAMESTATE", cases[i].items);
        if (freopen(SCRATCH, "w", stderr) == NULL) {
            printf("XG_GAMESTATE: cannot redirect stderr to %s\n", SCRATCH);
            return 1;
        }
        portStartState();
        fflush(stderr);

        char expected[160] = "", said[160] = "";
        if (cases[i].refused != NULL) {
            snprintf(expected, sizeof expected, "options: XG_GAMESTATE: expected OFF[:SIZE]=VALUE at '%s'\n",
                     cases[i].refused);
        }
        FILE* f = fopen(SCRATCH, "r");
        if (f != NULL) {
            said[fread(said, 1, sizeof said - 1, f)] = '\0';
            fclose(f);
        }
        if (vars[0] != cases[i].var0 || vars[1] != cases[i].var1) {
            printf("\"%s\": variables 0 and 1 are %d and %d, expected %d and %d\n", cases[i].items, vars[0], vars[1],
                   cases[i].var0, cases[i].var1);
            failures++;
        }
        if (f == NULL || strcmp(said, expected) != 0) {
            printf("\"%s\": stderr has \"%s\", expected \"%s\"\n", cases[i].items, f != NULL ? said : "(unreadable)",
                   expected);
            failures++;
        }
    }
    fclose(stderr); /* an open file is not removed on Windows */
    if (remove(SCRATCH) != 0) {
        printf("XG_GAMESTATE: cannot remove %s\n", SCRATCH);
        failures++;
    }
    printf("XG_GAMESTATE: %d cases, %d failure(s)\n", CASES, failures);
    return failures != 0;
}
