/* Room marks on made-up scripts, with no padding for a short instruction. */
#include "field_marks.h"

#include <stdlib.h>
#include <string.h>

static int checks, failures;
#include "test/check.h"

static XgFieldMark out[8];

static int readMarks(const uint8_t* code, int size, uint16_t (*roots)[32], int actors, int progress, int max) {
    XgFieldScript s = {malloc((size_t)size), size, actors, roots};
    if (!s.code) return -1;
    memcpy(s.code, code, (size_t)size);
    int count = xgFieldMarks(&s, progress, out, max);
    free(s.code);
    return count;
}

/* A single actor's loop at 0. The other routine addresses are outside the code. */
static int loop(const uint8_t* code, int size, int progress) {
    uint16_t roots[1][32];
    memset(roots, 0xFF, sizeof(roots));
    roots[0][1] = 0;
    return readMarks(code, size, roots, 1, progress, 8);
}

static int zone(int i, int kind, int trigger) {
    return out[i].kind == kind && out[i].at.trigger == trigger && out[i].at.actor == -1;
}

/* A scene or field change, control returned, then a zone leading out. */
static void beforeZone(uint8_t op, uint8_t ext, int size) {
    uint8_t tail[] = {0x14, 0xC9, 2, size + 10, 0, 0x98, 0, 0, 0, 0, 0};
    uint8_t code[10 + sizeof(tail)] = {op};
    if (op == 0xFE) code[1] = ext;
    memcpy(code + size, tail, sizeof(tail));
    EXPECTF(loop(code, size + sizeof(tail), 0) == 1 && zone(0, XG_FIELD_MARK_EXIT, 2),
            "after %02X %02X", op, code[1]);
}

static int zonesAndExits(void) {
    const uint8_t tests[] = {0x0A, 0xCC, 0xC9, 0xCB};
    const struct { uint8_t op, size; } exits[] = {{0x12, 9}, {0x47, 6}, {0x56, 10}, {0x98, 5}, {0xFE, 6}};
    for (int j = 0; j < 5; j++) beforeZone(exits[j].op, 0xCF, exits[j].size);
    /* Only the branch through the first field change reaches the zone. */
    uint8_t branch[] = {0x31, 1, 0, 6, 0, 0, 0x98, 0, 0, 0, 0, 0xC9, 4, 5, 0, 0x98, 0, 0, 0, 0};
    EXPECT(loop(branch, sizeof(branch), 0) == 1 && zone(0, XG_FIELD_MARK_EXIT, 4));
    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 5; j++) {
            /* STOP on one side, a field change or the world map on the other. */
            for (int inside = 0; inside <= 1; inside++) {
                int at = (i < 2) == inside ? 5 : 4;
                int n = exits[j].size;
                uint8_t code[15] = {tests[i], 0xE1, at == 5 ? 5 : 4 + n, 0};
                code[at] = exits[j].op;
                if (exits[j].op == 0xFE) code[at + 1] = 0xCF;
                CHECK(loop(code, 5 + n, 0) == inside);
                if (inside) {
                    CHECK(zone(0, XG_FIELD_MARK_EXIT, 0xE1));
                    CHECK(loop(code, at + n - 1, 0) == 0);
                }
            }
        }
    }
    return 0;
}

