// The settings menu's look (skin.h): the game's menu windows, cursors, font
// and colours over ImGui.

#include "skin.h"

#include <algorithm>
#include <string>
#include <vector>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assets.h"
#include "imgui_internal.h"
#include "l10n.h"

extern "C" {
#include "cd/cd.h"
#include "gpu/gpu.h"
#include "gpu/menu_art.h"
#include "pc_wide.h"
#include "system/settings.h"
#include "system/pad.h"
}
#include "gpu/shaders/prompt.glsl"

namespace skin {

// The game colours its menu text by texture modulation (0x80 = the
// texture's own colour) of the white letters and their navy outline
// (fontPalettes): the stat digits (setStatDigitsColor) 0x40,0x40,0x40 for an
// unchanged value, 0x80,0x40,0x40 for a rising one; the card screen's
// progress bar (updateMemoryCardProgressBox) 0xA0,0xA0,0 while it runs and
// 0,0xA0,0 when done (ImGui's tint stops at 0x80: 0xA0 is shown as 0x80).
// Lighter grey (~#B4B4B4) than the game's raw 0x40 stat digits so hints,
// group headings, and steppers stay legible over the #686868 translucent windows.
const ImVec4 textHint(0.71f, 0.71f, 0.71f, 1.0f);
const ImVec4 textWarning(1.0f, 1.0f, 0.0f, 1.0f);
const ImVec4 textError(1.0f, 0.5f, 0.5f, 1.0f);
const ImVec4 textGood(0.0f, 1.0f, 0.0f, 1.0f);
// An entry the game shows as unavailable (the main menu while a sub-menu is
// up, drawMainMenu; an item that cannot be used, setMenuPolyShadeMode 1): its
// letters modulated by 0x20 and added to what is behind (abr 1, B + F/4).
// ImGui blends by alpha only: F/4 + 3B/4 is the same over black and stays
// within B/4 of it over the menu's dark windows.
const ImVec4 textDimmed(1.0f, 1.0f, 1.0f, 0.25f);

namespace {

#define LINE 13 // the game's text image is 13 rows: 11 of glyph and the outline
// Dark windows' inside: the game's own half-clear blend with a grey half as
// light (0x30 for 0x68), so it stays a Xenogears window and the picture still
// shows through, while the light letters (and the dimmed ones) stand out more.
#define DARK_FILL IM_COL32(0x30, 0x30, 0x30, 128)

struct Sprite {
    bool tried;
    ImFontAtlasRectId rect;
    int w, h, ox, oy;
};

// A window that opens as the game's message box does (frameWindow).
struct Opening {
    ImGuiID id;
    unsigned start, seen; // frames
};
// A window's draw list cut where its frame ends: its contents not shown yet.
struct Hidden {
    ImDrawList* list;
};
void contentsMark(const ImDrawList*, const ImDrawCmd*) {}

struct State {
    bool tried, native;
    ImVector<Opening> openings;
    ImVector<Hidden> hidden;
    float unit = 1.0f; // ImGui units per game pixel (the menu works in window pixels)
    float rowAvail = 0.0f; // full right-column width for the current settings row (0 outside a row)
    float (*rowFit)(float need, bool steady) = nullptr; // room for a combo/slider wider than column 1 (setRowFit)
    bool rowChanged = false; // the current settings row differs from its default (setRowChanged)
    ImGuiID comboCursor = 0; // the open list's highlighted ID, or 0 for its selected entry
    ImGuiID comboHover = 0; // a row or button under the mouse, for the next frame
    bool comboHoverButton = false;
    bool comboItemHighlighted = false;
    bool rowTap = false; // touch-only label tap forwarded to column 1 on this row
    ImGuiID touchSliderId = 0, touchSliderRestoreId = 0;
    bool touchSliderIsFloat = false;
    int touchSliderInt = 0;
    float touchSliderFloat = 0.0f;
    RowWords* words = nullptr; // the row is read, not drawn (readRow)
    int fontScale = FONT_SCALE_DEFAULT; // menu_font_scale applied in setUnit
    int cel = 0, controlScale = 1;
    uint64_t hudGeneration = 0, glyphGeneration = 0;
    bool smooth = false;
    Sprite sprites[0x200];
    Sprite buttons[4]; // SPRITE_CROSS...
    ImFontAtlasRectId frameRect = ImFontAtlasRectId_Invalid; // the window frame's 48 x 16 pieces
    ImFontAtlas* checkAtlas = nullptr;
    ImFontAtlasRectId checkRects[4] = {ImFontAtlasRectId_Invalid, ImFontAtlasRectId_Invalid,
                                       ImFontAtlasRectId_Invalid, ImFontAtlasRectId_Invalid}; // [checked*2 + hot]
    unsigned frames;
    uint32_t textBody[2], textOutline[2];
    ImFont* optionFont = nullptr;
    ImFont* dialogueFont = nullptr; // the game's font in its own colours (caption)
};

State st;

ImFontAtlas* atlas() {
    return ImGui::GetIO().Fonts;
}

// A picture into ImGui's texture (the font atlas: RGBA, kept when it grows).
ImFontAtlasRectId addPicture(const uint32_t* rgba, int w, int h) {
    ImFontAtlasRect r;
    ImFontAtlasRectId id = atlas()->AddCustomRect(w, h, &r);
    ImTextureData* tex = atlas()->TexData;
    if (id == ImFontAtlasRectId_Invalid || tex == nullptr || tex->Format != ImTextureFormat_RGBA32) {
        return ImFontAtlasRectId_Invalid;
    }
    for (int y = 0; y < h; y++) {
        memcpy(tex->GetPixelsAt(r.x, r.y + y), rgba + y * w, (size_t)w * 4);
    }
    return id;
}

// ---- the game's font as an ImGui font --------------------------------------------------

// Its glyphs drawn at a number of pixels per game pixel: the size asked for in
// pixels over the game's 13-row line. A whole number but for the menu's
// percentages (scalePercent, fontScalePercent: 85 by default): then every game
// pixel is that many window pixels wide, the window pixel where two meet
// covered by each by its share (fontLoadGlyph), so no letter has some of its
// game pixels a window pixel wider than others.
float glyphScale(ImFontConfig* src, ImFontBaked* baked, float* density) {
    *density = src->RasterizerDensity * baked->RasterizerDensity;
    float k = baked->Size * *density / LINE;
    if (fabsf(k - roundf(k)) < 0.01f) k = roundf(k);
    return k < 1 ? 1 : k;
}

constexpr unsigned FALLBACK_FONT = 2;

bool fontContains(ImFontAtlas*, ImFontConfig* src, ImWchar c) {
    if (src->FontLoaderFlags & FALLBACK_FONT) return assets::fallbackFontCode(c) >= 0;
    return (c >= 0xe000 && c < 0xe000 + PAD_GLYPH_COUNT) || assets::fontCode(c) >= 0;
}

bool fontBakedInit(ImFontAtlas*, ImFontConfig* src, ImFontBaked* baked, void*) {
    if (!src->MergeMode) {
        baked->Ascent = baked->Size;
        baked->Descent = 0.0f;
    }
    return true;
}

// The two call sites order the face buttons differently. Here they use
// the disc's canonical picture order (assets.h), even on a modified disc.
assets::Image face(int picture, int cel) {
    return assets::vramImage(1, 448, 0, 0, 511, assets::facePictureU(picture), 120, 12, 12, false, cel);
}

// The port draws its own checkboxes, navigation arrows and non-PS buttons.
// Use the HUD's Scale2x corner rule for these small icons only. Disc art
// and missing letters retain their native pixels unless a pack matches.
std::vector<uint32_t> upscaleControl(const uint32_t* src, int w, int h, int scale) {
    std::vector<uint32_t> pixels(src, src + w * h);
    for (int s = 1; s < scale; s *= 2, w *= 2, h *= 2) {
        std::vector<uint32_t> next(w * h * 4);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const uint32_t c = pixels[y * w + x];
                const uint32_t t = y ? pixels[(y - 1) * w + x] : c;
                const uint32_t b = y + 1 < h ? pixels[(y + 1) * w + x] : c;
                const uint32_t l = x ? pixels[y * w + x - 1] : c;
                const uint32_t r = x + 1 < w ? pixels[y * w + x + 1] : c;
                const bool corner = t != b && l != r;
                uint32_t* dst = next.data() + 4 * w * y + 2 * x;
                dst[0] = corner && l == t ? l : c;
                dst[1] = corner && r == t ? r : c;
                dst[2 * w] = corner && l == b ? l : c;
                dst[2 * w + 1] = corner && r == b ? r : c;
            }
        }
        pixels.swap(next);
    }
    return pixels;
}

