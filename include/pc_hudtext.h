#ifndef PC_HUDTEXT_H
#define PC_HUDTEXT_H

#ifdef PLATFORM_PC
#include "common.h"
#include "psyq.h"

/* A line of the game's own dialogue letters on a screen's HUD (port/src/game/main/hudtext.c), drawn without
 * touching picture memory: the game's one-line printer writes it into an image in memory, which rectangles in the
 * font's own colours draw, the letters over their outline. */
#define PC_HUDTEXT_UNITS 0x23 /* the line's width in units of 4 pixels: 140 */
#define PC_HUDTEXT_STRIDE ((PC_HUDTEXT_UNITS | 1) + 3) /* halfwords a row */
#define PC_HUDTEXT_ROWS 13

/* codes (letters in the font's codes, ended by 0) into image, PC_HUDTEXT_STRIDE * PC_HUDTEXT_ROWS halfwords; its
 * width in pixels. Cheap but not free: render only what changed. */
s32 pcHudTextRender(u8* codes, u16* image);

/* The image's first width pixels at x, y, wideDx further right in the wide picture (pcWidePrim). The rectangles are
 * the caller's: max of them, used already taken; how many are taken now. stride: PC_HUDTEXT_STRIDE, or that of
 * another image renderString made. texClass selects the pre-shader look for the hi-res copy. */
s32 pcHudTextDraw(OTag* ot, TILE* tiles, s32 used, s32 max, const u16* image, s32 stride, s32 width, s32 x, s32 y,
                  s32 wideDx, int texClass);
#endif

#endif
