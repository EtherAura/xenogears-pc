// The menu's font (assets.cpp, included whole): which glyph a character gets
// on a Japanese and on a US disc (xg-3ifka), and that glyph's picture. The
// disc is a stand-in with one file, a dialogue font made up here: its header
// and glyph count are a release's, its glyphs' rows only count.
// Then the search for a Japanese image near a US game: which files it asks
// about, and in what order. The images are empty files in a temporary folder.
// Then load() again after a read that failed (xg-95oer), on a disc with a
// made-up menu file too: the memory it holds, the search, and the good read
// after it. And that menu file with damaged sizes in it (xg-i9ejq): refused,
// not read outside the file. And U+2019, the curly apostrophe, drawn as '
// (xg-n5q2n).

// Every standard header first: the counting calloc and free below are for assets.cpp and this file only.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <stdexcept>
#include <string>
#include <vector>

static int held; // blocks allocated and not freed

static void* countedCalloc(size_t count, size_t size) {
    void* block = calloc(count, size);
    if (block != nullptr) held++;
    return block;
}

static void countedFree(void* block) {
    if (block != nullptr) held--;
    free(block);
}

#define calloc(count, size) countedCalloc(count, size)
#define free(block) countedFree(block)

#include "../assets.cpp"

static int checks, failures;
#include "test/check.h"

// A guarded 2x pack slice using the test picture's native indices.
extern "C" const uint8_t* textureMenuCel(int depth, int x, int y, int w, int h, const uint8_t* native,
                                         int scale, int* stride) {
    static uint8_t art[4 * 18];
    if (scale == 8) return nullptr;
    EXPECT(depth == 4 && x == 1288 && y == 259 && w == 8 && h == 2 && scale == 2);
    for (int i = 0; i < 16; ++i) EXPECT(native[i] == i);
    *stride = 18;
    for (int i = 0; i < 64; ++i) art[i/16*18 + i%16] = i%16;
    return art;
}

// ---- the made-up font ----------------------------------------------------------------------

// Glyph n's rows hold n, n + 1 ... n + 10, 12 bits each, the highest four in the last four columns: no two
// glyphs look alike, nor two rows of one. As the font keeps a row: columns 0-7 are the low byte's bits 7..0,
// columns 8-11 the high byte's 7..4.
static bool lit(int glyph, int row, int column) {
    if (row < 0 || row >= 11 || column < 0 || column >= 12) return false;
    return ((glyph + row) >> (column < 8 ? 7 - column : 19 - column)) & 1;
}

static std::vector<uint8_t> makeFont(int lead, int narrow, int glyphs) {
    std::vector<uint8_t> font((size_t)(14 + glyphs * 22));
    auto put = [&](int at, int value) {
        font[(size_t)at] = (uint8_t)value;
        font[(size_t)at + 1] = (uint8_t)(value >> 8);
    };
    put(1 * 2, 14);     // the glyphs' offset
    put(2 * 2, lead);   // the first lead of a two-byte code
    put(4 * 2, narrow); // how many glyphs from the first are narrow
    put(6 * 2, 0x10);   // the first one-byte code
    for (int g = 0; g < glyphs; g++) {
        for (int r = 0; r < 11; r++) put(14 + g * 22 + r * 2, ((g + r) & 0xFF) | ((g + r) >> 8) << 12);
    }
    return font;
}

static std::vector<uint8_t> japaneseFontData() { return makeFont(0xF8, 63, 1786); }
static std::vector<uint8_t> usFontData() { return makeFont(0xFE, 81, 299); }

// The game's LZSS with literals only: the size, then a zero flag byte before each eight bytes.
static std::vector<uint8_t> packed(const std::vector<uint8_t>& data) {
    std::vector<uint8_t> out;
    for (int i = 0; i < 4; i++) out.push_back((uint8_t)(data.size() >> (8 * i)));
    for (size_t i = 0; i < data.size(); i++) {
        if (i % 8 == 0) out.push_back(0);
        out.push_back(data[i]);
    }
    return out;
}

// ---- the made-up menu file ------------------------------------------------------------------

static void put16(std::vector<uint8_t>& out, int value) {
    out.push_back((uint8_t)value);
    out.push_back((uint8_t)(value >> 8));
}

static void put32(std::vector<uint8_t>& out, uint32_t value) {
    put16(out, (int)(value & 0xFFFF));
    put16(out, (int)(value >> 16));
}

// The game's offset bundle: the count, each entry's offset from the start, the entries.
static std::vector<uint8_t> bundle(const std::vector<std::vector<uint8_t>>& entries) {
    std::vector<uint8_t> out;
    put32(out, (uint32_t)entries.size());
    size_t at = 4 + entries.size() * 4;
    for (const auto& entry : entries) {
        put32(out, (uint32_t)at);
        at += entry.size();
    }
    for (const auto& entry : entries) out.insert(out.end(), entry.begin(), entry.end());
    return out;
}

// The one picture: 8 x 2 texels, 4-bit, 0-7 in the first row and 8-15 in the second; its CLUT's colours, all
// different, the first one nothing.
static int colour(int texel) { return texel == 0 ? 0 : texel | (31 - texel) << 5 | texel * 2 << 10; }

