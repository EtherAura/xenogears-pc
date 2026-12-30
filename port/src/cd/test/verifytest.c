#include "cd/cd_internal.h"
#ifndef __ANDROID__
#include "cd/setup.h"
#endif
#include "system/settings.h"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#ifdef __linux__
#include <fcntl.h>
#include <unistd.h>
#endif

static int checks, failures, driveCalls, scheduled, changeFails;
#include "test/check.h"
int cdChangeDisc(const char* p) {
    (void)p;
    driveCalls++;
    return !changeFails; /* changeFails: the image is gone or unreadable when the shell opens */
}
int cdInsertDisc(const char* p) {
    (void)p;
    driveCalls++;
    return 1;
}
double hwNow(void) {
    return 0;
}
void hwScheduleAt(double when, void (*callback)(void*), void* arg) {
    (void)when;
    scheduled++;
    callback(arg); /* the next safe point: at once */
}
void hwEventHandler(void (*fn)(void*)) { (void)fn; } /* (swap.c's HW_EVENT_HANDLER) */
static uint8_t image[80 * 2352];
static uint8_t* sector(int i) {
    return image + i * 2352 + 24;
}
/* Byte `at` of the file table (sectors 24 to 39, 2048 bytes each). */
static uint8_t* tableByte(int at) {
    return sector(24 + at / 2048) + at % 2048;
}
static void put32(uint8_t* p, unsigned n) {
    for (int i = 0; i < 4; i++)
        p[i] = (uint8_t)(n >> (8 * i));
}
static void fixture(int disc, int jp) {
    memset(image, 0, sizeof image);
    for (int i = 0; i < 80; i++)
        image[i * 2352 + 15] = 2;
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
static int save(const char* path) {
    FILE* f = fopen(path, "wb");
    if (!f)
        return 0;
    int ok = fwrite(image, 1, sizeof image, f) == sizeof image;
    return fclose(f) == 0 && ok;
}
static int saveCue(const char* path, const char* text) {
    FILE* f = fopen(path, "wb");
    if (!f) return 0;
    int ok = fputs(text, f) >= 0;
    return fclose(f) == 0 && ok;
}
/* A .pbp of the US discs 1 and 2 (container.c has the layout): a PSTITLEIMG000000 of two discs, each a PSISOIMG0000
 * of one data track, the fixture's 80 sectors as 5 blocks of 16 stored whole. Leaves the image as disc 2's. */
static int savePbpRegion(const char* path, int jp) {
    enum { PSAR = 0x10000, FIRST = 0x8000, EACH = 0x130000, BLOCK = 16 * 2352, BYTES = PSAR + FIRST + 2 * EACH };
    static const uint8_t sync[12] = {0, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0};
    static const uint8_t toc[4][10] = {
        {0x41, 0, 0xA0, 0, 0, 0, 0, 0x01, 0x20, 0x00}, /* the first track: 1 */
        {0x41, 0, 0xA1, 0, 0, 0, 0, 0x01, 0x00, 0x00}, /* the last: 1 */
        {0x41, 0, 0xA2, 0, 0, 0, 0, 0x00, 0x03, 0x05}, /* the lead-out: 00:03:05, LBA 80 */
        {0x41, 0, 0x01, 0, 0, 0, 0, 0x00, 0x02, 0x00}, /* track 1, data: 00:02:00, LBA 0 */
    };
    uint8_t* file = calloc(1, BYTES);
    if (!file)
        return 0;
    memcpy(file, "\0PBP", 4);
    file[6] = 1;
    for (int i = 0; i < 8; i++)
        put32(file + 8 + 4 * i, i < 7 ? 0x28 : PSAR);
    uint8_t* title = file + PSAR;
    memcpy(title, "PSTITLEIMG000000", 16);
    for (int d = 0; d < 2; d++) {
        uint8_t* iso = title + FIRST + d * EACH;
        put32(title + 0x200 + 4 * d, FIRST + d * EACH);
        memcpy(iso, "PSISOIMG0000", 12);
        memcpy(iso + 0x800, toc, sizeof toc);
        for (int b = 0; b < 5; b++) {
            put32(iso + 0x4000 + 32 * b, b * BLOCK);
            put32(iso + 0x4000 + 32 * b + 4, BLOCK);
        }
        fixture(1 + d, jp);
        memcpy(image, sync, sizeof sync); /* the reader looks for it in a disc's first sector */
        memcpy(iso + 0x100000, image, sizeof image);
    }
    int ok = SDL_SaveFile(path, file, BYTES);
    free(file);
    return ok;
}
static int savePbp(const char* path) {
    return savePbpRegion(path, 0);
}
/* Patch the last 4 bytes of `buf` so SDL_crc32(0, buf, len) equals `target` (for synthetic release=1 fixtures). */
static void forgeCrc32(uint8_t* buf, size_t len, uint32_t target) {
    uint32_t c = ~SDL_crc32(0, buf, len - 4);
    uint32_t u = ~target;
    for (int i = 0; i < 32; i++)
        u = u & 0x80000000u ? ((u ^ 0xEDB88320u) << 1) | 1u : (u << 1);
    put32(buf + len - 4, u ^ c);
}
static void markReleaseJp1(void) {
    uint8_t table[CD_FILE_TABLE_BYTES];
    for (int i = 0; i < 16; i++)
        memcpy(table + i * 2048, sector(24 + i), 2048);
    forgeCrc32(table, sizeof table, 0xbf42cc5du);
    memcpy(sector(39) + 2044, table + sizeof table - 4, 4);
    forgeCrc32(sector(40), CD_DIRECTORY_BYTES, 0xcb8f1e5bu);
}
static int androidImagesChecks(const char* dir, const char* nonProcGame) {
    char found[256];
    SDL_Environment* env = SDL_GetEnvironment();
    /* Bad, empty or closed descriptor lists never match and never walk /proc/self/ (xg-upqh). */
    const char* bad[] = {"", ",", ",,,", "abc", "0", "00", "-5", "+5", " 5", "5 ", "65536",
                         "99999999999999999999999999", "60099", "x,-1,,60099"};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK(SDL_SetEnvironmentVariable(env, "XG_ANDROID_IMAGES", bad[i], true));
        CHECK(!cdFindImageBeside("/proc/self/fd/0", "JP", 1, found, sizeof found));
        CHECK(!cdFindReleaseBeside("/proc/self/fd/0", "JP", 1, found, sizeof found));
    }
    CHECK(SDL_UnsetEnvironmentVariable(env, "XG_ANDROID_IMAGES"));
#ifdef __linux__
    char pJp1Mod[1200], pJp1Rel[1200], pJp2[1200], pJpPbp[1200], pUsPbp[1200], list[256], want[64];
    snprintf(pJp1Mod, sizeof pJp1Mod, "%s/andr_jp1_mod.bin", dir);
    snprintf(pJp1Rel, sizeof pJp1Rel, "%s/andr_jp1_rel.bin", dir);
    snprintf(pJp2, sizeof pJp2, "%s/andr_jp2.bin", dir);
    snprintf(pJpPbp, sizeof pJpPbp, "%s/andr_jp_both.pbp", dir);
    snprintf(pUsPbp, sizeof pUsPbp, "%s/andr_us_both.pbp", dir);
    fixture(1, 1);
    CHECK(save(pJp1Mod));
    fixture(1, 1);
    markReleaseJp1();
    CHECK(save(pJp1Rel));
    fixture(2, 1);
    CHECK(save(pJp2));
    CHECK(savePbpRegion(pJpPbp, 1));
    CHECK(savePbpRegion(pUsPbp, 0));

    int fdJp1Mod = open(pJp1Mod, O_RDONLY | O_CLOEXEC);
    int fdJp1Rel = open(pJp1Rel, O_RDONLY | O_CLOEXEC);
    int fdJp2 = open(pJp2, O_RDONLY | O_CLOEXEC);
    int fdJpPbp = open(pJpPbp, O_RDONLY | O_CLOEXEC);
    int fdUsPbp = open(pUsPbp, O_RDONLY | O_CLOEXEC);
    CHECK(fdJp1Mod > 0 && fdJp1Rel > 0 && fdJp2 > 0 && fdJpPbp > 0 && fdUsPbp > 0);

    /* Mixed raw images with garbage, closed FDs and duplicates: region, disc, release-only, and non-/proc/ isolation. */
    snprintf(list, sizeof list, ",abc,60099,%d,%d,%d,0%d,%d,-3,65536", fdUsPbp, fdJp1Mod, fdJp1Rel, fdJp1Mod, fdJp2);
    CHECK(SDL_SetEnvironmentVariable(env, "XG_ANDROID_IMAGES", list, true));

    snprintf(want, sizeof want, "/proc/self/fd/%d", fdJp1Mod);
    CHECK(cdFindImageBeside("/proc/self/fd/0", "JP", 1, found, sizeof found) && !strcmp(found, want));
    snprintf(want, sizeof want, "/proc/self/fd/%d", fdJp2);
    CHECK(cdFindImageBeside("/proc/self/fd/0", "JP", 2, found, sizeof found) && !strcmp(found, want));
    /* Release-only skips the mod JP Disc 1 and finds the unpatched release JP Disc 1 listed after it. */
    snprintf(want, sizeof want, "/proc/self/fd/%d", fdJp1Rel);
    CHECK(cdFindReleaseBeside("/proc/self/fd/0", "JP", 1, found, sizeof found) && !strcmp(found, want));
    CHECK(!cdFindReleaseBeside("/proc/self/fd/0", "JP", 2, found, sizeof found));

    /* Multi-disc container (.pbp): Disc 1 is /proc/self/fd/N, Disc 2 is /proc/self/fd/N#2 (also from a #2 image). */
    snprintf(want, sizeof want, "/proc/self/fd/%d", fdUsPbp);
    CHECK(cdFindImageBeside("/proc/self/fd/0", "US", 1, found, sizeof found) && !strcmp(found, want));
    snprintf(want, sizeof want, "/proc/self/fd/%d#2", fdUsPbp);
    CHECK(cdFindImageBeside("/proc/self/fd/0", "US", 2, found, sizeof found) && !strcmp(found, want));
    snprintf(list, sizeof list, "%d", fdJpPbp);
    CHECK(SDL_SetEnvironmentVariable(env, "XG_ANDROID_IMAGES", list, true));
    snprintf(want, sizeof want, "/proc/self/fd/%d", fdJpPbp);
    CHECK(cdFindImageBeside("/proc/self/fd/999#2", "JP", 1, found, sizeof found) && !strcmp(found, want));
    snprintf(want, sizeof want, "/proc/self/fd/%d#2", fdJpPbp);
    CHECK(cdFindImageBeside("/proc/self/fd/999#2", "JP", 2, found, sizeof found) && !strcmp(found, want));

    /* Too-small output buffer fails safely rather than returning a truncated /proc/self/fd/ path. */
    CHECK(!cdFindImageBeside("/proc/self/fd/0", "JP", 1, found, 8));
    CHECK(!cdFindImageBeside("/proc/self/fd/0", "JP", 1, found, 0));
    CHECK(!cdFindImageBeside("/proc/self/fd/0", "JP", 1, NULL, 64));

    /* Non-/proc/ filesystem images never consult XG_ANDROID_IMAGES (nothing changes on desktop systems). */
    snprintf(list, sizeof list, "%d", fdUsPbp);
    CHECK(SDL_SetEnvironmentVariable(env, "XG_ANDROID_IMAGES", list, true));
    CHECK(!cdFindImageBeside(nonProcGame, "US", 2, found, sizeof found));

    /* Original descriptors' positions remain untouched. */
    CHECK(lseek(fdJp1Mod, 0, SEEK_CUR) == 0 && lseek(fdJp1Rel, 0, SEEK_CUR) == 0 && lseek(fdJp2, 0, SEEK_CUR) == 0 &&
          lseek(fdJpPbp, 0, SEEK_CUR) == 0 && lseek(fdUsPbp, 0, SEEK_CUR) == 0);
    CHECK(close(fdJp1Mod) == 0 && close(fdJp1Rel) == 0 && close(fdJp2) == 0 && close(fdJpPbp) == 0 &&
          close(fdUsPbp) == 0);
    CHECK(SDL_UnsetEnvironmentVariable(env, "XG_ANDROID_IMAGES"));
    CHECK(SDL_RemovePath(pJp1Mod) && SDL_RemovePath(pJp1Rel) && SDL_RemovePath(pJp2) && SDL_RemovePath(pJpPbp) &&
          SDL_RemovePath(pUsPbp));
#else
    (void)dir;
    (void)nonProcGame;
#endif
    return 0;
}
static int textIndex(const char* path, CdImageInfo* info, char* why, size_t size) {
    uint8_t table[CD_FILE_TABLE_BYTES], dirs[CD_DIRECTORY_BYTES];
    CdDisc* disc = discOpen(path);
    if (!disc) return 0;
    int ok = cdReadImageIndex(disc, 1, info, table, dirs, why, size);
    discClose(disc);
    return ok;
}
/* The fixture's SYSTEM.CNF (sector 43) holding `text` alone. */
static void systemCnf(const char* text) {
    memset(sector(43), 0, 2048);
    snprintf((char*)sector(43), 2048, "%s", text);
}
/* The image as it stands, saved to `path`, refused for its ISO root or SYSTEM.CNF (verify.c rootFile and boot). */
static int refusedCnf(const char* path) {
    CdImageInfo info;
    char why[256];
    return save(path) && !cdVerifyImage(path, &info, why, sizeof why) && strstr(why, "Cannot read SYSTEM.CNF") != NULL;
}
/* The image as it stands, saved to `path`, accepted as the US disc 1 booting SLUS_006.64. */
static int acceptedUs1(const char* path) {
    CdImageInfo info;
    char why[256];
    return save(path) && cdVerifyImage(path, &info, why, sizeof why) && info.disc == 1 && !strcmp(info.region, "US") &&
           !strcmp(info.boot, "SLUS_006.64");
}
/* discIsJapanese on the image as it stands, saved to `path`: 1, 0, or -1 when it does not open. */
static int japanese(const char* path) {
    if (!save(path)) return -1;
    CdDisc* d = discOpen(path);
    if (d == NULL) return -1;
    int jp = discIsJapanese(d);
    discClose(d);
    return jp;
}
/* A probe thread's failed open (movievideo.c compareMovies): its own error
 * text, the missing file's. */
