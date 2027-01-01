#ifndef PC_CAMERA_H
#define PC_CAMERA_H
/* PC-only free field camera (port/src/system/freecam.c): the Enhanced engine's
 * updateAllEntities hands it the eye and target the game chose for this frame, after
 * its interpolation and shake, just before the camera matrix is built. */
#include <common.h> /* <>: the including engine's own (engine/include forwards here) */
#include <psyq.h>
void pcFieldCamera(VECTOR* eye, VECTOR* at);
/* The battle camera (port/src/system/battlecam.c), both engines. Step once per
 * frame. View can then be called for either the game eye or a halfway eye. */
int pcBattleCameraMode(void);
void pcBattleCameraSetMode(int mode);
int pcBattleCameraShown(void);
u16 pcBattleCameraButtons(u16 pressed);
void pcBattleCameraReset(void);
void pcBattleCameraStep(int mode, int arena);
/* 1 replaces both points for drawing. 0 leaves the outputs untouched. */
int pcBattleCameraView(const SVECTOR* eye, const SVECTOR* at, SVECTOR* outEye, SVECTOR* outAt);
/* Double-precision orbit/tilt/zoom + photo view and GTE shadow view offset for
 * subpixel-smooth battle rendering (Enhanced display copy; native matrix unchanged). */
int pcBattleCameraViewPrecise(const double inEye[3], const double inAt[3], double outEye[3], double outAt[3]);
int pcBattleViewOffset(double viewOff[3], const MATRIX* m, const double eye[3], const double at[3],
                       const SVECTOR* up, const SVECTOR* offset);
int pcBattleCameraPhotoTurn(void); /* both turns together, in 4096ths, for the photo's sprites */
/* Keep the game's matrix just before drawing with the player's. End exchanges
 * the drawn matrix for the kept one before scripts run. Drawn still has the
 * player's matrix for post-processing until the next Step. */
void pcBattleCameraKeep(const MATRIX* game);
int pcBattleCameraEnd(MATRIX* view);
const MATRIX* pcBattleCameraDrawn(void);
int pcBattleCameraMirrored(void);
int pcBattleCameraSoundDepth(const MATRIX* shadow, s16 scale, s16 x, s16 z, int divider, int drawn);
/* Enhanced first-person view. Only navigation changes the heading used for movement. */
int pcFirstPersonEnabled(void);
void pcFirstPersonSet(int on);
int pcFirstPersonNavigation(void);
void pcFirstPersonNavigationSet(int on);
s16 pcFirstPersonMovementHeading(s16 game);
void pcFirstPersonWorldFrame(int leader, s16 facing, int moving, int followBearing);
void pcFirstPersonWorldAngles(SVECTOR* view);
int pcFirstPersonToggle(void); /* returns whether the shortcut was handled */
void pcFirstPersonEnd(void);
int pcFirstPersonWanted(void);
int pcFirstPersonActive(void);
int pcFirstPersonFixedRoom(int field);
void pcFirstPersonMouse(float dx, float dy);
int pcFirstPersonView(VECTOR* eye, VECTOR* at, s16* spriteHeading, int playerControl);
/* Draw the field's interpolated turn on its arc. dx,dz are the whole native
 * step of the eye relative to the target, k/n the part already taken. */
void pcFieldDrawOrbit(VECTOR* eye, const VECTOR* at, double dx, double dz, int k, int n);
/* The field's drawn view at the eye's and target's full precision (lookAtDivided's math without
 * its whole-unit steps): 1 with m filled and a precise translation in exactT that keeps the
 * target centred, or 0 to draw the game's own (XG_PRECISE_CAMERA=0, or a view lookAtDivided could not
 * build either). The Enhanced field draws with it and decides with the game's
 * (f_80072140.c updateFieldEntitiesForView). */
int pcFieldLookAtPrecise(MATRIX* m, double exactT[3], const VECTOR* eye, const VECTOR* at, const VECTOR* up);
/* The 60 Hz field's regular object transform before its two rounds of
 * fixed-point truncation. The delta is for the GTE's display copy alone. */
int pcFieldObjectView(double view[3][4], const MATRIX* world, const VECTOR* eye, const VECTOR* at, const VECTOR* up);
void pcFieldObjectDelta(double delta[3][4], const double view[3][4], const MATRIX* object, const MATRIX* projected);
int pcFreeCameraEnabled(void);  /* settings.ini free_camera (or XG_FREECAM) */
void pcFreeCameraSet(int on);
/* Whether the free camera shows this frame (its blend with the game's camera above zero). */
int pcFreeCameraActive(void);
/* The world map's free camera (port/src/system/freecam.c): input once a frame, the turn to add to
 * the world camera's target heading, and the drawn pitch and distance from the game's. */
void pcWorldCameraResetHeading(void); /* the game chose a new absolute heading */
void pcWorldCameraFrame(void);
int pcWorldCameraTurn(void);
int pcWorldCameraActive(void);
s16 pcWorldCameraPitch(s16 game);
s32 pcWorldCameraDistance(s32 game);
double pcWorldCameraPitchPrecise(double game);
double pcWorldCameraDistancePrecise(double game);
int pcWorldViewOffsetMode1(double viewOff[3], const MATRIX* m, double pitch, double yaw, double roll,
                           double distUnits, const double eye[3], const double at[3]);
int pcWorldViewOffsetMode2(double viewOff[3], const MATRIX* m, const double eye[3], const double at[3],
                           const SVECTOR* up);
/* Phase 2b, the scenery between the free camera and the party, drawn half transparent:
 * renderObjects sets pcSceneryScope while it submits the room's meshes (the main ordering
 * table, not the ground's) so port/src/game/main/render.c records their primitives; then
 * pcSceneryFade fades those overlapping the tracked actor's screen box (feet and head as
 * projected, the feet's OT index) and nearer the camera than it. */
extern int pcSceneryScope;
void pcSceneryReset(void);
void pcSceneryFade(int feetX, int feetY, int headX, int headY, int ot);
#endif
