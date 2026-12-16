/* The arena's loadout codes and roster packets (port/src/system/arena_roster.c):
 * pcArenaLoadoutEncode/Decode (the hex code the arena menu shows and netplay
 * sends), pcArenaRosterPack/Unpack (the code with the saved parties after it)
 * and pcArenaRosterCheckMixed. The disc, the match and the party checks are
 * this file's stubs: none of these calls reads the disc. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "card/party.h"
#include "cd/cd.h"
#include "extras/disc.h"
#include "extras/files.h"
#include "extras/sprites_enemy.h"
#include "pc_arena.h"
#include "system/arena.h"
#include "system/arena_roster.h"

static int checks;
#include "test/check.h"

/* ---- what arena_roster.c calls ---- */

XgDisc* xgDiscOpen(const char* path, const char** why) {
    (void)path;
    if (why != NULL) *why = "no disc in the test";
    return NULL;
}
void xgDiscClose(XgDisc* d) { (void)d; }
int xgDiscFileEntry(const XgDisc* d, int dir, int file) {
    (void)d, (void)dir, (void)file;
    return -1;
}
uint8_t* xgDiscReadEntry(XgDisc* d, int index, int* size) {
    (void)d, (void)index;
    if (size != NULL) *size = 0;
    return NULL;
}
int xgTimParse(const uint8_t* data, int size, XgTim* out) {
    (void)data, (void)size, (void)out;
    return 0;
}
int xgEnemySpriteGet(const uint8_t* data, int size, int slot, XgEnemySprite* out) {
    (void)data, (void)size, (void)slot, (void)out;
    return 0;
}
const char* cdSwapPath(int which) {
    (void)which;
    return NULL;
}
int pcArenaStageCount(void) { return 0; }
int pcArenaStageId(int i) {
    (void)i;
    return -1;
}
int pcArenaLoadoutReady(const ArenaLoadoutReview* review) {
    (void)review;
    return 0;
}
int pcArenaMatchAvailable(const char** why) {
    (void)why;
    return 0;
}
int pcArenaMatchStart(int kind, int table, int config, const int party[3], int fromSave) {
    (void)kind, (void)table, (void)config, (void)party, (void)fromSave;
    return 0;
}
int pcArenaMatchStartSaved(int kind, int table, int config, const XgPartyRecord* party) {
    (void)kind, (void)table, (void)config, (void)party;
    return 0;
}
int pcArenaMatchKind(void) { return 0; }
int pcVersusStage(unsigned char party[3], unsigned char places[3]) {
    memset(party, 0, 3);
    memset(places, 0, 3);
    return 0;
}

/* A record passes the party check when it carries the format: the test's way to make one fail. */
static int partyChecks;
int xgPartyCheck(const XgPartyRecord* r, const uint8_t* codes, XgPartyWhy* why) {
    (void)codes, (void)why;
    partyChecks++;
    return r->m0_format == XG_PARTY_FORMAT ? XG_PARTY_OK : XG_PARTY_OK + 1;
}
int xgPartyImageCodes(const char* path, uint8_t codes[XG_PARTY_CODE_TABLE]) {
    (void)path, (void)codes;
    return 0;
}
int xgPartyGameCodes(uint8_t codes[XG_PARTY_CODE_TABLE]) {
    (void)codes;
    return 0;
}

/* ---- helpers ---- */

static ArenaEnemy id(int bank, int type) { return (ArenaEnemy){(unsigned char)bank, (unsigned char)type}; }

static void stats(unsigned short m[ARENA_ROSTER_STATS], int base) {
    for (int s = 0; s < ARENA_ROSTER_STATS; s++) m[s] = (unsigned short)(base + s);
}

static void addEnemy(ArenaLoadout* l, int side, int bank, int type, int multiplier) {
    ArenaEnemyTeam* t = &l->side[side];
    t->enemy[t->count] = id(bank, type);
    stats(t->multiplier[t->count], multiplier);
    t->count++;
}

