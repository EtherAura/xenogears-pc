/* The whole-save range check (card/savecheck.h, xg-89ft.8) on a synthetic
 * save shaped as the game writes one: it passes, and each guarded field one
 * past its bound is refused, naming that field. No disc: the tables are this
 * test's own, with the retail discs' counts (US and JP alike).
 *
 *   card_savechecktest DIR           the checks; DIR holds the imported files
 *   card_savechecktest --cards CARD...  every Xenogears save of these images
 *       (read only), checked without the disc's tables
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "card/card.h"
#include "card/party_record.h"
#include "card/savecheck.h"
#include "card/saves.h"
#include "common.h"
#include "main/game_state.h"
#include "menu/menu.h"

int cardBusy(int slot) { return 0; } /* image.c's: no game here */

static int failures;
#define CHECK(c)                                                         \
    do {                                                                 \
        if (!(c)) {                                                      \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);          \
            failures++;                                                  \
        }                                                                \
    } while (0)

/* ---- the tables: the retail discs' limits, and a code table ----------------------------------------------------- */

static uint8_t codes[XG_PARTY_CODE_TABLE];
static CardSaveTables tables;
static int gameTablesKnown = 1;

enum { CODE_PAIR = 0x140, CODE_ESCAPE = 0x141, CODE_NONE = 0x142 };

static void makeTables(void) {
    int lead = cardGameRegion() == 'J' ? 0xF8 : 0xFE;
    memset(codes, 0, sizeof(codes));
    for (int i = 1; 0x0F + i < lead; i++) codes[2 * i + 1] = (uint8_t)(0x0F + i); /* code i: byte 0x0F + i */
    codes[2 * CODE_PAIR] = (uint8_t)lead;
    codes[2 * CODE_PAIR + 1] = 0x41;
    codes[2 * CODE_ESCAPE + 1] = 0x0F; /* a control code */
    /* CODE_NONE: (0, 0), no glyph */
    memset(&tables, 0, sizeof(tables));
    tables.limit[CARD_LIMIT_ITEMS] = 150;
    tables.limit[CARD_LIMIT_WEAPONS] = 100;
    tables.limit[CARD_LIMIT_ACCESSORIES] = 150;
    tables.limit[CARD_LIMIT_GEAR_WEAPONS] = 100;
    tables.limit[CARD_LIMIT_GEAR_ACCESSORIES] = 105;
    tables.limit[CARD_LIMIT_GEAR_FRAMES] = 158;
    tables.limit[CARD_LIMIT_GEAR_ARMORS] = 60;
    tables.limit[CARD_LIMIT_GEAR_ENGINES] = 59;
    tables.limit[CARD_LIMIT_LOCATIONS] = 354;
    tables.codes = codes;
}

/* The import's tables (savecheck_game.c's in the game). */
int cardSaveGameTables(CardSaveTables* out) {
    if (!gameTablesKnown) {
        memset(out, 0, sizeof(*out));
        return 0;
    }
    *out = tables;
    return 1;
}

/* ---- a save as the game writes one ------------------------------------------------------------------------------ */

#define REC(c) (CARD_SAVE_PARTY + (c) * sizeof(GameStateCharacter))
#define CH(c, field) (REC(c) + offsetof(GameStateCharacter, field))
#define ABIL(c) (CARD_SAVE_ABILITIES + (c) * sizeof(GameStateSize20) + offsetof(GameStateSize20, m17_energyPerTurn))
#define GEAR(g) (CARD_SAVE_DATA + offsetof(MenuSaveGame, m99C_gears) + (g) * sizeof(MenuSaveGear))
#define GE(g, field) (GEAR(g) + offsetof(GameStateGear, field))
#define GEAR_HP(g) (GEAR(g) + offsetof(MenuSaveGear, m2C_hp))
#define SUM(field) (CARD_SAVE_DATA + offsetof(MenuSaveSummary, field))
#define NAME(i) ((i) < 11 ? (size_t)(CARD_SAVE_NAMES + (i) * 0x14) \
                    : CARD_SAVE_DATA + offsetof(MenuSaveGame, m100_gearNames) + (size_t)((i) - 11) * 0x14)
/* gameState byte off in the block (0x1820 on) */
#define AT_OFF(off)                                                                                                 \
    ((off) >= CARD_SAVE_STATE_FROM ? (size_t)CARD_SAVE_AT(off)                                                      \
                                   : (size_t)(CARD_SAVE_DATA + offsetof(MenuSaveGame, m1024_worldmapPosition) +    \
                                              (off) - offsetof(GameState, m1820_worldmapPosition)))
