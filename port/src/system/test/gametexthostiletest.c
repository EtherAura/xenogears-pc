/* The game text arena and proportional printer (gametext.c) and the glyph snapshot bank (gametext_font.c) from a
 * hostile state (system/test/statehostile.h): the arena's bytes and entry table, the windows' pens, and the saved
 * glyphs' widths.
 *
 * Both files are included whole and unused disc/pack helpers are collected by the linker (GC). After each load the
 * restored texts, pens and glyph snapshots are used as the dialog printer uses them. */
#include "../gametext.c"
#define rd16 fontRd16
#include "../gametext_font.c"
#undef rd16

#include "statehostile.h"
#include "cd/test/statesame.h"

static int checks, failures;
static uint64_t seed;
static int situation;
#define CHECK_CONTEXT \
    fprintf(stderr, "situation %d, seed %llu, %s changed: ", situation, (unsigned long long)seed, hostileChanged)
#include "test/check.h"

/* ---- minimal stubs for what gametextStateIo and the printer call ------------------------------------------------- */

GameState gameState;
s32 fieldMapNumber = 1;
u8* rawFieldDialogBundle;
u16 crossedBoxGlyph[12];

int cdBootDiscNumber(void) { return 1; }
const char* cdSwapPath(int which) { return (void)which, NULL; }
const char* regionalSourcePath(int disc) { return (void)disc, NULL; }
void regionalSetPackCaptionReader(RegionalPackCaption reader) { (void)reader; }
int gameplayModOnDisc(void) { return 0; }
u8* getFontData(void) { return NULL; }
u32* getTextBundle(void) { return NULL; }
u8* getDeathblowName(s32 bank, s32 idx) { return (void)bank, (void)idx, NULL; }
u8* getWeaponName(s32 idx) { return (void)idx, NULL; }
u8* getTextBank24String(s32 idx) { return (void)idx, NULL; }
u8* getTextBank25String(s32 idx) { return (void)idx, NULL; }
u8* getDialogParamPointer(u8* table, s32 index) { return (void)index, table; }
const char* settingsGet(const char* key) { return (void)key, NULL; }
int settingsBool(const char* key, int def) { return (void)key, def; }
void settingsSet(const char* key, const char* value) { (void)key, (void)value; }
void settingsSetInt(const char* key, int value) { (void)key, (void)value; }
int settingsSave(void) { return 1; }
void settingsDescribe(const char* key, const char* comment) { (void)key, (void)comment; }
int gtNamesChosen(void) { return 0; }
const char* gtPartyName(int member) { (void)member; return ""; }
int gtNamesActive(void) { return 0; }
void gtNamesForget(void) {}
void gtNamesSetDisc(int release) { (void)release; }
unsigned gtNamesId(void) { return 0; }
int gtNamesApply(const uint8_t* text, unsigned scope, const GtNamesCodec* codec, uint8_t* out, int cap) {
    return (void)text, (void)scope, (void)codec, (void)out, (void)cap, 0;
}
int gtImageMegeraRussian(const GtImage* image) { return (void)image, 0; }
int gtImageAtelierFrench(const GtImage* image) { return (void)image, 0; }
int gtImageJ2cChinese(const GtImage* image) { return (void)image, 0; }
GtImage* gtImageOpen(const char* path, char* why, size_t size) { return (void)path, (void)why, (void)size, NULL; }
void gtImageClose(GtImage* image) { (void)image; }
const char* gtImagePath(const GtImage* image) { return (void)image, ""; }
const char* gtImageRegion(const GtImage* image) { return (void)image, "US"; }
int gtImageDisc(const GtImage* image) { return (void)image, 1; }
uint8_t* gtImageFont(GtImage* image, int* size) { return (void)image, (void)size, NULL; }
void gtImageFontWidths(const GtImage* image, GtFont* font) { (void)image, (void)font; }
GtPack* gtPackLoad(const char* id, char* why, size_t size) { return (void)id, (void)why, (void)size, NULL; }
void gtPackFree(GtPack* pack) { (void)pack; }
const char* gtPackName(const GtPack* pack) { return (void)pack, ""; }
const char* gtPackMovieCaption(const GtPack* pack, int jp, int disc, int clip, int frame) {
    return (void)pack, (void)jp, (void)disc, (void)clip, (void)frame, NULL;
}
const GtFont* gtPackOwnFont(const GtPack* pack, const uint16_t** uni) { return (void)pack, (void)uni, NULL; }
int cdFindImageBeside(const char* path, const char* region, int disc, char* out, size_t size) {
    return (void)path, (void)region, (void)disc, (void)out, (void)size, 0;
}
void pcGlyphClearColumns(const void* image, int stride, int odd, int first, int last) {
    (void)image, (void)stride, (void)odd, (void)first, (void)last;
}
void pcGlyphProportional(const void* image, int stride, int x, int width, int odd, const unsigned char* indices) {
    EXPECT(image != NULL && indices != NULL && stride > 0 && x >= 0 && width >= 1 && width <= 14 && x + width <= stride * 4);
    (void)odd;
}

