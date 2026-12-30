/* The setup screen's discovery (cd/setup.c) on synthetic images in scratch
 * folders: images in a folder and in the folders in it (three levels down),
 * links to folders, .cue before .bin, a sheet naming its file in another case,
 * region and disc order, the starting/other pick, the BIOS search by name and
 * size, the text for images given as descriptors (the Android app's), and the
 * unattended rule. */
#include "cd/setup.h"
#include "cd/cd.h"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#ifdef _WIN32
#include <direct.h>
#define chdir _chdir
#else
#include <unistd.h>
#endif
#ifdef __linux__
#include <fcntl.h>
#endif

static int checks, failures;
#include "test/check.h"

/* The interface's translations (ui/l10n.cpp) are not linked here: the search's
 * line for an image it left out (cd/setup.h cdSetupSkipLine) in English,
 * but for the not-Xenogears reason: a stand-in translation, so the setup
 * screen's line (cdSetupSkipLine) is seen to take the interface's text. While
 * `translating` is set, the checks' own reasons (`reasons`) have one too: the
 * English after REASON_TRANSLATED, whose '%' is text, not a conversion. */
#define FOREIGN_TRANSLATED "%s [translated: not Xenogears]"
#define REASON_TRANSLATED "[50%s] "
static int translating;

/* What a damaged Xenogears image, or the other release's disc, is refused with (cd/verify.c, cd/setup.c), as the
 * player reads it in English. */
enum {
    NO_IDENTITY, NO_CNF, OTHER_BOOT, NO_FILE_TABLE, NO_DIRECTORIES, PAST_THE_END, BAD_TABLES, BAD_DIRECTORY, CUT_SHORT,
    US_DISC, JP_DISC, REASONS
};
static const char* const reasons[REASONS] = {
    "No Xenogears disc identity at sector 23. Choose a complete raw disc image.",
    "Cannot read SYSTEM.CNF from the ISO directory. The image is incomplete or malformed.",
    "The boot executable does not match a supported US/JP Xenogears disc identity.",
    "Cannot read the complete Xenogears file table.",
    "Cannot read the Xenogears directory table.",
    "A file-table entry extends beyond the image. Check that all .cue BINARY files are complete.",
    "Invalid Xenogears file/directory table or disc-number mismatch.",
    "A directory points outside the Xenogears file table.",
    "The image is incomplete or malformed.",
    "This is a US disc; this game build requires JP images.",
    "This is a JP disc; this game build requires US images.",
};

/* What a .chd or .pbp is refused with by its reader (cd/container.c; TRACK_LIMIT: cd/disc.c): the reasons with no value
 * in them, as the player reads them in English. */
enum {
    GD_ROM, NO_CD, PART_FRAMES, NO_CHD_MEMORY, PAST_CHD_END, NO_TRACKS, NO_PBP, NO_PBP_DISC, NO_DISC_LIST, NO_DISCS,
    PSP_GAME, PBP_CUT_SHORT, ENCRYPTED, PAST_INDEX, NO_PBP_MEMORY, NO_BLOCK_INDEX, NOT_UNPACKED, NO_CONTAINER,
    NO_IMAGE_MEMORY, DAMAGED_CHD, CHILD_CHD, OTHER_CHD, TRACK_LIMIT, CONTAINER_REASONS
};
static const char* const containerReasons[CONTAINER_REASONS] = {
    "the .chd is a GD-ROM, not a PlayStation CD",
    "the .chd holds no CD (a hard disk's or a DVD's image: make one with chdman createcd)",
    "the .chd's hunks are not whole CD frames",
    "out of memory opening the .chd",
    "the .chd's tracks run past its end",
    "the .chd has no tracks",
    "the .pbp cannot be read",
    "the .pbp holds no PlayStation disc",
    "the .pbp's list of discs cannot be read",
    "the .pbp lists no discs",
    "the .pbp holds no PlayStation disc (a PSP game, or a kind of .pbp the port does not read)",
    "the .pbp's disc is cut short",
    "the .pbp's disc is encrypted (a PlayStation Store copy) or damaged: make a .cue/.bin image of your disc instead",
    "the .pbp's disc is larger than its index",
    "out of memory opening the .pbp",
    "the .pbp's block index cannot be read",
    "the .pbp's disc does not unpack (encrypted, as a PlayStation Store copy is, or damaged): make a .cue/.bin image of "
    "your disc instead",
    "not a .chd or .pbp disc image",
    "out of memory opening the disc image",
    "the .chd cannot be read (it may be damaged or incomplete): copy it again, or make a new one with chdman createcd",
    "the .chd was made as the difference from another .chd (its parent) and cannot be used alone: make a complete one "
    "with chdman createcd",
    "the .chd is of a version or compression the port does not read: make it again with a current chdman createcd",
    "the disc image has too many or too long tracks",
};

/* What cdVerifyPair says of two images that are no pair, or of no image at all (cd/verify.c), in English. */
enum { OTHER_REGION, SAME_DISC, NO_PATH, PAIR_REASONS };
static const char* const pairReasons[PAIR_REASONS] = {
    "The two images have different regions. Choose both discs from the same release.",
    "Both images are the same disc number. Choose Disc 1 and Disc 2.",
    "Choose a Xenogears .cue image (or a raw 2352-byte .bin).",
};

const char* l10nText(const char* english);
const char* l10nText(const char* english) {
    enum { FIXED = REASONS + CONTAINER_REASONS };
    static char translated[FIXED + PAIR_REASONS][256];
    if (strstr(english, "Not a Xenogears disc")) return FOREIGN_TRANSLATED;
    for (int i = 0; translating && i < FIXED + PAIR_REASONS; i++) {
        const char* reason = i < REASONS ? reasons[i] : i < FIXED ? containerReasons[i - REASONS] : pairReasons[i - FIXED];
        if (strcmp(english, reason) != 0) continue;
        snprintf(translated[i], sizeof translated[i], "%s%s", REASON_TRANSLATED, reason);
        return translated[i];
    }
    return english;
}

/* A minimal raw image that cdVerifyImage accepts (as verifytest.c's). */
static uint8_t image[80 * 2352];
static uint8_t* sector(int i) {
    return image + i * 2352 + 24;
}
static void put32(uint8_t* p, unsigned n) {
    for (int i = 0; i < 4; i++) p[i] = (uint8_t)(n >> (8 * i));
}
static void fixture(int disc, int jp) {
    memset(image, 0, sizeof image);
    for (int i = 0; i < 80; i++) image[i * 2352 + 15] = 2;
    memcpy(sector(23), disc == 1 ? "DS01_XENOGEARS" : "DS02_XENOGEARS", 14);
    uint8_t* p = sector(16);
    p[0] = 1;
    memcpy(p + 1, "CD001", 5);
    put32(p + 158, 44);
    put32(p + 166, 2048);
    p = sector(44);
    p[0] = 46;
    put32(p + 2, 43);
    put32(p + 10, 100);
    p[32] = 12;
    memcpy(p + 33, "SYSTEM.CNF;1", 12);
    const char* boot = jp ? disc == 1 ? "SLPS_011.60" : "SLPS_011.61" : disc == 1 ? "SLUS_006.64" : "SLUS_006.69";
    snprintf((char*)sector(43), 2048, "BOOT = cdrom:\\%s;1\r\n", boot);
    p = sector(24);
    p[0] = 45;
    put32(p + 3, 2048);
    memset(p + 7, 255, 3);
    p = sector(40);
    memset(p, 255, 120);
    p[0] = 1;
    p[1] = 0;
    p[120] = (uint8_t)disc;
}
static int save(const char* path, size_t size) {
    FILE* f = fopen(path, "wb");
    if (!f) return 0;
    int ok = fwrite(image, 1, size, f) == size;
    return fclose(f) == 0 && ok;
}
static int text(const char* path, const char* body) {
    FILE* f = fopen(path, "wb");
    if (!f) return 0;
    fputs(body, f);
    return fclose(f) == 0;
}
/* A BIOS image's stand-in: `size` zero bytes (512 KB: one the search takes). */
static int zeros(const char* path, size_t size) {
    static const uint8_t zero[0x80000];
    FILE* f = fopen(path, "wb");
    if (!f) return 0;
    int ok = fwrite(zero, 1, size, f) == size;
    return fclose(f) == 0 && ok;
}
/* A .pbp its reader refuses, `size` bytes long (container.c's layout): a header with DATA.PSAR at 0x28, the
 * characters of `magic` there, and 0xFF all over the place of a disc's table of contents. */
static int refusedPbp(const char* path, const char* magic, long size) {
    enum { PSAR = 0x28 };
    uint8_t head[PSAR] = {0, 'P', 'B', 'P'}, toc[0x3FC];
    put32(head + 0x24, PSAR);
    memset(toc, 0xFF, sizeof toc);
    FILE* f = fopen(path, "wb");
    if (!f) return 0;
    int ok = fwrite(head, sizeof head, 1, f) == 1 && fwrite(magic, strlen(magic), 1, f) == 1 &&
             fseek(f, PSAR + 0x800, SEEK_SET) == 0 && fwrite(toc, sizeof toc, 1, f) == 1 &&
             fseek(f, size - 1, SEEK_SET) == 0 && fwrite("", 1, 1, f) == 1;
    return fclose(f) == 0 && ok;
}
/* `n` bytes written over a file's own from `at` on. */
static int patch(const char* path, long at, const void* bytes, size_t n) {
    FILE* f = fopen(path, "r+b");
    if (!f) return 0;
    int ok = fseek(f, at, SEEK_SET) == 0 && fwrite(bytes, n, 1, f) == 1;
    return fclose(f) == 0 && ok;
}
/* A .chd of version 5 (its big-endian header, as libchdr's chd.h lays it out): one hunk of `hunk` bytes, not
 * compressed and not stored, and one metadata entry `tag` that says `says` (none: NULL). */
static int smallChd(const char* path, unsigned hunk, const char* tag, const char* says) {
    enum { HEADER = 124, META = HEADER + 4 /* the map of one hunk */ };
    uint8_t file[META + 16 + 128] = "MComprHD";
    size_t n = tag ? strlen(says) + 1 : 0;
    if (META + 16 + n > sizeof file) return 0;
    const struct {
        int at;
        unsigned value;
    } fields[] = {{8, HEADER}, {12, 5}, {36, hunk} /* the size of it all */, {44, HEADER} /* the map */,
                  {52, tag ? META : 0}, {56, hunk}, {60, hunk} /* a unit */, {META + 4, (unsigned)n}};
    for (size_t i = 0; i < SDL_arraysize(fields); i++)
        for (int b = 0; b < 4; b++) file[fields[i].at + b] = (uint8_t)(fields[i].value >> (24 - 8 * b));
    if (tag) {
        memcpy(file + META, tag, 4);
        memcpy(file + META + 16, says, n);
    }
    FILE* f = fopen(path, "wb");
    if (!f) return 0;
    int ok = fwrite(file, sizeof file, 1, f) == 1;
    return fclose(f) == 0 && ok;
}

/* ---- the images given as descriptors (cdSetupLeftOut) ---- */

/* The files' names for their descriptors, as the Android loader keeps them (system/android.c androidPathName): the
 * path itself for one it has no name for. */
static struct {
    int fd;
    const char* name;
} given[16];
static int givenCount;
static void give(int fd, const char* name) {
    given[givenCount].fd = fd;
    given[givenCount++].name = name;
}
static const char* givenName(const char* path) {
    int fd = -1;
    if (sscanf(path, "/proc/self/fd/%d", &fd) != 1) return path;
    for (int i = 0; i < givenCount; i++)
        if (given[i].fd == fd) return given[i].name;
    return path;
}
static int wholeUtf8(const char* s) {
    while (*s)
        if (SDL_StepUTF8(&s, NULL) == SDL_INVALID_UNICODE_CODEPOINT) return 0;
    return 1;
}
#define UNREADABLE(name) name " was left out: it cannot be read. Check that the file is there and can be opened."

/* The list and the text, with descriptors that are not open (60001 on): each a file that cannot be read, on every
 * system. */
