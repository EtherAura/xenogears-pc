/* What is asked of a held moment, and what the place it was held in allows
 * (photo.h). Whoever moves the camera writes here between two pictures, the
 * code that draws one reads it. Nothing in here knows the game's types. */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "env.h"
#include "photo.h"

#define DEG (3.14159265358979323846 / 180)
#define TILT_LOW (-10.0) /* degrees above the level that the eye may reach */
#define TILT_HIGH 85.0
#define SHIFT_MOST 0.5

static PhotoView view = {.distance = 1};
static int hidden;
static struct {
    int free, left, right;
} may;
static double tiltLow = -180, tiltHigh = 180, nearest = PHOTO_NEAREST, farthest = PHOTO_FARTHEST;

static double within(double v, double lo, double hi) {
    return v < lo ? lo : v > hi ? hi : v;
}

/* A value that is no number asks for nothing. */
static PhotoView held(const PhotoView* v, double low, double high, double least, double most) {
    return (PhotoView){
        .turn = isfinite(v->turn) ? remainder(v->turn, 360) : 0,
        .tilt = isnan(v->tilt) ? 0 : within(v->tilt, low, high),
        .distance = isnan(v->distance) || v->distance == 0 ? 1 : within(v->distance, least, most),
        .right = isnan(v->right) ? 0 : within(v->right, -SHIFT_MOST, SHIFT_MOST),
        .up = isnan(v->up) ? 0 : within(v->up, -SHIFT_MOST, SHIFT_MOST),
    };
}

static int asked(const PhotoView* v) {
    return v->turn || v->tilt || v->distance != 1 || v->right || v->up;
}

/* The eye's height above the level as seen from the target, in degrees.
 * The game's y points down. */
static double elevation(const double eye[3], const double at[3]) {
    return atan2(at[1] - eye[1], hypot(eye[0] - at[0], eye[2] - at[2])) / DEG;
}

/* A game camera that already stands outside the range keeps its own height
 * until the player tilts it, and then only towards the range. */
static double lowest(double height) { return fmin(0, TILT_LOW - height); }
static double highest(double height) { return fmax(0, TILT_HIGH - height); }

void photoOrbit(const PhotoView* wish, const double eye[3], const double at[3], double outEye[3], double outAt[3]) {
    double height = elevation(eye, at);
    PhotoView v = held(wish, lowest(height), highest(height), PHOTO_NEAREST, PHOTO_FARTHEST);
    double x = eye[0] - at[0], y = eye[1] - at[1], z = eye[2] - at[2];
    double level = hypot(x, z), distance = hypot(level, y);
    double e[3], a[3];
    memcpy(e, eye, sizeof e);
    memcpy(a, at, sizeof a);
    if (asked(&v) && distance > 0 && isfinite(distance)) {
        double heading = atan2(z, x) + v.turn * DEG, pitch = (height + v.tilt) * DEG;
        double c = cos(heading), s = sin(heading), out = cos(pitch), rise = sin(pitch);
        distance *= v.distance;
        /* The picture's right and up, for an eye that looks along
         * -(out * c, -rise, out * s) with y down (as lookAtDivided has it). */
        double right[3] = {-s, 0, c};
        double up[3] = {-rise * c, -out, -rise * s};
        for (int k = 0; k < 3; k++) a[k] += distance * (v.right * right[k] + v.up * up[k]);
        e[0] = a[0] + distance * out * c;
        e[1] = a[1] - distance * rise;
        e[2] = a[2] + distance * out * s;
    }
    memcpy(outEye, e, sizeof e);
    memcpy(outAt, a, sizeof a);
}

const PhotoView* photoView(void) { return &view; }

void photoSetView(const PhotoView* v) {
    view = v ? held(v, tiltLow, tiltHigh, nearest, farthest) : (PhotoView){.distance = 1};
}

int photoMoved(void) { return asked(&view); }

void photoRange(double low, double high, double least, double most) {
    tiltLow = low;
    tiltHigh = high;
    nearest = least;
    farthest = most;
    photoSetView(&view);
}

