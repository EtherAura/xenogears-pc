/* The last texts of each of the player's games (lastlines.h). */

#include "lastlines.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "main/game_state.h"
#include "pc_arena.h"
#include "system/gameid.h"
#include "system/gauntlet.h"
#include "system/hw.h"
#include "system/netplay.h"
#include "system/start.h"
#include "system/stateimage.h"

_Static_assert(BACKLOG_NEWEST >= LASTLINES_TEXTS, "the backlog hands out as many texts as a list shows");

#define PAUSE UINT64_C(10000000000) /* from the last letter to the write, in nanoseconds */
#define WIDTH_MAX 1024              /* of a row, in pixels: the widest line image the backlog copies */

typedef struct {
    BacklogEntry info; /* its text or its pixels in `data`, no space between the pixel lines */
    void* data;
    int live; /* its backlog entry (info.made) is among the newest and may still change */
} Text;

/* More than the list shows: a text still printing can turn out the same as the
 * one before it, and then an older one shows again. */
#define KEPT (LASTLINES_TEXTS + BACKLOG_NEWEST)

typedef struct {
    unsigned id;
    int loaded; /* its file was read, or it has none to read */
    int dirty;  /* the file lacks something */
    int count;
    Text texts[KEPT]; /* the oldest first */
} Game;

static Game begun = {.loaded = 1}; /* the last new game of this run, before its first save and after it */
static Game saved;                 /* the last other game */
static Game viewed;                /* the last one read for the page alone */
static Game* game = &begun;        /* the running one */
static unsigned number;            /* its number now: 0 again in a state from before its first save */
static uint32_t taken;             /* the newest backlog entry seen (BacklogEntry.made) */
static int stirred;                /* something is new since the last tick */
static uint64_t lastLetter;
static unsigned refused[16]; /* the last games whose file could not be written */
static unsigned refusals;

/* ---- a text ------------------------------------------------------------- */

static int rowsKept(const BacklogEntry* e) { return e->rows < LASTLINES_ROWS ? e->rows : LASTLINES_ROWS; }

/* A pixel line of the rows kept: of a longer text its last ones. */
static const uint8_t* lineOf(const BacklogEntry* e, int line) {
    return e->pixels + (size_t)((e->rows - rowsKept(e)) * BACKLOG_LINE + line) * (size_t)e->stride;
}

static int same(const BacklogEntry* a, const BacklogEntry* b) {
    if (a->kind != b->kind || (a->text != NULL) != (b->text != NULL)) return 0;
    if (a->text != NULL) return strcmp(a->text, b->text) == 0;
    if (rowsKept(a) != rowsKept(b) || a->width != b->width) return 0;
    for (int y = 0; y < rowsKept(a) * BACKLOG_LINE; y++) {
        if (memcmp(lineOf(a, y), lineOf(b, y), (size_t)a->width) != 0) return 0;
    }
    return 1;
}

/* The words of `e` into t, whose place in the story stays: 1 when they are new. */
static int copyWords(Text* t, const BacklogEntry* e) {
    if (e->text != NULL ? e->text[0] == '\0' : e->pixels == NULL || e->rows <= 0 || e->width <= 0 || e->width > WIDTH_MAX) return 0;
    if (t->data != NULL && same(&t->info, e)) return 0;
    size_t line = (size_t)e->width, size = e->text != NULL ? strlen(e->text) + 1 : line * (size_t)(rowsKept(e) * BACKLOG_LINE);
    uint8_t* data = malloc(size);
    if (data == NULL) return 0;
    if (e->text != NULL) memcpy(data, e->text, size);
    else for (int y = 0; y < rowsKept(e) * BACKLOG_LINE; y++) memcpy(data + (size_t)y * line, lineOf(e, y), line);
    free(t->data);
    t->data = data;
    t->info.kind = e->kind;
    t->info.rows = e->text != NULL ? 0 : rowsKept(e);
    t->info.width = t->info.stride = e->text != NULL ? 0 : e->width;
    t->info.pixels = e->text != NULL ? NULL : data;
    t->info.text = e->text != NULL ? (const char*)data : NULL;
    t->info.body = e->body;
    t->info.outline = e->outline;
    return 1;
}

/* ---- a list ------------------------------------------------------------- */

static int repeats(const Game* g, int i) { return i > 0 && same(&g->texts[i].info, &g->texts[i - 1].info); }

