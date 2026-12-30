/*
 * This build's shaders as a program carries them that keeps them once (src/shared/spv_shared.c): as they are, and
 * unpacked by spv_pack.c from the pack that tools/spv_pack.py makes of them, each one is the words glslc wrote. And
 * packs that are cut short, changed or another program's: each refused, with no word written outside the memory
 * given for them. No device needed.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "gpu/spv_pack.h"
#include "xg_spv_all.h"
#include "xg_spv_list.h"
#include "xg_spv_words.h"

static const uint32_t pack[] = {
#include "xg_spv_pack.inc"
};
static const XgSpvWords plain = {
#include "xg_spv_plain.inc"
};

enum {
    PACK_WORDS = sizeof pack / 4,
    OUT_WORDS = sizeof(XgSpvWords) / 4,
    HEAD_WORDS = 12,
    SHAPE_WORDS = 128,
    GUARD = 64, /* words on either side of the memory given */
};
#define GUARD_WORD 0xA5C3965Au

static int failures;

#define CHECK(cond, ...)                                     \
    do {                                                     \
        if (!(cond)) {                                       \
            failures++;                                      \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
            fprintf(stderr, __VA_ARGS__);                    \
            fputc('\n', stderr);                             \
        }                                                    \
    } while (0)

static const uint64_t sums[2] = XG_SPV_SUMS;
static uint32_t *room, *out, *changed;
static int refused, accepted; /* of the packs with a word changed */

static const char* unpack(const uint32_t* from, size_t words, size_t outWords, const uint64_t expected[2]) {
    for (int i = 0; i < GUARD; i++) room[i] = room[GUARD + outWords + i] = GUARD_WORD;
    const char* wrong = spvUnpack(from, words, out, outWords, expected);
    for (int i = 0; i < GUARD; i++) {
        CHECK(room[i] == GUARD_WORD && room[GUARD + outWords + i] == GUARD_WORD, "written outside its memory (%d)", i);
    }
    return wrong;
}

