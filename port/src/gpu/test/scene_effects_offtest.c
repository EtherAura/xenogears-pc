/* Bokeh, water glints, metal sheen, reflections and other lighting effects at
 * Off show the picture of before they existed. The reference is the shipped
 * shaders' own source built without the effects' code
 * (port/tests.d/scene_effects_offtest.cmake), for every pipeline the effect's
 * shader has here, so it cannot hold any of it. Each scene is one its effect
 * acts on, and everything the effect needs
 * stays set at Off but its strength. Whole words are compared: the colour
 * and the top byte. The leaves lie where the clouds' shadows do, so those are
 * compared too. */
#include <stdlib.h>
#include <string.h>
#include "common.h"
#include "psyq.h"
#include "gte_pc.h"
#include "pc_scene.h"
#include "gpu/field_places.h"
#include "gpu/outdoor_fields.h"
#include "gpu/scene_fixtures.h"
#include "gpu/scene_reflections.h"
#include "gpu/vk_internal.h"
#include "system/engine.h"
#include "test/env.h"
static int checks;
#include "test/check.h"

#include "dof_no_bokeh.comp.spv.h"
#include "dof_composite_no_bokeh.comp.spv.h"
#include "dof_pair_no_bokeh.comp.spv.h"
#include "light_before.comp.spv.h"
#include "light_pair_before.comp.spv.h"

/* The narrow picture lies MARGIN columns inside the wide one. HORIZON: the
 * row of the projection centre; SCREEN: the projection distance; FLOOR: how
 * far the ground lies under the eye. */
enum { N = 4, W = 64, H = 48, MARGIN = 8, WIDE = W + 2 * MARGIN + 1, HORIZON = 14, SCREEN = 64, FLOOR = 40 };
typedef struct {
    uint32_t narrow[W * H * N * N];
    uint32_t wide[WIDE * H * N * N];
} Picture;

enum { BOKEH, GLINTS, SHEEN, LEAVES, WATER_LIGHT, HALOS, LAMP_SHADOWS, PARTICLE_PLACE, REFLECT_WATER, REFLECT_FLOOR,
       REFLECT_SEA, EFFECTS };
static const struct {
    const char* name;
    float normal;          /* Medium's strength (scene.c) */
    int parts, part[3][2]; /* columns of the wide picture that each must change when on */
} effects[EFFECTS] = {
    {"bokeh", 4.0f, 1, {{0, WIDE}}},
    {"water glints", 1.0f, 2, {{0, 40}, {46, 76}}}, /* the sea, then the pool */
    {"metal sheen", 0.42f, 1, {{0, WIDE}}},
    {"leaf shadows", 0.21f, 2, {{0, 40}, {50, 62}}}, /* the ground, then the character */
    {"the light water throws", 1.0f, 3, {{46, 52}, {52, 58}, {66, 70}}}, /* a pool's bed, a post and a figure standing in it */
    {"lamp halos", 0.11f, 1, {{12, 25}}}, /* the wall round the lamp */
    {"lamp shadows", 0.6f, 1, {{38, 60}}}, /* the ground behind the character away from the lamp */
    {"particles by place", 1.0f, 1, {{0, WIDE}}},
    {"water reflections", 0.36f, 2, {{20, 30}, {50, 58}}},
    {"floor reflections", -0.20f, 2, {{20, 30}, {50, 58}}},
    {"open sea reflections", 0.36f, 1, {{20, 30}}},
};

/* What the leaves' scene has on their layer: them, clouds of their size (what
 * the reference makes of them), or as before them the clouds of a field or of
 * the world map. */
enum { LEAF_LAYER, SMALL_CLOUDS, FIELD_CLOUDS, MAP_CLOUDS, LAYERS };
static int layer = LEAF_LAYER;
static float leafTint[3]; /* what the game's own tint takes off the picture after it */
/* Extra lamp halo modes for unit checks: 0 normal (lamp + post + flat yellow bar + void),
 * 1 orange fire on a dark wall (no painted spill), 2 orange fire over sloping ground with a mid-depth post. */
static int haloScene;
static float haloFlicker, haloFlickerTime;
static int fixtureRoom, omitFigureLight, strike;

/* The ways a scene is composited, each with pipelines of its own (vk_scene.c). */
static const struct {
    const char* name;
    int wide, paired, dust, glare;
} forms[] = {
    {"narrow alone", 0, 0, 0, 0},      {"wide and narrow apart", 1, 0, 0, 0}, {"wide and narrow paired", 1, 1, 0, 0},
    {"paired, dust", 1, 1, 1, 0},      {"paired, dust and glare", 1, 1, 1, 1},
};

/* ---- the reference's pipelines, in place of the shipped ones */

static struct {
    VkPipeline* slot;
    VkPipeline shipped, without;
} swaps[LIGHT_PASS_COUNT + DOF_PASS_COUNT + 32];
static int swapCount;

/* The pipeline in `slot` again from `code`, with specialization constant
 * `id` (< 0: none) as sceneCompile gives it. A slot the device leaves empty
 * stays empty. */
static int without(VkPipeline* slot, const uint32_t* code, size_t size, VkPipelineLayout layout, int id, int32_t value) {
    if (*slot == VK_NULL_HANDLE) return 0;
    VkSpecializationMapEntry entry = {(uint32_t)id, 0, sizeof(value)};
    VkSpecializationInfo constant = {1, &entry, sizeof(value), &value};
    VkComputePipelineCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = layout};
    ci.stage = (VkPipelineShaderStageCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
        .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = shaderModule(code, size), .pName = "main",
        .pSpecializationInfo = id < 0 ? NULL : &constant};
    VkPipeline made = computePipeline(&ci);
    vkDestroyShaderModule(vk.device, ci.stage.module, NULL);
    CHECK(made != VK_NULL_HANDLE);
    swaps[swapCount].slot = slot;
    swaps[swapCount].shipped = *slot;
    swaps[swapCount++].without = made;
    return 0;
}

static int lightBefore(void) {
    const uint32_t *code = xgSpv_light_before_comp, *pair = xgSpv_light_pair_before_comp;
    size_t size = sizeof(xgSpv_light_before_comp), pairSize = sizeof(xgSpv_light_pair_before_comp);
    VkPipelineLayout layout = vk.scene.lightLayout;
    CHECK(without(&vk.scene.light, code, size, layout, -1, 0) == 0);
    for (int pass = 0; pass < LIGHT_PASS_COUNT; ++pass)
        CHECK(without(&vk.scene.lightOnly[pass], code, size, layout, 0, pass) == 0);
    CHECK(without(&vk.scene.lightPair, pair, pairSize, layout, -1, 0) == 0);
    CHECK(without(&vk.scene.lightDustPair, pair, pairSize, layout, 0, LIGHT_COMPOSITE) == 0);
    CHECK(without(&vk.scene.lightClearPair, pair, pairSize, layout, 1, VK_TRUE) == 0);
    CHECK(without(&vk.scene.lightWater, code, size, layout, 0, LIGHT_COMPOSITE) == 0);
    CHECK(without(&vk.scene.lightWaterPair, pair, pairSize, layout, 0, LIGHT_COMPOSITE) == 0);
    CHECK(without(&vk.scene.lightLampComposite, code, size, layout, 0, LIGHT_COMPOSITE) == 0);
    CHECK(without(&vk.scene.lightLampPair, pair, pairSize, layout, -1, 0) == 0);
    CHECK(without(&vk.scene.lightLampDustPair, pair, pairSize, layout, 0, LIGHT_COMPOSITE) == 0);
    CHECK(without(&vk.scene.lightLampClearPair, pair, pairSize, layout, 1, VK_TRUE) == 0);
    CHECK(without(&vk.scene.lightWaterLamp, code, size, layout, 0, LIGHT_COMPOSITE) == 0);
    CHECK(without(&vk.scene.lightWaterLampPair, pair, pairSize, layout, 0, LIGHT_COMPOSITE) == 0);
    CHECK(without(&vk.scene.lightFogPlace, code, size, layout, 0, LIGHT_FOG) == 0);
    CHECK(without(&vk.scene.lightFogPartialPlace, code, size, layout, 0, LIGHT_FOG_PARTIAL) == 0);
    CHECK(without(&vk.scene.particlePlace, code, size, layout, 0, 20) == 0);
    CHECK(without(&vk.scene.particleDrawPlace, code, size, layout, 0, 21) == 0);
    CHECK(without(&vk.scene.particlePair, pair, pairSize, layout, 0, 21) == 0);
    CHECK(without(&vk.scene.particlePairPlace, pair, pairSize, layout, 0, 21) == 0);
    CHECK(without(&vk.scene.filmPair, pair, pairSize, layout, 0, LIGHT_FILM) == 0);
    return 0;
}

static int blurBefore(void) {
    VkPipelineLayout layout = vk.scene.dofLayout;
    CHECK(without(&vk.scene.dof, xgSpv_dof_no_bokeh_comp, sizeof(xgSpv_dof_no_bokeh_comp), layout, -1, 0) == 0);
    for (int pass = 0; pass < DOF_PASS_COUNT; ++pass)
        CHECK(without(&vk.scene.dofOnly[pass], xgSpv_dof_no_bokeh_comp, sizeof(xgSpv_dof_no_bokeh_comp), layout, 0, pass) == 0);
    CHECK(without(&vk.scene.dofComposite, xgSpv_dof_composite_no_bokeh_comp, sizeof(xgSpv_dof_composite_no_bokeh_comp),
                  layout, -1, 0) == 0);
    CHECK(without(&vk.scene.dofPair, xgSpv_dof_pair_no_bokeh_comp, sizeof(xgSpv_dof_pair_no_bokeh_comp), layout, -1, 0) == 0);
    return 0;
}

