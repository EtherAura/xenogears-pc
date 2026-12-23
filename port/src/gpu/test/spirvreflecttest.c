/*
 * What the shader chain reads of a compiled stage (spirv.c), without a device
 * or a shader compiler: the modules are built here, word by word, from the
 * SPIR-V specification's instruction layout.
 *
 * A block of many members, as the uniform block and as the push constants: 200
 * floats and exactly SPV_MAX_MEMBERS of them are read whole (the count, the
 * size, the last one's name and offset); one member more is refused, with an
 * error that names the limit.
 *
 * The size of a block that ends in an array, a struct or a matrix, which the
 * module's strides, lengths and offsets give: right for each of them, refused
 * past 32 bits and for types nested too deep, and 16 bytes (16 a matrix column)
 * where the module does not give it.
 *
 * Each member's name, offset, size and kind, in the order the block declares
 * them, and the uniform block's set and binding; a block ends where its furthest
 * member does. Each sampler's name, set and binding, up to 64 of them. A name
 * too long is cut, one without its end or not given is empty.
 *
 * The modules that are refused, each with its error: a second uniform block, a
 * 65th sampler, a header or an instruction's length that cannot be right. One
 * without variables is read, and nothing is found in it.
 *
 *   spirvreflecttest
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "gpu/spirv.h"

static int checks, failures;
#include "test/check.h"

static SpvReflection reflection; /* (large: not on the stack) */

/* ---- a module, word by word ---- */

/* the specification's numbers: instructions, decorations, storage classes */
enum {
    OP_NAME = 5, OP_MEMBER_NAME = 6, OP_MEMORY_MODEL = 14, OP_CAPABILITY = 17, OP_TYPE_INT = 21, OP_TYPE_FLOAT = 22,
    OP_TYPE_VECTOR = 23, OP_TYPE_MATRIX = 24, OP_TYPE_IMAGE = 25, OP_TYPE_SAMPLED_IMAGE = 27, OP_TYPE_ARRAY = 28,
    OP_TYPE_RUNTIME_ARRAY = 29, OP_TYPE_STRUCT = 30, OP_TYPE_POINTER = 32, OP_CONSTANT = 43, OP_SPEC_CONSTANT = 50,
    OP_VARIABLE = 59, OP_DECORATE = 71, OP_MEMBER_DECORATE = 72,
};
enum {
    DEC_BLOCK = 2, DEC_ROW_MAJOR = 4, DEC_COL_MAJOR = 5, DEC_ARRAY_STRIDE = 6, DEC_MATRIX_STRIDE = 7, DEC_BINDING = 33,
    DEC_SET = 34, DEC_OFFSET = 35,
};
enum { SC_UNIFORM_CONSTANT = 0, SC_UNIFORM = 2, SC_PUSH_CONSTANT = 9 };

static uint32_t word[16 * SPV_MAX_MEMBERS + 4096];
static size_t words;   /* those written; past the array's end they are only counted (moduleRead) */
static size_t started; /* the first word of the instruction being written */

static void put(uint32_t w) {
    if (words < sizeof(word) / sizeof(word[0])) {
        word[words] = w;
    }
    words++;
}

/* The header, for ids below bound. */
static void moduleStart(uint32_t bound) {
    words = 0;
    put(0x07230203u); /* the magic number */
    put(0x00010300u); /* version 1.3 */
    put(0);           /* no generator */
    put(bound);
    put(0); /* the schema */
}

/* An instruction: its operands are put between the two. */
static void opStart(uint32_t op) {
    started = words;
    put(op);
}

static void opEnd(void) {
    if (started < sizeof(word) / sizeof(word[0])) {
        word[started] |= (uint32_t)(words - started) << 16;
    }
}

/* An instruction whose operands are all words. */
static void opWords(uint32_t op, const uint32_t* operand, size_t count) {
    opStart(op);
    for (size_t i = 0; i < count; i++) {
        put(operand[i]);
    }
    opEnd();
}
#define OP(op, ...) \
    opWords(op, (const uint32_t[]){__VA_ARGS__}, sizeof((const uint32_t[]){__VA_ARGS__}) / sizeof(uint32_t))

/* A literal string: its bytes from each word's lowest up, ended by a zero byte, the last word filled with zeros. */
static void putText(const char* s) {
    size_t n = strlen(s) + 1;
    for (size_t i = 0; i < n; i += 4) {
        uint32_t w = 0;
        for (size_t k = 0; k < 4 && i + k < n; k++) {
            w |= (uint32_t)(unsigned char)s[i + k] << (8 * k);
        }
        put(w);
    }
}

static void opName(uint32_t id, const char* name) {
    opStart(OP_NAME);
    put(id);
    putText(name);
    opEnd();
}

