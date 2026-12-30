// Treasure reads the player's Disc 1 once. A visit takes its own read-only
// snapshot of progress. Neither progress nor spoiler choices enter the cache.
#include "viewer.h"
#include "bestiary_data.h"
#include "field_locations.h"
#include "save_choice.h"
#include "treasure_count.h"
#include "ui/l10n.h"
#include "ui/menu.h"
#include "ui/options.h"
#include "ui/place_names.h"
#include "ui/skin.h"
#include "imgui_internal.h"

extern "C" {
#include "system/settings.h"
}

#include <cstdio>
#include <cstring>
#include <map>
#include <memory>

namespace {
using namespace extras;
using namespace extras::treasure;
namespace opt = menu::opt;

struct Catalogue {
    std::string path;
    uint64_t fingerprint = 0;
    std::vector<XgFind> records;
    std::map<uint16_t, std::string> names;
};
Catalogue cache;

struct Page {
    std::unique_ptr<XgDisc, decltype(&xgDiscClose)> disc{nullptr, xgDiscClose};
    std::unique_ptr<XgFindsScan, decltype(&xgFindsFree)> scan{nullptr, xgFindsFree};
    SaveChoice saves;
    List list;
    bool showNames = false;
    bool ready = false, focus = true, resetScroll = true;
    int here = -1;
    std::vector<int> reached;
    menu::OptionHelp help;
};
std::unique_ptr<Page> page;

const char* areaName(const Place& p) {
    return p.name.empty() ? tr("Elsewhere") : tr(p.name.c_str());
}

void recount() {
    Page& s = *page;
    const auto* source = s.saves.current();
    s.list = count(cache.records, source ? source->vars : nullptr, placeAreaEnglish,
                   [](int room) { return fieldLocation(room).room; });
    s.ready = s.resetScroll = true;
    s.here = -1;
    uint8_t visited[730] = {};
    if (source) xgSaveVisited(source->live ? nullptr : &source->save, visited);
    s.reached = s.list.reached(visited, placeAreaEnglish);
    if (source && source->live) {
        const char* here = placeAreaEnglish(xgSaveVarsRoom());
        for (auto it = s.reached.begin(); here && it != s.reached.end(); ++it) {
            if (s.list.places[*it].name != here) continue;
            s.here = *it;
            std::rotate(s.reached.begin(), it, it + 1);
            break;
        }
    }
}

void opened() {
    if (!treasureShortcut()) opt::clearSubmenu(menu::EXTRAS);
    page = std::make_unique<Page>();
    Page& s = *page;
    s.showNames = settingsBool("treasure_show_names", 0);
    for (XgDisc* disc : openDriveDiscs()) {
        if (xgDiscNumber(disc) == 1) s.disc.reset(disc);
        else xgDiscClose(disc);
    }
    if (!s.disc) return;
    s.saves.read(fromGame(), !treasureShortcut());
    if (!cache.records.empty() && cache.path == xgDiscPath(s.disc.get()) &&
        cache.fingerprint == xgDiscFingerprint(s.disc.get())) {
        recount();
    } else {
        s.scan.reset(xgFindsBegin(s.disc.get()));
    }
}

void closed() {
    if (!treasureShortcut()) opt::clearSubmenu(menu::EXTRAS);
    page.reset();
}

void stepScan(int rooms) {
    Page& s = *page;
    if (!s.scan) return;
    int done = xgFindsStep(s.scan.get(), rooms);
    if (!done) return;
    int n = xgFindsCount(s.scan.get());
    if (done > 0 && n > 0) {
        cache = {};
        cache.path = xgDiscPath(s.disc.get());
        cache.fingerprint = xgDiscFingerprint(s.disc.get());
        for (int i = 0; i < n; ++i) cache.records.push_back(*xgFindsGet(s.scan.get(), i));
        logEvent("treasure: %d finds, %d unresolved commands omitted", n, xgFindsUncertain(s.scan.get()));
        recount();
    }
    s.scan.reset();
}

std::string contents(const XgFind& f) {
    std::string text;
    for (int j = 0; j < f.itemCount; ++j) {
        const uint16_t item = f.items[j];
        auto& name = cache.names[item];
        if (name.empty()) {
            char buf[160];
            xgBeastItemName(page->disc.get(), xgFindItemCategory(item), item & 255, buf, sizeof buf);
            for (char* c = buf; *c; ++c) if (*c == '\n' || *c == '\r') *c = ' ';
            name = *buf ? buf : formatStateText("%s #%04X", tr("Unknown"), (unsigned)item);
        }
        if (j) text += ", ";
        text += name;
    }
    return text;
}

std::string breakdown(const Counts& c) {
    std::string text;
    auto append = [&](const char* kind, Count count) {
        if (!count.total) return;
        if (!text.empty()) text += "   ";
        text += kind;
        text += " ";
        if (page->saves.current()) text += std::to_string(count.taken) + "/";
        text += std::to_string(count.total);
    };
    append(tr("Chests"), c.chests);
    append(tr("Gifts"), c.gifts);
    return text;
}

// Keep a whole find or place as one keyboard, pad and touch target. Break
// text with the menu's language rules before drawing the frame, so the
// label and its right-aligned status can never write over one another.
std::string fit(const std::string& text, float width) {
    if (ImGui::CalcTextSize(text.c_str()).x <= width) return text;
    std::string lines(2 * text.size() + 1, '\0');
    menu::wrapText(text.c_str(), std::max(1.f, width), lines.data(), lines.size());
    lines.resize(strlen(lines.c_str()));
    return lines;
}

void frame(ImVec2 at, float width, float height) {
    // Half-size window pieces for the smaller frames inside a full pane.
    skin::box(ImGui::GetWindowDrawList(), at, {at.x + width, at.y + height}, .5f * unit());
}

struct Row {
    std::string label, value;
    float width, height, right, below;

