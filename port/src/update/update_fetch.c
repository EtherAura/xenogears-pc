/* The updater's GETs (update_check.h updatePlatformFetch, updatePlatformDownload),
 * through the system's own HTTPS (system/http.h). Each runs on the updater's own
 * thread, https only, follows redirects to https (GitHub's latest/download/<name>
 * answers with one to its download host), gives up after 15 s without a
 * connection, and refuses a body longer than asked for. A fetch (the manifest,
 * its signature) gives up after 30 s in all; a download (a release's archive)
 * only when it stalls (under 1 KB/s for 30 s), or when the player cancels it.
 * The request carries no version and nothing about the player: its User-Agent is
 * "xenogears-pc".
 *
 * The body goes through a Sink: into memory (a fetch) or into a file, with the
 * progress (a download). */

#include <SDL3/SDL.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "update_check.h"
#include "system/env.h"
#include "system/http.h"

#define AGENT "xenogears-pc"

static void say(char* why, size_t size, const char* fmt, ...) {
    if (why == NULL || size == 0) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(why, size, fmt, ap);
    va_end(ap);
}

/* ---- where a body goes ---------------------------------------------------------------------------- */

typedef struct Sink {
    int (*put)(struct Sink* s, const uint8_t* data, size_t n); /* 0 stops the request (why set) */
    uint64_t max, got;
    char* why;
    size_t whySize;
    char* buf;       /* a fetch */
    SDL_IOStream* io; /* a download */
    UpdateProgress progress;
    void* user;
} Sink;

static int putMemory(Sink* s, const uint8_t* data, size_t n) {
    if (s->got + n > s->max) {
        say(s->why, s->whySize, "longer than %llu bytes", (unsigned long long)s->max);
        return 0;
    }
    memcpy(s->buf + s->got, data, n);
    s->got += n;
    return 1;
}

/* The progress told: 0 when it cancels the request (why set). */
static int tellProgress(Sink* s) {
    if (s->progress == NULL || s->progress(s->user, s->got, s->max)) return 1;
    say(s->why, s->whySize, "cancelled");
    return 0;
}

static int putFile(Sink* s, const uint8_t* data, size_t n) {
    if (s->got + n > s->max) {
        say(s->why, s->whySize, "longer than the manifest says (%llu bytes)", (unsigned long long)s->max);
        return 0;
    }
    if (SDL_WriteIO(s->io, data, n) != n) {
        say(s->why, s->whySize, "cannot write the download: %s", SDL_GetError());
        return 0;
    }
    s->got += n;
    return tellProgress(s);
}

#ifdef XG_UPDATER_TEST
/* A test build of the updater (-DXG_UPDATER_TEST=ON, never a release): with XG_UPDATE_TEST_DIR set, a
 * URL's last part is read from that folder instead (missing: HTTP 404), in pieces, for the progress. */
static long testRequest(const char* dir, const char* url, Sink* sink, char* why, size_t whySize) {
    const char* name = strrchr(url, '/');
    char path[1200];
    snprintf(path, sizeof path, "%s/%s", dir, name != NULL ? name + 1 : url);
    size_t n = 0;
    uint8_t* bytes = (uint8_t*)SDL_LoadFile(path, &n);
    if (bytes == NULL) {
        say(why, whySize, "HTTP 404 (%s)", path);
        return -2;
    }
    Uint32 ms = (Uint32)envTestIntOf(SDL_getenv("XG_UPDATE_TEST_DELAY"), 0); /* ms after each 64 KB: the progress seen */
    for (size_t at = 0; at < n; at += 65536) {
        if (!sink->put(sink, bytes + at, n - at < 65536 ? n - at : 65536)) {
            SDL_free(bytes);
            return -1;
        }
        if (ms > 0) SDL_Delay(ms);
    }
    SDL_free(bytes);
    return (long)sink->got;
}
#endif

