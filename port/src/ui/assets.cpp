// The settings menu's pictures and font from the player's disc (assets.h).

#include "assets.h"
#include "gpu/menu_art.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

#include "japanese_codes.h"
#include "jukebox_font.h"

extern "C" {
#include "cd/cd.h"
#include "system/gametext.h"
#include "cd/cd_internal.h"
#include "cd/verify.h"
#include "system/gamedata.h"
#include "system/settings.h"
void uiGameFontColors(uint16_t* body, uint16_t* outline); // port/src/system/uidata.c
}

namespace assets {

namespace {

#define USER_OFFSET 24 // Mode 2 Form 1: sync, header, subheader
#define USER_SIZE 2048

// ---- the disc ------------------------------------------------------------------------------

// The image read while no disc is in the drive (load's image): the setup
// screen's starting image before the first start.
std::string sourceImage;

bool readUser(int lba, uint8_t* out, int size, CdDisc* image = nullptr) {
    uint8_t raw[CD_RAW_SECTOR];
    for (int done = 0; done < size; done += USER_SIZE, lba++) {
        if (!(image ? discRead(image, lba, raw) : cdReadRawSector(lba, raw))) {
            return false;
        }
        memcpy(out + done, raw + USER_OFFSET, (size_t)(size - done < USER_SIZE ? size - done : USER_SIZE));
    }
    return true;
}

// File `file` (1-based) of directory `dir` through the disc's file table (16
// sectors from LBA 0x18: u24 LBA, s32 size) and directory index (LBA 0x28:
// one-based u16 first entries), as the disc check reads them (Megera's Russian
// keeps its table in its executable), whole sectors (LZSS streams may run into
// the padding). Freed by the caller.
uint8_t* readFile(int dir, int file, int* size, CdDisc* image = nullptr) {
    static uint8_t table[16 * USER_SIZE];
    static uint16_t dirs[USER_SIZE / 2];
    if (image == nullptr && cdDiscSectorCount() == 0 && !sourceImage.empty()) {
        CdDisc* source = discOpen(sourceImage.c_str());
        if (source == nullptr) return nullptr;
        uint8_t* data = readFile(dir, file, size, source);
        discClose(source);
        return data;
    }
    CdImageInfo info;
    char why[256];
    bool indexed = image != nullptr ? cdReadImageIndex(image, 1, &info, table, (uint8_t*)dirs, why, sizeof why)
                                    : driveImageIndex(table, (uint8_t*)dirs);
    if (dir < 0 || dir >= 0x3c || file < 1 ||
        (!indexed &&
         (!readUser(0x18, table, sizeof(table), image) || !readUser(0x28, (uint8_t*)dirs, sizeof(dirs), image)))) {
        return nullptr;
    }
    int entry = dirs[dir] - 1 + file - 1;
    if (dirs[dir] == 0 || dirs[dir] == 0xffff || entry < 0 || (entry + 1) * 7 > (int)sizeof(table)) {
        return nullptr;
    }
    const uint8_t* e = table + entry * 7;
    int lba = e[0] | e[1] << 8 | e[2] << 16;
    int32_t bytes;
    memcpy(&bytes, e + 3, 4);
    if (bytes <= 0 || bytes > 0x400000) {
        return nullptr;
    }
    int whole = (bytes + USER_SIZE - 1) / USER_SIZE * USER_SIZE;
    uint8_t* data = (uint8_t*)calloc(1, (size_t)whole);
    if (data == nullptr || !readUser(lba, data, whole, image)) {
        free(data);
        return nullptr;
    }
    *size = whole;
    return data;
}

// The game's LZSS (port/src/game/main/lzss.c): a u32 size, then groups of a
// flag byte (low bit first) and eight items, a literal or a 12-bit distance
// with a 4-bit length - 3. Stops at the end of the input too.
uint8_t* unlzss(const uint8_t* in, int inSize, int* outSize) {
    if (inSize < 4) {
        return nullptr;
    }
    uint32_t size;
    memcpy(&size, in, 4);
    if (size == 0 || size > 0x400000) {
        return nullptr;
    }
    uint8_t* out = (uint8_t*)calloc(1, size + 16);
    if (out == nullptr) {
        return nullptr;
    }
    uint32_t o = 0;
    int i = 4;
    while (o < size && i < inSize) {
        int flags = in[i++];
        for (int bit = 0; bit < 8 && o < size; bit++, flags >>= 1) {
            if (!(flags & 1)) {
                if (i >= inSize) {
                    break;
                }
                out[o++] = in[i++];
                continue;
            }
            if (i + 1 >= inSize) {
                break;
            }
            uint32_t back = in[i] | (in[i + 1] & 0xF) << 8;
            int n = (in[i + 1] >> 4) + 3;
            i += 2;
            for (; n > 0 && o < size; n--, o++) {
                out[o] = back <= o ? out[o - back] : 0;
            }
        }
    }
    *outSize = (int)size;
    return out;
}

// ---- the menu resource file -----------------------------------------------------------------

uint16_t* vram;     // 1024 x 512, the menu file's TIMs uploaded
uint8_t* sprites;   // the sprite table (bundle entry 3)
int spritesSize;
int spriteCount;

uint8_t* font;      // the dialogue font, decompressed
int fontSize;
int fontFirst;      // the first one-byte code (dialogFontVar1)
int fontTwoByte;    // codes from here on are the lead of two bytes (dialogFontVar0)
int fontNarrow;     // glyphs from fontFirst on that are 8 pixels wide (dialogFontVar2)
int fontGlyphs;     // offset of the glyphs (the header's u16 at +2)
uint8_t* japaneseFont; // independent JP image, never inserted into the drive
int japaneseFontSize;
bool ok;

uint16_t vramAt(int x, int y) {
    return vram[(y & 511) * 1024 + (x & 1023)];
}

void upload(int x, int y, int w, int h, const uint8_t* src) {
    for (int r = 0; r < h; r++) {
        for (int c = 0; c < w; c++) {
            uint16_t v;
            memcpy(&v, src + (r * w + c) * 2, 2);
            vram[((y + r) & 511) * 1024 + ((x + c) & 1023)] = v;
        }
    }
}

// One TIM (magic 0x10; flags bit 3: a CLUT block first) into VRAM, as LoadImage would.
bool loadTim(const uint8_t* p, int size) {
    uint32_t head[2];
    if (size < 8) {
        return false;
    }
    memcpy(head, p, 8);
    if (head[0] != 0x10) {
        return false;
    }
    int at = 8;
    for (int block = (head[1] & 8) ? 0 : 1; block < 2; block++) {
        if (at + 12 > size) {
            return false;
        }
        uint32_t bytes;
        uint16_t r[4];
        memcpy(&bytes, p + at, 4);
        memcpy(r, p + at + 4, 8);
        if ((int64_t)r[2] * r[3] * 2 > size - at - 12) {
            return false;
        }
        upload(r[0], r[1], r[2], r[3], p + at + 12);
        if (block == 0) { // nothing uses the last block's length
            if (bytes > (uint32_t)(size - at)) {
                return false;
            }
            at += (int)bytes;
        }
    }
    return true;
}

// The game's offset bundle: u32 count, then count u32 offsets from its start.
const uint8_t* bundleEntry(const uint8_t* b, int size, int n, int* left) {
    uint32_t count, off;
    memcpy(&count, b, 4);
    if ((uint32_t)n >= count || 4 + (n + 1) * 4 > size) {
        return nullptr;
    }
    memcpy(&off, b + 4 + n * 4, 4);
    if (off >= (uint32_t)size) {
        return nullptr;
    }
    *left = size - (int)off;
    return b + off;
}

bool loadMenuFile() {
    // What a load that failed left (load is called again then).
    free(vram);
    free(sprites);
    vram = nullptr;
    sprites = nullptr;
    spritesSize = spriteCount = 0;
    int size = 0;
    uint8_t* file = readFile(0x10, 1, &size);
    if (file == nullptr) {
        return false;
    }
    // loadMenuSharedResources: bundle[2] the images (an offset bundle of
    // TIMs, uploaded last to first), bundle[3] the sprite table.
    int left, imgSize = 0;
    const uint8_t* e = bundleEntry(file, size, 1, &left);
    uint8_t* images = e != nullptr ? unlzss(e, left, &imgSize) : nullptr;
    e = bundleEntry(file, size, 2, &left);
    sprites = e != nullptr ? unlzss(e, left, &spritesSize) : nullptr;
    free(file);
    if (images == nullptr || sprites == nullptr || spritesSize < 8) {
        free(images);
        return false;
    }
    vram = (uint16_t*)calloc(1024 * 512, 2);
    uint32_t count;
    memcpy(&count, images, 4);
    bool good = vram != nullptr && count > 0 && count < 256;
    for (int i = (int)count - 1; good && i >= 0; i--) {
        e = bundleEntry(images, imgSize, i, &left);
        good = e != nullptr && loadTim(e, left);
    }
    free(images);
    int32_t n;
    memcpy(&n, sprites, 4);
    spriteCount = n > 0 && n <= (spritesSize - 4) / 2 ? n : 0;
    return good && spriteCount > 0;
}

bool loadFont() {
    free(font); // as loadMenuFile
    font = nullptr;
    fontSize = 0;
    int size = 0;
    uint8_t* file = readFile(1, 6, &size);
    if (file == nullptr) {
        return false;
    }
    font = unlzss(file, size, &fontSize);
    free(file);
    if (font == nullptr || fontSize < 14) {
        return false;
    }
    // initFont: +2 the glyphs' offset, +4 the first two-byte lead, +8 the
    // narrow glyphs' count, +12 the first one-byte code.
    uint16_t h[7];
    memcpy(h, font, sizeof(h));
    fontGlyphs = h[1];
    fontTwoByte = h[2];
    fontNarrow = h[4];
    fontFirst = h[6];
    return fontGlyphs < fontSize && fontFirst < fontTwoByte && fontTwoByte <= 0x100;
}

std::string pathUtf8(const std::filesystem::path& path) {
    auto bytes = path.u8string();
    return std::string(bytes.begin(), bytes.end()); // C++17 char / C++20 char8_t
}

std::filesystem::path fromUtf8(const char* text) {
#ifdef __cpp_char8_t
    return std::filesystem::path(reinterpret_cast<const char8_t*>(text));
#else
    return std::filesystem::u8path(text);
#endif
}

bool readJapaneseFont(const std::filesystem::path& path) {
    std::string name = pathUtf8(path);
    CdImageInfo info;
    char why[256];
    if (!cdVerifyImage(name.c_str(), &info, why, sizeof(why)) || strcmp(info.region, "JP")) return false;
    CdDisc* image = discOpen(name.c_str());
    if (!image) return false;
    int size = 0, bytes = 0;
    uint8_t* file = readFile(1, 6, &size, image);
    uint8_t* data = file ? unlzss(file, size, &bytes) : nullptr;
    free(file);
    discClose(image);
    uint16_t h[7] = {};
    if (data && bytes >= 14) memcpy(h, data, sizeof(h));
    // These locators describe the native JP dialogue font, not an arbitrary
    // image or a translated font with a different character order.
    if (bytes != 39310 || h[1] != 14 || h[2] != 248 || h[3] != 5104 || h[4] != 63 || h[6] != 16) {
        free(data);
        return false;
    }
    free(japaneseFont);
    japaneseFont = data;
    japaneseFontSize = bytes;
    fprintf(stderr, "ui: Japanese dialogue font from %s\n", name.c_str());
    return true;
}

void loadJapaneseFont() {
    if (fontNarrow == 63) return; // already playing a Japanese disc
    settingsDescribe("menu_jp_disc", "menu_jp_disc: JP Xenogears image for native Japanese menu text; empty searches beside the game discs, none disables the search");
    const char* configured = settingsGet("menu_jp_disc");
    if (configured && configured[0]) {
        if (strcmp(configured, "none") && !readJapaneseFont(fromUtf8(configured)))
            fprintf(stderr, "ui: no native Japanese font in menu_jp_disc; using the pixel fallback\n");
        return;
    }
    // Read only the image's folder, then its parent, then the neighboring
    // folders by name (128 folders in all, none twice), each folder's images
    // by name (512 in all): a big library's other games come last. Each listing
    // is complete and sorted before a limit cuts it, so discovery does not
    // depend on the file system's order; errors and unrelated images are
    // ignored. Independent handles leave CD playback and the mounted pair alone.
    const char* current = cdSwapPath(0);
    if ((!current || !current[0]) && !sourceImage.empty()) current = sourceImage.c_str();
    if (!current || !current[0]) return;
    namespace fs = std::filesystem;
    fs::path folder = fromUtf8(current).parent_path();
    if (folder.empty()) folder = ".";
    // The entries of `dir` that `wanted` takes, by name. An entry's own error
    // (a link that leads nowhere) skips that entry and does not end the listing.
    auto list = [](const fs::path& dir, auto wanted) {
        std::vector<fs::path> paths;
        std::error_code ec;
        for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code entryError;
            if (wanted(*it, entryError)) paths.push_back(it->path());
        }
        std::sort(paths.begin(), paths.end());
        return paths;
    };
    auto isFolder = [](const fs::directory_entry& entry, std::error_code& ec) { return entry.is_directory(ec); };
    auto isImage = [](const fs::directory_entry& entry, std::error_code& ec) {
        std::string ext = pathUtf8(entry.path().extension());
        std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return c >= 'A' && c <= 'Z' ? c + 'a' - 'A' : c; });
        return (ext == ".cue" || ext == ".bin" || ext == ".iso" || ext == ".img" || ext == ".chd" || ext == ".pbp") &&
               entry.is_regular_file(ec);
    };
    // The same folder, also under another name (its letter case, a link).
    auto same = [](const fs::path& a, const fs::path& b) {
        std::error_code ec;
        return a == b || fs::equivalent(a, b, ec);
    };
    std::vector<fs::path> folders{folder};
    fs::path parent = folder.parent_path();
    if (!parent.empty() && !same(parent, folder)) folders.push_back(parent);
    for (const fs::path& dir : list(parent.empty() ? folder : parent, isFolder)) {
        if (folders.size() >= 128) break;
        if (!same(dir, folder) && !same(dir, parent)) folders.push_back(dir);
    }
    int images = 0;
    for (const fs::path& dir : folders) {
        for (const fs::path& path : list(dir, isImage)) {
            if (++images > 512 || readJapaneseFont(path)) return;
        }
    }
}

