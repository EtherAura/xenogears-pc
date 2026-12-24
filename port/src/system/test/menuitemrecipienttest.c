#include <string.h>

#include "menu/menu.h"
#include "main/game_state.h"
#include "main/memory.h"

static MenuContext_33C drawFlags = { .m30_partyMemberId = { 2, 0xFF, 5 } };
static MenuContext menuContext = { .m33C_drawFlags = &drawFlags };
MenuContext* gMenuContext = &menuContext;
GameState gameState;

/* Give each info-card row and axis a distinct offset. */
s32 characterInfocardHPPositionX = 11, characterInfocardHPPositionY = 12;
s32 characterInfocardMaxHPPositionX = 21, characterInfocardMaxHPPositionY = 22;
s32 characterInfocardMPPositionX = 31, characterInfocardMPPositionY = 32;
s32 characterInfocardMaxMPPositionX = 41, characterInfocardMaxMPPositionY = 42;
s32 characterInfocardExpToNextPositionX = 51, characterInfocardExpToNextPositionY = 52;
s32 characterInfocardExpToNext2PositionX = 61, characterInfocardExpToNext2PositionY = 62;
s32 characterInfocardLevelPositionX = 71, characterInfocardLevelPositionY = 72;
s32 characterInfocardLevel2PositionX = 81, characterInfocardLevel2PositionY = 82;
s32 updateCharacterFixedStringsTable[20];
s32 updateCharacterFixedStringsX[20] = { [1] = 91, [19] = 93 };
s32 updateCharacterFixedStringsY[20] = { [1] = 92, [19] = 94 };
s32 infocardNameX = 3, infocardNameY = 5;
s32 infocardNameU[19] = { 7, 9, 13, [5] = 15 };
s32 infocardNameV[19] = { 17, 19, 23, [5] = 25 };
u16 textSpriteMode0 = 27, textSpriteMode1 = 29;

s32 statusScreenHpPositionX = 120, statusScreenHpPositionY = 63;
s32 statusScreenMaxHpPositionX = 204, statusScreenMaxHpPositionY = 74;
s32 statusScreenMpPositionX = 137, statusScreenMpPositionY = 101;
s32 statusScreenMaxMpPositionX = 223, statusScreenMaxMpPositionY = 127;
s32 statusScreenLevelPositionX = 112, statusScreenLevelPositionY = 33;
s32 statusScreenLevel2PositionX = 153, statusScreenLevel2PositionY = 47;
s32 statusScreenExpPositionX = 90, statusScreenExpPositionY = 86;
s32 statusScreenExp2PositionX = 171, statusScreenExp2PositionY = 98;
s32 statusScreenExpToNextPositionX = 132, statusScreenExpToNextPositionY = 113;
s32 statusScreenExpToNext2PositionX = 205, statusScreenExpToNext2PositionY = 129;
s32 statusScreenWeightPositionX = 180, statusScreenWeightPositionY = 137;

s32 setupStatusMenuForCharacter3Sub2Sub0String[] = {
    101, 102, 103, 104, 105, 106, 107,
    108, 109, 110, 111, 112, 113, 114,
};
s32 statusMenuStatLineX[] = { -3, 5, 11, -7, 13, 9, 2 };
s32 statusMenuStatLineY[] = { 1, 8, 19, 27, 34, 46, 53 };
s32 statusStatGaugePositionX = 43, statusStatGaugePositionY = 4;
s32 statusStatValuePositionX = 115, statusStatValuePositionY = 6;

s32 scaledStatsVar0;
s32 scaledStatsVar1;
s32 scaledStatsVar2;
s32 scaledStatsVar3;
s32 scaledStatsVar4;
u8 scaledStatsVar5;
u8 scaledStatsVar6;

void scaleStatsForMax(u16 value, u16 value2, s32 max);
void setStatDigitsColor(POLY_FT4* polys, u8 mode, u8 count, u8 odd);
void setupStatsPolyG4(POLY_G4* polys, u8 mode);
void setupStatusScreenHp(u8 slot, u8 isGear);
void setupStatusScreenMp(u8 slot, u8 isGear);
void setupStatusScreenLevel(u8 slot, u8 isGear);
void setupStatusScreenExperience(u8 slot, u8 isGear);
void setupStatusScreenXp(u8 slot, u8 isGear);
void setupStatusScreenWeight(u8 slot, u8 isGear);

static int checks;
#include "test/check.h"

typedef struct {
    const void* polys;
    s32 glyph;
    s16 x, y;
    const void* font;
    s32 buffer;
    u16 scale;
} GlyphCall;

static MenuContext_39C card;
static MenuContext_358 statusCard;
static MenuContext_35C statusStats;

/* Offsets from the animated origin. Only the HP and MP maxima drop
 * leading columns. Each emitted glyph takes the next polygon pair. */
static const struct {
    const void* polys;
    s32 glyph;
    s16 dx, dy;
} expectedGlyphs[] = {
    { card.m0_portraitPoly,     0x14D,  0,       0 },
    { card.mA0_FixedStrings[0], 0x70,  91,      92 },
    { card.mA0_FixedStrings[1], 0x71,  93,      94 },
    { card.mAF0_PolyHP[0],         7,  11 + 16, 12 },
    { card.mBE0_PolyMaxHP[0],      4,  21,      22 },
    { card.mBE0_PolyMaxHP[1],      0,  21 + 8,  22 },
    { card.mCD0_PolyMP[0],         4,  31 + 8,  32 },
    { card.mD70_PolyMaxMP[0],      9,  41,      42 },
    { card.mE10_polys[0],          1,  51 + 32, 52 },
    { card.mE10_polys[1],          0,  51 + 40, 52 },
    { card.mE10_polys[2],          5,  51 + 48, 52 },
    { card.m1040_polys[0],         2,  61 + 40, 62 },
    { card.m1040_polys[1],         0,  61 + 48, 62 },
    { card.m910_LevelPolys[0],     6,  71 + 16, 72 },
    { card.mA00_Level2Polys[0],    4,  81 + 8,  82 },
    { card.mA00_Level2Polys[1],    2,  81 + 16, 82 },
};

