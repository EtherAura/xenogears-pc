// One photo at a time with the real camera limits and ImGui, a clock of
// our own, and no game, window or graphics device.
#include "extras/replace.h"
#include "ui/photo_control.h"
#include "ui/photo_frame.h"
#include "ui/photo_panel.h"
#include "ui/place_names.h"
#include "ui/sfx.h"
#include "ui/menu.h"
#include "ui/skin.h"
#include "ui/l10n.h"
#include "ui/test/list_text.h"
// Only the frame kinds. Keep the game's C library declarations out of C++'s.
namespace game {
#include "pc_photo.h"
}
#include "pc_arena.h"

static int checks, failures, buzzes, sounds;
#include "test/check.h"
#include "test/env.h"
#include <cstring>
#include <vector>

bool skin::native() { return true; }
extern "C" void padCameraMouse(float*, float*) {}
void sfx::play(sfx::Sound sound) { sounds++; buzzes += sound == sfx::BUZZ; }
bool menu::menuUsesPad() { return false; }
const char* menu::menuButtonLegend(const char* button) { return button; }
static float scale = 1;
float skin::unit() { return scale; }
float skin::rowHeight() { return 16 * scale; }
void skin::frameWindow(bool) {}
static int bars;
static ImVec2 barAt, barThumb;
void skin::scrollBar(ImDrawList*, ImVec2 top, float height, float thumbTop, float thumbHeight) {
    bars++;
    barAt = ImVec2(top.x + 4, top.y + 8 + thumbTop + thumbHeight / 2);
    barThumb = ImVec2(top.y + 8, top.y + height - 8);
    EXPECT(thumbTop >= -.01f && thumbTop + thumbHeight <= height - 16 + .01f);
}

unsigned sfx::plays() { return sounds; }
void skin::pushOptionText(bool) {}
void skin::popOptionText() {}
void skin::selection(ImDrawList*, ImVec2, ImVec2) {}
const ImVec4 skin::textHint(1, 1, 1, 1);
ImFont* skin::dialogueFont() { return nullptr; }
static ImRect captionBox; // on the screen
void skin::box(ImDrawList* dl, ImVec2 min, ImVec2 max, float) {
    if (dl == ImGui::GetBackgroundDrawList(ImGui::GetMainViewport())) captionBox = ImRect(min, max);
}
void skin::border(ImDrawList* dl, ImVec2 min, ImVec2 max, float) {
    dl->AddRectFilled(min, max, IM_COL32(1, 2, 3, 255));
}

static bool loading, large, showList;
static int takes, edited, changedLine;
static std::vector<std::string> captionTaken;
static std::vector<std::string> caption();
extern "C" int texturePackDrewLoading() { return loading; }
extern "C" int photoTake() {
    takes++;
    captionTaken = caption(); // in the panel's own frame, as in the game
    return 1;
}
extern "C" int photoTaking() { return large; }
extern "C" int picturesPending() { return 0; }
// The game's picture stands in the window twice as large, a little lower.
extern "C" int presentDisplayToWindow(float dx, float dy, float* x, float* y) {
    *x = 2 * dx;
    *y = 2 * dy + 16;
    return 1;
}
extern "C" int presentWindowToDisplay(float x, float y, float* dx, float* dy) {
    *dx = x / 2;
    *dy = (y - 16) / 2;
    return 1;
}

static int fieldNumber, versus, practice;
extern "C" {
int32_t g_playTimeInVsync;
int gpuTextureField() { return fieldNumber; }
int pcVersusSession() { return versus; }
int pcArenaRosterActive() { return practice; }
int presentPictureRect(int rect[4]) {
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    rect[0] = 10, rect[1] = 20, rect[2] = int(size.x) - 20, rect[3] = int(size.y) - 40;
    return 1;
}
}

static bool longNames;
static const PhotoLine* tools(int* count) {
    static const PhotoLine named[] = {
        {"As in your settings", nullptr, [] { return tr("On"); }, nullptr, [] {}, nullptr},
        {"Frame and caption", nullptr, [] { return tr("White border"); }, nullptr, nullptr, tools},
    };
    if (longNames) {
        *count = IM_COUNTOF(named);
        return named;
    }
    static PhotoLine lines[12];
    for (auto& line : lines) {
        line = {"Test", nullptr, nullptr, [](int step) { changedLine += step; photoPanelRedraw(); },
                [] { edited++; }, nullptr};
    }
    lines[2].shown = [] { return false; };
    *count = IM_COUNTOF(lines);
    return lines;
}
const PhotoLine photoLookLine = {"Test tools", [] { return showList; }, nullptr, nullptr, nullptr, tools};

// An art pack that takes its time, and that still has to read its first pictures.
static bool pack;
static int slow, asked, reading;
unsigned xgReplaceChosen() { return pack; }
XgReplacer* xgReplacerCreate() { return (XgReplacer*)&pack; }
void xgReplacerDestroy(XgReplacer*) {}
const XgReplaceImage* xgReplaceImage(uint64_t) { return nullptr; }
int xgReplacePrims(XgReplacer*, unsigned, const XgVgpu*, const uint16_t*, unsigned, uint64_t, const XgPrim*, int n, int,
                   XgReplace* out, int* pending) {
    SDL_Delay(slow);
    std::fill_n(out, n, XgReplace{});
    *pending = asked++ < reading;
    return 0;
}

// What the graphics card has of the panel's own texture: only what it is told to take.
static std::vector<uint32_t> card;
static void upload() {
    for (ImTextureData* t : GImGui->UserTextures) { // (the list for a renderer may still name a font texture that is gone)
        if (t->Status == ImTextureStatus_OK) continue;
        ImTextureRect part = {0, 0, uint16_t(t->Width), uint16_t(t->Height)};
        if (t->Status == ImTextureStatus_WantUpdates) part = t->UpdateRect;
        card.resize(size_t(t->Width) * t->Height);
        for (int y = part.y; y < part.y + part.h; y++)
            std::memcpy(&card[size_t(y) * t->Width + part.x], t->GetPixelsAt(part.x, y), part.w * 4);
        t->SetTexID(1);
        t->SetStatus(ImTextureStatus_OK);
    }
}

static Uint64 clockNs;
static PhotoStep frame(PadPhotoCamera axes = {}, int ms = 16) {
    clockNs += ms * SDL_NS_PER_MS;
    ImGui::NewFrame();
    PhotoStep result = photo::frame(axes, clockNs);
    upload();
    ImGui::Render();
    finishTextures();
    return result;
}

static PhotoStep key(ImGuiKey code) {
    ImGui::GetIO().AddKeyEvent(code, true);
    PhotoStep step = frame();
    ImGui::GetIO().AddKeyEvent(code, false);
    EXPECT(frame() == PHOTO_SAME);
    return step;
}

static void begin(int kind = game::PC_PHOTO_ROOM) {
    photoWishes(0);
    photoAllow(1, 0, 0);
    photo::begin(kind, clockNs);
    EXPECT(frame() == PHOTO_SAME);
}

static bool closeTo(double a, double b) { return std::abs(a - b) < 1e-8; }

static PhotoView travel(int steps, int ms, int kind = game::PC_PHOTO_ROOM) {
    begin(kind);
    for (int i = 0; i < steps; i++) EXPECT(frame({1, -1, 1, -1, 1}, ms) == PHOTO_REDRAW);
    EXPECT(frame() == PHOTO_SAME);
    return *photoView();
}

static void camera() {
    PhotoView slow = travel(1, 2000), fast = travel(5, 10);
    EXPECT(closeTo(slow.turn, 2.2 * .05 * 180 / 3.141592653589793));
    EXPECT(closeTo(slow.tilt, -slow.turn / 2) && closeTo(slow.distance, std::exp(.9 * .05)));
    EXPECT(closeTo(slow.right, -.025) && closeTo(slow.up, .025));
    EXPECT(closeTo(slow.turn, fast.turn) && closeTo(slow.tilt, fast.tilt));
    EXPECT(closeTo(slow.distance, fast.distance) && closeTo(slow.right, fast.right) && closeTo(slow.up, fast.up));
    EXPECT(closeTo(travel(1, 50, game::PC_PHOTO_WORLDMAP).turn, -slow.turn));
    EXPECT(closeTo(travel(1, 50, game::PC_PHOTO_BATTLE).turn, slow.turn));
    EXPECT(key(ImGuiKey_GamepadR3) == PHOTO_REDRAW && !photoMoved());
    photoRange(-1, 1, .9, 1.01);
    EXPECT(frame({0, 1, 1}, 50) == PHOTO_REDRAW);
    EXPECT(photoView()->tilt == 1 && photoView()->distance == 1.01);
    EXPECT(frame({0, 1, 1}, 50) == PHOTO_SAME);
    EXPECT(key(ImGuiKey_Home) == PHOTO_REDRAW && !photoMoved());
    EXPECT(key(ImGuiKey_Home) == PHOTO_SAME);
    for (int i = 0; i < 24; i++) frame({0, 0, 0, 1, -1}, 50);
    EXPECT(frame({0, 0, 0, 1, -1}, 50) == PHOTO_SAME && photoView()->right == .5 && photoView()->up == -.5);
}

static void pointer() {
    begin();
    ImGuiIO& io = ImGui::GetIO();
    io.AddMousePosEvent(200, 100);
    frame();
    io.AddMouseButtonEvent(0, true);
    EXPECT(frame() == PHOTO_SAME);
    io.AddMousePosEvent(240, 60);
    EXPECT(frame() == PHOTO_REDRAW);
    EXPECT(photoView()->turn > 0 && photoView()->tilt > 0);
    double turn = photoView()->turn;
    io.AddMouseButtonEvent(0, false);
    EXPECT(frame() == PHOTO_SAME);
    io.AddMouseWheelEvent(0, 1);
    EXPECT(frame() == PHOTO_REDRAW && photoView()->distance < 1 && photoView()->turn == turn);
    io.AddMouseWheelEvent(0, -1);
    EXPECT(frame() == PHOTO_REDRAW && closeTo(photoView()->distance, 1));
    // A finger and mouse drag the same way. Pointer deltas have no second time factor.
    begin(game::PC_PHOTO_WORLDMAP);
    io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
    io.AddMouseButtonEvent(0, true);
    frame();
    io.AddMousePosEvent(280, 20);
    EXPECT(frame({}, 50) == PHOTO_REDRAW && closeTo(photoView()->turn, -turn));
    io.AddMouseButtonEvent(0, false);
    frame();
}

