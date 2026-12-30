/* A saved picture has the game's pixels, no text and a name of its own.
 * Hold the writer so the queue checks do not depend on how fast it is.
 * picturefiletest_gallery is this test with a phone's way to the gallery
 * (PICTURE_GALLERY=1), and answers for the app's activity. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE 1 /* renameat2 */
#endif
#include <SDL3/SDL.h>
#ifndef _WIN32
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>
/* The volume accepts exclusive creation, but no exclusive rename or hard links. */
static int noLinks;
static int testLink(const char* from, const char* to) {
    if (!noLinks) return link(from, to);
    errno = noLinks;
    return -1;
}
#define link testLink
#if defined(__linux__) && defined(RENAME_NOREPLACE)
static int testRenameAt(int src, const char* from, int dst, const char* to, unsigned flags) {
    if (!noLinks) return renameat2(src, from, dst, to, flags);
    errno = EINVAL;
    return -1;
}
#define renameat2 testRenameAt
#endif
#endif
#include "system/filewrite.h"
#undef link
#undef renameat2
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gpu/gpu_internal.h"
#include "system/settings.h"
#include "test/env.h"
#include "ui/l10n.h"

static int checks;
#include "test/check.h"

static SDL_Semaphore* gate;
static int failWrite;
static int writeFile(FILE* file, const char* path, int w, int h, const uint8_t* rgb) {
    SDL_WaitSemaphore(gate);
    return !failWrite && pngWriteFile(file, path, w, h, rgb);
}

#if PICTURE_GALLERY
/* A clock that only the test and the code's own waits move. */
static Uint64 ticks = 1000;
static Uint64 testTicks(void) { return ticks; }
static void testDelay(Uint32 ms) {
    SDL_Delay(ms);
    ticks += ms;
}
static int apart; /* no file can be renamed from one folder into another */
static bool testRename(const char* from, const char* to) {
    size_t folder = strrchr(from, '/') + 1 - from;
    return (!apart || (!strncmp(from, to, folder) && !strchr(to + folder, '/'))) && writePublishNew(from, to);
}
#define SDL_GetTicks testTicks
#define SDL_Delay testDelay
#define writePublishNew testRename
#endif
#define pngWriteFile writeFile
#include "../picturefile.c"
#undef pngWriteFile
#undef SDL_GetTicks
#undef SDL_Delay
#undef writePublishNew

/* The rest of the dump code is idle in this test. */
uint16_t vramShadow[VRAM_H][VRAM_W];
void gpuLog(const char* fmt, ...) { (void)fmt; }
void gpuDumpVram(const char* path) { (void)path; }
void hiresDump(const GpuDisplay* d, uint32_t vblank, int written) { (void)d; (void)vblank; (void)written; }
void vramSyncRect(VRect r) { (void)r; }
const WideView* wideCurrentView(void) { return NULL; }
void gvkReadWide(uint16_t* dst, int x, int y, int w, int h) { (void)dst; (void)x; (void)y; (void)w; (void)h; }

static unsigned notices;
static char note[256];
const char* l10nText(const char* s) {
    if (!strcmp(s, "Picture saved (%d x %d): %s")) return "Saved %d by %d: %s";
    if (!strcmp(s, "Picture saved to the gallery (%d x %d)")) return "Saved %d by %d to the gallery";
    return !strcmp(s, "Picture saved: %s") ? "Saved %s" : s;
}
void presentNotice(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    ++notices;
    vsnprintf(note, sizeof(note), fmt, args);
    va_end(args);
}
void presentNoticeValue(const char* fmt, const char* value, const char* why) {
    (void)why;
    ++notices;
    snprintf(note, sizeof(note), fmt, value);
}
void presentNoticeText(const char* text, const char* why) { presentNoticeValue("%s", text, why); }
uint32_t gpuPictureVBlank(void) { return 0; }
uint8_t* gpuPictureTake(int times, int* w, int* h) { (void)times; (void)w; (void)h; return NULL; }

enum { W = 13, H = 17 };
static uint8_t pattern[W * H * 3];

static uint8_t* copy(void) {
    uint8_t* p = malloc(sizeof(pattern));
    if (p) memcpy(p, pattern, sizeof(pattern));
    return p;
}