static int sameLoadout(const ArenaLoadout* a, const ArenaLoadout* b) {
    if (a->stage != b->stage || a->callGear != b->callGear || a->startInGear != b->startInGear ||
        a->allowExitGear != b->allowExitGear || a->mixed != b->mixed) return 0;
    for (int side = 0; side < 2; side++) {
        const ArenaEnemyTeam *x = &a->side[side], *y = &b->side[side];
        if (x->count != y->count || x->gearSlots != y->gearSlots || memcmp(x->items, y->items, sizeof x->items)) return 0;
        for (int i = 0; i < x->count; i++) {
            if (x->enemy[i].bank != y->enemy[i].bank || x->enemy[i].type != y->enemy[i].type ||
                memcmp(x->multiplier[i], y->multiplier[i], sizeof x->multiplier[i])) return 0;
            if ((x->gearSlots & (1 << i)) && (x->gear[i].bank != y->gear[i].bank || x->gear[i].type != y->gear[i].type))
                return 0;
        }
    }
    return 1;
}

/* Bytes to the code's lower-case hex, and one byte of a code rewritten. */
static void toHex(const uint8_t* bytes, int n, char* code) {
    static const char digits[] = "0123456789abcdef";
    for (int i = 0; i < n; i++) {
        code[2 * i] = digits[bytes[i] >> 4];
        code[2 * i + 1] = digits[bytes[i] & 15];
    }
    code[2 * n] = 0;
}

static void setByte(char* code, int index, unsigned value) {
    char two[3];
    uint8_t b = (uint8_t)value;
    toHex(&b, 1, two);
    code[2 * index] = two[0];
    code[2 * index + 1] = two[1];
}

static int decodes(const char* code) {
    ArenaLoadout l;
    int party[3];
    return pcArenaLoadoutDecode(code, &l, party);
}

static XgPartyRecord makeRecord(int count, int a, int b, int c) {
    XgPartyRecord r;
    memset(&r, 0, sizeof r);
    r.m0_format = XG_PARTY_FORMAT;
    r.m1_region = 'U';
    r.m3_count = (unsigned char)count;
    r.m4_members[0] = (unsigned char)a;
    r.m4_members[1] = (unsigned char)b;
    r.m4_members[2] = (unsigned char)c;
    r.m8_size[0] = XG_PARTY_BYTES & 0xff;
    r.m8_size[1] = XG_PARTY_BYTES >> 8;
    r.m10_characters[0][0] = 0x5A; /* something past the header to carry */
    return r;
}

/* ---- round trips ---- */

