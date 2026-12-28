/* The save reader (card/saves.h) and the party record (card/party.h) on
 * synthetic 8 KB saves in synthetic card images: no disc, no real card.
 *
 *   card_savestest                              the checks
 *   card_savestest [--codes FILE] CARD [CARD2]  the saves of these images
 *       (read only) as the browser lists them; with FILE (the 0x288-byte
 *       code table, 01/07's member at printDialogTextVar[27]) each save's
 *       current party packed and checked too
 */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <process.h>
#define XG_PID() _getpid()
#else
#include <unistd.h>
#define XG_PID() getpid()
#endif

#include "card/card.h"
#include "card/party.h"
#include "card/savecheck.h"
#include "card/saves.h"
#include "common.h"
#include "main/game_state.h"
#include "menu/menu.h"
#include "pc_gameid.h"
#include "system/gameid.h"

int cardBusy(int slot) { return 0; } /* image.c's: no game here */
/* gameid.c's record keeper's hook (the extras' bestiary): none here, the last id seen. */
static unsigned bestiaryId;
void pcBestiaryGameChanged(unsigned id, int fresh, int assigned) {
    (void)fresh;
    (void)assigned;
    bestiaryId = id;
}
/* mcs.c's import check asks for the disc's tables (card/savecheck.h): none here. */
int cardSaveGameTables(CardSaveTables* out) {
    memset(out, 0, sizeof(*out));
    return 0;
}

static int failures;
#define CHECK(c)                                                         \
    do {                                                                 \
        if (!(c)) {                                                      \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);          \
            failures++;                                                  \
        }                                                                \
    } while (0)

#define REC(c) (CARD_SAVE_PARTY + (c) * XG_PARTY_RECORD)
#define F(field) offsetof(GameStateCharacter, field)
#define AT(field) CARD_SAVE_AT(offsetof(GameState, field))

/* ---- a code table like the game's: single bytes 0x10 up to the first
 * pair code (US 0xFE, JP 0xF8), two pairs, and (0, 0x0F), which a name
 * may still not have: the escape is refused by itself. */
static uint8_t codes[XG_PARTY_CODE_TABLE];
static int lead;
enum { CODE_PAIR = 0x140, CODE_ESCAPE = 0x141, CODE_PAIR2 = 0x142 };

static void makeCodes(void) {
    lead = cardGameRegion() == 'J' ? 0xF8 : 0xFE;
    memset(codes, 0, sizeof(codes));
    for (int i = 1; 0x0F + i < lead; i++) codes[2 * i + 1] = (uint8_t)(0x0F + i);
    codes[2 * CODE_PAIR] = (uint8_t)lead;
    codes[2 * CODE_PAIR + 1] = 0x05; /* a pair's second byte may be below 0x10 */
    codes[2 * CODE_ESCAPE + 1] = 0x0F;
    codes[2 * CODE_PAIR2] = (uint8_t)lead;
    codes[2 * CODE_PAIR2 + 1] = 0x41;
}
static unsigned codeOf(char ch) { return (unsigned)(uint8_t)ch - 0x0F; } /* "Fei" as character codes */

static void put16(uint8_t* p, unsigned v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}
static void put32(uint8_t* p, uint32_t v) {
    put16(p, v & 0xFFFF);
    put16(p + 2, v >> 16);
}

static void seal(uint8_t* b) {
    unsigned sum = 0;
    for (int k = 0x100; k < 0x1FFF; k++) sum += b[k];
    b[0x1FFF] = (uint8_t)sum;
}

/* A save's name: a string of single-byte glyphs, as codes. */
static void saveName(uint8_t* b, int c, const char* s) {
    uint8_t* n = b + CARD_SAVE_NAMES + c * XG_PARTY_NAME;
    memset(n, 0, XG_PARTY_NAME);
    for (int i = 0; s[i] && i < 10; i++) put16(n + 2 * i, codeOf(s[i]));
}

static void member(uint8_t* b, int c, int level, int hp, int maxHp, int ep, int maxEp, int ap, int gear) {
    uint8_t* r = b + REC(c);
    put16(r + F(m4C_HP), hp);
    put16(r + F(m4E_MaxHP), maxHp);
    put16(r + F(m50_MP), ep);
    put16(r + F(m52_MaxMP), maxEp);
    r[F(m56_battleCommandLoadout)] = (uint8_t)c;
    r[F(m62_Level)] = r[F(m63_Level2)] = (uint8_t)level;
    put32(r + F(m44_expToNextLevel), 100 * (uint32_t)level); /* as a real save has them: 1 or more */
    put32(r + F(m48_expToNextLevel2), 90 * (uint32_t)level);
    r[F(mA0_gearNum)] = (uint8_t)gear;
    r[F(m58_attack)] = (uint8_t)(10 + c); /* something of its own, to see it copied */
    b[CARD_SAVE_ABILITIES + c * XG_PARTY_ABILITY + offsetof(GameStateSize20, m17_energyPerTurn)] = (uint8_t)ap;
    b[CARD_SAVE_ABILITIES + c * XG_PARTY_ABILITY] = (uint8_t)(0x40 + c);
}

/* Fei, Elly, Citan and Billy joined; Fei and Citan in the party. */
static void baseSave(uint8_t* b) {
    memset(b, 0, CARD_BLOCK);
    uint32_t t = (1 * 3600 + 2 * 60 + 3) * 60; /* play time, 1:02:03 */
    b[CARD_SAVE_DATA] = (uint8_t)t;
    b[CARD_SAVE_DATA + 1] = (uint8_t)(t >> 8);
    b[CARD_SAVE_DATA + 2] = (uint8_t)(t >> 16);
    saveName(b, 0, "Fei");
    saveName(b, 1, "Elly");
    saveName(b, 2, "Citan");
    saveName(b, 4, "Billy");
    member(b, 0, 41, 300, 332, 40, 46, 6, 0);
    member(b, 1, 36, 259, 259, 50, 50, 6, 2);
    member(b, 2, 36, 386, 386, 62, 62, 6, 3);
    member(b, 4, 49, 314, 314, 58, 58, 6, 5);
    b[REC(4) + F(m6F_equipment) + 0] = 0x35;
    b[REC(4) + F(m6F_equipment) + 3] = 0x3A;
    put16(b + AT(m1930_fieldVarsBackup), 149);
    put16(b + AT(m1D30_partyMemberBitField), 0x17 | 0x800); /* a bit past id 10 too, as saves have */
    b[AT(m1D34_currentParty) + 0] = 0;
    b[AT(m1D34_currentParty) + 1] = 2;
    b[AT(m1D34_currentParty) + 2] = 0xFF;
    /* items: 3 x5, an empty entry, 0x31 (not a battle item), 7 x120 (as 99), 3 again */
    static const uint8_t ids0[] = {3, 9, 0x31, 7, 3, 0x30};
    static const uint8_t counts0[] = {5, 0, 4, 120, 2, 1};
    for (int i = 0; i < 6; i++) {
        b[AT(m2026_inventory0Ids) + 10 + i] = ids0[i];
        b[AT(m1F90_inventory0Counts) + 10 + i] = counts0[i];
    }
    /* inventory 1: a weapon, two kinds of rounds, 0x49 (not ammo) */
    static const uint8_t ids1[] = {0x12, 0x35, 0x49, 0x3A};
    static const uint8_t counts1[] = {1, 20, 3, 99};
    for (int i = 0; i < 4; i++) {
        b[AT(m1D9C_inventory1Ids) + i] = ids1[i];
        b[AT(m1D38_inventory1Counts) + i] = counts1[i];
    }
    for (int i = 0; i < XG_PARTY_AMMO_TABLE; i++) b[AT(m22B8_ammoCounts) + i] = (uint8_t)(i % 101);
    b[AT(m22B8_ammoCounts) + 5] = 100;
    seal(b);
}

/* ---- card images ------------------------------------------------------ */

static void sjisTitle(uint8_t* block, const char* s) {
    uint8_t* o = block + 4;
    memset(o, 0, 64);
    for (int i = 0; s[i] && i < 31; i++) {
        char c = s[i];
        uint8_t a = 0x81, b = 0x40;
        if (c >= 'A' && c <= 'Z') a = 0x82, b = (uint8_t)(0x60 + c - 'A');
        else if (c >= 'a' && c <= 'z') a = 0x82, b = (uint8_t)(0x81 + c - 'a');
        else if (c >= '0' && c <= '9') a = 0x82, b = (uint8_t)(0x4F + c - '0');
        else if (c == '/') b = 0x5E;
        else if (c == '.') b = 0x44;
        *o++ = a;
        *o++ = b;
    }
}

static int addSave(int card, const char* name, const char* title, const uint8_t* save) {
    int block = cardCreateFile(cards[card].data, name, 1, NULL);
    if (block) {
        memcpy(cards[card].data + block * CARD_BLOCK, save, CARD_BLOCK);
        sjisTitle(cards[card].data + block * CARD_BLOCK, title);
    }
    return block;
}

static const char* const names[11] = {"Fei", "Elly", "Citan", "Bart", "Billy", "Rico", "Emeralda", "Chu-Chu",
                                      "Maria", "Citan (sword)", "Emeralda (adult)"};

static uint32_t fnv(const void* p, size_t n) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; i++) h = (h ^ ((const uint8_t*)p)[i]) * 16777619u;
    return h;
}

/* The game id's tail as gameid.c writes it (pcGameIdSaveTail, on the save's
 * data at block +0x100) is what the card reader (cardGameSaveRead, the
 * browser's and the bestiary's save list) reads back: the two take the
 * tail's place and magic from include/pc_gameid.h, and this sees them agree. */
static void testGameIdRoundTrip(void) {
    static uint8_t block[CARD_BLOCK];
    baseSave(block);
    pcGameIdNewGame();
    CHECK(portGameId() == 0);
    pcGameIdSaveTail(block + CARD_SAVE_DATA); /* the id assigned now, as at a first save */
    unsigned id = portGameId();
    CHECK(id != 0 && bestiaryId == id);
    seal(block); /* the game sums the data after the tail is written */
    CardGameSave s;
    memset(&s, 0, sizeof(s));
    CHECK(cardGameSaveRead(block, &s) == 1);
    CHECK(s.id == id);
    CHECK(s.progress == 149 && s.playTime == 3723 * 60); /* the rest of the save untouched */
    /* and back: the block's data loads the same id */
    pcGameIdNewGame();
    pcGameIdLoadTail(block + CARD_SAVE_DATA);
    CHECK(portGameId() == id);
    /* the shared names are still the layout saves already hold (testReader's hand-built tail) */
    CHECK(PC_GAMEID_TAIL_BLOCK == 0x1F00 && PC_GAMEID_ID_AT == 4);
    CHECK(PC_GAMEID_MAGIC_BYTES == 4 && memcmp(PC_GAMEID_MAGIC, "XGID", 4) == 0);
    pcGameIdNewGame();
}

static void testReader(void) {
    testGameIdRoundTrip();
    static uint8_t save[CARD_BLOCK], bad[CARD_BLOCK], other[CARD_BLOCK];
    baseSave(save);
    memcpy(bad, save, CARD_BLOCK);
    bad[0x1000] ^= 1; /* the sum no longer holds */
    memcpy(other, save, CARD_BLOCK);
    put16(other + AT(m1930_fieldVarsBackup), 52);
    put16(other + AT(m1930_fieldVarsBackup) + 2 * 82, 1); /* disc 2 */
    memcpy(other + 0x1F00, "XGID\x78\x56\x34\x12", 8);
    seal(other);

    CardGameSave s;
    CHECK(cardGameSaveRead(save, &s) == 1);
    CHECK(s.progress == 149 && s.disc == 1 && s.playTime == 3723 * 60 && s.id == 0);
    CHECK(s.joined == 0x17); /* ids 0-10 only */
    CHECK(s.party[0] == 0 && s.party[1] == 2 && s.party[2] == 0xFF);
    CHECK(s.members[0].level == 41 && s.members[0].hp == 300 && s.members[0].maxHp == 332);
    CHECK(s.members[2].ep == 62 && s.members[2].maxEp == 62 && s.members[4].level == 49);
    CHECK(cardGameSaveRead(bad, &s) == 0); /* a bad checksum */
    CHECK(cardGameSaveRead(other, &s) == 1 && s.disc == 2 && s.progress == 52 && s.id == 0x12345678);

    const char* mine = cardGameRegion() == 'J' ? "BISLPS-01160" : "BASLUS-00664";
    const char* theirs = cardGameRegion() == 'J' ? "BASLUS-00664" : "BISLPS-01160";
    char name[32];
    for (int c = 0; c < 2; c++) {
        cardFormatImage(cards[c].data);
        cards[c].present = 1;
    }
    snprintf(name, sizeof(name), "%s0", mine);
    int a = addSave(0, name, "XENOGEARS/No.07 Test Cave", save);
    snprintf(name, sizeof(name), "%s1", mine);
    int b = addSave(0, name, "XENOGEARS/No.08 Broken", bad);
    int c = addSave(0, "BASLUS-00999SAVE", "SOMETHING ELSE", save);
    snprintf(name, sizeof(name), "%s0", theirs);
    int d = addSave(1, name, "XENOGEARS/No.01 Elsewhere", save);
    snprintf(name, sizeof(name), "%s2", mine);
    int e = addSave(1, name, "XENOGEARS/No.12 Into Solaris", other);
    CHECK(a == 1 && b == 2 && c == 3 && d == 1 && e == 2);

    CardGameSave list[30];
    int n = cardGameSaves(list, 30, cardGameRegion());
    CHECK(n == 2); /* not the broken one, the other game's or the other region's */
    if (n == 2) {
        CHECK(list[0].card == 0 && list[0].block == 1 && list[0].region == cardGameRegion());
        CHECK(list[0].number == 7 && !strcmp(list[0].location, "Test Cave") && list[0].progress == 149);
        CHECK(!strcmp(list[0].title, "XENOGEARS/No.07 Test Cave"));
        CHECK(list[1].card == 1 && list[1].block == 2 && list[1].number == 12 && !strcmp(list[1].location, "Into Solaris"));
        CHECK(list[1].disc == 2 && list[1].id == 0x12345678);
        CHECK(cardGameSaveBlock(&list[0]) == cards[0].data + CARD_BLOCK);
        CHECK(cardGameSaveBlock(&list[1]) == cards[1].data + 2 * CARD_BLOCK);
    }
    /* both regions (the bestiary's list): card 1's other-region save in its place */
    n = cardGameSaves(list, 30, 0);
    CHECK(n == 3);
    if (n == 3) {
        CHECK(list[0].card == 0 && list[1].card == 1 && list[1].block == 1 && list[1].region != cardGameRegion());
        CHECK(list[2].card == 1 && list[2].block == 2);
    }
    CHECK(cardGameSaves(list, 1, 0) == 1 && list[0].card == 0);
    /* a slot without a card, an unformatted card */
    cards[1].present = 0;
    CHECK(cardGameSaves(list, 30, 0) == 1);
    cards[1].present = 1;
    memset(cards[1].data, 0, CARD_FRAME);
    CHECK(cardGameSaves(list, 30, 0) == 1);
    /* the listed block changed since: no longer a save */
    n = cardGameSaves(list, 30, cardGameRegion());
    CHECK(n == 1);
    cards[0].data[CARD_BLOCK + 0x1000] ^= 1;
    CHECK(cardGameSaveBlock(&list[0]) == NULL);
    cards[0].data[CARD_BLOCK + 0x1000] ^= 1;
    CHECK(cardGameSaveBlock(&list[0]) != NULL);
    cards[0].data[CARD_FRAME + 0x0A + 2] = 'X'; /* renamed: not this game's */
    CHECK(cardGameSaveBlock(&list[0]) == NULL);
}

