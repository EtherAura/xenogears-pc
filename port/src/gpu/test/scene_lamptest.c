/* Lamp finder, shadows and ground pool (xg-rgcf.5.38): synthetic scenes read back
 * from the Vulkan device to assert every rule:
 *   1. A lamp with painted spill is found and casts a character's shadow away from it.
 *   2. A flat yellow bar (no spill, not fire-coloured) is not found and casts nothing.
 *   3. A flame over sloping ground is found by colour, stands upright at its base,
 *      casts away from it, and flickers only when Firelight flicker is on.
 *   4. Near a strong lamp the character's sun shadow is lifted while scenery sun shadows stay.
 *   5. The pool brightens dark-painted ground (half-tinted by the ground's colour),
 *      is cut by the character's lamp shadow, and stays off on bright-painted ground.
 *   6. Walking a character across the midpoint between two equal lamps fades the shadow
 *      smoothly to zero at the tie instead of jumping.
 *   7. Two runs produce the exact same words (deterministic to the bit).
 *   8. A DEPTH_LIT marker or battle enemy-target cursor (0x31 POLY_G3) gets no halo,
 *      no pool and casts no shadow.
 *   9. A medium-bright floor (sRGB ~0.62, linear ~0.38 < SHADOW_KEEP_FROM) takes a
 *      full-strength lamp shadow, not halved by sRGB shadow-keep.
 *  10. Detected room lights reach scenery and unregistered sprites, respect the
 *      character toggle and leave no light in a subsequent unlit scene.
 *  11. Room shade follows the floor and the sprite in the garden and
 *      portrait room, leaving other rooms with the same lamp counts alone. */
#include <string.h>

#include "common.h"
#include "psyq.h"
#include "pc_scene.h"
#include "gpu/vk_internal.h"
#include "light_pair_twice.comp.spv.h"
#include "system/engine.h"
#include "test/env.h"
static int checks;
#include "test/check.h"

enum { N = 4, W = 96, H = 64, HORIZON = 16, SCREEN = 64, FLOOR = 44 };
typedef struct {
    uint32_t pixels[W * H * N * N];
} Picture;

static float ground(int y) { return (float)(FLOOR * SCREEN) / (float)(y - HORIZON); }

static void piece(int x0, int y0, int x1, int y1, float top, float bottom, uint32_t rgb, uint32_t mode) {
    static const int corners[6][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 0}, {1, 1}, {0, 1}};
    HiVertex v[6];
    for (int i = 0; i < 6; ++i) v[i] = (HiVertex){
        .x = corners[i][0] ? x1 : x0, .y = corners[i][1] ? y1 : y0, .w = 1,
        .r = rgb >> 16, .g = (rgb >> 8) & 255, .b = rgb & 255,
        .mode = DRAW_SURFACE | DRAW_PRECISE | mode, .z = corners[i][1] ? bottom : top,
        .clipMax = (uint32_t)(W - 1) | (H - 1) << 16
    };
    gvkHiDraw(v, 6);
}

/* Mean RGB sum over PS1 rectangle [x0, x1) x [y0, y1). */
static double meanLuma(const Picture* p, int x0, int y0, int x1, int y1) {
    double sum = 0;
    int count = 0;
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            uint32_t w = p->pixels[(y * N + N / 2) * W * N + (x * N + N / 2)];
            sum += (double)(w & 255u) + (double)((w >> 8) & 255u) + (double)((w >> 16) & 255u);
            ++count;
        }
    }
    return count ? sum / (double)count : 0;
}

/* Mean linear channel (shift 0=R, 8=G, 16=B; light() is sRGB^2) over PS1 rectangle [x0, x1) x [y0, y1). */
static double meanLinChannel(const Picture* p, int shift, int x0, int y0, int x1, int y1) {
    double sum = 0;
    int count = 0;
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            double v = (double)((p->pixels[(y * N + N / 2) * W * N + (x * N + N / 2)] >> shift) & 255u) / 255.0;
            sum += v * v;
            ++count;
        }
    }
    return count ? sum / (double)count : 0;
}

