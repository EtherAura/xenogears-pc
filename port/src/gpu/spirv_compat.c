/*
 * A SPIR-V 1.6 module said in SPIR-V 1.3, for a Vulkan 1.1 or 1.2 device (spirv_compat.h, xg-mrj.3.5).
 * Instruction, operand and enumerant numbers from the SPIR-V specification (section 3, "Binary Form", and its
 * per-version change log, appendix A.2); tests: port/src/gpu/test/spirvcompattest.c, which also has every one
 * of the renderer's shaders checked by spirv-val for Vulkan 1.1.
 */
#include "spirv_compat.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SPV_MAGIC 0x07230203u
#define SPV_1_3 0x00010300u

enum {
    OP_EXTENSION = 10,
    OP_ENTRY_POINT = 15,
    OP_CAPABILITY = 17,
    OP_TYPE_FIRST = 19, /* OpTypeVoid; to OpTypePipe 38, each with its result first */
    OP_TYPE_BOOL = 20,
    OP_TYPE_VECTOR = 23,
    OP_TYPE_ARRAY = 28,
    OP_TYPE_STRUCT = 30,
    OP_TYPE_LAST = 38,
    OP_TYPE_FORWARD_POINTER = 39, /* (no result) */
    OP_VARIABLE = 59,
    OP_DECORATE = 71,
    OP_MEMBER_DECORATE = 72,
    OP_COMPOSITE_CONSTRUCT = 80,
    OP_IMAGE_WRITE = 99,
    OP_SELECT = 169,
    OP_KILL = 252,
    OP_COPY_LOGICAL = 400, /* 1.4 */
    OP_PTR_DIFF = 403,     /* OpPtrEqual 401, OpPtrNotEqual 402: 1.4 */
    OP_TERMINATE_INVOCATION = 4416,
    OP_SDOT = 4450, /* to OpSUDotAccSat 4455: 1.6 */
    OP_SUDOT_ACC_SAT = 4455,
    OP_DEMOTE = 5380,
    OP_IS_HELPER = 5381,
    OP_DECORATE_STRING = 5632, /* and OpMemberDecorateString 5633: 1.4 */
    OP_MEMBER_DECORATE_STRING = 5633,
};
enum { CAP_DEMOTE = 5379 };
enum { DEC_NON_WRITABLE = 24, DEC_NO_SIGNED_WRAP = 4469, DEC_NO_UNSIGNED_WRAP = 4470 };
enum { SC_INPUT = 1, SC_OUTPUT = 3, SC_PRIVATE = 6, SC_FUNCTION = 7 };
enum { IMAGE_SIGN_EXTEND = 0x1000, IMAGE_ZERO_EXTEND = 0x2000 };

static const char DEMOTE_EXTENSION[] = "SPV_EXT_demote_to_helper_invocation";
static const char TERMINATE_EXTENSION[] = "SPV_KHR_terminate_invocation";

/* 1 when the OpExtension at w (n words) names name. */
static int extensionIs(const uint32_t* w, uint32_t n, const char* name) {
    size_t len = strlen(name);
    return n >= 2 && (n - 1) * 4 > len && memcmp(&w[1], name, len + 1) == 0;
}

/* Where an image instruction's optional Image Operands mask is (its word index), 0 when the instruction has
 * none: after Result Type, Result, the image and the coordinate (and the Dref or the component). */
static size_t imageOperandsAt(uint32_t op) {
    switch (op) {
    case 87: case 88: case 91: case 92: /* OpImageSample{Implicit,Explicit}Lod, ...Proj... */
    case 95: case 98:                   /* OpImageFetch, OpImageRead */
    case 305: case 306: case 309: case 310: case 313: case 320: /* the sparse ones of the same shape */
        return 5;
    case 89: case 90: case 93: case 94: /* ...Dref..., ...ProjDref... */
    case 96: case 97:                   /* OpImageGather, OpImageDrefGather */
    case 307: case 308: case 311: case 312: case 314: case 315:
        return 6;
    case OP_IMAGE_WRITE: /* Image, Coordinate, Texel */
        return 4;
    default:
        return 0;
    }
}

/* The words a literal string at w (at most n words) takes, 0 when it has no terminating zero there. */
static size_t stringWords(const uint32_t* w, size_t n) {
    for (size_t i = 0; i < n; i++) {
        uint32_t v = w[i];
        if ((v & 0xff) == 0 || (v & 0xff00) == 0 || (v & 0xff0000) == 0 || (v & 0xff000000u) == 0) return i + 1;
    }
    return 0;
}

