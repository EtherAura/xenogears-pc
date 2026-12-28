/*
 * Fields in the wide picture (include/pc_wide.h; PC only).
 *
 * - Models: the field draws each room model whose bounding sphere passes
 *   isObjectOcluded (src/field/f_800AA9DC.c), a test against the 4:3 screen.
 *   A model it drops is drawn into the wide picture only when the widened
 *   test (wideSphereOff, without libgte's safe points) keeps it
 *   (pcFieldWideObject), with the GTE and the model renderer's globals put
 *   back as the PS1 leaves them, so VRAM, the game and its timing do not
 *   change.
 * - NPCs: the off-screen flag 0x200 (src/field/f_80072140.c), which freezes an
 *   NPC's animation, scripts and dialogs outside x -39..359, is widened by the
 *   visible margin (the user's choice; it changes the game from the PS1's).
 *   XG_WIDE_NPC=ps1 keeps the PS1's test, so a wide run's VRAM frames can be
 *   compared with a 4:3 run's (tools/widecheck.py).
 */
#include "common.h"
#include "psyq.h"
#include "gte.h"
#include "field/field.h"
#include "pc_camera.h"
#include "pc_speedup.h"
#include "pc_host.h"
#include "pc_game.h"
#include "pc_interpolation.h"
#include "wide_room.h"
#include "../../system/storyend.h"

extern s32 g_frameOddOrEven;
extern u8* currentModelInstanceDrawPrims;
extern OTag* currentOTEntry;
extern u8* g_currentModelBlockSubBlocks;
extern u8* currentModeBlock18;
extern SVECTOR* currentModelBlockNormals;
extern SVECTOR* currentModelBlockVertices;
extern s32 fieldPolyCount;
extern s32 fieldPolyCount2;
extern MATRIX occlusionTestMatrix;
extern s32 OPX8E_param0;
extern s32 OPX8E_param1;

s32 submitModelForRendering(ModelBlock* b, u8* prims, OTag* ot, s32 renderMode);

/* isObjectOcluded's bounding-sphere test (src/field/f_800AA9DC.c), widened
 * by the cull margins: 0 when the sphere's square reaches the wide picture,
 * -1 when it is off it. The game's test calls libgte, and every libgte call
 * is a safe point that moves the stepped clock (XG_CLOCK=step,
 * port/src/system/hw.c) on by a microsecond; a test only the wide picture
 * makes would change when interrupts arrive, and so the game (the field's
 * random battle came out different at 16:9). This is the same GTE work in
 * the same order with the GTE macros, which have no safe point: RotTrans
 * (RT * V0 + TR), the sphere's centre as the translation, two RotTransPers
 * of its corners. It writes occlusionTestMatrix as the game's test does;
 * the caller puts that and the GTE back. */
static s32 wideSphereOff(sFieldEntitySub0* p) {
    VECTOR v;
    SVECTOR sv;
    s32 sxy;
    s32 r = p->m20_boundingRadius;
    s32 x0;
    s32 y0;
    s32 x1;
    s32 y1;

    gte_ldv0(&p->m18_boundingCenter);
    gte_rt();
    gte_stlvnl(&v);
    occlusionTestMatrix.t[0] = v.vx;
    occlusionTestMatrix.t[1] = v.vy;
    occlusionTestMatrix.t[2] = v.vz;
    gte_SetRotMatrix(&occlusionTestMatrix);
    gte_SetTransMatrix(&occlusionTestMatrix);
    sv.vx = -r;
    sv.vy = -r;
    sv.vz = 0;
    gte_ldv0(&sv);
    gte_rtps();
    gte_stsxy(&sxy);
    y0 = sxy >> 16;
    x0 = (s16)sxy;
    sv.vx = r;
    sv.vy = r;
    sv.vz = 0;
    gte_ldv0(&sv);
    gte_rtps();
    gte_stsxy(&sxy);
    y1 = sxy >> 16;
    x1 = (s16)sxy;
    if (y0 < OPX8E_param1 + 0xE0 + pcVerticalCull && -OPX8E_param1 - pcVerticalCull < y1 &&
        x0 < OPX8E_param0 + 0x140 + pcWideCull && -OPX8E_param0 - pcWideCull < x1) {
        return 0;
    }
    return -1;
}

/* A model isObjectOcluded dropped (the GTE holds what the PS1 has after it):
 * drawn into the wide picture only, if the widened test keeps it. */
