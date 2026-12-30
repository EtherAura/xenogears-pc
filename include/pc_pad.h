#ifndef PC_PAD_H
#define PC_PAD_H
#ifdef PLATFORM_PC
/* Square in updateMenuInput's numbering for the active layout; -1, no button, where Select was held as Square went
 * down: that pair is the dialogue backlog's. */
int pcPadMenuSquare(void);
/* Game thread, ports 0 and 1. Newest of the last eight vblanks on which
 * one left stick alone pressed exactly these directions (Up 0x1000,
 * Right 0x2000, Down 0x4000, Left 0x8000). Returns 1 with x and y in
 * -1..1 (right and down positive), 0 if none, online or during replay. */
int pcPadStick(int port, unsigned directions, float* x, float* y);
int pcPadPromptSlot(int slot);
void pcPadAttackPositions(int positions[4]); /* right, bottom, left, top */
int pcPadDialogSlot(int slot);
unsigned char* pcPadDialogText(int slot);
/* The disc's pictures of the face buttons are its Japanese buttons' (Perfect Works' JPN controls): swapped in
 * pairs, circle/cross and triangle/square, in its font (button t's picture at button t ^ 1's code), its menus'
 * strip and its battle's sprites, whether those buttons are in use or not. */
int pcPadDiscButtonPictures(void);
/* The disc's pictures of the face buttons are its Japanese buttons' (pcPadDiscButtonPictures) while the US
 * buttons are in use (the player's choice, pad.h padDiscControlsFollowed): the menus' strip goes back in place. */
int pcPadUndoDiscButtons(void);
int pcPadIsGlyph(unsigned type, unsigned id);
void pcPadPrintGlyph(unsigned short* out, int stride, int odd, int glyph);
/* Vibration (port/src/system/rumble_game.c): HP damage of `value` shown on an
 * entity (type 0, 5, 7 or 8); the arena's Vibration option for a pad with motors. */
void pcRumbleBattleDamage(int entity, int type, int value);
void pcRumblePickup(void); /* a field script successfully gave an item or gold */
int pcRumbleOffered(int port);
#endif
#endif
