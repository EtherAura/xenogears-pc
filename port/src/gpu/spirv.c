/*
 * A SPIR-V stage's uniform block, push constants and samplers (spirv.h),
 * from its OpName/OpMemberName strings and its Binding, DescriptorSet and
 * Offset decorations; a member's size from its type and the ArrayStride,
 * MatrixStride and Offset decorations. Instruction numbers from the SPIR-V
 * specification (section 3, "Binary Form").
 */

#include "spirv.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    OP_NAME = 5, OP_MEMBER_NAME = 6, OP_TYPE_INT = 21, OP_TYPE_FLOAT = 22, OP_TYPE_VECTOR = 23,
    OP_TYPE_MATRIX = 24, OP_TYPE_IMAGE = 25, OP_TYPE_SAMPLED_IMAGE = 27, OP_TYPE_ARRAY = 28,
    OP_TYPE_STRUCT = 30, OP_TYPE_POINTER = 32, OP_CONSTANT = 43, OP_VARIABLE = 59, OP_DECORATE = 71,
    OP_MEMBER_DECORATE = 72,
};
enum {
    DEC_BLOCK = 2, DEC_ROW_MAJOR = 4, DEC_ARRAY_STRIDE = 6, DEC_MATRIX_STRIDE = 7, DEC_BINDING = 33, DEC_SET = 34,
    DEC_OFFSET = 35,
};
enum { SC_UNIFORM_CONSTANT = 0, SC_UNIFORM = 2, SC_PUSH_CONSTANT = 9 };
enum { MAX_NESTED = 16 }; /* the types one in another that a member's size is worked out through */

typedef struct {
    uint32_t op;        /* the defining instruction (a type's, a constant's, a variable's), 0 none */
    uint32_t a, b;      /* operands: component type/width, count/signedness/length; a constant's low and high word */
    uint32_t stride;    /* arrays: ArrayStride, 0 none */
    uint32_t size;      /* structs: the bytes, worked out at depth sizedAt (typeSize; 0: not yet) */
    int sizedAt;
    uint32_t* members;  /* struct member types */
    uint32_t memberCount;
    const char* name;
    uint32_t binding, set;
    int hasBinding;
    uint32_t storage;   /* variables: storage class; pointers: storage class */
    uint32_t type;      /* variables and pointers: the type pointed to */
} Id;

typedef struct {
    uint32_t type, member;
    const char* name;
    uint32_t offset;
    int hasOffset;
    uint32_t matrixStride; /* 0 none */
    int rowMajor;
} MemberInfo;

/* What was read of a module's ids and of its structs' members. */
typedef struct {
    Id* ids;
    uint32_t bound;
    const MemberInfo* mi;
    int miCount;
} Module;

/* The string at word i (null-terminated, padded to words). */
static const char* str(const uint32_t* w, size_t i, size_t end) {
    if (i >= end) {
        return "";
    }
    const char* s = (const char*)&w[i];
    size_t max = (end - i) * 4;
    return memchr(s, '\0', max) != NULL ? s : "";
}

static int memberKind(const Module* mod, uint32_t t) {
    if (t >= mod->bound) {
        return SPV_MEMBER_OTHER;
    }
    const Id* e = &mod->ids[t];
    switch (e->op) {
    case OP_TYPE_FLOAT:
        return SPV_MEMBER_FLOAT;
    case OP_TYPE_INT:
        return e->b ? SPV_MEMBER_INT : SPV_MEMBER_UINT;
    case OP_TYPE_VECTOR:
        return e->b == 2 ? SPV_MEMBER_VEC2 : e->b == 3 ? SPV_MEMBER_VEC3 : e->b == 4 ? SPV_MEMBER_VEC4
                                                                                     : SPV_MEMBER_OTHER;
    case OP_TYPE_MATRIX:
        return e->b == 4 ? SPV_MEMBER_MAT4 : SPV_MEMBER_OTHER;
    default:
        return SPV_MEMBER_OTHER;
    }
}

/* What the module says of member m of a struct, NULL nothing. */
static const MemberInfo* memberInfo(const Module* mod, uint32_t structId, uint32_t m) {
    for (int i = 0; i < mod->miCount; i++) {
        if (mod->mi[i].type == structId && mod->mi[i].member == m) {
            return &mod->mi[i];
        }
    }
    return NULL;
}

static int tooLarge(char* err, size_t errCap) {
    snprintf(err, errCap, "a block whose size does not fit 32 bits");
    return 0;
}

/* The bytes of type t in a block, `info` being what the module says of the struct's member of that type (NULL
 * nothing): an array's length times its stride, a matrix's columns (rows when it is row major) times its stride, the
 * furthest end of a struct's members. What the module does not give counts as 16 bytes, a matrix as 16 a column. A
 * block's member is at depth 1, a struct's member one deeper than the struct. 1, or 0 when the size does not fit 32
 * bits or the types go past MAX_NESTED (err says so). */