enum {
    GLYPH_COUNT = sizeof(expectedGlyphs) / sizeof(expectedGlyphs[0]),
    MAX_GLYPH_CALLS = 1 + 2 + 8 + 3 + 7 + 1,
};
static GlyphCall glyphCalls[MAX_GLYPH_CALLS];
static int glyphCallCount;

/* Vary both dimensions and keep the bounds independent of the text position. */
static POLY_FT4 statusGlyphPoly(int i) {
    s16 x = 96 + 6 * i;
    s16 y = 77 + 4 * i;
    return (POLY_FT4){
        .code = 0x2D, .r0 = 71, .g0 = 83, .b0 = 95,
        .x0 = x, .y0 = y, .x1 = x + 3 + i, .y3 = y + 24 - i,
    };
}

/* Use the full piece index so bounds never repeat after 256 pieces. */
static POLY_FT4 statNamePoly(int i) {
    s16 x = 82 + 2 * i;
    s16 y = 57 + 3 * i;
    return (POLY_FT4){
        .code = 0x2D, .r0 = 71, .g0 = 83, .b0 = 95,
        .x0 = x, .y0 = y, .x1 = x + 5 + i % 7, .y3 = y + 9 + i % 11,
    };
}

void computeMenuBorder(void* font, s32 glyph, s32* polyCount, s32* colorDepth, s32* clutX, s32* clutY,
                       s32* tpageX, s32* tpageY) {
    (void)font;
    (void)glyph;
    *polyCount = *colorDepth = *clutX = *clutY = *tpageX = *tpageY = 0;
}

s32 setupStringInPolyFT4(struct Font* font, s32 glyph, void* polys, s32 buffer, s16 x, s16 y, u16 scale) {
    int index = glyphCallCount++;
    if (index >= MAX_GLYPH_CALLS) {
        return 1;
    }
    glyphCalls[index] = (GlyphCall){ polys, glyph, x, y, font, buffer, scale };
    if (gMenuContext->m358_selectedInfoCard == &statusCard && (unsigned)buffer < 2) {
        POLY_FT4* pair = polys;
        pair[buffer] = statusGlyphPoly(index);
    } else if (gMenuContext->m35C_selectedStats == &statusStats && glyph >= 101 && glyph <= 114) {
        int start = 64 * index;
        /* Record a bad destination for the caller to check, without writing through it. */
        if (index >= 7 || (unsigned)buffer >= 2 || polys != &statusStats.m0_polys[start]) {
            return 0;
        }
        for (int i = start; i < start + 64; i++) {
            statusStats.m0_polys[i][buffer] = statNamePoly(i);
        }
        return 64;
    }
    return 1;
}

static struct {
    int initCalls, setupCalls;
    POLY_FT4* initialized;
    POLY_FT4* poly;
    u16 x, y, w, h;
    u8 u, v;
} nameRecord;

void initMemoryCardTransparentPoly(POLY_FT4* p) {
    nameRecord.initCalls++;
    nameRecord.initialized = p;
}

void setupMenuPolyFT4(POLY_FT4* p, u16 x, u16 y, u8 u, u8 v, u16 w, u16 h) {
    nameRecord.setupCalls++;
    nameRecord.poly = p;
    nameRecord.x = x;
    nameRecord.y = y;
    nameRecord.u = u;
    nameRecord.v = v;
    nameRecord.w = w;
    nameRecord.h = h;
}

static struct {
    int calls;
    void* ptr;
    u8 draw440;
    u8 arrowsAllocated;
} freeRecord;

s32 freeHeap(void* ptr) {
    freeRecord.calls++;
    freeRecord.ptr = ptr;
    freeRecord.draw440 = drawFlags.m53_draw440;
    freeRecord.arrowsAllocated = drawFlags.m67_arrowsAllocated;
    return 0;
}

static int checkFreeCharacterSwitchArrows(void) {
    static MenuContext_440 arrows;
    menuContext.m440_arrows = &arrows;
    freeRecord.calls = 0;

    drawFlags.m53_draw440 = 1;
    drawFlags.m67_arrowsAllocated = 0;
    freeCharacterSwitchArrows();
    CHECK(freeRecord.calls == 0);
    CHECK(drawFlags.m53_draw440 == 1);
    CHECK(drawFlags.m67_arrowsAllocated == 0);

    drawFlags.m67_arrowsAllocated = 1;
    freeCharacterSwitchArrows();
    CHECK(freeRecord.calls == 1);
    CHECK(freeRecord.ptr == &arrows);
    CHECK(freeRecord.draw440 == 0);
    CHECK(freeRecord.arrowsAllocated == 0);
    CHECK(drawFlags.m53_draw440 == 0);
    CHECK(drawFlags.m67_arrowsAllocated == 0);

    freeCharacterSwitchArrows();
    CHECK(freeRecord.calls == 1);
    CHECK(drawFlags.m53_draw440 == 0);
    CHECK(drawFlags.m67_arrowsAllocated == 0);
    return 0;
}