static void original() {
    begin();
    photoAllow(0, 1, 1);
    ImGui::GetIO().AddMouseWheelEvent(0, 1);
    EXPECT(frame({1, 1, 1, 1, 1}) == PHOTO_SAME && !photoMoved());
    for (ImGuiKey button : {ImGuiKey_GamepadL1, ImGuiKey_GamepadR1}) {
        EXPECT(key(button) == PHOTO_REDRAW);
        EXPECT(photoView()->turn == (button == ImGuiKey_GamepadL1 ? 45 : -45));
        for (int i = 1; i < 8; i++) EXPECT(key(button) == PHOTO_REDRAW);
        EXPECT(!photoMoved());
    }
    photoAllow(0, 1, 0);
    EXPECT(key(ImGuiKey_GamepadL1) == PHOTO_SAME && buzzes == 1 && !photoMoved());
    EXPECT(key(ImGuiKey_GamepadR1) == PHOTO_REDRAW);
    EXPECT(key(ImGuiKey_Home) == PHOTO_REDRAW && !photoMoved());
    photoAllow(0, 0, 0);
    EXPECT(key(ImGuiKey_GamepadR1) == PHOTO_SAME && buzzes == 2 && !photoMoved());
    for (ImGuiKey button : {ImGuiKey_Escape, ImGuiKey_P, ImGuiKey_F1, ImGuiKey_GamepadFaceRight})
        EXPECT(key(button) == PHOTO_END);
}

static void panel() {
    begin();
    EXPECT(photoHide() == PHOTO_HIDE_NONE && !photoMoved());
    EXPECT(key(ImGuiKey_RightArrow) == PHOTO_REDRAW && photoHide() == PHOTO_HIDE_PARTY);
    EXPECT(key(ImGuiKey_GamepadDpadRight) == PHOTO_REDRAW && photoHide() == PHOTO_HIDE_ALL);
    EXPECT(key(ImGuiKey_RightArrow) == PHOTO_REDRAW && photoHide() == PHOTO_HIDE_NONE);
    EXPECT(key(ImGuiKey_LeftArrow) == PHOTO_REDRAW && photoHide() == PHOTO_HIDE_ALL);
    EXPECT(key(ImGuiKey_DownArrow) == PHOTO_SAME);
    EXPECT(key(ImGuiKey_RightArrow) == PHOTO_REDRAW && photoView()->turn == -45);
    EXPECT(frame({1, 0, 0}) == PHOTO_REDRAW);
    double turned = photoView()->turn;
    EXPECT(turned > -45 && turned < -40);
    EXPECT(key(ImGuiKey_LeftArrow) == PHOTO_REDRAW && closeTo(photoView()->turn, turned + 45));
    EXPECT(key(ImGuiKey_GamepadDpadDown) == PHOTO_SAME);
    EXPECT(key(ImGuiKey_GamepadDpadRight) == PHOTO_REDRAW && photoView()->distance == 1.1);
    photoRange(-10, 10, .5, 1.1);
    EXPECT(key(ImGuiKey_RightArrow) == PHOTO_SAME);
    EXPECT(key(ImGuiKey_LeftArrow) == PHOTO_REDRAW && photoView()->distance == 1);
    begin();
    EXPECT(photoHide() == PHOTO_HIDE_NONE && !photoMoved());
    photoAllow(0, 0, 0);
    EXPECT(!photoTurnLine.shown() && !photoDistanceLine.shown());
    EXPECT(key(ImGuiKey_DownArrow) == PHOTO_SAME && key(ImGuiKey_DownArrow) == PHOTO_SAME);
    EXPECT(key(ImGuiKey_RightArrow) == PHOTO_REDRAW && photoHide() == PHOTO_HIDE_PARTY);
    photoAllow(0, 1, 0);
    EXPECT(photoTurnLine.shown() && !photoDistanceLine.shown());
    EXPECT(key(ImGuiKey_DownArrow) == PHOTO_SAME);
    int before = buzzes;
    EXPECT(key(ImGuiKey_LeftArrow) == PHOTO_SAME && buzzes == before + 1);
    EXPECT(key(ImGuiKey_RightArrow) == PHOTO_REDRAW && photoView()->turn == -45);
}

static void lists() {
    begin();
    showList = true;
    EXPECT(key(ImGuiKey_UpArrow) == PHOTO_SAME && key(ImGuiKey_UpArrow) == PHOTO_SAME);
    EXPECT(key(ImGuiKey_RightArrow) == PHOTO_SAME);
    EXPECT(key(ImGuiKey_LeftArrow) == PHOTO_SAME && !changedLine); // back from first line
    EXPECT(key(ImGuiKey_Enter) == PHOTO_SAME && !takes && !edited); // confirm opens a list too
    for (int i = 0; i < 10; i++) EXPECT(key(ImGuiKey_DownArrow) == PHOTO_SAME);
    EXPECT(key(ImGuiKey_LeftArrow) == PHOTO_REDRAW && changedLine == -1);
    EXPECT(key(ImGuiKey_Enter) == PHOTO_SAME && edited == 1 && takes == 0);
    EXPECT(key(ImGuiKey_DownArrow) == PHOTO_SAME); // wrap after 11 visible lines
    EXPECT(key(ImGuiKey_LeftArrow) == PHOTO_SAME && changedLine == -1);
    EXPECT(key(ImGuiKey_GamepadDpadRight) == PHOTO_SAME);
    EXPECT(key(ImGuiKey_GamepadFaceRight) == PHOTO_SAME);
    EXPECT(key(ImGuiKey_Escape) == PHOTO_END);
    showList = false;
}

// A person's sheet: each drawing is one block in a colour of its own. The child's begin with another one.
extern "C" { uint16_t vramShadow[512][1024]; }
enum { MOST = 200, BLOCKS = 15, OTHERS = 100 };
static uint8_t sheets[2][0x4000];
static unsigned blank; // a bit for each of the first drawings that has nothing in it
static uint16_t colourOf(int drawing) { return uint16_t(drawing * 37 % 32768 | 1); }
static PhotoSheet sheet(int count, int others = 0) {
    uint8_t* const drawings = sheets[others != 0];
    uint8_t* p = drawings + 2 * (MOST + 1);
    auto half = [](uint8_t* at, int value) { at[0] = uint8_t(value), at[1] = uint8_t(value >> 8); };
    int block[BLOCKS];
    for (int i = 0; i < BLOCKS; i++, p += 5) {
        block[i] = int(p - drawings);
        const uint8_t tile[] = {0, uint8_t(i * 16), 0, 16, 32};
        std::copy_n(tile, 5, p);
        // A missing top left corner makes both flips visible.
        for (int y = 0; y < 32; y++)
            for (int x = 0; x < 4; x++) vramShadow[256 + y][320 + 4 * i + x] = y < 8 && x < 2 ? 0 : uint16_t((i + 1) * 0x1111);
    }
    p++; // drawings start at even places
    half(drawings, count | 0x8000);
    for (int n = 1; n <= MOST; n++, p += 10) {
        if (n > others) half(drawings + 2 * (n - others), int(p - drawings));
        const uint8_t one[] = {uint8_t(n > 31 || !(blank >> n & 1)), 0, 0, 0, 0, 0, uint8_t(n / BLOCKS), uint8_t(-8), uint8_t(-32), 0};
        std::copy_n(one, 10, p);
        half(p + 4, block[n % BLOCKS]);
        vramShadow[480][16 * (n / BLOCKS) + n % BLOCKS + 1] = colourOf(n);
    }
    return {.data = drawings, .x = 320, .y = 256, .clutX = 0, .clutY = 480};
}

// A figure 40 high whose feet stand here in the game's picture.
static void stand(PhotoFigure figure, double x, double y) {
    const double feet[] = {x, y, 1}, head[] = {x, y - 40, 1};
    photoFigureAdd(figure, feet, head);
}

enum { WALKER = 10, GEAR = 11, CHILD = 12 }; // from left to right
static int walkerPoses = 5, walkerOwn = 2;
static void crowd(int flipY = 0) {
    const PhotoLens lens = {0, 0, 1, 0, 0, 320, 224};
    photoFiguresBegin(&lens);
    stand({.id = CHILD, .sides = 2, .poses = 3, .own = 1, .ownMirrored = 1, .sheet = sheet(3, OTHERS)}, 280, 100);
    PhotoSheet walker = sheet(walkerPoses);
    walker.flipY = flipY;
    stand({.id = WALKER, .sides = 8, .poses = walkerPoses, .own = walkerOwn, .sheet = walker}, 200, 100);
    stand({.id = GEAR, .gear = 1, .sides = 8}, 240, 100);
}

static bool shows(const PhotoLine& line, const char* wanted) {
    const char* value = line.value();
    return wanted ? value && !std::strcmp(value, wanted) : !value;
}

static bool posed(int id, int turn, int pose, int mirrored) {
    const PhotoPose now = photoPose(id);
    return now.turn == turn && now.pose == pose && now.mirrored == mirrored;
}

// The mark alone is drawn behind the panel. Its tip stands over this place in the game's picture.
static const ImVector<ImDrawVert>& mark() { return ImGui::GetBackgroundDrawList(ImGui::GetMainViewport())->VtxBuffer; }
static bool noMark() { return mark().empty(); }
static bool markAt(double x, double y) {
    const auto& points = mark();
    if (points.empty()) return false;
    ImVec2 tip = points[0].pos, low = tip, high = tip;
    for (const ImDrawVert& v : points) {
        if (v.pos.y > tip.y) tip = v.pos;
        low = ImMin(low, v.pos);
        high = ImMax(high, v.pos);
    }
    return std::abs(tip.x - 2 * x) < 1.5 && std::abs(tip.y - (2 * y + 16 - 8)) < 1.5 &&
           std::abs(high.x - low.x - 12) < 3 && std::abs(high.y - low.y - 10) < 3;
}

static PhotoStep tap(float x, float y) {
    ImGuiIO& io = ImGui::GetIO();
    io.AddMousePosEvent(2 * x, 2 * y + 16);
    frame(); // ImGui processes a touch position before the press
    io.AddMouseButtonEvent(0, true);
    PhotoStep step = frame();
    io.AddMouseButtonEvent(0, false);
    return std::max(step, frame());
}

