/*
 * The movies' video from another image of the same release (movievideo.h,
 * xg-ga3x): a translation patch that subtitled the movies changes the movie
 * files' sectors on the player's patched copy. The game still runs from the
 * verified discs; while video_player streams a movie, the drive hands it the
 * chosen image's sectors of the same movie instead (drive.c readSector).
 *
 * Measured on the player-side patches (xg-ga3x notes): SadNES
 * cITy's Italian video patches (English or Japanese audio), Romhack
 * Hispano's Spanish "con videos" edition and Helsionium's German subtitle the
 * same eleven movies (US Disc 1 movies 1, 2, 5-9, 13; Disc 2 0, 4, 8);
 * Atelier's French 1.1 changes Disc 1 movie 13. Every one keeps the movie's
 * place, sector count, frame count and XA channel, but a re-encoded frame
 * can take a sector more or less than the original's: frames drift later by
 * up to 77 sectors (Disc 2 movie 0), Helsionium's Disc 1 movie 8 sits one
 * sector earlier, and a few movies lack a frame (SadNES's English-audio
 * Disc 1 movie 2 ends at frame 369 of 370). So a movie is read from the
 * source as a whole, in its own order, never sector for sector:
 *   - a read run from the movie's first sector starts at the source movie's
 *     first sector; one from inside the movie (a field scene that plays part
 *     of it from a sector offset, the player's stall recovery, a resume after
 *     a pause) starts at the source sector of the same STR frame, found by
 *     the frame numbers in the sectors' headers;
 *   - each sector of the run is the source's next one; its sync and header
 *     (the MSF) stay the running disc's, so the stream's places
 *     (StGetBackloc) and the drive's are the running disc's;
 *   - past the source movie's end, the running disc's sectors from its frame
 *     after the source's last one (a frame the patch dropped; with all frames
 *     there, the next file, as the original reads on). A source shorter than
 *     the running movie with no whole frame near its end: the running disc's
 *     sectors from the same place on.
 * A source's XA sectors come along (a patch's own audio; SadNES's "audio
 * giapponese" patches carry the Japanese); Japanese cutscene audio
 * (regional.c) replaces them afterwards as it replaces the running disc's.
 * 737's Chinese (JP discs) leaves every movie byte as it was.
 */
#include "movievideo.h"
#include "regional.h"
#include "cd_internal.h"
#include "system/settings.h"
#include "../system/savestate.h"

#include <SDL3/SDL.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* system/gametext.c (weak: programs that link this file without it): the
 * game text's language is a text image pair when its dialogue source is
 * GT_SOURCE_IMAGE (2). */
extern int gameTextSource(int category) __attribute__((weak));
extern int netplayActive(void) __attribute__((weak));

#define RAW 2352
#define XA_FORM2 2336 /* a movie file's size counts 2336 bytes a sector */
#define FIND_SPAN 64  /* sectors scanned for a frame's first sector */

