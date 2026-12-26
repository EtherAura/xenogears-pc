/* The game's own tint over a finished scene (scene_tint.h), read from the
 * ordering table before it is drawn: the faders that take their colour off
 * the picture, and nothing else that is linked there. */
#include <stdio.h>

#include "gpu/scene_tint.h"
#include "test/check.h"

static int checks;

/* An ordering table of a few packets, each linked to the next. */
static struct { OTag tag; uint32_t word[4]; } packet[8];
static int packets;

static void begin(void) {
    packets = 0;
    packet[0].tag = OT_LINK_MASK;
}
static void add(int words, uint32_t a, uint32_t b, uint32_t c) {
    int k = packets++;
    packet[k].tag = OT_LEN(words) | OT_LINK(&packet[k + 1]);
    packet[k].word[0] = a;
    packet[k].word[1] = b;
    packet[k].word[2] = c;
    packet[k + 1].tag = OT_LINK_MASK; /* an entry with nothing in it, the last */
}

enum { AVERAGE, SUM, LESS }; /* a draw mode's ways to blend */
static void mode(int blend) { add(2, 0xE1000000u | (uint32_t)blend << 5, 0xE2000000u, 0); }
static void tile(uint32_t code, int width, int height) { add(3, code, 0, (uint32_t)height << 16 | (uint32_t)width); }

/* Whether the table's tint is this, 0..255 a channel. */
static int takes(int r, int g, int b) {
    float tint[3];
    sceneTintAhead(&packet[0].tag, tint);
    return tint[0] == (float)r / 255.0f && tint[1] == (float)g / 255.0f && tint[2] == (float)b / 255.0f;
}

int main(void) {
    enum { MEMORIES = 0x62963C32 }; /* Fei's memories: blue first in the word */
    begin();
    CHECK(takes(0, 0, 0));
    /* The field's fader, with the interface before and after it. */
    mode(AVERAGE);
    tile(0x62404040, 200, 60);
    mode(LESS);
    tile(MEMORIES, 320, 224);
    mode(AVERAGE);
    tile(0x62404040, 320, 224);
    CHECK(takes(0x32, 0x3C, 0x96));
    /* Both faders at once: what each takes, up to all of it. */
    begin();
    mode(LESS);
    tile(MEMORIES, 320, 224);
    mode(LESS);
    tile(0x62C83C32, 320, 224);
    CHECK(takes(0x64, 0x78, 0xFF));
    /* Not a tint: a tile that adds its colour, a smaller one, a solid one. */
    begin();
    mode(SUM);
    tile(MEMORIES, 320, 224);
    mode(LESS);
    tile(MEMORIES, 320, 60);
    tile(MEMORIES, 160, 224);
    tile(0x60963C32, 320, 224);
    CHECK(takes(0, 0, 0));
    /* No table. */
    float tint[3] = {1, 1, 1};
    sceneTintAhead(NULL, tint);
    CHECK(tint[0] == 0 && tint[1] == 0 && tint[2] == 0);
    printf("scene_tinttest: %d checks passed\n", checks);
    return 0;
}