static int scenesAndProgress(void) {
    const struct { uint8_t op, size; } scenes[] = {{0x15, 1}, {0xFE, 2}, {0xD2, 4}, {0xD4, 5}, {0xF5, 4}};
    for (int i = 0; i < 5; i++) {
        beforeZone(scenes[i].op, 0x54, scenes[i].size);
        uint8_t code[15] = {0xCB, 2, 14, 0, scenes[i].op};
        if (scenes[i].op == 0xFE) code[5] = 0x54;
        code[4 + scenes[i].size] = 0x98;
        CHECK(loop(code, sizeof(code), 0) == 0);
    }
    for (int op = 0x84; op <= 0x86; op++) {
        uint8_t before[] = {op, 0x34, 0x92, 14, 0, 0xCB, 7, 14, 0, 0x98, 0, 0, 0, 0, 0};
        uint8_t after[] = {0xCB, 7, 14, 0, op, 0x34, 0x92, 14, 0, 0x98, 0, 0, 0, 0, 0};
        for (int p = 0x1233; p <= 0x1235; p++) {
            int open = op == 0x84 ? p < 0x1234 : op == 0x85 ? p > 0x1234 : p == 0x1234;
            CHECK(loop(before, sizeof(before), p) == open);
            CHECK(loop(after, sizeof(after), p) == open);
            if (open) CHECK(zone(0, XG_FIELD_MARK_EXIT, 7));
        }
    }
    /* Jump on failure, fall through on success. A variable leaves both open. */
    uint8_t split[] = {0xC9, 4, 17, 0, 0x86, 8, 0x80, 12, 0, 0xFE, 0x99, 0, 0x98, 0, 0, 0, 0, 0};
    CHECK(loop(split, sizeof(split), 8) == 1 && zone(0, XG_FIELD_MARK_SAVE, 4));
    CHECK(loop(split, sizeof(split), 9) == 1 && zone(0, XG_FIELD_MARK_EXIT, 4));
    split[6] = 0;
    CHECK(loop(split, sizeof(split), 8) == 2);
    CHECK(zone(0, XG_FIELD_MARK_EXIT, 4) && zone(1, XG_FIELD_MARK_SAVE, 4));

    /* The zone is on the address side of the story test. */
    uint8_t jump[] = {0x84, 2, 0x80, 6, 0, 0, 0xC9, 0, 5, 0, 0x98, 0, 0, 0, 0};
    CHECK(loop(jump, sizeof(jump), 1) == 0);
    CHECK(loop(jump, sizeof(jump), 2) == 1 && zone(0, XG_FIELD_MARK_EXIT, 0));
    jump[2] = 0;
    CHECK(loop(jump, sizeof(jump), 1) == 1 && zone(0, XG_FIELD_MARK_EXIT, 0));
    return 0;
}

static void runsBeforeZone(void) {
    /* The caller tests progress before running slot 4 with priority bits set.
     * Slot 5 leads to a different zone and must stay shut. */
    uint8_t code[] = {
        0, 0x86, 5, 0x80, 0, 0, 0x07, 0xFB, 0xE4, 0,
        0xC9, 3, 0, 0, 0x98, 0, 0, 0, 0, 0, /* STOP before slot 5 */
        0xC9, 4, 0, 0, 0x98, 0, 0, 0, 0, 0x07
    };
    uint16_t roots[3][32] = {{0, 1, [4] = 10, 20}, {[4] = sizeof(code) - 1}, {[4] = 0xFFFF}};
    const uint8_t selectors[] = {0xFB, 0xFD, 0xFE, 0xFF};
    for (int i = 0; i < 4; i++) {
        code[6] = 0x07 + i % 3;
        code[7] = selectors[i];
        EXPECT(readMarks(code, sizeof(code), roots, 3, 4, 8) == 0);
        EXPECTF(readMarks(code, sizeof(code), roots, 3, 5, 8) == 1 && zone(0, XG_FIELD_MARK_EXIT, 3),
                "selector %02X", selectors[i]);
    }
    /* Every actor's slot 4 counts, except entries outside the code or at
     * the truncated RUN. A direct actor still opens only its own slot. */
    roots[2][4] = 20;
    code[7] = 0xFB;
    EXPECT(readMarks(code, sizeof(code), roots, 3, 5, 8) == 2 &&
           zone(0, XG_FIELD_MARK_EXIT, 3) && zone(1, XG_FIELD_MARK_EXIT, 4));
    code[7] = 0;
    EXPECT(readMarks(code, sizeof(code), roots, 3, 5, 8) == 1 && zone(0, XG_FIELD_MARK_EXIT, 3));

    /* Four runs to the zone, with and without a run back to routine 4. */
    uint8_t ring[] = {
        0, 0x86, 5, 0x80, 0, 0, 0x07, 1, 4, 0,
        0x08, 1, 5, 0, 0x09, 1, 6, 0, 0x07, 1, 7, 0,
        0x07, 1, 4, 0xC9, 8, 0, 0, 0x98, 0, 0, 0, 0
    };
    uint16_t cycle[2][32] = {{0, 1}, {[4] = 10, 14, 18, 25}};
    EXPECT(readMarks(ring, sizeof(ring), cycle, 2, 4, 8) == 0);
    EXPECT(readMarks(ring, sizeof(ring), cycle, 2, 5, 8) == 1 && zone(0, XG_FIELD_MARK_EXIT, 8));
    cycle[1][7] = 22;
    EXPECT(readMarks(ring, sizeof(ring), cycle, 2, 5, 8) == 1 && zone(0, XG_FIELD_MARK_EXIT, 8));
}

