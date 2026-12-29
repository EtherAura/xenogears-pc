/* Small descriptions beside save states (stateabout.h). The key belongs to
 * the bytes in the file, so renames, copies and undo need no bookkeeping. */
#include "stateabout.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>

#include "monocypher.h"
#include "statefile.h" /* stateFileWriteRawBytes: flushed .tmp and rename */

enum { TEXT_MAX = 4096, LINE_MAX_BYTES = 512, PATH_BYTES = 1152 };

uint64_t stateAboutKey(const uint8_t header[256]) {
    uint8_t digest[64];
    crypto_blake2b(digest, sizeof digest, header, 256);
    uint64_t key = 0;
    for (int i = 0; i < 8; i++) key = (key << 8) | digest[i];
    return key;
}

/* A short read can still be followed by more bytes. Zero leaves SDL's
 * status at EOF or an error, which matters for the end of a text. */
static size_t readUpTo(SDL_IOStream* file, void* data, size_t capacity) {
    size_t n = 0;
    while (n < capacity) {
        size_t got = SDL_ReadIO(file, (uint8_t*)data + n, capacity - n);
        if (got == 0) break;
        n += got;
    }
    return n;
}

static int fileKey(const char* path, uint64_t* key) {
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(path, &info) || info.type != SDL_PATHTYPE_FILE) return 0;
    SDL_IOStream* file = SDL_IOFromFile(path, "rb");
    if (file == NULL) return 0;
    uint8_t header[256];
    size_t n = readUpTo(file, header, sizeof header);
    if (!SDL_CloseIO(file) || n != sizeof header) return 0;
    *key = stateAboutKey(header);
    return 1;
}

static int aboutPath(const char* dir, uint64_t key, char* path) {
    if (dir == NULL) return 0;
    int n = snprintf(path, PATH_BYTES, "%s/about/%016llx.txt", dir, (unsigned long long)key);
    return n >= 0 && n < PATH_BYTES;
}

/* Each limit fits in 16 bits, so even the first digit over it cannot overflow. */
static int number(const char** p, int limit) {
    int v = 0;
    if (**p < '0' || **p > '9') return -1;
    do {
        v = v * 10 + (**p - '0');
        (*p)++;
        if (v > limit) return -1;
    } while (**p >= '0' && **p <= '9');
    return v;
}

static int readParty(const char* p, StateAbout* a) {
    for (int i = 0; i < 3; i++) {
        if (i && *p++ != ',') return 0;
        if (*p == '-') {
            p++;
            a->party[i] = -1;
            a->level[i] = 0;
        } else {
            a->party[i] = number(&p, 10);
            if (a->party[i] < 0 || *p++ != ':') return 0;
            a->level[i] = number(&p, 99);
            if (a->level[i] < 1) return 0;
        }
    }
    return *p == '\0';
}

/* At most TEXT_MAX bytes of input. Copy unrecognised lines verbatim to
 * extra (TEXT_MAX + 1 bytes) if a rewrite needs them. */
static int readText(const char* path, StateAbout* a, char* extra) {
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(path, &info) || info.type != SDL_PATHTYPE_FILE || info.size > TEXT_MAX) return 0;
    SDL_IOStream* file = SDL_IOFromFile(path, "rb");
    if (file == NULL) return 0;
    char text[TEXT_MAX + 1];
    size_t n = readUpTo(file, text, sizeof text);
    int eof = SDL_GetIOStatus(file) == SDL_IO_STATUS_EOF;
    if (!SDL_CloseIO(file) || !eof || n > TEXT_MAX || memchr(text, '\0', n)) return 0;
    text[n] = '\0';
    for (const char* p = text; *p;) {
        const char* start = p;
        if (SDL_StepUTF8(&p, NULL) == SDL_INVALID_UNICODE_CODEPOINT && p == start + 1) return 0;
    }

    int room = 0, step = 0, party = 0;
    for (char* line = text; *line;) {
        char* end = strchr(line, '\n');
        if (end == NULL || end - line > LINE_MAX_BYTES) return 0;
        char* last = end > line && end[-1] == '\r' ? end - 1 : end;
        char saved = *last;
        *last = '\0';
        const char* value = strchr(line, '=');
        if (value == NULL || value == line || strchr(line, '\r')) return 0;
        value++;
        if (line == text) {
            if (strcmp(line, "format=1") != 0) return 0;
        } else if (strncmp(line, "format=", 7) == 0) {
            return 0;
        } else if (strncmp(line, "room=", 5) == 0) {
            if (room++) return 0;
            if (strcmp(value, "world") == 0) {
                a->room = -1;
            } else {
                a->room = number(&value, 1023);
                if (a->room < 0 || *value) return 0;
            }
        } else if (strncmp(line, "step=", 5) == 0) {
            if (step++) return 0;
            a->step = number(&value, 65534);
            if (a->step < 0 || *value) return 0;
        } else if (strncmp(line, "party=", 6) == 0) {
            if (party++ || !readParty(value, a)) return 0;
        } else if (extra != NULL) {
            *last = saved;
            size_t bytes = (size_t)(end + 1 - line);
            memcpy(extra, line, bytes);
            extra += bytes;
        }
        line = end + 1;
    }
    if (extra != NULL) *extra = '\0';
    return room && step && party;
}