static void opMemberName(uint32_t type, uint32_t member, const char* name) {
    opStart(OP_MEMBER_NAME);
    put(type);
    put(member);
    putText(name);
    opEnd();
}

/* The module read into `reflection`: spvReflect's result, err its error ("" without one). */
static int moduleRead(char* err, size_t errCap, const char* what) {
    int fits = words <= sizeof(word) / sizeof(word[0]);
    EXPECTF(fits, "%s: the test's module has %zu words, more than its array", what, words);
    err[0] = '\0';
    return fits ? spvReflect(word, words, &reflection, err, errCap) : 0;
}

/* ---- a block of floats ---- */

static void memberName(char* out, size_t cap, int i) {
    snprintf(out, cap, "P%03d", i);
}

/* A module of one block in this storage class: floats P000, P001 ... at offsets 0, 4 ... */
static void floatBlock(int count, uint32_t storage) {
    enum { FLOAT = 1, BLOCK, POINTER, VARIABLE, BOUND };
    char name[16];
    moduleStart(BOUND);
    opName(BLOCK, "Params");
    for (int i = 0; i < count; i++) {
        memberName(name, sizeof(name), i);
        opMemberName(BLOCK, (uint32_t)i, name);
    }
    opName(VARIABLE, "params");
    for (int i = 0; i < count; i++) {
        OP(OP_MEMBER_DECORATE, BLOCK, (uint32_t)i, DEC_OFFSET, 4 * (uint32_t)i);
    }
    OP(OP_DECORATE, BLOCK, DEC_BLOCK);
    if (storage == SC_UNIFORM) {
        OP(OP_DECORATE, VARIABLE, DEC_SET, 0);
        OP(OP_DECORATE, VARIABLE, DEC_BINDING, 0);
    }
    OP(OP_TYPE_FLOAT, FLOAT, 32);
    opStart(OP_TYPE_STRUCT);
    put(BLOCK);
    for (int i = 0; i < count; i++) {
        put(FLOAT);
    }
    opEnd();
    OP(OP_TYPE_POINTER, POINTER, storage, BLOCK);
    OP(OP_VARIABLE, POINTER, VARIABLE, storage);
}

/* A block of `count` floats is read whole. */
static void readWhole(int count, uint32_t storage, const char* what) {
    char err[256], want[16];
    floatBlock(count, storage);
    int ok = moduleRead(err, sizeof(err), what);
    EXPECTF(ok, "%s: refused: %s", what, err);
    if (!ok) {
        return;
    }
    const SpvBlock* b = storage == SC_UNIFORM ? &reflection.ubo : &reflection.push;
    EXPECTF(b->present, "%s: no block found", what);
    EXPECTF(b->members == count, "%s: %d members, want %d", what, b->members, count);
    EXPECTF(b->size == 4 * (uint32_t)count, "%s: %u bytes, want %d", what, b->size, 4 * count);
    if (b->members < 1 || b->members > SPV_MAX_MEMBERS) {
        return;
    }
    const SpvMember* last = &b->member[b->members - 1];
    memberName(want, sizeof(want), count - 1);
    EXPECTF(strcmp(last->name, want) == 0 && last->offset == 4 * (uint32_t)(count - 1),
            "%s: the last member is %s at offset %u, want %s at %d", what, last->name, last->offset, want,
            4 * (count - 1));
}

/* A block of one member more than the limit is refused, by an error that names the limit. */
static void refused(uint32_t storage, const char* what) {
    char err[256], want[64];
    floatBlock(SPV_MAX_MEMBERS + 1, storage);
    int ok = moduleRead(err, sizeof(err), what);
    EXPECTF(!ok, "%s: taken, want it refused", what);
    snprintf(want, sizeof(want), "a block of more than %d members", SPV_MAX_MEMBERS);
    EXPECTF(strstr(err, want) != NULL, "%s: the error is \"%s\", want \"%s\"", what, err, want);
}

/* ---- a block of a vec4 and one member more ---- */

/* The ids of its modules. The member under test is a LAST at offset 16; PART and those after it are the types
 * inside it. */
enum { FLOAT = 1, UINT, VEC2, VEC3, VEC4, BLOCK, POINTER, VARIABLE, LENGTH, LAST, PART, BOUND = PART + 32 };

/* The module up to its decorations; the test puts those of LAST after them. */
static void pairStart(uint32_t storage) {
    moduleStart(BOUND);
    opName(BLOCK, "Params");
    opMemberName(BLOCK, 0, "SourceSize");
    opMemberName(BLOCK, 1, "last");
    opName(VARIABLE, "params");
    OP(OP_MEMBER_DECORATE, BLOCK, 0, DEC_OFFSET, 0);
    OP(OP_MEMBER_DECORATE, BLOCK, 1, DEC_OFFSET, 16);
    OP(OP_DECORATE, BLOCK, DEC_BLOCK);
    if (storage == SC_UNIFORM) {
        OP(OP_DECORATE, VARIABLE, DEC_SET, 0);
        OP(OP_DECORATE, VARIABLE, DEC_BINDING, 0);
    }
}

