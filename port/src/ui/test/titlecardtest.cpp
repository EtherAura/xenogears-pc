// The title card's real draw list, without a disc, a window or a GPU.
#include "gpu/gpu.h"
#include "system/uihooks.h"
#include "ui/skin.h"
#include "ui/titlecard.h"

#undef NDEBUG
#include <cassert>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#define close _close
#define dup _dup
#define dup2 _dup2
#define fileno _fileno
#define read _read
#else
#include <unistd.h>
#endif

static uint64_t clockMs, untilMs;
static bool native = true, haveFont = true;
static float grid = 1.5f;

uint64_t titlecard::nowMs() { return clockMs; }
extern "C" void presentTitleCardUntil(uint64_t until) { untilMs = until; }

namespace skin {
bool native() { return ::native; }
ImFont* dialogueFont() { return haveFont ? ImGui::GetIO().Fonts->Fonts[0] : nullptr; }
float unit() { return grid; }
void setUnit(float u) {
    grid = u;
    ImGui::GetStyle().WindowRounding = u;
}
void box(ImDrawList* dl, ImVec2 a, ImVec2 b) {
    // Include the native border's full reach, and the translucent fill.
    dl->AddRectFilled(ImVec2(a.x - 8 * grid, a.y - 8 * grid),
                      ImVec2(b.x + 8 * grid, b.y + 8 * grid), IM_COL32_WHITE);
    dl->AddRectFilled(a, b, IM_COL32(104, 104, 104, 128));
}
} // namespace skin

struct Scene {
    int w = 960, h = 720, unit = 2, look = 1;
    int rect[4] = {0, 0, w, h};
    int below = 0;
    bool menu = false, movie = false;
    TouchControl controls[8]{};
    int count = 0;

    void control(float x, float y, float width, float height) {
        TouchControl& c = controls[count++];
        c.x = x;
        c.y = y;
        c.w = width;
        c.h = height;
    }
};

struct Ink {
    int vertices = 0, alpha = 0;
    int left = 10000, top = 10000, right = 0, bottom = 0;
    int width() const { return right - left; }
    int height() const { return bottom - top; }
};

static Ink frame(const Scene& s, uint64_t time) {
    clockMs = time;
    ImGui::GetIO().DisplaySize = ImVec2(float(s.w), float(s.h));
    ImGui::NewFrame();
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    float rounding = ImGui::GetStyle().WindowRounding;
    if (titlecard::ready(s.menu, s.movie))
        titlecard::draw(dl, s.look, s.rect, s.unit, s.below, s.controls, s.count);
    assert(grid == 1.5f && ImGui::GetStyle().WindowRounding == rounding);
    ImGui::Render();

    Ink ink;
    for (const ImDrawVert& v : dl->VtxBuffer) {
        float x = v.pos.x, y = v.pos.y;
        assert(x >= s.rect[0] && x <= s.rect[0] + s.rect[2]);
        assert(y >= s.rect[1] && y <= s.rect[1] + s.rect[3]);
        assert(y >= s.below);
        assert(std::fmod(x, s.unit) == 0 && std::fmod(y, s.unit) == 0);
        ink.left = std::min(ink.left, int(x));
        ink.top = std::min(ink.top, int(y));
        ink.right = std::max(ink.right, int(x));
        ink.bottom = std::max(ink.bottom, int(y));
        ink.alpha = std::max(ink.alpha, int(v.col >> IM_COL32_A_SHIFT));
        ++ink.vertices;
    }
    // Check the entire footprint, including the areas between vertices.
    for (int i = 0; i < s.count && ink.vertices; ++i) {
        const TouchControl& c = s.controls[i];
        assert(ink.right < c.x - c.w / 2 || ink.left > c.x + c.w / 2 ||
               ink.bottom < c.y - c.h / 2 || ink.top > c.y + c.h / 2);
    }
    return ink;
}

