#ifndef SCENE_REFLECTIONS_H
#define SCENE_REFLECTIONS_H

#include <stddef.h>

/* The field packets of the surfaces that reflect. The page includes the
 * blend mode. The palette and UV rectangle (both ends included) separate
 * tiles on the same page. The game's own coordinates also identify the
 * same material with a texture pack. gp0.c checks the projected plane too. */
typedef struct {
    unsigned short field, page, clut;
    unsigned char u0, v0, u1, v1, semi, water;
} Reflector;

static inline const Reflector* fieldReflector(int field) {
    static const Reflector surfaces[] = {
        /* Lahan's timber floors and the stone surround of the portrait room's carpet. */
        {  5, 0x85, 0x7800,  0,   0, 255, 126, 0, 0},
        {  9, 0x85, 0x7800,  0,   0, 255, 169, 0, 0},
        { 98, 0x88, 0x7b00, 64, 174, 159, 226, 0, 0},
        /* Aveh's pool and the sea beyond the Ethos ship. The ship's blue hull uses other palettes. */
        {133, 0x2b, 0x7883,  0, 118,  15, 149, 1, 1},
        {134, 0x2b, 0x7883,  0, 118,  15, 149, 1, 1},
        {335, 0x88, 0x79c0, 64,  90, 175, 249, 0, 1},
        /* The pool at the Snowfield Hideout. */
        {695, 0x85, 0x7b80,  0,   0, 127, 255, 1, 1},
    };
    if (field >= 0)
        for (unsigned i = 0; i < sizeof surfaces / sizeof surfaces[0]; ++i)
            if (surfaces[i].field == field) return surfaces + i;
    return NULL;
}
#endif
