/* The disc's chapter titles when the system has no Shift-JIS converter.
 * Generate ../jis0208.h with this Python 3 snippet (stdout):

print("/" + "* Generated with Python's shift_jis codec by the snippet in test/sjistest.c. *" + "/")
print("static const uint16_t jis0208[94][94] = {")
for row in range(94):
    lead = (0x81 if row < 62 else 0xc1) + row // 2
    cells = []
    for col in range(94):
        trail = 0x9f + col if row % 2 else 0x40 + col + (col >= 63)
        try:
            char = bytes([lead, trail]).decode("shift_jis")
        except UnicodeDecodeError:
            char = ""
        cells.append(f"0x{ord(char):04x}" if char else "0")
    print("    {")
    for i in range(0, 94, 12):
        print("        " + ", ".join(cells[i:i+12]) + ",")
    print("    },")
print("};")

 */
#include <SDL3/SDL.h>
#include <errno.h>
#if defined(__linux__) && !defined(__ANDROID__)
#include <iconv.h>
#endif

/* Make the real story reader take exactly the no-converter path. */
#define SDL_iconv_string(...) NULL
#include "../tables.c"
#undef SDL_iconv_string

static int checks, failures;
#include "test/check.h"

static const char* image;
const char* cdSwapPath(int i) { return i == 0 ? image : NULL; }
void tablesSoundReset(void) {}
void tablesBattleReset(void) {}

static void sample(const uint8_t* bytes, int n, const char* want) {
    char* got = sjisFallback(bytes, n);
    EXPECT(got && !strcmp(got, want));
    free(got);
}

#if defined(__linux__) && !defined(__ANDROID__)
/* Compare before foldWide. Test the holes too, using strict iconv so an
 * invalid pair cannot silently become a single-byte character. */
static int grid(iconv_t cd) {
    int assigned = 0, different = 0;
    for (int lead = 0x81; lead <= 0xef; lead++) {
        if (lead > 0x9f && lead < 0xe0) continue;
        for (int trail = 0x40; trail <= 0xfc; trail++) {
            if (trail == 0x7f) continue;
            uint8_t bytes[2] = {lead, trail};
            char want[8] = {0}, *in = (char*)bytes, *out = want;
            size_t left = 2, room = sizeof want - 1;
            if (iconv(cd, &in, &left, &out, &room) == (size_t)-1) {
                CHECK(errno == EILSEQ);
                strcpy(want, "?");
            } else {
                CHECK(!left);
                assigned++;
            }
            char* got = sjisFallback(bytes, 2);
            if (!got || strcmp(got, want)) {
                if (!different) fprintf(stderr, "first mismatch at %02X%02X\n", lead, trail);
                different++;
            }
            free(got);
        }
    }
    printf("Shift-JIS grid: %d assigned, %d differences in 94 x 94\n", assigned, different);
    EXPECT(assigned == 6879 && different == 0);
    return 0;
}

static int chapters(iconv_t cd) {
    CHECK(!strcmp(xgTablesRegion(), "JP"));
    int size;
    uint8_t* file = tablesRead(xgTablesDisc(), 0x11, 1, &size);
    CHECK(file != NULL);
    int line = 0, different = 0;
    for (int i = 0; i < size;) {
        int start = i;
        while (i < size && file[i] != '\n') i++;
        char want[96] = {0}, *in = (char*)file + start, *out = want;
        size_t left = i - start, room = sizeof want - 1;
        CHECK(iconv(cd, &in, &left, &out, &room) != (size_t)-1 && !left);
        foldWide(want);
        different += strcmp(xgStoryName(line++), want) != 0;
        i++;
    }
    printf("Japanese disc: %d lines, %d chapters, %d differences\n", line, xgStoryChapterCount(), different);
    EXPECT(line == xgStoryCount() && xgStoryChapterCount() == 68 && !different);
    free(file);
    resetAll();
    return 0;
}
#endif

int main(int argc, char** argv) {
    sample(NULL, 0, "");
    sample((uint8_t[]){0x82, 0xa0}, 1, "?"); /* a valid trail beyond n is still out of bounds */
    sample((uint8_t[]){'A', 0x82}, 2, "A?");
    sample((uint8_t[]){0x81, 0xad}, 2, "?"); /* unassigned */
    sample((uint8_t[]){0x82, 0x20, 'x'}, 3, "? x");
    sample((uint8_t[]){0x80, 'B', 0xff}, 3, "?B?");
    sample((uint8_t[]){0xa1, 0xb6, 0xde, 0xdf}, 4, "｡ｶﾞﾟ");
    sample((uint8_t[]){0x82, 0xa0, 'A', 0x82}, 4, "あA?");
#if defined(__linux__) && !defined(__ANDROID__)
    iconv_t cd = iconv_open("UTF-8", "SHIFT-JIS");
    CHECK(cd != (iconv_t)-1);
    CHECK(!grid(cd));
    if (argc > 1) {
        image = argv[1];
        CHECK(!chapters(cd));
    } else puts("Japanese chapter comparison skipped (no disc)");
    iconv_close(cd);
#else
    (void)argc;
    (void)argv;
#endif
    printf("sjistest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
