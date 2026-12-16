/* The movie subtitles of a translation patch's image (cd/pwsubs.c), disc-free: the pair list, the descriptor
 * and the events read from a synthetic file table, the subtitle file served as synthetic mode-2 form-1 sectors
 * by a stub of cdReadRawSector, and the picture decoded for a synthetic 24-bit display. Every byte is made up
 * here; no game or patch data.
 *
 * The table holds two pairs (a decoy for another movie first, then ours), one descriptor naming file 2 of the
 * subtitle directory and two events: e0 frames 5..9 (bitmap across the file's first sector boundary), e1
 * frames 12..19. Each case rebuilds the tables and gives the subtitle file its own LBA, so neither readFile's
 * cache nor decode's lets a case pass on an earlier one's data.
 *
 *   good        frame 5: pwSubsMovie 1, a 32x2 picture, every pixel (palette entry to RGBA, opacity out of
 *               128 to 255), its place and scale in the target
 *   choice      frame 4 (before e0) and 10 (e0's end, before e1) and 20 (past all) show nothing; frame 12
 *               shows e1 at its own row
 *   slices      endSlice 40 (640 pixels) is accepted at its place; 41 is refused
 *   descriptor  an address below or past PW's area, or misaligned (a valid descriptor written there): none
 *   events      a range not a multiple of 24, empty or reversed, or over 256 events: none
 *   event       a bitmap one byte past the file's end, B not a multiple of 8, B 0, a start not a row: none
 *   file        a file of 64 bytes, a form-2 or mode-1 sector, an unreadable sector: none
 *   gates       the feature off, a 15-bit movie, a single buffer, a directory not starting at entry 0: none
 *   stop        pcPwSubsStop: pwSubsMovie 0 and no picture */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "cd/cd.h"
#include "common.h"
#include "gpu/gpu_internal.h"
#include "pc_perfectworks.h"
#include "pc_pwrules.h"
#include "cd/pwsubs.h"

static int failures, checks;
#define EXPECT(name, cond, ...)                                                                                       \
    do {                                                                                                              \
        checks++;                                                                                                     \
        if (!(cond)) {                                                                                                \
            failures++;                                                                                               \
            printf("FAIL (%s) %s:%d: %s: ", name, __FILE__, __LINE__, #cond);                                         \
            printf(__VA_ARGS__);                                                                                      \
            printf("\n");                                                                                             \
        }                                                                                                             \
    } while (0)

enum {
    TABLE_BYTES = 0x8000,
    MOVIE_DIR = 0x18,
    MOVIE_ENTRY = 9, /* the movie's table entry: its file number 10 in a directory starting at entry 0 */
    SUB_DIR = 0x2B,
    SUB_BASE = 100,  /* the subtitle directory's first entry + 1 */
    SUB_NUMBER = 2,  /* the descriptor's file: table entry SUB_BASE - 1 + SUB_NUMBER - 1 */
    BITMAP = 2040,   /* e0's bitmap: 8 bytes in the first sector, 24 in the second */
    B = 16,          /* bytes of one column: 2 rows */
    COLUMNS = 2,
    FILE_SIZE = BITMAP + COLUMNS * B,
};

#define TABLE_BASE 0x80010004u
#define PAIRS 0x80017208u
#define DESC 0x80017300u
#define DECOY_DESC 0x80017340u
#define EVENTS 0x80017400u

/* ---- the stubs ---- */

static u8 table[TABLE_BYTES];
static u16 dirs[0x40];
u8* fatFileTableBuffer = table;
u16* fatDirectoryTableBuffer = dirs;

static int featureOn;
int pcPerfectWorks(int feature) {
    return featureOn && feature == PW_FMV_SUBTITLES;
}

static GpuDisplay display;
const GpuDisplay* gpuDisplay(void) {
    return &display;
}

static uint8_t fileBytes[4096];
static int servedLba, servedMode, servedSubmode, servedSectors, unreadable;
int cdReadRawSector(int lba, uint8_t out[CD_RAW_SECTOR]) {
    if (unreadable || lba < servedLba || lba >= servedLba + servedSectors) return 0;
    memset(out, 0, CD_RAW_SECTOR);
    out[15] = (uint8_t)servedMode;
    out[16] = out[20] = 0;
    out[18] = out[22] = (uint8_t)servedSubmode;
    memcpy(out + 24, fileBytes + (size_t)(lba - servedLba) * 2048, 2048);
    return 1;
}

/* ---- the fixtures ---- */

static void put32(uint32_t address, uint32_t v) {
    uint8_t* p = table + (address - TABLE_BASE);
    p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8), p[2] = (uint8_t)(v >> 16), p[3] = (uint8_t)(v >> 24);
}
static void put16(uint32_t address, unsigned v) {
    uint8_t* p = table + (address - TABLE_BASE);
    p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8);
}

