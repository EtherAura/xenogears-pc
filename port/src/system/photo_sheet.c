/* The format is uploadCharacterSprite's, the places are those of
 * submitSpriteActorToRendering (src/main/sprite.c). photosheettest compares
 * the parts with what that code draws. */
#include "photo_sheet.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "extras/replace.h"
#include "gpu/gpu_internal.h"

/* The viewers' way to an art pack's pictures, where they are built in. */
unsigned xgReplaceChosen(void) __attribute__((weak));
XgReplacer* xgReplacerCreate(void) __attribute__((weak));
void xgReplacerDestroy(XgReplacer* r) __attribute__((weak));
const XgReplaceImage* xgReplaceImage(uint64_t id) __attribute__((weak));
int xgReplacePrims(XgReplacer* r, unsigned libraries, const XgVgpu* gpu, const uint16_t* vram, unsigned version,
                   uint64_t identity, const XgPrim* prims, int n, int poseParts, XgReplace* out, int* pending)
    __attribute__((weak));

static int word(const uint8_t* p) { return p[0] | p[1] << 8; }

static void put(uint16_t* vram, int x, int y, int w, int h, const uint8_t* from) {
    for (int row = 0; row < h; row++)
        for (int i = 0; i < w; i++) {
            uint16_t* to = &vram[((y + row) & (PHOTO_VRAM_H - 1)) * PHOTO_VRAM_W + ((x + i) & (PHOTO_VRAM_W - 1))];
            *to = from ? (uint16_t)word(from + 2 * (row * w + i)) : 0;
        }
}

static uint16_t page(int depth, int blend, int x, int y) {
    return (uint16_t)(depth << 7 | blend << 5 | (y & 0x100) >> 4 | (x & 0x3FF) >> 6);
}
static uint16_t colours(int x, int y) { return (uint16_t)(y << 6 | (x >> 4 & 0x3F)); }

/* A piece of a sheet that is in video memory already. top stays for the
 * pieces after it, as in the game. */
static void placed(const PhotoSheet* s, const uint8_t* tile, int blend, int clut, int* top, PhotoPart* part) {
    int flags = tile[0], x = s->x, y = s->y;
    const int depth = flags & 1, place = flags >> 1 & 7;
    part->clut = colours(s->clutX + clut * 16, s->clutY);
    part->u = (uint8_t)((x & 0x3F) >> (2 - depth));
    if (flags & 0x10) {
        flags |= *++tile << 8;
        x = s->shared[2 * place];
        y = s->shared[2 * place + 1];
        part->clut = colours(flags >> 1 & 0xF0, (flags >> 9 & 0xF) + 0x1CC);
    } else if (s->pages) {
        x = s->pages[2 * place];
        y = s->pages[2 * place + 1];
        part->u = (uint8_t)((x & 0x3F) >> 2);
        *top = y;
    } else x += place * 64;
    part->tpage = page(depth, blend, x, y);
    part->u += tile[1];
    part->v = (uint8_t)(*top + tile[2]);
    part->w = tile[3];
    part->h = tile[4];
}

/* A piece whose texels come with the sheet. */
static void loose(const PhotoSheet* s, const uint8_t* ref, int blend, int clut, PhotoPart* part) {
    const uint8_t* tile = s->data + word(ref) * 4;
    const int at = word(ref + 2), depth = tile[2] & 1;
    part->tpage = page(depth, blend, s->x, s->y);
    part->clut = colours(s->clutX + clut * 16, s->clutY);
    part->u = (uint8_t)(((s->x & 0x3F) + (at & 0x1F)) << (2 - depth));
    part->v = (uint8_t)(s->y + (at >> 5 & 0x3F));
    part->w = tile[0];
    part->h = tile[1];
}

int photoSheetEmpty(const PhotoSheet* sheet, int drawing) { return !(sheet->data[word(sheet->data + 2 * drawing)] & 0x3F); }