    Row(float w, const std::string& title, const std::string& status = {})
        : width(w) {
        float inner = w - 10 * unit();
        value = fit(status, inner);
        ImVec2 size = ImGui::CalcTextSize(value.c_str());
        right = w - 5 * unit() - size.x;
        float left = value.empty() ? inner : inner - size.x - 6 * unit();
        bool stack = left < inner * .45f;
        label = fit(title, stack ? inner : left);
        float h = ImGui::CalcTextSize(label.c_str()).y;
        below = stack ? h : 0;
        h = std::max(h, below + size.y);
        height = h + 5 * unit();
    }

    bool draw(const char* id = nullptr, bool good = false) const {
        const ImVec2 start = ImGui::GetCursorScreenPos();
        const ImVec2 size(width, height);
        bool pressed = false;
        // Use the exact frame as the target. A Selectable inherits the
        // preceding combo's text baseline on the same line, offsetting the
        // refresh target below the picker and stealing Up from Places.
        if (id) pressed = ImGui::InvisibleButton(id, size, ImGuiButtonFlags_EnableNav);
        else ImGui::Dummy(size);
        if (!ImGui::IsItemVisible()) return pressed;
        frame(start, width, height);
        auto* dl = ImGui::GetWindowDrawList();
        // Match the arrow even before the first move. A mouse hover
        // replaces the navigation highlight when the arrow goes away.
        const bool hot = id && (ImGui::GetCurrentContext()->NavCursorVisible ? ImGui::IsItemFocused()
                                                                            : ImGui::IsItemHovered());
        const float x = start.x + 5 * unit(), y = start.y + 2 * unit();
        auto normal = ImGui::GetColorU32(ImGuiCol_Text);
        skin::pushOptionText(hot);
        dl->AddText({x, y}, ImGui::GetColorU32(ImGuiCol_Text), label.c_str());
        skin::popOptionText();
        dl->AddText({start.x + right, y + below}, good ? ImGui::GetColorU32(skin::textGood) : normal, value.c_str());
        return pressed;
    }
};

bool back() {
    if (treasureShortcut() || !opt::popSubmenu(menu::EXTRAS)) return false;
    page->help = {};
    page->focus = true;
    return true;
}

std::string progress(Count total) {
    if (!page->saves.current()) return {};
    // Keep the count in place when the last item turns 99% into 100%.
    const int percent = total.percent();
    return formatStateText("%02d/%02d   %s%02d%%", total.taken, total.total, percent < 100 ? " " : "", percent);
}

void progressRow(const char* label, Count total) {
    if (!opt::row(label, nullptr, opt::SIMPLE)) return;
    const auto text = progress(total);
    // Start with the full column every frame. Otherwise the table moves the
    // text to the right before we reserve the submenu arrow's space again.
    opt::leftAlign();
    const float space = ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize((text + "  >").c_str()).x;
    if (space < 0) {
        opt::plainValue(text.c_str());
        return;
    }
    ImGui::AlignTextToFramePadding();
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + floorf(space));
    ImGui::TextUnformatted(text.c_str());
}

struct ItemRow {
    Row row;
    bool isItem;
};

std::string itemLabel(const Find& f) {
    return f.visible(page->showNames) ? contents(f.record) : "?";
}

