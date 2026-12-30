/* Made-up room scripts. The scan below replaces only the disc and script I/O. */
#include "finds.h"

#include <stdlib.h>
#include <string.h>

static int checks;
#include "test/check.h"

static int chest(const XgFind* f, int actor, int variable, int bit, int item) {
    return f->kind == XG_FIND_CHEST && f->actor == actor && f->variable == variable &&
           f->bit == bit && f->itemCount == 1 && f->items[0] == item;
}

static int gift(const XgFind* f, int actor, int variable, int bit, int item) {
    return f->kind == XG_FIND_GIFT && f->room2 == -1 && f->actor == actor && f->variable == variable &&
           f->bit == bit && f->itemCount == 1 && f->items[0] == item;
}

static int twoBoxes(void) {
    uint8_t code[] = {
        [1] = 0xFB, 0xEF, 0x3F, 12, 0, /* last saved bit, before the first write */
        0x35, 2, 4, 5, 2, 0x40,
        0x35, 6, 4, 9, 0, 0xC0,
        0x52, 0x8C, 0x26, 3, 0x80, 0x14, 0x52, 0x35,
        0x02, 10, 0, 0x12, 0, 0x4A, 34, 0, 0, /* two bits tested, one set */
        [40] = 0x8C, 3, 4, 0x3A, 0xFE, 3, 15, 0, 0x40, 0,
        [52] = 0x8C, 6, 4, 0x3F, 10, 0, 16, 0, 0x40, 0x8C, 7, 0x80, 0
    };
    uint16_t roots[3][32] = {{[0] = 1}, {[2] = 40}, {[2] = 52}};
    XgFieldScript s = {code, sizeof(code), 3, roots};
    XgFind out[2];
    int uncertain;
    CHECK(xgFindsOfScript(&s, 8, out, 2, &uncertain) == 2 && uncertain == 0);
    CHECK(chest(out, 1, 511, 15, 0x205) && out[0].room == 8 && out[0].room2 == -1);
    CHECK(chest(out + 1, 2, 5, 4, 9));
    CHECK(xgFindsOfScript(&s, 8, out, 1, NULL) == 1 && chest(out, 1, 511, 15, 0x205));
    CHECK(xgFindsOfScript(&s, 8, NULL, 0, &uncertain) == 0 && uncertain == 0);
    return 0;
}

static int twoWays(void) {
    /* Each entrance gives the same box different contents. Both arms
     * call the same helper before testing their own mark, then rejoin. */
    uint8_t code[] = {
        [1] = 0x02, 2, 0, 11, 0, 0x40, 26, 0,
        [9] = 0x35, 0, 4, 7, 1, 0x40, 0x05, 50, 0,
        0xFB, 0x41, 0, 45, 0, 0x01, 45, 0,
        [26] = 0x35, 0, 4, 7, 2, 0x40, 0x06, 50, 0, 0, 0,
        0xFB, 0x42, 0, 45, 0, 0x01, 45, 0,
        [45] = 0x14, 0,
        [50] = 0x52, 0xFF, 0x0D,
        /* The box calls the item op and starts a helper on actor 2.
         * That actor runs its own slot 5, which also starts a cycle. */
        [54] = 0x05, 64, 0, 0x09, 2, 0xC4, 0,
        [64] = 0x8C, 0, 4, 0x0D,
        [68] = 0x08, 0xFB, 0xA5, 0,
        [72] = 0xFE, 0x0A, 0x41, 0, 0x07, 1, 0x26, 0x8C, 12, 4, 0,
        [84] = 0x3A, 4, 0, 2, 0, 0x40, 0x07, 2, 4, 0
    };
    uint16_t roots[3][32] = {{[0] = 1}, {[2] = 54, [6] = 84}, {[4] = 68, [5] = 72}};
    XgFieldScript s = {code, sizeof(code), 3, roots};
    XgFind out[2];
    int uncertain;
    CHECK(xgFindsOfScript(&s, 9, out, 2, &uncertain) == 2 && uncertain == 0);
    const XgFind* a = out[0].bit == 1 ? out : out + 1;
    const XgFind* b = out[0].bit == 2 ? out : out + 1;
    CHECK(chest(a, 1, 2, 1, 0x107) && chest(b, 1, 2, 2, 0x207));
    /* With one mark gone, only its arm is uncertain. */
    code[73] = 0x0B;
    CHECK(xgFindsOfScript(&s, 9, out, 2, &uncertain) == 1 && uncertain == 1);
    CHECK(chest(out, 1, 2, 2, 0x207));
    return 0;
}