// The palette index before CLUT lookup, depth 0 for 4-bit, 1 for 8-bit.
uint8_t indexAt(int depth, int tpx, int tpy, int u, int v) {
    u &= 255;
    v &= 255;
    if (depth == 0) return (vramAt(tpx + u / 4, tpy + v) >> ((u & 3) * 4)) & 15;
    return (vramAt(tpx + u / 2, tpy + v) >> ((u & 1) * 8)) & 255;
}

// A sprite table entry (Noah sFontGlyph): s16 piece count, u16, then 0x1C-byte
// pieces: u, v, w, h, x, y, 2 unknown, depth, CLUT x, y, page x, y, flip x, y.
struct Piece {
    int u, v, w, h, x, y, depth, cx, cy, tpx, tpy, fx, fy;
};

int pieces(int id, Piece* out, int max) {
    if (id < 0 || id >= spriteCount) {
        return 0;
    }
    uint16_t off;
    memcpy(&off, sprites + 4 + id * 2, 2);
    if (off + 4 > spritesSize) {
        return 0;
    }
    int16_t count;
    memcpy(&count, sprites + off, 2);
    int n = 0;
    for (int i = 0; i < count && n < max && off + 4 + (i + 1) * 0x1C <= spritesSize; i++) {
        const uint8_t* p = sprites + off + 4 + i * 0x1C;
        int16_t f[13];
        memcpy(f, p, 26);
        Piece& c = out[n++];
        c = {(uint16_t)f[0], f[1], f[2], f[3], f[4], f[5], f[8], f[9], f[10], f[11] & 0x3C0, f[12] & 0x100, p[0x1A], p[0x1B]};
    }
    return n;
}

} // namespace

