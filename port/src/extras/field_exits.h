#ifndef PORT_EXTRAS_FIELD_EXITS_H
#define PORT_EXTRAS_FIELD_EXITS_H

/*
 * A field's exits as they are found, and every zone and actor that leads to
 * one (mapfield.c).
 */

#include <stdlib.h>
#include <string.h>

#include "mapfield.h"

/* The scripts change to field (how 1) or to the world map's place `field`
 * (how 2) from this actor or trigger zone (the other -1). A new place joins
 * the exits; the actor or zone joins the leads, also for a place already
 * known. 1 when recorded, 0 when memory ran out: both lists are then as they
 * were. */
static inline int xgFieldExitAdd(XgFieldInfo* in, int how, int field, int entry, int actor, int trigger) {
    int target = how == 2 ? 0x1000 + field : field;
    int at = 0;
    while (at < in->exits && (in->exit[at].field != target || in->exit[at].entry != entry)) {
        at++;
    }
    /* Room in both lists before either changes. */
    XgFieldLead* lead = realloc(in->lead, (size_t)(in->leads + 1) * sizeof(XgFieldLead));
    if (lead == NULL) {
        return 0;
    }
    in->lead = lead;
    if (at == in->exits) {
        XgFieldExit* grown = realloc(in->exit, (size_t)(in->exits + 1) * sizeof(XgFieldExit));
        if (grown == NULL) {
            return 0;
        }
        in->exit = grown;
        XgFieldExit* x = &in->exit[in->exits++];
        memset(x, 0, sizeof(*x));
        x->actor = actor;
        x->routine = -1;
        x->field = target;
        x->entry = entry;
        x->trigger = trigger;
        x->op = how;
    } else if (in->exit[at].trigger < 0) {
        in->exit[at].trigger = trigger;
    }
    lead[in->leads].actor = actor;
    lead[in->leads].trigger = trigger;
    in->leads++;
    return 1;
}

/* 1 when this actor (trigger -1) or trigger zone (actor -1) leads to an exit. */
static inline int xgFieldLeads(const XgFieldInfo* in, int actor, int trigger) {
    for (int i = 0; i < in->leads; i++) {
        if (in->lead[i].actor == actor && in->lead[i].trigger == trigger) {
            return 1;
        }
    }
    return 0;
}

#endif
