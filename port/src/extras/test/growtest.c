/* The growing arrays (grow.h) and the glTF writer's lists over them: writers.c
 * is included here, and grow.h by it, with realloc routed through a hook that
 * can fail. A failed growth keeps the array and its capacity, so the next
 * append grows it again and the writer can still be freed. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void* testRealloc(void* p, size_t size);
#define realloc testRealloc
#include "../writers.c"
#undef realloc

static int checks;
#include "test/check.h"

static int reallocCalls, reallocFailAt = -1; /* the call (counted from 0) that fails, -1 none */
static size_t reallocSize;                   /* the bytes the last call asked for */

static void* testRealloc(void* p, size_t size) {
    reallocSize = size;
    if (reallocCalls++ == reallocFailAt) return NULL;
    return realloc(p, size);
}

static int grow(int** arr, int* cap, int count, int first) {
    return xgGrow((void**)arr, cap, sizeof(**arr), count, first);
}

/* A new array of 64 elements. */
static int* sixtyFour(void) {
    int* a = malloc(sizeof(*a) * 64);
    for (int i = 0; a != NULL && i < 64; i++) a[i] = i * 3 + 1;
    return a;
}

static int kept(const int* a) {
    for (int i = 0; i < 64; i++) {
        if (a[i] != i * 3 + 1) return 0;
    }
    return 1;
}

/* An empty array takes `first` elements. */
static int checkFirst(int first) {
    int* a = NULL;
    int cap = 0;
    reallocCalls = 0;
    reallocFailAt = -1;
    CHECK(grow(&a, &cap, 0, first) == 1);
    CHECK(a != NULL && cap == first);
    CHECK(reallocCalls == 1 && reallocSize == sizeof(*a) * (size_t)first);
    free(a);
    return 0;
}

/* Room left: no realloc. A full array doubles, its elements kept. */
static int checkDoubles(void) {
    int* a = sixtyFour();
    int* before = a;
    int cap = 64;
    CHECK(a != NULL);
    reallocCalls = 0;
    reallocFailAt = -1;
    CHECK(grow(&a, &cap, 63, 64) == 1);
    CHECK(reallocCalls == 0 && a == before && cap == 64);
    CHECK(grow(&a, &cap, 64, 64) == 1);
    CHECK(reallocCalls == 1 && reallocSize == sizeof(*a) * 128 && cap == 128);
    CHECK(kept(a));
    free(a);
    return 0;
}

/* The growth failing changes nothing; the retry grows. */
static int checkFails(void) {
    int* a = sixtyFour();
    int* before = a;
    int cap = 64;
    CHECK(a != NULL);
    reallocCalls = 0;
    reallocFailAt = 0;
    CHECK(grow(&a, &cap, 64, 64) == 0);
    CHECK(reallocCalls == 1 && a == before && cap == 64);
    CHECK(kept(a));
    reallocFailAt = -1;
    CHECK(grow(&a, &cap, 64, 64) == 1);
    CHECK(reallocCalls == 2 && cap == 128);
    CHECK(kept(a));
    free(a);
    return 0;
}

/* A capacity whose double is no int: refused before realloc. */
static int checkTooLarge(void) {
    int one = 1;
    int* a = &one;
    int cap = 1073741824;
    reallocCalls = 0;
    reallocFailAt = -1;
    CHECK(grow(&a, &cap, cap, 64) == 0);
    CHECK(reallocCalls == 0 && a == &one && cap == 1073741824);
    return 0;
}

typedef int (*Add)(XgGltf* g, const char* name);

/* Eight named "0" to "7" fill the list's first capacity; the ninth's growth fails. */
static int addEightAndFail(XgGltf* g, Add add) {
    reallocCalls = 0;
    reallocFailAt = -1;
    for (int i = 0; i < 8; i++) {
        const char name[2] = {(char)('0' + i), '\0'};
        CHECK(add(g, name) == i);
    }
    CHECK(reallocCalls == 1);
    reallocFailAt = 1;
    CHECK(add(g, "ninth") == -1);
    CHECK(reallocCalls == 2);
    reallocFailAt = -1;
    return 0;
}

static int checkAnimations(void) {
    XgGltf* g = xgGltfCreate();
    CHECK(g != NULL);
    if (addEightAndFail(g, xgGltfAddAnimation)) return 1;
    CHECK(g->animations != NULL && g->animationCount == 8 && g->animationCap == 8);
    CHECK(xgGltfAddAnimation(g, "ninth") == 8);
    CHECK(g->animationCount == 9 && g->animationCap == 16);
    for (int i = 0; i < 8; i++) CHECK(g->animations[i].name[0] == '0' + i && g->animations[i].name[1] == '\0');
    CHECK(strcmp(g->animations[8].name, "ninth") == 0);
    xgGltfDestroy(g);
    return 0;
}

static int checkMaterials(void) {
    XgGltf* g = xgGltfCreate();
    CHECK(g != NULL);
    if (addEightAndFail(g, xgGltfAddColourMaterial)) return 1;
    CHECK(g->materials != NULL && g->materialCount == 8 && g->materialCap == 8);
    CHECK(xgGltfAddColourMaterial(g, "ninth") == 8);
    CHECK(g->materialCount == 9 && g->materialCap == 16);
    for (int i = 0; i < 8; i++) CHECK(g->materials[i].name[0] == '0' + i && g->materials[i].name[1] == '\0');
    CHECK(strcmp(g->materials[8].name, "ninth") == 0);
    xgGltfDestroy(g);
    return 0;
}

/* Freed right after the failure: the old crash read animations[0] through NULL. */
static int checkDestroy(void) {
    XgGltf* g = xgGltfCreate();
    CHECK(g != NULL);
    if (addEightAndFail(g, xgGltfAddAnimation)) return 1;
    xgGltfDestroy(g);
    return 0;
}

int main(void) {
    if (checkFirst(64) || checkFirst(8) || checkDoubles() || checkFails() || checkTooLarge()) return 1;
    if (checkAnimations() || checkMaterials() || checkDestroy()) return 1;
    printf("growtest: %d checks passed\n", checks);
    return 0;
}
