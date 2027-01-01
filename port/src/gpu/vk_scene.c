/*
 * The Vulkan device's side of the scene (scene.c; vk_internal.h): the depth
 * image the copy's batches draw into between gvkSceneBegin and gvkSceneEnd,
 * then the depth of field, the lighting (shaders/light.comp's passes: shadows,
 * fog, glow, light shafts, particles, the range kept, the matte and the grain)
 * on the copy of VRAM, of the wide target, or smooth motion's canvas. Nothing
 * of it exists until a scene first asks (sceneMake), and its pipelines may be
 * built on a thread of their own (sceneBuild).
 */

#include "vk_internal.h"
#include "system/env.h"

#include "hires_depth.vert.spv.h"
#define hiresDepthVertSpv xgSpv_hires_depth_vert
#include "hires_wide_depth.vert.spv.h"
#define hiresWideDepthVertSpv xgSpv_hires_wide_depth_vert
#include "hires_coarse_depth.vert.spv.h"
#define hiresCoarseDepthVertSpv xgSpv_hires_coarse_depth_vert
#include "hires_wide_coarse_depth.vert.spv.h"
#define hiresWideCoarseDepthVertSpv xgSpv_hires_wide_coarse_depth_vert
#include "hires_depth.frag.spv.h"
#define hiresDepthFragSpv xgSpv_hires_depth_frag
#include "hires_depth_pre.frag.spv.h"
#define hiresDepthPreFragSpv xgSpv_hires_depth_pre_frag
#include "hires_depth_interlock.frag.spv.h"
#define hiresDepthInterlockFragSpv xgSpv_hires_depth_interlock_frag
#include "hires_depth_interlock_pre.frag.spv.h"
#define hiresDepthInterlockPreFragSpv xgSpv_hires_depth_interlock_pre_frag
#include "hires_wide_depth.frag.spv.h"
#define hiresWideDepthFragSpv xgSpv_hires_wide_depth_frag
#include "hires_wide_depth_pre.frag.spv.h"
#define hiresWideDepthPreFragSpv xgSpv_hires_wide_depth_pre_frag
#include "hires_wide_depth_interlock.frag.spv.h"
#define hiresWideDepthInterlockFragSpv xgSpv_hires_wide_depth_interlock_frag
#include "hires_wide_depth_interlock_pre.frag.spv.h"
#define hiresWideDepthInterlockPreFragSpv xgSpv_hires_wide_depth_interlock_pre_frag
#include "hires_coarse_depth.frag.spv.h"
#define hiresCoarseDepthFragSpv xgSpv_hires_coarse_depth_frag
#include "hires_coarse_depth_pre.frag.spv.h"
#define hiresCoarseDepthPreFragSpv xgSpv_hires_coarse_depth_pre_frag
#include "hires_coarse_depth_interlock.frag.spv.h"
#define hiresCoarseDepthInterlockFragSpv xgSpv_hires_coarse_depth_interlock_frag
#include "hires_coarse_depth_interlock_pre.frag.spv.h"
#define hiresCoarseDepthInterlockPreFragSpv xgSpv_hires_coarse_depth_interlock_pre_frag
#include "hires_wide_coarse_depth.frag.spv.h"
#define hiresWideCoarseDepthFragSpv xgSpv_hires_wide_coarse_depth_frag
#include "hires_wide_coarse_depth_pre.frag.spv.h"
#define hiresWideCoarseDepthPreFragSpv xgSpv_hires_wide_coarse_depth_pre_frag
#include "hires_wide_coarse_depth_interlock.frag.spv.h"
#define hiresWideCoarseDepthInterlockFragSpv xgSpv_hires_wide_coarse_depth_interlock_frag
#include "hires_wide_coarse_depth_interlock_pre.frag.spv.h"
#define hiresWideCoarseDepthInterlockPreFragSpv xgSpv_hires_wide_coarse_depth_interlock_pre_frag
#include "dof.comp.spv.h"
#define dofCompSpv xgSpv_dof_comp
#include "dof_composite.comp.spv.h"
#include "dof_pair.comp.spv.h"
#include "light.comp.spv.h"
#define lightCompSpv xgSpv_light_comp
#include "light_composite.comp.spv.h"
#include "light_places.comp.spv.h"
#include "light_pair.comp.spv.h"
#include "light_pair_twice.comp.spv.h"
#include "light_one_view.comp.spv.h"
#include "light_lamps.comp.spv.h"
#include "scene_cover.comp.spv.h"
#include "scene_cover_native.comp.spv.h"

/* ---- the scene's depth image and the depth of field (scene.c) --------------------
 *
 * Between gvkSceneBegin and gvkSceneEnd the copy's batches are drawn by the
 * DEPTH builds of hires.vert/frag, which also store each replaced pixel's
 * view depth in a depth image of the frame's size (set 1; one per target).
 * gvkSceneEnd blurs the frame by it (shaders/dof.comp): the blurred layers
 * are made once, on the PS1's pixel grid, from the widest target, and laid
 * over each target at its own resolution.
 * Everything is made at the first scene; without one, none of it exists and
 * the copy's passes are the ones they always were. */

typedef struct {
    int32_t pass, n, taps, debug;
    int32_t originX, originY, sizeW, sizeH;
    int32_t workW, workH;
    int32_t layerX, layerY;
    float focus, band, gain, radius;
    /* scene_color.glsl; tilt: the tilt-shift's radius in 16ths of a PS1 pixel,
     * and (<< 16) the layers' rows the display shows, from their top (it shows
     * all their columns), in PS1 pixels; scale: the layers' pixels per PS1
     * pixel (dofScale) */
    int32_t color, tilt, ditherX, ditherY;
    int32_t scale;
    float bokeh; /* bokeh's strength (0: none; xg-rgcf.5.27) */
    int32_t otherX, otherY, otherW, otherH; /* inset view in the paired composite */
} DofConstants;
_Static_assert(offsetof(DofConstants, otherX) == 88 && sizeof(DofConstants) == 104, "dof.comp push constants");

/* scene_cover.comp's push constants (in dofLayout's range). */
typedef struct {
    int32_t originX, originY, sizeW, sizeH;
    int32_t left, right, boxW, boxH;
    float startX, startY;
    int32_t ditherX, ditherY;
    float stride;
    int32_t n, color;
} CoverConstants;
_Static_assert(offsetof(CoverConstants, stride) == 48 && sizeof(CoverConstants) == 60 &&
               sizeof(CoverConstants) <= sizeof(DofConstants), "scene_cover.comp push constants");

/* light.comp's push constants. */
typedef struct {
    int32_t pass, n, taps, flags;
    int32_t originX, originY, sizeW, sizeH;
    int32_t workW, workH;
    int32_t layerX, layerY;
    float up[3], screenZ;
    float centerX, centerY, focus, block; /* block: the vec4 lightBlock wrote, or -1 */
    float top, shade, bounce, glow;
    int32_t color, vignette, ditherX, ditherY; /* scene_color.glsl; vignette: the corners' darkening, 1/4096 */
    float fogMost, fogDensity, grade, fogCap; /* 128 bytes: Vulkan's least push constant room */
} LightConstants;

/* light.comp flags. A highlight mark belongs only to the display copy. */
enum {
    LIGHT_DEBUG = 1, LIGHT_ALL = 2, LIGHT_CHARACTERS = 4, LIGHT_HDR = 8, LIGHT_SAME_DITHER = 16, LIGHT_WATER_FOUND = 32,
    LIGHT_WINDOW_SHADE = 64, LIGHT_GARDEN_SHADE = 128
};
static int sceneHdrFlag(void) {
    return gpuHdrActive() && vk.hdrHeadroom > 1.0f ? LIGHT_HDR : 0;
}

void sceneDestroy(void) {
    if (vk.device == VK_NULL_HANDLE) return;
    for (int w = 0; w < 2; w++) for (int c = 0; c < 2; c++) for (int u = 0; u < 2; u++) {
        if (vk.scene.draw[w][c][u]) { hiPipelineForget(vk.scene.draw[w][c][u]); vkDestroyPipeline(vk.device, vk.scene.draw[w][c][u], NULL); }
        vk.scene.draw[w][c][u] = VK_NULL_HANDLE;
    }
    for (int w = 0; w < 2; w++) {
        if (vk.scene.drawNative[w]) { hiPipelineForget(vk.scene.drawNative[w]); vkDestroyPipeline(vk.device, vk.scene.drawNative[w], NULL); }
        vk.scene.drawNative[w] = VK_NULL_HANDLE;
    }
    if (vk.scene.dof) vkDestroyPipeline(vk.device, vk.scene.dof, NULL);
    if (vk.scene.dofComposite) vkDestroyPipeline(vk.device, vk.scene.dofComposite, NULL);
    if (vk.scene.dofPair) vkDestroyPipeline(vk.device, vk.scene.dofPair, NULL);
    if (vk.scene.cover) vkDestroyPipeline(vk.device, vk.scene.cover, NULL);
    if (vk.scene.coverNative) vkDestroyPipeline(vk.device, vk.scene.coverNative, NULL);
    vk.scene.cover = vk.scene.coverNative = VK_NULL_HANDLE;
    vk.scene.coverSet = VK_NULL_HANDLE; /* (the pool's, below) */
    for (int k = 0; k < DOF_PASS_COUNT; k++) {
        if (vk.scene.dofOnly[k]) vkDestroyPipeline(vk.device, vk.scene.dofOnly[k], NULL);
        vk.scene.dofOnly[k] = VK_NULL_HANDLE;
    }
    if (vk.scene.dofLayout) vkDestroyPipelineLayout(vk.device, vk.scene.dofLayout, NULL);
    if (vk.scene.light) vkDestroyPipeline(vk.device, vk.scene.light, NULL);
    if (vk.scene.lightPair) vkDestroyPipeline(vk.device, vk.scene.lightPair, NULL);
    if (vk.scene.lightDustPair) vkDestroyPipeline(vk.device, vk.scene.lightDustPair, NULL);
    if (vk.scene.lightClearPair) vkDestroyPipeline(vk.device, vk.scene.lightClearPair, NULL);
    if (vk.scene.lightWater) vkDestroyPipeline(vk.device, vk.scene.lightWater, NULL);
    if (vk.scene.lightWaterPair) vkDestroyPipeline(vk.device, vk.scene.lightWaterPair, NULL);
    if (vk.scene.lightLampComposite) vkDestroyPipeline(vk.device, vk.scene.lightLampComposite, NULL);
    if (vk.scene.lightLampPair) vkDestroyPipeline(vk.device, vk.scene.lightLampPair, NULL);
    if (vk.scene.lightLampDustPair) vkDestroyPipeline(vk.device, vk.scene.lightLampDustPair, NULL);
    if (vk.scene.lightLampClearPair) vkDestroyPipeline(vk.device, vk.scene.lightLampClearPair, NULL);
    if (vk.scene.lightWaterLamp) vkDestroyPipeline(vk.device, vk.scene.lightWaterLamp, NULL);
    if (vk.scene.lightWaterLampPair) vkDestroyPipeline(vk.device, vk.scene.lightWaterLampPair, NULL);
    if (vk.scene.lightFogPlace) vkDestroyPipeline(vk.device, vk.scene.lightFogPlace, NULL);
    if (vk.scene.lightFogPartialPlace) vkDestroyPipeline(vk.device, vk.scene.lightFogPartialPlace, NULL);
    if (vk.scene.particlePlace) vkDestroyPipeline(vk.device, vk.scene.particlePlace, NULL);
    if (vk.scene.particleDrawPlace) vkDestroyPipeline(vk.device, vk.scene.particleDrawPlace, NULL);
    if (vk.scene.particlePairPlace) vkDestroyPipeline(vk.device, vk.scene.particlePairPlace, NULL);
    if (vk.scene.particlePair) vkDestroyPipeline(vk.device, vk.scene.particlePair, NULL);
    if (vk.scene.filmPair) vkDestroyPipeline(vk.device, vk.scene.filmPair, NULL);
    for (int k = 0; k < LIGHT_PASS_COUNT; k++) {
        if (vk.scene.lightOnly[k]) vkDestroyPipeline(vk.device, vk.scene.lightOnly[k], NULL);
        vk.scene.lightOnly[k] = VK_NULL_HANDLE;
    }
    for (int k = 0; k < LAMP_PASS_COUNT; k++) {
        if (vk.scene.lamp[k]) vkDestroyPipeline(vk.device, vk.scene.lamp[k], NULL);
        vk.scene.lamp[k] = VK_NULL_HANDLE;
    }
    if (vk.scene.lightLayout) vkDestroyPipelineLayout(vk.device, vk.scene.lightLayout, NULL);
    if (vk.scene.pool) vkDestroyDescriptorPool(vk.device, vk.scene.pool, NULL);
    if (vk.scene.dofSetLayout) vkDestroyDescriptorSetLayout(vk.device, vk.scene.dofSetLayout, NULL);
    if (vk.scene.lightSetLayout) vkDestroyDescriptorSetLayout(vk.device, vk.scene.lightSetLayout, NULL);
    vk.scene.light = VK_NULL_HANDLE; vk.scene.lightPair = VK_NULL_HANDLE;
    vk.scene.lightDustPair = vk.scene.lightClearPair = vk.scene.particlePair = vk.scene.filmPair = VK_NULL_HANDLE;
    vk.scene.lightWater = vk.scene.lightWaterPair = VK_NULL_HANDLE;
    vk.scene.lightLampComposite = vk.scene.lightLampPair = vk.scene.lightLampDustPair = vk.scene.lightLampClearPair = VK_NULL_HANDLE;
    vk.scene.lightWaterLamp = vk.scene.lightWaterLampPair = VK_NULL_HANDLE;
    vk.scene.lightFogPlace = vk.scene.lightFogPartialPlace = VK_NULL_HANDLE;
    vk.scene.particlePlace = vk.scene.particleDrawPlace = vk.scene.particlePairPlace = VK_NULL_HANDLE;
    vk.scene.lightLayout = VK_NULL_HANDLE; vk.scene.lightSetLayout = VK_NULL_HANDLE;
    for (int i = 0; i < SCENE_LIGHT_IMAGES; i++) destroyImage(&vk.scene.lightWork[i], &vk.scene.lightMemory[i], &vk.scene.lightView[i]);
    vk.scene.lightW = vk.scene.lightH = 0;
    if (vk.scene.sampler) vkDestroySampler(vk.device, vk.scene.sampler, NULL);
    vk.scene.sampler = VK_NULL_HANDLE;
    if (vk.scene.dofSampler) vkDestroySampler(vk.device, vk.scene.dofSampler, NULL);
    vk.scene.dofSampler = VK_NULL_HANDLE;
    vk.scene.dof = VK_NULL_HANDLE; vk.scene.dofComposite = VK_NULL_HANDLE;
    vk.scene.dofPair = VK_NULL_HANDLE; vk.scene.dofLayout = VK_NULL_HANDLE;
    vk.scene.pool = VK_NULL_HANDLE; vk.scene.dofSetLayout = VK_NULL_HANDLE;
    for (int t = 0; t < SCENE_TARGETS; t++) {
        destroyImage(&vk.scene.depth[t], &vk.scene.depthMemory[t], &vk.scene.depthView[t]);
        vk.scene.depthW[t] = vk.scene.depthH[t] = 0;
        vk.scene.depthRetryNs[t] = 0;
    }
    vk.scene.depthSystem = 0;
    for (int t = 0; t < 2; t++) {
        destroyImage(&vk.scene.plane[t], &vk.scene.planeMemory[t], &vk.scene.planeView[t]);
        vk.scene.planeW[t] = vk.scene.planeH[t] = 0;
    }
    vk.scene.planes = 0;
    for (int i = 0; i < 6; i++) destroyImage(&vk.scene.work[i], &vk.scene.workMemory[i], &vk.scene.workView[i]);
    vk.scene.workW = vk.scene.workH = 0;
    vk.scene.workSystem = 0;
    vk.scene.workRetryNs = 0;
    for (int k = 0; k < FRAMES; k++) {
        memset(vk.frames[k].sceneViews, 0, sizeof(vk.frames[k].sceneViews));
        memset(vk.frames[k].sceneLightViews, 0, sizeof(vk.frames[k].sceneLightViews));
        vk.frames[k].sceneLightPairSet = VK_NULL_HANDLE;
        memset(vk.frames[k].sceneLightPairViews, 0, sizeof(vk.frames[k].sceneLightPairViews));
    }
    vk.scene.active = 0;
    vk.scene.coarseFailed = 0;
}

/* The scene's pipelines: the depth of field's and the lighting's compute
 * pipelines and the copy's eight with depth. Seconds of shader compiling on
 * some drivers (2.6 s at the world map's first scene on an RTX 3070 Ti, the
 * game thread stopped, when an effect was turned on during play: xg-16vc).
 * Made at the start when an effect is on (gvkInit, as before); turned on
 * later, they are compiled on a thread of their own (sceneBuild) while the
 * game goes on, its scenes without the effects until they are ready. That
 * thread reads only the device, the layouts made before it starts and
 * vk.hiLayout; Vulkan's creation calls need no external synchronisation
 * with the game thread's. */
typedef struct {
    VkPipeline dof, dofComposite, dofPair, light, lightPair, lightDustPair, lightClearPair, particlePair, filmPair;
    VkPipeline lightWater, lightWaterPair;
    VkPipeline lightLampComposite, lightLampPair, lightLampDustPair, lightLampClearPair;
    VkPipeline lightWaterLamp, lightWaterLampPair;
    VkPipeline lightFogPlace, lightFogPartialPlace, particlePlace, particleDrawPlace, particlePairPlace;
    VkPipeline cover, coverNative;
    VkPipeline lightOnly[LIGHT_PASS_COUNT], lamp[LAMP_PASS_COUNT], dofOnly[DOF_PASS_COUNT], draw[2][2][2], drawNative[2];
    VkResult refused; /* the first pipeline the driver refused (VK_SUCCESS: none) */
} ScenePipelines;
static struct {
    SDL_Thread* thread;
    SDL_AtomicInt done;
    int startup; /* started at gvkInit: wait at the first scene so frame 1 matches */
    ScenePipelines made;
} sceneBuild;

static VkPipeline sceneSpecialize(VkComputePipelineCreateInfo ci, uint32_t id, int32_t value) {
    VkSpecializationMapEntry entry = {id, 0, sizeof(value)};
    VkSpecializationInfo spec = {1, &entry, sizeof(value), &value};
    ci.stage.pSpecializationInfo = &spec;
    return computePipeline(&ci);
}

static VkPipeline scenePassPipeline(VkComputePipelineCreateInfo ci, int32_t pass) {
    return sceneSpecialize(ci, 0, pass); /* ONLY_PASS */
}

typedef struct {
    int32_t pass;
    VkBool32 clear, water, lamps;
} LightSpecData;

static VkPipeline sceneLightSpec(VkComputePipelineCreateInfo ci, int32_t pass, VkBool32 clear, VkBool32 water, VkBool32 lamps) {
    LightSpecData data = {pass, clear, water, lamps};
    VkSpecializationMapEntry entries[4] = {
        {0, offsetof(LightSpecData, pass), sizeof(data.pass)},
        {1, offsetof(LightSpecData, clear), sizeof(data.clear)},
        {2, offsetof(LightSpecData, water), sizeof(data.water)},
        {4, offsetof(LightSpecData, lamps), sizeof(data.lamps)},
    };
    VkSpecializationInfo spec = {4, entries, sizeof(data), &data};
    ci.stage.pSpecializationInfo = &spec;
    return computePipeline(&ci);
}

