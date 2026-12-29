/* The camera's wishes in a held moment: the orbit round the target, its
 * limits, the shift in the picture's plane. Who shows in the picture, which
 * of them is meant and how they should stand. XG_PHOTO_VIEW, _HIDE and _POSE. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../photo.h"
#include "test/env.h"

static int checks, failures;
static const char* what = "";
#define CHECK_CONTEXT fprintf(stderr, "%s: ", what)
#include "test/check.h"

#define DEG (3.14159265358979323846 / 180)

static double eye[3], at[3], e[3], a[3];

static int near(double x, double y) { return fabs(x - y) <= 1e-9 * (1 + fabs(x) + fabs(y)); }
static int same(const double p[3], const double q[3]) { return near(p[0], q[0]) && near(p[1], q[1]) && near(p[2], q[2]); }
static double distance(const double p[3], const double q[3]) {
    return hypot(hypot(p[0] - q[0], p[1] - q[1]), p[2] - q[2]);
}
static double height(const double p[3], const double q[3]) {
    return atan2(q[1] - p[1], hypot(p[0] - q[0], p[2] - q[2])) / DEG;
}
static double heading(const double p[3], const double q[3]) { return atan2(p[2] - q[2], p[0] - q[0]) / DEG; }
static double apart(double x, double y) { return fabs(remainder(x - y, 360)); }

/* An eye that looks at (120, -40, 900) from so many degrees round it and
 * above it. */
static void camera(double round, double above, double far) {
    at[0] = 120, at[1] = -40, at[2] = 900;
    eye[0] = at[0] + far * cos(above * DEG) * cos(round * DEG);
    eye[1] = at[1] - far * sin(above * DEG);
    eye[2] = at[2] + far * cos(above * DEG) * sin(round * DEG);
}

static void orbit(PhotoView v) {
    memset(e, 0x55, sizeof e);
    memset(a, 0x55, sizeof a);
    photoOrbit(&v, eye, at, e, a);
    for (int k = 0; k < 3; k++) EXPECT(isfinite(e[k]) && isfinite(a[k]));
}

static void nothingAsked(void) {
    what = "nothing asked";
    for (int above = -90; above <= 90; above += 15) {
        camera(37.3, above, 813.7);
        orbit((PhotoView){0});
        EXPECT(!memcmp(e, eye, sizeof e) && !memcmp(a, at, sizeof a));
        orbit((PhotoView){.distance = 1});
        EXPECT(!memcmp(e, eye, sizeof e) && !memcmp(a, at, sizeof a));
        orbit((PhotoView){NAN, NAN, NAN, NAN, NAN});
        EXPECT(!memcmp(e, eye, sizeof e) && !memcmp(a, at, sizeof a));
        orbit((PhotoView){.turn = INFINITY});
        EXPECT(!memcmp(e, eye, sizeof e) && !memcmp(a, at, sizeof a));
        orbit((PhotoView){.turn = 720});
        EXPECT(!memcmp(e, eye, sizeof e) && !memcmp(a, at, sizeof a));
    }
    /* An eye in its own target has no side to look from. */
    memcpy(eye, at, sizeof eye);
    orbit((PhotoView){30, 20, 2, .2, .1});
    EXPECT(!memcmp(e, eye, sizeof e) && !memcmp(a, at, sizeof a));
}

static void turns(void) {
    what = "turn";
    for (int start = -170; start <= 180; start += 35)
        for (int turn = -180; turn <= 180; turn += 45) {
            camera(start, 28, 1500);
            orbit((PhotoView){turn, 0, 1, 0, 0});
            EXPECT(!memcmp(a, at, sizeof a)); /* the target stays in the middle */
            EXPECT(near(distance(e, a), 1500) && near(height(e, a), 28));
            EXPECT(apart(heading(e, a), start + turn) < 1e-7);
        }
    /* Eight steps are a full circle. */
    camera(12, 40, 700);
    double p[3], start[3];
    memcpy(start, eye, sizeof start);
    for (int i = 0; i < 8; i++) {
        orbit((PhotoView){.turn = 45});
        memcpy(p, eye, sizeof p);
        memcpy(eye, e, sizeof eye);
        EXPECT(distance(p, eye) > 100);
    }
    EXPECT(same(eye, start));
}