static void useReference(int on) {
    for (int i = 0; i < swapCount; ++i) *swaps[i].slot = on ? swaps[i].without : swaps[i].shipped;
}

static void dropReference(void) {
    useReference(0);
    deviceIdle(DEVICE_IDLE_FLUSH);
    for (int i = 0; i < swapCount; ++i) vkDestroyPipeline(vk.device, swaps[i].without, NULL);
    swapCount = 0;
}

/* The blur's effect has a reference of its own, and those of the lighting
 * one together: its pipelines are many and slow to make. */
static int makeReference(int effect) {
    static int lighting = -1;
    if (lighting == (effect != BOKEH)) return 0;
    dropReference();
    lighting = effect != BOKEH;
    return lighting ? lightBefore() : blurBefore();
}

/* ---- the scenes */

static int drawWide; /* the wide picture is drawn too */
static int floorBlend; /* not 0: the glints' scene is a blue floor with a patch on it, blended this way */
static float floorDepth; /* the patch's depth relative to the ground */

/* A rectangle of the wide picture's columns x0..x1 and rows y0..y1, at view
 * depth `top` along its top edge and `bottom` along the other (SCENE_Z_NONE:
 * none), in every picture drawn. */
static void piece(int x0, int y0, int x1, int y1, float top, float bottom, uint32_t rgb, uint32_t mode) {
    static const int corners[6][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 0}, {1, 1}, {0, 1}};
    for (int wide = 0; wide <= drawWide; ++wide) {
        int left = wide ? x0 : SDL_max(x0 - MARGIN, 0), right = wide ? x1 : SDL_min(x1 - MARGIN, W);
        if (left >= right) continue;
        HiVertex v[6];
        for (int i = 0; i < 6; ++i) v[i] = (HiVertex){
            .x = corners[i][0] ? right : left, .y = corners[i][1] ? y1 : y0, .w = 1,
            .r = rgb >> 16, .g = (rgb >> 8) & 255, .b = rgb & 255,
            .mode = DRAW_SURFACE | DRAW_PRECISE | mode, .z = corners[i][1] ? bottom : top,
            .clipMax = (uint32_t)((wide ? WIDE : W) - 1) | (H - 1) << 16,
            .rasterShift = drawWide && !wide ? MARGIN : 0
        };
        /* Vary W on the additive patch so it uses the ordered lists on the
         * fallback, even when constant-W rectangles get a pass of their own. */
        if (floorBlend == 1 && (mode & DRAW_SEMI))
            for (int i = 0; i < 6; ++i) v[i].w = corners[i][1] ? 0.5f : 1.0f;
        if (wide) gvkHiDrawWide(v, 6);
        else gvkHiDraw(v, 6);
    }
}

/* The level ground's depth at a row under the horizon. */
static float ground(int y) { return (float)(FLOOR * SCREEN) / (float)(y - HORIZON); }

enum { FOOT = 36 }; /* the row the figure in the pool stands at */

/* The glints' scene as level ground with a blue quad on it from the game's own packet, whose near edge lies on the
 * ground. In degrees: how far the camera looks down, and how far the quad slants up from level. */
static struct {
    int drawn;
    float pitch, slant;
} packetPool;

/* The depth at a row of a surface through the ground at the quad's near edge that slants up from level by so much. */
static float packetDepth(int y, float slant) {
    enum { NEAR_EDGE = 44 };
    float down = packetPool.pitch * SDL_PI_F / 180, turn = down + slant * SDL_PI_F / 180;
    float edge = (float)(NEAR_EDGE - HORIZON) / SCREEN, row = (float)(y - HORIZON) / SCREEN;
    return FLOOR / (SDL_sinf(down) + edge * SDL_cosf(down)) *
           ((SDL_sinf(turn) + edge * SDL_cosf(turn)) / (SDL_sinf(turn) + row * SDL_cosf(turn)));
}

/* That packet, its corners recorded as the GTE projects them. */
static void drawPacketPool(void) {
    static POLY_F4 pool;
    s16* xy[] = {&pool.x0, &pool.x1, &pool.x2, &pool.x3};
    SetPolyF4(&pool); SetSemiTrans(&pool, 1); setRGB0(&pool, 20, 120, 220);
    for (int k = 0; k < 4; ++k) {
        xy[k][0] = k & 1 ? 56 : 8; xy[k][1] = k < 2 ? 24 : 44;
        GtePrecise at = {.valid = 1, .x = xy[k][0], .y = xy[k][1], .z = packetDepth(xy[k][1], packetPool.slant),
                         .screen = SCREEN, .center = {(W / 2) << 16, HORIZON << 16}};
        memcpy(&at.word, xy[k], sizeof(at.word));
        gtePrecisionRecord(xy[k], &at);
    }
    gp0SceneDepth(1, packetDepth(34, 0));
    DrawPrim(&pool);
    gp0Flush();
    gp0SceneDepth(0, SCENE_Z_NONE);
}

/* marks: the depth marks the game's packets carry while the effect is on
 * (gp0.c). Before the effect there were none. */
static void drawScene(int effect, int marks) {
    float wet = marks ? SCENE_Z_WET : 1, lit = marks ? SCENE_Z_LIT : 1;
    if (packetPool.drawn) {
        piece(0, 0, WIDE, 20, 200, 200, 0x907860, 0);
        piece(0, 20, WIDE, H, packetDepth(20, 0), packetDepth(H, 0), 0x6E6450, 0);
        drawPacketPool();
    } else if (floorBlend) {
        piece(0, 0, WIDE, 20, 200, 200, 0x907860, 0);
        piece(0, 20, WIDE, H, ground(20), ground(H), 0x3C5AA0, 0);
        piece(26, 24, 56, 46, ground(24) * wet * floorDepth, ground(46) * wet * floorDepth, 0x202020,
              DRAW_SEMI | (uint32_t)floorBlend << DRAW_SEMI_SHIFT);
    } else if (effect == BOKEH) {
        /* Lamps in the blurred distance, by a near post and one in focus. */
        piece(0, 0, WIDE, H, 200, 200, 0x101820, 0);
        piece(30, 8, 36, 40, 50, 50, 0x807060, 0);
        piece(50, 8, 54, 40, 100, 100, 0x607080, 0);
        static const int lamps[][2] = {{4, 22}, {20, 14}, {25, 34}, {44, 24}, {62, 30}};
        for (size_t i = 0; i < SDL_arraysize(lamps); ++i)
            piece(lamps[i][0], lamps[i][1], lamps[i][0] + 1, lamps[i][1] + 1, 200, 200, 0xFFFFFF, 0);
    } else if (effect == REFLECT_WATER || effect == REFLECT_FLOOR) {
        /* Two patches: opaque and blended. On the same blue ground to
         * their sides, no mark. A nearer post or sprite cuts each patch. */
        uint32_t tag = marks ? DRAW_REFLECT : 0;
        piece(0, 0, WIDE, 20, 200, 200, 0x907860, 0);
        piece(0, 20, WIDE, H, ground(20), ground(H), 0x1E4696, 0);
        piece(16, 20, 40, H, ground(20), ground(H), 0x1E4696, tag);
        piece(44, 20, 70, H, ground(20) * wet, ground(H) * wet, 0x2068BA, DRAW_SEMI | tag);
        piece(20, 9, 30, 30, ground(30), ground(30), 0xF0A040, 0);
        piece(50, 9, 58, 34, -ground(34), -ground(34), 0xB04010, 0);
    } else if (effect == REFLECT_SEA) {
        /* The open sea, where nothing has a depth, under a sky far behind it. A post stands in it and a walkway
         * hangs high above. To the right there is nothing at all, with a post as far off as the first. */
        piece(0, 0, WIDE, 16, 900, 900, 0x907860, 0);
        piece(0, 16, 66, H, SCENE_Z_NONE, SCENE_Z_NONE, 0x1E4696, 0);
        piece(66, 16, WIDE, H, SCENE_Z_NONE, SCENE_Z_NONE, 0x000000, 0);
        piece(20, 9, 30, 36, ground(36), ground(36), 0xF0A040, 0);
        piece(46, 24, 60, 32, 0.5f * ground(32), 0.5f * ground(32), 0x907860, 0);
        piece(70, 9, 76, 36, ground(36), ground(36), 0xF0A040, 0);
    } else if (effect == GLINTS || effect == WATER_LIGHT) {
        /* The open sea, where nothing has a depth, and a pool blended over
         * level ground in front of a wall. For the light it throws, a post
         * and a figure stand in it. */
        piece(0, 0, WIDE, H, SCENE_Z_NONE, SCENE_Z_NONE, 0x1E4696, 0);
        piece(42, 4, WIDE, 20, 200, 200, 0x907860, 0);
        piece(42, 20, WIDE, H, ground(20), ground(H), 0x6E6450, 0);
        piece(46, 24, 76, 46, ground(24) * wet, ground(46) * wet, 0x1478DC, DRAW_SEMI);
        if (effect == WATER_LIGHT) {
            piece(52, 10, 58, 34, ground(34), ground(34), 0x808080, 0);
            piece(66, 18, 70, FOOT, -ground(FOOT), -ground(FOOT), 0xA08060, 0);
        }
    } else if (effect == LEAVES) {
        /* A character on level ground in front of a wall, and one in white. */
        piece(0, 0, WIDE, 20, 220, 220, 0x605848, 0);
        piece(0, 20, WIDE, H, ground(20), ground(H), 0x6E6450, 0);
        piece(50, 10, 62, 40, -ground(40), -ground(40), 0x964632, 0);
        piece(24, 8, 48, 40, -ground(40), -ground(40), 0xFFFFFF, 0);
    } else if (effect == HALOS) {
        /* Empty black void columns (0..10 and 72..WIDE) flanking a dark room wall. */
        piece(0, 0, WIDE, H, SCENE_Z_NONE, SCENE_Z_NONE, 0x000000, 0);
        if (haloScene == 2) {
            /* Sloping ground behind an orange flame (top z=220, bottom z=110), and a post
             * at z=150 beside the top of the flame: standing upright at its base (z=110),
             * the flame is nearer than the post so the post is NOT cut. */
            piece(10, 4, 72, 44, 220, 110, 0x141418, 0);
            piece(36, 12, 44, 42, 220, 110, 0xFF5810, 0);
            piece(46, 10, 52, 24, 150, 150, 0x141418, 0);
        } else {
            piece(10, 4, 72, 44, 140, 140, 0x141418, 0);
            if (haloScene == 1) {
                /* Orange flame on a dark wall with no painted spill: found by fire colour alone. */
                piece(34, 18, 42, 30, 140, 140, 0xFF5810, 0);
            } else if (haloScene == 3) {
                /* Orange DEPTH_LIT marker (battle target cursor / lit Gear): must produce no halo. */
                piece(34, 18, 42, 30, 140 * lit, 140 * lit, 0xFF5810, 0);
            } else {
                /* Small white lamp with painted spill on the wall, a nearer post to its right,
                 * and a flat bright yellow bar with no spill far to the right (no lamp). */
                piece(14, 18, 25, 30, 140, 140, 0x5A5448, 0);
                piece(18, 22, 21, 26, 140, 140, 0xFFFFFF, 0);
                piece(25, 8, 29, 42, 70, 70, 0x141418, 0);
                piece(56, 12, 60, 36, 140, 140, 0xF0E650, 0);
            }
        }
    } else if (effect == LAMP_SHADOWS) {
        /* Dark ground, a white lamp with painted spill on the left above the ground,
         * and a character sprite standing to its right. */
        float z = ground(36);
        piece(0, 0, WIDE, 20, 220, 220, 0x101014, 0);
        piece(0, 20, WIDE, H, ground(20), ground(H), 0x181410, 0);
        piece(12, 14, 24, 26, z, z, 0x5A5448, 0);
        piece(16, 18, 20, 22, z, z, 0xFFFFFF, 0);
        piece(35, 18, 41, 36, -z, -z, 0x964632, 0);
    } else if (effect == PARTICLE_PLACE) {
        /* Open sky over sandy ground: dust and embers at Off, blowing sand when on. */
        piece(0, 0, WIDE, H, SCENE_Z_NONE, SCENE_Z_NONE, 0x5090D0, 0);
        piece(0, 18, WIDE, H, ground(18), ground(H), 0xC8B088, 0);
    } else {
        /* Panels the game lights itself, and one it does not, on the ground. */
        piece(0, 0, WIDE, 20, 220, 220, 0x605848, 0);
        piece(0, 20, WIDE, H, ground(20), ground(H), 0x6E6450, 0);
        piece(1, 8, 7, 36, 105 * lit, 105 * lit, 0x788296, 0);
        piece(16, 6, 36, 38, 100 * lit, 100 * lit, 0x788296, 0);
        piece(42, 10, 52, 40, 120 * lit, 90 * lit, 0x964632, 0);
        piece(58, 8, 66, 36, 100, 100, 0x788296, 0);
    }
}

