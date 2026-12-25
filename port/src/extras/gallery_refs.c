/* Reachable field media references, from our field VM handlers. No game execution. */
#include "gallery.h"
#include <stdlib.h>
#include <string.h>
static uint16_t rd16(const uint8_t* p) { return (uint16_t)(p[0] | p[1] << 8); }
/* ---- the field VM's instruction lengths -------------------------------------------------------- */

/* Bytes from the opcode for each primary op, and from the extended opcode
 * (after 0xFE) for each extended one: what its handler adds to the script's
 * place (mCC_scriptPC). 0 for ops whose handler does nothing (never reached
 * in a script), -1 for those that depend on an argument. A handler that can
 * also go past the wait after it when there is nothing to wait for (0x9A,
 * 0xD4, 0xFC, 0xFE 0x18, 0xFE 0xC6) is here with the way that runs the wait.
 * tools/test_field_script_lengths.py holds all of this to the handlers. */
static const int8_t primSize[256] = {
    1,  3,  8,  4,  1,  3,  5,  3,  3,  3,  4,  3,  1,  1,  1,  1,  /* 00 */
    -1, -1, 9,  1,  1,  1,  3,  18, 5,  6,  2,  7,  4,  7,  1,  2,  /* 10 */
    3,  3,  1,  1,  2,  2,  3,  2,  2,  2,  1,  1,  2,  8,  3,  3,  /* 20 */
    3,  5,  5,  1,  5,  6,  3,  3,  6,  6,  6,  6,  3,  3,  6,  6,  /* 30 */
    6,  5,  5,  3,  5,  8,  1,  6,  7,  8,  6,  8,  8,  10, 6,  8,  /* 40 */
    8,  10, 2,  4,  5,  7,  10, -1, 4,  1,  1,  1,  3,  2,  1,  2,  /* 50 */
    1,  8,  2,  8,  1,  8,  2,  4,  4,  3,  3,  3,  3,  8,  8,  2,  /* 60 */
    2,  3,  3,  -1, 3,  3,  1,  1,  4,  1,  1,  4,  4,  4,  4,  3,  /* 70 */
    5,  5,  5,  5,  5,  5,  5,  3,  3,  6,  4,  5,  3,  3,  7,  3,  /* 80 */
    3,  4,  1,  3,  5,  2,  1,  3,  5,  1,  3,  5,  1,  4,  1,  1,  /* 90 */
    7,  3,  2,  8,  4,  3,  3,  1,  5,  2,  2,  1,  4,  7,  7,  4,  /* A0 */
    4,  4,  2,  3,  3,  5,  5,  1,  1,  4,  2,  2,  1,  3,  3,  3,  /* B0 */
    3,  3,  3,  1,  2,  2,  1,  3,  3,  4,  8,  4,  4,  1,  1,  5,  /* C0 */
    11, 0,  4,  4,  5,  3,  3,  3,  3,  3,  17, 5,  5,  6,  6,  6,  /* D0 */
    7,  14, 5,  5,  0,  17, 9,  7,  7,  7,  6,  20, 15, 8,  3,  3,  /* E0 */
    7,  11, 9,  7,  2,  4,  2,  5,  4,  2,  5,  5,  5,  1,  0,  1,  /* F0 */
};
static const int8_t extSize[256] = {
    0,  1,  4,  3,  3,  6,  6,  2,  7,  3,  3,  3,  13, 3,  5,  6,  /* 00 */
    5,  6,  3,  5,  5,  5,  1,  3,  2,  2,  1,  5,  8,  8,  2,  1,  /* 10 */
    2,  3,  3,  20, 1,  2,  15, -1, 3,  3,  3,  3,  3,  3,  3,  3,  /* 20 */
    5,  5,  5,  5,  6,  6,  6,  6,  5,  3,  3,  3,  5,  10, 10, 7,  /* 30 */
    7,  3,  3,  1,  1,  2,  2,  3,  8,  1,  3,  1,  2,  2,  1,  1,  /* 40 */
    1,  1,  1,  1,  1,  1,  3,  1,  3,  3,  3,  3,  -1, 7,  3,  8,  /* 50 */
    9,  1,  5,  5,  3,  5,  9,  19, 6,  5,  3,  5,  1,  1,  4,  8,  /* 60 */
    3,  3,  10, 12, 3,  4,  16, -1, 0,  0,  0,  0,  0,  0,  0,  1,  /* 70 */
    15, 8,  25, 3,  9,  3,  2,  1,  18, 11, 3,  3,  7,  3,  5,  8,  /* 80 */
    9,  14, 14, 11, 10, 14, 1,  2,  3,  2,  9,  3,  3,  3,  9,  4,  /* 90 */
    12, 5,  1,  2,  1,  7,  5,  9,  7,  7,  2,  4,  4,  4,  7,  18, /* A0 */
    -1, 1,  4,  4,  4,  1,  2,  3,  4,  9,  10, 3,  4,  7,  1,  13, /* B0 */
    3,  7,  9,  1,  2,  5,  3,  5,  18, 18, -1, 1,  1,  3,  3,  5,  /* C0 */
    5,  1,  3,  17, -1, 5,  5,  6,  2,  2,  1,  3,  5,  -1, 5,  3,  /* D0 */
    2,  5,  1,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  /* E0 */
    0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  /* F0 */
};