/* ---- synthetic font and game windows ----------------------------------------------------------------------------- */

enum { EMPTY, PROPORTIONAL, MIXED, SITUATIONS };

static uint8_t windows[4][64]; /* the game's dialog windows */
static uint8_t runningFontData[14 + 300 * 22];
static uint8_t bankFontData[14 + 80 * 22];
static GtFont bankFont;
static uint64_t savedKeys[4];
static uint8_t savedGlyphCodes[4][3];
static int savedGlyphCount;

static void put16(uint8_t* p, int v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void initFonts(void) {
    memset(runningFontData, 0, sizeof runningFontData);
    put16(runningFontData + 2, 14);
    put16(runningFontData + 4, 0xFE);
    put16(runningFontData + 6, (0xFE - 0x10) * 22);
    put16(runningFontData + 8, 128); /* first 128 narrow, rest wide */
    put16(runningFontData + 10, 0);
    put16(runningFontData + 12, 0x10);
    /* Glyph 0 (' '): blank; glyphs 1..299: inked patterns. */
    for (int g = 1; g < 300; g++) {
        uint8_t* dst = runningFontData + 14 + g * 22;
        for (int r = 1; r < 10; r++) {
            dst[r * 2] = (uint8_t)(0x3C ^ (g & 0x18));
            dst[r * 2 + 1] = (g >= 128) ? 0xC0 : 0x00;
        }
    }
    fonts.runningTried = 1;
    fonts.runningData = runningFontData;
    fonts.runningSize = (int)sizeof runningFontData;
    EXPECT(gtFontParse(runningFontData, fonts.runningSize, &fonts.running));

    memset(bankFontData, 0, sizeof bankFontData);
    put16(bankFontData + 2, 14);
    put16(bankFontData + 4, 0x50);
    put16(bankFontData + 6, (0x50 - 0x10) * 22);
    put16(bankFontData + 8, 32); /* 0..31 narrow (width 2), 32..63 wide (width 3) */
    put16(bankFontData + 10, 0);
    put16(bankFontData + 12, 0x10);
    for (int g = 0; g < 64; g++) {
        uint8_t* dst = bankFontData + 14 + g * 22;
        for (int r = 1; r < 10; r++) {
            dst[r * 2] = (uint8_t)(0x18 + (g & 0x3F));
            dst[r * 2 + 1] = (g >= 32) ? 0xE0 : 0x00;
        }
    }
    EXPECT(gtFontParse(bankFontData, (int)sizeof bankFontData, &bankFont));
    gtBankSetFont(GT_BANK_OTHER, &bankFont);
}

static void resetState(void) {
    arenaUsed = arenaCount = arenaFull = 0;
    memset(arenaBytes, 0, sizeof arenaBytes);
    memset(arenaTexts, 0, sizeof arenaTexts);
    memset(arenaHash, 0, sizeof arenaHash);
    memset(printing, 0, sizeof printing);
    printingAge = 0;
    pcGameTextProportionalOn = pcGameTextWrapOn = 0;
    memset(givenLines, 0, sizeof givenLines);
    givenNext = givenLoaded = 0;
    memset(savedLines, 0, sizeof savedLines);
    savedLineCount = 0;
    glyphSnapshotCount = 0;
    memset(glyphSnapshots, 0, sizeof glyphSnapshots);
    memset(glyphSnapshotHash, 0, sizeof glyphSnapshotHash);
    savedGlyphCount = 0;
}

static void play(void) {
    static u16 lineImage[13 * 64];
    resetState();
    initFonts();
    gameTextInit();
    if (situation == EMPTY) return;

    GtLayout propWrap = {1, GT_WINDOWS_GROW, 2, 4};
    uint8_t g0[3], g1[3];
    EXPECT(gtBankEncodeGlyph(GT_BANK_OTHER, &bankFont, 5, g0) == 3);  /* narrow: width 2 */
    EXPECT(gtBankEncodeGlyph(GT_BANK_OTHER, &bankFont, 40, g1) == 3); /* wide: width 3 */
    memcpy(savedGlyphCodes[0], g0, 3);
    memcpy(savedGlyphCodes[1], g1, 3);
    savedGlyphCount = 2;

    uint8_t msg0[32] = {0x11, 0x12, 0x10, g0[0], g0[1], g0[2], 0x13, 0x10, g1[0], g1[1], g1[2], 0x14, 0x00};
    uint8_t msg1[32] = {0x15, 0x16, 0x10, 0x17, 0x18, 0x19, 0x1A, 0x00};
    savedKeys[0] = UINT64_C(0x1001);
    savedKeys[1] = UINT64_C(0x1002);
    savedKeys[2] = UINT64_C(0x1003);
    savedKeys[3] = UINT64_C(0x1004);

    u8* t0 = arenaAdd(savedKeys[0], msg0, 13, &propWrap);
    if (situation == MIXED) {
        EXPECT(arenaAdd(savedKeys[1], NULL, 0, NULL) == KEPT_TEXT); /* empty entry sharing its offset */
    }
    u8* t1 = arenaAdd(savedKeys[2], msg1, 8, &propWrap);
    EXPECT(t0 != KEPT_TEXT && t1 != KEPT_TEXT);

    pcGameTextBegin(windows[0], t0);
    pcGameTextFieldWindow(windows[0], 40);
    s16 cursor = 0;
    const u16* glyph = (const u16*)(const void*)(fonts.running.bits + 22);
    EXPECT(pcGameTextPrint(windows[0], glyph, 2, lineImage, 64, 0, &cursor, 40) == 1);
    pcGameTextBegin(windows[1], t1);
    cursor = 0;
    EXPECT(pcGameTextPrint(windows[1], glyph, 2, lineImage, 64, 0, &cursor, 40) == 1);
    savedLines[0] = (SavedLine){0, SECOND_ROOM, 1, 7, savedKeys[0], UINT64_C(0x55AA)};
    savedLineCount = 1;
}

static void io(XgState* s) {
    gametextStateIo(s);
    gametextFontStateIo(s);
    gametextLinesStateIo(s);
}

static void ranges(void) {
    EXPECT(arenaUsed <= ARENA_BYTES - ARENA_END && arenaCount <= ARENA_TEXTS);
    EXPECT(savedLineCount <= GIVEN_LINES);
    for (uint32_t i = 0; i < savedLineCount; i++) {
        EXPECT(savedLines[i].at < arenaUsed && savedLines[i].table >= SECOND_ROOM &&
               savedLines[i].table <= SECOND_PLACE && savedLines[i].line >= 0);
    }
    uint32_t at = 0;
    for (uint32_t i = 0; i < arenaCount; i++) {
        EXPECT(arenaTexts[i].at == at && arenaTexts[i].length <= arenaUsed - at);
        at += arenaTexts[i].length;
    }
    EXPECT(at == arenaUsed);
    for (int i = 0; i < 16; i++) {
        EXPECT(printing[i].pen.px >= 0 && printing[i].pen.px <= 0x4000);
        EXPECT(printing[i].pen.end >= 0 && printing[i].pen.end <= 0x4000);
        EXPECT(printing[i].spacing >= 0 && printing[i].spacing <= 0xFF);
        EXPECT(printing[i].space >= 0 && printing[i].space <= 0xFF);
    }
    EXPECT(glyphSnapshotCount <= SNAPSHOT_GLYPHS);
    for (uint32_t i = 0; i < glyphSnapshotCount; i++) {
        EXPECT(glyphSnapshots[i].width == 2 || glyphSnapshots[i].width == 3);
    }
}

/* Exercise the restored arena, proportional printer, word wrapper and glyph snapshots as dialog.c does. */
static void run(void) {
    static u16 lineImage[13 * 64];
    const u16* inked = (const u16*)(const void*)(fonts.running.bits + 22);
    const u16* blank = (const u16*)(const void*)(fonts.running.bits);

    /* Walk every restored text by key and scan until NUL, checking snapshot widths as dialog.c advances cursorX. */
    for (int k = 0; k < 4; k++) {
        u8* p = arenaFind(savedKeys[k]);
        if (p == NULL || p == KEPT_TEXT) continue;
        EXPECT(p >= arenaBytes && p < arenaBytes + ARENA_BYTES);
        int walked = 0;
        for (const u8* s = p; *s != 0 && walked < 4096; walked++) {
            if (s[0] == 0xFF && s[1] >= 0xC0 && s[1] < 0xFF) {
                u16 w = 0;
                if (pcGameTextGlyph(s, &w) != NULL) {
                    s16 cur = 10;
                    s16 next = (s16)(cur + (s32)w);
                    EXPECT(next >= cur && next <= cur + 3);
                }
                s += 3;
            } else {
                s++;
            }
        }
        EXPECT(p + walked <= arenaBytes + ARENA_BYTES);
    }

    /* Check all active printing slots with their loaded pens (matching cursor so pcGameTextPrint keeps the pen). */
    for (int i = 0; i < 16; i++) {
        const void* win = printing[i].window;
        if (win == NULL) continue;
        s16 cursor = (s16)printing[i].cursor;
        if (printing[i].on) {
            /* Inked glyph, blank glyph (exercises space * 3 / 2), and NULL button glyph (exercises pen.px/end + 3). */
            s16 c1 = cursor;
            pcGameTextPrint(win, inked, 2, lineImage, 64, 0, &c1, 55);
            s16 c2 = (s16)printing[i].cursor;
            pcGameTextPrint(win, blank, 3, lineImage, 64, 0, &c2, 55);
            s16 c3 = (s16)printing[i].cursor;
            pcGameTextPrint(win, NULL, 2, lineImage, 64, 0, &c3, 55);
        }
        if (printing[i].wrap) {
            uint8_t sample[] = {0x10, 0x11, 0x12, 0x13, 0x14, 0x00};
            u8* ptr = sample;
            s16 cw = cursor > 0 && cursor <= 55 ? cursor : 10;
            pcGameTextWrap(win, &ptr, &cw, 55);
        }
        pcGameTextPrintWidth(win, 55);
    }

    /* Query saved snapshot codes directly as dialog.c does. */
    for (int i = 0; i < savedGlyphCount; i++) {
        u16 w = 0;
        const u16* rows = pcGameTextGlyph(savedGlyphCodes[i], &w);
        if (rows != NULL) {
            s16 cur = 0;
            s16 next = (s16)(cur + (s32)w);
            EXPECT(w >= 2 && w <= 3 && next >= 2 && next <= 3);
            int a, b;
            gtGlyphInk(rows, &a, &b);
        }
    }

    /* Add a fresh text and glyph after the load. */
    uint8_t extra[] = {0x11, 0x12, 0x00};
    GtLayout prop = {1, GT_WINDOWS_GROW, 2, 4};
    u8* added = arenaAdd(UINT64_C(0x9000) + seed, extra, 3, &prop);
    if (added != KEPT_TEXT) {
        pcGameTextBegin(windows[2], added);
        s16 cur = 0;
        pcGameTextPrint(windows[2], inked, 2, lineImage, 64, 0, &cur, 40);
    }
    uint8_t code[3];
    gtBankEncodeGlyph(GT_BANK_OTHER, &bankFont, 10, code);
}

static void loaded(int in) {
    if (!in) return;
    ranges();
    run();
}

int main(void) {
    static const int nums[] = {INT32_MIN, -1000, -1, 0, 1, 2, 3, 255, 256, 0x4000, 0x4001, INT32_MAX};
    static const size_t penOffs[] = {
        offsetof(__typeof__(printing[0]), pen.px),
        offsetof(__typeof__(printing[0]), pen.end),
        offsetof(__typeof__(printing[0]), spacing),
        offsetof(__typeof__(printing[0]), space),
    };

    hostileMemory(windows, sizeof windows);
    hostilePointer("printing", offsetof(__typeof__(printing[0]), window), sizeof printing[0]);

    for (situation = 0; situation < SITUATIONS; situation++) {
        seed = 0;
        play();
        EXPECT(stateSame(io));
        ranges();
        hostileTake(io);
        EXPECT(hostileLoad(io, 0));
        loaded(1);
        for (int i = 0; i < 400; i++) {
            seed = (uint64_t)situation * 100000 + (uint64_t)i + 1;
            loaded(hostileLoad(io, seed));
        }
        /* Targeted mutations of pen fields on slot 0. */
        for (size_t f = 0; f < sizeof penOffs / sizeof penOffs[0]; f++) {
            for (size_t k = 0; k < sizeof nums / sizeof nums[0]; k++) {
                seed = 500000 + (uint64_t)situation * 10000 + f * 100 + k;
                loaded(stateWith(io, "printing", penOffs[f], &nums[k], sizeof nums[0]));
            }
        }
        if (situation != EMPTY) {
            /* Targeted mutations of arenaTexts[0].at, .length and glyphSnapshots[0].width. */
            static const uint32_t badU32[] = {0, 1, 100, ARENA_BYTES, UINT32_MAX};
            for (size_t k = 0; k < sizeof badU32 / sizeof badU32[0]; k++) {
                seed = 700000 + (uint64_t)situation * 100 + k;
                loaded(stateWith(io, "texts", offsetof(ArenaText, at), &badU32[k], sizeof badU32[0]));
                loaded(stateWith(io, "texts", offsetof(ArenaText, length), &badU32[k], sizeof badU32[0]));
            }
            static const uint16_t badW[] = {0, 1, 2, 3, 4, 100, 0x8000, 0xFFFF};
            for (size_t k = 0; k < sizeof badW / sizeof badW[0]; k++) {
                seed = 800000 + (uint64_t)situation * 100 + k;
                loaded(stateWith(io, "glyphs", offsetof(GlyphSnapshot, width), &badW[k], sizeof badW[0]));
            }
            /* Overflow lengths for used, text count and glyph count must be refused in the checking pass. */
            uint64_t tooBigUsed = ARENA_BYTES - ARENA_END + 1;
            uint64_t tooBigTexts = ARENA_TEXTS + 1;
            uint64_t tooBigGlyphs = SNAPSHOT_GLYPHS + 1;
            uint64_t tooBigLines = GIVEN_LINES + 1;
            seed = 900000 + (uint64_t)situation * 10;
            EXPECT(!stateWith(io, "used", 0, &tooBigUsed, sizeof tooBigUsed));
            EXPECT(!stateWith(io, "count", 0, &tooBigTexts, sizeof tooBigTexts));
            EXPECT(!stateWith(io, "lineCount", 0, &tooBigLines, sizeof tooBigLines));
            /* Second "count" chunk is gametextFontStateIo's glyph count. */
            int glyphCountIdx = -1;
            for (int c = hostileCount - 1; c >= 0; c--) {
                if (strcmp(hostileSaved[c].tag, "count") == 0) {
                    glyphCountIdx = c;
                    break;
                }
            }
            EXPECT(glyphCountIdx >= 0);
            if (glyphCountIdx >= 0) {
                uint64_t was;
                memcpy(&was, hostileSaved[glyphCountIdx].data, sizeof was);
                memcpy(hostileSaved[glyphCountIdx].data, &tooBigGlyphs, sizeof tooBigGlyphs);
                EXPECT(!hostileLoad(io, 0));
                memcpy(hostileSaved[glyphCountIdx].data, &was, sizeof was);
            }
        }
    }

    /* Duplicate keys across many zero-length texts must rebuild the hash table quickly, not quadratically. */
    situation = PROPORTIONAL;
    play();
    hostileTake(io);
    {
        uint64_t n = 32768;
        ArenaText* zeros = calloc(n, sizeof *zeros);
        EXPECT(zeros != NULL);
        int textIdx = -1, countIdx = -1, usedIdx = -1;
        for (int c = 0; c < hostileCount; c++) {
            if (usedIdx < 0 && strcmp(hostileSaved[c].tag, "used") == 0) usedIdx = c;
            if (countIdx < 0 && strcmp(hostileSaved[c].tag, "count") == 0) countIdx = c;
            if (textIdx < 0 && strcmp(hostileSaved[c].tag, "texts") == 0) textIdx = c;
        }
        EXPECT(usedIdx >= 0 && countIdx >= 0 && textIdx >= 0);
        if (usedIdx >= 0 && countIdx >= 0 && textIdx >= 0) {
            HostileChunk savedText = hostileSaved[textIdx];
            uint64_t wasUsed, wasCount, zeroUsed = 0;
            memcpy(&wasUsed, hostileSaved[usedIdx].data, 8);
            memcpy(&wasCount, hostileSaved[countIdx].data, 8);
            memcpy(hostileSaved[usedIdx].data, &zeroUsed, 8);
            memcpy(hostileSaved[countIdx].data, &n, 8);
            hostileSaved[textIdx].data = (uint8_t*)zeros;
            hostileSaved[textIdx].size = (size_t)n * sizeof *zeros;
            seed = 999999;
            loaded(hostileLoad(io, 0));
            hostileSaved[textIdx] = savedText;
            memcpy(hostileSaved[usedIdx].data, &wasUsed, 8);
            memcpy(hostileSaved[countIdx].data, &wasCount, 8);
        }
        free(zeros);
    }

    printf("gametexthostiletest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
