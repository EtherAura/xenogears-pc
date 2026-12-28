/*
 * The player's settings.ini (settings.h): read on first use, kept in memory
 * line by line, so a rewrite changes only the values that changed and keeps
 * comments, blank lines, keys this build does not know and the byte order
 * mark some editors put in front.
 */

#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L /* readlink, lstat and O_CLOEXEC under strict C11 */
#endif

#include <SDL3/SDL.h>
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "settings.h"
#include "env.h"
#ifdef PLATFORM_PC
#include "pc_wide.h"
#endif

typedef struct {
    char* key;   /* NULL: a comment, blank or unparsed line, kept as text */
    char* value;
    char* text;
    int used;    /* on the disk copy only, while merging repeated keys */
} Line;

typedef struct {
    Line* lines;
    int count, cap;
    int marked; /* the file starts with byteOrderMark: in no line, written back first */
} Lines;

typedef struct Key {
    struct Key* next;
    char name[];
} Key;

typedef struct {
    char* key;
    char* comment;
} Doc;

typedef struct {
    char* key;
    char* value;
} Pin;

static struct {
    int loaded;
    int deferLog;
    char loadLog[4096];
    int none; /* XG_SETTINGS=none, or no pref path */
    int unreadable; /* the file is there but could not be read: never written in this run */
    int saveFailed; /* last settingsSave attempt failed to write */
    int existed;
    int firstRun; /* settingsFirstRun */
    char* path; /* whole, however long: a cut one would name another file. Kept to the end of the run */
    Lines live;
    /* Grown as needed: a run describes and sets more keys than any fixed
     * count kept up with (xg-89ft.35: 128 of each lost later keys' comments,
     * and let an XG_ override beat a change made in the menu). */
    Key* dropped; /* keys set this run: their XG_ overrides no longer apply */
    Key* dirty; /* set or unset since the last successful save */
    Key* different; /* keys that save wrote differently from this run's live values */
    Doc* docs; /* settingsDescribe: each key's comment, written above it */
    int docCount, docCap;
    Pin* pins; /* settingsPin: held for this run */
    int pinCount, pinCap;
    unsigned revision; /* settingsRevision */
} st;

/* settingsReplaced. Its caller may be another thread and nothing here has a lock: it sets this and touches nothing
 * else, and settingsSave works out what it means. */
static SDL_AtomicInt folderFileReplaced;

static void loadMessage(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
static void loadMessage(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    if (st.deferLog) {
        size_t used = strlen(st.loadLog);
        vsnprintf(st.loadLog + used, sizeof st.loadLog - used, fmt, ap);
    } else {
        vfprintf(stderr, fmt, ap);
    }
    va_end(ap);
}

static const char* pinned(const char* key) {
    for (int i = 0; i < st.pinCount; i++) {
        if (strcmp(st.pins[i].key, key) == 0) {
            return st.pins[i].value;
        }
    }
    return NULL;
}

static const char shaderPresetSelectionKey[] = "present_shader_user_selection";
static const char shaderPresetPrefix[] = "present_shader_user_preset_";

static const char byteOrderMark[] = "\xEF\xBB\xBF"; /* UTF-8's */
static const size_t byteOrderMarkSize = sizeof(byteOrderMark) - 1;
static const char nulReason[] = "the file contains NUL bytes and was probably saved as UTF-16. Save it as UTF-8";

/* The settings are a few kilobytes: without memory for them nothing can go
 * on, and dropping one quietly would lose the player's change. */
static void* need(void* p) {
    if (p == NULL) {
        fprintf(stderr, "settings: out of memory\n");
        abort();
    }
    return p;
}

/* items, room for one more than `count` (*cap held, doubled as needed). */
static void* room(void* items, int count, int* cap, size_t size) {
    if (count < *cap) {
        return items;
    }
    int n = *cap > 0 ? *cap * 2 : 32;
    items = need(realloc(items, (size_t)n * size));
    *cap = n;
    return items;
}

static char* copyText(const char* s) {
    size_t n = strlen(s) + 1;
    char* p = need(malloc(n));
    memcpy(p, s, n);
    return p;
}

/* a with b after it, in memory of exactly that size. */
static char* join(const char* a, const char* b) {
    size_t n = strlen(a), m = strlen(b) + 1;
    char* p = need(malloc(n + m));
    memcpy(p, a, n);
    memcpy(p + n, b, m);
    return p;
}

static char* trim(char* s) {
    while (*s == ' ' || *s == '\t') {
        s++;
    }
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r')) {
        s[--n] = '\0';
    }
    return s;
}

static Line* addLine(Lines* file) {
    file->lines = room(file->lines, file->count, &file->cap, sizeof(*file->lines));
    Line* l = &file->lines[file->count++];
    memset(l, 0, sizeof(*l));
    return l;
}

static void freeLine(Line* l) {
    free(l->key);
    free(l->value);
    free(l->text);
}

static void addText(Lines* file, const char* text) {
    addLine(file)->text = copyText(text);
}

static void parseLine(Lines* file, char* raw) {
    char* s = trim(raw);
    char* eq = strchr(s, '=');
    if (*s == '\0' || *s == '#' || *s == ';' || *s == '[' || eq == NULL) {
        if (*s != '\0' && *s != '#' && *s != ';' && *s != '[') {
            loadMessage("settings: %s: ignoring '%s' (not key=value)\n", st.path, s);
        }
        addText(file, raw);
        return;
    }
    *eq = '\0';
    char* key = trim(s);
    for (char* p = key; *p != '\0'; p++) {
        *p = (char)tolower((unsigned char)*p);
    }
    Line* l = addLine(file);
    l->key = copyText(key);
    l->value = copyText(trim(eq + 1));
}

static void saveAtExit(void) {
    if (st.dirty != NULL) {
        settingsSave();
    }
}