static int checkStatDigitsColor(void) {
    static const u8 colors[][3] = { { 128, 64, 64 }, { 64, 64, 128 }, { 64, 64, 64 } };
    static const u8 seedColor[] = { 1, 2, 3 };

    for (u8 mode = 0; mode < sizeof(colors) / sizeof(colors[0]); mode++) {
        POLY_FT4 polys[6];
        for (int i = 0; i < 6; i++) {
            polys[i] = (POLY_FT4){ .code = 0x2D, .r0 = 1, .g0 = 2, .b0 = 3 };
        }

        setStatDigitsColor(polys, mode, 2, 1);

        for (int i = 0; i < 6; i++) {
            int tinted = i == 1 || i == 3;
            const u8* expected = tinted ? colors[mode] : seedColor;
            CHECK(polys[i].code == (tinted ? 0x2C : 0x2D));
            CHECK(polys[i].r0 == expected[0]);
            CHECK(polys[i].g0 == expected[1]);
            CHECK(polys[i].b0 == expected[2]);
        }
    }
    return 0;
}

static int checkStatsPolyG4(void) {
    static const u8 colors[][3] = { { 255, 128, 128 }, { 128, 255, 128 }, { 255, 0, 0 }, { 0, 0, 255 } };
    static const u8 seedColor[] = { 1, 2, 3 };
    static const u8 black[] = { 0, 0, 0 };

    for (u8 mode = 0; mode < sizeof(colors) / sizeof(colors[0]); mode++) {
        POLY_G4 polys[3];
        for (int i = 0; i < 3; i++) {
            polys[i] = (POLY_G4){
                .code = 0,
                .r0 = 1, .g0 = 2, .b0 = 3,
                .r1 = 1, .g1 = 2, .b1 = 3,
                .r2 = 1, .g2 = 2, .b2 = 3,
                .r3 = 1, .g3 = 2, .b3 = 3,
            };
        }

        setupStatsPolyG4(polys, mode);

        for (int i = 0; i < 3; i++) {
            const u8* top = i < 2 ? colors[mode] : seedColor;
            const u8* bottom = i < 2 ? black : seedColor;
            CHECK(polys[i].code == (i < 2 ? 0x38 : 0));
            CHECK(polys[i].r0 == top[0]);
            CHECK(polys[i].g0 == top[1]);
            CHECK(polys[i].b0 == top[2]);
            CHECK(polys[i].r1 == top[0]);
            CHECK(polys[i].g1 == top[1]);
            CHECK(polys[i].b1 == top[2]);
            CHECK(polys[i].r2 == bottom[0]);
            CHECK(polys[i].g2 == bottom[1]);
            CHECK(polys[i].b2 == bottom[2]);
            CHECK(polys[i].r3 == bottom[0]);
            CHECK(polys[i].g3 == bottom[1]);
            CHECK(polys[i].b3 == bottom[2]);
        }
    }
    return 0;
}

static const POLY_FT4 levelGreen = { .code = 0x2C, .r0 = 0, .g0 = 128, .b0 = 0 };

static int checkLevelPoly(const POLY_FT4* poly, const POLY_FT4* expected) {
    CHECK(poly->code == expected->code);
    CHECK(poly->r0 == expected->r0);
    CHECK(poly->g0 == expected->g0);
    CHECK(poly->b0 == expected->b0);
    return 0;
}

static int checkInfoCardBuffer(int buffer) {
    enum { X = 30 + 7, Y = 58 - 5 };
    static u32 fonts[2];
    static const POLY_FT4 seed = { .code = 0x2D, .r0 = 1, .g0 = 2, .b0 = 3 };
    MenuContext_33C* flags = gMenuContext->m33C_drawFlags;

    /* Fractional offsets truncate toward zero on both axes. */
    gMenuContext->m0_infoCardAnimations[2] = (MenuContextSub0){
        .m0_startX = 30, .m8_startY = 58,
        .m18_XOffset = 7 * 256 + 64, .m1C_YOffset = -5 * 256 - 128,
    };
    gMenuContext->m2DC_font = &fonts[buffer];
    gMenuContext->m308_oddOrEven = buffer;
    flags->m0_isInfoCardEnabled[2] = 0;
    card.m1270_oddOrEven = 1 - buffer;
    for (int i = 0; i < 3; i++) {
        for (int b = 0; b < 2; b++) {
            card.m910_LevelPolys[i][b] = seed;
            card.mA00_Level2Polys[i][b] = seed;
        }
    }
    glyphCallCount = 0;
    memset(&nameRecord, 0, sizeof(nameRecord));
    updateCharacterInfoCard(2, 5);

    CHECK(glyphCallCount == GLYPH_COUNT);
    for (int i = 0; i < GLYPH_COUNT; i++) {
        const GlyphCall* call = &glyphCalls[i];
        CHECK(call->polys == expectedGlyphs[i].polys);
        CHECK(call->glyph == expectedGlyphs[i].glyph);
        CHECK(call->x == X + expectedGlyphs[i].dx);
        CHECK(call->y == Y + expectedGlyphs[i].dy);
        CHECK(call->font == &fonts[buffer]);
        CHECK(call->buffer == buffer);
        CHECK(call->scale == 0x1000);
    }

    CHECK(nameRecord.initCalls == 1);
    CHECK(nameRecord.initialized == &card.m50_NamePoly[buffer]);
    CHECK(nameRecord.setupCalls == 1);
    CHECK(nameRecord.poly == &card.m50_NamePoly[buffer]);
    CHECK(nameRecord.x == X + infocardNameX);
    CHECK(nameRecord.y == Y + infocardNameY);
    CHECK(nameRecord.u == infocardNameU[2] * 4);
    CHECK(nameRecord.v == infocardNameV[2]);
    CHECK(nameRecord.w == 0x48);
    CHECK(nameRecord.h == 0xD);
    CHECK(nameRecord.poly->tpage == 6);
    CHECK(nameRecord.poly->clut == textSpriteMode1);

    CHECK(card.m1271_LevelLength == 1);
    CHECK(card.m1272_Level2Length == 2);
    CHECK(card.m1273_HPLength == 1);
    CHECK(card.m1274_MaxHPLength == 2);
    CHECK(card.m1275_MPLength == 1);
    CHECK(card.m1276_MaxMPLength == 1);
    CHECK(card.m1277_E10Length == 3);
    CHECK(card.m1278_E10Length2 == 2);
    CHECK(card.m1279_FixedStringLength == 2);
    CHECK(flags->m0_isInfoCardEnabled[0] == 0);
    CHECK(flags->m0_isInfoCardEnabled[1] == 0);
    CHECK(flags->m0_isInfoCardEnabled[2] == 1);
    for (int i = 0; i < 3; i++) {
        for (int b = 0; b < 2; b++) {
            const POLY_FT4* expected = i < 2 && b == buffer ? &levelGreen : &seed;
            CHECK(checkLevelPoly(&card.m910_LevelPolys[i][b], &seed) == 0);
            CHECK(checkLevelPoly(&card.mA00_Level2Polys[i][b], expected) == 0);
        }
    }
    CHECK(gMenuContext->m308_oddOrEven == buffer);
    CHECK(card.m1270_oddOrEven == buffer);
    return 0;
}

