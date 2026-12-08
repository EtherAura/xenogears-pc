/*
 * The Android app's native entry (port/android, xg-mrj.3.6). SDL's activity
 * loads libSDL3.so and this library and calls its SDL_main on the SDL thread.
 * It:
 *   - sends stdout and stderr to logcat (tag "xenogears"): an app's are
 *     /dev/null otherwise, and the port reports on stderr; and the same lines
 *     to last-run.log in the app's external files folder (the internal one
 *     when there is none), the last run's moved to previous-run.log first:
 *     the crash report on the next start shows its end (xg-wm72t,
 *     CrashReport.java), and players have no logcat;
 *   - applies the start options: the lines KEY=VALUE of xenogears.env in the
 *     app's external files folder (Android/data/<package>/files), then the
 *     activity's arguments "--env KEY=VALUE;KEY=VALUE": an app has no
 *     environment of its own, and the port reads its XG_* options there
 *     (port/src/system/options.c). The file is the test route, in every build:
 *     only the app, adb (adb push xenogears.env /sdcard/Android/data/<package>/files/)
 *     and the player's computer over USB can write that folder, no other app.
 *     The activity passes "--env" only in a debuggable build (XgActivity
 *     testBuild: its intent's extras can come from any app). Either way only
 *     XG_* keys are taken, and not XG_ANDROID_*, which this loader sets itself;
 *   - takes the disc images the activity opened in the player's disc folder
 *     ("--image FD:NAME", "--bios FD:NAME": Storage Access Framework file
 *     descriptors, read in place through /proc/self/fd/FD), reads each
 *     image's SYSTEM.CNF for its release and disc (each disc of a .chd or
 *     .pbp through port/src/cd/container.c, as the game reads them; a .pbp's
 *     second disc is /proc/self/fd/FD#2), and sets XG_DISC,
 *     XG_DISC2 and XG_BIOS (unless the options set them already;
 *     "--bios-ask", no BIOS image: XG_ANDROID_BIOS_ASK, the game asks), each
 *     descriptor's file name as XG_ANDROID_NAME_<FD> (the settings menu shows
 *     it for the /proc path: port/src/system/android.c androidPathName), and the
 *     app's version, "--app-version NAME" (XG_APP_VERSION: save states
 *     record it, port/src/system/statefile.c), and the app's processes the
 *     system says crashed, "--crashed LIST" (XG_ANDROID_CRASHED: the safe
 *     start's, port/src/gpu/vk_safestart.c);
 *   - picks the game library of the region (libxenogears-us.so or -jp.so:
 *     "--region jp", XG_REGION=jp, else the region of the discs found, US
 *     first) and of the engine (xg-mrj.3.21: libxenogears-enhanced-<region>.so
 *     when settings.ini's engine is enhanced, or XG_ENGINE=enhanced, and the
 *     app carries it; else the Original's), tells the game which engines the
 *     app carries for that region and which one was asked for
 *     (XG_ANDROID_ENGINES, XG_ANDROID_ENGINE_ASKED: port/src/system/engine.c,
 *     where a change of engine restarts the app), loads it into a reservation
 *     of our own (android_dlopen_ext) wherever the system puts that, as Linux
 *     releases run at randomised addresses (xg-89ft.12; a save state from a
 *     run at another address converts, port/src/system/stateportable.h, and
 *     one without a safe point holds for its run only). An app's process is
 *     the zygote's fork, whose layout is chosen once per boot: the address
 *     moves with each boot and, by a few MB to tens of MB, with what was
 *     mapped before it, and may repeat (the Android 16 emulator, xg-89ft.78:
 *     six starts of two apps between 0x78fb9c400000 and 0x78fb9f800000, two
 *     of them at the same address).
 *     XG_LOAD_ADDRESS, a developer's switch, asks for a fixed address instead;
 *   - runs the library's xenogearsMain (port/src/main.c) with the remaining
 *     arguments on a thread of its own, whose stack lies BELOW the library
 *     in the same reservation. The game switches to stacks of its own
 *     (port/src/system/gamestack.c; Battling's coroutines in its BSS), and
 *     what it calls there may call Java (SDL's joystick polling, window
 *     style, clipboard...). ART throws StackOverflowError when a stack
 *     pointer is below the thread's stack's end; the library's stacks are
 *     above it, which ART accepts. The thread is attached to ART on its own
 *     stack before the game starts: attaching protects the stack's lowest
 *     pages and drops (MADV_DONTNEED) everything from there up to the stack
 *     pointer, which, done on a game stack, would take the library's own
 *     data with it (a dropped page of a library reads back as the file:
 *     its relocations undone).
 * The reservation: 1 MB of padding (ART's protected pages), the thread's
 * 8 MB stack, the game library from 16 MB on.
 */

#include <android/dlext.h>
#include <android/log.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/system_properties.h>
#include <sys/uio.h>
#include <time.h>
#include <unistd.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <SDL3/SDL_system.h>

#include "cd/cd_internal.h" /* the .chd and .pbp reader (container.c) */

#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif

#define TAG "xenogears"

