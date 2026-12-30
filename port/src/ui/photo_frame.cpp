// Frame and caption of a photo (photo_frame.h): the list's lines, the field for the player's own line, and the
// drawing. What was chosen stays for the next photo until the game is closed.
#include "photo_frame.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "imgui_internal.h"
#include "l10n.h"
#include "photo_panel.h"
#include "place_names.h"
#include "sfx.h"
#include "skin.h"

// Only the frame kinds. Keep the game's C library declarations out of C++'s.
namespace game {
#include "pc_photo.h"
}
#include "pc_arena.h"
extern "C" {
int presentPictureRect(int rect[4]); // gpu/gpu.h
int gpuTextureField(void);           // system/options.c
extern int32_t g_playTimeInVsync;    // the game's own clock, 60 a second
}

namespace photo {
namespace {

constexpr int ROWS = 13; // of a letter's own pixels in a line (skin.cpp)
constexpr int MAX_CHARACTERS = 60, MAX_BYTES = 3 * MAX_CHARACTERS;
static_assert(IM_UNICODE_CODEPOINT_MAX == 0xFFFF, "a character of the interface has three bytes at most");

// Shares of the picture's height, or of its width where that is less.
constexpr float LETTERS = 0.036f, BORDER = 0.03f;

struct State {
    int frame = FRAME_NONE;
    bool shown = false; // the caption
    bool place = true, time = true, own = false;
    std::string line;

    // The held moment.
    bool story = false; // no versus or practice battle
    std::string placeName, playTime;
    ImVec2 screen;
    float top = FLT_MAX; // of the caption on the screen

    // The field.
    bool writing = false, armed = false, unshown = false;
    int fields = 0;
    char text[MAX_BYTES + 1] = "";
} st;

bool blank(unsigned c) { return c == ' ' || c == 0xA0 || c == 0x3000; }

unsigned last(const std::string& s, size_t* at) {
    unsigned c = 0;
    const char* end = s.c_str() + s.size();
    const char* from = ImTextFindPreviousUtf8Codepoint(s.c_str(), end);
    ImTextCharFromUtf8(&c, from, end);
    *at = size_t(from - s.c_str());
    return c;
}

void trimEnd(std::string& s) {
    size_t at;
    while (!s.empty() && blank(last(s, &at))) s.resize(at);
}

// ---- drawing ----

bool barsFit(ImVec2 screen) { return screen.x < 2.3f * screen.y; }

struct Line {
    std::string text;
    bool cut = false;
    int pixel = 1; // a letter's own pixel, in the picture's

    std::string shown() const { return cut ? text + "..." : text; }
    float height() const { return float(ROWS * pixel); }
    float width(ImFont* font) const { return font->CalcTextSizeA(height(), FLT_MAX, 0, shown().c_str()).x; }