/* A pass of light.comp with the light water throws, which no other pipeline has. */
static VkPipeline sceneWaterPipeline(VkComputePipelineCreateInfo ci, int32_t pass) {
    return sceneLightSpec(ci, pass, VK_FALSE, VK_TRUE, VK_FALSE);
}

/* Particles by place in light_places.comp, or the paired draw in light_pair.comp. */
static VkPipeline scenePlacePipeline(VkComputePipelineCreateInfo ci, int32_t pass) {
    const int32_t values[] = {pass, VK_TRUE}; /* ONLY_PASS, PARTICLE_PLACE */
    const VkSpecializationMapEntry entries[] = {{0, 0, sizeof(int32_t)}, {3, sizeof(int32_t), sizeof(int32_t)}};
    VkSpecializationInfo spec = {2, entries, sizeof(values), values};
    ci.stage.pSpecializationInfo = &spec;
    return computePipeline(&ci);
}

typedef struct {
    ScenePipelines* p;
    VkResult refused;
} SceneCompileJob;

static int SDLCALL sceneCompileDof(void* arg) {
    SceneCompileJob* job = arg;
    ScenePipelines* p = job->p;
    Making before = makingBegin(VK_FAIL_SCENE, 1);
    VkComputePipelineCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    ci.stage = (VkPipelineShaderStageCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                                 .stage = VK_SHADER_STAGE_COMPUTE_BIT, .pName = "main"};
    ci.layout = vk.scene.dofLayout;
    if (!closingDevice()) {
        ci.stage.module = shaderModuleFor(xgSpv_dof_composite_comp, sizeof(xgSpv_dof_composite_comp), 1);
        p->dofComposite = computePipeline(&ci);
        vkDestroyShaderModule(vk.device, ci.stage.module, NULL);
    }
    if (!closingDevice()) {
        ci.stage.module = shaderModuleFor(xgSpv_dof_pair_comp, sizeof(xgSpv_dof_pair_comp), 1);
        p->dofPair = computePipeline(&ci);
        vkDestroyShaderModule(vk.device, ci.stage.module, NULL);
    }
    if (!closingDevice()) {
        ci.stage.module = shaderModuleFor(dofCompSpv, sizeof(dofCompSpv), 1);
        int missing = !vk.env.dofSpecialize || !p->dofComposite;
        if (vk.env.dofSpecialize) {
            for (int pass = 0; pass < DOF_PASS_COUNT && !closingDevice(); ++pass) {
                if (pass == 5) continue;
                p->dofOnly[pass] = scenePassPipeline(ci, pass);
                if (!p->dofOnly[pass]) missing = 1;
            }
        }
        /* Only compile the unspecialized uber-shader if any pass needs it. */
        if (missing && !closingDevice()) p->dof = computePipeline(&ci);
        vkDestroyShaderModule(vk.device, ci.stage.module, NULL);
    }
    /* A painted view's scale (gvkSceneCover): the copy's and the 1x wide target's. */
    if (!closingDevice()) {
        ci.stage.module = shaderModuleFor(xgSpv_scene_cover_comp, sizeof(xgSpv_scene_cover_comp), 1);
        p->cover = computePipeline(&ci);
        vkDestroyShaderModule(vk.device, ci.stage.module, NULL);
    }
    if (!closingDevice()) {
        ci.stage.module = shaderModuleFor(xgSpv_scene_cover_native_comp, sizeof(xgSpv_scene_cover_native_comp), 1);
        p->coverNative = computePipeline(&ci);
        vkDestroyShaderModule(vk.device, ci.stage.module, NULL);
    }
    if (!closingDevice()) {
        ci.layout = vk.scene.lightLayout;
        ci.stage.module = shaderModuleFor(xgSpv_light_lamps_comp, sizeof(xgSpv_light_lamps_comp), 1);
        for (int32_t k = 0; k < LAMP_PASS_COUNT && !closingDevice(); k++)
            p->lamp[k] = scenePassPipeline(ci, LIGHT_LAMPS + k);
        vkDestroyShaderModule(vk.device, ci.stage.module, NULL);
    }
    job->refused = makingRefused();
    makingEnd(before);
    return 0;
}

static int lightWantSpecialize(int32_t pass) {
    if (vk.env.lightSpecialize != 0) return 1;
    return pass == LIGHT_WATER || pass == LIGHT_WATER + 1 || pass == LIGHT_FOG || pass == LIGHT_FOG_PARTIAL ||
           pass == LIGHT_COMPOSITE || pass == 21 || pass == LIGHT_RANGE || pass == LIGHT_FILM ||
           pass == LIGHT_REFLECTIONS;
}

static int SDLCALL sceneCompileLightA(void* arg) {
    SceneCompileJob* job = arg;
    ScenePipelines* p = job->p;
    Making before = makingBegin(VK_FAIL_SCENE, 1);
    VkComputePipelineCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    ci.stage = (VkPipelineShaderStageCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                                 .stage = VK_SHADER_STAGE_COMPUTE_BIT, .pName = "main"};
    ci.layout = vk.scene.lightLayout;
    if (!closingDevice()) {
        ci.stage.module = shaderModuleFor(lightCompSpv, sizeof(lightCompSpv), 1);
        for (int32_t pass = 0; pass < 16 && !closingDevice(); pass++) {
            if (!lightWantSpecialize(pass)) continue;
            p->lightOnly[pass] = scenePassPipeline(ci, pass);
        }
        vkDestroyShaderModule(vk.device, ci.stage.module, NULL);
    }
    if (!closingDevice()) {
        ci.stage.module = shaderModuleFor(xgSpv_light_places_comp, sizeof(xgSpv_light_places_comp), 1);
        if (!closingDevice()) p->lightFogPlace = scenePlacePipeline(ci, LIGHT_FOG);
        if (!closingDevice()) p->lightFogPartialPlace = scenePlacePipeline(ci, LIGHT_FOG_PARTIAL);
        if (!closingDevice()) p->particlePlace = scenePlacePipeline(ci, 20);
        if (!closingDevice()) p->particleDrawPlace = scenePlacePipeline(ci, 21);
        vkDestroyShaderModule(vk.device, ci.stage.module, NULL);
    }
    job->refused = makingRefused();
    makingEnd(before);
    return 0;
}

static int SDLCALL sceneCompileLightB(void* arg) {
    SceneCompileJob* job = arg;
    ScenePipelines* p = job->p;
    Making before = makingBegin(VK_FAIL_SCENE, 1);
    VkComputePipelineCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    ci.stage = (VkPipelineShaderStageCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                                 .stage = VK_SHADER_STAGE_COMPUTE_BIT, .pName = "main"};
    if (!closingDevice()) {
        ci.stage.module = shaderModuleFor(lightCompSpv, sizeof(lightCompSpv), 1);
        ci.layout = vk.scene.lightLayout;
        for (int32_t pass = 16; pass < LIGHT_PASS_COUNT && !closingDevice(); pass++) {
            if (pass == LIGHT_COMPOSITE || !lightWantSpecialize(pass)) continue;
            int water = pass == LIGHT_WATER || pass == LIGHT_WATER + 1;
            p->lightOnly[pass] = water ? sceneWaterPipeline(ci, pass) : scenePassPipeline(ci, pass);
        }
        vkDestroyShaderModule(vk.device, ci.stage.module, NULL);
    }
    if (!closingDevice()) {
        ci.stage.module = shaderModuleFor(xgSpv_light_composite_comp, sizeof(xgSpv_light_composite_comp), 1);
        ci.layout = vk.scene.lightLayout;
        p->lightOnly[LIGHT_COMPOSITE] = scenePassPipeline(ci, LIGHT_COMPOSITE);
        /* A driver can refuse a specialization alone. This module always runs the
         * composite, so it can take the old general pipeline's place for pass 19. */
        if (!p->lightOnly[LIGHT_COMPOSITE] && !closingDevice())
            p->lightOnly[LIGHT_COMPOSITE] = computePipeline(&ci);
        if (!closingDevice()) p->lightWater = sceneWaterPipeline(ci, LIGHT_COMPOSITE);
        if (vk.lampPairOnce && !closingDevice()) {
            /* The Adreno 619's compiler gets this module's lamps wrong in every pixel
             * a halo reaches. The paired composite's code gives the right picture for
             * one view too. */
            vkDestroyShaderModule(vk.device, ci.stage.module, NULL);
            ci.stage.module = shaderModuleFor(xgSpv_light_one_view_comp, sizeof(xgSpv_light_one_view_comp), 1);
        }
        if (!closingDevice()) p->lightLampComposite = sceneLightSpec(ci, LIGHT_COMPOSITE, VK_FALSE, VK_FALSE, VK_TRUE);
        if (!closingDevice()) p->lightWaterLamp = sceneLightSpec(ci, LIGHT_COMPOSITE, VK_FALSE, VK_TRUE, VK_TRUE);
        vkDestroyShaderModule(vk.device, ci.stage.module, NULL);
    }
    job->refused = makingRefused();
    makingEnd(before);
    return 0;
}

static int SDLCALL sceneCompilePairA(void* arg) {
    SceneCompileJob* job = arg;
    ScenePipelines* p = job->p;
    Making before = makingBegin(VK_FAIL_SCENE, 1);
    VkComputePipelineCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    ci.stage = (VkPipelineShaderStageCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                                 .stage = VK_SHADER_STAGE_COMPUTE_BIT, .pName = "main"};
    ci.layout = vk.scene.lightLayout;
    if (!closingDevice()) {
        ci.stage.module = shaderModuleFor(xgSpv_light_pair_comp, sizeof(xgSpv_light_pair_comp), 1);
        /* Compile the small specialized pair passes first so an early shutdown
         * does not block behind the larger composite variants. */
        if (!closingDevice()) p->filmPair = scenePassPipeline(ci, LIGHT_FILM);
        if (!closingDevice()) p->particlePair = scenePassPipeline(ci, 21);
        if (!closingDevice()) p->particlePairPlace = scenePlacePipeline(ci, 21);
        if (!closingDevice() && !vk.noLightPair) p->lightClearPair = sceneSpecialize(ci, 1, VK_TRUE); /* CLEAR_PAIR */
        if (!closingDevice() && !vk.noLightPair) p->lightDustPair = scenePassPipeline(ci, LIGHT_COMPOSITE);
        if (!closingDevice() && !vk.noLightPair) p->lightWaterPair = sceneWaterPipeline(ci, LIGHT_COMPOSITE);
        vkDestroyShaderModule(vk.device, ci.stage.module, NULL);
    }
    if (!closingDevice() && !vk.noLightPair) {
        ci.stage.module = shaderModuleFor(xgSpv_light_pair_twice_comp, sizeof(xgSpv_light_pair_twice_comp), 1);
        p->lightPair = computePipeline(&ci);
        vkDestroyShaderModule(vk.device, ci.stage.module, NULL);
    }
    job->refused = makingRefused();
    makingEnd(before);
    return 0;
}

static int SDLCALL sceneCompilePairB(void* arg) {
    SceneCompileJob* job = arg;
    ScenePipelines* p = job->p;
    if (vk.noLightPair) return 0; /* paired lighting is all it makes */
    Making before = makingBegin(VK_FAIL_SCENE, 1);
    VkComputePipelineCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    ci.stage = (VkPipelineShaderStageCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                                 .stage = VK_SHADER_STAGE_COMPUTE_BIT, .pName = "main"};
    ci.layout = vk.scene.lightLayout;
    if (!closingDevice()) {
        ci.stage.module = shaderModuleFor(xgSpv_light_pair_comp, sizeof(xgSpv_light_pair_comp), 1);
        if (!closingDevice()) p->lightLampClearPair = sceneLightSpec(ci, -1, VK_TRUE, VK_FALSE, VK_TRUE);
        if (!closingDevice()) p->lightLampDustPair = sceneLightSpec(ci, LIGHT_COMPOSITE, VK_FALSE, VK_FALSE, VK_TRUE);
        if (!closingDevice()) p->lightWaterLampPair = sceneLightSpec(ci, LIGHT_COMPOSITE, VK_FALSE, VK_TRUE, VK_TRUE);
        vkDestroyShaderModule(vk.device, ci.stage.module, NULL);
    }
    if (!closingDevice() && !vk.lampPairOnce) {
        ci.stage.module = shaderModuleFor(xgSpv_light_pair_twice_comp, sizeof(xgSpv_light_pair_twice_comp), 1);
        p->lightLampPair = sceneLightSpec(ci, -1, VK_FALSE, VK_FALSE, VK_TRUE);
        vkDestroyShaderModule(vk.device, ci.stage.module, NULL);
    }
    job->refused = makingRefused();
    makingEnd(before);
    return 0;
}

typedef struct {
    int w, c, u;
} SceneDrawTask;

typedef struct {
    VkPipeline (*draw)[2][2];
    SceneDrawTask tasks[8];
    int count;
    SDL_AtomicInt next;
    VkResult results[4];
} SceneDrawPool;

typedef struct {
    SceneDrawPool* pool;
    int slot;
} SceneDrawWorkerArg;

static VkPipeline sceneCompileOneDraw(int w, int c, int u) {
    int lock = !u && vk.interlock;
    if (c) {
        if (w) return createHiPipelineDepthPre(hiresWideCoarseDepthVertSpv, sizeof(hiresWideCoarseDepthVertSpv),
                                               lock ? hiresWideCoarseDepthInterlockFragSpv : hiresWideCoarseDepthFragSpv,
                                               lock ? sizeof(hiresWideCoarseDepthInterlockFragSpv) : sizeof(hiresWideCoarseDepthFragSpv),
                                               lock ? hiresWideCoarseDepthInterlockPreFragSpv : hiresWideCoarseDepthPreFragSpv,
                                               lock ? sizeof(hiresWideCoarseDepthInterlockPreFragSpv) : sizeof(hiresWideCoarseDepthPreFragSpv), 4, 1);
        return createHiPipelineDepthPre(hiresCoarseDepthVertSpv, sizeof(hiresCoarseDepthVertSpv),
                                        lock ? hiresCoarseDepthInterlockFragSpv : hiresCoarseDepthFragSpv,
                                        lock ? sizeof(hiresCoarseDepthInterlockFragSpv) : sizeof(hiresCoarseDepthFragSpv),
                                        lock ? hiresCoarseDepthInterlockPreFragSpv : hiresCoarseDepthPreFragSpv,
                                        lock ? sizeof(hiresCoarseDepthInterlockPreFragSpv) : sizeof(hiresCoarseDepthPreFragSpv), 3, 1);
    }
    if (w) return createHiPipelineDepthPre(hiresWideDepthVertSpv, sizeof(hiresWideDepthVertSpv),
                                           lock ? hiresWideDepthInterlockFragSpv : hiresWideDepthFragSpv,
                                           lock ? sizeof(hiresWideDepthInterlockFragSpv) : sizeof(hiresWideDepthFragSpv),
                                           lock ? hiresWideDepthInterlockPreFragSpv : hiresWideDepthPreFragSpv,
                                           lock ? sizeof(hiresWideDepthInterlockPreFragSpv) : sizeof(hiresWideDepthPreFragSpv), 4, 1);
    return createHiPipelineDepthPre(hiresDepthVertSpv, sizeof(hiresDepthVertSpv),
                                    lock ? hiresDepthInterlockFragSpv : hiresDepthFragSpv,
                                    lock ? sizeof(hiresDepthInterlockFragSpv) : sizeof(hiresDepthFragSpv),
                                    lock ? hiresDepthInterlockPreFragSpv : hiresDepthPreFragSpv,
                                    lock ? sizeof(hiresDepthInterlockPreFragSpv) : sizeof(hiresDepthPreFragSpv), 3, 1);
}

static int SDLCALL sceneDrawWorker(void* arg) {
    SceneDrawWorkerArg* a = arg;
    SceneDrawPool* pool = a->pool;
    Making before = makingBegin(VK_FAIL_SCENE, 1);
    for (;;) {
        if (closingDevice()) break;
        int idx = SDL_AddAtomicInt(&pool->next, 1);
        if (idx >= pool->count) break;
        SceneDrawTask t = pool->tasks[idx];
        pool->draw[t.w][t.c][t.u] = sceneCompileOneDraw(t.w, t.c, t.u);
    }
    pool->results[a->slot] = makingRefused();
    makingEnd(before);
    return 0;
}

static VkResult sceneRunDrawPool(SceneDrawPool* pool, int parallel) {
    int want = (parallel && pool->count > 1) ? pool->count - 1 : 0;
    if (want > 3) want = 3;
    SDL_Thread* threads[3] = {NULL, NULL, NULL};
    SceneDrawWorkerArg args[4];
    for (int i = 0; i < 4; ++i) {
        pool->results[i] = VK_SUCCESS;
        args[i] = (SceneDrawWorkerArg){pool, i};
    }
    for (int i = 0; i < want; ++i)
        threads[i] = hostThreadCreate(sceneDrawWorker, "scene draw", &args[i + 1]);
    sceneDrawWorker(&args[0]);
    for (int i = 0; i < want; ++i)
        if (threads[i]) SDL_WaitThread(threads[i], NULL);
    for (int i = 0; i <= want; ++i)
        if (pool->results[i] != VK_SUCCESS) return pool->results[i];
    return VK_SUCCESS;
}

static int sceneWantCoarseStartup(void) {
    return hiresCoarseLarge() || hiresSceneScale() > 0 || vk.failTest != 0;
}

int sceneCoarseEnsure(void) {
    if (vk.scene.draw[0][1][0] && vk.scene.draw[0][1][1] &&
        vk.scene.draw[1][1][0] && vk.scene.draw[1][1][1]) return 1;
    if (vk.scene.coarseFailed || vk.scene.state <= 0 || closingDevice()) return 0;
    SceneDrawPool pool = {.draw = vk.scene.draw};
    for (int w = 0; w < 2; ++w)
        for (int u = 0; u < 2; ++u)
            pool.tasks[pool.count++] = (SceneDrawTask){w, 1, u};
    VkResult r = sceneRunDrawPool(&pool, vkParallelPipelines());
    if (r == VK_SUCCESS && !closingDevice() &&
        vk.scene.draw[0][1][0] && vk.scene.draw[0][1][1] &&
        vk.scene.draw[1][1][0] && vk.scene.draw[1][1][1]) return 1;
    for (int w = 0; w < 2; ++w)
        for (int u = 0; u < 2; ++u) {
            if (vk.scene.draw[w][1][u]) { hiPipelineForget(vk.scene.draw[w][1][u]); vkDestroyPipeline(vk.device, vk.scene.draw[w][1][u], NULL); }
            vk.scene.draw[w][1][u] = VK_NULL_HANDLE;
        }
    vk.scene.coarseFailed = 1;
    return 0;
}