static int callsAndLoops(void) {
    uint8_t code[] = {
        [1] = 0x06, 16, 0, 0, 0, 0x02, 8, 0, 0, 0x80, 0x49, 1, 0, 0,
        [16] = 0x35, 0, 4, 4, 3, 0x40, 0x0D,
        [24] = 0x3F, 8, 0, 0, 0x80, 0x40, 0x8C, 0, 4, 0x01, 24, 0
    };
    uint16_t roots[2][32] = {{[0] = 1}, {[2] = 24}};
    XgFieldScript s = {code, sizeof(code), 2, roots};
    XgFind out[2];
    int uncertain;
    CHECK(xgFindsOfScript(&s, 7, out, 2, &uncertain) == 1 && uncertain == 0);
    CHECK(chest(out, 1, 4, 15, 0x304));
    code[22] = 0; /* stopping inside the call makes the test unreachable */
    CHECK(xgFindsOfScript(&s, 7, out, 2, &uncertain) == 0 && uncertain == 1);
    return 0;
}

static int jumpTable(void) {
    /* A computed jump with a fixed index selects just one assignment.
     * With the index in a variable both are reachable. */
    uint8_t code[] = {
        0xA6, 1, 0x80, 0x01, 9, 0, 0x01, 21, 0,
        [9] = 0xFB, 0x83, 0, 20, 0, 0x35, 2, 4, 14, 0, 0x40, 0,
        [21] = 0xFB, 0x84, 0, 32, 0, 0x35, 2, 4, 15, 0, 0x40, 0,
        [33] = 0x8C, 2, 4, 0xFE, 0x0A, 0x83, 0, 0xFE, 0x0A, 0x84, 0, 0
    };
    uint16_t roots[2][32] = {{0}, {[2] = 33}};
    XgFieldScript s = {code, sizeof(code), 2, roots};
    XgFind out[2];
    int uncertain;
    CHECK(xgFindsOfScript(&s, 5, out, 2, &uncertain) == 1 && uncertain == 0);
    CHECK(chest(out, 1, 4, 4, 15));
    code[2] = 0;
    CHECK(xgFindsOfScript(&s, 5, out, 2, &uncertain) == 2 && uncertain == 0);
    CHECK(chest(out, 1, 4, 3, 14) && chest(out + 1, 1, 4, 4, 15));
    return 0;
}

static int longRoutine(void) {
    /* A distant mark across enough commands to grow both work arrays. */
    uint8_t code[512];
    memset(code, 0x14, sizeof(code));
    const uint8_t write[] = {0x35, 0, 4, 1, 1, 0x40};
    const uint8_t test[] = {0xFB, 0x61, 0, 0xD1, 1, 0};
    const uint8_t give[] = {0x8C, 0, 4, 0x3A, 6, 0, 1, 0, 0x40, 0};
    memcpy(code, write, sizeof(write));
    memcpy(code + 460, test, sizeof(test));
    memcpy(code + 490, give, sizeof(give));
    uint16_t roots[2][32] = {{[2] = 465}, {[2] = 490}};
    XgFieldScript s = {code, sizeof(code), 2, roots};
    XgFind out;
    int uncertain;
    CHECK(xgFindsOfScript(&s, 6, &out, 1, &uncertain) == 1 && uncertain == 0);
    CHECK(chest(&out, 1, 3, 1, 0x101));
    return 0;
}