uint8_t* readDiscFile(int dir, int file, int* size) {
    return readFile(dir, file, size);
}

uint32_t rgba(uint16_t c, bool semi) {
    if (c == 0) {
        return 0;
    }
    uint32_t r = c & 31, g = (c >> 5) & 31, b = (c >> 10) & 31;
    r = r << 3 | r >> 2;
    g = g << 3 | g >> 2;
    b = b << 3 | b >> 2;
    uint32_t a = semi && (c & 0x8000) ? 128 : 255;
    return r | g << 8 | b << 16 | a << 24;
}

bool load(const char* image) {
    // Again after a failure: the first opening may have had no disc in the
    // drive (the setup screen before the first image, main.c).
    if (ok) {
        return true;
    }
    if (image != nullptr && image[0] != '\0' && cdDiscSectorCount() == 0) {
        // The setup screen's image, before the drive has one. The text's
        // colours are main's data (fontColors), zero until the modules' data
        // is filled from a disc: from this image now, and by main.c again
        // from the image the game starts with.
        char why[512];
        if (!portDataLoad(image, why, sizeof why)) {
            fprintf(stderr, "ui: the menu's look is not read from %s: %s\n", image, why);
            return false;
        }
        sourceImage = image;
    }
    bool menu = loadMenuFile();
    bool text = loadFont();
    ok = menu && text;
    if (ok) loadJapaneseFont(); // it may check hundreds of images: not at each try
    fprintf(stderr, "ui: the menu's pictures %s, its font %s (from the disc)\n", menu ? "read" : "not found",
            text ? "read" : "not found");
    return ok;
}

bool loaded() {
    return ok;
}

int facePictureU(int picture) {
    static const int perms[24][4] = {{0,1,2,3},{0,1,3,2},{0,2,1,3},{0,2,3,1},{0,3,1,2},{0,3,2,1},{1,0,2,3},{1,0,3,2},
                                     {1,2,0,3},{1,2,3,0},{1,3,0,2},{1,3,2,0},{2,0,1,3},{2,0,3,1},{2,1,0,3},{2,1,3,0},
                                     {2,3,0,1},{2,3,1,0},{3,0,1,2},{3,0,2,1},{3,1,0,2},{3,1,2,0},{3,2,0,1},{3,2,1,0}};
    if (picture < 0 || picture > 3) return 0;
    if (!ok || vram == nullptr) return 12 * picture;
    float score[4][4]; // [place][picture: circle, square, triangle, cross]
    for (int b = 0; b < 4; b++) {
        float s[3] = {0, 0, 0};
        int n = 0;
        for (int y = 0; y < 12; y++) {
            for (int x = 0; x < 12; x++) {
                int u = b * 12 + x;
                uint16_t c = vramAt(0 + ((vramAt(448 + u / 2, 120 + y) >> ((u & 1) * 8)) & 0xFF), 511);
                if (c == 0) continue;
                s[0] += c & 31;
                s[1] += (c >> 5) & 31;
                s[2] += (c >> 10) & 31;
                n++;
            }
        }
        if (n == 0) return 12 * picture;
        float red = s[0] / n, green = s[1] / n, blue = s[2] / n;
        score[b][0] = red - std::max(green, blue);
        score[b][1] = std::min(red, blue) - green;
        score[b][2] = green - std::max(red, blue);
        score[b][3] = blue - red;
    }
    int best = 0;
    float bestScore = -1e9f;
    for (int p = 0; p < 24; p++) {
        float total = 0;
        for (int k = 0; k < 4; k++) total += score[perms[p][k]][k];
        if (total > bestScore) {
            bestScore = total;
            best = p;
        }
    }
    return 12 * perms[best][picture];
}

Image vramImage(int depth, int tpx, int tpy, int cx, int cy, int u, int v, int w, int h, bool semi, int cel) {
    Image im;
    if (w < 1 || h < 1 || w > 512 || h > 512) return im;
    im.w = w;
    im.h = h;
    int stride = 0;
    const uint8_t* art = nullptr;
    if (cel && vram && (depth == 0 || depth == 1) && w <= 256 && h <= 256) {
        std::vector<uint8_t> native(w * h);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) native[y * w + x] = indexAt(depth, tpx, tpy, u + x, v + y);
        art = textureMenuCel(4 << depth, tpx * (4 >> depth) + (u & 255), tpy + (v & 255),
                             w, h, native.data(), cel, &stride);
        if (art) im.scale = cel;
    }
    const int width = w * im.scale, height = h * im.scale;
    im.rgba = (uint32_t*)calloc((size_t)width * height, 4);
    for (int y = 0; vram && im.rgba && y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            uint16_t c;
            if (art) c = vramAt(cx + art[y * stride + x], cy);
            else if (depth == 0 || depth == 1) c = vramAt(cx + indexAt(depth, tpx, tpy, u + x, v + y), cy);
            else c = vramAt(tpx + ((u + x) & 255), tpy + ((v + y) & 255));
            im.rgba[y * width + x] = rgba(c, semi);
        }
    }
    return im;
}

