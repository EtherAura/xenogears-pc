/*
 * The movie pack's readers (moviepack.c): how far ahead of the movie they read
 * and how many pictures stay in memory, by the pictures' size. Without a GPU, a
 * video or a pack: the video decoder, the renderer and the texture pack are
 * stand-ins below. Only the first pixel, a frame number, is written so the
 * large sizes cost next to none.
 *
 * Frames 1 to 40 of a stream complete one after another, each once the readers
 * rest after the one before. At rest, for every frame f:
 *   2560 x 1440   read as far as frame f + 8; the pictures held are within the
 *                 readers' 192 MiB (13 of them; the 11 frames wanted are 155 MiB)
 *   the same with three decodes of four failing: as far, a frame without a
 *                 picture costing no memory
 *   4096 x 4096   frame f + 1 is read, at most 4 pictures are held (the two
 *                 frames before f, f and f + 1)
 *   640 x 448     read as far as frame f + 8, all 16 slots with a picture
 * and at every size the picture of frame f and of the one before it, which may
 * be on screen, are there; each frame is read once, in order.
 *
 * At rest is a state waited for, not a delay: far enough read, nothing being
 * read, no more held than that. The readers could pass through such a state and
 * read on, so each decode also notes what is held when it starts: pictures come
 * from nowhere else, and that peak has its own limit.
 *
 * Then a video that does not open (refused: not AV1, damaged), frames 1 to 20:
 * the file is opened once for a start of the stream, the frame whose read opened
 * it counts as unusable, each later one as missing, and none gets a picture. A
 * loop of the stream does not open it again; a start after the stream's end
 * does, once, and gives the pictures when the file opens by then. These readers
 * ask the decoder for nothing: waitRead says how their rest is seen.
 *
 * Then what the end of a stream leaves, once the readers rest: no picture held or
 * being read, and the video closed as often as it was opened.
 *   an end while a picture is decoded, and one while the readers rest
 *   the stream started again after each: the video is opened once more, frame 1
 *                 shows, and only the new start's pictures are held
 *   a loop (a start with no end before it): the same video goes on
 *   a start while the ended stream's video is closed, and one while its last
 *                 picture is decoded
 *   a shutdown with the video open, with it closed, right after an end, and as the
 *                 held decode or close goes on after one
 * A decode or a close is held there until the check lets it go on, so the check
 * knows it runs. No video is closed twice, or while a picture of it is decoded.
 *
 *   moviepackreadertest  (a folder of its own in the current directory, removed again)
 */

#include <SDL3/SDL.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gpu/av1video.h"
#include "gpu/gpu.h"
#include "gpu/gpu_internal.h"
#include "gpu/moviepack.h"
#include "test/env.h"

static int checks, failures;
#include "test/check.h"

#define LAST 40        /* the frames played: 1 to this */
#define STEADY 20      /* the summary's first frame: every slot has been used by then */
#define REFUSED_LAST 20 /* the frames played of a video that does not open: 1 to this */
#define AHEAD 8        /* the furthest the readers read */
#define WAIT_MS 20000  /* for the readers to rest; they take a few milliseconds */
#define LATE_MS 50     /* the same once they have not: only to say how far the other frames get */
#define HELD_MS (2 * WAIT_MS) /* a held decode or close goes on by itself after this: only when a check hangs */
static int frameNs = 1000000000 / 15;

typedef struct {
    const char* name;
    int w, h;
    int failing; /* three decodes of four give no picture */
    int ahead;   /* at rest: frames read after the last complete one, at least */
    int held;    /* ... pictures held, at most */
    int full;    /* ... exactly that many from this frame on (0: not asked) */
    int peak;    /* while they read: pictures held with the one being read, at most */
} Case;

static const Case* playing; /* set while no reader runs, or none has a frame to read */
static char root[96];

enum { HOLD_NONE, HOLD_DECODE, HOLD_CLOSE };