static int checkCharacterInfoCard(void) {
    static MenuContext_33C flags = { .m30_partyMemberId = { [2] = 5 } };
    static MenuContext ctx = {
        .m33C_drawFlags = &flags,
        .m39C_infoCards = { [2] = &card },
    };
    gameState.m26C_party[2] = (GameStateCharacter){
        .m4C_HP = 8, .m4E_MaxHP = 31, .m50_MP = 3, .m52_MaxMP = 6,
        .m44_expToNextLevel = 219, .m48_expToNextLevel2 = 34, .m62_Level = 5, .m63_Level2 = 73,
    };
    gameState.m26C_party[5] = (GameStateCharacter){
        .m4C_HP = 7, .m4E_MaxHP = 40, .m50_MP = 4, .m52_MaxMP = 9,
        .m44_expToNextLevel = 105, .m48_expToNextLevel2 = 20, .m62_Level = 6, .m63_Level2 = 42,
    };
    for (int i = 0; i < 20; i++) {
        updateCharacterFixedStringsTable[i] = 0xFFFF;
    }
    updateCharacterFixedStringsTable[1] = 0x70;
    updateCharacterFixedStringsTable[19] = 0x71;

    gMenuContext = &ctx;
    CHECK(checkInfoCardBuffer(0) == 0);
    CHECK(checkInfoCardBuffer(1) == 0);

    MenuContext savedContext;
    MenuContext_33C savedFlags;
    MenuContext_39C savedCard;
    int savedFreeCalls = freeRecord.calls;
    memcpy(&savedContext, &ctx, sizeof(ctx));
    memcpy(&savedFlags, &flags, sizeof(flags));
    memcpy(&savedCard, &card, sizeof(card));
    glyphCallCount = 0;
    memset(&nameRecord, 0, sizeof(nameRecord));
    updateCharacterInfoCard(0xFF, 5);
    CHECK(glyphCallCount == 0);
    CHECK(nameRecord.initCalls == 0);
    CHECK(nameRecord.setupCalls == 0);
    CHECK(freeRecord.calls == savedFreeCalls);
    CHECK(gMenuContext == &ctx);
    CHECK(memcmp(&ctx, &savedContext, sizeof(ctx)) == 0);
    CHECK(memcmp(&flags, &savedFlags, sizeof(flags)) == 0);
    CHECK(memcmp(&card, &savedCard, sizeof(card)) == 0);
    gMenuContext = &menuContext;
    return 0;
}

typedef struct {
    int length, y;
    struct { int digit, x; } glyphs[8];
} StatusRow;

static int checkStatusVerts(const SVECTOR v[4], POLY_FT4 p) {
    CHECK(v[0].vx == p.x0 - 0xA0 && v[0].vy == p.y0 - 0x70 && v[0].vz == 0);
    CHECK(v[1].vx == p.x1 - 0xA0 && v[1].vy == p.y0 - 0x70 && v[1].vz == 0);
    CHECK(v[2].vx == p.x0 - 0xA0 && v[2].vy == p.y3 - 0x70 && v[2].vz == 0);
    CHECK(v[3].vx == p.x1 - 0xA0 && v[3].vy == p.y3 - 0x70 && v[3].vz == 0);
    return 0;
}

typedef struct {
    int capacity;
    POLY_FT4 (*polys)[2];
    SVECTOR (*verts)[4];
    u8* length;
} StatusOutput;

static u32 statusFonts[2];
static const POLY_FT4 statusSeed[2] = {
    { .code = 0x2D, .r0 = 1, .g0 = 2, .b0 = 3, .x0 = 17, .y0 = 28, .x1 = 51, .y3 = 61 },
    { .code = 0x2D, .r0 = 4, .g0 = 5, .b0 = 6, .x0 = 23, .y0 = 34, .x1 = 59, .y3 = 73 },
};
static const SVECTOR unusedVerts[4] = { { 1, 2, 3, 4 }, { 5, 6, 7, 8 }, { 9, 10, 11, 12 }, { 13, 14, 15, 16 } };

