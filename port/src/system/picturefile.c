/* The game thread chooses a name and keeps the results in order. One
 * writer takes the pixels, even while the game clock stands still. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE 1 /* renameat2 */
#endif
#include "picturefile.h"

#include <SDL3/SDL.h>
#include <errno.h>
#include <limits.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cores.h"
#include "env.h"
#include "filewrite.h"
#include "gpu/gpu_internal.h"
#include "settings.h"
#include "ui/l10n.h"

/* On a phone a picture goes to the gallery: written into the app's cache
 * folder, then handed to the activity (android.h), which copies it and
 * answers. test/picturefiletest.c is built with this part on a computer
 * too and answers for the activity. */
#ifndef PICTURE_GALLERY
#ifdef __ANDROID__
#define PICTURE_GALLERY 1
#else
#define PICTURE_GALLERY 0
#endif
#endif
#if PICTURE_GALLERY
#include "android.h"
#endif

typedef struct Picture {
    uint8_t* rgb;
    int w, h, sized;
    char* path;
    char* tmp;
    FILE* file;
    char name[192]; /* the folder and file for the notice, never the path to them */
    atomic_int claimed; /* either the writer publishes, or quit discards the temporary file */
    atomic_int result;
    struct Picture* next;
#if PICTURE_GALLERY
    atomic_int gallery; /* how far it is on its way there; 0: it stays in its folder */
    int asked;          /* how often the game thread asked for its answer */
#endif
} Picture;

#if PICTURE_GALLERY
/* Being written; the activity has it and owes an answer; the gallery did
 * not take it, and the writer moves it into the save folder. */
enum { OFFERED = 1, OWED, KEEP };
/* Results beside 1 and -1: the gallery has it; it is in the save folder. */
enum { IN_GALLERY = 2, KEPT };
#endif

static struct {
    SDL_Thread* thread;
    SDL_Semaphore* work;
    /* One producer, one consumer. The semaphore hands a slot to the
     * writer, decrementing pending gives it back. Only the game thread
     * links pictures and removes them after the result is set. A picture
     * for the gallery stays pending until its answer and takes a slot once
     * more when it has to go into the save folder instead. */
    Picture* slots[2];
    int put;
    atomic_int pending, stop;
    Picture *first, *last;
    unsigned failed, busy;
} writer;

typedef struct {
    char prefix[48];
    unsigned highest;
} Day;

static SDL_EnumerationResult SDLCALL countName(void* user, const char* dir, const char* name) {
    Day* day = user;
    (void)dir;
    size_t n = strlen(day->prefix);
    if (!strncmp(name, day->prefix, n) && name[n] >= '0' && name[n] <= '9') {
        char* end;
        unsigned long number = strtoul(name + n, &end, 10);
        if (!strcmp(end, ".png") && number > day->highest && number <= UINT_MAX) day->highest = (unsigned)number;
    }
    return SDL_ENUM_CONTINUE;
}

static void discard(Picture* p) {
    SDL_free(p->tmp);
    SDL_free(p->path);
    free(p->rgb);
    free(p);
}

static int reserve(Picture* p, const char* dir, const char* label, Day day) {
    if (!SDL_CreateDirectory(dir) || !SDL_EnumerateDirectory(dir, countName, &day)) return 0;
    while (day.highest < UINT_MAX) {
        char file[80];
        snprintf(file, sizeof(file), "%s%03u.png", day.prefix, ++day.highest);
        if (SDL_asprintf(&p->path, "%s/%s", dir, file) < 0) return 0;
        /* The staging name reserves this number. A crash cannot leave
         * an empty PNG, and another writer may still win the final name. */
        int taken = 0;
        if (SDL_asprintf(&p->tmp, "%s.tmp", p->path) >= 0) {
            p->file = writeExclusive(p->tmp, 0666);
            if (p->file) {
                if (!SDL_GetPathInfo(p->path, NULL)) {
                    snprintf(p->name, sizeof(p->name), "%s%s%s", label, *label ? "/" : "", file);
                    return 1;
                }
                fclose(p->file);
                writeRemoveStage(p->tmp);
                taken = 1;
            } else {
                taken = errno == EEXIST;
            }
        }
        SDL_free(p->path);
        SDL_free(p->tmp);
        p->path = p->tmp = NULL;
        if (!taken) return 0;
    }
    return 0;
}

