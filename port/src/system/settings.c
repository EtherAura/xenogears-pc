/*
 * The player's settings.ini (settings.h): read on first use, kept in memory
 * line by line, so a rewrite changes only the values that changed and keeps
 * comments, blank lines, keys this build does not know and the byte order
 * mark some editors put in front.
 */

#include <SDL3/SDL.h>
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "settings.h"
#include "env.h"
#ifdef PLATFORM_PC
#include "pc_wide.h"
#endif

typedef struct {
    char* key;   /* NULL: a comment, blank or unparsed line, kept as text */
    char* value;
    char* text;
} Line;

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
    int none; /* XG_SETTINGS=none, or no pref path */
    int unreadable; /* the file is there but could not be read: never written in this run */
    int existed;
    int marked; /* the file starts with byteOrderMark: in no line, written back first */
    char* path; /* whole, however long: a cut one would name another file. Kept to the end of the run */
    Line* lines;
    int count, cap;
    int dirty;
    /* Grown as needed: a run describes and sets more keys than any fixed
     * count kept up with (xg-89ft.35: 128 of each lost later keys' comments,
     * and let an XG_ override beat a change made in the menu). */
    char** dropped; /* keys set this run: their XG_ overrides no longer apply */
    int droppedCount, droppedCap;
    Doc* docs; /* settingsDescribe: each key's comment, written above it */
    int docCount, docCap;
    Pin* pins; /* settingsPin: held for this run */
    int pinCount, pinCap;
    unsigned revision; /* settingsRevision */
} st;

/* settingsReplaced. Its caller may be another thread and nothing here has a lock: it sets this and touches nothing
 * else, and settingsSave works out what it means. */
static SDL_AtomicInt folderFileReplaced;

static const char* pinned(const char* key) {
    for (int i = 0; i < st.pinCount; i++) {
        if (strcmp(st.pins[i].key, key) == 0) {
            return st.pins[i].value;
        }
    }
    return NULL;
}

static const char shaderPresetSelectionKey[] = "present_shader_user_selection";

static const char byteOrderMark[] = "\xEF\xBB\xBF"; /* UTF-8's */
static const size_t byteOrderMarkSize = sizeof(byteOrderMark) - 1;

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

