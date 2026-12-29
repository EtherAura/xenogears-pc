/*
 * The game's memory by PS1 address (retailmem.h). Three steps:
 *
 *   the layout   each type's PS1 size and its fields' PS1 offsets, from the
 *                schema's field tags (m1C_actor is at +0x1C)
 *   the owner    which module's variable or which block of the heap is at an
 *                address now
 *   the pieces   where a read's bytes come from, found once and remembered
 *                until another overlay is loaded or the heap changes: 1 to 4
 *                pieces of bytes, a translated pointer or bitfields
 */

#include "retailmem.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "engine.h"
#include "env.h"
#include "gpu/gpu.h"
#include "main/memory.h"
#include "pc_retail_heap.h"
#include "photo.h"
#include "portmodules.h"
#include "stateportable.h"
#include "stateschema.h"
#include "system.h"

#define RAM 0x80000000u
#define OVERLAYS_END 0x801FC000u /* the heap's end; the stack above it is refused */
#define SCRATCHPAD ((uint32_t)PSX_SCRATCH_BASE)
#define SCRATCHPAD_SIZE 0x400u
#define TAG_ADDRESS 0x00FFFFFFFFFFFFFFull /* an ordering table's tag here: 56 bits of address, 8 of length */

/* ---- the PS1 layout of a type ---- */

typedef struct {
    int32_t field; /* its place in StType.fields */
    uint32_t at;   /* PS1 offset, and how many bytes it has there */
    uint32_t room;
    uint32_t bit;  /* a bitfield's first bit from the struct's start */
} Part;

typedef struct {
    uint32_t size, align; /* align 0: not worked out yet */
    int32_t partCount;
    Part* parts;
} Layout;

/* ---- the variables ---- */

typedef struct {
    uint32_t lo, hi; /* PS1 addresses */
    uint32_t start;  /* the variable's first byte: lo, but in what follows a name inside it */
    const StVar* var;
} Owned;

typedef struct {
    uint32_t start, end; /* what the module covers in the PS1's memory */
    Owned* vars;         /* by address, none over another */
    int32_t count;
} Module;

/* ---- the remembered reads ---- */

enum { FROM_NOWHERE, FROM_BYTES, FROM_POINTER, FROM_TAG, FROM_BITS };

typedef struct {
    uint8_t kind;
    uint8_t n;  /* bytes of the read it gives */
    uint32_t at; /* the first of them in the value it comes from; FROM_BITS: in the struct */
    const uint8_t* native;
    int32_t type; /* FROM_BITS: the struct */
} Piece;

typedef struct {
    uint32_t address;
    uint8_t n;       /* 0: a free slot */
    uint8_t served;
    uint8_t owned;   /* somebody has at least one byte now */
    uint8_t told;    /* an unknown pointer here was reported */
    uint8_t pieces;
    uint8_t dynamic; /* traverses a discriminated union: re-find pieces on every read */
    uint8_t last[4];
    uint32_t changes; /* changesAt its address when the pieces were found */
    Piece piece[4];
} Watch;

static struct {
    int tried, ready;
    const StateSchema* schema;
    Layout* layouts; /* per type of the schema */
    Module* modules; /* per portModules */
    int main;
    const StVar* sounds; /* pSoundEffectsInstances */
    PcHeapBlock* blocks; /* the heap's, by address, as of heapChanges */
    int32_t blockCount;
    uint32_t heapChanges;
    uintptr_t scratchpad;
    Watch* watches;  /* a hash table, its size a power of two */
    uint32_t watchCap, watchUsed;
    char why[200];
} mem;

/* A variable the schema knows without its PS1 address, as the symbol files name the bytes otherwise. (An address
 * in the schema would give it another identity, and older states would lose it.) */
#ifdef VERSION_JP
#define BATTLE_BSS 0x800C35D0u
#define DRAW_ENV_CODE 0x80055FA0u
#define SOUNDS 0x80065270u
#else
#define BATTLE_BSS 0x800C3EB0u
#define DRAW_ENV_CODE 0x80056900u
#define SOUNDS 0x80065BE0u
#endif

/* Two places of main's that no variable of ours holds: the packet of the last drawing environment (the port keeps
 * it in its own LIBGPU), and the sound effects' instance, a block of the sound arena that never moves, with 16
 * tracks where the type declares one. */
#define DRAW_ENV_CODE_SIZE (15 * 4u)
#define SOUND_TRACKS 16u

static uint32_t retailStart(const StVar* v) {
    if (v->module == NULL) return 0;
    if (v->retail != ST_NO_RETAIL) return (uint32_t)v->retail;
    return strcmp(v->name, "battleBssUnion") == 0 ? BATTLE_BSS : 0; /* bss.c; battleBssBlock in the symbol file */
}

static uint32_t roundUp(uint32_t n, uint32_t align) {
    return (n + align - 1) / align * align;
}

static const Layout* layoutOf(int32_t type);
static int64_t fieldTag(const StField* f);

/* An inner struct whose fields carry tags relative to its enclosing struct (the first at native offset 0 has
 * retail > 0): subtract that base so its own layout starts at 0. */
static uint32_t structBase(const StType* t) {
    int64_t base = 0;
    for (int32_t i = 0; i < t->fieldCount; i++) {
        const StField* f = &t->fields[i];
        if (f->off == 0 && (f->bits == 0 || f->bit == 0) && f->retail > 0) {
            base = f->retail;
            break;
        }
    }
    if (base == 0) return 0;
    for (int32_t i = 0; i < t->fieldCount; i++) {
        int64_t tag = fieldTag(&t->fields[i]);
        if (tag != ST_NO_RETAIL && tag < base) return 0;
    }
    return (uint32_t)base;
}

/* An untagged struct/union field whose own members carry outer-struct tags (SeqFile.u14, u1C). */
static int64_t innerTag(int32_t type) {
    const StType* t = type == ST_NONE ? NULL : stateSchemaTypeAt(mem.schema, type);
    if (t == NULL) return ST_NO_RETAIL;
    if (t->kind == ST_STRUCT) {
        uint32_t base = structBase(t);
        return base > 0 ? (int64_t)base : ST_NO_RETAIL;
    }
    if (t->kind == ST_UNION) {
        for (int32_t i = 0; i < t->fieldCount; i++) {
            if (t->fields[i].retail > 0) return t->fields[i].retail;
            int64_t sub = innerTag(t->fields[i].type);
            if (sub != ST_NO_RETAIL) return sub;
        }
    }
    return ST_NO_RETAIL;
}