/* The types every module has; the test puts LAST and what is inside it after them. */
static void pairTypes(void) {
    OP(OP_TYPE_FLOAT, FLOAT, 32);
    OP(OP_TYPE_INT, UINT, 32, 0);
    OP(OP_TYPE_VECTOR, VEC2, FLOAT, 2);
    OP(OP_TYPE_VECTOR, VEC3, FLOAT, 3);
    OP(OP_TYPE_VECTOR, VEC4, FLOAT, 4);
}

static void pairEnd(uint32_t storage) {
    OP(OP_TYPE_STRUCT, BLOCK, VEC4, LAST);
    OP(OP_TYPE_POINTER, POINTER, storage, BLOCK);
    OP(OP_VARIABLE, POINTER, VARIABLE, storage);
}

/* The module is read, its block `want` bytes long. */
static void sizeIs(uint32_t storage, uint32_t want, const char* what) {
    char err[256];
    int ok = moduleRead(err, sizeof(err), what);
    EXPECTF(ok, "%s: refused: %s", what, err);
    if (!ok) {
        return;
    }
    const SpvBlock* b = storage == SC_UNIFORM ? &reflection.ubo : &reflection.push;
    EXPECTF(b->present && b->members == 2, "%s: %d members, want 2", what, b->members);
    EXPECTF(b->size == want, "%s: %u bytes, want %u", what, b->size, want);
    EXPECTF(b->member[1].offset == 16 && b->member[1].size == want - 16,
            "%s: its last member has %u bytes at offset %u, want %u at 16", what, b->member[1].size,
            b->member[1].offset, want - 16);
}

/* The module is refused, with an error of these words. */
static void sizeRefused(const char* want, const char* what) {
    char err[256];
    int ok = moduleRead(err, sizeof(err), what);
    EXPECTF(!ok, "%s: taken (%u bytes), want it refused", what,
            reflection.ubo.present ? reflection.ubo.size : reflection.push.size);
    EXPECTF(strstr(err, want) != NULL, "%s: the error is \"%s\", want \"%s\"", what, err, want);
}

/* LAST an array of `length` of a type, `stride` bytes apart (0: no ArrayStride). */
static void arrayLast(uint32_t storage, uint32_t type, uint32_t length, uint32_t stride) {
    pairStart(storage);
    if (stride != 0) {
        OP(OP_DECORATE, LAST, DEC_ARRAY_STRIDE, stride);
    }
    pairTypes();
    OP(OP_CONSTANT, UINT, LENGTH, length);
    OP(OP_TYPE_ARRAY, LAST, type, LENGTH);
    pairEnd(storage);
}

/* LAST an array of 2^32 + 1 vec4, a length of 64 bits (its low word first), `stride` bytes apart (0: no ArrayStride). */
static void longArrayLast(uint32_t stride) {
    pairStart(SC_UNIFORM);
    if (stride != 0) {
        OP(OP_DECORATE, LAST, DEC_ARRAY_STRIDE, stride);
    }
    pairTypes();
    OP(OP_TYPE_INT, PART, 64, 0);
    OP(OP_CONSTANT, PART, LENGTH, 1, 1);
    OP(OP_TYPE_ARRAY, LAST, VEC4, LENGTH);
    pairEnd(SC_UNIFORM);
}

/* LAST a matrix of `columns` of a vector type, `stride` bytes apart (0: no MatrixStride). */
static void matrixLast(uint32_t storage, uint32_t column, uint32_t columns, uint32_t stride, int rowMajor) {
    pairStart(storage);
    if (rowMajor) {
        OP(OP_MEMBER_DECORATE, BLOCK, 1, DEC_ROW_MAJOR);
    }
    if (stride != 0) {
        OP(OP_MEMBER_DECORATE, BLOCK, 1, DEC_MATRIX_STRIDE, stride);
    }
    pairTypes();
    OP(OP_TYPE_MATRIX, LAST, column, columns);
    pairEnd(storage);
}

/* LAST a struct of two vec4, or an array of `length` of them. */
static void structLast(uint32_t storage, uint32_t length) {
    uint32_t type = length != 0 ? PART : LAST;
    pairStart(storage);
    OP(OP_MEMBER_DECORATE, type, 0, DEC_OFFSET, 0);
    OP(OP_MEMBER_DECORATE, type, 1, DEC_OFFSET, 16);
    if (length != 0) {
        OP(OP_DECORATE, LAST, DEC_ARRAY_STRIDE, 32);
    }
    pairTypes();
    OP(OP_TYPE_STRUCT, type, VEC4, VEC4);
    if (length != 0) {
        OP(OP_CONSTANT, UINT, LENGTH, length);
        OP(OP_TYPE_ARRAY, LAST, PART, LENGTH);
    }
    pairEnd(storage);
}

