/* Netplay's party checks and the status line a session's end writes
 * (system/netplay.c): the record check with its member and noted ids, the
 * versus joiner's comparison with the terms, a host's ready-made heroes at
 * the level of the party that joins, a shared roster's agreement,
 * and every NP_END_* reason's line. Made-up records and code table, no
 * socket and no disc. */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "card/heroes.h"
#include "card/party.h"
#include "card/saves.h"
#include "common.h"
#include "main/game_state.h"
#include "system/netplay.h"
#include "system/netplay_core.h"

static int checks, failures;
#include "test/check.h"

#define F(field) offsetof(GameStateCharacter, field)
#define COUNT(a) ((int)(sizeof(a) / sizeof(a)[0]))

/* The menu's end of the status line (netplay_launch.c in the game). */
static char line[320];
static int lines;
void netplayMenuStatus(const char* text) {
    snprintf(line, sizeof line, "%s", text);
    lines++;
}

/* ---- the party record ---- */

static uint8_t codes[XG_PARTY_CODE_TABLE];

/* One-byte glyphs only: code i is the byte 0x0F + i. */
static void makeCodes(void) {
    for (int i = 1; i <= 0x60; i++) codes[2 * i + 1] = (uint8_t)(0x0F + i);
}

/* A record the check passes: members 2, 0 and 7, or the first `count` of them. */
static XgPartyRecord makeRecord(int count) {
    static const uint8_t ids[XG_PARTY_MEMBERS] = {2, 0, 7};
    XgPartyRecord r;
    memset(&r, 0, sizeof r);
    r.m0_format = XG_PARTY_FORMAT;
    r.m1_region = (uint8_t)cardGameRegion();
    r.m3_count = (uint8_t)count;
    r.m8_size[0] = XG_PARTY_BYTES & 0xFF;
    r.m8_size[1] = XG_PARTY_BYTES >> 8;
    for (int k = 0; k < XG_PARTY_MEMBERS; k++) {
        r.m4_members[k] = k < count ? ids[k] : XG_PARTY_NONE;
        if (k >= count) continue;
        uint8_t* c = r.m10_characters[k];
        c[F(m56_battleCommandLoadout)] = ids[k];
        c[F(mA0_gearNum)] = 0xFF;
        c[F(m4C_HP)] = 50;
        c[F(m4E_MaxHP)] = 60;
        c[F(m50_MP)] = 5;
        c[F(m52_MaxMP)] = 6;
        c[F(m44_expToNextLevel)] = 1;
        c[F(m48_expToNextLevel2)] = 1;
        c[F(m62_Level)] = 1;
        c[F(m63_Level2)] = 1;
        r.m1FC_abilities[k][offsetof(GameStateSize20, m17_energyPerTurn)] = 3;
        r.m25C_names[k][0] = (uint8_t)(0x20 + k);
    }
    return r;
}

static NpSession session;

static void setSession(int host, int mode, int a, int b, int c) {
    memset(&session, 0, sizeof session);
    session.host = host;
    session.terms.mode = mode;
    session.terms.party[0] = a;
    session.terms.party[1] = b;
    session.terms.party[2] = c;
}

/* checkParty's answer: the reason, the member's place, the ids it noted. */
static int answers(const XgPartyRecord* r, int bytes, int reason, int member, int a, int b, int c) {
    int gotMember = 77, ids[3] = {77, 77, 77};
    int got = npTestCheckParty(&session, (const uint8_t*)r, bytes, &gotMember, ids);
    if (got == reason && gotMember == member && ids[0] == a && ids[1] == b && ids[2] == c) return 1;
    fprintf(stderr, "checkParty: reason %d, member %d, ids %d,%d,%d\n", got, gotMember, ids[0], ids[1], ids[2]);
    return 0;
}