// As a TIM, with this magic (0x10 is a TIM's): the CLUT at (32, 500), the texels at (322, 259).
static std::vector<uint8_t> tim(uint32_t magic) {
    std::vector<uint8_t> out;
    auto block = [&](int x, int y, int w, int h) {
        put32(out, (uint32_t)(12 + w * h * 2));
        for (int value : {x, y, w, h}) put16(out, value);
    };
    put32(out, magic);
    put32(out, 8); // 4-bit, a CLUT first
    block(32, 500, 16, 1);
    for (int i = 0; i < 16; i++) put16(out, colour(i));
    block(322, 259, 2, 2);
    for (int i = 0; i < 16; i += 4) put16(out, i | (i + 1) << 4 | (i + 2) << 8 | (i + 3) << 12);
    return out;
}

// One sprite of one piece: that picture, its corner at (-3, 5) from the sprite's origin.
static std::vector<uint8_t> spriteTable() {
    std::vector<uint8_t> out;
    put32(out, 1); // the sprites
    put16(out, 8); // the first one's offset
    put16(out, 0);
    put16(out, 1); // its pieces
    put16(out, 0);
    // u, v, w, h, x, y, 2 unknown, 4-bit, the CLUT's x, y, the page's x, y, not flipped
    for (int value : {8, 3, 8, 2, -3, 5, 0, 0, 0, 32, 500, 320, 256, 0}) put16(out, value);
    return out;
}

// The menu file: entry 1 the pictures, entry 2 the sprite table (entry 0 is not read).
static std::vector<uint8_t> menuOf(const std::vector<std::vector<uint8_t>>& pictures,
                                   const std::vector<uint8_t>& table) {
    return bundle({{}, packed(bundle(pictures)), packed(table)});
}

static std::vector<uint8_t> menuData(uint32_t magic = 0x10) { return menuOf({tim(magic)}, spriteTable()); }

// Where tim() keeps its flags and each block's length and size (the width, then the height, 16 bits each).
enum { TIM_FLAGS = 4, CLUT_LENGTH = 8, CLUT_SIZE = 16, PICTURE_LENGTH = 52, PICTURE_SIZE = 60 };

// `data` with the 32 bits at `at` replaced.
static std::vector<uint8_t> with(std::vector<uint8_t> data, int at, uint32_t value) {
    for (int i = 0; i < 4; i++) data[(size_t)(at + i)] = (uint8_t)(value >> (8 * i));
    return data;
}

// ---- stand-ins for the drive, the images and the settings ----------------------------------

enum { FONT_LBA = 100 };
static std::vector<uint8_t> fontFile; // directory 1, file 6 of the disc in the drive
static std::vector<uint8_t> menuFile; // directory 0x10, file 1, right after it; empty: the disc has none
static std::string drivePath;         // the image in the drive
static std::string settingJpDisc = "none"; // menu_jp_disc
static std::vector<std::string> asked;     // each path cdVerifyImage was given

static int sectors(const std::vector<uint8_t>& file) { return (int)((file.size() + 2047) / 2048); }
static int menuLba() { return FONT_LBA + sectors(fontFile); }

extern "C" {
int cdDiscSectorCount(void) { return menuLba() + sectors(menuFile); }

int cdReadRawSector(int lba, uint8_t out[CD_RAW_SECTOR]) {
    memset(out, 0, CD_RAW_SECTOR);
    if (lba < FONT_LBA || lba >= cdDiscSectorCount()) return 0;
    bool menu = lba >= menuLba();
    const std::vector<uint8_t>& file = menu ? menuFile : fontFile;
    size_t at = (size_t)(lba - (menu ? menuLba() : FONT_LBA)) * 2048;
    memcpy(out + 24, file.data() + at, std::min<size_t>(2048, file.size() - at));
    return 1;
}

// Directory 1's files are the table's entries from the first (7 bytes each: u24 LBA, s32 size), the font the
// sixth. Directory 0x10's are those after it, when the disc has a menu file; else no other directory has any,
// so the menu's pictures are not found.
int driveImageIndex(uint8_t table[CD_FILE_TABLE_BYTES], uint8_t dirs[CD_DIRECTORY_BYTES]) {
    memset(table, 0, CD_FILE_TABLE_BYTES);
    memset(dirs, 0, CD_DIRECTORY_BYTES);
    auto put = [&](int number, int lba, size_t size) {
        uint8_t* entry = table + (number - 1) * 7;
        for (int i = 0; i < 3; i++) entry[i] = (uint8_t)(lba >> (8 * i));
        for (int i = 0; i < 4; i++) entry[3 + i] = (uint8_t)(size >> (8 * i));
    };
    dirs[1 * 2] = 1;
    put(6, FONT_LBA, fontFile.size());
    if (!menuFile.empty()) {
        dirs[0x10 * 2] = 7;
        put(7, menuLba(), menuFile.size());
    }
    return 1;
}

// No image but the drive's.
int cdReadImageIndex(CdDisc*, int, CdImageInfo*, uint8_t*, uint8_t*, char*, size_t) { return 0; }
CdDisc* discOpen(const char*) { return nullptr; }
int discRead(CdDisc*, int, uint8_t*) { return 0; }
void discClose(CdDisc*) {}
const char* cdSwapPath(int) { return drivePath.c_str(); }
int cdVerifyImage(const char* path, CdImageInfo*, char*, size_t) {
    asked.push_back(path);
    return 0;
}
int portDataLoad(const char*, char*, size_t) { return 0; }

const char* settingsGet(const char* key) {
    return strcmp(key, "menu_jp_disc") == 0 ? settingJpDisc.c_str() : nullptr;
}
void settingsDescribe(const char*, const char*) {}
void uiGameFontColors(uint16_t* body, uint16_t* outline) { *body = *outline = 0; }
}