int photoSheetParts(const PhotoSheet* sheet, int drawing, uint16_t* vram, PhotoPart parts[PHOTO_PARTS]) {
    struct {
        int8_t x, y;
        int turn; /* 4096 is a full one */
    } bends[8] = {{0}};
    const int header = word(sheet->data), ready = header & 0x8000;
    if (drawing < 1 || drawing > (header & 0x1FF)) return 0;
    const uint8_t* frame = sheet->data + word(sheet->data + 2 * drawing);
    const int count = frame[0] & 0x3F, wide = frame[0] & 0x80, size = ready ? 2 : 4;
    const uint8_t* const refs = frame + (ready ? 4 : 6);
    const uint8_t* p = refs + count * size;
    int group = 4, top = sheet->y;
    for (int i = 0; i < count; i++) {
        int wider = 0, taller = 0, upsideDown = 0;
        while (*p & 0x80) {
            const int c = *p++;
            if (c & 0x40) {
                group = c & 7;
                if (c & 0x20) {
                    bends[group].x = (int8_t)*p++;
                    bends[group].y = (int8_t)*p++;
                }
                bends[group].turn = c & 0x10 ? *p++ << 4 : 0;
            } else {
                if (c & 4) upsideDown = 1;
                if (c & 1) wider = (int8_t)*p++;
                if (c & 2) taller = (int8_t)*p++;
            }
        }
        PhotoPart* part = &parts[i];
        int blend = p[0] >> 4 & 3;
        if (!blend) blend = sheet->blend;
        part->clear = blend != 0;
        if (blend) blend--;
        if (ready) placed(sheet, sheet->data + word(refs + i * size), blend, p[0] & 0xF, &top, part);
        else loose(sheet, refs + i * size, blend, p[0] & 0xF, part);
        const int flip = p[0] & 0x40, w = part->w + wider, h = part->h + taller;
        const int x = wide ? (int16_t)word(p + 1) : (int8_t)p[1], y = wide ? (int16_t)word(p + 3) : (int8_t)p[2];
        p += wide ? 5 : 3;
        part->x[0] = part->x[2] = (float)(flip ? x + w : x);
        part->x[1] = (float)(flip ? x : x + w);
        part->y[0] = part->y[1] = (float)(upsideDown ? y + h : y);
        part->y[2] = (float)(upsideDown ? y : y + h);
        part->group = (uint8_t)group;
    }
    /* The game queues them, the last one first. */
    if (!ready) put(vram, sheet->x, sheet->y, frame[4], frame[5], NULL);
    for (int i = count; !ready && i-- > 0;) {
        const uint8_t* tile = sheet->data + word(refs + i * size) * 4;
        const int at = word(refs + i * size + 2);
        put(vram, sheet->x + (at & 0x1F), sheet->y + (at >> 5 & 0x3F), tile[0] >> (2 - (tile[2] & 1)), tile[1], tile + 4);
    }
    int shown = 0;
    for (int i = 0; i < count; i++) {
        PhotoPart part = parts[i];
        if (sheet->hidden >> part.group & 1) continue;
        /* The bend that stands when the drawing ends counts for the whole group. */
        const double turn = bends[part.group].turn * 6.283185307179586 / 4096, c = cos(turn), s = sin(turn);
        for (int k = 0; k < 3; k++) {
            /* The actor flips the local corners before the group's bend and translation. */
            const double x = part.x[k], y = sheet->flipY ? -part.y[k] : part.y[k];
            part.x[k] = (float)(x * c - y * s + bends[part.group].x);
            part.y[k] = (float)(x * s + y * c + bends[part.group].y);
        }
        int at = shown++;
        for (; sheet->layered && at && parts[at - 1].group < part.group; at--) parts[at] = parts[at - 1];
        parts[at] = part;
    }
    return shown;
}

static void coloursAt(const uint16_t* vram, uint16_t clut, uint16_t out[256]) {
    const int at = (clut >> 6 & (PHOTO_VRAM_H - 1)) * PHOTO_VRAM_W + (clut & 63) * 16;
    for (int i = 0; i < 256; i++) out[i] = vram[(at + i) % (PHOTO_VRAM_W * PHOTO_VRAM_H)];
}