static int leftOutListChecks(void) {
    char out[4096], whole[4096];
    givenCount = 0;
    give(60001, "Sub/One.iso");
    /* Japanese (3 bytes each) and a character of 4: the cuts below fall in each of them */
    give(60002, "\xe3\x82\xbc\xe3\x83\x8e\xf0\x9f\x92\xbf" "2.iso");
    give(60003, "3.img");
    give(60004, "4.img");
    give(60005, "5.img");
    give(60006, "6.img");
    give(60007, "7.img");
    give(60008, "8.img");
    give(60009, "9.img");
    give(60010, "10.img");
    give(60011, "");

    /* Nothing to say: no list, none in it, no descriptor's number, one with no name (60011, 60012). */
    const char* nothing[] = {NULL, "", ",", ",,,", "abc", "0", "00", "-5", "-60001", "+60001", " 60001", "60001 ",
                             "60001x", "60001 60002", "60001;60002", "0xEA61", "65536", "4294967297", "18446744073709551617",
                             "99999999999999999999999999999999", "60011", "60012", "x,,-1,60012,"};
    for (size_t i = 0; i < sizeof nothing / sizeof nothing[0]; i++) {
        memset(out, 'x', sizeof out);
        CHECK(cdSetupLeftOut(nothing[i], "US", givenName, out, sizeof out) == 0 && out[0] == '\0');
    }

    /* The files' names, not their folders or the descriptors' paths; each once, whatever is between them. */
    CHECK(cdSetupLeftOut("60001", "US", givenName, out, sizeof out) == 1 && !strcmp(out, UNREADABLE("One.iso")));
    CHECK(cdSetupLeftOut(",60001,,x,60003,-7,60001,060003,99999999999,", NULL, givenName, out, sizeof out) == 2);
    CHECK(!strcmp(out, UNREADABLE("One.iso") "\n" UNREADABLE("3.img")));

    give(-1, "Sub/Locked.img");
    CHECK(cdSetupLeftOut("-1,-1,60001", "US", givenName, out, sizeof out) == 2);
    CHECK(!strcmp(out, UNREADABLE("Locked.img") "\n" UNREADABLE("One.iso")));

    /* CD_SETUP_SKIP_MAX of them, then how many more. */
    CHECK(cdSetupLeftOut("60001,60002,60003,60004,60005,60006,60007,60008", "US", givenName, out, sizeof out) == 8);
    CHECK(strstr(out, "8.img was left out") && !strstr(out, "(+"));
    CHECK(cdSetupLeftOut("60001,60002,60003,60004,60005,60006,60007,60008,60009,60010", "US", givenName, whole,
                         sizeof whole) == 10);
    size_t full = strlen(whole), n = strlen(out);
    CHECK(!strncmp(whole, out, n) && !strcmp(whole + n, "\n(+2)"));

    /* Any size: as much of that text as fits, in whole characters, NUL-terminated, nothing past the buffer. */
    for (size_t size = 1; size <= full + 1; size++) {
        memset(out, 'x', sizeof out);
        CHECK(cdSetupLeftOut("60001,60002,60003,60004,60005,60006,60007,60008,60009,60010", "US", givenName, out,
                             size) == 10);
        CHECK(memchr(out, '\0', size) != NULL && out[size] == 'x');
        n = strlen(out);
        CHECK(!strncmp(out, whole, n) && wholeUtf8(out) && n + 3 >= size - 1);
    }
    CHECK(n == full);
    memset(out, 'x', sizeof out);
    CHECK(cdSetupLeftOut("60001", "US", givenName, out, 0) == 1 && out[0] == 'x');
    CHECK(cdSetupLeftOut("60001", "US", givenName, NULL, 0) == 1);

    /* A name longer than a line holds, of 2-byte characters. */
    static char longName[3001];
    for (int i = 0; i < 1500; i++) memcpy(longName + 2 * i, "\xc3\xa9", 2);
    given[0].name = longName;
    CHECK(cdSetupLeftOut("60001,60003", "US", givenName, out, sizeof out) == 2);
    CHECK(strlen(out) > 1000 && strlen(out) % 2 == 0 && wholeUtf8(out) && !strncmp(out, longName, strlen(out)));
    return 0;
}

#ifdef __linux__
/* cdSetupLeftOut of the one file at `path`, opened as the app opens it, its name `name`. -1 when it cannot be opened,
 * or was closed or its position moved. */
static int leftOutOf(const char* path, const char* name, const char* region, char* out, size_t size) {
    char list[16];
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    givenCount = 0;
    give(fd, name);
    snprintf(list, sizeof list, "%d", fd);
    int left = cdSetupLeftOut(list, region, givenName, out, size);
    if (lseek(fd, 0, SEEK_CUR) != 0 || close(fd) != 0) return -1;
    return strstr(out, "/proc/") || strstr(out, "as-stored") ? -1 : left;
}
#endif

/* A .pbp of two discs (container.c's layout: a header, PSTITLEIMG000000, two PSISOIMG0000 with their blocks stored),
 * the first of zero-filled sectors and the second US Disc 2. */
static int pbpOfTwo(const char* path) {
    enum { PSAR = 0x100, FIRST = 0x1000, BLOCK = 16 * 2352, BLOCKS = 80 / 16, EACH = 0x100000 + BLOCKS * BLOCK };
    FILE* f = fopen(path, "wb");
    if (!f) return 0;
    uint8_t head[0x28] = {0, 'P', 'B', 'P'}, offsets[8];
    put32(head + 0x24, PSAR);
    put32(offsets, FIRST);
    put32(offsets + 4, FIRST + EACH);
    int ok = fwrite(head, sizeof head, 1, f) == 1 && fseek(f, PSAR, SEEK_SET) == 0 &&
             fwrite("PSTITLEIMG000000", 16, 1, f) == 1 && fseek(f, PSAR + 0x200, SEEK_SET) == 0 &&
             fwrite(offsets, sizeof offsets, 1, f) == 1;
    for (int d = 0; d < 2; d++) {
        long iso = PSAR + FIRST + d * (long)EACH;
        /* the lead-out at sector 80 (00:03:05), track 1 at 0 (00:02:00) */
        const uint8_t toc[20] = {0x41, 0, 0xA2, 0, 0, 0, 0, 0x00, 0x03, 0x05, 0x41, 0, 0x01, 0, 0, 0, 0, 0x00, 0x02, 0x00};
        uint8_t index[BLOCKS * 32] = {0};
        for (int b = 0; b < BLOCKS; b++) {
            put32(index + 32 * b, (unsigned)(b * BLOCK));
            index[32 * b + 4] = BLOCK & 0xFF;
            index[32 * b + 5] = BLOCK >> 8;
        }
        if (d == 0) memset(image, 0, sizeof image);
        else fixture(2, 0);
        memset(image + 1, 0xFF, 10); /* the first sector's sync */
        ok = ok && fseek(f, iso, SEEK_SET) == 0 && fwrite("PSISOIMG0000", 12, 1, f) == 1 &&
             fseek(f, iso + 0x800, SEEK_SET) == 0 && fwrite(toc, sizeof toc, 1, f) == 1 &&
             fseek(f, iso + 0x4000, SEEK_SET) == 0 && fwrite(index, sizeof index, 1, f) == 1 &&
             fseek(f, iso + 0x100000, SEEK_SET) == 0 && fwrite(image, sizeof image, 1, f) == 1;
    }
    return fclose(f) == 0 && ok;
}

#ifdef __linux__
/* Files through their descriptors: root/given/files/as-stored.bin, each case written over the last. */
static int leftOutFileChecks(const char* root) {
    char dir[1024], path[1100], out[4096], why[256];
    CdImageInfo info;
    snprintf(dir, sizeof dir, "%s/given/files", root); CHECK(SDL_CreateDirectory(dir));
    snprintf(path, sizeof path, "%s/as-stored.bin", dir);

    /* Another game's, under the name it was given, in the interface's language. */
    memset(image, 0, sizeof image);
    CHECK(save(path, sizeof image));
    CHECK(leftOutOf(path, "PS1/Spiel \xc3\x9c.bin", "US", out, sizeof out) == 1);
    CHECK(!strcmp(out, "Spiel \xc3\x9c.bin [translated: not Xenogears]"));

    /* A disc the game can use: nothing to say, of its own release and where any will do. */
    fixture(1, 0);
    CHECK(save(path, sizeof image));
    CHECK(leftOutOf(path, "good.bin", "US", out, sizeof out) == 0 && out[0] == '\0');
    CHECK(leftOutOf(path, "good.bin", NULL, out, sizeof out) == 0 && out[0] == '\0');
    /* The other release's is a Xenogears disc, and told as one. */
    CHECK(leftOutOf(path, "good.bin", "JP", out, sizeof out) == 1);
    CHECK(!strcmp(out, "good.bin: This is a US disc; this game build requires JP images."));

    /* A raw copy cut short: within a sector, then between two (its file at sector 45 is gone). */
    CHECK(save(path, sizeof image - 100));
    CHECK(leftOutOf(path, "cut.bin", "US", out, sizeof out) == 1);
    CHECK(!strcmp(out, "cut.bin: The image is incomplete or malformed."));
    CHECK(save(path, 45 * 2352));
    CHECK(leftOutOf(path, "cut.bin", "US", out, sizeof out) == 1);
    CHECK(!strncmp(out, "cut.bin: A file-table entry extends beyond the image.", 53));

    /* 2048-byte sectors: a whole disc is one the game reads, and the other release's is not a lossy copy. */
    for (int i = 0; i < 80; i++) memmove(image + i * 2048, sector(i), 2048);
    CHECK(save(path, 80 * 2048));
    CHECK(cdVerifyImage(path, &info, why, sizeof why));
    CHECK(leftOutOf(path, "Disc 1.iso", "US", out, sizeof out) == 0 && out[0] == '\0');
    CHECK(leftOutOf(path, "Disc 1.iso", "JP", out, sizeof out) == 1);
    CHECK(!strcmp(out, "Disc 1.iso: This is a US disc; this game build requires JP images."));
    /* One that lacks part of the disc, cut between sectors and within one. */
    for (int extra = 0; extra <= 100; extra += 100) {
        CHECK(save(path, 24 * 2048 + (size_t)extra));
        CHECK(leftOutOf(path, "xg/Disc 1.iso", "US", out, sizeof out) == 1);
        CHECK(strstr(out, "Disc 1.iso: Incomplete 2048-byte ISO") && strstr(out, "raw CUE/BIN copy (2352"));
    }

    /* MODE2/2336 sectors, cut short: still Xenogears. */
    fixture(1, 0);
    for (int i = 0; i < 80; i++) memmove(image + i * 2336, image + i * 2352 + 16, 2336);
    CHECK(save(path, 24 * 2336));
    CHECK(leftOutOf(path, "m2.img", "US", out, sizeof out) == 1);
    CHECK(!strcmp(out, "m2.img: Cannot read SYSTEM.CNF from the ISO directory. The image is incomplete or malformed."));

    /* Containers their reader refuses: its reason, after the file's name. */
    memset(image, 0, sizeof image);
    memcpy(image, "\0PBP", 4);
    CHECK(save(path, 4096));
    CHECK(leftOutOf(path, "bad.pbp", "US", out, sizeof out) == 1);
    CHECK(!strcmp(out, "bad.pbp: the .pbp holds no PlayStation disc"));
    memcpy(image, "MComprHD", 8);
    CHECK(save(path, 4096));
    CHECK(leftOutOf(path, "bad.chd", "US", out, sizeof out) == 1);
    CHECK(!strncmp(out, "bad.chd: ", 9) && out[9] != '\0' && !strstr(out, "cd: "));

    /* A .pbp with one disc the game can use is not left out; with none, it is, once. */
    CHECK(pbpOfTwo(path));
    CHECK(leftOutOf(path, "two.pbp", "US", out, sizeof out) == 0 && out[0] == '\0');
    CHECK(leftOutOf(path, "two.pbp", "JP", out, sizeof out) == 1);
    CHECK(!strncmp(out, "two.pbp: No Xenogears disc identity", 35) && !strstr(out, "\n"));

    CHECK(SDL_RemovePath(path) && SDL_RemovePath(dir));
    snprintf(dir, sizeof dir, "%s/given", root); CHECK(SDL_RemovePath(dir));
    return 0;
}
#endif

/* ---- names in a copied cue sheet or playlist ---- */

static int writeCue(const char* cue, const char* name) {
    char body[256];
    snprintf(body, sizeof body, "FILE \"%s\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n", name);
    return text(cue, body);
}

/* The same name in a sheet and in both playlist orders. Disc 0 means neither should accept it. */
static int namedDisc(const char* cue, const char* list, const char* name, const char* other, const char* region,
                     int disc) {
    CdImageInfo info;
    CdPlaylist pair;
    char why[1024], body[256];
    CHECK(writeCue(cue, name));
    int ok = cdVerifyImage(cue, &info, why, sizeof why);
    EXPECTF(disc ? ok && info.disc == disc && !strcmp(info.region, region) : !ok,
            "cue %s, expected disc %d, got %d", name, disc, info.disc);
    for (int i = 0; i < 2; i++) {
        snprintf(body, sizeof body, "%s\n%s\n", i ? other : name, i ? name : other);
        CHECK(text(list, body));
        ok = cdResolvePlaylist(list, region, &pair);
        EXPECTF(disc ? ok && pair.info[i].disc == disc && pair.info[1 - i].disc == 3 - disc : !ok,
                "playlist %s at entry %d with %s, expected disc %d", name, i + 1, other, disc);
    }
    return 0;
}

