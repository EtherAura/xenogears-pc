#ifndef PORT_EXTRAS_FACING_KEPT_H
#define PORT_EXTRAS_FACING_KEPT_H

/*
 * The facing the sprite viewer (sprites.cpp) keeps from one animation to the
 * next.
 */

/* from, to: the facings of the old and of the new animation, 1, 4 or 8. dir: the
 * old one's facing, below from. The same number is another facing when the count
 * changes (4 of 8 is down, as 2 of 4 is), so this is the one the game's
 * setSpriteActorAngle takes for the same angle. An animation with one facing has
 * no angle to keep: the front follows it, as on a sprite just opened. */
static inline int xgFacingKept(int from, int to, int dir) {
    if (to <= 1) {
        return 0;
    }
    if (from <= 1) {
        return to / 2;
    }
    return to > from ? dir * (to / from) : dir / (from / to);
}

#endif
