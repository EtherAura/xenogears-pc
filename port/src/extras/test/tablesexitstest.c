/* The ways between fields and the names they carry (tables.c scanExits,
 * loadFields), on made-up scripts; the file is included here with the disc and
 * its script reader stubbed. A change of field written inside another
 * instruction, or past the script's end, is no way. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../tables.c"

static int checks, failures;
#include "test/check.h"

/* The fields' scripts, one actor's start each; a field not here has an empty one. */
#define LAST_FIELD 90
typedef struct {
    int field, size;
    uint8_t code[64];
} Script;
static const Script scripts[] = {
    /* every change-field op, one to a field a variable picks, one in the numbers of a JUMP_IF, one after the STOP */
    {1, 60, {0x98, 2, 0x80, 0, 0x80,                             /* 0: field 2 */
             0x12, 5, 0x80, 0, 0x80, 0, 0, 0, 0,                 /* 5: field 5 */
             0x47, 0, 6, 0x80, 0, 0x80,                          /* 14: field 6 */
             0xFE, 0xCF, 7, 0x80, 0, 0x80,                       /* 20: field 7 */
             0xFE, 0x84, 1, 2, 3, 4, 8, 0x80, 0, 0x80,           /* 26: field 8 */
             0x98, 9, 0, 0, 0x80,                                /* 36: a variable's field */
             0x02, 0x98, 3, 0x80, 0, 0x80, 49, 0,                /* 41: field 3 inside the test */
             0x00,                                               /* 49: STOP */
             0x98, 4, 0x80, 0, 0x80, 0x00}},                     /* 50: never reached */
    {2, 6, {0x98, 10, 0x80, 0, 0x80, 0x00}},
    {10, 6, {0x98, 11, 0x80, 0, 0x80, 0x00}},
    {11, 6, {0x98, 12, 0x80, 0, 0x80, 0x00}},
    {13, 6, {0x98, 80, 0x80, 1, 0x80, 0x00}},                    /* the two ways only a scene takes */
    {15, 11, {0x98, 16, 0x80, 0, 0x80, 0x98, 2, 0x80, 8, 0x80, 0x00}},
};

static const Script* scriptOf(int field) {
    for (size_t i = 0; i < sizeof scripts / sizeof scripts[0]; i++) {
        if (scripts[i].field == field) return &scripts[i];
    }
    return NULL;
}

/* ---- the file's callees -------------------------------------------------------------------- */

static char testDisc; /* the handle: its address */

int xgFieldScriptRead(XgDisc* disc, int field, XgFieldScript* out) {
    memset(out, 0, sizeof *out);
    if (disc != (XgDisc*)&testDisc || field < 0 || field > LAST_FIELD) return 0;
    const Script* s = scriptOf(field);
    out->actors = 1;
    out->codeSize = s != NULL ? s->size : 1;
    out->code = calloc(1, (size_t)out->codeSize + 16);
    out->routines = calloc(1, sizeof *out->routines);
    if (s != NULL && out->code != NULL) memcpy(out->code, s->code, (size_t)s->size);
    return 1;
}
void xgFieldScriptFree(XgFieldScript* s) {
    free(s->code);
    free(s->routines);
    memset(s, 0, sizeof *s);
}
const char* cdSwapPath(int which) {
    return which == 0 ? "disc1" : NULL;
}
XgDisc* xgDiscOpen(const char* path, const char** why) {
    (void)path;
    (void)why;
    return (XgDisc*)&testDisc;
}
void xgDiscClose(XgDisc* d) {
    (void)d;
}
int xgDiscNumber(const XgDisc* d) {
    (void)d;
    return 1;
}
const char* xgDiscRegion(const XgDisc* d) {
    (void)d;
    return "US";
}
int xgDiscFileEntry(const XgDisc* d, int dir, int file) {
    (void)d;
    (void)dir;
    (void)file;
    return -1;
}
uint8_t* xgDiscReadEntry(XgDisc* d, int index, int* size) {
    (void)d;
    (void)index;
    *size = 0;
    return NULL;
}
uint8_t* xgLzssDecompress(const uint8_t* data, int size, int* outSize) {
    (void)data;
    (void)size;
    *outSize = 0;
    return NULL;
}
int xgWorldExitLists(const uint8_t* a, int size, uint32_t* text, uint32_t lists[4]) {
    (void)a;
    (void)size;
    (void)text;
    (void)lists;
    return 0;
}
int gtTextToUtf8(const char* release, const uint8_t* text, int max, char* out, int size) {
    (void)release;
    (void)text;
    (void)max;
    (void)out;
    (void)size;
    return 0;
}

void tablesSoundReset(void) {
}
void tablesBattleReset(void) {
}

/* ---- the checks ---------------------------------------------------------------------------- */

static int checkExits(int field, const int* want) {
    const int* got = xgTablesFieldExits(field);
    int n = 0;
    while (want[n] >= 0 && got[n] == want[n]) n++;
    EXPECTF(got[n] == want[n], "field %d: exit %d is to %d, not %d", field, n, got[n], want[n]);
    return 0;
}

static int checkName(int field, const char* name, int hops) {
    EXPECTF(strcmp(xgFieldName(field), name) == 0 && xgTablesFieldHops(field) == hops, "field %d is \"%s\", %d away, not \"%s\", %d",
            field, xgFieldName(field), xgTablesFieldHops(field), name, hops);
    return 0;
}

int main(void) {
    /* The world map: three places and the fields they enter. */
    W.loaded = 1;
    W.places[W.count++] = (Place){"Town", 1, 0};
    W.places[W.count++] = (Place){"Hill", 13, 0};
    W.places[W.count++] = (Place){"Path", 15, 0};
    CHECK(xgFieldCount() == LAST_FIELD + 1);
    checkExits(1, (const int[]){2, 5, 6, 7, 8, -1});
    checkExits(15, (const int[]){16, 2, -1});
    checkExits(13, (const int[]){80, -1});
    checkExits(3, (const int[]){-1});
    checkName(1, "Town", 0);
    checkName(2, "Town", 1); /* not the Path's too */
    checkName(8, "Town", 1);
    checkName(10, "Town", 2);
    checkName(11, "Town", 3);
    checkName(12, "", -1); /* too far */
    checkName(3, "", -1);
    checkName(4, "", -1);
    checkName(16, "Path", 1);
    checkName(13, "Hill", 0);
    checkName(80, "", -1);
    if (failures) return 1;
    printf("tablesexitstest: %d checks passed\n", checks);
    return 0;
}