/* A direction of the room in the view of a camera that looks down as packetPool's does. */
static void lookingDown(float v[3]) {
    float down = packetPool.pitch * SDL_PI_F / 180, c = SDL_cosf(down), s = SDL_sinf(down), y = v[1], z = v[2];
    v[1] = c * y - s * z;
    v[2] = s * y + c * z;
}

static int beginPicture(int withWide) {
    static const uint16_t zero[WIDE * H];
    VRect narrow = {0, 0, W - 1, H - 1}, wide = {0, 0, WIDE - 1, H - 1};
    drawWide = withWide;
    gvkUpload(narrow, zero, WIDE);
    gvkUploadWide(wide, zero, WIDE);
    gvkHiLoad(narrow, zero, WIDE, HI_LOAD_REPLICATE, 0, NULL, 0);
    CHECK(gvkSceneBegin(narrow, drawWide ? &wide : NULL, drawWide ? MARGIN : 0, 0));
    CHECK(vk.scene.targets == 1 + drawWide);
    return 0;
}

static int readPicture(Picture* result) {
    CHECK(gvkHiRead(0, result->narrow, 0, 0, W * N, H * N));
    if (drawWide) CHECK(gvkHiRead(1, result->wide, 0, 0, WIDE * N, H * N));
    return 0;
}

static int render(int effect, int form, int marks, float strength, Picture* result) {
    CHECK(beginPicture(forms[form].wide) == 0);
    drawScene(effect, marks);
    SceneParams scene = {0};
    if (effect == BOKEH) {
        scene.dof = (DofParams){.focus = 100, .band = 0.1f, .gain = 4, .radius = 2, .tilt = 3, .bokeh = strength};
    } else {
        scene.light = (LightParams){
            .on = 1, .top = 0.225f, .shade = 0.5f, .bounce = 0.5f, .glow = 0.5f, .up = {0, -1, 0}, .screenZ = SCREEN,
            .centerX = W / 2, .centerY = HORIZON, .focus = 100, .shadow = 0.45f, .fogMost = 0.33f, .fogDensity = 1.1f,
            .grade = 1, .gradeArea = 1, .vignette = 0.22f, .figureLight = 1, .shafts = 0.175f, .shaftTime = 1,
            .surfaceTime = 1, .glintDensity = 1, .glintSea = 1, .glare = forms[form].glare,
            .dustCount = forms[form].dust ? 2 : 0, .dustSize = 12, .dustCover = 0.9f,
            .dust = {{30, FLOOR, 98, 0.3f, 1, 0.2f}, {-20, FLOOR, 90, 0.4f, 1, 0.7f}}
        };
        /* Ahead of the eye over the water, behind it before the panels. */
        const float ahead[3] = {0, -0.5f, 0.8660254f}, behind[3] = {0.3f, -0.4f, -0.8660254f};
        memcpy(scene.light.sun, effect == SHEEN ? behind : ahead, sizeof(ahead));
        lookingDown(scene.light.sun);
        lookingDown(scene.light.up);
        if (effect == GLINTS) scene.light.glints = strength;
        else if (effect == SHEEN) scene.light.sheen = strength;
        else if (effect == REFLECT_WATER || effect == REFLECT_FLOOR || effect == REFLECT_SEA) {
            scene.light.reflections = strength;
            scene.light.reflectionLevel = effect == REFLECT_SEA ? FLOOR : 0;
            scene.light.reflectionSea = effect == REFLECT_SEA;
        }
        else if (effect == LEAVES) {
            scene.light.clouds = strength;
            scene.light.cloudSize = layer <= SMALL_CLOUDS ? 34 : 120;
            scene.light.cloudFar = layer != MAP_CLOUDS;
            scene.light.leaves = layer == LEAF_LAYER;
            memcpy(scene.light.leafTint, leafTint, sizeof(leafTint));
        } else if (effect == PARTICLE_PLACE) {
            scene.light.particles = 2;
            scene.light.particleSize = 0.75f;
            scene.light.particleTime = 1;
            scene.light.particleBox = 250;
            scene.light.roomRot[0][0] = scene.light.roomRot[1][1] = scene.light.roomRot[2][2] = 1;
            scene.light.placeKind = strength > 0 ? PLACE_SAND : 0;
        } else if (effect == WATER_LIGHT) {
            scene.light.waterLight = strength;
            scene.light.waterCell = 15.6f; scene.light.waterReach = 112; scene.light.waterTall = 56;
            scene.light.waterDay = scene.light.waterFigures = 1;
            scene.light.figures = 1;
            const float foot[3] = {(68 - MARGIN - W / 2) * ground(FOOT) / SCREEN, FLOOR, ground(FOOT)};
            memcpy(scene.light.figure[0], foot, sizeof(foot));
        } else if (effect == HALOS) {
            scene.light.lampHalo = strength;
            scene.light.lampFlicker = haloFlicker;
            scene.light.flickerTime = haloFlickerTime;
            scene.light.flickerSpeed = 1.8f;
            scene.light.flickerIrregular = 0.6f;
        }
        if (effect == LAMP_SHADOWS) {
            float z = ground(36);
            scene.light.figures = 1;
            scene.light.figure[0][0] = (30.0f - (float)(W / 2)) * z / (float)SCREEN;
            scene.light.figure[0][1] = (float)FLOOR;
            scene.light.figure[0][2] = z;
            scene.light.lampShadow = strength;
            scene.light.lampPool = strength > 0 ? 0.35f : 0;
            scene.light.lampHeight = 18.0f * z / (float)SCREEN;
            scene.light.figureLight = !omitFigureLight;
            scene.light.fixtureRoom = fixtureRoom;
            scene.light.fixtureScale = 0.1f;
            /* Zero means no fixtures in this comparison. Real field 0 can detect lamps. */
            scene.light.fixtureGain = fixtureRoom ? 1 : 0;
            scene.light.roomRot[0][0] = scene.light.roomRot[1][1] = scene.light.roomRot[2][2] = 1;
            /* Put the fire just to the left and in front of the sprite. */
            scene.light.roomTrans[0] = -34;
            scene.light.roomTrans[1] = 32;
            scene.light.roomTrans[2] = z + 16;
            if (strike) {
                scene.light.battleLight[0][0] = -5;
                scene.light.battleLight[0][1] = 21;
                scene.light.battleLight[0][2] = z - 10;
                scene.light.battleLight[0][3] = 65;
                scene.light.battleLight[1][0] = 1;
                scene.light.battleLight[1][1] = 0.32f;
                scene.light.battleLight[1][2] = 0.057f;
                scene.light.battleLight[1][3] = 13;
            }
        }
    }
    /* Without the paired pipelines each picture has a composite of its own. */
    VkPipeline* pairs[] = {&vk.scene.lightPair, &vk.scene.lightDustPair, &vk.scene.lightClearPair,
                           &vk.scene.lightWaterPair, &vk.scene.lightLampPair, &vk.scene.lightLampDustPair,
                           &vk.scene.lightLampClearPair, &vk.scene.lightWaterLampPair,
                           &vk.scene.particlePair, &vk.scene.particlePairPlace, &vk.scene.filmPair,
                           &vk.scene.dofPair};
    VkPipeline saved[SDL_arraysize(pairs)];
    for (size_t i = 0; i < SDL_arraysize(pairs); ++i) {
        saved[i] = *pairs[i];
        if (!forms[form].paired) *pairs[i] = VK_NULL_HANDLE;
    }
    gvkSceneEnd(&scene);
    for (size_t i = 0; i < SDL_arraysize(pairs); ++i) *pairs[i] = saved[i];
    return readPicture(result);
}