/* LAST the outermost of `structs` structs, each of two of the one inside it, the innermost of two vec4. */
static void nestedLast(uint32_t storage, uint32_t structs) {
    pairStart(storage);
    for (uint32_t k = 0; k < structs; k++) {
        uint32_t type = k + 1 == structs ? LAST : PART + k;
        OP(OP_MEMBER_DECORATE, type, 0, DEC_OFFSET, 0);
        OP(OP_MEMBER_DECORATE, type, 1, DEC_OFFSET, 16u << k);
    }
    pairTypes();
    for (uint32_t k = 0; k < structs; k++) {
        uint32_t inside = k == 0 ? VEC4 : PART + k - 1;
        OP(OP_TYPE_STRUCT, k + 1 == structs ? LAST : PART + k, inside, inside);
    }
    pairEnd(storage);
}

static void blockSizes(void) {
    arrayLast(SC_UNIFORM, FLOAT, 8, 16);
    sizeIs(SC_UNIFORM, 144, "a uniform block that ends in float[8]");
    arrayLast(SC_PUSH_CONSTANT, VEC4, 16, 16);
    sizeIs(SC_PUSH_CONSTANT, 272, "push constants that end in vec4[16]");
    structLast(SC_UNIFORM, 0);
    sizeIs(SC_UNIFORM, 48, "a uniform block that ends in a struct of two vec4");
    structLast(SC_UNIFORM, 4);
    sizeIs(SC_UNIFORM, 144, "a uniform block that ends in 4 structs of two vec4");
    matrixLast(SC_PUSH_CONSTANT, VEC2, 2, 8, 0);
    sizeIs(SC_PUSH_CONSTANT, 32, "push constants that end in a mat2");
    matrixLast(SC_UNIFORM, VEC3, 3, 16, 0);
    sizeIs(SC_UNIFORM, 64, "a uniform block that ends in a mat3");
    matrixLast(SC_UNIFORM, VEC4, 4, 16, 0);
    sizeIs(SC_UNIFORM, 80, "a uniform block that ends in a mat4");
    /* 2 columns, 3 rows */
    matrixLast(SC_UNIFORM, VEC3, 2, 16, 0);
    sizeIs(SC_UNIFORM, 48, "a uniform block that ends in a mat2x3");
    matrixLast(SC_UNIFORM, VEC3, 2, 16, 1);
    sizeIs(SC_UNIFORM, 64, "a uniform block that ends in a row major mat2x3");
}

/* 32 bits hold the size, or the block is refused. */
static void hugeSizes(void) {
    const char* want = "does not fit 32 bits";
    arrayLast(SC_UNIFORM, VEC4, 0x0FFFFFFE, 16);
    sizeIs(SC_UNIFORM, 0xFFFFFFF0u, "a uniform block of 16 bytes under 4 GB");
    arrayLast(SC_UNIFORM, VEC4, 0x0FFFFFFF, 16);
    sizeRefused(want, "an array that ends at 4 GB for its offset");
    arrayLast(SC_UNIFORM, VEC4, 0x10000000, 16);
    sizeRefused(want, "an array of 4 GB");
    arrayLast(SC_PUSH_CONSTANT, VEC4, 0xFFFFFFFFu, 0xFFFFFFFFu);
    sizeRefused(want, "an array of the largest length and stride");
    longArrayLast(16);
    sizeRefused(want, "an array of a length past 32 bits");
}

/* 16 types one in another are followed, no more. */
static void nestedTypes(void) {
    const char* want = "nested more than 16 deep";
    nestedLast(SC_UNIFORM, 15);
    sizeIs(SC_UNIFORM, 16 + (16u << 15), "a vec4 in 15 structs");
    nestedLast(SC_UNIFORM, 16);
    sizeRefused(want, "a vec4 in 16 structs");
    pairStart(SC_UNIFORM);
    OP(OP_MEMBER_DECORATE, LAST, 0, DEC_OFFSET, 0);
    pairTypes();
    OP(OP_TYPE_STRUCT, LAST, LAST);
    pairEnd(SC_UNIFORM);
    sizeRefused(want, "a struct in itself");
}