/* One line of the file, however long (a shader preset's parameters can run
 * to many kilobytes), with its '\n'. Return NULL at EOF or on a NUL byte
 * so a cut value never reaches parseLine. SDL file APIs accept UTF-8 paths
 * on Windows too. */
static char* readLine(SDL_IOStream* io, int* sawNul) {
    size_t n = 0, cap = 256;
    char* line = need(malloc(cap));
    char c;
    while (SDL_ReadIO(io, &c, 1) == 1) {
        if (c == '\0') {
            *sawNul = 1;
            free(line);
            return NULL;
        }
        if (n + 2 > cap) {
            cap *= 2;
            line = need(realloc(line, cap));
        }
        line[n++] = c;
        if (c == '\n') {
            break;
        }
    }
    if (n == 0) {
        free(line);
        return NULL;
    }
    line[n] = '\0';
    return line;
}

/* Both the first read and the one before a save. Keep the reason before
 * another SDL call replaces the error. Only a complete read is safe to save. */
static int readLines(SDL_IOStream* f, Lines* file, char* why, size_t size) {
    char* line;
    int sawNul = 0;
    while (SDL_GetIOStatus(f) != SDL_IO_STATUS_ERROR && (line = readLine(f, &sawNul)) != NULL) {
        char* text = line;
        if (file->count == 0 && strncmp(line, byteOrderMark, byteOrderMarkSize) == 0) {
            file->marked = 1;
            text += byteOrderMarkSize;
        }
        size_t n = strlen(text);
        if (n > 0 && text[n - 1] == '\n') {
            text[--n] = '\0';
        }
        if (n > 0 && text[n - 1] == '\r') {
            text[--n] = '\0';
        }
        parseLine(file, text);
        free(line);
    }
    int ok = !sawNul && SDL_GetIOStatus(f) == SDL_IO_STATUS_EOF;
    if (!ok) snprintf(why, size, "%s", sawNul ? nulReason : SDL_GetError());
    if (!SDL_CloseIO(f) && ok) {
        snprintf(why, size, "%s", SDL_GetError());
        return 0;
    }
    return ok;
}

/* ---- the save folder (settings.h userFolder) ------------------------------------------------------ */

#define PORTABLE_FILE "portable.txt"
#define PORTABLE_FOLDER "userdata"
#ifdef _WIN32
#define FOLDER_SEP '\\'
#else
#define FOLDER_SEP '/'
#endif

static struct {
    SDL_InitState init;
    char path[2048];  /* with its separator; "" for none */
    char error[2048]; /* why there is none (each caller gets it as SDL's error) */
    UserFolderMode mode;
    char why[3200];   /* USER_FOLDER_PORTABLE_FAILED: the folder, or portable.txt itself, and what went wrong */
} uf;

static int isFolderSep(char c) {
#ifdef _WIN32
    return c == '/' || c == '\\';
#else
    return c == '/';
#endif
}

/* A whole path, not one relative to the executable's folder. */
static int isWholePath(const char* p) {
#ifdef _WIN32
    return isFolderSep(p[0]) || (isalpha((unsigned char)p[0]) && p[1] == ':');
#else
    return p[0] == '/';
#endif
}

/* dir as the save folder: made if missing and written to once, so a folder the player may not
 * write (a portable copy in Program Files, which only administrators may change) is found now,
 * not at the first save. 0 with why. */
static int useFolder(const char* dir, char* why, size_t whySize) {
    char path[sizeof uf.path];
    size_t n = strlen(dir);
    if (n == 0 || n + 2 > sizeof path) {
        snprintf(why, whySize, "no folder, or a name too long");
        return 0;
    }
    memcpy(path, dir, n + 1);
    while (n > 1 && isFolderSep(path[n - 1])) {
        path[--n] = '\0';
    }
    if (!SDL_CreateDirectory(path)) {
        snprintf(why, whySize, "%s", SDL_GetError());
        return 0;
    }
    if (!isFolderSep(path[n - 1])) {
        path[n++] = FOLDER_SEP;
        path[n] = '\0';
    }
    char probe[sizeof path + 32];
    snprintf(probe, sizeof probe, "%s.xg-write-check", path);
    SDL_IOStream* f = SDL_IOFromFile(probe, "wb");
    if (f == NULL) {
        snprintf(why, whySize, "%s", SDL_GetError());
        return 0;
    }
    int ok = SDL_WriteIO(f, "x", 1) == 1;
    ok = SDL_CloseIO(f) && ok;
    SDL_RemovePath(probe);
    if (!ok) {
        snprintf(why, whySize, "%s", SDL_GetError());
        return 0;
    }
    memcpy(uf.path, path, n + 1);
    return 1;
}

#ifndef __ANDROID__
/* portable.txt in base (the executable's folder, with its separator): 1 with the folder it names in
 * out (made whole), 0 when there is no such file, -1 with uf.why when it cannot be read or the name
 * is too long. */
