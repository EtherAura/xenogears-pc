// The lines on the screen in the second language (system/secondtext.h;
// xg-htn.63.8.3), drawn over the game's own windows while its key or button is
// held: a window stays as it is but for the game's letters, whose places take
// the colours around them, and there stands the page in the printer's own
// letters and colours. (A flat panel instead where the picture can't be read.)
// All that is changed in a copy of the game's picture, which the window shows
// in its place, so the filter, the TV's colours and a shader are the same on it.
// The game stands still meanwhile (menu.cpp runs this as one of its screens).
//
// A line of several pages turns them by itself, or with Left and Right; "2/3" between two
// arrows at the frame's lower right.

#include "secondtext_controls.h"
#include "secondtext_layout.h"

#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>

#include "assets.h"
#include "gpu/gpu.h"
#include "imgui.h"
#include "imgui_internal.h" // RegisterUserTexture: the page's picture
#include "menu.h"
#include "skin.h"

extern "C" {
#include "gpu/displayread.h"
#include "system/secondtext_ground.h"
}

namespace menu {

namespace {

constexpr int TEX_W = (SECOND_PAGE_WIDTH + 3) * 4, TEX_H = SECOND_PAGE_ROWS * BACKLOG_LINE;
constexpr int GROUND_W = 336, GROUND_H = 240, HAND = 16;

// A picture of this screen's own, painted by the processor.
struct Picture {
    ImTextureData* tex = nullptr;
    bool registered = false;