static int copiedNameChecks(const char* root) {
    static const char* const names[][2] = {
        {"Tracks/Moon.bin", "Tracks/Sun.bin"},
        {"Tracks\\Moon.bin", "Tracks\\Sun.bin"},
        {"Tracks/MOON.BIN", "Tracks/SUN.BIN"},
        {"tracks\\MOON.BIN", "tracks\\SUN.BIN"},
        {".\\Tracks/../tracks\\MOON.BIN", "./Tracks\\SUN.BIN"},
    };
    char dir[1024], cue[1100], list[1100], path[1100];
    snprintf(dir, sizeof dir, "%s/copied", root);
    snprintf(cue, sizeof cue, "%s/disc.cue", dir);
    snprintf(list, sizeof list, "%s/pair.m3u8", dir);
    snprintf(path, sizeof path, "%s/Tracks", dir); CHECK(SDL_CreateDirectory(path));
    for (int i = 0; i < 2; i++) {
        fixture(i + 1, 0);
        snprintf(path, sizeof path, "%s/%s", dir, names[0][i]); CHECK(save(path, sizeof image));
    }
    for (size_t i = 0; i < SDL_arraysize(names); i++)
        if (namedDisc(cue, list, names[i][0], names[i][1], "US", 1)) return 1;

    fixture(1, 0);
    snprintf(path, sizeof path, "%s/data.bin", dir); CHECK(save(path, sizeof image));
    if (namedDisc(cue, list, "DATA.BIN", "Tracks/Sun.bin", "US", 1)) return 1;
    snprintf(path, sizeof path, "%s/Data.bin", dir);
    if (!SDL_GetPathInfo(path, NULL)) { /* this folder distinguishes case */
        fixture(2, 0);
        CHECK(save(path, sizeof image));
        /* Try both partners so a guessed disc cannot hide behind a duplicate disc number refusal. */
        for (int i = 0; i < 2; i++)
            if (namedDisc(cue, list, "DATA.BIN", names[0][i], "US", 0)) return 1;
        fixture(1, 1);
        snprintf(path, sizeof path, "%s/DATA.BIN", dir); CHECK(save(path, sizeof image));
        fixture(2, 1);
        snprintf(path, sizeof path, "%s/other.bin", dir); CHECK(save(path, sizeof image));
        if (namedDisc(cue, list, "DATA.BIN", "other.bin", "JP", 1)) return 1;
        CHECK(SDL_RemovePath(path));
        snprintf(path, sizeof path, "%s/DATA.BIN", dir); CHECK(SDL_RemovePath(path));
        snprintf(path, sizeof path, "%s/Data.bin", dir); CHECK(SDL_RemovePath(path));

        snprintf(path, sizeof path, "%s/TRACKS", dir); CHECK(SDL_CreateDirectory(path));
        fixture(1, 0);
        snprintf(path, sizeof path, "%s/TRACKS/Moon.bin", dir); CHECK(save(path, sizeof image));
        if (namedDisc(cue, list, "tracks/Moon.bin", "Tracks/Sun.bin", "US", 0)) return 1;
        if (namedDisc(cue, list, "Tracks/MOON.BIN", "Tracks/Sun.bin", "US", 1)) return 1;
        CHECK(SDL_RemovePath(path));
        snprintf(path, sizeof path, "%s/TRACKS", dir); CHECK(SDL_RemovePath(path));
#ifndef _WIN32
        /* A literal backslash names Disc 2, the nested file Disc 1. */
        fixture(2, 0);
        snprintf(path, sizeof path, "%s/Tracks\\Moon.bin", dir); CHECK(save(path, sizeof image));
        if (namedDisc(cue, list, "Tracks\\Moon.bin", "Tracks/Moon.bin", "US", 2)) return 1;
        CHECK(SDL_RemovePath(path));
#endif
    }

    CdImageInfo info;
    char why[1024];
    fixture(1, 0);
    for (int i = 0; i < 80; i++) memmove(image + i * 2048, sector(i), 2048);
    snprintf(path, sizeof path, "%s/Tracks/Cooked.iso", dir); CHECK(save(path, 80 * 2048));
    CHECK(writeCue(cue, "tracks\\COOKED.ISO"));
    EXPECT(!cdVerifyImage(cue, &info, why, sizeof why) && cdRefusedImageKind(cue) == CD_REFUSED_COOKED);
    CHECK(SDL_RemovePath(path));
    CHECK(writeCue(cue, "tracks\\Missing.bin"));
    EXPECT(!cdVerifyImage(cue, &info, why, sizeof why) && strstr(why, "cd: cannot open ") &&
           strstr(why, "/copied/tracks\\Missing.bin"));

    CdPlaylist pair;
    snprintf(path, sizeof path, "%s/Tracks/Two.pbp", dir); CHECK(pbpOfTwo(path));
    CHECK(text(list, "tracks\\TWO.PBP#2\nTracks/Moon.bin\n"));
    EXPECT(cdResolvePlaylist(list, "US", &pair) && pair.info[0].disc == 2 && pair.info[1].disc == 1 &&
           strstr(pair.paths[0], "#2"));
#ifdef __linux__
    /* Two.pbp fits exactly in the reader's file buffer after splitting off #2. A missing file with
     * the same first 2047 bytes must not open that disc. */
    char longList[2200];
    size_t pad = 2047 - strlen(path);
    memset(longList, '/', pad);
    longList[0] = '.';
    snprintf(longList + pad, sizeof longList - pad, "Tracks/Two.pbp#2\nTracks/Moon.bin\n");
    CHECK(text(list, longList));
    EXPECT(cdResolvePlaylist(list, "US", &pair) && pair.info[0].disc == 2 && pair.info[1].disc == 1);
    snprintf(longList + pad, sizeof longList - pad, "Tracks/Two.pbp-copy.pbp#2\nTracks/Moon.bin\n");
    CHECK(text(list, longList));
    EXPECT(!cdResolvePlaylist(list, "US", &pair));
#endif
    CHECK(SDL_RemovePath(path));
    CHECK(SDL_RemovePath(cue) && SDL_RemovePath(list));
    const char* files[] = {"data.bin", "Tracks/Moon.bin", "Tracks/Sun.bin", "Tracks"};
    for (size_t i = 0; i < SDL_arraysize(files); i++) {
        snprintf(path, sizeof path, "%s/%s", dir, files[i]); CHECK(SDL_RemovePath(path));
    }
    CHECK(SDL_RemovePath(dir));
    CHECK(failures == 0);
    return 0;
}

/* Give the pair its own parent because cdFindImageBeside also searches there and in the folders beside the pair. */
static int cueFolderChecks(const char* root) {
    static CdSetupImage found[3];
    char parent[1040], dir[1050], folder[1100], opening[1100], end[1100], cue[1100], out[4096];
    snprintf(parent, sizeof parent, "%s/loose", root);
    snprintf(dir, sizeof dir, "%s/pair", parent);
    snprintf(folder, sizeof folder, "%s/Extract.CuE", dir); CHECK(SDL_CreateDirectory(folder));
    fixture(1, 0);
    snprintf(opening, sizeof opening, "%s/opening.bin", dir); CHECK(save(opening, sizeof image));
    fixture(2, 0);
    snprintf(end, sizeof end, "%s/end.img", dir); CHECK(save(end, sizeof image));

    int n = cdSetupFindImages(dir, found, 3);
    EXPECTF(n == 2, "found %d loose images beside Extract.CuE", n);
    if (n == 2) {
        EXPECT(!strcmp(found[0].info.region, "US") && found[0].info.disc == 1 && !strcmp(found[0].path, opening));
        EXPECT(!strcmp(found[1].info.region, "US") && found[1].info.disc == 2 && !strcmp(found[1].path, end));
    }
    EXPECT(cdSetupSkipped(NULL, NULL) == 0);
    int paired = cdFindImageBeside(opening, "US", 2, out, sizeof out);
    EXPECTF(paired == 1 && !strcmp(out, end), "expected end.img, found %s", paired ? out : "nothing");

    /* A sheet for Disc 1 covers its own track only. Disc 2 is still a loose image. */
    snprintf(cue, sizeof cue, "%s/opening.cue", dir); CHECK(writeCue(cue, "opening.bin"));
    n = cdSetupFindImages(dir, found, 3);
    EXPECT(n == 2 && !strcmp(found[0].path, cue) && !strcmp(found[1].path, end));
    EXPECT(cdFindImageBeside(opening, "US", 2, out, sizeof out) && !strcmp(out, end));

    CHECK(SDL_RemovePath(cue) && SDL_RemovePath(opening) && SDL_RemovePath(end));
    CHECK(SDL_RemovePath(folder) && SDL_RemovePath(dir) && SDL_RemovePath(parent));
    return failures != 0;
}

/* ---- the other disc of an edition ---- */

/* An image as the search lists it, without a file: `mod` its edition's name, NULL for the release's own. */
static void entry(CdSetupImage* out, const char* region, int disc, const char* mod, const char* path) {
    memset(out, 0, sizeof *out);
    snprintf(out->path, sizeof out->path, "%s", path);
    snprintf(out->info.region, sizeof out->info.region, "%s", region);
    out->info.disc = disc;
    out->info.mod = mod;
}

/* Images of several editions, each list in the search's order (US first, then by disc, then by path). */
static int partnerChecks(void) {
    CdSetupImage list[4];
    int first, other;

    /* Another edition's Disc 2 sorts first: told apart by the path, then by the mod. */
    entry(&list[0], "US", 1, NULL, "/xg/b-cd1.cue");
    entry(&list[1], "US", 2, NULL, "/xg/a-cd2.cue");
    entry(&list[2], "US", 2, NULL, "/xg/b-cd2.cue");
    EXPECT(cdSetupPick(list, 3, "US", &first, &other) && first == 0 && other == 2);
    entry(&list[0], "US", 1, NULL, "/xg/USA (Disc 1).cue");
    entry(&list[1], "US", 2, "German", "/xg/German (Disc 2).cue");
    entry(&list[2], "US", 2, NULL, "/xg/USA (Disc 2).cue");
    EXPECT(cdSetupPick(list, 3, "US", &first, &other) && first == 0 && other == 2);

    /* Another edition's Disc 2 alone: no partner, but the search still gives it. */
    EXPECT(cdSetupPick(list, 2, "US", &first, &other) && first == 0 && other == 1);
    EXPECT(cdSetupPartner(list, 2, 0) == -1 && cdSetupPartner(list, 2, 1) == -1);

    /* Two whole sets: each disc's other is its own set's, both ways. */
    entry(&list[0], "US", 1, NULL, "/xg/A/Disc 1.cue");
    entry(&list[1], "US", 1, NULL, "/xg/B/Disc 1.cue");
    entry(&list[2], "US", 2, NULL, "/xg/A/Disc 2.cue");
    entry(&list[3], "US", 2, NULL, "/xg/B/Disc 2.cue");
    EXPECT(cdSetupPartner(list, 4, 0) == 2 && cdSetupPartner(list, 4, 2) == 0);
    EXPECT(cdSetupPartner(list, 4, 1) == 3 && cdSetupPartner(list, 4, 3) == 1);

    /* The other release's disc is never the partner, however alike the paths. */
    entry(&list[0], "US", 1, NULL, "/xg/Disc 1.cue");
    entry(&list[1], "JP", 2, NULL, "/xg/Disc 2.cue");
    EXPECT(cdSetupPartner(list, 2, 0) == -1 && cdSetupPartner(list, 2, 1) == -1);
    EXPECT(cdSetupPick(list, 2, "US", &first, &other) && first == 0 && other == -1);

    /* A mod's disc goes with the same mod's by name, not another's; the first of two equally alike. */
    char mod[] = "German";
    entry(&list[0], "US", 1, mod, "/xg/Disc 1.cue");
    entry(&list[1], "US", 2, "French", "/xg/Disc 2.cue");
    entry(&list[2], "US", 2, "German", "/xg/b/Disc 2.cue");
    entry(&list[3], "US", 2, "German", "/xg/c/Disc 2.cue");
    EXPECT(cdSetupPartner(list, 4, 0) == 2 && cdSetupPartner(list, 4, 1) == -1);

    CHECK(failures == 0); /* (after all of them, so that one run names every wrong one) */
    return 0;
}

/* ---- folders of many names ---- */

enum { CROWD = 300 };

/* A folder's names in the order the system lists them. */
typedef struct {
    char names[CROWD][16];
    int count;
} Listed;
static SDL_EnumerationResult SDLCALL listedOne(void* user, const char* dirname, const char* fname) {
    (void)dirname;
    Listed* l = user;
    if (l->count < CROWD) snprintf(l->names[l->count], sizeof l->names[0], "%s", fname);
    l->count++;
    return SDL_ENUM_CONTINUE;
}
static int listed(const char* dir, Listed* l) {
    memset(l, 0, sizeof *l);
    return SDL_EnumerateDirectory(dir, listedOne, l) && l->count == CROWD;
}

/* The search takes every name that counts, however many the folder holds and in whatever order the system lists them:
 * the one of use is the last listed. root/crowd/{files/nNNNN.bin, folders/nNNNN, lists/nNNNN.m3u}, CROWD of each, all
 * empty; then a valid US Disc 1 is written over the last file, or as x.bin into the last folder, and the last playlist
 * names root/crowd/pair/{d1.bin, d2.bin} (valid US discs, outside the folder searched). Removed afterwards: root's
 * folders are searched by the discovery in main. */
static int crowdChecks(const char* root) {
    enum { FILES, FOLDERS, LISTS, KINDS };
    static const char *const folders[KINDS] = {"files", "folders", "lists"}, *const ends[KINDS] = {".bin", "", ".m3u"};
    static Listed before, after;
    static CdSetupImage found[8];
    char dir[1024], path[1100], pair[2][1100];
    snprintf(dir, sizeof dir, "%s/crowd/pair", root); CHECK(SDL_CreateDirectory(dir));
    for (int d = 0; d < 2; d++) {
        fixture(d + 1, 0);
        snprintf(pair[d], sizeof pair[d], "%s/d%d.bin", dir, d + 1); CHECK(save(pair[d], sizeof image));
    }
    fixture(1, 0);
    for (int kind = 0; kind < KINDS; kind++) {
        snprintf(dir, sizeof dir, "%s/crowd/%s", root, folders[kind]); CHECK(SDL_CreateDirectory(dir));
        for (int i = 0; i < CROWD; i++) {
            snprintf(path, sizeof path, "%s/n%04d%s", dir, i, ends[kind]);
            CHECK(kind == FOLDERS ? SDL_CreateDirectory(path) : text(path, ""));
        }
        CHECK(listed(dir, &before));
        snprintf(path, sizeof path, "%s/%s%s", dir, before.names[CROWD - 1], kind == FOLDERS ? "/x.bin" : "");
        CHECK(kind == LISTS ? text(path, "../pair/d1.bin\n../pair/d2.bin\n") : save(path, sizeof image));
        CHECK(listed(dir, &after) && !memcmp(&before, &after, sizeof before)); /* still the last */
        int n = cdSetupFindImages(dir, found, 8);
        if (kind == LISTS)
            EXPECTF(n == 2 && strstr(found[0].path, "/pair/d1.bin") && strstr(found[1].path, "/pair/d2.bin"),
                    "%s: %d found", folders[kind], n);
        else
            EXPECTF(n == 1 && !strcmp(found[0].path, path), "%s: %d found", folders[kind], n);
        if (kind == FOLDERS) CHECK(SDL_RemovePath(path));
        for (int i = 0; i < CROWD; i++) {
            snprintf(path, sizeof path, "%s/n%04d%s", dir, i, ends[kind]); CHECK(SDL_RemovePath(path));
        }
        CHECK(SDL_RemovePath(dir));
    }
    CHECK(SDL_RemovePath(pair[0]) && SDL_RemovePath(pair[1]));
    snprintf(dir, sizeof dir, "%s/crowd/pair", root); CHECK(SDL_RemovePath(dir));
    snprintf(dir, sizeof dir, "%s/crowd", root); CHECK(SDL_RemovePath(dir));
    CHECK(failures == 0); /* (after all of them, so that one run names every wrong one) */
    return 0;
}

