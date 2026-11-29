#ifndef PORT_SYSTEM_STATEPAD_H
#define PORT_SYSTEM_STATEPAD_H

/*
 * Save states from the gamepad (statepad.c; savestate.h): with the setting
 * state_buttons on, Select+R1 saves to the selected slot and Select+L1 loads
 * it, as F7 and F8 do. Off by default: on, a Select press reaches the game
 * as the player lets go (selectchord.h), since it may start a chord.
 */

#ifdef __cplusplus
extern "C" {
#endif

int stateButtonsOn(void);
void stateButtonsSet(int on);
/* pad.c, each vblank: port 1's buttons (pad.c's active-high bits, before the
 * game's remapping). */
void statePad(unsigned buttons);
/* selectchord.c: a live Select is kept from the game until it is known not
 * to start one of these chords. */
int statePadHoldsSelect(void);

#ifdef __cplusplus
}
#endif

#endif /* PORT_SYSTEM_STATEPAD_H */
