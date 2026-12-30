/*
 * Vulkan 1.1 and 1.2 devices (xg-mrj.3.5): the renderer is written for Vulkan 1.3's dynamic rendering,
 * synchronization2 and SPIR-V 1.6, and a device below 1.3 (most of Qualcomm's 512.615 drivers, Adreno 6xx and
 * 7xx phones up to Android 16) gets the same calls said its way. Nothing is changed for a device of 1.3: its
 * calls and shaders are the driver's own (gvkCompatOn() 0, and the loaders below hand out the driver's).
 *
 * Each of the three has a way of its own, chosen at the device's making (vk.c createDevice, GvkCompatPaths):
 *
 *   - synchronization2: VK_KHR_synchronization2's entry points where the driver lists it; else each barrier of
 *     a VkDependencyInfo becomes a Vulkan 1.0 barrier (vkCmdPipelineBarrier) of the same stages and accesses
 *     (every bit the renderer uses has a 1.0 bit of the same meaning: stage2Of, access2Of), one call per
 *     barrier so that none waits on more than it did; vkCmdWriteTimestamp2 becomes vkCmdWriteTimestamp.
 *   - dynamic rendering: VK_KHR_dynamic_rendering's entry points where the driver lists it; else render passes.
 *     A rendering's attachments become a render pass of one subpass whose attachments start and end in the
 *     layout the rendering names (no transition: the renderer's own barriers do that, as with dynamic
 *     rendering), with its load and store operations, and a framebuffer of the attachments' views; a pipeline
 *     made with VkPipelineRenderingCreateInfo is made with a render pass compatible with every pass of those
 *     formats and sample counts (Vulkan's render pass compatibility: formats and samples, not operations or
 *     layouts). The views' formats, sample counts and sizes are kept from their making (vkCreateImage,
 *     vkCreateImageView, the swapchain's images); a framebuffer lives until one of its views is destroyed (no
 *     command buffer can still use it then: none can use the view).
 *   - SPIR-V: each module said in SPIR-V 1.3 (spirv_compat.c).
 *
 * And a device without the demotion to a helper invocation (Vulkan 1.1 and 1.2 drivers without
 * VK_EXT_shader_demote_to_helper_invocation: Qualcomm's older ones, the Galaxy S20's Adreno 650 on Android 13
 * among them, xg-8tzb0) gets each shader's discard as the end of the invocation (spirv_compat.c
 * spvCompatTerminate), at any version: the same pictures, as no shader takes its quad's other invocations after a
 * discard (spirvcompattest checks every one).
 *
 * Every part of the program that draws takes its functions through one loader (gvkCompatInstanceProcAddr: the
 * overlays, ImGui's backend, the shader chain; vk.c's own through gvkCompatDeviceProcAddr), so each gets these.
 *
 * XG_VK_COMPAT (vk.c) takes a way below the device's own on a device of 1.3, for tests on any GPU: "khr" the
 * extensions' entry points, "renderpass" render passes too, "legacy" Vulkan 1.0's barriers as well; and
 * XG_VK_NO_DEMOTE=1 the discards that end the invocation (with "legacy": a Vulkan 1.1 phone's whole way).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gpu.h"
#include "spirv_compat.h"
#include "vk_internal.h"

/* The driver's own functions, beside vk.c's (which may be the ones below). */
static struct {
    PFN_vkGetDeviceProcAddr getDeviceProcAddr;
    PFN_vkCmdPipelineBarrier cmdPipelineBarrier;
    PFN_vkCmdPipelineBarrier2KHR cmdPipelineBarrier2;
    PFN_vkCmdWriteTimestamp cmdWriteTimestamp;
    PFN_vkCmdWriteTimestamp2KHR cmdWriteTimestamp2;
    PFN_vkCmdBeginRenderingKHR cmdBeginRendering;
    PFN_vkCmdEndRenderingKHR cmdEndRendering;
    PFN_vkCmdBeginRenderPass cmdBeginRenderPass;
    PFN_vkCmdEndRenderPass cmdEndRenderPass;
    PFN_vkCreateRenderPass createRenderPass;
    PFN_vkDestroyRenderPass destroyRenderPass;
    PFN_vkCreateFramebuffer createFramebuffer;
    PFN_vkDestroyFramebuffer destroyFramebuffer;
    PFN_vkCreateGraphicsPipelines createGraphicsPipelines;
    PFN_vkCreateShaderModule createShaderModule;
    PFN_vkCreateImage createImage;
    PFN_vkDestroyImage destroyImage;
    PFN_vkCreateImageView createImageView;
    PFN_vkDestroyImageView destroyImageView;
    PFN_vkCreateSwapchainKHR createSwapchain;
    PFN_vkGetSwapchainImagesKHR getSwapchainImages;
} real;

static GvkCompatPaths paths = {GVK_COMPAT_CORE, GVK_COMPAT_CORE, 0, 0, 0, 0};
static int on;
static VkDevice device;
static uint32_t maxWidth, maxHeight, maxLayers; /* the device's framebuffer limits */
static SDL_Mutex* lock;

/* ---- what each image and view is (render passes only) ------------------------------------------------- */