static void seedStatusRows(int buffer, const StatusOutput* rows, int count) {
    gMenuContext->m2DC_font = &statusFonts[buffer];
    gMenuContext->m308_oddOrEven = buffer;
    for (int r = 0; r < count; r++) {
        *rows[r].length = 1;
        for (int i = 0; i < rows[r].capacity; i++) {
            memcpy(rows[r].polys[i], statusSeed, sizeof(statusSeed));
            memcpy(rows[r].verts[i], unusedVerts, sizeof(unusedVerts));
        }
    }
    glyphCallCount = 0;
}

static int checkStatusRows(int buffer, const StatusOutput* rows, int count, const StatusRow* expected) {
    int index = 0;
    CHECK(glyphCallCount <= MAX_GLYPH_CALLS);
    for (int r = 0; r < count; r++) {
        const StatusRow* row = &expected[r];
        CHECK(row->length <= rows[r].capacity);
        CHECK(*rows[r].length == row->length);
        for (int i = 0; i < rows[r].capacity; i++) {
            POLY_FT4* pair = rows[r].polys[i];
            CHECK(memcmp(&pair[1 - buffer], &statusSeed[1 - buffer], sizeof(*pair)) == 0);
            if (i >= row->length) {
                CHECK(memcmp(&pair[buffer], &statusSeed[buffer], sizeof(*pair)) == 0);
                CHECK(memcmp(rows[r].verts[i], unusedVerts, sizeof(unusedVerts)) == 0);
                continue;
            }
            CHECK(index < glyphCallCount);
            const GlyphCall* call = &glyphCalls[index];
            CHECK(call->polys == pair);
            CHECK(call->glyph == row->glyphs[i].digit);
            CHECK(call->x == row->glyphs[i].x);
            CHECK(call->y == row->y);
            CHECK(call->font == &statusFonts[buffer]);
            CHECK(call->buffer == buffer);
            CHECK(call->scale == 0x1000);
            POLY_FT4 p = statusGlyphPoly(index);
            CHECK(checkLevelPoly(&pair[buffer], rows[r].polys == statusCard.mBE0_level2 ? &levelGreen : &p) == 0);
            CHECK(checkStatusVerts(rows[r].verts[i], p) == 0);
            index++;
        }
    }
    CHECK(glyphCallCount == index);
    return 0;
}

static int checkStatusBuffer(u8 slot, u8 isGear, int buffer, const StatusRow expected[4]) {
    static const StatusOutput rows[] = {
        { 5, statusCard.m1630_hp,    statusCard.m2780_hpVerts,    &statusCard.m2AE7_hpLength },
        { 5, statusCard.m17C0_maxHp, statusCard.m2820_maxHpVerts, &statusCard.m2AE8_maxHpLength },
        { 5, statusCard.m1950_mp,    statusCard.m28C0_mpVerts,    &statusCard.m2AE9_mpLength },
        { 5, statusCard.m1AE0_maxMp, statusCard.m2960_maxMpVerts, &statusCard.m2AEA_maxMpLength },
    };
    seedStatusRows(buffer, rows, 4);
    setupStatusScreenHp(slot, isGear);
    setupStatusScreenMp(slot, isGear);
    return checkStatusRows(buffer, rows, 4, expected);
}

static int checkStatusLevelsAndExperience(u8 slot, u8 isGear, int buffer) {
    static const StatusOutput rows[] = {
        { 3, statusCard.mAF0_level,       statusCard.m2300_levelVerts,       &statusCard.m2AE1_levelLength },
        { 3, statusCard.mBE0_level2,      statusCard.m2360_level2Verts,      &statusCard.m2AE2_level2Length },
        { 8, statusCard.mCD0_experience,  statusCard.m23C0_experienceVerts,  &statusCard.m2AE3_CD0Length },
        { 8, statusCard.mF50_experience2, statusCard.m24C0_experience2Verts, &statusCard.m2AE4_F50Length },
        { 7, statusCard.m11D0_xp,         statusCard.m25C0_xpVerts,          &statusCard.m2AE5_xpLength },
        { 7, statusCard.m1400_xp2,        statusCard.m26A0_xp2Verts,         &statusCard.m2AE6_xp2Length },
    };
    /* Leading blanks keep their columns. Gear moves all six rows left by 24. */
    static const StatusRow character[] = {
        { 1,  33, { { 6, 128 } } },
        { 2,  47, { { 4, 161 }, { 2, 169 } } },
        { 8,  86, { { 1, 90 }, { 2, 98 }, { 3, 106 }, { 4, 114 }, { 0, 122 }, { 5, 130 }, { 6, 138 }, { 7, 146 } } },
        { 3,  98, { { 9, 211 }, { 0, 219 }, { 2, 227 } } },
        { 7, 113, { { 1, 132 }, { 0, 140 }, { 0, 148 }, { 2, 156 }, { 0, 164 }, { 0, 172 }, { 3, 180 } } },
        { 1, 129, { { 0, 253 } } },
    };
    static const StatusRow gear[] = {
        { 1,  33, { { 6, 104 } } },
        { 2,  47, { { 4, 137 }, { 2, 145 } } },
        { 8,  86, { { 1, 66 }, { 2, 74 }, { 3, 82 }, { 4, 90 }, { 0, 98 }, { 5, 106 }, { 6, 114 }, { 7, 122 } } },
        { 3,  98, { { 9, 187 }, { 0, 195 }, { 2, 203 } } },
        { 7, 113, { { 1, 108 }, { 0, 116 }, { 0, 124 }, { 2, 132 }, { 0, 140 }, { 0, 148 }, { 3, 156 } } },
        { 1, 129, { { 0, 229 } } },
    };

    seedStatusRows(buffer, rows, 6);
    setupStatusScreenLevel(slot, isGear);
    setupStatusScreenExperience(slot, isGear);
    setupStatusScreenXp(slot, isGear);
    return checkStatusRows(buffer, rows, 6, isGear ? gear : character);
}