typedef struct {
    uint32_t bound;
    unsigned char* storage; /* a variable's storage class + 1 (255 for any above 253), by id; 0: no variable */
    uint32_t* typeOf;       /* a value's type, by id; 0 unknown */
    uint32_t* typeOp;       /* a type's opcode (OpType*), by id; 0: no type */
    unsigned char* count;   /* a vector type's component count, by id */
    uint32_t* component;    /* a vector type's component type, by id */
} Ids;

static void idsFree(Ids* ids) {
    free(ids->storage);
    free(ids->typeOf);
    free(ids->typeOp);
    free(ids->count);
    free(ids->component);
}

static uint32_t* refuse(Ids* ids, char* why, size_t whySize, const char* what, uint32_t a) {
    if (ids != NULL) idsFree(ids);
    if (why != NULL && whySize != 0) snprintf(why, whySize, what, a);
    return NULL;
}

int spvCompatNewer(const uint32_t* words, size_t count) {
    return words != NULL && count >= 5 && words[0] == SPV_MAGIC && words[1] > SPV_1_3;
}

/* The OpSelect at w picks between vectors by one bool: its vector's size (2 to 4), else 0. */
static unsigned selectByBool(const Ids* ids, const uint32_t* w, uint32_t boolType) {
    uint32_t type = w[1], condition = w[3];
    if (type >= ids->bound || ids->typeOp[type] != OP_TYPE_VECTOR || condition >= ids->bound) return 0;
    return boolType != 0 && ids->typeOf[condition] == boolType ? ids->count[type] : 0;
}

