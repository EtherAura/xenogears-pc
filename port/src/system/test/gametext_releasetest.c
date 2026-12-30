/* Whether an image is a release's own disc (system/gametext.c, releaseImage) is found out once an image and forgotten
 * when that is closed: the next one opened may get its address. Here the files of the other release's discs are
 * exchanged for others while the game runs (gameTextOtherDiscs), and the names ask for the discs (namesImage).
 * Also the player's text and movie choices, which a translation's discs replace and other discs give back
 * (gameTextFollowDisc), and the folders of the packs made of a disc's text (gameTextExportPack). gametext.c is included
 * whole; its images are made up here, no disc, and so are the writers of a pack's files. */
#define settingsSave countedSettingsSave
#define gtPictureExport madePictures
#define gameTextExportImage madeExportImage
#define gameTextExport madeExport
#define gtFontParse madeFontParse
#define gtImageFont madeFont
#define gtImageOpen madeOpen
#define gtImageClose madeClose
#define gtImagePath madePath
#define gtImageRegion madeRegion
#define gtImageDisc madeDisc
#define cdVerifyImage madeVerify
#define cdFindImageBeside madeBeside
#include "../gametext.c"
#undef cdFindImageBeside
#undef cdVerifyImage
#undef gtImageDisc
#undef gtImageRegion
#undef gtImagePath
#undef gtImageClose
#undef gtImageOpen
#undef gtImageFont
#undef gtFontParse
#undef gameTextExport
#undef gameTextExportImage
#undef gtPictureExport
#undef settingsSave

#include "cd/movievideo.h"

static int checks, failures;
#include "test/check.h"

/* ---- what gametext.c calls ---------------------------------------------------------------- */

GameState gameState;
s32 fieldMapNumber;
u8* rawFieldDialogBundle;
u16 crossedBoxGlyph[12];

int cdBootDiscNumber(void) { return 1; }
static const char* running; /* the game's own disc: none until a pack is made of it */
const char* cdSwapPath(int which) { return which == 0 ? running : NULL; }
const char* regionalSourcePath(int disc) { (void)disc; return NULL; }
void regionalSetPackCaptionReader(RegionalPackCaption reader) { (void)reader; }
int gameplayModOnDisc(void) { return 0; }
u8* getFontData(void) { return NULL; }
u32* getTextBundle(void) { return NULL; }
u8* getDeathblowName(s32 bank, s32 idx) { (void)bank; (void)idx; return NULL; }
u8* getWeaponName(s32 idx) { (void)idx; return NULL; }
u8* getTextBank24String(s32 idx) { (void)idx; return NULL; }
u8* getTextBank25String(s32 idx) { (void)idx; return NULL; }

static const char* setting(const char* key) {
    const char* v = settingsGet(key);
    return v != NULL ? v : "";
}

static int saves;
static char firstSavedVideo[32], firstSavedReturn[80], firstSavedDisc[80];
int countedSettingsSave(void) {
    if (saves++ == 0) {
        snprintf(firstSavedVideo, sizeof firstSavedVideo, "%s", setting("movie_video"));
        snprintf(firstSavedReturn, sizeof firstSavedReturn, "%s", setting("text_swap_return"));
        snprintf(firstSavedDisc, sizeof firstSavedDisc, "%s", setting("disc_language"));
    }
    return 1;
}

/* The movies' captions and video (cd/regional.c, cd/movievideo.c): their settings alone, saving as the real ones do. */
int regionalCaptionsAvailable(void) { return 1; }
int regionalSubtitlesEnabled(void) { return settingsInt("cutscene_subtitles", 0); }
void regionalStageSubtitles(int track) { settingsSetInt("cutscene_subtitles", track); }
void regionalSetSubtitles(int track) { regionalStageSubtitles(track); countedSettingsSave(); }
const char* regionalCaptionLanguage(void) { return setting("cutscene_caption_language"); }
void regionalStageCaptionLanguage(const char* code) { settingsSet("cutscene_caption_language", code); }
void regionalSetCaptionLanguage(const char* code) { regionalStageCaptionLanguage(code); countedSettingsSave(); }
static const char* const videoNames[] = {
    [MOVIE_VIDEO_LANGUAGE] = "language", [MOVIE_VIDEO_ORIGINAL] = "original", [MOVIE_VIDEO_IMAGE] = "image"};