// Keep every item in controller navigation without making it a spoiler toggle.
// The shortcut measures these same rows to fit short lists to their contents.
std::vector<ItemRow> items(const Place& p, float width) {
    std::vector<ItemRow> rows;
    for (auto& r : p.rooms) {
        rows.push_back({Row(width, tr(r.name.c_str())), false});
        for (const auto& f : r.finds) rows.push_back({Row(width, itemLabel(f)), true});
    }
    return rows;
}

void drawItems(const std::vector<ItemRow>& rows, bool focus = false) {
    int index = 0;
    for (const auto& item : rows) {
        if (!item.isItem) {
            item.row.draw();
            continue;
        }
        ImGui::PushID(index++);
        if (focus && index == 1) ImGui::SetKeyboardFocusHere();
        item.row.draw("##item");
        ImGui::PopID();
    }
}

Row summary(const Place& p, float width) {
    return Row(width, areaName(p), progress(p.counts.together()));
}

void quick(const Area& a) {
    Page& s = *page;
    Place* p = s.here < 0 ? nullptr : &s.list.places[s.here];
    const char* name = placeArea(xgSaveVarsRoom());
    const float width = std::min(a.size().x, 340 * unit());
    const float inner = width - 26 * unit(); // beginPane's frame, pointer and scroll bar
    Row title = p ? summary(*p, inner) : Row(inner, name ? name : tr("Current area"), tr("Empty"));
    const float gap = 10 * unit();
    const float head = title.height + 10 * unit();
    auto rows = p ? items(*p, inner) : std::vector<ItemRow>();
    float height = head;
    if (!rows.empty()) {
        height += gap + 10 * unit() - ImGui::GetStyle().ItemSpacing.y;
        for (const auto& item : rows) height += item.row.height + ImGui::GetStyle().ItemSpacing.y;
    }
    height = std::min(height, a.size().y);
    const float x = floorf(a.min.x + (a.size().x - width) * .5f);
    const float y = floorf(a.min.y + (a.size().y - height) * .5f);
    if (beginPane("##area", {x, y}, {x + width, y + head}))
        title.draw(nullptr, p && p->counts.together().percent() == 100);
    endPane();
    if (rows.empty()) return;
    if (beginPane("##rooms", {x, y + head + gap}, {x + width, y + height})) {
        if (s.resetScroll) ImGui::SetScrollY(0);
        drawItems(rows, s.resetScroll);
        s.resetScroll = false;
    }
    endPane();
}

// F1 uses the same rows, submenus and help pane as Extras. Only the
// field shortcut uses the compact, separately framed list above.
void saveRows() {
    SaveChoice& choice = page->saves;
    if (opt::row(N_("Save"), nullptr, opt::SIMPLE)) {
        if (choice.current()) {
            std::vector<const char*> labels;
            for (const auto& source : choice.sources) labels.push_back(source.label.c_str());
            int selected = opt::listChoice("treasure-save", labels.data(), (int)labels.size(), choice.selected);
            if (selected != choice.selected) {
                choice.selected = selected;
                recount();
            }
            menu::hint("%s", choice.current()->label.c_str());
        } else {
            opt::plainValue(tr("Empty"));
            menu::hint("No game is running and there is no save on the memory cards.");
        }
    }
    if (opt::row(N_("Memory cards"), nullptr, opt::SIMPLE)) {
        if (opt::actionRow({{tr("Read the memory cards")}}) == 0) {
            choice.read(fromGame());
            recount();
            sound(2);
        }
        menu::hint("Read the memory cards");
    }
    if (choice.current()) progressRow(N_("Disc 1"), page->list.totals.together());
    opt::specRow("treasure_show_names");
    page->showNames = settingsBool("treasure_show_names", 0);
}

void roomRows(const Place& p) {
    progressRow(N_("Progress"), p.counts.together());
    int index = 0;
    for (const auto& r : p.rooms) {
        bool first = true;
        for (const auto& f : r.finds) {
            if (!opt::row(first ? r.name.c_str() : "", nullptr, opt::SIMPLE)) continue;
            first = false;
            const std::string label = itemLabel(f);
            // The arrow can stop at each read-only value, including repeated
            // question marks. Leave the label and wrapping to the menu.
            const std::string id = "##find" + std::to_string(index++);
            const ImGuiContext& g = *ImGui::GetCurrentContext();
            skin::pushOptionText(ImGui::GetID(id.c_str()) == (g.NavCursorVisible ? g.NavId : g.HoveredIdPreviousFrame));
            opt::plainValue(label.c_str());
            skin::popOptionText();
            const ImVec2 pos = ImGui::GetItemRectMin(), size = ImGui::GetItemRectSize();
            ImGui::SetCursorScreenPos(pos);
            ImGui::InvisibleButton(id.c_str(), size, ImGuiButtonFlags_EnableNav);
            menu::hint("%s", tr(r.name.c_str()));
        }
    }
}