static int64_t fieldTag(const StField* f) {
    if (f->retail != ST_NO_RETAIL) return f->retail;
    return f->bits == 0 ? innerTag(f->type) : ST_NO_RETAIL;
}

/* The fields' places: by their tags where the struct has them (a field without one is the PC's own then, and left
 * out), else by the rules of C. The first of a run of bitfields has its place that way, the others keep their
 * distance to it. */
static void layStruct(const StType* t, Layout* l) {
    uint32_t base = structBase(t);
    int tagged = 0, run = 0;
    int64_t runShift = 0; /* PS1 bit less native bit, in this run of bitfields */
    uint32_t end = 0;
    for (int32_t i = 0; i < t->fieldCount; i++) {
        tagged |= fieldTag(&t->fields[i]) != ST_NO_RETAIL;
    }
    for (int32_t i = 0; i < t->fieldCount; i++) {
        const StField* f = &t->fields[i];
        const Layout* of = layoutOf(f->type);
        int64_t tag = fieldTag(f);
        Part part = {.field = i};
        if (f->bits > 0) {
            if (!run) {
                uint32_t at = tag != ST_NO_RETAIL ? (uint32_t)(tag - base) : roundUp(end, of->align);
                runShift = (int64_t)at * 8 - f->bit;
                run = 1;
            }
            part.bit = (uint32_t)(f->bit + runShift);
            part.at = part.bit / 8;
            part.room = (part.bit + (uint32_t)f->bits + 7) / 8 - part.at;
        } else {
            run = 0;
            if (tag == ST_NO_RETAIL && tagged) {
                continue;
            }
            part.at = tag != ST_NO_RETAIL ? (uint32_t)(tag - base) : roundUp(end, of->align);
            part.room = of->size;
            for (int32_t k = 0; tag != ST_NO_RETAIL && k < t->fieldCount; k++) { /* an array the PC made longer */
                int64_t next = fieldTag(&t->fields[k]);
                if (next > tag && next - tag < part.room) part.room = (uint32_t)(next - tag);
            }
        }
        if (part.at + part.room > end) end = part.at + part.room;
        if (of->align > l->align) l->align = of->align;
        l->parts[l->partCount++] = part;
    }
    l->size = roundUp(end, l->align);
}

static void layUnion(const StType* t, Layout* l) {
    for (int32_t i = 0; i < t->fieldCount; i++) {
        const Layout* of = layoutOf(t->fields[i].type);
        l->parts[l->partCount++] = (Part){.field = i, .room = of->size};
        if (of->size > l->size) l->size = of->size;
        if (of->align > l->align) l->align = of->align;
    }
    l->size = roundUp(l->size, l->align);
}

static const Layout* layoutOf(int32_t type) {
    static const Layout nothing = {.align = 1};
    if (type == ST_NONE) return &nothing;
    Layout* l = &mem.layouts[type];
    if (l->align != 0) return l;
    const StType* t = stateSchemaTypeAt(mem.schema, type);
    l->align = 1;
    switch (t->kind) {
    case ST_PTR:
    case ST_ADDR:
    case ST_OTAG:
    case ST_SCRATCH:
        l->size = l->align = 4;
        break;
    case ST_ARR: {
        const Layout* of = layoutOf(t->of);
        l->size = of->size * (uint32_t)t->n;
        l->align = of->align;
        break;
    }
    case ST_STRUCT:
    case ST_UNION:
        l->parts = calloc((size_t)t->fieldCount + 1, sizeof *l->parts);
        if (l->parts != NULL) (t->kind == ST_UNION ? layUnion : layStruct)(t, l);
        break;
    default:
        l->size = (uint32_t)t->size;
        if (t->kind != ST_UNKNOWN && t->size > 1) l->align = t->size < 4 ? (uint32_t)t->size : 4;
        break;
    }
    return l;
}

/* ---- the walks ---- */

/* A place's name, written as the walk goes ("gameState.m1924_gold"); NULL where it is not asked for. */
typedef struct {
    char* p;
    size_t size, n;
} Name;

__attribute__((format(printf, 2, 3))) static void nameAdd(Name* name, const char* format, ...) {
    if (name != NULL && name->n < name->size) {
        va_list args;
        va_start(args, format);
        int n = vsnprintf(name->p + name->n, name->size - name->n, format, args);
        va_end(args);
        name->n += n > 0 ? (size_t)n : 0;
    }
}

static const StUnion* unionRule(int32_t type) {
    const StUnion* u = stateSchemaUnion(mem.schema, type);
    if (u != NULL) return u;
    const StType* t = stateSchemaTypeAt(mem.schema, type);
    if (t->name[0] != '\0') u = stateSchemaUnionNamed(mem.schema, t->name);
    if (u != NULL) return u;
    const char* tn = stateSchemaTidName(mem.schema, type);
    return tn != NULL ? stateSchemaUnionNamed(mem.schema, tn) : NULL;
}

/* The active arm of a discriminated union (PC_STATE_UNION), or NULL when the selector names none. */
static const StField* activeUnionArm(const StType* owner, const StUnion* u, int32_t unionType, const uint8_t* native) {
    if (native == NULL) return NULL;
    const StField* sel = NULL;
    for (int32_t i = 0; i < owner->fieldCount; i++) {
        if (strcmp(owner->fields[i].name, u->selector) == 0) {
            sel = &owner->fields[i];
            break;
        }
    }
    if (sel == NULL || sel->bits != 0 || sel->type == ST_NONE) return NULL;
    const StType* st = stateSchemaTypeAt(mem.schema, sel->type);
    if (st->kind != ST_INT || st->size <= 0 || st->size > 8) return NULL;
    uint64_t index = 0;
    memcpy(&index, native + sel->off, (size_t)st->size);
    if (index >= (uint64_t)u->viewCount) return NULL;
    const char* view = u->views[index];
    if (view == NULL || view[0] == '\0') return NULL;
    const StType* ut = stateSchemaTypeAt(mem.schema, unionType);
    for (int32_t i = 0; i < ut->fieldCount; i++) {
        if (strcmp(ut->fields[i].name, view) == 0) return &ut->fields[i];
    }
    return NULL;
}

