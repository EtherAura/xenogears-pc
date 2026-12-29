/* The game's window without its letters (secondtext_ground.h). */
#include "secondtext_ground.h"

#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "main/dialog.h"

enum { VRAM_WIDTH = 1024, VRAM_HEIGHT = 512, GLYPH_ROWS = 13 };

void secondGroundLetters(const void* window, const uint16_t* vram, int x, int y, int w, int h, uint8_t* mask) {
    const DialogWindow18* d = window;
    if (d == NULL || d->m28_perLineBuffer == NULL || d->mC_height <= 0 || d->m16_firstLine < 0) return;
    for (int i = 0; i < d->mC_height; i++) { /* as updateAndRenderTextForDialogWindow */
        const DialogWindow18Line* l = d->m28_perLineBuffer + (d->m16_firstLine + i) % d->mC_height;
        const int clut = ((l->m5E_clut >> 6) % VRAM_HEIGHT) * VRAM_WIDTH + (l->m5E_clut & 0x3F) * 16;
        const int top = d->m6_y + d->m14_lineHeight * i - y, left = d->m4_x - x;
        for (int row = 0; row < GLYPH_ROWS; row++) {
            if (top + row < 0 || top + row >= h) continue;
            const uint16_t* texels = vram + ((l->m50_rect.y + row) & (VRAM_HEIGHT - 1)) * VRAM_WIDTH;
            for (int at = 0; at < l->m58_widthDiv4 * 4; at++) {
                if (left + at < 0 || left + at >= w) continue;
                const int texel = texels[(l->m50_rect.x + at / 4) & (VRAM_WIDTH - 1)] >> (at % 4 * 4) & 15;
                if (vram[clut + texel] != 0) mask[(top + row) * w + left + at] = 1;
            }
        }
    }
}

void secondGroundBox(int left, int top, int right, int bottom, int w, int h, uint8_t* mask) {
    if (left < 0) left = 0;
    if (right > w) right = w;
    for (int y = top < 0 ? 0 : top; y < bottom && y < h && left < right; y++) memset(mask + y * w + left, 1, (size_t)(right - left));
}

/* The neighbours of a pixel: at most eight, their places in the grid. */
static int around(int at, int w, int h, int out[8]) {
    const int x = at % w, y = at / w;
    int n = 0;
    for (int dy = -1; dy <= 1; dy++) {
        for (int dx = -1; dx <= 1; dx++) {
            if ((dx || dy) && x + dx >= 0 && x + dx < w && y + dy >= 0 && y + dy < h) out[n++] = at + dy * w + dx;
        }
    }
    return n;
}

void secondGroundWiden(uint8_t* mask, int w, int h) {
    int near[8];
    for (int at = 0; at < w * h; at++) {
        if (mask[at] != 1) continue;
        for (int k = around(at, w, h, near); k-- > 0;) {
            if (mask[near[k]] == 0) mask[near[k]] = 2; /* not to be widened itself */
        }
    }
    for (int at = 0; at < w * h; at++) mask[at] = mask[at] != 0;
}

int secondGroundFill(uint32_t* px, const uint8_t* mask, int w, int h) {
    const int count = w * h;
    int *list = malloc((size_t)count * sizeof *list), left = 0;
    uint8_t* open = malloc((size_t)count); /* 1: still without a colour, 2: got one in this round */
    if (list == NULL || open == NULL) {
        free(list);
        free(open);
        return 0;
    }
    for (int at = 0; at < count; at++) {
        open[at] = mask[at] != 0;
        if (open[at]) list[left++] = at;
    }
    int ok = left < count;
    while (ok && left > 0) {
        int kept = 0;
        for (int k = 0; k < left; k++) {
            const int at = list[k];
            int near[8], n = 0;
            unsigned sum[3] = {0, 0, 0};
            for (int j = around(at, w, h, near); j-- > 0;) {
                if (open[near[j]]) continue;
                for (int part = 0; part < 3; part++) sum[part] += px[near[j]] >> (8 * part) & 0xFF;
                n++;
            }
            if (n == 0) {
                list[kept++] = at;
                continue;
            }
            px[at] = 0xFF000000u | (sum[2] + n / 2) / n << 16 | (sum[1] + n / 2) / n << 8 | (sum[0] + n / 2) / n;
            open[at] = 2;
        }
        for (int at = 0; at < count; at++) open[at] = open[at] == 1;
        left = kept;
    }
    free(list);
    free(open);
    return ok;
}

