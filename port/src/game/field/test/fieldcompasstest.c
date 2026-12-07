/* Which render case a failed check was in (empty outside the matrix). */
static const char* renderCase = "";
#define CHECK_CONTEXT fprintf(stderr, "%s%s", renderCase, *renderCase ? ": " : "")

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
/* Per polygon of the current frame's buffer: how often the placement hook
 * and the texture classifier reached it, and what they were given. */
static int wideHits[25], wideDx[25], hudHits[25], hudKind[25];
static unsigned wideFlags[25];
static int strayWide, strayHud;

static int compassPolyIndex(const void* prim) {
    for (int i = 0; i < 25; i++) {
        if (prim == &fieldCompassVar2[i].m20_poly[g_frameOddOrEven]) {
            return i;
        }
    }
    return -1;
}

void pcPrimLinked(void) {
}

void LoadImage(RECT* rect, void* data) {
    if (rect == &compassDataRect && data == compassData1) {
        uploads++;
    }
}

void pcTextureClass(void* prim, int kind) {
    hudTags += kind == PC_TEX_HUD;
    int index = compassPolyIndex(prim);
    if (index < 0) {
        strayHud++;
        return;
    }
    hudHits[index]++;
    hudKind[index] = kind;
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
    if (prim != NULL) {
        int index = compassPolyIndex(prim);
        if (index < 0) {
            strayWide++;
        } else {
            wideHits[index]++;
            wideDx[index] = dx;
            wideFlags[index] = flags;
        }
    }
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

/* The real renderCompass with every visible placement at each named view
 * width. The view margins are the right-hand widening of a 320-wide field
 * (8 clocks per pixel) on 240 lines, half the extra width rounded up to four
 * pixels: 4:3 none; 16:9 (426.7 - 320) / 2 -> 56; 21:9 (560 - 320) / 2 = 120;
 * 32:9 (853.3 - 320) / 2 -> 268. A frame setting caps the shift at its own
 * margin (4:3 0, 16:9 56, 21:9 120); the screen edge takes the whole margin. */
static int checkPlacementMatrix(void) {
    static const struct {
        const char* name;
        int viewMargin;
        int dx[4]; /* by PcFieldCompassAnchor: edge, 4:3, 16:9, 21:9 */
    } views[] = {
        { "4:3 view", 0, { 0, 0, 0, 0 } },
        { "16:9 view", 56, { 56, 0, 56, 56 } },
        { "21:9 view", 120, { 120, 0, 56, 120 } },
        { "32:9 view", 268, { 268, 0, 56, 120 } },
    };
    static const char* const anchorNames[4] = { "screen edge", "4:3 frame", "16:9 frame", "21:9 frame" };
    static OTag sentinels[16];
    static char name[64];
    int n = 0;
    for (unsigned v = 0; v < sizeof(views) / sizeof(views[0]); v++) {
        for (int anchor = PC_FIELD_COMPASS_SCREEN_EDGE; anchor <= PC_FIELD_COMPASS_21_9; anchor++, n++) {
            SDL_snprintf(name, sizeof(name), "%s, %s", views[v].name, anchorNames[anchor]);
            renderCase = name;
            int expected = views[v].dx[anchor];
            int parity = n & 1;
            OTag* sentinel = &sentinels[n];
            OTag* ot = context.m80D4_uiOT;

            /* A fresh fixture: nothing an earlier draw left can pass below. */
            g_frameOddOrEven = parity;
            pcWideView = views[v].viewMargin;
            *sentinel = 0;
            ot[0] = ot[1] = OT_LINK(sentinel);
            wideTags = hudTags = strayWide = strayHud = 0;
            SDL_memset(wideHits, 0, sizeof(wideHits));
            SDL_memset(hudHits, 0, sizeof(hudHits));
            for (int i = 0; i < 25; i++) {
                wideDx[i] = hudKind[i] = -1;
                wideFlags[i] = ~0u;
            }
            compassArrowCurrentDirection = 0;
            int uploadsBefore = uploads;

            settingsSetInt("field_compass", anchor);
            CHECK(pcFieldCompassAnchor() == (PcFieldCompassAnchor)anchor);
            renderCompass();

            /* Palette upload and one arrow step, as in every frame. */
            CHECK(uploads == uploadsBefore + 1 && compassArrowCurrentDirection == 0x40);
            /* Every polygon of this frame's buffer placed and classed once. */
            CHECK(wideTags == 25 && hudTags == 25 && strayWide == 0 && strayHud == 0);
            for (int i = 0; i < 25; i++) {
                CHECK(wideHits[i] == 1 && hudHits[i] == 1);
                CHECK(wideDx[i] == expected && wideFlags[i] == 0);
                CHECK(hudKind[i] == PC_TEX_HUD);
            }
            /* The draw mode heads slot 0; the 25 polygons are linked in slot 1. */
            CHECK(ot[0] == OT_LINK(&gDialogDrModes[parity][1]));
            CHECK((OTag)(uptr)getaddr(&gDialogDrModes[parity][1]) == OT_LINK(sentinel));
            unsigned seen = 0;
            OTag link = ot[1];
            for (int i = 0; i < 25; i++) {
                int index = 0;
                while (index < 25 && link != OT_LINK(&fieldCompassVar2[index].m20_poly[parity])) {
                    index++;
                }
                CHECK(index < 25 && !(seen & (1u << index)));
                seen |= 1u << index;
                link = (OTag)(uptr)getaddr(&fieldCompassVar2[index].m20_poly[parity]);
            }
            CHECK(link == OT_LINK(sentinel));
        }
    }
    renderCase = "";
    CHECK(n == 16);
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
    if (checkPlacementMatrix() != 0) {
        return 1;
    }
#endif
    printf("field-compass: %d checks passed\n", checks);
    return 0;
}
