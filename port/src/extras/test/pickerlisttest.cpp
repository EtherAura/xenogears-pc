// Exercise the extras picker's listing without a display or disc.
#include <filesystem>
#include <fstream>
#ifdef __linux__
#include <errno.h>
#include <sys/inotify.h>
#include <unistd.h>
#endif

#include "../picker.cpp"

static int checks, failures;
#include "test/check.h"

namespace fs = std::filesystem;

// Unused export settings and drawing code on linkers that still resolve them.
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

    printf("picker listing: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
