/* The speaker's line of a field's talk text (npc_speaker.h), on made-up
 * bytes: each font's quote and two-byte codes, and the data's end. */
#include "../npc_speaker.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks;
static char at[32]; /* the case under test */
#define CHECK_CONTEXT fprintf(stderr, "%s: ", at)
#include "test/check.h"

typedef struct {
    const char* bytes;
    int size;
    char region;
    int want;
} Case;

#define BYTES(s) s, (int)sizeof(s) - 1

static const Case cases[] = {
    /* The quote is the region's own. */
    {BYTES("\x20\x21\x22\x01\x58\x30"), 'U', 3},
    {BYTES("\x20\x21\x22\x01\x58\x30"), 'J', 0},
    {BYTES("\x20\x21\x22\x01\x5C\x30"), 'J', 3},
    {BYTES("\x20\x21\x22\x01\x5C\x30"), 'U', 0},
    /* A two-byte code's second byte ends no line; US 0xF8 is a code of one byte. */
    {BYTES("\xF8\x01\x21\x01\x5C"), 'J', 3},
    {BYTES("\xF9\x00\x21\x01\x5C"), 'J', 3},
    {BYTES("\xF8\x01\x58"), 'U', 1},
    {BYTES("\xFE\x01\x21\x01\x58"), 'U', 3},
    /* No new line, a code that is no glyph, an empty line. */
    {BYTES("\x20\x21\x00"), 'U', 0},
    {BYTES("\x0F\x05\x02\x01\x58"), 'U', 0},
    {BYTES("\x01\x58"), 'U', 0},
    /* The data ends before the quote, or inside a two-byte code. */
    {BYTES("\x20\x01"), 'U', 0},
    {BYTES("\xF8"), 'J', 0},
};

/* The answer for a copy of exactly size bytes: a read past it is out of the allocation. */
static int speakerBytes(const void* bytes, int size, int region) {
    uint8_t* exact = malloc((size_t)size);
    if (exact == NULL) return -1;
    memcpy(exact, bytes, (size_t)size);
    int n = xgSpeakerBytes(exact, size, region);
    free(exact);
    return n;
}

int main(void) {
    for (unsigned n = 0; n < sizeof(cases) / sizeof(cases[0]); ++n) {
        const Case* c = &cases[n];
        snprintf(at, sizeof(at), "case %u (%c)", n, c->region);
        CHECK(speakerBytes(c->bytes, c->size, c->region) == c->want);
    }

    /* The longest line is 32 bytes, a two-byte code across the limit too long. */
    snprintf(at, sizeof(at), "long lines");
    uint8_t line[35];
    memset(line, 0x20, sizeof(line));
    line[32] = 0x01;
    line[33] = 0x58;
    CHECK(speakerBytes(line, 34, 'U') == 32);
    line[32] = 0x20;
    line[33] = 0x01;
    line[34] = 0x58;
    CHECK(speakerBytes(line, 35, 'U') == 0);
    line[31] = 0xFE;
    CHECK(speakerBytes(line, 35, 'U') == 0);

    /* What follows the data would complete the line: it is not read. */
    snprintf(at, sizeof(at), "cut lines");
    static const uint8_t one[] = {0x20, 0x01, 0x58};
    CHECK(xgSpeakerBytes(one, 3, 'U') == 1);
    CHECK(xgSpeakerBytes(one, 2, 'U') == 0);
    CHECK(xgSpeakerBytes(one, 1, 'U') == 0);
    CHECK(xgSpeakerBytes(one, 0, 'U') == 0);
    CHECK(xgSpeakerBytes(one, -1, 'U') == 0);
    static const uint8_t two[] = {0xF8, 0x21, 0x01, 0x5C};
    CHECK(xgSpeakerBytes(two, 4, 'J') == 2);
    CHECK(xgSpeakerBytes(two, 1, 'J') == 0);

    printf("NPC speakers: %d checks passed\n", checks);
    return 0;
}