typedef struct {
    uint64_t handle; /* 0 empty, 1 removed */
    VkFormat format;
    VkSampleCountFlagBits samples;
    uint32_t width, height; /* a view's: its image's at its first level */
    uint64_t image;         /* a view's image; an image's swapchain (0: none) */
} Known;

typedef struct {
    Known* slot;
    size_t capacity, used; /* used: filled and removed slots */
} Table;

static Table images, views, chains; /* chains: the swapchains, by handle */

static size_t slotOf(uint64_t h, size_t capacity) {
    h ^= h >> 33;
    h *= 0xff51afd7ed558ccdULL;
    h ^= h >> 33;
    return (size_t)h & (capacity - 1);
}

static Known* tableFind(Table* t, uint64_t h) {
    if (t->capacity == 0 || h <= 1) return NULL;
    for (size_t i = slotOf(h, t->capacity), n = 0; n < t->capacity; i = (i + 1) & (t->capacity - 1), n++) {
        if (t->slot[i].handle == h) return &t->slot[i];
        if (t->slot[i].handle == 0) return NULL;
    }
    return NULL;
}

static void tablePut(Table* t, const Known* k) {
    Known* had = tableFind(t, k->handle);
    if (had != NULL) {
        *had = *k;
        return;
    }
    if ((t->used + 1) * 4 >= t->capacity * 3) { /* grow (and drop the removed) */
        Table bigger = {calloc(t->capacity ? t->capacity * 2 : 256, sizeof(Known)), t->capacity ? t->capacity * 2 : 256,
                        0};
        if (bigger.slot == NULL) return;
        for (size_t i = 0; i < t->capacity; i++) {
            if (t->slot[i].handle > 1) tablePut(&bigger, &t->slot[i]);
        }
        free(t->slot);
        *t = bigger;
    }
    for (size_t i = slotOf(k->handle, t->capacity);; i = (i + 1) & (t->capacity - 1)) {
        if (t->slot[i].handle <= 1) {
            if (t->slot[i].handle == 0) t->used++;
            t->slot[i] = *k;
            return;
        }
    }
}

static void tableRemove(Table* t, uint64_t h) {
    Known* k = tableFind(t, h);
    if (k != NULL) k->handle = 1;
}

static void tableFree(Table* t) {
    free(t->slot);
    memset(t, 0, sizeof *t);
}

/* ---- render passes and framebuffers ------------------------------------------------------------------ */

#define MAX_COLOR 8

typedef struct {
    VkFormat format; /* VK_FORMAT_UNDEFINED: unused */
    VkSampleCountFlagBits samples;
    VkAttachmentLoadOp load, stencilLoad;
    VkAttachmentStoreOp store, stencilStore;
    VkImageLayout layout;
} PassAttachment;

typedef struct {
    uint32_t colors;
    int depth;
    PassAttachment a[MAX_COLOR + 1]; /* the colours, then the depth */
} PassKey;

typedef struct {
    PassKey key;
    VkRenderPass pass;
} Pass;

#define MAX_PASSES 128
static Pass passes[MAX_PASSES];
static int passCount;

typedef struct {
    VkRenderPass pass;
    uint32_t count, width, height, layers;
    VkImageView view[MAX_COLOR + 1];
    VkFramebuffer framebuffer;
} Framebuffer;

static Framebuffer* framebuffers;
static int framebufferCount, framebufferCapacity;

static int stencilFormat(VkFormat f) {
    return f == VK_FORMAT_S8_UINT || f == VK_FORMAT_D16_UNORM_S8_UINT || f == VK_FORMAT_D24_UNORM_S8_UINT ||
           f == VK_FORMAT_D32_SFLOAT_S8_UINT;
}

/* The render pass of a key (made the first time), VK_NULL_HANDLE when the driver refuses it. Under the lock. */
static VkRenderPass passFor(const PassKey* key) {
    for (int i = 0; i < passCount; i++) {
        if (memcmp(&passes[i].key, key, sizeof *key) == 0) return passes[i].pass;
    }
    VkAttachmentDescription att[MAX_COLOR + 1];
    VkAttachmentReference colorRef[MAX_COLOR], depthRef = {VK_ATTACHMENT_UNUSED, VK_IMAGE_LAYOUT_UNDEFINED};
    uint32_t n = 0;
    for (uint32_t i = 0; i < key->colors + (key->depth ? 1 : 0); i++) {
        const PassAttachment* p = &key->a[i < key->colors ? i : MAX_COLOR];
        VkAttachmentReference* ref = i < key->colors ? &colorRef[i] : &depthRef;
        if (p->format == VK_FORMAT_UNDEFINED) {
            *ref = (VkAttachmentReference){VK_ATTACHMENT_UNUSED, VK_IMAGE_LAYOUT_UNDEFINED};
            continue;
        }
        att[n] = (VkAttachmentDescription){0, p->format, p->samples, p->load, p->store, p->stencilLoad,
                                           p->stencilStore, p->layout, p->layout};
        *ref = (VkAttachmentReference){n++, p->layout};
    }
    VkSubpassDescription sub = {0};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = key->colors;
    sub.pColorAttachments = key->colors ? colorRef : NULL;
    sub.pDepthStencilAttachment = key->depth ? &depthRef : NULL;
    VkRenderPassCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    ci.attachmentCount = n;
    ci.pAttachments = n ? att : NULL;
    ci.subpassCount = 1;
    ci.pSubpasses = &sub;
    VkRenderPass pass = VK_NULL_HANDLE;
    VkResult r = real.createRenderPass(device, &ci, NULL, &pass);
    if (r != VK_SUCCESS) {
        gpuLog("vulkan: a render pass for the dynamic rendering's (%u colours, depth %d) was refused (%d)",
               key->colors, key->depth, (int)r);
        return VK_NULL_HANDLE;
    }
    if (passCount < MAX_PASSES) {
        passes[passCount].key = *key;
        passes[passCount++].pass = pass;
    } else {
        gpuLog("vulkan: more than %d kinds of render pass", MAX_PASSES); /* (made again each time: a leak) */
    }
    return pass;
}