void pcFieldWideObject(sFieldEntitySub0* sub, MATRIX* proj, OTag* ot) {
    GteState gte;
    MATRIX sphere;
    u8* drawPrims;
    OTag* otEntry;
    u8* subBlocks;
    u8* block18;
    SVECTOR* normals;
    SVECTOR* verts;
    s32 polys;
    s32 polys2;

    if (pcWideCull == 0 && pcVerticalCull == 0) {
        return;
    }
    gteSave(&gte);
    sphere = occlusionTestMatrix;
    drawPrims = currentModelInstanceDrawPrims;
    otEntry = currentOTEntry;
    subBlocks = g_currentModelBlockSubBlocks;
    block18 = currentModeBlock18;
    normals = currentModelBlockNormals;
    verts = currentModelBlockVertices;
    polys = fieldPolyCount;
    polys2 = fieldPolyCount2;
    /* The test projects the sphere with the model's matrix, as the PS1's
     * call did. */
    gte_SetRotMatrix(proj);
    gte_SetTransMatrix(proj);
    if (wideSphereOff(sub) == 0) {
        gte_SetRotMatrix(proj);
        gte_SetTransMatrix(proj);
        pcWideOnlyScope = 1;
        submitModelForRendering(sub->m4_pModelBlock, sub->m8_primBuffers[g_frameOddOrEven], ot, sub->m12_renderMode);
        pcWideOnlyScope = 0;
    }
    currentModelInstanceDrawPrims = drawPrims;
    currentOTEntry = otEntry;
    g_currentModelBlockSubBlocks = subBlocks;
    currentModeBlock18 = block18;
    currentModelBlockNormals = normals;
    currentModelBlockVertices = verts;
    fieldPolyCount = polys;
    fieldPolyCount2 = polys2;
    occlusionTestMatrix = sphere;
    gteLoad(&gte);
}

/* Rooms whose wall stops short of where their floor does, so that the wide
 * picture shows black past the wall's end as if a piece of the room were
 * missing (xg-nvr4). The room's wall mesh is drawn a second time into the
 * wide picture only, as its mirror image about the plane the wall ends at:
 * real geometry with the room's own textures, joined exactly where the wall
 * stops, its base on the floor as the wall's is.
 *
 * field: the room; mesh: which of the room's meshes (0: the first after the
 * actors); axis and at: the mirror plane in the mesh's own coordinates
 * (axis 0 x, 1 y, 2 z); axis2 and at2: a second plane the image is mirrored
 * about as well, or -1, and scale2, the image's size along that axis in
 * 4096ths; under: drawn into the room's second ordering table
 * (the one its floor is in, drawn before the main one) instead of the
 * mesh's own.
 *
 * Field 83 (Bart's Lair, the hangar floor): mesh 0 is the hangar's walls,
 * the long one at x = 2160 from z = 72 to 792 in panels of 144; the floor
 * (mesh 1) runs on from z = 792 to -504. Mirrored about z = 72 the wall
 * covers z = -648 to 72: all the floor has. Past z = 72 the floor is a step
 * lower (y = 85, down, where the wall's base is at y = 0), and the step's
 * side is not modelled either: the same image mirrored about y = 0 as well,
 * its 1296 of height pressed into those 85, hangs below the wall's base as
 * a trim and closes the step, in the floor's own ordering table, where the
 * floor, nearer, is drawn over it. Measured on the scene dump of
 * the shot where the Gears face each other (vblank 900 from XG_FIELD=83):
 * at 16:9, 76% of the added width right of the 4:3 picture had nothing drawn. */
typedef struct {
    s16 field;
    s16 mesh;
    s16 axis;
    s16 at;
    s16 axis2;
    s16 at2;
    s16 scale2;
    s16 under;
    u16 texFlags;
} WideMirror;

static const WideMirror wideMirrors[] = {
    { 83, 0, 2, 72, -1, 0, 4096, 0, 0 },
    { 83, 0, 2, 72, 1, 0, 85 * 4096 / 1296, 1, 0 },
    /* Field 4 (Lahan Village night overview painting, 640x480 at x in [-720, 720]):
     * mirrored left and right wings extend the painting to x in [-1080, 1080]
     * (160 native pixels per side -> 960x480), covering 16:9 without the initial
     * coverPainting zoom crop. Tagged PC_WIDE_TEX_L / PC_WIDE_TEX_R so texture
     * packs can supply true outpainted .wideL.png / .wideR.png side wings,
     * falling back seamlessly to mirrored edge art when absent. */
    { 4, 0, 0, -720, -1, 0, 4096, 0, PC_WIDE_TEX_L },
    { 4, 0, 0, 720, -1, 0, 4096, 0, PC_WIDE_TEX_R },
};
#define WIDE_MIRRORS ((s32)(sizeof(wideMirrors) / sizeof(wideMirrors[0])))

