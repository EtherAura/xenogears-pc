/* Ready-made heroes (card/heroes.h) from the real disc images: the tables and the name codes as the game's build
 * reads them (heroes_game.c, party_game.c), and the real maker on them.
 *   heroesdisctest <disc 1> <disc 2> [<a disc of the other release>]
 * The first two are the discs of this build's release. Only Fei's two numbers at level 50 are the game's: every
 * other check holds for any table. (heroestest holds the maker against the game's own level-ups.) */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "common.h"
#include "main/game_state.h"
#include "card/heroes.h"
#include "card/party.h"
#include "card/savecheck.h"
#include "card/saves.h"
#include "system/gametext.h"

int cardBusy(int slot) { (void)slot; return 0; } /* image.c's: no game here */
/* mcs.c's import check asks for the disc's tables (card/savecheck.h): none here. */
int cardSaveGameTables(CardSaveTables* out) {
    memset(out, 0, sizeof(*out));
    return 0;
}

/* The running game's images and disc: system/gametext.c's, which much of the game stands behind. */
static GtImage* running[2];
static int runningDisc = 1;
int gtCurrentDisc(void) { return runningDisc; }
GtImage* gtRetailImage(int disc) { return disc == 1 || disc == 2 ? running[disc - 1] : NULL; }

static int checks, failures;
static int nowId = -1, nowLevel;
#define CHECK_CONTEXT ((void)(nowId < 0 || fprintf(stderr, "hero %d at level %d: ", nowId, nowLevel)))
#include "test/check.h"

enum { HEROES = 11, LEVELS = 99 };
enum { FEI = 0, FEI_LEVEL = 50, FEI_HP = 392, FEI_EP = 55 };

/* What one disc of the release gives. */
typedef struct {
    const char* path;
    XgHeroTables tables;
    uint8_t codes[XG_PARTY_CODE_TABLE];
} Disc;
static Disc discs[2];

static int readDisc(Disc* d, const char* path) {
    d->path = path;
    CHECK(xgPartyImageCodes(path, d->codes) == 1);
    const XgHeroTables* t = xgHeroImageTables(path);
    CHECK(t != NULL && t->ready);
    d->tables = *t; /* (the next image's take its place) */
    return 0;
}

static int make(XgPartyRecord* out, const XgHeroTables* t, const uint8_t* codes, int id, int level) {
    XgHeroAsk ask = {{id, XG_PARTY_NONE, XG_PARTY_NONE}, level};
    XgPartyWhy why = {0};
    int reason = xgHeroMake(out, t, &ask, codes, &why);
    EXPECTF(reason == XG_PARTY_OK, "%s", why.text);
    return reason == XG_PARTY_OK;
}

static GameStateCharacter character(const XgPartyRecord* r) {
    GameStateCharacter c;
    memcpy(&c, r->m10_characters[0], sizeof(c));
    return c;
}

/* ---- the checks ---- */

static int feiHp, feiEp; /* what he came out at */

static void testFei(void) {
    XgPartyRecord r;
    nowId = FEI, nowLevel = FEI_LEVEL;
    if (!make(&r, &discs[0].tables, discs[0].codes, FEI, FEI_LEVEL)) return;
    GameStateCharacter c = character(&r);
    feiHp = c.m4E_MaxHP, feiEp = c.m52_MaxMP;
    EXPECTF(feiHp == FEI_HP, "max HP %d, not %d", feiHp, FEI_HP);
    EXPECTF(feiEp == FEI_EP, "max EP %d, not %d", feiEp, FEI_EP);
    EXPECTF(c.m4C_HP == feiHp && c.m50_MP == feiEp, "HP %d, EP %d", c.m4C_HP, c.m50_MP);
}

/* What may only rise with the level. */
enum { NUMBERS = 10 };
static void numbersOf(const XgPartyRecord* r, int v[NUMBERS]) {
    GameStateCharacter c = character(r);
    const int all[NUMBERS] = {c.m4E_MaxHP,
                              c.m52_MaxMP,
                              c.m58_attack,
                              c.m59_defence,
                              c.m5E_hitPercentage,
                              c.m5F_evadePercentage,
                              c.m5B_ether,
                              c.m5C_etherDefence,
                              c.m3C_experience,
                              r->m1FC_abilities[0][offsetof(GameStateSize20, m17_energyPerTurn)]};
    memcpy(v, all, sizeof(all));
}