/* The reservation is address space only, wherever mmap puts it (the system's
 * randomisation). XG_LOAD_ADDRESS (hex) asks for a fixed address: the same
 * addresses at every start, for tools that compare memory across runs (a
 * suggestion, from before xg-89ft.12, that suits a 39-bit (arm64) and a
 * 47-bit (x86-64) address space alike: 0x5800000000 on arm64, 0x200000000000
 * on x86-64, below app_process and far below the top-down mappings). */
#if !defined(__aarch64__) && !defined(__x86_64__)
#error "the app's ABIs are arm64-v8a and x86_64: a 64-bit address space for the reservation"
#endif
#define LOAD_RESERVE (1ull << 30)
/* The reservation's start where the system chooses it: 2 MB-aligned, as the fixed address was. The
 * library's LOAD segments are aligned to 16 KB (p_align, for 16 KB-page devices), and an ELF load
 * bias is a multiple of that; a 4 KB-page kernel's mmap gives 4 KB-aligned addresses (the Android 13
 * emulator: 0x724bbf536000, xg-89ft.78). */
#define LOAD_ALIGN (2ull << 20)
#define THREAD_STACK_AT (1ull << 20)
#define THREAD_STACK (8ull << 20)
#define LIBRARY_AT (16ull << 20)

/* ---- stdout and stderr to logcat, and to a file ---------------------------------- */

/* The file (xg-wm72t) is what the crash report on the next start shows of the run
 * (port/android/app/.../CrashReport.java, which reads these names and this first line): one
 * file per run, last-run.log, the run before's moved to previous-run.log at the start, before
 * anything is written. A process of the app other than its main one (XgNetplayActivity's
 * ":netplay") runs beside the main one and keeps files of its own (last-run-netplay.log). The
 * first line names the process, which the report matches with the exit's pid. Each line is
 * written as it comes, in one writev and no stdio buffer, so what a crash leaves is in the
 * file. At LOG_CAP the file keeps its start (the first line and LOG_HEAD_LINES more: the
 * loader's lines, the GPU's) and its newest LOG_KEEP bytes: a crash after hours of play still
 * has its end. Only the pump thread writes it. */
#define LOG_CAP (1 << 20)
#define LOG_KEEP (256 << 10)
#define LOG_HEAD_LINES 40
#define LOG_HEAD_MAX (16 << 10)

static int logPipe[2];
static int logFile = -1;
static off_t logSize;  /* the file's size */
static off_t logHead;  /* the end of its start, kept when it is trimmed */
static int logHeadLines;

/* The part of this process's name after ':' ("netplay"), "" for the app's main process; only
 * letters, digits, '_' and '.' (CrashReport.logName keeps the same). */
