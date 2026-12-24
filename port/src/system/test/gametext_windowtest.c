/* The size of a field window that grows to its text (system/gametext.c, pcGameTextWindow; a pack's windows=grow) is
 * that of the text asked for: a text that gets another one's address after a load, a name that became longer, texts
 * asked in turn, the most a window may be wide. Also the running font (runningFont): asked for before the game has its
 * font, and refused when the game's is not its disc's. gametext.c is included whole; the font, the field's table, the
 * pack and the state are made up here, no disc. */
#define gtImageFont discFont /* the disc's font is the made-up one (below) */
#include "../gametext.c"
#undef gtImageFont

static int checks, failures;
#include "test/check.h"

/* ---- what gametext.c calls ---------------------------------------------------------------- */

GameState gameState;
s32 fieldMapNumber = 7;
u8* rawFieldDialogBundle;
u16 crossedBoxGlyph[12];

int cdBootDiscNumber(void) { return 1; }
const char* cdSwapPath(int which) { (void)which; return NULL; }
const char* regionalSourcePath(int disc) { (void)disc; return NULL; }
void regionalSetPackCaptionReader(RegionalPackCaption reader) { (void)reader; }
int gameplayModOnDisc(void) { return 0; }
static u8* gameFont; /* the game's font in memory: none yet */
u8* getFontData(void) { return gameFont; }
u32* getTextBundle(void) { return NULL; } /* no text here names a string bank */
u8* getDeathblowName(s32 bank, s32 idx) { (void)bank; (void)idx; return NULL; }
u8* getWeaponName(s32 idx) { (void)idx; return NULL; }
u8* getTextBank24String(s32 idx) { (void)idx; return NULL; }
u8* getTextBank25String(s32 idx) { (void)idx; return NULL; }

/* gtImageFont: a copy of the made-up font, the caller's to free. */
static const uint8_t* madeFont;
static int madeFontSize, fontReads;
uint8_t* discFont(GtImage* image, int* size) {
    (void)image;
    fontReads++;
    uint8_t* copy = malloc((size_t)madeFontSize);
    if (copy == NULL) abort();
    memcpy(copy, madeFont, (size_t)madeFontSize);
    *size = madeFontSize;
    return copy;
}

/* A state in memory, its chunks one after the other (savestate.c's format aside). */
struct XgState {
    int loading;
    size_t at;
    unsigned char bytes[1 << 16];
};
int xgStateLoading(const XgState* s) { return s->loading; }
void xgStateIo(XgState* s, const char* tag, void* p, size_t n) {
    (void)tag;
    if (n > sizeof s->bytes - s->at) abort();
    if (s->loading) memcpy(p, s->bytes + s->at, n);
    else memcpy(s->bytes + s->at, p, n);
    s->at += n;
}
size_t xgStateLen(XgState* s, const char* tag, size_t n) {
    xgStateIo(s, tag, &n, sizeof n);
    return n;
}
static XgState state;
static void stateSave(void) {
    memset(&state, 0, sizeof state);
    gametextStateIo(&state);
}
static void stateLoad(void) {
    state.loading = 1;
    state.at = 0;
    gametextStateIo(&state);
}

/* ---- the font, the table and the pack ----------------------------------------------------- */

#define UNITS 2 /* every glyph the texts use is a narrow one */
#define FONT_GLYPHS 4096

enum { SHORT, LONGER, NAMED, FIRST, SECOND, WIDE, WIDE_ON_DISC, TEXTS };
static const struct {
    const char* text;
    int width, height; /* the disc's, and the pack's w= h= */
} texts[TEXTS] = {
    [SHORT] = {"One line", 6, 1},
    [LONGER] = {"The longer of two lines\nand the other", 6, 1},
    [NAMED] = {"<name 0>", 4, 1},
    [FIRST] = {"A first text", 6, 1},
    [SECOND] = {"A second text\nof three\nlines", 6, 1},
    [WIDE] = {"This line is wider than a window may ever be", 6, 1},
    [WIDE_ON_DISC] = {"This line is wider than the window on the disc", 70, 1},
};

static u8 table[256];
static void put16(u8* p, int v) {
    p[0] = (u8)v;
    p[1] = (u8)(v >> 8);
}