uint32_t* spvCompatDowngrade(const uint32_t* words, size_t count, size_t* outCount, char* why, size_t whySize) {
    if (words == NULL || count < 5 || words[0] != SPV_MAGIC) return refuse(NULL, why, whySize, "not SPIR-V", 0);
    if (words[1] <= SPV_1_3) {
        uint32_t* copy = malloc(count * sizeof *copy);
        if (copy == NULL) return refuse(NULL, why, whySize, "out of memory", 0);
        memcpy(copy, words, count * sizeof *words);
        *outCount = count;
        return copy;
    }
    Ids ids = {words[3] ? words[3] : 1, NULL, NULL, NULL, NULL, NULL};
    ids.storage = calloc(ids.bound, 1);
    ids.typeOf = calloc(ids.bound, sizeof *ids.typeOf);
    ids.typeOp = calloc(ids.bound, sizeof *ids.typeOp);
    ids.count = calloc(ids.bound, 1);
    ids.component = calloc(ids.bound, sizeof *ids.component);
    if (!ids.storage || !ids.typeOf || !ids.typeOp || !ids.count || !ids.component) {
        return refuse(&ids, why, whySize, "out of memory", 0);
    }
    int demotes = 0, hasExtension = 0, hasCapability = 0, typesBegun = 0;
    size_t lastCapabilityEnd = 0, extra = 0;
    uint32_t boolType = 0, boolVector[5] = {0}, wantVector[5] = {0};
    /* The first pass: the ids' types and storage classes, what the module demotes with, its selects of vectors
     * by one bool, and what 1.3 cannot say. */
    for (size_t i = 5; i < count;) {
        const uint32_t* w = &words[i];
        uint32_t n = w[0] >> 16, op = w[0] & 0xffff;
        if (n == 0 || i + n > count) {
            return refuse(&ids, why, whySize, "an instruction at word %u runs past the end", (uint32_t)i);
        }
        if (op >= OP_TYPE_FIRST && op <= OP_TYPE_LAST && n >= 2 && w[1] < ids.bound) {
            typesBegun = 1;
            ids.typeOp[w[1]] = op;
            if (op == OP_TYPE_BOOL) boolType = w[1];
            if (op == OP_TYPE_VECTOR && n >= 4) {
                ids.component[w[1]] = w[2];
                ids.count[w[1]] = (unsigned char)(w[3] < 255 ? w[3] : 255);
                if (w[2] == boolType && boolType != 0 && w[3] >= 2 && w[3] <= 4) boolVector[w[3]] = w[1];
            }
        } else if (typesBegun && op != OP_TYPE_FORWARD_POINTER && n >= 3 && w[1] < ids.bound && ids.typeOp[w[1]] &&
                   w[2] < ids.bound) {
            /* From the types on, an instruction whose first operand is a type has its result second. */
            ids.typeOf[w[2]] = w[1];
        }
        if (op == OP_VARIABLE && n >= 4 && w[2] < ids.bound) {
            ids.storage[w[2]] = (unsigned char)(w[3] + 1 > 255 ? 255 : w[3] + 1);
        } else if (op == OP_CAPABILITY && n >= 2) {
            hasCapability |= w[1] == CAP_DEMOTE;
            lastCapabilityEnd = i + n;
        } else if (op == OP_EXTENSION) {
            hasExtension |= extensionIs(w, n, DEMOTE_EXTENSION);
        } else if (op == OP_DEMOTE || op == OP_IS_HELPER) {
            demotes = 1;
        } else if (op == OP_SELECT && n == 6) {
            uint32_t type = w[1] < ids.bound ? ids.typeOp[w[1]] : 0;
            if (type == OP_TYPE_STRUCT || type == OP_TYPE_ARRAY) {
                return refuse(&ids, why, whySize, "an OpSelect of a composite at word %u (SPIR-V 1.4)", (uint32_t)i);
            }
            if (type == OP_TYPE_VECTOR && (w[3] >= ids.bound || ids.typeOf[w[3]] == 0)) {
                return refuse(&ids, why, whySize, "an OpSelect's condition at word %u has no type known here",
                              (uint32_t)i);
            }
            unsigned size = selectByBool(&ids, w, boolType);
            if (size >= 2 && size <= 4) {
                wantVector[size] = 1;
                extra += 3 + size; /* its OpCompositeConstruct */
            } else if (size != 0) {
                return refuse(&ids, why, whySize, "an OpSelect of %u-component vectors by one bool", size);
            }
        } else if ((op >= OP_COPY_LOGICAL && op <= OP_PTR_DIFF) ||
                   (op >= OP_SDOT && op <= OP_SUDOT_ACC_SAT) || op == OP_DECORATE_STRING ||
                   op == OP_MEMBER_DECORATE_STRING) {
            return refuse(&ids, why, whySize, "instruction %u is newer than SPIR-V 1.3", op);
        } else if ((op == OP_DECORATE && n >= 3 && (w[2] == DEC_NO_SIGNED_WRAP || w[2] == DEC_NO_UNSIGNED_WRAP)) ||
                   (op == OP_MEMBER_DECORATE && n >= 4 &&
                    (w[3] == DEC_NO_SIGNED_WRAP || w[3] == DEC_NO_UNSIGNED_WRAP))) {
            return refuse(&ids, why, whySize, "decoration %u is newer than SPIR-V 1.3",
                          op == OP_DECORATE ? w[2] : w[3]);
        }
        i += n;
    }
    if (demotes && !hasCapability) {
        return refuse(&ids, why, whySize, "the module demotes without the DemoteToHelperInvocation capability", 0);
    }
    /* The new ids: the vectors of bools the module lacks (declared after its bool), then one per select. */
    uint32_t bound = words[3];
    for (int size = 2; size <= 4; size++) {
        if (wantVector[size] && boolVector[size] == 0) {
            boolVector[size] = bound++;
            extra += 4;
        }
    }
    size_t lit = strlen(DEMOTE_EXTENSION) / 4 + 1;
    if (demotes && !hasExtension) extra += 1 + lit;
    uint32_t* out = malloc((count + extra) * sizeof *out);
    if (out == NULL) return refuse(&ids, why, whySize, "out of memory", 0);
    /* The second pass writes it out. */
    size_t o = 0;
    out[o++] = SPV_MAGIC;
    out[o++] = SPV_1_3;
    out[o++] = words[2];
    out[o++] = 0; /* the bound, below */
    out[o++] = words[4];
    for (size_t i = 5; i < count;) {
        const uint32_t* w = &words[i];
        uint32_t n = w[0] >> 16, op = w[0] & 0xffff;
        size_t start = o;
        unsigned size = op == OP_SELECT && n == 6 ? selectByBool(&ids, w, boolType) : 0;
        if (op == OP_ENTRY_POINT && n >= 4) {
            /* Execution Model, the function, the name, then the interface: Input and Output alone. */
            size_t name = stringWords(&w[3], n - 3);
            if (name == 0) {
                free(out);
                return refuse(&ids, why, whySize, "an entry point's name at word %u has no end", (uint32_t)i);
            }
            out[o++] = 0; /* (the count, below) */
            for (size_t k = 1; k < 3 + name; k++) out[o++] = w[k];
            for (size_t k = 3 + name; k < n; k++) {
                unsigned sc = w[k] < ids.bound ? ids.storage[w[k]] : 0;
                if (sc == SC_INPUT + 1 || sc == SC_OUTPUT + 1) out[o++] = w[k];
            }
            out[start] = (uint32_t)(o - start) << 16 | op;
        } else if (op == OP_TERMINATE_INVOCATION && n == 1) {
            out[o++] = 1u << 16 | OP_KILL; /* (1.6's terminate is 1.3's OpKill: Vulkan gives both its meaning) */
        } else if (op == OP_EXTENSION && extensionIs(w, n, TERMINATE_EXTENSION)) {
            /* (its instruction is OpKill now: the extension is not needed, nor a device's for it) */
        } else if (op == OP_DECORATE && n == 3 && w[2] == DEC_NON_WRITABLE && w[1] < ids.bound &&
                   (ids.storage[w[1]] == SC_FUNCTION + 1 || ids.storage[w[1]] == SC_PRIVATE + 1)) {
            /* NonWritable on a Function or Private variable (1.4: glslang marks a const array so): a hint, which
             * 1.3 has no place for. Left out. */
        } else if (size != 0) {
            /* The bool as a vector of as many, then the select by it. */
            uint32_t vector = bound++;
            out[o++] = (uint32_t)(3 + size) << 16 | OP_COMPOSITE_CONSTRUCT;
            out[o++] = boolVector[size];
            out[o++] = vector;
            for (unsigned k = 0; k < size; k++) out[o++] = w[3];
            memcpy(&out[o], w, n * sizeof *w);
            out[o + 3] = vector;
            o += n;
        } else {
            memcpy(&out[o], w, n * sizeof *w);
            o += n;
            size_t at = imageOperandsAt(op);
            if (at != 0 && n > at && (out[start + at] & (IMAGE_SIGN_EXTEND | IMAGE_ZERO_EXTEND))) {
                /* Neither takes an operand of its own: the others keep their places. A mask left empty with
                 * nothing after it is left out. */
                out[start + at] &= ~(uint32_t)(IMAGE_SIGN_EXTEND | IMAGE_ZERO_EXTEND);
                if (out[start + at] == 0 && n == at + 1) {
                    o--;
                    out[start] = (uint32_t)(o - start) << 16 | op;
                }
            }
            if (op == OP_TYPE_BOOL) {
                for (uint32_t s = 2; s <= 4; s++) {
                    if (!wantVector[s] || boolVector[s] < words[3]) continue; /* (the module's own) */
                    out[o++] = 4u << 16 | OP_TYPE_VECTOR;
                    out[o++] = boolVector[s];
                    out[o++] = w[1];
                    out[o++] = s;
                }
            }
        }
        i += n;
        if (i == lastCapabilityEnd && demotes && !hasExtension) {
            out[o] = (uint32_t)(1 + lit) << 16 | OP_EXTENSION;
            memset(&out[o + 1], 0, lit * sizeof *out);
            memcpy(&out[o + 1], DEMOTE_EXTENSION, strlen(DEMOTE_EXTENSION));
            o += 1 + lit;
        }
    }
    out[3] = bound;
    idsFree(&ids);
    *outCount = o;
    return out;
}