static void longRunChain(void) {
    /* All 28 non-engine slots on 32 actors, 896 runs before the zone.
     * STOP after each RUN prevents any shortcut through fall-through. */
    enum { actors = 32 };
    uint16_t roots[actors][32] = {{0, 1}};
    const uint8_t tail[] = {0xC9, 9, 0, 0, 0x98, 0, 0, 0, 0};
    uint8_t code[1 + actors * 28 * 4 + sizeof(tail)] = {0};
    int pc = 1;
    for (int a = 0; a < actors; a++) {
        for (int k = 4; k < 32; k++) {
            code[pc] = 0x07;
            code[pc + 1] = a;
            code[pc + 2] = k;
            pc += 4;
            roots[a][k] = pc;
        }
    }
    memcpy(code + pc, tail, sizeof(tail));
    EXPECT(readMarks(code, sizeof(code), roots, actors, 0, 8) == 1 && zone(0, XG_FIELD_MARK_EXIT, 9));
}

static int routines(void) {
    /* The zone runs routine 4, then 5, 6 and 7. The high bits are priority.
     * Unused entries point to STOP at 0. */
    uint8_t code[] = {
        0, 0xCB, 8, 8, 0, 0x07, 1, 0xE4, 0,
        0x08, 1, 5, 0, 0x09, 1, 6, 0, 0x07, 1, 7, 0,
        0x98, 0, 0, 0, 0
    };
    uint16_t roots[2][32] = {{0, 1}, {[4] = 9, 13, 17, 21}};
    CHECK(readMarks(code, sizeof(code), roots, 2, 0, 8) == 0); /* four runs */
    code[7] = 0xE5;
    CHECK(readMarks(code, sizeof(code), roots, 2, 0, 8) == 1 && zone(0, XG_FIELD_MARK_EXIT, 8));
    code[7] = 0xE7;
    for (int op = 0x07; op <= 0x09; op++) {
        code[5] = op;
        CHECK(readMarks(code, sizeof(code), roots, 2, 0, 8) == 1 && zone(0, XG_FIELD_MARK_EXIT, 8));
    }
    roots[1][7] = 13; /* 5 and 6 run one another */
    CHECK(readMarks(code, sizeof(code), roots, 2, 0, 8) == 0);
    roots[1][7] = sizeof(code);
    CHECK(readMarks(code, sizeof(code), roots, 2, 0, 8) == 0);

    /* The first branch would use four runs. The jump reaches the same
     * routine at depth one and must still be able to run routine 7. */
    uint8_t fork[] = {
        0, 0xCB, 9, 0, 0, 0x31, 1, 0, 14, 0,
        0x07, 1, 4, 0, 0x07, 1, 6, 0,
        0x08, 1, 5, 0, 0x09, 1, 6, 0, 0x07, 1, 7, 0,
        0x98, 0, 0, 0, 0
    };
    for (int k = 4; k <= 7; k++) roots[1][k] = 18 + (k - 4) * 4;
    CHECK(readMarks(fork, sizeof(fork), roots, 2, 0, 8) == 1 && zone(0, XG_FIELD_MARK_EXIT, 9));
    fork[12] = 6;
    fork[16] = 4;
    CHECK(readMarks(fork, sizeof(fork), roots, 2, 0, 8) == 1 && zone(0, XG_FIELD_MARK_EXIT, 9));

    /* A story test in the caller gates the zone itself. */
    uint8_t gated[] = {0, 0x86, 5, 0x80, 0, 0, 0x07, 1, 4, 0, 0xC9, 3, 0, 0, 0x98, 0, 0, 0, 0};
    roots[1][4] = 10;
    CHECK(readMarks(gated, sizeof(gated), roots, 2, 4, 8) == 0);
    CHECK(readMarks(gated, sizeof(gated), roots, 2, 5, 8) == 1 && zone(0, XG_FIELD_MARK_EXIT, 3));

    uint8_t door[] = {0, 0x01, 5, 0, 0, 0x98, 0, 0, 0, 0};
    uint16_t touch[2][32] = {{0, 0, 1}, {0, 0, 0, 1}};
    CHECK(readMarks(door, sizeof(door), touch, 2, 0, 8) == 1);
    CHECK(out[0].kind == XG_FIELD_MARK_EXIT && out[0].at.actor == 1 && out[0].at.trigger == -1);
    uint8_t save[] = {0, 0xFE, 0x99, 0};
    CHECK(readMarks(save, sizeof(save), touch, 2, 0, 8) == 1);
    CHECK(out[0].kind == XG_FIELD_MARK_SAVE && out[0].at.actor == 1 && out[0].at.trigger == -1);
    return 0;
}