static void figures() {
    // Nobody to pose: three lines fewer.
    begin();
    EXPECT(!photoFigureLine.shown() && !photoFacingLine.shown() && !photoPoseLine.shown());
    const ImGuiWindow* window = ImGui::FindWindowByName("##photo");
    const float alone = window->Size.y;
    begin();
    crowd();
    EXPECT(photoFigureLine.shown() && photoFacingLine.shown() && photoPoseLine.shown());
    EXPECT(frame() == PHOTO_SAME && window->Size.y == alone + 3 * 22);
    for (int i = 0; i < 3; i++) EXPECT(key(ImGuiKey_DownArrow) == PHOTO_SAME);
    EXPECT(shows(photoFigureLine, "Nobody") && noMark());
    // With nobody chosen the lines stay where they are and say no.
    int before = buzzes;
    for (int i = 0; i < 2; i++) {
        EXPECT(key(ImGuiKey_DownArrow) == PHOTO_SAME);
        EXPECT(key(ImGuiKey_RightArrow) == PHOTO_SAME && buzzes == before + i + 1);
    }
    EXPECT(shows(photoFacingLine, nullptr) && shows(photoPoseLine, nullptr));
    for (int i = 0; i < 2; i++) key(ImGuiKey_UpArrow);
    // Nobody, then from the left, and round. Nothing in the picture changes.
    EXPECT(key(ImGuiKey_RightArrow) == PHOTO_SAME && shows(photoFigureLine, "1 of 3") && markAt(200, 60));
    EXPECT(key(ImGuiKey_RightArrow) == PHOTO_SAME && shows(photoFigureLine, "2 of 3") && markAt(240, 60));
    EXPECT(key(ImGuiKey_RightArrow) == PHOTO_SAME && shows(photoFigureLine, "3 of 3") && markAt(280, 60));
    EXPECT(key(ImGuiKey_RightArrow) == PHOTO_SAME && shows(photoFigureLine, "Nobody") && noMark());
    EXPECT(key(ImGuiKey_LeftArrow) == PHOTO_SAME && shows(photoFigureLine, "3 of 3"));
    // Two sides: half a turn at a time.
    key(ImGuiKey_DownArrow);
    EXPECT(shows(photoFacingLine, "As it was"));
    EXPECT(key(ImGuiKey_RightArrow) == PHOTO_REDRAW && posed(CHILD, 4, 0, 0) && shows(photoFacingLine, "180°"));
    EXPECT(key(ImGuiKey_RightArrow) == PHOTO_REDRAW && posed(CHILD, 0, 0, 0) && shows(photoFacingLine, "As it was"));
    key(ImGuiKey_UpArrow);
    key(ImGuiKey_LeftArrow); // the Gear: it turns, and has no poses
    EXPECT(!photoPoseLine.shown());
    key(ImGuiKey_DownArrow);
    EXPECT(key(ImGuiKey_RightArrow) == PHOTO_REDRAW && posed(GEAR, 7, 0, 0) && shows(photoFacingLine, "45°"));
    EXPECT(key(ImGuiKey_LeftArrow) == PHOTO_REDRAW && key(ImGuiKey_LeftArrow) == PHOTO_REDRAW);
    EXPECT(posed(GEAR, 1, 0, 0) && shows(photoFacingLine, "-45°"));
    // The walker beside it.
    EXPECT(tap(202, 80) == PHOTO_SAME && shows(photoFigureLine, "1 of 3") && markAt(200, 60));
    before = sounds;
    EXPECT(tap(202, 80) == PHOTO_SAME && sounds == before && shows(photoFigureLine, "1 of 3"));
    EXPECT(tap(100, 80) == PHOTO_SAME && sounds == before && shows(photoFigureLine, "1 of 3")); // beside everybody
    EXPECT(!photoMoved());
    for (int i = 1; i < 8; i++) EXPECT(key(ImGuiKey_RightArrow) == PHOTO_REDRAW && posed(WALKER, 8 - i, 0, 0));
    EXPECT(shows(photoFacingLine, "-45°") && posed(GEAR, 1, 0, 0));
    key(ImGuiKey_DownArrow);
    EXPECT(shows(photoPoseLine, "As it was"));
    for (int i = 1; i <= 5; i++) EXPECT(key(ImGuiKey_RightArrow) == PHOTO_REDRAW && posed(WALKER, 1, i, 0));
    EXPECT(shows(photoPoseLine, "5 of 5") && shows(photoFacingLine, "As it was"));
    key(ImGuiKey_UpArrow);
    for (bool mirrored : {true, false, true}) {
        EXPECT(key(mirrored ? ImGuiKey_RightArrow : ImGuiKey_LeftArrow) == PHOTO_REDRAW && posed(WALKER, 1, 5, mirrored));
        EXPECT(shows(photoFacingLine, mirrored ? "Mirrored" : "As it was"));
    }
    key(ImGuiKey_DownArrow);
    EXPECT(key(ImGuiKey_LeftArrow) == PHOTO_REDRAW && posed(WALKER, 1, 4, 1)); // the next one on the same side
    for (int i = 0; i < 4; i++) key(ImGuiKey_LeftArrow);
    EXPECT(posed(WALKER, 1, 0, 0) && shows(photoPoseLine, "As it was") && shows(photoFacingLine, "-45°"));
    EXPECT(key(ImGuiKey_LeftArrow) == PHOTO_REDRAW && posed(WALKER, 1, 5, 0));
    // The mark goes with the panel and comes back with it.
    EXPECT(key(ImGuiKey_H) == PHOTO_SAME && !ImGui::GetDrawData()->TotalVtxCount);
    EXPECT(tap(240, 80) == PHOTO_SAME && shows(photoFigureLine, "1 of 3")); // only shows the panel again
    EXPECT(frame() == PHOTO_SAME && markAt(200, 60));
    // A drag turns the camera and chooses nobody.
    ImGuiIO& io = ImGui::GetIO();
    io.AddMousePosEvent(2 * 240, 2 * 80 + 16);
    frame();
    io.AddMouseButtonEvent(0, true);
    frame();
    io.AddMousePosEvent(2 * 280, 2 * 80 + 16);
    EXPECT(frame() == PHOTO_REDRAW);
    io.AddMouseButtonEvent(0, false);
    frame();
    EXPECT(shows(photoFigureLine, "1 of 3"));
    // Out of the picture for a while: no mark, and the wish stays.
    const PhotoLens lens = {0, 0, 1, 0, 0, 320, 224};
    photoFiguresBegin(&lens);
    stand({.id = GEAR, .gear = 1, .sides = 8}, 240, 100);
    EXPECT(frame() == PHOTO_SAME && noMark() && shows(photoFigureLine, "Nobody") && !photoPoseLine.shown());
    crowd();
    EXPECT(frame() == PHOTO_SAME && markAt(200, 60) && posed(WALKER, 1, 5, 0) && posed(GEAR, 1, 0, 0));
    // Sixteen others are posed: this one can't be.
    for (int i = 0; i < PHOTO_POSED; i++) photoSetPose(100 + i, {.turn = 1});
    photoChoose(2);
    before = buzzes;
    EXPECT(key(ImGuiKey_RightArrow) == PHOTO_SAME && buzzes == before + 1 && posed(CHILD, 0, 0, 0));
    // Nothing of all this in the next held moment.
    begin();
    crowd();
    EXPECT(frame() == PHOTO_SAME && noMark() && shows(photoFigureLine, "Nobody"));
    EXPECT(posed(WALKER, 0, 0, 0) && posed(GEAR, 0, 0, 0));
}

// What the page shows: each cell's place, the drawing in it (by its colour),
// and whether it is the other side or a chosen one.
struct Cell {
    ImVec2 min, max, middle;
    int drawing;
    bool mirrored, chosen;
    int emptyCorners; // bits from top left to bottom right, as seen on the page
};
static std::vector<Cell> page() {
    std::vector<Cell> cells;
    const ImGuiWindow* window = ImGui::FindWindowByName("##photo");
    const ImDrawList* list = window->DrawList;
    const float row = std::min(22 * scale, (ImGui::GetIO().DisplaySize.y - 36 * scale) / 5);
    const float foot = window->Pos.y + window->Size.y - 6 * scale - 2 * row;
    for (const ImDrawCmd& cmd : list->CmdBuffer) {
        ImTextureData* t = cmd.TexRef._TexData;
        if (!t || ImGui::GetIO().Fonts->TexList.contains(t)) continue;
        for (unsigned i = 0; i < cmd.ElemCount; i += 6) {
            const ImDrawVert& a = list->VtxBuffer[list->IdxBuffer[cmd.IdxOffset + i]];
            const ImDrawVert& b = list->VtxBuffer[list->IdxBuffer[cmd.IdxOffset + i + 2]];
            const int u = int((a.uv.x + b.uv.x) / 2 * t->Width), v = int((a.uv.y + b.uv.y) / 2 * t->Height);
            const uint8_t* c = (const uint8_t*)&card[size_t(v) * t->Width + u];
            const int word = c[0] >> 3 | c[1] >> 3 << 5 | c[2] >> 3 << 10;
            Cell cell = {a.pos, b.pos, ImLerp(a.pos, b.pos, .5f), 0, a.uv.x > b.uv.x, (a.col & 255) == 255, 0};
            for (int k = 0; k < 4; k++) {
                const int x = int(ImLerp(a.uv.x, b.uv.x, k & 1 ? .6f : .4f) * t->Width);
                const int y = int(ImLerp(a.uv.y, b.uv.y, k & 2 ? .84f : .16f) * t->Height);
                if (!card[size_t(y) * t->Width + x]) cell.emptyCorners |= 1 << k;
            }
            for (int n = 1; n <= MOST; n++)
                if (c[3] == 255 && colourOf(n) == word) cell.drawing = n;
            EXPECT(cmd.ClipRect.x >= window->Pos.x && cmd.ClipRect.z <= window->Pos.x + window->Size.x &&
                   cmd.ClipRect.y >= window->Pos.y && cmd.ClipRect.w <= foot + 1);
            cells.push_back(cell);
        }
    }
    return cells;
}
// All pictures are there, however long one of them takes.
static std::vector<Cell> wholePage(size_t count) {
    for (int i = 0; i < 100 && page().size() < count; i++) EXPECT(frame() == PHOTO_SAME);
    EXPECTF(page().size() == count, "%d cells, not %d", int(page().size()), int(count));
    std::vector<Cell> cells = page();
    cells.resize(count);
    return cells;
}
static int chosenCell(const std::vector<Cell>& cells) {
    int at = -1;
    for (const Cell& c : cells)
        if (c.chosen) at = at < 0 ? int(&c - cells.data()) : -2;
    return at;
}
static PhotoStep tapAt(ImVec2 at) { return tap(at.x / 2, (at.y - 16) / 2); }
// The button at the left end of one of the foot's two rows.
static bool foot(int row, const char* name) {
    ImGuiWindow* window = ImGui::FindWindowByName("##photo");
    ImGui::GetIO().AddMousePosEvent(window->Pos.x + 20, window->Pos.y + window->Size.y - 6 - 22 * (2 - row) + 10);
    frame();
    return GImGui->HoveredId == window->GetID(name);
}
// How long the panel's title is: the first letters that are drawn, up to the next plain surface.
static int titleLength() {
    const auto& points = ImGui::FindWindowByName("##photo")->DrawList->VtxBuffer;
    const float plain = ImGui::GetIO().Fonts->TexUvWhitePixel.x;
    int at = 0, first;
    while (points[at].uv.x == plain) at += 4;
    for (first = at; points[at].uv.x != plain; at += 4) {}
    return at - first;
}