static size_t folderLength(const char* path) {
    size_t n = strlen(path);
    while (n && strchr("/\\", path[n - 1])) --n;
    return n;
}

/* Only the last folder, and never the name of the home folder. */
static void pictureLabel(char* label, size_t size, const char* pictures, int override) {
    const char* home = SDL_GetUserFolder(SDL_FOLDER_HOME);
    size_t end = folderLength(pictures), start = end;
    while (start && !strchr("/\\", pictures[start - 1])) --start;
    size_t homeEnd = home ? folderLength(home) : 0, user = homeEnd;
    while (user && !strchr("/\\", home[user - 1])) --user;
    if (!homeEnd || !end || (end - start == homeEnd - user && !SDL_strncasecmp(home + user, pictures + start, end - start)) ||
        end - start + sizeof("/Xenogears") > size) {
        start = end;
    }
    snprintf(label, size, "%.*s%s", (int)(end - start), pictures + start,
             override ? "" : start == end ? "Xenogears" : "/Xenogears");
}

#if PICTURE_GALLERY
/* The gallery empties the cache folder, so within one run the numbers go
 * on from the last one given, not only from the files there. */
static int galleryName(Picture* p, Day day) {
    static Day given;
    const char* folder = androidPictureFolder();
    if (!folder) return 0;
    if (strcmp(given.prefix, day.prefix)) given = day;
    if (!reserve(p, folder, "", given)) return 0;
    countName(&given, folder, p->name);
    p->gallery = OFFERED;
    return 1;
}
#endif

static int namePicture(Picture* p) {
    SDL_Time now;
    SDL_DateTime date;
    if (!SDL_GetCurrentTime(&now) || !SDL_TimeToDateTime(now, &date, true)) return 0;
    Day day = {0};
    snprintf(day.prefix, sizeof(day.prefix), "Xenogears %04d-%02d-%02d ", date.year, date.month, date.day);
    const char* override = envText("XG_PICTURE_DIR");
#if PICTURE_GALLERY
    if (!override && galleryName(p, day)) return 1;
    const char* pictures = override;
#else
    const char* pictures = override ? override : SDL_GetUserFolder(SDL_FOLDER_PICTURES);
#endif
    char* dir = NULL;
    int ok = 0;
    if (pictures && SDL_asprintf(&dir, "%s%s", pictures, override ? "" : "Xenogears") >= 0) {
        char label[96];
        pictureLabel(label, sizeof(label), pictures, override != NULL);
        ok = reserve(p, dir, label, day);
        SDL_free(dir);
    }
    if (!ok) {
        char* saves = userFolder();
        if (saves && SDL_asprintf(&dir, "%spictures", saves) >= 0) {
            ok = reserve(p, dir, "pictures", day);
            SDL_free(dir);
        }
        SDL_free(saves);
    }
    return ok;
}

#if PICTURE_GALLERY || !defined(_WIN32)
static int copyPicture(const char* from, FILE* file) {
    SDL_IOStream* src = SDL_IOFromFile(from, "rb");
    int ok = 0;
    if (src) {
        uint8_t buf[16384];
        size_t n;
        while ((n = SDL_ReadIO(src, buf, sizeof buf)) != 0) {
            if (fwrite(buf, 1, n, file) != n) break;
        }
        ok = !n && SDL_GetIOStatus(src) == SDL_IO_STATUS_EOF;
        if (!SDL_CloseIO(src)) ok = 0;
    }
    return writeFlushClose(file) && ok;
}
#endif

static int publishPicture(const char* tmp, const char* path) {
    if (writePublishNew(tmp, path)) return 1;
#ifndef _WIN32
    /* Some volumes (e.g. FAT without exclusive rename) cannot give a
     * whole file a new name atomically. Only here is the final copy
     * visible while it is written. Never truncate an existing picture. */
    if (errno != EEXIST) {
        FILE* file = writeExclusive(path, 0666);
        if (file) {
            int ok = copyPicture(tmp, file);
            SDL_RemovePath(ok ? tmp : path);
            return ok;
        }
    }
#endif
    return 0;
}

#if PICTURE_GALLERY
/* The writer's last work on a picture the gallery did not take: into
 * "pictures" in the save folder, under a number free there. The file in the
 * cache folder stays until the other is whole. */
