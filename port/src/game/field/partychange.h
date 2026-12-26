#ifndef FIELD_PARTYCHANGE_H
#define FIELD_PARTYCHANGE_H

int pcFieldPartyChangeAvailable(void);

/* Reserve character IDs that can replace at least one unlocked active member. */
unsigned int pcFieldPartyChangeMask(void);

/* Queue menu 1 and keep the opening party only if still eligible. */
int pcFieldPartyChangeRequest(void);

/* Pause and controller waits spend any L2 held through them. */
void pcFieldPartyChangeWait(void);

/* Zero initially. Keep with the field loop across frames and save states. */
typedef struct {
    unsigned int since;
    int phase;
} PcPartyChangeHold;

/* Sample even while a swap is unavailable. buttons precedes Select filtering
 * and field masks. otherInput covers camera motion and brief partners that
 * are no longer down at the end of a new press's first field frame. */
int pcFieldPartyChangeHold(PcPartyChangeHold* hold, unsigned int buttons, int otherInput);

#endif