static int ambiguous(void) {
    uint8_t code[] = {
        [1] = 0x35, 0, 4, 1, 0, 0x40, 0x35, 0, 4, 2, 0, 0x40,
        0x35, 0, 4, 3, 0, 0x40, 0x35, 0, 4, 4, 0, 0x40,
        [25] = 0x02, 6, 0, 3, 0, 0x46, 33, 0, 0,
        [34] = 0x8C, 0, 4, 0,
        [38] = 0xFE, 0x0A, 0x60, 0, 0x3A, 6, 0, 1, 0, 0x40, 0
    };
    uint16_t roots[2][32] = {{[0] = 1}, {[2] = 34}};
    XgFieldScript s = {code, sizeof(code), 2, roots};
    XgFind out[4];
    int uncertain;
    /* Four writes, no mark. One unresolved item command. */
    CHECK(xgFindsOfScript(&s, 4, out, 4, &uncertain) == 0 && uncertain == 1);
    code[37] = 0x14;
    CHECK(xgFindsOfScript(&s, 4, out, 4, &uncertain) == 0 && uncertain == 1); /* both bits fit */
    code[45] = 0; /* the two setters now name the same mark */
    CHECK(xgFindsOfScript(&s, 4, out, 4, &uncertain) == 1 && uncertain == 0);
    CHECK(out[0].itemCount == 4 && out[0].bit == 0);
    for (int i = 0; i < 4; i++) CHECK(out[0].items[i] == i + 1);
    code[42] = 0x3F;
    code[45] = 3; /* a multi-bit OR is no evidence */
    code[39] = 0x0B;
    CHECK(xgFindsOfScript(&s, 4, out, 4, &uncertain) == 0 && uncertain == 1);
    return 0;
}

static int shortOrDynamic(void) {
    uint8_t code[] = {
        [1] = 0xFB, 0x21, 0, 12, 0, 0x35, 0, 4, 3, 0, 0x40, 0,
        [13] = 0x8C, 0, 4, 0xFE, 0x0A, 0x21, 0
    };
    uint16_t roots[2][32] = {{[0] = 1}, {[2] = 13}};
    XgFieldScript s = {code, sizeof(code), 2, roots};
    XgFind out;
    int uncertain;
    for (int end = 13; end < (int)sizeof(code); end++) {
        s.code = malloc((size_t)end);
        CHECK(s.code);
        memcpy(s.code, code, (size_t)end);
        s.codeSize = end;
        CHECK(xgFindsOfScript(&s, 3, &out, 1, &uncertain) == 0);
        CHECK(uncertain == (end >= 16));
        free(s.code);
    }
    s.code = code;
    s.codeSize = sizeof(code);
    CHECK(xgFindsOfScript(&s, 3, &out, 1, &uncertain) == 1 && uncertain == 0);
    code[3] = code[19] = 0x40; /* outside the saved halfwords */
    CHECK(xgFindsOfScript(&s, 3, &out, 1, &uncertain) == 0 && uncertain == 1);
    code[3] = code[19] = 0;
    code[11] = 0; /* 35 copies a variable */
    CHECK(xgFindsOfScript(&s, 3, &out, 1, &uncertain) == 0 && uncertain == 1);
    code[15] = 0x80; /* immediate 8C gives item zero, independent of the box's variable */
    CHECK(xgFindsOfScript(&s, 3, &out, 1, &uncertain) == 1 && uncertain == 0);
    CHECK(gift(&out, 1, 1, 1, 0));
    return 0;
}

static int chestAndGift(void) {
    /* Two writes and two reads of one box. A different actor gives
     * a literal in a slot other than talk, testing its own saved bit. */
    uint8_t code[] = {
        [1] = 0xFB, 0x43, 0, 18, 0, 0x35, 0, 4, 8, 1, 0x40, 0x35, 0, 4, 8, 1, 0x40, 0,
        [20] = 0x8C, 0, 4, 0x8C, 0, 4, 0xFE, 0x0A, 0x43, 0, 0,
        [32] = 0xFB, 0x44, 0, 46, 0, 0x8C, 7, 0x82, 0x3A, 4, 0, 4, 0, 0x40, 0
    };
    uint16_t roots[3][32] = {{[0] = 1}, {[2] = 20}, {[17] = 32}};
    XgFieldScript s = {code, sizeof(code), 3, roots};
    XgFind out[3];
    int uncertain;
    CHECK(xgFindsOfScript(&s, 6, out, 3, &uncertain) == 2 && uncertain == 0);
    CHECK(chest(out, 1, 2, 3, 0x108) && gift(out + 1, 2, 2, 4, 0x207) && out[1].room == 6);
    out[2] = out[0];
    out[2].room = 7;
    CHECK(xgFindsMerge(out, 3) == 2 && out[0].room2 == 7 && gift(out + 1, 2, 2, 4, 0x207));
    CHECK(xgFindsOfScript(&s, 222, out, 3, &uncertain) == 0 && uncertain == 0);
    return 0;
}

