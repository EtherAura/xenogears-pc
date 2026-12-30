/*
 * The dialogue backlog's capture (backlog.h; xg-htn.57).
 *
 * The printer draws a text a glyph at a time into a RAM image of the
 * window's current line pair (13 pixel lines, 4 bits a pixel: the even line
 * of the pair in bits 0-1, the odd one in bits 2-3), and uploads it to VRAM
 * after each step; earlier pages and lines exist nowhere once it moves on.
 * So the backlog copies each glyph's pixels as it is printed
 * (pcBacklogLine), into the entry of the window's text, a new row whenever
 * the printer moves to another line or back to its start: names and numbers
 * as they were substituted, a pack's or the other release's glyphs, the
 * pad's button glyphs, all as shown. The extras' dialogue history
 * (port/src/extras/observe.c) copies the same pixels for its own pane.
 *
 * An entry is made at its window's first glyph, so a text that prints
 * nothing (a window opened and closed) leaves none. When a window's next
 * text starts, its last one is finished: the same as the entry before it,
 * it is dropped (the world map's place names come again each time).
 */

#define PC_BACKLOG_DEFINE /* this file defines them: not weak here (include/pc_backlog.h) */
#include "backlog.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "gametext.h"
#include "gpu/gpu.h" /* gpuReadVram: a portrait's face */
#include "gpu/portrait_pack.h" /* a portrait set's picture for it */
#include "gpu/texture.h"       /* its keys */
#include "main/dialog.h"
#include "pc_backlog.h"
#include "pc_gametext.h"
#include "pc_photo.h"
#include "pc_wide.h"
#include "secondtext.h"
#include "settings.h"
#include "system.h"
#include "uihooks.h" /* the settings menu, which shows the backlog: uiRequestBacklog */

/* ---- the setting (host) ---- */

static int chosen, chosenValid;
static unsigned chosenRevision;

int backlogChosen(void) {
    if (!chosenValid || chosenRevision != settingsRevision()) {
        chosen = settingsInt("dialogue_backlog", 0) != 0;
        chosenRevision = settingsRevision();
        chosenValid = 1;
    }
    return chosen;
}

void backlogSetChosen(int on) {
    settingsDescribe("dialogue_backlog", "dialogue_backlog: 1 to keep the text shown so it can be read again (H, or "
                                         "Select+Square on the gamepad); 0 off (default)");
    settingsSetInt("dialogue_backlog", on != 0);
    settingsSave();
    chosenValid = 0;
    if (!on) {
        backlogClear();
    }
}

/* ---- the entries ---- */

#define MAX_ROWS 256 /* a text's: past it, the rest is not kept */

/* The translated glyphs, including substitutions as they were at the
 * time. The room or battle table may be long gone when the reader opens. */
typedef struct {
    char source[80]; /* source names travel with the text through live swaps */
    SecondItem* items;
    int count, unspaced;
    int waits, before; /* page breaks in the printed text, and how many it passed */
    uint8_t* pixels;   /* cached for the reviewer's width */
    int rows, stride;
} Reading;

typedef struct {
    BacklogEntry info;
    uint8_t* pixels; /* capacity rows of BACKLOG_LINE lines, info.stride bytes each */
    char* text;
    int capacity;
    Reading reading;
} Entry;

static Entry entries[BACKLOG_ENTRIES];
static uint32_t serial; /* the newest entry's (0: none yet) */
static uint32_t made;   /* the entries made so far, those dropped since too */
static int count;

static Entry* bySerial(uint32_t s) {
    if (s == 0 || s > serial || serial - s >= (uint32_t)count) {
        return NULL;
    }
    return &entries[(s - 1) % BACKLOG_ENTRIES];
}

static void release(Entry* e) {
    free(e->reading.items);
    free(e->reading.pixels);
    free(e->pixels);
    free(e->text);
    memset(e, 0, sizeof *e);
}

static Entry* newEntry(int kind) {
    Entry* e = &entries[serial % BACKLOG_ENTRIES];
    release(e); /* the oldest, once the ring is full */
    e->info.serial = ++serial;
    e->info.made = ++made;
    e->info.kind = kind;
    e->info.story = e->info.room = -1;
    e->info.portrait = -1;
    if (count < BACKLOG_ENTRIES) {
        count++;
    }
    return e;
}

