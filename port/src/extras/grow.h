#ifndef PORT_EXTRAS_GROW_H
#define PORT_EXTRAS_GROW_H

/*
 * A growing array's room, for the extras' GROW macros (gallery_scan.c,
 * writers.c).
 */

#include <limits.h>
#include <stddef.h>
#include <stdlib.h>

/* Room for one more of count elements in *arr (capacity *cap, doubled from
 * first): 1, or 0 with *arr and *cap as they were when realloc fails or the
 * capacity cannot double. */
static inline int xgGrow(void** arr, int* cap, size_t elem, int count, int first) {
    if (count < *cap) return 1;
    if (*cap > INT_MAX / 2) return 0;
    int want = *cap ? *cap * 2 : first;
    void* p = realloc(*arr, elem * (size_t)want);
    if (p == NULL) return 0;
    *arr = p;
    *cap = want;
    return 1;
}

#endif
