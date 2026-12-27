/* One unpublished R32 image. The worker touches only its
 * private handles. The game thread joins before it can publish, transition
 * or free them. Layouts, descriptors and allocation retries stay with it. */
#ifndef PORT_GPU_VK_IMAGE_JOB_H
#define PORT_GPU_VK_IMAGE_JOB_H

#include "vk_internal.h"

typedef struct {
    SDL_Thread* thread;
    int w, h, system;
    VkImage image;
    VkDeviceMemory memory;
    VkImageView view;
} ImageJob;

static int SDLCALL imageJobRun(void* arg) {
    ImageJob* job = arg;
    return createImage32Memory(&job->image, &job->memory, &job->view, job->w, job->h, job->system);
}

static void imageJobStartMemory(ImageJob* job, const char* name, int w, int h, int system) {
    if (job->thread || job->image || w <= 0 || h <= 0) return;
    job->w = w;
    job->h = h;
    job->system = system;
    job->thread = hostThreadCreate(imageJobRun, name, job);
}

static void imageJobStart(ImageJob* job, const char* name, int w, int h) {
    imageJobStartMemory(job, name, w, h, 1);
}

/* Join without publishing, so a resize can check the whole set first. */
static int imageJobReady(ImageJob* job, int w, int h) {
    if (job->thread) {
        int made = 0;
        SDL_WaitThread(job->thread, &made);
        job->thread = NULL;
        if (!made) return 0;
    }
    return job->image && job->w == w && job->h == h;
}

/* A different extent (including a cancelled request) cannot consume the
 * result. In particular, never reuse slots from a previous upscale. */
static int imageJobTake(ImageJob* job, int w, int h, VkImage* image, VkDeviceMemory* memory, VkImageView* view) {
    if (!imageJobReady(job, w, h)) {
        if (!job->image) return 0;
        destroyImage(&job->image, &job->memory, &job->view);
        return 0;
    }
    *image = job->image;
    *memory = job->memory;
    *view = job->view;
    *job = (ImageJob){0};
    return 1;
}

static void imageJobCancel(ImageJob* job) {
    imageJobTake(job, 0, 0, NULL, NULL, NULL);
}

#endif