/* A size the module does not give: 16 bytes, or 16 a matrix column. */
static void sizeNotGiven(void) {
    arrayLast(SC_UNIFORM, VEC4, 8, 0);
    sizeIs(SC_UNIFORM, 32, "an array without a stride");
    longArrayLast(0);
    sizeIs(SC_UNIFORM, 32, "an array of a length past 32 bits without a stride");
    matrixLast(SC_UNIFORM, VEC2, 2, 0, 0);
    sizeIs(SC_UNIFORM, 48, "a mat2 without a stride");
    pairStart(SC_UNIFORM);
    OP(OP_DECORATE, LAST, DEC_ARRAY_STRIDE, 16);
    pairTypes();
    OP(OP_TYPE_RUNTIME_ARRAY, LAST, VEC4);
    pairEnd(SC_UNIFORM);
    sizeIs(SC_UNIFORM, 32, "a runtime array");
    pairStart(SC_UNIFORM);
    OP(OP_DECORATE, LAST, DEC_ARRAY_STRIDE, 16);
    pairTypes();
    OP(OP_SPEC_CONSTANT, UINT, LENGTH, 8);
    OP(OP_TYPE_ARRAY, LAST, VEC4, LENGTH);
    pairEnd(SC_UNIFORM);
    sizeIs(SC_UNIFORM, 32, "an array whose length is a specialization constant");
    pairStart(SC_UNIFORM);
    OP(OP_DECORATE, LAST, DEC_ARRAY_STRIDE, 16);
    pairTypes();
    OP(OP_TYPE_ARRAY, LAST, VEC4, 0xFFFFFFFFu);
    pairEnd(SC_UNIFORM);
    sizeIs(SC_UNIFORM, 32, "an array whose length is an id out of bounds");
    pairStart(SC_UNIFORM);
    pairTypes();
    OP(OP_TYPE_STRUCT, LAST, FLOAT, 0xFFFFFFFFu);
    pairEnd(SC_UNIFORM);
    sizeIs(SC_UNIFORM, 32, "a struct without offsets, one of its types an id out of bounds");
}

/* ---- a module read, a module refused ---- */

static int isRead(const char* what) {
    char err[256];
    int ok = moduleRead(err, sizeof(err), what);
    EXPECTF(ok == 1, "%s: refused: %s", what, err);
    return ok;
}

/* Refused, with an error of these words. */
static void isRefused(const char* want, const char* what) {
    char err[256];
    int ok = moduleRead(err, sizeof(err), what);
    EXPECTF(!ok, "%s: taken, want it refused", what);
    EXPECTF(strstr(err, want) != NULL, "%s: the error is \"%s\", want \"%s\"", what, err, want);
}

/* ---- a block of members of several types ---- */

/* two types more than pairTypes writes */
enum { INT = PART, MAT4 };

/* neither 0 nor the same: one lost or taken for the other shows */
enum { BLOCK_SET = 2, BLOCK_BINDING = 5 };

/* A member as the module gives it, and the size and the kind its type has. */
typedef struct {
    const char* name;
    uint32_t type, offset, size;
    int kind; /* SPV_MEMBER_* */
} Member;

static void memberBlock(uint32_t storage, const Member* m, uint32_t count) {
    moduleStart(BOUND);
    opName(BLOCK, "Params");
    for (uint32_t i = 0; i < count; i++) {
        opMemberName(BLOCK, i, m[i].name);
    }
    opName(VARIABLE, "params");
    for (uint32_t i = 0; i < count; i++) {
        OP(OP_MEMBER_DECORATE, BLOCK, i, DEC_OFFSET, m[i].offset);
        if (m[i].type == MAT4) {
            OP(OP_MEMBER_DECORATE, BLOCK, i, DEC_COL_MAJOR);
            OP(OP_MEMBER_DECORATE, BLOCK, i, DEC_MATRIX_STRIDE, 16);
        }
    }
    OP(OP_DECORATE, BLOCK, DEC_BLOCK);
    if (storage == SC_UNIFORM) {
        OP(OP_DECORATE, VARIABLE, DEC_SET, BLOCK_SET);
        OP(OP_DECORATE, VARIABLE, DEC_BINDING, BLOCK_BINDING);
    }
    pairTypes();
    OP(OP_TYPE_INT, INT, 32, 1);
    OP(OP_TYPE_MATRIX, MAT4, VEC4, 4);
    opStart(OP_TYPE_STRUCT);
    put(BLOCK);
    for (uint32_t i = 0; i < count; i++) {
        put(m[i].type);
    }
    opEnd();
    OP(OP_TYPE_POINTER, POINTER, storage, BLOCK);
    OP(OP_VARIABLE, POINTER, VARIABLE, storage);
}

