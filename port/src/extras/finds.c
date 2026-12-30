/* Finds in the field scripts. A box gives the contents of a variable
 * filled at room start. A gift names its items in the talk itself. */
#include "finds.h"
#include "grow.h"

#include <stdlib.h>
#include <string.h>

static int word(const uint8_t* p) { return p[0] | p[1] << 8; }

/* OP_FB and OPX_SET_FLAG_BIT_FIELD pack a byte offset above the bit
 * number. getVariable and setVar halve even that offset. saveStateToKernel
 * copies the first 512 halfwords. */
enum { SAVED = 512, CALL_DEPTH = 4 };

static unsigned markMask(const uint8_t* c, int setting, int* variable) {
    int offset;
    unsigned mask;
    if ((setting && c[0] == 0xFE && c[1] == 0x0A) || (!setting && c[0] == 0xFB)) {
        int packed = word(c + (setting ? 2 : 1));
        offset = packed >> 4;
        mask = 1u << (packed & 15);
    } else if (setting && (c[0] == 0x3A || c[0] == 0x3F) && (c[5] & 0x40)) {
        offset = word(c + 1);
        int value = word(c + 3);
        if (c[0] == 0x3A) {
            if (value >= 16) return 0;
            mask = 1u << value;
        } else {
            if (value & (value - 1)) return 0; /* only single-bit ORs */
            mask = value;
        }
    } else if (!setting && c[0] == 0x02 && (c[5] == 0x46 || c[5] == 0x49 || c[5] == 0x4A)) {
        offset = word(c + 1);
        mask = word(c + 3);
    } else {
        return 0;
    }
    *variable = offset / 2;
    return *variable < SAVED ? mask : 0;
}

/* For chests, key each visit by instruction, actor and caller. The caller's
 * own visit keeps the rest of the return stack. For gifts, share one graph
 * across the room, with a separate entry for each called part. */
enum { BEFORE, AFTER };
enum {
    ENTRY = 1, ITEM = 1 << 1, TO_GIFT = 1 << 2, TO_END = 1 << 3, NO_ITEM_TO_END = 1 << 4,
    SETS = 1 << 5, NO_SET_TO_END = 1 << 6, FROM_START = 1 << 7,
    SET_WITHOUT_ITEM = 1 << 8, NO_SET_FROM_START = 1 << 9, LATER = 1 << 10, HAS_NEXT = 1 << 11
};
typedef struct {
    int pc, actor, caller, depth, same;
    int edges[2], seen, pending;
    int callee;
} Visit;

typedef struct {
    int to, next;
} Edge;

typedef struct {
    const XgFieldScript* script;
    const uint8_t* lengths;
    int* head; /* visits at each pc, -1 for none */
    Visit* visits;
    int count, capacity;
    int gifts;
    Edge* edges;
    int edgeCount, edgeCapacity;
} Walk;

static int reach(Walk* w, int from, int pc, int actor, int caller) {
    if (pc >= w->script->codeSize || !w->lengths[pc]) return 1;
    int i = w->head[pc];
    while (i >= 0 && !w->gifts && (w->visits[i].actor != actor || w->visits[i].caller != caller))
        i = w->visits[i].same;
    if (i < 0) {
        if (!xgGrow((void**)&w->visits, &w->capacity, sizeof(Visit), w->count, 64)) return 0;
        i = w->count++;
        int depth = caller < 0 ? 0 : w->visits[caller].depth + 1;
        w->visits[i] = (Visit){pc, actor, caller, depth, w->head[pc], {-1, -1}, 0, -1, -1};
        w->head[pc] = i;
    }
    if (from >= 0) {
        if (!xgGrow((void**)&w->edges, &w->edgeCapacity, sizeof(Edge), w->edgeCount + 1, 128)) return 0;
        w->edges[w->edgeCount] = (Edge){from, w->visits[i].edges[BEFORE]};
        w->visits[i].edges[BEFORE] = w->edgeCount++;
        w->edges[w->edgeCount] = (Edge){i, w->visits[from].edges[AFTER]};
        w->visits[from].edges[AFTER] = w->edgeCount++;
    } else if (w->gifts) w->visits[i].seen |= ENTRY;
    return 1;
}