static void pictures() {
    const int targets[][2] = {{960, 720}, {1920, 1080}, {3840, 2160}, {640, 480}};
    const int aspects[][2] = {{4, 3}, {16, 9}, {21, 9}};
    const char* titles[] = {"Lahan Village",
        "Over the mountains and across the sea to the old village at the far end of the valley"};
    for (auto& target : targets) for (auto& aspect : aspects) for (bool zoom : {false, true}) {
        Scene s;
        s.w = target[0];
        s.h = target[1];
        s.unit = std::max(1, std::min(s.w / 480, s.h / 300));
        int w = std::min(s.w, s.h * aspect[0] / aspect[1]);
        int h = std::min(s.h, s.w * aspect[1] / aspect[0]);
        // Zoom's destination overflows the clip. Feed the visible portion
        // only, with off-grid clip edges as on a resized window.
        s.rect[0] = (s.w - w) / 2 + (zoom ? 5 : 0);
        s.rect[1] = (s.h - h) / 2 + (zoom ? 7 : 0);
        s.rect[2] = w - (zoom ? 10 : 0);
        s.rect[3] = h - (zoom ? 14 : 0);
        s.below = 47 * s.unit + 1;
        float x = s.rect[0], y = s.rect[1], cx = x + s.rect[2] * 0.5f;
        float bottom = y + s.rect[3], u = float(s.unit);
        // An open top row, a D-pad, a button, and two controls stacked
        // such that avoiding the lower one reaches the earlier one.
        s.control(cx, std::max(y, float(s.below)) + 12.5f * u, 70 * u, 18 * u);
        s.control(x + 39 * u, bottom - 37 * u, 72 * u, 68 * u);
        s.control(x + s.rect[2] - 33 * u, bottom - 34 * u, 56 * u, 52 * u);
        s.control(cx, y + s.rect[3] * 0.75f - 24.25f * u, 30 * u, 16 * u);
        s.control(cx, y + s.rect[3] * 0.75f, 30 * u, 28 * u);
        for (s.look = 1; s.look <= 3; ++s.look) for (const char* title : titles) {
            uint64_t start = clockMs;
            titleCardShow(title, 1000);
            assert(frame(s, start).vertices == 0);
            // Check all intermediate frames, including the moving border.
            for (int tick = 1; tick < 30; ++tick)
                assert(frame(s, start + tick * 1000 / 60).alpha > 0);
            Ink full = frame(s, start + 500);
            assert(full.alpha == 255 && full.vertices > 8 && full.width() > 0 && full.height() > 0);
            for (int tick = 90; tick < 132; ++tick)
                assert(frame(s, start + tick * 1000 / 60).alpha > 0);
            assert(frame(s, start + 2200).vertices == 0 && !titleCardShown());
        }
    }
}

static void appearance() {
    Scene s;
    for (s.look = 1; s.look <= 3; ++s.look) {
        uint64_t start = clockMs;
        titleCardShow("Lahan Village", 1000);
        assert(frame(s, start).vertices == 0 && untilMs == start + 2200);
        Ink opening = frame(s, start + 20);
        assert(frame(s, start + 250).alpha == 128);
        Ink full = frame(s, start + 500);
        assert(full.alpha == 255 && frame(s, start + 1500).alpha == 255);
        assert(frame(s, start + 1850).alpha == 128);
        Ink closing = frame(s, start + 2160);
        if (s.look == 1) {
            assert(std::abs((full.top + full.bottom) / 2 - s.h * 3 / 4) < 6 * s.unit);
            assert(full.vertices == 4 * 4 * 12); // three shadow passes, then the title
        } else if (s.look == 2) {
            assert(full.top == 8 * s.unit && std::abs(full.left + full.right - s.w) <= s.unit);
            assert(opening.width() < full.width() && closing.width() < full.width());
            assert(opening.vertices == 8 && closing.vertices == 8);
        } else {
            assert(full.left == 16 * s.unit && full.bottom == s.h - 16 * s.unit);
            assert(full.vertices == 4 * (12 + 1)); // one underline
        }
        assert(frame(s, start + 2200).vertices == 0 && !untilMs);
    }
    // Film size, then single size, then two lines as the picture narrows.
    uint64_t start = clockMs;
    s.look = 1;
    titleCardShow("Lahan Village", 1000);
    frame(s, start);
    Ink large = frame(s, start + 500);
    s.rect[2] = 320;
    Ink small = frame(s, start + 600);
    s.rect[2] = 210;
    Ink wrapped = frame(s, start + 700);
    assert(large.width() > small.width() && large.height() > small.height());
    assert(wrapped.height() > small.height() && wrapped.width() < small.width());
    assert(wrapped.vertices == small.vertices);
    titleCardDrop();
}