static uint32_t le32(const uint8_t* p) {
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* ---- the settings ---- */

static void describe(void) {
    static int done;
    if (done) return;
    done = 1;
    settingsDescribe("movie_video", "movie_video: language (the game text's patched images, when that language is "
                                    "a text image pair), original, or image (movie_image1/2): whose movie video plays");
    settingsDescribe("movie_image1", "movie_image1: Disc 1 image whose movies play with movie_video=image (read-only)");
    settingsDescribe("movie_image2", "movie_image2: Disc 2 image whose movies play with movie_video=image (read-only)");
}

int movieVideoMode(void) {
    const char* v = settingsGet("movie_video");
    if (v && !strcmp(v, "original")) return MOVIE_VIDEO_ORIGINAL;
    if (v && !strcmp(v, "image")) return MOVIE_VIDEO_IMAGE;
    return MOVIE_VIDEO_LANGUAGE;
}

void movieVideoStageMode(int mode) {
    describe();
    settingsSet("movie_video", mode == MOVIE_VIDEO_ORIGINAL ? "original" : mode == MOVIE_VIDEO_IMAGE ? "image" : "language");
}

void movieVideoSetMode(int mode) {
    movieVideoStageMode(mode);
    settingsSave();
}

const char* movieVideoImage(int disc) {
    char key[32];
    snprintf(key, sizeof(key), "movie_image%d", disc);
    const char* p = settingsGet(key);
    return p ? p : "";
}

void movieVideoSetImages(const char* disc1, const char* disc2) {
    describe();
    settingsSet("movie_image1", disc1 ? disc1 : "");
    settingsSet("movie_image2", disc2 ? disc2 : "");
    settingsSet("movie_video", "image");
    settingsSave();
}

static int viewerTrack = -1;
void movieVideoCaptionTrack(int track) { viewerTrack = track; }

const char* movieVideoSource(int disc) {
    if (disc != 1 && disc != 2) return NULL;
    /* Both sides of a match play the movies the same way. */
    if (netplayActive && netplayActive()) return NULL;
    /* The port's captions go over the original video. */
    if (viewerTrack >= 0 ? viewerTrack : regionalSubtitlesEnabled()) return NULL;
    char key[32];
    switch (movieVideoMode()) {
    case MOVIE_VIDEO_ORIGINAL:
        return NULL;
    case MOVIE_VIDEO_IMAGE:
        snprintf(key, sizeof(key), "movie_image%d", disc);
        break;
    default:
        if (!gameTextSource || gameTextSource(0) != 2) return NULL;
        snprintf(key, sizeof(key), "text_image%d", disc);
        break;
    }
    const char* p = settingsGet(key);
    return p && *p ? p : NULL;
}

/* ---- an image's movie directory ---- */

typedef struct {
    CdDisc* image;
    CdImageInfo info;
    int first, count; /* the movie directory: its header's table index, its clips */
    uint8_t table[CD_FILE_TABLE_BYTES];
    uint8_t dirs[CD_DIRECTORY_BYTES];
} Movies;

static int readMovies(Movies* m, char* why, size_t size) {
    if (!cdReadImageIndex(m->image, 1, &m->info, m->table, m->dirs, why, size)) return 0;
    int dir = m->dirs[2 * 0x19] | m->dirs[2 * 0x19 + 1] << 8;
    m->first = dir - 1;
    if (m->first < 0 || m->first >= CD_FILE_TABLE_BYTES / 7) return 0;
    m->count = -(int32_t)le32(m->table + 7 * m->first + 3);
    /* The header and its clips all before the table's terminator (an image's
     * directory can name its last entry). */
    return m->count >= 1 && m->count <= 32 && m->first + 1 + m->count <= m->info.entries;
}

static int clipOf(const Movies* m, int clip, int* lba, int* sectors) {
    if (clip < 0 || clip >= m->count) return 0;
    const uint8_t* e = m->table + 7 * (m->first + 1 + clip);
    *lba = e[0] | e[1] << 8 | e[2] << 16;
    *sectors = (int32_t)le32(e + 3) / XA_FORM2;
    return *sectors > 0;
}

static const char* runningRegion(void) {
    return cdDiscIsJapanese() ? "JP" : "US";
}

/* ---- the source image (host: reopened from the settings) ---- */

typedef struct {
    Movies movies;
    char path[4096];
    int failed; /* `path` was tried and is not usable */
} Source;
static Source sources[2];

static Source* source(int disc) {
    const char* path = movieVideoSource(disc);
    if (path == NULL) return NULL;
    Source* s = &sources[disc - 1];
    if (!strcmp(s->path, path)) return s->failed ? NULL : s;
    if (s->movies.image) discClose(s->movies.image);
    memset(s, 0, sizeof(*s));
    snprintf(s->path, sizeof(s->path), "%s", path);
    char why[256] = "";
    s->movies.image = discOpen(path);
    if (s->movies.image == NULL || !readMovies(&s->movies, why, sizeof(why)) || s->movies.info.disc != disc ||
        strcmp(s->movies.info.region, runningRegion())) {
        if (s->movies.image) discClose(s->movies.image);
        s->movies.image = NULL;
        s->failed = 1;
        fprintf(stderr, "movievideo: Disc %d movies stay the disc's: %s is not a %s Disc %d image%s%s\n", disc, path,
                runningRegion(), disc, why[0] ? ": " : "", why);
        return NULL;
    }
    return s;
}

/* ---- STR frames ---- */

typedef int (*Reader)(void* ctx, int lba, uint8_t raw[RAW]);
static int readSource(void* ctx, int lba, uint8_t raw[RAW]) {
    return discRead((CdDisc*)ctx, lba, raw);
}
static int readRunning(void* ctx, int lba, uint8_t raw[RAW]) {
    (void)ctx;
    return cdReadRawSector(lba, raw);
}

/* A movie's video sector: its frame number and its sector in the frame.
 * Audio (XA) and other sectors: 0. */
static int strSector(const uint8_t* raw, int* frame, int* sector) {
    if (raw[15] != 2 || (raw[18] & 0x44) == 0x44) return 0;
    const uint8_t* h = raw + 24;
    if ((h[0] | h[1] << 8) != 0x0160) return 0;
    *sector = h[4] | h[5] << 8;
    *frame = (int)le32(h + 8);
    return 1;
}

/* The first video sector at or after `lba`, before `end`, within
 * FIND_SPAN sectors: 1 with its place and frame. */
static int nextVideo(Reader read, void* ctx, int lba, int end, int* at, int* frame) {
    uint8_t raw[RAW];
    int sector;
    for (int p = lba; p < end && p < lba + FIND_SPAN; p++) {
        if (read(ctx, p, raw) && strSector(raw, frame, &sector)) {
            *at = p;
            return 1;
        }
    }
    return 0;
}

/* The first sector of the first frame numbered `target` or later in
 * [begin, end) (frames rise along a movie); -1 if none. */
static int frameStart(Reader read, void* ctx, int begin, int end, int target) {
    int lo = begin, hi = end;
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2, at, frame;
        if (!nextVideo(read, ctx, mid, end, &at, &frame) || frame >= target) hi = mid;
        else lo = at + 1;
    }
    uint8_t raw[RAW];
    for (int p = lo; p < end && p < lo + FIND_SPAN; p++) {
        int frame, sector;
        if (read(ctx, p, raw) && strSector(raw, &frame, &sector) && sector == 0 && frame >= target) return p;
    }
    return -1;
}

