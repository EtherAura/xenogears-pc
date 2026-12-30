/*
 * The Vulkan device's internals, shared by the files that make it up:
 *   vk.c               the instance and device, pipelines, command recording
 *                      and batches, uploads and copies, the hi-res copy's
 *                      canvases and draws, readbacks, setup and shutdown
 *   vk_present.c       the swapchain, the presentation worker, the present
 *                      pass and its overlays, host presentation's pacing
 *   vk_scene.c         the scene's depth image, the depth of field and the
 *                      lighting (scene.c's effects)
 *   vk_interpolation.c smooth motion's captures and replay (interpolation.c)
 *
 * The device's state (vk), its entry points and the frame contexts are vk.c's
 * and live here so each file reaches them alike; what one file uses of
 * another's is declared at the end, by file. Nothing here is for the rest of
 * the GPU layer (gpu_internal.h) or the platform (gpu.h).
 */
#ifndef PORT_GPU_VK_INTERNAL_H
#define PORT_GPU_VK_INTERNAL_H

#ifndef VK_NO_PROTOTYPES
#define VK_NO_PROTOTYPES
#endif
#include <vulkan/vulkan.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <stdio.h>
#include <stdlib.h>
#include <limits.h>
#include <math.h>
#include <string.h>

#include "gpu_internal.h"
#include "scene_fixtures.h"
#include "interpolation.h"
#include "pc_wide.h"
#include "moviepack.h"
#include "shaderchain_vk.h"
#include "texture.h"
#include "tvcolor.h"
#include "ordered.h"
#include "system/cputime.h"
#include "system/settings.h"
#include "system/cores.h"
#include "system/speedup.h"

/* Hidden: the entry points have Vulkan's own names, which no library that a
 * build loads (the loader, a driver) may see as the executable's or the
 * Android library's (as libc.c keeps the game's rand from them). A DLL on
 * Windows never binds to the executable's names. */
#if (defined(__GNUC__) || defined(__clang__)) && !defined(_WIN32)
#pragma GCC visibility push(hidden)
#endif

#define OSD_WORDS 2048 /* the note, or the performance overlay's panel (present.c) */

/* ---- the device's entry points (vk.c loads them) ---------------------------- */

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
    X(vkGetPhysicalDeviceSparseImageFormatProperties) \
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
    X(vkQueueWaitIdle) \
    X(vkQueueBindSparse) \
    X(vkCreateImage)                    \
    X(vkDestroyImage)                   \
    X(vkGetImageMemoryRequirements)     \
    X(vkGetImageMemoryRequirements2)    \
    X(vkGetImageSparseMemoryRequirements) \
    X(vkAllocateMemory)                 \
    X(vkFreeMemory)                     \
    X(vkBindImageMemory)                \
    X(vkCreateBuffer)                   \
    X(vkDestroyBuffer)                  \
    X(vkGetBufferMemoryRequirements)    \
    X(vkGetBufferMemoryRequirements2)   \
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
    X(vkCreatePipelineCache)            \
    X(vkDestroyPipelineCache)           \
    X(vkGetPipelineCacheData)           \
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
    X(vkCreateRenderPass)               \
    X(vkDestroyRenderPass)              \
    X(vkCreateFramebuffer)              \
    X(vkDestroyFramebuffer)             \
    X(vkCmdBeginRenderPass)             \
    X(vkCmdEndRenderPass)               \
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
    X(vkCmdClearAttachments)            \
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

#define VK_DECLARE(name) extern PFN_##name name;
extern PFN_vkGetInstanceProcAddr vkGetInstanceProcAddr;
VK_GLOBAL_FUNCS(VK_DECLARE)
VK_INSTANCE_FUNCS(VK_DECLARE)
VK_DEVICE_FUNCS(VK_DECLARE)
#undef VK_DECLARE

/* ---- Vulkan 1.1 and 1.2 devices (vk_compat.c, xg-mrj.3.5) ------------------------- */

/* How a device takes the renderer's Vulkan 1.3 calls: the driver's own (CORE), an extension's entry points
 * (KHR), Vulkan 1.0's barriers (LEGACY, synchronization2 only) or render passes (EMULATED, dynamic rendering
 * only). */
enum { GVK_COMPAT_LEGACY, GVK_COMPAT_KHR, GVK_COMPAT_CORE, GVK_COMPAT_EMULATED };
typedef struct {
    int sync2;     /* GVK_COMPAT_CORE, _KHR (VK_KHR_synchronization2) or _LEGACY */
    int rendering; /* GVK_COMPAT_CORE, _KHR (VK_KHR_dynamic_rendering) or _EMULATED */
    int spirv13;   /* shader modules said in SPIR-V 1.3 (spirv_compat.c) */
    int terminate; /* no demotion to a helper invocation: each discard ends the invocation (spvCompatTerminate) */
    int noR16ui;   /* no R16_UINT storage images / extended formats: r16ui -> r32ui (spvCompatNoR16ui) */
    uint32_t sampledReadonlyMask; /* set-0 readonly storage image bindings rewritten to sampled images (<=4 limit) */
} GvkCompatPaths;
/* The device made (before its functions are loaded) and how it takes them: 0 when the driver lacks a function
 * its extensions promise. All CORE, no SPIR-V 1.3 and the demotion: nothing is wrapped. */
int gvkCompatBegin(VkDevice device, VkPhysicalDevice physical, const GvkCompatPaths* paths);
void gvkCompatEnd(void); /* before vkDestroyDevice */
int gvkCompatOn(void);
const GvkCompatPaths* gvkCompatPaths(void);
/* vkGetDeviceProcAddr and vkGetInstanceProcAddr as the device takes them: every loader of device functions
 * (vk.c's own, the overlays', the shader chain's) goes through these. */
PFN_vkVoidFunction VKAPI_CALL gvkCompatDeviceProcAddr(VkDevice device, const char* name);
PFN_vkGetInstanceProcAddr gvkCompatInstanceProcAddr(void);

/* ---- the device's state (vk.c's vk) ------------------------------------------ */

#define FRAMES SHADER_CHAIN_FRAMES
#define VERTEX_BYTES (8u << 20)
#define STAGING_BYTES (2u << 20)
#define SPAN_BYTES (8u << 20)
#define VRAM_BYTES (VRAM_W * VRAM_H * 2u)
/* Readbacks: VRAM, or a picture of the wide target (a frame with its margins). */
#define READBACK_BYTES (WIDE_W * VRAM_H * 2u)
#define MAX_SWAPCHAIN_IMAGES 8

/* light.comp's passes (its main): the shadows' (14-17), the fog's colour,
 * the composite at the copy's resolution, light shafts (22 and 23, before
 * the composite) and the light water throws (28 and 29, there too); 20 and 21
 * place the particles and draw them, 24 the sprites' light. */