static void poses() {
    ImGuiIO& io = ImGui::GetIO();
    static uint16_t videoBefore[512][1024];
    walkerPoses = 5;
    crowd();
    std::memcpy(videoBefore, vramShadow, sizeof vramShadow);
    static uint8_t sheetsBefore[2][0x4000];
    std::memcpy(sheetsBefore, sheets, sizeof sheets);

    // Nobody chosen: nothing to open, so confirm takes the picture.
    begin();
    crowd();
    for (int i = 0; i < 5; i++) key(ImGuiKey_DownArrow);
    int before = takes;
    EXPECT(key(ImGuiKey_Enter) == PHOTO_SAME && takes == before + 1 && page().empty());

    // A few poses, a small page: how it was and each drawing. The figure takes each pose at once.
    photoChoose(0);
    EXPECT(foot(0, "##enter") && foot(1, "##hide"));
    const int title = titleLength();
    EXPECT(key(ImGuiKey_Enter) == PHOTO_SAME && takes == before + 1);
    EXPECT(foot(0, "##take") && foot(1, "##hide") && titleLength() == title);
    std::vector<Cell> cells = wholePage(6);
    const int small[] = {walkerOwn, 1, 2, 3, 4, 5};
    for (int i = 0; i < 6; i++) EXPECTF(cells[i].drawing == small[i] && !cells[i].mirrored, "cell %d: %d", i, cells[i].drawing);
    for (int i = 1; i < 6; i++) EXPECT(cells[i].min.y == cells[0].min.y && cells[i].min.x > cells[i - 1].max.x);
    EXPECT(chosenCell(cells) == 0 && !bars);
    const float smallHeight = ImGui::FindWindowByName("##photo")->Size.y;
    EXPECT(key(ImGuiKey_RightArrow) == PHOTO_REDRAW && posed(WALKER, 0, 1, 0) && chosenCell(page()) == 1);
    EXPECT(key(ImGuiKey_LeftArrow) == PHOTO_REDRAW && key(ImGuiKey_LeftArrow) == PHOTO_REDRAW);
    EXPECT(posed(WALKER, 0, 5, 0) && chosenCell(page()) == 5 && shows(photoPoseLine, "5 of 5"));
    before = sounds;
    EXPECT(key(ImGuiKey_DownArrow) == PHOTO_SAME && posed(WALKER, 0, 5, 0) && sounds == before); // the only row
    EXPECT(tapAt(cells[3].middle) == PHOTO_REDRAW && posed(WALKER, 0, 3, 0) && sounds == before + 1);
    EXPECT(tapAt(cells[3].middle) == PHOTO_SAME && sounds == before + 1);
    EXPECT(tapAt(ImVec2(cells[5].max.x + 20, cells[5].middle.y)) == PHOTO_SAME && posed(WALKER, 0, 3, 0)); // beside them
    EXPECT(!photoMoved());

    // Confirm takes the picture, back closes the page and keeps the pose.
    before = takes;
    EXPECT(key(ImGuiKey_GamepadFaceDown) == PHOTO_SAME && takes == before + 1 && page().size() == 6);
    EXPECT(key(ImGuiKey_Escape) == PHOTO_SAME && page().empty() && posed(WALKER, 0, 3, 0) && shows(photoPoseLine, "3 of 5"));
    // The other side of a drawing. The first cell stays as the figure was.
    key(ImGuiKey_UpArrow);
    EXPECT(key(ImGuiKey_RightArrow) == PHOTO_REDRAW && posed(WALKER, 0, 3, 1));
    key(ImGuiKey_DownArrow);
    EXPECT(key(ImGuiKey_GamepadFaceDown) == PHOTO_SAME && takes == before + 1);
    cells = wholePage(6);
    for (int i = 0; i < 6; i++) EXPECT(cells[i].mirrored == (i > 0) && cells[i].drawing == small[i]);
    // The camera goes round it: the same page, another drawing of how it was.
    photoFigureOwn(WALKER, 4, 0);
    crowd();
    frame();
    cells = wholePage(6);
    EXPECT(cells[0].drawing == 4 && !cells[0].mirrored && chosenCell(cells) == 3);
    // Same figure, same drawings. Changing just the vertical flip must repaint
    // the first cell and all the poses, each keeping its own mirror side.
    for (int flipY : {0, 1, 0}) {
        crowd(flipY);
        EXPECT(frame() == PHOTO_SAME);
        cells = wholePage(6);
        for (int i = 0; i < 6; i++) {
            EXPECT(cells[i].drawing == (i ? i : 4) && cells[i].mirrored == (i > 0));
            EXPECTF(cells[i].emptyCorners == 1 << (2 * flipY + (i > 0)),
                    "cell %d, flipY %d: empty corners %d", i, flipY, cells[i].emptyCorners);
        }
    }

    // Somebody else in the picture, and a Gear, which has no poses.
    EXPECT(tap(280, 80) == PHOTO_SAME && shows(photoFigureLine, "3 of 3"));
    frame();
    cells = wholePage(4);
    EXPECT(cells[0].drawing == OTHERS + 1 && cells[0].mirrored && !cells[1].mirrored && chosenCell(cells) == 0);
    EXPECT(cells[1].drawing == OTHERS + 1 && cells[2].drawing == OTHERS + 2 && cells[3].drawing == OTHERS + 3);
    EXPECT(tap(240, 80) == PHOTO_SAME && frame() == PHOTO_SAME && shows(photoFigureLine, "2 of 3") && page().empty());
    EXPECT(tap(200, 80) == PHOTO_SAME && frame() == PHOTO_SAME && page().empty());

    // Drawings with nothing in them are left out, on the line and on the page.
    walkerPoses = 20;
    blank = 1 << 1 | 1 << 3 | 1 << 5 | 1 << 7;
    begin();
    crowd();
    photoChoose(0);
    for (int i = 0; i < 5; i++) key(ImGuiKey_DownArrow);
    EXPECT(key(ImGuiKey_RightArrow) == PHOTO_REDRAW && posed(WALKER, 0, 2, 0) && shows(photoPoseLine, "1 of 16"));
    EXPECT(key(ImGuiKey_LeftArrow) == PHOTO_REDRAW && posed(WALKER, 0, 0, 0) && shows(photoPoseLine, "As it was"));
    EXPECT(key(ImGuiKey_LeftArrow) == PHOTO_REDRAW && posed(WALKER, 0, 20, 0) && shows(photoPoseLine, "16 of 16"));
    EXPECT(key(ImGuiKey_Enter) == PHOTO_SAME);
    cells = wholePage(17);
    for (int i = 0; i < 17; i++) EXPECT(cells[i].drawing == (!i ? walkerOwn : i < 4 ? 2 * i : i + 4));
    EXPECT(chosenCell(cells) == 16);
    EXPECT(tapAt(cells[3].middle) == PHOTO_REDRAW && posed(WALKER, 0, 6, 0) && tapAt(cells[3].middle) == PHOTO_SAME);
    EXPECT(shows(photoPoseLine, "3 of 16") && chosenCell(page()) == 3);
    // While the shutter waits for a pack to load, neither a key nor a click may change the pose.
    {
        const int start = takes;
        loading = true;
        io.AddKeyEvent(ImGuiKey_Enter, true);
        EXPECT(frame() == PHOTO_REDRAW && takes == start);
        io.AddKeyEvent(ImGuiKey_Enter, false);
        EXPECT(frame() == PHOTO_REDRAW && takes == start);
        io.AddKeyEvent(ImGuiKey_DownArrow, true);
        EXPECT(frame() == PHOTO_REDRAW && posed(WALKER, 0, 6, 0));
        io.AddKeyEvent(ImGuiKey_DownArrow, false);
        EXPECT(frame() == PHOTO_REDRAW && posed(WALKER, 0, 6, 0));
        io.AddMousePosEvent(cells[5].middle.x, cells[5].middle.y);
        EXPECT(frame() == PHOTO_REDRAW);
        io.AddMouseButtonEvent(0, true);
        EXPECT(frame() == PHOTO_REDRAW);
        io.AddMouseButtonEvent(0, false);
        EXPECT(frame() == PHOTO_REDRAW && posed(WALKER, 0, 6, 0));
        io.AddMousePosEvent(280 * 2, 80 * 2 + 16);
        EXPECT(frame() == PHOTO_REDRAW);
        io.AddMouseButtonEvent(0, true);
        EXPECT(frame() == PHOTO_REDRAW);
        io.AddMouseButtonEvent(0, false);
        EXPECT(frame() == PHOTO_REDRAW && photoChosen() == 0 && posed(WALKER, 0, 6, 0));
        loading = false;
        EXPECT(frame() == PHOTO_SAME && takes == start + 1 && posed(WALKER, 0, 6, 0) && chosenCell(page()) == 3);
    }
    {
        PhotoStep st = key(ImGuiKey_DownArrow);
        EXPECTF(st == PHOTO_REDRAW && posed(WALKER, 0, 15, 0) && chosenCell(page()) == 11,
                "step=%d pose=%d cell=%d chosen=%d", st, photoPose(WALKER).pose, chosenCell(page()), photoChosen());
    }
    walkerPoses = 5;
    blank = 0;

    // Pictures that take long come one in a frame, each in its place. Some still have to be read: they are asked for
    // again, without keeping the others waiting.
    begin();
    crowd();
    photoChoose(0);
    for (int i = 0; i < 5; i++) key(ImGuiKey_DownArrow);
    pack = true, slow = 6, reading = 9;
    EXPECT(key(ImGuiKey_Enter) == PHOTO_SAME);
    for (size_t there = 1; there <= 6; there++) {
        EXPECT(page().size() == there && asked == int(there));
        for (size_t i = 0; i < page().size(); i++) EXPECT(page()[i].drawing == (i ? int(i) : walkerOwn));
        EXPECT(frame() == PHOTO_SAME);
    }
    for (int i = 0; i < 12; i++) frame();
    EXPECTF(asked == reading + 6, "asked %d times", asked);

    // In a very large window the texture has room for 56 of the 200 only. Those in sight are always there, and each is
    // painted once on the way down. Going back, the last 56 are there still.
    walkerPoses = MOST;
    scale = 6;
    io.DisplaySize = ImVec2(3840, 2160);
    begin();
    crowd();
    photoChoose(0);
    for (int i = 0; i < 5; i++) key(ImGuiKey_DownArrow);
    slow = asked = reading = 0;
    EXPECT(key(ImGuiKey_Enter) == PHOTO_SAME);
    for (int step = 0; step <= 42; step++) {
        const int top = std::min(step, 42 - step);
        cells = wholePage(top < 21 ? 40 : 33);
        if (step == 21) EXPECTF(asked == MOST + 1, "asked %d times", asked);
        for (int i = 0; i < int(cells.size()); i++)
            EXPECTF(cells[i].drawing == (top + i ? 8 * top + i : walkerOwn), "row %d, cell %d: %d", top, i, cells[i].drawing);
        io.AddMousePosEvent(cells[10].middle.x, cells[10].middle.y);
        frame();
        io.AddMouseWheelEvent(0, step < 21 ? -1 : 1);
        frame();
    }
    EXPECTF(asked == 2 * (MOST + 1) - 56, "asked %d times", asked);
    pack = false;
    scale = 1;
    io.DisplaySize = ImVec2(640, 480);

    // Two hundred. A click on the name, the value and back again.
    walkerPoses = MOST;
    begin();
    crowd();
    photoChoose(0);
    for (int i = 0; i < 5; i++) key(ImGuiKey_DownArrow);
    const ImGuiWindow* window = ImGui::FindWindowByName("##photo");
    auto line = [&](float part) { // under the title and five others
        return ImVec2(window->Pos.x + window->Size.x * part, window->Pos.y + 6 + 22 * 6 + 10);
    };
    for (float part : {.2f, .6f}) {
        EXPECT(tapAt(line(part)) == PHOTO_SAME);
        EXPECT(frame() == PHOTO_SAME && !page().empty());
        EXPECT(tapAt(ImVec2(window->Pos.x + window->Size.x * part, window->Pos.y + 6 + 22 + 10)) == PHOTO_SAME);
        EXPECT(frame() == PHOTO_SAME && page().empty() && !photoMoved() && posed(WALKER, 0, 0, 0));
    }
    io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
    tapAt(line(.6f));
    frame();
    cells = wholePage(40);
    EXPECT(bars && window->Size.y > smallHeight + 100);
    const float across = (cells[7].min.x - cells[0].min.x) / 7, down = (cells[32].min.y - cells[0].min.y) / 4;
    for (int i = 0; i < 40; i++) {
        EXPECTF(cells[i].drawing == (i ? i : 2), "cell %d: %d", i, cells[i].drawing);
        EXPECT(std::abs(cells[i].min.x - cells[0].min.x - i % 8 * across) <= 1 && std::abs(cells[i].min.y - cells[0].min.y - i / 8 * down) <= 1);
    }
    EXPECT(cells[7].max.x < barAt.x - 4);
    // Down and up go through the rows and round, the chosen one always in sight.
    EXPECT(key(ImGuiKey_RightArrow) == PHOTO_REDRAW);
    int at = 1;
    for (int i = 0; i < 30; i++) {
        EXPECT(key(i & 1 ? ImGuiKey_DownArrow : ImGuiKey_GamepadDpadDown) == PHOTO_REDRAW);
        at = at / 8 == 25 ? at % 8 : std::min(at + 8, 200);
        EXPECTF(posed(WALKER, 0, at, 0), "%d, not %d", photoPose(WALKER).pose, at);
        for (int k = 0; k < 100 && chosenCell(page()) < 0; k++) frame();
        cells = page();
        const int chosen = chosenCell(cells);
        EXPECT(chosen >= 0 && cells[chosen].drawing == (at ? at : 2));
        if (chosen >= 0) EXPECT(cells[chosen].min.y >= window->Pos.y + 40 && cells[chosen].max.y <= window->Pos.y + window->Size.y - 40);
    }
    photoSetPose(WALKER, {.pose = 5});
    EXPECT(key(ImGuiKey_UpArrow) == PHOTO_REDRAW && posed(WALKER, 0, 200, 0)); // the last row has only one
    EXPECT(key(ImGuiKey_UpArrow) == PHOTO_REDRAW && posed(WALKER, 0, 192, 0));
    EXPECT(key(ImGuiKey_DownArrow) == PHOTO_REDRAW && posed(WALKER, 0, 200, 0));
    EXPECT(key(ImGuiKey_RightArrow) == PHOTO_REDRAW && posed(WALKER, 0, 0, 0));
    frame();
    cells = wholePage(40);
    EXPECT(cells[0].drawing == 2 && chosenCell(cells) == 0);

    // The wheel goes a row on and chooses nothing.
    io.AddMousePosEvent(cells[10].middle.x, cells[10].middle.y);
    frame();
    io.AddMouseWheelEvent(0, -2);
    EXPECT(frame() == PHOTO_SAME && posed(WALKER, 0, 0, 0) && !photoMoved());
    cells = wholePage(40);
    EXPECT(cells[0].drawing == 16 && chosenCell(cells) == -1);
    EXPECT(tapAt(cells[10].middle) == PHOTO_REDRAW && posed(WALKER, 0, 26, 0) && page()[0].drawing == 16);
    // Pulled along with a finger. It chooses nothing, and the camera stays.
    io.AddMousePosEvent(cells[33].middle.x, cells[33].middle.y);
    frame();
    io.AddMouseButtonEvent(0, true);
    frame();
    io.AddMousePosEvent(cells[33].middle.x, cells[33].middle.y - 2 * down);
    EXPECT(frame() == PHOTO_SAME);
    io.AddMouseButtonEvent(0, false);
    EXPECT(frame() == PHOTO_SAME && posed(WALKER, 0, 26, 0) && !photoMoved());
    cells = wholePage(40);
    EXPECT(cells[0].drawing == 32);
    // The bar, to its end and beyond.
    io.AddMousePosEvent(barAt.x, barAt.y);
    frame();
    io.AddMouseButtonEvent(0, true);
    frame();
    const float half = (barThumb.x + barThumb.y) / 2;
    io.AddMousePosEvent(barAt.x, half);
    EXPECT(frame() == PHOTO_SAME && std::abs(barAt.y - half) < 1); // it stays under the finger
    io.AddMousePosEvent(barAt.x, barThumb.y + 200);
    EXPECT(frame() == PHOTO_SAME);
    io.AddMouseButtonEvent(0, false);
    frame();
    cells = wholePage(33);
    EXPECT(cells[0].drawing == 168 && cells[32].drawing == 200 && posed(WALKER, 0, 26, 0) && !photoMoved());
    // Closed and opened again: at the chosen one.
    EXPECT(key(ImGuiKey_GamepadFaceRight) == PHOTO_SAME && page().empty());
    EXPECT(key(ImGuiKey_Enter) == PHOTO_SAME);
    cells = wholePage(40);
    EXPECT(chosenCell(cells) == 18 && cells[18].drawing == 26);
    // Hidden and shown again.
    EXPECT(key(ImGuiKey_H) == PHOTO_SAME && !ImGui::GetDrawData()->TotalVtxCount);
    EXPECT(key(ImGuiKey_H) == PHOTO_SAME && wholePage(40)[18].chosen);
    // It gives way with the panel while the camera moves, and goes when the figure is out of the picture.
    EXPECT(frame({.5f, 0, 0}, 50) == PHOTO_REDRAW);
    const PhotoLens lens = {0, 0, 1, 0, 0, 320, 224};
    photoFiguresBegin(&lens);
    EXPECT(frame() == PHOTO_SAME && page().empty());
    crowd();
    EXPECT(frame() == PHOTO_SAME && page().empty() && posed(WALKER, 0, 26, 0));
    // Nor does it stay for the others who are left in it.
    EXPECT(tapAt(line(.2f)) == PHOTO_SAME && frame() == PHOTO_SAME && !page().empty());
    photoFiguresBegin(&lens);
    stand({.id = CHILD, .sides = 2, .poses = 3, .own = 1, .sheet = sheet(3, OTHERS)}, 280, 100);
    EXPECT(frame() == PHOTO_SAME && page().empty() && photoPoseLine.shown());
    crowd();
    EXPECT(frame() == PHOTO_SAME && page().empty());
    // Sixteen others are posed: no pose for this one.
    photoSetPose(WALKER, {});
    for (int i = 0; i < PHOTO_POSED; i++) photoSetPose(100 + i, {.turn = 1});
    EXPECT(key(ImGuiKey_Enter) == PHOTO_SAME && !page().empty());
    before = buzzes;
    const int heard = sounds;
    EXPECT(key(ImGuiKey_DownArrow) == PHOTO_SAME && buzzes == before + 1 && sounds == heard + 1 && posed(WALKER, 0, 0, 0));
    begin();
    // Only looked at, never changed.
    EXPECT(!std::memcmp(videoBefore[0], vramShadow[0], 1024 * 256 * 2));
    walkerPoses = 5;
    crowd();
    EXPECT(!std::memcmp(videoBefore, vramShadow, sizeof vramShadow) && !std::memcmp(sheetsBefore, sheets, sizeof sheets));
    takes = 0; // pictures() counts its own
}

