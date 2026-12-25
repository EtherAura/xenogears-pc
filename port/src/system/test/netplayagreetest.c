/* What both machines of a session must work out alike before a match (system/netplay.c discHash and minigameTerms,
 * xg-9w8bj).
 *
 *   discs    the release, a translation and another disc that plays as the release have one hash; a mod that
 *            changes the game has its own, by its name and its fingerprint
 *   kept     a minigame's two characters, the host's and the joiner's, where both sides choose
 *   twice    the same character on both sides: the first side's alone
 *   nobody   255 on a side: nobody named there
 *   players  the card table's own players: kept at that table, dropped in a fair game
 *   fewer    the metronome, where the first side alone chooses, and rock-paper-scissors, where neither does
 *
 * Both functions are static: netplay.c is included whole, and the link drops what they do not reach (GC). The
 * minigames' rules are the real ones (system/minigame.c); the disc's report is the test's own. */
#include <stdio.h>
#include <string.h>

#include "../netplay.c"

static int checks, failures;
#include "test/check.h"

static const PortDataReport* report; /* the disc this side plays */

const PortDataReport* portDataReport(void) {
    return report;
}

static uint64_t hashOf(const PortDataReport* r) {
    report = r;
    return discHash();
}

static void discs(void) {
    static const PortDataReport release;
    static const PortDataReport translation = {
        .mod = "A translation", .language = "es", .changes = 1, .fingerprint = 0x1111};
    static const PortDataReport other = {.mod = "Another disc", .changes = 2, .fingerprint = 0x2222};
    static const PortDataReport mod = {.mod = "A mod", .modPlays = 1, .changes = 3, .fingerprint = 0x3333};
    static const PortDataReport image = {.mod = "A mod", .modPlays = 1, .changes = 3, .fingerprint = 0x4444};
    static const PortDataReport renamed = {.mod = "B mod", .modPlays = 1, .changes = 3, .fingerprint = 0x3333};
    static const PortDataReport unnamed = {.modPlays = 1, .changes = 3, .fingerprint = 0x3333};
    PortDataReport again;
    uint64_t plain = hashOf(&release);
    uint64_t modded = hashOf(&mod);

    /* what plays as the release */
    EXPECT(hashOf(&translation) == plain);
    EXPECT(hashOf(&other) == plain);

    /* a mod that changes the game, with a name or without one */
    EXPECT(modded != plain);
    EXPECT(hashOf(&unnamed) != plain);

    EXPECT(hashOf(&image) != modded);   /* another image of it */
    EXPECT(hashOf(&renamed) != modded); /* another mod, the fingerprint the same */

    /* the same mod again, then from a report that is like the first in its name and fingerprint alone */
    EXPECT(hashOf(&mod) == modded);
    memset(&again, 'x', sizeof again);
    strcpy(again.mod, "A mod");
    again.modPlays = 1;
    again.fingerprint = 0x3333;
    EXPECT(hashOf(&again) == modded);
}

/* 1 when the match of `config` has `first` and `second` as its characters (-1: nobody named), the host having named
 * `host` and the joiner `joiner` (255: nobody): the terms pcMinigameTermsAs makes of those two, a match the minigame
 * has, its opponent and its seats still those of `config`. */
static int gives(int game, int config, int host, int joiner, int first, int second) {
    NpTerms t = {.mode = NP_MODE_MINIGAME, .table = game, .config = config, .party = {host, joiner, 255}};
    int terms = minigameTerms(&t);
    int good = pcMinigameValid(game, terms) && terms == pcMinigameTermsAs(game, config, first, second) &&
               (terms & 0xFF) == config && MINIGAME_TERMS_CHARACTER(terms, 0) == first &&
               MINIGAME_TERMS_CHARACTER(terms, 1) == second;
    if (!good) {
        fprintf(stderr, "%s, terms %d, the host's %d and the joiner's %d: %d, not %d and %d\n", pcMinigameId(game),
                config, host, joiner, terms, first, second);
    }
    return good;
}

/* The matches' terms, without a character. */
static int pop, balloons, table, metronome, rps; /* two players */
static int popCom, tableCom;                     /* the COM on the first side */
static int balloonsCom, tableOwn;                /* the COM on the second: the port's, the card table's own */

