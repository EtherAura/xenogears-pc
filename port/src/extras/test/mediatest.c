#include "extras/gallery.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int checks;
static void check(int yes, const char* name) { ++checks; if (!yes) { fprintf(stderr, "FAIL: %s\n", name); exit(1); } }
static void word(uint8_t* c, int at, int v) { c[at] = (uint8_t)v; c[at + 1] = (uint8_t)(v >> 8); }
/* A JUMP_IF of variable 1 (the entrance) and a number: on when it holds, else to `other`. */
static void ifEntrance(uint8_t* c, int at, int compare, int value, int other) {
    c[at] = 0x02; word(c, at + 1, 2); word(c, at + 3, value); c[at + 5] = (uint8_t)(0x40 | compare); word(c, at + 6, other);
}
static void setStory(uint8_t* c, int at, int value) { c[at] = 0x87; word(c, at + 1, 0x8000 | value); }

/* What the way to a story command asks of the entrance and of the progress (xgFieldWays). */
static XgFieldWay way(const XgFieldScript* fs, int pc) {
    XgFieldWay w = {.pc = pc};
    uint8_t* marks = xgFieldScriptWalk(fs);
    xgFieldWays(fs, marks, &w, 1);
    free(marks);
    return w;
}

static void ways(void) {
    uint8_t code[128] = {0};
    uint16_t roots[2][32];
    XgFieldScript fs = {code, sizeof(code), 2, roots};
    for (int k = 0; k < 64; k++) roots[k / 32][k % 32] = 120; /* a STOP */
    /* The room tells its entrances apart one after another: the scene stands behind the third test. */
    roots[0][1] = 0;
    ifEntrance(code, 0, 0, 0, 16); ifEntrance(code, 16, 0, 1, 32); ifEntrance(code, 32, 0, 4, 48);
    setStory(code, 40, 20);
    XgFieldWay w = way(&fs, 40);
    check(w.entrance.tested && w.entrance.value == 4 && w.entrance.barred == 3 && !w.progress.tested, "the test whose branch holds the scene");
    check(xgFieldHeldValue(&w.entrance, 0) == 4, "the value asked for, whatever the guess");
    /* Behind the failing side of a test for a value: any other value, the nearest to the guess. */
    w = way(&fs, 16);
    check(w.entrance.tested && w.entrance.value == -1 && w.entrance.barred == 1, "a value turned away");
    check(xgFieldHeldValue(&w.entrance, 0) == 1 && xgFieldHeldValue(&w.entrance, 7) == 7, "the nearest that is let in");
    w.entrance.barred = 2;
    check(xgFieldHeldValue(&w.entrance, 1) == 0, "a lower one first");
    /* Both sides of a test come to the scene: it asks nothing. A loop back to the test is no second side. */
    memset(code, 0, sizeof(code));
    ifEntrance(code, 0, 0, 3, 16); code[8] = 1; word(code, 9, 24); code[16] = 1; word(code, 17, 24);
    setStory(code, 24, 20);
    check(!way(&fs, 24).entrance.tested, "a test that both sides pass asks nothing");
    memset(code, 0, sizeof(code));
    ifEntrance(code, 0, 0, 3, 16); setStory(code, 8, 20); code[16] = 0x26; word(code, 17, 0x8001); code[19] = 1; word(code, 20, 0);
    w = way(&fs, 8);
    check(w.entrance.value == 3, "a test waited for in a loop is asked");
    /* The scene is another actor's routine 5; actor 0 runs it behind its own tests, of the progress too. */
    memset(code, 0, sizeof(code));
    roots[1][5] = 64; setStory(code, 64, 30);
    code[0] = 0x84; word(code, 1, 0x8000 | 25); word(code, 3, 40);   /* IF_GAMEPROGRESS_LESS 25 */
    ifEntrance(code, 5, 4, 2, 40);                                      /* entrance >= 2 */
    code[13] = 0x09; code[14] = 1; code[15] = 5 << 0;
    w = way(&fs, 64);
    check(w.entrance.tested && w.entrance.low == 2 && w.progress.tested && w.progress.high == 24, "the tests before the command that runs a routine");
    check(xgFieldHeldValue(&w.entrance, 0) == 2 && xgFieldHeldValue(&w.progress, 29) == 24 && xgFieldHeldValue(&w.progress, 12) == 12,
          "the nearest value of a range");
    /* No engine-run routine leads there: nothing is asked, and the guess stays. */
    code[13] = 0;
    w = way(&fs, 64);
    check(!w.entrance.tested && !w.progress.tested && xgFieldHeldValue(&w.entrance, 6) == 6, "no way asks nothing");
}
int main(void) {
    uint8_t code[64] = {0}; uint16_t roots[1][32] = {{0}};
    XgFieldScript fs = {code, sizeof(code), 1, roots}; XgFieldMedia* refs = NULL;
    /* Operand bytes resemble media ops, but a jump reaches only PC 16. */
    code[0] = 1; word(code, 1, 16); code[3] = 0xfe; code[4] = 0xa0;
    code[16] = 0xfe; code[17] = 0xa0;
    word(code, 18, 6); word(code, 20, 123); word(code, 22, 50); word(code, 24, 100); word(code, 26, 255); code[28] = 0xf8;
    int n = xgFieldMediaDecode(&fs, 120, &refs);
    check(n == 1 && refs[0].pc == 16 && refs[0].field == 120, "reachable source location only");
    check(refs[0].problem == 0 && refs[0].first == 50 && refs[0].last == 100 && refs[0].mode == 255, "A0 literal flags and sequence"); free(refs);
    code[28] = 0x78; n = xgFieldMediaDecode(&fs, 120, &refs);
    check(n == 1 && refs[0].problem == XG_MEDIA_DYNAMIC, "dynamic movie retained unavailable"); free(refs);
    memset(code, 0, sizeof(code)); code[0] = 0xfe; code[1] = 0x60;
    word(code, 2, 0x8005); word(code, 4, 0x8000); word(code, 6, 0x8014); word(code, 8, 0x8002);
    n = xgFieldMediaDecode(&fs, 1, &refs); check(n == 1 && refs[0].first == 1 && refs[0].last == 20 && !refs[0].problem, "60 immediate range"); free(refs);
    word(code, 6, 20); n = xgFieldMediaDecode(&fs, 1, &refs); check(n == 1 && refs[0].problem == XG_MEDIA_DYNAMIC, "60 variable frame count"); free(refs);
    memset(code, 0, sizeof(code)); code[0] = 0xfe; code[1] = 0x77; code[2] = 0;
    code[3] = 0xfe; code[4] = 0x77; code[5] = 1; word(code, 6, 42); code[14] = 0x80;
    fs.codeSize = 15; n = xgFieldMediaDecode(&fs, 50, &refs);
    check(n == 1 && refs[0].kind == XG_MEDIA_PICTURE && refs[0].picture == 42 && !refs[0].problem, "complete slide load and upload at buffer end"); free(refs);
    code[4] = 0x76; n = xgFieldMediaDecode(&fs, 50, &refs); check(n == 1 && refs[0].problem == XG_MEDIA_INVALID, "lookahead is not an upload"); free(refs); code[4] = 0x77;
    code[14] = 0; n = xgFieldMediaDecode(&fs, 50, &refs); check(n == 1 && refs[0].problem == XG_MEDIA_DYNAMIC, "dynamic slide number"); free(refs); code[14] = 0x80;
    for (int size = 1; size < 15; ++size) {
        fs.codeSize = size; n = xgFieldMediaDecode(&fs, 50, &refs);
        check(n == 0 || (n == 1 && refs[0].problem == XG_MEDIA_INVALID), "truncated operand cannot resolve"); free(refs);
    }
    fs.codeSize = sizeof(code); memset(code, 0, sizeof(code)); code[0] = 1; word(code, 1, 0);
    n = xgFieldMediaDecode(&fs, 0, &refs); check(n == 0, "cyclic jumps terminate"); free(refs);
    /* Fixed seed bounds exercise all opcode widths and shared routine roots. */
    unsigned seed = 17;
    for (int trial = 0; trial < 2000; ++trial) {
        for (int i = 0; i < 64; ++i) { seed = seed * 1664525u + 1013904223u; code[i] = (uint8_t)(seed >> 24); }
        fs.codeSize = trial % 64 + 1;
        for (int k = 0; k < 32; ++k) roots[0][k] = (uint16_t)(k % fs.codeSize);
        n = xgFieldMediaDecode(&fs, 0, &refs); check(n >= 0, "malformed bounds exercise"); free(refs);
        XgFieldWay w = way(&fs, trial % fs.codeSize);
        check(w.pc == trial % fs.codeSize, "malformed ways exercise");
    }
    ways();
    printf("field media: %d checks passed\n", checks);
    return 0;
}