#define LIGHT_SHADOWS 14
#define LIGHT_FOG 18
#define LIGHT_COMPOSITE 19
#define LIGHT_SHAFTS 22 /* and 23: light shafts, before the composite */
#define LIGHT_FOG_PARTIAL 25
#define LIGHT_RANGE 26 /* the ends of the picture's range, after the composite ('Keep contrast', xg-rgcf.5.32) */
#define LIGHT_RANGE_GROUP_VEC4S 8 /* a group's bins for the one group to add up: light.comp 2 * RANGE_BINS floats */
#define LIGHT_FILM 27 /* the matte and the grain, the scene's last step (xg-rgcf.5.41) */
#define LIGHT_WATER 28 /* and 29: the light water throws, before the composite (xg-rgcf.5.39) */
#define LIGHT_REFLECTIONS 30 /* local reflections of the prepared picture, before the composite */
#define LIGHT_PASS_COUNT 31
/* The lamps' shader module (light_lamps.comp, xg-rgcf.5.37, .38) counts its
 * passes from LIGHT_LAMPS (40), leaving room below for the main module's. */
#define LIGHT_LAMPS 40
#define LAMP_PASS_COUNT 8
#define LAMP_HALO_PASSES 4 /* 40 lampLight, 41 lampSpill, 42 lampJoin, 43 lampHalo */
#define DOF_PASS_COUNT 10
/* XG_GPU_TIMING=1: GPU time per kind of pass, from timestamp queries. */
/* light.comp's working images: eight on the PS1's pixel grid, six on a quarter of it. */
#define SCENE_LIGHT_GRID 8
#define SCENE_LIGHT_IMAGES 14
#define SCENE_LIGHT_FILTERED 5 /* of those, read filtered too */
static inline int sceneLightExtent(int layer, int pixels) {
    return layer < SCENE_LIGHT_GRID ? pixels : (pixels + 3) / 4;
}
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
/* ... the surfaces' (SURFACE_SLOT: metal sheen, water glints), the light kept
 * (KEEP_SLOT), the sky's origin (REACH_SLOT), the light water throws
 * (WATER_SLOT, two), the place's particles (PLACE_SLOT), and the lamps'
 * (LAMP_SLOT: 2 + 2 * SCENE_FIGURES vec4s), the battle flash and the room's
 * fixtures (position and radius, then colour and power for each). */
#define BATTLE_LIGHT_SLOT (8 + SCENE_FIGURES + 1 + 2 * SCENE_DUST + 9 + 2 + 2 * SCENE_FIGURES)
#define FIXTURE_SLOT (BATTLE_LIGHT_SLOT + 2)
#define LIGHT_BLOCK_BYTES ((FIXTURE_SLOT + 2 * SCENE_FIXTURES) * 16)
/* With ambient particles (xg-rgcf.5.10), after it: the room's frame and the
 * particles' settings (5 vec4s), a record of 3 vec4s per particle (light.comp
 * pass 20 writes them), and a 2048-bit mask per 16x16 PS1-pixel tile of the
 * frame, then one bit per nonempty mask word (pass 20 sets both);
 * light.comp's PART_* slots. */
#define PARTICLES_MAX 2048
#define PARTICLE_TILES (64 * 16)
#define PARTICLE_MASK_BYTES (PARTICLE_TILES * (PARTICLES_MAX / 8 + PARTICLES_MAX / 32 / 8))
#define PARTICLE_BLOCK_BYTES ((5 + 3 * PARTICLES_MAX) * 16 + PARTICLE_MASK_BYTES)
/* GT_PRESENT includes the wait for the swapchain image: a vblank's submission
 * waits for it at the colour attachment output stage, so the present pass's
 * time grows with the frame's slack (on the Pixel 6.6 ms with an idle field,
 * 3.9 with the HD-2D effects on, xg-mrj.3.30); GT_ROTATE the pre-rotation's
 * turn, GT_PREPASS the picture prepass. */
enum { GT_DRAW, GT_WIDE, GT_HIRES, GT_HIWIDE, GT_HIUTIL, GT_COPY, GT_PRESENT, GT_DOF, GT_LIGHT, GT_PREPASS, GT_ROTATE,
       GT_COMPOSITE, GT_PLACE, GT_PARTICLES, GT_FILM, GT_WATER, GT_LP0, GT_LP_LAMP0 = GT_LP0 + 25,
       GT_REPLAY = GT_LP_LAMP0 + LAMP_PASS_COUNT, GT_KINDS };
#define GT_QUERIES 4096
/* Auto resolution's GPU time per recording (vk.c gvkGpuTime*: two timestamps a
 * recording, apart from XG_GPU_TIMING's); frame counts the native vblanks. */
typedef struct {
    int on, available, have, valid, scale;
    uint64_t epoch, frame, sumFrame;
    double sum, readyMs;
    unsigned readyFrames, shownAt; /* vk.framesShown at the last sample taken */
} GvkAutoTime;

typedef struct {
    VkBuffer buffer;
    VkDeviceMemory memory;
    uint8_t* map;
} HostBuffer;

typedef struct {
    uint32_t tris, runs, pairs;
    float area, semi, textured, surface, fringe, runMax;
    uint8_t interlock, coarse, ordered, native;
} HiPassStats;

