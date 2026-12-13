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
u8* getFontData(void) { return NULL; }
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