int movieVideoMode(void) {
    int mode = MOVIE_VIDEO_IMAGE;
    while (mode > MOVIE_VIDEO_LANGUAGE && strcmp(setting("movie_video"), videoNames[mode])) mode--;
    return mode;
}
void movieVideoStageMode(int mode) { settingsSet("movie_video", videoNames[mode]); }
void movieVideoSetMode(int mode) { movieVideoStageMode(mode); countedSettingsSave(); }

/* ---- the other release's discs ------------------------------------------------------------ */

/* The file each disc has now; any other path is of one that is gone. */
static struct {
    const char* path;
    int release; /* the release's own, unpatched */
} files[2] = {{"1 the release's", 1}, {"2 patched", 0}};

/* One image a disc, so that the next one opened has the closed one's address. */
struct GtImage {
    int disc;
    const char* path;
    const char* region;
};
static GtImage images[2];
static int opens[2], verified;

/* What packs are made of besides: this release's disc, and translations' images with one file name in two folders. The
 * long name is cut in a pack's name, in the middle of a two-byte character where only bytes are counted. */
#define TEN "\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9"
#define LONG_FILE "x" TEN TEN TEN TEN TEN TEN TEN TEN TEN TEN ".bin"
static GtImage packImages[] = {
    {1, "this release's", THIS_REGION}, {1, "a/Disc 1.bin", THIS_REGION}, {1, "b/Disc 1.bin", THIS_REGION},
    {1, "a/" LONG_FILE, THIS_REGION},   {1, "b/" LONG_FILE, THIS_REGION},
};

GtImage* madeOpen(const char* path, char* why, size_t size) {
    for (int i = 0; i < 2; i++) {
        if (strcmp(path, files[i].path)) continue;
        opens[i]++;
        images[i].disc = i + 1;
        images[i].path = files[i].path;
        images[i].region = OTHER_REGION;
        return &images[i];
    }
    for (size_t i = 0; i < sizeof packImages / sizeof packImages[0]; i++) {
        if (!strcmp(path, packImages[i].path)) return &packImages[i];
    }
    snprintf(why, size, "%s is gone", path);
    return NULL;
}
void madeClose(GtImage* image) {
    if (image != &images[0] && image != &images[1]) return; /* NULL, or one of packImages */
    image->disc = 0;
    image->path = "";
}
const char* madePath(const GtImage* image) { return image->path; }
const char* madeRegion(const GtImage* image) { return image->region; }
int madeDisc(const GtImage* image) { return image->disc; }

/* Its font: any bytes will do, nothing is printed with it. */
uint8_t* madeFont(GtImage* image, int* size) {
    (void)image;
    *size = 1;
    return calloc(1, 1);
}
int madeFontParse(const uint8_t* data, int size, GtFont* out) {
    (void)data, (void)size;
    memset(out, 0, sizeof *out);
    return 1;
}

int madeVerify(const char* path, CdImageInfo* info, char* why, size_t size) {
    verified++;
    for (int i = 0; i < 2; i++) {
        if (strcmp(path, files[i].path)) continue;
        memset(info, 0, sizeof *info);
        info->disc = i + 1;
        info->release = files[i].release;
        snprintf(info->region, sizeof info->region, "%s", OTHER_REGION);
        return 1;
    }
    snprintf(why, size, "%s is gone", path);
    return 0;
}

int madeBeside(const char* image, const char* region, int disc, char* out, size_t size) {
    (void)image;
    if (strcmp(region, OTHER_REGION)) return 0;
    snprintf(out, size, "%s", files[disc - 1].path);
    return 1;
}

/* ---- the checks --------------------------------------------------------------------------- */

#ifdef VERSION_JP
#define OTHER_RELEASE GT_RELEASE_US
#else
#define OTHER_RELEASE GT_RELEASE_JP
#endif

/* The disc the names are read from, NULL when it is not the release's own; `asked` counts the verifications this took,
 * not gameTextOtherDiscs's. */
static int asked[2];
static GtImage* ask(int d) {
    int before = verified;
    GtImage* image = namesImage(OTHER_RELEASE, d);
    asked[d - 1] += verified - before;
    return image;
}

