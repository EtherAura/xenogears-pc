// Photo mode's own screen. menu.cpp supplies one ImGui frame at a time;
// the game may draw the held moment again between any two of them.
#include "photo_control.h"
#include "photo_frame.h"
#include "photo_panel.h"
#include "l10n.h"
#include "menu.h"
#include "sfx.h"
#include "skin.h"
// Only the frame kinds. Keep the game's C library declarations out of C++'s.
namespace game {
#include "pc_photo.h"
}
#include <cstdio>
#include <string>

extern "C" {
int texturePackDrewLoading(void); // gpu/texture.h
int photoTaking(void) __attribute__((weak));
int picturesPending(void) __attribute__((weak));
}

// Each tool can be linked separately. A missing line leaves no gap.
extern const PhotoLine photoLookLine __attribute__((weak));
extern const PhotoLine photoFigureLine __attribute__((weak));
extern const PhotoLine photoFacingLine __attribute__((weak));
extern const PhotoLine photoPoseLine __attribute__((weak));
extern const PhotoLine photoFrameLine __attribute__((weak));
void photoFigureMark() __attribute__((weak));
void photoFigureTap(float x, float y) __attribute__((weak));

// Display order. A tool that is absent or has nothing to offer here takes no
// line. A list has its own order, from PhotoLine::list.
static constexpr const PhotoLine* photoTools[] = {
    &photoPeopleLine, &photoTurnLine, &photoDistanceLine, &photoLookLine,
    &photoFigureLine, &photoFacingLine, &photoPoseLine, &photoFrameLine,
};

namespace {
struct Screen {
    bool world, dragging, hidden, redraw, shutter;
    Uint64 last, waiting, turned, unpressed; // unpressed: when no picture was wanted yet
    float faint; // how far the panel has given way, 0 to 1
    int selected, first, parent;
    float width, font; // the most its words have needed so far, with letters of this size
    const PhotoLine* list;
    PhotoSettling settling;
} screen;

const char* people() {
    const char* names[] = {N_("Everybody"), N_("Without the party"), N_("Nobody")};
    return tr(names[photoHide()]);
}

void changePeople(int step) {
    photoSetHide((photoHide() + step + 3) % 3);
    photoPanelRedraw();
}

const char* turn() {
    static char text[32];
    std::snprintf(text, sizeof text, "%ld°", std::lround(-photoView()->turn));
    return text;
}

void changeTurn(int step) {
    // Right on the panel turns as R1 does in play.
    if (!photoStepAllowed(-step)) {
        sfx::play(sfx::BUZZ);
        return;
    }
    const PhotoView before = *photoView();
    PhotoView after = before;
    after.turn -= 45 * step;
    photoSetView(&after);
    if (photo::changed(before)) photoPanelRedraw();
}

const char* distance() {
    static char text[32];
    std::snprintf(text, sizeof text, "%.2f×", photoView()->distance);
    return text;
}

void changeDistance(int step) {
    const PhotoView before = *photoView();
    PhotoView after = before;
    // From a stick or wheel position go to the next tenth in this direction.
    double tenths = before.distance * 10;
    after.distance = (step > 0 ? std::floor(tenths) + 1 : std::ceil(tenths) - 1) / 10;
    photoSetView(&after);
    if (photo::changed(before)) photoPanelRedraw();
}
} // namespace

const PhotoLine photoPeopleLine = {N_("People"), nullptr, people, changePeople, nullptr, nullptr};
const PhotoLine photoTurnLine = {N_("Turn"), [] { return photoCanTurn() != 0; }, turn, changeTurn, nullptr, nullptr};
const PhotoLine photoDistanceLine = {N_("Distance"), [] { return photoFree() != 0; }, distance, changeDistance, nullptr, nullptr};

void photoPanelRedraw() { screen.redraw = true; }
void photoPanelSettling(PhotoSettling fn) { screen.settling = fn; }