static int roundTrips(void) {
    char code[ARENA_LOADOUT_CODE];
    ArenaLoadout l, back;
    int party[3] = {0, 1, 2}, partyBack[3];

    /* A party against three enemies, each scaled on its own. */
    memset(&l, 0, sizeof l);
    l.stage = 3;
    addEnemy(&l, 1, 1, 0, 100);
    addEnemy(&l, 1, 9, 1, 25);
    addEnemy(&l, 1, 57, 7, 395); /* 395-400: the top of the range */
    /* version, stage, callGear, party, 2 x (count, slots), 3 x (bank, type, 6 stats), flags */
    CHECK(pcArenaLoadoutEncode(&l, party, code) == 2 * (6 + 4 + 3 * 14 + 1));
    CHECK((int)strlen(code) == 2 * (6 + 4 + 3 * 14 + 1));
    CHECK(!strncmp(code, "030300000102", 12)); /* version 3, stage 3, no callGear, party 0 1 2 */
    CHECK(pcArenaLoadoutDecode(code, &back, partyBack) && sameLoadout(&l, &back));
    CHECK(partyBack[0] == 0 && partyBack[1] == 1 && partyBack[2] == 2);

    /* Upper-case digits read the same. */
    char upper[ARENA_LOADOUT_CODE];
    for (int i = 0; code[i]; i++) upper[i] = (char)(code[i] >= 'a' && code[i] <= 'f' ? code[i] - 32 : code[i]);
    upper[strlen(code)] = 0;
    CHECK(pcArenaLoadoutDecode(upper, &back, partyBack) && sameLoadout(&l, &back));

    /* Five enemies, a two-member party, items on the enemies' side, exit from Gears allowed. */
    memset(&l, 0, sizeof l);
    l.stage = 74; /* the last stage number a code takes */
    l.allowExitGear = 1;
    for (int i = 0; i < 5; i++) addEnemy(&l, 1, 10 + i, i, 50 + 40 * i);
    l.side[1].items[0] = 3;
    l.side[1].items[ARENA_ROSTER_ITEMS - 1] = 99;
    int two[3] = {4, 10, 255};
    CHECK(pcArenaLoadoutEncode(&l, two, code) == 2 * (6 + 4 + 5 * 14 + 1 + ARENA_ROSTER_ITEMS));
    CHECK(pcArenaLoadoutDecode(code, &back, partyBack) && sameLoadout(&l, &back));
    CHECK(partyBack[0] == 4 && partyBack[1] == 10 && partyBack[2] == 255);

    /* The largest: three enemies against five, every one with its Gear, both inventories. */
    memset(&l, 0, sizeof l);
    l.stage = 7;
    l.callGear = 1;
    l.startInGear = 1;
    l.allowExitGear = 1;
    for (int i = 0; i < 3; i++) addEnemy(&l, 0, 20 + i, i, 30 + i);
    for (int i = 0; i < 5; i++) addEnemy(&l, 1, 30 + i, 7 - i, 300 + i);
    l.side[0].gearSlots = 7;
    l.side[1].gearSlots = 31;
    for (int i = 0; i < 3; i++) l.side[0].gear[i] = id(40 + i, i);
    for (int i = 0; i < 5; i++) l.side[1].gear[i] = id(50 + i, 7 - i);
    for (int i = 0; i < ARENA_ROSTER_ITEMS; i++) {
        l.side[0].items[i] = (unsigned char)(1 + i);
        l.side[1].items[i] = (unsigned char)(99 - i);
    }
    CHECK(pcArenaLoadoutEncode(&l, party, code) == 470);
    CHECK(strlen(code) == 470 && 470 < ARENA_LOADOUT_CODE);
    CHECK(pcArenaLoadoutDecode(code, &back, partyBack) && sameLoadout(&l, &back));

    /* startInGear alone carries the Gear slots too. */
    memset(&l, 0, sizeof l);
    l.stage = 1;
    l.startInGear = 1;
    addEnemy(&l, 1, 2, 0, 100);
    addEnemy(&l, 1, 3, 0, 100);
    l.side[1].gearSlots = 2;
    l.side[1].gear[1] = id(44, 1);
    CHECK(pcArenaLoadoutEncode(&l, party, code) > 0);
    CHECK(pcArenaLoadoutDecode(code, &back, partyBack) && sameLoadout(&l, &back));

    /* A mixed match is version 4, its flag bit 4 set. */
    memset(&l, 0, sizeof l);
    l.stage = 1;
    l.mixed = 1;
    addEnemy(&l, 0, 5, 0, 100);
    addEnemy(&l, 1, 6, 0, 100);
    CHECK(pcArenaLoadoutEncode(&l, party, code) == 2 * (6 + 4 + 2 * 14 + 1));
    CHECK(!strncmp(code, "04", 2) && !strcmp(code + strlen(code) - 2, "10"));
    CHECK(pcArenaLoadoutDecode(code, &back, partyBack) && sameLoadout(&l, &back));

    /* A mixed match with no enemies on Player 2's side. */
    memset(&l, 0, sizeof l);
    l.mixed = 1;
    addEnemy(&l, 0, 5, 0, 100);
    CHECK(pcArenaLoadoutEncode(&l, party, code) > 0);
    CHECK(pcArenaLoadoutDecode(code, &back, partyBack) && sameLoadout(&l, &back));
    return 0;
}

/* ---- the older versions: one multiplier set per side ---- */