/* Disc `d`'s file goes and another is found, its image at the same address (else the cases show nothing). */
static void change(int d, const char* path, int release) {
    const GtImage* was = other.image[d - 1];
    int before = opens[d - 1];
    files[d - 1].path = path;
    files[d - 1].release = release;
    EXPECT(gameTextOtherDiscs() == 3);
    EXPECT(opens[d - 1] == before + 1);
    EXPECT(was != NULL && other.image[d - 1] == was);
}

/* Disc 1, the release's own, then a patched one. */
static void releaseThenPatched(void) {
    EXPECTF(ask(1) == &images[0], "1 the release's own disc is refused");
    change(1, "1 patched", 0);
    EXPECTF(ask(1) == NULL, "1 a patched disc is taken for the release's");
}

/* Disc 2, the other way round. */
static void patchedThenRelease(void) {
    EXPECTF(ask(2) == NULL, "2 a patched disc is taken for the release's");
    change(2, "2 the release's", 1);
    EXPECTF(ask(2) == &images[1], "2 the release's own disc is refused");
}

/* An image that stays open is verified once, also while the other disc's changes more often than answers are kept. */
static void staysOpen(void) {
    for (int i = 0; i < 3; i++) {
        EXPECT(ask(1) == &images[0]);
        EXPECT(ask(2) == NULL);
        EXPECT(gameTextOtherDiscs() == 3);
    }
    EXPECTF(asked[0] == 1, "3 Disc 1 verified %d times", asked[0]);
    EXPECTF(asked[1] == 1, "3 Disc 2 verified %d times", asked[1]);
    for (int i = 0; i < 10; i++) {
        change(2, i % 2 ? "2 patched" : "2 patched too", 0);
        EXPECT(ask(2) == NULL);
        EXPECT(ask(1) == &images[0]);
    }
    EXPECTF(asked[0] == 1, "3 Disc 1 verified %d times, Disc 2 changing", asked[0]);
    EXPECT(opens[0] == 1);
}

/* ---- a translation's discs, then the player's own again ------------------------------------- */

/* The settings a translation's discs change. */
static const char* const choiceKeys[] = {
    "text_dialogue", "text_battle", "text_menus", "text_names", "text_battle_pictures", "text_menus_pictures",
    "movie_video", "cutscene_subtitles", "cutscene_caption_language"};
#define CHOICES ((int)(sizeof choiceKeys / sizeof choiceKeys[0]))
typedef struct {
    const char* name;
    const char* value[sizeof choiceKeys / sizeof choiceKeys[0]]; /* as choiceKeys */
} Choices;

static void choose(const Choices* c) {
    for (int i = 0; i < CHOICES; i++) settingsSet(choiceKeys[i], c->value[i]);
}

/* The game starts, its settings read anew, from a translation's discs or (NULL) others. */
static void start(const char* name, const char* language) {
    cfg.init = 0;
    gameTextInit();
    gameTextFollowDisc(name, language);
}

/* Every setting is the case's, and what runs is what the settings say. */
static void expectChoices(const char* name, const Choices* want) {
    for (int i = 0; i < CHOICES; i++) {
        EXPECTF(!strcmp(setting(choiceKeys[i]), want->value[i]), "%s: %s is \"%s\", not \"%s\"", name, choiceKeys[i],
                setting(choiceKeys[i]), want->value[i]);
    }
    for (int c = 0; c < GT_CATEGORIES; c++) {
        int source = gameTextSource(c);
        char pack[sizeof cfg.pack[c]];
        snprintf(pack, sizeof pack, "%s", gameTextPack(c));
        parseSource(c, setting(choiceKeys[c]));
        EXPECTF(source == cfg.source[c] && !strcmp(pack, cfg.pack[c]), "%s: %s runs as %d %s", name, choiceKeys[c],
                source, pack);
    }
    EXPECTF(gameTextPictures(GT_BATTLE) == settingsInt("text_battle_pictures", -1), "%s", name);
    EXPECTF(gameTextPictures(GT_MENUS) == settingsInt("text_menus_pictures", -1), "%s", name);
}

/* Nothing is kept once the choices are back. */
static void expectNothingKept(const char* name) {
    static const char* const keys[] = {"disc_language", "disc_language_saved", "disc_language_choices"};
    for (int i = 0; i < 3; i++) EXPECTF(!setting(keys[i])[0], "%s: %s is \"%s\"", name, keys[i], setting(keys[i]));
}