static void putDescriptor(uint32_t at, uint32_t number, uint32_t first, uint32_t end) {
    put32(at, number);
    put32(at + 4, first);
    put32(at + 8, end);
    put32(at + 12, 0x80100000u);
}

static void putEvent(int i, uint32_t bitmap, unsigned column, unsigned start, unsigned firstSlice, unsigned endSlice,
                     unsigned firstFrame, unsigned endFrame) {
    uint32_t at = EVENTS + 24u * (unsigned)i;
    put32(at, bitmap);
    put16(at + 4, column);
    put16(at + 6, start);
    put16(at + 8, 0x5A5A);
    put16(at + 10, firstSlice);
    put16(at + 12, endSlice);
    put16(at + 14, 0x5A5A);
    put16(at + 16, firstFrame);
    put16(at + 18, endFrame);
    put16(at + 20, firstFrame);
    put16(at + 22, endFrame);
}

/* The palette: distinct bytes per channel (so a swap of red and blue shows), and opacities with what each must
 * become out of 255. */
static const uint8_t opacity[16] = {0, 128, 64, 200, 1, 127, 32, 96, 128, 128, 128, 128, 128, 128, 128, 128};
static const uint8_t alpha255[16] = {0, 255, 128, 255, 2, 253, 64, 191, 255, 255, 255, 255, 255, 255, 255, 255};
static uint8_t bitmapByte(int column, int row, int k) {
    return (uint8_t)(column * 0x35 + row * 0x11 + k * 0x07 + 0x31);
}

static int nextLba = 1000;
/* The subtitle file's table entry (number SUB_NUMBER) at a new LBA, `size` bytes. */
static void putFile(int size) {
    int entry = SUB_BASE - 1 + SUB_NUMBER - 1;
    uint8_t* p = table + entry * 7;
    servedLba = nextLba;
    nextLba += 8;
    servedSectors = (size + 2047) / 2048;
    p[0] = (uint8_t)servedLba, p[1] = (uint8_t)(servedLba >> 8), p[2] = (uint8_t)(servedLba >> 16);
    p[3] = (uint8_t)size, p[4] = (uint8_t)(size >> 8), p[5] = (uint8_t)(size >> 16), p[6] = (uint8_t)(size >> 24);
}

static void setup(void) {
    memset(table, 0, sizeof(table));
    memset(dirs, 0, sizeof(dirs));
    memset(fileBytes, 0xEE, sizeof(fileBytes));
    dirs[MOVIE_DIR] = 1;
    dirs[SUB_DIR] = SUB_BASE;
    /* the pairs: a decoy for entry 3 (its descriptor naming a file that is not there), ours, the end */
    put32(PAIRS, DECOY_DESC);
    put32(PAIRS + 4, 3);
    put32(PAIRS + 8, DESC);
    put32(PAIRS + 12, MOVIE_ENTRY);
    put32(PAIRS + 16, 0);
    putDescriptor(DECOY_DESC, 7, EVENTS, EVENTS + 24);
    putDescriptor(DESC, SUB_NUMBER, EVENTS, EVENTS + 48);
    putEvent(0, BITMAP, B, 3 * 48, 2, 4, 5, 10);
    putEvent(1, BITMAP, B, 0, 2, 4, 12, 20);
    for (int i = 0; i < 16; i++) {
        fileBytes[i * 4 + 0] = (uint8_t)(0x10 + i);
        fileBytes[i * 4 + 1] = (uint8_t)(0x40 + i);
        fileBytes[i * 4 + 2] = (uint8_t)(0x80 + i);
        fileBytes[i * 4 + 3] = opacity[i];
    }
    for (int c = 0; c < COLUMNS; c++)
        for (int y = 0; y < B / 8; y++)
            for (int k = 0; k < 8; k++) fileBytes[BITMAP + c * B + y * 8 + k] = bitmapByte(c, y, k);
    putFile(FILE_SIZE);
    servedMode = 2;
    servedSubmode = 0x08;
    unreadable = 0;
    featureOn = 1;
    memset(&display, 0, sizeof(display));
    display.x = 30; /* halfwords: 20 24-bit pixels */
    display.y = 8;
    display.w = 320;
    display.h = 240;
    display.rgb24 = 1;
    display.enabled = 1;
    pcPwSubsStop();
}

