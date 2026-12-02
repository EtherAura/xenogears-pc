#ifndef PC_PAD_H
#define PC_PAD_H
#ifdef PLATFORM_PC
int pcPadPromptSlot(int slot);
void pcPadAttackPositions(int positions[4]); /* right, bottom, left, top */
int pcPadDialogSlot(int slot);
unsigned char* pcPadDialogText(int slot);
int pcPadIsGlyph(unsigned type, unsigned id);
void pcPadPrintGlyph(unsigned short* out, int stride, int odd, int glyph);
/* Vibration (port/src/system/rumble_game.c): HP damage of `value` shown on an
 * entity (type 0, 5, 7 or 8); the arena's Vibration option for a pad with motors. */
void pcRumbleBattleDamage(int entity, int type, int value);
int pcRumbleOffered(int port);
#endif
#endif
