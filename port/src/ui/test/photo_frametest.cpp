// A photo's frame and caption (ui/photo_frame.h) as draw lists: the game's window and letters (skin.cpp) with pictures
// of our own and the real words of every language, but no disc, window or graphics device.
#include "ui/assets.h"
#include "ui/l10n.h"
#include "ui/photo_frame.h"
#include "ui/photo_panel.h"
#include "ui/place_names.h"
#include "ui/sfx.h"
#include "ui/skin.h"
#include "ui/test/list_text.h"
#include "pc_arena.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

static int checks, failures;
#include "test/check.h"
#include "test/env.h"

extern "C" {
int cdDiscSectorCount(void) { return 1; }
int textureReplacementsShown(void) { return 0; }
int textureCelScale(int) { return 0; }
int textureCelCount(int) { return 0; }
int textureUseGlyphs(int) { return 0; }
int textureGlyphSmooth(void) { return 0; }
uint64_t textureCelGeneration(void) { return 0; }
uint64_t texturePackGeneration(void) { return 0; }
uint64_t textureGlyphKey(const uint8_t*, int, int, int) { return 0; }
int texturePackGlyph(uint64_t, int, int, int, const uint8_t**, int*) { return 0; }
int textureHDGlyph(uint64_t, int, int, int, const uint8_t**, int*) { return 0; }
int padActionGlyph(const char*) { return -1; }
int padInputGlyph(int) { return -1; }
int presentPictureRect(int*) { return 0; }
int gpuTextureField(void) { return 0; }
int32_t g_playTimeInVsync;
int pcVersusSession(void) { return PC_VERSUS_IDLE; }
int pcArenaRosterActive(void) { return 0; }
}
void sfx::play(sfx::Sound) {}
unsigned photo::hints(const Hint*, int, ImVec2, float, float) { return 0; }

namespace assets {
bool load(const char*) { return true; }
Image vramImage(int, int, int, int, int, int, int, int w, int h, bool, int) {
    Image im;
    im.w = w;
    im.h = h;
    im.rgba = (uint32_t*)calloc(size_t(w * h), 4);
    return im;
}
Image sprite(int, bool, int) { return {}; }
int facePictureU(int) { return 0; }
int fallbackFontCode(uint32_t) { return -1; }
int fontCode(uint32_t c) { return int(c); }
// The game's cells: 8 pixels for our alphabet, 12 for kana and kanji. All outline but for one pixel.
bool fontGlyph(int code, uint8_t px[13][14], int* advance, uint8_t*) {
    *advance = code < 0x1100 ? 8 : 12;
    const bool blank = code == ' ' || code == 0xA0 || code == 0x3000;
    memset(px, blank ? 0 : 2, 13 * 14);
    if (!blank) px[6][4] = 1;
    return true;
}
constexpr uint32_t OUTLINE = IM_COL32(0, 0, 128, 255);
void fontColors(uint16_t* body, uint16_t* outline) { *body = 1, *outline = 2; }
uint32_t rgba(uint16_t color, bool) { return color == 1 ? IM_COL32_WHITE : OUTLINE; }
} // namespace assets

static const int none = photo::FRAME_NONE, white = photo::FRAME_WHITE, bars = photo::FRAME_BARS,
                 window = photo::FRAME_WINDOW;
static const photo::Caption both{"Lahan Village, 3:42", "Our first evening"};

struct Drawn {
    std::vector<ImDrawVert> points;
    std::vector<TextRow> rows;
    float top; // of the caption's window

    // The plain rectangles of a colour.
    std::vector<ImRect> filled(ImU32 color) const {
        std::vector<ImRect> found;
        for (size_t i = 0; i + 3 < points.size(); i += 4)
            if (points[i].col == color && points[i].uv.x == points[i + 2].uv.x && points[i].uv.y == points[i + 2].uv.y)
                found.push_back(ImRect(points[i].pos, points[i + 2].pos));
        return found;
    }
};

static Drawn draw(ImVec2 size, ImVec2 screen, int frame, const photo::Caption& caption) {
    ImFontAtlas* atlas = ImGui::GetIO().Fonts;
    ImGui::NewFrame(); // lets letters of other sizes go
    ImGui::EndFrame();
    ImDrawList list(ImGui::GetDrawListSharedData());
    float top = 0;
    for (int pass = 0; pass < 2; pass++) { // the first makes the letters
        list._ResetForNewFrame();
        list.PushTexture(atlas->TexRef);
        list.PushClipRect(ImVec2(0, 0), size, false);
        top = photo::frameDraw(&list, ImVec2(0, 0), size, screen, frame, caption);
        finishTextures();
    }
    return {{list.VtxBuffer.begin(), list.VtxBuffer.end()}, listText(list), top};
}
static Drawn draw(ImVec2 screen, int frame, const photo::Caption& caption) {
    return draw(screen, screen, frame, caption);
}