static VkFramebuffer framebufferFor(VkRenderPass pass, const VkImageView* view, uint32_t count, uint32_t width,
                                    uint32_t height, uint32_t layers) {
    for (int i = 0; i < framebufferCount; i++) {
        Framebuffer* f = &framebuffers[i];
        if (f->pass == pass && f->count == count && f->width == width && f->height == height && f->layers == layers &&
            memcmp(f->view, view, count * sizeof *view) == 0) {
            return f->framebuffer;
        }
    }
    VkFramebufferCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    ci.renderPass = pass;
    ci.attachmentCount = count;
    ci.pAttachments = count ? view : NULL;
    ci.width = width;
    ci.height = height;
    ci.layers = layers;
    VkFramebuffer fb = VK_NULL_HANDLE;
    VkResult r = real.createFramebuffer(device, &ci, NULL, &fb);
    if (r != VK_SUCCESS) {
        gpuLog("vulkan: a framebuffer of %ux%u (%u views) was refused (%d)", width, height, count, (int)r);
        return VK_NULL_HANDLE;
    }
    if (framebufferCount == framebufferCapacity) {
        int capacity = framebufferCapacity ? framebufferCapacity * 2 : 64;
        Framebuffer* grown = realloc(framebuffers, (size_t)capacity * sizeof *grown);
        if (grown == NULL) return fb; /* (kept nowhere: a leak, but the frame draws) */
        framebuffers = grown;
        framebufferCapacity = capacity;
    }
    Framebuffer* f = &framebuffers[framebufferCount++];
    memset(f, 0, sizeof *f);
    f->pass = pass;
    f->count = count;
    f->width = width;
    f->height = height;
    f->layers = layers;
    memcpy(f->view, view, count * sizeof *view);
    f->framebuffer = fb;
    return fb;
}

/* The framebuffers of a view, destroyed with it. Under the lock. */
static void forgetView(VkImageView view) {
    for (int i = 0; i < framebufferCount;) {
        Framebuffer* f = &framebuffers[i];
        int uses = 0;
        for (uint32_t k = 0; k < f->count; k++) uses |= f->view[k] == view;
        if (uses) {
            real.destroyFramebuffer(device, f->framebuffer, NULL);
            *f = framebuffers[--framebufferCount];
        } else {
            i++;
        }
    }
    tableRemove(&views, (uint64_t)(uintptr_t)view);
}

/* A side of zero-attachment framebuffers: the power of two at or above what the rendering needs (a few sizes
 * in all), within the device's limit. */
static uint32_t roundSide(uint32_t need, uint32_t limit) {
    uint32_t side = 64;
    while (side < need && side < limit) side *= 2;
    return side > limit ? limit : side < need ? need : side;
}

static void fillAttachment(PassAttachment* p, const VkRenderingAttachmentInfo* a, const Known* v) {
    p->format = v->format;
    p->samples = v->samples;
    p->load = a->loadOp;
    p->store = a->storeOp;
    p->layout = a->imageLayout;
    p->stencilLoad = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    p->stencilStore = VK_ATTACHMENT_STORE_OP_DONT_CARE;
}