static int checkStatusWeight(u8 slot, u8 isGear, int buffer, const StatusRow* expected) {
    static const StatusOutput row = {
        5, statusCard.m1C70_weight, statusCard.m2A00_weightVerts, &statusCard.m2AEB_1C70Length,
    };
    seedStatusRows(buffer, &row, 1);
    setupStatusScreenWeight(slot, isGear);
    return checkStatusRows(buffer, &row, 1, expected);
}

static int checkStatusDigits(void) {
    enum { SLOT = 1, MEMBER = 4, GEAR = 7 };
    static MenuContext_33C flags = { .m30_partyMemberId = { [SLOT] = MEMBER } };
    static MenuContext ctx = { .m33C_drawFlags = &flags, .m358_selectedInfoCard = &statusCard };

    /* HP, max HP, MP or fuel, max MP or fuel. Only current values keep blank columns. */
    static const StatusRow shortCharacter[] = {
        { 1,  63, { { 7, 136 } } },
        { 2,  74, { { 4, 204 }, { 0, 212 } } },
        { 1, 101, { { 3, 145 } } },
        { 1, 127, { { 9, 223 } } },
    };
    static const StatusRow shortGear[] = {
        { 2,  63, { { 8, 128 }, { 6, 136 } } },
        { 4,  82, { { 7, 148 }, { 3, 156 }, { 0, 164 }, { 4, 172 } } },
        { 1, 109, { { 5, 137 } } },
        { 3, 143, { { 2, 167 }, { 0, 175 }, { 9, 183 } } },
    };
    static const StatusRow fullCharacter[] = {
        { 3,  63, { { 3, 120 }, { 0, 128 }, { 6, 136 } } },
        { 3,  74, { { 8, 204 }, { 5, 212 }, { 7, 220 } } },
        { 2, 101, { { 4, 137 }, { 2, 145 } } },
        { 2, 127, { { 9, 223 }, { 0, 231 } } },
    };
    static const StatusRow fullGear[] = {
        { 5,  63, { { 1, 104 }, { 2, 112 }, { 0, 120 }, { 4, 128 }, { 5, 136 } } },
        { 5,  82, { { 9, 148 }, { 8, 156 }, { 7, 164 }, { 6, 172 }, { 3, 180 } } },
        { 4, 109, { { 4, 113 }, { 0, 121 }, { 3, 129 }, { 2, 137 } } },
        { 4, 143, { { 8, 167 }, { 7, 175 }, { 5, 183 }, { 6, 191 } } },
    };
    static const StatusRow characterWeight[] = {
#if VERSION_JP
        { 3, 137, { { 6, 188 }, { 7, 196 }, { 4, 212 } } },
        { 4, 137, { { 2, 180 }, { 9, 188 }, { 7, 196 }, { 8, 212 } } },
        { 4, 137, { { 2, 180 }, { 9, 188 }, { 7, 196 }, { 9, 212 } } },
#else
        { 4, 137, { { 1, 180 }, { 4, 188 }, { 8, 196 }, { 2, 212 } } },
        { 4, 137, { { 6, 180 }, { 5, 188 }, { 5, 196 }, { 1, 212 } } },
        { 2, 137, { { 0, 196 }, { 0, 212 } } },
#endif
    };
    static const StatusRow gearWeight = {
        5, 145, { { 4, 164 }, { 0, 172 }, { 5, 180 }, { 0, 188 }, { 6, 196 } },
    };

    gameState.m26C_party[SLOT] = (GameStateCharacter){
        .m3C_experience = 7654, .m40_experience2 = 54321, .m44_expToNextLevel = 876, .m48_expToNextLevel2 = 54,
        .m4C_HP = 2, .m4E_MaxHP = 65, .m50_MP = 6, .m52_MaxMP = 8,
        .m62_Level = 35, .m63_Level2 = 8,
        .m77_baseWeight = 54, .m78_weightGain = 2, .m79_weightTenths = 3, .mA0_gearNum = SLOT,
    };
    gameState.m978_gears[SLOT] = (GameStateGear){
        .m60_hp = 31, .m64_maxHp = 5841, .m38_fuel = 7, .m3A_maxFuel = 468, .m68_weight = 12345,
    };
    gameState.m978_gears[MEMBER] = (GameStateGear){
        .m60_hp = 54, .m64_maxHp = 6923, .m38_fuel = 8, .m3A_maxFuel = 357, .m68_weight = 23456,
    };

    gMenuContext = &ctx;
    for (int buffer = 0; buffer < 2; buffer++) {
        gameState.m26C_party[MEMBER] = (GameStateCharacter){
            .m3C_experience = 12340567, .m40_experience2 = 902,
            .m44_expToNextLevel = 1002003, .m48_expToNextLevel2 = 0,
            .m62_Level = 6, .m63_Level2 = 42, .mA0_gearNum = GEAR,
        };
        CHECK(checkStatusLevelsAndExperience(SLOT, 0, buffer) == 0);
        CHECK(checkStatusLevelsAndExperience(SLOT, 1, buffer) == 0);

        gameState.m26C_party[MEMBER] = (GameStateCharacter){
            .m4C_HP = 7, .m4E_MaxHP = 40, .m50_MP = 3, .m52_MaxMP = 9, .mA0_gearNum = GEAR,
        };
        gameState.m978_gears[GEAR] = (GameStateGear){
            .m60_hp = 86, .m64_maxHp = 7304, .m38_fuel = 5, .m3A_maxFuel = 209,
        };
        CHECK(checkStatusBuffer(SLOT, 0, buffer, shortCharacter) == 0);
        CHECK(checkStatusBuffer(SLOT, 1, buffer, shortGear) == 0);

        gameState.m26C_party[MEMBER] = (GameStateCharacter){
            .m4C_HP = 306, .m4E_MaxHP = 857, .m50_MP = 42, .m52_MaxMP = 90, .mA0_gearNum = GEAR,
        };
        gameState.m978_gears[GEAR] = (GameStateGear){
            .m60_hp = 12045, .m64_maxHp = 98763, .m38_fuel = 4032, .m3A_maxFuel = 8756,
        };
        CHECK(checkStatusBuffer(SLOT, 0, buffer, fullCharacter) == 0);
        CHECK(checkStatusBuffer(SLOT, 1, buffer, fullGear) == 0);

        /* An extra digit before each window must stay hidden. */
        gameState.m26C_party[MEMBER] = (GameStateCharacter){
            .m4C_HP = 1306, .m4E_MaxHP = 2857, .m50_MP = 142, .m52_MaxMP = 290, .mA0_gearNum = GEAR,
        };
        gameState.m978_gears[GEAR] = (GameStateGear){
            .m60_hp = 312045, .m64_maxHp = 498763, .m38_fuel = 14032, .m3A_maxFuel = 28756,
        };
        CHECK(checkStatusBuffer(SLOT, 0, buffer, fullCharacter) == 0);
        CHECK(checkStatusBuffer(SLOT, 1, buffer, fullGear) == 0);

        gameState.m26C_party[MEMBER] = (GameStateCharacter){
            .m77_baseWeight = 63, .m78_weightGain = 4, .m79_weightTenths = 4, .mA0_gearNum = GEAR,
        };
        gameState.m978_gears[GEAR].m68_weight = 40506;
        CHECK(checkStatusWeight(SLOT, 0, buffer, &characterWeight[0]) == 0);
        CHECK(checkStatusWeight(SLOT, 1, buffer, &gearWeight) == 0);

        /* One tenth apart, on either side of the US product's 16-bit wrap. */
        gameState.m26C_party[MEMBER].m77_baseWeight = 250;
        gameState.m26C_party[MEMBER].m78_weightGain = 47;
        gameState.m26C_party[MEMBER].m79_weightTenths = 8;
        CHECK(checkStatusWeight(SLOT, 0, buffer, &characterWeight[1]) == 0);
        gameState.m26C_party[MEMBER].m79_weightTenths = 9;
        CHECK(checkStatusWeight(SLOT, 0, buffer, &characterWeight[2]) == 0);
    }
    gMenuContext = &menuContext;
    return 0;
}