static int savesAndBounds(void) {
    uint8_t room[] = {0xFE, 0x99, 0, 0};
    CHECK(loop(room, sizeof(room), 0) == 0);
    uint8_t save[] = {0x0A, 6, 5, 0, 0, 0xFE, 0x99, 0};
    CHECK(loop(save, sizeof(save), 0) == 1 && zone(0, XG_FIELD_MARK_SAVE, 6));
    save[7] = 1;
    CHECK(loop(save, sizeof(save), 0) == 0);
    for (int n = 1; n < (int)sizeof(save); n++) CHECK(loop(save, n, 0) == 0);
    uint8_t outside[] = {0xCC, 9, 0xFF, 0xFF, 0x98, 0, 0, 0, 0};
    CHECK(loop(outside, sizeof(outside), 0) == 0);
    uint8_t cycle[] = {0xC9, 3, 7, 0, 0x01, 4, 0, 0, 0xCC, 4, 12, 0, 0x98, 0, 0, 0, 0};
    CHECK(loop(cycle, sizeof(cycle), 0) == 0); /* loop and an unreachable zone */

    uint8_t many[] = {0, 0x0A, 1, 14, 0, 0xCC, 2, 14, 0, 0x0A, 1, 14, 0, 0, 0x98, 0, 0, 0, 0};
    uint16_t roots[1][32] = {{0, 1}};
    CHECK(readMarks(many, sizeof(many), roots, 1, 0, 8) == 2);
    CHECK(zone(0, XG_FIELD_MARK_EXIT, 1) && zone(1, XG_FIELD_MARK_EXIT, 2));
    out[1].kind = 42;
    CHECK(readMarks(many, sizeof(many), roots, 1, 0, 1) == 1 && out[1].kind == 42);
    out[0].kind = 43;
    CHECK(readMarks(many, sizeof(many), roots, 1, 0, 0) == 0 && out[0].kind == 43);
    return 0;
}

static int comparison(void) {
    /* Several leads to one destination. Actor 3 and zone 3 are distinct,
     * and allowing saves at 6 says nothing about an exit there. */
    const XgFieldMark marks[] = {
        {XG_FIELD_MARK_EXIT, {-1, 1}}, {XG_FIELD_MARK_EXIT, {-1, 3}},
        {XG_FIELD_MARK_EXIT, {2, -1}}, {XG_FIELD_MARK_EXIT, {4, -1}},
        {XG_FIELD_MARK_SAVE, {-1, 6}}, {XG_FIELD_MARK_SAVE, {2, -1}}
    };
    XgFieldLead leads[] = {{-1, 1}, {-1, 6}, {-1, 8}, {2, -1}, {3, -1}};
    XgFieldInfo run = {.exits = 1, .leads = 5, .lead = leads};
    char* line = xgFieldCompareMarks(marks, 6, &run);
    CHECK(line && !strcmp(line, "marks: 4 of 5 exits, both 2, only the scripts 2 (3, actor 4), "
                                "only the run 3 (6, 8, actor 3), save points 2"));
    free(line);
    run.leads = 0;
    line = xgFieldCompareMarks(NULL, 0, &run);
    CHECK(line && !strcmp(line, "marks: 0 of 0 exits, both 0, only the scripts 0 (), "
                                "only the run 0 (), save points 0"));
    free(line);
    return 0;
}

int main(void) {
    if (zonesAndExits() || scenesAndProgress() || routines() || savesAndBounds() || comparison()) return 1;
    runsBeforeZone();
    longRunChain();
    if (failures) return 1;
    printf("Field marks: %d checks passed\n", checks);
    return 0;
}