static void limits(void) {
    static const double tilts[] = {-1000, -200, -60, -38.5, -10, 5, 44, 56.5, 90, 1000, INFINITY, -INFINITY};
    what = "tilt and distance";
    for (size_t i = 0; i < sizeof tilts / sizeof *tilts; i++) {
        camera(-71, 28.5, 640);
        orbit((PhotoView){20, tilts[i], 1, 0, 0});
        double want = fmin(85, fmax(-10, 28.5 + tilts[i]));
        EXPECT(!memcmp(a, at, sizeof a) && near(height(e, a), want) && near(distance(e, a), 640));
        EXPECT(apart(heading(e, a), -51) < 1e-7);
    }
    static const double times[] = {-3, 0.01, 0.15, 0.6, 2.5, 2.6, 1e9, INFINITY};
    for (size_t i = 0; i < sizeof times / sizeof *times; i++) {
        camera(-71, 28.5, 640);
        orbit((PhotoView){0, 0, times[i], 0, 0});
        EXPECT(!memcmp(a, at, sizeof a) && near(distance(e, a), 640 * fmin(2.5, fmax(0.15, times[i]))));
        EXPECT(near(height(e, a), 28.5));
    }
    /* A shot from outside the range stays there until it is tilted, and then
     * goes only towards the range. */
    what = "outside the range";
    camera(10, -35, 500);
    orbit((PhotoView){90, 0, 1, 0, 0});
    EXPECT(near(height(e, a), -35));
    orbit((PhotoView){90, -20, 1, 0, 0});
    EXPECT(near(height(e, a), -35));
    orbit((PhotoView){0, 40, 1, 0, 0});
    EXPECT(near(height(e, a), 5));
    camera(10, 89, 500);
    orbit((PhotoView){0, 5, 1, 0, 0});
    EXPECT(near(height(e, a), 89));
    orbit((PhotoView){0, -30, 1, 0, 0});
    EXPECT(near(height(e, a), 59));
    /* Straight above its target: any side will do, but it has to be one. */
    at[0] = at[1] = at[2] = eye[0] = eye[2] = 0;
    eye[1] = -800;
    orbit((PhotoView){0, -30, 1, 0, 0});
    EXPECT(near(height(e, a), 60) && near(distance(e, a), 800) && !memcmp(a, at, sizeof a));
}

static void shift(void) {
    what = "shift";
    /* Looking along +z with y down, as the PlayStation's screen has it. */
    at[0] = at[1] = 0, at[2] = 1000;
    eye[0] = eye[1] = eye[2] = 0;
    orbit((PhotoView){0, 0, 1, .25, 0});
    EXPECT(near(e[0], 250) && near(e[1], 0) && fabs(e[2]) < 1e-9);
    EXPECT(near(a[0], 250) && near(a[1], 0) && near(a[2], 1000));
    orbit((PhotoView){0, 0, 1, 0, .1});
    EXPECT(fabs(e[0]) < 1e-9 && near(e[1], -100) && near(a[1], -100) && near(a[2], 1000));
    for (int above = -5; above <= 80; above += 17)
        for (int side = -1; side <= 1; side += 2) {
            camera(200, above, 900);
            double view[3], move[3];
            orbit((PhotoView){30, 2, 2, side * 9.0, side * .3});
            for (int k = 0; k < 3; k++) {
                view[k] = a[k] - e[k];
                move[k] = a[k] - at[k];
            }
            EXPECT(near(distance(e, a), 1800) && near(height(e, a), above + 2));
            EXPECT(fabs(view[0] * move[0] + view[1] * move[1] + view[2] * move[2]) < 1e-5); /* in the picture's plane */
            EXPECT(near(hypot(hypot(move[0], move[1]), move[2]), 1800 * hypot(.5, .3)));
            EXPECT(move[1] * side < 0); /* up is up */
        }
}

