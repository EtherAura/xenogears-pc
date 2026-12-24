/*
 * Kinds of files and the formats the asset browser opens (files.h). The
 * decoders that are game code (LZSS, the bundle relocation) run as the game's
 * own, in a sandbox; the checks and the TIM reader are ours.
 */

#include "files.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "main/memory.h"
#include "pc_convert.h"
#include "sandbox.h"

static uint32_t rd32(const uint8_t* p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint16_t rd16(const uint8_t* p) {
    return (uint16_t)(p[0] | p[1] << 8);
}

const char* xgKindName(XgKind k) {
    static const char* const names[XG_KIND_COUNT] = {
        "unknown", "empty",        "TIM picture",         "LZSS stream",          "offset bundle",
        "packed VRAM uploads",     "model archive",       "WDS sample bank",      "SMDS music score",
        "SEDS sound effects",      "PS-X EXE",            "TIM pictures",
    };
    return k >= 0 && k < XG_KIND_COUNT ? names[k] : "?";
}

XgKind xgIdentify(const uint8_t* d, int size) {
    if (size <= 0) {
        return XG_KIND_EMPTY;
    }
    XgTim tim;
    int used;
    XgBundle b;
    if (size >= 8 && memcmp(d, "PS-X EXE", 8) == 0) {
        return XG_KIND_EXE;
    }
    if (size >= 0x30 && memcmp(d, "wds ", 4) == 0) {
        return XG_KIND_WDS;
    }
    if (size >= 0x20 && memcmp(d, "smds", 4) == 0) {
        return XG_KIND_SMDS;
    }
    if (size >= 0x20 && memcmp(d, "seds", 4) == 0) {
        return XG_KIND_SEDS;
    }
    if (xgTimParse(d, size, &tim) && tim.size >= size - 2048) {
        return XG_KIND_TIM;
    }
    if (xgTimRun(d, size, NULL, 0) >= 2) {
        return XG_KIND_TIMS;
    }
    if (xgModelCheck(d, size)) {
        return XG_KIND_MODEL;
    }
    if (xgTexturesCheck(d, size)) {
        return XG_KIND_TEXTURES;
    }
    if (xgBundleParse(d, size, &b)) {
        return XG_KIND_BUNDLE;
    }
    if (xgLzssCheck(d, size, &used) > 0) {
        return XG_KIND_LZSS;
    }
    return XG_KIND_UNKNOWN;
}

/* ---- the file map (docs/ASSETS.md) ---------------------------------------------------------- */

const char* xgKnownLocation(int disc, int dir, int f, char* out, int n) {
    static const char* const overlays[] = {"battling", "field", "world map", "battle", "menu", "movie"};
    static const char* const world[] = {"",        "archive",    "TIM bundle",   "TIM bundle",    "WDS sample bank",
                                        "main song", "SEDS sound effects", "flight song", "battle song", "terrain",
                                        "terrain, transposed"};
    out[0] = '\0';
    switch (dir) {
    case 0x01:
        if (f >= 2 && f <= 5) {
            snprintf(out, n, "resident WDS sample bank %d", f - 2);
        } else if (f == 6) {
            snprintf(out, n, "dialogue font");
        } else if (f == 7) {
            snprintf(out, n, "item and name strings");
        } else if (f >= 0x0D && f <= 0x12) {
            snprintf(out, n, "%s overlay", overlays[f - 0x0D]);
        }
        break;
    case 0x04:
        if (f >= 0x46 && f <= 0xA0) {
            snprintf(out, n, "dialogue portrait %d (TIM)", f - 0x46);
        } else if (f == 0xA8) {
            snprintf(out, n, "field sound effects (SEDS)");
        } else if (f == 0xAC) {
            snprintf(out, n, "logos");
        } else if (f >= 0xB8 && f < 0xB8 + 2 * 730) {
            snprintf(out, n, (f - 0xB8) % 2 ? "field %d textures (sector-aligned uploads)" : "field %d archive",
                     (f - 0xB8) / 2);
        } else if (f >= 0x6BA && f < 0x6BA + 2 * 72) {
            snprintf(out, n, (f - 0x6BA) % 2 ? "Gear %d model bundle" : "Gear %d animation", (f - 0x6BA) / 2);
        } else if (f >= 0x7FB && f <= 0x852) {
            snprintf(out, n, "event slide %d (TIM)", f - 0x7FB);
        } else if (f >= 0x05 && f < 0x46) {
            snprintf(out, n, "field sprite bundle, party character %d?", f - 5);
        }
        break;
    case 0x0C:
        if (f == 3) {
            snprintf(out, n, "battle common archive");
        }
        break;
    case 0x0D:
        if (f >= 2 && f < 2 + 2 * 76) {
            snprintf(out, n, (f - 2) % 2 ? "enemy set %d visuals" : "enemy set %d definition", (f - 2) / 2);
        }
        break;
    case 0x0E:
        snprintf(out, n, "battle effect sprites");
        break;
    case 0x0F:
        if (f >= 6 && f < 6 + 2 * 75) {
            snprintf(out, n, (f - 6) % 2 ? "arena %d terrain" : "arena %d model bundle", (f - 6) / 2);
        }
        break;
    case 0x10:
        if (f == 1) {
            snprintf(out, n, "menu resources");
        }
        break;
    case 0x18:
        if (f == 1) {
            snprintf(out, n, "movie library overlay");
        }
        break;
    case 0x19:
        snprintf(out, n, "movie streams (STR, XA)");
        break;
    case 0x1C:
        if (f >= 2 && f <= 8) {
            snprintf(out, n, "extra WDS sample bank");
        } else if (f >= 0x13 && f < 0x114) {
            snprintf(out, n, (f - 0x13) % 2 ? "music %d score (SMDS)" : "music %d samples (WDS)", (f - 0x13) / 2);
        } else if (f >= 0x114 && f <= 0x11E) {
            snprintf(out, n, "SEDS sound effect bank");
        }
        break;
    case 0x24:
        if (f >= 0x2C && f < 0x2B + 0x0B * 17) {
            int k = (f - 0x2B) % 0x0B;
            if (k >= 1) {
                snprintf(out, n, "world map %d: %s", (f - 0x2B) / 0x0B, world[k]);
            }
        }
        break;
    case 0x29:
        snprintf(out, n, "battle Gear (animation in the next file)");
        break;
    case 0x2A:
        snprintf(out, n, "battle action sprites");
        break;
    case 0x2C:
    case 0x2D:
        snprintf(out, n, "battle sprite animations and sounds");
        break;
    case 0x30:
        if (f == 1 || (f >= 4 && f <= 6)) {
            static const char* const b[] = {"", "Battling song", "", "", "Battling heightfield", "Battling TIMs",
                                            "Battling portraits"};
            snprintf(out, n, "%s", b[f]);
        }
        break;
    case 0x31:
        if (f >= 2 && f <= 0x32) {
            snprintf(out, n, "Battling fighter %d", f - 2);
        }
        break;
    default:
        break;
    }
    if (out[0] != '\0' && disc == 2 && dir != 0x19) {
        size_t len = strlen(out);
        snprintf(out + len, (size_t)n - len, " (disc 1's map)");
    }
    return out;
}

/* ---- LZSS ----------------------------------------------------------------------------------- */

#define LZSS_MAX (32 << 20)
#define LZSS_SLACK 16  /* bytes the walk may run past the data (its padding) */
#define LZSS_OVERRUN 160 /* output past the size: the decoder ends groups of eight */

/* Input byte i of the `held` bytes the caller has: 0 past them, not loaded. */
static int lzssByte(const uint8_t* d, int held, int i) {
    return i < held ? d[i] : 0;
}

int xgLzssCheckIn(const uint8_t* d, int size, int room, int* used) {
    if (size < 6) {
        return -1;
    }
    uint32_t total = rd32(d);
    if (total < 4 || total > LZSS_MAX || (uint64_t)total * 9 + 64 < (uint64_t)(size - 4) * 8) {
        return -1;
    }
    int held = size + (room < 0 ? 0 : room > LZSS_SLACK ? LZSS_SLACK : room);
    /* The game's walk (port/src/game/main/lzss.c): whole groups of eight
     * items, while the output is short of the size. */
    uint32_t o = 0;
    int i = 4;
    while (o < total) {
        if (i >= size + LZSS_SLACK) {
            return -1;
        }
        int flags = lzssByte(d, held, i++);
        for (int bit = 0; bit < 8; bit++, flags >>= 1) {
            if (!(flags & 1)) {
                i++;
                o++;
                continue;
            }
            if (i + 1 >= size + LZSS_SLACK) {
                return -1;
            }
            int hi = lzssByte(d, held, i + 1);
            uint32_t back = (uint32_t)(lzssByte(d, held, i) | (hi & 0xF) << 8);
            int n = (hi >> 4) + 3;
            i += 2;
            if (back == 0 || back > o) {
                return -1;
            }
            o += (uint32_t)n;
        }
        if (i > size + LZSS_SLACK) {
            return -1;
        }
    }
    /* The stream fills the data (a whole file or bundle member), give or
     * take its last group and alignment. */
    if (i < size - 64) {
        return -1;
    }
    *used = i;
    return (int)total;
}

int xgLzssCheck(const uint8_t* d, int size, int* used) {
    return xgLzssCheckIn(d, size, LZSS_SLACK, used);
}

static XgSandbox* decoder;

static XgSandbox* decoderSandbox(void) {
    if (decoder == NULL) {
        decoder = xgSandboxCreate(NULL, 64u << 20);
    } else {
        xgSandboxReset(decoder, 0);
    }
    return decoder;
}

uint8_t* xgLzssDecompressIn(const uint8_t* data, int size, int room, int* outSize) {
    int used;
    int total = xgLzssCheckIn(data, size, room, &used);
    XgSandbox* sb = total > 0 ? decoderSandbox() : NULL;
    if (sb == NULL) {
        return NULL;
    }
    uint8_t* out = calloc(1, (size_t)total + LZSS_OVERRUN);
    xgSandboxEnter(sb);
    uint8_t* src = xgSandboxCopy(data, (size_t)size); /* and LZSS_SLACK bytes more */
    uint8_t* dst = xgSandboxAlloc((size_t)total + LZSS_OVERRUN);
    if (out != NULL && src != NULL && dst != NULL) {
        memset(src + size, 0, LZSS_SLACK);
        decompress(src, dst); /* the game's decoder */
        memcpy(out, dst, (size_t)total);
    } else {
        free(out);
        out = NULL;
    }
    xgSandboxLeave(sb);
    *outSize = total;
    return out;
}

uint8_t* xgLzssDecompress(const uint8_t* data, int size, int* outSize) {
    return xgLzssDecompressIn(data, size, LZSS_SLACK, outSize);
}

/* ---- offset bundles ------------------------------------------------------------------------- */

int xgBundleParse(const uint8_t* d, int size, XgBundle* b) {
    if (size < 8) {
        return 0;
    }
    uint32_t count = rd32(d);
    if (count == 0 || count > 4096 || 4 + 4 * (uint64_t)count > (uint64_t)size) {
        return 0;
    }
    uint32_t first = rd32(d + 4);
    int hasEnd = first == 4 * count + 8;
    if (first != 4 * count + 4 && !hasEnd) {
        return 0;
    }
    if (hasEnd && 8 + 4 * (uint64_t)count > (uint64_t)size) {
        return 0; /* the end offset would lie past the data */
    }
    uint32_t prev = first;
    for (uint32_t i = 1; i < count; i++) {
        uint32_t o = rd32(d + 4 + 4 * i);
        if (o < prev || o > (uint32_t)size) {
            return 0;
        }
        prev = o;
    }
    int end = size;
    if (hasEnd) {
        uint32_t e = rd32(d + 4 + 4 * count);
        if (e < prev || e > (uint32_t)size + 2048) {
            return 0;
        }
        end = (int)e < size ? (int)e : size;
    }
    b->count = (int)count;
    b->hasEnd = hasEnd;
    b->end = end;
    return 1;
}

int xgBundleMember(const uint8_t* d, int size, const XgBundle* b, int i, int* memberSize) {
    if (i < 0 || i >= b->count) {
        return -1;
    }
    int start = (int)rd32(d + 4 + 4 * i);
    int end = i + 1 < b->count ? (int)rd32(d + 8 + 4 * i) : b->end;
    end = end > size ? size : end;
    *memberSize = end > start ? end - start : 0;
    return start;
}

int xgBundleCheckRelocation(const uint8_t* data, int size) {
    XgBundle b;
    XgSandbox* sb = xgBundleParse(data, size, &b) ? decoderSandbox() : NULL;
    if (sb == NULL) {
        return 0;
    }
    int ok = 0;
    xgSandboxEnter(sb);
    u8* copy = xgSandboxCopy(data, (size_t)size);
    if (copy != NULL) {
        void** table = pcRelocTable((u32*)copy); /* the PC's doPointerRelocation */
        ok = table != NULL;
        for (int i = 1; ok && i <= b.count; i++) {
            ok = (u8*)table[i] == copy + rd32(data + 4 * i);
        }
    }
    xgSandboxLeave(sb);
    return ok;
}

/* ---- TIM ------------------------------------------------------------------------------------ */

int xgTimParse(const uint8_t* d, int size, XgTim* t) {
    if (size < 20 || rd32(d) != 0x10) {
        return 0;
    }
    uint32_t flags = rd32(d + 4);
    int mode = (int)(flags & 7);
    if ((flags & ~0xFu) != 0 || mode > 3) {
        return 0;
    }
    memset(t, 0, sizeof(*t));
    t->bpp = mode == 0 ? 4 : mode == 1 ? 8 : mode == 2 ? 16 : 24;
    t->hasClut = (flags & 8) != 0;
    int p = 8;
    if (t->hasClut) {
        uint32_t bytes = rd32(d + p);
        t->clutX = rd16(d + p + 4);
        t->clutY = rd16(d + p + 6);
        t->clutW = rd16(d + p + 8);
        t->clutH = rd16(d + p + 10);
        if (bytes != 12 + (uint64_t)t->clutW * t->clutH * 2 || t->clutW == 0 || t->clutH == 0 ||
            p + (int64_t)bytes > size || t->clutX >= 1024 || t->clutY >= 512) {
            return 0;
        }
        t->clut = (const uint16_t*)(d + p + 12);
        p += (int)bytes;
    }
    if (p + 12 > size) {
        return 0;
    }
    uint32_t bytes = rd32(d + p);
    t->imgX = rd16(d + p + 4);
    t->imgY = rd16(d + p + 6);
    t->imgW = rd16(d + p + 8);
    t->imgH = rd16(d + p + 10);
    if (bytes != 12 + (uint64_t)t->imgW * t->imgH * 2 || t->imgW == 0 || t->imgH == 0 || p + (int64_t)bytes > size ||
        t->imgX >= 1024 || t->imgY >= 512) {
        return 0;
    }
    t->pixels = d + p + 12;
    t->width = t->bpp == 4 ? t->imgW * 4 : t->bpp == 8 ? t->imgW * 2 : t->bpp == 16 ? t->imgW : t->imgW * 2 / 3;
    t->size = p + (int)bytes;
    return 1;
}

int xgTimRun(const uint8_t* d, int size, int* at, int max) {
    int n = 0, p = 0;
    XgTim t;
    while (p < size && xgTimParse(d + p, size - p, &t)) {
        if (at != NULL && n < max) {
            at[n] = p;
        }
        n++;
        p += (t.size + 3) & ~3;
    }
    /* A pack: the pictures fill it (give or take its last sector). */
    return n >= 1 && p >= size - 2048 ? n : 0;
}

int xgTimBlocks(const uint8_t* d, int size, uint32_t at, XgTimBlock out[2], int* next) {
    *next = 0;
    if (size < 8 || at > (uint32_t)size - 8 || rd32(d + at) != 0x10) {
        return 0;
    }
    int n = 0, p = (int)at + 8;
    for (int part = (rd32(d + at + 4) & 8) ? 0 : 1; part < 2; part++) { /* the CLUT, the picture */
        if (p > size - 12) {
            return n;
        }
        uint32_t bytes = rd32(d + p);
        XgTimBlock b = {rd16(d + p + 4), rd16(d + p + 6), rd16(d + p + 8), rd16(d + p + 10), p + 12};
        if ((int64_t)b.w * b.h * 2 <= size - p - 12) {
            out[n++] = b;
        }
        if (bytes < 12 || bytes > (uint32_t)(size - p)) {
            return n;
        }
        p += (int)bytes;
    }
    *next = p;
    return n;
}

int xgTimClutCount(const XgTim* t) {
    if (!t->hasClut || t->bpp > 8) {
        return 0;
    }
    int colours = t->bpp == 4 ? 16 : 256;
    int perRow = t->clutW >= colours ? t->clutW / colours : 1;
    return perRow * t->clutH;
}

static void clutPlace(const XgTim* t, int clut, int* x, int* y) {
    int colours = t->bpp == 4 ? 16 : 256;
    int perRow = t->clutW >= colours ? t->clutW / colours : 1;
    *x = (clut % perRow) * colours;
    *y = clut / perRow;
}

uint16_t xgTimClutWord(const XgTim* t, int clut) {
    int x = 0, y = 0;
    if (xgTimClutCount(t) > 0) {
        clutPlace(t, clut, &x, &y);
    }
    return (uint16_t)(((t->clutX + x) >> 4 & 0x3F) | (t->clutY + y) << 6);
}

static uint32_t widen(uint16_t c, int zeroClear) {
    uint32_t r = c & 31, g = c >> 5 & 31, b = c >> 10 & 31;
    r = r << 3 | r >> 2;
    g = g << 3 | g >> 2;
    b = b << 3 | b >> 2;
    uint32_t a = zeroClear && c == 0 ? 0 : 255;
    return r | g << 8 | b << 16 | a << 24;
}

void xgTimDecode(const XgTim* t, int clut, int zeroClear, uint32_t* rgba) {
    int cx = 0, cy = 0;
    int haveClut = xgTimClutCount(t) > 0;
    if (haveClut) {
        clut = clut < 0 ? 0 : clut >= xgTimClutCount(t) ? xgTimClutCount(t) - 1 : clut;
        clutPlace(t, clut, &cx, &cy);
    }
    for (int y = 0; y < t->imgH; y++) {
        const uint8_t* row = t->pixels + (size_t)y * t->imgW * 2;
        for (int x = 0; x < t->width; x++) {
            uint32_t out;
            if (t->bpp == 16) {
                out = widen(rd16(row + x * 2), zeroClear);
            } else if (t->bpp == 24) {
                const uint8_t* p = row + x * 3;
                out = p[0] | p[1] << 8 | p[2] << 16 | 0xFF000000u;
            } else {
                int index = t->bpp == 4 ? (row[x / 2] >> ((x & 1) * 4)) & 15 : row[x];
                if (!haveClut) {
                    uint32_t v = (uint32_t)(t->bpp == 4 ? index * 17 : index);
                    out = v | v << 8 | v << 16 | 0xFF000000u;
                } else {
                    int ci = (cy * t->clutW) + cx + index;
                    uint16_t c = ci < t->clutW * t->clutH ? t->clut[ci] : 0;
                    out = widen(c, zeroClear);
                }
            }
            rgba[(size_t)y * t->width + x] = out;
        }
    }
}

/* ---- packed uploads, models ----------------------------------------------------------------- */

int xgTexturesCheck(const uint8_t* d, int size) {
    if (size < 24) {
        return 0;
    }
    uint32_t count = rd32(d);
    if (count == 0 || count > 1024 || 4 + 4 * (uint64_t)count + 16 > (uint64_t)size) {
        return 0;
    }
    int p = 4 + 4 * (int)count;
    for (uint32_t i = 0; i < count; i++) {
        if (p + 16 > size) {
            return 0;
        }
        uint32_t tag = rd32(d + p);
        int w = rd16(d + p + 12), h = rd16(d + p + 14);
        if ((tag != 0x1100 && tag != 0x1101) || w == 0 || h == 0 || w > 1024 || h > 512) {
            return 0;
        }
        p += 16 + w * h * 2;
        if (p > size) {
            return 0;
        }
    }
    return (int)count;
}

int xgSheetCheck(const uint8_t* d, int size, int at) {
    if (size < 4 || at < 0 || at > size - 4) {
        return 0;
    }
    uint32_t count = rd32(d + at);
    if (count == 0 || count > 16 || 4 * (int)count > size - at - 4) {
        return 0;
    }
    for (uint32_t k = 0; k < count; k++) {
        int64_t page = (int64_t)at + (int32_t)rd32(d + at + 4 + 4 * k);
        if (page < 0 || page > size - 4) {
            return 0;
        }
        /* In 64 bits: 0xFFFF * 0xFFFF does not fit an int. */
        int64_t w = rd16(d + page), h = rd16(d + page + 2);
        if (w * h * 2 > size - page - 4) {
            return 0;
        }
    }
    return (int)count;
}

int xgModelCheck(const uint8_t* d, int size) {
    if (size < 0x48) {
        return 0;
    }
    uint32_t parts = rd32(d), flags = rd32(d + 4);
    if (parts == 0 || parts > 256 || flags > 3 || rd32(d + 8) != 0 || rd32(d + 12) != 0 ||
        0x10 + parts * 0x38 > (uint32_t)size) {
        return 0;
    }
    for (uint32_t i = 0; i < parts; i++) {
        const uint8_t* b = d + 0x10 + i * 0x38;
        uint32_t lo = 0x10 + parts * 0x38;
        uint16_t vertices = rd16(b + 2), prims = rd16(b + 4), groups = rd16(b + 6);
        if (vertices == 0 || prims == 0 || groups == 0 || groups > prims) {
            return 0;
        }
        for (int k = 0; k < 4; k++) {
            uint32_t o = rd32(b + 8 + 4 * k);
            if (o < lo || o >= (uint32_t)size) {
                return 0;
            }
        }
    }
    return (int)parts;
}

int xgModelParts(const uint8_t* d, int size) {
    if (d == NULL || size < 0x10) {
        return 0;
    }
    uint32_t parts = rd32(d), flags = rd32(d + 4);
    if (parts == 0 || parts > 4096 || (flags & 1) != 0 || rd32(d + 8) != 0 || rd32(d + 12) != 0 ||
        0x10 + parts * 0x38 > (uint32_t)size) {
        return 0;
    }
    return (int)parts;
}

int xgModelConvertible(const uint8_t* d, int size) {
    int parts = xgModelParts(d, size);
    for (int i = 0; i < parts; i++) {
        const uint8_t* b = d + 0x10 + i * 0x38;
        /* In 64 bits: the sums must not wrap back into the data. */
        uint64_t end = (uint64_t)size, mesh = rd32(b + 0x10), table = rd32(b + 0x1C);
        for (int k = rd16(b + 6); k > 0; k--) {
            if (mesh + 4 > end) {
                return 0;
            }
            int count = (int16_t)rd16(d + mesh + 2);
            /* polyRenderDefs has 17 rows, each with 8 bytes of indices a primitive. */
            if (d[mesh] >= 17 || count < 0) {
                return 0;
            }
            mesh += 4 + 8 * (uint64_t)count;
            if (mesh > end) {
                return 0;
            }
        }
        if (table != 0) {
            if (table + 4 > end) {
                return 0;
            }
            int32_t count = (int32_t)rd32(d + table);
            if (count < 0 || table + 4 + 12 * ((uint64_t)count + 1) > end) {
                return 0;
            }
        }
    }
    return parts;
}

/* n (1 or more) records of `stride` bytes at `at` lie inside the data, and the
 * s16 at `index` in each names one of `vertices` vertices. */
static int indicesInside(const uint8_t* d, int size, uint32_t at, int32_t n, int stride, int index, int vertices) {
    /* In 64 bits: the sum must not wrap back into the data. */
    uint64_t p = at;
    if (p + (uint64_t)n * (uint64_t)stride > (uint64_t)size) {
        return 0;
    }
    for (int32_t i = 0; i < n; i++, p += (uint64_t)stride) {
        int v = (int16_t)rd16(d + p + index);
        if (v < 0 || v >= vertices) {
            return 0;
        }
    }
    return 1;
}

int xgModelMorphsInside(const uint8_t* d, int size, int part) {
    const uint8_t* b = d + 0x10 + part * 0x38;
    int normals = (rd16(b) & 0x10) != 0, vertices = rd16(b + 2);
    uint32_t table = rd32(b + 0x1C);
    if (table == 0) {
        return 1;
    }
    int32_t count = (int32_t)rd32(d + table);
    const uint8_t* e = d + table + 4;
    for (int32_t i = 0; i <= count; i++, e += 12) {
        int32_t n = (int32_t)rd32(e);
        if (n < 0) {
            return 0;
        }
        if (n == 0) {
            continue;
        }
        if (i == count) { /* the last entry: the vertices to restore, bare indices */
            if (!indicesInside(d, size, rd32(e + 4), n, 2, 0, vertices)) {
                return 0;
            }
        } else if (!indicesInside(d, size, rd32(e + 4), n, 8, 6, vertices) ||
                   (normals && !indicesInside(d, size, rd32(e + 8), n, 8, 6, vertices))) {
            return 0;
        }
    }
    return 1;
}

int xgModelPartInside(const uint8_t* d, int size, int part) {
    const uint8_t* b = d + 0x10 + part * 0x38;
    /* In 64 bits: the sums must not wrap back into the data. The game reads the
     * copy, to which xgSandboxCopy adds 16 zero bytes. */
    uint64_t end = (uint64_t)size + 16, vertices = rd16(b + 2);
    if (vertices != 0 && rd32(b + 8) + 8 * vertices > end) {
        return 0;
    }
    uint64_t mesh = rd32(b + 0x10), at = rd32(b + 0x14);
    for (int k = rd16(b + 6); k > 0; k--) {
        int type = d[mesh], count = (int16_t)rd16(d + mesh + 2);
        mesh += 4 + 8 * (uint64_t)count;
        if (type == 16) { /* prim10_init reads nothing of the list */
            at += 4 * (uint64_t)count;
            continue;
        }
        /* polyRenderDefs' display list sizes: a colour, and a textured type's coordinates. */
        int textured = type & 1;
        uint64_t bytes = !textured ? 4 : type < 8 ? 8 : 12;
        for (int i = 0; i < count; i++) {
            /* primD_isValid: a textured type takes the page and CLUT words before its own. */
            while (textured && at + 3 < (uint64_t)size && (d[at + 3] == 0xC4 || d[at + 3] == 0xC8)) {
                at += 4;
            }
            at += bytes;
            if (at > end) {
                return 0;
            }
        }
    }
    return 1;
}

/* The first n u16s at p each name a vector of 8 bytes, of the array at `at`, that ends by `end`. */
static int vectorsInside(const uint8_t* p, int n, uint64_t at, uint64_t end) {
    for (int i = 0; i < n; i++) {
        uint64_t index = rd16(p + 2 * i);
        if (index >= 0x8000 || at + 8 * index + 8 > end) { /* the set-up reads an s16 */
            return 0;
        }
    }
    return 1;
}

int xgModelIndicesInside(const uint8_t* d, int size, int part) {
    const uint8_t* b = d + 0x10 + part * 0x38;
    /* In 64 bits, against the copy's end, as above. */
    uint64_t end = (uint64_t)size + 16, vertices = rd32(b + 8), normals = rd32(b + 0xC), mesh = rd32(b + 0x10);
    for (int k = rd16(b + 6); k > 0; k--) {
        int type = d[mesh], count = (int16_t)rd16(d + mesh + 2);
        int corners = type >= 8 && type < 16 ? 4 : 3;
        /* The Gouraud types' set-up lights each corner by its normal; prim10_0 maps the texture by them. */
        int normal = (type & 2) != 0 || type == 16;
        mesh += 4;
        for (int i = 0; i < count; i++, mesh += 8) {
            if (!vectorsInside(d + mesh, corners, vertices, end) ||
                (normal && !vectorsInside(d + mesh, corners, normals, end))) {
                return 0;
            }
        }
    }
    return 1;
}

/* The count of the [count][offsets] table at `at`, -1 when it does not lie
 * inside the data. At the data's very end it is 0: the zero bytes
 * xgSandboxCopy adds. */
static int64_t tableCount(const uint8_t* d, int size, uint64_t at) {
    if (at == (uint64_t)size) {
        return 0;
    }
    if (size < 4 || at > (uint64_t)size - 4) {
        return -1;
    }
    uint32_t count = rd32(d + at);
    return 4 + 4 * (uint64_t)count <= (uint64_t)size - at ? (int64_t)count : -1;
}

int xgMechaAnimCheck(const uint8_t* d, int size) {
    if (d == NULL || size < 12 || tableCount(d, size, 0) < 2) {
        return 0;
    }
    uint32_t anim = rd32(d + 4), sound = rd32(d + 8);
    if (tableCount(d, size, anim) < 1 || tableCount(d, size, sound) < 0) {
        return 0;
    }
    /* In 64 bits: the sum must not wrap back into the data. */
    return tableCount(d, size, (uint64_t)anim + rd32(d + anim + 4)) >= 0;
}

int xgMechaProgramThere(const uint8_t* d, int size, int id) {
    if (id < 0 || !xgMechaAnimCheck(d, size)) {
        return 0;
    }
    /* The table's first entry is the keyframes'. Just past the last program the
     * game takes the sound's count, which pcConvertMechaData2 puts next, for a
     * program's address: NULL when 0. */
    int64_t programs = tableCount(d, size, rd32(d + 4)) - 1;
    return id < programs || (id == programs && tableCount(d, size, rd32(d + 8)) == 0);
}

int xgMechaAnimStarts(const uint8_t* d, int size) {
    return xgMechaProgramThere(d, size, 0);
}

int xgMechaModelCheck(const uint8_t* d, int size) {
    if (d == NULL || size < 20 || tableCount(d, size, 0) < 4) {
        return 0;
    }
    uint32_t textures = rd32(d + 4), models = rd32(d + 8), bones = rd32(d + 12), gear = rd32(d + 16);
    if (tableCount(d, size, gear) < 1) {
        return 0;
    }
    /* In 64 bits: the sums must not wrap back into the data. The loaders read
     * 20 bytes of parameters, and xgSandboxCopy adds 16 zero bytes. */
    if ((uint64_t)gear + rd32(d + gear + 4) > (uint64_t)size - 4 || textures > (uint32_t)size ||
        (uint64_t)models + 16 > bones || bones > (uint32_t)size) {
        return 0;
    }
    return rd32(d + models) == 0 || xgModelConvertible(d + models, (int)(bones - models)) > 0;
}

int xgMechaBoneCount(const uint8_t* d, int size) {
    uint32_t parts = rd32(d + rd32(d + 8));
    int count = 0;
    /* In 64 bits: the sums must not wrap back into the data. */
    for (uint64_t at = rd32(d + 12); at + 2 <= (uint64_t)size; at += 4, count++) {
        uint16_t id = rd16(d + at);
        if (id >= parts && id != 0xFFFF) {
            return count;
        }
    }
    /* The zero bytes xgSandboxCopy adds are part 0's id, the end when there is no part. */
    return parts == 0 ? count : 0;
}

int xgBattlingSkeletonCheck(const uint8_t* d, int size) {
    if (d == NULL || size < 0x28 || rd32(d) == 0 || rd32(d + 4) == 0) {
        return 0;
    }
    /* In 32 bits, as BL_FILE takes them. */
    uint32_t base = rd32(d + 0x1C), skeleton = rd32(d) - base, model = rd32(d + 4) - base;
    /* In 64 bits: the sums must not wrap back into the data. */
    if ((uint64_t)skeleton + 4 > (uint64_t)size || model >= (uint32_t)size) {
        return 0;
    }
    uint32_t count = rd32(d + skeleton);
    if (count == 0 || count > 255 || (uint64_t)skeleton + 4 + 16 * (uint64_t)count > (uint64_t)size) {
        return 0;
    }
    int parts = xgModelConvertible(d + model, size - (int)model);
    if (parts <= 0) {
        return 0;
    }
    const uint8_t* bone = d + skeleton + 4;
    for (int i = 0; i < (int)count; i++, bone += 16) {
        int parent = (int16_t)rd16(bone), part = (int16_t)rd16(bone + 2);
        if (parent < -1 || parent >= i || part < -1 || part >= parts) {
            return 0;
        }
    }
    return 1;
}

int xgBattlingTextureCheck(const uint8_t* d, int size) {
    if (d == NULL || size < 0x28) {
        return 0;
    }
    uint32_t block = rd32(d + 0x0C);
    if (block == 0) {
        return 1;
    }
    /* The offset in 32 bits, as BL_FILE takes it. The rest in 64: the sums must not wrap back into the data. */
    uint64_t end = (uint64_t)size, at = (uint32_t)(block - rd32(d + 0x1C));
    if (at == end) { /* the zero bytes xgSandboxCopy adds: no records */
        return 1;
    }
    if (at + 4 > end) {
        return 0;
    }
    int32_t count = (int32_t)rd32(d + at);
    if (count <= 0) {
        return 1;
    }
    at += 4 + 4 * (uint64_t)count;
    for (int32_t i = 0; i < count; i++) {
        if (at == end) { /* those zero bytes are no tag of the game's */
            return 1;
        }
        if (at + 4 > end) {
            return 0;
        }
        uint32_t tag = rd32(d + at);
        if (tag != 0x1100 && tag != 0x1101) { /* the game stops here */
            return 1;
        }
        if (at + 16 > end) {
            return 0;
        }
        /* LoadImage's limits. It leaves them in the caller's rect, and the game
         * moves on by that rect: the next record follows the picture as read. */
        int w = (int16_t)rd16(d + at + 12), h = (int16_t)rd16(d + at + 14);
        w = w < 0 ? 0 : w > 1024 ? 1024 : w;
        h = h < 0 ? 0 : h > 512 ? 512 : h;
        at += 16 + 2 * (uint64_t)w * (uint64_t)h;
        if (at > end) {
            return 0;
        }
    }
    return 1;
}

int xgBattlingAnimCheck(const uint8_t* d, int size, int i) {
    if (d == NULL || size < 0x28) {
        return 0;
    }
    /* The offsets in 32 bits, as BL_FILE takes them. The rest in 64: the sums must not wrap back into the data. */
    uint32_t base = rd32(d + 0x1C), skeleton = rd32(d) - base, table = rd32(d + 8) - base;
    uint64_t end = (uint64_t)size, entry = (uint64_t)table + 4 + 4 * (uint64_t)i;
    if ((uint64_t)skeleton + 4 > end || entry + 4 > end) {
        return 0;
    }
    uint32_t address = rd32(d + entry);
    if (address == 0) { /* no animation: the loader skips it */
        return 1;
    }
    uint64_t at = (uint32_t)(address - base);
    if (at + 8 > end) {
        return 0;
    }
    /* The loader compares the counts unsigned: -1 would not end its loop. */
    int channels = (int16_t)rd16(d + at + 4), tracks = (int16_t)rd16(d + at + 6);
    if (channels < 0 || tracks < 0 || at + 8 + 4 * (uint64_t)(channels + tracks) > end) {
        return 0;
    }
    uint32_t bones = rd32(d + skeleton);
    const uint8_t* record = d + at + 8;
    for (int k = 0; k < channels + tracks; k++, record += 4) {
        /* Any other type leaves the record's target unset, and the game writes through it. */
        int type = record[0] & 0x7F;
        if (type < 3 || type > 8 || record[1] >= bones) {
            return 0;
        }
    }
    return 1;
}

int xgBattlingKeysCheck(const uint8_t* d, int size, int i) {
    if (d == NULL || size < 0x28) {
        return 0;
    }
    /* The offsets in 32 bits, as BL_FILE takes them. The rest in 64: the sums must not wrap back into the data. */
    uint32_t base = rd32(d + 0x1C), table = rd32(d + 8) - base;
    uint64_t end = (uint64_t)size, entry = (uint64_t)table + 4 + 4 * (uint64_t)i;
    if (entry + 4 > end) {
        return 0;
    }
    uint32_t address = rd32(d + entry);
    if (address == 0) { /* no animation: nothing is played */
        return 1;
    }
    uint64_t at = (uint32_t)(address - base);
    if (at + 8 > end) {
        return 0;
    }
    int frames = (int16_t)rd16(d + at), channels = (int16_t)rd16(d + at + 4), tracks = (int16_t)rd16(d + at + 6);
    if (channels < 0 || tracks < 0 || at + 8 + 4 * (uint64_t)(channels + tracks) > end) {
        return 0;
    }
    uint64_t copyEnd = end + 16; /* with the zero bytes xgSandboxCopy adds */
    const uint8_t* record = d + at + 8 + 4 * (size_t)channels;
    for (int k = 0; k < tracks; k++, record += 4) {
        uint64_t key = at + rd16(record + 2);
        for (int frame = 0; frame < frames; frame++) {
            if (key >= copyEnd) {
                return 0;
            }
            int c = key < end ? d[key] : 0;
            key++;
            if (c >= 0xC0) { /* a step of two bytes */
                if (key >= copyEnd) {
                    return 0;
                }
                key++;
            } else if (c >= 0x80) { /* a hold: so many more frames read nothing */
                frame += c & 0x3F;
            }
        }
    }
    return 1;
}

/* ---- world map archives --------------------------------------------------------------------- */

int xgWorldExitLists(const uint8_t* a, int size, uint32_t* text, uint32_t lists[4]) {
    if (size < 0x30) {
        return 0;
    }
    /* In 64 bits: the sums must not wrap back into the data. */
    uint64_t end = (uint64_t)size, locations = rd32(a + 4), bank = rd32(a + 0x1C);
    if (locations + 8 > end || bank + 8 > end) {
        return 0;
    }
    uint64_t groups = locations + rd32(a + locations + 4);
    if (groups + 16 > end) {
        return 0;
    }
    *text = (uint32_t)bank;
    for (int g = 0; g < 4; g++) {
        uint32_t at = (uint32_t)locations + rd32(a + groups + 4 * g); /* in 32 bits: it may lead back */
        lists[g] = at > (uint32_t)size - 16 ? (uint32_t)size : at;
    }
    return 1;
}

/* ---- sound ---------------------------------------------------------------------------------- */

int xgWdsPresets(const uint8_t* d, int size) {
    if (size < 0x30 || memcmp(d, "wds ", 4) != 0) {
        return 0;
    }
    /* In 64 bits: a last index near 2^28 or 2^31 must not wrap the count or its size. */
    uint64_t n = (uint64_t)rd32(d + 0x1C) + 1;
    return 0x30 + n * 16 <= (uint64_t)size ? (int)n : 0;
}

int xgWdsBank(const uint8_t* d, int size) {
    return size >= 0x24 ? (int)rd32(d + 0x20) : -1;
}

int xgSedsEffects(const uint8_t* d, int size, int* bank) {
    if (size < 0x20 || memcmp(d, "seds", 4) != 0) {
        return 0;
    }
    *bank = rd16(d + 0x16);
    int n = rd16(d + 0x12);
    return 0x20 + n * 4 <= size ? n : 0;
}

const char* xgSmdsName(const uint8_t* d, int size, char* out, int n) {
    out[0] = '\0';
    if (size < 0x20 || memcmp(d, "smds", 4) != 0) {
        return out;
    }
    int at = rd16(d + 0x1E);
    int k = 0;
    while (at + k < size && k + 1 < n && d[at + k] >= 0x20 && d[at + k] < 0x7F) {
        out[k] = (char)d[at + k];
        k++;
    }
    out[k] = '\0';
    return out;
}