static int checkStatusNames(int alt, int hidden, int buffer, int x, int y) {
    static MenuContext_330 items = { .mB8_computedStats = { 1, 2, 3, 4, 5, 6, 7 } };
    static MenuContext_33C flags;
    static MenuContext ctx = { .m330_itemData = &items, .m33C_drawFlags = &flags, .m35C_selectedStats = &statusStats };
    static u32 fonts[2];
    static const struct {
        int dx, dy;
        int glyph[2];
    } names[] = {
        { -3,  1, { 101, 108 } },
        {  5,  8, { 102, 109 } },
        { 11, 19, { 103, 110 } },
        { -7, 27, { 104, 111 } },
        { 13, 34, { 105, 112 } },
        {  9, 46, { 106, 113 } },
        {  2, 53, { 107 } },
    };
    static const POLY_FT4 seed[2] = {
        { .code = 0x2D, .r0 = 1, .g0 = 2, .b0 = 3, .x0 = 17, .y0 = 28, .x1 = 51, .y3 = 61 },
        { .code = 0x2F, .r0 = 4, .g0 = 5, .b0 = 6, .x0 = 23, .y0 = 34, .x1 = 59, .y3 = 73 },
    };
    static const SVECTOR unused[4] = { { 1, 2, 3, 4 }, { 5, 6, 7, 8 }, { 9, 10, 11, 12 }, { 13, 14, 15, 16 } };
    const int rows = hidden ? 6 : 7;
    const int length = hidden ? 384 : 448;
    MenuContext* saved = gMenuContext;

    ctx.m2DC_font = &fonts[buffer];
    ctx.m308_oddOrEven = buffer;
    flags.m8_drawCurrentSelectedCharacterStats = 0;
    statusStats.m32F1_oddOrEven = 1 - buffer;
    statusStats.m32F3_0Length = 13;
    for (int i = 0; i < 448; i++) {
        memcpy(statusStats.m0_polys[i], seed, sizeof(seed));
        memcpy(statusStats.m2420_vertex[i], unused, sizeof(unused));
    }
    glyphCallCount = 0;
    gMenuContext = &ctx;
    setupStatusMenuForCharacter3Sub2(0, alt, 0, hidden);
    gMenuContext = saved;

    /* All names come first, then one digit per visible row. */
    CHECK(glyphCallCount == 2 * rows);
    for (int row = 0; row < rows; row++) {
        const GlyphCall* call = &glyphCalls[row];
        CHECK(call->polys == &statusStats.m0_polys[64 * row]);
        CHECK(call->glyph == names[row].glyph[hidden]);
        CHECK(call->x == x + names[row].dx);
        CHECK(call->y == y + names[row].dy);
        CHECK(call->font == &fonts[buffer]);
        CHECK(call->buffer == buffer);
        CHECK(call->scale == 0x1000);
        CHECK(glyphCalls[rows + row].glyph == row + 1);
        CHECK(glyphCalls[rows + row].polys == &statusStats.mEB0_polys[row][0]);
    }
    CHECK(statusStats.m32F3_0Length == length);
    CHECK(flags.m8_drawCurrentSelectedCharacterStats == 1);
    CHECK(statusStats.m32F1_oddOrEven == buffer);
    for (int i = 0; i < 448; i++) {
        const POLY_FT4* pair = statusStats.m0_polys[i];
        CHECK(memcmp(&pair[1 - buffer], &seed[1 - buffer], sizeof(*pair)) == 0);
        if (i >= length) {
            CHECK(memcmp(&pair[buffer], &seed[buffer], sizeof(*pair)) == 0);
            CHECK(memcmp(statusStats.m2420_vertex[i], unused, sizeof(unused)) == 0);
            continue;
        }
        POLY_FT4 p = statNamePoly(i);
        int tinted = (i / 64) & 1;
        CHECK(pair[buffer].code == (tinted ? 0x2C : p.code));
        CHECK(pair[buffer].r0 == (tinted ? 64 : p.r0));
        CHECK(pair[buffer].g0 == (tinted ? 64 : p.g0));
        CHECK(pair[buffer].b0 == (tinted ? 64 : p.b0));
        CHECK(checkStatusVerts(statusStats.m2420_vertex[i], p) == 0);
    }
    return 0;
}