static int routine(Walk* w, int actor, int slot, int keepPaths) {
    const XgFieldScript* s = w->script;
    int first = w->count;
    int start = s->routines[actor][slot];
    if (start == 0 && s->code[0] == 0xFF) return 1; /* arrival table */
    if (!reach(w, -1, start, actor, -1)) return 0;
    for (int i = first; i < w->count; i++) {
        /* reach can move the array. */
        Visit v = w->visits[i];
        int from = keepPaths ? i : -1;
        const uint8_t* c = s->code + v.pc;
        int op = c[0], next = v.pc + w->lengths[v.pc];
        if (op == 0x0D) { /* RETURN */
            if (v.caller >= 0) {
                Visit call = w->visits[v.caller];
                if (!reach(w, from, call.pc + w->lengths[call.pc], actor, call.caller)) return 0;
            }
            continue;
        }
        if (op == 0xA6) { /* computed jump into the following table */
            int index = word(c + 1);
            if (index & 0x8000) {
                if (!reach(w, from, next + 3 * (index & 0x7FFF), actor, v.caller)) return 0;
            } else {
                for (int q = next; q < s->codeSize && w->lengths[q] == 3 && s->code[q] == 1; q += 3)
                    if (!reach(w, from, q, actor, v.caller)) return 0;
            }
            continue;
        }
        if (w->gifts && (op == 0x05 || op == 0x06)) {
            int target = word(c + 1);
            if (!reach(w, from, next, actor, -1) || !reach(w, -1, target, actor, -1)) return 0;
            if (target < s->codeSize) w->visits[i].callee = w->head[target];
            continue;
        }
        /* The two unconditional calls only continue via RETURN. */
        if (op != 0x05 && op != 0x06 && !xgFieldEndsFlow(op) && !reach(w, from, next, actor, v.caller))
            return 0;
        int at = xgFieldJumpOffset(op == 0xFE ? c[1] : op, op == 0xFE);
        if (at) {
            int call = !w->gifts && (op == 0x05 || op == 0x06 || op == 0x0A || op == 0xCC);
            if ((!call || v.depth < CALL_DEPTH) && !reach(w, from, word(c + at), actor, call ? i : v.caller))
                return 0;
        }
    }
    return 1;
}

/* Label all reachable instructions, omitting any with a barred flag.
 * Mark on enqueue so a loop or a join never grows the work list. */
static void paths(Walk* w, int start, int dir, int flag, int barred) {
    Visit* v = &w->visits[start];
    if (v->seen & (flag | barred)) return;
    v->seen |= flag;
    v->pending = -1;
    int pending = start;
    while (pending >= 0) {
        v = &w->visits[pending];
        pending = v->pending;
        for (int e = v->edges[dir]; e >= 0; e = w->edges[e].next) {
            int i = w->edges[e].to;
            Visit* other = &w->visits[i];
            if (other->seen & (flag | barred)) continue;
            other->seen |= flag;
            other->pending = pending;
            pending = i;
        }
    }
}

static void clearPaths(Walk* w, int flags) {
    for (int i = 0; i < w->count; i++) w->visits[i].seen &= ~flags;
}

/* A test and a constant are on a common path precisely when one can
 * reach the other. Search the start routine both ways from the write,
 * never turning round at a fork or a join. Union all visits to that
 * write, and count repeated tests of the same saved bit only once. */
enum { NO_MARK = -1, SEVERAL = -2 };
static int markOf(Walk* init, int pc, const uint16_t set[SAVED]) {
    int result = NO_MARK;
    clearPaths(init, ~0);
    for (int dir = BEFORE; dir <= AFTER; dir++)
        for (int i = init->head[pc]; i >= 0; i = init->visits[i].same)
            paths(init, i, dir, 1 << dir, 0);
    for (int i = 0; i < init->count; i++) {
        const Visit* v = &init->visits[i];
        if (!v->seen) continue;
        int var;
        unsigned tested = markMask(init->script->code + v->pc, 0, &var);
        if (!tested) continue;
        unsigned bits = tested & set[var];
        for (int bit = 0; bits; bit++, bits >>= 1) {
            if (!(bits & 1)) continue;
            int mark = 16 * var + bit;
            if (result != NO_MARK && result != mark) return SEVERAL;
            result = mark;
        }
    }
    return result;
}

struct XgFindsScan {
    XgDisc* disc;
    int done;
    XgFind* finds;
    int count, capacity;
    XgFindUncertain* unresolved;
    int uncertain, uncertainCapacity;
};

/* Finish grouping before applying the caller's limit. Even a count-only
 * read needs to notice a box with too many different contents. */
static int addFind(XgFindsScan* scan, const XgFind* find) {
    if (!xgGrow((void**)&scan->finds, &scan->capacity, sizeof(XgFind), scan->count, 32)) return 0;
    scan->finds[scan->count++] = *find;
    return 1;
}