static void sceneCompile(ScenePipelines* p) {
    /* Compile the independent shader groups concurrently when multiple
     * cores are available (VkPipelineCache is externally synchronised by the
     * driver for concurrent creation calls). */
    int cores = SDL_GetNumLogicalCPUCores();
    int parallel = vkParallelPipelines();
    SceneCompileJob dofJob = {p, VK_SUCCESS};
    SceneCompileJob lightAJob = {p, VK_SUCCESS};
    SceneCompileJob lightBJob = {p, VK_SUCCESS};
    SceneCompileJob pairAJob = {p, VK_SUCCESS};
    SceneCompileJob pairBJob = {p, VK_SUCCESS};
    SDL_Thread* tDof = parallel ? hostThreadCreate(sceneCompileDof, "scene dof", &dofJob) : NULL;
    SDL_Thread* tLightA = parallel ? hostThreadCreate(sceneCompileLightA, "scene light A", &lightAJob) : NULL;
    SDL_Thread* tLightB = parallel ? hostThreadCreate(sceneCompileLightB, "scene light B", &lightBJob) : NULL;
    SDL_Thread* tPairA = parallel ? hostThreadCreate(sceneCompilePairA, "scene pair A", &pairAJob) : NULL;
    SDL_Thread* tPairB = (parallel && cores >= 6) ? hostThreadCreate(sceneCompilePairB, "scene pair B", &pairBJob) : NULL;
    if (!tDof) sceneCompileDof(&dofJob);
    if (!tLightA) sceneCompileLightA(&lightAJob);
    if (!tLightB) sceneCompileLightB(&lightBJob);
    if (!tPairA) sceneCompilePairA(&pairAJob);
    if (!tPairB) sceneCompilePairB(&pairBJob);
    /* [wide][coarse][unordered]: compile full-res depth pipelines in parallel,
     * and coarse depth pipelines only when coarse raster is configured at startup. */
    SceneDrawPool drawPool = {.draw = p->draw};
    int wantCoarse = sceneWantCoarseStartup();
    for (int w = 0; w < 2; ++w)
        for (int u = 0; u < 2; ++u)
            drawPool.tasks[drawPool.count++] = (SceneDrawTask){w, 0, u};
    if (wantCoarse) {
        for (int w = 0; w < 2; ++w)
            for (int u = 0; u < 2; ++u)
                drawPool.tasks[drawPool.count++] = (SceneDrawTask){w, 1, u};
    }
    VkResult drawRefused = sceneRunDrawPool(&drawPool, parallel);
    if (drawRefused == VK_SUCCESS && !vk.interlock && !closingDevice()) {
        Making optBefore = makingBegin(VK_FAIL_SCENE, 1);
        p->drawNative[0] = createHiPipelineNativePre(hiresDepthVertSpv, sizeof(hiresDepthVertSpv), hiresDepthFragSpv,
                                                     sizeof(hiresDepthFragSpv), hiresDepthPreFragSpv,
                                                     sizeof(hiresDepthPreFragSpv), 3, 1);
        if (!closingDevice())
            p->drawNative[1] = createHiPipelineNativePre(hiresWideDepthVertSpv, sizeof(hiresWideDepthVertSpv),
                                                         hiresWideDepthFragSpv, sizeof(hiresWideDepthFragSpv),
                                                         hiresWideDepthPreFragSpv, sizeof(hiresWideDepthPreFragSpv), 4, 1);
        makingEnd(optBefore);
    }
    if (tDof) SDL_WaitThread(tDof, NULL);
    if (tLightA) SDL_WaitThread(tLightA, NULL);
    if (tLightB) SDL_WaitThread(tLightB, NULL);
    if (tPairA) SDL_WaitThread(tPairA, NULL);
    if (tPairB) SDL_WaitThread(tPairB, NULL);
    /* Only compile the general light pipeline if a main pass lacks its own. It has no composite: without
     * the composite's own pipeline there is no lighting (sceneFinish). */
    int lightMissing = 0;
    for (int32_t pass = 0; pass < LIGHT_PASS_COUNT; pass++)
        if (!p->lightOnly[pass]) { lightMissing = 1; break; }
    if (lightMissing && p->lightOnly[LIGHT_COMPOSITE] && !closingDevice()) {
        Making before = makingBegin(VK_FAIL_SCENE, 1);
        VkComputePipelineCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        ci.stage = (VkPipelineShaderStageCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                                     .stage = VK_SHADER_STAGE_COMPUTE_BIT, .pName = "main",
                                                     .module = shaderModuleFor(lightCompSpv, sizeof(lightCompSpv), 1)};
        ci.layout = vk.scene.lightLayout;
        p->light = computePipeline(&ci);
        vkDestroyShaderModule(vk.device, ci.stage.module, NULL);
        VkResult ur = makingRefused();
        makingEnd(before);
        if (drawRefused == VK_SUCCESS) drawRefused = ur;
    }
    p->refused = dofJob.refused != VK_SUCCESS ? dofJob.refused :
                 lightAJob.refused != VK_SUCCESS ? lightAJob.refused :
                 lightBJob.refused != VK_SUCCESS ? lightBJob.refused :
                 pairAJob.refused != VK_SUCCESS ? pairAJob.refused :
                 pairBJob.refused != VK_SUCCESS ? pairBJob.refused : drawRefused;
}

static int SDLCALL sceneBuildRun(void* arg) {
    (void)arg;
    sceneCompile(&sceneBuild.made);
    SDL_SetAtomicInt(&sceneBuild.done, 1);
    return 0;
}

/* The compiled pipelines as the scene's (the game thread); 0 when one is
 * missing. */
static int sceneFinish(const ScenePipelines* p) {
    vk.scene.dof = p->dof;
    vk.scene.dofComposite = p->dofComposite;
    vk.scene.dofPair = p->dofPair;
    vk.scene.cover = p->cover;
    vk.scene.coverNative = p->coverNative;
    memcpy(vk.scene.dofOnly, p->dofOnly, sizeof(vk.scene.dofOnly));
    vk.scene.light = p->light;
    vk.scene.lightPair = p->lightPair;
    vk.scene.lightDustPair = p->lightDustPair;
    vk.scene.lightClearPair = p->lightClearPair;
    vk.scene.lightWater = p->lightWater;
    vk.scene.lightWaterPair = p->lightWaterPair;
    vk.scene.lightLampComposite = p->lightLampComposite;
    vk.scene.lightLampPair = p->lightLampPair;
    vk.scene.lightLampDustPair = p->lightLampDustPair;
    vk.scene.lightLampClearPair = p->lightLampClearPair;
    vk.scene.lightWaterLamp = p->lightWaterLamp;
    vk.scene.lightWaterLampPair = p->lightWaterLampPair;
    vk.scene.lightFogPlace = p->lightFogPlace;
    vk.scene.lightFogPartialPlace = p->lightFogPartialPlace;
    vk.scene.particlePlace = p->particlePlace;
    vk.scene.particleDrawPlace = p->particleDrawPlace;
    vk.scene.particlePairPlace = p->particlePairPlace;
    vk.scene.particlePair = p->particlePair;
    vk.scene.filmPair = p->filmPair;
    memcpy(vk.scene.lightOnly, p->lightOnly, sizeof(vk.scene.lightOnly));
    memcpy(vk.scene.lamp, p->lamp, sizeof(vk.scene.lamp));
    memcpy(vk.scene.draw, p->draw, sizeof(vk.scene.draw));
    memcpy(vk.scene.drawNative, p->drawNative, sizeof(vk.scene.drawNative));
    int dofOk = vk.scene.dof != VK_NULL_HANDLE;
    if (!dofOk && vk.scene.dofComposite != VK_NULL_HANDLE) {
        dofOk = 1;
        for (int k = 0; k < DOF_PASS_COUNT; k++)
            if (k != 5 && !vk.scene.dofOnly[k]) { dofOk = 0; break; }
    }
    int lightOk = vk.scene.light != VK_NULL_HANDLE && vk.scene.lightOnly[LIGHT_COMPOSITE] != VK_NULL_HANDLE;
    if (!lightOk) {
        lightOk = 1;
        for (int k = 0; k < LIGHT_PASS_COUNT; k++)
            if (!vk.scene.lightOnly[k]) { lightOk = 0; break; }
    }
    int ok = dofOk && lightOk;
    for (int w = 0; w < 2; w++) for (int u = 0; u < 2; u++)
        if (!vk.scene.draw[w][0][u]) ok = 0;
    if (sceneWantCoarseStartup())
        for (int w = 0; w < 2; w++) for (int u = 0; u < 2; u++)
            if (!vk.scene.draw[w][1][u]) ok = 0;
    if (!ok) {
        sceneDestroy();
        vk.scene.state = -1;
        if (!closingDevice()) {
            if (p->refused != VK_SUCCESS) {
                gpuLog("vulkan: a scene effect pipeline failed (VkResult %d): the scene effects off", (int)p->refused);
            } else {
                gpuLog("scene: the depth of field and the lighting could not be set up on this device");
            }
        }
        return 0;
    }
    vk.scene.state = 1;
    gpuLog("scene: depth image, depth of field and lighting ready");
    return 1;
}

/* A build on its thread taken in once done (or, wait, once it is): 0 while
 * it still runs. */
int sceneBuildCollect(int wait) {
    if (!sceneBuild.thread) return 1;
    if (!wait && !SDL_GetAtomicInt(&sceneBuild.done)) return 0;
    SDL_WaitThread(sceneBuild.thread, NULL);
    sceneBuild.thread = NULL;
    sceneBuild.startup = 0;
    sceneFinish(&sceneBuild.made);
    return 1;
}

int gvkScenePreparing(void) { return sceneBuild.thread != NULL; }

/* The pipelines, layouts and sets, once; 0 when the device cannot, or (not
 * now) while the pipelines compile on their thread. */
int sceneMakeNow(int now) {
    if (!sceneBuildCollect(0)) return 0;
    if (vk.scene.state) return vk.scene.state > 0;
    vk.scene.state = -1;
    if (!gvkHiReady()) { /* the scene draws into the hi-res copy (vk.c createHiPipelines) */
        gpuLog("scene: the depth of field and the lighting are off: no hi-res copy");
        return 0;
    }
    if (vk.storageLimit4) {
        gpuLog("scene: the depth of field and the lighting need at least 8 storage images per stage: not available");
        return 0;
    }
    uint32_t families = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(vk.physical, &families, NULL);
    VkQueueFamilyProperties* props = calloc(families ? families : 1, sizeof(*props));
    if (!props) return 0;
    vkGetPhysicalDeviceQueueFamilyProperties(vk.physical, &families, props);
    int compute = vk.queueFamily < families && (props[vk.queueFamily].queueFlags & VK_QUEUE_COMPUTE_BIT) != 0;
    free(props);
    VkFormatProperties fp;
    vkGetPhysicalDeviceFormatProperties(vk.physical, VK_FORMAT_R16G16B16A16_SFLOAT, &fp);
    VkFormatFeatureFlags needs = VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
                                 VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    if (!compute || (fp.optimalTilingFeatures & needs) != needs || envTestFlag("XG_SCENE_TEST_FAIL")) {
        gpuLog("scene: the depth of field and the lighting need a compute queue and 16-bit float storage images: not available");
        return 0;
    }
    VkSamplerCreateInfo si = {.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.magFilter = si.minFilter = VK_FILTER_LINEAR;
    si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (vkCreateSampler(vk.device, &si, NULL, &vk.scene.sampler) != VK_SUCCESS) goto fail;
    /* The blur composite samples single-level 2D layers at explicit LOD 0.
     * Keep its positions in texels. Lighting still uses normalized coordinates. */
    si.unnormalizedCoordinates = VK_TRUE;
    if (vkCreateSampler(vk.device, &si, NULL, &vk.scene.dofSampler) != VK_SUCCESS) goto fail;
    VkDescriptorSetLayoutBinding b[10];
    for (uint32_t i = 0; i < 10; i++) /* 9: bokeh's image (dof.comp) */
        b[i] = (VkDescriptorSetLayoutBinding){i, i < 7 || i == 9 ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                              1, VK_SHADER_STAGE_COMPUTE_BIT, NULL};
    VkDescriptorSetLayoutCreateInfo li = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    li.bindingCount = 10; li.pBindings = b;
    if (vkCreateDescriptorSetLayout(vk.device, &li, NULL, &vk.scene.dofSetLayout) != VK_SUCCESS) goto fail;
    VkPushConstantRange range = {VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(DofConstants)};
    VkPipelineLayoutCreateInfo pi = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    /* The paired composite reads the inset's colour and depth from set 1.
     * Together the sets use 16 storage images, as many as the light layout. */
    VkDescriptorSetLayout blurSets[] = {vk.scene.dofSetLayout, vk.scene.dofSetLayout};
    pi.setLayoutCount = 2; pi.pSetLayouts = blurSets;
    pi.pushConstantRangeCount = 1; pi.pPushConstantRanges = &range;
    if (vkCreatePipelineLayout(vk.device, &pi, NULL, &vk.scene.dofLayout) != VK_SUCCESS) goto fail;
    /* The lighting (light.comp): the colour, the depth, its working images,
     * five of those again, filtered, and the frame's span buffer. */
    VkDescriptorSetLayoutBinding lb[SCENE_LIGHT_BINDINGS];
    for (uint32_t i = 0; i < SCENE_LIGHT_BINDINGS; i++)
        lb[i] = (VkDescriptorSetLayoutBinding){i, i < 2 + SCENE_LIGHT_IMAGES ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE
                                                  : i < SCENE_LIGHT_BINDINGS - 1 ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER
                                                                                 : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                                               1, VK_SHADER_STAGE_COMPUTE_BIT, NULL};
    li.bindingCount = SCENE_LIGHT_BINDINGS; li.pBindings = lb;
    if (vkCreateDescriptorSetLayout(vk.device, &li, NULL, &vk.scene.lightSetLayout) != VK_SUCCESS) goto fail;
    range.size = sizeof(LightConstants);
    pi.setLayoutCount = 1; pi.pSetLayouts = &vk.scene.lightSetLayout;
    if (vkCreatePipelineLayout(vk.device, &pi, NULL, &vk.scene.lightLayout) != VK_SUCCESS) goto fail;
    const unsigned lightSets = FRAMES * (SCENE_TARGETS + 1);
    /* (and one more of the blur's sets, coverSet: 8 storage images and 2 filtered) */
    VkDescriptorPoolSize size[3] = {{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, FRAMES * SCENE_TARGETS * 9 + 8 + lightSets * (2 + SCENE_LIGHT_IMAGES)},
                                    {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, FRAMES * SCENE_TARGETS * 2 + 2 + lightSets * SCENE_LIGHT_FILTERED},
                                    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, lightSets}};
    VkDescriptorPoolCreateInfo dpi = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dpi.maxSets = FRAMES * SCENE_TARGETS * 2 + 1 + lightSets; dpi.poolSizeCount = 3; dpi.pPoolSizes = size;
    if (vkCreateDescriptorPool(vk.device, &dpi, NULL, &vk.scene.pool) != VK_SUCCESS) goto fail;
    /* The 1x wide target and its scratch, images that last as long as the device. */
    VkDescriptorSetAllocateInfo coverInfo = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = vk.scene.pool, .descriptorSetCount = 1, .pSetLayouts = &vk.scene.dofSetLayout};
    if (vkAllocateDescriptorSets(vk.device, &coverInfo, &vk.scene.coverSet) != VK_SUCCESS) goto fail;
    VkDescriptorImageInfo coverImages[2] = {{VK_NULL_HANDLE, vk.wideView, VK_IMAGE_LAYOUT_GENERAL},
                                            {VK_NULL_HANDLE, vk.scratchView, VK_IMAGE_LAYOUT_GENERAL}};
    VkWriteDescriptorSet coverWrite = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = vk.scene.coverSet,
        .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE};
    for (uint32_t i = 0; i < 2; i++) {
        coverWrite.dstBinding = i; coverWrite.pImageInfo = &coverImages[i];
        vkUpdateDescriptorSets(vk.device, 1, &coverWrite, 0, NULL);
    }
    enum { SCENE_SET_COUNT = FRAMES * SCENE_TARGETS };
    VkDescriptorSetLayout lightLayouts[SCENE_SET_COUNT], dofLayouts[SCENE_SET_COUNT], depthLayouts[SCENE_SET_COUNT];
    VkDescriptorSet lightAlloc[SCENE_SET_COUNT], dofAlloc[SCENE_SET_COUNT], depthAlloc[SCENE_SET_COUNT];
    for (int i = 0; i < SCENE_SET_COUNT; i++) {
        lightLayouts[i] = vk.scene.lightSetLayout;
        dofLayouts[i] = vk.scene.dofSetLayout;
        depthLayouts[i] = vk.movieSetLayout;
    }
    VkDescriptorSetAllocateInfo batchAi = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = vk.scene.pool, .descriptorSetCount = SCENE_SET_COUNT};
    batchAi.pSetLayouts = lightLayouts;
    if (vkAllocateDescriptorSets(vk.device, &batchAi, lightAlloc) != VK_SUCCESS) goto fail;
    batchAi.pSetLayouts = dofLayouts;
    if (vkAllocateDescriptorSets(vk.device, &batchAi, dofAlloc) != VK_SUCCESS) goto fail;
    batchAi.pSetLayouts = depthLayouts;
    if (vkAllocateDescriptorSets(vk.device, &batchAi, depthAlloc) != VK_SUCCESS) goto fail;
    for (int k = 0; k < FRAMES; k++) for (int t = 0; t < SCENE_TARGETS; t++) {
        int idx = k * SCENE_TARGETS + t;
        vk.frames[k].sceneLightSet[t] = lightAlloc[idx];
        memset(vk.frames[k].sceneLightViews[t], 0, sizeof(vk.frames[k].sceneLightViews[t]));
        vk.frames[k].sceneDofSet[t] = dofAlloc[idx];
        vk.frames[k].sceneDepthSet[t] = depthAlloc[idx];
        memset(vk.frames[k].sceneViews[t], 0, sizeof(vk.frames[k].sceneViews[t]));
    }
    VkDescriptorSetLayout pairLayouts[FRAMES];
    VkDescriptorSet pairAlloc[FRAMES];
    for (int k = 0; k < FRAMES; k++) pairLayouts[k] = vk.scene.lightSetLayout;
    batchAi.descriptorSetCount = FRAMES;
    batchAi.pSetLayouts = pairLayouts;
    if (vkAllocateDescriptorSets(vk.device, &batchAi, pairAlloc) == VK_SUCCESS) {
        for (int k = 0; k < FRAMES; k++) {
            vk.frames[k].sceneLightPairSet = pairAlloc[k];
            memset(vk.frames[k].sceneLightPairViews, 0, sizeof(vk.frames[k].sceneLightPairViews));
        }
    }
    if (!now) {
        memset(&sceneBuild.made, 0, sizeof(sceneBuild.made));
        SDL_SetAtomicInt(&sceneBuild.done, 0);
        sceneBuild.thread = hostThreadCreate(sceneBuildRun, "scene pipelines", NULL);
        if (sceneBuild.thread) {
            gpuLog("scene: compiling the depth of field's and the lighting's pipelines on a thread of their own");
            return 0;
        }
    }
    ScenePipelines made = {0};
    sceneCompile(&made);
    return sceneFinish(&made);