static int same(const Entry* a, const Entry* b) {
    if (a->info.kind != b->info.kind || a->info.rows != b->info.rows || a->info.width != b->info.width ||
        a->info.portrait != b->info.portrait || a->info.face != b->info.face) {
        return 0;
    }
    if ((a->text != NULL) != (b->text != NULL) || (a->text != NULL && strcmp(a->text, b->text) != 0)) {
        return 0;
    }
    /* One repeated label can have two distinct translations. */
    const Reading *r = &a->reading, *s = &b->reading;
    if (r->count != s->count || r->before != s->before || r->waits != s->waits || strcmp(r->source, s->source) ||
        (r->count && memcmp(r->items, s->items, (size_t)r->count * sizeof *r->items))) return 0;
    for (int y = 0; y < a->info.rows * BACKLOG_LINE; y++) {
        if (memcmp(a->pixels + (size_t)y * a->info.stride, b->pixels + (size_t)y * b->info.stride,
                   (size_t)a->info.width) != 0) {
            return 0;
        }
    }
    return 1;
}

/* An entry is done: the newest the same as the one before it goes. */
static void finish(uint32_t s) {
    Entry* e = bySerial(s);
    if (e == NULL || s != serial || count < 2) {
        return;
    }
    Entry* before = bySerial(s - 1);
    if (before != NULL && same(e, before)) {
        release(e);
        serial--;
        count--;
    }
}

int backlogCount(void) {
    return count;
}

int backlogGet(int index, BacklogEntry* out) {
    if (out == NULL || index < 0 || index >= count) {
        return 0;
    }
    const Entry* e = bySerial(serial - (uint32_t)(count - 1 - index));
    if (e == NULL) {
        return 0;
    }
    *out = e->info;
    out->pixels = e->pixels;
    out->text = e->text;
    return 1;
}

int backlogNewest(int back, BacklogEntry* out) {
    return back >= 0 && back < BACKLOG_NEWEST && backlogGet(count - 1 - back, out);
}

/* Lay out once per width, joining the pages into one scrollable entry.
 * gtPagesDraw lends one page of pixels until the next draw. */
static int layoutReading(Reading* r, int width) {
    if (width < 16 || width > SECOND_PAGE_WIDTH * 4) return 0;
    if (r->stride == width) return r->rows > 0;
    SecondLine line = {.items = r->items, .count = r->count, .unspaced = r->unspaced};
    SecondPages pages;
    /* Leave a unit for the outline. Keep authored breaks between answers. */
    if (!gtPagesMakeChoices(&line, width / 4 - 1, SECOND_PAGE_ROWS, line.count, &pages)) return 0;
    /* Only through the current prompt. Where releases pause at different
     * points, take the corresponding fraction of the translated script.
     * A wrap within a prompt does not count as a new one. */
    int parts = pages.pages[pages.count - 1].waits + 1;
    int through = ((r->before + 1) * parts - 1) / (r->waits + 1);
    int rows = 0, count = 0;
    while (count < pages.count && rows < MAX_ROWS && pages.pages[count].waits <= through) {
        rows += pages.pages[count++].rows;
    }
    if (!rows) return 0;
    if (rows > MAX_ROWS) rows = MAX_ROWS;
    uint8_t* pixels = realloc(r->pixels, (size_t)rows * BACKLOG_LINE * width);
    if (!pixels) return 0;
    r->pixels = pixels;
    r->stride = width;
    r->rows = rows;
    int y = 0;
    for (int i = 0; i < count; i++) {
        BacklogEntry page;
        gtPagesDraw(&pages, i, &page);
        for (int j = 0; j < page.rows * BACKLOG_LINE && y < rows * BACKLOG_LINE; j++, y++) {
            memcpy(pixels + (size_t)y * width, page.pixels + (size_t)j * page.stride, (size_t)width);
        }
    }
    return 1;
}

int backlogRead(int index, const char* source, int width, BacklogEntry* out) {
    if (!backlogGet(index, out)) return 0;
    Reading* r = &bySerial(out->serial)->reading;
    if (!r->items || !source || strcmp(source, r->source) || width <= 0) return 1;
    if (out->face) width -= BACKLOG_FACE_TEXT;
    if (layoutReading(r, width)) {
        out->pixels = r->pixels;
        out->rows = r->rows;
        out->width = out->stride = r->stride;
    }
    return 1;
}

/* ---- the windows being printed ---- */

#define TRACKS 8 /* the field's four, the battle's, the world map's two, one spare */

typedef struct {
    int id;          /* the game's portrait id, or -1: none */
    int u, v;        /* the quad's u0, v0 (face: the first texel it draws) */
    unsigned clut, tpage;
    int mirrored;
} Portrait;

