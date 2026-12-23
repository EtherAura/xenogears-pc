/* The host's terms from the command line (system/netplay.c netplayArgs, xg-dmd7d). The packet's fields are
 * narrower than the ints the arguments are read into, so a number past a field's width could wrap to one in
 * range: the joiner would be sent the wrapped value and the host keep its own. Such a number is refused.
 *
 *   wrapped   --versus and --party values that wrap to a good one: refused, though the wire check alone
 *             (npPutTerms, then npGetTerms) takes them
 *   accepted  a formation, the joiner's choice, a party of two, the limits, --party without --versus
 *   leftover  what main() finds after the options: the program's name and the disc
 *
 * netplay.c is included whole, so that each case starts from a cleared session (N is static). The link drops
 * what netplayArgs does not reach (GC): no socket, no game data, no window. */
#include <stdio.h>
#include <string.h>

#include "../netplay.c"

static int checks, failures;
#include "test/check.h"

#define MAX_WORDS 16

static char* words[MAX_WORDS + 1]; /* the arguments, built again for each call: netplayArgs writes into them */
static char** args;                /* argv and argc as the call left them */
static int count;

/* netplayArgs on "xenogears --netplay host --code W" and `more`, from a cleared session. */
static int run(const char* more) {
    static char text[128];
    snprintf(text, sizeof text, "xenogears --netplay host --code W %s", more);
    memset(&N, 0, sizeof N);
    memset(words, 0, sizeof words);
    count = 0;
    for (char* w = strtok(text, " "); w != NULL && count < MAX_WORDS; w = strtok(NULL, " ")) words[count++] = w;
    args = words;
    return netplayArgs(&count, &args);
}

/* What a joiner reads of the terms the call left: npGetTerms's answer. */
static int wire(NpTerms* got) {
    uint8_t p[NP_PACKET] = {0};
    memset(got, 0, sizeof *got);
    npPutTerms(p, &N.terms);
    return npGetTerms(p, got);
}

static void wrapped(void) {
    NpTerms got;

    EXPECT(run("--versus 65537,0") == -1); /* the table: 16 bits */
    EXPECT(N.terms.table == 65537 && wire(&got) == 1 && got.table == 1);
    EXPECT(run("--versus 2,269") == -1); /* the config: 8 bits */
    EXPECT(N.terms.config == 269 && wire(&got) == 1 && got.config == 13);

    /* the members: 8 bits each */
    EXPECT(run("--versus 2,13 --party 256,2") == -1);
    EXPECT(N.terms.party[0] == 256 && wire(&got) == 1 && got.party[0] == 0);
    EXPECT(run("--versus 2,13 --party 0,258") == -1);
    EXPECT(N.terms.party[1] == 258 && wire(&got) == 1 && got.party[1] == 2);
    EXPECT(run("--versus 2,13 --party 0,2,261") == -1);
    EXPECT(N.terms.party[2] == 261 && wire(&got) == 1 && got.party[2] == 5);
    EXPECT(run("--versus 2,13 --party 0,-1") == -1); /* (255 on the wire: none) */
    EXPECT(N.terms.party[1] == -1 && wire(&got) == 1 && got.party[1] == 255);
}

static void accepted(void) {
    EXPECT(run("--versus 2,13") == 1);
    EXPECT(N.terms.mode == NP_MODE_VERSUS && N.terms.table == 2 && N.terms.config == 13 && N.terms.pick == 0);
    EXPECT(N.terms.delay == 3 && N.terms.progress == 0);
    EXPECT(N.terms.party[0] == 0 && N.terms.party[1] == 2 && N.terms.party[2] == 255);

    EXPECT(run("--versus joiner") == 1);
    EXPECT(N.terms.mode == NP_MODE_VERSUS && N.terms.pick == 1 && N.terms.table == 0 && N.terms.config == 0);

    EXPECT(run("--versus 2,13 --party 0,2") == 1);
    EXPECT(N.terms.party[0] == 0 && N.terms.party[1] == 2 && N.terms.party[2] == 255);

    /* the last formation, and one past it each way */
    EXPECT(run("--versus 252,15") == 1);
    EXPECT(N.terms.table == 252 && N.terms.config == 15);
    EXPECT(run("--versus 253,0") == -1);
    EXPECT(run("--versus 2,16") == -1);

    /* Gear Battling has no party: --party is ignored there, whatever it says */
    EXPECT(run("--party 256,2") == 1);
    EXPECT(N.terms.mode == NP_MODE_BATTLING);
}

static void leftover(void) {
    EXPECT(run("--versus 2,13 disc.cue") == 1);
    EXPECT(count == 2 && strcmp(args[0], "xenogears") == 0 && strcmp(args[1], "disc.cue") == 0);
    EXPECT(run("--versus 2,13") == 1);
    EXPECT(count == 1 && strcmp(args[0], "xenogears") == 0);
}

int main(void) {
    /* before SDL's first look at the environment: no settings file, no code from a menu */
    if (SDL_setenv_unsafe("XG_SETTINGS", "none", 1) != 0 || SDL_unsetenv_unsafe("XG_NETPLAY_CODE") != 0) return 2;
    wrapped();
    accepted();
    leftover();
    printf("netplayargstest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