/* What the readers asked the decoder for. */
static struct {
    SDL_Mutex* lock;
    int asked;      /* the last frame */
    int misordered; /* frames that were not the one after the last */
    int peak;
    int opens;      /* times the video was opened, refused or not */
    int closes;     /* times an opened video was closed (counted as the close ends) */
    int misused;    /* closes of a video not open or being decoded, decodes of one not open */
    int refuse;     /* (set by the checks) it does not open */
    int hold;       /* (set by the checks) the next decode or close waits for letGo: HOLD_ */
    int held;       /* it does */
    int heldOut;    /* such waits that ended by themselves: the check hung (a close with the pack's lock) */
    SDL_Semaphore* go;
} seen;

static int decodes(const Case* c, int frame) {
    return !c->failing || frame % 4 == 0;
}

/* In a decode or a close: wait for letGo when a check asked for it. */
static void holdHere(int what) {
    SDL_LockMutex(seen.lock);
    int wait = seen.hold == what;
    if (wait) {
        seen.hold = HOLD_NONE;
        seen.held = 1;
    }
    SDL_UnlockMutex(seen.lock);
    if (wait && !SDL_WaitSemaphoreTimeout(seen.go, HELD_MS)) {
        SDL_LockMutex(seen.lock);
        seen.held = 0;
        seen.heldOut++;
        SDL_UnlockMutex(seen.lock);
    }
}

/* ---- stand-ins: the video ---- */

struct MovieVideo {
    int open, decoding; /* (with seen.lock) */
};
static MovieVideo theVideo;

int movieVideoAvailable(void) {
    return 1;
}

MovieVideo* movieVideoOpen(const char* path, char* err, size_t errCap) {
    SDL_LockMutex(seen.lock);
    seen.opens++;
    int refuse = seen.refuse;
    if (!refuse) {
        theVideo.open = 1;
    }
    SDL_UnlockMutex(seen.lock);
    if (refuse) {
        snprintf(err, errCap, "%s: does not open (as this check wants)", path);
        return NULL;
    }
    return &theVideo;
}

void movieVideoClose(MovieVideo* v) {
    if (v == NULL) {
        return;
    }
    SDL_LockMutex(seen.lock);
    seen.misused += !v->open || v->decoding;
    v->open = 0;
    SDL_UnlockMutex(seen.lock);
    holdHere(HOLD_CLOSE);
    SDL_LockMutex(seen.lock);
    seen.closes++;
    SDL_UnlockMutex(seen.lock);
}

int movieVideoFrames(const MovieVideo* v) {
    (void)v;
    return 1000;
}

int64_t movieVideoTime(const MovieVideo* v, int i) {
    (void)v;
    return (int64_t)i * frameNs;
}

int movieVideoFrameAt(const MovieVideo* v, int64_t t) {
    (void)v;
    return t < 0 ? -1 : (int)(t / frameNs);
}

uint8_t* movieVideoDecode(MovieVideo* v, int i, int* w, int* h, char* err, size_t errCap) {
    int frame = i + 1, ok = decodes(playing, frame);
    MoviePackStats s;
    moviePackStats(&s); /* (a reader decodes without the pack's lock) */
    int held = (int)s.cacheFrames + ok;
    SDL_LockMutex(seen.lock);
    seen.misused += !v->open;
    v->decoding = 1;
    seen.misordered += frame != seen.asked + 1;
    seen.asked = frame > seen.asked ? frame : seen.asked;
    seen.peak = held > seen.peak ? held : seen.peak;
    SDL_UnlockMutex(seen.lock);
    holdHere(HOLD_DECODE);
    SDL_LockMutex(seen.lock);
    v->decoding = 0;
    SDL_UnlockMutex(seen.lock);
    if (!ok) {
        snprintf(err, errCap, "frame %d does not decode (as this check wants)", frame);
        return NULL;
    }
    *w = playing->w;
    *h = playing->h;
    uint8_t* rgba = malloc((size_t)playing->w * playing->h * 4);
    if (rgba) memcpy(rgba, &frame, sizeof(frame));
    return rgba;
}

/* ---- stand-ins: the texture pack, texture discovery, VRAM and the renderer ---- */

uint16_t vramShadow[VRAM_H][VRAM_W];

const char* texturePackRoot(void) {
    return root;
}

const char* texturePackVersion(void) {
    return "us";
}

int textureDumpEnabled(void) {
    return 0;
}