static const int dest[4] = {10, 20, 640, 480}; /* scale 2 each way */

/* The player completes movie frame `frame` (rows 0..239, halfwords 0..479), then the overlay asks. */
static int frameWith(int frame, int rgb24, int single, int directory, PwSubsPicture* p) {
    memset(p, 0, sizeof(*p));
    pcPwSubsFrame(MOVIE_ENTRY + 1, directory, frame, 0, 0, 480, 240, rgb24, single);
    return pwSubsPicture(dest, p);
}
static int frameAt(int frame, PwSubsPicture* p) {
    return frameWith(frame, 1, 0, MOVIE_DIR, p);
}

/* A case that must show nothing; `movie`: what pwSubsMovie must say (-1: either). */
static void none(const char* name, int frame, int movie) {
    PwSubsPicture p;
    int got = frameAt(frame, &p);
    EXPECT(name, got == 0, "a picture %dx%d", p.w, p.h);
    if (movie >= 0) EXPECT(name, pwSubsMovie() == movie, "pwSubsMovie %d", pwSubsMovie());
}

/* ---- the cases ---- */

static void checkPixels(const char* name, const PwSubsPicture* p) {
    int bad = 0;
    for (int c = 0; c < COLUMNS; c++)
        for (int y = 0; y < B / 8; y++)
            for (int x = 0; x < 16; x++) {
                uint8_t byte = bitmapByte(c, y, x / 2);
                int index = x & 1 ? byte >> 4 : byte & 15;
                const uint8_t* o = p->rgba + ((size_t)y * p->w + c * 16 + x) * 4;
                if (o[0] != 0x80 + index || o[1] != 0x40 + index || o[2] != 0x10 + index || o[3] != alpha255[index]) {
                    if (bad++ < 4)
                        printf("  pixel %d,%d: %02X %02X %02X %02X, wanted index %d\n", c * 16 + x, y, o[0], o[1],
                               o[2], o[3], index);
                }
            }
    EXPECT(name, bad == 0, "%d pixels differ", bad);
}

static void caseGood(void) {
    setup();
    PwSubsPicture p;
    int got = frameAt(5, &p);
    EXPECT("good", got == 1, "no picture");
    EXPECT("good", pwSubsMovie() == 1, "pwSubsMovie %d", pwSubsMovie());
    if (!got) return;
    EXPECT("good", p.w == 32 && p.h == 2, "%dx%d", p.w, p.h);
    /* x: dest 10 + (slice 2 x 16 - display x 30 x 2/3) x 2; y: dest 20 + (row 0 + start 3 - display 8) x 2 */
    EXPECT("good", p.x == 34.0f && p.y == 10.0f, "at %g,%g", p.x, p.y);
    EXPECT("good", p.sx == 2.0f && p.sy == 2.0f, "scale %g,%g", p.sx, p.sy);
    /* first byte 0x31: pixel 0 entry 1 (opacity 128), pixel 1 entry 3 (200, clamped) */
    EXPECT("good", !memcmp(p.rgba, "\x81\x41\x11\xFF\x83\x43\x13\xFF", 8), "%02X %02X %02X %02X %02X %02X %02X %02X",
           p.rgba[0], p.rgba[1], p.rgba[2], p.rgba[3], p.rgba[4], p.rgba[5], p.rgba[6], p.rgba[7]);
    checkPixels("good", &p);
    /* every opacity's conversion, through a byte of one entry: column 0 row 0 bytes become entries i, i */
    for (int i = 0; i < 16; i++) {
        setup();
        uint8_t entry = (uint8_t)(i | i << 4);
        fileBytes[BITMAP] = entry;
        putEvent(0, BITMAP, B, 3 * 48, 2, 4, 5, 10);
        got = frameAt(5, &p);
        EXPECT("good", got == 1 && p.rgba[3] == alpha255[i] && p.rgba[7] == alpha255[i] && p.rgba[0] == 0x80 + i &&
                           p.rgba[2] == 0x10 + i,
               "entry %d opacity %d: %d, %d", i, opacity[i], got ? p.rgba[3] : -1, got ? p.rgba[7] : -1);
    }
}

