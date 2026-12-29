/* The game's picture on the screen, read back and shown again (displayread.h). */
#include "displayread.h"

#include <stdlib.h>
#include <string.h>

#include "gpu.h"
#include "gpu_internal.h"
#include "shaderchain_vk.h"
#include "tvcolor.h"

/* The game's 15-bit pixels, widened as present.frag does it. */
static int readNative(uint32_t* px, int wide, int x, int y, int w, int h) {
    uint16_t* from = malloc((size_t)w * h * sizeof *from);
    if (from == NULL) return 0;
    if (wide) {
        gvkReadWide(from, x, y, w, h);
    } else {
        vramSyncRect((VRect){0, 0, VRAM_W - 1, VRAM_H - 1}); /* all of it, as a save state: a part would count as a hint */
        for (int row = 0; row < h; row++) memcpy(from + (size_t)row * w, &vramShadow[y + row][x], (size_t)w * sizeof *from);
    }
    for (size_t i = 0; i < (size_t)w * h; i++) {
        const uint32_t r = from[i] & 31, g = from[i] >> 5 & 31, b = from[i] >> 10 & 31;
        px[i] = 0xFF000000u | (b << 3 | b >> 2) << 16 | (g << 3 | g >> 2) << 8 | (r << 3 | r >> 2);
    }
    free(from);
    return 1;
}

int displayPictureRead(DisplayPicture* out) {
    memset(out, 0, sizeof *out);
    const GpuDisplay* d = gpuDisplay();
    if (!d->enabled || d->rgb24 || d->w <= 0 || d->h <= 0) return 0;
    const WideView* v = wideCurrentView(); /* what is shown, and from where: presentConstants */
    const int wide = v->wide, x = wide ? v->x : d->x, y = wide ? v->y : d->y, w = wide ? v->w : d->w, h = wide ? v->h : d->h;
    if (!wide && (x + w > VRAM_W || y + h > VRAM_H)) return 0; /* round the edge of the video memory */
    const int scale = gvkHiScale(), n = scale > 0 ? scale : 1;
    uint32_t* px = malloc((size_t)w * n * h * n * sizeof *px);
    const int read = px != NULL && (scale > 0 ? gvkHiRead(wide, px, x * n, y * n, w * n, h * n) : readNative(px, wide, x, y, w, h));
    if (scale > 0) gvkHiReadTrim();
    if (!read) {
        free(px);
        return 0;
    }
    *out = (DisplayPicture){.w = w * n, .h = h * n, .n = n, .left = wide ? v->m : 0, .top = wide ? v->top : 0, .px = px};
    return 1;
}

void displayPlace(int* x, int* y) {
    *x = gpuDisplay()->x;
    *y = gpuDisplay()->y;
}

void displayPictureShow(const DisplayPicture* picture) {
    gvkMenuPicture(picture);
}

int displayPictureMissed(void) {
    return gvkMenuPictureMissed();
}

int displayThirds(void) {
    return !shaderChainUse(0) || (!shaderChainWantsNative() && gvkHiScale() > 0 && gvkHiScale() % 3 == 0);
}

uint32_t displayColor(uint32_t color) {
    float block[TV_COLOR_WORDS], in[3], out[3];
    if (!presentTvColor(block)) return color;
    for (int i = 0; i < 3; i++) in[i] = (float)(color >> (8 * i) & 0xFF) / 255.0f;
    tvColorApply(block, in, out);
    color &= 0xFF000000u;
    for (int i = 0; i < 3; i++) color |= (uint32_t)(out[i] * 255.0f + 0.5f) << (8 * i);
    return color;
}