/* ---- links to folders ---- */

/* A folder a link leads to is searched once: root/linked/{a/{d1.bin, again (a link to a)}, b (a link to root/apart, which
 * holds d2.bin), up (a link to root/linked)}, valid US discs. Each disc is found once, by the first path to it, however
 * often the links would lead there again. Removed afterwards. */
static int linkChecks(const char* root) {
#ifndef _WIN32 /* (making one needs a right there that a test hasn't) */
    static CdSetupImage found[32];
    char linked[1024], apart[1024], path[1100], to[1100];
    snprintf(linked, sizeof linked, "%s/linked", root);
    snprintf(apart, sizeof apart, "%s/apart", root); CHECK(SDL_CreateDirectory(apart));
    snprintf(to, sizeof to, "%s/a", linked); CHECK(SDL_CreateDirectory(to));
    fixture(1, 0);
    snprintf(path, sizeof path, "%s/a/d1.bin", linked); CHECK(save(path, sizeof image));
    fixture(2, 0);
    snprintf(path, sizeof path, "%s/d2.bin", apart); CHECK(save(path, sizeof image));
    snprintf(path, sizeof path, "%s/a/again", linked); CHECK(symlink(to, path) == 0);
    snprintf(path, sizeof path, "%s/b", linked); CHECK(symlink(apart, path) == 0);
    snprintf(path, sizeof path, "%s/up", linked); CHECK(symlink(linked, path) == 0);
    int n = cdSetupFindImages(linked, found, 32);
    EXPECTF(n == 2 && strstr(found[0].path, "/linked/a/d1.bin") && strstr(found[1].path, "/linked/b/d2.bin"),
            "links to folders: %d found, first %s", n, n > 0 ? found[0].path : "none");
    n = cdSetupFindTextImages(linked, found, 32);
    EXPECTF(n == 2, "links to folders, for text: %d found", n);
    const char* made[] = {"linked/up", "linked/b", "linked/a/again", "linked/a/d1.bin", "linked/a", "linked",
                          "apart/d2.bin", "apart"};
    for (size_t i = 0; i < sizeof made / sizeof made[0]; i++) {
        snprintf(path, sizeof path, "%s/%s", root, made[i]); CHECK(SDL_RemovePath(path));
    }
    CHECK(failures == 0);
#else
    (void)root;
#endif
    return 0;
}

/* ---- the images left out, and why ---- */

/* What the folder search says of images it leaves out (cdSetupSkipped): a Xenogears image is told as one however it is
 * damaged, and the reason for a CD_REFUSED_OTHER one never names its path, also a path longer than `why` (3 folders of
 * 200 characters) or than 1023 bytes (6). Each image is `size` bytes of sectors of `bytes` (a raw one's from `at` on),
 * sector `clear` empty. A .pbp cut short is beside them: its reader's reason, whole however long its path. The folders,
 * root/copies/N/..., are removed afterwards. */
static int leftOutCopyChecks(const char* root) {
#define CUT "The image is incomplete or malformed."
    static const struct {
        const char* name;
        int bytes, at, clear;
        size_t size;
        int kind;
        const char* why;
    } copies[] = {
        {"cooked cut.iso", 2048, 24, 0, 24 * 2048 + 100, CD_REFUSED_COOKED, ""},
        {"cooked no volume.iso", 2048, 24, 16, 80 * 2048, CD_REFUSED_COOKED, ""},
        {"m2 short.img", 2336, 16, 0, 24 * 2336, CD_REFUSED_OTHER, "Cannot read SYSTEM.CNF from the ISO directory. " CUT},
        {"m2 cut.iso", 2336, 16, 0, 24 * 2336 + 100, CD_REFUSED_OTHER, CUT},
        {"raw short.iso", 2352, 0, 0, 45 * 2352, CD_REFUSED_OTHER,
         "A file-table entry extends beyond the image. Check that all .cue BINARY files are complete."},
        {"raw cut.img", 2352, 0, 0, 80 * 2352 - 100, CD_REFUSED_OTHER, CUT},
        {"raw cut.bin", 2352, 0, 0, 80 * 2352 - 100, CD_REFUSED_OTHER, CUT},
    };
    enum { COPIES = sizeof copies / sizeof copies[0] };
#ifdef __linux__
    enum { DEEP = 6 };
#else
    enum { DEEP = 0 }; /* (a path this long is refused) */
#endif
    static CdSetupImage found[2];
    char dir[4000], path[4096], line[1024], want[1024];
    for (int levels = 0; levels <= DEEP; levels += 3) {
        size_t n = (size_t)snprintf(dir, sizeof dir, "%s/copies/%d", root, levels);
        for (int i = 0; i < levels; i++) n += (size_t)snprintf(dir + n, sizeof dir - n, "/%0200d", i);
        CHECK(SDL_CreateDirectory(dir));
        for (int i = 0; i < COPIES; i++) {
            fixture(1, 0);
            memset(sector(copies[i].clear), 0, 2048);
            for (int s = 0; s < 80; s++)
                memmove(image + s * copies[i].bytes, image + s * 2352 + copies[i].at, (size_t)copies[i].bytes);
            snprintf(path, sizeof path, "%s/%s", dir, copies[i].name); CHECK(save(path, copies[i].size));
        }
        char pbp[4096];
        snprintf(pbp, sizeof pbp, "%s/cut.pbp", dir); CHECK(refusedPbp(pbp, "PSISOIMG0000", 4096));
        const CdSetupSkip* skip = NULL;
        int more = -1;
        translating = 1; /* (what the search keeps is English in every language) */
        EXPECT(cdSetupScan(dir, found, 2, 0) == 0);
        translating = 0;
        int skips = cdSetupSkipped(&skip, &more);
        for (int i = 0; i < COPIES; i++) {
            int times = 0;
            snprintf(path, sizeof path, "%s/%s", dir, copies[i].name);
            for (int k = 0; k < skips; k++) {
                if (strcmp(skip[k].path, path) != 0) continue;
                times++;
                EXPECTF(skip[k].kind == copies[i].kind && !strcmp(skip[k].why, copies[i].why),
                        "%d folders down, %s: kind %d, \"%s\"", levels, copies[i].name, skip[k].kind, skip[k].why);
                if (copies[i].kind != CD_REFUSED_OTHER) continue;
                cdSetupSkipLine(skip[k].path, skip[k].kind, skip[k].why, line, sizeof line);
                snprintf(want, sizeof want, "%s: %s", copies[i].name, copies[i].why);
                EXPECTF(!strcmp(line, want), "%d folders down: \"%s\"", levels, line);
                translating = 1; /* the same entry, shown after the language changed */
                cdSetupSkipLine(skip[k].path, skip[k].kind, skip[k].why, line, sizeof line);
                translating = 0;
                snprintf(want, sizeof want, "%s: %s%s", copies[i].name, REASON_TRANSLATED, copies[i].why);
                EXPECTF(!strcmp(line, want), "%d folders down, translated: \"%s\"", levels, line);
            }
            EXPECTF(times == 1, "%d folders down, %s: listed %d times", levels, copies[i].name, times);
            CHECK(SDL_RemovePath(path));
        }
        int cut = 0;
        for (int k = 0; k < skips; k++) {
            if (strcmp(skip[k].path, pbp) != 0) continue;
            cut++;
            EXPECTF(skip[k].kind == CD_REFUSED_OTHER && !strcmp(skip[k].why, containerReasons[PBP_CUT_SHORT]),
                    "%d folders down, cut.pbp: \"%s\"", levels, skip[k].why);
        }
        EXPECTF(cut == 1, "%d folders down, cut.pbp: listed %d times", levels, cut);
        CHECK(SDL_RemovePath(pbp));
        EXPECTF(skips == COPIES + 1 && more == 0, "%d folders down: %d listed, %d more", levels, skips, more);
        for (int i = 0; i < levels + 2; i++) { /* up to root/copies */
            CHECK(SDL_RemovePath(dir));
            *strrchr(dir, '/') = '\0';
        }
    }
    CHECK(failures == 0); /* (after all of them, so that one run names every wrong one) */
    return 0;
#undef CUT
}

/* `reasons` in the interface's language: in the setup screen's line for each, and, from an image refused with it
 * (root/reasons/as-stored.bin, each case written over the last), in the text for images given as descriptors. What the
 * check itself says stays English. A reason with no translation is shown as it is. */
static int reasonChecks(const char* root) {
    char dir[1024], path[1100], line[1024], want[1024], why[1024];
    CdSetupSkip kept;
    CdImageInfo info[2];
    for (int i = 0; i < REASONS; i++) {
        EXPECTF(strlen(reasons[i]) < sizeof kept.why, "cut in the list, so not found: \"%s\"", reasons[i]);
        for (translating = 0; translating < 2; translating++) {
            cdSetupSkipLine("/games/xg/Disc 1.img", CD_REFUSED_OTHER, reasons[i], line, sizeof line);
            snprintf(want, sizeof want, "Disc 1.img: %s%s", translating ? REASON_TRANSLATED : "", reasons[i]);
            EXPECTF(!strcmp(line, want), "translating %d: \"%s\"", translating, line);
        }
    }
    static const char* const unknown[] = {"the .pbp holds 2 discs, not a disc 3", "100%s of %d%n, 5%", "%", ""};
    translating = 1;
    for (size_t i = 0; i < SDL_arraysize(unknown); i++) {
        cdSetupSkipLine("/games/xg/bad.pbp", CD_REFUSED_OTHER, unknown[i], line, sizeof line);
        snprintf(want, sizeof want, "bad.pbp: %s", unknown[i]);
        EXPECTF(!strcmp(line, want), "\"%s\"", line);
    }
    cdSetupSkipLine("/games/xg/bad.pbp", CD_REFUSED_OTHER, NULL, line, sizeof line);
    EXPECT(!strcmp(line, "bad.pbp: "));

    snprintf(dir, sizeof dir, "%s/reasons", root); CHECK(SDL_CreateDirectory(dir));
    snprintf(path, sizeof path, "%s/as-stored.bin", dir);
    for (int i = 0; i < REASONS; i++) {
        const char* region = i == US_DISC || i == NO_IDENTITY ? "JP" : "US";
        size_t size = sizeof image;
        fixture(1, i == JP_DISC);
        switch (i) {
        case NO_CNF: memset(sector(43), 0, 2048); break;
        case OTHER_BOOT: memcpy(sector(43) + 14, "SLES", 4); break;
        case NO_FILE_TABLE: image[30 * 2352 + 18] = 0x20; break; /* (a form 2 sector holds no file data) */
        case NO_DIRECTORIES: image[40 * 2352 + 18] = 0x20; break;
        case PAST_THE_END: put32(sector(24) + 3, 100 * 2048); break;
        case BAD_TABLES: sector(40)[120] = 2; break;
        case BAD_DIRECTORY: sector(40)[2] = 9, sector(40)[3] = 0; break;
        case CUT_SHORT: size -= 100; break;
        }
        /* An image without the identity is another game's (CD_REFUSED_FOREIGN), but for a container's. */
        CHECK(i == NO_IDENTITY ? pbpOfTwo(path) : save(path, size));
        translating = 1;
        int ok = cdVerifyPair(path, NULL, region, info, why, sizeof why);
        /* (one cut within a sector has the disc reader's message, which names the path: setup.c has the words) */
        EXPECTF(!ok && (i == CUT_SHORT || !strcmp(why, reasons[i])), "\"%s\", not \"%s\"", why, reasons[i]);
#ifdef __linux__
        for (translating = 0; translating < 2; translating++) {
            CHECK(leftOutOf(path, "xg/Disc 1.bin", region, line, sizeof line) == 1);
            snprintf(want, sizeof want, "Disc 1.bin: %s%s", translating ? REASON_TRANSLATED : "", reasons[i]);
            EXPECTF(!strcmp(line, want), "translating %d, given: \"%s\"", translating, line);
        }
#endif
    }
    translating = 0;
    CHECK(SDL_RemovePath(path) && SDL_RemovePath(dir));
    CHECK(failures == 0); /* (after all of them, so that one run names every wrong one) */
    return 0;
}

/* A refused .chd or .pbp for containerReasonChecks: the reason's own (containerReasons), one of the files that share a
 * reason (reasonOf), or one whose reason has a value in it. */