const char* textureDumpRoot(void) {
    return NULL;
}

/* (nothing is drawn or loaded over the frames) */
uint64_t vramTileGeneration(int x, int y) {
    (void)x, (void)y;
    return 1;
}

void displayToRgb(const GpuDisplay* d, uint8_t* out) {
    (void)d, (void)out;
}

int pngWrite(const char* path, int w, int h, const uint8_t* rgb) {
    (void)path, (void)w, (void)h, (void)rgb;
    return 0;
}

/* (a hi-res copy, or moviePackSlice would not look for the picture: waitRead) */
int gvkHiScale(void) {
    return 1;
}

static int slicePicture;
int gvkHiPicture(int x0, int y0, int x1, int y1, const uint8_t* rgba, int w, int h, uint64_t id, int fx, int fy,
                 int fw, int fh, int mask) {
    (void)x0, (void)y0, (void)x1, (void)y1, (void)w, (void)h, (void)id;
    (void)fx, (void)fy, (void)fw, (void)fh, (void)mask;
    memcpy(&slicePicture, rgba, sizeof(slicePicture));
    return 1;
}

/* ---- the checks ---- */

typedef struct {
    int asked, held, loading;
    double mib;
} Reading;

/* (the frame first: its picture is held or being read by the time of the rest) */
static Reading reading(void) {
    Reading r;
    MoviePackStats s;
    SDL_LockMutex(seen.lock);
    r.asked = seen.asked;
    SDL_UnlockMutex(seen.lock);
    moviePackStats(&s);
    r.held = (int)s.cacheFrames;
    r.loading = (int)s.loadingFrames;
    r.mib = (double)s.cacheBytes / (1024 * 1024);
    return r;
}

/* Wait until the readers rest after frame f, as this size should: 1 if they did
 * within `ms`; *r: the last reading either way. */
static int rest(const Case* c, int f, int ms, Reading* r) {
    uint64_t end = SDL_GetTicks() + (uint64_t)ms;
    for (;;) {
        int late = SDL_GetTicks() >= end;
        *r = reading();
        if (r->asked >= f + c->ahead && r->loading == 0 && r->held <= c->held &&
            (c->full == 0 || f < c->full || r->held == c->held)) {
            return 1;
        }
        if (late) {
            return 0;
        }
        SDL_Delay(1);
    }
}

/* The player's two buffers: a frame is loaded into one while the other shows. */
static int bufferOf(int f) {
    return (f & 1) * (VRAM_H / 2);
}

static int shows(const Case* c, int f) {
    MoviePicture p;
    return moviePackPicture(0, bufferOf(f), 320, 224, 0, &p) && (uint32_t)p.id == (uint32_t)f && p.w == c->w &&
           p.h == c->h;
}

static void play(const Case* c) {
    int wait = WAIT_MS, ahead = AHEAD, held = 0;
    double mib = 0;
    playing = c;
    seen.asked = seen.misordered = seen.peak = seen.opens = seen.closes = 0;
    moviePackBegin(1, 5, 1);
    MoviePackStats s;
    moviePackStats(&s);
    EXPECTF(s.active, "%s: the stream has no pictures in the pack", c->name);
    for (int f = 1; f <= LAST && s.active; f++) {
        Reading r;
        int y = bufferOf(f);
        moviePackFrame(f, 0, y, 480, y + 224, 1);
        int rested = rest(c, f, wait, &r);
        EXPECTF(rested,
                "%s: frame %d: after %d ms read to frame %d, %d pictures held (%.0f MiB), %d being read; "
                "want frame %d, %s %d pictures, none being read",
                c->name, f, wait, r.asked, r.held, r.mib, r.loading, f + c->ahead,
                c->full != 0 && f >= c->full ? "exactly" : "at most", c->held);
        if (!rested) {
            wait = LATE_MS;
        }
        EXPECTF(r.asked <= f + AHEAD, "%s: frame %d: read to frame %d, further than %d ahead", c->name, f, r.asked,
                AHEAD);
        if (f > 1 && decodes(c, f - 1)) {
            EXPECTF(shows(c, f - 1), "%s: frame %d: the picture of the frame before it is gone", c->name, f);
        }
        if (decodes(c, f)) {
            EXPECTF(shows(c, f), "%s: frame %d: its picture is not there", c->name, f);
        }
        if (f >= STEADY) {
            ahead = r.asked - f < ahead ? r.asked - f : ahead;
            held = r.held > held ? r.held : held;
            mib = r.mib > mib ? r.mib : mib;
        }
    }
    moviePackShutdown(); /* the readers have ended: `seen` is all they did */
    EXPECTF(seen.peak <= c->peak, "%s: %d pictures with the one being read, want at most %d", c->name, seen.peak,
            c->peak);
    EXPECTF(seen.misordered == 0, "%s: %d frames read again or out of order", c->name, seen.misordered);
    EXPECTF(seen.opens == 1, "%s: the video was opened %d times, want once", c->name, seen.opens);
    EXPECTF(seen.closes == 1, "%s: the video was closed %d times, want once", c->name, seen.closes);
    printf("moviepackreadertest: %s: frames %d to %d: %d ahead, at most %d pictures at rest (%.0f MiB), "
           "%d with the one being read\n",
           c->name, STEADY, LAST, ahead, held, mib, seen.peak);
}

