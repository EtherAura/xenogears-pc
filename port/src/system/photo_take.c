/* From a held moment to a file in the pictures folder (photo.h). */
#include "photo.h"
#include "gpu/gpu.h"
#include "gpu/shaderchain.h"
#include "picturefile.h"
#include "settings.h"

static int size(int times) { return times == 2 || times == 4 ? times : 1; }

int photoSize(void) { return size(settingsInt("photo_size", 1)); }

void photoSetSize(int times) {
    settingsDescribe("photo_size", "photo_size: screen size (1, default), twice (2) or four times as large (4)");
    settingsSetInt("photo_size", size(times));
    settingsSave();
}

int photoScreenOnly(void) {
    return shaderChainPictureActive();
}

int photoCapture(int times) {
    int w = 0, h = 0;
    uint8_t* rgb = times ? gpuPictureTake(times, &w, &h) : NULL;
    return times > 1 ? pictureSaveSized(rgb, w, h) : pictureSave(rgb, w, h);
}

int photoTake(void) {
    if (photoTaking() || pictureBusy()) return 0;
    /* A shader preset is built for the window. Keep the picture it drew. */
    int times = photoScreenOnly() ? 1 : photoSize();
    return times == 1 ? photoCapture(1) : photoEnlarge(times);
}