#define AT(field) AT_OFF(offsetof(GameState, field))
#define VAR(n) (AT(m1930_fieldVarsBackup) + 2 * (n))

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

static void name(uint8_t* b, int i, const char* s) {
    uint8_t* n = b + NAME(i);
    memset(n, 0, 0x14);
    for (int k = 0; s[k] && k < 10; k++) put16(n + 2 * k, (unsigned)(uint8_t)s[k] - 0x0F);
}

/* Fei, Elly and Citan in the party, all 11 characters' records filled in as
 * the game's initial state has them (some quirks of real saves too). */
static void validSave(uint8_t* b) {
    memset(b, 0, CARD_BLOCK);
    b[0] = 'S';
    b[1] = 'C';
    b[2] = 0x11;
    b[3] = 1; /* one block */
    put32(b + SUM(m0_playTime), (12 * 3600 + 34 * 60) * 60);
    b[SUM(m1C_partyMemberId) + 0] = 0;
    b[SUM(m1C_partyMemberId) + 1] = 2;
    b[SUM(m1C_partyMemberId) + 2] = 0xFF;
    b[SUM(m23_slot)] = 3;
    static const char* const names[11] = {"Fei", "Elly", "Citan", "Bart", "Billy", "Rico", "Emeralda", "Chu-Chu",
                                          "Maria", "Citan", "Emeralda"};
    for (int c = 0; c < 11; c++) name(b, c, names[c]);
    for (int g = 11; g < 31; g++) name(b, g, "Weltall");
    for (int c = 0; c < 11; c++) {
        b[CH(c, m56_battleCommandLoadout)] = (uint8_t)(c == 9 ? 2 : c); /* real saves: 9 fights as 2 */
        b[CH(c, mA0_gearNum)] = (uint8_t)(c == 3 ? 0xFF : c + 1);
        b[CH(c, m62_Level)] = b[CH(c, m63_Level2)] = (uint8_t)(30 + c);
        put32(b + CH(c, m44_expToNextLevel), 1000 + c);
        put32(b + CH(c, m48_expToNextLevel2), 900 + c);
        put16(b + CH(c, m4E_MaxHP), 500);
        put16(b + CH(c, m4C_HP), 450);
        b[CH(c, m6A_weaponModifier)] = (uint8_t)(1 + c);
        b[CH(c, m74_accessorySlots) + 0] = 7;
        b[CH(c, m74_accessorySlots) + 1] = 20;
        b[CH(c, m74_accessorySlots) + 2] = 143;
        b[ABIL(c)] = (uint8_t)(3 + c % 5);
    }
    static const uint8_t billy[4] = {0x35, 0x43, 0x45, 0x3A};
    memcpy(b + CH(4, m6F_equipment), billy, 4);
    for (int g = 0; g < 20; g++) {
        b[GE(g, m2_frame)] = (uint8_t)(g * 7);
        b[GE(g, m3_engine)] = (uint8_t)(g * 2);
        b[GE(g, m8_armor)] = (uint8_t)(g * 3);
        b[GE(g, m9_accessorySlots) + 0] = (uint8_t)(g * 5);
        b[GE(g, m9_accessorySlots) + 1] = 104;
        b[GE(g, mC_weapon) + 0] = (uint8_t)(g * 4);
        b[GE(g, mC_weapon) + 3] = (uint8_t)(g == 5 || g == 13 ? 37 : 0);
        put32(b + GEAR_HP(g), 6100 + 1000 * g);
    }
    b[GE(5, m4_slotItem) + 0] = b[GE(13, m4_slotItem) + 0] = 0x32;
    b[GE(5, m4_slotItem) + 3] = b[GE(13, m4_slotItem) + 3] = 0x39;
    /* inventories: a few of each, and an empty one the field's OP_8D left */
    for (int i = 0; i < 70; i++) {
        b[AT(m2026_inventory0Ids) + i] = (uint8_t)(1 + i);
        b[AT(m1F90_inventory0Counts) + i] = 5;
    }
    b[AT(m2026_inventory0Ids) + 70] = 0xFF;
    for (int i = 0; i < 45; i++) b[AT(m1D9C_inventory1Ids) + i] = (uint8_t)(1 + i * 2); /* up to 89, 19 ammo */
    for (int i = 0; i < 71; i++) b[AT(m1EC8_inventory2Ids) + i] = (uint8_t)(1 + i * 2);
    for (int i = 0; i < 36; i++) b[AT(m2120_inventory3Ids) + i] = (uint8_t)(1 + i);
    for (int i = 0; i < 66; i++) b[AT(m221A_inventory4Ids) + i] = (uint8_t)(39 + i); /* up to 104 */
    for (int i = 0; i < 0x60; i++) b[AT(m22B8_ammoCounts) + i] = 100;
    b[AT(m1D34_currentParty) + 0] = 0;
    b[AT(m1D34_currentParty) + 1] = 2;
    b[AT(m1D34_currentParty) + 2] = 0xFF;
    put16(b + AT(m1D30_partyMemberBitField), 0x7FF);
    put16(b + AT(m231A_fieldID), 0xC28A); /* a field, with the Gear flags */
    put16(b + AT(m2320_worldmapMode), 3);  /* in a field: the entry */
    put16(b + AT(m231E_worldmapInitialPositionIndex), 0xFFF);
    put16(b + AT(m2322_previouslyPlayingMusic), 0x3B);
    put16(b + AT(m1820_worldmapPosition), 0x5B84);
    put16(b + AT(m1820_worldmapPosition) + 2, 0x260C);
    put16(b + AT(m182C_vehiclePosition), 23428);
    put16(b + AT(m182C_vehiclePosition) + 4, 9740);
    put16(b + AT(m1844_waypointShipPosition), 0xD80);
    put16(b + AT(m1844_waypointShipPosition) + 2, 0x7280);
    put16(b + AT(m1848_waypointShipWaypoint), 65518); /* not placed yet: never read (real saves have it) */
    put16(b + VAR(0), 281);
    put16(b + VAR(1), 7);
    put16(b + VAR(42), 3);
    put16(b + VAR(82), 1);
    put32(b + AT(m1924_gold), 1234567);
    seal(b);
}