static int typeSize(const Module* mod, uint32_t t, const MemberInfo* info, int depth, uint32_t* size, char* err,
                    size_t errCap) {
    *size = 0;
    if (t >= mod->bound) {
        return 1;
    }
    if (depth > MAX_NESTED) {
        snprintf(err, errCap, "a block of types nested more than %d deep", MAX_NESTED);
        return 0;
    }
    Id* e = &mod->ids[t];
    uint64_t bytes = 16;
    switch (e->op) {
    case OP_TYPE_FLOAT:
    case OP_TYPE_INT:
        bytes = 4;
        break;
    case OP_TYPE_VECTOR:
        bytes = 4 * (uint64_t)e->b;
        break;
    case OP_TYPE_MATRIX: {
        const Id* column = e->a < mod->bound ? &mod->ids[e->a] : NULL;
        bytes = 16 * (uint64_t)e->b;
        if (info != NULL && info->matrixStride != 0) {
            if (!info->rowMajor) {
                bytes = (uint64_t)e->b * info->matrixStride;
            } else if (column != NULL && column->op == OP_TYPE_VECTOR) {
                bytes = (uint64_t)column->b * info->matrixStride;
            }
        }
        break;
    }
    case OP_TYPE_ARRAY: {
        const Id* c = e->b < mod->bound ? &mod->ids[e->b] : NULL;
        uint64_t length = c != NULL && c->op == OP_CONSTANT ? (uint64_t)c->b << 32 | c->a : 0;
        if (length != 0 && e->stride != 0) {
            if (length > UINT32_MAX) {
                return tooLarge(err, errCap);
            }
            bytes = length * e->stride;
        }
        break;
    }
    case OP_TYPE_STRUCT:
        /* (kept for the next member of this type, unless that one is deeper: its own types may then go too deep) */
        if (e->sizedAt < depth) {
            uint64_t furthest = 0;
            for (uint32_t m = 0; m < e->memberCount; m++) {
                const MemberInfo* in = memberInfo(mod, t, m);
                uint32_t inSize;
                if (!typeSize(mod, e->members[m], in, depth + 1, &inSize, err, errCap)) {
                    return 0;
                }
                uint64_t to = in != NULL && in->hasOffset ? (uint64_t)in->offset + inSize : 16;
                furthest = to > furthest ? to : furthest;
            }
            if (furthest > UINT32_MAX) {
                return tooLarge(err, errCap);
            }
            e->size = (uint32_t)furthest;
            e->sizedAt = depth;
        }
        bytes = e->size;
        break;
    default:
        break;
    }
    if (bytes > UINT32_MAX) {
        return tooLarge(err, errCap);
    }
    *size = (uint32_t)bytes;
    return 1;
}

/* The block's members: 1, or 0 when it has more than SPV_MAX_MEMBERS or no size (typeSize), and err says so. */
static int fillBlock(SpvBlock* b, const Module* mod, uint32_t structId, char* err, size_t errCap) {
    const Id* st = &mod->ids[structId];
    if (st->memberCount > SPV_MAX_MEMBERS) {
        snprintf(err, errCap, "a block of more than %d members", SPV_MAX_MEMBERS);
        return 0;
    }
    b->present = 1;
    b->members = 0;
    b->size = 0;
    for (uint32_t m = 0; m < st->memberCount; m++) {
        SpvMember* out = &b->member[b->members];
        memset(out, 0, sizeof(*out));
        const MemberInfo* info = memberInfo(mod, structId, m);
        if (info != NULL) {
            if (info->name != NULL) {
                snprintf(out->name, sizeof(out->name), "%s", info->name);
            }
            if (info->hasOffset) {
                out->offset = info->offset;
            }
        }
        out->kind = memberKind(mod, st->members[m]);
        if (!typeSize(mod, st->members[m], info, 1, &out->size, err, errCap)) {
            return 0;
        }
        uint64_t to = (uint64_t)out->offset + out->size;
        if (to > UINT32_MAX) {
            return tooLarge(err, errCap);
        }
        if (to > b->size) {
            b->size = (uint32_t)to;
        }
        b->members++;
    }
    return 1;
}