static void matches(void) {
    pop = pcMinigameTerms(MINIGAME_POP, 0, 2);
    balloons = pcMinigameTerms(MINIGAME_BALLOONS, 1, 2);
    table = pcMinigameTerms(MINIGAME_CARDS, 4, 2);
    metronome = pcMinigameTerms(MINIGAME_METRONOME, 0, 2);
    rps = pcMinigameTerms(MINIGAME_RPS, 0, 2);
    popCom = pcMinigameTermsSeats(MINIGAME_POP, 1, MINIGAME_SEAT_COM, MINIGAME_SEAT_PLAYER);
    tableCom = pcMinigameTermsSeats(MINIGAME_CARDS, 3, MINIGAME_SEAT_COM, MINIGAME_SEAT_PLAYER);
    balloonsCom = pcMinigameTermsSeats(MINIGAME_BALLOONS, 1, MINIGAME_SEAT_PLAYER, MINIGAME_SEAT_COM);
    tableOwn = pcMinigameTermsSeats(MINIGAME_CARDS, 2, MINIGAME_SEAT_PLAYER, MINIGAME_SEAT_COM);
}

static void kept(void) {
    EXPECT(gives(MINIGAME_POP, pop, 2, 5, 2, 5));
    EXPECT(gives(MINIGAME_BALLOONS, balloons, 5, 2, 5, 2));
    EXPECT(gives(MINIGAME_POP, pop, 0, 10, 0, 10)); /* the first character and the last */
    EXPECT(gives(MINIGAME_BALLOONS, balloons, 10, 0, 10, 0));
    EXPECT(gives(MINIGAME_POP, popCom, 2, 5, 2, 5));
    EXPECT(gives(MINIGAME_BALLOONS, balloonsCom, 2, 5, 2, 5));
    EXPECT(gives(MINIGAME_CARDS, table, 2, 5, 2, 5));
    EXPECT(gives(MINIGAME_CARDS, tableCom, 2, 5, 2, 5));
    EXPECT(gives(MINIGAME_CARDS, tableOwn, 2, 5, 2, 5));
}

static void twice(void) {
    EXPECT(pcMinigameTermsAs(MINIGAME_POP, pop, 3, 3) == -1); /* no match has one character on both sides */
    EXPECT(gives(MINIGAME_POP, pop, 3, 3, 3, -1));
    EXPECT(gives(MINIGAME_BALLOONS, balloons, 0, 0, 0, -1));
    EXPECT(pcMinigameTermsAs(MINIGAME_CARDS, table, 3, 3) == -1);
    EXPECT(gives(MINIGAME_CARDS, table, 3, 3, 3, -1));
    EXPECT(pcMinigameTermsAs(MINIGAME_CARDS, table, 12, 12) == -1);
    EXPECT(gives(MINIGAME_CARDS, table, 12, 12, 12, -1));
}

static void nobody(void) {
    EXPECT(gives(MINIGAME_POP, pop, 255, 5, -1, 5));
    EXPECT(gives(MINIGAME_POP, pop, 5, 255, 5, -1));
    EXPECT(gives(MINIGAME_POP, pop, 255, 255, -1, -1));
    EXPECT(gives(MINIGAME_CARDS, table, 255, 5, -1, 5));
    EXPECT(gives(MINIGAME_CARDS, table, 5, 255, 5, -1));
    EXPECT(gives(MINIGAME_CARDS, table, 255, 255, -1, -1));
}

static void players(void) {
    for (int player = 11; player <= 15; player++) {
        EXPECT(gives(MINIGAME_CARDS, table, player, 2, player, 2));
        EXPECT(gives(MINIGAME_CARDS, table, 2, player, 2, player));
        EXPECT(gives(MINIGAME_POP, pop, player, 2, -1, 2));
        EXPECT(gives(MINIGAME_POP, pop, 2, player, 2, -1));
        EXPECT(gives(MINIGAME_BALLOONS, balloons, player, 2, -1, 2));
        EXPECT(gives(MINIGAME_BALLOONS, balloons, 2, player, 2, -1));
    }
}

static void fewer(void) {
    EXPECT(gives(MINIGAME_METRONOME, metronome, 2, 5, 2, -1));
    EXPECT(gives(MINIGAME_METRONOME, metronome, 255, 5, -1, -1));
    EXPECT(gives(MINIGAME_RPS, rps, 2, 5, -1, -1));
    EXPECT(gives(MINIGAME_RPS, rps, 2, 255, -1, -1));
    EXPECT(gives(MINIGAME_RPS, rps, 255, 5, -1, -1));
}

int main(void) {
    discs();
    matches();
    kept();
    twice();
    nobody();
    players();
    fewer();
    printf("netplayagreetest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