/* ---- each field one past its bound -------------------------------------------------------------------------------- */

typedef struct {
    size_t off;
    int width; /* 1, 2 or 4 bytes */
    uint32_t value;
    const char* field; /* the refused field, or NULL: still passes */
    int tableFree;     /* refused without the disc's tables too */
} Case;

static const Case cases[] = {
    /* the summary */
    {SUM(m0_playTime), 4, 215999999, NULL, 0},
    {SUM(m0_playTime), 4, 216000000, "summary.m0_playTime", 1},
    {SUM(m1C_partyMemberId) + 1, 1, 10, NULL, 0},
    {SUM(m1C_partyMemberId) + 1, 1, 11, "summary.m1C_partyMemberId[1]", 1},
    {SUM(m23_slot), 1, 15, NULL, 0},
    {SUM(m23_slot), 1, 16, "summary.m23_slot", 1},
    /* names */
    {NAME(2) + 2, 2, 0x143, NULL, 0},
    {NAME(2) + 2, 2, 0x144, "gameState.m0_names[2]", 1},
    {NAME(20) + 4, 2, 0x144, "gameState.m0_names[20]", 1},
    {NAME(5) + 2, 2, CODE_ESCAPE, "gameState.m0_names[5]", 0},
    /* the characters */
    {CH(7, m56_battleCommandLoadout), 1, 10, NULL, 0},
    {CH(7, m56_battleCommandLoadout), 1, 11, "gameState.m26C_party[7].m56_battleCommandLoadout", 1},
    {CH(3, mA0_gearNum), 1, 19, NULL, 0},
    {CH(3, mA0_gearNum), 1, 20, "gameState.m26C_party[3].mA0_gearNum", 1},
    {CH(10, m62_Level), 1, 99, NULL, 0},
    {CH(10, m62_Level), 1, 100, "gameState.m26C_party[10].m62_Level", 1},
    {CH(6, m62_Level), 1, 0, "gameState.m26C_party[6].m62_Level", 1},
    {CH(6, m63_Level2), 1, 0, "gameState.m26C_party[6].m63_Level2", 1},
    {CH(1, m44_expToNextLevel), 4, 1, NULL, 0},
    {CH(1, m44_expToNextLevel), 4, 0, "gameState.m26C_party[1].m44_expToNextLevel", 1},
    {CH(1, m48_expToNextLevel2), 4, 0x80000000u, "gameState.m26C_party[1].m48_expToNextLevel2", 1},
    {CH(8, m6A_weaponModifier), 1, 99, NULL, 0},
    {CH(8, m6A_weaponModifier), 1, 100, "gameState.m26C_party[8].m6A_weaponModifier[0]", 0},
    {CH(2, m74_accessorySlots) + 2, 1, 149, NULL, 0},
    {CH(2, m74_accessorySlots) + 2, 1, 150, "gameState.m26C_party[2].m74_accessorySlots[2]", 0},
    {CH(4, m6F_equipment) + 1, 1, 0, NULL, 0},
    {CH(4, m6F_equipment) + 1, 1, 0x63, NULL, 0},
    {CH(4, m6F_equipment) + 1, 1, 0x64, "gameState.m26C_party[4].m6F_equipment[1]", 0},
    {CH(4, m6F_equipment) + 3, 1, 0x31, "gameState.m26C_party[4].m6F_equipment[3]", 1},
    {CH(4, m6F_equipment) + 0, 1, 0x92, "gameState.m26C_party[4].m6F_equipment[0]", 1},
    {CH(5, m6F_equipment) + 0, 1, 0xFF, NULL, 0}, /* not Billy: not read */
    {ABIL(9), 1, 7, NULL, 0},
    {ABIL(9), 1, 8, "gameState.m16C0_abilities[9].m17_energyPerTurn", 1},
    {ABIL(9), 1, 0, "gameState.m16C0_abilities[9].m17_energyPerTurn", 1},
    /* the Gears, every one of them */
    {GE(19, m2_frame), 1, 157, NULL, 0},
    {GE(19, m2_frame), 1, 158, "gameState.m978_gears[19].m2_frame", 0},
    {GE(0, m3_engine), 1, 59, "gameState.m978_gears[0].m3_engine", 0},
    {GE(17, m8_armor), 1, 60, "gameState.m978_gears[17].m8_armor", 0},
    {GE(8, m9_accessorySlots) + 2, 1, 105, "gameState.m978_gears[8].m9_accessorySlots[2]", 0},
    {GE(12, mC_weapon) + 0, 1, 100, "gameState.m978_gears[12].mC_weapon[0]", 0},
    {GE(13, mC_weapon) + 3, 1, 100, "gameState.m978_gears[13].mC_weapon[3]", 0},
    {GE(13, mC_weapon) + 1, 1, 0xFF, NULL, 0}, /* only copied */
    {GE(2, m4_slotItem) + 1, 1, 0x61, NULL, 0},
    {GE(2, m4_slotItem) + 1, 1, 0x62, "gameState.m978_gears[2].m4_slotItem[1]", 1},
    {GE(2, m4_slotItem) + 1, 1, 1, "gameState.m978_gears[2].m4_slotItem[1]", 1},
    {GEAR_HP(9), 4, 99999, NULL, 0},
    {GEAR_HP(9), 4, 100000, "gameState.m978_gears[9].m60_hp", 1},
    {GEAR_HP(9), 4, 0xFFFFFFFFu, "gameState.m978_gears[9].m60_hp", 1},
    /* the inventories */
    {AT(m2026_inventory0Ids) + 149, 1, 149, NULL, 0},
    {AT(m2026_inventory0Ids) + 149, 1, 150, "gameState.m2026_inventory0Ids[149]", 0},
    {AT(m1F90_inventory0Counts) + 70, 1, 1, "gameState.m2026_inventory0Ids[70]", 0}, /* 0xFF with a count */
    {AT(m1D9C_inventory1Ids) + 99, 1, 100, "gameState.m1D9C_inventory1Ids[99]", 0},
    {AT(m1EC8_inventory2Ids) + 199, 1, 150, "gameState.m1EC8_inventory2Ids[199]", 0},
    {AT(m2120_inventory3Ids) + 50, 1, 100, "gameState.m2120_inventory3Ids[50]", 0},
    {AT(m221A_inventory4Ids) + 0, 1, 105, "gameState.m221A_inventory4Ids[0]", 0},
    /* where the game resumes */
    {AT(m1D34_currentParty) + 2, 1, 10, NULL, 0},
    {AT(m1D34_currentParty) + 2, 1, 11, "gameState.m1D34_currentParty[2]", 1},
    {AT(m231A_fieldID), 2, 0xC2D9, NULL, 0}, /* field 729 */
    {AT(m231A_fieldID), 2, 0xC2DA, "gameState.m231A_fieldID", 1},
    {AT(m231A_fieldID), 2, 0x03FF, "gameState.m231A_fieldID", 1},
    {AT(m231A_fieldID), 2, 0x0400, NULL, 0}, /* the world map, in mode 3 */
    {AT(m2320_worldmapMode), 2, 0xFFFF, NULL, 0}, /* in a field it is not a mode */
    {AT(m1844_waypointShipPosition) + 2, 2, 0x7FFF, NULL, 0},
    {AT(m1844_waypointShipPosition) + 2, 2, 0x8000, "gameState.m1844_waypointShipPosition[1]", 1},
    {AT(m1820_worldmapPosition), 2, 0x8000, "gameState.m1820_worldmapPosition[0]", 1},
    {AT(m182C_vehiclePosition) + 4, 2, 0xFF00, "gameState.m182C_vehiclePosition[2]", 1},
    {AT(m184A_waypointShipPlaced), 2, 1, "gameState.m1848_waypointShipWaypoint", 1},
    {AT(m2322_previouslyPlayingMusic), 2, 73, NULL, 0},
    {AT(m2322_previouslyPlayingMusic), 2, 0xFF, NULL, 0},
    {AT(m2322_previouslyPlayingMusic), 2, 74, "gameState.m2322_previouslyPlayingMusic", 1},
    {VAR(0), 2, 353, NULL, 0},
    {VAR(0), 2, 354, "gameState.m1930_fieldVarsBackup[0]", 0},
    {VAR(0), 2, 0xFFFF, "gameState.m1930_fieldVarsBackup[0]", 1},
    {VAR(82), 2, 2, "gameState.m1930_fieldVarsBackup[82]", 1},
    {VAR(42), 2, 0xFFFF, NULL, 0}, /* the field's entry: not decided here */
    {AT(m1924_gold), 4, 999999999, NULL, 0},
    {AT(m1924_gold), 4, 1000000000, "gameState.m1924_gold", 1},
    {AT(m22B8_ammoCounts) + 5, 1, 0xFF, NULL, 0}, /* a value, not an index */
};