bool fontLoadGlyph(ImFontAtlas* atlas, ImFontConfig* src, ImFontBaked* baked, void*, ImWchar c, ImFontGlyph* out,
                   float* outAdvance) {
    uint8_t px[13][14];
    uint8_t indices[13 * 14];
    int advance = 8;
    bool fallback = (src->FontLoaderFlags & FALLBACK_FONT) != 0;
    int code = fallback ? assets::fallbackFontCode(c) : assets::fontCode(c);
    bool button = !fallback && c >= 0xe000 && c < 0xe000 + PAD_GLYPH_COUNT;
    bool enhanced = st.glyphGeneration && !fallback && !button;
    if (button) advance = 14;
    else if (code < 0 || !assets::fontGlyph(code, px, &advance, enhanced ? indices : nullptr)) return false;
    float density;
    float k = glyphScale(src, baked, &density);
    // Whole pixels from one letter to the next (at a fraction of a pixel per game pixel too), so each
    // starts on a pixel where its picture begins and the gaps between letters are alike.
    float advancePixels = roundf(advance * k);
    if (outAdvance != nullptr) {
        *outAdvance = advancePixels / density;
        return true;
    }
    out->Codepoint = c;
    out->Colored = button;
    out->AdvanceX = advancePixels / density;
    bool visible = button;
    for (int y = 0; !visible && y < 13; y++) {
        for (int x = 0; x < 14; x++) {
            visible |= px[y][x] != 0;
        }
    }
    if (!visible) {
        return true;
    }
    int w = (int)ceilf(14 * k - 0.01f), h = (int)ceilf(13 * k - 0.01f);
    ImFontAtlasRectId id = ImFontAtlasPackAddRect(atlas, w, h);
    if (id == ImFontAtlasRectId_Invalid) {
        return false;
    }
    ImTextureRect* r = ImFontAtlasPackGetRect(atlas, id);
    ImVector<uint32_t> pixels;
    pixels.resize(w * h);
    const int palette = src->FontLoaderFlags & 1;
    // The pack supplies shape only. Keep the two game palettes, pen,
    // line height and hit boxes identical at every menu scale.
    assets::Image icon;
    const uint8_t* art = nullptr;
    int scale = 1;
    int glyph = c - 0xe000;
    if (button && glyph < 4) {
        static const int picture[] = {0, 3, 2, 1}; // circle, cross, triangle, square
        icon = face(picture[glyph], st.cel);
        scale = icon.scale;
    } else if (enhanced) {
        uint64_t key = textureGlyphKey(indices, advance, 13, 4);
        if (!texturePackGlyph(key, advance, 13, 4, &art, &scale))
            textureHDGlyph(key, advance, 13, 4, &art, &scale);
    }
    auto source = [&](int ty, int tx) -> uint32_t {
        if (button) {
            if (tx >= 12 * scale || ty >= 12 * scale) return 0;
            if (glyph < 4) return icon.rgba ? icon.rgba[ty * 12 * scale + tx] : 0;
            return assets::rgba(promptTexel(glyph, tx, ty), false);
        }
        uint8_t v = art ? (tx < advance * scale ? art[ty * advance * scale + tx] : 0) : px[ty][tx];
        if (fallback) return v == 1 ? IM_COL32_WHITE : 0;
        return (v & 1) ? st.textBody[palette] : v == 2 ? st.textOutline[palette] : 0;
    };
    std::vector<uint32_t> control;
    bool arrow = c == '<' || c == '>' || c == 0x2039 || c == 0x203a || (c >= 0x2190 && c <= 0x2193);
    if (st.controlScale > 1 && !art && ((button && glyph >= 4) || arrow)) {
        uint32_t native[13 * 14];
        for (int y = 0; y < 13; ++y)
            for (int x = 0; x < 14; ++x) native[y * 14 + x] = source(y, x);
        scale = st.controlScale;
        control = upscaleControl(native, 14, 13, scale);
    }
    auto texel = [&](int ty, int tx) {
        return control.empty() ? source(ty, tx) : control[ty * 14 * scale + tx];
    };
    k /= scale;
    if (k == roundf(k) || (art && !st.smooth)) {
        float center = scale > 1 ? 0.5f : 0;
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) {
                pixels[y * w + x] = texel(std::min(13 * scale - 1, (int)((y + center) / k)),
                                          std::min(14 * scale - 1, (int)((x + center) / k)));
            }
        }
    } else {
        // Coverage-weighted sampling, including downsampling an 8x
        // replacement to a fractional menu size (at most nine taps).
        struct Span {
            int n, at[9];
            float part[9];
        };
        auto spans = [k](int p, int texels) {
            Span s{};
            float a = p / k, b = (p + 1) / k;
            for (int t = (int)a; t < texels && t < b && s.n < IM_COUNTOF(s.at); t++) {
                float part = (fminf(b, (float)(t + 1)) - fmaxf(a, (float)t)) * k;
                if (part <= 0.0f) continue;
                s.at[s.n] = t;
                s.part[s.n++] = part;
            }
            return s;
        };
        std::vector<Span> across(w);
        for (int x = 0; x < w; x++) across[x] = spans(x, 14 * scale);
        for (int y = 0; y < h; y++) {
            Span down = spans(y, 13 * scale);
            for (int x = 0; x < w; x++) {
                float sum[4] = {};
                for (int i = 0; i < down.n; i++) {
                    for (int j = 0; j < across[x].n; j++) {
                        uint32_t c = texel(down.at[i], across[x].at[j]);
                        float a = (float)((c >> IM_COL32_A_SHIFT) & 0xFF) * down.part[i] * across[x].part[j];
                        sum[0] += (float)((c >> IM_COL32_R_SHIFT) & 0xFF) * a;
                        sum[1] += (float)((c >> IM_COL32_G_SHIFT) & 0xFF) * a;
                        sum[2] += (float)((c >> IM_COL32_B_SHIFT) & 0xFF) * a;
                        sum[3] += a;
                    }
                }
                if (sum[3] <= 0.0f) {
                    pixels[y * w + x] = 0;
                    continue;
                }
                auto channel = [](float v) { return (ImU32)std::min(255.0f, roundf(v)); };
                pixels[y * w + x] = IM_COL32(channel(sum[0] / sum[3]), channel(sum[1] / sum[3]),
                                             channel(sum[2] / sum[3]), channel(sum[3]));
            }
        }
    }
    free(icon.rgba);
    // The picture starts at the pen (its first column is the outline).
    out->X0 = 0.0f;
    out->Y0 = 0.0f;
    out->X1 = w / density;
    out->Y1 = h / density;
    out->Visible = true;
    out->PackId = id;
    ImFontAtlasBakedSetFontGlyphBitmap(atlas, baked, src, out, r, (const unsigned char*)pixels.Data,
                                       ImTextureFormat_RGBA32, w * 4);
    return true;
}

const ImFontLoader* fontLoader() {
    static ImFontLoader loader;
    loader.Name = "xenogears";
    loader.FontSrcContainsGlyph = fontContains;
    loader.FontBakedInit = fontBakedInit;
    loader.FontBakedLoadGlyph = fontLoadGlyph;
    return &loader;
}

uint16_t optionColor(uint16_t c) {
    // OP_SETUP_MULTICHOICE shades only the chosen line's text sprites.
    // PS1 texture modulation uses 0x80 as unity and clamps to five bits.
    int r = (c & 31) * 0xEF >> 7;
    int g = ((c >> 5) & 31) * 0x1E >> 7;
    int b = ((c >> 10) & 31) * 0xF0 >> 7;
    return (c & 0x8000) | (r > 31 ? 31 : r) | (g > 31 ? 31 : g) << 5 | (b > 31 ? 31 : b) << 10;
}

const Sprite* getSprite(int id) {
    bool button = id >= SPRITE_CROSS && id <= SPRITE_SQUARE;
    if (!st.native || (!button && (id < 0 || id >= (int)IM_COUNTOF(st.sprites)))) return nullptr;
    Sprite& s = button ? st.buttons[id - SPRITE_CROSS] : st.sprites[id];
    if (!s.tried) {
        s.tried = true;
        s.rect = ImFontAtlasRectId_Invalid;
        static const int picture[] = {3, 0, 2, 1}; // cross, circle, triangle, square
        assets::Image im = button ? face(picture[id - SPRITE_CROSS], st.cel) : assets::sprite(id, false, st.cel);
        if (im.rgba) {
            s.rect = addPicture(im.rgba, im.w * im.scale, im.h * im.scale);
            s.w = im.w;
            s.h = im.h;
            s.ox = im.ox;
            s.oy = im.oy;
            free(im.rgba);
        }
    }
    return s.rect != ImFontAtlasRectId_Invalid ? &s : nullptr;
}

// A piece of the window frame picture (u, v in it), mirrored where u1 < u0
// or v1 < v0, over [p0, p1].
void framePiece(ImDrawList* dl, const ImFontAtlasRect& r, ImVec2 p0, ImVec2 p1, float u0, float v0, float u1,
                float v1) {
    const float tw = (r.uv1.x - r.uv0.x) / 48, th = (r.uv1.y - r.uv0.y) / 16;
    dl->AddImage(atlas()->TexRef, p0, p1, ImVec2(r.uv0.x + u0 * tw, r.uv0.y + v0 * th),
                 ImVec2(r.uv0.x + u1 * tw, r.uv0.y + v1 * th));
}

// 13 x 13 pixel-art checkbox on the game's pixel grid: PS1 metallic bevel
// border (inspired by the menu's beveled frames) with an outlined red check
// mark matching Xenogears' red cursor/orb/thumb accent.
ImFontAtlasRectId checkboxRect(bool checked, bool hot) {
    ImFontAtlas* current = atlas();
    if (st.checkAtlas != current) {
        st.checkAtlas = current;
        for (int i = 0; i < 4; i++) st.checkRects[i] = ImFontAtlasRectId_Invalid;
    }
    int idx = (checked ? 2 : 0) + (hot ? 1 : 0);
    constexpr int S = 13;
    const int size = S * st.controlScale;
    // A new ImGui context may reuse the previous atlas address.
    ImFontAtlasRect cached;
    if (st.checkRects[idx] != ImFontAtlasRectId_Invalid && current->GetCustomRect(st.checkRects[idx], &cached) &&
        cached.w == size && cached.h == size) return st.checkRects[idx];
    uint32_t px[S * S];
    const uint32_t outer = IM_COL32(20, 20, 28, 255);
    const uint32_t fill = hot ? IM_COL32(38, 38, 52, 255) : IM_COL32(28, 28, 38, 255);
    const uint32_t topCol = hot ? IM_COL32(236, 236, 248, 255) : IM_COL32(204, 204, 218, 255);
    const uint32_t leftCol = hot ? IM_COL32(216, 216, 234, 255) : IM_COL32(184, 184, 202, 255);
    const uint32_t rightCol = hot ? IM_COL32(138, 138, 162, 255) : IM_COL32(112, 112, 134, 255);
    const uint32_t bottomCol = hot ? IM_COL32(120, 120, 144, 255) : IM_COL32(96, 96, 118, 255);
    for (int y = 0; y < S; y++) {
        for (int x = 0; x < S; x++) {
            uint32_t c = fill;
            if (x == 0 || y == 0 || x == S - 1 || y == S - 1) c = outer;
            else if (y == 1) c = topCol;
            else if (x == 1) c = leftCol;
            else if (y == S - 2) c = bottomCol;
            else if (x == S - 2) c = rightCol;
            px[y * S + x] = c;
        }
    }
    if (checked) {
        static const char* const mark[7] = {
            "........#",
            ".......##",
            "......##.",
            "#....##..",
            "##..##...",
            ".####....",
            "..##.....",
        };
        const uint32_t markOutline = IM_COL32(56, 12, 16, 255);
        const uint32_t markBody = hot ? IM_COL32(255, 76, 76, 255) : IM_COL32(248, 56, 56, 255);
        for (int r = 0; r < 7; r++) {
            for (int c = 0; c < 9; c++) {
                if (mark[r][c] != '#') continue;
                for (int dy = -1; dy <= 1; dy++) {
                    for (int dx = -1; dx <= 1; dx++) {
                        int tx = 2 + c + dx, ty = 3 + r + dy;
                        if (tx >= 1 && tx < S - 1 && ty >= 1 && ty < S - 1) px[ty * S + tx] = markOutline;
                    }
                }
            }
        }
        for (int r = 0; r < 7; r++) {
            for (int c = 0; c < 9; c++) {
                if (mark[r][c] == '#') px[(3 + r) * S + (2 + c)] = markBody;
            }
        }
    }
    st.checkRects[idx] = size == S ? addPicture(px, S, S)
                                  : addPicture(upscaleControl(px, S, S, st.controlScale).data(), size, size);
    return st.checkRects[idx];
}

} // namespace