static void timing() {
    Scene s;
    s.look = 3;
    uint64_t start = clockMs;
    titleCardShow(nullptr, 1000);
    titleCardShow("", 1000);
    assert(!untilMs && !titleCardShown() && frame(s, start).vertices == 0);
    titleCardShow("I", 1000);
    frame(s, start);
    titleCardShow("II", 1000);
    char newest[] = "III";
    titleCardShow(newest, 200);
    newest[1] = 0;
    assert(frame(s, start + 500).vertices == 8);
    assert(frame(s, start + 2200).vertices == 0 && titleCardShown());
    assert(frame(s, start + 2700).vertices == 16);
    assert(frame(s, start + 3600).vertices == 0 && !titleCardShown());

    for (int block = 0; block < 4; ++block) {
        start = clockMs;
        titleCardShow("Wait", 1000);
        s.menu = block == 0;
        s.movie = block == 1;
        native = block != 2;
        haveFont = block != 3;
        assert(frame(s, start).vertices == 0);
        assert(frame(s, start + 9999).vertices == 0 && titleCardShown());
        s.menu = s.movie = false;
        native = haveFont = true;
        assert(frame(s, start + 10000).vertices == 0 && !titleCardShown() && !untilMs);
    }
    start = clockMs;
    s.movie = true;
    titleCardShow("Wait", 1000);
    assert(frame(s, start + 4000).vertices == 0);
    s.movie = false;
    assert(frame(s, start + 6000).vertices == 0);
    assert(frame(s, start + 6250).alpha == 128);
    s.menu = true;
    assert(frame(s, start + 6250).vertices == 0);
    assert(untilMs > start + 18000);
    s.menu = false;
    assert(frame(s, start + 18000).alpha == 128);
    assert(untilMs == start + 18000 + 1950);
    titleCardShow("Queued", 2000);
    titleCardDrop();
    assert(!untilMs && !titleCardShown() && frame(s, start + 19000).vertices == 0);

    // The waiting title gets its own ten seconds, even behind another.
    start = clockMs;
    titleCardShow("A", 12000);
    frame(s, start);
    titleCardShow("B", 2000);
    assert(frame(s, start + 12000).vertices == 8);
    assert(frame(s, start + 13200).vertices == 0 && !titleCardShown() && !untilMs);
}

// Catch the short diagnostic on stderr without a file or a hook in the game.
template <typename F>
static std::string logged(F run) {
    int ends[2];
#ifdef _WIN32
    assert(_pipe(ends, 4096, _O_BINARY) == 0);
#else
    assert(pipe(ends) == 0);
#endif
    int fd = fileno(stderr);
    fflush(stderr);
    int saved = dup(fd);
    assert(saved >= 0 && dup2(ends[1], fd) >= 0);
    close(ends[1]);
    run();
    fflush(stderr);
    assert(dup2(saved, fd) >= 0);
    close(saved);
    std::string log;
    char buf[256];
    int n;
    while ((n = read(ends[0], buf, sizeof(buf))) > 0) log.append(buf, n);
    assert(n == 0);
    close(ends[0]);
    return log;
}