static void VKAPI_CALL compatBeginRendering(VkCommandBuffer cmd, const VkRenderingInfo* ri) {
    PassKey key;
    memset(&key, 0, sizeof key);
    VkImageView view[MAX_COLOR + 1];
    VkClearValue clear[MAX_COLOR + 1];
    uint32_t count = 0, width = UINT32_MAX, height = UINT32_MAX;
    uint32_t colors = ri->colorAttachmentCount;
    if (colors > MAX_COLOR || ri->viewMask != 0) {
        gpuLog("vulkan: a rendering of %u colours (view mask %u): no render pass for it", colors, ri->viewMask);
        abort();
    }
    SDL_LockMutex(lock);
    key.colors = colors;
    for (uint32_t i = 0; i < colors + 1; i++) {
        const VkRenderingAttachmentInfo* a = i < colors ? &ri->pColorAttachments[i] : ri->pDepthAttachment;
        if (i == colors) {
            if (a == NULL || a->imageView == VK_NULL_HANDLE) a = ri->pStencilAttachment;
            if (a == NULL || a->imageView == VK_NULL_HANDLE) break;
            key.depth = 1;
        }
        PassAttachment* p = &key.a[i < colors ? i : MAX_COLOR];
        if (a->imageView == VK_NULL_HANDLE) continue; /* (format UNDEFINED: unused) */
        const Known* v = tableFind(&views, (uint64_t)(uintptr_t)a->imageView);
        if (v == NULL) {
            SDL_UnlockMutex(lock);
            gpuLog("vulkan: a rendering's view was not made through the compatibility layer");
            abort();
        }
        fillAttachment(p, a, v);
        if (i == colors && stencilFormat(v->format)) {
            const VkRenderingAttachmentInfo* s = ri->pStencilAttachment;
            if (s != NULL && s->imageView == a->imageView) {
                p->stencilLoad = s->loadOp;
                p->stencilStore = s->storeOp;
            }
        }
        view[count] = a->imageView;
        clear[count] = a->clearValue;
        count++;
        if (v->width < width) width = v->width;
        if (v->height < height) height = v->height;
    }
    uint32_t needW = (uint32_t)ri->renderArea.offset.x + ri->renderArea.extent.width;
    uint32_t needH = (uint32_t)ri->renderArea.offset.y + ri->renderArea.extent.height;
    if (count == 0) {
        width = roundSide(needW, maxWidth);
        height = roundSide(needH, maxHeight);
    } else if (width == 0 || height == 0) { /* (a view whose size is unknown: a swapchain's not seen made) */
        width = needW;
        height = needH;
    }
    uint32_t layers = ri->layerCount ? ri->layerCount : 1;
    if (layers > maxLayers) layers = maxLayers;
    VkRenderPass pass = passFor(&key);
    VkFramebuffer fb = pass != VK_NULL_HANDLE ? framebufferFor(pass, view, count, width, height, layers) : VK_NULL_HANDLE;
    SDL_UnlockMutex(lock);
    if (fb == VK_NULL_HANDLE) {
        gpuLog("vulkan: no render pass for a rendering: the game ends");
        abort();
    }
    VkRenderPassBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    bi.renderPass = pass;
    bi.framebuffer = fb;
    bi.renderArea = ri->renderArea;
    bi.clearValueCount = count;
    bi.pClearValues = count ? clear : NULL;
    real.cmdBeginRenderPass(cmd, &bi, VK_SUBPASS_CONTENTS_INLINE);
}

static void VKAPI_CALL compatEndRendering(VkCommandBuffer cmd) {
    real.cmdEndRenderPass(cmd);
}

/* The render pass a pipeline of these formats is made with (compatible with every pass of the same formats and
 * sample counts: operations and layouts are not part of compatibility). */
static VkRenderPass pipelinePass(const VkPipelineRenderingCreateInfo* r, VkSampleCountFlagBits samples) {
    PassKey key;
    memset(&key, 0, sizeof key);
    uint32_t colors = r != NULL ? r->colorAttachmentCount : 0;
    if (colors > MAX_COLOR) return VK_NULL_HANDLE;
    key.colors = colors;
    for (uint32_t i = 0; i < colors; i++) {
        PassAttachment* p = &key.a[i];
        p->format = r->pColorAttachmentFormats != NULL ? r->pColorAttachmentFormats[i] : VK_FORMAT_UNDEFINED;
        if (p->format == VK_FORMAT_UNDEFINED) continue;
        p->samples = samples;
        p->load = VK_ATTACHMENT_LOAD_OP_LOAD;
        p->store = VK_ATTACHMENT_STORE_OP_STORE;
        p->stencilLoad = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        p->stencilStore = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        p->layout = VK_IMAGE_LAYOUT_GENERAL;
    }
    VkFormat depth = r != NULL ? (r->depthAttachmentFormat != VK_FORMAT_UNDEFINED ? r->depthAttachmentFormat
                                                                                   : r->stencilAttachmentFormat)
                               : VK_FORMAT_UNDEFINED;
    if (depth != VK_FORMAT_UNDEFINED) {
        PassAttachment* p = &key.a[MAX_COLOR];
        key.depth = 1;
        p->format = depth;
        p->samples = samples;
        p->load = VK_ATTACHMENT_LOAD_OP_LOAD;
        p->store = VK_ATTACHMENT_STORE_OP_STORE;
        p->stencilLoad = stencilFormat(depth) ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        p->stencilStore = stencilFormat(depth) ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE;
        p->layout = VK_IMAGE_LAYOUT_GENERAL;
    }
    SDL_LockMutex(lock);
    VkRenderPass pass = passFor(&key);
    SDL_UnlockMutex(lock);
    return pass;
}

static VkResult VKAPI_CALL compatCreateGraphicsPipelines(VkDevice d, VkPipelineCache cache, uint32_t n,
                                                   const VkGraphicsPipelineCreateInfo* infos,
                                                   const VkAllocationCallbacks* allocator, VkPipeline* out) {
    VkGraphicsPipelineCreateInfo* copy = malloc((n ? n : 1) * sizeof *copy);
    if (copy == NULL) return VK_ERROR_OUT_OF_HOST_MEMORY;
    for (uint32_t i = 0; i < n; i++) {
        copy[i] = infos[i];
        if (copy[i].renderPass != VK_NULL_HANDLE) continue;
        const VkPipelineRenderingCreateInfo* r = NULL;
        const VkBaseInStructure* prev = NULL;
        for (const VkBaseInStructure* s = copy[i].pNext; s != NULL; prev = s, s = s->pNext) {
            if (s->sType == VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO) {
                r = (const VkPipelineRenderingCreateInfo*)s;
                break;
            }
        }
        if (r != NULL && prev == NULL) {
            copy[i].pNext = r->pNext; /* (first in the chain, as every maker here puts it: taken out) */
        } else if (r != NULL) {
            static int said;
            if (!said++) gpuLog("vulkan: a pipeline's rendering formats are not first in its chain; left there");
        }
        VkSampleCountFlagBits samples = copy[i].pMultisampleState != NULL
                                            ? copy[i].pMultisampleState->rasterizationSamples
                                            : VK_SAMPLE_COUNT_1_BIT;
        copy[i].renderPass = pipelinePass(r, samples);
        copy[i].subpass = 0;
        if (copy[i].renderPass == VK_NULL_HANDLE) {
            free(copy);
            return VK_ERROR_INITIALIZATION_FAILED;
        }
    }
    VkResult result = real.createGraphicsPipelines(d, cache, n, copy, allocator, out);
    free(copy);
    return result;
}