/* The value at PS1 offset x of an object of a type (at native here): one piece from there to its end, n the bytes
 * left in it (up to 255). 0 where the PS1's object has nothing the PC keeps: padding, a hole between fields. */
static int pieceAt(int32_t type, const uint8_t* native, uint32_t x, Piece* piece, Name* name, int* dynamic) {
    for (;;) {
        const StType* t = type == ST_NONE ? NULL : stateSchemaTypeAt(mem.schema, type);
        if (t == NULL || x >= layoutOf(type)->size) return 0;
        const Layout* l = layoutOf(type);
        *piece = (Piece){.native = native, .at = x, .type = type};
        switch (t->kind) {
        case ST_ARR: {
            uint32_t each = layoutOf(t->of)->size;
            if (each == 0) return 0;
            nameAdd(name, "[%u]", x / each);
            native += (size_t)(x / each) * (size_t)stateSchemaTypeAt(mem.schema, t->of)->size;
            type = t->of;
            x %= each;
            continue;
        }
        case ST_STRUCT:
        case ST_UNION: {
            int32_t i = 0;
            while (i < l->partCount && (x < l->parts[i].at || x - l->parts[i].at >= l->parts[i].room)) i++;
            if (i == l->partCount) return 0;
            const StField* f = &t->fields[l->parts[i].field];
            if (f->name[0] != '\0') nameAdd(name, ".%s", f->name);
            if (f->bits > 0) {
                piece->kind = FROM_BITS;
                piece->n = 1;
                return 1;
            }
            if (t->kind == ST_STRUCT) {
                const StUnion* u = unionRule(type);
                if (u != NULL && strcmp(f->name, u->member) == 0) {
                    if (dynamic != NULL) *dynamic = 1;
                    const StField* arm = activeUnionArm(t, u, f->type, native);
                    if (arm == NULL) return 0;
                    if (arm->name[0] != '\0') nameAdd(name, ".%s", arm->name);
                    native += f->off + arm->off;
                    type = arm->type;
                    x -= l->parts[i].at;
                    continue;
                }
            }
            native += f->off;
            type = f->type;
            x -= l->parts[i].at;
            continue;
        }
        case ST_SCRATCH: /* a work area: what it holds means nothing in another build */
            return 0;
        case ST_PTR:
        case ST_ADDR:
            piece->kind = FROM_POINTER;
            break;
        case ST_OTAG:
            piece->kind = FROM_TAG;
            break;
        default:
            piece->kind = FROM_BYTES;
            break;
        }
        piece->n = (uint8_t)(l->size - x < 255 ? l->size - x : 255);
        return 1;
    }
}

/* The other way: the PS1 offset of native offset off in a type; -1 inside something the PS1 does not have. */
static int64_t retailOffset(int32_t type, const uint8_t* native, uint64_t off) {
    if (off == 0) return 0;
    const StType* t = type == ST_NONE ? NULL : stateSchemaTypeAt(mem.schema, type);
    if (t == NULL || off >= (uint64_t)t->size) return -1;
    const Layout* l = layoutOf(type);
    if (t->kind == ST_ARR) {
        uint64_t each = (uint64_t)stateSchemaTypeAt(mem.schema, t->of)->size;
        if (each == 0) return -1;
        uint64_t idx = off / each;
        int64_t sub = retailOffset(t->of, native != NULL ? native + idx * each : NULL, off % each);
        return sub >= 0 ? (int64_t)(idx * layoutOf(t->of)->size) + sub : -1;
    }
    if (t->kind == ST_STRUCT || t->kind == ST_UNION) {
        const StUnion* u = t->kind == ST_STRUCT && native != NULL ? unionRule(type) : NULL;
        for (int32_t i = 0; i < l->partCount; i++) {
            const StField* c = &t->fields[l->parts[i].field];
            if (c->bits != 0 || c->type == ST_NONE || off < (uint64_t)c->off) continue;
            uint64_t rel = off - (uint64_t)c->off;
            if (rel >= (uint64_t)stateSchemaTypeAt(mem.schema, c->type)->size) continue;
            int32_t nextType = c->type;
            const uint8_t* nextNative = native != NULL ? native + c->off : NULL;
            if (u != NULL && strcmp(c->name, u->member) == 0) {
                const StField* arm = activeUnionArm(t, u, c->type, native);
                if (arm == NULL || arm->type == ST_NONE || rel < (uint64_t)arm->off) return -1;
                rel -= (uint64_t)arm->off;
                nextType = arm->type;
                nextNative = native + c->off + arm->off;
            }
            int64_t sub = retailOffset(nextType, nextNative, rel);
            return sub >= 0 && (uint64_t)sub < l->parts[i].room ? (int64_t)l->parts[i].at + sub : -1;
        }
        return -1;
    }
    return l->size == (uint32_t)t->size ? (int64_t)off : -1;
}

/* ---- the heap's blocks (include/pc_retail_heap.h) ---- */

static int blockOrder(const void* a, const void* b) {
    const PcHeapBlock *x = a, *y = b;
    return (x->address > y->address) - (x->address < y->address);
}

/* The heap's blocks as they are now: read again only after a change. */
static void updateBlocks(void) {
    if (mem.blockCount < 0 || mem.heapChanges != pcHeapChanges()) {
        mem.heapChanges = pcHeapChanges();
        mem.blockCount = pcHeapBlocks(mem.blocks);
        qsort(mem.blocks, (size_t)mem.blockCount, sizeof *mem.blocks, blockOrder);
    }
}