static void poke(uint8_t* b, size_t off, int width, uint32_t v) {
    if (width == 1) b[off] = (uint8_t)v;
    else if (width == 2) put16(b + off, v);
    else put32(b + off, v);
}

static void testValid(const uint8_t* save) {
    CardSaveWhy why;
    CHECK(cardSaveCheck(save, &tables, &why) == 1);
    if (why.text[0]) printf("  valid save refused: %s\n", why.text);
    CHECK(why.field[0] == '\0');
    CHECK(cardSaveCheck(save, NULL, &why) == 1);
    CHECK(cardSaveSummaryCheck(save, &tables, NULL) == 1);
}

static void testCases(const uint8_t* save) {
    static uint8_t b[CARD_BLOCK];
    CardSaveTables none;
    memset(&none, 0, sizeof(none));
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        const Case* k = &cases[i];
        memcpy(b, save, CARD_BLOCK);
        poke(b, k->off, k->width, k->value);
        CardSaveWhy why;
        int ok = cardSaveCheck(b, &tables, &why);
        if (k->field == NULL) {
            if (!ok) printf("FAIL case %zu: refused (%s)\n", i, why.text);
            failures += !ok;
            continue;
        }
        if (ok || strcmp(why.field, k->field) != 0 || strstr(why.text, k->field) != why.text) {
            printf("FAIL case %zu: wanted %s, got %s (%s)\n", i, k->field, ok ? "a pass" : why.field, why.text);
            failures++;
        }
        /* without the disc's tables, only the fixed bounds refuse */
        int bare = cardSaveCheck(b, &none, &why);
        if (bare == k->tableFree) {
            printf("FAIL case %zu: without tables %s (%s)\n", i, bare ? "passed" : "refused", why.text);
            failures++;
        }
    }
}

