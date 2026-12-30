// The extras' shell (extras.h, viewer.h): their loop while the game is
// paused (or not running), their ImGui context, the home screen, the viewer
// framework, status messages and XG_EXTRAS_SCRIPT.
//
// ImGui: a context of the extras' own, with Vulkan and SDL backends of its
// own. Whichever opens first (F1 or --extras) owns the shared font atlas:
// the game's font and the skin's pictures live there (port/src/ui/skin.h
// keeps one set). The menu's context is current again whenever the extras
// are not running code of their own.
//
// XG_EXTRAS_SCRIPT=file: the extras driven from a script, for headless runs.
// Each line is "<frame> <command> [argument]", <frame> counting the frames
// the extras have been open (all openings together):
//   key <SDL key name>   press and release a key (Down, Return, Escape...)
//   text <text>          type text
//   pad <button>         a gamepad button as ImGui sees it: up down left right
//                        a b x y l1 r1 start back
//   stick <x> <y>        hold the right stick (-1..1); 0 0 releases it
//   nav <label>          log controller focus and scroll position
//   mouse <x> <y>        move the mouse (window coordinates)
//   click <x> <y>        and click there
//   rclick <x> <y>       a right click there
//   wheel <n>            the mouse wheel, n steps (negative: down)
//   open <viewer id>     open a viewer (browser, ...)
//   home                 back to the home screen
//   back                 the viewer's Back, then the linked source or home
//   return               return directly to the linked source
//   do <cmd> [arg]       the open viewer's own command (viewer.h, verbs.h)
//   shot <name>          write the window's picture as <name>.png (into
//                        XG_DUMP_PRESENT, else XG_DUMP_FRAMES, else the
//                        working directory)
//   leave                leave the extras
// XG_EXTRAS_OPEN=<id>: open that viewer when the extras first open.

#include "system/netplay.h"
#include "system/env.h"
#include <SDL3/SDL.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include <memory>

#include "imgui.h"
#include "ui/wrapped.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_vulkan.h"
#include "imgui_internal.h"
#include "picker.h"
#include "shell.h"
#include "ui/heropage.h"
#include "ui/hotkey.h"
#include "ui/sfx.h"
#include "ui/menu.h"
#include "ui/l10n.h"
#include "ui/options.h"
#include "ui/pointer.h"
#include "ui/skin.h"
#include "ui/texture_list.h"
#include "view.h"
#include "replace.h"
extern "C" {
#include "gpu/portrait_pack.h"
#include "gpu/moviepack.h"
}
#include "viewer.h"
#include "library.h"
#include "search_pages.h"
#include "bookmarks.h"
#include "bookmark_path.h"
#include "bookmark_words.h"

extern "C" {
#include "cd/cd.h"
#include "extras.h"
#include "disc.h"
#include "files.h"
#include "gpu/gpu.h"
#include "gpu/secondwindow.h"
#include "system/secondscreen.h"
#include "preview.h"
#include "audiotap.h"
#include "sandbox.h"
#include "system/hw.h"
#include "system/pad.h"
#include "system/savestate.h"
#include "system/settings.h"
#include "system/start.h"
#include "system/stateimage.h"
#include "system/touch.h"
#include "ui/ui.h"
void quitNow(void); // port/src/system/quit.c
int quitRequested(void);
}

#define IMAGE_COUNT 8