/* ---- the comparisons */

/* How many words differ in columns x0..x1 of the wide picture (as seen in
 * the narrow one when wide is 0). */
static int changed(const Picture* a, const Picture* b, int wide, int x0, int x1) {
    int stride = (wide ? WIDE : W) * N, count = 0;
    if (!wide) x0 = SDL_max(x0 - MARGIN, 0), x1 = SDL_min(x1 - MARGIN, W);
    const uint32_t *p = wide ? a->wide : a->narrow, *q = wide ? b->wide : b->narrow;
    for (int y = 0; y < H * N; ++y)
        for (int x = x0 * N; x < x1 * N; ++x) count += p[y * stride + x] != q[y * stride + x];
    return count;
}

/* Every word of the pictures drawn is the reference's. */
static int same(int effect, int form, const char* what, const Picture* before, const Picture* now) {
    int ok = 1;
    for (int wide = 0; wide <= forms[form].wide; ++wide) {
        int count = changed(before, now, wide, 0, WIDE);
        if (!count) continue;
        const uint32_t *p = wide ? before->wide : before->narrow, *q = wide ? now->wide : now->narrow;
        int at = 0, stride = (wide ? WIDE : W) * N;
        while (p[at] == q[at]) ++at;
        fprintf(stderr, "%s, %s, %s: %d words of the %s picture differ from the reference, first (%d, %d): %08x, not %08x\n",
                effects[effect].name, forms[form].name, what, count, wide ? "wide" : "narrow", at % stride, at / stride,
                (unsigned)q[at], (unsigned)p[at]);
        ok = 0;
    }
    return ok;
}

/* The clouds' shadows are as before, in a field and on the world map.
 * `none`: the scene without any. */
static int cloudsAreBefore(int form, const Picture* none) {
    static Picture before, now;
    for (layer = FIELD_CLOUDS; layer < LAYERS; ++layer) {
        useReference(1);
        CHECK(render(LEAVES, form, 1, 0.38f, &before) == 0);
        useReference(0);
        CHECK(render(LEAVES, form, 1, 0.38f, &now) == 0);
        CHECK(same(LEAVES, form, layer == FIELD_CLOUDS ? "a field's clouds" : "the world map's clouds", &before, &now));
        for (int wide = 0; wide <= forms[form].wide; ++wide) CHECK(changed(none, &now, wide, 0, WIDE) > 0);
    }
    layer = LEAF_LAYER;
    return 0;
}

/* What the game's own tint will take off the picture, the leaves leave as it
 * was: a channel that goes whole, and with a tint of half the light every
 * pixel's darker half (white between leaves came out past 255 there, as
 * black). `none`: the scene without any leaves. */
static int tintIsLeft(int form, const Picture* none) {
    static Picture now;
    for (int k = 0; k <= 3; ++k) {
        for (int c = 0; c < 3; ++c) leafTint[c] = k == 3 ? 0.5f : c == k;
        CHECK(render(LEAVES, form, 1, effects[LEAVES].normal, &now) == 0);
        int differ[3] = {0, 0, 0}, less = 0, white = 0;
        for (int i = 0; i < (int)SDL_arraysize(now.narrow); ++i)
            for (int c = 0; c < 3; ++c) {
                int before = none->narrow[i] >> 8 * c & 255, after = now.narrow[i] >> 8 * c & 255;
                differ[c] += after != before;
                less += after < SDL_min(before, 127);
                white += before > 240 && after > before;
            }
        for (int c = 0; c < 3; ++c) CHECK((differ[c] == 0) == (c == k));
        if (k == 3) CHECK(less == 0 && white > 0);
    }
    memset(leafTint, 0, sizeof(leafTint));
    return 0;
}

/* Extra lamp halo invariants: empty void columns stay empty, a flat bright
 * yellow bar is no lamp, a nearer post cuts the halo, fires flicker only when
 * Firelight flicker is on while steady lamps stay steady, a fire over sloping
 * ground stands upright at its base, and a missing lamp pipeline turns lamps
 * off cleanly. */
static int haloLumaAt(const Picture* p, int x, int y) {
    uint32_t w = p->wide[(y * N + N / 2) * WIDE * N + (x * N + N / 2)];
    return (int)(w & 255) + (int)((w >> 8) & 255) + (int)((w >> 16) & 255);
}

static int halosChecked(int form, const Picture* before, const Picture* now) {
    for (int wide = 0; wide <= forms[form].wide; ++wide) {
        /* Empty void columns stay untouched; flat bright yellow bar produces no halo. */
        CHECK(changed(before, now, wide, 0, 10) == 0);
        CHECK(changed(before, now, wide, 72, WIDE) == 0);
        CHECK(changed(before, now, wide, 50, 72) == 0);
    }
    if (form != 2) return 0; /* run the deeper checks once on the paired form */
    /* The nearer post (x=27, z=70) receives much less halo than the wall at the
     * symmetric distance (x=12, z=140) on the other side of the lamp (x=19..20). */
    int wallGain = haloLumaAt(now, 12, 24) - haloLumaAt(before, 12, 24);
    int postGain = haloLumaAt(now, 27, 24) - haloLumaAt(before, 27, 24);
    CHECK(wallGain > 15 && postGain * 3 < wallGain);
    /* Steady lamp does not flicker even when lampFlicker is on. */
    static Picture a, b;
    haloFlicker = 0.4f; haloFlickerTime = 0.0f;
    CHECK(render(HALOS, form, 1, effects[HALOS].normal, &a) == 0);
    haloFlickerTime = 0.25f;
    CHECK(render(HALOS, form, 1, effects[HALOS].normal, &b) == 0);
    CHECK(same(HALOS, form, "steady lamp with flicker", &a, &b));
    /* Missing lamp pipeline turns lamps off cleanly (equals before). */
    VkPipeline saved = vk.scene.lamp[2];
    vk.scene.lamp[2] = VK_NULL_HANDLE;
    haloFlicker = 0.0f;
    CHECK(render(HALOS, form, 1, effects[HALOS].normal, &a) == 0);
    vk.scene.lamp[2] = saved;
    CHECK(same(HALOS, form, "missing lamp pipeline", before, &a));
    /* Orange fire with no painted spill: found by colour, flickers ONLY when lampFlicker > 0. */
    haloScene = 1;
    haloFlicker = 0.0f; haloFlickerTime = 0.0f;
    CHECK(render(HALOS, form, 1, 0.0f, &a) == 0);
    CHECK(render(HALOS, form, 1, effects[HALOS].normal, &b) == 0);
    CHECK(changed(&a, &b, 1, 24, 52) > 0);
    CHECK(changed(&a, &b, 1, 0, 10) == 0);
    haloFlickerTime = 0.25f;
    CHECK(render(HALOS, form, 1, effects[HALOS].normal, &a) == 0);
    CHECK(same(HALOS, form, "fire with flicker off", &b, &a));
    haloFlicker = 0.4f; haloFlickerTime = 0.0f;
    CHECK(render(HALOS, form, 1, effects[HALOS].normal, &a) == 0);
    haloFlickerTime = 0.25f;
    CHECK(render(HALOS, form, 1, effects[HALOS].normal, &b) == 0);
    CHECK(changed(&a, &b, 1, 24, 52) > 0);
    /* Fire over sloping ground stands upright at its base (z=110), so a post at
     * z=150 beside its top is behind the flame and receives the halo uncut. */
    haloScene = 2;
    haloFlicker = 0.0f; haloFlickerTime = 0.0f;
    CHECK(render(HALOS, form, 1, 0.0f, &a) == 0);
    CHECK(render(HALOS, form, 1, effects[HALOS].normal, &b) == 0);
    CHECK(haloLumaAt(&b, 48, 16) - haloLumaAt(&a, 48, 16) > 10);
    /* Orange DEPTH_LIT marker (battle target cursor / lit Gear) gets no halo. */
    haloScene = 3;
    CHECK(render(HALOS, form, 1, 0.0f, &a) == 0);
    CHECK(render(HALOS, form, 1, effects[HALOS].normal, &b) == 0);
    CHECK(same(HALOS, form, "DEPTH_LIT marker has no halo", &a, &b));
    haloScene = 0; haloFlicker = 0.0f; haloFlickerTime = 0.0f;
    /* Missing lamp shadow pipeline turns lamp shadows off cleanly without disabling halos. */
    VkPipeline savedShadow = vk.scene.lamp[5];
    vk.scene.lamp[5] = VK_NULL_HANDLE;
    CHECK(render(HALOS, form, 1, effects[HALOS].normal, &a) == 0);
    vk.scene.lamp[5] = savedShadow;
    CHECK(same(HALOS, form, "missing shadow pipeline leaves halos on", now, &a));
    return 0;
}