static int unresolved(XgFindsScan* scan, int room, int actor, int pc, int variable) {
    if (scan->disc) {
        if (!xgGrow((void**)&scan->unresolved, &scan->uncertainCapacity, sizeof(XgFindUncertain),
                    scan->uncertain, 16)) return 0;
        scan->unresolved[scan->uncertain] = (XgFindUncertain){room, actor, pc, variable};
    }
    scan->uncertain++;
    return 1;
}

static int chestItem(XgFindsScan* scan, int first, int room, int actor, int mark, int value, int* unsure) {
    for (int i = first; i < scan->count; i++) {
        XgFind* f = &scan->finds[i];
        if (f->variable != mark / 16 || f->bit != mark % 16) continue;
        /* Several writes or reads of a box can lead to the same contents. */
        for (int j = 0; j < f->itemCount; j++) if (f->items[j] == value) return 1;
        if (f->itemCount < 0 || f->itemCount == XG_FIND_ITEMS) {
            f->itemCount = -1;
            *unsure = 1;
        } else f->items[f->itemCount++] = value;
        return 1;
    }
    XgFind f = {.kind = XG_FIND_CHEST, .room = room, .room2 = -1, .actor = actor,
                .variable = mark / 16, .bit = mark % 16, .itemCount = 1, .items = {value}};
    return addFind(scan, &f);
}

static int givesItem(const uint8_t* c) {
    return c[0] == 0x8C && !(c[2] & 0x80);
}

static int readActor(XgFindsScan* scan, int room, int actor, Walk* init, Walk* talk) {
    const XgFieldScript* s = talk->script;
    for (int i = 0; i < talk->count; i++) talk->head[talk->visits[i].pc] = -1;
    talk->count = 0;
    if (!routine(talk, actor, 2, 0)) return 0;
    int commands = talk->count, first = scan->count;
    int give = 0;
    while (give < commands && !givesItem(s->code + talk->visits[give].pc)) give++;
    if (give == commands) return 1;

    /* Other routines the actor starts can set the mark. Only the box's
     * own commands (including calls) supply its items. */
    uint16_t set[SAVED] = {0};
    for (int i = 0; i < talk->count; i++) {
        const uint8_t* c = s->code + talk->visits[i].pc;
        int var;
        unsigned bits = markMask(c, 1, &var);
        if (bits) set[var] |= bits;
        if (c[0] >= 0x07 && c[0] <= 0x09 && c[1] < 0xFD) {
            int target = c[1] == 0xFB ? talk->visits[i].actor : c[1];
            if (target < s->actors && !routine(talk, target, c[2] & 31, 0)) return 0;
        }
    }
    for (int i = give; i < commands; i++) {
        int pc = talk->visits[i].pc;
        const uint8_t* c = s->code + pc;
        if (talk->visits[i].same >= 0 || !givesItem(c)) continue;
        int variable = word(c + 1) / 2, found = 0, unsure = 0;
        for (int j = 0; j < init->count; j++) {
            const Visit* v = &init->visits[j];
            const uint8_t* assign = s->code + v->pc;
            if (v->same >= 0 || assign[0] != 0x35 || !(assign[5] & 0x40) || word(assign + 1) / 2 != variable)
                continue;
            int mark = markOf(init, v->pc, set);
            if (mark < 0) unsure = 1;
            else if (!chestItem(scan, first, room, actor, mark, word(assign + 3), &unsure)) return 0;
            found = 1;
        }
        if ((!found || unsure) && !unresolved(scan, room, actor, pc, variable)) return 0;
    }
    int kept = first;
    for (int i = first; i < scan->count; i++)
        if (scan->finds[i].itemCount > 0) scan->finds[kept++] = scan->finds[i];
    scan->count = kept;
    return 1;
}

/* A gift is identified by its 8C, even when several entries lead to it.
 * Each such entry must supply exactly one proof of the same saved mark. */
typedef struct {
    int visit, value, mark, entries, proofs, position;
} Gift;

/* Start at the original ends. Omitting an instruction cannot make its
 * predecessor an end. */
static void pathsToEnd(Walk* w, int flag, int barred) {
    for (int i = 0; i < w->count; i++)
        if (w->visits[i].edges[AFTER] < 0) paths(w, i, BEFORE, flag, barred);
}

/* A call sets this bit if the called part can finish, but cannot finish
 * without setting it. Each further pass proves at least one more call,
 * so even recursive calls stop without assuming their own effects. */
