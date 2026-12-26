// Exercise the browser's real file selection, raw export and manifest without a display or disc.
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
#include "../browser.cpp"

static int checks, failures;
#include "test/check.h"

namespace fs = std::filesystem;

// One entry, with a different table size for each case. Only the bank has bytes to read.
struct XgDisc {
    int bytes = 0, reads = 0;
};
static std::string bank(2048, '\0');
const char* xgDiscRegion(const XgDisc*) { return "US"; }
int xgDiscNumber(const XgDisc*) { return 1; }
int xgDiscFileEntry(const XgDisc*, int dir, int file) { return dir == 1 && file == 1 ? 0 : -1; }
XgEntry xgDiscEntry(const XgDisc* d, int) { return {1, d->bytes}; }
uint8_t* xgDiscReadEntry(XgDisc* d, int, int* size) {
    ++d->reads;
    if (d->bytes != (int)bank.size()) return nullptr;
    auto* data = (uint8_t*)malloc(bank.size());
    if (data) memcpy(data, bank.data(), bank.size());
    *size = d->bytes;
    return data;
}

XgKind xgIdentify(const uint8_t*, int size) { return size ? XG_KIND_WDS : XG_KIND_EMPTY; }
int xgLzssCheck(const uint8_t*, int, int*) { return 0; }
int xgTimParse(const uint8_t*, int, XgTim*) { return 0; }
int xgTimRun(const uint8_t*, int, int*, int) { return 0; }
int xgTimClutCount(const XgTim*) { return 0; }
void xgTimDecode(const XgTim*, int, int, uint32_t*) {}
int xgBundleParse(const uint8_t*, int, XgBundle*) { return 0; }
int xgBundleMember(const uint8_t*, int, const XgBundle*, int, int*) { return -1; }
int xgFieldArchiveParse(const uint8_t*, int, XgFieldArchive*) { return 0; }

static std::string bin, manifest;
static std::string contents(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

static struct {
    int recorded, exported;
    bool readyAtRecord, readyAtStatus;
    std::string error;
} messages;

namespace extras {
View::~View() = default;
std::string exportPath(const char*) { return bin; }

ExportSource exportSource(XgDisc* d, int dir, int file, const char* role, int, int, std::vector<int>) {
    ++messages.recorded;
    messages.readyAtRecord = fs::exists(bin) && !fs::exists(bin + ".part") &&
                             contents(bin) == (d->bytes ? bank : "");
    ExportSource s;
    s.image = "synthetic";
    s.disc = xgDiscNumber(d);
    s.directory = dir;
    s.file = file;
    s.entry = xgDiscFileEntry(d, dir, file);
    s.bytes = d->bytes;
    s.role = role;
    return s;
}

void status(const char* fmt, ...) {
    if (strcmp(fmt, "Exported %s") != 0) return;
    ++messages.exported;
    messages.readyAtStatus = contents(manifest).find("\"viewer\": \"browser\"") != std::string::npos;
}
void error(const char* fmt, ...) {
    char text[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof(text), fmt, ap);
    va_end(ap);
    messages.error = text;
}
} // namespace extras

static void prepare(bool prior) {
    if (prior) {
        std::ofstream(bin, std::ios::binary) << "old data";
        std::ofstream(manifest, std::ios::binary) << "old manifest";
    } else {
        fs::remove(bin);
        fs::remove(manifest);
    }
    messages = {};
}

static void refused(bool prior, const char* reason, int records = 0) {
    EXPECTF(messages.error.find(reason) != std::string::npos, "expected %s", reason);
    EXPECT(messages.recorded == records && messages.exported == 0);
    EXPECTF(prior ? contents(bin) == "old data" : !fs::exists(bin), "%s BIN now has %zu bytes",
            prior ? "existing" : "fresh", contents(bin).size());
    EXPECT(prior ? contents(manifest) == "old manifest" : !fs::exists(manifest));
    EXPECT(!fs::exists(bin + ".part") && !fs::exists(manifest + ".tmp") && !fs::exists(bin + ".previous"));
}

static void saved(const std::string& expected) {
    prepare(true);
    exportRaw();
    EXPECT(messages.error.empty());
    EXPECT(messages.recorded == 1 && messages.readyAtRecord);
    EXPECT(messages.exported == 1 && messages.readyAtStatus);
    EXPECT(fs::exists(bin) && contents(bin) == expected);
    EXPECT(contents(manifest).find("\"bytes\": " + std::to_string(expected.size())) != std::string::npos);
    EXPECT(!fs::exists(bin + ".part") && !fs::exists(manifest + ".tmp") && !fs::exists(bin + ".previous"));
}

int main(int argc, char** argv) {
    CHECK(argc == 2);
    bin = (fs::path(argv[1]) / "asset.bin").string();
    manifest = bin + ".manifest.json";
    XgDisc image;
    State state;
    S = &state;
    S->discs.push_back({&image, "synthetic"});
    Args raw;
    CHECK(readArgs(verb::exportAs(exportIds).args, "raw", raw));

    image.bytes = MAX_READ + 2048;
    CHECK(openFile(1, 1));
    EXPECT(image.reads == 0);
    for (bool prior : {false, true}) {
        prepare(prior);
        EXPECT(!exportVerb(raw));
        refused(prior, "too large");
    }

    for (size_t i = 0; i < bank.size(); ++i) bank[i] = (char)i;
    image.bytes = (int)bank.size();
    CHECK(openFile(1, 1));
    EXPECT(image.reads == 1);
#ifndef _WIN32
    // The write can fit in stdio's buffer, but flushing it on close cannot succeed.
    struct rlimit savedLimit;
    CHECK(getrlimit(RLIMIT_FSIZE, &savedLimit) == 0);
    auto limit = savedLimit;
    limit.rlim_cur = 1024;
    for (bool prior : {false, true}) {
        prepare(prior);
        auto previous = signal(SIGXFSZ, SIG_IGN);
        CHECK(previous != SIG_ERR);
        bool limited = setrlimit(RLIMIT_FSIZE, &limit) == 0;
        bool taken = limited && exportVerb(raw);
        bool restored = setrlimit(RLIMIT_FSIZE, &savedLimit) == 0;
        CHECK(signal(SIGXFSZ, previous) != SIG_ERR);
        CHECK(limited && restored);
        EXPECT(!taken);
        refused(prior, "Cannot write");
    }
#endif
    // A competing writer already owns the temporary path.
    prepare(true);
    std::ofstream(bin + ".part", std::ios::binary) << "in use";
    EXPECT(!exportVerb(raw));
    EXPECT(contents(bin + ".part") == "in use");
    fs::remove(bin + ".part");
    refused(true, "Cannot write");

    // The BIN was replaced, but the manifest cannot be written.
    for (bool prior : {false, true}) {
        prepare(prior);
        CHECK(fs::create_directory(manifest + ".tmp"));
        EXPECT(!exportVerb(raw));
        EXPECT(messages.readyAtRecord);
        CHECK(fs::remove(manifest + ".tmp"));
        refused(prior, "Cannot write", 1);
    }

    saved(bank);

    image.bytes = 0;
    CHECK(openFile(1, 1));
    EXPECT(image.reads == 1);
    saved("");
    printf("browser raw export: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