/* Rules that look at more than one field. */
static void testCombined(const uint8_t* save) {
    static uint8_t b[CARD_BLOCK];
    CardSaveWhy why;
    /* the world map: a save there resumes in mode 1-18 */
    memcpy(b, save, CARD_BLOCK);
    put16(b + AT(m231A_fieldID), 0x400);
    put16(b + AT(m2320_worldmapMode), 18);
    CHECK(cardSaveCheck(b, &tables, NULL) == 1);
    put16(b + AT(m2320_worldmapMode), 19);
    CHECK(cardSaveCheck(b, &tables, &why) == 0 && !strcmp(why.field, "gameState.m2320_worldmapMode"));
    put16(b + AT(m2320_worldmapMode), 0x8001); /* back from a battle */
    CHECK(cardSaveCheck(b, &tables, &why) == 0 && !strcmp(why.field, "gameState.m2320_worldmapMode"));
    put16(b + AT(m2320_worldmapMode), 0);
    CHECK(cardSaveCheck(b, &tables, &why) == 0 && !strcmp(why.field, "gameState.m2320_worldmapMode"));
    /* mode 15 starts at one of 3 places */
    put16(b + AT(m2320_worldmapMode), 15);
    put16(b + AT(m231E_worldmapInitialPositionIndex), 2);
    CHECK(cardSaveCheck(b, &tables, NULL) == 1);
    put16(b + AT(m231E_worldmapInitialPositionIndex), 3);
    CHECK(cardSaveCheck(b, &tables, &why) == 0 && !strcmp(why.field, "gameState.m231E_worldmapInitialPositionIndex"));
    /* a placed waypoint ship's waypoint */
    memcpy(b, save, CARD_BLOCK);
    put16(b + AT(m184A_waypointShipPlaced), 1);
    put16(b + AT(m1848_waypointShipWaypoint), 7);
    CHECK(cardSaveCheck(b, &tables, NULL) == 1);
    /* 48 ammo slots fit the battle's list, 49 do not */
    memcpy(b, save, CARD_BLOCK);
    for (int i = 0; i < 100; i++) b[AT(m1D9C_inventory1Ids) + i] = 0;
    for (int i = 0; i < 48; i++) b[AT(m1D9C_inventory1Ids) + i] = (uint8_t)(0x32 + i % 23);
    CHECK(cardSaveCheck(b, &tables, NULL) == 1);
    b[AT(m1D9C_inventory1Ids) + 60] = 0x48;
    CHECK(cardSaveCheck(b, &tables, &why) == 0 && !strcmp(why.field, "gameState.m1D9C_inventory1Ids"));
    /* 199 accessories fit the equipment menu's list, 200 do not */
    memcpy(b, save, CARD_BLOCK);
    for (int i = 0; i < 199; i++) b[AT(m1EC8_inventory2Ids) + i] = (uint8_t)(1 + i % 149);
    CHECK(cardSaveCheck(b, &tables, NULL) == 1);
    b[AT(m1EC8_inventory2Ids) + 199] = 3;
    CHECK(cardSaveCheck(b, &tables, &why) == 0 && !strcmp(why.field, "gameState.m1EC8_inventory2Ids"));
    /* names: 19 bytes keep the terminator, 20 do not; a glyph that is none ends the text */
    memcpy(b, save, CARD_BLOCK);
    for (int k = 0; k < 9; k++) put16(b + NAME(0) + 2 * k, CODE_PAIR);
    put16(b + NAME(0) + 18, 0x20);
    CHECK(cardSaveCheck(b, &tables, NULL) == 1);
    put16(b + NAME(0) + 18, CODE_PAIR);
    CHECK(cardSaveCheck(b, &tables, &why) == 0 && !strcmp(why.field, "gameState.m0_names[0]"));
    CHECK(cardSaveCheck(b, NULL, NULL) == 1); /* the length needs the table */
    put16(b + NAME(0) + 2, CODE_NONE);
    CHECK(cardSaveCheck(b, &tables, NULL) == 1);
}