/* What a translation's discs make of any choices, with captions in German. */
static const Choices followed = {"followed", {"disc", "disc", "disc", "disc", "0", "0", "language", "2", "de"}};

static void giveBack(const Choices* c) {
    choose(c);
    saves = 0;
    start("A translation", "de");
    EXPECTF(saves == 1 && !strcmp(firstSavedDisc, "A translation"), "%s follow: wrote %d times, disc \"%s\"", c->name,
            saves, firstSavedDisc);
    expectChoices(c->name, &followed);
    saves = 0;
    start("A translation", "de"); /* followed already: the choices of before the first start stay kept */
    EXPECTF(saves == 0, "%s follow again: wrote %d times", c->name, saves);
    expectChoices(c->name, &followed);
    saves = 0;
    start(NULL, NULL);
    EXPECTF(saves == 1 && !firstSavedDisc[0] && !strcmp(firstSavedVideo, c->value[6]),
            "%s restore: wrote %d times, disc \"%s\", video \"%s\"", c->name, saves, firstSavedDisc, firstSavedVideo);
    expectChoices(c->name, c);
    expectNothingKept(c->name);
}

#ifdef VERSION_JP
#define OTHER_TRACK "1"
#else
#define OTHER_TRACK "2"
#endif

static void choicesComeBack(void) {
    static const Choices cases[] = {
        {"a the other release's text, no subtitles",
         {"other", "other", "other", "other", "1", "1", "language", "0", "auto"}},
        {"b a pack for the dialogue, the other release's names",
         {"pack:mine", "disc", "disc", "other", "0", "0", "language", "0", "fr"}},
        {"c a text image, not its battle pictures",
         {"image", "image", "image", "image", "0", "1", "language", "0", "auto"}},
        {"d a text image, the discs' own movies",
         {"image", "image", "image", "image", "1", "1", "original", "0", "auto"}},
        {"e the other release's text and subtitles",
         {"other", "other", "other", "other", "1", "1", "language", OTHER_TRACK, "auto"}},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) giveBack(&cases[i]);
}

static void reviewPair(const char* expected, const char* second) {
    int written = saves;
    unsigned revision = settingsRevision();
    char primary[80], alternate[80];
    gameTextDialogueSources(primary, alternate);
    EXPECT(!strcmp(primary, expected) && !strcmp(alternate, second));
    EXPECT(saves == written && settingsRevision() == revision);
}

static void swapTwice(const Choices* original, const Choices* swapped, const char* second) {
    choose(original);
    settingsSet("text_second", second);
    start(NULL, NULL);
    reviewPair(original->value[GT_DIALOGUE], second);
    saves = 0;
    EXPECT(gameTextSwapLanguage(settingsGet("text_second")));
    EXPECTF(saves == 1 && !strcmp(firstSavedReturn, setting("text_swap_return")) &&
                !strcmp(firstSavedVideo, swapped->value[6]),
            "%s swap: wrote %d times, return \"%s\", video \"%s\"", original->name, saves, firstSavedReturn,
            firstSavedVideo);
    expectChoices(swapped->name, swapped);
    EXPECT(!strcmp(setting("text_second"), original->value[GT_DIALOGUE]));
    reviewPair(original->value[GT_DIALOGUE], second);
    start(NULL, NULL); /* second press after starting the game again */
    reviewPair(original->value[GT_DIALOGUE], second);
    saves = 0;
    EXPECT(gameTextSwapLanguage(settingsGet("text_second")));
    EXPECTF(saves == 1 && !firstSavedReturn[0] && !strcmp(firstSavedVideo, original->value[6]),
            "%s back: wrote %d times, return \"%s\", video \"%s\"", original->name, saves, firstSavedReturn,
            firstSavedVideo);
    expectChoices(original->name, original);
    EXPECT(!strcmp(setting("text_second"), second) && !settingsGet("text_swap_return"));
    reviewPair(original->value[GT_DIALOGUE], second);
}