static void pictures() {
    begin();
    ImGuiIO& io = ImGui::GetIO();
    io.AddKeyEvent(ImGuiKey_Enter, true);
    for (int i = 0; i < 60; i++) EXPECT(frame() == PHOTO_SAME && takes == 1);
    io.AddKeyEvent(ImGuiKey_Enter, false);
    frame();
    EXPECT(key(ImGuiKey_GamepadFaceUp) == PHOTO_SAME && !ImGui::GetDrawData()->TotalVtxCount);
    EXPECT(key(ImGuiKey_GamepadFaceDown) == PHOTO_SAME && takes == 2);
    EXPECT(key(ImGuiKey_H) == PHOTO_SAME && ImGui::GetDrawData()->TotalVtxCount && takes == 2);
    loading = true;
    io.AddKeyEvent(ImGuiKey_Enter, true);
    EXPECT(frame() == PHOTO_REDRAW && takes == 2);
    io.AddKeyEvent(ImGuiKey_Enter, false);
    EXPECT(frame({1, 1, 1}, 1999) == PHOTO_REDRAW && takes == 2 && !photoMoved());
    EXPECT(frame({}, 1) == PHOTO_SAME && takes == 3);
    EXPECT(frame() == PHOTO_SAME && takes == 3);
    loading = false;
    begin();
    loading = true;
    io.AddKeyEvent(ImGuiKey_Enter, true);
    EXPECT(frame() == PHOTO_REDRAW && takes == 3);
    io.AddKeyEvent(ImGuiKey_Enter, false);
    loading = false;
    EXPECT(frame() == PHOTO_SAME && takes == 4);
    large = true;
    io.AddKeyEvent(ImGuiKey_Enter, true);
    EXPECT(frame() == PHOTO_SAME && takes == 5);
    ImGuiWindow* note = ImGui::FindWindowByName("##taking");
    EXPECT(note && note->Active && !note->Hidden);
    io.AddKeyEvent(ImGuiKey_Enter, false);
    large = false;
    EXPECT(frame() == PHOTO_SAME && !note->Active);
    EXPECT(key(ImGuiKey_H) == PHOTO_SAME);
    begin();
    EXPECT(ImGui::GetDrawData()->TotalVtxCount && takes == 5);
    static int left;
    left = 3;
    photoPanelSettling([] { return left-- > 0; });
    io.AddKeyEvent(ImGuiKey_Enter, true);
    EXPECT(frame() == PHOTO_REDRAW && takes == 5);
    io.AddKeyEvent(ImGuiKey_Enter, false);
    EXPECT(frame() == PHOTO_REDRAW && takes == 5);
    EXPECT(frame() == PHOTO_REDRAW && takes == 5);
    EXPECT(frame() == PHOTO_SAME && takes == 6);
    left = 3;
    begin();
    EXPECT(left == 3);
    io.AddKeyEvent(ImGuiKey_P, true);
    GImGui->WantTextInputNextFrame = 1;
    EXPECT(frame({1, 1, 1}) == PHOTO_SAME && !photoMoved());
    io.AddKeyEvent(ImGuiKey_P, false);
    EXPECT(frame() == PHOTO_SAME);
}

