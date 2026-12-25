#ifndef PORT_EXTRAS_WRAP_H
#define PORT_EXTRAS_WRAP_H

/*
 * A step through a list that wraps at both ends, for the battle preview's
 * arenas (battle.cpp).
 */

/* The index delta places on from index in a list of count, any number of laps
 * either way: 0..count - 1, or 0 when the list is empty. */
static inline int xgWrapStep(int index, int delta, int count) {
    if (count <= 0) return 0;
    long long r = ((long long)index + delta) % count;
    if (r < 0) r += count;
    return (int)r;
}

#endif