static int olderVersions(void) {
    char code[ARENA_LOADOUT_CODE];
    ArenaLoadout back;
    int party[3];
    uint8_t v1[] = {
        1, 3, 0, 0, 1, 255,                   /* version 1, stage 3, no callGear, party 0 1 */
        0, 0, 100, 0, 100, 0, 100, 0, 100, 0, 100, 0, 100, 0, /* side 0: none, its shared 100s */
        2, 0, 150, 0, 25, 0, 144, 1, 100, 0, 100, 0, 100, 0, /* side 1: two, sharing 150 25 400 100 100 100 */
        1, 0, 9, 1,
    };
    toHex(v1, sizeof v1, code);
    CHECK(pcArenaLoadoutDecode(code, &back, party));
    CHECK(back.stage == 3 && !back.callGear && !back.startInGear && !back.allowExitGear && !back.mixed);
    CHECK(party[0] == 0 && party[1] == 1 && party[2] == 255);
    CHECK(back.side[0].count == 0 && back.side[1].count == 2);
    CHECK(back.side[1].enemy[0].bank == 1 && back.side[1].enemy[0].type == 0);
    CHECK(back.side[1].enemy[1].bank == 9 && back.side[1].enemy[1].type == 1);
    for (int i = 0; i < 2; i++) {
        CHECK(back.side[1].multiplier[i][0] == 150 && back.side[1].multiplier[i][1] == 25);
        CHECK(back.side[1].multiplier[i][2] == 400 && back.side[1].multiplier[i][5] == 100);
    }

    /* Version 1 has no flags byte: one more byte is trailing. */
    strcat(code, "00");
    CHECK(!decodes(code));
    /* A shared multiplier outside 25-400, even on a side with no enemies. */
    toHex(v1, sizeof v1, code);
    setByte(code, 8, 24);
    CHECK(!decodes(code));
    toHex(v1, sizeof v1, code);
    setByte(code, 26, 0x91); /* side 1's third stat, 0x190 = 400, made 0x191 = 401 */
    CHECK(!decodes(code));

    /* Version 2: the same with a flags byte and its inventories. */
    uint8_t v2[sizeof v1 + 1 + ARENA_ROSTER_ITEMS];
    memcpy(v2, v1, sizeof v1);
    v2[0] = 2;
    v2[sizeof v1] = 2 | 8; /* exit from Gears, side 1's items */
    memset(v2 + sizeof v1 + 1, 0, ARENA_ROSTER_ITEMS);
    v2[sizeof v1 + 1 + 4] = 7;
    toHex(v2, sizeof v2, code);
    CHECK(pcArenaLoadoutDecode(code, &back, party));
    CHECK(back.allowExitGear && !back.startInGear && !back.mixed && back.side[1].items[4] == 7);
    CHECK(back.side[1].multiplier[1][0] == 150 && back.side[1].multiplier[1][2] == 400);
    /* No flags byte in version 2: refused. */
    toHex(v2, (int)sizeof v1, code);
    CHECK(!decodes(code));
    /* Version 2 knows no mixed bit. */
    v2[sizeof v1] = 0x10;
    toHex(v2, (int)sizeof v1 + 1, code);
    CHECK(!decodes(code));

    /* Versions 0 and 5 are no codes. */
    toHex(v1, sizeof v1, code);
    setByte(code, 0, 0);
    CHECK(!decodes(code));
    setByte(code, 0, 5);
    CHECK(!decodes(code));
    return 0;
}

/* ---- what a code or a loadout must not be ---- */