/* A block of these members is read: they in this order, `size` bytes in all, and no block of the other storage class. */
static void membersAre(uint32_t storage, const Member* m, int count, uint32_t size, const char* what) {
    memberBlock(storage, m, (uint32_t)count);
    if (!isRead(what)) {
        return;
    }
    const SpvBlock* b = storage == SC_UNIFORM ? &reflection.ubo : &reflection.push;
    const SpvBlock* other = storage == SC_UNIFORM ? &reflection.push : &reflection.ubo;
    EXPECTF(b->present, "%s: no block found", what);
    EXPECTF(!other->present, "%s: a block of the other storage class found too", what);
    EXPECTF(b->members == count, "%s: %d members, want %d", what, b->members, count);
    EXPECTF(b->size == size, "%s: %u bytes, want %u", what, b->size, size);
    if (storage == SC_UNIFORM) {
        EXPECTF(b->set == BLOCK_SET, "%s: set %u, want %d", what, b->set, BLOCK_SET);
        EXPECTF(b->binding == BLOCK_BINDING, "%s: binding %u, want %d", what, b->binding, BLOCK_BINDING);
    }
    for (int i = 0; i < count && i < b->members; i++) {
        const SpvMember* got = &b->member[i];
        EXPECTF(strcmp(got->name, m[i].name) == 0, "%s: member %d is \"%s\", want \"%s\"", what, i, got->name,
                m[i].name);
        EXPECTF(got->offset == m[i].offset, "%s: %s is at offset %u, want %u", what, m[i].name, got->offset,
                m[i].offset);
        EXPECTF(got->size == m[i].size, "%s: %s has %u bytes, want %u", what, m[i].name, got->size, m[i].size);
        EXPECTF(got->kind == m[i].kind, "%s: %s is of kind %d, want %d", what, m[i].name, got->kind, m[i].kind);
    }
}

static void blockMembers(void) {
    static const Member uniform[] = {
        {"Projection", MAT4, 0, 64, SPV_MEMBER_MAT4}, {"OutputSize", VEC4, 64, 16, SPV_MEMBER_VEC4},
        {"Frames", UINT, 80, 4, SPV_MEMBER_UINT},     {"Direction", INT, 84, 4, SPV_MEMBER_INT},
        {"Gain", FLOAT, 88, 4, SPV_MEMBER_FLOAT},
    };
    membersAre(SC_UNIFORM, uniform, 5, 92, "a uniform block of a mat4, a vec4, a uint, an int and a float");
    static const Member push[] = {
        {"OutputSize", VEC4, 0, 16, SPV_MEMBER_VEC4},
        {"Shift", VEC2, 16, 8, SPV_MEMBER_VEC2},
        {"Tint", VEC3, 32, 12, SPV_MEMBER_VEC3},
        {"Gain", FLOAT, 44, 4, SPV_MEMBER_FLOAT},
    };
    membersAre(SC_PUSH_CONSTANT, push, 4, 48, "push constants of a vec4, a vec2, a vec3 and a float");
    /* the member in the middle ends furthest: neither the first one's end (20) nor the last one's (8) is the size */
    static const Member unordered[] = {
        {"Gain", FLOAT, 16, 4, SPV_MEMBER_FLOAT},
        {"OutputSize", VEC4, 32, 16, SPV_MEMBER_VEC4},
        {"Shift", VEC2, 0, 8, SPV_MEMBER_VEC2},
    };
    membersAre(SC_UNIFORM, unordered, 3, 48, "a uniform block whose offsets do not rise");
}

/* ---- more than one uniform block ---- */

/* A module of `count` (4 at most) uniform blocks of a vec4, each of its own type and at its own binding. */
static void uniformBlocks(uint32_t count) {
    enum { BLOCKS = PART, POINTERS = PART + 4, VARIABLES = PART + 8 };
    moduleStart(BOUND);
    for (uint32_t i = 0; i < count; i++) {
        OP(OP_MEMBER_DECORATE, BLOCKS + i, 0, DEC_OFFSET, 0);
        OP(OP_DECORATE, BLOCKS + i, DEC_BLOCK);
        OP(OP_DECORATE, VARIABLES + i, DEC_SET, 0);
        OP(OP_DECORATE, VARIABLES + i, DEC_BINDING, i);
    }
    pairTypes();
    for (uint32_t i = 0; i < count; i++) {
        OP(OP_TYPE_STRUCT, BLOCKS + i, VEC4);
        OP(OP_TYPE_POINTER, POINTERS + i, SC_UNIFORM, BLOCKS + i);
        OP(OP_VARIABLE, POINTERS + i, VARIABLES + i, SC_UNIFORM);
    }
}

static void secondBlock(void) {
    uniformBlocks(1);
    isRead("one uniform block of a vec4");
    uniformBlocks(2);
    isRefused("more than one uniform block", "two uniform blocks of a vec4");
}

/* ---- samplers ---- */