    // Its pixels, emptied.
    uint32_t* begin(int w, int h) {
        if (tex == nullptr) {
            tex = IM_NEW(ImTextureData)();
            tex->Create(ImTextureFormat_RGBA32, w, h);
        }
        memset(tex->GetPixels(), 0, (size_t)w * h * 4);
        return (uint32_t*)tex->GetPixels();
    }
    void end() {
        if (tex->Status == ImTextureStatus_OK) {
            ImTextureRect all = {0, 0, (unsigned short)tex->Width, (unsigned short)tex->Height};
            tex->Updates.push_back(all);
            tex->UpdateRect = all;
            tex->SetStatus(ImTextureStatus_WantUpdates);
        } else if (tex->Status != ImTextureStatus_WantCreate && tex->Status != ImTextureStatus_WantUpdates) {
            tex->SetStatus(ImTextureStatus_WantCreate);
        }
        if (!registered) {
            ImGui::RegisterUserTexture(tex);
            registered = true;
        }
    }
    ImTextureRef ref() const {
        ImTextureRef r;
        r._TexData = tex;
        return r;
    }
};

// A window on the screen.
struct Shown {
    uint64_t openedAt; // ns: since then its pages turn
    int first;         // from this one
    int drawn;         // the page that stands there
    int rows, width, left;
    bool small;        // this page needs smaller letters
    bool own;          // the game's window stays as it is under the letters (ground)
    bool over;         // the letters are drawn over the picture, not in it
    std::vector<uint32_t> letters, hand;
    Picture lettersOver, handOver;
};

DisplayPicture picture; // the screen without the game's letters
DisplayPicture changed; // and with those of the second language

SecondView view[SECOND_WINDOWS];
Shown shown[SECOND_WINDOWS];
int windows;
int turned; // Left (-1) or Right (1) held

// Left and Right turn the pages by hand.
int turning() {
    const bool left = padHeld("left") || keyIsHeld(SDL_SCANCODE_LEFT), right = padHeld("right") || keyIsHeld(SDL_SCANCODE_RIGHT);
    return (int)right - (int)left;
}

// For what is drawn over the picture, with the TV's colours.
void cover(Picture& to, int w, int h, const std::vector<uint32_t>& from) {
    uint32_t* px = to.begin(w, h);
    uint32_t last = 0, shown = 0;
    for (size_t i = 0; i < from.size(); i++) {
        if (from[i] == 0) continue;
        if (from[i] != last) shown = displayColor(last = from[i]);
        px[i] = shown;
    }
    to.end();
}

void paint(const SecondView& v, Shown& s, int page) {
    s.letters.assign((size_t)TEX_W * TEX_H, 0);
    BacklogEntry e;
    gtPagesDraw(&v.pages, page, &e);
    s.rows = e.rows;
    s.width = e.width;
    for (int row = 0; row < e.rows; row++) {
        const bool chosen = page == v.chosenPage && row >= v.chosenRow && row <= v.chosenEnd;
        const uint32_t body = assets::rgba(chosen ? v.chosenBody : v.body, false) | 0xFF000000u;
        const uint32_t outline = assets::rgba(chosen ? v.chosenOutline : v.outline, false) | 0xFF000000u;
        for (int y = row * BACKLOG_LINE; y < (row + 1) * BACKLOG_LINE; y++) {
            const uint8_t* src = e.pixels + (size_t)y * e.stride;
            for (int x = 0; x < e.width; x++) {
                if (src[x] != 0) s.letters[(size_t)y * TEX_W + x] = src[x] & 1 ? body : outline;
            }
        }
    }
    s.small = v.pages.pages[page].small;
    s.left = secondTextLeft(&v.window, s.small, s.width);
    s.over = !s.own || (s.small && picture.n % 3 != 0); // else no whole pixels of the picture's for them
    if (s.over) {
        cover(s.lettersOver, TEX_W, TEX_H, s.letters);
        if (page == v.chosenPage && !s.hand.empty()) cover(s.handOver, HAND, HAND, s.hand);
    }
    s.drawn = page;
}

// No memory for the pictures (at sixteen times its size one takes 130 MB), or the screen has another size now: the
// letters stand on a flat panel, as where the picture can't be read.
void flat() {
    free(picture.px);
    free(changed.px);
    picture = changed = {};
    for (int i = 0; i < windows; i++) {
        Shown& s = shown[i];
        s.own = false;
        s.over = true;
        s.drawn = -1;
    }
}

// The window as the screen has it, but with the ground around them where the game's letters stand.
bool ground(const SecondWindow& w, const uint16_t* vram) {
    int width, height;
    secondGroundSize(&w, &width, &height);
    if (width <= 0 || height <= 0 || width > GROUND_W || height > GROUND_H) return false;
    std::vector<uint32_t> px((size_t)width * height);
    std::vector<uint8_t> mask((size_t)width * height);
    secondGroundTake(&picture, w.left, w.top, width, height, px.data());
    if (!secondGroundMake(&w, vram, px.data(), mask.data(), width, height)) return false;
    secondGroundPut(&picture, w.left, w.top, width, height, px.data(), mask.data());
    return true;
}

// Where the hand stands beside the chosen line.
void handAt(const SecondView& v, const Shown& s, float* left, float* top) {
    const SecondWindow& w = v.window;
    *left = (float)s.left + (float)(w.hand.x - w.x) * secondTextSize(s.small);
    *top = secondTextRowTop(&w, s.small, v.chosenRow);
}

// The page's letters in the picture.
void put(const DisplayPicture& to, const SecondView& v, const Shown& s) {
    const SecondWindow& w = v.window;
    const SecondRect box = secondTextPanel(&w);
    const int step = s.small ? to.n / 3 * 2 : to.n;
    const auto x = [&](float at) { return (int)lroundf((at + (float)to.left) * (float)to.n); };
    const auto y = [&](float at) { return (int)lroundf((at + (float)to.top) * (float)to.n); };
    for (int row = 0; row < s.rows; row++) {
        secondGroundDraw(&to, x((float)s.left), y(secondTextRowTop(&w, s.small, row)), step, &s.letters[(size_t)row * BACKLOG_LINE * TEX_W],
                         TEX_W, s.width, BACKLOG_LINE, box.left, box.top, box.right, box.bottom);
    }
    if (s.drawn == v.chosenPage && w.hand.w > 0) {
        float left, top;
        handAt(v, s, &left, &top);
        secondGroundDraw(&to, x(left), y(top), step, s.hand.data(), HAND, w.hand.w, w.hand.h, box.left, box.top, box.right, box.bottom);
    }
}

// A box of the game's picture in the window's pixels.
bool place(float left, float top, float right, float bottom, ImVec2* min, ImVec2* max) {
    return presentDisplayToWindow(left, top, &min->x, &min->y) && presentDisplayToWindow(right, bottom, &max->x, &max->y);
}

void sampler(ImDrawList* dl, bool sharp) {
    const ImGuiPlatformIO& pio = ImGui::GetPlatformIO();
    const ImDrawCallback set = sharp ? pio.DrawCallback_SetSamplerNearest : pio.DrawCallback_SetSamplerLinear;
    if (set != nullptr) dl->AddCallback(set, nullptr);
}

void drawWindow(ImDrawList* dl, const SecondView& v, const Shown& s, int page) {
    const SecondWindow& w = v.window;
    const SecondRect panel = secondTextPanel(&w);
    ImVec2 min, max, a, b;
    if (panel.right <= panel.left || panel.bottom <= panel.top || // a state's window may say anything
        !place((float)panel.left, (float)panel.top, (float)panel.right, (float)panel.bottom, &min, &max)) return;
    const float pixel = (max.y - min.y) / (float)(panel.bottom - panel.top);
    const ImU32 dark = displayColor(IM_COL32(24, 28, 44, 255));
    if (!s.own) dl->AddRectFilled(min, max, dark);
    if (s.over) {
        dl->PushClipRect(min, max, true);
        // Whole texels, as the game's own letters; the small ones only where theirs are whole as well.
        const float size = secondTextSize(s.small), texel = pixel * size;
        sampler(dl, !s.small || fabsf(texel - roundf(texel)) < 0.05f);
        for (int row = 0; row < s.rows; row++) {
            const float top = secondTextRowTop(&w, s.small, row);
            if (!place((float)s.left, top, (float)s.left + (float)s.width * size, top + (float)BACKLOG_LINE * size, &a, &b)) continue;
            dl->AddImage(s.lettersOver.ref(), a, b, ImVec2(0, (float)(row * BACKLOG_LINE) / TEX_H),
                         ImVec2((float)s.width / TEX_W, (float)((row + 1) * BACKLOG_LINE) / TEX_H));
        }
        if (page == v.chosenPage && w.hand.w > 0) {
            float left, top;
            handAt(v, s, &left, &top);
            if (place(left, top, left + (float)w.hand.w * size, top + (float)w.hand.h * size, &a, &b)) {
                dl->AddImage(s.handOver.ref(), a, b, ImVec2(0, 0), ImVec2((float)w.hand.w / HAND, (float)w.hand.h / HAND));
            }
        }
        sampler(dl, false);
        dl->PopClipRect();
    }
    ImFont* font = skin::dialogueFont();
    if (v.pages.count > 1 && !w.boxless && font != nullptr) {
        char label[24];
        snprintf(label, sizeof label, "%d/%d", page + 1, v.pages.count);
        const float letters = (float)SECOND_COUNT_LETTERS * pixel;
        const ImVec2 text = font->CalcTextSizeA(letters, FLT_MAX, 0, label);
        const SecondRect box = secondTextCount(&w, (int)(text.x / pixel) + 1 + 2 * SECOND_ARROW);
        if (place((float)box.left, (float)box.top, (float)box.right, (float)box.bottom, &a, &b)) {
            const ImU32 light = displayColor(IM_COL32(239, 239, 239, 255)); // the frame's
            const ImVec2 middle((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
            dl->AddRectFilled(a, b, dark);
            dl->AddRect(a, b, light, 0.0f, pixel);
            dl->AddText(font, letters, ImVec2(middle.x - text.x * 0.5f, middle.y - text.y * 0.5f), light, label);
            // An arrow on each side, for the buttons that turn: three pixels wide, five high.
            const float high = 2.5f * pixel, wide = 3 * pixel, edge = 2.5f * pixel;
            dl->AddTriangleFilled(ImVec2(a.x + edge, middle.y), ImVec2(a.x + edge + wide, middle.y + high),
                                  ImVec2(a.x + edge + wide, middle.y - high), light);
            dl->AddTriangleFilled(ImVec2(b.x - edge, middle.y), ImVec2(b.x - edge - wide, middle.y - high),
                                  ImVec2(b.x - edge - wide, middle.y + high), light);
        }
    }
}

} // namespace

bool secondTextBegin() {
    if (!secondTextControlHeld() || !secondTextReady() || (windows = secondTextOpen(view, displayThirds())) == 0) return false;
    std::vector<uint16_t> vram(1024 * 512);
    gpuReadVram(vram.data());
    changed = {};
    if (displayPictureRead(&picture)) {
        changed = picture;
        changed.px = (uint32_t*)malloc((size_t)picture.w * picture.h * sizeof *changed.px);
        if (changed.px == nullptr) {
            free(picture.px);
            picture = {};
        }
    }
    const bool read = picture.px != nullptr;
    displayPictureMissed(); // an earlier hold's
    for (int i = 0; i < windows; i++) {
        SecondWindow& w = view[i].window;
        Shown& s = shown[i];
        s.openedAt = SDL_GetTicksNS();
        s.first = view[i].first;
        s.drawn = -1;
        s.hand.clear();
        s.own = read && ground(w, vram.data());
        if (view[i].chosenPage < 0 || w.hand.w <= 0) continue;
        if (w.hand.w > HAND || w.hand.h > HAND || w.hand.h <= 0) { // a state's window may say anything
            w.hand.w = 0;
            continue;
        }
        std::vector<uint32_t> hand((size_t)w.hand.w * w.hand.h);
        secondGroundHand(&w, vram.data(), hand.data());
        s.hand.assign((size_t)HAND * HAND, 0);
        for (int y = 0; y < w.hand.h; y++) memcpy(&s.hand[(size_t)y * HAND], &hand[(size_t)y * w.hand.w], (size_t)w.hand.w * 4);
    }
    turned = turning(); // held before: no press
    return true;
}

bool drawSecondText() {
    if (!secondTextControlHeld()) return true;
    const int turn = turning(), by = turn != turned ? turn : 0;
    turned = turn;
    if (picture.px != nullptr && displayPictureMissed()) flat();
    int pages[SECOND_WINDOWS];
    bool turns = false;
    for (int i = 0; i < windows; i++) {
        const SecondView& v = view[i];
        Shown& s = shown[i];
        int page = gtPagesAt(&v.pages, s.first, (double)(SDL_GetTicksNS() - s.openedAt) * 1e-9);
        if (by != 0 && v.pages.count > 1) {
            page = s.first = (page + by + v.pages.count) % v.pages.count;
            s.openedAt = SDL_GetTicksNS(); // and its whole time to read
        }
        pages[i] = page;
        if (page == s.drawn) continue;
        paint(v, s, page);
        turns = true;
    }
    if (picture.px != nullptr) {
        if (turns) {
            static uint32_t id;
            if (++id == 0) id = 1;
            changed.id = id;
            memcpy(changed.px, picture.px, (size_t)picture.w * picture.h * sizeof *changed.px);
            for (int i = 0; i < windows; i++) {
                if (!shown[i].over) put(changed, view[i], shown[i]);
            }
        }
        displayPictureShow(&changed);
    }
    for (int i = 0; i < windows; i++) drawWindow(ImGui::GetForegroundDrawList(), view[i], shown[i], pages[i]);
    return false;
}

void secondTextEnd() {
    free(picture.px);
    free(changed.px);
    picture = changed = {};
}

} // namespace menu