namespace extras {

namespace {

// The extras the home screen lists; a viewer registering the same id
// replaces its placeholder ("coming").
struct Planned {
    const char* id;
    const char* name;
    const char* blurb;
    int order;
};
const Planned planned[] = {
    {"browser", N_("Asset browser"), N_("Both discs' files: kinds, hex, LZSS, offset bundles, TIM pictures; export"), 10},
    {"visuals", N_("Visual library"), N_("Sprites, models, animations and the Attack viewer"), 20},
    {"jukebox", N_("Jukebox"), N_("Music and sound effects"), 70},
    {"tables", N_("Game tables"), N_("The game's data tables: items, enemies, shops"), 80},
};

std::vector<const Viewer*>& registry() {
    static std::vector<const Viewer*> viewers; // made on first use: registrations run at static init
    return viewers;
}

struct HomeEntry {
    const char* id;
    const char* name;
    const char* blurb;
    int order;
    const Viewer* viewer; // null: coming
};

enum class HomeGroup { Battle, Minigames, Media, Reference, Tools, DebugMenu };

HomeGroup homeGroup(const HomeEntry& entry) {
    if (!strcmp(entry.id, "minigames")) return HomeGroup::Minigames;
    if (entry.viewer && entry.viewer->gameOnly) return HomeGroup::Battle;
    if (!strcmp(entry.id, "visuals") || !strcmp(entry.id, "jukebox") || !strcmp(entry.id, "gallery"))
        return HomeGroup::Media;
    if (!strcmp(entry.id, "browser") || !strcmp(entry.id, "scripts") || !strcmp(entry.id, "exports"))
        return HomeGroup::Tools;
    return HomeGroup::Reference;
}

const char* const bookmarksGroup = N_("Bookmarks"); // the home's category of bookmarks, after the groups
const char* const debugMenuHint = N_("Choose a game mode. This ends the current game without saving.");

const char* homeGroupName(HomeGroup group) {
    switch (group) {
    case HomeGroup::Battle: return N_("Battle modes");
    case HomeGroup::Minigames: return N_("Minigames");
    case HomeGroup::Media: return N_("Media");
    case HomeGroup::Reference: return N_("Reference");
    case HomeGroup::Tools: return N_("Tools");
    case HomeGroup::DebugMenu: return N_("Debug menu");
    }
    return "";
}

// A group that is one page: its row in the home's list opens the page itself (the viewer of this id), and
// Back returns to that row. Null: the group opens as a list of its entries.
const char* homeGroupPage(HomeGroup group) {
    return group == HomeGroup::Minigames ? "minigames" : nullptr;
}

struct Step {
    unsigned long at;
    char cmd[16];
    char arg[256];
    bool done;
};

struct Release {
    unsigned long at;
    int kind; // 0 key (scancode), 1 ImGui gamepad key, 2 mouse button
    int code;
};

struct PaneNav {
    ImGuiID pane;
    ImGuiWindow* window;
};

struct PaneFrame { ImVec2 min, max; };

struct State {
    bool haveDevice, ready, open, leaving, quitAfter, rendered, fromMenu, openedOnce, escapeFree;
    bool mouseEnabled;
    bool quickTreasure, treasureCrossDown;
    UiVulkan dev;
    Device device;
    ImGuiContext* ctx;
    ImGuiContext* menuCtx; // current when the extras opened (the menu's), restored after
    VkFormat pipelineFormat;
    float unit = 0.0f;
    int fontScale = 0;
    float pixelsPerUnit;
    float imePixelsPerUnit;
    decltype(ImGuiPlatformIO::Platform_SetImeDataFn) sdlSetImeData;
    float menuUnit;
    float scriptStickX = 0, scriptStickY = 0;
    bool scriptStick = false;
    menu::OptionHelp homeHelp;
    bool homeFocus = false;
    // The home is a category page (drawHomeRows): the category a viewer was opened from, open again
    // when it closes; the row the cursor goes back to there (an entry's id, a bookmark's key); and in
    // Bookmarks, the bookmark whose page is open (its key; empty: their list).
    std::string homeCategory, homeReturn, homeBookmark;
    BookmarkEdit bookmarkEdit;
    bool bookmarkFromPage = false; // the bookmark queued was opened from its page (dispatchBookmark)
    const Viewer* viewer; // the open one, null: home
    char status[256];
    char statusLog[256]; // the same in English, for the logs (ui/l10n.h)
    bool statusError;
    uint64_t statusAt;
    unsigned long frames;
    const char* shot;
    char shotName[256];
    std::vector<Step> steps;
    bool scriptLoaded;
    std::vector<Release> releases;
    ImGuiID lastNav;
    ImGuiID leftFrom; // Left pressed on this item: still there next frame, it had nowhere to go
    bool navReset;    // the screen changed: the cursor on its first item
    ImGuiID focusPane; // a horizontal move with no item in the adjacent pane's direction
    std::vector<PaneNav> paneNav;
    std::vector<PaneFrame> paneFrames;
    bool intoGame;    // left into the game (leaveIntoGame)
    bool debugAsk;    // confirm before discarding a running game
    ViewerNavigation navigation;
    std::unique_ptr<Bookmarks> bookmarks;
    std::string bookmarkLoadError;
    std::unique_ptr<View> bookmarkPicture;
    std::string pictureKey;
    bool bookmarkSave = false, bookmarkOpen = false;
    std::string bookmarkLabel;
    Bookmark bookmarkTarget;
    // The focused view (viewer.h): drawn this frame / the last; the cursor
    // to put on its asset (or its bar); the list's row to take it back, for
    // this many frames, with the pointer shown when it was at the opening.
    bool focusNow = false, focusLast = false, focusInit = false, focusCursor = false, barFirst = false;
    int focusReturn = 0;
    int barLines = 1, barNeeded = 1; // the bar's rows of controls: drawn, and needed last frame
    // Stock / Enhanced (viewer.h): the choice per viewer (its id, or the visual library's
    // page), whether the open one offered it this frame / the last (the shortcut, the
    // footer), and a toggle asked for by the replacements key (F12) outside the frame.
    bool scripted = false;
    std::vector<std::pair<std::string, int>> looks;
    bool lookNow = false, lookLast = false, lookToggle = false;
    unsigned lookWanted = 0; // what the open viewer's look covers (viewer.h LOOK_* / XG_REPLACE_*)
    bool helpRequested = false;
    bool mouseAsk = false, mouseAskOpen = false;
    ImDrawList* touchPadList = nullptr;
    struct {
        SDL_WindowID window;
        SDL_FingerID finger;
        bool awaitingFinger;
        bool scrollbar;
    } touch = {};
    ImGuiID touchDragId = 0, touchScrollbarId = 0;
};

State st;

// The open viewer's name for its look: the visual library's page, else the viewer's id.
std::string lookKey() {
    if (st.viewer == nullptr) return "";
    if (!strcmp(st.viewer->id, "visuals") && *visualFamily()) return visualFamily();
    return st.viewer->id;
}

const char* lookName(int l) {
    return l == LOOK_COMPARE ? N_("Compare") : l == LOOK_ENHANCED ? N_("Enhanced") : N_("Stock");
}

// A toggle (the bar's button, F12, Select): Stock and Enhanced in turn (Compare goes to
// Stock); Compare is chosen only in a viewer's options (lookOptions).
void lookStep() {
    int next = look(st.lookWanted) == LOOK_STOCK ? LOOK_ENHANCED : LOOK_STOCK;
    setLook(next);
    sound(1);
    status("%s", tr(next == LOOK_STOCK ? N_("Stock: the assets as on the disc")
                                       : N_("Enhanced: with the installed replacement packs")));
    logEvent("look: %s %s", lookKey().c_str(), next == LOOK_STOCK ? "stock" : "enhanced");
}

PFN_vkVoidFunction loadVk(const char* name, void* user) {
    const UiVulkan* d = (const UiVulkan*)user;
    PFN_vkVoidFunction f = ((PFN_vkGetInstanceProcAddr)d->getInstanceProcAddr)((VkInstance)d->instance, name);
    if (f == nullptr && strstr(name, "KHR") != nullptr) {
        f = (PFN_vkVoidFunction)+[]() { fprintf(stderr, "extras: a Vulkan function they never use was called\n"); };
    }
    return f;
}

void checkVk(VkResult r) {
    if (r != VK_SUCCESS) {
        fprintf(stderr, "extras: vulkan error %d\n", (int)r);
    }
}

const Viewer* findViewer(const std::string& id);

std::vector<HomeEntry> homeEntries(bool includeGameOnly = st.fromMenu) {
    std::vector<HomeEntry> list;
    for (const Planned& p : planned) {
        list.push_back({p.id, p.name, p.blurb, p.order, nullptr});
    }
    for (const Viewer* v : registry()) {
        if ((v->gameOnly && !includeGameOnly) || visualTarget({v->id, {}}).viewer != v->id) continue;
        bool replaced = false;
        for (HomeEntry& e : list) {
            if (strcmp(e.id, v->id) == 0) {
                e = {v->id, v->name, v->blurb, v->order, v};
                replaced = true;
            }
        }
        if (!replaced) {
            list.push_back({v->id, v->name, v->blurb, v->order, v});
        }
    }
    if (const Viewer* visuals = findViewer("visuals")) {
        list.push_back({"gallery", N_("Movies and pictures"),
                        N_("Movies, portraits, event pictures and cutscenes"), 75, visuals});
    }
    std::stable_sort(list.begin(), list.end(), [](const HomeEntry& a, const HomeEntry& b) {
        HomeGroup left = homeGroup(a), right = homeGroup(b);
        return left == right ? a.order < b.order : left < right;
    });
    return list;
}

const char* searchKeywords(const char* id) {
    if (!strcmp(id, "gallery")) return "movies, pictures, gallery, cutscenes, portraits, fmv";
    if (!strcmp(id, "jukebox")) return "music, ost, soundtrack, bgm, audio";
    if (!strcmp(id, "bestiary")) return "enemies, monsters, drops";
    if (!strcmp(id, "treasure")) return "chests, gifts, area, locations, completion, percentage, loot, collectibles";
    if (!strcmp(id, "visuals")) return "sprites, models, animations, attack viewer, map viewer, maps, battle effects";
    if (!strcmp(id, "minigames")) return "cards, kislev";
    if (!strcmp(id, "battle-arena")) return "battling, gear arena, online";
    if (!strcmp(id, "versus-battle")) return "online, pvp";
    if (!strcmp(id, "boss-gauntlet")) return "bosses, boss rush";
    if (!strcmp(id, "tables")) return "items, shops, weapons, data";
    if (!strcmp(id, "browser")) return "files, hex, tim, disc, export";
    if (!strcmp(id, "scripts")) return "dialogue, events";
    if (!strcmp(id, "exports")) return "export folder";
    return nullptr;
}

// ---- viewers ----------------------------------------------------------------------------------

const Viewer* findViewer(const std::string& id) {
    for (const Viewer* v : registry()) if (id == v->id) return v;
    return nullptr;
}

// Use the same destinations to index and open a result. The registry is
// complete by the first menu frame, and the id strings must outlive Search.
const std::vector<SearchLink>& searchLinks() {
    static const auto links = [] {
        std::vector<SearchLink> list;
        if (findViewer("visuals")) {
            visualSearchLinks(list);
            if (findViewer("gallery")) gallerySearchLinks(list);
        }
        return list;
    }();
    return links;
}

void resetViewerNav() {
    st.status[0] = '\0';
    st.navReset = true;
    st.focusPane = 0;
    st.paneNav.clear();
    st.leftFrom = 0;
    for (ImGuiWindow* w : ImGui::GetCurrentContext()->Windows) {
        w->Scroll = ImVec2(0, 0);
        w->ScrollTarget = ImVec2(FLT_MAX, FLT_MAX);
    }
}

class ShellNavigationHost : public NavigationHost {
public:
    bool exists(const std::string& id) override { return findViewer(id) != nullptr; }
    void open(const std::string& id) override {
        st.viewer = findViewer(id);
        logEvent("viewer: %s", id.c_str());
        resetViewerNav();
        if (st.viewer->opened) st.viewer->opened();
    }
    void suspend(const std::string& id) override {
        xgPreviewStop();
        const Viewer* v = findViewer(id);
        if (v->suspended != nullptr) v->suspended();
        st.viewer = nullptr;
    }
    void resume(const std::string& id) override {
        st.viewer = findViewer(id);
        logEvent("viewer: %s (back to it)", id.c_str());
        resetViewerNav();
        if (st.viewer->resumed != nullptr) st.viewer->resumed();
    }
    void close(const std::string& id) override {
        const Viewer* v = findViewer(id);
        if (v->closed) v->closed();
        if (st.viewer == v) st.viewer = nullptr;
        xgPreviewStop();
        resetViewerNav();
    }
    bool command(const ViewerCommand& cmd) override {
        return viewerCommand(st.viewer, cmd.name.c_str(), cmd.argument.c_str());
    }
    void failed(const std::string& message) override { error("%s", message.c_str()); }
};
ShellNavigationHost navigationHost;

void closeBookmarkPage() {
    st.homeBookmark.clear();
    st.bookmarkEdit.close();
}

void closeViewer() {
    st.navigation.clear(navigationHost);
    menu::opt::clearSubmenu(menu::EXTRAS);
    st.homeHelp = {};
    st.homeFocus = true;
}

// The home's category of this name (a group's, or the bookmarks') is the one open.
bool categoryOpen(const char* group) {
    const char* open = menu::opt::submenuTitle(menu::EXTRAS);
    return open != nullptr && !strcmp(open, tr(group));
}

// Back on the home screen from a viewer: in the category it was opened from (the arena's modes use
// the section's submenu as their own meanwhile), the cursor on its row; from a group that is its
// page (homeGroupPage), in the list of groups, on that group's.
void closeToHome() {
    closeViewer();
    if (st.homeCategory.empty()) return;
    menu::opt::openCategory(menu::EXTRAS, st.homeCategory.c_str());
    if (categoryOpen(homeGroupName(HomeGroup::Minigames))) menu::opt::popSubmenu(menu::EXTRAS);
    // The home's own focus (drawHome) puts the cursor there: the screen's reset to its first item
    // (resetViewerNav) would win over it.
    st.navReset = false;
}

// As for Back from Minigames. Search may have opened the question
// directly, without a previous cursor position in this window.
void focusDebugMenu() {
    menu::opt::openCategory(menu::EXTRAS, homeGroupName(HomeGroup::DebugMenu));
    menu::opt::popSubmenu(menu::EXTRAS);
    st.homeFocus = true;
    st.navReset = false;
}

// A home action, also reachable by Search. Only F1 over a game needs a confirmation and a reset.
void startDebugMenu() {
    const bool running = st.fromMenu && menu::lookAvailable();
    if (!acceptSetupStart()) return;
    if (!portRequestDebugMenu()) {
        if (portStartWaiting()) error(PORT_START_WAITING);
        return;
    }
    if (running) portRequestSoftReset();
    leaveIntoGame();
}

bool openViewer(const char* id) {
    if (!strcmp(id, "bookmarks")) {
        closeViewer();
        closeBookmarkPage();
        st.homeCategory.clear();
        st.homeReturn.clear();
        menu::opt::openCategory(menu::EXTRAS, bookmarksGroup);
        return false;
    }
    if (!strcmp(id, "debug-menu")) {
        if (netplayBusy()) error("Not in an online session's window.");
        else if (portStartWaiting()) error(PORT_START_WAITING);
        else if (!cdSwapPath(0)) error("No disc image.");
        else if (stateKept()) error("Return to your game before starting another extra mode.");
        else if (stateBusy()) error("Please wait for the current save, load or mode change.");
        else if (st.fromMenu && menu::lookAvailable()) st.debugAsk = true;
        else startDebugMenu();
        return false; // no viewer to return to
    }
    if (strcmp(id, "online-play") == 0) id = "versus-battle"; // older script and startup entries
    ViewerTarget destination{id, {}};
    for (const auto& link : searchLinks()) {
        if (link.id == id) {
            destination = link.target;
            break;
        }
    }
    ViewerTarget target = visualTarget(destination);
    for (const Viewer* v : registry()) {
        if (v->id == target.viewer) {
            if (v->gameOnly && !st.fromMenu) {
                error("Open this mode from the F1 menu.");
                return false;
            }
            closeViewer();
            // Not from the home's rows (a script, XG_EXTRAS_OPEN): it closes to the home's list.
            st.homeCategory.clear();
            st.homeReturn.clear();
            closeBookmarkPage();
            navigationHost.open(target.viewer);
            st.navigation.root(target.viewer);
            for (const auto& command : target.commands) navigationHost.command(command);
            if (destination.viewer == "gallery") visualSetDirect(true);
            return true;
        }
    }
    for (const Planned& p : planned) {
        if (strcmp(p.id, id) == 0) {
            status("%s: coming in a later phase", p.name);
            return false;
        }
    }
    error("No viewer '%s'", id);
    return false;
}

Bookmarks& bookmarks(bool indexing = false) {
    if (!st.bookmarks) {
        const char* path = settingsPath();
        st.bookmarks.reset(new Bookmarks(path ? std::string(path) + ".bookmarks" : ""));
        st.bookmarks->load(st.bookmarkLoadError);
    }
    // Report a bad file in Extras, never while F1 builds its search index.
    if (!indexing && !st.bookmarkLoadError.empty()) {
        error("%s", st.bookmarkLoadError.c_str());
        st.bookmarkLoadError.clear();
    }
    return *st.bookmarks;
}

bool sourceAvailable(const Bookmark& b, const std::string& path) {
    const char* why = nullptr; XgDisc* d = xgDiscOpen(path.c_str(), &why);
    if (!d) { error("Bookmark source unavailable. Use Home > Locate image: %s (%s)", path.c_str(), why); return false; }
    bool same = b.disc == xgDiscNumber(d) && b.region == xgDiscRegion(d) && b.boot == xgDiscBootName(d) &&
                b.fingerprint == xgDiscFingerprint(d);
    xgDiscClose(d);
    if (!same) error("Bookmark source identity differs: choose the original disc image.");
    return same;
}

void queueBookmark(size_t index) {
    const auto& items = bookmarks().items();
    if (index >= items.size()) { error("No such bookmark"); return; }
    st.bookmarkTarget = items[index]; st.bookmarkOpen = true;
}

void dispatchBookmark() {
    if (!st.bookmarkOpen) return;
    st.bookmarkOpen = false;
    const bool fromPage = st.bookmarkFromPage;
    st.bookmarkFromPage = false;
    Bookmark b = st.bookmarkTarget;
    if (!validBookmark(b) || !findViewer(visualTarget(b.target).viewer)) { error("Invalid bookmark target"); return; }
    if (!sourceAvailable(b, b.image)) return; // Keep the complete current navigation chain on failure.
    // Root replacement closes all suspended instances before opening a same
    // viewer or the Models/Animations alias, outside any viewer callback.
    ViewerTarget target = visualTarget(b.target);
    openViewer(target.viewer.c_str());
    if (fromPage) { // (Back returns to its page)
        st.homeCategory = bookmarksGroup;
        st.homeBookmark = st.homeReturn = b.key();
    }
    for (const auto& c : target.commands) {
        if (!navigationHost.command(c)) {
            closeToHome(); error("Cannot restore %s: %s %s", b.label.c_str(), c.name.c_str(), c.argument.c_str()); return;
        }
    }
    status("Opened bookmark: %s", b.label.c_str());
}

void saveBookmark() {
    if (!st.bookmarkSave) return;
    st.bookmarkSave = false;
    Bookmark b;
    if (!st.viewer || !st.viewer->bookmark || !st.viewer->bookmark(b)) { error("Select an asset to bookmark"); return; }
    if (!st.bookmarkLabel.empty()) b.label = st.bookmarkLabel;
    else for (const auto& old : bookmarks().items()) if (old.key() == b.key()) { b.label = old.label; break; }
    size_t index = 0; std::string why;
    if (!bookmarks().put(b, index, why)) { error("%s", why.c_str()); return; }
    View* view = st.viewer->picture ? st.viewer->picture() : nullptr;
    std::vector<uint32_t> pixels;
    bool captured = st.viewer->thumbnail ? st.viewer->thumbnail(pixels) : view && view->thumbnail(pixels);
    if (captured && !bookmarks().picture(index, pixels, why)) {
        error("Bookmark saved; preview unavailable: %s", why.c_str()); return;
    }
    st.pictureKey.clear(); status("Saved bookmark %zu: %s", index, b.label.c_str());
}

void bookmarkScript(const char* arg) {
    char action[16] = "", value[240] = ""; sscanf(arg, "%15s %239[^\r\n]", action, value);
    std::string why;
    if (!strcmp(action, "add")) { st.bookmarkLabel = value; st.bookmarkSave = true; }
    else if (!strcmp(action, "open")) queueBookmark((size_t)strtoul(value, nullptr, 10));
    else if (!strcmp(action, "delete")) {
        if (!bookmarks().erase((size_t)strtoul(value, nullptr, 10), why)) error("%s", why.c_str());
        st.pictureKey.clear();
    } else if (!strcmp(action, "rename") || !strcmp(action, "locate")) {
        char* end = nullptr; size_t index = (size_t)strtoul(value, &end, 10);
        while (*end == ' ') ++end;
        if (!strcmp(action, "rename")) {
            if (!bookmarks().rename(index, end, why)) error("%s", why.c_str());
        } else if (index < bookmarks().items().size() && sourceAvailable(bookmarks().items()[index], end)) {
            if (!bookmarks().relocate(index, end, why)) error("%s", why.c_str());
        }
    } else if (!strcmp(action, "list")) {
        for (size_t i = 0; i < bookmarks().items().size(); ++i) {
            const Bookmark& b = bookmarks().items()[i];
            fprintf(stderr, "extras: bookmark %zu: %s | %s | %s disc %d | %s | %s\n", i, b.label.c_str(),
                    b.target.viewer.c_str(), b.region.c_str(), b.disc, b.key().c_str(), b.image.c_str());
        }
    } else error("Unknown bookmark command: %s", action);
}

void viewerBack() {
    if (st.quickTreasure) {
        leaveIntoGame();
        return;
    }
    if (st.navigation.pending()) return;
    if (st.viewer == nullptr) {
        if (!st.homeBookmark.empty()) {
            // A bookmark's page: back to the Bookmarks category's list, on its row.
            st.homeReturn = st.homeBookmark;
            closeBookmarkPage();
            st.homeHelp = {};
            st.homeFocus = true;
        } else if (menu::opt::popSubmenu(menu::EXTRAS)) {
            st.homeHelp = {};
            st.homeFocus = true;
        } else {
            st.leaving = true;
        }
        return;
    }
    if (st.viewer->back != nullptr && st.viewer->back()) return;
    if (!st.navigation.back()) closeToHome();
}

// ---- XG_EXTRAS_SCRIPT -------------------------------------------------------------------------

void loadScript() {
    st.scriptLoaded = true;
    const char* path = envText("XG_EXTRAS_SCRIPT");
    if (path == nullptr) {
        return;
    }
    st.scripted = true; // the viewers start Stock: scripted pictures stay as they were (do look)
    FILE* f = fopen(path, "r");
    if (f == nullptr) {
        fprintf(stderr, "extras: cannot open XG_EXTRAS_SCRIPT %s\n", path);
        return;
    }
    char line[512];
    while (fgets(line, sizeof(line), f) != nullptr) {
        Step s = {};
        char when[24];
        int n = sscanf(line, "%23s %15s %255[^\r\n]", when, s.cmd, s.arg);
        if (n < 2 || when[0] == '#') {
            continue;
        }
        s.at = strtoul(when, nullptr, 10);
        st.steps.push_back(s);
    }
    fclose(f);
    fprintf(stderr, "extras: %d scripted steps from %s\n", (int)st.steps.size(), path);
}

void pushKey(SDL_Scancode code, bool down) {
    SDL_Event e = {};
    e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    e.key.timestamp = SDL_GetTicksNS();
    e.key.windowID = presentWindow() != nullptr ? SDL_GetWindowID(presentWindow()) : 0;
    e.key.scancode = code;
    e.key.key = SDL_GetKeyFromScancode(code, SDL_KMOD_NONE, false);
    e.key.down = down;
    SDL_PushEvent(&e);
}

void pushMouse(SDL_EventType type, float x, float y, float wheel) {
    SDL_Event e = {};
    e.type = type;
    Uint32 window = presentWindow() != nullptr ? SDL_GetWindowID(presentWindow()) : 0;
    if (type == SDL_EVENT_MOUSE_MOTION) {
        e.motion.timestamp = SDL_GetTicksNS();
        e.motion.windowID = window;
        e.motion.which = uiPointer::scriptId;
        e.motion.x = x;
        e.motion.y = y;
    } else if (type == SDL_EVENT_MOUSE_WHEEL) {
        e.wheel.timestamp = SDL_GetTicksNS();
        e.wheel.windowID = window;
        e.wheel.which = uiPointer::scriptId;
        e.wheel.y = wheel;
        e.wheel.mouse_x = x;
        e.wheel.mouse_y = y;
    } else {
        e.button.timestamp = SDL_GetTicksNS();
        e.button.windowID = window;
        e.button.which = uiPointer::scriptId;
        e.button.button = SDL_BUTTON_LEFT;
        e.button.down = type == SDL_EVENT_MOUSE_BUTTON_DOWN;
        e.button.clicks = 1;
        e.button.x = x;
        e.button.y = y;
    }
    SDL_PushEvent(&e);
}

ImGuiKey padKey(const char* name) {
    static const struct {
        const char* name;
        ImGuiKey key;
    } keys[] = {{"up", ImGuiKey_GamepadDpadUp},     {"down", ImGuiKey_GamepadDpadDown},
                {"left", ImGuiKey_GamepadDpadLeft}, {"right", ImGuiKey_GamepadDpadRight},
                {"a", ImGuiKey_GamepadFaceDown},    {"b", ImGuiKey_GamepadFaceRight},
                {"x", ImGuiKey_GamepadFaceLeft},    {"y", ImGuiKey_GamepadFaceUp},
                {"l1", ImGuiKey_GamepadL1},         {"r1", ImGuiKey_GamepadR1},
                {"l2", ImGuiKey_GamepadL2},         {"r2", ImGuiKey_GamepadR2},
                {"r3", ImGuiKey_GamepadR3},
                {"start", ImGuiKey_GamepadStart},   {"back", ImGuiKey_GamepadBack}};
    for (const auto& k : keys) {
        if (SDL_strcasecmp(name, k.name) == 0) {
            return k.key;
        }
    }
    return ImGuiKey_None;
}

void runStep(Step& s) {
    s.done = true;
    float x = 0, y = 0;
    if (strcmp(s.cmd, "key") == 0) {
        SDL_Scancode code = SDL_GetScancodeFromName(s.arg);
        if (code == SDL_SCANCODE_UNKNOWN) {
            fprintf(stderr, "extras: script: unknown key '%s'\n", s.arg);
            return;
        }
        pushKey(code, true);
        st.releases.push_back({s.at + 2, 0, (int)code});
    } else if (strcmp(s.cmd, "text") == 0) {
        SDL_Event e = {};
        e.type = SDL_EVENT_TEXT_INPUT;
        e.text.timestamp = SDL_GetTicksNS();
        e.text.windowID = presentWindow() != nullptr ? SDL_GetWindowID(presentWindow()) : 0;
        e.text.text = s.arg;
        SDL_PushEvent(&e);
    } else if (strcmp(s.cmd, "pad") == 0) {
        ImGuiKey key = padKey(s.arg);
        if (key == ImGuiKey_None) {
            fprintf(stderr, "extras: script: pad '%s'?\n", s.arg);
            return;
        }
        ImGui::GetIO().AddKeyEvent(key, true);
        st.releases.push_back({s.at + 2, 1, (int)key});
    } else if (strcmp(s.cmd, "stick") == 0) {
        st.scriptStick = true;
        sscanf(s.arg, "%f %f", &st.scriptStickX, &st.scriptStickY);
    } else if (strcmp(s.cmd, "nav") == 0) {
        auto& g = *ImGui::GetCurrentContext();
        fprintf(stderr, "extras: nav %s: %08x %s scroll %.0f %.0f\n", s.arg, g.NavId,
                g.NavWindow ? g.NavWindow->Name : "none", g.NavWindow ? g.NavWindow->Scroll.x : 0,
                g.NavWindow ? g.NavWindow->Scroll.y : 0);
    } else if (strcmp(s.cmd, "mouse") == 0 || strcmp(s.cmd, "click") == 0) {
        sscanf(s.arg, "%f %f", &x, &y);
        pushMouse(SDL_EVENT_MOUSE_MOTION, x, y, 0);
        if (s.cmd[0] == 'c') {
            pushMouse(SDL_EVENT_MOUSE_BUTTON_DOWN, x, y, 0);
            st.releases.push_back({s.at + 2, 2, 0});
        }
    } else if (strcmp(s.cmd, "rclick") == 0) {
        sscanf(s.arg, "%f %f", &x, &y);
        pushMouse(SDL_EVENT_MOUSE_MOTION, x, y, 0);
        for (int down = 1; down >= 0; down--) { // (ImGui takes the release a frame after the press)
            SDL_Event e = {};
            e.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
            e.button.timestamp = SDL_GetTicksNS();
            e.button.windowID = presentWindow() != nullptr ? SDL_GetWindowID(presentWindow()) : 0;
            e.button.which = uiPointer::scriptId;
            e.button.button = SDL_BUTTON_RIGHT;
            e.button.down = down != 0;
            e.button.clicks = 1;
            e.button.x = x;
            e.button.y = y;
            SDL_PushEvent(&e);
        }
    } else if (strcmp(s.cmd, "wheel") == 0) {
        ImVec2 m = ImGui::GetIO().MousePos;
        pushMouse(SDL_EVENT_MOUSE_WHEEL, m.x / st.pixelsPerUnit, m.y / st.pixelsPerUnit, (float)atof(s.arg));
    } else if (strcmp(s.cmd, "open") == 0) {
        openViewer(s.arg);
    } else if (strcmp(s.cmd, "home") == 0) {
        closeToHome();
    } else if (strcmp(s.cmd, "bookmark") == 0) {
        bookmarkScript(s.arg);
    } else if (strcmp(s.cmd, "back") == 0) {
        viewerBack();
    } else if (strcmp(s.cmd, "return") == 0) {
        returnToSource();
    } else if (strcmp(s.cmd, "do") == 0) {
        char cmd[64] = "", arg[192] = "";
        sscanf(s.arg, "%63s %191[^\r\n]", cmd, arg);
        if (strcmp(cmd, "look") == 0 && st.viewer != nullptr) {
            // do look stock|enhanced|compare|settings: the open viewer's look (viewer.h);
            // settings: the first view an unscripted run gets (from the player's settings)
            static const char* const names[] = {"stock", "enhanced", "compare", "settings"};
            int l = -2;
            for (int i = 0; i < 4; i++) if (strcmp(arg, names[i]) == 0) l = i == 3 ? LOOK_SETTINGS : i;
            if (l == -2) fprintf(stderr, "extras: script: look %s: stock, enhanced, compare or settings\n", arg);
            else {
                setLook(l);
                logEvent("look: %s %s", lookKey().c_str(), arg);
            }
        } else if (!viewerCommand(st.viewer, cmd, arg)) {
            fprintf(stderr, "extras: script: '%s %s' not taken (%s)\n", cmd, arg,
                    st.viewer != nullptr ? st.viewer->id : "home");
        }
    } else if (strcmp(s.cmd, "shot") == 0) {
        snprintf(st.shotName, sizeof(st.shotName), "%s", s.arg);
        st.shot = st.shotName;
    } else if (strcmp(s.cmd, "leave") == 0) {
        st.leaving = true;
    } else {
        fprintf(stderr, "extras: script: unknown command '%s'\n", s.cmd);
    }
}

void runScript() {
    for (size_t i = 0; i < st.releases.size();) {
        Release r = st.releases[i];
        if (r.at > st.frames) {
            i++;
            continue;
        }
        if (r.kind == 0) {
            pushKey((SDL_Scancode)r.code, false);
        } else if (r.kind == 1) {
            ImGui::GetIO().AddKeyEvent((ImGuiKey)r.code, false);
        } else {
            ImVec2 m = ImGui::GetIO().MousePos;
            pushMouse(SDL_EVENT_MOUSE_BUTTON_UP, m.x / st.pixelsPerUnit, m.y / st.pixelsPerUnit, 0);
        }
        st.releases.erase(st.releases.begin() + (long)i);
    }
    for (Step& s : st.steps) {
        if (!s.done && s.at <= st.frames) {
            runStep(s);
        }
    }
}

// ---- the game's buttons -------------------------------------------------------------------------

// As in the settings menu (port/src/ui/menu.cpp): the PS1 buttons through
// the player's key and gamepad bindings (pad.h): the D-pad moves, the game's
// confirm button chooses and its cancel button goes back (US Cross and
// Circle, JP Circle and Cross), L1 and R1 page, Start leaves. ImGui sees them
// as its gamepad keys (the SDL backend's own gamepad reading is off: it would
// take buttons by place, not by binding). Enter, Esc and the arrows keep
// their keyboard meanings.
struct NavButton {
    const char* button; // pad.h's name
    ImGuiKey key;
    SDL_Scancode except = SDL_SCANCODE_UNKNOWN;
};
#define BUTTON_CHOOSE padConfirmButton()
#define BUTTON_BACK padCancelButton()
const NavButton navButtons[] = {
    {"up", ImGuiKey_GamepadDpadUp},       {"down", ImGuiKey_GamepadDpadDown},       {"left", ImGuiKey_GamepadDpadLeft},
    {"right", ImGuiKey_GamepadDpadRight}, {"confirm", ImGuiKey_GamepadFaceDown}, {"cancel", ImGuiKey_GamepadFaceRight},
    {"l1", ImGuiKey_GamepadL1},           {"r1", ImGuiKey_GamepadR1},               {"l2", ImGuiKey_GamepadL2},
    {"r2", ImGuiKey_GamepadR2},           {"start", ImGuiKey_GamepadStart},
    {"select", ImGuiKey_GamepadBack, SDL_SCANCODE_RSHIFT},
    {"square", ImGuiKey_GamepadFaceLeft}, {"triangle", ImGuiKey_GamepadFaceUp}, {"r3", ImGuiKey_GamepadR3},
};
#define NAV_BUTTONS (int)IM_COUNTOF(navButtons)

bool keyHeld[SDL_SCANCODE_COUNT];
bool navDown[NAV_BUTTONS];

int padButtonIndex(const char* name) {
    if (!strcmp(name, "confirm")) name = padConfirmButton();
    if (!strcmp(name, "cancel")) name = padCancelButton();
    for (int i = 0; i < PAD_BUTTONS; i++) {
        if (strcmp(padButtonName(i), name) == 0) {
            return i;
        }
    }
    return -1;
}

// Keys ImGui reads itself as keyboard keys: never a game button too.
bool keyboardOwn(SDL_Scancode k) {
    switch (k) {
    case SDL_SCANCODE_UP: case SDL_SCANCODE_DOWN: case SDL_SCANCODE_LEFT: case SDL_SCANCODE_RIGHT:
    case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: case SDL_SCANCODE_ESCAPE: case SDL_SCANCODE_TAB:
    case SDL_SCANCODE_SPACE: case SDL_SCANCODE_H: case SDL_SCANCODE_BACKSPACE: case SDL_SCANCODE_DELETE: case SDL_SCANCODE_HOME:
    case SDL_SCANCODE_END: case SDL_SCANCODE_PAGEUP: case SDL_SCANCODE_PAGEDOWN:
        return true;
    default:
        return false;
    }
}

bool buttonHeld(int b, bool typing, const PadMenuInput& input, SDL_Scancode except = SDL_SCANCODE_UNKNOWN) {
    if (b < 0) {
        return false;
    }
    if (touchButtonHeld(padButtonName(b))) {
        return true;
    }
    for (int slot = 0; slot < PAD_KEYS && !typing; slot++) {
        SDL_Scancode k = ::padKey(b, slot);
        if (k != except && k != SDL_SCANCODE_UNKNOWN && !keyboardOwn(k) && keyHeld[k]) {
            return true;
        }
    }
    return input.down[b];
}

// Each frame: the buttons' changes to ImGui and the right stick (the active
// viewer decides whether it rotates or pans). quiet: what is held counts as known (just opened).
void feedButtons(bool quiet) {
    ImGuiIO& io = ImGui::GetIO();
    io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
    // A newly active field requests text before NewFrame publishes WantTextInput.
    const bool typing = io.WantTextInput || GImGui->WantTextInputNextFrame == 1;
    // A key held past the edit must wait for a fresh press to become a button.
    if (typing) std::fill_n(keyHeld, SDL_SCANCODE_COUNT, false);
    const PadMenuInput input = padMenuInput(false);
    if (st.quickTreasure) {
        // Use the same controller and mapped PS1 buttons as in the field.
        // Cross can be either confirm or cancel. Never send the closing
        // press to the row underneath it, even with Japanese controls.
        const SDL_JoystickID device = padProfileDevice(0);
        const bool cross = padGamepadHeld(device, padButtonIndex("cross"));
        if (!quiet && !st.treasureCrossDown && cross && padGamepadHeld(device, padButtonIndex("select"))) {
            sound(3);
            leaveIntoGame();
            quiet = true;
        }
        st.treasureCrossDown = cross;
    }
    float tx = 0.0f, ty = 0.0f;
    int recentre = 0;
    if (!st.scriptStick) touchCamera(&tx, &ty, &recentre);
    for (int i = 0; i < NAV_BUTTONS; i++) {
        bool down = buttonHeld(padButtonIndex(navButtons[i].button), typing, input, navButtons[i].except);
        if (navButtons[i].key == ImGuiKey_GamepadR3 && recentre != 0) down = true;
        menu::feedNavButton(io, navButtons[i].key, down, navDown[i], quiet, false);
    }
    float sx = input.rightX, sy = input.rightY;
    if (st.scriptStick) {
        sx = st.scriptStickX;
        sy = st.scriptStickY;
    } else if (tx * tx + ty * ty > sx * sx + sy * sy) {
        sx = tx;
        sy = ty;
    }
    sx = fabsf(sx) < 0.25f ? 0.0f : sx;
    sy = fabsf(sy) < 0.25f ? 0.0f : sy;
    io.AddKeyAnalogEvent(ImGuiKey_GamepadRStickLeft, sx < 0, sx < 0 ? -sx : 0.0f);
    io.AddKeyAnalogEvent(ImGuiKey_GamepadRStickRight, sx > 0, sx > 0 ? sx : 0.0f);
    io.AddKeyAnalogEvent(ImGuiKey_GamepadRStickUp, sy < 0, sy < 0 ? -sy : 0.0f);
    io.AddKeyAnalogEvent(ImGuiKey_GamepadRStickDown, sy > 0, sy > 0 ? sy : 0.0f);
}

void openButtons(const bool* keys, int count) {
    for (int i = 0; i < count && i < SDL_SCANCODE_COUNT; i++) {
        keyHeld[i] = keys[i];
    }
    feedButtons(true); // what opened the extras is no press in them
}

// ---- touch scrolling ----------------------------------------------------------------------------

bool touchKeepsDrag() {
    ImGuiContext* g = GImGui;
    if (g == nullptr || g->ActiveId == 0) return false;
    if (g->ActiveId == st.touchDragId || g->ActiveId == st.touchScrollbarId) return true;
    const ImGuiID descId = menu::descScrollActiveId();
    return descId != 0 && g->ActiveId == descId;
}

void cancelExtrasTouch() {
    if (!st.touch.window) return;
    SDL_Event up{};
    up.type = SDL_EVENT_MOUSE_BUTTON_UP;
    up.button.windowID = st.touch.window;
    up.button.which = SDL_TOUCH_MOUSEID;
    up.button.button = SDL_BUTTON_LEFT;
    ImGui_ImplSDL3_ProcessEvent(&up);
    st.touch = {};
    ImGuiContext& g = *GImGui;
    for (int i = g.InputEventsQueue.Size - 1; i >= 0; --i) {
        ImGuiInputEvent& e = g.InputEventsQueue[i];
        if (e.Type == ImGuiInputEventType_MouseButton && e.MouseButton.MouseSource == ImGuiMouseSource_TouchScreen &&
            e.MouseButton.Button == ImGuiMouseButton_Left && e.MouseButton.Down) {
            g.InputEventsQueue.erase(&e);
            return;
        }
    }
    if (g.ActiveIdSource == ImGuiInputSource_Mouse && g.IO.MouseDown[ImGuiMouseButton_Left]) ImGui::ClearActiveID();
}

bool stripQueuedTouchWheel() {
    auto& queue = GImGui->InputEventsQueue;
    for (int i = 0; i < queue.Size;) {
        ImGuiInputEvent& e = queue[i];
        if (e.Type == ImGuiInputEventType_MouseButton && e.MouseButton.Button == ImGuiMouseButton_Left) return false;
        if (e.Type == ImGuiInputEventType_MouseWheel && e.MouseWheel.MouseSource == ImGuiMouseSource_TouchScreen)
            queue.erase(&e);
        else
            ++i;
    }
    return true;
}

void captureScrollbarTouch() {
    if (!ImGui::IsItemActivated() || ImGui::GetIO().MouseSource != ImGuiMouseSource_TouchScreen) return;
    if (stripQueuedTouchWheel()) st.touch.scrollbar = true;
}

void cancelScrollClick() {
    ImGuiContext& g = *GImGui;
    if (g.IO.MouseSource != ImGuiMouseSource_TouchScreen || g.IO.MouseWheel == 0 ||
        g.ActiveIdMouseButton != ImGuiMouseButton_Left || !g.ActiveIdWindow) return;
    const ImVec2 drag = ImGui::GetMouseDragDelta(ImGuiMouseButton_Left);
    if (fabsf(drag.y) >= g.IO.MouseDragThreshold && fabsf(drag.y) > fabsf(drag.x) && !touchKeepsDrag())
        ImGui::ClearActiveID();
}

void releaseButtons() {
    for (int i = 0; i < NAV_BUTTONS; i++) {
        if (navDown[i]) {
            ImGui::GetIO().AddKeyEvent(navButtons[i].key, false);
            navDown[i] = false;
        }
    }
}

// ---- input --------------------------------------------------------------------------------------

bool gamepadHeld() {
    int count = 0;
    SDL_JoystickID* ids = padMenuGamepads(&count);
    bool held = false;
    for (int i = 0; i < count && !held; i++) {
        SDL_Gamepad* pad = SDL_GetGamepadFromID(ids[i]);
        for (int b = 0; pad != nullptr && b < SDL_GAMEPAD_BUTTON_COUNT && !held; b++) {
            held = SDL_GetGamepadButton(pad, (SDL_GamepadButton)b);
        }
    }
    SDL_free(ids);
    return held;
}

} // namespace
} // namespace extras
// port/src/ui/diagnostics.cpp (weak: the extras build without it): the A/B key's binding.
extern "C" int diagnosticsReplacementsKey(int scancode, int mod) __attribute__((weak));
namespace extras {
namespace {

bool popupOpen();
bool canAskMouse() {
    return st.fromMenu && !st.leaving && !st.mouseAsk && !st.mouseAskOpen && !pickerOpen() && !popupOpen() &&
           !st.mouseEnabled && settingsGet("menu_mouse") == nullptr;
}

void pump() {
    SDL_Event e;
    while (padPollEvent(&e)) { // (opened from the menu, this runs on the game's stack: pad.h)
#ifndef __ANDROID__
        if (secondWindowEvent(&e)) continue;
#endif
        if (padDeviceEvent(&e)) continue;
        touchInputSeen(&e);
        menu::noteInput(&e, st.mouseEnabled || st.mouseAskOpen);
        if (e.type == SDL_EVENT_WILL_ENTER_BACKGROUND || e.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
            cancelExtrasTouch();
            touchCancelAll();
        }
        if (touchMenuEvent(&e)) continue;
        switch (e.type) {
        case SDL_EVENT_LOCALE_CHANGED:
            l10nLocaleChanged();
            break;
        case SDL_EVENT_QUIT:
            st.leaving = true;
            st.quitAfter = st.fromMenu; // with --extras, leaving is quitting
            break;
        case SDL_EVENT_KEY_UP:
            keyHeld[e.key.scancode] = false;
            if (e.key.scancode == SDL_SCANCODE_AC_BACK) ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
            else ImGui_ImplSDL3_ProcessEvent(&e);
            break;
        case SDL_EVENT_KEY_DOWN:
            if (!e.key.repeat) keyHeld[e.key.scancode] = true;
            if (e.key.scancode == SDL_SCANCODE_F1) {
                st.leaving |= !e.key.repeat;
                break;
            }
            if (e.key.scancode == SDL_SCANCODE_AC_BACK) {
                ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
                break;
            }
            // The replacements' A/B key (F12, replacements_ab_key): the open viewer's Stock /
            // Enhanced (viewer.h), while it offers one; the game's own A/B is not touched.
            if (!e.key.repeat && diagnosticsReplacementsKey != nullptr &&
                diagnosticsReplacementsKey((int)e.key.scancode, (int)e.key.mod)) {
                st.lookToggle = true;
                break;
            }
            if (e.key.scancode == SDL_SCANCODE_F11 ||
                ((e.key.scancode == SDL_SCANCODE_RETURN || e.key.scancode == SDL_SCANCODE_KP_ENTER) &&
                 (e.key.mod & SDL_KMOD_ALT))) {
                if (!e.key.repeat) {
                    presentToggleFullscreen();
                }
                break;
            }
            ImGui_ImplSDL3_ProcessEvent(&e);
            break;
        case SDL_EVENT_MOUSE_MOTION: {
            if (!st.mouseEnabled && !st.mouseAsk && !st.mouseAskOpen && !uiPointer::emulated(e.motion.which)) break;
            SDL_Event m = e; // into window pixels, as ImGui works
            m.motion.x *= st.pixelsPerUnit;
            m.motion.y *= st.pixelsPerUnit;
            ImGui_ImplSDL3_ProcessEvent(&m);
            break;
        }
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
            if (e.button.which == SDL_TOUCH_MOUSEID && e.button.button == SDL_BUTTON_LEFT)
                st.touch = {e.button.windowID, 0, true, false};
            if (!uiPointer::emulated(e.button.which) && canAskMouse()) {
                st.mouseAsk = true;
                ImGui::GetIO().AddMousePosEvent(e.button.x * st.pixelsPerUnit, e.button.y * st.pixelsPerUnit);
                break;
            }
            if (st.mouseEnabled || st.mouseAskOpen || uiPointer::emulated(e.button.which))
                ImGui_ImplSDL3_ProcessEvent(&e);
            break;
        case SDL_EVENT_MOUSE_BUTTON_UP:
            if (st.mouseEnabled || st.mouseAskOpen || uiPointer::emulated(e.button.which))
                ImGui_ImplSDL3_ProcessEvent(&e);
            break;
        case SDL_EVENT_MOUSE_WHEEL:
            if (!uiPointer::emulated(e.wheel.which) && (e.wheel.x != 0.0f || e.wheel.y != 0.0f) && canAskMouse()) {
                st.mouseAsk = true;
                ImGui::GetIO().AddMousePosEvent(e.wheel.mouse_x * st.pixelsPerUnit, e.wheel.mouse_y * st.pixelsPerUnit);
                break;
            }
            if (st.mouseEnabled || st.mouseAskOpen || uiPointer::emulated(e.wheel.which))
                ImGui_ImplSDL3_ProcessEvent(&e);
            break;
        case SDL_EVENT_FINGER_DOWN:
            if (st.touch.awaitingFinger) {
                st.touch.finger = e.tfinger.fingerID;
                st.touch.awaitingFinger = false;
            }
            break;
        case SDL_EVENT_FINGER_MOTION: {
            if ((st.touch.scrollbar && e.tfinger.fingerID == st.touch.finger) || touchKeepsDrag()) break;
            int w = 0, h = 0;
            SDL_Window* win = SDL_GetWindowFromID(e.tfinger.windowID);
            if (win != nullptr && SDL_GetWindowSizeInPixels(win, &w, &h) && h > 0) {
                ImGuiIO& io = ImGui::GetIO();
                io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
                io.AddMouseWheelEvent(0, e.tfinger.dy * h / (40.0f * unit()));
            }
            break;
        }
        case SDL_EVENT_FINGER_UP:
        case SDL_EVENT_FINGER_CANCELED:
            if (e.tfinger.fingerID == st.touch.finger) {
                if (e.type == SDL_EVENT_FINGER_CANCELED) cancelExtrasTouch();
                else st.touch = {};
            }
            break;
        case SDL_EVENT_GAMEPAD_ADDED:
        case SDL_EVENT_GAMEPAD_REMOVED:
            ImGui_ImplSDL3_ProcessEvent(&e);
            break;
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
            if (e.gbutton.button == SDL_GAMEPAD_BUTTON_GUIDE) {
                st.leaving = true;
                break;
            }
            ImGui_ImplSDL3_ProcessEvent(&e);
            break;
        default:
            if (e.type >= SDL_EVENT_WINDOW_FIRST && e.type <= SDL_EVENT_WINDOW_LAST) {
                presentWindowEvent(&e);
            }
            ImGui_ImplSDL3_ProcessEvent(&e);
            break;
        }
    }
#ifndef __ANDROID__
    if (st.fromMenu) secondScreenAfterEvents();
#endif
}

// ---- look ---------------------------------------------------------------------------------------

// Window pixels per game pixel, following Menu size and Font size (skin.h menuUnitFor).
void updateScale(SDL_Window* window) {
    int pw = 0, ph = 0, lw = 0, lh = 0;
    SDL_GetWindowSizeInPixels(window, &pw, &ph);
    SDL_GetWindowSize(window, &lw, &lh);
    st.pixelsPerUnit = lw > 0 ? (float)pw / (float)lw : 1.0f;
    float s = skin::menuUnitFor(pw, ph);
    int fs = skin::fontScalePercent();
    if (s != st.unit || skin::unit() != s || fs != st.fontScale) {
        st.unit = s;
        st.fontScale = fs;
        skin::setUnit(s);
    }
    // Native lists show their cursor, not a coloured row or focus rectangle.
    ImGuiStyle& style = ImGui::GetStyle();
    style.Colors[ImGuiCol_Header] = ImVec4(0, 0, 0, 0);
    style.Colors[ImGuiCol_HeaderHovered] = ImVec4(0, 0, 0, 0);
    style.Colors[ImGuiCol_HeaderActive] = ImVec4(0, 0, 0, 0);
    style.Colors[ImGuiCol_Button] = ImVec4(0, 0, 0, 0);
    style.Colors[ImGuiCol_PopupBg] = ImVec4(.204f, .204f, .204f, 1);
    style.Colors[ImGuiCol_CheckboxSelectedBg] = style.Colors[ImGuiCol_FrameBgActive];
    style.Colors[ImGuiCol_Tab] = style.Colors[ImGuiCol_TabSelected] =
        style.Colors[ImGuiCol_TabDimmed] = style.Colors[ImGuiCol_TabDimmedSelected] = ImVec4(0, 0, 0, 0);
    style.Colors[ImGuiCol_TabHovered] = style.Colors[ImGuiCol_FrameBgHovered];
    style.Colors[ImGuiCol_TabSelectedOverline] = style.Colors[ImGuiCol_TabDimmedSelectedOverline] =
        style.Colors[ImGuiCol_SliderGrab];
    style.ScrollbarSize = 0; // endPane draws the native track on the frame's left edge
}

// The SDL backend keeps a copy for focus changes. Give it window coordinates.
void setImeData(ImGuiContext* ctx, ImGuiViewport* viewport, ImGuiPlatformImeData* data) {
    ImGuiPlatformImeData d = *data;
    const float scale = st.pixelsPerUnit > 0 ? st.pixelsPerUnit : 1.0f;
    d.InputPos.x /= scale;
    d.InputPos.y /= scale;
    d.InputLineHeight /= scale;
    st.imePixelsPerUnit = st.pixelsPerUnit;
    st.sdlSetImeData(ctx, viewport, &d);
}

void installIme() {
    auto& callback = st.ctx->PlatformIO.Platform_SetImeDataFn;
    st.sdlSetImeData = callback;
    callback = setImeData;
}

void restoreIme() {
    // Release the backend's input window, even if the same field reopens.
    st.ctx->PlatformIO.Platform_SetImeDataFn = st.sdlSetImeData;
    st.ctx->PlatformImeData = {};
    st.sdlSetImeData(st.ctx, ImGui::GetMainViewport(), &st.ctx->PlatformImeData);
    st.sdlSetImeData = nullptr;
}

bool begin() {
    if (st.ready) {
        installIme();
        return true;
    }
    if (presentWindow() == nullptr || !st.haveDevice) {
        fprintf(stderr, "extras: no window or no Vulkan device\n");
        return false;
    }
    ImGuiContext* prev = ImGui::GetCurrentContext();
    // The menu's atlas (its font and the skin's pictures) when it exists.
    ImFontAtlas* shared = prev != nullptr ? ImGui::GetIO().Fonts : nullptr;
    st.ctx = ImGui::CreateContext(shared);
    ImGui::SetCurrentContext(st.ctx);
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    skin::init(); // with a shared atlas the menu did it already (it then returns at once)
    ImGui_ImplSDL3_InitForVulkan(presentWindow());
    installIme();
    ImGui_ImplSDL3_SetGamepadMode(ImGui_ImplSDL3_GamepadMode_Manual, nullptr, 0); // feedButtons reads them
    ImGui_ImplVulkan_LoadFunctions(VK_API_VERSION_1_3, loadVk, &st.dev);
    ImGui_ImplVulkan_InitInfo info = {};
    info.ApiVersion = VK_API_VERSION_1_3;
    info.Instance = (VkInstance)st.dev.instance;
    info.PhysicalDevice = (VkPhysicalDevice)st.dev.physical;
    info.Device = (VkDevice)st.dev.device;
    info.QueueFamily = st.dev.queueFamily;
    info.Queue = (VkQueue)st.dev.queue;
    info.DescriptorPoolSize = 128; // the atlas and every view's picture
    info.MinImageCount = 2;
    info.ImageCount = IMAGE_COUNT;
    info.UseDynamicRendering = true;
    info.CheckVkResultFn = checkVk;
    ImGui_ImplVulkan_Init(&info);
    ImGui::SetCurrentContext(prev);
    st.ready = true;
    return true;
}

// ---- a frame ------------------------------------------------------------------------------------

bool popupOpen() {
    return ImGui::IsPopupOpen((const char*)nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
}

ImVec2 at(ImVec2 o, float x, float y) {
    return ImVec2(o.x + x * st.unit, o.y + y * st.unit);
}

#ifdef XG_UI_SEARCH_TEST
SearchTestExtras testExtras;
#endif

void drawBookmark(size_t index) {
    auto& store = bookmarks();
    const Bookmark b = store.items()[index]; // editing can replace the store's vector
    st.bookmarkEdit.open(b);
    auto& name = st.bookmarkEdit.name;

    menu::opt::row(N_("Open bookmark"));
    if (ImGui::Button(tr("Open"))) {
        queueBookmark(index);
        st.bookmarkFromPage = true;
    }
    menu::hint("%s  %s disc %d", b.target.viewer.c_str(), b.region.c_str(), b.disc);
    menu::hint("%s", b.boot.c_str());

    menu::opt::row(N_("Name"));
    ImGui::SetNextItemWidth(-1);
    ImGui::InputText("##bookmark-name", name, sizeof name);
#ifdef XG_UI_SEARCH_TEST
    testExtras.bookmarkId = ImGui::GetItemID();
    testExtras.bookmarkName = name;
#endif
    std::string why;
    menu::opt::row(N_("Rename"));
    if (ImGui::Button(tr("Apply"))) {
        if (!store.rename(index, name, why)) error("%s", why.c_str());
        else status("Bookmark renamed");
    }

    menu::opt::row(N_("Source"));
    if (ImGui::Button(tr("Locate image..."))) {
        openPicker("bookmark-image", tr("Locate the original disc image"), b.image.c_str(), ".cue;.bin;.chd;.pbp", false);
    }
    menu::hint("Source: %s", b.image.c_str());
    std::string path;
    if (picker("bookmark-image", &path) && sourceAvailable(b, path)) {
        if (!store.relocate(index, path, why)) error("%s", why.c_str());
        else status("Bookmark source updated");
    }

    menu::opt::row(N_("Bookmark"));
    if (ImGui::Button(tr("Delete"))) {
        if (!store.erase(index, why)) error("%s", why.c_str());
        else {
            viewerBack();
            st.pictureKey.clear();
            status("Bookmark deleted");
            return;
        }
    }

    if (st.pictureKey != st.homeBookmark) {
        st.bookmarkPicture.reset();
        st.pictureKey = st.homeBookmark;
        std::vector<uint32_t> pixels;
        if (store.picture(index, pixels)) {
            st.bookmarkPicture.reset(new View);
            st.bookmarkPicture->setPixels(pixels, bookmarkWidth, bookmarkHeight);
        }
    }
    if (st.bookmarkPicture) {
        menu::opt::row(N_("Picture"));
        float w = fminf(160 * st.unit, ImGui::GetContentRegionAvail().x);
        st.bookmarkPicture->draw(ImVec2(w, w * bookmarkHeight / bookmarkWidth));
    }
}

// A row's "Open  >" (as a submenu's row reads), the cursor put on it when the home comes back to it
// (`key`: st.homeReturn).
bool openRow(const char* key) {
    ImGui::PushID(key);
    if (st.homeReturn == key) {
        ImGui::SetKeyboardFocusHere();
        st.homeReturn.clear();
    }
    std::string action = std::string(tr("Open")) + "  >";
    bool chosen = skin::selectable(action.c_str(), false, 0, ImGui::CalcTextSize(action.c_str()));
    ImGui::PopID();
    return chosen;
}

// The home: a category page, as the settings tabs are (options.h categories()): its groups two to a
// row, as the game's Items window lists items, the one chosen showing its rows alone, its name the
// pane's title. A group that is one page (homeGroupPage) opens that page. In Bookmarks a bookmark's
// row opens its page (a category holds no submenus).
void drawHomeRows() {
    const char* chosen = nullptr;
    const char* chosenGroup = nullptr;
    std::string chosenBookmark;
    if (!categoryOpen(bookmarksGroup)) closeBookmarkPage();
    menu::opt::beginPage("extras-home", menu::EXTRAS);
    menu::opt::categories();
    const auto list = homeEntries();
    for (size_t i = 0; i < list.size(); ++i) {
        const HomeEntry& entry = list[i];
        HomeGroup group = homeGroup(entry);
        if (i == 0 || group != homeGroup(list[i - 1])) menu::opt::group(homeGroupName(group));
        // (a group that is its page never shows a row: this one words the group's description in the list)
        const int flags = !strcmp(entry.id, "treasure") ? menu::opt::SIMPLE : 0;
        if (!menu::opt::row(homeGroupPage(group) != nullptr ? entry.blurb : entry.name, nullptr, flags)) continue;
        ImGui::BeginDisabled(entry.viewer == nullptr);
        if (openRow(entry.id)) {
            chosen = entry.id;
            chosenGroup = homeGroupName(group);
        }
        ImGui::EndDisabled();
        menu::hint("%s", tr(entry.blurb));
        if (entry.viewer == nullptr) menu::hint("Coming in a later phase.");
    }
    // A direct action on the home page. Its one row supplies the help text.
    if (!netplayBusy()) {
        menu::opt::group(homeGroupName(HomeGroup::DebugMenu));
        menu::opt::row(debugMenuHint);
    }
    const auto& items = bookmarks().items();
    if (!items.empty()) menu::opt::group(bookmarksGroup);
    size_t page = items.size();
    for (size_t i = 0; i < items.size() && !st.homeBookmark.empty(); ++i) {
        if (items[i].key() == st.homeBookmark) page = i;
    }
    if (page < items.size()) {
        drawBookmark(page);
    } else {
        closeBookmarkPage();
        for (size_t i = 0; i < items.size(); ++i) {
            const Bookmark& b = items[i];
            if (!menu::opt::row(b.label.c_str())) continue;
            if (openRow(b.key().c_str())) chosenBookmark = b.key();
            menu::hint("%s  %s disc %d", b.target.viewer.c_str(), b.region.c_str(), b.disc);
        }
    }
    menu::opt::endPage();
    if (categoryOpen(homeGroupName(HomeGroup::Minigames))) { // its row was chosen just now (endPage plays the sound)
        menu::opt::popSubmenu(menu::EXTRAS);
        if (openViewer(homeGroupPage(HomeGroup::Minigames))) st.homeCategory = homeGroupName(HomeGroup::Minigames);
    } else if (categoryOpen(homeGroupName(HomeGroup::DebugMenu))) {
        // No page transition. Refocusing the home pane on the next frame
        // would dismiss the confirmation as soon as it opened.
        menu::opt::clearSubmenu(menu::EXTRAS);
        menu::opt::takeSubmenuEnter();
        openViewer("debug-menu");
    } else if (chosen) {
        sound(2);
        if (openViewer(chosen)) {
            st.homeCategory = chosenGroup;
            st.homeReturn = chosen;
        }
    } else if (!chosenBookmark.empty()) {
        sound(2);
        st.homeBookmark = chosenBookmark;
        st.homeHelp = {};
        st.homeFocus = true;
    }
}

void drawHome(const Area& area) {
    // Inside a category: L2/R2 and Ctrl+Up/Down open the one before or after it (as the settings tabs').
    if (menu::opt::inCategory(menu::EXTRAS) && viewerShortcuts()) {
        const bool ctrl = ImGui::GetIO().KeyCtrl;
        int step = (int)(ImGui::IsKeyPressed(ImGuiKey_GamepadR2) || (ctrl && ImGui::IsKeyPressed(ImGuiKey_DownArrow))) -
                   (int)(ImGui::IsKeyPressed(ImGuiKey_GamepadL2) || (ctrl && ImGui::IsKeyPressed(ImGuiKey_UpArrow)));
        if (step != 0 && menu::opt::stepCategory(menu::EXTRAS, step)) {
            // Skip home actions when paging between lists.
            if ((categoryOpen(homeGroupName(HomeGroup::Minigames)) || categoryOpen(homeGroupName(HomeGroup::DebugMenu))) &&
                !menu::opt::stepCategory(menu::EXTRAS, step))
                menu::opt::stepCategory(menu::EXTRAS, -step);
            sound(1);
            closeBookmarkPage();
        }
    }
    const bool focus = st.homeFocus;
    st.homeFocus = false;
    const char* category = menu::opt::submenuTitle(menu::EXTRAS);
    std::string title = category != nullptr ? category : "";
    for (const Bookmark& b : bookmarks().items()) {
        if (!st.homeBookmark.empty() && b.key() == st.homeBookmark) title = b.label; // a bookmark's page
    }
    drawOptions(area, "##home", st.homeHelp, drawHomeRows, title.empty() ? nullptr : title.c_str(), focus);
    if (menu::opt::takeSubmenuEnter()) {
        st.homeHelp = {};
        st.homeFocus = true;
    }
}

void changeExportDir(const char* path) {
    if (setExportDir(path)) status("Exports go to %s", exportDir());
    else error("Cannot save this folder name.");
}

void drawExports(const Area& area) {
    static menu::OptionHelp help;
    drawOptions(area, "##exports", help, [] {
        menu::opt::beginPage("export-options", menu::EXTRAS);
        menu::opt::row(N_("Export folder"));
        if (ImGui::Button(tr("Change..."))) {
            openPicker("export", tr("The export folder"), exportDir(), "", true);
        }
#ifdef XG_UI_SEARCH_TEST
        testExtras.change = ImGui::GetItemID();
#endif
        menu::hint("Exports go to %s", exportDir());
        menu::opt::row(N_("Default"));
        if (ImGui::Button(tr("Reset"))) changeExportDir("");
        menu::opt::row(N_("Open folder"));
        if (ImGui::Button(tr("Open")) && !openExportDir()) {
            error("Cannot open %s", exportDir());
        }
        menu::hint("Exports go to %s", exportDir());
        menu::opt::endPage();
    });
    std::string folder;
    if (picker("export", &folder)) changeExportDir(folder.c_str());
}

const Viewer exportsViewer = {
    "exports", N_("Exports"), N_("Choose where exported files are saved."), 90,
    nullptr, nullptr, drawExports, nullptr, {},
};
XG_EXTRAS_VIEWER(exportsViewer);

bool assetBrowser();

void drawFooter(ImVec2 min, ImVec2 max, bool treasure) {
    float u = unit();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float y = min.y + 2 * u;
    if (treasure) {
        // Grow the frame into the gaps above and below, keeping the text
        // baseline and the list height. Line up the legend with the list.
        min.y -= 3 * u;
        max.y += 3 * u;
        skin::box(dl, min, max);
        min.x += 8 * u;
        max.x -= 8 * u;
    }
    float x = min.x + 4 * u;
    struct Clip { ImDrawList* d; Clip(ImDrawList* d, ImVec2 a, ImVec2 b): d(d) { d->PushClipRect(a,b,true); } ~Clip() { d->PopClipRect(); } } clip(dl,min,max);
    uint64_t now = SDL_GetTicksNS();
    if (st.status[0] != '\0' && now - st.statusAt < 5000000000ull) {
        ImGui::PushStyleColor(ImGuiCol_Text, st.statusError ? skin::textError : skin::textWarning);
        ImGui::RenderTextEllipsis(dl, ImVec2(x, y), ImVec2(max.x - 4 * u, max.y), max.x - 4 * u,
                                  st.status, nullptr, nullptr);
        ImGui::PopStyleColor();
        return;
    }
    // Keyboard- or gamepad-aware footer (menu::menuUsesPad / menu::menuButtonLegend).
    const bool usePad = menu::menuUsesPad();
    auto keyText = [](const char* b) -> const char* {
        const char* s = menu::menuButtonLegend(b);
        return s != nullptr ? s : "";
    };
    auto joinKeys = [](const char* a, const char* b) -> std::string {
        const bool hasA = a != nullptr && a[0] != '\0';
        const bool hasB = b != nullptr && b[0] != '\0';
        if (hasA && hasB) return std::string(a) + "/" + b;
        return hasA ? a : hasB ? b : "";
    };
    std::string helpText;
    if (!usePad) {
        helpText = std::string("H") + tr(": help");
    } else if (!visualUsesTriangle()) {
        const char* tri = keyText("triangle");
        helpText = tri[0] != '\0' ? std::string(tri) + tr(": help") : tr("Help");
    } else {
        helpText = tr("Help");
    }
    std::string confirmKey =
        usePad ? keyText("confirm") : joinKeys(keyText("confirm"), tr(NC_("key", "Enter")));
    std::string cancelKey =
        usePad ? keyText("cancel") : joinKeys(keyText("cancel"), tr(NC_("key", "Esc")));
    std::string closeKey;
    bool showHelp = true, showConfirm = true;
    if (treasure) {
        // At high text sizes keep a complete way out. Drop redundant
        // bindings first, then Help (H and Triangle still work).
        const auto width = [](const std::string& text) { return ImGui::CalcTextSize(text.c_str()).x; };
        const float available = max.x - min.x - 8 * u;
        if (st.quickTreasure) {
            const std::string select = keyText("select");
            const std::string cross = keyText("cross");
            const std::string chord = usePad && !select.empty() && !cross.empty() ? select + "+" + cross : "Select+Cross";
            closeKey = joinKeys(chord.c_str(), cancelKey.c_str());
            const float space = available - width(tr("Close")) - 4 * u;
            if (width(closeKey) > space) closeKey = width(chord) <= space ? chord : cancelKey;
            showHelp = width(closeKey) + 8 * u + width(helpText) <= space;
        } else {
            const auto required = [&] {
                return width(confirmKey) + width(tr("Choose")) + width(cancelKey) + width(tr("Back")) + 20 * u;
            };
            if (!usePad && required() > available) {
                confirmKey = tr(NC_("key", "Enter"));
                cancelKey = tr(NC_("key", "Esc"));
            }
            showConfirm = required() <= available;
            showHelp = required() + 8 * u + width(helpText) <= available;
        }
    }
    const float helpW = ImGui::CalcTextSize(helpText.c_str()).x;
    const float helpX = max.x - helpW - 4 * u;
    const float leftLimit = showHelp ? fmaxf(min.x, helpX - 8 * u) : max.x - 4 * u;
    if (showHelp) dl->AddText(ImVec2(helpX, y), ImGui::GetColorU32(ImGuiCol_Text), helpText.c_str());
    if (showHelp && viewerShortcuts() && ImRect(ImVec2(helpX - 2 * u, min.y), ImVec2(max.x, max.y)).Contains(ImGui::GetIO().MousePos) &&
        ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        sound(2);
        st.helpRequested = true;
    }
    dl->PushClipRect(min, ImVec2(leftLimit, max.y), true);
    auto action = [&](const std::string& key, const char* label, bool enabled, auto onClick) {
        const float left = x;
        if (!key.empty()) {
            dl->AddText(ImVec2(x, y), ImGui::GetColorU32(ImGuiCol_Text), key.c_str());
            x += ImGui::CalcTextSize(key.c_str()).x + 4 * u;
        }
        label = tr(label);
        dl->AddText(ImVec2(x, y), ImGui::GetColorU32(ImGuiCol_Text), label);
        const float right = x + ImGui::CalcTextSize(label).x;
        ImRect hit(ImVec2(left - 2 * u, min.y), ImVec2(fminf(right + 2 * u, leftLimit), max.y));
        if (enabled && hit.Max.x > hit.Min.x && hit.Contains(ImGui::GetIO().MousePos) &&
            ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            onClick();
        }
        x = right + 12 * u;
    };
    if (st.quickTreasure) {
        action(closeKey, N_("Close"), !popupOpen(), [] { viewerBack(); });
        dl->PopClipRect();
        return;
    }
    // A focused view (viewer.h): Back returns to its list; in a list,
    // confirm opens the asset there.
    if (showConfirm && !focusShown()) {
        if (assetBrowser()) {
            action(confirmKey, NC_("action", "View"), viewerShortcuts(),
                   [&] { viewerCommand(st.viewer, "focus", ""); });
        } else {
            action(confirmKey, N_("Choose"), false, [] {});
        }
    }
    action(cancelKey, focusShown() ? N_("List") : N_("Back"),
           st.escapeFree && !pickerOpen() && !popupOpen(), [&] {
               sound(3);
               viewerBack();
           });
    if (st.viewer && !strcmp(st.viewer->id, "visuals") && *visualFamily()) {
        const char* family = visualFamily();
        if (!strcmp(family, "maps")) {
            if (usePad) {
                action("", N_("RS camera"), false, [] {});
            } else {
                action("WASD", N_("Camera"), false, [] {});
            }
        } else {
            const std::string playKey = usePad ? keyText("square") : tr(NC_("key", "Space"));
            action(playKey, N_("Play"), viewerShortcuts(), [&] { viewerCommand(st.viewer, "toggle", ""); });
        }
        // The pages with tabs above their list (visuals.cpp's L1/R1).
        if (!strcmp(family, "gallery") || !strcmp(family, "maps") || !strcmp(family, "battlefx")) {
            const std::string tabKey = joinKeys(keyText("l1"), keyText("r1"));
            action(tabKey, N_("Tab"), viewerShortcuts(), [&] { viewerCommand(st.viewer, "page", "1"); });
        }
    }
    if (lookOffered()) {
        std::string lookKey;
        if (usePad) {
            lookKey = keyText("select");
        } else {
            menu::Hotkey h = menu::parseHotkey(settingsGet("replacements_ab_key"), "F12");
            if (h.key != SDL_SCANCODE_UNKNOWN) lookKey = menu::hotkeyLabel(h).text;
        }
        action(lookKey, look(st.lookWanted) == LOOK_STOCK ? N_("Enhanced") : N_("Stock"),
               viewerShortcuts(), [&] { lookStep(); });
    }
    dl->PopClipRect();

}

ImGuiWindow* outerPane(ImGuiWindow* window) {
    if (window == nullptr || window == window->RootWindow) {
        return nullptr;
    }
    while (window->ParentWindow != window->RootWindow) {
        window = window->ParentWindow;
    }
    return window;
}

bool assetBrowser() {
    if (!st.viewer || strcmp(st.viewer->id, "visuals")) return false;
    const char* family = visualFamily();
    return !strcmp(family, "sprites") || !strcmp(family, "models");
}

// A page of the visual library is open (not its index).
bool librarySection() {
    return st.viewer && !strcmp(st.viewer->id, "visuals") && *visualFamily();
}

void moveBetweenPanes() {
    if (assetBrowser() && !popupOpen()) return;
    ImGuiContext& g = *ImGui::GetCurrentContext();
    // Gamepad navigation may clamp a long list row to the visible area and
    // choose that same row again. That still leaves the horizontal move stuck.
    bool stayed = g.NavMoveScoringItems && st.lastNav != 0 &&
                  g.NavMoveResultLocal.ID == st.lastNav && g.NavMoveResultOther.ID == 0;
    if ((!ImGui::NavMoveRequestButNoResultYet() && !stayed) ||
        (g.NavMoveDir != ImGuiDir_Left && g.NavMoveDir != ImGuiDir_Right) ||
        ImGui::IsAnyItemActive() || g.IO.WantTextInput || popupOpen()) {
        return;
    }
    ImGuiWindow* from = outerPane(g.NavWindow);
    if (from == nullptr) {
        return;
    }
    ImGuiWindow* next = nullptr;
    float nearest = FLT_MAX;
    for (ImGuiWindow* pane : from->ParentWindow->DC.ChildWindows) {
        if (pane == from || !pane->Active || pane->SkipItems ||
            !(pane->DC.NavLayersActiveMaskNext & (1 << ImGuiNavLayer_Main))) {
            continue;
        }
        float dx = pane->Rect().GetCenter().x - from->Rect().GetCenter().x;
        if ((g.NavMoveDir == ImGuiDir_Right ? dx <= 0 : dx >= 0) ||
            pane->Rect().Max.y <= from->Rect().Min.y || pane->Rect().Min.y >= from->Rect().Max.y) {
            continue;
        }
        if (fabsf(dx) < nearest) {
            next = pane;
            nearest = fabsf(dx);
        }
    }
    if (next != nullptr) {
        // Lists and controls can be far apart vertically. ImGui then has
        // no horizontal candidate, although the neighbouring pane is usable.
        st.focusPane = next->ID;
        st.leftFrom = 0;
        ImGui::NavMoveRequestCancel();
    }
}

void drawViewerHeader(ImVec2 headMin, ImVec2 headMax, float u) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    bool visual = !strcmp(st.viewer->id, "visuals");
    const char* title = tr(visual ? visualTitle() : st.viewer->name);
    float buttonX = headMax.x - 4 * u;
    const float btnH = std::max(15.0f * u, ImGui::GetTextLineHeight() + 2 * u);
    // The header's buttons are never where the cursor starts on a new screen
    // (resetViewerNav): that is the viewer's first item, else these.
    ImGui::PushItemFlag(ImGuiItemFlags_NoNavDefaultFocus, true);
    if (visual && *visualFamily()) {
        if (assetBrowser()) {
            float width = ImGui::CalcTextSize(tr("Options")).x + 8 * u;
            buttonX -= width;
            ImGui::SetCursorScreenPos(ImVec2(buttonX, headMin.y + u));
            if (ImGui::Button(tr("Options"), ImVec2(width, btnH))) viewerCommand(st.viewer, "options", "");
        }
        float width = ImGui::CalcTextSize(tr("Library")).x + 8 * u;
        buttonX -= width + 8 * u;
        ImGui::SetCursorScreenPos(ImVec2(buttonX, headMin.y + u));
        if (ImGui::Button(tr("Library"), ImVec2(width, btnH))) { sound(3); viewerCommand(st.viewer, "index", ""); }
    }
    if (findViewer(st.navigation.source())) {
        std::string label = tr("Return");
        float width = ImGui::CalcTextSize(label.c_str()).x + 12 * u;
        buttonX -= width;
        ImGui::SetCursorScreenPos(ImVec2(buttonX, headMin.y + u));
        if (ImGui::Button(label.c_str(), ImVec2(width, btnH))) { sound(3); returnToSource(); }
    } else if (st.viewer->gameOnly) {
        const char* label = tr("Back");
        float width = ImGui::CalcTextSize(label).x + 12 * u;
        buttonX -= width;
        ImGui::SetCursorScreenPos(ImVec2(buttonX, headMin.y + u));
        if (ImGui::Button(label, ImVec2(width, btnH))) { sound(3); viewerBack(); }
    }
    ImGui::PopItemFlag();
    // The shop's heading is a small label window, independent of its list.
    ImVec2 titleMax(fminf(buttonX - 8 * u, headMin.x + ImGui::CalcTextSize(title).x + 12 * u), headMax.y);
    dl->PushClipRectFullScreen();
    skin::box(dl, headMin, titleMax);
    dl->PopClipRect();
    dl->PushClipRect(headMin, ImVec2(buttonX - 4 * u, headMax.y), false);
    ImGui::RenderTextEllipsis(dl, ImVec2(headMin.x + 6 * u, headMin.y + 2 * u),
                              ImVec2(titleMax.x - 4 * u, headMax.y), titleMax.x - 4 * u, title, nullptr, nullptr);
    dl->PopClipRect();
}

void drawShell() {
    ImGuiIO& io = ImGui::GetIO();
    float u = unit();
    bool pad = (io.BackendFlags & ImGuiBackendFlags_HasGamepad) != 0;

    // Back: Esc or the cancel button when nothing in the extras takes it;
    // Start opens asset options, or leaves other viewers.
    if (st.escapeFree && !pickerOpen() &&
        (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || (pad && ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)))) {
        sound(3);
        viewerBack();
    }
    // The right button goes back too, as in the settings menu: a click, not a
    // drag, that nothing took (a view pans and turns with it: it is active).
    if (st.escapeFree && !pickerOpen() && ImGui::IsMouseReleased(ImGuiMouseButton_Right) &&
        io.MouseDragMaxDistanceSqr[ImGuiMouseButton_Right] < io.MouseDragThreshold * io.MouseDragThreshold) {
        sound(3);
        viewerBack();
    }
    if (pad && !pickerOpen() && !popupOpen() && ImGui::IsKeyPressed(ImGuiKey_GamepadStart, false)) {
        if (assetBrowser()) viewerCommand(st.viewer, "options", "");
        else st.leaving = true;
    }
    // Stock / Enhanced: Select, or the replacements key (F12, extrasLookHotkey), while the
    // open viewer offers it (its bar or options showed the choice).
    if (st.lookToggle || (pad && lookOffered() && viewerShortcuts() && ImGui::IsKeyPressed(ImGuiKey_GamepadBack, false))) {
        if (lookOffered()) lookStep();
        st.lookToggle = false;
    }
    // Left with nowhere to go (the cursor did not move): the viewer's back,
    // on a fresh press and not on a row that takes Left itself (below). Not in a
    // visual library page: its list is at the left, and Left there took a
    // gamepad out of the gallery to the library's index (xg-htn.35.93);
    // Back and the header's Library leave such a page.
    ImGuiContext& g = *ImGui::GetCurrentContext();
    if (st.leftFrom != 0) {
        if (!librarySection() && g.NavId == st.leftFrom && st.viewer != nullptr && st.viewer->back != nullptr && !popupOpen() &&
            !ImGui::IsAnyItemActive() && st.viewer->back()) {
            sound(3);
        }
        st.leftFrom = 0;
    }
    if (!librarySection() && g.NavId != 0 && g.NavCursorVisible && !popupOpen() && !ImGui::IsAnyItemActive() && !io.WantTextInput &&
        (ImGui::IsKeyPressed(ImGuiKey_LeftArrow, false) || (pad && ImGui::IsKeyPressed(ImGuiKey_GamepadDpadLeft, false)))) {
        st.leftFrom = g.NavId;
    }