/* SAMPLER is the first one's variable, those of the others come after it */
enum { IMAGE = PART, SAMPLED_IMAGE, SAMPLER_POINTER, SAMPLER };

/* The types down to a sampler's. The image: of floats, 2D (1), no depth, no layers, one sample, read through a
 * sampler (1), of no given format. */
static void samplerTypes(void) {
    OP(OP_TYPE_FLOAT, FLOAT, 32);
    OP(OP_TYPE_IMAGE, IMAGE, FLOAT, 1, 0, 0, 0, 1, 0);
    OP(OP_TYPE_SAMPLED_IMAGE, SAMPLED_IMAGE, IMAGE);
    OP(OP_TYPE_POINTER, SAMPLER_POINTER, SC_UNIFORM_CONSTANT, SAMPLED_IMAGE);
}

/* Sampler i's name, set and binding: the last two never 0 nor the same. */
static void samplerIs(SpvSampler* s, uint32_t i) {
    snprintf(s->name, sizeof(s->name), "Texture%02u", i);
    s->set = 1 + i % 3;
    s->binding = 7 + i;
}

static void samplerModule(uint32_t count) {
    SpvSampler s;
    moduleStart(SAMPLER + count);
    for (uint32_t i = 0; i < count; i++) {
        samplerIs(&s, i);
        opName(SAMPLER + i, s.name);
    }
    for (uint32_t i = 0; i < count; i++) {
        samplerIs(&s, i);
        OP(OP_DECORATE, SAMPLER + i, DEC_SET, s.set);
        OP(OP_DECORATE, SAMPLER + i, DEC_BINDING, s.binding);
    }
    samplerTypes();
    for (uint32_t i = 0; i < count; i++) {
        OP(OP_VARIABLE, SAMPLER_POINTER, SAMPLER + i, SC_UNIFORM_CONSTANT);
    }
}

static void samplers(void) {
    samplerModule(64);
    if (isRead("64 samplers")) {
        EXPECTF(reflection.samplers == 64, "64 samplers: %d read", reflection.samplers);
        for (int i = 0; i < 64 && i < reflection.samplers; i++) {
            const SpvSampler* got = &reflection.sampler[i];
            SpvSampler want;
            samplerIs(&want, (uint32_t)i);
            EXPECTF(strcmp(got->name, want.name) == 0, "sampler %d is \"%s\", want \"%s\"", i, got->name, want.name);
            EXPECTF(got->set == want.set, "sampler %d has set %u, want %u", i, got->set, want.set);
            EXPECTF(got->binding == want.binding, "sampler %d has binding %u, want %u", i, got->binding, want.binding);
        }
    }
    samplerModule(65);
    isRefused("more than 64 samplers", "65 samplers");
}

/* ---- names ---- */

/* The instruction just written loses its last word. */
static void opShorten(void) {
    words--;
    word[started] -= 1u << 16;
}

/* A module of a uniform block of one float and of a sampler, the member and the sampler both of this name (NULL: no
 * OpMemberName and no OpName). Without its end, a name whose text fills its words loses the word that only holds the
 * ending zero. The next instruction's first word then follows the text: its number, below 256, and a zero byte, so
 * that a reader which goes on past the name stops there with one character too many. */
static void namedModule(const char* name, int ended) {
    moduleStart(SAMPLER + 1);
    if (name != NULL) {
        opName(SAMPLER, name);
        if (!ended) {
            opShorten();
        }
        opMemberName(BLOCK, 0, name);
        if (!ended) {
            opShorten();
        }
    }
    OP(OP_MEMBER_DECORATE, BLOCK, 0, DEC_OFFSET, 0);
    OP(OP_DECORATE, BLOCK, DEC_BLOCK);
    OP(OP_DECORATE, VARIABLE, DEC_SET, 0);
    OP(OP_DECORATE, VARIABLE, DEC_BINDING, 0);
    OP(OP_DECORATE, SAMPLER, DEC_SET, 0);
    OP(OP_DECORATE, SAMPLER, DEC_BINDING, 1);
    samplerTypes();
    OP(OP_TYPE_STRUCT, BLOCK, FLOAT);
    OP(OP_TYPE_POINTER, POINTER, SC_UNIFORM, BLOCK);
    OP(OP_VARIABLE, POINTER, VARIABLE, SC_UNIFORM);
    OP(OP_VARIABLE, SAMPLER_POINTER, SAMPLER, SC_UNIFORM_CONSTANT);
}

/* The module is read, its member's and its sampler's name this one. */
static void namesAre(const char* want, const char* what) {
    if (!isRead(what)) {
        return;
    }
    EXPECTF(reflection.ubo.members == 1 && reflection.samplers == 1, "%s: %d members and %d samplers, want 1 and 1",
            what, reflection.ubo.members, reflection.samplers);
    EXPECTF(strcmp(reflection.ubo.member[0].name, want) == 0, "%s: the member is \"%s\", want \"%s\"", what,
            reflection.ubo.member[0].name, want);
    EXPECTF(strcmp(reflection.sampler[0].name, want) == 0, "%s: the sampler is \"%s\", want \"%s\"", what,
            reflection.sampler[0].name, want);
}