int stateAboutRead(const char* dir, uint64_t key, StateAbout* out) {
    char path[PATH_BYTES];
    StateAbout a;
    if (!aboutPath(dir, key, path) || !readText(path, &a, NULL)) {
        *out = (StateAbout){.room = -1, .step = -1, .party = {-1, -1, -1}};
        return 0;
    }
    *out = a;
    return 1;
}

int stateAboutWrite(const char* dir, const char* path, const StateAbout* a) {
    /* stateSlotPath and replacedName put a single name after dir and '/'. */
    if (dir == NULL) return 1;
    size_t len = strlen(dir);
    if (strncmp(path, dir, len) != 0 || path[len] != '/' || strpbrk(path + len + 1, "/\\")) return 1;

    uint64_t key;
    char dest[PATH_BYTES], folder[PATH_BYTES];
    if (!fileKey(path, &key) || !aboutPath(dir, key, dest)) return 0;
    snprintf(folder, sizeof folder, "%s/about", dir);
    if (!SDL_CreateDirectory(folder)) return 0;

    char extra[TEXT_MAX + 1] = "";
    StateAbout old;
    if (SDL_GetPathInfo(dest, NULL) && !readText(dest, &old, extra)) return 0;
    if (a->room < -1 || a->room > 1023 || a->step < 0 || a->step > 65534) return 0;
    char room[8] = "world", party[3][8];
    if (a->room >= 0) snprintf(room, sizeof room, "%d", a->room);
    for (int i = 0; i < 3; i++) {
        if (a->party[i] == -1) {
            strcpy(party[i], "-");
        } else {
            if (a->party[i] < 0 || a->party[i] > 10 || a->level[i] < 1 || a->level[i] > 99) return 0;
            snprintf(party[i], sizeof party[i], "%d:%d", a->party[i], a->level[i]);
        }
    }
    char text[TEXT_MAX + 1], why[128];
    int n = snprintf(text, sizeof text, "format=1\nroom=%s\nstep=%d\nparty=%s,%s,%s\n%s",
                     room, a->step, party[0], party[1], party[2], extra);
    return n > 0 && n <= TEXT_MAX && stateFileWriteRawBytes(dest, (const uint8_t*)text, (size_t)n, why, sizeof why);
}

typedef struct {
    char** names;
    int count;
} Texts;

static int endsWith(const char* name, const char* suffix) {
    size_t n = strlen(name), s = strlen(suffix);
    return n >= s && SDL_strcasecmp(name + n - s, suffix) == 0;
}

/* Remove a name from consideration as soon as any copy of its state is seen. */
static SDL_EnumerationResult SDLCALL keepState(void* user, const char* dir, const char* name) {
    if (!endsWith(name, ".xgs") && !endsWith(name, ".xgs.new") && !endsWith(name, ".aside")) {
        return SDL_ENUM_CONTINUE;
    }
    Texts* texts = user;
    char path[PATH_BYTES], text[21];
    uint64_t key;
    int n = snprintf(path, sizeof path, "%s%s", dir, name);
    if (n < 0 || n >= PATH_BYTES || !fileKey(path, &key)) return SDL_ENUM_FAILURE;
    snprintf(text, sizeof text, "%016llx.txt", (unsigned long long)key);
    for (int i = 0; i < texts->count;) {
        if (SDL_strcasecmp(texts->names[i], text) == 0) {
            texts->names[i] = texts->names[--texts->count];
        } else {
            i++;
        }
    }
    return SDL_ENUM_CONTINUE;
}

void stateAboutSweep(const char* dir) {
    if (dir == NULL) return;
    char folder[PATH_BYTES], path[PATH_BYTES];
    int n = snprintf(folder, sizeof folder, "%s/about", dir);
    if (n < 0 || n >= PATH_BYTES) return;
    /* Take the list of texts first. Another window publishes the state
     * before its text, so one made after this list cannot be swept. */
    Texts texts;
    texts.names = SDL_GlobDirectory(folder, "*.txt", 0, &texts.count);
    if (texts.names == NULL) return;
    if (texts.count && SDL_EnumerateDirectory(dir, keepState, &texts)) {
        for (int i = 0; i < texts.count; i++) {
            const char* name = texts.names[i];
            if (strspn(name, "0123456789abcdefABCDEF") != 16 || strcmp(name + 16, ".txt") != 0) continue;
            n = snprintf(path, sizeof path, "%s/%s", folder, name);
            SDL_PathInfo info;
            if (n >= 0 && n < PATH_BYTES && SDL_GetPathInfo(path, &info) && info.type == SDL_PATHTYPE_FILE) {
                SDL_RemovePath(path);
            }
        }
    }
    SDL_free(texts.names);
}