static void swaps(void) {
    const Choices disc = {"disc", {"disc", "disc", "disc", "disc", "0", "0", "language", "0", "auto"}};
    const Choices otherText = {"other", {"other", "other", "other", "other", "1", "1", "language", OTHER_TRACK, "auto"}};
    const Choices video = {"own video", {"disc", "disc", "disc", "disc", "0", "1", "original", "0", "auto"}};
    const Choices mixed = {"mixed", {"disc", "other", "disc", "other", "1", "1", "language", OTHER_TRACK, "auto"}};
    const Choices packs = {"packs", {"pack:mine", "pack:theirs", "image", "pack:mine", "0", "1", "image", "0", "de"}};
    const Choices changed = {"new pack", {"pack:theirs", "pack:theirs", "image", "pack:theirs", "0", "1", "image", "0", "de"}};
    swapTwice(&disc, &otherText, "other");
    swapTwice(&otherText, &disc, "disc");
    swapTwice(&video, &otherText, "other");
    swapTwice(&mixed, &otherText, "other"); /* the first swap looks like a whole language */
    swapTwice(&packs, &changed, "pack:theirs");

    choose(&disc);
    start(NULL, NULL);
    settingsSet("text_second", "other");
    EXPECT(gameTextSwapLanguage(settingsGet("text_second")));
    gameTextSetSource(GT_DIALOGUE, GT_SOURCE_IMAGE, NULL);
    reviewPair("image", "disc"); /* the previous swap is stale */
    settingsUnset("text_swap_return");
    settingsSet("text_second", "image");
    reviewPair("image", "");
    settingsUnset("text_second");
    reviewPair("image", "");

    /* An edit between presses takes precedence over the saved mask. */
    choose(&mixed);
    start(NULL, NULL);
    settingsSet("text_second", "other");
    EXPECT(gameTextSwapLanguage(settingsGet("text_second")));
    gameTextSetSource(GT_NAMES, GT_SOURCE_IMAGE, NULL);
    EXPECT(gameTextSwapLanguage(settingsGet("text_second")));
    EXPECT(gameTextSourceIs(GT_NAMES, "image") && gameTextSourceIs(GT_BATTLE, "disc"));
    settingsUnset("text_swap_return");

    /* Refuse the whole change before writing any choice, including the second one. */
    choose(&disc);
    start(NULL, NULL);
    settingsSet("text_second", "other");
    for (int i = 0; i < CHOICES - 1; i++) {
        settingsPin(choiceKeys[i], disc.value[i]);
        EXPECT(!gameTextSwapLanguage(settingsGet("text_second")));
        settingsUnpinAll();
        expectChoices(choiceKeys[i], &disc);
        EXPECT(!strcmp(setting("text_second"), "other") && !settingsGet("text_swap_return"));
    }
    settingsPin("text_second", "other");
    EXPECT(!gameTextSwapLanguage(settingsGet("text_second")));
    settingsUnpinAll();
    expectChoices("pinned second", &disc);
    for (int i = 0; i < CHOICES; i++) settingsUnset(choiceKeys[i]);
    start(NULL, NULL);
    EXPECT(gameTextSwapLanguage(settingsGet("text_second")));
    EXPECT(gameTextSwapLanguage(settingsGet("text_second")));
    for (int i = 0; i < CHOICES; i++) EXPECT(!settingsGet(choiceKeys[i]));
    EXPECT(gameTextLanguage() == GT_SOURCE_DISC && !strcmp(setting("text_second"), "other"));

    /* Setting a whole language writes its text, movie video and subtitles together once. */
    choose(&video);
    start(NULL, NULL);
    saves = 0;
    gameTextSetLanguage(GT_SOURCE_OTHER, NULL);
    EXPECTF(saves == 1 && !strcmp(firstSavedVideo, "language"), "set language: wrote %d times, video \"%s\"", saves,
            firstSavedVideo);

    /* The text's language alone, whatever the movies' subtitles are. */
    choose(&disc);
    start(NULL, NULL);
    EXPECT(gameTextLanguage() == GT_SOURCE_DISC && gameTextWholeSource() == GT_SOURCE_DISC);
    regionalSetSubtitles(atoi(OTHER_TRACK));
    EXPECT(gameTextLanguage() == -1 && gameTextWholeSource() == GT_SOURCE_DISC);
    choose(&mixed);
    start(NULL, NULL);
    EXPECT(gameTextLanguage() == -1 && gameTextWholeSource() == -1);
}