/* ---- a discard that ends the invocation (spvCompatTerminate, xg-8tzb0) ------------------------------------- */

enum {
    OP_TYPE_VOID = 19,
    OP_TYPE_FUNCTION = 33,
    OP_FUNCTION = 54,
    OP_FUNCTION_END = 56,
    OP_FUNCTION_CALL = 57,
    OP_LABEL = 248,
    OP_BRANCH = 249,
    OP_BRANCH_CONDITIONAL = 250,
    OP_SWITCH = 251,
};
#define SPV_1_6 0x00010600u

/* 1 when the instruction's result, or what it does, takes the other invocations of the quad or subgroup (the
 * SPIR-V grammar's Derivative and Non-Uniform classes, its Group ones a fragment shader can name, the samples at an
 * implicit level of detail, the control barriers, the fragment interlock). */
static int takesOthers(uint32_t op) {
    static const uint16_t ranges[][2] = {
        {87, 87},     {89, 89},     {91, 91},     {93, 93},     /* OpImageSample...ImplicitLod */
        {105, 105},                                             /* OpImageQueryLod */
        {207, 215},                                             /* OpDPdx .. OpFwidthCoarse */
        {224, 224},                                             /* OpControlBarrier */
        {259, 271},                                             /* OpGroupAsyncCopy .. OpGroupSMax */
        {305, 305},   {307, 307},   {309, 309},   {311, 311},   /* OpImageSparseSample...ImplicitLod */
        {333, 366},                                             /* OpGroupNonUniformElect .. QuadSwap */
        {4421, 4422}, {4428, 4432},                             /* OpSubgroup*KHR, OpGroupNonUniformRotateKHR */
        {5000, 5007},                                           /* OpGroup*NonUniformAMD */
        {5110, 5111},                                           /* OpGroupNonUniformQuadAllKHR, ...AnyKHR */
        {5283, 5283},                                           /* OpImageSampleFootprintNV */
        {5296, 5296},                                           /* OpGroupNonUniformPartitionEXT */
        {5364, 5365},                                           /* OpBegin/EndInvocationInterlockEXT */
        {5571, 5581},                                           /* OpSubgroup*INTEL */
        {6142, 6143},                                           /* OpControlBarrierArrive/WaitEXT */
        {6401, 6408},                                           /* OpGroup*KHR */
    };
    for (size_t i = 0; i < sizeof ranges / sizeof ranges[0]; i++) {
        if (op >= ranges[i][0] && op <= ranges[i][1]) return 1;
    }
    return 0;
}

