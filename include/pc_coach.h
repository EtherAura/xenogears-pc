#ifndef PC_COACH_H
#define PC_COACH_H

#ifdef PLATFORM_PC
#include <common.h>

#define PC_COACH_COUNTERS 7

/* The button glyphs for one practice counter, terminated by zero. */
const u8* pcCoachString(s32 combo);
/* Fill left with the uses still needed for each counter (at most 65535).
 * Return the number missing, or -1 for an unattainable row. */
s32 pcCoachLeft(s32 loadout, const u16* needs, const u16* done, s32 step, u16* left);

/* The Skills page keeps its own names and learned buttons. The draw
 * returns a bit per row whose percentage and bar it replaces. */
void pcCoachSkillPage(u8 slot);
u32 pcCoachSkillDraw(void);
#endif

#endif
