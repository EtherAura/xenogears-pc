// Photo mode's figures: choose who is meant, by a line or in the picture,
// turn them, and choose among everything that was drawn of them, one by one
// or on a page with all of it.
#include "l10n.h"
#include "minigame_mark.h"
#include "photo_panel.h"
#include "sfx.h"
#include "skin.h"

#include "imgui.h"
#include "imgui_internal.h" // RegisterUserTexture
#include <SDL3/SDL_timer.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
extern "C" {
#include "gpu/gpu.h"
#include "system/photo.h"
#include "system/photo_sheet.h"
}

namespace {
const PhotoFigure* chosen() { return photoFigure(photoChosen()); }

const char* count(int n, int of) {
    static char text[32];
    std::snprintf(text, sizeof text, tr("%d of %d"), n, of);
    return text;
}

void ask(const PhotoFigure* figure, PhotoPose pose) {
    if (photoSetPose(figure->id, pose)) photoPanelRedraw();
    else sfx::play(sfx::BUZZ); // enough others are posed already
}

bool anybody() { return photoFigures() > 0; }

const char* who() { return photoChosen() < 0 ? tr("Nobody") : count(photoChosen() + 1, photoFigures()); }

void changeWho(int step) {
    const int all = photoFigures() + 1;
    photoChoose((photoChosen() + 1 + step + all) % all - 1);
}

const char* facing() {
    static char text[32];
    const PhotoFigure* figure = chosen();
    if (!figure || !figure->sides) return nullptr;
    const PhotoPose pose = photoPose(figure->id);
    if (pose.mirrored) return tr("Mirrored");
    if (pose.pose || !pose.turn) return tr("As it was");
    std::snprintf(text, sizeof text, "%d°", 45 * (pose.turn < 4 ? -pose.turn : 8 - pose.turn));
    return text;
}

// To the right is our right: seen from above, against the clock. A drawing
// has only its two sides.
void changeFacing(int step) {
    const PhotoFigure* figure = chosen();
    if (!figure || !figure->sides) {
        sfx::play(sfx::BUZZ);
        return;
    }
    PhotoPose pose = photoPose(figure->id);
    if (pose.pose) pose.mirrored = !pose.mirrored;
    else pose.turn -= step * 8 / figure->sides;
    ask(figure, pose);
}

// Not for a Gear, nor where there are only Gears.
bool drawn() {
    if (const PhotoFigure* figure = chosen()) return figure->poses > 0;
    for (int i = 0; i < photoFigures(); i++)
        if (photoFigure(i)->poses) return true;
    return false;
}

// Drawings with nothing in them are left out (many of the Gears' on the world map).
int filled(const PhotoFigure* figure, int upTo) {
    int n = 0;
    for (int i = 1; i <= upTo; i++) n += !photoSheetEmpty(&figure->sheet, i);
    return n;
}

int place(const PhotoFigure* figure) { return filled(figure, photoPose(figure->id).pose); }

int drawingAt(const PhotoFigure* figure, int place) {
    int i = 0;
    while (place > 0) place -= !photoSheetEmpty(&figure->sheet, ++i);
    return i;
}

const char* pose() {
    const PhotoFigure* figure = chosen();
    if (!figure) return nullptr;
    const int now = place(figure);
    return now ? count(now, filled(figure, figure->poses)) : tr("As it was");
}

void changePose(int step) {
    const PhotoFigure* figure = chosen();
    if (!figure) {
        sfx::play(sfx::BUZZ);
        return;
    }
    PhotoPose pose = photoPose(figure->id);
    const int all = filled(figure, figure->poses) + 1;
    pose.pose = drawingAt(figure, (place(figure) + step + all) % all);
    ask(figure, pose);
}

// The page: a small picture in each cell, the first one as it was.
constexpr int SHEET_W = 1408, SHEET_H = 1456; // 56 of them in a 4K window

struct Slot {
    int cell, used; // the frame it was last in sight
    bool done;      // an art pack's pictures may come later
};

struct {
    ImTextureData* sheet; // the pictures that were painted, w x h pixels each
    Slot slots[1024];
    PhotoBook* book;
    int id, own, flipY, w, h, frame, cell, turn;
    float scroll;
} page;

struct Grid {
    int columns, rows, shown;
    float across, down;
};

Grid grid(int cells, float width, float room) {
    const float u = skin::unit();
    auto with = [&](float inner) {
        Grid g;
        for (g.columns = std::max(1, int(width / (28 * u)));; g.columns++) {
            g.across = inner / g.columns;
            g.down = (g.across - 2 * u) * 1.2f + 2 * u;
            if (g.down <= room || g.across < 8 * u) break; // smaller ones where there is little room
        }
        g.rows = (cells + g.columns - 1) / g.columns;
        g.shown = std::clamp(int(room / g.down), 1, std::min(g.rows, 5));
        return g;
    };
    const Grid all = with(width);
    return all.rows > all.shown ? with(width - 10 * u) : all; // the scroll bar's
}

int cells() { return chosen() && chosen()->poses ? filled(chosen(), chosen()->poses) + 1 : 0; }

float pageHeight(float width, float room) {
    if (!cells()) return 0;
    const Grid g = grid(cells(), width, room);
    return g.shown * g.down;
}

void pick(const PhotoFigure* figure, int cell) {
    if (place(figure) == cell) return;
    PhotoPose pose = photoPose(figure->id);
    const unsigned before = sfx::plays();
    pose.pose = drawingAt(figure, cell);
    ask(figure, pose);
    if (sfx::plays() == before) sfx::play(sfx::MOVE);
}

// The sheet's part that has to go to the graphics card again.
void changed(int x, int y, int w, int h) {
    ImTextureData* t = page.sheet;
    if (t->Status != ImTextureStatus_OK && t->Status != ImTextureStatus_WantUpdates) return; // all of it goes
    if (t->Status == ImTextureStatus_WantUpdates) {
        const ImTextureRect r = t->UpdateRect;
        const int right = std::max(x + w, r.x + r.w), bottom = std::max(y + h, r.y + r.h);
        x = std::min(x, int(r.x)), y = std::min(y, int(r.y)), w = right - x, h = bottom - y;
    }
    t->UpdateRect = {(unsigned short)x, (unsigned short)y, (unsigned short)w, (unsigned short)h};
    t->Updates.resize(0);
    t->Updates.push_back(t->UpdateRect);
    t->SetStatus(ImTextureStatus_WantUpdates);
}

int slots() { return std::min(IM_COUNTOF(page.slots), SHEET_W / page.w * (SHEET_H / page.h)); }

// Where a cell's picture is in the sheet. -1: not there yet.
int find(int cell) {
    for (int i = 0; i < slots(); i++)
        if (page.slots[i].cell == cell) return i;
    return -1;
}

// Over the picture that was out of sight for the longest. False: there was nothing to do.
bool paint(const PhotoFigure* figure, int cell) {
    int at = find(cell);
    if (at >= 0 && page.slots[at].done) return false;
    if (at < 0)
        for (int i = at = 0; i < slots(); i++)
            if (page.slots[i].used < page.slots[at].used) at = i;
    const int across = SHEET_W / page.w, x = at % across * page.w, y = at / across * page.h;
    const int done = photoBookPaint(page.book, cell ? drawingAt(figure, cell) : figure->own, (uint8_t*)page.sheet->GetPixelsAt(x, y), page.w, page.h, SHEET_W);
    page.slots[at] = {cell, page.frame, done != 0};
    changed(x, y, page.w, page.h);
    return true;
}

void drawPage(float x, float y, float width, float height, int down, bool locked) {
    const PhotoFigure* figure = chosen();
    const float u = skin::unit();
    const int all = cells(), now = ImGui::GetFrameCount();
    const Grid g = grid(all, width, height + 1);
    const float most = (g.rows - g.shown) * g.down;
    const ImGuiIO& io = ImGui::GetIO();
    if (!locked && down) {
        const int cell = place(figure), row = (cell / g.columns + down + g.rows) % g.rows;
        pick(figure, std::min(row * g.columns + cell % g.columns, all - 1));
    }

    ImGui::SetCursorScreenPos({x, y});
    if (ImGui::InvisibleButton("poses", {g.columns * g.across, height}) && !ImGui::IsMouseDragPastThreshold(0)) {
        const int column = std::min(int((io.MousePos.x - x) / g.across), g.columns - 1);
        const int at = int((io.MousePos.y - y + page.scroll) / g.down) * g.columns + column;
        if (!locked && at < all) pick(figure, at);
    } else if (ImGui::IsItemActive() && ImGui::IsMouseDragPastThreshold(0)) page.scroll -= io.MouseDelta.y;
    if (ImGui::IsWindowHovered()) page.scroll -= io.MouseWheel * g.down;
    const float track = height - 16 * u, thumb = std::max(8 * u, height * g.shown / g.rows - 16 * u);
    const bool bar = most > 0 && thumb < track;
    if (bar) {
        ImGui::SetCursorScreenPos({x + g.columns * g.across, y});
        ImGui::InvisibleButton("bar", {10 * u, height});
        if (ImGui::IsItemActive()) page.scroll = (io.MousePos.y - y - 8 * u - thumb / 2) / (track - thumb) * most;
    }

    // Another figure, or closed in the meantime: what it knew is out of date.
    const int w = std::clamp(int(g.across - 2 * u), 1, SHEET_W / 8), h = std::clamp(int(g.down - 2 * u), 1, SHEET_H / 7);
    const bool fresh = !page.book || page.id != figure->id || page.w != w || page.h != h;
    if (fresh || page.flipY != figure->sheet.flipY) {
        photoBookClose(page.book);
        page.book = photoBookOpen(&figure->sheet, figure->poses);
        for (Slot& slot : page.slots) slot = {-1, -1, false};
        page.id = figure->id, page.w = w, page.h = h, page.turn = -1;
        page.flipY = figure->sheet.flipY;
    }
    page.frame = now;
    if (page.own != figure->own) // the camera went round it
        for (Slot& slot : page.slots)
            if (slot.cell == 0) slot = {-1, -1, false};
    page.own = figure->own;
    if (!page.sheet) {
        page.sheet = IM_NEW(ImTextureData)();
        page.sheet->Create(ImTextureFormat_RGBA32, SHEET_W, SHEET_H);
        page.sheet->SetStatus(ImTextureStatus_WantCreate);
        ImGui::RegisterUserTexture(page.sheet);
    }
    const int chosenCell = place(figure);
    if (fresh || page.cell != chosenCell) { // it stays in sight
        const float top = chosenCell / g.columns * g.down;
        if (fresh) page.scroll = top - g.shown / 2 * g.down;
        page.scroll = std::clamp(page.scroll, top - (g.shown - 1) * g.down, top);
    }
    page.cell = chosenCell;
    page.scroll = std::clamp(page.scroll, 0.0f, most);

    // Paint what is missing in sight, a few milliseconds in a frame, and go round so that each gets its turn.
    const float row = page.scroll / g.down;
    const int first = int(row + .01f) * g.columns, last = std::min(all, int(std::ceil(row - .01f + g.shown)) * g.columns);
    for (int i = first; i < last; i++)
        if (const int at = find(i); at >= 0) page.slots[at].used = now;
    const Uint64 start = SDL_GetTicksNS();
    bool painted = false;
    for (int i = first; page.book && i < last && !(painted && SDL_GetTicksNS() - start > 5 * SDL_NS_PER_MS); i++) {
        page.turn = (page.turn + 1) % (last - first);
        painted |= paint(figure, first + page.turn);
    }

    ImDrawList* draw = ImGui::GetWindowDrawList();
    ImTextureRef sheet;
    sheet._TexData = page.sheet;
    draw->PushClipRect({x - u, y - u}, {x + g.columns * g.across, y + height}, true);
    for (int i = first; i < last; i++) {
        const ImVec2 min(std::round(x + i % g.columns * g.across), std::round(y + i / g.columns * g.down - page.scroll));
        const ImVec2 max(min.x + int(g.across - 2 * u), min.y + int(g.down - 2 * u));
        const bool mine = i == chosenCell;
        draw->AddRectFilled(min, max, mine ? IM_COL32(58, 44, 96, 255) : i ? IM_COL32(30, 27, 62, 255) : IM_COL32(52, 52, 58, 255));
        if (const int at = find(i); at >= 0) {
            const int across = SHEET_W / w;
            ImVec2 from(at % across * w / float(SHEET_W), at / across * h / float(SHEET_H));
            ImVec2 to(from.x + w / float(SHEET_W), from.y + h / float(SHEET_H));
            if (i ? photoPose(figure->id).mirrored : figure->ownMirrored) std::swap(from.x, to.x);
            draw->AddImage(sheet, min, max, from, to, mine ? IM_COL32_WHITE : IM_COL32(204, 204, 204, 255));
        }
        if (mine) draw->AddRect({min.x - u / 2, min.y - u / 2}, {max.x + u / 2, max.y + u / 2}, IM_COL32(232, 60, 255, 255), 0, 0, u);
    }
    draw->PopClipRect();
    if (bar)
        skin::scrollBar(draw, {x + g.columns * g.across + 2 * u, y}, height, (track - thumb) * page.scroll / most, thumb);
}

const PhotoPage posePage = {pageHeight, drawPage};
} // namespace