/* The disc's tables as the game reads them. */
static void testTables(void) {
    /* a bank: last index 5 (six entries), offsets, then text */
    static uint8_t bank[64];
    memset(bank, 0, sizeof(bank));
    put32(bank, 5);
    for (int i = 0; i < 6; i++) put16(bank + 4 + 2 * i, 16 + 2 * i);
    CHECK(cardSaveBankIds(bank, sizeof(bank), 1) == 6);
    CHECK(cardSaveBankIds(bank, sizeof(bank), 3) == 2); /* ids 0 and 1: entries 0-5 */
    put32(bank, 299);
    CHECK(cardSaveBankIds(bank, sizeof(bank), 1) == 0); /* its offsets do not fit */
    static uint8_t big[4 + 2 * 300];
    put32(big, 299); /* 300 entries: 100 ids of three */
    CHECK(cardSaveBankIds(big, sizeof(big), 3) == 100);
    put32(big, 314); /* 315 entries do not fit 604 bytes */
    CHECK(cardSaveBankIds(big, sizeof(big), 3) == 0);
    CHECK(cardSaveBankIds(NULL, 0, 1) == 0);

    /* location lines: "line\r\n" with 2-byte codes; 30 bytes must follow */
    static uint8_t text[400];
    size_t n = 0;
    for (int line = 0; line < 8; line++) {
        for (int k = 0; k < 20; k++) {
            /* 0x82 '\n' is one 2-byte code: the walk steps over its newline */
            text[n++] = k % 3 ? 'a' : 0x82;
            text[n++] = k % 3 ? 'b' : '\n';
        }
        text[n++] = '\r';
        text[n++] = '\n';
    }
    /* 8 lines of 42 bytes: values 0-7 start a line; value 7's line is the last,
     * 42 bytes before the end */
    CHECK(cardSaveLocationLimit(text, n) == 8);
    CHECK(cardSaveLocationLimit(text, n + 40) == 8); /* padding after the last newline does not count */
    CHECK(cardSaveLocationLimit(text, 20) == 0);
}