static int portableFolder(const char* base, char* out, size_t size) {
    if (base == NULL) {
        return 0;
    }
    char file[sizeof uf.path];
    snprintf(file, sizeof file, "%s%s", base, PORTABLE_FILE);
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(file, &info) || info.type != SDL_PATHTYPE_FILE) {
        return 0;
    }
    if (info.size > 65536) {
        snprintf(uf.why, sizeof uf.why, "%s is too large (over 65536 bytes)", PORTABLE_FILE);
        return -1;
    }
    size_t length = 0;
    char* text = SDL_LoadFile(file, &length); /* NUL-terminated; "" for an empty file */
    if (text == NULL) {
        snprintf(uf.why, sizeof uf.why, "%s cannot be read (%s)", PORTABLE_FILE, SDL_GetError());
        return -1;
    }
    if (memchr(text, '\0', length) != NULL) {
        snprintf(uf.why, sizeof uf.why, "%s cannot be read (%s)", PORTABLE_FILE, nulReason);
        SDL_free(text);
        return -1;
    }
    char line[sizeof uf.path] = "";
    for (char* at = text; *at != '\0';) {
        char* end = strchr(at, '\n');
        size_t n = end != NULL ? (size_t)(end - at) : strlen(at);
        char* next = at + n + (end != NULL);
        if (at == text && n >= 3 && memcmp(at, "\xEF\xBB\xBF", 3) == 0) { /* Notepad's byte order mark */
            at += 3;
            n -= 3;
        }
        while (n > 0 && isspace((unsigned char)at[n - 1])) {
            n--;
        }
        while (n > 0 && isspace((unsigned char)*at)) {
            at++;
            n--;
        }
        if (n >= 2 && at[0] == '"' && at[n - 1] == '"') { /* Explorer's "Copy as path" */
            at++;
            n -= 2;
        }
        if (n > 0 && at[0] != '#' && at[0] != ';') {
            if (n >= sizeof line) { /* cut, or passed over for the next line, it would be another folder */
                char start[64];
                SDL_utf8strlcpy(start, at, sizeof start);
                snprintf(uf.why, sizeof uf.why, "%s's folder name is too long (%s...)", PORTABLE_FILE, start);
                SDL_free(text);
                return -1;
            }
            memcpy(line, at, n);
            line[n] = '\0';
            break;
        }
        at = next;
    }
    SDL_free(text);
    if (line[0] == '\0') {
        snprintf(out, size, "%s%s", base, PORTABLE_FOLDER);
    } else if (isWholePath(line)) {
        snprintf(out, size, "%s", line);
    } else {
        snprintf(out, size, "%s%s", base, line);
    }
    return 1;
}
#endif

/* The choice (settings.h userFolder), once a run; base: where portable.txt would be (the
 * executable's folder; the test's own folder for userfoldertest). */
static void userFolderResolveIn(const char* base) {
    if (!SDL_ShouldInit(&uf.init)) {
        return;
    }
    char why[1024];
    const char* env = envTextOf(SDL_getenv("XG_DATA_DIR"));
    if (env != NULL) {
        uf.mode = USER_FOLDER_ENV;
        if (!useFolder(env, why, sizeof why)) {
            snprintf(uf.error, sizeof uf.error, "XG_DATA_DIR %s: %s", env, why);
        }
        SDL_SetInitialized(&uf.init, true);
        return;
    }
#ifndef __ANDROID__
    char folder[sizeof uf.path];
    int portable = portableFolder(base, folder, sizeof folder);
    if (portable < 0) {
        uf.mode = USER_FOLDER_PORTABLE_FAILED;
        loadMessage("xenogears: %s: the usual save folder instead\n", uf.why);
    } else if (portable > 0) {
        if (useFolder(folder, why, sizeof why)) {
            uf.mode = USER_FOLDER_PORTABLE;
            SDL_SetInitialized(&uf.init, true);
            return;
        }
        uf.mode = USER_FOLDER_PORTABLE_FAILED;
        snprintf(uf.why, sizeof uf.why, "%s: %s", folder, why);
        loadMessage("xenogears: portable.txt's folder %s cannot be used (%s): the usual save folder instead\n",
                    folder, why);
    }
#else
    (void)base;
#endif
    char* pref = SDL_GetPrefPath(NULL, "xenogears"); /* (made if missing) */
    if (pref != NULL) {
        snprintf(uf.path, sizeof uf.path, "%s", pref);
        SDL_free(pref);
    } else {
        snprintf(uf.error, sizeof uf.error, "%s", SDL_GetError());
    }
    SDL_SetInitialized(&uf.init, true);
}

static void userFolderResolve(void) {
#ifdef __ANDROID__
    userFolderResolveIn(NULL);
#else
    userFolderResolveIn(SDL_GetBasePath()); /* the executable's folder, with its separator */
#endif
}

char* userFolder(void) {
    userFolderResolve();
    if (uf.path[0] == '\0') {
        SDL_SetError("%s", uf.error);
        return NULL;
    }
    return SDL_strdup(uf.path);
}

UserFolderMode userFolderMode(char* why, size_t whySize) {
    userFolderResolve();
    if (why != NULL && whySize > 0) {
        snprintf(why, whySize, "%s", uf.mode == USER_FOLDER_PORTABLE_FAILED ? uf.why : "");
    }
    return uf.mode;
}

/* A key that a start writes by itself (startnotes.c, main.c): no sign that the setup or the menu was used. */
static int startsOwn(const char* key) {
    return strcmp(key, "menu_note") == 0 || strcmp(key, "version_seen") == 0 || strcmp(key, "setup_request_seen") == 0;
}

static void load(void) {
    if (st.loaded) {
        return;
    }
    st.loaded = 1;
    const char* env = envTextOf(SDL_getenv("XG_SETTINGS"));
    if (env != NULL) {
        if (strcmp(env, "none") == 0) {
            st.none = 1;
            return;
        }
        st.path = copyText(env);
    } else {
        char* pref = userFolder();
        if (pref == NULL) {
            loadMessage("settings: no save folder (%s); settings are not kept\n", SDL_GetError());
            st.none = 1;
            return;
        }
        st.path = join(pref, "settings.ini");
        SDL_free(pref);
    }
    char why[1280] = "";
    SDL_IOStream* f = SDL_IOFromFile(st.path, "rb");
    if (f != NULL) {
        st.existed = 1;
        st.unreadable = !readLines(f, &st.live, why, sizeof(why));
        loadMessage("settings: %s\n", st.path);
    } else {
        snprintf(why, sizeof(why), "%s", SDL_GetError());
        if (SDL_GetPathInfo(st.path, NULL)) {
            st.unreadable = 1;
        } else { /* nothing there: the first run */
            addText(&st.live, "# Xenogears PC port settings (port/src/system/settings.h): key=value.");
            addText(&st.live, "# XG_<KEY> in the environment overrides a key for one run.");
        }
    }
    if (st.unreadable) {
        /* A save would replace the player's file with one that lacks what could not be read. */
        loadMessage("settings: cannot read %s (%s); settings are not saved in this run\n", st.path, why);
    }
    st.firstRun = !st.unreadable;
    for (int i = 0; i < st.live.count; i++) {
        if (st.live.lines[i].key != NULL && !startsOwn(st.live.lines[i].key)) st.firstRun = 0;
    }
    atexit(saveAtExit);
}

