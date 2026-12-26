#ifndef PORT_SYSTEM_PHOTO_H
#define PORT_SYSTEM_PHOTO_H

#ifdef __cplusplus
extern "C" {
#endif

/* Game thread only. The wish waits for a frame (pc_photo.h). Once held,
 * the host asks once per displayed picture, including repeats, what to do
 * next. kind is the frame's PC_PHOTO_* value. No step function ends it. */
typedef enum { PHOTO_SAME, PHOTO_REDRAW, PHOTO_END } PhotoStep;
void photoSetStep(PhotoStep (*step)(int kind));
void photoWant(void);
int photoActive(void);

void photoTick(void); /* event pump, even where there are no frame hooks */
void photoServe(void); /* host side of a photo park */
int photoPoll(void); /* 1 in a draw: no wait, abandon a stuck picture */

void freecamHold(int put); /* 0 keeps the player's views, 1 puts them back */
void sceneHold(int put);
void hiresHold(int put);
void wideHold(int put);
void gp0Hold(int put);

#ifdef __cplusplus
}
#endif

#endif