typedef struct {
    const void* window;
    int ignored;     /* the port's own prompt (pcBacklogIgnore) */
    int kind;        /* this text's, or -1: not kept */
    uint32_t entry;  /* its entry once a glyph came, else 0 */
    int line, x;     /* the last glyph's */
    Portrait portrait; /* the window's (pcBacklogPortrait) */
    char second[80]; /* the other source when the text was queued */
    int queued;
} Track;
static Track tracks[TRACKS];

static Track* track(const void* window, int add) {
    Track* free_ = NULL;
    for (int i = 0; i < TRACKS; i++) {
        if (tracks[i].window == window) return &tracks[i];
        if (tracks[i].window == NULL && free_ == NULL) free_ = &tracks[i];
    }
    if (!add) return NULL;
    if (free_ == NULL) {
        /* More windows than ever print at once: the one longest without an entry goes. */
        free_ = &tracks[0];
        for (int i = 1; i < TRACKS; i++) {
            if (!tracks[i].ignored && (free_->ignored || tracks[i].entry < free_->entry)) free_ = &tracks[i];
        }
        finish(free_->entry);
    }
    memset(free_, 0, sizeof *free_);
    free_->window = window;
    free_->kind = -1;
    free_->portrait.id = -1;
    return free_;
}

/* ---- the faces ---- */

/* One per screen (the field, a battle), portrait id, the CLUT half it was
 * drawn with (the field's two per slot; a battle has one CLUT) and mirrored
 * or not (a mirrored one can be a file of its own). On one screen these name
 * one picture. The two screens are kept apart: each finds an id's file in a
 * table of its own (portraitMapping, battleDialogPortraitsTable), and the bug
 * fixes mend the field's only (pcGameplayPortraitTim), so an id can be two
 * pictures. Each with the state of the portrait sets it was made under
 * (setsState). */
#define FACE_KEYS (2 * 256 * 2 * 2)
static uint32_t* faces[FACE_KEYS];
static uint64_t faceSets[FACE_KEYS];
static int faceCount;

/* Whether the window's draw shows a portrait set's picture at all: not with
 * portraits from the texture pack, nor with replacements withheld. */
static int setsShown(void) {
    return !textureUsePack(PC_TEX_PORTRAIT) && textureReplacementsShown();
}

/* What a face depends on besides VRAM: the portrait sets' generation
 * (PortraitPackStats.generation, moved by every switch or reload) and whether
 * their pictures show. */
static uint64_t setsState(void) {
    PortraitPackStats sets;
    portraitPackStats(&sets);
    return sets.generation * 2 + (uint64_t)setsShown();
}

int backlogFaceCount(void) {
    return faceCount;
}

static void clearFaces(void) {
    for (int i = 0; i < FACE_KEYS; i++) {
        free(faces[i]);
        faces[i] = NULL;
        faceSets[i] = 0;
    }
    faceCount = 0;
}

/* 15-bit to RGBA (bytes R, G, B, A), 0 clear: as the menu's pictures
 * (port/src/ui/assets.cpp rgba). */
static uint32_t faceRgba(uint16_t c) {
    if (c == 0) return 0;
    uint32_t r = c & 31, g = (c >> 5) & 31, b = (c >> 10) & 31;
    r = r << 3 | r >> 2;
    g = g << 3 | g >> 2;
    b = b << 3 | b >> 2;
    return r | g << 8 | b << 16 | 0xFF000000u;
}

#define VRAM_W 1024
#define VRAM_H 512

/* A portrait set's picture for this face (port/src/gpu/portrait_pack.c): the
 * pack swaps the dialogue portrait only as the quad draws (gp0.c,
 * portraitPackClassSample, by the 64x64 8-bit face's texel and palette keys),
 * never in VRAM, so the face read above is the original. Looked up the same
 * way, by the same keys from the same VRAM, when the window's draw would have
 * shown it (no texture pack appearance for portraits, replacements shown),
 * and brought to 64x64 (each scale x scale block's top left texel), mirrored
 * as the quad was. u0: the first texel column the quad draws (face). Alpha as
 * the pack's (0, 128, 255): nonzero is drawn. */
