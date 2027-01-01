#ifndef PC_GEOMETRY_H
#define PC_GEOMETRY_H

/* Projected faces whose integer and fractional back-face tests disagree.
 * These treatments affect only the enhanced display copy, at any aspect. */
#define PC_GEOMETRY_ONLY 1 /* integer test culled a visible fractional face */
#define PC_GEOMETRY_HIDE 2 /* integer test kept a fractional back face */
#define PC_GEOMETRY_FIELD_SHADOW 3 /* original oval, replaced only in a lit field's display copy */
#ifdef PLATFORM_PC
int pcGeometryActive(void); /* enhanced geometry enabled and drawing the live display */
void pcGeometryPrim(void* prim, int treatment);
/* The Enhanced battle renderer brackets one Gear's opaque model faces.
 * Zero ends the scope before drawing cloth, effects or other actors. */
void pcGearSurfaces(unsigned group);
/* Turn order's opaque, axis-aligned HUD rectangles at constant depth 4096.
 * Only in the enhanced copy, anchored to the right in a wide frame.
 * Pass each edge's fraction of a pixel in thirds. */
void pcTurnBoxPrim(void* prim, unsigned left, unsigned top, unsigned right, unsigned bottom);
/* Additional terrain/shadow/custom-polygon coverage is opt-in. Query the
 * projected FIFO without changing the native NCLIP result. Private packets
 * never consume the game's polygon buffers or cursors. */
#include <gte_pc.h> /* <>: the including engine's own (engine/include forwards here) */
int pcGeometrySlivers(void);
static inline int pcGeometryRescue(void) {
    double area;
    return pcGeometryActive() && pcGeometrySlivers() && gtePrecisionNclip(&area) && area > 1e-6;
}
void* pcGeometryAlloc(const void* packet, int bytes);
void pcGeometryBlend(void* packet, int abr);
#endif

#endif