// The atlas caches the assembled sprite. Rebuild it from the disc pieces
// when the active pack changes, applying flips to the complete HD piece.
Image sprite(int id, bool semi, int cel) {
    if (!ok || id < 0 || id >= spriteCount) return {};
    Image im;
    Piece p[16];
    int n = pieces(id, p, 16);
    int x0 = 1 << 30, y0 = 1 << 30, x1 = -(1 << 30), y1 = -(1 << 30);
    for (int i = 0; i < n; i++) {
        x0 = p[i].x < x0 ? p[i].x : x0;
        y0 = p[i].y < y0 ? p[i].y : y0;
        x1 = p[i].x + p[i].w > x1 ? p[i].x + p[i].w : x1;
        y1 = p[i].y + p[i].h > y1 ? p[i].y + p[i].h : y1;
    }
    if (n == 0 || x1 <= x0 || y1 <= y0 || x1 - x0 > 512 || y1 - y0 > 512) return {};
    im.w = x1 - x0;
    im.h = y1 - y0;
    im.ox = -x0;
    im.oy = -y0;
    // Bound malformed sprite tables to the original allocation budget.
    if (cel < 0 || cel > 8 || im.w * cel > 512 || im.h * cel > 512) cel = 0;
    Image parts[16];
    for (int i = 0; i < n; ++i) {
        const Piece& c = p[i];
        parts[i] = vramImage(c.depth, c.tpx, c.tpy, c.cx, c.cy, c.u, c.v, c.w, c.h, semi, cel);
        im.scale = std::max(im.scale, parts[i].scale);
    }
    const int width = im.w * im.scale;
    im.rgba = (uint32_t*)calloc((size_t)width * im.h * im.scale, 4);
    for (int i = 0; i < n; ++i) {
        const Piece& c = p[i];
        const Image& part = parts[i];
        if (!im.rgba || !part.rgba) {
            free(part.rgba);
            continue;
        }
        int repeat = im.scale / part.scale; // a part without artwork keeps its native texels
        for (int y = 0; y < c.h * im.scale; ++y) {
            int v = (c.fy ? c.h * im.scale - 1 - y : y) / repeat;
            uint32_t* row = im.rgba + ((c.y - y0) * im.scale + y) * width + (c.x - x0) * im.scale;
            for (int x = 0; x < c.w * im.scale; ++x) {
                int u = (c.fx ? c.w * im.scale - 1 - x : x) / repeat;
                uint32_t t = part.rgba[v * c.w * part.scale + u];
                if (t) row[x] = t;
            }
        }
        free(part.rgba);
    }
    return im;
}

// Characters a font lacks, drawn here in its manner (5 pixels wide, capitals
// from row 1, small letters from row 3, the line's base on row 9): code
// 0x100 + their place in this list. The arrows are the menu's own with either
// font. The US font lacks the signs from _ to ~; the Japanese font lacks those
// but *, and Q, q, ' and #. The other letters and signs down to & it has, as
// narrow glyphs outside its one-byte codes, and fontCode takes them from it.
const struct {
    uint32_t c;
    const char* rows[11];
} extra[] = {
    {0x2190, {"", "", "", "..#", ".#", "#####", ".#", "..#", "", "", ""}}, // arrows
    {0x2192, {"", "", "", "..#", "...#", "#####", "...#", "..#", "", "", ""}},
    {0x2191, {"", "..#", ".###", "#.#.#", "..#", "..#", "..#", "..#", "..#", "..#", ""}},
    {0x2193, {"", "..#", "..#", "..#", "..#", "..#", "..#", "#.#.#", ".###", "..#", ""}},
    {'_', {"", "", "", "", "", "", "", "", "", "", "#####"}},
    {'\\', {"#", "#", ".#", ".#", "..#", "..#", "..#", "...#", "...#", "....#", "....#"}},
    {'|', {"..#", "..#", "..#", "..#", "..#", "..#", "..#", "..#", "..#", "..#", "..#"}},
    {';', {"", "", "", ".##", ".##", "", "", ".##", ".##", "..#", ".#"}},
    {'*', {"", "", "..#", "#.#.#", ".###", "#.#.#", "..#", "", "", "", ""}},
    {'<', {"", "", "....#", "...#", "..#", ".#", "..#", "...#", "....#", "", ""}},
    {'>', {"", "", "#", ".#", "..#", "...#", "..#", ".#", "#", "", ""}},
    {'^', {"..#", ".#.#", "#...#", "", "", "", "", "", "", "", ""}},
    {'`', {".#", "..#", "", "", "", "", "", "", "", "", ""}},
    {'~', {"", "", "", "", ".#..#", "#.##", "", "", "", "", ""}},
    {'B', {"", "####", "#...#", "#...#", "####", "#...#", "#...#", "#...#", "#...#", "####", ""}},
    {'H', {"", "#...#", "#...#", "#...#", "#...#", "#####", "#...#", "#...#", "#...#", "#...#", ""}},
    {'J', {"", "....#", "....#", "....#", "....#", "....#", "....#", "#...#", "#...#", ".###", ""}},
    {'K', {"", "#...#", "#..#", "#.#", "##", "##", "#.#", "#..#", "#...#", "#...#", ""}},
    {'Q', {"", ".###", "#...#", "#...#", "#...#", "#...#", "#...#", "#.#.#", "#..#", ".##.#", ""}},
    {'W', {"", "#...#", "#...#", "#...#", "#.#.#", "#.#.#", "#.#.#", "##.##", "##.##", "#...#", ""}},
    {'h', {"", "#", "#", "#.##", "##..#", "#...#", "#...#", "#...#", "#...#", "#...#", ""}},
    {'j', {"", "...#", "", "..##", "...#", "...#", "...#", "...#", "...#", "#..#", ".##"}},
    {'q', {"", "", "", ".####", "#...#", "#...#", "#...#", "#..##", ".##.#", "....#", "....#"}},
    {'v', {"", "", "", "#...#", "#...#", "#...#", ".#.#", ".#.#", "..#", "..#", ""}},
    {'z', {"", "", "", "#####", "....#", "...#", "..#", ".#", "#", "#####", ""}},
    {':', {"", "", "", ".##", ".##", "", "", ".##", ".##", "", ""}},
    {'\'', {"", "..#", "..#", ".#", "", "", "", "", "", "", ""}},
    {'!', {"", "..#", "..#", "..#", "..#", "..#", "..#", "..#", "", "..#", ""}},
    {'?', {"", ".###", "#...#", "....#", "...#", "..#", "..#", "..#", "", "..#", ""}},
    {'"', {"", ".#.#", ".#.#", "", "", "", "", "", "", "", ""}},
    {'#', {"", ".#.#", ".#.#", "#####", ".#.#", ".#.#", "#####", ".#.#", ".#.#", "", ""}},
    {'%', {"", ".#..#", "#.#.#", ".#.#", "...#", "..#", ".#", ".#.#", "#.#.#", "#..#", ""}},
    {'&', {"", ".##", "#..#", "#..#", ".##", ".#", "#.#.#", "#..#", "#..##", ".##.#", ""}},
    // Drawn for translations' fonts that use their places for letters of their own (knownFonts).
    {'4', {"", "...#", "..##", ".#.#", "#..#", "#####", "...#", "...#", "...#", "...#", ""}},
    {'b', {"", "#", "#", "#.##", "##..#", "#...#", "#...#", "#...#", "##..#", "#.##", ""}},
    {'k', {"", "#", "#", "#...#", "#..#", "#.#", "##", "#.#", "#..#", "#...#", ""}},
    {'m', {"", "", "", "##.#", "#.#.#", "#.#.#", "#.#.#", "#.#.#", "#.#.#", "#.#.#", ""}},
    {'[', {"", ".###", ".#", ".#", ".#", ".#", ".#", ".#", ".#", ".###", ""}},
    {']', {"", ".###", "...#", "...#", "...#", "...#", "...#", "...#", "...#", ".###", ""}},
};

