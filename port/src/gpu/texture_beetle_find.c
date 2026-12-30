/* Uploads found in VRAM by their names (texture_beetle.c): a save state, or a pack chosen in the middle
 * of play, leaves pictures in VRAM that nobody saw arrive. An upload's name is the CRC-32 of its
 * rectangle, row by row, so every rectangle of a size it can have is tried.
 *
 * A CRC without its first and last inversion is linear: the register after A followed by B is A's moved
 * past B's length, exclusive or B's. The register moves past n zero bytes by a multiplication with x^(8n)
 * modulo the polynomial, four table look-ups. So with each row's registers from its start, a row of w
 * halfwords costs one such move, and with those summed downwards a rectangle of any height one more:
 * 1024 x 512 places of one size take a few milliseconds whatever the size.
 */
#include <stdlib.h>
#include <string.h>
#include "texture_beetle_find.h"
#include "texture.h"

#define POLYNOMIAL 0xEDB88320u /* reflected: bit 31 is x^0 */

typedef struct {
    uint32_t t[4][256];
} Shift; /* the register moved past a number of zero bytes */

static uint32_t multiply(uint32_t a, uint32_t b) {
    uint32_t product = 0;
    for (uint32_t bit = 1u << 31; bit; bit >>= 1) {
        if (a & bit) product ^= b;
        b = b & 1 ? b >> 1 ^ POLYNOMIAL : b >> 1;
    }
    return product;
}

static void shiftMake(Shift* s, size_t bytes) {
    uint32_t factor = 1u << 31, square = 1u << 23; /* x^0, x^8 */
    for (; bytes; bytes >>= 1) {
        if (bytes & 1) factor = multiply(factor, square);
        square = multiply(square, square);
    }
    for (int k = 0; k < 4; ++k) {
        uint32_t* t = s->t[k];
        t[0] = 0;
        for (int v = 1; v < 256; ++v)
            t[v] = v & (v - 1) ? t[v & (v - 1)] ^ t[v & -v] : multiply((uint32_t)v << (8 * k), factor);
    }
}

static inline uint32_t shift(const Shift* s, uint32_t c) {
    return s->t[0][c & 255] ^ s->t[1][c >> 8 & 255] ^ s->t[2][c >> 16 & 255] ^ s->t[3][c >> 24];
}

/* Two and four bytes further (a halfword goes in before it moves). */
static Shift two, four;
static SDL_InitState tables;

static void tablesMake(void) {
    if (!SDL_ShouldInit(&tables)) return;
    shiftMake(&two, 2);
    shiftMake(&four, 4);
    SDL_SetInitialized(&tables, true);
}

uint32_t beetleCrc(const uint16_t* words, size_t count) {
    tablesMake();
    uint32_t c = 0xFFFFFFFFu;
    for (; count >= 2; count -= 2, words += 2) c = shift(&four, c ^ (words[0] | (uint32_t)words[1] << 16));
    if (count) c = shift(&two, c ^ words[0]);
    return ~c;
}

static int bySize(const void* a, const void* b) {
    const BeetleShape *p = a, *q = b;
    if (p->w != q->w) return p->w < q->w ? -1 : 1;
    if (p->h != q->h) return p->h < q->h ? -1 : 1;
    return p->crc < q->crc ? -1 : p->crc > q->crc;
}

#define FILTER 65536 /* bits: most places are told apart by their low halfword */

int beetleFind(const uint16_t* vram, const BeetleShape* shapes, int count, int step, BeetlePlace* out, int cap,
               SDL_AtomicInt* stop) {
    if (count < 1 || cap < 1) return 0;
    enum { ROW = VRAM_W + 1 };
    BeetleShape* order = malloc((size_t)count * sizeof(*order));
    uint32_t* target = malloc((size_t)count * sizeof(*target));
    int* times = malloc((size_t)count * sizeof(*times));
    uint32_t* rows = malloc((size_t)ROW * VRAM_H * sizeof(*rows));          /* each row's register before column x */
    uint32_t* down = malloc((size_t)VRAM_W * (VRAM_H + 1) * sizeof(*down)); /* the rectangles from row 0 to above y */
    uint8_t* filter = malloc(FILTER / 8);
    Shift* across = malloc(2 * sizeof(*across));
    int found = -1;
    if (!order || !target || !times || !rows || !down || !filter || !across) goto done;
    memcpy(order, shapes, (size_t)count * sizeof(*order));
    qsort(order, (size_t)count, sizeof(*order), bySize);
    tablesMake();
    for (int y = 0; y < VRAM_H; ++y) {
        uint32_t c = 0, *row = rows + (size_t)y * ROW;
        for (int x = 0; x < VRAM_W; ++x) {
            row[x] = c;
            c = shift(&two, c ^ vram[(size_t)y * VRAM_W + x]);
        }
        row[VRAM_W] = c;
    }
    memset(down, 0, VRAM_W * sizeof(*down));
    int n = 0;
    Shift* whole = across + 1;
    for (int i = 0; i < count;) {
        int w = order[i].w, end = i;
        while (end < count && order[end].w == w) ++end;
        if (w < 1 || w > VRAM_W) {
            i = end;
            continue;
        }
        shiftMake(across, (size_t)w * 2);
        for (int y = 0; y < VRAM_H; ++y) {
            const uint32_t* row = rows + (size_t)y * ROW;
            const uint32_t* above = down + (size_t)y * VRAM_W;
            uint32_t* here = down + (size_t)(y + 1) * VRAM_W;
            for (int x = 0; x + w <= VRAM_W; x += step) here[x] = shift(across, above[x] ^ row[x]) ^ row[x + w];
        }
        while (i < end) {
            int h = order[i].h, from = i;
            while (i < end && order[i].h == h) ++i;
            if (stop && SDL_GetAtomicInt(stop)) goto done;
            if (h < 1 || h > VRAM_H) continue;
            /* what the first and last inversion make of a name of this length */
            shiftMake(whole, (size_t)w * h * 2);
            uint32_t inverted = ~shift(whole, 0xFFFFFFFFu);
            memset(filter, 0, FILTER / 8);
            for (int k = from; k < i; ++k) {
                target[k] = order[k].crc ^ inverted;
                times[k] = 0;
                filter[(target[k] & (FILTER - 1)) >> 3] |= (uint8_t)(1u << (target[k] & 7));
            }
            int first = n;
            for (int y = 0; y + h <= VRAM_H; ++y) {
                const uint32_t *above = down + (size_t)y * VRAM_W, *here = down + (size_t)(y + h) * VRAM_W;
                for (int x = 0; x + w <= VRAM_W; x += step) {
                    uint32_t c = here[x] ^ shift(whole, above[x]);
                    if (!(filter[(c & (FILTER - 1)) >> 3] >> (c & 7) & 1)) continue;
                    for (int k = from; k < i; ++k) {
                        if (target[k] != c || (k > from && target[k - 1] == c)) continue;
                        if (++times[k] > BEETLE_FIND_SAME || n >= cap) continue;
                        out[n++] = (BeetlePlace){order[k].crc, x, y, w, h};
                    }
                }
            }
            int kept = first;
            for (int p = first; p < n; ++p) {
                int plain = 0;
                for (int k = from; k < i; ++k) plain |= times[k] > BEETLE_FIND_SAME && order[k].crc == out[p].crc;
                if (!plain) out[kept++] = out[p];
            }
            n = kept;
        }
    }
    found = n;
done:
    free(order);
    free(target);
    free(times);
    free(rows);
    free(down);
    free(filter);
    free(across);
    return found;
}