/* The last whole frame in [begin, end) (its sectors in order, as the stream
 * takes them); 0 if none near its end. A patch whose movie came out shorter
 * leaves the original's last sectors behind its own: SadNES's English-audio
 * Disc 1 movie 2 ends with sectors 3-8 of the original's frame 370. */
static int lastFrame(Reader read, void* ctx, int begin, int end) {
    uint8_t raw[RAW];
    int whole = 0, frame = 0, expect = 0;
    for (int p = end - 4 * FIND_SPAN > begin ? end - 4 * FIND_SPAN : begin; p < end; p++) {
        int f, sector;
        if (!read(ctx, p, raw) || !strSector(raw, &f, &sector)) continue;
        if (sector != expect || (expect && f != frame)) {
            expect = 0;
            if (sector != 0) continue;
        }
        frame = f;
        expect++;
        if (sector == (raw[30] | raw[31] << 8) - 1) {
            whole = frame;
            expect = 0;
        }
    }
    return whole;
}

/* ---- the movie being streamed (state) ---- */

typedef struct {
    int active, disc, clip;
    int base, sectors;           /* the running disc's movie */
    int srcBegin, srcSectors;    /* the source image's */
    int fallback;                /* the running sector that follows the source's end */
    int runLba, runSrc, lastLba; /* the read run: its first sector, the source sector for it, the last read */
} MovieVideo;
static MovieVideo mv;

void movieVideoEnd(void) {
    memset(&mv, 0, sizeof(mv));
    mv.runLba = -1;
}

void movieVideoBegin(int disc, int clip, int lba, int sectors, int clips) {
    movieVideoEnd();
    Source* s = source(disc);
    int begin, count;
    if (s == NULL || s->movies.count != clips || !clipOf(&s->movies, clip, &begin, &count)) return;
    mv.active = 1;
    mv.disc = disc;
    mv.clip = clip;
    mv.base = lba;
    mv.sectors = sectors;
    mv.srcBegin = begin;
    mv.srcSectors = count;
    /* Past the source's last frame: the running disc's next frame on. */
    int last = lastFrame(readSource, s->movies.image, begin, begin + count);
    /* (an image's frame number can be INT_MAX: no frame after it) */
    int next = last > 0 && last < INT_MAX ? frameStart(readRunning, NULL, lba, lba + sectors, last + 1) : -1;
    /* No whole frame to go on from, and the source ends before the running
     * movie does: the running disc's own place there, or the rest of the
     * movie would never come. */
    mv.fallback = next >= 0 ? next : last <= 0 && count < sectors ? lba + count : lba + sectors;
    fprintf(stderr, "movievideo: Disc %d movie %d from %s (last frame %d)\n", disc, clip, s->path, last);
}