    // Arena menus also supply the shatter picture. Keep the field out of them.
    const int opacity = st.viewer && st.viewer->opaqueBackground ? 255 : 200;
    ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0, 0), io.DisplaySize, IM_COL32(0, 0, 8, opacity));

    const float floorY = menu::touchPadFloor();
    const float edge = 12.0f, gap = 12.0f;
    const float bar = std::max(17.0f, ceilf(skin::rowHeight() / u) + 1.0f);
    float cw = std::min(floorf(io.DisplaySize.x / u), 560.0f);
    float ch = std::min(floorf(floorY / u), 360.0f);
    ImVec2 o(floorf((io.DisplaySize.x - cw * u) / 2.0f), floorf((floorY - ch * u) / 2.0f));
    ImVec2 headMin = at(o, edge + 8, edge), headMax = at(o, cw - edge, edge + bar);
    ImVec2 footMin = at(o, edge, ch - edge - bar), footMax = at(o, cw - edge, ch - edge);
    ImVec2 areaMin = at(o, edge, st.viewer && !st.quickTreasure ? edge + bar + gap : edge);
    ImVec2 areaMax = at(o, cw - edge, ch - edge - bar - gap);

    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::Begin("##extras", nullptr,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
                     ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBackground |
                     ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::PopStyleVar();
    if (st.navReset) {
        st.navReset = false;
        ImGui::FocusWindow(ImGui::GetCurrentWindow());
        ImGui::NavInitWindow(ImGui::GetCurrentWindow(), true);
    }
    if (st.viewer && !st.quickTreasure) drawViewerHeader(headMin, headMax, u);
    const bool treasure = st.viewer && !strcmp(st.viewer->id, "treasure");
    drawFooter(footMin, footMax, treasure);

    if (st.viewer != nullptr) {
        Area area = {areaMin, areaMax, u};
        ImGui::PushID(st.viewer->id); // suspended viewers keep distinct tabs and scroll positions
        st.viewer->draw(area);
        ImGui::PopID();
    } else {
        drawHome({areaMin, areaMax, u});
    }
    moveBetweenPanes();
    // A slider, also at its left end, and an open folded row take Left: they call the cursor's move off.
    if (!g.NavMoveSubmitted) st.leftFrom = 0;
    if (viewerShortcuts() &&
        (ImGui::IsKeyPressed(ImGuiKey_H, false) ||
         (pad && !visualUsesTriangle() && ImGui::IsKeyPressed(ImGuiKey_GamepadFaceUp, false)))) {
        st.helpRequested = true;
    }
    bool openHelpNow = st.helpRequested && !popupOpen();
    if (openHelpNow) st.helpRequested = false;
    if (libraryOptions("extras-help", openHelpNow, 336, 232)) {
        if (treasure) {
            ImGui::TextUnformatted(tr("Treasure"));
            ImGui::Spacing();
            wrappedText("%s", tr("Only finds with a clear save mark count. Pickups count as chests and each gift counts once. Money is excluded. You may not be able to return or get every gift."));
            if (st.quickTreasure) {
                ImGui::Spacing();
                wrappedText("%s", tr("On the field, press Select+Cross to show or hide this area's items. You can always open Extras > Reference > Treasure."));
            }
        } else {
            ImGui::TextUnformatted(tr("Extras controls"));
            ImGui::Spacing();
            wrappedText(tr("Enter / confirm: open the asset full size. Esc / cancel: back to the list, then out. F1: return to the game menu."));
            wrappedText(tr("Up/Down or L1/R1: character. Left/Right: animation. Square or Space: play/pause. Triangle: one frame (or this help elsewhere). Start: Options."));
            wrappedText(tr("Gallery, Map viewer, effects: L1/R1 change the tabs above the list."));
            wrappedText(tr("Select or F12: Stock / Enhanced, the assets as on the disc or with the installed replacement packs (in the viewers that offer it)."));
            wrappedText(tr("Right stick: camera. L2/R2: zoom (arena in the Attack viewer). R3: fit the picture."));
            wrappedText(tr("Mouse and touch: tap or click a row or footer action, drag to move a picture or scroll a list, wheel to zoom. Drag the red track to scroll a list."));
        }
        if (ImGui::Button(tr("Close"))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    const char* debugQuestion = "##debug-menu-ask";
    if (st.debugAsk || ImGui::IsPopupOpen(debugQuestion)) {
        if (menu::askBox(debugQuestion, &st.debugAsk,
                         tr("Open the debug menu? This ends the current game without saving."), tr("Open"), pad))
            startDebugMenu();
        else if (!ImGui::IsPopupOpen(debugQuestion))
            focusDebugMenu();
    }
    int mouseChoice = menu::drawMouseAskPopup(st.mouseAsk, st.mouseAskOpen, pad, false);
    if (mouseChoice == 1) {
        st.mouseEnabled = true;
    } else if (mouseChoice == 0 || mouseChoice == -1) {
        st.mouseEnabled = false;
        uiPointer::discardQueuedMouse(st.ctx->InputEventsQueue, 0);
    }
    ImGui::End();
}

// The game's menu sounds for what the cursor did this frame.
void sounds() {
    ImGuiContext& g = *ImGui::GetCurrentContext();
    if (g.NavId != st.lastNav && g.NavId != 0 && st.lastNav != 0 && g.NavCursorVisible) {
        sound(1);
    }
    st.lastNav = g.NavId;
}

void frame(SDL_Window* window) {
    extrasJukeboxTick();
    updateScale(window);
    viewsBeginFrame();
#ifdef XG_UI_SEARCH_TEST
    if (ImGui::GetIO().BackendRendererUserData != nullptr)
#endif
        ImGui_ImplVulkan_NewFrame();
    st.mouseEnabled = !st.fromMenu || skin::menuMouse();
    const bool mousePrompt = st.mouseAsk || st.mouseAskOpen;
    const bool mouseOn = st.mouseEnabled || mousePrompt;
    uiPointer::newFrame(mouseOn, !st.fromMenu || mousePrompt || skin::menuPointerVisible(mouseOn));
    int pw = 0, ph = 0;
    SDL_GetWindowSizeInPixels(window, &pw, &ph);
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2((float)pw, (float)ph);
    io.DisplayFramebufferScale = ImVec2(1.0f, 1.0f);
    if (st.scripted) {
        // A scripted run (XG_EXTRAS_SCRIPT) steps every clock by one vblank a frame, as the sprite viewer's
        // now() does: a headless run that takes longer than a vblank a frame (a 4K capture) would otherwise
        // play animations in the Attack viewer and Model viewer as many times too fast.
        io.DeltaTime = (float)hwVSyncPeriod();
    }
    feedButtons(st.frames == 0 || !st.open);
    ImGui::NewFrame();
    cancelScrollClick();
    skin::beginFrame();
    st.focusLast = st.focusNow;
    st.focusNow = false;
    st.lookLast = st.lookNow;
    st.lookNow = false;
    drawShell();
    sounds();
    if (st.focusReturn > 0) st.focusReturn--;
    // The pointer at the cursor, unless its window is gone (a screen left).
    ImGuiWindow* nav = ImGui::GetCurrentContext()->NavWindow;
    skin::endFrame(nav != nullptr && !nav->Active ? nav->ID : 0);
    ImGui::Render();
    // ImGui only submits a changed pixel caret. A density change alone also moves it in SDL.
    auto& ime = st.ctx->PlatformImeData;
    if (ime.WantVisible && st.imePixelsPerUnit != st.pixelsPerUnit)
        setImeData(st.ctx, ImGui::GetMainViewport(), &ime);
    if (touchShown()) {
        ImDrawData* data = ImGui::GetDrawData();
        if (data != nullptr) {
            if (st.touchPadList == nullptr)
                st.touchPadList = IM_NEW(ImDrawList)(ImGui::GetDrawListSharedData());
            ImDrawList* pad = st.touchPadList;
            pad->_ResetForNewFrame();
            pad->PushTexture(io.Fonts->TexRef);
            pad->PushClipRect(ImVec2(0, 0), io.DisplaySize, false);
            menu::touchpadDraw(pad, io.DisplaySize.x, io.DisplaySize.y);
            pad->PopClipRect();
            pad->PopTexture();
            data->AddDrawList(pad);
            data->TotalVtxCount += pad->VtxBuffer.Size;
            data->TotalIdxCount += pad->IdxBuffer.Size;
        }
    }
    viewsEndFrame();
    saveBookmark();
    st.escapeFree = !popupOpen() && !ImGui::IsAnyItemActive() && !io.WantTextInput;
    st.rendered = true;
    menu::arenaFinishMenuFrame();
}

void openShell(SDL_Window* window, bool fromMenu, const char* initialTarget) {
    st.menuCtx = ImGui::GetCurrentContext();
    st.menuUnit = skin::unit();
    ImGui::SetCurrentContext(st.ctx);
    st.fromMenu = fromMenu;
    st.quickTreasure = fromMenu && initialTarget && !strcmp(initialTarget, "treasure-quick");
    if (st.quickTreasure) initialTarget = "treasure";
    st.mouseEnabled = !fromMenu || skin::menuMouse();
    if (!st.mouseEnabled) {
        // The Extras context is reused even if mouse input was enabled on a previous visit.
        st.ctx->IO.ClearInputMouse();
        uiPointer::discardQueuedMouse(st.ctx->InputEventsQueue, 0);
    }
    if (fromMenu && st.openedOnce) {
        menu::resetExtrasKeys(*st.ctx);
    }
    st.open = true;
    st.leaving = st.quitAfter = false;
    st.debugAsk = false;
    st.escapeFree = false;
    st.helpRequested = false;
    st.mouseAsk = st.mouseAskOpen = false;
    if (!st.ctx->OpenPopupStack.empty()) ImGui::ClosePopupToLevel(0, true);
    st.touch = {};
    st.touchDragId = st.touchScrollbarId = 0;
    st.lastNav = 0;
    menu::opt::clearSubmenu(menu::EXTRAS);
    st.homeCategory.clear();
    st.homeReturn.clear();
    closeBookmarkPage();
    st.homeHelp = {};
    st.homeFocus = true;
    resetViewerNav();
    if (fromMenu && menu::takeDebugMenuReturn()) focusDebugMenu();
    if (!fromMenu) {
        hwPause(1); // no game: no clock either (the sandbox's safe points stay still)
    }
    if (!st.scriptLoaded) {
        loadScript();
    }
    sfx::opened(); // the menu's sounds (made from the disc the first time)
    fprintf(stderr, "extras: open (%s)\n", fromMenu ? "from the menu, the game paused" : "--extras");
    {
        int pw = 0, ph = 0;
        SDL_GetWindowSizeInPixels(window, &pw, &ph);
        logEvent("open (%s); drive %s; other disc %s; window %dx%d pixels", fromMenu ? "F1 menu" : "--extras",
                 cdSwapPath(0) != nullptr ? cdSwapPath(0) : "-", cdSwapPath(1) != nullptr ? cdSwapPath(1) : "-", pw, ph);
    }
    if (!st.openedOnce) {
        st.openedOnce = true;
        const char* first = initialTarget != nullptr && initialTarget[0] != '\0' ? initialTarget : envText("XG_EXTRAS_OPEN");
        if (first != nullptr) {
            openViewer(first);
        }
    } else if (initialTarget != nullptr && initialTarget[0] != '\0') {
        openViewer(initialTarget);
    }
    menu::heroPageOpened();
    ImGui::SetNavCursorVisible(true);
    {
        int n = 0;
        const bool* keys = SDL_GetKeyboardState(&n);
        openButtons(keys, n);
    }
}

void closeShell(SDL_Window* window) {
    closeViewer();
    closeBookmarkPage();
    cancelPicker();
    if (!st.fromMenu || st.intoGame) extrasJukeboxEnd();
    st.bookmarkSave = st.bookmarkOpen = false;
    st.helpRequested = false;
    st.mouseAsk = st.mouseAskOpen = false;
    cancelExtrasTouch();
    touchCancelAll();
    releaseButtons();
    st.scriptStick = false;
    restoreIme();
    if (SDL_TextInputActive(window)) SDL_StopTextInput(window);
    SDL_CaptureMouse(false);
    SDL_SetCursor(SDL_GetDefaultCursor());
    settingsSave();
    ImGui::SetCurrentContext(st.menuCtx);
    if (st.menuCtx != nullptr) {
        skin::setUnit(st.menuUnit); // the menu's style and the skin's unit as it had them
    }
    if (!st.fromMenu) {
        hwPause(0);
    }
    st.quickTreasure = false;
    st.open = false;
    fprintf(stderr, "extras: closed\n");
    logEvent("closed%s", st.intoGame ? " (into the game)" : "");
    if (st.quitAfter) {
        quitNow();
    }
}

bool run(bool fromMenu, const char* initialTarget = nullptr) {
    if (st.open || !begin()) {
        return false;
    }
    openShell(presentWindow(), fromMenu, initialTarget);
    uint64_t next = SDL_GetTicksNS();
    bool viaPad = false;
    while (!st.leaving || (viaPad = gamepadHeld())) {
        if (st.quickTreasure) menu::stepVirtualPad(st.frames);
        pump();
        if (quitRequested()) break; // a card save must finish before quitting
        if (netplayMenuPoll()) leaveIntoGame();
        if (!st.leaving) {
            st.navigation.dispatch(navigationHost);
            dispatchBookmark();
            runScript();
        }
        frame(presentWindow());
        gpuPresentMenu(st.shot);
        xgTapFrame(hwVSyncPeriod()); // a recording's sound: this frame's time (audiotap.h)
        st.shot = nullptr;
        st.rendered = false;
        st.frames++;
        // The stall watchdog and quit requests see the menu's context current.
        ImGui::SetCurrentContext(st.menuCtx);
        hwPausedFrame();
        ImGui::SetCurrentContext(st.ctx);
        uint64_t now = SDL_GetTicksNS();
        next += (uint64_t)(hwVSyncPeriod() * 1e9);
        if (next > now) {
            SDL_DelayNS(next - now);
        } else {
            next = now;
        }
        if (viaPad && st.frames > 600) {
            break;
        }
    }
    closeShell(presentWindow());
    return true;
}

} // namespace

// ---- viewer.h ------------------------------------------------------------------------------------

#ifdef XG_UI_SEARCH_TEST
// Hidden windows supply a keyboard snapshot. The focused fixture has already opened the shell.
void searchTestOpenBookmark(Bookmarks store, const bool* keys) {
    if (!st.open) {
        st.ctx = ImGui::GetCurrentContext();
        installIme();
        st.menuUnit = skin::unit();
        st.open = st.mouseEnabled = st.homeFocus = true;
    }
    st.bookmarks = std::make_unique<Bookmarks>(std::move(store));
    menu::opt::openCategory(menu::EXTRAS, bookmarksGroup);
    st.homeBookmark = st.bookmarks->items().front().key();
    resetViewerNav();
    if (keys) openButtons(keys, SDL_SCANCODE_COUNT);
}

void searchTestCloseBookmark() {
    releaseButtons();
    restoreIme();
    menu::opt::clearSubmenu(menu::EXTRAS);
    skin::setUnit(st.menuUnit);
    st = {};
}

void searchTestOpenExtras(SDL_Window* window, const char* target) {
    st.ctx = ImGui::GetCurrentContext();
    installIme();
    openShell(window, true, target);
}

SearchTestExtras searchTestExtrasFrame(SDL_Window* window) {
    testExtras = {};
    pump();
    frame(window);
    ++st.frames;
    testExtras.home = !st.viewer && !menu::opt::inSubmenu(menu::EXTRAS);
    testExtras.leaving = st.leaving;
    testExtras.error = st.statusError;
    return testExtras;
}

void searchTestCloseExtras(SDL_Window* window, bool last) {
    closeShell(window);
    if (last) st = {}; // Keep the context and opening history between visits.
}
#endif

ViewerRegistration::ViewerRegistration(const Viewer& v) {
    registry().push_back(&v);
    // Each verb a bookmark keeps (bookmark_words.h) is one the viewer takes, as the bookmark
    // keeps it: a bookmark it makes is one it restores.
    if (const kept::Family* family = kept::familyOf(v.id)) {
        for (size_t i = 0; i < family->count; i++) {
            const VerbSpec& want = *family->verbs[i];
            const Verb* have = findVerb(v.verbs, want.name);
            if (have == nullptr || !sameArgs(have->spec.args, want.args))
                fprintf(stderr, "extras: %s: its verb table differs from its bookmarks' '%s' (bookmark_words.h)\n",
                        v.id, want.name);
        }
    }
}

bool viewerCommand(const Viewer* v, const char* cmd, const char* arg) {
    return v != nullptr && runVerb(v->verbs, v->id, cmd, arg);
}

std::vector<XgDisc*> openDriveDiscs(DiscOrder order) {
    std::vector<XgDisc*> discs;
    for (int i = 0; i < 2; i++) {
        const char* path = cdSwapPath(i);
        XgDisc* d = path != nullptr && path[0] != '\0' ? xgDiscOpen(path, nullptr) : nullptr;
        if (d == nullptr) continue;
        bool keep = xgDiscNumber(d) == 1 || xgDiscNumber(d) == 2;
        for (XgDisc* o : discs) keep &= xgDiscNumber(o) != xgDiscNumber(d);
        if (!keep) xgDiscClose(d);
        else discs.push_back(d);
    }
    if (order == DISCS_BY_NUMBER)
        std::sort(discs.begin(), discs.end(), [](XgDisc* a, XgDisc* b) { return xgDiscNumber(a) < xgDiscNumber(b); });
    return discs;
}

std::vector<uint8_t> readDiscFile(XgDisc* d, int dir, int file, int cap, bool lzss) {
    std::vector<uint8_t> out;
    int size = 0;
    uint8_t* bytes = d != nullptr ? xgDiscReadFile(d, dir, file, cap, &size) : nullptr;
    if (bytes != nullptr && lzss) {
        int room = ((size + 2047) & ~2047) - size; // the buffer is whole sectors
        uint8_t* unpacked = xgLzssDecompressIn(bytes, size, room, &size);
        free(bytes);
        bytes = unpacked;
    }
    if (bytes != nullptr && size > 0) out.assign(bytes, bytes + size);
    free(bytes);
    return out;
}

float unit() {
    return st.unit > 0 ? (float)st.unit : 1.0f;
}

void openHelp() { st.helpRequested = true; }

void resetViewerPosition() { resetViewerNav(); }

void touchKeepDrag() {
    st.touchDragId = ImGui::GetItemID();
    if (ImGui::IsItemActivated() && ImGui::GetIO().MouseSource == ImGuiMouseSource_TouchScreen) {
        stripQueuedTouchWheel();
    }
}

static void message(bool isError, const char* fmt, va_list ap) {
    // On screen in the menu's language (ui/l10n.h); in the logs in English,
    // whatever the language (scripts and reports read them).
    va_list again;
    va_copy(again, ap);
    vsnprintf(st.statusLog, sizeof(st.statusLog), fmt, again);
    va_end(again);
    vsnprintf(st.status, sizeof(st.status), tr(fmt), ap);
    st.statusError = isError;
    st.statusAt = SDL_GetTicksNS();
    fprintf(stderr, "extras: %s\n", st.statusLog);
}

void status(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    message(false, fmt, ap);
    va_end(ap);
}

void error(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    message(true, fmt, ap);
    va_end(ap);
    sound(4);
    logEvent("error: %s", st.statusLog);
}

// extras.log, in settings.ini's folder (the pref path: ~/.local/share/xenogears
// on Linux; none with XG_SETTINGS=none): one dated line per event, never per
// frame. The extras opening and leaving (with the drive's images and the
// window), each viewer and library section opened, error messages, and what
// viewers report (the gallery: the tab shown, its rows, the disc scan). Over
// 64 KB at a run's first line, it becomes extras.log.1 (the older one goes).
void logEvent(const char* fmt, ...) {
    static int state; // 0 first line of the run, 1 writing, -1 no log
    static std::filesystem::path path;
    static std::string last;
    static uint64_t lastAt;
    if (state < 0) {
        return;
    }
    char line[768];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    uint64_t at = SDL_GetTicks();
    if (last == line && at - lastAt < 2000) {
        return; // the same line again at once: something repeating each frame
    }
    last = line;
    lastAt = at;
    if (state == 0) {
        const char* settings = settingsPath();
        if (settings == nullptr) {
            state = -1;
            return;
        }
        path = bookmarkPath(settings).parent_path() / "extras.log";
        std::error_code ec;
        uintmax_t size = std::filesystem::file_size(path, ec);
        if (!ec && size > 64 * 1024) {
            std::filesystem::path old = path;
            old += ".1";
            std::filesystem::remove(old, ec);
            std::filesystem::rename(path, old, ec);
        }
        state = 1;
    }
    std::time_t now = std::time(nullptr);
    char when[32] = "";
    if (const std::tm* tm = std::localtime(&now)) {
        std::strftime(when, sizeof(when), "%Y-%m-%d %H:%M:%S", tm);
    }
    std::ofstream f(path, std::ios::app);
    if (f) {
        f << when << ' ' << line << '\n';
    }
}

bool beginPane(const char* id, ImVec2 min, ImVec2 max, const char* title, bool scroll) {
    float u = unit();
    st.paneFrames.push_back({min, max});
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->PushClipRectFullScreen();
    skin::box(dl, min, max);
    dl->PopClipRect();
    ImVec2 inner(min.x + 1 * u, min.y + 2 * u);
    if (title != nullptr) {
        // Over the rows (12 in: inner and the padding below), clear of the scroll bar on the frame's left edge.
        dl->AddText(ImVec2(min.x + 12 * u, min.y + 3 * u), ImGui::GetColorU32(ImGuiCol_Text), tr(title));
        // The child clips its scrolling rows at this edge. Leave room for a full line even at the largest font.
        inner.y += std::max(18.0f * u, skin::rowHeight());
    }
    ImGui::SetCursorScreenPos(inner);
    ImVec2 size(fmaxf(max.x - inner.x - 3 * u, 8), fmaxf(max.y - inner.y - 2 * u, 8));
    // Room on the left for the list pointer (skin::endFrame puts it 10 game
    // pixels left of the item), as the menu's panes have.
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(11 * u, 2 * u));
    bool open = ImGui::BeginChild(id, size, ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_NavFlattened,
                                  ImGuiWindowFlags_NoScrollbar | (scroll ? 0 : ImGuiWindowFlags_NoScrollWithMouse));
    ImGui::PopStyleVar();
    ImGuiWindow* pane = ImGui::GetCurrentWindow();
    if (open && pane->ID == st.focusPane) {
        ImGuiWindow* focus = pane;
        for (const PaneNav& saved : st.paneNav) {
            if (saved.pane == pane->ID && saved.window->WasActive) {
                focus = saved.window;
                break;
            }
        }
        ImGui::FocusWindow(focus);
        ImGui::NavInitWindow(focus, false);
        ImGui::SetNavCursorVisible(true);
        st.focusPane = 0;
    }
    return open;
}