static int lampShadowsChecked(int form, const Picture* before, const Picture* now) {
    static Picture lit, plain;
    float level = effects[LAMP_SHADOWS].normal;
    /* The campfire changes just the sprite, the shop lights the room too.
     * Lamp shadows off leaves no local colour, even with a known room. */
    fixtureRoom = 25;
    CHECK(render(LAMP_SHADOWS, form, 1, 0, &lit) == 0);
    CHECK(same(LAMP_SHADOWS, form, "placed lights off", before, &lit));
    CHECK(render(LAMP_SHADOWS, form, 1, level, &lit) == 0);
    for (int wide = 0; wide <= forms[form].wide; ++wide) {
        CHECK(changed(now, &lit, wide, 35, 41) > 0);
        CHECK(changed(now, &lit, wide, 0, 35) == 0 && changed(now, &lit, wide, 41, WIDE) == 0);
    }
    omitFigureLight = 1;
    CHECK(render(LAMP_SHADOWS, form, 1, level, &lit) == 0);
    fixtureRoom = 0;
    CHECK(render(LAMP_SHADOWS, form, 1, level, &plain) == 0);
    CHECK(same(LAMP_SHADOWS, form, "character lighting off", &plain, &lit));
    omitFigureLight = 0;
    fixtureRoom = 44;
    CHECK(render(LAMP_SHADOWS, form, 1, level, &lit) == 0);
    for (int wide = 0; wide <= forms[form].wide; ++wide) CHECK(changed(now, &lit, wide, 0, 35) > 0);
    /* The same lamp in a room without a placed source must light both
     * copies, including when the paired composite reuses a scratch image. */
    fixtureRoom = 315;
    CHECK(render(LAMP_SHADOWS, form, 1, level, &lit) == 0);
    for (int wide = 0; wide <= forms[form].wide; ++wide) {
        CHECK(changed(now, &lit, wide, 20, 35) > 0);
        CHECK(changed(now, &lit, wide, 35, 41) > 0);
    }
    fixtureRoom = 0;
    /* A one-frame strike lights the floor and figure, then leaves no trace
     * in the next scene's block. It needs no lamp or shadow pipeline. */
    strike = 1;
    CHECK(render(LAMP_SHADOWS, form, 1, 0, &lit) == 0);
    for (int wide = 0; wide <= forms[form].wide; ++wide) {
        CHECK(changed(before, &lit, wide, 35, 41) > 0);
        CHECK(changed(before, &lit, wide, 22, 34) > 0);
    }
    strike = 0;
    CHECK(render(LAMP_SHADOWS, form, 1, 0, &plain) == 0);
    CHECK(same(LAMP_SHADOWS, form, "strike ended", before, &plain));
    if (form != 2) return 0;
    static Picture a;
    /* Missing shadow pipeline disables lamp shadows cleanly (equals before). */
    VkPipeline saved = vk.scene.lamp[5];
    vk.scene.lamp[5] = VK_NULL_HANDLE;
    CHECK(render(LAMP_SHADOWS, form, 1, effects[LAMP_SHADOWS].normal, &a) == 0);
    vk.scene.lamp[5] = saved;
    CHECK(same(LAMP_SHADOWS, form, "missing shadow pipeline", before, &a));
    /* Missing halo pipeline does NOT disable lamp shadows (equals now). */
    saved = vk.scene.lamp[3];
    vk.scene.lamp[3] = VK_NULL_HANDLE;
    CHECK(render(LAMP_SHADOWS, form, 1, effects[LAMP_SHADOWS].normal, &a) == 0);
    vk.scene.lamp[3] = saved;
    CHECK(same(LAMP_SHADOWS, form, "missing halo pipeline leaves lamp shadows on", now, &a));
    return 0;
}

static int offIsBefore(int effect) {
    static Picture before, now;
    int most[2] = {0, 0}, compared = 0;
    CHECK(makeReference(effect) == 0);
    for (int form = 0; form < (int)SDL_arraysize(forms); ++form) {
        if (effect == BOKEH && forms[form].dust) continue; /* the lighting's, not the blur's */
        useReference(1);
        CHECK(render(effect, form, 0, 0, &before) == 0);
        useReference(0);
        /* As the game draws it at Off, then with the depth marks left in:
         * they are where the effect would act. */
        CHECK(render(effect, form, 0, 0, &now) == 0);
        CHECK(same(effect, form, "Off", &before, &now));
        CHECK(render(effect, form, 1, 0, &now) == 0);
        CHECK(same(effect, form, "Off with the marks", &before, &now));
        /* The scene is one the effect acts on. */
        CHECK(render(effect, form, 1, effects[effect].normal, &now) == 0);
        for (int wide = 0; wide <= forms[form].wide; ++wide) {
            for (int i = 0; i < effects[effect].parts; ++i) {
                CHECK(changed(&before, &now, wide, effects[effect].part[i][0], effects[effect].part[i][1]) > 0);
            }
            if (effect == REFLECT_WATER || effect == REFLECT_FLOOR) {
                CHECK(changed(&before, &now, wide, 0, 16) == 0);
                CHECK(changed(&before, &now, wide, 40, 44) == 0);
                CHECK(changed(&before, &now, wide, 70, WIDE) == 0);
                /* A post obscures the waterline in the left patch. The
                 * right-hand figure's feet are another four rows lower. */
                int stride = (wide ? WIDE : W) * N;
                const uint32_t *a = wide ? before.wide : before.narrow, *b = wide ? now.wide : now.narrow;
                for (int i = 0; i < 2; ++i) {
                    int x = ((i ? 54 : 25) - (wide ? 0 : MARGIN)) * N, foot = (i ? 34 : 30) * N;
                    for (int y = 0; y < foot; ++y) CHECK(a[y * stride + x] == b[y * stride + x]);
                    CHECK(a[(foot + 3 * N) * stride + x] != b[(foot + 3 * N) * stride + x]);
                }
            }
            if (effect == REFLECT_SEA) { /* the post's alone, and only under its foot: not the sky's, nor the walkway's */
                CHECK(changed(&before, &now, wide, 0, 19) == 0);
                CHECK(changed(&before, &now, wide, 31, WIDE) == 0);
                int stride = (wide ? WIDE : W) * N, x = (25 - (wide ? 0 : MARGIN)) * N;
                const uint32_t *a = wide ? before.wide : before.narrow, *b = wide ? now.wide : now.narrow;
                for (int y = 0; y < 36 * N; ++y) CHECK(a[y * stride + x] == b[y * stride + x]);
                CHECK(a[39 * N * stride + x] != b[39 * N * stride + x]);
            }
            most[wide] = SDL_max(most[wide], changed(&before, &now, wide, 0, WIDE));
        }
        /* The reference has none of it, whatever strength it is given (it
         * takes leaves for clouds). */
        static Picture asked, clouds;
        useReference(1);
        CHECK(render(effect, form, 1, effects[effect].normal, &asked) == 0);
        if (effect == LEAVES) {
            layer = SMALL_CLOUDS;
            CHECK(render(effect, form, 1, effects[effect].normal, &clouds) == 0);
            layer = LEAF_LAYER;
        }
        CHECK(same(effect, form, "the reference asked for the effect", effect == LEAVES ? &clouds : &before, &asked));
        useReference(0);
        if (effect == LEAVES) CHECK(cloudsAreBefore(form, &before) == 0 && tintIsLeft(form, &before) == 0);
        if (effect == HALOS) CHECK(halosChecked(form, &before, &now) == 0);
        if (effect == LAMP_SHADOWS) CHECK(lampShadowsChecked(form, &before, &now) == 0);
        ++compared;
    }
    printf("%s: Off is as before in %d ways of drawing; Medium changes up to %d words of the narrow picture, %d of the wide\n",
           effects[effect].name, compared, most[0], most[1]);
    return 0;
}

/* The same paint everywhere. Only the final depth identifies the sprite.
 * The post covers its middle, but fails the mask check on its right. */