void movieVideoSeek(int lba) {
    if (!mv.active) return;
    /* A resume within the run (a pause, then ReadS): the run goes on. */
    if (mv.runLba >= 0 && lba >= mv.runLba && lba <= mv.lastLba + 1) return;
    mv.runLba = -1;
    Source* s = source(mv.disc);
    if (s == NULL || lba < mv.base || lba >= mv.base + mv.sectors) return;
    int src;
    if (lba == mv.base) {
        src = mv.srcBegin;
    } else {
        /* The stream starts with the first whole frame from here: the
         * source's place for that frame, as far before it as here is. */
        int at, frame, sector;
        uint8_t raw[RAW];
        at = -1;
        for (int p = lba; p < mv.base + mv.sectors && p < lba + FIND_SPAN; p++) {
            if (cdReadRawSector(p, raw) && strSector(raw, &frame, &sector) && sector == 0) {
                at = p;
                break;
            }
        }
        if (at < 0) return;
        int start = frameStart(readSource, s->movies.image, mv.srcBegin, mv.srcBegin + mv.srcSectors, frame);
        if (start < 0) return;
        src = start - (at - lba);
        if (src < mv.srcBegin) src = mv.srcBegin;
    }
    mv.runLba = lba;
    mv.runSrc = src;
    mv.lastLba = lba - 1;
}

void movieVideoSector(int lba, uint8_t raw[RAW]) {
    if (!mv.active || mv.runLba < 0 || lba < mv.runLba || raw[15] != 2) return;
    Source* s = source(mv.disc);
    int begin, count;
    /* The source changed since the movie began (a state of another
     * session, the settings): the disc's own from here. */
    if (s == NULL || !clipOf(&s->movies, mv.clip, &begin, &count) || begin != mv.srcBegin || count != mv.srcSectors) {
        mv.active = 0;
        return;
    }
    if (lba > mv.lastLba) mv.lastLba = lba;
    int src = mv.runSrc + (lba - mv.runLba);
    uint8_t from[RAW];
    int end = mv.srcBegin + mv.srcSectors, ok;
    if (src < end) {
        ok = discRead(s->movies.image, src, from);
    } else {
        int at = mv.fallback + (src - end);
        if (at == lba) return;
        ok = cdReadRawSector(at, from);
    }
    if (ok && from[15] == 2) memcpy(raw + 16, from + 16, RAW - 16);
}

/* ---- whether an image's movies differ (the menu's list) ---- */

enum { PROBES = 16, REFUSALS = 32 };
static struct {
    struct {
        char path[4096];
        char reference[4096];
        SDL_AtomicInt result; /* 0 checking, 1 differ, 2 same or unusable */
    } compared[PROBES];
    /* The paths reference() refused: a menu row asks on every frame, and each
     * answer opens the image and often a disc of the drive. They hold as long
     * as what they were refused under: the drive's two discs and the running
     * release. Only movieVideoProbe's caller reads and writes them, never the
     * comparison threads. */
    struct {
        char under[3][4096];
        char path[REFUSALS][4096];
        int count, next; /* next: the place to fill, the oldest's once all are taken */
    } refused;
} probes;
static int probeCount;

static int compareMovies(const char* path, const char* reference) {
    Movies a = {0}, b = {0};
    char why[256];
    int differ = 0;
    a.image = discOpen(path);
    b.image = discOpen(reference);
    if (a.image && b.image && readMovies(&a, why, sizeof(why)) && readMovies(&b, why, sizeof(why)) &&
        a.info.disc == b.info.disc && !strcmp(a.info.region, b.info.region) && a.count == b.count) {
        uint8_t x[RAW], y[RAW];
        for (int clip = 0; clip < a.count && !differ; clip++) {
            int la, na, lb, nb;
            if (!clipOf(&a, clip, &la, &na) || !clipOf(&b, clip, &lb, &nb)) continue;
            if (na != nb) differ = 1;
            /* The subheader and the user data: a patcher that rebuilt the
             * image may have written the error codes its own way. */
            for (int i = 0; i < na && !differ; i++)
                if (discRead(a.image, la + i, x) && discRead(b.image, lb + i, y) &&
                    memcmp(x + 16, y + 16, 8 + ((x[18] & 0x20) ? 2324 : 2048)))
                    differ = 1;
        }
    }
    if (a.image) discClose(a.image);
    if (b.image) discClose(b.image);
    return differ;
}

static int probeMain(void* p) {
    int i = (int)(intptr_t)p;
    SDL_SetAtomicInt(&probes.compared[i].result,
                     compareMovies(probes.compared[i].path, probes.compared[i].reference) ? 1 : 2);
    return 0;
}

/* The running release's disc of the image's number: the drive's pair. */
static int reference(const char* path, char* out, size_t size) {
    CdImageInfo info, mine;
    char why[256];
    if (!cdVerifyImage(path, &info, why, sizeof(why)) || strcmp(info.region, runningRegion())) return 0;
    for (int which = 0; which < 2; which++) {
        const char* p = cdSwapPath(which);
        if (p && *p && strcmp(p, path) && cdVerifyImage(p, &mine, why, sizeof(why)) && mine.disc == info.disc &&
            !strcmp(mine.region, info.region)) {
            snprintf(out, size, "%s", p);
            return 1;
        }
    }
    return 0;
}