/* Four packs of the longest id a category keeps, each another's. */
static void longestPacksComeBack(void) {
    char value[GT_CATEGORIES][5 + sizeof cfg.pack[0]];
    for (int c = 0; c < GT_CATEGORIES; c++) {
        memset(value[c], 'a' + c, sizeof value[c]);
        memcpy(value[c], "pack:", 5);
        value[c][sizeof value[c] - 1] = '\0';
    }
    const Choices longest = {"four long packs",
                             {value[0], value[1], value[2], value[3], "1", "1", "image", "3", "pt-BR"}};
    giveBack(&longest);
}

/* The other release's text and subtitles, as disc_language_saved alone keeps them. */
static const Choices older = {"older", {"other", "other", "other", "other", "1", "1", "language", "2", "auto"}};

/* What an earlier version kept, and beside it `choices` (NULL: no such setting). */
static void giveBackOlder(const char* name, const char* choices) {
    choose(&followed);
    settingsSet("movie_video", "original");
    settingsSet("disc_language", "A translation");
    settingsSet("disc_language_saved", "1|2|auto|");
    if (choices != NULL) settingsSet("disc_language_choices", choices);
    else settingsUnset("disc_language_choices");
    start(NULL, NULL);
    expectChoices(name, &older);
    expectNothingKept(name);
}

static void olderChoicesComeBack(void) {
    giveBackOlder("f kept by an earlier version", NULL);
    /* Choices that are not as they are written change nothing: none of them is taken. */
    static const char* const malformed[] = {
        "",
        "2:",
        "2:/2:/2:/2:",
        "2:/2:/2:/2:/",
        "2:/2:/2:/2:/0/0",
        "2:/2:/2:/2:/0/0/",
        "2:/2:/2:/0/0/1",
        "2:/2:/2:/2:/2:/0/0/1",
        "2:/2:/2:/2:/0/0/1/",
        "2:/2:/2:/2:/0/0/1 more",
        "2:/2:/2:/2:/0/0/3",
        "2:/2:/2:/2:/0/2/1",
        "2:/2:/2:/2:/-1/0/1",
        "2:/2:/2:/4:/0/0/1",
        "2:/2:/2:/-1:/0/0/1",
        "2:/2:/2:/3:/0/0/1",
        "2:/2:/2:/2:mine/0/0/1",
        "2:/2:/2:/3:mi/ne/0/0/1",
        "2/2/2/2/0/0/1",
        /* an id a character longer than a category keeps */
        "2:/2:/2:/3:0123456789012345678901234567890123456789012345678901234567890123/0/0/1",
    };
    for (size_t i = 0; i < sizeof malformed / sizeof malformed[0]; i++) giveBackOlder(malformed[i], malformed[i]);
}

/* ---- the packs' folders --------------------------------------------------------------------- */

static char packDir[1024]; /* the pack folder, the test's own */

/* What the writers were given last, and how many packs' texts were written. */
static struct {
    char texts[1200], name[200], pictures[1200];
    int count;
} wrote;

static int writeTexts(const char* dir, const char* name, char* why, size_t size) {
    snprintf(wrote.texts, sizeof wrote.texts, "%s", dir);
    snprintf(wrote.name, sizeof wrote.name, "%s", name);
    wrote.pictures[0] = '\0';
    wrote.count++;
    char path[1300];
    snprintf(path, sizeof path, "%s/field.txt", dir);
    FILE* f = SDL_CreateDirectory(dir) ? fopen(path, "wb") : NULL;
    if (f == NULL) {
        snprintf(why, size, "Cannot write the pack in %s.", dir);
        return 0;
    }
    fputs("the disc's\n", f);
    fclose(f);
    snprintf(why, size, "1 texts written to %s.", dir);
    return 1;
}
int madeExport(GtImage* disc1, GtImage* disc2, const char* dir, const char* name, const GtExportFilter* filter,
               char* why, size_t size) {
    (void)disc1, (void)disc2, (void)filter;
    return writeTexts(dir, name, why, size);
}
int madeExportImage(GtImage* disc1, GtImage* disc2, const GtFont* base, const uint16_t* baseUni, int baseUniCount,
                    const char* dir, const char* name, const GtExportFilter* filter, char* why, size_t size) {
    (void)disc1, (void)disc2, (void)base, (void)baseUni, (void)baseUniCount, (void)filter;
    return writeTexts(dir, name, why, size);
}
int madePictures(GtImage* disc1, GtImage* disc2, const char* dir, int sourceMembers) {
    (void)disc1, (void)disc2, (void)sourceMembers;
    snprintf(wrote.pictures, sizeof wrote.pictures, "%s", dir);
    return 3;
}

