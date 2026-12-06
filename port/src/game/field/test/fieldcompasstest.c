#include "pc_wide.h"
#include "system/settings.h"
#include <SDL3/SDL.h>
#include "../../../test/check.h"

#ifndef _WIN32
#include "psyq.h"
#include "field/field.h"

void renderCompass(void);

FieldBss_800AF880 fieldSceneState;
FieldBss_800B2184 op9DVar1;
static sFieldRenderContext context;
sFieldRenderContext* pCurrentFieldRenderingContext = &context;
FieldQuad fieldCompassVar2[25];
DR_MODE gDialogDrModes[2][16];
s32 g_frameOddOrEven;
s32 g_updateAllEntitiesSub2Var0;
s32 dialogWindowFlag2, pcFieldFrameIndex;
s32 fieldCompassVar;
u16 compassData0[8], compassData1[8][16], compassData2[16];
RECT compassDataRect;
s16 compassCardinalPointsLocation[4][2];
s16 compassArrowCurrentDirection, compassArrowTargetDirection;
u32 pcSlideEdgeStack[4];

static int uploads, wideTags, hudTags;

void pcPrimLinked(void) {
}

void LoadImage(RECT* rect, void* data) {
    if (rect == &compassDataRect && data == compassData1) {
        uploads++;
    }
}

void pcTextureClass(void* prim, int kind) {
    (void)prim;
    hudTags += kind == PC_TEX_HUD;
}

int pcFieldCompassViewOffset(PcFieldCompassAnchor anchor) {
    return pcFieldCompassOffset(anchor, pcWideView, 320, 8);
}

/* Projection coordinates are immaterial to the ordering-table check. */
void createRotationMatrix(SVECTOR* rot, MATRIX* m) {
    (void)rot;
    SDL_memset(m->m, 0, sizeof(m->m));
    m->m[0][0] = m->m[1][1] = m->m[2][2] = 0x1000;
}

/* Use the native camera and clock in the Enhanced renderer. */
int pcFirstPersonActive(void) {
    return 0;
}

int pcGameplayFieldFrameVBlanks(int native) {
    return native;
}

int pcGameplayField60Slow(void) {
    return 0;
}
#endif

int pcWideView;
static int checks;
static int taggedDx;

void pcWidePrim(void* prim, int dx, unsigned int flags) {
    (void)prim;
    (void)flags;
    taggedDx = dx;
#ifndef _WIN32
    wideTags += prim != NULL;
#endif
}

#ifndef _WIN32
static int checkRender(void) {
    static sFieldScriptEntity script;
    static sFieldEntity actor = { .m4C_scriptEntity = &script };
    fieldSceneState.m290_actorArray = &actor;
    fieldSceneState.m0_cameraEye.vz = 1 << 16;
    fieldSceneState.m20_cameraUp.vy = 1 << 16;
    g_frameOddOrEven = 1;
    pcWideView = 120;
    OTag* ot = context.m80D4_uiOT;
    OTag sentinel = 0;
    ot[0] = ot[1] = OT_LINK(&sentinel);

    settingsSetInt("field_compass", PC_FIELD_COMPASS_OFF);
    renderCompass();
    CHECK(wideTags == 0 && hudTags == 0);
    CHECK(ot[0] == OT_LINK(&sentinel) && ot[1] == OT_LINK(&sentinel));
    CHECK(uploads == 1 && compassArrowCurrentDirection == 0x40);

    settingsSetInt("field_compass", PC_FIELD_COMPASS_16_9);
    renderCompass();
    CHECK(wideTags == 25 && hudTags == 25);
    CHECK(taggedDx == 56);
    CHECK(ot[0] == OT_LINK(&gDialogDrModes[1][1]));
    CHECK(uploads == 2 && compassArrowCurrentDirection == 0x80);
    unsigned seen = 0;
    OTag link = ot[1];
    for (int i = 0; i < 25; i++) {
        int index = 0;
        while (index < 25 && link != OT_LINK(&fieldCompassVar2[index].m20_poly[1])) {
            index++;
        }
        CHECK(index < 25 && !(seen & (1u << index)));
        seen |= 1u << index;
        link = (OTag)(uptr)getaddr(&fieldCompassVar2[index].m20_poly[1]);
    }
    CHECK(link == OT_LINK(&sentinel));
    return 0;
}
#endif

int main(void) {
    /* Margins in 320-wide field pixels. The native compass center is x=266. */
    static const struct {
        int viewMargin;
        int x4_3, x16_9, x21_9, xEdge;
    } cases[] = {
        {   0, 266, 266, 266, 266 }, /* 4:3 */
        {  56, 266, 322, 322, 322 }, /* 16:9 */
        { 120, 266, 322, 386, 386 }, /* 21:9 */
        { 268, 266, 322, 386, 534 }, /* 32:9 */
        {  20, 266, 286, 286, 286 }, /* between 4:3 and 16:9 */
    };
    for (unsigned int i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        pcWideView = cases[i].viewMargin;
        CHECK(266 + pcFieldCompassOffset(PC_FIELD_COMPASS_4_3, pcWideView, 320, 8) == cases[i].x4_3);
        CHECK(266 + pcFieldCompassOffset(PC_FIELD_COMPASS_16_9, pcWideView, 320, 8) == cases[i].x16_9);
        CHECK(266 + pcFieldCompassOffset(PC_FIELD_COMPASS_21_9, pcWideView, 320, 8) == cases[i].x21_9);
        int dx = pcFieldCompassOffset(PC_FIELD_COMPASS_SCREEN_EDGE, pcWideView, 320, 8);
        CHECK(266 + dx == cases[i].xEdge);
        pcWideAnchorRight(NULL);
        CHECK(dx == taggedDx);
    }
    /* The field can switch to 640-wide output at four clocks per pixel. */
    CHECK(pcFieldCompassOffset(PC_FIELD_COMPASS_16_9, 240, 640, 4) == 108);
    CHECK(pcFieldCompassOffset(PC_FIELD_COMPASS_21_9, 108, 640, 4) == 108);
    CHECK(SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "XG_SETTINGS", "none", true));
    settingsSetInt("field_compass", PC_FIELD_COMPASS_OFF);
    CHECK(pcFieldCompassAnchor() == PC_FIELD_COMPASS_OFF);
    settingsSetInt("field_compass", PC_FIELD_COMPASS_SCREEN_EDGE);
    CHECK(pcFieldCompassAnchor() == PC_FIELD_COMPASS_SCREEN_EDGE);
#ifndef _WIN32
    if (checkRender() != 0) {
        return 1;
    }
#endif
    printf("field-compass: %d checks passed\n", checks);
    return 0;
}