/* Ask for frame f's picture: as the present pass does once the frame is
 * complete, else as a slice of it does. 1 when there is one to show. */
static int ask(int f, int complete) {
    MoviePicture p;
    if (complete) {
        return moviePackPicture(0, bufferOf(f), 320, 224, 0, &p);
    }
    moviePackSlice(f, 0, 0, 320, 16, 0, 0, 320, 224, 0);
    return 0;
}

/* Wait until the readers are done with frame f of a video that does not open: 1
 * if they were within `ms`; *given: the pictures there were on the way.
 * Nothing being read is no sign of it (a reader may not have started), and the
 * decoder is asked for nothing. But a picture asked for counts as late while its
 * frame is not read, and no longer once it is, picture or not. A frame counts
 * once until another is asked for: so frame 0, which no stream has, before each
 * try. Only this thread asks, so the count moves for nothing else, and a frame
 * the present pass asks for here counts as missing once, when it is read. */
static int waitRead(int f, int complete, int ms, int* given) {
    uint64_t end = SDL_GetTicks() + (uint64_t)ms;
    for (;;) {
        int late = SDL_GetTicks() >= end;
        MoviePackStats before, after;
        ask(0, 0);
        moviePackStats(&before);
        *given += ask(f, complete);
        moviePackStats(&after);
        if (after.late == before.late) {
            return 1;
        }
        if (late) {
            return 0;
        }
        SDL_Delay(1);
    }
}

/* A start (or a loop) of a video that does not open: `opens` times opened by
 * its end since the first one, `missing` of its frames counted as missing. */
static void playRefused(const char* name, int opens, int missing) {
    int wait = WAIT_MS, given = 0;
    uint64_t counted = 0;
    MoviePackStats begun, s;
    moviePackBegin(1, 5, 1);
    moviePackStats(&begun); /* (of its counters only `missing` is still: the readers have begun) */
    EXPECTF(begun.active, "%s: the stream has no pictures in the pack", name);
    for (int f = 1; f <= REFUSED_LAST + AHEAD && begun.active; f++) {
        int complete = f <= REFUSED_LAST; /* the others are only read ahead */
        if (complete) {
            int y = bufferOf(f);
            moviePackFrame(f, 0, y, 480, y + 224, 1);
        }
        int done = waitRead(f, complete, wait, &given);
        EXPECTF(done, "%s: frame %d: not read after %d ms", name, f, wait);
        if (!done) {
            wait = LATE_MS;
        }
        if (f == REFUSED_LAST) {
            moviePackStats(&s);
            counted = s.missing - begun.missing;
        }
    }
    EXPECTF(given == 0, "%s: %d pictures given, want none", name, given);
    EXPECTF(counted == (uint64_t)missing, "%s: %llu frames counted as missing, want %d", name,
            (unsigned long long)counted, missing);
    /* every frame the readers could want is read: they open nothing more */
    moviePackStats(&s);
    SDL_LockMutex(seen.lock);
    int opened = seen.opens;
    SDL_UnlockMutex(seen.lock);
    EXPECTF(opened == opens, "%s: the video was opened %d times, want %d", name, opened, opens);
    EXPECTF(s.invalid == 1, "%s: %llu frames counted as unusable, want 1", name, (unsigned long long)s.invalid);
    printf("moviepackreadertest: %s: frames 1 to %d: opened %d times so far, %llu unusable, %llu missing\n", name,
           REFUSED_LAST, opened, (unsigned long long)s.invalid, (unsigned long long)counted);
}