static int giftFromStart(void) {
    /* Only the room start tests the bit. The gift sets it before the 8C. */
    uint8_t code[] = {
        [1] = 0x02, 4, 0, 6, 0, 0x46, 9, 0, 0,
        [12] = 0xFE, 0x0A, 0x42, 0, 0x8C, 7, 0x83, 0
    };
    uint16_t roots[2][32] = {{[0] = 1}, {[5] = 12}};
    XgFieldScript s = {code, sizeof(code), 2, roots};
    XgFind out;
    int uncertain;
    CHECK(xgFindsOfScript(&s, 3, &out, 1, &uncertain) == 1 && uncertain == 0);
    CHECK(gift(&out, 1, 2, 2, 0x307));
    code[13] = 0x0B; /* no setter */
    CHECK(xgFindsOfScript(&s, 3, &out, 1, &uncertain) == 0 && uncertain == 1);
    code[13] = 0x0A;
    code[6] = 0x40; /* equality does not test a saved bit */
    CHECK(xgFindsOfScript(&s, 3, &out, 1, &uncertain) == 0 && uncertain == 1);
    return 0;
}

static int conversation(void) {
    uint8_t code[] = {
        [1] = 0x02, 4, 0, 0x18, 0, 0x49, 18, 0,
        [9] = 0x8C, 12, 0x81, 0x3F, 4, 0, 16, 0, 0x40,
        [18] = 0x3A, 4, 0, 3, 0, 0x40, 0
    };
    uint16_t roots[1][32] = {{[2] = 1}};
    XgFieldScript s = {code, sizeof(code), 1, roots};
    XgFind out;
    int uncertain;
    /* Both answers set bit 3. Only accepting sets bit 4. */
    CHECK(xgFindsOfScript(&s, 4, &out, 1, &uncertain) == 1 && uncertain == 0);
    CHECK(gift(&out, 0, 2, 4, 0x10C));
    code[4] = 8; /* only the conversation bit is tested */
    CHECK(xgFindsOfScript(&s, 4, &out, 1, &uncertain) == 0 && uncertain == 1);
    code[4] = 0x18;
    code[7] = 24; /* both bits now fit the gift */
    CHECK(xgFindsOfScript(&s, 4, &out, 1, &uncertain) == 0 && uncertain == 1);
    return 0;
}

static int giftCalls(void) {
    uint8_t code[] = {
        [1] = 0x8C, 4, 0x81, 0x05, 12, 0, 0,
        [12] = 0x06, 20, 0, 0, 0, 0x0D,
        [20] = 0x02, 6, 0, 16, 0, 0x4A, 35, 0,
        [28] = 0x3F, 6, 0, 16, 0, 0x40, 0x0D,
        [35] = 0xFE, 0x0A, 0x64, 0, 0x0D
    };
    uint16_t roots[1][32] = {{[1] = 1}};
    XgFieldScript s = {code, sizeof(code), 1, roots};
    XgFind out;
    int uncertain;
    /* Two nested calls. Every return sets the same bit in a different way. */
    CHECK(xgFindsOfScript(&s, 5, &out, 1, &uncertain) == 1 && uncertain == 0);
    CHECK(gift(&out, 0, 3, 4, 0x104));
    code[35] = 0x0D; /* one way returns without setting it */
    CHECK(xgFindsOfScript(&s, 5, &out, 1, &uncertain) == 0 && uncertain == 1);
    code[35] = 0x05;
    code[36] = 12;
    code[37] = 0;
    code[38] = 0x0D; /* recursive calls cannot prove their own mark */
    CHECK(xgFindsOfScript(&s, 5, &out, 1, &uncertain) == 0 && uncertain == 1);
    return 0;
}