// Puts a disc with this font in the drive and has the menu read it.
static bool readFrom(const std::vector<uint8_t>& font) {
    free(assets::font);
    assets::font = nullptr;
    fontFile = packed(font);
    menuFile.clear();
    assets::load(); // false: this disc has no pictures for the menu
    return assets::font != nullptr && assets::fontSize == (int)font.size() &&
           memcmp(assets::font, font.data(), font.size()) == 0;
}

// ---- the checks ----------------------------------------------------------------------------

// `code` is drawn as the made-up font's glyph `glyph`: its pixels (1) one right and one down of their places,
// the outline (2) on the free pixels around them, the pen `width` further.
static bool draws(int code, int glyph, int width) {
    uint8_t px[13][14];
    int advance = -1;
    memset(px, 0xEE, sizeof px);
    if (!assets::fontGlyph(code, px, &advance) || advance != width) return false;
    for (int y = 0; y < 13; y++) {
        for (int x = 0; x < 14; x++) {
            int want = 0;
            for (int dy = -1; dy <= 1; dy++) {
                for (int dx = -1; dx <= 1; dx++) {
                    if (lit(glyph, y - 1 + dy, x - 1 + dx)) want = 2;
                }
            }
            if (lit(glyph, y - 1, x - 1)) want = 1;
            if (px[y][x] != want) return false;
        }
    }
    return true;
}

// The port's own drawings (assets.cpp extra): from 0x100 on, below the codes of the discs' tables.
static bool portsDrawing(int code) {
    return code >= 0x100 && code < 0x10000;
}

// (1) The Japanese font's letters and signs outside its one-byte codes' narrow set, narrow glyphs too.
static void japaneseOwnGlyphs() {
    static const struct {
        char c;
        int glyph;
    } own[16] = {
        {'!', 232}, {'"', 233}, {'%', 235}, {'&', 236}, {'*', 237}, {':', 238}, {'?', 239}, {'B', 240},
        {'H', 241}, {'J', 242}, {'K', 243}, {'W', 244}, {'h', 245}, {'j', 246}, {'v', 247}, {'z', 248},
    };
    EXPECT(readFrom(japaneseFontData()));
    for (const auto& o : own) {
        int code = assets::fontCode((uint32_t)o.c);
        EXPECTF(gtUnicodeGlyph("JP", (unsigned)o.c, nullptr) == o.glyph, "'%c'", o.c);
        EXPECTF(code == 0x20000 + o.glyph, "'%c' is 0x%x", o.c, (unsigned)code);
        EXPECTF(draws(code, o.glyph, 8), "'%c'", o.c);
    }
}

// (2) The rest of the Japanese font's order: a one-byte code, the glyph that has no drawing of the port's,
// and the characters the port draws (the font lacks Q and _; the arrows are the menu's own).
static void japaneseOthers() {
    EXPECT(readFrom(japaneseFontData()));
    EXPECT(assets::fontCode('A') == 0x10 + 19);
    EXPECT(draws(assets::fontCode('A'), 19, 8));
    EXPECT(assets::fontCode('$') == 0x20000 + 234);
    EXPECT(draws(assets::fontCode('$'), 234, 8));
    for (uint32_t c : {(uint32_t)'Q', (uint32_t)'_', 0x2190u, 0x2191u, 0x2192u, 0x2193u}) {
        int code = assets::fontCode(c);
        EXPECTF(portsDrawing(code), "U+%04X is 0x%x", (unsigned)c, (unsigned)code);
    }
}

static void usLetters() {
    EXPECT(assets::fontCode('B') == 0x10 + 17);
    EXPECT(draws(assets::fontCode('B'), 17, 8));
    EXPECT(portsDrawing(assets::fontCode('*')));
}

// (3) The US font, alone and with a Japanese image's font beside it, which gives it only what neither the US
// font nor the port's drawings have (the full-width a).
static void usFont() {
    EXPECT(readFrom(usFontData()));
    usLetters();
    std::vector<uint8_t> beside = japaneseFontData();
    assets::japaneseFont = beside.data();
    assets::japaneseFontSize = (int)beside.size();
    EXPECT(assets::fontCode(0xFF41) == 0x20000 + 302);
    EXPECT(draws(assets::fontCode(0xFF41), 302, 12));
    usLetters();
    assets::japaneseFont = nullptr;
    assets::japaneseFontSize = 0;
}

// ---- the search for a Japanese image --------------------------------------------------------

namespace fs = std::filesystem;
using Paths = std::vector<fs::path>;

