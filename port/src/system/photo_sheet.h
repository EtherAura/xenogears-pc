/* A person's drawings, for the panel's small pictures: taken apart as the
 * game does it for its own quads, and painted here. The game's memory and
 * its video memory are only read. */
#ifndef PORT_SYSTEM_PHOTO_SHEET_H
#define PORT_SYSTEM_PHOTO_SHEET_H

#include <stdint.h>

#include "photo.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PHOTO_VRAM_W 1024
#define PHOTO_VRAM_H 512
#define PHOTO_PARTS 63

/* A piece of a drawing: a rectangle of a texture page, and where three of its
 * corners go, from the drawing's middle to the right and down. */
typedef struct {
    float x[3], y[3]; /* its left top, right top and left bottom */
    uint16_t tpage, clut;
    uint8_t u, v, w, h;
    uint8_t clear; /* half of what is behind shines through its marked colours */
    uint8_t group;
} PhotoPart;

/* The parts of one drawing, counted from 1, the topmost first. A sheet that
 * holds the texels itself gets them laid out in vram, a copy, as the game lays
 * them out for this drawing. */
int photoSheetParts(const PhotoSheet* sheet, int drawing, uint16_t* vram, PhotoPart parts[PHOTO_PARTS]);

/* A drawing without any part: the game shows nothing then. */
int photoSheetEmpty(const PhotoSheet* sheet, int drawing);

/* A part's texels, or a library's picture in their place. */
typedef struct {
    const uint8_t* pixels;   /* an index each, or R, G, B, A */
    int stride, w, h;        /* in pixels */
    const uint16_t* colours; /* of the indices. NULL: R, G, B, A */
    int clear;
} PhotoTexels;
PhotoTexels photoPartTexels(const uint16_t* vram, const PhotoPart* part, uint8_t indices[256 * 256], uint16_t colours[256]);

/* Over what is painted already, R, G, B, A in memory. A point of the drawing
 * goes to (x - left) * scale, (y - top) * scale. */
typedef struct {
    double left, top, scale;
} PhotoFit;
void photoPaint(const PhotoTexels* texels, const float x[3], const float y[3], PhotoFit fit, uint8_t* out, int w, int h);
/* times x times pixels become one. */
void photoShrink(const uint8_t* from, int w, int h, int times, uint8_t* out, int stride);

/* All drawings of one figure, as the video memory is now, for as long as the
 * game stands still. NULL: no memory for it. */
typedef struct PhotoBook PhotoBook;
PhotoBook* photoBookOpen(const PhotoSheet* sheet, int drawings);
void photoBookClose(PhotoBook* book);
/* One of them, standing in a picture of w x h pixels. All have one scale, but
 * a few that need more room. The pictures of an art pack that is on take the
 * place of the game's. They may still have to be read: 0, ask again. */
int photoBookPaint(PhotoBook* book, int drawing, uint8_t* out, int w, int h, int stride);

#ifdef __cplusplus
}
#endif

#endif