static void partyRecords(void) {
    const int size = (int)sizeof(XgPartyRecord);
    XgPartyRecord good = makeRecord(3), two = makeRecord(2), r;

    setSession(1, NP_MODE_PARTY, 0, 0, 0);
    npTestSetCodes(NULL); /* no disc read: no name can be checked */
    EXPECT(answers(&good, size, XG_PARTY_NO_CODES, -1, 2, 0, 7));
    npTestSetCodes(codes);
    EXPECT(answers(&good, size, XG_PARTY_OK, -1, 2, 0, 7));
    EXPECT(answers(&two, size, XG_PARTY_OK, -1, 2, 0, 255));

    /* another size: nothing of it is read, and the ids of the record before are gone */
    static const int off[] = {-1, 1};
    for (int i = 0; i < COUNT(off); i++) {
        EXPECT(answers(&good, size, XG_PARTY_OK, -1, 2, 0, 7));
        EXPECT(answers(&good, size + off[i], XG_PARTY_BAD_HEADER, -1, 255, 255, 255));
    }
    EXPECT(answers(&good, 0, XG_PARTY_BAD_HEADER, -1, 255, 255, 255));

    /* the record's own faults: xgPartyCheck's reason and member, the ids as the record has them */
    r = good;
    r.m2_flags = 1;
    EXPECT(answers(&r, size, XG_PARTY_BAD_HEADER, -1, 2, 0, 7));
    r = good;
    r.m4_members[1] = 2;
    EXPECT(answers(&r, size, XG_PARTY_BAD_MEMBERS, 1, 2, 2, 7));
    r = good;
    r.m4_members[0] = 11;
    EXPECT(answers(&r, size, XG_PARTY_BAD_MEMBERS, 0, 11, 0, 7));
    r = good;
    r.m10_characters[2][F(m56_battleCommandLoadout)] = 3;
    EXPECT(answers(&r, size, XG_PARTY_BAD_LOADOUT, 2, 2, 0, 7));
    r = good;
    r.m25C_names[1][0] = 0x80; /* a glyph the table does not have */
    EXPECT(answers(&r, size, XG_PARTY_BAD_NAME, 1, 2, 0, 7));
}

/* The joiner of a versus battle: the host's record has the party the terms name. */
static void versusTerms(void) {
    const int size = (int)sizeof(XgPartyRecord);
    XgPartyRecord good = makeRecord(3), two = makeRecord(2), bad = makeRecord(3);
    npTestSetCodes(codes);

    setSession(0, NP_MODE_VERSUS, 2, 0, 7);
    EXPECT(answers(&good, size, XG_PARTY_OK, -1, 2, 0, 7));
    setSession(0, NP_MODE_VERSUS, 2, 0, 255);
    EXPECT(answers(&two, size, XG_PARTY_OK, -1, 2, 0, 255));
    EXPECT(answers(&good, size, XG_PARTY_BAD_MEMBERS, 2, 2, 0, 7));
    setSession(0, NP_MODE_VERSUS, 2, 3, 7);
    EXPECT(answers(&good, size, XG_PARTY_BAD_MEMBERS, 1, 2, 0, 7));
    setSession(0, NP_MODE_VERSUS, 3, 4, 7); /* the first that differs */
    EXPECT(answers(&good, size, XG_PARTY_BAD_MEMBERS, 0, 2, 0, 7));

    /* a record refused for itself keeps that reason */
    bad.m10_characters[2][F(m56_battleCommandLoadout)] = 3;
    EXPECT(answers(&bad, size, XG_PARTY_BAD_LOADOUT, 2, 2, 0, 7));

    /* no comparison on the host's side, nor in party vs party */
    setSession(1, NP_MODE_VERSUS, 2, 3, 7);
    EXPECT(answers(&good, size, XG_PARTY_OK, -1, 2, 0, 7));
    setSession(0, NP_MODE_PARTY, 2, 3, 7);
    EXPECT(answers(&good, size, XG_PARTY_OK, -1, 2, 0, 7));
}

/* ---- the host's ready-made heroes, "As the other side" ---- */

/* Their maker (card/heroes.c), here one that notes what it is asked for and gives any party of that level. */
static XgHeroLoadout asked, refitted;
static int makes, makerSays;
const XgHeroTables* xgHeroGameTables(void) {
    static XgHeroTables tables;
    return &tables;
}
int xgHeroAverageLevel(const XgPartyRecord* party) { return party->m10_characters[0][F(m62_Level)]; }
void xgHeroRefitParty(const XgHeroTables* t, XgHeroLoadout* loadout) {
    EXPECT(t == xgHeroGameTables());
    loadout->hand[1].place[XG_HERO_CLOTHES] = XG_HERO_FITTING;
    refitted = *loadout;
}
int xgHeroMakeLoadout(XgPartyRecord* out, const XgHeroTables* t, const XgHeroLoadout* ask, const uint8_t* names,
                      XgPartyWhy* why) {
    EXPECT(t == xgHeroGameTables() && names != NULL);
    makes++;
    asked = *ask;
    memset(why, 0, sizeof *why);
    if (makerSays != XG_PARTY_OK) return makerSays;
    *out = makeRecord(2);
    out->m10_characters[0][F(m62_Level)] = (uint8_t)ask->party.level;
    return XG_PARTY_OK;
}