void endPane(bool scrollNested) {
    ImGuiWindow* pane = ImGui::GetCurrentWindow();
    ImGuiWindow* nav = ImGui::GetCurrentContext()->NavWindow;
    if (outerPane(nav) == pane) {
        auto saved = std::find_if(st.paneNav.begin(), st.paneNav.end(),
                                  [pane](const PaneNav& p) { return p.pane == pane->ID; });
        if (saved == st.paneNav.end()) {
            st.paneNav.push_back({pane->ID, nav});
        } else {
            saved->window = nav;
        }
    }
    // A list can live in a nested child (NPCs, songs, tables). Its native
    // track belongs to the surrounding frame, rather than its text region.
    ImGuiWindow* scrolling = pane->ScrollMax.y > 0 ? pane : nullptr;
    if (scrollNested) {
        for (ImGuiWindow* child : ImGui::GetCurrentContext()->Windows) {
            if (child->Active && child->ScrollMax.y > 0 && ImGui::IsWindowChildOf(child, pane, false, false))
                if (!scrolling || child->ScrollMax.y > scrolling->ScrollMax.y) scrolling = child;
        }
    }
    PaneFrame frame = st.paneFrames.back();
    st.paneFrames.pop_back();
    ImGui::EndChild();
    if (scrolling) {
        float u = unit(), height = frame.max.y - frame.min.y, inner = height - 16 * u;
        float total = scrolling->ContentSize.y + 2 * scrolling->WindowPadding.y;
        float thumb = floorf(fmaxf(8 * u, inner * fminf(1.f, scrolling->Size.y / fmaxf(1.f, total))) / u) * u;
        float top = floorf((inner - thumb) * scrolling->Scroll.y / scrolling->ScrollMax.y / u) * u;
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->PushClipRectFullScreen();
        skin::scrollBar(dl, frame.min, height, top, thumb);
        dl->PopClipRect();
        ImVec2 cursor = ImGui::GetCursorScreenPos();
        ImGui::SetCursorScreenPos(frame.min);
        ImGui::PushID(pane->ID);
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
        ImGui::InvisibleButton("##scroll", ImVec2(11 * u, height), ImGuiButtonFlags_FlattenChildren);
        ImGui::PopItemFlag();
        if (ImGui::IsItemActive()) {
            captureScrollbarTouch();
            st.touchScrollbarId = ImGui::GetItemID();
            float at = (ImGui::GetIO().MousePos.y - frame.min.y - 8 * u - thumb / 2) / fmaxf(1.f, inner - thumb);
            ImGui::SetScrollY(scrolling, std::clamp(at, 0.f, 1.f) * scrolling->ScrollMax.y);
        }
        ImGui::PopID();
        ImGui::SetCursorScreenPos(cursor);
        ImGui::Dummy(ImVec2(0, 0));
    }
}