// The fonts' narrow one-byte codes from 0x10, in their order; \1 for a code
// that is not a Latin character (the Japanese long vowel mark).
const char usNarrow[] = " +,-./0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ[]=abcdefghijklmnopqrstuvwxyz!\"#%&'():?";
const char jpNarrow[] = " ()+,-./0123456789=ACDEFGILMNOPRSTUVXYZ[]\1abcdefgiklmnoprstuwxy";

// Translations' fonts the menu knows (cd/verify.c names their discs), each read from its font (01/06),
// facts only: its narrow glyphs' characters (0: a glyph whose character is not known, or a letter of its
// own in a US letter's place: the menu draws that one, extra) and the US font's signs, where it has them
// (the arrows the menu's own, extra, as with the US font).
// Known by the header's narrow count and its first glyphs' FNV-1a 64. The US font's own (the undub and
// the Italian FMV translations') and a font none of these is (the substitute font) as before.
struct WideSign {
    char32_t c;
    int glyph;
};
struct KnownFont {
    int narrow;
    int hashed; // glyphs in the hash (its narrow ones; more where two fonts differ only after them)
    uint64_t hash;
    const char32_t* chars;
    const WideSign* wide;
    int wideCount;
    // Its letters drawn for a proportional print (some wider than the game's 8 pixels): printed so, as
    // the port prints its text in the game (system/gametext.c: 2 pixels between letters, a blank 4).
    bool proportional;
    int narrowFrom, narrowTo; // glyphs after its narrow ones its game prints narrow too (Megera's Cyrillic)
};

// Helsionium's German translation 1.03: the US font's layout with 110 narrow glyphs, the first 81 the US
// font's characters but four (where the US font has [ ] " ', ¡, a glyph of its own, another of its own
// and ’), then its accented letters, quotation marks and signs; its wide glyphs mostly two letters each.
const char32_t deNarrow[110] = {
    U' ', U'+', U',', U'-', U'.', U'/', U'0', U'1', U'2', U'3', U'4', U'5', U'6', U'7', U'8', U'9',
    U'A', U'B', U'C', U'D', U'E', U'F', U'G', U'H', U'I', U'J', U'K', U'L', U'M', U'N', U'O', U'P',
    U'Q', U'R', U'S', U'T', U'U', U'V', U'W', U'X', U'Y', U'Z', U'¡', 0, U'=', U'a', U'b', U'c',
    U'd', U'e', U'f', U'g', U'h', U'i', U'j', U'k', U'l', U'm', U'n', U'o', U'p', U'q', U'r', U's',
    U't', U'u', U'v', U'w', U'x', U'y', U'z', U'!', 0, U'#', U'%', U'&', U'’', U'(', U')', U':',
    U'?', U'à', U'á', U'‚', 0, U';', U'è', U'é', U'Ō', U'É', U'ì', U'í', U'ò', U'*', U'ō', U'ó',
    U'ö', U'„', U'“', U'ä', U'ū', U'ú', U'ü', U'‘', U'ā', U'ñ', U'Ä', U'Ö', U'Ü', U'ß',
};
const WideSign deWide[] = {
    {U'○', 195}, {U'□', 196},
    {U'−', 162}, {U'×', 163}, {U'＜', 164}, {U'＞', 165}, {U'％', 166}, {U'＆', 167},
    {U'＃', 170}, {U'／', 157},
};

// Atelier Traduction's French translation 1.1 (its undub too): a font of its own, its letters drawn for
// its proportional print, in the US font's order: its 81 characters, then its accented letters, ; * and
// the ligatures, 7 blanks; its wide signs redrawn, in the US font's order from glyph 157 (the US font's
// 105) and 182 (its 81).
const char32_t frNarrow[106] = {
    U' ', U'+', U',', U'-', U'.', U'/', U'0', U'1', U'2', U'3', U'4', U'5', U'6', U'7', U'8', U'9',
    U'A', U'B', U'C', U'D', U'E', U'F', U'G', U'H', U'I', U'J', U'K', U'L', U'M', U'N', U'O', U'P',
    U'Q', U'R', U'S', U'T', U'U', U'V', U'W', U'X', U'Y', U'Z', U'[', U']', U'=', U'a', U'b', U'c',
    U'd', U'e', U'f', U'g', U'h', U'i', U'j', U'k', U'l', U'm', U'n', U'o', U'p', U'q', U'r', U's',
    U't', U'u', U'v', U'w', U'x', U'y', U'z', U'!', U'"', U'#', U'%', U'&', U'\'', U'(', U')', U':',
    U'?', U'à', U'â', U'é', U'è', U'ê', U'ë', U'ï', U'î', U'ô', U'ù', U'û', U'ü', U'ç', U';', U'*',
    U'Ç', U'œ', U'Œ', 0, 0, 0, 0, 0, 0, 0,
};
const WideSign frWide[] = {
    {U'○', 195}, {U'□', 196}, {U'△', 197},
    {U'☆', 194}, {U'※', 198}, {U'−', 162}, {U'×', 163}, {U'＜', 164}, {U'＞', 165}, {U'％', 192},
    {U'＆', 167}, {U'＃', 170}, {U'／', 157}, {U'…', 178},
};

