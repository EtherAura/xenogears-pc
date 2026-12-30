/* Test the runtime lookup with the retail font's code layout and a small text pack. */
/* Supply the disc's spelling without a disc. Keep the normal name settings,
 * encoding, substitution and menu lookup in this test. */
#define gtNamesEntry discNamesEntry
#define gameplayModOnDisc hobScriptOnDisc
#define cdFindImageBeside findNothingBeside
#include "../gametext.c"
#undef cdFindImageBeside
#undef gameplayModOnDisc
#undef gtNamesEntry

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "%d: %s\n", __LINE__, #expr); return 1; } } while (0)

int cdBootDiscNumber(void) { return 1; }
static const char* discsInUse[2]; /* made-up paths; NULL: none */
const char* cdSwapPath(int which) { return discsInUse[which != 0]; }

/* The search for another release's disc `disc`: how often, and beside what last. */
static int searches[3];
static char searchedBeside[3][4096];
int findNothingBeside(const char* image, const char* region, int disc, char* out, size_t size) {
    (void)region, (void)out, (void)size;
    searches[disc]++;
    snprintf(searchedBeside[disc], sizeof searchedBeside[disc], "%s", image != NULL ? image : "");
    return 0;
}

static u8* gameFont; /* the font the game has loaded (NULL: none yet) */
u8* getFontData(void) { return gameFont; }
static u32 stringBanks[] = {53}; /* the text bundle's count, as the game's; nothing here reads a bank */
static int banksLoaded = 1;
u32* getTextBundle(void) { return banksLoaded ? stringBanks : NULL; }
u8* rawFieldDialogBundle;
s32 worldmapFile1;
u8 *battleEventVarDialogueBundle, *worldmapFile1Buffer_1C;
int pcWideGetMode(void) { return PC_WIDE_MENU; }
const char* regionalSourcePath(int disc) { (void)disc; return NULL; }

int hobScriptOnDisc(void) { return 1; }

/* The original release's discs are beside the ones in use while one of these is in folder b. */
static int usAsked; /* spellings asked of them */
static int usDiscsThere(void) {
    for (int i = 0; i < 2; ++i) if (discsInUse[i] != NULL && strstr(discsInUse[i], "/b/") != NULL) return 1;
    return 0;
}

const uint8_t* gtNamesEntry(int release, const GtSpot* spot, GtNamesCodec* codec) {
    usAsked += release == GT_RELEASE_US;
    /* The first field occurrence used to read the name keyed "krelian". */
    if ((release != GT_RELEASE_RETRANSLATED && (release != GT_RELEASE_US || !usDiscsThere())) ||
        spot->kind != GT_SPOT_FIELD || spot->file != 273 || spot->entry != 181) return NULL;
    static uint8_t letters[32];
    GtEncode enc = { .to = &fonts.running };
    enc.toUni = gtFontUnicode(THIS_REGION, &enc.toUniCount);
    if (gtPackEncode(release == GT_RELEASE_US ? "Quorvel" : "Krelian", &enc, letters, sizeof letters) <= 0) return NULL;
    *codec = (GtNamesCodec){namesDecode, namesEncode, &fonts.running};
    return letters;
}

u8* getDialogParamPointer(u8* table, s32 index) {
    return table + rd16(table + 4 + index * 2);
}

static int isText(const u8* codes, const char* expected) {
    char text[128];
    return gtTextToUtf8(THIS_REGION, codes, 64, text, sizeof(text)) && !strcmp(text, expected);
}

/* ---- the discs in use change ---------------------------------------------------------------- */