bool init(const char* image) {
    if (st.tried && (st.native || (cdDiscSectorCount() == 0 && image == nullptr))) {
        return st.native;
    }
    // The first time; or again once there is a disc to read when the first
    // try had none (the setup screen before the first image: the image it has
    // chosen since, or the drive's after the start): the game's look added
    // then, over ImGui's own.
    bool again = st.tried;
    st.tried = true;
    ImGuiIO& io = ImGui::GetIO();
    st.native = assets::load(image);
    if (st.native) {
        uint16_t body, outline;
        assets::fontColors(&body, &outline);
        st.textBody[0] = assets::rgba(body, false);
        st.textOutline[0] = assets::rgba(outline, false);
        st.textBody[1] = assets::rgba(optionColor(body), false);
        st.textOutline[1] = assets::rgba(optionColor(outline), false);
        for (int palette = 0; palette < 2; ++palette) {
            ImFontConfig cfg;
            cfg.FontLoader = fontLoader();
            cfg.FontLoaderFlags = palette;
            cfg.SizePixels = LINE;
            snprintf(cfg.Name, sizeof(cfg.Name), "Xenogears dialogue%s", palette ? " selected" : "");
            ImFont* font = io.Fonts->AddFont(&cfg);
            if (palette) st.optionFont = font;
            else st.dialogueFont = font;
            // What the game's font lacks (characters in file paths) from ImGui's own.
            ImFontConfig merge;
            merge.MergeMode = true;
            io.Fonts->AddFontDefaultVector(&merge);
        }
        refreshArt();
        if (again) {
            io.FontDefault = io.Fonts->Fonts[1]; // the game's (Fonts[0]: ImGui's, from the try without a disc)
        }
    } else if (!again) {
        io.Fonts->AddFontDefaultVector();
        // The built-in catalogs can be used before the first disc is mounted.
        ImFontConfig merge;
        merge.MergeMode = true;
        merge.FontLoader = fontLoader();
        merge.FontLoaderFlags = FALLBACK_FONT;
        merge.SizePixels = LINE;
        io.Fonts->AddFont(&merge);
    }
    return st.native;
}

void refreshArt() {
    if (!st.native) return;
    bool show = textureReplacementsShown();
    int cel = show ? textureCelScale(PC_TEX_HUD) : 0;
    uint64_t hud = cel ? textureCelGeneration() : 0;
    uint64_t glyphs = show && textureUseGlyphs(PC_TEX_TEXT) ? texturePackGeneration() : 0;
    bool smooth = glyphs && textureGlyphSmooth();
    bool picturesChanged = cel != st.cel || hud != st.hudGeneration;
    if (picturesChanged || glyphs != st.glyphGeneration || smooth != st.smooth) {
        // Inline controller buttons live in both fonts. Only discard
        // their bakes between frames. Other atlas users keep their data.
        st.cel = cel;
        st.hudGeneration = hud;
        st.glyphGeneration = glyphs;
        st.smooth = smooth;
        st.dialogueFont->ClearOutputData();
        st.optionFont->ClearOutputData();
    }
    if (picturesChanged) {
        st.controlScale = cel && textureCelCount(cel) ? cel : 1;
        if (st.checkAtlas == atlas()) {
            for (auto& id : st.checkRects) {
                if (id != ImFontAtlasRectId_Invalid) atlas()->RemoveCustomRect(id);
                id = ImFontAtlasRectId_Invalid;
            }
        }
        auto discard = [](Sprite& s) {
            if (s.tried && s.rect != ImFontAtlasRectId_Invalid) atlas()->RemoveCustomRect(s.rect);
            s = {};
        };
        for (Sprite& s : st.sprites) discard(s);
        for (Sprite& s : st.buttons) discard(s);
        if (st.frameRect != ImFontAtlasRectId_Invalid) atlas()->RemoveCustomRect(st.frameRect);
        st.frameRect = ImFontAtlasRectId_Invalid;
    }
    if (st.frameRect == ImFontAtlasRectId_Invalid) {
        // All eight frame pieces share a single 48 x 16 picture.
        assets::Image frame = assets::vramImage(0, 448, 0, 272, 508, 0, 132, 48, 16, true, cel);
        if (frame.rgba) {
            st.frameRect = addPicture(frame.rgba, frame.w * frame.scale, frame.h * frame.scale);
            free(frame.rgba);
        }
    }
}

bool native() {
    return st.native;
}

ImFont* dialogueFont() {
    return st.native ? st.dialogueFont : nullptr;
}

bool caption(ImDrawList* dl, const char* text, ImVec2 min, ImVec2 max) {
    float w = max.x - min.x, h = max.y - min.y;
    if (!st.native || st.dialogueFont == nullptr || text == nullptr || text[0] == '\0' || w < 16 || h < 24) {
        return false;
    }
    // A whole multiple of the game's 14-pixel line, from the picture's size
    // (320 x 224 game pixels), smaller while the wrapped text would not fit.
    float u = std::max(1.0f, floorf(std::min(w / 320, h / 224)));
    float width;
    ImVec2 size;
    while (true) {
        width = std::min(288 * u, w - 8 * u);
        size = st.dialogueFont->CalcTextSizeA(14 * u, FLT_MAX, width, text);
        if (size.y + 16 * u <= h || u <= 1) break;
        --u;
    }
    ImVec2 at(floorf(min.x + (w - size.x) * 0.5f), floorf(max.y - size.y - 8 * u));
    dl->PushClipRect(min, max, true);
    dl->AddText(st.dialogueFont, 14 * u, at, IM_COL32_WHITE, text, nullptr, width);
    dl->PopClipRect();
    return true;
}

const char* buttonGlyph(int glyph) {
    static char utf8[PAD_GLYPH_COUNT][4];
    if (glyph < 0 || glyph >= PAD_GLYPH_COUNT) return "";
    if (!st.native) return "";
    unsigned code = 0xe000 + glyph;
    utf8[glyph][0] = (char)(0xe0 | (code >> 12));
    utf8[glyph][1] = (char)(0x80 | ((code >> 6) & 63));
    utf8[glyph][2] = (char)(0x80 | (code & 63));
    return utf8[glyph];
}

const char* psButtonGlyph(const char* button) {
    static const char* const names[] = {"circle","cross","triangle","square","l1","r1","l2","r2",
        "l3","r3","start","select","up","down","left","right"};
    static const int ids[] = {0,1,2,3,PAD_GLYPH_L1,PAD_GLYPH_R1,PAD_GLYPH_L2,PAD_GLYPH_R2,
        PAD_GLYPH_L3,PAD_GLYPH_R3,PAD_GLYPH_START,PAD_GLYPH_SELECT,PAD_GLYPH_UP,PAD_GLYPH_DOWN,
        PAD_GLYPH_LEFT,PAD_GLYPH_RIGHT};
    for (unsigned i=0;i<IM_COUNTOF(names);++i) if (!strcmp(button,names[i])) return buttonGlyph(ids[i]);
    return "";
}

const char* actionGlyph(const char* button) {
    int glyph = padActionGlyph(button);
    return glyph == PAD_GLYPH_NONE ? psButtonGlyph(button) : buttonGlyph(glyph);
}

const char* inputGlyph(int input) { return buttonGlyph(padInputGlyph(input)); }

void beginFrame() {
    st.hidden.clear();
    st.rowAvail = 0.0f;
    st.rowFit = nullptr;
    st.rowChanged = false;
    st.rowTap = false;
    // Letters are baked at display size. Keep the atlas sampler crisp.
    if (ImGui::GetPlatformIO().DrawCallback_SetSamplerNearest != nullptr) {
        ImGui::GetBackgroundDrawList()->AddCallback(ImGui::GetPlatformIO().DrawCallback_SetSamplerNearest, nullptr);
    }
}

float unit() {
    return st.unit;
}

bool darkWindows() {
    static bool described;
    if (!described) {
        described = true;
        settingsDescribe("menu_dark", "menu_dark: the settings menu's windows darker (1) or the game's grey (0)");
    }
    return settingsBool("menu_dark", 0) != 0;
}

void setDarkWindows(bool on) {
    settingsSetInt("menu_dark", on ? 1 : 0);
    settingsSave();
}

bool descAutoScroll() {
    static bool described;
    if (!described) {
        described = true;
        settingsDescribe("menu_desc_autoscroll", "menu_desc_autoscroll: 1 (default) gently scrolls option descriptions "
                                                 "that exceed the message box; 0 scrolls only with the right stick or mouse");
    }
    return settingsBool("menu_desc_autoscroll", 1) != 0;
}

void setDescAutoScroll(bool on) {
    settingsSetInt("menu_desc_autoscroll", on ? 1 : 0);
    settingsSave();
}

bool menuMouse() {
    static bool described;
    if (!described) {
        described = true;
        settingsDescribe("menu_mouse",
                         "menu_mouse: 1 enables mouse input in F1, its Extras, and the startup menu (0, default: off; touch still works)");
    }
    return settingsBool("menu_mouse", 0) != 0;
}

void setMenuMouse(bool on) {
    menuMouse(); // ensure described before saving
    settingsSetInt("menu_mouse", on ? 1 : 0);
    settingsSave();
}

const char* const menuPointerNames[MENU_POINTER_COUNT] = {N_("Automatic"), N_("Show"), N_("Hide")};

MenuPointer menuPointer() {
    static bool described;
    if (!described) {
        described = true;
        settingsDescribe("menu_pointer",
                         "menu_pointer: 0 follows menu_mouse (default), 1 shows the pointer, 2 hides it");
    }
    int mode = settingsInt("menu_pointer", MENU_POINTER_AUTO);
    return mode >= 0 && mode < MENU_POINTER_COUNT ? static_cast<MenuPointer>(mode) : MENU_POINTER_AUTO;
}

void setMenuPointer(MenuPointer mode) {
    settingsSetInt("menu_pointer", mode);
    settingsSave();
}

bool menuPointerVisible(bool mouseEnabled) {
    MenuPointer mode = menuPointer();
    return mode == MENU_POINTER_SHOW || (mode == MENU_POINTER_AUTO && mouseEnabled);
}

int unitFor(int w, int h) {
    return std::max(1, std::min(w / 480, h / 300));
}

int scalePercent() {
    static bool described;
    if (!described) {
        described = true;
        settingsDescribe("menu_scale", "menu_scale: the settings menu's size in percent of its base size (50 to 200, "
                                       "default 100)");
    }
    int p = settingsInt("menu_scale", SCALE_DEFAULT);
    return p < SCALE_MIN ? SCALE_MIN : p > SCALE_MAX ? SCALE_MAX : p;
}

void setScalePercent(int percent) {
    settingsSetInt("menu_scale", percent < SCALE_MIN ? SCALE_MIN : percent > SCALE_MAX ? SCALE_MAX : percent);
    settingsSave();
}

int fontScalePercent() {
    static bool described;
    if (!described) {
        described = true;
        settingsDescribe("menu_font_scale", "menu_font_scale: the settings menu's font size in percent (75 to 150, "
                                            "default 85)");
    }
    int p = settingsInt("menu_font_scale", FONT_SCALE_DEFAULT);
    return p < FONT_SCALE_MIN ? FONT_SCALE_MIN : p > FONT_SCALE_MAX ? FONT_SCALE_MAX : p;
}

void setFontScalePercent(int percent) {
    settingsSetInt("menu_font_scale",
                   percent < FONT_SCALE_MIN ? FONT_SCALE_MIN : percent > FONT_SCALE_MAX ? FONT_SCALE_MAX : percent);
    settingsSave();
}

float fontScale() {
    return (float)fontScalePercent() / 100.0f;
}

float rowHeight() {
    float line = LINE * st.unit * fontScale();
    return std::max(16.0f * st.unit, line + 3.0f * st.unit);
}