// The Spanish and the Italian translations (each in several sets, one font each): the US font's 81
// characters, then their accented letters, ; ¡ ¿, in the US font's places from 81; their signs as the
// French font's (from 157 and 182), the Italian font's ○ × △ □ in another order.
const char32_t esNarrow[106] = {
    U' ', U'+', U',', U'-', U'.', U'/', U'0', U'1', U'2', U'3', U'4', U'5', U'6', U'7', U'8', U'9',
    U'A', U'B', U'C', U'D', U'E', U'F', U'G', U'H', U'I', U'J', U'K', U'L', U'M', U'N', U'O', U'P',
    U'Q', U'R', U'S', U'T', U'U', U'V', U'W', U'X', U'Y', U'Z', U'[', U']', U'=', U'a', U'b', U'c',
    U'd', U'e', U'f', U'g', U'h', U'i', U'j', U'k', U'l', U'm', U'n', U'o', U'p', U'q', U'r', U's',
    U't', U'u', U'v', U'w', U'x', U'y', U'z', U'!', U'"', U'#', U'%', U'&', U'\'', U'(', U')', U':',
    U'?', U'à', U'á', U'â', U'Á', U';', U'è', U'é', U'È', U'É', U'ì', U'í', U'¡', U'Í', U'ò', U'ó',
    U'ö', U'Ó', U'Õ', U'¿', U'ù', U'ú', U'ü', U'Ú', U'ç', U'ñ',
};
const char32_t itNarrow[106] = {
    U' ', U'+', U',', U'-', U'.', U'/', U'0', U'1', U'2', U'3', U'4', U'5', U'6', U'7', U'8', U'9',
    U'A', U'B', U'C', U'D', U'E', U'F', U'G', U'H', U'I', U'J', U'K', U'L', U'M', U'N', U'O', U'P',
    U'Q', U'R', U'S', U'T', U'U', U'V', U'W', U'X', U'Y', U'Z', U'[', U']', U'=', U'a', U'b', U'c',
    U'd', U'e', U'f', U'g', U'h', U'i', U'j', U'k', U'l', U'm', U'n', U'o', U'p', U'q', U'r', U's',
    U't', U'u', U'v', U'w', U'x', U'y', U'z', U'!', U'"', U'#', U'%', U'&', U'\'', U'(', U')', U':',
    U'?', U'à', U'á', U'â', U'À', U';', U'è', U'é', U'È', U'É', U'ì', U'í', U'Ì', U'î', U'ò', U'ó',
    U'ö', U'Ò', U'Õ', U'¿', U'ù', U'ú', U'ü', U'Ù', U'ç', U'ñ',
};
const WideSign esWide[] = {
    {U'○', 195}, {U'□', 196}, {U'△', 197},
    {U'☆', 194}, {U'※', 198}, {U'−', 162}, {U'×', 163}, {U'＜', 164}, {U'＞', 165}, {U'％', 166},
    {U'＆', 167}, {U'＃', 170}, {U'／', 157}, {U'…', 178},
};
const WideSign itWide[] = {
    {U'○', 193}, {U'□', 197}, {U'△', 196},
    {U'☆', 194}, {U'※', 198}, {U'−', 162}, {U'×', 163}, {U'＜', 164}, {U'＞', 165}, {U'％', 166},
    {U'＆', 167}, {U'＃', 170}, {U'／', 157}, {U'…', 178},
};

// Perfect Works (its story mode's script too): the US font's characters but [ and ] (pictures of its
// own there), then * ; ö; its wide glyphs mostly pictures and letter pairs, the US font's signs in their
// places but ○ × △ □ (the standard script's in other places of those four) and its arrows redrawn.
const char32_t pwNarrow[84] = {
    U' ', U'+', U',', U'-', U'.', U'/', U'0', U'1', U'2', U'3', U'4', U'5', U'6', U'7', U'8', U'9',
    U'A', U'B', U'C', U'D', U'E', U'F', U'G', U'H', U'I', U'J', U'K', U'L', U'M', U'N', U'O', U'P',
    U'Q', U'R', U'S', U'T', U'U', U'V', U'W', U'X', U'Y', U'Z', 0, 0, U'=', U'a', U'b', U'c',
    U'd', U'e', U'f', U'g', U'h', U'i', U'j', U'k', U'l', U'm', U'n', U'o', U'p', U'q', U'r', U's',
    U't', U'u', U'v', U'w', U'x', U'y', U'z', U'!', U'"', U'#', U'%', U'&', U'\'', U'(', U')', U':',
    U'?', U'*', U';', U'ö',
};
const WideSign pwWide[] = {
    {U'○', 111}, {U'□', 96}, {U'△', 95}, {U'×', 94},
    {U'☆', 93}, {U'※', 97}, {U'−', 110}, {U'＜', 112}, {U'＞', 113}, {U'％', 91}, {U'＆', 92}, {U'＃', 118},
    {U'／', 105}, {U'…', 126},
};
// The US font's signs, where Perfect Works' story mode keeps them (Megera's Russian too: ruWide).
const WideSign usWide[] = {
    {U'○', 94}, {U'□', 95}, {U'△', 96}, {U'×', 111},
    {U'☆', 93}, {U'※', 97}, {U'−', 110}, {U'＜', 112}, {U'＞', 113}, {U'％', 91}, {U'＆', 92}, {U'＃', 118},
    {U'／', 105}, {U'…', 126},
};

// Megera's Russian: the US font with Cyrillic letters in some of its places (4 Ч, b Ь, k к, m т; its
// kana: Б Г Д Ж И Й Л П У Ф Ц Щ Ш Ы Э Ю Я and its small letters, printed narrow:
// gametext.h GT_MEGERA_NARROW_FROM), the rest as it was. The menu draws those four Latin letters
// (extra) and writes Russian as its text does, the letters Latin ones look like in Latin's places
// (З 3, и u, п n, д g...; read from its field dialogue); Ъ and ъ, which it lacks, the substitute font's.
const char32_t ruNarrow[81] = {
    U' ', U'+', U',', U'-', U'.', U'/', U'0', U'1', U'2', U'3', 0, U'5', U'6', U'7', U'8', U'9',
    U'A', U'B', U'C', U'D', U'E', U'F', U'G', U'H', U'I', U'J', U'K', U'L', U'M', U'N', U'O', U'P',
    U'Q', U'R', U'S', U'T', U'U', U'V', U'W', U'X', U'Y', U'Z', U'[', U']', U'=', U'a', 0, U'c',
    U'd', U'e', U'f', U'g', U'h', U'i', U'j', 0, U'l', 0, U'n', U'o', U'p', U'q', U'r', U's',
    U't', U'u', U'v', U'w', U'x', U'y', U'z', U'!', U'"', U'#', U'%', U'&', U'\'', U'(', U')', U':',
    U'?',
};