static VkResult VKAPI_CALL compatCreateImage(VkDevice d, const VkImageCreateInfo* ci, const VkAllocationCallbacks* a,
                                       VkImage* image) {
    VkResult r = real.createImage(d, ci, a, image);
    if (r == VK_SUCCESS) {
        Known k = {(uint64_t)(uintptr_t)*image, ci->format, ci->samples, ci->extent.width, ci->extent.height, 0};
        SDL_LockMutex(lock);
        tablePut(&images, &k);
        SDL_UnlockMutex(lock);
    }
    return r;
}

static void VKAPI_CALL compatDestroyImage(VkDevice d, VkImage image, const VkAllocationCallbacks* a) {
    SDL_LockMutex(lock);
    tableRemove(&images, (uint64_t)(uintptr_t)image);
    SDL_UnlockMutex(lock);
    real.destroyImage(d, image, a);
}

static VkResult VKAPI_CALL compatCreateImageView(VkDevice d, const VkImageViewCreateInfo* ci,
                                           const VkAllocationCallbacks* a, VkImageView* view) {
    VkResult r = real.createImageView(d, ci, a, view);
    if (r == VK_SUCCESS) {
        SDL_LockMutex(lock);
        const Known* image = tableFind(&images, (uint64_t)(uintptr_t)ci->image);
        uint32_t level = ci->subresourceRange.baseMipLevel;
        Known k = {(uint64_t)(uintptr_t)*view, ci->format, image ? image->samples : VK_SAMPLE_COUNT_1_BIT,
                   image ? image->width >> level : 0, image ? image->height >> level : 0,
                   (uint64_t)(uintptr_t)ci->image};
        if (k.width == 0 && image != NULL) k.width = 1;
        if (k.height == 0 && image != NULL) k.height = 1;
        tablePut(&views, &k);
        SDL_UnlockMutex(lock);
    }
    return r;
}

static void VKAPI_CALL compatDestroyImageView(VkDevice d, VkImageView view, const VkAllocationCallbacks* a) {
    if (view != VK_NULL_HANDLE) {
        SDL_LockMutex(lock);
        forgetView(view);
        SDL_UnlockMutex(lock);
    }
    real.destroyImageView(d, view, a);
}

/* The swapchain's images: their size and format, as an image made here. */
static VkResult VKAPI_CALL compatCreateSwapchain(VkDevice d, const VkSwapchainCreateInfoKHR* ci,
                                          const VkAllocationCallbacks* a, VkSwapchainKHR* swapchain) {
    VkResult r = real.createSwapchain(d, ci, a, swapchain);
    if (r == VK_SUCCESS) {
        Known k = {(uint64_t)(uintptr_t)*swapchain, ci->imageFormat, VK_SAMPLE_COUNT_1_BIT, ci->imageExtent.width,
                   ci->imageExtent.height, 0};
        SDL_LockMutex(lock);
        tablePut(&chains, &k);
        SDL_UnlockMutex(lock);
    }
    return r;
}

static VkResult VKAPI_CALL compatGetSwapchainImages(VkDevice d, VkSwapchainKHR swapchain, uint32_t* count,
                                              VkImage* out) {
    VkResult r = real.getSwapchainImages(d, swapchain, count, out);
    if ((r == VK_SUCCESS || r == VK_INCOMPLETE) && out != NULL) {
        SDL_LockMutex(lock);
        const Known* chain = tableFind(&chains, (uint64_t)(uintptr_t)swapchain);
        if (chain != NULL) {
            Known k = *chain;
            for (uint32_t i = 0; i < *count; i++) {
                k.handle = (uint64_t)(uintptr_t)out[i];
                k.image = (uint64_t)(uintptr_t)swapchain;
                tablePut(&images, &k);
            }
        }
        SDL_UnlockMutex(lock);
    }
    return r;
}

/* ---- synchronization2 as Vulkan 1.0's barriers ------------------------------------------------------- */

/* A stage mask of synchronization2 as 1.0's: the bits up to ALL_COMMANDS are the same; the finer ones are the
 * stages they are part of; none is the top of the pipe as a source and its bottom as a destination. */