typedef struct {
    int mode; /* 0: left lamp+spill, 1: flat yellow bar, 2: left flame over slope,
               * 3: left lamp + scenery wall for sun test, 4: two symmetric lamps,
               * 5: orange DEPTH_LIT marker (lit Gear/cursor),
               * 6: battle 0x31 POLY_G3 enemy-target cursor drawn via DrawPrim,
               * 7: left lamp+spill with a separate floor tile under the shadow (tileRgb),
               * 8: same 0x31 triangle in PC_SCENE_FIELD (control: seen as flame),
               * 9: ground and character only,
               * 10: a wide white lamp with its spill */
    int charX, liftPixels;
    uint32_t groundRgb, tileRgb;
    float sunShadow, lampHalo, lampShadow, lampPool, lampFlicker, flickerTime;
    float top, fixtureGain, fieldContact;
    int figureLight, noFeet;
    int room, outside;
} Case;

static void drawBattleCursor(int x0, int y0, int x1, int y1, float z, int place) {
    POLY_G3 tri = {0};
    setlen(&tri, 6);
    tri.code = 0x31; /* battleBlinkingPolyBuffer: untextured opaque G3 with raw bit */
    setRGB0(&tri, 0xFF, 0x58, 0x10);
    setRGB1(&tri, 0xE4, 0x54, 0x29);
    setRGB2(&tri, 0xFF, 0x30, 0x08);
    tri.x0 = (s16)x0; tri.y0 = (s16)y0;
    tri.x1 = (s16)x1; tri.y1 = (s16)y0;
    tri.x2 = (s16)((x0 + x1) / 2); tri.y2 = (s16)y1;
    sceneSetLampHalos(2);
    sceneSetLampShadows(2);
    pcScenePlace(place);
    pcSceneDepth(NULL, 0, NULL, 0, 0, NULL, 0, -1);
    gp0SceneDepth(1, z);
    DrawPrim(&tri);
    gp0Flush();
    gp0SceneDepth(0, SCENE_Z_NONE);
    pcScenePlace(PC_SCENE_FIELD);
    sceneSetLampHalos(0);
    sceneSetLampShadows(0);
}