static int makeFont(void) {
    static uint8_t font[14 + FONT_GLYPHS * 22];
#ifdef VERSION_JP
    const int lead = 0xF8;
#else
    const int lead = 0xFE;
#endif
    int count;
    CHECK(gtFontUnicode(THIS_REGION, &count) != NULL && count <= FONT_GLYPHS);
    put16(font + 2, 14);
    put16(font + 4, lead);
    put16(font + 6, (lead - 0x10) * 22);
    put16(font + 8, lead - 0x10); /* all of the one-byte codes narrow */
    put16(font + 10, 256);        /* the first lead's page too */
    put16(font + 12, 0x10);
    fonts.runningTried = 1;
    fonts.runningData = font;
    fonts.runningSize = 14 + count * 22;
    CHECK(gtFontParse(font, fonts.runningSize, &fonts.running));
    return 0;
}

/* The field's table: the last entry's number, the offsets, the window sizes, then the texts (empty here). */
static int makeField(void) {
    int sizes = 4 + TEXTS * 2, at = sizes + TEXTS * 2;
    CHECK(at + TEXTS <= (int)sizeof table);
    put16(table, TEXTS - 1);
    for (int i = 0; i < TEXTS; i++) {
        put16(table + 4 + i * 2, at + i);
        table[sizes + i * 2] = (u8)texts[i].width;
        table[sizes + i * 2 + 1] = (u8)texts[i].height;
    }
    rawFieldDialogBundle = table;
    fields = calloc(1, sizeof(*fields));
    CHECK(fields != NULL);
    fieldCount = fieldCap = 1;
    fields[0].disc = 1;
    fields[0].field = fieldMapNumber;
    fields[0].known = 1;
    fields[0].retail = gtFingerprint(table, -1);
    return 0;
}

static int writePack(const char* ini, const char* field) {
    FILE* file = fopen(ini, "wb");
    CHECK(file != NULL);
    fputs("name=Window test\nrelease=" THIS_REGION "\nwindows=grow\n", file);
    CHECK(fclose(file) == 0);
    file = fopen(field, "wb");
    CHECK(file != NULL);
    for (int i = 0; i < TEXTS; i++)
        fprintf(file, "@@ field/1/%d/%d w=%d h=%d\n%s\n", (int)fieldMapNumber, i, texts[i].width, texts[i].height,
                texts[i].text);
    CHECK(fclose(file) == 0);
    return 0;
}

static int setName(const char* name) {
    GtEncode enc = {.to = &fonts.running};
    enc.toUni = gtFontUnicode(THIS_REGION, &enc.toUniCount);
    CHECK(gtPackEncode(name, &enc, gameState.m0_names[0], sizeof gameState.m0_names[0]) > 0);
    return 0;
}

/* ---- the checks --------------------------------------------------------------------------- */

/* Where the game has the text (the arena's entry the window measured). */
static const u8* textAt(int index) {
    char key[64];
    snprintf(key, sizeof key, "field/1/%d/%d", (int)fieldMapNumber, index);
    const char* text = packFind(GT_DIALOGUE, key, NULL, NULL);
    return text != NULL ? packEncoded(GT_DIALOGUE, text, 1) : NULL;
}

static void expectSize(const char* what, int index, int width, int height) {
    int w = pcGameTextWindow(table, index, 0), h = pcGameTextWindow(table, index, 1);
    printf("%s: %d x %d (expected %d x %d)\n", what, w, h, width, height);
    EXPECTF(w == width, "%s: width %d, not %d", what, w, width);
    EXPECTF(h == height, "%s: height %d, not %d", what, h, height);
}

/* A text new after a load gets the address of the first one added after the save. */
static int afterLoad(void) {
    stateSave();
    uint32_t used = arenaUsed;
    expectSize("1 before the load", SHORT, UNITS * 8, 1);
    const u8* before = textAt(SHORT);
    CHECK(before != NULL && arenaUsed > used);
    stateLoad();
    CHECK(arenaUsed == used);
    expectSize("1 another text after it", LONGER, UNITS * 23, 2);
    CHECK(textAt(LONGER) == before); /* else this case shows nothing */
    return 0;
}