static void packFace(const uint16_t* vram, const Portrait* p, int u0, uint32_t* out) {
    if (!setsShown()) return;
    TextureRequest r;
    memset(&r, 0, sizeof r);
    r.tpage = (uint16_t)p->tpage;
    r.clut = (uint16_t)p->clut;
    r.u = u0;
    r.v = p->v;
    r.w = r.h = BACKLOG_FACE;
    PortraitImage image;
    if (!portraitPackImage(textureTexelKeyIn(vram, r), texturePaletteKeyIn(vram, r.clut, 256), &image)) return;
    if (image.rgba == NULL || image.scale < 1 || image.size != BACKLOG_FACE * image.scale) return;
    for (int y = 0; y < BACKLOG_FACE; y++) {
        for (int x = 0; x < BACKLOG_FACE; x++) {
            const uint8_t* s = image.rgba + ((size_t)y * image.scale * image.size + (size_t)x * image.scale) * 4;
            uint32_t c = s[3] ? (uint32_t)s[0] | (uint32_t)s[1] << 8 | (uint32_t)s[2] << 16 | (uint32_t)s[3] << 24 : 0;
            out[y * BACKLOG_FACE + (p->mirrored ? BACKLOG_FACE - 1 - x : x)] = c;
        }
    }
}

/* The face as the window's quad samples it (its texture page's depth, its
 * CLUT), copied the first time that portrait is shown on that screen (kind:
 * BACKLOG_FIELD or BACKLOG_BATTLE), and again the first time after the player
 * switched or reloaded the portrait sets, or turned their pictures off or on
 * (a set's picture, packFace, is the new set's or none). Made again in its
 * own memory: the entries that name it keep a good pointer, and show the
 * portrait as the window draws it now. */
static const uint32_t* face(const Portrait* p, int kind) {
    if (p->id < 0 || p->id > 255) return NULL;
    int picture = (kind == BACKLOG_BATTLE ? 256 : 0) + p->id;
    int key = (picture * 2 + (int)((p->clut >> 6) & 1)) * 2 + (p->mirrored != 0);
    uint64_t state = setsState();
    uint32_t* out = faces[key];
    if (out != NULL && faceSets[key] == state) return out;
    int depth = (int)(p->tpage >> 7) & 3;
    if (depth == 3) return NULL;
    uint16_t* vram = malloc((size_t)VRAM_W * VRAM_H * sizeof *vram);
    int made = out == NULL;
    if (made) out = malloc((size_t)BACKLOG_FACE * BACKLOG_FACE * sizeof *out);
    if (vram == NULL || out == NULL) {
        free(vram);
        if (made) free(out);
        return NULL;
    }
    gpuReadVram(vram);
    int tx = (int)(p->tpage & 15) * 64, ty = (int)((p->tpage >> 4) & 1) * 256;
    int cx = (int)(p->clut & 63) * 16, cy = (int)(p->clut >> 6) & (VRAM_H - 1);
    /* The first texel column drawn. The field's mirrored quad has u0 on its
     * right edge, which is not drawn, and u0 + 64 on its left
     * (setupDialogWindowPortraitPoly, setupFacePolyPosition): it draws
     * u0 + 1 to u0 + 64, as gp0.c's portraitTrimLow has it. The battle's has
     * u0 + 63 on its left (battleDialogLoadPortrait), so starts at u0. */
    int u0 = p->u + (p->mirrored && kind == BACKLOG_FIELD);
    for (int y = 0; y < BACKLOG_FACE; y++) {
        int v = (p->v + y) & 255;
        const uint16_t* line = vram + (size_t)(ty + v) * VRAM_W;
        for (int x = 0; x < BACKLOG_FACE; x++) {
            int u = (u0 + x) & 255;
            uint16_t c;
            if (depth == 2) {
                c = line[(tx + u) & (VRAM_W - 1)];
            } else {
                unsigned index = depth == 1 ? (line[(tx + u / 2) & (VRAM_W - 1)] >> ((u & 1) * 8)) & 0xFF
                                            : (line[(tx + u / 4) & (VRAM_W - 1)] >> ((u & 3) * 4)) & 0xF;
                c = vram[(size_t)cy * VRAM_W + ((cx + (int)index) & (VRAM_W - 1))];
            }
            out[y * BACKLOG_FACE + (p->mirrored ? BACKLOG_FACE - 1 - x : x)] = faceRgba(c);
        }
    }
    if (depth == 1) packFace(vram, p, u0, out);
    free(vram);
    /* Whole before a new entry names it; one made again is rewritten on the
     * game thread, which alone reads it (backlog.h), so no draw sees it half
     * made. */
    faces[key] = out;
    faceSets[key] = state;
    if (made) faceCount++;
    return out;
}