PhotoTexels photoPartTexels(const uint16_t* vram, const PhotoPart* part, uint8_t indices[256 * 256], uint16_t colours[256]) {
    const int depth = part->tpage >> 7 & 1, across = 2 - depth, bits = 4 << depth;
    const int left = (part->tpage & 15) * 64, top = (part->tpage & 16) * 16;
    for (int y = 0; y < part->h; y++)
        for (int x = 0; x < part->w; x++) {
            const int u = (part->u + x) & 255, v = (part->v + y) & 255;
            const unsigned c = vram[(top + v) * PHOTO_VRAM_W + ((left + (u >> across)) & (PHOTO_VRAM_W - 1))];
            indices[y * part->w + x] = (uint8_t)(c >> (u & ((1 << across) - 1)) * bits & ((1 << bits) - 1));
        }
    coloursAt(vram, part->clut, colours);
    return (PhotoTexels){indices, part->w, part->w, part->h, colours, part->clear};
}

/* A dot's place in the drawing gives its texel: the corners' quad run backwards. */
void photoPaint(const PhotoTexels* t, const float x[3], const float y[3], PhotoFit fit, uint8_t* out, int w, int h) {
    const double ax = x[1] - x[0], ay = y[1] - y[0], bx = x[2] - x[0], by = y[2] - y[0], area = ax * by - ay * bx;
    if (fabs(area) < 1e-6 || !(fit.scale > 0)) return;
    const double xs[] = {0, ax, bx, ax + bx}, ys[] = {0, ay, by, ay + by};
    double x0 = 0, x1 = 0, y0 = 0, y1 = 0;
    for (int i = 1; i < 4; i++) {
        x0 = fmin(x0, xs[i]), x1 = fmax(x1, xs[i]);
        y0 = fmin(y0, ys[i]), y1 = fmax(y1, ys[i]);
    }
    const int left = (int)fmax(0, floor((x[0] + x0 - fit.left) * fit.scale)), right = (int)fmin(w, ceil((x[0] + x1 - fit.left) * fit.scale));
    const int top = (int)fmax(0, floor((y[0] + y0 - fit.top) * fit.scale)), bottom = (int)fmin(h, ceil((y[0] + y1 - fit.top) * fit.scale));
    const double across = t->w / area, down = t->h / area, uStep = by * across / fit.scale, vStep = -ay * down / fit.scale;
    for (int row = top; row < bottom; row++) {
        const double dx = (left + .5) / fit.scale + fit.left - x[0], dy = (row + .5) / fit.scale + fit.top - y[0];
        const double uFirst = (dx * by - dy * bx) * across, vFirst = (ax * dy - ay * dx) * down;
        for (int i = left; i < right; i++) {
            const double u = uFirst + (i - left) * uStep, v = vFirst + (i - left) * vStep;
            if (!(u >= 0 && v >= 0 && u < t->w && v < t->h)) continue;
            const int at = (int)v * t->stride + (int)u;
            uint8_t c[4];
            if (t->colours) {
                const unsigned word = t->colours[t->pixels[at]];
                if (!word) continue;
                for (int k = 0; k < 3; k++) c[k] = (uint8_t)((word >> 5 * k & 31) << 3 | (word >> 5 * k & 31) >> 2);
                c[3] = word & 0x8000 ? 128 : 255;
            } else {
                memcpy(c, t->pixels + 4 * at, 4);
                if (!c[3]) continue;
            }
            uint8_t* to = out + 4 * (row * w + i);
            const int through = t->clear && c[3] < 255;
            for (int k = 0; k < 3; k++) to[k] = through && to[3] ? (uint8_t)((to[k] + c[k]) / 2) : c[k];
            to[3] = through && to[3] < 128 ? 128 : through ? to[3] : 255;
        }
    }
}