const char* settingsLoadDeferred(void) {
    st.deferLog = 1;
    load();
    st.deferLog = 0;
    return st.loadLog;
}

void settingsReplaced(void) {
    SDL_SetAtomicInt(&folderFileReplaced, 1);
}

/* Whether that was the file in use: XG_SETTINGS may name another one. */
static int replacedOutside(void) {
    if (!SDL_GetAtomicInt(&folderFileReplaced)) {
        return 0;
    }
    userFolderResolve();
    size_t n = strlen(uf.path);
    return strncmp(st.path, uf.path, n) == 0 && strcmp(st.path + n, "settings.ini") == 0;
}

static Line* findIn(const Lines* file, const char* key) {
    for (int i = file->count - 1; i >= 0; i--) {
        if (file->lines[i].key != NULL && strcmp(file->lines[i].key, key) == 0) {
            return &file->lines[i];
        }
    }
    return NULL;
}

static Line* find(const char* key) {
    return findIn(&st.live, key);
}

static int hasKey(const Key* set, const char* key) {
    for (const Key* k = set; k != NULL; k = k->next) {
        if (strcmp(k->name, key) == 0) {
            return 1;
        }
    }
    return 0;
}

static void addKey(Key** set, const char* key) {
    if (hasKey(*set, key)) return;
    size_t size = strlen(key) + 1;
    Key* k = need(malloc(sizeof(*k) + size));
    memcpy(k->name, key, size);
    k->next = *set;
    *set = k;
}

/* New keys go at the front, so a staged edit can undo just its own additions. */
static void discardKeys(Key** set, const Key* until) {
    while (*set != until) {
        Key* k = *set;
        *set = k->next;
        free(k);
    }
}

void settingsAbandon(void) {
    load();
    discardKeys(&st.dirty, NULL);
    st.none = 1;
    st.saveFailed = 0;
}

/* Both lists stop at the first gap. One pending key (the first row's)
 * stands for the whole list, even when this run removed the last row. */
static const char* saveKey(const char* key) {
    static const char library[] = "text_library_";
    if (strncmp(key, shaderPresetPrefix, sizeof(shaderPresetPrefix) - 1) == 0) {
        const char* row = key + sizeof(shaderPresetPrefix) - 1;
        if (*row && row[strspn(row, "0123456789")] == '\0') return "present_shader_user_preset_0";
    }
    if (strncmp(key, library, sizeof(library) - 1) == 0) {
        const char* row = key + sizeof(library) - 1;
        const char* field = row + strspn(row, "0123456789");
        if (field != row && (!strcmp(field, "_name") || !strcmp(field, "_disc1") || !strcmp(field, "_disc2"))) {
            return "text_library_0_name";
        }
    }
    return key;
}

/* XG_<KEY>: upper case, anything but letters and digits as '_'. */
static const char* override(const char* key) {
    char name[96] = "XG_";
    size_t n = 3;
    for (const char* p = key; *p != '\0' && n + 1 < sizeof(name); p++) {
        name[n++] = isalnum((unsigned char)*p) ? (char)toupper((unsigned char)*p) : '_';
    }
    name[n] = '\0';
    const char* v = SDL_getenv(name);
    return v != NULL && v[0] != '\0' ? v : NULL;
}

const char* settingsGet(const char* key) {
    load();
    const char* pin = pinned(key);
    if (pin != NULL) {
        return pin;
    }
    if (!hasKey(st.dropped, key)) {
        const char* v = override(key);
        if (v != NULL) {
            return v;
        }
    }
    Line* l = find(key);
    return l != NULL ? l->value : NULL;
}

#ifdef PLATFORM_PC
PcFieldCompassAnchor pcFieldCompassAnchor(void) {
    const char* value = settingsGet("field_compass");
    if (value != NULL && value[0] >= '0' && value[0] <= '0' + PC_FIELD_COMPASS_OFF && value[1] == '\0') {
        return (PcFieldCompassAnchor)(value[0] - '0');
    }
    return PC_FIELD_COMPASS_SCREEN_EDGE;
}
#endif

const char* settingsOverride(const char* key) {
    load();
    return hasKey(st.dropped, key) || pinned(key) != NULL ? NULL : override(key);
}

unsigned settingsRevision(void) {
    return st.revision;
}

void settingsPin(const char* key, const char* value) {
    st.revision++;
    for (int i = 0; i < st.pinCount; i++) {
        if (strcmp(st.pins[i].key, key) == 0) {
            free(st.pins[i].value);
            st.pins[i].value = copyText(value);
            return;
        }
    }
    st.pins = room(st.pins, st.pinCount, &st.pinCap, sizeof(*st.pins));
    st.pins[st.pinCount].key = copyText(key);
    st.pins[st.pinCount].value = copyText(value);
    st.pinCount++;
}

int settingsPinned(const char* key) {
    return pinned(key) != NULL;
}

