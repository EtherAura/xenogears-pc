// What a blended fragment leaves of the depth d under it: the wet mark, where its polygon lies as water does (gp0.c
// liesAsWater). A blend that only darkens (B - F) leaves none: it is a character's own shadow, which sparkled as a pool
// on a blue floor (xg-rgcf.5.39). One that adds its whole light (B + F) marks only where it lies on what is under it, as
// water adding its shine to its bed does (its own depth within WET_BED of that depth): a forest's light shaft, added in
// the air in front of the ground, sparkled as a pool (xg-ls0a). The other two mark wherever they are: a ship's sea
// (B + F/4) lies over the hull far below.
// Measured with glints Strong at 2x: the forest's beam (field 24) keeps 0.21% of the picture of its 3.97%; the
// pools tried (Aveh's waterway 133 and 134, B + F; Shevat's fountain 431; the Snowfield pool 695) and the ship's
// sea (335) keep theirs within a tenth. Every B + F unmarked lost the waterway; the depth test on every blend, or
// on B + F/4 too, lost the ship's sea at the waterline; at WET_BED 0.10 the waterway gate 134 lost its glints.
const float WET_BED = 0.12;
const uint DEPTH_REFLECT = 0x80000000u, DEPTH_FIGURE = 0x40000000u;
const uint DEPTH_SHARP = 0u, DEPTH_FAR = 0xFFFFFFFFu, DEPTH_WET = 0x10000000u;
uint wetDepth(uint d, uint semiMode, uint surface, bool candidate) {
    float own = float(surface & 0x0FFFFFFFu), under = float(d & 0x0FFFFFFFu);
    bool wet = candidate && semiMode != 2u && d != DEPTH_FAR && d != DEPTH_SHARP &&
               (semiMode != 1u || abs(under - own) <= WET_BED * under);
    // A matched water texture also marks its bed for reflections. Sprites keep their own silhouette.
    uint mirror = (d & DEPTH_FIGURE) == 0u ? surface & DEPTH_REFLECT : 0u;
    return wet ? (d | DEPTH_WET | mirror) : d;
}
uint wetDepth(uint d, uint semiMode, uint surface) {
    return wetDepth(d, semiMode, surface, true);
}
