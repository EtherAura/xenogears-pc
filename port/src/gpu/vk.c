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
 */

#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <stdio.h>
#include <stdlib.h>
#include <limits.h>
#include <math.h>
#include <string.h>

#include "gpu_internal.h"
#include "interpolation.h"
#include "pc_wide.h"
#include "moviepack.h"
#include "shaderchain_vk.h"
#include "texture.h"
#include "tvcolor.h"
#include "ordered.h"
#include "ui/ui.h"
#include "system/cputime.h"
#include "system/settings.h"
#include "system/cores.h"
#include "system/speedup.h"

#define OSD_WORDS 2048 /* the note, or the performance overlay's panel (present.c) */

static void presentDrain(void);
static void presentCollect(void);
static void presentShutdown(void);
static void cpuResolveFlush(void);
static void endNativeBatch(void);
static int hiScratchFor(int w, int h);
static int hiWideToSystem(void);
static void hiWideRows(int rows);
static void hiWideGrow(int rows);
#define HI_TRIM_HEAP_PERCENT 70 /* device heap fill (percent of budget) from which the wide canvas is trimmed and captures stay out of device memory */
static int deviceHeapPercent(VkDeviceSize extra);

/* Host presentation never owns the virtual clock or native frame count. */
static struct {
    InterpPacer pacer;
    GpuDisplay display;
    uint32_t vblank, nativeShown;
    uint64_t sequence, nativeSequence, polls, nativePolls, nativeFrames, missed, measuredAt, cost, deferred, revision;
    uint32_t measuredShown;
    double achieved;
    const char* status;
    int loaded, rate, realtime, active, quietFrames, log, dump, prepareRate, adaptive;
} hostPresent;

int presentationRate(void) {
    if (!hostPresent.loaded) {
        hostPresent.loaded = 1;
        settingsDescribe("interpolation_hz", "interpolation_hz: host presentation 60 (default)/120/144/240 Hz; 0 native; requires Speedup, Smooth motion, real time and compatible frames; shader presets use native presentation");
        int hz = settingsInt("interpolation_hz", 60);
        hostPresent.rate = hz == 60 || hz == 120 || hz == 144 || hz == 240 ? hz : 0;
        hostPresent.log = settingsBool("host_present_log", 0);
        hostPresent.dump = settingsBool("dump_host", 0);
    }
    return hostPresent.rate;
}
void gpuHostWrite(void) { hostPresent.revision++; }
void gpuHostInvalidate(void) {
    hostPresent.active = 0;
    hostPresent.quietFrames = 0;
    hostPresent.deferred = 0;
    interpPacerReset(&hostPresent.pacer, 0, 0);
}
void gpuHostReset(void) {
    presentDrain(); gpuHostWrite(); gpuHostInvalidate();
    hostPresent.cost = 0;
    hostPresent.prepareRate = hostPresent.adaptive = 0;
    hostPresent.measuredAt = 0;
    interpolationReset();
}
void gpuHostClock(int realtime) { hostPresent.realtime = realtime != 0; gpuHostReset(); }
uint64_t gpuHostDeadline(void) {
    uint64_t deadline = interpPacerDeadline(&hostPresent.pacer);
    return hostPresent.deferred > deadline ? hostPresent.deferred : deadline;
}
void presentationSetRate(int hz) {
    presentationRate();
    hostPresent.rate = hz == 60 || hz == 120 || hz == 144 || hz == 240 ? hz : 0;
    gpuHostReset();
    settingsSetInt("interpolation_hz", hostPresent.rate); settingsSave();
}

/* The settings menu (port/src/ui), drawn over the present pass (weak: the
 * GPU's test programs are built without it). */
extern void uiVulkanReady(const UiVulkan* dev) __attribute__((weak));
extern void uiRecord(void* cmd, int w, int h, int format, const int* movieRect) __attribute__((weak));
extern void uiVulkanShutdown(void) __attribute__((weak));
/* The extras (port/src/extras/extras.h), drawn the same way after the menu. */
extern void extrasVulkanReady(const UiVulkan* dev) __attribute__((weak));
extern void extrasRecord(void* cmd, int w, int h, int format) __attribute__((weak));
extern int extrasIsOpen(void) __attribute__((weak));
extern int uiIsOpen(void) __attribute__((weak));
extern void extrasVulkanShutdown(void) __attribute__((weak));
/* port/src/system/battlespeed.c: this vblank's picture is withheld (a game
 * frame between two shown ones at 2x/4x battle speed; weak: GPU tests). */
extern int battleSpeedHidden(void) __attribute__((weak));
extern int pcArenaBattleIntroHidden(void) __attribute__((weak));

static const uint32_t drawVertSpv[] =
#include "draw.vert.spv.inc"
    ;
static const uint32_t drawFragSpv[] =
#include "draw.frag.spv.inc"
    ;
static const uint32_t drawInterlockFragSpv[] =
#include "draw_interlock.frag.spv.inc"
    ;
static const uint32_t drawWideVertSpv[] =
#include "draw_wide.vert.spv.inc"
    ;
static const uint32_t drawWideFragSpv[] =
#include "draw_wide.frag.spv.inc"
    ;
static const uint32_t drawWideInterlockFragSpv[] =
#include "draw_wide_interlock.frag.spv.inc"
    ;
static const uint32_t presentVertSpv[] =
#include "present.vert.spv.inc"
    ;
static const uint32_t hiresVertSpv[] =
#include "hires.vert.spv.inc"
    ;
static const uint32_t hiresWideVertSpv[] =
#include "hires_wide.vert.spv.inc"
    ;
static const uint32_t hiresFragSpv[] =
#include "hires.frag.spv.inc"
    ;
static const uint32_t hiresInterlockFragSpv[] =
#include "hires_interlock.frag.spv.inc"
    ;
static const uint32_t hiresWideFragSpv[] =
#include "hires_wide.frag.spv.inc"
    ;
static const uint32_t hiresWideInterlockFragSpv[] =
#include "hires_wide_interlock.frag.spv.inc"
    ;
static const uint32_t hiresCoarseVertSpv[] =
#include "hires_coarse.vert.spv.inc"
    ;
static const uint32_t hiresWideCoarseVertSpv[] =
#include "hires_wide_coarse.vert.spv.inc"
    ;
static const uint32_t hiresCoarseFragSpv[] =
#include "hires_coarse.frag.spv.inc"
    ;
static const uint32_t hiresCoarseInterlockFragSpv[] =
#include "hires_coarse_interlock.frag.spv.inc"
    ;
static const uint32_t hiresWideCoarseFragSpv[] =
#include "hires_wide_coarse.frag.spv.inc"
    ;
static const uint32_t hiresWideCoarseInterlockFragSpv[] =
#include "hires_wide_coarse_interlock.frag.spv.inc"
    ;
static const uint32_t captureFragSpv[] =
#include "capture.frag.spv.inc"
    ;
static const uint32_t hiresUtilFragSpv[] =
#include "hires_util.frag.spv.inc"
    ;
static const uint32_t presentFragSpv[] =
#include "present.frag.spv.inc"
    ;
static const uint32_t presentPictureFragSpv[] =
#include "present_picture.frag.spv.inc"
    ;
static const uint32_t presentNearestFragSpv[] =
#include "present_nearest.frag.spv.inc"
    ;
static const uint32_t rotateFragSpv[] =
#include "rotate.frag.spv.inc"
    ;

static const uint32_t draw_ordered_vertSpv[] =
#include "draw_ordered.vert.spv.inc"
    ;
static const uint32_t draw_ordered_fragSpv[] =
#include "draw_ordered.frag.spv.inc"
    ;
static const uint32_t draw_tile_fragSpv[] =
#include "draw_tile.frag.spv.inc"
    ;
static const uint32_t draw_wide_tile_fragSpv[] =
#include "draw_wide_tile.frag.spv.inc"
    ;
static const uint32_t hires_tile_fragSpv[] =
#include "hires_tile.frag.spv.inc"
    ;
static const uint32_t hires_wide_tile_fragSpv[] =
#include "hires_wide_tile.frag.spv.inc"
    ;
static const uint32_t hires_tile_depth_fragSpv[] =
#include "hires_tile_depth.frag.spv.inc"
    ;
static const uint32_t hires_wide_tile_depth_fragSpv[] =
#include "hires_wide_tile_depth.frag.spv.inc"
    ;
static const uint32_t draw_wide_ordered_vertSpv[] =
#include "draw_wide_ordered.vert.spv.inc"
    ;
static const uint32_t draw_wide_ordered_fragSpv[] =
#include "draw_wide_ordered.frag.spv.inc"
    ;
static const uint32_t hires_ordered_vertSpv[] =
#include "hires_ordered.vert.spv.inc"
    ;
static const uint32_t hires_ordered_fragSpv[] =
#include "hires_ordered.frag.spv.inc"
    ;
static const uint32_t hires_wide_ordered_vertSpv[] =
#include "hires_wide_ordered.vert.spv.inc"
    ;
static const uint32_t hires_wide_ordered_fragSpv[] =
#include "hires_wide_ordered.frag.spv.inc"
    ;
static const uint32_t hiresCoarseOrderedVertSpv[] =
#include "hires_coarse_ordered.vert.spv.inc"
    ;
static const uint32_t hiresWideCoarseOrderedVertSpv[] =
#include "hires_wide_coarse_ordered.vert.spv.inc"
    ;
static const uint32_t hiresCoarseOrderedFragSpv[] =
#include "hires_coarse_ordered.frag.spv.inc"
    ;
static const uint32_t hiresWideCoarseOrderedFragSpv[] =
#include "hires_wide_coarse_ordered.frag.spv.inc"
    ;
static const uint32_t hiresCoarseOrderedDepthVertSpv[] =
#include "hires_coarse_ordered_depth.vert.spv.inc"
    ;
static const uint32_t hiresWideCoarseOrderedDepthVertSpv[] =
#include "hires_wide_coarse_ordered_depth.vert.spv.inc"
    ;
static const uint32_t hiresCoarseOrderedDepthFragSpv[] =
#include "hires_coarse_ordered_depth.frag.spv.inc"
    ;
static const uint32_t hiresWideCoarseOrderedDepthFragSpv[] =
#include "hires_wide_coarse_ordered_depth.frag.spv.inc"
    ;
static const uint32_t ordered_compSpv[] =
#include "ordered.comp.spv.inc"
    ;
/* A registered scene's batches in GPU ordering mode (orderedDepthMake). */
static const uint32_t hiresOrderedDepthVertSpv[] =
#include "hires_ordered_depth.vert.spv.inc"
    ;
static const uint32_t hiresOrderedDepthFragSpv[] =
#include "hires_ordered_depth.frag.spv.inc"
    ;
static const uint32_t hiresWideOrderedDepthVertSpv[] =
#include "hires_wide_ordered_depth.vert.spv.inc"
    ;
static const uint32_t hiresWideOrderedDepthFragSpv[] =
#include "hires_wide_ordered_depth.frag.spv.inc"
    ;
static const uint32_t orderedDepthCompSpv[] =
#include "ordered_depth.comp.spv.inc"
    ;
static const uint32_t hiresOrderedMsaaSpv[] =
#include "hires_ordered_msaa.frag.spv.inc"
    ;
static const uint32_t hiresWideOrderedMsaaSpv[] =
#include "hires_wide_ordered_msaa.frag.spv.inc"
    ;
static const uint32_t hiresCoarseOrderedMsaaSpv[] =
#include "hires_coarse_ordered_msaa.frag.spv.inc"
    ;
static const uint32_t hiresWideCoarseOrderedMsaaSpv[] =
#include "hires_wide_coarse_ordered_msaa.frag.spv.inc"
    ;
static const uint32_t hiresOrderedDepthMsaaSpv[] =
#include "hires_ordered_depth_msaa.frag.spv.inc"
    ;
static const uint32_t hiresWideOrderedDepthMsaaSpv[] =
#include "hires_wide_ordered_depth_msaa.frag.spv.inc"
    ;
static const uint32_t hiresCoarseOrderedDepthMsaaSpv[] =
#include "hires_coarse_ordered_depth_msaa.frag.spv.inc"
    ;
static const uint32_t hiresWideCoarseOrderedDepthMsaaSpv[] =
#include "hires_wide_coarse_ordered_depth_msaa.frag.spv.inc"
    ;
static const uint32_t orderedMsaaSpv[] =
#include "ordered_msaa.comp.spv.inc"
    ;
static const uint32_t orderedDepthMsaaSpv[] =
#include "ordered_depth_msaa.comp.spv.inc"
    ;
/* The scene's depth image and the depth of field (scene.c): made on first use. */
static const uint32_t hiresDepthVertSpv[] =
#include "hires_depth.vert.spv.inc"
    ;
static const uint32_t hiresWideDepthVertSpv[] =
#include "hires_wide_depth.vert.spv.inc"
    ;
static const uint32_t hiresCoarseDepthVertSpv[] =
#include "hires_coarse_depth.vert.spv.inc"
    ;
static const uint32_t hiresWideCoarseDepthVertSpv[] =
#include "hires_wide_coarse_depth.vert.spv.inc"
    ;
static const uint32_t hiresDepthFragSpv[] =
#include "hires_depth.frag.spv.inc"
    ;
static const uint32_t hiresDepthInterlockFragSpv[] =
#include "hires_depth_interlock.frag.spv.inc"
    ;
static const uint32_t hiresWideDepthFragSpv[] =
#include "hires_wide_depth.frag.spv.inc"
    ;
static const uint32_t hiresWideDepthInterlockFragSpv[] =
#include "hires_wide_depth_interlock.frag.spv.inc"
    ;
static const uint32_t hiresCoarseDepthFragSpv[] =
#include "hires_coarse_depth.frag.spv.inc"
    ;
static const uint32_t hiresCoarseDepthInterlockFragSpv[] =
#include "hires_coarse_depth_interlock.frag.spv.inc"
    ;
static const uint32_t hiresWideCoarseDepthFragSpv[] =
#include "hires_wide_coarse_depth.frag.spv.inc"
    ;
static const uint32_t hiresWideCoarseDepthInterlockFragSpv[] =
#include "hires_wide_coarse_depth_interlock.frag.spv.inc"
    ;
static const uint32_t hiresMsaaFragSpv[] =
#include "hires_msaa.frag.spv.inc"
    ;
static const uint32_t hiresWideMsaaFragSpv[] =
#include "hires_wide_msaa.frag.spv.inc"
    ;
static const uint32_t hiresCoarseMsaaFragSpv[] =
#include "hires_coarse_msaa.frag.spv.inc"
    ;
static const uint32_t hiresWideCoarseMsaaFragSpv[] =
#include "hires_wide_coarse_msaa.frag.spv.inc"
    ;
static const uint32_t hiresDepthMsaaFragSpv[] =
#include "hires_depth_msaa.frag.spv.inc"
    ;
static const uint32_t hiresWideDepthMsaaFragSpv[] =
#include "hires_wide_depth_msaa.frag.spv.inc"
    ;
static const uint32_t hiresCoarseDepthMsaaFragSpv[] =
#include "hires_coarse_depth_msaa.frag.spv.inc"
    ;
static const uint32_t hiresWideCoarseDepthMsaaFragSpv[] =
#include "hires_wide_coarse_depth_msaa.frag.spv.inc"
    ;
static const uint32_t dofCompSpv[] =
#include "dof.comp.spv.inc"
    ;
static const uint32_t lightCompSpv[] =
#include "light.comp.spv.inc"
    ;

/* ---- function pointers ---------------------------------------------------- */

#define VK_GLOBAL_FUNCS(X)                  \
    X(vkCreateInstance)                     \
    X(vkEnumerateInstanceExtensionProperties) \
    X(vkEnumerateInstanceLayerProperties)   \
    X(vkEnumerateInstanceVersion)

#define VK_INSTANCE_FUNCS(X)                    \
    X(vkDestroyInstance)                        \
    X(vkEnumeratePhysicalDevices)               \
    X(vkGetPhysicalDeviceProperties)            \
    X(vkGetPhysicalDeviceProperties2)           \
    X(vkGetPhysicalDeviceFeatures2)             \
    X(vkGetPhysicalDeviceQueueFamilyProperties) \
    X(vkGetPhysicalDeviceMemoryProperties)      \
    X(vkGetPhysicalDeviceMemoryProperties2)     \
    X(vkGetPhysicalDeviceFormatProperties)      \
    X(vkEnumerateDeviceExtensionProperties)     \
    X(vkCreateDevice)                           \
    X(vkGetDeviceProcAddr)                      \
    X(vkDestroySurfaceKHR)                      \
    X(vkGetPhysicalDeviceSurfaceSupportKHR)     \
    X(vkGetPhysicalDeviceSurfaceCapabilitiesKHR) \
    X(vkGetPhysicalDeviceSurfaceFormatsKHR)     \
    X(vkGetPhysicalDeviceSurfacePresentModesKHR) \
    X(vkCreateDebugUtilsMessengerEXT)           \
    X(vkDestroyDebugUtilsMessengerEXT)

#define VK_DEVICE_FUNCS(X)              \
    X(vkDestroyDevice)                  \
    X(vkGetDeviceQueue)                 \
    X(vkDeviceWaitIdle)                 \
    X(vkCreateImage)                    \
    X(vkDestroyImage)                   \
    X(vkGetImageMemoryRequirements)     \
    X(vkAllocateMemory)                 \
    X(vkFreeMemory)                     \
    X(vkBindImageMemory)                \
    X(vkCreateBuffer)                   \
    X(vkDestroyBuffer)                  \
    X(vkGetBufferMemoryRequirements)    \
    X(vkBindBufferMemory)               \
    X(vkMapMemory)                      \
    X(vkCreateImageView)                \
    X(vkDestroyImageView)               \
    X(vkCreateShaderModule)             \
    X(vkDestroyShaderModule)            \
    X(vkCreateDescriptorSetLayout)      \
    X(vkDestroyDescriptorSetLayout)     \
    X(vkCreatePipelineLayout)           \
    X(vkDestroyPipelineLayout)          \
    X(vkCreateComputePipelines)         \
    X(vkCmdDispatch)                   \
    X(vkCmdFillBuffer)                 \
    X(vkCmdUpdateBuffer)               \
    X(vkCreateGraphicsPipelines)        \
    X(vkDestroyPipeline)                \
    X(vkCreateDescriptorPool)           \
    X(vkCreateSampler)                  \
    X(vkDestroySampler)                 \
    X(vkDestroyDescriptorPool)          \
    X(vkAllocateDescriptorSets)         \
    X(vkUpdateDescriptorSets)           \
    X(vkCreateCommandPool)              \
    X(vkDestroyCommandPool)             \
    X(vkAllocateCommandBuffers)         \
    X(vkResetCommandBuffer)             \
    X(vkBeginCommandBuffer)             \
    X(vkEndCommandBuffer)               \
    X(vkCreateFence)                    \
    X(vkDestroyFence)                   \
    X(vkGetFenceStatus)                 \
    X(vkWaitForFences)                  \
    X(vkResetFences)                    \
    X(vkCreateSemaphore)                \
    X(vkDestroySemaphore)               \
    X(vkQueueSubmit)                    \
    X(vkCmdPipelineBarrier2)            \
    X(vkCmdBeginRendering)              \
    X(vkCmdEndRendering)                \
    X(vkCmdBindPipeline)                \
    X(vkCmdBindDescriptorSets)          \
    X(vkCmdBindVertexBuffers)           \
    X(vkCmdDraw)                        \
    X(vkCmdSetViewport)                 \
    X(vkCmdSetScissor)                  \
    X(vkCmdPushConstants)               \
    X(vkCmdCopyBufferToImage)           \
    X(vkCmdCopyImageToBuffer)           \
    X(vkCmdCopyImage)                   \
    X(vkCmdBlitImage)                   \
    X(vkCmdCopyBuffer)                  \
    X(vkCmdClearColorImage)             \
    X(vkCreateQueryPool)                \
    X(vkDestroyQueryPool)               \
    X(vkCmdResetQueryPool)              \
    X(vkCmdWriteTimestamp2)             \
    X(vkGetQueryPoolResults)            \
    X(vkCreateSwapchainKHR)             \
    X(vkDestroySwapchainKHR)            \
    X(vkGetSwapchainImagesKHR)          \
    X(vkAcquireNextImageKHR)            \
    X(vkQueuePresentKHR)

#define VK_DECLARE(name) static PFN_##name name;
static PFN_vkGetInstanceProcAddr vkGetInstanceProcAddr;
VK_GLOBAL_FUNCS(VK_DECLARE)
VK_INSTANCE_FUNCS(VK_DECLARE)
VK_DEVICE_FUNCS(VK_DECLARE)

/* ---- state ------------------------------------------------------------------- */

#define FRAMES SHADER_CHAIN_FRAMES
#define VERTEX_BYTES (8u << 20)
static size_t frameVertexBytes = VERTEX_BYTES;
#define STAGING_BYTES (2u << 20)
#define SPAN_BYTES (8u << 20)
#define VRAM_BYTES (VRAM_W * VRAM_H * 2u)
/* Readbacks: VRAM, or a picture of the wide target (a frame with its margins). */
#define READBACK_BYTES (WIDE_W * VRAM_H * 2u)
#define MAX_SWAPCHAIN_IMAGES 8

/* light.comp's passes (its main): the shadows' (14-17), the fog's colour,
 * the composite at the copy's resolution, light shafts (22 and 23, before
 * the composite); 20 and 21 place the particles and draw them, 24 the
 * sprites' light. */
#define LIGHT_SHADOWS 14
#define LIGHT_FOG 18
#define LIGHT_COMPOSITE 19
#define LIGHT_SHAFTS 22 /* and 23: light shafts, before the composite */
#define LIGHT_FOG_PARTIAL 25
#define LIGHT_RANGE 26 /* the ends of the picture's range, after the composite ('Keep contrast', xg-rgcf.5.32) */
#define LIGHT_FILM 27 /* the matte and the grain, the scene's last step (xg-rgcf.5.41) */
#define LIGHT_PASS_COUNT 28
/* XG_GPU_TIMING=1: GPU time per kind of pass, from timestamp queries. */
/* light.comp's working images: eight on the PS1's pixel grid, six on a quarter of it. */
#define SCENE_LIGHT_GRID 8
#define SCENE_LIGHT_IMAGES 14
#define SCENE_LIGHT_FILTERED 6 /* of those, read filtered too */
/* light.comp's last binding: the frame's span buffer, which carries each
 * scene's sun and actors' ground points (lightBlock). */
#define SCENE_LIGHT_BINDINGS (2 + SCENE_LIGHT_IMAGES + SCENE_LIGHT_FILTERED + 1)
/* That block: a vec4 of the sun and the shadow's darkness, a vec4 of the
 * count, one vec4 per ground point, then the fog's colour, which light.comp's
 * fog pass writes there (FOG_SLOT), light shafts' settings (SHAFT_SLOT) and
 * the cloud shadows' (CLOUD_SLOT, two vec4s), the firelight's (FLICKER_SLOT) and
 * the area's colour (AREA_SLOT: the fog pass writes rgb), footstep dust's
 * puffs (DUST_SLOT: their count, then two vec4s each), and the range's three
 * (RANGE_SLOT: the line that keeps it, then its ends and its middles, which
 * pass 26 writes). */
#define LIGHT_BLOCK_BYTES ((8 + SCENE_FIGURES + 1 + 2 * SCENE_DUST + 5) * 16) /* ... the surfaces' (SURFACE_SLOT: metal sheen, water glints) and the light kept (KEEP_SLOT) */
/* Pass 26's middles (the game's, the shown picture's) follow its ends (light.comp RANGE_SLOT + 2). */
#define RANGE_MIDDLE_AFTER 16
/* With ambient particles (xg-rgcf.5.10), after it: the room's frame and the
 * particles' settings (5 vec4s), a record of 3 vec4s per particle (light.comp
 * pass 20 writes them), and a 2048-bit mask per 16x16 PS1-pixel tile of the
 * frame, the particles that may cover it (zeroed here, pass 20 sets the bits);
 * light.comp's PART_* slots. */
#define PARTICLES_MAX 2048
#define PARTICLE_TILES (64 * 16)
#define PARTICLE_BLOCK_BYTES ((5 + 3 * PARTICLES_MAX) * 16 + PARTICLE_TILES * (PARTICLES_MAX / 8))
/* GT_PRESENT includes the wait for the swapchain image: a vblank's submission
 * waits for it at the colour attachment output stage, so the present pass's
 * time grows with the frame's slack (on the Pixel 6.6 ms with an idle field,
 * 3.9 with the HD-2D effects on, xg-mrj.3.30); GT_ROTATE the pre-rotation's
 * turn, GT_PREPASS the picture prepass. */
enum { GT_DRAW, GT_WIDE, GT_HIRES, GT_HIWIDE, GT_HIUTIL, GT_COPY, GT_PRESENT, GT_DOF, GT_LIGHT, GT_PREPASS, GT_ROTATE,
       GT_COMPOSITE, GT_PLACE, GT_PARTICLES, GT_FILM, GT_LP0, GT_REPLAY = GT_LP0 + 25, GT_KINDS };
#define GT_QUERIES 4096

typedef struct {
    VkBuffer buffer;
    VkDeviceMemory memory;
    uint8_t* map;
} HostBuffer;

typedef struct {
    VkCommandBuffer cmd;
    VkFence fence;
    VkSemaphore acquired;
    HostBuffer vertices;
    HostBuffer interpolationRuns[16];
    size_t interpolationRunUsed[16];
    HostBuffer staging;
    HostBuffer spans;
    VkDescriptorSet set;
    size_t vertexUsed;
    size_t stagingUsed;
    size_t spanUsed;
    /* Decoded texture snapshots share the span arena, never overwritten
     * while this context has queued draws or a fence in flight. */
    struct { uint64_t revision; int u,v,w,h,scale; uint32_t base; } samples[256];
    int sampleCount;
    int recording;
    int submitted;
    uint64_t uses; /* recordings begun (late reads: whether its fence is still theirs) */
    /* XG_GPU_TIMING: a timestamp pair per pass, and each pair's kind. */
    VkQueryPool queries;
    uint32_t queryUsed;
    uint8_t queryKind[GT_QUERIES / 2];
    /* XG_HIRES_STATS=1 (with XG_GPU_TIMING=1): each hi-res pass's triangles
     * and 1x pixel area (all, semi-transparent, textured), printed with its
     * GPU time when its timestamps come back. */
    struct { uint32_t tris, runs; float area, semi, textured, surface, fringe, runMax; uint8_t interlock, coarse; } passStats[GT_QUERIES / 2];
    /* Auto resolution uses two queries for the whole recording, so a busy
     * fallback frame cannot overflow the per-pass diagnostic query pool. */
    VkQueryPool autoQueries;
    uint64_t autoEpoch, autoFrame;
    int autoScale, autoRecorded;
    /* A movie pack's picture for the present pass (moviepack.c): set 1 of
     * the present pipelines, its image (8:8:8 in r32ui, or the 1x1 stand-in),
     * the picture it holds and the upload buffer. */
    VkDescriptorSet movieSet;
    VkDescriptorSet interpolationSet[INTERP_SETS];
    VkDescriptorSet interpolationPicture[INTERP_FRAMES + 1];
    VkImage movieImage;
    VkDeviceMemory movieMemory;
    VkImageView movieView;
    int movieW, movieH;
    uint64_t movieId;
    HostBuffer movieStaging;
    size_t movieStagingBytes;
    /* A 15-bit movie frame's picture into the hi-res copy (gvkHiPicture):
     * its upload buffer, used once a recording. */
    HostBuffer movieHiStaging;
    size_t movieHiStagingBytes;
    int movieHiUsed;
    /* Pack images bound for the GPU's kept copy (resPlace): their upload
     * room and the copies recorded before this context's hi-res draws. */
    HostBuffer resStage;
    size_t resStageUsed;
    VkBufferCopy* resCopies;
    int resCopyCount, resCopyCap;
    /* The scene's depth and blur (scene.c): this context's sets for each
     * target (SCENE_*), and the views last written into them. */
    VkDescriptorSet sceneDepthSet[3], sceneDofSet[3];
    VkImageView sceneViews[3][8];
    /* The scene's lighting: the same for light.comp's set. */
    VkDescriptorSet sceneLightSet[3];
    VkImageView sceneLightViews[3][2 + SCENE_LIGHT_IMAGES];
    /* First-person look's focus (sceneFocusRead): the depth round the view's
     * centre, copied here and read when this context comes round again. */
    HostBuffer focusRead;
    size_t focusBytes;
    int focusPending, focusN;
    /* 'Keep contrast' (rangeHarvest): where in `spans` light.comp's pass 26
     * wrote the ends of this frame's picture, and the line it was shown with. */
    int rangePending, rangeGen, rangeSeq;
    size_t rangeAt;
    float rangeUsed[4];
} FrameCtx;

static struct {
    SDL_Window* window;
    VkInstance instance;
    VkDebugUtilsMessengerEXT messenger;
    VkSurfaceKHR surface;
    VkPhysicalDevice physical;
    VkPhysicalDeviceMemoryProperties memProps;
    VkDevice device;
    uint32_t queueFamily, copyFamily;
    VkQueue queue;
    int interlock;
    VkPhysicalDeviceLimits limits;

    VkImage vram;
    VkDeviceMemory vramMemory;
    VkImageView vramView;
    VkImage scratch;
    VkDeviceMemory scratchMemory;
    /* The wide target (wide.c) and its draws, kept until the batch ends. */
    VkImage wide;
    VkDeviceMemory wideMemory;
    VkImageView wideView;
    VkPipeline wideDrawPipeline;
    uint32_t wideCount;

    /* The 1x VRAM's scratch as a storage image too (the hi-res copy's uploads). */
    VkImageView scratchView;
    int wideExtent; /* the wide target's columns written so far */

    /* The hi-res copy (hires.c): VRAM and the wide target N times, a scratch
     * image for overlapping moves, the StoreImage stash; their draws are kept
     * until the batch ends, like the wide target's. */
    int hiN;
    int presentAcquired;
    int hiColor;
    VkImage hiVram;
    VkDeviceMemory hiVramMemory;
    VkImageView hiVramView;
    VkImage hiWide;
    VkDeviceMemory hiWideMemory;
    VkImageView hiWideView;
    int hiWideW, hiWideH; /* allocated 1x extent; unused rows come from native on growth */
    int hiWideSystem;
    int hiFailN; /* a scale whose wide copy could not grow: later copies stay below it */
    VkImage hiWideCold; VkDeviceMemory hiWideColdMemory; VkImageView hiWideColdView;
    int hiWideColdW, hiWideColdH, hiWideColdY, hiWideRecentH, hiWideTrimClock; /* cold: canvas rows ColdY..ColdH-1 */
    int hiWideColdPxW, hiWideColdPxH; /* the cold image's own extent (hi-res pixels; it may be larger) */
    VkImage hiWideSpare; VkDeviceMemory hiWideSpareMemory; VkImageView hiWideSpareView;
    int hiWideSpareW, hiWideSpareH; /* a cold image whose rows went back, kept for the next trim (hiColdSpare) */
    unsigned hiSetsStale; /* frame contexts whose hi set still names a replaced canvas (hiTrimWideBody) */
    struct { VkImage image; VkDeviceMemory memory; VkImageView view; unsigned pending; } hiRetired[4];
    int hiWideQuiet, hiWideQuietH; /* trim windows in a row with unused rows, and the most they used */
    int hiWideKept; /* unused rows kept resident for want of heap pressure, logged once */
    int memoryBudget; /* VK_EXT_memory_budget: the device heaps' usage and budget (deviceHeapPercent) */
    int frozenLocalLogged; /* the interpolation's frozen captures took device memory: logged once */
    VkImage hiScratch;
    VkDeviceMemory hiScratchMemory;
    VkImageView hiScratchView;
    int hiScratchW, hiScratchH; /* in hi-res pixels */
    VkDescriptorSet effectSet; /* set 1: private source, separate from movie frames */
    VkImage hiEffect;
    VkDeviceMemory hiEffectMemory;
    VkImageView hiEffectView;
    int hiEffectW, hiEffectH;
    int hiEffectWidth[2], hiEffectHeight, hiEffectValid;
    VkImage hiStash;
    VkDeviceMemory hiStashMemory;
    VkImageView hiStashView;
    VkImage dummy32; /* bound where a hi-res image is not made */
    VkDeviceMemory dummy32Memory;
    VkImageView dummy32View;
    VkPipelineLayout hiLayout;
    VkPipeline hiDrawPipeline;
    VkPipeline hiUnorderedPipeline;
    struct {
        VkPipeline draw[2][2][2][2]; /* sample count, depth, coarse raster, wide */
        VkBuffer scratch;
        VkDeviceMemory memory;
        VkDescriptorPool pool;
        VkDescriptorSet set;
        VkDescriptorSetLayout storageLayout; /* ordered resolve scratch */
        VkPipelineLayout resolveLayout;
        VkPipeline resolve[2]; /* without/with depth */
        unsigned failedDraw[2], failedResolve;
        uint32_t epoch;
        unsigned unavailable;
    } msaa;
    /* upscale_large=half (drawHiBatch): the hi-res passes at N/2 with 2x2 blocks, narrow and wide, interlocked and not. */
    VkPipeline hiCoarsePipeline, hiCoarseUnorderedPipeline, hiWideCoarsePipeline, hiWideCoarseUnorderedPipeline;
    VkPipeline interpolationWidePipeline;
    VkPipeline hiWidePipeline;
    VkPipeline hiUtilPipeline, capturePipeline;
    /* The scene's depth image and the depth of field (scene.c): nothing here
     * exists until a scene first asks (sceneMake). Targets: SCENE_NARROW the
     * copy of VRAM, SCENE_WIDE of the wide target, SCENE_REPLAY smooth
     * motion's private canvas. */
    struct {
        int state;   /* 0 not tried, 1 made, -1 cannot */
        int active;  /* the copy's batches write depth (gvkSceneBegin .. gvkSceneEnd) */
        int targets; /* 1: the copy of VRAM; 2: the wide target's too */
        VRect rect[3];             /* each target's frame, 1x */
        VkImage depth[3]; VkDeviceMemory depthMemory[3]; VkImageView depthView[3];
        int depthW[3], depthH[3];  /* hi-res pixels allocated */
        /* With tile passes (tileHiDepthPass): the narrow and wide targets'
         * depth in the copy's own pixel grid while the scene draws, the
         * pass's second attachment; copied into depth[] at gvkSceneEnd. */
        VkImage plane[2]; VkDeviceMemory planeMemory[2]; VkImageView planeView[2];
        int planeW[2], planeH[2];
        int planes; /* this scene's batches draw their depth into the planes */
        VkImage work[6]; VkDeviceMemory workMemory[6]; VkImageView workView[6]; /* the blur's five, and bokeh's */
        int workW, workH;
        /* [wide][coarse][unordered] */
        VkPipeline draw[2][2][2];
        int insetX, insetY;        /* the copy of VRAM's frame inside the wide one, 1x */
        /* The colour image's first PS1 pixel in the game's frame, for the
         * 15-bit modes' dither (scene_color.glsl): smooth motion's canvas
         * sets it while its passes are recorded, the copies are at 0. */
        int ditherX, ditherY;
        VkSampler sampler;
        VkPipeline dof;
        VkPipelineLayout dofLayout;
        VkDescriptorSetLayout dofSetLayout;
        VkDescriptorPool pool;
        /* The lighting (shaders/light.comp): its pipeline with the rest, its
         * working images at the first scene that is lit. */
        VkPipeline light;
        /* The passes that take the most time, each a pipeline made for
         * that pass alone (light.comp ONLY_PASS; sceneCompile's list);
         * VK_NULL_HANDLE: light's (lightPipeline). */
        VkPipeline lightOnly[LIGHT_PASS_COUNT];
        VkPipelineLayout lightLayout;
        VkDescriptorSetLayout lightSetLayout;
        VkImage lightWork[SCENE_LIGHT_IMAGES]; VkDeviceMemory lightMemory[SCENE_LIGHT_IMAGES]; VkImageView lightView[SCENE_LIGHT_IMAGES];
        int lightW, lightH;        /* the grid images' size, PS1 pixels */
    } scene;
    uint32_t hiCount, hiWideCount;
    /* finishBatch's independence tests: pending vertices already examined
     * and whether one of them depends on native VRAM. Reset with the counts. */
    uint32_t hiWideScanned, wideScanned;
    int hiWideDependent, wideDependent;
    HostBuffer hiReadback;
    size_t hiReadbackBytes;

    VkDescriptorSetLayout setLayout;
    VkPipelineLayout pipelineLayout;
    VkDescriptorPool descriptorPool;
    VkPipeline drawPipeline;
    VkPipeline presentPipeline;
    VkPipeline presentNearest[2];
    VkFormat presentFormat;

    VkCommandPool commandPool;
    FrameCtx frames[FRAMES];
    int cur;
    int rendering;
    uint32_t batchFirst;
    int batchQuery; /* XG_GPU_TIMING: the batch's timestamps */
    int needBarrier;
    HostBuffer readback;

    VkSwapchainKHR swapchain;
    VkFormat swapchainFormat;
    int extendedColorSpace;
    int hdrFormatAvailable, hdrRequested, hdrDisplayReady, hdrRejected, hdrActive;
    int hdrPropertiesDirty;
    SDL_DisplayID hdrDisplay;
    float hdrWhiteLevel, hdrHeadroom;
    VkExtent2D swapchainExtent;
    uint32_t swapchainImageCount;
    VkImage swapchainImages[MAX_SWAPCHAIN_IMAGES];
    VkImageView swapchainViews[MAX_SWAPCHAIN_IMAGES];
    VkSemaphore presented[MAX_SWAPCHAIN_IMAGES];
    VkPresentModeKHR presentMode;
    int swapchainStale;
    uint32_t framesShown;
    uint32_t framesSkipped;
    uint64_t swapchainRetryNs; /* after a failed creation, when to try again */
    int windowW, windowH;      /* the window's pixel size the swapchain was made for */
    int surfaceLost;           /* the window had a surface; it is gone, made again at the retry time */
    /* Pre-rotation (below): quarter turns clockwise from the player's view to the swapchain
     * image; XG_VK_ROTATE's (-1: none); the image the present pass draws into, and the turn. */
    int rotate, rotateForced;
    VkImage rotImage;
    VkDeviceMemory rotMemory;
    VkImageView rotView;
    int rotW, rotH;
    VkFormat rotFormat, rotPipelineFormat;
    VkSampler rotSampler;
    VkDescriptorSetLayout rotSetLayout;
    VkPipelineLayout rotLayout;
    VkDescriptorPool rotPool;
    VkDescriptorSet rotSet;
    VkPipeline rotPipeline, hdrPipeline;

    /* Presentation health (gvkPresentStats, XG_PRESENT_LOG, the stall guard). */
    int lastAcquire;           /* VkResult of this vblank's acquire; PRESENT_NOT_TRIED */
    int lastPresent;           /* VkResult of the last present */
    uint32_t lastImage;
    double acquireMs;          /* time spent acquiring */
    int noPicture;             /* vblanks in a row the visible window got no new picture */
    int stallLimit;            /* noPicture that counts as a stall; doubles while recoveries fail */
    int stallBase;             /* XG_PRESENT_STALL, 0: no guard */
    uint32_t stallRecoveries;
    uint32_t testLeakAt;       /* XG_PRESENT_TEST=leak@<vblank>[/<every>] */
    uint32_t testLeakEvery;

    /* Readbacks from another thread while the game thread is stuck (SIGUSR1):
     * a second queue, used by nothing else. */
    VkQueue rescueQueue;
    VkQueue presentQueue;
    VkQueue copyQueue;
    int copyPresent,bufferedMode;
    VkCommandPool rescuePool;
    VkCommandBuffer rescueCmd;
    VkFence rescueFence;
    HostBuffer rescueBuffer;

    /* XG_DUMP_PRESENT: the present pass drawn again into an image we can read,
     * in the swapchain's format once there is one (the menu's pipeline has
     * one format), else RGBA. */
    VkImage dumpImage;
    VkDeviceMemory dumpMemory;
    VkImageView dumpView;
    HostBuffer dumpBuffer;
    VkPipeline dumpPipeline;
    VkFormat dumpFormat;
    int dumpW, dumpH;

    /* The shader chain (shaderchain.c): present.frag into its R8G8B8A8
     * picture image. */
    VkPipeline chainPicturePipeline;

    /* Set 1 of vk.pipelineLayout: a movie pack's picture (FrameCtx). */
    VkDescriptorSetLayout movieSetLayout;
    VkDescriptorPool moviePool;
    VkDescriptorPool interpolationPool;
    VkImage interpolationImage[INTERP_FRAMES + 1];
    int interpolationSystem[INTERP_FRAMES];
    VkDeviceMemory interpolationMemory[INTERP_FRAMES + 1];
    VkImageView interpolationView[INTERP_FRAMES + 1];
    int interpolationCanvasW, interpolationCanvasH;
    int interpolationRetry, interpolationFailedN;
    struct {
        int valid, w, h, words, scale, color;
        uint64_t revision;
        VkSwapchainKHR swapchain;
        PresentConstants pc;
        uint32_t bits[OSD_WORDS];
    } held;
    VkImage interpolationFrozen[INTERP_FRAMES*INTERP_FREEZES];
    VkDeviceMemory interpolationFrozenMemory[INTERP_FRAMES*INTERP_FREEZES];
    VkImageView interpolationFrozenView[INTERP_FRAMES*INTERP_FREEZES];
    int interpolationFrozenW[INTERP_FRAMES*INTERP_FREEZES], interpolationFrozenH[INTERP_FRAMES*INTERP_FREEZES], interpolationFrozenN[INTERP_FRAMES*INTERP_FREEZES];
    VkImage interpolationSource;
    VkDeviceMemory interpolationSourceMemory;
    VkImageView interpolationSourceView;
    int interpolationSourceW, interpolationSourceH;
    int interpolationW, interpolationH, interpolationN;
    HiVertex* interpolationVertices;
    int32_t* interpolationSpans;
    uint32_t* interpolationSteps;
    VkImage interpolationCache;
    VkDeviceMemory interpolationCacheMemory;
    VkImageView interpolationCacheView;
    VkDescriptorSet pictureOverride;
    uint64_t interpolatedPictures, intermediatePictures;
    /* gvkHiPicture: the picture (RGBA8) and its size in the copy (RGBA8). */
    VkImage movieHiSrc, movieHiDst;
    VkDeviceMemory movieHiSrcMemory, movieHiDstMemory;
    int movieHiSrcW, movieHiSrcH, movieHiDstW, movieHiDstH;
    uint64_t movieHiSrcId; /* the picture in movieHiSrc */
    int movieHiSrcMask;

    /* Pack images kept on the GPU (resPlace): set 0's binding 8. */
    VkBuffer resBuf, resDummy;
    VkDeviceMemory resMem, resDummyMem;
    uint32_t resCapWords, resTopWords, resLimitWords;
    /* Ordered fallback resources are transient host rendering state. Queued
     * fills/updates reuse them in queue order, never by a host write. */
    int orderedEnabled, orderedState;
    uint32_t orderedCapacity;
    VkDescriptorSetLayout orderedLayout;
    VkPipelineLayout orderedResolveLayout;
    VkDescriptorPool orderedPool;
    VkDescriptorSet orderedSet;
    VkBuffer orderedNodes, orderedHeads, orderedDepths;
    VkDeviceMemory orderedNodesMemory, orderedHeadsMemory, orderedDepthsMemory;
    VkPipeline orderedDraw, orderedWide, orderedHi, orderedHiWide, orderedResolve;
    VkPipeline orderedCoarse[2][2]; /* depth, wide */
    /* A registered scene's batches (orderedDepthMake, at the first scene in
     * this mode): the lists with each operation's depth, the resolve that
     * stores the last writer's (shaders/ordered.comp DEPTH). */
    int orderedDepthState; /* 0 not tried, 1 made, -1 cannot */
    VkPipelineLayout orderedResolveDepthLayout;
    VkPipeline orderedHiDepth, orderedHiWideDepth, orderedResolveDepth;
    uint64_t orderedPasses;
    /* VK_EXT_shader_tile_image: the device has it (and no interlock), and the
     * passes that use it, made with the ordered fallback: the native one
     * (drawTile), the wide target's (tileWidePass) and the hi-res copies'
     * (tileHiPass). The wide target and the 32-bit images can then be colour
     * attachments. */
    int tileImage;
    VkPipeline tileDraw, tileWideDraw, tileHiDraw, tileHiWideDraw;
    VkPipeline tileUnit[2][2]; /* 1x tile shaders, indexed by depth and wide target */
    VkPipeline tileHiDepthDraw, tileHiWideDepthDraw; /* a registered scene's (orderedDepthMake) */
    uint64_t tilePasses;
    float tileBox[4]; /* the batch's vertices so far: x0, y0, x1, y1 (tileNote) */
    int tileWhole;    /* one of them was not finite: the pass covers all of VRAM */
    /* Counts for XG_VK_STATS=1: a line per vblank, one per readback, the totals at exit. */
    uint64_t statBatches, statSubmits, statReadbacks, statLast[5];
    int resState; /* 0 not made yet, 1 made, -1 could not be */
    uint64_t resUploads, resUploadBytes;
    int copySkipped; /* the last collected copy-path picture found no free image */
    /* Diagnostic and test switches (set at all, as getenv tests them), read
     * once at gvkInit: several are checked per barrier, batch or picture.
     * No test changes them while the device is up. */
    struct {
        int fullBarriers, presentSync, directPresent, serialReplay;
        int interpolationOrdered, interpolationLog, allInterlock, immediateResolve, interpolationSpill;
        int hiresStats; /* XG_HIRES_STATS=1: a line per hi-res pass (gtHarvest) */
        int stats;      /* XG_VK_STATS=1: a line per vblank (batches, passes, submissions, readbacks), per readback, and the totals */
    } env;
} vk;

#define VK_CHECK(call)                                                       \
    do {                                                                     \
        VkResult r_ = (call);                                                \
        if (r_ != VK_SUCCESS) {                                              \
            gpuLog("vulkan: %s failed (%d) at %s:%d", #call, (int)r_, __FILE__, __LINE__); \
            abort();                                                         \
        }                                                                    \
    } while (0)

/* ---- helpers ---------------------------------------------------------------- */

static int envFlag(const char* name) {
    const char* v = getenv(name);
    return v != NULL && v[0] != '\0' && strcmp(v, "0") != 0;
}

static uint32_t findMemory(uint32_t typeBits, VkMemoryPropertyFlags want, VkMemoryPropertyFlags fallback) {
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
static int tryHostBufferMemory(HostBuffer* b, VkDeviceSize size, VkBufferUsageFlags usage, int cached, int system) {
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

static void createHostBuffer(HostBuffer* b, VkDeviceSize size, VkBufferUsageFlags usage, int cached) {
    createHostBufferMemory(b, size, usage, cached, 0);
}

static void destroyHostBuffer(HostBuffer* b) {
    if (b->buffer != VK_NULL_HANDLE) {
        vkDestroyBuffer(vk.device, b->buffer, NULL);
        vkFreeMemory(vk.device, b->memory, NULL);
    }
    memset(b, 0, sizeof(*b));
}

static void createImage16(VkImage* image, VkDeviceMemory* memory, VkImageUsageFlags usage, int w, int h) {
    VkImageCreateInfo ii = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = VK_FORMAT_R16_UINT;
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
    VK_CHECK(vkCreateImage(vk.device, &ii, NULL, image));
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(vk.device, *image, &req);
    VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = findMemory(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0);
    VK_CHECK(vkAllocateMemory(vk.device, &ai, NULL, memory));
    VK_CHECK(vkBindImageMemory(vk.device, *image, *memory, 0));
}

static void createVramImage(VkImage* image, VkDeviceMemory* memory, VkImageUsageFlags usage) {
    createImage16(image, memory, usage, VRAM_W, VRAM_H);
}

static VkShaderModule shaderModule(const uint32_t* code, size_t size) {
    VkShaderModuleCreateInfo si = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    si.codeSize = size;
    si.pCode = code;
    VkShaderModule m;
    VK_CHECK(vkCreateShaderModule(vk.device, &si, NULL, &m));
    return m;
}

static const VkImageSubresourceRange colorRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
static const VkImageSubresourceLayers colorLayers = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};

/* Everything before is finished and visible to everything after. */
static void fullBarrier(VkCommandBuffer cmd) {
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
static void rasterBarrier(VkCommandBuffer cmd) {
    if(vk.env.fullBarriers) { fullBarrier(cmd);return; }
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

/* Lighting's internal passes only exchange compute shader writes. The
 * barriers at the edges of the chain still cover raster and transfer. */
static void lightingPassBarrier(VkCommandBuffer cmd) {
    static int computeOnly = -1;
    if (computeOnly < 0) computeOnly = envFlag("XG_EXPERIMENT_LIGHT_BARRIERS");
    if (!computeOnly || vk.env.fullBarriers) {
        rasterBarrier(cmd);
        return;
    }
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

/* A copy into a host buffer, for the host to read once the submission's
 * fence is signalled: the fence alone does not make device writes visible
 * to the host (Vulkan spec, "Fences"), this barrier does. */
static void hostReadBarrier(VkCommandBuffer cmd) {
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

static void imageBarrier(VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to,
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
 * drawing over the copy (particles), the matte and the grain (film). With
 * XG_GPU_TIMING_PASSES, each of the
 * lighting's passes on its own (lp<n>, light.comp's pass numbers). At exit,
 * the run's mean and worst vblank. XG_GPU_TIMING=summary: only that. */

static const char* const gtNames[GT_KINDS] = {"draw", "wide", "hires", "hiwide", "hiutil", "copy", "present", "dof", "light",
                                                "prepass", "rotate", "composite", "place", "particles", "film",
    "lp0", "lp1", "lp2", "lp3", "lp4", "lp5", "lp6", "lp7", "lp8", "lp9", "lp10", "lp11", "lp12", "lp13", "lp14", "lp15", "lp16",
    "lp17", "lp18", "lp19", "lp20", "lp21", "lp22", "lp23", "lp24", "replay"};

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

static struct {
    int on, available, have, valid, scale;
    uint64_t epoch, frame, sumFrame;
    double sum, readyMs;
    unsigned readyFrames;
} autoTime;

void gvkGpuTimeReset(void) {
    autoTime.epoch++;
    autoTime.have = autoTime.readyFrames = 0;
    autoTime.sum = autoTime.readyMs = 0;
}

int gvkDeviceIntegrated(void) {
    static int known; /* 0 not asked, else the answer */
    if (vk.physical == VK_NULL_HANDLE) return 0;
    if (known == 0) {
        VkPhysicalDeviceProperties props;
        vkGetPhysicalDeviceProperties(vk.physical, &props);
        known = props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 1 : -1;
    }
    return known;
}

int gvkGpuTimeEnable(int on) {
    on = on && autoTime.available;
    if (on != autoTime.on) {
        gvkGpuTimeReset();
        autoTime.on = on;
    }
    return on;
}

int gvkGpuTimeTake(double* ms, unsigned* frames, int* scale) {
    if (!autoTime.on || !autoTime.readyFrames) return 0;
    *ms = autoTime.readyMs;
    *frames = autoTime.readyFrames;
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
static int gtStart(VkCommandBuffer cmd, int kind) {
    FrameCtx* f = &vk.frames[vk.cur];
    if (!(gt.on || gt.collect) || f->queries == VK_NULL_HANDLE || f->queryUsed + 2 > GT_QUERIES) {
        return -1;
    }
    uint32_t q = f->queryUsed;
    f->queryKind[q / 2] = (uint8_t)kind;
    f->queryUsed += 2;
    vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, f->queries, q);
    return (int)q;
}

static void gtStop(VkCommandBuffer cmd, int q) {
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
                const __typeof__(f->passStats[0])* ps = &f->passStats[i / 2];
                gpuLog("hires pass: %s %.3f ms tris %u area %.0f semi %.0f textured %.0f %s%s surface %.0f fringe %.0f runs %u runmax %.0f",
                       gtNames[k], ms, ps->tris, ps->area, ps->semi, ps->textured, ps->interlock ? "interlock" : "disjoint",
                       ps->coarse ? " coarse" : "", ps->surface, ps->fringe, ps->runs, ps->runMax);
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

const char* gvkGpuTimingName(int kind) {
    return kind >= 0 && kind < GT_KINDS ? gtNames[kind] : NULL;
}

static void gtVBlank(uint32_t vblank) {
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

static int loadLoader(void) {
    vkGetInstanceProcAddr = (PFN_vkGetInstanceProcAddr)SDL_Vulkan_GetVkGetInstanceProcAddr();
    if (vkGetInstanceProcAddr == NULL && SDL_Vulkan_LoadLibrary(NULL)) {
        vkGetInstanceProcAddr = (PFN_vkGetInstanceProcAddr)SDL_Vulkan_GetVkGetInstanceProcAddr();
    }
    if (vkGetInstanceProcAddr == NULL) {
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

/* Optional presentation diagnostics. Queue acceptance alone does not
 * prove display progress. Record supported presentation-stage feedback and
 * sampled output hashes only when XG_PRESENT_TIMING_LOG names a file. */
static int timingEnabled;
#if defined(VK_EXT_present_timing) && defined(VK_KHR_present_id2) && !defined(XG_TEST_NO_PRESENT_TIMING)
static VkPresentStageFlagsEXT timingStages;
static uint64_t timingDomain,timingId;
static FILE* timingFile;
static PFN_vkGetPhysicalDeviceSurfaceCapabilities2KHR timingCapabilities;
static PFN_vkGetSwapchainTimeDomainPropertiesEXT timingDomains;
static PFN_vkSetSwapchainPresentTimingQueueSizeEXT timingQueueSize;
static PFN_vkGetPastPresentationTimingEXT timingPast;
static struct { double vb;uint64_t ns;int kind;uint64_t hash; } timingMeta[4096];
static void timingCollect(void) {
    if(!timingEnabled || !timingFile || !vk.swapchain)return;
    VkPresentStageTimeEXT stages[64][2];VkPastPresentationTimingEXT reports[64];
    for(int i=0;i<64;i++)reports[i]=(VkPastPresentationTimingEXT){.sType=VK_STRUCTURE_TYPE_PAST_PRESENTATION_TIMING_EXT,.presentStageCount=2,.pPresentStages=stages[i]};
    VkPastPresentationTimingInfoEXT info={.sType=VK_STRUCTURE_TYPE_PAST_PRESENTATION_TIMING_INFO_EXT,.swapchain=vk.swapchain};
    VkPastPresentationTimingPropertiesEXT result={.sType=VK_STRUCTURE_TYPE_PAST_PRESENTATION_TIMING_PROPERTIES_EXT,.presentationTimingCount=64,.pPresentationTimings=reports};
    VkResult r=timingPast(vk.device,&info,&result);
    if(r!=VK_SUCCESS && r!=VK_INCOMPLETE)return;
    for(unsigned i=0;i<result.presentationTimingCount;i++) {
        VkPastPresentationTimingEXT* v=&reports[i];uint64_t out=0,end=0;
        for(unsigned j=0;j<v->presentStageCount;j++) {
            if(stages[i][j].stage==VK_PRESENT_STAGE_IMAGE_FIRST_PIXEL_OUT_BIT_EXT)out=stages[i][j].time;
            if(stages[i][j].stage==VK_PRESENT_STAGE_QUEUE_OPERATIONS_END_BIT_EXT)end=stages[i][j].time;
        }
        unsigned m=v->presentId%4096;
        fprintf(timingFile,"%llu %.9f %d %llu %llu %llu %u %llu %u %016llx\n",(unsigned long long)v->presentId,timingMeta[m].vb,timingMeta[m].kind,
            (unsigned long long)timingMeta[m].ns,(unsigned long long)out,(unsigned long long)end,v->timeDomain,(unsigned long long)v->timeDomainId,v->reportComplete,(unsigned long long)__atomic_load_n(&timingMeta[m].hash,__ATOMIC_ACQUIRE));
    }
    fflush(timingFile);
}
static uint64_t timingNote(double vb,int kind) {
    if(!timingEnabled)return 0;
    uint64_t id=++timingId;timingMeta[id%4096].vb=vb;timingMeta[id%4096].kind=kind;timingMeta[id%4096].ns=SDL_GetTicksNS();__atomic_store_n(&timingMeta[id%4096].hash,0,__ATOMIC_RELEASE);return id;
}
static VkResult timingPresent(VkQueue queue,const VkPresentInfoKHR* info,uint64_t id) {
    if(!timingEnabled || !id)return vkQueuePresentKHR(queue,info);
    VkPresentTimingInfoEXT one={.sType=VK_STRUCTURE_TYPE_PRESENT_TIMING_INFO_EXT,.timeDomainId=timingDomain,.presentStageQueries=timingStages};
    VkPresentTimingsInfoEXT times={.sType=VK_STRUCTURE_TYPE_PRESENT_TIMINGS_INFO_EXT,.swapchainCount=1,.pTimingInfos=&one};
    VkPresentId2KHR ids={.sType=VK_STRUCTURE_TYPE_PRESENT_ID_2_KHR,.pNext=&times,.swapchainCount=1,.pPresentIds=&id};
    VkPresentInfoKHR tracked=*info;tracked.pNext=&ids;return vkQueuePresentKHR(queue,&tracked);
}

static void timingClose(void) {
    timingCollect();if(timingFile)fclose(timingFile);timingFile=NULL;
    timingEnabled=0;timingId=0;
}

#else
static void timingCollect(void) {}
static void timingClose(void) {}
static uint64_t timingNote(double vb,int kind) { (void)vb;(void)kind;return 0; }
static VkResult timingPresent(VkQueue queue,const VkPresentInfoKHR* info,uint64_t id) { (void)id;return vkQueuePresentKHR(queue,info); }
#endif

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

static int createInstance(int wantSurface) {
    uint32_t version = VK_API_VERSION_1_0;
    if (vkEnumerateInstanceVersion != NULL) {
        vkEnumerateInstanceVersion(&version);
    }
    if (version < VK_API_VERSION_1_3) {
        gpuLog("vulkan: loader %u.%u, need 1.3", VK_API_VERSION_MAJOR(version), VK_API_VERSION_MINOR(version));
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
    if(wantSurface && getenv("XG_PRESENT_TIMING_LOG"))exts[extCount++]=VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME;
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
    app.apiVersion = VK_API_VERSION_1_3;
    VkInstanceCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ci.pApplicationInfo = &app;
    ci.enabledExtensionCount = extCount;
    ci.ppEnabledExtensionNames = exts;
    ci.enabledLayerCount = layerCount;
    ci.ppEnabledLayerNames = layers;
    VkResult r = vkCreateInstance(&ci, NULL, &vk.instance);
    if (r != VK_SUCCESS) {
        gpuLog("vulkan: vkCreateInstance failed (%d)", (int)r);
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
} DeviceChoice;

static DeviceChoice rateDevice(VkPhysicalDevice pd) {
    DeviceChoice c = {0};
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(pd, &props);
    if (props.apiVersion < VK_API_VERSION_1_3) {
        return c;
    }
    /* A device extension's features are asked for only when the device lists the extension (Vulkan's
     * rule for physical-device queries; the tile image query in createDevice does the same): the
     * Android 13 emulator's Vulkan aborts the whole emulator on a structure it does not know (xg-o1dx). */
    int hasInterlock = hasDeviceExtension(pd, VK_EXT_FRAGMENT_SHADER_INTERLOCK_EXTENSION_NAME);
    VkPhysicalDeviceFragmentShaderInterlockFeaturesEXT il = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADER_INTERLOCK_FEATURES_EXT};
    VkPhysicalDeviceVulkan13Features f13 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    f13.pNext = hasInterlock ? &il : NULL;
    VkPhysicalDeviceFeatures2 f2 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    f2.pNext = &f13;
    vkGetPhysicalDeviceFeatures2(pd, &f2);
    if (!f2.features.fragmentStoresAndAtomics || !f2.features.shaderStorageImageExtendedFormats ||
        !f13.dynamicRendering || !f13.synchronization2) {
        return c;
    }
    VkFormatProperties fp;
    vkGetPhysicalDeviceFormatProperties(pd, VK_FORMAT_R16_UINT, &fp);
    if (!(fp.optimalTilingFeatures & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT)) {
        return c;
    }
    if (vk.surface != VK_NULL_HANDLE && !hasDeviceExtension(pd, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) {
        return c;
    }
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
        return c;
    }
    c.interlock = hasInterlock && il.fragmentShaderPixelInterlock;
    c.score = (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 4
               : props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 2 : 1) * 2 + c.interlock;
    return c;
}

static int createDevice(void) {
    uint32_t n = 0;
    vkEnumeratePhysicalDevices(vk.instance, &n, NULL);
    if (n == 0) {
        gpuLog("vulkan: no devices");
        return 0;
    }
    VkPhysicalDevice* pds = calloc(n, sizeof(*pds));
    vkEnumeratePhysicalDevices(vk.instance, &n, pds);
    /* XG_VK_DEVICE: a device's number, or part of its name ("intel",
     * "nvidia"; the first usable one that has it). A name used to count as
     * device 0 (atoi), so "XG_VK_DEVICE=Intel" ran on the NVIDIA GPU here
     * unnoticed (xg-htn.35.74). A device asked for and not found is an error,
     * never another device. */
    const char* pick = getenv("XG_VK_DEVICE");
    if (pick != NULL && pick[0] == '\0') {
        pick = NULL;
    }
    int pickNumber = pick != NULL && strspn(pick, "0123456789") == strlen(pick);
    int best = -1;
    DeviceChoice bestChoice = {0};
    for (uint32_t i = 0; i < n; i++) {
        DeviceChoice c = rateDevice(pds[i]);
        VkPhysicalDeviceProperties props;
        vkGetPhysicalDeviceProperties(pds[i], &props);
        gpuLog("vulkan: device %u: %s%s%s", i, props.deviceName, c.usable ? "" : " (unusable)",
               c.interlock ? " (interlock)" : "");
        if (!c.usable) {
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
        } else {
            gpuLog("vulkan: no usable device (needs Vulkan 1.3, R16_UINT storage images)");
        }
        return 0;
    }
    vk.physical = pds[best];
    free(pds);
    vk.queueFamily = bestChoice.family;
    vk.interlock = bestChoice.interlock && !envFlag("XG_VK_NO_INTERLOCK");
    vkGetPhysicalDeviceMemoryProperties(vk.physical, &vk.memProps);
    vk.memoryBudget = vkGetPhysicalDeviceMemoryProperties2 != NULL && !envFlag("XG_VK_NO_MEMORY_BUDGET") &&
                      hasDeviceExtension(vk.physical, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);

    /* A second queue where there is one: stall reports read VRAM through it
     * from another thread (gvkRescueRead). */
    float priorities[4] = {1.0f, 0.0f, 1.0f, 1.0f};
    VkDeviceQueueCreateInfo qi = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qi.queueFamilyIndex = vk.queueFamily;
    qi.queueCount = bestChoice.queues >= 4 ? 4 : bestChoice.queues >= 3 ? 3 : bestChoice.queues >= 2 ? 2 : 1;
    qi.pQueuePriorities = priorities;

    VkPhysicalDeviceFragmentShaderInterlockFeaturesEXT il = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADER_INTERLOCK_FEATURES_EXT};
    il.fragmentShaderPixelInterlock = VK_TRUE;
    VkPhysicalDeviceVulkan13Features f13 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    f13.dynamicRendering = VK_TRUE;
    f13.synchronization2 = VK_TRUE;
    f13.pNext = vk.interlock ? &il : NULL;
    /* Without interlock, a tile-based GPU can still order a pixel's reads
     * and writes by primitive: VK_EXT_shader_tile_image reads the colour
     * attachment from tile memory. Taken only where the driver says those
     * coherent reads are native (shaderTileImageCoherentReadAccelerated;
     * XG_VK_TILE_IMAGE=1 takes them anyway) and VRAM's format can be an
     * attachment. XG_VK_NO_TILE_IMAGE=1 leaves it. */
    VkPhysicalDeviceShaderTileImageFeaturesEXT tile = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_TILE_IMAGE_FEATURES_EXT};
    vk.tileImage = 0;
    if (!vk.interlock && !envFlag("XG_VK_NO_TILE_IMAGE") && vkGetPhysicalDeviceProperties2 != NULL &&
        hasDeviceExtension(vk.physical, VK_EXT_SHADER_TILE_IMAGE_EXTENSION_NAME)) {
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
        if (vk.tileImage) {
            f13.shaderDemoteToHelperInvocation = VK_TRUE;
            tile.pNext = (void*)f13.pNext;
            f13.pNext = &tile;
        }
    }
    VkPhysicalDeviceFeatures2 f2 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    f2.pNext = &f13;
    f2.features.fragmentStoresAndAtomics = VK_TRUE;
    f2.features.shaderStorageImageExtendedFormats = VK_TRUE;

#if defined(VK_EXT_present_timing) && defined(VK_KHR_present_id2) && !defined(XG_TEST_NO_PRESENT_TIMING)
    timingEnabled=0;
    VkPhysicalDevicePresentTimingFeaturesEXT tf={.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_TIMING_FEATURES_EXT};
    VkPhysicalDevicePresentId2FeaturesKHR idf={.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_2_FEATURES_KHR,.pNext=&tf};
    if(getenv("XG_PRESENT_TIMING_LOG") && vk.surface && hasDeviceExtension(vk.physical,VK_EXT_PRESENT_TIMING_EXTENSION_NAME) &&
        hasDeviceExtension(vk.physical,VK_KHR_PRESENT_ID_2_EXTENSION_NAME) && hasDeviceExtension(vk.physical,VK_KHR_CALIBRATED_TIMESTAMPS_EXTENSION_NAME)) {
        VkPhysicalDeviceFeatures2 query={.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,.pNext=&idf};vkGetPhysicalDeviceFeatures2(vk.physical,&query);
        timingEnabled=tf.presentTiming&&idf.presentId2;
        tf.presentAtAbsoluteTime=tf.presentAtRelativeTime=0;
        if(timingEnabled){tf.pNext=f13.pNext;f13.pNext=&idf;}
    }
#endif
    const char* exts[8];
    uint32_t extCount = 0;
    if (vk.surface != VK_NULL_HANDLE) {
        exts[extCount++] = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
    }
    if (vk.interlock) {
        exts[extCount++] = VK_EXT_FRAGMENT_SHADER_INTERLOCK_EXTENSION_NAME;
    }
    if (vk.tileImage) {
        exts[extCount++] = VK_EXT_SHADER_TILE_IMAGE_EXTENSION_NAME;
    }
    if (vk.memoryBudget) {
        exts[extCount++] = VK_EXT_MEMORY_BUDGET_EXTENSION_NAME;
    }
#if defined(VK_EXT_present_timing) && defined(VK_KHR_present_id2) && !defined(XG_TEST_NO_PRESENT_TIMING)
    if(timingEnabled) {
        exts[extCount++]=VK_EXT_PRESENT_TIMING_EXTENSION_NAME;
        exts[extCount++]=VK_KHR_PRESENT_ID_2_EXTENSION_NAME;
        exts[extCount++]=VK_KHR_CALIBRATED_TIMESTAMPS_EXTENSION_NAME;
    }
#endif
    vk.copyFamily=vk.queueFamily;
    uint32_t familyCount=0;vkGetPhysicalDeviceQueueFamilyProperties(vk.physical,&familyCount,NULL);
    VkQueueFamilyProperties* families=calloc(familyCount,sizeof(*families));
    vkGetPhysicalDeviceQueueFamilyProperties(vk.physical,&familyCount,families);
    for(uint32_t i=0;i<familyCount;i++) if((families[i].queueFlags&VK_QUEUE_TRANSFER_BIT) &&
        !(families[i].queueFlags&(VK_QUEUE_GRAPHICS_BIT|VK_QUEUE_COMPUTE_BIT))) { vk.copyFamily=i;break; }
    VkBool32 transferPresent=VK_FALSE;
    if(vk.copyFamily!=vk.queueFamily && vk.surface && families[vk.copyFamily].queueCount>=2)
        vkGetPhysicalDeviceSurfaceSupportKHR(vk.physical,vk.copyFamily,vk.surface,&transferPresent);
    free(families);
    float transferPriorities[2]={1,1};
    VkDeviceQueueCreateInfo queues[2]={qi,{.sType=VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
        .queueFamilyIndex=vk.copyFamily,.queueCount=transferPresent?2:1,.pQueuePriorities=transferPriorities}};
    VkDeviceCreateInfo di = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    di.pNext = &f2;
    di.queueCreateInfoCount = vk.copyFamily==vk.queueFamily?1:2;
    di.pQueueCreateInfos = queues;
    di.enabledExtensionCount = extCount;
    di.ppEnabledExtensionNames = exts;
    VkResult r = vkCreateDevice(vk.physical, &di, NULL, &vk.device);
    if (r != VK_SUCCESS) {
        gpuLog("vulkan: vkCreateDevice failed (%d)", (int)r);
        return 0;
    }
#define VK_LOAD_DEVICE(name) name = (PFN_##name)vkGetDeviceProcAddr(vk.device, #name);
    VK_DEVICE_FUNCS(VK_LOAD_DEVICE)
#if defined(VK_EXT_present_timing) && defined(VK_KHR_present_id2) && !defined(XG_TEST_NO_PRESENT_TIMING)
    timingCapabilities=(PFN_vkGetPhysicalDeviceSurfaceCapabilities2KHR)vkGetInstanceProcAddr(vk.instance,"vkGetPhysicalDeviceSurfaceCapabilities2KHR");
    timingDomains=(PFN_vkGetSwapchainTimeDomainPropertiesEXT)vkGetDeviceProcAddr(vk.device,"vkGetSwapchainTimeDomainPropertiesEXT");
    timingQueueSize=(PFN_vkSetSwapchainPresentTimingQueueSizeEXT)vkGetDeviceProcAddr(vk.device,"vkSetSwapchainPresentTimingQueueSizeEXT");
    timingPast=(PFN_vkGetPastPresentationTimingEXT)vkGetDeviceProcAddr(vk.device,"vkGetPastPresentationTimingEXT");
#endif
    vkGetDeviceQueue(vk.device, vk.queueFamily, 0, &vk.queue);
    if (qi.queueCount >= 3) vkGetDeviceQueue(vk.device, vk.queueFamily, 2, &vk.presentQueue);
    if(vk.copyFamily!=vk.queueFamily) {
        vkGetDeviceQueue(vk.device,vk.copyFamily,0,&vk.copyQueue);
        if(transferPresent)vkGetDeviceQueue(vk.device,vk.copyFamily,1,&vk.presentQueue);
    } else if (qi.queueCount >= 4) vkGetDeviceQueue(vk.device, vk.queueFamily, 3, &vk.copyQueue);
    gpuLog("vulkan: graphics family %u (%u queues), copy family %u, transfer presentation %d",vk.queueFamily,qi.queueCount,vk.copyFamily,transferPresent);
    if (qi.queueCount >= 2) {
        vkGetDeviceQueue(vk.device, vk.queueFamily, 1, &vk.rescueQueue);
    }
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(vk.physical, &props);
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
    vramOwnedDeviceDefault(!powerVrCpuTilesOff);
    if (powerVrCpuTilesOff) gpuLog("vulkan: CPU-owned tiles off on this GPU by default (XG_CPU_OWNED=1 keeps them)");
    gpuLog("vulkan: using %s, %s", props.deviceName,
           vk.interlock ? "fragment shader interlock"
                        : vk.tileImage ? "no interlock, tile image reads (batches split on overlap without the ordered fallback)"
                                       : "no interlock (batches split on overlap)");
    vk.limits = props.limits;
    const char* timing = getenv("XG_GPU_TIMING");
    { /* Cap timing can be enabled later in F1, independently of diagnostics. */
        uint32_t nq = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(vk.physical, &nq, NULL);
        VkQueueFamilyProperties* qf = calloc(nq, sizeof(*qf));
        vkGetPhysicalDeviceQueueFamilyProperties(vk.physical, &nq, qf);
        uint32_t bits = qf[vk.queueFamily].timestampValidBits;
        free(qf);
        if (bits == 0 || props.limits.timestampPeriod <= 0) {
            if (timing != NULL && timing[0] != '\0' && strcmp(timing, "0") != 0)
                gpuLog("vulkan: GPU timing unavailable on this queue");
        } else {
            if (timing != NULL && timing[0] != '\0' && strcmp(timing, "0") != 0)
                gt.on = strcmp(timing, "summary") == 0 ? 2 : 1;
            gt.nsPerTick = props.limits.timestampPeriod;
            gt.mask = bits >= 64 ? ~0ull : (1ull << bits) - 1;
            autoTime.available = 1;
        }
    }
    return 1;
}

/* ---- pipelines ------------------------------------------------------------------ */

/* The set's bindings: 0 VRAM, 1 the span buffer, 2 the wide target, then the
 * hi-res copy's (hires.c): 3 its VRAM, 4 its wide target, 5 VRAM's scratch
 * image, 6 its own scratch, 7 the StoreImage stash. */
#define SET_BINDINGS 8
/* ... and 8: the texture pack images kept on the GPU (resPlace). */
#define RESIDENT_BINDING 8

static void resWriteSet(FrameCtx* f);
static void resFlush(FrameCtx* f);
static int deviceBuffer(VkBuffer* b, VkDeviceMemory* m, VkDeviceSize size, VkBufferUsageFlags usage);
static void hiMsaaPrepare(int ordered, int wait);

static void createLayouts(void) {
    VkDescriptorSetLayoutBinding b[SET_BINDINGS + 1] = {{0}};
    b[RESIDENT_BINDING].binding = RESIDENT_BINDING;
    b[RESIDENT_BINDING].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    b[RESIDENT_BINDING].descriptorCount = 1;
    b[RESIDENT_BINDING].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    for (int i = 3; i < SET_BINDINGS; i++) {
        b[i].binding = (uint32_t)i;
        b[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        b[i].descriptorCount = 1;
        b[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT | (i<=4?VK_SHADER_STAGE_COMPUTE_BIT:0);
    }
    b[2].binding = 2; /* the wide target */
    b[2].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    b[2].descriptorCount = 1;
    b[2].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT;
    b[0].binding = 0;
    b[0].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    b[0].descriptorCount = 1;
    b[0].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT;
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

    VkDescriptorSetLayout resolveSets[3]={vk.setLayout,vk.orderedLayout,vk.movieSetLayout};
    pi.setLayoutCount=2;pi.pSetLayouts=resolveSets;pi.pushConstantRangeCount=0;
    VK_CHECK(vkCreatePipelineLayout(vk.device,&pi,NULL,&vk.orderedResolveLayout));
    /* The resolve of a scene's batches: set 2 the scene's depth image, and
     * where the target's pixels fall in it (ordered.comp DEPTH). */
    VkPushConstantRange dr={VK_SHADER_STAGE_COMPUTE_BIT,0,16};
    pi.setLayoutCount=3;pi.pushConstantRangeCount=1;pi.pPushConstantRanges=&dr;
    VK_CHECK(vkCreatePipelineLayout(vk.device,&pi,NULL,&vk.orderedResolveDepthLayout));

    VkDescriptorPoolSize ps[2] = {{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, (SET_BINDINGS - 1) * FRAMES},
                                  {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2 * FRAMES}};
    VkDescriptorPoolCreateInfo dpi = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dpi.maxSets = FRAMES;
    dpi.poolSizeCount = 2;
    dpi.pPoolSizes = ps;
    VK_CHECK(vkCreateDescriptorPool(vk.device, &dpi, NULL, &vk.descriptorPool));
    VkDescriptorPoolSize mps = {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, FRAMES + 1};
    dpi.maxSets = FRAMES + 1;
    dpi.poolSizeCount = 1;
    dpi.pPoolSizes = &mps;
    VK_CHECK(vkCreateDescriptorPool(vk.device, &dpi, NULL, &vk.moviePool));
    VkDescriptorSetAllocateInfo effect = {.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    effect.descriptorPool=vk.moviePool; effect.descriptorSetCount=1; effect.pSetLayouts=&vk.movieSetLayout;
    VK_CHECK(vkAllocateDescriptorSets(vk.device,&effect,&vk.effectSet));
    VkDescriptorPoolSize ips[2] = {
        {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, SET_BINDINGS * FRAMES * (INTERP_SETS)},
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2 * FRAMES * (INTERP_SETS)}};
    dpi.maxSets = 2 * FRAMES * (INTERP_SETS);
    dpi.poolSizeCount = 2; dpi.pPoolSizes = ips;
    VK_CHECK(vkCreateDescriptorPool(vk.device, &dpi, NULL, &vk.interpolationPool));
}

/* A frame context's set 1: its movie picture, or the 1x1 stand-in. Only
 * when no submitted work of this context is pending and its command buffer
 * has not bound the set since it began. */
static void writeMovieSet(FrameCtx* f) {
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
 * 1x1 stand-in where one is not made. Only while the device is idle. */
static void writeHiSet(FrameCtx* f) {
    VkImageView views[SET_BINDINGS - 3] = {vk.hiVramView, vk.hiWideView, vk.scratchView, vk.hiScratchView,
                                           vk.hiStashView};
    VkDescriptorImageInfo ii[SET_BINDINGS - 3];
    VkWriteDescriptorSet w[SET_BINDINGS - 3];
    for (int i = 0; i < SET_BINDINGS - 3; i++) {
        ii[i] = (VkDescriptorImageInfo){VK_NULL_HANDLE, views[i] != VK_NULL_HANDLE ? views[i] : vk.dummy32View,
                                        VK_IMAGE_LAYOUT_GENERAL};
        w[i] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w[i].dstSet = f->set;
        w[i].dstBinding = (uint32_t)(3 + i);
        w[i].descriptorCount = 1;
        w[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        w[i].pImageInfo = &ii[i];
    }
    vkUpdateDescriptorSets(vk.device, SET_BINDINGS - 3, w, 0, NULL);

}

/* Each frame context's set: VRAM, that context's span buffer, the wide target. */
static void createSet(FrameCtx* f) {
    VkDescriptorSetAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool = vk.descriptorPool;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &vk.setLayout;
    VK_CHECK(vkAllocateDescriptorSets(vk.device, &ai, &f->set));
    VkDescriptorImageInfo ii = {VK_NULL_HANDLE, vk.vramView, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorBufferInfo bi = {f->spans.buffer, 0, VK_WHOLE_SIZE};
    VkDescriptorImageInfo wi = {VK_NULL_HANDLE, vk.wideView, VK_IMAGE_LAYOUT_GENERAL};
    VkWriteDescriptorSet w[3] = {{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET},
                                 {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET},
                                 {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}};
    w[2].dstSet = f->set;
    w[2].dstBinding = 2;
    w[2].descriptorCount = 1;
    w[2].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    w[2].pImageInfo = &wi;
    w[0].dstSet = f->set;
    w[0].dstBinding = 0;
    w[0].descriptorCount = 1;
    w[0].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    w[0].pImageInfo = &ii;
    w[1].dstSet = f->set;
    w[1].dstBinding = 1;
    w[1].descriptorCount = 1;
    w[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    w[1].pBufferInfo = &bi;
    vkUpdateDescriptorSets(vk.device, 3, w, 0, NULL);
    writeHiSet(f);
    resWriteSet(f);
}

static VkPipeline createPipeline(const uint32_t* vs, size_t vsSize, const uint32_t* fs, size_t fsSize, int draw,
                                 VkFormat colorFormat) {
    /* 7: the native draw with VRAM as its colour attachment (drawTile), optional like 3;
     * 8: the wide draw with the wide target as its attachment (tileWidePass), optional like 4. */
    int attached = draw == 0 || draw == 7 || draw == 8;
    if(draw==7)draw=3;
    if(draw==8)draw=4;
    int optional = draw >= 3;
    if(optional)draw-=2;
    VkShaderModule vm = shaderModule(vs, vsSize);
    VkShaderModule fm = shaderModule(fs, fsSize);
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
    VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo ds = {.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    ds.dynamicStateCount = 2;
    ds.pDynamicStates = dyn;
    VkPipelineRenderingCreateInfo ri = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    ri.colorAttachmentCount = attached ? 1 : 0;
    ri.pColorAttachmentFormats = &colorFormat;

    VkGraphicsPipelineCreateInfo gi = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    gi.pNext = &ri;
    gi.stageCount = 2;
    gi.pStages = stages;
    gi.pVertexInputState = &vi;
    gi.pInputAssemblyState = &ia;
    gi.pViewportState = &vp;
    gi.pRasterizationState = &rs;
    gi.pMultisampleState = &ms;
    gi.pColorBlendState = &cb;
    gi.pDynamicState = &ds;
    gi.layout = vk.pipelineLayout;
    VkPipeline p = VK_NULL_HANDLE;
    VkResult result=vkCreateGraphicsPipelines(vk.device,VK_NULL_HANDLE,1,&gi,NULL,&p);
    if(!optional) { VK_CHECK(result); }
    else if(result!=VK_SUCCESS) {
        if(p!=VK_NULL_HANDLE)vkDestroyPipeline(vk.device,p,NULL);
        p=VK_NULL_HANDLE;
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
static VkPipeline makeHiPipeline(const uint32_t* vs, size_t vsSize, const uint32_t* fs, size_t fsSize, int vertices,
                                int depth, VkBool32 unitScale, VkSampleCountFlagBits samples) {
    /* 5: optional like 3, with the copy (R32_UINT) as its colour attachment (tileHiPass);
     * 6: the same with the scene's depth plane (R32_UINT) as a second one (tileHiDepthPass). */
    int attached = vertices == 5 ? 1 : vertices == 6 ? 2 : 0;
    if(attached)vertices=3;
    int optional = vertices >= 3;
    if(optional)vertices-=2;
    VkShaderModule vm = shaderModule(vs, vsSize);
    VkShaderModule fm = shaderModule(fs, fsSize);
    VkPipelineShaderStageCreateInfo stages[2] = {{.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO},
                                                 {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vm;
    stages[0].pName = "main";
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fm;
    stages[1].pName = "main";
    VkSpecializationMapEntry unitEntry = {0, 0, sizeof(unitScale)};
    VkSpecializationInfo unitSpec = {1, &unitEntry, sizeof(unitScale), &unitScale};
    uint32_t sampleCount = (uint32_t)samples;
    VkSpecializationMapEntry sampleEntry = {1, 0, sizeof(sampleCount)};
    VkSpecializationInfo sampleSpec = {1, &sampleEntry, sizeof(sampleCount), &sampleCount};
    if (unitScale) stages[1].pSpecializationInfo = &unitSpec;
    if (samples > VK_SAMPLE_COUNT_1_BIT) stages[1].pSpecializationInfo = &sampleSpec;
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
    VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo ds = {.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    ds.dynamicStateCount = 2;
    ds.pDynamicStates = dyn;
    VkFormat colorFormats[2] = {VK_FORMAT_R32_UINT, VK_FORMAT_R32_UINT};
    VkPipelineRenderingCreateInfo ri = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    ri.colorAttachmentCount = (uint32_t)attached;
    ri.pColorAttachmentFormats = colorFormats;
    VkGraphicsPipelineCreateInfo gi = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    gi.pNext = &ri;
    gi.stageCount = 2;
    gi.pStages = stages;
    gi.pVertexInputState = &vi;
    gi.pInputAssemblyState = &ia;
    gi.pViewportState = &vp;
    gi.pRasterizationState = &rs;
    gi.pMultisampleState = &ms;
    gi.pColorBlendState = &cb;
    gi.pDynamicState = &ds;
    gi.layout = vk.hiLayout;
    VkPipeline p = VK_NULL_HANDLE;
    VkResult result=vkCreateGraphicsPipelines(vk.device,VK_NULL_HANDLE,1,&gi,NULL,&p);
    if(!optional) { VK_CHECK(result); }
    else if(result!=VK_SUCCESS) {
        if(p!=VK_NULL_HANDLE)vkDestroyPipeline(vk.device,p,NULL);
        p=VK_NULL_HANDLE;
    }
    vkDestroyShaderModule(vk.device, vm, NULL);
    vkDestroyShaderModule(vk.device, fm, NULL);
    return p;
}
static VkPipeline createHiPipelineDepth(const uint32_t* vs, size_t vsSize, const uint32_t* fs, size_t fsSize,
                                        int vertices, int depth) {
    return makeHiPipeline(vs, vsSize, fs, fsSize, vertices, depth, VK_FALSE, VK_SAMPLE_COUNT_1_BIT);
}

static VkPipeline createHiPipeline(const uint32_t* vs, size_t vsSize, const uint32_t* fs, size_t fsSize, int vertices) {
    return createHiPipelineDepth(vs, vsSize, fs, fsSize, vertices, hiPipelineDepth);
}

/* ---- swapchain ---------------------------------------------------------------- */

static void destroySwapchainViews(void) {
    for (uint32_t i = 0; i < vk.swapchainImageCount; i++) {
        vkDestroyImageView(vk.device, vk.swapchainViews[i], NULL);
        vkDestroySemaphore(vk.device, vk.presented[i], NULL);
    }
    vk.swapchainImageCount = 0;
}

/* port/src/system/displaylock.c (weak: the GPU tests have no system layer):
 * the vblank locked to the display presents FIFO. */
extern int displayLockFifo(void) __attribute__((weak));

/* displaylock.c turned the lock on or off: a new swapchain at the next picture. */
void gvkPresentModeChanged(void) {
    vk.swapchainStale = 1;
}

static int bufferedPresentation(void);
static VkPresentModeKHR choosePresentMode(void) {
    VkPresentModeKHR modes[8];
    uint32_t n = 8;
    vkGetPhysicalDeviceSurfacePresentModesKHR(vk.physical, vk.surface, &n, modes);
    static int logged;
    if (!logged) {
        logged = 1;
        char list[128] = "";
        for (uint32_t i = 0; i < n; i++) {
            static const char* const names[] = {"immediate", "mailbox", "fifo", "fifo-relaxed"};
            size_t len = strlen(list);
            snprintf(list + len, sizeof(list) - len, "%s%s", i ? " " : "",
                     modes[i] < 4 ? names[modes[i]] : "other");
        }
        gpuLog("vulkan: present modes: %s", list);
    }
    if (bufferedPresentation() || envFlag("XG_VK_FIFO") || (displayLockFifo != NULL && displayLockFifo())) {
        return VK_PRESENT_MODE_FIFO_KHR;
    }
    /* Mailbox lets the game's clock pace the frames without tearing.
     * Use FIFO when Mailbox is unavailable to keep scanout synchronized. */
    for (uint32_t i = 0; i < n; i++) {
        if (modes[i] == VK_PRESENT_MODE_MAILBOX_KHR) {
            return VK_PRESENT_MODE_MAILBOX_KHR;
        }
    }
    return VK_PRESENT_MODE_FIFO_KHR;
}

static const char* resultName(int r) {
    switch (r) {
    case PRESENT_NOT_TRIED:
        return "-";
    case VK_SUCCESS:
        return "ok";
    case VK_NOT_READY:
        return "not-ready";
    case VK_TIMEOUT:
        return "timeout";
    case VK_SUBOPTIMAL_KHR:
        return "suboptimal";
    case VK_ERROR_OUT_OF_DATE_KHR:
        return "out-of-date";
    case VK_ERROR_SURFACE_LOST_KHR:
        return "surface-lost";
    case VK_ERROR_DEVICE_LOST:
        return "device-lost";
    case VK_ERROR_OUT_OF_HOST_MEMORY:
        return "out-of-host-memory";
    case VK_ERROR_OUT_OF_DEVICE_MEMORY:
        return "out-of-device-memory";
    case VK_ERROR_FULL_SCREEN_EXCLUSIVE_MODE_LOST_EXT:
        return "fullscreen-exclusive-lost";
    default:
        return "error";
    }
}

/* A failure the present path recovers from by itself: said once per call and
 * result, not at every vblank. */
static void presentFailed(const char* call, int r) {
    static struct {
        const char* call;
        int r;
    } seen[16];
    static int seenCount;
    for (int i = 0; i < seenCount; i++) {
        if (seen[i].call == call && seen[i].r == r) {
            return;
        }
    }
    if (seenCount < 16) {
        seen[seenCount].call = call;
        seen[seenCount].r = r;
        seenCount++;
    }
    gpuLog("vulkan: %s: %s (%d); making the swapchain again", call, resultName(r), r);
}

/* Some WSI drivers wait inside QueuePresent even in MAILBOX mode. Keep
 * that wait off the game/recording thread. The present queue is owned
 * exclusively by this worker. Only final-picture copy jobs run here: the
 * worker then makes every acquire and present of the swapchain, which the
 * spec requires to be host-synchronised, and the game thread drains it
 * before touching the swapchain itself (acquireImage, recreation, timing
 * queries). A direct picture is acquired by the game thread, so it is also
 * presented there, as with Speedup off. Every resource lifetime change
 * drains jobs. */
typedef struct PresentCopy PresentCopy;
static VkResult presentCopyWorker(PresentCopy*,VkSwapchainKHR,uint32_t*,uint64_t);
typedef struct {
    VkSwapchainKHR swapchain;
    uint32_t image;
    VkResult result;
    uint64_t timing;PresentCopy* copy;
} PresentJob;
static struct {
    SDL_Mutex* lock;
    SDL_Condition* changed;
    SDL_Thread* thread;
    PresentJob jobs[MAX_SWAPCHAIN_IMAGES];
    uint64_t queued, started, done, collected;
    int stop, disabled, lost;
} asyncPresent;

static int presentWorker(void* unused) {
    (void)unused;
    SDL_LockMutex(asyncPresent.lock);
    for (;;) {
        while(asyncPresent.started==asyncPresent.queued && !asyncPresent.stop)
            SDL_WaitCondition(asyncPresent.changed,asyncPresent.lock);
        if(asyncPresent.started==asyncPresent.queued && asyncPresent.stop)break;
        unsigned slot=(unsigned)(asyncPresent.started++%MAX_SWAPCHAIN_IMAGES);
        PresentJob job=asyncPresent.jobs[slot];
        SDL_UnlockMutex(asyncPresent.lock);
        VkResult result=presentCopyWorker(job.copy,job.swapchain,&job.image,job.timing);
        timingCollect(); /* the swapchain is this thread's until the job is done */
        SDL_LockMutex(asyncPresent.lock);
        asyncPresent.jobs[slot].result=result;asyncPresent.jobs[slot].image=job.image;++asyncPresent.done;
        SDL_BroadcastCondition(asyncPresent.changed);
    }
    SDL_UnlockMutex(asyncPresent.lock);return 0;
}
static void presentResult(VkResult result,uint32_t image) {
    if(result==VK_TIMEOUT || result==VK_NOT_READY) {
        /* The copy path's acquire found no free image: skip this picture,
         * as acquireImage does, rather than remake a working swapchain.
         * The stall guard still sees it (presentPicture). */
        vk.lastAcquire=result;vk.framesSkipped++;vk.copySkipped=1;vk.held.valid=0;
        return;
    }
    vk.copySkipped=0;
    vk.lastPresent=result;vk.lastImage=image;
    if(result==VK_SUCCESS || result==VK_SUBOPTIMAL_KHR)++vk.framesShown;
    if(result==VK_ERROR_SURFACE_LOST_KHR)asyncPresent.lost=1;
    else if(result!=VK_SUCCESS) {
        vk.swapchainStale=1;
        if(result!=VK_ERROR_OUT_OF_DATE_KHR && result!=VK_SUBOPTIMAL_KHR)
            presentFailed("vkQueuePresentKHR",result);
    }
    if(result!=VK_SUCCESS && result!=VK_SUBOPTIMAL_KHR)vk.held.valid=0;
}
static void presentCollect(void) {
    if(!asyncPresent.thread) { timingCollect();return; }
    int idle=0;
    for (;;) {
        SDL_LockMutex(asyncPresent.lock);
        if(asyncPresent.collected==asyncPresent.done) {
            idle=asyncPresent.done==asyncPresent.queued;SDL_UnlockMutex(asyncPresent.lock);break;
        }
        PresentJob job=asyncPresent.jobs[asyncPresent.collected++%MAX_SWAPCHAIN_IMAGES];
        SDL_UnlockMutex(asyncPresent.lock);presentResult(job.result,job.image);
    }
    /* Only this thread queues jobs: an idle worker stays idle until then. */
    if(idle)timingCollect();
}
static void presentDrain(void) {
    if(!asyncPresent.thread)return;
    SDL_LockMutex(asyncPresent.lock);
    while(asyncPresent.done!=asyncPresent.queued)SDL_WaitCondition(asyncPresent.changed,asyncPresent.lock);
    SDL_UnlockMutex(asyncPresent.lock);presentCollect();
}
static int presentEnqueue(uint64_t timing,PresentCopy* copy) {
    if(!copy || !vk.presentQueue || !hostPresent.realtime || !speedupEnabled() ||
        vk.env.presentSync || asyncPresent.disabled)return 0;
    if(!asyncPresent.thread) {
        asyncPresent.lock=SDL_CreateMutex();asyncPresent.changed=SDL_CreateCondition();
        if(asyncPresent.lock && asyncPresent.changed)
            asyncPresent.thread=hostThreadCreate(presentWorker,"Vulkan present",NULL);
        if(!asyncPresent.thread) {
            SDL_DestroyCondition(asyncPresent.changed);SDL_DestroyMutex(asyncPresent.lock);
            asyncPresent.lock=NULL;asyncPresent.changed=NULL;asyncPresent.disabled=1;
            gpuWarnOnce("present-thread","vulkan: presentation worker unavailable; using synchronous presentation");return 0;
        }
    }
    presentCollect();SDL_LockMutex(asyncPresent.lock);
    while(asyncPresent.queued-asyncPresent.collected>=MAX_SWAPCHAIN_IMAGES) {
        SDL_UnlockMutex(asyncPresent.lock);presentDrain();SDL_LockMutex(asyncPresent.lock);
    }
    asyncPresent.jobs[asyncPresent.queued++%MAX_SWAPCHAIN_IMAGES]=(PresentJob){vk.swapchain,0,VK_NOT_READY,timing,copy};
    SDL_SignalCondition(asyncPresent.changed);SDL_UnlockMutex(asyncPresent.lock);return 1;
}
static void presentShutdown(void) {
    if(asyncPresent.thread) {
        presentDrain();SDL_LockMutex(asyncPresent.lock);asyncPresent.stop=1;
        SDL_SignalCondition(asyncPresent.changed);SDL_UnlockMutex(asyncPresent.lock);
        SDL_WaitThread(asyncPresent.thread,NULL);
        SDL_DestroyCondition(asyncPresent.changed);SDL_DestroyMutex(asyncPresent.lock);
    }
    memset(&asyncPresent,0,sizeof(asyncPresent));
}

/* The primary queue renders a complete final picture without waiting for
 * an acquired display image. A separate queue waits and copies that picture
 * byte-for-byte into the swapchain. Each slot owns its semaphores and image
 * until its copy fence completes; none of those waits owns a game context. */
struct PresentCopy {
    VkImage image;VkDeviceMemory memory;VkImageView view;
    VkSemaphore acquired, rendered;VkCommandBuffer cmd;VkFence fence;
    int w,h,submitted;VkFormat format;uint64_t ticket;HostBuffer samples;size_t sampleBytes;
};
#define PRESENT_COPY_SLOTS 4
static struct { VkCommandPool pool;PresentCopy slots[PRESENT_COPY_SLOTS];int disabled,limit; } copyPresent;
static void destroyImage(VkImage*,VkDeviceMemory*,VkImageView*);
static int presentCopyWanted(void) {
    return vk.copyPresent && vk.presentQueue && !asyncPresent.disabled && !vk.env.presentSync && vk.swapchain && vk.surface && !vk.surfaceLost && hostPresent.realtime && speedupEnabled() && !copyPresent.disabled &&
        !vk.env.directPresent;
}
static int bufferedPresentation(void) {
    return vk.copyPresent && vk.presentQueue && hostPresent.realtime && speedupEnabled() && interpolationEnabled() &&
        presentationRate()>0 && !asyncPresent.disabled && !copyPresent.disabled && !vk.env.presentSync && !vk.env.directPresent;
}
static PresentCopy* presentCopySlot(void) {
    if(!presentCopyWanted())return NULL;
    if(!copyPresent.pool) {
        VkCommandPoolCreateInfo pool={.sType=VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
            .flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,.queueFamilyIndex=vk.copyFamily};
        VK_CHECK(vkCreateCommandPool(vk.device,&pool,NULL,&copyPresent.pool));
        VkCommandBuffer commands[PRESENT_COPY_SLOTS];
        VkCommandBufferAllocateInfo alloc={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,.commandPool=copyPresent.pool,
            .level=VK_COMMAND_BUFFER_LEVEL_PRIMARY,.commandBufferCount=PRESENT_COPY_SLOTS};
        VK_CHECK(vkAllocateCommandBuffers(vk.device,&alloc,commands));
        for(unsigned i=0;i<PRESENT_COPY_SLOTS;i++) {
            PresentCopy* p=&copyPresent.slots[i];p->cmd=commands[i];
            VkFenceCreateInfo fence={.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,.flags=VK_FENCE_CREATE_SIGNALED_BIT};
            VK_CHECK(vkCreateFence(vk.device,&fence,NULL,&p->fence));
            VkSemaphoreCreateInfo sem={.sType=VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
            VK_CHECK(vkCreateSemaphore(vk.device,&sem,NULL,&p->acquired));VK_CHECK(vkCreateSemaphore(vk.device,&sem,NULL,&p->rendered));
        }
    }
    for(unsigned i=0;i<(unsigned)(copyPresent.limit?copyPresent.limit:PRESENT_COPY_SLOTS);i++) {
        PresentCopy* p=&copyPresent.slots[i];
        if(p->ticket && asyncPresent.collected<p->ticket)continue;
        if(p->submitted && vkGetFenceStatus(vk.device,p->fence)!=VK_SUCCESS)continue;
        p->submitted=0;
        return p;
    }
    return NULL;
}
static int presentCopyImage(PresentCopy* p,int w,int h) {
    if(p->image && p->w==w && p->h==h && p->format==vk.swapchainFormat)return 1;
    destroyImage(&p->image,&p->memory,&p->view);
    VkImageCreateInfo image={.sType=VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,.imageType=VK_IMAGE_TYPE_2D,
        .format=vk.swapchainFormat,.extent={w,h,1},.mipLevels=1,.arrayLayers=1,.samples=VK_SAMPLE_COUNT_1_BIT,
        .tiling=VK_IMAGE_TILING_OPTIMAL,.usage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
        .sharingMode=VK_SHARING_MODE_EXCLUSIVE,.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED};
    uint32_t families[2]={vk.queueFamily,vk.copyFamily};
    if(vk.queueFamily!=vk.copyFamily) { image.sharingMode=VK_SHARING_MODE_CONCURRENT;image.queueFamilyIndexCount=2;image.pQueueFamilyIndices=families; }
    const char* fault=getenv("XG_TEST_PRESENT_COPY_ALLOC_FAIL");
    int failAt=fault?atoi(fault):0;
    if((failAt>0 && p-copyPresent.slots>=failAt-1) || vkCreateImage(vk.device,&image,NULL,&p->image)!=VK_SUCCESS)goto failed;
    VkMemoryRequirements req;vkGetImageMemoryRequirements(vk.device,p->image,&req);
    VkMemoryAllocateInfo alloc={.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,.allocationSize=req.size,
        .memoryTypeIndex=findMemory(req.memoryTypeBits,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,0)};
    if(vkAllocateMemory(vk.device,&alloc,NULL,&p->memory)!=VK_SUCCESS)goto failed;
    if(vkBindImageMemory(vk.device,p->image,p->memory,0)!=VK_SUCCESS)goto failed;
    VkImageViewCreateInfo view={.sType=VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,.image=p->image,
        .viewType=VK_IMAGE_VIEW_TYPE_2D,.format=vk.swapchainFormat,.subresourceRange=colorRange};
    if(vkCreateImageView(vk.device,&view,NULL,&p->view)!=VK_SUCCESS)goto failed;
    p->w=w;p->h=h;p->format=vk.swapchainFormat;
    destroyHostBuffer(&p->samples);p->sampleBytes=0;
    if(timingEnabled) {
        p->sampleBytes=(size_t)w*16*(h<2?h:2)*4;
        createHostBuffer(&p->samples,p->sampleBytes,VK_BUFFER_USAGE_TRANSFER_DST_BIT,1);
    }
    return 1;
failed:
    destroyImage(&p->image,&p->memory,&p->view);
    int prefix=(int)(p-copyPresent.slots);
    if(prefix>0 && copyPresent.slots[0].image && copyPresent.slots[0].w==w && copyPresent.slots[0].h==h &&
        copyPresent.slots[0].format==vk.swapchainFormat) {
        copyPresent.limit=prefix;
        gpuWarnOnce("present-copy-limit","vulkan: using %d buffered pictures under graphics-memory pressure",prefix);
        return -1;
    }
    /* No picture of this size fits. Retire the old pool before taking the
     * direct path; disabled buffering must not retain its device images. */
    presentDrain();VK_CHECK(vkDeviceWaitIdle(vk.device));
    for(unsigned i=0;i<PRESENT_COPY_SLOTS;i++) {
        PresentCopy* slot=&copyPresent.slots[i];destroyImage(&slot->image,&slot->memory,&slot->view);
        destroyHostBuffer(&slot->samples);slot->sampleBytes=0;
    }
    copyPresent.disabled=1;
    gpuWarnOnce("present-copy-memory","vulkan: final-picture buffering unavailable; using direct presentation");return 0;
}
static void presentCopySubmit(PresentCopy* p,uint32_t index) {
    VK_CHECK(vkResetCommandBuffer(p->cmd,0));
    VkCommandBufferBeginInfo begin={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    VK_CHECK(vkBeginCommandBuffer(p->cmd,&begin));
    imageBarrier(p->cmd,vk.swapchainImages[index],VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,0,VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,VK_ACCESS_2_TRANSFER_WRITE_BIT);
    VkImageCopy region={.srcSubresource=colorLayers,.dstSubresource=colorLayers,.extent={p->w,p->h,1}};
    vkCmdCopyImage(p->cmd,p->image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,vk.swapchainImages[index],
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&region);
    imageBarrier(p->cmd,vk.swapchainImages[index],VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
        VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,VK_ACCESS_2_TRANSFER_WRITE_BIT,VK_PIPELINE_STAGE_2_NONE,0);
    if(p->samples.buffer) {
        VkBufferImageCopy regions[16];int rows=p->h<2?p->h:2;
        for(int i=0;i<16;i++)regions[i]=(VkBufferImageCopy){.bufferOffset=(VkDeviceSize)i*p->w*rows*4,
            .imageSubresource=colorLayers,.imageOffset={0,(p->h-rows)*(i+1)/17,0},.imageExtent={p->w,rows,1}};
        vkCmdCopyImageToBuffer(p->cmd,p->image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,p->samples.buffer,16,regions);
        hostReadBarrier(p->cmd);
    }
    VK_CHECK(vkEndCommandBuffer(p->cmd));VK_CHECK(vkResetFences(vk.device,1,&p->fence));
    VkSemaphore waits[2]={p->acquired,p->rendered};
    VkPipelineStageFlags stages[2]={VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT};
    VkSubmitInfo submit={.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,.waitSemaphoreCount=2,.pWaitSemaphores=waits,
        .pWaitDstStageMask=stages,.commandBufferCount=1,.pCommandBuffers=&p->cmd,
        .signalSemaphoreCount=1,.pSignalSemaphores=&vk.presented[index]};
    VK_CHECK(vkQueueSubmit(vk.copyQueue,1,&submit,p->fence));p->submitted=1;
}
static VkResult presentCopyWorker(PresentCopy* p,VkSwapchainKHR swapchain,uint32_t* index,uint64_t timing) {
    VkResult r=vkAcquireNextImageKHR(vk.device,swapchain,UINT64_C(50000000),p->acquired,VK_NULL_HANDLE,index);
    if(r==VK_SUCCESS || r==VK_SUBOPTIMAL_KHR) {
        presentCopySubmit(p,*index);
        /* Present only once the picture and its copy are complete. The
         * binary semaphore still provides device visibility, but its wait
         * cannot occupy the present queue ahead of the rendering that must
         * signal it. */
        VkResult ready=vkWaitForFences(vk.device,1,&p->fence,VK_TRUE,UINT64_MAX);
        if(ready!=VK_SUCCESS)return ready;
#if defined(VK_EXT_present_timing) && defined(VK_KHR_present_id2) && !defined(XG_TEST_NO_PRESENT_TIMING)
        if(timing && p->samples.map) {
            uint64_t hash=UINT64_C(14695981039346656037);
            for(size_t i=0;i<p->sampleBytes;i++){hash^=p->samples.map[i];hash*=UINT64_C(1099511628211);}
            __atomic_store_n(&timingMeta[timing%4096].hash,hash,__ATOMIC_RELEASE);
        }
#endif
        VkPresentInfoKHR info={.sType=VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,.waitSemaphoreCount=1,
            .pWaitSemaphores=&vk.presented[*index],.swapchainCount=1,.pSwapchains=&swapchain,.pImageIndices=index};
        VkResult result=timingPresent(vk.presentQueue,&info,timing);
        return result==VK_SUCCESS && r==VK_SUBOPTIMAL_KHR?r:result;
    }
    VK_CHECK(vkResetFences(vk.device,1,&p->fence));
    VkPipelineStageFlags stage=VK_PIPELINE_STAGE_TRANSFER_BIT;
    VkSubmitInfo wait={.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,.waitSemaphoreCount=1,.pWaitSemaphores=&p->rendered,.pWaitDstStageMask=&stage};
    VkResult consume=vkQueueSubmit(vk.copyQueue,1,&wait,p->fence);
    return consume==VK_SUCCESS?r:consume;
}
static void presentCopyShutdown(void) {
    for(unsigned i=0;i<PRESENT_COPY_SLOTS;i++) {
        PresentCopy* p=&copyPresent.slots[i];destroyImage(&p->image,&p->memory,&p->view);destroyHostBuffer(&p->samples);
        if(p->fence)vkDestroyFence(vk.device,p->fence,NULL);
        if(p->acquired)vkDestroySemaphore(vk.device,p->acquired,NULL);
        if(p->rendered)vkDestroySemaphore(vk.device,p->rendered,NULL);
    }
    if(copyPresent.pool)vkDestroyCommandPool(vk.device,copyPresent.pool,NULL);
    memset(&copyPresent,0,sizeof(copyPresent));
}

static void destroySwapchain(void) {
    destroySwapchainViews();
    if (vk.swapchain != VK_NULL_HANDLE) {
        vkDestroySwapchainKHR(vk.device, vk.swapchain, NULL);
        vk.swapchain = VK_NULL_HANDLE;
    }
}

/* VK_ERROR_SURFACE_LOST_KHR: the window's surface is gone; a new one (and a
 * swapchain) is made at the next retry time. */
static void loseSurface(const char* call) {
    presentFailed(call, VK_ERROR_SURFACE_LOST_KHR);
    presentDrain();
    vkDeviceWaitIdle(vk.device);
    for (int i = 0; i < FRAMES; i++) {
        vk.frames[i].submitted = 0;
    }
    destroySwapchain();
    if (vk.surface != VK_NULL_HANDLE) {
        vkDestroySurfaceKHR(vk.instance, vk.surface, NULL);
        vk.surface = VK_NULL_HANDLE;
    }
    vk.surfaceLost = 1;
    vk.swapchainRetryNs = SDL_GetTicksNS() + 250000000ull;
}

static int remakeSurface(void) {
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkBool32 ok = VK_FALSE;
    if (!SDL_Vulkan_CreateSurface(vk.window, vk.instance, NULL, &surface)) {
        gpuWarnOnce("surface", "vulkan: no window surface (%s); retrying each second", SDL_GetError());
        vk.swapchainRetryNs = SDL_GetTicksNS() + 1000000000ull;
        return 0;
    }
    vkGetPhysicalDeviceSurfaceSupportKHR(vk.physical, vk.queueFamily, surface, &ok);
    if (!ok) {
        gpuWarnOnce("surface support", "vulkan: the new window surface cannot be presented to; retrying each second");
        vkDestroySurfaceKHR(vk.instance, surface, NULL);
        vk.swapchainRetryNs = SDL_GetTicksNS() + 1000000000ull;
        return 0;
    }
    vk.surface = surface;
    vk.surfaceLost = 0;
    vk.swapchainStale = 1;
    return 1;
}

static int quarterOf(VkSurfaceTransformFlagBitsKHR t);         /* pre-rotation, below */
static void ensureRotation(int w, int h, VkFormat format);
static void ensureHdrPipeline(void);

/* Linear scRGB encodes 80 nits as 1. The desktop's white and headroom
 * describe the display limit. The player chooses the game's paper white. */
static float hdrGameWhite(void) {
    return fminf(gpuHdrPaperWhite() / 80.0f, vk.hdrWhiteLevel * vk.hdrHeadroom);
}

static void checkHdrOutput(void) {
    vk.hdrPropertiesDirty = 0;
    if (!vk.window || !vk.extendedColorSpace) return;
    const int requested = gpuHdrRequested();
    SDL_PropertiesID props = SDL_GetWindowProperties(vk.window);
    SDL_DisplayID display = SDL_GetDisplayForWindow(vk.window);
    float whiteLevel = SDL_GetFloatProperty(props, SDL_PROP_WINDOW_SDR_WHITE_LEVEL_FLOAT, 1.0f);
    float headroom = SDL_GetFloatProperty(props, SDL_PROP_WINDOW_HDR_HEADROOM_FLOAT, 1.0f);
    int ready = SDL_GetBooleanProperty(props, SDL_PROP_WINDOW_HDR_ENABLED_BOOLEAN, false) &&
                isfinite(whiteLevel) && whiteLevel > 0.0f;
    if (display != vk.hdrDisplay || ready != vk.hdrDisplayReady || requested != vk.hdrRequested) {
        if (requested || vk.hdrRequested) vk.swapchainStale = 1;
        vk.hdrRejected = 0;
    }
    if (!ready) whiteLevel = 1.0f;
    if (!ready || !isfinite(headroom) || headroom < 1.0f) headroom = 1.0f;
    if (vk.hdrActive && (whiteLevel != vk.hdrWhiteLevel || headroom != vk.hdrHeadroom)) vk.held.valid = 0;
    vk.hdrDisplay = display;
    vk.hdrRequested = requested;
    vk.hdrDisplayReady = ready;
    vk.hdrWhiteLevel = whiteLevel;
    vk.hdrHeadroom = headroom;
}

static int createSwapchain(void) {
    checkHdrOutput();
    VkSurfaceCapabilitiesKHR caps;
    VkResult cr = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(vk.physical, vk.surface, &caps);
    if (cr == VK_ERROR_SURFACE_LOST_KHR) {
        loseSurface("vkGetPhysicalDeviceSurfaceCapabilitiesKHR");
        return 0;
    }
    if (cr != VK_SUCCESS) {
        gpuWarnOnce("caps", "vulkan: vkGetPhysicalDeviceSurfaceCapabilitiesKHR failed (%d); retrying each second", (int)cr);
        destroySwapchain();
        vk.swapchainRetryNs = SDL_GetTicksNS() + 1000000000ull;
        return 0;
    }
    VkExtent2D extent = caps.currentExtent;
    SDL_GetWindowSizeInPixels(vk.window, &vk.windowW, &vk.windowH);
    if (extent.width == 0xFFFFFFFFu) {
        extent.width = (uint32_t)vk.windowW;
        extent.height = (uint32_t)vk.windowH;
    }
    if (extent.width == 0 || extent.height == 0) {
        /* Minimised: no swapchain until the window has a size again. */
        destroySwapchain();
        vk.swapchainRetryNs = SDL_GetTicksNS() + 250000000ull;
        return 0;
    }
    /* Pre-rotation (ensureRotation): the images in the display's own orientation. The
     * window's size is the player's view; the display's is that turned (Android reports
     * currentExtent in either: the window decides). */
    vk.rotate = vk.rotateForced >= 0 ? vk.rotateForced : quarterOf(caps.currentTransform);
    if (vk.rotate & 1) {
        uint32_t viewW = vk.windowW > 0 ? (uint32_t)vk.windowW : extent.width;
        uint32_t viewH = vk.windowH > 0 ? (uint32_t)vk.windowH : extent.height;
        VkExtent2D turned = {viewH, viewW};
        if (turned.width < caps.minImageExtent.width || turned.width > caps.maxImageExtent.width ||
            turned.height < caps.minImageExtent.height || turned.height > caps.maxImageExtent.height) {
            gpuWarnOnce("rotate", "vulkan: the surface takes no %ux%u images: no pre-rotation", turned.width,
                        turned.height);
            vk.rotate = vk.rotateForced >= 0 ? 0 : vk.rotate; /* the display's own turn stays the compositor's */
        }
        if (vk.rotate & 1) extent = turned;
    }
    uint32_t n = 0;
    VkResult fr = vkGetPhysicalDeviceSurfaceFormatsKHR(vk.physical, vk.surface, &n, NULL);
    VkSurfaceFormatKHR* formats = fr == VK_SUCCESS && n ? calloc(n, sizeof(*formats)) : NULL;
    if (formats) fr = vkGetPhysicalDeviceSurfaceFormatsKHR(vk.physical, vk.surface, &n, formats);
    if (fr == VK_ERROR_SURFACE_LOST_KHR) {
        free(formats);
        loseSurface("vkGetPhysicalDeviceSurfaceFormatsKHR");
        return 0;
    }
    if (!formats || !n || (fr != VK_SUCCESS && fr != VK_INCOMPLETE)) {
        free(formats);
        gpuWarnOnce("surface formats", "vulkan: no window surface formats; retrying each second");
        destroySwapchain();
        vk.swapchainRetryNs = SDL_GetTicksNS() + 1000000000ull;
        return 0;
    }
    VkSurfaceFormatKHR sdr = formats[0];
    vk.hdrFormatAvailable = 0;
    for (uint32_t i = 0; i < n; i++) {
        if (formats[i].format == VK_FORMAT_R16G16B16A16_SFLOAT &&
            formats[i].colorSpace == VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT) {
            vk.hdrFormatAvailable = 1;
        }
    }
    for (uint32_t i = 0; i < n; i++) {
        /* The existing picture and UI are composed in SDR UNORM. */
        if (formats[i].colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR &&
            (formats[i].format == VK_FORMAT_B8G8R8A8_UNORM || formats[i].format == VK_FORMAT_R8G8B8A8_UNORM)) {
            sdr = formats[i];
            break;
        }
    }
    if (sdr.format == VK_FORMAT_UNDEFINED) sdr.format = VK_FORMAT_B8G8R8A8_UNORM;
    free(formats);
    int hdr = vk.hdrFormatAvailable && vk.hdrRequested && vk.hdrDisplayReady && !vk.hdrRejected;
    VkSurfaceFormatKHR format = hdr ? (VkSurfaceFormatKHR){VK_FORMAT_R16G16B16A16_SFLOAT,
                                                          VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT} : sdr;

    uint32_t images = caps.minImageCount + 1;
    if (images < 3) {
        images = 3;
    }
    if (caps.maxImageCount != 0 && images > caps.maxImageCount) {
        images = caps.maxImageCount;
    }
    VkSwapchainCreateInfoKHR si = {.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    si.surface = vk.surface;
#if defined(VK_EXT_present_timing) && defined(VK_KHR_present_id2) && !defined(XG_TEST_NO_PRESENT_TIMING)
    if(timingEnabled) {
        VkSurfaceCapabilitiesPresentId2KHR idCaps={.sType=VK_STRUCTURE_TYPE_SURFACE_CAPABILITIES_PRESENT_ID_2_KHR};
        VkPresentTimingSurfaceCapabilitiesEXT tc={.sType=VK_STRUCTURE_TYPE_PRESENT_TIMING_SURFACE_CAPABILITIES_EXT,.pNext=&idCaps};
        VkSurfaceCapabilities2KHR caps2={.sType=VK_STRUCTURE_TYPE_SURFACE_CAPABILITIES_2_KHR,.pNext=&tc};
        VkPhysicalDeviceSurfaceInfo2KHR surface={.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SURFACE_INFO_2_KHR,.surface=vk.surface};
        if(timingCapabilities(vk.physical,&surface,&caps2)==VK_SUCCESS && tc.presentTimingSupported && idCaps.presentId2Supported) {
            timingStages=tc.presentStageQueries&(VK_PRESENT_STAGE_QUEUE_OPERATIONS_END_BIT_EXT|VK_PRESENT_STAGE_IMAGE_FIRST_PIXEL_OUT_BIT_EXT);
            si.flags|=VK_SWAPCHAIN_CREATE_PRESENT_TIMING_BIT_EXT|VK_SWAPCHAIN_CREATE_PRESENT_ID_2_BIT_KHR;
        } else timingEnabled=0;
    }
#endif
    si.minImageCount = images;
    si.imageFormat = format.format;
    si.imageColorSpace = format.colorSpace;
    si.imageExtent = extent;
    si.imageArrayLayers = 1;
    si.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    vk.copyPresent=vk.copyQueue && (caps.supportedUsageFlags&VK_IMAGE_USAGE_TRANSFER_DST_BIT) && !vk.rotate;
    if(vk.copyPresent)si.imageUsage|=VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    si.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    uint32_t sharingFamilies[2]={vk.queueFamily,vk.copyFamily};
    if(vk.copyPresent && vk.queueFamily!=vk.copyFamily) {
        si.imageSharingMode=VK_SHARING_MODE_CONCURRENT;si.queueFamilyIndexCount=2;si.pQueueFamilyIndices=sharingFamilies;
    }
    si.preTransform = caps.currentTransform;
    si.compositeAlpha = (caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR)
                            ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR
                            : (VkCompositeAlphaFlagBitsKHR)(caps.supportedCompositeAlpha & -caps.supportedCompositeAlpha);
    si.presentMode = choosePresentMode();
    vk.bufferedMode=bufferedPresentation();
    si.clipped = VK_TRUE;
    si.oldSwapchain = vk.swapchain;
    VkSwapchainKHR swapchain;
    VkResult r = vkCreateSwapchainKHR(vk.device, &si, NULL, &swapchain);
    destroySwapchain();
    if (hdr && r != VK_SUCCESS && r != VK_ERROR_SURFACE_LOST_KHR && r != VK_ERROR_DEVICE_LOST) {
        gpuWarnOnce("hdr swapchain", "vulkan: HDR swapchain rejected (%d); falling back to SDR", (int)r);
        hdr = 0;
        vk.hdrRejected = 1;
        format = sdr;
        si.imageFormat = sdr.format;
        si.imageColorSpace = sdr.colorSpace;
        si.oldSwapchain = VK_NULL_HANDLE;
        r = vkCreateSwapchainKHR(vk.device, &si, NULL, &swapchain);
    }
    if (r == VK_ERROR_SURFACE_LOST_KHR) {
        loseSurface("vkCreateSwapchainKHR");
        return 0;
    }
    if (r != VK_SUCCESS) {
        gpuWarnOnce("swapchain", "vulkan: vkCreateSwapchainKHR failed (%d); not presenting, retrying each second", (int)r);
        vk.swapchainRetryNs = SDL_GetTicksNS() + 1000000000ull;
        return 0;
    }
    vk.swapchain = swapchain;
#if defined(VK_EXT_present_timing) && defined(VK_KHR_present_id2) && !defined(XG_TEST_NO_PRESENT_TIMING)
    if(timingEnabled) {
        VkTimeDomainKHR domains[16];uint64_t ids[16];VkSwapchainTimeDomainPropertiesEXT td={.sType=VK_STRUCTURE_TYPE_SWAPCHAIN_TIME_DOMAIN_PROPERTIES_EXT,
            .timeDomainCount=16,.pTimeDomains=domains,.pTimeDomainIds=ids};
        VkResult tr=timingDomains(vk.device,swapchain,&td,NULL);
        if(tr==VK_SUCCESS && td.timeDomainCount && timingQueueSize(vk.device,swapchain,256)==VK_SUCCESS) {
            timingDomain=ids[0];for(unsigned i=0;i<td.timeDomainCount;i++)if(domains[i]==VK_TIME_DOMAIN_CLOCK_MONOTONIC_KHR)timingDomain=ids[i];
            if(!timingFile)timingFile=fopen(getenv("XG_PRESENT_TIMING_LOG"),"w");
            if(!timingFile) { timingEnabled=0;gpuWarnOnce("present-timing-file","vulkan: could not open the requested presentation timing log"); }
            else gpuLog("present timing: enabled domain=%llu stages=%x",(unsigned long long)timingDomain,timingStages);
        } else timingEnabled=0;
    }
#endif
    vk.swapchainExtent = extent;
    vk.presentMode = si.presentMode;
    vk.swapchainImageCount = MAX_SWAPCHAIN_IMAGES;
    VK_CHECK(vkGetSwapchainImagesKHR(vk.device, vk.swapchain, &vk.swapchainImageCount, vk.swapchainImages));
    for (uint32_t i = 0; i < vk.swapchainImageCount; i++) {
        VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = vk.swapchainImages[i];
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = format.format;
        vi.subresourceRange = colorRange;
        VK_CHECK(vkCreateImageView(vk.device, &vi, NULL, &vk.swapchainViews[i]));
        VkSemaphoreCreateInfo sci = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VK_CHECK(vkCreateSemaphore(vk.device, &sci, NULL, &vk.presented[i]));
    }
    VkFormat composeFormat = sdr.format;
    if (hdr && composeFormat != VK_FORMAT_R8G8B8A8_UNORM && composeFormat != VK_FORMAT_B8G8R8A8_UNORM) {
        composeFormat = VK_FORMAT_R8G8B8A8_UNORM;
    }
    if (vk.presentPipeline == VK_NULL_HANDLE || vk.presentFormat != composeFormat) {
        if (vk.presentPipeline != VK_NULL_HANDLE) {
            vkDestroyPipeline(vk.device, vk.presentPipeline, NULL);
        }
        vk.presentPipeline = createPipeline(presentVertSpv, sizeof(presentVertSpv), presentFragSpv,
                                            sizeof(presentFragSpv), 0, composeFormat);
        vk.presentFormat = composeFormat;
    }
    vk.swapchainFormat = format.format;
    if (hdr) gpuLog("vulkan: HDR output (linear scRGB), paper white %.1f nits, display peak %.1f nits, highlights %d%%",
                    hdrGameWhite() * 80.0f, vk.hdrWhiteLevel * vk.hdrHeadroom * 80.0f, gpuHdrHighlightStrength());
    else if (gpuHdrRequested()) gpuLog("vulkan: HDR requested; using SDR output");
    else if (vk.hdrActive) gpuLog("vulkan: SDR output");
    vk.hdrActive = hdr;
    vk.swapchainStale = 0;
    if (vk.rotate || hdr) {
        ensureRotation(vk.rotate & 1 ? (int)extent.height : (int)extent.width,
                       vk.rotate & 1 ? (int)extent.width : (int)extent.height, composeFormat);
        if (hdr) ensureHdrPipeline();
    }
    return 1;
}

static void recreateSwapchain(void) {
    presentDrain();
    vkDeviceWaitIdle(vk.device);
    for (int i = 0; i < FRAMES; i++) {
        vk.frames[i].submitted = 0; /* idle: every fence has signalled */
    }
    if (vk.surface == VK_NULL_HANDLE && (!vk.surfaceLost || !remakeSurface())) {
        return;
    }
    createSwapchain();
}

/* ---- command recording ------------------------------------------------------------ */

static FrameCtx* frame(void) {
    return &vk.frames[vk.cur];
}

/* First-person look focuses where the view's centre is (scene.c,
 * PC_SCENE_FOCUS_CENTRE): FOCUS_SPAN x FOCUS_SPAN PS1 pixels of the copy's
 * depth image round that centre are copied out with the frame
 * (sceneFocusRead), and once the device is done with it the median of what
 * was drawn there, the sky and flat pictures left out, is the next focus. One
 * texel per PS1 pixel, its middle one, so every resolution measures alike. */
#define FOCUS_SPAN 9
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
    float ends[6];
    memcpy(ends, f->spans.map + f->rangeAt, 4 * sizeof(float));
    memcpy(ends + 4, f->spans.map + f->rangeAt + RANGE_MIDDLE_AFTER, 2 * sizeof(float));
    sceneRangeMeasured(ends, f->rangeUsed, f->rangeGen, f->rangeSeq);
}

static void waitFrame(FrameCtx* f) {
    if (f->submitted) {
        CPU_TIME_BEGIN(CPU_GPUWAIT);
        VK_CHECK(vkWaitForFences(vk.device, 1, &f->fence, VK_TRUE, UINT64_MAX));
        CPU_TIME_END(CPU_GPUWAIT);
        f->submitted = 0;
    }
}

/* A canvas the trim replaced without idling the device (hiTrimWideBody):
 * each frame context's set names it until that context records again, and
 * it is freed once every context has finished what it recorded before
 * (each one's wait here), or at the next idle (frame -1). */
static void hiFrameDone(int frame) {
    for (int i = 0; i < (int)(sizeof(vk.hiRetired) / sizeof(vk.hiRetired[0])); i++) {
        if (vk.hiRetired[i].image == VK_NULL_HANDLE) continue;
        vk.hiRetired[i].pending &= frame < 0 ? 0 : ~(1u << frame);
        if (!vk.hiRetired[i].pending) {
            destroyImage(&vk.hiRetired[i].image, &vk.hiRetired[i].memory, &vk.hiRetired[i].view);
        }
    }
    if (frame >= 0 && (vk.hiSetsStale & (1u << frame))) {
        writeHiSet(&vk.frames[frame]);
        vk.hiSetsStale &= ~(1u << frame);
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

static VkCommandBuffer recording(void) {
    FrameCtx* f = frame();
    if (!f->recording) {
        waitFrame(f);
        /* Done with (or idle since a wait that cleared `submitted`). */
        gtHarvest(f);
        autoTimeHarvest(f);
        focusHarvest(f);
        rangeHarvest(f);
        hiFrameDone((int)(f - vk.frames));
        VK_CHECK(vkResetFences(vk.device, 1, &f->fence));
        VK_CHECK(vkResetCommandBuffer(f->cmd, 0));
        VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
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
        f->spanUsed = 0;
        f->sampleCount = 0;
        f->recording = 1;
        f->uses++;
    }
    return f->cmd;
}

static void barrierIfNeeded(VkCommandBuffer cmd) {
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
static void drawHiBatch(FrameCtx* f, int wide);
static void wideTouch(int x1);
static int hiViewportSize(int extent);

typedef struct {
    int32_t depth[4], x, y;
    uint32_t stride, epoch, samples, sampleBase;
} OrderedMsaaConstants;

typedef struct {
    VkPipeline collect;
    OrderedBox clip;
    int viewportW, viewportH;
    OrderedMsaaConstants constants;
} OrderedMsaaBand;

/* Vertex bytes the batch will still add at its end. */
static size_t pendingBytes(void) {
    return (size_t)vk.wideCount * sizeof(GpuVertex) + (size_t)(vk.hiCount + vk.hiWideCount) * sizeof(HiVertex) +
           2 * sizeof(GpuVertex);
}

/* Fragment arrival order is arbitrary. Each bounded pass collects at most
 * 64 triangles, then one compute invocation resolves each pixel in order.
 * Scissors only partition pixels, preserving hardware interpolation. */
/* depthSet (or VK_NULL_HANDLE): a registered scene's batch (hi-res kinds
 * only, orderedDepthMake), its depth image's set; depth: where the target's
 * pixels fall in that image (x, y, width, height, hi-res pixels), as the
 * constants' depthX..depthH. Each pixel's depth is then the last writer's,
 * as in the interlocked pass. */
static void drawOrdered(FrameCtx* f,const void* src,size_t stride,VkDeviceSize offset,
                        uint32_t first,uint32_t count,int scale,int raster,int w,int h,int kind,
                        const void* constants,uint32_t constantBytes,
                        VkDescriptorSet targetSet,VkDescriptorSet depthSet,const int32_t* depth,
                        const OrderedMsaaBand* aa) {
    VkCommandBuffer cmd=f->cmd;
    offset+=(VkDeviceSize)first*stride;first=0;
    VkPipeline graphics=kind==0?vk.orderedDraw:kind==1?vk.orderedWide:kind==2?vk.orderedHi:vk.orderedHiWide;
    if(depthSet)graphics=kind==2?vk.orderedHiDepth:vk.orderedHiWideDepth;
    int coarse = raster < scale;
    if (coarse) graphics = vk.orderedCoarse[depthSet != VK_NULL_HANDLE][kind == 3];
    if (aa) graphics = aa->collect;
    int rasterW = w / scale * raster, rasterH = h / scale * raster;
    VkViewport vp = {0, 0, (float)(aa ? aa->viewportW : coarse ? hiViewportSize(rasterW) : w),
                           (float)(aa ? aa->viewportH : coarse ? hiViewportSize(rasterH) : h), 0, 1};
    VkPipelineLayout layout=kind<2?vk.pipelineLayout:vk.hiLayout;
    /* No overlapping invocations: keep the original one-pass shader. This
     * matters for small sprites and individual field faces between texture
     * hazards; collecting/sorting their pixels would add work for no gain. */
    if(!aa && orderedIndependent(src,stride,(int)count,kind>=2?offsetof(HiVertex,w):0)) {
        fullBarrier(cmd);
        VkRenderingInfo ri={.sType=VK_STRUCTURE_TYPE_RENDERING_INFO};
        ri.renderArea.extent=(VkExtent2D){(uint32_t)rasterW,(uint32_t)rasterH};ri.layerCount=1;
        vkCmdBeginRendering(cmd,&ri);
        VkPipeline p=kind==0?vk.drawPipeline:kind==1?vk.wideDrawPipeline:kind==2?vk.hiDrawPipeline:vk.hiWidePipeline;
        if (coarse) p = kind == 2 ? vk.hiCoarsePipeline : vk.hiWideCoarsePipeline;
        if(depthSet)p=vk.scene.draw[kind==3][coarse][1]; /* no overlap: the plain depth pass */
        vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,p);
        vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,layout,0,1,&targetSet,0,NULL);
        if(depthSet)vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,layout,1,1,&depthSet,0,NULL);
        vkCmdBindVertexBuffers(cmd,0,1,&f->vertices.buffer,&offset);
        VkRect2D sc={{0,0},{(uint32_t)rasterW,(uint32_t)rasterH}};
        vkCmdSetViewport(cmd,0,1,&vp);vkCmdSetScissor(cmd,0,1,&sc);
        if(constantBytes)vkCmdPushConstants(cmd,layout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,constantBytes,constants);
        vkCmdDraw(cmd,count,1,first,0);vkCmdEndRendering(cmd);fullBarrier(cmd);return;
    }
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
                fullBarrier(cmd);
                vkCmdUpdateBuffer(cmd,vk.orderedNodes,0,4,&header.firstOrder);
                vkCmdUpdateBuffer(cmd,vk.orderedNodes,8,sizeof(header)-8,(const char*)&header+8);
                vkCmdFillBuffer(cmd,vk.orderedHeads,0,(VkDeviceSize)width*height*4,UINT32_MAX);
                fullBarrier(cmd);
                VkRenderingInfo ri={.sType=VK_STRUCTURE_TYPE_RENDERING_INFO};
                ri.renderArea.extent=(VkExtent2D){(uint32_t)rasterW,(uint32_t)rasterH};ri.layerCount=1;
                vkCmdBeginRendering(cmd,&ri);
                vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,graphics);
                vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,layout,0,1,&targetSet,0,NULL);
                vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,layout,2,1,&vk.orderedSet,0,NULL);
                if(depthSet)vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,layout,1,1,&depthSet,0,NULL);
                vkCmdBindVertexBuffers(cmd,0,1,&f->vertices.buffer,&offset);
                /* A coarse sample can straddle a band's edge. Submit it in
                 * both scissors and append only the pixels in each band. */
                int left = x * raster / scale, top = y * raster / scale;
                int right = (col.x1 - 1) * raster / scale + 1;
                int bottom = (end - 1) * raster / scale + 1;
                VkRect2D scissor={{left,top},{(uint32_t)(right-left),(uint32_t)(bottom-top)}};
                vkCmdSetViewport(cmd,0,1,&vp);vkCmdSetScissor(cmd,0,1,&scissor);
                if(constantBytes)vkCmdPushConstants(cmd,layout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,constantBytes,constants);
                vkCmdDraw(cmd,(uint32_t)triangles*3,1,first+start,0);
                vkCmdEndRendering(cmd);
                fullBarrier(cmd);
                VkDescriptorSet sets[3]={targetSet,vk.orderedSet,depthSet};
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
                fullBarrier(cmd);
                vk.orderedPasses++;
                y=end;
            }
        }
    }
}

/* The native batch in one render pass (VK_EXT_shader_tile_image): VRAM is
 * the colour attachment, loaded and stored, and draw_tile.frag reads each
 * pixel from tile memory in primitive order, so overlapping primitives need
 * neither a batch each nor the per-pixel lists. The batch's texels come from
 * the same image as a storage image: gp0.c never lets a batch read what it
 * writes. The pass covers the vertices' box only (tileNote, kept as they are
 * added: the vertex buffer is not read back), so a small batch does not load
 * and store all of VRAM. */
static void tileNote(const GpuVertex* v, int n) {
    if (vk.tileDraw == VK_NULL_HANDLE) return;
    for (int i = 0; i < n; i++) {
        if (!isfinite(v[i].x) || !isfinite(v[i].y)) vk.tileWhole = 1;
        vk.tileBox[0] = fminf(vk.tileBox[0], v[i].x);
        vk.tileBox[1] = fminf(vk.tileBox[1], v[i].y);
        vk.tileBox[2] = fmaxf(vk.tileBox[2], v[i].x);
        vk.tileBox[3] = fmaxf(vk.tileBox[3], v[i].y);
    }
}

/* One render pass over box (in the attachment's pixels) with view as its
 * colour attachment (and second, if any, as another in the same pixel grid),
 * loaded and stored: vertices first..first+count of the buffer at offset,
 * the viewport vw x vh from the target's origin. */
static void tilePass(FrameCtx* f, VkImageView view, VkImageView second, VkPipeline pipeline, VkPipelineLayout layout,
                     VkDeviceSize offset, uint32_t first, uint32_t count, OrderedBox box, int vw, int vh,
                     const void* constants, uint32_t constantBytes) {
    if (box.x1 <= box.x0 || box.y1 <= box.y0) return;
    VkCommandBuffer cmd = f->cmd;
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
    ri.renderArea = (VkRect2D){{box.x0, box.y0}, {(uint32_t)(box.x1 - box.x0), (uint32_t)(box.y1 - box.y0)}};
    ri.layerCount = 1;
    ri.colorAttachmentCount = second != VK_NULL_HANDLE ? 2 : 1;
    ri.pColorAttachments = color;
    vkCmdBeginRendering(cmd, &ri);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &f->set, 0, NULL);
    vkCmdBindVertexBuffers(cmd, 0, 1, &f->vertices.buffer, &offset);
    VkViewport viewport = {0, 0, (float)vw, (float)vh, 0, 1};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &ri.renderArea);
    if (constantBytes)
        vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, constantBytes,
                           constants);
    vkCmdDraw(cmd, count, 1, first, 0);
    vkCmdEndRendering(cmd);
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
    tilePass(f, vk.vramView, VK_NULL_HANDLE, vk.tileDraw, vk.pipelineLayout, 0, first, count, box, VRAM_W, VRAM_H, NULL, 0);
}

/* The wide target's batch in one render pass (draw_wide_tile.frag), as
 * drawTile's: the box of its vertices (already in the frame's vertex buffer
 * at first), the wide target loaded and stored. */
static void tileWidePass(FrameCtx* f, const GpuVertex* v, uint32_t first, uint32_t count) {
    OrderedBox box = orderedBatchBounds(v, sizeof(GpuVertex), count, 1, WIDE_W, WIDE_H, 0);
    tilePass(f, vk.wideView, VK_NULL_HANDLE, vk.tileWideDraw, vk.pipelineLayout, 0, first, count, box, WIDE_W, WIDE_H,
             NULL, 0);
}

static void drawWideBatch(FrameCtx* f) {
    rasterBarrier(f->cmd);
    int q = gtStart(f->cmd, GT_WIDE);
    if(vk.orderedEnabled) {
        VkDeviceSize offset=f->vertexUsed;
        memcpy(f->vertices.map+offset,wideBuf,(size_t)vk.wideCount*sizeof(GpuVertex));
        if(vk.tileWideDraw)tileWidePass(f,wideBuf,(uint32_t)(offset/sizeof(GpuVertex)),vk.wideCount);
        else drawOrdered(f,wideBuf,sizeof(GpuVertex),offset,0,vk.wideCount,1,1,WIDE_W,WIDE_H,1,NULL,0,f->set,VK_NULL_HANDLE,NULL,NULL);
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
    vkCmdBindDescriptorSets(f->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vk.pipelineLayout, 0, 1, &f->set, 0, NULL);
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

static void finishBatch(int nativeOnly) {
    int keepWide = nativeOnly && wideIndependentOfNative();
    int keepWideNative = nativeOnly && wideNativeIndependent();
    if (!vk.rendering) {
        if (vk.device != VK_NULL_HANDLE) {
            resFlush(frame());
            if (vk.wideCount && !keepWideNative) drawWideBatch(frame());
            if (vk.hiWideCount && !keepWide) drawHiBatch(frame(),1);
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
            drawOrdered(f,f->vertices.map+vk.batchFirst*sizeof(GpuVertex),sizeof(GpuVertex),0,vk.batchFirst,count,1,1,VRAM_W,VRAM_H,0,NULL,0,f->set,VK_NULL_HANDLE,NULL,NULL);
        } else {
            VkRenderingInfo ri={.sType=VK_STRUCTURE_TYPE_RENDERING_INFO,
                .renderArea={{0,0},{VRAM_W,VRAM_H}},.layerCount=1};
            vkCmdBeginRendering(f->cmd,&ri);
            vkCmdBindPipeline(f->cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,vk.drawPipeline);
            vkCmdBindDescriptorSets(f->cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,vk.pipelineLayout,0,1,&f->set,0,NULL);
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
    if (vk.hiCount) drawHiBatch(f,0);
    if (vk.hiWideCount && !keepWide) drawHiBatch(f,1);
}

static void endBatch(void) { finishBatch(0); }
static void endNativeBatch(void) { finishBatch(1); }

static void beginBatch(void) {
    recording();
    vk.batchFirst=(uint32_t)(frame()->vertexUsed/sizeof(GpuVertex));
    vk.rendering=1;
    vk.tileBox[0]=(float)VRAM_W;vk.tileBox[1]=(float)VRAM_H;vk.tileBox[2]=vk.tileBox[3]=0;vk.tileWhole=0;
}

/* Hand the current context to the queue (signalling its fence) and move on. */
static void submitFrame(const VkSemaphore* wait, const VkSemaphore* signal) {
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
    VK_CHECK(vkQueueSubmit(vk.queue, 1, &si, f->fence));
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
#define RES_ENTRIES 8192
#define RES_HASH 16384
#define RES_STAGE_BYTES (32u << 20) /* upload room in each frame context */
#define RES_MIP_ENTRIES (RES_ENTRIES / 4)
#define RES_MIP_WORDS (16u << 18)
enum { RES_IMAGE, RES_NATIVE_MIPS, RES_PACK_MIPS, RES_REPLAY_IMAGE };
typedef struct {
    uint64_t revision;
    int u, v, w, h, scale, indexed;
    uint32_t offset; /* in words */
} ResEntry;
static ResEntry resEntries[RES_ENTRIES];
static int32_t resBucket[RES_HASH], resChain[RES_ENTRIES]; /* index + 1, 0 end */
static int resCount;
static unsigned resMipCount, resMipWords, resPackMipWords;

static uint32_t resHash(const TextureSample* s) {
    uint64_t k = s->revision ^ ((uint64_t)(uint16_t)s->u << 16) ^ ((uint64_t)(uint16_t)s->v << 32) ^
                 ((uint64_t)s->w << 44) ^ ((uint64_t)s->h << 54) ^ (uint64_t)s->scale;
    k ^= k >> 31;
    k *= 0x9E3779B97F4A7C15ull;
    return (uint32_t)(k >> 40) & (RES_HASH - 1);
}

static void resWriteSet(FrameCtx* f) {
    VkDescriptorBufferInfo bi = {vk.resBuf != VK_NULL_HANDLE ? vk.resBuf : vk.resDummy, 0, VK_WHOLE_SIZE};
    VkWriteDescriptorSet writes[1 + INTERP_SETS] = {{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
        .dstSet = f->set, .dstBinding = RESIDENT_BINDING, .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &bi}};
    unsigned n = 1;
    for (int s = 0; s < INTERP_SETS; ++s) {
        if (!f->interpolationSet[s]) continue;
        writes[n] = writes[0];
        writes[n++].dstSet = f->interpolationSet[s];
    }
    vkUpdateDescriptorSets(vk.device, n, writes, 0, NULL);
}

static int deviceBuffer(VkBuffer* b, VkDeviceMemory* m, VkDeviceSize size, VkBufferUsageFlags usage) {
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
    ai.memoryTypeIndex = findMemory(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0);
    if (vkAllocateMemory(vk.device, &ai, NULL, m) != VK_SUCCESS) {
        vkDestroyBuffer(vk.device, *b, NULL);
        *b = VK_NULL_HANDLE;
        *m = VK_NULL_HANDLE;
        return 0;
    }
    VK_CHECK(vkBindBufferMemory(vk.device, *b, *m, 0));
    return 1;
}

/* Hand over this context's work and wait for the device: nothing submitted
 * still uses what is about to change. */
static void resIdle(void) {
    CPU_TIME_BEGIN(CPU_GPUWAIT);
    endBatch();
    submitFrame(NULL, NULL);
    presentDrain();
    vkDeviceWaitIdle(vk.device);
    CPU_TIME_END(CPU_GPUWAIT);
}

static void orderedDestroy(void) {
    VkPipeline* pipelines[]={&vk.orderedDraw,&vk.orderedWide,&vk.orderedHi,&vk.orderedHiWide,&vk.orderedResolve,&vk.tileDraw,
                              &vk.tileWideDraw,&vk.tileHiDraw,&vk.tileHiWideDraw,
                              &vk.orderedHiDepth,&vk.orderedHiWideDepth,&vk.orderedResolveDepth,
                              &vk.orderedCoarse[0][0],&vk.orderedCoarse[0][1],&vk.orderedCoarse[1][0],&vk.orderedCoarse[1][1],
                              &vk.tileHiDepthDraw,&vk.tileHiWideDepthDraw,
                              &vk.tileUnit[0][0],&vk.tileUnit[0][1],&vk.tileUnit[1][0],&vk.tileUnit[1][1]};
    vk.orderedDepthState=0;
    for(size_t i=0;i<sizeof(pipelines)/sizeof(*pipelines);i++) {
        if(*pipelines[i])vkDestroyPipeline(vk.device,*pipelines[i],NULL);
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

static void orderedCoarseMake(int depth) {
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
    for (int wide = 0; wide < 2; ++wide) {
        Stage vs = vertex[depth][wide], fs = fragment[depth][wide];
        vk.orderedCoarse[depth][wide] = createHiPipelineDepth(vs.code, vs.bytes, fs.code, fs.bytes, 3 + wide, depth);
    }
}

static int orderedMake(void) {
    if(vk.orderedState)return vk.orderedState>0;
    vk.orderedState=-1;
    uint32_t n=0;vkGetPhysicalDeviceQueueFamilyProperties(vk.physical,&n,NULL);
    VkQueueFamilyProperties* props=calloc(n,sizeof(*props));
    if(!props)return 0;
    vkGetPhysicalDeviceQueueFamilyProperties(vk.physical,&n,props);
    int compute=vk.queueFamily<n&&(props[vk.queueFamily].queueFlags&VK_QUEUE_COMPUTE_BIT)!=0;
    free(props);
    if(!compute||envFlag("XG_ORDERED_TEST_FAIL"))return 0;
    vk.orderedCapacity=ORDERED_CAPACITY;
    /* Small bounded arenas exercise horizontal and vertical partitioning in
     * tests. Production uses 24 MiB, independent of render resolution. */
    const char* cap=getenv("XG_ORDERED_TEST_CAPACITY");
    if(cap) {unsigned long c=strtoul(cap,NULL,10);if(c>=ORDERED_TRIANGLES&&c<=ORDERED_CAPACITY)vk.orderedCapacity=(uint32_t)c;}
    VkDeviceSize bytes=(VkDeviceSize)vk.orderedCapacity*16+32+16*ORDERED_TRIANGLES;
    if(bytes>vk.limits.maxStorageBufferRange)return 0;
    VkBufferUsageFlags usage=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT|VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    if(!deviceBuffer(&vk.orderedNodes,&vk.orderedNodesMemory,bytes,usage)||
       !deviceBuffer(&vk.orderedHeads,&vk.orderedHeadsMemory,(VkDeviceSize)vk.orderedCapacity*4,usage)||
       !deviceBuffer(&vk.orderedDepths,&vk.orderedDepthsMemory,(VkDeviceSize)vk.orderedCapacity*4,usage))goto fail;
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
     * these ordinary pipelines, after the ordered arena has been made. */
    hiMsaaPrepare(1, 0);
    vk.orderedDraw=createPipeline(draw_ordered_vertSpv,sizeof(draw_ordered_vertSpv),draw_ordered_fragSpv,sizeof(draw_ordered_fragSpv),3,VK_FORMAT_UNDEFINED);
    vk.orderedWide=createPipeline(draw_wide_ordered_vertSpv,sizeof(draw_wide_ordered_vertSpv),draw_wide_ordered_fragSpv,sizeof(draw_wide_ordered_fragSpv),4,VK_FORMAT_UNDEFINED);
    vk.orderedHi=createHiPipeline(hires_ordered_vertSpv,sizeof(hires_ordered_vertSpv),hires_ordered_fragSpv,sizeof(hires_ordered_fragSpv),3);
    vk.orderedHiWide=createHiPipeline(hires_wide_ordered_vertSpv,sizeof(hires_wide_ordered_vertSpv),hires_wide_ordered_fragSpv,sizeof(hires_wide_ordered_fragSpv),4);
    if(!vk.orderedDraw||!vk.orderedWide||!vk.orderedHi||!vk.orderedHiWide)goto fail;
    orderedCoarseMake(0);
    /* A single pass per batch for each target where the device reads tile
     * memory. Without it (or a target's pipeline) the lists.
     * XG_VK_TILE_NATIVE_ONLY=1 keeps the wide target and the hi-res copies on
     * the lists (the native picture's passes alone, for comparisons). */
    int others=vk.tileImage&&!envFlag("XG_VK_TILE_NATIVE_ONLY");
    if(vk.tileImage&&!vk.tileDraw)
        vk.tileDraw=createPipeline(drawVertSpv,sizeof(drawVertSpv),draw_tile_fragSpv,sizeof(draw_tile_fragSpv),7,VK_FORMAT_R16_UINT);
    if(others&&!vk.tileWideDraw)
        vk.tileWideDraw=createPipeline(drawWideVertSpv,sizeof(drawWideVertSpv),draw_wide_tile_fragSpv,sizeof(draw_wide_tile_fragSpv),8,VK_FORMAT_R16_UINT);
    if(others&&!vk.tileHiDraw)
        vk.tileHiDraw=createHiPipeline(hiresVertSpv,sizeof(hiresVertSpv),hires_tile_fragSpv,sizeof(hires_tile_fragSpv),5);
    if (vk.tileHiDraw && !vk.tileUnit[0][0])
        vk.tileUnit[0][0] = makeHiPipeline(hiresVertSpv, sizeof(hiresVertSpv),
            hires_tile_fragSpv, sizeof(hires_tile_fragSpv), 5, 0, VK_TRUE, VK_SAMPLE_COUNT_1_BIT);
    if(others&&!vk.tileHiWideDraw)
        vk.tileHiWideDraw=createHiPipeline(hiresWideVertSpv,sizeof(hiresWideVertSpv),hires_wide_tile_fragSpv,sizeof(hires_wide_tile_fragSpv),5);
    if (vk.tileHiWideDraw && !vk.tileUnit[0][1])
        vk.tileUnit[0][1] = makeHiPipeline(hiresWideVertSpv, sizeof(hiresWideVertSpv),
            hires_wide_tile_fragSpv, sizeof(hires_wide_tile_fragSpv), 5, 0, VK_TRUE, VK_SAMPLE_COUNT_1_BIT);
    VkShaderModule module=shaderModule(ordered_compSpv,sizeof(ordered_compSpv));
    VkComputePipelineCreateInfo ci={.sType=VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    ci.stage=(VkPipelineShaderStageCreateInfo){.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,.stage=VK_SHADER_STAGE_COMPUTE_BIT,.module=module,.pName="main"};
    ci.layout=vk.orderedResolveLayout;
    VkResult result=vkCreateComputePipelines(vk.device,VK_NULL_HANDLE,1,&ci,NULL,&vk.orderedResolve);
    vkDestroyShaderModule(vk.device,module,NULL);
    if(result!=VK_SUCCESS)goto fail;
    VkCommandBuffer commands=recording();
    fullBarrier(commands);vkCmdFillBuffer(commands,vk.orderedNodes,4,4,0);fullBarrier(commands);
    vk.orderedState=1;
    gpuLog("vulkan: exact ordered fallback ready (%u operations, %.1f MiB)%s",vk.orderedCapacity,(double)(bytes+vk.orderedCapacity*8)/(1<<20),
           !vk.tileDraw?"":vk.tileWideDraw&&vk.tileHiDraw&&vk.tileHiWideDraw?"; every target's draws in one tile image pass per batch":
           "; native draws in one tile image pass per batch");
    return 1;
fail:
    orderedDestroy();return 0;
}
/* A registered scene's batches in GPU ordering mode: the lists' depth
 * variants and the resolve that stores it, at the first scene in this mode
 * (the scene's own pipelines first: sceneMake). */
static int orderedDepthMake(void) {
    if(vk.orderedDepthState)return vk.orderedDepthState>0;
    vk.orderedDepthState=-1;
    if(vk.orderedState<=0||vk.scene.state<=0)return 0;
    hiPipelineDepth=1;
    vk.orderedHiDepth=createHiPipeline(hiresOrderedDepthVertSpv,sizeof(hiresOrderedDepthVertSpv),hiresOrderedDepthFragSpv,sizeof(hiresOrderedDepthFragSpv),3);
    vk.orderedHiWideDepth=createHiPipeline(hiresWideOrderedDepthVertSpv,sizeof(hiresWideOrderedDepthVertSpv),hiresWideOrderedDepthFragSpv,sizeof(hiresWideOrderedDepthFragSpv),4);
    hiPipelineDepth=0;
    VkShaderModule module=shaderModule(orderedDepthCompSpv,sizeof(orderedDepthCompSpv));
    VkComputePipelineCreateInfo ci={.sType=VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    ci.stage=(VkPipelineShaderStageCreateInfo){.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,.stage=VK_SHADER_STAGE_COMPUTE_BIT,.module=module,.pName="main"};
    ci.layout=vk.orderedResolveDepthLayout;
    VkResult result=vkCreateComputePipelines(vk.device,VK_NULL_HANDLE,1,&ci,NULL,&vk.orderedResolveDepth);
    vkDestroyShaderModule(vk.device,module,NULL);
    if(result!=VK_SUCCESS)vk.orderedResolveDepth=VK_NULL_HANDLE;
    /* The tile passes' own (tileHiDepthPass), where the copies take tile
     * passes; without them a scene's batches keep the lists. */
    if(vk.tileHiDraw&&vk.tileHiWideDraw) {
        hiPipelineDepth=1;
        vk.tileHiDepthDraw=createHiPipeline(hiresDepthVertSpv,sizeof(hiresDepthVertSpv),hires_tile_depth_fragSpv,sizeof(hires_tile_depth_fragSpv),6);
        if (vk.tileHiDepthDraw && !vk.tileUnit[1][0])
            vk.tileUnit[1][0] = makeHiPipeline(hiresDepthVertSpv, sizeof(hiresDepthVertSpv),
                hires_tile_depth_fragSpv, sizeof(hires_tile_depth_fragSpv), 6, 1, VK_TRUE, VK_SAMPLE_COUNT_1_BIT);
        vk.tileHiWideDepthDraw=createHiPipeline(hiresWideDepthVertSpv,sizeof(hiresWideDepthVertSpv),hires_wide_tile_depth_fragSpv,sizeof(hires_wide_tile_depth_fragSpv),6);
        if (vk.tileHiWideDepthDraw && !vk.tileUnit[1][1])
            vk.tileUnit[1][1] = makeHiPipeline(hiresWideDepthVertSpv, sizeof(hiresWideDepthVertSpv),
                hires_wide_tile_depth_fragSpv, sizeof(hires_wide_tile_depth_fragSpv), 6, 1, VK_TRUE, VK_SAMPLE_COUNT_1_BIT);
        hiPipelineDepth=0;
        if(!vk.tileHiDepthDraw||!vk.tileHiWideDepthDraw) {
            if(vk.tileHiDepthDraw)vkDestroyPipeline(vk.device,vk.tileHiDepthDraw,NULL);
            if(vk.tileHiWideDepthDraw)vkDestroyPipeline(vk.device,vk.tileHiWideDepthDraw,NULL);
            vk.tileHiDepthDraw=vk.tileHiWideDepthDraw=VK_NULL_HANDLE;
        }
    }
    if(!vk.orderedHiDepth||!vk.orderedHiWideDepth||!vk.orderedResolveDepth) {
        VkPipeline* made[]={&vk.orderedHiDepth,&vk.orderedHiWideDepth,&vk.orderedResolveDepth,
                            &vk.tileHiDepthDraw,&vk.tileHiWideDepthDraw,&vk.tileUnit[1][0],&vk.tileUnit[1][1]};
        for(size_t i=0;i<sizeof(made)/sizeof(*made);i++){if(*made[i])vkDestroyPipeline(vk.device,*made[i],NULL);*made[i]=VK_NULL_HANDLE;}
        gpuLog("scene: no depth in GPU ordering mode on this device");
        return 0;
    }
    orderedCoarseMake(1);
    vk.orderedDepthState=1;
    gpuLog("scene: depth in GPU ordering mode ready%s",vk.tileHiDepthDraw?" (tile image passes)":"");
    return 1;
}

void gvkSetOrderingMode(int mode) {
    if (!vk.device || vk.interlock) return;
    int on = mode != GPU_ORDERING_SPLIT;
    if (on == vk.orderedEnabled) return;
    endBatch();
    if (on && vk.orderedState == 0) {
        resIdle();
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
    settingsDescribe("hdr_paper_white", "HDR paper white in nits (default 200)");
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
        if (vk.tileDraw && vk.tileWideDraw && vk.tileHiDraw && vk.tileHiWideDraw) return GPU_ORDERING_TILE;
        if (vk.tileDraw || vk.tileWideDraw || vk.tileHiDraw || vk.tileHiWideDraw) return GPU_ORDERING_TILE_AND_COMPUTE;
        return GPU_ORDERING_COMPUTE;
    }
    if (vk.orderedState < 0 && gpuOrderingMode() != GPU_ORDERING_SPLIT) return GPU_ORDERING_FALLBACK_UNAVAILABLE;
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
    resIdle();
    /* resGrow's floor from the start: its first growth would come mid-room, a device idle and a
     * full re-upload in one vblank (about 80 ms on the game thread: xg-2fy.2). */
    /* The cache may be allocated during boot, before the configured display
     * copy has been made. Size it from the settings in that case. */
    long initialMb = hiresAnisotropy() && hiresUpscale() != 1 &&
                     textureUsePack(PC_TEX_3D) && texturePackActive() ? 128 : 64;
    for (mb = mb < initialMb ? mb : initialMb; mb >= 1; mb /= 2) {
        if (deviceBuffer(&vk.resBuf, &vk.resMem, (VkDeviceSize)mb << 20,
                         VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT)) {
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
    resIdle();
    VkBuffer buffer; VkDeviceMemory memory;
    if (deviceBuffer(&buffer,&memory,(VkDeviceSize)capacity*4,
                     VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT)) {
        vkDestroyBuffer(vk.device,vk.resBuf,NULL); vkFreeMemory(vk.device,vk.resMem,NULL);
        vk.resBuf=buffer; vk.resMem=memory; vk.resCapWords=capacity;
        for (int i=0;i<FRAMES;i++) resWriteSet(&vk.frames[i]);
        gpuLog("vulkan: texture pack cache grew to %u MB",capacity/262144);
    }
    /* As at the configured ceiling, eviction is only a cache miss. All old
     * references have drained and future draws re-upload their exact data. */
    resClear();
}

/* The pending uploads of this context, before the draws that read them. */
static void resFlush(FrameCtx* f) {
    if (f->resCopyCount == 0) {
        return;
    }
    vkCmdCopyBuffer(f->cmd, f->resStage.buffer, vk.resBuf, (uint32_t)f->resCopyCount, f->resCopies);
    VkMemoryBarrier2 mb = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
    mb.srcStageMask = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
    mb.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    mb.dstStageMask = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    mb.dstAccessMask = VK_ACCESS_2_SHADER_STORAGE_READ_BIT;
    VkDependencyInfo di = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    di.memoryBarrierCount = 1;
    di.pMemoryBarriers = &mb;
    vkCmdPipelineBarrier2(f->cmd, &di);
    f->resCopyCount = 0;
}

/* A kept sample's place in the buffer (words), uploading it the first
 * time; -1 when it goes the span way. May hand over the context (vertex
 * reservations follow). */
static int64_t resPlace(const TextureSample* s, size_t pixels, int kind) {
    int replay = kind == RES_REPLAY_IMAGE;
    int mip = kind == RES_NATIVE_MIPS || kind == RES_PACK_MIPS;
    if ((replay && vk.presentAcquired && vk.resState <= 0) || !resMake()) {
        return -1;
    }
    int indexed = s->indices != NULL;
    uint32_t h = resHash(s);
    for (int32_t i = resBucket[h]; i; i = resChain[i - 1]) {
        const ResEntry* e = &resEntries[i - 1];
        if (e->revision == s->revision && e->u == s->u && e->v == s->v && e->w == s->w && e->h == s->h &&
            e->scale == s->scale && e->indexed == indexed) {
            return e->offset;
        }
    }
    size_t bytes = indexed ? (pixels + 3) & ~(size_t)3 : pixels * 4;
    uint32_t words = (uint32_t)(bytes / 4);
    if (bytes > RES_STAGE_BYTES) {
        return -1;
    }
    // Frequently changing scene patches spill to the frame, leaving the
    // long-lived art cache resident and avoiding a queue drain in battle.
    if (mip) {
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
        resIdle(); /* full: start over */
        resClear();
    }
    recording(); /* begun now: a context begun later would drop its pending copies */
    FrameCtx* f = frame();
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
    uint8_t* dst = f->resStage.map + f->resStageUsed;
    if (indexed) {
        memcpy(dst, s->indices, pixels); /* little-endian: index i is byte i of the words */
        memset(dst + pixels, 0, bytes - pixels);
    } else {
        uint32_t* d = (uint32_t*)dst;
        for (size_t j = 0; j < pixels; j++) {
            const uint8_t* p = s->rgba + j * 4;
            d[j] = p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
        }
    }
    uint32_t offset = vk.resTopWords;
    f->resCopies[f->resCopyCount++] = (VkBufferCopy){f->resStageUsed, (VkDeviceSize)offset * 4, bytes};
    f->resStageUsed += (bytes + 15) & ~(size_t)15;
    vk.resTopWords += words;
    if (mip) {
        resMipCount++;
        if (kind == RES_PACK_MIPS) resPackMipWords += words;
        else resMipWords += words;
    }
    ResEntry* e = &resEntries[resCount];
    e->revision = s->revision;
    e->u = s->u, e->v = s->v, e->w = s->w, e->h = s->h, e->scale = s->scale, e->indexed = indexed;
    e->offset = offset;
    resChain[resCount] = resBucket[h];
    resBucket[h] = ++resCount;
    vk.resUploads++;
    vk.resUploadBytes += bytes;
    return offset;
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
        if (f->resStage.map != NULL) memset(f->resStage.map, 0, RES_STAGE_BYTES); /* its pages, now */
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

void gvkUploadWide(VRect r, const uint16_t* src, int pitch) {
    if (vk.device != VK_NULL_HANDLE) {
        wideTouch(r.x1);
        hiWideRows(r.y1+1);
        uploadImage(vk.wide, r, src, pitch);
        if (vk.hiN != 0) {
            hiReplicate(1, 1, r, r.x0, r.y0);
        }
    }
}

int gvkWideUsedWidth(void) {
    return vk.wideExtent;
}

void gvkRestoreWideWidth(int columns) {
    if (vk.device == VK_NULL_HANDLE) return;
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
    if (vk.hiN != 0 && vk.hiWideW > r.x0 && vk.hiWideH > r.y0) {
        r.x1 = r.x1 < vk.hiWideW ? r.x1 : vk.hiWideW - 1;
        r.y1 = r.y1 < vk.hiWideH ? r.y1 : vk.hiWideH - 1;
        hiReplicate(1, 1, r, r.x0, r.y0);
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
    size_t bytes = ((size_t)w * h * (expand ? 4 : 2) + 15) & ~(size_t)15;
    if (image == vk.vram || image == vk.scratch) endNativeBatch();
    else endBatch();
    recording();
    if (frame()->stagingUsed + bytes > STAGING_BYTES) {
        submitFrame(NULL, NULL);
    }
    VkCommandBuffer cmd = recording();
    FrameCtx* f = frame();
    uint8_t* dst = f->staging.map + f->stagingUsed;
    for (int y = 0; y < h; y++) {
        const uint16_t* row = src + (size_t)y * pitch;
        if (expand) {
            uint32_t* to = (uint32_t*)dst + (size_t)y * w;
            for (int x = 0; x < w; x++) to[x] = expandedWord(row[x]);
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
    c.imageOffset.y = r.y0;
    c.imageExtent.width = (uint32_t)w;
    c.imageExtent.height = (uint32_t)h;
    c.imageExtent.depth = 1;
    vkCmdCopyBufferToImage(cmd, f->staging.buffer, image, VK_IMAGE_LAYOUT_GENERAL, 1, &c);
    gtStop(cmd, q);
    f->stagingUsed += bytes;
    vk.needBarrier = 1;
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

static void copyImage(VkImage from, int fx, int fy, VkImage to, int tx, int ty, int w, int h) {
    if(from==vk.hiVram || to==vk.hiVram)cpuResolveFlush();
    int narrowFrom = from == vk.vram || from == vk.hiVram || from == vk.scratch || from == vk.hiScratch;
    int narrowTo = to == vk.vram || to == vk.hiVram || to == vk.scratch || to == vk.hiScratch;
    if (narrowFrom && narrowTo) endNativeBatch();
    else endBatch();
    VkCommandBuffer cmd = recording();
    barrierIfNeeded(cmd);
    int q = gtStart(cmd, GT_COPY);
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
    vkCmdCopyImage(cmd, from, VK_IMAGE_LAYOUT_GENERAL, to, VK_IMAGE_LAYOUT_GENERAL, 1, &c);
    gtStop(cmd, q);
    vk.needBarrier = 1;
}

static void toGeneral(VkCommandBuffer cmd, VkImage image);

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
    VkCommandBuffer cmd = recording();
    if (vk.movieHiSrcW != w || vk.movieHiSrcH != h || vk.movieHiDstW != dw || vk.movieHiDstH != dh) {
        presentDrain();
        vkDeviceWaitIdle(vk.device); /* nothing submitted still uses them */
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
            createHostBuffer(&f->movieHiStaging, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, 0);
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
        hiWideRows(dy+h);
    }
    if (from) hiWideRows(sy+h);
    copyDisplayImage(from ? vk.wide : vk.vram, sx, sy, to ? vk.wide : vk.vram, dx, dy, w, h);
    int n = vk.hiN;
    if (n != 0) {
        /* The copy's side: the same rectangle N times (a column of the wide
         * target past its copy holds nothing yet). */
        if (from && sx + w > vk.hiWideW) {
            w = vk.hiWideW - sx;
        }
        if (w > 0) {
            copyDisplayImage(from ? vk.hiWide : vk.hiVram, sx * n, sy * n, to ? vk.hiWide : vk.hiVram, dx * n, dy * n, w * n,
                      h * n);
        }
    }
}

void gvkReadWide(uint16_t* dst, int x, int y, int w, int h) {
    if ((size_t)w * h * 2 > READBACK_BYTES) {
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
    memcpy(dst, vk.readback.map, (size_t)w * h * 2);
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
static void idleDevice(void);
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
    if (vkAllocateMemory(vk.device, &ai, NULL, &mem) != VK_SUCCESS || vkBindImageMemory(vk.device, made, mem, 0) != VK_SUCCESS) {
        vkDestroyImage(vk.device, made, NULL);
        return 0;
    }
    if (*image != VK_NULL_HANDLE) {
        idleDevice(); /* the last keep's copies may still be in flight */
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
    if (!keepImage(&keep.vram, &keep.vramMemory, &keep.vramW, &keep.vramH, w, h, VK_FORMAT_R16_UINT)) return 0;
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
        hw = x + w > vk.hiWideW ? vk.hiWideW - x : w;
        hh = y + h > vk.hiWideH ? vk.hiWideH - y : h;
        if (hw <= 0 || hh <= 0) hw = hh = 0;
    }
    if (!keepImage(&keep.wide, &keep.wideMemory, &keep.wideW, &keep.wideH, w, h, VK_FORMAT_R16_UINT)) return 0;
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
    copyImage(keep.wide, 0, 0, vk.wide, keep.wx, keep.wy, keep.ww, keep.wh);
    if (keep.whw != 0 && n == vk.hiN && vk.hiWide != VK_NULL_HANDLE) {
        hiWideRows(keep.wy + keep.whh);
        if (n == vk.hiN && keep.wx + keep.whw <= vk.hiWideW && keep.wy + keep.whh <= vk.hiWideH) {
            copyImage(keep.hiWide, 0, 0, vk.hiWide, keep.wx * n, keep.wy * n, keep.whw * n, keep.whh * n);
        }
    }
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

typedef struct {
    int32_t n, color;
    int32_t targetW, targetH;
    int32_t wideW, wideH;
    int32_t ditherX, ditherY; /* owned replay origin, in 1x target pixels */
    int32_t rasterScale; /* samples per native pixel in the COARSE shaders */
    /* Read by the DEPTH builds only (hires.frag): the scene depth image's
     * pixel (0, 0) in the target and its size, hi-res pixels. */
    int32_t pad;
    int32_t depthX, depthY, depthW, depthH;
    int32_t sampleX, sampleY, sampleStride;
    uint32_t sampleEpoch;
} HiDrawConstants;

typedef struct {
    int32_t n, op, target, srcKind;
    int32_t dst0[2], src0[2], ref0[2];
    int32_t refKind, hiKind;
    int32_t hi0[2];
    int32_t flags;
} HiUtilConstants;

enum { HI_OP_REPLICATE, HI_OP_LOAD, HI_OP_MASK, HI_OP_BLIT, HI_OP_BLUR };

static void interpolationSets(void) {
    for (int k = 0; k < FRAMES; k++) {
        FrameCtx* f = &vk.frames[k];
        for (int s = 0; s < INTERP_SETS; s++) {
            /* The context's spans and pack cache are shared. The pack
             * buffer binding is also updated by resWriteSet on resize. */
            const uint32_t shared[] = {0, 1, RESIDENT_BINDING};
            VkCopyDescriptorSet copy[3];
            for (int i = 0; i < 3; ++i) {
                copy[i] = (VkCopyDescriptorSet){.sType = VK_STRUCTURE_TYPE_COPY_DESCRIPTOR_SET};
                copy[i].srcSet = f->set; copy[i].srcBinding = shared[i];
                copy[i].dstSet = f->interpolationSet[s]; copy[i].dstBinding = shared[i];
                copy[i].descriptorCount = 1;
            }
            vkUpdateDescriptorSets(vk.device, 0, NULL, 3, copy);
            VkImageView targetView = s>=INTERP_FRAMES+2 ? vk.interpolationFrozenView[s-INTERP_FRAMES-2] : s==INTERP_FRAMES+1 ? vk.interpolationSourceView : vk.interpolationView[s];
            VkDescriptorImageInfo target = {VK_NULL_HANDLE,targetView?targetView:vk.dummy32View,VK_IMAGE_LAYOUT_GENERAL};
            VkDescriptorImageInfo cache = {VK_NULL_HANDLE, vk.interpolationCacheView?vk.interpolationCacheView:vk.dummy32View, VK_IMAGE_LAYOUT_GENERAL};
            VkImageView sourceView=s==INTERP_FRAMES+1?vk.interpolationView[INTERP_FRAMES]:vk.interpolationSourceView;
            VkDescriptorImageInfo source = {VK_NULL_HANDLE,sourceView?sourceView:vk.dummy32View,VK_IMAGE_LAYOUT_GENERAL};
            VkDescriptorImageInfo unused16 = {VK_NULL_HANDLE, vk.scratchView, VK_IMAGE_LAYOUT_GENERAL};
            VkDescriptorImageInfo move = {VK_NULL_HANDLE,vk.hiScratchView?vk.hiScratchView:vk.dummy32View,VK_IMAGE_LAYOUT_GENERAL};
            VkDescriptorImageInfo wide16 = {VK_NULL_HANDLE, vk.wideView, VK_IMAGE_LAYOUT_GENERAL};
            VkWriteDescriptorSet w[7];
            for (int b = 2; b < SET_BINDINGS; ++b) {
                w[b - 2] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
                w[b - 2].dstSet = f->interpolationSet[s]; w[b - 2].dstBinding = (uint32_t)b;
                w[b - 2].descriptorCount = 1;
                w[b - 2].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
                w[b - 2].pImageInfo = b == 2 ? &wide16 : b == 4 ? &source : b == 5 ? &unused16 : b == 6 ? &cache : b == 7 ? &move : &target;
            }
            if (s >= INTERP_FRAMES + 1) { vkUpdateDescriptorSets(vk.device,6,w,0,NULL); continue; }
            w[6] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            w[6].dstSet = f->interpolationPicture[s]; w[6].descriptorCount = 1;
            w[6].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE; w[6].pImageInfo = &target;
            vkUpdateDescriptorSets(vk.device, 7, w, 0, NULL);
        }
    }
}

static int interpolationImages(int w, int h, int n, int wide, int capture, int fw, int fh, int mw, int mh);
static void idleDevice(void);
/* The scene's depth image and the depth of field (scene.c; further down):
 * their targets, and what a picture between needs of them. */
enum { SCENE_NARROW, SCENE_WIDE, SCENE_REPLAY, SCENE_TARGETS };
static int sceneMake(void);
static int sceneDepthImage(int t, int w, int h);
static int sceneWorkImages(int w, int h);
/* The blur's layers' pixels per PS1 pixel at n copy pixels per PS1 pixel
 * (shaders/dof.comp): one up to 3x, then enough that a layer pixel is two or
 * three of the copy's, so a blur can start small and grow with depth
 * (at 9x: "needs to be a smooth gradual transition"; on the PS1's grid the
 * smallest blur was 1.5 PS1 pixels, cross-faded in over the sharp picture).
 * XG_DOF_SCALE=<s> sets it (1: the PS1's grid, as before). */
static int dofScale(int n) {
    static int forced = -1;
    if (forced < 0) {
        const char* e = getenv("XG_DOF_SCALE");
        forced = e != NULL && atoi(e) > 0 ? atoi(e) : 0;
    }
    if (forced > 0) return forced;
    return n > 3 ? (n + 2) / 3 : 1;
}
static void sceneSets(FrameCtx* f, int t);
static void sceneBlurRecord(VkCommandBuffer cmd, FrameCtx* ctx, int primary, int x, int y, int w, int h, int second,
                            int sx, int sy, int sw, int sh, int layerX, int layerY, int n, const DofParams* p);
static int sceneLightImages(int w, int h);
static void sceneLightSets(FrameCtx* f, int t);
static int32_t sceneLightRecord(VkCommandBuffer cmd, FrameCtx* ctx, int primary, int x, int y, int w, int h, int second,
                                int sx, int sy, int sw, int sh, int layerX, int layerY, int n, const LightParams* p,
                                float centerX, float centerY);
static void sceneParticlesRecord(VkCommandBuffer cmd, FrameCtx* ctx, int primary, int x, int y, int w, int h, int second,
                                 int sx, int sy, int sw, int sh, int layerX, int layerY, int n, const LightParams* p,
                                 float centerX, float centerY, int32_t block, int brightness);
static void sceneFilmRecord(VkCommandBuffer cmd, FrameCtx* ctx, int primary, int x, int y, int w, int h, int second,
                            int sx, int sy, int sw, int sh, int layerX, int layerY, int n, const LightParams* p);
static size_t lightBlockBytes(const LightParams* p);
/* A picture between's scene draws (interpolationRender): the depth builds'
 * set 1, the replay canvas's depth image; VK_NULL_HANDLE otherwise. */
static VkDescriptorSet interpolationDepthSet;
static void interpolationPassClip(VkCommandBuffer cmd, VkDescriptorSet set, VkPipeline pipeline,
                              const void* constants, int bytes, int w, int h, uint32_t first, uint32_t count, const InterpFrame* replay, const VRect* clip) {
    VkRenderingInfo ri = {.sType = VK_STRUCTURE_TYPE_RENDERING_INFO};
    ri.renderArea.extent = (VkExtent2D){(uint32_t)w, (uint32_t)h}; ri.layerCount = 1;
    vkCmdBeginRendering(cmd, &ri);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    VkDescriptorSet sets[2] = {set, vk.effectSet};
    if (interpolationDepthSet != VK_NULL_HANDLE) sets[1] = interpolationDepthSet;
    /* The utility shader declares its source in set 1 even for a native
     * replicate pass. Bind it explicitly, rather than inherit an old draw. */
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vk.hiLayout, 0,
                            pipeline == vk.hiUtilPipeline || interpolationDepthSet != VK_NULL_HANDLE ? 2 : 1, sets, 0, NULL);
    VkViewport viewport = {0, 0, (float)w, (float)h, 0, 1};
    if (replay) {
        const HiDrawConstants* c = constants;
        viewport.width = (float)c->targetW; viewport.height = (float)c->targetH;
    }
    VkRect2D scissor = {{0, 0}, {(uint32_t)w, (uint32_t)h}};
    if (clip) {
        int n = ((const HiDrawConstants*)constants)->n;
        scissor.offset = (VkOffset2D){clip->x0*n,clip->y0*n};
        scissor.extent = (VkExtent2D){(uint32_t)(clip->x1-clip->x0+1)*n,(uint32_t)(clip->y1-clip->y0+1)*n};
    }
    vkCmdSetViewport(cmd, 0, 1, &viewport); vkCmdSetScissor(cmd, 0, 1, &scissor);
    vkCmdPushConstants(cmd, vk.hiLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, (uint32_t)bytes, constants);
    vkCmdDraw(cmd, count, 1, first, 0);
    vkCmdEndRendering(cmd);
}

static void interpolationPass(VkCommandBuffer cmd, VkDescriptorSet set, VkPipeline pipeline,
                              const void* constants, int bytes, int w, int h, uint32_t first, uint32_t count, const InterpFrame* replay) {
    interpolationPassClip(cmd,set,pipeline,constants,bytes,w,h,first,count,replay,NULL);
}

int gvkHiScale(void) {
    return vk.hiN;
}

int gvkHiWideWidth(void) {
    return vk.hiWideW;
}
int gvkHiWideHeight(void) { return vk.hiWideH; }

void gvkHiLimits(int* maxDim, uint64_t* heapBytes) {
    uint32_t d = vk.limits.maxImageDimension2D;
    uint32_t lim[4] = {vk.limits.maxFramebufferWidth, vk.limits.maxFramebufferHeight, vk.limits.maxViewportDimensions[0],
                       vk.limits.maxViewportDimensions[1]};
    for (int i = 0; i < 4; i++) {
        d = lim[i] < d ? lim[i] : d;
    }
    *maxDim = (int)d;
    uint64_t heap = 0;
    for (uint32_t i = 0; i < vk.memProps.memoryHeapCount; i++) {
        if ((vk.memProps.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) && vk.memProps.memoryHeaps[i].size > heap) {
            heap = vk.memProps.memoryHeaps[i].size;
        }
    }
    *heapBytes = heap;
}

/* An R32_UINT storage image and its view; 0 when the selected heap
 * cannot hold it (nothing is left made). */
static int createImage32Memory(VkImage* image, VkDeviceMemory* memory, VkImageView* view, int w, int h, int system) {
    *image = VK_NULL_HANDLE;
    *memory = VK_NULL_HANDLE;
    *view = VK_NULL_HANDLE;
    if (w <= 0 || h <= 0 || (uint32_t)w > vk.limits.maxImageDimension2D || (uint32_t)h > vk.limits.maxImageDimension2D) {
        return 0;
    }
    VkImageCreateInfo ii = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = VK_FORMAT_R32_UINT;
    ii.extent.width = (uint32_t)w;
    ii.extent.height = (uint32_t)h;
    ii.extent.depth = 1;
    ii.mipLevels = 1;
    ii.arrayLayers = 1;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    /* The hi-res copies are tileHiPass's attachments where the device reads
     * tile memory; they move between these images (growth, retirement), so
     * every one can be. */
    ii.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
               (vk.tileImage ? VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT : 0);
    ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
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
    VkResult allocationResult = vkAllocateMemory(vk.device, &ai, NULL, memory);
    if (allocationResult != VK_SUCCESS) {
        vkDestroyImage(vk.device, *image, NULL);
        *image = VK_NULL_HANDLE;
        *memory = VK_NULL_HANDLE;
        return 0;
    }
    VK_CHECK(vkBindImageMemory(vk.device, *image, *memory, 0));
    VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = *image;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = VK_FORMAT_R32_UINT;
    vi.subresourceRange = colorRange;
    VK_CHECK(vkCreateImageView(vk.device, &vi, NULL, view));
    return 1;
}

static int createImage32(VkImage* image, VkDeviceMemory* memory, VkImageView* view, int w, int h) {
    return createImage32Memory(image,memory,view,w,h,0);
}

static int createNativeImage32(VkImage* image, VkDeviceMemory* memory, VkImageView* view, int w, int h) {
    if (!envFlag("XG_TEST_NATIVE_IMAGE_SYSTEM") && createImage32(image,memory,view,w,h)) return 1;
    if (!createImage32Memory(image,memory,view,w,h,1)) return 0;
    gpuLog("hires: %dx%d native storage in compatible system memory; retaining every enhanced pixel",w,h);
    return 2;
}

static void destroyImage(VkImage* image, VkDeviceMemory* memory, VkImageView* view) {
    if (*view != VK_NULL_HANDLE) {
        vkDestroyImageView(vk.device, *view, NULL);
    }
    if (*image != VK_NULL_HANDLE) {
        vkDestroyImage(vk.device, *image, NULL);
    }
    if (*memory != VK_NULL_HANDLE) {
        vkFreeMemory(vk.device, *memory, NULL);
    }
    *view = VK_NULL_HANDLE;
    *image = VK_NULL_HANDLE;
    *memory = VK_NULL_HANDLE;
}

int gvkInterpolationReady(void) {
    int n = vk.hiN ? vk.hiN : 1;
    if (vk.interpolationRetry && vk.interpolationFailedN == n) {
        --vk.interpolationRetry;
        return 0;
    }
    vk.interpolationRetry = 0;
    return 1;
}

static int interpolationImages(int w, int h, int n, int wide, int capture, int fw, int fh, int mw, int mh) {
    int cw = capture ? (wide ? (vk.hiN ? vk.hiWideW : WIDE_W) : VRAM_W) : w;
    /* Keep the authored raster coordinates, but allocate only the two field
     * slots. The scratch strips stay beside them, below row512. */
    int ch = capture ? (wide ? VRAM_H+256 : VRAM_H) : fw ? VRAM_H : h;
    /* Wide replay owns a compact strip atlas; native x=960 scratch does
     * not require a full VRAM-width enhanced image. */
    if (cw < fw) cw = fw;
    if (ch < fh) ch = fh;
    /* A wide ordered step reads one wrapped 8-bit texture window at a time.
     * Rebase its owned copy to (0,0), rather than retaining empty framebuffer
     * rows around it. Frozen captures already use local coordinates. Native
     * cache-prefix replay still requires the complete source canvas. */
    int sw = wide ? (fw > 256 ? fw : 256) : cw;
    int sh = wide ? (fh > 256 ? fh : 256) : ch;
    int spill = vk.env.interpolationSpill && vk.hiWide && !vk.hiWideSystem;
    /* A larger move needs only a larger scratch image, whose contents never
     * outlive one replay: grow it alone (or rebuild everything when even
     * that fails) and keep the captured endpoints. */
    if (!spill && vk.interpolationW == w && vk.interpolationH == h && vk.interpolationN == n && vk.interpolationCanvasW >= cw && vk.interpolationCanvasH >= ch && vk.interpolationSourceW >= sw && vk.interpolationSourceH >= sh && hiScratchFor(mw*n,mh*n)) return 1;
    idleDevice();
    int changed = vk.interpolationW != 0;
    for (int i = 0; i <= INTERP_FRAMES; i++)
        destroyImage(&vk.interpolationImage[i], &vk.interpolationMemory[i], &vk.interpolationView[i]);
    destroyImage(&vk.interpolationCache, &vk.interpolationCacheMemory, &vk.interpolationCacheView);
    destroyImage(&vk.interpolationSource, &vk.interpolationSourceMemory, &vk.interpolationSourceView);
    vk.interpolationW = vk.interpolationH = vk.interpolationN = 0;
    vk.interpolationCanvasW = cw; vk.interpolationCanvasH = ch;
    vk.interpolationSourceW = sw; vk.interpolationSourceH = sh;
    const char* failText = getenv("XG_TEST_INTERPOLATION_ALLOC_FAIL");
    int failStage = failText ? atoi(failText) : 0;
    if (spill) goto failed;
    if (!createImage32(&vk.interpolationCache, &vk.interpolationCacheMemory, &vk.interpolationCacheView,5,257) ||
        failStage == 1 ||
        !hiScratchFor(mw*n,mh*n) ||
        !createImage32(&vk.interpolationImage[INTERP_FRAMES], &vk.interpolationMemory[INTERP_FRAMES],
                       &vk.interpolationView[INTERP_FRAMES], cw*n, ch*n)) {
        goto failed;
    }
    /* Ordered self-feedback reads the source repeatedly during replay.
     * Keep it with the output and copy scratch on the device; immutable
     * endpoint and frozen-version storage below can use system memory. */
    if (!createImage32(&vk.interpolationSource,&vk.interpolationSourceMemory,&vk.interpolationSourceView,sw*n,sh*n)) goto failed;
    if (failStage == 2) goto failed;
    for (int i = 0; i < INTERP_FRAMES; i++) {
        vk.interpolationSystem[i] = 0;
        if (failStage == 3 && i == 3) goto failed;
        if (!createImage32(&vk.interpolationImage[i], &vk.interpolationMemory[i], &vk.interpolationView[i], w*n, h*n)) {
            vk.interpolationSystem[i] = 1;
            if (!createImage32Memory(&vk.interpolationImage[i], &vk.interpolationMemory[i], &vk.interpolationView[i], w*n, h*n, 1)) goto failed;
        }
    }
    VkCommandBuffer cmd = recording();
    for (int i = 0; i <= INTERP_FRAMES; i++)
        imageBarrier(cmd, vk.interpolationImage[i], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                     VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                     VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT);
    imageBarrier(cmd, vk.interpolationCache, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                 VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                 VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT);
    imageBarrier(cmd, vk.interpolationSource, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                 VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                 VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT);
    vk.interpolationRetry = 0;
    vk.interpolationW = w; vk.interpolationH = h; vk.interpolationN = n;
    interpolationSets();
    if (changed) interpolationReset();
    return 1;
failed:
    for (int i = 0; i <= INTERP_FRAMES; i++)
        destroyImage(&vk.interpolationImage[i], &vk.interpolationMemory[i], &vk.interpolationView[i]);
    destroyImage(&vk.interpolationCache, &vk.interpolationCacheMemory, &vk.interpolationCacheView);
    destroyImage(&vk.interpolationSource, &vk.interpolationSourceMemory, &vk.interpolationSourceView);
    /* Reserve room for the replay canvases before abandoning smoothing.
     * A complete lossless native image can use a compatible system heap.
     * The residency flag limits this retry to one spill, never a loop. */
    if (!failStage && hiWideToSystem()) {
        if (changed) interpolationReset();
        return interpolationImages(w,h,n,wide,capture,fw,fh,mw,mh);
    }
    interpolationReset();
    vk.interpolationRetry = 60; vk.interpolationFailedN = n;
    gpuWarnOnce("interpolation-memory", "interpolation: capture workspace unavailable at %dx; retrying after 60 field frames", n);
    return 0;
}

void gvkInterpolationCapture(int slot, const InterpFrame* f) {
    if (vk.device == VK_NULL_HANDLE || slot < 0 || slot >= INTERP_FRAMES) return;
    cpuResolveFlush();
    vramFlushCpuWrites((VRect){0,0,VRAM_W-1,VRAM_H-1});
    /* Grow first: under memory pressure growth can turn upscaling off. */
    if (f->wide) hiWideRows(f->viewY+f->viewH);
    int n = vk.hiN ? vk.hiN : 1;
    int fw = f->frozen ? f->frozenRect.x1-f->frozenRect.x0+1 : 0;
    int fh = f->frozen ? f->frozenRect.y1-f->frozenRect.y0+1 : 0;
    /* Copy scratch uses local coordinates. Only its largest actual move
     * needs storage; it does not need the full capture atlas. */
    int mw = 1, mh = 1;
    for (uint32_t i = 0; i < f->opCount; i++) if (f->ops[i].kind == INTERP_OP_COPY) {
        if (f->ops[i].w > mw) mw = f->ops[i].w;
        if (f->ops[i].h > mh) mh = f->ops[i].h;
    }
    /* capture.frag also uses the move image for native cache samples,
     * addressed by destination pixel rather than by copy-local coordinates.
     * A strong wave can reach below every copy, and frozen transitions may
     * have no copies at all. Cover their clipped native destinations too;
     * the allocation is scaled, while these temporary samples are not. */
    if (!f->wide && (f->capture || f->frozenWrites)) {
        for (uint32_t i = 0; i < f->vertexCount; i++) {
            const HiVertex* v = &f->vertices[i];
            if (!(v->sample[3] & INTERP_SAMPLE_CAPTURE)) continue;
            int w = ((int)(v->clipMax & 65535) + f->viewX + n) / n;
            int h = ((int)(v->clipMax >> 16) + f->viewY + n) / n;
            if (w > mw) mw = w;
            if (h > mh) mh = h;
        }
    }
    if (!interpolationImages(f->viewW, f->viewH, n, f->wide, f->capture, fw, fh, mw, mh)) return;
    endBatch();
    if (vk.hiN) {
        if (f->wide && (vk.hiWide == VK_NULL_HANDLE || f->viewX + f->viewW > vk.hiWideW)) {
            interpolationReset(); return;
        }
        copyImage(f->wide ? vk.hiWide : vk.hiVram, f->viewX * n, f->viewY * n,
                  vk.interpolationImage[slot], 0, 0, f->viewW * n, f->viewH * n);
    } else {
        VkCommandBuffer cmd = recording();
        fullBarrier(cmd);
        HiUtilConstants c = {0}; c.n = 1; c.op = HI_OP_REPLICATE;
        c.srcKind = f->wide;
        c.src0[0] = f->viewX; c.src0[1] = f->viewY;
        interpolationPass(cmd, frame()->interpolationSet[slot], vk.hiUtilPipeline, &c, sizeof(c), f->viewW, f->viewH, 0, 3, NULL);
        vk.needBarrier = 1;
    }
}

int gvkInterpolationFreeze(int slot, int version, VRect rect, int wide) {
    if (vk.device==VK_NULL_HANDLE || slot<0 || slot>=INTERP_FRAMES || version<0 || version>=INTERP_FREEZES) return 0;
    if (wide) hiWideRows(rect.y1+1); /* first: growth can turn upscaling off */
    int k=slot*INTERP_FREEZES+version,n=vk.hiN?vk.hiN:1,w=rect.x1-rect.x0+1,h=rect.y1-rect.y0+1;
    if (vk.interpolationFrozenW[k]!=w || vk.interpolationFrozenH[k]!=h || vk.interpolationFrozenN[k]!=n) {
        idleDevice();
        destroyImage(&vk.interpolationFrozen[k],&vk.interpolationFrozenMemory[k],&vk.interpolationFrozenView[k]);
        /* System memory keeps scarce device memory for the canvases, but a
         * fade-in freezes a 64 MB capture per native frame at 12x: copying
         * them out over the bus and sampling them back held the GPU at 11 ms
         * a vblank for the fade (xg-lla). While the device heap has room
         * (deviceHeapPercent, where the budget is known) they stay there. */
        VkDeviceSize bytes=(VkDeviceSize)w*n*h*n*4;
        int percent=deviceHeapPercent(bytes), local=percent>=0 && percent<HI_TRIM_HEAP_PERCENT;
        if (!(local && createImage32(&vk.interpolationFrozen[k],&vk.interpolationFrozenMemory[k],&vk.interpolationFrozenView[k],w*n,h*n)) &&
            !createImage32Memory(&vk.interpolationFrozen[k],&vk.interpolationFrozenMemory[k],&vk.interpolationFrozenView[k],w*n,h*n,1)) return 0;
        if (local && !vk.frozenLocalLogged) { vk.frozenLocalLogged=1; gpuLog("interpolation: frozen captures in device memory (heap at %d%% of its budget with one)",percent); }
        vk.interpolationFrozenW[k]=w; vk.interpolationFrozenH[k]=h; vk.interpolationFrozenN[k]=n;
        imageBarrier(recording(),vk.interpolationFrozen[k],VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_GENERAL,
            VK_PIPELINE_STAGE_2_NONE,0,VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,VK_ACCESS_2_MEMORY_READ_BIT|VK_ACCESS_2_MEMORY_WRITE_BIT);
        interpolationSets();
    }
    endBatch();
    if (vk.hiN) copyImage(wide?vk.hiWide:vk.hiVram,rect.x0*n,rect.y0*n,vk.interpolationFrozen[k],0,0,w*n,h*n);
    else {
        VkCommandBuffer cmd=recording(); fullBarrier(cmd);
        HiUtilConstants c={0}; c.n=1; c.op=HI_OP_REPLICATE; c.srcKind=wide; c.src0[0]=rect.x0; c.src0[1]=rect.y0;
        interpolationPass(cmd,frame()->interpolationSet[INTERP_FRAMES+2+k],vk.hiUtilPipeline,&c,sizeof(c),w,h,0,3,NULL);
        vk.needBarrier=1;
    }
    return 1;
}

typedef struct {
    int32_t n, action, first, seed;
    int32_t source[2];
    uint32_t mode, window;
    int32_t feedback, frozen;
    int32_t readOffset[2];
} CaptureConstants;

static int interpolationFeedback(const HiVertex* v, VRect box) {
    int u0 = (int)fminf(v[0].u,fminf(v[1].u,v[2].u));
    int u1 = (int)fmaxf(v[0].u,fmaxf(v[1].u,v[2].u));
    int v0 = (int)fminf(v[0].v,fminf(v[1].v,v[2].v));
    int v1 = (int)fmaxf(v[0].v,fmaxf(v[1].v,v[2].v));
    if (v->texWindow || u0 < 0 || u1 > 255 || v0 < 0 || v1 > 255) { u0=v0=0; u1=v1=255; }
    else { u0=u0>0?u0-1:0; u1=u1<255?u1+1:255; v0=v0>0?v0-1:0; v1=v1<255?v1+1:255; }
    VPiece pieces[4];
    int n = vramWrap((int16_t)v->sample[0]+u0,(int16_t)(v->sample[0]>>16)+v0,u1-u0+1,v1-v0+1,pieces);
    for (int i = 0; i < n; i++) {
        VRect r = pieces[i].r;
        if (r.x0 <= box.x1 && box.x0 <= r.x1 && r.y0 <= box.y1 && box.y0 <= r.y1) return 1;
    }
    return 0;
}

/* The same native 128-halfword burst dependencies as gvkHiMove. Wide moves
 * already have snapshot semantics; both paths use only private images. */
/* Private replay images are touched only by storage-image shaders and
 * transfers. Keep vertex fetch and unrelated colour output outside these
 * dependencies; neither reads nor writes the replay workspace. */
static void interpolationBarrier(VkCommandBuffer cmd) {
    VkMemoryBarrier2 mb={.sType=VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
    mb.srcStageMask=mb.dstStageMask=VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT |
        VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
    mb.srcAccessMask=VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT;
    mb.dstAccessMask=VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT |
        VK_ACCESS_2_TRANSFER_READ_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT;
    VkDependencyInfo dep={.sType=VK_STRUCTURE_TYPE_DEPENDENCY_INFO,.memoryBarrierCount=1,.pMemoryBarriers=&mb};
    vkCmdPipelineBarrier2(cmd,&dep);
}
static void interpolationCopyImage(VkImage from,int fx,int fy,VkImage to,int tx,int ty,int w,int h) {
    VkCommandBuffer cmd=recording();interpolationBarrier(cmd);int q=gtStart(cmd,GT_COPY);
    VkImageCopy r={.srcSubresource=colorLayers,.srcOffset={fx,fy,0},.dstSubresource=colorLayers,
        .dstOffset={tx,ty,0},.extent={w,h,1}};
    vkCmdCopyImage(cmd,from,VK_IMAGE_LAYOUT_GENERAL,to,VK_IMAGE_LAYOUT_GENERAL,1,&r);gtStop(cmd,q);
    vk.needBarrier=1;
}

static void interpolationCopyReplay(VkCommandBuffer cmd, VkImage target, const InterpOp* op, int n, int wide) {
    if (wide && (op->sx+op->w<=op->dx || op->dx+op->w<=op->sx ||
                 op->sy+op->h<=op->dy || op->dy+op->h<=op->sy)) {
        /* Vulkan permits disjoint regions of the same image. Saved wave
         * strips are outside the display and need no intermediate copy. */
        interpolationCopyImage(target,op->sx*n,op->sy*n,target,op->dx*n,op->dy*n,op->w*n,op->h*n);
    } else if (wide) {
        interpolationCopyImage(target,op->sx*n,op->sy*n,vk.hiScratch,0,0,op->w*n,op->h*n);
        interpolationCopyImage(vk.hiScratch,0,0,target,op->dx*n,op->dy*n,op->w*n,op->h*n);
    } else {
        uint16_t step[VRAM_H*(VRAM_W/COPY_PIECE)];
        VRect rects[VRAM_H*(VRAM_W/COPY_PIECE)];
        int steps = vramCopySteps(op->sx,op->sy,op->dx,op->dy,op->w,op->h,step);
        for (int s = 0; s < steps; s++) {
            int nr = vramCopyStepRects(step,op->w,op->h,s,rects);
            for (int k = 0; k < nr; k++) {
                VRect r = rects[k]; VPiece p[4];
                int count = vramWrap(op->sx+r.x0,op->sy+r.y0,r.x1-r.x0+1,r.y1-r.y0+1,p);
                for (int i = 0; i < count; i++) interpolationCopyImage(target,p[i].r.x0*n,p[i].r.y0*n,vk.hiScratch,
                    (r.x0+p[i].dx)*n,(r.y0+p[i].dy)*n,(p[i].r.x1-p[i].r.x0+1)*n,(p[i].r.y1-p[i].r.y0+1)*n);
            }
            for (int k = 0; k < nr; k++) {
                VRect r = rects[k]; VPiece p[4];
                int count = vramWrap(op->dx+r.x0,op->dy+r.y0,r.x1-r.x0+1,r.y1-r.y0+1,p);
                for (int i = 0; i < count; i++) interpolationCopyImage(vk.hiScratch,(r.x0+p[i].dx)*n,(r.y0+p[i].dy)*n,target,
                    p[i].r.x0*n,p[i].r.y0*n,(p[i].r.x1-p[i].r.x0+1)*n,(p[i].r.y1-p[i].r.y0+1)*n);
            }
        }
    }
    interpolationBarrier(cmd);
}

static int interpolationRunVertices(const HiVertex* vertices, unsigned count, VkBuffer* outBuffer, VkDeviceSize* outOffset) {
    FrameCtx* ctx=frame();size_t bytes=count*sizeof(HiVertex);int chunk=0;
    while(chunk<16 && ctx->interpolationRunUsed[chunk]+bytes>VERTEX_BYTES)chunk++;
    if(chunk==16)return 0;
    HostBuffer* buffer=&ctx->interpolationRuns[chunk];
    if(buffer->buffer==VK_NULL_HANDLE)createHostBuffer(buffer,VERTEX_BYTES,VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,0);
    VkDeviceSize offset=ctx->interpolationRunUsed[chunk];
    memcpy(buffer->map+offset,vertices,bytes);ctx->interpolationRunUsed[chunk]+=bytes;
    *outBuffer=buffer->buffer;*outOffset=offset;return 1;
}
static void interpolationLocalSource(HiVertex* v, VRect source) {
    int x = (int16_t)v->sample[0] - source.x0;
    int y = (int16_t)(v->sample[0] >> 16) - source.y0;
    v->sample[0] = (uint32_t)(uint16_t)x | (uint32_t)(uint16_t)y << 16;
    v->sample[3] |= INTERP_SAMPLE_STEP_SOURCE;
}
static int interpolationRun(const HiVertex* v,const float* plane,VRect source,int x0,int y0,int x1,int y1,
                            VkBuffer* outBuffer, VkDeviceSize* outOffset) {
    HiVertex q[6];float x[4]={(float)x0,(float)x1,(float)x0,(float)x1},y[4]={(float)y0,(float)y0,(float)y1,(float)y1};
    for(int k=0;k<4;k++) {
        q[k]=*v;q[k].x=x[k];q[k].y=y[k];
        q[k].u=plane[0]*x[k]+plane[1]*y[k]+plane[2];
        q[k].v=plane[3]*x[k]+plane[4]*y[k]+plane[5];
        interpolationLocalSource(&q[k],source);
    }
    q[5]=q[3];q[3]=q[1];q[4]=q[2];
    return interpolationRunVertices(q,6,outBuffer,outOffset);
}
static void interpolationPlane(const HiVertex* v, int axis, float* p) {
    float x1=v[1].x-v[0].x,y1=v[1].y-v[0].y,x2=v[2].x-v[0].x,y2=v[2].y-v[0].y;
    float a=axis?v[0].v:v[0].u,b=axis?v[1].v:v[1].u,c=axis?v[2].v:v[2].u;
    float det=x1*y2-y1*x2;
    p[0]=((b-a)*y2-(c-a)*y1)/det;
    p[1]=((c-a)*x1-(b-a)*x2)/det;
    p[2]=a-p[0]*v[0].x-p[1]*v[0].y;
}
static int hiBatchDisjoint(const HiVertex* v,uint32_t count);
static int hiTrianglesDisjoint(const HiVertex*,const HiVertex*);
static int hiSceneTriangle(const HiVertex* v);
static VkRect2D hiMsaaScissor(const HiVertex* vertices, uint32_t count, int raster, int w, int h);
static VkPipeline hiMsaaPipeline(int samples, int depth, int coarse, int wide);
static void hiMsaaDraw(VkCommandBuffer cmd, VkPipeline pipeline, VkDescriptorSet target, VkDescriptorSet depth,
                       VkRect2D clip, HiDrawConstants* c, int samples, uint32_t first, uint32_t count);
static void hiOrderedMsaaDraw(FrameCtx* f, const HiVertex* v, VkDeviceSize offset, uint32_t count,
                              int w, int h, int wide, VkDescriptorSet target, VkDescriptorSet depth,
                              const HiDrawConstants* draw, VkPipeline pipeline, int samples);
static int replayRectsMeet(VRect a,VRect b) {
    return a.x0<=b.x1 && b.x0<=a.x1 && a.y0<=b.y1 && b.y0<=a.y1;
}

/* Adjacent wave primitives can share a pass when none reads a destination
 * written by the group. Sources stay in place; no extra snapshot/copy is
 * needed. Conservative enhanced bounds also cover fractional edge samples. */
static uint32_t interpolationWideParallel(const HiVertex* vertices,uint32_t first,uint32_t limit) {
    if(vk.env.serialReplay)return first;
    VRect sources[64],destinations[64];unsigned used=0;
    uint32_t end=first;
    while(end<limit && used<64) {
        const HiVertex* v=vertices+end;VRect source;
        if(!(v->sample[3]&INTERP_SAMPLE_EVOLVING) || !interpCaptureRect(v,&source))break;
        VRect dest={(int)floorf(fminf(v[0].x,fminf(v[1].x,v[2].x)))-1,
            (int)floorf(fminf(v[0].y,fminf(v[1].y,v[2].y)))-1,
            (int)ceilf(fmaxf(v[0].x,fmaxf(v[1].x,v[2].x)))+1,
            (int)ceilf(fmaxf(v[0].y,fmaxf(v[1].y,v[2].y)))+1};
        if(replayRectsMeet(source,dest))break;
        int conflict=0;
        for(unsigned i=0;i<used;i++)
            if(replayRectsMeet(source,destinations[i]) || replayRectsMeet(dest,sources[i]) ||
               (!vk.interlock && !hiTrianglesDisjoint(v,vertices+first+i*3))) { conflict=1;break; }
        if(conflict)break;
        sources[used]=source;destinations[used++]=dest;end+=3;
    }
    return used>1?end:first;
}

static int interpolationWideReplay(VkCommandBuffer cmd, VkDescriptorSet set, const HiDrawConstants* c,
                                    int w, int h, uint32_t first, const HiVertex* v, const InterpFrame* f) {
    int32_t rows[8+8*VRAM_H]; VRect box;
    if (!gp0InterpolationSpans(v,rows,&box)) {
        /* A fractional intermediate can cover enhanced samples while its
         * integer triangle is empty. Own the source before drawing it. */
        VRect source; if (!interpCaptureRect(v,&source)) return 0;
        interpolationCopyImage(vk.interpolationImage[INTERP_FRAMES],source.x0*c->n,source.y0*c->n,vk.interpolationSource,
            0,0,(source.x1-source.x0+1)*c->n,(source.y1-source.y0+1)*c->n);
        interpolationBarrier(cmd);
        HiVertex q[3]; memcpy(q,v,sizeof(q));
        for (int i=0;i<3;i++) interpolationLocalSource(&q[i],source);
        VkBuffer buffer;VkDeviceSize offset;
        if (!interpolationRunVertices(q,3,&buffer,&offset)) return 0;
        vkCmdBindVertexBuffers(cmd,0,1,&buffer,&offset);
        interpolationPass(cmd,set,vk.interpolationWidePipeline,c,sizeof(*c),w,h,0,3,f); return 1;
    }
    if (!vk.interpolationSteps) vk.interpolationSteps=malloc(WIDE_W*VRAM_H*sizeof(uint32_t));
    if(!vk.interpolationSteps)return 0;
    int overlap=0,last=interpCaptureSteps(v,rows,box,vk.interpolationSteps,c->n,&overlap);
    uint32_t* map=vk.interpolationSteps;int bw=box.x1-box.x0+1;
    if(last<0)return 0;
    if(!last&&!(c->n>1&&overlap)){interpolationPass(cmd,set,vk.interpolationWidePipeline,c,sizeof(*c),w,h,first,3,f);return 1;}
    float uvPlanes[6]; interpolationPlane(v,0,uvPlanes); interpolationPlane(v,1,uvPlanes+3);
    for (int step=0; step<=last; step++) {
        VRect source; interpCaptureRect(v,&source);
        interpolationCopyImage(vk.interpolationImage[INTERP_FRAMES],source.x0*c->n,source.y0*c->n,vk.interpolationSource,
            0,0,(source.x1-source.x0+1)*c->n,(source.y1-source.y0+1)*c->n);
        interpolationBarrier(cmd);
        VkBuffer runBuffer=VK_NULL_HANDLE;VkDeviceSize runOffset=0;uint32_t runCount=0;
        for (int y=box.y0; y<=box.y1; y++) {
            const int32_t* r=rows+8+(y-rows[0])*8;
            for (int x=r[0]; x<=r[1];) {
                if (map[(y-box.y0)*bw+x-box.x0]!=(uint32_t)step) { x++; continue; }
                int x0=x++;
                while (x<=r[1] && map[(y-box.y0)*bw+x-box.x0]==(uint32_t)step) x++;
                VkBuffer nextBuffer;VkDeviceSize nextOffset;
                if(!interpolationRun(v,uvPlanes,source,x0,y,x,y+1,&nextBuffer,&nextOffset))return 0;
                if(runCount && nextBuffer!=runBuffer) {
                    vkCmdBindVertexBuffers(cmd,0,1,&runBuffer,&runOffset);
                    interpolationPass(cmd,set,vk.interpolationWidePipeline,c,sizeof(*c),w,h,0,runCount,f);interpolationBarrier(cmd);runCount=0;
                }
                if(!runCount){runBuffer=nextBuffer;runOffset=nextOffset;}
                runCount+=6;
            }
        }
        if(runCount) {
            vkCmdBindVertexBuffers(cmd,0,1,&runBuffer,&runOffset);
            interpolationPass(cmd,set,vk.interpolationWidePipeline,c,sizeof(*c),w,h,0,runCount,f);
        }
        interpolationBarrier(cmd);
    }
    return 1;
}

/* A cold cache and sources untouched since its reset make cached reads
 * identical to an immutable copy. Prove that for the complete draw order;
 * strong/self-overlapping waves retain the serialized cache replay. */
static int interpolationNativePrefix(const InterpFrame* f, const HiVertex* vertices, uint32_t count) {
    if (f->wide || !f->capture || f->frozen || vk.env.interpolationOrdered) return 0;
    VRect written[INTERP_MAX_VERTICES/3];
    uint32_t operation=0, used=0;
    int cold=0;
    for (uint32_t first=0; first<count; first+=3) {
        while (operation<f->opCount && f->ops[operation].vertex==first) {
            const InterpOp* op=&f->ops[operation++];
            if (op->kind==INTERP_OP_CACHE) { cold=!op->w; used=0; }
            else if (op->kind==INTERP_OP_COPY) {
                /* Authored copies follow their cache reset, before reads. */
                if (used) return 0;
            } else return 0;
        }
        const HiVertex* v=vertices+first;
        VRect box; int32_t rows[8+8*VRAM_H];
        if (!gp0InterpolationSpans(v,rows,&box)) continue;
        if (v->sample[3]&INTERP_SAMPLE_EVOLVING) {
            VRect source;
            if (!cold || !interpCaptureRect(v,&source)) return 0;
            for (uint32_t i=0; i<=used; i++) {
                VRect r=i==used?box:written[i];
                if (source.x0<=r.x1 && r.x0<=source.x1 && source.y0<=r.y1 && r.y0<=source.y1) return 0;
            }
        }
        if (cold) written[used++]=box;
    }
    return 1;
}

/* The seam fringe the native copy gives each opaque projected triangle (gp0SealTriangle), given to
 * the replayed ones too (xg-ugy.9): without it every picture between two native ones drew the
 * room's silhouettes up to a native pixel inside theirs, and edges against the dark past a room
 * flickered with motion smoothing (seen with the free camera looking down into rooms). The strips
 * follow their triangle; the operations (opAt, from f->ops) and the scene's end move with the
 * vertices. Captured and frozen pictures are replayed as recorded. Every vertex loses its seal
 * mark (DRAW_SEAL_MASK). Returns the new vertex count. */
static int interpolationSealReplay(const InterpFrame* f, HiVertex* v, int count, uint32_t* opAt, uint32_t* sceneEnd) {
    static HiVertex* out;
    int marked = 0;
    for (int i = 0; i < count; i += 3) marked |= (v[i].mode & DRAW_SEAL_MASK) != 0;
    if (marked && hiresSeamGuard() && !f->capture && !f->frozen && !out) out = malloc(INTERP_MAX_VERTICES * sizeof(*out));
    if (!marked || !hiresSeamGuard() || f->capture || f->frozen || !out) {
        for (int i = 0; i < count; i++) v[i].mode &= ~DRAW_SEAL_MASK;
        return count;
    }
    int n = 0, depth = f->sceneBlur || f->sceneLight;
    uint32_t o = 0;
    for (int i = 0; i < count; i += 3) {
        while (o < f->opCount && f->ops[o].vertex == (uint32_t)i) opAt[o++] = (uint32_t)n;
        if (f->sceneEnd == (uint32_t)i) *sceneEnd = (uint32_t)n;
        unsigned perimeter = (v[i].mode & DRAW_SEAL_MASK) >> DRAW_SEAL_SHIFT;
        HiVertex tri[3], sealed[21];
        for (int k = 0; k < 3; k++) { tri[k] = v[i + k]; tri[k].mode &= ~DRAW_SEAL_MASK; }
        int m = perimeter ? gp0SealTriangle(tri, sealed, perimeter, depth) : 3;
        if (m <= 3) { m = 3; memcpy(sealed, tri, sizeof(tri)); }
        if (n + m > INTERP_MAX_VERTICES) { /* no room: replayed as recorded */
            for (uint32_t k = 0; k < f->opCount; k++) opAt[k] = f->ops[k].vertex;
            *sceneEnd = f->sceneEnd;
            for (int k = 0; k < count; k++) v[k].mode &= ~DRAW_SEAL_MASK;
            return count;
        }
        memcpy(out + n, sealed, (size_t)m * sizeof(*out));
        n += m;
    }
    while (o < f->opCount) opAt[o++] = (uint32_t)n;
    if (f->sceneEnd >= (uint32_t)count) *sceneEnd = (uint32_t)n;
    memcpy(v, out, (size_t)n * sizeof(*v));
    return n;
}

static int interpolationRender(const GpuDisplay* d, double vblank, PresentConstants* pc, int sample) {
    if (!interpolationEnabled()) return 0;
    int before, after; double alpha;
    const InterpFrame* f = sample ? interpolationSample(d, vblank, &before, &after, &alpha) :
        interpolationPicture(d, vblank, &before, &after, &alpha);
    if (!f) return 0;
    const InterpFrame* current = interpolationFrame(after);
    if (pc->src != current->wide || pc->disp[0] < current->viewX || pc->disp[1] < current->viewY ||
        pc->disp[0] + pc->disp[2] > current->viewX + current->viewW ||
        pc->disp[1] + pc->disp[3] > current->viewY + current->viewH) {
        interpolationReport("native", "display-viewport-change", vblank, -1); return 0;
    }
    if (!vk.interpolationW || f->viewW != vk.interpolationW || f->viewH != vk.interpolationH) {
        interpolationReport("native", "replay-target-size", vblank, -1); return 0;
    }
    int slot;
    uint32_t motionKinds = interpFramesMotionKinds(f, interpolationFrame(after));
    if (alpha <= 0 || !motionKinds) slot = before;
    else if (alpha >= 1) slot = after;
    else {
        slot = INTERP_FRAMES;
        if (!vk.interpolationVertices) vk.interpolationVertices = malloc(INTERP_MAX_VERTICES * sizeof(HiVertex));
        int count = interpFrameVertices(f, interpolationFrame(after), alpha, vk.interpolationVertices, INTERP_MAX_VERTICES);
        if (!count) { interpolationReport("native", "replay-vertices", vblank, alpha); return 0; }
        for (int i = 0; i < count; i += 3) {
            HiVertex* v = &vk.interpolationVertices[i];
            if (!(v->sample[3] & INTERP_SAMPLE_CAPTURE)) continue;
            gp0InterpolationTransitionBounds(v);
            VRect sampled;
            if (!interpCaptureRect(v,&sampled)) { interpolationReport("native","capture-uv-bounds",vblank,alpha); return 0; }
            int w=vk.interpolationCanvasW,h=vk.interpolationCanvasH;
            if (!(v->sample[3]&INTERP_SAMPLE_EVOLVING)) {
                VRect rect=f->frozenRects[v->sample[3]>>24]; w=rect.x1-rect.x0+1; h=rect.y1-rect.y0+1;
            }
            if (sampled.x0<0 || sampled.y0<0 || sampled.x1>=w || sampled.y1>=h) {
                interpolationReport("native","capture-source-bounds",vblank,alpha); return 0;
            }
        }
        static uint32_t opAt[INTERP_MAX_OPS]; /* where each operation runs in the (sealed) replay */
        uint32_t sceneEnd = f->sceneEnd;
        for (uint32_t o = 0; o < f->opCount; o++) opAt[o] = f->ops[o].vertex;
        count = interpolationSealReplay(f, vk.interpolationVertices, count, opAt, &sceneEnd);
        /* A scene blurred by its depth (scene.c): the picture between gets the
         * same, at the same point of the replay. The scene itself must be
         * plain: no captures, and no frozen source, copy or triangle that
         * reads one before the scene's end. A frozen picture laid over it
         * afterwards (the transition a room starts under, black until the
         * room fades in: its triangles and their frozen source, all in the
         * UI) is drawn over the lit and blurred scene, as in the native
         * frame. The rest show the native picture,
         * which has its effects. The images first: making them can hand the
         * frame over, which must not happen once the replay is being
         * recorded. */
        int blurAt = -1;
        DofParams blur = f->fx.dof;
        LightParams lit = f->fx.light;
        lit.rangeMeasure = 0; /* a picture between: shown with its frame's line, not measured again */
        if (f->sceneBlur || f->sceneLight || f->sceneFilm) {
            int plain = !f->capture && vk.hiN != 0 && sceneEnd <= (uint32_t)count;
            for (uint32_t o = 0; plain && o < f->opCount; o++)
                if (f->ops[o].kind != INTERP_OP_FROZEN || f->ops[o].vertex < f->sceneEnd) plain = 0;
            for (uint32_t i = 0; plain && i < sceneEnd; i += 3)
                if (vk.interpolationVertices[i].sample[3] & (INTERP_SAMPLE_CAPTURE | INTERP_SAMPLE_EVOLVING | INTERP_SAMPLE_NATIVE_CACHE)) plain = 0;
            if (!plain || !sceneMake() ||
                !sceneDepthImage(SCENE_REPLAY, vk.interpolationCanvasW * vk.interpolationN, vk.interpolationCanvasH * vk.interpolationN) ||
                (f->sceneBlur && !sceneWorkImages(f->viewW * dofScale(vk.interpolationN), f->viewH * dofScale(vk.interpolationN))) ||
                ((f->sceneLight || f->sceneFilm) && !sceneLightImages(f->viewW, f->viewH))) {
                interpolationReport("native", f->sceneBlur ? "depth-of-field-replay" : "scene-lighting-replay", vblank, alpha); return 0;
            }
            blurAt = (int)sceneEnd;
            /* The focus, the view and the strengths move with the picture. */
            const InterpFrame* next = interpolationFrame(after);
            float a = (float)alpha;
            if (f->sceneBlur && next->sceneBlur) blur.focus += a * (next->fx.dof.focus - blur.focus);
            if (f->sceneLight && next->sceneLight) {
                const LightParams* to = &next->fx.light;
                float up[3], length = 0;
                for (int k = 0; k < 3; k++) { up[k] = lit.up[k] + a * (to->up[k] - lit.up[k]); length += up[k] * up[k]; }
                length = sqrtf(length);
                if (length > 1.0e-4f) for (int k = 0; k < 3; k++) lit.up[k] = up[k] / length;
                lit.focus += a * (to->focus - lit.focus);
                lit.screenZ += a * (to->screenZ - lit.screenZ);
                lit.top += a * (to->top - lit.top); lit.shade += a * (to->shade - lit.shade);
                lit.bounce += a * (to->bounce - lit.bounce); lit.glow += a * (to->glow - lit.glow);
                lit.fogMost += a * (to->fogMost - lit.fogMost); lit.grade += a * (to->grade - lit.grade);
                lit.shadow += a * (to->shadow - lit.shadow);
                float sun[3]; length = 0;
                for (int k = 0; k < 3; k++) { sun[k] = lit.sun[k] + a * (to->sun[k] - lit.sun[k]); length += sun[k] * sun[k]; }
                length = sqrtf(length);
                if (length > 1.0e-4f) for (int k = 0; k < 3; k++) lit.sun[k] = sun[k] / length;
                /* The particles drift on with the picture's time (not across the
                 * hour their time repeats over), and keep their places in the room. */
                if (lit.particles > 0 && to->particles > 0) {
                    if (to->particleTime >= lit.particleTime) lit.particleTime += a * (to->particleTime - lit.particleTime);
                    for (int i = 0; i < 3; i++) {
                        for (int j = 0; j < 3; j++) lit.roomRot[i][j] += a * (to->roomRot[i][j] - lit.roomRot[i][j]);
                        lit.roomTrans[i] += a * (to->roomTrans[i] - lit.roomTrans[i]);
                    }
                }
                /* The actors' ground points move with them; their order is the actors'. */
                if (to->figures == lit.figures)
                    for (int k = 0; k < lit.figures; k++)
                        for (int i = 0; i < 3; i++) lit.figure[k][i] += a * (to->figure[k][i] - lit.figure[k][i]);
            }
        }
        if (!vk.interpolationSpans) vk.interpolationSpans = malloc(SPAN_BYTES);
        if (!vk.interpolationSpans) return 0;
        uint32_t spanCount = 0;
        if (f->frozenWrites && !f->wide) for (int i=0;i<count;i++)
            if ((vk.interpolationVertices[i].sample[3]&INTERP_SAMPLE_CAPTURE) && !(vk.interpolationVertices[i].sample[3]&INTERP_SAMPLE_EVOLVING))
                vk.interpolationVertices[i].sample[3] |= INTERP_SAMPLE_NATIVE_CACHE;
        if (f->capture || f->frozen) for (int i = 0; i < count; i++) {
            HiVertex* v = &vk.interpolationVertices[i];
            v->x += f->viewX; v->y += f->viewY;
            v->clipMin += (uint32_t)f->viewX | (uint32_t)f->viewY << 16;
            v->clipMax += (uint32_t)f->viewX | (uint32_t)f->viewY << 16;
        }
        int nativePrefix=interpolationNativePrefix(f,vk.interpolationVertices,(uint32_t)count);
        if (nativePrefix) for (int i=0;i<count;i++)
            if (vk.interpolationVertices[i].sample[3]&INTERP_SAMPLE_EVOLVING)
                vk.interpolationVertices[i].sample[3] |= INTERP_SAMPLE_UNCACHED|INTERP_SAMPLE_STEP_SOURCE;
        for (int i = 0; i < count; i += 3) {
            HiVertex* v = &vk.interpolationVertices[i];
            if (!(v->sample[3] & (INTERP_SAMPLE_EVOLVING|INTERP_SAMPLE_NATIVE_CACHE))) continue;
            int32_t rows[8+8*VRAM_H]; VRect box;
            int ints = gp0InterpolationSpans(v,rows,&box);
            if ((size_t)(spanCount+ints+f->pixelCount)*4 > SPAN_BYTES) {
                interpolationReport("native","replay-span-capacity",vblank,alpha); return 0;
            }
            for (int k = 0; k < 3; k++) { v[k].sample[1] = spanCount; v[k].sample[2] = ints != 0; }
            if (ints) memcpy(vk.interpolationSpans+spanCount,rows,(size_t)ints*4);
            spanCount += ints;
        }
        int nativeBatch=!vk.hiN && !f->wide && f->capture && !nativePrefix;
        uint32_t batchBase=spanCount;
        if (nativeBatch) spanCount+=(uint32_t)count/3*5;
        size_t vb = (size_t)count*sizeof(HiVertex), pb = (size_t)f->pixelCount*4, sb = (size_t)spanCount*4;
        endBatch();
        if (vb > frameVertexBytes || pb+sb > SPAN_BYTES) return 0;
        size_t lb = f->sceneLight && (f->fx.light.all || f->fx.light.shadow > 0 || f->fx.light.fogMost > 0 || f->fx.light.particles > 0)
                        ? lightBlockBytes(&f->fx.light) : 0; /* lightBlock's */
        uint32_t packOffsets[INTERP_PACK_PAGES];
        unsigned packCount = 0;
        uint64_t uploadStart = vk.resUploadBytes;
        if (f->packPages) for (unsigned i = 0; i < INTERP_PACK_PAGES; ++i) {
            if (!(f->packPages & (UINT64_C(1) << i))) continue;
            const TextureSample* page = interpolationPackPage(i);
            size_t pixels = (size_t)page->w * page->h * page->scale * page->scale;
            int64_t offset = resPlace(page, pixels, RES_REPLAY_IMAGE);
            if (offset < 0) {
                interpolationReport("native", "replay-pack-capacity", vblank, alpha);
                return 0;
            }
            packOffsets[i] = (uint32_t)offset;
            ++packCount;
        }
        if (frame()->vertexUsed+vb > frameVertexBytes || frame()->spanUsed+pb+sb+lb > SPAN_BYTES) {
            if(vk.presentAcquired)return 0;
            submitFrame(NULL,NULL);
        }
        VkCommandBuffer cmd = recording(); FrameCtx* ctx = frame();
        if (packCount) resFlush(ctx);
        uint32_t base = (uint32_t)(ctx->spanUsed/4);
        size_t mb = (size_t)f->mipCount * sizeof(uint32_t);
        if (ctx->spanUsed + pb + sb + lb + mb > SPAN_BYTES) mb = 0;
        uint32_t mipBase = base + f->pixelCount + spanCount;
        if (nativeBatch) for (int i=0;i<count;i+=3) {
            const HiVertex* v=vk.interpolationVertices+i;
            uint32_t* entry=(uint32_t*)(vk.interpolationSpans+batchBase+i/3*5);
            entry[0]=v->sample[2]?base+f->pixelCount+v->sample[1]:UINT32_MAX;
            entry[1]=v->mode;entry[2]=v->texWindow;entry[3]=v->sample[0];
            VRect box;int32_t rows[8+8*VRAM_H];
            entry[4]=gp0InterpolationSpans(v,rows,&box)?(uint32_t)interpolationFeedback(v,box):0;
        }
        uint32_t* framePixels = (uint32_t*)(ctx->spans.map + ctx->spanUsed);
        if (pb) memcpy(framePixels, f->pixels, pb);
        if (sb) memcpy(ctx->spans.map+ctx->spanUsed+pb,vk.interpolationSpans,sb);
        if (mb) memcpy(ctx->spans.map+ctx->spanUsed+pb+sb,f->mipWords,mb);
        ctx->spanUsed += pb+sb+mb;
        unsigned mipTriangles = 0, baseOnlyTriangles = 0;
        for (int i = 0; i < count; i++) {
            HiVertex* v = &vk.interpolationVertices[i];
            if (v->sample[3] && !(v->sample[3]&INTERP_SAMPLE_CAPTURE)) {
                if (!(v->sample[3] & INTERP_SAMPLE_RESIDENT)) v->sample[0] += base;
                else if (v->sample[3] & INTERP_SAMPLE_PALETTE) {
                    uint32_t header = v->sample[0];
                    framePixels[header] = packOffsets[f->pixels[header]];
                    v->sample[0] += base;
                } else v->sample[0] = packOffsets[v->sample[0]];
                if (v->sample[3] & INTERP_SAMPLE_MIPS) {
                    if (mb && !(v->wideEdge & INTERP_MIP_BASE_ONLY)) {
                        v->wideEdge += mipBase;
                        mipTriangles += i % 3 == 0;
                    } else {
                        v->wideEdge |= INTERP_MIP_BASE_ONLY;
                        baseOnlyTriangles += i % 3 == 0;
                    }
                }
            }
            else if (v->sample[3]&(INTERP_SAMPLE_EVOLVING|INTERP_SAMPLE_NATIVE_CACHE)) v->sample[1] += base+f->pixelCount;
        }
        memcpy(ctx->vertices.map+ctx->vertexUsed,vk.interpolationVertices,vb);
        VkDeviceSize offset = ctx->vertexUsed;
        ctx->vertexUsed += vb;
        ctx->vertexUsed = (ctx->vertexUsed+sizeof(GpuVertex)-1)/sizeof(GpuVertex)*sizeof(GpuVertex);
        interpolationBarrier(cmd);
        uint32_t rgb = f->background;
        uint32_t r = (rgb&255u)>>3, g = (rgb>>8&255u)>>3, b = (rgb>>16&255u)>>3;
        VkClearColorValue clear = {.uint32={(r<<3|r>>2)|(g<<3|g>>2)<<8|(b<<3|b>>2)<<16,0,0,0}};
        vkCmdClearColorImage(cmd,vk.interpolationImage[slot],VK_IMAGE_LAYOUT_GENERAL,&clear,1,&colorRange);
        if (blurAt >= 0) {
            VkClearColorValue nothing = {.uint32 = {0xFFFFFFFFu, 0, 0, 0}}; /* dof.comp DEPTH_FAR */
            vkCmdClearColorImage(cmd, vk.scene.depth[SCENE_REPLAY], VK_IMAGE_LAYOUT_GENERAL, &nothing, 1, &colorRange);
            sceneSets(ctx, SCENE_REPLAY);
            if (f->sceneLight || f->sceneFilm) sceneLightSets(ctx, SCENE_REPLAY);
        }
        interpolationBarrier(cmd);
        vkCmdBindVertexBuffers(cmd,0,1,&ctx->vertices.buffer,&offset);
        HiDrawConstants c = {.n = vk.interpolationN, .color = vk.hiN ? vk.hiColor : HIRES_COLOR_DITHER_1X,
                             .targetW = vk.interpolationCanvasW * vk.interpolationN,
                             .targetH = vk.interpolationCanvasH * vk.interpolationN,
                             .ditherX = f->viewX, .ditherY = f->viewY, .rasterScale = 1};
        int canvasW = c.targetW, canvasH = c.targetH;
        if (f->capture || f->frozen) {
            c.targetW = (f->wide?(vk.hiN?vk.hiWideW:WIDE_W):VRAM_W)*vk.interpolationN;
            c.targetH = (f->wide?WIDE_H:VRAM_H)*vk.interpolationN;
            c.ditherX = c.ditherY = 0;
        }
        /* Keep the replay canvas, effects and copies on the display grid.
         * Only eligible scene runs use a smaller raster. The coarse shader
         * expands each covered sample within its native pixel as on a live
         * frame, so the viewport translation does not shift the raster. */
        int raster = hiresSceneScaleNow();
        int reduced = raster < c.n;
        int coarseW = canvasW / c.n * raster, coarseH = canvasH / c.n * raster;
        int coarseViewportW = reduced ? hiViewportSize(c.targetW / c.n * raster) : 0;
        int coarseViewportH = reduced ? hiViewportSize(c.targetH / c.n * raster) : 0;
        int samples = hiresSceneMsaaNow();
        /* Ordinary snapshots own their source texels. Their private target
         * can take the same ordered lists as a live batch. Captures with
         * evolving sources still need the per-operation replay below. */
        int orderedReplay = vk.orderedEnabled && !f->capture && !f->frozen;
        unsigned coarseTriangles = 0, aaTriangles = 0;
        uint32_t operation = 0, first = 0;
        while (first < (uint32_t)count || operation < f->opCount) {
            int sourceChanged=0;
            while (operation < f->opCount && opAt[operation] == first) {
                const InterpOp* op = &f->ops[operation++];
                if (op->kind == INTERP_OP_CACHE) {
                    if (nativePrefix) { sourceChanged=1; continue; }
                    CaptureConstants cc = {.n=vk.interpolationN,.seed=op->w?(int)(base+op->data):-1};
                    interpolationPass(cmd,ctx->interpolationSet[slot],vk.capturePipeline,&cc,sizeof(cc),1,1,0,3,NULL);
                    interpolationBarrier(cmd);
                } else if (op->kind==INTERP_OP_FROZEN) {
                    VRect r=f->frozenRects[op->data];
                    interpolationCopyImage(vk.interpolationFrozen[before*INTERP_FREEZES+op->data],0,0,vk.interpolationSource,0,0,
                        (r.x1-r.x0+1)*vk.interpolationN,(r.y1-r.y0+1)*vk.interpolationN);
                    interpolationBarrier(cmd);
                } else {
                    interpolationCopyReplay(cmd,vk.interpolationImage[slot],op,vk.interpolationN,f->wide);
                    sourceChanged=1;
                }
            }
            if (nativePrefix && sourceChanged) {
                interpolationCopyImage(vk.interpolationImage[slot],0,0,vk.interpolationSource,0,0,canvasW,canvasH);
                interpolationBarrier(cmd);
            }
            if (first >= (uint32_t)count) break;
            const HiVertex* v = &vk.interpolationVertices[first];
            if (nativeBatch && (v->sample[3]&INTERP_SAMPLE_EVOLVING)) {
                uint32_t end=first+3,limit=operation<f->opCount?opAt[operation]:(uint32_t)count;
                while (end<limit && (vk.interpolationVertices[end].sample[3]&INTERP_SAMPLE_EVOLVING)) end+=3;
                CaptureConstants cc={.n=1,.action=3,.first=(int)(base+f->pixelCount+batchBase+first/3*5),.seed=(int)((end-first)/3)};
                interpolationPass(cmd,ctx->interpolationSet[slot],vk.capturePipeline,&cc,sizeof(cc),1,1,0,3,NULL);
                interpolationBarrier(cmd);first=end;continue;
            }
            if (!nativePrefix && (v->sample[3]&(INTERP_SAMPLE_EVOLVING|INTERP_SAMPLE_NATIVE_CACHE))) {
                if (!f->wide) {
                    if (v->sample[2]) {
                        VRect box; int32_t rows[8+8*VRAM_H]; gp0InterpolationSpans(v,rows,&box);
                        CaptureConstants cc = {.n=vk.interpolationN,.action=1,.first=(int)v->sample[1],
                            .source={(int16_t)v->sample[0],(int16_t)(v->sample[0]>>16)},.mode=v->mode,.window=v->texWindow,
                            .feedback=interpolationFeedback(v,box)};
                        if (v->sample[3]&INTERP_SAMPLE_NATIVE_CACHE) {
                            VRect r=f->frozenRects[v->sample[3]>>24];
                            cc.frozen=1; cc.source[0]=(v->tex&15)*64; cc.source[1]=((v->tex>>4)&1)*256;
                            cc.readOffset[0]=-r.x0; cc.readOffset[1]=-r.y0; cc.feedback=0;
                        }
                        interpolationPass(cmd,ctx->interpolationSet[slot],vk.capturePipeline,&cc,sizeof(cc),1,1,0,3,NULL);
                        interpolationBarrier(cmd);
                    } else {
                        CaptureConstants cc = {.action=2};
                        interpolationPass(cmd,ctx->interpolationSet[slot],vk.capturePipeline,&cc,sizeof(cc),1,1,0,3,NULL);
                        interpolationBarrier(cmd);
                    }
                    interpolationPass(cmd,ctx->interpolationSet[slot],vk.hiDrawPipeline,&c,sizeof(c),canvasW,canvasH,first,3,f);
                } else {
                    uint32_t limit=operation<f->opCount?opAt[operation]:(uint32_t)count;
                    uint32_t parallel=interpolationWideParallel(vk.interpolationVertices,first,limit);
                    if(parallel>first) {
                        VkPipeline pipeline=hiBatchDisjoint(v,parallel-first)?vk.interpolationWidePipeline:vk.hiWidePipeline;
                        interpolationPass(cmd,ctx->interpolationSet[INTERP_FRAMES+1],pipeline,&c,sizeof(c),canvasW,canvasH,first,parallel-first,f);
                        interpolationBarrier(cmd);first=parallel;continue;
                    }
                    if(!interpolationWideReplay(cmd,ctx->interpolationSet[INTERP_FRAMES+1],&c,canvasW,canvasH,first,v,f)) {
                        interpolationBarrier(cmd);vk.needBarrier=1;interpolationReport("native","replay-run-capacity",vblank,alpha);return 0;
                    }
                    vkCmdBindVertexBuffers(cmd,0,1,&ctx->vertices.buffer,&offset);
                }
                interpolationBarrier(cmd); first += 3;
            } else {
                uint32_t end = first+3, limit = operation < f->opCount ? opAt[operation] : (uint32_t)count;
                /* The scene's triangles store their depth too, up to where it
                 * ended; there the canvas is blurred, and the rest (the UI)
                 * is drawn over it as in the native frame. */
                int inScene = blurAt >= 0 && first < (uint32_t)blurAt;
                if (inScene && limit > (uint32_t)blurAt) limit = (uint32_t)blurAt;
                int scene = (reduced || samples) && hiSceneTriangle(v);
                int coarse = reduced && scene;
                int msaa = samples && scene;
                /* The coarse shader can expand straight into the private
                 * copy. A list would append and resolve a node for every
                 * expanded pixel and cost more on the sampled scene. */
                int useLists = orderedReplay && !coarse && (!inScene || vk.orderedDepthState > 0);
                if (vk.interlock || useLists || msaa) while (end < limit) {
                    const HiVertex* next = vk.interpolationVertices + end;
                    if ((!nativePrefix && (next->sample[3] & (INTERP_SAMPLE_EVOLVING | INTERP_SAMPLE_NATIVE_CACHE))) ||
                        ((reduced || samples) && hiSceneTriangle(next) != scene) ||
                        (msaa && next->rasterShift != v->rasterShift)) break;
                    end += 3;
                }
                VkPipeline pipeline = coarse ? (f->wide ? vk.hiWideCoarsePipeline : vk.hiCoarsePipeline)
                                             : (f->wide ? vk.hiWidePipeline : vk.hiDrawPipeline);
                HiDrawConstants draw = c;
                if (coarse) {
                    draw.rasterScale = raster;
                    draw.targetW = coarseViewportW;
                    draw.targetH = coarseViewportH;
                    coarseTriangles += (end - first) / 3;
                }
                if (inScene) {
                    pipeline = vk.scene.draw[f->wide != 0][coarse][0];
                    draw.depthW = canvasW; draw.depthH = canvasH;
                }
                VkPipeline aaPipeline = msaa ? hiMsaaPipeline(samples, inScene, coarse, f->wide != 0) : VK_NULL_HANDLE;
                if (msaa && !aaPipeline) {
                    /* Let the next live draws and their new snapshots agree
                     * on the fallback if this sample count failed to set up. */
                    vk.needBarrier = 1;
                    interpolationReport("native", "scene-msaa-unavailable", vblank, alpha);
                    interpolationReset();
                    return 0;
                }
                if (inScene) interpolationDepthSet = ctx->sceneDepthSet[SCENE_REPLAY];
                int timing = gtStart(cmd, GT_REPLAY);
                VkDescriptorSet targetSet = ctx->interpolationSet[f->wide ? INTERP_FRAMES + 1 : slot];
                if (aaPipeline) {
                    draw.rasterScale = coarse ? raster : draw.n;
                    if (!coarse) {
                        draw.targetW = hiViewportSize(c.targetW);
                        draw.targetH = hiViewportSize(c.targetH);
                    }
                    if (vk.orderedEnabled) {
                        hiOrderedMsaaDraw(ctx, v, offset + (size_t)first * sizeof(*v), end - first, canvasW, canvasH,
                                          f->wide != 0, targetSet, interpolationDepthSet, &draw, aaPipeline, samples);
                        vkCmdBindVertexBuffers(cmd, 0, 1, &ctx->vertices.buffer, &offset);
                    } else {
                        VkRect2D scissor = hiMsaaScissor(v, end - first, draw.rasterScale,
                            coarse ? coarseW : canvasW, coarse ? coarseH : canvasH);
                        hiMsaaDraw(cmd, aaPipeline, targetSet, interpolationDepthSet, scissor, &draw, samples, first, end - first);
                    }
                    aaTriangles += (end - first) / 3;
                } else if (useLists) {
                    drawOrdered(ctx, v, sizeof(*v), offset + (size_t)first * sizeof(*v), 0, end - first,
                                draw.n, coarse ? raster : draw.n, canvasW, canvasH, f->wide ? 3 : 2,
                                &draw, sizeof(draw), targetSet, interpolationDepthSet, &draw.depthX, NULL);
                    vkCmdBindVertexBuffers(cmd, 0, 1, &ctx->vertices.buffer, &offset);
                } else {
                    interpolationPass(cmd, targetSet, pipeline, &draw, sizeof(draw),
                                      coarse ? coarseW : canvasW, coarse ? coarseH : canvasH, first, end - first, f);
                }
                gtStop(cmd, timing);
                interpolationDepthSet = VK_NULL_HANDLE;
                interpolationBarrier(cmd); first = end;
                if (inScene && first >= (uint32_t)blurAt) {
                    /* The canvas is the frame's view: the game's frame starts at its origin inside it. */
                    vk.scene.ditherX = c.ditherX; vk.scene.ditherY = c.ditherY; /* as the canvas's draws */
                    int32_t particleBlock = -1;
                    if (f->sceneLight)
                        particleBlock = sceneLightRecord(cmd, ctx, SCENE_REPLAY, 0, 0, f->viewW, f->viewH, -1, 0, 0, 0, 0, 0, 0,
                                                         vk.interpolationN, &lit, lit.centerX + (float)f->originX,
                                                         lit.centerY + (float)f->originY);
                    if (f->sceneBlur)
                        sceneBlurRecord(cmd, ctx, SCENE_REPLAY, 0, 0, f->viewW, f->viewH, -1, 0, 0, 0, 0, 0, 0, vk.interpolationN, &blur);
                    sceneParticlesRecord(cmd, ctx, SCENE_REPLAY, 0, 0, f->viewW, f->viewH, -1, 0, 0, 0, 0, 0, 0, vk.interpolationN, &lit,
                                         lit.centerX + (float)f->originX, lit.centerY + (float)f->originY, particleBlock, 0);
                    /* The film last, its grain where the frame's is (the canvas is laid out as the frame). */
                    if (f->sceneFilm)
                        sceneFilmRecord(cmd, ctx, SCENE_REPLAY, 0, 0, f->viewW, f->viewH, -1, 0, 0, 0, 0, 0, 0, vk.interpolationN, &lit);
                    vk.scene.ditherX = vk.scene.ditherY = 0;
                    interpolationBarrier(cmd);
                    vkCmdBindVertexBuffers(cmd,0,1,&ctx->vertices.buffer,&offset);
                }
            }
        }
        vk.needBarrier = 1;
        vk.intermediatePictures++;
        if (vk.env.interpolationLog) {
            gpuLog("interpolation: intermediate at %.3f alpha %.6f", vblank, alpha);
            if (coarseTriangles) gpuLog("interpolation: scene raster %dx at %.3f, %u triangles", raster, vblank, coarseTriangles);
            if (aaTriangles) gpuLog("interpolation: scene MSAA %dx at %.3f, %u triangles", samples, vblank, aaTriangles);
            if (mipTriangles || baseOnlyTriangles)
                gpuLog("interpolation: anisotropy at %.3f, %u mip triangles, %u base-only, %zu mip bytes",
                       vblank, mipTriangles, baseOnlyTriangles, mb);
            if (packCount)
                gpuLog("interpolation: resident pack at %.3f, %u pages, %llu base bytes uploaded",
                       vblank, packCount, (unsigned long long)(vk.resUploadBytes - uploadStart));
        }
    }
    pc->src = 4; pc->rgb24 = 0;
    /* Endpoints are local images. The prior game frame may live in the
     * other native framebuffer; use the current frame's display crop. */
    pc->disp[0] = -(pc->disp[0] - current->viewX + (slot == INTERP_FRAMES && (f->capture || f->frozen) ? f->viewX : 0)) * vk.interpolationN;
    pc->disp[1] = -(pc->disp[1] - current->viewY + (slot == INTERP_FRAMES && (f->capture || f->frozen) ? f->viewY : 0)) * vk.interpolationN;
    pc->disp[2] *= vk.interpolationN; pc->disp[3] *= vk.interpolationN;
    vk.pictureOverride = frame()->interpolationPicture[slot];
    vk.interpolatedPictures++;
    interpolationReport(slot == INTERP_FRAMES ? "intermediate" : "endpoint", "compatible", vblank, alpha);
    if (slot == INTERP_FRAMES) {
        const char* const names[] = {"motion-model", "motion-mecha", "motion-particle", "motion-sprite", "motion-shadow", "motion-transition", "motion-wave", "motion-terrain"};
        for (unsigned k = 0; k < sizeof(names) / sizeof(names[0]); k++)
            if (motionKinds & (1u << k)) interpolationReport(names[k], "compatible", vblank, alpha);
    }
    return 1;
}

/* Everything recorded handed over and finished (before images change). */
static void idleDevice(void) {
    endBatch();
    submitFrame(NULL, NULL);
    presentDrain();
    vkDeviceWaitIdle(vk.device);
    for (int i = 0; i < FRAMES; i++) {
        vk.frames[i].submitted = 0;
        /* Images may be replaced after this wait. A driver can reuse the
         * numeric value of a destroyed image view. */
        if (vk.scene.state > 0) {
            memset(vk.frames[i].sceneViews, 0, sizeof(vk.frames[i].sceneViews));
            memset(vk.frames[i].sceneLightViews, 0, sizeof(vk.frames[i].sceneLightViews));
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
static void toGeneral(VkCommandBuffer cmd, VkImage image) {
    if (image != VK_NULL_HANDLE) {
        imageBarrier(cmd, image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_NONE, 0,
                     VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT);
    }
}

/* One pass of hires_util.frag over (x, y, w, h), hi-res pixels of the
 * target (u->target: 0 the copy of VRAM, 1 of the wide target). */
static void hiUtil(const HiUtilConstants* u, int x, int y, int w, int h) {
    cpuResolveFlush();
    int tw = u->target ? vk.hiWideW * vk.hiN : VRAM_W * vk.hiN;
    int th = u->target ? vk.hiWideH * vk.hiN : VRAM_H * vk.hiN;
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
    int q = gtStart(cmd, GT_HIUTIL);
    VkRenderingInfo ri = {.sType = VK_STRUCTURE_TYPE_RENDERING_INFO};
    ri.renderArea.offset.x = x;
    ri.renderArea.offset.y = y;
    ri.renderArea.extent.width = (uint32_t)w;
    ri.renderArea.extent.height = (uint32_t)h;
    ri.layerCount = 1;
    vkCmdBeginRendering(cmd, &ri);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vk.hiUtilPipeline);
    VkDescriptorSet sets[2] = {frame()->set, vk.effectSet};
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

/* The copy of the wide target as wide as the columns used so far: made or
 * made wider (what it had is kept, the new columns come from the 1x one). */
static void interpolationColdSystem(void) {
    /* Native growth has priority over endpoint residency. Drain readers and
     * preserve each complete immutable image, including hidden enhanced bits.
     * New workspaces can prefer device memory again when there is room. */
    idleDevice();
    for (int i=0;i<INTERP_FRAMES;i++) {
        if (vk.interpolationSystem[i] || !vk.interpolationImage[i]) continue;
        VkImage image; VkDeviceMemory memory; VkImageView view;
        int w=vk.interpolationW*vk.interpolationN,h=vk.interpolationH*vk.interpolationN;
        if (!createImage32Memory(&image,&memory,&view,w,h,1)) continue;
        toGeneral(recording(),image);
        copyImage(vk.interpolationImage[i],0,0,image,0,0,w,h);
        idleDevice();
        destroyImage(&vk.interpolationImage[i],&vk.interpolationMemory[i],&vk.interpolationView[i]);
        vk.interpolationImage[i]=image; vk.interpolationMemory[i]=memory; vk.interpolationView[i]=view;
        vk.interpolationSystem[i]=1;
    }
    interpolationSets();
}

static int hiConfigure(int n, int color);
/* The largest scale allowed once the wide copy could not grow at
 * vk.hiFailN: about half its bytes per failure, so a heap that keeps
 * failing reaches the exact picture in a few steps. A 1x copy is the
 * precise-geometry mode, never an automatic stand-in for an upscale. */
static int hiScaleAllowed(int n) {
    int want = n;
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
        writeHiSets();
    }
    int next = hiScaleAllowed(n);
    if (next) gpuLog("hires: no room for the wide copy at %dx (%dx%d) in any heap; upscaling off, then at most %dx", n, w * n, h * n, next);
    else gpuLog("hires: no room for the wide copy at %dx (%dx%d) in any heap; upscaling off", n, w * n, h * n);
    hiConfigure(0, vk.hiColor);
}

/* The fullest device-local heap's use plus `extra` bytes, in percent of its
 * budget (VK_EXT_memory_budget: every process's use), or -1 without the
 * extension. XG_TEST_HI_HEAP_PERCENT=n fakes the fill for tests. */
static int deviceHeapPercent(VkDeviceSize extra) {
    const char* test = getenv("XG_TEST_HI_HEAP_PERCENT");
    if (test) return atoi(test);
    if (!vk.memoryBudget) return -1;
    VkPhysicalDeviceMemoryBudgetPropertiesEXT budget = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
    VkPhysicalDeviceMemoryProperties2 props = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2, .pNext = &budget};
    vkGetPhysicalDeviceMemoryProperties2(vk.physical, &props);
    int worst = 0;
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
        idleDevice();
        destroyImage(&vk.hiWideSpare, &vk.hiWideSpareMemory, &vk.hiWideSpareView);
    }
    vk.hiWideSpare = vk.hiWideCold; vk.hiWideSpareMemory = vk.hiWideColdMemory; vk.hiWideSpareView = vk.hiWideColdView;
    vk.hiWideSpareW = vk.hiWideColdPxW; vk.hiWideSpareH = vk.hiWideColdPxH;
    vk.hiWideCold = VK_NULL_HANDLE; vk.hiWideColdMemory = VK_NULL_HANDLE; vk.hiWideColdView = VK_NULL_HANDLE;
    vk.hiWideColdW = vk.hiWideColdH = vk.hiWideColdY = vk.hiWideColdPxW = vk.hiWideColdPxH = 0;
}

/* The first spare, made on a thread of its own while the rows are quiet
 * under heap pressure (the window count, about nine seconds before the trim):
 * the trim then allocates nothing. Only the image, its memory and its view are
 * made there (Vulkan's creation calls need no external synchronisation with
 * the game thread's). */
static struct {
    SDL_Thread* thread;
    int w, h, made;
    VkImage image; VkDeviceMemory memory; VkImageView view;
} spareAhead;
static int SDLCALL spareAheadRun(void* arg) {
    (void)arg;
    spareAhead.made = createImage32Memory(&spareAhead.image, &spareAhead.memory, &spareAhead.view,
                                          spareAhead.w, spareAhead.h, 1);
    return 0;
}
static void hiSpareAhead(int w, int h) {
    if (spareAhead.thread || vk.hiWideSpare != VK_NULL_HANDLE || vk.hiWideCold != VK_NULL_HANDLE || w <= 0 || h <= 0) return;
    spareAhead.w = w; spareAhead.h = h; spareAhead.made = 0;
    spareAhead.thread = hostThreadCreate(spareAheadRun, "hires spare", NULL);
}
/* Its result as the spare (a spare already there wins: nothing is using
 * the one made ahead, which is freed). */
static void hiSpareCollect(void) {
    if (!spareAhead.thread) return;
    SDL_WaitThread(spareAhead.thread, NULL);
    spareAhead.thread = NULL;
    if (!spareAhead.made) return;
    if (vk.hiWideSpare != VK_NULL_HANDLE) {
        destroyImage(&spareAhead.image, &spareAhead.memory, &spareAhead.view);
        return;
    }
    vk.hiWideSpare = spareAhead.image; vk.hiWideSpareMemory = spareAhead.memory; vk.hiWideSpareView = spareAhead.view;
    vk.hiWideSpareW = spareAhead.w; vk.hiWideSpareH = spareAhead.h;
    spareAhead.image = VK_NULL_HANDLE; spareAhead.memory = VK_NULL_HANDLE; spareAhead.view = VK_NULL_HANDLE;
    gpuLog("hires: system memory for inactive wide rows made ahead (%dx%d)", vk.hiWideSpareW, vk.hiWideSpareH);
}

/* No spare left, the one being made ahead neither (a scale change, shutdown:
 * the device is idle). */
static void hiSpareFree(void) {
    if (spareAhead.thread) {
        SDL_WaitThread(spareAhead.thread, NULL);
        spareAhead.thread = NULL;
        destroyImage(&spareAhead.image, &spareAhead.memory, &spareAhead.view);
    }
    destroyImage(&vk.hiWideSpare, &vk.hiWideSpareMemory, &vk.hiWideSpareView);
    vk.hiWideSpareW = vk.hiWideSpareH = 0;
}

/* The spare as a cold image of at least *w x *h hi-res pixels (*w, *h: its
 * own extent then); one too small is freed. 0: none to take. */
static int hiSpareTake(VkImage* image, VkDeviceMemory* memory, VkImageView* view, int* w, int* h) {
    hiSpareCollect();
    if (vk.hiWideSpare == VK_NULL_HANDLE) return 0;
    if (vk.hiWideSpareW < *w || vk.hiWideSpareH < *h) {
        idleDevice();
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
        idleDevice();
        i = 0;
    }
    vk.hiRetired[i].image = *image; vk.hiRetired[i].memory = *memory; vk.hiRetired[i].view = *view;
    vk.hiRetired[i].pending = (1u << FRAMES) - 1;
    *image = VK_NULL_HANDLE; *memory = VK_NULL_HANDLE; *view = VK_NULL_HANDLE;
}

static void hiWideGrowBody(int rows);
static void hiWideGrow(int rows) {
    uint64_t began = SDL_GetTicksNS();
    hiWideGrowBody(rows);
    stallEnd(began);
}
static void hiWideGrowBody(int rows) {
    int n = vk.hiN;
    int w = (vk.wideExtent + 63) & ~63;
    /* Growing reallocates the whole copy (about 0.6 GB at 12x) with the device idle: when the
     * used columns outgrow it, take 128 more for what comes next. A battle's start grew it
     * twice in one frame, 448 -> 512 -> 576 columns (a 60 ms stall,). */
    if (vk.hiWideW && w > vk.hiWideW) w += 128;
    /* Made at boot (the title), with room for a battle's wider pictures (576 columns at 16:9):
     * growing there is free, in a battle's first frame it is not. */
    else if (!vk.hiWideW && w < 640) w = 640;
    w = w > WIDE_W ? WIDE_W : w;
    if (w < vk.hiWideW) w = vk.hiWideW;
    int h = (rows+63)&~63;
    if (h < vk.hiWideH) h = vk.hiWideH;
    if (h < VRAM_H) h = VRAM_H;
    if (h > WIDE_H) h = WIDE_H;
    if (n == 0 || (w <= vk.hiWideW && h <= vk.hiWideH)) {
        return;
    }
    idleDevice();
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
    const char* test = getenv("XG_TEST_HI_WIDE_GROW_FAIL");
    int fail = old && test ? atoi(test) : 0;
    if (fail < 3 && (vk.hiWideSystem || envFlag("XG_TEST_NATIVE_IMAGE_SYSTEM"))) fail = 2;
    int system = 0;
    if (fail || !createImage32(&image, &memory, &view, w * n, h * n)) {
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
            idleDevice();
            destroyImage(&vk.hiWide, &vk.hiWideMemory, &vk.hiWideView);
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
    idleDevice();
    destroyImage(&vk.hiWide, &vk.hiWideMemory, &vk.hiWideView);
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
}

static int hiWideToSystem(void) {
    if (!vk.hiWide || vk.hiWideSystem) return 0;
    VkImage image; VkDeviceMemory memory; VkImageView view;
    int w=vk.hiWideW*vk.hiN,h=vk.hiWideH*vk.hiN;
    if (!createImage32Memory(&image,&memory,&view,w,h,1)) return 0;
    idleDevice();
    toGeneral(recording(),image);
    fullBarrier(recording());
    copyImage(vk.hiWide,0,0,image,0,0,w,h);
    idleDevice();
    destroyImage(&vk.hiWide,&vk.hiWideMemory,&vk.hiWideView);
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
    if (vk.hiN != 0 && vk.wideExtent > vk.hiWideW) {
        hiWideGrow(vk.hiWideH);
    }
}

/* Rows never written at enhanced resolution contain only their native
 * replica. Materialize them before a write or read can need them. Existing
 * enhanced rows survive growth; restored native hidden rows initialize new
 * storage without becoming part of the saved GPU metadata. */
static void hiWideRows(int rows) {
    if (rows > vk.hiWideRecentH) vk.hiWideRecentH=rows;
    if (vk.hiN && vk.hiWideW && rows > vk.hiWideH) hiWideGrow(rows);
}

/* Keep inactive enhanced rows in an exact system-memory image. Their
 * native replica is insufficient: screen captures can carry coverage and
 * colour detail absent at 1x. At most one cold image is retained. Materialize
 * its remaining rows before replacing it, so repeated trims cannot lose an
 * earlier hidden region. All readers drain before image/view replacement. */
#define HI_TRIM_WINDOWS 10 /* about ten seconds of native vblanks */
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
static int hiWidePressure(int* percent) {
    *percent = deviceHeapPercent(0);
    return *percent < 0 || *percent >= HI_TRIM_HEAP_PERCENT;
}
static void hiTrimWideBody(int rows) {
    int h=(rows+63)&~63;
    if (h<VRAM_H) h=VRAM_H;
    if (!vk.hiN || !vk.hiWide || h+256>vk.hiWideH) return;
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
        toGeneral(recording(),image);fullBarrier(recording());
        copyImage(vk.hiWide,0,0,image,0,0,w*n,h*n);
        submitFrame(NULL,NULL);
        hiRetire(&vk.hiWide,&vk.hiWideMemory,&vk.hiWideView);
    } else {
        VkImage kept; VkDeviceMemory keptMemory; VkImageView keptView;
        if (!createImage32Memory(&kept,&keptMemory,&keptView,w*n,h*n,1)) {
            idleDevice();destroyImage(&cold,&coldMemory,&coldView);return;
        }
        toGeneral(recording(),kept);fullBarrier(recording());
        copyImage(vk.hiWide,0,0,kept,0,0,w*n,h*n);idleDevice();
        destroyImage(&vk.hiWide,&vk.hiWideMemory,&vk.hiWideView);
        made=createNativeImage32(&image,&memory,&view,w*n,h*n);
        if (made) {
            toGeneral(recording(),image);fullBarrier(recording());
            copyImage(kept,0,0,image,0,0,w*n,h*n);idleDevice();
            destroyImage(&kept,&keptMemory,&keptView);
        } else { image=kept;memory=keptMemory;view=keptView;made=2; }
    }
    vk.hiWide=image;vk.hiWideMemory=memory;vk.hiWideView=view;vk.hiWideH=h;vk.hiWideSystem=made==2;
    vk.hiWideCold=cold;vk.hiWideColdMemory=coldMemory;vk.hiWideColdView=coldView;
    vk.hiWideColdW=w;vk.hiWideColdH=oldH;vk.hiWideColdY=h;vk.hiWideColdPxW=coldW;vk.hiWideColdPxH=coldH;
    if (beside) {
        vk.hiSetsStale=(1u<<FRAMES)-1;
        vk.needBarrier=1; /* the next context's first use comes after the copies */
    } else writeHiSets();
    gpuLog("hires: cached inactive wide rows %d..%d in system memory; retaining %dx detail",h,oldH-1,n);
}

/* The scratch image for overlapping moves, at least w x h hi-res pixels. */
static int hiScratchFor(int w, int h) {
    if (w <= vk.hiScratchW && h <= vk.hiScratchH) {
        return 1;
    }
    int n = vk.hiN;
    w = w > vk.hiScratchW ? w : vk.hiScratchW;
    h = h > vk.hiScratchH ? h : vk.hiScratchH;
    w = w > 320 * n ? w : 320 * n;
    h = h > 256 * n ? h : 256 * n;
    idleDevice();
    destroyImage(&vk.hiScratch, &vk.hiScratchMemory, &vk.hiScratchView);
    vk.hiScratchW = vk.hiScratchH = 0;
    int ok = createNativeImage32(&vk.hiScratch, &vk.hiScratchMemory, &vk.hiScratchView, w, h);
    if (ok) {
        vk.hiScratchW = w;
        vk.hiScratchH = h;
        toGeneral(recording(), vk.hiScratch);
        vk.needBarrier = 1;
    } else {
        gpuWarnOnce("hiscratch", "hires: no room for a %dx%d scratch image: overlapping moves stay 1x", w, h);
    }
    writeHiSets();
    return ok;
}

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
} DofConstants;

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

/* light.comp's HDR_HIGHLIGHTS flag. A mark belongs only to the display copy. */
static int sceneHdrFlag(void) {
    return gpuHdrActive() && vk.hdrHeadroom > 1.0f ? 8 : 0;
}

static void sceneDestroy(void) {
    if (vk.device == VK_NULL_HANDLE) return;
    for (int w = 0; w < 2; w++) for (int c = 0; c < 2; c++) for (int u = 0; u < 2; u++) {
        if (vk.scene.draw[w][c][u]) vkDestroyPipeline(vk.device, vk.scene.draw[w][c][u], NULL);
        vk.scene.draw[w][c][u] = VK_NULL_HANDLE;
    }
    if (vk.scene.dof) vkDestroyPipeline(vk.device, vk.scene.dof, NULL);
    if (vk.scene.dofLayout) vkDestroyPipelineLayout(vk.device, vk.scene.dofLayout, NULL);
    if (vk.scene.light) vkDestroyPipeline(vk.device, vk.scene.light, NULL);
    for (int k = 0; k < LIGHT_PASS_COUNT; k++) {
        if (vk.scene.lightOnly[k]) vkDestroyPipeline(vk.device, vk.scene.lightOnly[k], NULL);
        vk.scene.lightOnly[k] = VK_NULL_HANDLE;
    }
    if (vk.scene.lightLayout) vkDestroyPipelineLayout(vk.device, vk.scene.lightLayout, NULL);
    if (vk.scene.pool) vkDestroyDescriptorPool(vk.device, vk.scene.pool, NULL);
    if (vk.scene.dofSetLayout) vkDestroyDescriptorSetLayout(vk.device, vk.scene.dofSetLayout, NULL);
    if (vk.scene.lightSetLayout) vkDestroyDescriptorSetLayout(vk.device, vk.scene.lightSetLayout, NULL);
    vk.scene.light = VK_NULL_HANDLE; vk.scene.lightLayout = VK_NULL_HANDLE; vk.scene.lightSetLayout = VK_NULL_HANDLE;
    for (int i = 0; i < SCENE_LIGHT_IMAGES; i++) destroyImage(&vk.scene.lightWork[i], &vk.scene.lightMemory[i], &vk.scene.lightView[i]);
    vk.scene.lightW = vk.scene.lightH = 0;
    if (vk.scene.sampler) vkDestroySampler(vk.device, vk.scene.sampler, NULL);
    vk.scene.sampler = VK_NULL_HANDLE;
    vk.scene.dof = VK_NULL_HANDLE; vk.scene.dofLayout = VK_NULL_HANDLE;
    vk.scene.pool = VK_NULL_HANDLE; vk.scene.dofSetLayout = VK_NULL_HANDLE;
    for (int t = 0; t < SCENE_TARGETS; t++) {
        destroyImage(&vk.scene.depth[t], &vk.scene.depthMemory[t], &vk.scene.depthView[t]);
        vk.scene.depthW[t] = vk.scene.depthH[t] = 0;
    }
    for (int t = 0; t < 2; t++) {
        destroyImage(&vk.scene.plane[t], &vk.scene.planeMemory[t], &vk.scene.planeView[t]);
        vk.scene.planeW[t] = vk.scene.planeH[t] = 0;
    }
    vk.scene.planes = 0;
    for (int i = 0; i < 6; i++) destroyImage(&vk.scene.work[i], &vk.scene.workMemory[i], &vk.scene.workView[i]);
    vk.scene.workW = vk.scene.workH = 0;
    for (int k = 0; k < FRAMES; k++) {
        memset(vk.frames[k].sceneViews, 0, sizeof(vk.frames[k].sceneViews));
        memset(vk.frames[k].sceneLightViews, 0, sizeof(vk.frames[k].sceneLightViews));
    }
    vk.scene.active = 0;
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
    VkPipeline dof, light, lightOnly[LIGHT_PASS_COUNT], draw[2][2][2];
} ScenePipelines;
static struct {
    SDL_Thread* thread;
    SDL_AtomicInt done;
    ScenePipelines made;
} sceneBuild;

static void sceneCompile(ScenePipelines* p) {
    VkComputePipelineCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    ci.stage = (VkPipelineShaderStageCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                                 .stage = VK_SHADER_STAGE_COMPUTE_BIT, .pName = "main"};
    ci.stage.module = shaderModule(dofCompSpv, sizeof(dofCompSpv));
    ci.layout = vk.scene.dofLayout;
    if (vkCreateComputePipelines(vk.device, VK_NULL_HANDLE, 1, &ci, NULL, &p->dof) != VK_SUCCESS) p->dof = VK_NULL_HANDLE;
    vkDestroyShaderModule(vk.device, ci.stage.module, NULL);
    /* The lighting (light.comp), and the passes that gained most from a
     * pipeline of their own (ONLY_PASS, constant 0; measured at 9x on an RTX
     * 3070 Ti, xg-rgcf.5.26): the fog's colour (18), the composite (19) and
     * the particles over the copy (21). The others ran no faster so (0, 7,
     * 11, 14 tried). Without one of those, the general one. The film (27),
     * a pass over every pixel of the copy as the composite, has one too. */
    ci.stage.module = shaderModule(lightCompSpv, sizeof(lightCompSpv));
    ci.layout = vk.scene.lightLayout;
    if (vkCreateComputePipelines(vk.device, VK_NULL_HANDLE, 1, &ci, NULL, &p->light) != VK_SUCCESS) p->light = VK_NULL_HANDLE;
    /* Compare specialised stages with the shared pipeline on the PowerVR.
     * The specialisation changes only which branch the driver compiles. */
    int separateLighting = envFlag("XG_EXPERIMENT_LIGHT_SPECIALIZE");
    for (int32_t pass = 0; pass < LIGHT_PASS_COUNT; pass++) {
        if (!separateLighting && pass != LIGHT_FOG && pass != LIGHT_FOG_PARTIAL && pass != LIGHT_COMPOSITE && pass != 21 &&
            pass != LIGHT_RANGE && pass != LIGHT_FILM)
            continue;
        VkSpecializationMapEntry entry = {0, 0, sizeof(pass)};
        VkSpecializationInfo spec = {1, &entry, sizeof(pass), &pass};
        VkComputePipelineCreateInfo one = ci;
        one.stage.pSpecializationInfo = &spec;
        if (vkCreateComputePipelines(vk.device, VK_NULL_HANDLE, 1, &one, NULL, &p->lightOnly[pass]) != VK_SUCCESS)
            p->lightOnly[pass] = VK_NULL_HANDLE;
    }
    vkDestroyShaderModule(vk.device, ci.stage.module, NULL);
    /* [wide][coarse][unordered]: as the copy's own eight pipelines (gvkInit). */
#define SCENE_PIPELINE(w, c, u, vs, fsLocked, fsPlain) \
    p->draw[w][c][u] = createHiPipelineDepth(vs, sizeof(vs), !(u) && vk.interlock ? fsLocked : fsPlain, \
        !(u) && vk.interlock ? sizeof(fsLocked) : sizeof(fsPlain), (w) ? 4 : 3, 1)
    SCENE_PIPELINE(0, 0, 0, hiresDepthVertSpv, hiresDepthInterlockFragSpv, hiresDepthFragSpv);
    SCENE_PIPELINE(0, 0, 1, hiresDepthVertSpv, hiresDepthInterlockFragSpv, hiresDepthFragSpv);
    SCENE_PIPELINE(1, 0, 0, hiresWideDepthVertSpv, hiresWideDepthInterlockFragSpv, hiresWideDepthFragSpv);
    SCENE_PIPELINE(1, 0, 1, hiresWideDepthVertSpv, hiresWideDepthInterlockFragSpv, hiresWideDepthFragSpv);
    SCENE_PIPELINE(0, 1, 0, hiresCoarseDepthVertSpv, hiresCoarseDepthInterlockFragSpv, hiresCoarseDepthFragSpv);
    SCENE_PIPELINE(0, 1, 1, hiresCoarseDepthVertSpv, hiresCoarseDepthInterlockFragSpv, hiresCoarseDepthFragSpv);
    SCENE_PIPELINE(1, 1, 0, hiresWideCoarseDepthVertSpv, hiresWideCoarseDepthInterlockFragSpv, hiresWideCoarseDepthFragSpv);
    SCENE_PIPELINE(1, 1, 1, hiresWideCoarseDepthVertSpv, hiresWideCoarseDepthInterlockFragSpv, hiresWideCoarseDepthFragSpv);
#undef SCENE_PIPELINE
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
    vk.scene.light = p->light;
    memcpy(vk.scene.lightOnly, p->lightOnly, sizeof(vk.scene.lightOnly));
    memcpy(vk.scene.draw, p->draw, sizeof(vk.scene.draw));
    int ok = vk.scene.dof != VK_NULL_HANDLE && vk.scene.light != VK_NULL_HANDLE;
    for (int w = 0; w < 2; w++) for (int c = 0; c < 2; c++) for (int u = 0; u < 2; u++)
        if (!vk.scene.draw[w][c][u]) ok = 0;
    if (!ok) {
        sceneDestroy();
        vk.scene.state = -1;
        gpuLog("scene: the depth of field and the lighting could not be set up on this device");
        return 0;
    }
    vk.scene.state = 1;
    gpuLog("scene: depth image, depth of field and lighting ready");
    return 1;
}

/* A build on its thread taken in once done (or, wait, once it is): 0 while
 * it still runs. */
static int sceneBuildCollect(int wait) {
    if (!sceneBuild.thread) return 1;
    if (!wait && !SDL_GetAtomicInt(&sceneBuild.done)) return 0;
    SDL_WaitThread(sceneBuild.thread, NULL);
    sceneBuild.thread = NULL;
    sceneFinish(&sceneBuild.made);
    return 1;
}

int gvkScenePreparing(void) { return sceneBuild.thread != NULL; }

/* The pipelines, layouts and sets, once; 0 when the device cannot, or (not
 * now) while the pipelines compile on their thread. */
static int sceneMakeNow(int now) {
    if (!sceneBuildCollect(0)) return 0;
    if (vk.scene.state) return vk.scene.state > 0;
    vk.scene.state = -1;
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
    if (!compute || (fp.optimalTilingFeatures & needs) != needs || envFlag("XG_SCENE_TEST_FAIL")) {
        gpuLog("scene: the depth of field and the lighting need a compute queue and 16-bit float storage images: not available");
        return 0;
    }
    VkSamplerCreateInfo si = {.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.magFilter = si.minFilter = VK_FILTER_LINEAR;
    si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (vkCreateSampler(vk.device, &si, NULL, &vk.scene.sampler) != VK_SUCCESS) goto fail;
    VkDescriptorSetLayoutBinding b[10];
    for (uint32_t i = 0; i < 10; i++) /* 9: bokeh's image (dof.comp) */
        b[i] = (VkDescriptorSetLayoutBinding){i, i < 7 || i == 9 ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                              1, VK_SHADER_STAGE_COMPUTE_BIT, NULL};
    VkDescriptorSetLayoutCreateInfo li = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    li.bindingCount = 10; li.pBindings = b;
    if (vkCreateDescriptorSetLayout(vk.device, &li, NULL, &vk.scene.dofSetLayout) != VK_SUCCESS) goto fail;
    VkPushConstantRange range = {VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(DofConstants)};
    VkPipelineLayoutCreateInfo pi = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pi.setLayoutCount = 1; pi.pSetLayouts = &vk.scene.dofSetLayout;
    pi.pushConstantRangeCount = 1; pi.pPushConstantRanges = &range;
    if (vkCreatePipelineLayout(vk.device, &pi, NULL, &vk.scene.dofLayout) != VK_SUCCESS) goto fail;
    /* The lighting (light.comp): the colour, the depth, its working images,
     * six of those again, filtered, and the frame's span buffer. */
    VkDescriptorSetLayoutBinding lb[SCENE_LIGHT_BINDINGS];
    for (uint32_t i = 0; i < SCENE_LIGHT_BINDINGS; i++)
        lb[i] = (VkDescriptorSetLayoutBinding){i, i < 2 + SCENE_LIGHT_IMAGES ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE
                                                  : i < SCENE_LIGHT_BINDINGS - 1 ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER
                                                                                 : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                                               1, VK_SHADER_STAGE_COMPUTE_BIT, NULL};
    li.bindingCount = SCENE_LIGHT_BINDINGS; li.pBindings = lb;
    if (vkCreateDescriptorSetLayout(vk.device, &li, NULL, &vk.scene.lightSetLayout) != VK_SUCCESS) goto fail;
    range.size = sizeof(LightConstants);
    pi.pSetLayouts = &vk.scene.lightSetLayout;
    if (vkCreatePipelineLayout(vk.device, &pi, NULL, &vk.scene.lightLayout) != VK_SUCCESS) goto fail;
    VkDescriptorPoolSize size[3] = {{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, FRAMES * SCENE_TARGETS * (9 + 2 + SCENE_LIGHT_IMAGES)},
                                    {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, FRAMES * SCENE_TARGETS * (2 + SCENE_LIGHT_FILTERED)},
                                    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, FRAMES * SCENE_TARGETS}};
    VkDescriptorPoolCreateInfo dpi = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dpi.maxSets = FRAMES * SCENE_TARGETS * 3; dpi.poolSizeCount = 3; dpi.pPoolSizes = size;
    if (vkCreateDescriptorPool(vk.device, &dpi, NULL, &vk.scene.pool) != VK_SUCCESS) goto fail;
    for (int k = 0; k < FRAMES; k++) for (int t = 0; t < SCENE_TARGETS; t++) {
        VkDescriptorSetAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = vk.scene.pool; ai.descriptorSetCount = 1;
        ai.pSetLayouts = &vk.scene.lightSetLayout;
        if (vkAllocateDescriptorSets(vk.device, &ai, &vk.frames[k].sceneLightSet[t]) != VK_SUCCESS) goto fail;
        memset(vk.frames[k].sceneLightViews[t], 0, sizeof(vk.frames[k].sceneLightViews[t]));
        ai.pSetLayouts = &vk.scene.dofSetLayout;
        if (vkAllocateDescriptorSets(vk.device, &ai, &vk.frames[k].sceneDofSet[t]) != VK_SUCCESS) goto fail;
        ai.pSetLayouts = &vk.movieSetLayout; /* hiLayout's set 1: one storage image */
        if (vkAllocateDescriptorSets(vk.device, &ai, &vk.frames[k].sceneDepthSet[t]) != VK_SUCCESS) goto fail;
        memset(vk.frames[k].sceneViews[t], 0, sizeof(vk.frames[k].sceneViews[t]));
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
static int sceneMake(void) { return sceneMakeNow(0); }

/* Target t's depth image, at least w x h hi-res pixels. */
static int sceneDepthImage(int t, int w, int h) {
    if (vk.scene.depth[t] != VK_NULL_HANDLE && vk.scene.depthW[t] >= w && vk.scene.depthH[t] >= h) return 1;
    w = w > vk.scene.depthW[t] ? w : vk.scene.depthW[t];
    h = h > vk.scene.depthH[t] ? h : vk.scene.depthH[t];
    idleDevice();
    destroyImage(&vk.scene.depth[t], &vk.scene.depthMemory[t], &vk.scene.depthView[t]);
    vk.scene.depthW[t] = vk.scene.depthH[t] = 0;
    /* On the device, else in system memory the device can use (as the copy
     * itself under pressure): slower, and the picture is the same. */
    if (!createImage32(&vk.scene.depth[t], &vk.scene.depthMemory[t], &vk.scene.depthView[t], w, h) &&
        !createImage32Memory(&vk.scene.depth[t], &vk.scene.depthMemory[t], &vk.scene.depthView[t], w, h, 1)) {
        gpuWarnOnce("scenedepth", "scene: no room for a %dx%d depth image: no depth of field while that lasts", w, h);
        return 0;
    }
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
    idleDevice();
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
static void scenePlanesFlush(VkCommandBuffer cmd) {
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

/* The blur's five working images (16-bit float), at least w x h. */
static int sceneWorkImages(int w, int h) {
    if (vk.scene.work[0] != VK_NULL_HANDLE && vk.scene.workW >= w && vk.scene.workH >= h) return 1;
    w = w > vk.scene.workW ? w : vk.scene.workW;
    h = h > vk.scene.workH ? h : vk.scene.workH;
    idleDevice();
    for (int i = 0; i < 6; i++) destroyImage(&vk.scene.work[i], &vk.scene.workMemory[i], &vk.scene.workView[i]);
    vk.scene.workW = vk.scene.workH = 0;
    for (int i = 0; i < 6; i++) {
        VkImageCreateInfo ii = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ii.imageType = VK_IMAGE_TYPE_2D; ii.format = VK_FORMAT_R16G16B16A16_SFLOAT;
        ii.extent = (VkExtent3D){(uint32_t)w, (uint32_t)h, 1};
        ii.mipLevels = 1; ii.arrayLayers = 1; ii.samples = VK_SAMPLE_COUNT_1_BIT;
        ii.tiling = VK_IMAGE_TILING_OPTIMAL; ii.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE; ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        int ok = (uint32_t)w <= vk.limits.maxImageDimension2D && (uint32_t)h <= vk.limits.maxImageDimension2D &&
                 vkCreateImage(vk.device, &ii, NULL, &vk.scene.work[i]) == VK_SUCCESS;
        if (ok) {
            VkMemoryRequirements req;
            vkGetImageMemoryRequirements(vk.device, vk.scene.work[i], &req);
            VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            ai.allocationSize = req.size;
            ai.memoryTypeIndex = findMemory(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0);
            ok = vkAllocateMemory(vk.device, &ai, NULL, &vk.scene.workMemory[i]) == VK_SUCCESS;
            /* A full device: any other memory the image can live in (system
             * memory, as the copy itself takes then), rather than frames
             * without their blur among frames with it. */
            for (uint32_t m = 0; !ok && m < vk.memProps.memoryTypeCount; m++) {
                if (!(req.memoryTypeBits & (1u << m)) ||
                    (vk.memProps.memoryTypes[m].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) continue;
                ai.memoryTypeIndex = m;
                ok = vkAllocateMemory(vk.device, &ai, NULL, &vk.scene.workMemory[i]) == VK_SUCCESS;
            }
            if (!ok) vk.scene.workMemory[i] = VK_NULL_HANDLE;
            if (ok) ok = vkBindImageMemory(vk.device, vk.scene.work[i], vk.scene.workMemory[i], 0) == VK_SUCCESS;
            if (ok) {
                VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
                vi.image = vk.scene.work[i]; vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
                vi.format = VK_FORMAT_R16G16B16A16_SFLOAT; vi.subresourceRange = colorRange;
                ok = vkCreateImageView(vk.device, &vi, NULL, &vk.scene.workView[i]) == VK_SUCCESS;
                if (!ok) vk.scene.workView[i] = VK_NULL_HANDLE;
            }
        } else {
            vk.scene.work[i] = VK_NULL_HANDLE;
        }
        if (!ok) {
            for (int k = 0; k <= i; k++) destroyImage(&vk.scene.work[k], &vk.scene.workMemory[k], &vk.scene.workView[k]);
            gpuWarnOnce("scenework", "scene: no room for the %dx%d blur images: no depth of field", w, h);
            return 0;
        }
    }
    /* A failed allocation can now release the entire partial set. Record
     * layout transitions only after all five images and views exist. */
    for (int i = 0; i < 6; i++) toGeneral(recording(), vk.scene.work[i]);
    vk.scene.workW = w; vk.scene.workH = h;
    vk.needBarrier = 1;
    return 1;
}

/* Context f's sets for target t name the images as they are now. A view
 * changes only after the device went idle or the context was handed over
 * (sceneDepthImage, sceneWorkImages, the copy's own images), so a set is
 * never rewritten under a command buffer that bound it. */
static void sceneSets(FrameCtx* f, int t) {
    VkImageView color = t == SCENE_NARROW ? vk.hiVramView : t == SCENE_WIDE ? vk.hiWideView : vk.interpolationView[INTERP_FRAMES];
    VkImageView want[8] = {color, vk.scene.depthView[t], vk.scene.workView[0], vk.scene.workView[1],
                           vk.scene.workView[2], vk.scene.workView[3], vk.scene.workView[4], vk.scene.workView[5]};
    for (int i = 0; i < 8; i++) if (want[i] == VK_NULL_HANDLE) want[i] = vk.dummy32View;
    if (memcmp(want, f->sceneViews[t], sizeof(want)) == 0) return;
    VkDescriptorImageInfo ii[11];
    VkWriteDescriptorSet w[11];
    for (int i = 0; i < 9; i++) {
        /* 7, 8: the far and near layers again, filtered (dof.comp's composite). */
        ii[i] = (VkDescriptorImageInfo){i < 7 ? VK_NULL_HANDLE : vk.scene.sampler, want[i < 7 ? i : i - 5], VK_IMAGE_LAYOUT_GENERAL};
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
    /* Without the working images yet, only the depth set is used (the draws). */
    int have = vk.scene.workView[0] != VK_NULL_HANDLE;
    vkUpdateDescriptorSets(vk.device, have ? 11 : 1, have ? w : &w[10], 0, NULL);
    memcpy(f->sceneViews[t], want, sizeof(want));
}

/* The lighting's working images (16-bit float): seven of at least w x h PS1
 * pixels and six of a quarter of that each way. On the device, else in any
 * memory the device can use, as the blur's. */
static int sceneLightImages(int w, int h) {
    if (vk.scene.lightWork[0] != VK_NULL_HANDLE && vk.scene.lightW >= w && vk.scene.lightH >= h) return 1;
    w = w > vk.scene.lightW ? w : vk.scene.lightW;
    h = h > vk.scene.lightH ? h : vk.scene.lightH;
    idleDevice();
    for (int i = 0; i < SCENE_LIGHT_IMAGES; i++) destroyImage(&vk.scene.lightWork[i], &vk.scene.lightMemory[i], &vk.scene.lightView[i]);
    vk.scene.lightW = vk.scene.lightH = 0;
    for (int i = 0; i < SCENE_LIGHT_IMAGES; i++) {
        int iw = i < SCENE_LIGHT_GRID ? w : (w + 3) / 4, ih = i < SCENE_LIGHT_GRID ? h : (h + 3) / 4;
        VkImageCreateInfo ii = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ii.imageType = VK_IMAGE_TYPE_2D; ii.format = VK_FORMAT_R16G16B16A16_SFLOAT;
        ii.extent = (VkExtent3D){(uint32_t)iw, (uint32_t)ih, 1};
        ii.mipLevels = 1; ii.arrayLayers = 1; ii.samples = VK_SAMPLE_COUNT_1_BIT;
        ii.tiling = VK_IMAGE_TILING_OPTIMAL; ii.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE; ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        int ok = (uint32_t)iw <= vk.limits.maxImageDimension2D && (uint32_t)ih <= vk.limits.maxImageDimension2D &&
                 !envFlag("XG_SCENE_TEST_FAIL_LIGHT") &&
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

/* Context f's lighting set for target t names the images as they are now
 * (as sceneSets: a view changes only after the device went idle). */
static void sceneLightSets(FrameCtx* f, int t) {
    VkImageView want[2 + SCENE_LIGHT_IMAGES];
    want[0] = t == SCENE_NARROW ? vk.hiVramView : t == SCENE_WIDE ? vk.hiWideView : vk.interpolationView[INTERP_FRAMES];
    want[1] = vk.scene.depthView[t];
    for (int i = 0; i < SCENE_LIGHT_IMAGES; i++) want[2 + i] = vk.scene.lightView[i];
    for (int i = 0; i < 2 + SCENE_LIGHT_IMAGES; i++) if (want[i] == VK_NULL_HANDLE) return; /* nothing to light with yet */
    if (memcmp(want, f->sceneLightViews[t], sizeof(want)) == 0) return;
    VkDescriptorImageInfo ii[2 + SCENE_LIGHT_IMAGES + SCENE_LIGHT_FILTERED];
    VkWriteDescriptorSet w[SCENE_LIGHT_BINDINGS];
    /* light.comp's filtered reads, by its bindings: the surroundings'
     * brightness (10), the bounce (13), the glow (3), the top light and shade
     * (8), the glow's wide spreads (15) and the cast shadows (9). */
    const int filtered[SCENE_LIGHT_FILTERED] = {10, 13, 3, 8, 15, 9};
    for (int i = 0; i < 2 + SCENE_LIGHT_IMAGES + SCENE_LIGHT_FILTERED; i++) {
        int sampled = i >= 2 + SCENE_LIGHT_IMAGES;
        ii[i] = (VkDescriptorImageInfo){sampled ? vk.scene.sampler : VK_NULL_HANDLE,
                                        want[sampled ? filtered[i - 2 - SCENE_LIGHT_IMAGES] : i], VK_IMAGE_LAYOUT_GENERAL};
        w[i] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w[i].dstSet = f->sceneLightSet[t]; w[i].dstBinding = (uint32_t)i; w[i].descriptorCount = 1;
        w[i].descriptorType = sampled ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        w[i].pImageInfo = &ii[i];
    }
    VkDescriptorBufferInfo bi = {f->spans.buffer, 0, VK_WHOLE_SIZE};
    w[SCENE_LIGHT_BINDINGS - 1] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w[SCENE_LIGHT_BINDINGS - 1].dstSet = f->sceneLightSet[t]; w[SCENE_LIGHT_BINDINGS - 1].dstBinding = SCENE_LIGHT_BINDINGS - 1;
    w[SCENE_LIGHT_BINDINGS - 1].descriptorCount = 1; w[SCENE_LIGHT_BINDINGS - 1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    w[SCENE_LIGHT_BINDINGS - 1].pBufferInfo = &bi;
    vkUpdateDescriptorSets(vk.device, SCENE_LIGHT_BINDINGS, w, 0, NULL);
    memcpy(f->sceneLightViews[t], want, sizeof(want));
}

int gvkSceneActive(void) { return vk.scene.active; }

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
    /* With tile passes the batches keep the depth in planes in the copies'
     * own pixel grid (tileHiDepthPass), copied into the depth images at the
     * end (scenePlanesFlush): the depth images' frames cannot be a pass's
     * attachment beside the copy's. */
    vk.scene.planes = vk.orderedEnabled && hiresSceneScaleNow() >= n && !hiresSceneMsaaNow() &&
                      vk.tileHiDepthDraw && vk.tileHiWideDepthDraw &&
                      scenePlane(SCENE_NARROW, VRAM_W * n, VRAM_H * n) &&
                      (vk.scene.targets < 2 || scenePlane(SCENE_WIDE, vk.hiWideW * n, vk.hiWideH * n));
    VkCommandBuffer cmd = recording();
    rasterBarrier(cmd);
    VkClearColorValue nothing = {.uint32 = {0xFFFFFFFFu, 0, 0, 0}}; /* dof.comp DEPTH_FAR */
    for (int t = 0; t < vk.scene.targets; t++) {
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
static void sceneBlur(int primary, int x, int y, int w, int h, int second, int sx, int sy, int sw, int sh,
                      int layerX, int layerY, int n, const DofParams* p) {
    if (w <= 0 || h <= 0 || n <= 0) return;
    if (!sceneWorkImages(w * dofScale(n), h * dofScale(n))) return;
    if (primary != SCENE_REPLAY && vk.hiN != n) return;
    cpuResolveFlush();
    endBatch();
    VkCommandBuffer cmd = recording();
    FrameCtx* ctx = frame();
    sceneSets(ctx, primary);
    if (second >= 0) sceneSets(ctx, second);
    sceneBlurRecord(cmd, ctx, primary, x, y, w, h, second, sx, sy, sw, sh, layerX, layerY, n, p);
}

/* The passes alone, into a command buffer being recorded: the images exist
 * (sceneWorkImages for w x h) and ctx's sets name them (sceneSets). */
static void sceneBlurRecord(VkCommandBuffer cmd, FrameCtx* ctx, int primary, int x, int y, int w, int h, int second,
                            int sx, int sy, int sw, int sh, int layerX, int layerY, int n, const DofParams* p) {
    rasterBarrier(cmd);
    vk.needBarrier = 0;
    int q = gtStart(cmd, GT_DOF);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, vk.scene.dof);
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
    /* The layers (0-4), bokeh's discs from them when it is on (6, 7), then the composite (5). */
    static const int order[] = {0, 1, 2, 3, 4, 6, 7, 5};
    for (int k = 0; k < 8; k++) {
        int pass = order[k];
        if ((pass == 6 || pass == 7) && !(p->bokeh > 0)) continue;
        c.pass = pass;
        vkCmdPushConstants(cmd, vk.scene.dofLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(c), &c);
        int gw = pass == 5 ? w * n : w * s, gh = pass == 5 ? h * n : h * s;
        vkCmdDispatch(cmd, (uint32_t)(gw + 7) / 8, (uint32_t)(gh + 7) / 8, 1);
        rasterBarrier(cmd);
    }
    if (second >= 0 && sw > 0 && sh > 0) {
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, vk.scene.dofLayout, 0, 1, &ctx->sceneDofSet[second], 0, NULL);
        c.pass = 5;
        c.originX = sx * n; c.originY = sy * n; c.sizeW = sw * n; c.sizeH = sh * n;
        c.layerX = layerX; c.layerY = layerY;
        vkCmdPushConstants(cmd, vk.scene.dofLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(c), &c);
        vkCmdDispatch(cmd, (uint32_t)(sw * n + 7) / 8, (uint32_t)(sh * n + 7) / 8, 1);
        rasterBarrier(cmd);
    }
    gtStop(cmd, q);
    vk.needBarrier = 1;
}

/* The shadows' block for a scene, at the end of the frame's span buffer:
 * returns where it starts, in vec4s, or -1 when the buffer has no room (the
 * callers make room first). */
/* The bytes lightBlock takes for these parameters (with its alignment). */
static size_t lightBlockBytes(const LightParams* p) {
    return 16 + LIGHT_BLOCK_BYTES + (p->particles > 0 ? PARTICLE_BLOCK_BYTES : 0);
}

static int32_t lightBlock(FrameCtx* ctx, const LightParams* p) {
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
     * origin in view space and whether the far backdrop is a painting. */
    float* cl = b + 4 * (4 + SCENE_FIGURES);
    cl[0] = p->clouds; cl[1] = p->cloudSize; cl[2] = p->cloudDrift[0]; cl[3] = p->cloudDrift[1];
    cl[4] = p->roomTrans[0]; cl[5] = p->roomTrans[1]; cl[6] = p->roomTrans[2]; cl[7] = p->cloudFar ? 1.0f : 0.0f;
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
        q[4] = p->dust[k][4]; q[5] = p->dust[k][5]; q[6] = q[7] = 0;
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
    rg[16] = rg[17] = 1.0f; rg[18] = 0;
    rg[19] = p->glintSea ? 1.0f : 0; /* KEEP_SLOT w: the open sea may be where nothing is drawn (water glints) */
    for (int k = 0; k < count; k++) {
        b[8 + 4 * k] = p->figure[k][0]; b[9 + 4 * k] = p->figure[k][1]; b[10 + 4 * k] = p->figure[k][2]; b[11 + 4 * k] = 0;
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
        /* The tiles' masks start empty (pass 20 writes every record and sets the bits). */
        memset(ctx->spans.map + at + LIGHT_BLOCK_BYTES + (5 + 3 * PARTICLES_MAX) * 16, 0,
               PARTICLE_TILES * (PARTICLES_MAX / 8));
    }
    ctx->spanUsed = at + bytes;
    return (int32_t)(at / 16);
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

/* All pixels contribute to the room colour and glare. Let 64 groups gather
 * them concurrently, then reduce their totals in the original final group.
 * Both passes use this frame's span buffer. A full buffer can still use the
 * single-group calculation without interrupting a recorded scene. */
static void recordFog(VkCommandBuffer cmd, FrameCtx* ctx, LightConstants c, VkPipeline* bound) {
    enum { groups = 8, bytes = groups * groups * 5 * 16 }; /* five vec4s a group: light.comp fogColour */
    size_t at = (ctx->spanUsed + 15) & ~(size_t)15;
    c.layerX = 0;
    if (at > 0 && at + bytes <= SPAN_BYTES) {
        ctx->spanUsed = at + bytes;
        c.layerX = (int32_t)(at / 16);
        c.pass = LIGHT_FOG_PARTIAL;
        lightPipeline(cmd, c.pass, bound);
        vkCmdPushConstants(cmd, vk.scene.lightLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(c), &c);
        vkCmdDispatch(cmd, groups, groups, 1);
        lightingPassBarrier(cmd);
    }
    c.pass = LIGHT_FOG;
    lightPipeline(cmd, c.pass, bound);
    vkCmdPushConstants(cmd, vk.scene.lightLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(c), &c);
    vkCmdDispatch(cmd, 1, 1, 1);
}

/* light.comp's passes for a frame, as sceneBlurRecord's: the layers are made
 * from `primary` on the PS1's pixel grid and laid over it and over `second`.
 * (centerX, centerY): the projection centre in the primary's frame. */
static int32_t sceneLightRecord(VkCommandBuffer cmd, FrameCtx* ctx, int primary, int x, int y, int w, int h, int second,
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
    int shafts = p->shafts > 0, clouds = p->clouds > 0, figures = p->figureLight != 0, flicker = p->flicker > 0;
    int area = p->gradeArea > 0 && p->grade > 0, dust = p->dustCount > 0, glare = p->glare > 0;
    int range = p->rangeOn || p->rangeMeasure;
    int surfaces = p->sheen > 0 || p->glints > 0; /* metal sheen, water glints */
    int top = p->top > 0; /* the top light keeps the picture's brightness: its mean, the fog pass's (xg-rgcf.5.33) */
    int32_t block = shadows || fog || particles || shafts || clouds || figures || flicker || area || dust || glare || range || surfaces || top
                        ? lightBlock(ctx, p) : -1;
    if (block < 0) shadows = fog = particles = shafts = clouds = figures = dust = glare = range = surfaces = top = 0; /* no room for the block: none of these here */
    LightConstants c = {0, n, n < 3 ? n : 3, (p->debug ? 1 : 0) | (p->all ? 2 : 0) | (figures ? 4 : 0), x * n, y * n, w * n,
                        h * n, w, h, 0, 0, {p->up[0], p->up[1], p->up[2]}, p->screenZ, centerX, centerY, p->focus,
                        (float)block, p->top, p->shade, p->bounce, p->glow};
    c.flags |= sceneHdrFlag();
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
                    clouds || dust || glare || (range && p->rangeOn) || surfaces;
    for (int pass = 0; pass <= LIGHT_COMPOSITE; pass++) {
        int needed = pass == 0 || (pass == LIGHT_COMPOSITE && composite) ||
                     (pass >= 1 && pass <= 3 && (glow || bounce || particles)) || /* the surroundings (the particles' light too), the glow's wide spreads */
                     ((pass == 4 || pass == 10 || pass == 11) && bounce) ||
                     (pass >= 5 && pass <= 7 && surface) ||                   /* normals, top light, shade */
                     ((pass == 8 || pass == 9) && shade) ||
                     ((pass == 12 || pass == 13) && glow) ||
                     (pass >= LIGHT_SHADOWS && pass < LIGHT_FOG && shadows) ||  /* cast shadows */
                     (pass == LIGHT_FOG && (fog || particles || shafts || area || glare || clouds || top)); /* the fog's colour; the room's brightness and colour; the glare's openness; the light kept */
        /* The sprites in the light (xg-rgcf.5.19): after the shade is
         * smoothed (9), each sprite pixel's part, on the PS1's grid. */
        static int perPass = -1; /* XG_GPU_TIMING_PASSES: each pass its own kind (lp<n>) */
        if (perPass < 0) perPass = getenv("XG_GPU_TIMING_PASSES") != NULL;
        if (pass == 10 && figures && surface) {
            int pq = perPass ? (gtStop(cmd, q), gtStart(cmd, GT_LP0 + 24)) : -1;
            c.pass = 24;
            lightPipeline(cmd, c.pass, &bound);
            vkCmdPushConstants(cmd, vk.scene.lightLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(c), &c);
            vkCmdDispatch(cmd, (uint32_t)(w + 7) / 8, (uint32_t)(h + 7) / 8, 1);
            lightingPassBarrier(cmd);
            if (perPass) { gtStop(cmd, pq); q = gtStart(cmd, GT_LIGHT); }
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
        c.pass = pass;
        if (pass == LIGHT_COMPOSITE) { /* XG_GPU_TIMING: the composite on its own ("composite") */
            gtStop(cmd, q);
            q = gtStart(cmd, GT_COMPOSITE);
        } else if (perPass) {
            gtStop(cmd, q);
            q = gtStart(cmd, GT_LP0 + pass);
        }
        if (pass == LIGHT_FOG) {
            recordFog(cmd, ctx, c, &bound);
            lightingPassBarrier(cmd);
            continue;
        }
        lightPipeline(cmd, c.pass, &bound);
        vkCmdPushConstants(cmd, vk.scene.lightLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(c), &c);
        /* The PS1's grid, a quarter of it (the surroundings' brightness and
         * the glow's wide spreads, 1-3; the bounce, 10 and 11), and the
         * copy's own for the composite. */
        int quarter = (pass >= 1 && pass <= 3) || pass == 10 || pass == 11;
        /* (the shadows' passes, 14-17, run on the PS1's grid) */
        int gw = pass == LIGHT_COMPOSITE ? w * n : quarter ? (w + 3) / 4 : w;
        int gh = pass == LIGHT_COMPOSITE ? h * n : quarter ? (h + 3) / 4 : h;
        vkCmdDispatch(cmd, (uint32_t)(gw + 7) / 8, (uint32_t)(gh + 7) / 8, 1);
        lightingPassBarrier(cmd);
    }
    if (range && composite && p->rangeMeasure) {
        /* 'Keep contrast': the ends of the picture as shown, for the host to read when this context comes round. */
        c.pass = LIGHT_RANGE;
        lightPipeline(cmd, LIGHT_RANGE, &bound);
        vkCmdPushConstants(cmd, vk.scene.lightLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(c), &c);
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
    if (second >= 0 && sw > 0 && sh > 0 && composite) {
        lightPipeline(cmd, LIGHT_COMPOSITE, &bound);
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
static void sceneParticlesRecord(VkCommandBuffer cmd, FrameCtx* ctx, int primary, int x, int y, int w, int h, int second,
                                 int sx, int sy, int sw, int sh, int layerX, int layerY, int n, const LightParams* p,
                                 float centerX, float centerY, int32_t block, int brightness) {
    if (block < 0 || p->particles <= 0) return;
    rasterBarrier(cmd);
    vk.needBarrier = 0;
    int q = gtStart(cmd, GT_PLACE); /* placing them ("place"), then each pixel's ("particles") */
    VkPipeline bound = VK_NULL_HANDLE;
    lightPipeline(cmd, brightness ? LIGHT_FOG : 20, &bound);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, vk.scene.lightLayout, 0, 1, &ctx->sceneLightSet[primary], 0, NULL);
    LightConstants c = {20, n, n < 3 ? n : 3, sceneHdrFlag(), x * n, y * n, w * n, h * n, w, h, 0, 0,
                        {p->up[0], p->up[1], p->up[2]}, p->screenZ, centerX, centerY, p->focus, (float)block,
                        p->top, p->shade, p->bounce, p->glow};
    c.color = vk.hiColor;
    c.ditherX = vk.scene.ditherX; c.ditherY = vk.scene.ditherY;
    if (brightness) {
        /* A block of this frame's own (sceneParticlesDraw): the room's
         * brightness again (the fog's pass), from the lighting's layers. */
        recordFog(cmd, ctx, c, &bound);
        rasterBarrier(cmd);
    }
    lightPipeline(cmd, 20, &bound);
    vkCmdPushConstants(cmd, vk.scene.lightLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(c), &c);
    vkCmdDispatch(cmd, PARTICLES_MAX / 64, 1, 1); /* one invocation a particle */
    rasterBarrier(cmd);
    gtStop(cmd, q);
    q = gtStart(cmd, GT_PARTICLES);
    c.pass = 21;
    lightPipeline(cmd, 21, &bound);
    vkCmdPushConstants(cmd, vk.scene.lightLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(c), &c);
    vkCmdDispatch(cmd, (uint32_t)(w * n + 7) / 8, (uint32_t)(h * n + 7) / 8, 1);
    rasterBarrier(cmd);
    if (second >= 0 && sw > 0 && sh > 0) {
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, vk.scene.lightLayout, 0, 1, &ctx->sceneLightSet[second], 0, NULL);
        c.originX = sx * n; c.originY = sy * n; c.sizeW = sw * n; c.sizeH = sh * n;
        c.layerX = layerX; c.layerY = layerY;
        vkCmdPushConstants(cmd, vk.scene.lightLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(c), &c);
        vkCmdDispatch(cmd, (uint32_t)(sw * n + 7) / 8, (uint32_t)(sh * n + 7) / 8, 1);
        rasterBarrier(cmd);
    }
    gtStop(cmd, q);
    vk.needBarrier = 1;
}

/* The frame context sceneLight recorded the particles' block into. When a
 * submission comes between (Battling's scenes did, before they went without), the particles take a block
 * of the new frame's own, and its sets are written for it. */
static FrameCtx* sceneParticleFrame;

/* The lighting for a frame of the copy (sceneBlur's arguments): the block
 * the particles take after the blur (sceneParticlesDraw), or -1. */
static int32_t sceneLight(int primary, int x, int y, int w, int h, int second, int sx, int sy, int sw, int sh,
                          int layerX, int layerY, int n, const LightParams* p, float centerX, float centerY) {
    if (w <= 0 || h <= 0 || n <= 0) return -1;
    if (!sceneLightImages(w, h)) return -1;
    if (vk.hiN != n) return -1;
    cpuResolveFlush();
    endBatch();
    /* Room for the shadows' and particles' block in this frame's span buffer. */
    if ((p->all || p->shadow > 0 || p->fogMost > 0 || p->particles > 0 || p->shafts > 0 || p->clouds > 0 || p->figureLight ||
         p->flicker > 0 || (p->gradeArea > 0 && p->grade > 0) || p->dustCount > 0 || p->glare > 0) &&
        frame()->spanUsed + lightBlockBytes(p) > SPAN_BYTES &&
        !vk.presentAcquired)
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
        block = lightBlock(ctx, p);
        if (block < 0) return;
    }
    sceneLightSets(ctx, primary);
    if (second >= 0) sceneLightSets(ctx, second);
    sceneParticlesRecord(recording(), ctx, primary, x, y, w, h, second, sx, sy, sw, sh, layerX, layerY, n, p, centerX,
                         centerY, block, moved);
}

/* The film (xg-rgcf.5.41): light.comp's pass 27, the matte and the grain over
 * every pixel of the frame, the scene's last step (after the lighting, the
 * blur and the particles, so the grain stays sharp in the blurred parts). It
 * reads only the copy, so it runs with or without the lighting; its two
 * numbers ride in the lighting's strengths, which it does not read. The
 * second target's pixels sit at `layer` in the primary's frame (as the
 * composite's), so the grain's pattern falls on the same places of both. */
static void sceneFilmRecord(VkCommandBuffer cmd, FrameCtx* ctx, int primary, int x, int y, int w, int h, int second,
                            int sx, int sy, int sw, int sh, int layerX, int layerY, int n, const LightParams* p) {
    if (p->matte <= 0 && p->grain <= 0) return;
    rasterBarrier(cmd);
    vk.needBarrier = 0;
    int q = gtStart(cmd, GT_FILM);
    VkPipeline bound = VK_NULL_HANDLE;
    lightPipeline(cmd, LIGHT_FILM, &bound);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, vk.scene.lightLayout, 0, 1, &ctx->sceneLightSet[primary], 0, NULL);
    LightConstants c = {LIGHT_FILM, n, 1, 0, x * n, y * n, w * n, h * n, w, h, 0, 0, {0, 0, 0}, 0, 0, 0, 0, -1.0f,
                        p->matte, p->grain, 0, 0};
    c.color = vk.hiColor;
    c.ditherX = vk.scene.ditherX; c.ditherY = vk.scene.ditherY;
    vkCmdPushConstants(cmd, vk.scene.lightLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(c), &c);
    vkCmdDispatch(cmd, (uint32_t)(w * n + 7) / 8, (uint32_t)(h * n + 7) / 8, 1);
    if (second >= 0 && sw > 0 && sh > 0) {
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

/* The film for a frame of the copy (sceneBlur's arguments). */
static void sceneFilm(int primary, int x, int y, int w, int h, int second, int sx, int sy, int sw, int sh,
                      int layerX, int layerY, int n, const LightParams* p) {
    if ((p->matte <= 0 && p->grain <= 0) || w <= 0 || h <= 0 || n <= 0 || vk.hiN != n) return;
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
    vk.scene.active = 0;
    if (p == NULL || vk.hiN == 0) return;
    int blur = p->dof.radius > 0 || p->dof.debug || p->dof.tilt > 0, light = p->light.on;
    int film = p->light.matte > 0 || p->light.grain > 0;
    if (!blur && !light && !film) return;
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
        idleDevice();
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
    if (target) hiWideRows(dst.y1+1);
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

int gvkHiConfigure(int n, int color) {
    /* An explicit switch to the exact picture (Shift+F4, a 1x choice, a
     * smaller window) retries every scale; anything else stays below one
     * whose wide copy could not grow (hiWideExhausted). */
    if (n == 0 && vk.hiN != 0) vk.hiFailN = 0;
    return hiConfigure(hiScaleAllowed(n), color);
}

static int hiConfigure(int n, int color) {
    cpuResolveFlush();
    if (vk.hiColor != color) gvkHiEffectReset();
    vk.hiColor = color;
    if (vk.device == VK_NULL_HANDLE || n == vk.hiN) {
        return vk.hiN;
    }
    vramFlushCpuWrites((VRect){0,0,VRAM_W-1,VRAM_H-1});
    gvkGpuTimeReset();
    gvkHiEffectReset();
    idleDevice();
    destroyImage(&vk.hiEffect,&vk.hiEffectMemory,&vk.hiEffectView);
    vk.hiEffectW=vk.hiEffectH=0;
    destroyImage(&vk.hiVram, &vk.hiVramMemory, &vk.hiVramView);
    destroyImage(&vk.hiWide, &vk.hiWideMemory, &vk.hiWideView);
    destroyImage(&vk.hiWideCold,&vk.hiWideColdMemory,&vk.hiWideColdView);
    hiSpareFree();
    vk.hiWideColdW=vk.hiWideColdH=vk.hiWideColdY=vk.hiWideRecentH=vk.hiWideTrimClock=0;
    vk.hiWideColdPxW=vk.hiWideColdPxH=vk.hiWideSpareW=vk.hiWideSpareH=0;
    vk.hiWideQuiet=vk.hiWideQuietH=vk.hiWideKept=0;
    destroyImage(&vk.hiScratch, &vk.hiScratchMemory, &vk.hiScratchView);
    destroyImage(&vk.hiStash, &vk.hiStashMemory, &vk.hiStashView);
    vk.hiN = 0;
    vk.hiWideW = vk.hiWideH = 0;
    vk.hiWideSystem = 0;
    vk.hiScratchW = vk.hiScratchH = 0;
    vk.hiCount = vk.hiWideCount = 0;
    vk.hiWideScanned = 0; vk.hiWideDependent = 0;
    if (n > 0) {
        int ww = (vk.wideExtent + 63) & ~63;
        ww = ww > WIDE_W ? WIDE_W : ww;
        int ok = createNativeImage32(&vk.hiVram, &vk.hiVramMemory, &vk.hiVramView, VRAM_W * n, VRAM_H * n) &&
                 createImage32Memory(&vk.hiStash, &vk.hiStashMemory, &vk.hiStashView, HI_STASH_W * n,
                                     HI_STASH_SLOTS * HI_STASH_H * n,1);
        int made = !ww ? 1 : ok ? createNativeImage32(&vk.hiWide,&vk.hiWideMemory,&vk.hiWideView,ww*n,VRAM_H*n) : 0;
        ok = ok && made;
        vk.hiWideSystem = made == 2;
        if (!ok) {
            gpuLog("hires: no room for the copy at %dx; upscaling off", n);
            destroyImage(&vk.hiVram, &vk.hiVramMemory, &vk.hiVramView);
            destroyImage(&vk.hiWide, &vk.hiWideMemory, &vk.hiWideView);
            destroyImage(&vk.hiStash, &vk.hiStashMemory, &vk.hiStashView);
            n = 0;
        } else {
            vk.hiWideW = vk.hiWide != VK_NULL_HANDLE ? ww : 0;
            vk.hiWideH = vk.hiWideW ? VRAM_H : 0;
        }
    }
    vk.hiN = n;
    writeHiSets();
    if (n > 0) {
        VkCommandBuffer cmd = recording();
        toGeneral(cmd, vk.hiVram);
        toGeneral(cmd, vk.hiStash);
        toGeneral(cmd, vk.hiWide);
        vk.needBarrier = 1;
        hiReplicate(0, 0, (VRect){0, 0, VRAM_W - 1, VRAM_H - 1}, 0, 0);
        if (vk.hiWideW > 0) {
            hiReplicate(1, 1, (VRect){0, 0, vk.hiWideW - 1, vk.hiWideH - 1}, 0, 0);
        }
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

/* Reserve first: vertex pressure or snapshot pressure can roll over to a
 * different context. Bind offsets only after both reservations succeed. */
static int64_t hiSpanSample(FrameCtx* f, const TextureSample* sample) {
    for (int i = 0; i < f->sampleCount; ++i)
        if (f->samples[i].revision == sample->revision && f->samples[i].u == sample->u &&
            f->samples[i].v == sample->v && f->samples[i].w == sample->w &&
            f->samples[i].h == sample->h && f->samples[i].scale == sample->scale)
            return f->samples[i].base;
    return -1;
}

static size_t hiSampleBytes(const TextureSample* sample, size_t pixels) {
    return ((sample->indices ? pixels : pixels * 4) + 15) & ~(size_t)15;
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
    f->spanUsed += hiSampleBytes(sample, pixels);
    int i = f->sampleCount++;
    f->samples[i].revision = sample->revision;
    f->samples[i].u = sample->u; f->samples[i].v = sample->v;
    f->samples[i].w = sample->w; f->samples[i].h = sample->h;
    f->samples[i].scale = sample->scale; f->samples[i].base = base;
    return base;
}

static void hiDrawTexture(const HiVertex* v, int n, int wide, const TextureSample* sample, int filter,
                          int captured, int face, const TextureSample* packMips) {
    if (vk.hiN == 0 || n <= 0 || (wide && vk.hiWide == VK_NULL_HANDLE)) return;
    /* A live face stays within its scissor and ordinary indexed textures
     * read native VRAM. Once those rows exist the copy cannot grow. */
    int rowsFit = face && !(v->mode & DRAW_FILL) && (int)(v->clipMax >> 16) < vk.hiWideH &&
                  (!(v->mode & DRAW_TEXTURED) || ((v->tex >> 7) & 3) < 2 || !v->wideTex || sample);
    if (wide && !rowsFit) {
        int rows = 0;
        for (int i=0;i<n;i++) {
            const HiVertex* a=&v[i];
            int bottom=(int)(a->clipMax>>16)+1;
            int edge=isfinite(a->y) ? (int)ceilf(fminf(fmaxf(a->y+1,0),WIDE_H)) : WIDE_H;
            if (!(a->mode&DRAW_FILL) && bottom<edge) edge=bottom;
            if (edge>rows) rows=edge;
            /* All possible wrapped UVs, including texture-window remapping.
             * Pack/cache samples have private storage and need no native rows. */
            if (!sample && (!captured || !a->sample[3]) && (a->mode&DRAW_TEXTURED) &&
                ((a->tex>>7)&3)>=2 && a->wideTex) {
                int start=(((a->tex>>4)&1)*256+((int32_t)(a->wideTex<<1)>>17))&(WIDE_H-1);
                int end=start+256;
                if (end>WIDE_H) end=WIDE_H;
                if (end>rows) rows=end;
            }
        }
        hiWideRows(rows);
        if (vk.hiN == 0) return; /* growth under memory pressure turned upscaling off */
    }
    if (cpuResolve && cpuResolve->pending && hiNeedsNative(v,n,wide)) cpuResolveFlush();
    hiReserve(n, wide);
    uint32_t info[4] = {0};
    uint32_t mipRef = 0;
    if (sample) {
        int singleChain = !packMips && (filter & TEXTURE_FILTER_ANISOTROPIC) != 0;
        int w = sample->w * sample->scale, h = sample->h * sample->scale;
        size_t pixels = singleChain ? textureMipmapPixels(w, h) : (size_t)w * h;
        FrameCtx* before = frame();
        int64_t kept = sample->keep ? resPlace(sample, pixels, singleChain ? RES_NATIVE_MIPS : RES_IMAGE) : -1;
        int64_t mipKept = -1;
        size_t mipPixels = 0;
        if (packMips) {
            int mw = packMips->w * packMips->scale, mh = packMips->h * packMips->scale;
            mipPixels = textureMipmapPixels(mw, mh) - (size_t)mw * mh;
            if (packMips->keep) mipKept = resPlace(packMips, mipPixels, RES_PACK_MIPS);
        }
        if (frame() != before || !vk.rendering) hiReserve(n, wide);

        /* Both references must be made in the same frame context. Reserve
         * any span uploads together before making either reference. */
        size_t bytes = kept < 0 ? hiSampleBytes(sample, pixels) : 0;
        size_t mipBytes = packMips && mipKept < 0 ? hiSampleBytes(packMips, mipPixels) : 0;
        /* Multi-MiB page chains must be resident. Streaming several of
         * them through the span arena per frame would repeatedly submit
         * the batch. Continue with anisotropic taps from level zero. */
        if (mipBytes > (256u << 10) || bytes + mipBytes > SPAN_BYTES) mipBytes = 0;
        if (bytes <= SPAN_BYTES) {
            FrameCtx* f = frame();
            int64_t base = kept < 0 ? hiSpanSample(f, sample) : kept;
            int64_t mip = mipBytes ? hiSpanSample(f, packMips) : mipKept;
            size_t append = (base < 0 ? bytes : 0) + (mip < 0 ? mipBytes : 0);
            int slots = (base < 0) + (mipBytes && mip < 0);
            if (f->spanUsed + append > SPAN_BYTES || f->sampleCount + slots > (int)(sizeof(f->samples) / sizeof(f->samples[0]))) {
                endBatch(); submitFrame(NULL, NULL); hiReserve(n, wide);
                f = frame();
                base = kept;
                mip = mipKept;
            }
            if (base < 0) base = hiWriteSpanSample(f, sample, pixels);
            if (mipBytes && mip < 0) mip = hiWriteSpanSample(f, packMips, mipPixels);
            if (packMips) {
                mipRef = mip < 0 ? 0x40000000u : (uint32_t)mip | (mipKept >= 0 ? 0x80000000u : 0u);
            }
            info[0] = (uint32_t)base;
            info[1] = ((uint32_t)sample->u & 0xffffu) | ((uint32_t)sample->v & 0xffffu) << 16;
            info[2] = (uint32_t)sample->w | (uint32_t)sample->h << 16;
            info[3] = (uint32_t)(filter + 1) | (uint32_t)sample->scale << 8 |
                      (kept >= 0 ? 1u << 16 : 0u) | (sample->indices ? 1u << 17 : 0u);
        } else {
            packMips = NULL; /* unavailable resident space for an oversized base image */
        }
    }
    if (vk.orderedEnabled)
        noteFaceBounds(wide, wide ? vk.hiWideCount : vk.hiCount, v, n, face);
    HiVertex* dst = wide ? &hiWideBuf[vk.hiWideCount] : &hiBuf[vk.hiCount];
    memcpy(dst,v,(size_t)n*sizeof(*v));
    if (!captured && (!face || sample)) for (int k = 0; k < n; ++k) {
        memcpy(dst[k].sample, info, sizeof(info));
        // For sampled pack faces wideEdge has no framebuffer addressing
        // role. Carry the separate, optionally resident lower mip chain.
        if (packMips) dst[k].wideEdge = mipRef;
    }
    if (wide) vk.hiWideCount += (uint32_t)n; else vk.hiCount += (uint32_t)n;
}
void gvkHiDrawTexture(const HiVertex* v,int n,int wide,const TextureSample* sample,int filter) {hiDrawTexture(v,n,wide,sample,filter,0,0,NULL);}
int gvkHiSealFace(const HiVertex src[3], unsigned perimeter, int depth, int wide) {
    if (!vk.hiN || (wide && (!vk.hiWide || (src->mode & DRAW_FILL) ||
        (int)(src->clipMax >> 16) >= vk.hiWideH ||
        ((src->mode & DRAW_TEXTURED) && ((src->tex >> 7) & 3) >= 2 && src->wideTex)))) return 0;
    if (cpuResolve && cpuResolve->pending && hiNeedsNative(src, 3, wide)) cpuResolveFlush();
    int maximum = 3 + 6 * ((perimeter & 1) + ((perimeter >> 1) & 1) + ((perimeter >> 2) & 1));
    hiReserve(maximum, wide);
    uint32_t* count = wide ? &vk.hiWideCount : &vk.hiCount;
    HiVertex* dst = (wide ? hiWideBuf : hiBuf) + *count;
    int n = gp0SealTriangle(src, dst, perimeter, depth);
    if (vk.orderedEnabled) noteFaceBounds(wide, *count, dst, n, 1);
    *count += n;
    return 1;
}
void gvkHiDrawFace(const HiVertex* v, int n, int wide, const TextureSample* sample, int filter,
                   const TextureSample* packMips) {
    hiDrawTexture(v, n, wide, sample, filter, 0, 1, packMips);
}
void gvkHiDrawCaptured(const HiVertex* v,int n,int wide) {hiDrawTexture(v,n,wide,NULL,0,1,0,NULL);}
void gvkHiDraw(const HiVertex* v, int n) { gvkHiDrawTexture(v,n,0,NULL,0); }
void gvkHiDrawWide(const HiVertex* v, int n) { gvkHiDrawTexture(v,n,1,NULL,0); }

/* A vertex's raster shift (HiVertex.rasterShift), in 1x pixels. */
static int rasterShiftX(const HiVertex* v) { return (int16_t)(v->rasterShift & 0xFFFFu); }
static int rasterShiftY(const HiVertex* v) { return (int16_t)(v->rasterShift >> 16); }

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
static VkRect2D hiMsaaScissor(const HiVertex* vertices, uint32_t count, int raster, int w, int h) {
    VkRect2D clip = hiBatchScissor(vertices, count, raster, w, h);
    if (!clip.extent.width || !clip.extent.height) return clip;
    float left = INFINITY, top = INFINITY, right = -INFINITY, bottom = -INFINITY;
    for (uint32_t i = 0; i < count; ++i) {
        const HiVertex* v = vertices + i;
        if (!isfinite(v->x) || !isfinite(v->y) || !isfinite(v->w) || v->w <= 0) return clip;
        left = fminf(left, v->x + rasterShiftX(v));
        top = fminf(top, v->y + rasterShiftY(v));
        right = fmaxf(right, v->x + rasterShiftX(v));
        bottom = fmaxf(bottom, v->y + rasterShiftY(v));
    }
    /* The vertex shader adds half a raster pixel. Leave one native pixel
     * at either edge for that offset and the rasterizer's rounding. */
    int x0 = (int)fmax(clip.offset.x, fmin(w, (floor(left) - 1) * raster));
    int y0 = (int)fmax(clip.offset.y, fmin(h, (floor(top) - 1) * raster));
    int x1 = (int)fmin(clip.offset.x + (int)clip.extent.width, fmax(0, (ceil(right) + 1) * raster));
    int y1 = (int)fmin(clip.offset.y + (int)clip.extent.height, fmax(0, (ceil(bottom) + 1) * raster));
    if (x1 <= x0 || y1 <= y0) return (VkRect2D){0};
    return (VkRect2D){{x0, y0}, {(uint32_t)(x1-x0), (uint32_t)(y1-y0)}};
}

/* A single triangle has only one invocation per destination sample. Two
 * triangles sharing an edge are also disjoint when their other corners
 * lie on opposite sides of that edge. The identical shared endpoints go
 * through the same vertex transform and Vulkan's top-left coverage rule.
 * Every other batch keeps ordered fragment interlock. */
static int hiTrianglesDisjoint(const HiVertex* a,const HiVertex* b) {
    float ax0=fminf(a[0].x,fminf(a[1].x,a[2].x)),ax1=fmaxf(a[0].x,fmaxf(a[1].x,a[2].x));
    float ay0=fminf(a[0].y,fminf(a[1].y,a[2].y)),ay1=fmaxf(a[0].y,fmaxf(a[1].y,a[2].y));
    float bx0=fminf(b[0].x,fminf(b[1].x,b[2].x)),bx1=fmaxf(b[0].x,fmaxf(b[1].x,b[2].x));
    float by0=fminf(b[0].y,fminf(b[1].y,b[2].y)),by1=fmaxf(b[0].y,fmaxf(b[1].y,b[2].y));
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
static int hiBatchDisjoint(const HiVertex* v,uint32_t count) {
    if(count==3)return 1;
    if(count>192)return 0;
    for(uint32_t i=0;i<count;i+=3)for(uint32_t j=0;j<i;j+=3)
        if(!hiTrianglesDisjoint(v+i,v+j))return 0;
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
     * or pack-sampled triangles (sample words: hiDrawTexture). A 1x texel
     * sprite comes out the same: its texel blocks are whole 1x pixels, so
     * no 2x2 block straddles a texel. */
    return (a->mode & (DRAW_FILL | DRAW_RESOLVED)) == 0 && a->sample[3] == 0;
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

static int hiSceneTriangle(const HiVertex* a) {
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
static int hiViewportSize(int extent) {
    int p = 1;
    while (p < extent) p <<= 1;
    return (uint32_t)p <= vk.limits.maxViewportDimensions[0] && (uint32_t)p <= vk.limits.maxViewportDimensions[1] ? p : extent;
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

static void tileHiPass(FrameCtx* f, int wide, const HiVertex* v, VkDeviceSize offset, uint32_t count, int tw, int th,
                       const HiDrawConstants* c) {
    int n = vk.hiN;
    int iw = wide ? vk.hiWideW * n : VRAM_W * n, ih = wide ? vk.hiWideH * n : VRAM_H * n;
    OrderedBox box = tileHiBounds(wide, v, count, n, iw < tw ? iw : tw, ih < th ? ih : th);
    VkPipeline pipeline = wide ? vk.tileHiWideDraw : vk.tileHiDraw;
    if (n == 1 && vk.tileUnit[0][wide]) pipeline = vk.tileUnit[0][wide];
    tilePass(f, wide ? vk.hiWideView : vk.hiVramView, VK_NULL_HANDLE, wide ? vk.tileHiWideDraw : vk.tileHiDraw,
             vk.hiLayout, offset, 0, count, box, tw, th, c, sizeof(*c));
}

/* A registered scene's batch (hires_tile_depth.frag): as tileHiPass's, with
 * the target's depth plane as the second attachment. */
static void tileHiDepthPass(FrameCtx* f, int wide, const HiVertex* v, VkDeviceSize offset, uint32_t count, int tw,
                            int th, const HiDrawConstants* c) {
    int n = vk.hiN, t = wide ? SCENE_WIDE : SCENE_NARROW;
    int iw = wide ? vk.hiWideW * n : VRAM_W * n, ih = wide ? vk.hiWideH * n : VRAM_H * n;
    if (iw > vk.scene.planeW[t]) iw = vk.scene.planeW[t];
    if (ih > vk.scene.planeH[t]) ih = vk.scene.planeH[t];
    OrderedBox box = tileHiBounds(wide, v, count, n, iw < tw ? iw : tw, ih < th ? ih : th);
    VkPipeline pipeline = wide ? vk.tileHiWideDepthDraw : vk.tileHiDepthDraw;
    if (n == 1 && vk.tileUnit[1][wide]) pipeline = vk.tileUnit[1][wide];
    tilePass(f, wide ? vk.hiWideView : vk.hiVramView, vk.scene.planeView[t],
             pipeline, vk.hiLayout, offset, 0, count, box, tw, th, c,
             sizeof(*c));
}

/* One bounded device-local buffer shared by the copies. Wide scissors can
 * be split into disjoint bands so the buffer does not grow with upscale. */
#define HI_MSAA_BYTES (32u << 20)
#define HI_MSAA_STAMP_BYTES (8u << 20)

static int hiMsaaSamplesSupported(int samples) {
    return (samples == 2 || samples == 4) &&
           (vk.limits.framebufferNoAttachmentsSampleCounts & (unsigned)samples) != 0 &&
           (vk.msaa.unavailable & (unsigned)samples) == 0;
}

int gvkMsaaSupported(int samples) {
    return (vk.interlock || vk.orderedEnabled) && hiMsaaSamplesSupported(samples);
}

static int hiMsaaOrderedLayout(void) {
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
    VkResult result = vkCreateComputePipelines(vk.device, VK_NULL_HANDLE, 1, &ci, NULL, &pipeline);
    vkDestroyShaderModule(vk.device, module, NULL);
    if (result == VK_SUCCESS) return pipeline;
    vkDestroyPipeline(vk.device, pipeline, NULL);
    return VK_NULL_HANDLE;
}

static int hiMsaaScratch(void) {
    if (vk.msaa.set) return 1;
    int ordered = vk.orderedEnabled;
    if ((ordered && !hiMsaaOrderedLayout()) ||
        !deviceBuffer(&vk.msaa.scratch, &vk.msaa.memory, HI_MSAA_BYTES,
                      VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT)) {
        vk.msaa.unavailable = 2 | 4;
        return 0;
    }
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
            VkDescriptorBufferInfo bi[2] = {{vk.msaa.scratch, 0, HI_MSAA_STAMP_BYTES},
                {vk.msaa.scratch, HI_MSAA_STAMP_BYTES, HI_MSAA_BYTES - HI_MSAA_STAMP_BYTES}};
            VkWriteDescriptorSet writes[2] = {{0}};
            uint32_t count = ordered ? 1 : 2;
            if (ordered) bi[0].range = HI_MSAA_BYTES;
            for (uint32_t i = 0; i < count; i++) {
                writes[i] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                    .dstSet = vk.msaa.set, .dstBinding = i, .descriptorCount = 1,
                    .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &bi[i]};
            }
            vkUpdateDescriptorSets(vk.device, count, writes, 0, NULL);
            gpuLog("scene MSAA: 32 MiB sample buffer");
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
    vk.msaa.unavailable = 2 | 4;
    return 0;
}

static VkPipeline hiMsaaCompileDraw(int samples, int ordered, int depth, int coarse, int wide) {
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
    return makeHiPipeline(vs.code, vs.bytes, fs.code, fs.bytes, 3, depth, VK_FALSE,
                          (VkSampleCountFlagBits)samples);
}

/* Compile the saved settings during startup. The worker owns its results
 * until joined and only reads the device and immutable pipeline layouts. */
static struct {
    SDL_Thread* thread;
    int samples, ordered;
    unsigned drawMask, resolveMask;
    VkPipeline draw[2][2][2], resolve[2];
    uint64_t elapsed;
} msaaBuild;

static unsigned hiMsaaDrawBit(int depth, int coarse, int wide) {
    return 1u << (4 * depth + 2 * coarse + wide);
}

static int SDLCALL hiMsaaBuildRun(void* unused) {
    (void)unused;
    uint64_t start = SDL_GetTicksNS();
    for (int depth = 0; depth < 2; ++depth) {
        if (msaaBuild.resolveMask & (1u << depth)) {
            msaaBuild.resolve[depth] = hiMsaaCompileResolve(depth);
            if (!msaaBuild.resolve[depth]) continue;
        }
        for (int coarse = 0; coarse < 2; ++coarse) for (int wide = 0; wide < 2; ++wide) {
            if (msaaBuild.drawMask & hiMsaaDrawBit(depth, coarse, wide))
                msaaBuild.draw[depth][coarse][wide] = hiMsaaCompileDraw(msaaBuild.samples, msaaBuild.ordered, depth, coarse, wide);
        }
    }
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
    }
    if (!msaaBuild.drawMask && !msaaBuild.resolveMask) return;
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

static VkPipeline hiMsaaPipeline(int samples, int depth, int coarse, int wide) {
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
            *pipeline = hiMsaaCompileDraw(samples, vk.orderedEnabled, depth, coarse, wide);
    }
    if (!scratch || !*pipeline || (vk.orderedEnabled && !vk.msaa.resolve[depth])) {
        vk.msaa.unavailable |= (unsigned)samples;
        gpuLog("scene MSAA: %dx unavailable", samples);
        return VK_NULL_HANDLE;
    }
    return *pipeline;
}

static void hiDrawState(VkCommandBuffer cmd, VkPipeline pipeline, VkDescriptorSet target, VkDescriptorSet depth,
                        const HiDrawConstants* c) {
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    VkDescriptorSet sets[] = {target, depth};
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vk.hiLayout, 0, depth ? 2 : 1, sets, 0, NULL);
    VkViewport viewport = {0, 0, (float)c->targetW, (float)c->targetH, 0, 1};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
}

static uint32_t hiMsaaEpoch(VkCommandBuffer cmd) {
    if (vk.msaa.epoch == 0) {
        vkCmdFillBuffer(cmd, vk.msaa.scratch, 0, HI_MSAA_STAMP_BYTES, 0);
        rasterBarrier(cmd);
    }
    return ++vk.msaa.epoch;
}

static unsigned hiMsaaPoints(int samples) {
    unsigned bytes = (HI_MSAA_BYTES - HI_MSAA_STAMP_BYTES) / (unsigned)samples;
    if (bytes > HI_MSAA_STAMP_BYTES) bytes = HI_MSAA_STAMP_BYTES;
    return bytes / sizeof(uint32_t);
}

static void hiOrderedMsaaDraw(FrameCtx* f, const HiVertex* v, VkDeviceSize offset, uint32_t count,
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
            .sampleBase = HI_MSAA_STAMP_BYTES / sizeof(uint32_t)}};
    for (int y = clip.offset.y; y < bottom; y += rows) {
        int end = bottom - y < rows ? bottom : y + rows;
        band.clip = (OrderedBox){clip.offset.x, y, clip.offset.x + (int)clip.extent.width, end};
        band.constants.y = y;
        band.constants.epoch = hiMsaaEpoch(f->cmd);
        drawOrdered(f, v, sizeof(*v), offset, 0, count, n, raster, w, h, wide ? 3 : 2,
                    draw, sizeof(*draw), target, depth, &draw->depthX, &band);
    }
}

static void hiMsaaDraw(VkCommandBuffer cmd, VkPipeline pipeline, VkDescriptorSet target, VkDescriptorSet depth,
                       VkRect2D clip, HiDrawConstants* c, int samples, uint32_t first, uint32_t count) {
    if (!clip.extent.width || !clip.extent.height) return;
    hiDrawState(cmd, pipeline, target, depth, c);
    int scale = c->rasterScale, n = c->n;
    /* The scissor starts and ends on native pixel boundaries. A coarse row
     * expands to fine rows starting at ceil(y * n / scale). Size the buffer
     * for those fine pixels so mixed-scale blending stays exact. */
    c->sampleX = clip.offset.x * n / scale;
    c->sampleStride = (int)clip.extent.width * n / scale;
    int fineRows = hiMsaaPoints(samples) / c->sampleStride;
    int maxRows = fineRows * scale / n;
    int bottom = clip.offset.y + (int)clip.extent.height;
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vk.hiLayout, 2, 1, &vk.msaa.set, 0, NULL);
    VkRenderingInfo ri = {.sType = VK_STRUCTURE_TYPE_RENDERING_INFO, .layerCount = 1};
    while (clip.offset.y < bottom) {
        int rows = bottom - clip.offset.y;
        if (rows > maxRows) rows = maxRows;
        clip.extent.height = (uint32_t)rows;
        c->sampleEpoch = hiMsaaEpoch(cmd);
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

static void drawHiBatch(FrameCtx* f, int wide) {
    static uint8_t coarseMark[HI_MAX / 3];
    uint32_t count = wide ? vk.hiWideCount : vk.hiCount;
    const HiVertex* src = wide ? hiWideBuf : hiBuf;
    int n = vk.hiN;
    int tw = (wide ? vk.hiWideW : VRAM_W) * n, th = (wide ? WIDE_H : VRAM_H) * n;
    /* The VRAM copy's triangles rasterise where the wide pass rasterises them
     * (HiVertex.rasterShift): its render area reaches as far as the wide
     * target's, within the device's limit (beyond it the shift is dropped:
     * the copies then differ at edges as they did before). */
    int rw = tw, rh = th;
    if (!wide && vk.hiWide != VK_NULL_HANDLE) {
        rw = vk.hiWideW * n > tw ? vk.hiWideW * n : tw;
        rh = (VRAM_H + 256) * n;
        if ((uint32_t)rw > vk.limits.maxFramebufferWidth) rw = tw;
        if ((uint32_t)rh > vk.limits.maxFramebufferHeight) rh = th;
    }
    if (wide) {
        vk.hiWideCount = 0;
        vk.hiWideScanned = 0; vk.hiWideDependent = 0;
    } else {
        vk.hiCount = 0;
    }
    if (n == 0 || tw == 0 || count == 0) {
        return;
    }
    /* A registered scene's batches also store depth (scene.c): the wide
     * target's only when it has a depth image of its own. */
    int sceneDepth = vk.scene.active && (!wide || vk.scene.targets == 2) && (!vk.orderedEnabled || vk.orderedDepthState > 0);
    if (sceneDepth) sceneSets(f, wide ? SCENE_WIDE : SCENE_NARROW);
    /* This pass reads the native VRAM and the copies written by the
     * preceding passes, including when there was no wide draw. */
    rasterBarrier(f->cmd);
    if(vk.orderedEnabled) {
        int q = gtStart(f->cmd, wide ? GT_HIWIDE : GT_HIRES);
        VkDeviceSize offset=f->vertexUsed;
        const int raster = hiresSceneScaleNow();
        const int samples = hiresSceneMsaaNow();
        int classify = (raster < n || samples) && hiBatchSceneRuns(src, count, coarseMark);
        for (uint32_t i = 0; i < count; i++) ((HiVertex*)src)[i].rasterShift = 0; /* the ordered list rasterises in place */
        memcpy(f->vertices.map+offset,src,(size_t)count*sizeof(HiVertex));
        HiDrawConstants c = {.n = n, .color = vk.hiColor, .targetW = tw, .targetH = th,
                             .wideW = vk.hiWideW * n, .wideH = WIDE_H * n, .rasterScale = n};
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
            if (aaPipeline) {
                HiDrawConstants draw = c;
                draw.rasterScale = coarse ? raster : n;
                draw.targetW = hiViewportSize(tw / n * draw.rasterScale);
                draw.targetH = hiViewportSize(th / n * draw.rasterScale);
                hiOrderedMsaaDraw(f, v, at, run, tw, th, wide, f->set, depthSet, &draw, aaPipeline, samples);
            } else if (sceneDepth && vk.scene.planes) {
                tileHiDepthPass(f, wide, v, at, run, tw, th, &c);
            } else if (!coarse && !depthSet && (wide ? vk.tileHiWideDraw : vk.tileHiDraw)) {
                tileHiPass(f, wide, v, at, run, tw, th, &c);
            } else {
                HiDrawConstants draw = c;
                if (coarse) {
                    draw.rasterScale = raster;
                    draw.targetW = hiViewportSize(tw / n * raster);
                    draw.targetH = hiViewportSize(th / n * raster);
                }
                drawOrdered(f, v, sizeof(*v), at, 0, run, n, draw.rasterScale, tw, th,
                            wide ? 3 : 2, &draw, sizeof(draw), f->set, depthSet, &draw.depthX, NULL);
            }
            first = end;
        }
        f->vertexUsed+=(size_t)count*sizeof(HiVertex);
        f->vertexUsed=(f->vertexUsed+sizeof(GpuVertex)-1)/sizeof(GpuVertex)*sizeof(GpuVertex);
        gtStop(f->cmd,q);return;
    }
    int raster = hiresSceneScaleNow();
    int samples = hiresSceneMsaaNow();
    int anyCoarse = 0;
    if (raster < n) {
        anyCoarse = hiBatchSceneRuns(src, count, coarseMark);
    } else if (!hiresSceneScale() && n >= 4 && (n & 1) == 0 && hiresCoarseLarge() && !interpolationCapturing()) {
        raster = n / 2;
        anyCoarse = hiBatchCoarseRuns(src, count, coarseMark);
    }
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
    for (uint32_t first = 0; first < count;) {
        int runScale = anyCoarse && coarseMark[first / 3] ? raster : n;
        int coarse = runScale < n;
        int msaa = samples && hiSceneTriangle(src + first);
        uint32_t end = first + 3;
        while (end < count && (!anyCoarse || coarseMark[end / 3] == coarseMark[first / 3]) &&
               (!samples || hiSceneTriangle(src + end) == msaa) &&
               (!msaa || src[end].rasterShift == src[first].rasterShift)) end += 3;
        uint32_t run = end - first;
        if (first > 0) rasterBarrier(f->cmd); /* the earlier run's pixels, in order */
        int q = gtStart(f->cmd, wide ? GT_HIWIDE : GT_HIRES);
        VkPipeline aaPipeline = msaa ? hiMsaaPipeline(samples, sceneDepth, coarse, wide) : VK_NULL_HANDLE;
        int disjoint = !aaPipeline && hiBatchDisjoint(src + first, run) && !vk.env.allInterlock;
        VkPipeline pipeline;
        if (coarse) pipeline = wide ? (disjoint ? vk.hiWideCoarseUnorderedPipeline : vk.hiWideCoarsePipeline)
                                    : (disjoint ? vk.hiCoarseUnorderedPipeline : vk.hiCoarsePipeline);
        else pipeline = wide ? (disjoint ? vk.interpolationWidePipeline : vk.hiWidePipeline)
                             : (disjoint ? vk.hiUnorderedPipeline : vk.hiDrawPipeline);
        /* A registered scene (scene.c): the same pass also stores depth. */
        if (sceneDepth) pipeline = vk.scene.draw[wide][coarse][disjoint];
        if (vk.env.hiresStats && q >= 0) {
            /* The pass's 1x pixel area: the sum of its triangles' areas (a
             * fill-rate measure; the scissor is the clip rectangle, not the
             * coverage). */
            __typeof__(f->passStats[0])* ps = &f->passStats[q / 2];
            ps->tris = run / 3; ps->area = ps->semi = ps->textured = ps->surface = ps->fringe = ps->runMax = 0; ps->runs = 0;
            ps->interlock = (uint8_t)!disjoint; ps->coarse = (uint8_t)coarse;
            float runArea = 0; int inRun = 0;
            for (uint32_t i = first; i + 2 < end; i += 3) {
                const HiVertex* a = &src[i];
                float area = hiTriangleArea(a);
                ps->area += area;
                if (a->mode & DRAW_SEMI) ps->semi += area;
                if (a->mode & DRAW_TEXTURED) ps->textured += area;
                if (a->mode & DRAW_SURFACE) ps->surface += area;
                if (a->mode & DRAW_FRINGE) ps->fringe += area;
                if (hiTriangleCoarseEligible(a)) { if (!inRun) { inRun = 1; ps->runs++; runArea = 0; } runArea += area; if (runArea > ps->runMax) ps->runMax = runArea; }
                else inRun = 0;
            }
        }
        /* One viewport for both copies, a power of two: the vertex shader's
         * NDC and the device's viewport transform are then exact, and with
         * the clip-space position (NDC x w) and the division identical the
         * window position is too, to the last bit (perspective textures:
         * w != 1), so the VRAM copy and the wide target rasterise a primitive
         * identically (hires.vert). The scissor keeps the pixels inside the
         * target. */
        int vmax = rw > vk.hiWideW * n ? rw : vk.hiWideW * n, hmax = rh > WIDE_H * n ? rh : WIDE_H * n;
        int vw = hiViewportSize(vmax), vh = hiViewportSize(hmax);
        if (runScale * 2 == n) { /* the existing half-resolution path's exact viewport */
            vw /= 2;
            vh /= 2;
        } else if (coarse) {
            vw = hiViewportSize((vmax / n) * runScale);
            vh = hiViewportSize((hmax / n) * runScale);
        }
        VkRect2D scissor = aaPipeline ?
            hiMsaaScissor(src + first, run, runScale, (rw / n) * runScale, (rh / n) * runScale) :
            hiBatchScissor(src + first, run, runScale, (rw / n) * runScale, (rh / n) * runScale);
        HiDrawConstants c = {.n = n, .color = vk.hiColor, .targetW = vw, .targetH = vh,
                             .wideW = vk.hiWideW * n, .wideH = WIDE_H * n, .rasterScale = runScale};
        if (sceneDepth) {
            VRect r = vk.scene.rect[wide];
            c.depthX = r.x0 * n; c.depthY = r.y0 * n;
            c.depthW = (r.x1 - r.x0 + 1) * n; c.depthH = (r.y1 - r.y0 + 1) * n;
        }
        VkDescriptorSet depthSet = sceneDepth ? f->sceneDepthSet[wide] : VK_NULL_HANDLE;
        if (aaPipeline) {
            hiMsaaDraw(f->cmd, aaPipeline, f->set, depthSet, scissor, &c, samples, first, run);
        } else {
            hiDrawState(f->cmd, pipeline, f->set, depthSet, &c);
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

static void cpuResolveFlush(void) {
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
    if(!cpuResolve || vk.env.immediateResolve) { hiResolveCpuNow(r,data,pitch);return; }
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

void gvkHiLoad(VRect r, const uint16_t* data, int pitch, int how, int slot, const uint16_t* ref, int refPitch) {
    vramFlushCpuWrites(r);
    int n = vk.hiN;
    if (n == 0) {
        return;
    }
    if (n == 1 && how == HI_LOAD_REPLICATE && vk.tileImage) {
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

static int rectsMeet(VRect a, VRect b) {
    return a.x0 <= b.x1 && b.x0 <= a.x1 && a.y0 <= b.y1 && b.y0 <= a.y1;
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

void gvkHiMove(const VPiece* src, int ns, const VPiece* dst, int nd, int w, int h, int setMask, int checkMask) {
    int n = vk.hiN;
    if (n == 0) {
        return;
    }
    if (ns == 1 && nd == 1 && !rectsMeet(src[0].r, dst[0].r)) {
        hiBlit(vk.hiVram, 0, src[0].r.x0 * n, src[0].r.y0 * n, dst[0].r, setMask, checkMask);
        return;
    }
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
    hiWideRows(r.y1+1);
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
        createHostBuffer(&vk.hiReadback, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, 1);
        vk.hiReadbackBytes = bytes;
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
    vkCmdCopyImageToBuffer(cmd, image, VK_IMAGE_LAYOUT_GENERAL, vk.hiReadback.buffer, 1, &c);
    hostReadBarrier(cmd);
    vk.needBarrier = 1;
    FrameCtx* f = frame();
    submitFrame(NULL, NULL);
    waitFrame(f);
    memcpy(dst, vk.hiReadback.map, bytes);
    return 1;
}

int gvkHiRead(int wide, uint32_t* dst, int x, int y, int w, int h) {
    if(!wide)cpuResolveFlush();
    if (!vk.hiN) return 0;
    if (wide && y>=0 && h>0 && y+h<=WIDE_H*vk.hiN) hiWideRows((y+h+vk.hiN-1)/vk.hiN);
    return readImage32(wide?vk.hiWide:vk.hiVram,dst,x,y,w,h,(wide?vk.hiWideW:VRAM_W)*vk.hiN,(wide?vk.hiWideH:VRAM_H)*vk.hiN);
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
    for (int y = 0; y < h; y++)
        memcpy(dst + (size_t)y * pitch, vk.readback.map + (size_t)y * w * 2, (size_t)w * 2);
}

/* Late reads (save states' rewind captures): copies queued behind the work
 * recorded so far, into a buffer of their own, without waiting, and handed
 * to the device at the list's end (gvkLateSubmit), so the next capture finds
 * them done even one vblank on. */
#define LATE_BYTES ((size_t)VRAM_W * VRAM_H * 2 + (size_t)WIDE_W * WIDE_VIEW_Y * 2 + (64u << 10))
static struct {
    HostBuffer bufs[2]; /* by turns: rewind's pack worker may still be comparing the last list's */
    HostBuffer* buf;
    size_t used;
    int queued, frame;
    uint64_t use;
} late;

ptrdiff_t gvkLateRead(int wide, VRect r) {
    if(!wide)vramFlushCpuWrites(r);
    int w = r.x1 - r.x0 + 1, h = r.y1 - r.y0 + 1;
    size_t bytes = (size_t)w * h * 2;
    if (vk.device == VK_NULL_HANDLE || (wide && vk.wide == VK_NULL_HANDLE) || w <= 0 || h <= 0) {
        return -1;
    }
    if (!late.queued) {
        late.used = 0;
        late.buf = &late.bufs[late.buf == &late.bufs[0]];
    }
    if (late.used + bytes > LATE_BYTES) {
        return -1;
    }
    if (late.buf->buffer == VK_NULL_HANDLE) {
        createHostBuffer(late.buf, LATE_BYTES, VK_BUFFER_USAGE_TRANSFER_DST_BIT, 1);
    }
    endBatch();
    VkCommandBuffer cmd = recording();
    barrierIfNeeded(cmd);
    VkBufferImageCopy c = {0};
    c.bufferOffset = late.used;
    c.imageSubresource = colorLayers;
    c.imageOffset.x = r.x0;
    c.imageOffset.y = r.y0;
    c.imageExtent.width = (uint32_t)w;
    c.imageExtent.height = (uint32_t)h;
    c.imageExtent.depth = 1;
    vkCmdCopyImageToBuffer(cmd, wide ? vk.wide : vk.vram, VK_IMAGE_LAYOUT_GENERAL, late.buf->buffer, 1, &c);
    hostReadBarrier(cmd);
    vk.needBarrier = 1;
    late.queued = 1;
    late.frame = vk.cur;
    late.use = frame()->uses;
    ptrdiff_t at = (ptrdiff_t)(late.used / 2);
    late.used += (bytes + 15) & ~(size_t)15;
    return at;
}

/* The copies are a few microseconds of the device's time. Left in the frame
 * being recorded they would go with it at the next present, and the capture
 * after (one vblank on at rewind_interval 1) would wait for that whole
 * frame's drawing: 7.6 ms a vblank in a Gear battle at 9x with the scene
 * effects (xg-28us). Handed over now, alone, they are long done by then. */
void gvkLateSubmit(void) {
    if (!late.queued) return;
    FrameCtx* f = &vk.frames[late.frame];
    if (f->uses != late.use || !f->recording) return; /* already on its way */
    endBatch();
    submitFrame(NULL, NULL);
}

const uint16_t* gvkLateWait(void) {
    if (late.queued) {
        FrameCtx* f = &vk.frames[late.frame];
        if (f->uses == late.use) { /* else used again since: its fence was waited for first */
            if (f->recording) {
                endBatch();
                submitFrame(NULL, NULL); /* not handed over yet (no frame since) */
            }
            waitFrame(f);
        }
        late.queued = 0;
    }
    return late.buf != NULL ? (const uint16_t*)late.buf->map : NULL;
}

int gvkHasInterlock(void) {
    return vk.interlock;
}

/* Another thread's readback (a stall report while the game thread spins in a
 * loop that reaches no safe point): the second queue with its own pool,
 * fence and buffer, so nothing the game thread holds is touched. What the
 * game recorded since its last submission is not in the picture. */
int gvkRescueRead(int wide, uint16_t* dst, int x, int y, int w, int h) {
    if (vk.device == VK_NULL_HANDLE || vk.rescueQueue == VK_NULL_HANDLE || w <= 0 || h <= 0 ||
        (size_t)w * h * 2 > READBACK_BYTES) {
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
        createHostBuffer(&vk.rescueBuffer, READBACK_BYTES, VK_BUFFER_USAGE_TRANSFER_DST_BIT, 1);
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
    memcpy(dst, vk.rescueBuffer.map, (size_t)w * h * 2);
    return 1;
}

/* How long vblank may wait for a swapchain image (XG_VK_ACQUIRE_US, default
 * 1 ms). Not zero: with a zero timeout Wayland drivers never read the
 * compositor's buffer releases, and every image stays busy. */
static uint64_t acquireTimeout(void) {
    const char* e = getenv("XG_VK_ACQUIRE_US");
    return (e != NULL && e[0] != '\0' ? (uint64_t)atoll(e) : 1000) * 1000;
}

/* XG_PRESENT_LOG=1: a line per vblank (libgpu.c) and every stall recovery. */
int presentLogging(void) {
    static int value = -1;
    if (value < 0) {
        value = envFlag("XG_PRESENT_LOG");
    }
    return value;
}

/* The window's pixel size changed (a resize, fullscreen): a new swapchain.
 * Wayland reports no size of its own (currentExtent 0xFFFFFFFF) and never
 * says the swapchain is out of date, so the window is the only witness. */
static void checkWindowSize(void) {
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(vk.window, &w, &h);
    if (w != vk.windowW || h != vk.windowH) {
        vk.windowW = w;
        vk.windowH = h;
        vk.swapchainStale = 1;
    }
}

/* XG_PRESENT_TEST=leak@<vblank>[/<every>]: at that vblank (and every
 * <every> after it) every swapchain image the presentation engine gives back
 * is acquired and never presented, as if the compositor kept them all: the
 * stall guard's test with a real swapchain. */
static void testLeakImages(uint32_t vblank) {
    VkFenceCreateInfo fi = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VkFence fence;
    int n = 0;
    VK_CHECK(vkCreateFence(vk.device, &fi, NULL, &fence));
    for (int i = 0; i < MAX_SWAPCHAIN_IMAGES; i++) {
        uint32_t index;
        VkResult r = vkAcquireNextImageKHR(vk.device, vk.swapchain, 20000000ull, VK_NULL_HANDLE, fence, &index);
        if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) {
            break;
        }
        vkWaitForFences(vk.device, 1, &fence, VK_TRUE, UINT64_MAX);
        vkResetFences(vk.device, 1, &fence);
        n++;
    }
    vkDestroyFence(vk.device, fence, NULL);
    gpuLog("vulkan: XG_PRESENT_TEST: vblank %u: %d swapchain images held back", vblank, n);
}

/* A swapchain image for this vblank, or 0 (none free, minimised, no window). */
static int acquireImage(VkSemaphore acquired, uint32_t* index, uint32_t vblank) {
    /* The swapchain needs host synchronisation: a copy job still on the
     * present worker (copy slots busy, Speedup just turned off) owns it
     * until done. This picture's present then also stays on this thread. */
    presentDrain();
    vk.lastAcquire = PRESENT_NOT_TRIED;
    vk.acquireMs = 0;
    if (vk.surface == VK_NULL_HANDLE && !vk.surfaceLost) {
        return 0;
    }
    checkWindowSize();
    if (vk.swapchain == VK_NULL_HANDLE || vk.swapchainStale) {
        if (vk.swapchain == VK_NULL_HANDLE && SDL_GetTicksNS() < vk.swapchainRetryNs) {
            return 0;
        }
        recreateSwapchain();
        if (vk.swapchain == VK_NULL_HANDLE) {
            return 0;
        }
    }
    if (vk.testLeakAt != 0 && vblank >= vk.testLeakAt) {
        vk.testLeakAt = vk.testLeakEvery != 0 ? vblank + vk.testLeakEvery : 0;
        testLeakImages(vblank);
    }
    uint64_t t0 = SDL_GetTicksNS();
    VkResult r = vkAcquireNextImageKHR(vk.device, vk.swapchain, acquireTimeout(), acquired, VK_NULL_HANDLE, index);
    vk.acquireMs = (double)(SDL_GetTicksNS() - t0) * 1e-6;
    vk.lastAcquire = r;
    switch (r) {
    case VK_SUCCESS:
        return 1;
    case VK_SUBOPTIMAL_KHR:
        vk.swapchainStale = 1; /* the image is ours: show it, then make a better swapchain */
        return 1;
    case VK_TIMEOUT:
    case VK_NOT_READY:
        /* No image free yet: skip this vblank's picture rather than hold up
         * the game (the stall guard steps in if it lasts). */
        vk.framesSkipped++;
        return 0;
    case VK_ERROR_OUT_OF_DATE_KHR:
        vk.swapchainStale = 1;
        return 0;
    case VK_ERROR_SURFACE_LOST_KHR:
        loseSurface("vkAcquireNextImageKHR");
        return 0;
    default:
        presentFailed("vkAcquireNextImageKHR", r);
        vk.swapchainStale = 1;
        return 0;
    }
}

/* The stall guard: a visible window that gets no new picture for stallLimit
 * vblanks in a row (every acquire timing out, a swapchain that cannot be
 * made, a present that keeps failing) gets a new swapchain; every third time
 * in a row a new surface as well. Said once; XG_PRESENT_LOG says each. */
static void watchPresent(int presented, uint32_t vblank) {
    if (presented || vk.stallBase <= 0) {
        vk.noPicture = 0;
        vk.stallLimit = vk.stallBase;
        return;
    }
    if (vk.window == NULL || (vk.surface == VK_NULL_HANDLE && !vk.surfaceLost) ||
        (SDL_GetWindowFlags(vk.window) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN | SDL_WINDOW_OCCLUDED))) {
        vk.noPicture = 0; /* nobody can see it: nothing is wrong */
        return;
    }
    if (++vk.noPicture < vk.stallLimit) {
        return;
    }
    vk.stallRecoveries++;
    int surface = vk.stallRecoveries % 3 == 0 && vk.surface != VK_NULL_HANDLE;
    if (vk.stallRecoveries == 1 || presentLogging()) {
        gpuLog("vulkan: vblank %u: no picture shown for %d vblanks (last acquire %s, last present %s, %ux%u, %u images)%s; "
               "making the swapchain again%s",
               vblank, vk.noPicture, resultName(vk.lastAcquire), resultName(vk.lastPresent),
               vk.swapchainExtent.width, vk.swapchainExtent.height, vk.swapchainImageCount,
               vk.swapchain == VK_NULL_HANDLE ? " (no swapchain)" : "", surface ? " and the surface" : "");
    }
    vk.noPicture = 0;
    if (vk.stallLimit < vk.stallBase * 16) {
        vk.stallLimit *= 2; /* recoveries that do not help: try less often */
    }
    presentDrain();
    vkDeviceWaitIdle(vk.device);
    for (int i = 0; i < FRAMES; i++) {
        vk.frames[i].submitted = 0;
    }
    if (surface) {
        destroySwapchain();
        vkDestroySurfaceKHR(vk.instance, vk.surface, NULL);
        vk.surface = VK_NULL_HANDLE;
        vk.surfaceLost = 1;
        vk.swapchainRetryNs = 0;
    } else {
        vk.swapchainStale = 1;
        vk.swapchainRetryNs = 0;
    }
}

void gvkPresentStats(GvkPresentStats* out) {
    presentCollect();
    memset(out, 0, sizeof(*out));
    out->pending=asyncPresent.queued-asyncPresent.collected;
    out->nativeFrames = hostPresent.nativeFrames;
    out->hostFrames = hostPresent.sequence;
    out->missedHostSlots = hostPresent.missed;
    out->autoFrames = autoTime.frame;
    out->hostTarget = hostPresent.rate;
    out->hostActive = hostPresent.active;
    out->shown = vk.framesShown;
    out->skipped = vk.framesSkipped;
    out->recoveries = vk.stallRecoveries;
    out->lastAcquire = vk.lastAcquire;
    out->lastPresent = vk.lastPresent;
    out->acquireName = resultName(vk.lastAcquire);
    out->presentName = resultName(vk.lastPresent);
    out->image = vk.lastImage;
    out->acquireMs = vk.acquireMs;
    out->noPicture = vk.noPicture;
    out->width = (int)vk.swapchainExtent.width;
    out->height = (int)vk.swapchainExtent.height;
    out->images = (int)vk.swapchainImageCount;
    out->windowW = vk.windowW;
    out->windowH = vk.windowH;
    out->haveSwapchain = vk.swapchain != VK_NULL_HANDLE;
    out->stale = vk.swapchainStale;
    out->surface = vk.surface != VK_NULL_HANDLE ? 1 : vk.surfaceLost ? -1 : 0;
    static const char* const modes[] = {"immediate", "mailbox", "fifo", "fifo-relaxed"};
    out->mode = vk.swapchain == VK_NULL_HANDLE ? "-" : (unsigned)vk.presentMode < 4 ? modes[vk.presentMode] : "other";
}

static void destroyDumpTarget(void) {
    if (vk.dumpImage != VK_NULL_HANDLE) {
        vkDestroyImageView(vk.device, vk.dumpView, NULL);
        vkDestroyImage(vk.device, vk.dumpImage, NULL);
        vkFreeMemory(vk.device, vk.dumpMemory, NULL);
        destroyHostBuffer(&vk.dumpBuffer);
        vk.dumpImage = VK_NULL_HANDLE;
    }
}

static void ensureDumpTarget(int w, int h) {
    VkFormat format = vk.presentFormat != VK_FORMAT_UNDEFINED ? vk.presentFormat : VK_FORMAT_R8G8B8A8_UNORM;
    if (vk.dumpImage != VK_NULL_HANDLE && vk.dumpW == w && vk.dumpH == h && vk.dumpFormat == format) {
        return;
    }
    if (vk.dumpImage != VK_NULL_HANDLE) {
        presentDrain();
        vkDeviceWaitIdle(vk.device);
        for (int i = 0; i < FRAMES; i++) {
            vk.frames[i].submitted = 0;
        }
        destroyDumpTarget();
    }
    if (vk.dumpPipeline != VK_NULL_HANDLE && vk.dumpFormat != format) {
        vkDestroyPipeline(vk.device, vk.dumpPipeline, NULL);
        vk.dumpPipeline = VK_NULL_HANDLE;
    }
    vk.dumpFormat = format;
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
    ii.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VK_CHECK(vkCreateImage(vk.device, &ii, NULL, &vk.dumpImage));
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(vk.device, vk.dumpImage, &req);
    VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = findMemory(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0);
    VK_CHECK(vkAllocateMemory(vk.device, &ai, NULL, &vk.dumpMemory));
    VK_CHECK(vkBindImageMemory(vk.device, vk.dumpImage, vk.dumpMemory, 0));
    VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = vk.dumpImage;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = format;
    vi.subresourceRange = colorRange;
    VK_CHECK(vkCreateImageView(vk.device, &vi, NULL, &vk.dumpView));
    createHostBuffer(&vk.dumpBuffer, (VkDeviceSize)w * h * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, 1);
    if (vk.dumpPipeline == VK_NULL_HANDLE) {
        vk.dumpPipeline =
            createPipeline(presentVertSpv, sizeof(presentVertSpv), presentFragSpv, sizeof(presentFragSpv), 0, format);
    }
    vk.dumpW = w;
    vk.dumpH = h;
}

/* The present pipelines' sets: the frame context's own and its movie set. */
static void bindPresentSets(VkCommandBuffer cmd, FrameCtx* f) {
    VkDescriptorSet sets[2] = {f->set, vk.pictureOverride != VK_NULL_HANDLE ? vk.pictureOverride : f->movieSet};
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vk.pipelineLayout, 0, 2, sets, 0, NULL);
}

/* Fast path for an unfiltered Enhanced picture. The per-axis integer maps
 * use the same pixel centres and wrapping as present.frag. The scissor and
 * the attachment clear take care of the black bars. */
static VkPipeline prepareNearestPresent(FrameCtx* f, VkFormat format, int w, int h,
                                        const PresentConstants* pc, PresentConstants* mapped, VkRect2D* rect) {
    static int enabled = -1;
    if (enabled < 0) enabled = envFlag("XG_EXPERIMENT_PRESENT_NEAREST");
    if (!enabled || !vk.hiN || !pc->enabled || pc->rgb24 || pc->fill || pc->osd[2] || pc->hdrHighlights || pc->tv >= 0 ||
        pc->picture >= 0 || pc->filterMode != PRESENT_FILTER_NEAREST || (pc->src != 2 && pc->src != 3) ||
        (format != VK_FORMAT_R8G8B8A8_UNORM && format != VK_FORMAT_B8G8R8A8_UNORM)) return VK_NULL_HANDLE;

    int axisSize[2] = {w, h};
    int sourceSize[2] = {vk.hiN * (pc->src == 2 ? VRAM_W : vk.hiWideW),
                         vk.hiN * (pc->src == 2 ? VRAM_H : vk.hiWideH)};
    int start[2], count[2];
    for (int i = 0; i < 2; i++) {
        start[i] = pc->dest[i] > pc->clip[i] ? pc->dest[i] : pc->clip[i];
        if (start[i] < 0) start[i] = 0;
        int end = pc->dest[i] + pc->dest[i + 2];
        int clipEnd = pc->clip[i] + pc->clip[i + 2];
        if (end > clipEnd) end = clipEnd;
        if (end > axisSize[i]) end = axisSize[i];
        count[i] = end - start[i];
        if (count[i] <= 0 || sourceSize[i] <= 0 || pc->disp[i] < 0) return VK_NULL_HANDLE;
    }
    size_t bytes = (size_t)(count[0] + count[1]) * sizeof(uint32_t);
    size_t next = (f->spanUsed + bytes + 15) & ~(size_t)15;
    if (next > SPAN_BYTES) return VK_NULL_HANDLE;

    VkPipeline* pipeline = &vk.presentNearest[format == VK_FORMAT_B8G8R8A8_UNORM];
    if (*pipeline == VK_NULL_HANDLE) {
        *pipeline = createPipeline(presentVertSpv, sizeof(presentVertSpv), presentNearestFragSpv,
                                   sizeof(presentNearestFragSpv), 0, format);
        if (*pipeline == VK_NULL_HANDLE) return VK_NULL_HANDLE;
    }
    *mapped = *pc;
    mapped->picture = (int)(f->spanUsed / sizeof(uint32_t));
    mapped->codes = mapped->picture + count[0];
    uint32_t* axis = (uint32_t*)(f->spans.map + f->spanUsed);
    for (int i = 0; i < 2; i++) {
        int64_t numerator = (2LL * (start[i] - pc->dest[i]) + 1) * pc->disp[i + 2];
        int64_t denominator = 2LL * pc->dest[i + 2];
        for (int j = 0; j < count[i]; j++) {
            int64_t at = pc->disp[i] + numerator / denominator;
            *axis++ = (uint32_t)(at % sourceSize[i]);
            numerator += 2LL * pc->disp[i + 2];
        }
        mapped->dest[i] = start[i];
    }
    f->spanUsed = next;
    *rect = (VkRect2D){{start[0], start[1]}, {(uint32_t)count[0], (uint32_t)count[1]}};
    return *pipeline;
}

/* The present pass into a w x h target, the settings menu over it. With a
 * shader preset (chain) its last pass draws the picture instead, and the
 * present pass only the note, over black, inside the note's rectangle. */
static void recordPresentPass(VkCommandBuffer cmd, VkImageView view, VkPipeline pipeline, VkFormat format, int w,
                              int h, const PresentConstants* pc, int chain) {
    PresentConstants mapped;
    VkRect2D pictureRect;
    VkPipeline nearest = chain ? VK_NULL_HANDLE : prepareNearestPresent(frame(), format, w, h, pc, &mapped, &pictureRect);
    VkRenderingAttachmentInfo att = {.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    att.imageView = view;
    att.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    if (nearest) att.clearValue.color.float32[3] = 1.0f;
    VkRenderingInfo ri = {.sType = VK_STRUCTURE_TYPE_RENDERING_INFO};
    ri.renderArea.extent.width = (uint32_t)w;
    ri.renderArea.extent.height = (uint32_t)h;
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &att;
    vkCmdBeginRendering(cmd, &ri);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, nearest ? nearest : pipeline);
    bindPresentSets(cmd, frame());
    VkViewport viewport = {0.0f, 0.0f, (float)w, (float)h, 0.0f, 1.0f};
    VkRect2D scissor = {{0, 0}, {(uint32_t)w, (uint32_t)h}};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
    if (chain) {
        shaderChainFinal(cmd, format, pc->dest, pc->clip);
        if (pc->osd[2] > 0) {
            PresentConstants note = *pc;
            note.enabled = 0;
            VkRect2D box = {{pc->osd[0], pc->osd[1]}, {(uint32_t)pc->osd[2], (uint32_t)pc->osd[3]}};
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
            bindPresentSets(cmd, frame());
            vkCmdSetViewport(cmd, 0, 1, &viewport);
            vkCmdSetScissor(cmd, 0, 1, &box);
            vkCmdPushConstants(cmd, vk.pipelineLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(note), &note);
            vkCmdDraw(cmd, 3, 1, 0, 0);
            vkCmdSetScissor(cmd, 0, 1, &scissor);
        }
    } else if (nearest) {
        vkCmdSetScissor(cmd, 0, 1, &pictureRect);
        vkCmdPushConstants(cmd, vk.pipelineLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(mapped), &mapped);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        vkCmdSetScissor(cmd, 0, 1, &scissor);
    } else {
        vkCmdPushConstants(cmd, vk.pipelineLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(*pc), pc);
        vkCmdDraw(cmd, 3, 1, 0, 0);
    }
    if (uiRecord != NULL) {
        uiRecord(cmd, w, h, (int)format, pc->rgb24 && pc->enabled ? pc->dest : NULL);
    }
    if (extrasRecord != NULL) {
        extrasRecord(cmd, w, h, (int)format);
    }
    vkCmdEndRendering(cmd);
}

/* ---- pre-rotation (xg-mrj.3.9) -------------------------------------------------------------
 * A phone shows its landscape picture on a display whose own orientation is
 * portrait, and its surface says so (currentTransform ROTATE_90 or
 * ROTATE_270). The swapchain then takes images in the display's orientation,
 * marked as already turned (preTransform = currentTransform), and the present
 * pass draws as everywhere else, into an image of the window's size (the
 * player's view), which one more draw turns into the swapchain image
 * (shaders/rotate.frag): the compositor shows it as it is, without turning it
 * itself (what Android calls pre-rotation). XG_VK_ROTATE=90|180|270 turns the
 * picture so wherever the surface allows the turned size (a test: the window
 * shows it turned; XG_DUMP_PRESENT's dumps are turned as well, headless too). */

static int quarterOf(VkSurfaceTransformFlagBitsKHR t) {
    switch (t) {
    case VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR: return 1;
    case VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR: return 2;
    case VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR: return 3;
    default: return 0;
    }
}

static void destroyRotationTarget(void) {
    if (vk.rotImage != VK_NULL_HANDLE) {
        vkDestroyImageView(vk.device, vk.rotView, NULL);
        vkDestroyImage(vk.device, vk.rotImage, NULL);
        vkFreeMemory(vk.device, vk.rotMemory, NULL);
        vk.rotImage = VK_NULL_HANDLE;
        vk.rotView = VK_NULL_HANDLE;
        vk.rotMemory = VK_NULL_HANDLE;
    }
    vk.rotW = vk.rotH = 0;
}

static void destroyRotation(void) {
    destroyRotationTarget();
    if (vk.rotPipeline != VK_NULL_HANDLE) vkDestroyPipeline(vk.device, vk.rotPipeline, NULL);
    if (vk.hdrPipeline != VK_NULL_HANDLE) vkDestroyPipeline(vk.device, vk.hdrPipeline, NULL);
    if (vk.rotLayout != VK_NULL_HANDLE) vkDestroyPipelineLayout(vk.device, vk.rotLayout, NULL);
    if (vk.rotSetLayout != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(vk.device, vk.rotSetLayout, NULL);
    if (vk.rotPool != VK_NULL_HANDLE) vkDestroyDescriptorPool(vk.device, vk.rotPool, NULL);
    if (vk.rotSampler != VK_NULL_HANDLE) vkDestroySampler(vk.device, vk.rotSampler, NULL);
    vk.rotPipeline = VK_NULL_HANDLE;
    vk.hdrPipeline = VK_NULL_HANDLE;
    vk.rotLayout = VK_NULL_HANDLE;
    vk.rotSetLayout = VK_NULL_HANDLE;
    vk.rotPool = VK_NULL_HANDLE;
    vk.rotSampler = VK_NULL_HANDLE;
}

typedef struct {
    int32_t quarter;
    float whiteLevel;
    float highlightRange;
} OutputConstants;

/* The w x h image the present pass draws into (the player's view), and the draw that turns it. */
static void ensureRotation(int w, int h, VkFormat format) {
    if (vk.rotSetLayout == VK_NULL_HANDLE) {
        VkSamplerCreateInfo si = {.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        si.magFilter = VK_FILTER_NEAREST;
        si.minFilter = VK_FILTER_NEAREST;
        si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        VK_CHECK(vkCreateSampler(vk.device, &si, NULL, &vk.rotSampler));
        VkDescriptorSetLayoutBinding b = {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT,
                                          &vk.rotSampler};
        VkDescriptorSetLayoutCreateInfo li = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        li.bindingCount = 1;
        li.pBindings = &b;
        VK_CHECK(vkCreateDescriptorSetLayout(vk.device, &li, NULL, &vk.rotSetLayout));
        VkPushConstantRange pr = {VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(OutputConstants)};
        VkPipelineLayoutCreateInfo pli = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pli.setLayoutCount = 1;
        pli.pSetLayouts = &vk.rotSetLayout;
        pli.pushConstantRangeCount = 1;
        pli.pPushConstantRanges = &pr;
        VK_CHECK(vkCreatePipelineLayout(vk.device, &pli, NULL, &vk.rotLayout));
        VkDescriptorPoolSize ps = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1};
        VkDescriptorPoolCreateInfo dpi = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        dpi.maxSets = 1;
        dpi.poolSizeCount = 1;
        dpi.pPoolSizes = &ps;
        VK_CHECK(vkCreateDescriptorPool(vk.device, &dpi, NULL, &vk.rotPool));
        VkDescriptorSetAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = vk.rotPool;
        ai.descriptorSetCount = 1;
        ai.pSetLayouts = &vk.rotSetLayout;
        VK_CHECK(vkAllocateDescriptorSets(vk.device, &ai, &vk.rotSet));
    }
    if (vk.rotPipeline == VK_NULL_HANDLE || vk.rotPipelineFormat != format) {
        if (vk.rotPipeline != VK_NULL_HANDLE) vkDestroyPipeline(vk.device, vk.rotPipeline, NULL);
        /* createPipeline builds with vk.pipelineLayout: this draw's own for the call. */
        VkPipelineLayout keep = vk.pipelineLayout;
        vk.pipelineLayout = vk.rotLayout;
        vk.rotPipeline = createPipeline(presentVertSpv, sizeof(presentVertSpv), rotateFragSpv, sizeof(rotateFragSpv), 0,
                                        format);
        vk.pipelineLayout = keep;
        vk.rotPipelineFormat = format;
    }
    if (vk.rotImage != VK_NULL_HANDLE && vk.rotW == w && vk.rotH == h && vk.rotFormat == format) return;
    if (vk.rotImage != VK_NULL_HANDLE) {
        presentDrain();
        vkDeviceWaitIdle(vk.device);
        for (int i = 0; i < FRAMES; i++) {
            vk.frames[i].submitted = 0;
        }
        destroyRotationTarget();
    }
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
    ii.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VK_CHECK(vkCreateImage(vk.device, &ii, NULL, &vk.rotImage));
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(vk.device, vk.rotImage, &req);
    VkMemoryAllocateInfo mai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = findMemory(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0);
    VK_CHECK(vkAllocateMemory(vk.device, &mai, NULL, &vk.rotMemory));
    VK_CHECK(vkBindImageMemory(vk.device, vk.rotImage, vk.rotMemory, 0));
    VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = vk.rotImage;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = format;
    vi.subresourceRange = colorRange;
    VK_CHECK(vkCreateImageView(vk.device, &vi, NULL, &vk.rotView));
    VkDescriptorImageInfo di = {vk.rotSampler, vk.rotView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet wr = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    wr.dstSet = vk.rotSet;
    wr.descriptorCount = 1;
    wr.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    wr.pImageInfo = &di;
    vkUpdateDescriptorSets(vk.device, 1, &wr, 0, NULL);
    vk.rotW = w;
    vk.rotH = h;
    vk.rotFormat = format;
    if (vk.rotate) gpuLog("vulkan: pre-rotation: %dx%d turned %d degrees", w, h, vk.rotate * 90);
}

static void ensureHdrPipeline(void) {
    if (vk.hdrPipeline != VK_NULL_HANDLE) return;
    VkPipelineLayout keep = vk.pipelineLayout;
    vk.pipelineLayout = vk.rotLayout;
    vk.hdrPipeline = createPipeline(presentVertSpv, sizeof(presentVertSpv), rotateFragSpv, sizeof(rotateFragSpv), 0,
                                    VK_FORMAT_R16G16B16A16_SFLOAT);
    vk.pipelineLayout = keep;
}

/* The rotation image, ready for the present pass (its last picture already read). */
static void rotationTargetBarrier(VkCommandBuffer cmd) {
    imageBarrier(cmd, vk.rotImage, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                 VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                 VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
}

/* Final presentation, after overlays and shaders have been composed in SDR. */
static void recordOutput(VkCommandBuffer cmd, VkImageView target, int tw, int th, int hdr, int highlights) {
    imageBarrier(cmd, vk.rotImage, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                 VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                 VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    VkRenderingAttachmentInfo att = {.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    att.imageView = target;
    att.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    att.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; /* every pixel is written */
    att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo ri = {.sType = VK_STRUCTURE_TYPE_RENDERING_INFO};
    ri.renderArea.extent.width = (uint32_t)tw;
    ri.renderArea.extent.height = (uint32_t)th;
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &att;
    vkCmdBeginRendering(cmd, &ri);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, hdr ? vk.hdrPipeline : vk.rotPipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vk.rotLayout, 0, 1, &vk.rotSet, 0, NULL);
    VkViewport viewport = {0.0f, 0.0f, (float)tw, (float)th, 0.0f, 1.0f};
    VkRect2D scissor = {{0, 0}, {(uint32_t)tw, (uint32_t)th}};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
    OutputConstants output = {vk.rotate, hdr ? hdrGameWhite() : 0.0f, 0.0f};
    if (highlights) {
        float ratio = vk.hdrWhiteLevel * vk.hdrHeadroom / output.whiteLevel;
        output.highlightRange = (fminf(ratio, 4.0f) - 1.0f) * (gpuHdrHighlightStrength() / 100.0f);
    }
    vkCmdPushConstants(cmd, vk.rotLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(output), &output);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdEndRendering(cmd);
}

/* XG_DUMP_PRESENT: the same pass into the dump image, copied out for the host; w x h the
 * player's view (the dump image is that turned, with pre-rotation). */
static void recordDumpPass(VkCommandBuffer cmd, const PresentConstants* pc, int chain, int w, int h, int rotated) {
    imageBarrier(cmd, vk.dumpImage, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                 VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                 VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    int q = gtStart(cmd, GT_PRESENT); /* timed too: headless runs have only this one */
    if (rotated) {
        ensureRotation(w, h, vk.dumpFormat);
        rotationTargetBarrier(cmd);
        recordPresentPass(cmd, vk.rotView, vk.dumpPipeline, vk.dumpFormat, w, h, pc, chain);
        recordOutput(cmd, vk.dumpView, vk.dumpW, vk.dumpH, 0, 0);
    } else {
        recordPresentPass(cmd, vk.dumpView, vk.dumpPipeline, vk.dumpFormat, vk.dumpW, vk.dumpH, pc, chain);
    }
    gtStop(cmd, q);
    imageBarrier(cmd, vk.dumpImage, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                 VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                 VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
    VkBufferImageCopy c = {0};
    c.imageSubresource = colorLayers;
    c.imageExtent.width = (uint32_t)vk.dumpW;
    c.imageExtent.height = (uint32_t)vk.dumpH;
    c.imageExtent.depth = 1;
    vkCmdCopyImageToBuffer(cmd, vk.dumpImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, vk.dumpBuffer.buffer, 1, &c);
    hostReadBarrier(cmd);
}

/* The dump image as RGBA (a BGRA swapchain's format swapped back). */
static const uint8_t* dumpPixels(void) {
    uint8_t* p = vk.dumpBuffer.map;
    if (vk.dumpFormat == VK_FORMAT_B8G8R8A8_UNORM) {
        for (size_t i = 0; i < (size_t)vk.dumpW * vk.dumpH; i++) {
            uint8_t b = p[i * 4];
            p[i * 4] = p[i * 4 + 2];
            p[i * 4 + 2] = b;
        }
    }
    return p;
}

/* A finished ImGui frame, including its backdrop, in the game's 15-bit
 * texture format. The small target deliberately stays in player orientation. */
int gvkCaptureMenu15(const GpuDisplay* d, uint16_t* pixels, int w, int h) {
    int menu = (uiIsOpen != NULL && uiIsOpen()) || (extrasIsOpen != NULL && extrasIsOpen());
    if (vk.device == VK_NULL_HANDLE || !menu) return 0;
    cpuResolveFlush();
    endBatch();
    ensureDumpTarget(w, h);
    if (vk.dumpBuffer.map == NULL) return 0;
    VkCommandBuffer cmd = recording();
    FrameCtx* f = frame();
    PresentConstants pc;
    presentConstants(d, w, h, &pc, NULL, 0);
    if (vk.hiN && !pc.rgb24 && (pc.src == 0 || pc.disp[0] + pc.disp[2] <= vk.hiWideW)) {
        pc.src += 2;
        for (int i = 0; i < 4; i++) pc.disp[i] *= vk.hiN;
    }
    pc.osd[2] = 0;
    pc.filterMode = PRESENT_FILTER_NEAREST;
    barrierIfNeeded(cmd);
    recordDumpPass(cmd, &pc, 0, w, h, 0);
    submitFrame(NULL, NULL);
    waitFrame(f);
    const uint8_t* rgba = dumpPixels();
    for (int i = 0; i < w * h; i++, rgba += 4) {
        pixels[i] = 0x8000 | (rgba[0] >> 3) | ((rgba[1] >> 3) << 5) | ((rgba[2] >> 3) << 10);
    }
    return 1;
}


/* The picture prepass, for the filters other than nearest
 * (shaders/filters.glsl): a pass of its own before the present pass,
 * present.frag built with PICTURE_PREPASS and drawn over the picture's size
 * into a stand-in target, writes into the frame's span buffer
 *   - xbr's codes for each picture pixel's corners, when that filter scales
 *     up: found once per picture pixel instead of once per window pixel;
 *   - on an integrated GPU, each picture pixel once as 8:8:8: the filters
 *     read it many times, and read it faster there (the span buffer is host
 *     memory, the device's own only on an integrated GPU).
 * The present pass reads them there. Without room for them, or for a picture
 * larger than the stand-in, it finds and reads everything itself. */
#define PICTURE_TARGET_W WIDE_FRAME_W
#define PICTURE_TARGET_H VRAM_H

static struct {
    VkImage image;
    VkDeviceMemory memory;
    VkImageView view;
    VkPipeline pipeline;
    int integrated; /* 1: the device is an integrated GPU, -1 not, 0 not asked yet */
} prepass;

static void recordPicturePrepass(VkCommandBuffer cmd, FrameCtx* f, PresentConstants* pc) {
    pc->picture = pc->codes = -1;
    if (pc->filterMode == PRESENT_FILTER_NEAREST || !pc->enabled || pc->disp[2] > PICTURE_TARGET_W ||
        pc->disp[3] > PICTURE_TARGET_H) {
        return;
    }
    if (prepass.integrated == 0) {
        VkPhysicalDeviceProperties props;
        vkGetPhysicalDeviceProperties(vk.physical, &props);
        prepass.integrated = props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 1 : -1;
    }
    int codes = pc->filterMode == PRESENT_FILTER_XBR && pc->dest[2] > pc->disp[2] && pc->dest[3] > pc->disp[3];
    int pixels = prepass.integrated > 0;
    size_t plane = ((size_t)pc->disp[2] * (size_t)pc->disp[3] * 4 + 15) & ~(size_t)15;
    if ((!codes && !pixels) || f->spanUsed + plane * (size_t)(codes + pixels) > SPAN_BYTES) {
        return;
    }
    if (prepass.pipeline == VK_NULL_HANDLE) {
        createImage16(&prepass.image, &prepass.memory, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, PICTURE_TARGET_W,
                      PICTURE_TARGET_H);
        VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = prepass.image;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = VK_FORMAT_R16_UINT;
        vi.subresourceRange = colorRange;
        VK_CHECK(vkCreateImageView(vk.device, &vi, NULL, &prepass.view));
        prepass.pipeline = createPipeline(presentVertSpv, sizeof(presentVertSpv), presentPictureFragSpv,
                                          sizeof(presentPictureFragSpv), 0, VK_FORMAT_R16_UINT);
    }
    if (pixels) {
        pc->picture = (int32_t)(f->spanUsed / 4);
        f->spanUsed += plane;
    }
    if (codes) {
        pc->codes = (int32_t)(f->spanUsed / 4);
        f->spanUsed += plane;
    }
    int q = gtStart(cmd, GT_PREPASS);
    imageBarrier(cmd, prepass.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                 VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, 0, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                 VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    VkRenderingAttachmentInfo att = {.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    att.imageView = prepass.view;
    att.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    att.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    att.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    VkRenderingInfo ri = {.sType = VK_STRUCTURE_TYPE_RENDERING_INFO};
    ri.renderArea.extent.width = (uint32_t)pc->disp[2];
    ri.renderArea.extent.height = (uint32_t)pc->disp[3];
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &att;
    vkCmdBeginRendering(cmd, &ri);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, prepass.pipeline);
    bindPresentSets(cmd, f);
    VkViewport viewport = {0.0f, 0.0f, (float)pc->disp[2], (float)pc->disp[3], 0.0f, 1.0f};
    VkRect2D scissor = {{0, 0}, {(uint32_t)pc->disp[2], (uint32_t)pc->disp[3]}};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
    vkCmdPushConstants(cmd, vk.pipelineLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(*pc), pc);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdEndRendering(cmd);
    fullBarrier(cmd); /* its words, for the present pass */
    gtStop(cmd, q);
}

static void destroyPicturePrepass(void) {
    if (prepass.pipeline != VK_NULL_HANDLE) {
        vkDestroyPipeline(vk.device, prepass.pipeline, NULL);
        vkDestroyImageView(vk.device, prepass.view, NULL);
        vkDestroyImage(vk.device, prepass.image, NULL);
        vkFreeMemory(vk.device, prepass.memory, NULL);
    }
    memset(&prepass, 0, sizeof(prepass));
}

/* The shader chain's input: the picture as present.frag shows it, 1:1 at its
 * own size (the hi-res copy's, the wide picture's), no filter, no note. A
 * preset set to the PS1's resolution (present_shader_native, xg-6hu2) takes
 * the same picture averaged down to nativeW x nativeH, the size it has at 1x:
 * what an emulator core hands its presets, which CRT presets count their
 * scanlines and detect interlacing by. Movies are not reduced. */
static int recordChainPicture(VkCommandBuffer cmd, const PresentConstants* pc, int nativeW, int nativeH) {
    int pw = pc->disp[2], ph = pc->disp[3];
    int reduce = shaderChainWantsNative() && !pc->rgb24 && pc->src != 4 && nativeW > 0 && nativeH > 0 &&
                 (pw > nativeW || ph > nativeH);
    if (reduce) {
        pw = nativeW;
        ph = nativeH;
    }
    VkImageView view = shaderChainBegin(cmd, pw, ph, pc->dest[2], pc->dest[3]);
    if (view == VK_NULL_HANDLE) {
        return 0;
    }
    if (vk.chainPicturePipeline == VK_NULL_HANDLE) {
        vk.chainPicturePipeline = createPipeline(presentVertSpv, sizeof(presentVertSpv), presentFragSpv,
                                                 sizeof(presentFragSpv), 0, VK_FORMAT_R8G8B8A8_UNORM);
    }
    PresentConstants q = *pc;
    q.dest[0] = q.dest[1] = q.clip[0] = q.clip[1] = 0;
    q.dest[2] = q.clip[2] = pw;
    q.dest[3] = q.clip[3] = ph;
    q.osd[2] = 0;
    q.filterMode = reduce ? PRESENT_FILTER_SHARP : PRESENT_FILTER_NEAREST; /* sharp: each pixel the average of what it covers */
    q.fill = 0;
    q.picture = q.codes = -1;
    int timing = gtStart(cmd, GT_PRESENT); /* XG_GPU_TIMING: the chain's passes count as the present's */
    VkRenderingAttachmentInfo att = {.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    att.imageView = view;
    att.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
    att.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo ri = {.sType = VK_STRUCTURE_TYPE_RENDERING_INFO};
    ri.renderArea.extent.width = (uint32_t)pw;
    ri.renderArea.extent.height = (uint32_t)ph;
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &att;
    vkCmdBeginRendering(cmd, &ri);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vk.chainPicturePipeline);
    bindPresentSets(cmd, frame());
    VkViewport viewport = {0.0f, 0.0f, (float)pw, (float)ph, 0.0f, 1.0f};
    VkRect2D scissor = {{0, 0}, {(uint32_t)pw, (uint32_t)ph}};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
    vkCmdPushConstants(cmd, vk.pipelineLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(q), &q);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdEndRendering(cmd);
    shaderChainRun(cmd, vk.cur);
    gtStop(cmd, timing);
    return 1;
}

/* A movie pack's picture (moviepack.c) for a 24-bit display: uploaded into
 * this context's image when it is another one, and the present constants
 * switched to it (src 4: disp is then in the picture's pixels, scaled as the
 * movie frame is, its origin where the frame sits in the display area; the
 * rest of the area shows black). Nearest becomes linear: the picture is not
 * the game's pixels. 1 when it shows. */
static int moviePicture(VkCommandBuffer cmd, FrameCtx* f, const GpuDisplay* d, PresentConstants* pc) {
    MoviePicture m;
    if (!pc->rgb24 || pc->src != 0 || !pc->enabled || !moviePackPicture(d->x, d->y, d->w, d->h, &m)) {
        return 0;
    }
    if (f->movieW != m.w || f->movieH != m.h) {
        /* this context's earlier work is done (its fence): the image is free */
        destroyImage(&f->movieImage, &f->movieMemory, &f->movieView);
        f->movieW = f->movieH = 0;
        f->movieId = 0;
        int made = createImage32(&f->movieImage, &f->movieMemory, &f->movieView, m.w, m.h);
        writeMovieSet(f);
        if (!made) {
            return 0;
        }
        toGeneral(cmd, f->movieImage);
        f->movieW = m.w;
        f->movieH = m.h;
    }
    if (f->movieId != m.id) {
        size_t bytes = (size_t)m.w * m.h * 4;
        if (f->movieStagingBytes < bytes) {
            destroyHostBuffer(&f->movieStaging);
            createHostBuffer(&f->movieStaging, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, 0);
            f->movieStagingBytes = bytes;
        }
        f->movieId = 0;
        if (!moviePackCopy(m.id, f->movieStaging.map, (size_t)m.w * 4)) {
            return 0;
        }
        VkBufferImageCopy c = {0};
        c.imageSubresource = (VkImageSubresourceLayers){VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        c.imageExtent = (VkExtent3D){(uint32_t)m.w, (uint32_t)m.h, 1};
        vkCmdCopyBufferToImage(cmd, f->movieStaging.buffer, f->movieImage, VK_IMAGE_LAYOUT_GENERAL, 1, &c);
        imageBarrier(cmd, f->movieImage, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                     VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                     VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT);
        f->movieId = m.id;
    }
    int pw = (int)((int64_t)pc->disp[2] * m.w / m.rect[2]), ph = (int)((int64_t)pc->disp[3] * m.h / m.rect[3]);
    pc->disp[0] = (int)((int64_t)m.rect[0] * m.w / m.rect[2]);
    pc->disp[1] = (int)((int64_t)m.rect[1] * m.h / m.rect[3]);
    pc->disp[2] = pw > 0 ? pw : 1;
    pc->disp[3] = ph > 0 ? ph : 1;
    pc->src = 4;
    if (pc->filterMode == PRESENT_FILTER_NEAREST) {
        pc->filterMode = PRESENT_FILTER_LINEAR;
    }
    return 1;
}

/* A vblank's picture, or (menu) a settings menu frame: the same picture
 * again with the menu over it, dumped only as the named shot. */
/* kind: 0 ordinary native/menu, 1 host deadline, 2 native dump only. */
static void presentPicture(const GpuDisplay* d, uint32_t vblank, int menu, const char* shot, double stamp, int kind, int smooth) {
    presentCollect();
    const WideView* wideView=wideCurrentView();
    if (wideView && wideView->wide) hiWideRows(wideView->y+wideView->h);
    if(asyncPresent.lost) { presentDrain();asyncPresent.lost=0;loseSurface("vkQueuePresentKHR"); }
    endBatch();
    int dump = menu ? shot != NULL : dumpPresentWanted(vblank) && (kind != 1 || hostPresent.dump);
    if (vk.surface == VK_NULL_HANDLE && !vk.surfaceLost && !dump) {
        submitFrame(NULL, NULL);
        return;
    }
    if (vk.hdrPropertiesDirty && vk.surface != VK_NULL_HANDLE) checkHdrOutput();
    if(vk.swapchain && bufferedPresentation()!=vk.bufferedMode)vk.swapchainStale=1;
    if(vk.copyQueue && hostPresent.realtime && speedupEnabled()) {
        checkWindowSize();
        if(vk.swapchainStale || (vk.swapchain==VK_NULL_HANDLE && SDL_GetTicksNS()>=vk.swapchainRetryNs))recreateSwapchain();
    }
    if(vk.testLeakAt != 0 && vblank >= vk.testLeakAt && presentCopyWanted()) {
        /* XG_PRESENT_TEST on the copy path: the worker's acquires time out. */
        presentDrain();
        vk.testLeakAt = vk.testLeakEvery != 0 ? vblank + vk.testLeakEvery : 0;
        testLeakImages(vblank);
    }
    PresentCopy* copy=presentCopySlot();
    if(presentCopyWanted() && !copy && !dump) {
        submitFrame(NULL,NULL);if(!kind)watchPresent(0,vblank);return;
    }
    if(copy) {
        int ready=presentCopyImage(copy,(int)vk.swapchainExtent.width,(int)vk.swapchainExtent.height);
        if(ready<0) { submitFrame(NULL,NULL);if(!kind)watchPresent(0,vblank);return; }
        if(!ready)copy=NULL;
    }
    int early=0;uint32_t earlyImage=0;
    if(kind==1 && !copy && !dump && vk.surface && !shaderChainUse(d->rgb24)) {
        /* Do not replay a high-resolution picture that has nowhere to go.
         * An empty recording context has room for every accepted snapshot;
         * replay's capacity guard preserves this acquire semaphore. */
        if(frame()->recording)submitFrame(NULL,NULL);
        FrameCtx* target=frame();recording();
        if(!acquireImage(copy?copy->acquired:target->acquired,&earlyImage,vblank)) { submitFrame(NULL,NULL);return; }
        early=1;vk.presentAcquired=1;
    }
    /* Prepare before acquiring: snapshot replay may roll command buffers
     * to make room, and must never move an acquired semaphore to another
     * frame context. Source selection is independent of the window size. */
    vk.pictureOverride = VK_NULL_HANDLE;
    PresentConstants interpolatedPc;
    presentConstants(d, 960, 720, &interpolatedPc, NULL, 0);
    int interpolated = !menu && (smooth || dump) && interpolationRender(d, stamp, &interpolatedPc, kind != 0);
    vk.presentAcquired=0;
    if (menu) interpolationReport("native", "menu", (double)vblank, -1);
    /* The compositor already holds this exact built-in picture. No image
     * write, layout/note change, interpolation or overlay needs a new one.
     * Animated shader presets and menus retain every presentation call. */
    int cacheable = !menu && !kind && !interpolated && !d->rgb24 && !shaderChainUse(d->rgb24) &&
        !(uiIsOpen && uiIsOpen()) && !(extrasIsOpen && extrasIsOpen());
    PresentConstants heldPc; uint32_t heldBits[OSD_WORDS]; int heldWords=0, heldW=0, heldH=0;
    if (cacheable && vk.window) {
        SDL_GetWindowSizeInPixels(vk.window,&heldW,&heldH);
        heldWords=presentConstants(d,heldW,heldH,&heldPc,heldBits,OSD_WORDS);
        /* The window is the player's view; a pre-rotated swapchain's images
         * are that turned (rotate odd), so its extent is compared turned
         * back. Compared as it was, an Android phone in landscape never kept
         * a picture and presented every vblank (xg-mrj.3.10). */
        int viewW = (int)(vk.rotate & 1 ? vk.swapchainExtent.height : vk.swapchainExtent.width);
        int viewH = (int)(vk.rotate & 1 ? vk.swapchainExtent.width : vk.swapchainExtent.height);
        int same = vk.held.valid && vk.held.revision==hostPresent.revision && vk.held.w==heldW && vk.held.h==heldH &&
            vk.held.swapchain==vk.swapchain && !vk.surfaceLost && !vk.swapchainStale &&
            (vk.lastPresent==VK_SUCCESS || (asyncPresent.thread && asyncPresent.queued>asyncPresent.collected)) &&
            vk.held.scale==vk.hiN && vk.held.color==vk.hiColor &&
            heldW==viewW && heldH==viewH &&
            vk.held.words==heldWords && !memcmp(&vk.held.pc,&heldPc,sizeof(heldPc)) &&
            (!heldWords || !memcmp(vk.held.bits,heldBits,(size_t)heldWords*4));
        if (same && !dump) {
            submitFrame(NULL,NULL); watchPresent(1,vblank); return;
        }
    }
    vk.held.valid=0;
    VkCommandBuffer cmd = recording();
    FrameCtx* f = frame();
    uint32_t index = early?earlyImage:0;
    int shown = kind==2?0:copy?1:early?1:acquireImage(f->acquired,&index,vblank);
    int w, h;
    if (shown) {
        w = (int)vk.swapchainExtent.width;
        h = (int)vk.swapchainExtent.height;
        if (vk.rotate & 1) { /* the player's view: the swapchain's turned back */
            int t = w;
            w = h;
            h = t;
        }
    } else if (dump) {
        /* No image to show: the dump still gets the window's picture. */
        w = 960, h = 720;
        if (vk.window != NULL) {
            SDL_GetWindowSizeInPixels(vk.window, &w, &h);
        }
        if (w <= 0 || h <= 0) {
            dump = 0;
        }
    }
    if (!shown && !dump) {
        submitFrame(NULL, NULL);
        if (!kind) watchPresent(0, vblank);
        return;
    }

    /* The note's bitmap rides in this frame's span buffer, after the spans. */
    PresentConstants pc;
    uint32_t bits[OSD_WORDS];
    int words = presentConstants(d, w, h, &pc, bits, OSD_WORDS);
    int nativeW = pc.disp[2], nativeH = pc.disp[3]; /* the picture's size at 1x (recordChainPicture) */
    if (interpolated) {
        memcpy(pc.disp, interpolatedPc.disp, sizeof(pc.disp));
        pc.src = interpolatedPc.src; pc.rgb24 = 0;
        /* Keep the selected presentation filter at exact endpoints and
         * between them. Nearest must not average authored text/HUD edges. */
    }
    if (!interpolated && vk.hiN != 0 && pc.rgb24 == 0 && (pc.src == 0 || pc.disp[0] + pc.disp[2] <= vk.hiWideW)) {
        /* The hi-res copy shows instead (hires.c; movies stay 1x). */
        pc.src += 2;
        for (int i = 0; i < 4; i++) {
            pc.disp[i] *= vk.hiN;
        }
        /* Honor Nearest when reducing this copy too. Sharp is available
         * explicitly when coverage averaging is desired. */
    }
    if (!interpolated) moviePicture(cmd, f, d, &pc);
    if (words > 0 && f->spanUsed + (size_t)words * 4 <= SPAN_BYTES) {
        memcpy(f->spans.map + f->spanUsed, bits, (size_t)words * 4);
        pc.osdBase = (int32_t)(f->spanUsed / 4);
        f->spanUsed += ((size_t)words * 4 + 15) & ~(size_t)15;
    } else {
        pc.osd[2] = 0;
    }
    /* TV colour's matrices (tvcolor.h) ride there too: present.frag applies
     * them where it draws the picture, a shader preset's input included. */
    float tvBlock[TV_COLOR_WORDS];
    if (presentTvColor(tvBlock) && f->spanUsed + sizeof(tvBlock) <= SPAN_BYTES) {
        memcpy(f->spans.map + f->spanUsed, tvBlock, sizeof(tvBlock));
        pc.tv = (int32_t)(f->spanUsed / 4);
        f->spanUsed += (sizeof(tvBlock) + 15) & ~(size_t)15;
    }

    barrierIfNeeded(cmd);
    int chain = shaderChainUse(pc.rgb24) && recordChainPicture(cmd, &pc, nativeW, nativeH);
    if (!chain) {
        recordPicturePrepass(cmd, f, &pc);
    }
    if (dump) {
        ensureDumpTarget(vk.rotate & 1 ? h : w, vk.rotate & 1 ? w : h);
        recordDumpPass(cmd, &pc, chain, w, h, vk.rotate);
    }
    if (shown) {
        VkImage output=copy?copy->image:vk.swapchainImages[index];
        imageBarrier(cmd, output, VK_IMAGE_LAYOUT_UNDEFINED,
                     VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, 0,
                     VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
        int q = gtStart(cmd, GT_PRESENT);
        VkImageView outputView = copy ? copy->view : vk.swapchainViews[index];
        if (vk.rotate || vk.hdrActive) {
            pc.hdrHighlights = vk.hdrActive && vk.hdrHeadroom > 1.0f && !menu && !chain && !pc.rgb24 &&
                               (pc.src == 2 || pc.src == 3) && !(extrasIsOpen && extrasIsOpen()) &&
                               gpuHdrHighlightStrength() > 0;
            ensureRotation(w, h, vk.presentFormat);
            rotationTargetBarrier(cmd);
            recordPresentPass(cmd, vk.rotView, vk.presentPipeline, vk.presentFormat, w, h, &pc, chain);
            gtStop(cmd, q);
            q = gtStart(cmd, GT_ROTATE);
            recordOutput(cmd, outputView, (int)vk.swapchainExtent.width, (int)vk.swapchainExtent.height,
                         vk.hdrActive, pc.hdrHighlights);
        } else {
            recordPresentPass(cmd, outputView, vk.presentPipeline, vk.presentFormat, w, h, &pc, chain);
        }
        gtStop(cmd, q);
        imageBarrier(cmd, output, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                     copy?VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                     VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_NONE, 0);
    }
    vk.needBarrier = 1; /* later draws must not overtake the reads above */
    if (chain) {
        shaderChainEnd();
    }
    int queued=0;
    if (!shown) {
        submitFrame(NULL, NULL);
    } else {
        if(copy) { submitFrame(NULL,&copy->rendered);copy->submitted=1; }
        else submitFrame(&f->acquired, &vk.presented[index]);
        VkPresentInfoKHR pi = {.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
        pi.waitSemaphoreCount = 1;
        pi.pWaitSemaphores = &vk.presented[index];
        pi.swapchainCount = 1;
        pi.pSwapchains = &vk.swapchain;
        pi.pImageIndices = &index;
        uint64_t timing=timingNote(stamp,kind);
        queued=presentEnqueue(timing,copy);
        if(copy && queued)copy->ticket=asyncPresent.queued;
        VkResult r=queued?VK_SUCCESS:copy?presentCopyWorker(copy,vk.swapchain,&index,timing):timingPresent(vk.queue,&pi,timing);
        if(!queued)presentResult(r,index);
        if(r==VK_SUCCESS || r==VK_SUBOPTIMAL_KHR) {
            if (cacheable && w==heldW && h==heldH) {
                vk.held.valid=1; vk.held.scale=vk.hiN; vk.held.color=vk.hiColor; vk.held.w=w; vk.held.h=h; vk.held.words=heldWords;
                vk.held.revision=hostPresent.revision; vk.held.swapchain=vk.swapchain; vk.held.pc=heldPc;
                if(heldWords) memcpy(vk.held.bits,heldBits,(size_t)heldWords*4);
            }
        } else shown=0;
    }
    /* A queued copy's outcome arrives a picture later: the stall guard
     * counts the worker's skipped acquires too. */
    if (!kind) watchPresent(shown && !(queued && vk.copySkipped), vblank);
    vk.pictureOverride = VK_NULL_HANDLE;
    if (dump) {
        waitFrame(f);
        if (menu || kind == 1) {
            dumpPresentNamed(shot, vk.dumpW, vk.dumpH, dumpPixels());
        } else {
            dumpPresent(vblank, vk.dumpW, vk.dumpH, dumpPixels());
        }
    }
}

/* XG_HOST_STEP=1 records the host's display grid on the stepped clock
 * (tools/publish/reel.py). Use integer ticks so 144 Hz samples the correct
 * phases across vblanks. The ordinary vblank capture is unchanged. */
static void steppedHostPictures(const GpuDisplay* d, uint32_t vblank) {
    static int on = -1;
    if (on < 0) {
        const char* e = getenv("XG_HOST_STEP");
        on = e != NULL && e[0] == '1';
    }
    if (!on || hostPresent.realtime || !hostPresent.dump || !interpolationEnabled() || !dumpPresentWanted(vblank))
        return;
    int rate = presentationRate();
    if (rate <= 60) return;
    uint64_t first = ((uint64_t)vblank * rate + 59) / 60;
    uint64_t end = ((uint64_t)(vblank + 1) * rate + 59) / 60;
    for (uint64_t tick = first; tick < end; tick++) {
        char shot[64];
        snprintf(shot, sizeof(shot), "step_%06u_%u", (unsigned)vblank, (unsigned)(tick - first));
        presentPicture(d, vblank, 0, shot, (double)(tick * 60) / rate, 1, 1);
    }
}

void gvkPresent(const GpuDisplay* d, uint32_t vblank) {
    cpuResolveFlush();
    if (vk.device == VK_NULL_HANDLE) return;
    vramFlushCpuWrites((VRect){0,0,VRAM_W-1,VRAM_H-1});
    endBatch();
    if (vk.env.stats) {
        uint64_t now[5] = {vk.statBatches, vk.orderedPasses, vk.tilePasses, vk.statSubmits, vk.statReadbacks};
        gpuLog("vkstat: vb %u batches %llu ordered %llu tile %llu submits %llu readbacks %llu", vblank,
               (unsigned long long)(now[0] - vk.statLast[0]), (unsigned long long)(now[1] - vk.statLast[1]),
               (unsigned long long)(now[2] - vk.statLast[2]), (unsigned long long)(now[3] - vk.statLast[3]),
               (unsigned long long)(now[4] - vk.statLast[4]));
        memcpy(vk.statLast, now, sizeof(now));
    }
    hostPresent.nativeFrames++;
    /* Battle speed: the game frames between two shown ones are drawn (into
     * VRAM, as every frame) and submitted, but no swapchain image is
     * acquired or presented for them, so the game thread never waits on the
     * display for them; native dumps keep their vblanks (kind 2). The
     * corner note ages with the shown pictures (it stays up as long). */
    int arenaIntro = pcArenaBattleIntroHidden != NULL && pcArenaBattleIntroHidden();
    int hidden = arenaIntro || (battleSpeedHidden != NULL && battleSpeedHidden());
    if (!hidden) presentVBlank();
    gtVBlank(vblank);
    int before, after; double alpha;
    int eligible = !hidden && hostPresent.realtime && presentationRate() && interpolationEnabled() &&
        !gpuCapturing() && !shaderChainUse(d->rgb24);
    int ready = eligible && interpolationPicture(d, (double)vblank, &before, &after, &alpha) != NULL;
    /* Field drawing and idle waits can fall in different native frames.
     * Keep the pair eligible across both, but provide native pictures when
     * game work leaves no idle slot for two consecutive native intervals. */
    if (hostPresent.active && hostPresent.polls == hostPresent.nativePolls) hostPresent.quietFrames++;
    else hostPresent.quietFrames = 0;
    int starved = hostPresent.quietFrames >= 2;
    int active = ready && !starved && hostPresent.cost <= UINT64_C(12000000);
    hostPresent.status = active ? "Host scheduling" : !presentationRate() ? "Native rate" :
        !hostPresent.realtime ? "Native rate during deterministic playback" : interpolationStandsAside() ?
        "Native rate: the 60 Hz modes draw every vblank" : !interpolationEnabled() ?
        "Native rate: Smooth motion is off" : starved ? "Native rate: no idle display time" : ready ? "Native rate: display work is over budget" : !eligible ? "Native rate: shader preset or capture active" :
        "Native rate: waiting for supported field frames";
    if (hidden) {
        gpuHostInvalidate();
        if (!arenaIntro && dumpPresentWanted(vblank)) presentPicture(d, vblank, 0, NULL, (double)vblank, 2, 1);
        else { endBatch(); submitFrame(NULL, NULL); }
    } else if (active) {
        if (!hostPresent.active) {
            uint64_t now = SDL_GetTicksNS();
            /* Put the first deadline between native vblanks. At 60 Hz,
             * one full period lands just before the 59.8 Hz vblank and
             * cannot fit even a cheap display sample. */
            if (!hostPresent.prepareRate) {
                hostPresent.prepareRate = hostPresent.rate;
                hostPresent.measuredAt = now;
                hostPresent.measuredShown = vk.framesShown;
            }
            uint64_t phase=UINT64_C(500000000)/(unsigned)hostPresent.prepareRate;
            interpPacerReset(&hostPresent.pacer, now>phase?now-phase:0, hostPresent.prepareRate);
        }
        hostPresent.active = 1;
        hostPresent.display = *d; hostPresent.vblank = vblank;
        /* Native dumps retain their vblank names and integer timeline.
         * They never acquire/present an extra swapchain image. */
        if (dumpPresentWanted(vblank)) presentPicture(d, vblank, 0, NULL, (double)vblank, 2, 1);
        else { endBatch(); submitFrame(NULL, NULL); }
        watchPresent(vk.framesShown != hostPresent.nativeShown, vblank);
    } else {
        gpuHostInvalidate();
        uint64_t began = SDL_GetTicksNS();
        presentPicture(d, vblank, 0, NULL, (double)vblank, 0, 1);
        if (ready) hostPresent.cost = (hostPresent.cost + SDL_GetTicksNS() - began) / 2;
        steppedHostPictures(d, vblank);
    }
    hostPresent.nativeShown = vk.framesShown;
    hostPresent.nativeSequence = hostPresent.sequence;
    hostPresent.nativePolls = hostPresent.polls;
    autoTime.frame++;
    int w = (int)vk.swapchainExtent.width, h = (int)vk.swapchainExtent.height;
    if (vk.swapchain == VK_NULL_HANDLE) {
        w = 960; h = 720;
        if (vk.window) SDL_GetWindowSizeInPixels(vk.window, &w, &h);
    }
    hiresVBlank(d, w, h);
    if (++vk.hiWideTrimClock>=60) {
        int rows=vk.hiWideRecentH;
        vk.hiWideRecentH=vk.hiWideTrimClock=0;
        /* A unified heap gains no residency space from a second copy. */
        int separate=0;
        for (uint32_t i=0;i<vk.memProps.memoryTypeCount;i++)
            if (!(vk.memProps.memoryTypes[i].propertyFlags&VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) separate=1;
        /* Hysteresis: a field's captures and wave strips recur seconds
         * apart (burning Lahan, field 14: one trim per second was regrown
         * within 1-2 s, in up to seven 64-row steps of a device idle and a
         * whole-canvas copy each). Trim only rows that HI_TRIM_WINDOWS whole
         * windows in a row left unused, down to the most any of them used.
         * Trimming keeps every enhanced bit, so pictures never depend on it. */
        int h=(rows+63)&~63;
        if (h<VRAM_H) h=VRAM_H;
        if (!separate || !vk.hiN || !vk.hiWide || h+256>vk.hiWideH) vk.hiWideQuiet=vk.hiWideQuietH=vk.hiWideKept=0;
        else {
            if (rows>vk.hiWideQuietH) vk.hiWideQuietH=rows;
            int percent;
            if (++vk.hiWideQuiet==1 && hiWidePressure(&percent))
                hiSpareAhead(vk.hiWideW*vk.hiN,(vk.hiWideH-VRAM_H)*vk.hiN); /* what the trim's new cold image would be */
            if (vk.hiWideQuiet>=HI_TRIM_WINDOWS) {
                if (hiWidePressure(&percent)) {
                    rows=vk.hiWideQuietH;
                    vk.hiWideQuiet=vk.hiWideQuietH=vk.hiWideKept=0;
                    gvkHiTrimWide(rows);
                } else {
                    /* Still quiet: the next window asks the heap again. */
                    vk.hiWideQuiet=HI_TRIM_WINDOWS-1;
                    if (!vk.hiWideKept) {
                        vk.hiWideKept=1;
                        gpuLog("hires: wide rows %d..%d unused but kept resident: device heap at %d%% of its budget (trimmed from %d%%)",
                               h,vk.hiWideH-1,percent,HI_TRIM_HEAP_PERCENT);
                    }
                }
            }
        }
    }
    uint64_t measured = SDL_GetTicksNS();
    if (!hostPresent.measuredAt) { hostPresent.measuredAt = measured; hostPresent.measuredShown = vk.framesShown; }
    else if (measured - hostPresent.measuredAt >= UINT64_C(1000000000)) {
        hostPresent.achieved = (vk.framesShown - hostPresent.measuredShown) * 1e9 / (double)(measured - hostPresent.measuredAt);
        hostPresent.measuredAt = measured; hostPresent.measuredShown = vk.framesShown;
        /* A 60 Hz preparation clock offers only one chance per native
         * interval. Native work or GPU/WSI backpressure can consume it.
         * Preserve the requested delivery target while adapting preparation
         * within the already-supported 60..120 Hz range. Owned output images
         * and the native-event budget continue to bound queued work. */
        if (hostPresent.active && vk.surface && vk.swapchain && hostPresent.rate == 60) {
            int rate = hostPresent.prepareRate;
            int next = interpPrepareRate(hostPresent.rate,rate,hostPresent.achieved,&hostPresent.adaptive);
            if (next != rate) {
                hostPresent.prepareRate = next;
                uint64_t phase = UINT64_C(500000000)/(unsigned)next;
                interpPacerReset(&hostPresent.pacer,measured>phase?measured-phase:0,next);
                hostPresent.deferred = 0;
            }
        }
    }
    if (hostPresent.log) gpuLog("host-present: native vb=%u native=%llu auto=%llu active=%d target=%d shown=%u cost=%.3f quiet=%d prepare=%d",
        vblank, (unsigned long long)hostPresent.nativeFrames, (unsigned long long)autoTime.frame,
        hostPresent.active, hostPresent.rate, vk.framesShown,hostPresent.cost*1e-6,hostPresent.quietFrames,hostPresent.prepareRate);
}

void gpuHostPoll(uint64_t now, double vblank, uint64_t available) {
    if (!hostPresent.active) return;
    hostPresent.polls++;
    if (now < hostPresent.pacer.anchor) {
        gpuHostReset(); return;
    }
    if (now < gpuHostDeadline()) return;
    /* A busy rendering context is backpressure, not CPU presentation cost.
     * Retry from the idle loop without waiting on its GPU fence; otherwise
     * the wait consumes the game's next native interval and poisons the
     * presentation budget for several more frames. */
    unsigned index=vk.cur;
    if(frame()->recording)index=(index+1)%FRAMES;
    FrameCtx* next=&vk.frames[index];
    if(next->submitted && vkGetFenceStatus(vk.device,next->fence)==VK_NOT_READY) {
        hostPresent.deferred=now+UINT64_C(100000);return;
    }
    uint64_t tick = hostPresent.pacer.tick;
    uint64_t budget = hostPresent.cost + hostPresent.cost / 4 + UINT64_C(250000);
    if (budget < UINT64_C(1000000)) budget = UINT64_C(1000000);
    if (available < budget) {
        /* Give the imminent native event priority, then retry one current
         * sample. Advancing after it skips old slots without a burst. */
        hostPresent.deferred = now + available + 1000;
        return;
    }
    hostPresent.deferred = 0;
    hostPresent.sequence++;
    char shot[96];
    snprintf(shot, sizeof(shot), "host_%010llu_%016llu", (unsigned long long)hostPresent.sequence, (unsigned long long)now);
    CPU_TIME_BEGIN(CPU_PRESENT);
    presentPicture(&hostPresent.display, hostPresent.vblank, 0, shot, vblank, 1, 1);
    CPU_TIME_END(CPU_PRESENT);
    uint64_t finished = SDL_GetTicksNS();
    uint64_t cost = finished > now ? finished - now : 0;
    hostPresent.cost = cost > hostPresent.cost ? cost : (hostPresent.cost * 3 + cost) / 4;
    if (hostPresent.active) {
        interpPacerAdvance(&hostPresent.pacer, finished > now ? finished : now);
        if (hostPresent.pacer.tick > tick + 1) hostPresent.missed += hostPresent.pacer.tick - tick - 1;
    }
    if (hostPresent.log) gpuLog("host-present: host seq=%llu ns=%llu vb=%.6f target=%d shown=%u missed=%llu",
        (unsigned long long)hostPresent.sequence, (unsigned long long)now, vblank, hostPresent.rate,
        vk.framesShown, (unsigned long long)hostPresent.missed);
}

void gvkPresentMenu(const GpuDisplay* d, uint32_t vblank, const char* shot) {
    cpuResolveFlush();
    if (vk.device == VK_NULL_HANDLE) return;
    gpuHostInvalidate();
    hiresGpuTimePause();
    endBatch();
    presentVBlank();
    presentPicture(d, vblank, 1, shot, (double)vblank, 0, 0);
}

void presentationRateDescribe(char* out, size_t size) {
    presentationRate();
    SDL_DisplayID id = vk.window ? SDL_GetDisplayForWindow(vk.window) : 0;
    const SDL_DisplayMode* m = id ? SDL_GetCurrentDisplayMode(id) : NULL;
    double hz = m ? (m->refresh_rate_denominator > 0 ? (double)m->refresh_rate_numerator / m->refresh_rate_denominator : m->refresh_rate) : 0;
    const char* mode = vk.swapchain == VK_NULL_HANDLE ? "offscreen" : vk.presentMode == VK_PRESENT_MODE_FIFO_KHR ? "FIFO" : vk.presentMode == VK_PRESENT_MODE_MAILBOX_KHR ? "Mailbox" : "Immediate";
    char monitor[64];
    if (hz > 0) snprintf(monitor, sizeof(monitor), "monitor %.2f Hz", hz);
    else snprintf(monitor, sizeof(monitor), "monitor refresh unknown");
    snprintf(out, size, "%s. %.1f recent submissions/s; %s; %s, %s.",
        hostPresent.status ? hostPresent.status : "Waiting for gameplay", hostPresent.achieved, monitor, mode,
        vk.window && (SDL_GetWindowFlags(vk.window) & SDL_WINDOW_FULLSCREEN) ? "fullscreen" : "windowed");
}

/* ---- setup -------------------------------------------------------------------------- */

static void createFrames(void) {
    /* Four Gears can exhaust an 8 MiB vertex buffer before one picture is
     * complete. Keep their tile passes together when the heap has room. All
     * contexts have the same limit, including after a mid-frame handoff. */
    frameVertexBytes = VERTEX_BYTES;
    if (vk.tileImage) {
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
    for (int i = 0; i < FRAMES; i++) {
        FrameCtx* f = &vk.frames[i];
        VkCommandBufferAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ai.commandPool = vk.commandPool;
        ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ai.commandBufferCount = 1;
        VK_CHECK(vkAllocateCommandBuffers(vk.device, &ai, &f->cmd));
        VkFenceCreateInfo fi = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        VK_CHECK(vkCreateFence(vk.device, &fi, NULL, &f->fence));
        VkSemaphoreCreateInfo si = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VK_CHECK(vkCreateSemaphore(vk.device, &si, NULL, &f->acquired));
        if (!f->vertices.buffer)
            createHostBuffer(&f->vertices, frameVertexBytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, 0);
        createHostBuffer(&f->staging, STAGING_BYTES, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, 0);
        createHostBuffer(&f->spans, SPAN_BYTES, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, 0);
        createSet(f);
        VkDescriptorSetAllocateInfo mai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        mai.descriptorPool = vk.moviePool;
        mai.descriptorSetCount = 1;
        mai.pSetLayouts = &vk.movieSetLayout;
        VK_CHECK(vkAllocateDescriptorSets(vk.device, &mai, &f->movieSet));
        writeMovieSet(f);
        mai.descriptorPool = vk.interpolationPool;
        for (int k = 0; k <= INTERP_FRAMES; k++) {
            mai.pSetLayouts = &vk.setLayout;
            VK_CHECK(vkAllocateDescriptorSets(vk.device, &mai, &f->interpolationSet[k]));
            mai.pSetLayouts = &vk.movieSetLayout;
            VK_CHECK(vkAllocateDescriptorSets(vk.device, &mai, &f->interpolationPicture[k]));
        }
        mai.pSetLayouts = &vk.setLayout;
        for (int k = INTERP_FRAMES+1; k < INTERP_SETS; k++)
            VK_CHECK(vkAllocateDescriptorSets(vk.device, &mai, &f->interpolationSet[k]));
        if (gt.on) {
            VkQueryPoolCreateInfo qi = {.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
            qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
            qi.queryCount = GT_QUERIES;
            VK_CHECK(vkCreateQueryPool(vk.device, &qi, NULL, &f->queries));
        }
    }
    createHostBuffer(&vk.readback, READBACK_BYTES, VK_BUFFER_USAGE_TRANSFER_DST_BIT, 1);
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
    presentDrain();VK_CHECK(vkDeviceWaitIdle(vk.device));
}

int gvkInit(void* sdlWindow) {
    memset(&vk, 0, sizeof(vk));
    vk.window = sdlWindow;
    vk.env.fullBarriers = getenv("XG_TEST_FULL_BARRIERS") != NULL;
    vk.env.presentSync = getenv("XG_TEST_PRESENT_SYNC") != NULL;
    vk.env.directPresent = getenv("XG_TEST_DIRECT_PRESENT") != NULL;
    vk.env.serialReplay = getenv("XG_TEST_SERIAL_REPLAY") != NULL;
    vk.env.interpolationOrdered = getenv("XG_INTERPOLATION_ORDERED") != NULL;
    vk.env.interpolationLog = getenv("XG_INTERPOLATION_LOG") != NULL;
    vk.env.allInterlock = getenv("XG_TEST_ALL_INTERLOCK") != NULL;
    vk.env.hiresStats = getenv("XG_HIRES_STATS") != NULL && atoi(getenv("XG_HIRES_STATS")) > 0;
    vk.env.stats = envFlag("XG_VK_STATS");
    vk.env.immediateResolve = getenv("XG_TEST_IMMEDIATE_RESOLVE") != NULL;
    vk.env.interpolationSpill = envFlag("XG_TEST_INTERPOLATION_SPILL");
    int headless = envFlag("XG_HEADLESS") || sdlWindow == NULL;
    {
        const char* turn = getenv("XG_VK_ROTATE"); /* pre-rotation's test: degrees clockwise */
        vk.rotateForced = turn != NULL && turn[0] != '\0' ? (atoi(turn) / 90) & 3 : -1;
        vk.rotate = vk.rotateForced > 0 ? vk.rotateForced : 0;
    }
    if (!loadLoader()) {
        return 0;
    }
    if (!createInstance(!headless)) {
        if (headless || !createInstance(0)) {
            return 0;
        }
        headless = 1;
    }
    if (!headless && !SDL_Vulkan_CreateSurface(vk.window, vk.instance, NULL, &vk.surface)) {
        gpuLog("vulkan: no window surface (%s); rendering offscreen", SDL_GetError());
        vk.surface = VK_NULL_HANDLE;
    }
    if (!createDevice()) {
        return 0;
    }

    createVramImage(&vk.vram, &vk.vramMemory,
                    VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                        (vk.tileImage ? VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT : 0));
    createVramImage(&vk.scratch, &vk.scratchMemory,
                    VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
    VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = vk.vram;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = VK_FORMAT_R16_UINT;
    vi.subresourceRange = colorRange;
    VK_CHECK(vkCreateImageView(vk.device, &vi, NULL, &vk.vramView));
    vi.image = vk.scratch;
    VK_CHECK(vkCreateImageView(vk.device, &vi, NULL, &vk.scratchView));
    if (!createImage32(&vk.dummy32, &vk.dummy32Memory, &vk.dummy32View, 1, 1) ||
        !deviceBuffer(&vk.resDummy, &vk.resDummyMem, 256, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT)) {
        gpuLog("vulkan: no memory for a 1x1 image");
        return 0;
    }
    createImage16(&vk.wide, &vk.wideMemory,
                  VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                      (vk.tileImage ? VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT : 0),
                  WIDE_W, WIDE_H);
    vi.image = vk.wide;
    VK_CHECK(vkCreateImageView(vk.device, &vi, NULL, &vk.wideView));
    createLayouts();
    if (vk.interlock) hiMsaaPrepare(0, 0); /* this backend is already known */
    writeEffectSet();
    if (vk.interlock) {
        vk.drawPipeline = createPipeline(drawVertSpv, sizeof(drawVertSpv), drawInterlockFragSpv,
                                         sizeof(drawInterlockFragSpv), 1, VK_FORMAT_UNDEFINED);
        vk.wideDrawPipeline = createPipeline(drawWideVertSpv, sizeof(drawWideVertSpv), drawWideInterlockFragSpv,
                                             sizeof(drawWideInterlockFragSpv), 2, VK_FORMAT_UNDEFINED);
    } else {
        vk.drawPipeline = createPipeline(drawVertSpv, sizeof(drawVertSpv), drawFragSpv, sizeof(drawFragSpv), 1,
                                         VK_FORMAT_UNDEFINED);
        vk.wideDrawPipeline = createPipeline(drawWideVertSpv, sizeof(drawWideVertSpv), drawWideFragSpv,
                                             sizeof(drawWideFragSpv), 2, VK_FORMAT_UNDEFINED);
    }
    vk.hiDrawPipeline = createHiPipeline(hiresVertSpv, sizeof(hiresVertSpv),
                                         vk.interlock ? hiresInterlockFragSpv : hiresFragSpv,
                                         vk.interlock ? sizeof(hiresInterlockFragSpv) : sizeof(hiresFragSpv), 1);
    vk.hiWidePipeline = createHiPipeline(hiresWideVertSpv, sizeof(hiresWideVertSpv),
                                         vk.interlock ? hiresWideInterlockFragSpv : hiresWideFragSpv,
                                         vk.interlock ? sizeof(hiresWideInterlockFragSpv) : sizeof(hiresWideFragSpv), 2);
    /* Replay submits individual triangles or proved disjoint batches. Their
     * destinations cannot race, so per-pixel fragment locks add no ordering. */
    vk.interpolationWidePipeline=createHiPipeline(hiresWideVertSpv,sizeof(hiresWideVertSpv),hiresWideFragSpv,sizeof(hiresWideFragSpv),2);
    vk.hiUnorderedPipeline=createHiPipeline(hiresVertSpv,sizeof(hiresVertSpv),hiresFragSpv,sizeof(hiresFragSpv),1);
    vk.hiCoarsePipeline = createHiPipeline(hiresCoarseVertSpv, sizeof(hiresCoarseVertSpv),
                                           vk.interlock ? hiresCoarseInterlockFragSpv : hiresCoarseFragSpv,
                                           vk.interlock ? sizeof(hiresCoarseInterlockFragSpv) : sizeof(hiresCoarseFragSpv), 1);
    vk.hiCoarseUnorderedPipeline = createHiPipeline(hiresCoarseVertSpv, sizeof(hiresCoarseVertSpv), hiresCoarseFragSpv, sizeof(hiresCoarseFragSpv), 1);
    vk.hiWideCoarsePipeline = createHiPipeline(hiresWideCoarseVertSpv, sizeof(hiresWideCoarseVertSpv),
                                               vk.interlock ? hiresWideCoarseInterlockFragSpv : hiresWideCoarseFragSpv,
                                               vk.interlock ? sizeof(hiresWideCoarseInterlockFragSpv) : sizeof(hiresWideCoarseFragSpv), 2);
    vk.hiWideCoarseUnorderedPipeline = createHiPipeline(hiresWideCoarseVertSpv, sizeof(hiresWideCoarseVertSpv), hiresWideCoarseFragSpv, sizeof(hiresWideCoarseFragSpv), 2);
    vk.capturePipeline = createHiPipeline(presentVertSpv,sizeof(presentVertSpv),captureFragSpv,sizeof(captureFragSpv),0);
    vk.hiUtilPipeline =
        createHiPipeline(presentVertSpv, sizeof(presentVertSpv), hiresUtilFragSpv, sizeof(hiresUtilFragSpv), 0);
    createFrames();
    /* The depth of field's pipelines now when the option is on, rather than
     * at the first field frame (seconds of shader compiling on some drivers);
     * turned on later, on a thread of their own (sceneBuild). Off: nothing. */
    if (sceneWantsCopy()) sceneMakeNow(1);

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
    const char* stall = getenv("XG_PRESENT_STALL");
    vk.stallBase = stall != NULL && stall[0] != '\0' ? atoi(stall) : 120;
    vk.stallLimit = vk.stallBase;
    const char* test = getenv("XG_PRESENT_TEST");
    if (test != NULL && strncmp(test, "leak@", 5) == 0) {
        char* end;
        vk.testLeakAt = (uint32_t)strtoul(test + 5, &end, 10);
        vk.testLeakEvery = *end == '/' ? (uint32_t)strtoul(end + 1, NULL, 10) : 0;
    }
    if (vk.surface != VK_NULL_HANDLE) {
        createSwapchain();
    }
    gvkSubmit();
    gvkSetOrderingMode(gpuOrderingMode());
    UiVulkan dev = {(void*)vkGetInstanceProcAddr, vk.instance, vk.physical, vk.device, vk.queueFamily, vk.queue};
    if (uiVulkanReady != NULL) {
        uiVulkanReady(&dev);
    }
    if (extrasVulkanReady != NULL) {
        extrasVulkanReady(&dev);
    }
    ShaderChainDevice chain = {(void*)vkGetInstanceProcAddr, vk.instance, vk.physical, vk.device, NULL,
                               chainCommands, chainSubmit, chainWaitIdle};
    shaderChainVulkanReady(&chain);
    texturePackSetGpu(1); /* whole pack images to the GPU, kept there (resPlace) */
    return 1;
}

void gvkShutdown(void) {
    cpuResolveFlush();
    gpuHostInvalidate();
    if (vk.device == VK_NULL_HANDLE) {
        if (vk.instance != VK_NULL_HANDLE) {
            vkDestroyInstance(vk.instance, NULL);
        }
        memset(&vk, 0, sizeof(vk));
        return;
    }
    if (msaaBuild.thread) hiMsaaBuildFinish();
    presentShutdown();
    timingClose();
    vkDeviceWaitIdle(vk.device);
    presentCopyShutdown();
    if(gvkOrderedOverflow()!=0) {
        gpuLog("vulkan: ordered fallback exceeded its proven operation bound");abort();
    }
    shaderChainVulkanShutdown();
    moviePackShutdown();
    if (vk.chainPicturePipeline != VK_NULL_HANDLE) {
        vkDestroyPipeline(vk.device, vk.chainPicturePipeline, NULL);
    }
    if (extrasVulkanShutdown != NULL) {
        extrasVulkanShutdown(); /* first: it leaves the menu's ImGui context current for the menu's */
    }
    if (uiVulkanShutdown != NULL) {
        uiVulkanShutdown();
    }
    if (vk.surface != VK_NULL_HANDLE || vk.surfaceLost) {
        gpuLog("vulkan: %u frames presented, %u skipped (no swapchain image free)", vk.framesShown, vk.framesSkipped);
        if (vk.stallRecoveries != 0) {
            gpuLog("vulkan: %u present stalls recovered (swapchain made again)", vk.stallRecoveries);
        }
    }
    destroySwapchain();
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
        destroyHostBuffer(&f->focusRead);
        free(f->resCopies);
        destroyImage(&f->movieImage, &f->movieMemory, &f->movieView);
        vkDestroyFence(vk.device, f->fence, NULL);
        vkDestroySemaphore(vk.device, f->acquired, NULL);
    }
    if(vk.orderedPasses)gpuLog("vulkan: ordered fallback %llu bounded passes",(unsigned long long)vk.orderedPasses);
    if(vk.tilePasses)gpuLog("vulkan: %llu tile image passes",(unsigned long long)vk.tilePasses);
    if(vk.env.stats)gpuLog("vulkan: %llu native batches, %llu submissions, %llu readbacks",(unsigned long long)vk.statBatches,
           (unsigned long long)vk.statSubmits,(unsigned long long)vk.statReadbacks);
    orderedDestroy();
    gtSummary();
    if (interpolationEnabled()) gpuLog("interpolation: %llu pictures, %llu intermediate geometry pictures",
                                      (unsigned long long)vk.interpolatedPictures, (unsigned long long)vk.intermediatePictures);
    free(vk.interpolationVertices); free(vk.interpolationSpans); free(vk.interpolationSteps);
    for (int i = 0; i <= INTERP_FRAMES; i++)
        destroyImage(&vk.interpolationImage[i], &vk.interpolationMemory[i], &vk.interpolationView[i]);
    for (int i = 0; i < INTERP_FRAMES*INTERP_FREEZES; i++)
        destroyImage(&vk.interpolationFrozen[i], &vk.interpolationFrozenMemory[i], &vk.interpolationFrozenView[i]);
    destroyImage(&vk.interpolationCache, &vk.interpolationCacheMemory, &vk.interpolationCacheView);
    destroyImage(&vk.interpolationSource, &vk.interpolationSourceMemory, &vk.interpolationSourceView);
    vkDestroyDescriptorPool(vk.device, vk.interpolationPool, NULL);
    memset(&gt, 0, sizeof(gt));
    memset(&autoTime, 0, sizeof(autoTime));
    hiresSummary();
    destroyHostBuffer(&vk.readback);
    destroyHostBuffer(&late.bufs[0]);
    destroyHostBuffer(&late.bufs[1]);
    memset(&late, 0, sizeof(late));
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
    vkDestroyBuffer(vk.device, vk.resDummy, NULL);
    vkFreeMemory(vk.device, vk.resDummyMem, NULL);
    freeTransferImage(&vk.movieHiSrc, &vk.movieHiSrcMemory);
    freeTransferImage(&vk.movieHiDst, &vk.movieHiDstMemory);
    vkDestroyPipelineLayout(vk.device,vk.orderedResolveLayout,NULL);
    vkDestroyPipelineLayout(vk.device,vk.orderedResolveDepthLayout,NULL);
    vkDestroyDescriptorSetLayout(vk.device,vk.orderedLayout,NULL);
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
        for (int depth = 0; depth < 2; depth++)
            for (int coarse = 0; coarse < 2; coarse++)
                for (int wide = 0; wide < 2; wide++)
                    vkDestroyPipeline(vk.device, vk.msaa.draw[rate][depth][coarse][wide], NULL);
    vkDestroyDescriptorPool(vk.device, vk.msaa.pool, NULL);
    for (int depth = 0; depth < 2; ++depth) vkDestroyPipeline(vk.device, vk.msaa.resolve[depth], NULL);
    vkDestroyPipelineLayout(vk.device, vk.msaa.resolveLayout, NULL);
    vkDestroyDescriptorSetLayout(vk.device, vk.msaa.storageLayout, NULL);
    vkDestroyBuffer(vk.device, vk.msaa.scratch, NULL);
    vkFreeMemory(vk.device, vk.msaa.memory, NULL);
    memset(&vk.msaa, 0, sizeof(vk.msaa));
    vkDestroyPipelineLayout(vk.device, vk.hiLayout, NULL);
    destroyImage(&vk.hiVram, &vk.hiVramMemory, &vk.hiVramView);
    destroyImage(&vk.hiWide, &vk.hiWideMemory, &vk.hiWideView);
    destroyImage(&vk.hiWideCold,&vk.hiWideColdMemory,&vk.hiWideColdView);
    hiSpareFree();
    vk.hiWideColdW=vk.hiWideColdH=vk.hiWideColdY=vk.hiWideRecentH=vk.hiWideTrimClock=0;
    vk.hiWideColdPxW=vk.hiWideColdPxH=vk.hiWideSpareW=vk.hiWideSpareH=0;
    hiFrameDone(-1); /* canvases a trim retired */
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
    vkDestroyDevice(vk.device, NULL);
    if (vk.surface != VK_NULL_HANDLE) {
        vkDestroySurfaceKHR(vk.instance, vk.surface, NULL);
    }
    if (vk.messenger != VK_NULL_HANDLE) {
        vkDestroyDebugUtilsMessengerEXT(vk.instance, vk.messenger, NULL);
    }
    vkDestroyInstance(vk.instance, NULL);
    free(cpuResolve);cpuResolve=NULL;
    memset(&vk, 0, sizeof(vk));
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
    if (vk.hiWideCold) hiColdSpare(); /* its rows abandoned: kept for the next trim */
    recording();
    vk.needBarrier = 1;
    hiReplicate(0, 0, (VRect){0, 0, VRAM_W - 1, VRAM_H - 1}, 0, 0);
    if (vk.hiWideW > 0) {
        hiReplicate(1, 1, (VRect){0, 0, vk.hiWideW - 1, vk.hiWideH - 1}, 0, 0);
    }
}