// The search's folder, new and empty for each case and removed after it.
struct Scratch {
    fs::path root;
    Scratch() {
        auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        do {
            root = fs::temp_directory_path() / ("xg-assetstest-" + std::to_string(stamp++));
        } while (!fs::create_directory(root));
    }
    ~Scratch() {
        std::error_code ec;
        fs::remove_all(root, ec);
        EXPECTF(!fs::exists(root, ec), "%s is left", assets::pathUtf8(root).c_str());
    }
};

// An empty file, and the folders it is in; returns its path.
static fs::path touch(const fs::path& path) {
    fs::create_directories(path.parent_path());
    if (!std::ofstream(path)) throw std::runtime_error("cannot write " + assets::pathUtf8(path));
    return path;
}

// "d007.bin" for ("d", 7, ".bin").
static std::string numbered(const char* before, int n, const char* after) {
    char name[64];
    snprintf(name, sizeof name, "%s%03d%s", before, n, after);
    return name;
}

// `count` empty files in `dir`, not made in name order (a file system may list them as they were made);
// returned in name order. `count` is no multiple of 7.
static Paths touchMany(const fs::path& dir, const char* before, int count, const char* after) {
    Paths paths;
    for (int i = 0; i < count; i++) touch(dir / numbered(before, i * 7 % count, after));
    for (int i = 0; i < count; i++) paths.push_back(dir / numbered(before, i, after));
    return paths;
}

// The files the search asks about, in its order, with this image in the drive and this menu_jp_disc. Compared
// as paths, not as text: Windows has two separators.
static Paths search(const fs::path& drive, const std::string& setting = "") {
    drivePath = assets::pathUtf8(drive);
    settingJpDisc = setting;
    asked.clear();
    assets::fontNarrow = 81; // the US game's font
    assets::loadJapaneseFont();
    drivePath.clear();
    settingJpDisc = "none";
    Paths paths;
    for (const std::string& path : asked) paths.push_back(assets::fromUtf8(path.c_str()));
    return paths;
}

// The place of `path` in `paths`, -1 if it is not there.
static int placeOf(const Paths& paths, const fs::path& path) {
    auto at = std::find(paths.begin(), paths.end(), path);
    return at == paths.end() ? -1 : (int)(at - paths.begin());
}

// The place of the first of `paths` in the folder `dir`, -1 if none is.
static int firstIn(const Paths& paths, const fs::path& dir) {
    auto at = std::find_if(paths.begin(), paths.end(), [&](const fs::path& p) { return p.parent_path() == dir; });
    return at == paths.end() ? -1 : (int)(at - paths.begin());
}

static bool noneTwice(Paths paths) {
    std::sort(paths.begin(), paths.end());
    return std::adjacent_find(paths.begin(), paths.end()) == paths.end();
}

// Where the paths asked for leave the ones wanted (a check's note).
static std::string difference(const Paths& got, const Paths& want) {
    size_t i = 0;
    while (i < got.size() && i < want.size() && got[i] == want[i]) i++;
    auto name = [&](const Paths& p) { return i < p.size() ? assets::pathUtf8(p[i]) : std::string("no more"); };
    return std::to_string(got.size()) + " asked for, " + std::to_string(want.size()) + " wanted; at " +
           std::to_string(i) + " " + name(got) + ", not " + name(want);
}

static Paths joined(std::initializer_list<Paths> lists) {
    Paths all;
    for (const Paths& list : lists) all.insert(all.end(), list.begin(), list.end());
    return all;
}

// (4) Other games' images do not use up the limit before the game's own folder.
static void searchOwnFolderFirst() {
    Scratch scratch;
    // 600 tracks in a folder whose name comes before the game's
    fs::path lib = scratch.root / "lib", own = lib / "xenogears";
    touchMany(lib / "aaa", "track", 600, ".bin");
    fs::path us = touch(own / "us.cue"), jp = touch(own / "jp.cue");
    Paths paths = search(us);
    int at = placeOf(paths, jp), other = firstIn(paths, lib / "aaa");
    EXPECTF(at >= 0, "jp.cue beside us.cue is not among the %d asked for", (int)paths.size());
    EXPECTF(at >= 0 && other > at, "jp.cue at %d, the first of lib/aaa at %d", at, other);
    EXPECT(paths.size() <= 512);

    // 600 images in the folder above
    fs::path above = scratch.root / "above";
    touchMany(above, "game", 600, ".chd");
    us = touch(above / "xenogears" / "us.cue"), jp = touch(above / "xenogears" / "jp.cue");
    paths = search(us);
    at = placeOf(paths, jp), other = firstIn(paths, above);
    EXPECTF(at >= 0, "jp.cue beside us.cue is not among the %d asked for", (int)paths.size());
    EXPECTF(at >= 0 && other > at, "jp.cue at %d, the first of the folder above at %d", at, other);
    EXPECT(paths.size() <= 512);
}

// (5) Each kind of image, in any letter case, and no other file or folder.
static void searchExtensions() {
    Scratch scratch;
    static const char* const names[] = {"jp.iso", "jp.img", "JP.ISO", "Jp.Img", "jp.cue", "jp.bin",
                                        "jp.chd", "jp.pbp", "JP.CUE", "Jp.Bin", "JP.CHD", "Jp.PBP"};
    int n = 0;
    for (const char* name : names) {
        fs::path own = scratch.root / numbered("lib", n++, "") / "xenogears";
        fs::path us = touch(own / "us.cue"), jp = touch(own / name);
        Paths paths = search(us);
        EXPECTF(placeOf(paths, jp) >= 0, "%s beside us.cue is not asked for", name);
    }
    fs::path own = scratch.root / "others" / "xenogears", us = touch(own / "us.cue");
    for (const char* name : {"jp.txt", "jp.sub", "jp", "jp.iso.txt", "iso"}) touch(own / name);
    fs::create_directories(own / "folder.iso");
    Paths paths = search(us);
    EXPECTF(paths == Paths{us}, "%s", difference(paths, {us}).c_str());
}

