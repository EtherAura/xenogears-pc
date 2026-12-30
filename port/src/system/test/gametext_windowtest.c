/* The size of a field window that grows to its text (system/gametext.c, pcGameTextWindow; a pack's windows=grow) is
 * that of the text asked for: a text that gets another one's address after a load, a name that became longer, texts
 * asked in turn, the most a window may be wide. Also the running font (runningFont): asked for before the game has its
 * font, and refused when the game's is not its disc's. And the escapes' lengths where a text is measured, counted and
 * wrapped. The world map's place list can be shared by maps with different texts in a pack. gametext.c is included
 * whole. The font, tables, pack and state are made up here, no disc. */
#include "../gametext_disc.c" /* GtImage and the disc flags read on a font or state load */
static uint8_t* discFont(GtImage* image, int* size);
#define gtImageFont discFont /* the disc's font is the made-up one (below) */
#define gtNamesEntry discNamesEntry
#include "../gametext.c"
#undef gtImageFont
#undef gtNamesEntry

static int checks, failures;
#include "test/check.h"

/* ---- what gametext.c calls ---------------------------------------------------------------- */

GameState gameState;
s32 fieldMapNumber = 7;
u8* rawFieldDialogBundle;
s32 worldmapFile1;
u8 *worldmapFile1Buffer_1C, *battleEventVarDialogueBundle;
static int screen = PC_WIDE_FIELD;
int pcWideGetMode(void) { return screen; }
u16 crossedBoxGlyph[12];

int cdBootDiscNumber(void) { return 1; }
const char* cdSwapPath(int which) { (void)which; return NULL; }
const char* regionalSourcePath(int disc) { (void)disc; return NULL; }
void regionalSetPackCaptionReader(RegionalPackCaption reader) { (void)reader; }
int gameplayModOnDisc(void) { return 0; }
static int online;
int netplayActive(void) { return online; }
static u8* gameFont; /* the game's font in memory: none yet */
u8* getFontData(void) { return gameFont; }
static u32* textBundle;
u32* getTextBundle(void) { return textBundle; }
u8* getDeathblowName(s32 bank, s32 idx) { (void)bank; (void)idx; return NULL; }
u8* getWeaponName(s32 idx) { (void)idx; return NULL; }
u8* getTextBank24String(s32 idx) { (void)idx; return NULL; }
u8* getTextBank25String(s32 idx) { (void)idx; return NULL; }