typedef struct {
    size_t begin, end;    /* its words: OpFunction .. past OpFunctionEnd */
    uint32_t id;
    int demotes, others;  /* it (or a function it calls) demotes; takes the others (takesOthers) */
} Function;

/* What the instruction at w does here: 2 demotes (or calls a function that does), 1 takes the others (or calls a
 * function that does), 3 both (a call), 0 neither. */
static int effectOf(const uint32_t* w, const Function* fn, size_t fnCount, const uint32_t* fnOf, uint32_t bound) {
    uint32_t op = w[0] & 0xffff, n = w[0] >> 16;
    if (op == OP_DEMOTE) return 2;
    if (takesOthers(op)) return 1;
    if (op == OP_FUNCTION_CALL && n >= 4 && w[3] < bound && fnOf[w[3]] != 0 && fnOf[w[3]] <= fnCount) {
        const Function* callee = &fn[fnOf[w[3]] - 1];
        return (callee->demotes ? 2 : 0) | (callee->others ? 1 : 0);
    }
    return 0;
}

/* The function at f: 0 when nothing that takes the others can run after one of its demotions, else the word at
 * which one can. blockOf (by id: a block's index + 1), start (by index: its label's word) and reached (by index)
 * are filled here; queue has room for twice the module's blocks. */
