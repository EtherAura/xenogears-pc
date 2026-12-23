/*
 * The BIOS kanji font (system/krom.c, xg-5bv5a): B(51h) Krom2RawAdd's lookup
 * (func_800405C4) before and after an image is read, the shared blank glyph,
 * kromLoad's one buffer, "none", and the files it refuses.
 * folderOf, the default search's folders (xg-mzela): a bare name, one level, the root.
 * The default search itself, kromInit and kromLoad("") (xg-48kad): a usual BIOS name
 * in capitals beside the disc image, and a file of the wrong size skipped.
 *
 * krom.c is included whole (its `rom` pointer is checked directly). The images
 * are synthetic, written by this test into kromtest.tmp/ in the run folder and
 * removed at the end: the little-endian 16-bit word at each even offset o holds
 * (o >> 1) ^ flip, so a glyph is checked both by its address and by the 16
 * words a caller reads there. No BIOS data.
 *
 * settings.c and cd/setup.c are linked in; hwSafePoint and what cd/setup.c and
 * the disc reader want besides (the interface's text, the drive's disc change)
 * are stubbed. The player's files stay out: XG_SETTINGS=none for settings.ini,
 * XG_BIOS unset, and XG_DATA_DIR, the save folder the default search ends in,
 * an empty folder in kromtest.tmp/.
 */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../krom.c"
#include "cd/cd.h"
#include "test/env.h"

void hwSafePoint(void) {}

/* For cd/setup.c and the disc reader, as cd/test/setuptest.c has them (not used here). */
const char* l10nText(const char* english);
const char* l10nText(const char* english) { return english; }
int cdChangeDisc(const char* p) { (void)p; return 1; }
int cdInsertDisc(const char* p) { (void)p; return 1; }

static int checks;
#include "test/check.h"

#define TMP_DIR "kromtest.tmp"
#define DISC_DIR TMP_DIR "/disc" /* the default search's: the disc image's folder */
#define SAVE_DIR TMP_DIR "/save" /* and the save folder, empty */
#define NO_GLYPH ((u16*)-1)
#define LAST2 (CHARSET2 + 523 * GLYPH_SIZE) /* 84BEh, charset 2's 524th glyph */
#define LAST3 (CHARSET3 + 2964 * GLYPH_SIZE) /* 9872h: kuten 47-51, 889Fh being 16-01 */

static u8 image[BIOS_SIZE + 1];

/* The word the synthetic image `flip` holds at even offset `o`. */
static u16 wordAt(u32 o, u16 flip) {
    return (u16)((o >> 1) ^ flip);
}

/* Write the first `size` bytes of image `flip` (BIOS_SIZE + 1 at most) to `path`. */
static int writeImage(const char* path, u16 flip, size_t size) {
    for (u32 o = 0; o < BIOS_SIZE; o += 2) {
        image[o] = (u8)wordAt(o, flip);
        image[o + 1] = (u8)(wordAt(o, flip) >> 8);
    }
    image[BIOS_SIZE] = 0xA5;
    FILE* f = fopen(path, "wb");
    if (f == NULL) {
        return 0;
    }
    size_t n = fwrite(image, 1, size, f);
    return fclose(f) == 0 && n == size;
}

/* The loaded ROM is all of image `flip`. */
static int romHolds(u16 flip) {
    if (rom == NULL) {
        return 0;
    }
    for (u32 o = 0; o < BIOS_SIZE; o += 2) {
        if ((u16)(rom[o] | rom[o + 1] << 8) != wordAt(o, flip)) {
            return 0;
        }
    }
    return 1;
}

/* The loaded ROM is all zero. */
static int romZero(void) {
    if (rom == NULL) {
        return 0;
    }
    for (u32 o = 0; o < BIOS_SIZE; o++) {
        if (rom[o] != 0) {
            return 0;
        }
    }
    return 1;
}

/* `glyph` is the ROM's glyph at `offset` in image `flip`: its address, and the
 * 16 rows the callers read (the 16th is the next glyph's first). */
static int isGlyphAt(const u16* glyph, u32 offset, u16 flip) {
    if (rom == NULL || glyph != (const u16*)(rom + offset)) {
        return 0;
    }
    const u8* b = (const u8*)glyph;
    for (u32 i = 0; i < 16; i++) {
        if ((u16)(b[2 * i] | b[2 * i + 1] << 8) != wordAt(offset + 2 * i, flip)) {
            return 0;
        }
    }
    return 1;
}

/* `glyph` is a real address whose 16 rows are all zero. */
static int isBlank(const u16* glyph) {
    if (glyph == NULL || glyph == NO_GLYPH) {
        return 0;
    }
    for (int i = 0; i < 16; i++) {
        if (glyph[i] != 0) {
            return 0;
        }
    }
    return 1;
}