enum {
    BAD_CHD = CONTAINER_REASONS, MAP_PAST_END, CUT_HEADER, BAD_MAP, HAS_PARENT, NEXT_VERSION, OTHER_CODEC,
    CODEC_PART_FRAMES, NO_TRACK_FIELDS, OTHER_TRACK_TYPE, LONG_PREGAP
};
static int reasonOf(int which) {
    switch (which) {
    case BAD_CHD: case MAP_PAST_END: case CUT_HEADER: case BAD_MAP: return DAMAGED_CHD;
    case HAS_PARENT: return CHILD_CHD;
    case NEXT_VERSION: case OTHER_CODEC: return OTHER_CHD;
    case CODEC_PART_FRAMES: return PART_FRAMES;
    }
    return which;
}
static int refusedContainer(const char* path, int which) {
    enum { FRAME = 2448, STORE_SIZE = 0x28 + 0x100000 + 1 };
#define TRACK(type, frames, pregap, stored) \
    "TRACK:1 TYPE:" type " SUBTYPE:NONE FRAMES:" frames " PREGAP:" pregap " PGTYPE:" stored " PGSUB:NONE POSTGAP:0"
    /* The lead-out at sector 80 (00:03:05), track 1 at 0 (00:02:00), and no more. */
    static const uint8_t toc[0x3FC] = {0x41, 0, 0xA2, 0, 0, 0, 0, 0x00, 0x03, 0x05, 0x41, 0, 0x01, 0, 0, 0, 0, 0x00, 0x02};
    /* A whole .chd but for what is written over its header (smallChd): only that refuses it. */
#define WHOLE_CHD(hunk) smallChd(path, hunk, "CHT2", TRACK("MODE2_RAW", "8", "0", "MODE2_RAW"))
    memset(image, 0, 4096);
    memcpy(image, "\0PBP", 4);
    switch (which) {
    case GD_ROM: return smallChd(path, 8 * FRAME, "CHGD", "TRACK:1");
    case NO_CD: return smallChd(path, 4096, NULL, NULL);
    case PART_FRAMES: return smallChd(path, 4096, "CHT2", TRACK("MODE2_RAW", "8", "0", "MODE2_RAW"));
    case PAST_CHD_END: return smallChd(path, 8 * FRAME, "CHT2", TRACK("MODE2_RAW", "80", "0", "MODE2_RAW"));
    case BAD_CHD: return smallChd(path, 0, NULL, NULL);
    case MAP_PAST_END: return WHOLE_CHD(8 * FRAME) && patch(path, 44, "\0\0\x10\0", 4);
    case CUT_HEADER: /* its first half */
        memcpy(image, "MComprHD\0\0\0\x7C\0\0\0\x05", 16);
        return save(path, 64);
    case BAD_MAP: /* a compressed one, of 16 bytes that are none */
        return WHOLE_CHD(8 * FRAME) && patch(path, 16, "cdzl", 4) && patch(path, 124, "\0\0\0\x10", 4);
    case HAS_PARENT: return WHOLE_CHD(8 * FRAME) && patch(path, 104, "\x01", 1); /* (its SHA-1) */
    case NEXT_VERSION: return WHOLE_CHD(8 * FRAME) && patch(path, 15, "\x06", 1);
    case OTHER_CODEC: return WHOLE_CHD(8 * FRAME) && patch(path, 20, "none", 4); /* (the second of its four) */
    case CODEC_PART_FRAMES: return WHOLE_CHD(4096) && patch(path, 20, "cdzl", 4);
    case NO_TRACK_FIELDS: return smallChd(path, 8 * FRAME, "CHT2", "TRACK:1 100%s");
    case OTHER_TRACK_TYPE: return smallChd(path, 8 * FRAME, "CHT2", TRACK("MODE9", "8", "0", "MODE9"));
    case LONG_PREGAP: return smallChd(path, 8 * FRAME, "CHT2", TRACK("AUDIO", "8", "9", "VAUDIO"));
    case NO_PBP: return save(path, 16);
    case NO_PBP_DISC: return save(path, 4096);
    case NO_DISC_LIST:
        put32(image + 0x24, 0x28);
        memcpy(image + 0x28, "PSTITLEIMG000000", 16);
        return save(path, 0x100);
    case NO_DISCS: return refusedPbp(path, "PSTITLEIMG000000", 4096);
    case PSP_GAME: return refusedPbp(path, "NPUMDIMG0000", 4096);
    case PBP_CUT_SHORT: return refusedPbp(path, "PSISOIMG0000", 4096);
    case ENCRYPTED: return refusedPbp(path, "PSISOIMG0000", STORE_SIZE);
    case NOT_UNPACKED: return refusedPbp(path, "PSISOIMG0000", STORE_SIZE) && patch(path, 0x28 + 0x800, toc, sizeof toc);
    }
    return 0;
#undef WHOLE_CHD
#undef TRACK
}

/* `containerReasons` in the interface's language, as reasonChecks has `reasons`: in the setup screen's line for each,
 * and from an image refused with it, root/unread/bad.chd or bad.pbp, through the folder search (which keeps the reason
 * alone, in English) and in the text for images given as descriptors. A reason with a value in it is English there. No
 * file made here gives the rest of them: no memory, a read that fails, a check that an earlier one hides, or more
 * tracks than a container's reader takes. */
static int containerReasonChecks(const char* root) {
    static const struct {
        int which;
        const char* why; /* NULL: containerReasons' (reasonOf) */
    } cases[] = {
        {GD_ROM, NULL}, {NO_CD, NULL}, {PART_FRAMES, NULL}, {PAST_CHD_END, NULL}, {NO_PBP, NULL}, {NO_PBP_DISC, NULL},
        {NO_DISC_LIST, NULL}, {NO_DISCS, NULL}, {PSP_GAME, NULL}, {PBP_CUT_SHORT, NULL}, {ENCRYPTED, NULL},
        {NOT_UNPACKED, NULL}, {BAD_CHD, NULL}, {MAP_PAST_END, NULL}, {CUT_HEADER, NULL}, {BAD_MAP, NULL},
        {HAS_PARENT, NULL}, {NEXT_VERSION, NULL}, {OTHER_CODEC, NULL}, {CODEC_PART_FRAMES, NULL},
        {NO_TRACK_FIELDS, "the .chd's track 1 says nothing usable (TRACK:1 100%s)"},
        {OTHER_TRACK_TYPE, "the .chd's track 1 is of type MODE9, which the port does not read"},
        {LONG_PREGAP, "the .chd's track 1 keeps a pregap longer than itself"},
    };
    static CdSetupImage found[2];
    char dir[1024], path[1100], line[1024], want[1024];
    const CdSetupSkip* skip = NULL;
    int more;
    for (int i = 0; i < CONTAINER_REASONS; i++) {
        EXPECTF(strlen(containerReasons[i]) < sizeof skip->why, "cut in the list, so not found: \"%s\"",
                containerReasons[i]);
        for (translating = 0; translating < 2; translating++) {
            cdSetupSkipLine("C:\\xg\\Disc 1.pbp", CD_REFUSED_OTHER, containerReasons[i], line, sizeof line);
            snprintf(want, sizeof want, "Disc 1.pbp: %s%s", translating ? REASON_TRANSLATED : "", containerReasons[i]);
            EXPECTF(!strcmp(line, want), "translating %d: \"%s\"", translating, line);
        }
    }
    snprintf(dir, sizeof dir, "%s/unread", root); CHECK(SDL_CreateDirectory(dir));
    for (size_t i = 0; i < SDL_arraysize(cases); i++) {
        const char *why = cases[i].why ? "Cannot read the tracks in this CHD. Make a raw BIN image from your disc."
                                      : containerReasons[reasonOf(cases[i].which)];
        const char* name = strstr(why, ".pbp") ? "bad.pbp" : "bad.chd";
        const char* mark = cases[i].why ? "" : REASON_TRANSLATED;
        snprintf(path, sizeof path, "%s/%s", dir, name);
        CHECK(refusedContainer(path, cases[i].which));
        translating = 1; /* (what the search keeps is English in every language) */
        EXPECT(cdSetupScan(dir, found, 2, 0) == 0);
        int skips = cdSetupSkipped(&skip, &more);
        CHECK(skips == 1 && more == 0 && !strcmp(skip->path, path) && skip->kind == CD_REFUSED_OTHER);
        EXPECTF(!strcmp(skip->why, why), "%s: \"%s\", not \"%s\"", name, skip->why, why);
        for (translating = 0; translating < 2; translating++) {
            snprintf(want, sizeof want, "%s: %s%s", name, translating ? mark : "", why);
            cdSetupSkipLine(skip->path, skip->kind, skip->why, line, sizeof line);
            EXPECTF(!strcmp(line, want), "translating %d, searched: \"%s\"", translating, line);
#ifdef __linux__
            CHECK(leftOutOf(path, name, "US", line, sizeof line) == 1);
            EXPECTF(!strcmp(line, want), "translating %d, given: \"%s\"", translating, line);
#endif
        }
        CHECK(SDL_RemovePath(path));
    }

    /* As on Android, one good disc is enough to use a .pbp. When both fail, report the file once. */
    uint8_t at[4] = {0};
    snprintf(path, sizeof path, "%s/two.pbp", dir); CHECK(pbpOfTwo(path));
    EXPECT(cdSetupScan(dir, found, 2, 0) == 1 && strstr(found[0].path, "two.pbp#2"));
    CHECK(cdSetupSkipped(&skip, &more) == 0 && more == 0);
    FILE* f = fopen(path, "rb");
    CHECK(f != NULL);
    int have = fseek(f, 0x100 + 0x204, SEEK_SET) == 0 && fread(at, sizeof at, 1, f) == 1;
    CHECK(fclose(f) == 0 && have);
    CHECK(patch(path, 0x100 + (long)(at[0] | at[1] << 8 | at[2] << 16), "NPUMDIMG0000", 12));
    translating = 1;
    EXPECT(cdSetupScan(dir, found, 2, 0) == 0);
    CHECK(cdSetupSkipped(&skip, &more) == 1 && more == 0);
    EXPECTF(!strcmp(skip[0].why, reasons[NO_IDENTITY]), "two.pbp: \"%s\"", skip[0].why);
    cdSetupSkipLine(skip[0].path, skip[0].kind, skip[0].why, line, sizeof line);
    snprintf(want, sizeof want, "two.pbp: %s%s", REASON_TRANSLATED, reasons[NO_IDENTITY]);
    EXPECTF(!strcmp(line, want), "\"%s\"", line);
    translating = 0;
    CHECK(SDL_RemovePath(path) && SDL_RemovePath(dir));
    CHECK(failures == 0); /* (after all of them, so that one run names every wrong one) */
    return 0;
}

/* ---- an image the player chose, refused (cdSetupRefusalText) ---- */

/* Whether cdVerifyPair refuses the two (other NULL: the first alone) with `log`, in English in every language, and the
 * screen shows that as `start` and `reason`, the reason translated where `known`. */
static int refusedWith(const char* first, const char* other, const char* region, const char* log, const char* start,
                       const char* reason, int known) {
    CdImageInfo info[2];
    char why[CD_ERROR_SIZE], text[CD_ERROR_SIZE], want[CD_ERROR_SIZE];
    int ok = 1;
    for (int on = 0; on < 2; on++) {
        translating = on;
        int refused = !cdVerifyPair(first, other, region, info, why, sizeof why);
        cdSetupRefusalText(first, other, info, why, NULL, text, sizeof text);
        translating = 0;
        snprintf(want, sizeof want, "%s%s%s", start, on && known ? REASON_TRANSLATED : "", reason);
        if (refused && !strcmp(why, log) && !strcmp(text, want)) continue;
        fprintf(stderr, "translating %d, refused %d: \"%s\" shown as \"%s\", not \"%s\"\n", on, refused, why, text, want);
        ok = 0;
    }
    return ok;
}

/* The same for the container `file` (its path as the disc reader says it) among the two, NAME what the screen calls it. */
static int containerRefusedWith(const char* first, const char* other, const char* file, const char* name,
                                const char* reason, int known) {
    char log[CD_ERROR_SIZE], start[300];
    snprintf(log, sizeof log, "cd: %s: %s", file, reason);
    snprintf(start, sizeof start, "%s: ", name);
    return refusedWith(first, other, NULL, log, start, reason, known);
}

/* A message of the disc reader's own about the image at `path`, which it names: the file and the translated diagnosis. */
static int shownWithName(const char* path, const char* words, const char* shown) {
    CdImageInfo info;
    char why[CD_ERROR_SIZE], text[CD_ERROR_SIZE];
    translating = 1;
    int refused = !cdVerifyImage(path, &info, why, sizeof why);
    cdSetupRefusalText(path, NULL, NULL, why, NULL, text, sizeof text);
    translating = 0;
    if (refused && !strncmp(why, "cd: ", 4) && strstr(why, words) && !strncmp(text, strrchr(path, '/') + 1, strlen(strrchr(path, '/') + 1)) &&
        strstr(text, shown) && !strstr(text, "cd: ")) return 1;
    fprintf(stderr, "%s, refused %d: \"%s\" shown as \"%s\"\n", path, refused, why, text);
    return 0;
}