static void setters(Walk* w, int variable, unsigned mask) {
    clearPaths(w, SETS);
    for (int i = 0; i < w->count; i++) {
        Visit* v = &w->visits[i];
        int var;
        if ((markMask(w->script->code + v->pc, 1, &var) & mask) && var == variable) v->seen |= SETS;
    }
    int changed;
    do {
        changed = 0;
        clearPaths(w, NO_SET_TO_END);
        pathsToEnd(w, NO_SET_TO_END, SETS);
        for (int i = 0; i < w->count; i++) {
            Visit* v = &w->visits[i];
            if (v->callee < 0 || (v->seen & SETS)) continue;
            int called = w->visits[v->callee].seen;
            if ((called & TO_END) && !(called & NO_SET_TO_END)) {
                v->seen |= SETS;
                changed = 1;
            }
        }
    } while (changed);
}

/* Check one tested bit against every entry that can give an item. */
static void checkMark(Walk* w, Gift* gifts, int count, int mark) {
    setters(w, mark / 16, 1u << (mark % 16));
    /* Work back from setters with an item-free way out. Any entry
     * reached without an 8C can set the bit just for talking. */
    clearPaths(w, SET_WITHOUT_ITEM);
    for (int i = 0; i < w->count; i++) {
        int flags = w->visits[i].seen;
        if ((flags & SETS) && (flags & NO_ITEM_TO_END)) paths(w, i, BEFORE, SET_WITHOUT_ITEM, ITEM);
    }
    for (int i = 0; i < w->count; i++) {
        int start = w->visits[i].seen;
        if (!(start & ENTRY) || !(start & TO_GIFT) || (start & SET_WITHOUT_ITEM)) continue;
        clearPaths(w, FROM_START | NO_SET_FROM_START);
        paths(w, i, AFTER, FROM_START, 0);
        paths(w, i, AFTER, NO_SET_FROM_START, SETS);
        for (int j = 0; j < count; j++) {
            Gift* g = &gifts[j];
            int flags = w->visits[g->visit].seen;
            if (!(flags & FROM_START) || !(flags & TO_END)) continue;
            /* Join the two halves at the give. If both can avoid
             * the bit, it need never be set on this way. */
            if ((flags & NO_SET_FROM_START) && (flags & NO_SET_TO_END)) continue;
            if (g->mark == NO_MARK) g->mark = mark;
            else if (g->mark != mark) g->mark = SEVERAL;
            g->proofs++;
        }
    }
}

static void giftMarks(Walk* w, Gift* gifts, int count) {
    uint16_t tested[SAVED] = {0}, set[SAVED] = {0};
    for (int i = 0; i < w->count; i++) {
        const uint8_t* c = w->script->code + w->visits[i].pc;
        int var;
        unsigned bits = markMask(c, 0, &var);
        if (bits) tested[var] |= bits;
        bits = markMask(c, 1, &var);
        if (bits) set[var] |= bits;
        if (c[0] == 0x8C) w->visits[i].seen |= ITEM;
    }
    for (int j = 0; j < count; j++) paths(w, gifts[j].visit, BEFORE, TO_GIFT, 0);
    pathsToEnd(w, TO_END, 0);
    pathsToEnd(w, NO_ITEM_TO_END, ITEM);
    for (int i = 0; i < w->count; i++) {
        if ((w->visits[i].seen & (ENTRY | TO_GIFT)) != (ENTRY | TO_GIFT)) continue;
        clearPaths(w, FROM_START);
        paths(w, i, AFTER, FROM_START, 0);
        for (int j = 0; j < count; j++)
            if (w->visits[gifts[j].visit].seen & FROM_START) gifts[j].entries++;
    }

    for (int var = 0; var < SAVED; var++) {
        unsigned bits = tested[var] & set[var];
        for (int bit = 0; bits; bit++, bits >>= 1)
            if (bits & 1) checkMark(w, gifts, count, 16 * var + bit);
    }
    for (int j = 0; j < count; j++)
        if (gifts[j].proofs != gifts[j].entries) gifts[j].mark = NO_MARK;
}

/* Take the first remaining gives in execution order. None can follow
 * another, so they must agree on one item. Remove those alternatives
 * together, keeping a repeated item at the next step. */