// (6) 512 images in all, the first by name of the folder that passes the limit; what menu_jp_disc says.
static void searchLimitAndSetting() {
    Scratch scratch;
    fs::path lib = scratch.root / "lib", own = lib / "xenogears";
    fs::path us = touch(own / "us.cue"), jp = touch(own / "jp.cue");
    Paths above = touchMany(lib, "game", 600, ".chd");
    touch(lib / "zzz" / "last.bin");
    Paths paths = search(us);
    EXPECTF(paths.size() <= 512, "%d asked for", (int)paths.size());
    Paths want = joined({{jp, us}, Paths(above.begin(), above.begin() + 510)});
    EXPECTF(paths == want, "%s", difference(paths, want).c_str());

    paths = search(us, "none");
    EXPECTF(paths.empty(), "%d asked for", (int)paths.size());
    fs::path named = touch(scratch.root / "elsewhere" / "named.cue");
    paths = search(us, assets::pathUtf8(named));
    EXPECTF(paths == Paths{named}, "%s", difference(paths, {named}).c_str());
}

// (7) The game's folder, the one above, then its neighbours by name; each folder's images by name, none twice.
// The names would come in another order as one sorted list.
static void searchOrder() {
    Scratch scratch;
    fs::path lib = scratch.root / "lib", own = lib / "mmm";
    Paths want;
    for (const char* name : {"mmm/b.cue", "mmm/us.cue", "mmm/z.bin", "a.bin", "zz.chd", "aaa/k.bin", "aaa/y.iso",
                             "nnn/a.img", "nnn/x.pbp"}) {
        want.push_back(lib / name);
    }
    for (size_t i = 0; i < want.size(); i++) touch(want[i * 4 % want.size()]);
    touch(lib / "aaa" / "deeper" / "c.bin"); // a neighbour's own folders are not read
    touch(own / "deeper" / "c.bin");
    touch(scratch.root / "d.bin"); // nor what is above the folder above
    Paths paths = search(own / "us.cue");
    EXPECTF(paths == want, "%s", difference(paths, want).c_str());
    EXPECT(noneTwice(paths));
}

// (8) 128 folders in all, the game's own and the one above among them: the first neighbours by name.
static void searchFolderLimit() {
    Scratch scratch;
    fs::path lib = scratch.root / "lib";
    for (const char* name : {"game", "n060x"}) { // the own folder's name before and among the neighbours read
        fs::path dir = lib / name, us = touch(dir / "us.cue"), top = touch(lib / "top.bin");
        for (int i = 0; i < 200; i++) touch(lib / numbered("n", i * 73 % 200, "") / "one.bin");
        Paths want{us, top};
        for (int i = 0; want.size() < 128; i++) want.push_back(lib / numbered("n", i, "") / "one.bin");
        Paths paths = search(us);
        EXPECTF(paths == want, "%s", difference(paths, want).c_str());
        EXPECT(noneTwice(paths));
        fs::remove_all(dir);
    }
}

// (9) A link that leads nowhere ends no listing, and a folder under another name is not read again.
static void searchLinks() {
    Scratch scratch;
    fs::path lib = scratch.root / "lib", own = lib / "mmm";
    fs::path us = touch(own / "us.cue"), jp = touch(own / "jp.cue");
    fs::path dot = own / "."; // the folder above "mmm/." is mmm again
    Paths paths = search(dot / "us.cue"), want{dot / "jp.cue", dot / "us.cue"};
    EXPECTF(paths == want, "%s", difference(paths, want).c_str());

    want = joined({{jp, us}, touchMany(lib / "aaa", "a", 20, ".bin"), touchMany(lib / "zzz", "z", 20, ".bin")});
    std::error_code ec;
    for (int i = 0; i < 20 && !ec; i++) {
        fs::create_symlink(scratch.root / "nowhere", lib / numbered("gone", i, ".bin"), ec);
        if (!ec) fs::create_symlink(scratch.root / "nowhere", own / numbered("gone", i, ".bin"), ec);
        if (!ec) fs::create_symlink(scratch.root / "nowhere", lib / "aaa" / numbered("gone", i, ".bin"), ec);
    }
    if (!ec) fs::create_directory_symlink(own, lib / "again", ec);
    if (ec) {
        printf("assetstest: no links here (%s)\n", ec.message().c_str());
        return;
    }
    paths = search(us);
    EXPECTF(paths == want, "%s", difference(paths, want).c_str());
}