const WideSign ruWide[] = {
    {U'○', 94}, {U'□', 95}, {U'△', 96}, {U'×', 111}, {U'☆', 93}, {U'※', 97}, {U'−', 110}, {U'＜', 112},
    {U'＞', 113}, {U'％', 91}, {U'＆', 92}, {U'＃', 118}, {U'／', 105}, {U'…', 126},
    {U'А', 16}, {U'Б', 131}, {U'В', 17}, {U'Г', 132}, {U'Д', 133}, {U'Е', 20}, {U'Ё', 20}, {U'Ж', 134}, {U'З', 9},
    {U'И', 135}, {U'Й', 136}, {U'К', 26}, {U'Л', 137}, {U'М', 28}, {U'Н', 23}, {U'О', 30}, {U'П', 138}, {U'Р', 31},
    {U'С', 18}, {U'Т', 35}, {U'У', 139}, {U'Ф', 140}, {U'Х', 39}, {U'Ц', 141}, {U'Ч', 10}, {U'Ш', 143},
    {U'Щ', 142}, {U'Ы', 144}, {U'Ь', 46}, {U'Э', 145}, {U'Ю', 146}, {U'Я', 147}, {U'а', 45}, {U'б', 148},
    {U'в', 149}, {U'г', 150}, {U'д', 51}, {U'е', 49}, {U'ё', 49}, {U'ж', 151}, {U'з', 152}, {U'и', 65},
    {U'й', 153}, {U'к', 55}, {U'л', 154}, {U'м', 155}, {U'н', 156}, {U'о', 59}, {U'п', 58}, {U'р', 60}, {U'с', 47},
    {U'т', 57}, {U'у', 69}, {U'ф', 157}, {U'х', 68}, {U'ц', 158}, {U'ч', 159}, {U'ш', 161}, {U'щ', 160},
    {U'ы', 163}, {U'ь', 162}, {U'э', 165}, {U'ю', 164}, {U'я', 166},
};

#define SIGNS(t) t, (int)(sizeof(t) / sizeof(t[0]))
const KnownFont knownFonts[] = {
    {110, 110, 0x702b646d1bfa6601ull, deNarrow, SIGNS(deWide), false, 0, 0},  // German
    {106, 106, 0x3ae70c1c1b575641ull, frNarrow, SIGNS(frWide), true, 0, 0},   // French
    {106, 106, 0xb194e78092107595ull, esNarrow, SIGNS(esWide), false, 0, 0},  // Spanish
    {106, 106, 0xed0d304c0916bba5ull, itNarrow, SIGNS(itWide), false, 0, 0},  // Italian
    {84, 112, 0x1a77f43bc4ac6e76ull, pwNarrow, SIGNS(pwWide), false, 0, 0},   // Perfect Works
    {84, 112, 0x5b701d7310a12c6eull, pwNarrow, SIGNS(usWide), false, 0, 0},   // Perfect Works' story mode
    {81, 81, 0xb53703f45c28e0a9ull, ruNarrow, SIGNS(ruWide), false, 131, 167}, // Russian
};
#undef SIGNS

// The running font when it is one of those (asked when a glyph is first drawn: it can change with the disc).
const KnownFont* knownFont() {
    if (font == nullptr || fontFirst != 0x10) return nullptr;
    for (const KnownFont& k : knownFonts) {
        if (fontNarrow != k.narrow || fontGlyphs + k.hashed * 22 > fontSize) continue;
        uint64_t h = 0xcbf29ce484222325ull;
        for (int i = 0; i < k.hashed * 22; i++) h = (h ^ font[fontGlyphs + i]) * 0x100000001b3ull;
        if (h == k.hash) return &k;
    }
    return nullptr;
}

constexpr int FALLBACK_FONT_BASE = 0x40000;

int fallbackFontCode(uint32_t c) {
    auto end = japaneseFallback + sizeof(japaneseFallback) / sizeof(japaneseFallback[0]);
    auto glyph = std::lower_bound(japaneseFallback, end, c,
                                [](const auto& entry, uint32_t code) { return entry.unicode < code; });
    return glyph != end && glyph->unicode == c ? FALLBACK_FONT_BASE + (int)(glyph - japaneseFallback) : -1;
}

int fontCode(uint32_t c) {
    // A translation's font the menu knows (knownFonts: Megera's has the US
    // font's layout); else the font's own layout: its first code and narrow
    // glyphs tell the US font (81 from 0x10) from the Japanese one (63);
    // another has no table.
    if (const KnownFont* known = knownFont()) {
        // Its own letters and signs (an apostrophe and ’ each the other where it has only one); then
        // what the US font's other characters come from but the US font's wide signs (not where it has
        // them).
        for (uint32_t want = c, pass = 0; pass < 2; pass++) {
            for (int i = 0; i < known->narrow; i++) {
                if (known->chars[i] != 0 && want == known->chars[i]) return 0x10 + i;
            }
            if (want != U'\'' && want != U'’') break;
            want = want == U'\'' ? U'’' : U'\'';
        }
        for (int i = 0; i < known->wideCount; i++) {
            if (c == known->wide[i].c) return 0x10 + known->wide[i].glyph;
        }
        for (int i = 0; i < (int)(sizeof(extra) / sizeof(extra[0])); i++) {
            if (c == extra[i].c) return 0x100 + i;
        }
        int g = japaneseFont != nullptr ? gtUnicodeGlyph("JP", c, nullptr) : -1;
        return g >= 0 ? 0x20000 + g : fallbackFontCode(c);
    }
    const char* narrow = nullptr;
    bool us = false;
    if (font != nullptr && fontFirst == 0x10 && fontNarrow == (int)sizeof(usNarrow) - 1) {
        narrow = usNarrow;
        us = true;
    } else if (font != nullptr && fontFirst == 0x10 && fontNarrow == (int)sizeof(jpNarrow) - 1) {
        narrow = jpNarrow;
    }
    if (narrow == nullptr) {
        return fallbackFontCode(c);
    }
    if (c == U'’') c = U'\''; // neither font has ’, nor do the tables below: their apostrophe
    const char* at = c >= 0x20 && c < 0x7F ? strchr(narrow, (int)c) : nullptr;
    if (at != nullptr) {
        return 0x10 + (int)(at - narrow);
    }
    for (int i = 0; i < (int)(sizeof(japaneseCodes) / sizeof(japaneseCodes[0])); i++) {
        if (c == japaneseCodes[i].unicode) return 0x10000 + i;
    }
    // The Japanese font's other Latin letters and signs (its glyphs 232-248),
    // before the drawings of them here.
    if (!us && c < 0x80) {
        int own = gtUnicodeGlyph("JP", c, nullptr);
        if (own >= 0) return 0x20000 + own;
    }
    for (int i = 0; i < (int)(sizeof(extra) / sizeof(extra[0])); i++) {
        if (c == extra[i].c) {
            return 0x100 + i;
        }
    }
    // Any character of the game's own fonts (system/gametext.h maps every
    // glyph of both): the JP font's (the running one, or the JP image beside
    // the US game), else the running US font's (its kana and signs).
    int g = gtUnicodeGlyph("JP", c, nullptr);
    if (g >= 0 && (!us || japaneseFont != nullptr)) return 0x20000 + g;
    g = us ? gtUnicodeGlyph("US", c, nullptr) : -1;
    if (g >= 0) return 0x30000 + g;
    if (!us) {
        return fallbackFontCode(c);
    }
    switch (c) { // the US font's wide signs
    case 0x00D7: return 0x7F; // the multiplication sign
    case 0x2026: return 0x8E; // ...
    case 0x2606: return 0x6D; // star
    case 0x25CB: return 0x6E; // circle, square, triangle
    case 0x25A1: return 0x6F;
    case 0x25B3: return 0x70;
    default: return fallbackFontCode(c);
    }
}