static void setRefuse(int on) {
    SDL_LockMutex(seen.lock);
    seen.refuse = on;
    SDL_UnlockMutex(seen.lock);
}

/* A video that does not open, then the same file once it does. */
static void refused(void) {
    static const Case mended = {"640 x 448, refused before", 640, 448, 0, 8, 16, 8, 16};
    seen.opens = 0;
    setRefuse(1);
    /* the first frame's read opens it: that frame is unusable, not missing */
    playRefused("refused", 1, REFUSED_LAST - 1);
    /* a loop: the first frames' slots went to later ones (28 frames, 16 slots),
     * so they are read again */
    playRefused("refused, a loop", 1, REFUSED_LAST);
    moviePackEnd();
    playRefused("refused, started again", 2, REFUSED_LAST - 1);
    moviePackEnd();
    setRefuse(0);
    play(&mended);
}

/* ---- the end of a stream ---- */

/* The next decode or close (HOLD_) waits for letGo. */
static void hold(int what) {
    SDL_LockMutex(seen.lock);
    seen.hold = what;
    SDL_UnlockMutex(seen.lock);
}

/* Wait until it does: 1 once a reader is in it. */
static int waitHeld(void) {
    uint64_t end = SDL_GetTicks() + WAIT_MS;
    for (;;) {
        int late = SDL_GetTicks() >= end;
        SDL_LockMutex(seen.lock);
        int held = seen.held;
        SDL_UnlockMutex(seen.lock);
        if (held || late) {
            return held;
        }
        SDL_Delay(1);
    }
}

/* It goes on; none waits any more, also when none came. */
static void letGo(void) {
    SDL_LockMutex(seen.lock);
    if (seen.held) {
        SDL_SignalSemaphore(seen.go);
    }
    seen.hold = HOLD_NONE;
    seen.held = 0;
    SDL_UnlockMutex(seen.lock);
}

static void videoCounts(int* opens, int* closes) {
    SDL_LockMutex(seen.lock);
    *opens = seen.opens;
    *closes = seen.closes;
    SDL_UnlockMutex(seen.lock);
}

/* A start of the stream after its end: its frames are read from the first again. */
static void startAgain(void) {
    SDL_LockMutex(seen.lock);
    seen.asked = 0;
    SDL_UnlockMutex(seen.lock);
    moviePackBegin(1, 5, 1);
}

/* The stream ended: wait until nothing of it is held, its video, opened `opens`
 * times so far, closed as often. No read starts after the end, so this stays. */
static void expectNothingHeld(const char* name, int opens) {
    uint64_t end = SDL_GetTicks() + WAIT_MS;
    MoviePackStats s;
    int opened, closed, nothing;
    for (;;) {
        int late = SDL_GetTicks() >= end;
        videoCounts(&opened, &closed);
        moviePackStats(&s);
        nothing = s.cacheFrames == 0 && s.cacheBytes == 0 && s.loadingFrames == 0 && closed == opened;
        if (nothing || late) {
            break;
        }
        SDL_Delay(1);
    }
    EXPECTF(nothing, "%s: %u pictures held (%llu bytes), %u being read, %d opens, %d closes, want nothing held and "
                     "each video closed",
            name, s.cacheFrames, (unsigned long long)s.cacheBytes, s.loadingFrames, opened, closed);
    EXPECTF(opened == opens, "%s: the video was opened %d times, want %d", name, opened, opens);
}

/* The stream plays, its frame f complete: that shows, the pictures held are its
 * own (all since the start: f + AHEAD fit in the slots), and its video, the last
 * of `opens`, is the one open. */