/* The mirror image's primitives, by frame parity as the mesh's own: the
 * renderer fills in the mesh's prepared primitives, and the mesh's own are
 * linked for this frame already. */
static u8 wideMirrorPrims[WIDE_MIRRORS][2][0x20000];

extern s32 fieldMapNumber;
s32 getCurrentDiscNumber(void);

s32 pcFieldWideRoom(void) {
    return fieldWideRoom(wideRoomGet(), fieldMapNumber);
}

void pcFieldWideMirror(sFieldEntitySub0* sub, MATRIX* proj, OTag* ot, OTag* under, s32 mesh) {
    GteState gte;
    MATRIX sphere;
    MATRIX m;
    const WideMirror* w;
    u8* drawPrims;
    OTag* otEntry;
    u8* subBlocks;
    u8* block18;
    SVECTOR* normals;
    SVECTOR* verts;
    u8* prims;
    s32 polys;
    s32 polys2;
    s32 size;
    s32 room;
    s32 i;
    s32 k;

    if (pcWideCull == 0) {
        return;
    }
    room = pcFieldWideRoom();
    size = sub->m4_pModelBlock->m34_primBufferSize;
    for (k = 0; k < WIDE_MIRRORS; k++) {
        w = &wideMirrors[k];
        if (w->field != room || w->mesh != mesh || size <= 0 ||
            size > (s32)sizeof(wideMirrorPrims[0][0])) {
            continue;
        }
        gteSave(&gte);
        sphere = occlusionTestMatrix;
        drawPrims = currentModelInstanceDrawPrims;
        otEntry = currentOTEntry;
        subBlocks = g_currentModelBlockSubBlocks;
        block18 = currentModeBlock18;
        normals = currentModelBlockNormals;
        verts = currentModelBlockVertices;
        polys = fieldPolyCount;
        polys2 = fieldPolyCount2;
        /* A point p of the mesh mirrored is p with p[axis] = 2 * at - p[axis]:
         * the matrix's column of that axis turned over, and what the plane's
         * place adds carried into the translation. */
        m = *proj;
        for (i = 0; i < 3; i++) {
            m.t[i] += (m.m[i][w->axis] * 2 * w->at) >> 12;
            m.m[i][w->axis] = -m.m[i][w->axis];
            if (w->axis2 >= 0) {
                /* p[axis2] = at2 - (p[axis2] - at2) * scale2 */
                m.t[i] += (m.m[i][w->axis2] * (w->at2 + ((w->at2 * w->scale2) >> 12))) >> 12;
                m.m[i][w->axis2] = -((m.m[i][w->axis2] * w->scale2) >> 12);
            }
        }
        prims = wideMirrorPrims[k][g_frameOddOrEven];
        __builtin_memcpy(prims, sub->m8_primBuffers[g_frameOddOrEven], size);
        gte_SetRotMatrix(&m);
        gte_SetTransMatrix(&m);
        pcWideOnlyScope = PC_WIDE_ONLY | w->texFlags;
        pcMirrorScope = w->axis2 < 0; /* mirrored once the faces wind the other way round; twice, as they did */
        pcInterpolationObject(w, sub->m4_pModelBlock);
        submitModelForRendering(sub->m4_pModelBlock, prims, w->under ? under : ot, sub->m12_renderMode);
        pcInterpolationObject(0, 0);
        pcMirrorScope = 0;
        pcWideOnlyScope = 0;
        currentModelInstanceDrawPrims = drawPrims;
        currentOTEntry = otEntry;
        g_currentModelBlockSubBlocks = subBlocks;
        currentModeBlock18 = block18;
        currentModelBlockNormals = normals;
        currentModelBlockVertices = verts;
        fieldPolyCount = polys;
        fieldPolyCount2 = polys2;
        occlusionTestMatrix = sphere;
        gteLoad(&gte);
    }
}