static int giftItems(Walk* w, Gift* gifts, int count, int room, XgFind* out) {
    int mark = gifts[0].mark, left = 0, n = 0;
    XgFind commands[XG_FIND_ITEMS];
    for (int j = 0; j < count; j++) if (gifts[j].mark == mark) left++;
    while (left) {
        if (n == XG_FIND_ITEMS) return 0;
        clearPaths(w, LATER | HAS_NEXT);
        for (int j = 0; left > 1 && j < count; j++) {
            Gift* g = &gifts[j];
            if (g->mark != mark || g->position) continue;
            for (int e = w->visits[g->visit].edges[AFTER]; e >= 0; e = w->edges[e].next)
                paths(w, w->edges[e].to, AFTER, LATER, 0);
        }
        int first = -1;
        for (int j = 0; j < count; j++) {
            Gift* g = &gifts[j];
            if (g->mark != mark || g->position || (w->visits[g->visit].seen & LATER)) continue;
            if (first < 0) first = j;
            else if (gifts[first].value != g->value) return 0;
            if (n) paths(w, g->visit, BEFORE, HAS_NEXT, 0);
            g->position = n + 1;
            left--;
        }
        if (first < 0) return 0; /* a cycle through the remaining gives */
        /* Every alternative for the previous item must be able to
         * continue to this one. A shorter bundle is a different reward. */
        for (int j = 0; n && j < count; j++) {
            const Gift* g = &gifts[j];
            if (g->mark == mark && g->position == n && !(w->visits[g->visit].seen & HAS_NEXT)) return 0;
        }
        const Gift* g = &gifts[first];
        commands[n] = (XgFind){.kind = XG_FIND_GIFT, .room = room, .room2 = -1,
                               .actor = w->visits[g->visit].actor, .variable = mark / 16, .bit = mark % 16,
                               .itemCount = 1, .items = {g->value}};
        n++;
    }
    if (xgFindsMerge(commands, n) != 1) return 0;
    *out = commands[0];
    return 1;
}

static int readGifts(XgFindsScan* scan, int room, Walk* w, Gift* gifts) {
    const XgFieldScript* s = w->script;
    for (int a = 0; a < s->actors; a++)
        for (int slot = 0; slot < 32; slot++)
            if (!routine(w, a, slot, 1)) return 0;
    int count = 0;
    for (int i = 0; i < w->count; i++) {
        const uint8_t* c = s->code + w->visits[i].pc;
        if (c[0] == 0x8C && (c[2] & 0x80))
            gifts[count++] = (Gift){.visit = i, .value = word(c + 1) & 0x7FFF, .mark = NO_MARK};
    }
    giftMarks(w, gifts, count);
    for (int i = 0; i < count; i++) {
        Gift* g = &gifts[i];
        if (g->mark >= 0) {
            if (g->position) continue;
            XgFind f;
            if (giftItems(w, g, count - i, room, &f)) {
                if (!addFind(scan, &f)) return 0;
                continue;
            }
            /* An ambiguous or oversized bundle invalidates all its commands. */
            int mark = g->mark;
            for (int j = i; j < count; j++) if (gifts[j].mark == mark) gifts[j].mark = NO_MARK;
        }
        const Visit* v = &w->visits[g->visit];
        if (!unresolved(scan, room, v->actor, v->pc, -1)) return 0;
    }
    return 1;
}

static int readChests(XgFindsScan* scan, const XgFieldScript* s, const uint8_t* lengths, int room) {
    Walk init = {.script = s, .lengths = lengths}, talk = init;
    size_t bytes = (size_t)s->codeSize * sizeof(int);
    init.head = malloc(bytes);
    talk.head = malloc(bytes);
    int ok = init.head && talk.head;
    if (ok) {
        memset(init.head, -1, bytes);
        memset(talk.head, -1, bytes);
        ok = routine(&init, 0, 0, 1);
        for (int a = 0; ok && a < s->actors; a++) ok = readActor(scan, room, a, &init, &talk);
    }
    free(init.edges);
    free(init.visits);
    free(init.head);
    free(talk.visits);
    free(talk.head);
    return ok;
}

/* Rooms 42 and 720 onwards are test rooms. Room 222 is a shop. */
enum { SKIP_ROOM = 42, SHOP = 222, ROOMS = 719 - 2 };