/* The screen's kind of text, or -1 for a screen whose text is not kept. */
static int screenKind(void) {
    if (hwInWorld()) return -1; /* the extras' sandboxes: not the game the player plays */
    switch (pcWideGetMode()) {
    case PC_WIDE_FIELD: return BACKLOG_FIELD;
    case PC_WIDE_WORLDMAP: return BACKLOG_WORLDMAP;
    case PC_WIDE_BATTLE: return BACKLOG_BATTLE;
    default: return -1; /* menus, Battling, the kernel's screens */
    }
}

static void noteSource(Track* t) {
    const char* source = pcGameTextDiscDialogue() ? "" : secondTextSource();
    SDL_strlcpy(t->second, source, sizeof t->second);
}

void pcBacklogPortrait(const void* window, int portrait, int u, int v, unsigned clut, unsigned tpage, int mirrored) {
    if (pcPhotoDrawing()) return;
    Track* t = track(window, backlogChosen());
    if (t == NULL) return;
    t->ignored = 0; /* a window opened anew is the game's again (a prompt in one of the field's says so after) */
    t->portrait.id = portrait >= 0 && portrait <= 255 ? portrait : -1;
    t->portrait.u = u;
    t->portrait.v = v;
    t->portrait.clut = clut;
    t->portrait.tpage = tpage;
    t->portrait.mirrored = mirrored != 0;
    /* Field and battle call this just before fetching the string, even
     * without a portrait. A swap during the opening animation must not
     * change which language the printer's bytes belong to. */
    t->queued = backlogChosen() && screenKind() >= 0;
    if (t->queued) noteSource(t);
}

void backlogClear(void) {
    for (int i = 0; i < BACKLOG_ENTRIES; i++) release(&entries[i]);
    count = 0; /* (serial goes on: an old serial never names a new entry) */
    for (int i = 0; i < TRACKS; i++) {
        tracks[i].entry = 0;
        tracks[i].queued = 0;
        tracks[i].second[0] = '\0';
    }
    clearFaces(); /* (no entry is left to name one) */
}

void pcBacklogIgnore(const void* window) {
    if (pcPhotoDrawing()) return;
    Track* t = track(window, 1);
    if (t != NULL) {
        t->ignored = 1;
        t->kind = -1;
        t->entry = 0;
    }
}

void pcBacklogText(const void* window) {
    if (pcPhotoDrawing()) return;
    Track* t = track(window, backlogChosen());
    if (t == NULL) return;
    finish(t->entry);
    t->entry = 0;
    t->line = t->x = -1;
    t->kind = t->ignored || !backlogChosen() ? -1 : screenKind();
    if (t->kind >= 0 && !t->queued) noteSource(t);
    t->queued = 0;
}

static int grow(Entry* e, int rows) {
    if (rows <= e->capacity) return 1;
    int want = e->capacity > 0 ? e->capacity * 2 : 4;
    if (want < rows) want = rows;
    uint8_t* p = realloc(e->pixels, (size_t)want * BACKLOG_LINE * e->info.stride);
    if (p == NULL) return 0;
    memset(p + (size_t)e->capacity * BACKLOG_LINE * e->info.stride, 0,
           (size_t)(want - e->capacity) * BACKLOG_LINE * e->info.stride);
    e->pixels = p;
    e->capacity = want;
    return 1;
}

extern s32 fieldMapNumber;

static void keepReading(Reading* r, const Track* t) {
    if (!*t->second || pcGameTextDiscDialogue()) return;
    const DialogWindow18* w = t->window;
    const u8* start = gameTextWindowStart(w, NULL);
    int table, line = gameTextWindowLine(w, start, &table);
    if (line < 0) return;
    SecondValues values;
    memcpy(values.m70_vars, w->m70_vars, sizeof values.m70_vars);
    values.m80_stringRef = w->m80_stringRef;
    SecondLine text;
    int read = table == SECOND_ROOM
        ? gameTextSecondLine(t->second, gtCurrentDisc(), fieldMapNumber & 0x3FFF, line, &values, &text)
        : gameTextSecondTable(t->second, table, line, &values, &text);
    if (!read || text.count <= 0) return;
    size_t bytes = (size_t)text.count * sizeof *text.items;
    r->items = malloc(bytes);
    if (!r->items) return;
    memcpy(r->items, text.items, bytes);
    r->count = text.count;
    r->unspaced = text.unspaced;
    strcpy(r->source, t->second);
}