namespace photo {
namespace {
bool press(ImGuiKey key) { return ImGui::IsKeyPressed(key, false); }
bool direction(ImGuiKey key, ImGuiKey pad) {
    return ImGui::IsKeyPressed(key, true) || ImGui::IsKeyPressed(pad, true);
}

void leaveList() {
    screen.list = nullptr;
    screen.selected = screen.parent;
    screen.first = 0;
    sfx::play(sfx::BACK);
}

// Whether confirm opens something of this line's now.
bool opens(const PhotoLine& line) {
    const ImVec2 all = ImGui::GetIO().DisplaySize;
    return line.list || (line.page && line.page->height(all.x, all.y) > 0);
}

using Lines = std::vector<const PhotoLine*>;
Lines visible() {
    Lines lines;
    auto add = [&](const PhotoLine* line) {
        if (line && (!line->shown || line->shown())) lines.push_back(line);
    };
    if (screen.list && screen.list->page) {
        add(screen.list);
        if (!opens(*screen.list)) lines.clear();
    } else if (screen.list) {
        int count = 0;
        const PhotoLine* items = screen.list->list(&count);
        for (int i = 0; items && i < count; i++) add(&items[i]);
    }
    if (screen.list && lines.empty()) leaveList();
    if (!screen.list)
        for (auto line : photoTools) add(line);
    screen.selected = std::min(screen.selected, int(lines.size()) - 1);
    return lines;
}

void selectLine(int index) {
    if (screen.shutter) return;
    if (screen.selected != index) sfx::play(sfx::MOVE);
    screen.selected = index;
}

void choose(const PhotoLine& line, int step, bool enter, bool open) {
    if (screen.list == &line && open) leaveList();
    else if (screen.list != &line && (open || enter || (line.list && step > 0)) && opens(line)) {
        screen.parent = screen.selected;
        screen.list = &line;
        screen.first = screen.selected = 0;
        sfx::play(sfx::CHOOSE);
    } else if (step && line.change) {
        unsigned before = sfx::plays();
        line.change(step);
        if (sfx::plays() == before) sfx::play(sfx::MOVE);
    } else if (enter) {
        if (line.enter) line.enter();
        else screen.shutter = true;
    }
}

// A text's width at this size. The menu's letters take whole pixels at every
// size, so a text at half its size is not half as wide.
float widthAt(const char* s, float size) { return ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0, s).x; }

// The game's letters have 13 rows and are never drawn with fewer.
constexpr float LEAST = 13;

// This size, or a smaller one at which what `width` measures has room. A whole
// one: drawn between two of them, a letter loses some of its pixels.
template <typename Width> float sizeFor(float size, float room, const Width& width) {
    const float least = std::min(size, LEAST);
    for (float now; size > least && (now = width(size)) > room + .01f;)
        size = std::max(least, std::ceil(std::min(size - 1, size * room / now)));
    return size;
}

// What has no room even so ends at the edge, not in its neighbour.
void letters(float size, ImVec2 pos, float end, ImU32 ink, const char* label) {
    const ImVec4 edge(pos.x, 0, end, FLT_MAX);
    ImGui::GetWindowDrawList()->AddText(ImGui::GetFont(), size, pos, ink, label, nullptr, 0,
                                        pos.x + widthAt(label, size) > end + .01f ? &edge : nullptr);
}

// The same layout for every translation. Fit a long label to its own part
// of the row without shortening the target a finger can press.
void text(const char* label, ImVec2 pos, float width, float height, bool middle, bool selected = false,
          bool hint = false) {
    if (width <= 0 || height <= 0) return;
    skin::pushOptionText(selected && !hint);
    const float size = sizeFor(std::min(height, ImGui::GetFontSize()), width, [&](float at) { return widthAt(label, at); });
    const float end = pos.x + width;
    if (middle) pos.x += std::max(0.0f, (width - widthAt(label, size)) * 0.5f);
    pos.y += (height - size) * 0.5f;
    letters(size, pos, end, hint ? ImGui::GetColorU32(skin::textHint) : ImGui::GetColorU32(ImGuiCol_Text), label);
    skin::popOptionText();
}

// Measure the same words we draw, including the reason a value has no effect.
const char* valueOf(const PhotoLine& line, std::string& explained) {
    explained.clear();
    const char* value = line.value ? line.value() : nullptr;
    const char* reason = value && line.inactive ? line.inactive() : nullptr;
    if (!reason) return value;
    explained = value;
    explained += " (";
    explained += reason;
    explained += ')';
    return explained.c_str();
}

bool button(const char* id, const char* label, ImVec2 at, float width, float height) {
    ImGui::SetCursorScreenPos(at);
    bool clicked = ImGui::Button(id, ImVec2(width, height));
    float pad = 2 * skin::unit();
    text(label, ImVec2(at.x + pad, at.y), width - 2 * pad, height, true);
    return clicked;
}

struct Commands {
    bool back, enter, take, hide, open, caption, backKey;
    int change;
};

const char* keyOf(const Hint& h) {
    const char* key = menu::menuUsesPad() ? menu::menuButtonLegend(h.action) : h.key;
    return key ? key : "";
}
float capSide() { return menu::menuUsesPad() ? 0 : 2 * skin::unit(); }
// What a hint has round its letters, whatever their size: the button's sides, and the key's with the gap after it.
float around(const char* key) { return (*key ? 7 : 4) * skin::unit() + (*key ? 2 * capSide() : 0); }

// The room these need side by side with letters of this size.
float hintsWidth(const Hint* list, int count, float size) {
    float sum = (count - 1) * 2 * skin::unit();
    for (int i = 0; i < count; i++)
        sum += widthAt(keyOf(list[i]), size) + widthAt(list[i].label, size) + around(keyOf(list[i]));
    return sum;
}

} // namespace