void photoShrink(const uint8_t* from, int w, int h, int times, uint8_t* out, int stride) {
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            unsigned sum[4] = {0};
            for (int i = 0; i < times * times; i++) {
                const uint8_t* c = from + 4 * ((y * times + i / times) * w * times + x * times + i % times);
                for (int k = 0; k < 3; k++) sum[k] += c[k] * c[3];
                sum[3] += c[3];
            }
            uint8_t* to = out + 4 * (y * stride + x);
            for (int k = 0; k < 3; k++) to[k] = (uint8_t)(sum[3] ? (sum[k] + sum[3] / 2) / sum[3] : 0);
            to[3] = (uint8_t)((sum[3] + times * times / 2) / (times * times));
        }
}

/* ---- a figure's book of drawings ------------------------------------------ */

typedef struct {
    float left, top, right, bottom;
} Bounds;

struct PhotoBook {
    PhotoSheet sheet;
    int count;
    unsigned libraries, version;
    XgReplacer* pack;
    uint16_t vram[PHOTO_VRAM_W * PHOTO_VRAM_H], colours[256];
    uint8_t indices[256 * 256];
    PhotoPart parts[PHOTO_PARTS];
    XgPrim quads[PHOTO_PARTS];
    XgReplace found[PHOTO_PARTS];
    uint8_t* large;
    size_t largeSize;
    int w, h;     /* the picture that scale fits */
    double scale;
    Bounds bounds[]; /* of each drawing, from 1 */
};

static Bounds boundsOf(const PhotoPart* parts, int count) {
    Bounds b = {0};
    for (int i = 0; i < count; i++)
        for (int k = 0; k < 4; k++) {
            const float x = k < 3 ? parts[i].x[k] : parts[i].x[1] + parts[i].x[2] - parts[i].x[0];
            const float y = k < 3 ? parts[i].y[k] : parts[i].y[1] + parts[i].y[2] - parts[i].y[0];
            if (i + k == 0) b = (Bounds){x, y, x, y};
            b.left = fminf(b.left, x), b.right = fmaxf(b.right, x);
            b.top = fminf(b.top, y), b.bottom = fmaxf(b.bottom, y);
        }
    return b;
}

PhotoBook* photoBookOpen(const PhotoSheet* sheet, int drawings) {
    PhotoBook* book = calloc(1, sizeof *book + (size_t)(drawings + 1) * sizeof *book->bounds);
    if (!book) return NULL;
    book->sheet = *sheet;
    book->count = drawings;
    memcpy(book->vram, vramShadow, sizeof book->vram);
    for (int i = 1; i <= drawings; i++)
        book->bounds[i] = boundsOf(book->parts, photoSheetParts(sheet, i, book->vram, book->parts));
    if (xgReplaceChosen && xgReplacerCreate && (book->libraries = xgReplaceChosen())) book->pack = xgReplacerCreate();
    return book;
}

void photoBookClose(PhotoBook* book) {
    if (!book) return;
    if (book->pack) xgReplacerDestroy(book->pack);
    free(book->large);
    free(book);
}

/* A little air at the sides, and under the feet. */
static double fitting(const Bounds* b, int w, int h) {
    return fmin(w * .93 / fmax(b->right - b->left, 1), h * .92 / fmax(b->bottom - b->top, 1));
}

static int larger(const void* a, const void* b) {
    const double x = *(const double*)a, y = *(const double*)b;
    return (x > y) - (x < y);
}

/* What four in five drawings have room for. */
static double scaleFor(PhotoBook* book, int w, int h) {
    if (book->w != w || book->h != h) {
        double all[512];
        int n = 0;
        for (int i = 1; i <= book->count && n < 512; i++) all[n++] = fitting(&book->bounds[i], w, h);
        qsort(all, (size_t)n, sizeof *all, larger);
        book->scale = n ? all[n / 5] : 1;
        book->w = w;
        book->h = h;
    }
    return book->scale;
}