/* Codes outside both charsets and charset 2's gaps have no glyph. */
static int gapsHaveNone(void) {
    return func_800405C4(0x0041) == NO_GLYPH && func_800405C4(0x817F) == NO_GLYPH &&
           func_800405C4(0x84BF) == NO_GLYPH && func_800405C4(0x9873) == NO_GLYPH;
}

/* Image `flip` is the one loaded, from `path`: every glyph checked here at its offset. */
static int loaded(u8* at, const char* path, u16 flip) {
    return rom == at && kromPath() != NULL && strcmp(kromPath(), path) == 0 && romHolds(flip) &&
           isGlyphAt(func_800405C4(0x8140), CHARSET2, flip) && isGlyphAt(func_800405C4(0x84BE), LAST2, flip) &&
           isGlyphAt(func_800405C4(0x889F), CHARSET3, flip) && isGlyphAt(func_800405C4(0x9872), LAST3, flip);
}

/* folderOf(`path`, `up`) into a `size`-byte buffer returns `ok` with `want` there. */
static int folderIs(const char* path, int up, size_t size, int ok, const char* want) {
    char dir[MAX_PATH_LEN];
    memset(dir, 'x', sizeof dir);
    return folderOf(path, up, dir, size) == ok && strcmp(dir, want) == 0;
}