static bool inside(const Drawn& d, ImVec2 size) {
    for (const ImDrawVert& p : d.points)
        if (p.pos.x < 0 || p.pos.y < 0 || p.pos.x > size.x || p.pos.y > size.y) return false;
    return true;
}
static bool share(float length, float whole, float wanted) { return std::fabs(length - whole * wanted) <= 1; }

// 4:3, 16:9, 21:9, 32:9, a tall window, a small one, and sizes that don't divide evenly.
static const ImVec2 screens[] = {{640, 480},   {1440, 1080}, {1920, 1080}, {2520, 1080}, {3840, 1080},
                                 {1080, 1920}, {320, 240},   {1283, 719},  {853, 641}};

static void sameLayout() {
    const photo::Caption captions[] = {{"", ""}, {both.first, ""}, {"", both.second}, both};
    for (ImVec2 screen : screens)
        for (int frame = none; frame < photo::FRAME_COUNT; frame++)
            for (const photo::Caption& caption : captions) {
                const Drawn once = draw(screen, frame, caption);
                EXPECT(inside(once, screen));
                EXPECT(once.rows.size() == size_t(!caption.first.empty()) + size_t(!caption.second.empty()));
                EXPECT((frame == none && once.rows.empty()) == once.points.empty() || frame == bars);
                for (int times : {2, 4}) {
                    const Drawn more = draw(ImVec2(screen.x * times, screen.y * times), screen, frame, caption);
                    bool same = more.points.size() == once.points.size();
                    for (size_t i = 0; same && i < once.points.size(); i++) {
                        const ImVec2 a = once.points[i].pos, b = more.points[i].pos;
                        same = b.x == times * a.x && b.y == times * a.y;
                    }
                    EXPECTF(same, "%gx%g, frame %d, %d times", screen.x, screen.y, frame, times);
                }
            }
}

static void whiteBorder() {
    for (ImVec2 screen : screens)
        for (const photo::Caption& caption : {photo::Caption{}, both}) {
            const auto paper = draw(screen, white, caption).filled(IM_COL32_WHITE);
            EXPECT(paper.size() == 4);
            if (paper.size() != 4) continue;
            const float edge = paper[0].Max.y;
            EXPECT(share(edge, std::min(screen.x, screen.y), .03f));
            EXPECT(paper[0].Min.x == 0 && paper[0].Min.y == 0 && paper[0].Max.x == screen.x);
            EXPECT(paper[1].Min.x == 0 && paper[1].Max.x == edge && paper[2].Min.x == screen.x - edge);
            EXPECT(paper[2].Max.x == screen.x && paper[3].Min.y == screen.y - edge && paper[3].Max.y == screen.y);
        }
}

static void blackBars() {
    for (ImVec2 screen : screens) {
        const auto black = draw(screen, bars, both).filled(IM_COL32_BLACK);
        const bool wide = screen.x > 2.3f * screen.y;
        EXPECT(black.size() == (wide ? 0 : 2) && (!wide || draw(screen, bars, {}).points.empty()));
        if (black.size() != 2) continue;
        EXPECT(std::fabs((black[1].Min.y - black[0].Max.y) - screen.x / 2.39f) <= 2);
        EXPECT(black[0].Min.y == 0 && black[1].Max.y == screen.y && black[0].GetWidth() == screen.x);
    }
}

static void gameWindow() {
    for (ImVec2 screen : screens) {
        ImRect border(ImVec2(FLT_MAX, FLT_MAX), ImVec2(-FLT_MAX, -FLT_MAX));
        for (const ImDrawVert& p : draw(screen, window, {}).points) border.Add(p.pos);
        EXPECT(border.Min.x == 0 && border.Min.y == 0 && border.Max.x == screen.x && border.Max.y == screen.y);
    }
}

