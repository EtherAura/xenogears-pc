#ifndef PC_PHOTO_H
#define PC_PHOTO_H

#ifdef PLATFORM_PC
#include <psyq.h> /* the including engine's DISPENV */

enum { PC_PHOTO_ROOM, PC_PHOTO_BATTLE, PC_PHOTO_WORLDMAP };

/* Between frames. A 1 asks for one picture, starting here. Finish it with
 * the display environment for the buffer just drawn (which need not be the
 * one on screen). That call never returns during a photo. After the last
 * picture the original frame starts here again with a 0. */
int pcPhotoPoint(int kind);
void pcPhotoDrawn(DISPENV* shows);
int pcPhotoDrawing(void);
#endif

#endif
