#ifndef PORT_EXTRAS_FIELD_GRAPH_H
#define PORT_EXTRAS_FIELD_GRAPH_H

/* Internal to gallery_refs.c and field_marks.c. The graph borrows the script
 * and the instruction lengths from xgFieldScriptWalk. */
#include "gallery.h"

/* HELD is fall-through and FAILED is the address operand. For a conditional
 * call (0x0A, 0xCC) it is the address that is taken inside the zone. */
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

#define WAY_DEPTH 3 /* routines that run routines, so deep */
int xgFieldGraphBuild(Graph* g, const XgFieldScript* s, const uint8_t* marks);
void xgFieldGraphFree(Graph* g);

#endif