static void removeText(Game* g, int i) {
    free(g->texts[i].data);
    g->count--;
    memmove(&g->texts[i], &g->texts[i + 1], (size_t)(g->count - i) * sizeof(g->texts[0]));
}

/* What can never show again goes: a finished text said twice, and those older
 * than a full list of finished ones. */
static void trim(Game* g) {
    for (int i = g->count - 1; i > 0; i--) {
        if (!g->texts[i].live && repeats(g, i)) removeText(g, i);
    }
    int texts = 0, rows = 0;
    for (int i = g->count - 1; i >= 0; i--) {
        if (g->texts[i].live) continue;
        texts++;
        rows += g->texts[i].info.rows;
        if (texts <= LASTLINES_TEXTS && rows <= LASTLINES_ROWS) continue;
        for (; i >= 0; i--) removeText(g, i);
    }
}

/* The texts the list shows, as places in it, the oldest first. */
static int shown(const Game* g, int out[LASTLINES_TEXTS]) {
    int n = 0, rows = 0;
    for (int i = g->count - 1; i >= 0 && n < LASTLINES_TEXTS; i--) {
        if (repeats(g, i)) continue;
        rows += g->texts[i].info.rows;
        if (rows > LASTLINES_ROWS) break;
        out[n++] = i;
    }
    for (int i = 0; i < n / 2; i++) {
        int other = out[i];
        out[i] = out[n - 1 - i];
        out[n - 1 - i] = other;
    }
    return n;
}

static int add(Game* g, const BacklogEntry* e, int live) {
    if (g->count == KEPT) return 0;
    Text* t = &g->texts[g->count];
    *t = (Text){.info = {.serial = e->serial, .made = e->made, .story = e->story, .room = e->room, .portrait = -1}, .live = live};
    if (!copyWords(t, e)) return 0;
    g->count++;
    return 1;
}

static void reset(Game* g, unsigned id, int loaded) {
    for (int i = 0; i < g->count; i++) free(g->texts[i].data);
    *g = (Game){.id = id, .loaded = loaded};
}

/* ---- its file ----------------------------------------------------------- */

#define MARK "XGLT"
#define NO_ROOM 0xFFFF
enum { VERSION = 1, HEAD = 8, FIELDS = 14 }; /* FIELDS: a text's bytes between its length and its words */

static void put16(uint8_t* p, unsigned v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}
static unsigned get16(const uint8_t* p) { return (unsigned)p[0] | (unsigned)p[1] << 8; }
static uint32_t get32(const uint8_t* p) { return (uint32_t)get16(p) | (uint32_t)get16(p + 2) << 16; }

static size_t packedLine(int width) { return ((size_t)width + 3) / 4; }

/* The bytes of a text's words in the file. */
static size_t wordsSize(const BacklogEntry* e) {
    return e->text != NULL ? strlen(e->text) : packedLine(e->width) * (size_t)(e->rows * BACKLOG_LINE);
}

static uint8_t* putText(uint8_t* p, const BacklogEntry* e) {
    size_t size = wordsSize(e), length = FIELDS + size;
    put16(p, (unsigned)(length & 0xFFFF));
    put16(p + 2, (unsigned)(length >> 16));
    const unsigned fields[FIELDS / 2] = {(unsigned)e->kind, (unsigned)e->story, e->room < 0 ? NO_ROOM : (unsigned)e->room,
                                         (unsigned)e->rows, (unsigned)e->width, e->body, e->outline};
    p += 4;
    for (int i = 0; i < FIELDS / 2; i++, p += 2) put16(p, fields[i]);
    if (e->text != NULL) {
        memcpy(p, e->text, size);
        return p + size;
    }
    memset(p, 0, size);
    for (int y = 0; y < e->rows * BACKLOG_LINE; y++, p += packedLine(e->width)) {
        const uint8_t* line = lineOf(e, y);
        for (int x = 0; x < e->width; x++) p[x / 4] |= (uint8_t)((line[x] & 3) << (x % 4 * 2));
    }
    return p;
}