/* The same text, the name in it longer than when it was last measured. */
static int afterRename(void) {
    CHECK(setName("Abc") == 0);
    expectSize("2 a name", NAMED, UNITS * 3, 1);
    const u8* before = textAt(NAMED);
    CHECK(setName("Abcdefgh") == 0);
    expectSize("2 the longer name", NAMED, UNITS * 8, 1);
    CHECK(before != NULL && textAt(NAMED) == before);
    return 0;
}

static void inTurn(void) {
    expectSize("3 the first text", FIRST, UNITS * 12, 1);
    expectSize("3 the second", SECOND, UNITS * 13, 3);
    expectSize("3 the first again", FIRST, UNITS * 12, 1);
}

/* At most 55 units, or the disc's width when that is more. */
static void widest(void) {
    expectSize("4 a line too wide", WIDE, 55, 1);
    expectSize("4 one the disc has wider", WIDE_ON_DISC, 70, 1);
}

/* Asked before the game has its font (an export from the pre-game menu): no font then, the disc's once it is there. */
static void beforeTheGame(void) {
    gameFont = NULL;
    EXPECT(runningFont() == NULL);
    gameFont = (u8*)madeFont;
    EXPECT(runningFont() != NULL);
    EXPECT(gameTextFontSpells("A") == 1);
}

/* The game's font is not its disc's: refused once, not looked at again. */
static void anotherFont(void) {
    static u8 header[14];
    memcpy(header, madeFont, sizeof header);
    header[0] ^= 1;
    gameFont = header;
    fontReads = 0;
    EXPECT(runningFont() == NULL);
    EXPECT(fontReads == 1);
    EXPECT(runningFont() == NULL);
    EXPECT(fontReads == 1);
}

/* The two above, each with no font read yet and a disc in the drive; the window cases' font is put back after. */
static void runningFontCases(void) {
    static void (*const cases[])(void) = {beforeTheGame, anotherFont};
    static unsigned char keptFonts[sizeof fonts];
    static char disc; /* only its address is used */
    GtImage* keptImage = retail.image[0];
    int keptTried = retail.tried[0];
    memcpy(keptFonts, &fonts, sizeof fonts);
    madeFont = fonts.runningData;
    madeFontSize = fonts.runningSize;
    retail.tried[0] = 1;
    retail.image[0] = (GtImage*)&disc;
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        memset(&fonts, 0, sizeof fonts);
        cases[i]();
        free(fonts.runningData);
    }
    memcpy(&fonts, keptFonts, sizeof fonts);
    retail.tried[0] = keptTried;
    retail.image[0] = keptImage;
    gameFont = NULL;
}

static int allCases(void) {
    CHECK(makeFont() == 0);
    runningFontCases();
    CHECK(makeField() == 0);
    gameTextInit();
    cfg.source[GT_DIALOGUE] = GT_SOURCE_PACK;
    snprintf(cfg.pack[GT_DIALOGUE], sizeof cfg.pack[GT_DIALOGUE], "windows");
    CHECK(afterLoad() == 0);
    CHECK(afterRename() == 0);
    inTurn();
    widest();
    return 0;
}

int main(void) {
    char* cwd = SDL_GetCurrentDirectory();
    CHECK(cwd != NULL);
    char dir[1024], pack[1100], ini[1200], field[1200];
    snprintf(dir, sizeof dir, "%sxg-gametext_windowtest-%u", cwd, (unsigned)SDL_GetTicksNS());
    SDL_free(cwd);
    snprintf(pack, sizeof pack, "%s/windows", dir);
    snprintf(ini, sizeof ini, "%s/pack.ini", pack);
    snprintf(field, sizeof field, "%s/field.txt", pack);
    CHECK(SDL_setenv_unsafe("XG_SETTINGS", "none", 1) == 0 && SDL_setenv_unsafe("XG_PACK_DIR", dir, 1) == 0);
    CHECK(SDL_CreateDirectory(pack));

    int stopped = writePack(ini, field) || allCases();

    SDL_RemovePath(ini);
    SDL_RemovePath(field);
    SDL_RemovePath(pack);
    SDL_RemovePath(dir);
    CHECK(!SDL_GetPathInfo(dir, NULL));
    if (stopped || failures) {
        fprintf(stderr, "gametext_windowtest: %d of %d checks failed\n", failures + stopped, checks);
        return 1;
    }
    printf("gametext_windowtest: %d checks passed\n", checks);
    return 0;
}