float menuUnitFor(int w, int h) {
    // Scale the panel's letters, boxes and gaps together. Keep at least one
    // window pixel per game pixel and room for a 320 x 216 game-pixel area.
    float u = (float)unitFor(w, h) * (float)scalePercent() / 100.0f;
    float most = std::min((float)w / 320.0f, (float)h / 216.0f);
    u = std::min(u, most);
    const float rounded = roundf(u);
    if (rounded <= most && fabsf(u - rounded) < 0.01f) u = rounded;
    return u < 1.0f ? 1.0f : u;
}

void setUnit(float unit) {
    st.unit = unit;
    st.fontScale = fontScalePercent();
    ImGuiStyle& s = ImGui::GetStyle();
    s = ImGuiStyle();
    s.WindowRounding = s.ChildRounding = s.FrameRounding = s.PopupRounding = s.GrabRounding = s.TabRounding = 0;
    s.ScrollbarRounding = 0;
    s.WindowBorderSize = s.ChildBorderSize = s.PopupBorderSize = s.FrameBorderSize = 0;
    s.AntiAliasedLines = s.AntiAliasedLinesUseTex = s.AntiAliasedFill = false;
    // In game pixels: the game's lists are 16 rows apart, 13 of text and 3
    // between (setupItemMenuPage: rows 16 apart; processLoadSaveMenuSub5: lines
    // at 0xA0 + 16 i). Frames get no padding above and below their text, so a
    // control's row is as tall as a line of text; table rows are at least 16
    // (menu.h ROW, sections.cpp row()).
    s.WindowPadding = ImVec2(12, 10);
    s.FramePadding = ImVec2(4, 0);
    s.CellPadding = ImVec2(4, 0);
    s.ItemSpacing = ImVec2(8, 3);
    s.ItemInnerSpacing = ImVec2(5, 3);
    s.IndentSpacing = 12;
    s.ScrollbarSize = 5;
    s.GrabMinSize = 6;
    s.SeparatorTextBorderSize = 1;
    s.TouchExtraPadding = ImVec2(4.0f, 1.5f);
    s.DisabledAlpha = 0.45f;
    s.ScaleAllSizes(st.unit);
    s.FontSizeBase = LINE * st.unit * ((float)st.fontScale / 100.0f);
    s.FontScaleMain = 1.0f;
    s.FontScaleDpi = 1.0f;

    ImVec4* c = s.Colors;
    const ImVec4 none(0, 0, 0, 0);
    c[ImGuiCol_Text] = ImVec4(1, 1, 1, 1);
    c[ImGuiCol_TextDisabled] = textDimmed;
    c[ImGuiCol_WindowBg] = st.native ? none : ImVec4(0.2f, 0.2f, 0.24f, 0.95f);
    c[ImGuiCol_ChildBg] = none;
    c[ImGuiCol_PopupBg] = st.native ? none : ImVec4(0.2f, 0.2f, 0.24f, 0.98f);
    c[ImGuiCol_Border] = ImVec4(0.75f, 0.75f, 0.85f, 0.5f);
    c[ImGuiCol_FrameBg] = ImVec4(0.0f, 0.0f, 0.06f, 0.18f);
    c[ImGuiCol_FrameBgHovered] = ImVec4(1, 1, 1, 0.08f);
    c[ImGuiCol_FrameBgActive] = ImVec4(1, 1, 1, 0.15f);
    c[ImGuiCol_Button] = ImVec4(0.0f, 0.0f, 0.06f, 0.18f);
    c[ImGuiCol_ButtonHovered] = c[ImGuiCol_FrameBgHovered];
    c[ImGuiCol_ButtonActive] = c[ImGuiCol_FrameBgActive];
    c[ImGuiCol_Header] = ImVec4(0.38f, 0.16f, 0.64f, 0.80f);
    c[ImGuiCol_HeaderHovered] = c[ImGuiCol_FrameBgHovered];
    c[ImGuiCol_HeaderActive] = c[ImGuiCol_FrameBgActive];
    c[ImGuiCol_CheckMark] = ImVec4(0.93f, 0.93f, 0.93f, 1.0f);
    c[ImGuiCol_SliderGrab] = ImVec4(0.85f, 0.12f, 0.18f, 1.0f);
    c[ImGuiCol_SliderGrabActive] = ImVec4(1.0f, 0.24f, 0.30f, 1.0f);
    c[ImGuiCol_Separator] = ImVec4(0.75f, 0.75f, 0.85f, 0.35f);
    c[ImGuiCol_SeparatorHovered] = c[ImGuiCol_SeparatorActive] = c[ImGuiCol_Separator];
    c[ImGuiCol_ScrollbarBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.35f);
    c[ImGuiCol_ScrollbarGrab] = ImVec4(0.80f, 0.06f, 0.06f, 1.0f); // the game's red scroll bar
    c[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0.95f, 0.15f, 0.15f, 1.0f);
    c[ImGuiCol_ScrollbarGrabActive] = ImVec4(1.0f, 0.25f, 0.25f, 1.0f);
    c[ImGuiCol_TableHeaderBg] = none;
    c[ImGuiCol_TableBorderLight] = ImVec4(0.75f, 0.75f, 0.85f, 0.18f);
    c[ImGuiCol_TableBorderStrong] = c[ImGuiCol_TableBorderLight];
    c[ImGuiCol_TableRowBg] = none;
    c[ImGuiCol_TableRowBgAlt] = ImVec4(1, 1, 1, 0.03f);
    c[ImGuiCol_TextSelectedBg] = ImVec4(0.55f, 0.55f, 0.85f, 0.45f);
    c[ImGuiCol_NavCursor] = st.native ? none : ImVec4(1.0f, 0.8f, 0.45f, 1.0f); // the pointer shows it
    c[ImGuiCol_ModalWindowDimBg] = ImVec4(0, 0, 0, 0); // the game's message box dims nothing behind it
    c[ImGuiCol_InputTextCursor] = ImVec4(1, 1, 1, 1);
}

void box(ImDrawList* dl, ImVec2 a, ImVec2 b) {
    box(dl, a, b, st.unit);
}

void box(ImDrawList* dl, ImVec2 a, ImVec2 b, float g) {
    // The background: a 0x68 grey at half over the picture
    // (setupMenuContext364); dark windows: DARK_FILL instead.
    dl->AddRectFilled(a, b, darkWindows() ? DARK_FILL : IM_COL32(0x68, 0x68, 0x68, 128));
    border(dl, a, b, g);
}

void border(ImDrawList* dl, ImVec2 a, ImVec2 b, float g) {
    ImFontAtlasRect r;
    if (!st.native || st.frameRect == ImFontAtlasRectId_Invalid || !atlas()->GetCustomRect(st.frameRect, &r)) {
        dl->AddRect(a, b, IM_COL32(200, 200, 230, 200), 0, 0, g);
        return;
    }
    // draw380's pieces: 16 x 16 corners centred on the box's corners (the
    // picture's bottom left one, mirrored), 16-wide edges between them, each
    // edge two halves that stretch the picture's strip (u 0-7 top, 8-15
    // bottom; rows 0-6 left, 8-14 right of the 16 columns from u 16).
    float o = 8 * g, x0 = a.x, y0 = a.y, x1 = b.x, y1 = b.y;
    framePiece(dl, r, ImVec2(x0 - o, y0 - o), ImVec2(x0 + o, y0 + o), 32, 16, 48, 0);
    framePiece(dl, r, ImVec2(x1 - o, y0 - o), ImVec2(x1 + o, y0 + o), 48, 16, 32, 0);
    framePiece(dl, r, ImVec2(x0 - o, y1 - o), ImVec2(x0 + o, y1 + o), 32, 0, 48, 16);
    framePiece(dl, r, ImVec2(x1 - o, y1 - o), ImVec2(x1 + o, y1 + o), 48, 0, 32, 16);
    float midX = x0 + o + floorf((x1 - x0 - 2 * o) / (2 * g)) * g;
    float midY = y0 + o + floorf((y1 - y0 - 2 * o) / (2 * g)) * g;
    if (x1 - x0 > 2 * o) {
        framePiece(dl, r, ImVec2(x0 + o, y0 - o), ImVec2(midX, y0 + o), 0, 0, 7, 16);
        framePiece(dl, r, ImVec2(midX, y0 - o), ImVec2(x1 - o, y0 + o), 0, 0, 7, 16);
        framePiece(dl, r, ImVec2(x0 + o, y1 - o), ImVec2(midX, y1 + o), 8, 0, 15, 16);
        framePiece(dl, r, ImVec2(midX, y1 - o), ImVec2(x1 - o, y1 + o), 8, 0, 15, 16);
    }
    if (y1 - y0 > 2 * o) {
        framePiece(dl, r, ImVec2(x0 - o, y0 + o), ImVec2(x0 + o, midY), 16, 0, 32, 7);
        framePiece(dl, r, ImVec2(x0 - o, midY), ImVec2(x0 + o, y1 - o), 16, 0, 32, 7);
        framePiece(dl, r, ImVec2(x1 - o, y0 + o), ImVec2(x1 + o, midY), 16, 8, 32, 15);
        framePiece(dl, r, ImVec2(x1 - o, midY), ImVec2(x1 + o, y1 - o), 16, 8, 32, 15);
    }
}

void frameWindow(bool opens) {
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    ImDrawList* dl = w->DrawList;
    // A window the game would animate (its message boxes: iniMenuContext364And380
    // with animate 1, drawMenu_380) opens from its middle, 0x20 game pixels
    // wider and taller each frame from nothing, and what it holds shows after
    // it is whole (processLoadSaveMenuSub5 waits for m11_done): frame k of it
    // is min(32 (k + 1), its size) across and down. A window seen again after
    // a frame without it opens again.
    Opening* o = nullptr;
    for (Opening& c : st.openings) {
        if (c.id == w->ID) o = &c;
    }
    if (o == nullptr) {
        st.openings.push_back({w->ID, st.frames, st.frames});
        o = &st.openings.back();
    }
    if (o->seen + 1 < st.frames) o->start = st.frames;
    if (w->Hidden) o->start = st.frames + 1; // its first frame (sized, not shown)
    o->seen = st.frames;
    float g = st.unit, k = !opens ? FLT_MAX : st.frames < o->start ? 0.0f : float(st.frames - o->start + 1) * 32 * g;
    ImVec2 c(w->Pos.x + w->Size.x * 0.5f, w->Pos.y + w->Size.y * 0.5f);
    ImVec2 half(floorf(fminf(w->Size.x, k) * 0.5f / g) * g, floorf(fminf(w->Size.y, k) * 0.5f / g) * g);
    ImVec2 a(floorf(c.x / g) * g - half.x, floorf(c.y / g) * g - half.y), b(a.x + 2 * half.x, a.y + 2 * half.y);
    bool whole = k >= w->Size.x && k >= w->Size.y;
    // Its lines come two frames after it is whole (Beetle: the card check's
    // box whole on picture 2758, its text on 2760: processLoadSaveMenuSub5
    // sets them up after the loop, then draws twice).
    bool contents = !opens || (st.frames >= o->start &&
                               float(st.frames - o->start) >= ceilf(fmaxf(w->Size.x, w->Size.y) / (32 * g)) + 1);
    if (whole) {
        a = w->Pos;
        b = ImVec2(w->Pos.x + w->Size.x, w->Pos.y + w->Size.y);
    }
    // The window is the frame's inside; the border's glow reaches out of it.
    dl->PushClipRectFullScreen();
    // Over the menu's own text: a dark ground first, so the half-clear grey
    // of the game's window does not show the text beneath.
    dl->AddRectFilled(a, b, IM_COL32(8, 8, 12, 230));
    box(dl, a, b);
    dl->PopClipRect();
    if (!contents) {
        // menu.cpp drops what the window draws after this mark (hideUnopened):
        // a callback that does nothing, so it stays where it is when ImGui
        // puts a command before it (a modal's dimmed background).
        dl->AddCallback(contentsMark, nullptr);
        st.hidden.push_back({dl});
    }
}