fail:
    sceneDestroy();
    gpuLog("scene: the depth of field and the lighting could not be set up on this device");
    return 0;
}
int sceneMake(void) {
    if (sceneBuild.startup && sceneBuild.thread) {
        sceneBuildCollect(1);
        return vk.scene.state > 0;
    }
    return sceneMakeNow(0);
}

void sceneMakeStartup(void) {
    sceneBuild.startup = 1;
    sceneMakeNow(0);
    if (!sceneBuild.thread) sceneBuild.startup = 0;
}

/* First use only replaces dummy bindings. Hand off any recording that
 * used them and let each context update its own sets when it returns.
 * Resizing still waits for the previous images before freeing them. */
static void scenePrepareImages(VkImage old) {
    if (old) {
        deviceIdle(DEVICE_IDLE_FLUSH);
    } else {
        endBatch();
        submitFrame(NULL, NULL);
    }
}

/* Target t's depth image, at least w x h hi-res pixels. */
int sceneDepthImage(int t, int w, int h) {
    int reuse = vk.scene.depth[t] && vk.scene.depthW[t] >= w && vk.scene.depthH[t] >= h;
    w = w > vk.scene.depthW[t] ? w : vk.scene.depthW[t];
    h = h > vk.scene.depthH[t] ? h : vk.scene.depthH[t];
    if (reuse) {
        if (!(vk.scene.depthSystem & (1u << t))) return 1;
        uint64_t now = SDL_GetTicksNS();
        if (now < vk.scene.depthRetryNs[t]) return 1;
        vk.scene.depthRetryNs[t] = now + UINT64_C(2000000000);
        if (deviceHeapPercent((VkDeviceSize)w * h * 4) >= 92) return 1;
    } else {
        scenePrepareImages(vk.scene.depth[t]);
        destroyImage(&vk.scene.depth[t], &vk.scene.depthMemory[t], &vk.scene.depthView[t]);
        vk.scene.depthW[t] = vk.scene.depthH[t] = 0;
    }
    VkImage image;
    VkDeviceMemory memory;
    VkImageView view;
    int local = acquireImage32(&image, &memory, &view, w, h);
    if (!local && reuse) return 1;
    if (!local && gvkCompactPackCache()) local = createImage32(&image, &memory, &view, w, h);
    if (!local && !createImage32Memory(&image, &memory, &view, w, h, 1)) {
        gpuWarnOnce("scenedepth", "scene: no room for a %dx%d depth image: no depth of field while that lasts", w, h);
        return 0;
    }
    if (reuse) {
        /* The next scene clears the depth before its first draw. */
        deviceIdle(DEVICE_IDLE_FLUSH);
        destroyImage(&vk.scene.depth[t], &vk.scene.depthMemory[t], &vk.scene.depthView[t]);
        gpuLog("scene: %dx%d depth image returned to device memory", w, h);
    }
    vk.scene.depthSystem &= ~(1u << t);
    if (!local) {
        vk.scene.depthSystem |= 1u << t;
        vk.scene.depthRetryNs[t] = SDL_GetTicksNS() + UINT64_C(2000000000);
        gpuLog("scene: keeping a %dx%d depth image in compatible system memory", w, h);
    }
    vk.scene.depth[t] = image;
    vk.scene.depthMemory[t] = memory;
    vk.scene.depthView[t] = view;
    vk.scene.depthW[t] = w; vk.scene.depthH[t] = h;
    toGeneral(recording(), vk.scene.depth[t]);
    vk.needBarrier = 1;
    return 1;
}

/* Target t's depth plane (tileHiDepthPass), at least w x h hi-res pixels:
 * the size of its copy, so a batch's pass covers both attachments. */
static int scenePlane(int t, int w, int h) {
    if (vk.scene.plane[t] != VK_NULL_HANDLE && vk.scene.planeW[t] >= w && vk.scene.planeH[t] >= h) return 1;
    w = w > vk.scene.planeW[t] ? w : vk.scene.planeW[t];
    h = h > vk.scene.planeH[t] ? h : vk.scene.planeH[t];
    deviceIdle(DEVICE_IDLE_FLUSH);
    destroyImage(&vk.scene.plane[t], &vk.scene.planeMemory[t], &vk.scene.planeView[t]);
    vk.scene.planeW[t] = vk.scene.planeH[t] = 0;
    if (!createImage32(&vk.scene.plane[t], &vk.scene.planeMemory[t], &vk.scene.planeView[t], w, h) &&
        !createImage32Memory(&vk.scene.plane[t], &vk.scene.planeMemory[t], &vk.scene.planeView[t], w, h, 1)) {
        gpuWarnOnce("sceneplane", "scene: no room for a %dx%d depth plane: the scene's batches take the lists", w, h);
        return 0;
    }
    vk.scene.planeW[t] = w; vk.scene.planeH[t] = h;
    toGeneral(recording(), vk.scene.plane[t]);
    vk.needBarrier = 1;
    return 1;
}

/* Only the current scene rectangle is copied out of the plane. Clearing
 * the entire wide attachment every scene needlessly touches unrelated rows. */
static void clearScenePlane(VkCommandBuffer cmd, int t, int n, VkClearColorValue value) {
    VRect r = vk.scene.rect[t];
    int x = r.x0 * n, y = r.y0 * n;
    int right = (r.x1 + 1) * n, bottom = (r.y1 + 1) * n;
    if (right > vk.scene.planeW[t]) right = vk.scene.planeW[t];
    if (bottom > vk.scene.planeH[t]) bottom = vk.scene.planeH[t];
    if (right <= x || bottom <= y) return;
    VkRenderingAttachmentInfo color = {
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = vk.scene.planeView[t],
        .imageLayout = VK_IMAGE_LAYOUT_GENERAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        .clearValue.color = value,
    };
    VkRenderingInfo info = {
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .renderArea = {{x, y}, {(uint32_t)(right - x), (uint32_t)(bottom - y)}},
        .layerCount = 1,
        .colorAttachmentCount = 1,
        .pColorAttachments = &color,
    };
    vkCmdBeginRendering(cmd, &info);
    vkCmdEndRendering(cmd);
}

/* The planes' scene frames into the depth images, which hold the scene's
 * depth again from here: at gvkSceneEnd, before anything reads it, or when a
 * copy has outgrown its plane (drawHiBatch), the rest of the scene then
 * taking the lists. Recorded into cmd, outside any pass. */
void scenePlanesFlush(VkCommandBuffer cmd) {
    if (!vk.scene.planes) return;
    vk.scene.planes = 0;
    int n = vk.hiN;
    rasterBarrier(cmd);
    for (int t = 0; t < vk.scene.targets && t < 2; t++) {
        VRect r = vk.scene.rect[t];
        int x = r.x0 * n, y = r.y0 * n, w = (r.x1 - r.x0 + 1) * n, h = (r.y1 - r.y0 + 1) * n;
        if (x + w > vk.scene.planeW[t]) w = vk.scene.planeW[t] - x;
        if (y + h > vk.scene.planeH[t]) h = vk.scene.planeH[t] - y;
        if (w > vk.scene.depthW[t]) w = vk.scene.depthW[t];
        if (h > vk.scene.depthH[t]) h = vk.scene.depthH[t];
        if (w <= 0 || h <= 0) continue;
        VkImageCopy c = {0};
        c.srcSubresource = c.dstSubresource = colorLayers;
        c.srcOffset.x = x; c.srcOffset.y = y;
        c.extent = (VkExtent3D){(uint32_t)w, (uint32_t)h, 1};
        vkCmdCopyImage(cmd, vk.scene.plane[t], VK_IMAGE_LAYOUT_GENERAL, vk.scene.depth[t], VK_IMAGE_LAYOUT_GENERAL, 1, &c);
    }
    rasterBarrier(cmd);
}

/* Blur and lighting use the same scratch format. The preparation worker
 * leaves both fallbacks off so it never touches live render resources. */
int makeSceneLayer(int w, int h, int allowSystem, int releasePresent, VkImage* image, VkDeviceMemory* memory, VkImageView* view) {
    VkImageCreateInfo ii = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D, .format = VK_FORMAT_R16G16B16A16_SFLOAT,
        .extent = {(uint32_t)w, (uint32_t)h, 1}, .mipLevels = 1, .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT};
    if (ii.extent.width > vk.limits.maxImageDimension2D || ii.extent.height > vk.limits.maxImageDimension2D ||
        vkCreateImage(vk.device, &ii, NULL, image) != VK_SUCCESS) {
        *image = VK_NULL_HANDLE;
        return 0;
    }
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(vk.device, *image, &req);
    VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = req.size, .memoryTypeIndex = findMemory(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0)};
    VkResult result = vkAllocateMemory(vk.device, &ai, NULL, memory);
    if (result == VK_ERROR_OUT_OF_DEVICE_MEMORY &&
        ((allowSystem && gvkCompactPackCache()) || (releasePresent && presentReleaseSpare())))
        result = vkAllocateMemory(vk.device, &ai, NULL, memory);
    int system = 0;
    for (uint32_t m = 0; allowSystem && result == VK_ERROR_OUT_OF_DEVICE_MEMORY && m < vk.memProps.memoryTypeCount; m++) {
        if (!(req.memoryTypeBits & (1u << m)) ||
            (vk.memProps.memoryTypes[m].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) continue;
        ai.memoryTypeIndex = m;
        result = vkAllocateMemory(vk.device, &ai, NULL, memory);
        system = result == VK_SUCCESS;
    }
    VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = *image,
        .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = ii.format, .subresourceRange = colorRange};
    if (result == VK_SUCCESS && vkBindImageMemory(vk.device, *image, *memory, 0) == VK_SUCCESS &&
        vkCreateImageView(vk.device, &vi, NULL, view) == VK_SUCCESS) return system ? 2 : 1;
    if (result != VK_SUCCESS) *memory = VK_NULL_HANDLE;
    *view = VK_NULL_HANDLE;
    destroyImage(image, memory, view);
    return 0;
}

static void recoverBlurImages(int releasePresent) {
    if (!vk.scene.workSystem) return;
    uint64_t now = SDL_GetTicksNS();
    if (now < vk.scene.workRetryNs) return;
    vk.scene.workRetryNs = now + UINT64_C(2000000000);
    int w = vk.scene.workW, h = vk.scene.workH;
    if (!releasePresent && deviceHeapPercent((VkDeviceSize)w * h * 8) >= 92) return;

    int drained = 0;
    for (int i = 0; i < 6; i++) {
        if (!(vk.scene.workSystem & (1u << i))) continue;
        VkImage image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
        if (!makeSceneLayer(w, h, 0, releasePresent, &image, &memory, &view)) break;
        if (!drained) deviceIdle(DEVICE_IDLE_FLUSH);
        drained = 1;
        destroyImage(&vk.scene.work[i], &vk.scene.workMemory[i], &vk.scene.workView[i]);
        vk.scene.work[i] = image;
        vk.scene.workMemory[i] = memory;
        vk.scene.workView[i] = view;
        vk.scene.workSystem &= ~(1u << i);
        toGeneral(recording(), image);
        vk.needBarrier = 1;
    }
    if (drained && !vk.scene.workSystem) gpuLog("scene: blur layers returned to device memory");
}

int sceneWorkImages(int w, int h, int releasePresent) {
    if (vk.scene.work[0] != VK_NULL_HANDLE && vk.scene.workW >= w && vk.scene.workH >= h) {
        recoverBlurImages(releasePresent);
        return 1;
    }
    w = w > vk.scene.workW ? w : vk.scene.workW;
    h = h > vk.scene.workH ? h : vk.scene.workH;
    scenePrepareImages(vk.scene.work[0]);
    for (int i = 0; i < 6; i++) destroyImage(&vk.scene.work[i], &vk.scene.workMemory[i], &vk.scene.workView[i]);
    vk.scene.workW = vk.scene.workH = 0;
    vk.scene.workSystem = 0;
    for (int i = 0; i < 6; i++) {
        if (takeSceneLayer(w, h, &vk.scene.work[i], &vk.scene.workMemory[i], &vk.scene.workView[i])) continue;
        int made = makeSceneLayer(w, h, 1, releasePresent, &vk.scene.work[i], &vk.scene.workMemory[i], &vk.scene.workView[i]);
        if (!made) {
            for (int k = 0; k <= i; k++) destroyImage(&vk.scene.work[k], &vk.scene.workMemory[k], &vk.scene.workView[k]);
            gpuWarnOnce("scenework", "scene: no room for the %dx%d blur images: no depth of field", w, h);
            return 0;
        }
        if (made == 2) vk.scene.workSystem |= 1u << i;
    }
    if (vk.scene.workSystem) {
        vk.scene.workRetryNs = SDL_GetTicksNS() + UINT64_C(2000000000);
        gpuLog("scene: keeping %dx%d blur layers in compatible system memory", w, h);
    }
    for (int i = 0; i < 6; i++) toGeneral(recording(), vk.scene.work[i]);
    vk.scene.workW = w; vk.scene.workH = h;
    vk.needBarrier = 1;
    return 1;
}

/* Context f's sets for target t name the images as they are now. A view
 * changes only after the device went idle or the context was handed over
 * (sceneDepthImage, sceneWorkImages, the copy's own images), so a set is
 * never rewritten under a command buffer that bound it. */
void sceneSets(FrameCtx* f, int t) {
    VkImageView color = t == SCENE_NARROW ? vk.hiVramView : t == SCENE_WIDE ? vk.hiWideView : vk.interpolationView[INTERP_FRAMES];
    VkImageView want[8] = {color, vk.scene.depthView[t], vk.scene.workView[0], vk.scene.workView[1],
                           vk.scene.workView[2], vk.scene.workView[3], vk.scene.workView[4], vk.scene.workView[5]};
    for (int i = 0; i < 8; i++) if (want[i] == VK_NULL_HANDLE) want[i] = vk.dummy32View;
    if (memcmp(want, f->sceneViews[t], sizeof(want)) == 0) return;
    VkDescriptorImageInfo ii[11];
    VkWriteDescriptorSet w[11];
    for (int i = 0; i < 9; i++) {
        /* 7, 8: the far and near layers again, filtered (dof.comp's composite). */
        ii[i] = (VkDescriptorImageInfo){i < 7 ? VK_NULL_HANDLE : vk.scene.dofSampler, want[i < 7 ? i : i - 5], VK_IMAGE_LAYOUT_GENERAL};
        w[i] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w[i].dstSet = f->sceneDofSet[t]; w[i].dstBinding = (uint32_t)i; w[i].descriptorCount = 1;
        w[i].descriptorType = i < 7 ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        w[i].pImageInfo = &ii[i];
    }
    /* 9: bokeh's image. */
    ii[9] = (VkDescriptorImageInfo){VK_NULL_HANDLE, want[7], VK_IMAGE_LAYOUT_GENERAL};
    w[9] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w[9].dstSet = f->sceneDofSet[t]; w[9].dstBinding = 9; w[9].descriptorCount = 1;
    w[9].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE; w[9].pImageInfo = &ii[9];
    ii[10] = ii[1];
    w[10] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w[10].dstSet = f->sceneDepthSet[t]; w[10].dstBinding = 0; w[10].descriptorCount = 1;
    w[10].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE; w[10].pImageInfo = &ii[10];
    /* Without the working images yet, only the depth set is used (the draws),
     * and the colour and the depth of the blur's (a painted view's scale). */
    int have = vk.scene.workView[0] != VK_NULL_HANDLE;
    if (!have) w[2] = w[10];
    vkUpdateDescriptorSets(vk.device, have ? 11 : 3, w, 0, NULL);
    memcpy(f->sceneViews[t], want, sizeof(want));
}

/* The lighting's working images (16-bit float): seven of at least w x h PS1
 * pixels and six of a quarter of that each way. On the device, else in any
 * memory the device can use, as the blur's. */
