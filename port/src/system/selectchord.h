#ifndef PORT_SELECTCHORD_H
#define PORT_SELECTCHORD_H

/*
 * Select as the port's chord button (selectchord.c; xg-mrj.6). Select with a
 * shoulder button (L1, R1, L2, R2) is a control of the port's: battle speed's
 * and field speed's Select+R2, rewind's Select+L2, save states' Select+R1 and
 * Select+L1 (statepad.h). Battles do nothing with
 * those buttons, but on the field Select opens the area map and on the world
 * map it turns the minimap on or off, so there a chord must not reach the
 * game as a Select press.
 *
 * While a control waits for Select, any new button pressed with it spends
 * the press, including one pressed at the same time. A shoulder or Start
 * held first also counts. Movement or run held before Select stays the
 * game's and allows a lone tap. This follows the battle enemy window's
 * rule (gameplay.c pcGameplaySelectTap). A lone tap reaches the game on
 * release for SELECT_TAP vblanks. With no control waiting, or with the
 * complete Start+Select+L1+R1 soft reset, the live buttons pass through.
 *
 * Field speed, the backlog, save states and second-line controls also keep
 * newly pressed shoulders and Square until release. Photo mode and language
 * swap take their own pairs in pad.c and leave other buttons to the game.
 */

/* Before filtering: Treasure may defer a gamepad Select and use a fresh
 * Cross with it. pad is the active controller's unclaimed buttons alone,
 * live the full port 1 word. Returns 1 once for a new request. */
int selectChordTreasure(unsigned live, unsigned pad, int enabled);

/* pad.c, each vblank: port 1's live buttons (pad.c's active-high bits,
 * before the game's own remapping; never a script's), and what the game is
 * handed of them. */
unsigned selectChordFilter(unsigned live);

/* The Select that is down now has done something of the port's (a photo,
 * a language swap or one line in the second language): letting it go
 * hands the game nothing. */
void selectChordTaken(void);

/* battleSpeedStateIo on load, including rewind. Cancel any remaining tap
 * samples and keep a pending Select hidden until release without a tap. */
void selectChordStateLoaded(void);

#endif /* PORT_SELECTCHORD_H */