// The window whose draw list this is, and whether it is inside one still
// opening (a list in a popup: all of it waits).
bool insideHidden(const ImDrawList* list) {
    for (ImGuiWindow* w : GImGui->Windows) {
        if (w->DrawList != list || w->RootWindow == nullptr || w->RootWindow == w) continue;
        for (const Hidden& h : st.hidden) {
            if (h.list == w->RootWindow->DrawList) return true;
        }
    }
    return false;
}

void hideUnopened(ImDrawList* original, ImDrawList* copy) {
    if (!hidesContents(original)) return;
    if (insideHidden(original)) {
        copy->CmdBuffer.resize(0);
        copy->IdxBuffer.resize(0);
        copy->VtxBuffer.resize(0);
        return;
    }
    for (int i = 0; i < copy->CmdBuffer.Size; i++) {
        if (copy->CmdBuffer[i].UserCallback == contentsMark) {
            copy->CmdBuffer.resize(i);
            break;
        }
    }
}

bool hidesContents(const ImDrawList* list) {
    for (const Hidden& h : st.hidden) {
        if (h.list == list) return true;
    }
    return !st.hidden.empty() && insideHidden(list);
}

void pushOptionText(bool selected) {
    ImGui::PushFont(selected && st.optionFont ? st.optionFont : ImGui::GetFont(), ImGui::GetStyle().FontSizeBase);
    ImGui::PushStyleColor(ImGuiCol_Text, selected ? (st.optionFont ? ImVec4(1, 1, 1, 1) : ImVec4(1, 0.19f, 1, 1))
                                                : ImGui::GetStyleColorVec4(ImGuiCol_Text));
}

void popOptionText() {
    ImGui::PopStyleColor();
    ImGui::PopFont();
}

void setRowChanged(bool changed) {
    st.rowChanged = changed;
}

// The row's value goes in purple: it differs from its default and is not greyed.
static bool changedValue() {
    return st.rowChanged && (GImGui->CurrentItemFlags & ImGuiItemFlags_Disabled) == 0;
}

void readRow(RowWords* words) {
    st.words = words;
}

// What the row's first control shows, for readRow (false: another has said it).
static bool rowValue(const char* text, const char* end) {
    if (!st.words->value.empty()) return false;
    st.words->value.assign(text, end);
    st.words->changed = st.rowChanged;
    return true;
}

void pushFieldText(const char* id) {
    pushOptionText(changedValue() && GImGui->ActiveId != ImGui::GetCurrentWindow()->GetID(id));
}

// A Selectable that shows the whole name. ImGui cuts a label at "##", so the label shows nothing here
// and the name is drawn where Selectable draws its label's text, the item as large as that makes it.
static bool wholeName(const char* label, const char* name, bool selected) {
    ImGuiWindow* win = ImGui::GetCurrentWindow();
    if (win->SkipItems) return false;
    ImVec2 pos(win->DC.CursorPos.x, win->DC.CursorPos.y + win->DC.CurrLineTextBaseOffset);
    ImVec2 size = ImGui::CalcTextSize(name, nullptr, false);
    // As far as the window's edge, as without a size; a name wider than that keeps its own width.
    ImGuiSelectableFlags flags = 0;
    if (size.x < win->WorkRect.Max.x - pos.x) flags = ImGuiSelectableFlags_SpanAvailWidth;
    bool pressed = ImGui::Selectable(label, selected, flags, size);
    if (ImGui::IsItemVisible()) ImGui::RenderText(pos, name, nullptr, false);
    return pressed;
}

// Pick once for the list, before a press can return focus to its parent.
static void setComboCursor(ImGuiWindow* list) {
    ImGuiContext& g = *GImGui;
    const ImGuiID nav = g.NavWindow == list && g.NavCursorVisible ? g.NavId : 0;
    const ImGuiID hover = g.HoveredWindow == list && g.HoveredIdPreviousFrame == st.comboHover ? st.comboHover : 0;
    // A nav move takes precedence over a parked mouse until the mouse moves.
    st.comboCursor = nav && (g.NavHighlightItemUnderNav || !hover) ? nav : hover;
    // Confirm the purple choice. Never redirect a press to a button such as Delete.
    if (nav && g.NavActivateId == nav && st.comboCursor != nav && !st.comboHoverButton)
        g.NavActivateId = g.NavActivateDownId = g.NavActivatePressedId = st.comboCursor;
    st.comboHover = 0;
    st.comboHoverButton = false;
}

bool comboButton(const char* label) {
    bool pressed = ImGui::SmallButton(label);
    if (GImGui->HoveredId == ImGui::GetItemID()) {
        st.comboHover = ImGui::GetItemID();
        st.comboHoverButton = true;
    }
    return pressed;
}

// name: shown whole in place of the label's text (null: the label's).
static bool drawComboItem(const char* label, const char* name, bool selected) {
    if (st.words != nullptr) {
        st.comboItemHighlighted = false;
        if (name != nullptr) st.words->choices.push_back(name);
        else st.words->choices.emplace_back(label, ImGui::FindRenderedTextEnd(label));
        return false;
    }
    const ImGuiID id = ImGui::GetID(label);
    st.comboItemHighlighted = st.comboCursor ? st.comboCursor == id : selected;
    pushOptionText(st.comboItemHighlighted);
    bool pressed = name != nullptr ? wholeName(label, name, selected) : ImGui::Selectable(label, selected);
    popOptionText();
    if (GImGui->HoveredId == id) st.comboHover = id;
    return pressed;
}

bool comboItem(const char* label, bool selected) {
    return drawComboItem(label, nullptr, selected);
}

bool comboItemHighlighted() {
    return st.comboItemHighlighted;
}

bool comboItemName(const char* name, int index, bool selected) {
    ImGui::PushID(index);
    bool pressed = drawComboItem((std::string("##") + name).c_str(), name, selected);
    ImGui::PopID();
    return pressed;
}

void inputInt(const char* id, int* value, int min, int max, int step, int fastStep) {
    auto store = [&](long long n) { *value = static_cast<int>(std::clamp<long long>(n, min, max)); };
    store(*value); // The initial dimensions can come from the window or settings.
    if (ImGui::GetCurrentWindow()->SkipItems) return;

    ImGui::BeginGroup();
    ImGui::PushID(id);
    const float side = ImGui::GetFrameHeight();
    const float gap = ImGui::GetStyle().ItemInnerSpacing.x;
    ImGui::SetNextItemWidth(std::max(1.0f, ImGui::CalcItemWidth() - 2 * (side + gap)));

    // Keep the text in ImGui until Enter or focus loss, as InputInt does. Its
    // %d scan can wrap before we see the number. strtoll saturates even beyond
    // the range of long long, so we can clamp to the field before narrowing.
    char text[64];
    snprintf(text, sizeof text, "%d", *value);
    ImGui::PushItemFlag(ImGuiItemFlags_LiveEditOnInputText, false);
    if (ImGui::InputText("", text, sizeof text, ImGuiInputTextFlags_AutoSelectAll | ImGuiInputTextFlags_CharsDecimal)) {
        char* end;
        const long long number = strtoll(text, &end, 10);
        if (end != text && *end == '\0') store(number);
    }
    ImGui::PopItemFlag();

    ImGui::PushStyleVarX(ImGuiStyleVar_FramePadding, ImGui::GetStyle().FramePadding.y);
    ImGui::PushItemFlag(ImGuiItemFlags_ButtonRepeat, true);
    const long long amount = ImGui::GetIO().KeyCtrl ? fastStep : step;
    for (int dir : {-1, 1}) {
        ImGui::SameLine(0, gap);
        if (ImGui::Button(dir < 0 ? "-" : "+", ImVec2(side, side))) {
            store(*value + dir * amount);
            ImGui::MarkItemEdited(ImGui::GetItemID());
        }
    }
    ImGui::PopItemFlag();
    ImGui::PopStyleVar();
    ImGui::PopID();
    ImGui::EndGroup();
}

static int sliderDirection(const char* label, bool stepGrabbed = false) {
    ImGuiContext& g = *GImGui;
    ImGuiWindow* window = g.CurrentWindow;
    if (window->SkipItems || g.NavWindow != window || g.NavId != window->GetID(label) ||
        (g.CurrentItemFlags & ImGuiItemFlags_Disabled)) {
        return 0;
    }
    // The slider hasn't been submitted yet. Its single-line frame starts at the current
    // cursor, which already includes this frame's scroll. Keep even a one-pixel overlap.
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const ImRect frame(pos.x, pos.y, pos.x + ImGui::CalcItemWidth(), pos.y + ImGui::GetFrameHeight());
    const bool grabbed = g.ActiveId == g.NavId && g.ActiveIdSource != ImGuiInputSource_Mouse &&
                         !ImGui::TempInputIsActive(g.NavId);
    if (!window->ClipRect.Overlaps(frame)) {
        // An activated slider also processes arrows inside ImGui, even when clipped.
        if (grabbed) g.NextItemData.ItemFlagsSet |= ImGuiItemFlags_ReadOnly;
        return 0;
    }
    if (stepGrabbed && grabbed) {
        // Keep ImGui's repeat timing, but use the parameter step for plain directions.
        // Leave ending the grab and explicit slow/fast tweaks to ImGui.
        const bool pad = g.NavInputSource == ImGuiInputSource_Gamepad;
        if (g.NavActivatePressedId == g.NavId ||
            ImGui::IsKeyDown(pad ? ImGuiKey_NavGamepadTweakSlow : ImGuiKey_NavKeyboardTweakSlow) ||
            ImGui::IsKeyDown(pad ? ImGuiKey_NavGamepadTweakFast : ImGuiKey_NavKeyboardTweakFast))
            return 0;
        return (int)ImGui::GetNavTweakPressedAmount(ImGuiAxis_X);
    }
    if (g.ActiveId != 0 || !g.NavCursorVisible) return 0;
    auto pressed = [](ImGuiKey key) {
        return ImGui::IsKeyPressed(key, (ImGuiInputFlags)ImGuiInputFlags_Repeat | (ImGuiInputFlags)ImGuiInputFlags_RepeatRateNavMove,
                                   ImGuiKeyOwner_Any);
    };
    bool keyboard = g.IO.ConfigFlags & ImGuiConfigFlags_NavEnableKeyboard;
    bool pad = (g.IO.ConfigFlags & ImGuiConfigFlags_NavEnableGamepad) && (g.IO.BackendFlags & ImGuiBackendFlags_HasGamepad);
    // ImGui clears gamepad focus before drawing on a move from a partly visible item.
    // Reserve just the slider's two directions for the next frame in that case.
    if (pad && !window->InnerRect.Contains(frame)) {
        for (ImGuiKey key : {ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadDpadRight})
            if (ImGui::TestKeyOwner(key, g.NavId)) ImGui::SetKeyOwner(key, g.NavId);
    }
    bool left = (keyboard && pressed(ImGuiKey_LeftArrow)) || (pad && pressed(ImGuiKey_GamepadDpadLeft));
    bool right = (keyboard && pressed(ImGuiKey_RightArrow)) || (pad && pressed(ImGuiKey_GamepadDpadRight));
    if ((left || right) && (g.NavMoveDir == ImGuiDir_Left || g.NavMoveDir == ImGuiDir_Right)) {
        ImGui::NavMoveRequestCancel();
    }
    return int(right) - int(left);
}