using Lines = std::vector<std::string>;

// What a picture as large as the one on the screen would show.
static ImVector<ImDrawVert> saved(Lines* lines) {
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    ImDrawList list(ImGui::GetDrawListSharedData());
    list._ResetForNewFrame();
    list.PushTexture(ImGui::GetIO().Fonts->TexRef);
    list.PushClipRect(ImVec2(0, 0), size, false);
    photo::framePicture(&list, ImVec2(size.x - 20, size.y - 40));
    for (const TextRow& row : listText(list)) lines->push_back(row.text);
    return list.VtxBuffer;
}
static const ImVector<ImDrawVert>& onScreen() {
    return ImGui::GetBackgroundDrawList(ImGui::GetMainViewport())->VtxBuffer;
}
static Lines caption() {
    Lines lines;
    saved(&lines);
    return lines;
}

static bool writing() {
    const ImGuiWindow* window = ImGui::FindWindowByName("##photo-line");
    return window && window->Active;
}
static void type(const char* text) {
    ImGui::GetIO().AddInputCharactersUTF8(text);
    EXPECT(frame() == PHOTO_SAME && frame() == PHOTO_SAME);
}
static std::string typed() {
    const ImGuiInputTextState* state = ImGui::GetInputTextState(ImGui::GetActiveID());
    return state ? std::string(state->TextA.Data, size_t(state->TextLen)) : "no field";
}
static void paste() { // over the whole line
    ImGuiIO& io = ImGui::GetIO();
    io.AddKeyEvent(ImGuiMod_Ctrl, true);
    key(ImGuiKey_A);
    key(ImGuiKey_V);
    io.AddKeyEvent(ImGuiMod_Ctrl, false);
    frame();
}
static void click(ImVec2 at) {
    ImGuiIO& io = ImGui::GetIO();
    io.AddMousePosEvent(at.x, at.y);
    frame();
    for (bool down : {true, false, false}) {
        io.AddMouseButtonEvent(0, down);
        frame();
    }
}

// Where this button is, found with the mouse.
static ImVec2 buttonAt(const char* id, const char* name = "##photo") {
    ImGuiWindow* window = ImGui::FindWindowByName(name);
    for (float y = window->Pos.y + window->Size.y - 8; y > window->Pos.y; y -= 8)
        for (float x = window->Pos.x + 8; x < window->Pos.x + window->Size.x; x += 8) {
            ImGui::GetIO().AddMousePosEvent(x, y);
            frame();
            if (GImGui->HoveredId == window->GetID(id)) return ImVec2(x, y);
        }
    EXPECTF(false, "no button %s", id);
    return ImVec2(0, 0);
}

// The caption's own button, wherever one is on the screen.
static void captionButton() {
    ImGuiIO& io = ImGui::GetIO();
    const Lines both{"Lahan Village, 3:42"};
    begin();
    EXPECT(caption().empty() && !photo::frameShown() && !onScreen().Size && photo::captionTop() == FLT_MAX);
    const int before = takes, hidden = photoHide();
    for (ImGuiKey code : {ImGuiKey_C, ImGuiKey_GamepadFaceLeft}) {
        EXPECT(key(code) == PHOTO_SAME && caption() == both && photo::frameShown() && onScreen().Size);
        EXPECT(key(code) == PHOTO_SAME && caption().empty() && !photo::frameShown() && !onScreen().Size);
    }
    io.AddKeyEvent(ImGuiKey_C, true);
    for (int i = 0; i < 60; i++) frame();
    EXPECT(caption() == both);
    io.AddKeyEvent(ImGuiKey_C, false);
    // The panel moves with it, and the button is in it at both places.
    for (int i = 0; i < 2; i++) {
        click(buttonAt("##caption"));
        EXPECT(caption() == (i ? both : Lines{}));
    }
    // Hidden, the panel stays so.
    EXPECT(key(ImGuiKey_H) == PHOTO_SAME && !ImGui::FindWindowByName("##photo")->Active && onScreen().Size);
    EXPECT(key(ImGuiKey_C) == PHOTO_SAME && !ImGui::GetDrawData()->TotalVtxCount);
    EXPECT(key(ImGuiKey_GamepadFaceLeft) == PHOTO_SAME && caption() == both && onScreen().Size);
    EXPECT(key(ImGuiKey_H) == PHOTO_SAME && ImGui::FindWindowByName("##photo")->Active);
    // In every list too. The photo has it when it is on the picture.
    EXPECT(key(ImGuiKey_UpArrow) == PHOTO_SAME && key(ImGuiKey_RightArrow) == PHOTO_SAME);
    EXPECT(key(ImGuiKey_C) == PHOTO_SAME && caption().empty() && takes == before && photoHide() == hidden);
    EXPECT(key(ImGuiKey_Enter) == PHOTO_SAME && takes == before + 1 && captionTaken.empty());
    EXPECT(key(ImGuiKey_C) == PHOTO_SAME && caption() == both);
    EXPECT(key(ImGuiKey_Enter) == PHOTO_SAME && takes == before + 2 && captionTaken == both);
    // It stays as it was at the press while the picture waits for its textures.
    loading = true;
    io.AddKeyEvent(ImGuiKey_Enter, true);
    EXPECT(frame() == PHOTO_REDRAW && takes == before + 2);
    io.AddKeyEvent(ImGuiKey_Enter, false);
    io.AddKeyEvent(ImGuiKey_C, true);
    EXPECT(frame() == PHOTO_REDRAW && caption() == both);
    io.AddKeyEvent(ImGuiKey_C, false);
    loading = false;
    EXPECT(frame() == PHOTO_SAME && takes == before + 3 && captionTaken == both);
    EXPECT(key(ImGuiKey_Escape) == PHOTO_SAME && key(ImGuiKey_C) == PHOTO_SAME && caption().empty());
}

