#ifndef PORT_CD_MOVIEVIDEO_H
#define PORT_CD_MOVIEVIDEO_H
/*
 * The movies' video from another image of the same release (movievideo.c):
 * a translation patch's copy whose movies carry burned-in subtitles. The
 * game runs from the verified discs as always; only the movie sectors the
 * drive hands video_player come from the chosen image.
 *
 *   movie_video   language  (default) the game text language's images, when
 *                           that language is a text image pair
 *                 original  the running discs' own movies
 *                 image     movie_image1 / movie_image2
 *
 * Movie captions (cutscene_subtitles, regional.h) play over the original
 * video: a player picks the port's captions or a patch's subtitles in the
 * picture, not both.
 */
#include <stdint.h>

enum { MOVIE_VIDEO_LANGUAGE, MOVIE_VIDEO_ORIGINAL, MOVIE_VIDEO_IMAGE };
int movieVideoMode(void);
void movieVideoStageMode(int mode);                            /* sets movie_video without saving */
void movieVideoSetMode(int mode);                              /* saved */
const char* movieVideoImage(int disc);                         /* movie_image<disc>, "" if none */
void movieVideoSetImages(const char* disc1, const char* disc2); /* and mode image; saved */

/* The image the next movie of Disc `disc` (1, 2) plays from under the
 * settings; NULL: the running disc's own. */
const char* movieVideoSource(int disc);

/* The extras' movie viewer: its own caption track (regional.h numbers) in
 * place of cutscene_subtitles while it is open; -1 gives the setting back. */
void movieVideoCaptionTrack(int track);

/* Whether the image's movies differ from the running release's disc of the
 * same number: 1 they differ, 0 they are the same or the image is not one
 * this build can use (another release, not a Xenogears disc), -1 still being
 * read (the first ask starts a background compare; ask again later). */
int movieVideoProbe(const char* path);

/* The video player's movie (regional.c regionalMovieBegin found its clip):
 * Disc `disc`, clip `clip` of `clips` in the movie directory, its first
 * sector and sector count on the running disc. */
void movieVideoBegin(int disc, int clip, int lba, int sectors, int clips);
void movieVideoEnd(void);
/* The drive (drive.c): a read run starts at `lba`; each sector it reads. */
void movieVideoSeek(int lba);
void movieVideoSector(int lba, uint8_t raw[2352]);
#endif