void treasureRows() {
    Page& s = *page;
    opt::beginPage("treasure", menu::EXTRAS);
    if (opt::atRoot()) saveRows();
    if (s.reached.empty()) {
        if (opt::row(N_("Places"), nullptr, opt::SIMPLE)) opt::plainValue(tr("Empty"));
    } else {
        opt::group(N_("Places"));
        for (int i : s.reached) {
            const Place& p = s.list.places[i];
            const char* label = p.name.empty() ? N_("Elsewhere") : p.name.c_str();
            const std::string total = progress(p.counts.together());
            if (opt::beginSubmenu(label, label, total.c_str(), nullptr, opt::SIMPLE)) {
                roomRows(p);
                opt::endSubmenu();
            }
        }
    }
    opt::endPage();
}

void draw(const Area& a) {
    Page& s = *page;
    stepScan(16);
    if (s.ready && !treasureShortcut()) {
        drawOptions(a, "##treasure", s.help, treasureRows, opt::submenuTitle(menu::EXTRAS), s.focus);
        s.focus = opt::takeSubmenuEnter();
        if (s.focus) s.help = {};
        return;
    }
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6 * unit(), 5 * unit()));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(5 * unit(), 2.5f * unit()));
    if (!s.ready) {
        const float width = std::min(a.size().x, 340 * unit());
        const float x = a.min.x + (a.size().x - width) * .5f;
        Row status(width - 26 * unit(), s.scan ? tr("Disc 1") :
                   !s.disc ? tr("The list is read from Disc 1. Its image was not found.") :
                             tr("No treasure records could be read from Disc 1."),
                   s.scan ? std::to_string(int(100 * xgFindsProgress(s.scan.get()))) + "%" : "");
        const float h = status.height + 10 * unit();
        const float y = a.min.y + (a.size().y - h) * .5f;
        if (beginPane("##reading", {x, y}, {x + width, y + h})) status.draw();
        endPane();
    } else {
        quick(a);
    }
    ImGui::PopStyleVar(2);
}

bool waitVerb(const Args&) {
    stepScan(730);
    return page->ready;
}
bool infoVerb(const Args& a) {
    if (!waitVerb(a)) return false;
    const auto* source = page->saves.current();
    fprintf(stderr, "treasure: %s, %zu places, %s\n", source ? source->label.c_str() : "no progress",
            page->list.places.size(), breakdown(page->list.totals).c_str());
    return true;
}
bool placeVerb(const Args& a) {
    if (!waitVerb(a)) return false;
    if (treasureShortcut()) return false;
    for (int i : page->reached) {
        const auto& p = page->list.places[i];
        if (p.name != a.text && strcmp(areaName(p), a.text)) continue;
        const char* label = p.name.empty() ? N_("Elsewhere") : p.name.c_str();
        opt::openSubmenu(menu::EXTRAS, {label, label});
        page->focus = true;
        page->help = {};
        return true;
    }
    return false;
}
bool dumpVerb(const Args& a) {
    if (!waitVerb(a)) return false;
    FILE* file = fopen(a.text, "w");
    if (!file) return false;
    for (const auto& p : page->list.places) {
        fprintf(file, "%s | %s", areaName(p), breakdown(p.counts).c_str());
        if (page->saves.current()) fprintf(file, " | %d%%", p.counts.together().percent());
        fputc('\n', file);
        for (const auto& r : p.rooms) {
            fprintf(file, "  %s\n", r.name.c_str());
            for (const auto& f : r.finds) {
                const auto& x = f.record;
                fprintf(file, "    %s room=%d room2=%d mark=%d.%d %s %s\n",
                        x.kind == XG_FIND_GIFT ? "gift" : "chest", x.room, x.room2, x.variable, x.bit,
                        !page->saves.current() ? "unknown" : f.found ? "found" : "missing",
                        itemLabel(f).c_str());
            }
        }
    }
    bool ok = !ferror(file);
    return fclose(file) == 0 && ok;
}

const Verb verbs[] = {
    {verb::wait, waitVerb},
    {verb::info, infoVerb},
    {verbSpec("place", anyText), placeVerb},
    {verbSpec("dump", anyText), dumpVerb},
};
const Viewer viewer = {"treasure", N_("Treasure"),
                       N_("Chests, gifts and completion by area in this game or a memory card save"), 76,
                       opened, closed, draw, back, verbs};
} // namespace

XG_EXTRAS_VIEWER(viewer);
