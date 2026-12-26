#ifndef SCENE_TINT_H
#define SCENE_TINT_H

/* The game's own tint over a finished scene: a fader the field draws among
 * its interface, a tile over the whole picture whose colour comes off what is
 * under it (night on the mountain path, Fei's memories, a fade to black). It
 * is drawn after the scene has its effects, so an effect that is to look the
 * same under it asks here first (leaf shadows, xg-rgcf.5.36). */
#include <stdint.h>

#include "common.h"
#include "psyq.h"

/* What the faders in the ordering table from tag p on take off the picture,
 * 0..1 a channel (none: 0). A fader is linked as its draw mode and then its
 * tile. */
static inline void sceneTintAhead(const OTag* p, float tint[3]) {
    uint32_t mode = 0, taken[3] = {0, 0, 0};
    for (int guard = 0; p != NULL && guard < 65536; guard++) { /* (a table that loops has to end too) */
        const uint32_t* word = (const uint32_t*)(p + 1);
        int words = (int)(*p >> 56);
        if (words > 0 && word[0] >> 24 == 0xE1) mode = word[0] >> 5 & 3; /* how see-through things are blended */
        /* A see-through tile, as large as the field's picture, blended as the picture less the tile. */
        if (words == 3 && word[0] >> 24 == 0x62 && mode == 2 && (word[2] & 0xFFFF) >= 320 && word[2] >> 16 >= 224)
            for (int k = 0; k < 3; k++) taken[k] += word[0] >> 8 * k & 255;
        if ((*p & OT_LINK_MASK) == OT_LINK_MASK) break;
        p = (const OTag*)OT_NEXT(*p);
    }
    for (int k = 0; k < 3; k++) tint[k] = taken[k] < 255 ? (float)taken[k] / 255.0f : 1.0f;
}

#endif /* SCENE_TINT_H */
