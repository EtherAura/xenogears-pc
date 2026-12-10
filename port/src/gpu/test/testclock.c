/*
 * A minimal clock for the GPU layer's test programs (port/src/system has the
 * real one): events run at the next safe point once due.
 *
 * Time stands still here, so only what is due at once ever runs (a
 * DrawSyncCallback's callback). The GPU layer's own vblanks (libgpu.c
 * selfVBlank, a period after gpuInit) never come: a test's vblanks are the
 * gpuVBlank calls it makes, the same on a fast host and a busy one. On the
 * wall clock they landed wherever the host's speed put them: they aged the
 * precision tags (xg-htn.34.2.5) and set the hi-res copy back to the settings'
 * scale in the middle of a test (xg-htn.35.83).
 */

#include <SDL3/SDL.h>
#include <string.h>

#include "system/hw.h"

typedef struct {
    double at;
    HwEvent fn;
    void* arg;
} Event;

static Event events[256];
static int eventCount;
static int delivering;

double hwNow(void) {
    return 0.0;
}

void hwScheduleAt(double at, HwEvent fn, void* arg) {
    if (eventCount < 256) {
        events[eventCount++] = (Event){at, fn, arg};
    }
}

void hwSafePoint(void) {
    if (delivering) {
        return;
    }
    delivering = 1;
    double now = hwNow();
    for (int i = 0; i < eventCount;) {
        if (events[i].at <= now) {
            Event e = events[i];
            memmove(&events[i], &events[i + 1], sizeof(Event) * (size_t)(eventCount - i - 1));
            eventCount--;
            e.fn(e.arg);
            i = 0;
        } else {
            i++;
        }
    }
    delivering = 0;
}

void hwSetDisplayTiming(int interlaced, int dotClocks) {
    (void)interlaced;
    (void)dotClocks;
}

void pcTextImageUploaded(const void* data, int bytes) {
    (void)data;
    (void)bytes;
}

/* The settings menu (system/uihooks.h): none here, so no performance overlay
 * over the present pass's corner note (present.c). */
int diagnosticsOverlayText(char* out, int size) {
    (void)out;
    (void)size;
    return 0;
}

#ifdef __ANDROID__
#include <dirent.h>
#include <errno.h>
#include <sys/stat.h>
/* The test programs run from a shell on the device, without the app: its
 * packs folder (port/src/system/android.c) is the working directory. */
const char* androidPacksRoot(void) {
    return ".";
}

/* SDL_GetPathInfo as the file system answers it. SDL's Android build asks Java
 * for the app's folder (a relative path) and for the APK's assets (a path not
 * on disk), and a shell's process has no Java: gputest died there on a Galaxy
 * S20 at its first texture pack lookup (xg-mc3e0). The programs' own calls take
 * this one before SDL's. */
bool SDL_GetPathInfo(const char* path, SDL_PathInfo* info) {
    struct stat st;
    if (path == NULL || stat(path, &st) != 0) return SDL_SetError("no such path: %s", path ? path : "(null)");
    if (info != NULL) {
        SDL_zerop(info);
        info->type = S_ISDIR(st.st_mode) ? SDL_PATHTYPE_DIRECTORY : S_ISREG(st.st_mode) ? SDL_PATHTYPE_FILE
                                                                                          : SDL_PATHTYPE_OTHER;
        info->size = (Uint64)st.st_size;
        info->modify_time = (SDL_Time)st.st_mtime * SDL_NS_PER_SECOND;
    }
    return true;
}

/* SDL_EnumerateDirectory the same way, as SDL's own does it on a desktop (the
 * folder's name with one '/' at its end to each entry; no "." or ".."): SDL's
 * Android one asks Java for a relative path or a missing folder (the texture
 * packs' warm-up, xg-mc3e0). */
bool SDL_EnumerateDirectory(const char* path, SDL_EnumerateDirectoryCallback callback, void* userdata) {
    if (path == NULL || callback == NULL) return SDL_SetError("no path or no callback");
    char dirname[4096];
    size_t n = strlen(path);
    while (n > 1 && path[n - 1] == '/') n--;
    if (n + 2 > sizeof dirname) return SDL_SetError("path too long: %s", path);
    memcpy(dirname, path, n);
    if (n > 0 && dirname[n - 1] != '/') dirname[n++] = '/';
    dirname[n] = '\0';
    DIR* dir = opendir(dirname[0] ? dirname : ".");
    if (dir == NULL) return SDL_SetError("Can't open directory: %s", strerror(errno));
    SDL_EnumerationResult result = SDL_ENUM_CONTINUE;
    struct dirent* entry;
    while (result == SDL_ENUM_CONTINUE && (entry = readdir(dir)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) continue;
        result = callback(userdata, dirname, entry->d_name);
    }
    closedir(dir);
    return result != SDL_ENUM_FAILURE;
}
#endif