/* ---- the party record ------------------------------------------------- */

static XgPartyRecord good;

static int checkOf(const XgPartyRecord* r) {
    XgPartyWhy why;
    int reason = xgPartyCheck(r, codes, &why);
    CHECK(why.reason == reason);
    return reason;
}

/* r with one byte of member k's record (or ability row) changed: the check's answer. */
static int withRecord(int k, size_t at, unsigned v, int wide) {
    XgPartyRecord r = good;
    r.m10_characters[k][at] = (uint8_t)v;
    if (wide) r.m10_characters[k][at + 1] = (uint8_t)(v >> 8);
    return checkOf(&r);
}

static int withAp(int k, int v) {
    XgPartyRecord r = good;
    r.m1FC_abilities[k][offsetof(GameStateSize20, m17_energyPerTurn)] = (uint8_t)v;
    return checkOf(&r);
}

static int withName(int k, const uint8_t* bytes, int n) {
    XgPartyRecord r = good;
    memset(r.m25C_names[k], 0, XG_PARTY_NAME);
    memcpy(r.m25C_names[k], bytes, (size_t)n);
    return checkOf(&r);
}

/* The same party from both sources, including the place of a refusal. */
static void comparePacks(const uint8_t* save, const GameState* state, const int members[3], const uint8_t* table,
                         int reason, int place) {
    XgPartyRecord card, game;
    XgPartyWhy cardWhy = {0}, gameWhy = {0};
    GameState before = *state;
    CHECK(xgPartyPack(&card, save, members, table, &cardWhy) == reason);
    CHECK(xgPartyPackGame(&game, state, members, table, &gameWhy) == reason);
    CHECK(!memcmp(state, &before, sizeof before));
    CHECK(cardWhy.reason == reason && cardWhy.member == place);
    CHECK(gameWhy.reason == reason && gameWhy.member == place);
    if (reason == XG_PARTY_OK) {
        CHECK(!memcmp(&game, &card, sizeof card));
    } else {
        CHECK(cardWhy.text[0] && gameWhy.text[0]);
    }
}

static void testPackGame(void) {
    uint8_t save[CARD_BLOCK];
    GameState state = {0};
    const int members[3] = {4, 0, 2};
    baseSave(save);
    /* Member 4 has Gear 5 and a name with a two-byte glyph. */
    uint8_t* gear = save + CARD_SAVE_DATA + offsetof(MenuSaveGame, m99C_gears) + 5 * sizeof(MenuSaveGear);
    for (int i = 0; i < XG_PARTY_GEAR_EQUIP; i++) gear[i] = (uint8_t)(i + 1);
    put16(save + CARD_SAVE_NAMES + 4 * XG_PARTY_NAME, CODE_PAIR);
    seal(save);
    memcpy(state.m26C_party, save + CARD_SAVE_PARTY, sizeof state.m26C_party);
    memcpy(state.m16C0_abilities, save + CARD_SAVE_ABILITIES, sizeof state.m16C0_abilities);
    memcpy(&state.m978_gears[5], gear, XG_PARTY_GEAR_EQUIP);
    memcpy((uint8_t*)&state + CARD_SAVE_STATE_FROM, save + CARD_SAVE_STATE, CARD_SAVE_STATE_BYTES);
    for (int id = 0; id < CARD_SAVE_MEMBERS; id++) {
        CHECK(xgPartyDecodeName(save + CARD_SAVE_NAMES + id * XG_PARTY_NAME, codes, state.m0_names[id]));
    }
    comparePacks(save, &state, members, codes, XG_PARTY_OK, -1);
    comparePacks(save, &state, (int[3]){2, 4, 255}, codes, XG_PARTY_OK, -1);
    /* loadInitialGameState can leave a longer name's bytes after the zero. */
    memset(state.m0_names[0] + sizeof("Fei"), 0xFF, XG_PARTY_NAME - sizeof("Fei"));
    comparePacks(save, &state, members, codes, XG_PARTY_OK, -1);

    comparePacks(save, &state, (int[3]){0, 3, 255}, codes, XG_PARTY_NOT_JOINED, 1);
    comparePacks(save, &state, (int[3]){2, 0, 2}, codes, XG_PARTY_BAD_MEMBERS, 2);
    comparePacks(save, &state, (int[3]){0, 255, 4}, codes, XG_PARTY_BAD_MEMBERS, 2);
    comparePacks(save, &state, (int[3]){0, 11, 255}, codes, XG_PARTY_BAD_MEMBERS, 1);
    comparePacks(save, &state, (int[3]){255, 255, 255}, codes, XG_PARTY_BAD_MEMBERS, -1);
    comparePacks(save, &state, members, NULL, XG_PARTY_NO_CODES, -1);
    uint8_t missing[XG_PARTY_CODE_TABLE];
    memcpy(missing, codes, sizeof missing);
    missing[2 * CODE_PAIR + 1] = 0; /* the decoded pair is no longer in the table */
    comparePacks(save, &state, members, missing, XG_PARTY_BAD_NAME, 0);

    uint16_t maxHp = state.m26C_party[0].m4E_MaxHP;
    state.m26C_party[0].m4E_MaxHP = 1000;
    put16(save + REC(0) + F(m4E_MaxHP), 1000);
    seal(save);
    comparePacks(save, &state, members, codes, XG_PARTY_BAD_HP, 1);
    state.m26C_party[0].m4E_MaxHP = maxHp;
    put16(save + REC(0) + F(m4E_MaxHP), maxHp);
    state.m16C0_abilities[2].m17_energyPerTurn = 8;
    save[CARD_SAVE_ABILITIES + 2 * XG_PARTY_ABILITY + offsetof(GameStateSize20, m17_energyPerTurn)] = 8;
    seal(save);
    comparePacks(save, &state, members, codes, XG_PARTY_BAD_AP, 2);

    /* Ten pairs fill the whole name without a terminator. */
    for (int i = 0; i < XG_PARTY_NAME; i += 2) {
        put16(save + CARD_SAVE_NAMES + i, CODE_PAIR2);
        state.m0_names[0][i] = (uint8_t)lead;
        state.m0_names[0][i + 1] = 0x41;
    }
    seal(save);
    comparePacks(save, &state, (int[3]){4, 0, 255}, codes, XG_PARTY_BAD_NAME, 1);

    /* A missing zero must not be supplied by cutting off the last glyph. */
    XgPartyRecord record;
    const int one[3] = {0, 255, 255};
    memset(state.m0_names[0], 'A', XG_PARTY_NAME);
    CHECK(xgPartyPackGame(&record, &state, one, codes, NULL) == XG_PARTY_BAD_NAME);
    state.m0_names[0][XG_PARTY_NAME - 1] = 0;
    CHECK(xgPartyPackGame(&record, &state, one, codes, NULL) == XG_PARTY_OK);
    CHECK(!memcmp(record.m25C_names[0], state.m0_names[0], XG_PARTY_NAME));
}

