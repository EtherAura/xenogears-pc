/* The versus formations list (versus_list.c) on made-up battle tables of the
 * test's own: the disc and the bestiary's names are stubs, no disc needed. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bestiary_data.h"
#include "cd/cd.h"
#include "disc.h"
#include "versus_list.h"

static int checks;
#include "test/check.h"

#define TABLE_COUNT 2
static uint8_t tables[TABLE_COUNT][16 * 0x20];
static char discToken;
static int opened, closed;

const char* cdSwapPath(int which) {
    (void)which;
    return "test.bin";
}
XgDisc* xgDiscOpen(const char* path, const char** why) {
    (void)path;
    (void)why;
    opened++;
    return (XgDisc*)&discToken;
}
void xgDiscClose(XgDisc* d) {
    if (d == (XgDisc*)&discToken) closed++;
}
int xgDiscNumber(const XgDisc* d) {
    (void)d;
    return 2;
}
/* Tables 0 and 1 are files 7 and 8 of directory 0x23; the rest are missing. */
int xgDiscFileEntry(const XgDisc* d, int dir, int file) {
    (void)d;
    if (dir != 0x23 || file < 7 || file >= 7 + TABLE_COUNT) return -1;
    return file - 7;
}
uint8_t* xgDiscReadEntry(XgDisc* d, int index, int* size) {
    (void)d;
    if (index < 0 || index >= TABLE_COUNT) return NULL;
    uint8_t* b = malloc(sizeof(tables[index]));
    if (b == NULL) return NULL;
    memcpy(b, tables[index], sizeof(tables[index]));
    *size = (int)sizeof(tables[index]);
    return b;
}

#define LONG_A "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA" /* 47, a name's most */
#define LONG_B "BBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBB"
#define LONG_C "CCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCC"

/* String i of set `set` (i = type + 1): 0 for a missing one. */
int xgBeastSetString(XgDisc* disc, int set, int i, char* out, int outSize) {
    (void)disc;
    const char* name = NULL;
    int type = i - 1;
    if (set == 1) name = type == 1 ? "Alpha" : type == 2 ? "Beta" : type == 3 ? "Gamma" : NULL;
    if (set == 2) name = type == 1 ? "Delta" : type == 2 ? "Eps" : type == 4 ? "" : NULL;
    if (set == 3) name = type == 1 ? LONG_A : type == 2 ? LONG_B : type == 3 ? LONG_C : NULL;
    if (set == 4) name = type == 1 ? LONG_A : type == 2 ? LONG_B : type == 3 ? "Cccccccccccc" : NULL;
    if (name == NULL) return 0;
    snprintf(out, (size_t)outSize, "%s", name);
    return 1;
}

static void config(int table, int c, int set, int m1, const int* types, int n) {
    uint8_t* b = tables[table] + c * 0x20;
    memset(b, 0, 0x20);
    b[0] = (uint8_t)set;
    b[1] = (uint8_t)m1;
    for (int i = 0; i < 8; i++) b[8 + i] = (uint8_t)(i < n ? types[i] : 0xFF);
}

static const XgVersusFormation* find(const XgVersusFormation* l, int n, int table, int c) {
    for (int i = 0; i < n; i++) {
        if (l[i].table == table && l[i].config == c) return &l[i];
    }
    return NULL;
}

int main(void) {
    /* every config empty unless set: all slots 0xFF */
    for (int t = 0; t < TABLE_COUNT; t++) {
        for (int c = 0; c < 16; c++) config(t, c, 1, 0, NULL, 0);
    }
    const int alpha[] = {1}, pair[] = {1, 1, 2}, gear[] = {0x83}, missing[] = {9}, blank[] = {4};
    const int mixed[] = {0x7F, 1, 0xFF, 1}, longs[] = {1, 2, 3, 3, 3}, counted[] = {1, 2, 3, 3};
    config(0, 0, 1, 0x20, alpha, 1); /* a battle event: skipped */
    config(0, 1, 1, 0, mixed, 0);    /* no enemy: skipped */
    config(0, 2, 1, 0, pair, 3);
    config(0, 3, 1, 0, gear, 1);
    config(0, 4, 1, 0, missing, 1);
    config(0, 5, 2, 0, blank, 1);
    config(0, 6, 3, 0, longs, 5);
    config(0, 7, 4, 0, counted, 4);
    config(0, 8, 1, 0, mixed, 4);
    config(1, 0, 1, 0, pair, 3); /* table 0's config 2 again: kept once */
    config(1, 1, 2, 0, pair, 3); /* the same enemies in another set: its own */
    config(1, 2, 1, 0x21, pair, 3);

    XgVersusScan* s = xgVersusScanBegin();
    CHECK(s != NULL && opened == 1);
    CHECK(xgVersusScanDisc(s) == 2);
    CHECK(xgVersusScanProgress(s) == 0.0);
    CHECK(!xgVersusScanStep(s, 1));
    CHECK(xgVersusScanProgress(s) > 0.0 && xgVersusScanProgress(s) < 1.0);
    int steps = 0;
    while (!xgVersusScanStep(s, 64)) steps++;
    CHECK(steps < 8 && xgVersusScanProgress(s) == 1.0);
    XgVersusFormation* l = NULL;
    int n = xgVersusScanResult(s, &l);
    xgVersusScanFree(s);
    CHECK(closed == 1);
    CHECK(n == 8);

    CHECK(find(l, n, 0, 0) == NULL);
    CHECK(find(l, n, 0, 1) == NULL);
    CHECK(find(l, n, 1, 0) == NULL);
    CHECK(find(l, n, 1, 2) == NULL);
    const XgVersusFormation* f;
    CHECK((f = find(l, n, 0, 2)) != NULL && f->set == 1 && !strcmp(f->label, "Alpha x2, Beta"));
    CHECK((f = find(l, n, 0, 3)) != NULL && !strcmp(f->label, "Gamma (Gear)"));
    CHECK((f = find(l, n, 0, 4)) != NULL && !strcmp(f->label, "Enemy 9"));
    CHECK((f = find(l, n, 0, 5)) != NULL && f->set == 2 && !strcmp(f->label, "Enemy 4"));
    CHECK((f = find(l, n, 0, 8)) != NULL && !strcmp(f->label, "Alpha x2"));
    CHECK((f = find(l, n, 1, 1)) != NULL && f->set == 2 && !strcmp(f->label, "Delta x2, Eps"));

    /* A cut name ends the label: no count after it, and none moved onto the
     * enemy before it (room for "A, B" and part of C, three Cs). */
    CHECK((f = find(l, n, 0, 6)) != NULL);
    CHECK(strlen(f->label) == sizeof(f->label) - 1);
    CHECK(!strncmp(f->label, LONG_A ", " LONG_B ", C", strlen(LONG_A ", " LONG_B ", C")));
    CHECK(strstr(f->label, " x") == NULL);
    CHECK(f->label[sizeof(f->label) - 2] == 'C');
    /* A count with no room: the label ends with the whole name, no partial count. */
    CHECK((f = find(l, n, 0, 7)) != NULL && !strcmp(f->label, LONG_A ", " LONG_B ", Cccccccccccc"));
    free(l);

    printf("Versus list: %d checks passed\n", checks);
    return 0;
}