// (10) No image in the drive: the setup screen's. An image named without a folder: the current one and the
// folders in it. A Japanese disc: no search.
static void searchStart() {
    Scratch scratch;
    fs::path own = scratch.root / "lib" / "xenogears";
    fs::path us = touch(own / "us.cue"), jp = touch(own / "jp.cue"), inner = touch(own / "inner" / "in.bin");
    assets::sourceImage = assets::pathUtf8(us);
    Paths paths = search({}), want{jp, us};
    EXPECTF(paths == want, "%s", difference(paths, want).c_str());
    assets::sourceImage.clear();
    EXPECT(search({}).empty());

    fs::path before = fs::current_path(), here = ".";
    fs::current_path(own);
    paths = search("us.cue");
    fs::current_path(before);
    want = {here / "jp.cue", here / "us.cue", here / "inner" / "in.bin"};
    EXPECTF(paths == want, "%s", difference(paths, want).c_str());

    drivePath = assets::pathUtf8(us);
    settingJpDisc.clear();
    asked.clear();
    assets::fontNarrow = 63;
    assets::loadJapaneseFont();
    EXPECT(asked.empty());
    drivePath.clear();
    settingJpDisc = "none";
}

// ---- load() again after a failure ------------------------------------------------------------

// Puts a disc with these two files in the drive.
static void serve(const std::vector<uint8_t>& font, const std::vector<uint8_t>& menu) {
    fontFile = font;
    menuFile = menu;
}

// load() fails three times and holds as many blocks after the third as after the first.
static void failsThrice(const char* what) {
    EXPECTF(!assets::load(), "%s", what);
    int first = held;
    EXPECTF(!assets::load(), "%s", what);
    EXPECTF(!assets::load(), "%s", what);
    EXPECTF(held == first, "%s: %d blocks held after the first failure, %d after the third", what, first, held);
}

// (11) A good font, a menu file whose picture list is refused (its one picture is no TIM).
static void retryPictures() {
    serve(packed(usFontData()), menuData(0x11));
    failsThrice("no TIM");
    EXPECT(assets::font != nullptr && assets::fontSize == (int)usFontData().size());
    EXPECT(assets::vram != nullptr && assets::spriteCount == 1); // refused after both were there
}

// (12) A good menu file, a refused font: its first lead of two bytes past the last byte, or no whole header.
static void retryFont() {
    serve(packed(makeFont(0x101, 81, 299)), menuData());
    failsThrice("lead 0x101");
    serve(packed(std::vector<uint8_t>(12)), menuData());
    failsThrice("12 bytes");
    EXPECT(assets::vram != nullptr && assets::spriteCount == 1);
}

// (13) As (11), with a Japanese image beside the game's: not looked for while the menu's look is not whole.
static void retrySearch() {
    Scratch scratch;
    fs::path own = scratch.root / "lib" / "xenogears", us = touch(own / "us.cue");
    touch(own / "jp.cue");
    drivePath = assets::pathUtf8(us);
    settingJpDisc.clear();
    asked.clear();
    serve(packed(usFontData()), menuData(0x11));
    failsThrice("no TIM, jp.cue beside us.cue");
    EXPECTF(asked.empty(), "%d asked for", (int)asked.size());
    drivePath.clear();
    settingJpDisc = "none";
}

// (14) Then a disc with neither file: nothing is held, and nothing is drawn from what was.
static void retryNeither() {
    serve(packed(usFontData()), menuData(0x11));
    EXPECT(!assets::load());
    serve({}, {});
    EXPECT(!assets::load());
    EXPECTF(held == 0, "%d blocks held", held);
    EXPECT(assets::vram == nullptr && assets::sprites == nullptr && assets::font == nullptr);
    EXPECT(assets::spritesSize == 0 && assets::spriteCount == 0 && assets::fontSize == 0);
    assets::Piece piece;
    EXPECT(assets::pieces(0, &piece, 1) == 0);
    EXPECT(!assets::sprite(0, false).rgba);
    uint8_t px[13][14];
    int advance = 0;
    EXPECT(!assets::fontGlyph(0x10 + 17, px, &advance));
    EXPECT(!assets::fontGlyph(0x30000 + 17, px, &advance));
    assets::Image im = assets::vramImage(0, 320, 256, 32, 500, 8, 3, 8, 2, false);
    for (int i = 0; im.rgba != nullptr && i < im.w * im.h; i++) EXPECTF(im.rgba[i] == 0, "pixel %d", i);
    free(im.rgba);
}

// ---- damaged sizes in the menu file -----------------------------------------------------------

// load() with a good font and this menu file. A load that succeeds is forgotten, so that the next one reads too
// (and frees what this one holds).
static bool loads(const std::vector<uint8_t>& menu) {
    serve(packed(usFontData()), menu);
    bool whole = assets::load();
    assets::ok = false;
    return whole;
}

// The same with this one picture, or with this sprite table.
static bool loadsPicture(const std::vector<uint8_t>& picture) { return loads(menuOf({picture}, spriteTable())); }
static bool loadsTable(const std::vector<uint8_t>& table) { return loads(menuOf({tim(0x10)}, table)); }

// tim()'s CLUT and its texels are in the VRAM the last load() filled (empty before it).
static bool clutThere() {
    for (int i = 0; i < 16; i++) {
        if (assets::vram == nullptr || assets::vramAt(32 + i, 500) != colour(i)) return false;
    }
    return true;
}

