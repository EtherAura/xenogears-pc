/* Test the runtime lookup with the retail font's code layout and a small text pack. */
/* Supply the disc's spelling without a disc. Keep the normal name settings,
 * encoding, substitution and menu lookup in this test. */
#define gtNamesEntry discNamesEntry
#define gameplayModOnDisc hobScriptOnDisc
#include "../gametext.c"
#undef gameplayModOnDisc
#undef gtNamesEntry

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "%d: %s\n", __LINE__, #expr); return 1; } } while (0)

int cdBootDiscNumber(void) { return 1; }
const char* cdSwapPath(int which) { (void)which; return NULL; }
static u8* gameFont; /* the font the game has loaded (NULL: none yet) */
u8* getFontData(void) { return gameFont; }
u8* rawFieldDialogBundle;
const char* regionalSourcePath(int disc) { (void)disc; return NULL; }

int hobScriptOnDisc(void) { return 1; }

const uint8_t* gtNamesEntry(int release, const GtSpot* spot, GtNamesCodec* codec) {
    /* The first field occurrence used to read the name keyed "krelian". */
    if (release != GT_RELEASE_RETRANSLATED || spot->kind != GT_SPOT_FIELD ||
        spot->file != 273 || spot->entry != 181) return NULL;
    static uint8_t letters[32];
    GtEncode enc = { .to = &fonts.running };
    enc.toUni = gtFontUnicode(THIS_REGION, &enc.toUniCount);
    if (gtPackEncode("Krelian", &enc, letters, sizeof letters) <= 0) return NULL;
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
    /* The same pack entries, now with a player spelling. JP has no word-based
     * name substitutions. Switching the choice back must expose the original. */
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
    gtPackFree(packs[GT_MENUS].pack);
    packs[GT_MENUS].pack = NULL;
    cfg.source[GT_MENUS] = GT_SOURCE_DISC;
    SDL_unsetenv_unsafe("XG_PACK_DIR");
    CHECK(SDL_setenv_unsafe("XG_ORIGINAL_BUG_FIXES", "off", 1) == 0);
    CHECK(mismatches == 0);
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

/* The settings, fonts and packs as they were, pass or fail, for the tests after this one. */
int testPackFonts(const char* scratch) {
    __typeof__(cfg) cfgWas = cfg;
    __typeof__(fonts) fontsWas = fonts;
    __typeof__(packs) packsWas;
    memcpy(packsWas, packs, sizeof(packs));
    memset(&fonts, 0, sizeof(fonts));
    SDL_setenv_unsafe("XG_PACK_DIR", scratch, 1);
    int failed = packFontCases(scratch);
    chooseSource("disc");
    forgetSource(SRC_OTHER);
    free(fonts.runningData);
    cfg = cfgWas;
    fonts = fontsWas;
    memcpy(packs, packsWas, sizeof(packs));
    SDL_unsetenv_unsafe("XG_PACK_DIR");
    CHECK(!failed && fontFailures == 0);
    puts(THIS_REGION " pack fonts: the other release's found late, a font.map and a font.bin read again");
    return 0;
}
