/* The lines read in each of the player's games (readlines.h). */

#include "readlines.h"

#include <SDL3/SDL.h>
#include <inttypes.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "env.h"
#include "gameid.h"
#include "gametext.h"
#include "stateimage.h"

#define HEADER "# Xenogears: the lines read in this game (a number for each text)\n"
enum { DIGITS = 16 }; /* of a line in the file, before its line break */

typedef struct {
    uint64_t* lines; /* in the order read */
    uint64_t* slots; /* the same by value: open addressing, 0 is empty */
    int count, size; /* size: the slots, a power of two; half as many lines fit */
} List;

typedef struct {
    unsigned id; /* 0: no number yet, or the file the saves without one share */
    int loaded;  /* its file was read, or it has none to read */
    int written; /* this many of the list's first lines are in the file */
    int cut;     /* the file may end inside a line */
    int told;    /* the log has said that the file cannot be written */
    List list;
} Game;

static Game begun = {.loaded = 1}; /* the last new game of this run, before its first save and after it */
static Game saved;                 /* the last other game */
static Game* game = &begun;        /* the running one */
static int unnumbered = 1;         /* it is a new game before its first save: in memory only */

int readLinesOn(void) { return envFlag("XG_TALK_SIGNS"); }

/* ---- a text's number ---------------------------------------------------- */

uint64_t readLinesHash(const unsigned char* text, int size, int lead) {
    int at = 0;
    while (at < size && text[at] != 0) {
        int c = text[at], next = at + 1 < size ? text[at + 1] : -1;
        if (c == 0x0F) {
            int length = gtEscapeLength(next); /* 0 for -1 too */
            if (length == 0) return 0;
            at += length;
        } else if (c >= 0x10 && (c >= lead || (c == 0xFF && next == 0xFF))) {
            at += 2;
        } else {
            at++;
        }
    }
    if (at >= size) return 0;
    uint64_t h = UINT64_C(14695981039346656037); /* FNV-1a */
    for (int i = 0; i <= at; i++) h = (h ^ text[i]) * UINT64_C(1099511628211);
    return h;
}

/* ---- a list ------------------------------------------------------------- */

/* Where the line is, or the empty slot it would take. */
static uint64_t* slotOf(const List* l, uint64_t line) {
    uint64_t at = (line ^ line >> 32) * UINT64_C(0x9E3779B97F4A7C15) >> 32;
    for (;; at++) {
        uint64_t* slot = &l->slots[at & (uint64_t)(l->size - 1)];
        if (*slot == line || *slot == 0) return slot;
    }
}

static int has(const List* l, uint64_t line) {
    return line != 0 && l->size != 0 && *slotOf(l, line) == line;
}

static int grow(List* l) {
    if (l->size > INT_MAX / 2) return 0;
    List g = {.count = l->count, .size = l->size != 0 ? l->size * 2 : 1024};
    g.lines = malloc(sizeof(*g.lines) * (size_t)(g.size / 2));
    g.slots = calloc((size_t)g.size, sizeof(*g.slots));
    if (g.lines == NULL || g.slots == NULL) {
        free(g.lines);
        free(g.slots);
        return 0;
    }
    for (int i = 0; i < g.count; i++) {
        g.lines[i] = l->lines[i];
        *slotOf(&g, g.lines[i]) = g.lines[i];
    }
    free(l->lines);
    free(l->slots);
    *l = g;
    return 1;
}

/* 1 when the line is new. */
static int add(List* l, uint64_t line) {
    if (line == 0 || has(l, line)) return 0;
    if (l->count == l->size / 2 && !grow(l)) return 0;
    *slotOf(l, line) = line;
    l->lines[l->count++] = line;
    return 1;
}

static void reset(Game* g, unsigned id, int loaded) {
    free(g->list.lines);
    free(g->list.slots);
    *g = (Game){.id = id, .loaded = loaded};
}

/* ---- its file ----------------------------------------------------------- */

/* A line of the file: 16 hex digits and nothing else, or 0. */
static uint64_t lineOf(const char* s, size_t n) {
    if (n == DIGITS + 1 && s[DIGITS] == '\r') n--;
    if (n != DIGITS) return 0;
    uint64_t line = 0;
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (digit < 0) return 0;
        line = line << 4 | (uint64_t)digit;
    }
    return line;
}

