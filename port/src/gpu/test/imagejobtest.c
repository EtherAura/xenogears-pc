/* No device or real thread. Make allocation finish either while the game
 * continues or only when the game tries to take the result. */
#include "gpu/vk_internal.h"
#include "test/check.h"

static int checks, failStart, failAlloc, released, joins, made, finished;
static int expectedSystem = 1;
static SDL_ThreadFunction run;
static void* data;
static SDL_Thread* launch(SDL_ThreadFunction fn, const char* name, void* arg) {
    (void)name;
    if (failStart) return NULL;
    run = fn;
    data = arg;
    finished = 0;
    return (SDL_Thread*)arg;
}
static void finish(void) {
    made = run(data);
    finished = 1;
}
static void join(SDL_Thread* thread, int* status) {
    if ((void*)thread != data) abort();
    joins++;
    if (!finished) finish();
    *status = made;
}
int createImage32Memory(VkImage* image, VkDeviceMemory* memory, VkImageView* view, int w, int h, int system) {
    if (system != expectedSystem || w <= 0 || h <= 0) abort();
    if (failAlloc) return 0;
    *image = (VkImage)(uintptr_t)1;
    *memory = (VkDeviceMemory)(uintptr_t)2;
    *view = (VkImageView)(uintptr_t)3;
    return 1;
}
void destroyImage(VkImage* image, VkDeviceMemory* memory, VkImageView* view) {
    if (!*image || !*memory || !*view) abort();
    *image = VK_NULL_HANDLE;
    *memory = VK_NULL_HANDLE;
    *view = VK_NULL_HANDLE;
    released++;
}

#undef hostThreadCreate
#define hostThreadCreate launch
#define SDL_WaitThread join
#include "gpu/vk_image_job.h"

int main(void) {
    ImageJob job = {0};
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    int w = HI_STASH_W * 10, h = HI_STASH_H * HI_STASH_SLOTS * 10;
    failStart = 1;
    imageJobStart(&job, "test", w, h);
    CHECK(!imageJobTake(&job, w, h, &image, &memory, &view) && !joins);
    failStart = 0;
    failAlloc = 1;
    imageJobStart(&job, "test", w, h);
    CHECK(!imageJobTake(&job, w, h, &image, &memory, &view) && joins == 1 && !image);
    failAlloc = 0;
    imageJobStart(&job, "test", w, h);
    imageJobStart(&job, "already started", 1, 1);
    CHECK(job.w == w && job.h == h);
    CHECK(imageJobTake(&job, w, h, &image, &memory, &view)); /* early use */
    CHECK(image && memory && view && !job.thread && !job.image);
    CHECK(!imageJobTake(&job, w, h, &image, &memory, &view));
    imageJobCancel(&job);
    CHECK(joins == 2 && !released);
    destroyImage(&image, &memory, &view);
    imageJobStart(&job, "test", w, h);
    finish();
    CHECK(!imageJobTake(&job, w, h / 2, &image, &memory, &view)); /* one slot cannot replace two */
    CHECK(released == 2 && joins == 3);
    imageJobStart(&job, "test", w, h);
    CHECK(!imageJobTake(&job, HI_STASH_W * 12, HI_STASH_H * HI_STASH_SLOTS * 12, &image, &memory, &view));
    CHECK(released == 3 && joins == 4);
    imageJobStart(&job, "test", w, h);
    imageJobCancel(&job); /* shutdown before first use */
    imageJobCancel(&job);
    CHECK(released == 4 && joins == 5 && !job.thread);
    /* A prepared render target must stay device-local. A later stash
     * job in the same slot must still use the system heap. */
    expectedSystem = 0;
    imageJobStartMemory(&job, "resize", w, h, 0);
    imageJobStart(&job, "busy", 1, 1);
    finish();
    CHECK(imageJobReady(&job, w, h) && !job.thread);
    imageJobStart(&job, "already prepared", 1, 1);
    CHECK(imageJobReady(&job, w, h) && !imageJobReady(&job, w / 2, h));
    CHECK(imageJobTake(&job, w, h, &image, &memory, &view));
    destroyImage(&image, &memory, &view);
    imageJobStartMemory(&job, "resize", w, h, 0);
    CHECK(imageJobReady(&job, w, h));
    imageJobCancel(&job);
    expectedSystem = 1;
    imageJobStart(&job, "stash", w, h);
    imageJobCancel(&job);
    CHECK(released == 7 && joins == 8 && !job.thread);
    printf("System image preparation: %d checks passed\n", checks);
    return 0;
}
