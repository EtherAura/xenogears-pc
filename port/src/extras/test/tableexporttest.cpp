// Exercise the Tables viewer's exports with synthetic rows and no display or disc.
#include <filesystem>
#include <fstream>
#include <iterator>
#ifndef _WIN32
#include <signal.h>
#include <sys/resource.h>
#endif

#include "../viewer.h"
#undef XG_EXTRAS_VIEWER
#define XG_EXTRAS_VIEWER(v) // Leave the viewer unregistered so the unused UI can be dropped.
#include "../tablesview.cpp"

static int checks, failures;
#include "test/check.h"

namespace fs = std::filesystem;

// The tables are already built, but table() also links the disc readers.
int xgFieldCount() { return 0; }
const char* xgFieldName(int) { return ""; }
const int* xgTablesFieldExits(int) { static const int none[] = {-1}; return none; }
int xgTablesFieldHops(int) { return -1; }
int xgStoryCount() { return 0; }
int xgStoryChapterCount() { return 0; }
const char* xgStoryChapterName(int) { return ""; }
int xgStoryChapterStart(int) { return 0; }
int xgWorldPlaceCount() { return 0; }
const char* xgWorldPlaceName(int) { return ""; }
int xgWorldPlaceField(int) { return -1; }
int xgMusicCount() { return 0; }
int xgMusicGet(int, XgMusicInfo*) { return 0; }
int xgTablesSfxNamed(int, int*, int*, const char**) { return 0; }
int xgSfxReverb(int, XgReverb*) { return 0; }
int xgBattleEffectCount() { return 0; }
int xgBattleEffectGet(int, XgBattleEffect*) { return 0; }
int xgAnimRates(int, int, XgRates*) { return 0; }
double xgVsyncRate() { return 0; }

const char* l10nPlain(const char* text) {
    const char* end = strchr(text, L10N_CONTEXT_END[0]);
    return end ? end + 1 : text;
}

static std::string folder;
static std::string contents(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

static struct {
    int statuses, errors;
    bool completed, lastError;
    char last[1024];
} messages;

namespace extras {
const char* exportDir() { return folder.c_str(); }
std::string exportPath(const char* name) { return (fs::path(folder) / name).string(); }

void status(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(messages.last, sizeof(messages.last), fmt, ap);
    va_end(ap);
    ++messages.statuses;
    messages.lastError = false;
    if (strstr(messages.last, "Exported every table")) messages.completed = true;
}
void error(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(messages.last, sizeof(messages.last), fmt, ap);
    va_end(ap);
    ++messages.errors;
    messages.lastError = true;
}
} // namespace extras

int main(int argc, char** argv) {
    CHECK(argc == 2);
    folder = argv[1];
    fs::create_directories(fs::path(folder) / "us1/tables");
    State state;
    S = &state;
    S->region = "US";
    std::string files[P_COUNT];
    for (int p = 0; p < P_COUNT; ++p) {
        files[p] = extras::exportPath(fmt("us1/tables/%s.tsv", pages[p].id).c_str());
        S->built[p] = true;
        S->tables[p].head = {"Page"};
        if (p != P_COMPARE) S->tables[p].rows = {{pages[p].id}};
    }
    Table& t = S->tables[P_STORY];
    t.head = {"Id", NC_("sound", "Effect")};
    t.rows = {{"1", "First"}, {"2", "Second"}};
    const std::string& story = files[P_STORY];
    const std::string expected = "Id\tEffect\n1\tFirst\n2\tSecond\n";
    const std::string prior = "Progress\tChapter\n1\tPrevious\n2\tAnother\n";
    EXPECT(exportPage(P_STORY));
    EXPECT(contents(story) == expected);
    EXPECT(!fs::exists(story + ".part"));
    EXPECT(messages.errors == 0 && messages.statuses == 1 && messages.last == "Exported " + story);

#ifndef _WIN32
    struct rlimit saved;
    CHECK(getrlimit(RLIMIT_FSIZE, &saved) == 0);
    auto limit = saved;
    limit.rlim_cur = 12;
    // The small table fits in stdio's buffer until close. The long one must flush while writing.
    for (bool large : {false, true}) {
        if (large) t.rows.resize(BUFSIZ, {"3", "More rows"});
        for (bool existing : {false, true}) {
            if (existing) std::ofstream(story, std::ios::binary) << prior;
            else fs::remove(story);
            messages = {};
            auto previous = signal(SIGXFSZ, SIG_IGN);
            CHECK(previous != SIG_ERR);
            bool limited = setrlimit(RLIMIT_FSIZE, &limit) == 0;
            bool ok = limited && exportPage(P_STORY);
            bool restored = setrlimit(RLIMIT_FSIZE, &saved) == 0;
            CHECK(signal(SIGXFSZ, previous) != SIG_ERR);
            CHECK(limited && restored);
            EXPECTF(!ok, "%s failure reported success", large ? "write" : "close");
            EXPECT(messages.lastError && strstr(messages.last, "Cannot write"));
            EXPECT(messages.statuses == 0);
            EXPECTF(existing ? contents(story) == prior : !fs::exists(story), "%s TSV now has %zu bytes",
                    existing ? "existing" : "fresh", contents(story).size());
            EXPECT(!fs::exists(story + ".part"));
        }
    }
    t.rows.resize(2);
#endif

    // Only the story page is blocked. Later pages must finish without hiding the error.
    std::ofstream(story, std::ios::binary) << prior;
    std::ofstream(story + ".part", std::ios::binary) << "in use";
    messages = {};
    EXPECT(!exportVerb({"all"}));
    EXPECT(!messages.completed);
    EXPECT(messages.errors == 1 && messages.lastError && strstr(messages.last, "story.tsv"));
    EXPECT(contents(story) == prior);
    EXPECT(contents(story + ".part") == "in use");
    EXPECT(!fs::exists(files[P_COMPARE]));
    for (int p = 0; p < P_COMPARE; ++p) {
        if (p != P_STORY) EXPECT(contents(files[p]) == std::string("Page\n") + pages[p].id + "\n");
    }

    CHECK(fs::remove(story + ".part"));
    S->tables[P_COMPARE].rows = {{"compare"}};
    messages = {};
    EXPECT(exportVerb({"all"}));
    EXPECT(messages.errors == 0 && messages.last == "Exported every table to " + folder);
    EXPECT(contents(story) == expected);
    EXPECT(contents(files[P_COMPARE]) == "Page\ncompare\n");
    printf("table export: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