/* Empties the list of refused paths when what they were refused under has
 * changed. The text is compared: the drive's paths change in place. 0 when one
 * is too long to be kept whole (cut short, it could pass for another path):
 * nothing can be listed under it. */
static int refusalsHold(void) {
    int hold = 1;
    for (int i = 0; i < 3; i++) {
        const char* now = i < 2 ? cdSwapPath(i) : runningRegion();
        char* under = probes.refused.under[i];
        if (now == NULL) now = "";
        if (!strcmp(under, now)) continue;
        probes.refused.count = probes.refused.next = 0;
        int fits = strlen(now) < sizeof(probes.refused.under[i]);
        snprintf(under, sizeof(probes.refused.under[i]), "%s", fits ? now : "");
        if (!fits) hold = 0;
    }
    return hold;
}

static void refuse(const char* path) {
    int i = probes.refused.next;
    if (strlen(path) >= sizeof(probes.refused.path[i])) return; /* never cut short, as above */
    snprintf(probes.refused.path[i], sizeof(probes.refused.path[i]), "%s", path);
    probes.refused.next = (i + 1) % REFUSALS;
    if (probes.refused.count < REFUSALS) probes.refused.count++;
}

int movieVideoProbe(const char* path) {
    if (path == NULL || !*path) return 0;
    for (int i = 0; i < probeCount; i++) {
        if (strcmp(probes.compared[i].path, path)) continue;
        int r = SDL_GetAtomicInt(&probes.compared[i].result);
        return r == 0 ? -1 : r == 1;
    }
    int hold = refusalsHold();
    for (int i = 0; i < probes.refused.count; i++)
        if (!strcmp(probes.refused.path[i], path)) return 0;
    char ref[4096];
    if (!reference(path, ref, sizeof(ref))) {
        if (hold) refuse(path);
        return 0;
    }
    int i = probeCount < PROBES ? probeCount++ : -1;
    for (int j = 0; i < 0 && j < PROBES; j++) /* a finished one gives way */
        if (SDL_GetAtomicInt(&probes.compared[j].result) != 0) i = j;
    if (i < 0) return -1;
    snprintf(probes.compared[i].path, sizeof(probes.compared[i].path), "%s", path);
    snprintf(probes.compared[i].reference, sizeof(probes.compared[i].reference), "%s", ref);
    SDL_SetAtomicInt(&probes.compared[i].result, 0);
    SDL_Thread* t = SDL_CreateThread(probeMain, "movieprobe", (void*)(intptr_t)i);
    if (t == NULL) {
        SDL_SetAtomicInt(&probes.compared[i].result, compareMovies(path, ref) ? 1 : 2);
        return SDL_GetAtomicInt(&probes.compared[i].result) == 1;
    }
    SDL_DetachThread(t);
    return -1;
}

/* ---- a world of its own (cd.h cdWorldCreate), save states ---- */

size_t movieVideoPartSize(void) { return sizeof(mv); }
void movieVideoPartInit(void* blob) {
    memset(blob, 0, sizeof(mv));
    ((MovieVideo*)blob)->runLba = -1;
}
void movieVideoPartSwap(void* blob) { CD_SWAP(mv, *(MovieVideo*)blob); }

/* What a state may say of a movie: a place of 24 bits (the file table's), the sectors of a file of 31 bits, and a place
 * so far on from one. Their sums fit an int. */
#define STATE_SECTORS (INT_MAX / XA_FORM2)
#define STATE_PLACE (0xFFFFFF + STATE_SECTORS)

/* The sources are this process's files, reopened from the settings. */
void movieVideoStateIo(XgState* s) {
    xgStateIo(s, "movie", &mv, sizeof(mv));
    XG_STATE_RANGE(s, mv.base, 0, 0xFFFFFF);
    XG_STATE_RANGE(s, mv.sectors, 0, STATE_SECTORS);
    XG_STATE_RANGE(s, mv.srcBegin, 0, 0xFFFFFF);
    XG_STATE_RANGE(s, mv.srcSectors, 0, STATE_SECTORS);
    XG_STATE_RANGE(s, mv.fallback, 0, STATE_PLACE);
    XG_STATE_RANGE(s, mv.runLba, -1, STATE_PLACE);
    XG_STATE_RANGE(s, mv.runSrc, 0, STATE_PLACE);
    XG_STATE_RANGE(s, mv.lastLba, -1, STATE_PLACE);
}