static void keepPicture(Picture* p) {
    Picture kept = {0};
    Day day = {0};
    snprintf(day.prefix, sizeof(day.prefix), "%.*s", (int)(strrchr(p->name, ' ') + 1 - p->name), p->name);
    char *saves = userFolder(), *dir = NULL;
    int ok = 0;
    if (saves && SDL_asprintf(&dir, "%spictures", saves) >= 0 && reserve(&kept, dir, "pictures", day)) {
        /* A phone may count the space of the two folders apart, and
         * refuse to rename a file from one into the other. In that case
         * copy into the reserved file before publishing in its folder. */
        if (writePublishNew(p->path, kept.path)) {
            ok = 1;
            fclose(kept.file);
            writeRemoveStage(kept.tmp);
        } else {
            ok = copyPicture(p->path, kept.file) && publishPicture(kept.tmp, kept.path);
            if (ok) SDL_RemovePath(p->path);
            else writeRemoveStage(kept.tmp);
        }
    }
    SDL_free(kept.tmp);
    SDL_free(kept.path);
    SDL_free(dir);
    SDL_free(saves);
    p->result = ok ? KEPT : -1;
    --writer.pending;
}
#endif

static int SDLCALL writePictures(void* unused) {
    (void)unused;
    int take = 0;
    for (;;) {
        SDL_WaitSemaphore(writer.work);
        if (writer.stop) return 0;
        Picture* p = writer.slots[take];
        take ^= 1;
#if PICTURE_GALLERY
        if (p->gallery == KEEP) {
            keepPicture(p);
            continue;
        }
#endif
        int ok = pngWriteFile(p->file, p->tmp, p->w, p->h, p->rgb);
        if (!writeFlushClose(p->file)) ok = 0;
        if (atomic_exchange(&p->claimed, 1)) return 0; /* quit took the name */
        if (ok) ok = publishPicture(p->tmp, p->path);
        if (!ok) writeRemoveStage(p->tmp);
        free(p->rgb);
        p->rgb = NULL;
#if PICTURE_GALLERY
        if (ok && p->gallery) {
            if (androidPictureSave(p->path)) p->gallery = OWED; /* the game thread's from here on */
            else keepPicture(p);
            continue;
        }
#endif
        p->result = ok ? 1 : -1;
        --writer.pending;
    }
}

static int startWriter(void) {
    if (writer.stop) return 0;
    if (writer.thread) return 1;
    writer.work = SDL_CreateSemaphore(0);
    if (!writer.work) return 0;
    writer.thread = hostThreadCreate(writePictures, "picture", NULL);
    if (!writer.thread) SDL_DestroySemaphore(writer.work);
    return writer.thread != NULL;
}

#if PICTURE_GALLERY
/* The answers the activity owes, asked for twice a second by the clock.
 * They come in the order the pictures were handed over, so one for a
 * picture given up on (late) is dropped before the next picture's. Giving
 * up takes 40 questions without an answer: 20 seconds in which the game
 * ran. While the app is away nobody asks, and its copy may stand still. */
static void askGallery(void) {
    static Uint64 last;
    static int late;
    Uint64 now = SDL_GetTicks();
    if (now - last < 500) return;
    last = now;
    int answer = 1; /* 0: there are no more this time */
    for (Picture* p = writer.first; p; p = p->next) {
        if (p->gallery != OWED || p->result) continue;
        if (answer) answer = androidPictureTake();
        for (; answer && late; --late) answer = androidPictureTake();
        if (answer > 0) {
            p->result = IN_GALLERY;
            --writer.pending;
        } else if (answer || ++p->asked > 40) {
            if (!answer) {
                ++late;
                fprintf(stderr, "picture: no answer from the gallery\n");
            }
            p->gallery = KEEP;
            writer.slots[writer.put] = p;
            writer.put ^= 1;
            SDL_SignalSemaphore(writer.work);
        }
    }
}
#endif

int picturesPending(void) {
#if PICTURE_GALLERY
    askGallery();
#endif
    return writer.pending;
}

int pictureBusy(void) {
    if (picturesPending() < 2) return 0;
    ++writer.busy;
    return 1;
}

