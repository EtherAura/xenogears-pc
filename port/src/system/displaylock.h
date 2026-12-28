#ifndef PORT_DISPLAYLOCK_H
#define PORT_DISPLAYLOCK_H

/*
 * Live status of the vblank's lock to the display (displaylock.c).
 * Evaluated from the same refresh, vblank period and tolerance rules that
 * displayLockVBlank uses.
 */

typedef enum DisplayLockState {
    DISPLAY_LOCK_OFF = 0,   /* display_lock is off */
    DISPLAY_LOCK_LOCKED,    /* holding at displayHz */
    DISPLAY_LOCK_TOO_FAR,   /* displayHz is known, outside tolerance or 0.4% cap */
    DISPLAY_LOCK_ONLINE,    /* stands aside during an online session */
    DISPLAY_LOCK_STEPPED,   /* stands aside on the stepped clock (XG_CLOCK=step) */
    DISPLAY_LOCK_UNKNOWN,   /* display refresh rate is not known */
} DisplayLockState;

typedef struct DisplayLockStatus {
    DisplayLockState state;
    double displayHz;       /* effective display refresh in Hz (0 when unknown) */
    double vblankHz;        /* game's vblank rate in Hz (0 when unknown) */
    double diffHz;          /* fabs(displayHz - vblankHz) when both are known */
    double tolerance;       /* clamped active tolerance in Hz */
    double rate;            /* displayHz / vblankHz when locked, else 1 */
    double neededTolerance; /* smallest offered Lock tolerance in Hz that would lock, else 0 */
} DisplayLockStatus;

/* Fill `out` with whether Display lock holds now and why. */
void displayLockStatus(DisplayLockStatus* out);

/* Whether the lock currently requests FIFO presentation. */
int displayLockFifo(void);

#endif /* PORT_DISPLAYLOCK_H */