/* The kernel text's banks: a u32 count, u32 offsets, then the banks. */
static void testKernelBank(void) {
    enum { COUNT = 3, SIZE = 64 };
    static uint8_t text[SIZE];
    memset(text, 0, sizeof(text));
    put32(text, COUNT);
    put32(text + 4, 24);
    put32(text + 8, 40);
    put32(text + 12, SIZE - 1);
    put32(text + 16, 32); /* past the count: not an offset, though it would pass for one */

    int bytes = -1;
    CHECK(cardSaveKernelBank(text, SIZE, 0, &bytes) == text + 24 && bytes == SIZE - 24);
    CHECK(cardSaveKernelBank(text, SIZE, 1, &bytes) == text + 40 && bytes == SIZE - 40);
    /* the last bank, at the text's last byte */
    CHECK(cardSaveKernelBank(text, SIZE, 2, &bytes) == text + SIZE - 1 && bytes == 1);

    /* a refusal leaves bytes alone */
    bytes = -1;
    CHECK(cardSaveKernelBank(text, SIZE, COUNT, &bytes) == NULL); /* only the count refuses it */
    put32(text + 8, SIZE);
    CHECK(cardSaveKernelBank(text, SIZE, 1, &bytes) == NULL); /* the offset is the text's end */
    put32(text + 8, 0xFFFFFFFFu);
    CHECK(cardSaveKernelBank(text, SIZE, 1, &bytes) == NULL);

    /* the offset table cut short: entry 2 ends at byte 16. Its offset is
     * inside even the cut text, so only the table's length refuses it. */
    put32(text + 12, 4);
    CHECK(cardSaveKernelBank(text, 15, 2, &bytes) == NULL);
    CHECK(cardSaveKernelBank(text, 12, 2, &bytes) == NULL);
    CHECK(bytes == -1);
    CHECK(cardSaveKernelBank(text, 16, 2, &bytes) == text + 4 && bytes == 12);

    /* no text, or none that holds a count and an offset */
    bytes = -1;
    CHECK(cardSaveKernelBank(NULL, SIZE, 0, &bytes) == NULL);
    put32(text + 4, 0);
    CHECK(cardSaveKernelBank(text, 7, 0, &bytes) == NULL);
    CHECK(bytes == -1);
    CHECK(cardSaveKernelBank(text, 8, 0, &bytes) == text && bytes == 8);
}

/* Imports through cardImportSave. */
static void writeMcs(const char* path, const char* fileName, const uint8_t* block) {
    uint8_t frame[CARD_FRAME];
    memset(frame, 0, sizeof(frame));
    frame[0] = DIR_FIRST;
    frame[4] = CARD_BLOCK & 0xFF;
    frame[5] = CARD_BLOCK >> 8;
    memcpy(frame + 0x0A, fileName, strlen(fileName));
    FILE* f = fopen(path, "wb");
    CHECK(f != NULL);
    if (f == NULL) return;
    fwrite(frame, 1, sizeof(frame), f);
    fwrite(block, 1, CARD_BLOCK, f);
    fclose(f);
}