// With every frame the same small window, at the lower left of what the frame leaves free.
static void captionWindow() {
    const ImU32 grey = IM_COL32(0x68, 0x68, 0x68, 128);
    const std::string line(60, 'W');
    for (ImVec2 screen : screens)
        for (int frame = none; frame < photo::FRAME_COUNT; frame++) {
            const Drawn empty = draw(screen, frame, {});
            EXPECT(empty.filled(grey).empty() && empty.top == FLT_MAX);
            ImRect left(ImVec2(0, 0), screen);
            const auto paper = empty.filled(IM_COL32_WHITE), black = empty.filled(IM_COL32_BLACK);
            if (paper.size() == 4) left = ImRect(paper[1].Max.x, paper[0].Max.y, paper[2].Min.x, paper[3].Min.y);
            if (black.size() == 2) left.Min.y = black[0].Max.y, left.Max.y = black[1].Min.y;
            for (const std::string& second : {std::string(), both.second, line}) {
                const Drawn d = draw(screen, frame, {both.first, second});
                const auto box = d.filled(grey);
                EXPECT(box.size() == 1 && d.rows.size() == (second.empty() ? 1 : 2) && inside(d, screen));
                if (box.size() != 1 || d.rows.empty()) continue;
                const float unit = d.rows[0].height / 13, from = (frame == window ? 28 : 20) * unit;
                EXPECT(box[0].Min.x == left.Min.x + from && box[0].Max.y == left.Max.y - from);
                EXPECT(box[0].Max.x <= left.Max.x - from && box[0].Min.y >= left.Min.y + 8 * unit);
                EXPECT(d.top == box[0].Min.y - 8 * unit);
                for (const TextRow& row : d.rows)
                    EXPECT(row.x == box[0].Min.x + 12 * unit && row.right <= box[0].Max.x - 12 * unit &&
                           row.y > box[0].Min.y && row.y + row.height < box[0].Max.y);
            }
        }
    // The letters keep their own size in a small picture.
    EXPECT(draw(ImVec2(320, 240), white, both).rows[0].height == 13);
}

// The whole line, or as many of its characters as fit and "...".
static bool wholeOrCut(std::string full, const std::string& shown) {
    for (const char* blank : {"\xC2\xA0", "\xE3\x80\x80"})
        for (size_t at; (at = full.find(blank)) != std::string::npos;) full.replace(at, strlen(blank), " ");
    if (shown == full) return true;
    return shown.size() > 3 && shown.compare(shown.size() - 3, 3, "...") == 0 &&
           full.compare(0, shown.size() - 3, shown, 0, shown.size() - 3) == 0;
}

static void words() {
    const std::string own(60, 'W');
    EXPECT(l10nLanguageCount() >= 11);
    for (int language = 0; language < l10nLanguageCount(); language++) {
        l10nSetLanguage(language);
        std::string longest;
        float width = 0;
        for (int i = 0; placeAreaListed(i); i++) {
            char line[256];
            snprintf(line, sizeof line, tr(NC_("photo", "%s, %s")), tr(placeAreaListed(i)), "123:45");
            const float wide = skin::dialogueFont()->CalcTextSizeA(13, FLT_MAX, 0, line).x;
            if (wide > width) width = wide, longest = line;
        }
        for (ImVec2 screen : screens)
            for (int frame = none; frame < photo::FRAME_COUNT; frame++) {
                const Drawn d = draw(screen, frame, {longest, own});
                EXPECT(d.rows.size() == 2 && inside(d, screen));
                if (d.rows.size() != 2) continue;
                EXPECTF(d.rows[0].text == longest || wholeOrCut(longest, d.rows[0].text), "%s: %s",
                        l10nLanguageCode(language), d.rows[0].text.c_str());
                EXPECT(wholeOrCut(own, d.rows[1].text));
                const float edge = std::min(screen.x, screen.y) * .06f;
                for (const TextRow& row : d.rows) EXPECT(row.x >= edge && row.right <= screen.x - edge);
            }
    }
    l10nSetLanguage(0);

    // Smaller first, down to two thirds, and then cut.
    const Drawn fits = draw(ImVec2(1920, 1080), none, {own, "short"});
    EXPECT(fits.rows.size() == 2 && fits.rows[0].text == own && fits.rows[0].height == 39);
    const Drawn smaller = draw(ImVec2(1440, 1080), none, {own, "short"});
    EXPECT(smaller.rows[0].text == own && smaller.rows[0].height == 26 && smaller.rows[1].height == 39);
    const Drawn cut = draw(ImVec2(960, 720), none, {own, "short"});
    EXPECT(cut.rows[0].text.size() > 40 && cut.rows[0].text.size() < 60 && cut.rows[0].height == 26);
    EXPECT(cut.rows[0].right + 16 > 960 - 64);
    // No blank before the dots, and never half a character.
    std::string spaced;
    for (int i = 0; i < 30; i++) spaced += "\xE3\x81\x82 ";
    for (const char* first : {"", "W", "WW"}) {
        const std::string shown = draw(ImVec2(640, 480), window, {"", first + spaced}).rows[0].text;
        EXPECTF(shown.size() > 6 && shown.compare(shown.size() - 6, 6, "\xE3\x81\x82...") == 0, "%s", shown.c_str());
    }

    // Never a format.
    for (int frame = none; frame < photo::FRAME_COUNT; frame++) {
        const Drawn percent = draw(ImVec2(1920, 1080), frame, {"%s", "100% %s %n %5$x"});
        EXPECT(percent.rows.size() == 2 && percent.rows[0].text == "%s" && percent.rows[1].text == "100% %s %n %5$x");
    }
}