static const PcHeapBlock* blockAt(uint32_t address) {
    updateBlocks();
    int32_t lo = 0, hi = mem.blockCount;
    while (lo < hi) {
        int32_t mid = (lo + hi) / 2;
        if (mem.blocks[mid].address <= address) lo = mid + 1;
        else hi = mid;
    }
    return lo > 0 && address - mem.blocks[lo - 1].address < mem.blocks[lo - 1].retailSize ? &mem.blocks[lo - 1] : NULL;
}

static const StHeapType* heapType(const PcHeapBlock* b) {
    return stateSchemaHeapType(mem.schema, ((const HeapBlock*)b->native)[-1].mC_pcType); /* its header */
}

/* The type of what a block holds and how many of them (PC_HEAP_OF), or ST_NONE: none given, or its PS1 layout does
 * not give the block's PS1 size (the Japanese structs whose fields keep the US tags). Of a struct with more behind
 * it, an array of any length or the caller's own bytes, only the struct counts. */
static int32_t blockType(const PcHeapBlock* b, uint32_t* count) {
    const StHeapType* t = heapType(b);
    if (t == NULL || t->spec != ST_SPEC_TYPE) return ST_NONE;
    uint32_t native = (uint32_t)stateSchemaTypeAt(mem.schema, t->type)->size, retail = layoutOf(t->type)->size;
    int more = t->one || stateSchemaCounted(mem.schema, t->type) != NULL;
    if (native == 0 || retail == 0) return ST_NONE;
    *count = more ? 1 : (uint32_t)b->nativeSize / native;
    uint32_t all = *count * retail;
    return all != 0 && all < b->retailSize + 8 && (more || all + 8 > b->retailSize) ? t->type : ST_NONE;
}

/* A block's name, and the type to go on with: by its own type, else by the variable that points at it. */
static int32_t blockName(const PcHeapBlock* b, Name* name) {
    uint32_t count;
    int32_t type = blockType(b, &count);
    if (type != ST_NONE) {
        nameAdd(name, "heap:%s", heapType(b)->name);
        return type;
    }
    for (int i = -1, k = mem.main; k >= 0; k = portModuleLoaded(++i)) {
        for (int32_t n = 0; n < mem.modules[k].count; n++) {
            const StVar* v = mem.modules[k].vars[n].var;
            const StType* t = v->type == ST_NONE ? NULL : stateSchemaTypeAt(mem.schema, v->type);
            if (t != NULL && t->kind == ST_PTR && *(const void* const*)(uintptr_t)v->addr == b->native &&
                layoutOf(t->to)->size == b->retailSize) {
                nameAdd(name, "heap:%s", v->name);
                return t->to;
            }
        }
    }
    nameAdd(name, "heap:%08x", b->address);
    return ST_NONE;
}

/* What is at x in a block: by its type, or its bytes as they are where the PC's block is no longer than the
 * PS1's. Returns 1 for a piece, 0 for padding inside a typed object (owned, reads 0), -1 for an unreadable tail or
 * wider untyped block. */
static int blockPiece(const PcHeapBlock* b, uint32_t x, Piece* piece, Name* name, int* dynamic) {
    uint32_t count = 0;
    const uint8_t* native = b->native;
    int32_t type = blockType(b, &count), shown = name != NULL ? blockName(b, name) : ST_NONE;
    if (type != ST_NONE) {
        uint32_t each = layoutOf(type)->size;
        if (x / each >= count) return -1;
        if (count > 1) nameAdd(name, "[%u]", x / each);
        native += (size_t)(x / each) * (size_t)stateSchemaTypeAt(mem.schema, type)->size;
        if (!pieceAt(type, native, x % each, piece, name, dynamic)) return 0;
        if (piece->n > b->retailSize - x) piece->n = (uint8_t)(b->retailSize - x);
        return 1;
    }
    if ((uint32_t)b->nativeSize != b->retailSize) return -1;
    if (shown != ST_NONE) pieceAt(shown, native, x, piece, name, NULL);
    *piece = (Piece){.kind = FROM_BYTES, .n = (uint8_t)(b->retailSize - x < 255 ? b->retailSize - x : 255), .at = x,
                     .native = native};
    return 1;
}

/* The PS1 address of a place in the heap; 0 where that is not known. */
static uint32_t heapAddress(uint64_t v) {
    updateBlocks();
    for (int32_t i = 0; i < mem.blockCount; i++) {
        const PcHeapBlock* b = &mem.blocks[i];
        uint64_t off = v - (uintptr_t)b->native;
        if (off == 0) return b->address;
        if (off >= (uint64_t)b->nativeSize) continue;
        uint32_t count = 0;
        int32_t type = blockType(b, &count);
        if (type != ST_NONE) {
            uint64_t each = (uint64_t)stateSchemaTypeAt(mem.schema, type)->size;
            uint64_t idx = off / each;
            int64_t at = idx < count ? retailOffset(type, (const uint8_t*)b->native + idx * each, off % each) : -1;
            uint64_t rel = at >= 0 ? idx * layoutOf(type)->size + (uint64_t)at : b->retailSize;
            return rel < b->retailSize ? b->address + (uint32_t)rel : 0;
        }
        return (uint32_t)b->nativeSize == b->retailSize ? b->address + (uint32_t)off : 0;
    }
    return 0;
}

/* ---- the sound effects' instance ---- */

static const uint8_t* soundsNow(void) {
    return *(const uint8_t* const*)(uintptr_t)mem.sounds->addr;
}

static int32_t soundsType(void) {
    return stateSchemaTypeAt(mem.schema, mem.sounds->type)->to;
}

/* Its last field: the tracks. */
static const StField* soundTracks(void) {
    const StType* t = stateSchemaTypeAt(mem.schema, soundsType());
    return &t->fields[t->fieldCount - 1];
}

static uint32_t trackSize(void) {
    return layoutOf(soundTracks()->type)->size; /* (an array of one) */
}

static uint32_t soundsSize(void) {
    return mem.sounds != NULL ? (uint32_t)soundTracks()->retail + SOUND_TRACKS * trackSize() : 0;
}

