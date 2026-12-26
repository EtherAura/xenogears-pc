/* The movie pack's place in the movie (moviepack.c) from a hostile state (system/test/statehostile.h): which stream,
 * and the frame its readers read on from.
 *
 * A movie with pictures in the pack plays (situations). Whatever the state's numbers say, the readers read that frame
 * and the few after it, and the game's next frame gets its picture. Without a GPU, a video, a file or a thread: the
 * video decoder, the renderer and the pack are stand-ins, and a reader runs on the test's own thread until it would
 * wait. */
#include <SDL3/SDL.h>

static void nothingToRead(SDL_Condition* wake, SDL_Mutex* lock);
static bool inPack(const char* path, SDL_PathInfo* info);
#define SDL_WaitCondition nothingToRead
#define SDL_GetPathInfo inPack
#include "../moviepack.c"

#include "system/test/statehostile.h"
#include "cd/test/statesame.h"

static int checks, failures;
static uint64_t seed;
static int situation;
#define CHECK_CONTEXT \
    fprintf(stderr, "situation %d, seed %llu, %s changed: ", situation, (unsigned long long)seed, hostileChanged)
#include "test/check.h"

/* ---- the pack: Disc 1's stream 5 has a video, stream 6 a folder with none of its pictures -------------------- */

struct MovieVideo {
    int open;
};
static MovieVideo video;
static int asked, lowest, highest; /* the pictures read: how many, the first and last frame */

static void note(int frame) {
    if (asked++ == 0 || frame < lowest) lowest = frame;
    if (asked == 1 || frame > highest) highest = frame;
}

static bool inPack(const char* path, SDL_PathInfo* info) {
    memset(info, 0, sizeof *info);
    const char* file = strrchr(path, '/');
    if (strstr(path, "/d1s05.webm")) info->type = SDL_PATHTYPE_FILE;
    else if (strstr(path, "/movies/d1s06/")) note(atoi(file + 1)); /* (a picture's: read as missing) */
    else if (strstr(path, "/movies/d1s06") && !strchr(file, '.')) info->type = SDL_PATHTYPE_DIRECTORY;
    return info->type != SDL_PATHTYPE_NONE;
}

int movieVideoAvailable(void) { return 1; }
MovieVideo* movieVideoOpen(const char* path, char* err, size_t errCap) {
    snprintf(err, errCap, "%s", path);
    EXPECT(!video.open);
    video.open = 1;
    return &video;
}
void movieVideoClose(MovieVideo* v) {
    if (v == NULL) return;
    EXPECT(v->open);
    v->open = 0;
}
int movieVideoFrames(const MovieVideo* v) { return v->open ? 1000 : 0; }
int64_t movieVideoTime(const MovieVideo* v, int i) { return v->open ? (int64_t)i * (1000000000 / 15) : 0; }
int movieVideoFrameAt(const MovieVideo* v, int64_t t) {
    int64_t i = t * 15 / 1000000000;
    note((int)i + 1);
    return t < 0 ? -1 : i < 1000 ? (int)i : v->open * 999;
}
uint8_t* movieVideoDecode(MovieVideo* v, int i, int* w, int* h, char* err, size_t errCap) {
    snprintf(err, errCap, "%s", "");
    EXPECT(v->open && i >= 0 && i < 1000);
    *w = 32;
    *h = 24;
    return calloc(32 * 24, 4);
}

uint16_t vramShadow[VRAM_H][VRAM_W];
const char* texturePackRoot(void) { return "pack"; }
const char* texturePackVersion(void) { return "us"; }
int textureDumpEnabled(void) { return 0; }
const char* textureDumpRoot(void) { return NULL; }
uint64_t vramTileGeneration(int x, int y) { return (uint64_t)(x * 0 + y * 0) + 1; }
void displayToRgb(const GpuDisplay* d, uint8_t* out) { (void)d, (void)out; }
int pngWrite(const char* path, int w, int h, const uint8_t* rgb) { return path && w > 0 && h > 0 && rgb; }
int gvkHiScale(void) { return 2; }
int gvkHiPicture(int x0, int y0, int x1, int y1, const uint8_t* rgba, int w, int h, uint64_t id, int fx, int fy, int fw,
                 int fh, int mask) {
    (void)x0, (void)y0, (void)x1, (void)y1, (void)id, (void)fx, (void)fy, (void)fw, (void)fh, (void)mask;
    return rgba[(size_t)w * h * 4 - 1] == 0;
}
int settingsBool(const char* key, int def) { return key[0] ? def : 0; }
void settingsSet(const char* key, const char* value) { (void)key, (void)value; }
void settingsDescribe(const char* key, const char* comment) { (void)key, (void)comment; }

/* ---- a reader, until it has read all it wants ---------------------------------------------------------------- */