void settingsUnpinAll(void) {
    if (st.pinCount == 0) return;
    st.revision++;
    for (int i = 0; i < st.pinCount; i++) {
        free(st.pins[i].key);
        free(st.pins[i].value);
    }
    st.pinCount = 0;
}

int settingsInt(const char* key, int def) {
    const char* v = settingsGet(key);
    if (v == NULL) {
        return def;
    }
    const char* digits = v;
    while (isspace((unsigned char)*digits)) {
        digits++;
    }
    if (*digits == '+' || *digits == '-') {
        digits++;
    }
    int base = digits[0] == '0' && (digits[1] == 'x' || digits[1] == 'X') ? 16 : 10;
    char* end;
    errno = 0;
    long n = strtol(v, &end, base);
    if (end == v || *end != '\0' || errno == ERANGE || n < INT_MIN || n > INT_MAX) {
        return def;
    }
    return (int)n;
}

int settingsBool(const char* key, int def) {
    static const char* const yes[] = {"1", "true", "yes", "on"};
    static const char* const no[] = {"0", "false", "no", "off"};
    const char* v = settingsGet(key);
    for (int i = 0; v != NULL && i < 4; i++) {
        if (SDL_strcasecmp(v, yes[i]) == 0) {
            return 1;
        }
        if (SDL_strcasecmp(v, no[i]) == 0) {
            return 0;
        }
    }
    return def;
}

static int description(const char* key, char* text, size_t size) {
    for (int i = 0; i < st.docCount; i++) {
        if (strcmp(st.docs[i].key, key) == 0) {
            snprintf(text, size, "# %s", st.docs[i].comment);
            return 1;
        }
    }
    return 0;
}

/* Only the comment settingsSet wrote directly above a key goes with it
 * (xg-qxfak). Leave a note the player wrote in place. */
static int hasDescription(const Lines* file, int index) {
    char text[300];
    return index > 0 && file->lines[index - 1].text != NULL &&
           description(file->lines[index].key, text, sizeof(text)) && strcmp(file->lines[index - 1].text, text) == 0;
}

void settingsSet(const char* key, const char* value) {
    load();
    st.revision++; /* even an equal value drops the key's XG_ override */
    if (pinned(key) != NULL) {
        return; /* held for this run (settingsPin): neither changed nor written */
    }
    /* Explicit picture changes supersede a saved choice, even for the same
     * file. Choosing a saved preset records its identity after loading it. */
    if (strcmp(key, "present_shader") == 0) {
        settingsShaderPresetSelect(NULL);
    }
    addKey(&st.dropped, key);
    Line* l = find(key);
    /* Re-picking the live value is a change if our last save kept
     * another window's value (or its removal) on disk. */
    int same = l != NULL && strcmp(l->value, value) == 0;
    if (!same || hasKey(st.different, key)) addKey(&st.dirty, saveKey(key));
    if (same) return;
    if (l != NULL) {
        free(l->value);
        l->value = copyText(value);
    } else {
        char text[300];
        if (description(key, text, sizeof(text))) addText(&st.live, text);
        l = addLine(&st.live);
        l->key = copyText(key);
        l->value = copyText(value);
    }
}

int settingsSetPath(const char* key, const char* path) {
    /* readLine ends at LF. trim removes CR only at the end. */
    if (path == NULL || strchr(path, '\n') != NULL) return 0;
    size_t n = strlen(path);
    if (path[0] == ' ' || path[0] == '\t' || (n > 0 && strchr(" \t\r", path[n - 1]) != NULL)) return 0;
    if (key != NULL) {
        if (settingsPinned(key)) return 0;
        settingsSet(key, path);
    }
    return 1;
}

void settingsUnset(const char* key) {
    load();
    st.revision++;
    if (pinned(key) != NULL) {
        return;
    }
    addKey(&st.dropped, key);
    if (find(key) == NULL && !hasKey(st.different, key)) return;
    addKey(&st.dirty, saveKey(key));
    for (int i = st.live.count - 1; i >= 0; i--) {
        Line* l = &st.live.lines[i];
        if (l->key != NULL && strcmp(l->key, key) == 0) {
            int first = i - hasDescription(&st.live, i);
            for (int j = first; j <= i; j++) {
                freeLine(&st.live.lines[j]);
            }
            memmove(&st.live.lines[first], &st.live.lines[i + 1], (size_t)(st.live.count - i - 1) * sizeof(*l));
            st.live.count -= i - first + 1;
            i = first;
        }
    }
}

void settingsEach(void (*each)(void* user, const char* key, const char* value), void* user) {
    load();
    for (int i = 0; i < st.live.count; i++) {
        if (st.live.lines[i].key != NULL) {
            each(user, st.live.lines[i].key, st.live.lines[i].value);
        }
    }
}

void settingsSetInt(const char* key, int value) {
    char text[16];
    snprintf(text, sizeof(text), "%d", value);
    settingsSet(key, text);
}

void settingsDescribe(const char* key, const char* comment) {
    for (int i = 0; i < st.docCount; i++) {
        if (strcmp(st.docs[i].key, key) == 0) {
            return;
        }
    }
    st.docs = room(st.docs, st.docCount, &st.docCap, sizeof(*st.docs));
    st.docs[st.docCount].key = copyText(key);
    st.docs[st.docCount].comment = copyText(comment);
    st.docCount++;
}

#ifdef _WIN32
typedef SDL_IOStream SaveFile;

static int writeText(SaveFile* f, const char* text) {
    size_t n = strlen(text);
    return SDL_WriteIO(f, text, n) == n;
}

/* SDL_GetPathInfo fails both for a missing file and for denied access.
 * Only a missing file lets us skip the read, as with ENOENT below. */
