// Exercise the extras picker's listing and navigation without a display or disc.
#include <filesystem>
#include <fstream>
#ifdef __linux__
#include <errno.h>
#include <sys/inotify.h>
#include <unistd.h>
#endif

#include "../picker.cpp"
#include "imgui_internal.h"

static int checks, failures;
#include "test/check.h"

namespace fs = std::filesystem;

// Export settings and UI services outside the picker.
char* userFolder() { return nullptr; }
const char* settingsGet(const char*) { return nullptr; }
void settingsDescribe(const char*, const char*) {}
int settingsSetPath(const char*, const char*) { return 1; }
int settingsSave() { return 0; }
const char* l10nText(const char* text) { return text; }
void skin::frameWindow(bool) {}
float extras::unit() { return 1; }
void extras::sound(int) {}
void extras::error(const char*, ...) {}

static void expectEntries(std::initializer_list<extras::Entry> expected) {
    const auto& entries = extras::pk.entries;
    std::string names;
    for (const auto& e : entries) {
        if (!names.empty()) names += " ";
        names += e.name;
        if (e.folder) names += "/";
    }
    auto same = [](const extras::Entry& a, const extras::Entry& b) {
        return a.name == b.name && a.folder == b.folder;
    };
    EXPECTF(std::equal(entries.begin(), entries.end(), expected.begin(), expected.end(), same),
            "got %s", names.c_str());
}

#ifdef __linux__
// Drain each listing's events. An open of the watched folder itself has no name.
static bool childOpened(int fd) {
    bool opened = false;
    alignas(inotify_event) char buf[4096];
    ssize_t n;
    while ((n = read(fd, buf, sizeof(buf))) > 0) {
        for (ssize_t pos = 0; pos < n;) {
            const auto* event = reinterpret_cast<const inotify_event*>(buf + pos);
            if (event->len == 0 && (event->mask & IN_OPEN)) opened = true;
            pos += sizeof(*event) + event->len;
        }
    }
    EXPECT(n == -1 && errno == EAGAIN);
    return opened;
}
#endif