static int mattePicture(const SceneParams* scene, int batched, int stripes, Picture* result) {
    static const struct {
        int left, right;
        float depth;
        uint32_t mode;
    } strips[] = {
        {0, WIDE, SCENE_Z_NONE, 0}, {16, WIDE, 200, 0},
        {24, 40, -100, 0}, {40, 56, -100, DRAW_SET_MASK}, {32, 56, 80, DRAW_CHECK_MASK},
        {56, 64, SCENE_Z_SHARP, 0}, {64, WIDE, 100 * SCENE_Z_LIT, 0}
    };
    CHECK(beginPicture(1) == 0);
    for (size_t i = 0; i < SDL_arraysize(strips); ++i) {
        if (batched) gvkHiPacketBegin();
        piece(strips[i].left, 0, strips[i].right, H, strips[i].depth, strips[i].depth, 0xE8AC42, strips[i].mode);
        if (batched) gvkHiPacketEnd();
        else gvkBarrier();
    }
    if (stripes == 1) {
        piece(28, 0, 29, H, -100, -100, 0x171C27, 0);
        piece(31, 0, 32, H, -100, -100, 0x171C27, 0);
    } else if (stripes == 2) {
        piece(32, 0, 33, H, 80, 80, 0x171C27, 0);
    }
    gvkSceneEnd(scene);
    return readPicture(result);
}

/* The post cuts the figure into two visible strips in both pictures. */
static int filmStrips(const Picture* mixed, const Picture* room, const Picture* figure) {
    for (int wide = 0; wide <= 1; ++wide) {
        CHECK(changed(room, mixed, wide, 0, 24) == 0);
        CHECK(changed(figure, mixed, wide, 24, 32) == 0);
        CHECK(changed(room, mixed, wide, 32, 40) == 0);
        CHECK(changed(figure, mixed, wide, 40, 56) == 0);
        CHECK(changed(room, mixed, wide, 56, WIDE) == 0);
    }
    return 0;
}

/* Equal strengths on the room and figure give references for both ways of
 * splitting each effect, with the other effect either on or off. */
static int matteRouting(void) {
    static Picture plain, equal[2][2], mixed;
    const float grainAmount[] = {0, 0.024f};
    CHECK(mattePicture(NULL, 1, 0, &plain) == 0);
    for (int matte = 0; matte <= 1; ++matte) {
        for (int grain = 0; grain <= 1; ++grain) {
            SceneParams scene = {0};
            scene.light.matte = scene.light.matteCharacters = (float)matte;
            scene.light.grain = scene.light.grainCharacters = grainAmount[grain];
            Picture* ref = &equal[matte][grain];
            CHECK(mattePicture(&scene, 0, 0, ref) == 0);
            /* Flat paint has no variation unless grain was explicitly requested. */
            for (int left = 25; left <= 33; left += 8) {
                int varied = 0;
                for (int x = left * N; x < (left + 6) * N; ++x) varied |= ref->wide[x] != ref->wide[left * N];
                CHECK(varied == grain);
            }
        }
    }
    for (int wide = 0; wide <= 1; ++wide) CHECK(changed(&plain, &equal[0][0], wide, 0, WIDE) == 0);
    for (int matte = 0; matte <= 1; ++matte) {
        for (int grain = 0; grain <= 1; ++grain) {
            const Picture *room = &equal[matte][grain], *otherMatte = &equal[1 - matte][grain],
                          *otherGrain = &equal[matte][1 - grain];
            for (int wide = 0; wide <= 1; ++wide) {
                CHECK(changed(room, otherMatte, wide, 24, 32) > 0 && changed(room, otherMatte, wide, 32, 40) > 0);
                CHECK(changed(room, otherGrain, wide, 24, 32) > 0 && changed(room, otherGrain, wide, 32, 40) > 0);
            }
            SceneParams scene = {0};
            scene.light.matte = (float)matte;
            scene.light.matteCharacters = (float)(1 - matte);
            scene.light.grain = scene.light.grainCharacters = grainAmount[grain];
            CHECK(mattePicture(&scene, 1, 0, &mixed) == 0);
            CHECK(filmStrips(&mixed, room, otherMatte) == 0);
            scene.light.matteCharacters = scene.light.matte;
            scene.light.grainCharacters = grainAmount[1 - grain];
            CHECK(mattePicture(&scene, 1, 0, &mixed) == 0);
            CHECK(filmStrips(&mixed, room, otherGrain) == 0);
        }
    }
    /* A stripe softens the adjacent paint on the same side of a silhouette only. */
    SceneParams both = {0};
    both.light.matte = both.light.matteCharacters = 1;
    const Picture* flat = &equal[1][0];
    CHECK(mattePicture(&both, 1, 0, &mixed) == 0);
    for (int wide = 0; wide <= 1; ++wide) CHECK(changed(flat, &mixed, wide, 0, WIDE) == 0);
    CHECK(mattePicture(&both, 1, 1, &mixed) == 0);
    /* The dark line itself stays the same, even against bright paint. */
    static Picture ink;
    CHECK(mattePicture(NULL, 1, 1, &ink) == 0);
    CHECK(changed(&ink, &mixed, 1, 28, 29) == 0);
    for (int wide = 0; wide <= 1; ++wide) {
        CHECK(changed(flat, &mixed, wide, 27, 28) > 0);
        CHECK(changed(flat, &mixed, wide, 32, 40) == 0);
    }
    CHECK(mattePicture(&both, 1, 2, &mixed) == 0);
    for (int wide = 0; wide <= 1; ++wide) {
        CHECK(changed(flat, &mixed, wide, 24, 32) == 0);
        CHECK(changed(flat, &mixed, wide, 33, 34) > 0);
    }
    /* Check the menu strengths and their matching grain, then measure
     * just the matte on a sprite. Its neighbour must stay put. */
    const float characters[] = {0, 0.625f, 0.875f, 1.5f};
    uint32_t last = plain.wide[28 * N];
    for (int level = 1; level <= 3; ++level) {
        SceneParams scene = {0};
        sceneSetMatteCharacters(level);
        sceneParams(&scene);
        CHECK(scene.light.matteCharacters == characters[level]);
        CHECK(scene.light.grainCharacters == 0.014f * characters[level]);
        CHECK(scene.light.matte == 0 && scene.light.grain == 0);
        scene.light.grainCharacters = 0;
        CHECK(mattePicture(&scene, 1, 0, &mixed) == 0);
        uint32_t now = mixed.wide[28 * N];
        /* Amber loses shine, with no lift or grey tint. The RGB ratios
         * stay within a rounding step of the original paint. */
        uint32_t orig = plain.wide[28 * N];
        CHECK((now & 255) < (last & 255));
        for (int shift = 8; shift <= 16; shift += 8) {
            int channel = (now >> shift) & 255;
            CHECK(channel <= (int)((last >> shift) & 255));
            int error = channel * (int)(orig & 255) - (int)((orig >> shift) & 255) * (int)(now & 255);
            CHECK(abs(error) <= (int)(orig & 255));
        }
        CHECK(changed(&plain, &mixed, 1, 32, 40) == 0);
        last = now;
    }
    sceneSetMatteCharacters(0);
    return 0;
}

/* Black beside a bright wall, then a masked sprite one 5-bit step above black. */
static int blackPicture(const SceneParams* scene, Picture* result) {
    CHECK(beginPicture(1) == 0);
    piece(0, 0, 24, H, 200, 200, 0, 0);
    piece(24, 0, 48, H, 200, 200, 0xE8AC42, 0);
    piece(48, 0, WIDE, H, -100, -100, 0x080808, DRAW_SET_MASK);
    gvkSceneEnd(scene);
    return readPicture(result);
}

static int trueBlackLevels(void) {
    static Picture plain, now;
    const uint32_t nearBlack[] = {0x080808, 0x040404, 0};
    CHECK(blackPicture(NULL, &plain) == 0);
    for (int level = 0; level <= 2; ++level) {
        SceneParams scene = {0};
        sceneSetTrueBlacks(level);
        sceneParams(&scene);
        CHECK(sceneLevelSetting("true_blacks") == level && scene.light.trueBlacks == level);
        CHECK(blackPicture(&scene, &now) == 0);
        for (int wide = 0; wide <= 1; ++wide) {
            CHECK(changed(&plain, &now, wide, 0, level ? 48 : WIDE) == 0);
            /* Off, Gentle and Deep leave 8, 4 and 0 respectively, keeping the mask. */
            int x = (wide ? 56 : 56 - MARGIN) * N;
            uint32_t before = wide ? plain.wide[x] : plain.narrow[x];
            uint32_t after = wide ? now.wide[x] : now.narrow[x];
            CHECK(after == ((before & 0xFF000000u) | nearBlack[level]));
        }
        /* The matte and grain would lift black, including at the bright edge. */
        scene.light.matte = 1;
        scene.light.grain = 0.024f;
        CHECK(blackPicture(&scene, &now) == 0);
        for (int wide = 0; wide <= 1; ++wide)
            CHECK((changed(&plain, &now, wide, 0, 24) > 0) == (level == 0));
    }
    sceneSetTrueBlacks(0);
    return 0;
}