static void expectPlaying(const char* name, int f, int opens) {
    Reading r;
    int y = bufferOf(f), opened, closed;
    moviePackFrame(f, 0, y, 480, y + 224, 1);
    int rested = rest(playing, f, WAIT_MS, &r);
    videoCounts(&opened, &closed);
    EXPECTF(rested && r.held == f + AHEAD,
            "%s: frame %d: read to frame %d, %d pictures held, %d being read; want %d held", name, f, r.asked, r.held,
            r.loading, f + AHEAD);
    EXPECTF(shows(playing, f), "%s: frame %d: its picture is not there", name, f);
    EXPECTF(opened == opens && closed == opens - 1, "%s: %d opens, %d closes, want %d and %d", name, opened, closed,
            opens, opens - 1);
}

/* The shutdown: each of the videos opened is closed by its end, none twice. */
static void expectShutdown(const char* name, int opens) {
    moviePackShutdown(); /* the readers have ended: `seen` is all they did */
    EXPECTF(seen.opens == opens && seen.closes == opens, "%s: %d opens, %d closes, want %d of each", name, seen.opens,
            seen.closes, opens);
    EXPECTF(seen.misused == 0, "%s: %d closes or decodes of a video closed already, or closes during a decode", name,
            seen.misused);
    EXPECTF(seen.heldOut == 0, "%s: a held decode or close was not let go in %d ms", name, HELD_MS);
}

static void ended(void) {
    static const Case small = {"640 x 448, ended", 640, 448, 0, 8, 16, 0, 16};
    playing = &small;
    seen.opens = seen.closes = 0;

    hold(HOLD_DECODE);
    startAgain();
    EXPECTF(waitHeld(), "an end during a decode: nothing is decoded after %d ms", WAIT_MS);
    moviePackEnd();
    letGo();
    expectNothingHeld("an end during a decode", 1);
    startAgain();
    expectPlaying("started again after an end during a decode", 1, 2);

    moviePackEnd();
    expectNothingHeld("an end at rest", 2);
    startAgain();
    expectPlaying("started again after an end at rest", 1, 3);

    moviePackBegin(1, 5, 1);
    expectPlaying("a loop", 2, 3); /* (frame 10 is read now: from the same video) */

    hold(HOLD_CLOSE);
    moviePackEnd();
    EXPECTF(waitHeld(), "started again during the close: nothing is closed after %d ms", WAIT_MS);
    startAgain();
    letGo();
    expectPlaying("started again during the close", 1, 4);

    moviePackEnd();
    expectNothingHeld("an end at rest, again", 4);
    hold(HOLD_DECODE);
    startAgain();
    EXPECTF(waitHeld(), "started again during a decode: nothing is decoded after %d ms", WAIT_MS);
    moviePackEnd();
    startAgain();
    letGo();
    expectPlaying("started again during a decode", 1, 6);
    expectShutdown("a shutdown with the video open", 6);

    startAgain();
    expectPlaying("started after a shutdown", 1, 7);
    moviePackEnd();
    expectNothingHeld("an end before a shutdown", 7);
    expectShutdown("a shutdown with the video closed", 7);

    /* the shutdown and the readers race from here on: either closes the video */
    startAgain();
    expectPlaying("started for a shutdown after its end", 1, 8);
    moviePackEnd();
    expectShutdown("a shutdown right after an end", 8);

    hold(HOLD_DECODE);
    startAgain();
    EXPECTF(waitHeld(), "a shutdown as a decode goes on: nothing is decoded after %d ms", WAIT_MS);
    moviePackEnd();
    letGo();
    expectShutdown("a shutdown as a decode goes on", 9);

    startAgain();
    expectPlaying("started for a shutdown during the close", 1, 10);
    hold(HOLD_CLOSE);
    moviePackEnd();
    EXPECTF(waitHeld(), "a shutdown as the close goes on: nothing is closed after %d ms", WAIT_MS);
    letGo();
    expectShutdown("a shutdown as the close goes on", 10);
    printf("moviepackreadertest: ended: the video opened %d times, closed %d\n", seen.opens, seen.closes);
}

/* The display flips after the second buffer is uploaded. A repeated present,
 * a missing vblank, the counter wrapping and a long hold all follow the
 * display's own clock. Discontinuous playback starts on its own picture. */