static void testPack(void) {
    static uint8_t save[CARD_BLOCK];
    baseSave(save);
    int members[3] = {4, 0, 2};
    XgPartyWhy why;
    CHECK(xgPartyPack(&good, save, members, codes, &why) == XG_PARTY_OK);
    CHECK(why.reason == XG_PARTY_OK && why.member == -1);
    if (why.reason != XG_PARTY_OK) printf("  pack: %s\n", why.text);
    CHECK(good.m0_format == XG_PARTY_FORMAT && good.m1_region == cardGameRegion() && good.m2_flags == 0);
    CHECK(good.m3_count == 3 && good.m4_members[0] == 4 && good.m4_members[1] == 0 && good.m4_members[2] == 2);
    CHECK(good.m8_size[0] == (XG_PARTY_BYTES & 0xFF) && good.m8_size[1] == XG_PARTY_BYTES >> 8);
    CHECK(!memcmp(good.m10_characters[0], save + REC(4), XG_PARTY_RECORD));
    CHECK(!memcmp(good.m10_characters[1], save + REC(0), XG_PARTY_RECORD));
    CHECK(!memcmp(good.m1FC_abilities[2], save + CARD_SAVE_ABILITIES + 2 * XG_PARTY_ABILITY, XG_PARTY_ABILITY));
    /* names as the game decodes them, zeros after */
    CHECK(!memcmp(good.m25C_names[0], "Billy\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0", XG_PARTY_NAME));
    CHECK(!memcmp(good.m25C_names[1], "Fei\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0", XG_PARTY_NAME));
    /* the battle's lists: 3 x5, 7 x99, 0x30 x1 (no empty entry, no 0x31, no repeat) */
    CHECK(good.m298_itemIds[0] == 3 && good.m2C8_itemCounts[0] == 5);
    CHECK(good.m298_itemIds[1] == 7 && good.m2C8_itemCounts[1] == 99);
    CHECK(good.m298_itemIds[2] == 0x30 && good.m2C8_itemCounts[2] == 1 && good.m298_itemIds[3] == 0);
    uint8_t items[XG_PARTY_ITEMS];
    CHECK(xgPartyReadItems(save, items));
    CHECK(items[2] == 5 && items[6] == 99 && items[0x2F] == 1);
    CHECK(good.m2F8_ammoIds[0] == 0x35 && good.m328_ammoCounts[0] == 20);
    CHECK(good.m2F8_ammoIds[1] == 0x3A && good.m328_ammoCounts[1] == 99 && good.m2F8_ammoIds[2] == 0);
    CHECK(!memcmp(good.m358_ammoTable, save + AT(m22B8_ammoCounts), XG_PARTY_AMMO_TABLE));
    /* the same bytes everywhere (Linux, Windows): a fixed save packs to a fixed record */
    uint32_t h = fnv(&good, sizeof(good));
    printf("card_savestest: record %u bytes, fnv1a %08x\n", (unsigned)sizeof(good), h);
    CHECK(h == (cardGameRegion() == 'J' ? 0xc7e17ae1u : 0xf6e9e1b0u));

    /* a member's numbers */
    XgPartyMember m;
    CHECK(xgPartyMemberInfo(&good, 1, &m) == 1 && m.id == 0 && m.level == 41 && m.hp == 300 && m.maxHp == 332);
    CHECK(m.ep == 40 && m.maxEp == 46);
    CHECK(xgPartyMemberInfo(&good, 3, &m) == 0 && xgPartyMemberInfo(&good, -1, &m) == 0);

    /* one or two members; the rest zero */
    XgPartyRecord r;
    int one[3] = {2, 255, 255};
    CHECK(xgPartyPack(&r, save, one, codes, NULL) == XG_PARTY_OK && r.m3_count == 1);
    CHECK(xgPartyMemberInfo(&r, 0, &m) == 1 && m.id == 2 && xgPartyMemberInfo(&r, 1, &m) == 0);
    CHECK(r.m4_members[1] == XG_PARTY_NONE && r.m4_members[2] == XG_PARTY_NONE);
    int two[3] = {1, 2, 255};
    CHECK(xgPartyPack(&r, save, two, codes, NULL) == XG_PARTY_OK && r.m3_count == 2);
    /* refusals */
    int none[3] = {255, 255, 255};
    CHECK(xgPartyPack(&r, save, none, codes, NULL) == XG_PARTY_BAD_MEMBERS);
    int gap[3] = {0, 255, 2};
    CHECK(xgPartyPack(&r, save, gap, codes, NULL) == XG_PARTY_BAD_MEMBERS);
    int twice[3] = {0, 0, 255};
    CHECK(xgPartyPack(&r, save, twice, codes, NULL) == XG_PARTY_BAD_MEMBERS);
    int past[3] = {11, 255, 255};
    CHECK(xgPartyPack(&r, save, past, codes, NULL) == XG_PARTY_BAD_MEMBERS);
    int bart[3] = {0, 3, 255};
    CHECK(xgPartyPack(&r, save, bart, codes, &why) == XG_PARTY_NOT_JOINED && why.member == 1);
    CHECK(xgPartyPack(&r, save, members, NULL, NULL) == XG_PARTY_NO_CODES);
    CHECK(xgPartyCheck(&good, NULL, NULL) == XG_PARTY_NO_CODES);
    static uint8_t broken[CARD_BLOCK];
    memcpy(broken, save, CARD_BLOCK);
    broken[0x200] ^= 0x80;
    CHECK(xgPartyPack(&r, broken, members, codes, NULL) == XG_PARTY_BAD_SAVE);
    memcpy(broken, save, CARD_BLOCK);
    put16(broken + CARD_SAVE_NAMES + 0 * XG_PARTY_NAME + 2, XG_PARTY_CODES); /* past the table */
    seal(broken);
    CHECK(xgPartyPack(&r, broken, members, codes, &why) == XG_PARTY_BAD_NAME && why.member == 1);
    memcpy(broken, save, CARD_BLOCK);
    put16(broken + CARD_SAVE_NAMES + 0 * XG_PARTY_NAME + 2, 0x143); /* a code with no glyph */
    seal(broken);
    CHECK(xgPartyPack(&r, broken, members, codes, NULL) == XG_PARTY_BAD_NAME);
    memcpy(broken, save, CARD_BLOCK); /* ten pairs: twenty bytes, no room for the terminator */
    for (int i = 0; i < 10; i++) put16(broken + CARD_SAVE_NAMES + 2 * i, CODE_PAIR2);
    seal(broken);
    CHECK(xgPartyPack(&r, broken, members, codes, NULL) == XG_PARTY_BAD_NAME);
    memcpy(broken, save, CARD_BLOCK); /* nine pairs fit */
    for (int i = 0; i < 9; i++) put16(broken + CARD_SAVE_NAMES + 2 * i, CODE_PAIR2);
    put16(broken + CARD_SAVE_NAMES + 18, 0);
    seal(broken);
    CHECK(xgPartyPack(&r, broken, members, codes, NULL) == XG_PARTY_OK && r.m25C_names[1][17] == 0x41 &&
          r.m25C_names[1][18] == 0);
    /* an edited save out of range is packed, then refused by the check */
    memcpy(broken, save, CARD_BLOCK);
    put16(broken + REC(0) + F(m4E_MaxHP), 1000);
    seal(broken);
    CHECK(xgPartyPack(&r, broken, members, codes, &why) == XG_PARTY_BAD_HP && why.member == 1);
    /* more than 0x30 items: the first 0x30 */
    memcpy(broken, save, CARD_BLOCK);
    for (int i = 0; i < 150; i++) {
        broken[AT(m2026_inventory0Ids) + i] = (uint8_t)(1 + i % 0x30);
        broken[AT(m1F90_inventory0Counts) + i] = 1;
    }
    seal(broken);
    CHECK(xgPartyPack(&r, broken, members, codes, NULL) == XG_PARTY_OK && r.m298_itemIds[0x2F] == 0x30);

    /* The Gear parts belong to the selected member's Gear, not their slot. */
    memcpy(broken, save, CARD_BLOCK);
    uint8_t* gear = broken + CARD_SAVE_DATA + offsetof(MenuSaveGame, m99C_gears) + 5 * sizeof(MenuSaveGear);
    gear[offsetof(GameStateGear, m2_frame)] = 7;
    gear[offsetof(GameStateGear, m3_engine)] = 13;
    seal(broken);
    CHECK(xgPartyPack(&r, broken, members, codes, NULL) == XG_PARTY_OK);
    CHECK(!memcmp(r.m3B8_gearEquip[0], gear, XG_PARTY_GEAR_EQUIP));

    /* ---- every bound of the check, just in and just out ---- */
    CHECK(checkOf(&good) == XG_PARTY_OK);
    r = good;
    r.m0_format = XG_PARTY_FORMAT + 1;
    CHECK(checkOf(&r) == XG_PARTY_BAD_HEADER);
    r = good;
    r.m2_flags = XG_PARTY_GEARS;
    CHECK(checkOf(&r) == XG_PARTY_BAD_HEADER);
    r = good;
    r.m8_size[0]++;
    CHECK(checkOf(&r) == XG_PARTY_BAD_HEADER);
    r = good;
    r.mA_zero[5] = 1;
    CHECK(checkOf(&r) == XG_PARTY_BAD_HEADER);
    r = good;
    r.m7_zero = 1;
    CHECK(checkOf(&r) == XG_PARTY_BAD_HEADER);
    r = good;
    r.m1_region = (uint8_t)(cardGameRegion() == 'J' ? 'U' : 'J'); /* the other region */
    CHECK(checkOf(&r) == XG_PARTY_BAD_REGION);
    /* members: 1-3, ids 0-10, no repeats, nothing past the count */
    r = good;
    r.m3_count = 0;
    CHECK(checkOf(&r) == XG_PARTY_BAD_MEMBERS);
    r = good;
    r.m3_count = 4;
    CHECK(checkOf(&r) == XG_PARTY_BAD_MEMBERS);
    r = good;
    r.m4_members[2] = 10; /* id 10 is in range: its own loadout then */
    r.m10_characters[2][F(m56_battleCommandLoadout)] = 10;
    CHECK(checkOf(&r) == XG_PARTY_OK);
    r.m4_members[2] = 11;
    r.m10_characters[2][F(m56_battleCommandLoadout)] = 11;
    CHECK(checkOf(&r) == XG_PARTY_BAD_MEMBERS);
    r = good;
    r.m4_members[2] = 4; /* Billy twice */
    CHECK(checkOf(&r) == XG_PARTY_BAD_MEMBERS);
    r = good;
    r.m3_count = 2; /* a third member left in place */
    CHECK(checkOf(&r) == XG_PARTY_BAD_MEMBERS);
    r.m4_members[2] = XG_PARTY_NONE;
    CHECK(checkOf(&r) == XG_PARTY_BAD_MEMBERS); /* its record is still there */
    memset(r.m10_characters[2], 0, XG_PARTY_RECORD);
    memset(r.m1FC_abilities[2], 0, XG_PARTY_ABILITY);
    CHECK(checkOf(&r) == XG_PARTY_BAD_MEMBERS); /* and its name */
    memset(r.m25C_names[2], 0, XG_PARTY_NAME);
    CHECK(checkOf(&r) == XG_PARTY_OK);
    /* the command loadout is the id */
    CHECK(withRecord(1, F(m56_battleCommandLoadout), 0, 0) == XG_PARTY_OK);
    CHECK(withRecord(1, F(m56_battleCommandLoadout), 1, 0) == XG_PARTY_BAD_LOADOUT);
    CHECK(withRecord(1, F(m56_battleCommandLoadout), 19, 0) == XG_PARTY_BAD_LOADOUT);
    /* the Gear number: below 20, or 0xFF */
    CHECK(withRecord(1, F(mA0_gearNum), 19, 0) == XG_PARTY_OK);
    CHECK(withRecord(1, F(mA0_gearNum), 20, 0) == XG_PARTY_BAD_GEAR);
    CHECK(withRecord(1, F(mA0_gearNum), 0xFE, 0) == XG_PARTY_BAD_GEAR);
    CHECK(withRecord(1, F(mA0_gearNum), 0xFF, 0) == XG_PARTY_OK);
    /* Billy's loaded rounds, both: 0x32-0x49 (an id past 0xD1 would write past gameState) */
    for (int s = 0; s <= 3; s += 3) {
        CHECK(withRecord(0, F(m6F_equipment) + s, 0x31, 0) == XG_PARTY_BAD_LOADED_AMMO);
        CHECK(withRecord(0, F(m6F_equipment) + s, 0x32, 0) == XG_PARTY_OK);
        CHECK(withRecord(0, F(m6F_equipment) + s, 0x49, 0) == XG_PARTY_OK);
        CHECK(withRecord(0, F(m6F_equipment) + s, 0x4A, 0) == XG_PARTY_BAD_LOADED_AMMO);
        CHECK(withRecord(0, F(m6F_equipment) + s, 0xD1, 0) == XG_PARTY_BAD_LOADED_AMMO);
        CHECK(withRecord(0, F(m6F_equipment) + s, 0xD2, 0) == XG_PARTY_BAD_LOADED_AMMO);
        CHECK(withRecord(0, F(m6F_equipment) + s, 0xFF, 0) == XG_PARTY_BAD_LOADED_AMMO);
    }
    CHECK(withRecord(1, F(m6F_equipment), 0xFF, 0) == XG_PARTY_OK); /* only Billy's are rounds */
    /* HP <= max HP, 1 <= max HP <= 999 (Fei: 300 of 332) */
    CHECK(withRecord(1, F(m4C_HP), 332, 1) == XG_PARTY_OK);
    CHECK(withRecord(1, F(m4C_HP), 333, 1) == XG_PARTY_BAD_HP);
    CHECK(withRecord(1, F(m4C_HP), 0, 1) == XG_PARTY_OK);
    {
        XgPartyRecord m = good;
        put16(m.m10_characters[1] + F(m4C_HP), 999);
        put16(m.m10_characters[1] + F(m4E_MaxHP), 999);
        CHECK(checkOf(&m) == XG_PARTY_OK);
        put16(m.m10_characters[1] + F(m4E_MaxHP), 1000);
        CHECK(checkOf(&m) == XG_PARTY_BAD_HP);
        put16(m.m10_characters[1] + F(m4C_HP), 0);
        put16(m.m10_characters[1] + F(m4E_MaxHP), 1);
        CHECK(checkOf(&m) == XG_PARTY_OK);
        put16(m.m10_characters[1] + F(m4E_MaxHP), 0);
        CHECK(checkOf(&m) == XG_PARTY_BAD_HP);
        /* EP <= max EP <= 99 (Fei: 40 of 46) */
        m = good;
        put16(m.m10_characters[1] + F(m50_MP), 46);
        CHECK(checkOf(&m) == XG_PARTY_OK);
        put16(m.m10_characters[1] + F(m50_MP), 47);
        CHECK(checkOf(&m) == XG_PARTY_BAD_EP);
        put16(m.m10_characters[1] + F(m50_MP), 99);
        put16(m.m10_characters[1] + F(m52_MaxMP), 99);
        CHECK(checkOf(&m) == XG_PARTY_OK);
        put16(m.m10_characters[1] + F(m52_MaxMP), 100);
        CHECK(checkOf(&m) == XG_PARTY_BAD_EP);
        put16(m.m10_characters[1] + F(m50_MP), 0);
        put16(m.m10_characters[1] + F(m52_MaxMP), 0);
        CHECK(checkOf(&m) == XG_PARTY_OK);
    }
    /* levels 1-99, both */
    CHECK(withRecord(2, F(m62_Level), 1, 0) == XG_PARTY_OK);
    CHECK(withRecord(2, F(m62_Level), 0, 0) == XG_PARTY_BAD_LEVEL);
    CHECK(withRecord(2, F(m62_Level), 99, 0) == XG_PARTY_OK);
    CHECK(withRecord(2, F(m62_Level), 100, 0) == XG_PARTY_BAD_LEVEL);
    CHECK(withRecord(2, F(m63_Level2), 0, 0) == XG_PARTY_BAD_LEVEL);
    CHECK(withRecord(2, F(m63_Level2), 100, 0) == XG_PARTY_BAD_LEVEL);
    /* AP per turn 1-7 */
    CHECK(withAp(2, 1) == XG_PARTY_OK);
    /* experience to the next levels: 1 or more (battle_result's level-up loop) */
    CHECK(withRecord(2, F(m44_expToNextLevel), 1, 1) == XG_PARTY_OK);
    CHECK(withRecord(2, F(m44_expToNextLevel), 0, 1) == XG_PARTY_BAD_EXP);
    CHECK(withRecord(2, F(m48_expToNextLevel2), 0, 1) == XG_PARTY_BAD_EXP);
    {
        XgPartyRecord r = good;
        uint8_t* c = r.m10_characters[1];
        put32(c + F(m48_expToNextLevel2), 0x80000000u); /* negative */
        CHECK(checkOf(&r) == XG_PARTY_BAD_EXP);
        put32(c + F(m48_expToNextLevel2), 0x7FFFFFFFu);
        CHECK(checkOf(&r) == XG_PARTY_OK);
    }
    CHECK(withAp(2, 0) == XG_PARTY_BAD_AP);
    CHECK(withAp(2, 7) == XG_PARTY_OK);
    CHECK(withAp(2, 8) == XG_PARTY_BAD_AP);
    /* names */
    const uint8_t fei[] = {'F', 'e', 'i'};
    CHECK(withName(1, fei, 3) == XG_PARTY_OK);
    {
        XgPartyRecord m = good; /* a byte left in the tail */
        m.m25C_names[1][19] = 'x';
        CHECK(checkOf(&m) == XG_PARTY_BAD_NAME);
        m.m25C_names[1][19] = 0;
        m.m25C_names[1][4] = 0x10;
        CHECK(checkOf(&m) == XG_PARTY_BAD_NAME);
    }
    const uint8_t escape[] = {'F', 0x0F, 0x05, 0x01}; /* inserts member 1's name: in the table, still refused */
    CHECK(withName(1, escape, 4) == XG_PARTY_BAD_NAME);
    const uint8_t control[] = {'F', 0x01, 'i'};
    CHECK(withName(1, control, 3) == XG_PARTY_BAD_NAME);
    uint8_t full[XG_PARTY_NAME];
    memset(full, 'a', sizeof(full));
    CHECK(withName(1, full, XG_PARTY_NAME - 1) == XG_PARTY_OK); /* 19 glyphs and the terminator */
    CHECK(withName(1, full, XG_PARTY_NAME) == XG_PARTY_BAD_NAME); /* no terminator */
    const uint8_t empty[] = {0};
    CHECK(withName(1, empty, 1) == XG_PARTY_OK);
    const uint8_t lastSingle[] = {'F', (uint8_t)(lead - 1)};
    CHECK(withName(1, lastSingle, 2) == XG_PARTY_OK); /* the last single-byte glyph */
    const uint8_t pair[] = {'F', (uint8_t)lead, 0x05, 'i'}; /* a pair's second byte below 0x10 */
    CHECK(withName(1, pair, 4) == XG_PARTY_OK);
    const uint8_t pairUnknown[] = {'F', (uint8_t)lead, 0x06};
    CHECK(withName(1, pairUnknown, 3) == XG_PARTY_BAD_NAME);
    const uint8_t pairCut[] = {'F', (uint8_t)lead}; /* the pair would swallow the terminator */
    CHECK(withName(1, pairCut, 2) == XG_PARTY_BAD_NAME);
    uint8_t pairLast[XG_PARTY_NAME];
    memset(pairLast, 'a', sizeof(pairLast));
    pairLast[18] = (uint8_t)lead;
    pairLast[19] = 0x41;
    CHECK(withName(1, pairLast, XG_PARTY_NAME) == XG_PARTY_BAD_NAME); /* ends at the last byte: no terminator */
    codes[2 * 7 + 1] = 0; /* a glyph the table does not have */
    CHECK(withName(1, fei, 3) == XG_PARTY_OK);
    const uint8_t missing[] = {'F', (uint8_t)(0x0F + 7)};
    CHECK(withName(1, missing, 2) == XG_PARTY_BAD_NAME);
    makeCodes();
    /* items: ids 1-0x30, counts 1-99, no repeats, no gaps */
    r = good;
    r.m298_itemIds[2] = 0x31;
    CHECK(checkOf(&r) == XG_PARTY_BAD_ITEMS);
    r.m298_itemIds[2] = 0x30;
    r.m2C8_itemCounts[2] = 99;
    CHECK(checkOf(&r) == XG_PARTY_OK);
    r.m2C8_itemCounts[2] = 100;
    CHECK(checkOf(&r) == XG_PARTY_BAD_ITEMS);
    r.m2C8_itemCounts[2] = 0;
    CHECK(checkOf(&r) == XG_PARTY_BAD_ITEMS);
    r = good;
    r.m298_itemIds[2] = 3; /* a repeat */
    CHECK(checkOf(&r) == XG_PARTY_BAD_ITEMS);
    r = good;
    r.m298_itemIds[5] = 4; /* after the end: a gap */
    r.m2C8_itemCounts[5] = 1;
    CHECK(checkOf(&r) == XG_PARTY_BAD_ITEMS);
    r = good;
    r.m2C8_itemCounts[5] = 1; /* a count without an id */
    CHECK(checkOf(&r) == XG_PARTY_BAD_ITEMS);
    r = good;
    for (int i = 0; i < XG_PARTY_ITEMS; i++) {
        r.m298_itemIds[i] = (uint8_t)(i + 1);
        r.m2C8_itemCounts[i] = 1;
    }
    CHECK(checkOf(&r) == XG_PARTY_OK); /* all 0x30 */
    memset(r.m298_itemIds, 0, sizeof(r.m298_itemIds));
    memset(r.m2C8_itemCounts, 0, sizeof(r.m2C8_itemCounts));
    CHECK(checkOf(&r) == XG_PARTY_OK); /* none */
    /* ammo: ids 0x32-0x48, counts 1-99 */
    r = good;
    r.m2F8_ammoIds[1] = 0x48;
    CHECK(checkOf(&r) == XG_PARTY_OK);
    r.m2F8_ammoIds[1] = 0x49;
    CHECK(checkOf(&r) == XG_PARTY_BAD_AMMO);
    r.m2F8_ammoIds[1] = 0x32;
    CHECK(checkOf(&r) == XG_PARTY_OK);
    r.m2F8_ammoIds[1] = 0x31;
    CHECK(checkOf(&r) == XG_PARTY_BAD_AMMO);
    r = good;
    r.m328_ammoCounts[1] = 100;
    CHECK(checkOf(&r) == XG_PARTY_BAD_AMMO);
    r.m328_ammoCounts[1] = 0;
    CHECK(checkOf(&r) == XG_PARTY_BAD_AMMO);
    r = good;
    r.m2F8_ammoIds[1] = 0x35; /* a repeat */
    CHECK(checkOf(&r) == XG_PARTY_BAD_AMMO);
    r = good;
    r.m2F8_ammoIds[3] = 0x40; /* a gap */
    r.m328_ammoCounts[3] = 1;
    CHECK(checkOf(&r) == XG_PARTY_BAD_AMMO);
    /* the ammo-count table: 0-100 */
    r = good;
    r.m358_ammoTable[0x5F] = 100;
    CHECK(checkOf(&r) == XG_PARTY_OK);
    r.m358_ammoTable[0x5F] = 101;
    CHECK(checkOf(&r) == XG_PARTY_BAD_AMMO_TABLE);
    r.m358_ammoTable[0x5F] = 0xFF;
    CHECK(checkOf(&r) == XG_PARTY_BAD_AMMO_TABLE);
    /* the reason names the member's place */
    r = good;
    r.m1FC_abilities[2][offsetof(GameStateSize20, m17_energyPerTurn)] = 9;
    CHECK(xgPartyCheck(&r, codes, &why) == XG_PARTY_BAD_AP && why.member == 2 && why.text[0] != '\0');
}