static int stepInt(int value, int dir, int min, int max, int step, bool snap) {
    if (step < 1) step = 1;
    int64_t next;
    if (!snap || step == 1) {
        next = (int64_t)value + (int64_t)dir * step;
    } else {
        int64_t rem = (int64_t)value % step;
        if (rem < 0) rem += step;
        next = dir > 0 ? (int64_t)value + (step - rem) : (int64_t)value - (rem != 0 ? rem : step);
    }
    return (int)std::clamp<int64_t>(next, min, max);
}

bool isTouchSlider(ImGuiID id) {
    return id != 0 && st.touchSliderId == id;
}

void cancelTouchSlider(ImGuiID id) {
    if (id != 0 && st.touchSliderId == id) {
        st.touchSliderRestoreId = id;
        st.touchSliderId = 0;
    }
}

void clearTouchSlider() {
    st.touchSliderId = 0;
    st.touchSliderRestoreId = 0;
}

void setRowTap(bool tapped) {
    st.rowTap = tapped;
}

bool consumeRowTap() {
    bool tapped = st.rowTap;
    st.rowTap = false;
    return tapped;
}

// ImGui centres the slider caption. Leave its input and grab alone and draw
// the current value against the right edge, as on the other settings rows.
// Slang parameters use sliderFloat and keep their centred name and value.
static bool drawIntSlider(const char* label, int* value, int min, int max, const char* format, ImGuiSliderFlags flags) {
    ImGuiWindow* win = ImGui::GetCurrentWindow();
    if (win->SkipItems) return false;
    const float width = ImGui::CalcItemWidth();
    const bool edited = ImGui::SliderInt(label, value, min, max, "", flags);
    if (ImGui::IsItemVisible() && !ImGui::TempInputIsActive(ImGui::GetItemID())) {
        char text[128];
        ImFormatString(text, IM_COUNTOF(text), format, *value);
        const float pad = ImGui::GetStyle().FramePadding.x;
        ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        b.x = a.x + width - pad;
        a.x += pad;
        if (b.x > a.x) ImGui::RenderTextClipped(a, b, text, nullptr, nullptr, ImVec2(1, 0.5f));
    }
    return edited;
}

bool sliderInt(const char* label, int* value, int min, int max, const char* format, ImGuiSliderFlags flags, int step,
               bool snap, const char* widest) {
    if (st.words != nullptr) {
        char text[128];
        ImFormatString(text, IM_COUNTOF(text), format, *value);
        if (rowValue(text, text + strlen(text))) st.words->format = format;
        return false;
    }
    ImGuiWindow* win = ImGui::GetCurrentWindow();
    if (!win->SkipItems && st.rowAvail > 0.0f) {
        ImGuiContext& g = *GImGui;
        const bool hasWidth = (g.NextItemData.HasFlags & ImGuiNextItemDataFlags_HasWidth) != 0;
        if (!hasWidth) ImGui::SetNextItemWidth(valueWidth());
        const bool hasNarrowWidth = hasWidth && g.NextItemData.Width > 0.0f && g.NextItemData.Width < st.rowAvail - 1.0f;
        if (st.rowFit != nullptr && !hasNarrowWidth) {
            char loText[128], hiText[128], curText[128];
            ImFormatString(loText, IM_COUNTOF(loText), format, min);
            ImFormatString(hiText, IM_COUNTOF(hiText), format, max);
            ImFormatString(curText, IM_COUNTOF(curText), format, *value);
            float textW = std::max({ImGui::CalcTextSize(loText).x, ImGui::CalcTextSize(hiText).x,
                                    ImGui::CalcTextSize(curText).x});
            if (widest != nullptr) textW = std::max(textW, ImGui::CalcTextSize(widest).x);
            const float need = std::max(ceilf(textW) + 24.0f * st.unit, 96.0f * st.unit);
            if (need > valueWidth()) {
                ImGui::SetNextItemWidth(st.rowFit(need, true));
                win = ImGui::GetCurrentWindow();
            }
        }
    }
    const ImGuiID id = win->GetID(label);
    if (st.touchSliderRestoreId == id && !st.touchSliderIsFloat) {
        *value = st.touchSliderInt;
        st.touchSliderRestoreId = 0;
        st.touchSliderId = 0;
        pushOptionText(changedValue() && !ImGui::TempInputIsActive(id));
        drawIntSlider(label, value, min, max, format, flags);
        popOptionText();
        return true;
    }
    if (!win->SkipItems && consumeRowTap() && !(GImGui->CurrentItemFlags & ImGuiItemFlags_Disabled)) {
        ImGui::SetFocusID(id, win);
        ImGui::SetNavCursorVisible(true);
    }
    int before = *value;
    if (int dir = sliderDirection(label)) *value = stepInt(*value, dir, min, max, step, snap);
    pushOptionText(changedValue() && !ImGui::TempInputIsActive(id));
    bool edited = drawIntSlider(label, value, min, max, format, flags);
    popOptionText();
    ImGuiContext& g = *GImGui;
    if (g.ActiveId == id && g.ActiveIdIsJustActivated && g.IO.MouseSource == ImGuiMouseSource_TouchScreen) {
        st.touchSliderId = id;
        st.touchSliderIsFloat = false;
        st.touchSliderInt = before;
    } else if (st.touchSliderId == id && g.ActiveId != id) {
        st.touchSliderId = 0;
    }
    return edited || *value != before;
}

bool sliderFloat(const char* label, float* value, float min, float max, const char* format, float step) {
    ImGuiWindow* win = ImGui::GetCurrentWindow();
    if (!win->SkipItems && st.rowFit != nullptr) {
        ImGuiContext& g = *GImGui;
        const bool hasNarrowWidth = (g.NextItemData.HasFlags & ImGuiNextItemDataFlags_HasWidth) != 0 &&
                                    g.NextItemData.Width > 0.0f && g.NextItemData.Width < st.rowAvail - 1.0f;
        if (!hasNarrowWidth) {
            char loText[64], hiText[64], curText[64];
            ImFormatString(loText, IM_COUNTOF(loText), format, min);
            ImFormatString(hiText, IM_COUNTOF(hiText), format, max);
            ImFormatString(curText, IM_COUNTOF(curText), format, *value);
            const float textW = std::max({ImGui::CalcTextSize(loText).x, ImGui::CalcTextSize(hiText).x,
                                          ImGui::CalcTextSize(curText).x});
            const float need = std::max(ceilf(textW) + 24.0f * st.unit, 96.0f * st.unit);
            if (need > valueWidth()) {
                ImGui::SetNextItemWidth(st.rowFit(need, true));
                win = ImGui::GetCurrentWindow();
            }
        }
    }
    const ImGuiID id = win->GetID(label);
    if (st.touchSliderRestoreId == id && st.touchSliderIsFloat) {
        *value = st.touchSliderFloat;
        st.touchSliderRestoreId = 0;
        st.touchSliderId = 0;
        ImGui::SliderFloat(label, value, min, max, format, 0);
        return true;
    }
    if (!win->SkipItems && consumeRowTap() && !(GImGui->CurrentItemFlags & ImGuiItemFlags_Disabled)) {
        ImGui::SetFocusID(id, win);
        ImGui::SetNavCursorVisible(true);
    }
    float before = *value;
    const int dir = sliderDirection(label, true);
    if (dir) *value = std::clamp(*value + dir * step, min, max);
    // Draw the stepped value without letting ImGui add its own tweak to the same press.
    bool edited = ImGui::SliderFloat(label, value, min, max, format, dir ? ImGuiSliderFlags_ReadOnly : 0);
    ImGuiContext& g = *GImGui;
    if (g.ActiveId == id && g.ActiveIdIsJustActivated && g.IO.MouseSource == ImGuiMouseSource_TouchScreen) {
        st.touchSliderId = id;
        st.touchSliderIsFloat = true;
        st.touchSliderFloat = before;
    } else if (st.touchSliderId == id && g.ActiveId != id) {
        st.touchSliderId = 0;
    }
    if (edited) return true;
    if (*value != before && ImGui::IsItemActive()) ImGui::MarkItemEdited(ImGui::GetItemID());
    return *value != before;
}