static void nothingToRead(SDL_Condition* wake, SDL_Mutex* lock) {
    (void)wake, (void)lock;
    mp.quit = 1;
}

/* What it read is the frame wanted and those after it, each once. */
static void readers(void) {
    asked = 0;
    mp.quit = 0;
    if (mp.lock != NULL) worker(NULL);
    EXPECT(asked <= AHEAD + 1);
    if (asked) EXPECT(lowest >= mp.want && highest <= (int64_t)mp.want + AHEAD);
}

/* ---- a movie ------------------------------------------------------------------------------------------------- */

enum {
    NONE,   /* between movies */
    BEGUN,  /* the video's stream, no frame yet */
    VIDEO,  /* at its frame 37 */
    FOLDER, /* the folder's at frame 12 */
    BARE,   /* a stream without pictures */
    SITUATIONS
};

static int buffer(int frame) { return frame % 2 * 256; }

/* The game's next frame, complete in VRAM. */
static void frame(int n) {
    moviePackFrame(n, 0, buffer(n), 480, buffer(n) + 224, 1);
    readers();
}

static void play(void) {
    moviePackEnd();
    readers();
    if (situation == NONE) return;
    moviePackBegin(1, situation == FOLDER ? 6 : situation == BARE ? 7 : 5, 1);
    readers();
    int last = situation == BEGUN ? 0 : situation == VIDEO ? 37 : 12;
    for (int n = 1; n <= last; n++) frame(n);
    EXPECT(mp.playing && mp.active == (situation != BARE));
}

/* The present pass asks for frame n: 1 with its picture. */
static int shown(int n) {
    MoviePicture p;
    if (!moviePackPicture(0, buffer(n), 320, 224, 0, &p)) return 0;
    static uint8_t copy[24][32 * 4];
    EXPECT(p.w == 32 && p.h == 24 && moviePackCopy(p.id, copy[0], sizeof copy[0]));
    return (uint32_t)p.id == (uint32_t)n;
}

static void ranges(void) { EXPECT(mp.want >= 0 && mp.want <= INT_MAX / 2); }

static void run(void) {
    readers();
    int next = 13 + (int)hostileBelow(30);
    for (int n = next; n < next + 3; n++) {
        moviePackSlice(n, 0, 0, 16, 224, 0, 0, 320, 224, 0);
        frame(n);
        int found = shown(n);
        if (mp.active && mp.disc == 1 && mp.stream == 5) EXPECT(found);
    }
    MoviePackStats stats;
    moviePackStats(&stats);
    EXPECT(stats.cacheFrames <= CACHE && stats.loadingFrames == 0);
    if (hostileBelow(4)) return;
    /* The next movie shows its pictures from the first frame on. */
    moviePackEnd();
    moviePackBegin(1, 5, 1);
    readers();
    frame(1);
    EXPECT(shown(1) && mp.want == 1);
}

/* A game's own states, a frame, a movie or its end after another: they go in as they are. */
static void sound(void) {
    int n = 0;
    situation = NONE;
    play();
    for (int i = 0; i < 4000; i++) {
        seed = (uint64_t)i;
        hostileState = seed * 977 + 5;
        size_t what = hostileBelow(20);
        if (what == 0) moviePackEnd();
        else if (what < 3) moviePackBegin(1, 5 + (int)hostileBelow(3), n = (int)hostileBelow(3));
        else frame(++n);
        EXPECT(stateSame(moviePackStateIo));
        readers();
    }
}

int main(void) {
    static const int32_t numbers[] = {INT_MIN, INT_MIN + 1, -1,             0,           1,
                                      900,     999999,      INT_MAX - 1000, INT_MAX - 7, INT_MAX};
    enum { NUMBERS = sizeof numbers / sizeof numbers[0] };
    mp.thread[0] = (SDL_Thread*)&video; /* (none is started: readers) */
    sound();
    for (situation = 0; situation < SITUATIONS; situation++) {
        seed = 0;
        play();
        hostileTake(moviePackStateIo);
        EXPECT(hostileLoad(moviePackStateIo, 0));
        for (int i = 0; i < 1000 + NUMBERS * 20; i++) {
            seed = (uint64_t)situation << 32 | (uint64_t)(i + 1);
            if (i % 8 == 0) play();
            int one = i - 1000; /* (after the random ones, each of the numbers) */
            int in = one < 0 ? hostileLoad(moviePackStateIo, seed)
                             : stateWith(moviePackStateIo, "want", 0, &numbers[one % NUMBERS], sizeof(int32_t));
            if (!in) continue;
            hostileState = seed;
            ranges();
            run();
        }
    }
    mp.thread[0] = NULL;
    moviePackShutdown();
    EXPECT(!video.open);
    printf("moviepackhostiletest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