int sceneLightImages(int w, int h) {
    if (vk.scene.lightWork[0] != VK_NULL_HANDLE && vk.scene.lightW >= w && vk.scene.lightH >= h) return 1;
    w = w > vk.scene.lightW ? w : vk.scene.lightW;
    h = h > vk.scene.lightH ? h : vk.scene.lightH;
    scenePrepareImages(vk.scene.lightWork[0]);
    for (int i = 0; i < SCENE_LIGHT_IMAGES; i++) destroyImage(&vk.scene.lightWork[i], &vk.scene.lightMemory[i], &vk.scene.lightView[i]);
    vk.scene.lightW = vk.scene.lightH = 0;
    int failLight = envTestFlag("XG_SCENE_TEST_FAIL_LIGHT");
    for (int i = 0; i < SCENE_LIGHT_IMAGES; i++) {
        int iw = sceneLightExtent(i, w), ih = sceneLightExtent(i, h);
        if (!failLight && takeSceneLayer(iw, ih, &vk.scene.lightWork[i], &vk.scene.lightMemory[i], &vk.scene.lightView[i])) continue;
        VkImageCreateInfo ii = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ii.imageType = VK_IMAGE_TYPE_2D; ii.format = VK_FORMAT_R16G16B16A16_SFLOAT;
        ii.extent = (VkExtent3D){(uint32_t)iw, (uint32_t)ih, 1};
        ii.mipLevels = 1; ii.arrayLayers = 1; ii.samples = VK_SAMPLE_COUNT_1_BIT;
        ii.tiling = VK_IMAGE_TILING_OPTIMAL; ii.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE; ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        int ok = (uint32_t)iw <= vk.limits.maxImageDimension2D && (uint32_t)ih <= vk.limits.maxImageDimension2D &&
                 !failLight &&
                 vkCreateImage(vk.device, &ii, NULL, &vk.scene.lightWork[i]) == VK_SUCCESS;
        if (ok) {
            VkMemoryRequirements req;
            vkGetImageMemoryRequirements(vk.device, vk.scene.lightWork[i], &req);
            VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            ai.allocationSize = req.size;
            ai.memoryTypeIndex = findMemory(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0);
            ok = vkAllocateMemory(vk.device, &ai, NULL, &vk.scene.lightMemory[i]) == VK_SUCCESS;
            for (uint32_t m = 0; !ok && m < vk.memProps.memoryTypeCount; m++) {
                if (!(req.memoryTypeBits & (1u << m)) ||
                    (vk.memProps.memoryTypes[m].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) continue;
                ai.memoryTypeIndex = m;
                ok = vkAllocateMemory(vk.device, &ai, NULL, &vk.scene.lightMemory[i]) == VK_SUCCESS;
            }
            if (!ok) vk.scene.lightMemory[i] = VK_NULL_HANDLE;
            if (ok) ok = vkBindImageMemory(vk.device, vk.scene.lightWork[i], vk.scene.lightMemory[i], 0) == VK_SUCCESS;
            if (ok) {
                VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
                vi.image = vk.scene.lightWork[i]; vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
                vi.format = VK_FORMAT_R16G16B16A16_SFLOAT; vi.subresourceRange = colorRange;
                ok = vkCreateImageView(vk.device, &vi, NULL, &vk.scene.lightView[i]) == VK_SUCCESS;
                if (!ok) vk.scene.lightView[i] = VK_NULL_HANDLE;
            }
        } else {
            vk.scene.lightWork[i] = VK_NULL_HANDLE;
        }
        if (!ok) {
            for (int k = 0; k <= i; k++) destroyImage(&vk.scene.lightWork[k], &vk.scene.lightMemory[k], &vk.scene.lightView[k]);
            gpuWarnOnce("scenelight", "scene: no room for the %dx%d lighting images: no scene lighting", w, h);
            return 0;
        }
    }
    for (int i = 0; i < SCENE_LIGHT_IMAGES; i++) toGeneral(recording(), vk.scene.lightWork[i]);
    vk.scene.lightW = w; vk.scene.lightH = h;
    vk.needBarrier = 1;
    return 1;
}

static int sceneLightSet(FrameCtx* f, int t, int pair) {
    VkDescriptorSet set = pair ? f->sceneLightPairSet : f->sceneLightSet[t];
    VkImageView* current = pair ? f->sceneLightPairViews : f->sceneLightViews[t];
    if (!set) return 0;
    VkImageView want[2 + SCENE_LIGHT_IMAGES];
    want[0] = t == SCENE_NARROW ? vk.hiVramView : t == SCENE_WIDE ? vk.hiWideView : vk.interpolationView[INTERP_FRAMES];
    want[1] = vk.scene.depthView[t];
    for (int i = 0; i < SCENE_LIGHT_IMAGES; i++) want[2 + i] = vk.scene.lightView[i];
    if (pair) {
        /* The narrow colour takes quarterB, free after the shafts. tempA
         * carries the placed lights through the composite in both views. */
        want[11] = vk.hiVramView;
        want[6] = vk.scene.depthView[SCENE_NARROW];
    }
    for (int i = 0; i < 2 + SCENE_LIGHT_IMAGES; i++) if (want[i] == VK_NULL_HANDLE) return 0;
    if (memcmp(want, current, sizeof(want)) == 0) return 1;
    VkDescriptorImageInfo ii[2 + SCENE_LIGHT_IMAGES + SCENE_LIGHT_FILTERED];
    VkWriteDescriptorSet w[SCENE_LIGHT_BINDINGS];
    /* light.comp's filtered reads, by its bindings: the surroundings'
     * brightness (10), the bounce (13), the glow (3), the top light, shade
     * and cast shadows (8), and the glow's wide spreads (15). */
    const int filtered[SCENE_LIGHT_FILTERED] = {10, 13, 3, 8, 15};
    for (int i = 0; i < 2 + SCENE_LIGHT_IMAGES + SCENE_LIGHT_FILTERED; i++) {
        int sampled = i >= 2 + SCENE_LIGHT_IMAGES;
        ii[i] = (VkDescriptorImageInfo){sampled ? vk.scene.sampler : VK_NULL_HANDLE,
                                        want[sampled ? filtered[i - 2 - SCENE_LIGHT_IMAGES] : i], VK_IMAGE_LAYOUT_GENERAL};
        w[i] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w[i].dstSet = set; w[i].dstBinding = (uint32_t)i; w[i].descriptorCount = 1;
        w[i].descriptorType = sampled ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        w[i].pImageInfo = &ii[i];
    }
    VkDescriptorBufferInfo bi = {f->spans.buffer, 0, VK_WHOLE_SIZE};
    w[SCENE_LIGHT_BINDINGS - 1] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w[SCENE_LIGHT_BINDINGS - 1].dstSet = set; w[SCENE_LIGHT_BINDINGS - 1].dstBinding = SCENE_LIGHT_BINDINGS - 1;
    w[SCENE_LIGHT_BINDINGS - 1].descriptorCount = 1; w[SCENE_LIGHT_BINDINGS - 1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    w[SCENE_LIGHT_BINDINGS - 1].pBufferInfo = &bi;
    vkUpdateDescriptorSets(vk.device, SCENE_LIGHT_BINDINGS, w, 0, NULL);
    memcpy(current, want, sizeof(want));
    return 1;
}

/* The same lifetime rules as sceneSets. */
void sceneLightSets(FrameCtx* f, int t) { sceneLightSet(f, t, 0); }

int gvkSceneBegin(VRect narrow, const VRect* wide, int insetX, int insetY) {
    vk.scene.active = 0;
    vk.scene.planes = 0;
    if (vk.device == VK_NULL_HANDLE || vk.hiN == 0 || !sceneMake() || (vk.orderedEnabled && !orderedDepthMake())) return 0;
    endBatch();
    int n = vk.hiN;
    if (!sceneDepthImage(SCENE_NARROW, (narrow.x1 - narrow.x0 + 1) * n, (narrow.y1 - narrow.y0 + 1) * n)) return 0;
    vk.scene.rect[SCENE_NARROW] = narrow;
    vk.scene.targets = 1;
    if (wide != NULL && vk.hiWide != VK_NULL_HANDLE) {
        hiWideRows(wide->y1 + 1); /* under memory pressure growth can turn upscaling off */
        hiWideReserve(*wide);
        if (vk.hiN != n) return 0;
        if (vk.hiWide != VK_NULL_HANDLE) {
            /* Both copies or neither: the game can capture either, and they
             * must show the same picture. */
            if (!sceneDepthImage(SCENE_WIDE, (wide->x1 - wide->x0 + 1) * n, (wide->y1 - wide->y0 + 1) * n)) return 0;
            vk.scene.rect[SCENE_WIDE] = *wide;
            vk.scene.insetX = insetX; vk.scene.insetY = insetY;
            vk.scene.targets = 2;
        }
    }
    if (vk.hiN != n) return 0;
    hiTwinSceneBegin();
    /* With tile passes the batches keep the depth in planes in the copies'
     * own pixel grid (tileHiDepthPass), copied into the depth images at the
     * end (scenePlanesFlush): the depth images' frames cannot be a pass's
     * attachment beside the copy's. */
    vk.scene.planes = vk.orderedEnabled && tileScaleAllowed(n, 1) && hiresSceneScaleNow() >= n && !hiresSceneMsaaNow() &&
                      vk.tileHiDepthDraw && vk.tileHiWideDepthDraw &&
                      scenePlane(SCENE_NARROW, VRAM_W * n, VRAM_H * n) &&
                      (vk.scene.targets < 2 || scenePlane(SCENE_WIDE, vk.hiWideW * n, vk.hiWideH * n));
    VkCommandBuffer cmd = recording();
    rasterBarrier(cmd);
    VkClearColorValue nothing = {.uint32 = {0xFFFFFFFFu, 0, 0, 0}}; /* dof.comp DEPTH_FAR */
    for (int t = 0; t < vk.scene.targets; t++) {
        int planeCovers = vk.scene.planes && t < 2 &&
            (vk.scene.rect[t].x1 - vk.scene.rect[t].x0 + 1) * n >= vk.scene.depthW[t] &&
            (vk.scene.rect[t].y1 - vk.scene.rect[t].y0 + 1) * n >= vk.scene.depthH[t] &&
            (vk.scene.rect[t].x1 + 1) * n <= vk.scene.planeW[t] &&
            (vk.scene.rect[t].y1 + 1) * n <= vk.scene.planeH[t];
        if (!planeCovers)
            vkCmdClearColorImage(cmd, vk.scene.depth[t], VK_IMAGE_LAYOUT_GENERAL, &nothing, 1, &colorRange);
        if (vk.scene.planes && t < 2) clearScenePlane(cmd, t, n, nothing);
    }
    vk.needBarrier = 1;
    vk.scene.active = 1;
    return 1;
}

/* dof.comp's passes for a frame. `primary` is the target the blurred layers
 * are made from, its frame (x, y, w, h) 1x pixels of its colour image, at n
 * hi-res pixels each; the layers are then laid over it, and over `second`
 * (or -1), whose frame (sx, sy, sw, sh) starts at (layerX, layerY) of the
 * primary's. Each target's depth image starts at its frame's corner. */
void sceneBlur(int primary, int x, int y, int w, int h, int second, int sx, int sy, int sw, int sh,
                      int layerX, int layerY, int n, const DofParams* p) {
    if (w <= 0 || h <= 0 || n <= 0) return;
    if (!sceneWorkImages(w * dofScale(n), h * dofScale(n), 1)) return;
    if (primary != SCENE_REPLAY && vk.hiN != n) return;
    cpuResolveFlush();
    endBatch();
    VkCommandBuffer cmd = recording();
    FrameCtx* ctx = frame();
    sceneSets(ctx, primary);
    if (second >= 0) sceneSets(ctx, second);
    sceneBlurRecord(cmd, ctx, primary, x, y, w, h, second, sx, sy, sw, sh, layerX, layerY, n, p);
}

/* The original frame is an inset of the wide one. Only a fully contained
 * view can be written by a single dispatch over the wide image. */
static int sceneInset(int primary, int second, int w, int h, int sw, int sh, int layerX, int layerY) {
    return primary == SCENE_WIDE && second == SCENE_NARROW && sw > 0 && sh > 0 &&
           layerX >= 0 && layerY >= 0 && sw <= w - layerX && sh <= h - layerY;
}

/* Both targets use the same 4x4 dither matrix and origin. Compare the
 * high-resolution pixel offsets in the grid selected by the colour mode. */
static int sceneDitherAligned(int color, int n, int dx, int dy) {
    int period = color == HIRES_COLOR_DITHER_1X ? 4 * n : color == HIRES_COLOR_DITHER_HI ? 4 : 1;
    return dx % period == 0 && dy % period == 0;
}

/* The passes alone, into a command buffer being recorded: the images exist
 * (sceneWorkImages for w x h) and ctx's sets name them (sceneSets). */
void sceneBlurRecord(VkCommandBuffer cmd, FrameCtx* ctx, int primary, int x, int y, int w, int h, int second,
                            int sx, int sy, int sw, int sh, int layerX, int layerY, int n, const DofParams* p) {
    rasterBarrier(cmd);
    vk.needBarrier = 0;
    int q = gtStart(cmd, GT_DOF);
    VkPipeline bound = VK_NULL_HANDLE;
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, vk.scene.dofLayout, 0, 1, &ctx->sceneDofSet[primary], 0, NULL);
    /* The layers' pixels per PS1 pixel, and the prefilter's samples per layer
     * pixel each way: all of the copy's under it, at most three. */
    int s = dofScale(n), per = (n + s - 1) / s;
    DofConstants c = {0, n, per < 3 ? per : 3, (p->debug ? 1 : 0) | (p->figures >= 256 ? 2 : 0) | (p->debug == 2 ? 4 : 0) | ((p->figures < 0 ? 0 : p->figures > 256 ? 256 : p->figures) << 8), x * n, y * n, w * n, h * n, w * s, h * s, 0, 0,
                      p->focus * 16.0f, p->band, p->gain, p->radius};
    c.scale = s;
    c.color = vk.hiColor;
    c.ditherX = vk.scene.ditherX; c.ditherY = vk.scene.ditherY;
    if (p->tilt > 0) { /* the tilt-shift (xg-rgcf.5.14) */
        int shown = h - p->tiltHidden;
        c.tilt = (int32_t)(p->tilt * 16.0f + 0.5f) | (shown < 1 ? h : shown) << 16;
    }
    c.bokeh = p->bokeh;
    int paired = vk.scene.dofPair && sceneInset(primary, second, w, h, sw, sh, layerX, layerY) &&
                 sceneDitherAligned(c.color, n, (x + layerX - sx) * n, (y + layerY - sy) * n);
    /* Prefilter, map the tiles each layer can reach, blur the layers,
     * spread bokeh when enabled, then composite (dof.comp). */
    enum { TILE_SOURCES = 8, TILE_SPREAD = 9, TILE_SIDE = 8 };
    static const int order[] = {0, TILE_SOURCES, TILE_SPREAD, 1, 2, 3, 4, 6, 7, 5};
    for (size_t k = 0; k < sizeof(order) / sizeof(order[0]); k++) {
        int pass = order[k];
        if ((pass == 6 || pass == 7) && !(p->bokeh > 0)) continue;
        VkPipeline pipeline = vk.scene.dofOnly[pass];
        if (pass == 5 && paired) {
            c.otherX = sx * n; c.otherY = sy * n;
            c.otherW = sw * n; c.otherH = sh * n;
            c.layerX = layerX; c.layerY = layerY;
            pipeline = vk.scene.dofPair;
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, vk.scene.dofLayout, 1, 1, &ctx->sceneDofSet[second], 0, NULL);
        } else if (pass == 5 && vk.scene.dofComposite) {
            pipeline = vk.scene.dofComposite;
        }
        if (!pipeline) pipeline = vk.scene.dof;
        if (pipeline != bound) {
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
            bound = pipeline;
        }
        c.pass = pass;
        vkCmdPushConstants(cmd, vk.scene.dofLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(c), &c);
        int gw = pass == 5 ? w * n : w * s, gh = pass == 5 ? h * n : h * s;
        if (pass == TILE_SOURCES || pass == TILE_SPREAD) {
            gw = (gw + TILE_SIDE - 1) / TILE_SIDE;
            gh = (gh + TILE_SIDE - 1) / TILE_SIDE;
        }
        vkCmdDispatch(cmd, (uint32_t)(gw + 7) / 8, (uint32_t)(gh + 7) / 8, 1);
        if (pass != 5) computeBarrier(cmd);
    }
    if (!paired && second >= 0 && sw > 0 && sh > 0) {
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, vk.scene.dofLayout, 0, 1, &ctx->sceneDofSet[second], 0, NULL);
        c.pass = 5;
        c.originX = sx * n; c.originY = sy * n; c.sizeW = sw * n; c.sizeH = sh * n;
        c.layerX = layerX; c.layerY = layerY;
        vkCmdPushConstants(cmd, vk.scene.dofLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(c), &c);
        vkCmdDispatch(cmd, (uint32_t)(sw * n + 7) / 8, (uint32_t)(sh * n + 7) / 8, 1);
    }
    /* Both composites read the same layers and write separate scene images. */
    rasterBarrier(cmd);
    gtStop(cmd, q);
    vk.needBarrier = 1;
}

/* Whether any part in use has its numbers in lightBlock's block. The one list of them: whoever makes room for the
 * block asks here too, so no part finds the buffer full. */
int lightNeedsBlock(const LightParams* p) {
    return p->all || p->shadow > 0 || p->fogMost > 0 || p->particles > 0 || p->shafts > 0 || p->clouds > 0 ||
           p->figureLight || p->flicker > 0 || (p->gradeArea > 0 && p->grade > 0) || p->dustCount > 0 || p->glare > 0 ||
           p->rangeOn || p->rangeMeasure || p->sheen > 0 || p->glints > 0 || p->waterLight > 0 || p->top > 0 ||
           p->lampHalo > 0 || p->lampShadow > 0;
}

/* The bytes lightBlock takes for these parameters (with its alignment). */
size_t lightBlockBytes(const LightParams* p) {
    return 16 + LIGHT_BLOCK_BYTES + (p->particles > 0 ? PARTICLE_BLOCK_BYTES : 0);
}

/* What the clouds' layer is (light.comp CLOUD_SLOT): 1 where the far backdrop is a painting; where leaves take the
 * clouds' place there (xg-rgcf.5.36), 2 and over it the game's own tint, seven bits a channel (whole and below 2^24: a
 * float holds it exactly). */
static float cloudLayer(const LightParams* p) {
    if (!p->leaves) return p->cloudFar ? 1.0f : 0.0f;
    int tint = 0;
    for (int k = 0; k < 3; k++) tint |= (int)(p->leafTint[k] * 127.0f + 0.5f) << 7 * k;
    return (float)(2 + tint);
}

/* The shadows' block for a scene, at the end of the frame's span buffer:
 * returns where it starts, in vec4s, or -1 when the buffer has no room (the
 * callers make room first). */