static int checkPicture(const char* path) {
    size_t len;
    Uint8* bytes = SDL_LoadFile(path, &len);
    CHECK(bytes && len > 8 && !memcmp(bytes, "\211PNG\r\n\032\n", 8));
    size_t at = 8;
    const char* chunks[] = {"IHDR", "IDAT", "IEND"};
    for (int i = 0; i < 3; ++i) {
        CHECK(len - at >= 12 && !memcmp(bytes + at + 4, chunks[i], 4));
        Uint32 n;
        memcpy(&n, bytes + at, sizeof(n));
        n = SDL_Swap32BE(n);
        CHECK(n <= len - at - 12);
        at += 12 + n;
    }
    CHECK(at == len);
    SDL_free(bytes);
    SDL_Surface* s = SDL_LoadPNG(path);
    CHECK(s && s->w == W && s->h == H);
    SDL_Surface* rgb = SDL_ConvertSurface(s, SDL_PIXELFORMAT_RGB24);
    CHECK(rgb);
    for (int y = 0; y < H; ++y)
        CHECK(!memcmp((uint8_t*)rgb->pixels + y * rgb->pitch, pattern + y * W * 3, W * 3));
    SDL_DestroySurface(rgb);
    SDL_DestroySurface(s);
    char tmp[1024];
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    CHECK(!SDL_GetPathInfo(tmp, NULL));
    return 0;
}

static int finish(int count) {
    while (count-- > 0) SDL_SignalSemaphore(gate);
    Uint64 start = SDL_GetTicks();
    while (picturesPending() && SDL_GetTicks() - start < 5000) SDL_Delay(1);
    return picturesPending();
}

#if PICTURE_GALLERY
/* The app's activity: the files it was given, its answers in their order,
 * how many of those were taken and how often it was asked. */
static const char* cache;
static char given[16][896];
static atomic_int gives;
static int refuses, answers[16], answered, taken, asked;

const char* androidPictureFolder(void) { return cache; }

int androidPictureSave(const char* path) {
    if (refuses) return 0;
    snprintf(given[gives], sizeof(given[0]), "%s", path);
    ++gives;
    return 1;
}

int androidPictureTake(void) {
    ++asked;
    return taken < answered ? answers[taken++] : 0;
}

/* 1: the gallery has the picture, and the app's own file is gone. */
static void answer(int ok) {
    if (ok > 0) remove(given[answered]);
    answers[answered++] = ok;
}

/* Waits until the activity has the last picture. */
static int handed(void) {
    SDL_SignalSemaphore(gate);
    for (int i = 0; writer.last->gallery != OWED && i < 5000; ++i) SDL_Delay(1);
    return writer.last->gallery == OWED;
}

static int handOver(void) { return pictureSave(copy(), W, H) && handed(); }

/* The game runs for ms, a vblank every 20. Its notices in that time are
 * these texts, one after the other (NULL: none). The clock stands still
 * while the writer moves a picture. */
static int notes(int ms, const char* first, const char* second) {
    const char* texts[] = {first, second};
    unsigned before = notices, count = !!first + !!second;
    for (; ms > 0; ms -= 20) {
        for (int i = 0; writer.first && writer.first->gallery == KEEP && i < 5000; ++i) {
            if (writer.first->result) break;
            SDL_Delay(1);
        }
        ticks += 20;
        unsigned last = notices;
        pictureVBlank();
        CHECK(notices == last || (last - before < count && !strcmp(note, texts[last - before])));
    }
    CHECK(notices - before == count);
    return 0;
}