static int giftLoop(void) {
    /* The gift itself is in a called part. A loop can leave by the
     * fall-through of the test. A second fork can bypass the setter. */
    uint8_t code[] = {
        [1] = 0x05, 8, 0, 0,
        [8] = 0xFB, 0x21, 0, 8, 0, 0x8C, 6, 0x80,
        [16] = 0x02, 0, 0, 1, 0, 0x40, 28, 0,
        [24] = 0xFE, 0x0A, 0x21, 0, 0x0D, 8, 0
    };
    uint16_t roots[2][32] = {{0}, {[31] = 1}};
    XgFieldScript s = {code, sizeof(code), 2, roots};
    XgFind out;
    int uncertain;
    CHECK(xgFindsOfScript(&s, 5, &out, 1, &uncertain) == 0 && uncertain == 1);
    code[22] = 8; /* now every path to the return sets it */
    CHECK(xgFindsOfScript(&s, 5, &out, 1, &uncertain) == 1 && uncertain == 0);
    CHECK(gift(&out, 1, 1, 1, 6));
    code[28] = 0x01; /* even the path that sets the bit has no reachable end */
    CHECK(xgFindsOfScript(&s, 5, &out, 1, &uncertain) == 0 && uncertain == 1);
    return 0;
}

static int sharedGift(void) {
    uint8_t code[] = {
        [1] = 0x02, 4, 0, 6, 0, 0x46, 9, 0, 0,
        [12] = 0xFE, 0x0A, 0x41, 0, 0x01, 32, 0,
        [22] = 0xFE, 0x0A, 0x42, 0, 0x01, 32, 0,
        [32] = 0x8C, 7, 0x81, 0
    };
    uint16_t roots[2][32] = {{[0] = 1}, {[2] = 12, [3] = 22}};
    XgFieldScript s = {code, sizeof(code), 2, roots};
    XgFind out;
    int uncertain;
    CHECK(xgFindsOfScript(&s, 5, &out, 1, &uncertain) == 0 && uncertain == 1);
    code[24] = 0x41; /* both entries now agree */
    CHECK(xgFindsOfScript(&s, 5, &out, 1, &uncertain) == 1 && uncertain == 0);
    CHECK(gift(&out, 1, 2, 1, 0x107));
    roots[1][3] = 32; /* one entry has no mark */
    CHECK(xgFindsOfScript(&s, 5, &out, 1, &uncertain) == 0 && uncertain == 1);
    return 0;
}

static int giftBundle(void) {
    /* A jump back to the pair puts the first item last in the code. */
    uint8_t code[] = {
        [1] = 0x8C, 4, 0x81, 0x8C, 4, 0x81, 0xFE, 0x0A, 0x62, 0, 0,
        [20] = 0xFB, 0x62, 0, 11, 0, 0x8C, 9, 0x82, 0x01, 1, 0
    };
    uint16_t roots[1][32] = {{[2] = 20}};
    XgFieldScript s = {code, sizeof(code), 1, roots};
    XgFind out;
    int uncertain;
    CHECK(xgFindsOfScript(&s, 4, &out, 1, &uncertain) == 1 && uncertain == 0);
    CHECK(out.kind == XG_FIND_GIFT && out.variable == 3 && out.bit == 2 && out.itemCount == 3);
    CHECK(out.items[0] == 0x209 && out.items[1] == 0x104 && out.items[2] == 0x104);
    return 0;
}

static int giftAlternatives(void) {
    uint8_t code[] = {
        [1] = 0xFB, 0x27, 0, 12, 0,
        [6] = 0x8C, 5, 0x81, 0x01, 15, 0,
        [12] = 0x8C, 5, 0x81,
        [15] = 0xFE, 0x0A, 0x27, 0, 0,
        [20] = 0x8C, 5, 0x81, 0x8C, 6, 0x82, 0x01, 15, 0
    };
    uint16_t roots[1][32] = {{[2] = 1}};
    XgFieldScript s = {code, sizeof(code), 1, roots};
    XgFind out[2];
    int uncertain;
    CHECK(xgFindsOfScript(&s, 5, out, 2, &uncertain) == 1 && uncertain == 0);
    CHECK(gift(out, 0, 1, 7, 0x105));
    code[13] = 7; /* mutually exclusive, different items */
    CHECK(xgFindsOfScript(&s, 5, out, 2, &uncertain) == 0 && uncertain == 2);
    code[4] = 20; /* same first item, only the second branch gives another */
    CHECK(xgFindsOfScript(&s, 5, out, 2, &uncertain) == 0 && uncertain == 3);
    code[10] = 23; /* both continue to the same second item */
    CHECK(xgFindsOfScript(&s, 5, out, 2, &uncertain) == 1 && uncertain == 0);
    CHECK(out->itemCount == 2 && out->items[0] == 0x105 && out->items[1] == 0x206);
    return 0;
}