/* ---- by hand: the saves of real card images (read only) --------------- */

static int show(int argc, char** argv) {
    const char* codesFile = NULL;
    int at = 1;
    if (argc > 2 && !strcmp(argv[1], "--codes")) {
        codesFile = argv[2];
        at = 3;
    }
    int haveCodes = codesFile != NULL && cardLoadFile(codesFile, codes, sizeof(codes));
    if (codesFile != NULL && !haveCodes) {
        printf("card_savestest: %s is not a %d-byte code table\n", codesFile, XG_PARTY_CODE_TABLE);
        return 1;
    }
    for (int c = 0; c < 2; c++) {
        cards[c].present = at + c < argc && cardLoadFile(argv[at + c], cards[c].data, CARD_SIZE);
        if (at + c < argc && !cards[c].present) printf("card %d: %s could not be read\n", c + 1, argv[at + c]);
    }
    CardGameSave list[30];
    int all = cardGameSaves(list, 30, 0);
    int n = cardGameSaves(list, 30, cardGameRegion());
    printf("%d save(s) of this region ('%c'), %d of both\n", n, cardGameRegion(), all);
    for (int i = 0; i < n; i++) {
        const CardGameSave* s = &list[i];
        unsigned t = s->playTime / 60;
        printf("card %d block %2d  No.%02d %-20s story %3d  disc %d  %u:%02u:%02u  id %s\n", s->card + 1, s->block,
               s->number, s->location, s->progress, s->disc, t / 3600, t / 60 % 60, t % 60, s->id ? "yes" : "none");
        printf("   ");
        for (int c = 0; c < CARD_SAVE_MEMBERS; c++) {
            if (s->joined & 1 << c) {
                printf(" %s %d (HP %d/%d)", names[c], s->members[c].level, s->members[c].hp, s->members[c].maxHp);
            }
        }
        printf("\n");
        if (haveCodes) {
            XgPartyRecord r;
            XgPartyWhy why;
            int reason = xgPartyPack(&r, cardGameSaveBlock(s), s->party, codes, &why);
            printf("    party %d,%d,%d packed: %s%s\n", s->party[0], s->party[1], s->party[2],
                   reason == XG_PARTY_OK ? "ok" : "refused, ", why.text);
            for (int k = 0; reason == XG_PARTY_OK && k < r.m3_count; k++) {
                printf("      %s:", names[r.m4_members[k]]);
                for (int j = 0; j < XG_PARTY_NAME && r.m25C_names[k][j]; j++) printf(" %02x", r.m25C_names[k][j]);
                printf("\n");
            }
            printf("    each joined member alone:");
            for (int c = 0; c < CARD_SAVE_MEMBERS; c++) {
                int alone[3] = {c, 255, 255};
                if (!(s->joined & 1 << c)) continue;
                reason = xgPartyPack(&r, cardGameSaveBlock(s), alone, codes, &why);
                printf(" %s %s", names[c], reason == XG_PARTY_OK ? "ok" : why.text);
            }
            printf("\n");
        }
    }
    return 0;
}

/* Single saves (card/mcs.c): a save exported to .mcs imports back the same;
 * a file larger than any single save is refused, read no further than that
 * (xg-89ft.38: import once read a file of any size). The file is written to
 * the current directory. */
static void testMcs(void) {
    static uint8_t card[CARD_SIZE], copy[CARD_SIZE], save[CARD_BLOCK];
    static const char* const path = "card_savestest.mcs";
    char err[1200];
    /* Another game's name: this tests the .mcs container alone (savechecktest covers what a Xenogears save must
     * hold to be imported). */
    baseSave(save);
    save[0] = 'S';
    save[1] = 'C';
    cardFormatImage(card);
    int block = cardCreateFile(card, "BASLUS-00999MCS", 1, NULL);
    CHECK(block != 0);
    memcpy(card + block * CARD_BLOCK, save, CARD_BLOCK);
    CHECK(cardExportSave(card, "BASLUS-00999MCS", path, err, sizeof(err)) == 1);
    cardFormatImage(copy);
    CHECK(cardImportSave(copy, path, 0, err, sizeof(err)) == 1);
    int at = cardFindFile(copy, "BASLUS-00999MCS");
    CHECK(at != 0 && memcmp(copy + at * CARD_BLOCK, save, CARD_BLOCK) == 0);
    CHECK(cardImportSave(copy, path, 0, err, sizeof(err)) == -1); /* already there */
    /* A name holding '?' or '*' is refused before the card changes: cardFindFile
     * reads it as a pattern, so it would replace BASLUS-00999MCS (xg-cvnsx). */
    {
        static uint8_t mcs[CARD_FRAME + CARD_BLOCK];
        static const char* const wild = "card_savestest-wild.mcs";
        static const char* const names[] = {"BASLUS-00999*", "BASLUS-00999MC?"};
        FILE* in = fopen(path, "rb");
        CHECK(in != NULL && fread(mcs, 1, sizeof(mcs), in) == sizeof(mcs));
        if (in != NULL) fclose(in);
        for (int n = 0; n < 2; n++) {
            memset(mcs + 0x0A, 0, CARD_NAME_MAX);
            memcpy(mcs + 0x0A, names[n], strlen(names[n]));
            uint8_t x = 0;
            for (int i = 0; i < 0x7F; i++) x ^= mcs[i];
            mcs[0x7F] = x; /* the frame's checksum */
            FILE* out = fopen(wild, "wb");
            CHECK(out != NULL && fwrite(mcs, 1, sizeof(mcs), out) == sizeof(mcs));
            CHECK(out != NULL && fclose(out) == 0);
            for (int replace = 0; replace < 2; replace++) {
                memcpy(card, copy, CARD_SIZE);
                CHECK(cardImportSave(copy, wild, replace, err, sizeof(err)) == 0 && err[0] != '\0');
                CHECK(memcmp(card, copy, CARD_SIZE) == 0); /* the card untouched */
                CHECK(cardFindFile(copy, "BASLUS-00999MCS") == at);
            }
        }
        remove(wild);
    }
    size_t size;
    uint8_t* bytes = cardReadSaveFile(path, &size);
    CHECK(bytes != NULL && size == CARD_FRAME + CARD_BLOCK && memcmp(bytes + CARD_FRAME, save, CARD_BLOCK) == 0);
    CHECK(cardImportSaveBytes(copy, path, bytes, size, 0, err, sizeof(err)) == -1);
    FILE* f = fopen(path, "ab");
    static const uint8_t more[CARD_BLOCK];
    for (int i = 0; f != NULL && i < 128; i++) fwrite(more, 1, sizeof(more), f); /* 1 MB more */
    CHECK(f != NULL && fclose(f) == 0);
    memcpy(card, copy, CARD_SIZE);
    CHECK(cardImportSave(copy, path, 1, err, sizeof(err)) == 0 && strstr(err, "not a single save") != NULL);
    CHECK(memcmp(card, copy, CARD_SIZE) == 0); /* the card untouched */
    /* The bytes read before the append still import. The path is for messages only. */
    copy[at * CARD_BLOCK + 2] ^= 1;
    CHECK(cardImportSaveBytes(copy, path, bytes, size, 1, err, sizeof(err)) == 1);
    CHECK(memcmp(card, copy, CARD_SIZE) == 0);
    free(bytes);
    CHECK(cardImportSave(copy, "card_savestest-none.mcs", 1, err, sizeof(err)) == 0);
    remove(path);
}

/* A lead byte whose second byte is the title's 00h terminator is '?' and ends
 * the title: what follows in the 64-byte field is not listed (xg-krn92). */
static const char* listedTitle(uint8_t* card, const uint8_t* bytes, size_t n) {
    static CardSave saves[CARD_BLOCKS];
    cardFormatImage(card);
    int block = cardCreateFile(card, "BASLUS-00999TITLE", 1, NULL);
    CHECK(block != 0);
    uint8_t* title = card + block * CARD_BLOCK + 4;
    memset(title, 0, 64 + 4);
    memcpy(title, bytes, n);
    CHECK(cardListSaves(card, saves, CARD_BLOCKS) == 1 && saves[0].block == block);
    return saves[0].title;
}