/* One text of the file, `size` bytes from its kind on: 0 when a number in it is wrong. */
static int readText(Game* g, const uint8_t* p, size_t size) {
    if (size <= FIELDS) return 0;
    BacklogEntry e = {.kind = (int)get16(p), .story = (int)get16(p + 2), .room = (int)get16(p + 4), .rows = (int)get16(p + 6),
                      .width = (int)get16(p + 8), .body = (uint16_t)get16(p + 10), .outline = (uint16_t)get16(p + 12)};
    p += FIELDS;
    size -= FIELDS;
    if (e.room == NO_ROOM) e.room = -1;
    if (e.kind > BACKLOG_MOVIE || e.room > 0xFFF) return 0;
    uint8_t* words;
    if (e.kind == BACKLOG_MOVIE) {
        if (e.rows != 0 || e.width != 0 || memchr(p, 0, size) != NULL) return 0;
        words = malloc(size + 1);
        if (words == NULL) return 0;
        memcpy(words, p, size);
        words[size] = 0;
        e.text = (const char*)words;
    } else {
        if (e.rows < 1 || e.rows > LASTLINES_ROWS || e.width < 1 || e.width > WIDTH_MAX || size != wordsSize(&e)) return 0;
        words = malloc((size_t)(e.rows * BACKLOG_LINE) * (size_t)e.width);
        if (words == NULL) return 0;
        uint8_t* to = words;
        for (int y = 0; y < e.rows * BACKLOG_LINE; y++, p += packedLine(e.width)) {
            for (int x = 0; x < e.width; x++) *to++ = p[x / 4] >> (x % 4 * 2) & 3;
        }
        e.pixels = words;
        e.stride = e.width;
    }
    int ok = add(g, &e, 0);
    free(words);
    return ok;
}

static void load(Game* g) {
    if (g->loaded) return;
    g->loaded = 1;
    char* path = g->id != 0 ? gameRecordPath("lastlines.bin", g->id) : NULL;
    size_t size = 0;
    uint8_t* file = path != NULL ? SDL_LoadFile(path, &size) : NULL;
    free(path);
    if (file == NULL) return;
    int texts = size >= HEAD && memcmp(file, MARK, 4) == 0 && get16(file + 4) == VERSION ? (int)get16(file + 6) : 0;
    if (texts > LASTLINES_TEXTS) texts = 0;
    for (size_t at = HEAD; texts > 0 && size - at >= 4; texts--) {
        size_t length = get32(file + at);
        at += 4;
        if (length > size - at || !readText(g, file + at, length)) break;
        at += length;
    }
    SDL_free(file);
    trim(g);
}

static int isRefused(unsigned id) {
    for (size_t i = 0; i < SDL_arraysize(refused); i++) {
        if (refused[i] == id) return 1;
    }
    return 0;
}

/* The texts the list shows as the file, first under another name. */
static int putFile(const Game* g, const char* path) {
    int places[LASTLINES_TEXTS], n = shown(g, places);
    size_t size = HEAD, name = strlen(path) + sizeof(".new");
    for (int i = 0; i < n; i++) size += 4 + FIELDS + wordsSize(&g->texts[places[i]].info);
    uint8_t* file = malloc(size);
    char* temp = malloc(name);
    int ok = 0;
    if (file != NULL && temp != NULL) {
        memcpy(file, MARK, 4);
        put16(file + 4, VERSION);
        put16(file + 6, (unsigned)n);
        uint8_t* p = file + HEAD;
        for (int i = 0; i < n; i++) p = putText(p, &g->texts[places[i]].info);
        snprintf(temp, name, "%s.new", path);
        SDL_IOStream* f = SDL_IOFromFile(temp, "wb");
        if (f != NULL) {
            ok = SDL_WriteIO(f, file, size) == size;
            if (!SDL_CloseIO(f)) ok = 0;
            if (ok) ok = SDL_RenamePath(temp, path);
            if (!ok) {
                char why[256]; /* SDL_RemovePath may set another */
                snprintf(why, sizeof why, "%s", SDL_GetError());
                SDL_RemovePath(temp);
                SDL_SetError("%s", why);
            }
        }
    }
    free(temp);
    free(file);
    return ok;
}

/* ---- the running game --------------------------------------------------- */

static void isNew(void) {
    game->dirty = 1;
    stirred = 1;
}

/* t's entry left the backlog's newest. When finish() (backlog.c) dropped it, its
 * number is used again or past the newest's, and its text was the one of the
 * entry before it: t may hold only the start. */
static void finished(Text* t, const BacklogEntry* newest, int n) {
    t->live = 0;
    int dropped = n > 0 && newest[0].serial < t->info.serial;
    const BacklogEntry* before = NULL;
    for (int i = 0; i < n; i++) {
        if (newest[i].serial == t->info.serial) dropped = 1;
        if (newest[i].serial == t->info.serial - 1 && newest[i].made < t->info.made) before = &newest[i];
    }
    if (dropped && before != NULL && copyWords(t, before)) isNew();
}