/* Gallery replays keep the native visibility test: this flag also controls
 * movement and script updates. Widening it advances actors that the scene
 * expects to remain paused off screen (field 35, story 37, actor 23).
 * Ordinary gameplay retains the widened NPC policy. */
s32 pcFieldNpcMargin(void) {
    static s32 checked;
    static s32 ps1;

    if (portSceneReplayActive()) {
        return 0;
    }
    if (!checked) {
        const char* e = portOption("XG_WIDE_NPC");
        checked = 1;
        ps1 = e != NULL && e[0] == 'p' && e[1] == 's' && e[2] == '1' && e[3] == '\0';
    }
    return ps1 ? 0 : pcWideView;
}

/* ---- what the field shows ------------------------------------------------- */

extern s32 onlyUpdateDirector;

/* A field on the opt-out list (port/src/gpu/wide_optout.txt) stays 4:3. */
static void applyFieldOptOut(void) {
    pcFirstPersonEnd();
    pcWideBlock(PC_WIDE_BLOCK_OPTOUT, pcWideOptOut(PC_WIDE_FIELD, fieldMapNumber & 0xFFF) != NULL);
}

/* Only initFieldData unpacks a new room. */
void pcFieldWideScene(void) {
    wideRoomSet(fieldMapNumber & 0xFFF);
    applyFieldOptOut();
}

/* The field mode starts or ends: nothing it blocks applies (the effect block
 * of src/field/f_800A55B8.c lives in the field's data, reset with it). */
void pcFieldWideExit(void) {
    wideRoomClear();
    pcFirstPersonEnd();
    pcWideBlock(PC_WIDE_BLOCK_OPTOUT | PC_WIDE_BLOCK_MOVIE | PC_WIDE_BLOCK_EFFECT, 0);
    fieldSpeedMovie(0); /* no movie plays across the mode's start or end */
    pcTransitionRoom(0); /* nor a room change: an exit to the world map leaves the field without one */
}

/* A field movie (startFieldTransition). Its frames go to the frame buffers
 * (2D backgrounds, the dialogs-over-movie mode, 24-bit movies), except in
 * the mode where the field keeps running (onlyUpdateDirector 2) and the movie
 * goes where the script says: only when that is inside a frame buffer
 * ((0, 0) or (0, 0x100), 320 x 224) is there nothing to show wide. */
void pcFieldMovieBlock(s32 on) {
    s32 i;
    s32 x;
    s32 y;
    s32 w = fieldMovieParams.m10_modeAndSize[1];
    s32 h = fieldMovieParams.m10_modeAndSize[2];

    /* Field speed holds 1x for every movie, the ones below that leave the
     * picture wide too: told before `on` becomes the wide picture's. */
    if (on) pcFirstPersonEnd();
    else storyEndMovie(getCurrentDiscNumber(), fieldMapNumber & 0xFFF, fieldMovieParams.m0_movieId);
    fieldSpeedMovie(on);
    if (on && onlyUpdateDirector == 2) {
        on = 0;
        for (i = 0; i < 2; i++) {
            x = i == 0 ? fieldMovieParams.m2_buffer0X : fieldMovieParams.m6_buffer1X;
            y = i == 0 ? fieldMovieParams.m4_buffer0Y : fieldMovieParams.m8_buffer1Y;
            if (x < 0x140 && x + w > 0 && ((y < 0xE0 && y + h > 0) || (y < 0x1E0 && y + h > 0x100))) {
                on = 1;
            }
        }
    }
    pcWideBlock(PC_WIDE_BLOCK_MOVIE, on);
}

/* ---- past the room (Enhanced, xg-3hyf.1) ------------------------------------ */

extern FieldBss_800B2184 op9DVar1;

/* Rooms where the clear colour shows only past the room's geometry, never as
 * part of the scene: there it gives way to black in the wide picture. Opt-in:
 * in most rooms with a clear colour other than black it IS part of the scene
 * the 4:3 picture shows (Solaris's sky, clouds, the radar screen under a
 * translucent layer), and the margins rightly continue it. The survey
 * of every room whose script sets one (work/xg-3hyf-1/NOTES.md):
 *   405  Babel Tower's outer courtyard: pale lavender beside and below it. */
static const u16 fieldPastBlack[] = {405};