static void load(Game* g) {
    if (g->loaded) return;
    g->loaded = 1;
    char* path = gameRecordPath("lines", g->id);
    size_t size = 0;
    char* text = path != NULL ? SDL_LoadFile(path, &size) : NULL;
    free(path);
    if (text == NULL) return;
    for (size_t at = 0; at < size;) {
        const char* stop = memchr(text + at, '\n', size - at);
        size_t n = stop != NULL ? (size_t)(stop - (text + at)) : size - at;
        add(&g->list, lineOf(text + at, n));
        at += n + 1;
    }
    g->cut = size != 0 && text[size - 1] != '\n';
    g->written = g->list.count;
    SDL_free(text);
}

/* `before`, then the list's lines from `from` on, in one write. */
static int putLines(const char* path, const char* mode, const char* before, const List* l, int from) {
    SDL_IOStream* f = SDL_IOFromFile(path, mode);
    if (f == NULL) return 0;
    size_t head = strlen(before), size = head + (size_t)(l->count - from) * (DIGITS + 1);
    char* text = malloc(size + 1);
    int ok = text != NULL;
    if (ok) {
        memcpy(text, before, head + 1);
        char* at = text + head;
        for (int i = from; i < l->count; i++, at += DIGITS + 1) snprintf(at, DIGITS + 2, "%016" PRIx64 "\n", l->lines[i]);
        ok = SDL_WriteIO(f, text, size) == size;
    }
    if (!SDL_CloseIO(f)) ok = 0;
    free(text);
    return ok;
}

static void wrote(Game* g, const char* path, int ok) {
    if (ok) {
        g->written = g->list.count;
        g->cut = 0;
        return;
    }
    if (!g->told) fprintf(stderr, "readlines: cannot write %s: %s\n", path, SDL_GetError());
    g->told = 1;
}

/* What the file lacks added to it: the new line, and those an earlier failure left out. */
static void append(Game* g) {
    char* path = gameRecordPath("lines", g->id);
    if (path == NULL) return;
    SDL_PathInfo info;
    int empty = !SDL_GetPathInfo(path, &info) || info.size == 0;
    int ok = putLines(path, "ab", empty ? HEADER : g->cut ? "\n" : "", &g->list, g->written);
    if (!ok) g->cut = 1;
    wrote(g, path, ok);
    free(path);
}

/* The whole list as the file of the game's new number. */
static void writeWhole(Game* g) {
    char* path = gameRecordPath("lines", g->id);
    if (path == NULL) return;
    size_t size = strlen(path) + sizeof(".new");
    char* temp = malloc(size);
    if (temp != NULL) {
        snprintf(temp, size, "%s.new", path);
        int ok = putLines(temp, "wb", HEADER, &g->list, 0) && SDL_RenamePath(temp, path);
        wrote(g, path, ok);
        if (!ok) SDL_RemovePath(temp);
    }
    free(temp);
    free(path);
}

/* ---- the running game --------------------------------------------------- */

void readLinesNote(uint64_t line) {
    if (!readLinesOn() || stateKept()) return;
    load(game);
    if (add(&game->list, line) && !unnumbered) append(game);
}

int readLinesHas(uint64_t line) {
    if (!readLinesOn()) return 0;
    load(game);
    return has(&game->list, line);
}

int readLinesCount(void) {
    if (!readLinesOn()) return 0;
    load(game);
    return game->list.count;
}

/* The rewind calls this many times a second, so a game's file is read only once
 * its list is asked for, and the same game again changes nothing. */
void readLinesGame(unsigned id, int fresh, int event) {
    if (stateKept()) return; /* a match's game: the player's waits in memory and comes back as it was */
    unnumbered = fresh && id == 0;
    if (event == READLINES_NUMBERED) {
        /* The list so far (in memory, or the shared file's) goes on under the number. */
        if (readLinesOn()) load(game);
        game->id = id;
        game->written = game->cut = game->told = 0;
        if (readLinesOn() && game->list.count != 0) writeWhole(game);
        return;
    }
    if (event == READLINES_NEW_GAME) reset(&begun, 0, 1);
    if (unnumbered || (id != 0 && id == begun.id)) {
        game = &begun; /* also back before its first save: what was read stays read */
        return;
    }
    if (saved.id != id) reset(&saved, id, 0);
    game = &saved;
}
