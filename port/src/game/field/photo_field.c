/* Only the copy being drawn changes. The next picture starts from the
 * original actors again, including any the room's scripts already hid. */
#include "field/field.h"
#include "pc_camera.h"
#include "pc_photo.h"
#include "chest.h"
#include "../photo_figure.h"

extern FieldBss_800AF880 fieldSceneState;
extern FieldBss_800B2184 op9DVar1;
extern s32 fieldMapNumber;
extern s32 D_800ADB50;
extern u8 cameraDirectionToDollyBitmask[8];
extern s32 partyGearActorIds[3];
extern s32 disableMechaRendering;

void pcPhotoFieldHide(void) {
    s32 i;
    int who;

    if (!pcPhotoDrawing()) return;
    who = photoHide();
    if (who == PHOTO_HIDE_NONE) return;

    for (i = 0; i < g_totalActors; i++) {
        sFieldEntity* actor = &fieldSceneState.m290_actorArray[i];
        /* The sprite and Gear paths share the visibility bit. Doors and
         * moving scenery are models, but ordinary chests are sprites. */
        if ((actor->m58_flags & 0x60) != 0x40) continue;
        if (who == PHOTO_HIDE_PARTY) {
            int slot;
            if (i == 0xFF) continue; /* empty in either mapping */
            for (slot = 0; slot < 3; slot++) {
                if (partyFieldActorIds[slot] == i || partyGearActorIds[slot] == i) break;
            }
            if (slot == 3) continue;
        } else if (pcFieldIsSpriteChest(i)) {
            continue;
        }
        actor->m58_flags |= 0x20;
    }
}

/* Whoever is drawn from a sheet of pictures: no Gear, no chest, nobody the
 * room keeps from being drawn, no effect that turns by its own program. */
static SpriteActorCore* person(int i) {
    const sFieldEntity* actor = &fieldSceneState.m290_actorArray[i];
    if ((actor->m58_flags & 0x60) != 0x40 || (actor->m4C_scriptEntity->m4_flags & 0x3002000) || pcFieldIsSpriteChest(i)) return NULL;
    return actor->m4_pVramSpriteSheet;
}

void pcPhotoFieldPose(void) {
    s32 i;
    if (!pcPhotoDrawing()) return;
    for (i = 0; i < g_totalActors; i++) {
        SpriteActorCore* sprite = person(i);
        figureWait(sprite);
        figureStand(sprite, i, 0);
    }
}

/* The Gears stand in their actors' order, hidden ones too
 * (renderFieldCharacterSprites). Parts that they carry come after them. */
static int gearActor(int gear) {
    s32 i;
    for (i = 0; i < g_totalActors; i++) {
        const sFieldEntity* actor = &fieldSceneState.m290_actorArray[i];
        if ((actor->m58_flags & 0x40) && (actor->m4C_scriptEntity->m4_flags & 0x2000) && gear-- == 0) return i;
    }
    return -1;
}

void pcPhotoFieldGears(void) {
    int i, n;
    if (!pcPhotoDrawing()) return;
    for (i = 0; i < 10; i++) {
        int gear = i, actor;
        if (!loadedMechas[i]) continue;
        for (n = 0; n < 10; n++) {
            int on = loadedMechas[gear]->m5C_attachMecha;
            if (on >= 10 || !loadedMechas[on]) break;
            gear = on;
        }
        actor = gearActor(gear);
        gearTurn(loadedMechas[i], loadedMechas[gear], actor < 0 ? 0 : photoPose(actor).turn);
    }
}

void pcPhotoFieldShown(void) {
    s32 i, gear;
    if (!pcPhotoDrawing()) return;
    figuresBegin(224);
    for (i = 0; i < g_totalActors; i++) {
        const SpriteActorCore* sprite = person(i);
        if (figureDrawn(sprite)) figureShown(sprite, i, 0);
    }
    if (disableMechaRendering || !op9DVar1.mE0_numMechas) return;
    for (gear = 0; gear < 10; gear++) {
        const sLoadedMechas* m = loadedMechas[gear];
        if (m && m->m34_visible && m->m5C_attachMecha == 0xFF && (i = gearActor(gear)) >= 0)
            gearShown(m, i, &fieldSceneState.m1E4_projectionMatrix, initMechaForBattleSub0(gear));
    }
}