static void testTitleTerminator(void) {
    static uint8_t card[CARD_SIZE];
    static const uint8_t pair[] = {0x82, 0x60, 0x82, 0x00, 'X', 'Y', 0x00};
    static const uint8_t punct[] = {'A', 0x81, 0x00, 'B', 0x00};
    CHECK(!strcmp(listedTitle(card, pair, sizeof(pair)), "A?"));
    CHECK(!strcmp(listedTitle(card, punct, sizeof(punct)), "A?"));
    /* The lead byte at offset 63, the field's last: the title ends there, the
     * byte after the field is not its second byte. */
    uint8_t last[65];
    char want[65];
    memset(last, 'A', 63);
    last[63] = 0x82;
    last[64] = 0x60;
    memset(want, 'A', 63);
    want[63] = '?';
    want[64] = '\0';
    CHECK(!strcmp(listedTitle(card, last, sizeof(last)), want));
}

/* Only 81h-9Fh and E0h-FCh lead a pair. Every other byte that is not printable
 * ASCII is one '?' by itself: the character after it is kept, and no control
 * byte is listed (xg-yabs7). */
static void testTitleSingleBytes(void) {
    static uint8_t card[CARD_SIZE];
    static const uint8_t kana[] = {0xB1, 'A', 'B', 'C', 0x00};
    static const uint8_t escape[] = {'A', 0x1B, '[', 'B', 0x00};
    static const uint8_t ascii[] = {' ', '!', '}', '~', 0x00};
    CHECK(!strcmp(listedTitle(card, kana, sizeof(kana)), "?ABC"));
    CHECK(!strcmp(listedTitle(card, escape, sizeof(escape)), "A?[B"));
    CHECK(!strcmp(listedTitle(card, ascii, sizeof(ascii)), " !}~"));
    /* right before the terminator: the title still ends there */
    static const uint8_t end[] = {'A', 0xB1, 0x00, 'X', 'Y', 0x00};
    static const uint8_t endTwo[] = {'A', 0xB1, 0xB2, 0x00, 'X', 'Y', 0x00};
    CHECK(!strcmp(listedTitle(card, end, sizeof(end)), "A?"));
    CHECK(!strcmp(listedTitle(card, endTwo, sizeof(endTwo)), "A??"));
    /* the edges: the byte, then two letters */
    static const struct {
        uint8_t byte;
        const char* want;
    } edges[] = {{0x01, "?BC"}, {0x0A, "?BC"}, {0x1F, "?BC"}, {0x7F, "?BC"}, {0x80, "?BC"}, {0x81, "?C"},
                 {0x9F, "?C"},  {0xA0, "?BC"}, {0xA1, "?BC"}, {0xDF, "?BC"}, {0xE0, "?C"},  {0xFC, "?C"},
                 {0xFD, "?BC"}, {0xFE, "?BC"}, {0xFF, "?BC"}};
    for (size_t i = 0; i < sizeof(edges) / sizeof(edges[0]); i++) {
        const uint8_t bytes[] = {edges[i].byte, 'B', 'C', 0x00};
        int same = !strcmp(listedTitle(card, bytes, sizeof(bytes)), edges[i].want);
        CHECK(same);
        if (!same) printf("  title byte %02Xh, 'B', 'C': not \"%s\"\n", edges[i].byte, edges[i].want);
    }
}

/* "No." and up to six digits is the save's number. A longer run is none: the
 * number is 0 and the location the whole title (xg-yabs7). cards[] is put back
 * as it was. */
static void testSaveNumber(void) {
    static const struct {
        const char* title;
        int number;
        const char* location;
    } cases[] = {{"XENOGEARS/No.12 Into Solaris", 12, "Into Solaris"},
                 {"XENOGEARS/No.123456 X", 123456, "X"},
                 {"XENOGEARS/No.1234567 X", 0, "XENOGEARS/No.1234567 X"},
                 {"XENOGEARS/No.1234567 X  ", 0, "XENOGEARS/No.1234567 X"}, /* trailing spaces go here too */
                 {"XENOGEARS/No.99999999999 X", 0, "XENOGEARS/No.99999999999 X"}};
    static Card before[2];
    static uint8_t save[CARD_BLOCK];
    char name[32];
    memcpy(before, cards, sizeof(before));
    baseSave(save);
    snprintf(name, sizeof(name), "%s0", cardGameRegion() == 'J' ? "BISLPS-01160" : "BASLUS-00664");
    cards[0].present = 1;
    cards[1].present = 0;
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CardGameSave list[2];
        cardFormatImage(cards[0].data);
        CHECK(addSave(0, name, cases[i].title, save) == 1);
        int n = cardGameSaves(list, 2, cardGameRegion());
        CHECK(n == 1);
        if (n != 1) continue;
        CHECK(!strcmp(list[0].title, cases[i].title));
        int same = list[0].number == cases[i].number && !strcmp(list[0].location, cases[i].location);
        CHECK(same);
        if (!same) printf("  \"%s\": number %d, \"%s\"\n", cases[i].title, list[0].number, list[0].location);
    }
    memcpy(cards, before, sizeof(before));
}

/* ---- single saves, more files (xg-4ib56): built here, another game's
 * names, written to the current directory as card_savestest*. ---------- */

#define MCS_MAX (CARD_FRAME + 4 * CARD_BLOCK)
static uint8_t mcsFile[MCS_MAX];

/* Block i of a save tagged tag: 'SC', then bytes of its own. */
static void patternBlock(uint8_t* b, int tag, int i) {
    for (int k = 0; k < CARD_BLOCK; k++) b[k] = (uint8_t)(tag * 37 + i * 101 + k * 7 + (k >> 8));
    if (i == 0) {
        b[0] = 'S';
        b[1] = 'C';
    }
}

static int writeBytes(const char* path, const uint8_t* data, size_t size) {
    FILE* f = fopen(path, "wb");
    int ok = f != NULL && fwrite(data, 1, size, f) == size;
    if (f != NULL) ok &= fclose(f) == 0;
    CHECK(ok);
    return ok;
}

/* An .mcs of nblocks pattern blocks whose frame names name and says
 * sizeBlocks blocks; the file's size in *size. */
static void makeMcs(const char* name, int nblocks, int sizeBlocks, int tag, size_t* size) {
    memset(mcsFile, 0, CARD_FRAME);
    mcsFile[0] = 0x51; /* in use, first block (import reads only the name and size) */
    uint32_t bytes = (uint32_t)sizeBlocks * CARD_BLOCK;
    mcsFile[4] = (uint8_t)bytes;
    mcsFile[5] = (uint8_t)(bytes >> 8);
    mcsFile[6] = (uint8_t)(bytes >> 16);
    strncpy((char*)mcsFile + 0x0A, name, CARD_NAME_MAX);
    cardSetFrameChecksum(mcsFile);
    for (int i = 0; i < nblocks; i++) patternBlock(mcsFile + CARD_FRAME + (size_t)i * CARD_BLOCK, tag, i);
    *size = CARD_FRAME + (size_t)nblocks * CARD_BLOCK;
}

/* The save name on data holds nblocks pattern blocks tagged tag, in chain order. */
static int holdsPattern(const uint8_t* data, const char* name, int nblocks, int tag) {
    static uint8_t want[CARD_BLOCK];
    int first = cardFindFile(data, name);
    int chain[CARD_BLOCKS];
    if (first == 0 || cardFileBlocks(data, first, chain, CARD_BLOCKS) != nblocks) return 0;
    for (int i = 0; i < nblocks; i++) {
        patternBlock(want, tag, i);
        if (memcmp(data + chain[i] * CARD_BLOCK, want, CARD_BLOCK) != 0) return 0;
    }
    return 1;
}

/* Import refused with 0 (a message containing what), the card untouched. */
static void refused(const uint8_t* card, const char* path, int replace, const char* what) {
    static uint8_t copy[CARD_SIZE];
    char err[1200] = "";
    memcpy(copy, card, CARD_SIZE);
    int r = cardImportSave(copy, path, replace, err, sizeof(err));
    CHECK(r == 0);
    CHECK(strstr(err, what) != NULL);
    CHECK(memcmp(copy, card, CARD_SIZE) == 0);
    if (r != 0 || strstr(err, what) == NULL) printf("  %s: %d, \"%s\"\n", path, r, err);
}

/* One-block saves named BASLUS-00999F00.. until free blocks are left. */
static void fillCard(uint8_t* card, int free) {
    static uint8_t block[CARD_BLOCK];
    char name[CARD_NAME_MAX + 1];
    for (int k = 0; cardFreeBlocks(card) > free; k++) {
        snprintf(name, sizeof(name), "BASLUS-00999F%02d", k);
        int at = cardCreateFile(card, name, 1, NULL);
        CHECK(at != 0);
        if (at == 0) return;
        patternBlock(block, 100 + k, 0);
        memcpy(card + at * CARD_BLOCK, block, CARD_BLOCK);
    }
}

/* A 3-block save whose chain runs 2 -> 5 -> 4 exports in chain order and
 * imports back byte for byte, again in chain order, into a card whose free
 * blocks are not contiguous either (mcs.c export and import loops). */
static void testMcsMultiBlock(void) {
    static uint8_t card[CARD_SIZE], copy[CARD_SIZE], want[CARD_BLOCK];
    static const char* const path = "card_savestest-multi.mcs";
    static const char* const name = "BASLUS-00999MULTI";
    char err[1200];
    cardFormatImage(card);
    CHECK(cardCreateFile(card, "BASLUS-00999PADA", 1, NULL) == 1);
    CHECK(cardCreateFile(card, "BASLUS-00999PADB", 1, NULL) == 2);
    CHECK(cardCreateFile(card, "BASLUS-00999PADC", 1, NULL) == 3);
    cardDeleteFile(card, 2, NULL);
    CHECK(cardCreateFile(card, name, 3, NULL) == 2); /* blocks 2, 4, 5 */
    /* relink as 2 -> 5 -> 4: block 5 the middle one, block 4 the last */
    uint8_t f4[CARD_FRAME];
    memcpy(f4, card + 4 * CARD_FRAME, CARD_FRAME);
    memcpy(card + 4 * CARD_FRAME, card + 5 * CARD_FRAME, CARD_FRAME);
    memcpy(card + 5 * CARD_FRAME, f4, CARD_FRAME);
    card[2 * CARD_FRAME + 8] = 5 - 1;
    card[5 * CARD_FRAME + 8] = 4 - 1;
    card[5 * CARD_FRAME + 9] = 0;
    for (int b = 2; b <= 5; b++) cardSetFrameChecksum(card + b * CARD_FRAME);
    int chain[CARD_BLOCKS];
    CHECK(cardFileBlocks(card, 2, chain, CARD_BLOCKS) == 3 && chain[0] == 2 && chain[1] == 5 && chain[2] == 4);
    for (int i = 0; i < 3; i++) patternBlock(card + chain[i] * CARD_BLOCK, 1, i);
    CHECK(holdsPattern(card, name, 3, 1));

    CHECK(cardExportSave(card, name, path, err, sizeof(err)) == 1);
    static uint8_t file[MCS_MAX + 1];
    FILE* f = fopen(path, "rb");
    size_t n = f != NULL ? fread(file, 1, sizeof(file), f) : 0;
    if (f != NULL) fclose(f);
    CHECK(n == CARD_FRAME + 3 * CARD_BLOCK);
    CHECK(memcmp(file, card + 2 * CARD_FRAME, CARD_FRAME) == 0); /* the first block's frame */
    for (int i = 0; i < 3; i++) {
        patternBlock(want, 1, i);
        CHECK(memcmp(file + CARD_FRAME + i * CARD_BLOCK, want, CARD_BLOCK) == 0);
    }

    /* into a card whose free blocks are 1, 3, 4, ... */
    cardFormatImage(copy);
    CHECK(cardCreateFile(copy, "BASLUS-00999PADA", 1, NULL) == 1);
    CHECK(cardCreateFile(copy, "BASLUS-00999PADB", 1, NULL) == 2);
    cardDeleteFile(copy, 1, NULL);
    int freeBefore = cardFreeBlocks(copy);
    CHECK(cardImportSave(copy, path, 0, err, sizeof(err)) == 1);
    CHECK(cardFindFile(copy, name) == 1);
    CHECK(cardFileBlocks(copy, 1, chain, CARD_BLOCKS) == 3 && chain[0] == 1 && chain[1] == 3 && chain[2] == 4);
    CHECK(holdsPattern(copy, name, 3, 1));
    CHECK(cardFreeBlocks(copy) == freeBefore - 3);
    CHECK(cardFindFile(copy, "BASLUS-00999PADB") == 2); /* the other save stays */
    remove(path);
}

/* The 54-byte header format: 21 bytes of name, 33 of title, the blocks. */
static void testMcs54(void) {
    static uint8_t card[CARD_SIZE];
    static const char* const path = "card_savestest-54.mcs";
    static uint8_t file[54 + 2 * CARD_BLOCK];
    char err[1200];
    memset(file, 0, 54);
    strcpy((char*)file, "BASLUS-00999HDR54");
    strcpy((char*)file + 21, "a title");
    for (int i = 0; i < 2; i++) patternBlock(file + 54 + i * CARD_BLOCK, 2, i);
    cardFormatImage(card);
    writeBytes(path, file, sizeof(file));
    CHECK(cardImportSave(card, path, 0, err, sizeof(err)) == 1);
    CHECK(holdsPattern(card, "BASLUS-00999HDR54", 2, 2));
    CHECK(cardFreeBlocks(card) == CARD_BLOCKS - 1 - 2);
    /* one block */
    strcpy((char*)file, "BASLUS-00999HDR1");
    writeBytes(path, file, 54 + CARD_BLOCK);
    CHECK(cardImportSave(card, path, 0, err, sizeof(err)) == 1);
    CHECK(holdsPattern(card, "BASLUS-00999HDR1", 1, 2));
    /* the header alone, a cut block, an empty name, blocks not starting 'SC' */
    cardFormatImage(card);
    writeBytes(path, file, 54);
    refused(card, path, 0, "not a single save");
    writeBytes(path, file, 54 + CARD_BLOCK + 100);
    refused(card, path, 0, "not a single save");
    file[0] = 0;
    writeBytes(path, file, 54 + CARD_BLOCK);
    refused(card, path, 0, "not a single save");
    strcpy((char*)file, "BASLUS-00999HDR1");
    file[54] = 'X';
    writeBytes(path, file, 54 + CARD_BLOCK);
    refused(card, path, 0, "not a single save");
    remove(path);
}