static int SDLCALL openMissing(void* path) {
    CdDisc* d = discOpen(path);
    if (d != NULL) {
        discClose(d);
    }
    return d == NULL && strstr(discLastError(), "missing.bin") != NULL;
}

enum { CROWD = 1100 };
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
/* The disc beside an image is found among any number of names, in whatever order the system lists them: `dir`/crowd
 * holds one folder, games, with CROWD empty files nNNNN.bin, then with CROWD empty folders nNNNN; US Disc 2 is
 * written over the file listed last, or as x.bin into the folder listed last. */
static int crowdChecks(const char* dir) {
    static Listed before, after;
    char games[1100], game[1200], path[1200], found[1300];
    snprintf(games, sizeof games, "%s/crowd/games", dir);
    snprintf(game, sizeof game, "%s/absent.bin", games); /* (its folder counts, not the file) */
    fixture(2, 0);
    for (int folders = 0; folders < 2; folders++) {
        CHECK(SDL_CreateDirectory(games));
        for (int i = 0; i < CROWD; i++) {
            snprintf(path, sizeof path, "%s/n%04d%s", games, i, folders ? "" : ".bin");
            FILE* f = folders ? NULL : fopen(path, "wb");
            CHECK(folders ? SDL_CreateDirectory(path) : f != NULL && fclose(f) == 0);
        }
        CHECK(listed(games, &before));
        snprintf(path, sizeof path, "%s/%s%s", games, before.names[CROWD - 1], folders ? "/x.bin" : "");
        CHECK(save(path));
        CHECK(listed(games, &after) && !memcmp(&before, &after, sizeof before)); /* still the last */
        found[0] = '\0';
        EXPECTF(cdFindImageBeside(game, "US", 2, found, sizeof found) && !strcmp(found, path), "%s: found \"%s\"",
                folders ? "folders" : "files", found);
        if (folders) CHECK(SDL_RemovePath(path));
        for (int i = 0; i < CROWD; i++) {
            snprintf(path, sizeof path, "%s/n%04d%s", games, i, folders ? "" : ".bin");
            CHECK(SDL_RemovePath(path));
        }
        CHECK(SDL_RemovePath(games));
    }
    snprintf(path, sizeof path, "%s/crowd", dir);
    CHECK(SDL_RemovePath(path));
    CHECK(failures == 0); /* (after both, so that one run names every wrong one) */
    return 0;
}

/* A fresh US pair for each attempt. Only after the game has accepted it
 * does another image, if any, take the second one's place. */
static int startPair(const char* first, const char* second, int replacement, int jp) {
    fixture(2, 0);
    if (!save(second)) return 0;
    cdSwapInit(first);
    cdSwapNoteCommand(CDC_PAUSE);
    scheduled = driveCalls = 0;
    if (!cdSwapPath(1) || strcmp(cdSwapPath(1), second) || cdSwapOtherNumber() != 2) return 0;
    if (!replacement) return 1;
    fixture(replacement, jp);
    return save(second);
}

static void waitForDisc(void) {
    cdSwapNoteCommand(CDC_STOP);
    for (int i = 0; i < 4; i++) cdSwapNoteCommand(CDC_NOP);
}

#ifndef __ANDROID__
static int openPlaylistDisc(const char* path) {
    cdSwapInit(path);
    return 1;
}
#endif

static int recheckSwaps(const char* dir) {
    /* The search beside these images stops at their own parent folder. */
    char parent[1100], folder[1150], first[1200], second[1200];
    snprintf(parent, sizeof parent, "%s/recheck", dir);
    snprintf(folder, sizeof folder, "%s/pair", parent);
    snprintf(first, sizeof first, "%s/one.bin", folder);
    snprintf(second, sizeof second, "%s/two.bin", folder);
    CHECK(SDL_CreateDirectory(folder));
    fixture(1, 0);
    CHECK(save(first));
    settingsSet("disc2", second);
    static const struct {
        const char* name;
        int disc, jp;
    } replacements[] = {{"JP 2", 2, 1}, {"US 1", 1, 0}};
    for (size_t i = 0; i < SDL_arraysize(replacements); i++) {
        const char* name = replacements[i].name;
        int disc = replacements[i].disc, jp = replacements[i].jp;
        CHECK(startPair(first, second, disc, jp) && cdSwapAutomatic());
        unsigned revision = settingsRevision();
        waitForDisc();
        EXPECTF(scheduled == 1 && driveCalls == 0 && cdSwapPath(1) == NULL, "automatic, %s", name);
        EXPECT(!strcmp(cdSwapPath(0), first) && cdSwapOtherNumber() == 2 && settingsRevision() == revision);
        EXPECT(cdSwapTakeMissing() == 1 && cdSwapTakeMissing() == 0);
        for (int k = 0; k < 8; k++) cdSwapNoteCommand(CDC_NOP);
        EXPECT(scheduled == 1 && driveCalls == 0 && !cdSwapTakeMissing());
        /* The same wait resumes at the next poll when the player restores and chooses US 2. */
        fixture(2, 0);
        CHECK(save(second));
        EXPECT(cdSwapSetOther(second) && driveCalls == 0);
        cdSwapNoteCommand(CDC_NOP);
        EXPECT(scheduled == 2 && driveCalls == 1 && !strcmp(cdSwapPath(0), second) && !cdSwapWanted());

        cdSwapSetAutomatic(0);
        CHECK(startPair(first, second, disc, jp) && !cdSwapAutomatic());
        revision = settingsRevision();
        waitForDisc();
        EXPECTF(cdSwapRequest() == 0 && driveCalls == 0 && scheduled == 0 && cdSwapWanted(), "manual, %s", name);
        EXPECT(!strcmp(cdSwapPath(0), first) && cdSwapOtherNumber() == 2 && settingsRevision() == revision);
        EXPECT(cdSwapPath(1) && !strcmp(cdSwapPath(1), second) && !cdSwapTakeMissing());
        cdSwapSetAutomatic(1);

        CHECK(startPair(first, second, disc, jp));
        revision = settingsRevision();
        EXPECTF(cdSwapForReset() == 0 && driveCalls == 0, "reset, %s", name);
        EXPECT(!strcmp(cdSwapPath(0), first) && cdSwapOtherNumber() == 2 && settingsRevision() == revision);
        EXPECT(cdSwapPath(1) && !strcmp(cdSwapPath(1), second));
    }

    /* The original images still go in both ways, by all three routes. */
    CHECK(startPair(first, second, 0, 0));
    waitForDisc();
    CHECK(driveCalls == 1 && !strcmp(cdSwapPath(0), second) && cdSwapOtherNumber() == 1);
    waitForDisc();
    CHECK(driveCalls == 2 && !strcmp(cdSwapPath(0), first) && cdSwapOtherNumber() == 2);
    cdSwapSetAutomatic(0);
    CHECK(startPair(first, second, 0, 0));
    waitForDisc();
    CHECK(cdSwapRequest() == 1 && driveCalls == 1 && !strcmp(cdSwapPath(0), second));
    waitForDisc();
    CHECK(cdSwapRequest() == 1 && driveCalls == 2 && !strcmp(cdSwapPath(0), first));
    cdSwapSetAutomatic(1);
    CHECK(startPair(first, second, 0, 0));
    CHECK(cdSwapForReset() == 1 && driveCalls == 1 && !strcmp(cdSwapPath(0), second));
    CHECK(cdSwapForReset() == 1 && driveCalls == 2 && !strcmp(cdSwapPath(0), first));

    /* The drive still has US 1 open even if its path is gone. */
    CHECK(startPair(first, second, 0, 0) && SDL_RemovePath(first));
    waitForDisc();
    CHECK(driveCalls == 1 && !strcmp(cdSwapPath(0), second) && cdSwapOtherNumber() == 1);
    EXPECT(cdSwapForReset() == 0 && driveCalls == 1 && !strcmp(cdSwapPath(0), second)); /* no going back */
#ifndef __ANDROID__
    /* A playlist starts on JP 1. Even if both paths now hold a US pair, a
     * new search or a new choice still has to pair with the open JP 1. */
    CdPlaylist pair;
    char why[256];
    snprintf(pair.paths[0], sizeof pair.paths[0], "%s", first);
    snprintf(pair.paths[1], sizeof pair.paths[1], "%s", second);
    fixture(1, 1);
    CHECK(save(first));
    fixture(2, 1);
    CHECK(save(second) && cdVerifyPair(first, second, "JP", pair.info, why, sizeof why));
    CHECK(cdSwapOpenPlaylist(&pair, openPlaylistDisc));
    cdSwapNoteCommand(CDC_PAUSE);
    scheduled = driveCalls = 0;
    fixture(1, 0);
    CHECK(save(first));
    fixture(2, 0);
    CHECK(save(second));
    waitForDisc();
    EXPECT(driveCalls == 0 && cdSwapTakeMissing());
    waitForDisc();
    EXPECT(driveCalls == 0 && cdSwapTakeMissing() && !cdSwapSetOther(second));
    fixture(2, 1);
    CHECK(save(second));
    EXPECT(cdSwapSetOther(second));
    cdSwapNoteCommand(CDC_NOP);
    EXPECT(driveCalls == 1 && !strcmp(cdSwapPath(0), second) && cdSwapOtherNumber() == 1);
    CHECK(SDL_RemovePath(first));
#endif
    settingsSet("disc2", "");
    CHECK(SDL_RemovePath(second) && SDL_RemovePath(folder) && SDL_RemovePath(parent));
    CHECK(failures == 0); /* report both replacements on all three routes */
    return 0;
}

