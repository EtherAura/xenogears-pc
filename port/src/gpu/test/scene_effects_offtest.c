/* Bokeh, water glints and metal sheen at Off show the picture of before
 * they existed. The reference is the shipped shaders' own source built
 * without the effect's code (port/tests.d/scene_effects_offtest.cmake), for
 * every pipeline the effect's shader has here, so it cannot hold any of it.
 * Each scene is one its effect acts on, and everything the effect needs
 * stays set at Off but its strength. Whole words are compared: the colour
 * and the top byte. */
#include "gpu/vk_internal.h"
#include "system/engine.h"
#include "test/env.h"
static int checks;
#include "test/check.h"

#include "dof_no_bokeh.comp.spv.h"
#include "dof_composite_no_bokeh.comp.spv.h"
#include "dof_pair_no_bokeh.comp.spv.h"
#include "light_no_glints.comp.spv.h"
#include "light_pair_no_glints.comp.spv.h"
#include "light_no_sheen.comp.spv.h"
#include "light_pair_no_sheen.comp.spv.h"

/* The narrow picture lies MARGIN columns inside the wide one. HORIZON: the
 * row of the projection centre; SCREEN: the projection distance; FLOOR: how
 * far the ground lies under the eye. */
enum { N = 4, W = 64, H = 48, MARGIN = 8, WIDE = W + 2 * MARGIN + 1, HORIZON = 14, SCREEN = 64, FLOOR = 40 };
typedef struct {
    uint32_t narrow[W * H * N * N];
    uint32_t wide[WIDE * H * N * N];
} Picture;

enum { BOKEH, GLINTS, SHEEN, EFFECTS };
static const struct {
    const char* name;
    float normal;          /* Medium's strength (scene.c) */
    int parts, part[2][2]; /* columns of the wide picture that each must change when on */
} effects[EFFECTS] = {
    {"bokeh", 4.0f, 1, {{0, WIDE}}},
    {"water glints", 1.0f, 2, {{0, 40}, {46, 76}}}, /* the sea, then the pool */
    {"metal sheen", 0.42f, 1, {{0, WIDE}}},
};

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
} swaps[LIGHT_PASS_COUNT + DOF_PASS_COUNT + 8];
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

static int lightWithout(const uint32_t* code, size_t size, const uint32_t* pair, size_t pairSize) {
    VkPipelineLayout layout = vk.scene.lightLayout;
    CHECK(without(&vk.scene.light, code, size, layout, -1, 0) == 0);
    for (int pass = 0; pass < LIGHT_PASS_COUNT; ++pass)
        CHECK(without(&vk.scene.lightOnly[pass], code, size, layout, 0, pass) == 0);
    CHECK(without(&vk.scene.lightPair, pair, pairSize, layout, -1, 0) == 0);
    CHECK(without(&vk.scene.lightDustPair, pair, pairSize, layout, 0, LIGHT_COMPOSITE) == 0);
    CHECK(without(&vk.scene.lightClearPair, pair, pairSize, layout, 1, VK_TRUE) == 0);
    return 0;
}

static int makeReference(int effect) {
    if (effect == GLINTS)
        return lightWithout(xgSpv_light_no_glints_comp, sizeof(xgSpv_light_no_glints_comp),
                            xgSpv_light_pair_no_glints_comp, sizeof(xgSpv_light_pair_no_glints_comp));
    if (effect == SHEEN)
        return lightWithout(xgSpv_light_no_sheen_comp, sizeof(xgSpv_light_no_sheen_comp),
                            xgSpv_light_pair_no_sheen_comp, sizeof(xgSpv_light_pair_no_sheen_comp));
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

/* ---- the scenes */

static int drawWide; /* the wide picture is drawn too */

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
        if (wide) gvkHiDrawWide(v, 6);
        else gvkHiDraw(v, 6);
    }
}

/* The level ground's depth at a row under the horizon. */
static float ground(int y) { return (float)(FLOOR * SCREEN) / (float)(y - HORIZON); }

/* marks: the depth marks the game's packets carry while the effect is on
 * (gp0.c). Before the effect there were none. */