/* Ops with a script address argument (where a branch, jump or call goes), as
 * the byte offset of the address from the opcode (extended: from 0xFE). */
int xgFieldJumpOffset(int op, int ext) {
    if (!ext) {
        switch (op) {
        case 0x01: /* JUMP */
        case 0x05: /* CALL */
        case 0x06: /* a call with a 2-byte argument */
            return 1;
        case 0x02: /* JUMP_IF */
            return 6;
        case 0x0A: /* CALL_IF_IN_TRIGGER: a call when the player is in a zone */
        case 0x8A: /* a character on the screen */
        case 0x91: /* IF_CHARACTER_IN_PARTY */
        case 0xB9: /* IF_CHARACTER_IN_AVAILABLE_PARTY */
        case 0xC9: /* IF_PLAYER_IN_TRIGGER2: 0xCB without its height test */
        case 0xCB: /* IF_PLAYER_IN_TRIGGER */
        case 0xCC: /* 0x0A with a height test */
            return 2;
        case 0x31: /* jumpIfMask */
        case 0x32:
        case 0x84: /* IF_GAMEPROGRESS_LESS, _GREATER, _EQUAL */
        case 0x85:
        case 0x86:
        case 0x8B: /* an item in the inventory */
        case 0xE2: /* jumpIfEqual */
        case 0xE3:
        case 0xFB: /* a variable's bit */
            return 3;
        case 0x89: /* a character closer than a distance */
            return 4;
        case 0x8E: /* enough gold */
            return 5;
        default:
            return 0;
        }
    }
    switch (op) {
    case 0x02: /* IF_CHARACTER_IN_VIEW */
        return 1 + 2;
    case 0x30: /* jumpIfMask2 */
    case 0x31:
    case 0x32:
    case 0x33:
        return 1 + 3;
    case 0x05: /* a character on a walkmesh */
    case 0x06: /* the floor material under a character */
    case 0x34: /* jumpIfMask3 */
    case 0x35:
    case 0x36:
    case 0x37:
        return 1 + 4;
    default:
        return 0;
    }
}

/* Ops after which the next byte is not reached by falling through: STOP,
 * JUMP, RETURN, the two that end the running routine (0x04) or all of the
 * actor's (0x92) and the two the script stays at (0x0C, 0x5B). */
int xgFieldEndsFlow(int op) {
    return op == 0x00 || op == 0x01 || op == 0x04 || op == 0x0C || op == 0x0D || op == 0x5B || op == 0x92;
}