/* A file in the pack folder as the player leaves it, and whether it is still so. */
static const char playersText[] = "the player's\n";
static void edit(const char* file) {
    char path[1300];
    snprintf(path, sizeof path, "%s/%s", packDir, file);
    FILE* f = fopen(path, "wb");
    EXPECTF(f != NULL && fputs(playersText, f) >= 0, "%s", path);
    if (f != NULL) fclose(f);
}
static int edited(const char* file) {
    char path[1300], text[64] = "";
    snprintf(path, sizeof path, "%s/%s", packDir, file);
    FILE* f = fopen(path, "rb");
    if (f == NULL) return 0;
    size_t n = fread(text, 1, sizeof text - 1, f);
    fclose(f);
    return n == strlen(playersText) && !strcmp(text, playersText);
}

/* The pack made now is `id`: the caller is told so, and its texts, its pictures and the message are of that folder.
 * `name` has its name as a pack keeps it. */
static void makePack(int which, const char* id, char name[128]) {
    char got[64] = "", why[1400] = "", dir[1200];
    snprintf(dir, sizeof dir, "%s/%s", packDir, id);
    EXPECTF(gameTextExportPack(which, got, sizeof got, why, sizeof why), "%s: %s", id, why);
    EXPECTF(!strcmp(got, id), "%s: its id is \"%s\"", id, got);
    EXPECTF(!strcmp(wrote.texts, dir), "%s: its texts are in %s", id, wrote.texts);
    EXPECTF(!strcmp(wrote.pictures, which == 1 ? "" : wrote.texts), "%s: its pictures are in %s", id, wrote.pictures);
    const char* told = strstr(why, dir);
    EXPECTF(told != NULL && strspn(told + strlen(dir), ".;") == 1, "%s: the message is \"%s\"", id, why);
    snprintf(name, 128, "%s", wrote.name);
}

/* No pack is made, and nothing written. */
static void makeNone(const char* what, int which, size_t idSize) {
    char got[64] = "", why[1400] = "";
    int before = wrote.count;
    EXPECTF(!gameTextExportPack(which, got, idSize, why, sizeof why), "%s: \"%s\" is made", what, got);
    EXPECTF(why[0], "%s: no message", what);
    EXPECTF(wrote.count == before, "%s: written to %s", what, wrote.texts);
}

/* A release's pack made again and again: each has a folder and a name of its own, and what is there stays. */
static void madeAgain(int which, const char* region) {
    const char* first = !strcmp(region, "JP") ? "jp-ja" : "us-en";
    char id[64], field[80], name[128], want[128];
    snprintf(field, sizeof field, "%s/field.txt", first);
    makePack(which, first, name);
    snprintf(want, sizeof want, "%s text", region);
    EXPECTF(!strcmp(name, want), "%s: named \"%s\"", first, name);
    edit(field);
    for (int n = 2; n <= 3; n++) {
        snprintf(id, sizeof id, "%s-%d", first, n);
        makePack(which, id, name);
        snprintf(want, sizeof want, "%s text %d", region, n);
        EXPECTF(!strcmp(name, want), "%s: named \"%s\"", id, name);
        EXPECTF(edited(field), "%s: the change to %s is gone", id, field);
    }
    /* a file takes a name too */
    char file[64];
    snprintf(file, sizeof file, "%s-4", first);
    edit(file);
    snprintf(id, sizeof id, "%s-5", first);
    makePack(which, id, name);
    EXPECTF(edited(file), "%s: the file %s is gone", id, file);
    makeNone("an id one character too long", which, strlen(id));
    /* every name taken */
    for (int n = 6; n <= 999; n++) {
        char path[1200];
        snprintf(path, sizeof path, "%s/%s-%d", packDir, first, n);
        if (!SDL_CreateDirectory(path)) EXPECTF(0, "%s: %s", path, SDL_GetError());
    }
    makeNone("no name is free", which, sizeof id);
    EXPECTF(edited(field), "the change to %s is gone", field);
}