/* ---- the whole of it ---- */

void secondGroundSize(const SecondWindow* window, int* width, int* height) {
    int right = window->right;
    for (int k = 0; k < SECOND_MARKS; k++) {
        if (window->mark[k].right + 1 > right && window->mark[k].bottom > window->mark[k].top) right = window->mark[k].right + 1;
    }
    *width = right - window->left;
    *height = window->bottom - window->top;
}

int secondGroundMake(const SecondWindow* window, const uint16_t* vram, uint32_t* px, uint8_t* mask, int width, int height) {
    const int inside = window->right - window->left;
    if (inside <= 0 || inside > width || height <= 0) return 0;
    uint32_t* ground = malloc((size_t)inside * height * sizeof *ground);
    uint8_t* letters = calloc((size_t)inside, height);
    int ok = ground != NULL && letters != NULL;
    if (ok) {
        for (int y = 0; y < height; y++) memcpy(ground + y * inside, px + y * width, (size_t)inside * sizeof *px);
        secondGroundLetters(window->text, vram, window->left - window->moved, window->top, inside, height, letters);
        for (int k = 0; k < SECOND_MARKS; k++) {
            secondGroundBox(window->mark[k].left - window->left, window->mark[k].top - window->top,
                            window->mark[k].right - window->left, window->mark[k].bottom - window->top, inside, height, letters);
        }
        secondGroundWiden(letters, inside, height);
        ok = secondGroundFill(ground, letters, inside, height);
    }
    memset(mask, 0, (size_t)width * height);
    for (int y = 0; ok && y < height; y++) {
        memcpy(px + y * width, ground + y * inside, (size_t)inside * sizeof *px);
        memcpy(mask + y * width, letters + y * inside, (size_t)inside);
    }
    free(ground);
    free(letters);
    /* A sign on the frame: the frame's side is the same from row to row, so from the pixels above and below it. The
     * game's sign is a triangle that points down: what stands beside its point is not covered, and stays. */
    for (int k = 0; ok && k < SECOND_MARKS; k++) {
        const int top = window->mark[k].top - 1 - window->top, last = window->mark[k].bottom + 1 - window->top;
        const int triangle = window->mark[k].right - window->mark[k].left == 12 && last - top == 8 + 2;
        if (window->mark[k].bottom <= window->mark[k].top || top < 1 || last >= height) continue;
        for (int x = inside; x < window->mark[k].right + 1 - window->left && x < width; x++) {
            if (x < window->mark[k].left - 1 - window->left) continue;
            const int side = abs(x + window->left - (window->mark[k].left + 5)); /* from the column with its point */
            const int bottom = triangle && side > 0 ? top + 1 + 7 - side + 1 : last;
            const uint32_t above = px[(top - 1) * width + x], below = px[bottom * width + x];
            if (above >> 24 == 0 || below >> 24 == 0) continue; /* past the picture's edge */
            for (int y = top; y < bottom; y++) {
                const unsigned down = (unsigned)(y - top + 1), all = (unsigned)(bottom - top + 1);
                uint32_t c = 0xFF000000u;
                for (int part = 0; part < 24; part += 8) {
                    c |= ((above >> part & 0xFF) * (all - down) + (below >> part & 0xFF) * down + all / 2) / all << part;
                }
                px[y * width + x] = c;
                mask[y * width + x] = 1;
            }
        }
    }
    return ok;
}

void secondGroundHand(const SecondWindow* window, const uint16_t* vram, uint32_t* px) {
    const uint16_t* clut = vram + (window->hand.clut[1] & (VRAM_HEIGHT - 1)) * VRAM_WIDTH + (window->hand.clut[0] & 0x3F0);
    for (int i = 0; i < window->hand.w * window->hand.h; i++) {
        const int x = window->hand.page[0] + i % window->hand.w, y = window->hand.page[1] + i / window->hand.w;
        const uint16_t texels = vram[(y & (VRAM_HEIGHT - 1)) * VRAM_WIDTH + (x / 4 & (VRAM_WIDTH - 1))];
        const uint32_t c = clut[texels >> (x % 4 * 4) & 15], r = c & 31, g = c >> 5 & 31, b = c >> 10 & 31;
        px[i] = c == 0 ? 0 : 0xFF000000u | (b << 3 | b >> 2) << 16 | (g << 3 | g >> 2) << 8 | (r << 3 | r >> 2);
    }
}