unsigned hints(const Hint* list, int count, ImVec2 at, float width, float height) {
    const bool pad = menu::menuUsesPad();
    const float u = skin::unit(), gap = 2 * u, cap = capSide(), after = 3 * u;
    auto words = [&](float at) {
        float sum = 0;
        for (int i = 0; i < count; i++) sum += widthAt(keyOf(list[i]), at) + widthAt(list[i].label, at);
        return sum;
    };
    float room = width - (count - 1) * gap;
    for (int i = 0; i < count; i++) room -= around(keyOf(list[i]));
    if (room <= 0) return 0;
    const float size = sizeFor(std::min(ImGui::GetFontSize(), height), room, words), spare = (room - words(size)) / count;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImU32 ink = ImGui::GetColorU32(ImGuiCol_Text);
    unsigned pressed = 0;
    for (int i = 0; i < count; i++) {
        const char* key = keyOf(list[i]);
        const float keyWidth = widthAt(key, size), w = keyWidth + widthAt(list[i].label, size) + around(key) + spare;
        ImGui::SetCursorScreenPos(at);
        if (ImGui::Button(list[i].id, {w, height})) pressed |= 1u << i;
        ImVec2 pos(at.x + gap + std::max(0.0f, spare * .5f), at.y + (height - size) * .5f);
        if (*key) {
            const ImVec2 min(pos.x, pos.y - u * .5f), max(pos.x + keyWidth + 2 * cap, pos.y + size + u * .5f);
            if (!pad) {
                draw->AddRectFilled(min, max, ImGui::GetColorU32(ImGuiCol_Text, .22f), 1.5f * u);
                draw->AddRect(min, max, ImGui::GetColorU32(ImGuiCol_Text, .5f), 1.5f * u, 0, std::max(1.0f, u * .5f));
            }
            draw->AddText(ImGui::GetFont(), size, {pos.x + cap, pos.y}, ink, key);
            pos.x = max.x + after;
        }
        letters(size, pos, at.x + w, ink, list[i].label);
        at.x += w + gap;
    }
    return pressed;
}