/* What the screen says of a refused image or pair, by files in root/chosen, removed afterwards. */
static int refusalChecks(const char* root) {
    enum { US1, US2, JP2, DAMAGED, CUT, EMPTY, PART, TWO, VALUE, HURT, CHILD, NEWER, SHEET, FILES };
    static const char* const names[FILES] = {"us1.bin", "us2.bin", "jp2.bin", "damaged.bin", "cut.bin", "empty.pbp",
                                             "part.pbp", "two.pbp", "value.chd", "hurt.chd", "child.chd", "newer.chd",
                                             "sheet.cue"};
    char dir[1024], at[FILES][1100], path[1200], text_[64];
    snprintf(dir, sizeof dir, "%s/chosen", root); CHECK(SDL_CreateDirectory(dir));
    for (int i = 0; i < FILES; i++) snprintf(at[i], sizeof at[i], "%s/%s", dir, names[i]);
    fixture(1, 0); CHECK(save(at[US1], sizeof image) && save(at[CUT], sizeof image - 100));
    memset(sector(43), 0, 2048); CHECK(save(at[DAMAGED], sizeof image));
    fixture(2, 0); CHECK(save(at[US2], sizeof image));
    fixture(2, 1); CHECK(save(at[JP2], sizeof image));
    CHECK(refusedContainer(at[EMPTY], NO_PBP_DISC) && refusedContainer(at[PART], PBP_CUT_SHORT));
    CHECK(refusedContainer(at[VALUE], OTHER_TRACK_TYPE) && refusedContainer(at[HURT], BAD_CHD));
    CHECK(refusedContainer(at[CHILD], HAS_PARENT) && refusedContainer(at[NEWER], NEXT_VERSION));
    CHECK(text(at[SHEET], "FILE \"us1.bin\" BINARY\n  TRACK 01 MODE2/2352\n"));
    /* The first of the two is no PSISOIMG0000 (its place in pbpOfTwo's file), the second US Disc 2. */
    CHECK(pbpOfTwo(at[TWO]) && patch(at[TWO], 0x100 + 0x1000, "NPUMDIMG0000", 12));

    /* The verifier's own: no pair, no image, and one of the two whichever it is. */
    const struct {
        const char *first, *other, *region, *reason;
    } own[] = {
        {at[US1], at[JP2], NULL, pairReasons[OTHER_REGION]}, {at[US1], at[US1], "US", pairReasons[SAME_DISC]},
        {"", "", "US", pairReasons[NO_PATH]}, {at[DAMAGED], NULL, "US", reasons[NO_CNF]},
        {at[DAMAGED], at[EMPTY], "US", reasons[NO_CNF]}, {at[US1], at[DAMAGED], "US", reasons[NO_CNF]},
        {at[US1], at[EMPTY], "JP", reasons[US_DISC]},
    };
    for (size_t i = 0; i < SDL_arraysize(own); i++)
        EXPECTF(refusedWith(own[i].first, own[i].other, own[i].region, own[i].reason,
                            i < 3 ? "" : i == 6 ? "us1.bin: " : "damaged.bin: ", own[i].reason, 1),
                "the verifier's own, case %d", (int)i);

    /* A container by its file's name, that of the one refused. */
    const char *none = containerReasons[NO_PBP_DISC], *part = containerReasons[PBP_CUT_SHORT];
    EXPECT(containerRefusedWith(at[EMPTY], NULL, at[EMPTY], "empty.pbp", none, 1));
    EXPECT(containerRefusedWith(at[EMPTY], at[US2], at[EMPTY], "empty.pbp", none, 1));
    EXPECT(containerRefusedWith(at[EMPTY], at[PART], at[EMPTY], "empty.pbp", none, 1));
    EXPECT(containerRefusedWith(at[US1], at[EMPTY], at[EMPTY], "empty.pbp", none, 1));
    EXPECT(containerRefusedWith(at[US1], at[PART], at[PART], "part.pbp", part, 1));
    /* Two discs of one file, which the message names alike: "#N" says which. */
    snprintf(path, sizeof path, "%s#2", at[TWO]);
    EXPECT(containerRefusedWith(path, at[TWO], at[TWO], "two.pbp", containerReasons[PSP_GAME], 1));
    snprintf(path, sizeof path, "%s#1", at[TWO]);
    EXPECT(containerRefusedWith(at[US1], path, at[TWO], "two.pbp#1", containerReasons[PSP_GAME], 1));
    /* A .chd that libchdr does not open. */
    EXPECT(containerRefusedWith(at[HURT], NULL, at[HURT], "hurt.chd", containerReasons[DAMAGED_CHD], 1));
    EXPECT(containerRefusedWith(at[US1], at[CHILD], at[CHILD], "child.chd", containerReasons[CHILD_CHD], 1));
    EXPECT(containerRefusedWith(at[US1], at[NEWER], at[NEWER], "newer.chd", containerReasons[OTHER_CHD], 1));
    /* A reason with a value in it uses the translated diagnosis for this kind of error. */
    EXPECT(shownWithName(at[VALUE], "track 1 is of type MODE9", "Cannot read the tracks"));

#ifdef __linux__
    /* A path longer than 1023 bytes: the reason is whole, so it is found. (The folders: 6 of 200 characters.) */
    char deep[4000], file[4096];
    size_t n = (size_t)snprintf(deep, sizeof deep, "%s", dir);
    for (int i = 0; i < 6; i++) n += (size_t)snprintf(deep + n, sizeof deep - n, "/%0200d", i);
    CHECK(SDL_CreateDirectory(deep));
    snprintf(file, sizeof file, "%s/part.pbp", deep); CHECK(refusedContainer(file, PBP_CUT_SHORT));
    EXPECT(containerRefusedWith(file, NULL, file, "part.pbp", part, 1));
    EXPECT(containerRefusedWith(at[US1], file, file, "part.pbp", part, 1));
    CHECK(SDL_RemovePath(file));
    snprintf(file, sizeof file, "%s/gone.bin", deep);
    EXPECT(shownWithName(file, "/gone.bin: ", "cannot be read")); /* (whole too) */
    for (int i = 0; i < 6; i++) {
        CHECK(SDL_RemovePath(deep));
        *strrchr(deep, '/') = '\0';
    }
#endif

    /* The disc reader's own messages, two of them worded as a container's are ("cd: FILE: ..."). */
    snprintf(path, sizeof path, "%s/gone.bin", dir);
    EXPECT(shownWithName(path, "cannot open ", "cannot be read"));
    EXPECT(shownWithName(at[CUT], "/chosen/cut.bin", "incomplete"));
    EXPECT(shownWithName(at[SHEET], "sheet.cue: track 1 has no INDEX 01", "Check the CUE"));
    snprintf(path, sizeof path, "%s#7", at[TWO]);
    EXPECT(shownWithName(path, "two.pbp: no disc 7 ", "selected disc"));

    /* Any other reason as it is, never a format; and no more than fits. */
    static const char* const unknown[] = {"100%s of %d%n, 5%", "%", "", "cd: ", "cd: /xg/b.pbp", "cd: /xg/b.pbp:"};
    char line[1024];
    translating = 1;
    for (size_t i = 0; i < SDL_arraysize(unknown); i++) {
        cdSetupRefusalText(NULL, NULL, NULL, unknown[i], NULL, line, sizeof line);
        EXPECTF(!strcmp(line, unknown[i]), "\"%s\" shown as \"%s\"", unknown[i], line);
    }
    cdSetupRefusalText(NULL, NULL, NULL, pairReasons[NO_PATH], NULL, line, sizeof line);
    EXPECTF(!strncmp(line, REASON_TRANSLATED, strlen(REASON_TRANSLATED)), "\"%s\"", line);
    memset(text_, 'x', sizeof text_);
    cdSetupRefusalText("/xg/b.pbp", NULL, NULL, "cd: /xg/b.pbp: 100%s", NULL, text_, 9);
    EXPECT(!strcmp(text_, "b.pbp: 1") && text_[9] == 'x');
    cdSetupRefusalText(NULL, NULL, NULL, "100%s", NULL, text_, 3);
    EXPECT(!strcmp(text_, "10") && text_[3] == 'b'); /* (what the call before left there) */

    /* A file with no name in its path (the Android app's) by the name it was given. */
    givenCount = 0;
    give(60001, "PS1/One.pbp");
    char why[256], want[256];
    snprintf(why, sizeof why, "cd: /proc/self/fd/60001: %s", none);
    snprintf(want, sizeof want, "One.pbp: %s%s", REASON_TRANSLATED, none);
    cdSetupRefusalText("/proc/self/fd/60001", NULL, NULL, why, givenName, line, sizeof line);
    EXPECTF(!strcmp(line, want), "\"%s\"", line);

    /* Two that no small file gives, in the disc reader's form. */
    for (int i = 0; i < 2; i++) {
        const char* reason = containerReasons[i ? TRACK_LIMIT : NO_CHD_MEMORY];
        snprintf(why, sizeof why, "cd: /xg/b.chd: %s", reason);
        snprintf(want, sizeof want, "b.chd: %s%s", REASON_TRANSLATED, reason);
        cdSetupRefusalText("/xg/b.chd", NULL, NULL, why, NULL, line, sizeof line);
        EXPECTF(!strcmp(line, want), "\"%s\"", line);
    }
    translating = 0;

    for (int i = 0; i < FILES; i++) CHECK(SDL_RemovePath(at[i]));
    CHECK(SDL_RemovePath(dir));
    CHECK(failures == 0); /* (after all of them, so that one run names every wrong one) */
    return 0;
}

/* The drive's functions swap.c would want (not used here). */
int cdChangeDisc(const char* p) { (void)p; return 1; }
int cdInsertDisc(const char* p) { (void)p; return 1; }

