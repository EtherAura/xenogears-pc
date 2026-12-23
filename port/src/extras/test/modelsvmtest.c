/* models_vm.c on synthetic ops: which ones the viewer may run (xgMechaOpSafe), and those that start a program
 * that isn't there (xgMechaOpDropProgram); how much of a keyframe is in its file (xgMechaKeyframeSize); the table
 * entries that lie outside their file replaced (xgMechaFixTable); how many of a stream's events are whole in its
 * file (xgMechaEventCount); and the jumps that leave their file (xgMechaOpDropJump). */
#include "extras/models_vm.h"
#include <stdint.h>
#include <stdio.h>

static int checks;
#include "test/check.h"

/* xgMechaOpSafe on one op, given as its words, for a model of four bones. */
#define WORDS(...) ((const uint16_t[]){__VA_ARGS__})
#define SAFE(battle, ...) xgMechaOpSafe(WORDS(__VA_ARGS__), (int)(sizeof(WORDS(__VA_ARGS__)) / sizeof(uint16_t)), battle, 4)
#define FIELD(...) SAFE(0, __VA_ARGS__)
#define BATTLE(...) SAFE(1, __VA_ARGS__)

/* xgMechaOpDropProgram on the op a, b (`words` of them the program's), for a file of two programs: whether it returns
 * `result` and leaves the words as wantA, wantB. */
static int drop(int battle, int extra, int words, uint16_t a, uint16_t b, int result, uint16_t wantA, uint16_t wantB) {
    uint16_t op[2] = {a, b};
    int got = xgMechaOpDropProgram(op, words, battle, 2, extra);
    return got == result && op[0] == wantA && op[1] == wantB;
}

/* xgMechaFixTable's: a file, what replaces an entry outside it, and a table of seven entries at these offsets. */
#define ENTRIES 7
static unsigned char file[64], other[4];
static const uintptr_t offsets[ENTRIES] = {0, 0x28, 0x29, 0x40, 0x41, (uintptr_t)-1, (uintptr_t)0x100000000};

static void fill(void** table) {
    for (int i = 0; i < ENTRIES; i++) {
        table[i] = (void*)((uintptr_t)file + offsets[i]);
    }
}

/* Whether the entries from `from` up to `to` are still the file's, or all replaced. */
static int kept(void* const* table, int from, int to) {
    for (int i = from; i < to; i++) {
        if ((uintptr_t)table[i] != (uintptr_t)file + offsets[i]) return 0;
    }
    return 1;
}

static int replaced(void* const* table, int from, int to) {
    for (int i = from; i < to; i++) {
        if (table[i] != (void*)other) return 0;
    }
    return 1;
}

/* xgMechaEventCount's: records of 6, 0x12, 8 and 4 bytes (types 7, 2 on, 5, 6), 36 in all. */
static const uint8_t stream[64] = {[2] = 7, [8] = 2, [10] = 1, [26] = 5, [34] = 6};

/* Its count of one record at the start of a file of `size` bytes, of this type, byte 4 `on`. */
static int single(uint8_t type, uint8_t on, int size) {
    uint8_t record[64] = {[2] = type, [4] = on};
    return xgMechaEventCount(record, size, 0, 1);
}

/* xgMechaOpDropJump on the op a, b, c (`words` of them the program's), at 0x40 in a file of 0x100 bytes: whether it
 * returns `result` and leaves the words as wantA, wantB and c. */
static int leaves(int battle, int words, uint16_t a, uint16_t b, uint16_t c, int result, uint16_t wantA,
                  uint16_t wantB) {
    uint16_t op[3] = {a, b, c};
    int got = xgMechaOpDropJump(op, words, battle, 0x40, 0x100);
    return got == result && op[0] == wantA && op[1] == wantB && op[2] == c;
}