/* Two translations whose images have one file name, each in a folder of its own. */
static void sameFileName(const GtImage* one, const GtImage* two, const char* first) {
    char id[64], field[80], names[2][128];
    snprintf(field, sizeof field, "%s/field.txt", first);
    settingsSet("text_image1", one->path);
    gameTextImageChanged();
    makePack(2, first, names[0]);
    edit(field);
    settingsSet("text_image1", two->path);
    gameTextImageChanged();
    snprintf(id, sizeof id, "%s-2", first);
    makePack(2, id, names[1]);
    EXPECTF(edited(field), "%s: the change to %s is gone", id, field);
    EXPECTF(strcmp(names[0], names[1]), "%s and %s are both named \"%s\"", first, id, names[0]);
    size_t length = strlen(names[1]);
    EXPECTF(length > 2 && !strcmp(names[1] + length - 2, " 2"), "%s: named \"%s\"", id, names[1]);
    for (const char* s = names[1]; *s;) {
        unsigned c = gtNextUtf8(&s);
        EXPECTF(c != 0x110000, "%s: a character of \"%s\" is cut", id, names[1]);
    }
}

/* The pack folder goes with all that is in it: a folder is listed before what it holds. */
static void removePacks(void) {
    int count = 0;
    char** list = SDL_GlobDirectory(packDir, NULL, 0, &count);
    for (int i = count; i-- > 0;) {
        char path[2300];
        snprintf(path, sizeof path, "%s/%s", packDir, list[i]);
        SDL_RemovePath(path);
    }
    SDL_free(list);
    SDL_RemovePath(packDir);
    EXPECT(!SDL_GetPathInfo(packDir, NULL));
}

static int packsKept(void) {
    char* cwd = SDL_GetCurrentDirectory();
    CHECK(cwd != NULL);
    snprintf(packDir, sizeof packDir, "%sxg-gametext_releasetest-%u", cwd, (unsigned)SDL_GetTicksNS());
    SDL_free(cwd);
    CHECK(!SDL_GetPathInfo(packDir, NULL)); /* what is removed at the end is the test's */
    CHECK(SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "XG_PACK_DIR", packDir, true));
    running = packImages[0].path;
    madeAgain(0, THIS_REGION);
    madeAgain(1, OTHER_REGION);
    sameFileName(&packImages[1], &packImages[2], "image-disc-1");
    /* the longest id: 47 characters of the file's name */
    char longest[64] = "image-x";
    memset(longest + 7, '-', 46);
    sameFileName(&packImages[3], &packImages[4], longest);
    removePacks();
    return 0;
}

/* A running disc that needs proportional print still has its own image. The
 * external image must remain available to read and to swap back to. */
static void proportionalDisc(void) {
    running = packImages[0].path;
    retail.image[0] = &packImages[0];
    retail.tried[0] = 1;
    discAtelier = 1;
    start("French", "fr");
    settingsSet("text_image1", packImages[1].path);
    gameTextImageChanged();
    gameTextSetLanguage(GT_SOURCE_IMAGE, NULL);
    settingsSet("text_second", "disc");
    EXPECT(gameTextSwapLanguage(setting("text_second")));
    EXPECT(gameTextSourceIs(GT_DIALOGUE, "disc") && !gameTextSourceIs(GT_DIALOGUE, "image"));
    EXPECT(sourceImage(sourceOf(GT_DIALOGUE), 1) == &packImages[0]);
    start("French", "fr");
    EXPECT(!strcmp(setting("text_second"), "image") && sourceImage(SRC_IMAGE, 1) == &packImages[1]);
    EXPECT(gameTextSwapLanguage(setting("text_second")));
    EXPECT(gameTextSourceIs(GT_DIALOGUE, "image") && !strcmp(setting("text_second"), "disc"));
    gameTextSetLanguage(GT_SOURCE_OTHER, NULL);
    EXPECT(sourceImage(SRC_IMAGE, 1) == &packImages[1]);
}

int main(void) {
    CHECK(SDL_setenv_unsafe("XG_SETTINGS", "none", 1) == 0);
    staysOpen(); /* first: it counts from an image's first question */
    releaseThenPatched();
    patchedThenRelease();
    choicesComeBack();
    longestPacksComeBack();
    olderChoicesComeBack();
    swaps();
    CHECK(packsKept() == 0);
    proportionalDisc();
    if (failures) {
        fprintf(stderr, "gametext_releasetest: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("gametext_releasetest: %d checks passed\n", checks);
    return 0;
}