typedef struct {
    VkCommandBuffer cmd;
    VkFence fence;
    VkSemaphore acquired;
    HostBuffer vertices;
    HostBuffer interpolationRuns[16];
    size_t interpolationRunUsed[16];
    HostBuffer staging;
    HostBuffer spans;
    VkDescriptorSet set, wideTailSet; /* same inputs, second part of the wide canvas as the draw target */
    VkDescriptorSet drawSet, drawWideTailSet; /* storage-image draw/resolve set when storageLimit4 (else aliases set/wideTailSet) */
    size_t vertexUsed;
    size_t stagingUsed;
    size_t spanUsed;
    unsigned passes; /* passes in this recording when retaining command storage */
    /* Decoded texture snapshots share the span arena, never overwritten
     * while this context has queued draws or a fence in flight. */
    struct { uint64_t revision, palHash; int u,v,w,h,scale,palSize; int64_t kept; uint32_t base; } samples[256];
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
    HiPassStats passStats[GT_QUERIES / 2];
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
    /* GPU-computed mipmap tails for resident pack samples (pack_mip.comp). */
    VkDescriptorSet packMipSet;
    HostBuffer mipPal;
    uint32_t mipPalUsed;
    struct {
        uint32_t srcOffset, dstOffset, palOffset;
        int srcPitch, srcX, srcY, w, h, indexed;
    }* mipJobs;
    int mipJobCount, mipJobCap;
    /* The scene's depth and blur (scene.c): this context's sets for each
     * target (SCENE_*), and the views last written into them. */
    VkDescriptorSet sceneDepthSet[3], sceneDofSet[3];
    VkImageView sceneViews[3][8];
    /* The scene's lighting: the same for light.comp's set. */
    VkDescriptorSet sceneLightSet[3];
    VkImageView sceneLightViews[3][2 + SCENE_LIGHT_IMAGES];
    VkDescriptorSet sceneLightPairSet;
    VkImageView sceneLightPairViews[2 + SCENE_LIGHT_IMAGES];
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

typedef struct {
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
    int hiVramSystem;
    int hiVramPreserved;
    VkImage hiWide;
    VkDeviceMemory hiWideMemory;
    VkImageView hiWideView;
    int hiWideW, hiWideH; /* allocated 1x extent; unused rows come from native on growth */
    /* Rows starting at hiWideSplit live in a second image to fit the
     * device's dimensions or limit the peak allocation during growth. */
    VkImage hiWideTail;
    VkDeviceMemory hiWideTailMemory;
    VkImageView hiWideTailView;
    int hiWideSplit, hiWideTailW, hiWideTailH, hiWideTailDraw;
    int hiCaptureWidth; /* initial width including the field wave's scratch, or 0 */
    int hiWideSystem;
    VkImage widePicture;
    VkDeviceMemory widePictureMemory;
    VkImageView widePictureView;
    VkDescriptorSet widePictureSet;
    int widePictureW, widePictureH, widePictureN;
    int widePictureBuilding, widePictureReady;
    int hiFailN; /* a scale whose wide copy could not grow: later copies stay below it */
    /* The copy's pipelines could not be made (vk.c hiRefuse), or a safe start left them out: no copy at any
     * scale (the exact native picture), no smooth motion, no scene effects. */
    int hiUnavailable;
    VkImage hiWideCold; VkDeviceMemory hiWideColdMemory; VkImageView hiWideColdView;
    int hiWideColdW, hiWideColdH, hiWideColdY, hiWideRecentH, hiWideTrimClock; /* cold: canvas rows ColdY..ColdH-1 */
    int hiWideColdPxW, hiWideColdPxH; /* the cold image's own extent (hi-res pixels; it may be larger) */
    VkImage hiWideSpare; VkDeviceMemory hiWideSpareMemory; VkImageView hiWideSpareView;
    int hiWideSpareW, hiWideSpareH; /* a cold image whose rows went back, kept for the next trim (hiColdSpare) */
    unsigned hiSetsStale; /* contexts whose hi set still names a replaced canvas (hiCopyWideAndRetire) */
    struct { VkImage image; VkDeviceMemory memory; VkImageView view; unsigned pending; } hiRetired[4];
    int hiWideQuiet, hiWideQuietH; /* trim windows in a row with unused rows, and the most they used */
    uint64_t hiPack; /* visible pack selection when the copy was drawn, zero without one */
    int hiWideLastH; /* the rows used in the last whole trim window (hiWideRecentH: in the one under way) */
    int hiWideKept; /* unused rows kept resident for want of heap pressure, logged once */
    int memoryBudget; /* VK_EXT_memory_budget: the device heaps' usage and budget (deviceHeapPercent) */
    int frozenLocalLogged; /* the interpolation's frozen captures took device memory: logged once */
    VkImage hiScratch;
    VkDeviceMemory hiScratchMemory;
    VkImageView hiScratchView;
    int hiScratchW, hiScratchH; /* in hi-res pixels */
    int hiScratchSystem;
    uint64_t hiResidencyRetryNs;
    VkDescriptorSet rescaleSet[2]; /* previous VRAM and wide images, read by the same submission */
    VkDescriptorSet effectSet; /* set 1: private source, separate from movie frames */
    VkImage hiEffect;
    VkDeviceMemory hiEffectMemory;
    VkImageView hiEffectView;
    int hiEffectW, hiEffectH;
    int hiEffectWidth[2], hiEffectHeight, hiEffectValid;
    VkImage hiStash;
    VkDeviceMemory hiStashMemory;
    VkImageView hiStashView;
    VkDescriptorSet hiStashSet, nextStashSet; /* rotate when the previous scale is still in flight */
    VkImage dummy32; /* bound where a hi-res image is not made */
    VkDeviceMemory dummy32Memory;
    VkImageView dummy32View;
    VkPipelineLayout hiLayout;
    VkPipeline hiDrawPipeline;
    VkPipeline hiUnorderedPipeline;
    VkPipeline hiDrawNative, hiWideNative; /* nativeSamplesOnly=true */
    struct {
        VkPipeline draw[2][2][2][2]; /* sample count, depth, coarse raster, wide */
        VkPipeline nativeDraw[2][2][2]; /* sample count, depth, wide (native true-colour) */
        VkBuffer scratch;
        VkDeviceMemory memory;
        VkDeviceSize bytes, stampBytes;
        VkDescriptorPool pool;
        VkDescriptorSet set;
        VkDescriptorSetLayout storageLayout; /* ordered resolve scratch */
        VkPipelineLayout resolveLayout;
        VkPipeline resolve[2]; /* without/with depth */
        unsigned failedDraw[2], failedNative[2], failedResolve;
        uint32_t epoch;
        unsigned unavailable;
    } msaa;
    /* upscale_large=half (drawHiBatch): the hi-res passes at N/2 with 2x2 blocks, narrow and wide, interlocked and not. */
    VkPipeline hiCoarsePipeline, hiCoarseUnorderedPipeline, hiWideCoarsePipeline, hiWideCoarseUnorderedPipeline;
    int hiUnoptimised, hiCoarseFailed;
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
        unsigned depthSystem;
        uint64_t depthRetryNs[3];
        /* With tile passes (tileHiDepthPass): the narrow and wide targets'
         * depth in the copy's own pixel grid while the scene draws, the
         * pass's second attachment; copied into depth[] at gvkSceneEnd. */
        VkImage plane[2]; VkDeviceMemory planeMemory[2]; VkImageView planeView[2];
        int planeW[2], planeH[2];
        int planes; /* this scene's batches draw their depth into the planes */
        VkImage work[6]; VkDeviceMemory workMemory[6]; VkImageView workView[6]; /* the blur's five, and bokeh's */
        int workW, workH;
        unsigned workSystem;
        uint64_t workRetryNs;
        /* [wide][coarse][unordered] */
        VkPipeline draw[2][2][2];
        VkPipeline drawNative[2]; /* wide: nativeSamplesOnly=true */
        int coarseFailed;
        int insetX, insetY;        /* the copy of VRAM's frame inside the wide one, 1x */
        /* The colour image's first PS1 pixel in the game's frame, for the
         * 15-bit modes' dither (scene_color.glsl): smooth motion's canvas
         * sets it while its passes are recorded, the copies are at 0. */
        int ditherX, ditherY;
        VkSampler sampler, dofSampler;
        VkPipeline dof, dofComposite, dofPair, dofOnly[DOF_PASS_COUNT];
        /* A painted view's scale (gvkSceneCover): the copies' pipeline, the
         * 1x wide target's, and that one's set (it and vk.scratch). */
        VkPipeline cover, coverNative;
        VkDescriptorSet coverSet;
        VkPipelineLayout dofLayout;
        VkDescriptorSetLayout dofSetLayout;
        VkDescriptorPool pool;
        /* The lighting (shaders/light.comp): its pipeline with the rest, its
         * working images at the first scene that is lit. */
        VkPipeline light, lightPair, lightDustPair, lightClearPair, particlePair, filmPair;
        /* The composite and the paired one with the light water throws, which no other pipeline has. */
        VkPipeline lightWater, lightWaterPair;
        /* Composite variants with USE_LAMPS = true (xg-rgcf.5.37), and with both WATER_LIGHT and USE_LAMPS:
         * the ordinary composites above compile without either so Off stays exact. */
        VkPipeline lightLampComposite, lightLampPair, lightLampDustPair, lightLampClearPair;
        VkPipeline lightWaterLamp, lightWaterLampPair;
        /* Particles by place (PARTICLE_PLACE, xg-rgcf.5.35): light_places.comp measures snow in the fog
         * passes (18, 25), places the particles (20) and draws them (21). The paired draw (21) uses
         * light_pair.comp. The main module omits the place code, and the composite (light_composite.comp). */
        VkPipeline lightFogPlace, lightFogPartialPlace, particlePlace, particleDrawPlace, particlePairPlace;
        /* The passes that take the most time, each a pipeline made for
         * that pass alone (light.comp ONLY_PASS; sceneCompile's list);
         * VK_NULL_HANDLE: light's (lightPipeline). */
        VkPipeline lightOnly[LIGHT_PASS_COUNT];
        /* The lamps' shader module (light_lamps.comp, passes LIGHT_LAMPS..). */
        VkPipeline lamp[LAMP_PASS_COUNT];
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
    VkDescriptorSetLayout drawSetLayout;   /* when storageLimit4: bindings 0,2,3,4 as storage images for draw/resolve */
    VkDescriptorSetLayout emptySetLayout;  /* when storageLimit4: empty set 1 placeholder for drawPipelineLayout */
    VkPipelineLayout pipelineLayout;
    VkPipelineLayout drawPipelineLayout;   /* draw.frag / orderedDraw / orderedWide (aliases pipelineLayout normally) */
    int vram32;        /* 1x VRAM/wide/scratch backed by VK_FORMAT_R32_UINT (no R16_UINT storage images) */
    int storageLimit4; /* maxPerStageDescriptorStorageImages < 8: <=4 storage images per stage */
    int splitDefault;  /* GPU_ORDERING_AUTO defaults to exact split batches (Adreno 5xx Vulkan 1.1) */
    VkDescriptorPool descriptorPool;
    VkPipeline drawPipeline;
    VkPipeline presentPipeline;
    VkPipeline presentNearest[2];
    VkFormat presentFormat;

    VkCommandPool commandPool;
    VkCommandBuffer retained; /* idle, never submitted again without a reset */
    unsigned peakPasses;
    VkCommandBufferUsageFlags sceneFrameUsage;
    int recycleWide, earlyCapture, earlyStash, splitCapture, prepareScene, moveUp;
    VkDeviceMemory sceneBlock; /* the retired canvas backing the first depth and scratch images */
    unsigned sceneBlockUsers;
    int mesaUhd770;
    int intelMesa;
    int noLightPair; /* lighting for two views in one draw comes out wrong here: a draw each (lightPairOff) */
    VkDeviceMemory targetBlock; /* VRAM, scratch, wide and dummy32, when shared */
    VkDeviceMemory frameBlock; /* frame buffers and readback, when shared */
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
    int presentUnoptimised;   /* use the unoptimised shader for new presentation formats too */
    uint32_t framesShown;
    uint32_t framesSkipped;
    uint64_t swapchainRetryNs; /* after a failed creation, when to try again */
    int windowW, windowH;      /* the window's pixel size the swapchain was made for */
    int surfaceLost;           /* the window had a surface (Android: or none yet at the start, gvkInit); it is gone,
                                * made again at the retry time */
    /* Pre-rotation (below): quarter turns clockwise from the player's view to the swapchain
     * image; XG_VK_ROTATE's (-1: none); the image the present pass draws into, and the turn. */
    int rotate, rotateForced;
    VkImage rotImage;
    VkDeviceMemory rotMemory;
    VkImageView rotView;
    int rotW, rotH;
    VkFormat rotFormat, rotPipelineFormat, hdrPipelineFormat;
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
    int timingSwapchainReadback;
    int graphicsPresentQueue; /* the presentation worker can record graphics on its queue */
    int radeonFifoCopy; /* Windows Radeon with a separate present-capable transfer family. */
    int twinDraws; /* Intel, NVIDIA on Linux: a triangle covers the same pixels in both hi-res copies (hiTwinOn, framesharetest) */
    int radeonFifoWindowed; /* Also watch for slow acquires in visible, windowed FIFO. */
    int mailboxSpare; /* Allow one extra image for Wayland Mailbox. */
    int radvWayland;
    uint64_t slowReuse[3]; /* Last burst, then the two latest long frame waits, in ns. */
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
    uint32_t resReturnWords; /* original capacity while the cache is in system memory */
    uint64_t hiddenDeadline; /* zero while visible */
    int hiddenPackTrimmed, hiddenRowsTrimmed;
    /* Compute pipeline for resident pack mipmap tails (shaders/pack_mip.comp). */
    int packMipState; /* 0 not tried, 1 ready, -1 unavailable */
    VkDescriptorSetLayout packMipSetLayout;
    VkPipelineLayout packMipLayout;
    VkDescriptorPool packMipPool;
    VkPipeline packMipPipeline;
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
    VkPipeline orderedHiNative[2][2]; /* depth, wide: nativeSamplesOnly=true */
    VkPipeline orderedCoarse[2][2]; /* depth, wide */
    /* A registered scene's batches (orderedDepthMake, at the first scene in
     * this mode): the lists with each operation's depth, the resolve that
     * stores the last writer's (shaders/ordered.comp DEPTH). */
    int orderedDepthState; /* 0 not tried, 1 made, -1 cannot */
    VkPipelineLayout orderedResolveDepthLayout;
    VkPipeline orderedHiDepth, orderedHiWideDepth, orderedResolveDepth;
    uint64_t orderedPasses;
    /* The lists' direct passes (hiDirectRun): a hi-res batch's opaque faces,
     * fills and seam strips drawn into a scratch colour attachment, where the
     * device orders them itself, and copied back (shaders/direct.comp). Made
     * with the ordered fallback where the copies take no tile image passes.
     * Transient host rendering state, as the lists. */
    struct {
        int state;                /* 0 not made, 1 made, -1 cannot */
        /* draw: into the copy of VRAM, of the wide target; a registered scene's
         * faces with a depth through the second of each (hires.frag DIRECT DEPTH,
         * direct.comp DEPTH), where those were made */
        VkPipeline draw[2][2], copy[2];
        VkPipeline drawNative[2][2]; /* wide, depth: nativeSamplesOnly=true */
        VkPipeline nativeDraw[2], nativeCopy;
        uint64_t nativePasses;
        VkPipeline priorityDraw[2][2][2]; /* smooth, wide, scene depth */
        VkPipeline priorityNative[2][2]; /* true colour with native texels: wide, scene depth */
        VkImage priorityImage;
        VkDeviceMemory priorityMemory;
        VkImageView priorityView;
        int priorityW, priorityH, priorityRefused;
        uint64_t priorityPasses;
        /* The scene's raster cap: draw into a smaller grid, then expand its
         * fragments into the full copy. Pipelines are optional. */
        VkPipeline coarseDraw[2][2], coarseCopy[2];
        int coarseState; /* -1 disabled, 0 not tried, 1 tried */
        uint64_t coarsePasses;
        /* The same with the scene's edges smoothed (hires.frag SMOOTH, direct.comp SMOOTH):
         * a pass's faces through these when gvkSceneEdges says so. smooth: all six were made. */
        VkPipeline smoothDraw[2][2], smoothCopy[2];
        int smooth;
        VkDescriptorSetLayout setLayout; /* the scratch images: words, depths */
        VkPipelineLayout copyLayout;
        VkImage image; VkDeviceMemory memory; VkImageView view;
        VkImage depthImage; VkDeviceMemory depthMemory; VkImageView depthView; /* made with the first depth pass */
        int w, h, n;            /* the scratch images' size, and the copies' scale they were made at */
        int refusedW, refusedH; /* a size the device had no room for */
        VkDescriptorPool pool;
        VkDescriptorSet set; /* the scratch images, for the copy back */
        int sets;            /* taken from the pool: each pair of scratch images has its own */
        struct { VkImage image; VkDeviceMemory memory; VkImageView view; unsigned pending; } retired[8];
        uint64_t passes;
    } direct;
    /* VK_EXT_shader_tile_image: the device has it (and no interlock), and the
     * passes that use it, made with the ordered fallback: the native one
     * (drawTile), the wide target's (tileWidePass) and the hi-res copies'
     * (tileHiPass). The wide target and the 32-bit images can then be colour
     * attachments. */
    int tileImage;
    /* VK_EXT_rasterization_order_attachment_access: tile-based GPUs without
     * interlock or shader_tile_image (e.g. Adreno 840). Uses a 1-subpass
     * render pass with rasterization-ordered color + input attachments. */
    int tileRoaa;
    struct {
        VkRenderPass pass16, pass32, pass32Depth;
        VkDescriptorSetLayout inputLayout;
        VkPipelineLayout pipelineLayout, hiLayout;
        VkDescriptorPool pool;
        struct {
            VkRenderPass pass;
            VkImageView v0, v1;
            uint32_t w, h;
            VkFramebuffer fb;
            VkDescriptorSet set;
            int used;
        } cache[64];
    } roaa;
    /* Tile reads require core dynamic rendering even when the other passes
     * use render passes. The device can limit the scale of tile draws. */
    PFN_vkCreateGraphicsPipelines tileCreate;
    PFN_vkCmdBeginRendering tileBegin;
    PFN_vkCmdEndRendering tileEnd;
    int tileMaxScale;
    int noAnisotropy; /* PowerVR DXT-48-1536: avoid mid-frame native mip spills and flicker */
    int lampPairOnce; /* lamps: one copy of the math for both views, and the same code for a single one (lampPairDefault) */
    VkPipeline tileDraw, tileWideDraw, tileHiDraw, tileHiWideDraw;
    VkPipeline tileUnit[2][2]; /* 1x tile shaders, indexed by depth and wide target */
    VkPipeline tileHiNative[2][2], tileUnitNative[2][2]; /* depth, wide: nativeSamplesOnly=true */
    VkPipeline tileHiDepthDraw, tileHiWideDepthDraw; /* a registered scene's (orderedDepthMake) */
    uint64_t tilePasses;
    float tileBox[4]; /* the batch's vertices so far: x0, y0, x1, y1 (tileNote) */
    int tileWhole;    /* one of them was not finite: the pass covers all of VRAM */
    /* Counts for XG_VK_STATS=1: a line per vblank, one per readback, the totals at exit. */
    uint64_t statBatches, statSubmits, statReadbacks, statLast[5];
    int resState; /* 0 not made yet, 1 made, -1 could not be */
    uint64_t resUploads, resUploadBytes;
    int copySkipped; /* the last collected copy-path picture found no free image */
    /* Diagnostic switches, read once at gvkInit: checked per batch or
     * picture. No test changes them while the device is up. */
    struct {
        int interpolationLog; /* the interpolation_log setting (XG_INTERPOLATION_LOG), as interpolation.c reads it: smooth motion's decisions */
        int hiresStats; /* XG_HIRES_STATS=1: a line per hi-res pass (gtHarvest) */
        int lightComputeBarrier, lightSpecialize; /* device defaults, overridable for comparisons */
        int polaris, dofSpecialize; /* measured RADV paths, selected at device creation */
        int stats;      /* XG_VK_STATS=1: a line per vblank (batches, passes, submissions, readbacks), per readback, and the totals */
    } env;
    /* A lost device (deviceLost): lost is set once by whichever thread sees it first; thread is
     * the game thread's (gvkInit's caller), the one that ends the game; closing: gvkShutdown has
     * begun, so a loss it meets changes nothing more. */
    int lost, closing;
    SDL_ThreadID thread;
    /* VK_EXT_device_fault where the device offers it (createDevice): deviceLost writes the driver's report
     * (devicefault.h) before the game ends. Off and NULL without it. */
    int deviceFault;
#ifdef VK_EXT_device_fault
    PFN_vkGetDeviceFaultInfoEXT getDeviceFault;
#endif
    /* The safe start's level for this start (vk_safestart.c, safestart.h): 0 the normal path; and whether
     * the pipelines' cache is left out (its file removed): at the start after one that died in setup, and at
     * the safest level. */
    int safeLevel, safeNoCache;
    /* XG_VK_FAIL's steps (VK_FAIL_*), read once at gvkInit: their refusal acted out. */
    unsigned failTest;
    int hiPreDraw;      /* current hi-res draw/replay pass needs preShaderLook=true pipelines */
    int shaderWords;    /* the compiled shaders are there to be made (gvkInit, spv_pack.h) */
} GvkState;
extern GvkState vk; /* vk.c */

static inline int tileAny(void) {
    return vk.tileImage || vk.tileRoaa;
}

static inline int tileScaleAllowed(int scale, int depth) {
    if (!vk.tileMaxScale) return 1;
    /* A 2x specialization cannot stand in for a rejected 1x shader. */
    if (scale == 1 && vk.tileMaxScale == 2)
        return vk.tileUnit[depth][0] && vk.tileUnit[depth][1];
    return scale <= vk.tileMaxScale;
}

/* XG_VK_FAIL (a test switch, comma-separated words): the setup steps that act as though the driver refused
 * them, so that each fallback runs (vk.c failTestParse). */
enum {
    VK_FAIL_DEVICE = 1u << 0,     /* "device": vkCreateDevice with the optional features and queues */
    VK_FAIL_INTERLOCK = 1u << 1,  /* "interlock": the interlock draw pipelines */
    VK_FAIL_ATTACHMENT = 1u << 2, /* "attachment": VRAM and the wide target as tile image attachments */
    VK_FAIL_TILE = 1u << 3,       /* "tile": the tile image passes' pipelines */
    VK_FAIL_ORDERED = 1u << 4,    /* "ordered": the ordered fallback's pipelines */
    VK_FAIL_HIRES = 1u << 5,      /* "hires": the hi-res copy's pipelines */
    VK_FAIL_SCENE = 1u << 6,      /* "scene": the scene effects' pipelines */
    VK_FAIL_DRAW = 1u << 7,       /* "draw": the plain native draw pipelines (nothing lower: the game ends) */
    VK_FAIL_PRESENT = 1u << 8,    /* "present": the presentation's pipeline (nothing lower: the game ends) */
    VK_FAIL_UNSUITED = 1u << 9,   /* "unsuited": every device rated as one of 1.1 without R16_UINT storage images */
    VK_FAIL_LOST = 1u << 10,      /* "lost": the submit after the second picture reported lost (submitFrame) */
    VK_FAIL_FRAME_BLOCK = 1u << 11, /* "frameblock": the shared frame buffer mapping */
};

/* What the pipelines this thread makes belong to, from makingBegin to makingEnd: the XG_VK_FAIL step whose
 * refusal is acted out, whether a refusal is survived (the pipeline VK_NULL_HANDLE) rather than fatal, and the
 * first refusal met (its VkResult, for the log; VK_SUCCESS while none). */
typedef struct {
    unsigned step;
    int optional;
    int warming;
    VkResult refused;
} Making;
Making makingBegin(unsigned step, int optional); /* returns what was being made before, for makingEnd */
VkResult makingRefused(void);                    /* the first refusal since makingBegin */
void makingEnd(Making before);
/* XG_VK_FAIL's refusal for the step being made (VK_SUCCESS: none): a creation call's result before it is made. */
VkResult makingFailTest(void);
/* A compute pipeline through the cache, as createPipeline makes the graphics ones: VK_NULL_HANDLE when refused
 * (noted for makingRefused). */
VkPipeline computePipeline(const VkComputePipelineCreateInfo* ci);
/* A setup step with nothing lower to fall back to was refused: the line that names it, then the end (an abort,
 * so that a player's crash report carries the line). */
_Noreturn void setupFatal(const char* what, VkResult r);

/* A Vulkan call that must succeed. The report, "vulkan: CALL failed (N) at FILE:LINE" on a
 * line of its own, is what tools/port_tests.py and statecheck.py look for (-4 is
 * VK_ERROR_DEVICE_LOST). A lost device ends the game cleanly (deviceLost); any other failure
 * is a programming error, and aborts. */
#define VK_CHECK(call)                                                       \
    do {                                                                     \
        VkResult r_ = (call);                                                \
        if (r_ != VK_SUCCESS) {                                              \
            vkFailed(r_, #call, __FILE__, __LINE__);                         \
        }                                                                    \
    } while (0)

/* ---- the hi-res copy's draws (vk.c), shared with smooth motion's replay ---------- */

/* The set's bindings: 0 VRAM, 1 the span buffer, 2 the wide target, then the
 * hi-res copy's (hires.c): 3 its VRAM, 4 its wide target, 5 VRAM's scratch
 * image, 6 its own scratch, 7 the StoreImage stash. */
#define SET_BINDINGS 8
/* ... and 8: the texture pack images kept on the GPU (resPlace). */
#define RESIDENT_BINDING 8
enum { RES_IMAGE, RES_NATIVE_MIPS, RES_PACK_MIPS, RES_REPLAY_IMAGE };
/* A resolve band of the ordered fallback's multisampled draws (drawOrdered). */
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

typedef struct {
    int32_t n, color;
    int32_t targetW, targetH;
    int32_t wideW, wideH;
    int32_t ditherX, ditherY; /* owned replay origin, in 1x target pixels */
    int32_t rasterScale; /* samples per native pixel in the COARSE shaders */
    int32_t wideSplit; /* height of the first wide image, in hi-res pixels */
    /* Read by the DEPTH builds only (hires.frag): the scene depth image's
     * pixel (0, 0) in the target and its size, hi-res pixels. */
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

enum { HI_OP_REPLICATE, HI_OP_LOAD, HI_OP_MASK, HI_OP_BLIT, HI_OP_BLUR, HI_OP_FILL, HI_OP_SUBTRACT, HI_OP_MOVE_UP, HI_OP_RESCALE };

/* What is waited for before something the device may use is replaced (vk.c deviceIdle). */
enum { DEVICE_IDLE_SUBMITTED, DEVICE_IDLE_FLUSH };

static const VkImageSubresourceRange colorRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
static const VkImageSubresourceLayers colorLayers = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};

/* ---- vk.c, for the others ---------------------------------------------------- */

extern GvkAutoTime autoTime;
/* A lost device (VK_ERROR_DEVICE_LOST) ends the game; any other failure of a
 * call that must succeed aborts (VK_CHECK). */
void deviceLost(void);
void vkFailed(VkResult r, const char* call, const char* file, int line);
void deviceIdle(int how);
/* Memory, buffers and images. */
uint32_t findMemory(uint32_t typeBits, VkMemoryPropertyFlags want, VkMemoryPropertyFlags fallback);
int tryHostBufferMemory(HostBuffer* b, VkDeviceSize size, VkBufferUsageFlags usage, int cached, int system);
void createHostBuffer(HostBuffer* b, VkDeviceSize size, VkBufferUsageFlags usage, int cached);
void destroyHostBuffer(HostBuffer* b);
void createImage16(VkImage* image, VkDeviceMemory* memory, VkImageUsageFlags usage, int w, int h);
int createImage32Memory(VkImage* image, VkDeviceMemory* memory, VkImageView* view, int w, int h, int system);
int createImage32(VkImage* image, VkDeviceMemory* memory, VkImageView* view, int w, int h);
int acquireImage32(VkImage* image, VkDeviceMemory* memory, VkImageView* view, int w, int h);
void destroyImage(VkImage* image, VkDeviceMemory* memory, VkImageView* view);
void copyImage(VkImage from, int fx, int fy, VkImage to, int tx, int ty, int w, int h);
void hiTwinRead(VRect r);
void hiTwinWrite(VRect r, int wide);
void hiTwinSceneBegin(void);
void hiTwinSceneEnd(int effects);
uint64_t gvkHiFrameSharing(int on, uint64_t* again);
int gvkHiFramesShared(void);
VkPipeline createPipeline(const uint32_t* vs, size_t vsSize, const uint32_t* fs, size_t fsSize, int draw,
                          VkFormat colorFormat);
VkShaderModule shaderModule(const uint32_t* code, size_t size);
VkShaderModule shaderModuleFor(const uint32_t* code, size_t size, int optional);
VkPipeline createHiPipelineDepth(const uint32_t* vs, size_t vsSize, const uint32_t* fs, size_t fsSize, int vertices,
                                 int depth);
VkPipeline createHiPipelineDepthPre(const uint32_t* vs, size_t vsSize, const uint32_t* fs, size_t fsSize,
                                    const uint32_t* preFs, size_t preFsSize, int vertices, int depth);
VkPipeline createHiPipelineNative(const uint32_t* vs, size_t vsSize, const uint32_t* fs, size_t fsSize, int vertices,
                                  int depth);
VkPipeline createHiPipelineNativePre(const uint32_t* vs, size_t vsSize, const uint32_t* fs, size_t fsSize,
                                     const uint32_t* preFs, size_t preFsSize, int vertices, int depth);
VkPipeline hiPipelineFor(VkPipeline pipeline);
void hiPipelineForget(VkPipeline pipeline);
int gvkHiPreShaderCount(void);
void gvkHiPreSetAsync(int async);
int gvkHiPrePending(void);
void gvkHiPreWait(void);
void writeMovieSet(FrameCtx* f);
/* Barriers. */
void fullBarrier(VkCommandBuffer cmd);
void rasterBarrier(VkCommandBuffer cmd);
void computeBarrier(VkCommandBuffer cmd);
void lightingPassBarrier(VkCommandBuffer cmd);
void hostReadBarrier(VkCommandBuffer cmd);
void imageBarrier(VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to,
                  VkPipelineStageFlags2 srcStage, VkAccessFlags2 srcAccess, VkPipelineStageFlags2 dstStage,
                  VkAccessFlags2 dstAccess);
void barrierIfNeeded(VkCommandBuffer cmd);
void toGeneral(VkCommandBuffer cmd, VkImage image);
/* XG_GPU_TIMING's passes. */
/* The other GPUs whose drivers this start left unloaded (vk.c driverNarrow, driverfilter.h); 0: every driver loaded. */
int gvkDriversDropped(void);

/* vk_pipelinecache.c: the one VkPipelineCache every pipeline is created through, and its file (the file's
 * layout and checks: pipelinecache.h). */
int closingDevice(void);
int gvkHiReady(void);       /* the hi-res copy has its pipelines, waiting for their build beside the start (vk.c) */
void backgroundTick(void);  /* each vblank's present (the game thread): that build's results taken (vk.c) */
void pipelineCachePreload(int headless); /* overlap file load & checksum with Vulkan instance/device setup */
void pipelineCachePreloadCancel(void);   /* drop an unused preload on early setup failure */
void pipelineCacheOpen(int headless);   /* once the device is there, before the first pipeline (none at a safe start) */
VkPipelineCache pipelineCacheUse(void); /* for a creation call (any thread); VK_NULL_HANDLE when there is none */
void pipelineCacheTick(void);           /* each vblank (the game thread): writes the file once new pipelines settle */
void pipelineCacheClose(int lost);      /* before the device goes: written if owed, then destroyed */
size_t pipelineCacheTaken(void);        /* the data this start took from the file, bytes (0: none) */
/* The cache file's path for this run into out ("": none: XG_VK_PIPELINE_CACHE=none, a headless run without one
 * named, no save folder). The safe start keeps its marker and record beside it. */
void pipelineCachePath(int headless, char* out, size_t size);

/* vk_safestart.c: the safe start (safestart.h), its marker for the length of the setup and its record. */
int safeStartBegin(int headless); /* the device chosen, before vkCreateDevice: this start's level, the marker up */
void safeStartPresented(void);    /* each picture (the game thread): the marker removed once setup is behind */
void safeStartEnd(void);          /* a start that ends without a crash (no device, a shutdown): the marker removed */
void safeStartLost(void);         /* the device lost (deviceLost, once): early in a start, the marker up again */
int safeStartPictures(void);      /* the pictures this start has presented (counted up to the early ones' end) */
void safeStartCrashTest(void);    /* XG_VK_CRASH_IN_SETUP (a test switch): a crash, as a driver's would be */
int gtStart(VkCommandBuffer cmd, int kind);
void gtStop(VkCommandBuffer cmd, int q);
void gtVBlank(uint32_t vblank);
/* The frame contexts: the one being recorded, its recording, its hand-over. */
FrameCtx* frame(void);
void waitFrame(FrameCtx* f);
VkCommandBuffer recording(void);
void endBatch(void);
void submitFrame(const VkSemaphore* wait, const VkSemaphore* signal);
void cpuResolveFlush(void);
extern size_t frameVertexBytes; /* a frame context's vertex room (gpuPackPrepare may give less) */
/* The hi-res copy's wide canvas. */
#define HI_TRIM_HEAP_PERCENT 70 /* device heap fill (percent of budget) from which the wide canvas is trimmed and captures stay out of device memory */
#define HI_TRIM_WINDOWS 10 /* about ten seconds of native vblanks */
void hiWideRows(int rows);
void hiWideReserve(VRect rect);
int hiWidePressure(int* percent);
void hiSpareAhead(int w, int h);
int hiWideToSystem(void);
int hiScratchFor(int w, int h);
void hiRecoverImages(void);
VkImage hiPreparedCapture(int columns); /* borrowed until the next preparation or take */
int takeSceneLayer(int w, int h, VkImage* image, VkDeviceMemory* memory, VkImageView* view);
int deviceHeapPercent(VkDeviceSize extra);
/* The pack images kept on the GPU: placed (an offset in words, or -1), their copies recorded. */
int64_t resPlace(const TextureSample* s, size_t pixels, int kind);
void resFlush(FrameCtx* f);
/* The copy's draws: the ordered fallback's passes, the tests that let a batch
 * skip the interlock, and the multisampled scene's. */
void drawOrdered(FrameCtx* f, const void* src, size_t stride, VkDeviceSize offset, uint32_t first, uint32_t count,
                 int scale, int raster, int w, int h, int kind, const void* constants, uint32_t constantBytes,
                 VkDescriptorSet targetSet, VkDescriptorSet depthSet, const int32_t* depth, const OrderedMsaaBand* aa);
/* A vertex's raster shift (HiVertex.rasterShift), in 1x pixels. */
static inline int rasterShiftX(const HiVertex* v) { return (int16_t)(v->rasterShift & 0xFFFFu); }
static inline int rasterShiftY(const HiVertex* v) { return (int16_t)(v->rasterShift >> 16); }
int hiViewportSize(int extent);
int hiWideRasterHeight(int n, int rows);
void hiBatchViewport(int wide, int wideH, int raster, int* w, int* h);
int hiTrianglesDisjoint(const HiVertex* a, const HiVertex* b);
/* The lists' direct passes for a run of a hi-res batch or of a replay where the device has them
 * (vk.direct.state > 0), the lists for the rest of it (vk.c). */
void hiDirectRun(FrameCtx* f, VkDescriptorSet target, VkDescriptorSet depthSet, int wide, const HiVertex* v,
                 VkDeviceSize at, uint32_t count, int tw, int th, int bw, int bh, const HiDrawConstants* c, int smooth);
int hiBatchDisjoint(const HiVertex* v, uint32_t count);
/* Exclusive vertex ends of consecutive disjoint rectangle layers. Returns
 * the number of layers, or zero if the entire run cannot be partitioned. */
#define HI_RECT_LAYERS 8
uint32_t hiRectLayers(const HiVertex* v, uint32_t count, uint32_t ends[HI_RECT_LAYERS]);
int hiSceneTriangle(const HiVertex* a);
int hiCoarseEnsure(void);
VkRect2D hiMsaaScissor(const HiVertex* vertices, uint32_t count, int raster, int w, int h);
VkPipeline hiMsaaPipeline(int samples, int depth, int coarse, int wide);
void hiMsaaDraw(VkCommandBuffer cmd, VkPipeline pipeline, VkDescriptorSet target, VkDescriptorSet depth, VkRect2D clip,
                HiDrawConstants* c, int samples, uint32_t first, uint32_t count);
void hiOrderedMsaaDraw(FrameCtx* f, const HiVertex* v, VkDeviceSize offset, uint32_t count, int w, int h, int wide,
                       VkDescriptorSet target, VkDescriptorSet depth, const HiDrawConstants* draw, VkPipeline pipeline,
                       int samples);
/* The ordered fallback's pipelines for a registered scene's batches. */
int orderedDepthMake(void);
/* First-person look's focus: FOCUS_SPAN x FOCUS_SPAN PS1 pixels round the view's
 * centre (vk.c focusHarvest, vk_scene.c sceneFocusRead). */
#define FOCUS_SPAN 9
/* The blur's layers' pixels per PS1 pixel at n copy pixels per PS1 pixel. */
int dofScale(int n);

/* ---- vk_present.c, for vk.c --------------------------------------------------- */

int presentNativeMailbox(void);
/* The window's surface into *surface; 0, with SDL's error, when the window has none now. */
int windowSurface(VkSurfaceKHR* surface);
/* The presentation worker's queued pictures: collected, waited for, stopped. */
void presentCollect(void);
void presentDrain(void);
void presentShutdown(void);
/* The swapchain and the present pass's own images. */
int createSwapchain(void);
void destroySwapchain(void);
void presentCopyShutdown(void);
int presentReleaseSpare(void);
void destroyDumpTarget(void);
void destroyRotation(void);
void destroyPicturePrepass(void);
/* The overlays (gpu.h GpuOverlay): given the device; ended before it. */
void overlaysReady(void);
void overlaysShutdown(void);
/* XG_PRESENT_TIMING_LOG: wanted and supported (createDevice enables the
 * extensions, then loads their entry points); the log closed at shutdown. */
extern int timingEnabled;
void presentTimingLoad(void);
void timingClose(void);

/* ---- vk_scene.c, for the others ------------------------------------------------ */

/* The scene's targets: the copy of VRAM, of the wide target, smooth motion's canvas. */
enum { SCENE_NARROW, SCENE_WIDE, SCENE_REPLAY, SCENE_TARGETS };
/* Its images and pipelines: made at the first scene (sceneMake; sceneMakeNow
 * at once, or on the build thread, collected by sceneBuildCollect), gone with
 * the device (sceneDestroy). */
int sceneMake(void);
int sceneMakeNow(int now);
void sceneMakeStartup(void);
int sceneBuildCollect(int wait);
int sceneCoarseEnsure(void);
int vkParallelPipelines(void);
void sceneDestroy(void);
int sceneDepthImage(int t, int w, int h);
int makeSceneLayer(int w, int h, int allowSystem, int releasePresent, VkImage* image, VkDeviceMemory* memory, VkImageView* view);
int sceneWorkImages(int w, int h, int releasePresent);
int sceneLightImages(int w, int h);
void gvkTrimHidden(void);
int gvkCompactPackCache(void); /* after draining, when a render target allocation failed */
void sceneSets(FrameCtx* f, int t);
void sceneLightSets(FrameCtx* f, int t);
void scenePlanesFlush(VkCommandBuffer cmd);
int lightNeedsBlock(const LightParams* p);
size_t lightBlockBytes(const LightParams* p);
/* The effects on a target's rectangle: recorded into cmd (...Record), or into
 * the frame context's recording. */
void sceneBlur(int primary, int x, int y, int w, int h, int second, int sx, int sy, int sw, int sh,
               int layerX, int layerY, int n, const DofParams* p);
void sceneBlurRecord(VkCommandBuffer cmd, FrameCtx* ctx, int primary, int x, int y, int w, int h, int second,
                     int sx, int sy, int sw, int sh, int layerX, int layerY, int n, const DofParams* p);
int32_t sceneLight(int primary, int x, int y, int w, int h, int second, int sx, int sy, int sw, int sh,
                   int layerX, int layerY, int n, const LightParams* p, float centerX, float centerY);
int32_t sceneLightRecord(VkCommandBuffer cmd, FrameCtx* ctx, int primary, int x, int y, int w, int h, int second,
                         int sx, int sy, int sw, int sh, int layerX, int layerY, int n, const LightParams* p,
                         float centerX, float centerY);
void sceneParticlesRecord(VkCommandBuffer cmd, FrameCtx* ctx, int primary, int x, int y, int w, int h, int second,
                          int sx, int sy, int sw, int sh, int layerX, int layerY, int n, const LightParams* p,
                          float centerX, float centerY, int32_t block, int brightness);
void sceneFilm(int primary, int x, int y, int w, int h, int second, int sx, int sy, int sw, int sh,
               int layerX, int layerY, int n, const LightParams* p);
void sceneFilmRecord(VkCommandBuffer cmd, FrameCtx* ctx, int primary, int x, int y, int w, int h, int second,
                     int sx, int sy, int sw, int sh, int layerX, int layerY, int n, const LightParams* p);
/* A painted view's scale on target t's frame, after its effects: `color` is
 * the target's image, and its depth is gone afterwards. */
void sceneCoverRecord(VkCommandBuffer cmd, FrameCtx* ctx, int t, VkImage color, int x, int y, int w, int h, int n,
                      const SceneCoverMap* m);

/* ---- vk_interpolation.c, for the others ------------------------------------------ */

/* Smooth motion's picture for the present pass (1: pc shows it). */
int interpolationRender(const GpuDisplay* d, double vblank, PresentConstants* pc, int sample);
/* The frame contexts' sets for the replay, written again after its images change. */
void interpolationSets(void);
void interpolationReleaseImages(void);

#if (defined(__GNUC__) || defined(__clang__)) && !defined(_WIN32)
#pragma GCC visibility pop
#endif

#endif /* PORT_GPU_VK_INTERNAL_H */