// A picture that is not a whole multiple of the screen's.
static void otherSizes() {
    const std::string own(60, 'W');
    for (ImVec2 screen : screens)
        for (float times : {.5f, 1.5f, 1.9985f, 2.37f, 3.9f})
            for (int frame = none; frame < photo::FRAME_COUNT; frame++) {
                const ImVec2 size(floorf(screen.x * times), floorf(screen.y * times));
                const photo::Caption caption{both.first, own};
                const Drawn on = draw(screen, frame, caption), saved = draw(size, screen, frame, caption);
                EXPECTF(saved.rows.size() == 2 && inside(saved, size), "%gx%g, %g times, frame %d: %d lines", screen.x,
                        screen.y, times, frame, int(saved.rows.size()));
                for (size_t i = 0; i < saved.rows.size() && i < on.rows.size(); i++) {
                    EXPECT(fmodf(saved.rows[i].height, 13) == 0);
                    EXPECTF(times < 1 || saved.rows[i].text == on.rows[i].text, "%gx%g, %g times, frame %d: %s",
                            screen.x, screen.y, times, frame, saved.rows[i].text.c_str());
                }
            }
}

static std::string repeated(const char* s, int count) {
    std::string all;
    while (count--) all += s;
    return all;
}

static void ownLine() {
    using photo::frameLine;
    EXPECT(frameLine("Our first evening") == "Our first evening");
    EXPECT(frameLine("").empty() && frameLine(" \t \xC2\xA0\xE3\x80\x80\n").empty());
    EXPECT(frameLine("  one\ttwo\r\nthree \x7F\x1B ") == "onetwothree");
    EXPECT(frameLine("\xC2\x85" "a\xC2\x9F" "b\xE2\x80\xA8" "c\xE2\x80\xA9") == "abc");
    EXPECT(frameLine("\xE3\x80\x80\xE3\x81\x82 \xE3\x81\x82\xE3\x80\x80") == "\xE3\x81\x82 \xE3\x81\x82");
    EXPECT(frameLine("\xFF\xFE" "a\xE3\x81") == "a");
    EXPECT(frameLine("%s %n") == "%s %n");
    // 200 bytes and more: whole characters, at most 60 of them and 180 bytes.
    EXPECT(frameLine(repeated("\xE3\x81\x82", 67).c_str()) == repeated("\xE3\x81\x82", 60));
    EXPECT(frameLine(("ab" + repeated("\xE3\x81\x82", 66)).c_str()) == "ab" + repeated("\xE3\x81\x82", 58));
    EXPECT(frameLine(repeated("\xC3\xA9", 100).c_str()) == repeated("\xC3\xA9", 60));
    EXPECT(frameLine((std::string(59, 'x') + " yz").c_str()) == std::string(59, 'x'));
}

int main() {
    testSetEnv("XG_SETTINGS", "none");
    testSetEnv("XG_LANG_DIR", "none");
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(1920, 1080);
    io.DeltaTime = 1 / 60.0f;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    EXPECT(skin::init());
    skin::setUnit(1);
    sameLayout();
    whiteBorder();
    blackBars();
    gameWindow();
    captionWindow();
    words();
    otherSizes();
    ownLine();
    for (ImTextureData* tex : io.Fonts->TexList) tex->SetStatus(ImTextureStatus_WantDestroy);
    finishTextures();
    ImGui::DestroyContext();
    printf("ui_photo_frametest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