bool checkbox(const char* label, bool* v) {
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (window->SkipItems) {
        return false;
    }
    ImGuiContext& g = *GImGui;
    const ImGuiStyle& style = g.Style;
    const ImGuiID id = window->GetID(label);
    const char* labelEnd = ImGui::FindRenderedTextEnd(label);
    const ImVec2 labelSize = ImGui::CalcTextSize(label, labelEnd, false);

    const float squareSz = ImGui::GetFrameHeight();
    const ImVec2 pos = window->DC.CursorPos;
    const ImRect totalBb(
        pos, ImVec2(pos.x + squareSz + (labelSize.x > 0.0f ? style.ItemInnerSpacing.x + labelSize.x : 0.0f),
                    pos.y + labelSize.y + style.FramePadding.y * 2.0f));
    ImGui::ItemSize(totalBb, style.FramePadding.y);
    const bool isVisible = ImGui::ItemAdd(totalBb, id);
    const bool isMultiSelect = (g.LastItemData.ItemFlags & ImGuiItemFlags_IsMultiSelect) != 0;
    if (!isVisible) {
        if (!isMultiSelect || !g.BoxSelectState.UnclipMode || !g.BoxSelectState.UnclipRect.Overlaps(totalBb)) {
            return false;
        }
    }

    bool checked = *v;
    if (isMultiSelect) {
        ImGui::MultiSelectItemHeader(id, &checked, nullptr);
    }
    bool hovered, held;
    bool pressed = ImGui::ButtonBehavior(totalBb, id, &hovered, &held);
    if (isMultiSelect) {
        ImGui::MultiSelectItemFooter(id, &checked, &pressed, ImGuiMultiSelectFlags_CheckboxMode_);
    } else if (pressed) {
        checked = !checked;
    }
    if (*v != checked) {
        *v = checked;
        pressed = true;
        ImGui::MarkItemEdited(id);
    }

    const ImRect checkBb(pos, ImVec2(pos.x + squareSz, pos.y + squareSz));
    const bool mixedValue = (g.LastItemData.ItemFlags & ImGuiItemFlags_MixedValue) != 0;
    if (isVisible) {
        ImGui::RenderNavCursor(totalBb, id);
        bool navHere = g.NavWindow == window && g.NavId == id && g.NavCursorVisible;
        bool hot = hovered || held || navHere;
        ImVec2 p0(floorf(checkBb.Min.x), floorf(checkBb.Min.y));
        ImVec2 p1(floorf(checkBb.Min.x + squareSz), floorf(checkBb.Min.y + squareSz));
        int alpha = (int)roundf(255.0f * style.Alpha);
        if (alpha < 0) alpha = 0;
        if (alpha > 255) alpha = 255;
        ImU32 tint = IM_COL32(255, 255, 255, alpha);
        ImFontAtlasRect r;
        ImFontAtlasRectId rectId = checkboxRect(*v && !mixedValue, hot);
        if (rectId != ImFontAtlasRectId_Invalid && atlas()->GetCustomRect(rectId, &r)) {
            window->DrawList->AddImage(atlas()->TexRef, p0, p1, r.uv0, r.uv1, tint);
        } else {
            // Fallback when no RGBA32 font atlas texture is available yet.
            float step = squareSz / 13.0f;
            window->DrawList->AddRectFilled(p0, p1, IM_COL32(20, 20, 28, alpha));
            window->DrawList->AddRectFilled(ImVec2(p0.x + step, p0.y + step), ImVec2(p1.x - step, p1.y - step),
                                            hot ? IM_COL32(224, 224, 240, alpha) : IM_COL32(192, 192, 210, alpha));
            window->DrawList->AddRectFilled(ImVec2(p0.x + 2 * step, p0.y + 2 * step),
                                            ImVec2(p1.x - 2 * step, p1.y - 2 * step),
                                            hot ? IM_COL32(38, 38, 52, alpha) : IM_COL32(28, 28, 38, alpha));
            if (*v && !mixedValue) {
                ImGui::RenderCheckMark(window->DrawList, ImVec2(p0.x + 2 * step, p0.y + 2 * step),
                                       IM_COL32(248, 56, 56, alpha), squareSz - 4 * step);
            }
        }
        if (mixedValue) {
            float px = squareSz / 13.0f;
            window->DrawList->AddRectFilled(ImVec2(p0.x + 3 * px, p0.y + 5 * px),
                                            ImVec2(p1.x - 3 * px, p1.y - 5 * px), IM_COL32(56, 12, 16, alpha));
            window->DrawList->AddRectFilled(ImVec2(p0.x + 4 * px, p0.y + 6 * px),
                                            ImVec2(p1.x - 4 * px, p1.y - 6 * px), IM_COL32(248, 56, 56, alpha));
        }
    }
    const ImVec2 labelPos(checkBb.Max.x + style.ItemInnerSpacing.x, checkBb.Min.y + style.FramePadding.y);
    if (isVisible && labelSize.x > 0.0f) {
        ImGui::RenderText(labelPos, label, labelEnd, false);
    }
    return pressed;
}

// name: as drawComboItem's (flags and size are for a label alone).
static bool drawSelectable(const char* label, const char* name, bool selected, ImGuiSelectableFlags flags, ImVec2 size) {
    pushOptionText(selected);
    ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0, 0, 0, 0));
    bool pressed = name != nullptr ? wholeName(label, name, selected) : ImGui::Selectable(label, selected, flags, size);
    if (selected) {
        // The chosen one underlined too: magenta alone is hard to see on the game's red.
        ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(a.x, b.y), ImVec2(b.x, b.y + st.unit), IM_COL32(255, 48, 255, 255));
    }
    ImGui::PopStyleColor();
    popOptionText();
    return pressed;
}

bool selectable(const char* label, bool selected, ImGuiSelectableFlags flags, ImVec2 size) {
    return drawSelectable(label, nullptr, selected, flags, size);
}

bool selectableName(const char* name, int index, bool selected) {
    ImGui::PushID(index);
    bool pressed = drawSelectable((std::string("##") + name).c_str(), name, selected, 0, ImVec2(0, 0));
    ImGui::PopID();
    return pressed;
}

void focusWindow() {
#ifdef VERSION_JP
    ImGuiContext& g = *GImGui;
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    if (g.NavWindow != w || !g.NavId || !g.NavCursorVisible) return;
    ImRect r = ImGui::WindowRectRelToAbs(w, w->NavRectRel[g.NavLayer]);
    if (r.Max.y <= w->InnerClipRect.Min.y || r.Min.y >= w->InnerClipRect.Max.y) return;
    // As the game's band sits on its labels (updateCursorPolysLocation: from 2
    // left of and 2 above the label's text, 16 down): on the item's first line.
    float u = st.unit;
    selection(w->DrawList, ImVec2(r.Min.x - 2 * u, r.Min.y - 2 * u), ImVec2(r.Max.x + 2 * u, r.Min.y + 14 * u));
#endif
}

void selection(ImDrawList* dl, ImVec2 min, ImVec2 max) {
#ifdef VERSION_JP
    // The JP game's cursor band (drawMenu_348_cursor draws it only #if
    // VERSION_JP; the US game has none): initPrimitives_348_cursor's POLY_G4,
    // 0x80,0x80,0 at the top to black at the bottom, semi-transparent in
    // m128_drawMode's mode 0 (B/2 + F/2: alpha one half here), under two
    // LINE_F3 of 0,0x40,0 (top and right, left and bottom), opaque.
    ImU32 top = IM_COL32(0x80, 0x80, 0, 128), bottom = IM_COL32(0, 0, 0, 128), line = IM_COL32(0, 0x40, 0, 255);
    float u = st.unit;
    dl->AddRectFilledMultiColor(min, max, top, top, bottom, bottom);
    dl->AddRectFilled(min, ImVec2(max.x, min.y + u), line);
    dl->AddRectFilled(ImVec2(min.x, max.y - u), max, line);
    dl->AddRectFilled(min, ImVec2(min.x + u, max.y), line);
    dl->AddRectFilled(ImVec2(max.x - u, min.y), max, line);
#else
    (void)dl, (void)min, (void)max;
#endif
}

void sprite(ImDrawList* dl, int id, ImVec2 origin, ImU32 tint, float scale) {
    const Sprite* s = getSprite(id);
    ImFontAtlasRect r;
    if (s == nullptr || !atlas()->GetCustomRect(s->rect, &r)) {
        return;
    }
    float g = st.unit * scale;
    ImVec2 p0(origin.x - s->ox * g, origin.y - s->oy * g);
    dl->AddImage(atlas()->TexRef, p0, ImVec2(p0.x + s->w * g, p0.y + s->h * g), r.uv0, r.uv1, tint);
}

void spriteAt(ImDrawList* dl, int id, ImVec2 topLeft, ImU32 tint) {
    const Sprite* s = getSprite(id);
    if (s != nullptr) {
        sprite(dl, id, ImVec2(topLeft.x + s->ox * st.unit, topLeft.y + s->oy * st.unit), tint);
    }
}

ImVec2 spriteSize(int id) {
    const Sprite* s = getSprite(id);
    return s != nullptr ? ImVec2((float)s->w, (float)s->h) : ImVec2(0, 0);
}

// A sprite's picture over [p0, p1], mirrored top to bottom if flipY.
void spriteStretched(ImDrawList* dl, int id, ImVec2 p0, ImVec2 p1, bool flipY) {
    const Sprite* s = getSprite(id);
    ImFontAtlasRect r;
    if (s == nullptr || !atlas()->GetCustomRect(s->rect, &r)) {
        return;
    }
    dl->AddImage(atlas()->TexRef, p0, p1, ImVec2(r.uv0.x, flipY ? r.uv1.y : r.uv0.y),
                 ImVec2(r.uv1.x, flipY ? r.uv0.y : r.uv1.y));
}

void scrollBar(ImDrawList* dl, ImVec2 top, float height, float thumbTop, float thumbHeight) {
    float g = st.unit, w = 8 * g, cap = 8 * g;
    if (!st.native || spriteSize(SPRITE_TRACK_CAP).x == 0) {
        dl->AddRectFilled(top, ImVec2(top.x + 2 * g, top.y + height), IM_COL32(160, 160, 176, 160));
        dl->AddRectFilled(ImVec2(top.x, top.y + cap + thumbTop), ImVec2(top.x + 4 * g, top.y + cap + thumbTop + thumbHeight),
                          IM_COL32(200, 16, 16, 255));
        return;
    }
    // initMenuTiles6: the cap at the top, the edge stretched down from it,
    // the cap mirrored at the bottom; the thumb over the edge.
    spriteStretched(dl, SPRITE_TRACK_EDGE, ImVec2(top.x, top.y + cap), ImVec2(top.x + w, top.y + height - cap), false);
    spriteStretched(dl, SPRITE_TRACK_CAP, top, ImVec2(top.x + w, top.y + cap), false);
    spriteStretched(dl, SPRITE_TRACK_CAP, ImVec2(top.x, top.y + height - cap), ImVec2(top.x + w, top.y + height), true);
    spriteStretched(dl, SPRITE_THUMB, ImVec2(top.x, top.y + cap + thumbTop),
                    ImVec2(top.x + w, top.y + cap + thumbTop + thumbHeight), false);
}

void pointer(ImDrawList* dl, ImVec2 at) {
    // updateMenuPointerGlyph: frames 4 down to 0, one every 6 vblanks.
    int frame = 4 - (int)(st.frames / 6 % 5);
    if (st.native) {
        sprite(dl, SPRITE_POINTER + frame, at);
        return;
    }
    float g = st.unit;
    dl->AddTriangleFilled(at, ImVec2(at.x + 7 * g, at.y + 5 * g), ImVec2(at.x, at.y + 10 * g), IM_COL32(220, 80, 90, 255));
}

