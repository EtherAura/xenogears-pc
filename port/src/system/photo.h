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
void battlecamHold(int put);
void sceneHold(int put);
void hiresHold(int put);
void wideHold(int put);
void gp0Hold(int put);

/* ---- what is asked of the held moment (photo_view.c) ---------------------
 *
 * Whoever moves the camera writes the wishes between two pictures, the code
 * that draws one reads them. They live as long as the held moment: the next
 * one starts with the player's own view and everybody in it. */

/* From where, compared with the view the player had. Turn and tilt are in
 * degrees: turn adds to the eye's atan2(z, x) round its target, tilt raises
 * the eye (the game's y points down). distance is a factor. right and up move
 * eye and target together in the picture's plane, as shares of the distance:
 * the scene moves the other way. A distance of 0 counts as 1, so all zero is
 * the player's view too. */
typedef struct {
    double turn, tilt, distance, right, up;
} PhotoView;

#define PHOTO_NEAREST 0.15 /* times the player's distance, where a place has no limits of its own */
#define PHOTO_FARTHEST 2.5

const PhotoView* photoView(void);
void photoSetView(const PhotoView* view); /* held to the last picture's range. NULL: the player's own */
int photoMoved(void);                     /* 0: draw the frame as the game would */

/* The drawing side, once in each photo picture. Look applies the wishes to
 * the eye and target the player had (any unit, all three axes the same) and
 * holds them to a range that fits: the eye from 10 degrees below the level to
 * 85 above. Nothing asked gives the same numbers, bit for bit, and 0. A place
 * that builds its view another way sets the range itself, in degrees of tilt
 * and times the distance, and reads photoView(). */
int photoLook(const double eye[3], const double at[3], double outEye[3], double outAt[3]);
void photoRange(double tiltLow, double tiltHigh, double nearest, double farthest);
void photoOrbit(const PhotoView* view, const double eye[3], const double at[3], double outEye[3], double outAt[3]);

/* What the view may do here, told by each photo picture: anything (the
 * Enhanced engine), or a step of 45 degrees to the left (turn - 45) and to the
 * right (turn + 45) where the game itself lets the player turn. A step that
 * was asked for and isn't allowed is taken back with photoSetView(). */
void photoAllow(int free, int left, int right);
int photoFree(void);
int photoStepAllowed(int direction); /* -1 left, 1 right */
int photoCanTurn(void);

enum { PHOTO_HIDE_NONE, PHOTO_HIDE_PARTY, PHOTO_HIDE_ALL };
int photoHide(void);
void photoSetHide(int who);

/* The figures in the picture. Each photo picture tells who shows in it, the
 * panel chooses one and says how it should stand, and the next picture draws
 * it that way. A figure goes by the number its place has for it (id), the
 * same in all pictures of the moment. Points are pixels of the game's
 * picture, below 0 and beyond its size in a wide picture's margins. */
#define PHOTO_FIGURES 32
#define PHOTO_POSED 16

typedef struct {
    double x, y, distance;           /* the projection's middle in the picture, and its distance */
    double left, top, right, bottom; /* what can be seen of the picture */
} PhotoLens;
typedef struct {
    float x, y;
} PhotoPoint;
/* Where a person's drawings are (photo_sheet.c): the sheet in the game's
 * memory, and the places in video memory that it uses. */
typedef struct {
    const unsigned char* data;
    int x, y, clutX, clutY;
    int blend;           /* of the parts that say nothing about it, 0 for none */
    int hidden;          /* a bit for each group of parts that is left out now */
    int layered;         /* the higher groups stand in front */
    const short* pages;  /* x and y of the pages where its texels are. NULL: from x on */
    const short* shared; /* and of those that all sheets share */
    int flipY;           /* the actor turns every drawing upside down */
} PhotoSheet;
typedef struct {
    int id;
    int gear;  /* a model: it can be turned, but nothing was drawn of it */
    int sides; /* 2, 4 or 8. 0: it can't be turned */
    int poses; /* the drawings of it, counted from 1 */
    int own, ownMirrored; /* the drawing that it has without a pose */
    PhotoSheet sheet;
    PhotoPoint feet, head;
} PhotoFigure;

/* The drawing side. Frame records the drawing before the sprite upload.
 * Begin forgets the last picture's list. Add takes the feet and head as
 * the camera sees them (right, down, away) and leaves out whoever is
 * behind it or outside the picture. */
void photoFigureFrame(int id, int drawing, int mirrored, int flipY);
void photoFiguresBegin(const PhotoLens* lens);
void photoFigureAdd(PhotoFigure figure, const double feet[3], const double head[3]);

int photoFigures(void);
const PhotoFigure* photoFigure(int place); /* counted from the left, from 0. NULL: nobody there */
int photoFigureAt(double x, double y);     /* the place of whoever stands nearest to this point, or -1 */
int photoChosen(void);                     /* the place of the chosen one. -1: nobody, or out of the picture for now */
void photoChoose(int place);

/* How a figure should stand. All zero: as the game has it. */
typedef struct {
    int turn;     /* eighths of a turn from where it looks, 0 to 7 */
    int pose;     /* one of its drawings, from 1 */
    int mirrored; /* that drawing's other side */
} PhotoPose;
PhotoPose photoPose(int id);
int photoSetPose(int id, PhotoPose pose); /* 0: PHOTO_POSED others are posed already */
void photoFigureOwn(int id, int drawing, int mirrored); /* before a pose takes this one's place */

void photoWishes(int scripted); /* photo.c, at the start of a held moment: nothing asked, or XG_PHOTO_VIEW, _HIDE and _POSE */

/* ---- the player's way in and out ----------------------------------------- */

int photoModeOn(void); /* the setting photo_mode, off at first (photo_mode.c) */
void photoModeSet(int on);

/* The picture on the screen, without panel and notes, into the pictures
 * folder (photo_take.c). 0: not now (one is still being made). */
int photoTake(void);
int photoTaking(void); /* another draw for the file, then one for the screen */
int photoSize(void);   /* 1 (screen size), 2 or 4 */
void photoSetSize(int times);
int photoScreenOnly(void); /* a shader preset is in use */

/* Between photo_take.c and the host on its stack in photo.c. Enlarge asks
 * for a draw off screen. Capture takes the finished picture (0: failed). */
int photoEnlarge(int times);
int photoCapture(int times);

#ifdef __cplusplus
}
#endif

#endif