namespace {
bool panel(Input& input, Commands& cmd) {
    const Lines lines = visible();
    int count = int(lines.size());
    ImGuiIO& io = ImGui::GetIO();
    const float u = skin::unit(), gap = 2 * u;
    if (io.DisplaySize.x < 120 * u || io.DisplaySize.y < 100 * u) return false;
    float row = std::max(skin::rowHeight() + gap, 22 * u);
    const PhotoPage* page = screen.list ? screen.list->page : nullptr;
    const char* title = screen.list && !page ? tr(screen.list->name) : tr("Photo mode");
    const Hint reset = {"##reset", "r3", tr(NC_("key", "Home")), tr("Reset")};
    const Hint others[] = {{"##hide", "triangle", "H", tr("Hide this")},
                           {"##caption", "square", "C", tr(NC_("photo", "Caption"))},
                           {"##back", "cancel", tr(NC_("key", "Esc")), tr("Back")}};
    const char* confirm = tr(NC_("key", "Enter"));
    // Its words may shrink by a third, but not below the game's own letters. Where that is not enough the panel grows
    // (large text, a small window), and not back again: it keeps still while a value changes.
    const float full = ImGui::GetFontSize(), low = std::max(std::min(full, LEAST), std::floor(full * 2 / 3));
    const bool saving = picturesPending && picturesPending() > 0;
    auto titleWidth = [&](float size) { return widthAt(title, size) + 4 * gap; };
    auto otherWidth = [&](float size, bool saves) { // what stands beside it
        return saves ? widthAt(tr("Saving..."), size) : widthAt(reset.key, size) + widthAt(reset.label, size) + 16 * u;
    };
    float need = std::max(titleWidth(low) + std::max(otherWidth(low, true), otherWidth(low, false)), hintsWidth(others, 3, low));
    for (const char* choice : {N_("Open"), N_("Choose")}) {
        const Hint main[] = {{"", "confirm", confirm, tr(choice)}, {"", "", "", tr("Take the picture")}};
        need = std::max(need, hintsWidth(main, 2, low));
    }
    float names = 0, values = 0, plain = 0; // the widest beside two arrows, and the widest line without them
    std::string explained;
    for (const PhotoLine* line : lines) {
        const char* value = valueOf(*line, explained);
        const float name = widthAt(tr(line->name), low) + 2 * gap, shown = value ? widthAt(value, low) + gap : 0;
        if (line->change) names = std::max(names, name), values = std::max(values, shown);
        else plain = std::max(plain, name + (value ? gap + shown : 0) + (line->list ? row : 0));
    }
    need = std::max(need, std::max(plain, names + values + 2 * row) + (count > 8 ? row : 0));
    if (screen.font != full) screen.font = full, screen.width = 0;
    screen.width = std::max({screen.width, std::ceil(need), 236 * u});
    const float w = std::min(io.DisplaySize.x - 24 * u, screen.width + 12 * u);
    const bool fixed = !photoCanTurn() && !screen.list;
    const char* reason = fixed ? tr("This place cannot be seen from another side.") : nullptr;
    float width = w - 12 * u;
    float reasonHeight = reason ? ImGui::CalcTextSize(reason, nullptr, false, width).y : 0;
    const int frameRows = 3; // the title and two rows of buttons
    const int nonTools = frameRows + int(std::ceil(reasonHeight / row)); // and why the camera is fixed
    // The caption is at the lower left. While it is shown the panel stands above it, at the top.
    const bool top = captionTop() < io.DisplaySize.y;
    const float space = (top ? std::max(captionTop(), 100 * u) : io.DisplaySize.y) - 36 * u;
    row = std::min(row, space / (nonTools + 2)); // room for both scroll arrows
    int shown = std::clamp(int(space / row) - nonTools, std::min(2, count), std::min(count, 8));
    const float pageHeight = page ? page->height(width, space - (shown + nonTools) * row) : 0;
    const float h = (shown + nonTools) * row + pageHeight + 12 * u;
    const bool scroll = count > shown;
    ImGui::SetNextWindowPos(ImVec2(12 * u, top ? 12 * u : io.DisplaySize.y - h - 12 * u));
    ImGui::SetNextWindowSize(ImVec2(w, h));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    // The hit areas already include the extra width for touch.
    const ImVec2 padding = ImGui::GetStyle().TouchExtraPadding;
    ImGui::GetStyle().TouchExtraPadding = ImVec2(0, 0);
    ImGui::Begin("##photo", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings |
                                   ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoScrollWithMouse);
    skin::frameWindow();
    bool over = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    const int down = direction(ImGuiKey_DownArrow, ImGuiKey_GamepadDpadDown) -
                     direction(ImGuiKey_UpArrow, ImGuiKey_GamepadDpadUp);
    int move = down;
    if (over && io.MouseWheel) move = io.MouseWheel > 0 ? -1 : 1;
    selectLine((screen.selected + move + count) % count);
    screen.first = std::clamp(screen.first, std::max(0, screen.selected - shown + 1),
                              std::min(screen.selected, count - shown));
    float x = ImGui::GetWindowPos().x + 6 * u, y = ImGui::GetWindowPos().y + 6 * u;
    // Beside the title: what that leaves, or both in one size where one of them had to be too small.
    float beside = width * .4f;
    if (!saving) beside = std::max(beside, std::min(otherWidth(full, false), width - titleWidth(full)));
    if (beside < otherWidth(low, saving) || width - beside < titleWidth(low)) {
        auto sum = [&](float size) { return titleWidth(size) + otherWidth(size, saving); };
        const float size = sizeFor(full, width, sum);
        beside = width * otherWidth(size, saving) / sum(size);
    }
    text(title, {x, y}, width - beside - gap, row, false);
    if (saving) text(tr("Saving..."), {x + width - beside, y}, beside, row, true);
    else if (photoCanTurn()) input.reset |= hints(&reset, 1, {x + width - beside, y}, beside, row - gap) != 0;
    y += row;
    if (reason) {
        float available = row * (nonTools - frameRows);
        float scale = std::min(1.0f, available / reasonHeight);
        ImGui::GetWindowDrawList()->AddText(ImGui::GetFont(), ImGui::GetFontSize() * scale,
            {x, y + (available - reasonHeight * scale) * .5f}, ImGui::GetColorU32(ImGuiCol_Text), reason, nullptr, width);
        y += available;
    }
    float lineWidth = width - (scroll ? row : 0);
    const float both = lineWidth - 2 * row; // a name and its value, without the arrows
    float column = std::max(lineWidth * .37f, names);
    if (column + values > both) column = both * names / (names + values);
    for (int i = screen.first; i < screen.first + shown; i++) {
        const PhotoLine& line = *lines[i];
        ImGui::PushID(i);
        bool selected = screen.selected == i;
        if (selected) skin::selection(ImGui::GetWindowDrawList(), {x, y}, {x + lineWidth, y + row - gap});
        float left = line.change ? column : lineWidth;
        float right = x + lineWidth - row;
        if (line.list) left = lineWidth - row;
        ImGui::SetCursorScreenPos({x, y});
        if (ImGui::InvisibleButton("name", {left, row - gap})) {
            selectLine(i);
            cmd.open = line.list || line.page;
            cmd.enter = line.enter != nullptr;
        }
        const char* value = valueOf(line, explained);
        float nameWidth = left, before = gap; // (an arrow has some room in its own button)
        if (!line.change && value) { // both at full size where they fit, else in one size
            const float name = widthAt(tr(line.name), full) + 2 * gap, other = widthAt(value, full) + gap;
            if (name + other > left) {
                auto sum = [&](float size) { return widthAt(tr(line.name), size) + widthAt(value, size); };
                const float room = left - 4 * gap, size = sizeFor(full, room, sum);
                before = 3 * gap, nameWidth = before + room * widthAt(tr(line.name), size) / sum(size);
            } else nameWidth = std::max(name, std::min(left * .55f, left - other));
        }
        text(tr(line.name), {x + gap, y}, nameWidth - before, row - gap, false, selected);
        bool shoulders = &line == &photoTurnLine && menu::menuUsesPad();
        const char* prev = shoulders ? menu::menuButtonLegend("l1") : "←";
        if (line.change && button("##left", prev, {x + left, y}, row - gap, row - gap)) {
            selectLine(i);
            cmd.change = -1;
            cmd.backKey = false;
        }
        if (value) {
            float at = line.change ? x + left + row : x + nameWidth;
            float end = line.change || line.list ? right : x + lineWidth;
            if (line.change && (line.enter || line.page) && end > at) {
                ImGui::SetCursorScreenPos({at, y});
                if (ImGui::InvisibleButton("value", {end - at, row - gap})) {
                    selectLine(i);
                    (line.page ? cmd.open : cmd.enter) = true;
                }
            }
            text(value, {at, y}, end - at, row - gap, true, selected, !explained.empty());
        }
        const char* next = shoulders ? menu::menuButtonLegend("r1") : "→";
        if ((line.change || line.list) && button("##right", next, {right + gap, y}, row - gap, row - gap)) {
            selectLine(i);
            cmd.change = 1;
            cmd.backKey = false;
        }
        ImGui::PopID();
        y += row;
    }
    if (scroll) {
        float sx = x + width - row + gap;
        if (button("##up", "↑", {sx, y - shown * row}, row - gap, row - gap))
            selectLine((screen.selected + count - 1) % count);
        if (button("##down", "↓", {sx, y - row}, row - gap, row - gap))
            selectLine((screen.selected + 1) % count);
    }
    if (page) page->draw(x, y, width, pageHeight, down, screen.shutter);
    y += pageHeight;
    // Confirm is the chosen line's where that has something to open or to choose.
    const PhotoLine& chosen = *lines[screen.selected];
    const bool own = !page && (opens(chosen) || chosen.enter);
    const Hint main[] = {{"##enter", "confirm", confirm, tr(opens(chosen) ? N_("Open") : N_("Choose"))},
                         {"##take", own ? "" : "confirm", own ? "" : confirm, tr("Take the picture")}};
    const unsigned first = own ? hints(main, 2, {x, y}, width, row - gap) : hints(main + 1, 1, {x, y}, width, row - gap) << 1;
    cmd.enter |= (first & 1) != 0;
    cmd.take |= (first & 2) != 0;
    y += row;
    const unsigned pressed = hints(others, 3, {x, y}, width, row - gap);
    cmd.hide |= (pressed & 1) != 0;
    cmd.caption |= (pressed & 2) != 0;
    cmd.back |= (pressed & 4) != 0;
    if (screen.faint > 0) // (the skin's colours don't follow ImGui's own alpha)
        for (ImDrawVert& v : ImGui::GetWindowDrawList()->VtxBuffer) {
            const ImU32 alpha = v.col >> IM_COL32_A_SHIFT & 0xFF;
            v.col = (v.col & ~IM_COL32_A_MASK) | ImU32(alpha * (1 - .85f * screen.faint)) << IM_COL32_A_SHIFT;
        }
    ImGui::End();
    ImGui::GetStyle().TouchExtraPadding = padding;
    ImGui::PopStyleVar();
    if (screen.shutter) return over;
    if (screen.list && (cmd.back || (!page && cmd.backKey && screen.selected == 0))) {
        leaveList();
        cmd.back = false;
    } else if (!cmd.back && !cmd.hide && !cmd.take && !input.end)
        choose(*lines[screen.selected], cmd.change, cmd.enter, cmd.open);
    return over;
}
} // namespace