/* Whether the clear colour runs on past the room in the wide picture (a
 * colour other than black, in a room not on fieldPastBlack): then the room's
 * effects are not kept to the scene either (f_800A9274.c), as they show over
 * that colour in the 4:3 picture too. */
s32 pcFieldWideKeepsClear(void) {
    const u8* c = op9DVar1.m18_backgroundClearColor;
    u32 i;

    if ((c[0] | c[1] | c[2]) == 0) {
        return 0;
    }
    for (i = 0; i < sizeof(fieldPastBlack) / sizeof(fieldPastBlack[0]); i++) {
        if (fieldPastBlack[i] == pcFieldWideRoom()) {
            return 0;
        }
    }
    return 1;
}

/* The field clears each frame to the room's clear colour (OP 0xE7), and the
 * wide picture's clear reaches the margins and extra rows (port/src/gpu/
 * wide.c: a full-screen clear covers them). Where the room's geometry ends
 * inside the wide picture that flat colour stood beside it (Babel Tower's
 * courtyard, field 405: pale lavender). The user's choice:
 * past the room is black. So in the rooms on fieldPastBlack black is laid
 * there first, drawn only into the
 * wide picture (PC_WIDE_ONLY, never VRAM: the 4:3 picture keeps the clear
 * colour) and before the room (the head of the chain DrawOTag walks), as
 * primitives so that motion smoothing's replay lays it too; no part of the
 * scene (PC_WIDE_NOT_SCENE: effects are not kept over it). With expanded
 * framing the frame buffer's rows below the 216 the TV shows (screen.h; the
 * 4:3 picture never has them) are shown too: black goes under them as well.
 * ot: the chain's head, linked after the scene tables. */
void pcFieldWideCover(OTag* ot, const DRAWENV* draw, const DRAWENV* clear, const DISPENV* disp) {
    s32 top;
    s32 bottom;
    s32 m = pcWideView;
    s32 w = clear->clip.w;
    s32 h = clear->clip.h;
    s32 ox = clear->clip.x - draw->ofs[0]; /* the buffer's corner in drawing coordinates */
    s32 oy = clear->clip.y - draw->ofs[1];
    s32 shown = disp->screen.h > 0 && disp->screen.h < h ? disp->screen.h : h;
    s32 i;
    s32 n = 0;
    s16 r[4][4];
    const u8* c = op9DVar1.m18_backgroundClearColor;

    if ((c[0] | c[1] | c[2]) == 0 || pcFieldWideKeepsClear()) {
        return; /* black already, or the colour belongs to the scene */
    }
    pcWideFrameLines(clear->clip.x, clear->clip.y, &top, &bottom);
    if (m > 0) {
        r[n][0] = -m, r[n][1] = -top, r[n][2] = m, r[n][3] = top + h + bottom, n++; /* left */
        r[n][0] = w, r[n][1] = -top, r[n][2] = m, r[n][3] = top + h + bottom, n++;  /* right */
    }
    if (top > 0) {
        r[n][0] = 0, r[n][1] = -top, r[n][2] = w, r[n][3] = top, n++;
    }
    if (top > 0 || bottom > 0) {
        if (h - shown + bottom > 0) {
            r[n][0] = 0, r[n][1] = shown, r[n][2] = w, r[n][3] = h - shown + bottom, n++;
        }
    }
    for (i = 0; i < n; i++) {
        TILE* t = pcWideAlloc(sizeof(TILE));
        if (t == NULL) {
            return;
        }
        setlen(t, 3);
        setcode(t, 0x60);
        t->r0 = t->g0 = t->b0 = 0;
        t->x0 = ox + r[i][0];
        t->y0 = oy + r[i][1];
        t->w = r[i][2];
        t->h = r[i][3];
        addPrim(ot, t);
        pcWidePrim(t, 0, PC_WIDE_ONLY | PC_WIDE_NOEXTEND | PC_WIDE_NOT_SCENE);
    }
}

/* ---- dialog windows -------------------------------------------------------- */

/* A window anchored to its speaker is clamped inside the 4:3 screen (x 12 to
 * 0x124 - width * 4). In the wide picture it is clamped inside the wide one
 * instead, so a speaker in the margins gets the window beside them: the
 * whole window is moved there (pcWidePrim's dx), sliding with its opening
 * animation, while VRAM keeps the PS1's window. */
extern DialogWindow gDialogWindows[4];
extern s16 dialogWindowOpenAnimationNumFrames;