static int giftLimits(void) {
    uint8_t code[9 + 3 * (XG_FIND_ITEMS + 1)] = {0xFB, 0x21, 0, 5, 0, 0xFE, 0x0A, 0x21, 0};
    for (int i = 0; i <= XG_FIND_ITEMS; i++) {
        code[9 + 3 * i] = 0x8C;
        code[10 + 3 * i] = i;
        code[11 + 3 * i] = 0x81;
    }
    uint16_t roots[1][32] = {{0}};
    XgFieldScript s = {code, sizeof(code) - 3, 1, roots};
    XgFind out;
    int uncertain;
    CHECK(xgFindsOfScript(&s, 6, &out, 1, &uncertain) == 1 && uncertain == 0);
    CHECK(out.kind == XG_FIND_GIFT && out.itemCount == XG_FIND_ITEMS);
    for (int i = 0; i < XG_FIND_ITEMS; i++) CHECK(out.items[i] == 0x100 + i);
    XgFind twice[] = {out, out};
    CHECK(xgFindsMerge(twice, 2) == -1);
    s.codeSize = sizeof(code);
    CHECK(xgFindsOfScript(&s, 6, &out, 1, &uncertain) == 0 && uncertain == XG_FIND_ITEMS + 1);
    CHECK(xgFindsOfScript(&s, 6, NULL, 0, &uncertain) == 0 && uncertain == XG_FIND_ITEMS + 1);

    uint8_t shortCode[] = {0xFB, 0x21, 0, 5, 0, 0x8C, 2, 0x80, 0xFE, 0x0A, 0x21, 0};
    for (int end = 5; end < (int)sizeof(shortCode); end++) {
        s.code = malloc((size_t)end);
        CHECK(s.code);
        memcpy(s.code, shortCode, (size_t)end);
        s.codeSize = end;
        CHECK(xgFindsOfScript(&s, 6, &out, 1, &uncertain) == 0 && uncertain == (end >= 8));
        free(s.code);
    }
    return 0;
}

static int chestLimits(void) {
    uint8_t code[5 + 6 * (XG_FIND_ITEMS + 1) + 1 + 8] = {0xFB, 0x21, 0, 5, 0};
    for (int i = 0; i <= XG_FIND_ITEMS; i++) {
        const uint8_t write[] = {0x35, 0, 4, i, 1, 0x40};
        memcpy(code + 5 + 6 * i, write, sizeof(write));
    }
    const uint8_t give[] = {0x8C, 0, 4, 0xFE, 0x0A, 0x21, 0, 0};
    int start = sizeof(code) - sizeof(give);
    memcpy(code + start, give, sizeof(give));
    uint16_t roots[2][32] = {{0}, {[2] = start}};
    XgFieldScript s = {code, sizeof(code), 2, roots};
    XgFind out;
    int uncertain;
    CHECK(xgFindsOfScript(&s, 6, &out, 1, &uncertain) == 0 && uncertain == 1);
    CHECK(xgFindsOfScript(&s, 6, NULL, 0, &uncertain) == 0 && uncertain == 1);
    code[5 + 6 * XG_FIND_ITEMS + 3] = 0; /* repeated first item fits */
    CHECK(xgFindsOfScript(&s, 6, &out, 1, &uncertain) == 1 && uncertain == 0);
    CHECK(out.kind == XG_FIND_CHEST && out.itemCount == XG_FIND_ITEMS);
    return 0;
}

struct XgDisc {
    int number, reads, wrongRoom, gifts;
};

int xgDiscNumber(const XgDisc* disc) { return disc->number; }

