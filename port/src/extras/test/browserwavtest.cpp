// The asset browser's WAV exports, with synthetic banks and no display, disc or audio device.
#include <filesystem>
#include <fstream>
#include <iterator>

#include "../viewer.h"
#undef XG_EXTRAS_VIEWER
#define XG_EXTRAS_VIEWER(v) // Leave the viewer unregistered so the unused UI can be dropped.
#include "../browser.cpp"

static int checks, failures;
#include "test/check.h"

namespace fs = std::filesystem;

// 01/002 holds A followed by B, also exposed as a member. 01/003 holds B alone.
struct XgDisc { int number; };
static constexpr int bankSize = 128;
static void bank(uint8_t* data, char id) {
    memcpy(data, "wds ", 4);
    data[0x1c] = 4; // last preset
    data[0x20] = id;
}
const char* xgDiscRegion(const XgDisc*) { return "US"; }
int xgDiscNumber(const XgDisc* d) { return d->number; }
int xgDiscDirFiles(const XgDisc*, int dir) { return dir == 1 ? 4 : 0; }
int xgDiscFileEntry(const XgDisc*, int dir, int file) {
    if (dir == 4 && file == 0xb8) return 2; // expose the same pair as a field archive
    return dir == 1 && file >= 2 && file <= 4 ? file : -1;
}
XgEntry xgDiscEntry(const XgDisc*, int index) { return {index, index == 2 ? 2 * bankSize : bankSize}; }
uint8_t* xgDiscReadEntry(XgDisc* d, int index, int* size) {
    *size = xgDiscEntry(d, index).size;
    auto* data = (uint8_t*)calloc(1, 2048);
    if (!data) return nullptr;
    if (index == 4) {
        memcpy(data, "seds", 4);
        data[0x16] = 'B';
    } else {
        if (index == 2) bank(data, 'A');
        bank(data + *size - bankSize, 'B');
    }
    return data;
}
uint8_t* xgDiscReadSectors(XgDisc* d, int lba, int) {
    int size;
    return xgDiscReadEntry(d, lba, &size);
}

XgKind xgIdentify(const uint8_t* data, int) {
    return memcmp(data, "wds ", 4) == 0 ? XG_KIND_WDS : XG_KIND_SEDS;
}
int xgTimParse(const uint8_t*, int, XgTim*) { return 0; }
int xgTimRun(const uint8_t*, int, int*, int) { return 0; }
int xgTimClutCount(const XgTim*) { return 0; }
void xgTimDecode(const XgTim*, int, int, uint32_t*) {}
int xgBundleParse(const uint8_t*, int size, XgBundle* b) {
    b->count = size == 2 * bankSize ? 1 : 0;
    return b->count;
}
int xgBundleMember(const uint8_t*, int, const XgBundle*, int, int* size) {
    *size = bankSize;
    return bankSize;
}
int xgFieldArchiveParse(const uint8_t*, int size, XgFieldArchive* a) {
    if (size != 2 * bankSize) return 0;
    a->section[0] = {bankSize, bankSize, bankSize};
    return 1;
}
const char* xgFieldSectionName(int) { return "synthetic"; }
int xgLzssCheck(const uint8_t*, int, int*) { return 0; }
uint8_t* xgLzssDecompress(const uint8_t* data, int size, int* outSize) {
    if (size < bankSize) return nullptr;
    auto* out = (uint8_t*)malloc(bankSize);
    if (out) memcpy(out, data + size - bankSize, bankSize);
    *outSize = bankSize;
    return out;
}

// A single stereo frame identifies both the bank and the sound played.
int xgWdsBank(const uint8_t* data, int) { return data[0x20]; }
int xgSedsEffects(const uint8_t* data, int, int* id) { *id = data[0x16]; return 5; }
int xgPreviewSample(const uint8_t* data, int size, int n, int, int, int16_t* out, int) {
    if (n < 0 || n > data[0x1c]) return 0;
    out[0] = xgWdsBank(data, size);
    out[1] = n;
    return 1;
}
int xgPreviewEffect(const uint8_t*, int, const uint8_t* data, int size, int n, int16_t* out, int) {
    if (xgWdsBank(data, size) != 'B') return 0;
    out[0] = 'E';
    out[1] = n;
    return 1;
}
void xgPreviewPlay(const int16_t*, int) {}

