/* Swapchain recreation on the game thread, before choosing the copy path and
 * again at direct acquire. Drive gvkPresent with a fake window and clock.
 * Count both deviceIdle's Vulkan wait and the first query of each rebuild. */
#include "gpu/vk_internal.h"
#include "test/env.h"

static int checks, failures;
static unsigned nowMs;
#define CHECK_CONTEXT fprintf(stderr, "%u ms: ", nowMs)
#include "test/check.h"

static int width = 1280, height = 720;
static int waits, queries, creates, acquires;
static VkResult capsResult = VK_SUCCESS;

Uint64 SDLCALL __wrap_SDL_GetTicksNS(void) { return SDL_MS_TO_NS(nowMs); }

bool SDLCALL __wrap_SDL_GetWindowSizeInPixels(SDL_Window* window, int* w, int* h) {
    *w = width;
    *h = height;
    return true;
}

SDL_WindowFlags SDLCALL __wrap_SDL_GetWindowFlags(SDL_Window* window) {
    return width ? 0 : SDL_WINDOW_MINIMIZED;
}

/* No commands to submit. Even after a successful rebuild the fake display
 * holds its images, so the presenter stops at acquire. */
VkCommandBuffer __wrap_recording(void) { return VK_NULL_HANDLE; }

static VkResult VKAPI_CALL idle(VkDevice device) {
    waits++;
    return VK_SUCCESS;
}

static VkResult VKAPI_CALL capabilities(VkPhysicalDevice device, VkSurfaceKHR surface, VkSurfaceCapabilitiesKHR* caps) {
    queries++;
    if (capsResult != VK_SUCCESS) return capsResult;
    *caps = (VkSurfaceCapabilitiesKHR){
        .minImageCount = 2, .currentExtent = {UINT32_MAX, UINT32_MAX},
        .currentTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR,
        .supportedCompositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
        .supportedUsageFlags = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
    };
    /* Start with a copy-capable swapchain. On restore, require direct acquire
     * so we can observe the new handle without running a copy worker. */
    if (!creates) caps->supportedUsageFlags |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    return VK_SUCCESS;
}

static VkResult VKAPI_CALL formats(VkPhysicalDevice device, VkSurfaceKHR surface, uint32_t* n, VkSurfaceFormatKHR* out) {
    *n = 1;
    if (out) *out = (VkSurfaceFormatKHR){VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR};
    return VK_SUCCESS;
}

static VkResult VKAPI_CALL modes(VkPhysicalDevice device, VkSurfaceKHR surface, uint32_t* n, VkPresentModeKHR* out) {
    *n = 1;
    if (out) *out = VK_PRESENT_MODE_FIFO_KHR;
    return VK_SUCCESS;
}

static VkResult VKAPI_CALL create(VkDevice device, const VkSwapchainCreateInfoKHR* info,
                                  const VkAllocationCallbacks* allocator, VkSwapchainKHR* out) {
    EXPECT(info->imageExtent.width == (uint32_t)width && info->imageExtent.height == (uint32_t)height);
    *out = (VkSwapchainKHR)(uintptr_t)++creates;
    return VK_SUCCESS;
}

static VkResult VKAPI_CALL images(VkDevice device, VkSwapchainKHR chain, uint32_t* n, VkImage* out) {
    *n = 3;
    for (unsigned i = 0; i < *n; i++) out[i] = (VkImage)(uintptr_t)(i + 1);
    return VK_SUCCESS;
}

static VkResult VKAPI_CALL view(VkDevice device, const VkImageViewCreateInfo* info,
                                const VkAllocationCallbacks* allocator, VkImageView* out) {
    *out = (VkImageView)info->image;
    return VK_SUCCESS;
}

static VkResult VKAPI_CALL semaphore(VkDevice device, const VkSemaphoreCreateInfo* info,
                                     const VkAllocationCallbacks* allocator, VkSemaphore* out) {
    static uintptr_t next;
    *out = (VkSemaphore)++next;
    return VK_SUCCESS;
}

static void VKAPI_CALL destroyChain(VkDevice device, VkSwapchainKHR chain, const VkAllocationCallbacks* allocator) {}
static void VKAPI_CALL destroyView(VkDevice device, VkImageView image, const VkAllocationCallbacks* allocator) {}
static void VKAPI_CALL destroySemaphore(VkDevice device, VkSemaphore sem, const VkAllocationCallbacks* allocator) {}
static void VKAPI_CALL destroySurface(VkInstance instance, VkSurfaceKHR surface, const VkAllocationCallbacks* allocator) {}

static VkResult VKAPI_CALL acquire(VkDevice device, VkSwapchainKHR chain, uint64_t timeout,
                                   VkSemaphore sem, VkFence fence, uint32_t* index) {
    EXPECT(chain == (VkSwapchainKHR)(uintptr_t)creates);
    acquires++;
    return VK_TIMEOUT;
}

