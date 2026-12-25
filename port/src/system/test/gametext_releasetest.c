/* Whether an image is a release's own disc (system/gametext.c, releaseImage) is found out once an image and forgotten
 * when that is closed: the next one opened may get its address. Here the files of the other release's discs are
 * exchanged for others while the game runs (gameTextOtherDiscs), and the names ask for the discs (namesImage).
 * gametext.c is included whole; its images are made up here, no disc. */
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

static int checks, failures;
#include "test/check.h"

/* ---- what gametext.c calls ---------------------------------------------------------------- */

GameState gameState;
s32 fieldMapNumber;
u8* rawFieldDialogBundle;
u16 crossedBoxGlyph[12];

int cdBootDiscNumber(void) { return 1; }
const char* cdSwapPath(int which) { (void)which; return NULL; }
const char* regionalSourcePath(int disc) { (void)disc; return NULL; }
void regionalSetPackCaptionReader(RegionalPackCaption reader) { (void)reader; }
int gameplayModOnDisc(void) { return 0; }
u8* getFontData(void) { return NULL; }
u32* getTextBundle(void) { return NULL; }
u8* getDeathblowName(s32 bank, s32 idx) { (void)bank; (void)idx; return NULL; }
u8* getWeaponName(s32 idx) { (void)idx; return NULL; }
u8* getTextBank24String(s32 idx) { (void)idx; return NULL; }
u8* getTextBank25String(s32 idx) { (void)idx; return NULL; }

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
};
static GtImage images[2];
static int opens[2], verified;

GtImage* madeOpen(const char* path, char* why, size_t size) {
    for (int i = 0; i < 2; i++) {
        if (strcmp(path, files[i].path)) continue;
        opens[i]++;
        images[i].disc = i + 1;
        images[i].path = files[i].path;
        return &images[i];
    }
    snprintf(why, size, "%s is gone", path);
    return NULL;
}
void madeClose(GtImage* image) {
    if (image == NULL) return;
    image->disc = 0;
    image->path = "";
}
const char* madePath(const GtImage* image) { return image->path; }
const char* madeRegion(const GtImage* image) { (void)image; return OTHER_REGION; }
int madeDisc(const GtImage* image) { return image->disc; }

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

int main(void) {
    CHECK(SDL_setenv_unsafe("XG_SETTINGS", "none", 1) == 0);
    staysOpen(); /* first: it counts from an image's first question */
    releaseThenPatched();
    patchedThenRelease();
    if (failures) {
        fprintf(stderr, "gametext_releasetest: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("gametext_releasetest: %d checks passed\n", checks);
    return 0;
}