/* The length of the instruction at pc (0: not an instruction). */
int xgFieldOpLength(const uint8_t* c, int size, int pc) {
    if (!c || pc < 0 || size <= 0 || size > 8 * 1024 * 1024 || pc >= size) return 0;
    if (pc + 2 > size) {
        return pc < size && c[pc] != 0xFE && primSize[c[pc]] == 1 ? 1 : 0;
    }
    int op = c[pc], b = c[pc + 1];
    if (op == 0xFE) {
        int e = b, arg = pc + 2 < size ? c[pc + 2] : 0;
        int n = extSize[e];
        if (n == -1) {
            switch (e) {
            case 0x27: /* screen distortion fade: 0 has a value */
                n = arg == 0 ? 4 : arg <= 3 ? 2 : 0;
                break;
            case 0x5C: /* LOAD_NEW_MECHA: 2 has a value */
                n = arg <= 1 ? 2 : arg == 2 ? 4 : 0;
                break;
            case 0x77: /* an event picture: 1 has its place */
                n = arg == 1 ? 11 : 2;
                break;
            case 0xB0: /* a sample bank: 1 waits for it */
                n = arg == 1 ? 2 : 6;
                break;
            case 0xCA: /* a loaded Gear: 0 hides it, 1 frees it */
                n = arg <= 1 ? 2 : 0;
                break;
            case 0xD4: /* script markers: 1 and 3 have four values */
                n = arg == 0 || arg == 2 ? 2 : arg == 1 || arg == 3 ? 10 : 0;
                break;
            case 0xDD: /* palette fades: 0 and 1 have two values */
                n = arg <= 1 ? 6 : arg <= 3 ? 2 : 0;
                break;
            default:
                n = 0;
                break;
            }
        }
        return n > 0 && pc + 1 + n <= size ? 1 + n : 0;
    }
    int n = primSize[op];
    if (n == -1) {
        switch (op) {
        case 0x10: /* a walk: its set-up, then the step that repeats */
            n = b == 0 ? 9 : 2;
            break;
        case 0x11: /* the same with a step count */
            n = b == 0 ? 9 : 4;
            break;
        case 0x57: /* a jump: modes 0-2 set it up, 3 steps it */
            n = (b & 3) == 3 ? 2 : 11;
            break;
        case 0x73: /* a particle effect: 1 has three values */
            n = b == 0 ? 2 : b == 1 ? 8 : 0;
            break;
        default:
            n = 0;
            break;
        }
    }
    return n > 0 && pc + n <= size ? n : 0;
}

/* Every instruction reachable from the routine table: marks[pc] = its length.
 * A script that starts with 0xFF starts with its arrival table, 7-byte records
 * of where the party comes in (setupActorToFieldEntryID). That is no code, and
 * an entry point of 0 there is a routine the actor does not have. */
uint8_t* xgFieldScriptWalk(const XgFieldScript* s) {
    if (!s || !s->code || !s->routines || s->codeSize <= 0 || s->codeSize > 8 * 1024 * 1024 ||
        s->actors <= 0 || s->actors > 256) return NULL;
    int size = s->codeSize;
    uint8_t* marks = calloc((size_t)size + 1, 1);
    int* todo = malloc(sizeof(int) * (size_t)(s->actors * 32 + size + 1));
    uint8_t* queued = calloc((size_t)size, 1);
    int count = 0;
    if (marks == NULL || todo == NULL || queued == NULL) {
        free(marks);
        free(todo);
        free(queued);
        return NULL;
    }
    int arrivals = s->code[0] == 0xFF;
    for (int a = 0; a < s->actors; a++) {
        for (int k = 0; k < 32; k++) {
            int e = s->routines[a][k];
            if (e < size && !queued[e] && !(arrivals && e == 0)) {
                queued[e] = 1;
                todo[count++] = e;
            }
        }
    }
    while (count > 0) {
        int pc = todo[--count];
        while (pc >= 0 && pc < size && marks[pc] == 0) {
            int n = xgFieldOpLength(s->code, size, pc);
            if (n == 0) {
                break;
            }
            marks[pc] = (uint8_t)n;
            int ext = s->code[pc] == 0xFE;
            int op = ext ? s->code[pc + 1] : s->code[pc];
            int at = xgFieldJumpOffset(op, ext);
            if (at != 0 && pc + at + 2 <= size) {
                int t = rd16(s->code + pc + at);
                if (t < size && marks[t] == 0 && !queued[t]) {
                    queued[t] = 1;
                    todo[count++] = t;
                }
            }
            if (!ext && op == 0xA6) {
                /* A computed jump into the table of JUMPs that follows it. An entry reached before has its target
                 * queued, but the table goes on after it. */
                for (int q = pc + 3; q + 3 <= size && s->code[q] == 0x01; q += 3) {
                    if (marks[q] != 0) continue;
                    marks[q] = 3;
                    int t = rd16(s->code + q + 1);
                    if (t < size && marks[t] == 0 && !queued[t]) {
                        queued[t] = 1;
                        todo[count++] = t;
                    }
                }
            }
            if (!ext && xgFieldEndsFlow(op)) {
                break;
            }
            pc += n;
        }
    }
    free(todo);
    free(queued);
    return marks;
}