/* Files that are no single save: too short, cut mid-block, a frame alone,
 * a frame size that disagrees with the file, an empty name, no 'SC'. Each
 * leaves the card as it was. */
static void testMcsMalformed(void) {
    static uint8_t card[CARD_SIZE];
    static const char* const path = "card_savestest-bad.mcs";
    size_t size;
    cardFormatImage(card);
    CHECK(cardCreateFile(card, "BASLUS-00999PADA", 1, NULL) == 1); /* something on it */
    makeMcs("BASLUS-00999BAD", 2, 2, 3, &size);
    writeBytes(path, mcsFile, 0); /* empty */
    refused(card, path, 0, "not a single save");
    writeBytes(path, mcsFile, 100); /* shorter than a frame */
    refused(card, path, 0, "not a single save");
    writeBytes(path, mcsFile, CARD_FRAME - 1);
    refused(card, path, 0, "not a single save");
    writeBytes(path, mcsFile, CARD_FRAME); /* the frame alone */
    refused(card, path, 0, "not a single save");
    writeBytes(path, mcsFile, CARD_FRAME + CARD_BLOCK + CARD_BLOCK / 2); /* cut in the second block */
    refused(card, path, 0, "not a single save");
    writeBytes(path, mcsFile, CARD_FRAME + 1); /* cut in the first */
    refused(card, path, 0, "not a single save");
    writeBytes(path, mcsFile, size - 1); /* one byte short */
    refused(card, path, 0, "not a single save");
    /* the frame's size disagrees with the file's */
    makeMcs("BASLUS-00999BAD", 2, 1, 3, &size);
    writeBytes(path, mcsFile, size);
    refused(card, path, 0, "not a single save");
    makeMcs("BASLUS-00999BAD", 2, 3, 3, &size);
    writeBytes(path, mcsFile, size);
    refused(card, path, 0, "not a single save");
    makeMcs("BASLUS-00999BAD", 1, 0, 3, &size);
    writeBytes(path, mcsFile, size);
    refused(card, path, 0, "not a single save");
    /* an empty name */
    makeMcs("", 1, 1, 3, &size);
    writeBytes(path, mcsFile, size);
    refused(card, path, 0, "not a single save");
    /* the first block not starting 'SC' (either byte) */
    makeMcs("BASLUS-00999BAD", 1, 1, 3, &size);
    mcsFile[CARD_FRAME] = 'X';
    writeBytes(path, mcsFile, size);
    refused(card, path, 1, "not a single save");
    makeMcs("BASLUS-00999BAD", 1, 1, 3, &size);
    mcsFile[CARD_FRAME + 1] = 'X';
    writeBytes(path, mcsFile, size);
    refused(card, path, 1, "not a single save");
    /* the same file whole imports: the refusals above were the damage */
    makeMcs("BASLUS-00999BAD", 2, 2, 3, &size);
    writeBytes(path, mcsFile, size);
    char err[1200];
    CHECK(cardImportSave(card, path, 0, err, sizeof(err)) == 1);
    CHECK(holdsPattern(card, "BASLUS-00999BAD", 2, 3));
    remove(path);
}

/* Room: too little leaves the card as it was; a replace counts the old
 * save's blocks, so a 2-block save replaces itself on a full card. */
static void testMcsRoom(void) {
    static uint8_t card[CARD_SIZE], before[CARD_SIZE];
    static const char* const path = "card_savestest-room.mcs";
    static const char* const name = "BASLUS-00999TWO";
    char err[1200];
    size_t size;
    /* 1 free block, a 2-block save */
    cardFormatImage(card);
    fillCard(card, 1);
    CHECK(cardFreeBlocks(card) == 1);
    makeMcs("BASLUS-00999NEW", 2, 2, 4, &size);
    writeBytes(path, mcsFile, size);
    refused(card, path, 0, "needs 2");
    refused(card, path, 1, "needs 2");

    /* a 2-block save and 13 others: no block free */
    cardFormatImage(card);
    int first = cardCreateFile(card, name, 2, NULL);
    CHECK(first == 1);
    for (int i = 0; i < 2; i++) patternBlock(card + (1 + i) * CARD_BLOCK, 5, i);
    fillCard(card, 0);
    CHECK(cardFreeBlocks(card) == 0);
    CHECK(holdsPattern(card, name, 2, 5));
    makeMcs(name, 2, 2, 6, &size);
    writeBytes(path, mcsFile, size);
    memcpy(before, card, CARD_SIZE);
    CHECK(cardImportSave(card, path, 0, err, sizeof(err)) == -1); /* there, no replace */
    CHECK(memcmp(before, card, CARD_SIZE) == 0);
    CHECK(cardImportSave(card, path, 1, err, sizeof(err)) == 1);
    CHECK(holdsPattern(card, name, 2, 6));
    CHECK(cardFreeBlocks(card) == 0);
    CardSave saves[CARD_BLOCKS];
    CHECK(cardListSaves(card, saves, CARD_BLOCKS) == 14); /* the others stay */
    for (int k = 0; k < 13; k++) {
        char other[CARD_NAME_MAX + 1];
        snprintf(other, sizeof(other), "BASLUS-00999F%02d", k);
        static uint8_t want[CARD_BLOCK];
        int at = cardFindFile(card, other);
        patternBlock(want, 100 + k, 0);
        CHECK(at != 0 && memcmp(card + at * CARD_BLOCK, want, CARD_BLOCK) == 0);
    }
    /* a 3-block save of that name: the old save's 2 are not enough, and it stays */
    makeMcs(name, 3, 3, 7, &size);
    writeBytes(path, mcsFile, size);
    refused(card, path, 1, "2 free blocks, BASLUS-00999TWO needs 3");
    CHECK(holdsPattern(card, name, 2, 6));
    /* a 1-block save of that name fits in the old one's place */
    makeMcs(name, 1, 1, 8, &size);
    writeBytes(path, mcsFile, size);
    CHECK(cardImportSave(card, path, 1, err, sizeof(err)) == 1);
    CHECK(holdsPattern(card, name, 1, 8));
    CHECK(cardFreeBlocks(card) == 1);
    remove(path);
}

/* Block b's next link to block to (the frame keeps a valid checksum). */
static void linkTo(uint8_t* card, int b, int to) {
    int next = to - 1;
    card[b * CARD_FRAME + 8] = (uint8_t)next;
    card[b * CARD_FRAME + 9] = (uint8_t)(next >> 8);
    cardSetFrameChecksum(card + b * CARD_FRAME);
}

/* A replace whose old save's chain is not its own is refused, the card
 * unchanged (xg-ynfde): a chain into a free frame would count that block
 * twice and leave the old save deleted when the new one does not fit; one
 * into another save's block would delete that save and overwrite its block;
 * a broken chain is refused as export refuses it. */
static void testMcsReplaceDamaged(void) {
    static uint8_t card[CARD_SIZE], before[CARD_SIZE];
    static const char* const path = "card_savestest-damaged.mcs";
    static const char* const name = "BASLUS-00999TWO";
    static const char* const damaged = "BASLUS-00999TWO on the card has a damaged block chain";
    char err[1200];
    size_t size;
    int chain[CARD_BLOCKS];

    /* (a) a one-block save at block 1 linked to block 15, a free frame: 1 free block + 2 looked like room for 3 */
    cardFormatImage(card);
    CHECK(cardCreateFile(card, name, 1, NULL) == 1);
    patternBlock(card + 1 * CARD_BLOCK, 5, 0);
    fillCard(card, 1);
    CHECK(cardFreeBlocks(card) == 1 && card[15 * CARD_FRAME] == DIR_FREE);
    linkTo(card, 1, 15);
    CHECK(cardFileBlocks(card, 1, chain, CARD_BLOCKS) == 2 && chain[1] == 15);
    makeMcs(name, 3, 3, 7, &size);
    writeBytes(path, mcsFile, size);
    refused(card, path, 1, damaged);

    /* (b) a one-block save at block 1 linked into BASLUS-00999F00's block, a 2-block replace */
    cardFormatImage(card);
    CHECK(cardCreateFile(card, name, 1, NULL) == 1);
    patternBlock(card + 1 * CARD_BLOCK, 5, 0);
    fillCard(card, 2);
    int f00 = cardFindFile(card, "BASLUS-00999F00");
    CHECK(f00 == 2 && holdsPattern(card, "BASLUS-00999F00", 1, 100));
    linkTo(card, 1, f00);
    CHECK(cardFileBlocks(card, 1, chain, CARD_BLOCKS) == 2 && chain[1] == f00);
    makeMcs(name, 2, 2, 7, &size);
    writeBytes(path, mcsFile, size);
    refused(card, path, 1, damaged);
    memcpy(before, card, CARD_SIZE);
    err[0] = '\0';
    CHECK(cardImportSave(card, path, 1, err, sizeof(err)) == 0);
    CHECK(memcmp(before, card, CARD_SIZE) == 0);
    CHECK(cardFindFile(card, "BASLUS-00999F00") == f00 && holdsPattern(card, "BASLUS-00999F00", 1, 100));

    /* (c) a 2-block save whose first block links to another 2-block save's last
     * block: first, then last, as an own chain reads, but the other save's too */
    cardFormatImage(card);
    CHECK(cardCreateFile(card, name, 2, NULL) == 1);              /* blocks 1, 2 */
    CHECK(cardCreateFile(card, "BASLUS-00999OTHER", 2, NULL) == 3); /* blocks 3, 4 */
    for (int i = 0; i < 2; i++) patternBlock(card + (3 + i) * CARD_BLOCK, 11, i);
    linkTo(card, 1, 4);
    CHECK(cardFileBlocks(card, 1, chain, CARD_BLOCKS) == 2 && chain[1] == 4 && card[4 * CARD_FRAME] == DIR_LAST);
    makeMcs(name, 2, 2, 7, &size);
    writeBytes(path, mcsFile, size);
    refused(card, path, 1, damaged);
    CHECK(holdsPattern(card, "BASLUS-00999OTHER", 2, 11));

    /* (d) a broken chain: the first block links past the directory */
    cardFormatImage(card);
    CHECK(cardCreateFile(card, name, 2, NULL) == 1);
    card[1 * CARD_FRAME + 8] = CARD_BLOCKS + 4;
    card[1 * CARD_FRAME + 9] = 0;
    cardSetFrameChecksum(card + 1 * CARD_FRAME);
    CHECK(cardFileBlocks(card, 1, chain, CARD_BLOCKS) < 0);
    makeMcs(name, 1, 1, 7, &size);
    writeBytes(path, mcsFile, size);
    refused(card, path, 1, damaged);
    remove(path);
}

/* No file at path. */
static int absent(const char* path) {
    FILE* f = fopen(path, "rb");
    if (f != NULL) fclose(f);
    return f == NULL;
}

/* Export refused with 0, a message in err, and nothing written to out. */
static void exportRefused(const uint8_t* card, const char* name, const char* out) {
    char err[1200];
    remove(out);
    err[0] = '\0';
    int r = cardExportSave(card, name, out, err, sizeof(err));
    CHECK(r == 0);
    CHECK(err[0] != '\0');
    CHECK(absent(out));
    if (r != 0 || err[0] == '\0' || !absent(out)) printf("  export %s to %s: %d, \"%s\"\n", name, out, r, err);
    remove(out);
}

/* cardExportSave's refusals (xg-beral): a name holding '?' or '*' that would
 * match a save, an output path not ending in .mcs or .MCS, and a save whose
 * block chain is broken each return 0, set err and write no file; a .MCS path
 * is accepted. */
static void testMcsExportRefused(void) {
    static uint8_t card[CARD_SIZE];
    static const char* const valid = "card_savestest-x.mcs";
    static const char* const upper = "card_savestest-up.MCS";
    char err[1200];
    cardFormatImage(card);
    int block = cardCreateFile(card, "BASLUS-00999MCS", 1, NULL);
    CHECK(block != 0);
    if (block != 0) patternBlock(card + block * CARD_BLOCK, 9, 0);
    CHECK(cardFindFile(card, "BASLUS-00999*") == block); /* the patterns do match the save */
    CHECK(cardFindFile(card, "BASLUS-00999MC?") == block);
    exportRefused(card, "BASLUS-00999*", valid);
    exportRefused(card, "BASLUS-00999MC?", valid);
    exportRefused(card, "BASLUS-00999MCS", "card_savestest-x.mcd");
    exportRefused(card, "BASLUS-00999MCS", "card_savestest-x");
    exportRefused(card, "BASLUS-00999MCS", "card_savestest-x.Mcs");
    exportRefused(card, "BASLUS-00999NONE", valid); /* no such save */

    /* a 2-block save whose first frame links past the directory's frames */
    int broken = cardCreateFile(card, "BASLUS-00999BROKEN", 2, NULL);
    CHECK(broken != 0);
    if (broken != 0) {
        int chain[CARD_BLOCKS];
        CHECK(cardFileBlocks(card, broken, chain, CARD_BLOCKS) == 2);
        card[broken * CARD_FRAME + 8] = CARD_BLOCKS + 4; /* next block: out of range */
        card[broken * CARD_FRAME + 9] = 0;
        cardSetFrameChecksum(card + broken * CARD_FRAME);
        CHECK(cardFindFile(card, "BASLUS-00999BROKEN") == broken);
        CHECK(cardFileBlocks(card, broken, chain, CARD_BLOCKS) < 0);
        exportRefused(card, "BASLUS-00999BROKEN", valid);
    }

    /* the good save still exports, to an upper-case .MCS */
    remove(upper);
    err[0] = '\0';
    CHECK(cardExportSave(card, "BASLUS-00999MCS", upper, err, sizeof(err)) == 1);
    CHECK(err[0] != '\0');
    CHECK(!absent(upper));
    remove(upper);
    remove(valid);
}

