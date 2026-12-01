#ifndef PORT_CD_PWSUBS_H
#define PORT_CD_PWSUBS_H
/*
 * Perfect Works Build's movie subtitles (pwsubs.c; pc_perfectworks.h PW_FMV_SUBTITLES): the English subtitles
 * of PW's Japanese-voiced movies, read from the player's PW image and drawn over the movie's picture by the
 * settings menu's overlay pass (port/src/ui/pwsubs.cpp), so they also show over a movie pack's pictures.
 * The game's side: include/pc_pwrules.h (pcPwSubsFrame, pcPwSubsStop).
 */
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The subtitle the picture shows now, placed in the window's target whose display area is dest (x, y, width,
 * height, as the present pass draws it): 1 and *out, 0 when none shows. */
typedef struct {
    int w, h;            /* its size in the movie's pixels */
    const uint8_t* rgba; /* w x h pixels, bytes R, G, B, A (A 0 nothing, 255 opaque); valid until the next frame */
    float x, y;          /* its top left in the target */
    float sx, sy;        /* one movie pixel's width and height there */
} PwSubsPicture;
int pwSubsPicture(const int dest[4], PwSubsPicture* out);

/* A movie with PW's subtitles is playing: the port's own captions (regional.h) step aside. */
int pwSubsMovie(void);

#ifdef __cplusplus
}
#endif

#endif /* PORT_CD_PWSUBS_H */