void begin(int kind, Uint64 now) {
    screen = {};
    screen.world = kind == game::PC_PHOTO_WORLDMAP;
    screen.last = now;
    texturePackDrewLoading(); // forget any unfinished pages from play
    frameBegin(kind);
}

// The panel gives way while a stick, a key or the mouse moves the camera, and is back soon after.
static void giveWay(const PadPhotoCamera& axes, Uint64 now) {
    if (axes.turn || axes.tilt || axes.zoom || axes.right || axes.up ||
        (screen.dragging && ImGui::IsMouseDragPastThreshold(ImGuiMouseButton_Left))) screen.turned = now;
    const bool away = screen.turned && now - screen.turned < SDL_NS_PER_SECOND / 3;
    screen.faint = std::clamp(screen.faint + (now - screen.last) * (away ? 8e-9f : -5e-9f), 0.0f, 1.0f);
}

// Sized here, so that it shows in this very frame.
static void oneMoment(ImVec2 screenSize) {
    ImGui::SetNextWindowPos(ImVec2(screenSize.x / 2, screenSize.y / 2), ImGuiCond_Always, ImVec2(.5f, .5f));
    ImVec2 size = ImGui::CalcTextSize(tr("One moment"));
    ImVec2 pad = ImGui::GetStyle().WindowPadding;
    ImGui::SetNextWindowSize({size.x + 2 * pad.x, size.y + 2 * pad.y});
    ImGui::Begin("##taking", nullptr, ImGuiWindowFlags_NoDecoration |
                                       ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoInputs);
    skin::frameWindow();
    ImGui::TextUnformatted(tr("One moment"));
    ImGui::End();
}

