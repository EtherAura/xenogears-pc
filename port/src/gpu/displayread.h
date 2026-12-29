#ifndef PORT_GPU_DISPLAYREAD_H
#define PORT_GPU_DISPLAYREAD_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The game's picture on the screen, to be changed while the game stands still (ui/secondtext.cpp): read back once,
 * then shown in place of the game's own on its whole way to the window: the TV's colours, the filter and the shader
 * treat both the same. */
typedef struct {
    int w, h;      /* its pixels: with a wide picture's sides */
    int n;         /* one of the game's is n of them wide and high (the larger copy) */
    int left, top; /* in the game's pixels: where 0,0 is in it (gpu.h presentDisplayToWindow) */
    uint32_t id;   /* another one after each change of its pixels, never 0 */
    uint32_t* px;  /* 0xAABBGGRR */
} DisplayPicture;

/* Reads it (it waits for the graphics card: once a press, never every frame); its pixels are the caller's to free().
 * 0: a movie, no picture, or no memory for it. */
int displayPictureRead(DisplayPicture* out);

/* Where in the video memory the picture on the screen is: the game draws the next one elsewhere, and turns them. */
void displayPlace(int* x, int* y);

/* The menu's next frame shows this one, if the game's picture still has its size. The frame after that shows the
 * game's own again. */
void displayPictureShow(const DisplayPicture* picture);

/* 1: the last one asked for was not shown but the game's own: it has another size now, or no memory was left. */
int displayPictureMissed(void);

/* Letters at two thirds of their size can be read on the screen. A shader needs them whole in the picture: three of
 * its pixels to one of the game's, or six... */
int displayThirds(void);

/* A colour (0xAABBGGRR) as the TV's colours show it, for what is drawn over the picture. */
uint32_t displayColor(uint32_t color);

#ifdef __cplusplus
}
#endif

#endif