static char* saveTarget(int* mode) {
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, st.path, -1, NULL, 0);
    if (n == 0) return NULL;
    wchar_t* path = need(malloc((size_t)n * sizeof(*path)));
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, st.path, -1, path, n)) {
        free(path);
        return NULL;
    }
    DWORD attributes = GetFileAttributesW(path);
    DWORD error = GetLastError();
    free(path);
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        if (error != ERROR_FILE_NOT_FOUND) return NULL;
        *mode = -1;
    } else {
        if (attributes & FILE_ATTRIBUTE_DIRECTORY) return NULL;
        *mode = 0;
    }
    return copyText(st.path);
}
#else
typedef FILE SaveFile;

static int writeText(SaveFile* f, const char* text) {
    return fputs(text, f) != EOF;
}

/* readlink can fill the buffer without saying whether it cut the name. A relative
 * name starts in the link's own folder, which may itself be reached through links. */
static char* followLink(char* path) {
    size_t size = 128;
    char* name = need(malloc(size));
    ssize_t n;
    while ((n = readlink(path, name, size)) == (ssize_t)size) {
        size *= 2;
        name = need(realloc(name, size));
    }
    if (n <= 0) {
        free(name);
        return NULL;
    }
    name[n] = '\0';
    char* slash = strrchr(path, '/');
    if (name[0] == '/' || slash == NULL) return name;
    slash[1] = '\0';
    char* target = join(path, name);
    free(name);
    return target;
}

/* Rename follows links in the folders, but replaces a link at the end. Follow that one
 * ourselves, also when the last file has yet to be made (mode -1). */
static char* saveTarget(int* mode) {
    char* path = copyText(st.path);
    for (int links = 0;; links++) {
        struct stat info;
        if (lstat(path, &info) != 0) {
            if (errno != ENOENT) break;
            *mode = -1;
            return path;
        }
        if (S_ISREG(info.st_mode)) {
            *mode = info.st_mode & 07777;
            return path;
        }
        if (!S_ISLNK(info.st_mode) || links == 40) break; /* a loop or too many links */

        char* next = followLink(path);
        free(path);
        if (next == NULL) return NULL;
        path = next;
    }
    free(path);
    return NULL;
}

/* Start with a fresh file, even after a crash left a .tmp with other permissions.
 * Only a first save takes its mode from the umask. */
static FILE* openTemp(const char* tmp, int mode) {
    struct stat info;
    if (lstat(tmp, &info) == 0 && (!S_ISREG(info.st_mode) || unlink(tmp) != 0)) return NULL;
    int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, mode < 0 ? 0666 : 0);
    if (fd < 0) return NULL;
    FILE* f = fdopen(fd, "wb");
    if (f == NULL) {
        close(fd);
        unlink(tmp);
    }
    return f;
}

/* A write can clear mode bits, and a successful chmod can still leave some unset. */
static int finishTemp(FILE* f, int mode) {
    if (fflush(f) != 0 || ferror(f)) return 0;
    if (mode < 0) return 1;
    int fd = fileno(f);
    struct stat info;
    return fchmod(fd, (mode_t)mode) == 0 && fstat(fd, &info) == 0 && (info.st_mode & 07777) == (mode_t)mode;
}
#endif

/* Pair occurrences in order. Reusing a disk line twice could bring back
 * a duplicate preset row the player removed. */
static const Line* takeLine(Lines* disk, const char* key) {
    for (int i = 0; i < disk->count; i++) {
        Line* l = &disk->lines[i];
        if (!l->used && l->key != NULL && strcmp(l->key, key) == 0) {
            l->used = 1;
            return l;
        }
    }
    return NULL;
}

/* Only the last occurrence supplies the value of a repeated key. */
static void noteDifference(Key** different, const Lines* disk, const char* key) {
    const Line* live = find(key);
    const Line* now = findIn(disk, key);
    if (live == NULL || now == NULL || strcmp(live->value, now->value) != 0) addKey(different, key);
}

/* Borrow strings for just this write. Neither settingsGet's callers nor
 * a staged preset deletion can give up their pointers into the live copy. */
static void mergeLines(Lines* disk, Lines* out, Key** different) {
    out->marked = st.live.marked;
    for (int i = 0; i < st.live.count; i++) {
        const Line* l = &st.live.lines[i];
        if (l->key != NULL && !hasKey(st.dirty, saveKey(l->key))) {
            const Line* now = takeLine(disk, l->key);
            if (now == NULL || strcmp(l->value, now->value) != 0) noteDifference(different, disk, l->key);
            if (now == NULL) {
                if (hasDescription(&st.live, i)) out->count--;
                continue;
            }
            l = now;
        }
        *addLine(out) = *l;
    }
    /* Append new keys in file order. A pending unset has no live line. */
    for (int i = 0; i < disk->count; i++) {
        const Line* l = &disk->lines[i];
        if (l->used || l->key == NULL || hasKey(st.dirty, saveKey(l->key))) continue;
        noteDifference(different, disk, l->key);
        if (hasDescription(disk, i)) *addLine(out) = disk->lines[i - 1];
        *addLine(out) = *l;
    }
}

static int writeSettings(SaveFile* f, const Lines* file) {
    if (file->marked && !writeText(f, byteOrderMark)) return 0;
    for (int i = 0; i < file->count; i++) {
        const Line* l = &file->lines[i];
        if (l->key != NULL) {
            if (!writeText(f, l->key) || !writeText(f, "=") || !writeText(f, l->value)) return 0;
        } else if (!writeText(f, l->text)) {
            return 0;
        }
        if (!writeText(f, "\n")) return 0;
    }
    return 1;
}