/* The texts shown since the last time, and those that have grown. */
static void fetch(void) {
    BacklogEntry newest[BACKLOG_NEWEST];
    int n = 0;
    while (n < BACKLOG_NEWEST && backlogNewest(n, &newest[n])) n++;
    for (int i = 0; i < game->count; i++) {
        Text* t = &game->texts[i];
        if (!t->live) continue;
        const BacklogEntry* e = NULL;
        for (int k = 0; k < n && e == NULL; k++) {
            if (newest[k].made == t->info.made) e = &newest[k];
        }
        if (e == NULL) finished(t, newest, n);
        else if (copyWords(t, e)) isNew();
    }
    if (n == 0 || newest[0].made <= taken) return;
    for (int k = n - 1; k >= 0; k--) {
        if (newest[k].made <= taken || newest[k].story < 0) continue;
        load(game);
        trim(game);
        if (add(game, &newest[k], 1) && !repeats(game, game->count - 1)) isNew();
    }
    taken = newest[0].made;
}

void lastLinesWrite(void) {
    fetch();
    if (number == 0 || !game->dirty) return;
    game->dirty = 0;
    if (viewed.id == number) reset(&viewed, 0, 0);
    char* path = isRefused(number) ? NULL : gameRecordPath("lastlines.bin", number);
    if (path != NULL && !putFile(game, path)) {
        fprintf(stderr, "lastlines: cannot write %s: %s\n", path, SDL_GetError());
        refused[refusals++ % SDL_arraysize(refused)] = number;
    }
    free(path);
}

void lastLinesTick(uint64_t now) {
    fetch();
    if (stirred) {
        stirred = 0;
        lastLetter = now;
    } else if (number != 0 && game->dirty && now - lastLetter >= PAUSE) {
        lastLinesWrite();
    }
}

/* The rewind calls this many times a second, so a game's file is read only once
 * its list is needed, and the same game again changes nothing. */
void lastLinesGame(unsigned id, int begins, int assigned) {
    if (stateKept() || (id == number && !begins && !assigned)) return;
    if (assigned) {
        load(game);
        game->id = number = id;
        if (game->count != 0) isNew();
        return;
    }
    lastLinesWrite();
    Game* next = begins || id == 0 || id == begun.id ? &begun : &saved;
    if (next != game) {
        /* What the old game's last texts still print is not the new one's, nor the old one's when it is back. */
        for (int i = 0; i < game->count; i++) game->texts[i].live = 0;
        trim(game);
    }
    if (begins) reset(&begun, id, 1);
    else if (next == &saved && saved.id != id) reset(&saved, id, 0);
    game = next;
    number = id;
}

/* ---- the page ----------------------------------------------------------- */

static int handOut(const Game* g, int story, BacklogEntry out[LASTLINES_TEXTS]) {
    int places[LASTLINES_TEXTS], n = shown(g, places), given = 0;
    for (int i = 0; i < n; i++) {
        if (g->texts[places[i]].info.story > story) continue;
        out[given] = g->texts[places[i]].info;
        out[given].made = 0;
        out[given].serial = (uint32_t)(given + 1);
        given++;
    }
    return given;
}

int lastLinesHere(int story, BacklogEntry out[LASTLINES_TEXTS]) {
    fetch();
    load(game);
    return handOut(game, story, out);
}

int lastLinesOf(unsigned id, int story, BacklogEntry out[LASTLINES_TEXTS]) {
    if (id == 0) return 0;
    if (id == number) return lastLinesHere(story, out);
    if (viewed.id != id) reset(&viewed, id, 0);
    load(&viewed);
    return handOut(&viewed, story, out);
}

/* ---- a text that begins ------------------------------------------------- */

int lastLinesStamp(int kind, int* story, int* room) {
    *story = *room = -1;
    if (hwInWorld() || portSceneReplayActive() || netplayActive() || pcArenaMatchOn() || pcGauntletLaunchActive()) return 0;
    *story = gameState.m1930_fieldVarsBackup[0];
    if (kind != BACKLOG_WORLDMAP && kind != BACKLOG_MOVIE) *room = gameState.m231A_fieldID & 0xFFF;
    return 1;
}