static int readRoom(XgFindsScan* scan, const XgFieldScript* s, int room) {
    if (room == SKIP_ROOM || room == SHOP || room >= 720) return 1;
    uint8_t* lengths = xgFieldScriptWalk(s);
    if (!lengths) return 0;
    /* Most rooms need no further walk. */
    int chests = 0, count = 0;
    for (int pc = 0; pc < s->codeSize; pc++) {
        if (!lengths[pc] || s->code[pc] != 0x8C) continue;
        if (givesItem(s->code + pc)) chests = 1;
        else count++;
    }
    int ok = !chests || readChests(scan, s, lengths, room);
    if (ok && count) {
        /* One visit per instruction, so at most count immediate gives. */
        Walk w = {.script = s, .lengths = lengths, .gifts = 1};
        Gift* gifts = malloc((size_t)count * sizeof(Gift));
        size_t bytes = (size_t)s->codeSize * sizeof(int);
        w.head = malloc(bytes);
        ok = gifts && w.head;
        if (ok) {
            memset(w.head, -1, bytes);
            ok = readGifts(scan, room, &w, gifts);
        }
        free(gifts);
        free(w.head);
        free(w.visits);
        free(w.edges);
    }
    free(lengths);
    return ok;
}

int xgFindsOfScript(const XgFieldScript* s, int room, XgFind* out, int max, int* uncertain) {
    XgFindsScan scan = {0};
    if (uncertain) *uncertain = 0;
    if (max < 0 || (max && !out)) return -1;
    int ok = readRoom(&scan, s, room);
    int count = scan.count < max ? scan.count : max;
    if (ok && count) memcpy(out, scan.finds, (size_t)count * sizeof(XgFind));
    if (ok && uncertain) *uncertain = scan.uncertain;
    free(scan.finds);
    return ok ? count : -1;
}

int xgFindsMerge(XgFind* finds, int count) {
    int kept = 0;
    for (int i = 0; i < count; i++) {
        const XgFind* f = &finds[i];
        int j = 0;
        if (f->kind == XG_FIND_GIFT) {
            if (f->itemCount < 0 || f->itemCount > XG_FIND_ITEMS) return -1;
            for (; j < kept; j++) {
                XgFind* other = &finds[j];
                if (other->kind != f->kind || other->room != f->room ||
                    other->variable != f->variable || other->bit != f->bit) continue;
                if (f->itemCount > XG_FIND_ITEMS - other->itemCount) return -1;
                for (int k = 0; k < f->itemCount; k++) other->items[other->itemCount++] = f->items[k];
                break;
            }
            if (j < kept) continue;
        } else if (f->kind == XG_FIND_CHEST && f->room2 < 0 && f->itemCount == 1) {
            for (; j < kept; j++) {
                XgFind* other = &finds[j];
                if (other->kind == f->kind && other->room != f->room && other->room2 < 0 &&
                    other->variable == f->variable && other->bit == f->bit && other->itemCount == 1 &&
                    other->items[0] == f->items[0]) {
                    other->room2 = f->room;
                    break;
                }
            }
            if (j < kept) continue;
        }
        finds[kept++] = *f;
    }
    return kept;
}

XgFindsScan* xgFindsBegin(XgDisc* disc1) {
    if (!disc1 || xgDiscNumber(disc1) != 1) return NULL;
    XgFindsScan* scan = calloc(1, sizeof(*scan));
    if (scan) scan->disc = disc1;
    return scan;
}

int xgFindsStep(XgFindsScan* scan, int rooms) {
    if (!scan) return -1;
    while (rooms > 0 && scan->done < ROOMS) {
        int room = scan->done + 1;
        if (room >= SKIP_ROOM) room++;
        if (room >= SHOP) room++;
        XgFieldScript s;
        if (xgFieldScriptRead(scan->disc, room, &s)) {
            int ok = readRoom(scan, &s, room);
            xgFieldScriptFree(&s);
            if (!ok) return -1;
        }
        rooms--;
        if (++scan->done == ROOMS) {
            scan->count = xgFindsMerge(scan->finds, scan->count);
            if (scan->count < 0) return -1;
        }
    }
    return scan->done == ROOMS;
}

double xgFindsProgress(const XgFindsScan* scan) { return (double)scan->done / ROOMS; }
int xgFindsCount(const XgFindsScan* scan) { return scan->count; }
int xgFindsUncertain(const XgFindsScan* scan) { return scan->uncertain; }

const XgFind* xgFindsGet(const XgFindsScan* scan, int i) {
    return i >= 0 && i < scan->count ? &scan->finds[i] : NULL;
}

const XgFindUncertain* xgFindsUncertainGet(const XgFindsScan* scan, int i) {
    return i >= 0 && i < scan->uncertain ? &scan->unresolved[i] : NULL;
}

void xgFindsFree(XgFindsScan* scan) {
    if (!scan) return;
    free(scan->finds);
    free(scan->unresolved);
    free(scan);
}