static VkPipelineStageFlags stage2Of(VkPipelineStageFlags2 s, int source) {
    if (s == 0) return source ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT : VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
    VkPipelineStageFlags f = (VkPipelineStageFlags)(s & 0x1ffffu);
    if (s & (VK_PIPELINE_STAGE_2_COPY_BIT | VK_PIPELINE_STAGE_2_RESOLVE_BIT | VK_PIPELINE_STAGE_2_BLIT_BIT |
             VK_PIPELINE_STAGE_2_CLEAR_BIT)) {
        f |= VK_PIPELINE_STAGE_TRANSFER_BIT;
    }
    if (s & (VK_PIPELINE_STAGE_2_INDEX_INPUT_BIT | VK_PIPELINE_STAGE_2_VERTEX_ATTRIBUTE_INPUT_BIT)) {
        f |= VK_PIPELINE_STAGE_VERTEX_INPUT_BIT;
    }
    if (s & VK_PIPELINE_STAGE_2_PRE_RASTERIZATION_SHADERS_BIT) f |= VK_PIPELINE_STAGE_VERTEX_SHADER_BIT;
    return f;
}

static VkAccessFlags access2Of(VkAccessFlags2 a) {
    VkAccessFlags f = (VkAccessFlags)(a & 0x1ffffu);
    if (a & (VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_READ_BIT)) f |= VK_ACCESS_SHADER_READ_BIT;
    if (a & VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT) f |= VK_ACCESS_SHADER_WRITE_BIT;
    return f;
}

static void VKAPI_CALL compatPipelineBarrier2(VkCommandBuffer cmd, const VkDependencyInfo* d) {
    for (uint32_t i = 0; i < d->memoryBarrierCount; i++) {
        const VkMemoryBarrier2* b = &d->pMemoryBarriers[i];
        VkMemoryBarrier m = {VK_STRUCTURE_TYPE_MEMORY_BARRIER, NULL, access2Of(b->srcAccessMask),
                             access2Of(b->dstAccessMask)};
        real.cmdPipelineBarrier(cmd, stage2Of(b->srcStageMask, 1), stage2Of(b->dstStageMask, 0), d->dependencyFlags,
                                1, &m, 0, NULL, 0, NULL);
    }
    for (uint32_t i = 0; i < d->bufferMemoryBarrierCount; i++) {
        const VkBufferMemoryBarrier2* b = &d->pBufferMemoryBarriers[i];
        VkBufferMemoryBarrier m = {VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER, NULL, access2Of(b->srcAccessMask),
                                   access2Of(b->dstAccessMask), b->srcQueueFamilyIndex, b->dstQueueFamilyIndex,
                                   b->buffer, b->offset, b->size};
        real.cmdPipelineBarrier(cmd, stage2Of(b->srcStageMask, 1), stage2Of(b->dstStageMask, 0), d->dependencyFlags,
                                0, NULL, 1, &m, 0, NULL);
    }
    for (uint32_t i = 0; i < d->imageMemoryBarrierCount; i++) {
        const VkImageMemoryBarrier2* b = &d->pImageMemoryBarriers[i];
        VkImageMemoryBarrier m = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, NULL, access2Of(b->srcAccessMask),
                                  access2Of(b->dstAccessMask), b->oldLayout, b->newLayout, b->srcQueueFamilyIndex,
                                  b->dstQueueFamilyIndex, b->image, b->subresourceRange};
        real.cmdPipelineBarrier(cmd, stage2Of(b->srcStageMask, 1), stage2Of(b->dstStageMask, 0), d->dependencyFlags,
                                0, NULL, 0, NULL, 1, &m);
    }
}

static void VKAPI_CALL compatWriteTimestamp2(VkCommandBuffer cmd, VkPipelineStageFlags2 stage, VkQueryPool pool,
                                       uint32_t query) {
    VkPipelineStageFlags f = stage2Of(stage, 0);
    /* (1.0 takes one stage: the latest of those named) */
    VkPipelineStageFlagBits one = VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
    if (f == VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT || (f & (f - 1)) == 0) one = (VkPipelineStageFlagBits)f;
    real.cmdWriteTimestamp(cmd, one, pool, query);
}

/* ---- SPIR-V 1.3, and discards that end the invocation ---------------------------------------------------- */

static VkResult VKAPI_CALL compatCreateShaderModule(VkDevice d, const VkShaderModuleCreateInfo* ci,
                                              const VkAllocationCallbacks* a, VkShaderModule* module) {
    const uint32_t* code = ci->pCode;
    size_t count = ci->codeSize / 4, n = 0;
    char why[160] = "";
    uint32_t* ended = NULL;
    if (paths.terminate) {
        ended = spvCompatTerminate(code, count, &n, why, sizeof why);
        if (ended == NULL) {
            gpuLog("vulkan: a shader's discard cannot end the invocation on this device (%s)", why);
            return VK_ERROR_INITIALIZATION_FAILED;
        }
        code = ended;
        count = n;
    }
    uint32_t* words = NULL;
    if (paths.spirv13 && spvCompatNewer(code, count)) {
        words = spvCompatDowngrade(code, count, &n, why, sizeof why);
        if (words == NULL) {
            gpuLog("vulkan: a shader cannot be said in SPIR-V 1.3 for this device (%s)", why);
            free(ended);
            return VK_ERROR_INITIALIZATION_FAILED;
        }
        code = words;
        count = n;
    }
    uint32_t* no16 = NULL;
    if (paths.noR16ui) {
        no16 = spvCompatNoR16ui(code, count, &n, why, sizeof why);
        if (no16 == NULL) {
            gpuLog("vulkan: a shader cannot drop R16_UINT storage images for this device (%s)", why);
            free(words);
            free(ended);
            return VK_ERROR_INITIALIZATION_FAILED;
        }
        code = no16;
        count = n;
    }
    uint32_t* samp = NULL;
    if (paths.sampledReadonlyMask) {
        samp = spvCompatSampledReadonly(code, count, paths.sampledReadonlyMask, &n, why, sizeof why);
        if (samp == NULL) {
            gpuLog("vulkan: a shader cannot use sampled readonly images for this device (%s)", why);
            free(no16);
            free(words);
            free(ended);
            return VK_ERROR_INITIALIZATION_FAILED;
        }
        code = samp;
        count = n;
    }
    VkShaderModuleCreateInfo c = *ci;
    c.pCode = code;
    c.codeSize = count * 4;
    VkResult r = real.createShaderModule(d, &c, a, module);
    free(samp);
    free(no16);
    free(words);
    free(ended);
    return r;
}

