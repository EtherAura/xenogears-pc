#ifndef GPU_AUTORES_H
#define GPU_AUTORES_H

/* Display-only policy. Samples contain GPU milliseconds summed over `frames`
 * game vblanks, including idle vblanks between submissions. The budget is
 * per video frame; at a game speed of `factor` (battle speed) that many game
 * vblanks share one, so each gets budget / factor. floor: a scale worth more
 * than the budget (0: none). It is left only after five seconds in which a
 * whole video frame (`frame` ms) was not enough, so the game was slower (at a
 * higher game speed after one, as any scale), and tried again after five at
 * normal speed. Left three times at normal speed, it is tried once a minute,
 * for a second, until it has lasted a minute, the ceiling changes or it is set
 * anew. brief: a floor that is worth less than a steady picture, on a chip whose
 * milliseconds say little (AUTO_LOST in autores.c). It is left when pictures
 * keep missing, and tried again after one minute, then after two, then every
 * four. */
typedef struct {
    int ceiling, limit, scale, constrained;
    int floor, brief;
    int factor; /* the effective game speed of the samples (1 at reset) */
    unsigned cooldown, count, shown, over, headroom;
    unsigned since, failed; /* vblanks since the floor was left or taken again (below it at normal speed); how often it was left there */
    double total, mean, frame;
    double lost; /* brief: the pictures missing, less those that may */
} AutoResolution;

void autoResolutionReset(AutoResolution* a, int ceiling);
void autoResolutionRestart(AutoResolution* a); /* fresh samples, retain the cap */
void autoResolutionCeiling(AutoResolution* a, int ceiling);
/* The floor from now on (0 or 1: none). A new one takes a lower limit up at once. */
void autoResolutionFloor(AutoResolution* a, int floor, double frame);
void autoResolutionBrief(AutoResolution* a, int on); /* how long the floor holds */
/* The effective game speed from now on (values below 1 count as 1). A change
 * restarts the samples: those still in flight were drawn at the old speed. */
void autoResolutionSpeed(AutoResolution* a, int factor);
/* shown: the pictures that reached the screen in these vblanks. */
void autoResolutionSample(AutoResolution* a, int scale, double budget, double ms, unsigned frames, unsigned shown);

#endif
