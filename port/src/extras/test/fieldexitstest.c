/* A field's exits and what leads to them (field_exits.h), on made-up finds:
 * each place once in the exits, every zone and actor in the leads. realloc
 * goes through a hook that can fail; a failure leaves both lists as they were. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void* testRealloc(void* p, size_t size);
#define realloc testRealloc
#include "field_exits.h"
#undef realloc

static int checks;
#include "test/check.h"

static int reallocCalls, reallocFailAt = -1; /* the call (counted from 0) that fails, -1 none */

static void* testRealloc(void* p, size_t size) {
    if (reallocCalls++ == reallocFailAt) return NULL;
    return realloc(p, size);
}

typedef struct {
    int how, field, entry, actor, trigger;
} Find;

static const Find finds[] = {
    {1, 5, 2, -1, 0},
    {1, 5, 2, -1, 1}, /* a second zone to the first place */
    {1, 5, 3, -1, 2},
    {1, 5, 2, 4, -1}, /* an actor to it */
    {2, 7, 1, 6, -1}, /* the world map's place 7, not field 7 */
    {1, 7, 1, 7, -1},
};

static int add(XgFieldInfo* in, const Find* f) {
    return xgFieldExitAdd(in, f->how, f->field, f->entry, f->actor, f->trigger);
}

static int checkExit(const XgFieldExit* x, int field, int entry, int actor, int trigger, int op) {
    CHECK(x->field == field && x->entry == entry);
    CHECK(x->actor == actor && x->trigger == trigger);
    CHECK(x->routine == -1 && x->op == op);
    return 0;
}

static int checkFinds(XgFieldInfo* in) {
    CHECK(xgFieldLeads(in, -1, 0) == 0);
    for (int i = 0; i < (int)(sizeof(finds) / sizeof(finds[0])); i++) {
        CHECK(add(in, &finds[i]) == 1);
    }
    CHECK(in->exits == 4);
    if (checkExit(&in->exit[0], 5, 2, -1, 0, 1) || checkExit(&in->exit[1], 5, 3, -1, 2, 1) ||
        checkExit(&in->exit[2], 0x1007, 1, 6, -1, 2) || checkExit(&in->exit[3], 7, 1, 7, -1, 1)) {
        return 1;
    }
    CHECK(xgFieldLeads(in, -1, 0) == 1);
    CHECK(xgFieldLeads(in, -1, 1) == 1);
    CHECK(xgFieldLeads(in, -1, 2) == 1);
    CHECK(xgFieldLeads(in, 4, -1) == 1);
    CHECK(xgFieldLeads(in, 6, -1) == 1);
    CHECK(xgFieldLeads(in, 7, -1) == 1);
    CHECK(xgFieldLeads(in, -1, 3) == 0);
    CHECK(xgFieldLeads(in, 5, -1) == 0);
    return 0;
}

/* The find fails at its realloc `call`: both lists keep their count and contents. */
static int checkFails(XgFieldInfo* in, const Find* f, int call) {
    XgFieldExit exit[4];
    XgFieldLead lead[6];
    CHECK(in->exits == 4 && in->leads == 6);
    memcpy(exit, in->exit, sizeof(exit));
    memcpy(lead, in->lead, sizeof(lead));
    reallocCalls = 0;
    reallocFailAt = call;
    CHECK(add(in, f) == 0);
    reallocFailAt = -1;
    CHECK(reallocCalls == call + 1);
    CHECK(in->exits == 4 && in->leads == 6);
    CHECK(memcmp(exit, in->exit, sizeof(exit)) == 0);
    CHECK(memcmp(lead, in->lead, sizeof(lead)) == 0);
    return 0;
}

static int checkAll(XgFieldInfo* in) {
    /* a zone to the last place, so far an actor's; a zone to a new place */
    static const Find known = {1, 7, 1, -1, 3}, new = {1, 9, 0, -1, 5};
    if (checkFinds(in) || checkFails(in, &known, 0) || checkFails(in, &new, 0) || checkFails(in, &new, 1)) {
        return 1;
    }
    /* The known place takes the zone, and its actor still leads there. */
    CHECK(add(in, &known) == 1);
    CHECK(in->exits == 4 && in->leads == 7);
    if (checkExit(&in->exit[3], 7, 1, 7, 3, 1)) return 1;
    CHECK(xgFieldLeads(in, -1, 3) == 1 && xgFieldLeads(in, 7, -1) == 1);
    CHECK(add(in, &new) == 1);
    CHECK(in->exits == 5 && in->leads == 8);
    return checkExit(&in->exit[4], 9, 0, -1, 5, 1);
}

int main(void) {
    XgFieldInfo in;
    memset(&in, 0, sizeof(in));
    int failed = checkAll(&in);
    free(in.exit);
    free(in.lead);
    if (failed) return 1;
    printf("field exits: %d checks passed\n", checks);
    return 0;
}