void drawOptions(const Area& area, const char* id, menu::OptionHelp& help, void (*drawRows)(),
                 const char* title, bool focus) {
    const float rightStick = ImGui::GetKeyData(ImGuiKey_GamepadRStickDown)->AnalogValue -
                             ImGui::GetKeyData(ImGuiKey_GamepadRStickUp)->AnalogValue;
    const float helpHeight = fminf(61 * area.unit, area.size().y * 0.42f);
    const ImVec2 helpMin(area.min.x, area.max.y - helpHeight);
    const ImVec2 paneMax(area.max.x, helpMin.y - 6 * area.unit);
    std::string description;
    if (beginPane(id, area.min, paneMax, title)) {
        ImGuiWindow* pane = ImGui::GetCurrentWindow();
        if (focus) {
            ImGui::SetScrollY(0);
            ImGui::FocusWindow(pane);
            ImGui::NavInitWindow(pane, true);
            ImGui::SetNavCursorVisible(true);
        }
        if (help.overflow() <= 0 && fabsf(rightStick) > 0.2f && viewerShortcuts()) {
            ImGui::SetScrollY(ImGui::GetScrollY() + rightStick * 6 * area.unit);
        }
        skin::focusWindow();
        ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, 7 * area.unit);
        help.begin();
        drawRows();
        description = help.finish();
        ImGuiContext& g = *ImGui::GetCurrentContext();
        float y = g.NavWindow == pane && g.NavId && g.NavCursorVisible
                      ? ImGui::WindowRectRelToAbs(pane, pane->NavRectRel[g.NavLayer]).GetCenter().y
                      : -FLT_MAX;
        menu::opt::finishPage(y, false);
        ImGui::PopStyleVar();
    }
    endPane(false);
    help.draw(description, helpMin, area.max, area.unit, rightStick);
}