static fs::path scratch;
static std::string requested, message;
static Args wav;
namespace extras {
View::~View() = default;
std::string exportPath(const char* name) {
    requested = name;
    return (scratch / name).generic_string();
}
ExportSource exportSource(XgDisc* d, int dir, int file, const char* role, int, int, std::vector<int> members) {
    ExportSource s;
    s.image = "synthetic";
    s.disc = xgDiscNumber(d);
    s.directory = dir;
    s.file = file;
    s.entry = xgDiscFileEntry(d, dir, file);
    s.role = role;
    s.members = members;
    return s;
}
void status(const char*, ...) {}
void error(const char* fmt, ...) {
    char text[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof(text), fmt, ap);
    va_end(ap);
    message = text;
}
} // namespace extras

static std::string contents(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

static void refused(const std::string& name, bool prior = false) {
    auto path = scratch / name, manifest = scratch / (name + ".manifest.json");
    if (prior) {
        std::ofstream(path, std::ios::binary) << "old WAV";
        std::ofstream(manifest, std::ios::binary) << "old manifest";
    }
    requested.clear();
    message.clear();
    exportVerb(wav);
    EXPECTF(message == "Play a sound first", "%s: got '%s'", name.c_str(), message.c_str());
    EXPECTF(requested.empty(), "requested %s", requested.c_str());
    EXPECTF(prior ? contents(path) == "old WAV" : !fs::exists(path), "%s", name.c_str());
    EXPECTF(prior ? contents(manifest) == "old manifest" : !fs::exists(manifest), "%s", name.c_str());
}

static void saved(const std::string& name, int file, char sample, int sound, const char* members = "[]") {
    requested.clear();
    message.clear();
    EXPECT(exportVerb(wav));
    EXPECTF(message.empty(), "%s", message.c_str());
    EXPECT(requested == name);
    auto bytes = contents(scratch / name);
    const std::string frame{sample, 0, (char)sound, 0};
    EXPECT(bytes.size() == 48 && bytes.substr(44) == frame);
    auto json = contents(scratch / (name + ".manifest.json"));
    EXPECT(json.find(name + "\"") != std::string::npos);
    EXPECT(json.find("\"directory\": 1, \"file\": " + std::to_string(file) + ",") != std::string::npos);
    EXPECT(json.find("\"sound\": \"" + std::to_string(sound) + "\"") != std::string::npos);
    EXPECT(json.find(std::string("\"members\": ") + members) != std::string::npos);
}

int main(int argc, char** argv) {
    CHECK(argc == 2);
    scratch = argv[1];
    fs::create_directories(scratch / "us1");
    fs::create_directories(scratch / "us2");
    XgDisc first{1}, second{2};
    State state;
    S = &state;
    S->discs = {{&first, "first"}, {&second, "second"}};
    CHECK(readArgs(verb::exportAs(exportIds).args, "wav", wav));

    for (bool prior : {false, true}) {
        CHECK(openFile(1, 2));
        play(3);
        CHECK(openFile(1, 3));
        refused("us1/01_003_0.wav", prior);
    }
    play(2);
    saved("us1/01_003_2.wav", 3, 'B', 2);
    play(99); // no frames
    refused("us1/01_003_99.wav");

    // Opening a member resets the number. Back must not relabel the parent's preset as zero.
    CHECK(openFile(1, 2));
    play(3);
    saved("us1/01_002_3.wav", 2, 'A', 3);
    CHECK(openMember(0));
    refused("us1/01_002_m0_0.wav");
    CHECK(upVerb({}));
    refused("us1/01_002_0.wav");

    CHECK(openMember(0));
    play(4);
    saved("us1/01_002_m0_4.wav", 2, 'B', 4, "[0]");
    CHECK(upVerb({}));
    refused("us1/01_002_4.wav");

    play(1);
    CHECK(lzssVerb({}));
    refused("us1/01_002_lzss_0.wav");
    CHECK(openFile(4, 0xb8));
    play(1);
    CHECK(openSection(0));
    refused("us1/04_0b8_s0_0.wav");

    CHECK(openFile(1, 4));
    play(3);
    saved("us1/01_004_3.wav", 4, 'E', 3);
    selectDisc(1);
    CHECK(openFile(1, 4));
    refused("us2/01_004_0.wav");
    printf("browser WAV export: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
