/*
 * The Vulkan device's presentation (vk_internal.h): the swapchain, made again
 * when the window, the display or the surface changes; the presentation
 * worker, which acquires and presents the copy path's pictures off the game
 * thread; the present pass, which draws the display area into the window's
 * image with the display options, a shader preset or a movie pack's picture,
 * the overlays and pre-rotation; and host presentation, the pictures between
 * vblanks (smooth motion's) and their pacing.
 */

#include "vk_internal.h"
#include "split.h"
#include "system/env.h"

#if defined(__linux__) && !defined(__ANDROID__) && __has_include(<wayland-client.h>)
#include <dlfcn.h>
#include <wayland-client.h>
#endif
#ifdef __ANDROID__
#include <vulkan/vulkan_android.h>
/* The app's window (system/android.c), weak: the GPU tests built for a phone run without the app. */
struct ANativeWindow* androidWindowHold(void) __attribute__((weak));
void androidWindowRelease(struct ANativeWindow* window) __attribute__((weak));
#endif

#include "present.vert.spv.h"
#define presentVertSpv xgSpv_present_vert
#include "present.frag.spv.h"
#define presentFragSpv xgSpv_present_frag
#include "present_o0.frag.spv.h"
#include "present_picture.frag.spv.h"
#define presentPictureFragSpv xgSpv_present_picture_frag
#include "present_nearest.frag.spv.h"
#define presentNearestFragSpv xgSpv_present_nearest_frag
#include "rotate.frag.spv.h"
#define rotateFragSpv xgSpv_rotate_frag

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
int presentNativeMailbox(void) {
    return vk.swapchain && vk.presentMode == VK_PRESENT_MODE_MAILBOX_KHR && vk.swapchainImageCount <= 4 &&
           hostPresent.realtime && !hostPresent.active && !speedupEnabled();
}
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

/* The overlays drawn over the present pass (gpu.h GpuOverlay: the settings
 * menu, the extras; main.c adds them, the GPU tests none), in the order added.
 * Outside vk: a device made again keeps them. */
static const GpuOverlay* overlays[GPU_OVERLAYS];
static int overlayCount;

static GpuOverlayDevice overlayDevice(void);
void gpuOverlayAdd(const GpuOverlay* overlay) {
    for (int i = 0; i < overlayCount; i++) {
        if (overlays[i] == overlay) {
            return; /* main again (an Android activity started anew) */
        }
    }
    if (overlayCount == GPU_OVERLAYS) {
        gpuLog("vulkan: no room for another overlay");
        return;
    }
    overlays[overlayCount++] = overlay;
    GpuOverlayDevice dev = overlayDevice();
    if (overlay->ready != NULL && dev.device != NULL) {
        overlay->ready(&dev);
    }
}

/* The device just made: each overlay is given it. */
void overlaysReady(void) {
    GpuOverlayDevice dev = overlayDevice();
    for (int i = 0; i < overlayCount; i++) {
        if (overlays[i]->ready != NULL) overlays[i]->ready(&dev);
    }
}

/* Before the device goes: the last added first (the extras leave the menu's
 * ImGui context current for the menu's own end). */
void overlaysShutdown(void) {
    for (int i = overlayCount - 1; i >= 0; i--) {
        if (overlays[i]->shutdown != NULL) overlays[i]->shutdown();
    }
}

static void overlaysRecord(VkCommandBuffer cmd, int w, int h, VkFormat format, const int* movieRect) {
    for (int i = 0; i < overlayCount; i++) {
        if (overlays[i]->record != NULL) overlays[i]->record(cmd, w, h, (int)format, movieRect);
    }
}

static void overlaysRecordPicture(VkCommandBuffer cmd, int w, int h, VkFormat format) {
    for (int i = 0; i < overlayCount; i++) {
        if (overlays[i]->recordPicture != NULL) overlays[i]->recordPicture(cmd, w, h, (int)format);
    }
}

/* An overlay is open (the menu, the extras). */
static int overlayOpen(void) {
    for (int i = 0; i < overlayCount; i++) {
        if (overlays[i]->isOpen != NULL && overlays[i]->isOpen()) return 1;
    }
    return 0;
}

/* The device as the overlays take it. */
static GpuOverlayDevice overlayDevice(void) {
    return (GpuOverlayDevice){(void*)gvkCompatInstanceProcAddr(), vk.instance, vk.physical, vk.device, vk.queueFamily,
                              vk.queue};
}

/* port/src/system/battlespeed.c: this vblank's picture is withheld (a game
 * frame between two shown ones at 2x/4x battle speed; weak: GPU tests). */
extern int battleSpeedHidden(void) __attribute__((weak));
extern int pcGauntletClock(unsigned* vblanks, unsigned* best) __attribute__((weak));
extern int pcArenaBattleIntroHidden(void) __attribute__((weak));
extern int pcHeroMenuHidden(void) __attribute__((weak)); /* system/heromenu.c: the heroes' menu starts or ends */

/* Some programs link the presenter without the comparison view. */
extern SplitView splitView(void) __attribute__((weak));
extern int splitColumn(const int32_t dest[4], const int32_t clip[4], int targetW) __attribute__((weak));
extern int splitInputColumn(int column, const int32_t dest[4], int inputW) __attribute__((weak));
extern int splitThickness(int targetH) __attribute__((weak));

/* Optional presentation diagnostics. Queue acceptance alone does not
 * prove display progress. Record supported presentation-stage feedback and
 * sampled output hashes only when XG_PRESENT_TIMING_LOG names a file.
 * NO_HASH omits pixel readback. DISPLAY_ONLY also skips queue timing
 * when the display can report first-pixel times. */
int timingEnabled;
static int timingSamples;
#if defined(VK_EXT_present_timing) && defined(VK_KHR_present_id2)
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

void timingClose(void) {
    timingCollect();if(timingFile)fclose(timingFile);timingFile=NULL;
    timingEnabled=0;timingId=0;
}

/* createDevice, when it enabled the extensions (timingEnabled): their entry points. */
void presentTimingLoad(void) {
    timingCapabilities=(PFN_vkGetPhysicalDeviceSurfaceCapabilities2KHR)vkGetInstanceProcAddr(vk.instance,"vkGetPhysicalDeviceSurfaceCapabilities2KHR");
    timingDomains=(PFN_vkGetSwapchainTimeDomainPropertiesEXT)vkGetDeviceProcAddr(vk.device,"vkGetSwapchainTimeDomainPropertiesEXT");
    timingQueueSize=(PFN_vkSetSwapchainPresentTimingQueueSizeEXT)vkGetDeviceProcAddr(vk.device,"vkSetSwapchainPresentTimingQueueSizeEXT");
    timingPast=(PFN_vkGetPastPresentationTimingEXT)vkGetDeviceProcAddr(vk.device,"vkGetPastPresentationTimingEXT");
}

#else
static void timingCollect(void) {}
void timingClose(void) {}
static uint64_t timingNote(double vb,int kind) { (void)vb;(void)kind;return 0; }
static VkResult timingPresent(VkQueue queue,const VkPresentInfoKHR* info,uint64_t id) { (void)id;return vkQueuePresentKHR(queue,info); }
#endif

/* ---- swapchain ---------------------------------------------------------------- */