static void fixtureView(SceneParams* scene, int place, int room) {
    static const short view[3][3] = {{12288, 0, 0}, {0, 12288, 0}, {0, 0, 12288}};
    static const int here[3];
    pcSceneLoaded();
    pcScenePlace(place);
    pcSceneView(view, here, SCREEN, W / 2, HORIZON, room);
    pcSceneDepth(NULL, 0, NULL, 0, 0, NULL, 0, -1);
    sceneParams(scene);
}

/* The table: a field's rows together, of one kind (the open sea is water), each a part of its page. */
static int reflectionTable(void) {
    int fields = 0;
    for (int i = 0; i < REFLECTORS; ++i) {
        const Reflector *r = reflectorTable + i, *last = i ? r - 1 : NULL;
        CHECK(!last || last->field <= r->field);
        CHECK(r->field < 730 && r->u0 <= r->u1 && r->v0 <= r->v1 && r->kind <= MIRROR_SEA);
        CHECK(r->blended ? r->kind != MIRROR_FLOOR : r->kind != MIRROR_SEA && !(r->page & 3 << 5));
        if (last && last->field == r->field) CHECK(last->kind == r->kind && memcmp(last, r, sizeof(*r)) != 0);
        else ++fields;
    }
    int count, found = 0;
    for (int field = -1; field <= 730; ++field) {
        const Reflector* r = fieldReflectors(field, &count);
        CHECK((r != NULL) == (count > 0));
        for (int i = 0; i < count; ++i) CHECK(r[i].field == field);
        found += count;
    }
    CHECK(found == REFLECTORS);
    printf("reflections: %d surfaces in %d fields\n", (int)REFLECTORS, fields);
    return 0;
}

/* A ship's blue hull is not its sea. Draw the very same blue through
 * different palettes or crops, and check the actual GP0 packet markings. */
static int reflectionTextures(void) {
    static POLY_FT4 face;
    static Picture before, now;
    /* 335: the opaque sea, whose blend mode means nothing. 97: the second of two marble floors. 719: rippling water
     * over nothing, only in its own blend mode, whose level under the eye the packet itself gives. */
    static const struct {
        int field, page, blend, blended, palette, u, v, slant, reflects;
    } cases[] = {{335, 512, 0, 0, 487, 64, 90, 0, 1},  {335, 512, 0, 0, 488, 64, 90, 0, 0},
                 {335, 512, 0, 0, 487, 63, 90, 0, 0},  {335, 512, 0, 0, 487, 64, 90, 90, 0},
                 {335, 512, 1, 0, 487, 64, 90, 0, 1},  {335, 512, 0, 1, 487, 64, 90, 0, 0},
                 {97, 512, 0, 0, 496, 16, 0, 0, 1},    {97, 512, 0, 0, 496, 16, 100, 0, 0},
                 {719, 320, 0, 1, 480, 8, 8, 0, 1},    {719, 320, 3, 1, 480, 8, 8, 0, 1},
                 {719, 320, 1, 1, 480, 8, 8, 0, 0},    {719, 320, 0, 0, 480, 8, 8, 0, 0}};
    static u16 page[256 * 256];
    u16 palette[17 * 256];
    for (size_t i = 0; i < SDL_arraysize(page); ++i) page[i] = 0x0101;
    for (size_t i = 0; i < SDL_arraysize(palette); ++i) palette[i] = 0xE204;
    RECT image = {320, 0, 256, 256}, clut = {0, 480, 256, 17};
    LoadImage(&image, page);
    LoadImage(&clut, palette);
    DRAWENV env;
    SetDefDrawEnv(&env, 0, 0, W, H);
    PutDrawEnv(&env);
    hiresSetPrecision(1);
    packetPool.pitch = 0;
    for (size_t i = 0; i < SDL_arraysize(cases); ++i) {
        for (int on = 0; on <= 1; ++on) {
            sceneSetReflections(on ? 2 : 0);
            SceneParams scene = {0};
            fixtureView(&scene, PC_SCENE_FIELD, cases[i].field);
            CHECK(beginPicture(0) == 0);
            piece(0, 0, WIDE, H, 180, 180, 0x907860, 0);
            SetPolyFT4(&face);
            SetShadeTex(&face, 1);
            SetSemiTrans(&face, cases[i].blended);
            setUVWH(&face, cases[i].u, cases[i].v, 8, 8);
            face.tpage = GetTPage(1, cases[i].blend, cases[i].page, 0);
            face.clut = GetClut(0, cases[i].palette);
            s16* xy[] = {&face.x0, &face.x1, &face.x2, &face.x3};
            for (int k = 0; k < 4; ++k) {
                xy[k][0] = k & 1 ? 56 : 8;
                xy[k][1] = k < 2 ? 24 : 44;
                GtePrecise at = {.valid = 1, .x = xy[k][0], .y = xy[k][1], .z = packetDepth(xy[k][1], cases[i].slant),
                                 .screen = SCREEN, .center = {(W / 2) << 16, HORIZON << 16}};
                memcpy(&at.word, xy[k], sizeof(at.word));
                gtePrecisionRecord(xy[k], &at);
            }
            gp0SceneDepth(1, ground(34));
            DrawPrim(&face);
            gp0Flush();
            gp0SceneDepth(0, SCENE_Z_NONE);
            int through = on && cases[i].blended && cases[i].reflects;
            CHECK(through ? fabsf(gp0SceneWater() - FLOOR) < 0.5f : gp0SceneWater() == 0);
            scene.light.reflectionLevel = gp0SceneWater();
            scene.light.focus = 100; /* (the open sea mirrors nothing far behind the leader) */
            /* A post standing on it. */
            piece(30, 10, 40, 32, ground(32), ground(32), 0xF0A040, 0);
            gvkSceneEnd(&scene);
            CHECK(readPicture(on ? &now : &before) == 0);
        }
        int mirrored = changed(&before, &now, 0, 30, 40);
        printf("field %d, blend %d%s, palette %d, corner %d,%d, slant %d: %d words reflect\n", cases[i].field,
               cases[i].blend, cases[i].blended ? " on" : "", cases[i].palette, cases[i].u, cases[i].v, cases[i].slant, mirrored);
        CHECK((mirrored > 0) == cases[i].reflects);
    }
    sceneSetReflections(0);
    return 0;
}

/* Enabled on its own, only in a field with a matched texture. */
static int reflectionSettings(void) {
    SceneParams scene = {0};
    CHECK(sceneReflections() == 0 && sceneLevelSetting("reflections") == 0);
    float water = 0, floor = 0;
    for (int i = 1; i <= 3; ++i) {
        sceneSetReflections(i);
        CHECK(sceneReflections() == i && sceneLevelSetting("reflections") == i && sceneWantsCopy());
        fixtureView(&scene, PC_SCENE_FIELD, 335);
        CHECK(scene.light.on && scene.light.reflections > water);
        water = scene.light.reflections;
        fixtureView(&scene, PC_SCENE_FIELD, 9);
        CHECK(scene.light.on && scene.light.reflections < floor);
        floor = scene.light.reflections;
        fixtureView(&scene, PC_SCENE_FIELD, 719);
        CHECK(scene.light.on && scene.light.reflections == water && scene.light.reflectionSea);
        fixtureView(&scene, PC_SCENE_FIELD, 424);
        CHECK(scene.light.reflections == 0);
        fixtureView(&scene, PC_SCENE_BATTLE, 335);
        CHECK(scene.light.reflections == 0);
    }
    sceneSetReflections(0);
    fixtureView(&scene, PC_SCENE_FIELD, 335);
    CHECK(scene.light.reflections == 0);
    return 0;
}

/* All fields indoors or at night can light the room. Those without fixed
 * sources need a lamp in view before any light actually falls. */
static int fixtureRouting(void) {
    enum { FIELDS = 730 };
    int daylight = 0, placed = 0, detected = 0, lights = 0;
    SceneParams scene = {0};
    sceneSetLightCharacters(1);
    sceneSetLighting(2);
    sceneSetLampShadows(2);
    for (int field = 0; field < FIELDS; ++field) {
        fixtureView(&scene, PC_SCENE_FIELD, field);
        CHECK(scene.light.on && scene.light.top > 0);
        if (fieldOutdoors(field)) {
            CHECK(scene.light.fixtureGain == 0 && !roomFixtures(field));
            ++daylight;
        } else {
            CHECK(!fieldForest(field) && !fieldOpenSky(field) && !fieldPainted(field) && !fieldNoSea(field));
            CHECK(scene.light.lampHeight > 0 && scene.light.fixtureGain > 0 && scene.light.fixtureRoom == field);
            const RoomFixtures* fixtures = roomFixtures(scene.light.fixtureRoom);
            if (fixtures) {
                CHECK(scene.light.fixtureScale == 1); /* the usual field view, scaled by three */
                ++placed;
                lights += fixtures->count;
            } else ++detected;
        }
    }
    CHECK(daylight == 85 && placed == 21 && detected == 624);
    CHECK(lights == 67);
    static const int invalid[] = {-1, FIELDS, PC_SCENE_FIELD_ROOMS - 1, PC_SCENE_FIELD_ROOMS};
    for (size_t i = 0; i < SDL_arraysize(invalid); ++i) {
        fixtureView(&scene, PC_SCENE_FIELD, invalid[i]);
        CHECK(scene.light.top > 0 && scene.light.fixtureGain == 0);
    }
    /* Use an otherwise eligible room number to test the place gate independently. */
    static const int other[] = {PC_SCENE_BATTLE, PC_SCENE_BATTLING, PC_SCENE_WORLDMAP};
    for (size_t i = 0; i < SDL_arraysize(other); ++i) {
        fixtureView(&scene, other[i], 25);
        CHECK(scene.light.top > 0 && scene.light.fixtureGain == 0);
    }
    /* A seated actor can have no registered foot and still take the fire's light. */
    fixtureView(&scene, PC_SCENE_FIELD, 25);
    CHECK(scene.light.fixtureRoom == 25 && scene.light.fixtureGain == 1 && scene.light.fixtureScale == 1);
    CHECK(scene.light.figureLight && scene.light.figures == 0 && scene.light.battleLight[0][3] == 0);
    sceneSetLightCharacters(0);
    sceneParams(&scene);
    CHECK(!scene.light.figureLight);
    sceneSetLightCharacters(1);
    sceneSetLighting(0);
    sceneParams(&scene);
    CHECK(scene.light.fixtureGain == 0);
    fixtureView(&scene, PC_SCENE_FIELD, 0);
    CHECK(scene.light.fixtureGain == 0);
    sceneSetLighting(2);
    sceneSetLampShadows(0);
    sceneParams(&scene);
    CHECK(scene.light.fixtureGain == 0);
    fixtureView(&scene, PC_SCENE_FIELD, 25);
    CHECK(scene.light.fixtureGain == 0);
    return 0;
}