static int immediate(const uint8_t* p) {
    int v = rd16(p); return v & 0x8000 ? v & 0x7fff : -1;
}

/* ---- the way to a command ----------------------------------------------------------------------- */

/* From an instruction to one that can follow it: without a test, as a test held (the script goes on) or failed (it
 * jumps), or as a computed jump's pick. */
enum { STEP_PLAIN, STEP_HELD, STEP_FAILED, STEP_PICK };
typedef struct {
    int from, to, kind;
    int next; /* the next step to the same instruction, -1 */
} Step;
typedef struct {
    const XgFieldScript* s;
    const uint8_t* marks;
    Step* steps;
    int stepCount, stepCap;
    int* into;  /* per instruction: a step that leads to it, -1 */
    int* queue; /* two lists of stepCap + 1 */
    int* runs;  /* the commands that run an actor's routine */
    int runCount;
} Graph;

static void addStep(Graph* g, int from, int to, int kind) {
    if (to < 0 || to >= g->s->codeSize || g->marks[to] == 0 || g->stepCount >= g->stepCap) return;
    g->steps[g->stepCount] = (Step){from, to, kind, g->into[to]};
    g->into[to] = g->stepCount++;
}

static void graphFree(Graph* g) {
    free(g->steps);
    free(g->into);
    free(g->queue);
    free(g->runs);
}

static int graphBuild(Graph* g, const XgFieldScript* s, const uint8_t* marks) {
    int size = s->codeSize;
    /* At most two steps an instruction, and one to each entry of a computed jump's table. */
    *g = (Graph){.s = s, .marks = marks, .stepCap = 3 * size + 1};
    g->steps = malloc(sizeof(Step) * (size_t)g->stepCap);
    g->into = malloc(sizeof(int) * (size_t)size);
    g->queue = malloc(sizeof(int) * 2 * (size_t)(g->stepCap + 1));
    g->runs = malloc(sizeof(int) * (size_t)size);
    if (g->steps == NULL || g->into == NULL || g->queue == NULL || g->runs == NULL) {
        graphFree(g);
        return 0;
    }
    for (int i = 0; i < size; i++) g->into[i] = -1;
    for (int pc = 0; pc < size; pc++) {
        int n = marks[pc];
        if (n == 0) continue;
        const uint8_t* c = s->code + pc;
        int ext = c[0] == 0xFE, op = ext ? c[1] : c[0], at = xgFieldJumpOffset(op, ext);
        if (!ext && op >= 0x07 && op <= 0x09) g->runs[g->runCount++] = pc;
        if (!ext && op == 0x01) {
            addStep(g, pc, rd16(c + 1), STEP_PLAIN);
        } else if (!ext && op == 0xA6) {
            for (int q = pc + n; q < size && marks[q] == 3 && s->code[q] == 0x01; q += 3) addStep(g, pc, q, STEP_PICK);
        } else if (at != 0) {
            int call = !ext && (op == 0x05 || op == 0x06);
            addStep(g, pc, rd16(c + at), call ? STEP_PLAIN : STEP_FAILED);
            addStep(g, pc, pc + n, call ? STEP_PLAIN : STEP_HELD);
        } else if (ext || !xgFieldEndsFlow(op)) {
            addStep(g, pc, pc + n, STEP_PLAIN);
        }
    }
    return 1;
}

/* For every instruction the fewest tests that matter on a way from it to goal (-1: no way), and the step to go on
 * with. A test both sides of which lead to goal with as many tests more does not matter: its step is kept as
 * ANY - step, below 0. */