static void drawDialogArrow(ImDrawList* dl, ImVec2 center, bool up, bool animate) {
    float g = st.unit;
    int frame = animate ? 4 - (int)(st.frames / 6 % 5) : 4;
    if (st.native) {
        const Sprite* s = getSprite(SPRITE_POINTER + frame);
        ImFontAtlasRect r;
        if (s != nullptr && atlas()->GetCustomRect(s->rect, &r)) {
            // SPRITE_POINTER points right (w x h = 8 x 11); rotate 90 deg CCW for
            // up or 90 deg CW for down so it matches the game's dialog continue arrow.
            float hw = (s->h * g) * 0.5f;
            float hh = (s->w * g) * 0.5f;
            ImVec2 p1(floorf(center.x - hw), floorf(center.y - hh));
            ImVec2 p2(p1.x + s->h * g, p1.y);
            ImVec2 p3(p1.x + s->h * g, p1.y + s->w * g);
            ImVec2 p4(p1.x, p1.y + s->w * g);
            ImVec2 uvTL(r.uv0.x, r.uv0.y), uvTR(r.uv1.x, r.uv0.y);
            ImVec2 uvBR(r.uv1.x, r.uv1.y), uvBL(r.uv0.x, r.uv1.y);
            if (up) {
                dl->AddImageQuad(atlas()->TexRef, p1, p2, p3, p4, uvTR, uvBR, uvBL, uvTL);
            } else {
                dl->AddImageQuad(atlas()->TexRef, p1, p2, p3, p4, uvBL, uvTL, uvTR, uvBR);
            }
            return;
        }
    }
    ImU32 col = IM_COL32(220, 80, 90, 255);
    if (up) {
        dl->AddTriangleFilled(ImVec2(center.x, center.y - 4 * g), ImVec2(center.x - 5 * g, center.y + 3 * g),
                              ImVec2(center.x + 5 * g, center.y + 3 * g), col);
    } else {
        dl->AddTriangleFilled(ImVec2(center.x, center.y + 4 * g), ImVec2(center.x - 5 * g, center.y - 3 * g),
                              ImVec2(center.x + 5 * g, center.y - 3 * g), col);
    }
}

void scrollArrow(ImDrawList* dl, ImVec2 center, bool up) {
    drawDialogArrow(dl, center, up, true);
}

void setRowAvail(float avail) {
    st.rowAvail = avail > 0.0f ? avail : 0.0f;
}

void setRowFit(float (*fn)(float need, bool steady)) {
    st.rowFit = fn;
}

float valueWidth() {
    if (st.rowAvail > 0.0f) return st.rowAvail;
    float avail = ImGui::GetContentRegionAvail().x;
    float want = 220.0f * st.unit * std::max(1.0f, fontScale());
    return avail > 0.0f && avail < want ? avail : want;
}

// A dropdown's list longer than it shows scrolls a whole row at a time, as the game's lists do: the
// scroll its window's Begin is about to take (the cursor's row brought into view, the wheel, the
// scroll bar) rounded to a row, so no row stands half in view against the frame (its inside clips
// one: beginCombo). Not on the frame it opens on (its size and scroll are not its own yet).
static void wholeRows(ImGuiWindow* list, float pitch) {
    if (list == nullptr || !list->WasActive || pitch <= 0.0f) return;
    float next = list->Scroll.y;
    if (list->ScrollTarget.y < FLT_MAX) {
        float deco = list->DecoOuterSizeY1 + list->DecoInnerSizeY1 + list->DecoOuterSizeY2;
        next = list->ScrollTarget.y - list->ScrollTargetCenterRatio.y * (list->SizeFull.y - deco);
    }
    float rows = fmaxf(0.0f, roundf(next / pitch) * pitch);
    if (rows == list->Scroll.y && list->ScrollTarget.y == FLT_MAX) return;
    list->ScrollTarget.y = rows; // (Begin keeps it within the list)
    list->ScrollTargetCenterRatio.y = 0.0f;
    list->ScrollTargetEdgeSnapDist.y = 0.0f;
}

bool beginCombo(const char* id, const char* preview, ImGuiComboFlags flags, float width) {
    if (st.words != nullptr) return rowValue(preview, ImGui::FindRenderedTextEnd(preview)); // (open: its choices follow)
    ImGuiWindow* win = ImGui::GetCurrentWindow();
    if (width <= 0.0f) {
        width = valueWidth();
        if (!win->SkipItems && st.rowFit != nullptr && preview != nullptr && preview[0] != '\0') {
            const ImGuiStyle& s = ImGui::GetStyle();
            const float h = ImGui::GetFrameHeight();
            const bool showArrow = (flags & ImGuiComboFlags_NoArrowButton) == 0;
            const float arrowW = showArrow ? std::max(h, 15.0f * st.unit) : 0.0f;
            const char* end = ImGui::FindRenderedTextEnd(preview);
            const float need = ceilf(ImGui::CalcTextSize(preview, end).x) + s.FramePadding.x * 2.0f + arrowW;
            if (need > width) {
                width = st.rowFit(need, false);
                win = ImGui::GetCurrentWindow();
            }
        }
    }
    float w = IM_TRUNC(width);
    ImGui::SetNextItemWidth(w);
    const ImGuiID comboId = win->GetID(id);
    const ImGuiID popupId = ImHashStr("##ComboPopup", 0, comboId);
    if (ImGui::IsPopupOpen(popupId, ImGuiPopupFlags_None)) {
        // Its list open: ImGui's window for a dropdown at this depth (BeginCombo's ids and names).
        char name[16];
        ImFormatString(name, IM_COUNTOF(name), "##Combo_%02d", GImGui->BeginComboDepth);
        wholeRows(ImGui::FindWindowByName(name), ImGui::GetTextLineHeightWithSpacing());
    }
    bool skip = win->SkipItems;
    if (!skip && consumeRowTap() && !(GImGui->CurrentItemFlags & ImGuiItemFlags_Disabled)) {
        if (!ImGui::IsPopupOpen(popupId, ImGuiPopupFlags_None))
            ImGui::OpenPopupEx(popupId, ImGuiPopupFlags_None);
        ImGui::SetFocusID(comboId, win);
    }
    ImVec2 pos = win->DC.CursorPos;
    ImDrawList* dl = win->DrawList;
    float h = ImGui::GetFrameHeight();
    float u = st.unit;
    ImVec4 popupBg = st.native ? ImVec4(0, 0, 0, 0)
                               : (darkWindows() ? ImVec4(0.10f, 0.10f, 0.13f, 1.0f) : ImVec4(0.16f, 0.16f, 0.21f, 1.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f * u, 6.0f * u));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, st.native ? 0.0f : u);
    ImGui::PushStyleColor(ImGuiCol_PopupBg, popupBg);
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.68f, 0.68f, 0.85f, 0.85f));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, ImVec4(0, 0, 0, 0));
    bool open = ImGui::BeginCombo(id, "", flags | ImGuiComboFlags_NoArrowButton);
    ImGui::PopStyleColor(5);
    ImGui::PopStyleVar(2);
    if (!skip) {
        bool hot = open || ImGui::IsItemHovered() || ImGui::IsItemFocused();
        bool showArrow = (flags & ImGuiComboFlags_NoArrowButton) == 0;
        float arrowW = showArrow ? std::max(h, 15.0f * u) : 0.0f;
        if (showArrow && w >= arrowW) {
            drawDialogArrow(dl, ImVec2(pos.x + w - arrowW * 0.5f, pos.y + h * 0.5f), open, hot);
        }
        if (preview != nullptr && preview[0] != '\0') {
            const ImGuiStyle& s = ImGui::GetStyle();
            ImVec2 a(pos.x + s.FramePadding.x, pos.y + s.FramePadding.y);
            ImVec2 b(pos.x + w - arrowW - s.FramePadding.x, pos.y + h);
            const char* end = ImGui::FindRenderedTextEnd(preview);
            float tw = ImGui::CalcTextSize(preview, end).x;
            // At the right; a value longer than the box shows from its start.
            float x = b.x - tw < a.x ? a.x : b.x - tw;
            bool purple = hot || changedValue();
            ImFont* font = purple && st.optionFont ? st.optionFont : ImGui::GetFont();
            ImU32 col = purple ? (st.optionFont ? IM_COL32_WHITE : IM_COL32(255, 48, 255, 255))
                               : ImGui::GetColorU32(ImGuiCol_Text);
            dl->PushClipRect(ImVec2(a.x, pos.y), b, true);
            dl->AddText(font, ImGui::GetFontSize(), ImVec2(x, a.y), col, preview, end);
            dl->PopClipRect();
        }
    }
    if (open) {
        frameWindow();
        ImGuiWindow* list = ImGui::GetCurrentWindow();
        setComboCursor(list);
        // Its rows inside the frame: ImGui clips a window's contents at its edges, where the
        // frame's line is, so a row scrolled partly in would show over it (the padding above and
        // below the rows). Half a row gap each side: a whole row's outline stays.
        float gap = ImGui::GetStyle().ItemSpacing.y * 0.5f;
        ImGui::PushClipRect(ImVec2(list->InnerClipRect.Min.x, list->InnerRect.Min.y + list->WindowPadding.y - gap),
                            ImVec2(list->InnerClipRect.Max.x, list->InnerRect.Max.y - list->WindowPadding.y + gap),
                            true);
        ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(0, 0, 0, 0));
    }
    return open;
}

void endCombo() {
    if (st.words != nullptr) return;
    st.comboCursor = 0;
    ImGui::PopStyleColor(3);
    ImGui::PopClipRect();
    ImGui::EndCombo();
}

// A settings row's label (options.cpp): the pointer goes left of it when the
// cursor is on that row's control. Set each frame, used once by endFrame.
struct PointerRow {
    ImGuiWindow* window;
    float x, y0, y1, labelY;
} pointerRowNow;

void pointerRow(ImGuiWindow* w, float x, float y0, float y1, float labelY) {
    pointerRowNow = {w, x, y0, y1, labelY};
}

void pointerColumn(float x) {
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    ImRect r = ImGui::WindowRectRelToAbs(w, w->NavRectRel[ImGuiNavLayer_Main]);
    pointerRow(w, x, r.Min.y, r.Max.y);
}

void endFrame(ImGuiID skipWindow) {
    st.frames++;
    PointerRow rowAt = pointerRowNow;
    pointerRowNow = {};
    ImGuiContext& g = *GImGui;
    ImGuiWindow* w = g.NavWindow;
    if (w == nullptr || g.NavId == 0 || !g.NavCursorVisible || w->ID == skipWindow || hidesContents(w->DrawList) ||
        w->Hidden) {
        return;
    }
    ImRect r = ImGui::WindowRectRelToAbs(w, w->NavRectRel[g.NavLayer]);
    float u = st.unit;
    const ImRect& clip = w->InnerClipRect;
    // Where the game's item list has it (updateMenuPointerGlyph mode 1: 16
    // left of the name, 3 below its top; setupItemMenuPage), on the item's
    // first line; in a pane, inside it (an item as wide as the pane has it
    // over its own left end); a popup's beside it. Not for an item scrolled
    // away.
    bool popup = (w->Flags & ImGuiWindowFlags_Popup) != 0;
    float x = r.Min.x - 16 * u, y = r.Min.y;
    if (!popup && rowAt.window == w && r.GetCenter().y >= rowAt.y0 && r.GetCenter().y < rowAt.y1) {
        x = rowAt.x - 12 * u;
        if (rowAt.labelY >= clip.Min.y) y = rowAt.labelY; // (a label scrolled out: by its control)
    }
    if (!popup && x < clip.Min.x + u) {
        x = clip.Min.x + u;
    }
    ImVec2 at(x, y + 3 * u);
    if (r.Max.y <= clip.Min.y || r.Min.y >= clip.Max.y) {
        return;
    }
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    dl->PushClipRect(ImVec2(clip.Min.x - 18 * u, clip.Min.y), clip.Max, false);
    pointer(dl, at);
    dl->PopClipRect();
}

} // namespace skin
