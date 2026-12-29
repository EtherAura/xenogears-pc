#ifndef PORT_SYSTEM_SECONDTEXT_GROUND_H
#define PORT_SYSTEM_SECONDTEXT_GROUND_H

/*
 * The game's window without its letters, for the line in the second language (secondtext.c; xg-htn.63.8.3): which
 * pixels are the letters' is read from what the game draws them from, and those take the colours of the ground
 * around them.
 */

#include "gpu/displayread.h" /* DisplayPicture */
#include "secondtext.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The box to read from the screen: the window's inside, and the "go on" sign where it stands on the frame. */
void secondGroundSize(const SecondWindow* window, int* width, int* height);

/* That box's pixels (0xAABBGGRR; its corner is the window's left, top) with the ground in place of the letters and the
 * signs, and which those are, 1 a pixel, in `mask`. `vram`: 1024 * 512. 0: nothing is left of the ground. */
int secondGroundMake(const SecondWindow* window, const uint16_t* vram, uint32_t* px, uint8_t* mask, int width, int height);

/* The hand at a choice: hand.w * hand.h pixels. */
void secondGroundHand(const SecondWindow* window, const uint16_t* vram, uint32_t* px);

/* ---- the screen's picture, whose pixels may be smaller than the game's (gpu/displayread.h) ---- */

/* A box of it in the game's pixels: each the mean of the picture's; 0 past the picture's edge. */
void secondGroundTake(const DisplayPicture* picture, int x, int y, int w, int h, uint32_t* px);

/* The box's pixels that `mask` has, back into it; where the picture's are smaller they run into one another. */
void secondGroundPut(const DisplayPicture* picture, int x, int y, int w, int h, const uint32_t* px, const uint8_t* mask);

/* w * h pixels of `from` (0: clear), each `step` of the picture's wide and high, their corner at the picture's own
 * left, top; what stands outside the box (in the game's pixels) is cut off. */
void secondGroundDraw(const DisplayPicture* picture, int left, int top, int step, const uint32_t* from, int stride, int w,
                      int h, int boxLeft, int boxTop, int boxRight, int boxBottom);

/* ---- its parts ---- */

/* What the letters of a text window (main/dialog.h DialogWindow18) cover, 1 a pixel, into `mask` (w * h, the box at
 * x, y in the game's pixels; what is set there stays). `vram`: 1024 * 512. */
void secondGroundLetters(const void* window, const uint16_t* vram, int x, int y, int w, int h, uint8_t* mask);

/* A box of it, for a picture among the letters; what lies outside w * h is left out. */
void secondGroundBox(int left, int top, int right, int bottom, int w, int h, uint8_t* mask);

/* The mask one pixel wider all around: a picture drawn larger has letters with soft edges. */
void secondGroundWiden(uint8_t* mask, int w, int h);

/* The covered pixels' colours (0xAABBGGRR) from those around them, inwards from the edge. 0: nothing is left of the
 * ground. */
int secondGroundFill(uint32_t* px, const uint8_t* mask, int w, int h);

#ifdef __cplusplus
}
#endif

#endif