static void captions() {
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(1280, 720);
    fieldNumber = 1 | 0xC000; // in a Gear
    g_playTimeInVsync = ((3 * 60 + 42) * 60 + 59) * 60 + 59;
    captionButton();
    begin();
    EXPECT(key(ImGuiKey_UpArrow) == PHOTO_SAME && key(ImGuiKey_RightArrow) == PHOTO_SAME);
    // Clicking the first row's left arrow steps backward instead of closing the submenu; keyboard Left still closes it.
    {
        const ImGuiWindow* panel = ImGui::FindWindowByName("##photo");
        const float y = panel->Pos.y + 38 * scale;
        const ImVec2 leftArrow(panel->Pos.x + 103 * scale, y), rightArrow(panel->Pos.x + 230 * scale, y);
        click(rightArrow);
        EXPECT(photo::frameShown());
        click(leftArrow);
        EXPECT(!photo::frameShown());
        click(leftArrow);
        EXPECT(photo::frameShown());
        click(rightArrow);
        EXPECT(!photo::frameShown());
        EXPECT(key(ImGuiKey_LeftArrow) == PHOTO_SAME && !photo::frameShown());
        EXPECT(key(ImGuiKey_RightArrow) == PHOTO_SAME && !photo::frameShown());
    }
    for (int i = 1; i <= photo::FRAME_COUNT; i++) {
        EXPECT(key(ImGuiKey_RightArrow) == PHOTO_SAME && photo::frameShown() == (i < photo::FRAME_COUNT));
        EXPECT((onScreen().Size > 0) == (i < photo::FRAME_COUNT) && caption().empty());
    }
    // Place and play time are chosen at first. What is changed shows at once.
    EXPECT(key(ImGuiKey_DownArrow) == PHOTO_SAME && key(ImGuiKey_RightArrow) == PHOTO_SAME);
    EXPECT(caption() == Lines{"3:42"});
    EXPECT(key(ImGuiKey_LeftArrow) == PHOTO_SAME && caption() == Lines{"Lahan Village, 3:42"});
    EXPECT(key(ImGuiKey_C) == PHOTO_SAME && caption().empty() && key(ImGuiKey_DownArrow) == PHOTO_SAME);
    EXPECT(key(ImGuiKey_LeftArrow) == PHOTO_SAME && caption() == Lines{"Lahan Village"});
    EXPECT(key(ImGuiKey_RightArrow) == PHOTO_SAME && caption() == Lines{"Lahan Village, 3:42"});
    // The same on the screen, where the picture begins at 10, 20, and in the file.
    Lines lines;
    const ImVector<ImDrawVert> file = saved(&lines), &screen = onScreen();
    bool same = file.Size > 0 && file.Size == screen.Size;
    for (int i = 0; same && i < file.Size; i++) {
        const ImVec2 a = file[i].pos, b = screen[i].pos;
        same = a.x + 10 == b.x && a.y + 20 == b.y && file[i].col == screen[i].col;
    }
    EXPECT(same);

    // A line of one's own. Nothing is written yet, so switching it on asks for it. Hidden, the caption is there
    // while one writes.
    key(ImGuiKey_C);
    const int before = takes, hidden = photoHide();
    EXPECT(key(ImGuiKey_DownArrow) == PHOTO_SAME && key(ImGuiKey_RightArrow) == PHOTO_SAME && writing());
    frame();
    frame();
    EXPECT(io.WantTextInput && typed().empty() && caption() == Lines{"Lahan Village, 3:42"});
    for (ImGuiKey code : {ImGuiKey_P, ImGuiKey_H, ImGuiKey_C, ImGuiKey_F1, ImGuiKey_Home, ImGuiKey_LeftArrow,
                          ImGuiKey_RightArrow, ImGuiKey_UpArrow, ImGuiKey_DownArrow, ImGuiKey_GamepadL1,
                          ImGuiKey_GamepadFaceUp, ImGuiKey_GamepadFaceLeft})
        EXPECT(key(code) == PHOTO_SAME && writing());
    EXPECT(frame({1, 1, 1, 1, 1}) == PHOTO_SAME && !photoMoved());
    type("p, 100% %s ");
    EXPECT(caption() == (Lines{"Lahan Village, 3:42", "p, 100% %s"}));
    EXPECT(key(ImGuiKey_Escape) == PHOTO_SAME && !writing() && caption().empty());
    EXPECT(key(ImGuiKey_LeftArrow) == PHOTO_SAME && writing());
    frame();
    type("p, 100% %s ");
    EXPECT(key(ImGuiKey_Enter) == PHOTO_SAME && !writing() && !io.WantTextInput);
    EXPECT(caption() == (Lines{"Lahan Village, 3:42", "p, 100% %s"}) && takes == before && photoHide() == hidden);

    // Written again, the whole line is selected. Esc, Cancel and the pad's button leave it as it was.
    const ImGuiKey cancels[] = {ImGuiKey_Escape, ImGuiKey_GamepadFaceRight, ImGuiKey_None};
    for (ImGuiKey cancel : cancels) {
        EXPECT(key(ImGuiKey_Enter) == PHOTO_SAME && writing());
        frame();
        type("Another");
        EXPECT(typed() == "Another" && caption()[1] == "Another");
        if (cancel != ImGuiKey_None) EXPECT(key(cancel) == PHOTO_SAME);
        else click(buttonAt("##cancel", "##photo-line"));
        EXPECT(!writing() && caption().size() == 2 && caption()[1] == "p, 100% %s");
    }
    // The key that opened the field is still held.
    io.AddKeyEvent(ImGuiKey_Enter, true);
    frame();
    for (int i = 0; i < 60; i++) EXPECT(frame() == PHOTO_SAME && writing());
    io.AddKeyEvent(ImGuiKey_Enter, false);
    frame();
    // At most 60 characters. A full line takes no more, wherever they would go.
    type(std::string(70, 'a').c_str());
    EXPECT(typed() == std::string(60, 'a'));
    key(ImGuiKey_LeftArrow);
    type("b");
    EXPECT(typed() == std::string(60, 'a'));
    ImGui::SetClipboardText(std::string(200, 'c').c_str());
    paste();
    EXPECT(typed() == std::string(60, 'c'));
    ImGui::SetClipboardText("one\ntwo \xC3\xA9");
    paste();
    EXPECT(typed() == "one two \xC3\xA9");
    // A click beside the field doesn't end it.
    click(ImVec2(5, 700));
    frame();
    frame();
    EXPECT(writing() && ImGui::IsAnyItemActive() && typed() == "one two \xC3\xA9");
    type("!");
    click(buttonAt("##keep", "##photo-line"));
    EXPECT(!writing() && caption() == (Lines{"Lahan Village, 3:42", "one two \xC3\xA9!"}));
    // Off and on again keeps it. An empty one is off.
    EXPECT(key(ImGuiKey_RightArrow) == PHOTO_SAME && caption() == Lines{"Lahan Village, 3:42"} && !writing());
    EXPECT(key(ImGuiKey_C) == PHOTO_SAME && caption().empty());
    EXPECT(key(ImGuiKey_LeftArrow) == PHOTO_SAME && caption().size() == 2);
    key(ImGuiKey_Enter);
    frame();
    key(ImGuiKey_Delete);
    EXPECT(typed().empty() && key(ImGuiKey_GamepadFaceDown) == PHOTO_SAME && !writing());
    EXPECT(caption() == Lines{"Lahan Village, 3:42"});
    key(ImGuiKey_Enter);
    frame();
    type("Ours");
    key(ImGuiKey_Enter);
    EXPECT(caption() == (Lines{"Lahan Village, 3:42", "Ours"}));

    // What one sees is what is saved.
    captionTaken.clear();
    key(ImGuiKey_UpArrow);
    EXPECT(key(ImGuiKey_Enter) == PHOTO_SAME && takes == before + 1);
    EXPECT(captionTaken == (Lines{"Lahan Village, 3:42", "Ours"}));

    // The choices stay for the next photo; place and time are that moment's.
    g_playTimeInVsync += 5 * 3600;
    frame();
    EXPECT(caption()[0] == "Lahan Village, 3:42");
    begin();
    EXPECT(caption() == (Lines{"Lahan Village, 3:47", "Ours"}));
    begin(game::PC_PHOTO_BATTLE);
    EXPECT(caption() == (Lines{"Lahan Village, 3:47", "Ours"}));
    begin(game::PC_PHOTO_WORLDMAP);
    EXPECT(caption() == (Lines{"World map, 3:47", "Ours"}));
    fieldNumber = 0x400 | 3; // a battle on the world map
    begin(game::PC_PHOTO_BATTLE);
    EXPECT(caption() == (Lines{"World map, 3:47", "Ours"}));
    // No story, no place and no play time.
    int count;
    const PhotoLine* tools = photoFrameLine.list(&count);
    fieldNumber = 1;
    for (int* fight : {&versus, &practice}) {
        *fight = fight == &versus ? int(PC_VERSUS_IN) : 1;
        begin(game::PC_PHOTO_BATTLE);
        EXPECT(caption() == Lines{"Ours"} && !tools[1].shown() && !tools[2].shown());
        // Without a line of one's own there is nothing to show.
        tools[3].change(1);
        for (int i = 0; i < 2; i++) {
            const int refused = buzzes;
            EXPECT(key(ImGuiKey_C) == PHOTO_SAME && buzzes == refused + 1 && caption().empty());
        }
        tools[3].change(1);
        EXPECT(caption() == Lines{"Ours"});
        *fight = 0;
    }
    // The title screen has no name.
    fieldNumber = 490;
    begin();
    EXPECT(caption() == (Lines{"3:47", "Ours"}) && tools[1].shown() && !strcmp(tools[1].value(), "no name here"));
    const int refused = buzzes;
    tools[1].change(1);
    EXPECT(buzzes == refused + 1 && caption() == (Lines{"3:47", "Ours"}));
    fieldNumber = 1;
    begin();
    EXPECT(caption() == (Lines{"Lahan Village, 3:47", "Ours"}));
    for (int i = 1; i < count; i++) tools[i].change(1);
    EXPECT(!photo::frameShown());
    // As it was at first, for what follows.
    for (int i = 1; i < 3; i++) tools[i].change(1);
    EXPECT(caption() == Lines{"Lahan Village, 3:47"} && key(ImGuiKey_C) == PHOTO_SAME && !photo::frameShown());
}

static bool windowSays(const char* name, const char* text) {
    const ImGuiWindow* window = ImGui::FindWindowByName(name);
    if (window && window->Active)
        for (const TextRow& row : listText(*window->DrawList))
            if (row.text.find(text) != std::string::npos) return true;
    return false;
}

static void wideFrames() {
    ImGuiIO& io = ImGui::GetIO();
    begin();
    EXPECT(key(ImGuiKey_UpArrow) == PHOTO_SAME && key(ImGuiKey_RightArrow) == PHOTO_SAME);
    for (int kind = photo::FRAME_NONE; kind < photo::FRAME_COUNT; kind++) {
        for (int width : {1149, 1150, 1151}) {
            io.DisplaySize = ImVec2(float(width + 20), 540); // the visible picture is width by 500
            EXPECT(frame() == PHOTO_SAME);
            const bool marked = kind == photo::FRAME_BARS && width >= 1150;
            EXPECT(windowSays("##photo", "Already wide enough") == marked);
            if (kind == photo::FRAME_BARS) {
                EXPECT(windowSays("##photo", "Black bars"));
                EXPECT(onScreen().Size == (marked ? 0 : 8)); // two rectangles, or none
            }
        }
        EXPECT(key(ImGuiKey_RightArrow) == PHOTO_SAME);
    }
}

static void unsupportedLine() {
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(640, 480);
    begin();
    int count;
    const PhotoLine& own = photoFrameLine.list(&count)[3];
    auto edit = [&] {
        own.enter();
        for (int i = 0; i < 3; i++) EXPECT(frame() == PHOTO_SAME);
    };
    auto warning = [] { return windowSays("##photo-line", "These characters cannot be shown."); };
    const char* emoji = "\xF0\x9F\x98\x80";
    edit();
    type("Before");
    EXPECT(key(ImGuiKey_Enter) == PHOTO_SAME && !writing());
    const Lines before = caption();
    EXPECT(before.size() == 2 && before.back() == "Before");
    edit();
    type(emoji);
    const std::string entered = typed();
    EXPECT(!entered.empty() && photo::frameLine(entered.c_str()).empty() && !warning());
    EXPECT(key(ImGuiKey_Enter) == PHOTO_SAME && writing() && warning());
    EXPECT(frame() == PHOTO_SAME && typed() == entered && warning());
    EXPECT(key(ImGuiKey_Escape) == PHOTO_SAME && !writing() && caption() == before);

    io.DisplaySize = ImVec2(360, 176); // too little space above the caption for the keyboard hint
    edit();
    EXPECT(!windowSays("##photo-line", "A keyboard is needed"));
    type(emoji);
    EXPECT(key(ImGuiKey_GamepadFaceDown) == PHOTO_SAME && writing() && warning());
    EXPECT(frame() == PHOTO_SAME && warning());
    type("After");
    EXPECT(writing() && !warning());
    EXPECT(key(ImGuiKey_Enter) == PHOTO_SAME && !writing());
    EXPECT(caption().size() == 2 && caption().back() == "After");
    edit();
    type("One \xF0\x9F\x98\x80word");
    EXPECT(key(ImGuiKey_Enter) == PHOTO_SAME && !writing());
    EXPECT(caption().size() == 2 && caption().back() == "One word");
    edit();
    type(" \xC2\xA0\xE3\x80\x80 ");
    EXPECT(key(ImGuiKey_Enter) == PHOTO_SAME && !writing() && caption().size() == 1);
    EXPECT(key(ImGuiKey_C) == PHOTO_SAME && !photo::frameShown());
}

// The caption's window stays free: the panel is above it on every page, and so is the field for the player's own
// line, which keeps to the upper half as a phone's keyboard covers the lower one. The borders reach 8 pixels out.
static void frameLayout(ImVec2 size) {
    ImGuiWindow* panel = ImGui::FindWindowByName("##photo");
    const ImVec2 corner = panel->Pos;
    auto above = [&](const ImGuiWindow* window) {
        return window && window->Active && window->Pos.x >= 8 && window->Pos.y >= 8 && window->ScrollMax.y == 0 &&
               window->Pos.x + window->Size.x <= size.x - 8 &&
               window->Pos.y + window->Size.y + 8 < captionBox.Min.y - 8;
    };
    int count;
    const PhotoLine* tools = photoFrameLine.list(&count);
    for (int kind = photo::FRAME_NONE; kind < photo::FRAME_COUNT; kind++) {
        EXPECT(key(ImGuiKey_C) == PHOTO_SAME && frame() == PHOTO_SAME && !caption().empty());
        EXPECTF(above(panel), "%gx%g, frame %d: the panel ends at %g, the caption begins at %g", size.x, size.y, kind,
                panel->Pos.y + panel->Size.y, captionBox.Min.y);
        photoAllow(0, 0, 0); // and with the explanation that this place can't be turned
        frame();
        EXPECT(frame() == PHOTO_SAME && above(panel));
        photoAllow(1, 0, 0);
        EXPECT(key(ImGuiKey_UpArrow) == PHOTO_SAME && key(ImGuiKey_RightArrow) == PHOTO_SAME && above(panel));
        EXPECT(key(ImGuiKey_C) == PHOTO_SAME && caption().empty());
        EXPECT(panel->Pos.y + panel->Size.y == size.y - 12); // back at the bottom
        tools[3].enter();
        for (int i = 0; i < 4; i++) EXPECT(frame() == PHOTO_SAME);
        type("One line");
        const ImGuiWindow* window = ImGui::FindWindowByName("##photo-line");
        EXPECT(!panel->Active && caption().size() == 2);
        EXPECTF(above(window), "%gx%g, frame %d: the field ends at %g, the caption begins at %g", size.x, size.y, kind,
                window->Pos.y + window->Size.y, captionBox.Min.y);
        EXPECT(window && window->Pos.y + window->Size.y <= size.y * (size.y > 240 ? .5f : .7f));
        EXPECT(window && window->ContentSize.x <= window->ContentRegionRect.GetWidth());
        EXPECT(key(ImGuiKey_Escape) == PHOTO_SAME && !writing() && panel->Active && caption().empty());
        EXPECT(key(ImGuiKey_RightArrow) == PHOTO_SAME); // the next kind of frame, in the end none
        EXPECT(key(ImGuiKey_Escape) == PHOTO_SAME && panel->Pos.x == corner.x && panel->Pos.y == corner.y);
        key(ImGuiKey_DownArrow);
    }
    EXPECT(!photo::frameShown());
}