static void navigate(const fs::path& root, bool pad) {
    ImGuiContext& g = *ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(640, 480);
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
    io.Fonts->Build();

    const ImGuiKey up = pad ? ImGuiKey_GamepadDpadUp : ImGuiKey_UpArrow;
    const ImGuiKey down = pad ? ImGuiKey_GamepadDpadDown : ImGuiKey_DownArrow;
    const ImGuiKey confirm = pad ? ImGuiKey_GamepadFaceDown : ImGuiKey_Enter;
    const fs::path child = root / "child";
    ImGuiWindow* picker = nullptr;
    std::string chosen;
    auto frame = [&] {
        ImGui::NewFrame();
        ImGui::Begin("##extras");
        ImGui::Button("Browse");
        bool picked = extras::picker("nav", &chosen);
        ImGui::End();
        ImGui::EndFrame();
        return picked;
    };
    auto tap = [&](ImGuiKey key) {
        io.AddKeyEvent(key, true);
        bool picked = frame();
        io.AddKeyEvent(key, false);
        EXPECT(!frame()); // A choice must not be delivered again on release.
        return picked;
    };
    auto expectTop = [&] {
        EXPECT(!frame());
        EXPECT(!frame());
        EXPECTF(picker && g.NavWindow && g.NavWindow->ParentWindow == picker &&
                    g.NavWindow->ChildId == picker->GetID("##entries") && g.NavId && extras::pk.selected == 0,
                "%s focus in %s", pad ? "gamepad" : "keyboard", g.NavWindow ? g.NavWindow->Name : "none");
    };
    auto open = [&](bool folders) {
        chosen.clear();
        extras::openPicker("nav", "Test", child.string().c_str(), ".cue;.bin", folders);
        EXPECT(!frame());
        picker = ImGui::FindWindowByName("##picker");
        EXPECT(picker && ImGui::IsWindowAbove(picker, ImGui::FindWindowByName("##extras")));
        expectTop();
    };

    extras::cancelPicker();
    EXPECT(!frame()); // The page behind the picker starts with focus.
    open(false);
    EXPECT(!tap(up));
    EXPECT(!tap(confirm));
    EXPECT(picker && g.ActiveId == picker->GetID("##path"));
    io.AddInputCharactersUTF8(root.string().c_str());
    EXPECT(!frame());
    EXPECT(extras::pk.typed == root.string());
    EXPECT(!tap(ImGuiKey_Enter));
    EXPECT(extras::pk.folder == root.string());
    expectTop();
    EXPECT(!tap(down));
    EXPECT(extras::pk.selected == 1);
    EXPECT(!tap(confirm));
    EXPECT(extras::pk.folder == child.string());
    expectTop();
    EXPECT(!tap(down)); // grand
    EXPECT(!tap(down)); // in.bin
    EXPECT(tap(confirm));
    EXPECT(chosen == (child / "in.bin").string());
    EXPECT(!extras::pickerOpen());

    // Step past the last row to each footer, then across to Cancel.
    auto footer = [&](bool folders) {
        open(folders);
        EXPECT(!tap(down)); // grand
        if (!folders) EXPECT(!tap(down)); // in.bin
        EXPECT(!tap(down));
        EXPECT(picker && g.NavWindow == picker && g.NavId == picker->GetID(folders ? "Use this folder" : "Open"));
    };
    footer(false);
    EXPECT(tap(confirm));
    EXPECT(chosen == (child / "in.bin").string());
    footer(true);
    EXPECT(tap(confirm));
    EXPECT(chosen == child.string());
    footer(true);
    EXPECT(!tap(pad ? ImGuiKey_GamepadDpadRight : ImGuiKey_RightArrow));
    EXPECT(!tap(confirm));
    EXPECT(!extras::pickerOpen());
    open(false);
    EXPECT(!tap(pad ? ImGuiKey_GamepadFaceRight : ImGuiKey_Escape));
    EXPECT(!extras::pickerOpen());
    ImGui::DestroyContext();
}

int main(int argc, char** argv) {
    CHECK(argc == 2);
    fs::path root(argv[1]), child = root / "child";
    CHECK(fs::create_directories(child / "grand"));
    CHECK(fs::create_directory(root / ".hidden"));
    for (const char* name : {"child/in.bin", "child/grand/deep.cue", "child/.secret.cue",
                             ".hidden.cue", "ok.CUE", "Wrong.txt"}) {
        CHECK(std::ofstream(root / name).good());
    }

#ifdef __linux__
    int fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    CHECK(fd >= 0);
    CHECK(inotify_add_watch(fd, child.c_str(), IN_OPEN) >= 0);
#endif
    extras::openPicker("test", "Test", argv[1], ".cue;.bin", true);
    expectEntries({{"..", true}, {"child", true}});
#ifdef __linux__
    EXPECT(!childOpened(fd));
#endif
    extras::openPicker("test", "Test", argv[1], ".cue;.bin", false);
    expectEntries({{"..", true}, {"child", true}, {"ok.CUE", false}});
#ifdef __linux__
    EXPECT(!childOpened(fd));
#endif
    extras::list(extras::join(extras::pk.folder, "child"));
    expectEntries({{"..", true}, {"grand", true}, {"in.bin", false}});
#ifdef __linux__
    EXPECT(childOpened(fd));
    CHECK(close(fd) == 0);
#endif

    // All extensions, with each group sorted regardless of case.
    CHECK(fs::create_directory(root / "Zoo"));
    extras::openPicker("test", "Test", argv[1], "", false);
    expectEntries({{"..", true}, {"child", true}, {"Zoo", true}, {"ok.CUE", false}, {"Wrong.txt", false}});
    extras::list((root / "missing").string());
    expectEntries({{"..", true}});

    navigate(root, false);
    navigate(root, true);

    printf("picker listing: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