static void followingHeroes(void) {
    const int size = (int)sizeof(XgPartyRecord);
    XgPartyRecord theirs = makeRecord(3), byHand = makeRecord(1), mine;
    XgHeroLoadout chosen = {.party = {{2, 0, XG_PARTY_NONE}, 50}, .levelFrom = XG_HERO_LEVEL_OTHER_SIDE};
    int member = 77;
    chosen.hand[1].place[XG_HERO_CLOTHES] = XG_HERO_THING(9);
    npTestSetCodes(codes);
    setSession(1, NP_MODE_PARTY, 0, 0, 0);
    EXPECT(npSetParty(&session, (const uint8_t*)&byHand, size));

    /* a party that is refused: the heroes stay as they were */
    theirs.m10_characters[2][F(m56_battleCommandLoadout)] = 3;
    EXPECT(npTestCheckFollowing(&session, &chosen, (const uint8_t*)&theirs, size, &member, &mine) == XG_PARTY_BAD_LOADOUT &&
           member == 2 && makes == 0 && !memcmp(session.party, &byHand, sizeof byHand));
    EXPECT(npTestCheckFollowing(&session, &chosen, (const uint8_t*)&theirs, size - 1, &member, &mine) ==
               XG_PARTY_BAD_HEADER && makes == 0);

    /* each player who joins: made anew from what was chosen, at that party's level, and that is what goes out */
    static const uint8_t levels[] = {47, 12, 99};
    theirs = makeRecord(3);
    for (int i = 0; i < COUNT(levels); i++) {
        theirs.m10_characters[0][F(m62_Level)] = levels[i];
        EXPECT(npTestCheckFollowing(&session, &chosen, (const uint8_t*)&theirs, size, &member, &mine) == XG_PARTY_OK &&
               member == -1 && makes == i + 1);
        EXPECT(asked.party.level == levels[i] && !memcmp(&asked, &refitted, sizeof asked) &&
               asked.hand[1].place[XG_HERO_CLOTHES] == XG_HERO_FITTING && asked.party.members[1] == 0);
        EXPECT(mine.m3_count == 2 && mine.m10_characters[0][F(m62_Level)] == levels[i] && session.partyBytes == size &&
               !memcmp(session.party, &mine, sizeof mine) &&
               session.partyHash == npPartyHash((const uint8_t*)&mine, size));
    }

    /* heroes that cannot be made: the party there is */
    makerSays = XG_PARTY_BAD_SAVE;
    XgPartyRecord before = mine;
    theirs.m10_characters[0][F(m62_Level)] = 30;
    EXPECT(npTestCheckFollowing(&session, &chosen, (const uint8_t*)&theirs, size, &member, &mine) == XG_PARTY_OK &&
           !memcmp(&mine, &before, sizeof mine) && !memcmp(session.party, &before, sizeof before));
}

/* ---- a shared roster ---- */

/* checkRosterAgreement's answer; -2 when it left the member's place as it was. */
static int agreement(const uint8_t* data, int bytes) {
    int member = 77;
    int got = npTestCheckRosterAgreement(&session, data, bytes, &member);
    return member == -1 ? got : -2;
}

static void rosterAgreement(void) {
    enum { BYTES = 100 };
    uint8_t roster[BYTES + 1], other[BYTES + 1];
    for (int i = 0; i < BYTES + 1; i++) roster[i] = (uint8_t)(i * 7 + 3);
    setSession(0, NP_MODE_ROSTER, 2, 0, 7);
    EXPECT(npSetParty(&session, roster, BYTES));
    session.party[BYTES] = roster[BYTES]; /* past its end the same too: the length alone differs below */

    EXPECT(agreement(roster, BYTES) == 0);
    EXPECT(agreement(roster, BYTES - 1) > 0);
    EXPECT(agreement(roster, BYTES + 1) > 0);
    EXPECT(agreement(roster, 0) > 0);
    static const int changed[] = {0, BYTES / 2, BYTES - 1};
    for (int i = 0; i < COUNT(changed); i++) {
        memcpy(other, roster, sizeof other);
        other[changed[i]] ^= 1;
        EXPECT(agreement(other, BYTES) > 0);
    }
}

/* ---- the end's status line ---- */

/* One line written, and this one. */
static void expectEnd(const NpTestEnd* with, const char* want) {
    line[0] = '\0';
    lines = 0;
    npTestStatusEnd(&session, with);
    EXPECTF(lines == 1 && !strcmp(line, want),
            "reason %d, roster %d, synchronized %d, battlingOnly %d, minigameOnly %d: %d line(s) \"%s\", not \"%s\"",
            session.reason, with->roster, with->synchronized, with->battlingOnly, with->minigameOnly, lines, line, want);
}