static int fixtureSettings(void) {
    int characters = sceneLightCharacters(), lighting = sceneLighting(), shadows = sceneLampShadows();
    int failed = fixtureRouting();
    sceneSetLightCharacters(characters);
    sceneSetLighting(lighting);
    sceneSetLampShadows(shadows);
    return failed;
}

/* Exercise the setting through the field view too. In Blackmoon Forest the
 * former Subtle is now Medium, the strength used in the render checks. */
static int leafLevels(void) {
    static const short view[3][3] = {{4096, 0, 0}, {0, 4096, 0}, {0, 0, 4096}};
    static const int here[3];
    static const float strength[] = {0, 0.105f, 0.21f, 0.42f};
    pcSceneLoaded();
    pcSceneView(view, here, SCREEN, W / 2, HORIZON, 22);
    pcSceneDepth(NULL, 0, NULL, 0, 0, NULL, 0, -1);
    for (int level = 3; level >= 0; --level) {
        SceneParams scene = {0};
        sceneSetLeafShadows(level);
        sceneParams(&scene);
        CHECK(scene.light.leaves == (level != 0));
        CHECK(scene.light.clouds == strength[level]);
    }
    CHECK(strength[2] == effects[LEAVES].normal);
    return 0;
}

/* A blend that only darkens (B - F, 2) is a character's own shadow: on a blue
 * floor it does not sparkle, where a pool (B + F/4, 3) does. A fully additive
 * layer (B + F, 1) sparkles on its bed but not in the air above it. */
static int shadowIsNoWater(void) {
    static const struct {
        int blend;
        float depth;
        int water;
    } patches[] = {{2, 1, 0}, {3, 1, 1}, {1, 1, 1}, {1, 0.5f, 0}};
    static Picture plain, now;
    for (size_t i = 0; i < SDL_arraysize(patches); ++i) {
        floorBlend = patches[i].blend;
        floorDepth = patches[i].depth;
        CHECK(render(GLINTS, 0, 1, 0, &plain) == 0);
        CHECK(render(GLINTS, 0, 1, effects[GLINTS].normal, &now) == 0);
        CHECK((changed(&plain, &now, 0, 0, WIDE) > 0) == patches[i].water);
    }
    floorBlend = 0;
    return 0;
}

/* Of what the game blends over the ground, what lies level is water, and what slants as the splash round a fall's foot
 * does. A beam of light is steeper and a puff of smoke faces the eye: they do not sparkle (gp0.c liesAsWater). */
static int standingIsNoWater(void) {
    static const struct {
        float pitch, slant;
        int water;
    } quads[] = {{0, 0, 1}, {0, 42, 1}, {0, 46, 0}, {0, 90, 0}, {50, 0, 1}, {50, 40, 0}, {65, 25, 1}};
    static const int here[3];
    static Picture plain, now;
    DRAWENV env;
    SetDefDrawEnv(&env, 0, 0, W, H);
    PutDrawEnv(&env);
    hiresSetPrecision(1);
    sceneSetWaterGlints(2); /* (the packets carry the marks by the setting) */
    packetPool.drawn = 1;
    for (size_t i = 0; i < SDL_arraysize(quads); ++i) {
        packetPool.pitch = quads[i].pitch;
        packetPool.slant = quads[i].slant;
        short c = (short)(4096 * SDL_cosf(quads[i].pitch * SDL_PI_F / 180)), s = (short)(4096 * SDL_sinf(quads[i].pitch * SDL_PI_F / 180));
        const short view[3][3] = {{4096, 0, 0}, {0, c, (short)-s}, {0, s, c}};
        pcSceneView(view, here, SCREEN, W / 2, HORIZON, 0);
        pcSceneDepth(NULL, 0, NULL, 0, 0, NULL, 0, -1);
        CHECK(render(GLINTS, 0, 1, 0, &plain) == 0);
        CHECK(render(GLINTS, 0, 1, effects[GLINTS].normal, &now) == 0);
        int sparkles = changed(&plain, &now, 0, 0, WIDE);
        printf("a quad %g degrees from level, the camera looking %g down: %d words sparkle\n", quads[i].slant, quads[i].pitch, sparkles);
        CHECK((sparkles > 0) == quads[i].water);
    }
    packetPool.drawn = 0;
    sceneSetWaterGlints(0);
    return 0;
}

int main(void) {
    testSetEnv("XG_SETTINGS", "none");
#ifndef __ANDROID__
    CHECK(SDL_Init(SDL_INIT_VIDEO));
#endif
    /* With no settings the Enhanced engine leaves metal sheen and leaf
     * shadows off; it is the setting that does, not the engine. */
    CHECK(engineThis() == ENGINE_ENHANCED);
    CHECK(sceneMetalSheen() == 0 && sceneLeafShadows() == 0 && sceneLampHalos() == 0 && sceneLampShadows() == 0);
    sceneSetMetalSheen(2);
    sceneSetLeafShadows(3);
    sceneSetLampHalos(2);
    sceneSetLampShadows(2);
    CHECK(sceneMetalSheen() == 2 && sceneLeafShadows() == 3 && sceneLampHalos() == 2 && sceneLampShadows() == 2);
    sceneSetMetalSheen(0);
    sceneSetLeafShadows(0);
    sceneSetLampHalos(0);
    sceneSetLampShadows(0);
    CHECK(sceneParticlesPlace() == 0);
    sceneSetParticlesPlace(1);
    CHECK(sceneParticlesPlace() == 1);
    sceneSetParticlesPlace(0);
    CHECK(gpuInit(NULL));
    gvkWideTouch(639);
    CHECK(sceneMakeNow(1));
    hiresSetColor(HIRES_COLOR_TRUE);
    hiresSetUpscale(N);
    CHECK(gvkHiConfigure(N, HIRES_COLOR_TRUE) == N);
    if (vk.noLightPair) {
        /* Each view is lit by a draw of its own; the blur, the particles and the film stay paired. */
        CHECK(!vk.scene.lightPair && !vk.scene.lightDustPair && !vk.scene.lightClearPair && !vk.scene.lightWaterPair);
        CHECK(!vk.scene.lightLampPair && !vk.scene.lightLampDustPair && !vk.scene.lightLampClearPair && !vk.scene.lightWaterLampPair);
        CHECK(vk.scene.lightWater && vk.scene.lightLampComposite && vk.scene.lightWaterLamp);
        CHECK(vk.scene.dofPair && vk.scene.particlePair && vk.scene.filmPair);
    } else {
        CHECK(vk.scene.lightPair && vk.scene.lightDustPair && vk.scene.lightClearPair && vk.scene.dofPair);
        CHECK(vk.scene.lightWater && vk.scene.lightWaterPair);
        CHECK((vk.scene.lightLampPair == VK_NULL_HANDLE) == vk.lampPairOnce);
        CHECK(vk.scene.lightLampComposite && vk.scene.lightLampDustPair && vk.scene.lightLampClearPair);
        CHECK(vk.scene.lightWaterLamp && vk.scene.lightWaterLampPair);
    }
    for (int k = 0; k < LAMP_PASS_COUNT; ++k) CHECK(vk.scene.lamp[k] != VK_NULL_HANDLE);
    CHECK(vk.scene.lightFogPlace && vk.scene.lightFogPartialPlace && vk.scene.particlePlace &&
          vk.scene.particleDrawPlace && vk.scene.particlePairPlace);
    int failed = 0;
    for (int effect = 0; effect < EFFECTS; ++effect) {
        int wrong = offIsBefore(effect);
        if (wrong) fprintf(stderr, "%s: FAILED\n", effects[effect].name);
        failed += wrong;
    }
    failed += shadowIsNoWater();
    failed += standingIsNoWater();
    failed += matteRouting();
    failed += trueBlackLevels();
    failed += reflectionSettings();
    failed += reflectionTable();
    failed += reflectionTextures();
    failed += fixtureSettings();
    failed += leafLevels();
    dropReference();
    gpuShutdown();
    SDL_Quit();
    if (failed) return 1;
    printf("scene_effects_offtest: %d checks passed\n", checks);
    return 0;
}