static bool pictureThere() {
    for (int i = 0; i < 4; i++) {
        int first = i * 4, four = first | (first + 1) << 4 | (first + 2) << 8 | (first + 3) << 12;
        if (assets::vram == nullptr || assets::vramAt(322 + i % 2, 259 + i / 2) != four) return false;
    }
    return true;
}

// (15) The sprite count: as many as the table has room for offsets, no more.
static void damagedSpriteCount() {
    std::vector<uint8_t> table = spriteTable();
    for (int more = 0; more < 2; more++) { // an even and an odd size
        int most = ((int)table.size() - 4) / 2;
        EXPECTF(loadsTable(with(table, 0, (uint32_t)most)), "%d sprites in %d bytes", most, (int)table.size());
        EXPECTF(assets::spriteCount == most, "%d, not %d", assets::spriteCount, most);
        EXPECTF(!loadsTable(with(table, 0, (uint32_t)most + 1)), "%d sprites in %d bytes", most + 1,
                (int)table.size());
        table.push_back(0);
    }
    for (uint32_t count : {0u, 0x3FFFFFFFu, 0x40000000u, 0x7FFFFFFFu, 0x80000000u, 0xFFFFFFFFu}) {
        EXPECTF(!loadsTable(with(spriteTable(), 0, count)), "0x%x sprites", (unsigned)count);
    }
}

// (16) A CLUT's length that leads out of the picture. The picture before the damaged one ends in zeros, which
// read as an empty block: a length taken as -256 finds that one.
static void damagedClutLength() {
    std::vector<uint8_t> before = tim(0x10), damaged = tim(0x10);
    before.resize(before.size() + 256);
    EXPECT(loads(menuOf({before, damaged}, spriteTable())));
    uint32_t left = (uint32_t)damaged.size() - CLUT_LENGTH;
    for (uint32_t length : {left - 11, left, left + 1, 0xFFFFFF00u, 0x80000000u, 0x7FFFFFFFu}) {
        EXPECTF(!loads(menuOf({before, with(damaged, CLUT_LENGTH, length)}, spriteTable())), "length 0x%x",
                (unsigned)length);
    }
}

// (17) A picture or a CLUT larger than what is left of the file, by one row and by 2 GB or more.
static void damagedPictureSize() {
    EXPECT(!loadsPicture(with(tim(0x10), PICTURE_SIZE, 2 | 3 << 16)));
    EXPECT(!loadsPicture(with(tim(0x10), CLUT_SIZE, 16 | 2 << 16)));
    for (uint32_t size : {0x80008000u, 0xFFFFFFFFu}) {
        EXPECTF(!loadsPicture(with(tim(0x10), PICTURE_SIZE, size)), "picture 0x%x", (unsigned)size);
        EXPECTF(!loadsPicture(with(tim(0x10), CLUT_SIZE, size)), "CLUT 0x%x", (unsigned)size);
    }
}

// (18) What is no damage, or none that matters.
static void sizesAccepted() {
    EXPECT(loadsPicture(tim(0x10)));
    EXPECT(clutThere() && pictureThere());
    // The CLUT's length 0: the second block is read where the first is, the CLUT again.
    EXPECT(loadsPicture(with(tim(0x10), CLUT_LENGTH, 0)));
    EXPECT(clutThere() && !pictureThere());
    // A CLUT of 0 x 0.
    EXPECT(loadsPicture(with(tim(0x10), CLUT_SIZE, 0)));
    EXPECT(!clutThere() && pictureThere());
    // Any length in the last block, the second one or, without a CLUT, the only one.
    for (uint32_t length : {0u, 13u, 0x7FFFFFFFu, 0x80000000u, 0xFFFFFFFFu}) {
        EXPECTF(loadsPicture(with(tim(0x10), PICTURE_LENGTH, length)), "length 0x%x", (unsigned)length);
        EXPECTF(clutThere() && pictureThere(), "length 0x%x", (unsigned)length);
        EXPECTF(loadsPicture(with(with(tim(0x10), TIM_FLAGS, 0), CLUT_LENGTH, length)), "length 0x%x, no CLUT",
                (unsigned)length);
        EXPECTF(clutThere() && !pictureThere(), "length 0x%x, no CLUT", (unsigned)length);
    }
}

// ---- the curly apostrophe --------------------------------------------------------------------

// (19) U+2019 with the US font: the font's own ', a narrow glyph.
static void usCurlyApostrophe() {
    EXPECT(readFrom(usFontData()));
    int code = assets::fontCode(0x2019);
    EXPECTF(code == 0x10 + 76, "U+2019 is 0x%x", (unsigned)code);
    EXPECT(code == assets::fontCode('\''));
    EXPECT(draws(code, 76, 8));
}

// (20) With the Japanese font, which has no ': the port's drawing of it.
static void japaneseCurlyApostrophe() {
    EXPECT(readFrom(japaneseFontData()));
    int code = assets::fontCode(0x2019);
    EXPECTF(portsDrawing(code), "U+2019 is 0x%x", (unsigned)code);
    EXPECT(code == assets::fontCode('\''));
}