int main(int argc, char** argv) {
    const char* dir = argc > 1 ? argv[1] : "build/pc/discverify-fixtures";
    CHECK(SDL_CreateDirectory(dir));
    char paths[4][1024], bad[1024], cue[1024], why[1024];
    CdImageInfo info[2];
    for (int i = 0; i < 4; i++) {
        snprintf(paths[i], sizeof paths[i], "%s/%s%d.bin", dir, i < 2 ? "us" : "jp", 1 + (i & 1));
        fixture(1 + (i & 1), i >= 2);
        CHECK(save(paths[i]));
        CHECK(cdVerifyImage(paths[i], &info[0], why, sizeof why));
        CHECK(info[0].disc == 1 + (i & 1) && info[0].entries == 1 && info[0].sectors == 80);
        CHECK(!strcmp(info[0].region, i < 2 ? "US" : "JP"));
        CHECK(!strcmp(info[0].exe, info[0].boot)); /* the release boots the game's executable */
        CHECK(!info[0].release); /* not the release's file table */
    }
    /* The tables the game executable embeds (cdReadExeTables, cd/boot.c): none without the file in the ISO root,
     * then its +0x804 and +0x8804, read through the root's record for the boot file. */
    {
        uint8_t table[CD_FILE_TABLE_BYTES], dirs[CD_EXE_DIRECTORY_BYTES];
        fixture(1, 0);
        CHECK(save(paths[0]));
        CdDisc* d = discOpen(paths[0]);
        CHECK(d != NULL && !cdReadExeTables(d, table, dirs));
        discClose(d);
        uint8_t* rec = sector(44) + 46;
        rec[0] = 48;
        put32(rec + 2, 50);
        put32(rec + 10, 0x8884);
        rec[32] = 13;
        memcpy(rec + 33, "SLUS_006.64;1", 13);
        for (int o = 0x804; o < 0x8884; o++) sector(50 + o / 2048)[o % 2048] = (uint8_t)(o * 7 + 3);
        CHECK(save(paths[0]));
        d = discOpen(paths[0]);
        CHECK(d != NULL && cdReadExeTables(d, table, dirs));
        discClose(d);
        int same = 1;
        for (int o = 0; o < CD_FILE_TABLE_BYTES; o++) same &= table[o] == (uint8_t)((o + 0x804) * 7 + 3);
        for (int o = 0; o < CD_EXE_DIRECTORY_BYTES; o++) same &= dirs[o] == (uint8_t)((o + 0x8804) * 7 + 3);
        CHECK(same);
        fixture(1, 0);
        CHECK(save(paths[0]));
    }
    /* The same disc as a cooked .iso (each sector's 2048 bytes of user data) and as a MODE2/2336 image, alone and
     * in cue sheets, reads as the raw one (disc.c). In the cooked one a movie's audio sector, beside a picture's,
     * gets audio's subheader and the mark of its lost sound groups, a picture's sector a picture's. */
    {
        static const uint8_t audio[4] = {1, 1, 0x64, 0x01}, picture[4] = {1, 1, 0x42, 0x80};
        fixture(1, 0);
        for (int i = 60; i < 69; i++) {
            uint8_t* raw = image + i * 2352;
            memcpy(raw + 16, i == 67 ? audio : picture, 4);
            memcpy(raw + 20, i == 67 ? audio : picture, 4);
            for (int k = 0; k < 2048; k++) sector(i)[k] = (uint8_t)(k * 13 + i);
            if (i == 67) {
                for (int g = 0; g < 18; g++)
                    for (int k = 0; k < 16; k++) raw[24 + g * 128 + k] = (uint8_t)(0x12 + (k & 3));
            } else {
                memcpy(sector(i), "\x60\x01\x01\x80", 4);
            }
        }
        CHECK(save(paths[0]));
        char cooked[1024], m2336[1024], sheet[1024];
        snprintf(cooked, sizeof cooked, "%s/us1 cooked.iso", dir);
        snprintf(m2336, sizeof m2336, "%s/us1 2336.img", dir);
        FILE* c = fopen(cooked, "wb");
        FILE* m = fopen(m2336, "wb");
        for (int i = 0; c && m && i < 80; i++) {
            fwrite(image + i * 2352 + 24, 1, 2048, c);
            fwrite(image + i * 2352 + 16, 1, 2336, m);
        }
        CHECK(c && m && fclose(c) == 0 && fclose(m) == 0);
        const char* sheets[2][2] = {{"us1 cooked.cue", "FILE \"us1 cooked.iso\" BINARY\n TRACK 01 MODE1/2048\n"},
                                    {"us1 2336.cue", "FILE \"us1 2336.img\" BINARY\n TRACK 01 MODE2/2336\n"}};
        const char* images[4] = {cooked, m2336, sheet, sheet};
        for (int k = 0; k < 4; k++) {
            if (k >= 2) {
                snprintf(sheet, sizeof sheet, "%s/%s", dir, sheets[k - 2][0]);
                FILE* f = fopen(sheet, "w");
                CHECK(f && fprintf(f, "%s  INDEX 01 00:00:00\n", sheets[k - 2][1]) > 0 && fclose(f) == 0);
            }
            CHECK(cdVerifyImage(images[k], &info[0], why, sizeof why) && info[0].disc == 1 && info[0].entries == 1 &&
                  info[0].sectors == 80 && !strcmp(info[0].region, "US"));
            CdDisc* d = discOpen(images[k]);
            int cookedOne = k == 0 || k == 2, same = d != NULL && discCooked(d) == cookedOne;
            uint8_t raw[2352];
            for (int i = 0; same && i < 80; i++) {
                const uint8_t* want = image + i * 2352;
                same = discRead(d, i, raw) && raw[15] == 2 && !memcmp(raw + 24, want + 24, 2048);
                if (same && (!cookedOne || (i >= 60 && i < 69))) same = !memcmp(raw + 16, want + 16, 8);
                if (same && cookedOne)
                    same = !memcmp(raw + 24 + 18 * 128, CD_XA_LOST_MARK, sizeof CD_XA_LOST_MARK - 1) == (i == 67);
                if (same && !cookedOne) same = !memcmp(raw + 16, want + 16, 2336);
            }
            CHECK(same);
            discClose(d);
        }
        /* A sheet's track type must fit its file. */
        FILE* f = fopen(sheet, "w");
        CHECK(f && fprintf(f, "FILE \"us1 cooked.iso\" BINARY\n TRACK 01 MODE2/2336\n  INDEX 01 00:00:00\n") > 0 &&
              fclose(f) == 0);
        CHECK(discOpen(sheet) == NULL && strstr(discLastError(), "2336-byte sectors"));

        /* The same disc under CRLF sheets. The ./ keeps the fallback name search from masking a change of case. */
        char bin[1024];
        snprintf(bin, sizeof bin, "%s/Disc One.Bin", dir);
        snprintf(sheet, sizeof sheet, "%s/spelling.cue", dir);
        CHECK(save(bin));
        static const char* const variants[][2] = {
            {"plain", "FILE \"./Disc One.Bin\" BINARY\r\n TRACK 01 MODE2/2352\r\n  INDEX 01 00:00:00\r\n"},
            {"BOM", "\xEF\xBB\xBF" "FILE \"./Disc One.Bin\" BINARY\r\n TRACK 01 MODE2/2352\r\n  INDEX 01 00:00:00\r\n"},
            {"lower", "file \"./Disc One.Bin\" binary\r\n track 01 mode2/2352\r\n  index 01 00:00:00\r\n"},
            {"mixed", "FiLe \"./Disc One.Bin\" BiNaRy\r\n TrAcK 01 MoDe2/2352\r\n  InDeX 01 00:00:00\r\n"},
            {"binary", "FILE \"./Disc One.Bin\" binary\r\n TRACK 01 MODE2/2352\r\n  INDEX 01 00:00:00\r\n"},
            {"mode2/2352", "FILE \"./Disc One.Bin\" BINARY\r\n TRACK 01 mode2/2352\r\n  INDEX 01 00:00:00\r\n"},
            {"index", "FILE \"./Disc One.Bin\" BINARY\r\n TRACK 01 MODE2/2352\r\n  index 01 00:00:00\r\n"},
        };
        for (size_t k = 0; k < SDL_arraysize(variants); k++) {
            CHECK(saveCue(sheet, variants[k][1]));
            int ok = cdVerifyImage(sheet, &info[0], why, sizeof why);
            EXPECTF(ok && !strcmp(info[0].region, "US") && info[0].disc == 1 && info[0].sectors == 80,
                    "%s: %s", variants[k][0], ok ? "wrong disc" : why);
            if (!ok) continue;
            CdDisc* d = discOpen(sheet);
            uint8_t raw[2352];
            int same = d != NULL;
            for (int i = 0; same && i < 80; i++)
                same = discRead(d, i, raw) && !memcmp(raw, image + i * 2352, sizeof raw);
            EXPECTF(same, "%s", variants[k][0]);
            discClose(d);
        }
        CHECK(saveCue(sheet, "FILE \"Disc One.Bin\" BINARY\r\n TRACK 01 mode1/2352\r\n  INDEX 01 00:00:00\r\n"
                             "  PostGap 00:00:02\r\n TRACK 02 Audio\r\n  PreGap 00:00:03\r\n  INDEX 01 00:01:00\r\n"));
        CdDisc* d = discOpen(sheet);
        EXPECT(d && discTrackCount(d) == 2 && discTrackIsAudio(d, 1) && discTrackStart(d, 1) == 75 + 2 + 3);
        discClose(d);
        CHECK(saveCue(sheet, "FILE \"us1 2336.img\" BINARY\r\n TRACK 01 mode2/2336\r\n  INDEX 01 00:00:00\r\n"));
        EXPECT(cdVerifyImage(sheet, &info[0], why, sizeof why));
        /* Setup identifies a cooked file from the sheet even when opening the disc failed. */
        CHECK(saveCue(sheet, "\xEF\xBB\xBF" "FILE \"us1 cooked.iso\" BINARY\r\n"
                             " TRACK 01 MODE1/2048\r\n  INDEX 01 00:00:00\r\n"));
        EXPECT(cdRefusedImageKind(sheet) == CD_REFUSED_COOKED);
        CHECK(saveCue(sheet, "file \"us1 cooked.iso\" binary\r\n track 01 mode1/2048\r\n  index 01 00:00:00\r\n"));
        EXPECT(cdRefusedImageKind(sheet) == CD_REFUSED_COOKED);
        EXPECT(cdVerifyImage(sheet, &info[0], why, sizeof why));
        CHECK(saveCue(sheet, "FILE \"us1 cooked.iso\" BINARY\r\n TRACK 01 mode2/2048\r\n  INDEX 01 00:00:00\r\n"));
        EXPECT(cdVerifyImage(sheet, &info[0], why, sizeof why));
        CHECK(saveCue(sheet, "\r\n\xEF\xBB\xBF" "FILE \"us1 cooked.iso\" BINARY\r\n"));
        EXPECT(cdRefusedImageKind(sheet) == CD_REFUSED_OTHER);
        CHECK(SDL_RemovePath(bin) && SDL_RemovePath(sheet));
        CHECK(failures == 0);
        fixture(1, 0);
        CHECK(save(paths[0]));
    }
    CHECK(cdVerifyPair(paths[0], paths[1], "US", info, why, sizeof why));
    CHECK(cdVerifyPair(paths[1], paths[0], "US", info, why, sizeof why));
    CHECK(cdVerifyPair(paths[2], paths[3], "JP", info, why, sizeof why));
    CHECK(cdVerifyPair(paths[0], NULL, "US", info, why, sizeof why));
    CHECK(!cdVerifyPair(paths[2], NULL, "US", info, why, sizeof why) && strstr(why, "requires US"));
    CHECK(!cdVerifyPair(paths[0], paths[0], NULL, info, why, sizeof why) && strstr(why, "same disc"));
    CHECK(!cdVerifyPair(paths[0], paths[3], NULL, info, why, sizeof why) && strstr(why, "different regions"));
    CHECK(!cdVerifyImage("", &info[0], why, sizeof why));
    snprintf(bad, sizeof bad, "%s/bad.bin", dir);
    snprintf(cue, sizeof cue, "%s/bad.cue", dir);
    SDL_RemovePath(bad); /* missing, whatever an earlier failed run left there */
    CHECK(!cdVerifyImage(bad, &info[0], why, sizeof why));
    FILE* f = fopen(cue, "wb");
    CHECK(f != NULL);
    fprintf(f, "FILE \"missing.bin\" BINARY\nTRACK 01 MODE2/2352\nINDEX 01 00:00:00\n");
    CHECK(fclose(f) == 0);
    CHECK(!cdVerifyImage(cue, &info[0], why, sizeof why) && strstr(why, "missing.bin"));
    f = fopen(cue, "wb"); CHECK(f != NULL);
    fprintf(f, "FILE \"us1.bin\" BINARY\nTRACK 01 MODE2/2352\nINDEX 01 999999999999999999999:00:00\n");
    CHECK(fclose(f) == 0);
    CHECK(!cdVerifyImage(cue, &info[0], why, sizeof why) && strstr(why, "bad INDEX"));
    f = fopen(cue, "wb"); CHECK(f != NULL);
    fprintf(f, "FILE \"us1.bin\" BINARY\nTRACK 01 MODE2/2352\nINDEX 01 00:99:00\n");
    CHECK(fclose(f) == 0);
    CHECK(!cdVerifyImage(cue, &info[0], why, sizeof why) && strstr(why, "bad INDEX"));
    /* A bad PREGAP or POSTGAP, or one before any TRACK, names the sheet's line. */
    f = fopen(cue, "wb"); CHECK(f != NULL);
    fprintf(f, "FILE \"us1.bin\" BINARY\nTRACK 01 MODE2/2352\nPREGAP 00:99:00\nINDEX 01 00:00:00\n");
    CHECK(fclose(f) == 0);
    CHECK(!cdVerifyImage(cue, &info[0], why, sizeof why) && strstr(why, "bad PREGAP") && strstr(why, "bad.cue:3:"));
    f = fopen(cue, "wb"); CHECK(f != NULL);
    fprintf(f, "FILE \"us1.bin\" BINARY\nTRACK 01 MODE2/2352\nPOSTGAP xx\nINDEX 01 00:00:00\n");
    CHECK(fclose(f) == 0);
    CHECK(!cdVerifyImage(cue, &info[0], why, sizeof why) && strstr(why, "bad POSTGAP") && strstr(why, "bad.cue:3:"));
    f = fopen(cue, "wb"); CHECK(f != NULL);
    fprintf(f, "FILE \"us1.bin\" BINARY\nREM before any track\nPREGAP 00:00:02\nTRACK 01 MODE2/2352\nINDEX 01 00:00:00\n");
    CHECK(fclose(f) == 0);
    CHECK(discOpen(cue) == NULL && strstr(discLastError(), "bad PREGAP") && strstr(discLastError(), "bad.cue:3:"));
    /* Sheets the parser refuses, over one 301056-byte file: 128 raw sectors or 147 cooked ones. */
    char mixed[1024];
    snprintf(mixed, sizeof mixed, "%s/mixed.bin", dir);
    f = fopen(mixed, "wb");
    static const uint8_t zeros[2352];
    int wrote = f != NULL;
    for (int i = 0; wrote && i < 128; i++) wrote = fwrite(zeros, 1, sizeof zeros, f) == sizeof zeros;
    CHECK(f && fclose(f) == 0 && wrote);
    static const char* const refused[][2] = {
        {"FILE \"mixed.bin\" WAVE\nTRACK 01 AUDIO\nINDEX 01 00:00:00\n", "only BINARY files"},
        {"FILE \"mixed.bin\" wave\r\nTRACK 01 AUDIO\r\nINDEX 01 00:00:00\r\n", "only BINARY files"},
        {"FILE \"mixed.bin\" BINARY\r\nTRACK 01 cdg\r\nINDEX 01 00:00:00\r\n", "track type cdg not supported"},
        {"FILE \"mixed.bin\" BINARY\r\nTRACK 01 MODE2/2352\r\n\xEF\xBB\xBF" "INDEX 01 00:00:00\r\n", "has no INDEX 01"},
        {" \xEF\xBB\xBF" "FILE \"mixed.bin\" BINARY\r\nTRACK 01 MODE2/2352\r\nINDEX 01 00:00:00\r\n", "bad TRACK"},
        {"TRACK 01 MODE2/2352\nFILE \"mixed.bin\" BINARY\nINDEX 01 00:00:00\n", "bad TRACK"},
        {"FILE \"mixed.bin\" BINARY\nTRACK 01 MODE1/2340\nINDEX 01 00:00:00\n", "track type MODE1/2340 not supported"},
        {"FILE \"mixed.bin\" BINARY\nTRACK 01 CDG\nINDEX 01 00:00:00\n", "track type CDG not supported"},
        {"FILE \"mixed.bin\" BINARY\n", "has no tracks"},
        {"FILE \"mixed.bin\" BINARY\nTRACK 01 MODE2/2352\nINDEX 00 00:00:00\n", "track 1 has no INDEX 01"},
        {"FILE \"mixed.bin\" BINARY\nTRACK 01 MODE2/2352\nINDEX 01 00:00:00\nTRACK 02 MODE1/2048\nINDEX 01 00:01:00\n",
         "holds tracks of 2352- and 2048-byte sectors"}};
    for (size_t k = 0; k < sizeof refused / sizeof refused[0]; k++) {
        f = fopen(cue, "wb"); CHECK(f != NULL);
        CHECK(f && fprintf(f, "%s", refused[k][0]) > 0 && fclose(f) == 0);
        CHECK(discOpen(cue) == NULL && strstr(discLastError(), refused[k][1]));
    }
    /* A file alone with no ISO 9660 volume (disc.c loneFileSectors): a whole number of 2352-byte sectors opens as
     * raw sectors, one track; any other size is not a disc image; an empty file is refused before that. */
    {
        char lone[1024];
        snprintf(lone, sizeof lone, "%s/x.bin", dir);
        f = fopen(lone, "wb");
        CHECK(f && fwrite(zeros, 1, sizeof zeros, f) == sizeof zeros && fwrite(zeros, 1, sizeof zeros, f) == sizeof zeros &&
              fwrite(zeros, 1, sizeof zeros, f) == sizeof zeros && fclose(f) == 0);
        CdDisc* d = discOpen(lone);
        CHECK(d != NULL && discTrackCount(d) == 1 && discSectorCount(d) == 3 && discCooked(d) == 0);
        if (d != NULL) discClose(d);
        snprintf(lone, sizeof lone, "%s/y.bin", dir);
        f = fopen(lone, "wb");
        CHECK(f && fwrite(zeros, 1, 1000, f) == 1000 && fclose(f) == 0);
        d = discOpen(lone);
        CHECK(d == NULL && strstr(discLastError(), "not a disc image"));
        if (d != NULL) discClose(d);
        snprintf(lone, sizeof lone, "%s/empty.bin", dir);
        f = fopen(lone, "wb");
        CHECK(f && fclose(f) == 0);
        d = discOpen(lone);
        CHECK(d == NULL && strstr(discLastError(), "empty or unreadable"));
        if (d != NULL) discClose(d);
    }
    /* A sheet of two FILEs, its times counted by hand: file A, 20 raw data sectors, is track 1 and its POSTGAP of 3
     * virtual sectors; file B, 30 audio sectors, holds track 2 (INDEX 00 at B's start, INDEX 01 5 sectors in) and
     * track 3, whose PREGAP of 4 virtual sectors goes in front of its INDEX 01 10 sectors into B. Disc times:
     * A 0-19, postgap 20-22, B 0-9 at 23-32 (track 2's INDEX 00 at 23, INDEX 01 at 28), pregap 33-36, B 10-29 at
     * 37-56. Track indices here are discTrackStart's and discTrackAt's, from 0. */
    {
        enum { A_SECTORS = 20, B_SECTORS = 30, POSTGAP = 3, PREGAP = 4 };
        static uint8_t fileA[A_SECTORS][2352], fileB[B_SECTORS][2352];
        for (int i = 0; i < A_SECTORS; i++)
            for (int k = 0; k < 2352; k++) fileA[i][k] = (uint8_t)(i * 31 + k * 7 + 1);
        for (int i = 0; i < B_SECTORS; i++)
            for (int k = 0; k < 2352; k++) fileB[i][k] = (uint8_t)(i * 17 + k * 5 + 0x40);
        char pathA[1024], pathB[1024], sheet[1024];
        snprintf(pathA, sizeof pathA, "%s/multi a.bin", dir);
        snprintf(pathB, sizeof pathB, "%s/multi b.bin", dir);
        snprintf(sheet, sizeof sheet, "%s/multi.cue", dir);
        FILE* a = fopen(pathA, "wb");
        FILE* b = fopen(pathB, "wb");
        CHECK(a && b && fwrite(fileA, sizeof fileA, 1, a) == 1 && fwrite(fileB, sizeof fileB, 1, b) == 1 &&
              fclose(a) == 0 && fclose(b) == 0);
        FILE* s = fopen(sheet, "w");
        CHECK(s && fprintf(s, "FILE \"multi a.bin\" BINARY\n"
                              "  TRACK 01 MODE2/2352\n"
                              "    INDEX 01 00:00:00\n"
                              "    POSTGAP 00:00:03\n"
                              "FILE \"multi b.bin\" BINARY\n"
                              "  TRACK 02 AUDIO\n"
                              "    INDEX 00 00:00:00\n"
                              "    INDEX 01 00:00:05\n"
                              "  TRACK 03 AUDIO\n"
                              "    PREGAP 00:00:04\n"
                              "    INDEX 01 00:00:10\n") > 0 && fclose(s) == 0);
        CdDisc* d = discOpen(sheet);
        CHECK(d != NULL);
        if (d != NULL) {
            CHECK(discTrackCount(d) == 3);
            CHECK(discTrackNumber(d, 0) == 1 && discTrackNumber(d, 1) == 2 && discTrackNumber(d, 2) == 3);
            CHECK(!discTrackIsAudio(d, 0) && discTrackIsAudio(d, 1) && discTrackIsAudio(d, 2));
            CHECK(discTrackStart(d, 0) == 0);
            CHECK(discTrackStart(d, 1) == A_SECTORS + POSTGAP + 5);
            CHECK(discTrackStart(d, 2) == A_SECTORS + POSTGAP + 10 + PREGAP);
            CHECK(discSectorCount(d) == A_SECTORS + POSTGAP + B_SECTORS + PREGAP);
            /* Each LBA's track: the postgap is track 1's, track 2 starts at its INDEX 00, track 3 at its pregap. */
            int at = 1;
            for (int lba = 0; lba < A_SECTORS + POSTGAP + B_SECTORS + PREGAP; lba++) {
                int want = lba < A_SECTORS + POSTGAP ? 0 : lba < A_SECTORS + POSTGAP + 10 ? 1 : 2;
                at &= discTrackAt(d, lba) == want;
            }
            CHECK(at);
            uint8_t raw[2352];
            static const uint8_t zeros2352[2352];
            /* The postgap: a data track's empty sector, Mode 2 with its own time in the header. */
            int gap = 1;
            for (int lba = A_SECTORS; lba < A_SECTORS + POSTGAP; lba++) {
                int t = lba + 150;
                gap &= discRead(d, lba, raw) && raw[0] == 0 && raw[1] == 0xFF && raw[11] == 0 &&
                       raw[12] == (t / 4500 / 10 * 16 + t / 4500 % 10) &&
                       raw[13] == (t / 75 % 60 / 10 * 16 + t / 75 % 60 % 10) &&
                       raw[14] == (t % 75 / 10 * 16 + t % 75 % 10) && raw[15] == 2 &&
                       !memcmp(raw + 16, zeros2352, 2352 - 16);
            }
            CHECK(gap);
            /* Track 3's pregap: audio silence, no header. */
            gap = 1;
            for (int lba = A_SECTORS + POSTGAP + 10; lba < A_SECTORS + POSTGAP + 10 + PREGAP; lba++) {
                memset(raw, 0xAA, sizeof raw);
                gap &= discRead(d, lba, raw) && !memcmp(raw, zeros2352, sizeof raw);
            }
            CHECK(gap);
            /* Every file sector reads as its file's bytes. */
            int same = 1;
            for (int i = 0; i < A_SECTORS; i++) same &= discRead(d, i, raw) && !memcmp(raw, fileA[i], sizeof raw);
            CHECK(same);
            same = 1;
            for (int i = 0; i < B_SECTORS; i++) {
                int lba = A_SECTORS + POSTGAP + i + (i >= 10 ? PREGAP : 0);
                same &= discRead(d, lba, raw) && !memcmp(raw, fileB[i], sizeof raw);
            }
            CHECK(same);
            CHECK(!discRead(d, A_SECTORS + POSTGAP + B_SECTORS + PREGAP, raw) && !discRead(d, -1, raw));
            discClose(d);
        }
    }
    fixture(1, 0);
    image[23 * 2352 + 15] = 1;
    CHECK(save(bad));
    CHECK(!cdVerifyImage(bad, &info[0], why, sizeof why) && strstr(why, "sector 23 as Mode 2"));
    /* A malformed ISO root or SYSTEM.CNF is refused, never read out of bounds (verify.c rootFile and boot): a record
     * too short, a name longer than its record, the root's sector past the image, a root of no bytes or over 128 KiB,
     * a record running past the root's length, SYSTEM.CNF of no bytes or over a sector, without "cdrom:", or with
     * no name after it. */
    fixture(1, 0);
    sector(44)[0] = 4;
    CHECK(refusedCnf(bad));
    fixture(1, 0);
    sector(44)[32] = 200;
    CHECK(refusedCnf(bad));
    fixture(1, 0);
    put32(sector(16) + 158, 80); /* the image's 80 sectors are 0 to 79 */
    CHECK(refusedCnf(bad));
    fixture(1, 0);
    put32(sector(16) + 166, 0);
    CHECK(refusedCnf(bad));
    fixture(1, 0);
    put32(sector(16) + 166, 128 * 1024 + 1);
    CHECK(refusedCnf(bad));
    fixture(1, 0);
    put32(sector(16) + 166, 45); /* the 46-byte record runs one byte past the root */
    CHECK(refusedCnf(bad));
    fixture(1, 0);
    put32(sector(44) + 10, 0);
    CHECK(refusedCnf(bad));
    fixture(1, 0);
    put32(sector(44) + 10, 2049);
    CHECK(refusedCnf(bad));
    fixture(1, 0);
    systemCnf("BOOT = cdrom;SLUS_006.64;1\r\n");
    CHECK(refusedCnf(bad));
    fixture(1, 0);
    systemCnf("BOOT = cdrom:\\;1\r\n");
    CHECK(refusedCnf(bad));
    /* Accepted: a whole sector of SYSTEM.CNF; "cdrom:/" with a forward slash; the SYSTEM.CNF record in the second
     * sector of a 4096-byte root, after a record of another name in the first. */
    fixture(1, 0);
    put32(sector(44) + 10, 2048);
    CHECK(acceptedUs1(bad));
    fixture(1, 0);
    systemCnf("BOOT = cdrom:/SLUS_006.64;1\r\n");
    CHECK(acceptedUs1(bad));
    fixture(1, 0);
    put32(sector(16) + 166, 4096);
    memcpy(sector(45), sector(44), 46);
    sector(44)[33 + 9] = 'X'; /* SYSTEM.CNX;1 */
    CHECK(acceptedUs1(bad));
    /* discIsJapanese (cd/drive.c's Japanese image): by the boot executable SYSTEM.CNF names; no disc, or one whose
     * SYSTEM.CNF cannot be read, is not Japanese. */
    CHECK(!discIsJapanese(NULL));
    fixture(1, 1);
    CHECK(japanese(bad) == 1);
    fixture(2, 1);
    CHECK(japanese(bad) == 1);
    fixture(1, 0);
    CHECK(japanese(bad) == 0);
    fixture(1, 1);
    put32(sector(44) + 10, 0);
    CHECK(japanese(bad) == 0);
    fixture(1, 0);
    put32(sector(24) + 3, 0x7FFFFFFF);
    CHECK(save(bad));
    CHECK(!cdVerifyImage(bad, &info[0], why, sizeof why) && strstr(why, "beyond"));
    /* A regular file in slot 280 must still fit, even on a text source. */
    fixture(1, 0);
    memset(sector(24) + 7, 0, 7);
    uint8_t* entry = sector(24) + 280 * 7;
    entry[0] = 79;
    put32(entry + 3, 2048);
    memset(entry + 7, 255, 3);
    CHECK(save(bad) && textIndex(bad, &info[0], why, sizeof why) && !info[0].atelierFrench);
    f = fopen(bad, "wb");
    CHECK(f && fwrite(image, 2352, 79, f) == 79 && fclose(f) == 0);
    CHECK(!textIndex(bad, &info[0], why, sizeof why) && strstr(why, "beyond"));
    /* A mod's code in the entries the release leaves empty (280 to 381; a Perfect Works release no table names
     * yet): read past the image by the dozen it is masked and the disc plays unnamed; a few past the image are
     * files of an image cut short. */
    for (int many = 40; many >= 8; many -= 32) {
        fixture(1, 0);
        memset(sector(24) + 7, 0, 7);
        for (int i = 0; i < many; i++) {
            static const uint8_t code[7] = {0x00, 0xa4, 0xaf, 0x0e, 0x00, 0x40, 0x10}; /* past the image */
            for (int k = 0; k < 7; k++) *tableByte((283 + i) * 7 + k) = code[k];
        }
        for (int k = 0; k < 3; k++) *tableByte((283 + many) * 7 + k) = 255;
        CHECK(save(bad));
        if (many > 8) {
            CHECK(cdVerifyImage(bad, &info[0], why, sizeof why) && info[0].mod == NULL && !info[0].perfectWorks);
        } else {
            CHECK(!cdVerifyImage(bad, &info[0], why, sizeof why) && strstr(why, "beyond"));
        }
    }
    fixture(1, 0);
    sector(40)[120] = 2;
    CHECK(save(bad));
    CHECK(!cdVerifyImage(bad, &info[0], why, sizeof why) && strstr(why, "mismatch"));
    fixture(1, 0);
    memset(sector(40), 255, 120);
    CHECK(save(bad));
    CHECK(!cdVerifyImage(bad, &info[0], why, sizeof why));
    fixture(1, 0);
    sector(40)[0] = 2;
    CHECK(save(bad));
    CHECK(!cdVerifyImage(bad, &info[0], why, sizeof why) && strstr(why, "directory"));
    CHECK(cdImageSibling("/Disc 1/x Disc 1.cue", bad, sizeof bad) && !strcmp(bad, "/Disc 2/x Disc 2.cue"));
    CHECK(!cdImageSibling("x.cue", bad, sizeof bad));
    CHECK(!cdImageSibling("Disc 1.cue", bad, 2));
    /* A patched image's delimited disc suffix, both ways; the rest of the name (its preset's digits) kept. */
    {
        static const char* const pairs[][2] = {
            {"p/pw-all_50_exp_gold_fast_text-cd1.cue", "p/pw-all_50_exp_gold_fast_text-cd2.cue"},
            {"p/pw-all_100_exp_gold_fast_text-cd2.cue", "p/pw-all_100_exp_gold_fast_text-cd1.cue"},
            {"x_cd1.bin", "x_cd2.bin"},     {"x CD2.bin", "x CD1.bin"},   {"x-Cd1", "x-Cd2"},
            {"x-disc1.cue", "x-disc2.cue"}, {"x_DISC2.pbp", "x_DISC1.pbp"}, {"v100 Disc1 (fix).cue", "v100 Disc2 (fix).cue"},
            {"a-cd1/b_cd2.cue", "a-cd1/b_cd1.cue"},     /* the file name's, not its folder's */
            {"x-cd1-cd1.cue", "x-cd1-cd2.cue"},         /* its last */
            {"/Disc 1/x-cd1.cue", "/Disc 2/x-cd2.cue"}, /* with "Disc N" */
        };
        for (size_t i = 0; i < sizeof pairs / sizeof pairs[0]; i++)
            CHECK(cdImageSibling(pairs[i][0], bad, sizeof bad) && !strcmp(bad, pairs[i][1]));
        /* Undelimited or other digits: no disc number (pw-all_50, v100, cd12, xcd1, -cd3, -cd1a, -cdrom1). */
        static const char* const none[] = {"pw-all_50_exp_gold_fast_text.cue", "v100.cue", "x-cd12.cue", "xcd1.cue",
                                           "x-cd3.cue", "x-cd1a.cue", "x-cdrom1.cue", "x-disc 1.cue", "cd1.cue",
                                           "x-cd.cue", "x-cd1/y.cue", "x.d-cd"};
        for (size_t i = 0; i < sizeof none / sizeof none[0]; i++) CHECK(!cdImageSibling(none[i], bad, sizeof bad));
        /* A buffer one byte short is refused (no partial name), one that just fits is enough. */
        char tiny[12];
        memset(tiny, 'z', sizeof tiny);
        CHECK(!cdImageSibling("abc-cd1.cue", tiny, 11) && tiny[11] == 'z' && tiny[10] == 'z');
        CHECK(!cdImageSibling("abc-cd1.cue", tiny, 0) && tiny[0] == 'z');
        CHECK(cdImageSibling("abc-cd1.cue", tiny, 12) && !strcmp(tiny, "abc-cd2.cue"));
    }
    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "XG_SETTINGS", "none", true);
    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "XG_DISC2", paths[1], true);
    cdSwapInit(paths[0]);
    CHECK(!strcmp(cdSwapPath(1), paths[1]));
    CHECK(!cdSwapSetOther(paths[0]) && !strcmp(cdSwapPath(1), paths[1]));
    CHECK(!cdSwapSetOther(paths[3]) && !strcmp(cdSwapPath(1), paths[1]));
    CHECK(settingsOverride("disc2") != NULL); /* rejection did not change settings */
    /* The other disc by what is on it, whatever its name: the image's folder, the one above and the
     * folders in that; a folder without sheets offers its raw images; another release's is passed over. */
    char named[2][1100], first[1200], second[1200], other[1200];
    snprintf(named[0], sizeof named[0], "%s/named/one", dir);
    snprintf(named[1], sizeof named[1], "%s/named/two", dir);
    CHECK(SDL_CreateDirectory(named[0]) && SDL_CreateDirectory(named[1]));
    snprintf(first, sizeof first, "%s/Xenogears CD1.bin", named[0]);
    fixture(1, 0);
    CHECK(save(first));
    snprintf(first, sizeof first, "%s/Xenogears CD1.cue", named[0]);
    f = fopen(first, "wb");
    CHECK(f != NULL);
    fprintf(f, "FILE \"Xenogears CD1.bin\" BINARY\nTRACK 01 MODE2/2352\nINDEX 01 00:00:00\n");
    CHECK(fclose(f) == 0);
    snprintf(other, sizeof other, "%s/SLPS_011.61.bin", named[1]); /* first in name order: Japanese */
    fixture(2, 1);
    CHECK(save(other));
    snprintf(second, sizeof second, "%s/SLUS_006.69.bin", named[1]);
    fixture(2, 0);
    CHECK(save(second));
    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "XG_DISC2", "", true);
    cdSwapInit(first);
    CHECK(cdSwapPath(1) != NULL && !strcmp(cdSwapPath(1), second) && cdSwapOtherNumber() == 2);
    /* A Stop then a read is no wait (swap.c cdSwapNoteCommand: any command but Getstat ends it): Getstat polls
     * after a Setloc or ReadN schedule nothing and change no disc, however many; the next Stop counts afresh. */
    scheduled = driveCalls = 0;
    cdSwapNoteCommand(CDC_STOP);
    for (int i = 0; i < 3; i++) cdSwapNoteCommand(CDC_NOP);
    cdSwapNoteCommand(CDC_SETLOC);
    CHECK(!cdSwapWanted());
    for (int i = 0; i < 8; i++) cdSwapNoteCommand(CDC_NOP);
    CHECK(!cdSwapWanted() && driveCalls == 0 && scheduled == 0);
    cdSwapNoteCommand(CDC_STOP);
    for (int i = 0; i < 3; i++) cdSwapNoteCommand(CDC_NOP);
    cdSwapNoteCommand(CDC_READN);
    for (int i = 0; i < 8; i++) cdSwapNoteCommand(CDC_NOP);
    CHECK(!cdSwapWanted() && driveCalls == 0 && scheduled == 0 && !cdSwapTakeMissing());
    CHECK(!strcmp(cdSwapPath(0), first) && !strcmp(cdSwapPath(1), second) && cdSwapOtherNumber() == 2);
    /* The game waits for it (a Stop, then Getstat polls): in at the 4th poll, the drive's disc 1 then the other. */
    cdSwapNoteCommand(CDC_STOP);
    for (int i = 0; i < 3; i++) cdSwapNoteCommand(CDC_NOP);
    CHECK(cdSwapWanted() && driveCalls == 0);
    cdSwapNoteCommand(CDC_NOP);
    CHECK(driveCalls == 1 && !strcmp(cdSwapPath(0), second) && !strcmp(cdSwapPath(1), first));
    CHECK(cdSwapOtherNumber() == 1 && !cdSwapTakeMissing() && !cdSwapWanted());
    /* No other disc: an image named as its pair but of another release is not it, nor one-disc use's
     * blocker; the game's wait asks the player, once; one chosen then goes in at the next poll. */
    char automatic[2][1100];
    snprintf(automatic[0], sizeof automatic[0], "%s/alone/x/Disc 1.bin", dir);
    snprintf(automatic[1], sizeof automatic[1], "%s/alone/x/Disc 2.bin", dir);
    snprintf(other, sizeof other, "%s/alone/x", dir);
    CHECK(SDL_CreateDirectory(other));
    fixture(1, 0);
    CHECK(save(automatic[0]));
    fixture(2, 1);
    CHECK(save(automatic[1]));
    driveCalls = 0;
    cdSwapInit(automatic[0]);
    CHECK(cdSwapPath(1) == NULL);
    CHECK(cdSwapSetOther("")); /* invalid automatically found images do not block one-disc use */
    CHECK(cdSwapPath(1) == NULL && cdSwapOtherNumber() == 2);
    cdSwapNoteCommand(CDC_STOP);
    for (int i = 0; i < 3; i++) cdSwapNoteCommand(CDC_NOP);
    CHECK(!cdSwapTakeMissing());
    cdSwapNoteCommand(CDC_NOP);
    CHECK(cdSwapTakeMissing() && !cdSwapTakeMissing());
    for (int i = 0; i < 8; i++) cdSwapNoteCommand(CDC_NOP); /* asked once a wait */
    CHECK(!cdSwapTakeMissing() && driveCalls == 0);
    CHECK(!cdSwapSetOther(automatic[1]) && cdSwapPath(1) == NULL);
    CHECK(cdSwapSetOther(paths[1]) && driveCalls == 0);
    cdSwapNoteCommand(CDC_NOP);
    CHECK(driveCalls == 1 && !strcmp(cdSwapPath(0), paths[1]) && !strcmp(cdSwapPath(1), automatic[0]));
    /* A new wait with the disc wrong again: the other one goes in again (no question). */
    cdSwapNoteCommand(CDC_STOP);
    for (int i = 0; i < 4; i++) cdSwapNoteCommand(CDC_NOP);
    CHECK(driveCalls == 2 && !strcmp(cdSwapPath(0), automatic[0]) && !cdSwapTakeMissing());
    driveCalls = 0;
    /* Manual swaps (disc_swap=manual): a Stop and any number of Getstat polls schedule nothing and change no disc
     * (swap.c cdSwapNoteCommand's !manualOnly); the swap key or the menu (cdSwapRequest) swaps during the wait, and
     * outside one does nothing (its cdSwapWanted test). Each scenario starts from cdSwapInit and a command that
     * ends any wait. */
    cdSwapInit(paths[0]);
    cdSwapNoteCommand(CDC_PAUSE);
    CHECK(cdSwapSetOther(paths[1]) && !strcmp(cdSwapPath(1), paths[1]));
    cdSwapSetAutomatic(0);
    CHECK(!cdSwapAutomatic());
    scheduled = driveCalls = 0;
    CHECK(cdSwapRequest() == -1 && driveCalls == 0); /* no wait yet */
    cdSwapNoteCommand(CDC_STOP);
    for (int i = 0; i < 8; i++) cdSwapNoteCommand(CDC_NOP);
    CHECK(scheduled == 0 && driveCalls == 0 && cdSwapWanted() && !strcmp(cdSwapPath(0), paths[0]));
    CHECK(!cdSwapTakeMissing());
    CHECK(cdSwapRequest() == 1 && driveCalls == 1);
    CHECK(!strcmp(cdSwapPath(0), paths[1]) && !strcmp(cdSwapPath(1), paths[0]) && !cdSwapWanted());
    CHECK(cdSwapRequest() == -1 && driveCalls == 1); /* the wait is over: a second press does nothing */
    cdSwapNoteCommand(CDC_STOP);
    cdSwapNoteCommand(CDC_NOP);
    cdSwapNoteCommand(CDC_PAUSE); /* a wait ended by another command */
    CHECK(cdSwapRequest() == -1 && driveCalls == 1 && scheduled == 0);
    cdSwapSetAutomatic(1);
    CHECK(cdSwapAutomatic());
    /* A save state's load or a reset (cdSwapForReset): the other disc goes in at once through cdInsertDisc, the
     * paths and disc numbers exchanged and any wait forgotten; with no other disc, 0 and nothing changes. */
    driveCalls = 0;
    cdSwapNoteCommand(CDC_STOP);
    cdSwapNoteCommand(CDC_NOP);
    CHECK(cdSwapWanted());
    CHECK(cdSwapForReset() == 1 && driveCalls == 1 && !cdSwapWanted());
    CHECK(!strcmp(cdSwapPath(0), paths[0]) && !strcmp(cdSwapPath(1), paths[1]) && cdSwapOtherNumber() == 2);
    CHECK(cdSwapForReset() == 1 && driveCalls == 2 && !strcmp(cdSwapPath(0), paths[1]) && cdSwapOtherNumber() == 1);
    cdSwapInit(automatic[0]);
    cdSwapNoteCommand(CDC_PAUSE);
    CHECK(cdSwapSetOther("")); /* disc2 back to none (the menu set it above): only the other release's image here */
    driveCalls = 0;
    CHECK(cdSwapPath(1) == NULL && cdSwapForReset() == 0 && driveCalls == 0 && !strcmp(cdSwapPath(0), automatic[0]));
    /* The other disc gone when the game asks for it (cdChangeDisc fails in swapEvent): forgotten, so the player is
     * asked, once; set again, it goes in at the game's next poll. */
    cdSwapInit(paths[0]);
    cdSwapNoteCommand(CDC_PAUSE);
    CHECK(cdSwapSetOther(paths[1]) && cdSwapAutomatic());
    changeFails = 1;
    scheduled = driveCalls = 0;
    cdSwapNoteCommand(CDC_STOP);
    for (int i = 0; i < 3; i++) cdSwapNoteCommand(CDC_NOP);
    CHECK(!cdSwapTakeMissing() && driveCalls == 0);
    cdSwapNoteCommand(CDC_NOP);
    CHECK(scheduled == 1 && driveCalls == 1 && cdSwapPath(1) == NULL && !strcmp(cdSwapPath(0), paths[0]));
    CHECK(cdSwapTakeMissing() && !cdSwapTakeMissing());
    for (int i = 0; i < 8; i++) cdSwapNoteCommand(CDC_NOP);
    CHECK(scheduled == 1 && driveCalls == 1 && !cdSwapTakeMissing());
    changeFails = 0;
    CHECK(cdSwapSetOther(paths[1]) && driveCalls == 1);
    cdSwapNoteCommand(CDC_NOP);
    CHECK(driveCalls == 2 && !strcmp(cdSwapPath(0), paths[1]) && !strcmp(cdSwapPath(1), paths[0]));
    if (recheckSwaps(dir) != 0) return 1;
    driveCalls = 0;
    /* The other release's discs beside the game's (cd/regional.c's Japanese
     * audio, system/gametext.c): the image's folder, the one above and the
     * folders in that, whatever the build tree. */
    static const char* const besideNames[4] = {"beside", "beside/USA (Disc 1)", "beside/Japan (Disc 1)",
                                               "beside/Japan (Disc 2)"};
    char beside[4][1200], found[1300];
    for (int i = 0; i < 4; i++) {
        snprintf(beside[i], sizeof beside[i], "%s/%s", dir, besideNames[i]);
        CHECK(SDL_CreateDirectory(beside[i]));
        if (i == 0) continue;
        snprintf(found, sizeof found, "%s/game.bin", beside[i]);
        fixture(i == 3 ? 2 : 1, i >= 2);
        CHECK(save(found));
        snprintf(found, sizeof found, "%s/game.cue", beside[i]);
        f = fopen(found, "wb");
        CHECK(f != NULL);
        fprintf(f, "FILE \"game.bin\" BINARY\nTRACK 01 MODE2/2352\nINDEX 01 00:00:00\n");
        CHECK(fclose(f) == 0);
    }
    char game[1300], want[1300];
    snprintf(game, sizeof game, "%s/game.cue", beside[1]);
    for (int d = 1; d <= 2; d++) {
        snprintf(want, sizeof want, "%s/game.cue", beside[1 + d]);
        CHECK(cdFindImageBeside(game, "JP", d, found, sizeof found) && !strcmp(found, want));
    }
    CHECK(cdFindImageBeside(game, "US", 1, found, sizeof found) && !strcmp(found, game));
    CHECK(!cdFindImageBeside(game, "US", 2, found, sizeof found));
    /* The release's own disc only: a table not the release's is no use as one (system/wordpictures.c). */
    CHECK(!cdFindReleaseBeside(game, "US", 1, found, sizeof found));
    CHECK(!cdFindImageBeside("", "JP", 1, found, sizeof found) && !cdFindImageBeside(NULL, "JP", 1, found, sizeof found));
    /* An image picked as an open file (Android: /proc/self/fd/N) has no folder to search: walking
     * /proc/self (its root is /) never ended (xg-upqh). With XG_ANDROID_IMAGES it searches the
     * descriptors the Android loader opened from the player's disc folder instead. */
    CHECK(!cdFindImageBeside("/proc/self/fd/0", "JP", 1, found, sizeof found));
    if (androidImagesChecks(dir, game) != 0) return 1;
    if (crowdChecks(dir) != 0) return 1;
    /* Patched images of several presets in one folder (findOther): the other disc of the same preset, both ways,
     * though another preset's comes first in name order; no such image, the folder's search as before; an explicit
     * disc2 still first; the same preset's image of another release or disc number is not it. Each case in a
     * folder of its own under one this test makes and removes. */
    {
        static const struct {
            const char* name;
            int disc, jp;
        } files[] = {
            {"presets/a/pw-all_100_exp_gold_fast_text-cd1.bin", 1, 0},
            {"presets/a/pw-all_100_exp_gold_fast_text-cd2.bin", 2, 0},
            {"presets/a/pw-all_50_exp_gold_fast_text-cd1.bin", 1, 0},
            {"presets/a/pw-all_50_exp_gold_fast_text-cd2.bin", 2, 0},
            {"presets/missing/x/pw-all_75_exp-cd1.bin", 1, 0},
            {"presets/missing/x/pw-all_100_exp-cd2.bin", 2, 0},
            {"presets/region/x/pw-all_50_exp-cd1.bin", 1, 0},
            {"presets/region/x/pw-all_50_exp-cd2.bin", 2, 1},
            {"presets/number/x/pw-all_50_exp_disc1.bin", 1, 0},
            {"presets/number/x/pw-all_50_exp_disc2.bin", 1, 0},
        };
        enum { N = sizeof files / sizeof files[0] };
        static const char* const folders[] = {"presets", "presets/a", "presets/missing", "presets/missing/x",
                                              "presets/region", "presets/region/x", "presets/number",
                                              "presets/number/x"};
        char at[N][1200];
        for (size_t i = 0; i < sizeof folders / sizeof folders[0]; i++) {
            snprintf(found, sizeof found, "%s/%s", dir, folders[i]);
            CHECK(SDL_CreateDirectory(found));
        }
        for (int i = 0; i < N; i++) {
            snprintf(at[i], sizeof at[i], "%s/%s", dir, files[i].name);
            fixture(files[i].disc, files[i].jp);
            CHECK(save(at[i]));
        }
        settingsSet("disc2", ""); /* no disc2 (the menu set one above) */
        SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "XG_DISC2", "", true);
        cdSwapInit(at[2]); /* 50's disc 1: 50's disc 2, not 100's first in the folder */
        CHECK(cdSwapPath(1) != NULL && !strcmp(cdSwapPath(1), at[3]) && cdSwapOtherNumber() == 2);
        cdSwapInit(at[3]); /* and back */
        CHECK(cdSwapPath(1) != NULL && !strcmp(cdSwapPath(1), at[2]) && cdSwapOtherNumber() == 1);
        cdSwapInit(at[1]);
        CHECK(cdSwapPath(1) != NULL && !strcmp(cdSwapPath(1), at[0]));
        CHECK(cdSwapSetOther("") && cdSwapPath(1) != NULL && !strcmp(cdSwapPath(1), at[0])); /* the menu's default */
        settingsSet("disc2", "");
        cdSwapInit(at[4]); /* no 75 disc 2: the folder's disc 2 */
        CHECK(cdSwapPath(1) != NULL && !strcmp(cdSwapPath(1), at[5]));
        cdSwapInit(at[6]); /* its pair by name is Japanese: none */
        CHECK(cdSwapPath(1) == NULL);
        cdSwapInit(at[8]); /* its pair by name is disc 1 too: none */
        CHECK(cdSwapPath(1) == NULL);
        settingsSet("disc2", at[1]); /* (the menu's set: XG_DISC2 no longer counts after it) */
        cdSwapInit(at[2]); /* disc2 given: 100's disc 2 */
        CHECK(cdSwapPath(1) != NULL && !strcmp(cdSwapPath(1), at[1]));
        settingsSet("disc2", at[7]);
        cdSwapInit(at[2]); /* a disc2 of the other release is refused: the preset's own */
        CHECK(cdSwapPath(1) != NULL && !strcmp(cdSwapPath(1), at[3]));
        settingsSet("disc2", "");
        for (int i = 0; i < N; i++) CHECK(SDL_RemovePath(at[i]));
        for (int i = (int)(sizeof folders / sizeof folders[0]) - 1; i >= 0; i--) {
            snprintf(found, sizeof found, "%s/%s", dir, folders[i]);
            CHECK(SDL_RemovePath(found));
        }
    }
    /* A .pbp of both discs as the other disc (takeOtherOf): the disc in it that is the pair of the one in the drive,
     * chosen in the menu and again at the next start, whose disc2 is the .pbp's own path. Its folder is one the search
     * beside us1.bin does not reach (that looks one folder down, not two). */
    {
        char pbpFolders[2][1100], both[1200], bothSecond[1210], absent[1200];
        snprintf(pbpFolders[0], sizeof pbpFolders[0], "%s/pbp", dir);
        snprintf(pbpFolders[1], sizeof pbpFolders[1], "%s/pbp/both", dir);
        CHECK(SDL_CreateDirectory(pbpFolders[0]) && SDL_CreateDirectory(pbpFolders[1]));
        snprintf(both, sizeof both, "%s/both.pbp", pbpFolders[1]);
        snprintf(bothSecond, sizeof bothSecond, "%s#2", both);
        CHECK(savePbp(both));
        settingsSet("disc2", ""); /* (XG_DISC2 no longer counts after it) */
        cdSwapInit(paths[0]);
        CHECK(cdSwapPath(1) == NULL || strcmp(cdSwapPath(1), bothSecond)); /* out of the search's reach */
        cdSwapInit(both); /* started on the .pbp: its other disc, both ways */
        CHECK(cdSwapPath(1) != NULL && !strcmp(cdSwapPath(1), bothSecond) && cdSwapOtherNumber() == 2);
        CHECK(cdSwapForReset() == 1 && !strcmp(cdSwapPath(0), bothSecond));
        CHECK(cdSwapDisc() == 1 && !strcmp(cdSwapPath(0), both));
        cdSwapInit(bothSecond);
        CHECK(cdSwapPath(1) != NULL && !strcmp(cdSwapPath(1), both) && cdSwapOtherNumber() == 1);
        snprintf(absent, sizeof absent, "%s/absent.bin", pbpFolders[1]); /* (its folder counts, not the file) */
        CHECK(cdFindImageBeside(absent, "US", 2, found, sizeof found) && !strcmp(found, bothSecond));
        settingsSet("disc2", bothSecond);
        cdSwapInit(paths[0]); /* disc2 naming the disc in it */
        CHECK(cdSwapPath(1) != NULL && !strcmp(cdSwapPath(1), bothSecond) && cdSwapOtherNumber() == 2);
        settingsSet("disc2", "");
        cdSwapInit(paths[0]);
        CHECK(cdSwapSetOther(both) && cdSwapPath(1) != NULL && !strcmp(cdSwapPath(1), bothSecond));
        CHECK(settingsGet("disc2") != NULL && !strcmp(settingsGet("disc2"), both)); /* saved as it was given */
        cdSwapInit(paths[0]); /* the next start */
        CHECK(cdSwapPath(1) != NULL && !strcmp(cdSwapPath(1), bothSecond) && cdSwapOtherNumber() == 2);
        settingsSet("disc2", "");
        settingsSet("disc2", both); /* a disc2 saved before, or written by hand */
        cdSwapInit(paths[0]);
        CHECK(cdSwapPath(1) != NULL && !strcmp(cdSwapPath(1), bothSecond) && cdSwapOtherNumber() == 2);
        settingsSet("disc2", "");
        CHECK(SDL_RemovePath(both) && SDL_RemovePath(pbpFolders[1]) && SDL_RemovePath(pbpFolders[0]));
    }
    /* Optional compatibility check with player-provided Atelier 1.1 images, Perfect Works 0.11.4 full presets
     * given as pw:<path> (xg-g0ra.7), 737's Chinese J2C 1.21 images as j2c:<path>, Megera's Russian discs as
     * ru:<path> and Atelier's undub of the US discs as undub:<path>: read as text sources and named, and game discs
     * too, whose data plays on the port's code (xg-mrj.4.9). The release's own discs as release:<path>, and any
     * other disc as other:<path> (a mod no table names: Perfect Works' story preset), which is not the release. */
    for (int i = 2; i < argc; i++) {
        if (!strncmp(argv[i], "release:", 8) || !strncmp(argv[i], "other:", 6)) {
            int release = argv[i][0] == 'r';
            CHECK(cdVerifyImage(argv[i] + (release ? 8 : 6), &info[0], why, sizeof why) && info[0].release == release);
            continue;
        }
        if (!strncmp(argv[i], "ru:", 3)) {
            CHECK(textIndex(argv[i] + 3, &info[0], why, sizeof why) && info[0].megeraRussian &&
                  !strcmp(info[0].region, "US") && !info[0].atelierFrench && !info[0].perfectWorks);
            /* Its executable keeps the file table the game reads through (the sectors' is the release's) */
            CHECK(cdVerifyImage(argv[i] + 3, &info[0], why, sizeof why) && info[0].megeraRussian &&
                  !strcmp(info[0].exe, "XENOGEAR.EXE") && info[0].mod != NULL && !info[0].modPlays &&
                  info[0].language != NULL && !strcmp(info[0].language, "ru") && !info[0].release);
            uint8_t* table = malloc(CD_FILE_TABLE_BYTES);
            uint8_t* index = malloc(CD_FILE_TABLE_BYTES + CD_DIRECTORY_BYTES);
            uint8_t dirs[CD_EXE_DIRECTORY_BYTES];
            CdDisc* d = discOpen(argv[i] + 3);
            CHECK(d != NULL && table != NULL && index != NULL && cdReadExeTables(d, table, dirs) &&
                  cdReadImageIndex(d, 0, &info[1], index, index + CD_FILE_TABLE_BYTES, why, sizeof why) &&
                  !memcmp(table, index, CD_FILE_TABLE_BYTES));
            uint8_t sector[CD_RAW_SECTOR];
            CHECK(d != NULL && discRead(d, 24, sector) && memcmp(sector + 24, table, 2048));
            if (d) discClose(d);
            free(table);
            free(index);
            continue;
        }
        int pw = !strncmp(argv[i], "pw:", 3), j2c = !strncmp(argv[i], "j2c:", 4), undub = !strncmp(argv[i], "undub:", 6);
        const char* path = argv[i] + (pw ? 3 : j2c ? 4 : undub ? 6 : 0);
        CHECK(textIndex(path, &info[0], why, sizeof why) &&
              (pw      ? info[0].perfectWorks && !info[0].atelierFrench
               : j2c   ? info[0].j2cChinese && !info[0].perfectWorks && !info[0].atelierFrench
               : undub ? info[0].mod != NULL && strstr(info[0].mod, "undub") && !info[0].atelierFrench &&
                             !info[0].perfectWorks
                       : info[0].atelierFrench));
        CHECK(info[0].mod != NULL && !info[0].release);
        CHECK(cdVerifyImage(path, &info[0], why, sizeof why) && info[0].mod != NULL &&
              (pw ? info[0].perfectWorks : j2c ? info[0].j2cChinese : undub ? !info[0].atelierFrench
                                                                             : info[0].atelierFrench));
        /* The language a translation's discs set the game's text and captions to (gametext.h gameTextFollowDisc) */
        const char* language = pw ? NULL : j2c ? "zh-Hans" : undub ? "en" : "fr";
        CHECK(language ? info[0].language != NULL && !strcmp(info[0].language, language) : info[0].language == NULL);
        if (j2c) {
            /* Disc 1 boots the patch's menu, which loads the game from OMEGA___.__; both discs' executables point
             * the font (01/06) at the patch's own, their sectors at the release's (xg-fnkw). */
            CHECK(!strcmp(info[0].exe, info[0].disc == 1 ? "OMEGA___.__" : "SLPS_011.61"));
            uint8_t* table = malloc(CD_FILE_TABLE_BYTES);
            uint8_t* index = malloc(CD_FILE_TABLE_BYTES + CD_DIRECTORY_BYTES);
            uint8_t dirs[CD_EXE_DIRECTORY_BYTES];
            CdDisc* d = discOpen(path);
            CHECK(d != NULL && table != NULL && index != NULL && cdReadExeTables(d, table, dirs));
            CHECK(cdReadImageIndex(d, 0, &info[1], index, index + CD_FILE_TABLE_BYTES, why, sizeof why));
            unsigned font = (unsigned)(dirs[2] | dirs[3] << 8) - 1 + 6 - 1;
            CHECK(!memcmp(dirs, index + CD_FILE_TABLE_BYTES, 0x7A) && memcmp(table + 7 * font, index + 7 * font, 7));
            discClose(d);
            free(table);
            free(index);
        }
    }

    /* Why a refused image is of no use (cdRefusedImageKind, which picks the setup screen's message): nothing to read
     * (no path, an empty one, a missing file, a folder); a raw Xenogears image, whose own reason stands; a cooked one
     * (2048-byte sectors: the volume descriptor at 16, the identity at 23); a file of something else. A sheet is told
     * by the files it names, found beside it, also in another case than the sheet writes (this host's filesystem
     * tells case apart, so only the lookup in another case finds it). */
    {
        char kinds[1100], rawKind[1200], cookedKind[1200], foreign[1200], sheet[1200];
        snprintf(kinds, sizeof kinds, "%s/kinds", dir);
        CHECK(SDL_CreateDirectory(kinds));
        snprintf(rawKind, sizeof rawKind, "%s/kinds raw.bin", kinds);
        snprintf(cookedKind, sizeof cookedKind, "%s/kinds cooked.iso", kinds);
        snprintf(foreign, sizeof foreign, "%s/kinds foreign.bin", kinds);
        snprintf(sheet, sizeof sheet, "%s/kinds.cue", kinds);
        fixture(1, 0);
        CHECK(save(rawKind));
        FILE* c = fopen(cookedKind, "wb");
        int wroteCooked = c != NULL;
        for (int i = 0; wroteCooked && i < 80; i++) wroteCooked = fwrite(sector(i), 1, 2048, c) == 2048;
        CHECK(c && fclose(c) == 0 && wroteCooked);
        f = fopen(foreign, "wb");
        CHECK(f && fwrite(zeros, 1, sizeof zeros, f) == sizeof zeros && fclose(f) == 0);
        char missingKind[1200];
        snprintf(missingKind, sizeof missingKind, "%s/kinds missing.bin", kinds);
        CHECK(cdRefusedImageKind(NULL) == CD_REFUSED_UNREADABLE);
        CHECK(cdRefusedImageKind("") == CD_REFUSED_UNREADABLE);
        CHECK(cdRefusedImageKind(missingKind) == CD_REFUSED_UNREADABLE);
        CHECK(cdRefusedImageKind(kinds) == CD_REFUSED_UNREADABLE);
        CHECK(cdRefusedImageKind(rawKind) == CD_REFUSED_OTHER);
        CHECK(cdRefusedImageKind(cookedKind) == CD_REFUSED_COOKED);
        CHECK(cdRefusedImageKind(foreign) == CD_REFUSED_FOREIGN);
        static const char* const sheets[][2] = {
            {"FILE \"kinds cooked.iso\" BINARY\n TRACK 01 MODE1/2048\n  INDEX 01 00:00:00\n", "cooked"},
            {"FILE \"KINDS COOKED.ISO\" BINARY\n TRACK 01 MODE1/2048\n  INDEX 01 00:00:00\n", "cooked"},
            {"FILE \"Kinds Cooked.iso\" BINARY\n TRACK 01 MODE1/2048\n  INDEX 01 00:00:00\n", "cooked"},
            {"FILE \"kinds raw.bin\" BINARY\n TRACK 01 MODE2/2352\n  INDEX 01 00:00:00\n", "other"},
            {"FILE \"kinds foreign.bin\" BINARY\n TRACK 01 MODE2/2352\n  INDEX 01 00:00:00\n", "other"},
            {"FILE \"kinds missing.bin\" BINARY\n TRACK 01 MODE2/2352\n  INDEX 01 00:00:00\n", "other"},
        };
        for (size_t k = 0; k < sizeof sheets / sizeof sheets[0]; k++) {
            f = fopen(sheet, "w");
            CHECK(f && fprintf(f, "%s", sheets[k][0]) > 0 && fclose(f) == 0);
            int want = !strcmp(sheets[k][1], "cooked") ? CD_REFUSED_COOKED : CD_REFUSED_OTHER;
            CHECK(cdRefusedImageKind(sheet) == want);
        }
        /* The sheet's extension in another case is still a sheet. */
        char upper[1200];
        snprintf(upper, sizeof upper, "%s/kinds upper.CUE", kinds);
        f = fopen(upper, "w");
        CHECK(f && fprintf(f, "%s", sheets[0][0]) > 0 && fclose(f) == 0);
        CHECK(cdRefusedImageKind(upper) == CD_REFUSED_COOKED);
        /* The identity says what a file is, whatever its length and its volume descriptor: images the verifier refuses,
         * each `sectors` of `bytes` (a raw sector's from `at` on) and `extra` bytes of the next, sector `clear` empty. */
        static const struct {
            const char* what;
            int bytes, at, sectors, extra, clear, kind;
        } refusedKinds[] = {
            {"cooked, cut within a sector", 2048, 24, 24, 100, 0, CD_REFUSED_COOKED},
            {"cooked, no volume descriptor", 2048, 24, 79, 0, 16, CD_REFUSED_COOKED},
            {"MODE2/2336, cut", 2336, 16, 24, 0, 0, CD_REFUSED_OTHER},
            {"MODE2/2336, cut within a sector", 2336, 16, 24, 100, 0, CD_REFUSED_OTHER},
            {"no identity, no whole number of sectors", 2048, 24, 60, 100, 23, CD_REFUSED_FOREIGN},
            {"cooked, too short to reach sector 23", 2048, 24, 20, 0, 0, CD_REFUSED_FOREIGN},
            {"cooked, cut within the identity", 2048, 24, 23, 13, 0, CD_REFUSED_FOREIGN},
        };
        char refusedPath[1200];
        snprintf(refusedPath, sizeof refusedPath, "%s/kinds refused.iso", kinds);
        for (size_t k = 0; k < sizeof refusedKinds / sizeof refusedKinds[0]; k++) {
            int bytes = refusedKinds[k].bytes, sectors = refusedKinds[k].sectors, extra = refusedKinds[k].extra;
            fixture(1, 0);
            memset(sector(refusedKinds[k].clear), 0, 2048);
            c = fopen(refusedPath, "wb");
            int wrote = c != NULL;
            for (int i = 0; wrote && i <= sectors; i++) {
                size_t n = (size_t)(i < sectors ? bytes : extra);
                wrote = fwrite(image + i * 2352 + refusedKinds[k].at, 1, n, c) == n;
            }
            CHECK(c && fclose(c) == 0 && wrote);
            CHECK(!cdVerifyImage(refusedPath, &info[0], why, sizeof why));
            int kind = cdRefusedImageKind(refusedPath);
            EXPECTF(kind == refusedKinds[k].kind, "%s: kind %d, not %d", refusedKinds[k].what, kind, refusedKinds[k].kind);
            if (k > 0) continue;
            f = fopen(sheet, "w"); /* and a sheet naming the cut one */
            CHECK(f && fprintf(f, "FILE \"kinds refused.iso\" BINARY\n TRACK 01 MODE1/2048\n  INDEX 01 00:00:00\n") > 0 &&
                  fclose(f) == 0);
            EXPECT(cdRefusedImageKind(sheet) == CD_REFUSED_COOKED);
        }
        CHECK(failures == 0); /* (after all of them, so that one run names every wrong one) */
        const char* made[] = {rawKind, cookedKind, foreign, sheet, upper, refusedPath};
        for (size_t k = 0; k < sizeof made / sizeof made[0]; k++) CHECK(SDL_RemovePath(made[k]));
        CHECK(SDL_RemovePath(kinds));
    }

    /* discLastError is each thread's own (xg-89ft.38): a probe thread's failed
     * open leaves this thread's text as its own open left it. */
    char missing[1100];
    snprintf(missing, sizeof missing, "%s/missing.cue", dir);
    f = fopen(missing, "wb");
    CHECK(f != NULL);
    fprintf(f, "FILE \"missing.bin\" BINARY\nTRACK 01 MODE2/2352\nINDEX 01 00:00:00\n");
    CHECK(fclose(f) == 0);
    CHECK(discOpen("") == NULL && strstr(discLastError(), "Choose") != NULL);
    SDL_Thread* probe = SDL_CreateThread(openMissing, "probe", missing);
    int probed = 0;
    CHECK(probe != NULL);
    SDL_WaitThread(probe, &probed);
    CHECK(probed == 1 && strstr(discLastError(), "Choose") != NULL);
    printf("Disc verification: %d checks passed\n", checks);
    return 0;
}