/* ---- the screen's picture ---- */

void secondGroundTake(const DisplayPicture* p, int x, int y, int w, int h, uint32_t* px) {
    const int n = p->n;
    const unsigned count = (unsigned)(n * n);
    for (int at = 0; at < w * h; at++) {
        const int left = (x + p->left + at % w) * n, top = (y + p->top + at / w) * n;
        unsigned sum[3] = {0, 0, 0};
        px[at] = 0;
        if (left < 0 || top < 0 || left + n > p->w || top + n > p->h) continue;
        for (int i = 0; i < n * n; i++) {
            const uint32_t c = p->px[(size_t)(top + i / n) * p->w + left + i % n];
            for (int part = 0; part < 3; part++) sum[part] += c >> (8 * part) & 0xFF;
        }
        px[at] = 0xFF000000u;
        for (int part = 0; part < 3; part++) px[at] |= (sum[part] + count / 2) / count << (8 * part);
    }
}

/* A line drawn there, or a picture's edge: no two shades of one ground. */
static int apart(uint32_t a, uint32_t b) {
    for (int part = 0; part < 24; part += 8) {
        const int by = (int)(a >> part & 0xFF) - (int)(b >> part & 0xFF);
        if (by > 32 || by < -32) return 1;
    }
    return 0;
}

void secondGroundPut(const DisplayPicture* p, int x, int y, int w, int h, const uint32_t* px, const uint8_t* mask) {
    const int n = p->n, whole = 2 * n;
    for (int at = 0; at < w * h; at++) {
        const int col = at % w, row = at / w, left = (x + p->left + col) * n, top = (y + p->top + row) * n;
        if (!mask[at] || px[at] >> 24 == 0 || left < 0 || top < 0 || left + n > p->w || top + n > p->h) continue;
        for (int i = 0; i < n * n; i++) {
            /* Between this pixel's middle and its neighbours', in halves of the picture's pixels. */
            const int dx = 2 * (i % n) + 1 - n, dy = 2 * (i / n) + 1 - n, by = dx < 0 ? -dx : dx, down = dy < 0 ? -dy : dy;
            const int col2 = col + (dx > 0) - (dx < 0), row2 = row + (dy > 0) - (dy < 0);
            uint32_t near[4], c = 0xFF000000u;
            const int weight[4] = {(whole - by) * (whole - down), by * (whole - down), (whole - by) * down, by * down};
            for (int k = 0; k < 4; k++) {
                const int cx = k & 1 ? col2 : col, cy = k & 2 ? row2 : row;
                near[k] = cx >= 0 && cx < w && cy >= 0 && cy < h ? px[cy * w + cx] : 0;
                if (near[k] >> 24 == 0 || apart(near[k], px[at])) near[k] = px[at];
            }
            for (int part = 0; part < 24; part += 8) {
                int sum = whole * whole / 2;
                for (int k = 0; k < 4; k++) sum += (int)(near[k] >> part & 0xFF) * weight[k];
                c |= (uint32_t)(sum / (whole * whole)) << part;
            }
            p->px[(size_t)(top + i / n) * p->w + left + i % n] = c;
        }
    }
}

void secondGroundDraw(const DisplayPicture* p, int left, int top, int step, const uint32_t* from, int stride, int w, int h,
                      int boxLeft, int boxTop, int boxRight, int boxBottom) {
    int x0 = (boxLeft + p->left) * p->n, y0 = (boxTop + p->top) * p->n, x1 = (boxRight + p->left) * p->n,
        y1 = (boxBottom + p->top) * p->n;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > p->w) x1 = p->w;
    if (y1 > p->h) y1 = p->h;
    if (x0 < left) x0 = left;
    if (y0 < top) y0 = top;
    if (x1 > left + w * step) x1 = left + w * step;
    if (y1 > top + h * step) y1 = top + h * step;
    for (int y = y0; y < y1; y++) {
        const uint32_t* row = from + (size_t)((y - top) / step) * stride;
        for (int x = x0; x < x1; x++) {
            const uint32_t c = row[(x - left) / step];
            if (c >> 24) p->px[(size_t)y * p->w + x] = c;
        }
    }
}