/* Each failed check is told and the rest still run. */
static int discFailures;
#define SEE(name, expr) do { if (!(expr)) { \
    fprintf(stderr, "%d: discs in use, %s: %s\n", __LINE__, name, #expr); ++discFailures; } } while (0)

static void useDiscs(const char* first, const char* second) {
    discsInUse[0] = first;
    discsInUse[1] = second;
}

/* A menu opened before the game has its discs asks for the other releases': they are looked for again once it has
 * them. `table`: the Hob descriptions, their pack chosen; `name`: "krelian". */
static void discsInUseCases(const char* scratch, u8* table, int name) {
#define TEXT() pcGameTextItemDescription(table, 58, 15)
    char a[1100], b[1100], b2[1100], longer[2][3000];
    snprintf(a, sizeof a, "%s/a/game1.cue", scratch);
    snprintf(b, sizeof b, "%s/b/game1.cue", scratch);
    snprintf(b2, sizeof b2, "%s/b/game2.cue", scratch);
    for (int i = 0; i < 2; ++i) snprintf(longer[i], sizeof longer[i], "%s/b/%01500d/game%d.cue", scratch, 0, i + 1);
    const char* disc = "Item Krelian";
#if VERSION_JP
    const char* english = disc; /* no name changes in its text */
    const int reads = 0;
#else
    const char* english = "Item Quorvel";
    const int reads = 1;
#endif
    gtNameSetChoice(name, GT_NAME_ORIGINAL);

    /* 1: none, then the ones the original release's are beside. */
    SEE("case 1, none", isText(TEXT(), disc));
    int asked = usAsked;
    useDiscs(a, NULL);
    SEE("case 1, none beside them", isText(TEXT(), disc));
    useDiscs(b, b2);
    SEE("case 1", isText(TEXT(), english));
    SEE("case 1", (usAsked > asked) == reads);

    /* 2: the two exchanged, a disc swap. */
    asked = usAsked;
    useDiscs(b2, b);
    SEE("case 2", isText(TEXT(), english) && usAsked == asked);
    useDiscs(b, b2);
    SEE("case 2, back", isText(TEXT(), english) && usAsked == asked);

    /* 3: long paths, alike for more than 1024 bytes. */
    useDiscs(longer[0], NULL);
    SEE("case 3", isText(TEXT(), english) && (usAsked > asked) == reads);
    asked = usAsked;
    for (int i = 0; i < 3; ++i) SEE("case 3, the same", isText(TEXT(), english) && usAsked == asked);
    useDiscs(longer[1], NULL);
    SEE("case 3, another", isText(TEXT(), english) && (usAsked > asked) == reads);
    useDiscs(longer[1], longer[0]);
    TEXT();
    asked = usAsked;
    useDiscs(longer[0], longer[1]);
    SEE("case 3, exchanged", isText(TEXT(), english) && usAsked == asked);

    /* 4: the other release's Disc 1 is looked for again, once, by each call that sees the new path. */
    static const char* const calls[] = {"case 4, names", "case 4, text", "case 4, description", "case 4, width"};
    for (int call = 0; call < 4; ++call) {
        useDiscs(NULL, NULL);
        gameTextNamesRelease();
        otherImage(1);
        useDiscs(a, NULL);
        searches[1] = 0;
        switch (call) {
        case 0: gameTextNamesRelease(); break;
        case 1: pcGameTextString(NULL, 0); break;
        case 2: TEXT(); break;
        default: pcGameTextFitWidth(NULL, 0, 8, 16); break;
        }
        SEE(calls[call], otherImage(1) == NULL && searches[1] == 1 && !strcmp(searchedBeside[1], a));
        gameTextNamesRelease();
        SEE(calls[call], otherImage(1) == NULL && searches[1] == 1);
    }

    /* 5: one that is open stays open. */
    static char opened;
    other.image[1] = (GtImage*)(void*)&opened;
    other.tried[1] = 1;
    searches[2] = 0;
    useDiscs(b, NULL);
    gameTextNamesRelease();
    SEE("case 5", otherImage(2) == (GtImage*)(void*)&opened && searches[2] == 0);
    other.image[1] = NULL;
#undef TEXT
}

/* The paths, the choice and what was looked for as they were, pass or fail, for the tests after this one. */
static int testDiscsInUse(const char* scratch, u8* table, int name) {
    int tried[2] = {other.tried[0], other.tried[1]};
    discsInUseCases(scratch, table, name);
    gtNameSetChoice(name, GT_NAME_DISC);
    useDiscs(NULL, NULL);
    gameTextNamesRelease();
    memcpy(other.tried, tried, sizeof tried);
    CHECK(discFailures == 0);
    puts(THIS_REGION " discs in use: another release's looked for again when they change, not at a swap");
    return 0;
}

int testHobDescriptions(const char* scratch) {
    char dir[1024], path[1024];
    SDL_CreateDirectory(scratch);
    SDL_setenv_unsafe("XG_PACK_DIR", scratch, 1);
    snprintf(dir, sizeof(dir), "%s/hob", scratch);
    SDL_CreateDirectory(dir);
    snprintf(path, sizeof(path), "%s/hob/pack.ini", scratch);
    FILE* file = fopen(path, "wb");
    CHECK(file != NULL);
    fputs("name=Hob test\nrelease=" THIS_REGION "\n", file);
    CHECK(fclose(file) == 0);
    snprintf(path, sizeof(path), "%s/hob/menu.txt", scratch);
    file = fopen(path, "wb");
    CHECK(file != NULL);
    fputs("@@ menu/1/2/15/57\n<invalid>\n@@ menu/1/2/15/58\nItem Krelian\n"
          "@@ menu/1/2/42/57\n<invalid>\n@@ menu/1/2/42/58\nShop Krelian\n", file);
    CHECK(fclose(file) == 0);

    static u8 fontHeader[14];
    fonts.runningTried = 1;
    fonts.runningData = fontHeader;
#if VERSION_JP
    const int japanese = 1;
#else
    const int japanese = 0;
#endif
    fonts.running = (GtFont){ .data = fontHeader, .first = 0x10, .lead = japanese ? 0xF8 : 0xFE };
    fonts.running.two = fonts.running.lead - fonts.running.first;
    GtEncode enc = { .to = &fonts.running };
    enc.toUni = gtFontUnicode(THIS_REGION, &enc.toUniCount);
    fonts.running.count = enc.toUniCount;
#if VERSION_JP
    const char* original[] = {"ＨＰ回復／小（非戦闘中)", "ＨＰ回復／中（非戦闘中)", "ＨＰ回復／大（非戦闘中)"};
    const char* corrected[] = {"ＨＰ回復(50)（非戦闘中)", "ＨＰ回復(150)（非戦闘中)", "ＨＰ回復(500)（非戦闘中)"};
#else
    const char* original[] = {"Restores HP (50)  Non-battle", "Restores HP (150) Non-battle", "Restores HP (500) Non-battle"};
    const char* const* corrected = original;
#endif
    u8 table[4 + 60 * 2 + 3 * 64] = {59};
    for (int i = 0; i < 3; ++i) {
        int offset = 4 + 60 * 2 + i * 64;
        table[4 + (57 + i) * 2] = offset & 255;
        table[5 + (57 + i) * 2] = offset >> 8;
        CHECK(gtPackEncode(original[i], &enc, table + offset, 64) > 0);
    }
    const int members[] = {15, 42};
    const char* replacements[] = {"Item Krelian", "Shop Krelian"};
    for (int pack = 0; pack <= 1; ++pack) {
        cfg.source[GT_MENUS] = pack ? GT_SOURCE_PACK : GT_SOURCE_DISC;
        if (pack) strcpy(cfg.pack[GT_MENUS], "hob");
        for (int fixes = 0; fixes <= 1; ++fixes) {
            CHECK(SDL_setenv_unsafe("XG_ORIGINAL_BUG_FIXES", fixes ? "on" : "off", 1) == 0);
            CHECK(pcGameplayOriginalBugFixes() == fixes);
            for (int bundle = 0; bundle < 2; ++bundle) {
                for (int i = 0; i < 3; ++i) {
                    u8* text = pcGameTextItemDescription(table, 57 + i, members[bundle]);
                    const char* expected = pack && i == 1 ? replacements[bundle] : fixes ? corrected[i] : original[i];
                    CHECK(isText(text, expected));
                    if (!(pack && i == 1) && (!fixes || !japanese))
                        CHECK(text == getDialogParamPointer(table, 57 + i));
                }
            }
        }
    }
    /* Only the retranslated fixture supplies a recognized script here. The JP fixture
     * has no retail disc. Switching the choice back must expose the original. */
    int name = 0;
    while (name < gtNamesCount() && strcmp(gtNameKey(name), "krelian") != 0) ++name;
    CHECK(name < gtNamesCount());
    CHECK(gameTextNamesRelease() == (japanese ? -1 : GT_RELEASE_RETRANSLATED));
    gtNameSetCustom(name, "Rin");
    const char* renamed[] = {"Item Rin", "Shop Rin"};
    int mismatches = 0;
    for (int custom = 1; custom >= 0; --custom) {
        gtNameSetChoice(name, custom ? GT_NAME_CUSTOM : GT_NAME_DISC);
        CHECK(!!gtNamesActive() == (custom && !japanese));
        for (int fixes = 0; fixes <= 1; ++fixes) {
            CHECK(SDL_setenv_unsafe("XG_ORIGINAL_BUG_FIXES", fixes ? "on" : "off", 1) == 0);
            for (int bundle = 0; bundle < 2; ++bundle) {
                u8* text = pcGameTextItemDescription(table, 58, members[bundle]);
                const char* wanted = custom && !japanese ? renamed[bundle] : replacements[bundle];
                if (!isText(text, wanted)) {
                    fprintf(stderr, "Hob bundle %d, fixes %d, custom name %d: expected '%s'\n",
                            members[bundle], fixes, custom, wanted);
                    ++mismatches;
                }
            }
        }
    }
    gtNameSetCustom(name, "");
    int discsFailed = testDiscsInUse(scratch, table, name);
    gtPackFree(packs[GT_MENUS].pack);
    packs[GT_MENUS].pack = NULL;
    cfg.source[GT_MENUS] = GT_SOURCE_DISC;
    SDL_unsetenv_unsafe("XG_PACK_DIR");
    CHECK(SDL_setenv_unsafe("XG_ORIGINAL_BUG_FIXES", "off", 1) == 0);
    CHECK(mismatches == 0 && !discsFailed);
    puts(THIS_REGION " Hob descriptions: both bundles, both switch states, pack fallbacks and player spellings");
    return 0;
}

/* ---- a pack's texts and the fonts they are made with --------------------------------------- */

/* Each failed check is told and the rest still run. */
static int fontFailures;
#define WANT(name, expr) do { if (!(expr)) { \
    fprintf(stderr, "%d: pack fonts, %s: %s\n", __LINE__, name, #expr); ++fontFailures; } } while (0)

/* A character only the other release's font has. */
#if VERSION_JP
#define OTHER_ONLY "Q"
#define OTHER_ONLY_CODE 'Q'
#else
#define OTHER_ONLY "\xE4\xB8\x8A" /* a kanji: the US font has the kana too */
#define OTHER_ONLY_CODE 0x4E0A
#endif

/* A made-up font of blank wide glyphs, its one-byte codes 0x10 up to `lead`. */
static uint8_t* blankFont(int lead, int count, int* size) {
    const int header[7] = {0, 14, lead, (lead - 0x10) * 22, 0, 0, 0x10};
    *size = 14 + count * 22;
    uint8_t* font = calloc(1, (size_t)*size);
    for (int i = 0; i < 7 && font != NULL; ++i) {
        font[i * 2] = (uint8_t)header[i];
        font[i * 2 + 1] = (uint8_t)(header[i] >> 8);
    }
    return font;
}

static void drawGlyph(uint8_t* font, int glyph, int fill) { memset(font + 14 + glyph * 22, fill, 22); }

/* The text is one glyph that came along, its picture's bytes all `fill`. */
static int showsGlyph(const u8* text, int fill) {
    u16 units;
    uint8_t picture[22];
    const u16* glyph = pcGameTextGlyph(text, &units);
    memset(picture, fill, sizeof(picture));
    return glyph != NULL && text[3] == 0 && !memcmp(glyph, picture, sizeof(picture));
}

static int writeScratch(const char* scratch, const char* name, const void* data, size_t size) {
    char path[1024];
    snprintf(path, sizeof(path), "%s/%s", scratch, name);
    FILE* file = fopen(path, "wb");
    if (file == NULL) return 0;
    int written = fwrite(data, 1, size, file) == size;
    return fclose(file) == 0 && written;
}

static int writeText(const char* scratch, const char* name, const char* text) {
    return writeScratch(scratch, name, text, strlen(text));
}

/* As F1 chooses a source (setSource), without settings.ini: the pack before it is let go. */
static void chooseSource(const char* source) {
    parseSource(GT_MENUS, source);
    releaseCategoryPack(GT_MENUS);
}

static void readOwnFontAgain(void) {
    chooseSource("pack:another");
    chooseSource("pack:ownfont");
}

static int packFontCases(const char* scratch) {
    const char* const dirs[] = {"otherfont", "ownfont"};
    for (int i = 0; i < 2; ++i) {
        char dir[1024];
        snprintf(dir, sizeof(dir), "%s/%s", scratch, dirs[i]);
        CHECK(SDL_CreateDirectory(dir));
    }
    CHECK(writeText(scratch, "otherfont/pack.ini", "name=Other font\nrelease=" THIS_REGION "\n"));
    CHECK(writeText(scratch, "otherfont/menu.txt", "@@ menu/1/2/15/57\n" OTHER_ONLY "\n"));
    /* two Cyrillic letters, which neither release's font has */
    CHECK(writeText(scratch, "ownfont/pack.ini", "name=Own font\nrelease=" THIS_REGION "\nfont=pack\n"));
    CHECK(writeText(scratch, "ownfont/menu.txt",
                    "@@ menu/1/2/15/57\n\xD0\x96\n@@ menu/1/2/15/58\n\xD0\x94\n"));

    u8 table[4 + 60 * 2 + 2] = {59};
    for (int i = 57; i <= 59; ++i) table[4 + i * 2] = 4 + 60 * 2;
    table[4 + 60 * 2] = 0x10;
    u8* disc = getDialogParamPointer(table, 57);
#define ASK(index) pcGameTextItemDescription(table, index, 15)

    /* No running font: the disc's text, and nothing kept of it for later. */
    uint32_t entries = arenaCount;
    fonts.runningTried = 1;
    chooseSource("pack:otherfont");
    WANT("no running font", ASK(57) == disc && arenaCount == entries);

    int count, size;
    CHECK(gtFontUnicode(THIS_REGION, &count) != NULL);
    fonts.runningData = blankFont(0xF8, count, &size);
    fonts.runningSize = size;
    CHECK(gtFontParse(fonts.runningData, size, &fonts.running));

    /* A spelling the menu asks about: a lead byte with no character after it is none the font has, and what lies
     * past the spelling's end is not read. Nothing to tell while the game has no font. */
    static const char cutSpelling[] = {'K', (char)0xE3, 'B', 0, 'K', 0};
    WANT("spelling, no game font", gameTextFontSpells("K") == -1);
    gameFont = fonts.runningData;
    WANT("spelling", gameTextFontSpells("K") == 1);
    WANT("malformed spelling", gameTextFontSpells(cutSpelling) == 0);
    gameFont = NULL;

    /* 1:the other release's disc is looked for and not there, then F1 finds it. */
    int glyph = gtUnicodeGlyph(OTHER_REGION, OTHER_ONLY_CODE, NULL);
    CHECK(glyph >= 0 && gtUnicodeGlyph(THIS_REGION, OTHER_ONLY_CODE, NULL) < 0);
    fonts.src[SRC_OTHER].tried = 1;
    WANT("case 1", ASK(57) == disc);
    WANT("case 4", ASK(57) == disc);
    forgetSource(SRC_OTHER);
    CHECK(gtFontUnicode(OTHER_REGION, &count) != NULL);
    uint8_t* data = blankFont(0xF8, count, &size);
    CHECK(data != NULL);
    drawGlyph(data, glyph, 0x5A);
    fonts.src[SRC_OTHER].tried = 1;
    fonts.src[SRC_OTHER].data = data;
    fonts.src[SRC_OTHER].size = size;
    fonts.src[SRC_OTHER].fingerprint = fnv(FNV_START, data, (size_t)size);
    CHECK(gtFontParse(data, size, &fonts.src[SRC_OTHER].font));
    u8* text = ASK(57);
    WANT("case 1", showsGlyph(text, 0x5A));
    WANT("case 4", ASK(57) == text);

    /* 2: the pack's font.map lacks a character, then has it. */
    uint8_t* own = blankFont(0x12, 3, &size);
    CHECK(own != NULL);
    drawGlyph(own, 0, 0x33);
    drawGlyph(own, 1, 0x66);
    int written = writeScratch(scratch, "ownfont/font.bin", own, (size_t)size) &&
                  writeText(scratch, "ownfont/font.map", "0 U+0414\n");
    chooseSource("pack:ownfont");
    WANT("case 2", ASK(57) == disc);
    WANT("case 2", showsGlyph(ASK(58), 0x33));
    written = written && writeText(scratch, "ownfont/font.map", "0 U+0414\n1 U+0416\n");
    readOwnFontAgain();
    text = ASK(57);
    WANT("case 2", showsGlyph(text, 0x66));
    WANT("case 4", ASK(57) == text);

    /* 3: a glyph's picture in its font.bin changes. */
    text = ASK(58);
    WANT("case 3", showsGlyph(text, 0x33));
    readOwnFontAgain();
    WANT("case 4", ASK(58) == text); /* read again as it was: the same text */
    drawGlyph(own, 0, 0x3C);
    written = written && writeScratch(scratch, "ownfont/font.bin", own, (size_t)size);
    readOwnFontAgain();
    text = ASK(58);
    WANT("case 3", showsGlyph(text, 0x3C));
    WANT("case 4", ASK(58) == text);
    free(own);
    CHECK(written);
#undef ASK
    return 0;
}

/* Run `cases` with no fonts yet: the settings, fonts and packs as they were after it, pass or fail, for the tests after
 * this one. */
static int runApart(const char* scratch, int (*cases)(const char*)) {
    __typeof__(cfg) cfgWas = cfg;
    __typeof__(fonts) fontsWas = fonts;
    __typeof__(packs) packsWas;
    memcpy(packsWas, packs, sizeof(packs));
    memset(&fonts, 0, sizeof(fonts));
    SDL_setenv_unsafe("XG_PACK_DIR", scratch, 1);
    int failed = cases(scratch);
    chooseSource("disc");
    forgetSource(SRC_OTHER);
    free(fonts.runningData);
    cfg = cfgWas;
    fonts = fontsWas;
    memcpy(packs, packsWas, sizeof(packs));
    SDL_unsetenv_unsafe("XG_PACK_DIR");
    return failed;
}

int testPackFonts(const char* scratch) {
    int failed = runApart(scratch, packFontCases);
    CHECK(!failed && fontFailures == 0);
    puts(THIS_REGION " pack fonts: the other release's found late, a font.map and a font.bin read again");
    return 0;
}

/* ---- texts that name a string bank ---------------------------------------------------------- */

/* Each failed check is told and the rest still run. */
static int bankFailures;
#define BANK(name, expr) do { if (!(expr)) { \
    fprintf(stderr, "%d: string banks, %s: %s\n", __LINE__, name, #expr); ++bankFailures; } } while (0)

#define PAST 53 /* the first bank there is not; as a code, a glyph's */

/* The pack's texts, each the entry 57 of a menu member of its own: what the game is given (length 0: the disc's). */
static const struct {
    const char* text;
    int length;
    u8 codes[8];
} bankTexts[] = {
    {"<str 53 0>", 0, {0}},
    {"<str 255 0>", 0, {0}},
    {"Item <str 53 0> Krelian", 0, {0}},
    {"<str 52 0><str 53 0>", 0, {0}},
    {"<str 52 0>", 5, {0x0F, 3, 52, 0, 0}},
    {"<name 3>", 4, {0x0F, 5, 3, 0}},
    {"<b24 200>", 4, {0x0F, 7, 200, 0}},
    /* 0B's operand is the next code too: an 0F or a glyph's lead there takes the end code */
    {"<x6d 15>", 0, {0}},
    {"<x6d 255>", 0, {0}},
    {"Item <x6d 15>", 0, {0}},
    {"<x6d 0>", 4, {0x0F, 0x0B, 0, 0}},
    {"<x6d 16>", 4, {0x0F, 0x0B, 16, 0}},
    {"<b24 0>", 4, {0x0F, 7, 0, 0}},
#define NOT_LOADED 13 /* the ones from here are first asked for with no bundle loaded */
    {"<str 0 0>", 5, {0x0F, 3, 0, 0, 0}},
    {"<str 54 0>", 0, {0}},
    {"<name 4>", 4, {0x0F, 5, 4, 0}},
};
#define BANK_TEXTS (int)(sizeof bankTexts / sizeof bankTexts[0])

/* The same of a source's table, its font drawn as the running one where it matters. */
static const struct {
    const char* name;
    int given, length;
    u8 codes[8];
} bankEntries[] = {
    {"a bank past the last", 0, 5, {0x0F, 3, PAST, 0, 0}},
    {"the last bank", 1, 5, {0x0F, 3, PAST - 1, 0, 0}},
    {"a glyph F8 0F, a close and a glyph", 1, 5, {0xF8, 0x0F, 3, PAST, 0}},
    {"a glyph F8 0F and a bank past the last", 0, 7, {0xF8, 0x0F, 0x0F, 3, PAST, 0, 0}},
    {"the first bank", 1, 5, {0x0F, 3, 0, 0, 0}}, /* first asked for with no bundle loaded */
};
#define BANK_ENTRIES (int)(sizeof bankEntries / sizeof bankEntries[0])

/* The text for bankTexts[i], counted as given or kept; `added`: the texts the arena has more. */
static void bankPackText(u8* table, int i, int given, int added) {
    const char* name = bankTexts[i].text;
    int gave = cfg.given[GT_MENUS], kept = cfg.kept[GT_MENUS];
    uint32_t entries = arenaCount;
    const u8* text = pcGameTextItemDescription(table, 57, i + 1);
    BANK(name, (text != getDialogParamPointer(table, 57)) == given);
    BANK(name, !given || !memcmp(text, bankTexts[i].codes, (size_t)bankTexts[i].length));
    BANK(name, cfg.given[GT_MENUS] == gave + given && cfg.kept[GT_MENUS] == kept + !given);
    BANK(name, arenaCount == entries + (uint32_t)added);
}

static void bankSourceText(SourceTable* s, int i, int given, int added) {
    const char* name = bankEntries[i].name;
    int gave = cfg.given[GT_MENUS], kept = cfg.kept[GT_MENUS];
    uint32_t entries = arenaCount;
    const u8* text = sourceText(s, i, GT_MENUS);
    BANK(name, (text != NULL) == given);
    BANK(name, text == NULL || !memcmp(text, bankEntries[i].codes, (size_t)bankEntries[i].length));
    BANK(name, cfg.given[GT_MENUS] == gave + given && cfg.kept[GT_MENUS] == kept + !given);
    BANK(name, arenaCount == entries + (uint32_t)added);
}

/* A glyph that came along whose last byte, FE, would lead a glyph of the running font: one of 240 new ones is. */
static int glyphEndingInLead(u8 code[3]) {
    int size;
    GtFont font;
    uint8_t* data = blankFont(0x12, 3, &size);
    int parsed = gtFontParse(data, size, &font);
    code[2] = 0;
    for (int i = 0; i < 240 && parsed && code[2] != 0xFE; ++i) {
        data[14] = (uint8_t)i;
        data[15] = 0xB4;
        if (gtBankEncodeGlyph(GT_BANK_OTHER, &font, 0, code) != 3) break;
    }
    gtBankSetFont(GT_BANK_OTHER, NULL);
    free(data);
    return code[2] == 0xFE;
}

static int bankCases(const char* scratch) {
    char path[1024], menu[1024];
    snprintf(path, sizeof(path), "%s/banks", scratch);
    CHECK(SDL_CreateDirectory(path));
    int used = 0;
    for (int i = 0; i < BANK_TEXTS; ++i) {
        used += snprintf(menu + used, sizeof(menu) - (size_t)used, "@@ menu/1/2/%d/57\n%s\n", i + 1, bankTexts[i].text);
        CHECK(used < (int)sizeof(menu));
    }
    CHECK(writeText(scratch, "banks/pack.ini", "name=String banks\nrelease=" THIS_REGION "\n"));
    CHECK(writeText(scratch, "banks/menu.txt", menu));

    /* The same font for both, so that a source's codes stay as they are: the glyphs F8 0F and PAST have pictures of
     * their own. */
    int count, size;
    CHECK(gtFontUnicode(THIS_REGION, &count) != NULL);
    uint8_t* data[2];
    for (int i = 0; i < 2; ++i) {
        data[i] = blankFont(0xF8, count, &size);
        CHECK(data[i] != NULL);
        drawGlyph(data[i], 0xF8 - 0x10 + 0x0F, 0x5A);
        drawGlyph(data[i], PAST - 0x10, 0x3C);
        if (i == 0) fonts.runningData = data[0];
        else fonts.src[SRC_OTHER].data = data[1];
    }
    fonts.runningTried = fonts.src[SRC_OTHER].tried = 1;
    fonts.runningSize = fonts.src[SRC_OTHER].size = size;
    fonts.src[SRC_OTHER].fingerprint = fnv(FNV_START, data[1], (size_t)size);
    CHECK(gtFontParse(data[0], size, &fonts.running) && gtFontParse(data[1], size, &fonts.src[SRC_OTHER].font));

    /* 1: a pack's texts, each asked for twice: a refusal is remembered. */
    u8 table[4 + 60 * 2 + 2] = {59};
    table[4 + 57 * 2] = 4 + 60 * 2;
    table[4 + 60 * 2] = 0x10;
    chooseSource("pack:banks");
    for (int i = 0; i < NOT_LOADED; ++i) {
        bankPackText(table, i, bankTexts[i].length != 0, 1);
        bankPackText(table, i, bankTexts[i].length != 0, 0);
    }

    /* 2: a source's. */
    u8 blob[4 + BANK_ENTRIES * 2 + BANK_ENTRIES * 8] = {BANK_ENTRIES - 1};
    for (int i = 0; i < BANK_ENTRIES; ++i) {
        int at = 4 + BANK_ENTRIES * 2 + i * 8;
        blob[4 + i * 2] = (u8)at;
        memcpy(blob + at, bankEntries[i].codes, 8);
    }
    SourceTable source = {.src = SRC_OTHER, .blob = blob, .size = (int)sizeof(blob)};
    CHECK(gtTableParse(blob, source.size, &source.table) && source.table.count == BANK_ENTRIES);
    source.id = fnv(FNV_START, blob, sizeof(blob));
    for (int i = 0; i < BANK_ENTRIES - 1; ++i) {
        bankSourceText(&source, i, bankEntries[i].given, 1);
        bankSourceText(&source, i, bankEntries[i].given, 0);
    }

    /* 3: no bundle: a text that names a bank is the disc's and not remembered, so it is made once there is one. */
    banksLoaded = 0;
    for (int i = NOT_LOADED; i < BANK_TEXTS; ++i) {
        int names = !strncmp(bankTexts[i].text, "<str", 4);
        bankPackText(table, i, !names, !names);
    }
    bankSourceText(&source, BANK_ENTRIES - 1, 0, 0);
    banksLoaded = 1;
    for (int i = NOT_LOADED; i < BANK_TEXTS; ++i) {
        int names = !strncmp(bankTexts[i].text, "<str", 4);
        bankPackText(table, i, bankTexts[i].length != 0, names);
    }
    bankSourceText(&source, BANK_ENTRIES - 1, 1, 1);

    /* 4: the steps, on made-up codes. A glyph that came along ends in 10 or more; with less there the printer takes
     * two bytes, and an 0F is the next escape. */
    u8 g[3];
    CHECK(glyphEndingInLead(g));
    const struct {
        const char* name;
        int taken, length;
        u8 codes[8];
    } steps[] = {
        {"a glyph that came along, a button and a glyph", 1, 8, {g[0], g[1], g[2], 0x0F, 0x0F, 3, PAST, 0}},
        {"a glyph that came along and a bank past the last", 0, 8, {g[0], g[1], g[2], 0x0F, 3, PAST, 0, 0}},
        {"FF C0, a button and a glyph", 1, 7, {0xFF, 0xC0, 0x0F, 0x0F, 3, PAST, 0}},
        {"FF C0 and a bank past the last", 0, 7, {0xFF, 0xC0, 0x0F, 3, PAST, 0, 0}},
        {"the crossed box and a bank past the last", 0, 7, {0xFF, 0xFF, 0x0F, 3, PAST, 0, 0}},
        {"0B, its operand a bank past the last", 0, 7, {0x0F, 0x0B, 0x0F, 3, PAST, 0, 0}},
        {"an escape the printer stays at", 1, 7, {0x0F, 0x10, 0x0F, 3, PAST, 0, 0}},
        {"0B, its operand a speed that takes the end code", 0, 5, {0x0F, 0x0B, 0x0F, 1, 0}},
        {"0B, its operand a speed, and an end code", 1, 6, {0x0F, 0x0B, 0x0F, 1, 0, 0}},
        {"0B, its operand a delay, the end code its number", 0, 4, {0x0F, 0x0B, 0x0F, 0}},
        {"0B, its operand a lead that takes the end code", 0, 4, {0x0F, 0x0B, 0xFF, 0}},
        {"0B, its operand a bank that is the end code", 0, 5, {0x0F, 0x0B, 0x0F, 3, 0}},
        {"no end code", 0, 2, {0x10, 0x0F}},
        {"no codes", 0, 0, {0}},
    };
    for (size_t i = 0; i < sizeof(steps) / sizeof(steps[0]); ++i) {
        int length = checkCodes(&fonts.running, steps[i].codes, steps[i].length);
        BANK(steps[i].name, length == (steps[i].taken ? steps[i].length : 0));
    }

    /* 5: with no bundle, a text whose end code is taken is refused for good, whatever bank it names. */
    static const u8 bank[] = {0x0F, 3, 0, 0, 0};
    static const u8 taken[] = {0x0F, 0x0B, 0x0F, 3, 0};
    static const u8 bankAndTaken[] = {0x0F, 3, 0, 0, 0x0F, 0x0B, 0x0F, 0};
    banksLoaded = 0;
    BANK("no bundle, a bank", checkCodes(&fonts.running, bank, sizeof(bank)) == -1);
    BANK("no bundle, a bank that is the end code", checkCodes(&fonts.running, taken, sizeof(taken)) == 0);
    BANK("no bundle, a bank, then 0B", checkCodes(&fonts.running, bankAndTaken, sizeof(bankAndTaken)) == 0);
    banksLoaded = 1;
    return 0;
}

int testStringBanks(const char* scratch) {
    int failed = runApart(scratch, bankCases);
    banksLoaded = 1;
    CHECK(!failed && bankFailures == 0);
    puts(THIS_REGION " string banks: a text that names one the game does not have keeps the disc's");
    return 0;
}