static int soundPiece(uint32_t x, Piece* piece, Name* name, int* dynamic) {
    const StField* tracks = soundTracks();
    uint32_t head = (uint32_t)tracks->retail;
    nameAdd(name, "main:pSoundEffectsInstances");
    if (x < head) return pieceAt(soundsType(), soundsNow(), x, piece, name, dynamic);
    int32_t type = stateSchemaTypeAt(mem.schema, tracks->type)->of;
    uint32_t i = (x - head) / trackSize();
    nameAdd(name, ".%s[%u]", tracks->name, i);
    return pieceAt(type, soundsNow() + tracks->off + (size_t)i * (size_t)stateSchemaTypeAt(mem.schema, type)->size,
                   (x - head) % trackSize(), piece, name, dynamic);
}

static uint32_t soundsAddress(uint64_t v) {
    const uint8_t* base = mem.sounds != NULL ? soundsNow() : NULL;
    if (base == NULL || v < (uintptr_t)base) return 0;
    uint64_t off = v - (uintptr_t)base;
    const StField* tracks = soundTracks();
    if (off < (uint64_t)tracks->off) {
        int64_t at = retailOffset(soundsType(), base, off);
        return at >= 0 && (uint32_t)at < (uint32_t)tracks->retail ? SOUNDS + (uint32_t)at : 0;
    }
    int32_t type = stateSchemaTypeAt(mem.schema, tracks->type)->of;
    uint64_t each = (uint64_t)stateSchemaTypeAt(mem.schema, type)->size;
    uint64_t rel = off - (uint64_t)tracks->off;
    if (each == 0 || rel / each >= SOUND_TRACKS) return 0;
    uint64_t idx = rel / each;
    int64_t at = retailOffset(type, base + tracks->off + idx * each, rel % each);
    return at >= 0 ? SOUNDS + (uint32_t)tracks->retail + (uint32_t)idx * trackSize() + (uint32_t)at : 0;
}

/* ---- pointers ---- */

static const Owned* varAt(const Module* m, uint32_t address);

static int varOwns(const StVar* var, uint32_t addr, uint64_t at) {
    for (int k = 0; k < portModuleCount; k++) {
        if (strcmp(portModules[k].name, var->module) != 0) continue;
        if (portModules[k].retailData == 0 || retailStart(var) < portModules[k].retailData) {
            return at < layoutOf(var->type)->size;
        }
        const Owned* o = varAt(&mem.modules[k], addr);
        if (o == NULL) return 0;
        if (o->var == var) return 1;
        return var->retail == ST_NO_RETAIL && at < layoutOf(var->type)->size;
    }
    return 0;
}

/* The PS1 address of a native one: a function, the scratchpad, a place in the heap, a module's variable. */
static uint32_t retailAddress(uint64_t v) {
    if (v == 0) return 0;
    const StFunc* fn = stateSchemaFuncAtAddress(mem.schema, v);
    if (fn != NULL && fn->retail != ST_NO_RETAIL) return (uint32_t)fn->retail;
    if (v - mem.scratchpad < SCRATCHPAD_SIZE) return SCRATCHPAD + (uint32_t)(v - mem.scratchpad);
    uint32_t sound = soundsAddress(v);
    if (sound != 0) return sound;
    uint32_t heap = heapAddress(v);
    if (heap != 0) return heap;
    int32_t i = stateSchemaVarHolding(mem.schema, v);
    if (i != ST_NONE) {
        const StVar* var = stateSchemaVarAt(mem.schema, i);
        uint32_t start = retailStart(var);
        int64_t at = start != 0 ? retailOffset(var->type, (const uint8_t*)(uintptr_t)var->addr, v - var->addr) : -1;
        if (at >= 0 && varOwns(var, start + (uint32_t)at, (uint64_t)at)) return start + (uint32_t)at;
    }
    return RETAIL_UNKNOWN_POINTER;
}

/* A piece's bytes; 0 where they come from a pointer without a PS1 address. */
static int pieceBytes(const Piece* p, uint8_t* out) {
    uint64_t v = 0;
    uint32_t retail = 0;
    switch (p->kind) {
    case FROM_NOWHERE:
        memset(out, 0, p->n);
        return 1;
    case FROM_BYTES:
        memcpy(out, p->native + p->at, p->n);
        return 1;
    case FROM_BITS: {
        const StType* t = stateSchemaTypeAt(mem.schema, p->type);
        const Layout* l = layoutOf(p->type);
        out[0] = 0;
        for (int32_t i = 0; i < l->partCount; i++) {
            const StField* f = &t->fields[l->parts[i].field];
            for (int32_t b = 0; b < f->bits; b++) {
                uint32_t to = l->parts[i].bit + (uint32_t)b, from = (uint32_t)(f->bit + b);
                if (to / 8 == p->at) out[0] |= (uint8_t)((p->native[from / 8] >> (from % 8) & 1) << (to % 8));
            }
        }
        return 1;
    }
    default:
        break;
    }
    memcpy(&v, p->native, sizeof v);
    if (p->kind == FROM_TAG) {
        uint64_t to = v & TAG_ADDRESS;
        retail = to == TAG_ADDRESS ? 0xFFFFFF : retailAddress(to); /* (all ones: the table's end) */
    } else {
        retail = retailAddress(v);
    }
    int known = retail != RETAIL_UNKNOWN_POINTER;
    if (p->kind == FROM_TAG) retail = (retail & 0xFFFFFF) | (uint32_t)(v >> 56) << 24;
    for (int i = 0; i < p->n; i++) {
        out[i] = (uint8_t)(retail >> (8 * (p->at + (uint32_t)i)));
    }
    return known;
}

/* ---- the variables of a module ---- */

static int byAddress(const void* a, const void* b) {
    const Owned *x = a, *y = b;
    return x->lo != y->lo ? (x->lo > y->lo) - (x->lo < y->lo) : (x->hi > y->hi) - (x->hi < y->hi);
}

/* The module's variables in its data (the constants before it are refused), each up to the next one: a few are
 * longer on the PC, and a string's size here runs up to the next name. Only the battle's block goes on behind a name
 * inside it that has a variable of its own here (gCurrentBattleEventSeq). */