static size_t othersAfterDemotion(const uint32_t* words, const Function* f, const Function* fn, size_t fnCount,
                                  const uint32_t* fnOf, uint32_t bound, uint32_t* blockOf, size_t* start,
                                  unsigned char* reached, size_t* queue) {
    size_t blocks = 0, head = 0, tail = 0;
    int after = 0; /* in the block being read, a demotion has run */
    for (size_t i = f->begin; i < f->end; i += words[i] >> 16) {
        const uint32_t* w = &words[i];
        uint32_t op = w[0] & 0xffff;
        if (op == OP_LABEL) {
            if (w[1] < bound) blockOf[w[1]] = (uint32_t)(blocks + 1);
            start[blocks] = i;
            reached[blocks++] = 0;
            after = 0;
            continue;
        }
        int effect = effectOf(w, fn, fnCount, fnOf, bound);
        if (after && (effect & 1)) return i;
        if (effect & 2) after = 1;
        /* Every block this one leads to runs after the demotion. */
        if (after && (op == OP_BRANCH || op == OP_BRANCH_CONDITIONAL || op == OP_SWITCH)) queue[tail++] = i;
    }
    /* Then every block reachable from those: none may take the others. */
#define IS_BLOCK(id) ((id) < bound && blockOf[id] != 0 && blockOf[id] <= blocks && \
                      words[start[blockOf[id] - 1] + 1] == (id) && start[blockOf[id] - 1] >= f->begin)
    while (head < tail) {
        const uint32_t* w = &words[queue[head++]];
        uint32_t op = w[0] & 0xffff, n = w[0] >> 16;
        /* The targets: OpBranch's one, OpBranchConditional's two (then its weights), OpSwitch's default and each
         * case's after its literal, of one word or two (a 64-bit selector): the width every case's target is a
         * block at. Where neither is, every operand that names a block (a stricter test). */
        size_t first = op == OP_BRANCH ? 1 : 2, last = op == OP_BRANCH ? 2 : op == OP_BRANCH_CONDITIONAL ? 4 : n;
        size_t width = 0; /* (OpSwitch: its literals' words; 0: every operand) */
        for (size_t words1 = 1; op == OP_SWITCH && words1 <= 2 && width == 0; words1++) {
            int all = (n - 3) % (words1 + 1) == 0;
            for (size_t k = 3 + words1; k < n && all; k += words1 + 1) all = IS_BLOCK(w[k]);
            if (all) width = words1;
        }
        for (size_t k = first; k < last && k < n;
             k = op != OP_SWITCH || width == 0 ? k + 1 : k == 2 ? 3 + width : k + width + 1) {
            uint32_t target = w[k];
            if (!IS_BLOCK(target)) continue;
            size_t index = blockOf[target] - 1;
            if (reached[index]) continue;
            reached[index] = 1;
            for (size_t i = start[index] + 2; i < f->end; i += words[i] >> 16) {
                uint32_t iop = words[i] & 0xffff;
                if (iop == OP_LABEL) break;
                if (effectOf(&words[i], fn, fnCount, fnOf, bound) & 1) return i;
                if (iop == OP_BRANCH || iop == OP_BRANCH_CONDITIONAL || iop == OP_SWITCH) queue[tail++] = i;
            }
        }
    }
#undef IS_BLOCK
    return 0;
}

/* NULL when no demotion in words (count of them, bound ids, fnCount functions, labels blocks) can be followed by
 * something that takes the others, else what can (a format of one %u, *at). */
static const char* demotionFollowed(const uint32_t* words, size_t count, uint32_t bound, size_t fnCount,
                                    size_t labels, uint32_t* at) {
    Function* fn = calloc(fnCount ? fnCount : 1, sizeof *fn);
    uint32_t* fnOf = calloc(bound ? bound : 1, sizeof *fnOf); /* a function's id: its index + 1 */
    uint32_t* blockOf = calloc(bound ? bound : 1, sizeof *blockOf);
    size_t* start = calloc(labels ? labels : 1, sizeof *start);
    unsigned char* reached = calloc(labels ? labels : 1, 1);
    size_t* queue = calloc(labels * 2 + 1, sizeof *queue); /* (a block's branch: once as the demoting block's, once reached) */
    const char* followed = NULL;
    size_t k = 0;
    if (!fn || !fnOf || !blockOf || !start || !reached || !queue) followed = "out of memory";
    for (size_t i = 5; i < count && followed == NULL; i += words[i] >> 16) {
        uint32_t op = words[i] & 0xffff;
        if (op == OP_FUNCTION && (words[i] >> 16) >= 5 && k < fnCount) {
            fn[k].begin = i;
            fn[k].id = words[i + 2];
            if (fn[k].id < bound) fnOf[fn[k].id] = (uint32_t)(k + 1);
        } else if (op == OP_FUNCTION_END && k < fnCount) {
            fn[k++].end = i + 1;
        }
    }
    if (followed == NULL && k != fnCount) followed = "a function without its end";
    /* What each function does, with what the ones it calls do, until nothing changes. */
    for (int changed = followed == NULL; changed;) {
        changed = 0;
        for (size_t f = 0; f < fnCount; f++) {
            int effects = 0;
            for (size_t i = fn[f].begin; i < fn[f].end; i += words[i] >> 16) {
                effects |= effectOf(&words[i], fn, fnCount, fnOf, bound);
            }
            int demotesNow = fn[f].demotes || (effects & 2), othersNow = fn[f].others || (effects & 1);
            changed |= demotesNow != fn[f].demotes || othersNow != fn[f].others;
            fn[f].demotes = demotesNow;
            fn[f].others = othersNow;
        }
    }
    for (size_t f = 0; f < fnCount && followed == NULL; f++) {
        if (!fn[f].demotes) continue;
        size_t i = othersAfterDemotion(words, &fn[f], fn, fnCount, fnOf, bound, blockOf, start, reached, queue);
        if (i != 0) {
            followed = "instruction %u, which takes the other invocations of its quad or subgroup, can run after a "
                       "discard";
            *at = words[i] & 0xffff;
        }
    }
    free(fn);
    free(fnOf);
    free(blockOf);
    free(start);
    free(reached);
    free(queue);
    return followed;
}