static int32_t lightBlock(FrameCtx* ctx, const LightParams* p, int lampHaloMade, int lampShadowMade) {
    size_t at = (ctx->spanUsed + 15) & ~(size_t)15;
    size_t bytes = LIGHT_BLOCK_BYTES + (p->particles > 0 ? PARTICLE_BLOCK_BYTES : 0);
    if (at + bytes > SPAN_BYTES) return -1;
    float* b = (float*)(ctx->spans.map + at);
    int count = p->figures < 0 ? 0 : p->figures > SCENE_FIGURES ? SCENE_FIGURES : p->figures;
    b[0] = p->sun[0]; b[1] = p->sun[1]; b[2] = p->sun[2]; b[3] = p->shadow;
    b[4] = (float)count; b[5] = b[6] = b[7] = -1.0f; /* yzw: the open sky's colour (the fog pass writes it; < 0: none) */
    /* Light shafts' settings (light.comp SHAFT_SLOT: the block's last vec4). */
    b[4 * (3 + SCENE_FIGURES)] = p->shafts; b[4 * (3 + SCENE_FIGURES) + 1] = p->shaftTime;
    b[4 * (3 + SCENE_FIGURES) + 2] = p->glare; /* sun glare (xg-rgcf.5.24); +3: how open, written by the fog pass */
    b[4 * (3 + SCENE_FIGURES) + 3] = 0;
    /* Cloud shadows' settings (light.comp CLOUD_SLOT, xg-rgcf.5.17): how much
     * of the sun a cloud takes, a cloud's size, the drift; then the room's
     * origin in view space and what the layer is (cloudLayer). */
    float* cl = b + 4 * (4 + SCENE_FIGURES);
    cl[0] = p->clouds; cl[1] = p->cloudSize; cl[2] = p->cloudDrift[0]; cl[3] = p->cloudDrift[1];
    cl[4] = p->roomTrans[0]; cl[5] = p->roomTrans[1]; cl[6] = p->roomTrans[2];
    cl[7] = cloudLayer(p);
    /* Firelight's settings (light.comp FLICKER_SLOT, xg-rgcf.5.20). */
    float* fl = b + 4 * (6 + SCENE_FIGURES);
    fl[0] = p->flicker; fl[1] = p->flickerTime; fl[2] = p->flickerSpeed; fl[3] = p->flickerIrregular;
    /* The colour grade adapting to the area (light.comp AREA_SLOT, xg-rgcf.5.22). */
    float* ar = b + 4 * (7 + SCENE_FIGURES);
    ar[0] = ar[1] = ar[2] = 0.5f; ar[3] = p->gradeArea;
    /* Footstep dust (light.comp DUST_SLOT, xg-rgcf.5.23). */
    float* du = b + 4 * (8 + SCENE_FIGURES);
    int puffs = p->dustCount < 0 ? 0 : p->dustCount > SCENE_DUST ? SCENE_DUST : p->dustCount;
    du[0] = (float)puffs; du[1] = p->dustSize; du[2] = p->dustCover; du[3] = 0;
    for (int k = 0; k < puffs; k++) {
        float* q = du + 4 + 8 * k;
        q[0] = p->dust[k][0]; q[1] = p->dust[k][1]; q[2] = p->dust[k][2]; q[3] = p->dust[k][3];
        q[4] = p->dust[k][4]; q[5] = p->dust[k][5]; q[6] = p->dust[k][6]; q[7] = 0;
    }
    /* The picture's range (light.comp RANGE_SLOT): the line that keeps it (a dark gain of 0: none); its ends and
     * middles are pass 26's to write. */
    float* rg = b + 4 * (8 + SCENE_FIGURES + 1 + 2 * SCENE_DUST);
    rg[0] = p->rangeOn ? p->rangeMiddle : 0; rg[1] = p->rangeOn ? p->rangeDark : 0;
    rg[2] = p->rangeOn ? p->rangeBright : 0; rg[3] = p->rangeOn ? p->rangeTarget : 0;
    for (int k = 4; k < 12; k++) rg[k] = 0;
    rg[12] = p->sheen; rg[13] = p->glints; rg[14] = p->glintDensity; rg[15] = p->surfaceTime; /* SURFACE_SLOT */
    /* The light kept (light.comp KEEP_SLOT, xg-rgcf.5.33): the clouds' give-back and the top light's mean, which
     * the fog pass measures; 1: nothing changed. */
    rg[16] = rg[17] = 1.0f;
    rg[18] = (float)p->keepSky; /* KEEP_SLOT z: the sky keeps its colour */
    rg[19] = p->glintSea ? 1.0f : 0; /* KEEP_SLOT w: the open sea may be where nothing is drawn (water glints) */
    /* The world map's sky centre in view space (light.comp REACH_SLOT): the
     * player's origin, equal to roomTrans outside the world map. */
    for (int i = 0; i < 3; i++) rg[20 + i] = p->roomTrans[i] + p->roomOffset[i];
    rg[23] = 0.0f;
    /* The light water throws (light.comp WATER_SLOT, xg-rgcf.5.39); its pass 28 sets rg[28] where it finds water and
     * counts a pool's level pixels in rg[30]. */
    rg[24] = p->waterLight;
    rg[25] = (float)((p->waterDay ? 1 : 0) | (p->waterSea ? 2 : 0) | (p->waterFigures ? 4 : 0));
    rg[26] = p->waterCell; rg[27] = p->waterReach;
    rg[28] = 0; rg[29] = p->waterTall; rg[30] = rg[31] = 0;
    /* Particles by place (light.comp PLACE_SLOT, slot 145, xg-rgcf.5.35): x kind, y share of snow
     * (1 in fields, -1 on the world map until pass 18 writes it), zw extra origin offset (view units). */
    rg[32] = (float)p->placeKind;
    rg[33] = p->placeMeasure ? -1.0f : 1.0f;
    rg[34] = p->placeOrigin[0];
    rg[35] = p->placeOrigin[1];
    /* Slot 146 on (rg[36..]) is LAMP_SLOT (2 + 2 * SCENE_FIGURES vec4s). */
    memset(rg + 36, 0, (2 + 2 * SCENE_FIGURES) * 16);
    if (lampHaloMade) rg[36] = p->lampHalo;
    if (lampShadowMade) {
        rg[37] = p->lampShadow;
        rg[38] = p->lampPool;
        rg[40] = p->lampHeight;
    }
    if (lampHaloMade || lampShadowMade) rg[39] = p->lampFlicker;
    memcpy(b + 4 * BATTLE_LIGHT_SLOT, p->battleLight, sizeof p->battleLight);
    if (lampShadowMade && p->lampShadow > 0 && p->fixtureGain > 0) {
        const RoomFixtures* lights = roomFixtures(p->fixtureRoom);
        /* LAMP_SLOT + 1: x height, yz gains on sprites and scenery. Positive
         * count for fixed lights, zero until pass 45 finds any elsewhere. */
        rg[41] = p->figureLight ? fminf(1, (lights ? lights->sprites : 0.86f) * p->fixtureGain) : 0;
        rg[42] = fminf(1, (lights ? lights->scenery : 0.80f) * p->fixtureGain);
        if (lights) {
            rg[23] = fminf(p->fixtureGain, 1.0f); /* REACH_SLOT.w: fade room shade with the placed lights */
            rg[43] = (float)lights->count;
            fixturesInView(b + 4 * FIXTURE_SLOT, lights, p->fixtureScale, p->roomRot, p->roomTrans);
        }
    }
    for (int k = 0; k < count; k++) {
        b[8 + 4 * k] = p->figure[k][0]; b[9 + 4 * k] = p->figure[k][1]; b[10 + 4 * k] = p->figure[k][2];
        b[11 + 4 * k] = p->fieldContact;
    }
    if (p->particles > 0) {
        float* q = (float*)(ctx->spans.map + at + LIGHT_BLOCK_BYTES); /* light.comp PART_SLOT */
        for (int i = 0; i < 3; i++) {
            q[4 * i] = p->roomRot[i][0]; q[4 * i + 1] = p->roomRot[i][1]; q[4 * i + 2] = p->roomRot[i][2];
            q[4 * i + 3] = p->roomTrans[i];
        }
        q[12] = p->particleBox; q[13] = p->particleTime; q[14] = p->particleSize; q[15] = (float)p->particles;
        q[16] = p->blurBand; q[17] = p->blurGain; q[18] = p->blurRadius;
        /* light.comp: the tilt-shift's radius in 16ths << 10 | its rows not shown (both whole: a float holds them exactly) */
        int hidden = p->blurTiltHidden < 0 ? 0 : p->blurTiltHidden > 1023 ? 1023 : p->blurTiltHidden;
        q[19] = p->blurTilt > 0 ? (float)((int)(p->blurTilt * 16.0f + 0.5f) << 10 | hidden) : 0.0f;
        /* Start both levels of the tile masks empty. Pass 20 sets the bits. */
        memset(ctx->spans.map + at + LIGHT_BLOCK_BYTES + (5 + 3 * PARTICLES_MAX) * 16, 0, PARTICLE_MASK_BYTES);
    }
    ctx->spanUsed = at + bytes;
    return (int32_t)(at / 16);
}

/* Packed inset origin and size replace the pass number and tap count in
 * the paired shaders. They are not used by the final blends. */
static int sceneLightPair(FrameCtx* ctx, int primary, int w, int h, int second, int sx, int sy, int sw, int sh,
                          int layerX, int layerY, int n) {
    return sceneInset(primary, second, w, h, sw, sh, layerX, layerY) &&
           sx >= 0 && sy >= 0 && sx * n < 65536 && sy * n < 65536 && sw * n < 65536 && sh * n < 65536 &&
           sceneLightSet(ctx, primary, 1);
}

static void bindScenePair(VkCommandBuffer cmd, FrameCtx* ctx, VkPipeline pipeline, LightConstants c,
                          int sx, int sy, int sw, int sh, int layerX, int layerY) {
    c.pass = (int32_t)((uint32_t)(sy * c.n) << 16 | (uint32_t)(sx * c.n));
    c.taps = (int32_t)((uint32_t)(sh * c.n) << 16 | (uint32_t)(sw * c.n));
    c.layerX = layerX; c.layerY = layerY;
    if (sceneDitherAligned(c.color, c.n, c.originX + (layerX - sx) * c.n, c.originY + (layerY - sy) * c.n))
        c.flags |= LIGHT_SAME_DITHER;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, vk.scene.lightLayout, 0, 1, &ctx->sceneLightPairSet, 0, NULL);
    vkCmdPushConstants(cmd, vk.scene.lightLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(c), &c);
}

/* light.comp's pipeline for a pass: its own when it has one (sceneCompile),
 * else the general one; *bound: the one bound now. */
static void lightPipeline(VkCommandBuffer cmd, int pass, VkPipeline* bound) {
    VkPipeline want = pass >= 0 && pass < LIGHT_PASS_COUNT && vk.scene.lightOnly[pass] ? vk.scene.lightOnly[pass] : vk.scene.light;
    if (*bound != want) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, want);
        *bound = want;
    }
}

/* The composite's, with optional water light and/or lamp halos/shadows. */
static void compositePipeline(VkCommandBuffer cmd, int water, int lamps, VkPipeline* bound) {
    VkPipeline want = water && lamps ? vk.scene.lightWaterLamp
                    : water          ? vk.scene.lightWater
                    : lamps          ? vk.scene.lightLampComposite
                                     : VK_NULL_HANDLE;
    if (!want) {
        lightPipeline(cmd, LIGHT_COMPOSITE, bound);
        return;
    }
    if (*bound != want) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, want);
        *bound = want;
    }
}

/* All pixels contribute to the room colour and glare. Let 64 groups gather
 * them concurrently, then reduce their totals in the original final group.
 * Both passes use this frame's span buffer. A full buffer can still use the
 * single-group calculation without interrupting a recorded scene. */
static void recordFog(VkCommandBuffer cmd, FrameCtx* ctx, LightConstants c, VkPipeline* bound, int placeMeasure) {
    enum { groups = 8, bytes = groups * groups * 5 * 16 }; /* five vec4s a group: light.comp fogColour */
    size_t at = (ctx->spanUsed + 15) & ~(size_t)15;
    c.layerX = 0;
    if (at > 0 && at + bytes <= SPAN_BYTES) {
        ctx->spanUsed = at + bytes;
        c.layerX = (int32_t)(at / 16);
        c.pass = LIGHT_FOG_PARTIAL;
        if (placeMeasure) {
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, vk.scene.lightFogPartialPlace);
            *bound = vk.scene.lightFogPartialPlace;
        } else {
            lightPipeline(cmd, c.pass, bound);
        }
        vkCmdPushConstants(cmd, vk.scene.lightLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(c), &c);
        vkCmdDispatch(cmd, groups, groups, 1);
        lightingPassBarrier(cmd);
    }
    c.pass = LIGHT_FOG;
    if (placeMeasure) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, vk.scene.lightFogPlace);
        *bound = vk.scene.lightFogPlace;
    } else {
        lightPipeline(cmd, c.pass, bound);
    }
    vkCmdPushConstants(cmd, vk.scene.lightLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(c), &c);
    vkCmdDispatch(cmd, 1, 1, 1);
}

/* light.comp's passes for a frame, as sceneBlurRecord's: the layers are made
 * from `primary` on the PS1's pixel grid and laid over it and over `second`.
 * (centerX, centerY): the projection centre in the primary's frame. */
int32_t sceneLightRecord(VkCommandBuffer cmd, FrameCtx* ctx, int primary, int x, int y, int w, int h, int second,
                                int sx, int sy, int sw, int sh, int layerX, int layerY, int n, const LightParams* p,
                                float centerX, float centerY) {
    rasterBarrier(cmd);
    vk.needBarrier = 0;
    int q = gtStart(cmd, GT_LIGHT);
    VkPipeline bound = VK_NULL_HANDLE;
    lightPipeline(cmd, 0, &bound);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, vk.scene.lightLayout, 0, 1, &ctx->sceneLightSet[primary], 0, NULL);
    /* prepare's samples per PS1 pixel: all of them up to 3x, nine beyond. */
    int shadows = p->all || p->shadow > 0, fog = p->all || p->fogMost > 0, particles = p->particles > 0;
    int shafts = p->shafts > 0, clouds = p->clouds > 0, figures = p->figureLight != 0;
    int area = p->gradeArea > 0 && p->grade > 0, dust = p->dustCount > 0, glare = p->glare > 0;
    int range = p->rangeOn || p->rangeMeasure;
    int surfaces = p->sheen > 0 || p->glints > 0; /* metal sheen, water glints */
    /* The light water throws, by pipelines of its own (sceneWaterPipeline). */
    int water = p->waterLight > 0 && vk.scene.lightOnly[LIGHT_WATER] && vk.scene.lightOnly[LIGHT_WATER + 1] && vk.scene.lightWater;
    int placeMeasure = particles && p->placeKind > 0 && p->placeMeasure && vk.scene.lightFogPlace && vk.scene.lightFogPartialPlace;
    int top = p->top > 0; /* the top light keeps the picture's brightness: its mean, the fog pass's (xg-rgcf.5.33) */
    int lampFinderMade = vk.scene.lightLampComposite != VK_NULL_HANDLE &&
                         vk.scene.lamp[0] != VK_NULL_HANDLE && vk.scene.lamp[1] != VK_NULL_HANDLE &&
                         vk.scene.lamp[2] != VK_NULL_HANDLE;
    int lampHaloMade = lampFinderMade && vk.scene.lamp[3] != VK_NULL_HANDLE;
    int lampShadowMade = lampFinderMade &&
                         vk.scene.lamp[4] != VK_NULL_HANDLE && vk.scene.lamp[5] != VK_NULL_HANDLE &&
                         vk.scene.lamp[6] != VK_NULL_HANDLE && vk.scene.lamp[7] != VK_NULL_HANDLE;
    int lampHalos = lampHaloMade && p->lampHalo > 0;
    int lampShadows = lampShadowMade && p->lampShadow > 0;
    int lamps = lampHalos || lampShadows;
    if (water && lamps && !vk.scene.lightWaterLamp) water = 0;
    int32_t block = lightNeedsBlock(p) ? lightBlock(ctx, p, lampHaloMade, lampShadowMade) : -1;
    if (block < 0) shadows = fog = particles = shafts = clouds = figures = dust = glare = range = surfaces = water = placeMeasure = top = lampHalos = lampShadows = lamps = 0; /* no room for the block: none of these here */
    int flags = (p->debug == 1 ? LIGHT_DEBUG : p->debug == 2 && water ? LIGHT_WATER_FOUND : 0) | (p->all ? LIGHT_ALL : 0) |
                (figures ? LIGHT_CHARACTERS : 0) | sceneHdrFlag();
    /* Follow the field being drawn. The same window in Lacan's memory
     * stays golden across the whole room. */
    if (lampShadows && p->fixtureGain > 0) {
        if (p->fixtureRoom == 98) flags |= LIGHT_WINDOW_SHADE;
        if (p->fixtureRoom == 614) flags |= LIGHT_GARDEN_SHADE;
    }
    LightConstants c = {0, n, n < 3 ? n : 3, flags, x * n, y * n, w * n,
                        h * n, w, h, 0, 0, {p->up[0], p->up[1], p->up[2]}, p->screenZ, centerX, centerY, p->focus,
                        (float)block, p->top, p->shade, p->bounce, p->glow};
    c.color = vk.hiColor;
    c.ditherX = vk.scene.ditherX; c.ditherY = vk.scene.ditherY;
    c.fogMost = fog ? p->fogMost : 0; c.fogDensity = p->fogDensity; c.grade = p->grade; c.fogCap = p->fogCap;
    c.vignette = (int32_t)(p->vignette * 4096.0f + 0.5f);
    /* Only the passes the parts in use need (all of them when asked: the
     * checks, the debug colours). The composite reads nothing of a part
     * that is off. */
    int glow = p->all || p->glow > 0, bounce = p->all || p->bounce > 0, shade = p->all || p->shade > 0;
    int surface = shade || p->top > 0;
    /* With particles alone the composite would change nothing: not run. */
    int composite = p->all || surface || glow || bounce || shadows || fog || p->grade > 0 || p->vignette > 0 || shafts ||
                    clouds || dust || glare || (range && p->rangeOn) || surfaces || water || lamps;
    /* Dust is culled per 8x8 group. Translating by a whole number of
     * groups gives the same puff candidates in both views. At 8x keep
     * the original rounding except on the verified RADV devices. */
    VkPipeline pair = !lamps ? vk.scene.lightPair : vk.lampPairOnce ? vk.scene.lightLampDustPair : vk.scene.lightLampPair;
    VkPipeline dustPair = lamps ? vk.scene.lightLampDustPair : vk.scene.lightDustPair;
    VkPipeline clearPair = lamps ? vk.scene.lightLampClearPair : vk.scene.lightClearPair;
    int aligned = (layerX * n) % 8 == 0 && (layerY * n) % 8 == 0;
    if (water) {
        /* The light water throws: one variant for all of these, made as the dust's (and one with lamps). */
        VkPipeline wp = lamps ? vk.scene.lightWaterLampPair : vk.scene.lightWaterPair;
        pair = !dust || aligned ? wp : VK_NULL_HANDLE;
    } else if (dust && n != 8) {
        pair = aligned ? dustPair : VK_NULL_HANDLE;
        /* Removing unused cloud noise and glare rings saves registers.
         * This variant shares the dust shader's single calculation. The
         * ordinary paired shader rounds a few colours differently. */
        if (pair && !clouds && !glare && clearPair) pair = clearPair;
    } else if (n == 8 && vk.env.polaris && pair && !clouds && !glare && clearPair) {
        pair = clearPair;
    }
    int paired = composite && pair &&
        sceneLightPair(ctx, primary, w, h, second, sx, sy, sw, sh, layerX, layerY, n);
    static int perPass = -1; /* XG_GPU_TIMING_PASSES: each pass its own kind (lp<n>) */
    if (perPass < 0) perPass = envFlag("XG_GPU_TIMING_PASSES");
    if (!perPass) {
        /* Overlap passes whose written images are strictly disjoint so independent
         * quarter-grid and full-grid chains share GPU waves with fewer barriers. */
        int needQ = glow || bounce || particles || lamps;
        int needFig = figures && surface;
        int needCast = shadows || lampShadows;
        int needFog = fog || particles || shafts || area || glare || clouds || water || top;
        int qw = (w + 3) / 4, qh = (h + 3) / 4;
#define DISPATCH_LIGHT(p_, gw_, gh_) do { \
    c.pass = (p_); \
    lightPipeline(cmd, c.pass, &bound); \
    vkCmdPushConstants(cmd, vk.scene.lightLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(c), &c); \
    vkCmdDispatch(cmd, (uint32_t)((gw_) + 7) / 8, (uint32_t)((gh_) + 7) / 8, 1); \
} while (0)
        /* Wave 0: prepare -> base, glow, geo, shadowImg */
        DISPATCH_LIGHT(0, w, h);
        lightingPassBarrier(cmd);
        /* The scene before lighting is now immutable in base. Mirror it onto
         * each copy using that copy's surface coverage. No full-size scratch. */
        if (p->reflections != 0 && vk.scene.lightOnly[LIGHT_REFLECTIONS]) {
            LightConstants r = c;
            r.pass = LIGHT_REFLECTIONS;
            r.top = p->reflections;
            r.shade = p->surfaceTime;
            r.bounce = p->reflectionLevel;
            r.glow = (float)p->reflectionSea;
            lightPipeline(cmd, r.pass, &bound);
            int inset = second >= 0 && sw > 0 && sh > 0;
            for (int i = 0; i <= inset; ++i) {
                if (i) {
                    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, vk.scene.lightLayout, 0, 1,
                                            &ctx->sceneLightSet[second], 0, NULL);
                    r.originX = sx * n; r.originY = sy * n; r.sizeW = sw * n; r.sizeH = sh * n;
                    r.layerX = layerX; r.layerY = layerY;
                }
                vkCmdPushConstants(cmd, vk.scene.lightLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(r), &r);
                vkCmdDispatch(cmd, (uint32_t)(r.sizeW / n + 7) / 8, (uint32_t)(r.sizeH / n + 7) / 8, 1);
            }
            if (inset)
                vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, vk.scene.lightLayout, 0, 1,
                                        &ctx->sceneLightSet[primary], 0, NULL);
            lightingPassBarrier(cmd);
        }
        /* Wave 1: quarter (quarterA/Glow), softNormals X (tempB), shadowMarch (shadowImg) */
        if (needQ || surface || shadows) {
            if (needQ) DISPATCH_LIGHT(1, qw, qh);
            if (surface) DISPATCH_LIGHT(5, w, h);
            if (shadows) DISPATCH_LIGHT(LIGHT_SHADOWS, w, h);
            lightingPassBarrier(cmd);
        }
        /* Wave 2: quarterAcross (quarterB/E/Pool), softNormals Y (tempC) */
        if (needQ || surface) {
            if (needQ) DISPATCH_LIGHT(2, qw, qh);
            if (surface) DISPATCH_LIGHT(6, w, h);
            lightingPassBarrier(cmd);
        }
        /* Wave 3: quarterDown (quarterA/Wide), topAndShade (terms) */
        if (needQ || surface) {
            if (needQ) DISPATCH_LIGHT(3, qw, qh);
            if (surface) DISPATCH_LIGHT(7, w, h);
            lightingPassBarrier(cmd);
        }
        /* Wave 4: sources (tempA), shadeBlur X (tempB) */
        if (bounce || shade) {
            if (bounce) DISPATCH_LIGHT(4, w, h);
            if (shade) DISPATCH_LIGHT(8, w, h);
            lightingPassBarrier(cmd);
        }
        /* Wave 5: quarterSources (quarterE), shadeBlur Y (terms) */
        if (bounce || shade) {
            if (bounce) DISPATCH_LIGHT(10, qw, qh);
            if (shade) DISPATCH_LIGHT(9, w, h);
            lightingPassBarrier(cmd);
        }
        /* Wave 6: gather (quarterPool), glowAcross (tempA), figureLight (terms) */
        if (bounce || glow || needFig) {
            if (bounce) DISPATCH_LIGHT(11, qw, qh);
            if (glow) DISPATCH_LIGHT(12, w, h);
            if (needFig) DISPATCH_LIGHT(24, w, h);
            lightingPassBarrier(cmd);
        }
        /* Wave 7: glowDown (glow) and, when lamps are off, silhouettes (shadowImg) */
        if (glow || (!lamps && shadows)) {
            if (glow) DISPATCH_LIGHT(13, w, h);
            if (!lamps && shadows) DISPATCH_LIGHT(LIGHT_SHADOWS + 1, w, h);
            lightingPassBarrier(cmd);
        }
        if (lamps) {
            int cw = (qw + 3) / 4, ch = (qh + 3) / 4;
            int figs = p->figures < 0 ? 0 : p->figures > SCENE_FIGURES ? SCENE_FIGURES : p->figures;
            int picks = figs + (p->fixtureGain > 0 && p->lampHeight > 0 && !roomFixtures(p->fixtureRoom));
            for (int s = 0; s < 7; s++) {
                if (s == 3 && !lampHalos) continue;
                if (s >= 4 && !lampShadows) continue;
                if (s == 5 && !picks) continue;
                if (s == 6 && (p->lampPool <= 0 || p->debug == 1)) continue;
                c.pass = LIGHT_LAMPS + s;
                if (bound != vk.scene.lamp[s]) {
                    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, vk.scene.lamp[s]);
                    bound = vk.scene.lamp[s];
                }
                vkCmdPushConstants(cmd, vk.scene.lightLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(c), &c);
                if (s == 4) vkCmdDispatch(cmd, (uint32_t)(cw + 7) / 8, (uint32_t)(ch + 7) / 8, 1);
                else if (s == 5) vkCmdDispatch(cmd, (uint32_t)picks, 1, 1);
                else vkCmdDispatch(cmd, (uint32_t)(qw + 7) / 8, (uint32_t)(qh + 7) / 8, 1);
                lightingPassBarrier(cmd);
            }
            if (shadows) {
                DISPATCH_LIGHT(LIGHT_SHADOWS + 1, w, h);
                lightingPassBarrier(cmd);
            }
        }
        if (lampShadows) {
            c.pass = LIGHT_LAMPS + 7;
            if (bound != vk.scene.lamp[7]) {
                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, vk.scene.lamp[7]);
                bound = vk.scene.lamp[7];
            }
            vkCmdPushConstants(cmd, vk.scene.lightLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(c), &c);
            vkCmdDispatch(cmd, (uint32_t)(w + 7) / 8, (uint32_t)(h + 7) / 8, 1);
            lightingPassBarrier(cmd);
        }
        if (needCast) {
            DISPATCH_LIGHT(LIGHT_SHADOWS + 2, w, h);
            lightingPassBarrier(cmd);
            DISPATCH_LIGHT(LIGHT_SHADOWS + 3, w, h);
            lightingPassBarrier(cmd);
        }
        if (needFog) {
            c.pass = LIGHT_FOG;
            recordFog(cmd, ctx, c, &bound, placeMeasure);
            lightingPassBarrier(cmd);
        }
        if (composite && shafts) {
            DISPATCH_LIGHT(LIGHT_SHAFTS, qw, qh);
            lightingPassBarrier(cmd);
            DISPATCH_LIGHT(LIGHT_SHAFTS + 1, qw, qh);
            lightingPassBarrier(cmd);
        }
        if (composite && water) {
            gtStop(cmd, q);
            q = gtStart(cmd, GT_WATER);
            DISPATCH_LIGHT(LIGHT_WATER, w, h);
            lightingPassBarrier(cmd);
            DISPATCH_LIGHT(LIGHT_WATER + 1, w, h);
            lightingPassBarrier(cmd);
        }
        if (composite) {
            c.pass = LIGHT_COMPOSITE;
            gtStop(cmd, q);
            q = gtStart(cmd, GT_COMPOSITE);
            if (paired) {
                bindScenePair(cmd, ctx, pair, c, sx, sy, sw, sh, layerX, layerY);
            } else {
                compositePipeline(cmd, water, lamps, &bound);
                vkCmdPushConstants(cmd, vk.scene.lightLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(c), &c);
            }
            vkCmdDispatch(cmd, (uint32_t)(w * n + 7) / 8, (uint32_t)(h * n + 7) / 8, 1);
            lightingPassBarrier(cmd);
            if (paired) {
                bound = pair;
                vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, vk.scene.lightLayout, 0, 1, &ctx->sceneLightSet[primary], 0, NULL);
            }
        }