static int moduleVars(Module* m, const PortModule* pm, int isMain) {
    int32_t count = stateSchemaVarCount(mem.schema);
    m->start = pm->retailStart;
    m->end = pm->retailEnd;
    m->vars = malloc((size_t)count * 2 * sizeof *m->vars);
    if (m->vars == NULL) return 0;
    for (int32_t i = 0; i < count; i++) {
        const StVar* v = stateSchemaVarAt(mem.schema, i);
        uint32_t lo = retailStart(v);
        if (lo == 0 || strcmp(v->module, pm->name) != 0 || pm->retailData == 0 || lo < pm->retailData ||
            (isMain && lo >= m->end)) {
            continue;
        }
        m->vars[m->count++] = (Owned){lo, lo + layoutOf(v->type)->size, lo, v};
    }
    qsort(m->vars, (size_t)m->count, sizeof *m->vars, byAddress);
    for (int32_t i = 0; i < m->count; i++) {
        Owned rest = m->vars[i];
        if (rest.var->retail == ST_NO_RETAIL && i + 1 < m->count && m->vars[i + 1].hi < rest.hi) {
            memmove(&m->vars[i + 3], &m->vars[i + 2], (size_t)(m->count - i - 2) * sizeof *m->vars);
            rest.lo = m->vars[i + 1].hi;
            m->vars[i + 2] = rest;
            m->count++;
        }
        uint32_t limit = i + 1 < m->count ? m->vars[i + 1].lo : isMain ? m->end : m->vars[i].hi;
        if (m->vars[i].hi > limit) m->vars[i].hi = limit;
        if (m->vars[i].hi > m->end) m->end = m->vars[i].hi; /* an overlay's BSS: past its image */
    }
    return 1;
}

static const Owned* varAt(const Module* m, uint32_t address) {
    int32_t lo = 0, hi = m->count;
    while (lo < hi) {
        int32_t mid = (lo + hi) / 2;
        if (m->vars[mid].hi <= address) lo = mid + 1;
        else hi = mid;
    }
    return lo < m->count && address >= m->vars[lo].lo ? &m->vars[lo] : NULL;
}

static uint32_t mainEnd(void) {
    return mem.modules[mem.main].end;
}

/* The overlay's variable at an address: of the one that was loaded there last, and nobody's where that has none (its
 * code lies over the others' variables). *k: its module. */
static const Owned* overlayVar(uint32_t address, int* k) {
    for (int i = 0; (*k = portModuleLoaded(i)) >= 0; i++) {
        const Module* m = &mem.modules[*k];
        if (address >= m->start && address < m->end) return varAt(m, address);
    }
    return NULL;
}

/* A block that only keeps an overlay's place free: a few bytes here, the overlay itself on the PS1
 * (pcHeapReservation). */
static int keepsPlace(const PcHeapBlock* b) {
    return b->nativeSize <= 8 && b->retailSize > 8;
}

static void varName(const Owned* v, uint32_t address, Name* name) {
    Piece piece;
    nameAdd(name, "%s:%s", v->var->module, v->var->name);
    pieceAt(v->var->type, (const uint8_t*)(uintptr_t)v->var->addr, address - v->start, &piece, name, NULL);
}

/* What is at an address now: one piece from there on, and whose it is: a module's place in portModules,
 * portModuleCount for the heap, -1 for nobody. A block of the heap comes before an overlay's variables: the overlay
 * is gone where one lies over it. */
static int pieceNow(uint32_t a, Piece* p, Name* name, int* dynamic) {
    int owner = mem.main, known = 0;
    const PcHeapBlock* block = a >= mainEnd() ? blockAt(a) : NULL;
    if (a - DRAW_ENV_CODE < DRAW_ENV_CODE_SIZE) {
        uint32_t x = a - DRAW_ENV_CODE;
        nameAdd(name, "main:gpuEnvState.m10_draw.dr_env.code[%u]", x / 4);
        *p = (Piece){.kind = FROM_BYTES, .n = (uint8_t)(DRAW_ENV_CODE_SIZE - x), .at = x,
                     .native = (const uint8_t*)gpuLastDrawEnvCode()};
        known = 1;
    } else if (a - SOUNDS < soundsSize()) {
        if (soundsNow() == NULL) owner = -1;
        else known = soundPiece(a - SOUNDS, p, name, dynamic);
    } else if (block != NULL && !keepsPlace(block)) {
        int got = blockPiece(block, a - block->address, p, name, dynamic);
        known = got > 0;
        owner = got >= 0 ? portModuleCount : -1;
    } else {
        const Owned* v = a < mainEnd() ? varAt(&mem.modules[mem.main], a) : overlayVar(a, &owner);
        if (v == NULL) {
            owner = -1;
        } else {
            known = pieceAt(v->var->type, (const uint8_t*)(uintptr_t)v->var->addr, a - v->start, p, NULL, dynamic);
            if (known && p->n > v->hi - a) p->n = (uint8_t)(v->hi - a);
            if (name != NULL) varName(v, a, name);
        }
    }
    if (!known) *p = (Piece){.n = 1};
    return owner;
}

/* A count that changes whenever something else may be at [address, address + n). */
static uint32_t changesAt(uint32_t address, uint8_t n) {
    uint64_t end = (uint64_t)address + n;
    uint32_t c = 0, sz = soundsSize();
    if (sz != 0 && (uint64_t)address < (uint64_t)SOUNDS + sz && end > SOUNDS) {
        uintptr_t p = (uintptr_t)soundsNow();
        c ^= (uint32_t)p ^ (uint32_t)((uint64_t)p >> 32);
    }
    if (end > mainEnd()) c += portModuleChanges() + pcHeapChanges();
    return c;
}

static uint32_t normal(uint32_t address) {
    uint32_t a = address & 0x1FFFFFFF;
    return a < RETAIL_RAM_SIZE && a != 0 ? RAM | a : a;
}

static void findSounds(void) {
    int32_t i = stateSchemaVarNamed(mem.schema, "pSoundEffectsInstances");
    const StVar* v = i != ST_NONE ? stateSchemaVarAt(mem.schema, i) : NULL;
    const StType* t = v != NULL && v->type != ST_NONE ? stateSchemaTypeAt(mem.schema, v->type) : NULL;
    if (t != NULL && t->kind == ST_PTR && t->to != ST_NONE) mem.sounds = v;
}

