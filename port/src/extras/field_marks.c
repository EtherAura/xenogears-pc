/* Ways out and save points from a room's field script. */
#include "field_marks.h"
#include "field_exits.h"
#include "field_graph.h"

#include <stdio.h>
#include <stdlib.h>

/* Only called on whole instructions marked by xgFieldScriptWalk. */
enum { CONTINUE_WAY, SCENE, EXIT, SAVE };
static int endOfWay(const uint8_t* c) {
    switch (c[0]) {
    case 0x12: case 0x47: case 0x56: case 0x98:
        return EXIT;
    case 0x15: case 0xD2: case 0xD4: case 0xF5:
        return SCENE;
    case 0xFE:
        if (c[1] == 0xCF) return EXIT;
        if (c[1] == 0x54) return SCENE;
        if (c[1] == 0x99 && c[2] == 0) return SAVE; /* OP_SET_MENU_OPEN_ARG */
        break;
    }
    return CONTINUE_WAY;
}

/* IF_GAMEPROGRESS_* falls through on success. getImmediateOrVariableUnsigned
 * reads a variable when bit 15 is clear, so either outcome is possible. */
static int allows(const uint8_t* c, int kind, int progress) {
    if (c[0] < 0x84 || c[0] > 0x86 || !(c[2] & 0x80)) return 1;
    int value = c[1] | (c[2] & 0x7F) << 8;
    int held = c[0] == 0x84 ? progress < value : c[0] == 0x85 ? progress > value : progress == value;
    return held == (kind == STEP_HELD);
}

/* readCharacter resolves self and the three party slots at run time. */
static int dynamicActor(int a) {
    return a == 0xFB || a >= 0xFD;
}

/* Work back from all ends of one kind. Finish all the ordinary steps at
 * one depth before taking a RUN to the next. This visits each instruction
 * once, at its least depth, even on mutually recursive runs.
 * depth[pc] is one plus that depth, zero for unseen. */
static void spreadBack(const Graph* g, int progress, uint8_t* depth) {
    const XgFieldScript* s = g->s;
    int n = 0;
    for (int pc = 0; pc < s->codeSize; pc++) {
        if (depth[pc]) g->queue[n++] = pc;
    }
    for (int d = 1; n; d++) {
        while (n) {
            int pc = g->queue[--n];
            for (int i = g->into[pc]; i >= 0; i = g->steps[i].next) {
                const Step* e = &g->steps[i];
                const uint8_t* c = s->code + e->from;
                if (depth[e->from] || !allows(c, e->kind, progress) || endOfWay(c) != CONTINUE_WAY) continue;
                depth[e->from] = d;
                g->queue[n++] = e->from;
            }
        }
        if (d > WAY_DEPTH) break;
        for (int i = 0; i < g->runCount; i++) {
            int pc = g->runs[i];
            const uint8_t* c = s->code + pc;
            int a = c[1];
            if (a >= s->actors || dynamicActor(a)) continue;
            int r = s->routines[a][c[2] & 31];
            if (r >= s->codeSize || !g->marks[r]) continue;
            if (depth[r] == d && !depth[pc]) {
                depth[pc] = d + 1;
                g->queue[n++] = pc;
            }
        }
    }
}

/* Mark on enqueue so loops and recursive runs visit each instruction once. */
static void reach(const Graph* g, uint8_t* open, int* n, int pc) {
    if (pc >= g->s->codeSize || !g->marks[pc] || open[pc]) return;
    open[pc] = 1;
    g->queue[(*n)++] = pc;
}

/* Before a zone test only story progress can rule out a step. Scenes,
 * ends and the three-run limit apply once the way has begun. */
static void reachZones(Graph* g, int progress, uint8_t* open) {
    const XgFieldScript* s = g->s;
    /* Last pass. Relink the same steps by source instead of destination. */
    int* head = g->into;
    for (int pc = 0; pc < s->codeSize; pc++) head[pc] = -1;
    for (int i = 0; i < g->stepCount; i++) {
        Step* e = &g->steps[i];
        e->next = head[e->from];
        head[e->from] = i;
    }
    int n = 0;
    for (int a = 0; a < s->actors; a++) {
        for (int k = 0; k < 4; k++) /* start, loop, talk, touch */
            reach(g, open, &n, s->routines[a][k]);
    }
    uint8_t expanded[32] = {0};
    while (n) {
        int pc = g->queue[--n];
        const uint8_t* c = s->code + pc;
        for (int i = head[pc]; i >= 0; i = g->steps[i].next) {
            const Step* e = &g->steps[i];
            if (allows(c, e->kind, progress)) reach(g, open, &n, e->to);
        }
        if (c[0] < 0x07 || c[0] > 0x09) continue;
        int a = c[1], k = c[2] & 31;
        if (dynamicActor(a)) {
            /* Any actor may supply this slot. Scan it only once per room. */
            if (expanded[k]) continue;
            expanded[k] = 1;
            for (int i = 0; i < s->actors; i++) reach(g, open, &n, s->routines[i][k]);
        } else if (a < s->actors) {
            reach(g, open, &n, s->routines[a][k]);
        }
    }
}