static int replaceFile(const char* path, int mode, const Lines* file) {
    char* tmp = join(path, ".tmp");
#ifdef _WIN32
    (void)mode;
    SDL_IOStream* f = SDL_IOFromFile(tmp, "wb");
#else
    FILE* f = openTemp(tmp, mode);
#endif
    int ok = 0;
    if (f != NULL) {
        ok = writeSettings(f, file);
#ifdef _WIN32
        if (!SDL_CloseIO(f)) ok = 0;
#else
        if (ok) ok = finishTemp(f, mode);
        if (fclose(f) != 0) ok = 0;
#endif
        /* Replace the file in one step, so a crash never leaves half of it. */
        if (!ok || !SDL_RenamePath(tmp, path)) {
            fprintf(stderr, "settings: cannot replace %s\n", st.path);
            SDL_RemovePath(tmp);
            ok = 0;
        }
    } else {
        fprintf(stderr, "settings: cannot write %s.tmp\n", st.path);
    }
    free(tmp);
    return ok;
}

int settingsSave(void) {
    load();
    if (st.none || replacedOutside()) {
        return 0;
    }
    if (st.unreadable) {
        if (st.dirty != NULL) {
            st.saveFailed = 1;
        }
        return 0;
    }
    if (st.dirty == NULL) {
        return 1;
    }
    int mode;
    char* path = saveTarget(&mode);
    if (path == NULL) {
        fprintf(stderr, "settings: cannot replace %s\n", st.path);
        st.saveFailed = 1;
        return 0;
    }
    Key* different = NULL;
    int ok = 0;
    if (mode < 0) {
        ok = replaceFile(path, mode, &st.live);
    } else {
        Lines disk = {0}, merged = {0};
        char why[1280];
        SDL_IOStream* f = SDL_IOFromFile(path, "rb");
        if (f == NULL) snprintf(why, sizeof(why), "%s", SDL_GetError());
        if (f != NULL && readLines(f, &disk, why, sizeof(why))) {
            mergeLines(&disk, &merged, &different);
            ok = replaceFile(path, mode, &merged);
        } else {
            fprintf(stderr, "settings: cannot read %s (%s)\n", st.path, why);
        }
        free(merged.lines);
        for (int i = 0; i < disk.count; i++) freeLine(&disk.lines[i]);
        free(disk.lines);
    }
    free(path);
    if (!ok) {
        discardKeys(&different, NULL);
        st.saveFailed = 1;
        return 0;
    }
    discardKeys(&st.dirty, NULL);
    discardKeys(&st.different, NULL);
    st.different = different;
    if (!st.existed) {
        st.existed = 1;
        fprintf(stderr, "settings: wrote %s\n", st.path);
    }
    st.saveFailed = 0;
    return 1;
}

int settingsSaveFailed(void) {
    load();
    return !st.none && !replacedOutside() && st.saveFailed;
}

int settingsUnreadable(void) {
    load();
    return st.unreadable;
}

const char* settingsPath(void) {
    load();
    return st.none ? NULL : st.path;
}

int settingsFirstRun(void) {
    load();
    return st.firstRun;
}

int settingsShaderPresetSelected(const char* name) {
    load();
    const Line* line = find(shaderPresetSelectionKey);
    if (line == NULL || name == NULL || strncmp(line->value, "1\t", 2) != 0) return 0;
    const char* stored = line->value + 2;
    size_t length = strlen(name);
    return strncmp(stored, name, length) == 0 && strcmp(stored + length, "\t1") == 0;
}

void settingsShaderPresetSelect(const char* name) {
    load();
    if (name == NULL) {
        if (find(shaderPresetSelectionKey) != NULL || hasKey(st.different, shaderPresetSelectionKey)) {
            settingsUnset(shaderPresetSelectionKey);
        }
        return;
    }
    /* Delimiters preserve leading and trailing spaces in the INI. */
    size_t length = strlen(name) + sizeof("1\t\t1");
    char* value = need(malloc(length));
    snprintf(value, length, "1\t%s\t1", name);
    settingsSet(shaderPresetSelectionKey, value);
    free(value);
}

/* One key per entry. Tabs frame the existing single-line parameter text
 * without interpreting its punctuation. The version and flag at the ends
 * keep the settings reader from trimming spaces out of any field. */
static void shaderPresetKey(char key[64], unsigned index) {
    snprintf(key, 64, "%s%u", shaderPresetPrefix, index);
}

static int shaderPresetValid(const char* name, const char* file, const char* params, int native) {
    return name != NULL && name[strspn(name, " ")] != '\0' &&
           file != NULL && file[0] != '\0' && params != NULL &&
           strpbrk(name, "\t\r\n") == NULL && strpbrk(file, "\t\r\n") == NULL &&
           strpbrk(params, "\t\r\n") == NULL && (native == 0 || native == 1);
}

int settingsShaderPresetGet(unsigned index, SettingsShaderPreset* preset) {
    char key[64];
    shaderPresetKey(key, index);
    load();
    /* A profile is a stored record, so a transient environment override
     * cannot replace it or create a phantom entry during enumeration. */
    const Line* line = find(key);
    if (line == NULL) {
        return 0;
    }
    if (strncmp(line->value, "1\t", 2) != 0) {
        return -1;
    }
    char* fields[4] = {copyText(line->value + 2)};
    for (int i = 1; i < 4; i++) {
        char* tab = strchr(fields[i - 1], '\t');
        if (tab == NULL) {
            free(fields[0]);
            return -1;
        }
        *tab = '\0';
        fields[i] = tab + 1;
    }
    const char* flag = fields[3];
    int native = strcmp(flag, "0") == 0 ? 0 : strcmp(flag, "1") == 0 ? 1 : -1;
    if (!shaderPresetValid(fields[0], fields[1], fields[2], native)) {
        free(fields[0]);
        return -1;
    }
    *preset = (SettingsShaderPreset){fields[0], fields[1], fields[2], native};
    return 1;
}

void settingsShaderPresetFree(SettingsShaderPreset* preset) {
    free(preset->name); /* file and params are inside the same allocation */
    *preset = (SettingsShaderPreset){0};
}