/* ---- the loaders ------------------------------------------------------------------------------------------ */

static PFN_vkVoidFunction realDevice(const char* name) {
    return real.getDeviceProcAddr(device, name);
}

/* name's function as this device takes it: one of the above, or the driver's (NULL: neither). */
static PFN_vkVoidFunction compatFunction(const char* name) {
#define IS(n) (strcmp(name, n) == 0)
    if (paths.sync2 != GVK_COMPAT_CORE) {
        if (IS("vkCmdPipelineBarrier2") || IS("vkCmdPipelineBarrier2KHR")) {
            return paths.sync2 == GVK_COMPAT_KHR ? (PFN_vkVoidFunction)real.cmdPipelineBarrier2
                                                 : (PFN_vkVoidFunction)compatPipelineBarrier2;
        }
        if (IS("vkCmdWriteTimestamp2") || IS("vkCmdWriteTimestamp2KHR")) {
            return paths.sync2 == GVK_COMPAT_KHR ? (PFN_vkVoidFunction)real.cmdWriteTimestamp2
                                                 : (PFN_vkVoidFunction)compatWriteTimestamp2;
        }
    }
    if (paths.rendering != GVK_COMPAT_CORE) {
        int emulated = paths.rendering == GVK_COMPAT_EMULATED;
        if (IS("vkCmdBeginRendering") || IS("vkCmdBeginRenderingKHR")) {
            return emulated ? (PFN_vkVoidFunction)compatBeginRendering : (PFN_vkVoidFunction)real.cmdBeginRendering;
        }
        if (IS("vkCmdEndRendering") || IS("vkCmdEndRenderingKHR")) {
            return emulated ? (PFN_vkVoidFunction)compatEndRendering : (PFN_vkVoidFunction)real.cmdEndRendering;
        }
        if (emulated) {
            if (IS("vkCreateGraphicsPipelines")) return (PFN_vkVoidFunction)compatCreateGraphicsPipelines;
            if (IS("vkCreateImage")) return (PFN_vkVoidFunction)compatCreateImage;
            if (IS("vkDestroyImage")) return (PFN_vkVoidFunction)compatDestroyImage;
            if (IS("vkCreateImageView")) return (PFN_vkVoidFunction)compatCreateImageView;
            if (IS("vkDestroyImageView")) return (PFN_vkVoidFunction)compatDestroyImageView;
            if (IS("vkCreateSwapchainKHR")) return (PFN_vkVoidFunction)compatCreateSwapchain;
            if (IS("vkGetSwapchainImagesKHR")) return (PFN_vkVoidFunction)compatGetSwapchainImages;
        }
    }
    if ((paths.spirv13 || paths.terminate || paths.noR16ui || paths.sampledReadonlyMask) &&
        IS("vkCreateShaderModule")) {
        return (PFN_vkVoidFunction)compatCreateShaderModule;
    }
    if (IS("vkGetDeviceProcAddr")) return (PFN_vkVoidFunction)gvkCompatDeviceProcAddr;
#undef IS
    return NULL;
}

PFN_vkVoidFunction VKAPI_CALL gvkCompatDeviceProcAddr(VkDevice d, const char* name) {
    if (on && d == device) {
        PFN_vkVoidFunction f = compatFunction(name);
        if (f != NULL) return f;
    }
    return vkGetDeviceProcAddr(d, name);
}

static PFN_vkVoidFunction VKAPI_CALL instanceProcAddr(VkInstance instance, const char* name) {
    if (on) {
        PFN_vkVoidFunction f = compatFunction(name);
        if (f != NULL) return f;
    }
    return vkGetInstanceProcAddr(instance, name);
}

PFN_vkGetInstanceProcAddr gvkCompatInstanceProcAddr(void) {
    return on ? instanceProcAddr : vkGetInstanceProcAddr;
}

int gvkCompatOn(void) {
    return on;
}

const GvkCompatPaths* gvkCompatPaths(void) {
    return &paths;
}