static int renderCase(const Case* c, Picture* out) {
    static const uint16_t zero[W * H];
    VRect rect = {0, 0, W - 1, H - 1};
    gvkUpload(rect, zero, W);
    gvkHiLoad(rect, zero, W, HI_LOAD_REPLICATE, 0, NULL, 0);
    CHECK(gvkSceneBegin(rect, NULL, 0, 0));

    int footY = 44;
    float fz = ground(footY); /* 44 * 64 / 28 = 100.57 */
    piece(0, 0, W, 22, 220, 220, 0x101014, 0);
    piece(0, 22, W, H, ground(22), ground(H), c->groundRgb, 0);

    if (c->mode == 0 || c->mode == 3) {
        /* Left lamp with painted spill at character depth, above the ground. */
        piece(14, 18, 28, 32, fz, fz, 0x5A5448, 0);
        piece(19, 23, 23, 27, fz, fz, 0xFFFFFF, 0);
        if (c->mode == 3) {
            /* Wall far to the left casting a scenery sun shadow leftward, clear of the character's lamp shadow. */
            float wz = ground(54);
            piece(10, 36, 14, 54, wz, wz, 0x404048, 0);
        }
    } else if (c->mode == 1) {
        /* Flat bright yellow bar with no painted spill: must not pass as a lamp. */
        piece(18, 18, 24, 34, fz, fz, 0xF0E650, 0);
    } else if (c->mode == 2) {
        /* Orange flame over sloping ground: top at z=220, bottom at z=fz (100.57).
         * Standing upright at its base (fz), it lights the character at z=fz. */
        piece(16, 22, 24, 44, 220, fz, 0xFF5810, 0);
    } else if (c->mode == 4) {
        /* Two equal lamps aligned to quarter pixels q=4 (center 18.5) and q=19 (center 78.5);
         * exact midpoint is x = 48.5. */
        piece(12, 18, 24, 30, fz, fz, 0x989080, 0);
        piece(16, 22, 20, 26, fz, fz, 0xFFFFFF, 0);
        piece(72, 18, 84, 30, fz, fz, 0x989080, 0);
        piece(76, 22, 80, 26, fz, fz, 0xFFFFFF, 0);
    } else if (c->mode == 5) {
        /* Orange DEPTH_LIT marker (lit Gear / cursor): must not pass as a fire lamp. */
        piece(16, 18, 24, 32, fz * SCENE_Z_LIT, fz * SCENE_Z_LIT, 0xFF5810, 0);
    } else if (c->mode == 6 || c->mode == 8) {
        /* 0x31 POLY_G3 triangle drawn through gp0: marked as battle cursor only in PC_SCENE_BATTLE. */
        drawBattleCursor(14, 16, 28, 34, fz, c->mode == 6 ? PC_SCENE_BATTLE : PC_SCENE_FIELD);
    } else if (c->mode == 7) {
        /* Left lamp+spill with a floor tile under the character's shadow (x=44..66, y=38..50)
         * so changing the tile brightness keeps the lamp's detection identical. */
        piece(14, 18, 28, 32, fz, fz, 0x70685C, 0);
        piece(19, 23, 23, 27, fz, fz, 0xFFFFFF, 0);
        piece(44, 38, 66, 50, ground(38), ground(50), c->tileRgb, 0);
    } else if (c->mode == 10) {
        /* A wide white lamp with its spill: its halo goes past white. */
        piece(8, 12, 44, 40, fz, fz, 0x989080, 0);
        piece(14, 16, 38, 36, fz, fz, 0xFFFFFF, 0);
    }
    /* A jump raises the sprite while its ground point stays put. */
    piece(c->charX - 4, 22 - c->liftPixels, c->charX + 4, footY - c->liftPixels, -fz, -fz, 0x964632, 0);

    SceneParams scene = {0};
    scene.light = (LightParams){
        .on = 1, .up = {0, -1, 0}, .screenZ = SCREEN, .centerX = W / 2, .centerY = HORIZON,
        .focus = 100, .shadow = c->sunShadow, .sun = {0.7071068f, -0.7071068f, 0}, /* sun from right -> sun shadow left */
        .figures = !c->noFeet, .figure = {{((float)c->charX + (c->mode == 4 && c->charX == 48 ? 0.5f : 0.0f) - (float)(W / 2)) * fz / (float)SCREEN, (float)FLOOR, fz}},
        .top = c->top, .figureLight = c->figureLight, .fieldContact = c->fieldContact,
        .fixtureRoom = c->room ? c->room : 315, .fixtureScale = 1, .fixtureGain = c->fixtureGain,
        .lampHalo = c->lampHalo, .lampShadow = c->lampShadow, .lampPool = c->lampPool,
        .lampHeight = 22.0f * fz / (float)SCREEN,
        .lampFlicker = c->lampFlicker, .flickerTime = c->flickerTime,
        .flickerSpeed = 1.8f, .flickerIrregular = 0.6f,
    };
    scene.light.figure[0][3] = (float)c->liftPixels * fz / (float)SCREEN;
    if (c->room) {
        /* Raise the lamps out of direct lighting range. Moving the first
         * lamp across the floor now isolates the change in shade. */
        const RoomLight* first = &roomFixtures(c->room)->light[0];
        scene.light.roomRot[0][0] = scene.light.roomRot[1][1] = scene.light.roomRot[2][2] = 1;
        scene.light.roomTrans[0] = (c->outside ? 5000 : 0) - first->x;
        scene.light.roomTrans[1] = -5000;
        scene.light.roomTrans[2] = fz - first->z;
    }
    gvkSceneEnd(&scene);
    CHECK(gvkHiRead(0, out->pixels, 0, 0, W * N, H * N));
    return 0;
}

/* Refusing just the optional two-view composite must still leave the
 * ordinary lamp passes below available. */
static PFN_vkCreateShaderModule createModule;
static VKAPI_ATTR VkResult VKAPI_CALL refusePair(VkDevice d, const VkShaderModuleCreateInfo* info,
                                                 const VkAllocationCallbacks* alloc, VkShaderModule* module) {
    if (info->codeSize == sizeof(xgSpv_light_pair_twice_comp) &&
        !memcmp(info->pCode, xgSpv_light_pair_twice_comp, info->codeSize))
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    return createModule(d, info, alloc, module);
}