/* ---- the directory (card/fs.c) on cardFormatImage images (xg-csdkl) ---- */

static int dirState(const uint8_t* d, int b) { return d[b * CARD_FRAME]; }
static int dirNext(const uint8_t* d, int b) { return d[b * CARD_FRAME + 8] | d[b * CARD_FRAME + 9] << 8; }
static uint32_t dirSize(const uint8_t* d, int b) {
    const uint8_t* f = d + b * CARD_FRAME;
    return f[4] | f[5] << 8 | (uint32_t)f[6] << 16 | (uint32_t)f[7] << 24;
}
static void dirSetNext(uint8_t* d, int b, int next) {
    d[b * CARD_FRAME + 8] = (uint8_t)next;
    d[b * CARD_FRAME + 9] = (uint8_t)(next >> 8);
    cardSetFrameChecksum(d + b * CARD_FRAME);
}
/* Frame b of d equals frame b of e. */
static int sameFrame(const uint8_t* d, const uint8_t* e, int b) {
    return memcmp(d + b * CARD_FRAME, e + b * CARD_FRAME, CARD_FRAME) == 0;
}
static void fillInts(int* a, int n, int v) {
    for (int i = 0; i < n; i++) a[i] = v;
}

static void testFsNames(void) {
    /* the empty pattern lists every file */
    CHECK(cardNameMatch("", "BASLUS-00664SAVE"));
    CHECK(cardNameMatch("", ""));
    /* '*' takes the rest of the name, also an empty rest */
    CHECK(cardNameMatch("*", "BASLUS-00664"));
    CHECK(cardNameMatch("BASLUS*", "BASLUS-00664SAVE"));
    CHECK(cardNameMatch("BASLUS*", "BASLUS"));
    CHECK(!cardNameMatch("BISLPS*", "BASLUS-00664SAVE"));
    CHECK(!cardNameMatch("BASLUS*", "BASL"));
    /* '?' takes one character; at the end of the name the match succeeds */
    CHECK(cardNameMatch("B?SLUS", "BASLUS"));
    CHECK(cardNameMatch("BASLUS-0066?", "BASLUS-00664"));
    CHECK(!cardNameMatch("B?SLPS", "BASLUS"));
    CHECK(!cardNameMatch("BASLUS-0066?", "BASLUS-006640")); /* one character, not the rest */
    CHECK(cardNameMatch("BASLUS?", "BASLUS"));
    CHECK(cardNameMatch("BASLUS?X", "BASLUS")); /* comparing stops there */
    CHECK(cardNameMatch("?", ""));
    /* exact names */
    CHECK(cardNameMatch("BASLUS-00664", "BASLUS-00664"));
    CHECK(!cardNameMatch("BASLUS-00665", "BASLUS-00664"));
    CHECK(!cardNameMatch("BASLUS-006640", "BASLUS-00664")); /* longer */
    CHECK(!cardNameMatch("BASLUS-0066", "BASLUS-00664")); /* shorter */
    CHECK(!cardNameMatch("basLUS-00664", "BASLUS-00664")); /* case counts */
}

static void testFsCreate(void) {
    static uint8_t card[CARD_SIZE], before[CARD_SIZE];
    static const char* const name = "BASLUS-00999FS3";
    int ch[CARD_BLOCKS], chain[CARD_BLOCKS];

    /* three blocks on an empty card: 1, 2, 3 */
    cardFormatImage(card);
    memcpy(before, card, CARD_SIZE);
    fillInts(ch, CARD_BLOCKS, -1);
    CHECK(cardCreateFile(card, name, 3, ch) == 1);
    CHECK(dirState(card, 1) == DIR_FIRST && dirState(card, 2) == DIR_MIDDLE && dirState(card, 3) == DIR_LAST);
    CHECK(dirNext(card, 1) == 2 - 1 && dirNext(card, 2) == 3 - 1 && dirNext(card, 3) == 0xFFFF);
    CHECK(dirSize(card, 1) == 3 * CARD_BLOCK);
    CHECK(dirSize(card, 2) == 0 && dirSize(card, 3) == 0); /* the first block only */
    CHECK(memcmp(card + CARD_FRAME + 0x0A, name, strlen(name) + 1) == 0);
    CHECK(card[2 * CARD_FRAME + 0x0A] == 0 && card[3 * CARD_FRAME + 0x0A] == 0);
    CHECK(ch[0] == 1 && ch[1] == 2 && ch[2] == 3 && ch[3] == -1);
    for (int i = 0; i < 3; i++) CHECK(ch[i] >= 1 && ch[i] < CARD_BLOCKS && cardFrameChecksumOk(card + ch[i] * CARD_FRAME));
    CHECK(sameFrame(card, before, 0));
    for (int b = 4; b < CARD_BLOCKS; b++) CHECK(sameFrame(card, before, b));
    CHECK(memcmp(card + CARD_BLOCK, before + CARD_BLOCK, CARD_SIZE - CARD_BLOCK) == 0); /* the directory only */
    CHECK(cardFindFile(card, name) == 1);
    CHECK(cardFreeBlocks(card) == CARD_BLOCKS - 1 - 3);
    CHECK(cardFileBlocks(card, 1, chain, CARD_BLOCKS) == 3 && chain[0] == 1 && chain[1] == 2 && chain[2] == 3);

    /* one block: a first block that is also the last */
    fillInts(ch, CARD_BLOCKS, -1);
    CHECK(cardCreateFile(card, "BASLUS-00999FS1", 1, ch) == 4);
    CHECK(dirState(card, 4) == DIR_FIRST && dirNext(card, 4) == 0xFFFF && dirSize(card, 4) == CARD_BLOCK);
    CHECK(ch[0] == 4 && ch[1] == -1 && cardFrameChecksumOk(card + 4 * CARD_FRAME));
    CHECK(cardFileBlocks(card, 4, chain, CARD_BLOCKS) == 1 && chain[0] == 4);

    /* the lowest free blocks, past the ones in use: 2 and 4 taken, 3 deleted (free again) */
    cardFormatImage(card);
    CHECK(cardCreateFile(card, "BASLUS-00999PADA", 1, NULL) == 1);
    CHECK(cardCreateFile(card, "BASLUS-00999PADB", 1, NULL) == 2);
    CHECK(cardCreateFile(card, "BASLUS-00999PADC", 1, NULL) == 3);
    CHECK(cardCreateFile(card, "BASLUS-00999PADD", 1, NULL) == 4);
    card[1 * CARD_FRAME] = DIR_FREE;
    cardSetFrameChecksum(card + 1 * CARD_FRAME);
    card[3 * CARD_FRAME] = DIR_DELETED_LAST;
    cardSetFrameChecksum(card + 3 * CARD_FRAME);
    memcpy(before, card, CARD_SIZE);
    fillInts(ch, CARD_BLOCKS, -1);
    CHECK(cardCreateFile(card, name, 3, ch) == 1); /* blocks 1, 3, 5 */
    CHECK(ch[0] == 1 && ch[1] == 3 && ch[2] == 5 && ch[3] == -1);
    CHECK(dirState(card, 1) == DIR_FIRST && dirState(card, 3) == DIR_MIDDLE && dirState(card, 5) == DIR_LAST);
    CHECK(dirNext(card, 1) == 3 - 1 && dirNext(card, 3) == 5 - 1 && dirNext(card, 5) == 0xFFFF);
    CHECK(dirSize(card, 1) == 3 * CARD_BLOCK && memcmp(card + CARD_FRAME + 0x0A, name, strlen(name) + 1) == 0);
    for (int i = 0; i < 3; i++) CHECK(cardFrameChecksumOk(card + ch[i] * CARD_FRAME));
    CHECK(sameFrame(card, before, 2) && sameFrame(card, before, 4)); /* the files in use untouched */
    CHECK(cardFindFile(card, "BASLUS-00999PADB") == 2 && cardFindFile(card, "BASLUS-00999PADD") == 4);
    CHECK(cardFileBlocks(card, 1, chain, CARD_BLOCKS) == 3 && chain[0] == 1 && chain[1] == 3 && chain[2] == 5);

    /* refusals leave the card and changedFrames as they were */
    memcpy(before, card, CARD_SIZE);
    fillInts(ch, CARD_BLOCKS, -1);
    CHECK(cardCreateFile(card, "BASLUS-00999NONE", 0, ch) == 0);
    CHECK(cardCreateFile(card, "BASLUS-00999NONE", -1, ch) == 0);
    CHECK(cardCreateFile(card, "BASLUS-00999NONE", cardFreeBlocks(card) + 1, ch) == 0);
    CHECK(memcmp(card, before, CARD_SIZE) == 0 && ch[0] == -1);

    /* every block: 15 fit, a 16th does not */
    cardFormatImage(card);
    CHECK(cardCreateFile(card, "BASLUS-00999ALL", CARD_BLOCKS, NULL) == 0);
    fillInts(ch, CARD_BLOCKS, -1);
    CHECK(cardCreateFile(card, "BASLUS-00999ALL", CARD_BLOCKS - 1, ch) == 1);
    CHECK(ch[CARD_BLOCKS - 2] == CARD_BLOCKS - 1 && ch[CARD_BLOCKS - 1] == -1);
    CHECK(cardFileBlocks(card, 1, chain, CARD_BLOCKS) == CARD_BLOCKS - 1 && chain[CARD_BLOCKS - 2] == CARD_BLOCKS - 1);
    CHECK(dirSize(card, 1) == (CARD_BLOCKS - 1) * CARD_BLOCK && cardFreeBlocks(card) == 0);
    for (int b = 1; b < CARD_BLOCKS; b++) CHECK(cardFrameChecksumOk(card + b * CARD_FRAME));
    memcpy(before, card, CARD_SIZE);
    CHECK(cardCreateFile(card, "BASLUS-00999MORE", 1, NULL) == 0);
    CHECK(memcmp(card, before, CARD_SIZE) == 0);
}

static void testFsChains(void) {
    static uint8_t card[CARD_SIZE];
    int chain[CARD_BLOCKS];
    cardFormatImage(card);
    CHECK(cardCreateFile(card, "BASLUS-00999CHAIN", 3, NULL) == 1);
    CHECK(cardFileBlocks(card, 1, chain, CARD_BLOCKS) == 3);
    CHECK(cardFileBlocks(card, 2, chain, CARD_BLOCKS) == 2 && chain[0] == 2 && chain[1] == 3); /* from the middle */
    CHECK(cardFileBlocks(card, 0, chain, CARD_BLOCKS) == -1); /* block 0 is the directory */
    CHECK(cardFileBlocks(card, CARD_BLOCKS, chain, CARD_BLOCKS) == -1);
    /* a next out of range */
    dirSetNext(card, 2, CARD_BLOCKS - 1); /* block 16 */
    CHECK(cardFileBlocks(card, 1, chain, CARD_BLOCKS) == -1);
    dirSetNext(card, 2, 0x20);
    CHECK(cardFileBlocks(card, 1, chain, CARD_BLOCKS) == -1);
    dirSetNext(card, 2, 0xFFFE); /* block FFFFh, one short of the end mark */
    CHECK(cardFileBlocks(card, 1, chain, CARD_BLOCKS) == -1);
    /* a loop: 1 -> 2 -> 3 -> 1, and a block naming itself */
    dirSetNext(card, 2, 3 - 1);
    dirSetNext(card, 3, 1 - 1);
    CHECK(cardFileBlocks(card, 1, chain, CARD_BLOCKS) == -1);
    dirSetNext(card, 1, 1 - 1);
    CHECK(cardFileBlocks(card, 1, chain, CARD_BLOCKS) == -1);
    /* mended, it reads again */
    dirSetNext(card, 1, 2 - 1);
    dirSetNext(card, 3, 0xFFFF);
    CHECK(cardFileBlocks(card, 1, chain, CARD_BLOCKS) == 3 && chain[2] == 3);
}