int spvReflect(const uint32_t* w, size_t count, SpvReflection* out, char* err, size_t errCap) {
    memset(out, 0, sizeof(*out));
    if (count < 5 || w[0] != 0x07230203u) {
        snprintf(err, errCap, "not a SPIR-V module");
        return 0;
    }
    uint32_t bound = w[3];
    if (bound == 0 || bound > (1u << 22)) {
        snprintf(err, errCap, "SPIR-V id bound %u out of range", bound);
        return 0;
    }
    Id* ids = calloc(bound, sizeof(Id));
    MemberInfo* mi = NULL;
    int miCount = 0, miCap = 0;
    int ok = 1;
    for (size_t i = 5; i < count;) {
        uint32_t n = w[i] >> 16, op = w[i] & 0xFFFF;
        if (n == 0 || i + n > count) {
            snprintf(err, errCap, "SPIR-V instruction at word %zu runs past the end", i);
            ok = 0;
            break;
        }
        const uint32_t* a = &w[i + 1];
        size_t end = i + n;
#define ID(x) ((x) < bound ? &ids[(x)] : NULL)
        switch (op) {
        case OP_NAME:
            if (ID(a[0])) {
                ids[a[0]].name = str(w, i + 2, end);
            }
            break;
        case OP_MEMBER_NAME:
        case OP_MEMBER_DECORATE: {
            MemberInfo* e = NULL;
            for (int k = 0; k < miCount; k++) {
                if (mi[k].type == a[0] && mi[k].member == a[1]) {
                    e = &mi[k];
                }
            }
            if (e == NULL) {
                if (miCount == miCap) {
                    miCap = miCap ? miCap * 2 : 128;
                    mi = realloc(mi, (size_t)miCap * sizeof(*mi));
                }
                e = &mi[miCount++];
                memset(e, 0, sizeof(*e));
                e->type = a[0];
                e->member = a[1];
            }
            if (op == OP_MEMBER_NAME) {
                e->name = str(w, i + 3, end);
            } else if (n >= 5 && a[2] == DEC_OFFSET) {
                e->offset = a[3];
                e->hasOffset = 1;
            } else if (n >= 5 && a[2] == DEC_MATRIX_STRIDE) {
                e->matrixStride = a[3];
            } else if (n >= 4 && a[2] == DEC_ROW_MAJOR) { /* (no operand) */
                e->rowMajor = 1;
            }
            break;
        }
        case OP_DECORATE:
            if (ID(a[0]) && n >= 4) {
                if (a[1] == DEC_BINDING) {
                    ids[a[0]].binding = a[2];
                    ids[a[0]].hasBinding = 1;
                } else if (a[1] == DEC_SET) {
                    ids[a[0]].set = a[2];
                } else if (a[1] == DEC_ARRAY_STRIDE) {
                    ids[a[0]].stride = a[2];
                }
            }
            break;
        case OP_TYPE_INT:
        case OP_TYPE_FLOAT:
        case OP_TYPE_VECTOR:
        case OP_TYPE_MATRIX:
        case OP_TYPE_IMAGE:
        case OP_TYPE_SAMPLED_IMAGE:
        case OP_TYPE_ARRAY:
            if (ID(a[0])) {
                ids[a[0]].op = op;
                ids[a[0]].a = n > 2 ? a[1] : 0;
                ids[a[0]].b = n > 3 ? a[2] : 0;
            }
            break;
        case OP_TYPE_STRUCT:
            if (n >= 2 && a[0] < bound) { /* (a shorter one would have a count below 0) */
                ids[a[0]].op = op;
                ids[a[0]].memberCount = n - 2;
                ids[a[0]].members = (uint32_t*)&a[1]; /* points into the module */
            }
            break;
        case OP_CONSTANT:
            if (n >= 4 && a[1] < bound) {
                ids[a[1]].op = op;
                ids[a[1]].a = a[2];
                ids[a[1]].b = n > 4 ? a[3] : 0;
            }
            break;
        case OP_TYPE_POINTER:
            if (ID(a[0])) {
                ids[a[0]].op = op;
                ids[a[0]].storage = a[1];
                ids[a[0]].type = a[2];
            }
            break;
        case OP_VARIABLE:
            if (ID(a[1])) {
                ids[a[1]].op = op;
                ids[a[1]].type = a[0];
                ids[a[1]].storage = a[2];
            }
            break;
        default:
            break;
        }
#undef ID
        i = end;
    }
    const Module mod = {ids, bound, mi, miCount};
    for (uint32_t v = 0; ok && v < bound; v++) {
        if (ids[v].op != OP_VARIABLE || ids[v].type >= bound) {
            continue;
        }
        const Id* ptr = &ids[ids[v].type];
        uint32_t pointee = ptr->type < bound ? ptr->type : 0;
        if (ids[v].storage == SC_UNIFORM && ids[pointee].op == OP_TYPE_STRUCT) {
            if (out->ubo.present) {
                snprintf(err, errCap, "more than one uniform block");
                ok = 0;
                break;
            }
            if (!fillBlock(&out->ubo, &mod, pointee, err, errCap)) {
                ok = 0;
                break;
            }
            out->ubo.set = ids[v].set;
            out->ubo.binding = ids[v].binding;
        } else if (ids[v].storage == SC_PUSH_CONSTANT && ids[pointee].op == OP_TYPE_STRUCT) {
            if (!fillBlock(&out->push, &mod, pointee, err, errCap)) {
                ok = 0;
                break;
            }
        } else if (ids[v].storage == SC_UNIFORM_CONSTANT && ids[pointee].op == OP_TYPE_SAMPLED_IMAGE) {
            if (out->samplers == SPV_MAX_SAMPLERS) {
                snprintf(err, errCap, "more than %d samplers", SPV_MAX_SAMPLERS);
                ok = 0;
                break;
            }
            SpvSampler* s = &out->sampler[out->samplers++];
            snprintf(s->name, sizeof(s->name), "%s", ids[v].name != NULL ? ids[v].name : "");
            s->set = ids[v].set;
            s->binding = ids[v].binding;
        }
    }
    free(mi);
    free(ids);
    return ok;
}