static int rejections(void) {
    char code[ARENA_LOADOUT_CODE], bad[ARENA_LOADOUT_CODE + 8];
    ArenaLoadout l, back;
    int party[3] = {0, 1, 2}, partyBack[3];

    memset(&l, 0, sizeof l);
    l.stage = 3;
    addEnemy(&l, 1, 1, 0, 100);
    addEnemy(&l, 1, 2, 1, 100);
    int n = pcArenaLoadoutEncode(&l, party, code);
    CHECK(n > 0 && decodes(code));

    /* Odd length, non-hex digits, trailing bytes, too short, too long. */
    snprintf(bad, sizeof bad, "%s0", code);
    CHECK(!decodes(bad));
    snprintf(bad, sizeof bad, "%s", code);
    bad[1] = 'g';
    CHECK(!decodes(bad));
    bad[1] = ' ';
    CHECK(!decodes(bad));
    snprintf(bad, sizeof bad, "%s", code);
    bad[n - 1] = 'x';
    CHECK(!decodes(bad));
    snprintf(bad, sizeof bad, "%s00", code);
    CHECK(!decodes(bad));
    snprintf(bad, sizeof bad, "%.*s", n - 2, code); /* the flags byte cut off */
    CHECK(!decodes(bad));
    CHECK(!decodes("0303000001")); /* under 12 digits */
    CHECK(!decodes(""));
    memset(bad, '0', ARENA_LOADOUT_CODE);
    bad[ARENA_LOADOUT_CODE] = 0;
    CHECK(!decodes(bad));

    /* Version 3 takes flag bits 0-3 only; bit 4 is version 4's mixed match. */
    snprintf(bad, sizeof bad, "%s", code);
    setByte(bad, n / 2 - 1, 0x10);
    CHECK(!decodes(bad));
    setByte(bad, 0, 4);
    CHECK(pcArenaLoadoutDecode(bad, &back, partyBack) && back.mixed);
    setByte(bad, n / 2 - 1, 0x20); /* nothing above bit 4 in version 4 */
    CHECK(!decodes(bad));
    /* A flags bit that promises items, with none after it. */
    snprintf(bad, sizeof bad, "%s", code);
    setByte(bad, n / 2 - 1, 0x08);
    CHECK(!decodes(bad));

    /* Multipliers: 25 and 400 are in, 24 and 401 out, in either direction. */
    l.side[1].multiplier[1][5] = 25;
    l.side[1].multiplier[0][0] = 400;
    CHECK(pcArenaLoadoutEncode(&l, party, code) == n);
    CHECK(pcArenaLoadoutDecode(code, &back, partyBack) && sameLoadout(&l, &back));
    l.side[1].multiplier[1][5] = 24;
    CHECK(!pcArenaLoadoutEncode(&l, party, code));
    l.side[1].multiplier[1][5] = 401;
    CHECK(!pcArenaLoadoutEncode(&l, party, code));
    l.side[1].multiplier[1][5] = 100;
    CHECK(pcArenaLoadoutEncode(&l, party, code) == n);
    /* the first enemy's first stat starts at byte 12 (header 6, side 0's 2, side 1's 2, its bank and type) */
    snprintf(bad, sizeof bad, "%s", code);
    setByte(bad, 12, 24);
    setByte(bad, 13, 0);
    CHECK(!decodes(bad));
    setByte(bad, 12, 0x91);
    setByte(bad, 13, 1); /* 401 */
    CHECK(!decodes(bad));
    setByte(bad, 12, 0x90); /* 400 */
    CHECK(decodes(bad));

    /* Gear slots without callGear or startInGear: the encoder leaves them out... */
    l.side[1].gearSlots = 1;
    l.side[1].gear[0] = id(40, 0);
    CHECK(pcArenaLoadoutEncode(&l, party, code) == n);
    CHECK(pcArenaLoadoutDecode(code, &back, partyBack) && back.side[1].gearSlots == 0);
    /* ...and a code that has them is refused. */
    l.callGear = 1;
    int gearLength = pcArenaLoadoutEncode(&l, party, code);
    CHECK(gearLength == n + 4 && decodes(code));
    setByte(code, 2, 0);
    CHECK(!decodes(code));
    /* A Gear slot past the side's enemies. */
    l.side[1].gearSlots = 4;
    CHECK(!pcArenaLoadoutEncode(&l, party, code));
    l.side[1].gearSlots = 1;
    l.side[1].gear[0].type = 8; /* a type is 0-7 */
    CHECK(!pcArenaLoadoutEncode(&l, party, code));
    l.side[1].gear[0].type = 0;
    l.callGear = 2;
    CHECK(!pcArenaLoadoutEncode(&l, party, code));
    l.callGear = 0;
    l.side[1].gearSlots = 0;

    /* The party: a leader, members 0-10, no one twice. */
    int noLeader[3] = {255, 1, 2}, twice[3] = {1, 1, 255}, eleven[3] = {11, 255, 255};
    CHECK(!pcArenaLoadoutEncode(&l, noLeader, code));
    CHECK(!pcArenaLoadoutEncode(&l, twice, code));
    CHECK(!pcArenaLoadoutEncode(&l, eleven, code));

    /* Teams: one to five for Player 2 without a mixed match, up to three for Player 1. */
    ArenaLoadout t;
    memset(&t, 0, sizeof t);
    CHECK(!pcArenaLoadoutEncode(&t, party, code)); /* no enemies */
    for (int i = 0; i < 4; i++) addEnemy(&t, 0, 1, 0, 100);
    addEnemy(&t, 1, 1, 0, 100);
    CHECK(!pcArenaLoadoutEncode(&t, party, code)); /* four for Player 1 */
    memset(&t, 0, sizeof t);
    for (int i = 0; i < 6; i++) addEnemy(&t, 1, 1, 0, 100);
    CHECK(!pcArenaLoadoutEncode(&t, party, code)); /* six for Player 2 */
    memset(&t, 0, sizeof t);
    addEnemy(&t, 1, 1, 8, 100);
    CHECK(!pcArenaLoadoutEncode(&t, party, code)); /* type 8 */
    t.side[1].enemy[0].type = 0;
    t.stage = 75;
    CHECK(!pcArenaLoadoutEncode(&t, party, code)); /* stage 75 */
    t.stage = 0;
    t.side[1].items[0] = 100;
    CHECK(!pcArenaLoadoutEncode(&t, party, code)); /* an item count over 99 */
    t.side[1].items[0] = 0;
    t.side[0].items[0] = 1;
    CHECK(!pcArenaLoadoutEncode(&t, party, code)); /* items for a side with no enemies */
    t.side[0].items[0] = 0;
    t.mixed = 1;
    t.allowExitGear = 1;
    CHECK(!pcArenaLoadoutEncode(&t, party, code)); /* Gear options in a mixed match */
    t.allowExitGear = 0;
    CHECK(pcArenaLoadoutEncode(&t, party, code));
    t.mixed = 2;
    CHECK(!pcArenaLoadoutEncode(&t, party, code));
    return 0;
}