int photoLook(const double eye[3], const double at[3], double outEye[3], double outAt[3]) {
    double height = elevation(eye, at);
    photoRange(lowest(height), highest(height), PHOTO_NEAREST, PHOTO_FARTHEST);
    photoOrbit(&view, eye, at, outEye, outAt);
    return photoMoved();
}

void photoAllow(int free, int left, int right) {
    may.free = free;
    may.left = left;
    may.right = right;
}

int photoFree(void) { return may.free; }
int photoStepAllowed(int direction) { return may.free || (direction < 0 ? may.left : may.right); }
int photoCanTurn(void) { return may.free || may.left || may.right; }

int photoHide(void) { return hidden; }
void photoSetHide(int who) { hidden = who == PHOTO_HIDE_PARTY || who == PHOTO_HIDE_ALL ? who : PHOTO_HIDE_NONE; }

typedef struct {
    unsigned picture;
    int drawing, mirrored, flipY;
} FigureFrame;

static struct {
    PhotoLens lens;
    int count;
    PhotoFigure at[PHOTO_FIGURES]; /* from left to right */
    unsigned picture;
    FigureFrame frame[256]; /* before culling, by field actor number, map task or battle slot */
} figures;
static struct {
    int id;
    PhotoPose pose;
    int own, ownMirrored;
} posed[PHOTO_POSED];
static int posedCount;
static PhotoPose everyone; /* XG_PHOTO_POSE: for whoever has no pose of their own */
static int chosen = -1;    /* an id: it holds while the camera looks elsewhere */

static FigureFrame* frameAt(int id) {
    return (unsigned)id < sizeof figures.frame / sizeof *figures.frame ? &figures.frame[id] : NULL;
}

/* All three places prepare the sprites before Begin. A sprite that never
 * makes it into that picture mustn't supply a later one's drawing. */
void photoFigureFrame(int id, int drawing, int mirrored, int flipY) {
    FigureFrame* frame = frameAt(id);
    if (frame) *frame = (FigureFrame){figures.picture + 1, drawing, mirrored, flipY};
}

void photoFiguresBegin(const PhotoLens* lens) {
    figures.picture++;
    figures.lens = *lens;
    figures.count = 0;
}

static PhotoPoint seen(const double p[3]) {
    double k = figures.lens.distance / p[2];
    return (PhotoPoint){(float)(figures.lens.x + p[0] * k), (float)(figures.lens.y + p[1] * k)};
}

/* Half of a figure's width, near enough for the drawings and the Gears. */
static double halfWidth(const PhotoFigure* f) { return hypot(f->head.x - f->feet.x, f->head.y - f->feet.y) / 4; }

static int posedAt(int id) {
    int i = 0;
    while (i < posedCount && posed[i].id != id) i++;
    return i;
}

void photoFigureAdd(PhotoFigure f, const double feet[3], const double head[3]) {
    const PhotoLens* lens = &figures.lens;
    const FigureFrame* frame = frameAt(f.id);
    if (f.poses && frame && frame->picture == figures.picture) {
        f.own = frame->drawing;
        f.ownMirrored = frame->mirrored;
        f.sheet.flipY = frame->flipY;
    }
    if (!(feet[2] > 0) || !(head[2] > 0)) return;
    f.feet = seen(feet);
    f.head = seen(head);
    double half = halfWidth(&f);
    if (fmax(f.feet.x, f.head.x) + half <= lens->left || fmin(f.feet.x, f.head.x) - half >= lens->right ||
        fmax(f.feet.y, f.head.y) <= lens->top || fmin(f.feet.y, f.head.y) >= lens->bottom) return;
    int i = posedAt(f.id);
    if (i < posedCount && posed[i].pose.pose) {
        f.own = posed[i].own;
        f.ownMirrored = posed[i].ownMirrored;
    }
    i = figures.count;
    while (i > 0 && figures.at[i - 1].feet.x > f.feet.x) i--;
    if (i == PHOTO_FIGURES) return;
    if (figures.count < PHOTO_FIGURES) figures.count++;
    memmove(&figures.at[i + 1], &figures.at[i], (size_t)(figures.count - 1 - i) * sizeof *figures.at);
    figures.at[i] = f;
}