static int galleryTest(const char* scratch, const char* data, const char* day) {
    const char* saved = "Picture saved to the gallery";
    const char* kept = "The gallery did not take the picture; it is in the game's own folder";
    const char* failed = "The picture could not be saved";
    char folder[768], pictures[768], aside[768], other[896], file[9][896];
    snprintf(folder, sizeof(folder), "%s/cache", scratch);
    snprintf(pictures, sizeof(pictures), "%s/pictures", data);
    snprintf(aside, sizeof(aside), "%s/aside", data);
    snprintf(other, sizeof(other), "%s/%s 005.png", pictures, day);
    for (int i = 0; i < 9; ++i) snprintf(file[i], sizeof(file[i]), "%s/%s %03d.png", pictures, day, i + 6);
    CHECK(SDL_CreateDirectory(folder) && SDL_SaveFile(other, "keep", 4));
    cache = folder;
    memset(&writer, 0, sizeof(writer)); /* the app starts again */

    /* XG_PICTURE_DIR still names the folder: nothing for the activity. */
    CHECK(pictureSave(copy(), W, H) && !finish(1) && !gives && !asked);
    const char* result = pictureResult();
    CHECK(result && strstr(result, "008.png") && testSetEnv("XG_PICTURE_DIR", "") == 0);

    /* The gallery takes it: one note, for a loop without vblanks too. The
     * numbers go on although the folder is empty again. */
    for (int i = 0; i < 2; ++i) {
        char path[896];
        snprintf(path, sizeof(path), "%s/%s %03d.png", folder, day, i + 1);
        CHECK(handOver() && !strcmp(given[i], path) && !checkPicture(path));
        ticks += 500;
        CHECK(!pictureResult() && picturesPending() == 1);
        answer(1);
        CHECK(!pictureResult() && picturesPending() == 1); /* asked just now */
        if (i) {
            CHECK(!notes(1000, saved, NULL) && !pictureResult());
        } else {
            ticks += 500;
            result = pictureResult();
            CHECK(result && !strcmp(result, saved) && !pictureResult() && !notes(1000, NULL, NULL));
        }
        CHECK(!picturesPending());
    }

    /* It does not: the picture goes into the save folder, whole and beside
     * the others there. */
    CHECK(handOver());
    answer(-1);
    CHECK(!notes(1000, kept, NULL) && !picturesPending());
    CHECK(!checkPicture(file[0]) && !SDL_GetPathInfo(given[2], NULL));

    /* No answer in 20 seconds of the game: an hour away does not count. The
     * question comes twice a second, not at each vblank. */
    CHECK(handOver());
    ticks += 500;
    pictureVBlank();
    int before = asked;
    for (int i = 0; i < 100; ++i) {
        pictureVBlank();
        CHECK(!pictureResult() && picturesPending() == 1);
    }
    CHECK(asked == before);
    ticks += 3600000;
    CHECK(!notes(19000, NULL, NULL) && asked == before + 38);
    CHECK(picturesPending() == 1 && !checkPicture(given[3]));
    CHECK(!notes(1500, kept, NULL) && !picturesPending());
    CHECK(!checkPicture(file[1]) && !SDL_GetPathInfo(given[3], NULL));

    /* An answer that comes after all is not the next picture's. */
    apart = 1; /* (and the way into the save folder is a copy) */
    CHECK(handOver());
    answer(1);
    CHECK(!notes(1000, NULL, NULL) && picturesPending() == 1);
    answer(-1);
    CHECK(!notes(1000, kept, NULL) && !checkPicture(file[2]) && !SDL_GetPathInfo(given[4], NULL));
    apart = 0;

    /* Two on their way: two answers, the notes in the pictures' order. */
    for (int i = 0; i < 2; ++i) {
        CHECK(handOver() && !pictureBusy() && handOver() && picturesPending() == 2);
        CHECK(pictureBusy() && !notes(20, "Two pictures are still being saved", NULL));
        CHECK(!pictureSave(copy(), W, H) && !notes(20, "Two pictures are still being saved", NULL));
        answer(i ? 1 : -1);
        answer(i ? -1 : 1);
        CHECK(!notes(1000, i ? saved : kept, i ? kept : saved) && !checkPicture(file[3 + i]));
    }

    /* An answer is taken once, also while nobody asks for the result. */
    CHECK(handOver());
    answer(1);
    ticks += 500;
    CHECK(!picturesPending() && handOver());
    answer(-1);
    ticks += 500;
    CHECK(!finish(0) && !notes(40, saved, kept) && !checkPicture(file[5]));

    /* The activity does not even take the file. */
    refuses = 1;
    CHECK(pictureSave(copy(), W, H) && !finish(1) && !notes(20, kept, NULL) && !checkPicture(file[6]));
    refuses = 0;

    /* Nor is there a save folder: the picture stays where it is. */
    CHECK(SDL_RenamePath(pictures, aside) && SDL_SaveFile(pictures, "in the way", 10));
    CHECK(handOver());
    answer(-1);
    CHECK(!notes(1000, failed, NULL) && !checkPicture(given[11]));
    CHECK(SDL_RemovePath(pictures) && SDL_RenamePath(aside, pictures));

    /* A file that is not whole is not handed over. */
    failWrite = 1;
    CHECK(pictureSave(copy(), W, H) && !finish(1) && !notes(1000, failed, NULL) && gives == 12);
    failWrite = 0;

    /* Without the cache folder: into the save folder at once. */
    for (int i = 0; i < 2; ++i) {
        cache = i ? other : NULL;
        CHECK(pictureSave(copy(), W, H) && !finish(1) && gives == 12 && !checkPicture(file[7 + i]));
        result = pictureResult();
        CHECK(result && strstr(result, "Saved pictures/") == result);
    }
    cache = folder;
    size_t length;
    char* keep = SDL_LoadFile(other, &length);
    CHECK(keep && length == 4 && !memcmp(keep, "keep", 4));
    SDL_free(keep);

    /* A larger one: the note says how large it got. */
    for (int i = 0; i < 2; ++i) {
        CHECK(pictureSaveSized(copy(), W, H) && handed());
        answer(1);
        if (i) {
            CHECK(!notes(1000, "Picture saved to the gallery (13 x 17)", NULL) && !pictureResult());
        } else {
            ticks += 500;
            result = pictureResult();
            CHECK(result && !strcmp(result, "Saved 13 by 17 to the gallery") && !pictureResult());
        }
    }

    /* The game's end waits for the answer. */
    CHECK(handOver());
    answer(1);
    pictureWriteQuit();
    CHECK(!writer.thread && !writer.first && !SDL_GetPathInfo(given[14], NULL));

    /* But not for long: the activity's file stays, one that is still being
     * written goes. */
    memset(&writer, 0, sizeof(writer));
    CHECK(handOver() && pictureSave(copy(), W, H));
    Picture* unfinished = writer.last;
    CHECK(!SDL_GetPathInfo(unfinished->path, NULL) && SDL_GetPathInfo(unfinished->tmp, NULL));
    Uint64 start = ticks;
    pictureWriteQuit();
    CHECK(ticks - start == 2500 && !checkPicture(given[15]));
    CHECK(!SDL_GetPathInfo(unfinished->path, NULL) && !SDL_GetPathInfo(unfinished->tmp, NULL));
    SDL_SignalSemaphore(gate);
    return 0;
}
#endif