// (21) What that leaves alone: ' itself, U+2018 (neither font has it), and a font of another layout.
static void curlyApostropheOthers() {
    EXPECT(readFrom(usFontData()));
    EXPECT(assets::fontCode('\'') == 0x10 + 76);
    EXPECT(draws(assets::fontCode('\''), 76, 8));
    EXPECT(assets::fontCode(0x2018) == -1);
    EXPECT(readFrom(japaneseFontData()));
    int code = assets::fontCode('\'');
    EXPECTF(portsDrawing(code) && assets::extra[code - 0x100].c == '\'', "' is 0x%x", (unsigned)code);
    EXPECT(assets::fontCode(0x2018) == -1);
    EXPECT(readFrom(makeFont(0xFE, 70, 299)));
    EXPECT(assets::fontCode(0x2019) == assets::fallbackFontCode(0x2019));
}

// (22) Good files after a failure: the look is there, the Japanese image is looked for once. The last case:
// load() reads nothing after it.
static void retryGood() {
    Scratch scratch;
    fs::path own = scratch.root / "lib" / "xenogears";
    fs::path us = touch(own / "us.cue"), jp = touch(own / "jp.cue");
    serve(packed(usFontData()), menuData(0x11));
    EXPECT(!assets::load());
    EXPECT(!assets::loaded());
    drivePath = assets::pathUtf8(us);
    settingJpDisc.clear();
    asked.clear();
    serve(packed(usFontData()), menuData());
    EXPECT(assets::load());
    EXPECT(assets::load());
    EXPECT(assets::loaded());
    Paths paths, want{jp, us};
    for (const std::string& path : asked) paths.push_back(assets::fromUtf8(path.c_str()));
    EXPECTF(paths == want, "%s", difference(paths, want).c_str());
    drivePath.clear();
    settingJpDisc = "none";

    usLetters();
    assets::Image im = assets::sprite(0, false);
    EXPECT(im.rgba != nullptr);
    if (!im.rgba) return;
    EXPECT(im.w == 8 && im.h == 2 && im.ox == 3 && im.oy == -5 && im.scale == 1);
    for (int i = 0; i < 16; i++) EXPECT(im.rgba[i] == assets::rgba((uint16_t)colour(i), false));
    free(im.rgba);
    im = assets::sprite(0, false, 8); // selected pack has no matching picture
    EXPECT(im.rgba && im.scale == 1 && im.w == 8 && im.h == 2);
    if (im.rgba) {
        for (int i = 0; i < 16; i++) EXPECT(im.rgba[i] == assets::rgba((uint16_t)colour(i), false));
        free(im.rgba);
    }
    EXPECT(!assets::sprite(1, false).rgba);
    for (int flipped : {0, 1}) {
        assets::sprites[12 + 26] = (uint8_t)flipped;
        im = assets::sprite(0, true, 2);
        EXPECT(im.rgba && im.scale == 2 && im.w == 8 && im.h == 2 && im.ox == 3 && im.oy == -5);
        if (!im.rgba) break;
        for (int y = 0; y < 4; ++y)
            for (int x = 0; x < 16; ++x)
                EXPECT(im.rgba[16*y+x] == assets::rgba((uint16_t)colour(flipped ? 15-x : x), true));
        free(im.rgba);
    }

    uint8_t px[13][14], compact[13*14];
    int advance = 0;
    EXPECT(assets::fontGlyph(0x10 + 3, px, &advance, compact));
    EXPECT(advance == 8);
    // The last ink pixel of row one meets the outline from row two.
    // The pack key keeps both bits, even though the menu draws it as ink.
    EXPECT(compact[7] == 2 && compact[8 + 7] == 3 && px[1][7] == 1);
}

int main() {
    static const struct {
        const char* name;
        void (*run)();
    } cases[] = {
        {"(1) Japanese font, its own letters and signs", japaneseOwnGlyphs},
        {"(2) Japanese font, the other characters", japaneseOthers},
        {"(3) US font", usFont},
        {"(4) search, the game's own folder first", searchOwnFolderFirst},
        {"(5) search, the kinds of image", searchExtensions},
        {"(6) search, 512 images and menu_jp_disc", searchLimitAndSetting},
        {"(7) search, the order", searchOrder},
        {"(8) search, 128 folders", searchFolderLimit},
        {"(9) search, links", searchLinks},
        {"(10) search, where it starts", searchStart},
        {"(11) again after refused pictures", retryPictures},
        {"(12) again after a refused font", retryFont},
        {"(13) again after refused pictures, no search", retrySearch},
        {"(14) again on a disc with neither file", retryNeither},
        {"(15) damaged sprite counts", damagedSpriteCount},
        {"(16) damaged CLUT lengths", damagedClutLength},
        {"(17) damaged picture sizes", damagedPictureSize},
        {"(18) sizes accepted", sizesAccepted},
        {"(19) US font, the curly apostrophe", usCurlyApostrophe},
        {"(20) Japanese font, the curly apostrophe", japaneseCurlyApostrophe},
        {"(21) what the curly apostrophe leaves alone", curlyApostropheOthers},
        {"(22) again with good files", retryGood},
    };
    for (const auto& c : cases) {
        int checked = checks, failed = failures;
        try {
            c.run();
        } catch (const std::exception& e) { // a file system call; the case's folder is gone already
            EXPECTF(false, "%s", e.what());
        }
        printf("assetstest: %s: %d checks, %d failed\n", c.name, checks - checked, failures - failed);
    }
    printf("assetstest: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