static void presentAt(unsigned ms) {
    static uint32_t vblank;
    static const GpuDisplay display = {.w = 320, .h = 240, .enabled = 1};
    nowMs = ms;
    gvkPresent(&display, ++vblank);
}

static void picture(unsigned ms, int attempts) {
    presentAt(ms);
    EXPECTF(waits == attempts && queries == attempts, "expected %d attempts, got %d device waits and %d queries",
            attempts, waits, queries);
}

int main(void) {
    CHECK(testSetEnv("XG_SETTINGS", "none") == 0);
    CHECK(testSetEnv("XG_SPEEDUP", "1") == 0);
    CHECK(testSetEnv("XG_INTERPOLATION", "0") == 0);
    gpuHostClock(1);
    CHECK(speedupEnabled());
    vkDeviceWaitIdle = idle;
    vkGetPhysicalDeviceSurfaceCapabilitiesKHR = capabilities;
    vkGetPhysicalDeviceSurfaceFormatsKHR = formats;
    vkGetPhysicalDeviceSurfacePresentModesKHR = modes;
    vkCreateSwapchainKHR = create;
    vkGetSwapchainImagesKHR = images;
    vkCreateImageView = view;
    vkCreateSemaphore = semaphore;
    vkDestroySwapchainKHR = destroyChain;
    vkDestroyImageView = destroyView;
    vkDestroySemaphore = destroySemaphore;
    vkDestroySurfaceKHR = destroySurface;
    vkAcquireNextImageKHR = acquire;
    vk.window = (SDL_Window*)&width;
    vk.surface = (VkSurfaceKHR)1;
    vk.device = (VkDevice)1;
    vk.copyQueue = vk.presentQueue = (VkQueue)1;
    vk.presentFormat = VK_FORMAT_B8G8R8A8_UNORM;
    vk.presentPipeline = (VkPipeline)1;
    vk.stallBase = vk.stallLimit = 120;
    CHECK(createSwapchain() && vk.copyPresent && vk.windowW == 1280 && vk.windowH == 720);
    queries = 0;

    width = height = 0;
    picture(1, 1);
    EXPECT(!vk.swapchain && vk.swapchainRetryNs == SDL_MS_TO_NS(251));
    picture(17, 1);
    picture(33, 1);
    EXPECT(!vk.swapchain && vk.swapchainRetryNs == SDL_MS_TO_NS(251));
    width = 1280;
    height = 720;
    picture(251, 2);
    EXPECT(vk.swapchain && !vk.swapchainStale && creates == 2 && acquires == 1);

    /* Even after a failed query leaves the chain stale, give it a full second. */
    waits = queries = acquires = 0;
    gvkPresentModeChanged();
    capsResult = VK_ERROR_OUT_OF_HOST_MEMORY;
    picture(300, 1);
    EXPECT(!vk.swapchain && vk.swapchainRetryNs == SDL_MS_TO_NS(1300));
    capsResult = VK_SUCCESS;
    picture(316, 1);
    picture(1299, 1);
    EXPECT(!vk.swapchain && !acquires);
    picture(1300, 2);
    EXPECT(vk.swapchain && !vk.swapchainStale && creates == 3 && acquires == 1);

    /* A live swapchain's stale flag takes effect even with a future deadline. */
    waits = queries = acquires = 0;
    vk.swapchainRetryNs = SDL_MS_TO_NS(2000);
    gvkPresentModeChanged();
    picture(1301, 1);
    EXPECT(vk.swapchain && !vk.swapchainStale && creates == 4 && acquires == 1);

    /* Direct acquire alone, with a visible window and a short stall guard.
     * Reaching the guard during the delay must not force a wait or retry. */
    waits = queries = acquires = 0;
    vk.copyQueue = VK_NULL_HANDLE;
    vk.noPicture = 0;
    vk.stallBase = vk.stallLimit = 2;
    width = 960;
    capsResult = VK_ERROR_OUT_OF_HOST_MEMORY;
    picture(1400, 1);
    capsResult = VK_SUCCESS;
    picture(1416, 1);
    picture(1432, 1);
    EXPECT(!vk.swapchain && vk.swapchainRetryNs == SDL_MS_TO_NS(2400));
    picture(2400, 2);
    EXPECT(vk.swapchain && !vk.swapchainStale && acquires == 1);

    /* The guard's third recovery still drops a live surface and retries at once. */
    vk.stallRecoveries = 2;
    vk.stallLimit = 1;
    vk.swapchainRetryNs = SDL_MS_TO_NS(3000);
    presentAt(2401);
    EXPECT(!vk.surface && vk.surfaceLost && !vk.swapchain && !vk.swapchainRetryNs);

    if (failures) return 1;
    printf("swapchainretrytest: %d checks passed\n", checks);
    return 0;
}
