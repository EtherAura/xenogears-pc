/*
 * A window under a video driver without Vulkan (gpu/vk.c loadLoader and gvkInit, xg-qpeie). SDL's dummy driver
 * has no Vulkan functions, and SDL_Vulkan_GetInstanceExtensions may only be called once SDL has loaded Vulkan:
 * the renderer, which had loaded it by itself, called it all the same and crashed. Such a start now comes up
 * headless: no surface extension asked for, no surface, no swapchain.
 *
 * Then a driver that has Vulkan, SDL's offscreen one, where this system's Vulkan has a surface for it: the
 * window still gets its surface.
 *
 *   vulkandummytest
 */

#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>

#include "common.h"
#include "psyq.h"
#include "gpu/gpu.h"
#include "gpu/gpu_internal.h"
#include "gpu/vk_internal.h"
#include "test/env.h"

static int checks;
#define CHECK_DETAIL SDL_GetError()
#include "test/check.h"

#ifdef XG_TEST_WINDOW_VULKAN
/* Keep the loader and device that just worked headless. Only SDL's window support is simulated:
 * either its surface extension is unavailable (a headless instance still works), or the call to
 * make the surface fails. Neither case needs a working offscreen surface. */
static SDL_Window* stubWindow;
static SDL_FunctionPointer loader;
static int missingExtension, extensionCalls, surfaceCalls, failures;

SDL_WindowFlags SDLCALL __real_SDL_GetWindowFlags(SDL_Window* window);
SDL_FunctionPointer SDLCALL __real_SDL_Vulkan_GetVkGetInstanceProcAddr(void);
const char* const* SDLCALL __real_SDL_Vulkan_GetInstanceExtensions(Uint32* count);
bool SDLCALL __real_SDL_Vulkan_CreateSurface(SDL_Window*, VkInstance, const VkAllocationCallbacks*, VkSurfaceKHR*);

SDL_WindowFlags SDLCALL __wrap_SDL_GetWindowFlags(SDL_Window* window) {
    SDL_WindowFlags flags = __real_SDL_GetWindowFlags(window);
    return stubWindow && window == stubWindow ? flags | SDL_WINDOW_VULKAN : flags;
}

SDL_FunctionPointer SDLCALL __wrap_SDL_Vulkan_GetVkGetInstanceProcAddr(void) {
    return stubWindow ? loader : __real_SDL_Vulkan_GetVkGetInstanceProcAddr();
}

const char* const* SDLCALL __wrap_SDL_Vulkan_GetInstanceExtensions(Uint32* count) {
    static const char* const extensions[] = {VK_KHR_SURFACE_EXTENSION_NAME, "VK_TEST_missing_surface"};
    if (!stubWindow) return __real_SDL_Vulkan_GetInstanceExtensions(count);
    ++extensionCalls;
    *count = missingExtension ? 2 : 1;
    return extensions;
}

bool SDLCALL __wrap_SDL_Vulkan_CreateSurface(SDL_Window* window, VkInstance instance,
                                            const VkAllocationCallbacks* allocator, VkSurfaceKHR* surface) {
    if (!stubWindow) return __real_SDL_Vulkan_CreateSurface(window, instance, allocator, surface);
    ++surfaceCalls;
    EXPECT(window == stubWindow && instance != VK_NULL_HANDLE);
    return SDL_SetError("test surface failure");
}

static const char* translate(const char* text) {
    return !strcmp(text, "Vulkan could not start: the driver refused %s.") ? "translated %s" : text;
}

static void failedStart(int missing, const char* operation) {
    missingExtension = missing;
    extensionCalls = surfaceCalls = 0;
    int started = gpuInit(stubWindow);
    EXPECTF(!started, "%s failed but startup succeeded", operation);
    EXPECT(extensionCalls == 1 && surfaceCalls == !missing);
    EXPECT(vk.device == VK_NULL_HANDLE && vk.instance == VK_NULL_HANDLE);
    char message[1400], expected[128];
    gpuFailureMessage(message, sizeof message, translate);
    snprintf(expected, sizeof expected, "translated %s\n\n", operation);
    EXPECTF(!strncmp(message, expected, strlen(expected)), "%s: %s", operation, message);
    if (started) gpuShutdown();
}