static void readingProgress(Reading* r, const DialogWindow18* w) {
    const u8* start = gameTextWindowStart(w, NULL);
    if (!start) return;
    const u8* at = w->m10_flags & 0x80 ? w->m20_savedString : w->m1C_currentStringToPrint;
    int before;
    r->waits = gameTextPageBreaks(start, at, &before);
    if (r->before != before) r->stride = 0; /* another page is now visible */
    r->before = before;
}

void pcBacklogLine(const void* window, const void* image, int stride, int x, int width, int line, int odd) {
    if (pcPhotoDrawing()) return;
    if (image == NULL || stride <= 0 || stride > 256 || x < 0 || width <= 0 || x + width > stride) return;
    Track* t = track(window, 0);
    if (t == NULL || t->kind < 0 || !backlogChosen()) return;
    Entry* e = bySerial(t->entry);
    if (e == NULL || e->info.stride != stride * 4) {
        e = newEntry(t->kind);
        e->info.stride = stride * 4;
        e->info.body = fontPalettes[1];
        e->info.outline = fontPalettes[2];
        /* The window's portrait at its text's start: its face, copied now
         * (the world map's windows show none). */
        if ((t->kind == BACKLOG_FIELD || t->kind == BACKLOG_BATTLE) && t->portrait.id >= 0) {
            e->info.face = face(&t->portrait, t->kind);
            if (e->info.face != NULL) e->info.portrait = t->portrait.id;
        }
        keepReading(&e->reading, t);
        t->entry = e->info.serial;
        t->line = t->x = -1;
    }
    if (line != t->line || x <= t->x) {
        if (e->info.rows >= MAX_ROWS || !grow(e, e->info.rows + 1)) {
            t->kind = -1; /* this text: no more */
            return;
        }
        e->info.rows++;
        if (e->reading.items) readingProgress(&e->reading, window);
    }
    t->line = line;
    t->x = x;
    /* This glyph's columns, and the one before it: the outline the printer
     * adds reaches a pixel to the left (printDialogCharacter). Never past
     * the glyph: the line image keeps an earlier text's pixels there. */
    int from = x * 4 > 0 ? x * 4 - 1 : 0, to = (x + width) * 4;
    uint8_t* row = e->pixels + (size_t)(e->info.rows - 1) * BACKLOG_LINE * e->info.stride;
    const uint16_t* words = image;
    for (int y = 0; y < BACKLOG_LINE; y++) {
        for (int p = from; p < to; p++) {
            unsigned v = words[y * stride + p / 4] >> ((p & 3) * 4);
            row[y * e->info.stride + p] = (uint8_t)((v >> (odd ? 2 : 0)) & 3);
        }
    }
    if (to > e->info.width) e->info.width = to;
}

/* ---- the controls (host) ---- */

int backlogHoldsSelect(void) {
    return backlogChosen() && screenKind() >= 0;
}

/* pad.c, each vblank: port 1's buttons (live or scripted, before the game's
 * remapping). Square pressed first may already have attacked, sorted
 * items or equipped a weapon. Only a new Square with Select opens history. */
#define PAD_SQUARE 0x0080u
#define PAD_SELECT 0x0100u
#define PAD_START 0x0800u
static unsigned lastButtons;
void backlogPad(unsigned buttons) {
    unsigned down = buttons & ~lastButtons, chord = PAD_SELECT | PAD_SQUARE;
    lastButtons = buttons;
    if ((buttons & chord) == chord && (down & PAD_SQUARE) && !(buttons & PAD_START) && backlogChosen()) {
        uiRequestBacklog();
    }
}

int backlogKey(int scancode, int mod) {
    (void)mod;
    if (scancode != SDL_SCANCODE_H || !backlogChosen()) {
        return 0;
    }
    uiRequestBacklog();
    return 1;
}

/* ---- captions ---- */

static char lastCaption[512];

void backlogCaption(const char* utf8) {
    if (pcPhotoDrawing()) return;
    if (utf8 == NULL || utf8[0] == '\0') {
        lastCaption[0] = '\0';
        return;
    }
    if (!backlogChosen() || strcmp(utf8, lastCaption) == 0) return;
    snprintf(lastCaption, sizeof lastCaption, "%s", utf8);
    if (hwInWorld()) return;
    Entry* e = newEntry(BACKLOG_MOVIE);
    size_t n = strlen(utf8) + 1;
    e->text = malloc(n);
    if (e->text != NULL) memcpy(e->text, utf8, n);
    finish(e->info.serial);
}