// Both starts from the pre-game menu must first save its discs and accept setup.
bool acceptSetupStart() {
    if (!st.fromMenu || menu::lookAvailable() || menu::setupStart()) return true;
    st.leaving = true; // let setup show what is missing
    return false;
}

bool fromGame() {
    return st.fromMenu;
}

bool treasureShortcut() {
    return st.quickTreasure;
}

bool follow(const ViewerTarget& target) {
    ViewerTarget resolved = visualTarget(target);
    if (st.viewer && !strcmp(st.viewer->id, "visuals") && resolved.viewer == "visuals")
        return visualFollow(resolved);
    return st.viewer != nullptr && st.navigation.current() == st.viewer->id && st.navigation.follow(resolved);
}

const Viewer* registeredViewer(const char* id) { return findViewer(id); }
bool viewerShortcuts() {
    return !pickerOpen() && !popupOpen() && !ImGui::IsAnyItemActive() && !ImGui::GetIO().WantTextInput;
}

bool returnToSource() {
    if (st.viewer && !strcmp(st.viewer->id, "visuals") && visualReturn()) return true;
    return st.navigation.back();
}

void leaveIntoGame() {
    st.intoGame = true;
    st.leaving = true;
}

bool listItem(const char* label, bool selected, bool hint, bool drawLabel) {
    if (hint) {
        ImGui::PushStyleColor(ImGuiCol_Text, skin::textHint);
    }
    ImVec2 at = ImGui::GetCursorScreenPos();
    float width = ImGui::GetContentRegionAvail().x;
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0, 0, 0, 0));
    bool chosen = ImGui::Selectable(label, selected);
    ImGui::PopStyleColor();
    if (selected && focusReturning()) focusRestoreHere();
    if (drawLabel) ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), at,
                              ImVec2(at.x + width, at.y + ImGui::GetTextLineHeight()), at.x + width,
                              label, ImGui::FindRenderedTextEnd(label), nullptr);
    if (hint) {
        ImGui::PopStyleColor();
    }
    return chosen;
}

