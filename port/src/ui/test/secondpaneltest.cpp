// Two made-up disc files: a font with a different pattern per glyph, and
// a menu with just the frame. No window, graphics device or menu context.
#include "ui/secondpanel.h"
#include "ui/assets.h"
#include "ui/l10n.h"
#include "test/env.h"

#include <algorithm>
#include <cstring>
#include <vector>

extern "C" {
#include "cd/cd_internal.h"
#include "gpu/menu_art.h"
const uint8_t* textureMenuCel(int, int, int, int, int, const uint8_t*, int, int*) { return nullptr; }
#include "system/gamedata.h"
#include "system/settings.h"
}

static int checks;
#include "test/check.h"

using Bytes = std::vector<uint8_t>;
static Bytes font, menu;
static int reads;

static void put16(Bytes& out, unsigned value) {
    out.push_back((uint8_t)value);
    out.push_back((uint8_t)(value >> 8));
}

static void put32(Bytes& out, unsigned value) {
    put16(out, value);
    put16(out, value >> 16);
}

// LZSS literals only.
static Bytes pack(const Bytes& data) {
    Bytes out;
    put32(out, (unsigned)data.size());
    for (size_t i = 0; i < data.size(); i++) {
        if (i % 8 == 0) out.push_back(0);
        out.push_back(data[i]);
    }
    return out;
}

static Bytes makeFont(bool jp) {
    Bytes data;
    for (int n : {0, 14, jp ? 0xf8 : 0xfe, 0, jp ? 63 : 81, 0, 0x10}) put16(data, n);
    for (int g = 0; g < (jp ? 1786 : 299); g++) {
        // Space is blank. Each other glyph has a vertical stroke and its number in dots.
        for (int r = 0; r < 11; r++) put16(data, g ? 0x80 | ((g >> r) & 1) << 3 : 0);
    }
    return pack(data);
}

static Bytes makeMenu() {
    Bytes pictures;
    // A bundle of one TIM: CLUT, then 48 x 16 4-bit texels.
    for (int n : {1, 8, 0x10, 8, 20}) put32(pictures, n);
    for (int n : {272, 508, 4, 1, 0, 31, 31 << 5, 0x8000 | 31 << 10}) put16(pictures, n);
    put32(pictures, 12 + 12 * 16 * 2);
    for (int n : {448, 132, 12, 16}) put16(pictures, n);
    for (int y = 0; y < 16; y++) {
        for (int x = 0; x < 48; x += 4) {
            int index = x < 16 ? 1 : x < 32 ? 2 : y < 8 ? 3 : 0;
            put16(pictures, index * 0x1111);
        }
    }
    Bytes images = pack(pictures), sprites = pack({1, 0, 0, 0, 8, 0, 0, 0});
    Bytes out;
    for (unsigned n : {3u, 16u, 16u, 16u + (unsigned)images.size()}) put32(out, n);
    out.insert(out.end(), images.begin(), images.end());
    out.insert(out.end(), sprites.begin(), sprites.end());
    return out;
}

extern "C" {
int cdDiscSectorCount(void) { return 200; }
int driveImageIndex(uint8_t* table, uint8_t* dirs) {
    memset(table, 0, CD_FILE_TABLE_BYTES);
    memset(dirs, 0, CD_DIRECTORY_BYTES);
    dirs[1 * 2] = 1;
    dirs[0x10 * 2] = 7;
    table[5 * 7] = 100; // directory 1 file 6
    table[6 * 7] = 150; // directory 0x10 file 1
    for (int i = 0; i < 4; i++) {
        table[5 * 7 + 3 + i] = (uint8_t)(font.size() >> (8 * i));
        table[6 * 7 + 3 + i] = (uint8_t)(menu.size() >> (8 * i));
    }
    return 1;
}
int cdReadRawSector(int lba, uint8_t* out) {
    reads++;
    const Bytes& file = lba < 150 ? font : menu;
    size_t at = (size_t)(lba - (lba < 150 ? 100 : 150)) * 2048;
    if (at >= file.size()) return 0;
    memset(out, 0, CD_RAW_SECTOR);
    memcpy(out + 24, file.data() + at, std::min<size_t>(2048, file.size() - at));
    return 1;
}
int cdReadImageIndex(CdDisc*, int, CdImageInfo*, uint8_t*, uint8_t*, char*, size_t) { return 0; }
CdDisc* discOpen(const char*) { return nullptr; }
int discRead(CdDisc*, int, uint8_t*) { return 0; }
void discClose(CdDisc*) {}
const char* cdSwapPath(int) { return nullptr; }
int cdVerifyImage(const char*, CdImageInfo*, char*, size_t) { return 0; }
int portDataLoad(const char*, char*, size_t) { return 0; }
void uiGameFontColors(uint16_t* body, uint16_t* outline) {
    *body = 0x7fff;
    *outline = 0x4000;
}
}
namespace skin {
bool native() { return false; } // settings never opened
}