int xgFieldScriptRead(XgDisc* disc, int room, XgFieldScript* s) {
    int n = ++disc->reads;
    int expected = n < 42 ? n : n + 1;
    if (expected >= 222) expected++;
    if (room != expected) disc->wrongRoom = 1;
    if (room != 1 && room != 43 && room != 719) return 0;
    uint8_t code[] = {
        0x35, 0, 4, 4, 1, 0x40, 0xFB, 0x23, 0, 11, 0, 0,
        0x8C, 0, 4, 0xFE, 0x0A, 0x23, 0, 0
    };
    if (disc->gifts) code[14] = 0x81;
    if (room == 43) code[15] = 0;
    s->actors = 2;
    s->routines = calloc(2, sizeof(*s->routines));
    s->codeSize = sizeof(code);
    s->code = malloc(sizeof(code));
    if (!s->code || !s->routines) {
        xgFieldScriptFree(s);
        return 0;
    }
    memcpy(s->code, code, sizeof(code));
    s->routines[1][2] = 12;
    return 1;
}

void xgFieldScriptFree(XgFieldScript* s) {
    free(s->code);
    free(s->routines);
}

static int scanRooms(void) {
    XgDisc disc = {.number = 1}, other = {.number = 2};
    CHECK(!xgFindsBegin(&other));
    XgFindsScan* scan = xgFindsBegin(&disc);
    CHECK(scan && xgFindsProgress(scan) == 0 && xgFindsCount(scan) == 0);
    CHECK(!xgFindsStep(scan, 41) && disc.reads == 41 && xgFindsCount(scan) == 1);
    CHECK(!xgFindsStep(scan, 1) && disc.reads == 42 && xgFindsUncertain(scan) == 1);
    CHECK(xgFindsProgress(scan) > 0 && xgFindsProgress(scan) < 1);
    const XgFindUncertain* u = xgFindsUncertainGet(scan, 0);
    CHECK(u && u->room == 43 && u->actor == 1 && u->pc == 12 && u->variable == 512);
    CHECK(xgFindsStep(scan, 800) == 1 && xgFindsProgress(scan) == 1);
    CHECK(xgFindsStep(scan, 1) == 1 && !disc.wrongRoom && disc.reads == 717);
    CHECK(xgFindsCount(scan) == 1 && xgFindsUncertain(scan) == 1);
    CHECK(!xgFindsGet(scan, -1) && !xgFindsGet(scan, 1) && !xgFindsUncertainGet(scan, 1));
    const XgFind* f = xgFindsGet(scan, 0);
    CHECK(f && f->room == 1 && f->room2 == 719 && chest(f, 1, 1, 3, 0x104));
    XgFind list[] = {*f, *f, *f, *f};
    for (int i = 0; i < 4; i++) list[i].room2 = -1;
    list[1].room = 2;
    list[1].items[0]++;
    list[2].room = 3;
    list[2].bit++;
    CHECK(xgFindsMerge(list, 4) == 4); /* different item, different mark, same room */
    xgFindsFree(scan);
    return 0;
}

static int scanGifts(void) {
    XgDisc disc = {.number = 1, .gifts = 1};
    XgFindsScan* scan = xgFindsBegin(&disc);
    CHECK(scan && xgFindsStep(scan, 800) == 1 && !disc.wrongRoom && disc.reads == 717);
    CHECK(xgFindsCount(scan) == 2 && xgFindsUncertain(scan) == 1);
    const XgFind* a = xgFindsGet(scan, 0);
    const XgFind* b = xgFindsGet(scan, 1);
    CHECK(a && a->room == 1 && gift(a, 1, 1, 3, 0x100));
    CHECK(b && b->room == 719 && gift(b, 1, 1, 3, 0x100));
    const XgFindUncertain* u = xgFindsUncertainGet(scan, 0);
    CHECK(u && u->room == 43 && u->actor == 1 && u->pc == 12 && u->variable == -1);
    xgFindsFree(scan);
    return 0;
}

int main(void) {
    if (twoBoxes() || twoWays() || callsAndLoops() || jumpTable() || longRoutine() ||
        ambiguous() || shortOrDynamic() || scanRooms() || chestAndGift() || giftFromStart() ||
        conversation() || giftCalls() || giftLoop() || sharedGift() || giftBundle() ||
        giftAlternatives() || giftLimits() || chestLimits() || scanGifts()) return 1;
    printf("findstest: %d checks passed\n", checks);
    return 0;
}