static int shaderPresetStore(unsigned index, const char* name, const char* file, const char* params, int native) {
    char key[64];
    shaderPresetKey(key, index);
    if (settingsPinned(key)) {
        return 0;
    }
    size_t cap = strlen(name) + strlen(file) + strlen(params) + sizeof("1\t\t\t\t0");
    char* record = need(malloc(cap));
    snprintf(record, cap, "1\t%s\t%s\t%s\t%d", name, file, params, native);
    settingsSet(key, record);
    free(record);
    return 1;
}

int settingsShaderPresetAdd(const char* name, const char* file, const char* params, int native) {
    if (!shaderPresetValid(name, file, params, native) || settingsPath() == NULL) {
        return 0;
    }
    SettingsShaderPreset existing;
    unsigned index = 0;
    int status;
    while ((status = settingsShaderPresetGet(index, &existing)) == 1) {
        int duplicate = strcmp(name, existing.name) == 0;
        settingsShaderPresetFree(&existing);
        if (duplicate) {
            return 0;
        }
        index++;
    }
    if (status != 0 || !shaderPresetStore(index, name, file, params, native)) return 0;
    if (settingsShaderPresetSelected(name)) settingsShaderPresetSelect(NULL);
    return 1;
}

int settingsShaderPresetUpdate(const char* oldName, const char* name, const char* file, const char* params, int native) {
    if (oldName == NULL || !shaderPresetValid(name, file, params, native) || settingsPath() == NULL) {
        return 0;
    }
    SettingsShaderPreset existing;
    unsigned index = 0, target = 0;
    int found = 0, status;
    while ((status = settingsShaderPresetGet(index, &existing)) == 1) {
        int isTarget = strcmp(oldName, existing.name) == 0;
        int collision = !isTarget && strcmp(name, existing.name) == 0;
        settingsShaderPresetFree(&existing);
        if (collision || (isTarget && found)) {
            return 0;
        }
        if (isTarget) {
            target = index;
            found = 1;
        }
        index++;
    }
    return status == 0 && found && shaderPresetStore(target, name, file, params, native);
}

static int shaderPresetDelete(const char* name, int save) {
    if (name == NULL || settingsPath() == NULL) {
        return 0;
    }
    SettingsShaderPreset existing;
    unsigned count = 0, target = 0;
    int found = 0, status;
    while ((status = settingsShaderPresetGet(count, &existing)) == 1) {
        int isTarget = strcmp(name, existing.name) == 0;
        settingsShaderPresetFree(&existing);
        if (isTarget) {
            if (found) {
                return 0;
            }
            target = count;
            found = 1;
        }
        count++;
    }
    if (status != 0 || !found) {
        return 0;
    }

    /* Enumeration stops at a gap and find reads the last copy of a key.
     * Refuse storage with extra rows before compacting the numbered keys. */
    unsigned rows = 0;
    for (int i = 0; i < st.live.count; i++) {
        const char* key = st.live.lines[i].key;
        if (key != NULL && strncmp(key, shaderPresetPrefix, sizeof(shaderPresetPrefix) - 1) == 0) {
            rows++;
        }
    }
    if (rows != count) {
        return 0;
    }

    char key[64], next[64];
    for (unsigned i = target; i < count; i++) {
        shaderPresetKey(key, i);
        if (settingsPinned(key)) {
            return 0;
        }
    }
    if (!save) {
        for (unsigned i = target; i + 1 < count; i++) {
            shaderPresetKey(key, i);
            shaderPresetKey(next, i + 1);
            settingsSet(key, find(next)->value);
        }
        shaderPresetKey(key, count - 1);
        settingsUnset(key);
        if (settingsShaderPresetSelected(name)) settingsShaderPresetSelect(NULL);
        return 1;
    }

    /* Stage the compaction without freeing any strings or dropping overrides.
     * A failed write restores the exact original line order and pending keys. */
    size_t bytes = (size_t)st.live.count * sizeof(*st.live.lines);
    Line* original = need(malloc(bytes));
    memcpy(original, st.live.lines, bytes);
    Key* dirty = st.dirty;
    shaderPresetKey(key, target);
    char* deletedValue = find(key)->value;
    for (unsigned i = target; i + 1 < count; i++) {
        shaderPresetKey(key, i);
        shaderPresetKey(next, i + 1);
        find(key)->value = find(next)->value;
    }
    shaderPresetKey(key, count - 1);
    Line* last = find(key);
    Line removed = *last;
    st.live.count--;
    memmove(last, last + 1, (size_t)(st.live.lines + st.live.count - last) * sizeof(*last));
    Line* selection = settingsShaderPresetSelected(name) ? find(shaderPresetSelectionKey) : NULL;
    char* selectedValue = selection != NULL ? selection->value : NULL;
    if (selection != NULL) {
        selection->value = "";
        addKey(&st.dirty, shaderPresetSelectionKey);
    }
    addKey(&st.dirty, saveKey(key));
    if (!settingsSave()) {
        memcpy(st.live.lines, original, bytes);
        st.live.count++;
        discardKeys(&st.dirty, dirty);
        free(original);
        return -1;
    }
    free(original);
    if (selection != NULL) {
        selection->value = copyText("");
        free(selectedValue);
        st.revision++;
    }
    free(deletedValue);
    free(removed.key);
    free(removed.text);
    for (unsigned i = target; i < count; i++) {
        shaderPresetKey(key, i);
        addKey(&st.dropped, key);
        st.revision++;
    }
    return 1;
}

int settingsShaderPresetDelete(const char* name) {
    return shaderPresetDelete(name, 0);
}

int settingsShaderPresetDeleteAndSave(const char* name) {
    return shaderPresetDelete(name, 1);
}