int retailMemReady(char* why, size_t size) {
    if (!mem.tried) {
        mem.tried = 1;
        statePortableOn(); /* the schema's place is worked out here, on the game's thread */
        mem.schema = statePortableSchema(mem.why, sizeof mem.why);
        if (mem.schema != NULL) {
            int ok = 1;
            mem.layouts = calloc((size_t)stateSchemaTypeCount(mem.schema) + 1, sizeof *mem.layouts);
            mem.modules = calloc((size_t)portModuleCount + 1, sizeof *mem.modules);
            mem.watchCap = 1024;
            mem.watches = calloc(mem.watchCap, sizeof *mem.watches);
            mem.blocks = malloc(PC_HEAP_BLOCK_LIMIT * sizeof *mem.blocks);
            mem.blockCount = -1;
            ok = mem.layouts != NULL && mem.modules != NULL && mem.watches != NULL && mem.blocks != NULL;
            for (int i = 0; ok && i < portModuleCount; i++) {
                int isMain = strcmp(portModules[i].name, "main") == 0;
                if (isMain) mem.main = i;
                ok = moduleVars(&mem.modules[i], &portModules[i], isMain);
            }
            if (ok) findSounds();
            mem.scratchpad = (uintptr_t)stateSchemaRegion(mem.schema, "pcScratchpad").lo;
            mem.ready = ok;
            if (!ok) snprintf(mem.why, sizeof mem.why, "out of memory");
        }
    }
    if (!mem.ready) snprintf(why, size, "%s", mem.why);
    return mem.ready;
}

int retailMemServes(uint32_t address) {
    uint32_t a = normal(address);
    if (!mem.ready) return 0;
    if (a == 0 || a - SCRATCHPAD < SCRATCHPAD_SIZE) return 1;
    if (a < RAM || a >= OVERLAYS_END) return 0;
    if (a - DRAW_ENV_CODE < DRAW_ENV_CODE_SIZE || a - SOUNDS < soundsSize() || a >= mainEnd()) return 1;
    return varAt(&mem.modules[mem.main], a) != NULL;
}

/* ---- the reads ---- */

/* Where a read's bytes come from now. */
static void findPieces(Watch* w) {
    w->changes = changesAt(w->address, w->n);
    w->owned = 0;
    w->pieces = 0;
    w->dynamic = 0;
    for (uint32_t done = 0; done < w->n;) {
        uint32_t a = w->address + done, room = w->n - done;
        Piece* p = &w->piece[w->pieces++];
        int dyn = 0;
        if (a - SCRATCHPAD < SCRATCHPAD_SIZE) {
            *p = (Piece){.kind = FROM_BYTES, .n = 1, .at = a - SCRATCHPAD, .native = (const uint8_t*)mem.scratchpad};
            w->owned = 1;
        } else if (pieceNow(a, p, NULL, &dyn) >= 0) {
            w->owned = 1;
        }
        if (dyn) w->dynamic = 1;
        if (p->n > room) p->n = (uint8_t)room;
        done += p->n;
    }
}

static uint32_t watchSlot(const Watch* watches, uint32_t cap, uint32_t address, uint8_t n) {
    uint32_t i = (address * 2654435761u >> 8 ^ n) & (cap - 1);
    while (watches[i].n != 0 && (watches[i].address != address || watches[i].n != n)) i = (i + 1) & (cap - 1);
    return i;
}

/* The remembered read of n (1 to 4) bytes at a normal address; NULL without memory for it. force: populate pieces
 * even when byte 0 is unserved (trailing chunks of a multi-chunk read that span a gap). */
static Watch* watchOf(uint32_t address, uint8_t n, int force) {
    if (mem.watchUsed * 4 >= mem.watchCap * 3) {
        uint32_t cap = mem.watchCap * 2;
        Watch* more = calloc(cap, sizeof *more);
        if (more == NULL) return NULL;
        for (uint32_t i = 0; i < mem.watchCap; i++) {
            const Watch* w = &mem.watches[i];
            if (w->n != 0) more[watchSlot(more, cap, w->address, w->n)] = *w;
        }
        free(mem.watches);
        mem.watches = more;
        mem.watchCap = cap;
    }
    Watch* w = &mem.watches[watchSlot(mem.watches, mem.watchCap, address, n)];
    if (w->n == 0) {
        *w = (Watch){.address = address, .n = n, .served = (uint8_t)retailMemServes(address)};
        mem.watchUsed++;
        if (w->served || force) findPieces(w);
    } else if ((w->served || force) && (w->pieces == 0 || w->dynamic || w->changes != changesAt(address, n))) {
        findPieces(w);
    }
    return w;
}

/* The bytes of a remembered read, w->n of them, into w->last. */
static void watchRead(Watch* w) {
    if (!w->owned) return;
    uint32_t done = 0;
    for (int i = 0; i < w->pieces; i++) {
        if (!pieceBytes(&w->piece[i], w->last + done) && !w->told) {
            char name[200];
            w->told = 1;
            fprintf(stderr, "retailmem: %08x (%s) points at something without a PlayStation address\n", w->address,
                    retailMemName(w->address, name, sizeof name) ? name : "?");
        }
        done += w->piece[i].n;
    }
}

uint32_t retailMemRead(uint32_t address, uint8_t* out, uint32_t n) {
    uint32_t a = normal(address);
    if (!mem.ready) return 0;
    for (uint32_t done = 0; done < n;) {
        uint8_t part = (uint8_t)(n - done < 4 ? n - done : 4);
        Watch* w = watchOf(a + done, part, done != 0);
        if (w == NULL || (done == 0 && !w->served)) return 0;
        watchRead(w);
        memcpy(out + done, w->last, part);
        done += part;
    }
    return n;
}

int retailMemName(uint32_t address, char* out, size_t size) {
    uint32_t a = normal(address);
    if (!mem.ready || a < RAM) return 0;
    Name name = {out, size, 0};
    Piece piece;
    if (pieceNow(a, &piece, &name, NULL) >= 0) return 1;
    const Owned* v = NULL;
    for (int i = 0; v == NULL && a >= mainEnd() && i < portModuleCount; i++) {
        v = varAt(&mem.modules[i], a);
    }
    if (v == NULL) return 0;
    name.n = 0;
    varName(v, a, &name);
    return 1;
}

