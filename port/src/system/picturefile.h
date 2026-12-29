#ifndef PORT_SYSTEM_PICTUREFILE_H
#define PORT_SYSTEM_PICTUREFILE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* A picture of the game (gpuPictureTake, gpu/gpu.h) as a PNG file in the
 * player's pictures folder, on a phone in its gallery, written on a thread
 * of its own. Game thread only. */

/* Takes the pixels over, w * h * 3 bytes of RGB from malloc, whatever it
 * returns, and names the file. 1: it is being written, its result follows.
 * 0: refused (no pixels, no folder, two pictures pending), and the reason
 * is the next result. */
int pictureSave(uint8_t* rgb, int w, int h);
/* A larger photo: tell the player which dimensions the file actually got. */
int pictureSaveSized(uint8_t* rgb, int w, int h);

/* The next result, each told once: a finished line in the player's language
 * ("Picture saved: ..."), good until the next call. NULL: nothing new. A
 * screen that runs without vblanks asks here and shows the line itself; in
 * the running game nobody has to ask, the vblank shows it as a notice. */
const char* pictureResult(void);

/* How many pictures are still being written or on their way to the phone's
 * gallery, 0 to 2. */
int picturesPending(void);

/* 1 when two pictures are still being written (queuing the busy notice so
 * callers can skip drawing or reading back another picture). */
int pictureBusy(void);

/* The platform's own: libgpu.c at each vblank before the picture is shown,
 * and quit.c's wait for a file still being written. */
void pictureVBlank(void);
void pictureWriteQuit(void);

#ifdef __cplusplus
}
#endif

#endif