#define ANY (-2)
static void waysTo(const Graph* g, int goal, int* tests, int* via) {
    for (int i = 0; i < g->s->codeSize; i++) tests[i] = via[i] = -1;
    int *now = g->queue, *later = g->queue + g->stepCap + 1, n = 0, m = 0;
    now[n++] = goal;
    tests[goal] = 0;
    for (int d = 0; n > 0; d++) {
        while (n > 0) {
            int at = now[--n];
            if (tests[at] != d) continue; /* reached with fewer since */
            for (int e = g->into[at]; e >= 0; e = g->steps[e].next) {
                int from = g->steps[e].from, kind = g->steps[e].kind;
                int either = (kind == STEP_HELD || kind == STEP_FAILED) && tests[from] == d + 1 && via[from] >= 0 &&
                             g->steps[via[from]].to != at;
                int cost = d + (kind != STEP_PLAIN && !either);
                if (tests[from] >= 0 && tests[from] <= cost) continue;
                tests[from] = cost;
                via[from] = either ? ANY - e : e;
                if (cost == d) now[n++] = from;
                else later[m++] = from;
            }
        }
        int* swap = now;
        now = later;
        later = swap;
        n = m;
        m = 0;
    }
}

enum { EQUAL, OTHER, ABOVE, BELOW, NOT_BELOW, NOT_ABOVE }; /* JUMP_IF's comparisons 0-5; 7 is OTHER again */

/* One test on the way. */
static void hold(XgFieldWay* w, const uint8_t* c, int held) {
    static const int opposite[6] = {OTHER, EQUAL, NOT_ABOVE, NOT_BELOW, BELOW, ABOVE};
    int compare, value;
    XgFieldHeld* h;
    if (c[0] == 0x02 && (c[5] & 0xF0) == 0x40 && (rd16(c + 1) == 2 || rd16(c + 1) == 0)) { /* a variable and a number */
        h = rd16(c + 1) == 2 ? &w->entrance : &w->progress;
        compare = (c[5] & 15) == 7 ? OTHER : c[5] & 15;
        value = (int16_t)rd16(c + 3);
    } else if (c[0] >= 0x84 && c[0] <= 0x86) { /* IF_GAMEPROGRESS_LESS, _GREATER, _EQUAL */
        h = &w->progress;
        compare = c[0] == 0x84 ? BELOW : c[0] == 0x85 ? ABOVE : EQUAL;
        value = immediate(c + 1);
    } else {
        return;
    }
    if (value < 0 || compare > NOT_ABOVE) return;
    h->tested = 1;
    switch (held ? compare : opposite[compare]) {
    case EQUAL: h->value = value; break;
    case OTHER: if (value < 64) h->barred |= 1ull << value; break;
    case ABOVE: if (h->low <= value) h->low = value + 1; break;
    case BELOW: if (h->high >= value) h->high = value - 1; break;
    case NOT_BELOW: if (h->low < value) h->low = value; break;
    case NOT_ABOVE: if (h->high > value) h->high = value; break;
    }
}

#define WAY_DEPTH 3 /* routines that run routines, so deep */
#define WAY_RUNS 8  /* and so many commands looked at that run one */
static const XgFieldHeld free_ = {0, -1, 0, 0x7FFF, 0};

/* The way to w->pc with fewer than `under` tests: how many it meets and what they ask, or -1. */
static int wayTo(const Graph* g, XgFieldWay* w, int depth, int under) {
    const XgFieldScript* s = g->s;
    int size = s->codeSize, goal = w->pc, best = under, start = -1;
    int* tests = malloc(sizeof(int) * 2 * (size_t)size);
    if (tests == NULL) return -1;
    int* via = tests + size;
    waysTo(g, goal, tests, via);
    XgFieldWay before = {goal, free_, free_};
    for (int a = 0; a < s->actors; a++) {
        for (int k = 0; k < 4; k++) { /* an actor's start, loop, talk and touch: the engine runs them */
            int r = s->routines[a][k];
            if (r < size && tests[r] >= 0 && tests[r] < best) {
                best = tests[r];
                start = r;
            }
        }
    }
    for (int i = 0, tried = 0; i < g->runCount && depth < WAY_DEPTH && tried < WAY_RUNS; i++) {
        const uint8_t* c = s->code + g->runs[i];
        int a = c[1], k = c[2] & 31, r = a < s->actors ? s->routines[a][k] : size;
        if (k < 4 || r >= size || tests[r] < 0 || tests[r] >= best) continue;
        XgFieldWay run = {g->runs[i], free_, free_};
        int more = wayTo(g, &run, depth + 1, best - tests[r]);
        tried++;
        if (more >= 0) {
            best = more + tests[r];
            start = r;
            before = run;
        }
    }
    if (start >= 0) {
        w->entrance = before.entrance;
        w->progress = before.progress;
        for (int pc = start; pc != goal;) {
            int asked = via[pc] >= 0;
            const Step* e = &g->steps[asked ? via[pc] : ANY - via[pc]];
            if (asked && (e->kind == STEP_HELD || e->kind == STEP_FAILED)) hold(w, s->code + pc, e->kind == STEP_HELD);
            pc = e->to;
        }
    }
    free(tests);
    return start >= 0 ? best : -1;
}