/* updateFetchAbort: set by the thread that quits, looked at by the request's thread. */
static SDL_AtomicInt aborting;

static int cancelled(void* user) {
    Sink* s = (Sink*)user;
    if (SDL_GetAtomicInt(&aborting)) {
        say(s->why, s->whySize, "stopped");
        return 1;
    }
    return !tellProgress(s);
}

/* An answer that is no file: for libcurl any from 400 on, for the others any but 200. */
static int refused(int status) {
#if defined(_WIN32) || defined(__ANDROID__)
    return status != 0 && status != 200;
#else
    return status >= 400;
#endif
}

#ifdef __ANDROID__
#define REFUSED "java.io.IOException: HTTP %d" /* as an exception of Java's reads */
#else
#define REFUSED "HTTP %d"
#endif

static int piece(void* user, int status, const uint8_t* data, size_t n) {
    Sink* s = (Sink*)user;
    return !refused(status) && s->put(s, data, n);
}

/* The body's size through the sink, -1 with why, -2 for HTTP 404. */
static long request(const char* url, Sink* sink, int download, char* why, size_t whySize) {
#ifdef XG_UPDATER_TEST
    const char* dir = envTestTextOf(SDL_getenv("XG_UPDATE_TEST_DIR"));
    if (dir != NULL) return testRequest(dir, url, sink, why, whySize);
#endif
    HttpRequest r = {.method = "GET", .url = url, .agent = AGENT, .limit = sink->max, .redirects = 1,
                     .download = download, .cancelled = cancelled, .piece = piece, .user = sink};
    HttpAnswer a;
    int whole = httpSend(&r, &a, why, whySize);
    httpAnswerFree(&a);
    if (refused(a.status)) {
        say(why, whySize, REFUSED, a.status);
        return a.status == 404 ? -2 : -1;
    }
    return whole ? (long)sink->got : -1;
}

static long fetchMemory(const char* url, char* buf, size_t max, char* why, size_t whySize) {
    Sink s = {putMemory, max, 0, why, whySize, buf, NULL, NULL, NULL};
    return request(url, &s, 0, why, whySize);
}

static int downloadFile(const char* url, const char* path, uint64_t size, UpdateProgress progress, void* user,
                        char* why, size_t whySize) {
    SDL_IOStream* io = SDL_IOFromFile(path, "wb");
    if (io == NULL) {
        say(why, whySize, "cannot create %s: %s", path, SDL_GetError());
        return 0;
    }
    Sink s = {putFile, size, 0, why, whySize, NULL, io, progress, user};
    long n = request(url, &s, 1, why, whySize);
    int closed = SDL_CloseIO(io);
    if (n == -2) say(why, whySize, "%s is not there (HTTP 404)", url);
    if (n < 0) return 0;
    if (!closed) {
        say(why, whySize, "cannot write %s: %s", path, SDL_GetError());
        return 0;
    }
    if ((uint64_t)n != size) {
        say(why, whySize, "the download is %ld bytes, not the %llu its manifest says", n, (unsigned long long)size);
        return 0;
    }
    return 1;
}

UpdateFetch updatePlatformFetch(const char** name) {
    return httpReady(name) ? fetchMemory : NULL;
}

UpdateDownload updatePlatformDownload(void) {
    return httpReady(NULL) ? downloadFile : NULL;
}

/* The process is ending. libcurl's request under way gives up at its next step (100 ms at most between two), and a
 * later one before it connects, so that exit() does not run the exit handlers of libcurl's TLS library under it.
 * libcurl's own clean-up can take longer: one that looks names up on a thread may wait for it. The others' is left
 * to the process's end: ExitProcess ends the other threads before any DLL's cleanup runs, and the Android app's end
 * (quit.c) runs no other library's exit handlers. */
int updateFetchAbort(void) {
#if defined(_WIN32) || defined(__ANDROID__)
    return 0;
#else
    SDL_SetAtomicInt(&aborting, 1);
    return 1;
#endif
}