int xgFieldMarks(const XgFieldScript* s, int progress, XgFieldMark* out, int max) {
    if (max <= 0) return 0;
    if (!out) return -1;
    uint8_t* marks = xgFieldScriptWalk(s);
    if (!marks) return -1;
    Graph g;
    int size = s->codeSize;
    uint8_t* exits = calloc((size_t)size, 3);
    if (!exits || !xgFieldGraphBuild(&g, s, marks)) {
        free(exits);
        free(marks);
        return -1;
    }
    uint8_t *saves = exits + size, *open = saves + size;
    for (int pc = 0; pc < size; pc++) {
        if (!marks[pc]) continue;
        int end = endOfWay(s->code + pc);
        exits[pc] = end == EXIT;
        saves[pc] = end == SAVE;
    }
    spreadBack(&g, progress, exits);
    spreadBack(&g, progress, saves);
    reachZones(&g, progress, open);

    /* The zone's inside edge must join a reachable test to a way of
     * the right kind. Several tests may name the same zone. */
    int count = 0;
    for (int kind = XG_FIELD_MARK_EXIT; kind <= XG_FIELD_MARK_SAVE; kind++) {
        const uint8_t* way = kind == XG_FIELD_MARK_EXIT ? exits : saves;
        uint8_t zones[256] = {0};
        for (int i = 0; i < g.stepCount; i++) {
            const Step* e = &g.steps[i];
            if (!open[e->from] || !way[e->to]) continue;
            const uint8_t* c = s->code + e->from;
            if (((c[0] == 0x0A || c[0] == 0xCC) && e->kind == STEP_FAILED) ||
                ((c[0] == 0xC9 || c[0] == 0xCB) && e->kind == STEP_HELD)) {
                zones[c[1]] = 1;
            }
        }
        for (int t = 0; t < 256 && count < max; t++) {
            if (zones[t]) out[count++] = (XgFieldMark){kind, {-1, t}};
        }
        for (int a = 0; a < s->actors && count < max; a++) {
            int r = s->routines[a][3];
            if (r < size && way[r]) out[count++] = (XgFieldMark){kind, {a, -1}};
        }
    }
    xgFieldGraphFree(&g);
    free(exits);
    free(marks);
    return count;
}

static int scriptExit(const XgFieldMark* marks, int count, XgFieldLead at) {
    for (int i = 0; i < count; i++) {
        if (marks[i].kind == XG_FIELD_MARK_EXIT && marks[i].at.actor == at.actor && marks[i].at.trigger == at.trigger)
            return 1;
    }
    return 0;
}

static int location(char* out, size_t size, XgFieldLead at, int first) {
    return snprintf(out, size, "%s%s%d", first ? "" : ", ", at.actor < 0 ? "" : "actor ",
                    at.actor < 0 ? at.trigger : at.actor);
}

char* xgFieldCompareMarks(const XgFieldMark* marks, int count, const XgFieldInfo* run) {
    if (!run || count < 0 || (count && !marks) || run->leads < 0 || (run->leads && !run->lead)) return NULL;
    /* Room for the fixed text and six counts, plus at most ", actor " and
     * a decimal int for every location on either list. */
    size_t places = (size_t)count + run->leads;
    if (places > (SIZE_MAX - 192) / 20) return NULL;
    size_t size = 192 + 20 * places;
    char* line = malloc(size);
    if (!line) return NULL;
    int exits = 0, both = 0, saves = 0;
    for (int i = 0; i < count; i++) {
        if (marks[i].kind == XG_FIELD_MARK_SAVE) {
            saves++;
        } else {
            exits++;
            both += xgFieldLeads(run, marks[i].at.actor, marks[i].at.trigger);
        }
    }
    size_t n = snprintf(line, size, "marks: %d of %d exits, both %d, only the scripts %d (",
                        exits, run->leads, both, exits - both);
    int listed = 0;
    for (int i = 0; i < count; i++) {
        XgFieldLead at = marks[i].at;
        if (marks[i].kind == XG_FIELD_MARK_EXIT && !xgFieldLeads(run, at.actor, at.trigger))
            n += location(line + n, size - n, at, listed++ == 0);
    }
    n += snprintf(line + n, size - n, "), only the run %d (", run->leads - both);
    listed = 0;
    for (int i = 0; i < run->leads; i++) {
        XgFieldLead at = run->lead[i];
        if (!scriptExit(marks, count, at)) n += location(line + n, size - n, at, listed++ == 0);
    }
    snprintf(line + n, size - n, "), save points %d", saves);
    return line;
}