static struct {
    s16 ps1X;  /* where the game put it */
    s16 wantX; /* where it wanted it before the clamps */
    s16 width; /* its width in the clamp's units */
} dialogWide[4];

/* showDialogWindowForActor, after createDialogWindow: wantX == ps1X for a
 * window the script placed (or centred), which never moves. */
void pcFieldDialogWide(s32 window, s32 ps1X, s32 wantX, s32 width) {
    if (window < 0 || window >= 4) {
        return;
    }
    dialogWide[window].ps1X = ps1X;
    dialogWide[window].wantX = wantX;
    dialogWide[window].width = width;
}

/* The window's move in the wide picture this frame. */
s32 pcFieldDialogDx(s32 window) {
    s32 m = pcWideView;
    s32 x;
    s32 dx;
    s32 frames = dialogWindowOpenAnimationNumFrames;
    s32 left;

    if (m == 0 || window < 0 || window >= 4) {
        return 0;
    }
    x = dialogWide[window].wantX;
    if (x < 0xC - m) {
        x = 0xC - m;
    }
    if (x + 0x10 + dialogWide[window].width * 4 >= 0x135 + m) {
        x = 0x124 - dialogWide[window].width * 4 + m;
    }
    dx = x - dialogWide[window].ps1X;
    left = gDialogWindows[window].m408_openAnimationCounter;
    if (left > 0 && frames > 0) {
        /* opening: it comes from the speaker in both pictures */
        dx = dx * (frames - left) / frames;
    }
    return dx;
}

/* The first packet linked to ot[0] now. */
uptr pcFieldOtHead(OTag* ot) {
    return OT_NEXT(*ot);
}

/* The window whose packets are linked to ot[0] since `head`: its draw mode is
 * always one of them. */
static const DialogWindow* dialogOfPackets(OTag* ot, uptr head) {
    uptr p = OT_NEXT(*ot);
    s32 guard = 0;
    s32 i;

    for (; p != head && p != 0 && guard++ < 4096; p = OT_NEXT(*(OTag*)p)) {
        for (i = 0; i < 4; i++) {
            if (p == (uptr)&gDialogWindows[i].m0_drawMode[0] || p == (uptr)&gDialogWindows[i].m0_drawMode[1]) {
                return &gDialogWindows[i];
            }
        }
    }
    return NULL;
}

/* A window the script keeps wholly above or below the PS1's picture (the
 * place names of the map scenes, fields 305 to 307) stays unseen in the rows
 * the expanded picture adds. It is judged by where it rests, all its lines
 * printed: one that opens from a speaker outside, or whose first line alone
 * is printed yet, shows as before. */
static void dialogParked(OTag* ot, uptr head) {
    const DialogWindow* w;
    s32 top;
    s32 bottom;

    if (pcVerticalCull == 0 || (w = dialogOfPackets(ot, head)) == NULL) {
        return;
    }
    if (w->m40C_flags & 0x40) { /* no frame: the lines, each 13 rows high */
        top = w->m18_text.m6_y;
        bottom = top + (w->m18_text.mC_height - 1) * w->m18_text.m14_lineHeight + 13;
    } else { /* the frame's borders reach 7 rows past its box */
        top = w->mAC_frame.m2_y - 7;
        bottom = w->mAC_frame.m2_y + w->mAC_frame.m6_height + 7;
    }
    pcWideParked(ot, (const void*)head, top, bottom);
}

/* Move in the wide picture every packet linked to ot[0] since `head` (one
 * window's); a parked window is left out of the added rows. */
void pcFieldOtShift(OTag* ot, uptr head, s32 dx) {
    uptr p = OT_NEXT(*ot);
    s32 guard = 0;

    if (dx != 0 && pcWideView != 0) {
        while (p != head && p != 0 && guard++ < 4096) {
            pcWidePrim((void*)p, dx, 0);
            p = OT_NEXT(*(OTag*)p);
        }
    }
    dialogParked(ot, head);
}

/* The field menu (openFieldMenu): it has its own wide layout over the field's
 * picture, so a field's opt-out does not hold while it shows. */
void pcFieldWideMenu(s32 open) {
    if (open) {
        pcFirstPersonEnd();
        pcWideBlock(PC_WIDE_BLOCK_OPTOUT, 0);
    } else {
        applyFieldOptOut(); /* closing the menu loads no room, even with a change pending */
    }
}
