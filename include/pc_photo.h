#ifndef PC_PHOTO_H
#define PC_PHOTO_H

#ifdef PLATFORM_PC
#include <psyq.h> /* the including engine's DISPENV */

enum { PC_PHOTO_ROOM, PC_PHOTO_BATTLE, PC_PHOTO_WORLDMAP };

/* In a Gear's m4A_flags, a bit the game never reads. In a photo picture: this
 * Gear was turned, don't draw it halfway between two steps (gearpose.c). */
#define PC_PHOTO_GEAR_TURNED 0x8000

/* Between frames. A 1 asks for one picture, starting here. Finish it with
 * the display environment for the buffer just drawn (which need not be the
 * one on screen). That call never returns during a photo. After the last
 * picture the original frame starts here again with a 0. */
int pcPhotoPoint(int kind);
void pcPhotoDrawn(DISPENV* shows);
int pcPhotoDrawing(void);
void pcPhotoFieldHide(void);
int pcPhotoFieldPainted(void);
/* The figures as they were asked to stand (photo_figure.h). A Gear's turn is
 * added to its first bone, which the next call makes the matrices from. */
void pcPhotoFieldPose(void);
void pcPhotoFieldGears(void);
void pcPhotoFieldShown(void); /* once they are drawn: tell who shows */
/* Apply the room's limits. A 1 asks for a new matrix from these points. */
int pcPhotoFieldView(VECTOR* eye, VECTOR* at, int enhanced);

struct SpriteActorCore;
void pcPhotoBattleGears(void);
void pcPhotoBattleFigures(void);
int pcPhotoBattleHide(const struct SpriteActorCore* actor);
void pcPhotoBattleShown(void);
void pcPhotoBattleTrim(void);

/* World map. Choose sprite sides before the upload, then borrow the view
 * and visibility only for the ground or flight scene's drawing. */
typedef struct {
    SVECTOR rotation, eye, target;
    VECTOR up;
    MATRIX matrix;
    u64 figures, models[2];
} PcPhotoWorld;
void pcPhotoWorldSprites(void);
void pcPhotoWorldBegin(PcPhotoWorld* saved);
int pcPhotoWorldFocus(void);
int pcPhotoWorldFirstPersonHide(s32 index);
void pcPhotoWorldEnd(const PcPhotoWorld* saved);
#endif

#endif
