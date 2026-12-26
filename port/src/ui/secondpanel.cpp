// The second window uses the menu's source pictures, independent of its atlas.
#include "secondpanel.h"

#include <SDL3/SDL.h>
#include <algorithm>
#include <stdio.h>
#include <stdlib.h>

#include "assets.h"
#include "l10n.h"

namespace {

constexpr int W = SECOND_PANEL_WIDTH, H = SECOND_PANEL_HEIGHT;
constexpr uint32_t dark = 0xff101010;

struct Panel {
    uint32_t* rgba;
    int scale;

    void pixel(int x, int y, uint32_t color) {
        if (!color || x < 0 || x >= W || y < 0 || y >= H) return;
        uint32_t* start = rgba + (y * W * scale + x) * scale;
        for (int i = 0; i < scale; i++) {
            std::fill_n(start + i * W * scale, scale, color);
        }
    }
};

// Read one UTF-8 letter the same way for measuring and drawing. A disc
// code may be known even when this particular font lacks its picture.
int nextGlyph(const char** text, uint8_t pixels[13][14]) {
    uint32_t c = SDL_StepUTF8(text, nullptr);
    int advance, code = assets::fontCode(c);
    if (code >= 0 && assets::fontGlyph(code, pixels, &advance)) return advance;
    code = assets::fallbackFontCode(c);
    return code >= 0 && assets::fontGlyph(code, pixels, &advance) ? advance : 0;
}

int textWidth(const char* text) {
    uint8_t pixels[13][14];
    int width = 0;
    while (*text) width += nextGlyph(&text, pixels);
    return width;
}

void line(Panel& panel, int x, int y, const char* text) {
    uint16_t body, outline;
    assets::fontColors(&body, &outline);
    const uint32_t colors[] = {0, assets::rgba(body, false), assets::rgba(outline, false)};
    while (*text) {
        uint8_t pixels[13][14];
        int advance = nextGlyph(&text, pixels);
        if (!advance) continue;
        for (int r = 0; r < 13; r++) {
            for (int c = 0; c < 14; c++) panel.pixel(x + c - 1, y + r, colors[pixels[r][c]]);
        }
        x += advance;
    }
}

void frame(Panel& panel) {
    // As in skin::init and draw380: the bottom left corner mirrored four
    // ways, and each edge in two halves, each stretching a seven-pixel strip.
    assets::Image im = assets::vramImage(0, 448, 0, 272, 508, 0, 132, 48, 16, true);
    if (!im.rgba) return;
    auto put = [&](int x, int y, int u, int v) {
        uint32_t color = im.rgba[v * im.w + u];
        if (color >> 24 == 128) { // half-transparent over the dark background
            color = 0xff000000 | (((color & 0xfefefe) >> 1) + ((dark & 0xfefefe) >> 1));
        }
        panel.pixel(x, y, color);
    };
    constexpr int halfW = W / 2 - 16, halfH = H / 2 - 16;
    for (int i = 0; i < 16; i++) {
        for (int j = 0; j < 16; j++) {
            put(j, H - 1 - i, 32 + j, 15 - i);
            put(W - 1 - j, H - 1 - i, 32 + j, 15 - i);
            put(j, i, 32 + j, 15 - i);
            put(W - 1 - j, i, 32 + j, 15 - i);
        }
        for (int x = 16; x < W - 16; x++) {
            int u = (x - 16) % halfW * 7 / halfW;
            put(x, i, u, i);
            put(x, H - 16 + i, 8 + u, i);
        }
        for (int y = 16; y < H - 16; y++) {
            int v = (y - 16) % halfH * 7 / halfH;
            put(i, y, 16 + i, v);
            put(W - 16 + i, y, 16 + i, 8 + v);
        }
    }
    free(im.rgba);
}

} // namespace

void secondPanelLoad(void) {
    assets::load();
}

int secondPanelReady(void) {
    return assets::loaded();
}

void secondPanelDraw(uint32_t* rgba, int scale, const SecondPanelValues* values) {
    std::fill_n(rgba, W * H * scale * scale, dark);
    if (!secondPanelReady()) return;
    Panel panel{rgba, scale};
    frame(panel);
    if (!values) return;

    char text[256];
    snprintf(text, sizeof text, tr("Play time %u:%02u:%02u"), values->hours, values->minutes, values->seconds);
    line(panel, (W - textWidth(text)) / 2, H / 2 - 19, text);
    snprintf(text, sizeof text, tr("Money %d G"), values->money);
    line(panel, (W - textWidth(text)) / 2, H / 2 + 6, text);
}