static void testEveryHero(void) {
    for (int id = 0; id < HEROES; id++) {
        int before[NUMBERS] = {0}, v[NUMBERS];
        for (int level = 1; level <= LEVELS; level++) {
            XgPartyRecord r, other;
            XgPartyWhy why = {0};
            nowId = id, nowLevel = level;
            if (!make(&r, &discs[0].tables, discs[0].codes, id, level)) continue;
            EXPECTF(xgPartyCheck(&r, discs[0].codes, &why) == XG_PARTY_OK, "%s", why.text);
            EXPECT(r.m3_count == 1 && r.m4_members[0] == id);
            EXPECT(r.m25C_names[0][0] != 0);
            GameStateCharacter c = character(&r);
            EXPECT(c.m62_Level == level && c.m63_Level2 == level);
            EXPECT(c.m4C_HP == c.m4E_MaxHP && c.m50_MP == c.m52_MaxMP);
            numbersOf(&r, v);
            for (int n = 0; n < NUMBERS; n++) EXPECTF(v[n] >= before[n], "number %d: %d after %d", n, v[n], before[n]);
            memcpy(before, v, sizeof(v));
            /* the other disc's hero is the same one */
            if (make(&other, &discs[1].tables, discs[1].codes, id, level)) EXPECT(!memcmp(&r, &other, sizeof(r)));
        }
    }
    nowId = -1;
}

/* Tables that make Fei at level 50 as disc 1's do. */
static int good(const XgHeroTables* t) {
    XgPartyRecord want, r;
    return t != NULL && t->ready && make(&want, &discs[0].tables, discs[0].codes, FEI, FEI_LEVEL) &&
           make(&r, t, discs[0].codes, FEI, FEI_LEVEL) && !memcmp(&r, &want, sizeof(r));
}

/* Tables that make nobody: never NULL, not ready, and the maker says so. */
static int refused(const XgHeroTables* t) {
    XgHeroAsk ask = {{FEI, XG_PARTY_NONE, XG_PARTY_NONE}, FEI_LEVEL};
    XgPartyRecord r;
    return t != NULL && !t->ready && xgHeroMake(&r, t, &ask, discs[0].codes, NULL) == XG_PARTY_BAD_SAVE;
}

/* An image that gives nothing, right after one that did, and a good one after it. */
static void testRefusedImage(const char* path) {
    const char* name = path != NULL ? path : "(null)";
    uint8_t codes[XG_PARTY_CODE_TABLE];
    EXPECTF(good(xgHeroImageTables(discs[0].path)), "before %s", name);
    EXPECTF(refused(xgHeroImageTables(path)), "%s", name);
    EXPECTF(xgPartyImageCodes(path, codes) == 0, "%s", name);
    EXPECTF(good(xgHeroImageTables(discs[1].path)), "after %s", name);
    EXPECTF(xgPartyImageCodes(discs[1].path, codes) == 1, "after %s", name);
    EXPECTF(!memcmp(codes, discs[0].codes, sizeof(codes)), "after %s", name);
}

/* The running game's tables: from the disc in use, else its pair's; asked again until read, and then kept. */
static void testRunningGame(const char* otherRelease) {
    char why[256];
    uint8_t codes[XG_PARTY_CODE_TABLE];
    for (int d = 1; d <= 2; d++) { /* the only image there, and the disc in use */
        for (int now = 1; now <= 2; now++) {
            runningDisc = now;
            xgHeroImageTables(NULL); /* nothing is kept */
            EXPECT(refused(xgHeroGameTables()));
            EXPECT(xgPartyGameCodes(codes) == 0);
            running[d - 1] = gtImageOpen(discs[d - 1].path, why, sizeof(why));
            EXPECTF(good(xgHeroGameTables()), "disc %d's image, disc %d in use", d, now);
            EXPECT(xgPartyGameCodes(codes) == 1 && !memcmp(codes, discs[0].codes, sizeof(codes)));
            gtImageClose(running[d - 1]);
            running[d - 1] = NULL;
            EXPECT(good(xgHeroGameTables())); /* no image any more */
        }
    }
    runningDisc = 1;
    if (otherRelease == NULL) return;
    xgHeroImageTables(NULL);
    running[0] = gtImageOpen(otherRelease, why, sizeof(why));
    EXPECT(running[0] != NULL && refused(xgHeroGameTables()));
    gtImageClose(running[0]);
    running[0] = NULL;
}

int main(int argc, char** argv) {
    CHECK(argc == 3 || argc == 4);
    const char* otherRelease = argc == 4 ? argv[3] : NULL;
    for (int d = 0; d < 2; d++) {
        if (readDisc(&discs[d], argv[1 + d])) return 1;
    }
    testFei();
    testEveryHero();
    testRefusedImage(NULL);
    testRefusedImage("");
    testRefusedImage("no such image.cue");
    testRefusedImage(argv[0]); /* a file, and no image */
    if (otherRelease != NULL) testRefusedImage(otherRelease);
    testRunningGame(otherRelease);
    printf("heroesdisctest: %d checks, %d failed; Fei at %d: %d HP, %d EP; %s\n", checks, failures, FEI_LEVEL, feiHp, feiEp,
           otherRelease != NULL ? "3 discs" : "2 discs, no other release's");
    return failures != 0;
}