static void noRoom() {
    auto expires = [](const Scene& s, const char* title) {
        uint64_t start = clockMs;
        std::string waiting = logged([&] {
            titleCardShow(title, 1000);
            assert(frame(s, start).vertices == 0 && untilMs == start + 10000);
            assert(frame(s, start + 9999).vertices == 0 && titleCardShown());
        });
        assert(waiting.empty());
        std::string expired = logged([&] {
            assert(frame(s, start + 10000).vertices == 0 && !titleCardShown() && !untilMs);
            assert(frame(s, start + 10001).vertices == 0);
        });
        assert(expired == std::string("titlecard: no room for '") + title + "'\n");
    };
    Scene blocked;
    blocked.look = 3;
    blocked.control(blocked.w / 2, blocked.h / 2, blocked.w, blocked.h);
    expires(blocked, "Lahan Village");
    Scene narrow;
    narrow.rect[2] = 210; // Two short words fit on separate lines here (appearance).
    expires(narrow, "Over the mountains and across the sea");
    Scene window;
    window.look = 2;
    window.below = window.h;
    expires(window, "Window");

    Scene clear = blocked;
    clear.count = 0;
    auto resume = [&](bool movie) {
        uint64_t start = clockMs;
        titleCardShow("I", 1000);
        frame(clear, start);
        assert(frame(clear, start + 500).vertices == 8);
        Scene paused = clear;
        paused.menu = !movie;
        paused.movie = movie;
        assert(frame(paused, start + 1000).vertices == 0 && untilMs == UINT64_MAX);

        // Even after a long pause, the remaining 1200 ms run behind the controls.
        uint64_t resumed = start + 12000;
        assert(frame(blocked, resumed).vertices == 0 && titleCardShown());
        assert(untilMs == resumed + 1200);
        return untilMs;
    };
    std::string quiet = logged([&] {
        uint64_t end = resume(false);
        assert(frame(blocked, end - 1).vertices == 0 && titleCardShown());
        assert(frame(blocked, end).vertices == 0 && !titleCardShown() && !untilMs);

        end = resume(true);
        assert(frame(clear, end - 350).alpha == 128 && untilMs == end);
        assert(frame(clear, end).vertices == 0 && !titleCardShown() && !untilMs);

        // Pause again while hidden, then resume with too little width for one letter.
        end = resume(false);
        native = false;
        assert(frame(blocked, end - 350).vertices == 0 && untilMs == UINT64_MAX);
        native = true;
        Scene tiny = clear;
        tiny.rect[2] = 64;
        assert(frame(tiny, end).vertices == 0 && untilMs == end + 350);
        assert(frame(tiny, end + 350).vertices == 0 && !titleCardShown() && !untilMs);

        end = resume(false);
        uint64_t posted = clockMs;
        titleCardShow("II", 2000);
        assert(frame(blocked, end - 1).vertices == 0 && untilMs == end);
        assert(frame(blocked, end).vertices == 0 && titleCardShown() && untilMs == posted + 10000);
        uint64_t second = posted + 9999;
        assert(frame(clear, second).vertices == 0 && untilMs == second + 3200);
        assert(frame(clear, second + 500).vertices == 12);
        assert(frame(clear, second + 3200).vertices == 0 && !titleCardShown() && !untilMs);

        uint64_t start = clockMs;
        titleCardShow("Cancelled", 1000);
        assert(frame(blocked, start).vertices == 0);
        titleCardDrop();
        assert(!titleCardShown() && !untilMs);

        Scene s = clear;
        s.menu = true;
        titleCardShow("Menu", 1000);
        assert(frame(s, start).vertices == 0);
        assert(frame(s, start + 10000).vertices == 0 && !titleCardShown());
        s.menu = false;

        // Room at the last moment still gives the title its full duration.
        uint64_t first = clockMs + 9999;
        titleCardShow("Almost too late", 1000);
        assert(frame(blocked, clockMs).vertices == 0);
        assert(frame(s, first).vertices == 0 && untilMs == first + 2200);
        assert(frame(s, first + 500).alpha == 255);
        assert(frame(s, first + 2200).vertices == 0 && !titleCardShown());

        start = clockMs;
        titleCardShow("Shown", 1000);
        frame(s, start);
        assert(frame(s, start + 500).alpha == 255);
        assert(frame(blocked, start + 1000).vertices == 0);
        assert(frame(s, start + 2200).vertices == 0 && !titleCardShown());
    });
    assert(quiet.empty());
}

int main() {
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.Fonts->AddFontDefault();
    assert(io.Fonts->Build());
    pictures();
    appearance();
    timing();
    noRoom();
    ImGui::DestroyContext();
}