static void testFsDelete(void) {
    static uint8_t card[CARD_SIZE], before[CARD_SIZE];
    static const char* const name = "BASLUS-00999DEL";
    int ch[CARD_BLOCKS];
    cardFormatImage(card);
    CHECK(cardCreateFile(card, "BASLUS-00999PADA", 1, NULL) == 1);
    CHECK(cardCreateFile(card, name, 3, NULL) == 2); /* 2, 3, 4 */
    CHECK(cardCreateFile(card, "BASLUS-00999PADB", 1, NULL) == 5);
    memcpy(before, card, CARD_SIZE);
    fillInts(ch, CARD_BLOCKS, -1);
    CHECK(cardDeleteFile(card, 2, ch) == 3);
    CHECK(ch[0] == 2 && ch[1] == 3 && ch[2] == 4 && ch[3] == -1);
    CHECK(dirState(card, 2) == DIR_DELETED_FIRST && dirState(card, 3) == DIR_DELETED_MIDDLE &&
          dirState(card, 4) == DIR_DELETED_LAST);
    for (int b = 2; b <= 4; b++) {
        CHECK(cardFrameChecksumOk(card + b * CARD_FRAME));
        /* only the state (and so the checksum) changed: name, size and links stay */
        CHECK(memcmp(card + b * CARD_FRAME + 1, before + b * CARD_FRAME + 1, 0x7E) == 0);
    }
    CHECK(memcmp(card + 2 * CARD_FRAME + 0x0A, name, strlen(name) + 1) == 0);
    for (int b = 0; b < CARD_BLOCKS; b++) {
        if (b < 2 || b > 4) CHECK(sameFrame(card, before, b));
    }
    CHECK(memcmp(card + CARD_BLOCK, before + CARD_BLOCK, CARD_SIZE - CARD_BLOCK) == 0);
    CHECK(cardFindFile(card, name) == 0);
    CHECK(cardFindFile(card, "BASLUS-00999PADA") == 1 && cardFindFile(card, "BASLUS-00999PADB") == 5);
    CHECK(cardFreeBlocks(card) == CARD_BLOCKS - 1 - 2);
    /* a one-block file */
    fillInts(ch, CARD_BLOCKS, -1);
    CHECK(cardDeleteFile(card, 1, ch) == 1 && ch[0] == 1 && ch[1] == -1);
    CHECK(dirState(card, 1) == DIR_DELETED_FIRST && cardFrameChecksumOk(card + CARD_FRAME));

    /* a broken chain: only the first block goes */
    cardFormatImage(card);
    CHECK(cardCreateFile(card, name, 3, NULL) == 1);
    dirSetNext(card, 1, 0x30);
    memcpy(before, card, CARD_SIZE);
    fillInts(ch, CARD_BLOCKS, -1);
    CHECK(cardDeleteFile(card, 1, ch) == 1);
    CHECK(ch[0] == 1 && ch[1] == -1);
    CHECK(dirState(card, 1) == DIR_DELETED_FIRST && cardFrameChecksumOk(card + CARD_FRAME));
    CHECK(memcmp(card + CARD_FRAME + 1, before + CARD_FRAME + 1, 0x7E) == 0);
    CHECK(sameFrame(card, before, 2) && sameFrame(card, before, 3));
    CHECK(dirState(card, 2) == DIR_MIDDLE && dirState(card, 3) == DIR_LAST);
    /* a looping chain too */
    cardFormatImage(card);
    CHECK(cardCreateFile(card, name, 2, NULL) == 1);
    dirSetNext(card, 2, 1 - 1);
    memcpy(before, card, CARD_SIZE);
    CHECK(cardDeleteFile(card, 1, NULL) == 1);
    CHECK(dirState(card, 1) == DIR_DELETED_FIRST && sameFrame(card, before, 2));
}

/* ---- the --card command line (mcs.c cardCommand) on an image file
 * (xg-onbwa): a path as CARD never touches the slots. The files go to the
 * current directory under names holding the process id, and are removed
 * with the image's .backups directory afterwards. ---------------------- */

static int cardRun(const char* a0, const char* a1, const char* a2, const char* a3) {
    char* argv[4] = {(char*)a0, (char*)a1, (char*)a2, (char*)a3};
    int argc = 0;
    while (argc < 4 && argv[argc] != NULL) argc++;
    return cardCommand(argc, argv);
}

/* The file at path is exactly size bytes and holds want. */
static int fileHolds(const char* path, const uint8_t* want, size_t size) {
    static uint8_t got[CARD_SIZE + 1];
    FILE* f = fopen(path, "rb");
    if (f == NULL) return 0;
    size_t n = fread(got, 1, sizeof(got), f);
    fclose(f);
    return n == size && memcmp(got, want, size) == 0;
}

typedef struct {
    char names[64][64];
    int count;
} DirNames;

static SDL_EnumerationResult SDLCALL collectName(void* user, const char* dir, const char* name) {
    DirNames* d = user;
    if (d->count < 64 && strlen(name) < sizeof(d->names[0])) {
        snprintf(d->names[d->count++], sizeof(d->names[0]), "%s", name);
    }
    return SDL_ENUM_CONTINUE;
}

/* Removes dir and the files in it (a .backups directory holds no others). */
static void removeBackups(const char* dir) {
    static DirNames d;
    char path[1200];
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(dir, &info)) return;
    d.count = 0;
    CHECK(info.type == SDL_PATHTYPE_DIRECTORY && SDL_EnumerateDirectory(dir, collectName, &d));
    for (int i = 0; i < d.count; i++) {
        snprintf(path, sizeof(path), "%s/%s", dir, d.names[i]);
        CHECK(SDL_RemovePath(path));
    }
    CHECK(SDL_RemovePath(dir));
}

static void testCardCommand(void) {
    static uint8_t want[CARD_SIZE], disk[CARD_SIZE], before[CARD_SIZE], junk[1000];
    static const char* const name = "BASLUS-00999CMD";
    char img[256], backups[300], out[256], in[256], bad[256], badBackups[300];
    unsigned long pid = (unsigned long)XG_PID();
    snprintf(img, sizeof(img), "card_savestest-cmd-%lu.mcd", pid);
    snprintf(backups, sizeof(backups), "%s.backups", img);
    snprintf(out, sizeof(out), "card_savestest-cmd-%lu-out.mcs", pid);
    snprintf(in, sizeof(in), "card_savestest-cmd-%lu-in.mcs", pid);
    snprintf(bad, sizeof(bad), "card_savestest-cmd-%lu-bad.mcd", pid);
    snprintf(badBackups, sizeof(badBackups), "%s.backups", bad);
    CHECK(absent(img) && absent(out) && absent(in) && absent(bad));

    /* bad usage: 2, before or after the image is opened, nothing written */
    CHECK(cardRun("list", NULL, NULL, NULL) == 2);
    CHECK(cardRun(NULL, NULL, NULL, NULL) == 2);
    CHECK(cardRun("frobnicate", img, NULL, NULL) == 2);
    CHECK(cardRun("format", img, "extra", NULL) == 2);
    CHECK(absent(img)); /* a new image is written only by a command that changes it */

    /* format on a new path: a formatted 128 KB card */
    CHECK(cardRun("format", img, NULL, NULL) == 0);
    cardFormatImage(want);
    CHECK(fileHolds(img, want, CARD_SIZE));
    CHECK(cardRun("list", img, NULL, NULL) == 0);
    CHECK(fileHolds(img, want, CARD_SIZE));

    /* more bad usage on the image: 2 and the image unchanged */
    CHECK(cardRun("list", img, "extra", NULL) == 2);
    CHECK(cardRun("delete", img, NULL, NULL) == 2);
    CHECK(cardRun("delete", img, name, "extra") == 2);
    CHECK(cardRun("export", img, name, NULL) == 2);
    CHECK(cardRun("import", img, NULL, NULL) == 2);
    CHECK(cardRun("import", img, in, "--force") == 2);
    CHECK(fileHolds(img, want, CARD_SIZE));

    /* import a single save */
    size_t size;
    makeMcs(name, 1, 1, 7, &size);
    writeBytes(in, mcsFile, size);
    CHECK(cardRun("import", img, in, NULL) == 0);
    CHECK(cardLoadFile(img, disk, CARD_SIZE) && holdsPattern(disk, name, 1, 7));
    CHECK(cardFreeBlocks(disk) == CARD_BLOCKS - 1 - 1);
    CHECK(cardRun("list", img, NULL, NULL) == 0);
    memcpy(before, disk, CARD_SIZE);

    /* the same name again: refused without --replace, taken with it */
    makeMcs(name, 1, 1, 8, &size);
    writeBytes(in, mcsFile, size);
    CHECK(cardRun("import", img, in, NULL) == 1);
    CHECK(fileHolds(img, before, CARD_SIZE));
    CHECK(cardRun("import", img, in, "--replace") == 0);
    CHECK(cardLoadFile(img, disk, CARD_SIZE) && holdsPattern(disk, name, 1, 8));
    CHECK(cardFreeBlocks(disk) == CARD_BLOCKS - 1 - 1);
    memcpy(before, disk, CARD_SIZE);

    /* export: the save's directory frame, then its block */
    int first = cardFindFile(before, name);
    CHECK(first != 0);
    CHECK(cardRun("export", img, name, out) == 0);
    if (first != 0) {
        static uint8_t mcs[CARD_FRAME + CARD_BLOCK];
        memcpy(mcs, before + first * CARD_FRAME, CARD_FRAME);
        memcpy(mcs + CARD_FRAME, before + first * CARD_BLOCK, CARD_BLOCK);
        CHECK(fileHolds(out, mcs, sizeof(mcs)));
        CHECK(memcmp(mcs + CARD_FRAME, mcsFile + CARD_FRAME, CARD_BLOCK) == 0); /* the block imported */
    }
    CHECK(fileHolds(img, before, CARD_SIZE));

    /* delete of a missing name, or a pattern (one that does match the save) */
    CHECK(cardRun("delete", img, "BASLUS-00999NONE", NULL) == 1);
    CHECK(cardRun("delete", img, "BASLUS-00999*", NULL) == 1);
    CHECK(cardRun("delete", img, "BASLUS-00999CM?", NULL) == 1);
    CHECK(cardRun("export", img, "BASLUS-00999*", out) == 1);
    CHECK(fileHolds(img, before, CARD_SIZE));

    /* delete */
    CHECK(cardRun("delete", img, name, NULL) == 0);
    CHECK(cardLoadFile(img, disk, CARD_SIZE) && cardFindFile(disk, name) == 0);
    CHECK(cardFreeBlocks(disk) == CARD_BLOCKS - 1);
    CHECK(cardRun("delete", img, name, NULL) == 1); /* gone */
    memcpy(before, disk, CARD_SIZE);
    CHECK(cardRun("export", img, name, out) == 1);
    CHECK(fileHolds(img, before, CARD_SIZE));

    /* a file that is not a 128 KB image: 1 for every command, its bytes kept */
    for (size_t i = 0; i < sizeof(junk); i++) junk[i] = (uint8_t)(i * 13 + 5);
    writeBytes(bad, junk, sizeof(junk));
    CHECK(cardRun("list", bad, NULL, NULL) == 1);
    CHECK(cardRun("format", bad, NULL, NULL) == 1);
    CHECK(cardRun("import", bad, in, NULL) == 1);
    CHECK(cardRun("delete", bad, name, NULL) == 1);
    CHECK(fileHolds(bad, junk, sizeof(junk)));
#ifndef _WIN32 /* there a path under a regular file reads as a missing one */
    /* a path that cannot be opened (under a regular file) is no new card: 1, the file's bytes kept */
    char closed[300];
    snprintf(closed, sizeof(closed), "%s/x.mcd", bad);
    CHECK(cardRun("list", closed, NULL, NULL) == 1);
    CHECK(cardRun("format", closed, NULL, NULL) == 1);
    CHECK(fileHolds(bad, junk, sizeof(junk)));
#endif
    SDL_PathInfo info;
    CHECK(!SDL_GetPathInfo(badBackups, &info));
    cardQuiet = 0; /* cardCommand's */

    /* the changes kept the earlier images */
    CHECK(SDL_GetPathInfo(backups, &info) && info.type == SDL_PATHTYPE_DIRECTORY);
    CHECK(SDL_RemovePath(img) && SDL_RemovePath(out) && SDL_RemovePath(in) && SDL_RemovePath(bad));
    removeBackups(backups);
    CHECK(absent(img) && absent(out) && absent(in) && absent(bad) && !SDL_GetPathInfo(backups, &info));
}

/* A CARD path over the 1023 bytes the command holds is refused (1), never cut
 * to the name of another file: `full`, exactly that long ("./" repeated, then
 * the file's name), is what `over` would be cut to, and still works. */
static void testCardCommandLongPath(void) {
    char full[1024], over[1100], backups[300];
    unsigned long pid = (unsigned long)XG_PID();
    size_t n = 0, end = sizeof(full) - 1 - (size_t)snprintf(NULL, 0, "card_savestest-cmd-%lu-full.mcd", pid);
    for (; n + 2 <= end; n += 2) memcpy(full + n, "./", 2);
    /* an odd byte left: one more in the name */
    snprintf(full + n, sizeof(full) - n, "card_savestest-cmd-%lu-full%s.mcd", pid, n < end ? "1" : "");
    const char* file = full + n; /* the same file by its short name */
    CHECK(strlen(full) == 1023);
    snprintf(over, sizeof(over), "%s-long.mcd", full);
    snprintf(backups, sizeof(backups), "%s.backups", file);
    CHECK(absent(file));

    CHECK(cardRun("format", over, NULL, NULL) == 1);
    CHECK(absent(file) && absent(over));
#ifndef _WIN32 /* a path this long may not open there: only the refusal is checked */
    static uint8_t want[CARD_SIZE];
    CHECK(cardRun("format", full, NULL, NULL) == 0);
    cardFormatImage(want);
    CHECK(fileHolds(full, want, CARD_SIZE) && fileHolds(file, want, CARD_SIZE));
    CHECK(SDL_RemovePath(file));
#endif
    cardQuiet = 0; /* cardCommand's */
    removeBackups(backups);
    CHECK(absent(file));
}

static void testFs(void) {
    testFsNames();
    testFsCreate();
    testFsChains();
    testFsDelete();
}

int main(int argc, char** argv) {
    makeCodes();
    if (argc > 1) return show(argc, argv);
    testReader();
    testPack();
    testPackGame();
    testMcs();
    testTitleTerminator();
    testTitleSingleBytes();
    testSaveNumber();
    testMcsMultiBlock();
    testMcs54();
    testMcsMalformed();
    testMcsRoom();
    testMcsReplaceDamaged();
    testMcsExportRefused();
    testFs();
    testCardCommand();
    testCardCommandLongPath();
    printf(failures ? "card_savestest: %d failure(s)\n" : "card_savestest: ok\n", failures);
    return failures != 0;
}