static void wishes(void) {
    what = "wishes";
    photoWishes(0);
    EXPECT(!photoMoved() && photoView()->distance == 1 && photoHide() == PHOTO_HIDE_NONE);
    EXPECT(!photoFree() && !photoCanTurn() && !photoStepAllowed(-1) && !photoStepAllowed(1));
    photoAllow(0, 1, 0);
    EXPECT(!photoFree() && photoCanTurn() && photoStepAllowed(-1) && !photoStepAllowed(1));
    photoAllow(0, 0, 1);
    EXPECT(photoCanTurn() && !photoStepAllowed(-1) && photoStepAllowed(1));
    photoAllow(1, 0, 0);
    EXPECT(photoFree() && photoCanTurn() && photoStepAllowed(-1) && photoStepAllowed(1));

    /* The player leans on the stick: the wish stops where the picture does,
     * so that it comes back at once. */
    camera(0, 30, 400);
    EXPECT(!photoLook(eye, at, e, a) && !memcmp(e, eye, sizeof e) && !memcmp(a, at, sizeof a));
    for (int i = 0; i < 300; i++) {
        PhotoView v = *photoView();
        v.tilt += 1;
        v.distance *= 1.05;
        v.right -= .01;
        photoSetView(&v);
    }
    EXPECT(near(photoView()->tilt, 55) && photoView()->distance == 2.5 && photoView()->right == -.5);
    EXPECT(photoLook(eye, at, e, a) && near(height(e, a), 85));
    photoRange(-5, 5, .5, 2);
    EXPECT(photoView()->tilt == 5 && photoView()->distance == 2);
    photoSetView(NULL);
    EXPECT(!photoMoved());
    photoSetHide(PHOTO_HIDE_ALL);
    EXPECT(photoHide() == PHOTO_HIDE_ALL);
    photoSetHide(77);
    EXPECT(photoHide() == PHOTO_HIDE_NONE);
    photoSetHide(PHOTO_HIDE_PARTY);
    photoWishes(0); /* the next held moment */
    EXPECT(photoHide() == PHOTO_HIDE_NONE && !photoCanTurn());
}

static void script(const char* view, const char* who, PhotoView want, int hide) {
    what = view;
    EXPECT(!testSetEnv("XG_PHOTO_VIEW", view) && !testSetEnv("XG_PHOTO_HIDE", who));
    photoWishes(1);
    const PhotoView* v = photoView();
    EXPECT(near(v->turn, want.turn) && near(v->tilt, want.tilt) && near(v->distance, want.distance));
    EXPECT(near(v->right, want.right) && near(v->up, want.up) && photoHide() == hide);
    photoWishes(0); /* never the player's */
    EXPECT(!photoMoved() && photoHide() == PHOTO_HIDE_NONE);
}

/* Seen from 500 away: at that depth a unit is a pixel. */
static const PhotoLens lens = {160, 112, 500, -50, -8, 370, 232};

static void stand(int id, double x, double y, double z, double tall) {
    double feet[3] = {x, y, z}, head[3] = {x, y - tall, z};
    photoFigureAdd((PhotoFigure){.id = id}, feet, head);
}
static int placeOf(int id) {
    for (int i = 0; i < photoFigures(); i++)
        if (photoFigure(i)->id == id) return i;
    return -1;
}