constexpr int W = 320, H = 224;
constexpr uint32_t dark = 0xff101010;
using Picture = std::vector<uint32_t>;

// Place all the expected ink without clipping. Each non-space must have
// a body, and even the last letter's outline must clear the frame.
static int expectLine(Picture& expected, int y, const char* text) {
    struct Glyph {
        uint8_t pixels[13][14];
        int advance;
    };
    std::vector<Glyph> glyphs;
    int width = 0;
    while (*text) {
        uint32_t c = SDL_StepUTF8(&text, nullptr);
        Glyph& g = glyphs.emplace_back();
        CHECK(assets::fontGlyph(assets::fontCode(c), g.pixels, &g.advance));
        CHECK(c == ' ' || memchr(g.pixels, 1, sizeof g.pixels));
        width += g.advance;
    }
    int pen = (W - width) / 2;
    for (const Glyph& g : glyphs) {
        for (int r = 0; r < 13; r++) {
            for (int col = 0; col < 14; col++) {
                int index = g.pixels[r][col];
                if (!index) continue;
                int x = pen + col - 1;
                CHECK(x >= 16 && x < W - 16);
                expected[(y + r) * W + x] = index == 1 ? 0xffffffff : assets::rgba(0x4000, false);
            }
        }
        pen += g.advance;
    }
    return 0;
}

static bool scaled(const Picture& small, const Picture& big) {
    for (int y = 0; y < H * 4; y++) {
        for (int x = 0; x < W * 4; x++) {
            if (big[y * W * 4 + x] != small[(y / 4) * W + x / 4]) return false;
        }
    }
    return true;
}

int main(int argc, char** argv) {
    CHECK(argc == 2);
    CHECK(testSetEnv("XG_SETTINGS", "none") == 0);
    CHECK(testSetEnv("XG_LANG_DIR", "none") == 0);
    settingsSet("menu_jp_disc", "none");
    font = makeFont(!strcmp(argv[1], "JP"));
    Picture frame(W * H), small(W * H), big(W * H * 16);
    SecondPanelValues maximum{99, 59, 59, 9999999};
    secondPanelLoad(); // font alone
    CHECK(!secondPanelReady());
    secondPanelDraw(small.data(), 1, &maximum);
    CHECK(small == Picture(W * H, dark));
    menu = makeMenu();
    secondPanelLoad();
    CHECK(secondPanelReady() && reads > 0);
    int loaded = reads;
    CHECK(assets::load() && reads == loaded); // what a later menu opening does
    secondPanelDraw(frame.data(), 1, nullptr);
    CHECK(frame[0] == dark && frame[W - 1] == dark);
    CHECK(frame[15 * W] == 0xff870808 && frame[(H - 16) * W + W - 1] == 0xff870808);
    CHECK(frame[W / 2] == 0xff0000ff && frame[(H - 1) * W + W / 2] == 0xff0000ff);
    CHECK(frame[H / 2 * W] == 0xff00ff00 && frame[H / 2 * W + W - 1] == 0xff00ff00);
    for (int y = 16; y < H - 16; y++) {
        for (int x = 16; x < W - 16; x++) CHECK(frame[y * W + x] == dark);
    }

    CHECK(l10nLanguageCount() >= 11);
    Uint64 elapsed = 0;
    int count = 0;
    for (int i = 0; i < l10nLanguageCount(); i++) {
        l10nSetLanguage(i);
        CHECK(l10nLanguage() == i);
        const char* time = tr("Play time %u:%02u:%02u");
        const char* money = tr("Money %d G");
        if (i) {
            CHECK(strcmp(time, "Play time %u:%02u:%02u"));
            CHECK(strcmp(money, "Money %d G"));
        }
        if (!strcmp(l10nLanguageCode(i), "ja")) CHECK(!strcmp(money, "所持金 %d G"));
        for (SecondPanelValues values : {SecondPanelValues{}, maximum}) {
            char a[128], b[128];
            snprintf(a, sizeof a, time, values.hours, values.minutes, values.seconds);
            snprintf(b, sizeof b, money, values.money);
            CHECK(strstr(a, values.hours ? "99:59:59" : "0:00:00"));
            CHECK(strstr(b, values.money ? "9999999 G" : "0 G"));
            Picture expected = frame;
            CHECK(expectLine(expected, 93, a) == 0);
            CHECK(expectLine(expected, 118, b) == 0);
            secondPanelDraw(small.data(), 1, &values);
            CHECK(small == expected);
            Uint64 start = SDL_GetTicksNS();
            secondPanelDraw(big.data(), 4, &values);
            elapsed += SDL_GetTicksNS() - start;
            count++;
            CHECK(scaled(small, big));
        }
    }
    CHECK(reads == loaded);
    printf("secondpaneltest %s: %d checks passed, %d draws at 4x averaged %.3f ms\n",
           argv[1], checks, count, (double)elapsed / count / 1e6);
    return 0;
}
