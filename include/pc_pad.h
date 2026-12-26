#ifndef PC_PAD_H
#define PC_PAD_H
#ifdef PLATFORM_PC
/* Square in updateMenuInput's numbering for the active layout. */
int pcPadMenuSquare(void);
int pcPadPromptSlot(int slot);
void pcPadAttackPositions(int positions[4]); /* right, bottom, left, top */
int pcPadDialogSlot(int slot);
unsigned char* pcPadDialogText(int slot);
/* The disc's pictures of the face buttons are its Japanese buttons' (Perfect Works' JPN controls): swapped in
 * pairs, circle/cross and triangle/square, in its font (button t's picture at button t ^ 1's code), its menus'
 * strip and its battle's sprites, whether those buttons are in use or not. */
int pcPadDiscButtonPictures(void);
/* The disc's pictures of the face buttons are its Japanese buttons' (pcPadDiscButtonPictures) while the US
 * buttons are in use (the player's choice, pad.h padDiscControlsFollowed): the pictures go back in place. */
int pcPadUndoDiscButtons(void);
int pcPadIsGlyph(unsigned type, unsigned id);
void pcPadPrintGlyph(unsigned short* out, int stride, int odd, int glyph);
/* Vibration (port/src/system/rumble_game.c): HP damage of `value` shown on an
 * entity (type 0, 5, 7 or 8); the arena's Vibration option for a pad with motors. */
void pcRumbleBattleDamage(int entity, int type, int value);
int pcRumbleOffered(int port);
#endif
#endif