int main(int argc, char** argv) {
    CHECK(argc == 2);
    char dir[640], data[640], file[8][896], day[64];
    snprintf(dir, sizeof(dir), "%s/album", argv[1]);
    snprintf(data, sizeof(data), "%s/saves", argv[1]);
    CHECK(testSetEnv("XG_DATA_DIR", data) == 0 && testSetEnv("XG_PICTURE_DIR", dir) == 0);
    CHECK(SDL_CreateDirectory(dir));
    SDL_Time now;
    SDL_DateTime date;
    CHECK(SDL_GetCurrentTime(&now) && SDL_TimeToDateTime(now, &date, true));
    snprintf(day, sizeof(day), "Xenogears %04d-%02d-%02d", date.year, date.month, date.day);
    for (int i = 0; i < 8; ++i) snprintf(file[i], sizeof(file[i]), "%s/%s %03d.png", dir, day, i);
    for (size_t i = 0; i < sizeof(pattern); ++i) pattern[i] = (uint8_t)(i * 13 + i / 7);
    gate = SDL_CreateSemaphore(0);
    CHECK(gate);
    char label[96];
    const char* home = SDL_GetUserFolder(SDL_FOLDER_HOME);
    if (home) {
        pictureLabel(label, sizeof(label), home, 0);
        CHECK(!strcmp(label, "Xenogears"));
        pictureLabel(label, sizeof(label), home, 1);
        CHECK(!label[0]);
    }
    CHECK(pictureSave(copy(), W, H));
    /* A crash at the gate can strand only a staging file. */
    CHECK(!SDL_GetPathInfo(file[1], NULL) && SDL_GetPathInfo(writer.last->tmp, NULL));
    CHECK(finish(1) == 0 && !checkPicture(file[1]));
    const char* result = pictureResult();
    CHECK(result && strstr(result, "Saved ") == result && strstr(result, "001.png") && !strstr(result, argv[1]));
    CHECK(!pictureResult());
    CHECK(SDL_SaveFile(file[3], "keep", 4));
    CHECK(!pictureBusy() && !pictureResult());
    CHECK(pictureSave(copy(), W, H) && !pictureBusy() && pictureSaveSized(copy(), W, H) && picturesPending() == 2);
    CHECK(pictureBusy());
    CHECK(!SDL_GetPathInfo(file[4], NULL) && !SDL_GetPathInfo(file[5], NULL));
    result = pictureResult();
    CHECK(result && !strcmp(result, "Two pictures are still being saved") && !pictureResult());
    CHECK(!pictureSaveSized(NULL, 0, 0));
    result = pictureResult();
    CHECK(result && !strcmp(result, "The picture could not be saved") && !pictureResult());
    CHECK(!pictureSave(copy(), W, H));
    result = pictureResult();
    CHECK(result && !strcmp(result, "Two pictures are still being saved"));
    CHECK(!pictureResult() && !notices);
    CHECK(finish(2) == 0);
    CHECK(!checkPicture(file[4]) && !checkPicture(file[5]));
    CHECK(!SDL_GetPathInfo(file[2], NULL));
    size_t length;
    char* keep = SDL_LoadFile(file[3], &length);
    CHECK(keep && length == 4 && !memcmp(keep, "keep", 4));
    SDL_free(keep);
    pictureVBlank();
    CHECK(notices == 1 && strstr(note, "Picture saved: ") == note && strstr(note, "004.png"));
    result = pictureResult();
    CHECK(result && strstr(result, "Saved 13 by 17: ") == result && strstr(result, "005.png"));
    pictureVBlank();
    CHECK(notices == 1 && !pictureResult());
    CHECK(!pictureSave(NULL, 0, 0));
    result = pictureResult();
    CHECK(result && !strcmp(result, "The picture could not be saved") && !pictureResult());

    /* A file in the way also works when the test can write read-only folders. */
    CHECK(testSetEnv("XG_PICTURE_DIR", file[3]) == 0);
    CHECK(pictureSave(copy(), W, H) && !finish(1));
    snprintf(file[0], sizeof(file[0]), "%s/pictures/%s 001.png", data, day);
    CHECK(!checkPicture(file[0]));
    result = pictureResult();
    CHECK(result && strstr(result, "pictures/") && !strstr(result, argv[1]));

    CHECK(pictureSaveSized(copy(), W, H) && !finish(1));
    pictureVBlank();
    CHECK(notices == 2 && strstr(note, "Picture saved (13 x 17): ") == note && strstr(note, "002.png"));
    CHECK(!pictureResult());

    CHECK(testSetEnv("XG_PICTURE_DIR", dir) == 0);
    char old[1024];
    snprintf(old, sizeof(old), "%s.tmp", file[6]);
    failWrite = 1;
    CHECK(pictureSave(copy(), W, H) && !finish(1));
    CHECK(!SDL_GetPathInfo(file[6], NULL) && !SDL_GetPathInfo(old, NULL));
    pictureVBlank();
    CHECK(notices == 3 && !strcmp(note, "The picture could not be saved") && !pictureResult());
    failWrite = 0;
    /* Someone creates the final name after we have taken the staging
     * name. Even the last-resort copy must leave that picture alone. */
#ifndef _WIN32
    int errors[] = {0, EOPNOTSUPP, EPERM};
    for (size_t i = 0; i < SDL_arraysize(errors); ++i) {
        noLinks = errors[i];
        if (noLinks) {
            CHECK(pictureSave(copy(), W, H) && !SDL_GetPathInfo(file[6], NULL) && !finish(1));
            result = pictureResult();
            CHECK(result && strstr(result, "006.png") && !checkPicture(file[6]));
            CHECK(SDL_RemovePath(file[6]));
        }
#else
    {
#endif
        CHECK(pictureSave(copy(), W, H) && SDL_SaveFile(file[6], "other", 5));
        CHECK(!finish(1) && !SDL_GetPathInfo(old, NULL));
        result = pictureResult();
        CHECK(result && !strcmp(result, "The picture could not be saved"));
        keep = SDL_LoadFile(file[6], &length);
        CHECK(keep && length == 5 && !memcmp(keep, "other", 5));
        SDL_free(keep);
        CHECK(SDL_RemovePath(file[6]));
    }
#ifndef _WIN32
    noLinks = 0;
#endif
    /* A stranded temporary file belongs to someone else. */
    CHECK(SDL_SaveFile(old, "old", 3));
    CHECK(pictureSave(copy(), W, H) && picturesPending() == 1);
    SDL_SignalSemaphore(gate);
    pictureWriteQuit();
    CHECK(!picturesPending() && !checkPicture(file[7]) && !SDL_GetPathInfo(file[6], NULL));
    keep = SDL_LoadFile(old, &length);
    CHECK(keep && length == 3 && !memcmp(keep, "old", 3));
    SDL_free(keep);
#if PICTURE_GALLERY
    if (galleryTest(argv[1], data, day)) return 1; /* the writer may still be at the gate */
#else
    SDL_DestroySemaphore(gate);
#endif
    printf("picturefiletest: %d checks passed\n", checks);
    return 0;
}