const char* gpuVulkanCompat(void) {
    static char text[128];
    if (!on) return "";
    static const char* const barriers[] = {"Vulkan 1.0 barriers", "VK_KHR_synchronization2", ""};
    static const char* const rendering[] = {"", "VK_KHR_dynamic_rendering", "", "render passes"};
    const char* parts[] = {rendering[paths.rendering], barriers[paths.sync2], paths.spirv13 ? "SPIR-V 1.3" : "",
                           paths.terminate ? "no demotion" : "", paths.noR16ui ? "R32_UINT VRAM" : "",
                           paths.sampledReadonlyMask ? "4 storage images" : ""};
    text[0] = '\0';
    for (size_t i = 0, n = 0; i < sizeof parts / sizeof parts[0]; i++) {
        if (!parts[i][0] || n >= sizeof text) continue;
        n += (size_t)snprintf(text + n, sizeof text - n, "%s%s", n ? ", " : "", parts[i]);
    }
    return text;
}

int gvkCompatBegin(VkDevice d, VkPhysicalDevice physical, const GvkCompatPaths* p) {
    paths = *p;
    device = d;
    on = paths.sync2 != GVK_COMPAT_CORE || paths.rendering != GVK_COMPAT_CORE || paths.spirv13 || paths.terminate ||
         paths.noR16ui || paths.sampledReadonlyMask != 0;
    if (!on) return 1;
    real.getDeviceProcAddr = vkGetDeviceProcAddr;
#define REAL(field, name) real.field = (void*)realDevice(name)
    REAL(cmdPipelineBarrier, "vkCmdPipelineBarrier");
    REAL(cmdWriteTimestamp, "vkCmdWriteTimestamp");
    REAL(cmdPipelineBarrier2, paths.sync2 == GVK_COMPAT_KHR ? "vkCmdPipelineBarrier2KHR" : "vkCmdPipelineBarrier2");
    REAL(cmdWriteTimestamp2, paths.sync2 == GVK_COMPAT_KHR ? "vkCmdWriteTimestamp2KHR" : "vkCmdWriteTimestamp2");
    REAL(cmdBeginRendering, paths.rendering == GVK_COMPAT_KHR ? "vkCmdBeginRenderingKHR" : "vkCmdBeginRendering");
    REAL(cmdEndRendering, paths.rendering == GVK_COMPAT_KHR ? "vkCmdEndRenderingKHR" : "vkCmdEndRendering");
    REAL(cmdBeginRenderPass, "vkCmdBeginRenderPass");
    REAL(cmdEndRenderPass, "vkCmdEndRenderPass");
    REAL(createRenderPass, "vkCreateRenderPass");
    REAL(destroyRenderPass, "vkDestroyRenderPass");
    REAL(createFramebuffer, "vkCreateFramebuffer");
    REAL(destroyFramebuffer, "vkDestroyFramebuffer");
    REAL(createGraphicsPipelines, "vkCreateGraphicsPipelines");
    REAL(createShaderModule, "vkCreateShaderModule");
    REAL(createImage, "vkCreateImage");
    REAL(destroyImage, "vkDestroyImage");
    REAL(createImageView, "vkCreateImageView");
    REAL(destroyImageView, "vkDestroyImageView");
    REAL(createSwapchain, "vkCreateSwapchainKHR");
    REAL(getSwapchainImages, "vkGetSwapchainImagesKHR");
#undef REAL
    if ((paths.sync2 == GVK_COMPAT_KHR && (!real.cmdPipelineBarrier2 || !real.cmdWriteTimestamp2)) ||
        (paths.rendering == GVK_COMPAT_KHR && (!real.cmdBeginRendering || !real.cmdEndRendering)) ||
        (paths.rendering == GVK_COMPAT_EMULATED &&
         (!real.cmdBeginRenderPass || !real.createRenderPass || !real.createFramebuffer))) {
        gpuLog("vulkan: the driver lists an extension but not its functions");
        on = 0;
        return 0;
    }
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(physical, &props);
    maxWidth = props.limits.maxFramebufferWidth;
    maxHeight = props.limits.maxFramebufferHeight;
    maxLayers = props.limits.maxFramebufferLayers ? props.limits.maxFramebufferLayers : 1;
    if (lock == NULL) lock = SDL_CreateMutex();
    static const char* const ways[] = {"Vulkan 1.0's", "the extension's", "the core's", "render passes"};
    gpuLog("vulkan: compatibility: barriers %s, rendering %s, shaders in SPIR-V %s, discards %s%s%s", ways[paths.sync2],
           paths.rendering == GVK_COMPAT_EMULATED ? ways[3] : ways[paths.rendering], paths.spirv13 ? "1.3" : "1.6",
           paths.terminate ? "ending the invocation (no demotion to a helper)" : "demoting to a helper",
           paths.noR16ui ? ", R32_UINT VRAM" : "",
           paths.sampledReadonlyMask ? ", <=4 storage images" : "");
    return 1;
}

void gvkCompatEnd(void) {
    if (!on) return;
    SDL_LockMutex(lock);
    for (int i = 0; i < framebufferCount; i++) real.destroyFramebuffer(device, framebuffers[i].framebuffer, NULL);
    free(framebuffers);
    framebuffers = NULL;
    framebufferCount = framebufferCapacity = 0;
    for (int i = 0; i < passCount; i++) real.destroyRenderPass(device, passes[i].pass, NULL);
    passCount = 0;
    tableFree(&images);
    tableFree(&views);
    tableFree(&chains);
    SDL_UnlockMutex(lock);
    on = 0;
    device = VK_NULL_HANDLE;
}
