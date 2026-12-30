/*
 * The Vulkan device behind the GPU layer.
 *
 * VRAM is one 1024x512 R16_UINT storage image in GENERAL layout. Draws render
 * with no attachments: the fragment shader reads and writes VRAM itself, so
 * every PS1 pixel operation (CLUT lookups, blending in 5-bit, mask bits) is
 * exact. With VK_EXT_fragment_shader_interlock those read-modify-writes run in
 * primitive order per pixel; without it gp0.c ends a batch whenever a
 * primitive overlaps one already in it. The optional ordered fallback
 * instead collects bounded per-pixel operations and resolves them in compute,
 * preserving the existing rasterizer and integer pixel arithmetic. On a
 * tile-based GPU with VK_EXT_shader_tile_image the native draws of that
 * fallback take one render pass per batch instead (drawTile): VRAM is the
 * pass's colour attachment and each fragment reads its own pixel from tile
 * memory, which the extension orders by primitive.
 *
 * Commands are recorded into one of two frame contexts and handed to the
 * queue at vertical blank (with the present pass), at a readback, or when a
 * context's buffers are full. Every transfer or batch boundary is followed by
 * a full memory barrier before VRAM is touched again; at native resolution
 * these are cheap and they keep the ordering exactly the game's.
 *
 * The Vulkan loader comes from SDL (SDL_Vulkan_GetVkGetInstanceProcAddr), so
 * the executable does not link libvulkan.
 *
 * The presentation (vk_present.c), the scene's effects (vk_scene.c) and
 * smooth motion's replay (vk_interpolation.c) are files of their own; what
 * the four share is vk_internal.h.
 */

#include "vk_internal.h"
#include "vk_image_job.h"
#include "vk_dxt.h"
#include "shaders/prompt.glsl"
#include "driverfilter.h"
#include "devicefault.h"
#include "spv_pack.h"
#include "system/env.h"
#ifdef __ANDROID__
/* The app's Preparing screen (system/android.c), weak: the GPU tests built for a phone run without the app. */
void androidPreparing(int on) __attribute__((weak));
#endif

static void endNativeBatch(void);
static void hiWideGrow(int rows);
static void hiWideArea(int columns, int rows);
static int lampPairDefault(void);
static int lightPairOff(void);

#include "draw.vert.spv.h"
#define drawVertSpv xgSpv_draw_vert
#include "draw.frag.spv.h"
#define drawFragSpv xgSpv_draw_frag
#include "draw_interlock.frag.spv.h"
#define drawInterlockFragSpv xgSpv_draw_interlock_frag
#include "draw_wide.vert.spv.h"
#define drawWideVertSpv xgSpv_draw_wide_vert
#include "draw_wide.frag.spv.h"
#define drawWideFragSpv xgSpv_draw_wide_frag
#include "draw_wide_interlock.frag.spv.h"
#define drawWideInterlockFragSpv xgSpv_draw_wide_interlock_frag
#include "present.vert.spv.h"
#define presentVertSpv xgSpv_present_vert
#include "hires.vert.spv.h"
#define hiresVertSpv xgSpv_hires_vert
#include "hires_wide.vert.spv.h"
#define hiresWideVertSpv xgSpv_hires_wide_vert
#include "hires.frag.spv.h"
#define hiresFragSpv xgSpv_hires_frag
#include "hires_interlock.frag.spv.h"
#define hiresInterlockFragSpv xgSpv_hires_interlock_frag
#include "hires_wide.frag.spv.h"
#define hiresWideFragSpv xgSpv_hires_wide_frag
#include "hires_shared_interlock.frag.spv.h"
#include "hires_shared_depth_interlock.frag.spv.h"
#include "hires_shared_msaa.frag.spv.h"
#include "hires_shared_depth_msaa.frag.spv.h"
#include "hires_depth_interlock.frag.spv.h"
#include "hires_wide_depth_interlock.frag.spv.h"
#include "hires_wide_interlock.frag.spv.h"
#define hiresWideInterlockFragSpv xgSpv_hires_wide_interlock_frag
#include "hires_coarse.vert.spv.h"
#define hiresCoarseVertSpv xgSpv_hires_coarse_vert
#include "hires_wide_coarse.vert.spv.h"
#define hiresWideCoarseVertSpv xgSpv_hires_wide_coarse_vert
#include "hires_coarse.frag.spv.h"
#define hiresCoarseFragSpv xgSpv_hires_coarse_frag
#include "hires_coarse_interlock.frag.spv.h"
#define hiresCoarseInterlockFragSpv xgSpv_hires_coarse_interlock_frag
#include "hires_wide_coarse.frag.spv.h"
#define hiresWideCoarseFragSpv xgSpv_hires_wide_coarse_frag
#include "hires_o0.frag.spv.h"
#define hiresFragO0Spv xgSpv_hires_o0_frag
#include "hires_wide_o0.frag.spv.h"
#define hiresWideFragO0Spv xgSpv_hires_wide_o0_frag
#include "hires_coarse_o0.frag.spv.h"
#define hiresCoarseFragO0Spv xgSpv_hires_coarse_o0_frag
#include "hires_wide_coarse_o0.frag.spv.h"
#define hiresWideCoarseFragO0Spv xgSpv_hires_wide_coarse_o0_frag
#include "hires_wide_coarse_interlock.frag.spv.h"
#define hiresWideCoarseInterlockFragSpv xgSpv_hires_wide_coarse_interlock_frag
#include "capture.frag.spv.h"
#define captureFragSpv xgSpv_capture_frag
#include "pack_mip.comp.spv.h"
#define packMipCompSpv xgSpv_pack_mip_comp
#include "hires_util.frag.spv.h"
#define hiresUtilFragSpv xgSpv_hires_util_frag

#include "draw_ordered.vert.spv.h"
#define draw_ordered_vertSpv xgSpv_draw_ordered_vert
#include "draw_ordered.frag.spv.h"
#define draw_ordered_fragSpv xgSpv_draw_ordered_frag
#include "draw_tile.frag.spv.h"
#define draw_tile_fragSpv xgSpv_draw_tile_frag
#include "draw_wide_tile.frag.spv.h"
#define draw_wide_tile_fragSpv xgSpv_draw_wide_tile_frag
#include "hires_tile.frag.spv.h"
#define hires_tile_fragSpv xgSpv_hires_tile_frag
#include "hires_wide_tile.frag.spv.h"
#define hires_wide_tile_fragSpv xgSpv_hires_wide_tile_frag
#include "hires_tile_depth.frag.spv.h"
#define hires_tile_depth_fragSpv xgSpv_hires_tile_depth_frag
#include "hires_wide_tile_depth.frag.spv.h"
#define hires_wide_tile_depth_fragSpv xgSpv_hires_wide_tile_depth_frag
#include "draw_roaa.frag.spv.h"
#include "draw_wide_roaa.frag.spv.h"
#include "hires_roaa.frag.spv.h"
#include "hires_wide_roaa.frag.spv.h"
#include "hires_roaa_depth.frag.spv.h"
#include "hires_wide_roaa_depth.frag.spv.h"
#include "hires_direct.frag.spv.h"
#define hiresDirectFragSpv xgSpv_hires_direct_frag
#include "hires_wide_direct.frag.spv.h"
#define hiresWideDirectFragSpv xgSpv_hires_wide_direct_frag
#include "direct.comp.spv.h"
#include "draw_direct.frag.spv.h"
#include "draw_wide_direct.frag.spv.h"
#include "direct_native.comp.spv.h"
#include "hires_direct_coarse.frag.spv.h"
#include "hires_direct_coarse_depth.frag.spv.h"
#include "hires_wide_direct_coarse.frag.spv.h"
#include "hires_wide_direct_coarse_depth.frag.spv.h"
#include "direct_coarse.comp.spv.h"
#include "direct_coarse_depth.comp.spv.h"
#define directCompSpv xgSpv_direct_comp
#include "hires_direct_depth.frag.spv.h"
#include "hires_wide_direct_depth.frag.spv.h"
#include "direct_depth.comp.spv.h"
#include "hires_smooth.vert.spv.h"
#include "hires_wide_smooth.vert.spv.h"
#include "hires_depth_smooth.vert.spv.h"
#include "hires_wide_depth_smooth.vert.spv.h"
#include "hires_direct_smooth.frag.spv.h"
#include "hires_wide_direct_smooth.frag.spv.h"
#include "hires_direct_depth_smooth.frag.spv.h"
#include "hires_wide_direct_depth_smooth.frag.spv.h"
#include "direct_smooth.comp.spv.h"
#include "direct_depth_smooth.comp.spv.h"
#include "draw_wide_ordered.vert.spv.h"
#define draw_wide_ordered_vertSpv xgSpv_draw_wide_ordered_vert
#include "draw_wide_ordered.frag.spv.h"
#define draw_wide_ordered_fragSpv xgSpv_draw_wide_ordered_frag
#include "hires_ordered.vert.spv.h"
#define hires_ordered_vertSpv xgSpv_hires_ordered_vert
#include "hires_ordered.frag.spv.h"
#define hires_ordered_fragSpv xgSpv_hires_ordered_frag
#include "hires_wide_ordered.vert.spv.h"
#define hires_wide_ordered_vertSpv xgSpv_hires_wide_ordered_vert
#include "hires_wide_ordered.frag.spv.h"
#define hires_wide_ordered_fragSpv xgSpv_hires_wide_ordered_frag
#include "hires_coarse_ordered.vert.spv.h"
#define hiresCoarseOrderedVertSpv xgSpv_hires_coarse_ordered_vert
#include "hires_wide_coarse_ordered.vert.spv.h"
#define hiresWideCoarseOrderedVertSpv xgSpv_hires_wide_coarse_ordered_vert
#include "hires_coarse_ordered.frag.spv.h"
#define hiresCoarseOrderedFragSpv xgSpv_hires_coarse_ordered_frag
#include "hires_wide_coarse_ordered.frag.spv.h"
#define hiresWideCoarseOrderedFragSpv xgSpv_hires_wide_coarse_ordered_frag
#include "hires_coarse_ordered_depth.vert.spv.h"
#define hiresCoarseOrderedDepthVertSpv xgSpv_hires_coarse_ordered_depth_vert
#include "hires_wide_coarse_ordered_depth.vert.spv.h"
#define hiresWideCoarseOrderedDepthVertSpv xgSpv_hires_wide_coarse_ordered_depth_vert
#include "hires_coarse_ordered_depth.frag.spv.h"
#define hiresCoarseOrderedDepthFragSpv xgSpv_hires_coarse_ordered_depth_frag
#include "hires_wide_coarse_ordered_depth.frag.spv.h"
#define hiresWideCoarseOrderedDepthFragSpv xgSpv_hires_wide_coarse_ordered_depth_frag
#include "ordered.comp.spv.h"
#define ordered_compSpv xgSpv_ordered_comp
/* A registered scene's batches in GPU ordering mode (orderedDepthMake). */
#include "hires_ordered_depth.vert.spv.h"
#define hiresOrderedDepthVertSpv xgSpv_hires_ordered_depth_vert
#include "hires_ordered_depth.frag.spv.h"
#define hiresOrderedDepthFragSpv xgSpv_hires_ordered_depth_frag
#include "hires_wide_ordered_depth.vert.spv.h"
#define hiresWideOrderedDepthVertSpv xgSpv_hires_wide_ordered_depth_vert
#include "hires_wide_ordered_depth.frag.spv.h"
#define hiresWideOrderedDepthFragSpv xgSpv_hires_wide_ordered_depth_frag
#include "ordered_depth.comp.spv.h"
#define orderedDepthCompSpv xgSpv_ordered_depth_comp
#include "hires_ordered_msaa.frag.spv.h"
#define hiresOrderedMsaaSpv xgSpv_hires_ordered_msaa_frag
#include "hires_wide_ordered_msaa.frag.spv.h"
#define hiresWideOrderedMsaaSpv xgSpv_hires_wide_ordered_msaa_frag
#include "hires_coarse_ordered_msaa.frag.spv.h"
#define hiresCoarseOrderedMsaaSpv xgSpv_hires_coarse_ordered_msaa_frag
#include "hires_wide_coarse_ordered_msaa.frag.spv.h"
#define hiresWideCoarseOrderedMsaaSpv xgSpv_hires_wide_coarse_ordered_msaa_frag
#include "hires_ordered_depth_msaa.frag.spv.h"
#define hiresOrderedDepthMsaaSpv xgSpv_hires_ordered_depth_msaa_frag
#include "hires_wide_ordered_depth_msaa.frag.spv.h"
#define hiresWideOrderedDepthMsaaSpv xgSpv_hires_wide_ordered_depth_msaa_frag
#include "hires_coarse_ordered_depth_msaa.frag.spv.h"
#define hiresCoarseOrderedDepthMsaaSpv xgSpv_hires_coarse_ordered_depth_msaa_frag
#include "hires_wide_coarse_ordered_depth_msaa.frag.spv.h"
#define hiresWideCoarseOrderedDepthMsaaSpv xgSpv_hires_wide_coarse_ordered_depth_msaa_frag
#include "ordered_msaa.comp.spv.h"
#define orderedMsaaSpv xgSpv_ordered_msaa_comp
#include "ordered_depth_msaa.comp.spv.h"
#define orderedDepthMsaaSpv xgSpv_ordered_depth_msaa_comp
/* The scene's depth image and the depth of field (scene.c): made on first use. */
#include "hires_depth.vert.spv.h"
#define hiresDepthVertSpv xgSpv_hires_depth_vert
#include "hires_wide_depth.vert.spv.h"
#define hiresWideDepthVertSpv xgSpv_hires_wide_depth_vert
#include "hires_coarse_depth.vert.spv.h"
#define hiresCoarseDepthVertSpv xgSpv_hires_coarse_depth_vert
#include "hires_wide_coarse_depth.vert.spv.h"
#define hiresWideCoarseDepthVertSpv xgSpv_hires_wide_coarse_depth_vert
#include "hires_msaa.frag.spv.h"
#define hiresMsaaFragSpv xgSpv_hires_msaa_frag
#include "hires_wide_msaa.frag.spv.h"
#define hiresWideMsaaFragSpv xgSpv_hires_wide_msaa_frag
#include "hires_coarse_msaa.frag.spv.h"
#define hiresCoarseMsaaFragSpv xgSpv_hires_coarse_msaa_frag
#include "hires_wide_coarse_msaa.frag.spv.h"
#define hiresWideCoarseMsaaFragSpv xgSpv_hires_wide_coarse_msaa_frag
#include "hires_depth_msaa.frag.spv.h"
#define hiresDepthMsaaFragSpv xgSpv_hires_depth_msaa_frag
#include "hires_wide_depth_msaa.frag.spv.h"
#define hiresWideDepthMsaaFragSpv xgSpv_hires_wide_depth_msaa_frag
#include "hires_coarse_depth_msaa.frag.spv.h"
#define hiresCoarseDepthMsaaFragSpv xgSpv_hires_coarse_depth_msaa_frag
#include "hires_wide_coarse_depth_msaa.frag.spv.h"
#define hiresWideCoarseDepthMsaaFragSpv xgSpv_hires_wide_coarse_depth_msaa_frag
/* Pre-shader look (_pre) fragment modules, built with -DXG_PRE_LOOK so the base
 * modules above stay byte-identical to the release shaders while every option is off. */
#include "hires_pre.frag.spv.h"
#include "hires_interlock_pre.frag.spv.h"
#include "hires_wide_pre.frag.spv.h"
#include "hires_wide_interlock_pre.frag.spv.h"
#include "hires_coarse_pre.frag.spv.h"
#include "hires_coarse_interlock_pre.frag.spv.h"
#include "hires_wide_coarse_pre.frag.spv.h"
#include "hires_wide_coarse_interlock_pre.frag.spv.h"
#include "hires_depth_interlock_pre.frag.spv.h"
#include "hires_wide_depth_interlock_pre.frag.spv.h"
#include "hires_shared_interlock_pre.frag.spv.h"
#include "hires_shared_depth_interlock_pre.frag.spv.h"
#include "hires_shared_msaa_pre.frag.spv.h"
#include "hires_shared_depth_msaa_pre.frag.spv.h"
#include "hires_msaa_pre.frag.spv.h"
#include "hires_wide_msaa_pre.frag.spv.h"
#include "hires_coarse_msaa_pre.frag.spv.h"
#include "hires_wide_coarse_msaa_pre.frag.spv.h"
#include "hires_depth_msaa_pre.frag.spv.h"
#include "hires_wide_depth_msaa_pre.frag.spv.h"
#include "hires_coarse_depth_msaa_pre.frag.spv.h"
#include "hires_wide_coarse_depth_msaa_pre.frag.spv.h"
#include "hires_ordered_pre.frag.spv.h"
#include "hires_wide_ordered_pre.frag.spv.h"
#include "hires_coarse_ordered_pre.frag.spv.h"
#include "hires_wide_coarse_ordered_pre.frag.spv.h"
#include "hires_ordered_depth_pre.frag.spv.h"
#include "hires_wide_ordered_depth_pre.frag.spv.h"
#include "hires_coarse_ordered_depth_pre.frag.spv.h"
#include "hires_wide_coarse_ordered_depth_pre.frag.spv.h"
#include "hires_ordered_msaa_pre.frag.spv.h"
#include "hires_wide_ordered_msaa_pre.frag.spv.h"
#include "hires_coarse_ordered_msaa_pre.frag.spv.h"
#include "hires_wide_coarse_ordered_msaa_pre.frag.spv.h"
#include "hires_ordered_depth_msaa_pre.frag.spv.h"
#include "hires_wide_ordered_depth_msaa_pre.frag.spv.h"
#include "hires_coarse_ordered_depth_msaa_pre.frag.spv.h"
#include "hires_wide_coarse_ordered_depth_msaa_pre.frag.spv.h"
#include "hires_direct_pre.frag.spv.h"
#include "hires_wide_direct_pre.frag.spv.h"
#include "hires_direct_depth_pre.frag.spv.h"
#include "hires_wide_direct_depth_pre.frag.spv.h"
#include "hires_direct_coarse_pre.frag.spv.h"
#include "hires_wide_direct_coarse_pre.frag.spv.h"
#include "hires_direct_coarse_depth_pre.frag.spv.h"
#include "hires_wide_direct_coarse_depth_pre.frag.spv.h"
#include "hires_direct_smooth_pre.frag.spv.h"
#include "hires_wide_direct_smooth_pre.frag.spv.h"
#include "hires_direct_depth_smooth_pre.frag.spv.h"
#include "hires_wide_direct_depth_smooth_pre.frag.spv.h"
#include "hires_tile_pre.frag.spv.h"
#include "hires_wide_tile_pre.frag.spv.h"
#include "hires_tile_depth_pre.frag.spv.h"
#include "hires_wide_tile_depth_pre.frag.spv.h"
#include "hires_roaa_pre.frag.spv.h"
#include "hires_wide_roaa_pre.frag.spv.h"
#include "hires_roaa_depth_pre.frag.spv.h"
#include "hires_wide_roaa_depth_pre.frag.spv.h"

/* ---- function pointers ---------------------------------------------------- */

/* The device's entry points (vk_internal.h), loaded by createInstance and createDevice. */
#define VK_DEFINE(name) PFN_##name name;
PFN_vkGetInstanceProcAddr vkGetInstanceProcAddr;
VK_GLOBAL_FUNCS(VK_DEFINE)
VK_INSTANCE_FUNCS(VK_DEFINE)
VK_DEVICE_FUNCS(VK_DEFINE)
#undef VK_DEFINE

/* ---- state ------------------------------------------------------------------- */

GvkState vk;
size_t frameVertexBytes = VERTEX_BYTES;

int closingDevice(void) {
    return __atomic_load_n(&vk.closing, __ATOMIC_ACQUIRE);
}

/* port/src/system/quit.c (system.h; weak: the GPU tests have no system layer): main's way out,
 * the shutdown a quit runs (the GPU, SDL) without the exit. */
void quitShutdown(int gpu) __attribute__((weak));

/* The device is lost (a driver reset, a GPU fault, a submission the driver gave up on): what
 * was submitted will not finish and the device cannot be used again, so the game ends. Said
 * once, by whichever thread meets it first. On the game thread the game ends at once, as main
 * ends after a failure: the normal shutdown (quitShutdown, the GPU's included, which goes on
 * past the device's further errors), then exit status 1. A helper thread (the presentation
 * worker, a pipeline build, a stalled game's readback) only marks it and goes on: the game
 * thread ends the game at its next check (each vblank, gvkPresent), or at the next failure it
 * meets itself. */
#ifdef VK_EXT_device_fault
static void deviceFaultSay(void* user, const char* line) {
    (void)user;
    gpuLog("%s", line);
}
#endif

void deviceLost(void) {
    if (!__atomic_exchange_n(&vk.lost, 1, __ATOMIC_ACQ_REL)) {
        gpuLog("vulkan: the graphics device was lost (a driver reset or a GPU fault); the game ends");
#ifdef VK_EXT_device_fault
        /* The driver's own report (VK_EXT_device_fault, where createDevice enabled it), once, by this thread:
         * only the device handle, its query and the report's own memory; nothing here comes back to deviceLost. */
        if (vk.deviceFault) deviceFaultReport(vk.device, vk.getDeviceFault, deviceFaultSay, NULL);
#endif
        safeStartLost(); /* lost in a start's first pictures: the next start a safe one (xg-c4lww) */
    }
    if (closingDevice() || SDL_GetCurrentThreadID() != vk.thread) {
        return;
    }
    __atomic_store_n(&vk.closing, 1, __ATOMIC_RELEASE);
    if (quitShutdown != NULL) {
        quitShutdown(1);
    } else {
        gpuShutdown();
    }
    exit(EXIT_FAILURE);
}

/* The end after a failure: the log's last line out first. On Android the loader's thread copies stderr into
 * last-run.log, which a player's crash report shows; an abort at once could leave the line in its pipe. */
static _Noreturn void failedEnd(void) {
    fflush(stderr);
#ifdef __ANDROID__
    SDL_Delay(200);
#endif
    abort();
}

void vkFailed(VkResult r, const char* call, const char* file, int line) {
    gpuLog("vulkan: %s failed (%d) at %s:%d", call, (int)r, file, line);
    if (r == VK_ERROR_DEVICE_LOST) {
        deviceLost();
        return;
    }
    failedEnd();
}

/* ---- setup that falls back (xg-m4i71) ------------------------------------------------ */

/* A driver may refuse a pipeline, an optional image or the optional device features at the start (a new
 * driver's bug, as on a phone whose driver update made every start crash, GitHub #16). Each of those has a
 * lower path, taken with a line that names the refusal ("vulkan: ... failed (VkResult N): ... off"): the device
 * without its optional features and queues; no interlock (the ordered fallback or the exact split batches);
 * no tile image passes (the ordered fallback's lists, as on a GPU without them); no ordered fallback (the exact
 * split batches); no hi-res copy (the exact native picture); no scene effects. The plain path and the tile
 * image's both draw the PS1's exact pixels; losing the hi-res copy changes the picture, and is taken only after
 * such a refusal. Presentation can retry the same shader without SPIR-V optimisation (vk_present.c).
 * Refusing both presentation shaders or the plain native draw ends the game with a line that names it (setupFatal).
 *
 * XG_VK_FAIL=device,interlock,attachment,tile,ordered,hires,scene,draw,present (a test switch) acts each
 * named step out as a refusal (VK_ERROR_INITIALIZATION_FAILED for the device, VK_ERROR_OUT_OF_DEVICE_MEMORY
 * otherwise, as drivers report a compiler's failure), so that every fallback runs. XG_VK_FAIL=unsuited rates every
 * device as one of Vulkan 1.1 without the demotion its shaders need: no device, and the player's message (xg-4w3us).
 * XG_VK_FAIL=lost reports the device lost at the submit after the second picture (submitFrame), as a Mali-G715 did
 * (xg-c4lww): the game ends, and the next start is a safe one (vk_safestart.c safeStartLost). */
static _Thread_local Making making;

Making makingBegin(unsigned step, int optional) {
    Making before = making;
    making.step = step;
    making.optional = optional;
    making.warming = 0;
    making.refused = VK_SUCCESS;
    return before;
}

VkResult makingRefused(void) {
    return making.refused;
}

void makingEnd(Making before) {
    making = before;
}

VkResult makingFailTest(void) {
    return (vk.failTest & making.step) != 0 ? VK_ERROR_OUT_OF_DEVICE_MEMORY : VK_SUCCESS;
}

static void makingNote(VkResult r) {
    if (r == VK_ERROR_DEVICE_LOST) deviceLost(); /* not a refusal: the device is gone (on the game thread, the end) */
    if (making.refused == VK_SUCCESS) making.refused = r;
}

_Noreturn void setupFatal(const char* what, VkResult r) {
    if (r == VK_ERROR_DEVICE_LOST) vkFailed(r, what, __FILE__, __LINE__); /* (the game ends there) */
    gpuLog("vulkan: %s failed (VkResult %d): nothing lower to fall back to; the game ends", what, (int)r);
    failedEnd();
}

VkPipeline computePipeline(const VkComputePipelineCreateInfo* ci) {
    if (!ci->stage.module) return VK_NULL_HANDLE; /* optional module already refused */
    VkPipeline p = VK_NULL_HANDLE;
    VkResult r = makingFailTest();
    if (r == VK_SUCCESS) r = vkCreateComputePipelines(vk.device, pipelineCacheUse(), 1, ci, NULL, &p);
    if (r != VK_SUCCESS) {
        if (p != VK_NULL_HANDLE) vkDestroyPipeline(vk.device, p, NULL);
        p = VK_NULL_HANDLE;
        makingNote(r);
    }
    return p;
}

static void failTestParse(void) {
    static const struct { const char* word; unsigned step; } steps[] = {
        {"device", VK_FAIL_DEVICE}, {"interlock", VK_FAIL_INTERLOCK}, {"attachment", VK_FAIL_ATTACHMENT},
        {"tile", VK_FAIL_TILE},     {"ordered", VK_FAIL_ORDERED},     {"hires", VK_FAIL_HIRES},
        {"scene", VK_FAIL_SCENE},   {"draw", VK_FAIL_DRAW},           {"present", VK_FAIL_PRESENT},
        {"unsuited", VK_FAIL_UNSUITED}, {"lost", VK_FAIL_LOST}, {"frameblock", VK_FAIL_FRAME_BLOCK},
    };
    vk.failTest = 0;
    const char* text = envTestText("XG_VK_FAIL");
    if (text == NULL) return;
    char word[32];
    for (const char* at = text; *at != '\0';) {
        size_t n = strcspn(at, ", ");
        if (n > 0) {
            snprintf(word, sizeof word, "%.*s", (int)(n < sizeof word ? n : sizeof word - 1), at);
            unsigned step = 0;
            for (size_t i = 0; i < sizeof steps / sizeof *steps; i++) {
                if (envWord(word, steps[i].word)) step = steps[i].step;
            }
            if (step == 0) gpuLog("vulkan: XG_VK_FAIL: no step \"%s\"", word);
            vk.failTest |= step;
        }
        at += n;
        if (*at != '\0') at++;
    }
    if (vk.failTest != 0) gpuLog("vulkan: XG_VK_FAIL=%s: those steps act as though the driver refused them", text);
}


/* ---- helpers ---------------------------------------------------------------- */

uint32_t findMemory(uint32_t typeBits, VkMemoryPropertyFlags want, VkMemoryPropertyFlags fallback) {
    for (int pass = 0; pass < 2; pass++) {
        VkMemoryPropertyFlags flags = pass == 0 ? want : fallback;
        for (uint32_t i = 0; i < vk.memProps.memoryTypeCount; i++) {
            if ((typeBits & (1u << i)) && (vk.memProps.memoryTypes[i].propertyFlags & flags) == flags) {
                return i;
            }
        }
    }
    gpuLog("vulkan: no memory type for %08x", (unsigned)want);
    abort();
}

/* 0 (nothing left made) when the heap cannot hold it: for optional storage
 * that degrades instead (hiWideGrow's staging copy). */
int tryHostBufferMemory(HostBuffer* b, VkDeviceSize size, VkBufferUsageFlags usage, int cached, int system) {
    memset(b, 0, sizeof(*b));
    VkBufferCreateInfo bi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = size;
    bi.usage = usage;
    bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (vkCreateBuffer(vk.device, &bi, NULL, &b->buffer) != VK_SUCCESS) {
        b->buffer = VK_NULL_HANDLE;
        return 0;
    }
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(vk.device, b->buffer, &req);
    VkMemoryPropertyFlags base = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = findMemory(req.memoryTypeBits, cached ? base | VK_MEMORY_PROPERTY_HOST_CACHED_BIT : base, base);
    if (system) {
        /* Prefer ordinary RAM over a host-visible VRAM aperture. A unified
         * device has no separate heap, so its normal host type is retained. */
        for (int pass = 0; pass < 2; pass++) {
            VkMemoryPropertyFlags want = pass == 0 ? base | VK_MEMORY_PROPERTY_HOST_CACHED_BIT : base;
            uint32_t found = UINT32_MAX;
            for (uint32_t i = 0; i < vk.memProps.memoryTypeCount; i++) {
                VkMemoryPropertyFlags flags = vk.memProps.memoryTypes[i].propertyFlags;
                if ((req.memoryTypeBits & (1u << i)) && !(flags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) &&
                    (flags & want) == want) { found = i; break; }
            }
            if (found != UINT32_MAX) { ai.memoryTypeIndex = found; break; }
        }
    }
    void* map = NULL;
    if (vkAllocateMemory(vk.device, &ai, NULL, &b->memory) != VK_SUCCESS) {
        vkDestroyBuffer(vk.device, b->buffer, NULL);
        memset(b, 0, sizeof(*b));
        return 0;
    }
    if (vkBindBufferMemory(vk.device, b->buffer, b->memory, 0) != VK_SUCCESS ||
        vkMapMemory(vk.device, b->memory, 0, VK_WHOLE_SIZE, 0, &map) != VK_SUCCESS) {
        vkDestroyBuffer(vk.device, b->buffer, NULL);
        vkFreeMemory(vk.device, b->memory, NULL);
        memset(b, 0, sizeof(*b));
        return 0;
    }
    b->map = map;
    return 1;
}

static void createHostBufferMemory(HostBuffer* b, VkDeviceSize size, VkBufferUsageFlags usage, int cached, int system) {
    if (!tryHostBufferMemory(b, size, usage, cached, system)) {
        gpuLog("vulkan: no memory for a %llu-byte host buffer", (unsigned long long)size);
        abort();
    }
}

void createHostBuffer(HostBuffer* b, VkDeviceSize size, VkBufferUsageFlags usage, int cached) {
    createHostBufferMemory(b, size, usage, cached, 0);
}

void destroyHostBuffer(HostBuffer* b) {
    if (b->buffer != VK_NULL_HANDLE) {
        vkDestroyBuffer(vk.device, b->buffer, NULL);
        if (b->memory) vkFreeMemory(vk.device, b->memory, NULL);
    }
    memset(b, 0, sizeof(*b));
}

static inline VkFormat vramFormat(void) {
    return vk.vram32 ? VK_FORMAT_R32_UINT : VK_FORMAT_R16_UINT;
}

static inline size_t readbackBytes(void) {
    return vk.vram32 ? (size_t)READBACK_BYTES * 2 : (size_t)READBACK_BYTES;
}

static VkResult makeStorageImage(VkImage* image, VkFormat format, VkImageUsageFlags usage, int w, int h) {
    if (vk.storageLimit4 && (usage & VK_IMAGE_USAGE_STORAGE_BIT)) usage |= VK_IMAGE_USAGE_SAMPLED_BIT;
    VkImageCreateInfo ii = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = format;
    ii.extent.width = (uint32_t)w;
    ii.extent.height = (uint32_t)h;
    ii.extent.depth = 1;
    ii.mipLevels = 1;
    ii.arrayLayers = 1;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = usage;
    ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    return vkCreateImage(vk.device, &ii, NULL, image);
}

/* A 16-bit image (or R32_UINT stand-in when vk.vram32) and its memory; nothing left made when the driver refuses either. */
static VkResult tryImage16(VkImage* image, VkDeviceMemory* memory, VkImageUsageFlags usage, int w, int h) {
    *image = VK_NULL_HANDLE;
    *memory = VK_NULL_HANDLE;
    VkResult r = makeStorageImage(image, vramFormat(), usage, w, h);
    if (r != VK_SUCCESS) {
        *image = VK_NULL_HANDLE;
        return r;
    }
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(vk.device, *image, &req);
    VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = findMemory(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0);
    r = vkAllocateMemory(vk.device, &ai, NULL, memory);
    if (r == VK_SUCCESS) r = vkBindImageMemory(vk.device, *image, *memory, 0);
    if (r != VK_SUCCESS) {
        if (*memory != VK_NULL_HANDLE) vkFreeMemory(vk.device, *memory, NULL);
        vkDestroyImage(vk.device, *image, NULL);
        *image = VK_NULL_HANDLE;
        *memory = VK_NULL_HANDLE;
    }
    return r;
}

void createImage16(VkImage* image, VkDeviceMemory* memory, VkImageUsageFlags usage, int w, int h) {
    VkResult r = tryImage16(image, memory, usage, w, h);
    if (r != VK_SUCCESS) vkFailed(r, "a 16-bit image (vkCreateImage, vkAllocateMemory, vkBindImageMemory)", __FILE__, __LINE__);
}

static void createVramImage(VkImage* image, VkDeviceMemory* memory, VkImageUsageFlags usage) {
    createImage16(image, memory, usage, VRAM_W, VRAM_H);
}

/* A shader's words are there once gvkInit has waited for them (spv_pack.h). A shader made before that could find
 * them unpacked or not, by the machine's speed: it ends the game, in every start. */
static void needShaderWords(void) {
    if (!vk.shaderWords) setupFatal("a shader made before shaderWordsReady", VK_ERROR_INITIALIZATION_FAILED);
}

VkShaderModule shaderModule(const uint32_t* code, size_t size) {
    needShaderWords();
    VkShaderModuleCreateInfo si = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    si.codeSize = size;
    si.pCode = code;
    VkShaderModule m;
    VK_CHECK(vkCreateShaderModule(vk.device, &si, NULL, &m));
    return m;
}

/* A shader module for a pipeline that may be refused (optional): VK_NULL_HANDLE, noted, when the driver
 * refuses it (some compile there). */
VkShaderModule shaderModuleFor(const uint32_t* code, size_t size, int optional) {
    if (!optional) return shaderModule(code, size);
    /* On a first Windows Radeon start even the last group of optional draws
     * can take 16 s. Finish a compile already in the driver, but don't start
     * another while shutdown is joining the workers (xg-93707). */
    if (closingDevice()) return VK_NULL_HANDLE;
    needShaderWords();
    VkShaderModuleCreateInfo si = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    si.codeSize = size;
    si.pCode = code;
    VkShaderModule m = VK_NULL_HANDLE;
    VkResult r = vkCreateShaderModule(vk.device, &si, NULL, &m);
    if (r == VK_SUCCESS) return m;
    makingNote(r);
    return VK_NULL_HANDLE;
}


/* Everything before is finished and visible to everything after. */
void fullBarrier(VkCommandBuffer cmd) {
    VkMemoryBarrier2 mb = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
    mb.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    mb.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
    mb.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    mb.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    VkDependencyInfo di = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    di.memoryBarrierCount = 1;
    di.pMemoryBarriers = &mb;
    vkCmdPipelineBarrier2(cmd, &di);
}

/* Native raster/copy dependencies do not touch vertex fetch or the
 * vertex shader. Let those stages prepare the next primitive while image
 * writes finish; all storage, transfer, colour and depth accesses stay
 * ordered exactly as before. */
void rasterBarrier(VkCommandBuffer cmd) {
    VkMemoryBarrier2 memory={.sType=VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
    memory.srcStageMask=memory.dstStageMask=VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT |
        VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT |
        VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT |
        VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
    memory.srcAccessMask=VK_ACCESS_2_MEMORY_WRITE_BIT;
    memory.dstAccessMask=VK_ACCESS_2_MEMORY_READ_BIT|VK_ACCESS_2_MEMORY_WRITE_BIT;
    VkDependencyInfo dep={.sType=VK_STRUCTURE_TYPE_DEPENDENCY_INFO,.memoryBarrierCount=1,.pMemoryBarriers=&memory};
    vkCmdPipelineBarrier2(cmd,&dep);
}

/* Intermediate scene effects only exchange compute shader writes. */
void computeBarrier(VkCommandBuffer cmd) {
    VkMemoryBarrier2 memory = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
        .srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
        .srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
        .dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
        .dstAccessMask = VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
    };
    VkDependencyInfo dependency = {
        .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
        .memoryBarrierCount = 1,
        .pMemoryBarriers = &memory,
    };
    vkCmdPipelineBarrier2(cmd, &dependency);
}
void lightingPassBarrier(VkCommandBuffer cmd) {
    if (vk.env.lightComputeBarrier) computeBarrier(cmd);
    else rasterBarrier(cmd);
}


/* A copy into a host buffer, for the host to read once the submission's
 * fence is signalled: the fence alone does not make device writes visible
 * to the host (Vulkan spec, "Fences"), this barrier does. */
void hostReadBarrier(VkCommandBuffer cmd) {
    VkMemoryBarrier2 mb = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
    mb.srcStageMask = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
    mb.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    mb.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;
    mb.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
    VkDependencyInfo di = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    di.memoryBarrierCount = 1;
    di.pMemoryBarriers = &mb;
    vkCmdPipelineBarrier2(cmd, &di);
}

void imageBarrier(VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to,
                         VkPipelineStageFlags2 srcStage, VkAccessFlags2 srcAccess, VkPipelineStageFlags2 dstStage,
                         VkAccessFlags2 dstAccess) {
    VkImageMemoryBarrier2 ib = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    ib.srcStageMask = srcStage;
    ib.srcAccessMask = srcAccess;
    ib.dstStageMask = dstStage;
    ib.dstAccessMask = dstAccess;
    ib.oldLayout = from;
    ib.newLayout = to;
    ib.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    ib.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    ib.image = image;
    ib.subresourceRange = colorRange;
    VkDependencyInfo di = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    di.imageMemoryBarrierCount = 1;
    di.pImageMemoryBarriers = &ib;
    vkCmdPipelineBarrier2(cmd, &di);
}

/* ---- GPU timing (XG_GPU_TIMING) ------------------------------------------------
 *
 * XG_GPU_TIMING=1 writes a line per vblank: the GPU time of the passes whose
 * results came back since the last line (a frame context's are read when it
 * is reused, so a line is about one vblank late), per kind of pass: the
 * exact VRAM draws (draw), their wide copy (wide), the hi-res copy of both
 * (hires, hiwide), the hi-res copy's transfers (hiutil), VRAM copies and
 * uploads (copy), motion replay draws (replay) and the present pass (present);
 * the effects: depth of field (dof), the lighting's passes on the PS1's grid (light), its
 * composite over the copy (composite), the particles' placing (place) and
 * drawing over the copy (particles), the matte and the grain (film), what the
 * water's light reaches (water). With XG_GPU_TIMING_PASSES, each of the
 * lighting's passes on its own (lp<n>, light.comp's pass numbers). At exit,
 * the run's mean and worst vblank. XG_GPU_TIMING=summary: only that. */

static const char* const gtNames[GT_KINDS] = {"draw", "wide", "hires", "hiwide", "hiutil", "copy", "present", "dof", "light",
                                                "prepass", "rotate", "composite", "place", "particles", "film", "water",
    "lp0", "lp1", "lp2", "lp3", "lp4", "lp5", "lp6", "lp7", "lp8", "lp9", "lp10", "lp11", "lp12", "lp13", "lp14", "lp15", "lp16",
    "lp17", "lp18", "lp19", "lp20", "lp21", "lp22", "lp23", "lp24",
    "lp40", "lp41", "lp42", "lp43", "lp44", "lp45", "lp46", "lp47", "replay"};

static struct {
    int on;       /* 1: a line per vblank; 2: the summary only */
    int collect;  /* gvkGpuTimingCollect: the settings menu's overlay and log, without lines */
    double last, lastKind[GT_KINDS]; /* the last vblank's (gvkGpuTimingLast) */
    int lastValid;
    double nsPerTick;
    uint64_t mask; /* the timestamps' valid bits */
    double ms[GT_KINDS]; /* since the last line */
    uint32_t passes[GT_KINDS];
    double runMs[GT_KINDS], runMax[GT_KINDS], runTotal, runTotalMax;
    uint32_t runLines, runBusy;
} gt;

GvkAutoTime autoTime;

void gvkGpuTimeReset(void) {
    autoTime.epoch++;
    autoTime.have = autoTime.readyFrames = 0;
    autoTime.sum = autoTime.readyMs = 0;
    autoTime.shownAt = vk.framesShown;
}

static VkPhysicalDeviceType selectedDeviceType;

int gvkDeviceIntegrated(void) {
    if (vk.physical == VK_NULL_HANDLE) return 0;
    return selectedDeviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 1 : -1;
}

int gvkFastScale(void) { return vk.tileMaxScale; }

int gvkDeviceDiscrete(void) {
    return vk.physical != VK_NULL_HANDLE && selectedDeviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
}

int gvkGpuTimeEnable(int on) {
    on = on && autoTime.available;
    if (on != autoTime.on) {
        gvkGpuTimeReset();
        autoTime.on = on;
    }
    return on;
}

int gvkGpuTimeTake(double* ms, unsigned* frames, unsigned* shown, int* scale) {
    if (!autoTime.on || !autoTime.readyFrames) return 0;
    *ms = autoTime.readyMs;
    *frames = autoTime.readyFrames;
    *shown = vk.framesShown - autoTime.shownAt;
    autoTime.shownAt = vk.framesShown;
    *scale = autoTime.scale;
    autoTime.readyMs = 0;
    autoTime.readyFrames = 0;
    return 1;
}

/* Submissions are harvested in queue order as frame contexts are reused.
 * A new logical frame closes the previous one's sum, including any idle
 * vblanks between them. Never wait here: recording() already owns the fence.
 * Vulkan query rules: https://docs.vulkan.org/spec/latest/chapters/queries.html */
static void autoTimeHarvest(FrameCtx* f) {
    if (!f->autoRecorded) return;
    f->autoRecorded = 0;
    if (!autoTime.on || f->autoEpoch != autoTime.epoch) return;
    if (autoTime.have && f->autoFrame != autoTime.sumFrame) {
        uint64_t frames = f->autoFrame - autoTime.sumFrame;
        if (autoTime.valid && frames > 0 && frames <= 120) {
            autoTime.readyMs += autoTime.sum;
            autoTime.readyFrames += (unsigned)frames;
        }
        autoTime.have = 0;
    }
    if (!autoTime.have) {
        autoTime.have = autoTime.valid = 1;
        autoTime.sumFrame = f->autoFrame;
        autoTime.scale = f->autoScale;
        autoTime.sum = 0;
    }
    uint64_t t[2];
    if (f->autoScale != autoTime.scale ||
        vkGetQueryPoolResults(vk.device, f->autoQueries, 0, 2, sizeof(t), t, sizeof(t[0]),
                              VK_QUERY_RESULT_64_BIT) != VK_SUCCESS) {
        autoTime.valid = 0;
    } else {
        double total=(double)((t[1] - t[0]) & gt.mask) * gt.nsPerTick * 1e-6;
        autoTime.sum += total;
    }
}

/* A timed pass of `kind` starts: its pair of queries, or -1. */
int gtStart(VkCommandBuffer cmd, int kind) {
    FrameCtx* f = &vk.frames[vk.cur];
    /* Count passes even when timestamp queries are off. */
    if (vk.retained) f->passes++;
    if (!(gt.on || gt.collect) || f->queries == VK_NULL_HANDLE || f->queryUsed + 2 > GT_QUERIES) {
        return -1;
    }
    uint32_t q = f->queryUsed;
    f->queryKind[q / 2] = (uint8_t)kind;
    f->queryUsed += 2;
    vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, f->queries, q);
    return (int)q;
}

void gtStop(VkCommandBuffer cmd, int q) {
    if (q >= 0) {
        vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, vk.frames[vk.cur].queries, (uint32_t)q + 1);
    }
}

/* A frame context's results, once the device is done with it. */
static void gtHarvest(FrameCtx* f) {
    static uint64_t t[GT_QUERIES];
    if (f->queryUsed != 0 &&
        vkGetQueryPoolResults(vk.device, f->queries, 0, f->queryUsed, sizeof(uint64_t) * f->queryUsed, t,
                              sizeof(uint64_t), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
        for (uint32_t i = 0; i + 1 < f->queryUsed; i += 2) {
            int k = f->queryKind[i / 2];
            double ms = (double)((t[i + 1] - t[i]) & gt.mask) * gt.nsPerTick * 1e-6;
            gt.ms[k] += ms;
            gt.passes[k]++;
            if (vk.env.hiresStats && (k == GT_HIRES || k == GT_HIWIDE)) {
                const HiPassStats* ps = &f->passStats[i / 2];
                const char* path = ps->pairs ? "shared" : ps->ordered ? "ordered" : ps->interlock ? "interlock" : "disjoint";
                gpuLog("hires pass: %s %.3f ms tris %u area %.0f semi %.0f textured %.0f %s%s surface %.0f fringe %.0f runs %u runmax %.0f pairs %u native %u",
                       gtNames[k], ms, ps->tris, ps->area, ps->semi, ps->textured, path,
                       ps->coarse ? " coarse" : "", ps->surface, ps->fringe, ps->runs, ps->runMax, ps->pairs, ps->native);
            }
        }
    }
    f->queryUsed = 0;
}

/* Without XG_GPU_TIMING (the settings menu's performance overlay and log,
 * port/src/ui/diagnostics.cpp): the same timestamps, the last vblank's kept
 * for gvkGpuTimingLast, nothing written. 0 when the device has no
 * timestamps. A frame context's query pool is made at its next use. */
int gvkGpuTimingCollect(int on) {
    if (gt.nsPerTick <= 0) return 0;
    gt.collect = on != 0;
    if (!on) gt.lastValid = 0;
    return 1;
}

int gvkGpuTimingLast(double* total, double* kinds, int count) {
    if (!gt.lastValid) return 0;
    *total = gt.last;
    for (int k = 0; k < count && k < GT_KINDS; k++) kinds[k] = gt.lastKind[k];
    return 1;
}

void gtVBlank(uint32_t vblank) {
    if (!gt.on && !gt.collect) {
        return;
    }
    double total = 0;
    char line[1536];
    int len = 0;
    for (int k = 0; k < GT_KINDS; k++) total += gt.ms[k];
    gt.last = total;
    memcpy(gt.lastKind, gt.ms, sizeof(gt.lastKind));
    gt.lastValid = 1;
    if (!gt.on) {
        memset(gt.ms, 0, sizeof(gt.ms));
        memset(gt.passes, 0, sizeof(gt.passes));
        return;
    }
    total = 0;
    for (int k = 0; k < GT_KINDS; k++) {
        total += gt.ms[k];
        gt.runMs[k] += gt.ms[k];
        gt.runMax[k] = gt.ms[k] > gt.runMax[k] ? gt.ms[k] : gt.runMax[k];
        if (gt.passes[k] != 0 && len < (int)sizeof(line) - 48) {
            len += snprintf(line + len, sizeof(line) - (size_t)len, " %s %.3f/%u", gtNames[k], gt.ms[k], gt.passes[k]);
        }
    }
    gt.runTotal += total;
    gt.runTotalMax = total > gt.runTotalMax ? total : gt.runTotalMax;
    gt.runLines++;
    gt.runBusy += total > 0;
    if (gt.on == 1) {
        gpuLog("gpu time: vb %u %.3f ms:%s", vblank, total, len > 0 ? line : " -");
    }
    memset(gt.ms, 0, sizeof(gt.ms));
    memset(gt.passes, 0, sizeof(gt.passes));
}

static void gtSummary(void) {
    if (!gt.on || gt.runLines == 0) {
        return;
    }
    double n = (double)gt.runLines;
    char line[512];
    int len = 0;
    for (int k = 0; k < GT_KINDS; k++) {
        if (gt.runMs[k] > 0 && len < (int)sizeof(line) - 48) {
            len += snprintf(line + len, sizeof(line) - (size_t)len, " %s %.3f/%.3f", gtNames[k], gt.runMs[k] / n,
                            gt.runMax[k]);
        }
    }
    gpuLog("gpu time: %u vblanks, mean %.3f ms, worst %.3f ms; per kind mean/worst:%s", gt.runLines, gt.runTotal / n,
           gt.runTotalMax, line);
}

/* ---- instance and device ------------------------------------------------------ */

static VKAPI_ATTR VkBool32 VKAPI_CALL debugMessage(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                                   VkDebugUtilsMessageTypeFlagsEXT types,
                                                   const VkDebugUtilsMessengerCallbackDataEXT* data, void* user) {
    (void)types;
    (void)user;
    if (severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) {
        gpuLog("vulkan validation: %s", data->pMessage);
    }
    return VK_FALSE;
}

/* Why the start failed, for the player (gpuFailure, gpu.h): the last said. */
static GpuFailure failure;

const GpuFailure* gpuFailure(void) {
    return &failure;
}

static void failSay(int kind, const char* device, uint32_t version, const char* lacks) {
    failure.kind = kind;
    snprintf(failure.device, sizeof failure.device, "%s", device);
    if (version != 0) {
        snprintf(failure.version, sizeof failure.version, "%u.%u", VK_API_VERSION_MAJOR(version),
                 VK_API_VERSION_MINOR(version));
    } else {
        failure.version[0] = '\0';
    }
    snprintf(failure.lacks, sizeof failure.lacks, "%s", lacks);
}

/* Why SDL gave no Vulkan loader ("": it gave one). SDL_Vulkan_GetInstanceExtensions may only be called once it has:
 * a video driver without Vulkan (SDL's dummy one) has no such function, and SDL calls it unchecked (xg-qpeie). */
static char sdlNoVulkan[256];

static int loadLoader(void) {
    sdlNoVulkan[0] = '\0';
    vkGetInstanceProcAddr = (PFN_vkGetInstanceProcAddr)SDL_Vulkan_GetVkGetInstanceProcAddr();
    if (vkGetInstanceProcAddr == NULL && SDL_Vulkan_LoadLibrary(NULL)) {
        vkGetInstanceProcAddr = (PFN_vkGetInstanceProcAddr)SDL_Vulkan_GetVkGetInstanceProcAddr();
    }
    if (vkGetInstanceProcAddr == NULL) {
        const char* why = SDL_GetError(); /* (kept: the loads below may say another) */
        snprintf(sdlNoVulkan, sizeof sdlNoVulkan, "%s", why[0] != '\0' ? why : "SDL loaded no Vulkan");
        /* No video driver with Vulkan (headless): load the loader directly. */
        static const char* const names[] = {"libvulkan.so.1", "libvulkan.so", "vulkan-1.dll", "libvulkan.1.dylib"};
        for (size_t i = 0; i < sizeof(names) / sizeof(names[0]) && vkGetInstanceProcAddr == NULL; i++) {
            SDL_SharedObject* lib = SDL_LoadObject(names[i]);
            if (lib != NULL) {
                vkGetInstanceProcAddr = (PFN_vkGetInstanceProcAddr)SDL_LoadFunction(lib, "vkGetInstanceProcAddr");
            }
        }
    }
    if (vkGetInstanceProcAddr == NULL) {
        gpuLog("vulkan: no loader (%s)", SDL_GetError());
        failSay(GPU_FAIL_NO_VULKAN, "", 0, "");
        return 0;
    }
#define VK_LOAD_GLOBAL(name) name = (PFN_##name)vkGetInstanceProcAddr(VK_NULL_HANDLE, #name);
    VK_GLOBAL_FUNCS(VK_LOAD_GLOBAL)
    return vkCreateInstance != NULL;
}

static int hasLayer(const char* name) {
    uint32_t n = 0;
    vkEnumerateInstanceLayerProperties(&n, NULL);
    VkLayerProperties* props = calloc(n, sizeof(*props));
    vkEnumerateInstanceLayerProperties(&n, props);
    int found = 0;
    for (uint32_t i = 0; i < n; i++) {
        found |= strcmp(props[i].layerName, name) == 0;
    }
    free(props);
    return found;
}


static int enableExtendedColorSpace(const char** extensions, uint32_t* count) {
    const char* name = VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME;
    for (uint32_t i = 0; i < *count; i++) {
        if (strcmp(extensions[i], name) == 0) return 1;
    }
    uint32_t available = 0;
    if (vkEnumerateInstanceExtensionProperties(NULL, &available, NULL) != VK_SUCCESS || !available) return 0;
    VkExtensionProperties* properties = calloc(available, sizeof(*properties));
    if (!properties) return 0;
    VkResult result = vkEnumerateInstanceExtensionProperties(NULL, &available, properties);
    int supported = 0;
    if (result == VK_SUCCESS || result == VK_INCOMPLETE) {
        for (uint32_t i = 0; i < available; i++) {
            if (strcmp(properties[i].extensionName, name) == 0) {
                extensions[(*count)++] = name;
                supported = 1;
                break;
            }
        }
    }
    free(properties);
    return supported;
}

static int instanceSurfaceExtensions; /* createInstance's wantSurface, for the instance made again (driverNarrow) */

static int createInstance(int wantSurface) {
    instanceSurfaceExtensions = wantSurface;
    uint32_t version = VK_API_VERSION_1_0;
    if (vkEnumerateInstanceVersion != NULL) {
        vkEnumerateInstanceVersion(&version);
    }
    if (version < VK_API_VERSION_1_1) {
        gpuLog("vulkan: loader %u.%u, need 1.1", VK_API_VERSION_MAJOR(version), VK_API_VERSION_MINOR(version));
        failSay(GPU_FAIL_NO_VULKAN, "", version, "Vulkan 1.1");
        return 0;
    }
    const char* exts[16];
    uint32_t extCount = 0;
    if (wantSurface) {
        Uint32 n = 0;
        const char* const* sdlExts = SDL_Vulkan_GetInstanceExtensions(&n);
        for (Uint32 i = 0; sdlExts != NULL && i < n && extCount < 12; i++) {
            exts[extCount++] = sdlExts[i];
        }
        vk.extendedColorSpace = enableExtendedColorSpace(exts, &extCount);
    }
    if(wantSurface && envText("XG_PRESENT_TIMING_LOG"))exts[extCount++]=VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME;
    const char* layers[1];
    uint32_t layerCount = 0;
    int validation = envFlag("XG_VK_VALIDATION");
    if (validation) {
        if (hasLayer("VK_LAYER_KHRONOS_validation")) {
            layers[layerCount++] = "VK_LAYER_KHRONOS_validation";
            exts[extCount++] = VK_EXT_DEBUG_UTILS_EXTENSION_NAME;
        } else {
            gpuLog("vulkan: XG_VK_VALIDATION set but the validation layer is not installed");
            validation = 0;
        }
    }
    VkApplicationInfo app = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "Xenogears";
    app.pEngineName = "xenogears-pc";
    app.apiVersion = version < VK_API_VERSION_1_3 ? version : VK_API_VERSION_1_3; /* (a device below it: vk_compat.c) */
    VkInstanceCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ci.pApplicationInfo = &app;
    ci.enabledExtensionCount = extCount;
    ci.ppEnabledExtensionNames = exts;
    ci.enabledLayerCount = layerCount;
    ci.ppEnabledLayerNames = layers;
    VkResult r = vkCreateInstance(&ci, NULL, &vk.instance);
    if (r != VK_SUCCESS) {
        vk.instance = VK_NULL_HANDLE; /* the output is undefined on failure */
        gpuLog("vulkan: vkCreateInstance failed (%d)", (int)r);
        failSay(GPU_FAIL_REFUSED, "", 0, "vkCreateInstance");
        return 0;
    }
#define VK_LOAD_INSTANCE(name) name = (PFN_##name)vkGetInstanceProcAddr(vk.instance, #name);
    VK_INSTANCE_FUNCS(VK_LOAD_INSTANCE)
    if (validation && vkCreateDebugUtilsMessengerEXT != NULL) {
        VkDebugUtilsMessengerCreateInfoEXT mi = {.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
        mi.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
        mi.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                         VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
        mi.pfnUserCallback = debugMessage;
        vkCreateDebugUtilsMessengerEXT(vk.instance, &mi, NULL, &vk.messenger);
    }
    return 1;
}

static int hasDeviceExtension(VkPhysicalDevice pd, const char* name) {
    uint32_t n = 0;
    vkEnumerateDeviceExtensionProperties(pd, NULL, &n, NULL);
    VkExtensionProperties* props = calloc(n, sizeof(*props));
    vkEnumerateDeviceExtensionProperties(pd, NULL, &n, props);
    int found = 0;
    for (uint32_t i = 0; i < n; i++) {
        found |= strcmp(props[i].extensionName, name) == 0;
    }
    free(props);
    return found;
}

typedef struct {
    int usable;
    int score;
    uint32_t family;
    uint32_t queues; /* in that family */
    int interlock;
    uint32_t api;         /* the device's Vulkan version */
    int compat;           /* below 1.3 (or XG_VK_COMPAT): its 1.3 calls said its way (vk_compat.c) */
    GvkCompatPaths paths; /* (compat) how; (any) .terminate: no demotion to a helper invocation */
    char lacks[160];      /* (not usable) what it lacks, in Vulkan's names: gpuFailure */
} DeviceChoice;

/* XG_VK_COMPAT (a developer's switch, vk_compat.c): a device of Vulkan 1.3 takes the ways of one below it, for
 * tests on any GPU. 0 none; 1 "khr": the extensions' entry points (where listed); 2 "renderpass": render passes
 * for dynamic rendering too; 3 "legacy": and Vulkan 1.0's barriers. */
static int compatForced(void) {
    const char* v = envText("XG_VK_COMPAT");
    if (v == NULL || v[0] == '\0' || strcmp(v, "0") == 0) return 0;
    if (strcmp(v, "legacy") == 0) return 3;
    if (strcmp(v, "renderpass") == 0) return 2;
    if (strcmp(v, "khr") != 0 && strcmp(v, "1") != 0) gpuLog("vulkan: XG_VK_COMPAT=%s: taken as khr", v);
    return 1;
}

static void lacking(DeviceChoice* c, const char* what) {
    size_t n = strlen(c->lacks);
    snprintf(c->lacks + n, sizeof c->lacks - n, "%s%s", n ? ", " : "", what);
}

/* Whether the device is made to present to the window: it has a surface, or (Android: gvkInit) awaits one.
 * An awaited surface cannot be asked which queue families present to it, and on Android none need be: every
 * family of every device presents to any window there (Vulkan's own rule, so Android has no query of its own). */
static int presentsToWindow(void) {
    return vk.surface != VK_NULL_HANDLE || vk.surfaceLost;
}

static DeviceChoice rateDevice(VkPhysicalDevice pd) {
    DeviceChoice c = {0};
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(pd, &props);
    c.api = props.apiVersion;
    int forced = compatForced();
    if (props.apiVersion < VK_API_VERSION_1_1) {
        lacking(&c, "Vulkan 1.1");
        return c;
    }
    c.compat = props.apiVersion < VK_API_VERSION_1_3 || forced;
    /* XG_VK_NO_DEMOTE (a developer's switch): the device as one without the demotion to a helper invocation, its
     * discards ending the invocation (vk_compat.c), for tests on any GPU. */
    c.paths.terminate = envFlag("XG_VK_NO_DEMOTE");
    /* XG_VK_FAIL=unsuited: every device as one of 1.1 without R16_UINT storage images (the player's message,
     * xg-4w3us; the LG V20's Adreno 530). */
    if (vk.failTest & VK_FAIL_UNSUITED) {
        lacking(&c, "R16_UINT storage images");
        c.api = VK_API_VERSION_1_1;
        return c;
    }
    /* A device extension's features are asked for only when the device lists the extension (Vulkan's
     * rule for physical-device queries; the tile image query in createDevice does the same): the
     * Android 13 emulator's Vulkan aborts the whole emulator on a structure it does not know (xg-o1dx).
     * Below 1.3 that goes for 1.3's own features too: each is asked for by its extension's structure. */
    int hasInterlock = hasDeviceExtension(pd, VK_EXT_FRAGMENT_SHADER_INTERLOCK_EXTENSION_NAME);
    int core13 = props.apiVersion >= VK_API_VERSION_1_3;
    int hasSync2 = hasDeviceExtension(pd, VK_KHR_SYNCHRONIZATION_2_EXTENSION_NAME);
    int hasDynamic = hasDeviceExtension(pd, VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME) &&
                     (props.apiVersion >= VK_API_VERSION_1_2 ||
                      (hasDeviceExtension(pd, VK_KHR_DEPTH_STENCIL_RESOLVE_EXTENSION_NAME) &&
                       hasDeviceExtension(pd, VK_KHR_CREATE_RENDERPASS_2_EXTENSION_NAME)));
    int hasDemote = hasDeviceExtension(pd, VK_EXT_SHADER_DEMOTE_TO_HELPER_INVOCATION_EXTENSION_NAME);
    VkPhysicalDeviceFragmentShaderInterlockFeaturesEXT il = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADER_INTERLOCK_FEATURES_EXT};
    VkPhysicalDeviceVulkan13Features f13 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    VkPhysicalDeviceSynchronization2FeaturesKHR s2 = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES_KHR};
    VkPhysicalDeviceDynamicRenderingFeaturesKHR dr = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR};
    VkPhysicalDeviceShaderDemoteToHelperInvocationFeaturesEXT dm = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_DEMOTE_TO_HELPER_INVOCATION_FEATURES_EXT};
    VkPhysicalDeviceFeatures2 f2 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    int distrusted = 0;
    if (!c.compat) {
        f13.pNext = hasInterlock ? &il : NULL;
        f2.pNext = &f13;
        vkGetPhysicalDeviceFeatures2(pd, &f2);
        /* A driver that says 1.3 without 1.3's dynamic rendering or synchronization2 takes the ways of one
         * below 1.3, its safest: render passes and Vulkan 1.0's barriers. The Android 13 emulator's Vulkan
         * (SwiftShader through gfxstream) answers the 1.3 query without them but each feature's own structure
         * with them, and then aborts the whole emulator on synchronization2's and dynamic rendering's calls. */
        c.compat = distrusted = !f13.dynamicRendering || !f13.synchronization2;
    }
    if (c.compat) {
        void* chain = hasInterlock ? &il : NULL;
        if (core13 || hasSync2) s2.pNext = chain, chain = &s2;
        if (core13 || hasDynamic) dr.pNext = chain, chain = &dr;
        if (core13 || hasDemote) dm.pNext = chain, chain = &dm;
        f2.pNext = chain;
        vkGetPhysicalDeviceFeatures2(pd, &f2);
    }
    if (!f2.features.fragmentStoresAndAtomics) lacking(&c, "fragmentStoresAndAtomics");
    if (c.compat) {
        /* Its discard is SPIR-V 1.6's demotion to a helper invocation, the extension's in 1.3 (spirv_compat.c); a
         * driver without it (Qualcomm's older Vulkan 1.1 ones: the Galaxy S20's Adreno 650, xg-8tzb0) has
         * each discard end the invocation instead, which draws the same (spvCompatTerminate). */
        if (!dm.shaderDemoteToHelperInvocation) c.paths.terminate = 1;
        c.paths.sync2 = forced >= 3 || distrusted || !s2.synchronization2 ? GVK_COMPAT_LEGACY
                        : hasSync2                          ? GVK_COMPAT_KHR
                                                            : GVK_COMPAT_CORE;
        c.paths.rendering = forced >= 2 || distrusted || !dr.dynamicRendering ? GVK_COMPAT_EMULATED
                            : hasDynamic                       ? GVK_COMPAT_KHR
                                                               : GVK_COMPAT_CORE;
        c.paths.spirv13 = 1;
    }
    VkFormatProperties fp16, fp32;
    vkGetPhysicalDeviceFormatProperties(pd, VK_FORMAT_R16_UINT, &fp16);
    vkGetPhysicalDeviceFormatProperties(pd, VK_FORMAT_R32_UINT, &fp32);
    if (!(fp32.optimalTilingFeatures & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT)) lacking(&c, "R32_UINT storage images");
    if (!f2.features.shaderStorageImageExtendedFormats ||
        !(fp16.optimalTilingFeatures & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT) || envFlag("XG_VK_NO_R16UI")) {
        c.paths.noR16ui = 1;
    }
    if (props.limits.maxPerStageDescriptorStorageImages < 4 || props.limits.maxDescriptorSetStorageImages < 4) {
        lacking(&c, "4 storage images per stage");
    } else if ((c.paths.noR16ui && (props.limits.maxPerStageDescriptorStorageImages < 8 ||
                                    props.limits.maxDescriptorSetStorageImages < 8)) || envFlag("XG_VK_MIN_STORAGE")) {
        /* Only where R16_UINT storage images are missing too: a device that has them and still reports fewer than 8
         * per stage (Mesa's driver for the Raspberry Pi 4 and 5: 4) has always drawn with all of them bound, and keeps
         * the scene effects, smooth edges and Motion smoothing that this way leaves out. */
        c.paths.sampledReadonlyMask = (1u << 0) | (1u << 2) | (1u << 5) | (1u << 6) | (1u << 7);
    }
    if (presentsToWindow() && !hasDeviceExtension(pd, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) {
        lacking(&c, VK_KHR_SWAPCHAIN_EXTENSION_NAME);
    }
    if (c.lacks[0]) return c;
    uint32_t n = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(pd, &n, NULL);
    VkQueueFamilyProperties* qf = calloc(n, sizeof(*qf));
    vkGetPhysicalDeviceQueueFamilyProperties(pd, &n, qf);
    for (uint32_t i = 0; i < n && !c.usable; i++) {
        if (!(qf[i].queueFlags & VK_QUEUE_GRAPHICS_BIT)) {
            continue;
        }
        VkBool32 present = VK_TRUE;
        if (vk.surface != VK_NULL_HANDLE) {
            vkGetPhysicalDeviceSurfaceSupportKHR(pd, i, vk.surface, &present);
        }
        if (present) {
            c.usable = 1;
            c.family = i;
            c.queues = qf[i].queueCount;
        }
    }
    free(qf);
    if (!c.usable) {
        lacking(&c, vk.surface != VK_NULL_HANDLE ? "a graphics queue that can show the window" : "a graphics queue");
        return c;
    }
    c.interlock = hasInterlock && il.fragmentShaderPixelInterlock;
    /* A device of 1.3 before one that takes its calls another way. */
    c.score = (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 4
               : props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 2 : 1) * 2 + c.interlock +
              (props.apiVersion >= VK_API_VERSION_1_3 ? 16 : 0);
    return c;
}

static int sparseWideSupported;

/* ---- only the chosen device's driver (driverfilter.h, xg-auhu) ----------------- */

static int driversDropped; /* gvkDriversDropped */

int gvkDriversDropped(void) {
    return driversDropped;
}

#ifndef __ANDROID__ /* (one driver there, and no loader variables: driverNarrow) */
/* What tells a device from the others across two instances. */
typedef struct {
    uint32_t vendorID, deviceID, driverID;
    int gpu, haveUuid;
    uint8_t uuid[VK_UUID_SIZE];
    char name[VK_MAX_PHYSICAL_DEVICE_NAME_SIZE];
} DeviceIdentity;

static DeviceIdentity deviceIdentity(VkPhysicalDevice pd) {
    DeviceIdentity id;
    memset(&id, 0, sizeof id);
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(pd, &props);
    id.vendorID = props.vendorID;
    id.deviceID = props.deviceID;
    id.gpu = props.deviceType != VK_PHYSICAL_DEVICE_TYPE_CPU;
    memcpy(id.name, props.deviceName, sizeof id.name);
    /* Its driver and its UUID are Vulkan 1.2's to ask for (a device is asked only for what its version has:
     * rateDevice's note). */
    if (props.apiVersion >= VK_API_VERSION_1_2 && vkGetPhysicalDeviceProperties2 != NULL) {
        VkPhysicalDeviceDriverProperties driver = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
        VkPhysicalDeviceIDProperties ids = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES, .pNext = &driver};
        VkPhysicalDeviceProperties2 p2 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &ids};
        vkGetPhysicalDeviceProperties2(pd, &p2);
        id.driverID = (uint32_t)driver.driverID;
        id.haveUuid = 1;
        memcpy(id.uuid, ids.deviceUUID, sizeof id.uuid);
    }
    return id;
}

static int deviceSame(const DeviceIdentity* a, const DeviceIdentity* b) {
    return a->vendorID == b->vendorID && a->deviceID == b->deviceID && a->driverID == b->driverID &&
           a->haveUuid == b->haveUuid && memcmp(a->uuid, b->uuid, sizeof a->uuid) == 0 && strcmp(a->name, b->name) == 0;
}

/* A variable of the loader's, for it (the C library's environment, which it reads) and for SDL's copy. */
static void loaderEnv(const char* name, const char* value) {
#ifdef _WIN32
    _putenv_s(name, value != NULL ? value : "");
#else
    if (value != NULL) SDL_setenv_unsafe(name, value, 1);
    else SDL_unsetenv_unsafe(name);
#endif
    if (value != NULL) SDL_SetEnvironmentVariable(SDL_GetEnvironment(), name, value, true);
    else SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), name);
}

static void instanceDrop(void) {
    if (vk.instance == VK_NULL_HANDLE) return;
    if (vk.surface != VK_NULL_HANDLE) vkDestroySurfaceKHR(vk.instance, vk.surface, NULL);
    if (vk.messenger != VK_NULL_HANDLE) vkDestroyDebugUtilsMessengerEXT(vk.instance, vk.messenger, NULL);
    vkDestroyInstance(vk.instance, NULL);
    vk.surface = VK_NULL_HANDLE;
    vk.messenger = VK_NULL_HANDLE;
    vk.instance = VK_NULL_HANDLE;
}

/* The instance again as gvkInit made it, with a surface when the first had one, and the device `want` in it. */
static int instanceRemake(int surface, const DeviceIdentity* want, DeviceChoice* choice, int* otherGpus) {
    if (!createInstance(instanceSurfaceExtensions)) return 0;
    if (surface && !windowSurface(&vk.surface)) {
        vk.surface = VK_NULL_HANDLE;
        return 0;
    }
    uint32_t n = 0;
    vkEnumeratePhysicalDevices(vk.instance, &n, NULL);
    VkPhysicalDevice* pds = n != 0 ? calloc(n, sizeof(*pds)) : NULL;
    if (pds == NULL) return 0;
    vkEnumeratePhysicalDevices(vk.instance, &n, pds);
    int found = 0;
    *otherGpus = 0;
    for (uint32_t i = 0; i < n; i++) {
        DeviceIdentity id = deviceIdentity(pds[i]);
        if (!found && deviceSame(&id, want)) {
            DeviceChoice c = rateDevice(pds[i]);
            if (c.usable) {
                vk.physical = pds[i];
                *choice = c;
                found = 1;
            }
        } else if (id.gpu && id.driverID != want->driverID) {
            ++*otherGpus;
        }
    }
    free(pds);
    return found;
}

#endif

/* createDevice has chosen pds[best] of the first instance, which loaded every driver. Where that keeps
 * another GPU's driver open (driverfilter.h), the instance is made again with the loader told to load only
 * the chosen device's driver, and the same device is taken from it. The filter is tried, not trusted: when
 * the device is not there again, or not usable there, the instance is made a third time with every driver,
 * as before. The loader's variable is ours only while the instance is made: a child process and a later
 * instance see every driver. 1, or 0 when no instance could be made again at all.
 * XG_VK_ALL_DRIVERS=1: none of it. A player's own VK_LOADER_DRIVERS_* or VK_DRIVER_FILES is left alone. */
static int driverNarrow(const VkPhysicalDevice* pds, uint32_t n, uint32_t best, DeviceChoice* choice) {
    driversDropped = 0;
#ifdef __ANDROID__
    (void)pds; (void)n; (void)best; (void)choice;
    return 1; /* one driver, and no loader variables */
#else
    enum { MOST = 16 };
    if (n < 2 || n > MOST || envFlag("XG_VK_ALL_DRIVERS")) return 1;
    static const char* const theirs[] = {"VK_LOADER_DRIVERS_SELECT", "VK_LOADER_DRIVERS_DISABLE", "VK_DRIVER_FILES",
                                         "VK_ICD_FILENAMES"};
    for (size_t i = 0; i < sizeof theirs / sizeof theirs[0]; i++) {
        const char* set = SDL_getenv(theirs[i]);
        if (set != NULL && set[0] != '\0') return 1;
    }
    DriverFilterDevice devices[MOST];
    DeviceIdentity want = {0};
    for (uint32_t i = 0; i < n; i++) {
        DeviceIdentity id = deviceIdentity(pds[i]);
        devices[i] = (DriverFilterDevice){id.driverID, id.gpu};
        if (i == best) want = id;
    }
    int drops = driverFilterDrops(devices, (int)n, (int)best);
    if (drops == 0) return 1;
    const char* globs = driverFilterGlobs(want.driverID);
    const char* test = envTestText("XG_TEST_VK_DRIVER_GLOBS"); /* a filter that finds no such driver: the way back */
    if (test != NULL) globs = test;
    int surface = vk.surface != VK_NULL_HANDLE;
    for (int pass = 0; pass < 2; pass++) { /* 0: the chosen device's driver alone; 1: every driver again */
        int others = 0;
        instanceDrop();
        if (pass == 0) loaderEnv("VK_LOADER_DRIVERS_SELECT", globs);
        int ok = instanceRemake(surface, &want, choice, &others);
        if (pass == 0) loaderEnv("VK_LOADER_DRIVERS_SELECT", NULL);
        if (!ok) continue;
        if (pass == 0 && others == 0) {
            driversDropped = drops;
            gpuLog("vulkan: only this device's driver stays loaded (%d other GPU%s left to %s)", drops,
                   drops == 1 ? "" : "s", drops == 1 ? "itself" : "themselves");
        } else if (pass == 0) {
            gpuLog("vulkan: the loader keeps every driver (it has no driver filter)");
        } else {
            gpuLog("vulkan: the device was not found again with its driver alone (%s); every driver kept", globs);
        }
        return 1;
    }
    gpuLog("vulkan: no instance could be made again");
    return 0;
#endif
}

/* Below 1.3 (vk_compat.c): the extensions its 1.3 calls are made through. */
static void compatExtensions(const DeviceChoice* c, const char** exts, uint32_t* count) {
    if (!c->compat) return;
    if (c->paths.sync2 == GVK_COMPAT_KHR) exts[(*count)++] = VK_KHR_SYNCHRONIZATION_2_EXTENSION_NAME;
    if (c->paths.rendering == GVK_COMPAT_KHR) {
        exts[(*count)++] = VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME;
        if (c->api < VK_API_VERSION_1_2) {
            exts[(*count)++] = VK_KHR_DEPTH_STENCIL_RESOLVE_EXTENSION_NAME;
            exts[(*count)++] = VK_KHR_CREATE_RENDERPASS_2_EXTENSION_NAME;
        }
    }
    if (c->api < VK_API_VERSION_1_3 && !c->paths.terminate) {
        exts[(*count)++] = VK_EXT_SHADER_DEMOTE_TO_HELPER_INVOCATION_EXTENSION_NAME;
    }
}

/* ... and its features: the demotion where it has it, synchronization2 and dynamic rendering where it takes them,
 * then the optional ones (tail: interlock, present timing). */
static void compatFeatures(const DeviceChoice* c, VkPhysicalDeviceFeatures2* f2, void* tail,
                           VkPhysicalDeviceSynchronization2FeaturesKHR* s2,
                           VkPhysicalDeviceDynamicRenderingFeaturesKHR* dr,
                           VkPhysicalDeviceShaderDemoteToHelperInvocationFeaturesEXT* dm) {
    void* chain = tail;
    if (c->paths.sync2 != GVK_COMPAT_LEGACY) s2->pNext = chain, chain = s2;
    if (c->paths.rendering != GVK_COMPAT_EMULATED) dr->pNext = chain, chain = dr;
    if (!c->paths.terminate) dm->pNext = chain, chain = dm;
    f2->pNext = chain;
}

static void hiPreInit(int headless);

static int createDevice(int headless) {
    uint32_t n = 0;
    vkEnumeratePhysicalDevices(vk.instance, &n, NULL);
    if (n == 0) {
        gpuLog("vulkan: no devices");
        failSay(GPU_FAIL_NO_DEVICE, "", 0, "");
        return 0;
    }
    VkPhysicalDevice* pds = calloc(n, sizeof(*pds));
    vkEnumeratePhysicalDevices(vk.instance, &n, pds);
    /* XG_VK_DEVICE: a device's number, or part of its name ("intel",
     * "nvidia"; the first usable one that has it). A name used to count as
     * device 0 (atoi), so "XG_VK_DEVICE=Intel" ran on the NVIDIA GPU here
     * unnoticed (xg-htn.35.74). A device asked for and not found is an error,
     * never another device. */
    const char* pick = envText("XG_VK_DEVICE");
    int pickNumber = pick != NULL && strspn(pick, "0123456789") == strlen(pick);
    int best = -1, unsuitedFrom = -1, unsuitedCpu = 0;
    DeviceChoice bestChoice = {0};
    for (uint32_t i = 0; i < n; i++) {
        DeviceChoice c = rateDevice(pds[i]);
        VkPhysicalDeviceProperties props;
        vkGetPhysicalDeviceProperties(pds[i], &props);
        gpuLog("vulkan: device %u: %s, Vulkan %u.%u%s%s%s%s", i, props.deviceName, VK_API_VERSION_MAJOR(props.apiVersion),
               VK_API_VERSION_MINOR(props.apiVersion), c.usable ? "" : " (unusable: lacks ", c.usable ? "" : c.lacks,
               c.usable ? "" : ")", c.interlock ? " (interlock)" : "");
        if (!c.usable) {
            /* What the player is told when none is usable: a GPU's before a software renderer's. */
            if (unsuitedFrom < 0 || (unsuitedCpu && props.deviceType != VK_PHYSICAL_DEVICE_TYPE_CPU)) {
                unsuitedFrom = (int)i;
                unsuitedCpu = props.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU;
                failSay(GPU_FAIL_UNSUITED, props.deviceName, c.api, c.lacks);
            }
            continue;
        }
        int picked = pick == NULL ? c.score > bestChoice.score
                     : pickNumber ? (uint32_t)atoi(pick) == i
                                  : best < 0 && SDL_strcasestr(props.deviceName, pick) != NULL;
        if (picked) {
            best = (int)i;
            bestChoice = c;
        }
    }
    if (best < 0) {
        free(pds);
        if (pick != NULL) {
            gpuLog("vulkan: XG_VK_DEVICE=%s: no usable device of that %s", pick, pickNumber ? "number" : "name");
            char named[96];
            snprintf(named, sizeof named, "XG_VK_DEVICE=%s", pick);
            if (unsuitedFrom < 0) failSay(GPU_FAIL_NO_DEVICE, "", 0, named);
        } else {
            gpuLog("vulkan: no usable device (needs Vulkan 1.1 with fragmentStoresAndAtomics and "
                   "R32_UINT storage images)");
        }
        return 0;
    }
    vk.physical = pds[best];
    int narrowed = driverNarrow(pds, n, (uint32_t)best, &bestChoice); /* (the instance and vk.physical may be new ones) */
    free(pds);
    if (!narrowed) {
        failSay(GPU_FAIL_REFUSED, "", 0, "vkCreateInstance");
        return 0;
    }
    /* The device is known: a start that dies from here to its second picture leaves the safe start's marker
     * (vk_safestart.c), and this start takes the level the last one's left it. */
    safeStartBegin(headless);
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(vk.physical, &props);
    selectedDeviceType = props.deviceType;
    int dxtPass = 0;
    vk.noAnisotropy = 0;
#ifdef __ANDROID__
    /* A system update can change the driver without changing the GPU or Vulkan API.
     * Keep the vendor's raw version and log it even if device creation fails. */
    gpuLog("vulkan: driver 0x%08x for %s", (unsigned)props.driverVersion, props.deviceName);
    dxtPass = dxtRenderPassDefault(&props, bestChoice.compat, bestChoice.interlock,
                                   envText("XG_VK_COMPAT"), envFlag("XG_VK_TILE_IMAGE"),
                                   envFlag("XG_VK_TILE_NATIVE_ONLY"));
    /* On PowerVR DXT-48-1536, anisotropic filtering fills RES_MIP_WORDS in
     * battle and forces mid-frame span submissions that drop geometry and
     * flicker scenes. Keep the player's setting intact, but run without it. */
    vk.noAnisotropy = props.vendorID == 0x1010 && props.deviceID == 0x71061212;
    if (vk.noAnisotropy) {
        gpuLog("vulkan: anisotropic filtering off on PowerVR DXT-48-1536");
    }
#endif
    vk.queueFamily = bestChoice.family;
    vk.interlock = bestChoice.interlock && !envFlag("XG_VK_NO_INTERLOCK") && vk.safeLevel < 2;
    vkGetPhysicalDeviceMemoryProperties(vk.physical, &vk.memProps);
    vk.memoryBudget = vkGetPhysicalDeviceMemoryProperties2 != NULL && !envFlag("XG_VK_NO_MEMORY_BUDGET") &&
                      hasDeviceExtension(vk.physical, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME) && vk.safeLevel < 2;

    /* A second queue where there is one: stall reports read VRAM through it
     * from another thread (gvkRescueRead). */
    float priorities[4] = {1.0f, 0.0f, 1.0f, 1.0f};
    VkDeviceQueueCreateInfo qi = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qi.queueFamilyIndex = vk.queueFamily;
    qi.queueCount = bestChoice.queues >= 4 ? 4 : bestChoice.queues >= 3 ? 3 : bestChoice.queues >= 2 ? 2 : 1;
    if (vk.safeLevel >= 2) qi.queueCount = 1;
    qi.pQueuePriorities = priorities;

    VkPhysicalDeviceFragmentShaderInterlockFeaturesEXT il = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADER_INTERLOCK_FEATURES_EXT};
    il.fragmentShaderPixelInterlock = VK_TRUE;
    VkPhysicalDeviceVulkan13Features f13 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    f13.dynamicRendering = VK_TRUE;
    f13.synchronization2 = VK_TRUE;
    /* Every Vulkan 1.3 device has it, and glslang makes a GLSL discard a demotion to a
     * helper invocation when it targets SPIR-V 1.6: any shader's discard stays valid
     * (the tile passes', the overlays'). Not with XG_VK_NO_DEMOTE: the discards end the
     * invocation (vk_compat.c). */
    f13.shaderDemoteToHelperInvocation = !bestChoice.paths.terminate;
    f13.pNext = vk.interlock ? &il : NULL;
    /* Without interlock, a tile-based GPU can still order a pixel's reads
     * and writes by primitive: VK_EXT_shader_tile_image reads the colour
     * attachment from tile memory. Taken only where the driver says those
     * coherent reads are native (shaderTileImageCoherentReadAccelerated;
     * XG_VK_TILE_IMAGE=1 takes them anyway) and VRAM's format can be an
     * attachment. XG_VK_NO_TILE_IMAGE=1 leaves it. */
    VkPhysicalDeviceShaderTileImageFeaturesEXT tile = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_TILE_IMAGE_FEATURES_EXT};
    const char* roaaAsk = envText("XG_VK_TILE_ROAA");
    int forceRoaa = roaaAsk != NULL && envFlagOf(roaaAsk);
    int allowRoaa = roaaAsk == NULL || forceRoaa;
    vk.tileImage = 0;
    vk.tileRoaa = 0;
    if (!vk.interlock && !bestChoice.compat && !bestChoice.paths.terminate &&
        !bestChoice.paths.noR16ui && !bestChoice.paths.sampledReadonlyMask &&
        !envFlag("XG_VK_NO_TILE_IMAGE") && !forceRoaa &&
        vk.safeLevel < 1 &&
        vkGetPhysicalDeviceProperties2 != NULL && hasDeviceExtension(vk.physical, VK_EXT_SHADER_TILE_IMAGE_EXTENSION_NAME)) {
        VkPhysicalDeviceVulkan13Features have13 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
        have13.pNext = &tile;
        VkPhysicalDeviceFeatures2 query = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &have13};
        vkGetPhysicalDeviceFeatures2(vk.physical, &query);
        VkPhysicalDeviceShaderTileImagePropertiesEXT tp = {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_TILE_IMAGE_PROPERTIES_EXT};
        VkPhysicalDeviceProperties2 p2 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &tp};
        vkGetPhysicalDeviceProperties2(vk.physical, &p2);
        VkFormatProperties fp;
        vkGetPhysicalDeviceFormatProperties(vk.physical, VK_FORMAT_R16_UINT, &fp);
        /* The shader's discard is SPIR-V 1.6's demotion to a helper invocation. */
        vk.tileImage = tile.shaderTileImageColorReadAccess && have13.shaderDemoteToHelperInvocation &&
                       (tp.shaderTileImageCoherentReadAccelerated || envFlag("XG_VK_TILE_IMAGE")) &&
                       (fp.optimalTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT) != 0;
        tile.pNext = NULL;
        tile.shaderTileImageDepthReadAccess = tile.shaderTileImageStencilReadAccess = VK_FALSE;
        if (vk.tileImage) { /* (the demotion its discard needs is on for every device, above) */
            tile.pNext = (void*)f13.pNext;
            f13.pNext = &tile;
        }
    }
#ifdef VK_EXT_rasterization_order_attachment_access
    const char* roaaExt = NULL;
    VkPhysicalDeviceRasterizationOrderAttachmentAccessFeaturesEXT roaaFeat = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RASTERIZATION_ORDER_ATTACHMENT_ACCESS_FEATURES_EXT};
    if (allowRoaa && !vk.interlock && !vk.tileImage && !bestChoice.compat && !bestChoice.paths.terminate &&
        !bestChoice.paths.noR16ui && !bestChoice.paths.sampledReadonlyMask &&
        !envFlag("XG_VK_NO_TILE_IMAGE") && vk.safeLevel < 1 && vkGetPhysicalDeviceProperties2 != NULL) {
        if (hasDeviceExtension(vk.physical, VK_EXT_RASTERIZATION_ORDER_ATTACHMENT_ACCESS_EXTENSION_NAME))
            roaaExt = VK_EXT_RASTERIZATION_ORDER_ATTACHMENT_ACCESS_EXTENSION_NAME;
        else if (hasDeviceExtension(vk.physical, VK_ARM_RASTERIZATION_ORDER_ATTACHMENT_ACCESS_EXTENSION_NAME))
            roaaExt = VK_ARM_RASTERIZATION_ORDER_ATTACHMENT_ACCESS_EXTENSION_NAME;
        if (roaaExt != NULL) {
            VkPhysicalDeviceVulkan13Features have13 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
            have13.pNext = &roaaFeat;
            VkPhysicalDeviceFeatures2 query = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &have13};
            vkGetPhysicalDeviceFeatures2(vk.physical, &query);
            VkFormatProperties fp16, fp32;
            vkGetPhysicalDeviceFormatProperties(vk.physical, VK_FORMAT_R16_UINT, &fp16);
            vkGetPhysicalDeviceFormatProperties(vk.physical, VK_FORMAT_R32_UINT, &fp32);
            vk.tileRoaa = roaaFeat.rasterizationOrderColorAttachmentAccess && have13.shaderDemoteToHelperInvocation &&
                          (fp16.optimalTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT) != 0 &&
                          (fp32.optimalTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT) != 0;
            roaaFeat.pNext = NULL;
            roaaFeat.rasterizationOrderDepthAttachmentAccess = VK_FALSE;
            roaaFeat.rasterizationOrderStencilAttachmentAccess = VK_FALSE;
            if (vk.tileRoaa) {
                roaaFeat.pNext = (void*)f13.pNext;
                f13.pNext = &roaaFeat;
            }
        }
    }
#endif
    VkPhysicalDeviceFeatures2 f2 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    f2.pNext = &f13;
    f2.features.fragmentStoresAndAtomics = VK_TRUE;
    f2.features.shaderStorageImageExtendedFormats = bestChoice.paths.noR16ui ? VK_FALSE : VK_TRUE;
    sparseWideSupported = 0;
    if (!envFlag("XG_VK_NO_SPARSE_WIDE") && !tileAny() && vk.safeLevel < 1) {
        VkPhysicalDeviceFeatures2 sparse = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
        VkPhysicalDeviceProperties props;
        vkGetPhysicalDeviceFeatures2(vk.physical, &sparse);
        vkGetPhysicalDeviceProperties(vk.physical, &props);
        uint32_t count = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(vk.physical, &count, NULL);
        VkQueueFamilyProperties *queues = calloc(count, sizeof(*queues));
        if (queues) {
            vkGetPhysicalDeviceQueueFamilyProperties(vk.physical, &count, queues);
            sparseWideSupported = sparse.features.sparseBinding && sparse.features.sparseResidencyImage2D &&
                props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU &&
                props.sparseProperties.residencyNonResidentStrict && (queues[vk.queueFamily].queueFlags & VK_QUEUE_SPARSE_BINDING_BIT);
            free(queues);
        }
        f2.features.sparseBinding = f2.features.sparseResidencyImage2D = sparseWideSupported;
    }

#if defined(VK_EXT_present_timing) && defined(VK_KHR_present_id2)
    timingEnabled=0;
    VkPhysicalDevicePresentTimingFeaturesEXT tf={.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_TIMING_FEATURES_EXT};
    VkPhysicalDevicePresentId2FeaturesKHR idf={.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_2_FEATURES_KHR,.pNext=&tf};
    if(envText("XG_PRESENT_TIMING_LOG") && vk.surface && vk.safeLevel < 1 && hasDeviceExtension(vk.physical,VK_EXT_PRESENT_TIMING_EXTENSION_NAME) &&
        hasDeviceExtension(vk.physical,VK_KHR_PRESENT_ID_2_EXTENSION_NAME) && hasDeviceExtension(vk.physical,VK_KHR_CALIBRATED_TIMESTAMPS_EXTENSION_NAME)) {
        VkPhysicalDeviceFeatures2 query={.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,.pNext=&idf};vkGetPhysicalDeviceFeatures2(vk.physical,&query);
        timingEnabled=tf.presentTiming&&idf.presentId2;
        tf.presentAtAbsoluteTime=tf.presentAtRelativeTime=0;
        if(timingEnabled){tf.pNext=f13.pNext;f13.pNext=&idf;}
    }
#endif
    /* The driver's report of a lost device (VK_EXT_device_fault, xg-08inj; deviceLost writes it): only where the
     * device lists the extension and offers deviceFault; its vendor binary is not asked for. A safe start takes it
     * too: a start after a lost one is where a report is wanted. */
    vk.deviceFault = 0;
#ifdef VK_EXT_device_fault
    vk.getDeviceFault = NULL;
    VkPhysicalDeviceFaultFeaturesEXT fault = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FAULT_FEATURES_EXT};
    if (hasDeviceExtension(vk.physical, VK_EXT_DEVICE_FAULT_EXTENSION_NAME)) {
        VkPhysicalDeviceFeatures2 query = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &fault};
        vkGetPhysicalDeviceFeatures2(vk.physical, &query);
        vk.deviceFault = fault.deviceFault == VK_TRUE;
        fault.pNext = NULL;
        fault.deviceFaultVendorBinary = VK_FALSE;
        if (vk.deviceFault) { /* (at the optional chain's head: below 1.3 it is the tail, compatFeatures) */
            fault.pNext = (void*)f13.pNext;
            f13.pNext = &fault;
        }
    }
#endif
    const char* exts[16];
    uint32_t extCount = 0;
    if (presentsToWindow()) {
        exts[extCount++] = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
    }
    compatExtensions(&bestChoice, exts, &extCount);
    if (vk.interlock) {
        exts[extCount++] = VK_EXT_FRAGMENT_SHADER_INTERLOCK_EXTENSION_NAME;
    }
    if (vk.tileImage) {
        exts[extCount++] = VK_EXT_SHADER_TILE_IMAGE_EXTENSION_NAME;
    }
#ifdef VK_EXT_rasterization_order_attachment_access
    if (vk.tileRoaa && roaaExt != NULL) {
        exts[extCount++] = roaaExt;
    }
#endif
    if (vk.memoryBudget) {
        exts[extCount++] = VK_EXT_MEMORY_BUDGET_EXTENSION_NAME;
    }
#if defined(VK_EXT_present_timing) && defined(VK_KHR_present_id2)
    if(timingEnabled) {
        exts[extCount++]=VK_EXT_PRESENT_TIMING_EXTENSION_NAME;
        exts[extCount++]=VK_KHR_PRESENT_ID_2_EXTENSION_NAME;
        exts[extCount++]=VK_KHR_CALIBRATED_TIMESTAMPS_EXTENSION_NAME;
    }
#endif
#ifdef VK_EXT_device_fault
    if (vk.deviceFault) {
        exts[extCount++] = VK_EXT_DEVICE_FAULT_EXTENSION_NAME;
    }
#endif
    vk.copyFamily=vk.queueFamily;
    uint32_t familyCount=0;vkGetPhysicalDeviceQueueFamilyProperties(vk.physical,&familyCount,NULL);
    VkQueueFamilyProperties* families=calloc(familyCount,sizeof(*families));
    vkGetPhysicalDeviceQueueFamilyProperties(vk.physical,&familyCount,families);
    for(uint32_t i=0;i<familyCount;i++) if((families[i].queueFlags&VK_QUEUE_TRANSFER_BIT) &&
        !(families[i].queueFlags&(VK_QUEUE_GRAPHICS_BIT|VK_QUEUE_COMPUTE_BIT))) { vk.copyFamily=i;break; }
    if(vk.safeLevel>=2)vk.copyFamily=vk.queueFamily;
    VkBool32 transferPresent=VK_FALSE;
    if(vk.copyFamily!=vk.queueFamily && families[vk.copyFamily].queueCount>=2) {
        if(vk.surface) vkGetPhysicalDeviceSurfaceSupportKHR(vk.physical,vk.copyFamily,vk.surface,&transferPresent);
        else transferPresent=vk.surfaceLost?VK_TRUE:VK_FALSE; /* an awaited surface (presentsToWindow) */
    }
    free(families);
    float transferPriorities[2]={1,1};
    VkDeviceQueueCreateInfo queues[2]={qi,{.sType=VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
        .queueFamilyIndex=vk.copyFamily,.queueCount=transferPresent?2:1,.pQueuePriorities=transferPriorities}};
    /* Below 1.3 (vk_compat.c): 1.3's features by their extensions' structures, before the optional ones. */
    VkPhysicalDeviceSynchronization2FeaturesKHR s2 = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES_KHR, .synchronization2 = VK_TRUE};
    VkPhysicalDeviceDynamicRenderingFeaturesKHR dr = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR, .dynamicRendering = VK_TRUE};
    VkPhysicalDeviceShaderDemoteToHelperInvocationFeaturesEXT dm = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_DEMOTE_TO_HELPER_INVOCATION_FEATURES_EXT,
        .shaderDemoteToHelperInvocation = VK_TRUE};
    if (bestChoice.compat) compatFeatures(&bestChoice, &f2, f13.pNext, &s2, &dr, &dm);
    /* Robust buffer access on ARM's Mali driver (vendor 0x13B5), where the device has it: there a read of
     * ours outside a buffer faults, and the device is lost. The Pixel 9 and 10a's Mali-G715 lost it at the
     * setup screen's third picture at every start, from the present shader's reads before its span buffer
     * (present.frag spanWord, xg-6av1o, GitHub #16; Firebase Test Lab, Android 16); that is fixed, and this
     * stays on there for the rest of the game, which Test Lab cannot play (it has no disc). Robust image
     * access is not needed there: buffer access alone kept the menu up. Other GPUs drop such a write and
     * read whatever is there. XG_VK_ROBUST=1 asks for buffer and image access on any GPU, 0 for neither,
     * buffer or image for that one alone. */
    {
        const char* asked = envText("XG_VK_ROBUST");
        VkPhysicalDeviceProperties rp;
        vkGetPhysicalDeviceProperties(vk.physical, &rp);
        int buffers = asked == NULL ? rp.vendorID == 0x13B5 : envWord(asked, "buffer") || (!envWord(asked, "image") && envFlagOf(asked));
        int images = asked == NULL ? 0 : envWord(asked, "image") || (!envWord(asked, "buffer") && envFlagOf(asked));
        if (buffers || images) {
            VkPhysicalDeviceVulkan13Features q13 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
            VkPhysicalDeviceFeatures2 q = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
                                           .pNext = bestChoice.compat ? NULL : &q13};
            vkGetPhysicalDeviceFeatures2(vk.physical, &q);
            f2.features.robustBufferAccess = buffers && q.features.robustBufferAccess;
            if (!bestChoice.compat) f13.robustImageAccess = images && q13.robustImageAccess;
            gpuLog("vulkan: robust buffer access %s, robust image access %s (%s)",
                   f2.features.robustBufferAccess ? "on" : buffers ? "not offered" : "off",
                   f13.robustImageAccess ? "on" : !images ? "off" : bestChoice.compat ? "not asked below Vulkan 1.3"
                                                                                       : "not offered",
                   asked != NULL ? "XG_VK_ROBUST" : "Mali: xg-6av1o");
        }
    }
    VkDeviceCreateInfo di = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    di.pNext = &f2;
    di.queueCreateInfoCount = vk.copyFamily==vk.queueFamily?1:2;
    di.pQueueCreateInfos = queues;
    di.enabledExtensionCount = extCount;
    di.ppEnabledExtensionNames = exts;
    /* XG_VK_FAIL=device acts out a refusal of the first try. Refused, the device is asked for again once, without
     * anything optional: one queue, and of the extensions the swapchain's alone. */
    VkResult r = vk.failTest & VK_FAIL_DEVICE ? VK_ERROR_INITIALIZATION_FAILED
                                              : vkCreateDevice(vk.physical, &di, NULL, &vk.device);
    if (r != VK_SUCCESS) {
        char optional[160] = "";
        size_t n = 0;
#define DEVICE_OPTIONAL(on, name) \
        if (on) n += (size_t)snprintf(optional + n, sizeof optional - n, "%s%s", n ? ", " : "", name)
        DEVICE_OPTIONAL(vk.interlock, "interlock");
        DEVICE_OPTIONAL(vk.tileImage, "tile image");
        DEVICE_OPTIONAL(vk.tileRoaa, "rasterization order attachment access");
        DEVICE_OPTIONAL(sparseWideSupported, "sparse images");
        DEVICE_OPTIONAL(vk.memoryBudget, "the memory budget");
#if defined(VK_EXT_present_timing) && defined(VK_KHR_present_id2)
        DEVICE_OPTIONAL(timingEnabled, "present timing");
#endif
        DEVICE_OPTIONAL(vk.deviceFault, "device fault reports");
        DEVICE_OPTIONAL(qi.queueCount > 1 || di.queueCreateInfoCount > 1, "the extra queues");
#undef DEVICE_OPTIONAL
        gpuLog("vulkan: vkCreateDevice failed (VkResult %d): %s off; asking again without them", (int)r,
               n ? optional : "nothing optional to leave");
        vk.interlock = vk.tileImage = vk.tileRoaa = vk.memoryBudget = vk.deviceFault = 0;
        sparseWideSupported = 0;
#if defined(VK_EXT_present_timing) && defined(VK_KHR_present_id2)
        timingEnabled = 0;
#endif
        f13.pNext = NULL;
        if (bestChoice.compat) compatFeatures(&bestChoice, &f2, NULL, &s2, &dr, &dm);
        f2.features.sparseBinding = f2.features.sparseResidencyImage2D = VK_FALSE;
        extCount = 0;
        if (presentsToWindow()) exts[extCount++] = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
        compatExtensions(&bestChoice, exts, &extCount);
        di.enabledExtensionCount = extCount;
        qi.queueCount = 1;
        queues[0] = qi;
        di.queueCreateInfoCount = 1;
        vk.copyFamily = vk.queueFamily;
        transferPresent = VK_FALSE;
        vk.device = VK_NULL_HANDLE;
        r = vkCreateDevice(vk.physical, &di, NULL, &vk.device);
    }
    if (r != VK_SUCCESS) {
        gpuLog("vulkan: vkCreateDevice failed (%d)", (int)r);
        VkPhysicalDeviceProperties props;
        vkGetPhysicalDeviceProperties(vk.physical, &props);
        failSay(GPU_FAIL_REFUSED, props.deviceName, props.apiVersion, "vkCreateDevice");
        return 0;
    }
    /* Its 1.3 calls as it takes them (all its own on a device of 1.3: nothing wrapped). */
    GvkCompatPaths paths = bestChoice.compat ? bestChoice.paths
                                             : (GvkCompatPaths){GVK_COMPAT_CORE, GVK_COMPAT_CORE, 0,
                                                                bestChoice.paths.terminate,
                                                                bestChoice.paths.noR16ui,
                                                                bestChoice.paths.sampledReadonlyMask};
    vk.vram32 = bestChoice.paths.noR16ui;
    vk.storageLimit4 = bestChoice.paths.sampledReadonlyMask != 0;
    /* Adreno 5xx Vulkan 1.1 drivers (measured on LG V20 Adreno 530, V@328.0 / 0x80148000):
     * ordered lists have intermittent zero-write failures in gputest (641 failures) and add
     * 19.3 s of cold pipeline compilation plus a 48 MiB arena, whereas exact split batches
     * pass gputest 820,120/820,120 (0 failures) and compile in 11.3 s. Still overridable via
     * XG_GPU_ORDERED_BATCHES=1 (or GPU_ORDERING_FALLBACK). */
    vk.splitDefault = 0;
#ifdef __ANDROID__
    if (props.vendorID == 0x5143 && strncmp(props.deviceName, "Adreno (TM) 5", 13) == 0) {
        vk.splitDefault = 1;
        gpuLog("vulkan: exact split batches on %s by default (XG_GPU_ORDERED_BATCHES=1 for ordered lists)",
               props.deviceName);
    }
#endif
    if (dxtPass) {
        paths.rendering = GVK_COMPAT_EMULATED;
        gpuLog("vulkan: render passes on PowerVR DXT-48-1536 by default (XG_VK_COMPAT=0 for dynamic rendering)");
    }
    if (!gvkCompatBegin(vk.device, vk.physical, &paths)) {
        VkPhysicalDeviceProperties props;
        vkGetPhysicalDeviceProperties(vk.physical, &props);
        failSay(GPU_FAIL_REFUSED, props.deviceName, props.apiVersion, "vkGetDeviceProcAddr");
        PFN_vkDestroyDevice destroy = (PFN_vkDestroyDevice)vkGetDeviceProcAddr(vk.device, "vkDestroyDevice");
        if (destroy != NULL) destroy(vk.device, NULL); /* (its functions are not loaded yet) */
        vk.device = VK_NULL_HANDLE;
        return 0;
    }
    hiPreInit(headless);
#define VK_LOAD_DEVICE(name) name = (PFN_##name)gvkCompatDeviceProcAddr(vk.device, #name);
    VK_DEVICE_FUNCS(VK_LOAD_DEVICE)
    /* Coherent tile reads use single-sample colour attachments and require
     * dynamic rendering. Keep every other DXT pass (including MSAA) on the
     * render-pass workaround. Large targets can fail at command end on this
     * driver, so use the ordered fallback above the tested 2x scale. */
    if (vk.tileImage && dxtPass) {
        vk.tileCreate = (PFN_vkCreateGraphicsPipelines)vkGetDeviceProcAddr(vk.device, "vkCreateGraphicsPipelines");
        vk.tileBegin = (PFN_vkCmdBeginRendering)vkGetDeviceProcAddr(vk.device, "vkCmdBeginRendering");
        vk.tileEnd = (PFN_vkCmdEndRendering)vkGetDeviceProcAddr(vk.device, "vkCmdEndRendering");
        if (!vk.tileCreate || !vk.tileBegin || !vk.tileEnd) vk.tileImage = 0;
        else vk.tileMaxScale = 2;
    }
#if defined(VK_EXT_present_timing) && defined(VK_KHR_present_id2)
    presentTimingLoad();
#endif
#ifdef VK_EXT_device_fault
    if (vk.deviceFault) {
        vk.getDeviceFault = (PFN_vkGetDeviceFaultInfoEXT)gvkCompatDeviceProcAddr(vk.device, "vkGetDeviceFaultInfoEXT");
        vk.deviceFault = vk.getDeviceFault != NULL;
    }
#endif
    vkGetDeviceQueue(vk.device, vk.queueFamily, 0, &vk.queue);
    if (qi.queueCount >= 3) vkGetDeviceQueue(vk.device, vk.queueFamily, 2, &vk.presentQueue);
    vk.graphicsPresentQueue = qi.queueCount >= 3 && !transferPresent;
    if(vk.copyFamily!=vk.queueFamily) {
        vkGetDeviceQueue(vk.device,vk.copyFamily,0,&vk.copyQueue);
        if(transferPresent)vkGetDeviceQueue(vk.device,vk.copyFamily,1,&vk.presentQueue);
    } else if (qi.queueCount >= 4) vkGetDeviceQueue(vk.device, vk.queueFamily, 3, &vk.copyQueue);
    gpuLog("vulkan: graphics family %u (%u queues), copy family %u, transfer presentation %d",vk.queueFamily,qi.queueCount,vk.copyFamily,transferPresent);
    if (qi.queueCount >= 2) {
        vkGetDeviceQueue(vk.device, vk.queueFamily, 1, &vk.rescueQueue);
    }
#ifdef _WIN32
    vk.radeonFifoCopy = props.vendorID == 0x1002 && transferPresent;
    vk.radeonFifoWindowed = vk.radeonFifoCopy && envFlagOr("XG_VK_FIFO_WINDOW", 1);
#endif
    /* On NVIDIA 620.85.02, repeated scene dispatches triggered driver work
     * that could block a copy or queue submit for 100 ms (xg-rcrqw).
     * SIMULTANEOUS_USE avoided that work. We still submit each recording
     * once and wait for its fence before resetting it. */
    int nvidiaLinux = 0, intelMesa = 0;
#if defined(__linux__) && !defined(__ANDROID__)
    if (props.vendorID == 0x10de && vk.safeLevel == 0)
        nvidiaLinux = deviceIdentity(vk.physical).driverID == VK_DRIVER_ID_NVIDIA_PROPRIETARY;
    /* UHD 770 (xg-jwndy). Prepare the capture and first field together.
     * Starting the image worker during the transition can leave the game
     * thread waiting on a driver memory lock while recording a copy. */
    if (props.vendorID == 0x8086 && props.deviceID == 0x4680 && vk.safeLevel == 0 &&
        props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU)
        intelMesa = deviceIdentity(vk.physical).driverID == VK_DRIVER_ID_INTEL_OPEN_SOURCE_MESA;
    vk.mesaUhd770 = intelMesa;
    if (props.vendorID == 0x8086)
        vk.intelMesa = deviceIdentity(vk.physical).driverID == VK_DRIVER_ID_INTEL_OPEN_SOURCE_MESA;
    if (props.vendorID == 0x1002 && vk.safeLevel == 0 && deviceIdentity(vk.physical).driverID == VK_DRIVER_ID_MESA_RADV) {
        const char* driver = SDL_GetCurrentVideoDriver();
        vk.radvWayland = driver && !SDL_strcmp(driver, "wayland");
        /* RX 550 and RX 580 benefit from native priority draws. */
        vk.env.polaris = props.deviceID == 0x699f || props.deviceID == 0x67df;
    }
    /* The drivers on which both hi-res copies were compared, pixel by pixel (HiTwin, framesharetest). Mesa's software
     * driver has interlock too, but rounds an edge that passes through a sample point otherwise in one copy than in the
     * other. Not compared on Windows. */
    vk.twinDraws = nvidiaLinux || (vk.intelMesa && vk.safeLevel == 0);
#elif defined(_WIN32)
    /* Wine exposes the host driver. On the UHD 770 even small first-use
     * allocations stalled a scene change for hundreds of ms (xg-2eq5x). */
    if (props.vendorID == 0x8086 && props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU && vk.safeLevel == 0)
        intelMesa = deviceIdentity(vk.physical).driverID == VK_DRIVER_ID_INTEL_OPEN_SOURCE_MESA;
    vk.intelMesa = intelMesa;
#endif
    vk.sceneFrameUsage = envFlagOr("XG_VK_SIMULTANEOUS_USE", nvidiaLinux)
                             ? VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT
                             : VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vk.recycleWide = envFlagOr("XG_VK_RECYCLE_WIDE", nvidiaLinux);
    vk.earlyCapture = envFlagOr("XG_VK_EARLY_CAPTURE", nvidiaLinux || intelMesa);
    vk.earlyStash = envFlagOr("XG_VK_EARLY_STASH", nvidiaLinux);
    vk.prepareScene = intelMesa && vk.earlyCapture;
    vk.moveUp = intelMesa;
    vk.splitCapture = envFlagOr("XG_VK_SPLIT_CAPTURE", nvidiaLinux);
    vk.mailboxSpare = envFlagOr("XG_VK_MAILBOX_SPARE", nvidiaLinux);
    /* Only the intermediate lighting passes exchange compute data. Keep
     * the full barriers on both sides of the scene and for other devices. */
    int intel = props.vendorID == 0x8086;
    vk.env.lightComputeBarrier = envFlagOr("XG_EXPERIMENT_LIGHT_BARRIERS", intel);
    /* Specialize every blur and lighting pass by default: avoids compiling
     * the full uber-shader and eliminates dead registers and shared memory. */
    vk.env.dofSpecialize = 1;
    vk.env.lightSpecialize = envFlagOr("XG_EXPERIMENT_LIGHT_SPECIALIZE", -1);
    vk.lampPairOnce = lampPairDefault();
    vk.noLightPair = lightPairOff();
    int powerVrCpuTilesOff = 0;
#ifdef __ANDROID__
    powerVrCpuTilesOff = !vk.interlock && props.vendorID == 0x1010 && props.deviceID == 0x71061212;
#endif
    hiresDeviceDefaults();
    /* The PowerVR DXT-48-1536 keeps CPU-owned tiles (vram.c) off by default: a
     * CPU-drawn primitive over the GPU's pixels waits for them (the queue
     * flushed, about 10 ms in the app), and every tile so read becomes the
     * CPU's, so an ordinary battle's menu spread its CPU drawing over the
     * frame. Pixel 10 Pro XL, 2800-vblank battle: 28 and 31 vblanks late
     * with them, 0 and 0 without; the New Game intro (its screen effect
     * included) 2 and 0; field 13 0-2 and 0; the Gear battle 0 either way
     * (xg-mrj.3.10.4). */
    /* On the RX 580 at 4x battle speed, shading overlapping effects on the
     * CPU takes longer than reading the native tiles back from RADV. */
    vramOwnedDeviceDefault(!powerVrCpuTilesOff, vk.env.polaris && props.deviceID == 0x67df);
    if (powerVrCpuTilesOff) gpuLog("vulkan: CPU-owned tiles off on this GPU by default (XG_CPU_OWNED=1 keeps them)");
    gpuLog("vulkan: using %s, %s", props.deviceName,
           vk.interlock ? "fragment shader interlock"
                        : vk.tileImage ? "no interlock, tile image reads (batches split on overlap without the ordered fallback)"
                        : vk.tileRoaa ? "no interlock, rasterization-order attachment access (batches split on overlap without the ordered fallback)"
                                      : "no interlock (batches split on overlap)");
    vk.limits = props.limits;
    const char* timing = envText("XG_GPU_TIMING");
    int timingAsked = timing != NULL && strcmp(timing, "0") != 0;
    { /* Cap timing can be enabled later in F1, independently of diagnostics. */
        uint32_t nq = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(vk.physical, &nq, NULL);
        VkQueueFamilyProperties* qf = calloc(nq, sizeof(*qf));
        vkGetPhysicalDeviceQueueFamilyProperties(vk.physical, &nq, qf);
        uint32_t bits = qf[vk.queueFamily].timestampValidBits;
        free(qf);
        if (bits == 0 || props.limits.timestampPeriod <= 0) {
            if (timingAsked)
                gpuLog("vulkan: GPU timing unavailable on this queue");
        } else {
            if (timingAsked)
                gt.on = strcmp(timing, "summary") == 0 ? 2 : 1;
            gt.nsPerTick = props.limits.timestampPeriod;
            gt.mask = bits >= 64 ? ~0ull : (1ull << bits) - 1;
            autoTime.available = 1;
        }
    }
    return 1;
}

/* ---- pipelines ------------------------------------------------------------------ */


static void resWriteSet(FrameCtx* f);
static int deviceBuffer(VkBuffer* b, VkDeviceMemory* m, VkDeviceSize size, VkBufferUsageFlags usage);
static void hiMsaaPrepare(int ordered, int wait);

static void roaaDestroy(void) {
    gvkHiPreWait();
    for (size_t i = 0; i < SDL_arraysize(vk.roaa.cache); i++) {
        if (vk.roaa.cache[i].fb != VK_NULL_HANDLE)
            vkDestroyFramebuffer(vk.device, vk.roaa.cache[i].fb, NULL);
    }
    if (vk.roaa.pool != VK_NULL_HANDLE) vkDestroyDescriptorPool(vk.device, vk.roaa.pool, NULL);
    if (vk.roaa.pass16 != VK_NULL_HANDLE) vkDestroyRenderPass(vk.device, vk.roaa.pass16, NULL);
    if (vk.roaa.pass32 != VK_NULL_HANDLE) vkDestroyRenderPass(vk.device, vk.roaa.pass32, NULL);
    if (vk.roaa.pass32Depth != VK_NULL_HANDLE) vkDestroyRenderPass(vk.device, vk.roaa.pass32Depth, NULL);
    if (vk.roaa.pipelineLayout != VK_NULL_HANDLE) vkDestroyPipelineLayout(vk.device, vk.roaa.pipelineLayout, NULL);
    if (vk.roaa.hiLayout != VK_NULL_HANDLE) vkDestroyPipelineLayout(vk.device, vk.roaa.hiLayout, NULL);
    if (vk.roaa.inputLayout != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(vk.device, vk.roaa.inputLayout, NULL);
    memset(&vk.roaa, 0, sizeof(vk.roaa));
}

static void roaaForgetView(VkImageView view) {
    for (size_t i = 0; i < SDL_arraysize(vk.roaa.cache); i++) {
        if (vk.roaa.cache[i].used && (vk.roaa.cache[i].v0 == view || vk.roaa.cache[i].v1 == view)) {
            if (vk.roaa.cache[i].fb != VK_NULL_HANDLE)
                vkDestroyFramebuffer(vk.device, vk.roaa.cache[i].fb, NULL);
            vk.roaa.cache[i].fb = VK_NULL_HANDLE;
            vk.roaa.cache[i].pass = VK_NULL_HANDLE;
            vk.roaa.cache[i].v0 = VK_NULL_HANDLE;
            vk.roaa.cache[i].v1 = VK_NULL_HANDLE;
            vk.roaa.cache[i].w = vk.roaa.cache[i].h = 0;
            vk.roaa.cache[i].used = 0;
        }
    }
}

static void roaaGet(VkRenderPass pass, VkImageView v0, VkImageView v1, uint32_t w, uint32_t h,
                    VkFramebuffer* fbOut, VkDescriptorSet* setOut) {
    int freeSlot = -1;
    for (size_t i = 0; i < SDL_arraysize(vk.roaa.cache); i++) {
        if (vk.roaa.cache[i].used) {
            if (vk.roaa.cache[i].pass == pass && vk.roaa.cache[i].v0 == v0 && vk.roaa.cache[i].v1 == v1 &&
                vk.roaa.cache[i].w == w && vk.roaa.cache[i].h == h) {
                *fbOut = vk.roaa.cache[i].fb;
                *setOut = vk.roaa.cache[i].set;
                return;
            }
        } else if (freeSlot < 0) {
            freeSlot = (int)i;
        }
    }
    if (freeSlot < 0) VK_CHECK(VK_ERROR_OUT_OF_POOL_MEMORY);
    if (vk.roaa.cache[freeSlot].set == VK_NULL_HANDLE) {
        VkDescriptorSetAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
                                          .descriptorPool = vk.roaa.pool, .descriptorSetCount = 1,
                                          .pSetLayouts = &vk.roaa.inputLayout};
        VK_CHECK(vkAllocateDescriptorSets(vk.device, &ai, &vk.roaa.cache[freeSlot].set));
    }
    VkDescriptorImageInfo ii[2] = {
        {VK_NULL_HANDLE, v0, VK_IMAGE_LAYOUT_GENERAL},
        {VK_NULL_HANDLE, v1 != VK_NULL_HANDLE ? v1 : v0, VK_IMAGE_LAYOUT_GENERAL},
    };
    VkWriteDescriptorSet writes[2] = {{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET},
                                      {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}};
    for (uint32_t i = 0; i < 2; i++) {
        writes[i].dstSet = vk.roaa.cache[freeSlot].set;
        writes[i].dstBinding = i;
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT;
        writes[i].pImageInfo = &ii[i];
    }
    vkUpdateDescriptorSets(vk.device, 2, writes, 0, NULL);
    VkImageView views[2] = {v0, v1};
    VkFramebufferCreateInfo fci = {.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
                                   .renderPass = pass, .attachmentCount = v1 != VK_NULL_HANDLE ? 2u : 1u,
                                   .pAttachments = views, .width = w, .height = h, .layers = 1};
    VK_CHECK(vkCreateFramebuffer(vk.device, &fci, NULL, &vk.roaa.cache[freeSlot].fb));
    vk.roaa.cache[freeSlot].pass = pass;
    vk.roaa.cache[freeSlot].v0 = v0;
    vk.roaa.cache[freeSlot].v1 = v1;
    vk.roaa.cache[freeSlot].w = w;
    vk.roaa.cache[freeSlot].h = h;
    vk.roaa.cache[freeSlot].used = 1;
    *fbOut = vk.roaa.cache[freeSlot].fb;
    *setOut = vk.roaa.cache[freeSlot].set;
}

static void createLayouts(void) {
    VkDescriptorSetLayoutBinding b[SET_BINDINGS + 1] = {{0}};
    b[RESIDENT_BINDING].binding = RESIDENT_BINDING;
    b[RESIDENT_BINDING].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    b[RESIDENT_BINDING].descriptorCount = 1;
    b[RESIDENT_BINDING].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    for (int i = 3; i < SET_BINDINGS; i++) {
        b[i].binding = (uint32_t)i;
        b[i].descriptorType = (vk.storageLimit4 && i >= 5) ? VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        b[i].descriptorCount = 1;
        b[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT | (!vk.storageLimit4 && i <= 4 ? VK_SHADER_STAGE_COMPUTE_BIT : 0);
    }
    b[2].binding = 2; /* the wide target */
    b[2].descriptorType = vk.storageLimit4 ? VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    b[2].descriptorCount = 1;
    b[2].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT | (!vk.storageLimit4 ? VK_SHADER_STAGE_COMPUTE_BIT : 0);
    b[0].binding = 0;
    b[0].descriptorType = vk.storageLimit4 ? VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    b[0].descriptorCount = 1;
    b[0].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT | (!vk.storageLimit4 ? VK_SHADER_STAGE_COMPUTE_BIT : 0);
    b[1].binding = 1;
    b[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    b[1].descriptorCount = 1;
    b[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo li = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    li.bindingCount = SET_BINDINGS + 1;
    li.pBindings = b;
    VK_CHECK(vkCreateDescriptorSetLayout(vk.device, &li, NULL, &vk.setLayout));
    /* Set 1: a movie pack's picture (present.frag's src 4). */
    /* (also the scene's depth image: hires.frag DEPTH, ordered.comp DEPTH) */
    VkDescriptorSetLayoutBinding mb = {0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT, NULL};
    li.bindingCount = 1;
    li.pBindings = &mb;
    VK_CHECK(vkCreateDescriptorSetLayout(vk.device, &li, NULL, &vk.movieSetLayout));

    /* The ordered lists: nodes, heads, and each node's depth (ordered.glsl). */
    VkDescriptorSetLayoutBinding ob[3] = {
        {0,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_FRAGMENT_BIT|VK_SHADER_STAGE_COMPUTE_BIT,NULL},
        {1,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_FRAGMENT_BIT|VK_SHADER_STAGE_COMPUTE_BIT,NULL},
        {2,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_FRAGMENT_BIT|VK_SHADER_STAGE_COMPUTE_BIT,NULL}};
    li.bindingCount=3;li.pBindings=ob;
    VK_CHECK(vkCreateDescriptorSetLayout(vk.device,&li,NULL,&vk.orderedLayout));
    VkPushConstantRange pr = {VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(PresentConstants)};
    VkDescriptorSetLayout sets[3] = {vk.setLayout, vk.movieSetLayout, vk.orderedLayout};
    VkPipelineLayoutCreateInfo pi = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pi.setLayoutCount = 3;
    pi.pSetLayouts = sets;
    pi.pushConstantRangeCount = 1;
    pi.pPushConstantRanges = &pr;
    VK_CHECK(vkCreatePipelineLayout(vk.device, &pi, NULL, &vk.pipelineLayout));
    /* Hi-res passes use the same three layouts and their own constants.
     * Utility set 1 holds the effect source instead of a movie. Keeping it
     * separate stays within the baseline eight fragment storage images. */
    VkPushConstantRange hr = {VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 80};
    pi.setLayoutCount = 3;
    pi.pPushConstantRanges = &hr;
    VK_CHECK(vkCreatePipelineLayout(vk.device, &pi, NULL, &vk.hiLayout));

    if (vk.storageLimit4) {
        /* Devices at the Vulkan 1.1 baseline (maxPerStageDescriptorStorageImages == 4, e.g. Adreno 530):
         * draw.frag needs bindings 0,2 as storage images (2 <= 4); ordered.comp needs 0,2,3,4 (4 <= 4). */
        VkDescriptorSetLayoutBinding db[6] = {
            {0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT, NULL},
            {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL},
            {2, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT, NULL},
            {3, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
            {4, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
            {RESIDENT_BINDING, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL},
        };
        li.bindingCount = 6;
        li.pBindings = db;
        VK_CHECK(vkCreateDescriptorSetLayout(vk.device, &li, NULL, &vk.drawSetLayout));
        li.bindingCount = 0;
        li.pBindings = NULL;
        VK_CHECK(vkCreateDescriptorSetLayout(vk.device, &li, NULL, &vk.emptySetLayout));
        VkDescriptorSetLayout drawSets[3] = {vk.drawSetLayout, vk.emptySetLayout, vk.orderedLayout};
        pi.setLayoutCount = 3;
        pi.pSetLayouts = drawSets;
        pi.pushConstantRangeCount = 1;
        pi.pPushConstantRanges = &pr;
        VK_CHECK(vkCreatePipelineLayout(vk.device, &pi, NULL, &vk.drawPipelineLayout));
        VkDescriptorSetLayout resolveSets[2] = {vk.drawSetLayout, vk.orderedLayout};
        pi.setLayoutCount = 2;
        pi.pSetLayouts = resolveSets;
        pi.pushConstantRangeCount = 0;
        pi.pPushConstantRanges = NULL;
        VK_CHECK(vkCreatePipelineLayout(vk.device, &pi, NULL, &vk.orderedResolveLayout));
        vk.orderedResolveDepthLayout = VK_NULL_HANDLE;
    } else {
        vk.drawSetLayout = vk.setLayout;
        vk.emptySetLayout = VK_NULL_HANDLE;
        vk.drawPipelineLayout = vk.pipelineLayout;
        VkDescriptorSetLayout resolveSets[3]={vk.setLayout,vk.orderedLayout,vk.movieSetLayout};
        pi.setLayoutCount=2;pi.pSetLayouts=resolveSets;pi.pushConstantRangeCount=0;
        VK_CHECK(vkCreatePipelineLayout(vk.device,&pi,NULL,&vk.orderedResolveLayout));
        /* The resolve of a scene's batches: set 2 the scene's depth image, and
         * where the target's pixels fall in it (ordered.comp DEPTH). */
        VkPushConstantRange dr={VK_SHADER_STAGE_COMPUTE_BIT,0,16};
        pi.setLayoutCount=3;pi.pushConstantRangeCount=1;pi.pPushConstantRanges=&dr;
        VK_CHECK(vkCreatePipelineLayout(vk.device,&pi,NULL,&vk.orderedResolveDepthLayout));
    }

    VkDescriptorPoolSize ps[3] = {
        {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, (vk.storageLimit4 ? 12u : (SET_BINDINGS - 1) * 2u) * FRAMES},
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, (vk.storageLimit4 ? 8u : 4u) * FRAMES},
        {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 10u * FRAMES},
    };
    VkDescriptorPoolCreateInfo dpi = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dpi.maxSets = (vk.storageLimit4 ? 4u : 2u) * FRAMES;
    dpi.poolSizeCount = vk.storageLimit4 ? 3 : 2;
    dpi.pPoolSizes = ps;
    VK_CHECK(vkCreateDescriptorPool(vk.device, &dpi, NULL, &vk.descriptorPool));
    VkDescriptorPoolSize mps = {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, FRAMES + 6};
    dpi.maxSets = mps.descriptorCount;
    dpi.poolSizeCount = 1;
    dpi.pPoolSizes = &mps;
    VK_CHECK(vkCreateDescriptorPool(vk.device, &dpi, NULL, &vk.moviePool));
    VkDescriptorSetAllocateInfo effect = {.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    effect.descriptorPool=vk.moviePool; effect.descriptorSetCount=1; effect.pSetLayouts=&vk.movieSetLayout;
    VK_CHECK(vkAllocateDescriptorSets(vk.device,&effect,&vk.effectSet));
    VK_CHECK(vkAllocateDescriptorSets(vk.device,&effect,&vk.widePictureSet));
    VK_CHECK(vkAllocateDescriptorSets(vk.device,&effect,&vk.hiStashSet));
    VK_CHECK(vkAllocateDescriptorSets(vk.device,&effect,&vk.nextStashSet));
    for (int i = 0; i < 2; ++i)
        VK_CHECK(vkAllocateDescriptorSets(vk.device, &effect, &vk.rescaleSet[i]));
    VkDescriptorPoolSize ips[3] = {
        {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, SET_BINDINGS * FRAMES * (INTERP_SETS)},
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2 * FRAMES * (INTERP_SETS)},
        {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 5 * FRAMES * (INTERP_SETS)}};
    dpi.maxSets = 2 * FRAMES * (INTERP_SETS);
    dpi.poolSizeCount = vk.storageLimit4 ? 3 : 2; dpi.pPoolSizes = ips;
    VK_CHECK(vkCreateDescriptorPool(vk.device, &dpi, NULL, &vk.interpolationPool));
    if (vk.tileRoaa) {
#ifdef VK_EXT_rasterization_order_attachment_access
        VkDescriptorSetLayoutBinding ib[2] = {
            {0, VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL},
            {1, VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL},
        };
        VkDescriptorSetLayoutCreateInfo ili = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
                                               .bindingCount = 2, .pBindings = ib};
        int ok = vkCreateDescriptorSetLayout(vk.device, &ili, NULL, &vk.roaa.inputLayout) == VK_SUCCESS;
        if (ok) {
            VkDescriptorSetLayout rsets[3] = {vk.setLayout, vk.movieSetLayout, vk.roaa.inputLayout};
            VkPipelineLayoutCreateInfo rpi = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
                                              .setLayoutCount = 3, .pSetLayouts = rsets,
                                              .pushConstantRangeCount = 1, .pPushConstantRanges = &pr};
            ok = vkCreatePipelineLayout(vk.device, &rpi, NULL, &vk.roaa.pipelineLayout) == VK_SUCCESS;
            if (ok) {
                rpi.pPushConstantRanges = &hr;
                ok = vkCreatePipelineLayout(vk.device, &rpi, NULL, &vk.roaa.hiLayout) == VK_SUCCESS;
            }
        }
        if (ok) {
            VkDescriptorPoolSize rps = {VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, (uint32_t)(SDL_arraysize(vk.roaa.cache) * 2)};
            VkDescriptorPoolCreateInfo rdpi = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
                                               .maxSets = (uint32_t)SDL_arraysize(vk.roaa.cache),
                                               .poolSizeCount = 1, .pPoolSizes = &rps};
            ok = vkCreateDescriptorPool(vk.device, &rdpi, NULL, &vk.roaa.pool) == VK_SUCCESS;
        }
        if (ok) {
            const struct { VkFormat fmt; uint32_t count; VkRenderPass* dst; } spec[3] = {
                {VK_FORMAT_R16_UINT, 1, &vk.roaa.pass16},
                {VK_FORMAT_R32_UINT, 1, &vk.roaa.pass32},
                {VK_FORMAT_R32_UINT, 2, &vk.roaa.pass32Depth},
            };
            for (int k = 0; k < 3 && ok; k++) {
                VkAttachmentDescription att[2] = {{0}, {0}};
                VkAttachmentReference refs[2] = {{0, VK_IMAGE_LAYOUT_GENERAL}, {1, VK_IMAGE_LAYOUT_GENERAL}};
                for (uint32_t i = 0; i < spec[k].count; i++) {
                    att[i].format = spec[k].fmt;
                    att[i].samples = VK_SAMPLE_COUNT_1_BIT;
                    att[i].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
                    att[i].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
                    att[i].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
                    att[i].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
                    att[i].initialLayout = VK_IMAGE_LAYOUT_GENERAL;
                    att[i].finalLayout = VK_IMAGE_LAYOUT_GENERAL;
                }
                VkSubpassDescription sub = {0};
                sub.flags = VK_SUBPASS_DESCRIPTION_RASTERIZATION_ORDER_ATTACHMENT_COLOR_ACCESS_BIT_EXT;
                sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
                sub.inputAttachmentCount = spec[k].count;
                sub.pInputAttachments = refs;
                sub.colorAttachmentCount = spec[k].count;
                sub.pColorAttachments = refs;
                VkRenderPassCreateInfo rci = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
                                              .attachmentCount = spec[k].count, .pAttachments = att,
                                              .subpassCount = 1, .pSubpasses = &sub};
                ok = vkCreateRenderPass(vk.device, &rci, NULL, spec[k].dst) == VK_SUCCESS;
            }
        }
        if (!ok) {
            roaaDestroy();
            gpuLog("vulkan: rasterization-order attachment render pass setup failed: off");
            vk.tileRoaa = 0;
        }
#else
        vk.tileRoaa = 0;
#endif
    }
}

/* A frame context's set 1: its movie picture, or the 1x1 stand-in. Only
 * when no submitted work of this context is pending and its command buffer
 * has not bound the set since it began. */
void writeMovieSet(FrameCtx* f) {
    VkDescriptorImageInfo ii = {VK_NULL_HANDLE, f->movieView != VK_NULL_HANDLE ? f->movieView : vk.dummy32View,
                                VK_IMAGE_LAYOUT_GENERAL};
    VkWriteDescriptorSet w = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w.dstSet = f->movieSet;
    w.dstBinding = 0;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    w.pImageInfo = &ii;
    vkUpdateDescriptorSets(vk.device, 1, &w, 0, NULL);
}

/* The hi-res copy's bindings of a frame context's set (3-7): its images, or a
 * 1x1 stand-in where one is not made. Only while this context is idle. */
static void writeHiSet(FrameCtx* f) {
    VkImageView views[SET_BINDINGS - 3] = {vk.hiVramView, vk.hiWideView, vk.scratchView, vk.hiScratchView,
                                           vk.hiWideTailView};
    VkDescriptorImageInfo ii[SET_BINDINGS - 3];
    VkWriteDescriptorSet w[SET_BINDINGS - 3];
    for (int i = 0; i < SET_BINDINGS - 3; i++) {
        ii[i] = (VkDescriptorImageInfo){VK_NULL_HANDLE, views[i] != VK_NULL_HANDLE ? views[i] : vk.dummy32View,
                                        VK_IMAGE_LAYOUT_GENERAL};
        w[i] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w[i].dstSet = f->set;
        w[i].dstBinding = (uint32_t)(3 + i);
        w[i].descriptorCount = 1;
        w[i].descriptorType = (vk.storageLimit4 && i >= 2) ? VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        w[i].pImageInfo = &ii[i];
    }
    vkUpdateDescriptorSets(vk.device, SET_BINDINGS - 3, w, 0, NULL);
    if (vk.storageLimit4) {
        VkWriteDescriptorSet dw[2] = {w[0], w[1]};
        dw[0].dstSet = dw[1].dstSet = f->drawSet;
        dw[0].descriptorType = dw[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        vkUpdateDescriptorSets(vk.device, 2, dw, 0, NULL);
    }
    if (vk.hiWideTailView) {
        /* The second draw set reverses the two wide images. All ordinary
         * draws still address the first image at binding 4. */
        const int primary = 4 - 3, tail = 7 - 3; /* bindings relative to the first write */
        ii[tail].imageView = ii[primary].imageView;
        ii[primary].imageView = vk.hiWideTailView;
        for (int i = 0; i < SET_BINDINGS - 3; i++) w[i].dstSet = f->wideTailSet;
        vkUpdateDescriptorSets(vk.device, SET_BINDINGS - 3, w, 0, NULL);
        if (vk.storageLimit4) {
            VkWriteDescriptorSet dw[2] = {w[0], w[1]};
            dw[0].dstSet = dw[1].dstSet = f->drawWideTailSet;
            dw[0].descriptorType = dw[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
            vkUpdateDescriptorSets(vk.device, 2, dw, 0, NULL);
        }
    }
}

/* Each frame context's set: VRAM, that context's span buffer, the wide target. */
static void createSet(FrameCtx* f) {
    VkDescriptorSetAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool = vk.descriptorPool;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &vk.setLayout;
    VK_CHECK(vkAllocateDescriptorSets(vk.device, &ai, &f->set));
    VK_CHECK(vkAllocateDescriptorSets(vk.device, &ai, &f->wideTailSet));
    VkDescriptorImageInfo ii = {VK_NULL_HANDLE, vk.vramView, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorBufferInfo bi = {f->spans.buffer, 0, VK_WHOLE_SIZE};
    VkDescriptorImageInfo wi = {VK_NULL_HANDLE, vk.wideView, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorType imgType = vk.storageLimit4 ? VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    VkWriteDescriptorSet w[3] = {{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET},
                                 {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET},
                                 {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}};
    w[2].dstSet = f->set;
    w[2].dstBinding = 2;
    w[2].descriptorCount = 1;
    w[2].descriptorType = imgType;
    w[2].pImageInfo = &wi;
    w[0].dstSet = f->set;
    w[0].dstBinding = 0;
    w[0].descriptorCount = 1;
    w[0].descriptorType = imgType;
    w[0].pImageInfo = &ii;
    w[1].dstSet = f->set;
    w[1].dstBinding = 1;
    w[1].descriptorCount = 1;
    w[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    w[1].pBufferInfo = &bi;
    vkUpdateDescriptorSets(vk.device, 3, w, 0, NULL);
    for (int i = 0; i < 3; ++i) w[i].dstSet = f->wideTailSet;
    vkUpdateDescriptorSets(vk.device, 3, w, 0, NULL);
    if (vk.storageLimit4) {
        ai.pSetLayouts = &vk.drawSetLayout;
        VK_CHECK(vkAllocateDescriptorSets(vk.device, &ai, &f->drawSet));
        VK_CHECK(vkAllocateDescriptorSets(vk.device, &ai, &f->drawWideTailSet));
        w[0].descriptorType = w[2].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        for (int i = 0; i < 3; ++i) w[i].dstSet = f->drawSet;
        vkUpdateDescriptorSets(vk.device, 3, w, 0, NULL);
        for (int i = 0; i < 3; ++i) w[i].dstSet = f->drawWideTailSet;
        vkUpdateDescriptorSets(vk.device, 3, w, 0, NULL);
    } else {
        f->drawSet = f->set;
        f->drawWideTailSet = f->wideTailSet;
    }
    writeHiSet(f);
    resWriteSet(f);
}

/* All tile variants, including those warmed in the background, are built
 * inside makingBegin(VK_FAIL_TILE). Their pipeline must match tilePass. */
static VkResult createDrawPipeline(const VkGraphicsPipelineCreateInfo* info, VkPipeline* out) {
    VkResult result = makingFailTest();
    if (result != VK_SUCCESS) return result;
    PFN_vkCreateGraphicsPipelines create = vk.tileMaxScale && making.step == VK_FAIL_TILE
                                              ? vk.tileCreate : vkCreateGraphicsPipelines;
    return create(vk.device, pipelineCacheUse(), 1, info, NULL, out);
}

VkPipeline createPipeline(const uint32_t* vs, size_t vsSize, const uint32_t* fs, size_t fsSize, int draw,
                                 VkFormat colorFormat) {
    /* 7: native draw with a colour attachment (drawTile or nativeDirect), optional like 3;
     * 8: wide draw with a colour attachment (tileWidePass or nativeDirect), optional like 4. */
    int attached = draw == 0 || draw == 7 || draw == 8;
    if(draw==7)draw=3;
    if(draw==8)draw=4;
    int optional = draw >= 3;
    if(optional)draw-=2;
    optional = optional || making.optional;
    VkShaderModule vm = shaderModuleFor(vs, vsSize, optional);
    VkShaderModule fm = vm != VK_NULL_HANDLE ? shaderModuleFor(fs, fsSize, optional) : VK_NULL_HANDLE;
    if (fm == VK_NULL_HANDLE) {
        if (vm != VK_NULL_HANDLE) vkDestroyShaderModule(vk.device, vm, NULL);
        return VK_NULL_HANDLE;
    }
    VkPipelineShaderStageCreateInfo stages[2] = {{.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO},
                                                 {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vm;
    stages[0].pName = "main";
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fm;
    stages[1].pName = "main";

    VkVertexInputBindingDescription binding = {0, sizeof(GpuVertex), VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription attrs[11] = {
        {0, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(GpuVertex, x)},
        {1, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(GpuVertex, u)},
        {2, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(GpuVertex, r)},
        {3, 0, VK_FORMAT_R32_UINT, offsetof(GpuVertex, mode)},
        {4, 0, VK_FORMAT_R32_UINT, offsetof(GpuVertex, tex)},
        {5, 0, VK_FORMAT_R32_UINT, offsetof(GpuVertex, texWindow)},
        {6, 0, VK_FORMAT_R32_UINT, offsetof(GpuVertex, clipMin)},
        {7, 0, VK_FORMAT_R32_UINT, offsetof(GpuVertex, clipMax)},
        {8, 0, VK_FORMAT_R32_UINT, offsetof(GpuVertex, span)},
        {9, 0, VK_FORMAT_R32_UINT, offsetof(GpuVertex, wideTex)},
        {10, 0, VK_FORMAT_R32_UINT, offsetof(GpuVertex, wideEdge)},
    };
    VkPipelineVertexInputStateCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    if (draw) {
        vi.vertexBindingDescriptionCount = 1;
        vi.pVertexBindingDescriptions = &binding;
        vi.vertexAttributeDescriptionCount = draw == 2 ? 11 : 9; /* 2: the wide pass (wideTex, wideEdge) */
        vi.pVertexAttributeDescriptions = attrs;
    }
    VkPipelineInputAssemblyStateCreateInfo ia = {.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = 1;
    vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms = {.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState att = {0};
    att.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT |
                         VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo cb = {.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = attached ? 1 : 0;
    cb.pAttachments = &att;
    int roaa = 0;
#ifdef VK_EXT_rasterization_order_attachment_access
    if (vk.tileRoaa && attached && making.step == VK_FAIL_TILE) {
        roaa = 1;
        cb.flags = VK_PIPELINE_COLOR_BLEND_STATE_CREATE_RASTERIZATION_ORDER_ATTACHMENT_ACCESS_BIT_EXT;
    }
#endif
    VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo ds = {.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    ds.dynamicStateCount = 2;
    ds.pDynamicStates = dyn;
    VkPipelineRenderingCreateInfo ri = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    ri.colorAttachmentCount = attached ? 1 : 0;
    ri.pColorAttachmentFormats = &colorFormat;

    VkGraphicsPipelineCreateInfo gi = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    gi.pNext = roaa ? NULL : &ri;
    if (roaa) {
        gi.renderPass = vk.roaa.pass16;
        gi.subpass = 0;
    }
    gi.stageCount = 2;
    gi.pStages = stages;
    gi.pVertexInputState = &vi;
    gi.pInputAssemblyState = &ia;
    gi.pViewportState = &vp;
    gi.pRasterizationState = &rs;
    gi.pMultisampleState = &ms;
    gi.pColorBlendState = &cb;
    gi.pDynamicState = &ds;
    gi.layout = roaa ? vk.roaa.pipelineLayout : (draw >= 1 && draw <= 4 ? vk.drawPipelineLayout : vk.pipelineLayout);
    VkPipeline p = VK_NULL_HANDLE;
    VkResult result = createDrawPipeline(&gi, &p);
    if(!optional) { VK_CHECK(result); }
    else if(result!=VK_SUCCESS) {
        if(p!=VK_NULL_HANDLE)vkDestroyPipeline(vk.device,p,NULL);
        p=VK_NULL_HANDLE;
        makingNote(result);
    }
    vkDestroyShaderModule(vk.device, vm, NULL);
    vkDestroyShaderModule(vk.device, fm, NULL);
    return p;
}

/* The hi-res copy's pipelines: its triangles (HiVertex; vertices 1, 2 for
 * the wide target's pass with its wide fields), or one pass of
 * hires_util.frag (vertices 0: no vertex input). */
/* createHiPipeline for the scene depth builds: HiVertex.z as well (the game
 * thread's; the scene's own build passes `depth` to createHiPipelineDepth,
 * as it may run on a thread of its own: sceneBuild). */
static int hiPipelineDepth;
enum { HI_PIPELINE_SHARED = 7 };
#define HI_SHARED_MIN_PAIRS 256u
#define HI_SHARED_SCENE_MIN_PAIRS 32u
#define HI_SHARED_WIDE UINT32_C(0x40000000)
#define HI_SHARED_BOTH UINT32_C(0x80000000)

typedef struct {
    int32_t scale, color;
    int32_t viewport[2], wideArea[2], ditherOrigin[2], rasterScale, wideSplit;
    int32_t nativeDepthOrigin[2], nativeDepthSize[2];
    int32_t wideDepthOrigin[2], wideDepthSize[2], nativeArea[2];
    int32_t sampleX, sampleY, sampleStride;
    uint32_t sampleEpoch, sampleHalf;
} HiSharedConstants;
_Static_assert(offsetof(HiSharedConstants, wideSplit) == 36 && offsetof(HiDrawConstants, wideSplit) == 36 &&
               offsetof(HiDrawConstants, depthX) == 40, "hires.frag push constants: wideSplit, depthOrigin");
_Static_assert(offsetof(HiSharedConstants, nativeDepthOrigin) == 40 &&
               offsetof(HiSharedConstants, wideDepthOrigin) == 56 &&
               offsetof(HiSharedConstants, nativeArea) == 72 &&
               offsetof(HiSharedConstants, sampleX) == 80 &&
               offsetof(HiSharedConstants, sampleHalf) == 96 &&
               sizeof(HiSharedConstants) == 100, "hires.frag shared push constants");

static struct {
    VkPipelineLayout layout;
    VkPipeline pipeline[2];
    VkPipeline nativeShared[2], nativeDraw[2][2]; /* depth, then wide */
    VkPipeline msaa[2][2], nativeMsaa[2][2]; /* rate (0: 2x, 1: 4x), depth */
    unsigned failedMsaa[2]; /* bit 0..1 general depth 0..1, bit 2..3 native depth 0..1 */
    int wantShared, wantMsaa, wantDepths;
    uint64_t nextPacket, packet;
    int wideRetained;
} hiShared;
typedef enum { HI_GENERAL, HI_UNIT_SCALE, HI_NATIVE_TRUE, HI_NATIVE_ONLY, HI_UNIT_NATIVE } HiVariant;

/* Lazy pre-shader look pipeline registry: main-shader pipelines are always
 * built from the unmodified base modules (byte-identical to the release shaders
 * while every pre-shader look option is off, and switching back to Off always
 * recovers baseline speed without a restart). On the first draw carrying
 * DRAW_MOD_MASK bits, hiPipelineFor() compiles the matching _pre module on
 * demand from the saved creation arguments and caches it by base handle.
 * The four -O0 fallback shaders have no _pre module and keep their base. */
typedef struct {
    const uint32_t* base;
    const uint32_t* pre;
    size_t preSize;
} HiPreShaderMap;

static const HiPreShaderMap hiPreShaders[] = {
    {xgSpv_hires_frag, xgSpv_hires_pre_frag, sizeof(xgSpv_hires_pre_frag)},
    {xgSpv_hires_interlock_frag, xgSpv_hires_interlock_pre_frag, sizeof(xgSpv_hires_interlock_pre_frag)},
    {xgSpv_hires_wide_frag, xgSpv_hires_wide_pre_frag, sizeof(xgSpv_hires_wide_pre_frag)},
    {xgSpv_hires_wide_interlock_frag, xgSpv_hires_wide_interlock_pre_frag, sizeof(xgSpv_hires_wide_interlock_pre_frag)},
    {xgSpv_hires_coarse_frag, xgSpv_hires_coarse_pre_frag, sizeof(xgSpv_hires_coarse_pre_frag)},
    {xgSpv_hires_coarse_interlock_frag, xgSpv_hires_coarse_interlock_pre_frag, sizeof(xgSpv_hires_coarse_interlock_pre_frag)},
    {xgSpv_hires_wide_coarse_frag, xgSpv_hires_wide_coarse_pre_frag, sizeof(xgSpv_hires_wide_coarse_pre_frag)},
    {xgSpv_hires_wide_coarse_interlock_frag, xgSpv_hires_wide_coarse_interlock_pre_frag, sizeof(xgSpv_hires_wide_coarse_interlock_pre_frag)},
    {xgSpv_hires_depth_interlock_frag, xgSpv_hires_depth_interlock_pre_frag, sizeof(xgSpv_hires_depth_interlock_pre_frag)},
    {xgSpv_hires_wide_depth_interlock_frag, xgSpv_hires_wide_depth_interlock_pre_frag, sizeof(xgSpv_hires_wide_depth_interlock_pre_frag)},
    {xgSpv_hires_shared_interlock_frag, xgSpv_hires_shared_interlock_pre_frag, sizeof(xgSpv_hires_shared_interlock_pre_frag)},
    {xgSpv_hires_shared_depth_interlock_frag, xgSpv_hires_shared_depth_interlock_pre_frag, sizeof(xgSpv_hires_shared_depth_interlock_pre_frag)},
    {xgSpv_hires_shared_msaa_frag, xgSpv_hires_shared_msaa_pre_frag, sizeof(xgSpv_hires_shared_msaa_pre_frag)},
    {xgSpv_hires_shared_depth_msaa_frag, xgSpv_hires_shared_depth_msaa_pre_frag, sizeof(xgSpv_hires_shared_depth_msaa_pre_frag)},
    {xgSpv_hires_msaa_frag, xgSpv_hires_msaa_pre_frag, sizeof(xgSpv_hires_msaa_pre_frag)},
    {xgSpv_hires_wide_msaa_frag, xgSpv_hires_wide_msaa_pre_frag, sizeof(xgSpv_hires_wide_msaa_pre_frag)},
    {xgSpv_hires_coarse_msaa_frag, xgSpv_hires_coarse_msaa_pre_frag, sizeof(xgSpv_hires_coarse_msaa_pre_frag)},
    {xgSpv_hires_wide_coarse_msaa_frag, xgSpv_hires_wide_coarse_msaa_pre_frag, sizeof(xgSpv_hires_wide_coarse_msaa_pre_frag)},
    {xgSpv_hires_depth_msaa_frag, xgSpv_hires_depth_msaa_pre_frag, sizeof(xgSpv_hires_depth_msaa_pre_frag)},
    {xgSpv_hires_wide_depth_msaa_frag, xgSpv_hires_wide_depth_msaa_pre_frag, sizeof(xgSpv_hires_wide_depth_msaa_pre_frag)},
    {xgSpv_hires_coarse_depth_msaa_frag, xgSpv_hires_coarse_depth_msaa_pre_frag, sizeof(xgSpv_hires_coarse_depth_msaa_pre_frag)},
    {xgSpv_hires_wide_coarse_depth_msaa_frag, xgSpv_hires_wide_coarse_depth_msaa_pre_frag, sizeof(xgSpv_hires_wide_coarse_depth_msaa_pre_frag)},
    {xgSpv_hires_ordered_frag, xgSpv_hires_ordered_pre_frag, sizeof(xgSpv_hires_ordered_pre_frag)},
    {xgSpv_hires_wide_ordered_frag, xgSpv_hires_wide_ordered_pre_frag, sizeof(xgSpv_hires_wide_ordered_pre_frag)},
    {xgSpv_hires_coarse_ordered_frag, xgSpv_hires_coarse_ordered_pre_frag, sizeof(xgSpv_hires_coarse_ordered_pre_frag)},
    {xgSpv_hires_wide_coarse_ordered_frag, xgSpv_hires_wide_coarse_ordered_pre_frag, sizeof(xgSpv_hires_wide_coarse_ordered_pre_frag)},
    {xgSpv_hires_ordered_depth_frag, xgSpv_hires_ordered_depth_pre_frag, sizeof(xgSpv_hires_ordered_depth_pre_frag)},
    {xgSpv_hires_wide_ordered_depth_frag, xgSpv_hires_wide_ordered_depth_pre_frag, sizeof(xgSpv_hires_wide_ordered_depth_pre_frag)},
    {xgSpv_hires_coarse_ordered_depth_frag, xgSpv_hires_coarse_ordered_depth_pre_frag, sizeof(xgSpv_hires_coarse_ordered_depth_pre_frag)},
    {xgSpv_hires_wide_coarse_ordered_depth_frag, xgSpv_hires_wide_coarse_ordered_depth_pre_frag, sizeof(xgSpv_hires_wide_coarse_ordered_depth_pre_frag)},
    {xgSpv_hires_ordered_msaa_frag, xgSpv_hires_ordered_msaa_pre_frag, sizeof(xgSpv_hires_ordered_msaa_pre_frag)},
    {xgSpv_hires_wide_ordered_msaa_frag, xgSpv_hires_wide_ordered_msaa_pre_frag, sizeof(xgSpv_hires_wide_ordered_msaa_pre_frag)},
    {xgSpv_hires_coarse_ordered_msaa_frag, xgSpv_hires_coarse_ordered_msaa_pre_frag, sizeof(xgSpv_hires_coarse_ordered_msaa_pre_frag)},
    {xgSpv_hires_wide_coarse_ordered_msaa_frag, xgSpv_hires_wide_coarse_ordered_msaa_pre_frag, sizeof(xgSpv_hires_wide_coarse_ordered_msaa_pre_frag)},
    {xgSpv_hires_ordered_depth_msaa_frag, xgSpv_hires_ordered_depth_msaa_pre_frag, sizeof(xgSpv_hires_ordered_depth_msaa_pre_frag)},
    {xgSpv_hires_wide_ordered_depth_msaa_frag, xgSpv_hires_wide_ordered_depth_msaa_pre_frag, sizeof(xgSpv_hires_wide_ordered_depth_msaa_pre_frag)},
    {xgSpv_hires_coarse_ordered_depth_msaa_frag, xgSpv_hires_coarse_ordered_depth_msaa_pre_frag, sizeof(xgSpv_hires_coarse_ordered_depth_msaa_pre_frag)},
    {xgSpv_hires_wide_coarse_ordered_depth_msaa_frag, xgSpv_hires_wide_coarse_ordered_depth_msaa_pre_frag, sizeof(xgSpv_hires_wide_coarse_ordered_depth_msaa_pre_frag)},
    {xgSpv_hires_direct_frag, xgSpv_hires_direct_pre_frag, sizeof(xgSpv_hires_direct_pre_frag)},
    {xgSpv_hires_wide_direct_frag, xgSpv_hires_wide_direct_pre_frag, sizeof(xgSpv_hires_wide_direct_pre_frag)},
    {xgSpv_hires_direct_depth_frag, xgSpv_hires_direct_depth_pre_frag, sizeof(xgSpv_hires_direct_depth_pre_frag)},
    {xgSpv_hires_wide_direct_depth_frag, xgSpv_hires_wide_direct_depth_pre_frag, sizeof(xgSpv_hires_wide_direct_depth_pre_frag)},
    {xgSpv_hires_direct_coarse_frag, xgSpv_hires_direct_coarse_pre_frag, sizeof(xgSpv_hires_direct_coarse_pre_frag)},
    {xgSpv_hires_wide_direct_coarse_frag, xgSpv_hires_wide_direct_coarse_pre_frag, sizeof(xgSpv_hires_wide_direct_coarse_pre_frag)},
    {xgSpv_hires_direct_coarse_depth_frag, xgSpv_hires_direct_coarse_depth_pre_frag, sizeof(xgSpv_hires_direct_coarse_depth_pre_frag)},
    {xgSpv_hires_wide_direct_coarse_depth_frag, xgSpv_hires_wide_direct_coarse_depth_pre_frag, sizeof(xgSpv_hires_wide_direct_coarse_depth_pre_frag)},
    {xgSpv_hires_direct_smooth_frag, xgSpv_hires_direct_smooth_pre_frag, sizeof(xgSpv_hires_direct_smooth_pre_frag)},
    {xgSpv_hires_wide_direct_smooth_frag, xgSpv_hires_wide_direct_smooth_pre_frag, sizeof(xgSpv_hires_wide_direct_smooth_pre_frag)},
    {xgSpv_hires_direct_depth_smooth_frag, xgSpv_hires_direct_depth_smooth_pre_frag, sizeof(xgSpv_hires_direct_depth_smooth_pre_frag)},
    {xgSpv_hires_wide_direct_depth_smooth_frag, xgSpv_hires_wide_direct_depth_smooth_pre_frag, sizeof(xgSpv_hires_wide_direct_depth_smooth_pre_frag)},
    {xgSpv_hires_tile_frag, xgSpv_hires_tile_pre_frag, sizeof(xgSpv_hires_tile_pre_frag)},
    {xgSpv_hires_wide_tile_frag, xgSpv_hires_wide_tile_pre_frag, sizeof(xgSpv_hires_wide_tile_pre_frag)},
    {xgSpv_hires_tile_depth_frag, xgSpv_hires_tile_depth_pre_frag, sizeof(xgSpv_hires_tile_depth_pre_frag)},
    {xgSpv_hires_wide_tile_depth_frag, xgSpv_hires_wide_tile_depth_pre_frag, sizeof(xgSpv_hires_wide_tile_depth_pre_frag)},
    {xgSpv_hires_roaa_frag, xgSpv_hires_roaa_pre_frag, sizeof(xgSpv_hires_roaa_pre_frag)},
    {xgSpv_hires_wide_roaa_frag, xgSpv_hires_wide_roaa_pre_frag, sizeof(xgSpv_hires_wide_roaa_pre_frag)},
    {xgSpv_hires_roaa_depth_frag, xgSpv_hires_roaa_depth_pre_frag, sizeof(xgSpv_hires_roaa_depth_pre_frag)},
    {xgSpv_hires_wide_roaa_depth_frag, xgSpv_hires_wide_roaa_depth_pre_frag, sizeof(xgSpv_hires_wide_roaa_depth_pre_frag)},
};

static int hiPreShaderFor(const uint32_t* fs, const uint32_t** preFs, size_t* preFsSize) {
    for (size_t i = 0; i < sizeof(hiPreShaders) / sizeof(*hiPreShaders); ++i) {
        if (hiPreShaders[i].base == fs) {
            *preFs = hiPreShaders[i].pre;
            *preFsSize = hiPreShaders[i].preSize;
            return 1;
        }
    }
    return 0;
}

int gvkHiPreShaderCount(void) {
    return (int)(sizeof(hiPreShaders) / sizeof(*hiPreShaders));
}

typedef enum {
    HI_PRE_IDLE = 0,
    HI_PRE_QUEUED,
    HI_PRE_BUILDING,
    HI_PRE_READY,
    HI_PRE_FAILED,
} HiPreState;

typedef struct {
    VkPipeline base;
    VkPipeline pre;
    uint64_t gen;
    HiPreState state;
    const uint32_t* vs;
    size_t vsSize;
    const uint32_t* preFs;
    size_t preFsSize;
    int vertices;
    int depth;
    HiVariant variant;
    VkSampleCountFlagBits samples;
    VkBool32 priority;
    unsigned step;
    int tileRoaa;
    int tileMaxScale;
} HiPreEntry;

enum { HI_PRE_MAX_WORKERS = 3 };

static struct {
    SDL_Mutex* lock;
    SDL_Condition* workCond;
    SDL_Condition* doneCond;
    HiPreEntry* items;
    int count, cap;
    uint64_t nextGen;
    int async;
    int pending;
    int stopping;
    int workersStarted;
    SDL_Thread* workers[HI_PRE_MAX_WORKERS];
    int refuseLogged;
} hiPre;

static void hiPreInit(int headless) {
    (void)texturePreAnyActive(); /* ensure settings are loaded on the game thread before worker threads start */
    if (!hiPre.lock) hiPre.lock = SDL_CreateMutex();
    if (!hiPre.workCond) hiPre.workCond = SDL_CreateCondition();
    if (!hiPre.doneCond) hiPre.doneCond = SDL_CreateCondition();
    const char* clk = envText("XG_CLOCK");
    int stepped = clk != NULL && strcmp(clk, "step") == 0;
    hiPre.async = envFlagOr("XG_VK_BACKGROUND_BUILD", !headless && !stepped);
}

void gvkHiPreSetAsync(int async) {
    if (!hiPre.lock) return;
    SDL_LockMutex(hiPre.lock);
    hiPre.async = async != 0;
    SDL_UnlockMutex(hiPre.lock);
}

int gvkHiPrePending(void) {
    if (!hiPre.lock) return 0;
    SDL_LockMutex(hiPre.lock);
    int n = hiPre.pending;
    SDL_UnlockMutex(hiPre.lock);
    return n;
}

void gvkHiPreWait(void) {
    if (!hiPre.lock || !hiPre.doneCond) return;
    SDL_LockMutex(hiPre.lock);
    while (hiPre.pending > 0 && !hiPre.stopping)
        SDL_WaitCondition(hiPre.doneCond, hiPre.lock);
    SDL_UnlockMutex(hiPre.lock);
}

static int hiBatchHasPreMod(const HiVertex* v, uint32_t count) {
    if (!texturePreEverActive()) return 0;
    for (uint32_t i = 0; i < count; i += 3) {
        if (v[i].mode & DRAW_MOD_MASK) return 1;
    }
    return 0;
}

static void hiPreRemember(VkPipeline base, const uint32_t* vs, size_t vsSize, const uint32_t* preFs, size_t preFsSize,
                          int vertices, int depth, HiVariant variant, VkSampleCountFlagBits samples, VkBool32 priority,
                          unsigned step, int tileRoaa, int tileMaxScale) {
    if (base == VK_NULL_HANDLE || preFs == NULL || !hiPre.lock) return;
    VkPipeline stale = VK_NULL_HANDLE;
    SDL_LockMutex(hiPre.lock);
    int idx = -1;
    for (int i = 0; i < hiPre.count; ++i) {
        if (hiPre.items[i].base == base) { idx = i; break; }
    }
    if (idx >= 0) {
        if (hiPre.items[idx].state == HI_PRE_QUEUED) {
            --hiPre.pending;
            if (hiPre.doneCond) SDL_BroadcastCondition(hiPre.doneCond);
        }
        if (hiPre.items[idx].pre != VK_NULL_HANDLE && hiPre.items[idx].pre != base)
            stale = hiPre.items[idx].pre;
    } else {
        if (hiPre.count == hiPre.cap) {
            int nextCap = hiPre.cap ? hiPre.cap * 2 : 64;
            HiPreEntry* next = realloc(hiPre.items, (size_t)nextCap * sizeof(*next));
            if (!next) { SDL_UnlockMutex(hiPre.lock); return; }
            hiPre.items = next;
            hiPre.cap = nextCap;
        }
        idx = hiPre.count++;
    }
    hiPre.items[idx] = (HiPreEntry){
        .base = base, .pre = VK_NULL_HANDLE, .gen = ++hiPre.nextGen, .state = HI_PRE_IDLE,
        .vs = vs, .vsSize = vsSize, .preFs = preFs, .preFsSize = preFsSize,
        .vertices = vertices, .depth = depth, .variant = variant,
        .samples = samples, .priority = priority,
        .step = step, .tileRoaa = tileRoaa, .tileMaxScale = tileMaxScale,
    };
    SDL_UnlockMutex(hiPre.lock);
    if (stale != VK_NULL_HANDLE && vk.device != VK_NULL_HANDLE)
        vkDestroyPipeline(vk.device, stale, NULL);
}

void hiPipelineForget(VkPipeline pipeline) {
    if (pipeline == VK_NULL_HANDLE || !hiPre.lock) return;
    VkPipeline stale = VK_NULL_HANDLE;
    SDL_LockMutex(hiPre.lock);
    for (int i = 0; i < hiPre.count; ++i) {
        if (hiPre.items[i].base == pipeline) {
            if (hiPre.items[i].state == HI_PRE_QUEUED) {
                --hiPre.pending;
                if (hiPre.doneCond) SDL_BroadcastCondition(hiPre.doneCond);
            }
            if (hiPre.items[i].pre != VK_NULL_HANDLE && hiPre.items[i].pre != pipeline)
                stale = hiPre.items[i].pre;
            hiPre.items[i] = hiPre.items[--hiPre.count];
            break;
        }
    }
    SDL_UnlockMutex(hiPre.lock);
    if (stale != VK_NULL_HANDLE && vk.device != VK_NULL_HANDLE)
        vkDestroyPipeline(vk.device, stale, NULL);
}

static void hiPreStopWorkers(void) {
    if (!hiPre.lock) return;
    SDL_Thread* threads[HI_PRE_MAX_WORKERS];
    int n = 0;
    SDL_LockMutex(hiPre.lock);
    hiPre.stopping = 1;
    for (int i = 0; i < hiPre.count; ++i) {
        if (hiPre.items[i].state == HI_PRE_QUEUED) {
            hiPre.items[i].state = HI_PRE_IDLE;
            --hiPre.pending;
        }
    }
    if (hiPre.workCond) SDL_BroadcastCondition(hiPre.workCond);
    if (hiPre.doneCond) SDL_BroadcastCondition(hiPre.doneCond);
    n = hiPre.workersStarted;
    for (int i = 0; i < n; ++i) {
        threads[i] = hiPre.workers[i];
        hiPre.workers[i] = NULL;
    }
    hiPre.workersStarted = 0;
    SDL_UnlockMutex(hiPre.lock);
    for (int i = 0; i < n; ++i) {
        if (threads[i]) SDL_WaitThread(threads[i], NULL);
    }
}

static void hiPreShutdown(void) {
    hiPreStopWorkers();
    if (vk.device != VK_NULL_HANDLE) {
        for (int i = 0; i < hiPre.count; ++i) {
            if (hiPre.items[i].pre != VK_NULL_HANDLE && hiPre.items[i].pre != hiPre.items[i].base)
                vkDestroyPipeline(vk.device, hiPre.items[i].pre, NULL);
        }
    }
    free(hiPre.items);
    if (hiPre.doneCond) SDL_DestroyCondition(hiPre.doneCond);
    if (hiPre.workCond) SDL_DestroyCondition(hiPre.workCond);
    if (hiPre.lock) SDL_DestroyMutex(hiPre.lock);
    memset(&hiPre, 0, sizeof(hiPre));
}

static VkPipeline makeHiPipelineInternal(const uint32_t* vs, size_t vsSize, const uint32_t* fs, size_t fsSize,
                                         int vertices, int depth, HiVariant variant, VkSampleCountFlagBits samples,
                                         VkBool32 priority, unsigned step, int tileRoaa, int tileMaxScale) {
    /* 5: optional like 3, with the copy (R32_UINT) as its colour attachment (tileHiPass);
     * 6: the same with the scene's depth plane (R32_UINT) as a second one (tileHiDepthPass). */
    int attached = vertices == 5 ? 1 : vertices == 6 ? 2 : 0;
    if(attached)vertices=3;
    int shared = vertices == HI_PIPELINE_SHARED;
    if (shared) vertices = 3;
    int optional = vertices >= 3;
    if(optional)vertices-=2;
    optional = optional || making.optional;
    VkShaderModule vm = shaderModuleFor(vs, vsSize, optional);
    VkShaderModule fm = vm != VK_NULL_HANDLE ? shaderModuleFor(fs, fsSize, optional) : VK_NULL_HANDLE;
    if (fm == VK_NULL_HANDLE) {
        if (vm != VK_NULL_HANDLE) vkDestroyShaderModule(vk.device, vm, NULL);
        return VK_NULL_HANDLE;
    }
    VkPipelineShaderStageCreateInfo stages[2] = {{.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO},
                                                 {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vm;
    stages[0].pName = "main";
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fm;
    stages[1].pName = "main";
    VkBool32 enabled = VK_TRUE;
    VkSpecializationMapEntry entry = {0, 0, sizeof(enabled)};
    VkSpecializationInfo enableSpec = {1, &entry, sizeof(enabled), &enabled};
    VkSpecializationMapEntry nativeEntry = {2, 0, sizeof(enabled)};
    VkSpecializationInfo nativeSpec = {1, &nativeEntry, sizeof(enabled), &enabled};
    VkSpecializationMapEntry nativeOnlyEntry = {3, 0, sizeof(enabled)};
    VkSpecializationInfo nativeOnlySpec = {1, &nativeOnlyEntry, sizeof(enabled), &enabled};
    uint32_t sampleCount = (uint32_t)samples;
    VkSpecializationMapEntry sampleEntry = {1, 0, sizeof(sampleCount)};
    VkSpecializationInfo sampleSpec = {1, &sampleEntry, sizeof(sampleCount), &sampleCount};
    struct { uint32_t samples; VkBool32 native; } msaaNativeData = {sampleCount, VK_TRUE};
    VkSpecializationMapEntry msaaNativeEntries[2] = {
        {1, 0, sizeof(msaaNativeData.samples)},
        {2, sizeof(msaaNativeData.samples), sizeof(msaaNativeData.native)},
    };
    VkSpecializationInfo msaaNativeSpec = {2, msaaNativeEntries, sizeof(msaaNativeData), &msaaNativeData};
    if (priority) stages[0].pSpecializationInfo = &enableSpec;
    // At 2x the general shader's larger edge filters can never contribute.
    // On limited tile devices both the unit and 2x pipelines are required.
    int fixedScale = (variant == HI_UNIT_SCALE || variant == HI_UNIT_NATIVE) ? 1 : 2;
    VkSpecializationInfo scaleSpec = {1, &entry, sizeof(fixedScale), &fixedScale};
    struct { int fixedScale; VkBool32 nativeOnly; } scaleNativeData = {fixedScale, VK_TRUE};
    VkSpecializationMapEntry scaleNativeEntries[2] = {
        {0, 0, sizeof(scaleNativeData.fixedScale)},
        {3, sizeof(scaleNativeData.fixedScale), sizeof(scaleNativeData.nativeOnly)},
    };
    VkSpecializationInfo scaleNativeSpec = {2, scaleNativeEntries, sizeof(scaleNativeData), &scaleNativeData};
    if (variant == HI_UNIT_NATIVE || (variant == HI_NATIVE_ONLY && attached && tileMaxScale == 2))
        stages[1].pSpecializationInfo = &scaleNativeSpec;
    else if (variant == HI_NATIVE_ONLY)
        stages[1].pSpecializationInfo = &nativeOnlySpec;
    else if (variant == HI_UNIT_SCALE || (attached && tileMaxScale == 2))
        stages[1].pSpecializationInfo = &scaleSpec;
    if (samples > VK_SAMPLE_COUNT_1_BIT && variant == HI_NATIVE_TRUE)
        stages[1].pSpecializationInfo = &msaaNativeSpec;
    else if (samples > VK_SAMPLE_COUNT_1_BIT)
        stages[1].pSpecializationInfo = &sampleSpec;
    else if (variant == HI_NATIVE_TRUE)
        stages[1].pSpecializationInfo = &nativeSpec;
    VkVertexInputBindingDescription binding = {0, sizeof(HiVertex), VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription attrs[16] = {
        {0, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(HiVertex, x)},
        {1, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(HiVertex, u)},
        {2, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(HiVertex, r)},
        {3, 0, VK_FORMAT_R32_UINT, offsetof(HiVertex, mode)},
        {4, 0, VK_FORMAT_R32_UINT, offsetof(HiVertex, tex)},
        {5, 0, VK_FORMAT_R32_UINT, offsetof(HiVertex, texWindow)},
        {6, 0, VK_FORMAT_R32_UINT, offsetof(HiVertex, clipMin)},
        {7, 0, VK_FORMAT_R32_UINT, offsetof(HiVertex, clipMax)},
        {8, 0, VK_FORMAT_R32_UINT, offsetof(HiVertex, uvMin)},
        {9, 0, VK_FORMAT_R32_UINT, offsetof(HiVertex, uvMax)},
        {10, 0, VK_FORMAT_R32_UINT, offsetof(HiVertex, wideTex)},
        {11, 0, VK_FORMAT_R32_UINT, offsetof(HiVertex, wideEdge)},
        {12, 0, VK_FORMAT_R32_SFLOAT, offsetof(HiVertex, w)},
        {13, 0, VK_FORMAT_R32G32B32A32_UINT, offsetof(HiVertex, sample)},
        {14, 0, VK_FORMAT_R32_UINT, offsetof(HiVertex, rasterShift)},
        {15, 0, VK_FORMAT_R32_SFLOAT, offsetof(HiVertex, z)},
    };
    VkPipelineVertexInputStateCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    if (vertices) {
        vi.vertexBindingDescriptionCount = 1;
        vi.pVertexBindingDescriptions = &binding;
        vi.vertexAttributeDescriptionCount = depth ? 16 : 15;
        vi.pVertexAttributeDescriptions = attrs;
    }
    VkPipelineInputAssemblyStateCreateInfo ia = {.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = 1;
    vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms = {.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = samples;
    VkPipelineColorBlendAttachmentState att[2] = {{0}};
    for (int i = 0; i < 2; i++)
        att[i].colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT |
                                VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo cb = {.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = (uint32_t)attached;
    cb.pAttachments = att;
    int roaa = 0;
#ifdef VK_EXT_rasterization_order_attachment_access
    if (tileRoaa && attached && step == VK_FAIL_TILE) {
        roaa = 1;
        cb.flags = VK_PIPELINE_COLOR_BLEND_STATE_CREATE_RASTERIZATION_ORDER_ATTACHMENT_ACCESS_BIT_EXT;
    }
#endif
    VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo ds = {.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    ds.dynamicStateCount = 2;
    ds.pDynamicStates = dyn;
    VkFormat colorFormats[2] = {VK_FORMAT_R32_UINT, VK_FORMAT_R32_UINT};
    VkPipelineRenderingCreateInfo ri = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    ri.colorAttachmentCount = (uint32_t)attached;
    ri.pColorAttachmentFormats = colorFormats;
    ri.depthAttachmentFormat = priority ? VK_FORMAT_D16_UNORM : VK_FORMAT_UNDEFINED;
    VkPipelineDepthStencilStateCreateInfo depthState = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
        .depthTestEnable = priority, .depthWriteEnable = priority, .depthCompareOp = VK_COMPARE_OP_LESS,
    };
    VkGraphicsPipelineCreateInfo gi = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    gi.pNext = roaa ? NULL : &ri;
    if (roaa) {
        gi.renderPass = attached == 2 ? vk.roaa.pass32Depth : vk.roaa.pass32;
        gi.subpass = 0;
    }
    gi.stageCount = 2;
    gi.pStages = stages;
    gi.pVertexInputState = &vi;
    gi.pInputAssemblyState = &ia;
    gi.pViewportState = &vp;
    gi.pRasterizationState = &rs;
    gi.pMultisampleState = &ms;
    gi.pDepthStencilState = priority ? &depthState : NULL;
    gi.pColorBlendState = &cb;
    gi.pDynamicState = &ds;
    gi.layout = roaa ? vk.roaa.hiLayout : (shared ? hiShared.layout : vk.hiLayout);
    VkPipeline p = VK_NULL_HANDLE;
    VkResult result = createDrawPipeline(&gi, &p);
    if(!optional) { VK_CHECK(result); }
    else if(result!=VK_SUCCESS) {
        if(p!=VK_NULL_HANDLE)vkDestroyPipeline(vk.device,p,NULL);
        p=VK_NULL_HANDLE;
        makingNote(result);
    }
    vkDestroyShaderModule(vk.device, vm, NULL);
    vkDestroyShaderModule(vk.device, fm, NULL);
    return p;
}

static VkPipeline makeHiPipelineWithPre(const uint32_t* vs, size_t vsSize, const uint32_t* fs, size_t fsSize,
                                        const uint32_t* preFs, size_t preFsSize, int vertices, int depth,
                                        HiVariant variant, VkSampleCountFlagBits samples, VkBool32 priority) {
    int tileRoaa = making.step == VK_FAIL_TILE ? vk.tileRoaa : 0;
    VkPipeline p = makeHiPipelineInternal(vs, vsSize, fs, fsSize, vertices, depth, variant, samples, priority,
                                          making.step, tileRoaa, vk.tileMaxScale);
    if (p != VK_NULL_HANDLE && !making.warming) {
        if (!preFs) (void)hiPreShaderFor(fs, &preFs, &preFsSize);
        if (preFs)
            hiPreRemember(p, vs, vsSize, preFs, preFsSize, vertices, depth, variant, samples, priority,
                          making.step, tileRoaa, vk.tileMaxScale);
    }
    return p;
}

static VkPipeline makeHiPipeline(const uint32_t* vs, size_t vsSize, const uint32_t* fs, size_t fsSize, int vertices,
                                int depth, HiVariant variant, VkSampleCountFlagBits samples, VkBool32 priority) {
    return makeHiPipelineWithPre(vs, vsSize, fs, fsSize, NULL, 0, vertices, depth, variant, samples, priority);
}

static VkPipeline hiPreCompileOne(const HiPreEntry* spec, int background) {
    if (closingDevice()) {
        SDL_LockMutex(hiPre.lock);
        --hiPre.pending;
        for (int i = 0; i < hiPre.count; ++i) {
            if (hiPre.items[i].base == spec->base && hiPre.items[i].gen == spec->gen &&
                hiPre.items[i].state == HI_PRE_BUILDING) {
                hiPre.items[i].state = HI_PRE_IDLE;
                break;
            }
        }
        if (hiPre.doneCond) SDL_BroadcastCondition(hiPre.doneCond);
        SDL_UnlockMutex(hiPre.lock);
        return spec->base;
    }
    uint64_t t0 = SDL_GetTicksNS();
    Making before = makingBegin(spec->step, 1);
    VkPipeline made = makeHiPipelineInternal(spec->vs, spec->vsSize, spec->preFs, spec->preFsSize,
                                             spec->vertices, spec->depth, spec->variant,
                                             spec->samples, spec->priority,
                                             spec->step, spec->tileRoaa, spec->tileMaxScale);
    VkResult refused = makingRefused();
    makingEnd(before);
    double ms = (double)(SDL_GetTicksNS() - t0) / 1e6;
    VkPipeline discard = VK_NULL_HANDLE, result = spec->base;
    int logOk = 0, logRefuse = 0;
    SDL_LockMutex(hiPre.lock);
    --hiPre.pending;
    int idx = -1;
    for (int i = 0; i < hiPre.count; ++i) {
        if (hiPre.items[i].base == spec->base && hiPre.items[i].gen == spec->gen) { idx = i; break; }
    }
    if (idx < 0 || hiPre.stopping || closingDevice()) {
        discard = made;
        if (idx >= 0 && hiPre.items[idx].state == HI_PRE_BUILDING)
            hiPre.items[idx].state = HI_PRE_IDLE;
    } else if (hiPre.items[idx].pre != VK_NULL_HANDLE) {
        result = hiPre.items[idx].pre;
        hiPre.items[idx].state = HI_PRE_READY;
        discard = made;
    } else if (made != VK_NULL_HANDLE) {
        hiPre.items[idx].pre = made;
        hiPre.items[idx].state = HI_PRE_READY;
        result = made;
        logOk = 1;
    } else {
        hiPre.items[idx].state = HI_PRE_FAILED;
        if (!hiPre.refuseLogged) { hiPre.refuseLogged = 1; logRefuse = 1; }
    }
    if (hiPre.doneCond) SDL_BroadcastCondition(hiPre.doneCond);
    SDL_UnlockMutex(hiPre.lock);
    if (discard != VK_NULL_HANDLE && vk.device != VK_NULL_HANDLE) vkDestroyPipeline(vk.device, discard, NULL);
    if (logOk) gpuLog("vulkan: pre-shader look pipeline built in %.1f ms%s", ms, background ? " (background)" : "");
    if (logRefuse) gpuLog("vulkan: pre-shader look pipeline refused (VkResult %d): drawing without pre-shader look", (int)refused);
    return result;
}

static int SDLCALL hiPreWorker(void* unused) {
    (void)unused;
    for (;;) {
        HiPreEntry spec;
        int have = 0;
        SDL_LockMutex(hiPre.lock);
        while (!hiPre.stopping && !closingDevice()) {
            int idx = -1;
            for (int i = 0; i < hiPre.count; ++i) {
                if (hiPre.items[i].state == HI_PRE_QUEUED) { idx = i; break; }
            }
            if (idx >= 0) {
                hiPre.items[idx].state = HI_PRE_BUILDING;
                spec = hiPre.items[idx];
                have = 1;
                break;
            }
            SDL_WaitCondition(hiPre.workCond, hiPre.lock);
        }
        SDL_UnlockMutex(hiPre.lock);
        if (!have) break;
        (void)hiPreCompileOne(&spec, 1);
    }
    return 0;
}

static int hiPreStartWorkersLocked(void) {
    if (hiPre.workersStarted > 0) return 1;
    if (hiPre.stopping || !hiPre.workCond || !hiPre.doneCond) return 0;
    int want = vkParallelPipelines() ? SDL_GetNumLogicalCPUCores() - 1 : 1;
    if (want < 1) want = 1;
    if (want > HI_PRE_MAX_WORKERS) want = HI_PRE_MAX_WORKERS;
    for (int i = 0; i < want; ++i) {
        SDL_Thread* t = hostThreadCreate(hiPreWorker, "pre-shader look", NULL);
        if (!t) break;
        hiPre.workers[hiPre.workersStarted++] = t;
    }
    return hiPre.workersStarted > 0;
}

VkPipeline hiPipelineFor(VkPipeline pipeline) {
    if (!vk.hiPreDraw || pipeline == VK_NULL_HANDLE || !hiPre.lock) return pipeline;
    HiPreEntry spec;
    int buildSync = 0;
    SDL_LockMutex(hiPre.lock);
    for (;;) {
        int idx = -1;
        for (int i = 0; i < hiPre.count; ++i) {
            if (hiPre.items[i].base == pipeline) { idx = i; break; }
        }
        if (idx < 0 || hiPre.stopping) {
            SDL_UnlockMutex(hiPre.lock);
            return pipeline;
        }
        HiPreEntry* e = &hiPre.items[idx];
        if (e->state == HI_PRE_READY && e->pre != VK_NULL_HANDLE) {
            VkPipeline cached = e->pre;
            SDL_UnlockMutex(hiPre.lock);
            return cached;
        }
        if (e->state == HI_PRE_FAILED) {
            SDL_UnlockMutex(hiPre.lock);
            return pipeline;
        }
        if (e->state == HI_PRE_QUEUED || e->state == HI_PRE_BUILDING) {
            if (hiPre.async || !hiPre.doneCond) {
                SDL_UnlockMutex(hiPre.lock);
                return pipeline; /* draw without the option until ready */
            }
            SDL_WaitCondition(hiPre.doneCond, hiPre.lock);
            continue;
        }
        if (hiPre.async && hiPreStartWorkersLocked()) {
            e->state = HI_PRE_QUEUED;
            ++hiPre.pending;
            SDL_SignalCondition(hiPre.workCond);
            SDL_UnlockMutex(hiPre.lock);
            return pipeline; /* draw without the option until ready */
        }
        e->state = HI_PRE_BUILDING;
        ++hiPre.pending;
        spec = *e;
        buildSync = 1;
        break;
    }
    SDL_UnlockMutex(hiPre.lock);
    if (!buildSync) return pipeline;
    return hiPreCompileOne(&spec, 0);
}
VkPipeline createHiPipelineDepth(const uint32_t* vs, size_t vsSize, const uint32_t* fs, size_t fsSize,
                                        int vertices, int depth) {
    return makeHiPipeline(vs, vsSize, fs, fsSize, vertices, depth, HI_GENERAL, VK_SAMPLE_COUNT_1_BIT, VK_FALSE);
}
VkPipeline createHiPipelineDepthPre(const uint32_t* vs, size_t vsSize, const uint32_t* fs, size_t fsSize,
                                    const uint32_t* preFs, size_t preFsSize, int vertices, int depth) {
    return makeHiPipelineWithPre(vs, vsSize, fs, fsSize, preFs, preFsSize, vertices, depth, HI_GENERAL,
                                 VK_SAMPLE_COUNT_1_BIT, VK_FALSE);
}
VkPipeline createHiPipelineNative(const uint32_t* vs, size_t vsSize, const uint32_t* fs, size_t fsSize,
                                         int vertices, int depth) {
    return makeHiPipeline(vs, vsSize, fs, fsSize, vertices, depth, HI_NATIVE_ONLY, VK_SAMPLE_COUNT_1_BIT, VK_FALSE);
}
VkPipeline createHiPipelineNativePre(const uint32_t* vs, size_t vsSize, const uint32_t* fs, size_t fsSize,
                                     const uint32_t* preFs, size_t preFsSize, int vertices, int depth) {
    return makeHiPipelineWithPre(vs, vsSize, fs, fsSize, preFs, preFsSize, vertices, depth, HI_NATIVE_ONLY,
                                 VK_SAMPLE_COUNT_1_BIT, VK_FALSE);
}

static VkPipeline createHiPipeline(const uint32_t* vs, size_t vsSize, const uint32_t* fs, size_t fsSize, int vertices) {
    return createHiPipelineDepth(vs, vsSize, fs, fsSize, vertices, hiPipelineDepth);
}


static SDL_Thread* hiSharedThread;

static VkPipeline hiSharedCompileMsaa(int samples, int depth, int native) {
    const uint32_t* vs = depth ? hiresDepthVertSpv : hiresVertSpv;
    size_t vsSize = depth ? sizeof(hiresDepthVertSpv) : sizeof(hiresVertSpv);
    const uint32_t* fs = depth ? xgSpv_hires_shared_depth_msaa_frag : xgSpv_hires_shared_msaa_frag;
    size_t fsSize = depth ? sizeof(xgSpv_hires_shared_depth_msaa_frag) : sizeof(xgSpv_hires_shared_msaa_frag);
    return makeHiPipeline(vs, vsSize, fs, fsSize, HI_PIPELINE_SHARED, depth,
                          native ? HI_NATIVE_TRUE : HI_GENERAL, (VkSampleCountFlagBits)samples, VK_FALSE);
}

typedef struct {
    int kind;
} HiSharedTask;

typedef struct {
    HiSharedTask tasks[8];
    int count;
    SDL_AtomicInt next;
} HiSharedPool;

static int SDLCALL hiSharedWorker(void* arg) {
    HiSharedPool* pool = arg;
    for (;;) {
        if (closingDevice()) break;
        int idx = SDL_AddAtomicInt(&pool->next, 1);
        if (idx >= pool->count) break;
        int kind = pool->tasks[idx].kind;
        int rate = hiShared.wantMsaa == 4;
        switch (kind) {
        case 0:
            hiShared.pipeline[0] = makeHiPipeline(hiresVertSpv, sizeof(hiresVertSpv),
                xgSpv_hires_shared_interlock_frag, sizeof(xgSpv_hires_shared_interlock_frag),
                HI_PIPELINE_SHARED, 0, HI_GENERAL, VK_SAMPLE_COUNT_1_BIT, VK_FALSE);
            break;
        case 1:
            hiShared.pipeline[1] = makeHiPipeline(hiresDepthVertSpv, sizeof(hiresDepthVertSpv),
                xgSpv_hires_shared_depth_interlock_frag, sizeof(xgSpv_hires_shared_depth_interlock_frag),
                HI_PIPELINE_SHARED, 1, HI_GENERAL, VK_SAMPLE_COUNT_1_BIT, VK_FALSE);
            break;
        case 2:
            hiShared.nativeDraw[0][0] = makeHiPipeline(hiresVertSpv, sizeof(hiresVertSpv),
                hiresInterlockFragSpv, sizeof(hiresInterlockFragSpv), 3, 0, HI_NATIVE_TRUE, VK_SAMPLE_COUNT_1_BIT, VK_FALSE);
            break;
        case 3:
            hiShared.nativeDraw[0][1] = makeHiPipeline(hiresWideVertSpv, sizeof(hiresWideVertSpv),
                hiresWideInterlockFragSpv, sizeof(hiresWideInterlockFragSpv), 4, 0, HI_NATIVE_TRUE, VK_SAMPLE_COUNT_1_BIT, VK_FALSE);
            break;
        case 4:
            hiShared.nativeDraw[1][0] = makeHiPipeline(hiresDepthVertSpv, sizeof(hiresDepthVertSpv),
                xgSpv_hires_depth_interlock_frag, sizeof(xgSpv_hires_depth_interlock_frag), 3, 1, HI_NATIVE_TRUE, VK_SAMPLE_COUNT_1_BIT, VK_FALSE);
            break;
        case 5:
            hiShared.nativeDraw[1][1] = makeHiPipeline(hiresWideDepthVertSpv, sizeof(hiresWideDepthVertSpv),
                xgSpv_hires_wide_depth_interlock_frag, sizeof(xgSpv_hires_wide_depth_interlock_frag), 4, 1, HI_NATIVE_TRUE, VK_SAMPLE_COUNT_1_BIT, VK_FALSE);
            break;
        case 6:
            hiShared.nativeShared[0] = makeHiPipeline(hiresVertSpv, sizeof(hiresVertSpv),
                xgSpv_hires_shared_interlock_frag, sizeof(xgSpv_hires_shared_interlock_frag),
                HI_PIPELINE_SHARED, 0, HI_NATIVE_TRUE, VK_SAMPLE_COUNT_1_BIT, VK_FALSE);
            break;
        case 7:
            hiShared.nativeShared[1] = makeHiPipeline(hiresDepthVertSpv, sizeof(hiresDepthVertSpv),
                xgSpv_hires_shared_depth_interlock_frag, sizeof(xgSpv_hires_shared_depth_interlock_frag),
                HI_PIPELINE_SHARED, 1, HI_NATIVE_TRUE, VK_SAMPLE_COUNT_1_BIT, VK_FALSE);
            break;
        case 8:
            hiShared.msaa[rate][0] = hiSharedCompileMsaa(hiShared.wantMsaa, 0, 0);
            if (!closingDevice() && hiShared.msaa[rate][0])
                hiShared.nativeMsaa[rate][0] = hiSharedCompileMsaa(hiShared.wantMsaa, 0, 1);
            break;
        case 9:
            hiShared.msaa[rate][1] = hiSharedCompileMsaa(hiShared.wantMsaa, 1, 0);
            if (!closingDevice() && hiShared.msaa[rate][1])
                hiShared.nativeMsaa[rate][1] = hiSharedCompileMsaa(hiShared.wantMsaa, 1, 1);
            break;
        }
    }
    return 0;
}

int vkParallelPipelines(void) {
    if (vk.failTest || SDL_GetNumLogicalCPUCores() < 4) return 0;
    /* Cached pipeline deserialisation runs under a single driver cache lock;
     * worker pools on a warm cache only add contention. */
    if (pipelineCacheTaken() > 0) return 0;
    return 1;
}

static void hiSharedRunPool(HiSharedPool* pool) {
    if (pool->count == 0 || closingDevice()) return;
    SDL_Thread* threads[5] = {NULL};
    int want = (pool->count > 1 && vkParallelPipelines()) ? pool->count - 1 : 0;
    int cap = (vk.intelMesa && pipelineCacheTaken() == 0 && SDL_GetNumLogicalCPUCores() >= 8) ? 5 : 3;
    if (want > cap) want = cap;
    for (int i = 0; i < want; ++i)
        threads[i] = hostThreadCreate(hiSharedWorker, "hi shared worker", pool);
    hiSharedWorker(pool);
    for (int i = 0; i < want; ++i)
        if (threads[i]) SDL_WaitThread(threads[i], NULL);
}

static int SDLCALL hiSharedBuildRun(void* unused) {
    (void)unused;
    if (hiShared.wantShared) {
        HiSharedPool first = {0};
        first.tasks[first.count++] = (HiSharedTask){0};
        first.tasks[first.count++] = (HiSharedTask){1};
        hiSharedRunPool(&first);
        if (!hiShared.pipeline[0] && !hiShared.pipeline[1]) return 0;
    }
    HiSharedPool rest = {0};
    if (hiShared.pipeline[0]) rest.tasks[rest.count++] = (HiSharedTask){6};
    if (hiShared.pipeline[1]) rest.tasks[rest.count++] = (HiSharedTask){7};
    rest.tasks[rest.count++] = (HiSharedTask){2};
    rest.tasks[rest.count++] = (HiSharedTask){3};
    rest.tasks[rest.count++] = (HiSharedTask){4};
    rest.tasks[rest.count++] = (HiSharedTask){5};
    if (hiShared.wantShared && hiShared.wantMsaa) {
        for (int depth = 0; depth < hiShared.wantDepths; ++depth)
            if (hiShared.pipeline[depth]) rest.tasks[rest.count++] = (HiSharedTask){8 + depth};
    }
    hiSharedRunPool(&rest);
    return 0;
}

static void hiSharedReady(void) {
    if (!hiSharedThread) return;
    SDL_WaitThread(hiSharedThread, NULL);
    hiSharedThread = NULL;
    if (hiShared.wantShared && !hiShared.pipeline[0] && !hiShared.pipeline[1] && hiShared.layout) {
        vkDestroyPipelineLayout(vk.device, hiShared.layout, NULL);
        hiShared.layout = VK_NULL_HANDLE;
    }
    hiShared.wantShared = hiShared.wantMsaa = hiShared.wantDepths = 0;
}

static void hiSharedInit(void) {
    hiSharedThread = NULL;
    hiShared.wantShared = hiShared.wantMsaa = hiShared.wantDepths = 0;
    if (!vk.interlock || vk.hiUnavailable) return;
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(vk.physical, &props);
    /* The native texture specialization also works for separate draws.
     * NVIDIA benefits even when the two viewports cannot share a pass.
     * An explicit switch still selects or disables both optimizations. */
    int nvidia = props.vendorID == 0x10de;
    if (!envFlagOr("XG_VK_HI_SHARED", nvidia || props.vendorID == 0x8086)) return;
    if (!nvidia || envFlag("XG_VK_HI_SHARED")) {
        if (vk.limits.maxPerStageDescriptorStorageImages < 9 || vk.limits.maxDescriptorSetStorageImages < 9 ||
            vk.limits.maxBoundDescriptorSets < 4) return;
        VkDescriptorSetLayout sets[] = {vk.setLayout, vk.movieSetLayout, vk.movieSetLayout, vk.orderedLayout};
        VkPushConstantRange push = {VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                    0, sizeof(HiSharedConstants)};
        VkPipelineLayoutCreateInfo layout = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
            .setLayoutCount = 4, .pSetLayouts = sets, .pushConstantRangeCount = 1, .pPushConstantRanges = &push};
        if (vkCreatePipelineLayout(vk.device, &layout, NULL, &hiShared.layout) != VK_SUCCESS) {
            hiShared.layout = VK_NULL_HANDLE;
            return;
        }
        hiShared.wantShared = 1;
        int samples = hiresSceneMsaa();
        if ((samples == 2 || samples == 4) &&
            (vk.limits.framebufferNoAttachmentsSampleCounts & (unsigned)samples) != 0 &&
            hiresStartupScale() != 1) {
            hiShared.wantMsaa = samples;
            hiShared.wantDepths = sceneWantsCopy() ? 2 : 1;
        }
    }
    hiSharedThread = hostThreadCreate(hiSharedBuildRun, "hi shared", NULL);
    if (!hiSharedThread) {
        hiSharedBuildRun(NULL);
        if (hiShared.wantShared && !hiShared.pipeline[0] && !hiShared.pipeline[1] && hiShared.layout) {
            vkDestroyPipelineLayout(vk.device, hiShared.layout, NULL);
            hiShared.layout = VK_NULL_HANDLE;
        }
        hiShared.wantShared = hiShared.wantMsaa = hiShared.wantDepths = 0;
    }
}

/* ---- command recording ------------------------------------------------------------ */

FrameCtx* frame(void) {
    return &vk.frames[vk.cur];
}

/* First-person look focuses where the view's centre is (scene.c,
 * PC_SCENE_FOCUS_CENTRE): FOCUS_SPAN x FOCUS_SPAN PS1 pixels of the copy's
 * depth image round that centre are copied out with the frame
 * (sceneFocusRead), and once the device is done with it the median of what
 * was drawn there, the sky and flat pictures left out, is the next focus. One
 * texel per PS1 pixel, its middle one, so every resolution measures alike. */
static void focusHarvest(FrameCtx* f) {
    if (!f->focusPending) return;
    f->focusPending = 0;
    const uint32_t* t = (const uint32_t*)f->focusRead.map;
    int n = f->focusN, side = FOCUS_SPAN * n, count = 0;
    uint32_t z[FOCUS_SPAN * FOCUS_SPAN];
    for (int j = 0; j < FOCUS_SPAN; j++)
        for (int i = 0; i < FOCUS_SPAN; i++) {
            uint32_t raw = t[(size_t)(j * n + n / 2) * side + i * n + n / 2];
            if (raw == 0u || raw == 0xFFFFFFFFu) continue; /* a flat picture, or nothing drawn (dof.comp) */
            raw &= 0x0FFFFFFFu;                           /* without a figure's mark and hires.frag's DEPTH_LIT, DEPTH_WET */
            int k = count++;
            for (; k > 0 && z[k - 1] > raw; k--) z[k] = z[k - 1];
            z[k] = raw;
        }
    if (count > 0) sceneFocusMeasured((float)z[count / 2] / 16.0f);
}

/* 'Keep contrast' (xg-rgcf.5.32): once the device is done with a frame, the
 * ends of its picture's range (light.comp pass 26, in the frame's span buffer)
 * go to the scene (sceneRangeMeasured) with the line that frame was shown with. */
static void rangeHarvest(FrameCtx* f) {
    if (!f->rangePending) return;
    f->rangePending = 0;
    float measured[RANGE_MEASURES]; /* light.comp RANGE_SLOT + 1 and + 2, as they lie */
    memcpy(measured, f->spans.map + f->rangeAt, sizeof(measured));
    sceneRangeMeasured(measured, f->rangeUsed, f->rangeGen, f->rangeSeq);
}

static void waitFrameFor(FrameCtx* f, int reason) {
    if (f->submitted) {
        uint64_t began = cpuTimingOn && cpuTimingFromEnv() ? SDL_GetTicksNS() : 0;
        CPU_TIME_BEGIN(CPU_GPUWAIT);
        VK_CHECK(vkWaitForFences(vk.device, 1, &f->fence, VK_TRUE, UINT64_MAX));
        CPU_TIME_END(CPU_GPUWAIT);
        if (began) cpuTimeVkCall(reason, began);
        f->submitted = 0;
    }
}

void waitFrame(FrameCtx* f) {
    waitFrameFor(f, CPU_VK_SYNC);
}

#define HI_DIRECT_SETS 32
#define HI_DIRECT_BYTES ((uint64_t)256 << 20) /* the scratch image at most */

/* The pool of the direct passes' sets: one per scratch image. */
static int hiDirectPool(void) {
    VkDescriptorPoolSize size = {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 2 * HI_DIRECT_SETS};
    VkDescriptorPoolCreateInfo pi = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pi.maxSets = HI_DIRECT_SETS;
    pi.poolSizeCount = 1;
    pi.pPoolSizes = &size;
    vk.direct.sets = 0;
    vk.direct.set = VK_NULL_HANDLE;
    if (vkCreateDescriptorPool(vk.device, &pi, NULL, &vk.direct.pool) != VK_SUCCESS) vk.direct.pool = VK_NULL_HANDLE;
    return vk.direct.pool != VK_NULL_HANDLE;
}

/* The direct passes' scratch images (hiDirectScratch: the words, and the
 * depths if that one is made) in a set of their own from their pool, for
 * the copy back. 0: the pool has none left. */
static int hiDirectSet(VkImageView view, VkImageView depthView) {
    if (vk.direct.pool == VK_NULL_HANDLE) return 0;
    VkDescriptorSet set = VK_NULL_HANDLE;
    VkDescriptorSetAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool = vk.direct.pool;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &vk.direct.setLayout;
    if (vk.direct.sets == HI_DIRECT_SETS || vkAllocateDescriptorSets(vk.device, &ai, &set) != VK_SUCCESS) return 0;
    VkDescriptorImageInfo info[2] = {{.imageView = view, .imageLayout = VK_IMAGE_LAYOUT_GENERAL},
                                     {.imageView = depthView, .imageLayout = VK_IMAGE_LAYOUT_GENERAL}};
    VkWriteDescriptorSet write[2];
    for (int i = 0; i < 2; i++)
        write[i] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set,
            .dstBinding = (uint32_t)i, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
            .pImageInfo = &info[i]};
    vkUpdateDescriptorSets(vk.device, depthView != VK_NULL_HANDLE ? 2 : 1, write, 0, NULL);
    vk.direct.set = set;
    vk.direct.sets++;
    return 1;
}

static int recycleCapture(VkImage* image, VkDeviceMemory* memory, VkImageView* view);
static void destroyReplacedCanvas(VkImage* image, VkDeviceMemory* memory, VkImageView* view);

/* A canvas replaced without idling the device (growth or Auto resize):
 * each frame context's set names it until that context records again, and
 * it is freed once every context has finished what it recorded before
 * (each one's wait here), or at the next idle (frame -1). */
static void hiFrameDone(int frame) {
    for (int i = 0; i < (int)(sizeof(vk.hiRetired) / sizeof(vk.hiRetired[0])); i++) {
        if (vk.hiRetired[i].image == VK_NULL_HANDLE) continue;
        vk.hiRetired[i].pending &= frame < 0 ? 0 : ~(1u << frame);
        if (!vk.hiRetired[i].pending) {
            if (vk.recycleWide && !closingDevice() &&
                recycleCapture(&vk.hiRetired[i].image, &vk.hiRetired[i].memory, &vk.hiRetired[i].view)) continue;
            destroyReplacedCanvas(&vk.hiRetired[i].image, &vk.hiRetired[i].memory, &vk.hiRetired[i].view);
        }
    }
    for (int i = 0; i < (int)(sizeof(vk.direct.retired) / sizeof(vk.direct.retired[0])); i++) {
        if (vk.direct.retired[i].image == VK_NULL_HANDLE) continue;
        vk.direct.retired[i].pending &= frame < 0 ? 0 : ~(1u << frame);
        if (!vk.direct.retired[i].pending) {
            destroyImage(&vk.direct.retired[i].image, &vk.direct.retired[i].memory, &vk.direct.retired[i].view);
        }
    }
    if (frame < 0 && vk.direct.sets > 1) {
        /* Idle: nothing recorded names a scratch image's set any more. The
         * pool starts over with the current image's, so the images a long
         * session goes through (a scale change, a larger draw area) never
         * use it up; without a set the image goes too, and is made again. */
        vkDestroyDescriptorPool(vk.device, vk.direct.pool, NULL);
        if (!hiDirectPool() || !hiDirectSet(vk.direct.view, vk.direct.depthView)) {
            destroyImage(&vk.direct.image, &vk.direct.memory, &vk.direct.view);
            destroyImage(&vk.direct.depthImage, &vk.direct.depthMemory, &vk.direct.depthView);
            vk.direct.w = vk.direct.h = 0;
        }
    }
    if (frame >= 0 && (vk.hiSetsStale & (1u << frame))) {
        FrameCtx* f = &vk.frames[frame];
        writeHiSet(f);
        /* A recycled view handle must not match an old scene binding. */
        memset(f->sceneViews, 0, sizeof(f->sceneViews));
        memset(f->sceneLightViews, 0, sizeof(f->sceneLightViews));
        memset(f->sceneLightPairViews, 0, sizeof(f->sceneLightPairViews));
        vk.hiSetsStale &= ~(1u << frame);
    }
}

/* Before a photo, finish the game's reads in submission order, as on
 * reuse of the contexts. The last scene can still be recording. */
void gvkSceneFocusFetch(void) {
    gvkSubmit();
    for (int i = 0; i < FRAMES; i++) {
        FrameCtx* f = &vk.frames[(vk.cur + i) % FRAMES];
        if (!f->focusPending) continue;
        waitFrame(f);
        focusHarvest(f);
    }
}

static struct {
    GvkAutoTime time;
    int n, failN;
} heldHi;

void gvkHiresHold(int put) {
    if (!put) {
        /* sceneHold has submitted the open recording. */
        for (int i = 0; i < FRAMES; i++) {
            FrameCtx* f = &vk.frames[(vk.cur + i) % FRAMES];
            if (!f->autoRecorded || f->autoEpoch != autoTime.epoch) continue;
            waitFrame(f);
            autoTimeHarvest(f);
        }
        heldHi.time = autoTime;
        heldHi.n = vk.hiN;
        heldHi.failN = vk.hiFailN;
    } else {
        /* An effect tried for the photo can be the first to need a copy. */
        int n = heldHi.n || !sceneWantsCopy() ? heldHi.n : 1;
        vk.hiFailN = heldHi.failN;
        if (vk.hiN != n) {
            gvkHiConfigure(n, vk.hiColor);
            /* Undo the retry at 1x, keeping any new failure. */
            if (n == 0 && !vk.hiFailN) vk.hiFailN = heldHi.failN;
        }
        /* Neither a late photo query nor one from an earlier restore counts. */
        uint64_t epoch = autoTime.epoch + 1;
        autoTime = heldHi.time;
        autoTime.epoch = epoch;
        autoTime.shownAt = vk.framesShown;
    }
}

/* The scene asks for a measure it is about to need (scene.c applies them in
 * frame order, RANGE_DELAY frames on): a context that still holds it is
 * waited for, unless it is the one being recorded. */
void gvkSceneRangeFetch(int gen, int seq) {
    for (int k = 0; k < FRAMES; k++) {
        FrameCtx* f = &vk.frames[k];
        if (!f->rangePending || f->rangeGen != gen || f->rangeSeq != seq || f->recording) continue;
        waitFrame(f);
        rangeHarvest(f);
    }
}

/* Three queued submissions can leave Wayland Mailbox without a free
 * image on a busy Radeon. Three waits over a refresh within a quarter
 * second indicate a burst. Retire the older of the last two submissions
 * for a second after each burst. Isolated waits must not keep renewing
 * this limit. Frame slots and readback/descriptor lifetimes stay intact. */
static void waitForRecording(FrameCtx* f) {
    uint64_t began = vk.radvWayland && presentNativeMailbox() ? SDL_GetTicksNS() : 0;
    if (began && vk.slowReuse[0] && began - vk.slowReuse[0] < SDL_NS_PER_SECOND)
        waitFrameFor(&vk.frames[(vk.cur + FRAMES - 2) % FRAMES], CPU_VK_REUSE);
    waitFrameFor(f, CPU_VK_REUSE);
    if (began) {
        uint64_t end = SDL_GetTicksNS();
        if (end - began > SDL_NS_PER_SECOND / 60) {
            if (vk.slowReuse[1] && end - vk.slowReuse[1] < SDL_NS_PER_SECOND / 4)
                vk.slowReuse[0] = end;
            vk.slowReuse[1] = vk.slowReuse[2];
            vk.slowReuse[2] = end;
        }
    }
}

VkCommandBuffer recording(void) {
    FrameCtx* f = frame();
    if (!f->recording) {
        waitForRecording(f);
        /* Done with (or idle since a wait that cleared `submitted`). */
        gtHarvest(f);
        autoTimeHarvest(f);
        focusHarvest(f);
        rangeHarvest(f);
        hiFrameDone((int)(f - vk.frames));
        VK_CHECK(vkResetFences(vk.device, 1, &f->fence));
        /* On Mesa Xe the last reset of a large recording can release a
         * 2 MiB slab. Getting it back during the next busy frame can take
         * seconds (xg-jwndy). Keep one completed recording in the pool,
         * using pass count as an estimate of command storage. Only swap
         * after the fence. The replacement always goes through reset. */
        if (vk.retained && f->passes > vk.peakPasses) {
            VkCommandBuffer spare = vk.retained;
            vk.retained = f->cmd;
            vk.peakPasses = f->passes;
            f->cmd = spare;
        }
        f->passes = 0;
        VK_CHECK(vkResetCommandBuffer(f->cmd, 0));
        VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        /* Leave startup and games without scene effects on the normal path.
         * The first scene may start partway through an existing recording. */
        bi.flags = vk.scene.depth[SCENE_NARROW] ? vk.sceneFrameUsage : VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        VK_CHECK(vkBeginCommandBuffer(f->cmd, &bi));
        if (f->queries == VK_NULL_HANDLE && gt.collect) {
            VkQueryPoolCreateInfo qi = {.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
            qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
            qi.queryCount = GT_QUERIES;
            if (vkCreateQueryPool(vk.device, &qi, NULL, &f->queries) != VK_SUCCESS) f->queries = VK_NULL_HANDLE;
            f->queryUsed = 0;
        }
        if (f->queries != VK_NULL_HANDLE) {
            vkCmdResetQueryPool(f->cmd, f->queries, 0, GT_QUERIES);
        }
        if (autoTime.on) {
            if (f->autoQueries == VK_NULL_HANDLE) {
                VkQueryPoolCreateInfo qi = {.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
                qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
                qi.queryCount = 2;
                if (vkCreateQueryPool(vk.device, &qi, NULL, &f->autoQueries) != VK_SUCCESS) {
                    gpuLog("vulkan: Auto GPU timing pool unavailable (using window limits)");
                    autoTime.available = 0;
                    gvkGpuTimeEnable(0);
                }
            }
            if (autoTime.on) {
                vkCmdResetQueryPool(f->cmd, f->autoQueries, 0, 2);
                vkCmdWriteTimestamp2(f->cmd, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, f->autoQueries, 0);
                f->autoRecorded = 1;
                f->autoEpoch = autoTime.epoch;
                f->autoFrame = autoTime.frame;
                f->autoScale = vk.hiN > 0 ? vk.hiN : 1;
            }
        }
        f->vertexUsed = 0;
        memset(f->interpolationRunUsed,0,sizeof(f->interpolationRunUsed));
        f->stagingUsed = 0;
        f->movieHiUsed = 0;
        f->resStageUsed = 0;
        f->resCopyCount = 0;
        f->mipJobCount = 0;
        f->mipPalUsed = 0;
        f->spanUsed = 0;
        f->sampleCount = 0;
        f->recording = 1;
        f->uses++;
    }
    return f->cmd;
}

void barrierIfNeeded(VkCommandBuffer cmd) {
    if (vk.needBarrier) {
        rasterBarrier(cmd);
        vk.needBarrier = 0;
    }
}

/* The wide target's draws of the current batch (wide.c), drawn after its
 * VRAM draws: the batch never reads what it writes, so their texels are the
 * ones the VRAM draws read. */
#define WIDE_MAX 65536
static GpuVertex wideBuf[WIDE_MAX];

/* The hi-res copy's draws of the current batch (hires.c), drawn after the
 * wide target's in passes of their own. */
#define HI_MAX 65536
static HiVertex hiBuf[HI_MAX];
static HiVertex hiWideBuf[HI_MAX];
static uint64_t hiSharedPackets[2][HI_MAX / 3]; /* each triangle's packet (hiSharedNote) */

/* The triangles of the command being drawn that its wide pass queued
 * (gvkHiFace), and what they were made from besides their vertices. */
#define HI_WIDE_FACES 8
static struct {
    int count, next;     /* `next`: the first the pass into VRAM has not come to */
    uint32_t first, n;   /* the last one queued into either list (n 0: it was not) */
    struct {
        uint32_t first, n; /* its vertices in hiWideBuf, sealed */
        unsigned edges;
        int moves;         /* sealed elsewhere it is the same (gp0SealMoves) */
        int sampled, filter, mipped;
        TextureSample sample;
        TexturePackMip mip;
    } at[HI_WIDE_FACES];
} hiWideFaces;

/* One of the 4:3 list's whose twin is in the wide list: its vertices are not
 * in hiBuf until the batch is drawn, and only if it is not left out then
 * (HiTwin). */
typedef struct {
    uint32_t narrow, wide, n;     /* its first vertex in each list, and how many */
    float dx, dy;                 /* from its place to its twin's */
    uint32_t shift, clipMin, clipMax, wideTex, wideEdge; /* what the 4:3 one has of its own (HiVertex) */
    uint32_t run[2];              /* multisampled: its run in each list (0: in none) */
    uint32_t frame;               /* HiTwin.number of the frame it is in, hiTwin.at[slot] */
    uint8_t slot, mipped, scene, left;
} HiFace;
static HiFace hiFaces[HI_MAX / 3];
static uint32_t hiFaceCount;
static void drawHiBatch(FrameCtx* f, int wide);
static void drawOrderedNative(FrameCtx* f, const GpuVertex* src, VkDeviceSize offset, uint32_t count, int wide);
static void wideTouch(int x1);
static int hiNativeSamples(const HiVertex* v, uint32_t count);

/* Vertex bytes the batch will still add at its end. */
static size_t pendingBytes(void) {
    return (size_t)vk.wideCount * sizeof(GpuVertex) + (size_t)(vk.hiCount + vk.hiWideCount) * sizeof(HiVertex) +
           2 * sizeof(GpuVertex);
}

/* With one writer per sample the plain shader can update the destination
 * directly. Keep the barriers between layers that may share pixels. */
static void drawIndependent(FrameCtx* f, const void* src, size_t stride, VkDeviceSize offset, uint32_t count,
                            int raster, VkViewport vp, int w, int h, int kind, int coarse, const void* constants,
                            uint32_t constantBytes, VkDescriptorSet targetSet, VkDescriptorSet depthSet) {
    VkCommandBuffer cmd = f->cmd;
    VkPipelineLayout layout = kind < 2 ? vk.drawPipelineLayout : vk.hiLayout;
    VkDescriptorSet gfxSet = (kind < 2 && vk.storageLimit4)
                                 ? (targetSet == f->wideTailSet ? f->drawWideTailSet : f->drawSet)
                                 : targetSet;
    VkPipeline pipeline = kind == 0 ? vk.drawPipeline : kind == 1 ? vk.wideDrawPipeline :
                          kind == 2 ? vk.hiDrawPipeline : vk.hiWidePipeline;
    if (coarse) pipeline = kind == 2 ? vk.hiCoarsePipeline : vk.hiWideCoarsePipeline;
    if (depthSet) pipeline = vk.scene.draw[kind == 3][coarse][1];
    if (!coarse && kind >= 2 && src && hiNativeSamples((const HiVertex*)src, count)) {
        VkPipeline nat = depthSet ? vk.scene.drawNative[kind == 3] : (kind == 2 ? vk.hiDrawNative : vk.hiWideNative);
        if (nat != VK_NULL_HANDLE) pipeline = nat;
    }
    VkRect2D scissor = {{0, 0}, {(uint32_t)w, (uint32_t)h}};
    if (src && w > 0 && h > 0) {
        int shifted = 0;
        if (kind >= 2) {
            const HiVertex* hv = (const HiVertex*)src;
            for (uint32_t i = 0; i < count; i++) {
                if (hv[i].rasterShift) { shifted = 1; break; }
            }
        }
        if (!shifted) {
            OrderedBox box = orderedBatchBounds(src, stride, count, raster, w, h,
                                                kind >= 2 ? offsetof(HiVertex, w) : 0);
            if (box.x1 <= box.x0 || box.y1 <= box.y0) return;
            scissor = (VkRect2D){{box.x0, box.y0}, {(uint32_t)(box.x1 - box.x0), (uint32_t)(box.y1 - box.y0)}};
        }
    }
    VkRenderingInfo ri = {.sType = VK_STRUCTURE_TYPE_RENDERING_INFO, .renderArea = scissor, .layerCount = 1};
    rasterBarrier(cmd);
    vkCmdBeginRendering(cmd, &ri);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, kind >= 2 ? hiPipelineFor(pipeline) : pipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &gfxSet, 0, NULL);
    if (depthSet) vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 1, 1, &depthSet, 0, NULL);
    vkCmdBindVertexBuffers(cmd, 0, 1, &f->vertices.buffer, &offset);
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
    if (constantBytes)
        vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, constantBytes, constants);
    vkCmdDraw(cmd, count, 1, 0, 0);
    vkCmdEndRendering(cmd);
    rasterBarrier(cmd);
}

/* Fragment arrival order is arbitrary. Each bounded pass collects at most
 * 64 triangles, then one compute invocation resolves each pixel in order.
 * Scissors only partition pixels, preserving hardware interpolation. */
/* depthSet (or VK_NULL_HANDLE): a registered scene's batch (hi-res kinds
 * only, orderedDepthMake), its depth image's set; depth: where the target's
 * pixels fall in that image (x, y, width, height, hi-res pixels), as the
 * constants' depthX..depthH. Each pixel's depth is then the last writer's,
 * as in the interlocked pass. */
void drawOrdered(FrameCtx* f,const void* src,size_t stride,VkDeviceSize offset,
                        uint32_t first,uint32_t count,int scale,int raster,int w,int h,int kind,
                        const void* constants,uint32_t constantBytes,
                        VkDescriptorSet targetSet,VkDescriptorSet depthSet,const int32_t* depth,
                        const OrderedMsaaBand* aa) {
    VkCommandBuffer cmd=f->cmd;
    offset+=(VkDeviceSize)first*stride;first=0;
    VkPipeline graphics=kind==0?vk.orderedDraw:kind==1?vk.orderedWide:kind==2?vk.orderedHi:vk.orderedHiWide;
    if(depthSet)graphics=kind==2?vk.orderedHiDepth:vk.orderedHiWideDepth;
    int coarse = raster < scale;
    if (!aa && !coarse && kind >= 2 &&
        vk.orderedHiNative[depthSet != VK_NULL_HANDLE][kind == 3] != VK_NULL_HANDLE &&
        hiNativeSamples((const HiVertex*)src, count))
        graphics = vk.orderedHiNative[depthSet != VK_NULL_HANDLE][kind == 3];
    if (coarse) graphics = vk.orderedCoarse[depthSet != VK_NULL_HANDLE][kind == 3];
    if (aa) graphics = aa->collect;
    int rasterW = w / scale * raster, rasterH = h / scale * raster;
    VkViewport vp = {0, 0, (float)(aa ? aa->viewportW : coarse ? hiViewportSize(rasterW) : w),
                           (float)(aa ? aa->viewportH : coarse ? hiViewportSize(rasterH) : h), 0, 1};
    VkPipelineLayout layout=kind<2?vk.drawPipelineLayout:vk.hiLayout;
    VkDescriptorSet gfxSet=(kind<2&&vk.storageLimit4)?(targetSet==f->wideTailSet?f->drawWideTailSet:f->drawSet):targetSet;
    VkDescriptorSet resSet=vk.storageLimit4?(targetSet==f->wideTailSet?f->drawWideTailSet:f->drawSet):targetSet;
    /* No overlapping invocations: keep the original one-pass shader. This
     * matters for small sprites and individual field faces between texture
     * hazards; collecting/sorting their pixels would add work for no gain. */
    if(!aa && orderedIndependent(src,stride,(int)count,kind>=2?offsetof(HiVertex,w):0)) {
        /* A triangle crossing the eye plane clips before the perspective
         * divide. Match drawHiBatch's split projection or rounding can
         * move a clipped edge across pixel centres. Keep the render area
         * and scissor at the actual target size. */
        HiDrawConstants projected;
        if (kind >= 2 && count == 3 && !coarse && targetSet == f->set) {
            const HiVertex* v = src;
            if (v[0].w <= 0 || v[1].w <= 0 || v[2].w <= 0) {
                int vw = hiViewportSize(w > vk.hiWideW * scale ? w : vk.hiWideW * scale);
                int vh = hiViewportSize(WIDE_H * scale);
                if ((uint32_t)vw <= vk.limits.maxViewportDimensions[0] &&
                    (uint32_t)vh <= vk.limits.maxViewportDimensions[1]) {
                    projected = *(const HiDrawConstants*)constants;
                    projected.targetW = vw;
                    projected.targetH = vh;
                    vp.width = (float)vw;
                    vp.height = (float)vh;
                    constants = &projected;
                }
            }
        }
        drawIndependent(f, src, stride, offset, count, raster, vp, rasterW, rasterH, kind, coarse, constants, constantBytes, targetSet, depthSet);
        return;
    }
    int bandIndex = 0;
    for(uint32_t start=0;start<count;start+=3*ORDERED_TRIANGLES) {
        int triangles=(int)((count-start)/3);
        if(triangles>ORDERED_TRIANGLES)triangles=ORDERED_TRIANGLES;
        /* With W<=0, homogeneous clipping can project beyond the input
         * screen-space bounds. Preserve exact clipping via the original
         * shader, serialized per triangle, rather than assume a small box. */
        int clippedPerspective=0;
        if(!aa && kind>=2)for(int i=0;i<triangles*3;i++) {
            const HiVertex* v=(const HiVertex*)((const char*)src+(start+i)*stride);
            if(!isfinite(v->w)||v->w<=0)clippedPerspective=1;
        }
        if(clippedPerspective) {
            if (bandIndex > 0) { rasterBarrier(cmd); bandIndex = 0; }
            for(int t=0;t<triangles;t++) {
                size_t step=(start+3*t)*stride;
                drawOrdered(f,(const char*)src+step,stride,offset+step,0,3,scale,raster,w,h,kind,constants,constantBytes,targetSet,depthSet,depth,NULL);
            }
            continue;
        }
        OrderedBox boxes[ORDERED_TRIANGLES],all={w,h,0,0};
        for(int t=0;t<triangles;t++) {
            const char* triangle = (const char*)src + (start + 3*t)*stride;
            OrderedBox b = orderedBatchBounds(triangle, stride, 3, raster, rasterW, rasterH,
                                               aa ? offsetof(HiVertex, w) : 0);
            if (coarse) {
                /* The same ceil(grid * N / raster) as the shader's footprint. */
                b.x0 = (b.x0 * scale + raster - 1) / raster;
                b.y0 = (b.y0 * scale + raster - 1) / raster;
                b.x1 = (b.x1 * scale + raster - 1) / raster;
                b.y1 = (b.y1 * scale + raster - 1) / raster;
            }
            if (aa) {
                if (b.x0 < aa->clip.x0) b.x0 = aa->clip.x0;
                if (b.y0 < aa->clip.y0) b.y0 = aa->clip.y0;
                if (b.x1 > aa->clip.x1) b.x1 = aa->clip.x1;
                if (b.y1 > aa->clip.y1) b.y1 = aa->clip.y1;
            }
            boxes[t]=b;
            if (b.x0 >= b.x1 || b.y0 >= b.y1) continue;
            if(b.x0<all.x0)all.x0=b.x0;
            if(b.y0<all.y0)all.y0=b.y0;
            if(b.x1>all.x1)all.x1=b.x1;
            if(b.y1>all.y1)all.y1=b.y1;
        }
        int columnWidth=(int)(vk.orderedCapacity/(unsigned)triangles);
        for(int x=all.x0;x<all.x1;x+=columnWidth) {
            OrderedBox col={x,all.y0,x+columnWidth,all.y1};
            if(col.x1>all.x1)col.x1=all.x1;
            for(int y=col.y0;y<col.y1;) {
                int end=orderedBandEnd(boxes,triangles,col,y,vk.orderedCapacity);
                /* A column is at most capacity/triangleCount wide, so one
                 * row always fits, even for full-screen overdraw. */
                if(end<=y)abort();
                uint32_t width=(uint32_t)(col.x1-x),height=(uint32_t)(end-y);
                struct {
                    uint32_t firstOrder,overflow;int32_t x,y,w,h;uint32_t capacity,kind;
                    uint32_t rect[ORDERED_TRIANGLES][4];
                } header={(first+start)/3,0,x,y,(int32_t)width,(int32_t)height,vk.orderedCapacity,(uint32_t)kind,{{0}}};
                uint32_t base=0;
                for(int t=0;t<triangles;t++) {
                    int x0=boxes[t].x0>x?boxes[t].x0:x,y0=boxes[t].y0>y?boxes[t].y0:y;
                    int x1=boxes[t].x1<col.x1?boxes[t].x1:col.x1,y1=boxes[t].y1<end?boxes[t].y1:end;
                    uint32_t bw=x1>x0?(uint32_t)(x1-x0):0,bh=y1>y0?(uint32_t)(y1-y0):0;
                    header.rect[t][0]=(uint32_t)x0;header.rect[t][1]=(uint32_t)y0;
                    header.rect[t][2]=bw|(bh<<16);header.rect[t][3]=base;base+=bw*bh;
                }
                if(base>vk.orderedCapacity)abort();
                /* A coarse sample can straddle a band's edge. Submit it in
                 * both scissors and append only the pixels in each band. */
                int left = x * raster / scale, top = y * raster / scale;
                int right = (col.x1 - 1) * raster / scale + 1;
                int bottom = (end - 1) * raster / scale + 1;
                if (left < 0) left = 0;
                if (top < 0) top = 0;
                if (right > rasterW) right = rasterW;
                if (bottom > rasterH) bottom = rasterH;
                if (right <= left || bottom <= top) { y = end; continue; }
                VkRect2D scissor={{left,top},{(uint32_t)(right-left),(uint32_t)(bottom-top)}};
                if (bandIndex == 0) {
                    rasterBarrier(cmd);
                } else {
                    VkMemoryBarrier2 mb = {
                        .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
                        .srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                        .srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                        .dstStageMask = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT |
                                        VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                        .dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT | VK_ACCESS_2_SHADER_STORAGE_READ_BIT |
                                         VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                    };
                    VkDependencyInfo dep = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
                                            .memoryBarrierCount = 1, .pMemoryBarriers = &mb};
                    vkCmdPipelineBarrier2(cmd, &dep);
                }
                vkCmdUpdateBuffer(cmd,vk.orderedNodes,0,4,&header.firstOrder);
                vkCmdUpdateBuffer(cmd,vk.orderedNodes,8,sizeof(header)-8,(const char*)&header+8);
                {
                    VkMemoryBarrier2 mb = {
                        .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
                        .srcStageMask = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
                        .srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT,
                        .dstStageMask = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                        .dstAccessMask = VK_ACCESS_2_SHADER_STORAGE_READ_BIT,
                    };
                    VkDependencyInfo dep = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
                                            .memoryBarrierCount = 1, .pMemoryBarriers = &mb};
                    vkCmdPipelineBarrier2(cmd, &dep);
                }
                VkRenderingInfo ri={.sType=VK_STRUCTURE_TYPE_RENDERING_INFO, .renderArea = scissor, .layerCount = 1};
                vkCmdBeginRendering(cmd,&ri);
                vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,kind >= 2 ? hiPipelineFor(graphics) : graphics);
                vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,layout,0,1,&gfxSet,0,NULL);
                vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,layout,2,1,&vk.orderedSet,0,NULL);
                if(depthSet)vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,layout,1,1,&depthSet,0,NULL);
                vkCmdBindVertexBuffers(cmd,0,1,&f->vertices.buffer,&offset);
                vkCmdSetViewport(cmd,0,1,&vp);vkCmdSetScissor(cmd,0,1,&scissor);
                if(constantBytes)vkCmdPushConstants(cmd,layout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,constantBytes,constants);
                vkCmdDraw(cmd,(uint32_t)triangles*3,1,first+start,0);
                vkCmdEndRendering(cmd);
                {
                    VkMemoryBarrier2 mb = {
                        .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
                        .srcStageMask = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                        .srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                        .dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                        .dstAccessMask = VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                    };
                    VkDependencyInfo dep = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
                                            .memoryBarrierCount = 1, .pMemoryBarriers = &mb};
                    vkCmdPipelineBarrier2(cmd, &dep);
                }
                VkDescriptorSet sets[3]={resSet,vk.orderedSet,depthSet};
                if (aa) {
                    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, vk.msaa.resolve[depthSet != VK_NULL_HANDLE]);
                    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, vk.msaa.resolveLayout, 0, depthSet ? 3 : 2, sets, 0, NULL);
                    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, vk.msaa.resolveLayout, 3, 1, &vk.msaa.set, 0, NULL);
                    vkCmdPushConstants(cmd, vk.msaa.resolveLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0,
                                       sizeof(aa->constants), &aa->constants);
                } else if(depthSet) {
                    vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,vk.orderedResolveDepth);
                    vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,vk.orderedResolveDepthLayout,0,3,sets,0,NULL);
                    vkCmdPushConstants(cmd,vk.orderedResolveDepthLayout,VK_SHADER_STAGE_COMPUTE_BIT,0,16,depth);
                } else {
                    vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,vk.orderedResolve);
                    vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,vk.orderedResolveLayout,0,2,sets,0,NULL);
                }
                vkCmdDispatch(cmd,(width+7)/8,(height+7)/8,1);
                bandIndex++;
                vk.orderedPasses++;
                y=end;
            }
        }
    }
    if (bandIndex > 0) rasterBarrier(cmd);
}

/* The native batch in one render pass (VK_EXT_shader_tile_image): VRAM is
 * the colour attachment, loaded and stored, and draw_tile.frag reads each
 * pixel from tile memory in primitive order, so overlapping primitives need
 * neither a batch each nor the per-pixel lists. The batch's texels come from
 * the same image as a storage image: gp0.c never lets a batch read what it
 * writes. The pass covers the vertices' box only (tileNote, kept as they are
 * added: the vertex buffer is not read back), so a small batch does not load
 * and store all of VRAM. */
/* Inline min/max for finite screen coordinates without libm PLT calls. */
static inline float fastMinf(float a, float b) { return a < b ? a : b; }
static inline float fastMaxf(float a, float b) { return a > b ? a : b; }

static void tileNote(const GpuVertex* v, int n) {
    if (vk.tileDraw == VK_NULL_HANDLE) return;
    for (int i = 0; i < n; i++) {
        if (!isfinite(v[i].x) || !isfinite(v[i].y)) vk.tileWhole = 1;
        vk.tileBox[0] = fastMinf(vk.tileBox[0], v[i].x);
        vk.tileBox[1] = fastMinf(vk.tileBox[1], v[i].y);
        vk.tileBox[2] = fastMaxf(vk.tileBox[2], v[i].x);
        vk.tileBox[3] = fastMaxf(vk.tileBox[3], v[i].y);
    }
}

/* One render pass over box (in the attachment's pixels) with view as its
 * colour attachment (and second, if any, as another in the same pixel grid),
 * loaded and stored: vertices first..first+count of the buffer at offset,
 * the viewport vw x vh from the target's origin. */
static void tilePass(FrameCtx* f, VkImageView view, VkImageView second, VkPipeline pipeline, VkPipelineLayout layout,
                     VkDeviceSize offset, uint32_t first, uint32_t count, OrderedBox box, int vw, int vh,
                     int fbW, int fbH, const void* constants, uint32_t constantBytes) {
    if (box.x1 <= box.x0 || box.y1 <= box.y0) return;
    VkCommandBuffer cmd = f->cmd;
    /* On PowerVR DXT dynamic rendering (tileMaxScale), a non-zero scissor
     * offset clips lower rows (such as the wide target's second buffer),
     * dropping geometry on alternating frames. Keep the full attachment as
     * both render area and scissor there; the fragment shaders still enforce
     * each primitive's clip rectangle. Adreno and Mali keep the tight box. */
    VkRect2D area = vk.tileMaxScale
        ? (VkRect2D){{0, 0}, {(uint32_t)fbW, (uint32_t)fbH}}
        : (VkRect2D){{box.x0, box.y0}, {(uint32_t)(box.x1 - box.x0), (uint32_t)(box.y1 - box.y0)}};
    VkDescriptorSet roaaSet = VK_NULL_HANDLE;
    if (vk.tileRoaa) {
        VkRenderPass pass = layout == vk.pipelineLayout ? vk.roaa.pass16
                          : (second != VK_NULL_HANDLE ? vk.roaa.pass32Depth : vk.roaa.pass32);
        layout = layout == vk.pipelineLayout ? vk.roaa.pipelineLayout : vk.roaa.hiLayout;
        VkFramebuffer fb = VK_NULL_HANDLE;
        roaaGet(pass, view, second, (uint32_t)fbW, (uint32_t)fbH, &fb, &roaaSet);
        VkRenderPassBeginInfo rbi = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
                                     .renderPass = pass, .framebuffer = fb, .renderArea = area};
        vkCmdBeginRenderPass(cmd, &rbi, VK_SUBPASS_CONTENTS_INLINE);
    } else {
        VkRenderingAttachmentInfo color[2] = {{.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO},
                                              {.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO}};
        VkImageView views[2] = {view, second};
        for (int i = 0; i < 2; i++) {
            color[i].imageView = views[i];
            color[i].imageLayout = VK_IMAGE_LAYOUT_GENERAL;
            color[i].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
            color[i].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        }
        VkRenderingInfo ri = {.sType = VK_STRUCTURE_TYPE_RENDERING_INFO};
        ri.renderArea = area;
        ri.layerCount = 1;
        ri.colorAttachmentCount = second != VK_NULL_HANDLE ? 2 : 1;
        ri.pColorAttachments = color;
        if (vk.tileMaxScale) vk.tileBegin(cmd, &ri);
        else vkCmdBeginRendering(cmd, &ri);
    }
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                      (layout == vk.hiLayout || (vk.tileRoaa && layout == vk.roaa.hiLayout)) ? hiPipelineFor(pipeline) : pipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &f->set, 0, NULL);
    if (roaaSet != VK_NULL_HANDLE)
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 2, 1, &roaaSet, 0, NULL);
    vkCmdBindVertexBuffers(cmd, 0, 1, &f->vertices.buffer, &offset);
    VkViewport viewport = {0, 0, (float)vw, (float)vh, 0, 1};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &area);
    if (constantBytes)
        vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, constantBytes,
                           constants);
    vkCmdDraw(cmd, count, 1, first, 0);
    if (vk.tileRoaa) vkCmdEndRenderPass(cmd);
    else if (vk.tileMaxScale) vk.tileEnd(cmd);
    else vkCmdEndRendering(cmd);
    vk.tilePasses++;
}

static void drawTile(FrameCtx* f, uint32_t first, uint32_t count) {
    OrderedBox box = {0, 0, VRAM_W, VRAM_H};
    if (!vk.tileWhole) {
        /* A pixel past each edge for the rasteriser's rounding, as orderedBounds. */
        box.x0 = (int)fmaxf(0, fminf((float)VRAM_W, floorf(vk.tileBox[0]) - 1));
        box.y0 = (int)fmaxf(0, fminf((float)VRAM_H, floorf(vk.tileBox[1]) - 1));
        box.x1 = (int)fmaxf(0, fminf((float)VRAM_W, ceilf(vk.tileBox[2]) + 2));
        box.y1 = (int)fmaxf(0, fminf((float)VRAM_H, ceilf(vk.tileBox[3]) + 2));
    }
    tilePass(f, vk.vramView, VK_NULL_HANDLE, vk.tileDraw, vk.pipelineLayout, 0, first, count, box, VRAM_W, VRAM_H,
             VRAM_W, VRAM_H, NULL, 0);
}

/* The wide target's batch in one render pass (draw_wide_tile.frag), as
 * drawTile's: the box of its vertices (already in the frame's vertex buffer
 * at first), the wide target loaded and stored. */
static void tileWidePass(FrameCtx* f, const GpuVertex* v, uint32_t first, uint32_t count) {
    OrderedBox box = orderedBatchBounds(v, sizeof(GpuVertex), count, 1, WIDE_W, WIDE_H, 0);
    tilePass(f, vk.wideView, VK_NULL_HANDLE, vk.tileWideDraw, vk.pipelineLayout, 0, first, count, box, WIDE_W, WIDE_H,
             WIDE_W, WIDE_H, NULL, 0);
}

static void drawWideBatch(FrameCtx* f) {
    rasterBarrier(f->cmd);
    int q = gtStart(f->cmd, GT_WIDE);
    if(vk.orderedEnabled) {
        VkDeviceSize offset=f->vertexUsed;
        memcpy(f->vertices.map+offset,wideBuf,(size_t)vk.wideCount*sizeof(GpuVertex));
        if(vk.tileWideDraw)tileWidePass(f,wideBuf,(uint32_t)(offset/sizeof(GpuVertex)),vk.wideCount);
        else drawOrderedNative(f,wideBuf,offset,vk.wideCount,1);
        f->vertexUsed+=(size_t)vk.wideCount*sizeof(GpuVertex);vk.wideCount=0;
        vk.wideScanned=0;vk.wideDependent=0;
        gtStop(f->cmd,q);return;
    }
    VkRenderingInfo ri = {.sType = VK_STRUCTURE_TYPE_RENDERING_INFO};
    ri.renderArea.extent.width = WIDE_W;
    ri.renderArea.extent.height = WIDE_H;
    ri.layerCount = 1;
    vkCmdBeginRendering(f->cmd, &ri);
    vkCmdBindPipeline(f->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vk.wideDrawPipeline);
    vkCmdBindDescriptorSets(f->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vk.drawPipelineLayout, 0, 1, &f->drawSet, 0, NULL);
    VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(f->cmd, 0, 1, &f->vertices.buffer, &offset);
    VkViewport viewport = {0.0f, 0.0f, (float)WIDE_W, (float)WIDE_H, 0.0f, 1.0f};
    VkRect2D scissor = {{0, 0}, {WIDE_W, WIDE_H}};
    vkCmdSetViewport(f->cmd, 0, 1, &viewport);
    vkCmdSetScissor(f->cmd, 0, 1, &scissor);
    memcpy(f->vertices.map + f->vertexUsed, wideBuf, (size_t)vk.wideCount * sizeof(GpuVertex));
    vkCmdDraw(f->cmd, vk.wideCount, 1, (uint32_t)(f->vertexUsed / sizeof(GpuVertex)), 0);
    f->vertexUsed += (size_t)vk.wideCount * sizeof(GpuVertex);
    vk.wideCount = 0;
    vk.wideScanned = 0; vk.wideDependent = 0;
    vkCmdEndRendering(f->cmd);
    gtStop(f->cmd, q);
}

/* Both tests run at every native barrier while wide draws stay pending.
 * Each is a pure per-vertex test, pending vertices are only appended until
 * their batch is drawn (where the scan state resets with the count), and
 * vk.interlock is fixed per device: examining only the new vertices keeps
 * the exact answer of a full rescan in O(appended) instead of O(pending). */
static int wideIndependentOfNative(void) {
    if (!vk.interlock) return 0;
    for (uint32_t i = vk.hiWideScanned; i < vk.hiWideCount && !vk.hiWideDependent; i++) {
        const HiVertex* v = &hiWideBuf[i];
        if (!(v->mode & DRAW_TEXTURED)) continue;
        /* These reads use only the wide enhanced image. Indexed/native
         * textures, owned sample variants and wrapped pages retain the
         * original full boundary. Transfers of wide sources also do so. */
        if (v->sample[3] || ((v->tex >> 7) & 3) != 2 || !v->wideTex || v->texWindow ||
            (int16_t)v->uvMin < 0 || (int16_t)v->uvMax > 255 ||
            (int)((v->tex & 15)*64)+(int16_t)v->uvMax >= VRAM_W) vk.hiWideDependent = 1;
    }
    vk.hiWideScanned = vk.hiWideCount;
    return !vk.hiWideDependent;
}

static int wideNativeIndependent(void) {
    if (!vk.interlock) return 0;
    for (uint32_t i = vk.wideScanned; i < vk.wideCount && !vk.wideDependent; i++) {
        const GpuVertex* v = &wideBuf[i];
        if (!(v->mode & DRAW_TEXTURED) || (v->mode & DRAW_CACHED)) continue;
        if (((v->tex >> 7) & 3) != 2 || !v->wideTex || v->texWindow ||
            v->u < 0 || v->u > 254 || (v->tex & 15)*64 + ceilf(v->u+1) >= VRAM_W) vk.wideDependent = 1;
    }
    vk.wideScanned = vk.wideCount;
    return !vk.wideDependent;
}

static uint32_t drawHiSharedBatch(FrameCtx* f, int measure);
static void recordImageCopy(VkCommandBuffer cmd, VkImage from, int fx, int fy, VkImage to, int tx, int ty, int w, int h);
static void recordHiUtil(VkCommandBuffer cmd, const HiUtilConstants* u, int x, int y, int w, int h, int tw, int th, int tail);

/* ---- the 4:3 frame behind a wide picture --------------------------------------------
 *
 * A wide frame is drawn into two hi-res images: the wide target, which is
 * the picture, and the copy of VRAM, whose 4:3 frame some effects, a 4:3
 * screen and the game's own copies of the frame read. Where fragments are
 * ordered by interlock a triangle of the 4:3 frame rasterises where its twin
 * in the wide target does (HiVertex.rasterShift). After a clear of the whole
 * frame the one is therefore the middle of the other to the bit, wherever
 * the same triangles reach both in the same order. There the 4:3 frame's are
 * left out, and its pixels copied out of the wide target when something
 * reads them.
 *
 * Nearly all of a frame are 3D faces. A command is drawn wide first, so its
 * faces in VRAM are known for the wide ones moved by whole pixels as they
 * are queued (gvkHiFace). Each is only given its place in the list (hiFaces):
 * its vertices are written when the batch is drawn, unless it is left out
 * then. That costs the game's thread less than sealing and queueing it a
 * second time did. The other triangles are paired at the end of the batch
 * (hiTwinPlan).
 *
 * A triangle that is in one alone, or different in the two (a counter moved
 * to the wide picture's side), ends that for the tiles it reaches: they are
 * copied as they are before it, and drawn in both images from there on. Once
 * they are more than half of the frame, all of it is.
 *
 * Nothing here ends a batch, and every read and copy stands where the
 * commands are recorded. Multisampled, a run of the scene's triangles is
 * resolved together (drawHiBatch), so where the lists are cut shows in the
 * picture: they are cut where they always were, by batches that fill the
 * vertex buffer as they always did. */
#define HI_TWINS 4       /* frames at once */
#define HI_TWIN_TILES 64 /* a frame's tiles each way, at most: a row is a word */
#define HI_TWIN_AHEAD 32 /* triangles of one command looked through for the next twin */
#define HI_TWIN_COPIES 4 /* a frame copied whole this often is drawn twice after all */

typedef struct { uint64_t row[HI_TWIN_TILES]; } HiTiles;
typedef struct { uint8_t x0, y0, x1, y1; } HiTileBox;
typedef struct {
    VRect r;          /* the 4:3 frame, in VRAM */
    int dx, dy;       /* from there to its place in the wide target */
    int tile;         /* a tile is 1 << tile pixels wide and high */
    int live;         /* its tiles but `own` are the wide frame's middle */
    uint32_t number;  /* its own among all frames (HiFace.frame) */
    int stale;        /* and the copy of VRAM has not been given their last draws */
    int copies;       /* how often it was given all of them */
    uint32_t from[2]; /* the open lists' vertices (4:3, wide) before these are not its own */
    uint32_t run;     /* multisampled: the retained wide list's run its last twin is in (0: none) */
    HiTiles reach;    /* and the tiles that run's twins reach */
    HiTiles own;      /* the tiles drawn in both images */
    struct {          /* the batch about to be drawn (hiTwinPlan) */
        HiTiles own, reach;
        uint32_t wide, run; /* for from[1] and run, if the wide list is retained */
        int faces;          /* how many of hiFaces are in the frame */
        int draws, left;    /* whether 4:3 triangles reach the frame, and are left out */
    } next;
} HiTwin;
static struct {
    HiTwin at[HI_TWINS];
    HiTwin* scene; /* the one the scene being drawn is in, its depth image too */
    int live;      /* how many are */
    int reads;     /* a triangle of the open batch draws from the copy of VRAM */
    int cuts;      /* hiRunCut is for the 4:3 list as it is */
    int apart;     /* the two images' viewports differ (hiTwinViewports); 2: and did not when faces of the open batch were queued */
    int off, mark; /* XG_HIRES_NARROW */
    int any;       /* its `skip`: on any device */
    uint64_t frames, triangles, copies, ends, again; /* again: faces of the 4:3 pass made in the wide one */
    struct { int known; uint32_t shift, clip[4]; HiTwin* in; } face; /* hiTwinOf's last answer */
} hiTwin;
/* The triangles of both lists that no face stands for: those between the face
 * before `face` and it (4:3, wide). */
static struct { uint32_t from[2], to[2], face; } hiGaps[HI_MAX / 3 + 1];
static uint32_t hiGapCount;
/* The twins found in the gaps, in order; `face`: their gap's. */
static struct { uint32_t narrow, wide, face; HiTileBox at; int quad; } hiTwinPairs[HI_MAX / 3];
static uint32_t hiTwinRuns[2][HI_MAX / 3]; /* multisampled: each triangle's run in its list (0: in none) */
static uint8_t hiTwinLeft[HI_MAX / 3];     /* the 4:3 triangles left out */
static uint8_t hiRunCut[HI_MAX / 3];       /* a triangle that starts a run where nothing left between two shows it */

static int rectsMeet(VRect a, VRect b) {
    return a.x0 <= b.x1 && b.x0 <= a.x1 && a.y0 <= b.y1 && b.y0 <= a.y1;
}

static int rectWithin(VRect a, VRect b) {
    return a.x0 >= b.x0 && a.y0 >= b.y0 && a.x1 <= b.x1 && a.y1 <= b.y1;
}

static VRect rectMoved(VRect a, int dx, int dy) {
    return (VRect){a.x0 + dx, a.y0 + dy, a.x1 + dx, a.y1 + dy};
}

static VRect rectCut(VRect a, VRect b) {
    return (VRect){a.x0 > b.x0 ? a.x0 : b.x0, a.y0 > b.y0 ? a.y0 : b.y0, a.x1 < b.x1 ? a.x1 : b.x1, a.y1 < b.y1 ? a.y1 : b.y1};
}

static uint64_t hiTileRow(HiTileBox b) { return UINT64_MAX >> (63 - (b.x1 - b.x0)) << b.x0; }

static int hiTilesMeet(const HiTiles* s, HiTileBox b) {
    uint64_t row = hiTileRow(b);
    for (int y = b.y0; y <= b.y1; y++) if (s->row[y] & row) return 1;
    return 0;
}

static int hiTilesHold(const HiTiles* s, HiTileBox b) {
    uint64_t row = hiTileRow(b);
    for (int y = b.y0; y <= b.y1; y++) if (~s->row[y] & row) return 0;
    return 1;
}

static void hiTilesAdd(HiTiles* s, HiTileBox b) {
    uint64_t row = hiTileRow(b);
    for (int y = b.y0; y <= b.y1; y++) s->row[y] |= row;
}

/* The rectangle's tiles that are in `met` too. */
static void hiTilesAddMet(HiTiles* s, const HiTiles* met, HiTileBox b) {
    uint64_t row = hiTileRow(b);
    for (int y = b.y0; y <= b.y1; y++) s->row[y] |= met->row[y] & row;
}

/* Takes one rectangle of tiles out of the set. 0: it is empty. */
static int hiTilesTake(HiTiles* s, HiTileBox* b) {
    int y = 0;
    while (y < HI_TWIN_TILES && !s->row[y]) y++;
    if (y == HI_TWIN_TILES) return 0;
    int x0 = __builtin_ctzll(s->row[y]), x1 = x0;
    while (x1 < 63 && (s->row[y] >> (x1 + 1) & 1)) x1++;
    *b = (HiTileBox){(uint8_t)x0, (uint8_t)y, (uint8_t)x1, (uint8_t)y};
    uint64_t row = hiTileRow(*b);
    s->row[y] &= ~row;
    while (b->y1 < HI_TWIN_TILES - 1 && (s->row[b->y1 + 1] & row) == row) s->row[++b->y1] &= ~row;
    return 1;
}

/* The tiles a rectangle of frame t lies in, and their pixels. */
static HiTileBox hiTwinTiles(const HiTwin* t, VRect p) {
    return (HiTileBox){(uint8_t)((p.x0 - t->r.x0) >> t->tile), (uint8_t)((p.y0 - t->r.y0) >> t->tile),
                       (uint8_t)((p.x1 - t->r.x0) >> t->tile), (uint8_t)((p.y1 - t->r.y0) >> t->tile)};
}

static VRect hiTwinPixels(const HiTwin* t, HiTileBox b) {
    return rectCut((VRect){t->r.x0 + (b.x0 << t->tile), t->r.y0 + (b.y0 << t->tile),
                           t->r.x0 + ((b.x1 + 1) << t->tile) - 1, t->r.y0 + ((b.y1 + 1) << t->tile) - 1}, t->r);
}

/* The frame's tiles that are not in the set. 0: there are none. */
static int hiTwinOthers(const HiTwin* t, const HiTiles* s, HiTiles* others) {
    uint64_t any = 0;
    memset(others, 0, sizeof(*others));
    hiTilesAdd(others, hiTwinTiles(t, t->r));
    for (int y = 0; y < HI_TWIN_TILES; y++) any |= others->row[y] &= ~s->row[y];
    return any != 0;
}

/* Whether the set is more than half of the frame. */
static int hiTwinMostly(const HiTwin* t, const HiTiles* s) {
    HiTileBox all = hiTwinTiles(t, t->r);
    int in = 0;
    for (int y = 0; y <= all.y1; y++) in += __builtin_popcountll(s->row[y]);
    return in * 2 > (all.x1 + 1) * (all.y1 + 1);
}

/* Fragments ordered by interlock, not by lists or tiles. */
static int hiTwinOn(void) { return (vk.twinDraws || hiTwin.any) && vk.interlock && !vk.orderedEnabled && !hiTwin.off; }

/* Whether the 4:3 frame r, (dx, dy) from its place in the wide target, is
 * drawn there by the same rasterisation: drawHiBatch's own limits. */
static int hiTwinFits(VRect r, int dx, int dy) {
    int n = vk.hiN, wideH = n ? hiWideRasterHeight(n, vk.hiWideH) : 0;
    return n >= 2 && hiTwinOn() && vk.hiWide != VK_NULL_HANDLE && !hiresCoarseLarge() &&
           !((dx | dy) & 3) && r.x0 >= 0 && r.y0 >= 0 && r.x1 < VRAM_W && r.y1 < VRAM_H &&
           r.x0 + dx >= 0 && r.y0 + dy >= 0 && r.x1 + dx < vk.hiWideW && r.y1 + dy < vk.hiWideH &&
           r.y1 + dy < vk.hiWideSplit && r.y1 + dy < VRAM_H + 256 && (VRAM_H + 256) * n <= wideH &&
           (uint32_t)((vk.hiWideW > VRAM_W ? vk.hiWideW : VRAM_W) * n) <= vk.limits.maxFramebufferWidth;
}

/* Whether the two images' viewports are not of one size. hires.vert divides a
 * corner's place by that and multiplies it by w: the device then rounds it to
 * one of its own places in each. On the snapping grid (gp0.c preciseSnap) it
 * is at such a place and stays there; anywhere else, as a redrawn figure's
 * can be, the two can be neighbours. */
static void hiTwinViewports(void) {
    const int wideH = hiWideRasterHeight(vk.hiN, vk.hiWideH), rasters[2] = {vk.hiN, hiresSceneScaleNow()};
    int apart = 0;
    for (int i = 0; i < 2; i++) {
        int narrow[2], wide[2];
        hiBatchViewport(0, wideH, rasters[i], &narrow[0], &narrow[1]);
        hiBatchViewport(1, wideH, rasters[i], &wide[0], &wide[1]);
        apart |= narrow[0] != wide[0] || narrow[1] != wide[1];
    }
    if (!apart) hiTwin.apart = 0;
    else if (!hiTwin.apart) hiTwin.apart = hiFaceCount ? 2 : 1;
}

static int hiOnGrid(const HiVertex v[3]) {
    for (int k = 0; k < 3; k++) {
        const float x = v[k].x * 256, y = v[k].y * 256;
        if (!(fabsf(x) < 0x1p30f) || !(fabsf(y) < 0x1p30f) || x != (float)(int)x || y != (float)(int)y) return 0;
    }
    return 1;
}

static void hiTwinDrop(HiTwin* t) {
    if (!t->live) return;
    t->live = t->stale = 0;
    hiTwin.face.known = 0;
    hiTwin.live--;
    if (hiTwin.scene == t) hiTwin.scene = NULL;
}

/* Tiles of the 4:3 frame from the wide target as it is recorded so far, and
 * in a scene their depth. */
static void hiTwinCopy(VkCommandBuffer cmd, const HiTwin* t, HiTiles tiles) {
    int n = vk.hiN;
    HiTileBox b;
    hiTwin.copies++;
    rasterBarrier(cmd);
    int q = gtStart(cmd, GT_COPY);
    while (hiTilesTake(&tiles, &b)) {
        VRect p = hiTwinPixels(t, b);
        recordImageCopy(cmd, vk.hiWide, (p.x0 + t->dx) * n, (p.y0 + t->dy) * n, vk.hiVram, p.x0 * n, p.y0 * n,
                        (p.x1 - p.x0 + 1) * n, (p.y1 - p.y0 + 1) * n);
        if (hiTwin.scene != t) continue;
        VRect a = vk.scene.rect[SCENE_NARROW];
        p = rectCut(p, a);
        if (p.x0 > p.x1 || p.y0 > p.y1) continue;
        VkImageCopy depth = {.srcSubresource = colorLayers, .dstSubresource = colorLayers,
                             .srcOffset = {(p.x0 - a.x0 + vk.scene.insetX) * n, (p.y0 - a.y0 + vk.scene.insetY) * n, 0},
                             .dstOffset = {(p.x0 - a.x0) * n, (p.y0 - a.y0) * n, 0},
                             .extent = {(uint32_t)((p.x1 - p.x0 + 1) * n), (uint32_t)((p.y1 - p.y0 + 1) * n), 1}};
        vkCmdCopyImage(cmd, vk.scene.depth[SCENE_WIDE], VK_IMAGE_LAYOUT_GENERAL, vk.scene.depth[SCENE_NARROW],
                       VK_IMAGE_LAYOUT_GENERAL, 1, &depth);
    }
    gtStop(cmd, q);
    rasterBarrier(cmd);
    vk.needBarrier = 1;
}

/* The copy of VRAM gets all the frame's pixels. */
static void hiTwinBring(VkCommandBuffer cmd, HiTwin* t) {
    HiTiles tiles;
    if (!t->stale) return;
    t->stale = 0;
    if (hiTwinOthers(t, &t->own, &tiles)) hiTwinCopy(cmd, t, tiles);
    if (++t->copies >= HI_TWIN_COPIES) hiTwinDrop(t);
}

/* From here on, the frames are two. */
static void hiTwinEnd(VkCommandBuffer cmd, HiTwin* t) {
    hiTwinBring(cmd, t);
    hiTwinDrop(t);
    hiTwin.ends++;
}

/* The pixels of frame t a triangle can reach, by its box, `pad` wider on each
 * side, and its clip; 0 if none. A sample lies on its pixel's corner, so a box
 * covers nothing in the pixel its right or bottom edge starts. Multisampled, a
 * scene's triangle is sampled round the middle of its hi-res pixels, `half` of
 * one further on. */
static int hiTwinBox(const HiVertex* v, const HiTwin* t, int wide, float half, float pad, VRect* box) {
    int dx = wide ? t->dx : 0, dy = wide ? t->dy : 0;
    VRect b = t->r;
    if (!(v->mode & (DRAW_FILL | DRAW_RESOLVED)))
        b = rectCut(b, (VRect){(int)(v->clipMin & 65535u) - dx, (int)(v->clipMin >> 16) - dy,
                               (int)(v->clipMax & 65535u) - dx, (int)(v->clipMax >> 16) - dy});
    if (b.x0 > b.x1 || b.y0 > b.y1) return 0;
    *box = b;
    for (int k = 0; k < 3; k++) if (!isfinite(v[k].x) || !isfinite(v[k].y) || !(v[k].w > 0)) return 1;
    if (half > 0 && !hiSceneTriangle(v)) half = 0;
    float x0 = fastMinf(v[0].x, fastMinf(v[1].x, v[2].x)) - (float)dx + half - pad, x1 = fastMaxf(v[0].x, fastMaxf(v[1].x, v[2].x)) - (float)dx + half + pad;
    float y0 = fastMinf(v[0].y, fastMinf(v[1].y, v[2].y)) - (float)dy + half - pad, y1 = fastMaxf(v[0].y, fastMaxf(v[1].y, v[2].y)) - (float)dy + half + pad;
    if (!(x0 < (float)(b.x1 + 1)) || !(x1 > (float)b.x0) || !(y0 < (float)(b.y1 + 1)) || !(y1 > (float)b.y0)) return 0;
    if (x0 > (float)b.x0) box->x0 = (int)x0;
    if (y0 > (float)b.y0) box->y0 = (int)y0;
    if (x1 < (float)(b.x1 + 1)) { int x = (int)x1; box->x1 = (float)x < x1 ? x : x - 1; }
    if (y1 < (float)(b.y1 + 1)) { int y = (int)y1; box->y1 = (float)y < y1 ? y : y - 1; }
    return 1;
}

/* The next triangle of a list, before `end`, that reaches frame t. */
static uint32_t hiTwinNext(const HiTwin* t, int wide, uint32_t i, uint32_t end, float half, VRect* box) {
    const HiVertex* v = wide ? hiWideBuf : hiBuf;
    while (i < end && !hiTwinBox(v + i, t, wide, half, 0, box)) i += 3;
    return i;
}

/* The tiles of frame t face f can reach, by its triangle and two pixels round
 * it for the strips (as noteFaceBounds). 0: none. */
static int hiFaceTiles(const HiFace* f, const HiTwin* t, float half, HiTileBox* at) {
    VRect box;
    if (!hiTwinBox(hiWideBuf + f->wide, t, 1, half, f->n > 3 ? 2 : 0, &box)) return 0;
    *at = hiTwinTiles(t, box);
    return 1;
}

/* A 15-bit texture without a sample of its own: from the copy of VRAM or
 * the wide target (0x8180: the page of the button prompts, hires.frag). */
static int hiTwinCopyTexture(const HiVertex* a) {
    return (a->mode & DRAW_TEXTURED) && !a->sample[3] && ((a->tex >> 7) & 3) >= 2 && (a->tex & 0xFF9Fu) != 0x8180u;
}

/* Whether triangle a of the 4:3 list and b of the wide one draw the same
 * pixels of t, and a none outside it: every input of hires.vert and
 * hires.frag that the two builds read, the clip inside the frame alike. A
 * texture read from a hi-res image, a capture's or a replay's, is not looked
 * into: such a pair counts as different. */
/* Whether sample[3] marks a framebuffer capture / evolving feedback source
 * (distinct from owned-palette index maps, which use INTERP_SAMPLE_PALETTE
 * plus bits 24..31 for paletteSize-1 and never read VRAM/framebuffer). */
static int hiSampleFeedback(uint32_t flags) {
    return (flags & (INTERP_SAMPLE_CAPTURE | INTERP_SAMPLE_EVOLVING | INTERP_SAMPLE_NATIVE_CACHE |
                     INTERP_SAMPLE_STEP_SOURCE)) != 0u;
}

static int hiTwinPair(const HiVertex* a, const HiVertex* b, const HiTwin* t) {
    const uint32_t shift = ((uint32_t)t->dx & 0xFFFFu) | (uint32_t)t->dy << 16;
    const float dx = (float)t->dx, dy = (float)t->dy;
    for (int k = 0; k < 3; k++) {
        const HiVertex *p = a + k, *q = b + k;
        if (p->rasterShift != shift || q->rasterShift || p->x + dx != q->x || p->y + dy != q->y || p->w != q->w ||
            p->z != q->z || p->u != q->u || p->v != q->v || p->r != q->r || p->g != q->g || p->b != q->b) return 0;
    }
    if (a->mode != b->mode || (a->mode & (DRAW_FILL | DRAW_RESOLVED)) || a->tex != b->tex || a->texWindow != b->texWindow ||
        a->uvMin != b->uvMin || a->uvMax != b->uvMax || memcmp(a->sample, b->sample, sizeof(a->sample)) != 0 ||
        hiTwinCopyTexture(a) || hiSampleFeedback(a->sample[3]) ||
        (a->sample[3] && (((a->sample[3] & 255u) - 1u) & TEXTURE_FILTER_ANISOTROPIC_PACK) && a->wideEdge != b->wideEdge) ||
        (hiTwin.apart && !hiOnGrid(b))) return 0;
    VRect na = {(int)(a->clipMin & 65535u), (int)(a->clipMin >> 16), (int)(a->clipMax & 65535u), (int)(a->clipMax >> 16)};
    VRect nb = {(int)(b->clipMin & 65535u), (int)(b->clipMin >> 16), (int)(b->clipMax & 65535u), (int)(b->clipMax >> 16)};
    nb = rectCut(rectMoved(nb, -t->dx, -t->dy), t->r);
    return na.x0 == nb.x0 && na.y0 == nb.y0 && na.x1 == nb.x1 && na.y1 == nb.y1;
}

/* Whether six vertices are a rectangle in one colour on whole pixels: every
 * pixel of it is drawn once and alike, however its corners lie. */
static int hiFlatQuad(const HiVertex* v) {
    if (v->mode & (DRAW_TEXTURED | DRAW_RESOLVED | DRAW_SCENE_RASTER)) return 0;
    for (int k = 0; k < 6; k++) {
        const HiVertex* a = v + k;
        if (!(fabsf(a->x) < 32768) || !(fabsf(a->y) < 32768) || a->x != (float)(int)a->x || a->y != (float)(int)a->y ||
            a->x != v[k & 1].x || a->y != v[k == 2 || k >= 4 ? 2 : 0].y || a->w != 1 || a->z != v->z || a->mode != v->mode ||
            a->r != v->r || a->g != v->g || a->b != v->b || a->sample[3] || a->rasterShift != v->rasterShift ||
            a->clipMin != v->clipMin || a->clipMax != v->clipMax) return 0;
    }
    return v[0].x < v[1].x && v[0].y < v[2].y;
}

/* The same for two such rectangles, at i in the 4:3 list and j in the wide
 * one, before `ends`: a darkening of the whole frame is taller in the wide
 * target. */
static int hiTwinFlat(const HiTwin* t, uint32_t i, uint32_t j, const uint32_t ends[2], VRect boxA, VRect boxB) {
    const HiVertex *a = hiBuf + i, *b = hiWideBuf + j;
    if (i + 6 > ends[0] || j + 6 > ends[1] || a->mode != b->mode || a->tex != b->tex || a->z != b->z || a->r != b->r ||
        a->g != b->g || a->b != b->b || boxA.x0 != boxB.x0 || boxA.y0 != boxB.y0 || boxA.x1 != boxB.x1 || boxA.y1 != boxB.y1 ||
        !hiFlatQuad(a) || !hiFlatQuad(b)) return 0;
    if (a->mode & DRAW_FILL) return a[0].x >= t->r.x0 && a[0].y >= t->r.y0 && a[1].x <= t->r.x1 + 1 && a[2].y <= t->r.y1 + 1;
    return rectWithin((VRect){(int)(a->clipMin & 65535u), (int)(a->clipMin >> 16), (int)(a->clipMax & 65535u), (int)(a->clipMax >> 16)}, t->r);
}

/* A list's runs, multisampled: consecutive triangles of the scene, moved
 * alike. Returns the next triangle's (0: in none). */
typedef struct { uint32_t run, last, shift; } HiRuns;
static uint32_t hiRunOf(HiRuns* r, int scene, uint32_t shift) {
    if (!scene) r->last = 0;
    else if (!r->last || shift != r->shift) { r->last = ++r->run; r->shift = shift; }
    return r->last;
}

/* The open lists as faces with gaps between them. */
static void hiTwinScan(int samples) {
    uint32_t at[2] = {0, 0};
    HiRuns runs[2] = {{0}};
    hiGapCount = 0;
    for (int i = 0; i < HI_TWINS; i++) hiTwin.at[i].next.faces = 0;
    for (uint32_t k = 0; k <= hiFaceCount; k++) {
        HiFace* f = k < hiFaceCount ? &hiFaces[k] : NULL;
        const uint32_t to[2] = {f ? f->narrow : vk.hiCount, f ? f->wide : vk.hiWideCount};
        if (at[0] != to[0] || at[1] != to[1]) {
            for (int w = 0; w < 2; w++) {
                const HiVertex* v = w ? hiWideBuf : hiBuf;
                hiGaps[hiGapCount].from[w] = at[w];
                hiGaps[hiGapCount].to[w] = to[w];
                for (uint32_t i = at[w]; samples && i < to[w]; i += 3) hiTwinRuns[w][i / 3] = hiRunOf(&runs[w], hiSceneTriangle(v + i), v[i].rasterShift);
            }
            hiGaps[hiGapCount++].face = k;
        }
        if (!f) break;
        HiTwin* t = &hiTwin.at[f->slot];
        if (t->live && t->number == f->frame) t->next.faces++;
        else f->slot = HI_TWINS; /* its frame has ended */
        if (samples) {
            f->run[0] = hiRunOf(&runs[0], f->scene, f->shift);
            f->run[1] = hiRunOf(&runs[1], f->scene, 0);
        }
        at[0] = to[0] + f->n;
        at[1] = to[1] + f->n;
    }
}

/* The twins of frame t (hiTwin.at[slot]) in the lists' order, faces and the
 * `pairs` found in the gaps. 0: there are no more. */
typedef struct { uint32_t face, pair; const HiFace* f; uint32_t run[2]; HiTileBox at; } HiStep;
static int hiTwinStep(HiStep* s, int slot, uint32_t pairs) {
    for (;;) {
        if (s->pair < pairs && hiTwinPairs[s->pair].face <= s->face) {
            const uint32_t k = s->pair++;
            s->f = NULL;
            s->run[0] = hiTwinRuns[0][hiTwinPairs[k].narrow / 3];
            s->run[1] = hiTwinRuns[1][hiTwinPairs[k].wide / 3];
            s->at = hiTwinPairs[k].at;
            return 1;
        }
        if (s->face >= hiFaceCount) return 0;
        s->f = &hiFaces[s->face++];
        if (s->f->slot != slot) continue;
        s->run[0] = s->f->run[0];
        s->run[1] = s->f->run[1];
        return 1;
    }
}

/* Whether a run of frame t's twins in one list is parted where the other's is not. */
static int hiTwinParted(const HiTwin* t, int slot, uint32_t pairs) {
    HiStep s = {0};
    uint32_t runs[2] = {0, t->run};
    while (hiTwinStep(&s, slot, pairs)) {
        if (!s.run[0]) continue;
        if ((s.run[0] != runs[0]) != (s.run[1] != runs[1])) return 1;
        runs[0] = s.run[0]; runs[1] = s.run[1];
    }
    return 0;
}

/* What the batch about to be drawn does to frame t (t->next). Its triangles
 * in the two lists are paired in order, command by command: the faces are
 * already, the rest is looked through here. The tiles of those without a twin
 * are drawn in both images from here on. whole: no triangle is left out;
 * keepWide: the wide list stays open. 0: the frames are two from before this
 * batch on.
 *
 * Multisampled, a triangle blends with the ones of its run in each pixel. A
 * sprite at the wide picture's side parts a run in one list alone: the tiles
 * both of its parts reach are drawn in both images too. */
static int hiTwinPlan(HiTwin* t, int whole, int keepWide, float half) {
    const int slot = (int)(t - hiTwin.at);
    uint32_t pairs = 0;
    t->next.own = t->own;
    for (uint32_t k = 0; hiTwin.apart == 2 && k < hiFaceCount; k++) { /* no twins any more */
        HiTileBox at;
        if (hiFaces[k].slot == slot && !hiOnGrid(hiWideBuf + hiFaces[k].wide) && hiFaceTiles(&hiFaces[k], t, half, &at)) hiTilesAdd(&t->next.own, at);
    }
    t->next.draws = 0;
    t->next.left = 0;
    t->next.wide = vk.hiWideCount;
    for (uint32_t g = 0; g < hiGapCount; g++) {
        const uint32_t *ends = hiGaps[g].to, nc = ends[0], wc = ends[1];
        const int open = keepWide && hiGaps[g].face == hiFaceCount; /* the last wide ones' twins can be in the next batch */
        uint32_t alone[2] = {0, 0}; /* triangles before these have no twin */
        VRect a = t->r, b = t->r;
        uint32_t i = hiTwinNext(t, 0, hiGaps[g].from[0] > t->from[0] ? hiGaps[g].from[0] : t->from[0], nc, half, &a);
        uint32_t j = hiTwinNext(t, 1, hiGaps[g].from[1] > t->from[1] ? hiGaps[g].from[1] : t->from[1], wc, half, &b);
        if (i < nc) t->next.draws = 1;
        while (i < nc || (j < wc && !open)) {
            uint64_t pa = i < nc ? hiSharedPackets[0][i / 3] : UINT64_MAX, pb = j < wc ? hiSharedPackets[1][j / 3] : UINT64_MAX;
            if (pa == pb && i >= alone[0] && j >= alone[1]) {
                int same = hiTwinPair(hiBuf + i, hiWideBuf + j, t), quad = !same && hiTwinFlat(t, i, j, ends, a, b);
                if (same || quad) {
                    hiTwinPairs[pairs].narrow = i; hiTwinPairs[pairs].wide = j; hiTwinPairs[pairs].face = hiGaps[g].face;
                    hiTwinPairs[pairs].at = hiTwinTiles(t, a); hiTwinPairs[pairs++].quad = quad;
                    i = hiTwinNext(t, 0, i + (quad ? 6 : 3), nc, half, &a);
                    j = hiTwinNext(t, 1, j + (quad ? 6 : 3), wc, half, &b);
                    continue;
                }
                alone[0] = i + 3; alone[1] = j + 3;
                for (uint32_t s = 3; s <= 3 * HI_TWIN_AHEAD; s += 3) {
                    if (i + s < nc && hiSharedPackets[0][(i + s) / 3] == pa && hiTwinPair(hiBuf + i + s, hiWideBuf + j, t)) { alone[0] = i + s; alone[1] = 0; break; }
                    if (j + s < wc && hiSharedPackets[1][(j + s) / 3] == pa && hiTwinPair(hiBuf + i, hiWideBuf + j + s, t)) { alone[0] = 0; alone[1] = j + s; break; }
                }
            }
            if (pa < pb || (pa == pb && i < alone[0])) {
                hiTilesAdd(&t->next.own, hiTwinTiles(t, a));
                i = hiTwinNext(t, 0, i + 3, nc, half, &a);
            } else {
                hiTilesAdd(&t->next.own, hiTwinTiles(t, b));
                j = hiTwinNext(t, 1, j + 3, wc, half, &b);
            }
        }
        if (open) t->next.wide = j;
    }
    if (hiTwinMostly(t, &t->next.own)) return 0;
    for (uint32_t k = 0; whole && t->stale && !t->next.draws && k < hiFaceCount; k++) {
        HiTileBox at;
        t->next.draws = hiFaces[k].slot == slot && hiFaceTiles(&hiFaces[k], t, half, &at);
    }
    if (half > 0 && (keepWide || hiTwinParted(t, slot, pairs))) {
        uint32_t runs[2] = {0, t->run};
        HiTiles seen = t->reach, part = {0};
        HiStep s = {0};
        while (hiTwinStep(&s, slot, pairs)) {
            if (!s.run[0] || (s.f && !hiFaceTiles(s.f, t, half, &s.at)) || hiTilesHold(&t->next.own, s.at)) continue;
            if (s.run[0] != runs[0] || s.run[1] != runs[1]) {
                const int both = s.run[0] != runs[0] && s.run[1] != runs[1];
                for (int y = 0; y < HI_TWIN_TILES; y++) { seen.row[y] = both ? 0 : seen.row[y] | part.row[y]; part.row[y] = 0; }
                runs[0] = s.run[0]; runs[1] = s.run[1];
            }
            hiTilesAddMet(&t->next.own, &seen, s.at);
            hiTilesAdd(&part, s.at);
        }
        t->next.run = runs[1];
        for (int y = 0; y < HI_TWIN_TILES; y++) t->next.reach.row[y] = seen.row[y] | part.row[y];
        if (hiTwinMostly(t, &t->next.own)) return 0;
    }
    if (whole) return 1;
    uint64_t own = 0;
    for (int y = 0; y < HI_TWIN_TILES; y++) own |= t->next.own.row[y];
    for (uint32_t k = 0; k < hiFaceCount && t->next.faces; k++) {
        HiTileBox at;
        if (hiFaces[k].slot != slot || (own && hiFaceTiles(&hiFaces[k], t, half, &at) && hiTilesMeet(&t->next.own, at))) continue;
        hiFaces[k].left = 1;
        t->next.left += (int)hiFaces[k].n / 3;
    }
    for (uint32_t k = 0; k < pairs; k++) {
        if (hiTilesMeet(&t->next.own, hiTwinPairs[k].at)) continue;
        memset(hiTwinLeft + hiTwinPairs[k].narrow / 3, 1, hiTwinPairs[k].quad ? 2 : 1);
        t->next.left += hiTwinPairs[k].quad ? 2 : 1;
    }
    return 1;
}

/* The copy of VRAM's rectangle r is about to be read by the next command recorded. */
void hiTwinRead(VRect r) {
    for (int i = 0; i < HI_TWINS && hiTwin.live; i++) {
        HiTwin* t = &hiTwin.at[i];
        if (t->live && t->stale && rectsMeet(t->r, r) && !hiTilesHold(&t->own, hiTwinTiles(t, rectCut(t->r, r))))
            hiTwinBring(recording(), t);
    }
}

/* Rectangle r of the copy of VRAM (wide 0) or of the wide target is about to
 * be written by the next command recorded, which is not a batch's. */
void hiTwinWrite(VRect r, int wide) {
    for (int i = 0; i < HI_TWINS && hiTwin.live; i++) {
        HiTwin* t = &hiTwin.at[i];
        if (!t->live) continue;
        VRect at = rectCut(t->r, wide ? rectMoved(r, -t->dx, -t->dy) : r);
        if (at.x0 > at.x1 || at.y0 > at.y1) continue;
        HiTileBox b = hiTwinTiles(t, at);
        if (hiTilesHold(&t->own, b)) continue;
        HiTiles own = t->own, tiles;
        hiTilesAdd(&own, b);
        if (hiTwinMostly(t, &own)) { hiTwinEnd(recording(), t); continue; }
        if (t->stale) {
            for (int y = 0; y < HI_TWIN_TILES; y++) tiles.row[y] = own.row[y] & ~t->own.row[y];
            hiTwinCopy(recording(), t, tiles);
        }
        t->own = own;
    }
}

/* Both, for a copy between two hi-res images. */
static void hiTwinTransfer(VkImage from, int fx, int fy, VkImage to, int tx, int ty, int w, int h) {
    int n = vk.hiN;
    if (!hiTwin.live) return;
    if (from == vk.hiVram) hiTwinRead((VRect){fx / n, fy / n, (fx + w - 1) / n, (fy + h - 1) / n});
    if (to == vk.hiVram || to == vk.hiWide)
        hiTwinWrite((VRect){tx / n, ty / n, (tx + w - 1) / n, (ty + h - 1) / n}, to == vk.hiWide);
}

/* Triangles just queued that draw from the copy of VRAM, or from what they write. */
static void hiTwinNote(const HiVertex* v, int n) {
    for (int i = 0; i < n && !hiTwin.reads; i += 3) hiTwin.reads = hiSampleFeedback(v[i].sample[3]) || hiTwinCopyTexture(v + i);
}

/* What the batch about to be drawn reads of the copy of VRAM. Returns
 * whether it may read what it writes. */
static int hiTwinReads(const HiVertex* v, uint32_t from, uint32_t to) {
    int own = 0;
    for (uint32_t i = from; i < to; i += 3) {
        const HiVertex* a = v + i;
        if (hiSampleFeedback(a->sample[3])) {
            hiTwinRead((VRect){0, 0, VRAM_W - 1, VRAM_H - 1});
            own = 1;
        }
        if (!hiTwinCopyTexture(a)) continue;
        int x = (int)(a->tex & 15) * 64, y = (int)((a->tex >> 4) & 1) * 256;
        int u0 = (int16_t)a->uvMin, v0 = (int16_t)(a->uvMin >> 16), u1 = (int16_t)a->uvMax, v1 = (int16_t)(a->uvMax >> 16);
        if (a->texWindow || u0 < 0 || v0 < 0 || u1 > 255 || v1 > 255) { u0 = v0 = 0; u1 = v1 = 255; }
        if (a->wideTex && x + u1 < VRAM_W) continue; /* from the wide target */
        if (x + u1 >= VRAM_W) { x = 0; u0 = 0; u1 = VRAM_W - 1; }
        hiTwinRead((VRect){x + u0, y + v0, x + u1, y + v1});
    }
    return own;
}

/* Where the vertex buffer's use stands after a list of `count`. */
static size_t hiVertexEnd(size_t at, uint32_t count) {
    return count ? (at + (size_t)count * sizeof(HiVertex) + sizeof(GpuVertex) - 1) / sizeof(GpuVertex) * sizeof(GpuVertex) : at;
}

/* A face's vertices as the pass into VRAM would have queued them. */
static void hiFaceFill(const HiFace* f, HiVertex* to, uint64_t* packets) {
    const HiVertex* from = hiWideBuf + f->wide;
    for (uint32_t i = 0; i < f->n; i++) {
        to[i] = from[i];
        to[i].x -= f->dx;
        to[i].y -= f->dy;
        to[i].clipMin = f->clipMin;
        to[i].clipMax = f->clipMax;
        to[i].wideTex = f->wideTex;
        if (!f->mipped) to[i].wideEdge = f->wideEdge;
        to[i].rasterShift = f->shift;
    }
    for (uint32_t i = 0; i < f->n / 3; i++) packets[i] = hiSharedPackets[1][f->wide / 3];
}

/* The 4:3 list as it is drawn: every face's vertices in it but those left
 * out (all: none is). cuts: hiRunCut for what stays. */
static void hiFacesPack(int all, int cuts) {
    uint32_t out = 0, run = 0, i = 0;
    for (uint32_t k = 0; k <= hiFaceCount; k++) {
        const HiFace* f = k < hiFaceCount ? &hiFaces[k] : NULL;
        for (const uint32_t to = f ? f->narrow : vk.hiCount; i < to; i += 3) {
            if (!all && hiTwinLeft[i / 3]) continue;
            if (cuts) {
                hiRunCut[out / 3] = run && hiTwinRuns[0][i / 3] && hiTwinRuns[0][i / 3] != run;
                run = hiTwinRuns[0][i / 3];
            }
            if (out != i) {
                memcpy(hiBuf + out, hiBuf + i, 3 * sizeof(*hiBuf));
                hiSharedPackets[0][out / 3] = hiSharedPackets[0][i / 3];
            }
            out += 3;
        }
        if (!f) break;
        i += f->n;
        if (!all && f->left) continue;
        if (cuts) {
            memset(hiRunCut + out / 3, 0, f->n / 3);
            hiRunCut[out / 3] = run && f->run[0] && f->run[0] != run;
            run = f->run[0];
        }
        hiFaceFill(f, hiBuf + out, &hiSharedPackets[0][out / 3]);
        out += f->n;
    }
    vk.hiCount = out;
    hiFaceCount = 0;
    hiTwin.apart = hiTwin.apart != 0;
}

/* The batch about to be drawn, without the 4:3 triangles whose twins draw
 * all they would. Returns 0, or, multisampled with some left out, how far
 * the vertex buffer is used once both lists are drawn: as far as the whole
 * lists would have, so that the next batches end where they would have. */
static size_t hiTwinBatch(FrameCtx* f, int keepWide) {
    const uint32_t nc = vk.hiCount, wc = vk.hiWideCount;
    const int samples = hiresSceneMsaaNow();
    const float half = samples ? 0.5f / (float)hiresSceneScaleNow() : 0;
    int whole = keepWide, planned[HI_TWINS] = {0};
    uint32_t left = 0;
    size_t end = 0;
    hiTwinViewports();
    hiTwinScan(samples);
    if (hiTwin.reads) {
        for (uint32_t g = 0; g < hiGapCount; g++)
            whole |= hiTwinReads(hiBuf, hiGaps[g].from[0], hiGaps[g].to[0]) | hiTwinReads(hiWideBuf, hiGaps[g].from[1], hiGaps[g].to[1]);
        hiTwin.reads = 0;
    }
    if (vk.hiWideTailDraw || !hiTwin.live) { /* (the tail: rows below the frames, in their own image's coordinates) */
        if (hiFaceCount) hiFacesPack(1, 0);
        return 0;
    }
    memset(hiTwinLeft, 0, nc / 3);
    for (int i = 0; i < HI_TWINS; i++) {
        HiTwin* t = &hiTwin.at[i];
        if (!t->live) continue;
        planned[i] = hiTwinFits(t->r, t->dx, t->dy) && hiTwinPlan(t, whole, keepWide, half);
        if (planned[i]) left += (uint32_t)t->next.left;
    }
    if (left && samples) {
        const uint32_t merged = hiShared.layout ? drawHiSharedBatch(f, 1) : 0;
        end = merged ? hiVertexEnd(f->vertexUsed, merged) : hiVertexEnd(hiVertexEnd(f->vertexUsed, nc), wc);
        if (hiVertexEnd(hiVertexEnd(f->vertexUsed, nc - 3 * left), wc) > end) { left = 0; end = 0; whole = 1; }
    }
    for (int i = 0; i < HI_TWINS; i++) {
        HiTwin* t = &hiTwin.at[i];
        if (!t->live) continue;
        if (!planned[i]) { hiTwinEnd(f->cmd, t); continue; }
        if (whole && t->next.draws) hiTwinBring(f->cmd, t);
        else if (t->stale) {
            HiTiles tiles;
            uint64_t any = 0;
            for (int y = 0; y < HI_TWIN_TILES; y++) any |= tiles.row[y] = t->next.own.row[y] & ~t->own.row[y];
            if (any) hiTwinCopy(f->cmd, t, tiles);
        }
        t->own = t->next.own;
        if (left && t->next.left) t->stale = 1;
        t->from[0] = 0;
        t->from[1] = keepWide ? t->next.wide : 0;
        t->run = keepWide ? t->next.run : 0;
        if (keepWide) t->reach = t->next.reach;
        else memset(&t->reach, 0, sizeof(t->reach));
    }
    if (left || hiFaceCount) hiFacesPack(!left, left && samples);
    if (!left) return 0;
    hiTwin.cuts = samples != 0;
    hiTwin.triangles += left;
    return end;
}

/* XG_HIRES_NARROW=mark: magenta where the copy of VRAM waits for its pixels. */
static void hiTwinMark(VkCommandBuffer cmd) {
    for (int i = 0; i < HI_TWINS; i++) {
        const HiTwin* t = &hiTwin.at[i];
        int n = vk.hiN;
        HiTiles tiles;
        HiTileBox b;
        if (!t->live || !t->stale || !hiTwinOthers(t, &t->own, &tiles)) continue;
        while (hiTilesTake(&tiles, &b)) {
            VRect p = hiTwinPixels(t, b);
            HiUtilConstants u = {.n = n, .op = HI_OP_FILL, .flags = 0xFF00FF};
            rasterBarrier(cmd);
            recordHiUtil(cmd, &u, p.x0 * n, p.y0 * n, (p.x1 - p.x0 + 1) * n, (p.y1 - p.y0 + 1) * n, VRAM_W * n, VRAM_H * n, 0);
        }
    }
}

/* A clear is about to cover r: no frame inside it needs its pixels again. */
void gvkHiFrameClearing(VRect r) {
    for (int i = 0; i < HI_TWINS && hiTwin.live; i++) {
        HiTwin* t = &hiTwin.at[i];
        if (!t->live || !rectWithin(t->r, r)) continue;
        if (hiTwin.reads) hiTwinBring(recording(), t); /* the open batch draws from the copy of VRAM */
        hiTwinDrop(t);
    }
}

/* The last six vertices of a list, after `from`, are a clear of r. */
static const HiVertex* hiTwinClear(const HiVertex* v, uint32_t from, uint32_t count, VRect r) {
    if (count < from + 6) return NULL;
    v += count - 6;
    return v->mode == DRAW_FILL && hiFlatQuad(v) && v[0].x <= r.x0 && v[0].y <= r.y0 && v[1].x > r.x1 && v[2].y > r.y1 ? v : NULL;
}

/* A clear of the whole 4:3 frame r and of its place in the wide target,
 * (dx, dy) away, has just been queued: from here on they can be one. */
void gvkHiFrameCleared(VRect r, int dx, int dy) {
    if (vk.scene.active || vk.widePictureBuilding || !hiTwinFits(r, dx, dy)) return;
    const VRect wide = rectMoved(r, dx, dy);
    const HiFace* face = hiFaceCount ? &hiFaces[hiFaceCount - 1] : NULL;
    const HiVertex *a = hiTwinClear(hiBuf, face ? face->narrow + face->n : 0, vk.hiCount, r), *b = hiTwinClear(hiWideBuf, 0, vk.hiWideCount, wide);
    if (!a || !b || a->r != b->r || a->g != b->g || a->b != b->b) return;
    HiTwin* to = NULL;
    for (int i = 0; i < HI_TWINS; i++) {
        HiTwin* t = &hiTwin.at[i];
        if (t->live && (rectsMeet(t->r, r) || rectsMeet(rectMoved(t->r, t->dx, t->dy), wide))) hiTwinEnd(recording(), t);
        if (!t->live) to = t;
    }
    if (!to) return;
    *to = (HiTwin){.r = r, .dx = dx, .dy = dy, .tile = 3, .live = 1, .from = {vk.hiCount, vk.hiWideCount}};
    while ((r.x1 - r.x0) >> to->tile >= HI_TWIN_TILES || (r.y1 - r.y0) >> to->tile >= HI_TWIN_TILES) to->tile++;
    hiTwin.live++;
    to->number = (uint32_t)++hiTwin.frames;
    hiTwinViewports();
    hiTwin.face.known = 0;
}

/* The images are about to be made again, from what is in them. */
static void hiTwinClose(void) {
    for (int i = 0; i < HI_TWINS && hiTwin.live; i++) if (hiTwin.at[i].live) hiTwinEnd(recording(), &hiTwin.at[i]);
}

/* For the tests: whether all frames are shared from here on, or none is.
 * Returns how many triangles were left out so far; again: how many faces of
 * the 4:3 pass were made in the wide one. */
uint64_t gvkHiFrameSharing(int on, uint64_t* again) {
    endBatch();
    hiTwinClose();
    hiTwin.off = !on;
    if (again) *again = hiTwin.again;
    return hiTwin.triangles;
}

/* Whether this device draws them so. */
int gvkHiFramesShared(void) { return hiTwinOn(); }

/* They are gone, or about to be filled anew. */
static void hiTwinForget(void) {
    for (int i = 0; i < HI_TWINS; i++) hiTwinDrop(&hiTwin.at[i]);
}

/* A scene begins (its rectangles are set). A frame it draws in stays one
 * with the wide one's middle if both hold the same scene. */
void hiTwinSceneBegin(void) {
    hiTwin.scene = NULL;
    VRect a = vk.scene.rect[SCENE_NARROW], b = vk.scene.rect[SCENE_WIDE];
    for (int i = 0; i < HI_TWINS; i++) {
        HiTwin* t = &hiTwin.at[i];
        if (!t->live || !rectsMeet(a, t->r)) continue;
        if (vk.scene.targets == 2 && rectWithin(a, t->r) &&
            b.x0 + vk.scene.insetX == a.x0 + t->dx && b.y0 + vk.scene.insetY == a.y0 + t->dy) hiTwin.scene = t;
        else hiTwinEnd(recording(), t);
    }
}

/* The scene's batches are drawn. Its effects take each frame's own colour and
 * depth, and may round a colour differently in each (their shaders), so from
 * there on the frames are two. */
void hiTwinSceneEnd(int effects) {
    if (hiTwin.scene && effects) {
        hiTwinBring(recording(), hiTwin.scene);
        if (hiTwin.scene) hiTwinDrop(hiTwin.scene);
    }
    hiTwin.scene = NULL;
}

static void finishBatch(int nativeOnly) {
    int keepWide = nativeOnly && wideIndependentOfNative();
    if (hiShared.layout && keepWide && vk.hiWideCount) hiShared.wideRetained = 1;
    int keepWideNative = nativeOnly && wideNativeIndependent();
    if (!vk.rendering) {
        if (vk.device != VK_NULL_HANDLE) {
            resFlush(frame());
            if (vk.wideCount && !keepWideNative) drawWideBatch(frame());
            if (vk.hiWideCount && !keepWide) {
                if (hiTwin.live || hiFaceCount) hiTwinBatch(frame(), 0);
                drawHiBatch(frame(),1);
            }
        }
        return;
    }
    FrameCtx* f = frame();
    uint32_t count = (uint32_t)(f->vertexUsed / sizeof(GpuVertex)) - vk.batchFirst;
    /* CPU-resolved native draws can still have enhanced/wide work. Do not
     * open an empty native render pass for every such batch. */
    if (count) {
        barrierIfNeeded(f->cmd);
        int query=gtStart(f->cmd,GT_DRAW);
        vk.statBatches++;
        if(vk.orderedEnabled && vk.tileDraw) {
            drawTile(f,vk.batchFirst,count);
        } else if(vk.orderedEnabled) {
            VkDeviceSize offset = (VkDeviceSize)vk.batchFirst * sizeof(GpuVertex);
            drawOrderedNative(f, (const GpuVertex*)(f->vertices.map + offset), offset, count, 0);
        } else {
            VkRenderingInfo ri={.sType=VK_STRUCTURE_TYPE_RENDERING_INFO,
                .renderArea={{0,0},{VRAM_W,VRAM_H}},.layerCount=1};
            vkCmdBeginRendering(f->cmd,&ri);
            vkCmdBindPipeline(f->cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,vk.drawPipeline);
            vkCmdBindDescriptorSets(f->cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,vk.drawPipelineLayout,0,1,&f->drawSet,0,NULL);
            VkDeviceSize offset=0;
            vkCmdBindVertexBuffers(f->cmd,0,1,&f->vertices.buffer,&offset);
            VkViewport viewport={0,0,(float)VRAM_W,(float)VRAM_H,0,1};
            VkRect2D scissor={{0,0},{VRAM_W,VRAM_H}};
            vkCmdSetViewport(f->cmd,0,1,&viewport);vkCmdSetScissor(f->cmd,0,1,&scissor);
            vkCmdDraw(f->cmd,count,1,vk.batchFirst,0);
            vkCmdEndRendering(f->cmd);
        }
        gtStop(f->cmd,query);
    }
    vk.rendering=0;vk.needBarrier=1;
    resFlush(f);
    if (vk.wideCount && !keepWideNative) drawWideBatch(f);
    if (hiSharedThread && (vk.hiCount || vk.hiWideCount)) hiSharedReady();
    size_t end = hiTwin.live || hiFaceCount ? hiTwinBatch(f, keepWide) : 0;
    if (end || !hiShared.layout || keepWide || !drawHiSharedBatch(f, 0)) {
        if (vk.hiCount) drawHiBatch(f,0);
        if (vk.hiWideCount && !keepWide) drawHiBatch(f,1);
        /* Keep the twins' reservation without rewinding past any extra
         * vertices used to divide crossing Gear surfaces on the wide pass. */
        if (end > f->vertexUsed) f->vertexUsed = end;
    }
    hiTwin.cuts = 0;
    if (hiTwin.mark) hiTwinMark(f->cmd);
}

void endBatch(void) { finishBatch(0); }
static void endNativeBatch(void) { finishBatch(1); }

static void beginBatch(void) {
    recording();
    vk.batchFirst=(uint32_t)(frame()->vertexUsed/sizeof(GpuVertex));
    vk.rendering=1;
    vk.tileBox[0]=(float)VRAM_W;vk.tileBox[1]=(float)VRAM_H;vk.tileBox[2]=vk.tileBox[3]=0;vk.tileWhole=0;
}

/* Hand the current context to the queue (signalling its fence) and move on. */
void submitFrame(const VkSemaphore* wait, const VkSemaphore* signal) {
    if (vk.hiWideCount || vk.wideCount) endBatch();
    FrameCtx* f = frame();
    if (!f->recording) {
        return;
    }
    if (!vk.rendering) {
        resFlush(f);
    }
    if (f->autoRecorded)
        vkCmdWriteTimestamp2(f->cmd, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, f->autoQueries, 1);
    VK_CHECK(vkEndCommandBuffer(f->cmd));
    VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.waitSemaphoreCount = wait != NULL;
    si.pWaitSemaphores = wait;
    si.pWaitDstStageMask = &waitStage;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &f->cmd;
    si.signalSemaphoreCount = signal != NULL;
    si.pSignalSemaphores = signal;
    uint64_t began = cpuTimingOn && cpuTimingFromEnv() ? SDL_GetTicksNS() : 0;
    VkResult submitted = vkQueueSubmit(vk.queue, 1, &si, f->fence);
    if (began) cpuTimeVkCall(CPU_VK_SUBMIT, began);
    /* XG_VK_FAIL=lost: the submit after the second picture is reported lost, as the Pixel 9 and 10a's
     * Mali-G715 report theirs (xg-c4lww); the work itself was submitted, so the shutdown's waits end. */
    if (submitted == VK_SUCCESS && (vk.failTest & VK_FAIL_LOST) && safeStartPictures() >= 2) {
        submitted = VK_ERROR_DEVICE_LOST;
    }
    VK_CHECK(submitted);
    vk.statSubmits++;
    f->recording = 0;
    f->submitted = 1;
    vk.cur = (vk.cur + 1) % FRAMES;
}

/* ---- pack images kept on the GPU ----------------------------------------------- */

/* Texture pack images (TextureSample.keep, texture_pack.c) go to a
 * device-local buffer once and stay there, found again by their revision,
 * patch and scale: a field at 4x draws from a few dozen whole pages every
 * frame, which the span arena would have to copy each frame. Index maps are
 * kept as bytes and coloured in hires.frag with the primitive's live CLUT,
 * so palette changes cost nothing. A full buffer starts over (after the
 * device is idle); a picture too big for it goes the span way. The buffer
 * is set 0's binding 8 (a 16-byte stand-in until the first pack image). */
#define RES_ENTRIES 16384
#define RES_HASH 32768
#define RES_STAGE_BYTES (32u << 20) /* upload room in each frame context */
#define RES_MIP_ENTRIES (RES_ENTRIES / 4)
#define RES_MIP_WORDS (16u << 18)
typedef struct {
    uint64_t revision, palette;
    int u, v, w, h, scale, indexed, packMip;
    uint32_t offset; /* in words */
} ResEntry;
static ResEntry resEntries[RES_ENTRIES];
static int32_t resBucket[RES_HASH], resChain[RES_ENTRIES]; /* index + 1, 0 end */
static int resCount;
static unsigned resMipCount, resMipWords, resPackMipWords;

static uint32_t resHash(const TextureSample* s, uint64_t palette) {
    uint64_t k = s->revision ^ ((uint64_t)(uint16_t)s->u << 16) ^ ((uint64_t)(uint16_t)s->v << 32) ^
                 ((uint64_t)s->w << 44) ^ ((uint64_t)s->h << 54) ^ (uint64_t)s->scale ^ palette;
    k ^= k >> 31;
    k *= 0x9E3779B97F4A7C15ull;
    return (uint32_t)(k >> 40) & (RES_HASH - 1);
}

static void resWriteSet(FrameCtx* f) {
    VkDescriptorBufferInfo bi = {vk.resBuf != VK_NULL_HANDLE ? vk.resBuf : vk.resDummy, 0, VK_WHOLE_SIZE};
    VkWriteDescriptorSet writes[5 + INTERP_SETS] = {{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
        .dstSet = f->set, .dstBinding = RESIDENT_BINDING, .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &bi}};
    writes[1] = writes[0];
    writes[1].dstSet = f->wideTailSet;
    unsigned n = 2;
    if (vk.storageLimit4) {
        writes[n] = writes[0];
        writes[n++].dstSet = f->drawSet;
        writes[n] = writes[0];
        writes[n++].dstSet = f->drawWideTailSet;
    }
    if (f->packMipSet != VK_NULL_HANDLE) {
        writes[n] = writes[0];
        writes[n].dstSet = f->packMipSet;
        writes[n++].dstBinding = 0;
    }
    for (int s = 0; s < INTERP_SETS; ++s) {
        if (!f->interpolationSet[s]) continue;
        writes[n] = writes[0];
        writes[n++].dstSet = f->interpolationSet[s];
    }
    vkUpdateDescriptorSets(vk.device, n, writes, 0, NULL);
}

static int storageBuffer(VkBuffer* b, VkDeviceMemory* m, VkDeviceSize size, VkBufferUsageFlags usage, int system) {
    VkBufferCreateInfo bi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = size;
    bi.usage = usage;
    bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (vkCreateBuffer(vk.device, &bi, NULL, b) != VK_SUCCESS) {
        *b = VK_NULL_HANDLE;
        return 0;
    }
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(vk.device, *b, &req);
    VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    if (system) {
        /* Only a separate heap saves VRAM. The GPU copies the data in both
         * directions, so the buffer never needs mapping by the CPU. */
        uint32_t i = 0;
        for (; i < vk.memProps.memoryTypeCount; i++) {
            uint32_t heap = vk.memProps.memoryTypes[i].heapIndex;
            if ((req.memoryTypeBits & (1u << i)) &&
                !(vk.memProps.memoryHeaps[heap].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)) break;
        }
        if (i == vk.memProps.memoryTypeCount) {
            vkDestroyBuffer(vk.device, *b, NULL);
            *b = VK_NULL_HANDLE;
            return 0;
        }
        ai.memoryTypeIndex = i;
    } else {
        ai.memoryTypeIndex = findMemory(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0);
    }
    if (vkAllocateMemory(vk.device, &ai, NULL, m) != VK_SUCCESS) {
        vkDestroyBuffer(vk.device, *b, NULL);
        *b = VK_NULL_HANDLE;
        *m = VK_NULL_HANDLE;
        return 0;
    }
    VK_CHECK(vkBindBufferMemory(vk.device, *b, *m, 0));
    return 1;
}

static int deviceBuffer(VkBuffer* b, VkDeviceMemory* m, VkDeviceSize size, VkBufferUsageFlags usage) {
    return storageBuffer(b, m, size, usage, 0);
}

/* ---- the lists' direct passes: setup ----------------------------------------
 *
 * Where a device orders fragments neither by interlock nor in tile memory,
 * every primitive of a batch went through the per-pixel lists: each fragment
 * a node, each pixel sorted and applied by ordered.comp. Measured on a
 * Radeon RX 550 at 5x in a field (the Thames' drinking room, xg-cuiw), the
 * lists cost a little over twice what drawing the same triangles once does,
 * and most of a field frame never needs them: an opaque face's or a fill's
 * word is the same whatever is under it, so for those "in order" only means
 * that the last one drawn stays, which is how a device writes any colour
 * attachment. hiDirectRun draws them into a scratch attachment and copies
 * the pixels written back into the copy (shaders/direct.comp); seam strips
 * (hi-res geometry's, five times a face's triangles) the same way in reverse
 * order. Blended and mask-checked primitives, text edges and sprites keep
 * the lists. */
static void hiDirectDestroy(void) {
    VkPipeline* pipelines[] = {&vk.direct.draw[0][0], &vk.direct.draw[1][0], &vk.direct.draw[0][1], &vk.direct.draw[1][1],
                               &vk.direct.drawNative[0][0], &vk.direct.drawNative[1][0], &vk.direct.drawNative[0][1], &vk.direct.drawNative[1][1],
                               &vk.direct.copy[0], &vk.direct.copy[1],
                               &vk.direct.nativeDraw[0], &vk.direct.nativeDraw[1], &vk.direct.nativeCopy,
                               &vk.direct.smoothDraw[0][0], &vk.direct.smoothDraw[1][0], &vk.direct.smoothDraw[0][1],
                               &vk.direct.smoothDraw[1][1], &vk.direct.smoothCopy[0], &vk.direct.smoothCopy[1]};
    for (size_t i = 0; i < sizeof(pipelines) / sizeof(*pipelines); i++) {
        if (*pipelines[i]) { hiPipelineForget(*pipelines[i]); vkDestroyPipeline(vk.device, *pipelines[i], NULL); }
        *pipelines[i] = VK_NULL_HANDLE;
    }
    for (int depth = 0; depth < 2; depth++) {
        if (vk.direct.coarseCopy[depth]) vkDestroyPipeline(vk.device, vk.direct.coarseCopy[depth], NULL);
        for (int wide = 0; wide < 2; wide++) {
            if (vk.direct.coarseDraw[wide][depth]) { hiPipelineForget(vk.direct.coarseDraw[wide][depth]); vkDestroyPipeline(vk.device, vk.direct.coarseDraw[wide][depth], NULL); }
            if (vk.direct.priorityNative[wide][depth]) { hiPipelineForget(vk.direct.priorityNative[wide][depth]); vkDestroyPipeline(vk.device, vk.direct.priorityNative[wide][depth], NULL); }
        }
    }
    for (int smooth = 0; smooth < 2; smooth++) {
        for (int wide = 0; wide < 2; wide++) {
            for (int depth = 0; depth < 2; depth++) {
                VkPipeline pipeline = vk.direct.priorityDraw[smooth][wide][depth];
                if (pipeline) { hiPipelineForget(pipeline); vkDestroyPipeline(vk.device, pipeline, NULL); }
            }
        }
    }
    destroyImage(&vk.direct.priorityImage, &vk.direct.priorityMemory, &vk.direct.priorityView);
    if (vk.direct.copyLayout) vkDestroyPipelineLayout(vk.device, vk.direct.copyLayout, NULL);
    if (vk.direct.pool) vkDestroyDescriptorPool(vk.device, vk.direct.pool, NULL);
    if (vk.direct.setLayout) vkDestroyDescriptorSetLayout(vk.device, vk.direct.setLayout, NULL);
    destroyImage(&vk.direct.image, &vk.direct.memory, &vk.direct.view);
    destroyImage(&vk.direct.depthImage, &vk.direct.depthMemory, &vk.direct.depthView);
    for (size_t i = 0; i < sizeof(vk.direct.retired) / sizeof(vk.direct.retired[0]); i++)
        destroyImage(&vk.direct.retired[i].image, &vk.direct.retired[i].memory, &vk.direct.retired[i].view);
    uint64_t passes = vk.direct.passes, priorityPasses = vk.direct.priorityPasses;
    uint64_t coarsePasses = vk.direct.coarsePasses, nativePasses = vk.direct.nativePasses;
    memset(&vk.direct, 0, sizeof(vk.direct));
    vk.direct.passes = passes;
    vk.direct.priorityPasses = priorityPasses;
    vk.direct.coarsePasses = coarsePasses;
    vk.direct.nativePasses = nativePasses;
}

static void hiPriorityMake(void) {
    VkFormatProperties format;
    vkGetPhysicalDeviceFormatProperties(vk.physical, VK_FORMAT_D16_UNORM, &format);
    if (!(format.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)) return;
    struct Stage { const uint32_t* code; size_t bytes; };
#define PRIORITY_STAGE(name) {name, sizeof(name)}
    static const struct Stage vertex[2][2][2] = {
        {{PRIORITY_STAGE(hiresVertSpv), PRIORITY_STAGE(hiresDepthVertSpv)},
         {PRIORITY_STAGE(hiresWideVertSpv), PRIORITY_STAGE(hiresWideDepthVertSpv)}},
        {{PRIORITY_STAGE(xgSpv_hires_smooth_vert), PRIORITY_STAGE(xgSpv_hires_depth_smooth_vert)},
         {PRIORITY_STAGE(xgSpv_hires_wide_smooth_vert), PRIORITY_STAGE(xgSpv_hires_wide_depth_smooth_vert)}},
    };
    static const struct Stage fragment[2][2][2] = {
        {{PRIORITY_STAGE(hiresDirectFragSpv), PRIORITY_STAGE(xgSpv_hires_direct_depth_frag)},
         {PRIORITY_STAGE(hiresWideDirectFragSpv), PRIORITY_STAGE(xgSpv_hires_wide_direct_depth_frag)}},
        {{PRIORITY_STAGE(xgSpv_hires_direct_smooth_frag), PRIORITY_STAGE(xgSpv_hires_direct_depth_smooth_frag)},
         {PRIORITY_STAGE(xgSpv_hires_wide_direct_smooth_frag), PRIORITY_STAGE(xgSpv_hires_wide_direct_depth_smooth_frag)}},
    };
#undef PRIORITY_STAGE
    for (int smooth = 0; smooth < 2; smooth++) {
        for (int wide = 0; wide < 2; wide++) {
            for (int depth = 0; depth < 2; depth++) {
                struct Stage v = vertex[smooth][wide][depth], f = fragment[smooth][wide][depth];
                vk.direct.priorityDraw[smooth][wide][depth] = makeHiPipeline(
                    v.code, v.bytes, f.code, f.bytes, depth ? 6 : 5, depth, HI_GENERAL, VK_SAMPLE_COUNT_1_BIT, VK_TRUE);
                if (vk.env.polaris && !smooth && vk.direct.priorityDraw[smooth][wide][depth])
                    vk.direct.priorityNative[wide][depth] = makeHiPipeline(
                        v.code, v.bytes, f.code, f.bytes, depth ? 6 : 5, depth, HI_NATIVE_TRUE, VK_SAMPLE_COUNT_1_BIT, VK_TRUE);
            }
        }
    }
}

static void hiDirectCoarseMake(void) {
    vk.direct.coarseState = 1;
    struct Stage { const uint32_t* code; size_t bytes; };
#define COARSE_STAGE(name) {name, sizeof(name)}
    static const struct Stage vertex[2][2] = {
        {COARSE_STAGE(hiresCoarseVertSpv), COARSE_STAGE(hiresCoarseDepthVertSpv)},
        {COARSE_STAGE(hiresWideCoarseVertSpv), COARSE_STAGE(hiresWideCoarseDepthVertSpv)},
    };
    static const struct Stage fragment[2][2] = {
        {COARSE_STAGE(xgSpv_hires_direct_coarse_frag), COARSE_STAGE(xgSpv_hires_direct_coarse_depth_frag)},
        {COARSE_STAGE(xgSpv_hires_wide_direct_coarse_frag), COARSE_STAGE(xgSpv_hires_wide_direct_coarse_depth_frag)},
    };
    static const struct Stage compute[2] = {
        COARSE_STAGE(xgSpv_direct_coarse_comp), COARSE_STAGE(xgSpv_direct_coarse_depth_comp),
    };
#undef COARSE_STAGE
    for (int depth = 0; depth < 2; depth++) {
        VkShaderModule module = shaderModule(compute[depth].code, compute[depth].bytes);
        VkComputePipelineCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = vk.direct.copyLayout};
        ci.stage = (VkPipelineShaderStageCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
            .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = module, .pName = "main"};
        VkResult result = vkCreateComputePipelines(vk.device, pipelineCacheUse(), 1, &ci, NULL, &vk.direct.coarseCopy[depth]);
        vkDestroyShaderModule(vk.device, module, NULL);
        if (result != VK_SUCCESS) {
            vkDestroyPipeline(vk.device, vk.direct.coarseCopy[depth], NULL);
            vk.direct.coarseCopy[depth] = VK_NULL_HANDLE;
            continue;
        }
        for (int wide = 0; wide < 2; wide++) {
            struct Stage v = vertex[wide][depth], f = fragment[wide][depth];
            vk.direct.coarseDraw[wide][depth] = createHiPipelineDepth(v.code, v.bytes, f.code, f.bytes, depth ? 6 : 5, depth);
        }
    }
}

/* With the ordered fallback's own pipelines (orderedMake). XG_VK_NO_DIRECT=1
 * keeps every primitive on the lists, for comparisons. */
/* hiDirectMake's draws the driver refused when they were compiled beside the start (orderedWarm, xg-kdpyg): one bit
 * each, in its order (the draws, then the smoothed ones; each plain, wide, depth, wide depth). A refusal is not
 * cached, and asking again cost the Galaxy A23's game thread 2.7 s (Adreno 619 refused six); refused, it is left
 * out as a refusal leaves it. Written on that thread, read here once it is joined. */
static uint32_t directRefused;
static int directWarmed;

static VkPipeline directDraw(int i, const uint32_t* vs, size_t vsSize, const uint32_t* fs, size_t fsSize, int vertices,
                             int depth) {
    if (directWarmed) return directRefused & (1u << i) ? VK_NULL_HANDLE : createHiPipelineDepth(vs, vsSize, fs, fsSize, vertices, depth);
    VkPipeline p = createHiPipelineDepth(vs, vsSize, fs, fsSize, vertices, depth);
    if (p == VK_NULL_HANDLE) directRefused |= 1u << i; /* (for the line below; asked once here) */
    return p;
}

/* The worker and synchronous path use the same layout. A failed attempt leaves
 * no handles behind so the game thread can retry after the join. */
static int hiDirectLayout(void) {
    if (vk.storageLimit4) return 0;
    /* Set 1 of the copy back: the scratch images. Set 2 (the depth build): the scene's depth image. */
    VkDescriptorSetLayoutBinding bindings[2] = {
        {0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
        {1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL}};
    VkDescriptorSetLayoutCreateInfo di = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = 2, .pBindings = bindings};
    if (vkCreateDescriptorSetLayout(vk.device, &di, NULL, &vk.direct.setLayout) != VK_SUCCESS) vk.direct.setLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout sets[3] = {vk.setLayout, vk.direct.setLayout, vk.movieSetLayout};
    VkPushConstantRange range = {VK_SHADER_STAGE_COMPUTE_BIT, 0, 56};
    VkPipelineLayoutCreateInfo li = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    li.setLayoutCount = 3; li.pSetLayouts = sets;
    li.pushConstantRangeCount = 1; li.pPushConstantRanges = &range;
    if (!vk.direct.setLayout || vkCreatePipelineLayout(vk.device, &li, NULL, &vk.direct.copyLayout) != VK_SUCCESS)
        vk.direct.copyLayout = VK_NULL_HANDLE;
    if (vk.direct.copyLayout) return 1;
    if (vk.direct.setLayout) vkDestroyDescriptorSetLayout(vk.device, vk.direct.setLayout, NULL);
    vk.direct.setLayout = VK_NULL_HANDLE;
    return 0;
}

/* These pipelines can take seconds even after the ordinary draws were cached.
 * Keep their actual handles. Only ordered draws use them, and orderingSet and
 * shutdown both join the worker first. The pool and images stay on the game thread. */
static void hiDirectVariants(int background) {
    VkPhysicalDeviceProperties device;
    vkGetPhysicalDeviceProperties(vk.physical, &device);
    bool radeon = device.vendorID == 0x1002;
    Making before = makingBegin(VK_FAIL_ORDERED, 1);
    int native = envFlagOr("XG_VK_NATIVE_DIRECT", radeon);
    int priority = envFlagOr("XG_VK_DIRECT_PRIORITY", radeon);
    uint64_t start = SDL_GetTicksNS();
    if (native) {
        vk.direct.nativeDraw[0] = createPipeline(drawVertSpv, sizeof(drawVertSpv),
            xgSpv_draw_direct_frag, sizeof(xgSpv_draw_direct_frag), 7, VK_FORMAT_R32_UINT);
        vk.direct.nativeDraw[1] = createPipeline(drawWideVertSpv, sizeof(drawWideVertSpv),
            xgSpv_draw_wide_direct_frag, sizeof(xgSpv_draw_wide_direct_frag), 8, VK_FORMAT_R32_UINT);
        VkShaderModule module = shaderModuleFor(xgSpv_direct_native_comp, sizeof(xgSpv_direct_native_comp), 1);
        VkComputePipelineCreateInfo ci = {
            .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = vk.direct.copyLayout,
            .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                      .module = module, .pName = "main"},
        };
        if (module) {
            vk.direct.nativeCopy = computePipeline(&ci);
            vkDestroyShaderModule(vk.device, module, NULL);
        }
    }
    uint64_t middle = SDL_GetTicksNS();
    if (priority) hiPriorityMake();
    makingEnd(before);
    if (native || priority)
        gpuLog("vulkan: direct variants on %s thread (native %.0f ms, priority %.0f ms)",
               background ? "build" : "game", (double)(middle - start) / 1e6, (double)(SDL_GetTicksNS() - middle) / 1e6);
    vk.direct.coarseState = envFlagOr("XG_VK_DIRECT_COARSE", radeon) ? 0 : -1;
}

/* These Adreno Vulkan 1.1 drivers can accept the direct pipelines but
 * draw incorrect pixels in mixed batches. Use ordered lists for both
 * background preparation and drawing. XG_VK_NO_DIRECT=0 opts back in. */
#ifdef __ANDROID__
static const char* adrenoListModel(const VkPhysicalDeviceProperties* p) {
    if (p->vendorID != 0x5143 || VK_API_VERSION_MAJOR(p->apiVersion) != 1 ||
        VK_API_VERSION_MINOR(p->apiVersion) != 1) return NULL;
    if (strcmp(p->deviceName, "Adreno (TM) 619") == 0) return "619";
    if (strcmp(p->deviceName, "Adreno (TM) 620") == 0) return "620";
    if (strcmp(p->deviceName, "Adreno (TM) 642L") == 0) return "642L";
    if (strcmp(p->deviceName, "Adreno (TM) 650") == 0) return "650";
    if (strcmp(p->deviceName, "Adreno (TM) 660") == 0) return "660";
    return NULL;
}
#endif

/* The composite for two views holds the lighting math twice. With lamps
 * these drivers round the two copies apart, by up to 19 of 255 in a wide
 * halo (measured on the 642L). The dust's variant runs one copy for both
 * views and gives the picture of two separate passes. */
static int lampPairDefault(void) {
    int once = 0;
#ifdef __ANDROID__
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(vk.physical, &props);
    once = adrenoListModel(&props) != NULL;
#endif
    return envFlagOr("XG_VK_LAMP_PAIR_ONCE", once);
}

/* The Adreno 830's driver miscompiles the composites that light two views in
 * one draw. With dust, leaf shadows or light from water the colours are off by
 * up to 132 of 255, and two variants of the same math disagree (measured on
 * driver 0x80320001, Vulkan 1.3). The composite for one view gives the same
 * picture every time there, so each view gets a draw of its own; measured cost
 * on Galaxy S25 Ultra (320x224 + 428x224): +0.18 to +0.29 ms/f at 2x, +0.35 to
 * +0.60 ms/f at 3x (3.28-5.57 ms/f total). The blur, the
 * particles and the film still draw both views at once. On the Adreno 840 both
 * ways give the same picture. XG_VK_NO_LIGHT_PAIR=0 opts back in. */
static int lightPairOff(void) {
    int requested = envFlagOr("XG_VK_NO_LIGHT_PAIR", -1);
    if (requested > 0) gpuLog("vulkan: paired lighting off, as asked (XG_VK_NO_LIGHT_PAIR)");
    if (requested >= 0) return requested;
#ifdef __ANDROID__
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(vk.physical, &props);
    if (props.vendorID == 0x5143 && strcmp(props.deviceName, "Adreno (TM) 830") == 0) {
        gpuLog("vulkan: paired lighting off on Adreno 830, its driver miscompiles it (XG_VK_NO_LIGHT_PAIR=0 for paired lighting)");
        return 1;
    }
#endif
    return 0;
}

static int directPassesOff(void) {
    int requested = envFlagOr("XG_VK_NO_DIRECT", -1);
    if (requested >= 0) return requested;
#ifdef __ANDROID__
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(vk.physical, &props);
    const char* model = adrenoListModel(&props);
    if (model) {
        gpuLog("vulkan: using ordered lists on Adreno %s Vulkan 1.1 by default (XG_VK_NO_DIRECT=0 for direct passes)", model);
        return 1;
    }
#endif
    return 0;
}

static void hiDirectMake(void) {
    if (vk.direct.state) return;
    vk.direct.state = -1;
    if (directPassesOff()) return;
    int prepared = vk.direct.copyLayout != VK_NULL_HANDLE;
    if (!prepared) hiDirectLayout();
    uint64_t t0 = SDL_GetTicksNS(), t1 = t0, t2 = t0, t3 = t0; /* its groups' times, in its line below (xg-kdpyg) */
    if (vk.direct.copyLayout && hiDirectPool()) {
        vk.direct.draw[0][0] = directDraw(0, hiresVertSpv, sizeof(hiresVertSpv), hiresDirectFragSpv, sizeof(hiresDirectFragSpv), 5, 0);
        vk.direct.draw[1][0] = directDraw(1, hiresWideVertSpv, sizeof(hiresWideVertSpv), hiresWideDirectFragSpv,
                                          sizeof(hiresWideDirectFragSpv), 5, 0);
        /* A registered scene's faces: the second attachment and HiVertex.z. Without these two
         * (or their copy back) such faces keep the lists. */
        vk.direct.draw[0][1] = directDraw(2, hiresDepthVertSpv, sizeof(hiresDepthVertSpv), xgSpv_hires_direct_depth_frag,
                                          sizeof(xgSpv_hires_direct_depth_frag), 6, 1);
        vk.direct.draw[1][1] = directDraw(3, hiresWideDepthVertSpv, sizeof(hiresWideDepthVertSpv),
                                          xgSpv_hires_wide_direct_depth_frag, sizeof(xgSpv_hires_wide_direct_depth_frag), 6, 1);
        t1 = SDL_GetTicksNS();
        /* The scene's edges smoothed in the passes (gvkSceneEdges): the faces' builds and their copy back. */
        vk.direct.smoothDraw[0][0] = directDraw(4, xgSpv_hires_smooth_vert, sizeof(xgSpv_hires_smooth_vert),
            xgSpv_hires_direct_smooth_frag, sizeof(xgSpv_hires_direct_smooth_frag), 5, 0);
        vk.direct.smoothDraw[1][0] = directDraw(5, xgSpv_hires_wide_smooth_vert, sizeof(xgSpv_hires_wide_smooth_vert),
            xgSpv_hires_wide_direct_smooth_frag, sizeof(xgSpv_hires_wide_direct_smooth_frag), 5, 0);
        vk.direct.smoothDraw[0][1] = directDraw(6, xgSpv_hires_depth_smooth_vert, sizeof(xgSpv_hires_depth_smooth_vert),
            xgSpv_hires_direct_depth_smooth_frag, sizeof(xgSpv_hires_direct_depth_smooth_frag), 6, 1);
        vk.direct.smoothDraw[1][1] = directDraw(7, xgSpv_hires_wide_depth_smooth_vert,
            sizeof(xgSpv_hires_wide_depth_smooth_vert), xgSpv_hires_wide_direct_depth_smooth_frag,
            sizeof(xgSpv_hires_wide_direct_depth_smooth_frag), 6, 1);
        t2 = SDL_GetTicksNS();
        for (int build = 0; build < 4; build++) {
            int depth = build & 1, smooth = build >> 1;
            VkShaderModule module =
                smooth ? (depth ? shaderModule(xgSpv_direct_depth_smooth_comp, sizeof(xgSpv_direct_depth_smooth_comp))
                                : shaderModule(xgSpv_direct_smooth_comp, sizeof(xgSpv_direct_smooth_comp)))
                       : (depth ? shaderModule(xgSpv_direct_depth_comp, sizeof(xgSpv_direct_depth_comp))
                                : shaderModule(directCompSpv, sizeof(directCompSpv)));
            VkPipeline* pipeline = smooth ? &vk.direct.smoothCopy[depth] : &vk.direct.copy[depth];
            VkComputePipelineCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
            ci.stage = (VkPipelineShaderStageCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = module, .pName = "main"};
            ci.layout = vk.direct.copyLayout;
            if (vkCreateComputePipelines(vk.device, pipelineCacheUse(), 1, &ci, NULL, pipeline) != VK_SUCCESS)
                *pipeline = VK_NULL_HANDLE;
            vkDestroyShaderModule(vk.device, module, NULL);
        }
        t3 = SDL_GetTicksNS();
    }
    gpuLog("vulkan: direct passes' pipelines made in %.0f ms (draws %.0f, smoothed draws %.0f, copies back %.0f)%s",
           (double)(t3 - t0) / 1e6, (double)(t1 - t0) / 1e6, (double)(t2 - t1) / 1e6, (double)(t3 - t2) / 1e6,
           directWarmed && directRefused ? "; the draws refused beside the start not asked again" : "");
    if (directRefused)
        gpuLog("vulkan: direct passes: draws refused by the driver: 0x%02x (plain, wide, depth, wide depth; then smoothed)",
               directRefused);
    if (!vk.direct.draw[0][0] || !vk.direct.draw[1][0] || !vk.direct.copy[0]) {
        hiDirectDestroy();
        vk.direct.state = -1;
        gpuLog("vulkan: no direct passes on this device; every primitive takes the lists");
        return;
    }
    if (!prepared) hiDirectVariants(0);
    {
        Making optBefore = makingBegin(VK_FAIL_ORDERED, 1);
        if (vk.direct.draw[0][0])
            vk.direct.drawNative[0][0] = createHiPipelineNative(hiresVertSpv, sizeof(hiresVertSpv), hiresDirectFragSpv,
                                                                sizeof(hiresDirectFragSpv), 5, 0);
        if (vk.direct.draw[1][0])
            vk.direct.drawNative[1][0] = createHiPipelineNative(hiresWideVertSpv, sizeof(hiresWideVertSpv),
                                                                hiresWideDirectFragSpv, sizeof(hiresWideDirectFragSpv), 5, 0);
        if (vk.direct.draw[0][1])
            vk.direct.drawNative[0][1] = createHiPipelineNative(hiresDepthVertSpv, sizeof(hiresDepthVertSpv),
                                                                xgSpv_hires_direct_depth_frag,
                                                                sizeof(xgSpv_hires_direct_depth_frag), 6, 1);
        if (vk.direct.draw[1][1])
            vk.direct.drawNative[1][1] = createHiPipelineNative(hiresWideDepthVertSpv, sizeof(hiresWideDepthVertSpv),
                                                                xgSpv_hires_wide_direct_depth_frag,
                                                                sizeof(xgSpv_hires_wide_direct_depth_frag), 6, 1);
        makingEnd(optBefore);
    }
    vk.direct.state = 1;
    uint64_t coarseStart = SDL_GetTicksNS();
    if (vk.direct.coarseState == 0 && hiresSceneScale()) {
        hiDirectCoarseMake();
        gpuLog("vulkan: direct coarse pipelines in %.0f ms", (double)(SDL_GetTicksNS() - coarseStart) / 1e6);
    }
    vk.direct.smooth = vk.direct.smoothDraw[0][0] && vk.direct.smoothDraw[1][0] && vk.direct.smoothDraw[0][1] &&
                       vk.direct.smoothDraw[1][1] && vk.direct.smoothCopy[0] && vk.direct.smoothCopy[1] &&
                       vk.direct.draw[0][1] && vk.direct.draw[1][1] && vk.direct.copy[1];
}

static void orderedDestroy(void) {
    hiDirectDestroy();
    VkPipeline* pipelines[]={&vk.orderedDraw,&vk.orderedWide,&vk.orderedHi,&vk.orderedHiWide,&vk.orderedResolve,&vk.tileDraw,
                              &vk.tileWideDraw,&vk.tileHiDraw,&vk.tileHiWideDraw,
                              &vk.orderedHiNative[0][0],&vk.orderedHiNative[0][1],&vk.orderedHiNative[1][0],&vk.orderedHiNative[1][1],
                              &vk.orderedHiDepth,&vk.orderedHiWideDepth,&vk.orderedResolveDepth,
                              &vk.orderedCoarse[0][0],&vk.orderedCoarse[0][1],&vk.orderedCoarse[1][0],&vk.orderedCoarse[1][1],
                              &vk.tileHiDepthDraw,&vk.tileHiWideDepthDraw,
                              &vk.tileUnit[0][0],&vk.tileUnit[0][1],&vk.tileUnit[1][0],&vk.tileUnit[1][1],
                              &vk.tileHiNative[0][0],&vk.tileHiNative[0][1],&vk.tileHiNative[1][0],&vk.tileHiNative[1][1],
                              &vk.tileUnitNative[0][0],&vk.tileUnitNative[0][1],&vk.tileUnitNative[1][0],&vk.tileUnitNative[1][1]};
    vk.orderedDepthState=0;
    for(size_t i=0;i<sizeof(pipelines)/sizeof(*pipelines);i++) {
        if(*pipelines[i]){hiPipelineForget(*pipelines[i]);vkDestroyPipeline(vk.device,*pipelines[i],NULL);}
        *pipelines[i]=VK_NULL_HANDLE;
    }
    if(vk.orderedPool)vkDestroyDescriptorPool(vk.device,vk.orderedPool,NULL);
    vk.orderedPool=VK_NULL_HANDLE;vk.orderedSet=VK_NULL_HANDLE;
    if(vk.orderedNodes)vkDestroyBuffer(vk.device,vk.orderedNodes,NULL);
    if(vk.orderedHeads)vkDestroyBuffer(vk.device,vk.orderedHeads,NULL);
    if(vk.orderedDepths)vkDestroyBuffer(vk.device,vk.orderedDepths,NULL);
    if(vk.orderedNodesMemory)vkFreeMemory(vk.device,vk.orderedNodesMemory,NULL);
    if(vk.orderedHeadsMemory)vkFreeMemory(vk.device,vk.orderedHeadsMemory,NULL);
    if(vk.orderedDepthsMemory)vkFreeMemory(vk.device,vk.orderedDepthsMemory,NULL);
    vk.orderedNodes=vk.orderedHeads=vk.orderedDepths=VK_NULL_HANDLE;
    vk.orderedNodesMemory=vk.orderedHeadsMemory=vk.orderedDepthsMemory=VK_NULL_HANDLE;
}

/* A tile image pass's pipeline refused: none of them, and no tile image passes from here on (the ordered
 * fallback's lists draw those batches, as on a GPU without tile image reads). Made with the ordered fallback,
 * before any is used. */
static void tileRefuse(VkResult r) {
    VkPipeline* made[] = {&vk.tileDraw, &vk.tileWideDraw, &vk.tileHiDraw, &vk.tileHiWideDraw,
                          &vk.tileUnit[0][0], &vk.tileUnit[0][1],
                          &vk.tileHiNative[0][0], &vk.tileHiNative[0][1],
                          &vk.tileUnitNative[0][0], &vk.tileUnitNative[0][1]};
    for (size_t i = 0; i < sizeof made / sizeof *made; i++) {
        if (*made[i] != VK_NULL_HANDLE) { hiPipelineForget(*made[i]); vkDestroyPipeline(vk.device, *made[i], NULL); }
        *made[i] = VK_NULL_HANDLE;
    }
    gpuLog("vulkan: a tile image pipeline failed (VkResult %d): tile image off (the ordered fallback's lists)", (int)r);
    vk.tileImage = 0;
    vk.tileRoaa = 0;
}

static VkPipeline orderedCoarseCreate(int depth, int wide) {
    typedef struct { const uint32_t* code; size_t bytes; } Stage;
#define ORDERED_STAGE(name) {name##Spv, sizeof(name##Spv)}
    static const Stage vertex[2][2] = {
        {ORDERED_STAGE(hiresCoarseOrderedVert), ORDERED_STAGE(hiresWideCoarseOrderedVert)},
        {ORDERED_STAGE(hiresCoarseOrderedDepthVert), ORDERED_STAGE(hiresWideCoarseOrderedDepthVert)},
    };
    static const Stage fragment[2][2] = {
        {ORDERED_STAGE(hiresCoarseOrderedFrag), ORDERED_STAGE(hiresWideCoarseOrderedFrag)},
        {ORDERED_STAGE(hiresCoarseOrderedDepthFrag), ORDERED_STAGE(hiresWideCoarseOrderedDepthFrag)},
    };
#undef ORDERED_STAGE
    Stage vs = vertex[depth][wide], fs = fragment[depth][wide];
    return createHiPipelineDepth(vs.code, vs.bytes, fs.code, fs.bytes, 3 + wide, depth);
}

static void orderedCoarseMake(int depth) {
    for (int wide = 0; wide < 2; ++wide) vk.orderedCoarse[depth][wide] = orderedCoarseCreate(depth, wide);
}

/* ---- pipelines compiled beside the start (xg-kdpyg) ------------------------------------------------------
 *
 * A first start (no pipeline cache yet) compiled every pipeline before its first picture, the screen black all
 * along: 10 to 13 s on a Pixel 10a and a Galaxy S22 Ultra, 47 s on a Galaxy A23 5G (Adreno 619), measured on
 * Firebase Test Lab (tools/android_testlab_check.py). With a window and no fragment interlock (the phones), two
 * groups are compiled on a thread of their own instead (backgroundBuild), and nothing drawn changes:
 *  - the hi-res copy's pipelines (createHiPipelines), which the game waits for where it first needs them
 *    (gvkHiReady: the copy at any scale, smooth motion, the scene effects, scene MSAA, the ordered fallback);
 *  - the ordered fallback's, cached or retained by orderedWarm so that its build on the game thread
 *    (orderedMake, at a vblank once they are: backgroundTick) takes them from the pipeline cache. Until then
 *    the batches are the exact split ones, which draw the same pixels (gpu_ordered_batches).
 * Interlock devices make both at the start, as before (their hi-res pipelines are read at once: hiSharedInit),
 * and so do headless runs (the tests) and safe starts; XG_VK_BACKGROUND_BUILD=0 or 1 turns it off or on.
 * A start that took nothing from the pipeline cache shows the app's Preparing screen (Android:
 * XgActivity.showPreparing) until its first picture is up, and so does a wait for the hi-res pipelines that
 * lasts. */
static void createHiPipelines(int parallel);

static struct {
    SDL_Thread* thread;
    SDL_Mutex* lock;
    SDL_Condition* changed;
    int hiDone;              /* createHiPipelines has run (lock) */
    SDL_AtomicInt hiKnown;   /* and every thread may read its result */
    SDL_AtomicInt warmDone;  /* orderedWarm has run */
    int orderedPending;      /* gvkInit's ordering mode, set at a vblank once warm (the game thread's) */
    int orderedMode;
    int preparing;           /* the Preparing screen is up, since this many pictures (the game thread's) */
    uint32_t preparingAt;
    char title[256];         /* the window's title before (a desktop's preparing says it there) */
    uint64_t preparingSince;
    uint64_t start;
} bg;

static void preparingShow(int on) {
    if (on == bg.preparing || SDL_GetCurrentThreadID() != vk.thread) return;
    bg.preparing = on;
    bg.preparingAt = vk.framesShown;
    if (on) {
        bg.preparingSince = SDL_GetTicksNS();
        gpuLog("vulkan: preparing the graphics (shown: the app's screen or the window's title)");
    } else {
        gpuLog("vulkan: preparing the graphics: done after %.1f s", (double)(SDL_GetTicksNS() - bg.preparingSince) / 1e9);
    }
#ifdef __ANDROID__
    if (androidPreparing) androidPreparing(on);
#else
    /* A desktop's window says it in its title (a windowed one: fullscreen shows none), English as the app's
     * screen: a first start with no cache of the drivers' own either compiled for 10 s and more before its first
     * picture on an Intel UHD 770 (Mesa's cache off), the window black till then. */
    SDL_Window* window = (SDL_Window*)vk.window;
    if (window == NULL) return;
    if (on) {
        const char* title = SDL_GetWindowTitle(window);
        snprintf(bg.title, sizeof bg.title, "%s", title != NULL ? title : "");
        char now[sizeof bg.title + 64];
        snprintf(now, sizeof now, "%s%sPreparing the graphics (first start only)...", bg.title, bg.title[0] ? " - " : "");
        SDL_SetWindowTitle(window, now);
    } else {
        SDL_SetWindowTitle(window, bg.title);
    }
#endif
}

/* The ordered fallback's graphics and resolve pipelines made once and thrown away, as orderedMake makes them
 * for this device (its tile passes where tile images are read, the copies' direct passes where not), so that its
 * own build finds them in the pipeline cache. Keep the direct layout and the native and priority
 * pipelines for use after the build thread is joined. */
static void orderedWarm(void) {
    VkPipeline made[32];
    int n = 0;
    uint64_t t0 = SDL_GetTicksNS(), t1 = t0, t2 = t0, t3 = t0, t4 = t0; /* its groups' times, in its line below */
    int hi = !vk.hiUnavailable; /* (made just before, on this thread) */
    Making before = makingBegin(VK_FAIL_ORDERED, 1);
    making.warming = 1;
    made[n++] = createPipeline(draw_ordered_vertSpv, sizeof(draw_ordered_vertSpv), draw_ordered_fragSpv,
                               sizeof(draw_ordered_fragSpv), 3, VK_FORMAT_UNDEFINED);
    made[n++] = createPipeline(draw_wide_ordered_vertSpv, sizeof(draw_wide_ordered_vertSpv), draw_wide_ordered_fragSpv,
                               sizeof(draw_wide_ordered_fragSpv), 4, VK_FORMAT_UNDEFINED);
    if (hi) {
        made[n++] = createHiPipelineDepth(hires_ordered_vertSpv, sizeof(hires_ordered_vertSpv), hires_ordered_fragSpv,
                                          sizeof(hires_ordered_fragSpv), 3, 0);
        made[n++] = createHiPipelineDepth(hires_wide_ordered_vertSpv, sizeof(hires_wide_ordered_vertSpv),
                                          hires_wide_ordered_fragSpv, sizeof(hires_wide_ordered_fragSpv), 4, 0);
        for (int wide = 0; wide < 2; wide++) made[n++] = orderedCoarseCreate(0, wide);
    }
    VkShaderModule module = shaderModuleFor(ordered_compSpv, sizeof(ordered_compSpv), 1);
    if (module) {
        VkComputePipelineCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        ci.stage = (VkPipelineShaderStageCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                                     .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = module, .pName = "main"};
        ci.layout = vk.orderedResolveLayout;
        made[n++] = computePipeline(&ci);
        vkDestroyShaderModule(vk.device, module, NULL);
    }
    makingEnd(before);
    t1 = SDL_GetTicksNS();
    int others = tileAny() && hi && !envFlag("XG_VK_TILE_NATIVE_ONLY");
    const uint32_t* drawTileSpv = vk.tileRoaa ? xgSpv_draw_roaa_frag : draw_tile_fragSpv;
    size_t drawTileSize = vk.tileRoaa ? sizeof(xgSpv_draw_roaa_frag) : sizeof(draw_tile_fragSpv);
    const uint32_t* drawWideTileSpv = vk.tileRoaa ? xgSpv_draw_wide_roaa_frag : draw_wide_tile_fragSpv;
    size_t drawWideTileSize = vk.tileRoaa ? sizeof(xgSpv_draw_wide_roaa_frag) : sizeof(draw_wide_tile_fragSpv);
    const uint32_t* hiTileSpv = vk.tileRoaa ? xgSpv_hires_roaa_frag : hires_tile_fragSpv;
    size_t hiTileSize = vk.tileRoaa ? sizeof(xgSpv_hires_roaa_frag) : sizeof(hires_tile_fragSpv);
    const uint32_t* hiWideTileSpv = vk.tileRoaa ? xgSpv_hires_wide_roaa_frag : hires_wide_tile_fragSpv;
    size_t hiWideTileSize = vk.tileRoaa ? sizeof(xgSpv_hires_wide_roaa_frag) : sizeof(hires_wide_tile_fragSpv);
    before = makingBegin(VK_FAIL_TILE, 1);
    making.warming = 1;
    if (tileAny())
        made[n++] = createPipeline(drawVertSpv, sizeof(drawVertSpv), drawTileSpv, drawTileSize, 7,
                                   VK_FORMAT_R16_UINT);
    if (others) {
        made[n++] = createPipeline(drawWideVertSpv, sizeof(drawWideVertSpv), drawWideTileSpv,
                                   drawWideTileSize, 8, VK_FORMAT_R16_UINT);
        made[n++] = createHiPipelineDepth(hiresVertSpv, sizeof(hiresVertSpv), hiTileSpv,
                                          hiTileSize, 5, 0);
        made[n++] = makeHiPipeline(hiresVertSpv, sizeof(hiresVertSpv), hiTileSpv, hiTileSize, 5,
                                   0, HI_UNIT_SCALE, VK_SAMPLE_COUNT_1_BIT, VK_FALSE);
        made[n++] = createHiPipelineDepth(hiresWideVertSpv, sizeof(hiresWideVertSpv), hiWideTileSpv,
                                          hiWideTileSize, 5, 0);
        made[n++] = makeHiPipeline(hiresWideVertSpv, sizeof(hiresWideVertSpv), hiWideTileSpv,
                                   hiWideTileSize, 5, 0, HI_UNIT_SCALE, VK_SAMPLE_COUNT_1_BIT, VK_FALSE);
    }
    makingEnd(before);
    t2 = SDL_GetTicksNS();
    if (hi && (!others || vk.tileMaxScale) && !directPassesOff()) { /* hiDirectMake's draws, in its order (directRefused) */
        int first = n;
        before = makingBegin(VK_FAIL_ORDERED, 1);
        making.warming = 1;
        made[n++] = createHiPipelineDepth(hiresVertSpv, sizeof(hiresVertSpv), hiresDirectFragSpv,
                                          sizeof(hiresDirectFragSpv), 5, 0);
        made[n++] = createHiPipelineDepth(hiresWideVertSpv, sizeof(hiresWideVertSpv), hiresWideDirectFragSpv,
                                          sizeof(hiresWideDirectFragSpv), 5, 0);
        made[n++] = createHiPipelineDepth(hiresDepthVertSpv, sizeof(hiresDepthVertSpv), xgSpv_hires_direct_depth_frag,
                                          sizeof(xgSpv_hires_direct_depth_frag), 6, 1);
        made[n++] = createHiPipelineDepth(hiresWideDepthVertSpv, sizeof(hiresWideDepthVertSpv),
                                          xgSpv_hires_wide_direct_depth_frag, sizeof(xgSpv_hires_wide_direct_depth_frag), 6, 1);
        made[n++] = createHiPipelineDepth(xgSpv_hires_smooth_vert, sizeof(xgSpv_hires_smooth_vert),
                                          xgSpv_hires_direct_smooth_frag, sizeof(xgSpv_hires_direct_smooth_frag), 5, 0);
        made[n++] = createHiPipelineDepth(xgSpv_hires_wide_smooth_vert, sizeof(xgSpv_hires_wide_smooth_vert),
                                          xgSpv_hires_wide_direct_smooth_frag, sizeof(xgSpv_hires_wide_direct_smooth_frag), 5, 0);
        made[n++] = createHiPipelineDepth(xgSpv_hires_depth_smooth_vert, sizeof(xgSpv_hires_depth_smooth_vert),
                                          xgSpv_hires_direct_depth_smooth_frag, sizeof(xgSpv_hires_direct_depth_smooth_frag), 6, 1);
        made[n++] = createHiPipelineDepth(xgSpv_hires_wide_depth_smooth_vert, sizeof(xgSpv_hires_wide_depth_smooth_vert),
                                          xgSpv_hires_wide_direct_depth_smooth_frag,
                                          sizeof(xgSpv_hires_wide_direct_depth_smooth_frag), 6, 1);
        makingEnd(before);
        directRefused = 0;
        for (int i = 0; i < 8; i++)
            if (made[first + i] == VK_NULL_HANDLE) directRefused |= 1u << i;
        directWarmed = 1;
    }
    /* Warm the copies only if the plain and wide draws needed for direct passes succeeded. */
    t3 = SDL_GetTicksNS();
    if (directWarmed && !(directRefused & 3u) && hiDirectLayout()) {
        static const struct { const uint32_t* code; size_t bytes; } copies[4] = {
            {directCompSpv, sizeof(directCompSpv)},
            {xgSpv_direct_depth_comp, sizeof(xgSpv_direct_depth_comp)},
            {xgSpv_direct_smooth_comp, sizeof(xgSpv_direct_smooth_comp)},
            {xgSpv_direct_depth_smooth_comp, sizeof(xgSpv_direct_depth_smooth_comp)}};
        for (int i = 0; i < 4; i++) {
            VkShaderModule copy = shaderModuleFor(copies[i].code, copies[i].bytes, 1);
            if (copy == VK_NULL_HANDLE) continue;
            VkComputePipelineCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
            ci.stage = (VkPipelineShaderStageCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                                         .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = copy, .pName = "main"};
            ci.layout = vk.direct.copyLayout;
            VkPipeline p = VK_NULL_HANDLE;
            if (vkCreateComputePipelines(vk.device, pipelineCacheUse(), 1, &ci, NULL, &p) == VK_SUCCESS) made[n++] = p;
            vkDestroyShaderModule(vk.device, copy, NULL);
        }
    }
    t4 = SDL_GetTicksNS();
    int kept = 0;
    for (int i = 0; i < n; i++)
        if (made[i] != VK_NULL_HANDLE) {
            vkDestroyPipeline(vk.device, made[i], NULL);
            kept++;
        }
    gpuLog("vulkan: the ordered fallback's %d of %d pipelines compiled beside the start in %.0f ms (ordered %.0f, tile %.0f, "
           "direct draws %.0f, direct copies back %.0f)", kept, n, (double)(t4 - t0) / 1e6, (double)(t1 - t0) / 1e6,
           (double)(t2 - t1) / 1e6, (double)(t3 - t2) / 1e6, (double)(t4 - t3) / 1e6);
    if (vk.direct.copyLayout && !closingDevice()) hiDirectVariants(1);
}

static int SDLCALL backgroundBuild(void* unused) {
    (void)unused;
    /* On the Windows Radeon the first hi-res picture can wait seconds for
     * compilation. The coarse shaders need none of the plain pipelines. */
    int parallel = envFlag("XG_VK_BACKGROUND_BUILD");
#ifdef _WIN32
    parallel |= deviceIdentity(vk.physical).driverID == VK_DRIVER_ID_AMD_PROPRIETARY;
#endif
    parallel = parallel && !pipelineCacheTaken() && SDL_GetNumLogicalCPUCores() >= 4;
    createHiPipelines(parallel);
    SDL_LockMutex(bg.lock);
    bg.hiDone = 1;
    SDL_BroadcastCondition(bg.changed);
    SDL_UnlockMutex(bg.lock);
    SDL_SetAtomicInt(&bg.hiKnown, 1);
    double hi = (double)(SDL_GetTicksNS() - bg.start) / 1e9;
    if (bg.orderedPending && !closingDevice()) orderedWarm(); /* read alone until joined */
    if (closingDevice()) {
        gpuLog("vulkan: stopped background pipeline preparation at shutdown");
        return 0;
    }
    SDL_SetAtomicInt(&bg.warmDone, 1);
    gpuLog("vulkan: compiled beside the start: the hi-res pipelines in %.1f s", hi);
    if (bg.orderedPending)
        gpuLog("vulkan: compiled beside the start: the ordered fallback's in %.1f s more",
               (double)(SDL_GetTicksNS() - bg.start) / 1e9 - hi);
    return 0;
}

static int orderingWantsFallback(int mode) {
    if (mode == GPU_ORDERING_SPLIT) return 0;
    if (mode == GPU_ORDERING_AUTO && vk.splitDefault) return 0;
    return 1;
}

/* Instead of createHiPipelines at the start: its build and the ordered fallback's on their thread, or (the header
 * above) both at once. */
static void backgroundStart(int headless) {
    if (envFlagOr("XG_VK_BACKGROUND_BUILD", !headless) && !vk.interlock && vk.safeLevel == 0) {
        bg.lock = SDL_CreateMutex();
        bg.changed = bg.lock != NULL ? SDL_CreateCondition() : NULL;
        if (bg.changed != NULL) {
            bg.orderedMode = gpuOrderingMode();
            bg.orderedPending = orderingWantsFallback(bg.orderedMode);
            bg.start = SDL_GetTicksNS();
            bg.thread = SDL_CreateThread(backgroundBuild, "xg-pipelines", NULL);
            if (bg.thread != NULL) return;
            bg.orderedPending = 0;
            SDL_DestroyCondition(bg.changed);
        }
        if (bg.lock != NULL) SDL_DestroyMutex(bg.lock);
        bg.lock = NULL;
        bg.changed = NULL;
    }
    createHiPipelines(SDL_GetNumLogicalCPUCores() >= 4 && !vk.failTest);
}

static void backgroundJoin(void) {
    if (bg.thread == NULL) return;
    SDL_WaitThread(bg.thread, NULL);
    bg.thread = NULL;
}

/* Whether the hi-res copy has its pipelines (createHiPipelines), waiting for their build while it runs (any
 * thread; the game's shows the Preparing screen after a moment). */
int gvkHiReady(void) {
    if (bg.lock == NULL || SDL_GetAtomicInt(&bg.hiKnown)) return !vk.hiUnavailable;
    uint64_t from = SDL_GetTicksNS();
    int shown = 0;
    SDL_LockMutex(bg.lock);
    while (!bg.hiDone) {
        if (!shown && SDL_GetTicksNS() - from > 300000000u) {
            SDL_UnlockMutex(bg.lock);
            preparingShow(1); /* (the app's own Java: outside the lock) */
            shown = 1;
            SDL_LockMutex(bg.lock);
            continue;
        }
        SDL_WaitConditionTimeout(bg.changed, bg.lock, 100);
    }
    SDL_UnlockMutex(bg.lock);
    SDL_SetAtomicInt(&bg.hiKnown, 1);
    double waited = (double)(SDL_GetTicksNS() - from) / 1e9;
    if (waited >= 0.05) gpuLog("vulkan: waited %.1f s for the hi-res pipelines", waited);
    return !vk.hiUnavailable;
}

static void orderingSet(int mode);

/* Each vblank's present (the game thread): the Preparing screen gone once a picture is up; the ordered fallback
 * set once its pipelines are warm, as gpuSetOrderingMode sets a new mode. */
void backgroundTick(void) {
    if (bg.preparing && vk.framesShown != bg.preparingAt) preparingShow(0);
    if (!bg.orderedPending || !SDL_GetAtomicInt(&bg.warmDone)) return;
    backgroundJoin();
    bg.orderedPending = 0;
    int raster = hiresSceneScaleNow(), samples = hiresSceneMsaaNow();
    uint64_t from = SDL_GetTicksNS();
    orderingSet(bg.orderedMode);
    gpuLog("vulkan: the ordered fallback set %.1f s after the start (%.0f ms of the game thread)",
           (double)(SDL_GetTicksNS() - bg.start) / 1e9, (double)(SDL_GetTicksNS() - from) / 1e6);
    if (raster != hiresSceneScaleNow() || samples != hiresSceneMsaaNow()) {
        interpolationReset();
        hiresGpuTimePause();
    }
}

static int orderedMake(void) {
    if(vk.orderedState)return vk.orderedState>0;
    vk.orderedState=-1;
    uint64_t t0=SDL_GetTicksNS(),t1=t0,t2=t0,t3=t0,t4=t0,t5=t0; /* its stages' times, in its ready line (xg-kdpyg) */
    uint32_t n=0;vkGetPhysicalDeviceQueueFamilyProperties(vk.physical,&n,NULL);
    VkQueueFamilyProperties* props=calloc(n,sizeof(*props));
    if(!props)return 0;
    vkGetPhysicalDeviceQueueFamilyProperties(vk.physical,&n,props);
    int compute=vk.queueFamily<n&&(props[vk.queueFamily].queueFlags&VK_QUEUE_COMPUTE_BIT)!=0;
    free(props);
    if(!compute||envTestFlag("XG_ORDERED_TEST_FAIL"))return 0; /* (orderedgputest: no fallback) */
    if(vk.safeLevel>=2)return 0; /* the safest start: the exact split batches */
    vk.orderedCapacity=ORDERED_CAPACITY;
    /* Small bounded arenas exercise horizontal and vertical partitioning in
     * tests (orderedgputest). Production uses 24 MiB, or 48 MiB on >=2 GiB heaps
     * so 4x 16:9 passes do not split across bands. */
    long cap=envTestInt("XG_ORDERED_TEST_CAPACITY",0);
    if(cap>=ORDERED_TRIANGLES&&cap<=(long)ORDERED_CAPACITY)vk.orderedCapacity=(uint32_t)cap;
    else if (!cap) {
        VkDeviceSize localHeap = 0;
        for (uint32_t i = 0; i < vk.memProps.memoryHeapCount; i++) {
            if ((vk.memProps.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) &&
                vk.memProps.memoryHeaps[i].size > localHeap)
                localHeap = vk.memProps.memoryHeaps[i].size;
        }
        uint32_t bigCap = ORDERED_CAPACITY * 2u;
        VkDeviceSize bigBytes = (VkDeviceSize)bigCap * 16 + 32 + 16 * ORDERED_TRIANGLES;
        if (localHeap >= (2ull << 30) && bigBytes <= vk.limits.maxStorageBufferRange &&
            deviceHeapPercent(bigBytes + (VkDeviceSize)bigCap * 8) < 70)
            vk.orderedCapacity = bigCap;
    }
    VkDeviceSize bytes=(VkDeviceSize)vk.orderedCapacity*16+32+16*ORDERED_TRIANGLES;
    if(bytes>vk.limits.maxStorageBufferRange)return 0;
    VkBufferUsageFlags usage=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT|VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    if(!deviceBuffer(&vk.orderedNodes,&vk.orderedNodesMemory,bytes,usage)||
       !deviceBuffer(&vk.orderedHeads,&vk.orderedHeadsMemory,(VkDeviceSize)vk.orderedCapacity*4,usage)||
       !deviceBuffer(&vk.orderedDepths,&vk.orderedDepthsMemory,(VkDeviceSize)vk.orderedCapacity*4,usage)) {
        if (vk.orderedCapacity > ORDERED_CAPACITY) {
            if(vk.orderedNodes)vkDestroyBuffer(vk.device,vk.orderedNodes,NULL);
            if(vk.orderedHeads)vkDestroyBuffer(vk.device,vk.orderedHeads,NULL);
            if(vk.orderedDepths)vkDestroyBuffer(vk.device,vk.orderedDepths,NULL);
            if(vk.orderedNodesMemory)vkFreeMemory(vk.device,vk.orderedNodesMemory,NULL);
            if(vk.orderedHeadsMemory)vkFreeMemory(vk.device,vk.orderedHeadsMemory,NULL);
            if(vk.orderedDepthsMemory)vkFreeMemory(vk.device,vk.orderedDepthsMemory,NULL);
            vk.orderedNodes=vk.orderedHeads=vk.orderedDepths=VK_NULL_HANDLE;
            vk.orderedNodesMemory=vk.orderedHeadsMemory=vk.orderedDepthsMemory=VK_NULL_HANDLE;
            vk.orderedCapacity = ORDERED_CAPACITY;
            bytes = (VkDeviceSize)vk.orderedCapacity*16+32+16*ORDERED_TRIANGLES;
            if(!deviceBuffer(&vk.orderedNodes,&vk.orderedNodesMemory,bytes,usage)||
               !deviceBuffer(&vk.orderedHeads,&vk.orderedHeadsMemory,(VkDeviceSize)vk.orderedCapacity*4,usage)||
               !deviceBuffer(&vk.orderedDepths,&vk.orderedDepthsMemory,(VkDeviceSize)vk.orderedCapacity*4,usage))goto fail;
        } else goto fail;
    }
    VkDescriptorPoolSize size={VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,3};
    VkDescriptorPoolCreateInfo pi={.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pi.maxSets=1;pi.poolSizeCount=1;pi.pPoolSizes=&size;
    if(vkCreateDescriptorPool(vk.device,&pi,NULL,&vk.orderedPool)!=VK_SUCCESS)goto fail;
    VkDescriptorSetAllocateInfo ai={.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool=vk.orderedPool;ai.descriptorSetCount=1;ai.pSetLayouts=&vk.orderedLayout;
    if(vkAllocateDescriptorSets(vk.device,&ai,&vk.orderedSet)!=VK_SUCCESS)goto fail;
    VkDescriptorBufferInfo bi[3]={{vk.orderedNodes,0,bytes},{vk.orderedHeads,0,(VkDeviceSize)vk.orderedCapacity*4},
                                  {vk.orderedDepths,0,(VkDeviceSize)vk.orderedCapacity*4}};
    VkWriteDescriptorSet writes[3]={{.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET},{.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET},
                                    {.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}};
    for(int i=0;i<3;i++){writes[i].dstSet=vk.orderedSet;writes[i].dstBinding=(uint32_t)i;writes[i].descriptorCount=1;writes[i].descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;writes[i].pBufferInfo=&bi[i];}
    vkUpdateDescriptorSets(vk.device,3,writes,0,NULL);
    /* Ordered MSAA's shaders only need the layouts. Compile them alongside
     * these ordinary pipelines, after the ordered arena has been made. Without
     * the hi-res copy (hiUnavailable) its pipelines are left out. */
    int hi=gvkHiReady();
    t1=SDL_GetTicksNS();
    if(hi)hiMsaaPrepare(1, 0);
    t2=SDL_GetTicksNS();
    Making before=makingBegin(VK_FAIL_ORDERED,1);
    vk.orderedDraw=createPipeline(draw_ordered_vertSpv,sizeof(draw_ordered_vertSpv),draw_ordered_fragSpv,sizeof(draw_ordered_fragSpv),3,VK_FORMAT_UNDEFINED);
    vk.orderedWide=createPipeline(draw_wide_ordered_vertSpv,sizeof(draw_wide_ordered_vertSpv),draw_wide_ordered_fragSpv,sizeof(draw_wide_ordered_fragSpv),4,VK_FORMAT_UNDEFINED);
    if(hi) {
        vk.orderedHi=createHiPipeline(hires_ordered_vertSpv,sizeof(hires_ordered_vertSpv),hires_ordered_fragSpv,sizeof(hires_ordered_fragSpv),3);
        vk.orderedHiWide=createHiPipeline(hires_wide_ordered_vertSpv,sizeof(hires_wide_ordered_vertSpv),hires_wide_ordered_fragSpv,sizeof(hires_wide_ordered_fragSpv),4);
    }
    VkShaderModule module=shaderModuleFor(ordered_compSpv,sizeof(ordered_compSpv),1);
    VkComputePipelineCreateInfo ci={.sType=VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    ci.stage=(VkPipelineShaderStageCreateInfo){.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,.stage=VK_SHADER_STAGE_COMPUTE_BIT,.module=module,.pName="main"};
    ci.layout=vk.orderedResolveLayout;
    if(module)vk.orderedResolve=computePipeline(&ci);
    if(module)vkDestroyShaderModule(vk.device,module,NULL);
    VkResult refused=makingRefused();
    makingEnd(before);
    if(!vk.orderedDraw||!vk.orderedWide||(hi&&(!vk.orderedHi||!vk.orderedHiWide))||!vk.orderedResolve) {
        gpuLog("vulkan: an ordered fallback pipeline failed (VkResult %d): the ordered fallback off (exact split batches)",(int)refused);
        goto fail;
    }
    if(hi)orderedCoarseMake(0);
    if(hi) {
        Making optBefore = makingBegin(VK_FAIL_ORDERED, 1);
        vk.orderedHiNative[0][0] = createHiPipelineNative(hires_ordered_vertSpv, sizeof(hires_ordered_vertSpv),
                                                          hires_ordered_fragSpv, sizeof(hires_ordered_fragSpv), 3, 0);
        vk.orderedHiNative[0][1] = createHiPipelineNative(hires_wide_ordered_vertSpv, sizeof(hires_wide_ordered_vertSpv),
                                                          hires_wide_ordered_fragSpv, sizeof(hires_wide_ordered_fragSpv), 4, 0);
        makingEnd(optBefore);
    }
    t3=SDL_GetTicksNS();
    /* A single pass per batch for each target where the device reads tile
     * memory. Without it (or a target's pipeline) the lists.
     * XG_VK_TILE_NATIVE_ONLY=1 keeps the wide target and the hi-res copies on
     * the lists (the native picture's passes alone, for comparisons). A
     * driver that refuses one of them: no tile image passes at all (tileRefuse). */
    int others=tileAny()&&hi&&!envFlag("XG_VK_TILE_NATIVE_ONLY");
    const uint32_t* drawTileSpv = vk.tileRoaa ? xgSpv_draw_roaa_frag : draw_tile_fragSpv;
    size_t drawTileSize = vk.tileRoaa ? sizeof(xgSpv_draw_roaa_frag) : sizeof(draw_tile_fragSpv);
    const uint32_t* drawWideTileSpv = vk.tileRoaa ? xgSpv_draw_wide_roaa_frag : draw_wide_tile_fragSpv;
    size_t drawWideTileSize = vk.tileRoaa ? sizeof(xgSpv_draw_wide_roaa_frag) : sizeof(draw_wide_tile_fragSpv);
    const uint32_t* hiTileSpv = vk.tileRoaa ? xgSpv_hires_roaa_frag : hires_tile_fragSpv;
    size_t hiTileSize = vk.tileRoaa ? sizeof(xgSpv_hires_roaa_frag) : sizeof(hires_tile_fragSpv);
    const uint32_t* hiWideTileSpv = vk.tileRoaa ? xgSpv_hires_wide_roaa_frag : hires_wide_tile_fragSpv;
    size_t hiWideTileSize = vk.tileRoaa ? sizeof(xgSpv_hires_wide_roaa_frag) : sizeof(hires_wide_tile_fragSpv);
    before=makingBegin(VK_FAIL_TILE,1);
    if(tileAny()&&!vk.tileDraw)
        vk.tileDraw=createPipeline(drawVertSpv,sizeof(drawVertSpv),drawTileSpv,drawTileSize,7,VK_FORMAT_R16_UINT);
    if(others&&!vk.tileWideDraw)
        vk.tileWideDraw=createPipeline(drawWideVertSpv,sizeof(drawWideVertSpv),drawWideTileSpv,drawWideTileSize,8,VK_FORMAT_R16_UINT);
    if(others&&!vk.tileHiDraw)
        vk.tileHiDraw=createHiPipeline(hiresVertSpv,sizeof(hiresVertSpv),hiTileSpv,hiTileSize,5);
    if (vk.tileHiDraw && !vk.tileUnit[0][0])
        vk.tileUnit[0][0] = makeHiPipeline(hiresVertSpv, sizeof(hiresVertSpv),
            hiTileSpv, hiTileSize, 5, 0, HI_UNIT_SCALE, VK_SAMPLE_COUNT_1_BIT, VK_FALSE);
    if(others&&!vk.tileHiWideDraw)
        vk.tileHiWideDraw=createHiPipeline(hiresWideVertSpv,sizeof(hiresWideVertSpv),hiWideTileSpv,hiWideTileSize,5);
    if (vk.tileHiWideDraw && !vk.tileUnit[0][1])
        vk.tileUnit[0][1] = makeHiPipeline(hiresWideVertSpv, sizeof(hiresWideVertSpv),
            hiWideTileSpv, hiWideTileSize, 5, 0, HI_UNIT_SCALE, VK_SAMPLE_COUNT_1_BIT, VK_FALSE);
    refused=makingRefused();
    makingEnd(before);
    if(refused!=VK_SUCCESS)tileRefuse(refused);
    if(vk.tileHiDraw && vk.tileHiWideDraw) {
        Making optBefore = makingBegin(VK_FAIL_TILE, 1);
        vk.tileHiNative[0][0] = createHiPipelineNative(hiresVertSpv, sizeof(hiresVertSpv),
                                                       hiTileSpv, hiTileSize, 5, 0);
        vk.tileHiNative[0][1] = createHiPipelineNative(hiresWideVertSpv, sizeof(hiresWideVertSpv),
                                                       hiWideTileSpv, hiWideTileSize, 5, 0);
        if (vk.tileUnit[0][0])
            vk.tileUnitNative[0][0] = makeHiPipeline(hiresVertSpv, sizeof(hiresVertSpv),
                hiTileSpv, hiTileSize, 5, 0, HI_UNIT_NATIVE, VK_SAMPLE_COUNT_1_BIT, VK_FALSE);
        if (vk.tileUnit[0][1])
            vk.tileUnitNative[0][1] = makeHiPipeline(hiresWideVertSpv, sizeof(hiresWideVertSpv),
                hiWideTileSpv, hiWideTileSize, 5, 0, HI_UNIT_NATIVE, VK_SAMPLE_COUNT_1_BIT, VK_FALSE);
        makingEnd(optBefore);
    }
    t4=SDL_GetTicksNS();
    /* The copies' opaque faces and fills beside the lists, where no tile pass draws them. */
    if(hi&&(!vk.tileHiDraw||!vk.tileHiWideDraw||vk.tileMaxScale))hiDirectMake();
    t5=SDL_GetTicksNS();
    VkCommandBuffer commands=recording();
    fullBarrier(commands);
    vkCmdFillBuffer(commands,vk.orderedNodes,4,4,0);
    vkCmdFillBuffer(commands,vk.orderedHeads,0,(VkDeviceSize)vk.orderedCapacity*4,UINT32_MAX);
    fullBarrier(commands);
    vk.orderedState=1;
    gpuLog("vulkan: exact ordered fallback ready (%u operations, %.1f MiB)%s; made in %.0f ms (arena %.0f, MSAA %.0f, "
           "pipelines %.0f, tile %.0f, direct %.0f)",vk.orderedCapacity,(double)(bytes+vk.orderedCapacity*8)/(1<<20),
           !vk.tileDraw?"":vk.tileWideDraw&&vk.tileHiDraw&&vk.tileHiWideDraw?"; every target's draws in one tile image pass per batch":
           "; native draws in one tile image pass per batch",(double)(SDL_GetTicksNS()-t0)/1e6,(double)(t1-t0)/1e6,
           (double)(t2-t1)/1e6,(double)(t3-t2)/1e6,(double)(t4-t3)/1e6,(double)(t5-t4)/1e6);
    return 1;
fail:
    orderedDestroy();return 0;
}
/* A registered scene's batches in GPU ordering mode: the lists' depth
 * variants and the resolve that stores it, at the first scene in this mode
 * (the scene's own pipelines first: sceneMake). */
int orderedDepthMake(void) {
    if(vk.orderedDepthState)return vk.orderedDepthState>0;
    vk.orderedDepthState=-1;
    if(vk.orderedState<=0||vk.scene.state<=0||vk.storageLimit4)return 0;
    Making before=makingBegin(VK_FAIL_ORDERED,1);
    hiPipelineDepth=1;
    vk.orderedHiDepth=createHiPipeline(hiresOrderedDepthVertSpv,sizeof(hiresOrderedDepthVertSpv),hiresOrderedDepthFragSpv,sizeof(hiresOrderedDepthFragSpv),3);
    vk.orderedHiWideDepth=createHiPipeline(hiresWideOrderedDepthVertSpv,sizeof(hiresWideOrderedDepthVertSpv),hiresWideOrderedDepthFragSpv,sizeof(hiresWideOrderedDepthFragSpv),4);
    hiPipelineDepth=0;
    VkShaderModule module=shaderModuleFor(orderedDepthCompSpv,sizeof(orderedDepthCompSpv),1);
    VkComputePipelineCreateInfo ci={.sType=VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    ci.stage=(VkPipelineShaderStageCreateInfo){.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,.stage=VK_SHADER_STAGE_COMPUTE_BIT,.module=module,.pName="main"};
    ci.layout=vk.orderedResolveDepthLayout;
    if(module)vk.orderedResolveDepth=computePipeline(&ci);
    if(module)vkDestroyShaderModule(vk.device,module,NULL);
    VkResult refused=makingRefused();
    makingEnd(before);
    /* The tile passes' own (tileHiDepthPass), where the copies take tile
     * passes; without them a scene's batches keep the lists. */
    const uint32_t* hiTileDepthSpv = vk.tileRoaa ? xgSpv_hires_roaa_depth_frag : hires_tile_depth_fragSpv;
    size_t hiTileDepthSize = vk.tileRoaa ? sizeof(xgSpv_hires_roaa_depth_frag) : sizeof(hires_tile_depth_fragSpv);
    const uint32_t* hiWideTileDepthSpv = vk.tileRoaa ? xgSpv_hires_wide_roaa_depth_frag : hires_wide_tile_depth_fragSpv;
    size_t hiWideTileDepthSize = vk.tileRoaa ? sizeof(xgSpv_hires_wide_roaa_depth_frag) : sizeof(hires_wide_tile_depth_fragSpv);
    if(vk.tileHiDraw&&vk.tileHiWideDraw) {
        before=makingBegin(VK_FAIL_TILE,1);
        hiPipelineDepth=1;
        vk.tileHiDepthDraw=createHiPipeline(hiresDepthVertSpv,sizeof(hiresDepthVertSpv),hiTileDepthSpv,hiTileDepthSize,6);
        if (vk.tileHiDepthDraw && !vk.tileUnit[1][0])
            vk.tileUnit[1][0] = makeHiPipeline(hiresDepthVertSpv, sizeof(hiresDepthVertSpv),
                hiTileDepthSpv, hiTileDepthSize, 6, 1, HI_UNIT_SCALE, VK_SAMPLE_COUNT_1_BIT, VK_FALSE);
        vk.tileHiWideDepthDraw=createHiPipeline(hiresWideDepthVertSpv,sizeof(hiresWideDepthVertSpv),hiWideTileDepthSpv,hiWideTileDepthSize,6);
        if (vk.tileHiWideDepthDraw && !vk.tileUnit[1][1])
            vk.tileUnit[1][1] = makeHiPipeline(hiresWideDepthVertSpv, sizeof(hiresWideDepthVertSpv),
                hiWideTileDepthSpv, hiWideTileDepthSize, 6, 1, HI_UNIT_SCALE, VK_SAMPLE_COUNT_1_BIT, VK_FALSE);
        hiPipelineDepth=0;
        VkResult tileRefused=makingRefused();
        makingEnd(before);
        if(tileRefused!=VK_SUCCESS)
            gpuLog("vulkan: a tile image depth pipeline failed (VkResult %d): a scene's batches take the lists",(int)tileRefused);
        if(!vk.tileHiDepthDraw||!vk.tileHiWideDepthDraw) {
            if(vk.tileHiDepthDraw){hiPipelineForget(vk.tileHiDepthDraw);vkDestroyPipeline(vk.device,vk.tileHiDepthDraw,NULL);}
            if(vk.tileHiWideDepthDraw){hiPipelineForget(vk.tileHiWideDepthDraw);vkDestroyPipeline(vk.device,vk.tileHiWideDepthDraw,NULL);}
            vk.tileHiDepthDraw=vk.tileHiWideDepthDraw=VK_NULL_HANDLE;
        }
    }
    if(!vk.orderedHiDepth||!vk.orderedHiWideDepth||!vk.orderedResolveDepth) {
        VkPipeline* made[]={&vk.orderedHiDepth,&vk.orderedHiWideDepth,&vk.orderedResolveDepth,
                            &vk.tileHiDepthDraw,&vk.tileHiWideDepthDraw,&vk.tileUnit[1][0],&vk.tileUnit[1][1]};
        for(size_t i=0;i<sizeof(made)/sizeof(*made);i++){if(*made[i]){hiPipelineForget(*made[i]);vkDestroyPipeline(vk.device,*made[i],NULL);}*made[i]=VK_NULL_HANDLE;}
        if(refused!=VK_SUCCESS)gpuLog("scene: no depth in GPU ordering mode on this device (VkResult %d)",(int)refused);
        else gpuLog("scene: no depth in GPU ordering mode on this device");
        return 0;
    }
    orderedCoarseMake(1);
    {
        Making optBefore = makingBegin(VK_FAIL_ORDERED, 1);
        vk.orderedHiNative[1][0] = createHiPipelineNative(hiresOrderedDepthVertSpv, sizeof(hiresOrderedDepthVertSpv),
                                                          hiresOrderedDepthFragSpv, sizeof(hiresOrderedDepthFragSpv), 3, 1);
        vk.orderedHiNative[1][1] = createHiPipelineNative(hiresWideOrderedDepthVertSpv, sizeof(hiresWideOrderedDepthVertSpv),
                                                          hiresWideOrderedDepthFragSpv, sizeof(hiresWideOrderedDepthFragSpv), 4, 1);
        makingEnd(optBefore);
        if (vk.tileHiDepthDraw && vk.tileHiWideDepthDraw) {
            optBefore = makingBegin(VK_FAIL_TILE, 1);
            vk.tileHiNative[1][0] = createHiPipelineNative(hiresDepthVertSpv, sizeof(hiresDepthVertSpv),
                                                           hiTileDepthSpv, hiTileDepthSize, 6, 1);
            vk.tileHiNative[1][1] = createHiPipelineNative(hiresWideDepthVertSpv, sizeof(hiresWideDepthVertSpv),
                                                           hiWideTileDepthSpv, hiWideTileDepthSize, 6, 1);
            if (vk.tileUnit[1][0])
                vk.tileUnitNative[1][0] = makeHiPipeline(hiresDepthVertSpv, sizeof(hiresDepthVertSpv),
                    hiTileDepthSpv, hiTileDepthSize, 6, 1, HI_UNIT_NATIVE, VK_SAMPLE_COUNT_1_BIT, VK_FALSE);
            if (vk.tileUnit[1][1])
                vk.tileUnitNative[1][1] = makeHiPipeline(hiresWideDepthVertSpv, sizeof(hiresWideDepthVertSpv),
                    hiWideTileDepthSpv, hiWideTileDepthSize, 6, 1, HI_UNIT_NATIVE, VK_SAMPLE_COUNT_1_BIT, VK_FALSE);
            makingEnd(optBefore);
        }
    }
    vk.orderedDepthState=1;
    gpuLog("scene: depth in GPU ordering mode ready%s",vk.tileHiDepthDraw?" (tile image passes)":"");
    return 1;
}

void gvkSetOrderingMode(int mode) {
    if (!vk.device || vk.interlock) return;
    if (bg.orderedPending) { /* the start's own, still warming beside it: this one takes its place */
        backgroundJoin();
        bg.orderedPending = 0;
    }
    orderingSet(mode);
}

static void orderingSet(int mode) {
    int on = orderingWantsFallback(mode);
    if (on == vk.orderedEnabled) return;
    endBatch();
    if (on && vk.orderedState == 0) {
        deviceIdle(DEVICE_IDLE_FLUSH);
        orderedMake();
    }
    vk.orderedEnabled = on && vk.orderedState > 0;
    /* The scene's pipelines are made at the start when an effect is on (gvkInit):
     * this mode's depth ones with them, not at the first field scene (1.2 s of
     * the game thread on the Pixel's PowerVR, xg-mrj.3.27). */
    if (vk.orderedEnabled && vk.scene.state > 0) orderedDepthMake();
    if (on && !vk.orderedEnabled)
        gpuWarnOnce("ordered-fallback", "vulkan: ordered fallback unavailable; using exact split batches");
}
uint32_t gvkOrderedOverflow(void) {
    if(vk.orderedState<=0)return 0;
    endBatch();
    HostBuffer read={0};createHostBuffer(&read,4,VK_BUFFER_USAGE_TRANSFER_DST_BIT,1);
    FrameCtx* f=frame();VkCommandBuffer cmd=recording();fullBarrier(cmd);
    VkBufferCopy copy={4,0,4};vkCmdCopyBuffer(cmd,vk.orderedNodes,read.buffer,1,&copy);
    hostReadBarrier(cmd);submitFrame(NULL,NULL);waitFrame(f);
    uint32_t result;memcpy(&result,read.map,4);destroyHostBuffer(&read);return result;
}
int gvkOrderedWrites(void) {return vk.interlock||vk.orderedEnabled;}
uint64_t gvkDirectPasses(void) { return vk.direct.passes; }
/* The device smooths the scene's edges in its direct passes where it is asked for scene MSAA
 * (hires.c hiresSceneEdgesNow): it orders pixels through the lists, where multisampling costs
 * about twice what those passes do, and has every build for it. */
int gvkSceneEdges(void) { return vk.orderedEnabled && vk.direct.state > 0 && vk.direct.smooth; }
int gvkAnisotropySupported(void) { return !vk.noAnisotropy; }
int gpuPresentFormat(void) { return (int)vk.presentFormat; }
int gpuHdrRequested(void) { return settingsBool("hdr_output", 0); }
void gpuSetHdrRequested(int on) {
    settingsDescribe("hdr_output", "Use HDR display output where supported (default off)");
    settingsSetInt("hdr_output", on != 0);
    settingsSave();
    gpuHdrDisplayChanged();
}
int gpuHdrAvailable(void) { return vk.hdrFormatAvailable && vk.hdrDisplayReady && !vk.hdrRejected; }
int gpuHdrActive(void) { return vk.swapchain && vk.hdrActive; }
void gpuHdrDisplayChanged(void) { vk.hdrPropertiesDirty = 1; }
int gpuHdrPaperWhite(void) {
    int nits = settingsInt("hdr_paper_white", GPU_HDR_PAPER_WHITE_DEFAULT);
    return SDL_clamp(nits, GPU_HDR_PAPER_WHITE_MIN, GPU_HDR_PAPER_WHITE_MAX);
}
void gpuSetHdrPaperWhite(int nits) {
    settingsDescribe("hdr_paper_white", "HDR paper white in nits (default 126)");
    settingsSetInt("hdr_paper_white", SDL_clamp(nits, GPU_HDR_PAPER_WHITE_MIN, GPU_HDR_PAPER_WHITE_MAX));
    settingsSave();
    vk.held.valid = 0;
}
int gpuHdrHighlightStrength(void) {
    int percent = settingsInt("hdr_highlights", GPU_HDR_HIGHLIGHT_DEFAULT);
    return SDL_clamp(percent, 0, 100);
}
void gpuSetHdrHighlightStrength(int percent) {
    settingsDescribe("hdr_highlights", "HDR highlight strength in percent (default 25)");
    settingsSetInt("hdr_highlights", SDL_clamp(percent, 0, 100));
    settingsSave();
    vk.held.valid = 0;
}
GpuOrderingStatus gpuOrderingStatus(void) {
    if (!vk.device) return GPU_ORDERING_INACTIVE;
    if (vk.interlock) return GPU_ORDERING_INTERLOCK;
    if (vk.orderedEnabled) {
        if (vk.tileDraw && vk.tileWideDraw && vk.tileHiDraw && vk.tileHiWideDraw && !vk.tileMaxScale)
            return GPU_ORDERING_TILE;
        if (vk.tileDraw || vk.tileWideDraw || vk.tileHiDraw || vk.tileHiWideDraw) return GPU_ORDERING_TILE_AND_COMPUTE;
        return GPU_ORDERING_COMPUTE;
    }
    if (vk.orderedState < 0 && orderingWantsFallback(gpuOrderingMode())) return GPU_ORDERING_FALLBACK_UNAVAILABLE;
    return GPU_ORDERING_SPLIT_ACTIVE;
}

static void resClear(void) {
    memset(resBucket, 0, sizeof(resBucket));
    resCount = 0;
    resMipCount = resMipWords = resPackMipWords = 0;
    vk.resTopWords = 0;
}

/* Reserve on demand, up to texture_pack_gpu_mb (default512, bounded by the
 * heap and storage-buffer range). Small packs must not reserve the entire
 * cache at the expense of the active native and replay canvases. */
static int resMake(void) {
    if (vk.resState != 0) {
        return vk.resState > 0;
    }
    vk.resState = -1;
    settingsDescribe("texture_pack_gpu_mb", "texture_pack_gpu_mb: GPU memory for texture pack images, in MB "
                                            "(64 to 4096, default 512; at most a quarter of the GPU's memory)");
    long mb = settingsInt("texture_pack_gpu_mb", 512);
    mb = mb < 64 ? 64 : mb > 4096 ? 4096 : mb;
    VkDeviceSize heap = 0;
    for (uint32_t i = 0; i < vk.memProps.memoryHeapCount; i++) {
        if ((vk.memProps.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) && vk.memProps.memoryHeaps[i].size > heap) {
            heap = vk.memProps.memoryHeaps[i].size;
        }
    }
    if (heap != 0 && (VkDeviceSize)mb << 20 > heap / 4) {
        mb = (long)((heap / 4) >> 20);
    }
    if ((VkDeviceSize)mb << 20 > vk.limits.maxStorageBufferRange) {
        mb = (long)(vk.limits.maxStorageBufferRange >> 20); /* one descriptor sees it all */
    }
    vk.resLimitWords = (uint32_t)(((VkDeviceSize)mb << 20)/4);
    deviceIdle(DEVICE_IDLE_FLUSH);
    /* resGrow's floor from the start: its first growth would come mid-room, a device idle and a
     * full re-upload in one vblank (about 80 ms on the game thread: xg-2fy.2). */
    /* The cache may be allocated during boot, before the configured display
     * copy has been made. Size it from the settings in that case. */
    long initialMb = texturePackBeetleEnabled() ? 256
                   : hiresAnisotropy() && gvkAnisotropySupported() && hiresUpscale() != 1 &&
                     textureUsePack(PC_TEX_3D) && texturePackActive() ? 128 : 64;
    for (mb = mb < initialMb ? mb : initialMb; mb >= 1; mb /= 2) {
        if (deviceBuffer(&vk.resBuf, &vk.resMem, (VkDeviceSize)mb << 20,
                         VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                         VK_BUFFER_USAGE_TRANSFER_SRC_BIT)) {
            vk.resCapWords = (uint32_t)(((VkDeviceSize)mb << 20) / 4);
            vk.resState = 1;
            break;
        }
    }
    for (int i = 0; i < FRAMES; i++) {
        resWriteSet(&vk.frames[i]);
    }
    resClear();
    gpuLog("vulkan: texture pack images on the GPU: %s", vk.resState > 0 ? "ok" : "no memory (copied each frame)");
    if (vk.resState > 0) {
        gpuLog("vulkan: %u MB for texture pack images", (unsigned)((uint64_t)vk.resCapWords * 4 >> 20));
    }
    return vk.resState > 0;
}

/* Growing waits for the GPU to idle and drops what the cache holds (re-uploaded as draws want
 * it), so it grows in few, large steps: at least 64 MB, room for twice what is wanted, by
 * fours. Doubling from 4 MB, the first room of an 8x pack grew three times in one frame (a
 * 145 ms hitch, and the sound's catch-up burst cut;). */
static void resGrow(uint32_t wanted) {
    if (wanted <= vk.resCapWords || vk.resCapWords >= vk.resLimitWords) return;
    uint32_t floorWords = (64u << 20) / 4, capacity = vk.resCapWords;
    if (capacity < floorWords) capacity = floorWords < vk.resLimitWords ? floorWords : vk.resLimitWords;
    uint64_t room = (uint64_t)wanted * 2;
    while (capacity < room && capacity < vk.resLimitWords)
        capacity = capacity > vk.resLimitWords/4 ? vk.resLimitWords : capacity*4;
    deviceIdle(DEVICE_IDLE_FLUSH);
    VkBuffer buffer; VkDeviceMemory memory;
    if (deviceBuffer(&buffer,&memory,(VkDeviceSize)capacity*4,
                     VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT|VK_BUFFER_USAGE_TRANSFER_SRC_BIT)) {
        vkDestroyBuffer(vk.device,vk.resBuf,NULL); vkFreeMemory(vk.device,vk.resMem,NULL);
        vk.resBuf=buffer; vk.resMem=memory; vk.resCapWords=capacity;
        vk.resReturnWords=0;
        for (int i=0;i<FRAMES;i++) resWriteSet(&vk.frames[i]);
        gpuLog("vulkan: texture pack cache grew to %u MB",capacity/262144);
    }
    /* As at the configured ceiling, eviction is only a cache miss. All old
     * references have drained and future draws re-upload their exact data. */
    resClear();
}

/* After draining the device. Keep all indices and offsets valid, even for
 * commands replayed after a pause. An allocation failure changes nothing. */
static int resMove(uint32_t capacity, int system) {
    VkBuffer buffer;
    VkDeviceMemory memory;
    if (capacity < vk.resTopWords ||
        !storageBuffer(&buffer, &memory, (VkDeviceSize)capacity * sizeof(uint32_t),
                       VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                       VK_BUFFER_USAGE_TRANSFER_SRC_BIT, system)) return 0;
    if (vk.resTopWords) {
        VkCommandBuffer cmd = recording();
        fullBarrier(cmd);
        VkBufferCopy region = {.size = (VkDeviceSize)vk.resTopWords * sizeof(uint32_t)};
        vkCmdCopyBuffer(cmd, vk.resBuf, buffer, 1, &region);
        fullBarrier(cmd);
        deviceIdle(DEVICE_IDLE_FLUSH);
    }
    vkDestroyBuffer(vk.device, vk.resBuf, NULL);
    vkFreeMemory(vk.device, vk.resMem, NULL);
    vk.resBuf = buffer;
    vk.resMem = memory;
    vk.resCapWords = capacity;
    for (int i = 0; i < FRAMES; i++) resWriteSet(&vk.frames[i]);
    return 1;
}

/* Lend the unused end of the pack cache to a render target. The device has
 * already drained for the target allocation. */
int gvkCompactPackCache(void) {
    const uint32_t minimum = (16u << 20) / sizeof(uint32_t);
    uint32_t capacity = vk.resCapWords / 2;
    if (!vk.resBuf || vk.resReturnWords || capacity < minimum || vk.resTopWords > capacity / 2) return 0;
    if (!resMove(capacity, 0)) return 0;
    gpuLog("vulkan: released unused pack cache space, keeping %u MiB", capacity / (262144u));
    return 1;
}

#define MIP_PAL_WORDS 131072u /* 512 KiB per frame: 512 256-entry CLUTs */

typedef struct {
    uint32_t srcOffset, dstOffset, palOffset;
    int32_t srcPitch, srcX, srcY, srcW, srcH, flags;
} PackMipConstants;

static int packMipReady(void) {
    if (vk.packMipState != 0) return vk.packMipState > 0;
    vk.packMipState = -1;
    VkDescriptorSetLayoutBinding bindings[2] = {
        {0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
        {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
    };
    VkDescriptorSetLayoutCreateInfo di = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = 2, .pBindings = bindings};
    if (vkCreateDescriptorSetLayout(vk.device, &di, NULL, &vk.packMipSetLayout) != VK_SUCCESS) return 0;
    VkPushConstantRange pc = {VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(PackMipConstants)};
    VkPipelineLayoutCreateInfo li = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 1, .pSetLayouts = &vk.packMipSetLayout,
        .pushConstantRangeCount = 1, .pPushConstantRanges = &pc};
    if (vkCreatePipelineLayout(vk.device, &li, NULL, &vk.packMipLayout) != VK_SUCCESS) return 0;
    VkShaderModule module = shaderModule(packMipCompSpv, sizeof(packMipCompSpv));
    if (module == VK_NULL_HANDLE) return 0;
    VkComputePipelineCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
        .layout = vk.packMipLayout};
    ci.stage = (VkPipelineShaderStageCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
        .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = module, .pName = "main"};
    VkResult res = vkCreateComputePipelines(vk.device, pipelineCacheUse(), 1, &ci, NULL, &vk.packMipPipeline);
    vkDestroyShaderModule(vk.device, module, NULL);
    if (res != VK_SUCCESS) {
        vk.packMipPipeline = VK_NULL_HANDLE;
        return 0;
    }
    VkDescriptorPoolSize poolSize = {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2 * FRAMES};
    VkDescriptorPoolCreateInfo pi = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = FRAMES, .poolSizeCount = 1, .pPoolSizes = &poolSize};
    if (vkCreateDescriptorPool(vk.device, &pi, NULL, &vk.packMipPool) != VK_SUCCESS) return 0;
    VkDescriptorSetLayout layouts[FRAMES];
    for (int i = 0; i < FRAMES; i++) layouts[i] = vk.packMipSetLayout;
    VkDescriptorSet sets[FRAMES];
    VkDescriptorSetAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = vk.packMipPool, .descriptorSetCount = FRAMES, .pSetLayouts = layouts};
    if (vkAllocateDescriptorSets(vk.device, &ai, sets) != VK_SUCCESS) return 0;
    for (int i = 0; i < FRAMES; i++) {
        FrameCtx* f = &vk.frames[i];
        if (!tryHostBufferMemory(&f->mipPal, (VkDeviceSize)MIP_PAL_WORDS * 4,
                                 VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, 0, 0)) {
            return 0;
        }
        f->packMipSet = sets[i];
        VkDescriptorBufferInfo resBi = {vk.resBuf != VK_NULL_HANDLE ? vk.resBuf : vk.resDummy, 0, VK_WHOLE_SIZE};
        VkDescriptorBufferInfo palBi = {f->mipPal.buffer, 0, VK_WHOLE_SIZE};
        VkWriteDescriptorSet writes[2] = {
            {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = f->packMipSet, .dstBinding = 0,
             .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &resBi},
            {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = f->packMipSet, .dstBinding = 1,
             .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &palBi},
        };
        vkUpdateDescriptorSets(vk.device, 2, writes, 0, NULL);
    }
    vk.packMipState = 1;
    return 1;
}

/* The pending uploads of this context, before the draws that read them. */
void resFlush(FrameCtx* f) {
    if (f->resCopyCount == 0 && f->mipJobCount == 0) {
        return;
    }
    if (f->resCopyCount > 0) {
        vkCmdCopyBuffer(f->cmd, f->resStage.buffer, vk.resBuf, (uint32_t)f->resCopyCount, f->resCopies);
    }
    if (f->mipJobCount > 0) {
        if (f->resCopyCount > 0) {
            VkMemoryBarrier2 mb = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
                .srcStageMask = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
                .srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT,
                .dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                .dstAccessMask = VK_ACCESS_2_SHADER_STORAGE_READ_BIT};
            VkDependencyInfo di = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
                .memoryBarrierCount = 1, .pMemoryBarriers = &mb};
            vkCmdPipelineBarrier2(f->cmd, &di);
        }
        vkCmdBindPipeline(f->cmd, VK_PIPELINE_BIND_POINT_COMPUTE, vk.packMipPipeline);
        vkCmdBindDescriptorSets(f->cmd, VK_PIPELINE_BIND_POINT_COMPUTE, vk.packMipLayout,
                                0, 1, &f->packMipSet, 0, NULL);
        int level = 0;
        for (;;) {
            int more = 0;
            for (int j = 0; j < f->mipJobCount; ++j) {
                if (f->mipJobs[j].w <= 1 && f->mipJobs[j].h <= 1) continue;
                int nextW = (f->mipJobs[j].w + 1) / 2;
                int nextH = (f->mipJobs[j].h + 1) / 2;
                PackMipConstants pc = {
                    .srcOffset = f->mipJobs[j].srcOffset,
                    .dstOffset = f->mipJobs[j].dstOffset,
                    .palOffset = f->mipJobs[j].palOffset,
                    .srcPitch = f->mipJobs[j].srcPitch,
                    .srcX = f->mipJobs[j].srcX,
                    .srcY = f->mipJobs[j].srcY,
                    .srcW = f->mipJobs[j].w,
                    .srcH = f->mipJobs[j].h,
                    .flags = level == 0 ? (1 | (f->mipJobs[j].indexed ? 2 : 0)) : 0,
                };
                vkCmdPushConstants(f->cmd, vk.packMipLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
                vkCmdDispatch(f->cmd, (uint32_t)(nextW + 7) / 8, (uint32_t)(nextH + 7) / 8, 1);
                /* One 8x8 workgroup can finish the remaining levels in
                 * shared memory. This job no longer needs host dispatches. */
                if (nextW <= 8 && nextH <= 8) {
                    f->mipJobs[j].w = f->mipJobs[j].h = 1;
                    continue;
                }
                f->mipJobs[j].srcOffset = f->mipJobs[j].dstOffset;
                f->mipJobs[j].dstOffset += (uint32_t)(nextW * nextH);
                f->mipJobs[j].srcPitch = nextW;
                f->mipJobs[j].srcX = 0;
                f->mipJobs[j].srcY = 0;
                f->mipJobs[j].w = nextW;
                f->mipJobs[j].h = nextH;
                f->mipJobs[j].indexed = 0;
                more = 1;
            }
            if (!more) break;
            VkMemoryBarrier2 mb = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
                .srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                .srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                .dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                .dstAccessMask = VK_ACCESS_2_SHADER_STORAGE_READ_BIT};
            VkDependencyInfo di = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
                .memoryBarrierCount = 1, .pMemoryBarriers = &mb};
            vkCmdPipelineBarrier2(f->cmd, &di);
            ++level;
        }
    }
    VkMemoryBarrier2 mb = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
    if (f->resCopyCount > 0) {
        mb.srcStageMask |= VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
        mb.srcAccessMask |= VK_ACCESS_2_TRANSFER_WRITE_BIT;
    }
    if (f->mipJobCount > 0) {
        mb.srcStageMask |= VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
        mb.srcAccessMask |= VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
    }
    mb.dstStageMask = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
    mb.dstAccessMask = VK_ACCESS_2_SHADER_STORAGE_READ_BIT;
    VkDependencyInfo di = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    di.memoryBarrierCount = 1;
    di.pMemoryBarriers = &mb;
    vkCmdPipelineBarrier2(f->cmd, &di);
    f->resCopyCount = 0;
    f->mipJobCount = 0;
}

/* A kept sample's place in the buffer (words), uploading it the first
 * time; -1 when it goes the span way. May hand over the context (vertex
 * reservations follow). */
static int64_t resPlaceSample(const TextureSample* s, size_t pixels, int kind,
                             const TextureSample* base, const TexturePackMip* packMip, int64_t baseOffset) {
    int replay = kind == RES_REPLAY_IMAGE;
    int mip = kind == RES_NATIVE_MIPS || kind == RES_PACK_MIPS;
    if ((replay && vk.presentAcquired && vk.resState <= 0) || !resMake()) {
        return -1;
    }
    int indexed = s->indices != NULL;
    uint64_t palette = packMip && packMip->palette ? packMip->palette->paletteKey : 0;
    uint32_t h = resHash(s, palette);
    for (int32_t i = resBucket[h]; i; i = resChain[i - 1]) {
        const ResEntry* e = &resEntries[i - 1];
        if (e->revision == s->revision && e->u == s->u && e->v == s->v && e->w == s->w && e->h == s->h &&
            e->scale == s->scale && e->indexed == indexed && e->packMip == (packMip != NULL) && e->palette == palette) {
            return e->offset;
        }
    }
    size_t bytes = indexed ? (pixels + 3) & ~(size_t)3 : pixels * 4;
    uint32_t words = (uint32_t)(bytes / 4);
    int gpuMip = kind == RES_PACK_MIPS && packMip != NULL && base != NULL && baseOffset >= 0 && packMipReady();
    if (!gpuMip && bytes > RES_STAGE_BYTES) {
        return -1;
    }
    // Frequently changing scene patches spill to the frame, leaving the
    // long-lived art cache resident and avoiding a queue drain in battle.
    if (mip) {
        if (kind == RES_PACK_MIPS && resPackMipWords >= vk.resCapWords / 2) return -1;
        unsigned available = kind == RES_PACK_MIPS ? vk.resCapWords / 2 - resPackMipWords : RES_MIP_WORDS - resMipWords;
        if (resMipCount >= RES_MIP_ENTRIES || words > available ||
            vk.resTopWords + words > vk.resCapWords || resCount == RES_ENTRIES) return -1;
    }
    /* Replay resolves several pages before recording any draw. Never
     * reset the cache and invalidate offsets it resolved earlier. */
    if (replay && (vk.resTopWords + words > vk.resCapWords || resCount == RES_ENTRIES)) return -1;
    if (vk.resTopWords + words > vk.resCapWords) resGrow(vk.resTopWords + words);
    if (words > vk.resCapWords) return -1;
    if (vk.resTopWords + words > vk.resCapWords || resCount == RES_ENTRIES) {
        static unsigned resets;
        gpuLog("vulkan: texture pack cache full (%u MB, %d images): started over (%u)",
               (unsigned)((uint64_t)vk.resCapWords * 4 >> 20), resCount, ++resets);
        deviceIdle(DEVICE_IDLE_FLUSH); /* full: start over */
        resClear();
    }
    recording(); /* begun now: a context begun later would drop its pending copies */
    FrameCtx* f = frame();
    uint32_t offset = vk.resTopWords;
    if (gpuMip) {
        uint32_t palOffset = 0;
        if (base->indices != NULL) {
            if (f->mipPalUsed + 256u > MIP_PAL_WORDS) {
                endBatch();
                submitFrame(NULL, NULL);
                recording();
                f = frame();
            }
            palOffset = f->mipPalUsed;
            uint32_t* palDst = (uint32_t*)f->mipPal.map + palOffset;
            for (int i = 0; i < 256; ++i) {
                uint16_t c = packMip->palette->palette[i];
                uint32_t r = (c & 31u);
                uint32_t g = (c >> 5) & 31u;
                uint32_t b = (c >> 10) & 31u;
                r = (r << 3) | (r >> 2);
                g = (g << 3) | (g >> 2);
                b = (b << 3) | (b >> 2);
                uint32_t a = c == 0 ? 0u : (c & 0x8000u) ? 128u : 255u;
                palDst[i] = r | (g << 8) | (b << 16) | (a << 24);
            }
            f->mipPalUsed += 256u;
        }
        if (f->mipJobCount == f->mipJobCap) {
            int cap = f->mipJobCap ? f->mipJobCap * 2 : 64;
            void* n = realloc(f->mipJobs, (size_t)cap * sizeof(*f->mipJobs));
            if (n == NULL) return -1;
            f->mipJobs = n;
            f->mipJobCap = cap;
        }
        f->mipJobs[f->mipJobCount++] = (__typeof__(f->mipJobs[0])){
            .srcOffset = (uint32_t)baseOffset,
            .dstOffset = offset,
            .palOffset = palOffset,
            .srcPitch = base->w * base->scale,
            .srcX = s->u * s->scale,
            .srcY = s->v * s->scale,
            .w = s->w * s->scale,
            .h = s->h * s->scale,
            .indexed = base->indices != NULL,
        };
    } else {
        if (f->resStageUsed + bytes > RES_STAGE_BYTES) {
            if (replay && vk.presentAcquired) return -1;
            endBatch();
            submitFrame(NULL, NULL);
            recording();
            f = frame();
        }
        if (f->resStage.buffer == VK_NULL_HANDLE) {
            createHostBuffer(&f->resStage, RES_STAGE_BYTES, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, 0);
        }
        if (f->resCopyCount == f->resCopyCap) {
            int cap = f->resCopyCap ? f->resCopyCap * 2 : 64;
            VkBufferCopy* n = realloc(f->resCopies, (size_t)cap * sizeof(VkBufferCopy));
            if (n == NULL) {
                return -1;
            }
            f->resCopies = n;
            f->resCopyCap = cap;
        }
        /* A replacement tail may be several MiB. Only generate it on a
         * resident miss with room. The resident key follows the source
         * image, crop and CLUT even if the CPU-side variant is evicted. */
        TextureSample generated;
        if (packMip && !texturePackMipSample(base, packMip, &generated)) return -1;
        uint8_t* dst = f->resStage.map + f->resStageUsed;
        if (indexed) {
            memcpy(dst, s->indices, pixels); /* little-endian: index i is byte i of the words */
            memset(dst + pixels, 0, bytes - pixels);
        } else {
            const uint8_t* rgba = packMip ? generated.rgba : s->rgba;
            uint32_t* d = (uint32_t*)dst;
            for (size_t j = 0; j < pixels; j++) {
                const uint8_t* p = rgba + j * 4;
                d[j] = p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
            }
        }
        f->resCopies[f->resCopyCount++] = (VkBufferCopy){f->resStageUsed, (VkDeviceSize)offset * 4, bytes};
        f->resStageUsed += (bytes + 15) & ~(size_t)15;
    }
    vk.resTopWords += words;
    if (mip) {
        resMipCount++;
        if (kind == RES_PACK_MIPS) resPackMipWords += words;
        else resMipWords += words;
    }
    ResEntry* e = &resEntries[resCount];
    e->revision = s->revision;
    e->palette = palette;
    e->packMip = packMip != NULL;
    e->u = s->u, e->v = s->v, e->w = s->w, e->h = s->h, e->scale = s->scale, e->indexed = indexed;
    e->offset = offset;
    resChain[resCount] = resBucket[h];
    resBucket[h] = ++resCount;
    vk.resUploads++;
    vk.resUploadBytes += gpuMip ? (base->indices ? 256u * 4u : 0u) : bytes;
    return offset;
}

int64_t resPlace(const TextureSample* s, size_t pixels, int kind) {
    return resPlaceSample(s, pixels, kind, NULL, NULL, -1);
}

/* The pack images' GPU cache and every frame's upload room, made before the game starts (main.c)
 * when a pack library is in use, not by the first frame that draws a pack image: that frame (a
 * room's first with its cels) then also mapped three 32 MB host buffers and touched them page by
 * page while it uploaded, about 70 ms of the game thread in one vblank (xg-2fy.3). */
void gpuPackPrepare(void) {
    if (vk.device == VK_NULL_HANDLE || !resMake()) return;
    for (int i = 0; i < FRAMES; i++) {
        FrameCtx* f = &vk.frames[i];
        if (f->resStage.buffer == VK_NULL_HANDLE) {
            createHostBuffer(&f->resStage, RES_STAGE_BYTES, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, 0);
        }
        if (f->resStage.map != NULL) {
            for (size_t off = 0; off < RES_STAGE_BYTES; off += 4096) f->resStage.map[off] = 0;
        }
    }
}

void gvkSubmit(void) {
    cpuResolveFlush();
    if (vk.device == VK_NULL_HANDLE) {
        return;
    }
    endBatch();
    submitFrame(NULL, NULL);
}

void gvkDraw(const GpuVertex* v, int n) {
    vramFlushCpuWrites((VRect){0,0,VRAM_W-1,VRAM_H-1});
    size_t bytes = (size_t)n * sizeof(GpuVertex);
    recording();
    if (frame()->vertexUsed + bytes + pendingBytes() > frameVertexBytes) {
        endBatch();
        submitFrame(NULL, NULL);
        recording();
    }
    if (!vk.rendering) {
        beginBatch();
    }
    FrameCtx* f = frame();
    tileNote(v, n);
    memcpy(f->vertices.map + f->vertexUsed, v, bytes);
    f->vertexUsed += bytes;
}

void gvkDrawSpans(GpuVertex* v, int n, const int32_t* spans, int ints) {
    vramFlushCpuWrites((VRect){0,0,VRAM_W-1,VRAM_H-1});
    size_t bytes = (size_t)n * sizeof(GpuVertex);
    size_t spanBytes = (size_t)ints * 4;
    recording();
    if (frame()->vertexUsed + bytes + pendingBytes() > frameVertexBytes || frame()->spanUsed + spanBytes > SPAN_BYTES) {
        endBatch();
        submitFrame(NULL, NULL);
        recording();
    }
    if (!vk.rendering) {
        beginBatch();
    }
    FrameCtx* f = frame();
    uint32_t base = (uint32_t)(f->spanUsed / 16);
    memcpy(f->spans.map + f->spanUsed, spans, spanBytes);
    f->spanUsed += (spanBytes + 15) & ~(size_t)15;
    for (int i = 0; i < n; i++) {
        v[i].span = base;
    }
    tileNote(v, n);
    memcpy(f->vertices.map + f->vertexUsed, v, bytes);
    f->vertexUsed += bytes;
}

void gvkBarrier(void) {
    endBatch();
}

int gvkNativeBarrier(void) {
    endNativeBatch();
    return vk.hiWideCount != 0 || vk.wideCount != 0;
}

static void uploadImage(VkImage image, VRect r, const uint16_t* src, int pitch);

void gvkUpload(VRect r, const uint16_t* src, int pitch) {
    if(src!=&vramShadow[r.y0][r.x0])vramFlushCpuWrites((VRect){0,0,VRAM_W-1,VRAM_H-1});
    uploadImage(vk.vram, r, src, pitch);
}

static void hiReplicate(int target, int srcKind, VRect r, int sx, int sy);
static int sparseWideRestore(VRect r, const uint16_t *src, int pitch);
static void hiWideExhausted(int n, int w, int h);

void gvkUploadWide(VRect r, const uint16_t* src, int pitch) {
    if (vk.device != VK_NULL_HANDLE) {
        wideTouch(r.x1);
        if (!vk.widePictureBuilding) {
            hiWideRows(r.y1 + 1);
            hiWideReserve(r);
        }
        uploadImage(vk.wide, r, src, pitch);
        if (vk.hiN != 0 && !vk.widePictureBuilding) {
            hiReplicate(1, 1, r, r.x0, r.y0);
        }
    }
}

/* pcWideCaptureZoom has populated the whole slot, including the black
 * margins. Overlay only the part covered by the movie. These are packed
 * R32_UINT pixels, so nearest keeps the colour and STP bit together. */
void gvkHiMovieZoom(VRect src, VRect dst, double zoom, double centreY, int displayHeight) {
    int n = vk.hiN;
    if (!n || vk.widePictureBuilding) return;
    /* Wide captures occupy aligned slots which never cross a split. */
    int tail = dst.y0 >= vk.hiWideSplit;
    VkImage target = tail ? vk.hiWideTail : vk.hiWide;
    if (tail) dst.y0 -= vk.hiWideSplit, dst.y1 -= vk.hiWideSplit;
    if (!target || dst.x1 >= (tail ? vk.hiWideTailW : vk.hiWideW) ||
        dst.y1 >= (tail ? vk.hiWideTailH : vk.hiWideH)) return;
    VkFormatProperties props;
    vkGetPhysicalDeviceFormatProperties(vk.physical, VK_FORMAT_R32_UINT, &props);
    VkFormatFeatureFlags blit = VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT;
    if ((props.optimalTilingFeatures & blit) != blit) return;

    int w = src.x1 - src.x0 + 1, h = src.y1 - src.y0 + 1;
    int width = dst.x1 - dst.x0 + 1, height = dst.y1 - dst.y0 + 1;
    double x = (width - w * zoom) * 0.5, y = centreY - displayHeight * zoom * 0.5;
    VkImageBlit b = {.srcSubresource = colorLayers, .dstSubresource = colorLayers};
    for (int end = 0; end < 2; end++) {
        double u = end ? fmin(w, (width - x) / zoom) : fmax(0, -x / zoom);
        double v = end ? fmin(h, (height - y) / zoom) : fmax(0, -y / zoom);
        b.srcOffsets[end] = (VkOffset3D){lround((src.x0 + u) * n), lround((src.y0 + v) * n), end};
        b.dstOffsets[end] = (VkOffset3D){lround((dst.x0 + x + u * zoom) * n), lround((dst.y0 + y + v * zoom) * n), end};
    }
    cpuResolveFlush();
    endBatch();
    VkCommandBuffer cmd = recording();
    barrierIfNeeded(cmd);
    hiTwinRead(src);
    if (!tail) hiTwinWrite(dst, 1);
    int q = gtStart(cmd, GT_COPY);
    vkCmdBlitImage(cmd, vk.hiVram, VK_IMAGE_LAYOUT_GENERAL, target, VK_IMAGE_LAYOUT_GENERAL, 1, &b, VK_FILTER_NEAREST);
    gtStop(cmd, q);
    vk.needBarrier = 1;
}

int gvkWideUsedWidth(void) {
    return vk.wideExtent;
}

void gvkRestoreWideWidth(int columns) {
    if (vk.device == VK_NULL_HANDLE) return;
    gvkWidePictureReset();
    vk.wideExtent = columns < 0 ? 0 : columns > WIDE_W ? WIDE_W : columns;
    if (vk.wideExtent > 0) wideTouch(vk.wideExtent - 1);
}

void gvkRestoreWide(VRect r, const uint16_t* src, int pitch) {
    if (vk.device == VK_NULL_HANDLE) return;
    if (vk.hiWideCold) hiWideGrow(vk.hiWideColdH);
    uploadImage(vk.wide, r, src, pitch);
    /* An allocation from the abandoned timeline can be wider than the
     * restored extent. Refresh it too: a later write there need not grow
     * the image, and must see the restored native pixels. */
    int rows = gvkHiWideHeight();
    if (vk.hiN != 0 && vk.hiWideW > r.x0 && rows > r.y0) {
        r.x1 = r.x1 < vk.hiWideW ? r.x1 : vk.hiWideW - 1;
        r.y1 = r.y1 < rows ? r.y1 : rows - 1;
        if (sparseWideRestore(r, src, pitch)) hiReplicate(1, 1, r, r.x0, r.y0);
        else hiWideExhausted(vk.hiN, vk.hiWideW, vk.hiWideH);
    }
}

/* Uploads to the 1x enhanced canvas can expand PS1 words straight into
 * the staging buffer. This is word15() in hires_util.frag and preserves
 * both the 5-bit colour replication and the mask. */
static uint32_t expandedWord(uint32_t word) {
    uint32_t rgb = ((word & 31u) << 3) | ((word & 0x3e0u) << 6) | ((word & 0x7c00u) << 9);
    return rgb | ((rgb >> 5) & 0x070707u) | ((word & 0x8000u) << 9);
}

static void uploadImage(VkImage image, VRect r, const uint16_t* src, int pitch) {
    int w = r.x1 - r.x0 + 1;
    int h = r.y1 - r.y0 + 1;
    int expand = image == vk.hiVram;
    int widen16 = !expand && vk.vram32;
    size_t bpp = (expand || widen16) ? 4 : 2;
    size_t rowBytes = (size_t)w * bpp;
    int maxRows = rowBytes ? (int)(STAGING_BYTES / rowBytes) : h;
    if (maxRows < 1) maxRows = 1;
    if (image == vk.vram || image == vk.scratch) endNativeBatch();
    else endBatch();
    for (int y0 = 0; y0 < h; y0 += maxRows) {
        int rows = h - y0 < maxRows ? h - y0 : maxRows;
        size_t payload = rowBytes * (size_t)rows;
        size_t bytes = (payload + 15) & ~(size_t)15;
        recording();
        if (frame()->stagingUsed + bytes > STAGING_BYTES) {
            submitFrame(NULL, NULL);
        }
        VkCommandBuffer cmd = recording();
        FrameCtx* f = frame();
        uint8_t* dst = f->staging.map + f->stagingUsed;
        for (int y = 0; y < rows; y++) {
            const uint16_t* row = src + (size_t)(y0 + y) * pitch;
            if (expand) {
                uint32_t* to = (uint32_t*)dst + (size_t)y * w;
                for (int x = 0; x < w; x++) to[x] = expandedWord(row[x]);
            } else if (widen16) {
                uint32_t* to = (uint32_t*)dst + (size_t)y * w;
                for (int x = 0; x < w; x++) to[x] = (uint32_t)row[x];
            } else {
                memcpy(dst + (size_t)y * w * 2, row, (size_t)w * 2);
            }
        }
        barrierIfNeeded(cmd);
        int q = gtStart(cmd, GT_COPY);
        VkBufferImageCopy c = {0};
        c.bufferOffset = f->stagingUsed;
        c.imageSubresource = colorLayers;
        c.imageOffset.x = r.x0;
        c.imageOffset.y = r.y0 + y0;
        c.imageExtent.width = (uint32_t)w;
        c.imageExtent.height = (uint32_t)rows;
        c.imageExtent.depth = 1;
        uint64_t began = cpuTimingOn ? cpuTimeVkStart() : 0;
        vkCmdCopyBufferToImage(cmd, f->staging.buffer, image, VK_IMAGE_LAYOUT_GENERAL, 1, &c);
        if (began) cpuTimeVkUpload(began, payload);
        gtStop(cmd, q);
        f->stagingUsed += bytes;
        vk.needBarrier = 1;
    }
}

/* Room for n more wide vertices (and span data) in this frame context. */
static void wideReserve(int n, size_t spanBytes) {
    size_t bytes = (size_t)n * sizeof(GpuVertex) + pendingBytes();
    if (vk.wideCount + (uint32_t)n > WIDE_MAX || frame()->vertexUsed + bytes > frameVertexBytes ||
        frame()->spanUsed + spanBytes > SPAN_BYTES) {
        endBatch();
        if (frame()->vertexUsed + (size_t)n * sizeof(GpuVertex) > frameVertexBytes ||
            frame()->spanUsed + spanBytes > SPAN_BYTES) {
            submitFrame(NULL, NULL);
        }
    }
    recording();
    if (!vk.rendering) {
        beginBatch();
    }
}

void gvkWideTouch(int x1) {
    if (vk.device != VK_NULL_HANDLE) {
        wideTouch(x1 < 0 ? 0 : x1 > WIDE_W - 1 ? WIDE_W - 1 : x1);
    }
}

void gvkDrawWide(const GpuVertex* v, int n) {
    wideReserve(n, 0);
    memcpy(&wideBuf[vk.wideCount], v, (size_t)n * sizeof(GpuVertex));
    vk.wideCount += (uint32_t)n;
}

void gvkDrawSpansWide(GpuVertex* v, int n, const int32_t* spans, int ints) {
    size_t spanBytes = (size_t)ints * 4;
    wideReserve(n, spanBytes);
    FrameCtx* f = frame();
    uint32_t base = (uint32_t)(f->spanUsed / 16);
    memcpy(f->spans.map + f->spanUsed, spans, spanBytes);
    f->spanUsed += (spanBytes + 15) & ~(size_t)15;
    for (int i = 0; i < n; i++) {
        v[i].span = base;
    }
    memcpy(&wideBuf[vk.wideCount], v, (size_t)n * sizeof(GpuVertex));
    vk.wideCount += (uint32_t)n;
}

static void recordImageCopy(VkCommandBuffer cmd, VkImage from, int fx, int fy,
                            VkImage to, int tx, int ty, int w, int h) {
    /* A rectangle can cross either image boundary, including on copies
     * between two slots. Keep logical coordinates everywhere upstream. */
    if (vk.hiWideTail && (from == vk.hiWide || to == vk.hiWide)) {
        int split = vk.hiWideSplit * vk.hiN;
        int rows = h;
        if (from == vk.hiWide && fy < split && fy + rows > split) rows = split - fy;
        if (to == vk.hiWide && ty < split && ty + rows > split) rows = split - ty;
        if (rows < h) {
            recordImageCopy(cmd, from, fx, fy, to, tx, ty, w, rows);
            recordImageCopy(cmd, from, fx, fy + rows, to, tx, ty + rows, w, h - rows);
            return;
        }
        if (from == vk.hiWide && fy >= split) { from = vk.hiWideTail; fy -= split; }
        if (to == vk.hiWide && ty >= split) { to = vk.hiWideTail; ty -= split; }
    }
    VkImageCopy c = {0};
    c.srcSubresource = colorLayers;
    c.srcOffset.x = fx;
    c.srcOffset.y = fy;
    c.dstSubresource = colorLayers;
    c.dstOffset.x = tx;
    c.dstOffset.y = ty;
    c.extent.width = (uint32_t)w;
    c.extent.height = (uint32_t)h;
    c.extent.depth = 1;
    uint64_t began = cpuTimingOn ? cpuTimeVkStart() : 0;
    vkCmdCopyImage(cmd, from, VK_IMAGE_LAYOUT_GENERAL, to, VK_IMAGE_LAYOUT_GENERAL, 1, &c);
    if (began) cpuTimeVkCall(CPU_VK_COPY, began);
}

void copyImage(VkImage from, int fx, int fy, VkImage to, int tx, int ty, int w, int h) {
    if(from==vk.hiVram || to==vk.hiVram)cpuResolveFlush();
    int narrowFrom = from == vk.vram || from == vk.hiVram || from == vk.scratch || from == vk.hiScratch;
    int narrowTo = to == vk.vram || to == vk.hiVram || to == vk.scratch || to == vk.hiScratch;
    if (narrowFrom && narrowTo) endNativeBatch();
    else endBatch();
    VkCommandBuffer cmd = recording();
    barrierIfNeeded(cmd);
    hiTwinTransfer(from, fx, fy, to, tx, ty, w, h);
    int q = gtStart(cmd, GT_COPY);
    recordImageCopy(cmd, from, fx, fy, to, tx, ty, w, h);
    gtStop(cmd, q);
    vk.needBarrier = 1;
}

/* An RGBA8 image for transfers (blit source and destination), device-local. */
static int transferImage(VkImage* image, VkDeviceMemory* memory, int w, int h) {
    VkImageCreateInfo ii = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = VK_FORMAT_R8G8B8A8_UNORM;
    ii.extent = (VkExtent3D){(uint32_t)w, (uint32_t)h, 1};
    ii.mipLevels = 1;
    ii.arrayLayers = 1;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (vkCreateImage(vk.device, &ii, NULL, image) != VK_SUCCESS) {
        *image = VK_NULL_HANDLE;
        return 0;
    }
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(vk.device, *image, &req);
    VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = findMemory(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0);
    VkResult allocationResult = vkAllocateMemory(vk.device, &ai, NULL, memory);
    if (allocationResult != VK_SUCCESS) {
        vkDestroyImage(vk.device, *image, NULL);
        *image = VK_NULL_HANDLE;
        return 0;
    }
    VK_CHECK(vkBindImageMemory(vk.device, *image, *memory, 0));
    return 1;
}

static void freeTransferImage(VkImage* image, VkDeviceMemory* memory) {
    if (*image != VK_NULL_HANDLE) {
        vkDestroyImage(vk.device, *image, NULL);
        vkFreeMemory(vk.device, *memory, NULL);
    }
    *image = VK_NULL_HANDLE;
    *memory = VK_NULL_HANDLE;
}

/* Part of a movie frame's picture into the hi-res copy (moviepack.c): the
 * frame occupies VRAM (fx, fy) to (fx + fw, fy + fh) (1x pixels), the
 * picture (w x h RGBA, `id`) covers it; the part over VRAM (x0, y0) to (x1,
 * y1) (inclusive: a slice just loaded) goes into the copy, stretched to N
 * times with a linear blit, the mask bit set where `mask`. The picture is
 * uploaded once (an RGBA8 image) and blitted into an RGBA8 image of the
 * frame's N-times size, whose part is then copied into the copy (its 8:8:8
 * words and the RGBA8 bytes have the same size; the A byte is the mask
 * bit, 24). Recorded in order with the uploads around it. */
int gvkHiPicture(int x0, int y0, int x1, int y1, const uint8_t* rgba, int w, int h, uint64_t id, int fx, int fy,
                 int fw, int fh, int mask) {
    int n = vk.hiVram != VK_NULL_HANDLE ? vk.hiN : 0;
    int dw = fw * n, dh = fh * n;
    if (n == 0 || w <= 0 || h <= 0 || fw <= 0 || fh <= 0 || x0 < fx || y0 < fy || x1 >= fx + fw || y1 >= fy + fh) {
        return 0;
    }
    endBatch();
    int made = 0;
    if (vk.movieHiSrcW != w || vk.movieHiSrcH != h || vk.movieHiDstW != dw || vk.movieHiDstH != dh) {
        /* The open recording may blit from them too (an earlier slice of
         * another size): it is handed over and finished first. */
        deviceIdle(DEVICE_IDLE_FLUSH);
        freeTransferImage(&vk.movieHiSrc, &vk.movieHiSrcMemory);
        freeTransferImage(&vk.movieHiDst, &vk.movieHiDstMemory);
        vk.movieHiSrcW = vk.movieHiSrcH = vk.movieHiDstW = vk.movieHiDstH = 0;
        vk.movieHiSrcId = 0;
        if (!transferImage(&vk.movieHiSrc, &vk.movieHiSrcMemory, w, h) ||
            !transferImage(&vk.movieHiDst, &vk.movieHiDstMemory, dw, dh)) {
            freeTransferImage(&vk.movieHiSrc, &vk.movieHiSrcMemory);
            return 0;
        }
        vk.movieHiSrcW = w, vk.movieHiSrcH = h, vk.movieHiDstW = dw, vk.movieHiDstH = dh;
        made = 1;
    }
    VkCommandBuffer cmd = recording();
    if (made) {
        toGeneral(cmd, vk.movieHiSrc);
        toGeneral(cmd, vk.movieHiDst);
    }
    if (vk.movieHiSrcId != id || vk.movieHiSrcMask != mask) {
        if (frame()->movieHiUsed) {
            submitFrame(NULL, NULL); /* its upload buffer is in this recording already */
            cmd = recording();
        }
        FrameCtx* f = frame();
        size_t bytes = (size_t)w * h * 4;
        if (f->movieHiStagingBytes < bytes) {
            destroyHostBuffer(&f->movieHiStaging); /* this context's work is done (recording() waited) */
            f->movieHiStagingBytes = 0;
            if (!tryHostBufferMemory(&f->movieHiStaging, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, 0, 0)) {
                /* a pack's picture too large for the host: this slice stays 1x */
                gpuWarnOnce("movie-hi-staging", "vulkan: no memory for a %dx%d movie picture's upload; shown at 1x", w, h);
                return 0;
            }
            f->movieHiStagingBytes = bytes;
        }
        uint8_t* dst = f->movieHiStaging.map;
        uint8_t a = mask ? 1 : 0;
        for (size_t i = 0; i < (size_t)w * h; i++) {
            dst[i * 4] = rgba[i * 4], dst[i * 4 + 1] = rgba[i * 4 + 1], dst[i * 4 + 2] = rgba[i * 4 + 2];
            dst[i * 4 + 3] = a;
        }
        f->movieHiUsed = 1;
        fullBarrier(cmd); /* earlier blits from the image */
        VkBufferImageCopy c = {0};
        c.imageSubresource = colorLayers;
        c.imageExtent = (VkExtent3D){(uint32_t)w, (uint32_t)h, 1};
        vkCmdCopyBufferToImage(cmd, f->movieHiStaging.buffer, vk.movieHiSrc, VK_IMAGE_LAYOUT_GENERAL, 1, &c);
        vk.movieHiSrcId = id;
        vk.movieHiSrcMask = mask;
    }
    fullBarrier(cmd); /* the picture, earlier draws into the copy */
    hiTwinWrite((VRect){x0, y0, x1, y1}, 0);
    vk.needBarrier = 0;
    int q = gtStart(cmd, GT_COPY);
    /* the part: in the frame's pixels, the picture's, the N-times image's */
    int px0 = x0 - fx, py0 = y0 - fy, px1 = x1 + 1 - fx, py1 = y1 + 1 - fy;
    VkImageBlit b = {0};
    b.srcSubresource = colorLayers;
    b.srcOffsets[0] = (VkOffset3D){(int32_t)((int64_t)px0 * w / fw), (int32_t)((int64_t)py0 * h / fh), 0};
    b.srcOffsets[1] = (VkOffset3D){(int32_t)((int64_t)px1 * w / fw), (int32_t)((int64_t)py1 * h / fh), 1};
    b.dstSubresource = colorLayers;
    b.dstOffsets[0] = (VkOffset3D){px0 * n, py0 * n, 0};
    b.dstOffsets[1] = (VkOffset3D){px1 * n, py1 * n, 1};
    vkCmdBlitImage(cmd, vk.movieHiSrc, VK_IMAGE_LAYOUT_GENERAL, vk.movieHiDst, VK_IMAGE_LAYOUT_GENERAL, 1, &b,
                   VK_FILTER_LINEAR);
    fullBarrier(cmd);
    VkImageCopy ic = {0};
    ic.srcSubresource = colorLayers;
    ic.srcOffset = (VkOffset3D){px0 * n, py0 * n, 0};
    ic.dstSubresource = colorLayers;
    ic.dstOffset = (VkOffset3D){x0 * n, y0 * n, 0};
    ic.extent = (VkExtent3D){(uint32_t)((px1 - px0) * n), (uint32_t)((py1 - py0) * n), 1};
    vkCmdCopyImage(cmd, vk.movieHiDst, VK_IMAGE_LAYOUT_GENERAL, vk.hiVram, VK_IMAGE_LAYOUT_GENERAL, 1, &ic);
    gtStop(cmd, q);
    vk.needBarrier = 1;
    return 1;
}

static int hiMoveUp(int wide, int sx, int sy, int dx, int dy, int w, int h);

/* An upward overlapping display copy reads lower rows before they are
 * overwritten. Vulkan forbids a single self-copy with overlapping regions;
 * strips no taller than the Y displacement retain that authored order. */
static void copyDisplayImage(VkImage from, int sx, int sy, VkImage to, int dx, int dy, int w, int h) {
    if (from == to && dy < sy && dy + h > sy && dx < sx + w && sx < dx + w) {
        int step = sy - dy;
        for (int row = 0; row < h; row += step) {
            int rows = h - row < step ? h - row : step;
            copyImage(from,sx,sy+row,to,dx,dy+row,w,rows);
        }
    } else copyImage(from,sx,sy,to,dx,dy,w,h);
}

void gvkCopy(int from, int sx, int sy, int to, int dx, int dy, int w, int h) {
    if(!from || !to)vramFlushCpuWrites((VRect){0,0,VRAM_W-1,VRAM_H-1});
    if (from == 1 && to == 1) interpolationCopy(1,sx,sy,dx,dy,w,h);
    if (vk.device == VK_NULL_HANDLE || w <= 0 || h <= 0) {
        return;
    }
    if (to) {
        wideTouch(dx + w - 1);
        if (!vk.widePictureBuilding) {
            hiWideArea(dx + w, dy + h);
            hiWideReserve((VRect){dx, dy, dx + w - 1, dy + h - 1});
        }
    }
    if (from) hiWideArea(sx + w, sy + h);
    VkImage src = from ? vk.wide : vk.vram, dst = to ? vk.wide : vk.vram;
    int n = vk.hiN;
    /* The enhanced wide copy has only the columns allocated so far. */
    int hiWidth = from && sx + w > vk.hiWideW ? vk.hiWideW - sx : w;
    if (!n || vk.widePictureBuilding || hiWidth <= 0) {
        copyDisplayImage(src, sx, sy, dst, dx, dy, w, h);
        return;
    }
    VkImage hiSrc = from ? vk.hiWide : vk.hiVram, hiDst = to ? vk.hiWide : vk.hiVram;
    int overlap = src == dst && dx < sx + w && sx < dx + w && dy < sy + h && sy < dy + h;
    if (overlap) {
        copyDisplayImage(src, sx, sy, dst, dx, dy, w, h);
        if (!hiMoveUp(from, sx, sy, dx, dy, hiWidth, h))
            copyDisplayImage(hiSrc, sx * n, sy * n, hiDst, dx * n, dy * n, hiWidth * n, h * n);
        return;
    }

    /* The native and enhanced transfers use separate images. Complete
     * their producers once so both transfers can run without an intervening barrier. */
    if (!from || !to) cpuResolveFlush();
    endBatch();
    VkCommandBuffer cmd = recording();
    barrierIfNeeded(cmd);
    hiTwinTransfer(hiSrc, sx * n, sy * n, hiDst, dx * n, dy * n, hiWidth * n, h * n);
    int q = gtStart(cmd, GT_COPY);
    recordImageCopy(cmd, src, sx, sy, dst, dx, dy, w, h);
    recordImageCopy(cmd, hiSrc, sx * n, sy * n, hiDst, dx * n, dy * n, hiWidth * n, h * n);
    gtStop(cmd, q);
    vk.needBarrier = 1;
}

void gvkReadWide(uint16_t* dst, int x, int y, int w, int h) {
    size_t bpp = vk.vram32 ? 4 : 2;
    if ((size_t)w * h * bpp > readbackBytes()) {
        memset(dst, 0, (size_t)w * h * 2);
        return;
    }
    endBatch();
    VkCommandBuffer cmd = recording();
    barrierIfNeeded(cmd);
    VkBufferImageCopy c = {0};
    c.imageSubresource = colorLayers;
    c.imageOffset.x = x;
    c.imageOffset.y = y;
    c.imageExtent.width = (uint32_t)w;
    c.imageExtent.height = (uint32_t)h;
    c.imageExtent.depth = 1;
    vkCmdCopyImageToBuffer(cmd, vk.wide, VK_IMAGE_LAYOUT_GENERAL, vk.readback.buffer, 1, &c);
    hostReadBarrier(cmd);
    vk.needBarrier = 1;
    FrameCtx* f = frame();
    submitFrame(NULL, NULL);
    waitFrame(f);
    if (vk.vram32) {
        const uint32_t* s = (const uint32_t*)vk.readback.map;
        size_t n = (size_t)w * h;
        for (size_t i = 0; i < n; i++) dst[i] = (uint16_t)s[i];
    } else {
        memcpy(dst, vk.readback.map, (size_t)w * h * 2);
    }
}

void gvkCopyToScratch(VRect src, int sx, int sy) {
    vramFlushCpuWrites((VRect){0,0,VRAM_W-1,VRAM_H-1});
    copyImage(vk.vram, src.x0, src.y0, vk.scratch, sx, sy, src.x1 - src.x0 + 1, src.y1 - src.y0 + 1);
}

void gvkCopyFromScratch(int sx, int sy, VRect dst) {
    vramFlushCpuWrites((VRect){0,0,VRAM_W-1,VRAM_H-1});
    copyImage(vk.scratch, sx, sy, vk.vram, dst.x0, dst.y0, dst.x1 - dst.x0 + 1, dst.y1 - dst.y0 + 1);
}

/* ---- a picture between's device-side keep (libgpu.c pcVramKeepDevice, wide.c pcWideFrameKeep) ----
 * The 60 Hz Battling's picture between draws into the buffer on display and
 * takes the picture away again after the wait (between.c). Before it, the
 * buffer's native rectangle, the hi-res copy's N-times picture of it and the
 * wide picture's rows go to images of their own, and after it they come
 * back: device copies both ways, no readback, no wait, and the copy's detail
 * comes back as it was. The scratch image is taken by the between's own
 * moves. The images are made when first needed, as large as the largest
 * rectangle so far (the device idle while one is replaced); when one cannot
 * be made the caller keeps the pixels on the CPU as before. */
static struct {
    VkImage vram, hi, wide, hiWide;
    VkDeviceMemory vramMemory, hiMemory, wideMemory, hiWideMemory;
    int vramW, vramH, hiW, hiH, wideW, wideH, hiWideW, hiWideH; /* the images' extents */
    VRect r;                                                    /* the native rectangle kept */
    int n, on;                                                  /* the copy's N at the keep */
    int wx, wy, ww, wh, whw, whh, wn, wideOn;                   /* the wide rows kept, their hi-res part (1x), N */
} keep;

/* An image for the keep, w x h at least, in VRAM's or the hi-res copy's
 * words; what it had is lost when it is made again. 0: the device has no
 * room (the image stays as it was, or stays unmade). */
static int keepImage(VkImage* image, VkDeviceMemory* memory, int* iw, int* ih, int w, int h, VkFormat format) {
    if (*image != VK_NULL_HANDLE && *iw >= w && *ih >= h) return 1;
    if (w <= 0 || h <= 0 || (uint32_t)w > vk.limits.maxImageDimension2D || (uint32_t)h > vk.limits.maxImageDimension2D) {
        return 0;
    }
    VkImageCreateInfo ii = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = format;
    ii.extent = (VkExtent3D){(uint32_t)w, (uint32_t)h, 1};
    ii.mipLevels = 1;
    ii.arrayLayers = 1;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkImage made;
    VkDeviceMemory mem;
    if (vkCreateImage(vk.device, &ii, NULL, &made) != VK_SUCCESS) return 0;
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(vk.device, made, &req);
    VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = findMemory(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0);
    if (vkAllocateMemory(vk.device, &ai, NULL, &mem) != VK_SUCCESS) {
        vkDestroyImage(vk.device, made, NULL);
        return 0;
    }
    if (vkBindImageMemory(vk.device, made, mem, 0) != VK_SUCCESS) {
        vkDestroyImage(vk.device, made, NULL);
        vkFreeMemory(vk.device, mem, NULL); /* allocated: not leaked with the image */
        return 0;
    }
    if (*image != VK_NULL_HANDLE) {
        deviceIdle(DEVICE_IDLE_FLUSH); /* the last keep's copies may still be in flight */
        vkDestroyImage(vk.device, *image, NULL);
        vkFreeMemory(vk.device, *memory, NULL);
    }
    *image = made;
    *memory = mem;
    *iw = w;
    *ih = h;
    VkCommandBuffer cmd = recording();
    toGeneral(cmd, made);
    vk.needBarrier = 1;
    return 1;
}

int gvkKeepFrame(VRect r) {
    int w = r.x1 - r.x0 + 1, h = r.y1 - r.y0 + 1, n = vk.hiN;
    keep.on = 0;
    if (vk.device == VK_NULL_HANDLE || w <= 0 || h <= 0) return 0;
    if (!keepImage(&keep.vram, &keep.vramMemory, &keep.vramW, &keep.vramH, w, h, vramFormat())) return 0;
    if (n != 0 && !keepImage(&keep.hi, &keep.hiMemory, &keep.hiW, &keep.hiH, w * n, h * n, VK_FORMAT_R32_UINT)) return 0;
    vramFlushCpuWrites((VRect){0, 0, VRAM_W - 1, VRAM_H - 1}); /* the CPU's pending tiles are VRAM's */
    copyImage(vk.vram, r.x0, r.y0, keep.vram, 0, 0, w, h);
    if (n != 0) copyImage(vk.hiVram, r.x0 * n, r.y0 * n, keep.hi, 0, 0, w * n, h * n);
    keep.r = r;
    keep.n = n;
    keep.on = 1;
    return 1;
}

void gvkKeepFramePutBack(void) {
    if (!keep.on) return;
    keep.on = 0;
    if (vk.device == VK_NULL_HANDLE) return;
    VRect r = keep.r;
    int w = r.x1 - r.x0 + 1, h = r.y1 - r.y0 + 1, n = keep.n;
    /* the between's CPU-drawn tiles land first; the kept pixels go over them */
    vramFlushCpuWrites((VRect){0, 0, VRAM_W - 1, VRAM_H - 1});
    copyImage(keep.vram, 0, 0, vk.vram, r.x0, r.y0, w, h);
    if (n != 0 && n == vk.hiN && vk.hiVram != VK_NULL_HANDLE) {
        copyImage(keep.hi, 0, 0, vk.hiVram, r.x0 * n, r.y0 * n, w * n, h * n);
    }
}

int gvkKeepWide(int x, int y, int w, int h) {
    keep.wideOn = 0;
    if (vk.device == VK_NULL_HANDLE || vk.wide == VK_NULL_HANDLE || x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > WIDE_W ||
        y + h > WIDE_H) {
        return 0;
    }
    int n = vk.hiN;
    if (n != 0) hiWideRows(y + h); /* the rows resident in the copy, as a wide copy has them */
    n = vk.hiN;                    /* growth may have turned upscaling off */
    int hw = 0, hh = 0;
    if (n != 0 && vk.hiWide != VK_NULL_HANDLE) {
        int rows = gvkHiWideHeight();
        hw = x + w > vk.hiWideW ? vk.hiWideW - x : w;
        hh = y + h > rows ? rows - y : h;
        if (hw <= 0 || hh <= 0) hw = hh = 0;
    }
    if (!keepImage(&keep.wide, &keep.wideMemory, &keep.wideW, &keep.wideH, w, h, vramFormat())) return 0;
    if (hw != 0 && !keepImage(&keep.hiWide, &keep.hiWideMemory, &keep.hiWideW, &keep.hiWideH, hw * n, hh * n, VK_FORMAT_R32_UINT)) {
        return 0;
    }
    copyImage(vk.wide, x, y, keep.wide, 0, 0, w, h);
    if (hw != 0) copyImage(vk.hiWide, x * n, y * n, keep.hiWide, 0, 0, hw * n, hh * n);
    keep.wx = x;
    keep.wy = y;
    keep.ww = w;
    keep.wh = h;
    keep.whw = hw;
    keep.whh = hh;
    keep.wn = n;
    keep.wideOn = 1;
    return 1;
}

void gvkKeepWidePutBack(void) {
    if (!keep.wideOn) return;
    keep.wideOn = 0;
    if (vk.device == VK_NULL_HANDLE || vk.wide == VK_NULL_HANDLE) return;
    int n = keep.wn;
    wideTouch(keep.wx + keep.ww - 1);
    if (keep.whw && n == vk.hiN && vk.hiWide) {
        hiWideRows(keep.wy + keep.whh);
        hiWideReserve((VRect){keep.wx, keep.wy, keep.wx + keep.whw - 1, keep.wy + keep.whh - 1});
    }
    copyImage(keep.wide, 0, 0, vk.wide, keep.wx, keep.wy, keep.ww, keep.wh);
    if (keep.whw && n == vk.hiN && vk.hiWide && keep.wx + keep.whw <= vk.hiWideW &&
        keep.wy + keep.whh <= gvkHiWideHeight())
        copyImage(keep.hiWide, 0, 0, vk.hiWide, keep.wx * n, keep.wy * n, keep.whw * n, keep.whh * n);
}

static void keepDestroy(void) {
    VkImageView none = VK_NULL_HANDLE;
    destroyImage(&keep.vram, &keep.vramMemory, &none);
    destroyImage(&keep.hi, &keep.hiMemory, &none);
    destroyImage(&keep.wide, &keep.wideMemory, &none);
    destroyImage(&keep.hiWide, &keep.hiWideMemory, &none);
    memset(&keep, 0, sizeof(keep));
}

/* ---- the hi-res copy (hires.c) -------------------------------------------------------
 *
 * VRAM and the wide target N times, as R32 images (8:8:8 colour and the mask
 * bit 24). Every draw batch gets two more passes (hires.frag: the copy's
 * triangles, rasterised by the device), every transfer its scaled twin, and
 * pictures that only exist at 1x (uploads, the CPU's) are replicated into it
 * (hires_util.frag). The wide target's copy is made only as wide as the
 * columns the wide target has used (wideExtent), and grows with them, by at
 * least 128 more columns at a time. */


/* The blur's layers' pixels per PS1 pixel at n copy pixels per PS1 pixel
 * (shaders/dof.comp): one up to 3x, then enough that a layer pixel is two or
 * three of the copy's, so a blur can start small and grow with depth
 * (at 9x: "needs to be a smooth gradual transition"; on the PS1's grid the
 * smallest blur was 1.5 PS1 pixels, cross-faded in over the sharp picture).
 * XG_DOF_SCALE=<s> sets it (1: the PS1's grid, as before). */
int dofScale(int n) {
    static int forced = -1;
    if (forced < 0) {
        long e = envInt("XG_DOF_SCALE", 0);
        forced = e > 0 ? (int)e : 0;
    }
    if (forced > 0) return forced;
    return n > 3 ? (n + 2) / 3 : 1;
}

int gvkHiScale(void) {
    return vk.hiN;
}

int gvkHiWideWidth(void) {
    return vk.hiWideW;
}
int gvkHiWideHeight(void) { return vk.hiWideH + (vk.hiWideH == vk.hiWideSplit ? vk.hiWideTailH : 0); }
int gvkHiWideSystem(void) { return vk.hiWideSystem; }

static int hiMaxDimension(void) {
    uint32_t d = vk.limits.maxImageDimension2D;
    uint32_t lim[4] = {vk.limits.maxFramebufferWidth, vk.limits.maxFramebufferHeight, vk.limits.maxViewportDimensions[0],
                       vk.limits.maxViewportDimensions[1]};
    for (int i = 0; i < 4; i++) {
        d = lim[i] < d ? lim[i] : d;
    }
    return (int)d;
}

void gvkHiLimits(int* maxDim, uint64_t* heapBytes) {
    *maxDim = hiMaxDimension();
    uint64_t heap = 0;
    for (uint32_t i = 0; i < vk.memProps.memoryHeapCount; i++) {
        if ((vk.memProps.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) && vk.memProps.memoryHeaps[i].size > heap) {
            heap = vk.memProps.memoryHeaps[i].size;
        }
    }
    *heapBytes = heap;
}

static int makeImage32(VkImage* image, int w, int h) {
    if (w <= 0 || h <= 0 || (uint32_t)w > vk.limits.maxImageDimension2D || (uint32_t)h > vk.limits.maxImageDimension2D) {
        return 0;
    }
    /* The hi-res copies are tileHiPass's attachments where the device reads
     * tile memory, including after growth or retirement. */
    VkImageUsageFlags usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                              VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                              (tileAny() ? VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT : 0) |
                              (vk.tileRoaa ? VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT : 0);
    if (makeStorageImage(image, VK_FORMAT_R32_UINT, usage, w, h) != VK_SUCCESS) {
        *image = VK_NULL_HANDLE;
        return 0;
    }
    return 1;
}

static int bindImage32(VkImage image, VkDeviceMemory memory, VkDeviceSize offset, VkImageView* view) {
    VkResult result = vkBindImageMemory(vk.device, image, memory, offset);
    VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = image;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = VK_FORMAT_R32_UINT;
    vi.subresourceRange = colorRange;
    if (result == VK_SUCCESS) result = vkCreateImageView(vk.device, &vi, NULL, view);
    if (result == VK_SUCCESS) return 1;
    if (result == VK_ERROR_DEVICE_LOST) deviceLost();
    *view = VK_NULL_HANDLE;
    return 0;
}

/* An R32_UINT storage image and its view; 0 when the selected heap
 * cannot hold it (nothing is left made). */
int createImage32Memory(VkImage* image, VkDeviceMemory* memory, VkImageView* view, int w, int h, int system) {
    *image = VK_NULL_HANDLE;
    *memory = VK_NULL_HANDLE;
    *view = VK_NULL_HANDLE;
    if (!makeImage32(image, w, h)) return 0;
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(vk.device, *image, &req);
    VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = findMemory(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0);
    if (system) {
        /* Cold immutable endpoints are copied once and sampled only at a
         * timeline edge. Keep their exact optimal-tiled image format while
         * leaving scarce device memory to the native and replay canvases.
         * Unified devices simply retain their normal device-local type. */
        for (int pass = 0; pass < 3; pass++) {
            VkMemoryPropertyFlags want = pass == 2 ? 0 : VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                (pass ? 0 : VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
            uint32_t found = UINT32_MAX;
            for (uint32_t i = 0; i < vk.memProps.memoryTypeCount; i++) {
                VkMemoryPropertyFlags flags = vk.memProps.memoryTypes[i].propertyFlags;
                if ((req.memoryTypeBits & (1u << i)) && !(flags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) &&
                    (flags & want) == want) { found = i; break; }
            }
            if (found != UINT32_MAX) { ai.memoryTypeIndex = found; break; }
        }
        /* Images are never host-mapped. A compatible GPU-only system type
         * is sufficient even when optimal images exclude HOST_VISIBLE. */
    }
    /* Workers can create private images. Only the game thread may touch
     * its vblank counters, including the switch that enables them. */
    uint64_t began = SDL_GetCurrentThreadID() == vk.thread && cpuTimingOn && cpuTimingFromEnv() ? SDL_GetTicksNS() : 0;
    VkResult allocationResult = vkAllocateMemory(vk.device, &ai, NULL, memory);
    if (began) cpuTimeVkCall(CPU_VK_ALLOC, began);
    if (allocationResult != VK_SUCCESS) {
        vkDestroyImage(vk.device, *image, NULL);
        *image = VK_NULL_HANDLE;
        *memory = VK_NULL_HANDLE;
        return 0;
    }
    if (bindImage32(*image, *memory, 0, view)) return 1;
    destroyImage(image, memory, view);
    return 0;
}

int createImage32(VkImage* image, VkDeviceMemory* memory, VkImageView* view, int w, int h) {
    return createImage32Memory(image,memory,view,w,h,0);
}

/* XG_TEST_NATIVE_IMAGE_SYSTEM=1 (orderedgputest): as if device memory were short. */
static int createNativeImage32(VkImage* image, VkDeviceMemory* memory, VkImageView* view, int w, int h) {
    if (!envTestFlag("XG_TEST_NATIVE_IMAGE_SYSTEM") && createImage32(image,memory,view,w,h)) return 1;
    if (!createImage32Memory(image,memory,view,w,h,1)) return 0;
    gpuLog("hires: %dx%d native storage in compatible system memory; retaining every enhanced pixel",w,h);
    return 2;
}

void destroyImage(VkImage* image, VkDeviceMemory* memory, VkImageView* view) {
    if (*view != VK_NULL_HANDLE) {
        if (vk.tileRoaa && SDL_GetCurrentThreadID() == vk.thread) roaaForgetView(*view);
        vkDestroyImageView(vk.device, *view, NULL);
    }
    if (*image != VK_NULL_HANDLE) {
        vkDestroyImage(vk.device, *image, NULL);
    }
    if (*memory != VK_NULL_HANDLE) {
        /* Only the game thread takes or drops images from the shared block.
         * Depth, scratch and capture strips may be replaced in any order. */
        if (SDL_GetCurrentThreadID() != vk.thread || *memory != vk.sceneBlock) {
            vkFreeMemory(vk.device, *memory, NULL);
        } else if (!--vk.sceneBlockUsers) {
            vkFreeMemory(vk.device, *memory, NULL);
            vk.sceneBlock = VK_NULL_HANDLE;
        }
    }
    *view = VK_NULL_HANDLE;
    *image = VK_NULL_HANDLE;
    *memory = VK_NULL_HANDLE;
}



/* The device idle, before something it may still be using is destroyed or
 * replaced: the presentation worker's queued pictures first (presentDrain),
 * then every queue; every frame context's fence has signalled after it.
 *   DEVICE_IDLE_FLUSH: the open recording is handed over first (its batch
 *     ended, submitted), so what it recorded is finished too; then the frame
 *     contexts' descriptor sets and the retired canvases are brought up to
 *     date. For a caller holding no command buffer of the open context.
 *   DEVICE_IDLE_SUBMITTED: only what was submitted. The caller goes on
 *     recording into the open context (the present pass under way, a shader
 *     preset's resources retired in mid-frame), so what is replaced must be
 *     something that recording does not use yet, and its sets stay as they
 *     are (rewriting a set it has bound would invalidate it). */
void deviceIdle(int how) {
    uint64_t began = cpuTimingOn && cpuTimingFromEnv() ? SDL_GetTicksNS() : 0;
    CPU_TIME_BEGIN(CPU_GPUWAIT);
    if (how == DEVICE_IDLE_FLUSH) {
        endBatch();
        submitFrame(NULL, NULL);
    }
    presentDrain();
    VkResult r = vkDeviceWaitIdle(vk.device);
    CPU_TIME_END(CPU_GPUWAIT);
    if (began) cpuTimeVkCall(CPU_VK_IDLE, began);
    if (r != VK_SUCCESS) {
        vkFailed(r, "vkDeviceWaitIdle(vk.device)", __FILE__, __LINE__);
    }
    for (int i = 0; i < FRAMES; i++) {
        vk.frames[i].submitted = 0; /* the open context was not submitted: 0 already */
    }
    if (how != DEVICE_IDLE_FLUSH) {
        return;
    }
    for (int i = 0; i < FRAMES; i++) {
        /* Images may be replaced after this wait. A driver can reuse the
         * numeric value of a destroyed image view. */
        if (vk.scene.state > 0) {
            memset(vk.frames[i].sceneViews, 0, sizeof(vk.frames[i].sceneViews));
            memset(vk.frames[i].sceneLightViews, 0, sizeof(vk.frames[i].sceneLightViews));
            memset(vk.frames[i].sceneLightPairViews, 0, sizeof(vk.frames[i].sceneLightPairViews));
        }
        if (vk.hiSetsStale & (1u << i)) writeHiSet(&vk.frames[i]);
    }
    vk.hiSetsStale = 0;
    hiFrameDone(-1); /* a replaced canvas: nothing uses it any more */
}


/* Only while idle: all recorded references have finished before replacing
 * this descriptor's source image, just like the display-copy descriptors. */
static void writeEffectSet(void) {
    VkDescriptorImageInfo image = {VK_NULL_HANDLE, vk.hiEffectView ? vk.hiEffectView : vk.dummy32View,
                                  VK_IMAGE_LAYOUT_GENERAL};
    VkWriteDescriptorSet w = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w.dstSet = vk.effectSet; w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE; w.pImageInfo = &image;
    vkUpdateDescriptorSets(vk.device, 1, &w, 0, NULL);
    image.imageView = vk.hiStashView ? vk.hiStashView : vk.dummy32View;
    w.dstSet = vk.hiStashSet;
    vkUpdateDescriptorSets(vk.device, 1, &w, 0, NULL);
}
static void writeHiSets(void) {
    for (int i = 0; i < FRAMES; i++) {
        writeHiSet(&vk.frames[i]);
    }
    vk.hiSetsStale = 0;
    writeEffectSet();
    interpolationSets();
}

/* A new image to GENERAL before its first use. */
void toGeneral(VkCommandBuffer cmd, VkImage image) {
    if (image != VK_NULL_HANDLE) {
        imageBarrier(cmd, image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_NONE, 0,
                     VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT);
    }
}

/* The caller orders this draw after earlier users of the same image. */
static void recordHiUtil(VkCommandBuffer cmd, const HiUtilConstants* u, int x, int y, int w, int h,
                         int tw, int th, int tail) {
    int q = gtStart(cmd, GT_HIUTIL);
    VkRenderingInfo ri = {.sType = VK_STRUCTURE_TYPE_RENDERING_INFO};
    ri.renderArea.offset.x = x;
    ri.renderArea.offset.y = y;
    ri.renderArea.extent.width = (uint32_t)w;
    ri.renderArea.extent.height = (uint32_t)h;
    ri.layerCount = 1;
    vkCmdBeginRendering(cmd, &ri);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vk.hiUtilPipeline);
    VkDescriptorSet sets[2] = {tail ? frame()->wideTailSet : frame()->set,
        u->target == 2 ? vk.widePictureSet : u->op == HI_OP_RESCALE ? vk.rescaleSet[u->target] :
        u->hiKind ? vk.hiStashSet : vk.effectSet};
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vk.hiLayout, 0, 2, sets, 0, NULL);
    VkViewport viewport = {0.0f, 0.0f, (float)tw, (float)th, 0.0f, 1.0f};
    VkRect2D scissor = {{x, y}, {(uint32_t)w, (uint32_t)h}};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
    vkCmdPushConstants(cmd, vk.hiLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(*u), u);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdEndRendering(cmd);
    gtStop(cmd, q);
    vk.needBarrier = 1;
}

/* One pass of hires_util.frag over (x, y, w, h), hi-res pixels of the target. */
static void hiUtil(const HiUtilConstants* u, int x, int y, int w, int h) {
    cpuResolveFlush();
    HiUtilConstants local;
    int tail = 0;
    if (u->target == 1 && vk.hiWideTail) {
        int split = vk.hiWideSplit * vk.hiN;
        if (y < split && y + h > split) {
            hiUtil(u, x, y, w, split - y);
            h -= split - y;
            y = split;
        }
        if (y >= split) {
            y -= split;
            local = *u;
            local.dst0[1] -= vk.hiWideSplit;
            u = &local;
            tail = 1;
        }
    }
    int tw = u->target == 2 ? vk.widePictureW : (u->target ? vk.hiWideW : VRAM_W) * vk.hiN;
    int th = u->target == 2 ? vk.widePictureH : (u->target ? vk.hiWideH : VRAM_H) * vk.hiN;
    if (tail) {
        tw = vk.hiWideTailW * vk.hiN;
        th = vk.hiWideTailH * vk.hiN;
    }
    if (x < 0) {
        w += x;
        x = 0;
    }
    if (y < 0) {
        h += y;
        y = 0;
    }
    w = x + w > tw ? tw - x : w;
    h = y + h > th ? th - y : h;
    if (w <= 0 || h <= 0) {
        return;
    }
    endBatch();
    VkCommandBuffer cmd = recording();
    barrierIfNeeded(cmd);
    if (hiTwin.live && u->target < 2 && !tail) {
        /* MOVE_UP writes and reads the rows below its rectangle too. */
        int rows = u->op == HI_OP_MOVE_UP ? u->src0[1] + u->src0[0] - y : h;
        hiTwinTransfer(u->op == HI_OP_BLIT && u->srcKind == 0 ? vk.hiVram : VK_NULL_HANDLE, u->src0[0], u->src0[1],
                       u->target ? vk.hiWide : vk.hiVram, x, y, w, rows);
    }
    recordHiUtil(cmd, u, x, y, w, h, tw, th, tail);
}

/* 1x rectangle r of the copy (target 0 VRAM, 1 the wide target) as N x N
 * blocks of a 1x image (srcKind 0 VRAM, 1 the wide target, 2 the scratch
 * image) from (sx, sy). */
static void hiReplicate(int target, int srcKind, VRect r, int sx, int sy) {
    int n = vk.hiN;
    if (n == 0 || (target == 1 && vk.hiWide == VK_NULL_HANDLE)) {
        return;
    }
    HiUtilConstants u = {0};
    u.n = n;
    u.op = HI_OP_REPLICATE;
    u.target = target;
    u.srcKind = srcKind;
    u.dst0[0] = r.x0;
    u.dst0[1] = r.y0;
    u.src0[0] = sx;
    u.src0[1] = sy;
    hiUtil(&u, r.x0 * n, r.y0 * n, (r.x1 - r.x0 + 1) * n, (r.y1 - r.y0 + 1) * n);
}

#define WIDE_PAGE_CHUNK 64
#define WIDE_CAPTURE_LOCAL_COLUMNS 64
enum {WIDE_PAGE_UNBOUND, WIDE_PAGE_BOUND, WIDE_PAGE_PENDING_LOCAL, WIDE_PAGE_PENDING_SYSTEM};
static struct WidePages {
    VkImage image;
    VkDeviceMemory *chunks, *coldChunks;
    unsigned char *pages;
    unsigned count, bound, chunkCount, coldBound, coldChunkCount;
    unsigned typeBits;
    VkDeviceSize alignment;
    int cols, pageW, pageH;
} widePages, rescalePages;

static void freeWidePages(struct WidePages* p) {
    for (unsigned i = 0; i < p->chunkCount; i++) vkFreeMemory(vk.device, p->chunks[i], NULL);
    for (unsigned i = 0; i < p->coldChunkCount; i++) vkFreeMemory(vk.device, p->coldChunks[i], NULL);
    free(p->coldChunks);
    free(p->chunks);
    free(p->pages);
    memset(p, 0, sizeof(*p));
}

/* The sparse source owns its bindings until the rescale finishes, or until
 * an allocation retry abandons the copy before it has been recorded. */
static void destroyReplacedCanvas(VkImage* image, VkDeviceMemory* memory, VkImageView* view) {
    int sparse = *image && *image == rescalePages.image;
    destroyImage(image, memory, view);
    if (sparse) freeWidePages(&rescalePages);
}

static void destroyHiWide(void) {
    destroyImage(&vk.hiWide, &vk.hiWideMemory, &vk.hiWideView);
    freeWidePages(&widePages);
}

/* Bind only new pages. Flush earlier accesses before updating the sparse
 * mappings, then finish the bind before replication or new draw commands. */
static int sparseWideBind(int initialize, int cold) {
    unsigned *bound = cold ? &widePages.coldBound : &widePages.bound;
    unsigned *chunks = cold ? &widePages.coldChunkCount : &widePages.chunkCount;
    VkDeviceMemory *arena = cold ? widePages.coldChunks : widePages.chunks;
    int pending = cold ? WIDE_PAGE_PENDING_SYSTEM : WIDE_PAGE_PENDING_LOCAL;
    unsigned count = 0;
    for (unsigned i = 0; i < widePages.count; i++) count += widePages.pages[i] == pending;
    if (!count) return 1;
    VkSparseImageMemoryBind *bindings = calloc(count, sizeof(*bindings));
    if (!bindings) return 0;
    unsigned needed = (*bound + count + WIDE_PAGE_CHUNK - 1) / WIDE_PAGE_CHUNK;
    for (; *chunks < needed; (*chunks)++) {
        VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                                   .allocationSize = widePages.alignment * WIDE_PAGE_CHUNK};
        VkResult result = VK_ERROR_OUT_OF_DEVICE_MEMORY;
        VkDeviceMemory *memory = &arena[*chunks];
        for (int pass = 0; pass < 2 && result != VK_SUCCESS; pass++) {
            int local = cold ? pass : 1-pass;
            for (unsigned i = 0; i < vk.memProps.memoryTypeCount; i++) {
                if (!(widePages.typeBits & (1u << i)) ||
                    !!(vk.memProps.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) != local) continue;
                ai.memoryTypeIndex = i;
                result = vkAllocateMemory(vk.device, &ai, NULL, memory);
                if (result == VK_SUCCESS) break;
            }
        }
        if (result != VK_SUCCESS) {
            free(bindings);
            return 0;
        }
    }
    unsigned at = 0;
    for (unsigned i = 0; i < widePages.count; i++) {
        if (widePages.pages[i] != pending) continue;
        unsigned slot = *bound + at;
        bindings[at++] = (VkSparseImageMemoryBind){
            .subresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0},
            .offset = {(i % widePages.cols) * widePages.pageW * vk.hiN,
                       (i / widePages.cols) * widePages.pageH * vk.hiN, 0},
            .extent = {widePages.pageW * vk.hiN, widePages.pageH * vk.hiN, 1},
            .memory = arena[slot / WIDE_PAGE_CHUNK],
            .memoryOffset = (slot % WIDE_PAGE_CHUNK) * widePages.alignment
        };
    }
    VkSparseImageMemoryBindInfo region = {widePages.image, count, bindings};
    VkBindSparseInfo bind = {.sType = VK_STRUCTURE_TYPE_BIND_SPARSE_INFO, .imageBindCount = 1, .pImageBinds = &region};
    deviceIdle(DEVICE_IDLE_FLUSH);
    VkResult result = vkQueueBindSparse(vk.queue, 1, &bind, VK_NULL_HANDLE);
    if (result != VK_SUCCESS) {
        free(bindings);
        return 0;
    }
    VK_CHECK(vkQueueWaitIdle(vk.queue));
    *bound += count;
    for (unsigned j = 0; j < count; j++) {
        int x = bindings[j].offset.x / vk.hiN, y = bindings[j].offset.y / vk.hiN;
        widePages.pages[y / widePages.pageH * widePages.cols + x / widePages.pageW] = WIDE_PAGE_BOUND;
        if (initialize) hiReplicate(1, 1, (VRect){x, y, x + widePages.pageW - 1, y + widePages.pageH - 1}, x, y);
    }
    gpuLog("hires: sparse wide %s backing %u pages (%.1f MiB), +%u", cold ? "cold" : "hot", *bound,
           (double)*chunks * WIDE_PAGE_CHUNK * widePages.alignment / 1048576.0, count);
    free(bindings);
    return 1;
}

void hiWideReserve(VRect r) {
    if (!widePages.pages || r.y1 < VRAM_H) return;
    if (r.x0 < 0) r.x0 = 0;
    if (r.y0 < VRAM_H) r.y0 = VRAM_H;
    if (r.x1 >= vk.hiWideW) r.x1 = vk.hiWideW - 1;
    if (r.y1 >= vk.hiWideH) r.y1 = vk.hiWideH - 1;
    if (r.x0 > r.x1 || r.y0 > r.y1) return;
    int needed = 0;
    for (int y = r.y0 / widePages.pageH; y <= r.y1 / widePages.pageH; y++) {
        for (int x = r.x0 / widePages.pageW; x <= r.x1 / widePages.pageW; x++) {
            unsigned idx = y * widePages.cols + x;
            if (widePages.pages[idx] == WIDE_PAGE_UNBOUND) {
                widePages.pages[idx] = WIDE_PAGE_PENDING_LOCAL;
                needed = 1;
            }
        }
    }
    if (needed && !sparseWideBind(1, 0)) hiWideExhausted(vk.hiN, vk.hiWideW, vk.hiWideH);
}

/* The save supplies native pixels for all capture rows. Nonzero pages
 * outside the usual small capture strips can be kept in system memory.
 * Strict sparse residency returns zero for the remaining untouched pages. */
static int sparseWideRestore(VRect r, const uint16_t *src, int pitch) {
    if (!widePages.pages || r.y1 < VRAM_H) return 1;
    int needed = 0;
    int first = r.y0 < VRAM_H ? VRAM_H : r.y0;
    for (int y = first; y <= r.y1; y++) {
        const uint16_t *row = src + (y - r.y0) * pitch;
        for (int x = r.x0; x <= r.x1; x++) {
            unsigned idx = y / widePages.pageH * widePages.cols + x / widePages.pageW;
            if (row[x - r.x0] && widePages.pages[idx] == WIDE_PAGE_UNBOUND) {
                widePages.pages[idx] = x < WIDE_SLOT_X + WIDE_CAPTURE_LOCAL_COLUMNS ?
                    WIDE_PAGE_PENDING_LOCAL : WIDE_PAGE_PENDING_SYSTEM;
                needed = 1;
            }
        }
    }
    return !needed || (sparseWideBind(0, 0) && sparseWideBind(0, 1));
}

static int sparseWideImage(int columns, VkImage *image, VkImageView *view) {
    int n = vk.hiN;
    VkImageCreateInfo ii = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .flags = VK_IMAGE_CREATE_SPARSE_BINDING_BIT | VK_IMAGE_CREATE_SPARSE_RESIDENCY_BIT,
        .imageType = VK_IMAGE_TYPE_2D, .format = VK_FORMAT_R32_UINT,
        .extent = {WIDE_W*n, WIDE_H*n, 1}, .mipLevels = 1, .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT};
    uint32_t formatCount = 0;
    vkGetPhysicalDeviceSparseImageFormatProperties(vk.physical, ii.format, ii.imageType, ii.samples,
                                                    ii.usage, ii.tiling, &formatCount, NULL);
    if (!formatCount || vkCreateImage(vk.device, &ii, NULL, image) != VK_SUCCESS) return 0;
    uint32_t count = 0;
    vkGetImageSparseMemoryRequirements(vk.device, *image, &count, NULL);
    if (count == 1) {
        VkSparseImageMemoryRequirements sparse;
        vkGetImageSparseMemoryRequirements(vk.device, *image, &count, &sparse);
        VkExtent3D block = sparse.formatProperties.imageGranularity;
        if (sparse.formatProperties.aspectMask == VK_IMAGE_ASPECT_COLOR_BIT && !sparse.imageMipTailSize &&
            block.width && block.height && block.width % n == 0 && block.height % n == 0 &&
            (WIDE_W*n) % block.width == 0 && (WIDE_H*n) % block.height == 0 &&
            (VRAM_H*n) % block.height == 0 && (WIDE_CAPTURE_LOCAL_COLUMNS*n) % block.width == 0) {
            VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                .image = *image, .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = ii.format, .subresourceRange = colorRange};
            if (vkCreateImageView(vk.device, &vi, NULL, view) == VK_SUCCESS) {
                VkMemoryRequirements req;
                vkGetImageMemoryRequirements(vk.device, *image, &req);
                widePages.typeBits = req.memoryTypeBits;
                widePages.alignment = req.alignment;
                widePages.pageW = block.width / n;
                widePages.pageH = block.height / n;
                widePages.cols = ii.extent.width / block.width;
                widePages.count = widePages.cols * (ii.extent.height / block.height);
                widePages.pages = calloc(widePages.count, 1);
                widePages.chunks = calloc((widePages.count + WIDE_PAGE_CHUNK - 1) / WIDE_PAGE_CHUNK,
                                          sizeof(*widePages.chunks));
                widePages.coldChunks = calloc((widePages.count + WIDE_PAGE_CHUNK - 1) / WIDE_PAGE_CHUNK, sizeof(*widePages.coldChunks));
                widePages.image = *image;
                if (widePages.pages && widePages.chunks && widePages.coldChunks) {
                    for (int y = 0; y < VRAM_H / widePages.pageH; y++) {
                        for (int x = 0; x < columns / widePages.pageW; x++)
                            widePages.pages[y * widePages.cols + x] = WIDE_PAGE_PENDING_LOCAL;
                    }
                    if (sparseWideBind(0, 0)) return 1;
                }
                vkDestroyImageView(vk.device, *view, NULL);
            }
        }
    }
    vkDestroyImage(vk.device, *image, NULL);
    freeWidePages(&widePages);
    return 0;
}

/* High scales can spend tens of milliseconds in a single allocation.
 * Use the gaps before the first display, capture and scene to make their
 * likely images. The worker only creates private, uninitialised objects.
 * The game thread owns layouts, descriptors and all allocation fallbacks. */
typedef struct {
    int w, h;
    VkImage image;
    VkDeviceMemory memory;
    VkImageView view;
    int layer; /* RGBA16F scratch, never interchangeable with R32_UINT */
} PendingImage;
enum { MAX_CANVASES = 4, STARTUP_IMAGES = 3, FIELD_WIDTH = 320, FIELD_HEIGHT = 224 };
static struct {
    SDL_Thread* thread;
    SDL_AtomicInt done, startupReady;
    int delay, frames, remaining, fieldWidth;
    VkImage recycle;
    PendingImage images[STARTUP_IMAGES + MAX_CANVASES + SCENE_LIGHT_IMAGES + SDL_arraysize(vk.scene.work)];
} ahead;

/* The smaller split pair leaves room for the scene even at moderate
 * pressure. Keep the usual trim threshold for unrelated guesses. */
static int captureHeapLimit(void) {
    return vk.hiCaptureWidth && vk.recycleWide && vk.hiN >= 10 ? 85 : HI_TRIM_HEAP_PERCENT;
}

/* At 16:9 the two depth images, move scratch and strips need 283136
 * pixels before alignment. Give the temporary 512x512 image one extra
 * band so its allocation can back all four. The padding is never drawn,
 * saved or copied, and the long-lived capture stays 512 columns wide. */
static int captureBaseRows(void) {
    return vk.hiCaptureWidth == 512 && vk.recycleWide && vk.hiN >= 10 ? VRAM_H + 64 : VRAM_H;
}

/* The retired block is already resident. Only give it up early at the
 * same pressure that prevents restoring scene depth to device memory. */
static int recycleHeapLimit(void) {
    return vk.splitCapture && vk.hiN >= 10 ? 92 : HI_TRIM_HEAP_PERCENT;
}

/* One block holds only optimal images or only buffers. Keep aligned,
 * disjoint ranges and intersect the permitted memory types as we go. */
typedef struct {
    VkDeviceSize size;
    uint32_t types;
} BlockLayout;

static int blockRange(BlockLayout* block, VkMemoryRequirements req, VkDeviceSize* offset) {
    block->types &= req.memoryTypeBits;
    if (!block->types || block->size > UINT64_MAX - (req.alignment - 1)) return 0;
    *offset = (block->size + req.alignment - 1) & ~(req.alignment - 1);
    if (req.size > UINT64_MAX - *offset) return 0;
    block->size = *offset + req.size;
    return 1;
}

static int blockImage(BlockLayout* block, VkImage image, VkDeviceSize* offset) {
    VkImageMemoryRequirementsInfo2 info = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_REQUIREMENTS_INFO_2,
                                           .image = image};
    VkMemoryDedicatedRequirements dedicated = {.sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_REQUIREMENTS};
    VkMemoryRequirements2 out = {.sType = VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2, .pNext = &dedicated};
    vkGetImageMemoryRequirements2(vk.device, &info, &out);
    return !dedicated.requiresDedicatedAllocation && blockRange(block, out.memoryRequirements, offset);
}

/* The old wide image is no longer in flight. Its device-local allocation
 * came from createImage32, so its size and type follow the same requirements.
 * Reuse it for disjoint images instead of making several driver allocations
 * that can stall submission even from another thread. Fall back to the usual
 * worker if the block is unsuitable, or we would strand over a quarter of it. */
static int recycleCapture(VkImage* image, VkDeviceMemory* memory, VkImageView* view) {
    if (!ahead.delay || *image != ahead.recycle || !*memory || vk.sceneBlock || !vkGetImageMemoryRequirements2)
        return 0;
    int fill = deviceHeapPercent(0);
    if (fill < 0 || fill >= recycleHeapLimit()) return 0;
    VkMemoryRequirements block;
    vkGetImageMemoryRequirements(vk.device, *image, &block);
    uint32_t type = findMemory(block.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0);
    BlockLayout layout = {.types = 1u << type};
    VkDeviceSize offsets[MAX_CANVASES];
    for (int i = 0; i < ahead.remaining; i++) {
        PendingImage* p = &ahead.images[i];
        if (!makeImage32(&p->image, p->w, p->h) || !blockImage(&layout, p->image, &offsets[i]) ||
            layout.size > block.size) goto fallback;
    }
    if (block.size - layout.size > block.size / 4) goto fallback;
    vk.sceneBlock = *memory;
    vk.sceneBlockUsers = ahead.remaining;
    *memory = VK_NULL_HANDLE;
    destroyImage(image, memory, view); /* no old binding survives into the new images */
    /* Count every owner before the first bind, so fallback releases the whole block. */
    for (int i = 0; i < ahead.remaining; i++) ahead.images[i].memory = vk.sceneBlock;
    for (int i = 0; i < ahead.remaining; i++) {
        PendingImage* p = &ahead.images[i];
        if (!bindImage32(p->image, p->memory, offsets[i], &p->view)) goto fallback;
    }
    ahead.delay = 0;
    gpuLog("hires: reused the retired canvas for %d scene images", ahead.remaining);
    return 1;
fallback:
    for (int i = 0; i < ahead.remaining; i++) {
        PendingImage* p = &ahead.images[i];
        destroyImage(&p->image, &p->memory, &p->view);
    }
    return 0;
}

static int SDLCALL imageAheadRun(void* arg) {
    /* Publish the first three images before doing any optional scene
     * work. From that point the game thread may consume them and change
     * remaining, so use the worker's original count throughout. */
    int count = ahead.remaining;
    for (int i = 0; i < count; i++) {
        if (arg && i == STARTUP_IMAGES) SDL_SetAtomicInt(&ahead.startupReady, 1);
        PendingImage* p = &ahead.images[i];
        if (p->layer) {
            if (!makeSceneLayer(p->w, p->h, 0, 0, &p->image, &p->memory, &p->view)) break;
        } else if (!createImage32(&p->image, &p->memory, &p->view, p->w, p->h)) break;
    }
    SDL_SetAtomicInt(&ahead.done, 1);
    return 0;
}

static int prepareAtScale(int n) {
    return n >= 8 || (vk.prepareScene && n >= 2);
}

static void prepareImages(const int sizes[][2], int count, VkImage recycle) {
    int n = vk.hiN;
    if (!prepareAtScale(n) || ahead.frames || count > MAX_CANVASES ||
        vk.hiVramSystem || vk.hiWideSystem || widePages.pages ||
        envTestInt("XG_TEST_HI_WIDE_GROW_FAIL", 0) || envTestFlag("XG_TEST_NATIVE_IMAGE_SYSTEM")) return;
    for (int i = 0; i < count; i++) {
        ahead.images[i] = (PendingImage){.w = sizes[i][0] * n, .h = sizes[i][1] * n};
    }
    ahead.recycle = vk.recycleWide && !vk.sceneBlock ? recycle : VK_NULL_HANDLE;
    ahead.remaining = count;
    ahead.fieldWidth = 0;
    ahead.frames = 300;
    /* Let the previous canvas retire before checking the budget. */
    ahead.delay = FRAMES + 1;
}

static void releasePreparedImages(void) {
    if (ahead.thread) SDL_WaitThread(ahead.thread, NULL);
    ahead.thread = NULL;
    for (int i = 0; i < (int)SDL_arraysize(ahead.images); i++) {
        PendingImage* p = &ahead.images[i];
        destroyImage(&p->image, &p->memory, &p->view);
    }
    ahead.delay = ahead.frames = ahead.remaining = 0;
}

static int captureRows(void) {
    return vk.hiWideSplit < WIDE_VIEW_Y ? vk.hiWideSplit : WIDE_VIEW_Y;
}

/* A whole capture predicts the wide scene rectangle. Only extend the
 * worker's allocation list when the original depth and move targets
 * already fit. The retired canvas can only back the R32_UINT group. */
static void prepareSceneLayers(VkDeviceSize bytes, int limit, int w, int h) {
    int count = ahead.remaining;
    if (!vk.scene.lightWork[0] && sceneLighting()) {
        for (int i = 0; i < SCENE_LIGHT_IMAGES; ++i) {
            int iw = sceneLightExtent(i, w), ih = sceneLightExtent(i, h);
            ahead.images[count++] = (PendingImage){.w = iw, .h = ih, .layer = 1};
        }
    }
    if (!vk.scene.work[0] && (sceneDof() || sceneTiltShift())) {
        int s = dofScale(vk.hiN);
        if (s <= vk.hiN) {
            for (int i = 0; i < (int)SDL_arraysize(vk.scene.work); ++i)
                ahead.images[count++] = (PendingImage){.w = w * s, .h = h * s, .layer = 1};
        }
    }
    if (count == ahead.remaining) return;
    for (int i = ahead.remaining; i < count; ++i)
        bytes += (VkDeviceSize)ahead.images[i].w * ahead.images[i].h * 8;
    int fill = deviceHeapPercent(bytes);
    if (fill >= 0 && fill < limit) ahead.remaining = count;
}

/* On Intel Xe, even worker allocations can hold the driver's object lock
 * across a copy or submit on the game thread. Use the quiet interval before
 * the first display for a normal 320x224 field too. Only a matching whole
 * capture renews this guess. The retired-canvas path has its own storage. */
static void prepareStartupField(VkDeviceSize bytes, int limit) {
    if (!vk.prepareScene || vk.recycleWide || (vk.scene.state < 0 && !gvkScenePreparing()) || vk.scene.depth[SCENE_NARROW] ||
        vk.scene.depth[SCENE_WIDE] || vk.hiScratch || !sceneWantsCopy()) return;
    int n = vk.hiN, wide = ahead.images[0].w / n;
    /* The common upward scroll no longer needs the move scratch. */
    int h = FIELD_HEIGHT * n;
    bytes += (VkDeviceSize)(FIELD_WIDTH + wide) * n * h * 4;
    int fill = deviceHeapPercent(bytes);
    if (fill < 0 || fill >= limit) return;
    ahead.fieldWidth = wide;
    ahead.images[ahead.remaining++] = (PendingImage){.w = FIELD_WIDTH * n, .h = h};
    ahead.images[ahead.remaining++] = (PendingImage){.w = wide * n, .h = h};
    prepareSceneLayers(bytes, limit, wide, FIELD_HEIGHT);
}

/* Collect at a frame boundary. Never wait for unfinished work during
 * play. Retire unused guesses after five seconds or on heap pressure. */
static void checkPreparedImages(void) {
    if (ahead.delay) {
        if (--ahead.delay) return;
        /* A blank vblank may submit nothing. Let hiFrameDone reclaim the
         * canvas after all three fences, even across a gap in recording.
         * Keep the usual expiry and never make a caller wait for a guess. */
        if (ahead.recycle) {
            for (int i = 0; i < (int)SDL_arraysize(vk.hiRetired); ++i) {
                if (vk.hiRetired[i].image != ahead.recycle) continue;
                if (--ahead.frames) ahead.delay = 1;
                else releasePreparedImages();
                return;
            }
        }
        VkDeviceSize bytes = 0;
        for (int i = 0; i < ahead.remaining; i++)
            bytes += (VkDeviceSize)ahead.images[i].w * ahead.images[i].h * 4;
        int fill = deviceHeapPercent(bytes);
        int limit = ahead.recycle ? HI_TRIM_HEAP_PERCENT : captureHeapLimit();
        if (fill >= 0 && fill < limit) {
            /* Only the startup pair (display strip, base canvas) precedes
             * the first wide image. On NVIDIA, allocating the taller canvas
             * during display copies can block vkCmdCopyImage even though the
             * allocation runs on a worker. Use the quiet startup interval
             * if all three fit, keeping the first two guesses otherwise. */
            if (vk.earlyCapture && !vk.hiWideW && ahead.remaining == 2 && captureRows() > VRAM_H) {
                int w = ahead.images[1].w, h = captureRows() * vk.hiN;
                int projected = deviceHeapPercent(bytes + (VkDeviceSize)w * h * 4);
                if (projected >= 0 && projected < limit) {
                    ahead.images[ahead.remaining++] = (PendingImage){.w = w, .h = h};
                    prepareStartupField(bytes + (VkDeviceSize)w * h * 4, limit);
                }
            } else if (vk.prepareScene && !ahead.recycle && ahead.remaining >= 3) {
                prepareSceneLayers(bytes, limit, ahead.images[1].w / vk.hiN, ahead.images[1].h / vk.hiN);
            }
            SDL_SetAtomicInt(&ahead.startupReady, 0);
            SDL_SetAtomicInt(&ahead.done, 0);
            ahead.thread = hostThreadCreate(imageAheadRun, "hires images", ahead.fieldWidth ? &ahead : NULL);
        }
        if (!ahead.thread) releasePreparedImages();
        return;
    }
    if (ahead.thread) {
        if (!SDL_GetAtomicInt(&ahead.done)) return;
        SDL_WaitThread(ahead.thread, NULL);
        ahead.thread = NULL;
    }
    /* A small fluctuation at the trim threshold can otherwise discard
     * all the recycled targets just before their first draw. */
    int limit = ahead.recycle && vk.sceneBlock ? recycleHeapLimit() : captureHeapLimit();
    if (!--ahead.frames || (ahead.frames % 60 == 0 && deviceHeapPercent(0) >= limit))
        releasePreparedImages();
}

static PendingImage* preparedImage(int w, int h, int layer) {
    if (!ahead.frames) return NULL;
    /* The worker owns the suffix until it finishes. Keep a predicted
     * field private until the actual capture confirms its dimensions. */
    if (ahead.thread && !SDL_GetAtomicInt(&ahead.startupReady)) return NULL;
    int count = ahead.thread || ahead.fieldWidth ? STARTUP_IMAGES : (int)SDL_arraysize(ahead.images);
    for (int i = 0; i < count; i++) {
        PendingImage* p = &ahead.images[i];
        if (p->image && p->w == w && p->h == h && p->layer == layer) return p;
    }
    return NULL;
}

VkImage hiPreparedCapture(int columns) {
    PendingImage* p = preparedImage(columns * vk.hiN, captureRows() * vk.hiN, 0);
    return p ? p->image : VK_NULL_HANDLE;
}

static int takePreparedImage(PendingImage* p, VkImage* image, VkDeviceMemory* memory, VkImageView* view) {
    if (!p) return 0;
    *image = p->image;
    *memory = p->memory;
    *view = p->view;
    gpuLog("hires: using a %dx%d image made ahead", p->w, p->h);
    *p = (PendingImage){0};
    if (!--ahead.remaining) ahead.frames = 0;
    return 1;
}

int takeSceneLayer(int w, int h, VkImage* image, VkDeviceMemory* memory, VkImageView* view) {
    return takePreparedImage(preparedImage(w, h, 1), image, memory, view);
}

static int takeImage32(VkImage* image, VkDeviceMemory* memory, VkImageView* view, int w, int h) {
    if (!ahead.frames) return 0;
    if (takePreparedImage(preparedImage(w, h, 0), image, memory, view)) return 1;
    if (ahead.thread) {
        ahead.frames = 1; /* too late, discard the result when it arrives */
        return 0;
    }
    releasePreparedImages(); /* size changed, or needed before the worker started */
    return 0;
}

int acquireImage32(VkImage* image, VkDeviceMemory* memory, VkImageView* view, int w, int h) {
    return takeImage32(image, memory, view, w, h) || createImage32(image, memory, view, w, h);
}

void gvkWidePictureReset(void) {
    vk.widePictureReady = 0;
}

/* The display-only strip has native coordinates after the capture slots.
 * Its enhanced copy stays separate so gaps between those slots and the
 * strip take no device memory. A failed allocation keeps the old path. */
int gvkWidePictureBegin(int w, int h) {
    int n = vk.hiN;
    if (!n || (vk.hiWideH >= WIDE_VIEW_Y + h && vk.hiWideW >= w)) return 0;
    w *= n;
    h *= n;
    if (!vk.widePicture || vk.widePictureW != w || vk.widePictureH != h) {
        VkImage image;
        VkDeviceMemory memory;
        VkImageView view;
        if (!acquireImage32(&image, &memory, &view, w, h) &&
            !createImage32Memory(&image, &memory, &view, w, h, 1)) return 0;
        if (vk.widePicture) deviceIdle(DEVICE_IDLE_FLUSH);
        destroyImage(&vk.widePicture, &vk.widePictureMemory, &vk.widePictureView);
        vk.widePicture = image;
        vk.widePictureMemory = memory;
        vk.widePictureView = view;
        vk.widePictureW = w;
        vk.widePictureH = h;
        VkDescriptorImageInfo info = {VK_NULL_HANDLE, view, VK_IMAGE_LAYOUT_GENERAL};
        VkWriteDescriptorSet write = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet = vk.widePictureSet;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        write.pImageInfo = &info;
        vkUpdateDescriptorSets(vk.device, 1, &write, 0, NULL);
        toGeneral(recording(), image);
        vk.needBarrier = 1;
        gpuLog("hires: compact wide display %dx%d", w, h);
    }
    vk.widePictureBuilding = 1;
    return 1;
}

void gvkWidePictureEnd(int x, int y, int w, int h, int margin) {
    vk.widePictureBuilding = 0;
    int n = vk.hiN;
    hiReplicate(2, 1, (VRect){0, 0, vk.widePictureW / n - 1, vk.widePictureH / n - 1}, 0, WIDE_VIEW_Y);
    if (w > 0 && h > 0)
        copyImage(vk.hiVram, x*n, y*n, vk.widePicture, margin*n, 0, w*n, h*n);
    vk.widePictureN = n;
    vk.widePictureReady = 1;
}

/* The copy of the wide target as wide as the columns used so far: made or
 * made wider (what it had is kept, the new columns come from the 1x one). */
static void interpolationColdSystem(void) {
    /* Native growth has priority over endpoint residency. Drain readers and
     * preserve each complete immutable image, including hidden enhanced bits.
     * New workspaces can prefer device memory again when there is room. */
    deviceIdle(DEVICE_IDLE_FLUSH);
    for (int i=0;i<INTERP_FRAMES;i++) {
        if (vk.interpolationSystem[i] || !vk.interpolationImage[i]) continue;
        VkImage image; VkDeviceMemory memory; VkImageView view;
        int w=vk.interpolationW*vk.interpolationN,h=vk.interpolationH*vk.interpolationN;
        if (!createImage32Memory(&image,&memory,&view,w,h,1)) continue;
        toGeneral(recording(),image);
        copyImage(vk.interpolationImage[i],0,0,image,0,0,w,h);
        deviceIdle(DEVICE_IDLE_FLUSH);
        destroyImage(&vk.interpolationImage[i],&vk.interpolationMemory[i],&vk.interpolationView[i]);
        vk.interpolationImage[i]=image; vk.interpolationMemory[i]=memory; vk.interpolationView[i]=view;
        vk.interpolationSystem[i]=1;
    }
    interpolationSets();
}

static int hiConfigure(int n, int color);
/* The allocated width must fit even when a caller supplies the scale
 * directly. After a memory failure at vk.hiFailN, use about half its
 * bytes per failure, so a heap that keeps failing reaches the exact
 * picture in a few steps. A 1x copy is the
 * precise-geometry mode, never an automatic stand-in for an upscale. */
static int hiScaleAllowed(int n) {
    if (n <= 0 || !gvkHiReady()) return 0; /* (no copy's pipelines: createHiPipelines) */
    int want = n;
    int width = (vk.wideExtent + 63) & ~63;
    int maxScale = hiMaxDimension() / (width > VRAM_W ? width : VRAM_W);
    if (n > maxScale) n = maxScale;
    while (vk.hiFailN && n > 0 && 2 * n * n > vk.hiFailN * vk.hiFailN) n--;
    return want >= 2 && n < 2 ? 0 : n;
}

/* Neither heap holds the grown wide copy. Memory pressure is not a
 * programmer error: degrade like an over-budget scale instead of aborting.
 * Upscaling is off for the rest of this vblank (callers recheck vk.hiN
 * after any growth), which hires.c sees as a new copy, so the next vblank
 * rebuilds it from the exact 1x picture at hiScaleAllowed(). */
static void hiWideExhausted(int n, int w, int h) {
    vk.hiFailN = n;
    if (vk.hiWide == VK_NULL_HANDLE) {
        /* Released for staging: no descriptor may name it while the
         * reconfiguration below flushes pending CPU resolves. */
        vk.hiWideW = vk.hiWideH = 0;
        hiTwinForget(); /* (both copies are made again from the 1x picture) */
        writeHiSets();
    }
    int next = hiScaleAllowed(n);
    if (next) gpuLog("hires: no room for the wide copy at %dx (%dx%d) in any heap; upscaling off, then at most %dx", n, w * n, h * n, next);
    else gpuLog("hires: no room for the wide copy at %dx (%dx%d) in any heap; upscaling off", n, w * n, h * n);
    hiConfigure(0, vk.hiColor);
}

/* The fullest device-local heap's use plus `extra` bytes, in percent of its
 * budget (VK_EXT_memory_budget: this process's use), or -1 without the
 * extension. XG_TEST_HI_HEAP_PERCENT=n fakes the fill for tests. */
int deviceHeapPercent(VkDeviceSize extra) {
    long fake = envTestInt("XG_TEST_HI_HEAP_PERCENT", -1);
    if (fake >= 0) return (int)fake;
    if (!vk.memoryBudget) return -1;
    VkPhysicalDeviceMemoryBudgetPropertiesEXT budget = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
    VkPhysicalDeviceMemoryProperties2 props = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2, .pNext = &budget};
    vkGetPhysicalDeviceMemoryProperties2(vk.physical, &props);
    int worst = -1;
    for (uint32_t i = 0; i < props.memoryProperties.memoryHeapCount; i++) {
        if (!(props.memoryProperties.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) || budget.heapBudget[i] == 0) continue;
        int p = (int)((budget.heapUsage[i] + extra) * 100 / budget.heapBudget[i]);
        if (p > worst) worst = p;
    }
    return worst;
}

/* The latest burst of canvas work that stalled the game thread (a trim, a
 * growth): hw.c asks whether a gap in its clock was one (gpuStallSince). */
static struct { uint64_t ns, end; } stall;
static void stallEnd(uint64_t began) {
    uint64_t now = SDL_GetTicksNS();
    if (began - stall.end > UINT64_C(1000000000)) stall.ns = 0;
    stall.ns += now - began;
    stall.end = now;
}
double gpuStallSince(uint64_t ns) { return stall.end >= ns ? (double)stall.ns * 1e-9 : 0; }

/* The cold image outlives its rows (xg-2fy.1). Allocating its ~0.4 GB of
 * system memory was most of a 12x trim (64-72 ms of 110 on an RTX 3070 Ti)
 * and waiting for its last copy and freeing it most of the regrowth after
 * (about 65 of 80 ms), three times that on a GPU shared with a stream
 * encoder, and the two recur minutes apart. With its rows back in the
 * canvas it waits as the spare, which the next trim takes when it is large
 * enough. It costs system memory only, never the device heap a trim relieves.
 * The copy that gave its rows back may still be running: the trim's barrier
 * orders its own copy into the spare after it, and a spare freed idles first. */
static void hiColdSpare(void) {
    if (vk.hiWideSpare != VK_NULL_HANDLE) { /* (not expected: one cold image at a time) */
        deviceIdle(DEVICE_IDLE_FLUSH);
        destroyImage(&vk.hiWideSpare, &vk.hiWideSpareMemory, &vk.hiWideSpareView);
    }
    vk.hiWideSpare = vk.hiWideCold; vk.hiWideSpareMemory = vk.hiWideColdMemory; vk.hiWideSpareView = vk.hiWideColdView;
    vk.hiWideSpareW = vk.hiWideColdPxW; vk.hiWideSpareH = vk.hiWideColdPxH;
    vk.hiWideCold = VK_NULL_HANDLE; vk.hiWideColdMemory = VK_NULL_HANDLE; vk.hiWideColdView = VK_NULL_HANDLE;
    vk.hiWideColdW = vk.hiWideColdH = vk.hiWideColdY = vk.hiWideColdPxW = vk.hiWideColdPxH = 0;
}

/* Prepare the first spare while the rows are quiet under heap pressure.
 * The StoreImage slots are separate: both are needed at the same scale,
 * before the first stash copy, regardless of any wide canvas resize. */
static ImageJob spareAhead, stashAhead, vramAhead, wideAhead;
static int resizeAhead, resizeRows; /* the scale being prepared, and the rows of its wide copy */

static int hiInitialWidth(void) {
    int ww = (vk.wideExtent + 63) & ~63;
    return ww > WIDE_W ? WIDE_W : ww;
}

/* The rows that fit into the wide copy's first image at scale n. */
static int hiSplitRows(int n) {
    int rows = hiMaxDimension() / n;
    return rows >= WIDE_H ? WIDE_H : rows / WIDE_SLOT_H * WIDE_SLOT_H;
}

/* The rows that a new wide copy at scale n starts with: the frame buffers',
 * and with a pack's pictures in it those of the captures that the game still
 * draws. The picture behind an open menu is one, and is captured only once.
 * On tight VRAM they stay behind and come from the native picture. */
static int hiInitialRows(int n) {
    if (n <= 0 || !vk.hiWide || (widePages.image && n != 1) || !vk.hiPack) return VRAM_H;
    int rows = vk.hiWideRecentH > vk.hiWideLastH ? vk.hiWideRecentH : vk.hiWideLastH, fit = hiSplitRows(n);
    if (rows > vk.hiWideH) rows = vk.hiWideH;
    rows = (rows + 63) & ~63;
    if (rows > fit) rows = fit;
    return rows > VRAM_H ? rows : VRAM_H;
}

/* The old images stay live while we make the new ones. A prepared set
 * already counts towards heap usage. Without a budget, keep the native
 * captures and leave the ordinary frame buffers to the allocation retry. */
static VkDeviceSize hiResizeBytes(int n, int rows) {
    return (VkDeviceSize)n * n * 4 *
        (VRAM_W * VRAM_H + hiInitialWidth() * rows + HI_STASH_W * HI_STASH_SLOTS * HI_STASH_H);
}

static int hiResizeFits(VkDeviceSize extra) {
    int fill = deviceHeapPercent(extra);
    return fill >= 0 && fill < HI_TRIM_HEAP_PERCENT;
}

static void cancelResize(void) {
    if (!resizeAhead) return; /* Leave startup jobs alone. */
    imageJobCancel(&vramAhead);
    imageJobCancel(&wideAhead);
    imageJobCancel(&stashAhead);
    resizeAhead = 0;
}

/* An Auto limit change has 30 vblanks to settle. Prepare at most one
 * replacement set. Keep the two live render targets device-local and
 * the StoreImage slots system-backed, just like synchronous allocation. */
void gvkHiPrepareScale(int n) {
    cancelResize();
    if (n < 2 || vk.hiN < 2 || n == vk.hiN || !gvkDeviceDiscrete() || vk.safeLevel ||
        vk.hiVramSystem || vk.hiWideSystem || vramAhead.thread || stashAhead.thread ||
        envTestFlag("XG_TEST_NATIVE_IMAGE_SYSTEM") || hiScaleAllowed(n) != n) return;
    int ww = hiInitialWidth(), rows = hiInitialRows(n);
    if (!hiResizeFits(hiResizeBytes(n, rows))) return;
    resizeAhead = n;
    resizeRows = rows;
    imageJobStartMemory(&vramAhead, "resize canvas", VRAM_W * n, VRAM_H * n, 0);
    imageJobStartMemory(&wideAhead, "resize wide", ww * n, rows * n, 0);
    imageJobStart(&stashAhead, "resize stash", HI_STASH_W * n, HI_STASH_SLOTS * HI_STASH_H * n);
}

/* Auto selects a scale only once the first picture arrives. On the UHD
 * 770 even small allocations can stall the thread in Xe for a refresh or more.
 * Predict only the usual small Auto canvases. At a fixed scale we
 * already know the size, so we can also start the larger 5x-8x copies
 * here. Neither path changes the scale chosen by hiresVBlank. */
static void prepareFirstCanvas(void) {
    if (!vk.mesaUhd770 || !vk.earlyCapture || !vk.window || envTestFlag("XG_TEST_NATIVE_IMAGE_SYSTEM")) return;
    int n = hiresStartupScale();
    if (!n) {
        int w, h;
        if (!SDL_GetWindowSizeInPixels(vk.window, &w, &h)) return;
        n = SDL_min(w / 320, h / 240);
        if (n > 4) return;
    }
    if (n < 2 || n > 8 || n > hiMaxDimension() / VRAM_W) return;
    int fill = deviceHeapPercent((VkDeviceSize)n * n * 4 *
        (VRAM_W * VRAM_H + HI_STASH_W * HI_STASH_SLOTS * HI_STASH_H));
    if (fill < 0 || fill >= captureHeapLimit()) return;
    imageJobStart(&vramAhead, "hires canvas", VRAM_W * n, VRAM_H * n);
    imageJobStart(&stashAhead, "hires stash", HI_STASH_W * n, HI_STASH_SLOTS * HI_STASH_H * n);
}

/* Mesa Xe grows its recording storage in 2 MiB steps. On the UHD 770 the
 * first busy frames hit three of those steps in draw/end commands, each
 * capable of blocking the game for hundreds of ms (xg-jwndy). Record and
 * discard small copies while the first canvas is being prepared. On this
 * driver 64 copies left one late allocation and 256 reserved an extra slab.
 * The 1x and offscreen paths record native uploads too (xg-mxsgz).
 * No copies reach the queue. The regular frame buffers stay untouched. */
static void prepareCommandStorage(void) {
    if (!vk.mesaUhd770 || !vk.retained) return;
    VkCommandBuffer cmd = vk.retained;
    VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                  .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    uint64_t start = SDL_GetTicksNS();
    if (vkBeginCommandBuffer(cmd, &bi) == VK_SUCCESS) {
        VkBufferImageCopy pixel = {.imageSubresource = colorLayers, .imageExtent = {1, 1, 1}};
        for (int x = 0; x < 128; x++) {
            pixel.imageOffset.x = x;
            vkCmdCopyBufferToImage(cmd, vk.frames[0].staging.buffer, vk.scratch, VK_IMAGE_LAYOUT_GENERAL, 1, &pixel);
        }
        if (vkEndCommandBuffer(cmd) == VK_SUCCESS && vkResetCommandBuffer(cmd, 0) == VK_SUCCESS) {
            gpuLog("vulkan: prepared command storage in %.1f ms", (double)(SDL_GetTicksNS() - start) / 1e6);
            return;
        }
    }
    /* The optional spare is still owned by the pool. Never swap a failed
     * recording into the frame rotation. */
    vk.retained = VK_NULL_HANDLE;
}

void hiSpareAhead(int w, int h) {
    if (spareAhead.thread || vk.hiWideSpare || vk.hiWideCold) return;
    imageJobStart(&spareAhead, "hires spare", w, h);
    if (spareAhead.thread) gpuLog("hires: preparing a %dx%d spare for inactive wide rows", w, h);
}

static void hiSpareCollect(void) {
    if (vk.hiWideSpare) {
        imageJobCancel(&spareAhead);
        return;
    }
    int w = spareAhead.w, h = spareAhead.h;
    if (!imageJobTake(&spareAhead, w, h, &vk.hiWideSpare, &vk.hiWideSpareMemory, &vk.hiWideSpareView)) return;
    vk.hiWideSpareW = w;
    vk.hiWideSpareH = h;
    gpuLog("hires: system memory for inactive wide rows made ahead (%dx%d)", w, h);
}

static void hiSpareFree(void) {
    imageJobCancel(&spareAhead);
    destroyImage(&vk.hiWideSpare, &vk.hiWideSpareMemory, &vk.hiWideSpareView);
    vk.hiWideSpareW = vk.hiWideSpareH = 0;
}

/* The spare as a cold image of at least *w x *h hi-res pixels (*w, *h: its
 * own extent then); one too small is freed. 0: none to take. */
static int hiSpareTake(VkImage* image, VkDeviceMemory* memory, VkImageView* view, int* w, int* h) {
    hiSpareCollect();
    if (vk.hiWideSpare == VK_NULL_HANDLE) return 0;
    if (vk.hiWideSpareW < *w || vk.hiWideSpareH < *h) {
        deviceIdle(DEVICE_IDLE_FLUSH);
        destroyImage(&vk.hiWideSpare, &vk.hiWideSpareMemory, &vk.hiWideSpareView);
        vk.hiWideSpareW = vk.hiWideSpareH = 0;
        return 0;
    }
    *image = vk.hiWideSpare; *memory = vk.hiWideSpareMemory; *view = vk.hiWideSpareView;
    *w = vk.hiWideSpareW; *h = vk.hiWideSpareH;
    vk.hiWideSpare = VK_NULL_HANDLE; vk.hiWideSpareMemory = VK_NULL_HANDLE; vk.hiWideSpareView = VK_NULL_HANDLE;
    vk.hiWideSpareW = vk.hiWideSpareH = 0;
    return 1;
}

/* A canvas replaced without idling the device, freed once no frame context
 * can use it (hiFrameDone). With every slot taken the device idles, which
 * frees them all. */
static void hiRetire(VkImage* image, VkDeviceMemory* memory, VkImageView* view) {
    int slots = (int)(sizeof(vk.hiRetired) / sizeof(vk.hiRetired[0])), i = 0;
    while (i < slots && vk.hiRetired[i].image != VK_NULL_HANDLE) i++;
    if (i == slots) {
        deviceIdle(DEVICE_IDLE_FLUSH);
        i = 0;
    }
    vk.hiRetired[i].image = *image; vk.hiRetired[i].memory = *memory; vk.hiRetired[i].view = *view;
    vk.hiRetired[i].pending = (1u << FRAMES) - 1;
    *image = VK_NULL_HANDLE; *memory = VK_NULL_HANDLE; *view = VK_NULL_HANDLE;
}

/* The old canvas and its descriptors stay live through the copy. The
 * next recording of each frame context picks up the replacement. */
static void hiCopyWideAndRetire(VkImage image, int w, int h) {
    toGeneral(recording(), image);
    fullBarrier(recording());
    copyImage(vk.hiWide, 0, 0, image, 0, 0, w, h);
    submitFrame(NULL, NULL);
    hiRetire(&vk.hiWide, &vk.hiWideMemory, &vk.hiWideView);
    vk.hiSetsStale = (1u << FRAMES) - 1;
    vk.needBarrier = 1;
}

/* The last slots can live in a second image to fit device limits or
 * avoid a large reallocation. Grow it independently, preserving enhanced bits
 * on both sides of the split. A strip-only allocation can start narrow. */
static void hiWideGrowTail(int w, int rows) {
    int n = vk.hiN, oldW = vk.hiWideTailW, oldH = vk.hiWideTailH;
    int h = (rows + 63) & ~63;
    if (h < oldH) h = oldH;
    if (!h || (oldW == w && oldH == h)) return;
    /* A capture fills the rest of its slot in several transfers. */
    if (h + vk.hiWideSplit <= WIDE_VIEW_Y) h = (h + WIDE_SLOT_H - 1) & ~(WIDE_SLOT_H - 1);
    VkImage image;
    VkDeviceMemory memory;
    VkImageView view;
    /* The first tail replaces only a dummy binding. Submit its users
     * and let each context pick up the new set after its own fence. */
    int first = !oldH && vk.hiCaptureWidth;
    if (!first) deviceIdle(DEVICE_IDLE_FLUSH);
    int prepared = first && w == WIDE_STRIP_W && takeImage32(&image, &memory, &view, w * n, h * n);
    if (!prepared && !createNativeImage32(&image, &memory, &view, w * n, h * n)) {
        hiWideExhausted(n, w, h);
        return;
    }
    if (first) endBatch();
    toGeneral(recording(), image);
    vk.needBarrier = 1;
    if (first) {
        submitFrame(NULL, NULL);
        vk.hiSetsStale = (1u << FRAMES) - 1;
    }
    if (oldH) {
        copyImage(vk.hiWideTail, 0, 0, image, 0, 0, oldW * n, oldH * n);
        deviceIdle(DEVICE_IDLE_FLUSH);
        destroyImage(&vk.hiWideTail, &vk.hiWideTailMemory, &vk.hiWideTailView);
    }
    vk.hiWideTail = image;
    vk.hiWideTailMemory = memory;
    vk.hiWideTailView = view;
    vk.hiWideTailW = w;
    vk.hiWideTailH = h;
    if (!first) writeHiSets();
    int y = vk.hiWideSplit;
    if (h > oldH) hiReplicate(1, 1, (VRect){0, y + oldH, w - 1, y + h - 1}, 0, y + oldH);
    if (oldH && w > oldW) hiReplicate(1, 1, (VRect){oldW, y, w - 1, y + oldH - 1}, oldW, y);
    gpuLog("hires: wide rows %d..%d in a second %dx%d image at %dx", y, y + h - 1, w * n, h * n, n);
}

/* The last two slots normally hold only a strip of tiles. Keep the
 * first two in place when the full startup set would exceed the trim
 * budget. Check again at first use if the early allocation fell through. */
static void planSplitCapture(int w) {
    int n = vk.hiN;
    /* A device may already split off the display rows. Only shorten
     * the first image if it would otherwise hold all four captures. */
    if (!w || !vk.splitCapture || n < 10 || vk.hiWideSplit < WIDE_VIEW_Y) return;
    VkDeviceSize pixel = (VkDeviceSize)n * n * 4;
    VkDeviceSize display = (VkDeviceSize)w * 240 * pixel;
    if (deviceHeapPercent(display + 640 * (WIDE_VIEW_Y + VRAM_H) * pixel) < HI_TRIM_HEAP_PERCENT) return;
    vk.hiWideSplit = WIDE_SLOT_Y + 2 * WIDE_SLOT_H;
    /* Include the wave's scratch margin. Only actual writes set wideExtent. */
    int columns = (w + (w - 320) / 2 + 63) & ~63;
    vk.hiCaptureWidth = columns < 640 ? columns : 640;
}

static void hiWideGrowBody(int rows);
static void hiWideGrow(int rows) {
    uint64_t began = SDL_GetTicksNS();
    if (!vk.hiWideW && vk.splitCapture && vk.hiN >= 10 && !vk.hiCaptureWidth &&
        (!hiPreparedCapture(640) || deviceHeapPercent(0) >= HI_TRIM_HEAP_PERCENT))
        planSplitCapture(wideStartupWidth());
    int oldW = vk.hiWideW, split = vk.hiWideSplit;
    if (rows > WIDE_H) rows = WIDE_H;
    hiWideGrowBody(rows > split ? split : rows);
    if (vk.hiN && (rows > split || (vk.hiWideTail && oldW != vk.hiWideW)))
        hiWideGrowTail(vk.hiWideW, rows > split ? rows - split : 0);
    stallEnd(began);
}
static void hiWideGrowBody(int rows) {
    int n = vk.hiN;
    int w = (vk.wideExtent + 63) & ~63;
    int required = w > vk.hiWideW ? w : vk.hiWideW;
    /* Growing reallocates the whole copy (about 0.6 GB at 12x) with the device idle: when the
     * used columns outgrow it, take 128 more for what comes next. A battle's start grew it
     * twice in one frame, 448 -> 512 -> 576 columns (a 60 ms stall,). */
    if (vk.hiWideW && w > vk.hiWideW) w += 128;
    /* Made at boot (the title), with room for a battle's wider pictures (576 columns at 16:9):
     * growing there is free, in a battle's first frame it is not. */
    else if (!vk.hiWideW && w < 640) {
        if (!vk.hiCaptureWidth) w = 640;
        else if (w < vk.hiCaptureWidth) w = vk.hiCaptureWidth;
    }
    w = w > WIDE_W ? WIDE_W : w;
    if (w < vk.hiWideW) w = vk.hiWideW;
    int h = (rows+63)&~63;
    if (h < vk.hiWideH) h = vk.hiWideH;
    if (h < VRAM_H) h = VRAM_H;
    if (h > WIDE_H) h = WIDE_H;
    if (n == 0 || (w <= vk.hiWideW && h <= vk.hiWideH)) {
        return;
    }
    int limit = hiMaxDimension();
    if (w * n > limit) w = required; /* shed the optional growth columns first */
    if (w * n > limit) {
        /* A wider mode can need a smaller scale. Let the next vblank
         * choose it from the new width without recording a heap failure. */
        gpuLog("hires: %d wide columns exceed the device limit at %dx; rescaling", w, n);
        hiConfigure(0, vk.hiColor);
        return;
    }
    if (widePages.pages) {
        deviceIdle(DEVICE_IDLE_FLUSH);
        int oldW = vk.hiWideW, oldH = vk.hiWideH;
        vk.hiWideW = w;
        vk.hiWideH = h;
        if (w > oldW) {
            for (int y = 0; y < VRAM_H / widePages.pageH; y++) {
                for (int x = oldW / widePages.pageW; x < w / widePages.pageW; x++)
                    widePages.pages[y * widePages.cols + x] = WIDE_PAGE_PENDING_LOCAL;
            }
            if (!sparseWideBind(1, 0)) {
                hiWideExhausted(n, w, h);
                return;
            }
            hiWideReserve((VRect){oldW, VRAM_H, w - 1, h - 1});
        }
        if (h > oldH && vk.hiN) hiWideReserve((VRect){0, oldH, w - 1, h - 1});
        return;
    }
    /* Unused columns are only a reserve for future draws. Keep that space
     * available for the render targets when the local heap is tight. */
    int slots = captureRows();
    /* A prepared capture already counts toward heap usage. */
    int ready = !vk.hiWideW && slots > h && hiPreparedCapture(w);
    int captureHeight = h > WIDE_VIEW_Y ? h : WIDE_VIEW_Y;
    if (required < w && (vk.hiWideW || !vk.hiCaptureWidth) &&
        deviceHeapPercent(ready ? 0 : (VkDeviceSize)w * captureHeight * n * n * 4) >= HI_TRIM_HEAP_PERCENT)
        w = required;
    deviceIdle(DEVICE_IDLE_FLUSH);
    int old = vk.hiWideW, oldH = vk.hiWideH;
    VkImage image;
    VkDeviceMemory memory;
    VkImageView view;
    HostBuffer saved = {0};
    VkBufferImageCopy copy = {0};
    copy.imageSubresource = colorLayers;
    copy.imageExtent = (VkExtent3D){(uint32_t)(old * n), (uint32_t)(oldH * n), 1};
    /* Deterministic pressure tests fail only the overlapping allocation
     * (1, or 2 through system memory); 3 also fails the allocation after
     * the old canvas is released, 4 its host staging copy. */
    int fail = old ? (int)envTestInt("XG_TEST_HI_WIDE_GROW_FAIL", 0) : 0;
    if (fail < 3 && envTestFlag("XG_TEST_NATIVE_IMAGE_SYSTEM")) fail = 2;
    int system = 0;
    int base = !old && h == VRAM_H && w == vk.hiCaptureWidth ? captureBaseRows() : h;
    int prepared = !old && !fail && takeImage32(&image, &memory, &view, w * n, base * n);
    int madeLocal = prepared;
    if (!madeLocal && !fail && base > h &&
        deviceHeapPercent((VkDeviceSize)w * (base + slots) * n * n * 4) < captureHeapLimit())
        madeLocal = createImage32(&image, &memory, &view, w * n, base * n);
    if (!madeLocal && !fail) madeLocal = createImage32(&image, &memory, &view, w * n, h * n);
    if (!madeLocal && !fail && required < w) {
        w = required;
        madeLocal = createImage32(&image, &memory, &view, w * n, h * n);
    }
    if (!madeLocal && !fail && gvkCompactPackCache())
        madeLocal = createImage32(&image, &memory, &view, w * n, h * n);
    /* If the old canvas already lives in RAM, another RAM allocation can
     * grow it directly. Under a recovered budget the local attempt above
     * returns it to VRAM. Neither needs a second staging copy. */
    if (!madeLocal && !fail && vk.hiWideSystem)
        system = createImage32Memory(&image, &memory, &view, w * n, h * n, 1);
    if (!madeLocal && !system) {
        if (!vk.hiWideSystem) interpolationColdSystem();
        /* Preserve every enhanced bit, including hidden capture rows.
         * Unlike another device image this cached host buffer does not
         * need the old and new canvases resident in VRAM together. */
        if (old && fail != 4 &&
            tryHostBufferMemory(&saved, (VkDeviceSize)old * oldH * n * n * 4,
                                VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, 1, 1)) {
            VkCommandBuffer cmd = recording();
            fullBarrier(cmd);
            vkCmdCopyImageToBuffer(cmd, vk.hiWide, VK_IMAGE_LAYOUT_GENERAL, saved.buffer, 1, &copy);
            vk.needBarrier = 1;
            deviceIdle(DEVICE_IDLE_FLUSH);
            destroyHiWide();
        }
        int made = old && !saved.buffer ? 0 : fail >= 3 ? 0 :
                   fail == 2 ? createImage32Memory(&image,&memory,&view,w*n,h*n,1) :
                               createNativeImage32(&image,&memory,&view,w*n,h*n);
        system = fail == 2 || made == 2;
        if (!made) {
            destroyHostBuffer(&saved);
            hiWideExhausted(n, w, h);
            return;
        }
        gpuLog("hires: wide copy growth via host staging, keeping %dx (%d -> %d columns)", n, old, w);
    }
    VkCommandBuffer cmd = recording();
    toGeneral(cmd, image);
    fullBarrier(cmd);
    if (saved.buffer != VK_NULL_HANDLE) {
        vkCmdCopyBufferToImage(cmd, saved.buffer, image, VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
    } else if (vk.hiWide != VK_NULL_HANDLE) {
        VkImageCopy c = {0};
        c.srcSubresource = colorLayers;
        c.dstSubresource = colorLayers;
        c.extent = copy.imageExtent;
        vkCmdCopyImage(cmd, vk.hiWide, VK_IMAGE_LAYOUT_GENERAL, image, VK_IMAGE_LAYOUT_GENERAL, 1, &c);
    }
    vk.needBarrier = 1;
    deviceIdle(DEVICE_IDLE_FLUSH);
    destroyHiWide();
    destroyHostBuffer(&saved);
    vk.hiWide = image;
    vk.hiWideMemory = memory;
    vk.hiWideView = view;
    vk.hiWideW = w; vk.hiWideH = h;
    vk.hiWideSystem = system;
    writeHiSets();
    if (w > old) hiReplicate(1,1,(VRect){old,0,w-1,h-1},old,0);
    if (h > oldH && old) hiReplicate(1,1,(VRect){0,oldH,old-1,h-1},0,oldH);
    if (vk.hiWideCold) {
        int rows = h < vk.hiWideColdH ? h : vk.hiWideColdH;
        int cols = w < vk.hiWideColdW ? w : vk.hiWideColdW;
        if (rows > oldH && oldH >= vk.hiWideColdY && cols) copyImage(vk.hiWideCold,0,(oldH-vk.hiWideColdY)*n,vk.hiWide,0,oldH*n,cols*n,(rows-oldH)*n);
        if (h >= vk.hiWideColdH) hiColdSpare(); /* every row back: kept for the next trim */
    }
    gpuLog("hires: wide target's copy %dx%d (%dx%d)",w,h,w*n,h*n);
    /* Only after the initial display and canvas both matched. */
    if (prepared && vk.widePicture && slots > h) {
        if (ready) {
            ahead.frames = 300; /* the confirmed display starts the usual capture window */
            return;
        }
        if (ahead.frames) releasePreparedImages(); /* optional third allocation failed */
        const int sizes[][2] = {{w, slots}};
        prepareImages(sizes, 1, VK_NULL_HANDLE);
    }
}

int hiWideToSystem(void) {
    if (!vk.hiWide || vk.hiWideSystem || widePages.pages) return 0;
    VkImage image; VkDeviceMemory memory; VkImageView view;
    int w=vk.hiWideW*vk.hiN,h=vk.hiWideH*vk.hiN;
    if (!createImage32Memory(&image,&memory,&view,w,h,1)) return 0;
    deviceIdle(DEVICE_IDLE_FLUSH);
    toGeneral(recording(),image);
    fullBarrier(recording());
    copyImage(vk.hiWide,0,0,image,0,0,w,h);
    deviceIdle(DEVICE_IDLE_FLUSH);
    destroyHiWide();
    vk.hiWide=image; vk.hiWideMemory=memory; vk.hiWideView=view; vk.hiWideSystem=1;
    writeHiSets();
    gpuLog("hires: native wide canvas moved to system memory, keeping %dx and all enhanced pixels",vk.hiN);
    return 1;
}

/* Column x1 of the wide target is about to be written. */
static void wideTouch(int x1) {
    if (x1 >= vk.wideExtent) {
        vk.wideExtent = x1 + 1 > WIDE_W ? WIDE_W : x1 + 1;
    }
    if (vk.hiN != 0 && vk.wideExtent > vk.hiWideW && !vk.widePictureBuilding) {
        hiWideGrow(vk.hiWideH);
    }
}

/* Rows never written at enhanced resolution contain only their native
 * replica. Materialize them before a write or read can need them. Existing
 * enhanced rows survive growth; restored native hidden rows initialize new
 * storage without becoming part of the saved GPU metadata. */
static void hiWideArea(int columns, int rows) {
    if (rows > vk.hiWideRecentH) vk.hiWideRecentH = rows;
    if (!vk.hiN || !vk.hiWideW) return;
    if (rows > gvkHiWideHeight() ||
        (rows > vk.hiWideSplit && columns > vk.hiWideTailW && vk.hiWideTailW < vk.hiWideW))
        hiWideGrow(rows);
}

void hiWideRows(int rows) {
    hiWideArea(vk.hiWideW, rows);
}

/* A succession of captures can otherwise reallocate and copy hundreds
 * of MiB several times in one frame. Reserve up to the last capture slot
 * in the first image only when both canvases fit comfortably together. */
static int hiGrowCaptureRows(int rows) {
    int n = vk.hiN, w = vk.hiWideW, oldH = vk.hiWideH;
    int h = captureRows();
    if (rows > h || widePages.pages || vk.hiWideCold || vk.hiWideSystem ||
        envTestInt("XG_TEST_HI_WIDE_GROW_FAIL", 0) || envTestFlag("XG_TEST_NATIVE_IMAGE_SYSTEM")) return 0;
    VkImage image;
    VkDeviceMemory memory;
    VkImageView view;
    int prepared = takeImage32(&image, &memory, &view, w * n, h * n);
    int fill = deviceHeapPercent(prepared ? 0 : (VkDeviceSize)w * h * n * n * 4);
    if (fill < 0 || fill >= captureHeapLimit()) {
        if (prepared) destroyImage(&image, &memory, &view);
        return 0;
    }
    if (!prepared && !createImage32(&image, &memory, &view, w * n, h * n)) return 0;
    endBatch();
    hiCopyWideAndRetire(image, w * n, oldH * n);
    vk.hiWide = image;
    vk.hiWideMemory = memory;
    vk.hiWideView = view;
    vk.hiWideH = h;
    hiReplicate(1, 1, (VRect){0, oldH, w - 1, h - 1}, 0, oldH);
    gpuLog("hires: wide target's copy %dx%d (%dx%d), capture slots", w, h, w * n, h * n);
    return 1;
}

void gvkPrepareWideCapture(int columns, int rows, int pictureW, int pictureH) {
    if (!vk.hiN || vk.widePictureBuilding || columns > vk.hiWideW || rows <= gvkHiWideHeight()) return;
    uint64_t began = SDL_GetTicksNS();
    /* The wave fills both remaining slots with narrow strips. At 12x
     * they need 18 MiB. Leave the other columns native until first use. */
    if (vk.hiCaptureWidth && vk.hiWideH == vk.hiWideSplit && !vk.hiWideTail &&
        rows <= WIDE_VIEW_Y && columns == WIDE_STRIP_W && pictureH == WIDE_STRIP_H) {
        hiWideGrowTail(columns, WIDE_VIEW_Y - vk.hiWideSplit);
        stallEnd(began);
        return;
    }
    VkImage previous = vk.hiWide;
    if (hiGrowCaptureRows(rows)) {
        stallEnd(began);
        /* A whole picture predicts the two depth targets and the minimum
         * scratch for overlapping moves. Ignore strips and partial tiles. */
        int wide = columns - WIDE_SLOT_X;
        if (pictureW && pictureH >= 192 && wide > pictureW && (vk.scene.state > 0 || gvkScenePreparing()) &&
            !vk.scene.depth[SCENE_NARROW] && !vk.scene.depth[SCENE_WIDE] && !vk.hiScratch) {
            if (ahead.frames && ahead.fieldWidth) {
                if (pictureW == FIELD_WIDTH && pictureH == FIELD_HEIGHT && wide == ahead.fieldWidth) {
                    ahead.fieldWidth = 0;
                    ahead.frames = 300;
                    return;
                }
                if (ahead.thread) {
                    ahead.frames = 1;
                    return;
                }
                releasePreparedImages();
            }
            const int sizes[][2] = {{pictureW, pictureH}, {wide, pictureH}, {320, 256},
                                    {WIDE_STRIP_W, WIDE_VIEW_Y - vk.hiWideSplit}};
            prepareImages(sizes, vk.hiCaptureWidth ? 4 : 3, previous);
        }
    } else hiWideRows(rows); /* only what this capture needs, with the usual allocation fallbacks */
}

/* A full state supplies every native capture row. Set up its enhanced
 * extent once, before the uploads, so the next field does not copy the
 * same canvas through a series of overlapping allocations. */
void gvkRestoreWideState(int columns, int rows) {
    int n = vk.hiN;
    hiTwinClose();
    if (n && columns > 0 && columns <= WIDE_W &&
        (rows > vk.hiWideSplit || vk.hiWideTail || ((columns + 63) & ~63) * n > hiMaxDimension())) {
        /* Both allocations will be refreshed by the native state strips. */
        gvkRestoreWideWidth(columns);
        hiWideRows(rows);
        return;
    }
    if (n && rows > vk.hiWideH && columns > 0 && columns <= WIDE_W) {
        int w = (columns + 63) & ~63;
        VkImage image;
        VkDeviceMemory memory;
        VkImageView view;
        int sparse = sparseWideSupported && n == 8 && vk.hiWideSplit == WIDE_H && rows == WIDE_VIEW_Y && !widePages.pages &&
                     vk.limits.maxImageDimension2D >= WIDE_W * 8;
        memory = VK_NULL_HANDLE;
        if (sparse) {
            deviceIdle(DEVICE_IDLE_FLUSH);
            while (gvkCompactPackCache()) {}
            sparse = sparseWideImage(w, &image, &view);
        }
        if (sparse || createImage32(&image, &memory, &view, w*n, rows*n)) {
            if (!sparse) deviceIdle(DEVICE_IDLE_FLUSH);
            /* A successful sparse allocation already owns its pages.
             * The replaced image was dense. */
            if (sparse) destroyImage(&vk.hiWide, &vk.hiWideMemory, &vk.hiWideView);
            else destroyHiWide();
            destroyImage(&vk.hiWideCold, &vk.hiWideColdMemory, &vk.hiWideColdView);
            vk.hiWideColdW = vk.hiWideColdH = vk.hiWideColdY = 0;
            vk.hiWideColdPxW = vk.hiWideColdPxH = 0;
            vk.hiWide = image;
            vk.hiWideMemory = memory;
            vk.hiWideView = view;
            vk.hiWideW = w;
            vk.hiWideH = rows;
            vk.hiWideSystem = 0;
            vk.hiWideRecentH = 0;
            vk.hiWideQuiet = vk.hiWideQuietH = vk.hiWideKept = 0;
            toGeneral(recording(), image);
            vk.needBarrier = 1;
            writeHiSets();
        }
    }
    gvkRestoreWideWidth(columns);
}

/* Keep inactive enhanced rows in an exact system-memory image. Their
 * native replica is insufficient: screen captures can carry coverage and
 * colour detail absent at 1x. At most one cold image is retained. Materialize
 * its remaining rows before replacing it, so repeated trims cannot lose an
 * earlier hidden region. All readers drain before image/view replacement. */
static void hiTrimWideBody(int rows);
void gvkHiTrimWide(int rows) {
    uint64_t began = SDL_GetTicksNS();
    hiTrimWideBody(rows);
    stallEnd(began);
}
/* Whether the inactive rows are worth their trim: the fullest device-local
 * heap at HI_TRIM_HEAP_PERCENT of its budget (deviceHeapPercent). Without
 * VK_EXT_memory_budget the answer is always yes, as before. percent: that
 * heap's, or -1 unknown. A heap with room keeps the rows resident: a trim
 * and the regrowth after it still cost the game thread a few milliseconds
 * each, and the GPU its copies (xg-2fy.1). */
int hiWidePressure(int* percent) {
    *percent = deviceHeapPercent(0);
    return *percent < 0 || *percent >= HI_TRIM_HEAP_PERCENT;
}
static void hiTrimWideBody(int rows) {
    int h=(rows+63)&~63;
    if (h<VRAM_H) h=VRAM_H;
    if (!vk.hiN || !vk.hiWide || h+256>vk.hiWideH || widePages.pages) return;
    for (int i = 0; i < HI_TWINS; i++) if (hiTwin.at[i].live && hiTwin.at[i].r.y1 + hiTwin.at[i].dy >= h) hiTwinEnd(recording(), &hiTwin.at[i]);
    if (vk.hiWideCold) hiWideGrow(vk.hiWideColdH);
    if (!vk.hiN) return; /* that growth turned upscaling off */
    int n=vk.hiN,w=vk.hiWideW,oldH=vk.hiWideH;
    VkImage cold,image; VkDeviceMemory coldMemory,memory; VkImageView coldView,view;
    /* Only the inactive rows go cold, in one device-to-host copy. The whole
     * canvas is 462 MB at 12x: copying all of it to system memory and the
     * kept rows back from there took 0.4-0.5 s of the game thread (xg-ody).
     * The image is the spare when there is one (hiColdSpare); a new one has
     * rows enough for any later trim of this canvas (they keep VRAM_H). */
    int coldW=w*n,coldH=(oldH-h)*n;
    if (!hiSpareTake(&cold,&coldMemory,&coldView,&coldW,&coldH)) {
        coldH=(oldH-VRAM_H)*n;
        if (!createImage32Memory(&cold,&coldMemory,&coldView,coldW,coldH,1)) {
            coldH=(oldH-h)*n;
            if (!createImage32Memory(&cold,&coldMemory,&coldView,coldW,coldH,1)) return;
        }
    }
    /* The canvas's pending draws, then its copies, in the current frame
     * context. */
    endBatch();
    toGeneral(recording(),cold);fullBarrier(recording());
    copyImage(vk.hiWide,0,h*n,cold,0,0,w*n,(oldH-h)*n);
    /* The kept rows: device to device beside the old canvas while there is
     * room; under pressure staged through system memory (a non-overlapping
     * retry), the stage serving as the canvas if the retry fails too.
     * Beside the old canvas nothing is waited for (xg-2fy.1): that context
     * goes to the queue with the copies and the canvas changes from the next
     * one on; the old one is retired (hiRetire) and each context's set is
     * rewritten when it records again (hiFrameDone). Waiting for the copies
     * and freeing the old canvas took 40 ms of the game thread at 12x on an
     * RTX 3070 Ti. */
    int made=createNativeImage32(&image,&memory,&view,w*n,h*n);
    int beside=made!=0;
    if (made) {
        hiCopyWideAndRetire(image, w*n, h*n);
    } else {
        VkImage kept; VkDeviceMemory keptMemory; VkImageView keptView;
        if (!createImage32Memory(&kept,&keptMemory,&keptView,w*n,h*n,1)) {
            deviceIdle(DEVICE_IDLE_FLUSH);destroyImage(&cold,&coldMemory,&coldView);return;
        }
        toGeneral(recording(),kept);fullBarrier(recording());
        copyImage(vk.hiWide,0,0,kept,0,0,w*n,h*n);deviceIdle(DEVICE_IDLE_FLUSH);
        destroyHiWide();
        made=createNativeImage32(&image,&memory,&view,w*n,h*n);
        if (made) {
            toGeneral(recording(),image);fullBarrier(recording());
            copyImage(kept,0,0,image,0,0,w*n,h*n);deviceIdle(DEVICE_IDLE_FLUSH);
            destroyImage(&kept,&keptMemory,&keptView);
        } else { image=kept;memory=keptMemory;view=keptView;made=2; }
    }
    vk.hiWide=image;vk.hiWideMemory=memory;vk.hiWideView=view;vk.hiWideH=h;vk.hiWideSystem=made==2;
    vk.hiWideCold=cold;vk.hiWideColdMemory=coldMemory;vk.hiWideColdView=coldView;
    vk.hiWideColdW=w;vk.hiWideColdH=oldH;vk.hiWideColdY=h;vk.hiWideColdPxW=coldW;vk.hiWideColdPxH=coldH;
    if (!beside) writeHiSets();
    gpuLog("hires: cached inactive wide rows %d..%d in system memory; retaining %dx detail",h,oldH-1,n);
}

/* Use the existing ten-window history, including any touches since the
 * last complete window. Never evict active rows, or rebuild a sparse,
 * split or already cold canvas for a pause. */
static int idleWideRows(void) {
    if (!vk.hiWideKept || !vk.hiN || !vk.hiWide || vk.hiWideSystem ||
        vk.hiWideCold || vk.hiWideTail || widePages.pages) return 0;
    int h = vk.hiWideQuietH > vk.hiWideRecentH ? vk.hiWideQuietH : vk.hiWideRecentH;
    h = (h + 63) & ~63;
    if (h < VRAM_H) h = VRAM_H;
    return h + 256 <= vk.hiWideH ? h : 0;
}

static void trimIdleRows(int rows, int paused) {
    gvkHiTrimWide(rows);
    if (paused) deviceIdle(DEVICE_IDLE_FLUSH); /* no more frames to retire the old canvas */
    vk.hiWideQuiet = vk.hiWideQuietH = vk.hiWideKept = 0;
}

/* The game may keep drawing on a different desktop. Leave at least
 * twice the live texture data and the usual 64 MiB startup floor, and
 * leave the working set and all interpolation history on the GPU. */
void gvkTrimHidden(void) {
    if (!vk.hiddenPackTrimmed && vk.resBuf && !vk.resReturnWords &&
        vk.resCapWords >= (128u << 20) / sizeof(uint32_t) && vk.resTopWords <= vk.resCapWords / 4) {
        vk.hiddenPackTrimmed = 1;
        deviceIdle(DEVICE_IDLE_FLUSH);
        gvkCompactPackCache();
    }
    int rows = idleWideRows();
    if (rows && !vk.hiddenRowsTrimmed) {
        vk.hiddenRowsTrimmed = 1;
        trimIdleRows(rows, 0);
    }
}

void gpuPauseMemory(int paused, int menu) {
    if (!vk.device || __atomic_load_n(&vk.lost, __ATOMIC_ACQUIRE)) return;
    if (!paused && !vk.resReturnWords) return;
    uint64_t start = SDL_GetTicksNS();
    cpuResolveFlush();
    deviceIdle(DEVICE_IDLE_FLUSH);
    if (paused) {
        if (menu && vk.interpolationPool) {
            interpolationReleaseImages();
            interpolationSets();
        }
        if (vk.resBuf && !vk.resReturnWords) {
            /* Keep the live prefix, rounded up to 16 MiB. Menu rendering
             * can still use the buffer. A growth during Extras moves it
             * back itself. Restore before unpausing, not in the first draw. */
            const uint32_t block = (16u << 20) / sizeof(uint32_t);
            uint32_t words = vk.resTopWords ? ((vk.resTopWords - 1) / block + 1) * block : block;
            uint32_t original = vk.resCapWords;
            if (resMove(words < original ? words : original, 1)) vk.resReturnWords = original;
        }
        int rows = idleWideRows();
        if (rows) trimIdleRows(rows, 1);
    } else {
        /* If another app took the space, try a smaller local allocation.
         * Even if both fail, the system copy remains a usable GPU buffer. */
        if (resMove(vk.resReturnWords, 0) ||
            (vk.resCapWords < vk.resReturnWords && resMove(vk.resCapWords, 0))) vk.resReturnWords = 0;
    }
    gpuLog("vulkan: %s, pack cache %u MiB in %s memory (%.1f ms)",
           paused ? "long pause" : "resume", vk.resCapWords / 262144u,
           vk.resReturnWords ? "system" : "device", (double)(SDL_GetTicksNS() - start) * 1e-6);
}

/* The scratch image for overlapping moves, at least w x h hi-res pixels. */
int hiScratchFor(int w, int h) {
    if (w <= vk.hiScratchW && h <= vk.hiScratchH) {
        return 1;
    }
    int n = vk.hiN;
    w = w > vk.hiScratchW ? w : vk.hiScratchW;
    h = h > vk.hiScratchH ? h : vk.hiScratchH;
    w = w > 320 * n ? w : 320 * n;
    h = h > 256 * n ? h : 256 * n;
    /* First use replaces a dummy view. With no replay sets in use each
     * frame can pick it up on its own fence, just like the wide canvas. */
    int first = !vk.hiScratch && !vk.interpolationCache;
    if (first) {
        endBatch();
        submitFrame(NULL, NULL);
    } else deviceIdle(DEVICE_IDLE_FLUSH);
    destroyImage(&vk.hiScratch, &vk.hiScratchMemory, &vk.hiScratchView);
    vk.hiScratchW = vk.hiScratchH = 0;
    int ok = 0;
    if (!envTestFlag("XG_TEST_NATIVE_IMAGE_SYSTEM")) {
        ok = acquireImage32(&vk.hiScratch, &vk.hiScratchMemory, &vk.hiScratchView, w, h);
        if (!ok && gvkCompactPackCache())
            ok = createImage32(&vk.hiScratch, &vk.hiScratchMemory, &vk.hiScratchView, w, h);
    }
    if (!ok) ok = createNativeImage32(&vk.hiScratch, &vk.hiScratchMemory, &vk.hiScratchView, w, h);
    vk.hiScratchSystem = ok == 2;
    if (ok) {
        vk.hiScratchW = w;
        vk.hiScratchH = h;
        if (first) vk.hiSetsStale = (1u << FRAMES) - 1;
        toGeneral(recording(), vk.hiScratch);
        vk.needBarrier = 1;
    } else {
        gpuWarnOnce("hiscratch", "hires: no room for a %dx%d scratch image: overlapping moves stay 1x", w, h);
    }
    if (!first) writeHiSets();
    return ok;
}

/* Preserve the live canvas and feedback pixels when a temporarily full heap
 * can take them again. One image per retry bounds the transfer burst. */
static int hiRestoreImage(VkImage* image, VkDeviceMemory* memory, VkImageView* view, int w, int h) {
    if (deviceHeapPercent((VkDeviceSize)w * h * 4) >= 92) return 0;
    VkImage local;
    VkDeviceMemory localMemory;
    VkImageView localView;
    if (!createImage32(&local, &localMemory, &localView, w, h)) return 0;
    uint64_t began = SDL_GetTicksNS();
    toGeneral(recording(), local);
    vk.needBarrier = 1;
    copyImage(*image, 0, 0, local, 0, 0, w, h);
    deviceIdle(DEVICE_IDLE_FLUSH);
    destroyImage(image, memory, view);
    *image = local;
    *memory = localMemory;
    *view = localView;
    writeHiSets();
    stallEnd(began);
    gpuLog("hires: %dx%d native storage returned to device memory", w, h);
    return 1;
}

void hiRecoverImages(void) {
    if (ahead.frames) checkPreparedImages();
    if (!vk.hiN || !(vk.hiVramSystem || vk.hiWideSystem || vk.hiScratchSystem) ||
        envTestFlag("XG_TEST_NATIVE_IMAGE_SYSTEM") || envTestInt("XG_TEST_HI_WIDE_GROW_FAIL", 0) ||
        envTestFlag("XG_TEST_INTERPOLATION_SPILL")) return;
    uint64_t now = SDL_GetTicksNS();
    if (now < vk.hiResidencyRetryNs) return;
    vk.hiResidencyRetryNs = now + UINT64_C(2000000000);
    int n = vk.hiN;
    if (vk.hiVramSystem && hiRestoreImage(&vk.hiVram, &vk.hiVramMemory, &vk.hiVramView, VRAM_W*n, VRAM_H*n))
        vk.hiVramSystem = 0;
    else if (vk.hiWideSystem && hiRestoreImage(&vk.hiWide, &vk.hiWideMemory, &vk.hiWideView, vk.hiWideW*n, vk.hiWideH*n))
        vk.hiWideSystem = 0;
    else if (vk.hiScratchSystem && hiRestoreImage(&vk.hiScratch, &vk.hiScratchMemory, &vk.hiScratchView, vk.hiScratchW, vk.hiScratchH))
        vk.hiScratchSystem = 0;
}


void gvkHiEffectReset(void) { vk.hiEffectValid = 0; }

/* Retain the narrow and wide captures side by side. Lazy, bounded storage:
 * at most (320 + 896) x 218 x N^2 RGBA pixels, no readback or state chunks. */
int gvkHiEffectCapture(VRect narrow, const VRect* wide) {
    int n=vk.hiN, w=narrow.x1-narrow.x0+1, h=narrow.y1-narrow.y0+1;
    int ww=wide ? wide->x1-wide->x0+1 : 0;
    vk.hiEffectValid=0;
    if (n<=1 || w!=320 || h!=218 || ww<0 || ww>896 ||
        (wide && wide->y1-wide->y0+1!=h)) return 0;
    if ((w+ww)*n>vk.hiEffectW || h*n>vk.hiEffectH) {
        deviceIdle(DEVICE_IDLE_FLUSH);
        destroyImage(&vk.hiEffect,&vk.hiEffectMemory,&vk.hiEffectView);
        vk.hiEffectW=vk.hiEffectH=0;
        if (!createImage32(&vk.hiEffect,&vk.hiEffectMemory,&vk.hiEffectView,(w+ww)*n,h*n)) {
            writeHiSets();
            gpuWarnOnce("hieffect","hires: no room for the pause effect; using native pixels");
            return 0;
        }
        vk.hiEffectW=(w+ww)*n; vk.hiEffectH=h*n;
        toGeneral(recording(),vk.hiEffect); vk.needBarrier=1;
        writeHiSets();
    }
    copyImage(vk.hiVram,narrow.x0*n,narrow.y0*n,vk.hiEffect,0,0,w*n,h*n);
    if (wide) hiWideRows(wide->y1+1);
    if (vk.hiN!=n) return 0; /* growth under memory pressure turned upscaling off */
    if (wide) copyImage(vk.hiWide,wide->x0*n,wide->y0*n,vk.hiEffect,w*n,0,ww*n,h*n);
    vk.hiEffectWidth[0]=w; vk.hiEffectWidth[1]=ww; vk.hiEffectHeight=h;
    vk.hiEffectValid=1;
    return 1;
}

int gvkHiEffectBlur(int target,VRect dst,int narrowCentre) {
    int n=vk.hiN, w=dst.x1-dst.x0+1, h=dst.y1-dst.y0+1;
    if (!vk.hiEffectValid || target<0 || target>1 || w!=vk.hiEffectWidth[target] ||
        h!=vk.hiEffectHeight || n<=1) return 0;
    if (target) {
        hiWideRows(dst.y1 + 1);
        hiWideReserve(dst);
    }
    if (vk.hiN!=n || !vk.hiEffectValid) return 0; /* growth turned upscaling off */
    int sx=target ? vk.hiEffectWidth[0]*n : 0;
    HiUtilConstants u={0}; u.n=n; u.op=HI_OP_BLUR; u.target=target;
    u.dst0[0]=dst.x0; u.dst0[1]=dst.y0; u.src0[0]=sx;
    u.ref0[0]=w; u.ref0[1]=h;
    u.flags=target && narrowCentre>=0; u.hi0[0]=narrowCentre*n;
    hiUtil(&u,dst.x0*n,dst.y0*n,w*n,h*n);
    copyImage(target ? vk.hiWide : vk.hiVram,dst.x0*n,dst.y0*n,vk.hiEffect,sx,0,w*n,h*n);
    return 1;
}

int gvkHiVramPreserved(void) {
    return vk.hiVramPreserved;
}

int gvkHiConfigure(int n, int color) {
    /* An explicit switch to the exact picture (Shift+F4, a 1x choice, a
     * smaller window) retries every scale; anything else stays below one
     * whose wide copy could not grow (hiWideExhausted). */
    if (n == 0 && vk.hiN != 0) vk.hiFailN = 0;
    return hiConfigure(hiScaleAllowed(n), color);
}

/* Update only an unused set. Each rescale source retains its own
 * descriptor until the frame contexts have finished the old scale. */
static void bindHiSource(VkDescriptorSet set, VkImageView view) {
    VkDescriptorImageInfo image = {VK_NULL_HANDLE, view, VK_IMAGE_LAYOUT_GENERAL};
    VkWriteDescriptorSet w = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w.dstSet = set;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    w.pImageInfo = &image;
    vkUpdateDescriptorSets(vk.device, 1, &w, 0, NULL);
}

/* A ready set of ordinary canvases can replace the current one in
 * queue order. A previous resize must have retired (including its
 * source descriptors). Split, sparse and trimmed images use the full
 * teardown, as do partial allocations and changes of width. */
static int resizeReady(int n, int rows) {
    if (!resizeAhead || resizeAhead != n || vk.hiSetsStale || widePages.image ||
        vk.hiWideCold || vk.hiWideTail || vk.hiWideSpare || spareAhead.thread || rows != resizeRows) return 0;
    for (int i = 0; i < (int)SDL_arraysize(vk.hiRetired); ++i)
        if (vk.hiRetired[i].image) return 0;
    int ww = hiInitialWidth();
    return imageJobReady(&vramAhead, VRAM_W * n, VRAM_H * n) &&
           (!ww || imageJobReady(&wideAhead, ww * n, resizeRows * n)) &&
           imageJobReady(&stashAhead, HI_STASH_W * n, HI_STASH_SLOTS * HI_STASH_H * n);
}

static int hiConfigure(int n, int color) {
    cpuResolveFlush();
    int oldColor = vk.hiColor;
    if (vk.hiColor != color) gvkHiEffectReset();
    vk.hiColor = color;
    if (vk.device == VK_NULL_HANDLE) return vk.hiN;
    uint64_t pack = n > 0 ? textureVisiblePack() : 0;
    if (n > 0 && vk.hiPack && vk.hiPack != pack) {
        /* A pack was hidden, removed or replaced. Even during Auto's settling
         * interval a menu may still be reading its one-time capture. */
        cancelResize();
        hiresForgetDetail();
        vk.hiWideRecentH = vk.hiWideLastH = 0;
        if (n == vk.hiN) {
            vramFlushCpuWrites((VRect){0, 0, VRAM_W - 1, VRAM_H - 1});
            gvkWidePictureReset();
            gvkHiRefill();
        }
    }
    vk.hiPack = pack;
    if (n == vk.hiN) return vk.hiN;
    /* Auto remains at zero during blank startup frames. Only a real
     * scale choice can invalidate the prepared images. */
    if (resizeAhead && n != resizeAhead) cancelResize();
    if (vramAhead.thread && vramAhead.w != VRAM_W * n) imageJobCancel(&vramAhead);
    if (stashAhead.thread && stashAhead.w != HI_STASH_W * n) imageJobCancel(&stashAhead);
    int oldN = vk.hiN;
    hiTwinClose(); /* the old copies are read below, then made again */
    vk.hiVramPreserved = 0;
    vramFlushCpuWrites((VRect){0,0,VRAM_W-1,VRAM_H-1});
    gvkGpuTimeReset();
    gvkHiEffectReset();
    int rows = hiInitialRows(n);
    int queued = resizeReady(n, rows);
    if (resizeAhead && !hiResizeFits(0)) {
        cancelResize();
        queued = 0;
    }
    if (!queued && rows > VRAM_H) {
        cancelResize(); /* do not count a partial set twice */
        if (!hiResizeFits(hiResizeBytes(n, rows))) rows = VRAM_H;
    }
    if (queued) {
        /* The scratch images are sized on demand. Leave them and their
         * descriptors intact while the old frame finishes. */
        endBatch();
        submitFrame(NULL, NULL);
    } else {
        deviceIdle(DEVICE_IDLE_FLUSH);
        destroyImage(&vk.direct.priorityImage, &vk.direct.priorityMemory, &vk.direct.priorityView);
        vk.direct.priorityW = vk.direct.priorityH = 0;
        destroyImage(&vk.hiEffect,&vk.hiEffectMemory,&vk.hiEffectView);
        vk.hiEffectW=vk.hiEffectH=0;
    }
    vk.direct.priorityRefused = 0;
    /* Keep the previous hi-res VRAM and wide target while changing
     * between scales > 1 when it has drawn detail, so static HD screens (e.g.
     * boot logo during Auto's initial scale settle or window resize) resample
     * smoothly instead of snapping back to 1x replicated pixels. With a pack's
     * pictures in it, do so from and to a copy at 1x too: VRAM holds the game's
     * own, which would show until both frame buffers are drawn again. On tight
     * VRAM, drop them and retry. */
    VkImage oldHiVram = VK_NULL_HANDLE, oldHiWide = VK_NULL_HANDLE;
    VkDeviceMemory oldHiVramMemory = VK_NULL_HANDLE, oldHiWideMemory = VK_NULL_HANDLE;
    VkImageView oldHiVramView = VK_NULL_HANDLE, oldHiWideView = VK_NULL_HANDLE;
    int oldWideW = 0, oldWideH = 0;
    int keepHi = ((oldN > 1 && n > 1) || (oldN > 0 && n > 0 && pack)) && oldColor == color &&
                 vk.hiVram != VK_NULL_HANDLE && hiresHasDetail((VRect){0, 0, VRAM_W - 1, VRAM_H - 1});
    if (keepHi) {
        oldHiVram = vk.hiVram;
        oldHiVramMemory = vk.hiVramMemory;
        oldHiVramView = vk.hiVramView;
        vk.hiVram = VK_NULL_HANDLE;
        vk.hiVramMemory = VK_NULL_HANDLE;
        vk.hiVramView = VK_NULL_HANDLE;
    } else if (queued) {
        hiRetire(&vk.hiVram, &vk.hiVramMemory, &vk.hiVramView);
    } else {
        destroyImage(&vk.hiVram, &vk.hiVramMemory, &vk.hiVramView);
    }
    if (!queued) destroyImage(&vk.widePicture, &vk.widePictureMemory, &vk.widePictureView);
    gvkWidePictureReset();
    /* A state can restore zero columns while a frame still refers to the old
     * wide image. With no destination it retires with that frame. */
    if (keepHi && hiInitialWidth() && vk.hiWide && vk.hiWideW > 0 && vk.hiWideH > 0 &&
        (!widePages.image || (n == 1 && hiResizeFits(hiResizeBytes(n, rows))))) {
        if (widePages.image) {
            /* Only the small 1x destination. Reuse the existing bindings, including
             * strict zero reads from untouched pages. Both creating a sparse image
             * and replacing one wait for all older frames, so one source suffices. */
            rescalePages = widePages;
            widePages = (struct WidePages){0};
        }
        oldHiWide = vk.hiWide;
        oldHiWideMemory = vk.hiWideMemory;
        oldHiWideView = vk.hiWideView;
        oldWideW = vk.hiWideW;
        oldWideH = vk.hiWideH;
        vk.hiWide = VK_NULL_HANDLE;
        vk.hiWideMemory = VK_NULL_HANDLE;
        vk.hiWideView = VK_NULL_HANDLE;
    } else if (queued && vk.hiWide) {
        hiRetire(&vk.hiWide, &vk.hiWideMemory, &vk.hiWideView);
    } else {
        destroyHiWide();
    }
    destroyImage(&vk.hiWideTail, &vk.hiWideTailMemory, &vk.hiWideTailView);
    vk.hiWideTailW = vk.hiWideTailH = vk.hiWideTailDraw = 0;
    vk.hiCaptureWidth = 0;
    destroyImage(&vk.hiWideCold,&vk.hiWideColdMemory,&vk.hiWideColdView);
    releasePreparedImages();
    hiSpareFree();
    vk.hiWideColdW=vk.hiWideColdH=vk.hiWideColdY=vk.hiWideRecentH=vk.hiWideTrimClock=0;
    vk.hiWideColdPxW=vk.hiWideColdPxH=vk.hiWideSpareW=vk.hiWideSpareH=0;
    vk.hiWideQuiet=vk.hiWideQuietH=vk.hiWideKept=0;
    if (queued) {
        hiRetire(&vk.hiStash, &vk.hiStashMemory, &vk.hiStashView);
    } else {
        destroyImage(&vk.hiScratch, &vk.hiScratchMemory, &vk.hiScratchView);
        destroyImage(&vk.hiStash, &vk.hiStashMemory, &vk.hiStashView);
        vk.hiScratchW = vk.hiScratchH = vk.hiScratchSystem = 0;
    }
    vk.hiN = 0;
    vk.hiWideW = vk.hiWideH = 0;
    vk.hiVramSystem = vk.hiWideSystem = 0;
    vk.hiCount = vk.hiWideCount = 0;
    vk.hiWideScanned = 0; vk.hiWideDependent = 0;
    hiFaceCount = 0;
    hiWideFaces.count = 0;
    if (n > 0) {
        /* Both halves fit wherever the 1024-wide VRAM does. Keep every
         * capture in one image so its coordinates and readbacks stay exact. */
        vk.hiWideSplit = hiSplitRows(n);
        if (!queued && oldHiWide == VK_NULL_HANDLE) rows = VRAM_H; /* nothing to take along */
        int ww = hiInitialWidth();
        int ok = 0;
        for (int attempt = 0; attempt < 2; attempt++) {
            int narrow = imageJobTake(&vramAhead, VRAM_W * n, VRAM_H * n,
                                      &vk.hiVram, &vk.hiVramMemory, &vk.hiVramView);
            if (narrow) {
                gpuLog("hires: %s canvas made ahead (%dx%d)", resizeAhead ? "resize" : "first",
                       VRAM_W * n, VRAM_H * n);
            } else if (attempt == 0 && oldHiVram != VK_NULL_HANDLE) {
                cancelResize();
                if (!envTestFlag("XG_TEST_NATIVE_IMAGE_SYSTEM"))
                    narrow = createImage32(&vk.hiVram, &vk.hiVramMemory, &vk.hiVramView, VRAM_W * n, VRAM_H * n);
            } else {
                cancelResize();
                if (n == 8 && sparseWideSupported && !envTestFlag("XG_TEST_NATIVE_IMAGE_SYSTEM")) {
                    /* The enhanced framebuffer is read and written by the scene
                     * passes every frame. Give it a chance to allocate locally
                     * before keeping display buffers or spare texture-cache space. */
                    do {
                        if (createImage32(&vk.hiVram, &vk.hiVramMemory, &vk.hiVramView, VRAM_W * n, VRAM_H * n)) {
                            narrow = 1;
                            break;
                        }
                    } while (gvkCompactPackCache() || presentReleaseSpare());
                }
                if (!narrow)
                    narrow = createNativeImage32(&vk.hiVram, &vk.hiVramMemory, &vk.hiVramView, VRAM_W * n, VRAM_H * n);
                /* The native canvas has priority. Relinquish the reservation and
                 * retry in the original order if even the system fallback failed. */
                if (!narrow && stashAhead.thread) {
                    imageJobCancel(&stashAhead);
                    narrow = createNativeImage32(&vk.hiVram, &vk.hiVramMemory, &vk.hiVramView, VRAM_W * n, VRAM_H * n);
                }
            }
            vk.hiVramSystem = narrow == 2;
            int made = !ww;
            if (ww && narrow) {
                made = imageJobTake(&wideAhead, ww * n, rows * n, &vk.hiWide, &vk.hiWideMemory, &vk.hiWideView);
                if (!made) {
                    cancelResize();
                    /* A pack can keep both old images live through 1x. Release them and
                     * retry locally before falling back to a system-backed wide target. */
                    if (pack && oldHiVram) {
                        if (!envTestFlag("XG_TEST_NATIVE_IMAGE_SYSTEM"))
                            made = createImage32(&vk.hiWide, &vk.hiWideMemory, &vk.hiWideView, ww * n, rows * n);
                    } else {
                        made = createNativeImage32(&vk.hiWide, &vk.hiWideMemory, &vk.hiWideView, ww * n, rows * n);
                    }
                }
            }
            vk.hiWideSystem = made == 2;
            int sw = HI_STASH_W * n, sh = HI_STASH_SLOTS * HI_STASH_H * n;
            int ready = (narrow && made) ? imageJobTake(&stashAhead, sw, sh, &vk.hiStash, &vk.hiStashMemory, &vk.hiStashView) : 0;
            cancelResize();
            if (ready) gpuLog("hires: both StoreImage slots made ahead (%dx%d)", sw, sh);
            ok = narrow && made && (ready || createImage32Memory(&vk.hiStash, &vk.hiStashMemory, &vk.hiStashView, sw, sh, 1));
            if (ok) break;
            destroyImage(&vk.hiVram, &vk.hiVramMemory, &vk.hiVramView);
            destroyHiWide();
            destroyImage(&vk.hiStash, &vk.hiStashMemory, &vk.hiStashView);
            if (oldHiVram == VK_NULL_HANDLE && oldHiWide == VK_NULL_HANDLE) break;
            destroyImage(&oldHiVram, &oldHiVramMemory, &oldHiVramView);
            destroyReplacedCanvas(&oldHiWide, &oldHiWideMemory, &oldHiWideView);
            rows = VRAM_H;
        }
        if (!ok) {
            gpuLog("hires: no room for the copy at %dx; upscaling off", n);
            destroyImage(&oldHiVram, &oldHiVramMemory, &oldHiVramView);
            destroyReplacedCanvas(&oldHiWide, &oldHiWideMemory, &oldHiWideView);
            n = 0;
        } else {
            vk.hiWideW = vk.hiWide != VK_NULL_HANDLE ? ww : 0;
            vk.hiWideH = vk.hiWideW ? rows : 0;
        }
    }
    vk.hiN = n;
    if (prepareAtScale(n) && !vk.hiWideW) {
        int w = wideStartupWidth();
        if (w) {
            planSplitCapture(w);
            const int sizes[][2] = {{w, 240}, {vk.hiCaptureWidth ? vk.hiCaptureWidth : 640, captureBaseRows()}};
            prepareImages(sizes, 2, VK_NULL_HANDLE);
        }
    }
    if (queued) {
        VkDescriptorSet next = vk.nextStashSet;
        vk.nextStashSet = vk.hiStashSet;
        vk.hiStashSet = next;
        bindHiSource(next, vk.hiStashView);
        vk.hiSetsStale = (1u << FRAMES) - 1;
    } else {
        writeHiSets();
    }
    if (n > 0) {
        if (oldHiVram != VK_NULL_HANDLE) {
            bindHiSource(vk.rescaleSet[0], oldHiVramView);
        }
        VkCommandBuffer cmd = recording();
        toGeneral(cmd, vk.hiVram);
        toGeneral(cmd, vk.hiStash);
        toGeneral(cmd, vk.hiWide);
        vk.needBarrier = 1;
        hiReplicate(0, 0, (VRect){0, 0, VRAM_W - 1, VRAM_H - 1}, 0, 0);
        if (oldHiVram != VK_NULL_HANDLE) {
            HiUtilConstants u = {0};
            u.n = n;
            u.op = HI_OP_RESCALE;
            u.target = 0;
            u.src0[0] = oldN;
            u.ref0[0] = VRAM_W * oldN;
            u.ref0[1] = VRAM_H * oldN;
            for (int ty = 0; ty < VRAM_H / 16; ty++) {
                int tx = 0;
                while (tx < VRAM_W / 16) {
                    VRect tile = {tx * 16, ty * 16, tx * 16 + 15, ty * 16 + 15};
                    if (!hiresHasDetail(tile)) { tx++; continue; }
                    int tx0 = tx;
                    while (tx < VRAM_W / 16 &&
                           hiresHasDetail((VRect){tx * 16, ty * 16, tx * 16 + 15, ty * 16 + 15})) {
                        tx++;
                    }
                    hiUtil(&u, tx0 * 16 * n, ty * 16 * n, (tx - tx0) * 16 * n, 16 * n);
                }
            }
        }
        /* RESCALE covers the old rectangle only if its source survived the allocation retry. */
        if (vk.hiWideW > 0 && (!oldHiWide || oldWideW < vk.hiWideW || oldWideH < vk.hiWideH)) {
            hiReplicate(1, 1, (VRect){0, 0, vk.hiWideW - 1, vk.hiWideH - 1}, 0, 0);
        }
        if (oldHiVram != VK_NULL_HANDLE) {
            hiRetire(&oldHiVram, &oldHiVramMemory, &oldHiVramView);
            vk.hiVramPreserved = 1;
        }
        if (oldHiWide != VK_NULL_HANDLE) {
            if (vk.hiWide != VK_NULL_HANDLE && vk.hiWideW > 0 && vk.hiWideH > 0) {
                int rw = oldWideW < vk.hiWideW ? oldWideW : vk.hiWideW;
                int rh = oldWideH < vk.hiWideH ? oldWideH : vk.hiWideH;
                /* A second resize can come before the next draw. Count the
                 * captures just copied as used in this new trim window. */
                if (rh > VRAM_H) vk.hiWideRecentH = rh;
                bindHiSource(vk.rescaleSet[1], oldHiWideView);
                HiUtilConstants u = {0};
                u.n = n;
                u.op = HI_OP_RESCALE;
                u.target = 1;
                u.src0[0] = oldN;
                u.ref0[0] = oldWideW * oldN;
                u.ref0[1] = oldWideH * oldN;
                hiUtil(&u, 0, 0, rw * n, rh * n);
                hiRetire(&oldHiWide, &oldHiWideMemory, &oldHiWideView);
            } else {
                destroyReplacedCanvas(&oldHiWide, &oldHiWideMemory, &oldHiWideView);
            }
        }
    } else {
        destroyImage(&oldHiVram, &oldHiVramMemory, &oldHiVramView);
        destroyReplacedCanvas(&oldHiWide, &oldHiWideMemory, &oldHiWideView);
    }
    double mb = ((double)VRAM_W * VRAM_H + (double)HI_STASH_W * HI_STASH_SLOTS * HI_STASH_H +
                 (double)vk.hiWideW * vk.hiWideH) * n * n * 4 / 1048576.0;
    if (n == 0) {
        gpuLog("hires: off (the exact 1x picture)");
    } else {
        gpuLog("hires: %dx (VRAM %dx%d, wide target %d columns: %.0f MB), colour %d", n, VRAM_W * n, VRAM_H * n,
               vk.hiWideW, mb, color);
    }
    return n;
}

/* Room for n more of the copy's vertices in this frame context. */
static void hiReserve(int n, int wide) {
    uint32_t count = wide ? vk.hiWideCount : vk.hiCount;
    size_t bytes = (size_t)n * sizeof(HiVertex) + pendingBytes();
    if (count + (uint32_t)n > HI_MAX || frame()->vertexUsed + bytes > frameVertexBytes) {
        endBatch();
        if (frame()->vertexUsed + (size_t)n * sizeof(HiVertex) + pendingBytes() > frameVertexBytes) {
            submitFrame(NULL, NULL);
        }
    }
    recording();
    if (!vk.rendering) {
        beginBatch();
    }
}

/* Consecutive resolved native boxes are opaque replacements. Keep their
 * final words and exact union until a draw/transfer actually needs the narrow
 * enhanced image. Wide framebuffer draws can continue independently. */
static struct CpuResolve {
    uint16_t words[VRAM_H][VRAM_W];
    uint64_t mask[VRAM_H][VRAM_W/64];
    int pending,flushing,y0,y1;
} *cpuResolve;

static int hiNeedsNative(const HiVertex* v,int count,int wide) {
    if(!wide)return 1;
    for(int i=0;i<count;i++) {
        if(!(v[i].mode&DRAW_TEXTURED))continue;
        if(v[i].sample[3]) {
            /* Native feedback row runs read their owned hiScratch image
             * (binding 6), not the narrow enhanced framebuffer. */
            if((v[i].sample[3]&INTERP_SAMPLE_CAPTURE) &&
                !(v[i].sample[3]&INTERP_SAMPLE_NATIVE_STEP))return 1;
            continue;
        }
        if(((v[i].tex>>7)&3)<2)continue;
        if(!v[i].wideTex || v[i].texWindow || (int16_t)v[i].uvMin<0 ||
            (int16_t)v[i].uvMax>255 || (int)((v[i].tex&15)*64)+(int16_t)v[i].uvMax>=1024)return 1;
    }
    return 0;
}

/* Bounds for batches made entirely of live faces. All vertices in a face
 * have the same scissor. A seam extends by at most one tangent and one
 * normal unit from a corner (gp0.c hiSeal). Keep the unrounded bounds until
 * submission, and use the general vertex walk for any other kind of batch. */
static struct FaceBounds {
    int usable;
    float x0, y0, x1, y1;
    int left, top, right, bottom;
} faceBounds[2];

static void noteFaceBounds(int wide, uint32_t pending, const HiVertex* v, int n, int face) {
    struct FaceBounds* b = &faceBounds[wide];
    if (!pending) {
        *b = (struct FaceBounds){1, INFINITY, INFINITY, -INFINITY, -INFINITY,
                                 INT_MAX, INT_MAX, -1, -1};
    }
    if (!b->usable) return;
    if (!face || (v->mode & (DRAW_FILL | DRAW_RESOLVED))) { b->usable = 0; return; }
    for (int i = 0; i < n; i++) {
        if (!(v[i].w > 0) || !isfinite(v[i].w)) { b->usable = 0; return; }
    }
    float pad = n > 3 ? 2.0f : 0.0f;
    for (int i = 0; i < 3; i++) {
        float x = v[i].x, y = v[i].y;
        if (!isfinite(x) || !isfinite(y)) { b->usable = 0; return; }
        if (x - pad < b->x0) b->x0 = x - pad;
        if (y - pad < b->y0) b->y0 = y - pad;
        if (x + pad > b->x1) b->x1 = x + pad;
        if (y + pad > b->y1) b->y1 = y + pad;
    }
    int left = v->clipMin & 65535, top = v->clipMin >> 16;
    int right = v->clipMax & 65535, bottom = v->clipMax >> 16;
    if (left > right || top > bottom) return;
    if (left < b->left) b->left = left;
    if (top < b->top) b->top = top;
    if (right > b->right) b->right = right;
    if (bottom > b->bottom) b->bottom = bottom;
}

static uint64_t hiPaletteHash(const uint32_t* pal, int size) {
    if (!pal || size <= 0) return 0;
    uint64_t h = UINT64_C(0xcbf29ce484222325) ^ (uint64_t)size;
    for (int i = 0; i < size; ++i) h = (h ^ pal[i]) * UINT64_C(0x100000001b3);
    return h ? h : 1;
}

/* Reserve first: vertex pressure or snapshot pressure can roll over to a
 * different context. Bind offsets only after both reservations succeed. */
static int64_t hiSpanSampleKey(FrameCtx* f, const TextureSample* sample, uint64_t palHash, int palSize, int64_t kept) {
    for (int i = 0; i < f->sampleCount; ++i)
        if (f->samples[i].revision == sample->revision && f->samples[i].u == sample->u &&
            f->samples[i].v == sample->v && f->samples[i].w == sample->w &&
            f->samples[i].h == sample->h && f->samples[i].scale == sample->scale &&
            f->samples[i].palHash == palHash && f->samples[i].palSize == palSize &&
            f->samples[i].kept == kept)
            return f->samples[i].base;
    return -1;
}

static int64_t hiSpanSample(FrameCtx* f, const TextureSample* sample) {
    return hiSpanSampleKey(f, sample, 0, 0, -1);
}

static size_t hiSampleBytes(int indexed, size_t pixels) {
    return ((indexed ? pixels : pixels * 4) + 15) & ~(size_t)15;
}

static uint32_t hiWriteSpanSample(FrameCtx* f, const TextureSample* sample, size_t pixels) {
    uint32_t base = (uint32_t)(f->spanUsed / 4);
    uint32_t* dst = (uint32_t*)(f->spans.map + f->spanUsed);
    if (sample->indices) {
        memcpy(dst, sample->indices, pixels);
    } else {
        for (size_t i = 0; i < pixels; ++i) {
            const uint8_t* p = sample->rgba + i * 4;
            dst[i] = p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
        }
    }
    f->spanUsed += hiSampleBytes(sample->indices != NULL, pixels);
    int i = f->sampleCount++;
    f->samples[i].revision = sample->revision;
    f->samples[i].palHash = 0; f->samples[i].palSize = 0; f->samples[i].kept = -1;
    f->samples[i].u = sample->u; f->samples[i].v = sample->v;
    f->samples[i].w = sample->w; f->samples[i].h = sample->h;
    f->samples[i].scale = sample->scale; f->samples[i].base = base;
    return base;
}

static uint32_t hiWriteOwnedSpanSample(FrameCtx* f, const TextureSample* sample, size_t pixels,
                                       int64_t kept, uint64_t palHash, size_t bytes) {
    uint32_t base = (uint32_t)(f->spanUsed / 4);
    uint32_t* dst = (uint32_t*)(f->spans.map + f->spanUsed);
    if (kept >= 0) {
        dst[0] = (uint32_t)kept;
        memcpy(dst + 1, sample->palette, (size_t)sample->paletteSize * 4u);
    } else {
        memcpy(dst, sample->palette, (size_t)sample->paletteSize * 4u);
        memcpy(dst + sample->paletteSize, sample->indices, pixels);
    }
    f->spanUsed += bytes;
    int i = f->sampleCount++;
    f->samples[i].revision = sample->revision;
    f->samples[i].palHash = palHash; f->samples[i].palSize = sample->paletteSize; f->samples[i].kept = kept;
    f->samples[i].u = sample->u; f->samples[i].v = sample->v;
    f->samples[i].w = sample->w; f->samples[i].h = sample->h;
    f->samples[i].scale = sample->scale; f->samples[i].base = base;
    return base;
}

void gvkHiPacketBegin(void) {
    hiShared.packet = ++hiShared.nextPacket;
}

void gvkHiPacketEnd(void) {
    hiShared.packet = 0;
}

int gvkHiSharedEnabled(void) {
    return hiShared.layout != VK_NULL_HANDLE || hiTwinOn();
}

static void hiSharedNote(int wide, uint32_t first, uint32_t count) {
    if (!gvkHiSharedEnabled()) return;
    for (uint32_t i = 0; i < count / 3; ++i) hiSharedPackets[wide][first / 3 + i] = hiShared.packet;
}

/* Reserve the rectangle before a wide batch may record stores to it.
 * The common live framebuffer fits inside pages already backed at load. */
int gvkHiMayWriteCaptures(const HiVertex* v, int n) {
    /* hires.frag clips in native pixels, with an inclusive bottom edge.
     * Fills and resolved uploads bypass that check. */
    for (int i = 0; i < n; i++) {
        if ((v[i].mode & (DRAW_FILL | DRAW_RESOLVED)) || (v[i].clipMax >> 16) >= VRAM_H) return 1;
    }
    return 0;
}

static void sparseWideDraw(const HiVertex *v, int n) {
    /* Projected field triangles can extend far past the bottom of the frame.
     * Binding new pages for their clipped tails drains the entire GPU queue. */
    if (!widePages.pages || !gvkHiMayWriteCaptures(v, n)) return;
    VRect r = {WIDE_W, WIDE_H, -1, -1};
    for (int i = 0; i < n; i++) {
        if (!isfinite(v[i].x) || !isfinite(v[i].y)) {
            hiWideReserve((VRect){0, VRAM_H, vk.hiWideW - 1, vk.hiWideH - 1});
            return;
        }
        int x = (int)floorf(fminf(fmaxf(v[i].x, -1), WIDE_W));
        int y = (int)floorf(fminf(fmaxf(v[i].y, -1), WIDE_H));
        if (x - 1 < r.x0) r.x0 = x - 1;
        if (x + 2 > r.x1) r.x1 = x + 2;
        if (y - 1 < r.y0) r.y0 = y - 1;
        if (y + 2 > r.y1) r.y1 = y + 2;
    }
    hiWideReserve(r);
}

static void hiQueueTexture(const HiVertex* v, int n, int wide, const TextureSample* sample, int filter,
                           int captured, int face, const TexturePackMip* packMip, int tail) {
    hiReserve(n, wide);
    uint32_t info[4] = {0};
    uint32_t mipRef = 0;
    if (sample) {
        int singleChain = !packMip && (filter & TEXTURE_FILTER_ANISOTROPIC) != 0;
        int w = sample->w * sample->scale, h = sample->h * sample->scale;
        size_t pixels = singleChain ? textureMipmapPixels(w, h) : (size_t)w * h;
        FrameCtx* before = frame();
        int64_t kept = sample->keep ? resPlace(sample, pixels, singleChain ? RES_NATIVE_MIPS : RES_IMAGE) : -1;
        int64_t mipKept = -1;
        if (packMip && packMip->keep) {
            const TextureRequest* p = &packMip->patch;
            TextureSample key = {.revision = sample->revision, .scale = sample->scale,
                                 .u = p->u - sample->u, .v = p->v - sample->v, .w = p->w, .h = p->h};
            mipKept = resPlaceSample(&key, packMip->pixels, RES_PACK_MIPS, sample, packMip, kept);
        }
        if (frame() != before || !vk.rendering) hiReserve(n, wide);

        /* Both references must be made in the same frame context. Reserve
         * any span uploads together before making either reference. */
        int ownedPal = sample->indices != NULL && sample->palette != NULL &&
                       sample->paletteSize > 0 && sample->paletteSize <= 256;
        size_t palWords = ownedPal ? (size_t)sample->paletteSize + (kept >= 0 ? 1u : 0u) : 0u;
        size_t bytes = kept < 0 ? (ownedPal ? ((palWords * 4u + pixels) + 15u) & ~(size_t)15u
                                            : hiSampleBytes(sample->indices != NULL, pixels))
                                : (ownedPal ? (palWords * 4u + 15u) & ~(size_t)15u : 0u);
        TextureSample stagedMip;
        size_t mipBytes = packMip && mipKept < 0 ? hiSampleBytes(0, packMip->pixels) : 0;
        /* Multi-MiB page chains must be resident. Streaming several of
         * them through the span arena per frame would repeatedly submit
         * the batch. Continue with anisotropic taps from level zero. */
        if (mipBytes > (256u << 10) || bytes + mipBytes > SPAN_BYTES) mipBytes = 0;
        if (mipBytes && !texturePackMipSample(sample, packMip, &stagedMip)) mipBytes = 0;
        if (bytes <= SPAN_BYTES) {
            FrameCtx* f = frame();
            uint64_t palHash = ownedPal ? hiPaletteHash(sample->palette, sample->paletteSize) : 0;
            int64_t base = ownedPal ? hiSpanSampleKey(f, sample, palHash, sample->paletteSize, kept)
                                    : (kept < 0 ? hiSpanSample(f, sample) : kept);
            int64_t mip = mipBytes ? hiSpanSample(f, &stagedMip) : mipKept;
            size_t append = (base < 0 ? bytes : 0) + (mipBytes && mip < 0 ? mipBytes : 0);
            int slots = (base < 0) + (mipBytes && mip < 0);
            if (f->spanUsed + append > SPAN_BYTES || f->sampleCount + slots > (int)(sizeof(f->samples) / sizeof(f->samples[0]))) {
                endBatch(); submitFrame(NULL, NULL); hiReserve(n, wide);
                f = frame();
                base = ownedPal ? -1 : kept;
                mip = mipKept;
            }
            if (ownedPal && base < 0) {
                base = hiWriteOwnedSpanSample(f, sample, pixels, kept, palHash, bytes);
            } else if (!ownedPal && base < 0) {
                base = hiWriteSpanSample(f, sample, pixels);
            }
            if (mipBytes && mip < 0) mip = hiWriteSpanSample(f, &stagedMip, packMip->pixels);
            if (packMip) {
                mipRef = mip < 0 ? 0x40000000u : (uint32_t)mip | (mipKept >= 0 ? 0x80000000u : 0u);
            }
            info[0] = (uint32_t)base;
            info[1] = ((uint32_t)sample->u & 0xffffu) | ((uint32_t)sample->v & 0xffffu) << 16;
            info[2] = (uint32_t)sample->w | (uint32_t)sample->h << 16;
            info[3] = (uint32_t)(filter + 1) | (uint32_t)sample->scale << 8 |
                      (sample->window ? 1u << 15 : 0u) |
                      (kept >= 0 ? 1u << 16 : 0u) | (sample->indices ? 1u << 17 : 0u) |
                      (ownedPal ? (1u << 18) | ((uint32_t)(sample->paletteSize - 1) << 24) : 0u);
        } else {
            packMip = NULL; /* unavailable resident space for an oversized base image */
        }
    }
    if (vk.orderedEnabled)
        noteFaceBounds(wide, wide ? vk.hiWideCount : vk.hiCount, v, n, face);
    HiVertex* dst = wide ? &hiWideBuf[vk.hiWideCount] : &hiBuf[vk.hiCount];
    memcpy(dst,v,(size_t)n*sizeof(*v));
    if (!captured && (!face || sample)) for (int k = 0; k < n; ++k) {
        memcpy(dst[k].sample, info, sizeof(info));
        if (sample && sample->indices && (dst[k].mode & DRAW_MOD_MASK))
            dst[k].mode |= DRAW_MOD_SOURCE_INDEXED;
        // For sampled pack faces wideEdge has no framebuffer addressing
        // role. Carry the separate, optionally resident lower mip chain.
        if (packMip) dst[k].wideEdge = mipRef;
    }
    if (tail) {
        uint32_t offset = (uint32_t)vk.hiWideSplit << 16;
        for (int i = 0; i < n; ++i) {
            dst[i].y -= vk.hiWideSplit;
            if (dst[i].clipMax < offset) {
                dst[i].clipMin = 1u << 16;
                dst[i].clipMax = 0;
            } else {
                dst[i].clipMin = dst[i].clipMin < offset ? dst[i].clipMin & 0xffffu : dst[i].clipMin - offset;
                dst[i].clipMax -= offset;
            }
        }
    }
    hiWideFaces.first = wide ? vk.hiWideCount : vk.hiCount;
    hiWideFaces.n = (uint32_t)n;
    hiSharedNote(wide, hiWideFaces.first, (uint32_t)n);
    if (hiTwin.live && !sample) hiTwinNote(v, n);
    if (wide) vk.hiWideCount += (uint32_t)n; else vk.hiCount += (uint32_t)n;
}

/* The rows that need the full width. hires.frag clamps U before
 * wrapping and applying the texture window. Only a proven in-strip
 * read may keep the narrower image, including for the VRAM replay. */
static int hiWideTextureRows(const HiVertex* v) {
    int start = (((v->tex >> 4) & 1) * 256 + ((int32_t)(v->wideTex << 1) >> 17)) & (WIDE_H - 1);
    int end = start + 256;
    if (end > vk.hiWideSplit && vk.hiWideTailW && vk.hiWideTailW < vk.hiWideW &&
        end <= gvkHiWideHeight() && !(v->texWindow & 31)) {
        int lo = (int16_t)v->uvMin, hi = (int16_t)v->uvMax;
        int x = ((int)(v->tex & 15) * 64 + (int16_t)v->wideTex + lo) & (WIDE_W - 1);
        if (lo >= 0 && lo <= hi && hi <= 255 && x + hi - lo < vk.hiWideTailW) return vk.hiWideSplit;
    }
    return end < WIDE_H ? end : WIDE_H;
}

static void hiReplayTexture(const HiVertex* v) {
    if (v->wideTex && vk.hiWideTailW && vk.hiWideTailW < vk.hiWideW &&
        hiWideTextureRows(v) > vk.hiWideSplit) hiWideRows(gvkHiWideHeight());
}

static void hiDrawTexture(const HiVertex* v, int n, int wide, const TextureSample* sample, int filter,
                          int captured, int face, const TexturePackMip* packMip) {
    if (vk.hiN == 0 || n <= 0 || (wide && (vk.hiWide == VK_NULL_HANDLE || vk.widePictureBuilding))) return;
    /* A live face stays within its scissor and ordinary indexed textures
     * read native VRAM. Once those rows exist the copy cannot grow. */
    int rowsFit = face && !(v->mode & DRAW_FILL) && (int)(v->clipMax >> 16) < vk.hiWideH &&
                  (!(v->mode & DRAW_TEXTURED) || ((v->tex >> 7) & 3) < 2 || !v->wideTex || sample);
    int tail = 0, live = 0;
    if (wide && !rowsFit) {
        int rows = 0;
        for (int i=0;i<n;i++) {
            const HiVertex* a=&v[i];
            int bottom=(int)(a->clipMax>>16)+1;
            int edge=isfinite(a->y) ? (int)ceilf(fminf(fmaxf(a->y+1,0),WIDE_H)) : WIDE_H;
            if (!(a->mode&DRAW_FILL) && bottom<edge) edge=bottom;
            if (edge > vk.hiWideSplit) tail = 1;
            if (a->y < vk.hiWideSplit) live = 1;
            if (edge>rows) rows=edge;
            /* All possible wrapped UVs, including texture-window remapping.
             * Pack/cache samples have private storage and need no native rows. */
            if (!sample && (!captured || !a->sample[3]) && (a->mode&DRAW_TEXTURED) &&
                ((a->tex>>7)&3)>=2 && a->wideTex) {
                int end=hiWideTextureRows(a);
                if (end>rows) rows=end;
            }
        }
        hiWideRows(rows);
        if (vk.hiN == 0) return; /* growth under memory pressure turned upscaling off */
    }
    if (wide) sparseWideDraw(v, n);
    else hiReplayTexture(v);
    if (!vk.hiN) return;
    if (cpuResolve && cpuResolve->pending && hiNeedsNative(v,n,wide)) cpuResolveFlush();
    if (!tail || live) hiQueueTexture(v, n, wide, sample, filter, captured, face, packMip, 0);
    if (tail) {
        /* Ordinary game geometry stays in the live slots. A direct draw
         * into hidden rows, including one crossing the split, gets a
         * separate clipped pass with the second image as its target. */
        endBatch();
        hiQueueTexture(v, n, wide, sample, filter, captured, face, packMip, 1);
        vk.hiWideTailDraw = 1;
        endBatch();
        vk.hiWideTailDraw = 0;
    }
}
void gvkHiDrawTexture(const HiVertex* v,int n,int wide,const TextureSample* sample,int filter) {hiDrawTexture(v,n,wide,sample,filter,0,0,NULL);}
/* A face without a decoded texture, sealed straight into its list. 0: hiDrawTexture has to look at it. */
static int hiSealFace(const HiVertex src[3], unsigned perimeter, int depth, int wide) {
    if (!vk.hiN || (wide && (!vk.hiWide || (src->mode & DRAW_FILL) ||
        (int)(src->clipMax >> 16) >= vk.hiWideH ||
        ((src->mode & DRAW_TEXTURED) && ((src->tex >> 7) & 3) >= 2 && src->wideTex)))) return 0;
    if (wide) sparseWideDraw(src, 3);
    else hiReplayTexture(src);
    if (!vk.hiN) return 0;
    if (cpuResolve && cpuResolve->pending && hiNeedsNative(src, 3, wide)) cpuResolveFlush();
    int maximum = 3 + 6 * ((perimeter & 1) + ((perimeter >> 1) & 1) + ((perimeter >> 2) & 1));
    hiReserve(maximum, wide);
    uint32_t* count = wide ? &vk.hiWideCount : &vk.hiCount;
    HiVertex* dst = (wide ? hiWideBuf : hiBuf) + *count;
    int n = gp0SealTriangle(src, dst, perimeter, depth);
    hiWideFaces.first = *count;
    hiWideFaces.n = (uint32_t)n;
    hiSharedNote(wide, *count, (uint32_t)n);
    if (hiTwin.live) hiTwinNote(src, 3);
    if (vk.orderedEnabled) noteFaceBounds(wide, *count, dst, n, 1);
    *count += n;
    return 1;
}
void gvkHiDrawFace(const HiVertex* v, int n, int wide, const TextureSample* sample, int filter,
                   const TexturePackMip* packMip) {
    hiDrawTexture(v, n, wide, sample, filter, 0, 1, packMip);
}

/* Whether triangle v of the pass into VRAM is triangle w of the wide pass but
 * for its place, (dx, dy) whole pixels away, and what goes with that: clip,
 * edges, shift. (Both sums as written: a move that rounds is none.) */
static int hiFaceMoved(const HiVertex* v, const HiVertex* w, float* mx, float* my) {
    const float dx = *mx = w->x - v->x, dy = *my = w->y - v->y;
    if (!(fabsf(dx) < 32768) || !(fabsf(dy) < 32768) || dx != (float)(int)dx || dy != (float)(int)dy) return 0;
    enum { FROM = offsetof(HiVertex, u), SIZE = offsetof(HiVertex, clipMin) - FROM }; /* texels, colours, mode, texture */
    for (int k = 0; k < 3; k++, v++, w++) {
        HiVertex t = *w;
        if (t.mode & DRAW_MOD_MASK) t.mode &= ~DRAW_MOD_SOURCE_INDEXED;
        if (v->x + dx != w->x || w->x - dx != v->x || v->y + dy != w->y || w->y - dy != v->y || v->w != w->w || v->z != w->z ||
            v->uvMin != w->uvMin || v->uvMax != w->uvMax || memcmp((const char*)v + FROM, (const char*)&t + FROM, SIZE) != 0) return 0;
    }
    return 1;
}

static int hiSampleSame(const TextureSample* a, const TextureSample* b) {
    return a->revision == b->revision && a->rgba == b->rgba && a->indices == b->indices && a->u == b->u && a->v == b->v &&
           a->w == b->w && a->h == b->h && a->scale == b->scale && a->keep == b->keep && a->window == b->window &&
           a->paletteSize == b->paletteSize &&
           (!a->paletteSize || a->palette == b->palette ||
            (a->palette && b->palette && !memcmp(a->palette, b->palette, (size_t)a->paletteSize * sizeof(uint32_t))));
}

static int hiMipSame(const TexturePackMip* a, const TexturePackMip* b) {
    return a->palette == b->palette && a->pixels == b->pixels && a->keep == b->keep && !memcmp(&a->patch, &b->patch, sizeof(a->patch));
}

/* The shared frame a triangle v of the 4:3 list is in, whose twin w is in the
 * wide one, (dx, dy) away: all it draws is inside, and w draws the same there. */
static HiTwin* hiTwinOf(const HiVertex* v, const HiVertex* w, float dx, float dy) {
    if (!hiTwin.live || (v->mode & (DRAW_FILL | DRAW_RESOLVED)) || hiTwinCopyTexture(w) || hiSampleFeedback(w->sample[3])) return NULL;
    const uint32_t clip[4] = {v->clipMin, v->clipMax, w->clipMin, w->clipMax};
    if (!hiTwin.face.known || hiTwin.face.shift != v->rasterShift || memcmp(hiTwin.face.clip, clip, sizeof(clip)) != 0) {
        const VRect a = {(int)(clip[0] & 65535u), (int)(clip[0] >> 16), (int)(clip[1] & 65535u), (int)(clip[1] >> 16)};
        const VRect b = {(int)(clip[2] & 65535u), (int)(clip[2] >> 16), (int)(clip[3] & 65535u), (int)(clip[3] >> 16)};
        hiTwin.face.known = 1;
        hiTwin.face.shift = v->rasterShift;
        memcpy(hiTwin.face.clip, clip, sizeof(clip));
        hiTwin.face.in = NULL;
        for (int i = 0; i < HI_TWINS && a.x0 <= a.x1 && a.y0 <= a.y1; i++) {
            HiTwin* t = &hiTwin.at[i];
            if (!t->live) continue;
            const VRect in = rectCut(rectMoved(b, -t->dx, -t->dy), t->r);
            if (rasterShiftX(v) == t->dx && rasterShiftY(v) == t->dy && in.x0 == a.x0 && in.y0 == a.y0 && in.x1 == a.x1 && in.y1 == a.y1) {
                hiTwin.face.in = t;
            } else if (rectsMeet(a, t->r) || rectsMeet(b, rectMoved(t->r, t->dx, t->dy))) {
                hiTwin.face.in = NULL; /* another frame's too: looked through with the rest */
                break;
            }
        }
    }
    HiTwin* t = hiTwin.face.in;
    return t && dx == (float)t->dx && dy == (float)t->dy && (!hiTwin.apart || hiOnGrid(w)) ? t : NULL;
}

/* Triangle v of the pass into VRAM, if the wide pass of the command had it
 * too: a place in the list, its vertices only where they are needed. */
static int hiFaceAgain(const HiVertex* v, unsigned edges, const TextureSample* sample, int filter, const TexturePackMip* mip) {
    int k = hiWideFaces.next;
    float dx = 0, dy = 0;
    for (; k < hiWideFaces.count; k++) {
        if (hiWideFaces.at[k].edges == edges && hiWideFaces.at[k].moves && hiWideFaces.at[k].sampled == (sample != NULL) &&
            (!sample || (hiWideFaces.at[k].filter == filter && hiWideFaces.at[k].mipped == (mip != NULL) &&
                         hiSampleSame(&hiWideFaces.at[k].sample, sample) && (!mip || hiMipSame(&hiWideFaces.at[k].mip, mip)))) &&
            hiFaceMoved(v, hiWideBuf + hiWideFaces.at[k].first, &dx, &dy)) break;
    }
    if (k >= hiWideFaces.count) return 0;
    const HiVertex* w = hiWideBuf + hiWideFaces.at[k].first;
    const HiFace f = {.wide = hiWideFaces.at[k].first, .n = hiWideFaces.at[k].n, .dx = dx, .dy = dy, .shift = v->rasterShift,
                      .clipMin = v->clipMin, .clipMax = v->clipMax, .wideTex = v->wideTex, .wideEdge = v->wideEdge,
                      .mipped = mip && w->sample[3], .slot = HI_TWINS};
    /* As for any other triangle: hiSealFace, hiDrawTexture. */
    hiReplayTexture(v);
    if (!vk.hiN) return 0;
    if (cpuResolve && cpuResolve->pending) cpuResolveFlush();
    hiReserve(edges && !sample ? 3 + 6 * __builtin_popcount(edges & 7) : (int)f.n, 0);
    if (!hiWideFaces.count) return 0; /* the batch had to end, and the wide list with it */
    hiWideFaces.next = k + 1;
    HiTwin* t = hiTwinOf(v, w, dx, dy);
    if (t) {
        HiFace* to = &hiFaces[hiFaceCount++];
        *to = f;
        to->narrow = vk.hiCount;
        to->slot = (uint8_t)(t - hiTwin.at);
        to->frame = t->number;
        to->scene = hiSceneTriangle(w) != 0;
    } else {
        hiFaceFill(&f, hiBuf + vk.hiCount, &hiSharedPackets[0][vk.hiCount / 3]);
        if (vk.orderedEnabled) noteFaceBounds(0, vk.hiCount, hiBuf + vk.hiCount, (int)f.n, 1);
    }
    vk.hiCount += f.n;
    hiTwin.again++;
    return 1;
}

void gvkHiFacesBegin(void) { hiWideFaces.count = hiWideFaces.next = 0; }

void gvkHiFace(const HiVertex v[3], unsigned edges, int depth, int wide, const TextureSample* sample, int filter,
               const TexturePackMip* packMip) {
    if (!wide && hiWideFaces.next < hiWideFaces.count && hiFaceAgain(v, edges, sample, filter, packMip)) return;
    hiWideFaces.n = 0;
    if (!edges || sample || !hiSealFace(v, edges, depth, wide)) {
        HiVertex sealed[21];
        int n = edges ? gp0SealTriangle(v, sealed, edges, depth) : 3;
        gvkHiDrawFace(edges ? sealed : v, n, wide, sample, filter, packMip);
    }
    if (!wide || hiTwin.off || !hiWideFaces.n || hiWideFaces.count == HI_WIDE_FACES ||
        hiWideFaces.first + hiWideFaces.n != vk.hiWideCount) return;
    const int k = hiWideFaces.count++;
    hiWideFaces.at[k].first = hiWideFaces.first;
    hiWideFaces.at[k].n = hiWideFaces.n;
    hiWideFaces.at[k].edges = edges;
    hiWideFaces.at[k].moves = !edges || gp0SealMoves();
    hiWideFaces.at[k].sampled = sample != NULL;
    hiWideFaces.at[k].filter = filter;
    hiWideFaces.at[k].mipped = packMip != NULL;
    if (sample) hiWideFaces.at[k].sample = *sample;
    if (packMip) hiWideFaces.at[k].mip = *packMip;
}
void gvkHiDrawCaptured(const HiVertex* v,int n,int wide) {hiDrawTexture(v,n,wide,NULL,0,1,0,NULL);}
void gvkHiDraw(const HiVertex* v, int n) { gvkHiDrawTexture(v,n,0,NULL,0); }
void gvkHiDrawWide(const HiVertex* v, int n) { gvkHiDrawTexture(v,n,1,NULL,0); }

/* hires.frag accepts pixels only inside each primitive's native clip
 * rectangle. Scissor their union before rasterization: at large scales a
 * projected floor/effect can otherwise shade far outside the display area.
 * Fills and resolved pixel uploads ignore that shader clip, so retain the
 * full target for those batches.
 * Inspect every vertex to stay conservative even with mixed flat metadata.
 * tw, th: the render area (the target, or where the VRAM copy's shifted
 * triangles rasterise, HiVertex.rasterShift). */
static VkRect2D hiBatchScissor(const HiVertex* vertices, uint32_t count, int n, int tw, int th) {
    int x0 = tw / n, y0 = th / n, x1 = -1, y1 = -1;
    uint32_t previousMin = UINT32_MAX, previousMax = UINT32_MAX, previousShift = UINT32_MAX;
    for (uint32_t i = 0; i < count; i++) {
        const HiVertex* v = &vertices[i];
        if (v->mode & (DRAW_FILL | DRAW_RESOLVED)) return (VkRect2D){{0, 0}, {(uint32_t)tw, (uint32_t)th}};
        if (v->clipMin == previousMin && v->clipMax == previousMax && v->rasterShift == previousShift) continue;
        previousMin = v->clipMin; previousMax = v->clipMax; previousShift = v->rasterShift;
        int sx = rasterShiftX(v), sy = rasterShiftY(v);
        int left = (int)(v->clipMin & 65535) + sx, top = (int)(v->clipMin >> 16) + sy;
        int right = (int)(v->clipMax & 65535) + sx, bottom = (int)(v->clipMax >> 16) + sy;
        if (left > right || top > bottom) continue;
        if (left < x0) x0 = left;
        if (top < y0) y0 = top;
        if (right > x1) x1 = right;
        if (bottom > y1) y1 = bottom;
    }
    if (x1 < x0 || y1 < y0 || x0 >= tw/n || y0 >= th/n) return (VkRect2D){{0, 0}, {0, 0}};
    if (x1 >= tw/n) x1 = tw/n-1;
    if (y1 >= th/n) y1 = th/n-1;
    return (VkRect2D){{x0*n, y0*n}, {(uint32_t)(x1-x0+1)*n, (uint32_t)(y1-y0+1)*n}};
}

/* MSAA submits the run again for each scratch band. Limit the band to the
 * geometry as well as the draw clip, especially for small runs mixed into
 * a full-screen scene. Round outward on the native grid so every coarse
 * raster cell still maps to the same fine pixels. */
VkRect2D hiMsaaScissor(const HiVertex* vertices, uint32_t count, int raster, int w, int h) {
    int maxW = w / raster, maxH = h / raster;
    int cx0 = maxW, cy0 = maxH, cx1 = -1, cy1 = -1;
    int fullClip = 0, finite = 1;
    uint32_t previousMin = UINT32_MAX, previousMax = UINT32_MAX, previousShift = UINT32_MAX;
    int sx = 0, sy = 0;
    float left = INFINITY, top = INFINITY, right = -INFINITY, bottom = -INFINITY;
    for (uint32_t i = 0; i < count; ++i) {
        const HiVertex* v = vertices + i;
        if (v->rasterShift != previousShift) {
            sx = rasterShiftX(v);
            sy = rasterShiftY(v);
        }
        if (!fullClip) {
            if (v->mode & (DRAW_FILL | DRAW_RESOLVED)) {
                fullClip = 1;
            } else if (v->clipMin != previousMin || v->clipMax != previousMax || v->rasterShift != previousShift) {
                previousMin = v->clipMin;
                previousMax = v->clipMax;
                previousShift = v->rasterShift;
                int l = (int)(v->clipMin & 65535u) + sx, t = (int)(v->clipMin >> 16) + sy;
                int r = (int)(v->clipMax & 65535u) + sx, b = (int)(v->clipMax >> 16) + sy;
                if (l <= r && t <= b) {
                    if (l < cx0) cx0 = l;
                    if (t < cy0) cy0 = t;
                    if (r > cx1) cx1 = r;
                    if (b > cy1) cy1 = b;
                }
            }
        } else {
            previousShift = v->rasterShift;
        }
        if (finite) {
            float vx = v->x, vy = v->y, vw = v->w;
            if (!isfinite(vx) || !isfinite(vy) || !isfinite(vw) || vw <= 0.0f) {
                finite = 0;
            } else {
                float x = vx + (float)sx, y = vy + (float)sy;
                if (x < left) left = x;
                if (y < top) top = y;
                if (x > right) right = x;
                if (y > bottom) bottom = y;
            }
        }
    }
    VkRect2D clip;
    if (fullClip) {
        clip = (VkRect2D){{0, 0}, {(uint32_t)w, (uint32_t)h}};
    } else {
        if (cx1 < cx0 || cy1 < cy0 || cx0 >= maxW || cy0 >= maxH) return (VkRect2D){{0, 0}, {0, 0}};
        if (cx1 >= maxW) cx1 = maxW - 1;
        if (cy1 >= maxH) cy1 = maxH - 1;
        clip = (VkRect2D){{cx0 * raster, cy0 * raster},
                          {(uint32_t)(cx1 - cx0 + 1) * (uint32_t)raster, (uint32_t)(cy1 - cy0 + 1) * (uint32_t)raster}};
    }
    if (!clip.extent.width || !clip.extent.height || !finite) return clip;
    /* The vertex shader adds half a raster pixel. Leave one native pixel
     * at either edge for that offset and the rasterizer's rounding. */
    double dl = (floor((double)left) - 1.0) * (double)raster;
    double dt = (floor((double)top) - 1.0) * (double)raster;
    double dr = (ceil((double)right) + 1.0) * (double)raster;
    double db = (ceil((double)bottom) + 1.0) * (double)raster;
    int x0 = dl < (double)clip.offset.x ? clip.offset.x : (dl > (double)w ? w : (int)dl);
    int y0 = dt < (double)clip.offset.y ? clip.offset.y : (dt > (double)h ? h : (int)dt);
    int clipR = clip.offset.x + (int)clip.extent.width;
    int clipB = clip.offset.y + (int)clip.extent.height;
    int x1 = dr > (double)clipR ? clipR : (dr < 0.0 ? 0 : (int)dr);
    int y1 = db > (double)clipB ? clipB : (db < 0.0 ? 0 : (int)db);
    if (x1 <= x0 || y1 <= y0) return (VkRect2D){0};
    return (VkRect2D){{x0, y0}, {(uint32_t)(x1 - x0), (uint32_t)(y1 - y0)}};
}

/* A single triangle has only one invocation per destination sample. Two
 * triangles sharing an edge are also disjoint when their other corners
 * lie on opposite sides of that edge. The identical shared endpoints go
 * through the same vertex transform and Vulkan's top-left coverage rule.
 * Every other batch keeps ordered fragment interlock. */
int hiTrianglesDisjoint(const HiVertex* a,const HiVertex* b) {
    float ax0=fastMinf(a[0].x,fastMinf(a[1].x,a[2].x)),ax1=fastMaxf(a[0].x,fastMaxf(a[1].x,a[2].x));
    float ay0=fastMinf(a[0].y,fastMinf(a[1].y,a[2].y)),ay1=fastMaxf(a[0].y,fastMaxf(a[1].y,a[2].y));
    float bx0=fastMinf(b[0].x,fastMinf(b[1].x,b[2].x)),bx1=fastMaxf(b[0].x,fastMaxf(b[1].x,b[2].x));
    float by0=fastMinf(b[0].y,fastMinf(b[1].y,b[2].y)),by1=fastMaxf(b[0].y,fastMaxf(b[1].y,b[2].y));
    int unit=1;for(int i=0;i<3;i++)if(a[i].w!=1 || b[i].w!=1)unit=0;
    /* Identical axis-aligned boundaries at W=1 receive identical vertex
     * transforms and complementary top-left raster coverage. For other
     * projections retain a whole native pixel of conservative separation. */
    float pad=unit?0:1;
    if(ax1+pad<=bx0 || bx1+pad<=ax0 || ay1+pad<=by0 || by1+pad<=ay0)return 1;
    int shared[2],used=0,otherA=-1,otherB=-1;
    for(int i=0;i<3;i++) {
        int match=-1;
        for(int j=0;j<3;j++)if(a[i].x==b[j].x && a[i].y==b[j].y && a[i].w==b[j].w) { match=j;break; }
        if(match<0)otherA=i;
        else { if(used==2)return 0;shared[used++]=i; }
    }
    if(used!=2 || otherA<0)return 0;
    for(int j=0;j<3;j++)
        if((b[j].x!=a[shared[0]].x || b[j].y!=a[shared[0]].y) &&
           (b[j].x!=a[shared[1]].x || b[j].y!=a[shared[1]].y))otherB=j;
    if(otherB<0)return 0;
    double dx=(double)a[shared[1]].x-a[shared[0]].x,dy=(double)a[shared[1]].y-a[shared[0]].y;
    double ca=dx*((double)a[otherA].y-a[shared[0]].y)-dy*((double)a[otherA].x-a[shared[0]].x);
    double cb=dx*((double)b[otherB].y-a[shared[0]].y)-dy*((double)b[otherB].x-a[shared[0]].x);
    double margin=sqrt(dx*dx+dy*dy);
    return (ca<=-margin && cb>=margin) || (ca>=margin && cb<=-margin);
}
/* Pairwise, so quadratic in triangles; the 192-vertex cap bounds it at 64
 * triangles, at most 2016 hiTrianglesDisjoint calls per batch or wave group
 * (each a bounding-box test, rarely the shared-edge one). Larger batches
 * keep the interlocked pipeline. A sort-and-sweep over the boxes would be
 * needed before raising the cap. */
int hiBatchDisjoint(const HiVertex* v,uint32_t count) {
    if(count==3)return 1;
    if(count>192)return 0;
    for(uint32_t i=0;i<count;i+=3)for(uint32_t j=0;j<i;j+=3)
        if(!hiTrianglesDisjoint(v+i,v+j))return 0;
    return 1;
}

/* The fragment shader interlock orders the fragments of one framebuffer
 * pixel. A triangle with another raster shift (HiVertex.rasterShift)
 * reaches the same pixel of the copy from another framebuffer pixel, so
 * the interlock leaves the two unordered: a ClearImage's fill could land
 * after the sprite drawn over it (interpolationgputest's projected HUD,
 * xg-0y3p). One pass keeps each shift's triangles in a box of 1x pixels,
 * a pixel wider on each side for rounding; a triangle whose box meets a
 * box of another shift starts the next pass, after the barrier between
 * passes. */
#define HI_SHIFT_BOXES 8
typedef struct {
    int count;
    struct { uint32_t shift; float x0, y0, x1, y1; } box[HI_SHIFT_BOXES];
} HiShiftBoxes;

/* Adds triangle t to the pass, or 0: it needs a pass of its own. */
static int hiShiftBoxesAdd(HiShiftBoxes* s, const HiVertex* t) {
    float x0 = fastMinf(t[0].x, fastMinf(t[1].x, t[2].x)) - 1, x1 = fastMaxf(t[0].x, fastMaxf(t[1].x, t[2].x)) + 1;
    float y0 = fastMinf(t[0].y, fastMinf(t[1].y, t[2].y)) - 1, y1 = fastMaxf(t[0].y, fastMaxf(t[1].y, t[2].y)) + 1;
    int own = -1;
    for (int i = 0; i < s->count; i++) {
        if (s->box[i].shift == t[0].rasterShift) own = i;
        else if (!(x1 < s->box[i].x0 || s->box[i].x1 < x0 || y1 < s->box[i].y0 || s->box[i].y1 < y0)) return 0;
    }
    if (own < 0) {
        if (s->count == HI_SHIFT_BOXES) return 0;
        own = s->count++;
        s->box[own].shift = t[0].rasterShift;
        s->box[own].x0 = x0; s->box[own].y0 = y0; s->box[own].x1 = x1; s->box[own].y1 = y1;
        return 1;
    }
    s->box[own].x0 = fastMinf(s->box[own].x0, x0); s->box[own].y0 = fastMinf(s->box[own].y0, y0);
    s->box[own].x1 = fastMaxf(s->box[own].x1, x1); s->box[own].y1 = fastMaxf(s->box[own].y1, y1);
    return 1;
}

/* upscale_large=half (hires.c): runs of triangles covering at least half a
 * screen are rasterised at N/2, each fragment writing its 2x2 block (the
 * COARSE shaders): a quarter of the invocations for the arena, the Gears
 * and the screen-covering layers, whose overdraw is most of the copy's GPU
 * time on an integrated GPU (xg-hbc.12). Small things (text, the HUD,
 * field characters) stay at N, as does everything that indexes pixels
 * (hiTriangleCoarseEligible), and everything while smooth motion captures
 * (its replay draws at N). A batch mixing both is drawn as several passes
 * (the fragment interlock orders fragments of one rasterisation grid
 * only). Measured on the Intel UHD 770: 58 ns per 1x pixel of a coarse
 * pass against 103 at N (the stores per pixel stay). */
#define HI_COARSE_MIN_AREA 35000.0f /* 1x pixels: half of 320x224 */
static int hiTriangleCoarseEligible(const HiVertex* a) {
    /* Not fills and resolved words (pixel-indexed), not captured, replayed
     * or pack-sampled triangles (sample words: hiDrawTexture), nor draws
     * carrying explicit pre-shader modifiers. A 1x texel sprite comes out
     * the same: its texel blocks are whole 1x pixels, so no 2x2 block
     * straddles a texel. */
    return (a->mode & (DRAW_FILL | DRAW_RESOLVED | DRAW_MOD_MASK)) == 0 && a->sample[3] == 0;
}
static float hiTriangleArea(const HiVertex* a) {
    return fabsf((a[1].x - a[0].x) * (a[2].y - a[0].y) - (a[2].x - a[0].x) * (a[1].y - a[0].y)) * 0.5f;
}
/* Marks each triangle coarse (1) or not: the runs of eligible triangles
 * whose area reaches HI_COARSE_MIN_AREA. Returns whether any is. */
static int hiBatchCoarseRuns(const HiVertex* v, uint32_t count, uint8_t* mark) {
    uint32_t tris = count / 3, i = 0;
    int any = 0;
    while (i < tris) {
        uint32_t j = i;
        float area = 0;
        while (j < tris && hiTriangleCoarseEligible(&v[j * 3])) {
            area += hiTriangleArea(&v[j * 3]);
            j++;
        }
        if (j == i) {
            mark[i++] = 0;
            continue;
        }
        uint8_t coarse = area >= HI_COARSE_MIN_AREA;
        any |= coarse;
        while (i < j) mark[i++] = coarse;
    }
    return any;
}

int hiSceneTriangle(const HiVertex* a) {
    return (a->mode & DRAW_SCENE_RASTER) && !(a->mode & (DRAW_FILL | DRAW_RESOLVED)) &&
           !(a->sample[3] & INTERP_SAMPLE_CAPTURE);
}

static int hiBatchSceneRuns(const HiVertex* v, uint32_t count, uint8_t* mark) {
    int any = 0;
    for (uint32_t i = 0; i < count / 3; i++) {
        mark[i] = hiSceneTriangle(&v[i * 3]);
        any |= mark[i];
    }
    return any;
}

/* The batch's triangles into the copy (after its 1x passes): one pass, or
 * one per run of coarse/full triangles (hiBatchCoarseRuns). */
/* The power of two at or above a hi-res target's extent, as far as the device
 * allows (else the extent itself). */
int hiViewportSize(int extent) {
    int p = 1;
    while (p < extent) p <<= 1;
    return (uint32_t)p <= vk.limits.maxViewportDimensions[0] && (uint32_t)p <= vk.limits.maxViewportDimensions[1] ? p : extent;
}

/* WIDE_H includes all the capture slots, even on a device where the
 * scaled image only has the live rows. Keep the old projection where it
 * fits. Otherwise cover the resident rows and both shifted frame slots
 * with the same projection for both copies and smooth-motion replay.
 * Keep whole 1x rows for the coarse raster's conversion back to 1x. */
int hiWideRasterHeight(int n, int rows) {
    uint32_t limit = (uint32_t)hiMaxDimension();
    if ((uint32_t)(WIDE_H * n) <= limit) return WIDE_H * n;
    if (rows < VRAM_H + 256) rows = VRAM_H + 256;
    if ((uint32_t)(rows * n) > limit) rows = (int)(limit / n);
    return rows * n;
}

/* The viewport of an interlocked batch of the wide target or the VRAM copy
 * (drawHiBatch), at `raster` samples per 1x pixel; wideH: the wide target's
 * raster height. Smooth motion's replay takes the same one, so that the
 * device rounds its triangles as it did the live ones. */
void hiBatchViewport(int wide, int wideH, int raster, int* w, int* h) {
    int n = vk.hiN, right = vk.hiWideW * n, bottom = wideH;
    if (!wide && VRAM_W * n > right) right = VRAM_W * n;
    if (!wide && VRAM_H * n > bottom) bottom = VRAM_H * n;
    int half = raster * 2 == n; /* the half-resolution path's exact viewport */
    int scale = half ? n : raster;
    *w = hiViewportSize(right / n * scale) >> half;
    *h = hiViewportSize(bottom / n * scale) >> half;
}

/* A hi-res copy's batch in one render pass (hires_tile.frag), as drawTile's:
 * the vertices (at offset, rasterising where they are: rasterShift 0) within
 * the copy's image, the viewport tw x th and constants c the ordered lists
 * use. */
static OrderedBox tileHiBounds(int wide, const HiVertex* v, uint32_t count, int n, int w, int h) {
    const struct FaceBounds* f = &faceBounds[wide];
    if (f->usable) {
        if (f->right < f->left || f->bottom < f->top) return (OrderedBox){0};
        int x0 = f->left * n, y0 = f->top * n;
        int x1 = (f->right + 1) * n, y1 = (f->bottom + 1) * n;
        return (OrderedBox){
            (int)fmax(x0, fmin(w, floor((double)f->x0*n)-1)),
            (int)fmax(y0, fmin(h, floor((double)f->y0*n)-1)),
            (int)fmin(x1, fmax(0, fmin(w, ceil((double)f->x1*n)+2))),
            (int)fmin(y1, fmax(0, fmin(h, ceil((double)f->y1*n)+2)))};
    }
    OrderedBox box = orderedBatchBounds(v, sizeof(*v), count, n, w, h, offsetof(HiVertex, w));
    VkRect2D clip = hiBatchScissor(v, count, n, w, h);
    int right = clip.offset.x + (int)clip.extent.width, bottom = clip.offset.y + (int)clip.extent.height;
    if (box.x0 < clip.offset.x) box.x0 = clip.offset.x;
    if (box.y0 < clip.offset.y) box.y0 = clip.offset.y;
    if (box.x1 > right) box.x1 = right;
    if (box.y1 > bottom) box.y1 = bottom;
    return box;
}

static int tileHiHasClippedW(int wide, const HiVertex* v, uint32_t count) {
    if (faceBounds[wide].usable) return 0;
    for (uint32_t i = 0; i < count; i++) {
        if (!isfinite(v[i].w) || v[i].w <= 0) return 1;
    }
    return 0;
}

static void tileHiPass(FrameCtx* f, int wide, const HiVertex* v, VkDeviceSize offset, uint32_t count, int tw, int th,
                       int vw, int vh, const HiDrawConstants* c) {
    int n = vk.hiN;
    int iw = wide ? vk.hiWideW * n : VRAM_W * n, ih = wide ? vk.hiWideH * n : VRAM_H * n;
    OrderedBox box = tileHiBounds(wide, v, count, n, iw < tw ? iw : tw, ih < th ? ih : th);
    HiDrawConstants projected;
    int passW = tw, passH = th;
    if (tileHiHasClippedW(wide, v, count) &&
        (uint32_t)vw <= vk.limits.maxViewportDimensions[0] &&
        (uint32_t)vh <= vk.limits.maxViewportDimensions[1]) {
        projected = *c;
        projected.targetW = passW = vw;
        projected.targetH = passH = vh;
        c = &projected;
    }
    /* At 1x (c->n is vk.hiN) the unitScale build draws the same pixels with
     * the scale a constant, as tileHiDepthPass's. */
    int native = hiNativeSamples(v, count);
    VkPipeline pipeline = (native && vk.tileHiNative[0][wide]) ? vk.tileHiNative[0][wide]
                        : (wide ? vk.tileHiWideDraw : vk.tileHiDraw);
    if (n == 1) {
        if (native && vk.tileUnitNative[0][wide]) pipeline = vk.tileUnitNative[0][wide];
        else if (vk.tileUnit[0][wide]) pipeline = vk.tileUnit[0][wide];
    }
    tilePass(f, wide ? vk.hiWideView : vk.hiVramView, VK_NULL_HANDLE, pipeline,
             vk.hiLayout, offset, 0, count, box, passW, passH, iw, ih, c, sizeof(*c));
}

/* A registered scene's batch (hires_tile_depth.frag): as tileHiPass's, with
 * the target's depth plane as the second attachment. */
static void tileHiDepthPass(FrameCtx* f, int wide, const HiVertex* v, VkDeviceSize offset, uint32_t count, int tw,
                            int th, int vw, int vh, const HiDrawConstants* c) {
    int n = vk.hiN, t = wide ? SCENE_WIDE : SCENE_NARROW;
    int iw = wide ? vk.hiWideW * n : VRAM_W * n, ih = wide ? vk.hiWideH * n : VRAM_H * n;
    if (iw > vk.scene.planeW[t]) iw = vk.scene.planeW[t];
    if (ih > vk.scene.planeH[t]) ih = vk.scene.planeH[t];
    OrderedBox box = tileHiBounds(wide, v, count, n, iw < tw ? iw : tw, ih < th ? ih : th);
    HiDrawConstants projected;
    int passW = tw, passH = th;
    if (tileHiHasClippedW(wide, v, count) &&
        (uint32_t)vw <= vk.limits.maxViewportDimensions[0] &&
        (uint32_t)vh <= vk.limits.maxViewportDimensions[1]) {
        projected = *c;
        projected.targetW = passW = vw;
        projected.targetH = passH = vh;
        c = &projected;
    }
    int native = hiNativeSamples(v, count);
    VkPipeline pipeline = (native && vk.tileHiNative[1][wide]) ? vk.tileHiNative[1][wide]
                        : (wide ? vk.tileHiWideDepthDraw : vk.tileHiDepthDraw);
    if (n == 1) {
        if (native && vk.tileUnitNative[1][wide]) pipeline = vk.tileUnitNative[1][wide];
        else if (vk.tileUnit[1][wide]) pipeline = vk.tileUnit[1][wide];
    }
    tilePass(f, wide ? vk.hiWideView : vk.hiVramView, vk.scene.planeView[t],
             pipeline, vk.hiLayout, offset, 0, count, box, passW, passH, iw, ih, c,
             sizeof(*c));
}

/* One bounded device-local buffer shared by the copies. Size it for single-band
 * coverage when device memory comfortably allows (80 MiB holds fused 4x 16:9;
 * 180 MiB holds 4K 9x 16:9 in one band), falling back to 32 MiB on tighter heaps. */
#define HI_MSAA_BYTES (32u << 20)
#define HI_MSAA_STAMP_BYTES (8u << 20)

static int hiMsaaSamplesSupported(int samples) {
    return gvkHiReady() && (samples == 2 || samples == 4) &&
           (vk.limits.framebufferNoAttachmentsSampleCounts & (unsigned)samples) != 0 &&
           (vk.msaa.unavailable & (unsigned)samples) == 0;
}

int gvkMsaaSupported(int samples) {
    return !vk.storageLimit4 && (vk.interlock || vk.orderedEnabled) && hiMsaaSamplesSupported(samples);
}

static int hiMsaaOrderedLayout(void) {
    if (vk.storageLimit4) return 0;
    if (vk.msaa.resolveLayout) return 1;
    VkDescriptorSetLayoutBinding binding = {0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL};
    VkDescriptorSetLayoutCreateInfo di = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = 1, .pBindings = &binding};
    if (vkCreateDescriptorSetLayout(vk.device, &di, NULL, &vk.msaa.storageLayout) != VK_SUCCESS) return 0;
    VkDescriptorSetLayout sets[] = {vk.setLayout, vk.orderedLayout, vk.movieSetLayout, vk.msaa.storageLayout};
    VkPushConstantRange pc = {VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(OrderedMsaaConstants)};
    VkPipelineLayoutCreateInfo pi = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 4, .pSetLayouts = sets, .pushConstantRangeCount = 1, .pPushConstantRanges = &pc};
    return vkCreatePipelineLayout(vk.device, &pi, NULL, &vk.msaa.resolveLayout) == VK_SUCCESS;
}

static VkPipeline hiMsaaCompileResolve(int depth) {
    VkShaderModule module = depth ? shaderModule(orderedDepthMsaaSpv, sizeof(orderedDepthMsaaSpv))
                                 : shaderModule(orderedMsaaSpv, sizeof(orderedMsaaSpv));
    VkComputePipelineCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = vk.msaa.resolveLayout};
    ci.stage = (VkPipelineShaderStageCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
        .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = module, .pName = "main"};
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkResult result = vkCreateComputePipelines(vk.device, pipelineCacheUse(), 1, &ci, NULL, &pipeline);
    vkDestroyShaderModule(vk.device, module, NULL);
    if (result == VK_SUCCESS) return pipeline;
    vkDestroyPipeline(vk.device, pipeline, NULL);
    return VK_NULL_HANDLE;
}

static int hiMsaaScratch(void) {
    if (vk.msaa.set) return 1;
    int ordered = vk.orderedEnabled;
    if (ordered && !hiMsaaOrderedLayout()) {
        vk.msaa.unavailable = 2 | 4;
        return 0;
    }
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(vk.physical, &props);
    VkDeviceSize localHeap = 0;
    for (uint32_t i = 0; i < vk.memProps.memoryHeapCount; i++) {
        if ((vk.memProps.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) &&
            vk.memProps.memoryHeaps[i].size > localHeap)
            localHeap = vk.memProps.memoryHeaps[i].size;
    }
    static const struct { VkDeviceSize total, stamps; } tiers[] = {
        {180u << 20, 36u << 20},
        {80u << 20, 16u << 20},
        {40u << 20, 8u << 20},
        {HI_MSAA_BYTES, HI_MSAA_STAMP_BYTES},
    };
    int start = 3;
    if (!ordered && props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU && localHeap >= (4ull << 30)) start = 0;
    else if (localHeap >= (2ull << 30)) start = 1;
    VkDeviceSize chosen = 0, chosenStamps = 0;
    for (int i = start; i < 4; i++) {
        VkDeviceSize total = tiers[i].total, stamps = tiers[i].stamps;
        VkDeviceSize range = ordered ? total : total - stamps;
        if (range > vk.limits.maxStorageBufferRange) continue;
        if (i < 3) {
            int pct = deviceHeapPercent(total);
            if (pct >= 75) continue;
        }
        if (deviceBuffer(&vk.msaa.scratch, &vk.msaa.memory, total,
                         VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT)) {
            chosen = total;
            chosenStamps = stamps;
            break;
        }
    }
    if (!chosen) {
        vk.msaa.unavailable = 2 | 4;
        return 0;
    }
    vk.msaa.bytes = chosen;
    vk.msaa.stampBytes = chosenStamps;
    VkDescriptorPoolSize size = {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, ordered ? 1 : 3};
    VkDescriptorPoolCreateInfo pi = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pi.maxSets = 1;
    pi.poolSizeCount = 1;
    pi.pPoolSizes = &size;
    if (vkCreateDescriptorPool(vk.device, &pi, NULL, &vk.msaa.pool) == VK_SUCCESS) {
        VkDescriptorSetAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = vk.msaa.pool;
        ai.descriptorSetCount = 1;
        ai.pSetLayouts = ordered ? &vk.msaa.storageLayout : &vk.orderedLayout;
        if (vkAllocateDescriptorSets(vk.device, &ai, &vk.msaa.set) == VK_SUCCESS) {
            VkDescriptorBufferInfo bi[2] = {{vk.msaa.scratch, 0, chosenStamps},
                {vk.msaa.scratch, chosenStamps, chosen - chosenStamps}};
            VkWriteDescriptorSet writes[2] = {{0}};
            uint32_t count = ordered ? 1 : 2;
            if (ordered) bi[0].range = chosen;
            for (uint32_t i = 0; i < count; i++) {
                writes[i] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                    .dstSet = vk.msaa.set, .dstBinding = i, .descriptorCount = 1,
                    .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &bi[i]};
            }
            vkUpdateDescriptorSets(vk.device, count, writes, 0, NULL);
            gpuLog("scene MSAA: %u MiB sample buffer", (unsigned)(chosen >> 20));
            return 1;
        }
    }
    vkDestroyDescriptorPool(vk.device, vk.msaa.pool, NULL);
    vkDestroyBuffer(vk.device, vk.msaa.scratch, NULL);
    vkFreeMemory(vk.device, vk.msaa.memory, NULL);
    vk.msaa.pool = VK_NULL_HANDLE;
    vk.msaa.set = VK_NULL_HANDLE;
    vk.msaa.scratch = VK_NULL_HANDLE;
    vk.msaa.memory = VK_NULL_HANDLE;
    vk.msaa.bytes = vk.msaa.stampBytes = 0;
    vk.msaa.unavailable = 2 | 4;
    return 0;
}

static VkPipeline hiMsaaCompileDraw(int samples, int ordered, int depth, int coarse, int wide, int native) {
    typedef struct { const uint32_t* code; size_t bytes; } Stage;
#define MSAA_STAGE(name) {name##Spv, sizeof(name##Spv)}
    static const Stage vertex[2][2][2] = {
        {{MSAA_STAGE(hiresVert), MSAA_STAGE(hiresWideVert)},
         {MSAA_STAGE(hiresCoarseVert), MSAA_STAGE(hiresWideCoarseVert)}},
        {{MSAA_STAGE(hiresDepthVert), MSAA_STAGE(hiresWideDepthVert)},
         {MSAA_STAGE(hiresCoarseDepthVert), MSAA_STAGE(hiresWideCoarseDepthVert)}},
    };
    static const Stage fragment[2][2][2] = {
        {{MSAA_STAGE(hiresMsaaFrag), MSAA_STAGE(hiresWideMsaaFrag)},
         {MSAA_STAGE(hiresCoarseMsaaFrag), MSAA_STAGE(hiresWideCoarseMsaaFrag)}},
        {{MSAA_STAGE(hiresDepthMsaaFrag), MSAA_STAGE(hiresWideDepthMsaaFrag)},
         {MSAA_STAGE(hiresCoarseDepthMsaaFrag), MSAA_STAGE(hiresWideCoarseDepthMsaaFrag)}},
    };
    static const Stage orderedVertex[2][2][2] = {
        {{MSAA_STAGE(hires_ordered_vert), MSAA_STAGE(hires_wide_ordered_vert)},
         {MSAA_STAGE(hiresCoarseOrderedVert), MSAA_STAGE(hiresWideCoarseOrderedVert)}},
        {{MSAA_STAGE(hiresOrderedDepthVert), MSAA_STAGE(hiresWideOrderedDepthVert)},
         {MSAA_STAGE(hiresCoarseOrderedDepthVert), MSAA_STAGE(hiresWideCoarseOrderedDepthVert)}},
    };
    static const Stage orderedFragment[2][2][2] = {
        {{MSAA_STAGE(hiresOrderedMsaa), MSAA_STAGE(hiresWideOrderedMsaa)},
         {MSAA_STAGE(hiresCoarseOrderedMsaa), MSAA_STAGE(hiresWideCoarseOrderedMsaa)}},
        {{MSAA_STAGE(hiresOrderedDepthMsaa), MSAA_STAGE(hiresWideOrderedDepthMsaa)},
         {MSAA_STAGE(hiresCoarseOrderedDepthMsaa), MSAA_STAGE(hiresWideCoarseOrderedDepthMsaa)}},
    };
#undef MSAA_STAGE
    Stage vs = (ordered ? orderedVertex : vertex)[depth][coarse][wide];
    Stage fs = (ordered ? orderedFragment : fragment)[depth][coarse][wide];
    HiVariant variant = (!ordered && !coarse && native) ? HI_NATIVE_TRUE : HI_GENERAL;
    return makeHiPipeline(vs.code, vs.bytes, fs.code, fs.bytes, 3, depth, variant,
                          (VkSampleCountFlagBits)samples, VK_FALSE);
}

/* Compile the saved settings during startup. The worker owns its results
 * until joined and only reads the device and immutable pipeline layouts. */
static struct {
    SDL_Thread* thread;
    int samples, ordered;
    unsigned drawMask, nativeMask, resolveMask;
    VkPipeline draw[2][2][2], nativeDraw[2][2], resolve[2];
    uint64_t elapsed;
} msaaBuild;

static unsigned hiMsaaDrawBit(int depth, int coarse, int wide) {
    return 1u << (4 * depth + 2 * coarse + wide);
}

static unsigned hiMsaaNativeBit(int depth, int wide) {
    return 1u << (2 * depth + wide);
}

typedef struct {
    int depth, coarse, wide, native;
} MsaaDrawTask;

typedef struct {
    MsaaDrawTask tasks[12];
    int count;
    SDL_AtomicInt next;
} MsaaDrawPool;

static int SDLCALL hiMsaaDrawWorker(void* arg) {
    MsaaDrawPool* pool = arg;
    for (;;) {
        if (closingDevice()) break;
        int idx = SDL_AddAtomicInt(&pool->next, 1);
        if (idx >= pool->count) break;
        MsaaDrawTask t = pool->tasks[idx];
        VkPipeline p = hiMsaaCompileDraw(msaaBuild.samples, msaaBuild.ordered, t.depth, t.coarse, t.wide, t.native);
        if (t.native) msaaBuild.nativeDraw[t.depth][t.wide] = p;
        else msaaBuild.draw[t.depth][t.coarse][t.wide] = p;
    }
    return 0;
}

static int SDLCALL hiMsaaBuildRun(void* unused) {
    (void)unused;
    uint64_t start = SDL_GetTicksNS();
    MsaaDrawPool pool = {0};
    for (int depth = 0; depth < 2 && !closingDevice(); ++depth) {
        if (msaaBuild.resolveMask & (1u << depth)) {
            msaaBuild.resolve[depth] = hiMsaaCompileResolve(depth);
            if (!msaaBuild.resolve[depth]) continue;
        }
        for (int coarse = 0; coarse < 2; ++coarse) for (int wide = 0; wide < 2; ++wide) {
            if (msaaBuild.drawMask & hiMsaaDrawBit(depth, coarse, wide))
                pool.tasks[pool.count++] = (MsaaDrawTask){depth, coarse, wide, 0};
        }
        for (int wide = 0; wide < 2; ++wide) {
            if (msaaBuild.nativeMask & hiMsaaNativeBit(depth, wide))
                pool.tasks[pool.count++] = (MsaaDrawTask){depth, 0, wide, 1};
        }
    }
    int workers = 0;
    SDL_Thread* threads[5] = {NULL};
    int want = (!closingDevice() && pool.count > 1 && vkParallelPipelines()) ? pool.count - 1 : 0;
    int cap = (vk.intelMesa && pipelineCacheTaken() == 0 && SDL_GetNumLogicalCPUCores() >= 8) ? 5 : 3;
    if (want > cap) want = cap;
    for (int i = 0; i < want; ++i) {
        threads[i] = hostThreadCreate(hiMsaaDrawWorker, "scene MSAA worker", &pool);
        if (threads[i]) workers++;
    }
    hiMsaaDrawWorker(&pool);
    for (int i = 0; i < want; ++i)
        if (threads[i]) SDL_WaitThread(threads[i], NULL);
    (void)workers;
    msaaBuild.elapsed = SDL_GetTicksNS() - start;
    return 0;
}

static void hiMsaaBuildFinish(void) {
    uint64_t start = SDL_GetTicksNS();
    if (msaaBuild.thread) SDL_WaitThread(msaaBuild.thread, NULL);
    else hiMsaaBuildRun(NULL);
    double wait = (SDL_GetTicksNS() - start) / 1e6;
    int rate = msaaBuild.samples == 4;
    for (int depth = 0; depth < 2; ++depth) {
        if (msaaBuild.resolveMask & (1u << depth)) {
            vk.msaa.resolve[depth] = msaaBuild.resolve[depth];
            if (!vk.msaa.resolve[depth]) vk.msaa.failedResolve |= 1u << depth;
        }
        for (int coarse = 0; coarse < 2; ++coarse) for (int wide = 0; wide < 2; ++wide) {
            unsigned bit = hiMsaaDrawBit(depth, coarse, wide);
            if (!(msaaBuild.drawMask & bit)) continue;
            VkPipeline pipeline = msaaBuild.draw[depth][coarse][wide];
            vk.msaa.draw[rate][depth][coarse][wide] = pipeline;
            if (!pipeline) vk.msaa.failedDraw[rate] |= bit;
        }
        for (int wide = 0; wide < 2; ++wide) {
            unsigned bit = hiMsaaNativeBit(depth, wide);
            if (!(msaaBuild.nativeMask & bit)) continue;
            VkPipeline pipeline = msaaBuild.nativeDraw[depth][wide];
            vk.msaa.nativeDraw[rate][depth][wide] = pipeline;
            if (!pipeline) vk.msaa.failedNative[rate] |= bit;
        }
    }
    gpuLog("scene MSAA: %dx startup pipeline preparation %.1f ms (%.1f ms waiting)",
           msaaBuild.samples, msaaBuild.elapsed / 1e6, wait);
    memset(&msaaBuild, 0, sizeof(msaaBuild));
}

static void hiMsaaPrepare(int ordered, int wait) {
    if (msaaBuild.thread && !wait) return;
    int samples = hiresSceneMsaa();
    if (!hiMsaaSamplesSupported(samples)) return;
    int upscale = hiresStartupScale();
    if (upscale == 1) return;
    /* Only the layouts are needed while the backend's pipelines compile.
     * Allocate the sample buffer once the chosen renderer is ready. */
    if (wait) {
        if (!hiMsaaScratch()) return;
    } else if (ordered && !hiMsaaOrderedLayout()) {
        vk.msaa.unavailable = 2 | 4;
        return;
    }
    if (msaaBuild.thread) hiMsaaBuildFinish();
    int raster = hiresSceneScale();
    int coarsePossible = raster ? upscale == 0 || raster < upscale :
        !ordered && hiresCoarseLarge() && (upscale == 0 || upscale >= 4);
    /* Warm the configured grid once. Auto can cross a raster cap as the
     * window or GPU budget changes. The legacy half-size path can use both
     * grids in the same frame. */
    int fullPossible = !raster || (!upscale && raster > 1) || (upscale >= 2 && raster >= upscale);
    int rate = samples == 4;
    int depths = sceneWantsCopy() ? 2 : 1;
    for (int depth = 0; depth < depths; ++depth) {
        if (ordered && !vk.msaa.resolve[depth]) {
            if (vk.msaa.failedResolve & (1u << depth)) continue;
            msaaBuild.resolveMask |= 1u << depth;
        }
        for (int coarse = 0; coarse < 2; ++coarse) {
            if (!(coarse ? coarsePossible : fullPossible)) continue;
            for (int wide = 0; wide < 2; ++wide) {
                unsigned bit = hiMsaaDrawBit(depth, coarse, wide);
                if (!vk.msaa.draw[rate][depth][coarse][wide] && !(vk.msaa.failedDraw[rate] & bit))
                    msaaBuild.drawMask |= bit;
            }
        }
        if (!ordered && fullPossible) {
            for (int wide = 0; wide < 2; ++wide) {
                unsigned bit = hiMsaaNativeBit(depth, wide);
                if (!vk.msaa.nativeDraw[rate][depth][wide] && !(vk.msaa.failedNative[rate] & bit))
                    msaaBuild.nativeMask |= bit;
            }
        }
    }
    if (!msaaBuild.drawMask && !msaaBuild.nativeMask && !msaaBuild.resolveMask) return;
    msaaBuild.samples = samples;
    msaaBuild.ordered = ordered;
    if (!wait) msaaBuild.thread = hostThreadCreate(hiMsaaBuildRun, "scene MSAA", NULL);
    if (wait) hiMsaaBuildFinish();
    else if (!msaaBuild.thread) memset(&msaaBuild, 0, sizeof(msaaBuild));
}

/* Finish before the game's clock starts, including settings selected on
 * the setup screen since Vulkan started preparing the saved settings. */
void gpuPrepareSceneMsaa(void) {
    if (gvkMsaaSupported(hiresSceneMsaa())) hiMsaaPrepare(vk.orderedEnabled, 1);
}

VkPipeline hiMsaaPipeline(int samples, int depth, int coarse, int wide) {
    if (!gvkMsaaSupported(samples)) return VK_NULL_HANDLE;
    if (msaaBuild.thread) hiMsaaBuildFinish();
    int rate = samples == 4;
    VkPipeline* pipeline = &vk.msaa.draw[rate][depth][coarse][wide];
    unsigned bit = hiMsaaDrawBit(depth, coarse, wide);
    int scratch = hiMsaaScratch();
    if (scratch && !*pipeline && !(vk.msaa.failedDraw[rate] & bit)) {
        if (vk.orderedEnabled && !vk.msaa.resolve[depth] && !(vk.msaa.failedResolve & (1u << depth)))
            vk.msaa.resolve[depth] = hiMsaaCompileResolve(depth);
        if (!vk.orderedEnabled || vk.msaa.resolve[depth])
            *pipeline = hiMsaaCompileDraw(samples, vk.orderedEnabled, depth, coarse, wide, 0);
    }
    if (!scratch || !*pipeline || (vk.orderedEnabled && !vk.msaa.resolve[depth])) {
        vk.msaa.unavailable |= (unsigned)samples;
        gpuLog("scene MSAA: %dx unavailable", samples);
        return VK_NULL_HANDLE;
    }
    return *pipeline;
}

static VkPipeline hiMsaaNativePipeline(int samples, int depth, int wide) {
    if (vk.orderedEnabled || !gvkMsaaSupported(samples)) return VK_NULL_HANDLE;
    if (msaaBuild.thread) hiMsaaBuildFinish();
    int rate = samples == 4;
    unsigned bit = hiMsaaNativeBit(depth, wide);
    VkPipeline* pipeline = &vk.msaa.nativeDraw[rate][depth][wide];
    if (!hiMsaaScratch()) return VK_NULL_HANDLE;
    if (!*pipeline && !(vk.msaa.failedNative[rate] & bit)) {
        *pipeline = hiMsaaCompileDraw(samples, 0, depth, 0, wide, 1);
        if (!*pipeline) vk.msaa.failedNative[rate] |= bit;
    }
    return *pipeline;
}

static VkPipeline hiSharedMsaaPipeline(int samples, int depth, int native) {
    if (vk.orderedEnabled || !hiShared.layout || !gvkMsaaSupported(samples)) return VK_NULL_HANDLE;
    if (hiSharedThread) hiSharedReady();
    if (!hiMsaaScratch()) return VK_NULL_HANDLE;
    int rate = samples == 4;
    unsigned bit = (unsigned)((native ? 2 : 0) + depth);
    VkPipeline* slot = native ? &hiShared.nativeMsaa[rate][depth] : &hiShared.msaa[rate][depth];
    if (!*slot && !(hiShared.failedMsaa[rate] & (1u << bit))) {
        *slot = hiSharedCompileMsaa(samples, depth, native);
        if (!*slot) hiShared.failedMsaa[rate] |= 1u << bit;
    }
    return *slot;
}

static void hiDrawState(VkCommandBuffer cmd, VkPipeline pipeline, VkDescriptorSet target, VkDescriptorSet depth,
                        const HiDrawConstants* c) {
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, hiPipelineFor(pipeline));
    VkDescriptorSet sets[] = {target, depth};
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vk.hiLayout, 0, depth ? 2 : 1, sets, 0, NULL);
    VkViewport viewport = {0, 0, (float)c->targetW, (float)c->targetH, 0, 1};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
}

static uint32_t hiMsaaEpoch(VkCommandBuffer cmd) {
    if (vk.msaa.epoch == 0) {
        vkCmdFillBuffer(cmd, vk.msaa.scratch, 0, vk.msaa.stampBytes, 0);
        rasterBarrier(cmd);
    }
    return ++vk.msaa.epoch;
}

static unsigned hiMsaaPoints(int samples) {
    VkDeviceSize bytes = (vk.msaa.bytes - vk.msaa.stampBytes) / (unsigned)samples;
    if (bytes > vk.msaa.stampBytes) bytes = vk.msaa.stampBytes;
    return (unsigned)(bytes / sizeof(uint32_t));
}

void hiOrderedMsaaDraw(FrameCtx* f, const HiVertex* v, VkDeviceSize offset, uint32_t count,
                              int w, int h, int wide, VkDescriptorSet target, VkDescriptorSet depth,
                              const HiDrawConstants* draw, VkPipeline pipeline, int samples) {
    /* Scratch indexes copy pixels. Keep each band alive through the whole
     * run, including every 64-triangle group and each smaller list stripe. */
    int n = draw->n, raster = draw->rasterScale;
    VkRect2D clip = hiMsaaScissor(v, count, n, w, h);
    if (!clip.extent.width || !clip.extent.height) return;
    int rows = hiMsaaPoints(samples) / clip.extent.width;
    int bottom = clip.offset.y + (int)clip.extent.height;
    OrderedMsaaBand band = {.collect = pipeline, .viewportW = draw->targetW, .viewportH = draw->targetH,
        .constants = {.depth = {draw->depthX, draw->depthY, draw->depthW, draw->depthH},
            .x = clip.offset.x, .stride = clip.extent.width, .samples = (uint32_t)samples,
            .sampleBase = (uint32_t)(vk.msaa.stampBytes / sizeof(uint32_t))}};
    for (int y = clip.offset.y; y < bottom; y += rows) {
        int end = bottom - y < rows ? bottom : y + rows;
        band.clip = (OrderedBox){clip.offset.x, y, clip.offset.x + (int)clip.extent.width, end};
        band.constants.y = y;
        band.constants.epoch = hiMsaaEpoch(f->cmd);
        drawOrdered(f, v, sizeof(*v), offset, 0, count, n, raster, w, h, wide ? 3 : 2,
                    draw, sizeof(*draw), target, depth, &draw->depthX, &band);
    }
}

void hiMsaaDraw(VkCommandBuffer cmd, VkPipeline pipeline, VkDescriptorSet target, VkDescriptorSet depth,
                       VkRect2D clip, HiDrawConstants* c, int samples, uint32_t first, uint32_t count) {
    if (!clip.extent.width || !clip.extent.height) return;
    hiDrawState(cmd, pipeline, target, depth, c);
    int scale = c->rasterScale, n = c->n;
    /* The scissor starts and ends on native pixel boundaries. A coarse row
     * expands to fine rows starting at ceil(y * n / scale). Size the buffer
     * for those fine pixels so mixed-scale blending stays exact. */
    c->sampleX = clip.offset.x * n / scale;
    int single = count == 3;
    c->sampleStride = single ? 0 : (int)clip.extent.width * n / scale;
    int maxRows = single ? (int)clip.extent.height : ((int)hiMsaaPoints(samples) / c->sampleStride) * scale / n;
    int bottom = clip.offset.y + (int)clip.extent.height;
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vk.hiLayout, 2, 1, &vk.msaa.set, 0, NULL);
    VkRenderingInfo ri = {.sType = VK_STRUCTURE_TYPE_RENDERING_INFO, .layerCount = 1};
    while (clip.offset.y < bottom) {
        int rows = bottom - clip.offset.y;
        if (rows > maxRows) rows = maxRows;
        clip.extent.height = (uint32_t)rows;
        c->sampleEpoch = single ? 0 : hiMsaaEpoch(cmd);
        c->sampleY = (clip.offset.y * n + scale - 1) / scale;
        ri.renderArea = clip;
        vkCmdBeginRendering(cmd, &ri);
        vkCmdSetScissor(cmd, 0, 1, &clip);
        vkCmdPushConstants(cmd, vk.hiLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(*c), c);
        vkCmdDraw(cmd, count, 1, first, 0);
        vkCmdEndRendering(cmd);
        clip.offset.y += rows;
        if (clip.offset.y < bottom) rasterBarrier(cmd);
    }
}

/* ---- the lists' direct passes: a batch (setup and the reasons: hiDirectMake) ----
 *
 * What a triangle's fragments ask of the pixel under them (hires.frag
 * hiPixel, hiKeeps), by its first vertex, the one the flat inputs come from:
 *   1  nothing, and the pixel ends up not covered: a fill, resolved words;
 *   2  nothing, and it ends up covered: an opaque face;
 *   3  only whether a face covers it already: a seam strip;
 *   0  its colour, mask bit or coverage: blended, mask-checked, a smooth
 *      text edge (the overlay filter, sample[3]'s 4), a sprite or the HUD
 *      (they keep the pixel's coverage). The lists. Also a triangle
 *      rasterised away from its pixels (rasterShift; a live batch's are 0
 *      here, a replay's may not be): the scratch image's pixel is the
 *      fragment's own position. */
static int hiDirectClass(const HiVertex* t) {
    uint32_t mode = t->mode;
    uint32_t samp = t->sample[3] & 255u;
    if ((mode & DRAW_CHECK_MASK) || samp == 4u || samp == 5u || t->rasterShift) return 0;
    if ((mode & DRAW_TEXTURED) && ((mode >> DRAW_MOD_BLUR_SHIFT) & 3u) != 0u) return 0;
    if (((mode >> DRAW_MOD_PS1_SHIFT) & 3u) != 0u) return 0;
    if (mode & (DRAW_FILL | DRAW_RESOLVED)) return (mode & DRAW_FRINGE) ? 0 : 1;
    if (mode & DRAW_SEMI) return 0;
    if (mode & DRAW_FRINGE) return 3;
    if (mode & DRAW_SURFACE) return 2;
    return 4;
}

/* One scratch image (R32_UINT: a colour attachment the copy back reads). */
static int hiDirectImage(int w, int h, VkFormat format, VkImage* image, VkDeviceMemory* memory, VkImageView* view) {
    VkImageCreateInfo ii = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = format;
    ii.extent = (VkExtent3D){(uint32_t)w, (uint32_t)h, 1};
    ii.mipLevels = 1;
    ii.arrayLayers = 1;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    int priority = format == VK_FORMAT_D16_UNORM;
    ii.usage = priority ? (VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT) :
                          VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_STORAGE_BIT;
    ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    *image = VK_NULL_HANDLE; *memory = VK_NULL_HANDLE; *view = VK_NULL_HANDLE;
    if (vkCreateImage(vk.device, &ii, NULL, image) != VK_SUCCESS) { *image = VK_NULL_HANDLE; return 0; }
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(vk.device, *image, &req);
    VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    uint32_t memIdx = UINT32_MAX;
    if (priority) {
        VkMemoryPropertyFlags lazy = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT;
        for (uint32_t i = 0; i < vk.memProps.memoryTypeCount; i++) {
            if ((req.memoryTypeBits & (1u << i)) && (vk.memProps.memoryTypes[i].propertyFlags & lazy) == lazy) {
                memIdx = i;
                break;
            }
        }
    }
    ai.memoryTypeIndex = memIdx != UINT32_MAX ? memIdx : findMemory(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0);
    if (vkAllocateMemory(vk.device, &ai, NULL, memory) != VK_SUCCESS) *memory = VK_NULL_HANDLE;
    if (*memory != VK_NULL_HANDLE && vkBindImageMemory(vk.device, *image, *memory, 0) == VK_SUCCESS) {
        VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = *image;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = format;
        vi.subresourceRange = colorRange;
        if (priority) vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        if (vkCreateImageView(vk.device, &vi, NULL, view) != VK_SUCCESS) *view = VK_NULL_HANDLE;
    }
    if (*view != VK_NULL_HANDLE) return 1;
    destroyImage(image, memory, view);
    return 0;
}

/* The scratch images, at least w x h: the words, and with `depth` the
 * depths beside them. Larger ones (or the first depths) are new images with
 * a set of their own: the commands recorded so far name the old ones, which
 * go when every frame context has finished them (hiFrameDone). 0: no room
 * (the device's, the pool's, HI_DIRECT_BYTES an image): the lists draw the
 * segment. */
static int hiDirectScratch(VkCommandBuffer cmd, int w, int h, int depth) {
    /* Ones made at another scale are not kept: the next are sized for this one alone. */
    int same = vk.direct.image != VK_NULL_HANDLE && vk.direct.n == vk.hiN;
    int haveW = same ? vk.direct.w : 0, haveH = same ? vk.direct.h : 0;
    depth = depth || (same && vk.direct.depthImage != VK_NULL_HANDLE);
    if (haveW >= w && haveH >= h && (!depth || vk.direct.depthImage != VK_NULL_HANDLE)) return 1;
    /* Whole 256-pixel steps: a draw area a little larger is not a new image. */
    w = ((w > haveW ? w : haveW) + 255) & ~255;
    h = ((h > haveH ? h : haveH) + 255) & ~255;
    if ((uint32_t)w > vk.limits.maxImageDimension2D || (uint32_t)h > vk.limits.maxImageDimension2D ||
        (uint64_t)w * (uint64_t)h * 4 > HI_DIRECT_BYTES || vk.direct.sets == HI_DIRECT_SETS ||
        (vk.direct.refusedW && w >= vk.direct.refusedW && h >= vk.direct.refusedH)) return 0;
    int slots = (int)(sizeof(vk.direct.retired) / sizeof(vk.direct.retired[0])), spare = 0;
    for (int i = 0; i < slots; i++) spare += vk.direct.retired[i].image == VK_NULL_HANDLE;
    if (spare < 2) return 0; /* until a frame context finishes */
    VkImage image, depthImage = VK_NULL_HANDLE;
    VkDeviceMemory memory, depthMemory = VK_NULL_HANDLE;
    VkImageView view, depthView = VK_NULL_HANDLE;
    int made = hiDirectImage(w, h, VK_FORMAT_R32_UINT, &image, &memory, &view);
    if (made && depth && !hiDirectImage(w, h, VK_FORMAT_R32_UINT, &depthImage, &depthMemory, &depthView)) made = 0;
    if (!made || !hiDirectSet(view, depthView)) {
        destroyImage(&image, &memory, &view);
        destroyImage(&depthImage, &depthMemory, &depthView);
        vk.direct.refusedW = w; vk.direct.refusedH = h;
        gpuWarnOnce("direct-scratch", "vulkan: no room for %dx%d direct pass images; those batches take the lists", w, h);
        return 0;
    }
    for (int old = 0; old < 2; old++) {
        if ((old ? vk.direct.depthImage : vk.direct.image) == VK_NULL_HANDLE) continue;
        int slot = 0;
        while (vk.direct.retired[slot].image != VK_NULL_HANDLE) slot++; /* two are free (above) */
        vk.direct.retired[slot].image = old ? vk.direct.depthImage : vk.direct.image;
        vk.direct.retired[slot].memory = old ? vk.direct.depthMemory : vk.direct.memory;
        vk.direct.retired[slot].view = old ? vk.direct.depthView : vk.direct.view;
        vk.direct.retired[slot].pending = (1u << FRAMES) - 1;
    }
    vk.direct.image = image; vk.direct.memory = memory; vk.direct.view = view;
    vk.direct.depthImage = depthImage; vk.direct.depthMemory = depthMemory; vk.direct.depthView = depthView;
    vk.direct.w = w; vk.direct.h = h; vk.direct.n = vk.hiN;
    toGeneral(cmd, image);
    toGeneral(cmd, depthImage);
    return 1;
}

/* Actual scene depth is still stored in the R32_UINT colour attachment.
 * This transient D16 image holds only the primitive rank. Reusing it for
 * another pass clears the new pass's bounds before drawing. */
static int hiPriorityScratch(VkCommandBuffer cmd, int w, int h) {
    if (vk.direct.priorityW >= w && vk.direct.priorityH >= h) return 1;
    if (vk.direct.priorityRefused) return 0;
    int slot = 0;
    if (vk.direct.priorityImage) {
        int slots = (int)(sizeof(vk.direct.retired) / sizeof(*vk.direct.retired));
        while (slot < slots && vk.direct.retired[slot].image != VK_NULL_HANDLE) slot++;
        if (slot == slots) return 0;
    }
    w = ((w > vk.direct.priorityW ? w : vk.direct.priorityW) + 255) & ~255;
    h = ((h > vk.direct.priorityH ? h : vk.direct.priorityH) + 255) & ~255;
    VkImage image;
    VkDeviceMemory memory;
    VkImageView view;
    if ((uint64_t)w * h * 2 > HI_DIRECT_BYTES / 2 || !hiDirectImage(w, h, VK_FORMAT_D16_UNORM, &image, &memory, &view)) {
        vk.direct.priorityRefused = 1;
        return 0;
    }
    if (vk.direct.priorityImage) {
        vk.direct.retired[slot].image = vk.direct.priorityImage;
        vk.direct.retired[slot].memory = vk.direct.priorityMemory;
        vk.direct.retired[slot].view = vk.direct.priorityView;
        vk.direct.retired[slot].pending = (1u << FRAMES) - 1;
    }
    vk.direct.priorityImage = image;
    vk.direct.priorityMemory = memory;
    vk.direct.priorityView = view;
    vk.direct.priorityW = w;
    vk.direct.priorityH = h;
    VkImageMemoryBarrier2 barrier = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
        .dstStageMask = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
        .dstAccessMask = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
        .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        .newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = image,
        .subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1},
    };
    VkDependencyInfo dep = {
        .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .imageMemoryBarrierCount = 1, .pImageMemoryBarriers = &barrier,
    };
    vkCmdPipelineBarrier2(cmd, &dep);
    return 1;
}

/* The native shader's opaque and unchecked writes can use attachment
 * ordering as the display copies do. A uint scratch word distinguishes all
 * 16-bit native words, including 0xffff, from an untouched pixel. */
static int nativeDirect(FrameCtx* f, const GpuVertex* v, VkDeviceSize offset, uint32_t count, int wide) {
    int w = wide ? WIDE_W : VRAM_W, h = wide ? WIDE_H : VRAM_H;
    OrderedBox box = orderedBatchBounds(v, sizeof(*v), count, 1, w, h, 0);
    if (box.x0 >= box.x1 || box.y0 >= box.y1) return 1;
    VkCommandBuffer cmd = f->cmd;
    if (!hiDirectScratch(cmd, box.x1, box.y1, 0)) return 0;
    fullBarrier(cmd);
    VkRenderingAttachmentInfo color = {
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = vk.direct.view, .imageLayout = VK_IMAGE_LAYOUT_GENERAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        .clearValue.color.uint32 = {UINT32_MAX, 0, 0, 0},
    };
    VkRenderingInfo ri = {
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .renderArea = {{box.x0, box.y0}, {(uint32_t)(box.x1 - box.x0), (uint32_t)(box.y1 - box.y0)}},
        .layerCount = 1, .colorAttachmentCount = 1, .pColorAttachments = &color,
    };
    vkCmdBeginRendering(cmd, &ri);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vk.direct.nativeDraw[wide]);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vk.pipelineLayout, 0, 1, &f->set, 0, NULL);
    vkCmdBindVertexBuffers(cmd, 0, 1, &f->vertices.buffer, &offset);
    VkViewport viewport = {0, 0, (float)w, (float)h, 0, 1};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &ri.renderArea);
    vkCmdDraw(cmd, count, 1, 0, 0);
    vkCmdEndRendering(cmd);
    fullBarrier(cmd);
    struct { int32_t x, y, w, h; uint32_t wide, strips; } copy = {
        box.x0, box.y0, box.x1 - box.x0, box.y1 - box.y0, (uint32_t)wide, 0,
    };
    VkDescriptorSet sets[2] = {f->set, vk.direct.set};
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, vk.direct.nativeCopy);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, vk.direct.copyLayout, 0, 2, sets, 0, NULL);
    vkCmdPushConstants(cmd, vk.direct.copyLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(copy), &copy);
    vkCmdDispatch(cmd, ((uint32_t)copy.w + 7) / 8, ((uint32_t)copy.h + 7) / 8, 1);
    fullBarrier(cmd);
    vk.direct.nativePasses++;
    return 1;
}

static int nativeDirectOpaque(const GpuVertex* v) {
    return (v->mode & (DRAW_SEMI | DRAW_CHECK_MASK)) == 0;
}

static uint32_t nativeRectPrefix(const GpuVertex* v, uint32_t count) {
    OrderedBox boxes[128];
    uint32_t used = 0, i = 0;
    while (i + 6 <= count && used < SDL_arraysize(boxes)) {
        const GpuVertex* t = v + i;
        if (!orderedIndependent(t, sizeof(*t), 6, 0)) break;
        OrderedBox box = {INT_MAX, INT_MAX, INT_MIN, INT_MIN};
        int ok = 1;
        for (int k = 0; k < 6; k++) {
            if (!isfinite(t[k].x) || !isfinite(t[k].y) ||
                fabsf(t[k].x) > WIDE_W || fabsf(t[k].y) > WIDE_H ||
                t[k].x != (int)t[k].x || t[k].y != (int)t[k].y) { ok = 0; break; }
            int x = (int)t[k].x, y = (int)t[k].y;
            if (x < box.x0) box.x0 = x;
            if (x > box.x1) box.x1 = x;
            if (y < box.y0) box.y0 = y;
            if (y > box.y1) box.y1 = y;
        }
        if (!ok || box.x0 >= box.x1 || box.y0 >= box.y1) break;
        int overlap = 0;
        for (uint32_t j = 0; j < used; j++) {
            if (!(box.x0 >= boxes[j].x1 || box.x1 <= boxes[j].x0 || box.y0 >= boxes[j].y1 || box.y1 <= boxes[j].y0)) {
                overlap = 1;
                break;
            }
        }
        if (overlap) break;
        boxes[used++] = box;
        i += 6;
    }
    return used >= 4 ? i : 0;
}

static void drawOrderedNative(FrameCtx* f, const GpuVertex* src, VkDeviceSize offset, uint32_t count, int wide) {
    enum { MIN_DIRECT_VERTICES = 12 };
    int w = wide ? WIDE_W : VRAM_W, h = wide ? WIDE_H : VRAM_H;
    if (count >= 24 && count % 3 == 0) {
        VkViewport vp = {0, 0, (float)w, (float)h, 0, 1};
        for (int layer = 0; layer < 4 && count >= 24; layer++) {
            uint32_t prefix = nativeRectPrefix(src, count);
            if (!prefix) break;
            drawIndependent(f, src, sizeof(*src), offset, prefix, 1, vp, w, h, wide, 0, NULL, 0, f->set, VK_NULL_HANDLE);
            src += prefix;
            offset += (VkDeviceSize)prefix * sizeof(*src);
            count -= prefix;
        }
        if (!count) return;
    }
    if (count < MIN_DIRECT_VERTICES || !vk.direct.nativeDraw[wide] || !vk.direct.nativeCopy) {
        drawOrdered(f, src, sizeof(*src), offset, 0, count, 1, 1, w, h, wide, NULL, 0, f->set, VK_NULL_HANDLE, NULL, NULL);
        return;
    }
    for (uint32_t start = 0; start < count;) {
        uint32_t end = start;
        int direct = count - start >= 3 && nativeDirectOpaque(src + start);
        while (count - end >= 3 && nativeDirectOpaque(src + end) == direct) end += 3;
        if (count - end < 3) end = count; /* the rasterizer ignores incomplete triangles */
        uint32_t n = end - start;
        VkDeviceSize at = offset + (VkDeviceSize)start * sizeof(*src);
        if (!direct || n < MIN_DIRECT_VERTICES || !nativeDirect(f, src + start, at, n, wide))
            drawOrdered(f, src + start, sizeof(*src), at, 0, n, 1, 1, w, h, wide, NULL, 0, f->set, VK_NULL_HANDLE, NULL, NULL);
        start = end;
    }
}

/* What hiDirectSegment gathers of one pass's triangles for its box: as
 * tileHiBounds' general case (orderedBatchBounds within hiBatchScissor). */
typedef struct {
    float lo[2], hi[2];
    int whole;    /* a vertex not finite, or with no positive W: the target */
    int tinyW;    /* reject synthetic depths that could lose precision */
    int unclipped; /* a fill or resolved words: the shader's clip does not hold them */
    int left, top, right, bottom; /* the clip rectangles' union, 1x pixels, inclusive */
} HiDirectBounds;

static void hiDirectNote(HiDirectBounds* b, const HiVertex* t) {
    for (int k = 0; k < 3; k++) {
        const HiVertex* v = &t[k];
        if (!isfinite(v->x) || !isfinite(v->y) || !isfinite(v->w) || v->w <= 0) b->whole = 1;
        else {
            if (v->x < b->lo[0]) b->lo[0] = v->x;
            if (v->x > b->hi[0]) b->hi[0] = v->x;
            if (v->y < b->lo[1]) b->lo[1] = v->y;
            if (v->y > b->hi[1]) b->hi[1] = v->y;
        }
        if (v->w < 0.000244140625f) b->tinyW = 1;
        if (v->mode & (DRAW_FILL | DRAW_RESOLVED)) { b->unclipped = 1; continue; }
        int left = (int)(v->clipMin & 65535), top = (int)(v->clipMin >> 16);
        int right = (int)(v->clipMax & 65535), bottom = (int)(v->clipMax >> 16);
        if (left > right || top > bottom) continue;
        if (left < b->left) b->left = left;
        if (top < b->top) b->top = top;
        if (right > b->right) b->right = right;
        if (bottom > b->bottom) b->bottom = bottom;
    }
}

static OrderedBox hiDirectBox(const HiDirectBounds* b, int n, int w, int h) {
    OrderedBox box = {0, 0, w, h};
    if (!b->whole) {
        /* A pixel past each edge for the rasteriser's rounding, as orderedBatchBounds. */
        box.x0 = (int)fmax(0, fmin(w, floor((double)b->lo[0] * n) - 1));
        box.y0 = (int)fmax(0, fmin(h, floor((double)b->lo[1] * n) - 1));
        box.x1 = (int)fmax(0, fmin(w, ceil((double)b->hi[0] * n) + 2));
        box.y1 = (int)fmax(0, fmin(h, ceil((double)b->hi[1] * n) + 2));
    }
    if (!b->unclipped) {
        if (b->right < b->left || b->bottom < b->top) return (OrderedBox){0, 0, 0, 0};
        int x0 = b->left * n, y0 = b->top * n, x1 = (b->right + 1) * n, y1 = (b->bottom + 1) * n;
        if (box.x0 < x0) box.x0 = x0;
        if (box.y0 < y0) box.y0 = y0;
        if (box.x1 > x1) box.x1 = x1;
        if (box.y1 > y1) box.y1 = y1;
    }
    return box;
}

/* One direct pass: `count` vertices at `offset` of the frame's buffer into
 * the scratch image, cleared to "nothing" over the box first, then the copy
 * back (direct.comp): every pixel a fragment wrote, or with `strips` only
 * those no face covers. The viewport is the lists' (tw x th from the
 * target's origin), so the triangles cover the pixels they cover there. */
static void hiDirectPass(FrameCtx* f, VkDescriptorSet target, VkDescriptorSet depthSet, int wide, VkDeviceSize offset,
                         uint32_t count, OrderedBox box, int tw, int th, const HiDrawConstants* c, int strips,
                         int smooth, VkPipeline priority, int nativeOnly) {
    if (!count || box.x1 <= box.x0 || box.y1 <= box.y0) return;
    VkCommandBuffer cmd = f->cmd;
    int depth = depthSet != VK_NULL_HANDLE; /* its triangles give the scene a depth: the second image takes it */
    VkRenderingAttachmentInfo color[2] = {{.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO},
                                          {.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO}};
    for (int i = 0; i < 2; i++) {
        color[i].imageView = i ? vk.direct.depthView : vk.direct.view;
        color[i].imageLayout = VK_IMAGE_LAYOUT_GENERAL;
        color[i].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        color[i].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        color[i].clearValue.color.uint32[0] = UINT32_MAX; /* direct.comp NONE */
    }
    VkRenderingInfo ri = {.sType = VK_STRUCTURE_TYPE_RENDERING_INFO};
    ri.renderArea = (VkRect2D){{box.x0, box.y0}, {(uint32_t)(box.x1 - box.x0), (uint32_t)(box.y1 - box.y0)}};
    ri.layerCount = 1;
    ri.colorAttachmentCount = depth ? 2 : 1;
    ri.pColorAttachments = color;
    VkRenderingAttachmentInfo orderAttachment = {
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = vk.direct.priorityView,
        .imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
        .clearValue.depthStencil = {1.0f, 0},
    };
    if (priority) ri.pDepthAttachment = &orderAttachment;
    vkCmdBeginRendering(cmd, &ri);
    const int coarse = c->rasterScale < c->n;
    VkPipeline pipeline = coarse ? vk.direct.coarseDraw[wide][depth] : priority ? priority :
        smooth ? vk.direct.smoothDraw[wide][depth] :
        (nativeOnly && vk.direct.drawNative[wide][depth]) ? vk.direct.drawNative[wide][depth] :
        vk.direct.draw[wide][depth];
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, hiPipelineFor(pipeline));
    if (priority) vk.direct.priorityPasses++;
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vk.hiLayout, 0, 1, &target, 0, NULL);
    vkCmdBindVertexBuffers(cmd, 0, 1, &f->vertices.buffer, &offset);
    VkViewport viewport = {0, 0, (float)tw, (float)th, 0, 1};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &ri.renderArea);
    vkCmdPushConstants(cmd, vk.hiLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(*c), c);
    vkCmdDraw(cmd, count, 1, 0, 0);
    vkCmdEndRendering(cmd);
    {
        VkMemoryBarrier2 mb = {
            .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
            .srcStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            .srcAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            .dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
            .dstAccessMask = VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
        };
        VkDependencyInfo dep = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
                                .memoryBarrierCount = 1, .pMemoryBarriers = &mb};
        vkCmdPipelineBarrier2(cmd, &dep);
    }
    struct { int32_t x, y, w, h; uint32_t wide, strips; int32_t depth[4], n, raster, ditherX, ditherY; } copy = {
        box.x0, box.y0, box.x1 - box.x0, box.y1 - box.y0, (uint32_t)wide, (uint32_t)strips,
        {c->depthX, c->depthY, c->depthW, c->depthH}, c->n, c->rasterScale, c->ditherX, c->ditherY};
    VkDescriptorSet sets[3] = {target, vk.direct.set, depthSet};
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, (coarse ? vk.direct.coarseCopy : smooth ? vk.direct.smoothCopy : vk.direct.copy)[depth]);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, vk.direct.copyLayout, 0, depth ? 3 : 2, sets, 0, NULL);
    vkCmdPushConstants(cmd, vk.direct.copyLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, coarse ? 56 : depth ? 40 : 24, &copy);
    vkCmdDispatch(cmd, ((uint32_t)copy.w + 7) / 8, ((uint32_t)copy.h + 7) / 8, 1);
    rasterBarrier(cmd);
    vk.direct.passes++;
    if (coarse) vk.direct.coarsePasses++;
}

/* A segment: triangles of kinds 1 to 3 (hiDirectClass) in the batch's
 * order, no fill after a strip. The lists would leave, at each pixel:
 *   - the last face's or fill's word, if one of the segment's wrote there
 *     after the pixel's last strip could have: a strip never replaces a
 *     face's pixel, and a face replaces a strip's;
 *   - else the first strip's word that wrote there, if no face covered the
 *     pixel before the segment or a fill of the segment uncovered it: the
 *     first strip covers it for the ones after.
 * So: the faces and fills in order, where the device keeps the last word
 * (pass one), then the strips last to first, kept where the pixel is still
 * not covered (pass two). A strip and a face that both write a pixel give
 * the face's word in either order, and no fill follows a strip here, so
 * moving the strips behind the faces changes nothing; they carry no
 * emission. With depthSet (a registered scene's batch, and every triangle
 * of the segment gives the scene a depth: hiDirectRun) the pixel's depth
 * goes with its word: the last face's, else the first strip's that wrote,
 * which is what the lists leave, since each of them has one.
 * 0: no scratch images for it; nothing was changed. */
static int hiDirectSegment(FrameCtx* f, VkDescriptorSet target, VkDescriptorSet depthSet, int wide, const HiVertex* v,
                           VkDeviceSize offset, uint32_t triangles, const uint8_t* kind, int bw, int bh, int tw,
                           int th, const HiDrawConstants* c, int smooth) {
    HiDirectBounds bounds[2];
    const int raster = c->rasterScale, coarse = raster < c->n;
    if (coarse) smooth = 0;
    uint32_t count[2] = {0, 0};
    int depth = depthSet != VK_NULL_HANDLE;
    int canShare = !coarse && !smooth && vk.direct.priorityDraw[0][wide][depth];
    /* Sample flags are flat. A single filtered or captured texture keeps
     * this entire segment on the general shader, including its strips. */
    VkPipeline native = c->color == HIRES_COLOR_TRUE ? vk.direct.priorityNative[wide][depth] : VK_NULL_HANDLE;
    int nativeOnly = 1;
    for (int i = 0; i < 2; i++)
        bounds[i] = (HiDirectBounds){{INFINITY, INFINITY}, {-INFINITY, -INFINITY}, 0, 0, 0, INT_MAX, INT_MAX, -1, -1};
    for (uint32_t i = 0; i < triangles; i++) {
        int strip = (kind[i] & 7) == 3;
        const HiVertex* t = v + 3 * i;
        /* A fill can uncover a pixel, and a feedback texture can see
         * a face's new word in the same segment. Keep those passes apart. */
        if (canShare && ((kind[i] & 7) == 1 ||
            (strip && (t->sample[3] || ((t->mode & DRAW_TEXTURED) && ((t->tex >> 7) & 3u) >= 2u)))))
            canShare = 0;
        if (t->sample[3] || (t->mode & DRAW_MOD_MASK)) { native = VK_NULL_HANDLE; nativeOnly = 0; }
        hiDirectNote(&bounds[strip], t);
        count[strip]++;
    }
    OrderedBox box[2];
    int w = 0, h = 0;
    for (int i = 0; i < 2; i++) {
        box[i] = count[i] ? hiDirectBox(&bounds[i], raster, bw / c->n * raster, bh / c->n * raster) : (OrderedBox){0, 0, 0, 0};
        if (box[i].x1 <= box[i].x0 || box[i].y1 <= box[i].y0) continue;
        if (box[i].x1 > w) w = box[i].x1;
        if (box[i].y1 > h) h = box[i].y1;
    }
    if (!w || !h) return 1; /* nothing of it inside its draw area */
    if (!hiDirectScratch(f->cmd, w, h, depthSet != VK_NULL_HANDLE)) return 0;
    VkPipeline plain = native ? native : vk.direct.priorityDraw[0][wide][depth];
    VkPipeline facePriority = !coarse && count[0] >= 8 && !bounds[0].whole && !bounds[0].tinyW
                                  ? (smooth ? vk.direct.priorityDraw[1][wide][depth] : plain) : VK_NULL_HANDLE;
    VkPipeline stripPriority = !coarse && count[1] >= 8 && !bounds[1].whole && !bounds[1].tinyW ? plain : VK_NULL_HANDLE;
    if ((facePriority || stripPriority) && !hiPriorityScratch(f->cmd, w, h)) facePriority = stripPriority = VK_NULL_HANDLE;
    if (count[1] || facePriority) {
        /* Give the winning face or strip the nearest depth, so a pixel
         * already written can reject later fragments. A discarded texel
         * must leave depth alone, so the shader does not force early tests.
         * With no depth attachment draw in the opposite order. */
        HiVertex* out = (HiVertex*)(f->vertices.map + offset);
        uint32_t face = 0, strip = 0;
        for (uint32_t i = 0; i < triangles; i++) {
            uint32_t at;
            if ((kind[i] & 7) == 3) {
                at = stripPriority ? count[0] + strip : triangles - 1 - strip;
                strip++;
            } else {
                at = facePriority ? count[0] - 1 - face : face;
                face++;
            }
            memcpy(out + 3 * (size_t)at, v + 3 * i, 3 * sizeof(*v));
        }
    }
    if (canShare && facePriority && stripPriority &&
        box[0].x0 < box[0].x1 && box[0].y0 < box[0].y1 &&
        box[1].x0 < box[1].x1 && box[1].y0 < box[1].y1) {
        OrderedBox merged = {
            box[0].x0 < box[1].x0 ? box[0].x0 : box[1].x0,
            box[0].y0 < box[1].y0 ? box[0].y0 : box[1].y0,
            w, h,
        };
        int64_t mergedPixels = (int64_t)(merged.x1 - merged.x0) * (merged.y1 - merged.y0);
        int64_t separatePixels = (int64_t)(box[0].x1 - box[0].x0) * (box[0].y1 - box[0].y0) +
                                 (int64_t)(box[1].x1 - box[1].x0) * (box[1].y1 - box[1].y0);
        if (mergedPixels <= separatePixels) {
            /* Every face already sorts before every strip in the scratch
             * draw. The strip shader rejects coverage from older passes. */
            hiDirectPass(f, target, depthSet, wide, offset, triangles * 3, merged, tw, th, c, 0, 0, facePriority, nativeOnly);
            return 1;
        }
    }
    /* The strips fill what the faces left between them. */
    if (coarse) { tw = c->targetW; th = c->targetH; }
    hiDirectPass(f, target, depthSet, wide, offset, count[0] * 3, box[0], tw, th, c, 0, smooth, facePriority, nativeOnly);
    hiDirectPass(f, target, depthSet, wide, offset + (VkDeviceSize)count[0] * 3 * sizeof(*v), count[1] * 3, box[1], tw,
                 th, c, 1, 0, stripPriority, nativeOnly);
    return 1;
}

static int hiDirectSpriteRun(FrameCtx* f, VkDescriptorSet target, VkDescriptorSet depthSet, int wide, const HiVertex* v,
                             VkDeviceSize offset, uint32_t triangles, int bw, int bh, int tw, int th,
                             const HiDrawConstants* c) {
    HiDirectBounds b = {{INFINITY, INFINITY}, {-INFINITY, -INFINITY}, 0, 0, 0, INT_MAX, INT_MAX, -1, -1};
    int nativeOnly = 1;
    for (uint32_t i = 0; i < triangles; i++) {
        const HiVertex* t = v + 3 * i;
        if (t->sample[3] || (t->mode & DRAW_MOD_MASK)) nativeOnly = 0;
        hiDirectNote(&b, t);
    }
    const int raster = c->rasterScale, coarse = raster < c->n;
    OrderedBox box = hiDirectBox(&b, raster, bw / c->n * raster, bh / c->n * raster);
    if (box.x1 <= box.x0 || box.y1 <= box.y0) return 1;
    if (!hiDirectScratch(f->cmd, box.x1, box.y1, depthSet != VK_NULL_HANDLE)) return 0;
    if (coarse) { tw = c->targetW; th = c->targetH; }
    hiDirectPass(f, target, depthSet, wide, offset, triangles * 3, box, tw, th, c, 2, 0, VK_NULL_HANDLE, nativeOnly);
    return 1;
}

static uint32_t hiRectPrefix(const HiVertex* v, uint32_t count) {
    OrderedBox boxes[128];
    uint32_t used = 0, i = 0;
    while (i + 6 <= count && used < SDL_arraysize(boxes)) {
        const HiVertex* t = v + i;
        if (!orderedIndependent(t, sizeof(*t), 6, offsetof(HiVertex, w))) break;
        OrderedBox box = {INT_MAX, INT_MAX, INT_MIN, INT_MIN};
        int ok = 1;
        for (int k = 0; k < 6; ++k) {
            if (t[k].w != 1 || t[k].rasterShift || !isfinite(t[k].x) || !isfinite(t[k].y) ||
                fabsf(t[k].x) > WIDE_FRAME_W || fabsf(t[k].y) > WIDE_H ||
                t[k].x != (int)t[k].x || t[k].y != (int)t[k].y) { ok = 0; break; }
            int x = (int)t[k].x, y = (int)t[k].y;
            if (x < box.x0) box.x0 = x;
            if (x > box.x1) box.x1 = x;
            if (y < box.y0) box.y0 = y;
            if (y > box.y1) box.y1 = y;
        }
        if (!ok || box.x0 >= box.x1 || box.y0 >= box.y1) break;
        int overlap = 0;
        for (uint32_t j = 0; j < used; ++j) {
            if (!(box.x0 >= boxes[j].x1 || box.x1 <= boxes[j].x0 || box.y0 >= boxes[j].y1 || box.y1 <= boxes[j].y0)) {
                overlap = 1;
                break;
            }
        }
        if (overlap) break;
        boxes[used++] = box;
        i += 6;
    }
    return used >= 4 ? i : 0;
}

/* Fades, dialogue panels and text can cover one another. With identical
 * transforms at W=1 the top-left rule keeps touching rectangles disjoint.
 * Start a new layer at each overlap, preserving submission order. Check at
 * most 32 rectangles and bound the number of draws before emitting any. */
uint32_t hiRectLayers(const HiVertex* v, uint32_t count, uint32_t ends[HI_RECT_LAYERS]) {
    OrderedBox boxes[ORDERED_TRIANGLES / 2];
    if (count <= 6 || count > 3 * ORDERED_TRIANGLES || count % 3) return 0;
    uint32_t first = 0, layers = 0, used = 0;
    for (uint32_t i = 0; i < count;) {
        if (used == SDL_arraysize(boxes)) return 0;
        const HiVertex* t = v + i;
        int pair = i + 6 <= count && orderedIndependent(t, sizeof(*t), 6, offsetof(HiVertex, w));
        int vertices = pair ? 6 : 3;
        OrderedBox box = {INT_MAX, INT_MAX, INT_MIN, INT_MIN};
        for (int k = 0; k < vertices; ++k) {
            /* A panel can start offscreen. Test the original boxes since
             * clipping to the target can only remove covered samples. */
            if (t[k].w != 1 || t[k].rasterShift || !isfinite(t[k].x) || !isfinite(t[k].y) ||
                fabsf(t[k].x) > WIDE_FRAME_W || fabsf(t[k].y) > WIDE_H ||
                t[k].x != (int)t[k].x || t[k].y != (int)t[k].y) return 0;
            int x = (int)t[k].x, y = (int)t[k].y;
            if (x < box.x0) box.x0 = x;
            if (x > box.x1) box.x1 = x;
            if (y < box.y0) box.y0 = y;
            if (y > box.y1) box.y1 = y;
        }
        /* A panel crossing the narrow view's clip can lose one triangle
         * to culling. Reserve its entire box for the surviving triangle
         * so the other panels still draw together. */
        if (!pair) {
            if (!(t->mode & DRAW_TEXTURED) || box.x0 == box.x1 || box.y0 == box.y1 ||
                (box.x0 >= (int)(t->clipMin & 65535) && box.y0 >= (int)(t->clipMin >> 16) &&
                 box.x1 <= (int)(t->clipMax & 65535) + 1 && box.y1 <= (int)(t->clipMax >> 16) + 1)) return 0;
            for (int k = 0; k < 3; ++k)
                if ((t[k].x != box.x0 && t[k].x != box.x1) || (t[k].y != box.y0 && t[k].y != box.y1)) return 0;
        }
        for (uint32_t j = first; j < used; ++j) {
            OrderedBox b = boxes[j];
            if (box.x0 >= b.x1 || box.x1 <= b.x0 || box.y0 >= b.y1 || box.y1 <= b.y0) continue;
            if (layers + 1 == HI_RECT_LAYERS) return 0;
            ends[layers++] = i;
            first = used;
            break;
        }
        boxes[used++] = box;
        i += vertices;
    }
    ends[layers++] = count;
    return layers;
}

/* A run of triangles on the lists' devices (a live batch's, drawHiBatch; a
 * replay's, vk_interpolation.c), without multisampling: its segments through
 * direct passes, everything between them through the lists, in the run's order. `count` vertices at `at` of
 * the frame's buffer (v: the same ones) into target's copy (set 0 of the
 * passes: the frame's, or a replay canvas's), whose image is bw x bh; the
 * viewport tw x th and constants c as the lists take them; depthSet, the
 * depth image of a registered scene's batch (c has where it lies), or none.
 * There a pixel's depth is that of the last triangle on it that gives one
 * (HiVertex.z), so a segment's triangles all give one or none does: the
 * first kind takes the passes with the second scratch image, the other
 * the plain ones, and neither leaves a depth the other's pass would lose.
 * A segment of one or two triangles is left to the lists, which draw a lone
 * triangle or a rectangle's two in one pass of their own
 * (orderedIndependent). Leaves another vertex buffer bound, as drawOrdered
 * does. smooth: the scene's edges are smoothed in the passes instead of
 * multisampled (gvkSceneEdges; hires.c hiresSceneEdgesNow): their faces'
 * builds mark each scene face's edge pixels and the copy back mixes those
 * with the neighbour across the edge. Not the lists' picture: a setting. */
void hiDirectRun(FrameCtx* f, VkDescriptorSet target, VkDescriptorSet depthSet, int wide, const HiVertex* v,
                 VkDeviceSize at, uint32_t count, int tw, int th, int bw, int bh, const HiDrawConstants* c, int smooth) {
    static uint8_t kind[HI_MAX / 3];
    int n = c->n, coarse = c->rasterScale < n;
    /* The scratch attachment and the lists both cost a full extra trip
     * through memory here. Smoothed edges need the scratch copy's neighbours. */
    uint32_t ends[HI_RECT_LAYERS];
    uint32_t layers = !smooth && !coarse ? hiRectLayers(v, count, ends) : 0;
    if (layers) {
        VkViewport vp = {0, 0, (float)tw, (float)th, 0, 1};
        uint32_t first = 0;
        for (uint32_t i = 0; i < layers; ++i) {
            drawIndependent(f, v + first, sizeof(*v), at + first * sizeof(*v), ends[i] - first, n, vp, tw, th,
                            wide ? 3 : 2, 0, c, sizeof(*c), target, depthSet);
            first = ends[i];
        }
        return;
    }
    if (!smooth && !coarse && count >= 24 && count % 3 == 0) {
        VkViewport vp = {0, 0, (float)tw, (float)th, 0, 1};
        for (int layer = 0; layer < 4 && count >= 24; ++layer) {
            uint32_t prefix = hiRectPrefix(v, count);
            if (!prefix) break;
            drawIndependent(f, v, sizeof(*v), at, prefix, n, vp, tw, th, wide ? 3 : 2, 0, c, sizeof(*c), target, depthSet);
            v += prefix;
            at += (VkDeviceSize)prefix * sizeof(*v);
            count -= prefix;
        }
        if (!count) return;
    }
    uint32_t triangles = count / 3;
    if (triangles > HI_MAX / 3) { /* (no run is: the batch buffers hold HI_MAX vertices) */
        drawOrdered(f, v, sizeof(*v), at, 0, count, n, c->rasterScale, tw, th, wide ? 3 : 2, c, sizeof(*c), target, depthSet,
                    &c->depthX, NULL);
        return;
    }
    /* Bit 3: the triangle gives the scene a depth. A fill that did (none does) and, where the depth
     * passes were not made, any triangle that does: the lists. */
    int depthPasses = coarse ? vk.direct.coarseDraw[wide][1] && vk.direct.coarseCopy[1] :
                               vk.direct.draw[wide][1] && vk.direct.copy[1];
    for (uint32_t i = 0; i < triangles; i++) {
        int k = hiDirectClass(v + 3 * i), deep = depthSet != VK_NULL_HANDLE && v[3 * i].z != SCENE_Z_NONE;
        kind[i] = (uint8_t)(!deep ? k : k >= 2 && depthPasses ? k | 8 : 0);
    }
    /* Keep short opaque-sprite sub-runs merged with surrounding list draws
     * so mixed semi-transparent/opaque 2D batches do not fragment into tiny
     * ordered passes. */
    for (uint32_t i = 0; i < triangles;) {
        if ((kind[i] & 7) != 4) { i++; continue; }
        uint32_t j = i + 1;
        while (j < triangles && kind[j] == kind[i]) j++;
        if (smooth || j - i < 16) {
            for (uint32_t k = i; k < j; k++) kind[k] = 0;
        }
        i = j;
    }
    for (uint32_t first = 0; first < triangles;) {
        uint32_t end = first + 1;
        int cls = kind[first] & 7, deep = kind[first] & 8;
        if (!cls) {
            while (end < triangles && !(kind[end] & 7)) end++;
        } else if (cls == 4) {
            while (end < triangles && (kind[end] & 7) == 4 && (kind[end] & 8) == deep) end++;
        } else {
            int strips = cls == 3;
            for (; end < triangles; end++) {
                int ec = kind[end] & 7;
                if (!ec || ec == 4 || (kind[end] & 8) != deep || (ec == 1 && strips)) break;
                strips |= ec == 3;
            }
        }
        const HiVertex* run = v + 3 * (size_t)first;
        VkDeviceSize offset = at + (VkDeviceSize)first * 3 * sizeof(*v);
        int handled = 0;
        if (cls == 4 && !smooth && end - first >= 16)
            handled = hiDirectSpriteRun(f, target, deep ? depthSet : VK_NULL_HANDLE, wide, run, offset, end - first,
                                        bw < tw ? bw : tw, bh < th ? bh : th, tw, th, c);
        else if (cls >= 1 && cls <= 3 && end - first > 2)
            handled = hiDirectSegment(f, target, deep ? depthSet : VK_NULL_HANDLE, wide, run, offset, end - first,
                                      kind + first, bw < tw ? bw : tw, bh < th ? bh : th, tw, th, c, smooth);
        if (!handled)
            drawOrdered(f, run, sizeof(*run), offset, 0, (end - first) * 3, n, c->rasterScale, tw, th, wide ? 3 : 2, c, sizeof(*c),
                        target, depthSet, &c->depthX, NULL);
        first = end;
    }
    /* A trailing vertex or two (never a whole triangle) is the lists' to ignore, as before. */
}

/* The sample flags are flat, from the first vertex of each triangle.
 * Mixed batches still take the full shader, without splitting the draw. */
static int hiNativeSamples(const HiVertex* v, uint32_t count) {
    for (uint32_t i = 0; i < count; i += 3)
        if (v[i].sample[3] || (v[i].mode & DRAW_MOD_MASK)) return 0;
    return 1;
}

/* The submitted list, counted once per timestamp pair. Areas are in native
 * pixels before clipping. A shared triangle contributes once to this list. */
static void hiPassStats(FrameCtx* f, int q, const HiVertex* v, uint32_t count, HiPassStats stats) {
    stats.tris = count / 3;
    float runArea = 0;
    int inRun = 0;
    for (uint32_t i = 0; i + 2 < count; i += 3) {
        const HiVertex* a = v + i;
        float area = hiTriangleArea(a);
        stats.area += area;
        if (a->mode & DRAW_SEMI) stats.semi += area;
        if (a->mode & DRAW_TEXTURED) stats.textured += area;
        if (a->mode & DRAW_SURFACE) stats.surface += area;
        if (a->mode & DRAW_FRINGE) stats.fringe += area;
        if (hiTriangleCoarseEligible(a)) {
            if (!inRun) {
                inRun = 1;
                stats.runs++;
                runArea = 0;
            }
            runArea += area;
            if (runArea > stats.runMax) stats.runMax = runArea;
        } else inRun = 0;
    }
    f->passStats[q / 2] = stats;
}

/* The two write streams are independent only without high-res feedback.
 * Interlock orders by framebuffer pixel, so separate raster shifts also
 * need disjoint native color and depth footprints. */
static int hiSharedBatchSafe(const HiVertex* vertices, uint32_t count, int wide, int* native, int* preMod) {
    HiShiftBoxes shifts = {0};
    for (uint32_t i = 0; i < count; i += 3) {
        const HiVertex* v = vertices + i;
        const uint32_t tpage = v->tex & 0xffffu;
        if ((v->sample[3] & (INTERP_SAMPLE_CAPTURE | INTERP_SAMPLE_EVOLVING | INTERP_SAMPLE_NATIVE_CACHE)) ||
            ((v->mode & DRAW_TEXTURED) && !v->sample[3] && ((tpage >> 7) & 3) >= 2 &&
             (tpage & ~0x60u) != 0x8180u)) return 0;
        if (v->mode & DRAW_MOD_MASK) { *native = 0; *preMod = 1; }
        else if (v->sample[3]) *native = 0;
        /* Sort Gear faces on the two CPU lists before they reach device memory. */
        if (v->texWindow >> 20) return 0;
        if (wide && v->rasterShift) return 0;
        for (int j = 0; j < 3; ++j) {
            if (v[j].rasterShift != v->rasterShift || !isfinite(v[j].x) ||
                !isfinite(v[j].y) || !isfinite(v[j].w) || v[j].w <= 0) return 0;
        }
        if (!wide && !hiShiftBoxesAdd(&shifts, v)) return 0;
    }
    return 1;
}

static int hiSharedVertex(const HiVertex* a, const HiVertex* b, uint32_t shift) {
    int sx = rasterShiftX(a), sy = rasterShiftY(a);
    if (a->rasterShift != shift || a->x + (float)sx != b->x || a->y + (float)sy != b->y ||
        a->w != b->w || a->z != b->z || a->u != b->u || a->v != b->v || a->r != b->r || a->g != b->g || a->b != b->b ||
        a->mode != b->mode || a->tex != b->tex || a->texWindow != b->texWindow || a->uvMin != b->uvMin || a->uvMax != b->uvMax ||
        a->wideTex || b->wideTex || a->sample[3] || b->sample[3] || (a->mode & (DRAW_FILL | DRAW_RESOLVED)) ||
        ((a->mode & DRAW_TEXTURED) && ((a->tex >> 7) & 3) >= 2)) return 0;

    /* The wide frame can include margins, but must own the native clip's
     * translated rectangle. Each copy still tests its own clip. */
    return (int)(a->clipMin & 65535u) + sx >= (int)(b->clipMin & 65535u) &&
           (int)(a->clipMin >> 16) + sy >= (int)(b->clipMin >> 16) &&
           (int)(a->clipMax & 65535u) + sx <= (int)(b->clipMax & 65535u) &&
           (int)(a->clipMax >> 16) + sy <= (int)(b->clipMax >> 16);
}

static void hiSharedCopy(HiVertex** to, const HiVertex* from, uint32_t count, uint32_t mode) {
    memcpy(*to, from, (size_t)count * sizeof(*from));
    if (mode) for (uint32_t i = 0; i < count; ++i) (*to)[i].mode |= mode;
    *to += count;
}

/* Shared-pass MSAA scissor in framebuffer coordinates: twin triangles carry
 * their enclosing wide clip in wideTex/wideEdge (unshifted). */
static VkRect2D hiSharedMsaaScissor(const HiVertex* vertices, uint32_t count, int n, int w, int h) {
    int maxW = w / n, maxH = h / n;
    int cx0 = maxW, cy0 = maxH, cx1 = -1, cy1 = -1;
    int fullClip = 0, finite = 1;
    float left = INFINITY, top = INFINITY, right = -INFINITY, bottom = -INFINITY;
    for (uint32_t i = 0; i < count; ++i) {
        const HiVertex* v = vertices + i;
        int sx = rasterShiftX(v), sy = rasterShiftY(v);
        if (!fullClip) {
            if (v->mode & (DRAW_FILL | DRAW_RESOLVED)) {
                fullClip = 1;
            } else {
                uint32_t cmin = (v->mode & HI_SHARED_BOTH) ? v->wideTex : v->clipMin;
                uint32_t cmax = (v->mode & HI_SHARED_BOTH) ? v->wideEdge : v->clipMax;
                int csx = (v->mode & HI_SHARED_BOTH) ? 0 : sx;
                int csy = (v->mode & HI_SHARED_BOTH) ? 0 : sy;
                int l = (int)(cmin & 65535u) + csx, t = (int)(cmin >> 16) + csy;
                int r = (int)(cmax & 65535u) + csx, b = (int)(cmax >> 16) + csy;
                if (l <= r && t <= b) {
                    if (l < cx0) cx0 = l;
                    if (t < cy0) cy0 = t;
                    if (r > cx1) cx1 = r;
                    if (b > cy1) cy1 = b;
                }
            }
        }
        if (finite) {
            float vx = v->x, vy = v->y, vw = v->w;
            if (!isfinite(vx) || !isfinite(vy) || !isfinite(vw) || vw <= 0.0f) {
                finite = 0;
            } else {
                float x = vx + (float)sx, y = vy + (float)sy;
                if (x < left) left = x;
                if (y < top) top = y;
                if (x > right) right = x;
                if (y > bottom) bottom = y;
            }
        }
    }
    VkRect2D clip;
    if (fullClip) {
        clip = (VkRect2D){{0, 0}, {(uint32_t)w, (uint32_t)h}};
    } else if (cx0 > cx1 || cy0 > cy1) {
        return (VkRect2D){{0, 0}, {0, 0}};
    } else {
        if (cx0 < 0) cx0 = 0;
        if (cy0 < 0) cy0 = 0;
        if (cx1 >= maxW) cx1 = maxW - 1;
        if (cy1 >= maxH) cy1 = maxH - 1;
        if (cx0 > cx1 || cy0 > cy1) return (VkRect2D){{0, 0}, {0, 0}};
        clip = (VkRect2D){{cx0 * n, cy0 * n}, {(uint32_t)(cx1 - cx0 + 1) * (uint32_t)n, (uint32_t)(cy1 - cy0 + 1) * (uint32_t)n}};
    }
    if (!finite || left > right || top > bottom) return clip;
    int gx0 = (int)floorf(left - 1.0f), gy0 = (int)floorf(top - 1.0f);
    int gx1 = (int)ceilf(right + 1.0f), gy1 = (int)ceilf(bottom + 1.0f);
    int x0 = clip.offset.x, y0 = clip.offset.y;
    int x1 = x0 + (int)clip.extent.width, y1 = y0 + (int)clip.extent.height;
    if (gx0 * n > x0) x0 = gx0 * n;
    if (gy0 * n > y0) y0 = gy0 * n;
    if (gx1 * n < x1) x1 = gx1 * n;
    if (gy1 * n < y1) y1 = gy1 * n;
    if (x0 >= x1 || y0 >= y1) return (VkRect2D){{0, 0}, {0, 0}};
    return (VkRect2D){{x0, y0}, {(uint32_t)(x1 - x0), (uint32_t)(y1 - y0)}};
}

/* The number of vertices drawn, or 0: the batch keeps its two lists. measure:
 * that number without drawing, for lists that may still hold faces' places. */
static uint32_t drawHiSharedBatch(FrameCtx* f, int measure) {
    static struct { uint32_t narrow, wide; } pairs[HI_MAX / 3];
    int n = vk.hiN, depth = vk.scene.active;
    uint32_t nc = vk.hiCount, wc = vk.hiWideCount;
    uint32_t minPairs = depth ? HI_SHARED_SCENE_MIN_PAIRS : HI_SHARED_MIN_PAIRS;
    if (n < 2 || nc < 3 * minPairs || wc < 3 * minPairs || nc % 3 || wc % 3 ||
        vk.orderedEnabled || vk.hiWideTailDraw || hiShared.wideRetained ||
        (depth && vk.scene.targets != 2) || !vk.hiWide || hiresSceneScaleNow() != n ||
        (!(n & 1) && n >= 4 && hiresCoarseLarge())) return 0;
    if (hiSharedThread) hiSharedReady();
    if (!hiShared.pipeline[depth]) return 0;
    int samples = hiresSceneMsaaNow();

    int ww = vk.hiWideW * n, wh = hiWideRasterHeight(n, vk.hiWideH);
    int nw = VRAM_W * n > ww ? VRAM_W * n : ww, nh = (VRAM_H + 256) * n;
    if ((uint32_t)nw > vk.limits.maxFramebufferWidth || nh > wh) return 0;
    /* Reuse the exact viewport of each original full-resolution draw.
     * Picking a different power of two can move perspective seam edges. */
    int vw = hiViewportSize(ww), vh = hiViewportSize(wh);
    int native = vk.hiColor == HIRES_COLOR_TRUE && hiShared.nativeShared[depth];
    int preMod = 0;
    if (hiViewportSize(nw) != vw || !hiSharedBatchSafe(hiWideBuf, wc, 1, &native, &preMod)) return 0;
    for (uint32_t k = 0; measure && k < hiFaceCount; k++)
        hiFaceFill(&hiFaces[k], hiBuf + hiFaces[k].narrow, &hiSharedPackets[0][hiFaces[k].narrow / 3]);
    if (!hiSharedBatchSafe(hiBuf, nc, 0, &native, &preMod)) return 0;

    uint32_t paired = 0, nextWide = 0;
    for (uint32_t i = 0; i < nc; i += 3) {
        uint64_t packet = hiSharedPackets[0][i / 3];
        if (!packet) continue;
        while (nextWide < wc && hiSharedPackets[1][nextWide / 3] < packet) nextWide += 3;
        const HiVertex* a = hiBuf + i;
        for (uint32_t j = nextWide; j < wc && hiSharedPackets[1][j / 3] == packet; j += 3) {
            const HiVertex* b = hiWideBuf + j;
            if (!hiSharedVertex(a, b, a->rasterShift) || !hiSharedVertex(a + 1, b + 1, a->rasterShift) ||
                !hiSharedVertex(a + 2, b + 2, a->rasterShift)) continue;
            pairs[paired].narrow = i;
            pairs[paired++].wide = j;
            nextWide = j + 3;
            break;
        }
    }
    /* Each pair removes one rasterized triangle. Keep the normal passes
     * when this would save less than a quarter of their total triangles. */
    if (paired < minPairs || paired * 12 < nc + wc) return 0;

    VkRect2D narrowClip = hiBatchScissor(hiBuf, nc, n, nw, nh);
    VkRect2D wideClip = hiBatchScissor(hiWideBuf, wc, n, ww, vk.hiWideH * n);
    VkRect2D clip;
    if (!narrowClip.extent.width || !narrowClip.extent.height) clip = wideClip;
    else if (!wideClip.extent.width || !wideClip.extent.height) clip = narrowClip;
    else {
        int nx = narrowClip.offset.x, ny = narrowClip.offset.y;
        int wx = wideClip.offset.x, wy = wideClip.offset.y;
        int nr = nx + (int)narrowClip.extent.width, nb = ny + (int)narrowClip.extent.height;
        int wr = wx + (int)wideClip.extent.width, wb = wy + (int)wideClip.extent.height;
        clip.offset = (VkOffset2D){nx < wx ? nx : wx, ny < wy ? ny : wy};
        clip.extent = (VkExtent2D){(nr > wr ? nr : wr) - clip.offset.x, (nb > wb ? nb : wb) - clip.offset.y};
    }
    if (clip.offset.x < 0 || clip.offset.y < 0) return 0;

    VkDeviceSize offset = f->vertexUsed;
    HiVertex* merged = (HiVertex*)(f->vertices.map + offset);
    HiVertex* dst = merged;
    uint32_t ni = 0, wi = 0;
    for (uint32_t i = 0; i < paired; ++i) {
        uint32_t a = pairs[i].narrow, b = pairs[i].wide;
        /* Preserve submission order within each image. Twin triangles carry
         * the wide clip in fields their indexed textures never read. */
        hiSharedCopy(&dst, hiBuf + ni, a - ni, 0);
        hiSharedCopy(&dst, hiWideBuf + wi, b - wi, HI_SHARED_WIDE);
        hiSharedCopy(&dst, hiBuf + a, 3, HI_SHARED_BOTH);
        for (int v = 0; v < 3; ++v) {
            (dst - 3)[v].wideTex = hiWideBuf[b + v].clipMin;
            (dst - 3)[v].wideEdge = hiWideBuf[b + v].clipMax;
        }
        ni = a + 3;
        wi = b + 3;
    }
    hiSharedCopy(&dst, hiBuf + ni, nc - ni, 0);
    hiSharedCopy(&dst, hiWideBuf + wi, wc - wi, HI_SHARED_WIDE);
    uint32_t count = nc + wc - paired * 3;

    /* With MSAA active, verify that splitting runs on scene/shift boundaries
     * preserves the exact per-target MSAA run boundaries of separate passes. */
    int anyMsaa = 0;
    VkPipeline msaaPipeline = VK_NULL_HANDLE, msaaNativePipeline = VK_NULL_HANDLE;
    uint32_t sampleHalf = 0;
    if (samples) {
        int narrowEndedMsaa = 0, wideEndedMsaa = 0;
        uint32_t narrowLastShift = 0;
        for (uint32_t first = 0; first < count;) {
            int msaa = hiSceneTriangle(merged + first);
            int hasNarrow = 0, hasWide = 0;
            uint32_t runShift = 0;
            uint32_t end = first;
            while (end < count && hiSceneTriangle(merged + end) == msaa) {
                const HiVertex* v = merged + end;
                int vn = (v->mode & HI_SHARED_WIDE) == 0;
                int vwFlag = (v->mode & (HI_SHARED_WIDE | HI_SHARED_BOTH)) != 0;
                if (msaa && vn) {
                    if (hasNarrow && v->rasterShift != runShift) break;
                    hasNarrow = 1;
                    runShift = v->rasterShift;
                } else if (!msaa && vn) {
                    hasNarrow = 1;
                }
                if (vwFlag) hasWide = 1;
                end += 3;
            }
            if (msaa) {
                anyMsaa = 1;
                if ((hasNarrow && narrowEndedMsaa && runShift == narrowLastShift) ||
                    (hasWide && wideEndedMsaa))
                    return 0;
                if (hasNarrow) { narrowEndedMsaa = 1; narrowLastShift = runShift; }
                if (hasWide) wideEndedMsaa = 1;
            } else {
                if (hasNarrow) narrowEndedMsaa = 0;
                if (hasWide) wideEndedMsaa = 0;
            }
            first = end;
        }
        if (anyMsaa) {
            msaaPipeline = hiSharedMsaaPipeline(samples, depth, 0);
            if (!msaaPipeline) return 0;
            if (native) msaaNativePipeline = hiSharedMsaaPipeline(samples, depth, 1);
            sampleHalf = hiMsaaPoints(samples) / 2;
            if (sampleHalf < (uint32_t)nw) return 0;
        }
    }

    if (measure) return count;

    int prevPreDraw = vk.hiPreDraw;
    vk.hiPreDraw = preMod;
    HiSharedConstants c = {.scale = n, .color = vk.hiColor, .viewport = {vw, vh}, .wideArea = {ww, vk.hiWideH * n},
                           .wideSplit = vk.hiWideH * n, .rasterScale = n, .nativeArea = {nw, nh}};
    if (depth) {
        sceneSets(f, SCENE_NARROW);
        sceneSets(f, SCENE_WIDE);
        VRect a = vk.scene.rect[SCENE_NARROW], b = vk.scene.rect[SCENE_WIDE];
        c.nativeDepthOrigin[0] = a.x0 * n; c.nativeDepthOrigin[1] = a.y0 * n;
        c.nativeDepthSize[0] = (a.x1 - a.x0 + 1) * n; c.nativeDepthSize[1] = (a.y1 - a.y0 + 1) * n;
        c.wideDepthOrigin[0] = b.x0 * n; c.wideDepthOrigin[1] = b.y0 * n;
        c.wideDepthSize[0] = (b.x1 - b.x0 + 1) * n; c.wideDepthSize[1] = (b.y1 - b.y0 + 1) * n;
    }
    VkCommandBuffer cmd = f->cmd;
    rasterBarrier(cmd);
    vkCmdBindVertexBuffers(cmd, 0, 1, &f->vertices.buffer, &offset);
    VkDescriptorSet sets[] = {f->set, f->sceneDepthSet[SCENE_NARROW], f->sceneDepthSet[SCENE_WIDE], vk.msaa.set};
    VkViewport viewport = {0, 0, (float)vw, (float)vh, 0, 1};
    vkCmdSetViewport(cmd, 0, 1, &viewport);

    if (!anyMsaa) {
        int query = gtStart(cmd, GT_HIRES);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, hiPipelineFor(native ? hiShared.nativeShared[depth] : hiShared.pipeline[depth]));
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, hiShared.layout, 0, depth ? 3 : 1, sets, 0, NULL);
        VkRenderingInfo ri = {.sType = VK_STRUCTURE_TYPE_RENDERING_INFO, .layerCount = 1, .renderArea = {{0, 0}, {nw, wh}}};
        vkCmdBeginRendering(cmd, &ri);
        vkCmdSetScissor(cmd, 0, 1, &clip);
        vkCmdPushConstants(cmd, hiShared.layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(c), &c);
        if (vk.env.hiresStats && query >= 0)
            hiPassStats(f, query, merged, count, (HiPassStats){.pairs = paired, .interlock = 1, .native = native});
        vkCmdDraw(cmd, count, 1, 0, 0);
        vkCmdEndRendering(cmd);
        gtStop(cmd, query);
    } else {
        for (uint32_t first = 0; first < count;) {
            int msaa = hiSceneTriangle(merged + first);
            int hasNarrow = 0;
            uint32_t runShift = 0, runPairs = 0;
            uint32_t end = first;
            while (end < count && hiSceneTriangle(merged + end) == msaa) {
                const HiVertex* v = merged + end;
                if (msaa && (v->mode & HI_SHARED_WIDE) == 0) {
                    if (hasNarrow && v->rasterShift != runShift) break;
                    hasNarrow = 1;
                    runShift = v->rasterShift;
                }
                if (v->mode & HI_SHARED_BOTH) runPairs++;
                end += 3;
            }
            uint32_t run = end - first;
            if (first > 0) rasterBarrier(cmd);
            int query = gtStart(cmd, GT_HIRES);
            if (msaa) {
                int runNative = native && msaaNativePipeline != VK_NULL_HANDLE;
                VkRect2D runClip = hiSharedMsaaScissor(merged + first, run, n, nw, wh);
                if (vk.env.hiresStats && query >= 0)
                    hiPassStats(f, query, merged + first, run,
                                (HiPassStats){.pairs = runPairs, .interlock = 1, .native = runNative});
                if (runClip.extent.width && runClip.extent.height) {
                    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, hiPipelineFor(runNative ? msaaNativePipeline : msaaPipeline));
                    if (depth) {
                        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, hiShared.layout, 0, 4, sets, 0, NULL);
                    } else {
                        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, hiShared.layout, 0, 1, sets, 0, NULL);
                        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, hiShared.layout, 3, 1, &sets[3], 0, NULL);
                    }
                    int single = run == 3;
                    c.sampleX = runClip.offset.x;
                    c.sampleStride = single ? 0 : (int)runClip.extent.width;
                    c.sampleHalf = sampleHalf;
                    int maxRows = single ? (int)runClip.extent.height : (int)(sampleHalf / (uint32_t)c.sampleStride);
                    int bottom = runClip.offset.y + (int)runClip.extent.height;
                    VkRenderingInfo ri = {.sType = VK_STRUCTURE_TYPE_RENDERING_INFO, .layerCount = 1};
                    while (runClip.offset.y < bottom) {
                        int rows = bottom - runClip.offset.y;
                        if (rows > maxRows) rows = maxRows;
                        runClip.extent.height = (uint32_t)rows;
                        c.sampleEpoch = single ? 0 : hiMsaaEpoch(cmd);
                        c.sampleY = runClip.offset.y;
                        ri.renderArea = runClip;
                        vkCmdBeginRendering(cmd, &ri);
                        vkCmdSetScissor(cmd, 0, 1, &runClip);
                        vkCmdPushConstants(cmd, hiShared.layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                           0, sizeof(c), &c);
                        vkCmdDraw(cmd, run, 1, first, 0);
                        vkCmdEndRendering(cmd);
                        runClip.offset.y += rows;
                        if (runClip.offset.y < bottom) rasterBarrier(cmd);
                    }
                }
            } else {
                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, hiPipelineFor(native ? hiShared.nativeShared[depth] : hiShared.pipeline[depth]));
                vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, hiShared.layout, 0, depth ? 3 : 1, sets, 0, NULL);
                VkRenderingInfo ri = {.sType = VK_STRUCTURE_TYPE_RENDERING_INFO, .layerCount = 1, .renderArea = {{0, 0}, {nw, wh}}};
                vkCmdBeginRendering(cmd, &ri);
                vkCmdSetScissor(cmd, 0, 1, &clip);
                vkCmdPushConstants(cmd, hiShared.layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(c), &c);
                if (vk.env.hiresStats && query >= 0)
                    hiPassStats(f, query, merged + first, run,
                                (HiPassStats){.pairs = runPairs, .interlock = 1, .native = native});
                vkCmdDraw(cmd, run, 1, first, 0);
                vkCmdEndRendering(cmd);
            }
            gtStop(cmd, query);
            first = end;
        }
    }
    f->vertexUsed += (size_t)count * sizeof(HiVertex);
    f->vertexUsed = (f->vertexUsed + sizeof(GpuVertex) - 1) / sizeof(GpuVertex) * sizeof(GpuVertex);
    vk.hiCount = vk.hiWideCount = vk.hiWideScanned = vk.hiWideDependent = 0;
    vk.hiPreDraw = prevPreDraw;
    hiWideFaces.count = 0;
    return count;
}

/* An integer, constant-colour rectangle can use the transfer shader.
 * Check the entire two-triangle pattern, clip and shifted raster area.
 * Partial coverage, texture, depth and mask operations stay on the normal
 * path. Fills ignore the clip as they do in the fragment shader. */
typedef struct {
    int x, y, w, h;
    int rgb[3];
} HiFlat;

static int hiFlatRect(const HiVertex* v, int n, int width, int height, int rw, int rh, HiFlat* r) {
    float x = v->x, y = v->y, endX = v[1].x, endY = v[2].y;
    if (!(x >= 0 && y >= 0 && endX > x && endY > y && endX <= width && endY <= height) ||
        x != (int)x || y != (int)y || endX != (int)endX || endY != (int)endY) return 0;
    int dx = rasterShiftX(v), dy = rasterShiftY(v);
    if (x + dx < 0 || y + dy < 0 || endX + dx > rw || endY + dy > rh) return 0;
    if (v->mode != DRAW_FILL && (x < (v->clipMin & 65535) || y < (v->clipMin >> 16) ||
        endX > (v->clipMax & 65535) + 1 || endY > (v->clipMax >> 16) + 1)) return 0;
    for (int k = 0; k < 6; ++k) {
        const HiVertex* a = v + k;
        if (a->x != ((k & 1) ? endX : x) || a->y != ((k == 2 || k >= 4) ? endY : y) ||
            a->mode != v->mode || a->w != 1 || a->z != 0 || a->sample[3] ||
            a->rasterShift != v->rasterShift || a->clipMin != v->clipMin || a->clipMax != v->clipMax ||
            a->r != v->r || a->g != v->g || a->b != v->b) return 0;
    }
    const float colors[] = {v->r, v->g, v->b};
    for (int k = 0; k < 3; ++k) {
        if (!(colors[k] >= 0 && colors[k] <= 255) || colors[k] != (int)colors[k]) return 0;
        int c = (int)colors[k] >> 3;
        r->rgb[k] = (c << 3) | (c >> 2);
    }
    r->x = (int)x * n; r->y = (int)y * n;
    r->w = (int)(endX - x) * n; r->h = (int)(endY - y) * n;
    /* Leave small rectangles in the batch to avoid an extra pass. */
    return r->w * r->h >= 65536;
}

/* Consume only a continuous prefix. Saturated subtractions commute, so
 * the margins and centre of consecutive darkening layers can each combine
 * their reductions before touching the image. A fill starts a new run. */
static uint32_t hiFlatPrefix(FrameCtx* f, const HiVertex* src, uint32_t count, int wide, int rw, int rh) {
    int n = vk.hiN, width = wide ? vk.hiWideW : VRAM_W, height = wide ? vk.hiWideH : VRAM_H;
    uint32_t taken = 0;
    while (taken + 6 <= count) {
        uint32_t mode = src[taken].mode;
        if (mode != DRAW_FILL && mode != (DRAW_SEMI | (2u << DRAW_SEMI_SHIFT))) break;
        HiFlat boxes[8];
        int used = 0, fill = mode == DRAW_FILL;
        while (taken + 6 <= count && used < 8 && src[taken].mode == mode) {
            HiFlat r;
            if (!hiFlatRect(src + taken, n, width, height, rw / n, rh / n, &r)) break;
            int j = 0;
            if (!fill) {
                for (; j < used; ++j) {
                    HiFlat* b = boxes + j;
                    if (b->x != r.x || b->y != r.y || b->w != r.w || b->h != r.h) continue;
                    for (int c = 0; c < 3; ++c) {
                        int sum = b->rgb[c] + r.rgb[c];
                        b->rgb[c] = sum > 255 ? 255 : sum;
                    }
                    break;
                }
            }
            if (fill || j == used) boxes[used++] = r;
            taken += 6;
        }
        if (!used) break;
        for (int j = 0; j < used; ++j) {
            const HiFlat* b = boxes + j;
            HiUtilConstants u = {.n = n, .target = wide, .op = fill ? HI_OP_FILL : HI_OP_SUBTRACT,
                                 .flags = b->rgb[0] | b->rgb[1] << 8 | b->rgb[2] << 16};
            rasterBarrier(f->cmd);
            recordHiUtil(f->cmd, &u, b->x, b->y, b->w, b->h, width * n, height * n, 0);
        }
    }
    return taken;
}

/* A battle Gear's ordering table uses one depth per polygon. In a close-up
 * a long shoulder plate can sort in front of the chest for just one frame.
 * Compare only the shared screen area. Where the plates cross, split the
 * face at the intersection instead of making one win across both sides. */
typedef struct {
    double x, y;
} GearPoint;

static double gearSide(GearPoint a, GearPoint b, GearPoint p) {
    return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
}

typedef struct {
    GearPoint p[3];
    double area;
    float x0, x1, y0, y1;
    const HiVertex* v;
} GearFace;

static GearFace gearFace(const HiVertex* v) {
    GearFace f = {.v = v, .x0 = v->x, .x1 = v->x, .y0 = v->y, .y1 = v->y};
    for (int i = 0; i < 3; i++) {
        f.p[i] = (GearPoint){v[i].x, v[i].y};
        if (v[i].x < f.x0) f.x0 = v[i].x;
        if (v[i].x > f.x1) f.x1 = v[i].x;
        if (v[i].y < f.y0) f.y0 = v[i].y;
        if (v[i].y > f.y1) f.y1 = v[i].y;
    }
    f.area = gearSide(f.p[0], f.p[1], f.p[2]);
    return f;
}

/* Reciprocal view depth is linear in screen space. */
static double gearInverse(const GearFace* f, GearPoint p) {
    double sum = 0;
    for (int i = 0; i < 3; i++) sum += gearSide(f->p[(i + 1) % 3], f->p[(i + 2) % 3], p) / f->v[i].w;
    return sum / f->area;
}

/* Split a projected triangle where it passes through an earlier plate.
 * hi-res UV is perspective correct, the vertex shade is screen linear, and
 * the depth image interpolates 1/z. Keep the two shared vertices identical. */
static HiVertex gearEdge(HiVertex a, HiVertex b, double t) {
    double w = 1.0 / ((1 - t) / a.w + t / b.w), uv = t * w / b.w;
    a.x += t * (b.x - a.x);
    a.y += t * (b.y - a.y);
    a.r += t * (b.r - a.r);
    a.g += t * (b.g - a.g);
    a.b += t * (b.b - a.b);
    a.u += uv * (b.u - a.u);
    a.v += uv * (b.v - a.v);
    a.w = w;
    if (a.z != b.z && a.z * b.z > 0) a.z = 1.0 / ((1 - t) / a.z + t / b.z);
    return a;
}

static int gearSplit(const GearFace* a, const GearFace* b, HiVertex out[9]) {
    double d[3];
    for (int k = 0; k < 3; k++) {
        d[k] = gearInverse(a, b->p[k]) - 1.0 / b->v[k].w;
        if (!isfinite(d[k])) return 0;
    }
    /* Clip once into two convex polygons, far side first. */
    HiVertex part[2][4];
    int n[2] = {0};
    for (int k = 0; k < 3; k++) {
        int j = (k + 1) % 3;
        if (d[k] >= 0) part[0][n[0]++] = b->v[k];
        if (d[k] <= 0) part[1][n[1]++] = b->v[k];
        if ((d[k] < 0 && d[j] > 0) || (d[k] > 0 && d[j] < 0)) {
            HiVertex p = gearEdge(b->v[k], b->v[j], d[k] / (d[k] - d[j]));
            part[0][n[0]++] = part[1][n[1]++] = p;
        }
    }
    if (n[0] < 3 || n[1] < 3 || n[0] + n[1] > 7) return 0;
    int count = 0;
    for (int i = 0; i < 2; i++) {
        for (int j = 2; j < n[i]; j++) {
            out[count++] = part[i][0];
            out[count++] = part[i][j - 1];
            out[count++] = part[i][j];
        }
    }
    return count;
}

/* 0: disjoint, 1: earlier face belongs on top, 2: split, -1: keep the given order.
 * A convex triangle clipped by three half-planes has at most six corners. */
static int gearOverlap(const GearFace* a, const GearFace* b) {
    if (a->x1 <= b->x0 || b->x1 <= a->x0 || a->y1 <= b->y0 || b->y1 <= a->y0) return 0;
    if (fabs(a->area) < 1e-6 || fabs(b->area) < 1e-6) return -1;
    GearPoint poly[2][6];
    memcpy(poly[0], a->p, sizeof a->p);
    int n = 3;
    for (int i = 0; i < 3; i++) {
        const GearPoint* in = poly[i & 1];
        GearPoint* out = poly[1 - (i & 1)];
        GearPoint start = b->p[i], end = b->p[(i + 1) % 3], prev = in[n - 1];
        double d = gearSide(start, end, prev) * b->area;
        int m = 0;
        for (int k = 0; k < n; k++) {
            GearPoint next = in[k];
            double e = gearSide(start, end, next) * b->area;
            if ((d < 0 && e > 0) || (d > 0 && e < 0)) {
                double u = d / (d - e);
                if (m == 6) return -1;
                out[m++] = (GearPoint){prev.x + u * (next.x - prev.x), prev.y + u * (next.y - prev.y)};
            }
            if (e >= 0) {
                if (m == 6) return -1;
                out[m++] = next;
            }
            prev = next;
            d = e;
        }
        if (m < 3) return 0;
        n = m;
    }
    const GearPoint* p = poly[1];
    double area = 0;
    for (int k = 2; k < n; k++) area += gearSide(p[0], p[k - 1], p[k]);
    if (fabs(area) < 1e-6) return 0;
    /* Keep nearly coplanar details and tiny slivers in game order. Allow
     * for rounding along a shared edge (depth is measured in GTE units). */
    double gap = 0, low = 0, high = 0;
    for (int k = 0; k < n; k++) {
        double dz = 4096.0 / gearInverse(b, p[k]) - 4096.0 / gearInverse(a, p[k]);
        if (!isfinite(dz)) return -1;
        if (dz < low) low = dz;
        if (dz > high) high = dz;
        gap += dz;
    }
    if (low < -0.01) return high > 0.75 && low < -0.25 && fabs(area) > 0.5 ? 2 : -1;
    return gap > n * 0.25 ? 1 : -1;
}

/* Each face may have up to six triangles of seam coverage. Move them with
 * it. Only search a short run of the same Gear, within one raster pass.
 * An overlapping face we cannot move past ends the search. */
uint32_t gearOrder(HiVertex* v, uint32_t count, uint32_t capacity, const uint8_t* cuts) {
    enum { LIMIT = 128 };
    struct {
        unsigned at;
        GearFace face;
    } prev[LIMIT];
    unsigned used = 0, group = 0, splitEnd = 0, splits = 0;
    /* On the first split, park the unprocessed tail at the end of the
     * available space. Read it back a face at a time, so subsequent splits
     * never have to move the whole batch. "loaded" counts vertices. */
    uint32_t loaded = count;
    for (uint32_t i = 0; i + 2 < count;) {
        if (loaded < count && loaded < i + 21) {
            uint32_t next = count < i + 21 ? count : i + 21;
            memmove(v + loaded, v + loaded + (capacity - count), (next - loaded) * sizeof *v);
            loaded = next;
        }
        unsigned id = v[i].texWindow >> 20;
        if (!id || (v[i].mode & DRAW_FRINGE)) {
            used = 0;
            i += 3;
            continue;
        }
        if (group != id || (cuts && cuts[i / 3]) ||
            (used && (v[i].rasterShift != v[prev[used - 1].at].rasterShift ||
                      v[i].clipMin != v[prev[used - 1].at].clipMin || v[i].clipMax != v[prev[used - 1].at].clipMax)))
            used = 0;
        group = id;
        uint32_t end = i + 3;
        while (end + 2 < count && end - i < 21 && (v[end].mode & DRAW_FRINGE) && (v[end].texWindow >> 20) == id &&
               !(cuts && cuts[end / 3]))
            end += 3;
        GearFace face = gearFace(v + i);
        unsigned pos = used;
        for (unsigned j = used; j; j--) {
            int order = gearOverlap(&prev[j - 1].face, &face);
            if (order == 2) {
                /* Bound subdivision, even for a pile of crossing surfaces.
                 * A compacted pass still needs its original run indices. */
                if (i >= splitEnd) {
                    splitEnd = i + 3;
                    splits = 0;
                }
                if (splits < 3 && capacity >= count + 6 && !cuts) {
                    HiVertex piece[9];
                    int n = gearSplit(&prev[j - 1].face, &face, piece);
                    if (n) {
                        if (loaded == count && count > i + 21) {
                            memmove(v + i + 3 + (capacity - count), v + i + 3, (count - i - 3) * sizeof *v);
                            loaded = i + 3;
                        }
                        memmove(v + i + n, v + i + 3, (loaded - i - 3) * sizeof *v);
                        memcpy(v + i, piece, n * sizeof *v);
                        loaded += n - 3;
                        count += n - 3;
                        splitEnd += n - 3;
                        splits++;
                        end = i;
                    }
                }
                break;
            }
            if (order < 0) break;
            if (order) pos = j - 1;
        }
        if (end == i) continue;
        unsigned at = i;
        if (pos < used) {
            at = prev[pos].at;
            HiVertex keep[21];
            memcpy(keep, v + i, (end - i) * sizeof *v);
            memmove(v + at + (end - i), v + at, (i - at) * sizeof *v);
            memcpy(v + at, keep, (end - i) * sizeof *v);
            for (unsigned j = used; j > pos; j--) {
                prev[j] = prev[j - 1];
                prev[j].at += end - i;
                prev[j].face.v = v + prev[j].at;
            }
        }
        prev[pos].at = at;
        prev[pos].face = face;
        prev[pos].face.v = v + at;
        if (++used == LIMIT) {
            used = LIMIT / 2;
            memmove(prev, prev + used, used * sizeof *prev);
        }
        i = end;
    }
    return count;
}

static void drawHiBatch(FrameCtx* f, int wide) {
    static uint8_t coarseMark[HI_MAX / 3];
    uint32_t count = wide ? vk.hiWideCount : vk.hiCount;
    const HiVertex* src = wide ? hiWideBuf : hiBuf;
    int n = vk.hiN;
    int tail = wide && vk.hiWideTailDraw;
    VkDescriptorSet targetSet = tail ? f->wideTailSet : f->set;
    int textureH = gvkHiWideHeight() * (tail ? -n : n);
    int wideH = tail ? vk.hiWideTailH * n : hiWideRasterHeight(n, vk.hiWideH);
    int tw = (wide ? vk.hiWideW : VRAM_W) * n, th = wide ? wideH : VRAM_H * n;
    /* The VRAM copy's triangles rasterise where the wide pass rasterises them
     * (HiVertex.rasterShift): its render area reaches as far as the wide
     * target's, within the device's limit (beyond it the shift is dropped:
     * the copies then differ at edges as they did before). */
    int rw = tw, rh = th;
    if (!wide && vk.hiWide != VK_NULL_HANDLE) {
        rw = vk.hiWideW * n > tw ? vk.hiWideW * n : tw;
        rh = (VRAM_H + 256) * n;
        if ((uint32_t)rw > vk.limits.maxFramebufferWidth) rw = tw;
        if (rh > wideH) rh = th;
    }
    if (wide) {
        hiShared.wideRetained = 0;
        hiWideFaces.count = 0;
        vk.hiWideCount = 0;
        vk.hiWideScanned = 0; vk.hiWideDependent = 0;
    } else {
        vk.hiCount = 0;
    }
    if (n == 0 || tw == 0 || count == 0) {
        return;
    }
    for (uint32_t i = 0; i < count; i += 3) {
        if (!(src[i].texWindow >> 20)) continue;
        /* The frame already reserves this batch and any pending draws. Use
         * only spare vertex space, at most 128 splits. Only the compacted
         * 4:3 list has a cut map. The wide list may still grow. */
        size_t used = f->vertexUsed + pendingBytes() + (size_t)count * sizeof(HiVertex);
        size_t extra = used < frameVertexBytes ? (frameVertexBytes - used) / sizeof(HiVertex) : 0;
        if (extra > 768) extra = 768;
        if (extra > HI_MAX - count) extra = HI_MAX - count;
        HiVertex* faces = wide ? hiWideBuf : hiBuf;
        count = gearOrder(faces, count, count + (uint32_t)extra, !wide && hiTwin.cuts ? hiRunCut : NULL);
        for (uint32_t j = 0; j < count; j++) faces[j].texWindow &= 0xfffffu;
        break;
    }
    int prevPreDraw = vk.hiPreDraw;
    vk.hiPreDraw = hiBatchHasPreMod(src, count);
    int viewportW, viewportH;
    hiBatchViewport(wide, wideH, n, &viewportW, &viewportH);
    /* hires.vert places integer edges on pixel centres. Only substitute
     * a scissor when the viewport transform is exact on both axes. */
    /* The lists use the actual target as their viewport. On Polaris the
     * narrow VRAM target at 4x and 8x is exact too. The tile path owns
     * separate attachments and must continue to see the original draws. */
    int flatTarget = vk.orderedEnabled ? vk.env.polaris && !wide && !vk.tileHiDraw && !vk.scene.planes &&
                         !(tw & (tw - 1)) && !(th & (th - 1)) :
                         !(viewportW & (viewportW - 1)) && !(viewportH & (viewportH - 1));
    if (flatTarget && !tail && n >= 2 && vk.hiColor == HIRES_COLOR_TRUE &&
        hiresSceneScaleNow() == n && !hiresSceneMsaaNow() && !hiresCoarseLarge()) {
        uint32_t taken = hiFlatPrefix(f, src, count, wide, rw, rh);
        src += taken;
        count -= taken;
        if (!count) { vk.hiPreDraw = prevPreDraw; return; }
    }
    /* A registered scene's batches also store depth (scene.c): the wide
     * target's only when it has a depth image of its own. */
    int sceneDepth = !tail && vk.scene.active && (!wide || vk.scene.targets == 2) && (!vk.orderedEnabled || vk.orderedDepthState > 0);
    if (sceneDepth) sceneSets(f, wide ? SCENE_WIDE : SCENE_NARROW);
    /* This pass reads the native VRAM and the copies written by the
     * preceding passes, including when there was no wide draw. */
    rasterBarrier(f->cmd);
    if(vk.orderedEnabled) {
        int q = gtStart(f->cmd, wide ? GT_HIWIDE : GT_HIRES);
        if (vk.env.hiresStats && q >= 0)
            hiPassStats(f, q, src, count, (HiPassStats){.ordered = 1});
        VkDeviceSize offset=f->vertexUsed;
        const int raster = hiresSceneScaleNow();
        const int samples = hiresSceneMsaaNow();
        int classify = (raster < n || samples) && hiBatchSceneRuns(src, count, coarseMark);
        for (uint32_t i = 0; i < count; i++) ((HiVertex*)src)[i].rasterShift = 0; /* the ordered list rasterises in place */
        memcpy(f->vertices.map+offset,src,(size_t)count*sizeof(HiVertex));
        HiDrawConstants c = {.n = n, .color = vk.hiColor, .targetW = tw, .targetH = th,
                             .wideW = vk.hiWideW * n, .wideH = textureH, .wideSplit = vk.hiWideH * n, .rasterScale = n};
        /* A registered scene's batches take the tile pass with its depth
         * plane (tileHiDepthPass) or the lists, which carry its depth; a wide
         * copy grown past its plane since the scene began ends the planes.
         * Everything else the tile pass where the device has it. */
        if (sceneDepth && vk.scene.planes &&
            (classify || (wide && (vk.hiWideW * n > vk.scene.planeW[SCENE_WIDE] || vk.hiWideH * n > vk.scene.planeH[SCENE_WIDE]))))
            scenePlanesFlush(f->cmd);
        VkDescriptorSet depthSet = VK_NULL_HANDLE;
        if (sceneDepth && !vk.scene.planes) {
            VRect r = vk.scene.rect[wide];
            c.depthX = r.x0 * n; c.depthY = r.y0 * n;
            c.depthW = (r.x1 - r.x0 + 1) * n; c.depthH = (r.y1 - r.y0 + 1) * n;
            depthSet = f->sceneDepthSet[wide];
        }
        for (uint32_t first = 0; first < count;) {
            int scene = classify && coarseMark[first / 3];
            int coarse = scene && raster < n;
            uint32_t end = classify ? first + 3 : count;
            while (end < count && coarseMark[end / 3] == scene) end += 3;
            const HiVertex* v = src + first;
            VkDeviceSize at = offset + (size_t)first * sizeof(*v);
            uint32_t run = end - first;
            VkPipeline aaPipeline = scene && samples ? hiMsaaPipeline(samples, depthSet != VK_NULL_HANDLE, coarse, wide) : VK_NULL_HANDLE;
            if (!aaPipeline && coarse && (depthSet ? !sceneCoarseEnsure() : !hiCoarseEnsure())) coarse = 0;
            if (aaPipeline) {
                HiDrawConstants draw = c;
                draw.rasterScale = coarse ? raster : n;
                draw.targetW = hiViewportSize(tw / n * draw.rasterScale);
                draw.targetH = hiViewportSize(th / n * draw.rasterScale);
                hiOrderedMsaaDraw(f, v, at, run, tw, th, wide, targetSet, depthSet, &draw, aaPipeline, samples);
            } else if (sceneDepth && vk.scene.planes) {
                tileHiDepthPass(f, wide, v, at, run, tw, th, viewportW, viewportH, &c);
            } else if (!tail && !coarse && !depthSet && tileScaleAllowed(n, 0) && (wide ? vk.tileHiWideDraw : vk.tileHiDraw)) {
                tileHiPass(f, wide, v, at, run, tw, th, viewportW, viewportH, &c);
            } else {
                HiDrawConstants draw = c;
                if (coarse) {
                    draw.rasterScale = raster;
                    draw.targetW = hiViewportSize(tw / n * raster);
                    draw.targetH = hiViewportSize(th / n * raster);
                    if (vk.direct.state > 0 && vk.direct.coarseState == 0) hiDirectCoarseMake();
                }
                if (!tail && vk.direct.state > 0 && (!coarse || (vk.direct.coarseDraw[wide][0] && vk.direct.coarseCopy[0])))
                    hiDirectRun(f, targetSet, depthSet, wide, v, at, run, tw, th, wide ? vk.hiWideW * n : VRAM_W * n,
                                wide ? vk.hiWideH * n : VRAM_H * n, &draw, hiresSceneEdgesNow());
                else
                    drawOrdered(f, v, sizeof(*v), at, 0, run, n, draw.rasterScale, tw, th,
                                wide ? 3 : 2, &draw, sizeof(draw), targetSet, depthSet, &draw.depthX, NULL);
            }
            first = end;
        }
        f->vertexUsed+=(size_t)count*sizeof(HiVertex);
        f->vertexUsed=(f->vertexUsed+sizeof(GpuVertex)-1)/sizeof(GpuVertex)*sizeof(GpuVertex);
        gtStop(f->cmd,q);vk.hiPreDraw=prevPreDraw;return;
    }
    if (hiSharedThread) hiSharedReady();
    int raster = hiresSceneScaleNow();
    int samples = hiresSceneMsaaNow();
    int anyCoarse = 0;
    if (raster < n) {
        anyCoarse = hiBatchSceneRuns(src, count, coarseMark);
    } else if (!hiresSceneScale() && n >= 4 && (n & 1) == 0 && hiresCoarseLarge() && !interpolationCapturing()) {
        raster = n / 2;
        anyCoarse = hiBatchCoarseRuns(src, count, coarseMark);
    }
    if (anyCoarse && (sceneDepth ? !sceneCoarseEnsure() : !hiCoarseEnsure())) anyCoarse = 0;
    if (vk.env.hiresStats) { /* what ends the coarse runs: the batch's triangles by class */
        uint32_t cls[8] = {0}, runs = 0, coarseRuns = 0; uint8_t prev = 2;
        for (uint32_t i = 0; i + 2 < count; i += 3) {
            const HiVertex* a = &src[i];
            int k = (a->mode & DRAW_FILL) ? 1 : (a->mode & DRAW_RESOLVED) ? 2 : (a->mode & DRAW_SCENE_RASTER) ? 3 :
                    (a->sample[3] & (0x100000u | 0x400000u)) ? 4 : a->sample[3] != 0 ? 5 : (a->mode & DRAW_FRINGE) ? 6 : (a->mode & DRAW_SURFACE) ? 7 : 0;
            cls[k]++;
            if (anyCoarse && coarseMark[i / 3] != prev) { runs++; coarseRuns += coarseMark[i / 3]; prev = coarseMark[i / 3]; }
        }
        gpuLog("hires batch: %s tris %u runs %u coarse %u | plain %u fill %u resolved %u captured %u replay %u sampled %u fringe %u surface %u",
               wide ? "wide" : "narrow", count / 3, runs, coarseRuns, cls[0], cls[1], cls[2], cls[3], cls[4], cls[5], cls[6], cls[7]);
    }
    if (rw == tw && rh == th && !wide) {
        for (uint32_t i = 0; i < count; i++) ((HiVertex*)src)[i].rasterShift = 0; /* no room to shift: as before */
    }
    VkDeviceSize offset = f->vertexUsed;
    memcpy(f->vertices.map + f->vertexUsed, src, (size_t)count * sizeof(HiVertex));
    vkCmdBindVertexBuffers(f->cmd, 0, 1, &f->vertices.buffer, &offset);
    const uint8_t* cut = !wide && hiTwin.cuts ? hiRunCut : NULL; /* (multisampled: nothing was taken from the front) */
    for (uint32_t first = 0; first < count;) {
        int runScale = anyCoarse && coarseMark[first / 3] ? raster : n;
        int coarse = runScale < n;
        int msaa = samples && hiSceneTriangle(src + first);
        uint32_t end = first + 3;
        HiShiftBoxes shifts = {0};
        hiShiftBoxesAdd(&shifts, src + first);
        while (end < count && (!anyCoarse || coarseMark[end / 3] == coarseMark[first / 3]) &&
               (!samples || hiSceneTriangle(src + end) == msaa) &&
               (!msaa || (src[end].rasterShift == src[first].rasterShift && (!cut || !cut[end / 3]))) &&
               hiShiftBoxesAdd(&shifts, src + end)) end += 3;
        uint32_t run = end - first;
        if (first > 0) rasterBarrier(f->cmd); /* the earlier run's pixels, in order */
        int q = gtStart(f->cmd, wide ? GT_HIWIDE : GT_HIRES);
        int native = !coarse && vk.hiColor == HIRES_COLOR_TRUE && hiNativeSamples(src + first, run);
        VkPipeline aaPipeline = VK_NULL_HANDLE;
        if (msaa) {
            if (native) aaPipeline = hiMsaaNativePipeline(samples, sceneDepth, wide);
            if (!aaPipeline) {
                native = 0;
                aaPipeline = hiMsaaPipeline(samples, sceneDepth, coarse, wide);
            }
        }
        /* The native true-colour shader already orders overlapping pixels.
         * Only the general path needs the pairwise overlap test. */
        VkPipeline pipeline = hiShared.nativeDraw[sceneDepth][wide];
        if (!msaa) native = native && pipeline != VK_NULL_HANDLE;
        int disjoint = 0;
        if (!aaPipeline && !native) {
            disjoint = hiBatchDisjoint(src + first, run);
            if (sceneDepth) pipeline = vk.scene.draw[wide][coarse][disjoint];
            else if (coarse) pipeline = wide ? (disjoint ? vk.hiWideCoarseUnorderedPipeline : vk.hiWideCoarsePipeline)
                                             : (disjoint ? vk.hiCoarseUnorderedPipeline : vk.hiCoarsePipeline);
            else pipeline = wide ? (disjoint ? vk.interpolationWidePipeline : vk.hiWidePipeline)
                                 : (disjoint ? vk.hiUnorderedPipeline : vk.hiDrawPipeline);
        }
        if (vk.env.hiresStats && q >= 0)
            hiPassStats(f, q, src + first, run, (HiPassStats){.interlock = !disjoint, .coarse = coarse, .native = native});
        /* One viewport for both copies, a power of two: the vertex shader's
         * NDC and the device's viewport transform are then exact, and with
         * the clip-space position (NDC x w) and the division identical the
         * window position is too, to the last bit (perspective textures:
         * w != 1), so the VRAM copy and the wide target rasterise a primitive
         * identically (hires.vert). The scissor keeps the pixels inside the
         * target. */
        int vw, vh;
        hiBatchViewport(wide, wideH, runScale, &vw, &vh);
        VkRect2D scissor = aaPipeline ?
            hiMsaaScissor(src + first, run, runScale, (rw / n) * runScale, (rh / n) * runScale) :
            hiBatchScissor(src + first, run, runScale, (rw / n) * runScale, (rh / n) * runScale);
        HiDrawConstants c = {.n = n, .color = vk.hiColor, .targetW = vw, .targetH = vh,
                             .wideW = vk.hiWideW * n, .wideH = textureH, .wideSplit = vk.hiWideH * n, .rasterScale = runScale};
        if (sceneDepth) {
            VRect r = vk.scene.rect[wide];
            c.depthX = r.x0 * n; c.depthY = r.y0 * n;
            c.depthW = (r.x1 - r.x0 + 1) * n; c.depthH = (r.y1 - r.y0 + 1) * n;
        }
        VkDescriptorSet depthSet = sceneDepth ? f->sceneDepthSet[wide] : VK_NULL_HANDLE;
        if (aaPipeline) {
            hiMsaaDraw(f->cmd, aaPipeline, targetSet, depthSet, scissor, &c, samples, first, run);
        } else {
            hiDrawState(f->cmd, pipeline, targetSet, depthSet, &c);
            VkRenderingInfo ri = {.sType = VK_STRUCTURE_TYPE_RENDERING_INFO, .layerCount = 1};
            ri.renderArea.extent = (VkExtent2D){(uint32_t)rw, (uint32_t)rh};
            vkCmdBeginRendering(f->cmd, &ri);
            vkCmdSetScissor(f->cmd, 0, 1, &scissor);
            vkCmdPushConstants(f->cmd, vk.hiLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(c), &c);
            vkCmdDraw(f->cmd, run, 1, first, 0);
            vkCmdEndRendering(f->cmd);
        }
        gtStop(f->cmd, q);
        first = end;
    }
    /* Back on the 1x passes' vertex grid (their draws index by vertex). */
    f->vertexUsed += (size_t)count * sizeof(HiVertex);
    f->vertexUsed = (f->vertexUsed + sizeof(GpuVertex) - 1) / sizeof(GpuVertex) * sizeof(GpuVertex);
    vk.hiPreDraw = prevPreDraw;
}

/* A resolved native box used to end every draw batch, upload 1x pixels,
 * then replicate them in a utility pass. Own its words in this context and
 * let the normal ordered enhanced batch write exactly the same RGB/mask. */
static void hiResolveCpuNow(VRect r,const uint16_t* data,int pitch) {
    if(!vk.hiN)return;
    int w=r.x1-r.x0+1,h=r.y1-r.y0+1;
    size_t words=((size_t)w*h+1)/2,bytes=words*4;
    hiReserve(6,0);
    if(frame()->spanUsed+bytes>SPAN_BYTES) { endBatch();submitFrame(NULL,NULL);hiReserve(6,0); }
    FrameCtx* f=frame();uint32_t offset=(uint32_t)(f->spanUsed/4);
    uint32_t* out=(uint32_t*)(f->spans.map+f->spanUsed);memset(out,0,bytes);
    for(int y=0;y<h;y++)for(int x=0;x<w;x++) {
        size_t at=(size_t)y*w+x;out[at/2]|=(uint32_t)data[(size_t)y*pitch+x]<<((at&1)*16);
    }
    f->spanUsed+=bytes;
    HiVertex v[6]={0};int xs[6]={0,1,0,1,0,1},ys[6]={0,0,1,0,1,1};
    for(int k=0;k<6;k++) {
        v[k].x=xs[k]?r.x1+1:r.x0;v[k].y=ys[k]?r.y1+1:r.y0;v[k].w=1;
        v[k].mode=DRAW_RESOLVED;v[k].clipMin=(uint32_t)r.x0|(uint32_t)r.y0<<16;
        v[k].clipMax=(uint32_t)r.x1|(uint32_t)r.y1<<16;
        v[k].sample[0]=offset;v[k].sample[1]=(uint32_t)r.x0|(uint32_t)r.y0<<16;v[k].sample[2]=(uint32_t)w;
    }
    hiDrawTexture(v,6,0,NULL,0,1,0,NULL);
}

void cpuResolveFlush(void) {
    if(!cpuResolve || !cpuResolve->pending || cpuResolve->flushing)return;
    cpuResolve->flushing=1;cpuResolve->pending=0;
    endNativeBatch();
    for(int y=cpuResolve->y0;y<=cpuResolve->y1;) {
        const uint64_t* row=cpuResolve->mask[y];
        int end=y+1;
        while(end<=cpuResolve->y1 && !memcmp(row,cpuResolve->mask[end],sizeof(cpuResolve->mask[0])))end++;
        for(int x=0;x<VRAM_W;) {
            if(!(row[x/64]&(UINT64_C(1)<<(x&63)))) { x++;continue; }
            int x0=x++;
            while(x<VRAM_W && (row[x/64]&(UINT64_C(1)<<(x&63))))x++;
            hiResolveCpuNow((VRect){x0,y,x-1,end-1},&cpuResolve->words[y][x0],VRAM_W);
        }
        y=end;
    }
    memset(cpuResolve->mask,0,sizeof(cpuResolve->mask));
    endNativeBatch();cpuResolve->flushing=0;
}

void gvkHiResolveCpu(VRect r,const uint16_t* data,int pitch) {
    if(!vk.hiN)return;
    if(!cpuResolve)cpuResolve=calloc(1,sizeof(*cpuResolve));
    if(!cpuResolve) { hiResolveCpuNow(r,data,pitch);return; }
    /* An earlier enhanced draw precedes this opaque replacement. */
    if(vk.hiCount)endNativeBatch();
    if(!cpuResolve->pending) { cpuResolve->y0=r.y0;cpuResolve->y1=r.y1; }
    if(r.y0<cpuResolve->y0)cpuResolve->y0=r.y0;
    if(r.y1>cpuResolve->y1)cpuResolve->y1=r.y1;
    cpuResolve->pending=1;
    for(int y=r.y0;y<=r.y1;y++) {
        memcpy(&cpuResolve->words[y][r.x0],data+(size_t)(y-r.y0)*pitch,(size_t)(r.x1-r.x0+1)*2);
        for(int w=r.x0/64;w<=r.x1/64;w++) {
            uint64_t bits=UINT64_MAX;
            if(w==r.x0/64)bits&=UINT64_MAX<<(r.x0&63);
            if(w==r.x1/64)bits&=UINT64_MAX>>(63-(r.x1&63));
            cpuResolve->mask[y][w]|=bits;
        }
    }
}

/* LoadImage has just finished the CPU copy, masks included. When the
 * enhanced image needs a plain replica, read the same native upload as
 * the next draw. No second staging copy or scratch-image transfer. */
void gvkUploadShadow(VRect r, int replicate) {
    const uint16_t* src = &vramShadow[r.y0][r.x0];
    if (replicate && vk.hiN == 1 && tileAny()) {
        /* The tile renderer has a direct 32-bit upload at 1x. */
        gvkHiLoad(r, src, VRAM_W, HI_LOAD_REPLICATE, 0, NULL, 0);
        replicate = 0;
    }
    if (replicate) {
        vramFlushCpuWrites(r);
        cpuResolveFlush();
        endBatch();
    }
    gvkUpload(r, src, VRAM_W);
    if (replicate) hiReplicate(0, 0, r, r.x0, r.y0);
}

void gvkHiLoad(VRect r, const uint16_t* data, int pitch, int how, int slot, const uint16_t* ref, int refPitch) {
    vramFlushCpuWrites(r);
    int n = vk.hiN;
    if (n == 0) {
        return;
    }
    if (n == 1 && how == HI_LOAD_REPLICATE && tileAny()) {
        cpuResolveFlush();
        uploadImage(vk.hiVram, r, data, pitch);
        return;
    }
    int w = r.x1 - r.x0 + 1, h = r.y1 - r.y0 + 1;
    HiUtilConstants u = {0};
    u.n = n;
    u.target = 0;
    u.dst0[0] = r.x0;
    u.dst0[1] = r.y0;
    if (how == HI_LOAD_STASH && w <= HI_STASH_W && h <= HI_STASH_H && slot >= 0 && slot < HI_STASH_SLOTS) {
        /* The upload at (0, 0) of the scratch image, the stash's 1x picture below. */
        uploadImage(vk.scratch, (VRect){0, 0, w - 1, h - 1}, data, pitch);
        uploadImage(vk.scratch, (VRect){0, HI_STASH_H, w - 1, HI_STASH_H + h - 1}, ref, refPitch);
        u.op = HI_OP_LOAD;
        u.refKind = 1;
        u.ref0[1] = HI_STASH_H;
        u.hiKind = 1;
        u.hi0[1] = slot * HI_STASH_H * n;
    } else {
        uploadImage(vk.scratch, r, data, pitch);
        u.op = how == HI_LOAD_KEEP ? HI_OP_LOAD : HI_OP_REPLICATE;
        u.srcKind = 2;
        u.src0[0] = r.x0;
        u.src0[1] = r.y0;
    }
    hiUtil(&u, r.x0 * n, r.y0 * n, w * n, h * n);
}

int gvkHiFeedbackSource(VRect source) {
    int n=vk.hiN,w=source.x1-source.x0+1,h=source.y1-source.y0+1;
    if(!n||!hiScratchFor(w*n,h*n))return 0;
    hiWideRows(source.y1+1);
    if(vk.hiN!=n)return 0; /* growth turned upscaling off */
    copyImage(vk.hiWide,source.x0*n,source.y0*n,vk.hiScratch,0,0,w*n,h*n);return 1;
}

void gvkHiStash(VRect r, int slot) {
    int n = vk.hiN;
    int w = r.x1 - r.x0 + 1, h = r.y1 - r.y0 + 1;
    if (n == 0 || slot < 0 || slot >= HI_STASH_SLOTS || w > HI_STASH_W || h > HI_STASH_H) {
        return;
    }
    copyImage(vk.hiVram, r.x0 * n, r.y0 * n, vk.hiStash, 0, slot * HI_STASH_H * n, w * n, h * n);
}

/* A move inside the copy of VRAM: a copy, or with the mask bits a pass. */
static void hiBlit(VkImage from, int srcKind, int sx, int sy, VRect d, int setMask, int checkMask) {
    int n = vk.hiN;
    int w = (d.x1 - d.x0 + 1) * n, h = (d.y1 - d.y0 + 1) * n;
    if (!setMask && !checkMask) {
        copyImage(from, sx, sy, vk.hiVram, d.x0 * n, d.y0 * n, w, h);
        return;
    }
    HiUtilConstants u = {0};
    u.n = n;
    u.op = HI_OP_BLIT;
    u.srcKind = srcKind;
    u.dst0[0] = d.x0;
    u.dst0[1] = d.y0;
    u.src0[0] = sx;
    u.src0[1] = sy;
    u.flags = (setMask ? 1 : 0) | (checkMask ? 2 : 0);
    hiUtil(&u, d.x0 * n, d.y0 * n, w, h);
}

/* An unmasked upward scroll has no dependence on earlier rows. For a
 * single image, assign every pixel in a column with the same row modulo
 * the displacement to one invocation. It can read ahead before writing
 * without racing another invocation or going through the scratch image. */
static int hiMoveUp(int wide, int sx, int sy, int dx, int dy, int w, int h) {
    int n = vk.hiN, step = sy - dy;
    /* Keep long serial chains and moves crossing a split on the copy path. */
    if (!vk.moveUp || n < 2 || sx != dx || step <= 0 || step >= h || h > 16 * step ||
        sx < 0 || dy < 0 || sx + w > (wide ? vk.hiWideW : VRAM_W) ||
        sy + h > (wide ? vk.hiWideH : VRAM_H)) return 0;
    HiUtilConstants u = {.op = HI_OP_MOVE_UP, .target = wide, .n = n,
                         .src0 = {step * n, (dy + h) * n}};
    hiUtil(&u, dx * n, dy * n, w * n, step * n);
    return 1;
}

void gvkHiMove(const VPiece* src, int ns, const VPiece* dst, int nd, int w, int h, int setMask, int checkMask) {
    int n = vk.hiN;
    if (n == 0) {
        return;
    }
    if (ns == 1 && nd == 1 && !rectsMeet(src[0].r, dst[0].r)) {
        hiBlit(vk.hiVram, 0, src[0].r.x0 * n, src[0].r.y0 * n, dst[0].r, setMask, checkMask);
        return;
    }
    if (ns == 1 && nd == 1 && !setMask && !checkMask &&
        hiMoveUp(0, src[0].r.x0, src[0].r.y0, dst[0].r.x0, dst[0].r.y0, w, h)) return;
    /* Overlapping, or wrapping round VRAM: through the scratch image; where
     * source and destination meet, in the 1x copy's steps (vram.c
     * vramCopySteps, libgpu.c moveCopy), so both copies agree. */
    if (!hiScratchFor(w * n, h * n)) {
        return;
    }
    static uint16_t step[VRAM_H * (VRAM_W / COPY_PIECE)];
    static VRect rects[VRAM_H * (VRAM_W / COPY_PIECE)];
    int meet = vramCopyMeets(src, ns, dst, nd);
    /* The first piece of vramWrap starts at the copy's corner. */
    int sx = src[0].r.x0, sy = src[0].r.y0, dx = dst[0].r.x0, dy = dst[0].r.y0;
    int steps = meet ? vramCopySteps(sx, sy, dx, dy, w, h, step) : 1;
    for (int s = 0; s < steps; s++) {
        int nr = 1;
        rects[0] = (VRect){0, 0, w - 1, h - 1};
        if (meet) {
            nr = vramCopyStepRects(step, w, h, s, rects);
        }
        for (int pass = 0; pass < 2; pass++) {
            for (int k = 0; k < nr; k++) {
                VRect r = rects[k];
                VPiece p[4];
                int np = vramWrap((pass ? dx : sx) + r.x0, (pass ? dy : sy) + r.y0, r.x1 - r.x0 + 1, r.y1 - r.y0 + 1, p);
                for (int i = 0; i < np; i++) {
                    int ox = (r.x0 + p[i].dx) * n, oy = (r.y0 + p[i].dy) * n;
                    if (pass == 0) {
                        copyImage(vk.hiVram, p[i].r.x0 * n, p[i].r.y0 * n, vk.hiScratch, ox, oy,
                                  (p[i].r.x1 - p[i].r.x0 + 1) * n, (p[i].r.y1 - p[i].r.y0 + 1) * n);
                    } else {
                        hiBlit(vk.hiScratch, 1, ox, oy, p[i].r, setMask, checkMask);
                    }
                }
            }
        }
    }
}

void gvkUploadWideMasked(VRect r, const uint16_t* src, int pitch) {
    if (vk.device == VK_NULL_HANDLE) {
        return;
    }
    wideTouch(r.x1);
    hiWideRows(r.y1 + 1);
    hiWideReserve(r);
    uploadImage(vk.wide, r, src, pitch);
    int n = vk.hiN;
    if (n != 0 && vk.hiWide != VK_NULL_HANDLE) {
        HiUtilConstants u = {0};
        u.n = n;
        u.op = HI_OP_MASK;
        u.target = 1;
        hiUtil(&u, r.x0 * n, r.y0 * n, (r.x1 - r.x0 + 1) * n, (r.y1 - r.y0 + 1) * n);
    }
}

static int readImage32(VkImage image, uint32_t* dst, int x, int y, int w, int h, int tw, int th) {
    if (image == VK_NULL_HANDLE || w <= 0 || h <= 0 || x < 0 || y < 0 || x + w > tw || y + h > th) {
        return 0;
    }
    size_t bytes = (size_t)w * h * 4;
    if (bytes > vk.hiReadbackBytes) {
        destroyHostBuffer(&vk.hiReadback);
        vk.hiReadbackBytes = 0;
        if (!tryHostBufferMemory(&vk.hiReadback, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, 1, 0)) {
            gpuWarnOnce("hi-readback", "vulkan: no memory to read a %dx%d picture back", w, h);
            return 0;
        }
        vk.hiReadbackBytes = bytes;
    }
    endBatch();
    VkCommandBuffer cmd = recording();
    barrierIfNeeded(cmd);
    hiTwinTransfer(image, x, y, VK_NULL_HANDLE, 0, 0, w, h);
    VkBufferImageCopy c = {0};
    c.imageSubresource = colorLayers;
    c.imageOffset.x = x;
    c.imageOffset.y = y;
    c.imageExtent.width = (uint32_t)w;
    c.imageExtent.height = (uint32_t)h;
    c.imageExtent.depth = 1;
    vkCmdCopyImageToBuffer(cmd, image, VK_IMAGE_LAYOUT_GENERAL, vk.hiReadback.buffer, 1, &c);
    hostReadBarrier(cmd);
    vk.needBarrier = 1;
    FrameCtx* f = frame();
    submitFrame(NULL, NULL);
    waitFrame(f);
    memcpy(dst, vk.hiReadback.map, bytes);
    return 1;
}

void gvkHiReadTrim(void) {
    if (vk.hiReadbackBytes <= (size_t)16 << 20) return;
    destroyHostBuffer(&vk.hiReadback);
    vk.hiReadbackBytes = 0;
}

int gvkHiRead(int wide, uint32_t* dst, int x, int y, int w, int h) {
    if(!wide)cpuResolveFlush();
    if (!vk.hiN) return 0;
    int stripY = WIDE_VIEW_Y * vk.hiN;
    if (wide && vk.widePictureReady && y >= stripY && y - stripY + h <= vk.widePictureH && x + w <= vk.widePictureW)
        return readImage32(vk.widePicture, dst, x, y - stripY, w, h, vk.widePictureW, vk.widePictureH);
    if (wide && y>=0 && h>0 && y+h<=WIDE_H*vk.hiN)
        hiWideArea((x+w+vk.hiN-1)/vk.hiN, (y+h+vk.hiN-1)/vk.hiN);
    int n = vk.hiN;
    if (!n) return 0; /* growth may have exhausted the heap */
    int split = vk.hiWideSplit * n;
    if (wide && vk.hiWideTail && y + h > split) {
        int first = y < split ? split - y : 0;
        if (first && !readImage32(vk.hiWide, dst, x, y, w, first, vk.hiWideW * n, vk.hiWideH * n)) return 0;
        return readImage32(vk.hiWideTail, dst + (size_t)first * w, x, y + first - split, w, h - first,
                           vk.hiWideTailW * n, vk.hiWideTailH * n);
    }
    return readImage32(wide ? vk.hiWide : vk.hiVram, dst, x, y, w, h, (wide ? vk.hiWideW : VRAM_W) * n,
                       (wide ? vk.hiWideH : VRAM_H) * n);
}
int gvkInterpolationRead(uint32_t* dst, int x, int y, int w, int h) {
    return readImage32(vk.interpolationImage[INTERP_FRAMES],dst,x,y,w,h,
        vk.interpolationCanvasW*vk.interpolationN,vk.interpolationCanvasH*vk.interpolationN);
}


void gvkReadback(VRect r, uint16_t* dst, int pitch) {
    /* Only uploads inside the copied rectangle can affect this read.
     * Keep distant CPU-owned tiles queued for the draw that consumes them. */
    vramFlushCpuWrites(r);
    endBatch();
    vk.statReadbacks++;
    if (vk.env.stats) gpuLog("vkstat: readback %d,%d %dx%d", r.x0, r.y0, r.x1 - r.x0 + 1, r.y1 - r.y0 + 1);
    VkCommandBuffer cmd = recording();
    barrierIfNeeded(cmd);
    VkBufferImageCopy c = {0};
    c.imageSubresource = colorLayers;
    int w = r.x1 - r.x0 + 1, h = r.y1 - r.y0 + 1;
    c.imageOffset.x = r.x0;
    c.imageOffset.y = r.y0;
    c.imageExtent.width = (uint32_t)w;
    c.imageExtent.height = (uint32_t)h;
    c.imageExtent.depth = 1;
    vkCmdCopyImageToBuffer(cmd, vk.vram, VK_IMAGE_LAYOUT_GENERAL, vk.readback.buffer, 1, &c);
    hostReadBarrier(cmd);
    vk.needBarrier = 1;
    FrameCtx* f = frame();
    submitFrame(NULL, NULL);
    waitFrame(f);
    if (vk.vram32) {
        const uint32_t* s = (const uint32_t*)vk.readback.map;
        for (int y = 0; y < h; y++) {
            uint16_t* row = dst + (size_t)y * pitch;
            const uint32_t* sr = s + (size_t)y * w;
            for (int x = 0; x < w; x++) row[x] = (uint16_t)sr[x];
        }
    } else {
        for (int y = 0; y < h; y++)
            memcpy(dst + (size_t)y * pitch, vk.readback.map + (size_t)y * w * 2, (size_t)w * 2);
    }
}

/* Late reads (save states: rewind's captures and the anchor): copies queued
 * behind the work recorded so far, into a buffer of their own, without
 * waiting. They go with the frame unless a capture needs to submit them
 * early (gvkLateSubmit). A wait before submission also sends them.
 *
 * Two sets, each with its own copies in flight and its own buffers, so that
 * neither is waited for or written over on the other's account: a list's
 * (GVK_LATE_LIST: a rewind capture, two buffers by turns, as rewind's pack
 * worker may still be comparing the last list's pixels where they landed)
 * and a body's (GVK_LATE_BODY: the anchor, one buffer: its pixels are copied
 * out of it before its next). Until they were apart, the anchor had rewind's
 * last capture completed first, worker and all: 4 ms of the game thread once
 * a second with rewind on (xg-x0kf). */
#define LATE_BYTES ((size_t)VRAM_W * VRAM_H * 2 + (size_t)WIDE_W * WIDE_VIEW_Y * 2 + (64u << 10))
/* The most reads in one capture: every run of drawn 16x16 tiles (vram.c: 32 rows of 64, at most every other one), and
 * the wide target's strips. A read past them is waited for on its own: 12 waits an anchor in a battle with 16. */
#define LATE_READS (VRAM_H / 16 * (VRAM_W / 16 / 2) + 16)
typedef struct {
    HostBuffer bufs[2]; /* (a body's set uses the first alone) */
    HostBuffer* buf;
    uint16_t* out16[2]; /* when vk.vram32: narrowed 16-bit view matching bufs[0/1] */
    uint16_t* out;
    size_t used;
    size_t used16;
    struct { size_t dst16, src32, count; } reads[LATE_READS]; /* (vk.vram32 alone) */
    int readCount;
    int queued, frame;
    uint64_t use;
} LateSet;
static LateSet lateSets[GVK_LATE_SETS];

/* The first anchor used to allocate and map this buffer while the game
 * was parked. Try once during boot. The ordinary lazy allocation still
 * covers a late device, a failed reservation and device recreation. */
void gvkPrepareAnchorReadback(void) {
    HostBuffer* buf = &lateSets[GVK_LATE_BODY].bufs[0];
    if (vk.device && !buf->buffer)
        tryHostBufferMemory(buf, vk.vram32 ? LATE_BYTES * 2 : LATE_BYTES, VK_BUFFER_USAGE_TRANSFER_DST_BIT, 1, 0);
}

ptrdiff_t gvkLateRead(int set, int wide, VRect r) {
    LateSet* late = &lateSets[set];
    if(!wide)vramFlushCpuWrites(r);
    int w = r.x1 - r.x0 + 1, h = r.y1 - r.y0 + 1;
    size_t bpp = vk.vram32 ? 4 : 2;
    size_t bytes = (size_t)w * h * bpp;
    size_t bytes16 = (size_t)w * h * 2;
    size_t cap = vk.vram32 ? LATE_BYTES * 2 : LATE_BYTES;
    if (vk.device == VK_NULL_HANDLE || (wide && vk.wide == VK_NULL_HANDLE) || w <= 0 || h <= 0) {
        return -1;
    }
    if (!late->queued) {
        late->used = 0;
        late->used16 = 0;
        late->readCount = 0;
        int idx = set == GVK_LATE_LIST ? (late->buf == &late->bufs[0]) : 0;
        late->buf = &late->bufs[idx];
        if (vk.vram32) {
            if (!late->out16[idx]) late->out16[idx] = malloc(LATE_BYTES);
            if (!late->out16[idx]) return -1;
            late->out = late->out16[idx];
        }
    }
    if (late->used + bytes > cap || late->used16 + bytes16 > LATE_BYTES ||
        (vk.vram32 && late->readCount >= (int)(sizeof(late->reads) / sizeof(late->reads[0])))) {
        return -1;
    }
    if (late->buf->buffer == VK_NULL_HANDLE) {
        createHostBuffer(late->buf, cap, VK_BUFFER_USAGE_TRANSFER_DST_BIT, 1);
    }
    endBatch();
    VkCommandBuffer cmd = recording();
    barrierIfNeeded(cmd);
    VkBufferImageCopy c = {0};
    c.bufferOffset = late->used;
    c.imageSubresource = colorLayers;
    c.imageOffset.x = r.x0;
    c.imageOffset.y = r.y0;
    c.imageExtent.width = (uint32_t)w;
    c.imageExtent.height = (uint32_t)h;
    c.imageExtent.depth = 1;
    vkCmdCopyImageToBuffer(cmd, wide ? vk.wide : vk.vram, VK_IMAGE_LAYOUT_GENERAL, late->buf->buffer, 1, &c);
    hostReadBarrier(cmd);
    vk.needBarrier = 1;
    late->queued = 1;
    late->frame = vk.cur;
    late->use = frame()->uses;
    ptrdiff_t at = (ptrdiff_t)(late->used16 / 2);
    if (vk.vram32) {
        late->reads[late->readCount].dst16 = late->used16 / 2;
        late->reads[late->readCount].src32 = late->used / 4;
        late->reads[late->readCount].count = (size_t)w * h;
        late->readCount++;
    }
    late->used += (bytes + 15) & ~(size_t)15;
    late->used16 += (bytes16 + 15) & ~(size_t)15;
    return at;
}

/* The copies are a few microseconds of the device's time. Left in the frame
 * being recorded they would go with it at the next present, and the capture
 * after (one vblank on at rewind_interval 1) would wait for that whole
 * frame's drawing: 7.6 ms a vblank in a Gear battle at 9x with the scene
 * effects (xg-28us). Handed over now, alone, they are long done by then. */
void gvkLateSubmit(int set) {
    LateSet* late = &lateSets[set];
    if (!late->queued) return;
    FrameCtx* f = &vk.frames[late->frame];
    if (f->uses != late->use || !f->recording) return; /* already on its way */
    endBatch();
    submitFrame(NULL, NULL);
}

int gvkLateReady(int set) {
    const LateSet* late = &lateSets[set];
    if (!late->queued) return 1;
    const FrameCtx* f = &vk.frames[late->frame];
    if (f->uses != late->use) return 1; /* the fence was waited for before reuse */
    if (f->recording) return 0;
    /* A device error goes through gvkLateWait's normal error handling. */
    return !f->submitted || vkGetFenceStatus(vk.device, f->fence) != VK_NOT_READY;
}

const uint16_t* gvkLateWait(int set) {
    LateSet* late = &lateSets[set];
    if (late->queued) {
        FrameCtx* f = &vk.frames[late->frame];
        if (f->uses == late->use) { /* else used again since: its fence was waited for first */
            if (f->recording) {
                endBatch();
                submitFrame(NULL, NULL); /* not handed over yet (no frame since) */
            }
            waitFrame(f);
        }
        if (vk.vram32 && late->buf && late->out) {
            const uint32_t* s = (const uint32_t*)late->buf->map;
            for (int r = 0; r < late->readCount; r++) {
                uint16_t* d = late->out + late->reads[r].dst16;
                const uint32_t* p = s + late->reads[r].src32;
                size_t cnt = late->reads[r].count;
                for (size_t i = 0; i < cnt; i++) d[i] = (uint16_t)p[i];
            }
        }
        late->queued = 0;
    }
    if (vk.vram32) return late->out;
    return late->buf != NULL ? (const uint16_t*)late->buf->map : NULL;
}

int gvkHasInterlock(void) {
    return vk.interlock;
}

/* Another thread's readback (a stall report while the game thread spins in a
 * loop that reaches no safe point): the second queue with its own pool,
 * fence and buffer, so nothing the game thread holds is touched. What the
 * game recorded since its last submission is not in the picture. */
int gvkRescueRead(int wide, uint16_t* dst, int x, int y, int w, int h) {
    size_t bpp = vk.vram32 ? 4 : 2;
    if (vk.device == VK_NULL_HANDLE || vk.rescueQueue == VK_NULL_HANDLE || w <= 0 || h <= 0 ||
        (size_t)w * h * bpp > readbackBytes()) {
        return 0;
    }
    if (vk.rescuePool == VK_NULL_HANDLE) {
        VkCommandPoolCreateInfo pi = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        pi.queueFamilyIndex = vk.queueFamily;
        if (vkCreateCommandPool(vk.device, &pi, NULL, &vk.rescuePool) != VK_SUCCESS) {
            return 0;
        }
        VkCommandBufferAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ai.commandPool = vk.rescuePool;
        ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ai.commandBufferCount = 1;
        VkFenceCreateInfo fi = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        if (vkAllocateCommandBuffers(vk.device, &ai, &vk.rescueCmd) != VK_SUCCESS ||
            vkCreateFence(vk.device, &fi, NULL, &vk.rescueFence) != VK_SUCCESS) {
            vkDestroyCommandPool(vk.device, vk.rescuePool, NULL);
            vk.rescuePool = VK_NULL_HANDLE;
            return 0;
        }
        createHostBuffer(&vk.rescueBuffer, readbackBytes(), VK_BUFFER_USAGE_TRANSFER_DST_BIT, 1);
    }
    /* The game thread's submitted work first (its writes become available). */
    for (int i = 0; i < FRAMES; i++) {
        if (vk.frames[i].submitted &&
            vkWaitForFences(vk.device, 1, &vk.frames[i].fence, VK_TRUE, 500000000ull) != VK_SUCCESS) {
            return 0; /* the device is still busy with it, or lost */
        }
    }
    VkCommandBuffer cmd = vk.rescueCmd;
    VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (vkResetCommandBuffer(cmd, 0) != VK_SUCCESS || vkBeginCommandBuffer(cmd, &bi) != VK_SUCCESS) {
        return 0;
    }
    fullBarrier(cmd);
    VkBufferImageCopy c = {0};
    c.imageSubresource = colorLayers;
    c.imageOffset.x = x;
    c.imageOffset.y = y;
    c.imageExtent.width = (uint32_t)w;
    c.imageExtent.height = (uint32_t)h;
    c.imageExtent.depth = 1;
    vkCmdCopyImageToBuffer(cmd, wide ? vk.wide : vk.vram, VK_IMAGE_LAYOUT_GENERAL, vk.rescueBuffer.buffer, 1, &c);
    hostReadBarrier(cmd);
    if (vkEndCommandBuffer(cmd) != VK_SUCCESS) {
        return 0;
    }
    VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd;
    vkResetFences(vk.device, 1, &vk.rescueFence);
    if (vkQueueSubmit(vk.rescueQueue, 1, &si, vk.rescueFence) != VK_SUCCESS ||
        vkWaitForFences(vk.device, 1, &vk.rescueFence, VK_TRUE, 2000000000ull) != VK_SUCCESS) {
        vk.rescueQueue = VK_NULL_HANDLE; /* its command buffer may still be pending: not again */
        return 0;
    }
    if (vk.vram32) {
        const uint32_t* s = (const uint32_t*)vk.rescueBuffer.map;
        size_t n = (size_t)w * h;
        for (size_t i = 0; i < n; i++) dst[i] = (uint16_t)s[i];
    } else {
        memcpy(dst, vk.rescueBuffer.map, (size_t)w * h * 2);
    }
    return 1;
}


/* ---- setup -------------------------------------------------------------------------- */

/* Even small Xe allocations can stall startup under pressure. These
 * images live until shutdown. Publish them only after all four binds
 * succeed, so any refusal can retry with the usual separate allocations. */
static int createTargetBlock(void) {
    if (!vkGetImageMemoryRequirements2) return 0;
    const struct { VkImage* target; VkFormat format; int w, h; } spec[] = {
        {&vk.vram, vramFormat(), VRAM_W, VRAM_H},
        {&vk.scratch, vramFormat(), VRAM_W, VRAM_H},
        {&vk.wide, vramFormat(), WIDE_W, WIDE_H},
        {&vk.dummy32, VK_FORMAT_R32_UINT, 1, 1}
    };
    VkImage images[SDL_arraysize(spec)];
    VkDeviceSize offsets[SDL_arraysize(spec)];
    VkDeviceMemory memory = VK_NULL_HANDLE;
    BlockLayout layout = {.types = UINT32_MAX};
    int made = 0;
    VkImageUsageFlags usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    for (size_t i = 0; i < SDL_arraysize(spec); i++) {
        if (makeStorageImage(&images[i], spec[i].format, usage, spec[i].w, spec[i].h) != VK_SUCCESS) goto fail;
        made++;
        if (!blockImage(&layout, images[i], &offsets[i])) goto fail;
    }
    VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = layout.size,
                               .memoryTypeIndex = findMemory(layout.types, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0)};
    if (vkAllocateMemory(vk.device, &ai, NULL, &memory) != VK_SUCCESS) {
        memory = VK_NULL_HANDLE;
        goto fail;
    }
    for (int i = 0; i < made; ++i)
        if (vkBindImageMemory(vk.device, images[i], memory, offsets[i]) != VK_SUCCESS) goto fail;
    if (vk.failTest & VK_FAIL_FRAME_BLOCK) goto fail;
    for (int i = 0; i < made; ++i) *spec[i].target = images[i];
    vk.targetBlock = memory;
    gpuLog("vulkan: shared native targets (%llu KiB)", (unsigned long long)(layout.size / 1024));
    return 1;
fail:
    for (int i = 0; i < made; ++i) vkDestroyImage(vk.device, images[i], NULL);
    if (memory) vkFreeMemory(vk.device, memory, NULL);
    return 0;
}

/* VRAM and the wide target, each a colour attachment as well where the tile image passes read them. A driver
 * that refuses them so: both without, and no tile image passes. */
static void createTargets16(void) {
    VkImageUsageFlags usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (tileAny()) {
        VkImageUsageFlags tileUsage = usage | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                                      (vk.tileRoaa ? VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT : 0);
        Making before = makingBegin(VK_FAIL_ATTACHMENT, 1);
        VkResult r = makingFailTest();
        if (r == VK_SUCCESS) r = tryImage16(&vk.vram, &vk.vramMemory, tileUsage, VRAM_W, VRAM_H);
        if (r == VK_SUCCESS) {
            r = tryImage16(&vk.wide, &vk.wideMemory, tileUsage, WIDE_W, WIDE_H);
            VkImageView none = VK_NULL_HANDLE;
            if (r != VK_SUCCESS) destroyImage(&vk.vram, &vk.vramMemory, &none);
        }
        makingEnd(before);
        if (r == VK_SUCCESS) return;
        gpuLog("vulkan: VRAM and the wide target as tile image attachments failed (VkResult %d): tile image off", (int)r);
        vk.tileImage = 0;
        vk.tileRoaa = 0;
    }
    createVramImage(&vk.vram, &vk.vramMemory, usage);
    createImage16(&vk.wide, &vk.wideMemory, usage, WIDE_W, WIDE_H);
}

/* The native draws' pipelines: with interlock where the device has it, and without it (the ordered fallback or
 * the exact split batches) when the driver refuses those. Without interlock there is nothing lower. */
static void createDrawPipelines(void) {
    if (vk.interlock) {
        Making before = makingBegin(VK_FAIL_INTERLOCK, 1);
        vk.drawPipeline = createPipeline(drawVertSpv, sizeof(drawVertSpv), drawInterlockFragSpv,
                                         sizeof(drawInterlockFragSpv), 1, VK_FORMAT_UNDEFINED);
        vk.wideDrawPipeline = createPipeline(drawWideVertSpv, sizeof(drawWideVertSpv), drawWideInterlockFragSpv,
                                             sizeof(drawWideInterlockFragSpv), 2, VK_FORMAT_UNDEFINED);
        VkResult r = makingRefused();
        makingEnd(before);
        if (r == VK_SUCCESS) return;
        vkDestroyPipeline(vk.device, vk.drawPipeline, NULL);
        vkDestroyPipeline(vk.device, vk.wideDrawPipeline, NULL);
        gpuLog("vulkan: an interlock draw pipeline failed (VkResult %d): interlock off (the ordered fallback or "
               "exact split batches)", (int)r);
        vk.interlock = 0;
    }
    Making before = makingBegin(VK_FAIL_DRAW, 1);
    vk.drawPipeline = createPipeline(drawVertSpv, sizeof(drawVertSpv), drawFragSpv, sizeof(drawFragSpv), 1,
                                     VK_FORMAT_UNDEFINED);
    vk.wideDrawPipeline = createPipeline(drawWideVertSpv, sizeof(drawWideVertSpv), drawWideFragSpv,
                                         sizeof(drawWideFragSpv), 2, VK_FORMAT_UNDEFINED);
    VkResult r = makingRefused();
    makingEnd(before);
    if (r != VK_SUCCESS) setupFatal("the native draw pipeline", r);
}

/* The hi-res copy's own pipelines (its draws, smooth motion's replay and captures, its passes over the copy). */
static VkPipeline* const hiPipelines[] = {&vk.hiDrawPipeline, &vk.hiWidePipeline, &vk.interpolationWidePipeline,
                                          &vk.hiUnorderedPipeline, &vk.hiDrawNative, &vk.hiWideNative,
                                          &vk.hiCoarsePipeline, &vk.hiCoarseUnorderedPipeline,
                                          &vk.hiWideCoarsePipeline, &vk.hiWideCoarseUnorderedPipeline, &vk.capturePipeline,
                                          &vk.hiUtilPipeline};

typedef struct {
    int kind;
    int unoptimised;
} HiPipeTask;

typedef struct {
    HiPipeTask tasks[10];
    int count;
    SDL_AtomicInt next;
    VkResult results[6];
} HiPipePool;

typedef struct {
    HiPipePool* pool;
    int slot;
} HiPipeWorkerArg;

static void makeHiOne(int kind, int unoptimised) {
    const uint32_t* plain = unoptimised ? hiresFragO0Spv : hiresFragSpv;
    size_t plainSize = unoptimised ? sizeof(hiresFragO0Spv) : sizeof(hiresFragSpv);
    const uint32_t* wide = unoptimised ? hiresWideFragO0Spv : hiresWideFragSpv;
    size_t wideSize = unoptimised ? sizeof(hiresWideFragO0Spv) : sizeof(hiresWideFragSpv);
    const uint32_t* coarse = unoptimised ? hiresCoarseFragO0Spv : hiresCoarseFragSpv;
    size_t coarseSize = unoptimised ? sizeof(hiresCoarseFragO0Spv) : sizeof(hiresCoarseFragSpv);
    const uint32_t* wideCoarse = unoptimised ? hiresWideCoarseFragO0Spv : hiresWideCoarseFragSpv;
    size_t wideCoarseSize = unoptimised ? sizeof(hiresWideCoarseFragO0Spv) : sizeof(hiresWideCoarseFragSpv);
    switch (kind) {
    case 0:
        vk.hiDrawPipeline = createHiPipeline(hiresVertSpv, sizeof(hiresVertSpv),
                                             vk.interlock ? hiresInterlockFragSpv : plain,
                                             vk.interlock ? sizeof(hiresInterlockFragSpv) : plainSize, 1);
        break;
    case 1:
        vk.hiWidePipeline = createHiPipeline(hiresWideVertSpv, sizeof(hiresWideVertSpv),
                                             vk.interlock ? hiresWideInterlockFragSpv : wide,
                                             vk.interlock ? sizeof(hiresWideInterlockFragSpv) : wideSize, 2);
        break;
    case 2:
        /* Replay submits individual triangles or proved disjoint batches. Their
         * destinations cannot race, so per-pixel fragment locks add no ordering. */
        vk.interpolationWidePipeline = createHiPipeline(hiresWideVertSpv, sizeof(hiresWideVertSpv), wide, wideSize, 2);
        break;
    case 3:
        vk.hiUnorderedPipeline = createHiPipeline(hiresVertSpv, sizeof(hiresVertSpv), plain, plainSize, 1);
        break;
    case 4:
        vk.hiCoarsePipeline = createHiPipeline(hiresCoarseVertSpv, sizeof(hiresCoarseVertSpv),
                                               vk.interlock ? hiresCoarseInterlockFragSpv : coarse,
                                               vk.interlock ? sizeof(hiresCoarseInterlockFragSpv) : coarseSize, 1);
        break;
    case 5:
        vk.hiCoarseUnorderedPipeline = createHiPipeline(hiresCoarseVertSpv, sizeof(hiresCoarseVertSpv), coarse, coarseSize, 1);
        break;
    case 6:
        vk.hiWideCoarsePipeline = createHiPipeline(hiresWideCoarseVertSpv, sizeof(hiresWideCoarseVertSpv),
                                                   vk.interlock ? hiresWideCoarseInterlockFragSpv : wideCoarse,
                                                   vk.interlock ? sizeof(hiresWideCoarseInterlockFragSpv) : wideCoarseSize, 2);
        break;
    case 7:
        vk.hiWideCoarseUnorderedPipeline = createHiPipeline(hiresWideCoarseVertSpv, sizeof(hiresWideCoarseVertSpv), wideCoarse, wideCoarseSize, 2);
        break;
    case 8:
        if (!vk.storageLimit4)
            vk.capturePipeline = createHiPipeline(presentVertSpv, sizeof(presentVertSpv), captureFragSpv, sizeof(captureFragSpv), 0);
        vk.hiUtilPipeline = createHiPipeline(presentVertSpv, sizeof(presentVertSpv), hiresUtilFragSpv, sizeof(hiresUtilFragSpv), 0);
        break;
    }
}

static int SDLCALL hiPipeWorker(void* arg) {
    HiPipeWorkerArg* a = arg;
    HiPipePool* pool = a->pool;
    Making before = makingBegin(VK_FAIL_HIRES, 1);
    for (;;) {
        if (closingDevice()) break;
        int idx = SDL_AddAtomicInt(&pool->next, 1);
        if (idx >= pool->count) break;
        makeHiOne(pool->tasks[idx].kind, pool->tasks[idx].unoptimised);
    }
    pool->results[a->slot] = makingRefused();
    makingEnd(before);
    return 0;
}

static VkResult runHiPipePool(HiPipePool* pool, int parallel) {
    int cores = SDL_GetNumLogicalCPUCores();
    int want = (parallel && vkParallelPipelines() && pool->count > 1) ? pool->count - 1 : 0;
    if (want > 5) want = 5;
    if (want > cores - 1) want = cores - 1;
    SDL_Thread* threads[5] = {NULL};
    HiPipeWorkerArg args[6];
    for (int i = 0; i < 6; ++i) {
        pool->results[i] = VK_SUCCESS;
        args[i] = (HiPipeWorkerArg){pool, i};
    }
    int spawned = 0;
    for (int i = 0; i < want; ++i) {
        threads[i] = hostThreadCreate(hiPipeWorker, "xg-hi-pipe", &args[i + 1]);
        if (threads[i]) spawned++;
    }
    hiPipeWorker(&args[0]);
    for (int i = 0; i < want; ++i)
        if (threads[i]) SDL_WaitThread(threads[i], NULL);
    VkResult r = VK_SUCCESS;
    for (int i = 0; i <= want; ++i) {
        if (pool->results[i] != VK_SUCCESS) { r = pool->results[i]; break; }
    }
    (void)spawned;
    return r;
}

static int hiWantCoarseStartup(void) {
    return hiresCoarseLarge() || hiresSceneScale() > 0 || vk.failTest != 0;
}

static void destroyHiCoarsePipelines(void) {
    VkPipeline* const coarse[4] = {&vk.hiCoarsePipeline, &vk.hiCoarseUnorderedPipeline,
                                   &vk.hiWideCoarsePipeline, &vk.hiWideCoarseUnorderedPipeline};
    for (int i = 0; i < 4; ++i) {
        if (*coarse[i] != VK_NULL_HANDLE) { hiPipelineForget(*coarse[i]); vkDestroyPipeline(vk.device, *coarse[i], NULL); }
        *coarse[i] = VK_NULL_HANDLE;
    }
}

int hiCoarseEnsure(void) {
    if (vk.hiCoarsePipeline && vk.hiCoarseUnorderedPipeline &&
        vk.hiWideCoarsePipeline && vk.hiWideCoarseUnorderedPipeline) return 1;
    if (vk.hiCoarseFailed || vk.hiUnavailable || closingDevice()) return 0;
    int unoptimised = vk.hiUnoptimised;
    HiPipePool pool = {0};
    for (int k = 4; k <= 7; ++k) pool.tasks[pool.count++] = (HiPipeTask){k, unoptimised};
    VkResult r = runHiPipePool(&pool, 1);
    if (r != VK_SUCCESS && !unoptimised && !closingDevice()) {
        destroyHiCoarsePipelines();
        HiPipePool retry = {0};
        for (int k = 4; k <= 7; ++k) retry.tasks[retry.count++] = (HiPipeTask){k, 1};
        r = runHiPipePool(&retry, 0);
    }
    if (r == VK_SUCCESS && !closingDevice() && vk.hiCoarsePipeline && vk.hiCoarseUnorderedPipeline &&
        vk.hiWideCoarsePipeline && vk.hiWideCoarseUnorderedPipeline) return 1;
    destroyHiCoarsePipelines();
    vk.hiCoarseFailed = 1;
    return 0;
}

/* The group made, the four plain fragment shaders as spirv-opt left them or, unoptimised, as glslc wrote them
 * (gpu.cmake: the same source); the first refusal of any. */
static VkResult makeHiPipelines(int unoptimised, int parallel) {
    uint64_t start = SDL_GetTicksNS();
    HiPipePool pool = {0};
    int wantCoarse = hiWantCoarseStartup();
    for (int k = 0; k <= 3; ++k) pool.tasks[pool.count++] = (HiPipeTask){k, unoptimised};
    if (wantCoarse) {
        for (int k = 4; k <= 7; ++k) pool.tasks[pool.count++] = (HiPipeTask){k, unoptimised};
    }
    pool.tasks[pool.count++] = (HiPipeTask){8, unoptimised};
    VkResult r = runHiPipePool(&pool, parallel);
    if (r == VK_SUCCESS && !vk.interlock && !closingDevice()) {
        const uint32_t* plain = unoptimised ? hiresFragO0Spv : hiresFragSpv;
        size_t plainSize = unoptimised ? sizeof(hiresFragO0Spv) : sizeof(hiresFragSpv);
        const uint32_t* wide = unoptimised ? hiresWideFragO0Spv : hiresWideFragSpv;
        size_t wideSize = unoptimised ? sizeof(hiresWideFragO0Spv) : sizeof(hiresWideFragSpv);
        Making optBefore = makingBegin(VK_FAIL_HIRES, 1);
        vk.hiDrawNative = createHiPipelineNative(hiresVertSpv, sizeof(hiresVertSpv), plain, plainSize, 3, 0);
        if (!closingDevice())
            vk.hiWideNative = createHiPipelineNative(hiresWideVertSpv, sizeof(hiresWideVertSpv), wide, wideSize, 4, 0);
        makingEnd(optBefore);
    }
    if (parallel)
        gpuLog("vulkan: hi-res pipeline groups in %.0f ms (%s)", (double)(SDL_GetTicksNS() - start) / 1e6,
               vkParallelPipelines() ? "parallel" : "serial");
    return r;
}

static void destroyHiPipelines(void) {
    for (size_t i = 0; i < sizeof hiPipelines / sizeof *hiPipelines; i++) {
        if (*hiPipelines[i] != VK_NULL_HANDLE) { hiPipelineForget(*hiPipelines[i]); vkDestroyPipeline(vk.device, *hiPipelines[i], NULL); }
        *hiPipelines[i] = VK_NULL_HANDLE;
    }
}

/* The hi-res copy's pipelines made. Refused, or left out at the safest start: no copy at any scale, the exact
 * native picture (hiScaleAllowed), and neither smooth motion nor the scene effects, which draw into it. */
static void createHiPipelines(int parallel) {
    if (vk.safeLevel >= 2) {
        vk.hiUnavailable = 1;
        return;
    }
    /* A driver may refuse the optimised plain shaders and take the same source unoptimised: the Galaxy S20's
     * Adreno 650 (its 2021 compiler) failed them with 'PSEUDOIMUL32 must not be seen here' and linked the -O0 ones
     * (xg-10frl). XG_VK_HIRES_O0=1 takes the unoptimised ones from the start (their test on any GPU). */
    int unoptimised = envFlag("XG_VK_HIRES_O0");
    VkResult r = makeHiPipelines(unoptimised, parallel);
    if (r != VK_SUCCESS && !unoptimised && !closingDevice()) {
        destroyHiPipelines();
        gpuLog("vulkan: a hi-res pipeline failed (VkResult %d): again with the plain shaders unoptimised", (int)r);
        unoptimised = 1;
        r = makeHiPipelines(1, 0);
    }
    if (closingDevice()) {
        vk.hiUnavailable = 1; /* shutdown destroys any pipelines already made */
        return;
    }
    if (r == VK_SUCCESS) {
        vk.hiUnoptimised = unoptimised;
        if (unoptimised) gpuLog("vulkan: hi-res with the plain shaders unoptimised");
        return;
    }
    destroyHiPipelines();
    gpuLog("vulkan: a hi-res pipeline failed (VkResult %d): hi-res off (the native resolution), and smooth motion "
           "and the scene effects with it", (int)r);
    vk.hiUnavailable = 1;
}

/* The tile shaders read a small precomputed prompt table at the end of
 * their spans binding. The frame allocator still owns exactly SPAN_BYTES. */
static VkDeviceSize spanBufferBytes(void) {
    return SPAN_BYTES + (tileAny() ? PROMPT_WORDS * sizeof(uint32_t) : 0);
}

/* On the UHD 770 even an 8 MiB host allocation can spend seconds in Xe
 * under load (xg-jwndy). Bind the same buffers at disjoint offsets in one
 * coherent mapping. Publish nothing until all binds and the map succeed. */
static int createFrameBlock(void) {
    if (!vkGetBufferMemoryRequirements2) return 0;
    const struct { VkDeviceSize bytes; VkBufferUsageFlags usage; } spec[] = {
        {VERTEX_BYTES, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT},
        {STAGING_BYTES, VK_BUFFER_USAGE_TRANSFER_SRC_BIT},
        {spanBufferBytes(), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT},
        {readbackBytes(), VK_BUFFER_USAGE_TRANSFER_DST_BIT}
    };
    enum { COUNT = FRAMES * (SDL_arraysize(spec) - 1) + 1 };
    HostBuffer* target[COUNT];
    VkBuffer buffers[COUNT];
    VkDeviceSize offsets[COUNT];
    VkDeviceMemory memory = VK_NULL_HANDLE;
    BlockLayout layout = {.types = UINT32_MAX};
    int made = 0;
    for (int i = 0; i < FRAMES; i++) {
        FrameCtx* f = &vk.frames[i];
        HostBuffer* group[] = {&f->vertices, &f->staging, &f->spans, i == 0 ? &vk.readback : NULL};
        _Static_assert(SDL_arraysize(group) == SDL_arraysize(spec), "one buffer per frame binding");
        for (size_t j = 0; j < SDL_arraysize(group); j++) {
            if (!group[j]) continue;
            VkBufferCreateInfo bi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = spec[j].bytes,
                                     .usage = spec[j].usage, .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
            int k = made;
            if (vkCreateBuffer(vk.device, &bi, NULL, &buffers[k]) != VK_SUCCESS) goto fail;
            made++;
            target[k] = group[j];
            VkBufferMemoryRequirementsInfo2 info = {.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_REQUIREMENTS_INFO_2,
                                                    .buffer = buffers[k]};
            VkMemoryDedicatedRequirements dedicated = {.sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_REQUIREMENTS};
            VkMemoryRequirements2 out = {.sType = VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2, .pNext = &dedicated};
            vkGetBufferMemoryRequirements2(vk.device, &info, &out);
            if (dedicated.requiresDedicatedAllocation || !blockRange(&layout, out.memoryRequirements, &offsets[k]))
                goto fail;
        }
    }
    VkMemoryPropertyFlags flags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                                  VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
    uint32_t type = 0;
    while (type < vk.memProps.memoryTypeCount &&
           (!(layout.types & (1u << type)) || (vk.memProps.memoryTypes[type].propertyFlags & flags) != flags)) type++;
    if (type == vk.memProps.memoryTypeCount) goto fail;
    VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = layout.size,
                               .memoryTypeIndex = type};
    if (vkAllocateMemory(vk.device, &ai, NULL, &memory) != VK_SUCCESS) {
        memory = VK_NULL_HANDLE;
        goto fail;
    }
    for (int i = 0; i < made; i++)
        if (vkBindBufferMemory(vk.device, buffers[i], memory, offsets[i]) != VK_SUCCESS) goto fail;
    void* map;
    if ((vk.failTest & VK_FAIL_FRAME_BLOCK) ||
        vkMapMemory(vk.device, memory, 0, VK_WHOLE_SIZE, 0, &map) != VK_SUCCESS) goto fail;
    vk.frameBlock = memory;
    for (int i = 0; i < made; i++)
        *target[i] = (HostBuffer){.buffer = buffers[i], .map = (uint8_t*)map + offsets[i]};
    return 1;
fail:
    for (int i = 0; i < made; i++) vkDestroyBuffer(vk.device, buffers[i], NULL);
    if (memory) vkFreeMemory(vk.device, memory, NULL);
    return 0;
}

static void createFrames(int share) {
    uint64_t started = SDL_GetTicksNS();
    /* Four Gears can exhaust an 8 MiB vertex buffer before one picture is
     * complete. Keep their tile passes together when the heap has room. All
     * contexts have the same limit, including after a mid-frame handoff. */
    frameVertexBytes = VERTEX_BYTES;
    if (share) {
        if (!createFrameBlock()) gpuLog("vulkan: frame buffers need separate allocations");
    } else if (tileAny()) {
        const size_t large = 3 * VERTEX_BYTES;
        int i = 0;
        for (; i < FRAMES; ++i) {
            if (!tryHostBufferMemory(&vk.frames[i].vertices, large,
                                     VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, 0, 0)) break;
        }
        if (i == FRAMES) frameVertexBytes = large;
        else while (i > 0) destroyHostBuffer(&vk.frames[--i].vertices);
    }
    VkCommandPoolCreateInfo pi = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pi.queueFamilyIndex = vk.queueFamily;
    VK_CHECK(vkCreateCommandPool(vk.device, &pi, NULL, &vk.commandPool));
    VkCommandBufferAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ai.commandPool = vk.commandPool;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;
    for (int i = 0; i < FRAMES; i++) {
        FrameCtx* f = &vk.frames[i];
        VK_CHECK(vkAllocateCommandBuffers(vk.device, &ai, &f->cmd));
        VkFenceCreateInfo fi = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        VK_CHECK(vkCreateFence(vk.device, &fi, NULL, &f->fence));
        VkSemaphoreCreateInfo si = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VK_CHECK(vkCreateSemaphore(vk.device, &si, NULL, &f->acquired));
        if (!f->vertices.buffer) {
            /* On Polaris the ordered path reads back native vertices for
             * bounds and opacity. Prefer coherent cached memory for those
             * reads, falling back to the usual host-visible type. */
            createHostBuffer(&f->vertices, frameVertexBytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, vk.env.polaris);
        }
        if (!vk.frameBlock) {
            createHostBuffer(&f->staging, STAGING_BYTES, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, 0);
            createHostBuffer(&f->spans, spanBufferBytes(), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, 0);
        }
        if (tileAny()) promptBuildTable((uint32_t*)(f->spans.map + SPAN_BYTES));
        createSet(f);
        VkDescriptorSetAllocateInfo mai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        mai.descriptorPool = vk.moviePool;
        mai.descriptorSetCount = 1;
        mai.pSetLayouts = &vk.movieSetLayout;
        VK_CHECK(vkAllocateDescriptorSets(vk.device, &mai, &f->movieSet));
        writeMovieSet(f);
        mai.descriptorPool = vk.interpolationPool;
        VkDescriptorSetLayout setLayouts[INTERP_SETS];
        for (int k = 0; k < INTERP_SETS; k++) setLayouts[k] = vk.setLayout;
        mai.descriptorSetCount = INTERP_SETS;
        mai.pSetLayouts = setLayouts;
        VK_CHECK(vkAllocateDescriptorSets(vk.device, &mai, f->interpolationSet));
        VkDescriptorSetLayout picLayouts[INTERP_FRAMES + 1];
        for (int k = 0; k <= INTERP_FRAMES; k++) picLayouts[k] = vk.movieSetLayout;
        mai.descriptorSetCount = INTERP_FRAMES + 1;
        mai.pSetLayouts = picLayouts;
        VK_CHECK(vkAllocateDescriptorSets(vk.device, &mai, f->interpolationPicture));
        if (gt.on) {
            VkQueryPoolCreateInfo qi = {.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
            qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
            qi.queryCount = GT_QUERIES;
            VK_CHECK(vkCreateQueryPool(vk.device, &qi, NULL, &f->queries));
        }
    }
    if (!vk.safeLevel && !tileAny() && envFlagOr("XG_VK_RETAIN_COMMANDS", vk.mesaUhd770)) {
        /* Optional. The pool owns this buffer along with the frame buffers. */
        if (vkAllocateCommandBuffers(vk.device, &ai, &vk.retained) != VK_SUCCESS)
            vk.retained = VK_NULL_HANDLE;
    }
    if (vk.mesaUhd770 || vk.frameBlock)
        gpuLog("vulkan: frame contexts in %.1f ms (%s)", (double)(SDL_GetTicksNS() - started) / 1e6,
               vk.frameBlock ? "shared memory" : "separate allocations");
    if (!vk.frameBlock) createHostBuffer(&vk.readback, readbackBytes(), VK_BUFFER_USAGE_TRANSFER_DST_BIT, 1);
}

/* The shader chain's one-off work (its LUT uploads): this frame context's
 * commands, then handed over and waited for. */
static VkCommandBuffer chainCommands(void* user) {
    (void)user;
    endBatch();
    return recording();
}

static void chainSubmit(void* user) {
    (void)user;
    FrameCtx* f = frame();
    submitFrame(NULL, NULL);
    waitFrame(f);
}

static void chainWaitIdle(void* user) {
    (void)user;
    /* Keep the caller's recording context alive. Only previously submitted
     * shader resources are being retired here. */
    deviceIdle(DEVICE_IDLE_SUBMITTED);
}

int gvkInit(void* sdlWindow) {
    memset(&vk, 0, sizeof(vk));
    memset(&bg, 0, sizeof bg);
    directRefused = 0;
    directWarmed = 0;
    memset(&failure, 0, sizeof failure);
    vk.window = sdlWindow;
    vk.thread = SDL_GetCurrentThreadID(); /* the game's (deviceLost) */
    vk.env.interpolationLog = settingsBool("interpolation_log", 0); /* as interpolation.c reads it */
    vk.env.hiresStats = envFlag("XG_HIRES_STATS");
    vk.env.stats = envFlag("XG_VK_STATS");
    const char* narrow = envText("XG_HIRES_NARROW");
    memset(&hiTwin, 0, sizeof(hiTwin));
    hiTwin.off = narrow && !strcmp(narrow, "always");
    hiTwin.mark = narrow && !strcmp(narrow, "mark");
    hiTwin.any = narrow && !strcmp(narrow, "skip");
    failTestParse();
    int headless = envFlag("XG_HEADLESS") || sdlWindow == NULL;
    {
        long turn = envInt("XG_VK_ROTATE", LONG_MIN); /* pre-rotation's test: degrees clockwise */
        vk.rotateForced = turn != LONG_MIN ? (int)(turn / 90) & 3 : -1;
        vk.rotate = vk.rotateForced > 0 ? vk.rotateForced : 0;
    }
    pipelineCachePreload(headless);
    if (!loadLoader()) {
        pipelineCachePreloadCancel();
        return 0;
    }
    if (!headless && sdlNoVulkan[0] != '\0') {
        gpuLog("vulkan: no window surface (%s); running headless", sdlNoVulkan);
        headless = 1;
    }
    /* A desktop window needs its surface from the start. A headless instance would leave
     * presentPicture with neither a surface nor a pending retry. */
    int haveInstance = createInstance(!headless);
#ifdef __ANDROID__
    if (!haveInstance && !headless) {
        headless = 1;
        haveInstance = createInstance(0);
    }
#endif
    if (!haveInstance) {
        pipelineCachePreloadCancel();
        return 0;
    }
    if (!headless && !windowSurface(&vk.surface)) {
        vk.surface = VK_NULL_HANDLE;
#ifdef __ANDROID__
        /* The activity's window has no surface while another activity covers it: the folder picker of a first
         * start, opened at once, came up before this point (xg-xkgl7), and a Back on it then left the setup
         * screen black for the whole run. The surface is awaited instead: made when the window has one again,
         * as after a lost one (vk_present.c remakeSurface), on a device chosen and made as for a window
         * (presentsToWindow). */
        vk.surfaceLost = 1;
        gpuLog("vulkan: no window surface yet (%s); made when the window has one", SDL_GetError());
#else
        gpuLog("vulkan: SDL_Vulkan_CreateSurface failed (%s)", SDL_GetError());
        failSay(GPU_FAIL_REFUSED, "", 0, "SDL_Vulkan_CreateSurface");
        instanceDrop();
        pipelineCachePreloadCancel();
        return 0;
#endif
    }
    if (!createDevice(headless)) {
        pipelineCachePreloadCancel();
        safeStartEnd(); /* (no device: no crash either) */
        return 0;
    }
    pipelineCacheOpen(headless); /* every pipeline from here on is made through it */
    if (!headless && pipelineCacheTaken() == 0) preparingShow(1); /* a first start compiles everything (bg) */
    safeStartCrashTest();

    int share = !tileAny() && !vk.safeLevel && envFlagOr("XG_VK_FRAME_BLOCK", vk.mesaUhd770);
    if (!share || !createTargetBlock()) {
        createTargets16();
        createVramImage(&vk.scratch, &vk.scratchMemory,
                        VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
    }
    VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = vk.vram;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = vramFormat();
    vi.subresourceRange = colorRange;
    VK_CHECK(vkCreateImageView(vk.device, &vi, NULL, &vk.vramView));
    vi.image = vk.scratch;
    VK_CHECK(vkCreateImageView(vk.device, &vi, NULL, &vk.scratchView));
    if (vk.targetBlock) {
        vi.image = vk.dummy32;
        vi.format = VK_FORMAT_R32_UINT;
        VK_CHECK(vkCreateImageView(vk.device, &vi, NULL, &vk.dummy32View));
        vi.format = vramFormat();
    }
    if ((!vk.targetBlock && !createImage32(&vk.dummy32, &vk.dummy32Memory, &vk.dummy32View, 1, 1)) ||
        !deviceBuffer(&vk.resDummy, &vk.resDummyMem, 256, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT)) {
        gpuLog("vulkan: no memory for a 1x1 image");
        failSay(GPU_FAIL_REFUSED, "", 0, "vkAllocateMemory");
        safeStartEnd();
        preparingShow(0); /* (the player's message instead) */
        return 0;
    }
    vi.image = vk.wide;
    VK_CHECK(vkCreateImageView(vk.device, &vi, NULL, &vk.wideView));
    createLayouts();
    writeEffectSet();
    int shaders = shaderWordsReady();
    if (shaders != SHADER_WORDS_READY) {
        if (shaders == SHADER_WORDS_NO_MEMORY) {
            failSay(GPU_FAIL_NO_MEMORY, "", 0, "");
        } else {
#if defined(__ANDROID__)
            failSay(GPU_FAIL_DAMAGED, "", 0, "libxgshaders.so");
#elif defined(_WIN32)
            failSay(GPU_FAIL_DAMAGED, "", 0, "xenogears.exe");
#else
            failSay(GPU_FAIL_DAMAGED, "", 0, "xenogears");
#endif
        }
        /* gpuInit will not mark the GPU ready, so its caller will not shut it down. */
        gvkShutdown();
        return 0;
    }
    vk.shaderWords = 1;
    createDrawPipelines(); /* (first: a refused interlock is off for the rest) */
    if (vk.interlock) hiMsaaPrepare(0, 0); /* this backend is already known (its thread, beside the copy's) */
    backgroundStart(headless); /* the copy's pipelines, beside the start or now */
    hiSharedInit();
    createFrames(share);
    /* Compile the scene's pipelines asynchronously when effects are enabled
     * so they overlap with command storage, module setup and boot logos; the
     * first 3D scene waits if compilation has not yet finished. */
    if (sceneWantsCopy()) sceneMakeStartup();
    prepareFirstCanvas();
    prepareCommandStorage();
    /* Fixed large copies only. Overlap the cold allocation with scene
     * setup. A failed thread or allocation leaves the normal path intact. */
    int scale = hiresUpscale();
    if (vk.earlyStash && !vk.safeLevel && scale >= 10 && scale <= hiMaxDimension() / VRAM_W)
        imageJobStart(&stashAhead, "hires stash", HI_STASH_W * scale, HI_STASH_SLOTS * HI_STASH_H * scale);

    /* VRAM starts out zero, like the CPU copy. */
    VkCommandBuffer cmd = recording();
    toGeneral(cmd, vk.dummy32);
    VkImage images[3] = {vk.vram, vk.scratch, vk.wide};
    for (int i = 0; i < 3; i++) {
        imageBarrier(cmd, images[i], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_NONE, 0,
                     VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        VkClearColorValue zero = {{0}};
        vkCmdClearColorImage(cmd, images[i], VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &colorRange);
    }
    vk.needBarrier = 1;
    vk.lastAcquire = vk.lastPresent = PRESENT_NOT_TRIED;
    /* [0, INT_MAX / 32]: watchPresent's stallBase * 16 and the doubling of a
     * stallLimit below it stay within int (a negative value is no guard). */
    vk.stallBase = envIntClamp(envInt("XG_PRESENT_STALL", 120), 0, INT_MAX / 32);
    vk.stallLimit = vk.stallBase;
    const char* test = envTestText("XG_PRESENT_TEST");
    if (test != NULL && strncmp(test, "leak@", 5) == 0) {
        char* end;
        vk.testLeakAt = (uint32_t)strtoul(test + 5, &end, 10);
        vk.testLeakEvery = *end == '/' ? (uint32_t)strtoul(end + 1, NULL, 10) : 0;
    }
    if (vk.surface != VK_NULL_HANDLE) {
        createSwapchain();
    }
    gvkSubmit();
    if (!bg.orderedPending) gvkSetOrderingMode(gpuOrderingMode()); /* (else at a vblank: backgroundTick) */
    overlaysReady();
    ShaderChainDevice chain = {(void*)gvkCompatInstanceProcAddr(), vk.instance, vk.physical, vk.device, NULL,
                               chainCommands, chainSubmit, chainWaitIdle, pipelineCacheUse};
    shaderChainVulkanReady(&chain);
    texturePackSetGpu(1); /* whole pack images to the GPU, kept there (resPlace) */
    return 1;
}

void gvkShutdown(void) {
    __atomic_store_n(&vk.closing, 1, __ATOMIC_RELEASE);
    gpuShutdownMark("pipeline worker join");
    backgroundJoin(); /* a build beside the start finished before anything it made goes */
    hiSharedReady();
    gpuShutdownMark("msaa pipeline join");
    if (msaaBuild.thread) hiMsaaBuildFinish();
    gpuShutdownMark("scene pipeline join");
    sceneBuildCollect(1); /* stop/join startup scene compile before teardown */
    gpuShutdownMark("pre-shader look join");
    hiPreStopWorkers();
    bg.orderedPending = 0;
    preparingShow(0);
    if (bg.changed != NULL) SDL_DestroyCondition(bg.changed);
    if (bg.lock != NULL) SDL_DestroyMutex(bg.lock);
    memset(&bg, 0, sizeof bg);
    /* A start that ends cleanly before its setup was behind did not die in it; one whose device was lost may
     * have, and keeps the marker (vk_safestart.c). */
    if (!__atomic_load_n(&vk.lost, __ATOMIC_ACQUIRE)) safeStartEnd();
    gpuShutdownMark("CPU resolve");
    cpuResolveFlush();
    gpuHostInvalidate();
    if (vk.device == VK_NULL_HANDLE) {
        if (vk.instance != VK_NULL_HANDLE) {
            gpuShutdownMark("instance destruction");
            vkDestroyInstance(vk.instance, NULL);
        }
        memset(&vk, 0, sizeof(vk));
        return;
    }
    gpuShutdownMark("image worker join");
    cancelResize();
    imageJobCancel(&vramAhead);
    imageJobCancel(&stashAhead);
    if (msaaBuild.thread) hiMsaaBuildFinish();
    gpuShutdownMark("presentation cleanup");
    presentShutdown();
    timingClose();
    gpuShutdownMark("waiting for submitted work");
    deviceIdle(DEVICE_IDLE_SUBMITTED); /* the open recording is never submitted: nothing of it runs */
    gpuShutdownMark("presentation copies");
    presentCopyShutdown();
    if(!vk.lost && gvkOrderedOverflow()!=0) {
        gpuLog("vulkan: ordered fallback exceeded its proven operation bound");abort();
    }
    gpuShutdownMark("shader and overlay cleanup");
    shaderChainVulkanShutdown();
    moviePackShutdown();
    if (vk.chainPicturePipeline != VK_NULL_HANDLE) {
        vkDestroyPipeline(vk.device, vk.chainPicturePipeline, NULL);
    }
    overlaysShutdown();
    if (vk.surface != VK_NULL_HANDLE || vk.surfaceLost) {
        gpuLog("vulkan: %u frames presented, %u skipped (no swapchain image free)", vk.framesShown, vk.framesSkipped);
        if (vk.stallRecoveries != 0) {
            gpuLog("vulkan: %u present stalls recovered (swapchain made again)", vk.stallRecoveries);
        }
    }
    gpuShutdownMark("swapchain destruction");
    destroySwapchain();
    gpuShutdownMark("graphics resources");
    if (vk.rescuePool != VK_NULL_HANDLE) {
        vkDestroyFence(vk.device, vk.rescueFence, NULL);
        vkDestroyCommandPool(vk.device, vk.rescuePool, NULL);
        destroyHostBuffer(&vk.rescueBuffer);
    }
    for (int i = 0; i < FRAMES; i++) {
        FrameCtx* f = &vk.frames[i];
        if (f->queries != VK_NULL_HANDLE) {
            gtHarvest(f);
            vkDestroyQueryPool(vk.device, f->queries, NULL);
        }
        if (f->autoQueries != VK_NULL_HANDLE)
            vkDestroyQueryPool(vk.device, f->autoQueries, NULL);
        destroyHostBuffer(&f->vertices);
        for(int j=0;j<16;j++)destroyHostBuffer(&f->interpolationRuns[j]);
        destroyHostBuffer(&f->staging);
        destroyHostBuffer(&f->spans);
        destroyHostBuffer(&f->movieStaging);
        destroyHostBuffer(&f->movieHiStaging);
        destroyHostBuffer(&f->resStage);
        destroyHostBuffer(&f->mipPal);
        destroyHostBuffer(&f->focusRead);
        free(f->resCopies);
        free(f->mipJobs);
        destroyImage(&f->movieImage, &f->movieMemory, &f->movieView);
        vkDestroyFence(vk.device, f->fence, NULL);
        vkDestroySemaphore(vk.device, f->acquired, NULL);
    }
    if(vk.orderedPasses)gpuLog("vulkan: ordered fallback %llu bounded passes",(unsigned long long)vk.orderedPasses);
    if(vk.tilePasses)gpuLog("vulkan: %llu tile image passes",(unsigned long long)vk.tilePasses);
    if (vk.direct.priorityPasses) gpuLog("vulkan: %llu primitive-depth passes", (unsigned long long)vk.direct.priorityPasses);
    if (vk.direct.coarsePasses) gpuLog("vulkan: %llu coarse direct passes", (unsigned long long)vk.direct.coarsePasses);
    if (vk.direct.nativePasses) gpuLog("vulkan: %llu native direct passes", (unsigned long long)vk.direct.nativePasses);
    if(vk.direct.passes)gpuLog("vulkan: %llu direct passes beside the lists",(unsigned long long)vk.direct.passes);
    if (vk.env.stats) gpuLog("hires: %llu wide frames, %llu triangles left out of the 4:3 ones behind them, %llu copies, %llu frames drawn twice in the end, %llu faces made once",
                             (unsigned long long)hiTwin.frames, (unsigned long long)hiTwin.triangles, (unsigned long long)hiTwin.copies,
                             (unsigned long long)hiTwin.ends, (unsigned long long)hiTwin.again);
    if(vk.env.stats)gpuLog("vulkan: %llu native batches, %llu submissions, %llu readbacks",(unsigned long long)vk.statBatches,
           (unsigned long long)vk.statSubmits,(unsigned long long)vk.statReadbacks);
    hiPreShutdown();
    orderedDestroy();
    roaaDestroy();
    gtSummary();
    if (interpolationEnabled()) gpuLog("interpolation: %llu pictures, %llu intermediate geometry pictures",
                                      (unsigned long long)vk.interpolatedPictures, (unsigned long long)vk.intermediatePictures);
    free(vk.interpolationVertices); free(vk.interpolationSpans); free(vk.interpolationSteps);
    interpolationReleaseImages();
    vkDestroyDescriptorPool(vk.device, vk.interpolationPool, NULL);
    memset(&gt, 0, sizeof(gt));
    memset(&autoTime, 0, sizeof(autoTime));
    hiresSummary();
    destroyHostBuffer(&vk.readback);
    if (vk.frameBlock) vkFreeMemory(vk.device, vk.frameBlock, NULL);
    for (int set = 0; set < GVK_LATE_SETS; set++) {
        destroyHostBuffer(&lateSets[set].bufs[0]);
        destroyHostBuffer(&lateSets[set].bufs[1]);
        free(lateSets[set].out16[0]);
        free(lateSets[set].out16[1]);
    }
    memset(lateSets, 0, sizeof(lateSets));
    destroyDumpTarget();
    destroyRotation();
    destroyPicturePrepass();
    if (vk.dumpPipeline != VK_NULL_HANDLE) {
        vkDestroyPipeline(vk.device, vk.dumpPipeline, NULL);
    }
    vkDestroyCommandPool(vk.device, vk.commandPool, NULL);
    vkDestroyPipeline(vk.device, vk.drawPipeline, NULL);
    if (vk.presentPipeline != VK_NULL_HANDLE) {
        vkDestroyPipeline(vk.device, vk.presentPipeline, NULL);
    }
    for (int i = 0; i < 2; i++) {
        if (vk.presentNearest[i]) vkDestroyPipeline(vk.device, vk.presentNearest[i], NULL);
    }
    vkDestroyDescriptorPool(vk.device, vk.descriptorPool, NULL);
    vkDestroyDescriptorPool(vk.device, vk.moviePool, NULL);
    if (vk.resUploads != 0) {
        gpuLog("vulkan: %llu texture pack images kept on the GPU (%.1f MB uploaded)", (unsigned long long)vk.resUploads,
               (double)vk.resUploadBytes / (1024.0 * 1024.0));
    }
    if (vk.resBuf != VK_NULL_HANDLE) {
        vkDestroyBuffer(vk.device, vk.resBuf, NULL);
        vkFreeMemory(vk.device, vk.resMem, NULL);
    }
    if (vk.packMipPipeline != VK_NULL_HANDLE) vkDestroyPipeline(vk.device, vk.packMipPipeline, NULL);
    if (vk.packMipLayout != VK_NULL_HANDLE) vkDestroyPipelineLayout(vk.device, vk.packMipLayout, NULL);
    if (vk.packMipSetLayout != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(vk.device, vk.packMipSetLayout, NULL);
    if (vk.packMipPool != VK_NULL_HANDLE) vkDestroyDescriptorPool(vk.device, vk.packMipPool, NULL);
    vkDestroyBuffer(vk.device, vk.resDummy, NULL);
    vkFreeMemory(vk.device, vk.resDummyMem, NULL);
    freeTransferImage(&vk.movieHiSrc, &vk.movieHiSrcMemory);
    freeTransferImage(&vk.movieHiDst, &vk.movieHiDstMemory);
    vkDestroyPipelineLayout(vk.device,vk.orderedResolveLayout,NULL);
    vkDestroyPipelineLayout(vk.device,vk.orderedResolveDepthLayout,NULL);
    vkDestroyDescriptorSetLayout(vk.device,vk.orderedLayout,NULL);
    if (vk.storageLimit4) {
        vkDestroyPipelineLayout(vk.device, vk.drawPipelineLayout, NULL);
        vkDestroyDescriptorSetLayout(vk.device, vk.drawSetLayout, NULL);
        vkDestroyDescriptorSetLayout(vk.device, vk.emptySetLayout, NULL);
    }
    vkDestroyPipelineLayout(vk.device, vk.pipelineLayout, NULL);
    vkDestroyDescriptorSetLayout(vk.device, vk.setLayout, NULL);
    vkDestroyDescriptorSetLayout(vk.device, vk.movieSetLayout, NULL);
    vkDestroyImageView(vk.device, vk.vramView, NULL);
    vkDestroyImage(vk.device, vk.vram, NULL);
    vkFreeMemory(vk.device, vk.vramMemory, NULL);
    vkDestroyImage(vk.device, vk.scratch, NULL);
    vkFreeMemory(vk.device, vk.scratchMemory, NULL);
    vkDestroyPipeline(vk.device, vk.wideDrawPipeline, NULL);
    vkDestroyPipeline(vk.device, vk.hiDrawPipeline, NULL);
    vkDestroyPipeline(vk.device, vk.hiWidePipeline, NULL);
    vkDestroyPipeline(vk.device, vk.interpolationWidePipeline, NULL);
    vkDestroyPipeline(vk.device, vk.hiUnorderedPipeline, NULL);
    vkDestroyPipeline(vk.device, vk.hiDrawNative, NULL);
    vkDestroyPipeline(vk.device, vk.hiWideNative, NULL);
    vkDestroyPipeline(vk.device, vk.hiCoarsePipeline, NULL);
    vkDestroyPipeline(vk.device, vk.hiCoarseUnorderedPipeline, NULL);
    vkDestroyPipeline(vk.device, vk.hiWideCoarsePipeline, NULL);
    vkDestroyPipeline(vk.device, vk.hiWideCoarseUnorderedPipeline, NULL);
    vkDestroyPipeline(vk.device, vk.hiUtilPipeline, NULL);
    vkDestroyPipeline(vk.device, vk.capturePipeline, NULL);
    sceneBuildCollect(1); /* a build still compiling: done before its pipelines go */
    sceneDestroy();
    vk.scene.state = 0;
    for (int rate = 0; rate < 2; rate++)
        for (int depth = 0; depth < 2; depth++) {
            for (int coarse = 0; coarse < 2; coarse++)
                for (int wide = 0; wide < 2; wide++)
                    vkDestroyPipeline(vk.device, vk.msaa.draw[rate][depth][coarse][wide], NULL);
            for (int wide = 0; wide < 2; wide++)
                vkDestroyPipeline(vk.device, vk.msaa.nativeDraw[rate][depth][wide], NULL);
        }
    vkDestroyDescriptorPool(vk.device, vk.msaa.pool, NULL);
    for (int depth = 0; depth < 2; ++depth) vkDestroyPipeline(vk.device, vk.msaa.resolve[depth], NULL);
    vkDestroyPipelineLayout(vk.device, vk.msaa.resolveLayout, NULL);
    vkDestroyDescriptorSetLayout(vk.device, vk.msaa.storageLayout, NULL);
    vkDestroyBuffer(vk.device, vk.msaa.scratch, NULL);
    vkFreeMemory(vk.device, vk.msaa.memory, NULL);
    memset(&vk.msaa, 0, sizeof(vk.msaa));
    for (int depth = 0; depth < 2; ++depth) {
        vkDestroyPipeline(vk.device, hiShared.pipeline[depth], NULL);
        vkDestroyPipeline(vk.device, hiShared.nativeShared[depth], NULL);
        for (int wide = 0; wide < 2; ++wide) vkDestroyPipeline(vk.device, hiShared.nativeDraw[depth][wide], NULL);
        for (int rate = 0; rate < 2; ++rate) {
            vkDestroyPipeline(vk.device, hiShared.msaa[rate][depth], NULL);
            vkDestroyPipeline(vk.device, hiShared.nativeMsaa[rate][depth], NULL);
        }
    }
    vkDestroyPipelineLayout(vk.device, hiShared.layout, NULL);
    memset(&hiShared, 0, sizeof(hiShared));
    vkDestroyPipelineLayout(vk.device, vk.hiLayout, NULL);
    destroyImage(&vk.widePicture, &vk.widePictureMemory, &vk.widePictureView);
    destroyImage(&vk.hiVram, &vk.hiVramMemory, &vk.hiVramView);
    destroyHiWide();
    destroyImage(&vk.hiWideTail, &vk.hiWideTailMemory, &vk.hiWideTailView);
    vk.hiWideTailW = vk.hiWideTailH = vk.hiWideTailDraw = 0;
    destroyImage(&vk.hiWideCold,&vk.hiWideColdMemory,&vk.hiWideColdView);
    releasePreparedImages();
    hiSpareFree();
    vk.hiWideColdW=vk.hiWideColdH=vk.hiWideColdY=vk.hiWideRecentH=vk.hiWideLastH=vk.hiWideTrimClock=0;
    vk.hiWideColdPxW=vk.hiWideColdPxH=vk.hiWideSpareW=vk.hiWideSpareH=0;
    hiFrameDone(-1); /* canvases retired during growth or trimming */
    vk.hiWideQuiet=vk.hiWideQuietH=vk.hiWideKept=0;
    destroyImage(&vk.hiScratch, &vk.hiScratchMemory, &vk.hiScratchView);
    destroyImage(&vk.hiStash, &vk.hiStashMemory, &vk.hiStashView);
    destroyImage(&vk.hiEffect,&vk.hiEffectMemory,&vk.hiEffectView);
    keepDestroy();
    destroyImage(&vk.dummy32, &vk.dummy32Memory, &vk.dummy32View);
    destroyHostBuffer(&vk.hiReadback);
    vkDestroyImageView(vk.device, vk.scratchView, NULL);
    vkDestroyImageView(vk.device, vk.wideView, NULL);
    vkDestroyImage(vk.device, vk.wide, NULL);
    vkFreeMemory(vk.device, vk.wideMemory, NULL);
    if (vk.targetBlock) vkFreeMemory(vk.device, vk.targetBlock, NULL);
    gpuShutdownMark("pipeline cache");
    pipelineCacheClose(vk.lost); /* (every thread that makes pipelines has ended) */
    gvkCompatEnd();
    gpuShutdownMark("device destruction");
    vkDestroyDevice(vk.device, NULL);
    gpuShutdownMark("surface destruction");
    if (vk.surface != VK_NULL_HANDLE) {
        vkDestroySurfaceKHR(vk.instance, vk.surface, NULL);
    }
    if (vk.messenger != VK_NULL_HANDLE) {
        vkDestroyDebugUtilsMessengerEXT(vk.instance, vk.messenger, NULL);
    }
    gpuShutdownMark("instance destruction");
    vkDestroyInstance(vk.instance, NULL);
    free(cpuResolve);cpuResolve=NULL;
    memset(&vk, 0, sizeof(vk));
    memset(&hiTwin, 0, sizeof(hiTwin));
}

/* ---- save states (system/savestate.h) ---- */

/* The hi-res copies of VRAM and of the wide target made again from their 1x
 * pictures (after a load put those back), as when the copy is first made. */
void gvkHiRefill(void) {
    cpuResolveFlush();
    if (vk.device == VK_NULL_HANDLE || vk.hiN == 0) {
        return;
    }
    endBatch();
    hiTwinForget();
    if (vk.hiWideCold) hiColdSpare(); /* its rows abandoned: kept for the next trim */
    recording();
    vk.needBarrier = 1;
    hiReplicate(0, 0, (VRect){0, 0, VRAM_W - 1, VRAM_H - 1}, 0, 0);
    if (vk.hiWideW > 0) {
        int rows = vk.hiWideTail ? vk.hiWideSplit + vk.hiWideTailH : vk.hiWideH;
        hiReplicate(1, 1, (VRect){0, 0, vk.hiWideW - 1, rows - 1}, 0, 0);
    }
}
