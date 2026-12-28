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