bool commandItem(const char* label, bool selected, float width) {
    float u = unit();
    ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::PushID(label);
    bool chosen = ImGui::Selectable("##command", false, 0, ImVec2(width, 13 * u));
    ImGui::PopID();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->PushClipRectFullScreen();
    if (ImGui::IsItemFocused() && ImGui::GetCurrentContext()->NavCursorVisible)
        skin::sprite(dl, skin::SPRITE_ARROW, ImVec2(at.x + 9 * u, at.y + 5 * u));
    dl->PopClipRect();
    skin::spriteAt(dl, selected ? skin::SPRITE_BALL_RED : skin::SPRITE_BALL, at);
    dl->AddText(ImVec2(at.x + 20 * u, at.y + 2 * u), ImGui::GetColorU32(ImGuiCol_Text), tr(label));
    return chosen;
}

bool commandPopup(const char* id) {
    if (!ImGui::BeginPopup(id)) return false;
    skin::frameWindow();
    return true;
}

void bookmarkSelection() {
    st.bookmarkLabel.clear();
    st.bookmarkSave = true;
}

void sound(int s) {
    sfx::play((sfx::Sound)s);
}

float lineHeight() {
    return ImGui::GetTextLineHeight();
}

unsigned long frameNumber() {
    return st.frames;
}