static void caseChoice(void) {
    setup();
    none("before first", 4, 1);
    setup();
    none("at end frame", 10, 1);
    setup();
    none("past all", 20, 1);
    setup();
    PwSubsPicture p;
    int got = frameAt(9, &p);
    EXPECT("last frame", got == 1 && p.y == 10.0f, "got %d at %g", got, p.y);
    setup();
    got = frameAt(12, &p);
    EXPECT("second event", got == 1, "no picture");
    if (got) EXPECT("second event", p.x == 34.0f && p.y == 4.0f && p.w == 32 && p.h == 2, "%dx%d at %g,%g", p.w,
                    p.h, p.x, p.y);
}

static void caseSlices(void) {
    setup();
    putEvent(0, BITMAP, B, 3 * 48, 38, 40, 5, 10);
    PwSubsPicture p;
    int got = frameAt(5, &p);
    EXPECT("slice 40", got == 1, "no picture");
    /* x: 10 + (38 x 16 - 20) x 2 */
    if (got) EXPECT("slice 40", p.w == 32 && p.x == 1186.0f, "%d wide at %g", p.w, p.x);
    if (got) checkPixels("slice 40", &p);
    setup();
    putEvent(0, BITMAP, B, 3 * 48, 39, 41, 5, 10);
    none("slice 41", 5, 1);
    setup();
    putEvent(0, BITMAP, B, 3 * 48, 4, 4, 5, 10);
    none("no slices", 5, 1);
}

static void badDescriptor(const char* name, uint32_t address, int writable) {
    setup();
    put32(PAIRS + 8, address);
    if (writable) putDescriptor(address, SUB_NUMBER, EVENTS, EVENTS + 48);
    none(name, 5, 0);
}

static void caseDescriptor(void) {
    badDescriptor("descriptor below area", 0x80017100u, 1);
    badDescriptor("descriptor at area end", 0x80018000u, 0);
    badDescriptor("descriptor past area end", 0x80017FF8u, 0);
    badDescriptor("descriptor misaligned", 0x80017302u, 1);
    badDescriptor("descriptor misaligned", 0x80017301u, 1);
    /* the last place it fits is accepted (the bounds are not one short) */
    setup();
    put32(PAIRS + 8, 0x80017FF0u);
    putDescriptor(0x80017FF0u, SUB_NUMBER, EVENTS, EVENTS + 48);
    PwSubsPicture p;
    EXPECT("descriptor at area's last 16", frameAt(5, &p) == 1, "no picture");
    /* the list ends at a zero address: our pair past it is not found */
    setup();
    put32(PAIRS + 8, 0);
    none("pair past the end", 5, 0);
}