/* gtImageFont returns the unpacked font even when the game loads packed glyphs. */
static const uint8_t* madeFont;
static int madeFontSize, fontReads;
static uint8_t* discFont(GtImage* image, int* size) {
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

static int writePack(const char* ini, const char* field, const char* battle, const char* world) {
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
    file = fopen(battle, "wb");
    CHECK(file != NULL);
    fputs("@@ battle/event/1/2/0\nAbcdefgh\n"
          "@@ battle/event/1/2/1\nAbcdefgh\nIjklmnop\n"
          "@@ battle/event/1/2/2\nA\nB\nC\nD\nE\n", file);
    CHECK(fclose(file) == 0);
    file = fopen(world, "wb");
    CHECK(file != NULL);
    fputs("@@ world/1/44/1\nHill\n@@ world/1/55/1\nBay\n", file);
    CHECK(fclose(file) == 0);
    return 0;
}

static int setName(const char* name) {
    GtEncode enc = {.to = &fonts.running};
    enc.toUni = gtFontUnicode(THIS_REGION, &enc.toUniCount);
    CHECK(gtPackEncode(name, &enc, gameState.m0_names[0], sizeof gameState.m0_names[0]) > 0);
    return 0;
}

/* The disc's default is deliberately different from the name in the save. */
const uint8_t* gtNamesEntry(int release, const GtSpot* spot, GtNamesCodec* codec) {
    static uint8_t codes[GT_PARTY_BYTES];
    if (release != gtNamesDisc() || spot->kind != GT_SPOT_PARTY || spot->entry != 0) return NULL;
    GtEncode enc = {.to = &fonts.running};
    enc.toUni = gtFontUnicode(THIS_REGION, &enc.toUniCount);
    if (gtPackEncode("Zed", &enc, codes, sizeof codes) <= 0) return NULL;
    *codec = (GtNamesCodec){namesDecode, namesEncode, &fonts.running};
    return codes;
}

/* ---- the checks --------------------------------------------------------------------------- */

static int compareNames(void) {
    GtEncode enc = {.to = &fonts.running};
    enc.toUni = gtFontUnicode(THIS_REGION, &enc.toUniCount);
    u8 ab[16], az[16], upper[16], prefix[16];
    CHECK(gtPackEncode("ab", &enc, ab, sizeof ab) > 0);
    CHECK(gtPackEncode("AZ", &enc, az, sizeof az) > 0);
    CHECK(gtPackEncode("AB", &enc, upper, sizeof upper) > 0);
    CHECK(gtPackEncode("a", &enc, prefix, sizeof prefix) > 0);
    CHECK(pcGameTextCompare(ab, az) < 0);
    CHECK(pcGameTextCompare(az, ab) > 0);
    CHECK(pcGameTextCompare(prefix, upper) < 0);
    CHECK(pcGameTextCompare(upper, prefix) > 0);
    CHECK(pcGameTextCompare(ab, ab) == 0);

    /* Folded ties, a control code, and a bank glyph with a zero operand. */
    int raw = memcmp(ab, upper, 1);
    CHECK(raw != 0);
    CHECK((pcGameTextCompare(ab, upper) < 0) == (raw < 0));
    CHECK((pcGameTextCompare(upper, ab) < 0) == (raw > 0));
    static const u8 control[] = {2, 0};
    static const u8 bankA[] = {0xFF, 0xC0, 0, 0x11, 0}, bankB[] = {0xFF, 0xC0, 0, 0x12, 0};
    static const u8 box[] = {0xFF, 0xFF, 0};
    CHECK(pcGameTextCompare(control, ab) < 0);
    CHECK(pcGameTextCompare(ab, control) > 0);
    CHECK(pcGameTextCompare(bankA, bankB) < 0);
    CHECK(pcGameTextCompare(box, az) > 0);
    return 0;
}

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

static int partyOverride(void) {
    static GtImage disc;
    retail.tried[0] = 1;
    retail.image[0] = releaseSeen[0].image = &disc;
    strcpy(releaseSeen[0].region, THIS_REGION);
    releaseSeen[0].is = 1;
    CHECK(gameTextNamesRelease() >= 0);
    int fei = 0;
    while (fei < gtNamesCount() && strcmp(gtNameKey(fei), "fei")) fei++;
    CHECK(fei < gtNamesCount());
    CHECK(!strcmp(gtNameSpelling(fei, GT_NAME_DISC), "Zed"));
    CHECK(setName("Abc") == 0);
    u8* saved = gameState.m0_names[0];
    u8 before[sizeof gameState.m0_names[0]];
    memcpy(before, saved, sizeof before);
    gtNameSetCustom(fei, "Abcdefgh");
    gtNameSetChoice(fei, GT_NAME_CUSTOM);
    u8* displayed = pcGameTextPartyName(0, saved);
    CHECK(displayed != saved);
    CHECK(pcGameTextPartyName(1, saved) == saved && pcGameTextPartyName(11, saved) == saved);
    expectSize("party override", NAMED, UNITS * 8, 1);
    CHECK(pcGameTextFitWidth(table, NAMED, UNITS * 3, 55) == UNITS * 8);
    CHECK(pcGameTextFitWidth(table, NAMED, UNITS * 3, 12) == 12);
    online = 1;
    /* Names inside dialogue use the saved name. Menus still use the player's choice. */
    EXPECT(pcGameTextPartyName(0, saved) == displayed);
    EXPECT(pcGameTextFitWidth(table, NAMED, UNITS * 3, 55) == UNITS * 3);
    online = 0;
    CHECK(pcGameTextPartyName(0, saved) == displayed);
    stateSave();
    gtNameSetCustom(fei, "Def");
    CHECK(pcGameTextPartyName(0, saved) != displayed);
    stateLoad();
    /* A printer can still be partway through the old name. */
    char text[32];
    CHECK(gtTextToUtf8(THIS_REGION, displayed, GT_PARTY_BYTES, text, sizeof text) && !strcmp(text, "Abcdefgh"));
    gtNameSetChoice(fei, GT_NAME_DISC);
    CHECK(pcGameTextPartyName(0, saved) == saved);
    CHECK(!memcmp(before, saved, sizeof before));
    CHECK(pcGameTextFitWidth(table, NAMED, UNITS * 3, 55) == UNITS * 3);
    expectSize("saved name again", NAMED, UNITS * 3, 1);
    return 0;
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

/* Use the same made-up font with a different cached table for each image source. */
static int battleImages(u8* battle) {
    KnownTable* k = knownTable(battle);
    CHECK(k != NULL && k->key.kind == GT_KIND_BATTLE_EVENT);
    for (int src = SRC_OTHER; src <= SRC_IMAGE; src++) {
        u8 data[] = {3, 0, 0, 0, 12, 0, 12, 0, 12, 0, 12, 0, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0};
        if (src == SRC_OTHER) data[18] = 0;
        u8* blob = malloc(sizeof data);
        k->source[src] = calloc(1, sizeof(SourceTable));
        CHECK(blob != NULL && k->source[src] != NULL);
        memcpy(blob, data, sizeof data);
        sourceTableSet(k->source[src], src, NULL, blob, sizeof data, 0);
        k->tried[src] = 1;
        fonts.src[src].data = discFont(NULL, &fonts.src[src].size);
        CHECK(gtFontParse(fonts.src[src].data, fonts.src[src].size, &fonts.src[src].font));
        fonts.src[src].tried = 1;
        cfg.source[GT_DIALOGUE] = src == SRC_OTHER ? GT_SOURCE_OTHER : GT_SOURCE_IMAGE;
        s32 rows = 1;
        int width = src == SRC_OTHER ? 12 : 14;
        CHECK(pcGameTextBattleWindow(battle, 0, 9, 63, &rows) == width && rows == 1);
        CHECK(pcGameTextString(battle, 0) != NULL);
        forgetSource(src);
    }
    return 0;
}

static int battleWindows(void) {
    /* The four entries share a disc string. The pack leaves the last one out. */
    u8 battle[] = {3, 0, 0, 0, 12, 0, 12, 0, 12, 0, 12, 0, 0x11, 0x11, 0x11, 0x11, 0x11, 0};
    int disc = 1;
    GtKey key = {GT_KIND_BATTLE_EVENT, 2, 2};
    addKnown(&disc, &key, battle, sizeof battle);
    int given = cfg.given[GT_DIALOGUE], kept = cfg.kept[GT_DIALOGUE];
    s32 rows = 2;
    CHECK(pcGameTextBattleWindow(battle, 0, 18, 63, &rows) == 18 && rows == 2);
    rows = 1;
    CHECK(pcGameTextBattleWindow(battle, 0, 9, 63, &rows) == 16 && rows == 1);
    CHECK(pcGameTextBattleWindow(battle, 0, 9, 12, &rows) == 12 && rows == 2);
    CHECK(pcGameTextBattleWindow(battle, 1, 9, 12, &rows) == 12 && rows == 4);
    CHECK(pcGameTextBattleWindow(battle, 1, 9, 13, NULL) == 13);
    rows = 1;
    CHECK(pcGameTextBattleWindow(battle, 2, 9, 63, &rows) == 9 && rows == 4);
    rows = 1;
    CHECK(pcGameTextString(battle, 3) == NULL);
    CHECK(pcGameTextBattleWindow(battle, 3, 6, 63, &rows) == 6 && rows == 1);

    /* The printer's position partway through the line survives a state load. */
    u8* line = pcGameTextString(battle, 0);
    CHECK(line != NULL && arenaAt(line) != NULL);
    CHECK(cfg.given[GT_DIALOGUE] == given + 1 && cfg.kept[GT_DIALOGUE] == kept + 1);
    u8* cursor = line + 3;
    stateSave();
    *cursor = 0;
    stateLoad();
    char tail[32];
    CHECK(gtTextToUtf8(THIS_REGION, cursor, sizeof tail, tail, sizeof tail) && !strcmp(tail, "defgh"));
    CHECK(pcGameTextString(battle, 0) == line);

    online = 1;
    CHECK(pcGameTextString(battle, 0) == NULL);
    CHECK(pcGameTextBattleWindow(battle, 0, 6, 63, &rows) == 6 && rows == 1);
    /* The same printer waits for a field choice in an online minigame. */
    EXPECT(pcGameTextString(table, SHORT) == NULL);
    EXPECT(pcGameTextWindow(table, LONGER, 0) == -1 && pcGameTextWindow(table, LONGER, 1) == -1);
    EXPECT(!pcGameTextWindowOverridesScript(table, LONGER));
    online = 0;
    CHECK(pcGameTextString(table, SHORT) != NULL);
    CHECK(pcGameTextWindowOverridesScript(table, LONGER));
    expectSize("field after the match", LONGER, UNITS * 23, 2);
    CHECK(pcGameTextString(battle, 0) == line);
    cfg.source[GT_DIALOGUE] = GT_SOURCE_DISC;
    CHECK(pcGameTextString(battle, 0) == NULL);
    CHECK(pcGameTextBattleWindow(battle, 0, 6, 63, &rows) == 6 && rows == 1);
    CHECK(battleImages(battle) == 0);
    cfg.source[GT_DIALOGUE] = GT_SOURCE_PACK;
    return 0;
}

static void expectPlace(u8* list, const char* expected) {
    GtSecondSource second;
    char name[32];
    const u8* printed = pcGameTextString(list, 1);
    const char* shown = printed && gtTextToUtf8(THIS_REGION, printed, sizeof name, name, sizeof name) ? name : "(none)";
    SecondReason result = gtSecondSource("pack:windows", 1, -1, SECOND_PLACE, 1, &second);
    const char* reading = result == SECOND_OK && second.packText ? second.packText : "(none)";
    EXPECTF(!strcmp(shown, expected), "printer for file %d gave %s, expected %s", (int)worldmapFile1, shown, expected);
    EXPECTF(!strcmp(reading, expected), "second language for file %d gave %s, expected %s",
            (int)worldmapFile1, reading, expected);
}

/* The same kernel list stays at the same address across maps. The pack names each map's places separately. */
static int worldPlaces(void) {
    static GtImage image;
    static struct {
        u32 offsets[GT_J2C_WORLD_MEMBER + 1];
        u8 list[12];
    } kernel = {{GT_J2C_WORLD_MEMBER}, {1, 0, 0, 0, 8, 0, 10, 0, 0x11, 0, 0x12, 0}};
    static u8 local[] = {1, 0, 0, 0, 8, 0, 10, 0, 0x11, 0, 0x13, 0};
    u8 event[] = {0, 0, 0, 0, 6, 0, 0x14, 0};
    int disc = 1, pair = 2, kind;
    GtKey a = {GT_KIND_WORLD, 44, 0}, b = {GT_KIND_WORLD, 55, 0}, battle = {GT_KIND_BATTLE_EVENT, 2, 4};
    addKnown(&disc, &a, kernel.list, sizeof kernel.list);
    addKnown(&disc, &b, kernel.list, sizeof kernel.list);
    addKnown(&disc, &battle, event, sizeof event);
    addKnown(&pair, &a, event, sizeof event); /* the battle table's fingerprint on another disc */
    addKnown(&pair, &b, kernel.list, sizeof kernel.list);
    GtImage* old = retail.image[0];
    image.info.j2cChinese = 1;
    retail.image[0] = &image;
    kernel.offsets[GT_J2C_WORLD_MEMBER] = sizeof kernel.offsets;
    textBundle = kernel.offsets;
    screen = PC_WIDE_WORLDMAP;
    worldmapFile1Buffer_1C = local;
    CHECK(screenTable(&kind) == kernel.list && kind == SECOND_PLACE);
    worldmapFile1 = a.file;
    expectPlace(kernel.list, "Hill");
    worldmapFile1 = b.file;
    expectPlace(kernel.list, "Bay");
    worldmapFile1 = a.file;
    expectPlace(kernel.list, "Hill");

    /* Only the screen's list gets the file preference, even when the first entry is the same. */
    CHECK(gtFingerprint(local, sizeof local) == gtFingerprint(kernel.list, sizeof kernel.list));
    const KnownTable* k = knownTable(local);
    EXPECT(k && k->key.file == b.file);
    screen = PC_WIDE_BATTLE;
    battleEventVarDialogueBundle = event;
    k = knownTable(event);
    EXPECT(k && k->disc == disc && k->key.kind == GT_KIND_BATTLE_EVENT && k->key.member == battle.member);
    battleEventVarDialogueBundle = NULL;
    screen = PC_WIDE_WORLDMAP;
    worldmapFile1 = 0;
    expectPlace(kernel.list, "Bay");
    worldmapFile1 = 66;
    expectPlace(kernel.list, "Bay");
    image.info.j2cChinese = 0;
    worldmapFile1 = a.file;
    expectPlace(local, "Hill");
    worldmapFile1 = 0;
    worldmapFile1Buffer_1C = NULL;
    screen = PC_WIDE_FIELD;
    textBundle = NULL;
    retail.image[0] = old;
    return 0;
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

static void usePackedHeader(void) {
    static u8 header[14];
    memcpy(header, madeFont, sizeof header);
    put16(header + 6, (rd16(header + 4) - rd16(header + 12)) * 13);
    gameFont = header;
    retail.image[0]->info.j2cChinese = 1;
}

static void samePackedFont(void) {
    usePackedHeader();
    const GtFont* f = runningFont();
    EXPECT(f != NULL);
    if (f) EXPECT(f->bits == fonts.runningData + rd16(madeFont + 2) && rd16(f->data + 6) == rd16(madeFont + 6));
}

static void anotherPackedFont(void) {
    usePackedHeader();
    gameFont[8] ^= 1; /* different narrow count */
    EXPECT(runningFont() == NULL);
}

static void wrongPackedOffset(void) {
    usePackedHeader();
    gameFont[7] ^= 1;
    EXPECT(runningFont() == NULL);
}

static void packedOnRetail(void) {
    usePackedHeader();
    retail.image[0]->info.j2cChinese = 0;
    EXPECT(runningFont() == NULL);
}

/* Each case starts with no font read yet and a disc in the drive. Put the window cases' font back after. */
static void runningFontCases(void) {
    static void (*const cases[])(void) = {
        beforeTheGame, anotherFont, samePackedFont, anotherPackedFont, wrongPackedOffset, packedOnRetail};
    static unsigned char keptFonts[sizeof fonts];
    static GtImage disc;
    GtImage* keptImage = retail.image[0];
    int keptTried = retail.tried[0];
    memcpy(keptFonts, &fonts, sizeof fonts);
    madeFont = fonts.runningData;
    madeFontSize = fonts.runningSize;
    retail.tried[0] = 1;
    retail.image[0] = &disc;
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        memset(&fonts, 0, sizeof fonts);
        disc.info.j2cChinese = 0;
        cases[i]();
        free(fonts.runningData);
    }
    memcpy(&fonts, keptFonts, sizeof fonts);
    retail.tried[0] = keptTried;
    retail.image[0] = keptImage;
    gameFont = NULL;
}

/* ---- the escapes' lengths, in hand-written codes: 10 and 11 are narrow glyphs of the made-up font --------------- */

#define PLAIN 0x11

static void expectUnits(const char* what, const u8* codes, int glyphs) {
    static const GtLayout layout = {0}; /* the game's own print */
    int units = measuredWidth(codes, &layout);
    EXPECTF(units == UNITS * glyphs, "%s: %d units, not %d", what, units, UNITS * glyphs);
}

/* 0F 0B takes two bytes: its operand is the next character, a 0 the text's end. */
static void escapesMeasured(void) {
    static const u8 operand[] = {0x0F, 0x0B, PLAIN, PLAIN, PLAIN, 0};
    static const u8 ended[] = {PLAIN, 0x0F, 0x0B, 0, PLAIN, PLAIN, 0};
    static const u8 endedEscape[] = {PLAIN, 0x0F, 0x0B, 0, 0x0F, 0x03, 0xC8, 0, PLAIN, PLAIN, 0};
    static const u8 unknown[] = {PLAIN, 0x0F, 0x10, PLAIN, PLAIN, PLAIN, 0};
    static const u8 four[] = {0x0F, 0x03, 0xC8, 0, PLAIN, PLAIN, 0};
    static const u8 three[] = {0x0F, 0x0E, 0, PLAIN, PLAIN, 0};
    expectUnits("5 0F 0B and its operand", operand, 3);
    expectUnits("5 0F 0B 00, then glyphs", ended, 1);
    expectUnits("5 0F 0B 00, then 0F 03", endedEscape, 1);
    expectUnits("5 an unknown escape", unknown, 1);
    expectUnits("5 0F 03", four, 2);
    expectUnits("5 0F 0E", three, 2);
}

static void expectBytes(const char* what, const u8* codes, int max, int bytes) {
    int n = textBytes(codes, max);
    EXPECTF(n == bytes, "%s: %d bytes, not %d", what, n, bytes);
}

/* A text's bytes, its end code counted. */
static void escapesCounted(void) {
    static const u8 ended[] = {0x0F, 0x0B, 0, PLAIN, 0};
    static const u8 operand[] = {0x0F, 0x0B, PLAIN, 0};
    static const u8 unknown[] = {0x0F, 0x10, PLAIN, 0};
    static const u8 four[] = {0x0F, 0x03, 0, 0, 0};
    static const u8 two[] = {0x0F, 0x04, 0};
    static const u8 three[] = {0x0F, 0x0E, 0, 0};
    expectBytes("6 0F 0B 00", ended, sizeof ended, 3);
    expectBytes("6 0F 0B 11", operand, sizeof operand, 4);
    expectBytes("6 an unknown escape", unknown, sizeof unknown, 0);
    expectBytes("6 0F 03", four, sizeof four, 4 + 1);
    expectBytes("6 0F 04", two, sizeof two, 2 + 1);
    expectBytes("6 0F 0E", three, sizeof three, 3 + 1);
}

/* A separator blank and the word after it, asked for with two glyphs on a line that has room for five. */
static void expectWrap(const char* what, const u8* codes, int wraps) {
    static const char window = 0; /* only its address is used */
    const s32 width = UNITS * 5;
    memset(&printing[0], 0, sizeof printing[0]);
    printing[0].window = &window;
    printing[0].wrap = printing[0].wrapInk = 1;
    printing[0].wrapCursor = UNITS * 2;
    u8* text = (u8*)codes;
    s16 cursor = UNITS * 2;
    int wrapped = pcGameTextWrap(&window, &text, &cursor, width);
    EXPECTF(wrapped == wraps, "%s: %d, not %d", what, wrapped, wraps);
    EXPECTF(text == codes + wraps, "%s: %d bytes passed", what, (int)(text - codes));
    EXPECTF(cursor == (wraps ? width + 1 : UNITS * 2), "%s: cursor at %d", what, cursor);
}

static void escapesWrapped(void) {
    static const u8 ended[] = {0x10, PLAIN, 0x0F, 0x0B, 0, PLAIN, PLAIN, PLAIN, PLAIN, 0};
    static const u8 fits[] = {0x10, PLAIN, 0x0F, 0x0B, PLAIN, 0};
    static const u8 operand[] = {0x10, PLAIN, 0x0F, 0x0B, PLAIN, PLAIN, 0};
    static const u8 unknown[] = {0x10, PLAIN, 0x0F, 0x10, PLAIN, PLAIN, PLAIN, PLAIN, 0};
    unsigned char kept[sizeof printing[0]];
    memcpy(kept, &printing[0], sizeof kept);
    u8* ink = (u8*)fonts.running.bits + (PLAIN - 0x10) * 22; /* a glyph without ink is a blank */
    ink[0] = 0x80;
    expectWrap("7 a word that ends in 0F 0B 00", ended, 0);
    expectWrap("7 a word with 0F 0B that fits", fits, 0);
    expectWrap("7 one its operand makes too long", operand, 1);
    expectWrap("7 a word before an unknown escape", unknown, 0);
    ink[0] = 0;
    memcpy(&printing[0], kept, sizeof kept);
}

static int allCases(void) {
    CHECK(makeFont() == 0);
    CHECK(compareNames() == 0);
    runningFontCases();
    CHECK(makeField() == 0);
    gameTextInit();
    cfg.source[GT_DIALOGUE] = GT_SOURCE_PACK;
    snprintf(cfg.pack[GT_DIALOGUE], sizeof cfg.pack[GT_DIALOGUE], "windows");
    CHECK(afterLoad() == 0);
    CHECK(afterRename() == 0);
    inTurn();
    widest();
    CHECK(battleWindows() == 0);
    CHECK(worldPlaces() == 0);
    escapesMeasured();
    escapesCounted();
    escapesWrapped();
    CHECK(partyOverride() == 0);
    return 0;
}

int main(void) {
    char* cwd = SDL_GetCurrentDirectory();
    CHECK(cwd != NULL);
    char dir[1024], pack[1100], ini[1200], field[1200], battle[1200], world[1200];
    snprintf(dir, sizeof dir, "%sxg-gametext_windowtest-%u", cwd, (unsigned)SDL_GetTicksNS());
    SDL_free(cwd);
    snprintf(pack, sizeof pack, "%s/windows", dir);
    snprintf(ini, sizeof ini, "%s/pack.ini", pack);
    snprintf(field, sizeof field, "%s/field.txt", pack);
    snprintf(battle, sizeof battle, "%s/battle.txt", pack);
    snprintf(world, sizeof world, "%s/world.txt", pack);
    CHECK(SDL_setenv_unsafe("XG_SETTINGS", "none", 1) == 0 && SDL_setenv_unsafe("XG_PACK_DIR", dir, 1) == 0);
    CHECK(SDL_CreateDirectory(pack));

    int stopped = writePack(ini, field, battle, world) || allCases();

    SDL_RemovePath(ini);
    SDL_RemovePath(field);
    SDL_RemovePath(battle);
    SDL_RemovePath(world);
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