int main(void) {
    testSetEnv("XG_SETTINGS", "none");
    testSetEnv("XG_VK_BACKGROUND_BUILD", "0"); /* finish startup before substituting the loader */
    testSetEnv("XG_SCENE_MSAA", "0");
#ifndef __ANDROID__
    CHECK(SDL_Init(SDL_INIT_VIDEO));
#endif
    CHECK(engineThis() == ENGINE_ENHANCED);
    CHECK(gpuInit(NULL));
    createModule = vkCreateShaderModule;
    vkCreateShaderModule = refusePair;
    CHECK(sceneMakeNow(1));
    vkCreateShaderModule = createModule;
    CHECK(!vk.scene.lightPair && !vk.scene.lightLampPair && vk.scene.lightLampComposite);
    hiresSetColor(HIRES_COLOR_TRUE);
    hiresSetUpscale(N);
    CHECK(gvkHiConfigure(N, HIRES_COLOR_TRUE) == N);
    for (int k = 0; k < LAMP_PASS_COUNT; ++k) CHECK(vk.scene.lamp[k] != VK_NULL_HANDLE);

    static Picture base, lit, alt, mid, again;

    /* A field actor on a flat floor. At the foot the soft contact and
     * silhouette coincide: even together they take at most the original
     * six steps of 5-bit colour. Compare two different floor colours. */
    for (int i = 0; i < 2; ++i) {
        Case field = {.mode = 9, .charX = 42, .groundRgb = i ? 0xB8B0A8 : 0x706860,
                      .sunShadow = 0.45f, .fieldContact = 16.0f, .noFeet = 1};
        CHECK(renderCase(&field, &base) == 0);
        field.noFeet = 0;
        CHECK(renderCase(&field, &lit) == 0);
        CHECK(renderCase(&field, &again) == 0);
        CHECK(!memcmp(&lit, &again, sizeof lit));
        int peak[3] = {0};
        for (int y = 38 * N; y < 50 * N; ++y) {
            for (int x = 20 * N; x < 60 * N; ++x) {
                int at = y * W * N + x;
                for (int k = 0; k < 3; ++k) {
                    int a = (base.pixels[at] >> (8 * k)) & 255;
                    int b = (lit.pixels[at] >> (8 * k)) & 255;
                    if (a - b > peak[k]) peak[k] = a - b;
                }
            }
        }
        for (int k = 0; k < 3; ++k) CHECK(peak[k] >= 47 && peak[k] <= 50);
        CHECK(meanLuma(&lit, 28, 42, 34, 46) < meanLuma(&base, 28, 42, 34, 46));
        CHECK(meanLuma(&lit, 55, 42, 61, 46) == meanLuma(&base, 55, 42, 61, 46));

        /* The ground dot stays below a jump. From there to the shadow's
         * tip the floor darkens continuously, with no second shadow. */
        field.liftPixels = 20;
        field.noFeet = 1;
        CHECK(renderCase(&field, &base) == 0);
        field.noFeet = 0;
        CHECK(renderCase(&field, &lit) == 0);
        for (int x = 23; x <= 42; ++x)
            CHECK(meanLuma(&lit, x, 43, x + 1, 45) < meanLuma(&base, x, 43, x + 1, 45));
        CHECK(meanLuma(&lit, 8, 42, 14, 46) == meanLuma(&base, 8, 42, 14, 46));
        CHECK(meanLuma(&lit, 44, 43, 46, 45) < meanLuma(&base, 44, 43, 46, 45));
    }

    /* 1. Lamp with spill casts shadow away from the lamp (to the right of charX=42). */
    Case c1 = {.mode = 0, .charX = 42, .groundRgb = 0x504840, .lampShadow = 0.0f};
    CHECK(renderCase(&c1, &base) == 0);
    c1.lampShadow = 0.6f;
    CHECK(renderCase(&c1, &lit) == 0);
    double rightBefore = meanLuma(&base, 46, 40, 62, 48);
    double rightAfter = meanLuma(&lit, 46, 40, 62, 48);
    double leftBefore = meanLuma(&base, 28, 40, 38, 48);
    double leftAfter = meanLuma(&lit, 28, 40, 38, 48);
    CHECK(rightBefore - rightAfter > 20.0);
    CHECK(leftBefore - leftAfter < 2.0);

    /* Use a lamp with enough spill to stay lit as the sprite moves.
     * Its shadow starts directly below the sprite with or without sun. */
    for (int sun = 0; sun <= 1; ++sun) {
        Case jump = {.mode = 7, .charX = 42, .groundRgb = 0x504840, .tileRgb = 0x504840,
                     .lampShadow = 0.6f, .liftPixels = 20, .noFeet = 1,
                     .sunShadow = sun ? 0.45f : 0, .fieldContact = sun ? 6.0f : 0};
        CHECK(renderCase(&jump, &base) == 0);
        jump.noFeet = 0;
        CHECK(renderCase(&jump, &lit) == 0);
        for (int x = 42; x <= 55; ++x)
            CHECK(meanLuma(&lit, x, 43, x + 1, 45) < meanLuma(&base, x, 43, x + 1, 45));
    }

    /* 2. Flat yellow bar without spill is not a lamp: changes nothing. */
    Case c2 = {.mode = 1, .charX = 42, .groundRgb = 0x181410, .lampShadow = 0.0f, .lampPool = 0.0f};
    CHECK(renderCase(&c2, &base) == 0);
    c2.lampShadow = 0.6f; c2.lampPool = 0.35f;
    CHECK(renderCase(&c2, &lit) == 0);
    CHECK(memcmp(base.pixels, lit.pixels, sizeof(base.pixels)) == 0);

    /* 3. Flame over sloping ground stands at its base, casts away, flickers only when enabled. */
    Case c3 = {.mode = 2, .charX = 42, .groundRgb = 0x504840, .lampShadow = 0.0f};
    CHECK(renderCase(&c3, &base) == 0);
    c3.lampShadow = 0.6f; c3.lampFlicker = 0.0f; c3.flickerTime = 0.0f;
    CHECK(renderCase(&c3, &lit) == 0);
    CHECK(meanLuma(&base, 46, 40, 62, 48) - meanLuma(&lit, 46, 40, 62, 48) > 15.0);
    c3.flickerTime = 0.25f;
    CHECK(renderCase(&c3, &alt) == 0);
    CHECK(memcmp(lit.pixels, alt.pixels, sizeof(lit.pixels)) == 0); /* flicker off: steady */
    c3.lampFlicker = 0.4f; c3.flickerTime = 0.0f;
    CHECK(renderCase(&c3, &lit) == 0);
    c3.flickerTime = 0.25f;
    CHECK(renderCase(&c3, &alt) == 0);
    CHECK(memcmp(lit.pixels, alt.pixels, sizeof(lit.pixels)) != 0); /* flicker on: varies */

    /* 4. Character's sun shadow (left) is lifted near the lamp; scenery sun shadow (wall at x=10) stays. */
    Case c4 = {.mode = 3, .charX = 42, .groundRgb = 0x504840, .sunShadow = 0.0f, .lampShadow = 0.0f};
    CHECK(renderCase(&c4, &alt) == 0);
    c4.sunShadow = 0.45f;
    CHECK(renderCase(&c4, &base) == 0);
    c4.lampShadow = 0.6f;
    CHECK(renderCase(&c4, &lit) == 0);
    CHECK(meanLuma(&lit, 30, 40, 38, 46) > meanLuma(&base, 30, 40, 38, 46) + 10.0); /* sun shadow lifted */
    CHECK(meanLuma(&lit, 46, 40, 62, 48) < meanLuma(&base, 46, 40, 62, 48) - 20.0); /* lamp shadow cast right */
    double wallNoSun = meanLuma(&alt, 2, 48, 10, 56);
    double wallShadowBefore = meanLuma(&base, 2, 48, 10, 56);
    double wallShadowAfter = meanLuma(&lit, 2, 48, 10, 56);
    CHECK(wallNoSun - wallShadowBefore > 10.0); /* scenery sun shadow is actually cast there */
    CHECK(wallShadowBefore - wallShadowAfter < 1.0 && wallShadowAfter - wallShadowBefore < 1.0); /* scenery stays */

    /* 5. Pool brightens dark-painted ground (half-tinted by the ground's colour, cut by shadow),
     *    stays off on bright-painted ground. */
    Case c5 = {.mode = 0, .charX = 42, .groundRgb = 0x121010, .lampShadow = 0.6f, .lampPool = 0.0f};
    CHECK(renderCase(&c5, &base) == 0);
    c5.lampPool = 0.35f;
    CHECK(renderCase(&c5, &lit) == 0);
    double poolOpen = meanLuma(&lit, 20, 42, 34, 52) - meanLuma(&base, 20, 42, 34, 52);
    double poolShadowed = meanLuma(&lit, 44, 42, 54, 48) - meanLuma(&base, 44, 42, 54, 48);
    CHECK(poolOpen > 15.0);
    CHECK(poolShadowed < poolOpen * 0.5);
    /* Red floor tints the pool redder than green/blue; blue floor tints it bluer than red/green. */
    c5.groundRgb = 0x280A08; c5.lampPool = 0.0f;
    CHECK(renderCase(&c5, &base) == 0);
    c5.lampPool = 0.35f;
    CHECK(renderCase(&c5, &lit) == 0);
    double redR = meanLinChannel(&lit, 0, 20, 42, 34, 52) - meanLinChannel(&base, 0, 20, 42, 34, 52);
    double redG = meanLinChannel(&lit, 8, 20, 42, 34, 52) - meanLinChannel(&base, 8, 20, 42, 34, 52);
    double redB = meanLinChannel(&lit, 16, 20, 42, 34, 52) - meanLinChannel(&base, 16, 20, 42, 34, 52);
    CHECK(redR > 0.002 && redR > redG * 1.4 && redR > redB * 1.4);
    c5.groundRgb = 0x080A28; c5.lampPool = 0.0f;
    CHECK(renderCase(&c5, &base) == 0);
    c5.lampPool = 0.35f;
    CHECK(renderCase(&c5, &lit) == 0);
    double blueR = meanLinChannel(&lit, 0, 20, 42, 34, 52) - meanLinChannel(&base, 0, 20, 42, 34, 52);
    double blueG = meanLinChannel(&lit, 8, 20, 42, 34, 52) - meanLinChannel(&base, 8, 20, 42, 34, 52);
    double blueB = meanLinChannel(&lit, 16, 20, 42, 34, 52) - meanLinChannel(&base, 16, 20, 42, 34, 52);
    CHECK(blueB > 0.002 && blueB > blueR * 1.4 && blueB > blueG * 1.4);
    c5.groundRgb = 0x6E6450; c5.lampPool = 0.0f;
    CHECK(renderCase(&c5, &base) == 0);
    c5.lampPool = 0.35f;
    CHECK(renderCase(&c5, &lit) == 0);
    CHECK(memcmp(base.pixels, lit.pixels, sizeof(base.pixels)) == 0); /* bright ground: no pool */

    /* 6. Smooth walk between two equal lamps: left of midpoint casts right, midpoint fades to ~0,
     *    right of midpoint casts left. */
    Case c6 = {.mode = 4, .charX = 36, .groundRgb = 0x504840, .lampShadow = 0.0f};
    CHECK(renderCase(&c6, &base) == 0);
    c6.lampShadow = 0.6f;
    CHECK(renderCase(&c6, &lit) == 0);
    CHECK(meanLuma(&base, 41, 40, 52, 48) - meanLuma(&lit, 41, 40, 52, 48) > 15.0); /* casts right */
    c6.charX = 48; c6.lampShadow = 0.0f;
    CHECK(renderCase(&c6, &base) == 0);
    c6.lampShadow = 0.6f;
    CHECK(renderCase(&c6, &mid) == 0);
    CHECK(meanLuma(&base, 53, 40, 64, 48) - meanLuma(&mid, 53, 40, 64, 48) < 2.0); /* midpoint fades cleanly */
    CHECK(meanLuma(&base, 32, 40, 43, 48) - meanLuma(&mid, 32, 40, 43, 48) < 2.0);
    c6.charX = 60; c6.lampShadow = 0.0f;
    CHECK(renderCase(&c6, &base) == 0);
    c6.lampShadow = 0.6f;
    CHECK(renderCase(&c6, &alt) == 0);
    CHECK(meanLuma(&base, 44, 40, 55, 48) - meanLuma(&alt, 44, 40, 55, 48) > 15.0); /* casts left */

    /* 7. Determinism: two runs produce the exact same words. */
    Case c7 = {.mode = 2, .charX = 42, .groundRgb = 0x161412, .sunShadow = 0.45f,
               .lampShadow = 0.6f, .lampPool = 0.35f, .lampFlicker = 0.4f, .flickerTime = 1.3f};
    CHECK(renderCase(&c7, &lit) == 0);
    CHECK(renderCase(&c7, &again) == 0);
    CHECK(memcmp(lit.pixels, again.pixels, sizeof(lit.pixels)) == 0);

    /* 8. Orange DEPTH_LIT marker and battle 0x31 enemy-target cursor get no halo, pool or shadow;
     *    the same 0x31 orange triangle in a field (not battle) IS seen as a flame. */
    DRAWENV env;
    SetDefDrawEnv(&env, 0, 0, W, H);
    PutDrawEnv(&env);
    for (int mode = 5; mode <= 6; ++mode) {
        Case c8 = {.mode = mode, .charX = 42, .groundRgb = 0x181410};
        CHECK(renderCase(&c8, &base) == 0);
        c8.lampHalo = 0.11f; c8.lampShadow = 0.6f; c8.lampPool = 0.35f;
        CHECK(renderCase(&c8, &lit) == 0);
        CHECK(memcmp(base.pixels, lit.pixels, sizeof(base.pixels)) == 0);
    }
    Case c8f = {.mode = 8, .charX = 42, .groundRgb = 0x181410};
    CHECK(renderCase(&c8f, &base) == 0);
    c8f.lampHalo = 0.11f; c8f.lampShadow = 0.6f; c8f.lampPool = 0.35f;
    CHECK(renderCase(&c8f, &lit) == 0);
    CHECK(memcmp(base.pixels, lit.pixels, sizeof(base.pixels)) != 0);

    /* 9. Medium-bright floor (sRGB ~0.62, linear ~0.38 < SHADOW_KEEP_FROM=0.45):
     *    lamp shadow keeps its full relative strength (not halved by sRGB shadow-keep),
     *    while painted-light ground (linear > SHADOW_KEEP_TO=0.75) stays protected. */
    Case c9 = {.mode = 7, .charX = 42, .groundRgb = 0x504840, .tileRgb = 0x504840, .lampShadow = 0.0f};
    CHECK(renderCase(&c9, &base) == 0);
    c9.lampShadow = 0.6f;
    CHECK(renderCase(&c9, &lit) == 0);
    double darkBefore = meanLuma(&base, 46, 40, 62, 48);
    double darkRatio = (darkBefore - meanLuma(&lit, 46, 40, 62, 48)) / darkBefore;
    c9.tileRgb = 0x9E968C; c9.lampShadow = 0.0f;
    CHECK(renderCase(&c9, &base) == 0);
    c9.lampShadow = 0.6f;
    CHECK(renderCase(&c9, &lit) == 0);
    double midBefore = meanLuma(&base, 46, 40, 62, 48);
    double midRatio = (midBefore - meanLuma(&lit, 46, 40, 62, 48)) / midBefore;
    c9.tileRgb = 0xE8E0D8; c9.lampShadow = 0.0f;
    CHECK(renderCase(&c9, &base) == 0);
    c9.lampShadow = 0.6f;
    CHECK(renderCase(&c9, &lit) == 0);
    double brightBefore = meanLuma(&base, 46, 40, 62, 48);
    double brightRatio = (brightBefore - meanLuma(&lit, 46, 40, 62, 48)) / brightBefore;
    CHECK(darkRatio > 0.15);
    CHECK(midRatio > darkRatio * 0.90);
    CHECK(brightRatio < 0.02);

    /* 10. A room without placed lights. Keep the original pool and shadows
     * identical in each pair. Sample the floor beside the fire and the
     * lamp-facing edge of a sprite, with and without a registered foot. */
    Case room = {.mode = 2, .charX = 38, .groundRgb = 0x302820, .lampShadow = 0.6f,
                 .lampPool = 0.35f, .top = 0.225f, .figureLight = 1};
    for (int i = 0; i < 3; ++i) {
        room.noFeet = i != 0;
        room.figureLight = i != 2;
        room.fixtureGain = 0;
        CHECK(renderCase(&room, &base) == 0);
        room.fixtureGain = 1;
        CHECK(renderCase(&room, &lit) == 0);
        CHECK(meanLinChannel(&lit, 0, 25, 40, 32, 47) > meanLinChannel(&base, 0, 25, 40, 32, 47));
        if (room.figureLight) {
            CHECK(meanLinChannel(&lit, 0, 34, 25, 36, 41) > meanLinChannel(&base, 0, 34, 25, 36, 41));
        } else {
            for (int y = 22 * N; y < 44 * N; ++y) {
                int start = (y * W + room.charX - 4) * N;
                CHECK(memcmp(lit.pixels + start, base.pixels + start, 8 * N * sizeof(uint32_t)) == 0);
            }
        }
    }
    /* The first render after the fire has no lamp. Neither a flat yellow
     * bar nor a GTE-lit orange marker should become a room light either. */
    room.figureLight = 1;
    const int unlit[] = {9, 1, 5};
    for (int i = 0; i < 3; ++i) {
        room.mode = unlit[i];
        room.fixtureGain = 1;
        CHECK(renderCase(&room, &lit) == 0);
        room.fixtureGain = 0;
        CHECK(renderCase(&room, &base) == 0);
        CHECK(memcmp(base.pixels, lit.pixels, sizeof(base.pixels)) == 0);
    }

    /* 11. The same window in Lacan's memory and the three lamps at
     * Maison's counter must not select either of the two shade patterns. */
    const int places[] = {98, 670, 614, 282};
    room.mode = 9;
    room.fixtureGain = 1;
    room.groundRgb = 0x706860;
    for (int i = 0; i < 4; ++i) {
        room.room = places[i];
        for (int figures = 0; figures <= 1; ++figures) {
            room.figureLight = figures;
            room.outside = 0;
            CHECK(renderCase(&room, &lit) == 0);
            room.outside = 1;
            CHECK(renderCase(&room, &base) == 0);
            if (room.room == 670 || room.room == 282) {
                CHECK(memcmp(base.pixels, lit.pixels, sizeof(base.pixels)) == 0);
                continue;
            }
            CHECK(meanLuma(&base, 44, 40, 56, 48) < meanLuma(&lit, 44, 40, 56, 48));
            double inside = meanLuma(&lit, 35, 25, 41, 41);
            double outside = meanLuma(&base, 35, 25, 41, 41);
            CHECK(figures ? outside < inside : outside == inside);
        }
    }

    /* 12. A halo only adds light. Beside a wide white lamp it is worth more
     * than all the way to white: no channel may wrap round to a dark one. */
    Case glare = {.mode = 10, .charX = 70, .groundRgb = 0x504840};
    CHECK(renderCase(&glare, &base) == 0);
    int white = 0;
    const float halos[] = {0.06f, 0.11f, 0.18f, 1.0f};
    for (int i = 0; i < 4; ++i) {
        glare.lampHalo = halos[i];
        CHECK(renderCase(&glare, &lit) == 0);
        white = 0;
        for (int k = 0; k < W * N * H * N; ++k) {
            uint32_t was = base.pixels[k], now = lit.pixels[k];
            for (int shift = 0; shift < 24; shift += 8) CHECK((now >> shift & 255u) >= (was >> shift & 255u));
            CHECK((now ^ was) >> 24 == 0);
            white += (now & 0xFFFFFFu) == 0xFFFFFFu && (was & 0xFFFFFFu) != 0xFFFFFFu;
        }
    }
    CHECK(white > 100); /* the strongest one does reach white round the lamp */
    gpuShutdown();
    SDL_Quit();
    printf("scene_lamptest: %d checks passed\n", checks);
    return 0;
}