/* As the game would draw this part. */
static XgPrim quadOf(const PhotoPart* part) {
    XgPrim p = {.clut = part->clut, .tpage = part->tpage, .count = 4,
                .flags = (uint8_t)(XG_PRIM_TEXTURED | (part->clear ? XG_PRIM_SEMI : 0))};
    int u = part->u, wide = part->w - 1;
    for (int k = 0; k < 4; k++) {
        p.x[k] = (int16_t)lroundf(k < 3 ? part->x[k] : part->x[1] + part->x[2] - part->x[0]);
        p.y[k] = (int16_t)lroundf(k < 3 ? part->y[k] : part->y[1] + part->y[2] - part->y[0]);
    }
    if (p.x[3] < p.x[0] && --u < 0) u = 0, wide--;
    for (int k = 0; k < 4; k++) {
        p.u[k] = (int16_t)(u + (k & 1) * wide);
        p.v[k] = (int16_t)(part->v + (k >> 1) * (part->h - 1));
    }
    return p;
}

/* A pack's picture for a part, or for the whole drawing. 0: it has to be read again. */
static int packTexels(PhotoBook* book, const XgReplace* found, const PhotoPart* part, PhotoTexels* out) {
    const XgReplaceImage* image = xgReplaceImage(found->id);
    if (!image) return 0;
    const int u = found->pose ? 0 : (part->u - found->u) * found->scale, v = found->pose ? 0 : (part->v - found->v) * found->scale;
    const int w = (found->pose ? found->w : part->w) * found->scale, h = (found->pose ? found->h : part->h) * found->scale;
    if (u < 0 || v < 0 || u + w > image->pw || v + h > image->ph) return 1; /* the game's own, then */
    *out = (PhotoTexels){image->pixels + ((size_t)v * image->pw + u) * (image->indexed ? 1 : 4), image->pw, w, h, NULL, part->clear};
    if (image->indexed) {
        coloursAt(book->vram, found->pose ? found->clut : part->clut, book->colours);
        out->colours = book->colours;
    }
    return 1;
}

int photoBookPaint(PhotoBook* book, int drawing, uint8_t* out, int w, int h, int stride) {
    for (int y = 0; y < h; y++) memset(out + 4 * (size_t)y * stride, 0, 4 * (size_t)w);
    if (drawing < 1 || drawing > book->count || w < 1 || h < 1) return 1;
    const int count = photoSheetParts(&book->sheet, drawing, book->vram, book->parts), times = w > 100 ? 2 : 3;
    const size_t size = (size_t)w * h * times * times * 4;
    if (size > book->largeSize) {
        free(book->large);
        book->largeSize = (book->large = malloc(size)) ? size : 0;
    }
    if (!book->large) return 1;
    memset(book->large, 0, size);
    const Bounds* b = &book->bounds[drawing];
    const double scale = fmin(scaleFor(book, w, h), fitting(b, w, h));
    const PhotoFit fit = {(b->left + b->right) / 2 - w / 2. / scale, b->bottom - h * .96 / scale, scale * times};
    int done = 1, reading = 0;
    memset(book->found, 0, sizeof book->found);
    if (book->pack && count) { /* it takes them in the order they are drawn, the topmost last */
        for (int i = 0; i < count; i++) book->quads[i] = quadOf(&book->parts[count - 1 - i]);
        if (!(word(book->sheet.data) & 0x8000)) book->version++; /* its texels were laid out anew */
        xgReplacePrims(book->pack, book->libraries, NULL, book->vram, book->version, 0, book->quads, count, count, book->found,
                       &reading);
        done = !reading;
    }
    for (int i = 0; i < count; i++) {
        const PhotoPart* part = &book->parts[count - 1 - i];
        const XgReplace* found = &book->found[i];
        if (found->kind == XG_REPLACE_SKIP) continue;
        PhotoTexels texels = {0};
        if (found->kind && !packTexels(book, found, part, &texels)) done = 0;
        if (!texels.pixels) {
            if (found->pose) continue;
            texels = photoPartTexels(book->vram, part, book->indices, book->colours);
        }
        photoPaint(&texels, found->pose ? found->x : part->x, found->pose ? found->y : part->y, fit, book->large, w * times, h * times);
    }
    photoShrink(book->large, w, h, times, out, stride);
    return done;
}