static int save(uint8_t* rgb, int w, int h, int sized) {
    if (rgb && picturesPending() == 2) {
        ++writer.busy;
        free(rgb);
        return 0;
    }
    Picture* p = calloc(1, sizeof(*p));
    if (!p || !rgb || w <= 0 || h <= 0 || (int64_t)w * h > 64000000 ||
        !startWriter() || !namePicture(p)) {
        if (p) discard(p);
        ++writer.failed;
        free(rgb);
        return 0;
    }
    p->rgb = rgb;
    p->w = w;
    p->h = h;
    p->sized = sized;
    if (writer.last) writer.last->next = p;
    else writer.first = p;
    writer.last = p;
    writer.slots[writer.put] = p;
    writer.put ^= 1;
    ++writer.pending;
    SDL_SignalSemaphore(writer.work);
    return 1;
}

int pictureSave(uint8_t* rgb, int w, int h) {
    return save(rgb, w, h, 0);
}

int pictureSaveSized(uint8_t* rgb, int w, int h) {
    return save(rgb, w, h, 1);
}

static const char* nextResult(int notice) {
    static char line[256];
    const char* failed = N_("The picture could not be saved");
    const char* message;
#if PICTURE_GALLERY
    askGallery();
#endif
    if (writer.busy) {
        --writer.busy;
        message = N_("Two pictures are still being saved");
    } else if (writer.failed) {
        --writer.failed;
        message = failed;
    } else {
        Picture* p = writer.first;
        if (!p || !p->result) return NULL;
        writer.first = p->next;
        if (!writer.first) writer.last = NULL;
        message = failed;
#if PICTURE_GALLERY
        if (p->result == IN_GALLERY && !p->sized) {
            message = N_("Picture saved to the gallery");
        } else if (p->result == KEPT) {
            message = N_("The gallery did not take the picture; it is in the game's own folder");
        } else
#endif
        if (p->result > 0) {
            if (p->sized) {
                const char* saved = N_("Picture saved (%d x %d): %s");
#if PICTURE_GALLERY
                if (p->result == IN_GALLERY) saved = N_("Picture saved to the gallery (%d x %d)"); /* no name */
#endif
                if (notice) presentNotice(saved, p->w, p->h, p->name);
                else snprintf(line, sizeof(line), l10nText(saved), p->w, p->h, p->name);
            } else {
                const char* saved = N_("Picture saved: %s");
                if (notice) presentNoticeValue(saved, p->name, NULL);
                else snprintf(line, sizeof(line), l10nText(saved), p->name);
            }
            discard(p);
            return notice ? NULL : line;
        }
        discard(p);
    }
    if (!notice) return l10nText(message);
    presentNoticeText(message, NULL);
    return NULL;
}

const char* pictureResult(void) {
    return nextResult(0);
}

void pictureVBlank(void) {
    static int checked, times;
    static unsigned at;
    if (!checked) {
        checked = 1;
        const char* s = envText("XG_PICTURE_AT");
        if (s && *s >= '0' && *s <= '9') {
            char* end;
            errno = 0;
            unsigned long n = strtoul(s, &end, 10);
            if (!*end) times = 1;
            else if (!strcmp(end, ",1") || !strcmp(end, ",2") || !strcmp(end, ",4")) times = end[1] - '0';
            if (!errno && n && n <= UINT_MAX) at = (unsigned)n;
        }
    }
    nextResult(1);
    if (at && times && at == gpuPictureVBlank()) {
        at = 0;
        int w = 0, h = 0;
        uint8_t* rgb = gpuPictureTake(times, &w, &h);
        pictureSave(rgb, w, h);
    }
}

void pictureWriteQuit(void) {
    if (!writer.thread || writer.stop) return;
    Uint64 start = SDL_GetTicks();
    while (picturesPending() && SDL_GetTicks() - start < 2500) SDL_Delay(1);
    writer.stop = 1;
    SDL_SignalSemaphore(writer.work);
    if (picturesPending()) {
        for (Picture* p = writer.first; p; p = p->next) {
#if PICTURE_GALLERY
            if (p->gallery > OFFERED) continue; /* its file is whole; a later start clears it (PictureSave.clean) */
#endif
            if (!atomic_exchange(&p->claimed, 1)) writeRemoveStage(p->tmp);
        }
        SDL_DetachThread(writer.thread);
        return;
    }
    SDL_WaitThread(writer.thread, NULL);
    SDL_DestroySemaphore(writer.work);
    writer.thread = NULL;
    while (writer.first) {
        Picture* p = writer.first;
        writer.first = p->next;
        discard(p);
    }
    writer.last = NULL;
}