static void testImport(const uint8_t* save, const char* dir) {
    static uint8_t card[CARD_SIZE], b[CARD_BLOCK];
    char path[1024], msg[1200];
    const char* mine = cardGameRegion() == 'J' ? "BISLPS-011600" : "BASLUS-006640";
    const char* theirs = cardGameRegion() == 'J' ? "BASLUS-006641" : "BISLPS-011601";
    cardFormatImage(card);

    snprintf(path, sizeof(path), "%s/good.mcs", dir);
    writeMcs(path, mine, save);
    CHECK(cardImportSave(card, path, 0, msg, sizeof(msg)) == 1);

    /* a Gear frame past the disc's table: refused, the card left as it was */
    memcpy(b, save, CARD_BLOCK);
    b[GE(4, m2_frame)] = 200;
    seal(b);
    snprintf(path, sizeof(path), "%s/frame.mcs", dir);
    writeMcs(path, mine, b);
    int before = cardFreeBlocks(card);
    CHECK(cardImportSave(card, path, 1, msg, sizeof(msg)) == 0);
    CHECK(strstr(msg, "gameState.m978_gears[4].m2_frame") != NULL);
    CHECK(cardFreeBlocks(card) == before && cardFindFile(card, mine) != 0);

    /* the same save of the other region: no disc tables for it, so the frame passes; the party does not */
    snprintf(path, sizeof(path), "%s/other.mcs", dir);
    writeMcs(path, theirs, b);
    CHECK(cardImportSave(card, path, 0, msg, sizeof(msg)) == 1);
    b[AT(m1D34_currentParty)] = 0x20;
    seal(b);
    writeMcs(path, theirs, b);
    CHECK(cardImportSave(card, path, 1, msg, sizeof(msg)) == 0 && strstr(msg, "m1D34_currentParty[0]") != NULL);

    /* a bad checksum: never restored, so only the summary counts */
    memcpy(b, save, CARD_BLOCK);
    b[AT(m1D34_currentParty)] = 0x20;
    snprintf(path, sizeof(path), "%s/sum.mcs", dir);
    writeMcs(path, mine, b);
    CHECK(cardImportSave(card, path, 1, msg, sizeof(msg)) == 1);
    b[SUM(m1C_partyMemberId)] = 0x20;
    writeMcs(path, mine, b);
    CHECK(cardImportSave(card, path, 1, msg, sizeof(msg)) == 0 && strstr(msg, "summary.m1C_partyMemberId[0]") != NULL);

    /* the title frame's block count is the save's */
    memcpy(b, save, CARD_BLOCK);
    b[3] = 9;
    writeMcs(path, mine, b);
    CHECK(cardImportSave(card, path, 1, msg, sizeof(msg)) == 0 && strstr(msg, "block") != NULL);

    /* another game's save is its own business */
    memset(b, 0xEE, CARD_BLOCK);
    b[0] = 'S';
    b[1] = 'C';
    snprintf(path, sizeof(path), "%s/else.mcs", dir);
    writeMcs(path, "BASLUS-00999GAME", b);
    CHECK(cardImportSave(card, path, 0, msg, sizeof(msg)) == 1);

    /* without the disc's tables, this region's import keeps the fixed bounds */
    gameTablesKnown = 0;
    memcpy(b, save, CARD_BLOCK);
    b[GE(4, m2_frame)] = 200;
    seal(b);
    snprintf(path, sizeof(path), "%s/frame2.mcs", dir);
    writeMcs(path, mine, b);
    CHECK(cardImportSave(card, path, 1, msg, sizeof(msg)) == 1);
    b[CH(0, mA0_gearNum)] = 30;
    seal(b);
    writeMcs(path, mine, b);
    CHECK(cardImportSave(card, path, 1, msg, sizeof(msg)) == 0 && strstr(msg, "mA0_gearNum") != NULL);
    gameTablesKnown = 1;
}

/* Real cards, read only: every Xenogears save's verdict without the disc. */
static int checkCards(int argc, char** argv) {
    static uint8_t card[CARD_SIZE];
    int refused = 0, seen = 0;
    for (int a = 0; a < argc; a++) {
        if (!cardLoadFile(argv[a], card, CARD_SIZE) || !cardIsFormatted(card)) {
            printf("%s: not a formatted 128 KB image\n", argv[a]);
            refused++;
            continue;
        }
        CardSave saves[CARD_BLOCKS];
        int n = cardListSaves(card, saves, CARD_BLOCKS);
        for (int i = 0; i < n; i++) {
            if (!cardSaveRegionOfName(saves[i].name)) continue;
            const uint8_t* b = card + saves[i].block * CARD_BLOCK;
            CardGameSave s;
            int whole = cardGameSaveRead(b, &s);
            CardSaveWhy why;
            int ok = whole ? cardSaveCheck(b, NULL, &why) : cardSaveSummaryCheck(b, NULL, &why);
            seen++;
            refused += !ok;
            printf("%s %s: %s%s\n", argv[a], saves[i].name, ok ? "passes" : why.text, whole ? "" : " (bad checksum)");
        }
    }
    printf("%d saves, %d refused\n", seen, refused);
    return refused != 0;
}

int main(int argc, char** argv) {
    if (argc > 1 && !strcmp(argv[1], "--cards")) return checkCards(argc - 2, argv + 2);
    if (argc != 2) {
        fprintf(stderr, "usage: card_savechecktest DIR | --cards CARD...\n");
        return 2;
    }
    static uint8_t save[CARD_BLOCK];
    makeTables();
    validSave(save);
    testValid(save);
    testCases(save);
    testCombined(save);
    testTables();
    testKernelBank();
    testImport(save, argv[1]);
    if (failures) {
        printf("%d failure(s)\n", failures);
        return 1;
    }
    printf("card_savechecktest: all passed (%zu cases)\n", sizeof(cases) / sizeof(cases[0]));
    return 0;
}