static int windowStartup(SDL_Window* window) {
    stubWindow = window;
    loader = (SDL_FunctionPointer)vkGetInstanceProcAddr;
    CHECK(SDL_ShowWindow(window));
    CHECK((SDL_GetWindowFlags(window) & (SDL_WINDOW_VULKAN | SDL_WINDOW_HIDDEN)) == SDL_WINDOW_VULKAN);
    failedStart(0, "SDL_Vulkan_CreateSurface");
    failedStart(1, "vkCreateInstance");
    CHECK(failures == 0);

    /* Even with this driver, neither kind of deliberate headless start needs a window extension. */
    extensionCalls = surfaceCalls = 0;
    CHECK(testSetEnv("XG_HEADLESS", "1") == 0);
    CHECK(gpuInit(window));
    CHECK(vk.surface == VK_NULL_HANDLE && !vk.surfaceLost && !vk.swapchain);
    gpuShutdown();
    CHECK(testSetEnv("XG_HEADLESS", "0") == 0);
    CHECK(gpuInit(NULL));
    CHECK(vk.surface == VK_NULL_HANDLE && !vk.surfaceLost && !vk.swapchain);
    gpuShutdown();
    CHECK(!extensionCalls && !surfaceCalls);
    stubWindow = NULL;
    return 0;
}
#endif

static int withoutVulkan(void) {
    CHECK(testSetEnv("SDL_VIDEO_DRIVER", "dummy") == 0);
    CHECK(SDL_Init(SDL_INIT_VIDEO));
    CHECK(strcmp(SDL_GetCurrentVideoDriver(), "dummy") == 0);
    CHECK(!SDL_Vulkan_LoadLibrary(NULL)); /* or the driver is no test of this */
    CHECK(SDL_CreateWindow("vulkandummytest", 320, 224, SDL_WINDOW_VULKAN) == NULL);
    SDL_Window* window = SDL_CreateWindow("vulkandummytest", 320, 224, SDL_WINDOW_HIDDEN);
    CHECK(window != NULL);

    CHECK(gpuInit(window)); /* (the crash) */
    CHECK(vkDestroySurfaceKHR == NULL); /* the loader gives it only to an instance with VK_KHR_surface */
    gpuVBlank();
    GvkPresentStats stats;
    gvkPresentStats(&stats);
    CHECK(stats.surface == 0 && !stats.haveSwapchain);

    /* SDL's other surface call sees by itself that the driver has none. */
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    CHECK(!windowSurface(&surface) && surface == VK_NULL_HANDLE);

    gpuShutdown();
#ifdef XG_TEST_WINDOW_VULKAN
    CHECK(windowStartup(window) == 0);
#endif
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}

static int withVulkan(int* tried) {
    CHECK(testSetEnv("SDL_VIDEO_DRIVER", "offscreen") == 0);
    SDL_Window* window = NULL;
    if (SDL_Init(SDL_INIT_VIDEO)) window = SDL_CreateWindow("vulkandummytest", 320, 224, SDL_WINDOW_VULKAN);
    *tried = window != NULL;
    if (window == NULL) {
        printf("vulkandummytest: no offscreen window with Vulkan here (%s): that half left out\n", SDL_GetError());
        SDL_Quit();
        return 0;
    }
    CHECK(gpuInit(window));
    CHECK(vkDestroySurfaceKHR != NULL);
    GvkPresentStats stats;
    gvkPresentStats(&stats);
    CHECK(stats.surface == 1);
    gpuShutdown();
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}

int main(void) {
    CHECK(testSetEnv("XG_SETTINGS", "none") == 0);
    CHECK(testSetEnv("XG_CLOCK", "step") == 0);
    CHECK(testSetEnv("XG_HEADLESS", "0") == 0);
    CHECK(testSetEnv("XG_VK_PIPELINE_CACHE", "none") == 0); /* a start with a window keeps files in the user's folder */
    CHECK(withoutVulkan() == 0);
    int tried;
    CHECK(withVulkan(&tried) == 0);
    printf("vulkandummytest: %d checks passed (%s)\n", checks,
           tried ? "headless without Vulkan in SDL's driver, a surface with it" : "headless without Vulkan in SDL's driver");
    return 0;
}