int photoFigures(void) { return figures.count; }
const PhotoFigure* photoFigure(int place) { return place >= 0 && place < figures.count ? &figures.at[place] : NULL; }

int photoFigureAt(double x, double y) {
    int best = -1;
    double least = 0;
    for (int i = 0; i < figures.count; i++) {
        const PhotoFigure* f = &figures.at[i];
        double dx = f->head.x - f->feet.x, dy = f->head.y - f->feet.y, length = dx * dx + dy * dy;
        double along = length > 0 ? within(((x - f->feet.x) * dx + (y - f->feet.y) * dy) / length, 0, 1) : 0;
        double off = hypot(x - f->feet.x - along * dx, y - f->feet.y - along * dy);
        if (off > halfWidth(f) + 12 || (best >= 0 && off >= least)) continue; /* 12: a finger's width */
        best = i;
        least = off;
    }
    return best;
}

int photoChosen(void) {
    for (int i = 0; i < figures.count; i++)
        if (figures.at[i].id == chosen) return i;
    return -1;
}

void photoChoose(int place) {
    const PhotoFigure* f = photoFigure(place);
    chosen = f ? f->id : -1;
}

PhotoPose photoPose(int id) {
    int i = posedAt(id);
    return i < posedCount ? posed[i].pose : everyone;
}

int photoSetPose(int id, PhotoPose pose) {
    int i = posedAt(id);
    pose.turn &= 7;
    pose.pose = pose.pose > 0 ? pose.pose : 0;
    pose.mirrored = pose.pose && pose.mirrored;
    if (!pose.turn && !pose.pose) {
        if (i < posedCount) posed[i] = posed[--posedCount];
        return 1;
    }
    if (i == PHOTO_POSED) return 0;
    if (i == posedCount) posed[posedCount++].id = id;
    posed[i].pose = pose;
    return 1;
}

void photoFigureOwn(int id, int drawing, int mirrored) {
    int i = posedAt(id);
    if (i == posedCount) return;
    posed[i].own = drawing;
    posed[i].ownMirrored = mirrored;
}

/* turn,pose or turn,pose,mirrored */
static PhotoPose scriptedPose(const char* s) {
    int n[3] = {0};
    for (int i = 0; s && i < 3; i++) {
        char* end;
        n[i] = (int)strtol(s, &end, 10);
        if (end == s) break;
        if (!*end && i > 0) return (PhotoPose){n[0] & 7, n[1], n[2]};
        if (*end != ',') break;
        s = end + 1;
    }
    return (PhotoPose){0};
}

/* turn,tilt,distance or turn,tilt,distance,right,up. Anything else asks for
 * nothing. */
static PhotoView scriptedView(const char* s) {
    double n[5] = {0, 0, 1, 0, 0};
    for (int i = 0; s && i < 5; i++) {
        char* end;
        n[i] = strtod(s, &end);
        if (end == s) break;
        if (!*end && (i == 2 || i == 4)) return (PhotoView){n[0], n[1], n[2], n[3], n[4]};
        if (*end != ',') break;
        s = end + 1;
    }
    return (PhotoView){.distance = 1};
}

void photoWishes(int scripted) {
    photoAllow(0, 0, 0);
    photoRange(-180, 180, PHOTO_NEAREST, PHOTO_FARTHEST);
    photoSetView(NULL);
    photoSetHide(PHOTO_HIDE_NONE);
    memset(&figures, 0, sizeof figures);
    posedCount = 0;
    chosen = -1;
    everyone = (PhotoPose){0};
    if (!scripted) return;
    PhotoView v = scriptedView(envText("XG_PHOTO_VIEW"));
    photoSetView(&v);
    const char* who = envText("XG_PHOTO_HIDE");
    if (who) photoSetHide(envWord(who, "party") ? PHOTO_HIDE_PARTY : envWord(who, "all") ? PHOTO_HIDE_ALL : PHOTO_HIDE_NONE);
    everyone = scriptedPose(envText("XG_PHOTO_POSE"));
}