static void endLines(void) {
    /* A reason's line, [with a roster][synchronized]. NP_END_REFUSED_MODE alone
     * goes by [battlingOnly][minigameOnly]. */
    static const struct {
        int reason;
        const char* line[2][2];
    } ends[] = {
        {NP_END_NONE, {{"over error", "over error"}, {"over error", "over error"}}},
        {NP_END_ERROR, {{"over error", "over error"}, {"over error", "over error"}}},
        {NP_END_NOBODY, {{"over nobody", "over nobody"}, {"over nobody", "over nobody"}}},
        {NP_END_NO_ANSWER, {{"over noanswer", "over noanswer"}, {"over noanswer", "over noanswer"}}},
        {NP_END_REFUSED_BUILD, {{"over build", "over build"}, {"over build", "over build"}}},
        {NP_END_REFUSED_REGION, {{"over region", "over region"}, {"over region", "over region"}}},
        {NP_END_BUSY, {{"over busy", "over busy"}, {"over busy", "over busy"}}},
        {NP_END_PICK, {{"over pick", "over pick"}, {"over pick", "over pick"}}},
        {NP_END_DESYNC,
         {{"over desync 3000000000", "over desync 3000000000"}, {"over desync 3000000000", "over desync 3000000000"}}},
        {NP_END_DISC, {{"over disc", "over disc"}, {"over disc", "over disc"}}},
        {NP_END_LEFT, {{"over left", "over left"}, {"over left", "over left"}}},
        {NP_END_SILENT, {{"over startingtimeout", "over silent"}, {"over startingtimeout", "over silent"}}},
        {NP_END_NO_PARTY, {{"over noparty", "over noparty"}, {"over loadout", "over loadout"}}},
        {NP_END_PARTY_REFUSED, {{"over partyrefused 10 5", "over partyrefused 10 5"}, {"over loadout", "over loadout"}}},
        {NP_END_PEER_PARTY, {{"over peerparty 10 8", "over peerparty 10 8"}, {"over loadout", "over loadout"}}},
        {NP_END_REFUSED_MODE, {{"over minigame", "over notminigame"}, {"over mode", "over mode"}}},
        {NP_END_SEND_FAILED, {{"over start detail", "over start detail"}, {"over start detail", "over start detail"}}},
    };
    EXPECT(COUNT(ends) == NP_END_SEND_FAILED + 1);
    memset(&session, 0, sizeof session);
    snprintf(session.why, sizeof session.why, "detail");
    session.endFrame = 3000000000u;
    session.partyReason = XG_PARTY_BAD_HP; /* 10 */
    session.partyMember = 1;
    EXPECT(session.partyReason == 10);

    for (int i = 0; i < 16; i++) {
        NpTestEnd with = {i & 1, i >> 1 & 1, i >> 2 & 1, i >> 3 & 1, {4, 5, 6}, {7, 8, 9}};
        for (int e = 0; e < COUNT(ends); e++) {
            EXPECT(ends[e].reason == e);
            session.reason = ends[e].reason;
            if (session.reason == NP_END_REFUSED_MODE) {
                expectEnd(&with, ends[e].line[with.battlingOnly][with.minigameOnly]);
            } else {
                expectEnd(&with, ends[e].line[with.roster][with.synchronized]);
            }
        }
        /* no reason of the protocol's */
        session.reason = NP_END_SEND_FAILED + 1;
        expectEnd(&with, "over error");
        session.reason = -1;
        expectEnd(&with, "over error");
    }
}

/* The member a refused party's line names: the id at its place, 255 where there is none. */
static void endMembers(void) {
    static const struct {
        int place;
        const char *own, *peer;
    } places[] = {
        {-1, "over partyrefused 6 255", "over peerparty 6 255"},
        {0, "over partyrefused 6 0", "over peerparty 6 10"},
        {1, "over partyrefused 6 10", "over peerparty 6 3"},
        {2, "over partyrefused 6 255", "over peerparty 6 255"},
        {3, "over partyrefused 6 255", "over peerparty 6 255"},
    };
    static const int noId[] = {11, 255, -1};
    memset(&session, 0, sizeof session);
    session.partyReason = XG_PARTY_BAD_MEMBERS; /* 6 */
    EXPECT(session.partyReason == 6);
    for (int n = 0; n < COUNT(noId); n++) {
        NpTestEnd with = {0, 1, 0, 0, {0, 10, (uint8_t)noId[n]}, {10, 3, noId[n]}};
        for (int i = 0; i < COUNT(places); i++) {
            session.partyMember = places[i].place;
            session.reason = NP_END_PARTY_REFUSED;
            expectEnd(&with, places[i].own);
            session.reason = NP_END_PEER_PARTY;
            expectEnd(&with, places[i].peer);
        }
    }
}

int main(void) {
    makeCodes();
    partyRecords();
    versusTerms();
    followingHeroes();
    rosterAgreement();
    endLines();
    endMembers();
    if (failures) {
        fprintf(stderr, "netplay party: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("netplay party: %d checks passed\n", checks);
    return 0;
}