static void highRate(void) {
    static const Case c = {"60 fps", 3088, 2160, 0, 4, 8, 0, 8};
    playing = &c;
    seen.asked = seen.misordered = seen.peak = seen.opens = seen.closes = 0;
    frameNs = 1000000000 / 60;
    MoviePicture p;
    Reading r;
    MoviePackStats stats;
    hold(HOLD_DECODE);
    moviePackBegin(1, 5, 1);
    EXPECT(waitHeld());
    EXPECT(!moviePackOpeningPicture(&p));
    letGo();
    EXPECT(rest(&c, 0, WAIT_MS, &r));
    EXPECT(moviePackOpeningPicture(&p) && (uint32_t)p.id == 1 && p.w == c.w && p.h == c.h);
    EXPECT(!moviePackPicture(0, bufferOf(1), 320, 224, 100, &p));
    moviePackStats(&stats);
    EXPECT(!stats.shown && !stats.late && !stats.missing);
    moviePackFrame(1, 0, bufferOf(1), 480, bufferOf(1) + 224, 1);
    EXPECT(!moviePackOpeningPicture(&p));
    uint32_t vb = UINT32_MAX - 2;
    for (int f = 1; f <= 15; f++) {
        for (int phase = 0; phase < 4; phase++, vb++) {
            int index = (f - 1) * 4 + 1 + phase;
            EXPECT(rest(&c, index - 1, WAIT_MS, &r));
            if (phase == 2) {
                int y = bufferOf(f + 1);
                moviePackFrame(f + 1, 0, y, 480, y + 224, 1);
            }
            for (int pause = 0; pause < 2; pause++) {
                EXPECT(moviePackPicture(0, bufferOf(f), 320, 224, vb, &p) && (int)(uint32_t)p.id == index);
            }
        }
    }
    moviePackStats(&stats);
    EXPECT(stats.shown == 60 && stats.invalid == 0 && stats.late == 0 && stats.missing == 0);
    EXPECT(moviePackPicture(0, bufferOf(15), 320, 224, vb + 10, &p) && (uint32_t)p.id == 60);
    EXPECT(moviePackPicture(0, bufferOf(16), 320, 224, vb + 11, &p) && (uint32_t)p.id == 61);
    EXPECT(moviePackPicture(0, bufferOf(16), 320, 224, vb + 13, &p) && (uint32_t)p.id == 63);
    moviePackShutdown();
    EXPECT(seen.misordered == 0 && seen.peak <= c.peak);
    /* The source flips buffers a tick early or late. Every display tick
     * should still show exactly one new sample, including across wrap. */
    static const int holds[] = {5, 3, 3, 5, 4, 6, 2, 4};
    seen.asked = seen.misordered = seen.peak = 0;
    moviePackBegin(1, 5, 1);
    moviePackFrame(1, 0, bufferOf(1), 480, bufferOf(1) + 224, 1);
    vb = UINT32_MAX - 4;
    int sample = 1;
    for (int i = 0; i < (int)SDL_arraysize(holds); i++) {
        int f = i + 1;
        for (int tick = 0; tick < holds[i]; tick++, vb++, sample++) {
            if (tick == holds[i] - 2) {
                int y = bufferOf(f + 1);
                moviePackFrame(f + 1, 0, y, 480, y + 224, 1);
            }
            EXPECT(rest(&c, sample - 1, WAIT_MS, &r));
            for (int pass = 0; pass < 2; pass++) {
                EXPECT(moviePackPicture(0, bufferOf(f), 320, 224, vb, &p) && (uint32_t)p.id == (uint32_t)sample);
            }
        }
    }
    moviePackStats(&stats);
    EXPECT(stats.shown == 32 && !stats.late && !stats.missing);
    moviePackShutdown();
    EXPECT(!seen.misordered && seen.peak <= c.peak);
    /* A late first present can find both buffers filled. The second
     * upload must not evict the first two pictures. Once the player
     * stalls, read-ahead alone cannot move on to the third frame. */
    seen.asked = 0;
    moviePackBegin(1, 5, 1);
    EXPECT(rest(&c, 0, WAIT_MS, &r));
    for (int f = 1; f <= 2; f++) {
        int y = bufferOf(f);
        moviePackFrame(f, 0, y, 480, y + 224, 1);
    }
    for (int tick = 0; tick < 12; tick++) {
        int f = tick < 4 ? 1 : 2;
        int expected = tick < 8 ? tick + 1 : 8;
        EXPECT(rest(&c, expected - 1, WAIT_MS, &r));
        EXPECT(moviePackPicture(0, bufferOf(f), 320, 224, tick, &p) && (int)(uint32_t)p.id == expected);
    }
    moviePackShutdown();
    /* A nonzero start and a loop are also on the STR timeline. */
    seen.asked = 0;
    moviePackBegin(1, 5, 21);
    EXPECT(rest(&c, 81, WAIT_MS, &r));
    EXPECT(moviePackOpeningPicture(&p) && (uint32_t)p.id == 81);
    moviePackFrame(21, 0, 0, 480, 224, 1);
    EXPECT(moviePackPicture(0, 0, 320, 224, 1000, &p) && (uint32_t)p.id == 81);
    EXPECT(moviePackPicture(0, 0, 320, 224, 1003, &p) && (uint32_t)p.id == 84);
    moviePackBegin(1, 5, 21);
    moviePackFrame(21, 0, 0, 480, 224, 1);
    int ready = 0;
    for (int i = 0; i < WAIT_MS && !ready; i++) {
        ready = moviePackPicture(0, 0, 320, 224, 1004, &p) && (uint32_t)p.id == 81;
        if (!ready) SDL_Delay(1);
    }
    EXPECT(ready);
    moviePackShutdown();
    /* A background drawn under sprites uses the STR picture at each
     * slice upload, even when the video has the intervening pictures. */
    seen.asked = 0;
    moviePackBegin(1, 5, 1);
    for (int f = 1; f <= 15; f++) {
        moviePackFrame(f, 0, 0, 320, 224, 0);
        int picture = (f - 1) * 4 + 1;
        EXPECT(rest(&c, picture, WAIT_MS, &r));
        slicePicture = 0;
        moviePackSlice(f, 0, 0, 16, 224, 0, 0, 320, 224, 0);
        EXPECT(slicePicture == picture);
    }
    moviePackShutdown();
    frameNs = 1000000000 / 15;
    printf("moviepackreadertest: 60 fps, 15 STR frames with four display samples each\n");
}