void retailMemForget(void) {
    /* Refresh the mappings on every restore. The same moment in Photo
     * mode still has the last bytes seen at now unowned addresses. */
    int keep = photoActive();
    mem.blockCount = -1;
    for (uint32_t i = 0; i < mem.watchCap; i++) {
        Watch* w = &mem.watches[i];
        if (w->n != 0) {
            if (!keep) memset(w->last, 0, sizeof w->last);
            if (w->served || w->pieces != 0) findPieces(w);
        }
    }
}

/* ---- the image ---- */

void retailMemImage(uint8_t* ram, uint8_t* answered) {
    memset(ram, 0, RETAIL_RAM_SIZE);
    memset(answered, 0, RETAIL_RAM_SIZE);
    if (!mem.ready) return;
    for (uint32_t a = RAM; a < OVERLAYS_END;) {
        Piece p;
        int owner = pieceNow(a, &p, NULL, NULL);
        if (owner >= 0 && p.kind != FROM_NOWHERE && pieceBytes(&p, ram + (a - RAM))) {
            memset(answered + (a - RAM), 1 + owner, p.n);
        }
        a += p.n;
    }
}

/* ---- the log and the dump ---- */

typedef struct {
    uint32_t address;
    unsigned size;
} Listed;

static struct {
    int opened;
    FILE* log;
    Listed* list;
    int count;
    unsigned long dumpAt;
    const char* dumpPath; /* NULL: none, or written */
} watch;

static int readList(const char* path, FILE* log) {
    char line[400], name[300];
    FILE* f = fopen(path, "r");
    if (f == NULL) return 0;
    fprintf(log, "# retail 1 %s %s\n", stateSchemaVersion(mem.schema), engineName(engineThis()));
    while (fgets(line, sizeof line, f) != NULL) {
        Listed v;
        if (sscanf(line, "%x %u %299s", &v.address, &v.size, name) != 3 || line[0] == '#') continue;
        Listed* more = realloc(watch.list, (size_t)(watch.count + 1) * sizeof *more);
        if (more == NULL || (v.size != 1 && v.size != 2 && v.size != 4)) {
            fclose(f);
            return 0;
        }
        watch.list = more;
        watch.list[watch.count] = v;
        fprintf(log, "# %d %08x %u %s\n", watch.count++, v.address, v.size, name);
    }
    fclose(f);
    return 1;
}

static void openWatch(void) {
    const char *list = envText("XG_RETAIL_LIST"), *log = envText("XG_RETAIL_LOG"), *dump = envText("XG_RETAIL_DUMP");
    char why[300];
    watch.opened = 1;
    if (log == NULL && dump == NULL) return;
    if (!retailMemReady(why, sizeof why)) {
        fprintf(stderr, "retailmem: off: %s\n", why);
        return;
    }
    if (dump != NULL) {
        char* end;
        watch.dumpAt = strtoul(dump, &end, 10);
        if (*end == ':') watch.dumpPath = end + 1;
        else fprintf(stderr, "retailmem: XG_RETAIL_DUMP is <vblank>:<file>, not %s\n", dump);
    }
    if (log != NULL) {
        watch.log = fopen(log, "w");
        if (watch.log == NULL || list == NULL || !readList(list, watch.log)) {
            fprintf(stderr, "retailmem: XG_RETAIL_LOG %s: cannot write it, or XG_RETAIL_LIST is no list\n", log);
            if (watch.log != NULL) fclose(watch.log);
            watch.log = NULL;
        }
    }
}

static void logLine(uint32_t ended) {
    fprintf(watch.log, "v %u %d", ended, portGameMode());
    for (int i = 0; i < watch.count; i++) {
        Watch* w = watchOf(normal(watch.list[i].address), (uint8_t)watch.list[i].size, 0);
        if (w == NULL || !w->served) {
            fputs(" -", watch.log);
            continue;
        }
        uint32_t v = 0;
        watchRead(w);
        memcpy(&v, w->last, w->n);
        fprintf(watch.log, " %u%s", v, w->owned ? "" : "?");
    }
    fputc('\n', watch.log);
    fflush(watch.log);
}

static void dumpImage(const char* path) {
    char mask[1100];
    uint8_t* ram = malloc(2 * RETAIL_RAM_SIZE);
    FILE* f = fopen(path, "wb");
    snprintf(mask, sizeof mask, "%s.mask", path);
    FILE* m = fopen(mask, "wb");
    if (ram != NULL && f != NULL && m != NULL) {
        retailMemImage(ram, ram + RETAIL_RAM_SIZE);
        fwrite(ram, 1, RETAIL_RAM_SIZE, f);
        fwrite(ram + RETAIL_RAM_SIZE, 1, RETAIL_RAM_SIZE, m);
        for (int i = 0; i < portModuleCount; i++) fprintf(m, "%s\n", portModules[i].name);
        fputs("heap\n", m);
        for (int32_t i = 0; i < mem.blockCount; i++) {
            const PcHeapBlock* b = &mem.blocks[i];
            if (keepsPlace(b)) continue;
            char text[200] = "";
            int32_t type = blockName(b, &(Name){text, sizeof text, 0});
            fprintf(m, "block %08x %u %s %s\n", b->address, b->retailSize,
                    type != ST_NONE ? stateSchemaTypeAt(mem.schema, type)->tid : "-", text);
        }
    } else {
        fprintf(stderr, "retailmem: cannot write XG_RETAIL_DUMP %s\n", path);
    }
    if (f != NULL) fclose(f);
    if (m != NULL) fclose(m);
    free(ram);
}

void retailMemVBlank(uint32_t ended) {
    if (!watch.opened) openWatch();
    if (watch.log != NULL) logLine(ended);
    if (watch.dumpPath != NULL && ended >= watch.dumpAt) {
        dumpImage(watch.dumpPath);
        watch.dumpPath = NULL;
    }
}