static void layouts() {
    ImGuiIO& io = ImGui::GetIO();
    for (ImVec2 size : {ImVec2(320, 240), ImVec2(640, 360), ImVec2(840, 360), ImVec2(1280, 360), ImVec2(360, 800)}) {
        io.DisplaySize = size;
        begin();
        frame();
        ImGuiWindow* window = ImGui::FindWindowByName("##photo");
        EXPECT(window && window->Pos.x >= 8 && window->Pos.y >= 8);
        EXPECT(window && window->Pos.x + window->Size.x <= size.x - 8 &&
               window->Pos.y + window->Size.y <= size.y - 8);
        EXPECT(window && window->ScrollMax.y == 0);
        frameLayout(size);
        // Press the right arrow and drag from the panel into the scene.
        ImVec2 pos = window->Pos;
        io.AddMousePosEvent(pos.x + window->Size.x - 16, pos.y + 39);
        frame();
        io.AddMouseButtonEvent(0, true);
        frame();
        io.AddMouseButtonEvent(0, false);
        EXPECT(frame() == PHOTO_REDRAW && photoHide() == PHOTO_HIDE_PARTY);
        io.AddMouseButtonEvent(0, true);
        frame();
        io.AddMousePosEvent(300, 30);
        frame();
        io.AddMouseButtonEvent(0, false);
        EXPECT(frame() == PHOTO_SAME && !photoMoved());
        // On a fixed view a translated explanation takes the tools' place.
        photoAllow(0, 0, 0);
        frame();
        frame();
        EXPECT(window->Pos.y >= 8 && window->ScrollMax.y == 0);
        // Hide by touch, then tap on the picture to show the controls again.
        buttonAt("##hide");
        io.AddMouseButtonEvent(0, true);
        frame();
        io.AddMouseButtonEvent(0, false);
        frame();
        EXPECT(frame() == PHOTO_SAME && !ImGui::GetDrawData()->TotalVtxCount);
        io.AddMousePosEvent(290, 30);
        frame(); // ImGui processes a touch position before the press
        io.AddMouseButtonEvent(0, true);
        frame();
        io.AddMouseButtonEvent(0, false);
        frame();
        EXPECT(frame() == PHOTO_SAME && ImGui::GetDrawData()->TotalVtxCount && !photoMoved());
    }
}

// The figures' lines and their page stay in the window, the page over its buttons, whatever their words are.
static void pageLayouts() {
    ImGuiIO& io = ImGui::GetIO();
    for (ImVec2 size : {ImVec2(120, 100), ImVec2(320, 240), ImVec2(640, 360), ImVec2(360, 800)})
        for (int count : {1, 20, int(MOST)}) {
            io.DisplaySize = size;
            walkerPoses = count;
            begin();
            crowd();
            photoChoose(0);
            for (int i = 0; i < 5; i++) key(ImGuiKey_DownArrow);
            const ImGuiWindow* window = ImGui::FindWindowByName("##photo");
            ImVec2 end;
            auto inside = [&] {
                end = ImVec2(window->Pos.x + window->Size.x, window->Pos.y + window->Size.y);
                return window->Pos.x >= 8 && window->Pos.y >= 8 && end.x <= size.x - 8 && end.y <= size.y - 8 && window->ScrollMax.y == 0;
            };
            EXPECT(inside());
            EXPECT(key(ImGuiKey_Enter) == PHOTO_SAME);
            size_t seen = 0;
            for (int still = 0; still < 3; still = page().size() == seen ? still + 1 : 0) {
                seen = page().size();
                frame();
            }
            EXPECT(inside());
            const float row = std::min(22.0f, (size.y - 36) / 5);
            const std::vector<Cell> cells = page();
            EXPECTF(cells.size() >= size_t(std::min(count + 1, 7)), "%d of %d", int(cells.size()), count);
            for (const Cell& c : cells)
                EXPECT(c.min.x >= window->Pos.x + 6 && c.max.x <= end.x - 6 && c.max.x - c.min.x >= 5 &&
                       c.min.y >= window->Pos.y + 6 + 2 * row - 1 && c.max.y <= end.y - 6 - 2 * row);
            EXPECT(tapAt(cells.back().middle) == PHOTO_REDRAW && posed(WALKER, 0, int(cells.size()) - 1, 0));
        }
    walkerPoses = 5;
}

// The panel's letters in the order they are drawn: each from where it begins to where the next one may, the size of its
// text and whether its end is cut off.
struct Letter { float x, right, y, size; bool cut; };
static std::vector<Letter> letters() {
    std::vector<Letter> found;
    const auto& points = ImGui::FindWindowByName("##photo")->DrawList->VtxBuffer;
    for (int i = 0; i + 3 < points.Size; i += 4)
        if (const ImFontGlyph* glyph = listGlyph(points[i].uv)) {
            const ImVec2 from = points[i].pos, to = points[i + 2].pos;
            const float scale = (to.y - from.y) / (glyph->Y1 - glyph->Y0), x = from.x - glyph->X0 * scale;
            float size = 0;
            auto& bakes = ImGui::GetIO().Fonts->Builder->BakedPool;
            for (int k = 0; k < bakes.Size; k++)
                if (glyph >= bakes[k].Glyphs.begin() && glyph < bakes[k].Glyphs.end()) size = bakes[k].Size * scale;
            found.push_back({x, x + glyph->AdvanceX * scale, from.y - glyph->Y0 * scale, size,
                             to.x - from.x < (glyph->X1 - glyph->X0) * scale - .1f});
        }
    return found;
}

// However large the menu's text is, no word runs into the next one: a title ends before the button beside it, a name
// before its value. (The letters take whole pixels, so a shrunk text is wider than its size says.) None loses its end or
// a stroke, and none is smaller than the 13 rows the game's have. In an ordinary window, at usual sizes, the panel stays
// narrow.
static void largeText() {
    ImGuiStyle& style = ImGui::GetStyle();
    const float usual = style.FontSizeBase;
    showList = true;
    auto count = [](const char* text) {
        ImDrawList list(ImGui::GetDrawListSharedData());
        list._ResetForNewFrame();
        list.PushTexture(ImGui::GetIO().Fonts->TexRef);
        list.PushClipRect(ImVec2(0, 0), ImVec2(9999, 99), false);
        list.AddText(ImVec2(0, 0), IM_COL32_WHITE, tr(text));
        return size_t(list.VtxBuffer.Size / 4);
    };
    int percent;
    auto apart = [&](size_t end, float least, const char* what) { // the letters before this one and those from it on
        const std::vector<Letter> all = letters();
        const float smallest = std::min(ImGui::GetFontSize(), 13.0f) - .01f;
        auto whole = [](float size) { return std::abs(size - std::round(size)) < .01f; };
        const char* code = l10nLanguageCode(l10nLanguage());
        EXPECTF(end && end < all.size() && all[end].x - all[end - 1].right >= least * scale, "%s, %d%%, %s: %g between them",
                code, percent, what, end && end < all.size() ? all[end].x - all[end - 1].right : -1);
        const ImGuiWindow* window = ImGui::FindWindowByName("##photo");
        for (size_t i = 0; i < all.size(); i++)
            EXPECTF(all[i].right <= window->Pos.x + window->Size.x - 5.9f * scale && !all[i].cut && all[i].size > smallest && whole(all[i].size) &&
                    (!i || std::abs(all[i].y - all[i - 1].y) > 8 || all[i].x >= all[i - 1].right - .1f),
                    "%s, %d%%, %s: letter %d, size %g%s", code, percent, what, int(i), all[i].size, all[i].cut ? ", cut" : "");
        if (scale == 2 && percent <= 100) EXPECTF(window->Size.x == 248 * scale, "%s, %d%%, %s: %g wide", code, percent, what, window->Size.x);
    };
    for (scale = 1; scale <= 2; scale++) {
        ImGui::GetIO().DisplaySize = ImVec2(640 * scale, 480 * scale);
        for (percent = 75; percent <= 150; percent += 5) {
            style.FontSizeBase = 13 * scale * percent / 100.f;
            begin();
            frame();
            apart(count("Photo mode"), 4, "the first title");
            longNames = true;
            for (int list = 0; list < 2; list++) { // frame and caption, then the list of long names
                begin();
                for (int up = 0; up <= list; up++) key(ImGuiKey_UpArrow);
                key(ImGuiKey_Enter);
                frame();
                const size_t title = count(list ? "Test tools" : "Frame and caption");
                apart(title, 4, list ? "the list's title" : "the long title");
                if (list) apart(title + count(NC_("key", "Home")) + count("Reset") + count("As in your settings"), 3, "a name and its value");
            }
            longNames = false;
        }
    }
    scale = 1;
    showList = false;
    style.FontSizeBase = usual;
}

int main() {
    testSetEnv("XG_SETTINGS", "none");
    testSetEnv("XG_LANG_DIR", "none");
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(640, 480);
    io.BackendFlags |= ImGuiBackendFlags_HasGamepad | ImGuiBackendFlags_RendererHasTextures;
    camera();
    pointer();
    original();
    panel();
    lists();
    figures();
    poses();
    pictures();
    wideFrames();
    unsupportedLine();
    captions();
    EXPECT(l10nLanguageCount() >= 11);
    for (int lang = 0; lang < l10nLanguageCount(); lang++) {
        l10nSetLanguage(lang);
        EXPECT(l10nLanguage() == lang);
        layouts();
        pageLayouts();
        largeText();
    }
    for (ImTextureData* tex : io.Fonts->TexList) tex->SetStatus(ImTextureStatus_WantDestroy);
    finishTextures();
    ImGui::DestroyContext();
    printf("ui_phototest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