const PhotoLine photoFigureLine = {N_("Figure"), anybody, who, changeWho, nullptr, nullptr};
const PhotoLine photoFacingLine = {N_("Facing"), anybody, facing, changeFacing, nullptr, nullptr};
const PhotoLine photoPoseLine = {N_("Pose"), drawn, pose, changePose, nullptr, nullptr, &posePage};

// As over a player's head in the minigames (menu.cpp).
void photoFigureMark() {
    if (page.book && page.frame != ImGui::GetFrameCount()) { // the page was left
        photoBookClose(page.book);
        page.book = nullptr;
    }
    const PhotoFigure* figure = chosen();
    float x, y, left, top, right, bottom;
    int seen[4];
    if (!figure || !presentPictureRect(seen) || !presentDisplayToWindow(figure->head.x, figure->head.y, &x, &y) ||
        !presentDisplayToWindow(0, 0, &left, &top) || !presentDisplayToWindow(1, 1, &right, &bottom)) return;
    const MinigameMark mark = minigameMarkPlace(x, y, right - left, bottom - top, seen);
    const float middle = (mark.left.y + mark.right.y + mark.tip.y) / 3;
    auto inner = [&](MinigameMarkPoint p) {
        return ImVec2(mark.tip.x + (p.x - mark.tip.x) * .6f, middle + (p.y - middle) * .6f);
    };
    auto outer = [](MinigameMarkPoint p) { return ImVec2(p.x, p.y); };
    ImDrawList* draw = ImGui::GetBackgroundDrawList();
    draw->PushClipRect(ImVec2(seen[0], seen[1]), ImVec2(seen[0] + seen[2], seen[1] + seen[3]), true);
    draw->AddTriangleFilled(outer(mark.left), outer(mark.right), outer(mark.tip), IM_COL32(24, 20, 36, 255));
    draw->AddTriangleFilled(inner(mark.left), inner(mark.right), inner(mark.tip), IM_COL32(255, 248, 194, 255));
    draw->PopClipRect();
}

void photoFigureTap(float x, float y) {
    float atX, atY;
    if (!presentWindowToDisplay(x, y, &atX, &atY)) return;
    const int place = photoFigureAt(atX, atY);
    if (place < 0 || place == photoChosen()) return;
    photoChoose(place);
    sfx::play(sfx::MOVE);
}