int main(void) {
    testSetEnv("XG_SETTINGS", "none");
    SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "XG_BIOS");
    CHECK(testSetEnv("XG_DATA_DIR", SAVE_DIR) == 0);
    CHECK(settingsGet("bios") == NULL);

    /* The default search's folders: beside the disc image (up 0), the one above (up 1). */
    CHECK(folderIs("a/b/disc.bin", 0, MAX_PATH_LEN, 1, "a/b/"));
    CHECK(folderIs("a/b/disc.bin", 1, MAX_PATH_LEN, 1, "a/"));
    CHECK(folderIs("a/disc.bin", 0, MAX_PATH_LEN, 1, "a/"));
    CHECK(folderIs("a/disc.bin", 1, MAX_PATH_LEN, 1, "")); /* the current folder */
    CHECK(folderIs("disc.bin", 0, MAX_PATH_LEN, 1, ""));
    CHECK(folderIs("disc.bin", 1, MAX_PATH_LEN, 1, "../"));
    CHECK(folderIs("/disc.bin", 0, MAX_PATH_LEN, 1, "/"));
    CHECK(folderIs("/disc.bin", 1, MAX_PATH_LEN, 0, "")); /* nothing above the root */
    CHECK(folderIs("/a/disc.bin", 1, MAX_PATH_LEN, 1, "/"));
    CHECK(folderIs("a\\b\\disc.bin", 1, MAX_PATH_LEN, 1, "a\\"));
    /* Further up: "../" a level past the current folder, nothing past the root. */
    CHECK(folderIs("a/b/disc.bin", 3, MAX_PATH_LEN, 1, "../"));
    CHECK(folderIs("disc.bin", 2, MAX_PATH_LEN, 1, "../../"));
    CHECK(folderIs("/a/disc.bin", 2, MAX_PATH_LEN, 0, ""));
    /* A path or folder that does not fit: 0, nothing kept. */
    CHECK(folderIs("d", 1, 4, 1, "../"));
    CHECK(folderIs("d", 2, 7, 1, "../../"));
    CHECK(folderIs("d", 2, 6, 0, ""));
    CHECK(folderIs("a/disc.bin", 0, 11, 1, "a/"));
    CHECK(folderIs("a/disc.bin", 0, 10, 0, ""));
    const char* good = TMP_DIR "/good.bin";
    const char* other = TMP_DIR "/other.bin";
    const char* shorter = TMP_DIR "/short.bin";
    const char* longer = TMP_DIR "/long.bin";
    const char* missing = TMP_DIR "/missing.bin";
    const char* disc = DISC_DIR "/disc.bin"; /* never made: only its folder counts */
    const char* upper = DISC_DIR "/SCPH5501.BIN";
    const char* mixed = DISC_DIR "/Scph7001.bin";
    SDL_RemovePath(good); /* left by an earlier run */
    SDL_RemovePath(other);
    SDL_RemovePath(shorter);
    SDL_RemovePath(longer);
    SDL_RemovePath(upper);
    SDL_RemovePath(mixed);
    SDL_RemovePath(DISC_DIR);
    SDL_RemovePath(SAVE_DIR);
    SDL_RemovePath(TMP_DIR);
    CHECK(SDL_CreateDirectory(TMP_DIR));
    CHECK(SDL_CreateDirectory(DISC_DIR) && SDL_CreateDirectory(SAVE_DIR));

    /* Before any load: -1 outside the charsets and in a gap, one blank glyph for the rest. */
    CHECK(rom == NULL && kromPath() == NULL);
    CHECK(gapsHaveNone());
    u16* blank = func_800405C4(0x8140);
    CHECK(isBlank(blank));
    CHECK(func_800405C4(0x889F) == blank);
    CHECK(func_800405C4(0x84BE) == blank && func_800405C4(0x9872) == blank);

    /* An image: each charset's first and last glyph at its offset. */
    CHECK(writeImage(good, 0x0000, BIOS_SIZE));
    CHECK(kromLoad(good) == 1);
    u8* first = rom;
    CHECK(first != NULL);
    CHECK(loaded(first, good, 0x0000));
    CHECK(gapsHaveNone());
    /* Trail 7Fh shows 7Eh's glyph (897Eh: kuten 17-63, charset 3's glyph 156). */
    CHECK(isGlyphAt(func_800405C4(0x897E), CHARSET3 + 156 * GLYPH_SIZE, 0x0000));
    CHECK(func_800405C4(0x897F) == func_800405C4(0x897E));
    CHECK(func_800405C4(0x977F) == func_800405C4(0x977E) && func_800405C4(0x977E) != NO_GLYPH);
    /* Only the code's low 16 bits count (a sign-extended halfword too). */
    CHECK(func_800405C4(0x18140) == func_800405C4(0x8140));
    CHECK(func_800405C4((s32)(s16)0x9872) == func_800405C4(0x9872));

    /* A second image goes into the first one's memory. */
    u16* held = func_800405C4(0x8140); /* a glyph pointer the game holds */
    CHECK(writeImage(other, 0xFFFF, BIOS_SIZE));
    CHECK(kromLoad(other) == 1);
    CHECK(loaded(first, other, 0xFFFF));
    CHECK(isGlyphAt(held, CHARSET2, 0xFFFF));

    /* A byte short, a byte over, no file: refused, the image before kept. */
    CHECK(writeImage(shorter, 0x1234, BIOS_SIZE - 1));
    CHECK(kromLoad(shorter) == 0);
    CHECK(loaded(first, other, 0xFFFF));
    CHECK(writeImage(longer, 0x1234, BIOS_SIZE + 1));
    CHECK(kromLoad(longer) == 0);
    CHECK(loaded(first, other, 0xFFFF));
    CHECK(kromLoad(missing) == 0);
    CHECK(loaded(first, other, 0xFFFF));

    /* "none": the glyphs zeroed at the same address, no path, lookups blank. */
    CHECK(kromLoad("none") == 1);
    CHECK(rom == first && romZero());
    CHECK(kromPath() == NULL);
    CHECK(isBlank(held));
    CHECK(isBlank(func_800405C4(0x8140)) && isBlank(func_800405C4(0x9872)));
    CHECK(gapsHaveNone());

    /* An image after "none" goes into the same memory again. */
    CHECK(kromLoad(good) == 1);
    CHECK(loaded(first, good, 0x0000));

    /* The default search with no usual name beside the disc image, above it or in the save folder: nothing. */
    CHECK(kromLoad("none") == 1);
    kromInit(disc);
    CHECK(kromPath() == NULL);
    CHECK(kromLoad("") == 0 && kromPath() == NULL);
    /* One in capitals beside the disc image, as a folder copied from another system has it: found. */
    CHECK(writeImage(upper, 0x5501, BIOS_SIZE));
    kromInit(disc);
    CHECK(loaded(first, upper, 0x5501));
    CHECK(kromLoad("none") == 1);
    CHECK(kromLoad("") == 1);
    CHECK(loaded(first, upper, 0x5501));
    /* A byte short: skipped for the image under a later name. */
    CHECK(writeImage(upper, 0x5501, BIOS_SIZE - 1));
    CHECK(writeImage(mixed, 0x7001, BIOS_SIZE));
    CHECK(kromLoad("none") == 1);
    CHECK(kromLoad("") == 1);
    CHECK(loaded(first, mixed, 0x7001));

    CHECK(SDL_RemovePath(good) && SDL_RemovePath(other));
    CHECK(SDL_RemovePath(shorter) && SDL_RemovePath(longer));
    CHECK(SDL_RemovePath(upper) && SDL_RemovePath(mixed));
    CHECK(SDL_RemovePath(DISC_DIR) && SDL_RemovePath(SAVE_DIR));
    CHECK(SDL_RemovePath(TMP_DIR));
    printf("kromtest: ok (%d checks)\n", checks);
    return 0;
}