static void processSuffix(char* out, size_t size) {
    out[0] = '\0';
    char name[256];
    int fd = open("/proc/self/cmdline", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return;
    ssize_t n = read(fd, name, sizeof name - 1);
    close(fd);
    if (n <= 0) return;
    name[n] = '\0';
    const char* colon = strchr(name, ':');
    if (colon == NULL) return;
    size_t k = 0;
    for (const char* c = colon + 1; *c != '\0' && k + 1 < size; c++) {
        if ((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || *c == '_' ||
            *c == '.') {
            out[k++] = *c;
        }
    }
    out[k] = '\0';
}

static void logFileOff(void) {
    if (logFile >= 0) close(logFile);
    logFile = -1;
}

static void openLogFile(const char* folder) {
    char suffix[40], last[1024], previous[1024];
    if (folder == NULL) return;
    processSuffix(suffix, sizeof suffix);
    const char* dash = suffix[0] != '\0' ? "-" : "";
    if (snprintf(last, sizeof last, "%s/last-run%s%s.log", folder, dash, suffix) >= (int)sizeof last ||
        snprintf(previous, sizeof previous, "%s/previous-run%s%s.log", folder, dash, suffix) >= (int)sizeof previous) {
        return;
    }
    rename(last, previous); /* none at the first start */
    logFile = open(last, O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0600); /* read back by trimLog */
    if (logFile < 0) return;
    char when[32] = "?", header[160];
    time_t now = time(NULL);
    struct tm utc;
    if (gmtime_r(&now, &utc) != NULL) strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S UTC", &utc);
    int n = snprintf(header, sizeof header, "xenogears log: process %d%s%s%s, started %s\n", (int)getpid(),
                     suffix[0] != '\0' ? " (" : "", suffix, suffix[0] != '\0' ? ")" : "", when);
    if (n <= 0 || n >= (int)sizeof header || write(logFile, header, (size_t)n) != n) {
        logFileOff();
        return;
    }
    logSize = logHead = n;
}

/* At LOG_CAP: the start, a line that says lines were left out, then the newest LOG_KEEP bytes
 * from their first whole line on. */
static void trimLog(void) {
    static const char mark[] = "[... lines left out: this file keeps the start of the run and its newest lines ...]\n";
    off_t from = logSize - LOG_KEEP > logHead ? logSize - LOG_KEEP : logHead;
    size_t want = (size_t)(logSize - from);
    char* keep = malloc(want > 0 ? want : 1);
    if (keep == NULL || pread(logFile, keep, want, from) != (ssize_t)want) {
        free(keep);
        logFileOff();
        return;
    }
    size_t skip = 0;
    if (from > logHead) {
        const char* nl = memchr(keep, '\n', want);
        skip = nl != NULL ? (size_t)(nl - keep) + 1 : want;
    }
    size_t rest = want - skip;
    off_t end = logHead + (off_t)(sizeof mark - 1) + (off_t)rest;
    if (pwrite(logFile, mark, sizeof mark - 1, logHead) != (ssize_t)(sizeof mark - 1) ||
        pwrite(logFile, keep + skip, rest, logHead + (off_t)(sizeof mark - 1)) != (ssize_t)rest ||
        ftruncate(logFile, end) != 0 || lseek(logFile, end, SEEK_SET) != end) {
        free(keep);
        logFileOff();
        return;
    }
    free(keep);
    logSize = end;
}

static void logLine(const char* line, size_t len) {
    if (logFile < 0) return;
    if (logSize + (off_t)len + 1 > LOG_CAP) trimLog();
    if (logFile < 0) return;
    struct iovec parts[2] = {{(void*)line, len}, {(void*)"\n", 1}};
    if (writev(logFile, parts, 2) != (ssize_t)len + 1) {
        logFileOff(); /* storage full, or gone: logcat only from here */
        return;
    }
    logSize += (off_t)len + 1;
    if (logHeadLines < LOG_HEAD_LINES && logSize <= LOG_HEAD_MAX) {
        logHead = logSize;
        logHeadLines++;
    } else {
        logHeadLines = LOG_HEAD_LINES;
    }
}

static void* logPump(void* arg) {
    (void)arg;
    char buffer[4096];
    size_t have = 0;
    for (;;) {
        ssize_t n = read(logPipe[0], buffer + have, sizeof buffer - 1 - have);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            break;
        }
        have += (size_t)n;
        buffer[have] = '\0';
        char* start = buffer;
        char* nl;
        while ((nl = strchr(start, '\n')) != NULL) {
            *nl = '\0';
            __android_log_write(ANDROID_LOG_INFO, TAG, start);
            logLine(start, (size_t)(nl - start));
            start = nl + 1;
        }
        have = strlen(start);
        if (have == sizeof buffer - 1) { /* a line longer than the buffer: as it is */
            __android_log_write(ANDROID_LOG_INFO, TAG, start);
            logLine(start, have);
            have = 0;
        } else {
            memmove(buffer, start, have);
        }
    }
    return NULL;
}

static void logToLogcat(const char* folder) {
    if (pipe(logPipe) != 0) return;
    openLogFile(folder);
    setvbuf(stdout, NULL, _IOLBF, 0);
    setvbuf(stderr, NULL, _IOLBF, 0);
    dup2(logPipe[1], STDOUT_FILENO);
    dup2(logPipe[1], STDERR_FILENO);
    pthread_t t;
    if (pthread_create(&t, NULL, logPump, NULL) == 0) pthread_detach(t);
}

/* ---- start options ---------------------------------------------------------- */

/* A key the options may set: XG_ and capitals, digits or '_' after it, but none of the
 * loader's own (XG_ANDROID_FILES, _NAME_<FD>, _ENGINES...: what it tells the game). */
static int optionKey(const char* key) {
    if (strncmp(key, "XG_", 3) != 0 || key[3] == '\0' || strncmp(key, "XG_ANDROID_", 11) == 0) return 0;
    for (const char* c = key + 3; *c != '\0'; c++) {
        if (!((*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || *c == '_')) return 0;
    }
    return 1;
}

static void setOption(const char* line) {
    while (*line == ' ' || *line == '\t') line++;
    if (*line == '#' || *line == '\0') return;
    const char* eq = strchr(line, '=');
    if (eq == NULL || eq == line) return;
    char key[128];
    size_t k = (size_t)(eq - line);
    if (k >= sizeof key) {
        fprintf(stderr, "loader: an option's key of %zu characters refused\n", k);
        return;
    }
    memcpy(key, line, k);
    key[k] = '\0';
    while (k > 0 && (key[k - 1] == ' ' || key[k - 1] == '\t')) key[--k] = '\0';
    if (!optionKey(key)) {
        fprintf(stderr, "loader: %s refused: an option is an XG_* key, and not the loader's own XG_ANDROID_*\n", key);
        return;
    }
    setenv(key, eq + 1, 1);
    fprintf(stderr, "loader: %s set\n", key);
}

static void readEnvFile(const char* folder) {
    char path[1024];
    if (snprintf(path, sizeof path, "%s/xenogears.env", folder) >= (int)sizeof path) {
        fprintf(stderr, "loader: the files folder's path is too long for its options file\n");
        return;
    }
    FILE* f = fopen(path, "r");
    if (f == NULL) return;
    char line[2048];
    int number = 0;
    while (fgets(line, sizeof line, f) != NULL) {
        number++;
        size_t n = strlen(line);
        if (n == sizeof line - 1 && line[n - 1] != '\n' && !feof(f)) {
            /* longer than the buffer: the whole line refused (its rest is no line of its own) */
            int c;
            while ((c = fgetc(f)) != EOF && c != '\n') {
            }
            fprintf(stderr, "loader: %s line %d refused: longer than %zu characters\n", path, number,
                    sizeof line - 2);
            continue;
        }
        line[strcspn(line, "\r\n")] = '\0';
        setOption(line);
    }
    fclose(f);
    fprintf(stderr, "loader: options from %s\n", path);
}

/* "KEY=VALUE;KEY=VALUE" from one argument. */
static void setOptions(const char* list) {
    char* copy = strdup(list);
    if (copy == NULL) return;
    char* save = NULL;
    for (char* item = strtok_r(copy, ";", &save); item != NULL; item = strtok_r(NULL, ";", &save)) setOption(item);
    free(copy);
}

/* ---- the engine ---------------------------------------------------------------- */

/* Options needed before the engine loads use the same settings file as the game. */
static int savedOption(const char* key, char* value, size_t size) {
    char path[1024];
    const char* file = getenv("XG_SETTINGS");
    if (file != NULL && file[0] != '\0') {
        if (strcmp(file, "none") == 0) return 0;
        snprintf(path, sizeof path, "%s", file);
    } else {
        char* pref = SDL_GetPrefPath(NULL, "xenogears");
        if (pref == NULL) return 0;
        snprintf(path, sizeof path, "%ssettings.ini", pref);
        SDL_free(pref);
    }
    FILE* f = fopen(path, "r");
    if (f == NULL) return 0;
    char line[512];
    size_t len = strlen(key);
    int found = 0;
    while (fgets(line, sizeof line, f) != NULL) {
        char* p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (strncmp(p, key, len) != 0) continue;
        p += len;
        while (*p == ' ' || *p == '\t') p++;
        if (*p != '=') continue;
        p++;
        while (*p == ' ' || *p == '\t') p++;
        p[strcspn(p, " \t\r\n")] = '\0';
        SDL_strlcpy(value, p, size);
        found = 1; /* the last one counts, as in settings.c */
    }
    fclose(f);
    return found;
}

static int enhancedAsked(void) {
    const char* engine = getenv("XG_ENGINE");
    char saved[32];
    if (engine == NULL || engine[0] == '\0') {
        if (!savedOption("engine", saved, sizeof saved)) return 0;
        engine = saved;
    }
    return SDL_strcasecmp(engine, "enhanced") == 0;
}

/* Blackmoon Forest at 16:9 on Tensor G5: specialise the lighting passes,
 * use their compute barriers and take the exact nearest presentation path.
 * Start GPU-budgeted Auto at 1x; it still grows with measured headroom. */
static void offlineRenderDefaults(void) {
    char soc[PROP_VALUE_MAX];
    if (__system_property_get("ro.soc.model", soc) == 0 || strcmp(soc, "Tensor G5") != 0) return;
    setenv("XG_EXPERIMENT_LIGHT_SPECIALIZE", "1", 0);
    setenv("XG_EXPERIMENT_LIGHT_BARRIERS", "1", 0);
    setenv("XG_EXPERIMENT_PRESENT_NEAREST", "1", 0);
    char seed[16];
    if (getenv("XG_UPSCALE_AUTO_START") == NULL && !savedOption("upscale_auto_start", seed, sizeof seed)) {
        SDL_setenv_unsafe("XG_UPSCALE_AUTO_START", "1", 0); /* settingsGet reads SDL's environment */
    }
}

/* Whether the app carries a library: beside this one, where the system put the app's
 * libraries (extracted at install: useLegacyPackaging). Libraries kept in the APK
 * itself ("base.apk!/lib/...") cannot be looked at: counted as there. */
static int carried(const char* name) {
    Dl_info self;
    if (dladdr((void*)carried, &self) == 0 || self.dli_fname == NULL) return 1;
    const char* slash = strrchr(self.dli_fname, '/');
    if (slash == NULL || strchr(self.dli_fname, '!') != NULL) return 1;
    char path[1024];
    snprintf(path, sizeof path, "%.*s/%s", (int)(slash - self.dli_fname), self.dli_fname, name);
    return access(path, R_OK) == 0;
}

/* ---- disc images from file descriptors ----------------------------------------- */

#define SECTOR 2352

/* A sector's 2048 bytes of user data, in an image of raw 2352-byte sectors, of MODE2/2336 ones (without sync and
 * header) or of 2048-byte ones (a cooked .iso): the size its ISO 9660 volume descriptor at sector 16 is found with
 * (the game reads all three: port/src/cd/disc.c). */
static int sectorBytes(int fd) {
    static const int sizes[3] = {SECTOR, 2048, 2336};
    unsigned char v[8];
    for (int i = 0; i < 3; i++) {
        off_t at = (off_t)16 * sizes[i] + (sizes[i] == SECTOR ? 16 : sizes[i] == 2336 ? 8 : 0);
        if (sizes[i] == SECTOR) {
            if (pread(fd, v, 8, at + 8) == 8 && memcmp(v, "\1CD001", 6) == 0) return SECTOR; /* Mode 2 */
            if (pread(fd, v, 8, at) == 8 && memcmp(v, "\1CD001", 6) == 0) return SECTOR;     /* Mode 1 */
        } else if (pread(fd, v, 8, at) == 8 && memcmp(v, "\1CD001", 6) == 0) {
            return sizes[i];
        }
    }
    return 0;
}

/* An image being told apart: a raw file's descriptor, or one disc of a .chd or .pbp (container.c). */
typedef struct {
    int fd;
    CdContainer* disc;
} Source;

static int readUser(const Source* src, long lba, unsigned char* out) {
    unsigned char raw[SECTOR];
    if (src->disc != NULL) {
        /* LBA 0 is track 1's INDEX 01: after its pregap when the image keeps that. */
        const CdContainerTrack* t = cdContainerTrack(src->disc, 0);
        int bytes = t->sectorBytes;
        if (!cdContainerRead(src->disc, 0, (int)lba + (t->pregapStored ? t->pregap : 0), raw)) return 0;
        memcpy(out, raw + (bytes == 2048 ? 0 : bytes == 2336 ? 8 : raw[15] == 2 ? 24 : 16), 2048);
        return 1;
    }
    int fd = src->fd;
    int bytes = sectorBytes(fd);
    if (bytes == 2048 || bytes == 2336) {
        return pread(fd, out, 2048, (off_t)lba * bytes + (bytes == 2336 ? 8 : 0)) == 2048;
    }
    if (pread(fd, raw, SECTOR, (off_t)lba * SECTOR) != SECTOR) return 0;
    memcpy(out, raw + (raw[15] == 2 ? 24 : 16), 2048);
    return 1;
}

/* The boot file SYSTEM.CNF names (cdrom:\SLUS_006.64;1 -> SLUS_006.64), from the ISO 9660
 * root directory. */
static int bootName(const Source* src, char* out, size_t size) {
    unsigned char s[2048];
    if (!readUser(src, 16, s) || memcmp(s + 1, "CD001", 5) != 0) return 0;
    uint32_t root = s[156 + 2] | s[156 + 3] << 8 | s[156 + 4] << 16 | (uint32_t)s[156 + 5] << 24;
    uint32_t rootSize = s[156 + 10] | s[156 + 11] << 8 | s[156 + 12] << 16 | (uint32_t)s[156 + 13] << 24;
    for (uint32_t at = 0; at < rootSize && at < 16 * 2048; at += 2048) {
        if (!readUser(src, root + at / 2048, s)) return 0;
        for (int i = 0; i < 2048 && s[i] != 0; i += s[i]) {
            int len = s[i + 32];
            if (len >= 10 && memcmp(s + i + 33, "SYSTEM.CNF", 10) == 0) {
                uint32_t lba = s[i + 2] | s[i + 3] << 8 | s[i + 4] << 16 | (uint32_t)s[i + 5] << 24;
                unsigned char cnf[2049];
                if (!readUser(src, lba, cnf)) return 0;
                cnf[2048] = 0;
                const char* p = strstr((const char*)cnf, "cdrom:");
                if (p == NULL) return 0;
                p += 6;
                while (*p == '\\' || *p == '/') p++;
                size_t n = strcspn(p, ";\r\n ");
                if (n == 0 || n >= size) return 0;
                memcpy(out, p, n);
                out[n] = 0;
                return 1;
            }
        }
    }
    return 0;
}

typedef struct {
    char path[64];
    char name[96]; /* as the folder names it (the log's) */
    int region;    /* 0 US, 1 JP */
    int disc;      /* 1, 2 */
    int cut;       /* shorter than its volume descriptor says (wholeness) */
} Image;

static Image images[8];
static int imageCount;
static char biosPath[64];
static int biosAsk; /* "--bios-ask": the activity found no BIOS image and none was chosen */

/* "FD:NAME": the file's name for its descriptor's /proc path (androidPathName). */
static void rememberName(const char* arg) {
    const char* name = strchr(arg, ':');
    char key[40];
    if (name == NULL || name[1] == '\0') return;
    snprintf(key, sizeof key, "XG_ANDROID_NAME_%d", atoi(arg));
    setenv(key, name + 1, 1);
}

/* Whether a raw image holds all its volume (xg-hmz8c, GitHub #16): the sectors its ISO 9660 volume
 * descriptor counts (sector 16, offset 80, little-endian) times its sector size, against the file's
 * size. A copy that stopped early (a download or a copy cut short) is shorter; the retail images are
 * exactly that long (all four measured), a patched one may be longer. A container's is not
 * looked at (1). */
static int wholeness(const Source* src, long long* have, long long* want) {
    *have = *want = 0;
    if (src->disc != NULL) return 1;
    unsigned char s[2048];
    struct stat st;
    int bytes = sectorBytes(src->fd);
    if (bytes == 0 || !readUser(src, 16, s) || fstat(src->fd, &st) != 0) return 1;
    uint32_t sectors = s[80] | s[81] << 8 | s[82] << 16 | (uint32_t)s[83] << 24;
    *have = (long long)st.st_size;
    *want = (long long)sectors * bytes;
    return *have >= *want;
}

/* Disc `number` of a container's (1 for a raw image's): the release and disc by the boot file. */
static void identify(const Source* src, int number, const char* arg) {
    int fd = src->fd;
    const char* name = strchr(arg, ':');
    char boot[32];
    if (!bootName(src, boot, sizeof boot)) {
        fprintf(stderr, "loader: %s: not a disc image of this game\n", name ? name + 1 : arg);
        return;
    }
    /* XENOGEAR.EXE: Megera's Russian edition of the US discs, either disc (its number in sector 23's
     * DS01_XENOGEARS / DS02_XENOGEARS; the game checks the image, cd/verify.c) */
    static const struct { const char* boot; int region, disc; } known[] = {
        {"SLUS_006.64", 0, 1}, {"SLUS_006.69", 0, 2}, {"SLPS_011.60", 1, 1}, {"SLPS_011.61", 1, 2},
        {"XENOGEAR.EXE", 0, 0}};
    unsigned char id[2048];
    for (size_t k = 0; k < sizeof known / sizeof known[0]; k++) {
        if (strcmp(boot, known[k].boot) != 0) continue;
        int disc = known[k].disc;
        if (disc == 0 && readUser(src, 23, id) && memcmp(id, "DS0", 3) == 0 && memcmp(id + 4, "_XENOGEARS", 10) == 0)
            disc = id[3] == '1' ? 1 : id[3] == '2' ? 2 : 0;
        if (disc != 0 && imageCount < 8) {
            Image* im = &images[imageCount++];
            snprintf(im->path, sizeof im->path, number == 1 ? "/proc/self/fd/%d" : "/proc/self/fd/%d#%d", fd, number);
            snprintf(im->name, sizeof im->name, "%s", name ? name + 1 : arg);
            rememberName(arg);
            im->region = known[k].region;
            im->disc = disc;
            long long have, want;
            im->cut = !wholeness(src, &have, &want);
            fprintf(stderr, "loader: %s: %s Disc %d (%s)\n", im->name, im->region ? "JP" : "US", im->disc, boot);
            if (im->cut) {
                fprintf(stderr, "loader: %s: %lld bytes, but its volume needs %lld: cut short (a whole copy of "
                        "this disc is used before it)\n", im->name, have, want);
            }
            return;
        }
    }
    fprintf(stderr, "loader: %s: boot file %s is not Xenogears\n", name ? name + 1 : arg, boot);
}

/* A stream of the descriptor's file of its own (container.c takes and closes it), or NULL. */
static FILE* streamOf(int fd) {
    int copy = dup(fd);
    FILE* f = copy >= 0 ? fdopen(copy, "rb") : NULL;
    if (f == NULL && copy >= 0) close(copy);
    return f;
}

/* "--image FD:NAME": the disc, or each disc of a .chd or .pbp. */
static void addImage(const char* arg) {
    int fd = atoi(arg);
    const char* name = strchr(arg, ':');
    name = name ? name + 1 : arg;
    if (fd <= 0) {
        fprintf(stderr, "loader: %s: not a disc image of this game\n", name);
        return;
    }
    FILE* probe = streamOf(fd);
    int kind = cdContainerKind(probe);
    if (probe != NULL) fclose(probe);
    if (kind == CD_CONTAINER_NONE) {
        Source raw = {fd, NULL};
        identify(&raw, 1, arg);
        return;
    }
    int discs = 1;
    for (int k = 1; k <= discs; k++) {
        char why[256] = "it cannot be opened";
        FILE* f = streamOf(fd);
        Source src = {fd, f != NULL ? cdContainerOpen(f, k, why, sizeof why) : NULL};
        if (src.disc == NULL) {
            fprintf(stderr, "loader: %s: %s\n", name, why);
            return;
        }
        discs = cdContainerDiscCount(src.disc);
        identify(&src, k, arg);
        cdContainerClose(src.disc);
    }
}

/* The image of a release's disc: the first whole copy (the activity passes the folder's images by
 * name), else the first copy. */
static const Image* imageOf(int region, int disc) {
    const Image* first = NULL;
    for (int i = 0; i < imageCount; i++) {
        if (images[i].region != region || images[i].disc != disc) continue;
        if (!images[i].cut) return &images[i];
        if (first == NULL) first = &images[i];
    }
    return first;
}

static const char* imageFor(int region, int disc) {
    const Image* im = imageOf(region, disc);
    return im != NULL ? im->path : NULL;
}

/* Which copy is used, when the folder holds more than one of a disc: the log names each. */
static void logCopies(void) {
    for (int region = 0; region < 2; region++) {
        for (int disc = 1; disc <= 2; disc++) {
            const Image* used = imageOf(region, disc);
            int copies = 0;
            for (int i = 0; i < imageCount; i++) copies += images[i].region == region && images[i].disc == disc;
            if (used == NULL || copies < 2) continue;
            fprintf(stderr, "loader: %d copies of %s Disc %d; %s is used\n", copies, region ? "JP" : "US", disc,
                    used->name);
            for (int i = 0; i < imageCount; i++) {
                if (images[i].region == region && images[i].disc == disc && &images[i] != used) {
                    fprintf(stderr, "loader:   %s left out%s\n", images[i].name, images[i].cut ? " (cut short)" : "");
                }
            }
        }
    }
}

/* ---- the game library -------------------------------------------------------- */

static void* reservation;

/* XG_LOAD_ADDRESS: hexadecimal (0x optional); unset, empty or 0: none (the system's choice). One
 * that is not a whole number, not page-aligned or runs past the address space is refused: none. */
static uint64_t loadAddress(void) {
    const char* pick = getenv("XG_LOAD_ADDRESS");
    if (pick == NULL || pick[0] == '\0') return 0;
    char* end = NULL;
    errno = 0;
    unsigned long long v = strtoull(pick, &end, 16);
    long page = sysconf(_SC_PAGESIZE);
    if (pick[0] == '-' || errno != 0 || end == pick || *end != '\0' || (page > 0 && v % (unsigned long long)page != 0) ||
        v > UINTPTR_MAX - LOAD_RESERVE) {
        fprintf(stderr, "loader: XG_LOAD_ADDRESS %s refused (a page-aligned hexadecimal address, or 0): the "
                "system's choice instead\n", pick);
        return 0;
    }
    return v;
}

/* LOAD_RESERVE of address space where the system puts it, its start aligned to LOAD_ALIGN: a mapping
 * LOAD_ALIGN wider, the parts outside the aligned range given back. */
static void* reserveAnywhere(void) {
    void* wide = mmap(NULL, LOAD_RESERVE + LOAD_ALIGN, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (wide == MAP_FAILED) return MAP_FAILED;
    uintptr_t lo = (uintptr_t)wide;
    uintptr_t start = (lo + LOAD_ALIGN - 1) & ~(uintptr_t)(LOAD_ALIGN - 1);
    if (start > lo) munmap(wide, start - lo);
    munmap((void*)(start + LOAD_RESERVE), lo + LOAD_ALIGN - start); /* the rest above it */
    return (void*)start;
}

/* The reservation where the system puts it (or at XG_LOAD_ADDRESS; taken,
 * anywhere), the library in it above the padding, the thread's own stack
 * below the library. */
static void* loadGame(const char* name) {
    uint64_t want = loadAddress();
    void* at = MAP_FAILED;
    if (want != 0) {
        at = mmap((void*)(uintptr_t)want, LOAD_RESERVE, PROT_NONE,
                  MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED_NOREPLACE, -1, 0);
        int why = errno;
        if (at != MAP_FAILED && at != (void*)(uintptr_t)want) {
            munmap(at, LOAD_RESERVE); /* a kernel that took the address as a hint: something is there */
            at = MAP_FAILED;
            why = EEXIST;
        }
        if (at == MAP_FAILED) {
            fprintf(stderr, "loader: no reservation at 0x%llx (%s): the system's choice instead\n",
                    (unsigned long long)want, strerror(why));
        }
    }
    if (at == MAP_FAILED) at = reserveAnywhere();
    if (at == MAP_FAILED) {
        fprintf(stderr, "loader: no address space for the game: %s\n", strerror(errno));
        return NULL;
    }
    char* base = at;
    if (mmap(base + THREAD_STACK_AT, THREAD_STACK, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED,
             -1, 0) == MAP_FAILED) {
        fprintf(stderr, "loader: no stack for the game thread: %s\n", strerror(errno));
        munmap(base, LOAD_RESERVE);
        return NULL;
    }
    android_dlextinfo info = {0};
    info.flags = ANDROID_DLEXT_RESERVED_ADDRESS;
    info.reserved_addr = base + LIBRARY_AT;
    info.reserved_size = LOAD_RESERVE - LIBRARY_AT;
    void* h = android_dlopen_ext(name, RTLD_NOW | RTLD_LOCAL, &info);
    if (h == NULL) {
        fprintf(stderr, "loader: %s: %s\n", name, dlerror());
        munmap(base, LOAD_RESERVE);
        return NULL;
    }
    fprintf(stderr, "loader: %s at %p\n", name, (void*)(base + LIBRARY_AT));
    reservation = base;
    return h;
}

typedef struct {
    int (*entry)(int, char**);
    int argc;
    char** argv;
    int status;
} GameRun;

static void* gameThread(void* arg) {
    GameRun* run = arg;
    SDL_GetAndroidJNIEnv(); /* attached to ART here, on this thread's own stack (above) */
    run->status = run->entry(run->argc, run->argv);
    return NULL;
}

/* A start that failed (status not 0: the game's main or the loader) ends its process here, with that
 * status (xg-kj77p, GitHub #16). Returned to SDL, it finished the activity and left the process
 * cached: Android kept no exit of it (or the system's sweep, much later), so the player saw the game
 * close and the next start offered no report. Ended here, it is an exit of its own with that status
 * (ApplicationExitInfo REASON_EXIT_SELF), which the next start's report shows with this run's log
 * (CrashReport.java). The log's last lines reach the pump first, as port/src/system/quit.c
 * processEnd waits for them. The app's other processes (XgNetplayActivity's ":netplay", whose
 * activity hands the player back to the game when it finishes) return to SDL as before. */
static int ended(int status) {
    char suffix[40];
    processSuffix(suffix, sizeof suffix);
    if (status == 0 || suffix[0] != '\0') return status;
    fprintf(stderr, "loader: the game ended with status %d\n", status);
    fflush(NULL);
    for (int i = 0; i < 50; i++) { /* at most half a second */
        int unread = 0;
        if (ioctl(STDERR_FILENO, FIONREAD, &unread) != 0 || unread == 0) break;
        usleep(10000);
    }
    usleep(20000); /* the pump's last line on its way to the file and logcat */
    _exit(status & 0xff ? status & 0xff : 1);
}

/* xenogearsMain on a thread whose stack is below the library (above). */
static int runGame(int (*entry)(int, char**), int argc, char** argv) {
    GameRun run = {entry, argc, argv, 1};
    pthread_attr_t attr;
    pthread_t t;
    if (pthread_attr_init(&attr) != 0 ||
        pthread_attr_setstack(&attr, (char*)reservation + THREAD_STACK_AT, THREAD_STACK) != 0 ||
        pthread_create(&t, &attr, gameThread, &run) != 0) {
        fprintf(stderr, "loader: no game thread: %s\n", strerror(errno));
        return 1;
    }
    pthread_attr_destroy(&attr);
    pthread_setname_np(t, "xenogears");
    pthread_join(t, NULL);
    return run.status;
}

int SDL_main(int argc, char* argv[]) {
    const char* files = SDL_GetAndroidExternalStoragePath();
    logToLogcat(files != NULL ? files : SDL_GetAndroidInternalStoragePath());
    if (files != NULL) {
        setenv("XG_ANDROID_FILES", files, 1);
        readEnvFile(files);
    }
    /* The activity's own arguments come off; the rest go to the game. */
    const char* region = getenv("XG_REGION");
    int out = 1;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--region") == 0 && i + 1 < argc) {
            region = argv[++i];
        } else if (strcmp(argv[i], "--env") == 0 && i + 1 < argc) {
            setOptions(argv[++i]);
        } else if (strcmp(argv[i], "--netplay-options") == 0 && i + 5 < argc) {
            setenv("XG_NETPLAY_CODE", argv[++i], 1);
            setenv("XG_NETPLAY_ROSTER", argv[++i], 1);
            setenv("XG_NETPLAY_PARTY", argv[++i], 1);
            setenv("XG_ENGINE", argv[++i], 1);
            setenv("XG_NETPLAY_STATUS_FILE", argv[++i], 1);
            setenv("XG_NETPLAY_STATUS", "1", 1);
        } else if (strcmp(argv[i], "--netplay-intro-file") == 0 && i + 1 < argc) {
            setenv("XG_NETPLAY_INTRO_FILE", argv[++i], 1);
        } else if (strcmp(argv[i], "--image") == 0 && i + 1 < argc) {
            addImage(argv[++i]);
        } else if (strcmp(argv[i], "--app-version") == 0 && i + 1 < argc) {
            i++;
            if (getenv("XG_APP_VERSION") == NULL) setenv("XG_APP_VERSION", argv[i], 1);
        } else if (strcmp(argv[i], "--crashed") == 0 && i + 1 < argc) {
            setenv("XG_ANDROID_CRASHED", argv[++i], 1);
        } else if (strcmp(argv[i], "--bios") == 0 && i + 1 < argc) {
            snprintf(biosPath, sizeof biosPath, "/proc/self/fd/%d", atoi(argv[++i]));
            rememberName(argv[i]);
        } else if (strcmp(argv[i], "--bios-ask") == 0) {
            biosAsk = 1;
        } else {
            argv[out++] = argv[i];
        }
    }
    argv[out] = NULL;
    argc = out;
    /* The region: asked for, else the discs' (US first), else US. */
    int jp = region != NULL ? SDL_strcasecmp(region, "jp") == 0 : imageFor(0, 1) == NULL && imageFor(1, 1) != NULL;
    logCopies();
    const char* disc1 = imageFor(jp, 1);
    const char* disc2 = imageFor(jp, 2);
    if (disc1 != NULL && getenv("XG_DISC") == NULL) setenv("XG_DISC", disc1, 1);
    if (disc2 != NULL && getenv("XG_DISC2") == NULL) setenv("XG_DISC2", disc2, 1);
    /* No BIOS image found or chosen, and the start options name none: the game asks for one
     * (port/src/system/android.c androidBiosAsk). */
    if (biosAsk && !biosPath[0] && getenv("XG_BIOS") == NULL) setenv("XG_ANDROID_BIOS_ASK", "1", 1);
    if (getenv("XG_BIOS") == NULL) setenv("XG_BIOS", biosPath[0] ? biosPath : "none", 1);
    const char* tag = jp ? "jp" : "us";
    char name[64], enhanced[64];
    snprintf(enhanced, sizeof enhanced, "libxenogears-enhanced-%s.so", tag);
    int asked = enhancedAsked(), haveEnhanced = carried(enhanced);
    setenv("XG_ANDROID_ENGINES", haveEnhanced ? "original,enhanced" : "original", 1);
    setenv("XG_ANDROID_ENGINE_ASKED", asked ? "enhanced" : "original", 1);
    if (asked && haveEnhanced) {
        if (argc < 2 || strcmp(argv[1], "--netplay") != 0) offlineRenderDefaults();
        snprintf(name, sizeof name, "%s", enhanced);
    } else {
        if (asked) fprintf(stderr, "loader: the Enhanced engine is asked for, but this app has no %s\n", enhanced);
        snprintf(name, sizeof name, "libxenogears-%s.so", tag);
    }
    void* game = loadGame(name);
    if (game == NULL) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Xenogears", "The game library did not load (logcat: xenogears).",
                                 NULL);
        return ended(1);
    }
    int (*entry)(int, char**) = (int (*)(int, char**))dlsym(game, "xenogearsMain");
    if (entry == NULL) {
        fprintf(stderr, "loader: %s has no xenogearsMain\n", name);
        return ended(1);
    }
    int status = runGame(entry, argc, argv);
    fprintf(stderr, "loader: the game returned %d\n", status);
    return ended(status);
}