static void drawScene(int effect, int marks) {
    float wet = marks ? SCENE_Z_WET : 1, lit = marks ? SCENE_Z_LIT : 1;
    if (effect == BOKEH) {
        /* Lamps in the blurred distance, by a near post and one in focus. */
        piece(0, 0, WIDE, H, 200, 200, 0x101820, 0);
        piece(30, 8, 36, 40, 50, 50, 0x807060, 0);
        piece(50, 8, 54, 40, 100, 100, 0x607080, 0);
        static const int lamps[][2] = {{4, 22}, {20, 14}, {25, 34}, {44, 24}, {62, 30}};
        for (size_t i = 0; i < SDL_arraysize(lamps); ++i)
            piece(lamps[i][0], lamps[i][1], lamps[i][0] + 1, lamps[i][1] + 1, 200, 200, 0xFFFFFF, 0);
    } else if (effect == GLINTS) {
        /* The open sea, where nothing has a depth, and a pool blended over
         * level ground in front of a wall. */
        piece(0, 0, WIDE, H, SCENE_Z_NONE, SCENE_Z_NONE, 0x1E4696, 0);
        piece(42, 4, WIDE, 20, 200, 200, 0x907860, 0);
        piece(42, 20, WIDE, H, ground(20), ground(H), 0x6E6450, 0);
        piece(46, 24, 76, 46, ground(24) * wet, ground(46) * wet, 0x1478DC, DRAW_SEMI);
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

static int render(int effect, int form, int marks, float strength, Picture* result) {
    static const uint16_t zero[WIDE * H];
    VRect narrow = {0, 0, W - 1, H - 1}, wide = {0, 0, WIDE - 1, H - 1};
    drawWide = forms[form].wide;
    gvkUpload(narrow, zero, WIDE);
    gvkUploadWide(wide, zero, WIDE);
    gvkHiLoad(narrow, zero, WIDE, HI_LOAD_REPLICATE, 0, NULL, 0);
    CHECK(gvkSceneBegin(narrow, drawWide ? &wide : NULL, drawWide ? MARGIN : 0, 0));
    CHECK(vk.scene.targets == 1 + drawWide);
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
        memcpy(scene.light.sun, effect == GLINTS ? ahead : behind, sizeof(ahead));
        if (effect == GLINTS) scene.light.glints = strength;
        else scene.light.sheen = strength;
    }
    /* Without the paired pipelines each picture has a composite of its own. */
    VkPipeline* pairs[] = {&vk.scene.lightPair, &vk.scene.lightDustPair, &vk.scene.lightClearPair, &vk.scene.dofPair};
    VkPipeline saved[SDL_arraysize(pairs)];
    for (size_t i = 0; i < SDL_arraysize(pairs); ++i) {
        saved[i] = *pairs[i];
        if (!forms[form].paired) *pairs[i] = VK_NULL_HANDLE;
    }
    gvkSceneEnd(&scene);
    for (size_t i = 0; i < SDL_arraysize(pairs); ++i) *pairs[i] = saved[i];
    CHECK(gvkHiRead(0, result->narrow, 0, 0, W * N, H * N));
    if (drawWide) CHECK(gvkHiRead(1, result->wide, 0, 0, WIDE * N, H * N));
    return 0;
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
                /* GPU ordering marks no blended water: only the sea glints. */
                if (effect == GLINTS && i == 1 && vk.orderedEnabled) continue;
                CHECK(changed(&before, &now, wide, effects[effect].part[i][0], effects[effect].part[i][1]) > 0);
            }
            most[wide] = SDL_max(most[wide], changed(&before, &now, wide, 0, WIDE));
        }
        /* The reference has none of it, whatever strength it is given. */
        useReference(1);
        CHECK(render(effect, form, 1, effects[effect].normal, &now) == 0);
        CHECK(same(effect, form, "the reference asked for the effect", &before, &now));
        useReference(0);
        ++compared;
    }
    printf("%s: Off is as before in %d ways of drawing; Medium changes up to %d words of the narrow picture, %d of the wide\n",
           effects[effect].name, compared, most[0], most[1]);
    return 0;
}

int main(void) {
    testSetEnv("XG_SETTINGS", "none");
#ifndef __ANDROID__
    CHECK(SDL_Init(SDL_INIT_VIDEO));
#endif
    /* With no settings the Enhanced engine leaves metal sheen off; it is the
     * setting that does, not the engine. */
    CHECK(engineThis() == ENGINE_ENHANCED);
    CHECK(sceneMetalSheen() == 0);
    sceneSetMetalSheen(2);
    CHECK(sceneMetalSheen() == 2);
    sceneSetMetalSheen(0);
    CHECK(gpuInit(NULL));
    gvkWideTouch(639);
    CHECK(sceneMakeNow(1));
    hiresSetColor(HIRES_COLOR_TRUE);
    hiresSetUpscale(N);
    CHECK(gvkHiConfigure(N, HIRES_COLOR_TRUE) == N);
    CHECK(vk.scene.lightPair && vk.scene.lightDustPair && vk.scene.lightClearPair && vk.scene.dofPair);
    int failed = 0;
    for (int effect = 0; effect < EFFECTS; ++effect) {
        int wrong = offIsBefore(effect);
        dropReference();
        if (wrong) fprintf(stderr, "%s: FAILED\n", effects[effect].name);
        failed += wrong;
    }
    gpuShutdown();
    SDL_Quit();
    if (failed) return 1;
    printf("scene_effects_offtest: %d checks passed\n", checks);
    return 0;
}