bool fontGlyph(int code, uint8_t px[13][14], int* advance, uint8_t* indices) {
    memset(px, 0, 13 * 14);
    bool bits[11][12] = {};
    bool proportionalFallback = false, latinFallback = false, proportionalKnown = false;
    int inkWidth = 0;
    int count = (int)(sizeof(extra) / sizeof(extra[0]));
    if (code >= 0x100 && code < 0x100 + count && font != nullptr) {
        *advance = 8;
        for (int r = 0; r < 11; r++) {
            for (int c = 0; extra[code - 0x100].rows[r][c] != '\0' && c < 12; c++) {
                bits[r][c] = extra[code - 0x100].rows[r][c] == '#';
            }
        }
    } else {
        const uint8_t* data = font;
        int size = fontSize, at = -1;
        const uint16_t* fallback = nullptr;
        int jpCount = (int)(sizeof(japaneseCodes) / sizeof(japaneseCodes[0]));
        if (code >= FALLBACK_FONT_BASE &&
            code - FALLBACK_FONT_BASE < (int)(sizeof(japaneseFallback) / sizeof(japaneseFallback[0]))) {
            const auto& glyph = japaneseFallback[code - FALLBACK_FONT_BASE];
            fallback = glyph.rows;
            // Letters and marks that sit beside the game's Latin letters (tools/jukebox_font.py proportional).
            uint32_t u = glyph.unicode;
            proportionalFallback = u < 0x0530 || (u >= 0x2010 && u <= 0x2022) || u == 0x2039 || u == 0x203A ||
                                   (u >= 0x20A0 && u <= 0x20BF);
            latinFallback = proportionalFallback && !(u >= 0x0400 && u <= 0x052F);
            *advance = 12;
        } else if (code >= 0x20000 && code < 0x40000) {
            // A glyph of the JP font (0x20000 + n) or the US font (0x30000 + n).
            bool jp = code < 0x30000;
            int n = code & 0xFFFF;
            *advance = gtGlyphWide(jp ? "JP" : "US", n) ? 12 : 8;
            if (jp && fontNarrow != 63) {
                data = japaneseFont;
                size = japaneseFontSize;
                at = 14 + n * 22;
            } else {
                at = fontGlyphs + n * 22;
            }
        } else if (code >= 0x10000 && code < 0x10000 + jpCount) {
            int i = code - 0x10000;
            const auto& glyph = japaneseCodes[i];
            *advance = 12;
            if (fontNarrow == 63 && glyph.jp >= 0) at = fontGlyphs + glyph.jp * 22;
            else if (glyph.us >= 0 && fontNarrow == 81) at = fontGlyphs + glyph.us * 22;
            else if (japaneseFont && glyph.jp >= 0) {
                data = japaneseFont;
                size = japaneseFontSize;
                at = 14 + glyph.jp * 22;
            } else {
                for (const auto& g : japaneseFallback) if (g.unicode == glyph.unicode) fallback = g.rows;
            }
        } else {
            if (code < fontFirst || code >= fontTwoByte) return false;
            at = fontGlyphs + (code - fontFirst) * 22;
            const KnownFont* known = knownFont();
            const int g = code - fontFirst;
            *advance = g < fontNarrow || (known != nullptr && g >= known->narrowFrom && g < known->narrowTo) ? 8 : 12;
            proportionalKnown = known != nullptr && known->proportional && g < fontNarrow;
        }
        if (!fallback && (!data || at < 0 || at + 22 > size)) return false;
        // printDialogCharacter: row r's 12 pixels are the low byte's bits
        // 7..0, then the high byte's 7..4.
        static const int order[12] = {7, 6, 5, 4, 3, 2, 1, 0, 15, 14, 13, 12};
        for (int r = 0; r < 11; r++) {
            uint16_t row;
            if (fallback) row = fallback[r];
            else memcpy(&row, data + at + r * 2, 2);
            for (int c = 0; c < 12; c++) {
                bits[r][c] = (row >> order[c]) & 1;
                if (proportionalFallback && bits[r][c]) inkWidth = std::max(inkWidth, c + 1);
            }
        }
    }
    // A known font's letter printed proportionally: from its first inked column, as wide as its ink and
    // the gap after it (gtPenGlyph: the outlines and 2 pixels), a blank 4.
    if (proportionalKnown) {
        int first = 12, last = -1;
        for (int r = 0; r < 11; r++) {
            for (int c = 0; c < 12; c++) {
                if (bits[r][c]) first = std::min(first, c), last = std::max(last, c);
            }
        }
        if (last < 0) {
            *advance = 4;
        } else {
            for (int r = 0; r < 11; r++) {
                for (int c = 0; c < 12; c++) bits[r][c] = c + first < 12 && bits[r][c + first];
            }
            *advance = last - first + 3;
        }
    }
    // Its own width; a Latin letter or mark never less than the game's own letters' (8), so an
    // accented i keeps the place of an i.
    if (proportionalFallback && inkWidth > 0) *advance = latinFallback && inkWidth < 6 ? 8 : inkWidth + 2;
    // The game's packed dialogue plane ORs each stroke with the outline of
    // its neighbours. F1 normally flattens 1 and 3 to the same body colour.
    if (indices) memset(indices, 0, 13 * *advance);
    // Each pixel is drawn one right and one down of its place, with the
    // outline in the eight around it.
    for (int r = 0; r < 11; r++) {
        for (int c = 0; c < 12; c++) {
            for (int dy = 0; bits[r][c] && dy < 3; dy++) {
                for (int dx = 0; dx < 3; dx++) {
                    px[r + dy][c + dx] |= 2;
                    if (indices && c + 1 < *advance && c + dx < *advance)
                        indices[(r + dy) * *advance + c + dx] |= (dx == 1 && dy == 1) ? 1 : 2;
                }
            }
        }
    }
    for (int r = 0; r < 11; r++) {
        for (int c = 0; c < 12; c++) {
            if (bits[r][c]) {
                px[r + 1][c + 1] = 1;
            }
        }
    }
    for (int r = 0; r < 13; r++) {
        for (int c = 0; c < 14; c++) {
            px[r][c] = px[r][c] == 1 ? 1 : px[r][c] ? 2 : 0;
        }
    }
    return true;
}

void fontColors(uint16_t* body, uint16_t* outline) {
    uiGameFontColors(body, outline);
}

} // namespace assets