    // Smaller while it is too long, but not below `least`; then as many whole characters as fit.
    void fit(ImFont* font, float room, int least) {
        while (pixel > least && width(font) > room) pixel--;
        while (!text.empty() && width(font) > room) {
            size_t at;
            last(text, &at);
            text.resize(at);
            trimEnd(text);
            cut = !text.empty();
        }
    }
};

} // namespace

float frameDraw(ImDrawList* dl, ImVec2 at, ImVec2 size, ImVec2 screen, int frame, const Caption& caption) {
    if (screen.x < 1 || screen.y < 1 || size.x < 1 || size.y < 1) return FLT_MAX;
    // Every length is a whole number of the screen's pixels, then as many times that as the picture is larger.
    const float w = screen.x, h = screen.y, side = std::min(w, h), times = std::min(size.x / w, size.y / h);
    auto length = [times](float onScreen) { return roundf(onScreen * times); };
    const int pixel = std::max(1, int(roundf(side * LETTERS / ROWS)));
    const float unit = std::max(1.0f, floorf(pixel * times + 0.1f)); // of the game's window: no wider than its share

    const ImVec2 end(at.x + size.x, at.y + size.y);
    // How far the frame reaches in: at the sides (on the screen, then in the picture) and below.
    float edge = 0, left = 0, low = 0;
    dl->PushClipRect(at, end, true);
    if (frame == FRAME_WHITE) {
        edge = std::max(1.0f, roundf(side * BORDER));
        left = low = length(edge);
        dl->AddRectFilled(at, ImVec2(end.x, at.y + low), IM_COL32_WHITE);
        dl->AddRectFilled(ImVec2(at.x, at.y + low), ImVec2(at.x + left, end.y - low), IM_COL32_WHITE);
        dl->AddRectFilled(ImVec2(end.x - left, at.y + low), ImVec2(end.x, end.y - low), IM_COL32_WHITE);
        dl->AddRectFilled(ImVec2(at.x, end.y - low), end, IM_COL32_WHITE);
    } else if (frame == FRAME_BARS && barsFit(screen)) {
        low = length(roundf((h - w / 2.39f) / 2));
        dl->AddRectFilled(at, ImVec2(end.x, at.y + low), IM_COL32_BLACK);
        dl->AddRectFilled(ImVec2(at.x, end.y - low), end, IM_COL32_BLACK);
    } else if (frame == FRAME_WINDOW) {
        // The border reaches 8 of its pixels out of the box and 8 into it.
        edge = 8.0f * pixel;
        left = low = 8 * unit;
        skin::border(dl, ImVec2(at.x + left, at.y + low), ImVec2(end.x - left, end.y - low), unit);
    }

    // 20 pixels from the frame to the caption's window and 12 from there to the words, on both sides.
    ImFont* font = skin::dialogueFont();
    if (font == nullptr) font = ImGui::GetFont();
    const float room = w - 2 * edge - 64.0f * pixel;
    const float space = size.x - 2 * left - 64 * unit + times; // its width can be a pixel short of a whole multiple
    const float gap = length(3.0f * pixel);
    Line lines[2];
    int count = 0;
    float high = 14 * unit, wide = 0, top = FLT_MAX;
    for (const std::string* text : {&caption.first, &caption.second}) {
        Line line;
        line.text = *text;
        line.pixel = pixel;
        line.fit(font, room, (2 * pixel + 2) / 3);
        if (line.text.empty()) continue;
        // A picture's size need not be a whole multiple. Its letters are, and have to fit too.
        const int least = std::max(1, int(line.pixel * times));
        line.pixel = std::max(1, int(length(float(line.pixel))));
        line.fit(font, space, least);
        high += line.height() + (count ? gap : 0);
        wide = std::max(wide, line.width(font));
        lines[count++] = line;
    }
    if (count) {
        const ImVec2 min(at.x + left + 20 * unit, end.y - low - 20 * unit - high);
        skin::box(dl, min, ImVec2(min.x + 24 * unit + ceilf(wide / unit) * unit, min.y + high), unit);
        ImVec2 pos(min.x + 12 * unit, min.y + 7 * unit);
        for (int i = 0; i < count; i++) {
            dl->AddText(font, lines[i].height(), pos, IM_COL32_WHITE, lines[i].shown().c_str());
            pos.y += lines[i].height() + gap;
        }
        top = min.y - 8 * unit;
    }
    dl->PopClipRect();
    return top;
}

std::string frameLine(const char* typed, bool* unshown) {
    std::string line;
    bool invalid = false;
    const char* end = typed + strlen(typed);
    int characters = 0;
    while (typed < end && characters < MAX_CHARACTERS) {
        unsigned c;
        const char* from = typed;
        typed += ImTextCharFromUtf8(&c, typed, end);
        const bool control = c < 0x20 || (c >= 0x7F && c < 0xA0) || c == 0x2028 || c == 0x2029;
        if (c == IM_UNICODE_CODEPOINT_INVALID) {
            invalid = true;
            continue;
        }
        if (control || (line.empty() && blank(c))) continue;
        line.append(from, typed);
        characters++;
    }
    trimEnd(line);
    if (unshown) *unshown = invalid && line.empty();
    return line;
}

// ---- the held moment ----

namespace {

// What the caption holds, shown or not.
Caption words() {
    Caption c;
    const bool place = st.place && !st.placeName.empty(), time = st.time && st.story;
    if (place && time) {
        char text[256];
        snprintf(text, sizeof text, tr(NC_("photo", "%s, %s")), st.placeName.c_str(), st.playTime.c_str());
        c.first = text;
    } else if (place) {
        c.first = st.placeName;
    } else if (time) {
        c.first = st.playTime;
    }
    if (st.writing) c.second = frameLine(st.text);
    else if (st.own) c.second = st.line;
    return c;
}
Caption captionNow() { return st.shown || st.writing ? words() : Caption(); }

void openField() {
    snprintf(st.text, sizeof st.text, "%s", st.line.c_str());
    st.writing = true;
    st.armed = false;
    st.unshown = false;
    st.fields++;
    sfx::play(sfx::CHOOSE);
}

const char* onOff(bool on) { return on ? tr("On") : tr("Off"); }
bool inStory() { return st.story; }

const char* frameName() {
    static const char* const names[FRAME_COUNT] = {NC_("photo", "None"), N_("White border"), N_("Black bars"),
                                                   N_("Game window")};
    return tr(names[st.frame]);
}
const char* frameInactive() {
    return st.frame == FRAME_BARS && st.screen.y > 0 && !barsFit(st.screen) ? tr("Already wide enough") : nullptr;
}
void changeFrame(int step) { st.frame = (st.frame + step + FRAME_COUNT) % FRAME_COUNT; }

const char* placeShown() { return st.placeName.empty() ? tr("no name here") : onOff(st.place); }
void changePlace(int) {
    if (st.placeName.empty()) {
        sfx::play(sfx::BUZZ);
        return;
    }
    st.place = !st.place;
    st.shown = true; // to see what changes
}

const char* timeShown() { return onOff(st.time); }
void changeTime(int) {
    st.time = !st.time;
    st.shown = true;
}

const char* ownShown() { return onOff(st.own); }
void changeOwn(int) {
    if (st.line.empty()) {
        openField();
        return;
    }
    st.own = !st.own;
    st.shown = true;
}

const PhotoLine* tools(int* count) {
    static const PhotoLine lines[] = {
        {NC_("photo", "Frame"), nullptr, frameName, changeFrame, nullptr, nullptr, nullptr, frameInactive},
        {N_("Place"), inStory, placeShown, changePlace, nullptr, nullptr},
        {N_("Play time"), inStory, timeShown, changeTime, nullptr, nullptr},
        {N_("My own line"), nullptr, ownShown, changeOwn, openField, nullptr},
    };
    *count = IM_COUNTOF(lines);
    return lines;
}

// What a full line has no room for goes from where it was put in.
int limit(ImGuiInputTextCallbackData* d) {
    int extra = ImTextCountCharsFromUtf8(d->Buf, d->Buf + d->BufTextLen) - MAX_CHARACTERS;
    for (; extra > 0 && d->CursorPos > 0; extra--) {
        const int from = int(ImTextFindPreviousUtf8Codepoint(d->Buf, d->Buf + d->CursorPos) - d->Buf);
        d->DeleteChars(from, d->CursorPos - from);
    }
    return 0;
}

// At the top, as a phone's keyboard covers the picture's lower part. The caption stays free: where room is short
// the field moves up, and then goes without its hint.
void field() {
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const ImGuiStyle& style = ImGui::GetStyle();
    const float u = skin::unit(), border = 8 * u; // as far as a window's reaches out
    const float w = std::min(display.x - 24 * u, 360 * u), row = std::max(skin::rowHeight() + 2 * u, 22 * u);
    const char* hint = st.unshown ? tr("These characters cannot be shown.")
                                  : tr("A keyboard is needed; a phone shows its own.");
    const float hintHeight =
        ImGui::CalcTextSize(hint, nullptr, false, w - 2 * style.WindowPadding.x).y + style.ItemSpacing.y;
    float h = 2 * (style.WindowPadding.y + style.ItemSpacing.y) + ImGui::GetTextLineHeight() + ImGui::GetFrameHeight() +
              row;
    const float room = std::min(st.top, display.y) - 2 * border - 4 * u;
    const bool hinted = h + hintHeight <= room;
    if (hinted) h += hintHeight;
    const float y = std::max(border, std::min(std::max(12 * u, display.y * 0.06f), border + room - h));
    ImGui::SetNextWindowPos(ImVec2(floorf((display.x - w) / 2), floorf(y)));
    ImGui::SetNextWindowSize(ImVec2(w, 0));
    ImGui::Begin("##photo-line", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings |
                                              ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoNav);
    skin::frameWindow();
    // In a short window the warning takes the title's place.
    if (st.unshown && !hinted) ImGui::TextWrapped("%s", hint);
    else ImGui::TextUnformatted(tr("My own line"));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, std::max(1.0f, floorf(u)));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.0f, 0.0f, 0.04f, 0.62f));
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.75f, 0.75f, 0.85f, 0.55f));
    if (!ImGui::IsAnyItemActive()) ImGui::SetKeyboardFocusHere();
    ImGui::PushID(st.fields); // each time with the whole line selected
    ImGui::SetNextItemWidth(-FLT_MIN);
    bool keep = ImGui::InputText("##line", st.text, sizeof st.text,
                                 ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackEdit, limit);
    if (ImGui::IsItemEdited()) st.unshown = false;
    ImGui::PopID();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar();
    if (hinted) {
        ImGui::PushStyleColor(ImGuiCol_Text, skin::textHint);
        ImGui::TextWrapped("%s", hint);
        ImGui::PopStyleColor();
    }

    keep |= ImGui::IsKeyPressed(ImGuiKey_GamepadFaceDown, false);
    // The button that opened the field may still be held, and ImGui repeats it.
    st.armed |= !ImGui::IsKeyDown(ImGuiKey_Enter) && !ImGui::IsKeyDown(ImGuiKey_KeypadEnter) &&
                !ImGui::IsKeyDown(ImGuiKey_GamepadFaceDown);
    keep &= st.armed;
    const Hint buttons[] = {{"##keep", "confirm", tr(NC_("key", "Enter")), tr(NC_("photo", "Keep"))},
                            {"##cancel", "cancel", tr(NC_("key", "Esc")), tr("Cancel")}};
    const unsigned pressed = hints(buttons, 2, ImGui::GetCursorScreenPos(), ImGui::GetContentRegionAvail().x, row);
    keep |= (pressed & 1) != 0;
    const bool cancel = (pressed & 2) != 0 || ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                        ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false);
    ImGui::End();
    if (!keep && !cancel) return;
    if (!cancel) {
        const std::string line = frameLine(st.text, &st.unshown);
        if (st.unshown) {
            sfx::play(sfx::BUZZ);
            return;
        }
        st.line = line;
        st.own = !st.line.empty();
        st.shown |= st.own;
    }
    st.writing = false;
    sfx::play(cancel ? sfx::BACK : sfx::CHOOSE);
}

} // namespace