static void names(void) {
    static const char longName[] = "abcdefghijklmnopqrstuvwxyz_ABCDEFGHIJKLMNOPQRSTUVWXYZ_0123456789_abcde";
    static const char fullWords[] = "Sharpness_XY";
    _Static_assert(sizeof(longName) - 1 == 70, "a name of 70 characters");
    _Static_assert((sizeof(fullWords) - 1) % 4 == 0, "a name that fills its words");
    char cut[64];
    memcpy(cut, longName, 63);
    cut[63] = '\0';
    namedModule(longName, 1);
    namesAre(cut, "names of 70 characters");
    namedModule(fullWords, 1);
    namesAre(fullWords, "names that fill their words, a zero word after them");
    namedModule(fullWords, 0);
    namesAre("", "names without their ending zero");
    namedModule(NULL, 0);
    namesAre("", "no names");
}

/* ---- modules without variables, and damaged ones ---- */

/* A module that names no id: its capability (1, shaders) and its memory model (0, 1: logical addresses, GLSL's). */
static void idlessModule(uint32_t bound) {
    moduleStart(bound);
    OP(OP_CAPABILITY, 1);
    OP(OP_MEMORY_MODEL, 0, 1);
}

/* The module is read, and it has no block and no sampler. */
static void nothingIn(const char* what) {
    if (!isRead(what)) {
        return;
    }
    EXPECTF(!reflection.ubo.present, "%s: a uniform block found", what);
    EXPECTF(!reflection.push.present, "%s: push constants found", what);
    EXPECTF(reflection.samplers == 0, "%s: %d samplers found", what, reflection.samplers);
}

static void noVariables(void) {
    idlessModule(1);
    nothingIn("a module without ids");
    moduleStart(BOUND);
    OP(OP_MEMBER_DECORATE, BLOCK, 0, DEC_OFFSET, 0);
    OP(OP_DECORATE, BLOCK, DEC_BLOCK);
    samplerTypes();
    OP(OP_TYPE_STRUCT, BLOCK, FLOAT);
    OP(OP_TYPE_POINTER, POINTER, SC_UNIFORM, BLOCK);
    nothingIn("a block's and a sampler's types without a variable");
}

/* Each is a module that is read (noVariables' first, or the block of 4 floats) but for one fault. */
static void damagedModules(void) {
    char want[96];
    floatBlock(4, SC_UNIFORM);
    isRead("a uniform block of 4 floats");

    idlessModule(1);
    words = 4;
    isRefused("not a SPIR-V module", "a module of 4 words");
    floatBlock(4, SC_UNIFORM);
    word[0]++;
    isRefused("not a SPIR-V module", "another magic number");
    idlessModule(0);
    isRefused("id bound 0 out of range", "an id bound of 0");
    floatBlock(4, SC_UNIFORM);
    word[3] = (1u << 22) + 1;
    isRefused("id bound 4194305 out of range", "an id bound over 1 << 22");

    /* the length of the last instruction, the variable's: none, then one word more than are left */
    floatBlock(4, SC_UNIFORM);
    word[started] &= 0xFFFF;
    snprintf(want, sizeof(want), "instruction at word %zu runs past the end", started);
    isRefused(want, "an instruction of 0 words");
    floatBlock(4, SC_UNIFORM);
    word[started] += 1u << 16;
    snprintf(want, sizeof(want), "instruction at word %zu runs past the end", started);
    isRefused(want, "an instruction that runs past the module's end");
}

int main(void) {
    readWhole(200, SC_UNIFORM,"a uniform block of 200 floats");
    readWhole(200, SC_PUSH_CONSTANT, "push constants of 200 floats");
    readWhole(SPV_MAX_MEMBERS, SC_UNIFORM, "a uniform block of SPV_MAX_MEMBERS floats");
    readWhole(SPV_MAX_MEMBERS, SC_PUSH_CONSTANT, "push constants of SPV_MAX_MEMBERS floats");
    refused(SC_UNIFORM, "a uniform block of SPV_MAX_MEMBERS + 1 floats");
    refused(SC_PUSH_CONSTANT, "push constants of SPV_MAX_MEMBERS + 1 floats");
    blockSizes();
    hugeSizes();
    nestedTypes();
    sizeNotGiven();
    blockMembers();
    secondBlock();
    samplers();
    names();
    noVariables();
    damagedModules();
    printf("spirvreflecttest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