int main(int argc, char** argv) {
    char root[1024], dir[1024], path[1024], out[4096];
    const char* given = argc > 1 ? argv[1] : "build/pc/setup-fixtures";
    if (given[0] == '/' || (given[0] && given[1] == ':')) {
        snprintf(root, sizeof root, "%s", given);
    } else {
        char* cwd = SDL_GetCurrentDirectory();
        snprintf(root, sizeof root, "%s%s", cwd ? cwd : "", given);
        SDL_free(cwd);
    }
    /* root/images/us1/US 1.cue + .bin, root/images/us2/u2.bin (no cue: the .bin),
     * root/images/jp1.cue + .bin, root/images/notes.cue (not an image),
     * root/images/deep/deeper/x.bin (JP Disc 2, two levels down), root/images/deep/deeper/deepest/more/y.bin
     * (four levels down: too deep), root/other/case/c.cue naming "C.BIN" for c.bin,
     * root/bios/{SCPH5501.BIN 512 KB, bios.bin small} */
    snprintf(path, sizeof path, "%s/bios/SCPH5501.BIN", root);
    SDL_RemovePath(path); /* (from an earlier run: made below, after the check without it) */
    snprintf(dir, sizeof dir, "%s/images/us1", root); CHECK(SDL_CreateDirectory(dir));
    snprintf(dir, sizeof dir, "%s/images/us2", root); CHECK(SDL_CreateDirectory(dir));
    snprintf(dir, sizeof dir, "%s/images/deep/deeper/deepest/more", root); CHECK(SDL_CreateDirectory(dir));
    snprintf(dir, sizeof dir, "%s/other/case", root); CHECK(SDL_CreateDirectory(dir));
    snprintf(dir, sizeof dir, "%s/bios", root); CHECK(SDL_CreateDirectory(dir));
    snprintf(dir, sizeof dir, "%s/empty", root); CHECK(SDL_CreateDirectory(dir));
    fixture(1, 0);
    snprintf(path, sizeof path, "%s/images/us1/US 1.bin", root); CHECK(save(path, sizeof image));
    snprintf(path, sizeof path, "%s/images/us1/US 1.cue", root);
    CHECK(text(path, "FILE \"US 1.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n"));
    fixture(2, 0);
    snprintf(path, sizeof path, "%s/images/us2/u2.bin", root); CHECK(save(path, sizeof image));
    fixture(1, 1);
    snprintf(path, sizeof path, "%s/images/jp1.bin", root); CHECK(save(path, sizeof image));
    snprintf(path, sizeof path, "%s/images/jp1.cue", root);
    CHECK(text(path, "FILE \"jp1.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n"));
    snprintf(path, sizeof path, "%s/images/notes.cue", root); CHECK(text(path, "not a sheet\n"));
    fixture(2, 1);
    snprintf(path, sizeof path, "%s/images/deep/deeper/x.bin", root); CHECK(save(path, sizeof image));
    fixture(1, 0);
    snprintf(path, sizeof path, "%s/images/deep/deeper/deepest/more/y.bin", root); CHECK(save(path, sizeof image));
    snprintf(path, sizeof path, "%s/other/case/c.bin", root); CHECK(save(path, sizeof image));
    snprintf(path, sizeof path, "%s/other/case/c.cue", root);
    CHECK(text(path, "FILE \"C.BIN\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n"));

    CdSetupImage found[8];
    snprintf(dir, sizeof dir, "%s/images", root);
    int n = cdSetupFindImages(dir, found, 8);
    CHECK(n == 4); /* jp1.cue, us1/US 1.cue, us2/u2.bin, deep/deeper/x.bin: not notes.cue, not .../more/y.bin */
    CHECK(!strcmp(found[0].info.region, "US") && found[0].info.disc == 1 && strstr(found[0].path, "us1/US 1.cue"));
    CHECK(!strcmp(found[1].info.region, "US") && found[1].info.disc == 2 && strstr(found[1].path, "us2/u2.bin"));
    CHECK(!strcmp(found[2].info.region, "JP") && found[2].info.disc == 1 && strstr(found[2].path, "jp1.cue"));
    CHECK(!strcmp(found[3].info.region, "JP") && found[3].info.disc == 2 && strstr(found[3].path, "deeper/x.bin"));
    int first, other;
    CHECK(cdSetupPick(found, n, "US", &first, &other) && first == 0 && other == 1);
    CHECK(cdSetupPick(found, n, "JP", &first, &other) && first == 2 && other == 3);
    CHECK(cdSetupPick(found, n, NULL, &first, &other) && first == 0 && other == 1);
    CHECK(cdSetupPick(found + 1, 1, "US", &first, &other) && first == 0 && other == -1); /* Disc 2 alone */
    CHECK(!cdSetupPick(found + 2, 1, "US", &first, &other));
    if (partnerChecks() != 0) return 1;
    CHECK(cdSetupFindImages(dir, found, 1) == 1);
    snprintf(dir, sizeof dir, "%s/other", root); /* a sheet made where names ignore case, two levels down */
    CHECK(cdSetupFindImages(dir, found, 8) == 1 && strstr(found[0].path, "case/c.cue"));
    if (copiedNameChecks(root) != 0) return 1;
    snprintf(dir, sizeof dir, "%s/empty", root);
    CHECK(cdSetupFindImages(dir, found, 8) == 0);
    CHECK(cdSetupFindImages("/no/such/folder", found, 8) == 0);

    /* What the search left out, for the setup screen: root/leftout/{other.iso (2048-byte sectors, no disc in them),
     * foreign.img (raw length, not a disc), zero.bin (too small even for these miniature discs)}. */
    snprintf(dir, sizeof dir, "%s/leftout", root); CHECK(SDL_CreateDirectory(dir));
    memset(image, 0, sizeof image);
    snprintf(path, sizeof path, "%s/leftout/other.iso", root); CHECK(save(path, 80 * 2048));
    snprintf(path, sizeof path, "%s/leftout/foreign.img", root); CHECK(save(path, sizeof image));
    snprintf(path, sizeof path, "%s/leftout/zero.bin", root); CHECK(save(path, 1));
    const CdSetupSkip* skip = NULL;
    int more = -1;
    CHECK(cdSetupFindImages(dir, found, 8) == 0 && cdSetupSkipped(NULL, NULL) == 0);
    CHECK(cdSetupScan(dir, found, 8, 2) == 0);
    int skips = cdSetupSkipped(&skip, &more);
    CHECK(skips == 2 && more == 0 && skip != NULL);
    int iso = 0, img = 0, bin = 0;
    for (int i = 0; skip && i < skips; i++) {
        if (strstr(skip[i].path, "other.iso")) iso += skip[i].kind == CD_REFUSED_FOREIGN ? 1 : 100;
        if (strstr(skip[i].path, "foreign.img")) img += skip[i].kind == CD_REFUSED_FOREIGN ? 1 : 100;
        if (strstr(skip[i].path, "zero.bin")) bin++;
    }
    CHECK(iso == 1 && img == 1 && bin == 0); /* each once, with its kind */
    CHECK(cdRefusedImageText(CD_REFUSED_COOKED) && strstr(cdRefusedImageText(CD_REFUSED_COOKED), "2048-byte"));
    CHECK(cdRefusedImageText(CD_REFUSED_OTHER) == NULL);
    /* The setup screen's line for each: the file's name (not its folder) in the interface's text; a .chd/.pbp's
     * as "NAME: why"; a Windows path's name after its last backslash; cut short, still NUL-terminated. */
    char line[512];
    for (int i = 0; skip && i < skips; i++) {
        if (!strstr(skip[i].path, "foreign.img")) continue;
        memset(line, 'x', sizeof line);
        cdSetupSkipLine(skip[i].path, skip[i].kind, skip[i].why, line, sizeof line);
        CHECK(!strcmp(line, "foreign.img [translated: not Xenogears]"));
        CHECK(!strstr(line, "leftout"));
    }
    cdSetupSkipLine("/games/xg/disc.chd", CD_REFUSED_OTHER, "unsupported codec", line, sizeof line);
    CHECK(!strcmp(line, "disc.chd: unsupported codec"));
    cdSetupSkipLine("C:\\Games\\xg/sub\\Disc 1.pbp", CD_REFUSED_OTHER, "not a PS1 disc", line, sizeof line);
    CHECK(!strcmp(line, "Disc 1.pbp: not a PS1 disc"));
    cdSetupSkipLine("D:\\iso\\cooked.iso", CD_REFUSED_FOREIGN, "", line, sizeof line);
    CHECK(!strcmp(line, "cooked.iso [translated: not Xenogears]"));
    char tiny[6];
    memset(tiny, 'x', sizeof tiny);
    cdSetupSkipLine("/games/xg/disc.chd", CD_REFUSED_OTHER, "unsupported codec", tiny, sizeof tiny);
    CHECK(!strcmp(tiny, "disc."));
    memset(tiny, 'x', sizeof tiny);
    cdSetupSkipLine("/a/b.chd", CD_REFUSED_OTHER, "why", tiny, 1);
    CHECK(tiny[0] == '\0' && tiny[1] == 'x');
    /* The search for text images leaves the list as it is; a search of a clean folder empties it. */
    cdSetupFindTextImages(dir, found, 8);
    CHECK(cdSetupSkipped(&skip, &more) == 2);
    snprintf(dir, sizeof dir, "%s/empty", root);
    CHECK(cdSetupScan(dir, found, 8, 0) == 0);
    CHECK(cdSetupSkipped(&skip, &more) == 0 && more == 0);

    /* The list keeps at most CD_SETUP_SKIP_MAX and counts the rest in `more`: root/many/skipNN.img, two more
     * zero-filled raw-length images (not a disc) than the list holds; a search of a clean folder after it resets
     * `more` to 0. */
    enum { MANY = CD_SETUP_SKIP_MAX + 2 };
    snprintf(dir, sizeof dir, "%s/many", root); CHECK(SDL_CreateDirectory(dir));
    memset(image, 0, sizeof image);
    for (int i = 0; i < MANY; i++) {
        snprintf(path, sizeof path, "%s/many/skip%02d.img", root, i); CHECK(save(path, sizeof image));
    }
    more = -1;
    CHECK(cdSetupScan(dir, found, 8, 0) == 0);
    skips = cdSetupSkipped(&skip, &more);
    CHECK(skips == CD_SETUP_SKIP_MAX && more == MANY - CD_SETUP_SKIP_MAX && skip != NULL);
    int listed = 0;
    for (int i = 0; skip && i < skips; i++)
        if (strstr(skip[i].path, "/many/skip") && skip[i].kind == CD_REFUSED_FOREIGN) listed++;
    CHECK(listed == CD_SETUP_SKIP_MAX);
    snprintf(dir, sizeof dir, "%s/empty", root);
    CHECK(cdSetupScan(dir, found, 8, 0) == 0);
    more = -1;
    CHECK(cdSetupSkipped(&skip, &more) == 0 && more == 0);
    for (int i = 0; i < MANY; i++) {
        snprintf(path, sizeof path, "%s/many/skip%02d.img", root, i); CHECK(SDL_RemovePath(path));
    }
    snprintf(dir, sizeof dir, "%s/many", root); CHECK(SDL_RemovePath(dir));

    /* A cooked Xenogears .iso (each raw sector's 2048 bytes of user data, one after another: CD001 at sector 16,
     * the identity at sector 23) the search left out is listed as cooked in a folder without sheets:
     * root/cooking/cooked/disc.iso, cut after sector 23 (no SYSTEM.CNF, no file table: refused; a whole one is a disc the
     * reader takes). */
    static uint8_t cooked[80 * 2048];
    fixture(1, 0);
    for (int i = 0; i < 80; i++) memcpy(cooked + i * 2048, sector(i), 2048);
    /* (two levels below root: the discovery near root/empty below must not find good.cue) */
    snprintf(dir, sizeof dir, "%s/cooking/cooked", root); CHECK(SDL_CreateDirectory(dir));
    snprintf(dir, sizeof dir, "%s/cooking/cookedcue", root); CHECK(SDL_CreateDirectory(dir));
    /* root/cooking/cookedcue/{good.cue + good.bin (a raw disc), disc.iso (cooked), cooked.cue naming disc.iso} */
    snprintf(path, sizeof path, "%s/cooking/cookedcue/good.bin", root); CHECK(save(path, sizeof image));
    snprintf(path, sizeof path, "%s/cooking/cookedcue/good.cue", root);
    CHECK(text(path, "FILE \"good.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n"));
    snprintf(path, sizeof path, "%s/cooking/cookedcue/cooked.cue", root);
    CHECK(text(path, "FILE \"disc.iso\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n"));
    memcpy(image, cooked, sizeof cooked);
    CdImageInfo refused;
    char refusedWhy[256];
    snprintf(path, sizeof path, "%s/cooking/cooked/disc.iso", root); CHECK(save(path, 24 * 2048));
    CHECK(!cdVerifyImage(path, &refused, refusedWhy, sizeof refusedWhy) && cdRefusedImageKind(path) == CD_REFUSED_COOKED);
    snprintf(path, sizeof path, "%s/cooking/cookedcue/disc.iso", root); CHECK(save(path, sizeof cooked));
    CHECK(cdRefusedImageKind(path) == CD_REFUSED_COOKED); /* (the image is one the verifier calls cooked) */
    snprintf(path, sizeof path, "%s/cooking/cookedcue/cooked.cue", root);
    CHECK(!cdVerifyImage(path, &refused, refusedWhy, sizeof refusedWhy) && cdRefusedImageKind(path) == CD_REFUSED_COOKED);
    snprintf(dir, sizeof dir, "%s/cooking/cooked", root);
    CHECK(cdSetupScan(dir, found, 8, 0) == 0);
    skips = cdSetupSkipped(&skip, &more);
    CHECK(skips == 1 && more == 0 && skip != NULL);
    int cookedIso = 0;
    for (int i = 0; skip && i < skips; i++)
        if (strstr(skip[i].path, "cooked/disc.iso")) cookedIso += skip[i].kind == CD_REFUSED_COOKED ? 1 : 100;
    CHECK(cookedIso == 1); /* once, as cooked */
    /* The sheet naming the cooked file is listed once, in place of the track. */
    snprintf(dir, sizeof dir, "%s/cooking/cookedcue", root);
    CHECK(cdSetupScan(dir, found, 8, 0) == 1 && strstr(found[0].path, "cookedcue/good.cue"));
    skips = cdSetupSkipped(&skip, &more);
    int besideIso = 0, besideCue = 0;
    for (int i = 0; skip && i < skips; i++) {
        if (strstr(skip[i].path, "cookedcue/disc.iso")) besideIso++;
        if (strstr(skip[i].path, "cookedcue/cooked.cue")) besideCue++;
    }
    CHECK(skips == 1 && more == 0 && besideIso == 0 && besideCue == 1 && skip[0].kind == CD_REFUSED_COOKED);
    if (reasonChecks(root) != 0) return 1;
    if (containerReasonChecks(root) != 0) return 1;
    if (refusalChecks(root) != 0) return 1;
    if (leftOutCopyChecks(root) != 0) return 1;

    /* Zero-filled .chd and .pbp files have no disc or container signature, in a folder without sheets
     * and beside a cue sheet alike: root/containers/sheetless/bad.chd and root/containers/withcue/{good.cue +
     * good.bin (a raw disc), bad.pbp}, the bad ones zero-filled (no container magic: one disc, refused). */
    snprintf(dir, sizeof dir, "%s/containers/sheetless", root); CHECK(SDL_CreateDirectory(dir));
    snprintf(dir, sizeof dir, "%s/containers/withcue", root); CHECK(SDL_CreateDirectory(dir));
    fixture(1, 0);
    snprintf(path, sizeof path, "%s/containers/withcue/good.bin", root); CHECK(save(path, sizeof image));
    snprintf(path, sizeof path, "%s/containers/withcue/good.cue", root);
    CHECK(text(path, "FILE \"good.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n"));
    memset(image, 0, sizeof image);
    snprintf(path, sizeof path, "%s/containers/sheetless/bad.chd", root); CHECK(save(path, 4096));
    snprintf(path, sizeof path, "%s/containers/withcue/bad.pbp", root); CHECK(save(path, 4096));
    snprintf(dir, sizeof dir, "%s/containers/sheetless", root);
    more = -1;
    CHECK(cdSetupScan(dir, found, 8, 0) == 0);
    skips = cdSetupSkipped(&skip, &more);
    CHECK(skips == 1 && more == 0 && skip != NULL);
    int badChd = 0;
    for (int i = 0; skip && i < skips; i++)
        if (strstr(skip[i].path, "sheetless/bad.chd"))
            badChd += skip[i].kind == CD_REFUSED_FOREIGN ? 1 : 100;
    CHECK(badChd == 1); /* once, as a different disc */
    snprintf(dir, sizeof dir, "%s/containers/withcue", root);
    more = -1;
    CHECK(cdSetupScan(dir, found, 8, 0) == 1 && strstr(found[0].path, "withcue/good.cue"));
    skips = cdSetupSkipped(&skip, &more);
    CHECK(skips == 1 && more == 0 && skip != NULL);
    int badPbp = 0;
    for (int i = 0; skip && i < skips; i++)
        if (strstr(skip[i].path, "withcue/bad.pbp"))
            badPbp += skip[i].kind == CD_REFUSED_FOREIGN ? 1 : 100;
    CHECK(badPbp == 1); /* once, as a different disc, while the sheet beside it is found */

    /* A file with a .pbp's magic that its reader refuses is listed with the reason too: an encrypted Store copy, a
     * disc cut short and a PSP game, each in a folder without sheets, root/refused/NAME/bad.pbp, and beside a cue
     * sheet, root/refused/NAME-cue/{good.cue + good.bin (a raw disc), bad.pbp}. Each folder is searched by itself
     * (one file listed at a time).
     * (NAME-cue is two levels below root: the discovery near root/empty below must not find good.cue) */
    static const struct {
        const char *name, *magic;
        long size;
        const char* words;
    } refusals[] = {{"store", "PSISOIMG0000", 0x28 + 0x100000 + 1, "encrypted"},
                    {"part", "PSISOIMG0000", 4096, "cut short"},
                    {"psp", "NPUMDIMG0000", 4096, "no PlayStation disc"}};
    enum { REFUSALS = sizeof refusals / sizeof refusals[0] };
    int refusalsWrong = 0;
    fixture(1, 0);
    for (int i = 0; i < 2 * REFUSALS; i++) {
        const char *name = refusals[i / 2].name, *words = refusals[i / 2].words, *beside = i % 2 ? "-cue" : "";
        snprintf(dir, sizeof dir, "%s/refused/%s%s", root, name, beside); CHECK(SDL_CreateDirectory(dir));
        if (*beside) {
            snprintf(path, sizeof path, "%s/refused/%s%s/good.bin", root, name, beside); CHECK(save(path, sizeof image));
            snprintf(path, sizeof path, "%s/refused/%s%s/good.cue", root, name, beside);
            CHECK(text(path, "FILE \"good.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n"));
        }
        snprintf(path, sizeof path, "%s/refused/%s%s/bad.pbp", root, name, beside);
        CHECK(refusedPbp(path, refusals[i / 2].magic, refusals[i / 2].size));
        more = -1;
        n = cdSetupScan(dir, found, 8, 0);
        CHECK(*beside ? n == 1 && strstr(found[0].path, "-cue/good.cue") : n == 0);
        skips = cdSetupSkipped(&skip, &more);
        if (skips == 1 && more == 0 && !strcmp(skip[0].path, path) && skip[0].kind == CD_REFUSED_OTHER &&
            strstr(skip[0].why, words))
            continue;
        fprintf(stderr, "%s: %d listed (%d more), not once as other with \"%s\"\n", path, skips, more, words);
        refusalsWrong++;
    }
    CHECK(refusalsWrong == 0); /* (after all of them, so that one run names every wrong one) */

    /* The search opens at most SEARCH_FOLDERS (400) folders, level by level: root/capped/{a/dNNN (250 empty folders),
     * b/dNNN (160 empty folders), z}, with a valid US Disc 1 as z.bin in one folder at a time. The empty ones are split
     * between a and b, so that the count goes on from one folder's to the next's. In name order (any case) the search
     * opens root/capped (1), a (2), b (3), z (4), a's 250 (5-254), b's 160 (255-414), then z/deep would be the 415th.
     * So z.bin is found in z, though the folders before it hold 410 (folder by folder, all of a's and b's first, z
     * would be the 414th), and in b/d145, the 400th; not in b/d146, the 401st, nor in z/deep: 415 folders in all, under
     * 1000, so a cap raised to 1000 (or none) finds it there. Levels below capped: a/b/z 1, dNNN and deep 2, of 3. The
     * control, root/capctl/{a, b (empty), z/z.bin}, is the same image one level down beside few folders: found. */
    enum { CAP_A = 250, CAP_B = 160 };
    static const struct {
        const char* folder;
        int found;
    } capCases[] = {{"z", 1}, {"b/d145", 1}, {"b/d146", 0}, {"z/deep", 0}}; /* (z/deep is made for its own case) */
    snprintf(dir, sizeof dir, "%s/capctl/a", root); CHECK(SDL_CreateDirectory(dir));
    snprintf(dir, sizeof dir, "%s/capctl/b", root); CHECK(SDL_CreateDirectory(dir));
    snprintf(dir, sizeof dir, "%s/capctl/z", root); CHECK(SDL_CreateDirectory(dir));
    for (int i = 0; i < CAP_A + CAP_B; i++) {
        snprintf(dir, sizeof dir, "%s/capped/%s/d%03d", root, i < CAP_A ? "a" : "b", i < CAP_A ? i : i - CAP_A);
        CHECK(SDL_CreateDirectory(dir));
    }
    fixture(1, 0);
    for (size_t i = 0; i < sizeof capCases / sizeof capCases[0]; i++) {
        snprintf(dir, sizeof dir, "%s/capped/%s", root, capCases[i].folder); CHECK(SDL_CreateDirectory(dir));
        snprintf(path, sizeof path, "%s/capped/%s/z.bin", root, capCases[i].folder); CHECK(save(path, sizeof image));
        snprintf(dir, sizeof dir, "%s/capped", root);
        n = cdSetupFindImages(dir, found, 8);
        EXPECTF(n == capCases[i].found && (n == 0 || !strcmp(found[0].path, path)), "capped/%s/z.bin: %d found",
                capCases[i].folder, n);
        CHECK(SDL_RemovePath(path));
    }
    /* Asked for one image, the search keeps the one fewer levels down, not the first by name. */
    snprintf(out, sizeof out, "%s/capped/a/d000/z.bin", root); CHECK(save(out, sizeof image));
    snprintf(path, sizeof path, "%s/capped/z/z.bin", root); CHECK(save(path, sizeof image));
    n = cdSetupFindImages(dir, found, 1);
    EXPECTF(n == 1 && !strcmp(found[0].path, path), "capped, one image: %d found, %s", n, n ? found[0].path : "none");
    CHECK(SDL_RemovePath(out) && SDL_RemovePath(path));
    snprintf(path, sizeof path, "%s/capctl/z/z.bin", root); CHECK(save(path, sizeof image));
    snprintf(dir, sizeof dir, "%s/capctl", root);
    CHECK(cdSetupFindImages(dir, found, 8) == 1 && strstr(found[0].path, "capctl/z/z.bin"));
    snprintf(path, sizeof path, "%s/capctl/z/z.bin", root); CHECK(SDL_RemovePath(path));
    for (int i = 0; i < CAP_A + CAP_B; i++) {
        snprintf(dir, sizeof dir, "%s/capped/%s/d%03d", root, i < CAP_A ? "a" : "b", i < CAP_A ? i : i - CAP_A);
        CHECK(SDL_RemovePath(dir));
    }
    const char* capDirs[] = {"capped/a", "capped/b", "capped/z/deep", "capped/z", "capped",
                             "capctl/a", "capctl/b", "capctl/z", "capctl"};
    for (size_t i = 0; i < sizeof capDirs / sizeof capDirs[0]; i++) {
        snprintf(dir, sizeof dir, "%s/%s", root, capDirs[i]); CHECK(SDL_RemovePath(dir));
    }
    CHECK(failures == 0); /* (after all of them, so that one run names every wrong one) */

    if (crowdChecks(root) != 0) return 1;
    if (linkChecks(root) != 0) return 1;
    if (cueFolderChecks(root) != 0) return 1;

    /* Hidden names (a leading dot) are left out of the search, files and folders alike: root/hidden/{visible.bin
     * (a valid US Disc 1), .hidden.bin (a valid US Disc 2), .cache/{c.cue + c.bin} (a valid JP Disc 1)}. Only
     * visible.bin is found. Removed afterwards: root's folders are searched by the discovery below. */
    snprintf(dir, sizeof dir, "%s/hidden/.cache", root); CHECK(SDL_CreateDirectory(dir));
    fixture(1, 0);
    snprintf(path, sizeof path, "%s/hidden/visible.bin", root); CHECK(save(path, sizeof image));
    fixture(2, 0);
    snprintf(path, sizeof path, "%s/hidden/.hidden.bin", root); CHECK(save(path, sizeof image));
    fixture(1, 1);
    snprintf(path, sizeof path, "%s/hidden/.cache/c.bin", root); CHECK(save(path, sizeof image));
    snprintf(path, sizeof path, "%s/hidden/.cache/c.cue", root);
    CHECK(text(path, "FILE \"c.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n"));
    snprintf(dir, sizeof dir, "%s/hidden", root);
    int hiddenFound = cdSetupFindImages(dir, found, 8);
    CHECK(hiddenFound == 1);
    CHECK(hiddenFound >= 1 && strstr(found[0].path, "hidden/visible.bin") != NULL);
    const char* hiddenPaths[] = {"hidden/.cache/c.cue", "hidden/.cache/c.bin", "hidden/.cache", "hidden/.hidden.bin",
                                 "hidden/visible.bin", "hidden"};
    for (size_t i = 0; i < sizeof hiddenPaths / sizeof hiddenPaths[0]; i++) {
        snprintf(path, sizeof path, "%s/%s", root, hiddenPaths[i]); CHECK(SDL_RemovePath(path));
    }

    /* The images an app was given as descriptors, told to the player when none is of use. */
    if (leftOutListChecks() != 0) return 1;
#ifdef __linux__
    if (leftOutFileChecks(root) != 0) return 1;
#endif

    /* Discovery near a path: its folder, the one above it, the folders in them. */
    snprintf(path, sizeof path, "%s/images/us1/gone.cue", root);
    const char* near[] = {path};
    CHECK(cdSetupDiscover("US", near, 1, out) && strstr(out, "us1/US 1.cue"));
    CHECK(cdSetupDiscover("JP", near, 1, out) && strstr(out, "jp1.cue"));
    /* (the current folder is searched too: an empty one) */
    snprintf(dir, sizeof dir, "%s/empty", root);
    CHECK(chdir(dir) == 0);
    snprintf(path, sizeof path, "%s/empty/gone.cue", root);
    /* the folder above (root) and the folders in it (root/images): not root/images/us1 */
    CHECK(cdSetupDiscover("JP", near, 1, out) && strstr(out, "jp1.cue"));
    CHECK(!cdSetupDiscover("US", near, 1, out));

    /* BIOS: by name (any case), 512 KB only; a file given is taken as it is. */
    memset(image, 0, sizeof image);
    snprintf(path, sizeof path, "%s/bios/bios.bin", root); CHECK(save(path, 1000));
    snprintf(dir, sizeof dir, "%s/bios", root);
    CHECK(!cdSetupFindBios(dir, out, sizeof out));
    FILE* f;
    snprintf(path, sizeof path, "%s/bios/SCPH5501.BIN", root);
    f = fopen(path, "wb"); CHECK(f != NULL);
    for (int i = 0; i < 0x80000 / 1024; i++) fwrite(image, 1, 1024, f);
    CHECK(fclose(f) == 0);
    CHECK(cdSetupFindBios(dir, out, sizeof out) && strstr(out, "SCPH5501.BIN"));
    CHECK(cdSetupIsBios(path) && cdSetupFindBios(path, out, sizeof out) && !strcmp(out, path));
    snprintf(path, sizeof path, "%s/bios/bios.bin", root);
    CHECK(!cdSetupIsBios(path) && !cdSetupIsBios("") && !cdSetupIsBios(NULL));
    CHECK(!cdSetupFindBios("/no/such/folder", out, sizeof out));

    /* A BIOS is found among any number of files, by the order of the usual names and not the folder's:
     * root/fullbios/{a000.txt to a299.txt, scph7001.bin, SCPH5501.BIN, scph1001.bin, z000.txt to z299.txt}, made in
     * that order. A folder is listed in the order its files were made, in reverse or by hash: in the first two, 300
     * names come before the BIOS files, and the one to be found is between the others. SCPH5501, 7001, 1001 is their
     * order in both builds' lists. Removed afterwards: root's folders are searched by cdSetupFirst below. */
    enum { FULL = 300 };
    snprintf(dir, sizeof dir, "%s/fullbios", root); CHECK(SDL_CreateDirectory(dir));
    for (int i = 0; i < FULL; i++) {
        snprintf(path, sizeof path, "%s/fullbios/a%03d.txt", root, i); CHECK(text(path, ""));
    }
    char best[1024], next[1024], last[1024];
    snprintf(next, sizeof next, "%s/fullbios/scph7001.bin", root); CHECK(zeros(next, 0));
    snprintf(best, sizeof best, "%s/fullbios/SCPH5501.BIN", root); CHECK(zeros(best, 0x80000));
    snprintf(last, sizeof last, "%s/fullbios/scph1001.bin", root); CHECK(zeros(last, 0));
    for (int i = 0; i < FULL; i++) {
        snprintf(path, sizeof path, "%s/fullbios/z%03d.txt", root, i); CHECK(text(path, ""));
    }
    CHECK(cdSetupFindBios(dir, out, sizeof out) && !strcmp(out, best)); /* the only one of 512 KB */
    CHECK(zeros(next, 0x80000) && zeros(last, 0x80000));
    CHECK(cdSetupFindBios(dir, out, sizeof out) && !strcmp(out, best)); /* all three valid: the first name */
    CHECK(zeros(best, 0x80000 - 1));
    CHECK(cdSetupFindBios(dir, out, sizeof out) && !strcmp(out, next)); /* one byte short: the next name */
    CHECK(SDL_RemovePath(best) && SDL_RemovePath(next) && SDL_RemovePath(last));
    for (int i = 0; i < FULL; i++) {
        snprintf(path, sizeof path, "%s/fullbios/a%03d.txt", root, i); CHECK(SDL_RemovePath(path));
        snprintf(path, sizeof path, "%s/fullbios/z%03d.txt", root, i); CHECK(SDL_RemovePath(path));
    }
    CHECK(SDL_RemovePath(dir));

    /* Unattended runs never wait for the setup screen. */
    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "XG_HEADLESS", "1", true);
    SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "XG_UI_SCRIPT");
    CHECK(!cdSetupInteractive());
    CHECK(cdSetupFirst(NULL, "/no/such/image.cue", "US", out) == 0);
    snprintf(path, sizeof path, "%s/images/us1/US 1.cue", root);
    CHECK(cdSetupFirst(NULL, path, "US", out) == CD_SETUP_OK);
    CHECK(cdSetupFirst(NULL, path, "JP", out) == 0); /* the wrong release */
    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "XG_UI_SCRIPT", "x", true);
    CHECK(cdSetupInteractive());
    snprintf(path, sizeof path, "%s/images/us1/gone.cue", root);
    CHECK(cdSetupFirst(NULL, path, "US", out) == CD_SETUP_FOUND && strstr(out, "us1/US 1.cue"));
    snprintf(path, sizeof path, "%s/nowhere/gone.cue", root);
    CHECK(cdSetupFirst(NULL, path, "JP", out) == CD_SETUP_FOUND); /* root/images is a folder in root */
    CHECK(cdSetupFirst(NULL, "/no/such/x/image.cue", "US", out) == CD_SETUP_NONE && out[0] == 0);
    printf("disc setup: %d checks passed\n", checks);
    return 0;
}