// ---- the focused view (viewer.h) -------------------------------------------------------------------

FocusLayout focusLayout(const Area& a, int lines) {
    float u = a.unit;
    lines = std::max(std::max(1, lines), st.barNeeded);
    float bar = lines * ImGui::GetFrameHeight() + (lines - 1) * ImGui::GetStyle().ItemSpacing.y + 8 * u;
    FocusLayout f;
    f.barMax = a.max;
    f.barMin = ImVec2(a.min.x, floorf(a.max.y - bar));
    f.min = a.min;
    f.max = ImVec2(a.max.x, f.barMin.y - 8 * u);
    st.focusNow = true;
    return f;
}

void focusEnter(bool placeCursor) {
    st.focusInit = placeCursor;
    st.focusReturn = 0;
    st.barNeeded = 1;
    st.focusCursor = ImGui::GetCurrentContext()->NavCursorVisible;
    sound(2);
}

void focusLeave() {
    st.focusInit = false;
    st.focusReturn = 2; // the frame Back came in, and the list's next one
}

bool focusShown() {
    return st.focusNow || st.focusLast;
}

bool focusReturning() {
    return st.focusReturn > 0;
}

// The cursor on the item just submitted, without scrolling its window.
static void cursorHere(bool visible) {
    ImGuiContext& g = *ImGui::GetCurrentContext();
    ImGuiID id = g.LastItemData.ID;
    if (id == 0) return;
    ImGui::SetFocusID(id, g.CurrentWindow);
    ImGui::SetNavCursorVisible(visible);
}

void focusRestoreHere() {
    if (st.focusReturn <= 0 || popupOpen()) return;
    cursorHere(st.focusCursor);
    st.focusReturn = 0;
}

void focusPicture(const char* caption) {
    ImGuiContext& g = *ImGui::GetCurrentContext();
    if (st.focusInit) {
        st.focusInit = false;
        cursorHere(false);
    }
    // No list pointer over the picture: it shows again on the bar's controls.
    if (g.NavId != 0 && g.NavId == g.LastItemData.ID) g.NavCursorVisible = false;
    if (caption == nullptr || !*caption) return;
    ImVec2 min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
    float pad = 4.0f * unit();
    ImVec2 at(min.x + 3 * pad, min.y + 2 * pad);
    ImVec2 size = ImGui::CalcTextSize(caption, nullptr, false, max.x - at.x - 3 * pad);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->PushClipRect(min, max, true);
    dl->AddRectFilled(ImVec2(at.x - pad, at.y - pad), ImVec2(at.x + size.x + pad, at.y + size.y + pad),
                      IM_COL32(24, 26, 40, 230));
    dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), at, ImGui::GetColorU32(ImGuiCol_Text), caption, nullptr,
                max.x - at.x - 3 * pad);
    dl->PopClipRect();
}

bool beginFocusBar(const FocusLayout& f) {
    st.focusNow = true;
    beginPane("##focusbar", f.barMin, f.barMax, nullptr, false);
    bool back = ImGui::Button(tr("Back"));
    if (st.focusInit) { // no picture took the cursor: Back has it
        st.focusInit = false;
        cursorHere(st.focusCursor);
    }
    st.barFirst = false;
    st.barLines = 1;
    if (back) sound(3);
    return back;
}

void endFocusBar() {
    st.barNeeded = st.barLines; // the next frame's layout makes room for them
    endPane();
}

// The next bar item on this line when `width` still fits, else on the next.
static void barFlow(float width) {
    if (st.barFirst) {
        st.barFirst = false;
        return;
    }
    float right = ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + width;
    if (right <= ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x) ImGui::SameLine();
    else st.barLines++;
}

void focusSpace(float width) {
    barFlow(width);
}

bool focusButton(const char* label, bool enabled) {
    label = tr(label);
    barFlow(ImGui::CalcTextSize(label, nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2);
    ImGui::BeginDisabled(!enabled);
    bool pressed = ImGui::Button(label);
    ImGui::EndDisabled();
    return pressed;
}

bool focusCheckbox(const char* label, bool* v) {
    label = tr(label);
    barFlow(ImGui::CalcTextSize(label, nullptr, true).x + ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x);
    return skin::checkbox(label, v);
}

void focusText(const char* fmt, ...) {
    char text[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof(text), tr(fmt), ap);
    va_end(ap);
    barFlow(ImGui::CalcTextSize(text).x);
    // On the buttons' baseline.
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(text);
}

int focusZoomButtons(bool oneToOne) {
    int chosen = 0;
    if (focusButton(N_("Fit"))) chosen = 1;
    if (focusButton(N_("Zoom -"))) chosen = 2;
    if (focusButton(N_("Zoom +"))) chosen = 3;
    if (oneToOne && focusButton("1:1")) chosen = 4;
    return chosen;
}

// ---- Stock / Enhanced ----------------------------------------------------------------------------

// What the player's settings show in the game now, of what a viewer covers.
static unsigned lookChosen(unsigned wanted) {
    unsigned on = xgReplaceChosen();
    if ((wanted & LOOK_PORTRAITS) && portraitPackEnabled() && strcmp(portraitPackSelected(), "original") != 0)
        on |= LOOK_PORTRAITS;
    if ((wanted & LOOK_MOVIES) && moviePackEnabled()) on |= LOOK_MOVIES;
    return on & wanted;
}

int look(unsigned wanted) {
    std::string key = lookKey();
    int chosen = st.scripted ? LOOK_STOCK : LOOK_SETTINGS;
    for (auto& l : st.looks)
        if (l.first == key) chosen = l.second;
    if (chosen != LOOK_SETTINGS) return chosen;
    // the first view: as the game draws it with the player's settings (scripts: Stock)
    return lookChosen(wanted) ? LOOK_ENHANCED : LOOK_STOCK;
}

void setLook(int l) {
    std::string key = lookKey();
    if (key.empty()) return;
    for (auto& e : st.looks)
        if (e.first == key) {
            e.second = l;
            return;
        }
    st.looks.push_back({key, l});
}

unsigned lookLibraries(unsigned wanted) {
    if (look(wanted) == LOOK_STOCK) return 0u;
    // the packs the player's settings draw; all installed ones when the settings draw none
    unsigned chosen = lookChosen(wanted) & XG_LOOK_LIBRARIES;
    return chosen ? chosen : wanted & xgReplaceInstalled();
}

bool lookInstalled(unsigned wanted) {
    return (wanted & xgReplaceInstalled()) != 0;
}

int lookCovered(const View* v, unsigned wanted) {
    if (!lookInstalled(wanted)) return LOOK_NO_PACK;
    if (v == nullptr || look(wanted) == LOOK_STOCK) return LOOK_UNKNOWN;
    if (v->replaced() > 0) return LOOK_COVERED;
    return v->replacing() > 0 ? LOOK_UNKNOWN : LOOK_NOT_HERE;
}

static const char* lookNote(unsigned wanted, int covered, const char* none) {
    if (covered == LOOK_NO_PACK) return none != nullptr ? none : N_("No replacement pack installed");
    if (covered == LOOK_NOT_HERE && look(wanted) != LOOK_STOCK) return N_("(no installed pack covers this)");
    return nullptr;
}

void focusLook(unsigned wanted, int covered, const char* none) {
    if (covered != LOOK_NO_PACK) {
        st.lookNow = true;
        st.lookWanted = wanted;
        if (focusButton(lookName(look(wanted)))) lookStep();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tr("Stock or Enhanced (the installed packs): F12, Select"));
    }
    const char* note = lookNote(wanted, covered, none);
    if (note != nullptr) focusText("%s", tr(note));
}

void lookOptions(unsigned wanted, int covered, bool compare, const char* none) {
    if (covered != LOOK_NO_PACK) {
        st.lookNow = true;
        st.lookWanted = wanted;
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(tr("Look"));
        ImGui::SameLine();
        int l = look(wanted);
        if (l == LOOK_COMPARE && !compare) l = LOOK_ENHANCED;
        const char* names[3] = {tr("Stock"), tr("Enhanced"), tr("Compare")};
        ImGui::SetNextItemWidth(ImGui::CalcTextSize(names[1]).x + ImGui::GetFrameHeight() * 2);
        if (ImGui::Combo("##look", &l, names, compare ? 3 : 2)) {
            setLook(l);
            logEvent("look: %s %s", lookKey().c_str(), l == LOOK_STOCK ? "stock" : l == LOOK_ENHANCED ? "enhanced" : "compare");
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tr("Stock or Enhanced (the installed packs): F12, Select"));
    }
    const char* note = lookNote(wanted, covered, none);
    if (note != nullptr) {
        ImGui::PushStyleColor(ImGuiCol_Text, skin::textHint);
        wrappedText("%s", tr(note));
        ImGui::PopStyleColor();
    }
}

bool lookOffered() {
    return st.lookNow || st.lookLast;
}

void lookLabel(const char* label) {
    label = tr(label);
    ImVec2 min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
    float pad = 4.0f * unit();
    ImVec2 size = ImGui::CalcTextSize(label);
    ImVec2 at(min.x + 3 * pad, max.y - size.y - 3 * pad);
    if (at.y < min.y) return;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->PushClipRect(min, max, true);
    dl->AddRectFilled(ImVec2(at.x - pad, at.y - pad), ImVec2(at.x + size.x + pad, at.y + size.y + pad), IM_COL32(24, 26, 40, 230));
    dl->AddText(at, ImGui::GetColorU32(ImGuiCol_Text), label);
    dl->PopClipRect();
}

bool focusZoom(View* v, float actual) {
    int z = focusZoomButtons(actual > 0);
    if (v == nullptr || z == 0) return false;
    if (z == 1) v->fit();
    else if (z == 2) v->setZoom(v->zoom() * 0.8f);
    else if (z == 3) v->setZoom(v->zoom() * 1.25f);
    else v->setZoom(actual);
    return true;
}

// ---- shell.h ----------------------------------------------------------------------------------------

const Device* device() {
    return st.haveDevice ? &st.device : nullptr;
}

PFN_vkVoidFunction vkLoad(const char* name) {
    return st.haveDevice ? loadVk(name, &st.dev) : nullptr;
}

ImGuiContext* context() {
    return st.ctx;
}

} // namespace extras


using namespace extras;

// ---- extras.h ---------------------------------------------------------------------------------------

extern "C" void extrasInit(void) {
    xgSandboxInit();
}

extern "C" int extrasMain(void) {
    run(false);
    int game = st.intoGame;
    st.intoGame = false;
    return game ? 1 : 0;
}

extern "C" int extrasSearchPages(const ExtrasSearchPage** out) {
    static std::vector<ExtrasSearchPage> pages;
    pages.clear();
    for (const HomeEntry& e : homeEntries(true)) {
        if (e.viewer == nullptr) continue;
        pages.push_back({e.id, homeGroupName(homeGroup(e)), e.name, e.blurb, searchKeywords(e.id)});
    }
    for (const auto& link : searchLinks())
        pages.push_back({link.id.c_str(), link.group, link.name, link.blurb, link.keywords});
    if (!netplayBusy()) pages.push_back({"debug-menu", "", homeGroupName(HomeGroup::DebugMenu), debugMenuHint, nullptr});
    // Index the category alone. Saved names and image paths stay in Extras.
    if (!bookmarks(true).items().empty())
        pages.push_back({"bookmarks", "", bookmarksGroup, N_("Open bookmark"), "favorites, favourites"});
    if (out != nullptr) *out = pages.empty() ? nullptr : pages.data();
    return (int)pages.size();
}

extern "C" int extrasOpenFromMenuAt(const char* target) {
    if (!run(true, target)) return -1;
    int game = st.intoGame;
    st.intoGame = false;
    return game;
}

extern "C" int extrasOpenFromMenu(void) {
    return extrasOpenFromMenuAt(nullptr);
}

extern "C" int extrasIsOpen(void) {
    return st.open;
}

extern "C" void extrasRequestClose(void) {
    if (st.open) st.leaving = true;
}

extern "C" void extrasVulkanReady(const UiVulkan* dev) {
    st.dev = *dev;
    st.device.instance = (VkInstance)dev->instance;
    st.device.physical = (VkPhysicalDevice)dev->physical;
    st.device.device = (VkDevice)dev->device;
    st.device.queueFamily = dev->queueFamily;
    st.device.queue = (VkQueue)dev->queue;
    st.haveDevice = true;
}

extern "C" void extrasRecord(void* cmd, int w, int h, int format) {
    if (!st.open || !st.rendered || !st.ready) {
        return;
    }
    ImGuiContext* prev = ImGui::GetCurrentContext();
    ImGui::SetCurrentContext(st.ctx);
    ImDrawData* dd = ImGui::GetDrawData();
    if (dd != nullptr && dd->DisplaySize.x > 0 && dd->DisplaySize.y > 0) {
        if ((VkFormat)format != st.pipelineFormat) {
            if (st.pipelineFormat != VK_FORMAT_UNDEFINED) {
                ((PFN_vkDeviceWaitIdle)loadVk("vkDeviceWaitIdle", &st.dev))((VkDevice)st.dev.device);
            }
            VkFormat f = (VkFormat)format;
            ImGui_ImplVulkan_PipelineInfo pi = {};
            pi.PipelineRenderingCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
            pi.PipelineRenderingCreateInfo.colorAttachmentCount = 1;
            pi.PipelineRenderingCreateInfo.pColorAttachmentFormats = &f;
            ImGui_ImplVulkan_CreateMainPipeline(&pi);
            st.pipelineFormat = f;
        }
        dd->FramebufferScale = ImVec2(w / dd->DisplaySize.x, h / dd->DisplaySize.y);
        ImGui_ImplVulkan_RenderDrawData(dd, (VkCommandBuffer)cmd);
    }
    ImGui::SetCurrentContext(prev);
}

extern "C" void extrasVulkanShutdown(void) {
    extrasJukeboxEnd();
    ImGuiContext* prev = ImGui::GetCurrentContext();
    if (st.ready) {
        ImGui::SetCurrentContext(st.ctx);
        if (st.touchPadList != nullptr) {
            IM_DELETE(st.touchPadList);
            st.touchPadList = nullptr;
        }
        st.bookmarkPicture.reset(); st.pictureKey.clear();
        viewsShutdown();
        menu::refreshTextureList(st.ctx);
        ImGui_ImplVulkan_Shutdown();
        st.ready = false;
    }
    st.haveDevice = false;
    // Extras may never have opened: keep the menu's context for its shutdown.
    if (prev == st.ctx) {
        prev = st.menuCtx != st.ctx ? st.menuCtx : nullptr;
    }
    ImGui::SetCurrentContext(prev);
}