void xgFieldWays(const XgFieldScript* s, const uint8_t* marks, XgFieldWay* ways, int count) {
    Graph g;
    int built = s != NULL && marks != NULL && count > 0 && graphBuild(&g, s, marks);
    for (int i = 0; i < count; i++) {
        XgFieldWay* w = &ways[i];
        w->entrance = w->progress = free_;
        if (built && w->pc >= 0 && w->pc < s->codeSize && marks[w->pc] != 0) wayTo(&g, w, 0, 0x7FFFFFFF);
    }
    if (built) graphFree(&g);
}

static int passes(const XgFieldHeld* h, int v) {
    return v >= h->low && v <= h->high && (v > 63 || !(h->barred >> v & 1));
}

int xgFieldHeldValue(const XgFieldHeld* h, int guess) {
    if (h->value >= 0) return h->value;
    int from = guess < h->low ? h->low : guess > h->high ? h->high : guess;
    for (int v = from; v >= h->low && v >= 0; v--) {
        if (passes(h, v)) return v;
    }
    for (int v = from + 1; v <= h->high; v++) {
        if (passes(h, v)) return v;
    }
    return guess; /* the tests let nothing in: the script has changed the value between two of them */
}

int xgFieldMediaDecode(const XgFieldScript* fs, int field, XgFieldMedia** out) {
    *out = NULL;
    uint8_t* marks = xgFieldScriptWalk(fs);
    if (!marks) return -1;
    int count = 0;
    for (int pc = 0; pc < fs->codeSize; ++pc) {
        const uint8_t* c = fs->code + pc;
        if (marks[pc] < 3 || c[0] != 0xfe) continue;
        int op = c[1];
        if (op != 0xa0 && op != 0x60 && op != 0x67 && !(op == 0x77 && c[2] == 0)) continue;
        XgFieldMedia r = {.field = field, .pc = pc, .op = op, .picture = -1};
        if (op == 0x77) {
            r.kind = XG_MEDIA_PICTURE;
            /* Mode 0 reads its number/flag from the following mode-1 upload.
             * Check that entire instruction, not arbitrary look-ahead bytes. */
            if (pc + 15 > fs->codeSize || marks[pc + 3] != 12 || c[3] != 0xfe || c[4] != 0x77 || c[5] != 1)
                r.problem = XG_MEDIA_INVALID;
            else if (!(c[14] & 0x80)) r.problem = XG_MEDIA_DYNAMIC;
            else { r.picture = (int16_t)rd16(c + 6); if (r.picture < 0 || r.picture > 255) r.problem = XG_MEDIA_INVALID; }
        } else {
            r.kind = XG_MEDIA_MOVIE;
            const uint8_t* a = c + 1;
            if (op == 0xa0) {
                r.stream = rd16(a + 1); r.offset = rd16(a + 3); r.first = rd16(a + 5);
                r.last = rd16(a + 7); r.mode = rd16(a + 9);
                if ((a[11] & 0xf8) != 0xf8) r.problem = XG_MEDIA_DYNAMIC;
            } else {
                r.stream = immediate(a + 1); r.offset = immediate(a + 3);
                r.first = op == 0x60 ? 1 : immediate(a + 5);
                r.last = immediate(a + (op == 0x60 ? 5 : 7)); r.mode = immediate(a + (op == 0x60 ? 7 : 9));
                for (int k = 1; k < marks[pc] - 2; k += 2) if (immediate(a + k) < 0) r.problem = XG_MEDIA_DYNAMIC;
            }
            if (!r.problem && (r.first < 1 || r.last < r.first)) r.problem = XG_MEDIA_INVALID;
        }
        XgFieldMedia* next = realloc(*out, sizeof(**out) * (size_t)(count + 1));
        if (!next) { free(*out); *out = NULL; free(marks); return -1; }
        *out = next; next[count++] = r;
    }
    free(marks); return count;
}