#undef DISPATCH_LIGHT
    } else for (int pass = 0; pass <= LIGHT_COMPOSITE; pass++) {
        int needed = pass == 0 || (pass == LIGHT_COMPOSITE && composite) ||
                     (pass >= 1 && pass <= 3 && (glow || bounce || particles || lamps)) || /* the surroundings (the particles' light and lamps too), the glow's wide spreads */
                     ((pass == 4 || pass == 10 || pass == 11) && bounce) ||
                     (pass >= 5 && pass <= 7 && surface) ||                   /* normals, top light, shade */
                     ((pass == 8 || pass == 9) && shade) ||
                     ((pass == 12 || pass == 13) && glow) ||
                     ((pass == LIGHT_SHADOWS || pass == LIGHT_SHADOWS + 1) && shadows) || /* sun shadows: march, silhouettes */
                     ((pass == LIGHT_SHADOWS + 2 || pass == LIGHT_SHADOWS + 3) && (shadows || lampShadows)) || /* castBlur */
                     (pass == LIGHT_FOG && (fog || particles || shafts || area || glare || clouds || water || top)); /* the fog's colour; the room's brightness and colour; the glare's openness; the light kept */
        /* The sprites in the light (xg-rgcf.5.19): after the shade is
         * smoothed (9), each sprite pixel's part, on the PS1's grid. */
        if (pass == 10 && figures && surface) {
            int pq = perPass ? (gtStop(cmd, q), gtStart(cmd, GT_LP0 + 24)) : -1;
            c.pass = 24;
            lightPipeline(cmd, c.pass, &bound);
            vkCmdPushConstants(cmd, vk.scene.lightLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(c), &c);
            vkCmdDispatch(cmd, (uint32_t)(w + 7) / 8, (uint32_t)(h + 7) / 8, 1);
            lightingPassBarrier(cmd);
            if (perPass) { gtStop(cmd, pq); q = gtStart(cmd, GT_LIGHT); }
        }
        /* The lamps' finder, halo, cell summary, lamp pick and ground pool
         * (light_lamps.comp, passes 40-46), after bounce (11) and glow (13) are
         * done with quarterB/E/Glow/Wide and before silhouettes (15) reads the
         * picked lamps and light shafts (22-23) reuse quarterB/E. */
        if (pass == LIGHT_SHADOWS && lamps) {
            int qw = (w + 3) / 4, qh = (h + 3) / 4;
            int cw = (qw + 3) / 4, ch = (qh + 3) / 4;
            int figs = p->figures < 0 ? 0 : p->figures > SCENE_FIGURES ? SCENE_FIGURES : p->figures;
            /* One more group picks lights for the whole room, even when a
             * shot has no registered ground points. Placed lights take priority. */
            int picks = figs + (p->fixtureGain > 0 && p->lampHeight > 0 && !roomFixtures(p->fixtureRoom));
            for (int s = 0; s < 7; s++) {
                if (s == 3 && !lampHalos) continue;
                if (s >= 4 && !lampShadows) continue;
                if (s == 5 && !picks) continue;
                if (s == 6 && (p->lampPool <= 0 || p->debug == 1)) continue;
                if (perPass) { gtStop(cmd, q); q = gtStart(cmd, GT_LP_LAMP0 + s); }
                c.pass = LIGHT_LAMPS + s;
                if (bound != vk.scene.lamp[s]) {
                    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, vk.scene.lamp[s]);
                    bound = vk.scene.lamp[s];
                }
                vkCmdPushConstants(cmd, vk.scene.lightLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(c), &c);
                if (s == 4) vkCmdDispatch(cmd, (uint32_t)(cw + 7) / 8, (uint32_t)(ch + 7) / 8, 1);
                else if (s == 5) vkCmdDispatch(cmd, (uint32_t)picks, 1, 1);
                else vkCmdDispatch(cmd, (uint32_t)(qw + 7) / 8, (uint32_t)(qh + 7) / 8, 1);
                lightingPassBarrier(cmd);
            }
            if (perPass) { gtStop(cmd, q); q = gtStart(cmd, GT_LIGHT); }
        }
        /* Each character's lamp shadow and the ground pool cut by it (pass 47),
         * after shadowMarch/silhouettes (14-15) wrote shadowImg.r and before
         * castBlur (16-17) smooths both channels into terms.a. */
        if (pass == LIGHT_SHADOWS + 2 && lampShadows) {
            if (perPass) { gtStop(cmd, q); q = gtStart(cmd, GT_LP_LAMP0 + 7); }
            c.pass = LIGHT_LAMPS + 7;
            if (bound != vk.scene.lamp[7]) {
                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, vk.scene.lamp[7]);
                bound = vk.scene.lamp[7];
            }
            vkCmdPushConstants(cmd, vk.scene.lightLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(c), &c);
            vkCmdDispatch(cmd, (uint32_t)(w + 7) / 8, (uint32_t)(h + 7) / 8, 1);
            lightingPassBarrier(cmd);
            if (perPass) { gtStop(cmd, q); q = gtStart(cmd, GT_LIGHT); }
        }
        if (!needed) continue;
        /* Light shafts (xg-rgcf.5.16), on the quarter grid before the
         * composite: their sources, then the gather toward the sun. */
        for (int s = LIGHT_SHAFTS; pass == LIGHT_COMPOSITE && shafts && s <= LIGHT_SHAFTS + 1; s++) {
            if (perPass) { gtStop(cmd, q); q = gtStart(cmd, GT_LP0 + s); }
            c.pass = s;
            lightPipeline(cmd, c.pass, &bound);
            vkCmdPushConstants(cmd, vk.scene.lightLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(c), &c);
            vkCmdDispatch(cmd, (uint32_t)((w + 3) / 4 + 7) / 8, (uint32_t)((h + 3) / 4 + 7) / 8, 1);
            lightingPassBarrier(cmd);
        }
        /* The light water throws (xg-rgcf.5.39), on the PS1's grid before the
         * composite: where water is, then what its light reaches. */
        if (pass == LIGHT_COMPOSITE && water) {
            gtStop(cmd, q);
            q = gtStart(cmd, GT_WATER); /* ("water"; the composite's timer below ends it) */
            for (int s = LIGHT_WATER; s <= LIGHT_WATER + 1; s++) {
                c.pass = s;
                lightPipeline(cmd, c.pass, &bound);
                vkCmdPushConstants(cmd, vk.scene.lightLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(c), &c);
                vkCmdDispatch(cmd, (uint32_t)(w + 7) / 8, (uint32_t)(h + 7) / 8, 1);
                lightingPassBarrier(cmd);
            }
        }
        c.pass = pass;
        if (pass == LIGHT_COMPOSITE) { /* XG_GPU_TIMING: the composite on its own ("composite") */
            gtStop(cmd, q);
            q = gtStart(cmd, GT_COMPOSITE);
        } else if (perPass) {
            gtStop(cmd, q);
            q = gtStart(cmd, GT_LP0 + pass);
        }
        if (pass == LIGHT_FOG) {
            recordFog(cmd, ctx, c, &bound, placeMeasure);
            lightingPassBarrier(cmd);
            continue;
        }
        if (paired && pass == LIGHT_COMPOSITE) {
            bindScenePair(cmd, ctx, pair, c, sx, sy, sw, sh, layerX, layerY);
        } else {
            if (pass == LIGHT_COMPOSITE) compositePipeline(cmd, water, lamps, &bound);
            else lightPipeline(cmd, c.pass, &bound);
            vkCmdPushConstants(cmd, vk.scene.lightLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(c), &c);
        }
        /* The PS1's grid, a quarter of it (the surroundings' brightness and
         * the glow's wide spreads, 1-3; the bounce, 10 and 11), and the
         * copy's own for the composite. */
        int quarter = (pass >= 1 && pass <= 3) || pass == 10 || pass == 11;
        /* (the shadows' passes, 14-17, run on the PS1's grid) */
        int gw = pass == LIGHT_COMPOSITE ? w * n : quarter ? (w + 3) / 4 : w;
        int gh = pass == LIGHT_COMPOSITE ? h * n : quarter ? (h + 3) / 4 : h;
        vkCmdDispatch(cmd, (uint32_t)(gw + 7) / 8, (uint32_t)(gh + 7) / 8, 1);
        lightingPassBarrier(cmd);
        /* The scene before lighting is now immutable in base. Mirror it onto
         * each copy using that copy's surface coverage. No full-size scratch. */
        if (pass == 0 && p->reflections != 0 && vk.scene.lightOnly[LIGHT_REFLECTIONS]) {
            LightConstants r = c;
            r.pass = LIGHT_REFLECTIONS;
            r.top = p->reflections;
            r.shade = p->surfaceTime;
            r.bounce = p->reflectionLevel;
            r.glow = (float)p->reflectionSea;
            lightPipeline(cmd, r.pass, &bound);
            int inset = second >= 0 && sw > 0 && sh > 0;
            for (int i = 0; i <= inset; ++i) {
                if (i) {
                    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, vk.scene.lightLayout, 0, 1,
                                            &ctx->sceneLightSet[second], 0, NULL);
                    r.originX = sx * n; r.originY = sy * n; r.sizeW = sw * n; r.sizeH = sh * n;
                    r.layerX = layerX; r.layerY = layerY;
                }
                vkCmdPushConstants(cmd, vk.scene.lightLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(r), &r);
                vkCmdDispatch(cmd, (uint32_t)(r.sizeW / n + 7) / 8, (uint32_t)(r.sizeH / n + 7) / 8, 1);
            }
            if (inset)
                vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, vk.scene.lightLayout, 0, 1,
                                        &ctx->sceneLightSet[primary], 0, NULL);
            lightingPassBarrier(cmd);
        }
        if (paired && pass == LIGHT_COMPOSITE) {
            bound = pair;
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, vk.scene.lightLayout, 0, 1, &ctx->sceneLightSet[primary], 0, NULL);
        }
    }
    if (range && composite && p->rangeMeasure) {
        /* 'Keep contrast': the ends of the picture as shown, for the host to read when this context comes round.
         * Its bins are counted by 8 x 8 groups at once, each writing its own into this frame's span buffer, then
         * added up by the one group that finds the ends (as the fog's colour, recordFog; light.comp pass 26: the
         * same ends to the bit, xg-0jhe). A full buffer leaves the one group to count the whole grid, as before;
         * XG_LIGHT_RANGE_GROUPS=0: always. */
        enum { groups = 8, bytes = groups * groups * LIGHT_RANGE_GROUP_VEC4S * 16 };
        static int grouped = -1;
        if (grouped < 0) grouped = envFlagOr("XG_LIGHT_RANGE_GROUPS", 1);
        LightConstants r = c;
        r.pass = LIGHT_RANGE;
        r.layerX = r.layerY = 0;
        lightPipeline(cmd, LIGHT_RANGE, &bound);
        size_t at = (ctx->spanUsed + 15) & ~(size_t)15;
        if (grouped && at > 0 && at + bytes <= SPAN_BYTES) {
            ctx->spanUsed = at + bytes;
            r.layerX = (int32_t)(at / 16);
            r.layerY = 1;
            vkCmdPushConstants(cmd, vk.scene.lightLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(r), &r);
            vkCmdDispatch(cmd, groups, groups, 1);
            lightingPassBarrier(cmd);
            r.layerY = 0;
        }
        vkCmdPushConstants(cmd, vk.scene.lightLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(r), &r);
        vkCmdDispatch(cmd, 1, 1, 1);
        VkMemoryBarrier2 mb = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
                               .srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                               .srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                               .dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT,
                               .dstAccessMask = VK_ACCESS_2_HOST_READ_BIT};
        VkDependencyInfo di = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .memoryBarrierCount = 1, .pMemoryBarriers = &mb};
        vkCmdPipelineBarrier2(cmd, &di);
        ctx->rangePending = 1;
        ctx->rangeAt = ((size_t)block + 8 + SCENE_FIGURES + 1 + 2 * SCENE_DUST + 1) * 16;
        ctx->rangeUsed[0] = p->rangeMiddle; ctx->rangeUsed[1] = p->rangeOn ? p->rangeDark : 0;
        ctx->rangeUsed[2] = p->rangeBright; ctx->rangeUsed[3] = p->rangeTarget;
        ctx->rangeGen = p->rangeGen;
        ctx->rangeSeq = p->rangeSeq;
    }
    if (!paired && second >= 0 && sw > 0 && sh > 0 && composite) {
        compositePipeline(cmd, water, lamps, &bound);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, vk.scene.lightLayout, 0, 1, &ctx->sceneLightSet[second], 0, NULL);
        c.pass = LIGHT_COMPOSITE;
        c.originX = sx * n; c.originY = sy * n; c.sizeW = sw * n; c.sizeH = sh * n;
        c.layerX = layerX; c.layerY = layerY;
        vkCmdPushConstants(cmd, vk.scene.lightLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(c), &c);
        vkCmdDispatch(cmd, (uint32_t)(sw * n + 7) / 8, (uint32_t)(sh * n + 7) / 8, 1);
    }
    rasterBarrier(cmd);
    gtStop(cmd, q);
    vk.needBarrier = 1;
    return particles ? block : -1;
}

/* The ambient particles (light.comp passes 20 and 21), after the blur: their
 * records and the tiles' masks into `block` (sceneLightRecord's), then each
 * of the frame's pixels gets those that cover it, on `primary` and `second`
 * as the composite (xg-rgcf.5.10). */