void frameBegin(int kind) {
    st.writing = false;
    st.story = kind != game::PC_PHOTO_BATTLE || (pcVersusSession() == PC_VERSUS_IDLE && !pcArenaRosterActive());
    st.placeName.clear();
    if (st.story) {
        // A battle keeps the number of where it began. From 0x400 on that is the world map; the bits above are flags.
        const int where = gpuTextureField() & 0x3FFF;
        const char* name = kind == game::PC_PHOTO_WORLDMAP || where >= 0x400 ? tr("World map") : placeArea(where);
        if (name != nullptr) st.placeName = name;
    }
    const unsigned minutes = unsigned(g_playTimeInVsync) / 3600;
    char time[32];
    snprintf(time, sizeof time, "%u:%02u", minutes / 60, minutes % 60);
    st.playTime = time;
}

bool frameShown() { return st.frame != FRAME_NONE || !captionNow().empty(); }

float captionTop() { return st.top; }

void captionSwitch() {
    if (words().empty()) {
        sfx::play(sfx::BUZZ);
        return;
    }
    st.shown = !st.shown;
    sfx::play(sfx::MOVE);
}

bool frameScreen() {
    int rect[4];
    st.top = FLT_MAX;
    if (presentPictureRect(rect)) {
        st.screen = ImVec2(float(rect[2]), float(rect[3]));
        if (frameShown())
            st.top = frameDraw(ImGui::GetBackgroundDrawList(), ImVec2(float(rect[0]), float(rect[1])), st.screen,
                               st.screen, st.frame, captionNow());
    }
    if (!st.writing) return false;
    field();
    return true;
}

void framePicture(ImDrawList* dl, ImVec2 size) {
    frameDraw(dl, ImVec2(0, 0), size, st.screen.x > 0 ? st.screen : size, st.frame, captionNow());
}

} // namespace photo

extern const PhotoLine photoFrameLine = {N_("Frame and caption"), nullptr, nullptr, nullptr, nullptr, photo::tools};