/* ---- packets ---- */

static int packets(void) {
    char code[ARENA_LOADOUT_CODE], out[ARENA_LOADOUT_CODE];
    unsigned char packet[ARENA_ROSTER_PACKET], codes[XG_PARTY_CODE_TABLE] = {0};
    XgPartyRecord r1, r2, back1, back2;
    ArenaLoadout l;
    int len;

    /* Enemy teams: the code alone, no record. */
    int party[3] = {0, 1, 2};
    memset(&l, 0, sizeof l);
    addEnemy(&l, 0, 1, 0, 100);
    addEnemy(&l, 1, 2, 0, 100);
    len = pcArenaLoadoutEncode(&l, party, code);
    CHECK(len > 0);
    CHECK(pcArenaRosterPack(code, NULL, NULL, packet) == len + 1);
    memset(out, 'x', sizeof out);
    CHECK(pcArenaRosterUnpack(packet, len + 1, codes, out, &back1, NULL) && !strcmp(out, code));
    r1 = makeRecord(3, 0, 1, 2);
    CHECK(pcArenaRosterPack(code, &r1, NULL, packet) == len + 1 + XG_PARTY_BYTES);
    CHECK(!pcArenaRosterUnpack(packet, len + 1 + XG_PARTY_BYTES, codes, out, &back1, NULL)); /* one too many */

    /* A saved party against enemies: one record, its members those of the code. */
    int pair[3] = {3, 5, 255};
    memset(&l, 0, sizeof l);
    addEnemy(&l, 1, 2, 0, 100);
    len = pcArenaLoadoutEncode(&l, pair, code);
    r1 = makeRecord(2, 3, 5, 255);
    CHECK(pcArenaRosterPack(code, &r1, NULL, packet) == len + 1 + XG_PARTY_BYTES);
    CHECK(!memcmp(packet, code, (size_t)len + 1) && !memcmp(packet + len + 1, &r1, sizeof r1));
    partyChecks = 0;
    CHECK(pcArenaRosterUnpack(packet, len + 1 + XG_PARTY_BYTES, codes, out, &back1, NULL));
    CHECK(!strcmp(out, code) && !memcmp(&back1, &r1, sizeof r1) && partyChecks == 1);
    CHECK(!pcArenaRosterUnpack(packet, len + 1, codes, out, &back1, NULL));                      /* none */
    CHECK(!pcArenaRosterUnpack(packet, len + XG_PARTY_BYTES, codes, out, &back1, NULL));         /* a byte short */
    CHECK(pcArenaRosterPack(code, &r1, &r1, packet) == len + 1 + 2 * XG_PARTY_BYTES);
    CHECK(!pcArenaRosterUnpack(packet, len + 1 + 2 * XG_PARTY_BYTES, codes, out, &back1, &back2)); /* two */
    /* the record's members differ from the code's */
    r2 = makeRecord(2, 5, 3, 255);
    pcArenaRosterPack(code, &r2, NULL, packet);
    CHECK(!pcArenaRosterUnpack(packet, len + 1 + XG_PARTY_BYTES, codes, out, &back1, NULL));
    /* the record fails the party check */
    r2 = makeRecord(2, 3, 5, 255);
    r2.m0_format = 0;
    pcArenaRosterPack(code, &r2, NULL, packet);
    CHECK(!pcArenaRosterUnpack(packet, len + 1 + XG_PARTY_BYTES, codes, out, &back1, NULL));

    /* A mixed match: both saved parties. */
    int lead[3] = {0, 1, 255};
    memset(&l, 0, sizeof l);
    l.mixed = 1;
    addEnemy(&l, 0, 1, 0, 100);
    addEnemy(&l, 1, 2, 0, 100);
    len = pcArenaLoadoutEncode(&l, lead, code);
    CHECK(len > 0);
    r1 = makeRecord(2, 0, 1, 255);
    r2 = makeRecord(3, 4, 6, 8);
    CHECK(pcArenaRosterPack(code, &r1, &r2, packet) == len + 1 + 2 * XG_PARTY_BYTES);
    CHECK(pcArenaRosterUnpack(packet, len + 1 + 2 * XG_PARTY_BYTES, codes, out, &back1, &back2));
    CHECK(!memcmp(&back1, &r1, sizeof r1) && !memcmp(&back2, &r2, sizeof r2));
    CHECK(!pcArenaRosterUnpack(packet, len + 1 + 2 * XG_PARTY_BYTES, NULL, out, &back1, &back2)); /* no codes */
    CHECK(!pcArenaRosterUnpack(packet, len + 1 + XG_PARTY_BYTES, codes, out, &back1, &back2));    /* one of two */
    /* A caller that takes one record reads only the first. */
    CHECK(!pcArenaRosterUnpack(packet, len + 1 + 2 * XG_PARTY_BYTES, codes, out, &back1, NULL));
    CHECK(pcArenaRosterUnpack(packet, len + 1 + XG_PARTY_BYTES, codes, out, &back1, NULL));

    /* What a packet must not be. */
    CHECK(!pcArenaRosterPack(code, NULL, &r2, packet)); /* a second without a first */
    char longCode[ARENA_LOADOUT_CODE + 1];
    memset(longCode, '0', ARENA_LOADOUT_CODE);
    longCode[ARENA_LOADOUT_CODE] = 0;
    CHECK(!pcArenaRosterPack(longCode, NULL, NULL, packet));
    CHECK(!pcArenaRosterUnpack(packet, 0, codes, out, &back1, NULL));
    CHECK(!pcArenaRosterUnpack(packet, ARENA_ROSTER_PACKET + 1, codes, out, &back1, NULL));
    memset(packet, '0', sizeof packet); /* no terminator within the code's room */
    CHECK(!pcArenaRosterUnpack(packet, ARENA_ROSTER_PACKET, codes, out, &back1, NULL));
    packet[0] = 'z';
    packet[12] = 0;
    CHECK(!pcArenaRosterUnpack(packet, 13, codes, out, &back1, NULL)); /* not a code */
    return 0;
}