void sceneParticlesRecord(VkCommandBuffer cmd, FrameCtx* ctx, int primary, int x, int y, int w, int h, int second,
                                 int sx, int sy, int sw, int sh, int layerX, int layerY, int n, const LightParams* p,
                                 float centerX, float centerY, int32_t block, int brightness) {
    if (block < 0 || p->particles <= 0) return;
    rasterBarrier(cmd);
    vk.needBarrier = 0;
    int q = gtStart(cmd, GT_PLACE); /* placing them ("place"), then each pixel's ("particles") */
    VkPipeline bound = VK_NULL_HANDLE;
    int place = p->placeKind > 0 && vk.scene.particlePlace && vk.scene.particleDrawPlace;
    int placeMeasure = place && p->placeMeasure && vk.scene.lightFogPlace && vk.scene.lightFogPartialPlace;
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, vk.scene.lightLayout, 0, 1, &ctx->sceneLightSet[primary], 0, NULL);
    LightConstants c = {20, n, n < 3 ? n : 3, sceneHdrFlag(), x * n, y * n, w * n, h * n, w, h, 0, 0,
                        {p->up[0], p->up[1], p->up[2]}, p->screenZ, centerX, centerY, p->focus, (float)block,
                        p->top, p->shade, p->bounce, p->glow};
    c.color = vk.hiColor;
    c.ditherX = vk.scene.ditherX; c.ditherY = vk.scene.ditherY;
    if (brightness) {
        /* A block of this frame's own (sceneParticlesDraw): the room's
         * brightness again (the fog's pass), from the lighting's layers. */
        recordFog(cmd, ctx, c, &bound, placeMeasure);
        rasterBarrier(cmd);
    }
    if (place) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, vk.scene.particlePlace);
        bound = vk.scene.particlePlace;
    } else {
        lightPipeline(cmd, 20, &bound);
    }
    vkCmdPushConstants(cmd, vk.scene.lightLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(c), &c);
    vkCmdDispatch(cmd, PARTICLES_MAX / 64, 1, 1); /* one invocation a particle */
    rasterBarrier(cmd);
    gtStop(cmd, q);
    q = gtStart(cmd, GT_PARTICLES);
    /* The paired shader checks both depth and the rounded sample position. */
    VkPipeline pair = place ? vk.scene.particlePairPlace : vk.scene.particlePair;
    int paired = pair &&
        sceneLightPair(ctx, primary, w, h, second, sx, sy, sw, sh, layerX, layerY, n);
    if (paired) {
        bindScenePair(cmd, ctx, pair, c, sx, sy, sw, sh, layerX, layerY);
    } else {
        c.pass = 21;
        if (place) {
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, vk.scene.particleDrawPlace);
            bound = vk.scene.particleDrawPlace;
        } else {
            lightPipeline(cmd, 21, &bound);
        }
        vkCmdPushConstants(cmd, vk.scene.lightLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(c), &c);
    }
    vkCmdDispatch(cmd, (uint32_t)(w * n + 7) / 8, (uint32_t)(h * n + 7) / 8, 1);
    if (!paired && second >= 0 && sw > 0 && sh > 0) {
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, vk.scene.lightLayout, 0, 1, &ctx->sceneLightSet[second], 0, NULL);
        c.originX = sx * n; c.originY = sy * n; c.sizeW = sw * n; c.sizeH = sh * n;
        c.layerX = layerX; c.layerY = layerY;
        vkCmdPushConstants(cmd, vk.scene.lightLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(c), &c);
        vkCmdDispatch(cmd, (uint32_t)(sw * n + 7) / 8, (uint32_t)(sh * n + 7) / 8, 1);
    }
    rasterBarrier(cmd);
    gtStop(cmd, q);
    vk.needBarrier = 1;
}

/* The frame context sceneLight recorded the particles' block into. When a
 * submission comes between (Battling's scenes did, before they went without), the particles take a block
 * of the new frame's own, and its sets are written for it. */
static FrameCtx* sceneParticleFrame;

/* The lighting for a frame of the copy (sceneBlur's arguments): the block
 * the particles take after the blur (sceneParticlesDraw), or -1. */
int32_t sceneLight(int primary, int x, int y, int w, int h, int second, int sx, int sy, int sw, int sh,
                          int layerX, int layerY, int n, const LightParams* p, float centerX, float centerY) {
    if (w <= 0 || h <= 0 || n <= 0) return -1;
    if (!sceneLightImages(w, h)) return -1;
    if (vk.hiN != n) return -1;
    cpuResolveFlush();
    endBatch();
    /* Room for the shadows' and particles' block in this frame's span buffer. */
    if (lightNeedsBlock(p) && frame()->spanUsed + lightBlockBytes(p) > SPAN_BYTES && !vk.presentAcquired)
        submitFrame(NULL, NULL);
    VkCommandBuffer cmd = recording();
    FrameCtx* ctx = frame();
    sceneLightSets(ctx, primary);
    if (second >= 0) sceneLightSets(ctx, second);
    sceneParticleFrame = ctx;
    return sceneLightRecord(cmd, ctx, primary, x, y, w, h, second, sx, sy, sw, sh, layerX, layerY, n, p, centerX, centerY);
}

/* The particles after the blur, in the frame sceneLight recorded into (the
 * same span buffer: no submission between). */
static void sceneParticlesDraw(int primary, int x, int y, int w, int h, int second, int sx, int sy, int sw, int sh,
                           int layerX, int layerY, int n, const LightParams* p, float centerX, float centerY, int32_t block) {
    if (block < 0 || w <= 0 || h <= 0 || n <= 0 || vk.hiN != n) return;
    cpuResolveFlush();
    endBatch();
    FrameCtx* ctx = frame();
    int moved = ctx != sceneParticleFrame;
    if (moved) {
        /* Another frame since the lighting: a block in this one, the
         * lighting's layers (images) still hold what it made. */
        if (ctx->spanUsed + lightBlockBytes(p) > SPAN_BYTES) return;
        block = lightBlock(ctx, p, 0, 0);
        if (block < 0) return;
    }
    sceneLightSets(ctx, primary);
    if (second >= 0) sceneLightSets(ctx, second);
    sceneParticlesRecord(recording(), ctx, primary, x, y, w, h, second, sx, sy, sw, sh, layerX, layerY, n, p, centerX,
                         centerY, block, moved);
}

/* Film (light.comp, pass 27) applies matte, grain and True blacks after
 * lighting, blur and particles. The tap count holds the True blacks level.
 * Each target has its own sprite marks in depth, even without lighting. The
 * second target's pixels sit at `layer` in the primary's frame (as the
 * composite's), so the grain's pattern falls on the same places of both. */
void sceneFilmRecord(VkCommandBuffer cmd, FrameCtx* ctx, int primary, int x, int y, int w, int h, int second,
                            int sx, int sy, int sw, int sh, int layerX, int layerY, int n, const LightParams* p) {
    if (!sceneFilmOn(p)) return;
    rasterBarrier(cmd);
    vk.needBarrier = 0;
    int q = gtStart(cmd, GT_FILM);
    LightConstants c = {LIGHT_FILM, n, p->trueBlacks, 0, x * n, y * n, w * n, h * n, w, h, 0, 0, {0, 0, 0}, 0, 0, 0, 0, -1.0f,
                        p->matte, p->grain, p->matteCharacters, p->grainCharacters};
    c.color = vk.hiColor;
    c.ditherX = vk.scene.ditherX; c.ditherY = vk.scene.ditherY;
    /* With matte on, snapshot each target in its own finished depth image.
     * All neighbourhood reads then see the same picture. Without matte,
     * grain and True blacks share a single dispatch per target. */
    int paired = vk.scene.filmPair &&
                 sceneLightPair(ctx, primary, w, h, second, sx, sy, sw, sh, layerX, layerY, n);
    if (paired) {
        for (int snapshot = p->matte > 0 || p->matteCharacters > 0; snapshot >= 0; --snapshot) {
            c.flags = snapshot | ((p->trueBlacks & 3) << 1);
            bindScenePair(cmd, ctx, vk.scene.filmPair, c, sx, sy, sw, sh, layerX, layerY);
            vkCmdDispatch(cmd, (uint32_t)(w * n + 7) / 8, (uint32_t)(h * n + 7) / 8, 1);
            if (snapshot) lightingPassBarrier(cmd);
        }
    } else {
        VkPipeline bound = VK_NULL_HANDLE;
        lightPipeline(cmd, LIGHT_FILM, &bound);
        int targets = second >= 0 && sw > 0 && sh > 0 ? 2 : 1;
        for (int snapshot = p->matte > 0 || p->matteCharacters > 0; snapshot >= 0; --snapshot) {
            c.flags = snapshot;
            for (int i = 0; i < targets; ++i) {
                int target = i ? second : primary;
                vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, vk.scene.lightLayout, 0, 1,
                                        &ctx->sceneLightSet[target], 0, NULL);
                c.originX = (i ? sx : x) * n; c.originY = (i ? sy : y) * n;
                c.sizeW = (i ? sw : w) * n; c.sizeH = (i ? sh : h) * n;
                c.layerX = i ? layerX : 0; c.layerY = i ? layerY : 0;
                vkCmdPushConstants(cmd, vk.scene.lightLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(c), &c);
                vkCmdDispatch(cmd, (uint32_t)(c.sizeW + 7) / 8, (uint32_t)(c.sizeH + 7) / 8, 1);
            }
            if (snapshot) lightingPassBarrier(cmd);
        }
    }
    rasterBarrier(cmd);
    gtStop(cmd, q);
    vk.needBarrier = 1;
}

/* The film for a frame of the copy (sceneBlur's arguments). */
void sceneFilm(int primary, int x, int y, int w, int h, int second, int sx, int sy, int sw, int sh,
                      int layerX, int layerY, int n, const LightParams* p) {
    if (!sceneFilmOn(p) || w <= 0 || h <= 0 || n <= 0 || vk.hiN != n) return;
    if (!sceneLightImages(w, h)) return; /* (its set holds the lighting's layers too) */
    cpuResolveFlush();
    endBatch();
    FrameCtx* ctx = frame();
    sceneLightSets(ctx, primary);
    if (second >= 0) sceneLightSets(ctx, second);
    sceneFilmRecord(recording(), ctx, primary, x, y, w, h, second, sx, sy, sw, sh, layerX, layerY, n, p);
}

/* The copy of VRAM's depth round (cx, cy), PS1 pixels from its frame's
 * corner, into this context's focusRead (focusHarvest). */
static void sceneFocusRead(float cx, float cy, int frameW, int frameH) {
    int n = vk.hiN, side = FOCUS_SPAN * n;
    int x = ((int)cx - FOCUS_SPAN / 2) * n, y = ((int)cy - FOCUS_SPAN / 2) * n;
    if (n <= 0 || x < 0 || y < 0 || x + side > frameW * n || y + side > frameH * n) return;
    VkCommandBuffer cmd = recording();
    FrameCtx* f = frame();
    size_t bytes = (size_t)side * side * 4;
    if (bytes > f->focusBytes) {
        /* This context's earlier work is done: recording() waited for it. */
        destroyHostBuffer(&f->focusRead);
        if (!tryHostBufferMemory(&f->focusRead, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, 1, 0)) {
            f->focusBytes = 0;
            return;
        }
        f->focusBytes = bytes;
    }
    rasterBarrier(cmd); /* the scene's batches wrote the depth */
    VkBufferImageCopy c = {0};
    c.imageSubresource = colorLayers;
    c.imageOffset.x = x;
    c.imageOffset.y = y;
    c.imageExtent.width = (uint32_t)side;
    c.imageExtent.height = (uint32_t)side;
    c.imageExtent.depth = 1;
    vkCmdCopyImageToBuffer(cmd, vk.scene.depth[SCENE_NARROW], VK_IMAGE_LAYOUT_GENERAL, f->focusRead.buffer, 1, &c);
    hostReadBarrier(cmd);
    vk.needBarrier = 1;
    f->focusPending = 1;
    f->focusN = n;
}

void gvkSceneEnd(const SceneParams* p) {
    if (!vk.scene.active) return;
    endBatch(); /* the scene's batches, with their depth */
    scenePlanesFlush(recording());
    int blur = p != NULL && (p->dof.radius > 0 || p->dof.debug || p->dof.tilt > 0), light = p != NULL && p->light.on;
    int film = p != NULL && sceneFilmOn(&p->light);
    int effects = vk.hiN != 0 && (blur || light || film);
    hiTwinSceneEnd(effects);
    vk.scene.active = 0;
    if (!effects) return;
    VRect a = vk.scene.rect[SCENE_NARROW];
    int aw = a.x1 - a.x0 + 1, ah = a.y1 - a.y0 + 1;
    if (blur && p->measureFocus) sceneFocusRead(p->centreX, p->centreY, aw, ah);
    if (vk.scene.targets == 2 && vk.hiWide != VK_NULL_HANDLE) {
        /* Inside what the copy holds: the wide target's copy is only as wide
         * as the columns used so far. */
        VRect r = vk.scene.rect[SCENE_WIDE];
        int w = r.x1 - r.x0 + 1, h = r.y1 - r.y0 + 1;
        if (r.x0 + w > vk.hiWideW) w = vk.hiWideW - r.x0;
        if (r.y0 + h > vk.hiWideH) h = vk.hiWideH - r.y0;
        if (w > 0 && h > 0) {
            /* The lighting first: the lens sees the lit scene. The
             * particles last: they take their own blur. */
            int32_t block = -1;
            float cx = p->light.centerX + (float)vk.scene.insetX, cy = p->light.centerY + (float)vk.scene.insetY;
            if (light)
                block = sceneLight(SCENE_WIDE, r.x0, r.y0, w, h, SCENE_NARROW, a.x0, a.y0, aw, ah, vk.scene.insetX, vk.scene.insetY,
                                   vk.hiN, &p->light, cx, cy);
            if (blur)
                sceneBlur(SCENE_WIDE, r.x0, r.y0, w, h, SCENE_NARROW, a.x0, a.y0, aw, ah, vk.scene.insetX, vk.scene.insetY, vk.hiN, &p->dof);
            sceneParticlesDraw(SCENE_WIDE, r.x0, r.y0, w, h, SCENE_NARROW, a.x0, a.y0, aw, ah, vk.scene.insetX, vk.scene.insetY, vk.hiN,
                           &p->light, cx, cy, block);
            if (film)
                sceneFilm(SCENE_WIDE, r.x0, r.y0, w, h, SCENE_NARROW, a.x0, a.y0, aw, ah, vk.scene.insetX, vk.scene.insetY, vk.hiN,
                          &p->light);
            return;
        }
    }
    int32_t block = -1;
    if (light)
        block = sceneLight(SCENE_NARROW, a.x0, a.y0, aw, ah, -1, 0, 0, 0, 0, 0, 0, vk.hiN, &p->light, p->light.centerX,
                           p->light.centerY);
    if (blur) sceneBlur(SCENE_NARROW, a.x0, a.y0, aw, ah, -1, 0, 0, 0, 0, 0, 0, vk.hiN, &p->dof);
    sceneParticlesDraw(SCENE_NARROW, a.x0, a.y0, aw, ah, -1, 0, 0, 0, 0, 0, 0, vk.hiN, &p->light, p->light.centerX, p->light.centerY,
                   block);
    if (film) sceneFilm(SCENE_NARROW, a.x0, a.y0, aw, ah, -1, 0, 0, 0, 0, 0, 0, vk.hiN, &p->light);
}

/* One image's frame (w x h PS1 pixels at (x, y), n to a pixel) scaled by m:
 * the part that stays in it into `scratch`, and from there over the frame
 * (scene_cover.comp; set: the image, then the scratch). */
static void coverPass(VkCommandBuffer cmd, VkPipeline pipeline, VkDescriptorSet set, VkImage image, VkImage scratch,
                      int x, int y, int w, int h, int n, const SceneCoverMap* m) {
    VkImageCopy part = {.srcSubresource = colorLayers, .srcOffset = {x * n + m->x, y * n + m->y, 0},
                        .dstSubresource = colorLayers, .extent = {(uint32_t)m->w, (uint32_t)m->h, 1}};
    CoverConstants c = {x * n, y * n, w * n, h * n, m->left, m->right, m->w, m->h,
                        m->startX - (float)m->x, m->startY - (float)m->y, vk.scene.ditherX, vk.scene.ditherY, m->step, n, vk.hiColor};
    rasterBarrier(cmd);
    vkCmdCopyImage(cmd, image, VK_IMAGE_LAYOUT_GENERAL, scratch, VK_IMAGE_LAYOUT_GENERAL, 1, &part);
    rasterBarrier(cmd);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, vk.scene.dofLayout, 0, 1, &set, 0, NULL);
    vkCmdPushConstants(cmd, vk.scene.dofLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(c), &c);
    vkCmdDispatch(cmd, (uint32_t)(w * n + 7) / 8, (uint32_t)(h * n + 7) / 8, 1);
    rasterBarrier(cmd);
    vk.needBarrier = 1;
}

/* Target t's frame. Its depth image is the scratch: the scene has ended and
 * its effects are done, so nothing reads that depth again (the next scene
 * clears it), and none is left that would not match the scaled picture. */
void sceneCoverRecord(VkCommandBuffer cmd, FrameCtx* ctx, int t, VkImage color, int x, int y, int w, int h, int n,
                      const SceneCoverMap* m) {
    int q = gtStart(cmd, GT_COPY);
    coverPass(cmd, vk.scene.cover, ctx->sceneDofSet[t], color, vk.scene.depth[t], x, y, w, h, n, m);
    gtStop(cmd, q);
}

int gvkSceneCover(const SceneCover* cover) {
    int n = vk.hiN;
    if (n == 0 || vk.scene.targets != 2 || vk.hiWide == VK_NULL_HANDLE || !vk.scene.cover || !vk.scene.coverNative) return 0;
    VRect r = vk.scene.rect[SCENE_WIDE];
    int w = r.x1 - r.x0 + 1, h = r.y1 - r.y0 + 1;
    SceneCoverMap hi, native;
    if (!sceneCoverMap(cover, w, h, n, &hi)) return 1; /* as drawn */
    sceneCoverMap(cover, w, h, 1, &native);
    if (r.x1 >= vk.hiWideW || r.y1 >= vk.hiWideH || hi.w > vk.scene.depthW[SCENE_WIDE] || hi.h > vk.scene.depthH[SCENE_WIDE] ||
        native.w > VRAM_W || native.h > VRAM_H) return 0;
    cpuResolveFlush();
    endBatch();
    VkCommandBuffer cmd = recording();
    hiTwinWrite(r, 1);
    FrameCtx* ctx = frame();
    sceneSets(ctx, SCENE_WIDE);
    sceneCoverRecord(cmd, ctx, SCENE_WIDE, vk.hiWide, r.x0, r.y0, w, h, n, &hi);
    /* The 1x wide target too: a saved state keeps that one, and the copy is made from it again. */
    int q = gtStart(cmd, GT_COPY);
    coverPass(cmd, vk.scene.coverNative, vk.scene.coverSet, vk.wide, vk.scratch, r.x0, r.y0, w, h, 1, &native);
    gtStop(cmd, q);
    return 1;
}