uint32_t* spvCompatTerminate(const uint32_t* words, size_t count, size_t* outCount, char* why, size_t whySize) {
    if (words == NULL || count < 5 || words[0] != SPV_MAGIC) return refuse(NULL, why, whySize, "not SPIR-V", 0);
    uint32_t bound = words[3];
    size_t fnCount = 0, demotes = 0, labels = 0;
    uint32_t voidType = 0, voidFunction = 0;
    for (size_t i = 5; i < count;) {
        const uint32_t* w = &words[i];
        uint32_t n = w[0] >> 16, op = w[0] & 0xffff;
        if (n == 0 || i + n > count) {
            return refuse(NULL, why, whySize, "an instruction at word %u runs past the end", (uint32_t)i);
        }
        if (op == OP_IS_HELPER) {
            return refuse(NULL, why, whySize, "the module asks whether it is a helper invocation (word %u)", (uint32_t)i);
        }
        if (op == OP_DEMOTE) demotes++;
        if (op == OP_FUNCTION) fnCount++;
        if (op == OP_LABEL) labels++;
        if (op == OP_TYPE_VOID && n == 2) voidType = w[1];
        if (op == OP_TYPE_FUNCTION && n == 3 && voidType != 0 && w[2] == voidType && voidFunction == 0) {
            voidFunction = w[1];
        }
        i += n;
    }
    if (demotes != 0) {
        if (voidFunction == 0) return refuse(NULL, why, whySize, "the module demotes but has no type void()", 0);
        uint32_t at = 0;
        const char* followed = demotionFollowed(words, count, bound, fnCount, labels, &at);
        if (followed != NULL) return refuse(NULL, why, whySize, followed, at);
    }
    /* The module again: each demotion a call of the function that ends the invocation (its id the old bound, its
     * label's the next, then each call's result), the demotion's capability and extension left out. */
    uint32_t ender = bound, label = bound + 1, call = bound + 2;
    uint32_t* out = malloc((count + demotes * 3 + 9) * sizeof *out);
    if (out == NULL) return refuse(NULL, why, whySize, "out of memory", 0);
    memcpy(out, words, 5 * sizeof *out);
    size_t o = 5;
    for (size_t i = 5; i < count;) {
        const uint32_t* w = &words[i];
        uint32_t n = w[0] >> 16, op = w[0] & 0xffff;
        if (op == OP_CAPABILITY && n == 2 && w[1] == CAP_DEMOTE) {
            /* (left out: nothing demotes now) */
        } else if (op == OP_EXTENSION && extensionIs(w, n, DEMOTE_EXTENSION)) {
            /* (the same) */
        } else if (op == OP_DEMOTE && n == 1) {
            out[o++] = 4u << 16 | OP_FUNCTION_CALL;
            out[o++] = voidType;
            out[o++] = call++;
            out[o++] = ender;
        } else {
            memcpy(&out[o], w, n * sizeof *w);
            o += n;
        }
        i += n;
    }
    if (demotes != 0) {
        /* void end() { OpTerminateInvocation (SPIR-V 1.6), OpKill (below it: the same meaning, which Vulkan gives
         * both); } as the module's last function. A call of it is a GLSL discard as glslang said it before 1.6,
         * and wherever the demotion stood (a continue construct too: spirv-opt's wrap-opkill makes the same). */
        out[o++] = 5u << 16 | OP_FUNCTION;
        out[o++] = voidType;
        out[o++] = ender;
        out[o++] = 0; /* FunctionControl None */
        out[o++] = voidFunction;
        out[o++] = 2u << 16 | OP_LABEL;
        out[o++] = label;
        out[o++] = 1u << 16 | (words[1] >= SPV_1_6 ? OP_TERMINATE_INVOCATION : OP_KILL);
        out[o++] = 1u << 16 | OP_FUNCTION_END;
        out[3] = call;
    }
    *outCount = o;
    return out;
}