/* ---- the mixed match's parties ---- */

static int mixed(void) {
    unsigned char codes[XG_PARTY_CODE_TABLE] = {0};
    ArenaLoadout l;
    XgPartyRecord first = makeRecord(2, 0, 1, 255), second = makeRecord(3, 4, 6, 8), none;
    memset(&none, 0, sizeof none);

    memset(&l, 0, sizeof l);
    l.mixed = 1;
    addEnemy(&l, 0, 1, 0, 100);
    addEnemy(&l, 1, 2, 0, 100);
    CHECK(pcArenaRosterCheckMixed(&l, &first, &second, codes));
    CHECK(!pcArenaRosterCheckMixed(&l, NULL, &second, codes));
    CHECK(!pcArenaRosterCheckMixed(&l, &first, NULL, codes));
    l.mixed = 0;
    CHECK(!pcArenaRosterCheckMixed(&l, &first, &second, codes));
    l.mixed = 1;

    /* Each side's slots: three on Player 1's, five on Player 2's. */
    XgPartyRecord three = makeRecord(3, 0, 1, 2);
    CHECK(!pcArenaRosterCheckMixed(&l, &three, &second, codes)); /* 3 + 1 */
    addEnemy(&l, 1, 2, 0, 100);
    CHECK(pcArenaRosterCheckMixed(&l, &first, &second, codes)); /* three characters and two enemies: 5 */
    addEnemy(&l, 1, 2, 0, 100);
    CHECK(!pcArenaRosterCheckMixed(&l, &first, &second, codes)); /* 3 + 3 */
    l.side[1].count = 1;

    /* A side with a saved party uses that party's items, not its own. */
    l.side[0].items[0] = 1;
    CHECK(!pcArenaRosterCheckMixed(&l, &first, &second, codes));
    l.side[0].items[0] = 0;
    l.side[1].items[2] = 5;
    CHECK(!pcArenaRosterCheckMixed(&l, &first, &second, codes));
    l.side[1].items[2] = 0;

    /* A side without a saved party: enemies of its own, and its items allowed. */
    l.side[0].items[0] = 9;
    CHECK(pcArenaRosterCheckMixed(&l, &none, &second, codes));
    l.side[0].items[0] = 0;
    CHECK(pcArenaRosterCheckMixed(&l, &first, &none, codes));
    CHECK(!pcArenaRosterCheckMixed(&l, &none, &none, codes)); /* neither brought one */
    l.side[0].count = 0;
    CHECK(!pcArenaRosterCheckMixed(&l, &none, &second, codes)); /* nobody on Player 1's side */
    l.side[0].count = 1;

    /* A party that fails the party check. */
    XgPartyRecord badParty = first;
    badParty.m0_format = 1;
    CHECK(!pcArenaRosterCheckMixed(&l, &badParty, &second, codes));
    CHECK(!pcArenaRosterCheckMixed(&l, &first, &badParty, codes));
    /* A party whose members break the loadout's rules (one character twice). */
    XgPartyRecord dup = makeRecord(2, 3, 3, 255);
    CHECK(!pcArenaRosterCheckMixed(&l, &dup, &second, codes));
    return 0;
}

int main(void) {
    if (roundTrips() || olderVersions() || rejections() || packets() || mixed()) return 1;
    printf("arena loadout: %d checks passed\n", checks);
    return 0;
}