static char* dup(const char* s) {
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

static Line* addLine(void) {
    st.lines = room(st.lines, st.count, &st.cap, sizeof(*st.lines));
    Line* l = &st.lines[st.count++];
    memset(l, 0, sizeof(*l));
    return l;
}

static void addText(const char* text) {
    addLine()->text = dup(text);
}

static void parseLine(char* raw) {
    char* s = trim(raw);
    char* eq = strchr(s, '=');
    if (*s == '\0' || *s == '#' || *s == ';' || *s == '[' || eq == NULL) {
        if (*s != '\0' && *s != '#' && *s != ';' && *s != '[') {
            fprintf(stderr, "settings: %s: ignoring '%s' (not key=value)\n", st.path, s);
        }
        addText(raw);
        return;
    }
    *eq = '\0';
    char* key = trim(s);
    for (char* p = key; *p != '\0'; p++) {
        *p = (char)tolower((unsigned char)*p);
    }
    Line* l = addLine();
    l->key = dup(key);
    l->value = dup(trim(eq + 1));
}

static void saveAtExit(void) {
    if (st.dirty) {
        settingsSave();
    }
}

/* One line of the file, however long (a shader preset's parameters can run
 * to many kilobytes), with its '\n'; NULL at the end. SDL file APIs accept
 * UTF-8 paths on Windows too. */
static char* readLine(SDL_IOStream* io) {
    size_t n = 0, cap = 256;
    char* line = malloc(cap);
    char c;
    while (line != NULL && SDL_ReadIO(io, &c, 1) == 1) {
        if (n + 2 > cap) {
            char* grown = realloc(line, cap * 2);
            if (grown == NULL) {
                break;
            }
            line = grown;
            cap *= 2;
        }
        line[n++] = c;
        if (c == '\n') {
            break;
        }
    }
    if (line != NULL && n == 0) {
        free(line);
        return NULL;
    }
    if (line != NULL) {
        line[n] = '\0';
    }
    return line;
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
        fprintf(stderr, "xenogears: %s: the usual save folder instead\n", uf.why);
    } else if (portable > 0) {
        if (useFolder(folder, why, sizeof why)) {
            uf.mode = USER_FOLDER_PORTABLE;
            SDL_SetInitialized(&uf.init, true);
            return;
        }
        uf.mode = USER_FOLDER_PORTABLE_FAILED;
        snprintf(uf.why, sizeof uf.why, "%s: %s", folder, why);
        fprintf(stderr, "xenogears: portable.txt's folder %s cannot be used (%s): the usual save folder instead\n",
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
        st.path = dup(env);
    } else {
        char* pref = userFolder();
        if (pref == NULL) {
            fprintf(stderr, "settings: no save folder (%s); settings are not kept\n", SDL_GetError());
            st.none = 1;
            return;
        }
        st.path = join(pref, "settings.ini");
        SDL_free(pref);
    }
    char why[1280] = ""; /* SDL's text for the failed open or read, before another SDL call replaces it */
    SDL_IOStream* f = SDL_IOFromFile(st.path, "rb");
    if (f != NULL) {
        char* line;
        int first = 1;
        st.existed = 1;
        while (SDL_GetIOStatus(f) != SDL_IO_STATUS_ERROR && (line = readLine(f)) != NULL) {
            char* text = line;
            if (first && strncmp(line, byteOrderMark, byteOrderMarkSize) == 0) {
                st.marked = 1;
                text += byteOrderMarkSize;
            }
            first = 0;
            size_t n = strlen(text);
            if (n > 0 && text[n - 1] == '\n') {
                text[--n] = '\0';
            }
            if (n > 0 && text[n - 1] == '\r') {
                text[--n] = '\0';
            }
            parseLine(text);
            free(line);
        }
        if (SDL_GetIOStatus(f) == SDL_IO_STATUS_ERROR) {
            snprintf(why, sizeof(why), "%s", SDL_GetError());
            st.unreadable = 1;
        }
        SDL_CloseIO(f);
        fprintf(stderr, "settings: %s\n", st.path);
    } else {
        snprintf(why, sizeof(why), "%s", SDL_GetError());
        if (SDL_GetPathInfo(st.path, NULL)) {
            st.unreadable = 1;
        } else { /* nothing there: the first run */
            addText("# Xenogears PC port settings (port/src/system/settings.h): key=value.");
            addText("# XG_<KEY> in the environment overrides a key for one run.");
        }
    }
    if (st.unreadable) {
        /* A save would replace the player's file with one that lacks what could not be read. */
        fprintf(stderr, "settings: cannot read %s (%s); settings are not saved in this run\n", st.path, why);
    }
    atexit(saveAtExit);
}

void settingsAbandon(void) {
    load();
    st.dirty = 0;
    st.none = 1;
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

static Line* find(const char* key) {
    for (int i = st.count - 1; i >= 0; i--) {
        if (st.lines[i].key != NULL && strcmp(st.lines[i].key, key) == 0) {
            return &st.lines[i];
        }
    }
    return NULL;
}

static int isDropped(const char* key) {
    for (int i = 0; i < st.droppedCount; i++) {
        if (strcmp(st.dropped[i], key) == 0) {
            return 1;
        }
    }
    return 0;
}

/* A key set or unset this run: its XG_ override no longer applies. */
static void drop(const char* key) {
    if (!isDropped(key)) {
        st.dropped = room(st.dropped, st.droppedCount, &st.droppedCap, sizeof(*st.dropped));
        st.dropped[st.droppedCount++] = dup(key);
    }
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
    if (!isDropped(key)) {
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
    return isDropped(key) || pinned(key) != NULL ? NULL : override(key);
}

unsigned settingsRevision(void) {
    return st.revision;
}

void settingsPin(const char* key, const char* value) {
    st.revision++;
    for (int i = 0; i < st.pinCount; i++) {
        if (strcmp(st.pins[i].key, key) == 0) {
            free(st.pins[i].value);
            st.pins[i].value = dup(value);
            return;
        }
    }
    st.pins = room(st.pins, st.pinCount, &st.pinCap, sizeof(*st.pins));
    st.pins[st.pinCount].key = dup(key);
    st.pins[st.pinCount].value = dup(value);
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
    drop(key);
    Line* l = find(key);
    if (l != NULL) {
        if (strcmp(l->value, value) == 0) {
            return;
        }
        free(l->value);
        l->value = dup(value);
    } else {
        for (int i = 0; i < st.docCount; i++) {
            if (strcmp(st.docs[i].key, key) == 0) {
                char text[300];
                snprintf(text, sizeof(text), "# %s", st.docs[i].comment);
                addText(text);
            }
        }
        l = addLine();
        l->key = dup(key);
        l->value = dup(value);
    }
    st.dirty = 1;
}

void settingsUnset(const char* key) {
    load();
    st.revision++;
    if (pinned(key) != NULL) {
        return;
    }
    drop(key);
    /* The comment settingsSet wrote above a described key goes with it, or
     * each later settingsSet would add another copy (xg-qxfak). */
    char comment[300] = "";
    for (int i = 0; i < st.docCount; i++) {
        if (strcmp(st.docs[i].key, key) == 0) {
            snprintf(comment, sizeof(comment), "# %s", st.docs[i].comment);
        }
    }
    for (int i = st.count - 1; i >= 0; i--) {
        Line* l = &st.lines[i];
        if (l->key != NULL && strcmp(l->key, key) == 0) {
            int first = i;
            if (comment[0] != '\0' && i > 0 && st.lines[i - 1].key == NULL && st.lines[i - 1].text != NULL &&
                strcmp(st.lines[i - 1].text, comment) == 0) {
                first = i - 1;
            }
            for (int j = first; j <= i; j++) {
                free(st.lines[j].key);
                free(st.lines[j].value);
                free(st.lines[j].text);
            }
            memmove(&st.lines[first], &st.lines[i + 1], (size_t)(st.count - i - 1) * sizeof(*l));
            st.count -= i - first + 1;
            i = first;
            st.dirty = 1;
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
    st.docs[st.docCount].key = dup(key);
    st.docs[st.docCount].comment = dup(comment);
    st.docCount++;
}

int settingsSave(void) {
    load();
    if (st.none || st.unreadable || replacedOutside()) {
        return 0;
    }
    if (!st.dirty) {
        return 1;
    }
    char* tmp = join(st.path, ".tmp");
    SDL_IOStream* f = SDL_IOFromFile(tmp, "wb");
    if (f == NULL) {
        fprintf(stderr, "settings: cannot write %s\n", tmp);
        free(tmp);
        return 0;
    }
    int ok=1;
    if (st.marked) ok=SDL_WriteIO(f,byteOrderMark,byteOrderMarkSize)==byteOrderMarkSize;
    for (int i = 0; ok && i < st.count; i++) {
        const Line* l = &st.lines[i];
        if (l->key != NULL) {
            size_t k=strlen(l->key), v=strlen(l->value);
            ok=SDL_WriteIO(f,l->key,k)==k && SDL_WriteIO(f,"=",1)==1 && SDL_WriteIO(f,l->value,v)==v;
        } else {
            size_t n=strlen(l->text);
            ok=SDL_WriteIO(f,l->text,n)==n;
        }
        if (ok) ok=SDL_WriteIO(f,"\n",1)==1;
    }
    if (!SDL_CloseIO(f)) ok=0;
    /* Replace the file in one step, so a crash never leaves half of it. */
    if (!ok || !SDL_RenamePath(tmp, st.path)) {
        fprintf(stderr, "settings: cannot replace %s\n", st.path);
        SDL_RemovePath(tmp);
        free(tmp);
        return 0;
    }
    free(tmp);
    if (!st.existed) {
        st.existed = 1;
        fprintf(stderr, "settings: wrote %s\n", st.path);
    }
    st.dirty = 0;
    return 1;
}

const char* settingsPath(void) {
    load();
    return st.none ? NULL : st.path;
}

/* One key per entry. Tabs frame the existing single-line parameter text
 * without interpreting its punctuation. The version and flag at the ends
 * keep the settings reader from trimming spaces out of any field. */
static const char shaderPresetPrefix[] = "present_shader_user_preset_";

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
        if (find(shaderPresetSelectionKey) != NULL) settingsUnset(shaderPresetSelectionKey);
        return;
    }
    /* Delimiters preserve leading and trailing spaces in the INI. */
    size_t length = strlen(name) + sizeof("1\t\t1");
    char* value = need(malloc(length));
    snprintf(value, length, "1\t%s\t1", name);
    settingsSet(shaderPresetSelectionKey, value);
    free(value);
}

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
    char* fields[4] = {dup(line->value + 2)};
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
    for (int i = 0; i < st.count; i++) {
        const char* key = st.lines[i].key;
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
     * A failed write restores the exact original line order and dirty state. */
    size_t bytes = (size_t)st.count * sizeof(*st.lines);
    Line* original = need(malloc(bytes));
    memcpy(original, st.lines, bytes);
    int dirty = st.dirty;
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
    st.count--;
    memmove(last, last + 1, (size_t)(st.lines + st.count - last) * sizeof(*last));
    Line* selection = settingsShaderPresetSelected(name) ? find(shaderPresetSelectionKey) : NULL;
    char* selectedValue = selection != NULL ? selection->value : NULL;
    if (selection != NULL) selection->value = "";
    st.dirty = 1;
    if (!settingsSave()) {
        memcpy(st.lines, original, bytes);
        st.count++;
        st.dirty = dirty;
        free(original);
        return -1;
    }
    free(original);
    if (selection != NULL) {
        selection->value = dup("");
        free(selectedValue);
        st.revision++;
    }
    free(deletedValue);
    free(removed.key);
    free(removed.text);
    for (unsigned i = target; i < count; i++) {
        shaderPresetKey(key, i);
        drop(key);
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