/* The first of the shaders that is not as glslc wrote it (NULL: none). */
static const char* notAsWritten(const XgSpvWords* words) {
#define SAME(id, file) \
    if (sizeof words->id != sizeof xgSpv_##id || memcmp(words->id, xgSpv_##id, sizeof xgSpv_##id) != 0) return file;
    XG_SPV_LIST(SAME)
    return NULL;
}

static void testShaders(void) {
    clock_t from = clock();
    const char* wrong = unpack(pack, PACK_WORDS, OUT_WORDS, sums);
    double ms = (double)(clock() - from) * 1000 / CLOCKS_PER_SEC;
    CHECK(wrong == NULL, "refused: %s", wrong);
    if (wrong != NULL) return;
    const char* other = notAsWritten((const XgSpvWords*)out);
    CHECK(other == NULL, "%s is not as glslc wrote it", other);
#define ONE(id, file) +1
    const uint32_t shaders = 0 XG_SPV_LIST(ONE);
    CHECK(pack[2] == shaders, "%u shaders in the pack, %u in the build", pack[2], shaders);
    printf("spvpacktest: %u shaders, %zu bytes from %zu, unpacked in %.0f ms\n", shaders, sizeof(XgSpvWords), sizeof pack, ms);
}

/* The pack with one word another: refused, or every shader still right (the word was padding, or what only the
 * packing tool reads). */
static void changeWord(size_t at, uint32_t to, const char* what) {
    uint32_t was = changed[at];
    changed[at] = to;
    if (unpack(changed, PACK_WORDS, OUT_WORDS, sums) == NULL) {
        accepted++;
        const char* other = notAsWritten((const XgSpvWords*)out);
        CHECK(other == NULL, "%s: not refused, and %s is not as glslc wrote it", what, other);
    } else {
        refused++;
    }
    changed[at] = was;
}

static void testDamaged(void) {
    char what[80];
    /* each word of the head: its bits, none set, all set (a number past the pack or the memory) */
    for (size_t i = 0; i < HEAD_WORDS; i++) {
        snprintf(what, sizeof what, "the head's word %zu", i);
        changeWord(i, changed[i] ^ 1, what);
        changeWord(i, changed[i] ^ 0x80000000u, what);
        if (changed[i] != 0) changeWord(i, 0, what);
        changeWord(i, 0xFFFFFFFFu, what);
    }
    /* the shape of a load (opcode 61), an access chain (65) and a label (248) */
    static const int shaped[] = {61, 65, 248};
    for (size_t i = 0; i < sizeof shaped / sizeof shaped[0]; i++) {
        snprintf(what, sizeof what, "the shape of opcode %d", shaped[i]);
        size_t at = HEAD_WORDS + (size_t)shaped[i] / 2;
        changeWord(at, changed[at] ^ (2u << (16 * (shaped[i] % 2))), what);
        changeWord(at, changed[at] | (0xFCu << (16 * (shaped[i] % 2))), what);
    }
    /* the shaders' sizes */
    changeWord(HEAD_WORDS + SHAPE_WORDS, changed[HEAD_WORDS + SHAPE_WORDS] + 1, "a shader one word longer");
    changeWord(HEAD_WORDS + SHAPE_WORDS + 1, 0xFFFFFFFFu, "a shader longer than all");
    changeWord(HEAD_WORDS + SHAPE_WORDS + 2, 0, "a shader without a word");
    /* the packed data: a bit in 40 places */
    size_t data = HEAD_WORDS + SHAPE_WORDS + pack[2] + (pack[8] + 3) / 4;
    for (size_t i = 0; i < 40; i++) {
        size_t at = data + (PACK_WORDS - 8 - data) * i / 39;
        snprintf(what, sizeof what, "the data's word %zu", at - data);
        changeWord(at, changed[at] ^ (1u << (i * 7 % 32)), what);
    }
    CHECK(memcmp(changed, pack, sizeof pack) == 0, "the test's own copy is not the pack any more");
    CHECK(accepted <= 8, "%d of %d changed packs were taken", accepted, accepted + refused);
}

static void testLengths(void) {
    static const size_t shorter[] = {0, 1, HEAD_WORDS - 1, HEAD_WORDS + SHAPE_WORDS - 1, HEAD_WORDS + SHAPE_WORDS,
                                     HEAD_WORDS + SHAPE_WORDS + 100, PACK_WORDS / 2, PACK_WORDS - 1};
    for (size_t i = 0; i < sizeof shorter / sizeof shorter[0]; i++) {
        /* (memory of just that size, for a sanitizer to see a read past it) */
        uint32_t* cut = malloc(shorter[i] * 4 + 1);
        memcpy(cut, pack, shorter[i] * 4);
        CHECK(unpack(cut, shorter[i], OUT_WORDS, sums) != NULL, "a pack of %zu words: not refused", shorter[i]);
        free(cut);
    }
    CHECK(unpack(pack, PACK_WORDS, OUT_WORDS - 1, sums) != NULL, "memory one word short: not refused");
    CHECK(unpack(pack, PACK_WORDS, 0, sums) != NULL, "no memory: not refused");
    static const uint64_t others[2][2] = {{0, 0}, {1, 1}};
    for (int i = 0; i < 2; i++) {
        uint64_t other[2] = {sums[0] + others[i][0], sums[1] + 1 - others[i][1]};
        CHECK(unpack(pack, PACK_WORDS, OUT_WORDS, other) != NULL, "another program's sums (%d): not refused", i);
    }
}

int main(void) {
    room = malloc(((size_t)OUT_WORDS + 2 * GUARD) * 4);
    changed = malloc(sizeof pack);
    if (room == NULL || changed == NULL) return 1;
    out = room + GUARD;
    memcpy(changed, pack, sizeof pack);
    const char* other = notAsWritten(&plain);
    CHECK(other == NULL, "%s, kept as it is, is not as glslc wrote it", other);
    testShaders();
    testDamaged();
    testLengths();
    testShaders();
    free(changed);
    free(room);
    if (failures == 0) printf("spvpacktest: ok\n");
    return failures != 0;
}