static void destroySwapchainViews(void) {
    memset(vk.slowReuse, 0, sizeof(vk.slowReuse));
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
    if(result==VK_ERROR_DEVICE_LOST)vkFailed(result,"vkQueuePresentKHR",__FILE__,__LINE__);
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
void presentCollect(void) {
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
void presentDrain(void) {
    if(!asyncPresent.thread)return;
    SDL_LockMutex(asyncPresent.lock);
    while(asyncPresent.done!=asyncPresent.queued)SDL_WaitCondition(asyncPresent.changed,asyncPresent.lock);
    SDL_UnlockMutex(asyncPresent.lock);presentCollect();
}
/* A native frame can keep its picture if the FIFO worker is about to
 * return a buffer. Bound the wait so a blocked compositor cannot stop play. */
static int presentWaitForCopy(void) {
    if (!asyncPresent.thread) return 0;
    SDL_LockMutex(asyncPresent.lock);
    if (asyncPresent.collected == asyncPresent.done && asyncPresent.done < asyncPresent.queued)
        SDL_WaitConditionTimeout(asyncPresent.changed, asyncPresent.lock, 8);
    int ready = asyncPresent.collected < asyncPresent.done;
    SDL_UnlockMutex(asyncPresent.lock);
    if (ready) presentCollect();
    return ready;
}

static int presentEnqueue(uint64_t timing,PresentCopy* copy) {
    /* Eligibility is fixed once the frame has reserved its copy slot. */
    if(!copy || asyncPresent.disabled)return 0;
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
void presentShutdown(void) {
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
typedef struct {
    int32_t quarter;
    float whiteLevel;
    float highlightRange;
    int32_t pq;
} OutputConstants;

static void recordOutputPass(VkCommandBuffer cmd, VkImageView target, VkDescriptorSet source,
                             VkPipeline pipeline, int w, int h, const OutputConstants* output);

struct PresentCopy {
    VkImage image;VkDeviceMemory memory;VkImageView view;
    VkSemaphore acquired, rendered;VkCommandBuffer cmd;VkFence fence;
    int w,h,submitted;VkFormat format;uint64_t ticket;HostBuffer samples;size_t sampleBytes;
    int system, compactHdr;
    VkCommandBuffer hdrCmd;
    VkDescriptorSet hdrSource;
    OutputConstants hdr;
};
#define PRESENT_COPY_SLOTS 4
static struct {
    VkCommandPool pool, hdrPool;
    PresentCopy slots[PRESENT_COPY_SLOTS];
    int disabled, limit;
    uint64_t slowAcquireNs;
    uint64_t residencyRetryNs;
    uint64_t budgetCheckNs;
    int budgetLimited;
    int fifoFallback;
} copyPresent;
static int presentCopyAvailable(void) {
    return vk.copyPresent && vk.presentQueue && !asyncPresent.disabled && vk.swapchain && vk.surface && !vk.surfaceLost &&
        hostPresent.realtime && !copyPresent.disabled;
}
static uint64_t radeonFifoLimitNs(void) {
    if (!vk.radeonFifoCopy || !vk.window || (displayLockFifo != NULL && displayLockFifo())) return 0;
    SDL_WindowFlags flags = SDL_GetWindowFlags(vk.window);
    if (flags & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN | SDL_WINDOW_OCCLUDED)) return 0;
    if (flags & SDL_WINDOW_FULLSCREEN) return UINT64_C(50000000);
    /* In a composited window the RX 550 can block a 1 ms acquire for
     * 20-49 ms repeatedly before the first 50 ms stall. Allow a full
     * 50 Hz refresh, then count these misses too (xg-438gj). */
    return vk.radeonFifoWindowed ? UINT64_C(20000000) : 0;
}
static void resetFifoFallback(void) {
    copyPresent.slowAcquireNs = 0;
    copyPresent.fifoFallback = 0;
}
static void observeFifoAcquire(uint64_t start, uint64_t end, uint64_t limitNs, VkResult result, uint32_t vblank) {
    if (copyPresent.fifoFallback || end - start <= limitNs ||
        (result != VK_SUCCESS && result != VK_TIMEOUT)) return;
    if (copyPresent.slowAcquireNs && end - copyPresent.slowAcquireNs <= UINT64_C(2500000000)) {
        copyPresent.fifoFallback = 1;
        gpuLog("vulkan: vb %u: Windows Radeon FIFO: using buffered presentation after repeated slow acquires", vblank);
    }
    copyPresent.slowAcquireNs = end;
}
static int bufferedPresentation(void) {
    /* Showing the two copies together pauses smoothing without changing the swapchain. */
    return vk.copyPresent && vk.presentQueue && hostPresent.realtime && speedupEnabled() &&
        interpolationSetting() && !interpolationStandsAside() && presentationRate()>0 &&
        !asyncPresent.disabled && !copyPresent.disabled;
}
static int presentCopyReady(const PresentCopy* p) {
    return (!p->ticket || asyncPresent.collected >= p->ticket) &&
        (!p->submitted || vkGetFenceStatus(vk.device, p->fence) == VK_SUCCESS);
}

static int compactHdrPresentation(void);

static int hdr10Format(VkFormat format) {
    return format == VK_FORMAT_A2B10G10R10_UNORM_PACK32 || format == VK_FORMAT_A2R10G10B10_UNORM_PACK32;
}

/* Let the scene take the spare pictures' memory while the budget is
 * tight, without touching queued work. A compact picture uses 4 bytes per pixel. */
static int presentCopyBudget(int limit) {
    if (limit <= 2 || !vk.hdrActive || !vk.memoryBudget) return limit;
    uint64_t now = SDL_GetTicksNS();
    if (now >= copyPresent.budgetCheckNs) {
        unsigned pixelBytes = compactHdrPresentation() || hdr10Format(vk.swapchainFormat) ? 4 : 8;
        VkDeviceSize onePicture = (VkDeviceSize)vk.swapchainExtent.width * vk.swapchainExtent.height * pixelBytes;
        copyPresent.budgetCheckNs = now + UINT64_C(1000000000);
        int fill = deviceHeapPercent(onePicture);
        if (fill > 0) copyPresent.budgetLimited = fill >= (copyPresent.budgetLimited ? 85 : 95);
    }
    if (!copyPresent.budgetLimited) return limit;
    for (int i = 2; i < PRESENT_COPY_SLOTS; i++) {
        PresentCopy* p = &copyPresent.slots[i];
        if (!p->image || !presentCopyReady(p)) continue;
        destroyImage(&p->image, &p->memory, &p->view);
        destroyHostBuffer(&p->samples);
        p->sampleBytes = 0;
        p->system = p->submitted = 0;
    }
    return 2;
}

static PresentCopy* presentCopySlot(int limit) {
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
    limit = presentCopyBudget(limit);
    if (copyPresent.limit && copyPresent.limit < limit) limit = copyPresent.limit;
    PresentCopy* fallback = NULL;
    for(unsigned i=0;i<(unsigned)limit;i++) {
        PresentCopy* p=&copyPresent.slots[i];
        if (!presentCopyReady(p)) continue;
        p->submitted=0;
        if (p->system) {
            if (!fallback) fallback = p;
            continue;
        }
        return p;
    }
    return fallback;
}
static void destroyRotationTarget(void);

static int compactHdrPresentation(void) {
    return vk.hdrActive && vk.graphicsPresentQueue && !envFlag("XG_VK_NO_COMPACT_HDR");
}

/* Scene targets reuse their storage throughout the frame. Let them
 * allocate before rebuilding a redundant buffered picture. */
int presentReleaseSpare(void) {
    if (!vk.copyPresent || !compactHdrPresentation()) return 0;
    int keep = vk.rotImage || copyPresent.slots[2].image ? 2 : 1;
    if (keep == 1 && !copyPresent.slots[1].image) return 0;
    deviceIdle(DEVICE_IDLE_FLUSH);
    destroyRotationTarget();
    for (int i = keep; i < PRESENT_COPY_SLOTS; i++) {
        PresentCopy *slot = &copyPresent.slots[i];
        destroyImage(&slot->image, &slot->memory, &slot->view);
        destroyHostBuffer(&slot->samples);
        slot->sampleBytes = 0;
        slot->system = slot->submitted = 0;
    }
    copyPresent.budgetLimited = 1;
    copyPresent.budgetCheckNs = SDL_GetTicksNS() + UINT64_C(5000000000);
    gpuLog("vulkan: released spare HDR pictures for scene rendering");
    return 1;
}

static int presentCopyImage(PresentCopy* p,int w,int h) {
    int compact = compactHdrPresentation();
    VkFormat format = compact ? vk.presentFormat : vk.swapchainFormat;
    int matching = p->image && p->w == w && p->h == h && p->format == format && p->compactHdr == compact &&
                   !(compact && p->samples.buffer && !vk.timingSwapchainReadback);
    if (matching) {
        if (!p->system) return 1;
        uint64_t now = SDL_GetTicksNS();
        if (now < copyPresent.residencyRetryNs) return 1;
        copyPresent.residencyRetryNs = now + UINT64_C(5000000000);
    } else {
        destroyImage(&p->image, &p->memory, &p->view);
    }
    VkImage target = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView targetView = VK_NULL_HANDLE;
    int system = 0;
    VkImageCreateInfo image={.sType=VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,.imageType=VK_IMAGE_TYPE_2D,
        .format=format,.extent={w,h,1},.mipLevels=1,.arrayLayers=1,.samples=VK_SAMPLE_COUNT_1_BIT,
        .tiling=VK_IMAGE_TILING_OPTIMAL,
        .usage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
        .sharingMode=VK_SHARING_MODE_EXCLUSIVE,.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED};
    uint32_t families[2]={vk.queueFamily,vk.copyFamily};
    if (compact) {
        image.usage |= VK_IMAGE_USAGE_SAMPLED_BIT;
    } else if(vk.queueFamily!=vk.copyFamily) {
        image.sharingMode=VK_SHARING_MODE_CONCURRENT;image.queueFamilyIndexCount=2;image.pQueueFamilyIndices=families;
    }
    VkResult result = vkCreateImage(vk.device, &image, NULL, &target);
    if (result != VK_SUCCESS) goto failed;
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(vk.device, target, &req);
    VkMemoryAllocateInfo alloc={.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,.allocationSize=req.size,
        .memoryTypeIndex=findMemory(req.memoryTypeBits,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,0)};
    result = vkAllocateMemory(vk.device, &alloc, NULL, &memory);
    if (result == VK_ERROR_OUT_OF_DEVICE_MEMORY && !matching && p - copyPresent.slots < 2) {
        /* Keep two slots so the next picture can render while the worker
         * copies the previous one. Larger pools use device-local memory. */
        for (uint32_t i = 0; i < vk.memProps.memoryTypeCount; i++) {
            if (!(req.memoryTypeBits & (1u << i)) ||
                (vk.memProps.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) continue;
            alloc.memoryTypeIndex = i;
            result = vkAllocateMemory(vk.device, &alloc, NULL, &memory);
            if (result == VK_SUCCESS) {
                system = 1;
                copyPresent.residencyRetryNs = SDL_GetTicksNS() + UINT64_C(5000000000);
                gpuLog("vulkan: buffering final picture %td in system memory", p - copyPresent.slots + 1);
                break;
            }
        }
    }
    if (result != VK_SUCCESS) goto failed;
    result = vkBindImageMemory(vk.device, target, memory, 0);
    if (result != VK_SUCCESS) goto failed;
    VkImageViewCreateInfo view={.sType=VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,.image=target,
        .viewType=VK_IMAGE_VIEW_TYPE_2D,.format=format,.subresourceRange=colorRange};
    result = vkCreateImageView(vk.device, &view, NULL, &targetView);
    if (result != VK_SUCCESS) goto failed;
    destroyImage(&p->image, &p->memory, &p->view);
    p->image = target;
    p->memory = memory;
    p->view = targetView;
    p->system = system;
    if (compact) {
        if (!copyPresent.hdrPool) {
            VkCommandPoolCreateInfo create = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, .queueFamilyIndex = vk.queueFamily};
            VK_CHECK(vkCreateCommandPool(vk.device, &create, NULL, &copyPresent.hdrPool));
            VkCommandBuffer commands[PRESENT_COPY_SLOTS];
            VkCommandBufferAllocateInfo alloc = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                .commandPool = copyPresent.hdrPool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
                .commandBufferCount = PRESENT_COPY_SLOTS};
            VK_CHECK(vkAllocateCommandBuffers(vk.device, &alloc, commands));
            for (unsigned i = 0; i < PRESENT_COPY_SLOTS; i++) copyPresent.slots[i].hdrCmd = commands[i];
        }
        if (!p->hdrSource) {
            VkDescriptorSetAllocateInfo alloc = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
                .descriptorPool = vk.rotPool, .descriptorSetCount = 1, .pSetLayouts = &vk.rotSetLayout};
            VK_CHECK(vkAllocateDescriptorSets(vk.device, &alloc, &p->hdrSource));
        }
        VkDescriptorImageInfo source = {vk.rotSampler, p->view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet write = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet = p->hdrSource, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .pImageInfo = &source};
        vkUpdateDescriptorSets(vk.device, 1, &write, 0, NULL);
    }
    if (matching) {
        /* This successful move need not delay recovery of the other slot.
         * The periodic budget check controls the extra slots separately. */
        copyPresent.residencyRetryNs = 0;
        copyPresent.limit = 0;
        gpuLog("vulkan: final picture %td returned to device memory", p - copyPresent.slots + 1);
        return 1;
    }
    p->w=w;p->h=h;p->format=format;
    p->compactHdr = compact;
    destroyHostBuffer(&p->samples);p->sampleBytes=0;
    if (timingEnabled && timingSamples && (!compact || vk.timingSwapchainReadback)) {
        const size_t texelBytes = vk.swapchainFormat == VK_FORMAT_R16G16B16A16_SFLOAT ? 8 : 4;
        p->sampleBytes=(size_t)w*16*(h<2?h:2)*texelBytes;
        tryHostBufferMemory(&p->samples, p->sampleBytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, 1, 1);
    }
    return 1;
failed:
    destroyImage(&target, &memory, &targetView);
    if (matching) return 1;
    int prefix=(int)(p-copyPresent.slots);
    if(prefix>0 && copyPresent.slots[0].image && copyPresent.slots[0].w==w && copyPresent.slots[0].h==h &&
        copyPresent.slots[0].format==format) {
        copyPresent.limit=prefix;
        gpuWarnOnce("present-copy-limit","vulkan: using %d buffered pictures under graphics-memory pressure",prefix);
        return -1;
    }
    /* No picture of this size fits. Retire the old pool before taking the
     * direct path; disabled buffering must not retain its device images.
     * The open recording has not drawn into them (a picture's copy is
     * recorded and submitted by its own presentPicture). */
    deviceIdle(DEVICE_IDLE_SUBMITTED);
    for(unsigned i=0;i<PRESENT_COPY_SLOTS;i++) {
        PresentCopy* slot=&copyPresent.slots[i];destroyImage(&slot->image,&slot->memory,&slot->view);
        destroyHostBuffer(&slot->samples);slot->sampleBytes=0;
    }
    copyPresent.disabled=1;
    gpuWarnOnce("present-copy-memory", "vulkan: final-picture buffering unavailable (%dx%d, format %d, result %d); using direct presentation",
                w, h, (int)format, (int)result);
    return 0;
}
static void presentCopySubmit(PresentCopy* p,uint32_t index) {
    VkCommandBuffer cmd = p->compactHdr ? p->hdrCmd : p->cmd;
    VkQueue queue = p->compactHdr ? vk.presentQueue : vk.copyQueue;
    VK_CHECK(vkResetCommandBuffer(cmd,0));
    VkCommandBufferBeginInfo begin={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    VK_CHECK(vkBeginCommandBuffer(cmd,&begin));
    if (p->compactHdr) {
        imageBarrier(cmd, vk.swapchainImages[index], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                     VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                     VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
        recordOutputPass(cmd, vk.swapchainViews[index], p->hdrSource, vk.hdrPipeline, p->w, p->h, &p->hdr);
        imageBarrier(cmd, vk.swapchainImages[index], VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                     p->samples.buffer ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL : VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                     VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                     p->samples.buffer ? VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT : VK_PIPELINE_STAGE_2_NONE,
                     p->samples.buffer ? VK_ACCESS_2_TRANSFER_READ_BIT : 0);
    } else {
        imageBarrier(cmd,vk.swapchainImages[index],VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,0,VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,VK_ACCESS_2_TRANSFER_WRITE_BIT);
        VkImageCopy region={.srcSubresource=colorLayers,.dstSubresource=colorLayers,.extent={p->w,p->h,1}};
        vkCmdCopyImage(cmd,p->image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,vk.swapchainImages[index],
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&region);
        imageBarrier(cmd,vk.swapchainImages[index],VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
            VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,VK_ACCESS_2_TRANSFER_WRITE_BIT,VK_PIPELINE_STAGE_2_NONE,0);
    }
    if(p->samples.buffer) {
        VkBufferImageCopy regions[16];int rows=p->h<2?p->h:2;
        VkDeviceSize stripBytes = p->sampleBytes / 16;
        for(int i=0;i<16;i++)regions[i]=(VkBufferImageCopy){.bufferOffset=(VkDeviceSize)i*stripBytes,
            .imageSubresource=colorLayers,.imageOffset={0,(p->h-rows)*(i+1)/17,0},.imageExtent={p->w,rows,1}};
        VkImage sampled = p->compactHdr ? vk.swapchainImages[index] : p->image;
        vkCmdCopyImageToBuffer(cmd, sampled, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, p->samples.buffer, 16, regions);
        if (p->compactHdr) {
            imageBarrier(cmd, sampled, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                         VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_2_NONE, 0);
        }
        hostReadBarrier(cmd);
    }
    VK_CHECK(vkEndCommandBuffer(cmd));VK_CHECK(vkResetFences(vk.device,1,&p->fence));
    VkSemaphore waits[2]={p->acquired,p->rendered};
    VkPipelineStageFlags stages[2] = {VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT};
    if (p->compactHdr) {
        stages[0] = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        stages[1] |= VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    }
    VkSubmitInfo submit={.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,.waitSemaphoreCount=2,.pWaitSemaphores=waits,
        .pWaitDstStageMask=stages,.commandBufferCount=1,.pCommandBuffers=&cmd,
        .signalSemaphoreCount=1,.pSignalSemaphores=&vk.presented[index]};
    VK_CHECK(vkQueueSubmit(queue,1,&submit,p->fence));p->submitted=1;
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
        VkPresentInfoKHR info={.sType=VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,.waitSemaphoreCount=1,
            .pWaitSemaphores=&vk.presented[*index],.swapchainCount=1,.pSwapchains=&swapchain,.pImageIndices=index};
        VkResult result=timingPresent(vk.presentQueue,&info,timing);
#if defined(VK_EXT_present_timing) && defined(VK_KHR_present_id2)
        if(timing && p->samples.map) {
            uint64_t hash=UINT64_C(14695981039346656037);
            for(size_t i=0;i<p->sampleBytes;i++){hash^=p->samples.map[i];hash*=UINT64_C(1099511628211);}
            __atomic_store_n(&timingMeta[timing%4096].hash,hash,__ATOMIC_RELEASE);
        }
#endif
        return result==VK_SUCCESS && r==VK_SUBOPTIMAL_KHR?r:result;
    }
    VK_CHECK(vkResetFences(vk.device,1,&p->fence));
    VkPipelineStageFlags stage=VK_PIPELINE_STAGE_TRANSFER_BIT;
    VkSubmitInfo wait={.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,.waitSemaphoreCount=1,.pWaitSemaphores=&p->rendered,.pWaitDstStageMask=&stage};
    VkResult consume=vkQueueSubmit(p->compactHdr ? vk.presentQueue : vk.copyQueue, 1, &wait, p->fence);
    return consume==VK_SUCCESS?r:consume;
}
void presentCopyShutdown(void) {
    for(unsigned i=0;i<PRESENT_COPY_SLOTS;i++) {
        PresentCopy* p=&copyPresent.slots[i];destroyImage(&p->image,&p->memory,&p->view);destroyHostBuffer(&p->samples);
        if(p->fence)vkDestroyFence(vk.device,p->fence,NULL);
        if(p->acquired)vkDestroySemaphore(vk.device,p->acquired,NULL);
        if(p->rendered)vkDestroySemaphore(vk.device,p->rendered,NULL);
    }
    if(copyPresent.hdrPool)vkDestroyCommandPool(vk.device,copyPresent.hdrPool,NULL);
    if(copyPresent.pool)vkDestroyCommandPool(vk.device,copyPresent.pool,NULL);
    memset(&copyPresent,0,sizeof(copyPresent));
}

#if defined(WL_MARSHAL_FLAG_DESTROY) && defined(RTLD_NOLOAD)
/* A Wayland compositor that stops dispatching also stops releasing images.
 * Recreating the swapchain then blocks in Mesa's Wayland roundtrip, taking
 * the game clock and audio with it. Ask for a reply on SDL's normal event
 * queue first. SDL pumps that queue on this same thread. Leave dispatch
 * to SDL and keep trying to acquire an image every frame. */
static struct {
    void* library;
    struct wl_proxy* callback;
    __typeof__(&wl_proxy_destroy) destroy;
    uint64_t started;
    int replied;
} ping;

static void cancelPing(void) {
    if (!ping.library) return;
    if (ping.callback) ping.destroy(ping.callback);
    dlclose(ping.library);
    memset(&ping, 0, sizeof ping);
}

static void pingDone(void* data, struct wl_callback* callback, uint32_t serial) {
    (void)data; (void)callback; (void)serial;
    ping.replied = 1;
}

static int compositorBusy(void) {
    if (!vk.mesaUhd770 || vk.lastAcquire != VK_TIMEOUT || !vk.swapchain || vk.swapchainStale) return 0;
    if (ping.callback) {
        /* A busy compositor took almost 19 s to resume. Still allow a
         * recovery if the client event queue itself stops dispatching. */
        return !ping.replied && SDL_GetTicksNS() - ping.started < 30 * SDL_NS_PER_SECOND;
    }
    struct wl_proxy* display = SDL_GetPointerProperty(SDL_GetWindowProperties(vk.window),
                                                     SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, NULL);
    if (!display) return 0;
    /* Reuse the client SDL loaded. No new runtime dependency for X11. */
    ping.library = dlopen("libwayland-client.so.0", RTLD_LAZY | RTLD_NOLOAD);
    if (!ping.library) return 0;
    __typeof__(&wl_proxy_marshal_flags) send = dlsym(ping.library, "wl_proxy_marshal_flags");
    __typeof__(&wl_proxy_add_listener) listen = dlsym(ping.library, "wl_proxy_add_listener");
    __typeof__(&wl_proxy_get_version) version = dlsym(ping.library, "wl_proxy_get_version");
    ping.destroy = dlsym(ping.library, "wl_proxy_destroy");
    const struct wl_interface* iface = dlsym(ping.library, "wl_callback_interface");
    if (!send || !listen || !version || !ping.destroy || !iface) return 0;
    static const struct wl_callback_listener listener = {pingDone};
    ping.callback = send(display, WL_DISPLAY_SYNC, iface, version(display), 0, NULL);
    if (!ping.callback || listen(ping.callback, (void (**)(void))&listener, NULL)) return 0;
    ping.started = SDL_GetTicksNS();
    if (presentLogging()) gpuLog("vulkan: checking compositor before swapchain recovery");
    return 1;
}
#else
static void cancelPing(void) {}
static int compositorBusy(void) { return 0; }
#endif

void destroySwapchain(void) {
    cancelPing();
    resetFifoFallback();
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
    /* From inside the present pass too (acquireImage): the open recording
     * has not drawn into the swapchain's images yet. */
    deviceIdle(DEVICE_IDLE_SUBMITTED);
    destroySwapchain();
    if (vk.surface != VK_NULL_HANDLE) {
        vkDestroySurfaceKHR(vk.instance, vk.surface, NULL);
        vk.surface = VK_NULL_HANDLE;
    }
    vk.surfaceLost = 1;
    vk.swapchainRetryNs = SDL_GetTicksNS() + 250000000ull;
}

/* On Android the port makes the surface itself: the activity's own thread destroys the window's whenever something
 * covers the app, and SDL (3.4.22) reads the window without its lock, so the driver could be given one just freed.
 * That crashed a first start as its folder picker closed (xg-w7pfw). The window is held for the call here, and the
 * surface then holds it. One made of a window that was going away is lost at its first use, and made again. */
int windowSurface(VkSurfaceKHR* surface) {
#ifdef __ANDROID__
    PFN_vkCreateAndroidSurfaceKHR create =
        (PFN_vkCreateAndroidSurfaceKHR)vkGetInstanceProcAddr(vk.instance, "vkCreateAndroidSurfaceKHR");
    struct ANativeWindow* window = create != NULL && androidWindowHold ? androidWindowHold() : NULL;
    if (window == NULL) {
        SDL_SetError(create != NULL ? "something covers the app" : "no vkCreateAndroidSurfaceKHR");
        return 0;
    }
    VkAndroidSurfaceCreateInfoKHR info = {VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR, .window = window};
    VkResult r = create(vk.instance, &info, NULL, surface);
    androidWindowRelease(window);
    if (r != VK_SUCCESS) SDL_SetError("vkCreateAndroidSurfaceKHR: %s (%d)", resultName(r), (int)r);
    return r == VK_SUCCESS;
#else
    return SDL_Vulkan_CreateSurface(vk.window, vk.instance, NULL, surface);
#endif
}

static int remakeSurface(void) {
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkBool32 ok = VK_FALSE;
    if (!windowSurface(&surface)) {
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

static VkPipeline tryPresentPipeline(VkFormat format, int unoptimised, VkResult* result) {
    Making before = makingBegin(VK_FAIL_PRESENT, 1);
    const uint32_t* frag = unoptimised ? xgSpv_present_o0_frag : presentFragSpv;
    size_t fragSize = unoptimised ? sizeof(xgSpv_present_o0_frag) : sizeof(presentFragSpv);
    VkPipeline pipeline = createPipeline(presentVertSpv, sizeof(presentVertSpv), frag, fragSize, 0, format);
    *result = makingRefused();
    makingEnd(before);
    return pipeline;
}

/* Some drivers refuse the optimised presentation shader. Retry the same
 * source without SPIR-V optimisation before giving up on the display. */
static VkPipeline createPresentPipeline(VkFormat format, int capture) {
    int unoptimised = vk.presentUnoptimised || envFlag("XG_VK_PRESENT_O0");
    VkResult refused;
    VkPipeline pipeline = tryPresentPipeline(format, unoptimised, &refused);
    if (pipeline == VK_NULL_HANDLE && !unoptimised) {
        gpuLog("vulkan: presentation pipeline failed (%d); trying the unoptimised shader", (int)refused);
        unoptimised = 1;
        pipeline = tryPresentPipeline(format, unoptimised, &refused);
    }
    /* A capture can retry smaller. It must not change the live display's shader choice. */
    if (capture) return pipeline;
    if (pipeline == VK_NULL_HANDLE) setupFatal("the presentation pipeline", refused);
    if (unoptimised && !vk.presentUnoptimised) {
        vk.presentUnoptimised = 1;
        gpuLog("vulkan: using the unoptimised presentation shader");
    }
    return pipeline;
}

int createSwapchain(void) {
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
    VkSurfaceFormatKHR scRgb = {0};
    VkSurfaceFormatKHR hdr10 = {0};
    for (uint32_t i = 0; i < n; i++) {
        if (formats[i].format == VK_FORMAT_R16G16B16A16_SFLOAT &&
            formats[i].colorSpace == VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT) {
            scRgb = formats[i];
        }
        if (hdr10.format == VK_FORMAT_UNDEFINED && formats[i].colorSpace == VK_COLOR_SPACE_HDR10_ST2084_EXT &&
            hdr10Format(formats[i].format)) {
            hdr10 = formats[i];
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
    vk.hdrFormatAvailable = scRgb.format != VK_FORMAT_UNDEFINED || hdr10.format != VK_FORMAT_UNDEFINED;
    int hdr = vk.hdrFormatAvailable && vk.hdrRequested && vk.hdrDisplayReady && !vk.hdrRejected;
    /* At 4K an scRGB swapchain image occupies about 63 MiB. Prefer
     * the advertised packed HDR10 format for large outputs so the
     * active render targets can stay resident in device memory. */
    VkDeviceSize scRgbPictureBytes = (VkDeviceSize)extent.width * extent.height * 8;
    int preferHdr10 = hdr10.format != VK_FORMAT_UNDEFINED &&
                      (scRgb.format == VK_FORMAT_UNDEFINED || scRgbPictureBytes >= (32u << 20));
    VkSurfaceFormatKHR format = hdr ? (preferHdr10 ? hdr10 : scRgb) : sdr;
    VkSurfaceFormatKHR otherHdr = preferHdr10 ? scRgb : hdr10;

    uint32_t images = caps.minImageCount + 1;
    if (images < 3) {
        images = 3;
    }
    if (caps.maxImageCount != 0 && images > caps.maxImageCount) {
        images = caps.maxImageCount;
    }
    /* A buffered 60 Hz HDR picture already waits in the worker's smaller
     * composition target. Under pressure keep only the surface's minimum
     * number of float swapchain images so the renderer can stay resident. */
    VkDeviceSize hdrPictureBytes = preferHdr10 ? scRgbPictureBytes / 2 : scRgbPictureBytes;
    VkDeviceSize sceneReserve = (512u << 20) + hdrPictureBytes * images;
    if (hdr && vk.graphicsPresentQueue && !vk.rotate && (caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT) &&
        interpolationSetting() && presentationRate() == 60 && hdrPictureBytes >= (32u << 20) &&
        caps.minImageCount < images) {
        int projected = deviceHeapPercent(sceneReserve);
        if (projected >= 80) {
            images = caps.minImageCount;
            gpuLog("vulkan: retaining %u HDR swapchain images under graphics-memory pressure", images);
        }
    }
    VkSwapchainCreateInfoKHR si = {.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    si.surface = vk.surface;
    int displayOnly = timingEnabled && envFlag("XG_PRESENT_TIMING_DISPLAY_ONLY");
#if defined(VK_EXT_present_timing) && defined(VK_KHR_present_id2)
    if(timingEnabled) {
        VkSurfaceCapabilitiesPresentId2KHR idCaps={.sType=VK_STRUCTURE_TYPE_SURFACE_CAPABILITIES_PRESENT_ID_2_KHR};
        VkPresentTimingSurfaceCapabilitiesEXT tc={.sType=VK_STRUCTURE_TYPE_PRESENT_TIMING_SURFACE_CAPABILITIES_EXT,.pNext=&idCaps};
        VkSurfaceCapabilities2KHR caps2={.sType=VK_STRUCTURE_TYPE_SURFACE_CAPABILITIES_2_KHR,.pNext=&tc};
        VkPhysicalDeviceSurfaceInfo2KHR surface={.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SURFACE_INFO_2_KHR,.surface=vk.surface};
        if(timingCapabilities(vk.physical,&surface,&caps2)==VK_SUCCESS && tc.presentTimingSupported && idCaps.presentId2Supported) {
            timingStages=tc.presentStageQueries&(VK_PRESENT_STAGE_QUEUE_OPERATIONS_END_BIT_EXT|VK_PRESENT_STAGE_IMAGE_FIRST_PIXEL_OUT_BIT_EXT);
            /* On Mesa, asking for the queue timestamp can add a command
             * buffer and a second Xe submission to every presentation. */
            if (displayOnly && (timingStages & VK_PRESENT_STAGE_IMAGE_FIRST_PIXEL_OUT_BIT_EXT))
                timingStages = VK_PRESENT_STAGE_IMAGE_FIRST_PIXEL_OUT_BIT_EXT;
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
    timingSamples = timingEnabled && !displayOnly && !envFlag("XG_PRESENT_TIMING_NO_HASH");
    vk.timingSwapchainReadback = timingSamples && (caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    if (vk.timingSwapchainReadback) si.imageUsage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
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
    /* Wayland may still hold a displayed image when all three frame
     * contexts have pictures to submit. Give Mailbox one spare without
     * extending the acquire deadline or adding another frame in flight. */
    if (vk.mailboxSpare && !hdr && si.presentMode == VK_PRESENT_MODE_MAILBOX_KHR &&
        images == 3 && (!caps.maxImageCount || caps.maxImageCount >= 4)) {
        const char* driver = SDL_GetCurrentVideoDriver();
        if (driver && !SDL_strcmp(driver, "wayland")) {
            int fill = deviceHeapPercent((VkDeviceSize)extent.width * extent.height * 4 * 4);
            if (fill >= 0 && fill < HI_TRIM_HEAP_PERCENT) si.minImageCount = 4;
        }
    }
    vk.bufferedMode=bufferedPresentation();
    si.clipped = VK_TRUE;
    si.oldSwapchain = vk.swapchain;
    VkSwapchainKHR swapchain;
    VkResult r = vkCreateSwapchainKHR(vk.device, &si, NULL, &swapchain);
    destroySwapchain();
    if (si.minImageCount > images && r != VK_SUCCESS &&
        r != VK_ERROR_SURFACE_LOST_KHR && r != VK_ERROR_DEVICE_LOST) {
        si.minImageCount = images;
        si.oldSwapchain = VK_NULL_HANDLE;
        r = vkCreateSwapchainKHR(vk.device, &si, NULL, &swapchain);
    }
    if (hdr && otherHdr.format != VK_FORMAT_UNDEFINED && r != VK_SUCCESS &&
        r != VK_ERROR_SURFACE_LOST_KHR && r != VK_ERROR_DEVICE_LOST) {
        gpuWarnOnce("alternate hdr swapchain", "vulkan: HDR swapchain rejected (%d); trying the other HDR format", (int)r);
        format = otherHdr;
        si.imageFormat = format.format;
        si.imageColorSpace = format.colorSpace;
        si.oldSwapchain = VK_NULL_HANDLE;
        r = vkCreateSwapchainKHR(vk.device, &si, NULL, &swapchain);
    }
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
#if defined(VK_EXT_present_timing) && defined(VK_KHR_present_id2)
    if(timingEnabled) {
        VkTimeDomainKHR domains[16];uint64_t ids[16];VkSwapchainTimeDomainPropertiesEXT td={.sType=VK_STRUCTURE_TYPE_SWAPCHAIN_TIME_DOMAIN_PROPERTIES_EXT,
            .timeDomainCount=16,.pTimeDomains=domains,.pTimeDomainIds=ids};
        VkResult tr=timingDomains(vk.device,swapchain,&td,NULL);
        if(tr==VK_SUCCESS && td.timeDomainCount && timingQueueSize(vk.device,swapchain,256)==VK_SUCCESS) {
            timingDomain=ids[0];for(unsigned i=0;i<td.timeDomainCount;i++)if(domains[i]==VK_TIME_DOMAIN_CLOCK_MONOTONIC_KHR)timingDomain=ids[i];
            if(!timingFile)timingFile=fopen(envText("XG_PRESENT_TIMING_LOG"),"w");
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
        vk.presentPipeline = createPresentPipeline(composeFormat, 0);
        vk.presentFormat = composeFormat;
    }
    vk.swapchainFormat = format.format;
    if (hdr) gpuLog("vulkan: HDR output (%s), paper white %.1f nits, display peak %.1f nits, highlights %d%%",
                    format.colorSpace == VK_COLOR_SPACE_HDR10_ST2084_EXT ? "HDR10 PQ" : "linear scRGB",
                    hdrGameWhite() * 80.0f, vk.hdrWhiteLevel * vk.hdrHeadroom * 80.0f, gpuHdrHighlightStrength());
    else if (gpuHdrRequested()) gpuLog("vulkan: HDR requested; using SDR output");
    else if (vk.hdrActive) gpuLog("vulkan: SDR output");
    vk.hdrActive = hdr;
    vk.swapchainStale = 0;
    if (vk.rotate || hdr) {
        int compact = hdr && vk.copyPresent && compactHdrPresentation();
        ensureRotation(compact ? 0 : vk.rotate & 1 ? (int)extent.height : (int)extent.width,
                       compact ? 0 : vk.rotate & 1 ? (int)extent.width : (int)extent.height, composeFormat);
        if (hdr) ensureHdrPipeline();
    }
    return 1;
}

static void recreateSwapchain(void) {
    /* Before the present pass is recorded (acquireImage, presentPicture): the
     * open recording uses none of the swapchain's images or pipelines. */
    deviceIdle(DEVICE_IDLE_SUBMITTED);
    if (vk.surface == VK_NULL_HANDLE && (!vk.surfaceLost || !remakeSurface())) {
        return;
    }
    createSwapchain();
}

/* How long vblank may wait for a swapchain image (XG_VK_ACQUIRE_US, default
 * 1 ms). Not zero: with a zero timeout Wayland drivers never read the
 * compositor's buffer releases, and every image stays busy. */
static uint64_t acquireTimeout(void) {
    return (uint64_t)envInt("XG_VK_ACQUIRE_US", 1000) * 1000;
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
static void checkSwapchain(void) {
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(vk.window, &w, &h);
    if (w != vk.windowW || h != vk.windowH) {
        vk.windowW = w;
        vk.windowH = h;
        vk.swapchainStale = 1;
    }
    /* A failed rebuild can leave the stale flag set. Only a live swapchain
     * needs immediate replacement. With none, wait out the retry delay. */
    if (vk.swapchain != VK_NULL_HANDLE ? vk.swapchainStale : SDL_GetTicksNS() >= vk.swapchainRetryNs) {
        recreateSwapchain();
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
static int acquireImage(VkSemaphore acquired, uint32_t* index, uint32_t vblank, uint64_t fifoLimitNs) {
    /* The swapchain needs host synchronisation: a copy job still on the
     * present worker (copy slots busy, Speedup just turned off) owns it
     * until done. This picture's present then also stays on this thread. */
    presentDrain();
    vk.lastAcquire = PRESENT_NOT_TRIED;
    vk.acquireMs = 0;
    if (vk.surface == VK_NULL_HANDLE && !vk.surfaceLost) {
        return 0;
    }
    checkSwapchain();
    if (vk.swapchain == VK_NULL_HANDLE) {
        return 0;
    }
    if (vk.testLeakAt != 0 && vblank >= vk.testLeakAt) {
        vk.testLeakAt = vk.testLeakEvery != 0 ? vblank + vk.testLeakEvery : 0;
        testLeakImages(vblank);
    }
    uint64_t t0 = SDL_GetTicksNS();
    VkResult r = vkAcquireNextImageKHR(vk.device, vk.swapchain, acquireTimeout(), acquired, VK_NULL_HANDLE, index);
    uint64_t acquiredAt = SDL_GetTicksNS();
    vk.acquireMs = (double)(acquiredAt - t0) * 1e-6;
    if (fifoLimitNs && vk.presentMode == VK_PRESENT_MODE_FIFO_KHR && vk.copyPresent)
        observeFifoAcquire(t0, acquiredAt, fifoLimitNs, r, vblank);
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
    case VK_ERROR_DEVICE_LOST:
        vkFailed(r, "vkAcquireNextImageKHR", __FILE__, __LINE__);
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
        if (vk.noPicture) cancelPing();
        vk.noPicture = 0;
        vk.stallLimit = vk.stallBase;
        return;
    }
    if (vk.window == NULL || (vk.surface == VK_NULL_HANDLE && !vk.surfaceLost) ||
        (SDL_GetWindowFlags(vk.window) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN | SDL_WINDOW_OCCLUDED))) {
        cancelPing();
        vk.noPicture = 0; /* nobody can see it: nothing is wrong */
        return;
    }
    vk.noPicture++;
    if (vk.noPicture < vk.stallLimit || compositorBusy()) return;
    cancelPing();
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
    /* With no swapchain there are no presentation jobs to drain. Keep the
     * retry deadline unless the guard replaces the surface itself. */
    if (vk.swapchain != VK_NULL_HANDLE) {
        deviceIdle(DEVICE_IDLE_SUBMITTED); /* after the vblank's submission: nothing is open */
        vk.swapchainRetryNs = 0;
    }
    if (surface) {
        destroySwapchain();
        vkDestroySurfaceKHR(vk.instance, vk.surface, NULL);
        vk.surface = VK_NULL_HANDLE;
        vk.surfaceLost = 1;
        vk.swapchainRetryNs = 0;
    } else {
        vk.swapchainStale = 1;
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

void destroyDumpTarget(void) {
    destroyImage(&vk.dumpImage, &vk.dumpMemory, &vk.dumpView);
    destroyHostBuffer(&vk.dumpBuffer);
}

static int ensureDumpTarget(int w, int h) {
    VkFormat format = vk.presentFormat != VK_FORMAT_UNDEFINED ? vk.presentFormat : VK_FORMAT_R8G8B8A8_UNORM;
    if (vk.dumpImage != VK_NULL_HANDLE && vk.dumpW == w && vk.dumpH == h && vk.dumpFormat == format) {
        return 1;
    }
    if (vk.dumpImage != VK_NULL_HANDLE) {
        /* Inside the present pass too: its dump pass comes after this. */
        deviceIdle(DEVICE_IDLE_SUBMITTED);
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
    if (vkCreateImage(vk.device, &ii, NULL, &vk.dumpImage) != VK_SUCCESS) {
        vk.dumpImage = VK_NULL_HANDLE;
        goto failed;
    }
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(vk.device, vk.dumpImage, &req);
    VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = findMemory(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0);
    VkResult result = vkAllocateMemory(vk.device, &ai, NULL, &vk.dumpMemory);
    for (uint32_t i = 0; result == VK_ERROR_OUT_OF_DEVICE_MEMORY && i < vk.memProps.memoryTypeCount; i++) {
        if (!(req.memoryTypeBits & (1u << i)) ||
            (vk.memProps.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) continue;
        ai.memoryTypeIndex = i;
        result = vkAllocateMemory(vk.device, &ai, NULL, &vk.dumpMemory);
    }
    if (result != VK_SUCCESS) {
        vk.dumpMemory = VK_NULL_HANDLE;
        goto failed;
    }
    if (vkBindImageMemory(vk.device, vk.dumpImage, vk.dumpMemory, 0) != VK_SUCCESS) goto failed;
    VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = vk.dumpImage;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = format;
    vi.subresourceRange = colorRange;
    if (vkCreateImageView(vk.device, &vi, NULL, &vk.dumpView) != VK_SUCCESS) {
        vk.dumpView = VK_NULL_HANDLE;
        goto failed;
    }
    if (!tryHostBufferMemory(&vk.dumpBuffer, (VkDeviceSize)w * h * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, 1, 1))
        goto failed;
    if (vk.dumpPipeline == VK_NULL_HANDLE) {
        vk.dumpPipeline = createPresentPipeline(format, 1);
        if (!vk.dumpPipeline) goto failed;
    }
    vk.dumpW = w;
    vk.dumpH = h;
    return 1;
failed:
    destroyDumpTarget();
    gpuWarnOnce("capture-memory", "vulkan: no memory for a %dx%d image capture", w, h);
    return 0;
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
    if (!enabled || !vk.hiN || !pc->enabled || pc->rgb24 || pc->fill || pc->osd[2] || pc->hdrHighlights || pc->tv != 0 ||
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

typedef struct {
    PresentConstants old;
    int column;
} SplitPicture;

/* Draw the same display from VRAM over the left side. The first draw may
 * have used the nearest pipeline and its lookup tables. */
static void recordSplit(VkCommandBuffer cmd, VkPipeline pipeline, VkRect2D target, const SplitPicture* split) {
    int column = split->column;
    int w = (int)target.extent.width;
    if (column < 0 || column >= w) return;
    if (column > 0) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        bindPresentSets(cmd, frame());
        VkRect2D left = target;
        left.extent.width = (uint32_t)column;
        vkCmdSetScissor(cmd, 0, 1, &left);
        vkCmdPushConstants(cmd, vk.pipelineLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(split->old), &split->old);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        vkCmdSetScissor(cmd, 0, 1, &target);
    }
    int width = splitThickness((int)target.extent.height);
    VkClearAttachment white = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .clearValue.color.float32 = {1, 1, 1, 1}};
    VkClearRect line = {.rect = target, .layerCount = 1};
    line.rect.offset.x = column;
    line.rect.extent.width = (uint32_t)(width < w - column ? width : w - column);
    vkCmdClearAttachments(cmd, 1, &white, 1, &line);
}

/* The present pass into a w x h target, the settings menu over it. With a
 * shader preset (chain) its last pass draws the picture instead, and the
 * present pass only the note, over black, inside the note's rectangle. */
static void recordPresentPass(VkCommandBuffer cmd, VkImageView view, VkPipeline pipeline, VkFormat format, int w,
                              int h, const PresentConstants* pc, const SplitPicture* split, int chain, int overlays) {
    PresentConstants mapped;
    VkRect2D pictureRect;
    /* A capture already has a pipeline. Avoid setting up another just for the optional fast path. */
    VkPipeline nearest = chain || !overlays ? VK_NULL_HANDLE
                                           : prepareNearestPresent(frame(), format, w, h, pc, &mapped, &pictureRect);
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
    if (split && !chain) recordSplit(cmd, pipeline, scissor, split);
    if (overlays) overlaysRecord(cmd, w, h, format, pc->rgb24 && pc->enabled ? pc->dest : NULL);
    else overlaysRecordPicture(cmd, w, h, format);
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

void destroyRotation(void) {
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
        VkDescriptorPoolSize ps = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, PRESENT_COPY_SLOTS + 1};
        VkDescriptorPoolCreateInfo dpi = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        dpi.maxSets = PRESENT_COPY_SLOTS + 1;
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
    if (w == 0 || h == 0) {
        destroyRotationTarget();
        return;
    }
    if (vk.rotImage != VK_NULL_HANDLE && vk.rotW == w && vk.rotH == h && vk.rotFormat == format) return;
    if (vk.rotImage != VK_NULL_HANDLE) {
        /* Inside the present pass too: the turn is drawn after this. */
        deviceIdle(DEVICE_IDLE_SUBMITTED);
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
    if (vk.hdrPipeline != VK_NULL_HANDLE) {
        if (vk.hdrPipelineFormat == vk.swapchainFormat) return;
        vkDestroyPipeline(vk.device, vk.hdrPipeline, NULL);
    }
    VkPipelineLayout keep = vk.pipelineLayout;
    vk.pipelineLayout = vk.rotLayout;
    vk.hdrPipeline = createPipeline(presentVertSpv, sizeof(presentVertSpv), rotateFragSpv, sizeof(rotateFragSpv), 0,
                                    vk.swapchainFormat);
    vk.hdrPipelineFormat = vk.swapchainFormat;
    vk.pipelineLayout = keep;
}

/* The rotation image, ready for the present pass (its last picture already read). */
static void rotationTargetBarrier(VkCommandBuffer cmd) {
    imageBarrier(cmd, vk.rotImage, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                 VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                 VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
}

static OutputConstants outputConstants(int hdr, int highlights) {
    OutputConstants output = {vk.rotate, hdr ? hdrGameWhite() : 0.0f, 0.0f,
                              hdr && hdr10Format(vk.swapchainFormat)};
    if (highlights) {
        float ratio = vk.hdrWhiteLevel * vk.hdrHeadroom / output.whiteLevel;
        output.highlightRange = (fminf(ratio, 4.0f) - 1.0f) * (gpuHdrHighlightStrength() / 100.0f);
    }
    return output;
}

static void recordOutputPass(VkCommandBuffer cmd, VkImageView target, VkDescriptorSet source,
                             VkPipeline pipeline, int tw, int th, const OutputConstants* output) {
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
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vk.rotLayout, 0, 1, &source, 0, NULL);
    VkViewport viewport = {0.0f, 0.0f, (float)tw, (float)th, 0.0f, 1.0f};
    VkRect2D scissor = {{0, 0}, {(uint32_t)tw, (uint32_t)th}};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
    vkCmdPushConstants(cmd, vk.rotLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(*output), output);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdEndRendering(cmd);
}

/* Final presentation, after overlays and shaders have been composed in SDR.
 *
 * The full barrier first (xg-1r9s4): the image barrier below is all the
 * specification asks for, but on the Pixel 10 Pro XL's PowerVR DXT-48-1536
 * (December 2026 driver) the present pass and this pass then sometimes took
 * each other's render area whenever upscaled tile-image passes had run before
 * them in the frame: a third of the frames at 4x showed only the picture's
 * first 1080 columns (the swapchain image's width), the rest black, or this
 * pass wrote only the swapchain image's first 1080 rows. A barrier over all
 * stages ends it (0 of about 480 recorded frames); one with the raster stages
 * only does not. It is one barrier per presented frame, measured at 4x as no
 * more late frames. Every device takes it: a tiler that starts a pass's
 * geometry early is not PowerVR's alone, and nothing it orders changes a
 * pixel. */
static void recordOutput(VkCommandBuffer cmd, VkImageView target, int tw, int th, int hdr, int highlights) {
    fullBarrier(cmd);
    imageBarrier(cmd, vk.rotImage, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                 VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                 VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    OutputConstants output = outputConstants(hdr, highlights);
    recordOutputPass(cmd, target, vk.rotSet, hdr ? vk.hdrPipeline : vk.rotPipeline, tw, th, &output);
}

/* XG_DUMP_PRESENT: the same pass into the dump image, copied out for the host; w x h the
 * player's view (the dump image is that turned, with pre-rotation). */
static void recordDumpPass(VkCommandBuffer cmd, const PresentConstants* pc, const SplitPicture* split,
                           int chain, int w, int h, int rotated, int overlays) {
    imageBarrier(cmd, vk.dumpImage, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                 VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                 VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    int q = gtStart(cmd, GT_PRESENT); /* timed too: headless runs have only this one */
    if (rotated) {
        ensureRotation(w, h, vk.dumpFormat);
        rotationTargetBarrier(cmd);
        recordPresentPass(cmd, vk.rotView, vk.dumpPipeline, vk.dumpFormat, w, h, pc, split, chain, overlays);
        recordOutput(cmd, vk.dumpView, vk.dumpW, vk.dumpH, 0, 0);
    } else {
        recordPresentPass(cmd, vk.dumpView, vk.dumpPipeline, vk.dumpFormat, vk.dumpW, vk.dumpH, pc, split, chain, overlays);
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

static int widePictureCurrent(void) {
    const WideView* view = wideCurrentView();
    return vk.widePictureReady && vk.widePictureN == vk.hiN && view->wide && view->y == WIDE_VIEW_Y;
}

static void selectEnhancedPicture(PresentConstants* pc) {
    if (!vk.hiN || pc->rgb24) return;
    if (pc->src == 1 && widePictureCurrent()) {
        vk.pictureOverride = vk.widePictureSet;
        pc->src = 5;
        pc->disp[0] = pc->disp[1] = 0;
    } else if (pc->src == 0 || (pc->src == 1 && pc->disp[0] + pc->disp[2] <= vk.hiWideW &&
                                pc->disp[1] + pc->disp[3] <= vk.hiWideH)) {
        if (pc->src == 0 && pc->disp[2] > 0 && pc->disp[3] > 0)
            hiTwinRead((VRect){pc->disp[0], pc->disp[1], pc->disp[0] + pc->disp[2] - 1, pc->disp[1] + pc->disp[3] - 1});
        pc->src += 2;
        if (pc->src == 3) {
            pc->wideSize[0] = vk.hiWideW * vk.hiN;
            pc->wideSize[1] = vk.hiWideH * vk.hiN;
        }
    } else {
        return;
    }
    for (int i = 0; i < 4; i++) pc->disp[i] *= vk.hiN;
}

/* The picture pc says, w x h, in the game's 15-bit texture format. The
 * small target deliberately stays in player orientation. */
static int capture15(PresentConstants* pc, uint16_t* pixels, int w, int h, int overlays) {
    cpuResolveFlush();
    vramFlushCpuWrites((VRect){0,0,VRAM_W-1,VRAM_H-1});
    endBatch();
    if (!ensureDumpTarget(w, h)) return 0;
    VkCommandBuffer cmd = recording();
    FrameCtx* f = frame();
    VkDescriptorSet picture = vk.pictureOverride;
    selectEnhancedPicture(pc);
    pc->osd[2] = 0;
    pc->filterMode = PRESENT_FILTER_NEAREST;
    barrierIfNeeded(cmd);
    recordDumpPass(cmd, pc, NULL, 0, w, h, 0, overlays);
    vk.pictureOverride = picture;
    submitFrame(NULL, NULL);
    waitFrame(f);
    const uint8_t* rgba = dumpPixels();
    for (int i = 0; i < w * h; i++, rgba += 4) {
        pixels[i] = 0x8000 | (rgba[0] >> 3) | ((rgba[1] >> 3) << 5) | ((rgba[2] >> 3) << 10);
    }
    return 1;
}

/* A finished ImGui frame, including its backdrop. */
int gvkCaptureMenu15(const GpuDisplay* d, uint16_t* pixels, int w, int h) {
    if (vk.device == VK_NULL_HANDLE || !overlayOpen()) return 0;
    PresentConstants pc;
    presentConstants(d, w, h, &pc, NULL, 0);
    return capture15(&pc, pixels, w, h, 1);
}

/* The game's picture on its own over the whole target, whatever the window
 * makes of it: the lines the display has, with the side columns of a wide view. */
int gvkCaptureGame15(const GpuDisplay* d, uint16_t* pixels, int w, int h) {
    if (vk.device == VK_NULL_HANDLE || !d->enabled || d->w <= 0 || d->h <= 0) return 0;
    const WideView* v = wideCurrentView();
    PresentConstants pc = {.enabled = 1, .rgb24 = d->rgb24, .picture = -1, .codes = -1};
    pc.src = v->wide != 0;
    pc.disp[0] = v->wide ? v->x : d->x;
    pc.disp[1] = v->wide ? v->y + v->top : d->y;
    pc.disp[2] = v->wide ? v->w : d->w;
    pc.disp[3] = v->wide ? v->h - v->top - v->bottom : d->h;
    pc.dest[2] = pc.clip[2] = w;
    pc.dest[3] = pc.clip[3] = h;
    return capture15(&pc, pixels, w, h, 0);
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
        VkFormat fmt = vk.vram32 ? VK_FORMAT_R32_UINT : VK_FORMAT_R16_UINT;
        createImage16(&prepass.image, &prepass.memory, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, PICTURE_TARGET_W,
                      PICTURE_TARGET_H);
        VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = prepass.image;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = fmt;
        vi.subresourceRange = colorRange;
        VK_CHECK(vkCreateImageView(vk.device, &vi, NULL, &prepass.view));
        prepass.pipeline = createPipeline(presentVertSpv, sizeof(presentVertSpv), presentPictureFragSpv,
                                          sizeof(presentPictureFragSpv), 0, fmt);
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

void destroyPicturePrepass(void) {
    if (prepass.pipeline != VK_NULL_HANDLE) {
        vkDestroyPipeline(vk.device, prepass.pipeline, NULL);
        vkDestroyImageView(vk.device, prepass.view, NULL);
        vkDestroyImage(vk.device, prepass.image, NULL);
        vkFreeMemory(vk.device, prepass.memory, NULL);
    }
    memset(&prepass, 0, sizeof(prepass));
}

static void chainLayout(PresentConstants* pc, int w, int h) {
    pc->dest[0] = pc->dest[1] = pc->clip[0] = pc->clip[1] = 0;
    pc->dest[2] = pc->clip[2] = w;
    pc->dest[3] = pc->clip[3] = h;
    pc->osd[2] = 0;
    pc->fill = 0;
    pc->picture = pc->codes = -1;
}

/* The shader chain's input: the picture as present.frag shows it, 1:1 at its
 * own size (the hi-res copy's, the wide picture's), no filter, no note. A
 * preset set to the PS1's resolution (present_shader_native, xg-6hu2) takes
 * the same picture averaged down to nativeW x nativeH, the size it has at 1x:
 * what an emulator core hands its presets, which CRT presets count their
 * scanlines and detect interlacing by. Movies are not reduced. */
static int recordChainPicture(VkCommandBuffer cmd, const PresentConstants* pc, const SplitPicture* split,
                              int nativeW, int nativeH, int again) {
    int pw = pc->disp[2], ph = pc->disp[3];
    int reduce = shaderChainWantsNative() && !pc->rgb24 && pc->src != 4 && nativeW > 0 && nativeH > 0 &&
                 (pw > nativeW || ph > nativeH);
    if (reduce) {
        pw = nativeW;
        ph = nativeH;
    }
    VkImageView view = shaderChainBegin(cmd, pw, ph, pc->dest[2], pc->dest[3], again);
    if (view == VK_NULL_HANDLE) {
        return 0;
    }
    if (vk.chainPicturePipeline == VK_NULL_HANDLE) {
        vk.chainPicturePipeline = createPresentPipeline(VK_FORMAT_R8G8B8A8_UNORM, 0);
    }
    PresentConstants q = *pc;
    chainLayout(&q, pw, ph);
    q.filterMode = reduce ? PRESENT_FILTER_SHARP : PRESENT_FILTER_NEAREST; /* sharp: each pixel the average of what it covers */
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
    if (split) {
        /* One input, so even the divider goes through the preset. */
        SplitPicture input = *split;
        input.column = splitInputColumn(split->column, pc->dest, pw);
        chainLayout(&input.old, pw, ph);
        recordSplit(cmd, vk.chainPicturePipeline, scissor, &input);
    }
    vkCmdEndRendering(cmd);
    shaderChainRun(cmd, vk.cur);
    gtStop(cmd, timing);
    return 1;
}

/* This context's image for a picture of the host's (set 1), w x h: its earlier work is done (its fence), so the image is
 * free. 0: no memory for it. */
static int hostPictureImage(VkCommandBuffer cmd, FrameCtx* f, int w, int h) {
    if (f->movieW == w && f->movieH == h) return 1;
    destroyImage(&f->movieImage, &f->movieMemory, &f->movieView);
    f->movieW = f->movieH = 0;
    f->movieId = 0;
    int made = createImage32(&f->movieImage, &f->movieMemory, &f->movieView, w, h);
    writeMovieSet(f);
    if (!made) return 0;
    toGeneral(cmd, f->movieImage);
    f->movieW = w;
    f->movieH = h;
    return 1;
}

static void hostPictureFree(FrameCtx* f) {
    destroyImage(&f->movieImage, &f->movieMemory, &f->movieView);
    destroyHostBuffer(&f->movieStaging);
    f->movieStagingBytes = 0;
    f->movieW = f->movieH = 0;
    f->movieId = 0;
    writeMovieSet(f);
}

/* The bytes its pixels go through; NULL: no memory for them, and the frame shows the game's own. */
static uint8_t* hostPictureBytes(FrameCtx* f) {
    size_t bytes = (size_t)f->movieW * f->movieH * 4;
    if (f->movieStagingBytes < bytes) {
        destroyHostBuffer(&f->movieStaging);
        f->movieStagingBytes = 0;
        if (!tryHostBufferMemory(&f->movieStaging, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, 0, 0)) {
            gpuWarnOnce("movie-staging", "vulkan: no memory for a %dx%d picture's upload; frame skipped", f->movieW, f->movieH);
            return NULL;
        }
        f->movieStagingBytes = bytes;
    }
    f->movieId = 0;
    return f->movieStaging.map;
}

static void hostPictureUpload(VkCommandBuffer cmd, FrameCtx* f, uint64_t id) {
    VkBufferImageCopy c = {0};
    c.imageSubresource = (VkImageSubresourceLayers){VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    c.imageExtent = (VkExtent3D){(uint32_t)f->movieW, (uint32_t)f->movieH, 1};
    vkCmdCopyBufferToImage(cmd, f->movieStaging.buffer, f->movieImage, VK_IMAGE_LAYOUT_GENERAL, 1, &c);
    imageBarrier(cmd, f->movieImage, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                 VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                 VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT);
    f->movieId = id;
}

/* A movie pack's picture (moviepack.c) for a 24-bit display: uploaded into
 * this context's image when it is another one, and the present constants
 * switched to it (src 4: disp is then in the picture's pixels, scaled as the
 * movie frame is, its origin where the frame sits in the display area; the
 * rest of the area shows black). Nearest becomes linear: the picture is not
 * the game's pixels. 1 when it shows. */
static int moviePicture(VkCommandBuffer cmd, FrameCtx* f, const GpuDisplay* d, uint32_t vblank, PresentConstants* pc) {
    MoviePicture m;
    if (!pc->rgb24 || pc->src != 0 || !pc->enabled) return 0;
    int show = moviePackPicture(d->x, d->y, d->w, d->h, vblank, &m);
    /* During the disc seek, use each idle frame context once. Make the
     * allocation and first write before the movie's first display deadline.
     * The game keeps showing its own display until the STR buffer flips. */
    if (!show && (!moviePackOpeningPicture(&m) || (f->movieW == m.w && f->movieH == m.h))) return 0;
    if (!hostPictureImage(cmd, f, m.w, m.h)) return 0;
    if (f->movieId != m.id) {
        uint8_t* bytes = hostPictureBytes(f);
        if (bytes == NULL || !moviePackCopy(m.id, bytes, (size_t)m.w * 4)) return 0;
        hostPictureUpload(cmd, f, m.id);
    }
    if (!show) return 0;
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

/* A menu's copy of the game's picture with something in it changed (displayread.h), in the place of the picture it was
 * read from: src 5, as the wide display strip, so that all that follows treats it as the game's own. */
static const DisplayPicture* menuPicture;
static int menuPictureMissed;
#define MENU_PICTURE ((uint64_t)1 << 63) /* its number in movieId, which no movie's has */

void gvkMenuPicture(const DisplayPicture* picture) {
    menuPicture = picture;
}

int gvkMenuPictureMissed(void) {
    const int missed = menuPictureMissed;
    menuPictureMissed = 0;
    return missed;
}

static void menuPictureUse(VkCommandBuffer cmd, FrameCtx* f, PresentConstants* pc) {
    const DisplayPicture* p = menuPicture;
    if (p == NULL) {
        if (f->movieId & MENU_PICTURE) hostPictureFree(f); /* the last one: as large as the larger copy's picture */
        return;
    }
    menuPictureMissed = 1;
    if (!pc->enabled || pc->rgb24 || p->w != pc->disp[2] || p->h != pc->disp[3] ||
        !hostPictureImage(cmd, f, p->w, p->h)) return;
    const uint64_t id = MENU_PICTURE | p->id;
    if (f->movieId != id) {
        uint8_t* bytes = hostPictureBytes(f);
        if (bytes == NULL) return;
        memcpy(bytes, p->px, (size_t)p->w * p->h * 4);
        hostPictureUpload(cmd, f, id);
    }
    menuPictureMissed = 0;
    vk.pictureOverride = VK_NULL_HANDLE; /* set 1 is this context's again */
    pc->src = 5;
    pc->disp[0] = pc->disp[1] = 0;
}

static int preparePicture(VkCommandBuffer cmd, FrameCtx* f, PresentConstants* pc, SplitPicture* split,
                          int nativeW, int nativeH, int again) {
    /* TV colour's matrices (tvcolor.h) ride there too: present.frag applies
     * them where it draws the picture, a shader preset's input included.
     * Zero means off. Leave the first 16 bytes free if TV colour comes
     * first, so even an unused matrix address stays inside the buffer. */
    float tvBlock[TV_COLOR_WORDS];
    size_t tvAt = f->spanUsed ? f->spanUsed : 16;
    if (presentTvColor(tvBlock) && tvAt + sizeof(tvBlock) <= SPAN_BYTES) {
        memcpy(f->spans.map + tvAt, tvBlock, sizeof(tvBlock));
        pc->tv = (int32_t)(tvAt / 4);
        f->spanUsed = tvAt + ((sizeof(tvBlock) + 15) & ~(size_t)15);
    }
    if (split) {
        split->old.tv = pc->tv;
        split->old.osdBase = pc->osdBase;
        split->old.osd[2] = pc->osd[2];
    }

    barrierIfNeeded(cmd);
    int useChain = pc->src == 4 ? shaderChainUseReplacement() : shaderChainUse(pc->rgb24);
    int chain = useChain && recordChainPicture(cmd, pc, split, nativeW, nativeH, again);
    if (!chain) {
        /* A photo can be the first enlargement. Filter inline if the display hasn't made the prepass. */
        if (again && !prepass.pipeline) pc->picture = pc->codes = -1;
        else recordPicturePrepass(cmd, f, pc);
    }
    return chain;
}

/* The game's own frame, even when the screen shows one between two.
 * No swapchain image is acquired, no overlay drawn (only its recordPicture)
 * and no preset advanced. */
uint8_t* gvkPictureTake(const GpuDisplay* d, uint32_t vblank, int times, int* w, int* h) {
    *w = *h = 0;
    if (!vk.device || !d->enabled || d->w <= 0 || d->h <= 0) return NULL;
    int width = 960, height = 720;
    if (vk.swapchain) {
        width = (int)(vk.rotate & 1 ? vk.swapchainExtent.height : vk.swapchainExtent.width);
        height = (int)(vk.rotate & 1 ? vk.swapchainExtent.width : vk.swapchainExtent.height);
    } else if (vk.window) {
        SDL_GetWindowSizeInPixels(vk.window, &width, &height);
    }
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(vk.physical, &props);
    VkPhysicalDeviceLimits* l = &props.limits;
    int maxW = (int)SDL_min(l->maxImageDimension2D, SDL_min(l->maxFramebufferWidth, l->maxViewportDimensions[0]));
    int maxH = (int)SDL_min(l->maxImageDimension2D, SDL_min(l->maxFramebufferHeight, l->maxViewportDimensions[1]));
    /* A preset keeps history images at the window's size. */
    MoviePicture m;
    int replacement = d->rgb24 && moviePackPicture(d->x, d->y, d->w, d->h, vblank, &m);
    int preset = replacement ? shaderChainUseReplacement() : shaderChainUse(d->rgb24);
    if (preset) {
        times = 1;
        /* Before starting the preset or allocating the target, its first input may also need a pipeline. */
        if (!vk.chainPicturePipeline) {
            vk.chainPicturePipeline = createPresentPipeline(VK_FORMAT_R8G8B8A8_UNORM, 1);
            if (!vk.chainPicturePipeline) return NULL;
        }
    }
    cpuResolveFlush();
    vramFlushCpuWrites((VRect){0,0,VRAM_W-1,VRAM_H-1});
    const WideView* v = wideCurrentView();
    if (v->wide && !widePictureCurrent()) hiWideRows(v->y + v->h);
    endBatch();
    PresentConstants pc;
    int size[2], maxPixels = 64000000;
    uint8_t* rgb = NULL;
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (!presentPictureLayout(d, width, height, times, maxW, maxH, maxPixels, &pc, size)) return NULL;
        rgb = malloc((size_t)size[0] * size[1] * 3);
        if (rgb && ensureDumpTarget(size[0], size[1])) break;
        free(rgb);
        rgb = NULL;
        if (preset) return NULL;
        /* Halve the fitted target too. Otherwise a large request can hit
         * the same limit and ask for the same allocation twice. */
        if (times > 1) times /= 2;
        else { width /= 2; height /= 2; }
        maxW /= 2;
        maxH /= 2;
        maxPixels /= 4;
    }
    if (!rgb) return NULL;
    VkDescriptorSet picture = vk.pictureOverride;
    vk.pictureOverride = VK_NULL_HANDLE;
    VkCommandBuffer cmd = recording();
    FrameCtx* f = frame();
    int nativeW = pc.disp[2], nativeH = pc.disp[3];
    selectEnhancedPicture(&pc);
    moviePicture(cmd, f, d, vblank, &pc);
    int chain = preparePicture(cmd, f, &pc, NULL, nativeW, nativeH, 1);
    recordDumpPass(cmd, &pc, NULL, chain, size[0], size[1], 0, 0);
    vk.needBarrier = 1;
    vk.pictureOverride = picture;
    f->autoRecorded = 0; /* This submission's time includes the extra draw and readback. */
    submitFrame(NULL, NULL);
    waitFrame(f);
    const uint8_t* rgba = dumpPixels();
    for (int i = 0; i < size[0] * size[1]; ++i) memcpy(rgb + 3 * i, rgba + 4 * i, 3);
    destroyDumpTarget();
    *w = size[0];
    *h = size[1];
    return rgb;
}

/* A vblank's picture, or (menu) a settings menu frame: the same picture
 * again with the menu over it, dumped only as the named shot. */
/* kind: 0 ordinary native/menu, 1 host deadline, 2 native dump only. */
static void presentPicture(const GpuDisplay* d, uint32_t vblank, int menu, const char* shot, double stamp, int kind, int smooth) {
    presentCollect();
    const WideView* wideView=wideCurrentView();
    if (wideView && wideView->wide && !widePictureCurrent()) hiWideRows(wideView->y+wideView->h);
    if(asyncPresent.lost) { presentDrain();asyncPresent.lost=0;loseSurface("vkQueuePresentKHR"); }
    endBatch();
    int dump = menu ? shot != NULL : dumpPresentWanted(vblank) && (kind != 1 || hostPresent.dump);
    if (vk.surface == VK_NULL_HANDLE && !vk.surfaceLost && !dump) {
        submitFrame(NULL, NULL);
        safeStartPresented();
        return;
    }
    if (vk.hdrPropertiesDirty && vk.surface != VK_NULL_HANDLE) checkHdrOutput();
    if(vk.swapchain && bufferedPresentation()!=vk.bufferedMode)vk.swapchainStale=1;
    int speedup = speedupEnabled();
    uint64_t fifoLimitNs = speedup ? 0 : radeonFifoLimitNs();
    if(vk.copyQueue && hostPresent.realtime && (speedup || (fifoLimitNs && copyPresent.fifoFallback))) {
        checkSwapchain();
    }
    int copyAvailable = presentCopyAvailable();
    if (!copyAvailable || vk.presentMode != VK_PRESENT_MODE_FIFO_KHR) fifoLimitNs = 0;
    if (!fifoLimitNs) resetFifoFallback();
    /* A driver can hold the game thread in a FIFO acquire far beyond its
     * timeout. Use two final-picture slots after repeated stalls and keep
     * the direct path for a healthy swapchain. Recreating it starts fresh. */
    int fifoFallback = fifoLimitNs && copyPresent.fifoFallback;
    int copyWanted = copyAvailable && (speedup || fifoFallback);
    if(vk.testLeakAt != 0 && vblank >= vk.testLeakAt && copyWanted) {
        /* XG_PRESENT_TEST on the copy path: the worker's acquires time out. */
        presentDrain();
        vk.testLeakAt = vk.testLeakEvery != 0 ? vblank + vk.testLeakEvery : 0;
        testLeakImages(vblank);
    }
    /* Three HDR slots let one picture render and one copy while a third
     * waits for the compositor. */
    int copySlots = vk.hdrActive ? 3 : PRESENT_COPY_SLOTS;
    PresentCopy* copy = copyWanted ? presentCopySlot(fifoFallback ? 2 : copySlots) : NULL;
    if (copyWanted && !copy && !kind && !menu && !dump && compactHdrPresentation() &&
        vk.presentMode == VK_PRESENT_MODE_FIFO_KHR && displayLockFifo && displayLockFifo() &&
        presentWaitForCopy()) {
        copy = presentCopySlot(copySlots);
    }
    if(copyWanted && !copy && !dump) {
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
        if(!acquireImage(target->acquired,&earlyImage,vblank,fifoLimitNs)) { submitFrame(NULL,NULL);return; }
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
     * Animated shader presets and menus retain every presentation call, and
     * so do an opening or closing notice and the gauntlet's ticking clock. */
    int cacheable = !menu && !kind && !interpolated && !d->rgb24 && !shaderChainUse(d->rgb24) &&
        !overlayOpen() && !presentNoticeActive() && !(pcGauntletClock != NULL && pcGauntletClock(NULL, NULL));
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
    FrameCtx* f = frame();
    /* During a compositor stall on Xe, starting an empty recording just
     * to retry the acquire sends another EXEC on every idle vblank.
     * Wait for the previous use of the slot's acquire semaphore before
     * retrying. Existing draws must still be submitted on a timeout. */
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    if (vk.mesaUhd770 && vk.lastAcquire == VK_TIMEOUT && !f->recording && !copy && !kind)
        waitFrame(f);
    else
        cmd = recording();
    uint32_t index = early?earlyImage:0;
    int shown = kind==2?0:copy?1:early?1:acquireImage(f->acquired,&index,vblank,fifoLimitNs);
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

    if (!cmd) cmd = recording();

    /* The note's bitmap rides in this frame's span buffer, after the spans. */
    PresentConstants pc;
    uint32_t bits[OSD_WORDS];
    int words = presentConstants(d, w, h, &pc, bits, OSD_WORDS);
    SplitView view = splitView ? splitView() : SPLIT_OFF;
    SplitPicture comparison, *split = NULL;
    if (view != SPLIT_OFF) {
        comparison.old = pc; /* native display before selecting any replacement */
        comparison.old.filterMode = PRESENT_FILTER_SHARP;
        if (view == SPLIT_LINE && pc.enabled) {
            comparison.column = splitColumn(pc.dest, pc.clip, w);
            if (comparison.column >= 0) split = &comparison;
        }
    }
    int nativeW = pc.disp[2], nativeH = pc.disp[3]; /* the picture's size at 1x (recordChainPicture) */
    if (interpolated) {
        memcpy(pc.disp, interpolatedPc.disp, sizeof(pc.disp));
        pc.src = interpolatedPc.src; pc.rgb24 = 0;
        /* Keep the selected presentation filter at exact endpoints and
         * between them. Nearest must not average authored text/HUD edges. */
    }
    if (!interpolated) selectEnhancedPicture(&pc);
    if (!interpolated) moviePicture(cmd, f, d, vblank, &pc);
    menuPictureUse(cmd, f, &pc);
    if (view == SPLIT_OLD) pc = comparison.old;
    if (words > 0 && f->spanUsed + (size_t)words * 4 <= SPAN_BYTES) {
        memcpy(f->spans.map + f->spanUsed, bits, (size_t)words * 4);
        pc.osdBase = (int32_t)(f->spanUsed / 4);
        f->spanUsed += ((size_t)words * 4 + 15) & ~(size_t)15;
    } else {
        pc.osd[2] = 0;
    }
    int chain = preparePicture(cmd, f, &pc, split, nativeW, nativeH, 0);
    if (dump) {
        dump = ensureDumpTarget(vk.rotate & 1 ? h : w, vk.rotate & 1 ? w : h);
        if (dump) recordDumpPass(cmd, &pc, split, chain, w, h, vk.rotate, 1);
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
                               (pc.src == 2 || pc.src == 3 || pc.src == 5) && !overlayOpen() &&
                               gpuHdrHighlightStrength() > 0;
            if (copy && copy->compactHdr) {
                copy->hdr = outputConstants(1, pc.hdrHighlights);
                recordPresentPass(cmd, outputView, vk.presentPipeline, vk.presentFormat, w, h, &pc, split, chain, 1);
            } else {
                ensureRotation(w, h, vk.presentFormat);
                rotationTargetBarrier(cmd);
                recordPresentPass(cmd, vk.rotView, vk.presentPipeline, vk.presentFormat, w, h, &pc, split, chain, 1);
                gtStop(cmd, q);
                q = gtStart(cmd, GT_ROTATE);
                recordOutput(cmd, outputView, (int)vk.swapchainExtent.width, (int)vk.swapchainExtent.height,
                             vk.hdrActive, pc.hdrHighlights);
            }
        } else {
            recordPresentPass(cmd, outputView, vk.presentPipeline, vk.presentFormat, w, h, &pc, split, chain, 1);
        }
        gtStop(cmd, q);
        imageBarrier(cmd, output, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                     copy ? (copy->compactHdr ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL) :
                            VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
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
    safeStartPresented(); /* (the setup behind once two have gone: vk_safestart.c) */
}

/* XG_HOST_STEP=1 records the host's display grid on the stepped clock
 * (tools/publish/reel.py). Use integer ticks so 144 Hz samples the correct
 * phases across vblanks. The ordinary vblank capture is unchanged. */
static void steppedHostPictures(const GpuDisplay* d, uint32_t vblank) {
    static int on = -1;
    if (on < 0) {
        on = envFlag("XG_HOST_STEP");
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
    if (__atomic_load_n(&vk.lost, __ATOMIC_ACQUIRE)) {
        deviceLost(); /* a helper thread met it: the game ends here */
    }
    cpuResolveFlush();
    if (vk.device == VK_NULL_HANDLE) return;
    pipelineCacheTick();
    backgroundTick();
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
    int arenaIntro = (pcArenaBattleIntroHidden != NULL && pcArenaBattleIntroHidden()) ||
                     (pcHeroMenuHidden != NULL && pcHeroMenuHidden());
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
    hiRecoverImages();
    if (++vk.hiWideTrimClock>=60) {
        int rows=vk.hiWideRecentH;
        vk.hiWideLastH=rows;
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
            /* A short gap between the whole pictures and the wave is
             * common. On NVIDIA even allocating the spare on a worker
             * can block queue submission. Wait for half the quiet period
             * before predicting a trim, leaving the other half to prepare. */
            int prepareAt = vk.splitCapture && vk.hiN >= 10 ? HI_TRIM_WINDOWS / 2 : 1;
            if (++vk.hiWideQuiet == prepareAt && hiWidePressure(&percent))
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
        /* Check alongside the quiet-row history. A window on another
         * desktop can keep playing. Each resource can become idle at
         * a different time, so try each once per sustained occlusion. */
        if (!vk.window || !(SDL_GetWindowFlags(vk.window) &
            (SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN | SDL_WINDOW_OCCLUDED))) {
            vk.hiddenDeadline = 0;
            vk.hiddenPackTrimmed = vk.hiddenRowsTrimmed = 0;
        } else if (!vk.hiddenDeadline) {
            vk.hiddenDeadline = SDL_GetTicksNS() + 5 * SDL_NS_PER_SECOND;
        } else if (SDL_GetTicksNS() >= vk.hiddenDeadline && !d->rgb24 &&
                   !gpuCapturing() && !dumpPresentWanted(vblank)) {
            gvkTrimHidden();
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
    pipelineCacheTick();
    backgroundTick();
    gpuHostInvalidate();
    hiresGpuTimePause();
    /* A photo shows a frame that has only just been drawn: its last pixels
     * may have been shaded on the CPU and still wait for their upload (a
     * room's light over its screen distortion). */
    vramFlushCpuWrites((VRect){0,0,VRAM_W-1,VRAM_H-1});
    endBatch();
    presentVBlank();
    presentPicture(d, vblank, 1, shot, (double)vblank, 0, 0);
    menuPicture = NULL;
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