static void caseEvents(void) {
    setup();
    putDescriptor(DESC, SUB_NUMBER, EVENTS, EVENTS + 48 + 4);
    none("range not of 24", 5, 0);
    setup();
    putDescriptor(DESC, SUB_NUMBER, EVENTS, EVENTS + 20);
    none("range under 24", 5, 0);
    setup();
    putDescriptor(DESC, SUB_NUMBER, EVENTS, EVENTS);
    none("range empty", 5, 0);
    setup();
    putDescriptor(DESC, SUB_NUMBER, EVENTS + 48, EVENTS);
    none("range reversed", 5, 0);
    setup();
    putDescriptor(DESC, SUB_NUMBER, EVENTS, EVENTS + 257 * 24);
    none("over 256 events", 5, 0);
    setup();
    putDescriptor(DESC, SUB_NUMBER, EVENTS, EVENTS + 129 * 24); /* 24 bytes past the area's end */
    none("range past area", 5, 0);
    setup();
    putDescriptor(DESC, SUB_NUMBER, 0x80017100u, 0x80017100u + 48);
    none("range below area", 5, 0);
}

static void caseEvent(void) {
    /* the file one byte short of e0's bitmap */
    setup();
    putFile(FILE_SIZE - 1);
    none("bitmap past file end", 5, 1);
    setup();
    putEvent(0, BITMAP + 1, B, 3 * 48, 2, 4, 5, 10);
    none("bitmap one past", 5, 1);
    setup();
    putEvent(0, BITMAP, 12, 3 * 48, 2, 4, 5, 10);
    none("B 12", 5, 1);
    setup();
    putEvent(0, BITMAP, 0, 3 * 48, 2, 4, 5, 10);
    none("B 0", 5, 1);
    setup();
    putEvent(0, BITMAP, B, 3 * 48 + 3, 2, 4, 5, 10);
    none("start not a row", 5, 1);
    setup();
    putEvent(0, 32, B, 3 * 48, 2, 4, 5, 10);
    none("bitmap in the palette", 5, 1);
}

static void caseFile(void) {
    setup();
    putFile(64);
    none("file of 64 bytes", 5, 0);
    setup();
    servedSubmode = 0x28;
    none("form-2 sector", 5, 0);
    setup();
    servedMode = 1;
    none("mode-1 sector", 5, 0);
    setup();
    unreadable = 1;
    none("unreadable sector", 5, 0);
    /* a failed read leaves no file: the same entry read well afterwards shows */
    servedSubmode = 0x08;
    unreadable = 0;
    PwSubsPicture p;
    EXPECT("read after a failure", frameAt(5, &p) == 1, "no picture");
    setup();
    dirs[SUB_DIR] = 0;
    none("no subtitle directory", 5, 0);
}

static void caseGates(void) {
    PwSubsPicture p;
    setup();
    featureOn = 0;
    none("feature off", 5, 0);
    setup();
    EXPECT("15-bit movie", frameWith(5, 0, 0, MOVIE_DIR, &p) == 0 && pwSubsMovie() == 0, "shown");
    setup();
    EXPECT("single buffer", frameWith(5, 1, 1, MOVIE_DIR, &p) == 0 && pwSubsMovie() == 0, "shown");
    setup();
    dirs[MOVIE_DIR] = 5;
    EXPECT("directory past entry 0", frameWith(5, 1, 0, MOVIE_DIR, &p) == 0 && pwSubsMovie() == 0, "shown");
    setup();
    display.rgb24 = 0;
    EXPECT("15-bit display", frameAt(5, &p) == 0 && pwSubsMovie() == 1, "shown");
    setup();
    display.y = 300; /* its middle row past the frame's */
    EXPECT("another frame shown", frameAt(5, &p) == 0, "shown");
}

static void caseStop(void) {
    setup();
    PwSubsPicture p;
    EXPECT("stop", frameAt(5, &p) == 1 && pwSubsMovie() == 1, "no picture before stop");
    pcPwSubsStop();
    EXPECT("stop", pwSubsMovie() == 0, "pwSubsMovie %d", pwSubsMovie());
    memset(&p, 0, sizeof(p));
    EXPECT("stop", pwSubsPicture(dest, &p) == 0, "a picture %dx%d", p.w, p.h);
}

int main(void) {
    caseGood();
    caseChoice();
    caseSlices();
    caseDescriptor();
    caseEvents();
    caseEvent();
    caseFile();
    caseGates();
    caseStop();
    printf("%s: %d checks, %d failures\n", failures ? "FAIL" : "ok", checks, failures);
    return failures != 0;
}