int main(void) {
    /* (a) Mecha id 0xFB, the one special code neither copy maps; its neighbour 0xFC (the source mecha) is mapped. */
    CHECK(!FIELD(0xFB1F));
    CHECK(!FIELD(0x0014, 0x00FB));
    CHECK(!BATTLE(0x0065, 0xFB00, 0, 0));
    CHECK(FIELD(0xFC1F));

    /* (b) Battle ops 0x51 and 0x4A: eleven visual entities. 0xFA is mecha 0x1F; 0xFB is a branch of 0x4A's own. */
    CHECK(!BATTLE(0x0B51));
    CHECK(BATTLE(0x0A51));
    CHECK(!BATTLE(0x0B4A));
    CHECK(!BATTLE(0xFA4A));
    CHECK(BATTLE(0x0A4A));
    CHECK(BATTLE(0xFB4A));

    /* (c) Battle op 0x67: nine event tracks. */
    CHECK(!BATTLE(0x0067, 0x0900, 0, 0, 0));
    CHECK(BATTLE(0x0067, 0x0800, 0, 0, 0));

    /* (d) Field op 0x3C: no extra sound, bank 2. */
    CHECK(!FIELD(0x023C, 0));
    CHECK(FIELD(0x013C, 0));

    /* (e) Ops that start a program the file doesn't hold, the field's copy (no extra file). */
    CHECK(drop(0, 0, 2, 0x0014, 0x02FF, 1, 0x30, 0));
    CHECK(drop(0, 0, 2, 0x0014, 0x50FF, 1, 0x30, 0));
    CHECK(drop(0, 0, 2, 0xFD14, 0x02FF, 1, 0, 0)); /* the VM returns after it: ends */
    CHECK(drop(0, 0, 2, 0x0215, 1, 1, 0xFF15, 1));
    /* Its last program, none (0xFF), an op that starts none, an op cut short. */
    CHECK(drop(0, 0, 2, 0x0014, 0x01FF, 0, 0x0014, 0x01FF));
    CHECK(drop(0, 0, 2, 0x0115, 1, 0, 0x0115, 1));
    CHECK(drop(0, 0, 2, 0xFF15, 1, 0, 0xFF15, 1));
    CHECK(drop(0, 0, 2, 0x5011, 0, 0, 0x5011, 0));
    CHECK(drop(0, 0, 1, 0x0014, 0x02FF, 0, 0x0014, 0x02FF));

    /* (f) The battle's copy: ids from 0x50 up are the extra file's, lower ones the main file's with or without it. */
    CHECK(drop(1, 0, 1, 0x5016, 0, 1, 0xFF16, 0));
    CHECK(drop(1, 1, 1, 0x5016, 0, 0, 0x5016, 0));
    CHECK(drop(1, 1, 2, 0x0014, 0x50FF, 0, 0x0014, 0x50FF));
    CHECK(drop(1, 1, 2, 0x0014, 0x02FF, 1, 0x30, 0));

    /* (g) Keyframe 0's size: to the next one, at least its header, to the file's end if the next isn't after it. */
    CHECK(xgMechaKeyframeSize(0x20, 0x60, 0x100) == 0x40);
    CHECK(xgMechaKeyframeSize(0x20, 0x24, 0x100) == 0x18);
    CHECK(xgMechaKeyframeSize(0x60, 0x20, 0x100) == 0xA0);
    CHECK(xgMechaKeyframeSize(0x20, 0x101, 0x100) == 0xE0);
    CHECK(xgMechaKeyframeSize(0xE8, 0x100, 0x100) == 0x18);
    /* None: its header cut short, at the end, past it, 4 GB past it, a file shorter than a header. */
    CHECK(xgMechaKeyframeSize(0xE9, 0x100, 0x100) == 0);
    CHECK(xgMechaKeyframeSize(0x100, 0x100, 0x100) == 0);
    CHECK(xgMechaKeyframeSize(0x108, 0x100, 0x100) == 0);
    CHECK(xgMechaKeyframeSize(0x100000000, 0x100, 0x100) == 0);
    CHECK(xgMechaKeyframeSize(0, 0x17, 0x17) == 0);

    /* (h) Keyframes whose header isn't whole in the file: from 0x29 on, and those below it and 4 GB past it. */
    void* table[ENTRIES];
    fill(table);
    CHECK(xgMechaFixTable(table, ENTRIES, file, 0x40, 0x18, other) == 5);
    CHECK(kept(table, 0, 2));
    CHECK(replaced(table, 2, ENTRIES));
    /* Programs: the one at the file's end stays. */
    fill(table);
    CHECK(xgMechaFixTable(table, ENTRIES, file, 0x40, 0, other) == 3);
    CHECK(kept(table, 0, 4));
    CHECK(replaced(table, 4, ENTRIES));
    /* A file shorter than a header holds none; an empty table is left alone. */
    fill(table);
    CHECK(xgMechaFixTable(table, 1, file, 0x17, 0x18, other) == 1 && replaced(table, 0, 1));
    fill(table);
    CHECK(xgMechaFixTable(table, 0, file, 0x40, 0x18, other) == 0 && kept(table, 0, 1));

    /* (i) Four events whole in the file: all of them, no more than asked for, none past the file's end. */
    CHECK(xgMechaEventCount(stream, 36, 0, 4) == 4);
    CHECK(xgMechaEventCount(stream, 36, 0, 3) == 3);
    CHECK(xgMechaEventCount(stream, 36, 0, 5) == 4);
    /* The last one cut, the second one cut, from the second one on. */
    CHECK(xgMechaEventCount(stream, 35, 0, 4) == 3);
    CHECK(xgMechaEventCount(stream, 23, 0, 4) == 1);
    CHECK(xgMechaEventCount(stream, 36, 6, 9) == 3);
    /* A stream at the file's end, near 2 GB, past 4 GB (6 in 32 bits). */
    CHECK(xgMechaEventCount(stream, 36, 36, 1) == 0);
    CHECK(xgMechaEventCount(stream, 36, 0x7FFFFFF0, 1) == 0);
    CHECK(xgMechaEventCount(stream, 36, 0x100000006, 1) == 0);
    /* A trail's start and an effect, whole and a byte short; a type the decoders don't know. */
    CHECK(single(3, 1, 28) == 1);
    CHECK(single(3, 1, 27) == 0);
    CHECK(single(1, 0, 20) == 1);
    CHECK(single(1, 0, 19) == 0);
    CHECK(single(10, 0, 64) == 0);

    /* (j) Jumps the field's copy may take: to the file's end and its start, and 0x31 with its two words at the end. */
    CHECK(leaves(0, 2, 0x32, 0xC0, 0, 0, 0x32, 0xC0));
    CHECK(leaves(0, 2, 0x32, 0xFFC0, 0, 0, 0x32, 0xFFC0));
    CHECK(leaves(0, 2, 0x31, 0xBC, 0, 0, 0x31, 0xBC));
    /* One not armed, 0x36's offset (its second operand), an op only the battle's copy jumps at, an op cut short. */
    CHECK(leaves(0, 2, 0x2E, 0xC2, 0, 0, 0x2E, 0xC2));
    CHECK(leaves(0, 3, 0x136, 0x7FFF, 0xC0, 0, 0x136, 0x7FFF));
    CHECK(leaves(0, 2, 0x33, 0xC2, 0, 0, 0x33, 0xC2));
    CHECK(leaves(0, 1, 0x32, 0xC2, 0, 0, 0x32, 0xC2));
    /* Past the end or before the start: always taken (ends), taken at times (nothing done), armed (none armed). */
    CHECK(leaves(0, 2, 0x32, 0xC2, 0, 1, 0, 0));
    CHECK(leaves(0, 2, 0x163, 0x8000, 0, 1, 0, 0));
    CHECK(leaves(0, 2, 0x35, 0xFFBE, 0, 1, 0x30, 0));
    CHECK(leaves(0, 2, 0x31, 0xBE, 0, 1, 0x30, 0));
    CHECK(leaves(0, 2, 0x12E, 0xC2, 0, 1, 0x2E, 0xC2));
    CHECK(leaves(0, 3, 0x136, 0, 0xC2, 1, 0x36, 0));
    CHECK(leaves(1, 2, 0x33, 0xC2, 0, 1, 0x30, 0));

    printf("models vm: %d checks passed\n", checks);
    return 0;
}