static void figures(void) {
    what = "figures";
    photoWishes(0);
    EXPECT(!photoFigures() && !photoFigure(0) && photoFigureAt(160, 112) == -1 && photoChosen() == -1);
    photoFiguresBegin(&lens);
    stand(1, 100, 50, 500, 60);
    stand(2, -200, 100, 1000, 80);
    stand(3, 0, 0, 250, 20);
    stand(4, 10, 0, -500, 20); /* behind the camera */
    stand(5, 10, 0, 0, 20);
    photoFigureAdd((PhotoFigure){.id = 6}, (double[]){10, 0, 5}, (double[]){10, -60, -5}); /* the camera is inside */
    EXPECT(photoFigures() == 3 && placeOf(2) == 0 && placeOf(3) == 1 && placeOf(1) == 2 && !photoFigure(-1) && !photoFigure(3));
    EXPECT(photoFigure(2)->feet.x == 260 && photoFigure(2)->feet.y == 162 && photoFigure(2)->head.y == 102);
    EXPECT(photoFigure(0)->feet.x == 60 && photoFigure(0)->feet.y == 162 && photoFigure(0)->head.y == 122);
    /* A quarter of the height to each side counts as the figure. */
    static const struct { double x, y; int in; } edges[] = {
        {-226, 0, 0}, {-224, 0, 1}, {226, 0, 0}, {224, 0, 1}, /* 160 - 210 = -50, 160 + 210 = 370; half is 15 */
        {0, -121, 0}, {0, -119, 1}, {0, 181, 0}, {0, 179, 1}, /* 112 - 120 = -8, and 112 + 120 = 232 for the head */
    };
    for (size_t i = 0; i < sizeof edges / sizeof *edges; i++) {
        photoFiguresBegin(&lens);
        stand(1, edges[i].x, edges[i].y, 500, 60);
        EXPECTF(photoFigures() == edges[i].in, "%g,%g", edges[i].x, edges[i].y);
    }
    /* A crowd: those farthest to the right don't fit. */
    photoFiguresBegin(&lens);
    for (int i = 0; i < 40; i++) stand(i, i * 7 % 40 * 5 - 100, 50, 500, 60);
    EXPECT(photoFigures() == PHOTO_FIGURES);
    for (int i = 0; i < photoFigures(); i++) EXPECT(photoFigure(i)->id * 7 % 40 == i);
}

static void choice(void) {
    what = "choice";
    photoWishes(0);
    photoFiguresBegin(&lens);
    stand(8, -60, 50, 500, 60); /* 100 across, from 102 down to 162 */
    stand(9, -20, 50, 500, 60);
    EXPECT(photoFigureAt(100, 130) == 0 && photoFigureAt(119, 130) == 0 && photoFigureAt(121, 130) == 1);
    EXPECT(photoFigureAt(100 - 26, 130) == 0 && photoFigureAt(100 - 28, 130) == -1); /* half its width and a finger's */
    EXPECT(photoFigureAt(100, 102 - 26) == 0 && photoFigureAt(100, 102 - 28) == -1);
    EXPECT(photoFigureAt(140, 162 + 26) == 1 && photoFigureAt(140, 162 + 28) == -1);
    photoChoose(1);
    EXPECT(photoChosen() == 1);
    /* The camera goes round: the same one is meant, at another place, or
     * nobody while it can't be seen. */
    photoFiguresBegin(&lens);
    EXPECT(photoChosen() == -1);
    stand(9, -20, 50, 500, 60);
    stand(8, 60, 50, 500, 60);
    EXPECT(photoChosen() == 0);
    photoFiguresBegin(&lens);
    stand(8, 60, 50, 500, 60);
    EXPECT(photoChosen() == -1);
    photoChoose(0);
    EXPECT(photoChosen() == 0);
    photoChoose(1); /* nobody there */
    EXPECT(photoChosen() == -1);
    photoChoose(0);
    photoChoose(-1);
    EXPECT(photoChosen() == -1);
    photoChoose(0);
    photoWishes(0); /* the next held moment */
    EXPECT(!photoFigures());
    photoFiguresBegin(&lens);
    stand(8, 60, 50, 500, 60);
    EXPECT(photoChosen() == -1);
}

static int asPosed(int id, int turn, int pose, int mirrored) {
    PhotoPose p = photoPose(id);
    return p.turn == turn && p.pose == pose && p.mirrored == mirrored;
}