/* A still picture filling the screen, as in the field's depth pass. */
int pcPhotoFieldPainted(void) {
    return OPX_80Params.m32_OPX_82Param4 != 0 && D_800ADB50 == 0 &&
           OPX_80Params.m0_OPX_80Params[2] <= 0x140 && OPX_80Params.m0_OPX_80Params[3] >= 0xE0;
}

/* From the game's own direction (step zero). Adding to the eye's atan2(z,x)
 * subtracts from the dolly angle: the rotation takes z to (sin, cos) in x,z.
 * Always leave a way back to the starting view, even if a script put it at a
 * stop. */
static int openStep(int step) {
    int heading = (fieldSceneState.m164_cameraRotationBetweenEyeAndAt.vy & 0xFFF) >> 9;
    return !(step & 7) || !(fieldSceneState.m175_dollyStop & cameraDirectionToDollyBitmask[(heading - step) & 7]);
}

/* Count as far as L1 or R1 can take the camera, one eighth turn at a time. */
static int walk(int wanted) {
    int direction = wanted < 0 ? -1 : 1;
    int step = 0;
    while (step != wanted && openStep(step + direction)) step += direction;
    return step;
}

static int originalSteps(void) {
    int mode = fieldSceneState.mB4_cameraInterpolationMode;
    int step = 0;
    PhotoView v = {0};

    if ((mode == 0 || mode == 2) && fieldSceneState.m174_dollySet != 0xFF &&
        fieldSceneState.m175_dollyStop != 0xFF && !(fieldSceneState.m158_op99Var7 & 0x8000) &&
        !fieldSceneState.m176_cameraDollyVar0) {
        double turn = photoView()->turn;
        int wanted = (int)((turn + (turn < 0 ? -22.5 : 22.5)) / 45);
        step = walk(wanted);
        if (step != wanted) {
            /* A fifth step may come back as minus three. If the short way
             * is blocked, the same view may be open the other way round. */
            int around = wanted < 0 ? wanted + 8 : wanted - 8;
            if (walk(around) == around) step = wanted;
        }
        photoAllow(0, openStep(step - 1), openStep(step + 1));
    } else {
        photoAllow(0, 0, 0);
    }
    v.turn = step * 45;
    photoSetView(&v);
    return step;
}

/* Round once, in the game's 16.16 units, without wrapping a far eye. */
static s32 coordinate(double v) {
    if (v >= 2147483647) return 2147483647;
    if (v <= -2147483648.0) return -2147483647 - 1;
    return (s32)(v < 0 ? v - 0.5 : v + 0.5);
}

int pcPhotoFieldView(VECTOR* eye, VECTOR* at, int enhanced) {
    double e[3] = { eye->vx, eye->vy, eye->vz };
    double a[3] = { at->vx, at->vy, at->vz };

    if (pcFirstPersonFixedRoom(fieldMapNumber & 0xFFF) || pcPhotoFieldPainted()) {
        photoAllow(0, 0, 0);
        photoSetView(NULL);
        return 0;
    }
    if (enhanced) {
        photoAllow(1, 1, 1);
        if (!photoLook(e, a, e, a)) return 0;
    } else {
        if (!originalSteps()) return 0;
        photoOrbit(photoView(), e, a, e, a);
    }
    eye->vx = coordinate(e[0]);
    eye->vy = coordinate(e[1]);
    eye->vz = coordinate(e[2]);
    at->vx = coordinate(a[0]);
    at->vy = coordinate(a[1]);
    at->vz = coordinate(a[2]);
    return 1;
}