int main(void) {
    enum { DOWN = 0, UP = 1 };

    CHECK(findNextPartySlot(0, DOWN, 0) == 2); /* skip slot 1 */
    CHECK(findNextPartySlot(2, DOWN, 0) == 0); /* wrap forward */
    CHECK(findNextPartySlot(2, UP, 0) == 0);   /* skip slot 1 */
    CHECK(findNextPartySlot(0, UP, 0) == 2);   /* wrap backward */

    drawFlags.m30_partyMemberId[0] = 0xFF;
    drawFlags.m30_partyMemberId[1] = 2;
    drawFlags.m30_partyMemberId[2] = 0xFF;
    CHECK(findNextPartySlot(1, DOWN, 0) == 1);
    CHECK(findNextPartySlot(1, UP, 0) == 1);

    u16 first[8] = { 1, 2, 3, 4, 5, 6, 50000, 65535 };
    u16 second[8] = { 7, 8, 9, 10, 11, 12, 40000, 65534 };
    CHECK(computeStatsMax(0, first, second) == 50000);

    first[6] = 40000;
    second[6] = 50000;
    CHECK(computeStatsMax(0, first, second) == 50000);

    u16 zeroFirst[7] = { 0 };
    u16 zeroSecond[7] = { 0 };
    CHECK(computeStatsMax(0, zeroFirst, zeroSecond) == 0);

    static const struct {
        u16 value;
        u16 candidate;
        s32 max;
        s32 expected[7];
    } scalingCases[] = {
        { 3, 5, 7, { 3, 5, 2, 26, 17, 2, 0xE3 } },
        { 5, 3, 7, { 5, 3, 2, 45, 17, 3, 0xE5 } },
        { 3, 3, 7, { 3, 3, 0, 26,  0, 2, 0xE3 } },
    };

    for (unsigned i = 0; i < sizeof(scalingCases) / sizeof(scalingCases[0]); i++) {
        scaledStatsVar0 = -1;
        scaledStatsVar1 = -2;
        scaledStatsVar2 = -3;
        scaledStatsVar3 = -4;
        scaledStatsVar4 = -5;
        scaledStatsVar5 = 0xFE;
        scaledStatsVar6 = 0xFF;

        scaleStatsForMax(scalingCases[i].value, scalingCases[i].candidate, scalingCases[i].max);

        const s32* expected = scalingCases[i].expected;
        CHECK(scaledStatsVar0 == expected[0]);
        CHECK(scaledStatsVar1 == expected[1]);
        CHECK(scaledStatsVar2 == expected[2]);
        CHECK(scaledStatsVar3 == expected[3]);
        CHECK(scaledStatsVar4 == expected[4]);
        CHECK(scaledStatsVar5 == expected[5]);
        CHECK(scaledStatsVar6 == expected[6]);
    }

    if (checkStatDigitsColor() || checkStatsPolyG4() || checkFreeCharacterSwitchArrows()) {
        return 1;
    }
    CHECK(checkCharacterInfoCard() == 0);
    CHECK(checkStatusDigits() == 0);
    for (int hidden = 0; hidden < 2; hidden++) {
        for (int buffer = 0; buffer < 2; buffer++) {
            CHECK(checkStatusNames(0, hidden, buffer, 152, 38) == 0);
            CHECK(checkStatusNames(1, hidden, buffer, 128, 144) == 0);
        }
    }

    printf("menu item recipient: %d checks passed\n", checks);
    return 0;
}