int main(void) {
    static const Case cases[] = {
        {"2560 x 1440", 2560, 1440, 0, 8, 13, 0, 14},
        {"2560 x 1440, three decodes of four failing", 2560, 1440, 1, 8, 13, 0, 14},
        {"4096 x 4096", 4096, 4096, 0, 1, 4, 0, 4},
        {"640 x 448", 640, 448, 0, 8, 16, 8, 16},
    };
    char version[128], movies[128], video[160];
    SDL_Time now = 0;
    CHECK(testSetEnv("XG_SETTINGS", "none") == 0);
    CHECK(SDL_GetCurrentTime(&now));
    snprintf(root, sizeof(root), "xg-moviepackreadertest-%lld", (long long)now);
    snprintf(version, sizeof(version), "%s/us", root);
    snprintf(movies, sizeof(movies), "%s/movies", version);
    snprintf(video, sizeof(video), "%s/d1s05.webm", movies);
    CHECK(!SDL_GetPathInfo(root, NULL));
    seen.lock = SDL_CreateMutex();
    CHECK(seen.lock != NULL);
    seen.go = SDL_CreateSemaphore(0);
    CHECK(seen.go != NULL);
    EXPECT(SDL_CreateDirectory(movies) && SDL_SaveFile(video, "", 0));
    if (failures == 0) {
        for (size_t i = 0; i < SDL_arraysize(cases); i++) {
            play(&cases[i]);
        }
        refused();
        ended();
        highRate();
    }
    EXPECT(SDL_RemovePath(video) && SDL_RemovePath(movies) && SDL_RemovePath(version) && SDL_RemovePath(root));
    SDL_DestroySemaphore(seen.go);
    SDL_DestroyMutex(seen.lock);
    printf("moviepackreadertest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