PhotoStep frame(PadPhotoCamera axes, Uint64 now) {
    if (frameScreen() || ImGui::GetIO().WantTextInput) {
        // The caption field owns letters, Enter, arrows and pointer gestures.
        screen.last = now;
        screen.dragging = false;
        return PHOTO_SAME;
    }
    Input input;
    input.axes = axes;
    input.end = press(ImGuiKey_P) || press(ImGuiKey_F1);
    input.reset = press(ImGuiKey_Home) || press(ImGuiKey_GamepadR3);
    input.step = press(ImGuiKey_GamepadL1) - press(ImGuiKey_GamepadR1);
    Commands cmd{};
    cmd.back = press(ImGuiKey_Escape) || press(ImGuiKey_GamepadFaceRight);
    cmd.hide = press(ImGuiKey_H) || press(ImGuiKey_GamepadFaceUp);
    cmd.caption = press(ImGuiKey_C) || press(ImGuiKey_GamepadFaceLeft);
    cmd.enter = press(ImGuiKey_Enter) || press(ImGuiKey_KeypadEnter) || press(ImGuiKey_GamepadFaceDown);
    cmd.change = direction(ImGuiKey_RightArrow, ImGuiKey_GamepadDpadRight) -
                 direction(ImGuiKey_LeftArrow, ImGuiKey_GamepadDpadLeft);
    cmd.backKey = cmd.change < 0;
    giveWay(axes, now);
    bool over = !screen.hidden && panel(input, cmd);
    if (cmd.caption && !screen.shutter) captionSwitch();
    ImGuiIO& io = ImGui::GetIO();
    if (!over) input.wheel = io.MouseWheel;
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) screen.dragging = !over;
    else if (screen.dragging && io.DisplaySize.y > 0) {
        float dx = io.MouseDelta.x, dy = io.MouseDelta.y;
        padCameraMouse(&dx, &dy);
        input.dragX = dx / io.DisplaySize.y;
        input.dragY = dy / io.DisplaySize.y;
    }
    if (screen.dragging && ImGui::IsMouseReleased(0) && !ImGui::IsMouseDragPastThreshold(0)) {
        if (screen.hidden) cmd.hide = true;
        else if (!screen.shutter && photoFigureTap) photoFigureTap(io.MousePos.x, io.MousePos.y);
    }
    if (!screen.hidden && photoFigureMark) photoFigureMark();
    if (!io.MouseDown[ImGuiMouseButton_Left]) screen.dragging = false;
    if (cmd.hide) {
        screen.hidden = !screen.hidden;
        sfx::play(sfx::MOVE);
    } else if (cmd.take || (cmd.enter && screen.hidden)) screen.shutter = true;
    if (cmd.back || input.end) return PHOTO_END;
    if (!screen.shutter) screen.unpressed = now;
    // Save the picture at the press, even if a stick is still held while
    // waiting for the pack or the effect to finish.
    if (screen.shutter || cmd.hide) input = {};
    bool refused;
    PhotoStep action = control(input, (now - screen.last) * 1e-9, screen.world, refused);
    screen.last = now;
    if (refused) sfx::play(sfx::BUZZ);
    else if (input.step || input.reset) sfx::play(sfx::MOVE);

    bool missing = texturePackDrewLoading();
    if (screen.redraw || action == PHOTO_REDRAW) {
        screen.redraw = false;
        screen.waiting = 0;
        return PHOTO_REDRAW;
    }
    bool wait = screen.settling && screen.settling();
    if (!wait && missing) {
        if (!screen.waiting) screen.waiting = now;
        wait = now - screen.waiting < 2 * SDL_NS_PER_SECOND;
    }
    if (wait) { // a picture that is wanted already says so when this takes longer
        if (screen.shutter && now - screen.unpressed > SDL_NS_PER_SECOND / 4) oneMoment(io.DisplaySize);
        return PHOTO_REDRAW;
    }
    if (screen.shutter) {
        screen.shutter = false;
        sfx::play(photoTake() ? sfx::CHOOSE : sfx::BUZZ);
        if (photoTaking && photoTaking()) oneMoment(io.DisplaySize);
    }
    return PHOTO_SAME;
}
} // namespace photo