static void poses(void) {
    what = "poses";
    photoWishes(0);
    EXPECT(asPosed(0, 0, 0, 0));
    EXPECT(photoSetPose(3, (PhotoPose){.turn = 9}) && asPosed(3, 1, 0, 0) && asPosed(0, 0, 0, 0));
    EXPECT(photoSetPose(3, (PhotoPose){.turn = -1, .mirrored = 1}) && asPosed(3, 7, 0, 0));
    EXPECT(photoSetPose(3, (PhotoPose){.pose = 12, .mirrored = 5}) && asPosed(3, 0, 12, 1));
    EXPECT(photoSetPose(3, (PhotoPose){.pose = -2}) && asPosed(3, 0, 0, 0));
    /* No more than so many at once. One that is posed can change, and one
     * that goes back to normal makes room. */
    for (int i = 0; i < PHOTO_POSED; i++) EXPECT(photoSetPose(100 + i, (PhotoPose){.turn = 1, .pose = i + 1}));
    EXPECT(!photoSetPose(3, (PhotoPose){.turn = 1}) && asPosed(3, 0, 0, 0));
    EXPECT(photoSetPose(3, (PhotoPose){0}));
    EXPECT(photoSetPose(104, (PhotoPose){.pose = 50}) && asPosed(104, 0, 50, 0));
    EXPECT(photoSetPose(100, (PhotoPose){0}) && asPosed(100, 0, 0, 0));
    EXPECT(photoSetPose(3, (PhotoPose){.turn = 1}) && asPosed(3, 1, 0, 0));
    for (int i = 1; i < PHOTO_POSED; i++) EXPECT(i == 4 || asPosed(100 + i, 1, i + 1, 0));
    photoWishes(0);
    for (int i = 0; i < PHOTO_POSED; i++) EXPECT(asPosed(100 + i, 0, 0, 0));
    EXPECT(asPosed(3, 0, 0, 0));
}

static void everyone(const char* asked, int turn, int pose, int mirrored) {
    what = asked;
    EXPECT(!testSetEnv("XG_PHOTO_POSE", asked));
    photoWishes(1);
    EXPECT(asPosed(0, turn, pose, mirrored) && asPosed(99, turn, pose, mirrored));
    photoSetPose(5, (PhotoPose){.turn = 3});
    EXPECT(asPosed(5, 3, 0, 0) && asPosed(6, turn, pose, mirrored));
    photoWishes(0); /* never the player's */
    EXPECT(asPosed(0, 0, 0, 0) && asPosed(5, 0, 0, 0));
}

int main(void) {
    nothingAsked();
    turns();
    limits();
    shift();
    wishes();
    PhotoView none = {.distance = 1};
    script("90,-10,0.5", "party", (PhotoView){90, -10, .5, 0, 0}, PHOTO_HIDE_PARTY);
    script("-45,20,2,0.1,-0.2", "All ", (PhotoView){-45, 20, 2, .1, -.2}, PHOTO_HIDE_ALL);
    script("450,0,99,7,-7", "nobody", (PhotoView){90, 0, 2.5, .5, -.5}, PHOTO_HIDE_NONE);
    script("nan,nan,nan", "", none, PHOTO_HIDE_NONE);
    script("90", "party", none, PHOTO_HIDE_PARTY);
    script("90,1", "party", none, PHOTO_HIDE_PARTY);
    script("90,1,2,3", "party", none, PHOTO_HIDE_PARTY);
    script("90,1,2x", "party", none, PHOTO_HIDE_PARTY);
    script("east", "", none, PHOTO_HIDE_NONE);
    script("", "all", none, PHOTO_HIDE_ALL);
    figures();
    choice();
    poses();
    everyone("2,5", 2, 5, 0);
    everyone("2,5,1", 2, 5, 1);
    everyone("-1,0", 7, 0, 0);
    everyone("3", 0, 0, 0);
    everyone("3,", 0, 0, 0);
    everyone("3,4x", 0, 0, 0);
    everyone("1,2,1,4", 0, 0, 0);
    everyone("", 0, 0, 0);
    printf("photoviewtest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
