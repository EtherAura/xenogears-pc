/*
 * Android-only parts of the platform layer (xg-mrj.3.6, .7). The app itself is
 * port/android: its loader (port/android/loader/xgloader.c) sets the start
 * options and loads this library.
 */

#ifdef __ANDROID__

#define _BSD_SOURCE /* funopen */
#include <errno.h>
#include <jni.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_system.h>
#include <android/native_window_jni.h>

#include "android.h"
#include "cd/cd.h"
#include "cd/setup.h"
#include "gamedata.h"
#include "gamestack.h"
#include "savestate.h"
#include "settings.h"
#include "statefile.h"
#include "ui/l10n.h"
#include "env.h"

/* The game calls bzero, which glibc has and bionic dropped (as the Windows
 * C runtime lacks it: port/src/system/win32.c); with _BSD_SOURCE its header
 * has an inline one, a macro, for code of the system's. */
#undef bzero
void bzero(void* p, size_t n) {
    memset(p, 0, n);
}

/* ---- images read through the activity's file descriptors ----------------------------
 *
 * The player's discs and BIOS stay where they are: the activity opens them
 * through the Storage Access Framework (port/android XgActivity) and the
 * loader names each descriptor /proc/self/fd/N (XG_DISC, XG_DISC2, XG_BIOS).
 * Opening that name again would ask the storage daemon for the file as this
 * app, which holds no right to it beyond the descriptor; so this library's
 * fopen (-Wl,--wrap=fopen, port/CMakeLists.txt) reads such a name through the
 * descriptor itself: a stream over a dup of it with a position of its own
 * (pread), as the cd code opens one image several times, from two threads. */

typedef struct {
    int fd;
    off_t at;
} FdStream;

static int fdRead(void* cookie, char* buf, int n) {
    FdStream* s = cookie;
    ssize_t got = pread(s->fd, buf, (size_t)n, s->at);
    if (got > 0) s->at += got;
    return (int)got;
}

static fpos_t fdSeek(void* cookie, fpos_t offset, int whence) {
    FdStream* s = cookie;
    off_t base = 0;
    if (whence == SEEK_CUR) {
        base = s->at;
    } else if (whence == SEEK_END) {
        struct stat st;
        if (fstat(s->fd, &st) != 0) return -1;
        base = st.st_size;
    } else if (whence != SEEK_SET) {
        errno = EINVAL;
        return -1;
    }
    if (base + offset < 0) {
        errno = EINVAL;
        return -1;
    }
    s->at = base + offset;
    return s->at;
}

static int fdClose(void* cookie) {
    FdStream* s = cookie;
    int r = close(s->fd);
    free(s);
    return r;
}

FILE* __real_fopen(const char* path, const char* mode);
FILE* __wrap_fopen(const char* path, const char* mode);
FILE* __wrap_fopen(const char* path, const char* mode) {
    static const char prefix[] = "/proc/self/fd/";
    if (path != NULL && strncmp(path, prefix, sizeof prefix - 1) == 0 && mode[0] == 'r' &&
        strchr(mode, '+') == NULL) {
        char* end;
        long n = strtol(path + sizeof prefix - 1, &end, 10);
        if (*end == '\0' && n >= 0 && n < 65536) {
            FdStream* s = malloc(sizeof *s);
            int fd = dup((int)n);
            if (s == NULL || fd < 0) {
                free(s);
                if (fd >= 0) close(fd);
                return NULL;
            }
            s->fd = fd;
            s->at = 0;
            FILE* f = funopen(s, fdRead, NULL, fdSeek, fdClose);
            if (f == NULL) fdClose(s);
            return f;
        }
    }
    return __real_fopen(path, mode);
}

/* ---- the packs folder ------------------------------------------------------------- */

/* The folder that holds texture-packs/, ui-packs/... (engine.c enginePackDir):
 * the app's own folder on the shared storage (Android/data/<package>/files),
 * where the menu copies packs in (XgActivity, PackCopy) and a computer can
 * put them over USB. */
const char* androidPacksRoot(void) {
    const char* files = envText("XG_ANDROID_FILES");
    return files != NULL ? files : ".";
}

/* ---- the packs copied in: listed, removed ------------------------------------------ */

static const char* const packLibraries[] = {"texture-packs", "ui-packs", "portrait-packs", "sprite-packs",
                                            "glyph-packs"};

typedef struct {
    AndroidPack* out;
    int count, max;
    const char* library;
} PackList;

typedef struct {
    uint64_t bytes;
} PackSize;

static SDL_EnumerationResult SDLCALL sizeOne(void* user, const char* dirname, const char* fname) {
    char path[4096];
    snprintf(path, sizeof path, "%s%s", dirname, fname);
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(path, &info)) return SDL_ENUM_CONTINUE;
    if (info.type == SDL_PATHTYPE_DIRECTORY) {
        SDL_EnumerateDirectory(path, sizeOne, user);
    } else if (info.type == SDL_PATHTYPE_FILE) {
        ((PackSize*)user)->bytes += info.size;
    }
    return SDL_ENUM_CONTINUE;
}

static SDL_EnumerationResult SDLCALL listOne(void* user, const char* dirname, const char* fname) {
    PackList* l = user;
    if (fname[0] == '.' || l->count >= l->max) return SDL_ENUM_CONTINUE; /* hidden: a copy under way */
    char path[4096];
    snprintf(path, sizeof path, "%s%s", dirname, fname);
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(path, &info) || info.type != SDL_PATHTYPE_DIRECTORY) return SDL_ENUM_CONTINUE;
    AndroidPack* p = &l->out[l->count++];
    snprintf(p->library, sizeof p->library, "%s", l->library);
    snprintf(p->name, sizeof p->name, "%s", fname);
    PackSize size = {0};
    SDL_EnumerateDirectory(path, sizeOne, &size);
    p->bytes = size.bytes;
    return SDL_ENUM_CONTINUE;
}

int androidListPacks(AndroidPack* out, int max) {
    PackList l = {out, 0, max, NULL};
    for (size_t i = 0; i < sizeof packLibraries / sizeof packLibraries[0]; i++) {
        char dir[4096];
        snprintf(dir, sizeof dir, "%s/%s", androidPacksRoot(), packLibraries[i]);
        l.library = packLibraries[i];
        SDL_EnumerateDirectory(dir, listOne, &l);
    }
    return l.count;
}

static SDL_EnumerationResult SDLCALL removeOne(void* user, const char* dirname, const char* fname) {
    char path[4096];
    snprintf(path, sizeof path, "%s%s", dirname, fname);
    SDL_PathInfo info;
    /* a link is removed itself, never followed out of the folder */
    struct stat st;
    if (lstat(path, &st) == 0 && S_ISDIR(st.st_mode) && SDL_GetPathInfo(path, &info)) {
        SDL_EnumerateDirectory(path, removeOne, user);
    }
    if (!SDL_RemovePath(path)) ++*(int*)user;
    return SDL_ENUM_CONTINUE;
}

int androidRemovePack(const char* library, const char* name) {
    int known = 0;
    for (size_t i = 0; i < sizeof packLibraries / sizeof packLibraries[0]; i++) {
        known |= strcmp(library, packLibraries[i]) == 0;
    }
    /* only a folder directly in one of the app's pack libraries */
    if (!known || name[0] == '\0' || name[0] == '.' || strchr(name, '/') != NULL) return 0;
    char path[4096];
    snprintf(path, sizeof path, "%s/%s/%s", androidPacksRoot(), library, name);
    struct stat st;
    if (lstat(path, &st) != 0 || !S_ISDIR(st.st_mode)) return 0;
    int failed = 0;
    SDL_EnumerateDirectory(path, removeOne, &failed);
    if (!SDL_RemovePath(path)) failed++;
    fprintf(stderr, "packs: removed %s/%s%s\n", library, name, failed ? " (some files stayed)" : "");
    return failed == 0;
}

/* ---- an update and the save states ----------------------------------------------------- */

/* An update keeps the earlier versions' states: this one converts them (stateportable.h), all but those with no
 * safe point in them (savestate.h otherVersionOnly). Those are kept too (the version that made one still loads
 * it, should the player go back), deletable in the menu, and said once, at the first start of the new version. */
void androidUpdateCheck(SDL_Window* window) {
    const char* now = stateAppVersion();
    if (now[0] == '\0') return;
    /* not "app_version": settings take XG_<KEY> from the environment, and XG_APP_VERSION is the version now */
    const char* saved = settingsGet("last_app_version");
    char before[64], text[2000];
    snprintf(before, sizeof before, "%s", saved != NULL ? saved : "");
    if (strcmp(before, now) == 0) return;
    settingsDescribe("last_app_version",
                     "last_app_version: the Android app's version at its last start (its update note)");
    settingsSet("last_app_version", now);
    settingsSave();
    int only = stateUpdateNote(before, now, text, sizeof text, l10nText);
    fprintf(stderr, "android: version %s (before: %s); %d save states that only another version loads\n", now,
            before[0] ? before : "none", only);
    if (before[0] == '\0' || only == 0) return; /* a first start, or every state loads as before */
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, "Xenogears", text, window);
}

/* ---- the activity ----------------------------------------------------------------- */

/* activity.<method>(arg) with signature sig (arg: a String, when sig takes one); 0 when it
 * is not there. On this thread's own stack (activityCall). */
static int activityCallHere(const char* method, const char* sig, const char* arg, jvalue* out) {
    JNIEnv* env = (JNIEnv*)SDL_GetAndroidJNIEnv();
    jobject activity = (jobject)SDL_GetAndroidActivity();
    if (env == NULL || activity == NULL) return 0;
    jclass c = (*env)->GetObjectClass(env, activity);
    jmethodID m = c != NULL ? (*env)->GetMethodID(env, c, method, sig) : NULL;
    int ok = 0;
    if (m != NULL) {
        jstring text = arg != NULL ? (*env)->NewStringUTF(env, arg) : NULL;
        if (sig[strlen(sig) - 1] == 'V') {
            (*env)->CallVoidMethod(env, activity, m, text);
        } else {
            out->l = (*env)->CallObjectMethod(env, activity, m, text);
        }
        ok = !(*env)->ExceptionCheck(env);
        if (text != NULL) (*env)->DeleteLocalRef(env, text);
    }
    if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    if (c != NULL) (*env)->DeleteLocalRef(env, c);
    (*env)->DeleteLocalRef(env, activity);
    return ok;
}

/* Java is called on the thread's own stack (gamestack.h gameStackOnHost, xg-yqfnu): the settings
 * menu and the game's quit call it from the game's stack, and a Java method that calls the system
 * there (a binder call passes the interface's name, a string, to a native method) was refused by
 * CheckJNI on Android 13, which takes a reference outside the thread's stack for an invalid one,
 * and the app aborted (xg-h6vcr: SDL_Quit's cursor reset; discFolder's persisted permissions from
 * the settings menu). Each thread's call its own, for the host side to run. */
static _Thread_local struct {
    const char *method, *sig, *arg;
    jvalue* out;
    int ok;
} call;

static void activityCallNow(void) {
    call.ok = activityCallHere(call.method, call.sig, call.arg, call.out);
}

static int activityCall(const char* method, const char* sig, const char* arg, jvalue* out) {
    call.method = method;
    call.sig = sig;
    call.arg = arg;
    call.out = out;
    call.ok = 0;
    gameStackOnHost(activityCallNow);
    return call.ok;
}

void androidActivityAction(const char* method) {
    activityCall(method, "()V", NULL, NULL);
}

/* SDLActivity.getNativeSurface(), as SDL asks for it. ANativeWindow_fromSurface takes the reference under the
 * Java surface's own lock, so the activity's thread cannot free the window in between. */
static _Thread_local ANativeWindow* windowHeld;

static void windowHoldNow(void) {
    JNIEnv* env = (JNIEnv*)SDL_GetAndroidJNIEnv();
    jobject activity = (jobject)SDL_GetAndroidActivity();
    windowHeld = NULL;
    if (env == NULL || activity == NULL) return;
    jclass c = (*env)->GetObjectClass(env, activity);
    jmethodID m = (*env)->GetStaticMethodID(env, c, "getNativeSurface", "()Landroid/view/Surface;");
    jobject surface = m != NULL ? (*env)->CallStaticObjectMethod(env, c, m) : NULL;
    if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    else if (surface != NULL) windowHeld = ANativeWindow_fromSurface(env, surface);
    if (surface != NULL) (*env)->DeleteLocalRef(env, surface);
    (*env)->DeleteLocalRef(env, c);
    (*env)->DeleteLocalRef(env, activity);
}

struct ANativeWindow* androidWindowHold(void) {
    gameStackOnHost(windowHoldNow);
    return windowHeld;
}

void androidWindowRelease(struct ANativeWindow* window) {
    ANativeWindow_release(window);
}

static jobjectArray stringArray(JNIEnv* env, const char* const* values, int count) {
    jclass type = (*env)->FindClass(env, "java/lang/String");
    if (type == NULL) return NULL;
    jobjectArray array = (*env)->NewObjectArray(env, count, type, NULL);
    (*env)->DeleteLocalRef(env, type);
    for (int i = 0; array != NULL && i < count && !(*env)->ExceptionCheck(env); i++) {
        jstring item = (*env)->NewStringUTF(env, values[i]);
        if (item == NULL) break;
        (*env)->SetObjectArrayElement(env, array, i, item);
        (*env)->DeleteLocalRef(env, item);
    }
    return array;
}

static int startNetplayHere(const char* const* args, const char* const options[4], const char* region,
                            char* status, size_t size) {
    JNIEnv* env = SDL_GetAndroidJNIEnv();
    jobject activity = SDL_GetAndroidActivity();
    if (env == NULL || activity == NULL) return 0;
    int ok = 0;
    if ((*env)->PushLocalFrame(env, 12) == 0) {
        jclass type = (*env)->GetObjectClass(env, activity);
        jmethodID method = type != NULL ? (*env)->GetMethodID(env, type, "startNetplay",
                                    "([Ljava/lang/String;[Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;")
                                       : NULL;
        if (method != NULL) {
            int count = 0;
            while (args[count] != NULL) count++;
            jobjectArray arguments = stringArray(env, args, count);
            jobjectArray settings = arguments != NULL && !(*env)->ExceptionCheck(env)
                                       ? stringArray(env, options, 4) : NULL;
            jstring language = settings != NULL && !(*env)->ExceptionCheck(env) ? (*env)->NewStringUTF(env, region) : NULL;
            jstring path = language != NULL ? (*env)->CallObjectMethod(env, activity, method, arguments, settings,
                                                                     language) : NULL;
            const char* utf = path != NULL ? (*env)->GetStringUTFChars(env, path, NULL) : NULL;
            if (utf != NULL) {
                ok = SDL_strlcpy(status, utf, size) < size;
                (*env)->ReleaseStringUTFChars(env, path, utf);
            }
        }
        (*env)->PopLocalFrame(env, NULL);
    }
    if ((*env)->ExceptionCheck(env)) {
        (*env)->ExceptionClear(env);
        ok = 0;
    }
    (*env)->DeleteLocalRef(env, activity);
    return ok;
}

/* androidStartNetplay's call, on the thread's own stack as activityCall's. */
static _Thread_local struct {
    const char* const* args;
    const char* const* options;
    const char* region;
    char* status;
    size_t size;
    int ok;
} netplayCall;

static void startNetplayNow(void) {
    netplayCall.ok = startNetplayHere(netplayCall.args, netplayCall.options, netplayCall.region, netplayCall.status,
                                      netplayCall.size);
}

int androidStartNetplay(const char* const* args, const char* const options[4], const char* region,
                        char* status, size_t size) {
    netplayCall.args = args;
    netplayCall.options = options;
    netplayCall.region = region;
    netplayCall.status = status;
    netplayCall.size = size;
    netplayCall.ok = 0;
    gameStackOnHost(startNetplayNow);
    return netplayCall.ok;
}

void androidEndTask(void) {
    activityCall("endTask", "()V", NULL, NULL);
}

void androidPreparing(int on) {
    activityCall(on ? "showPreparing" : "hidePreparing", "()V", NULL, NULL);
}

void androidRestart(void) {
    fflush(NULL);
    const char* start = envText("XG_EXTRA_START");
    if (!activityCall("restartApp", start ? "(Ljava/lang/String;)V" : "()V", start, NULL)) {
        fprintf(stderr, "android: the app cannot restart itself\n");
        return;
    }
    /* XgActivity's restart activity ends this process and starts the app again; should it not
     * have done so in a few seconds, the process ends here and the app still starts again. */
    for (int i = 0; i < 60; i++) SDL_Delay(50);
    fprintf(stderr, "android: restarting\n");
    fflush(NULL);
    _exit(0);
}

int androidCutouts(float* rects, int max, float* w, float* h) {
    char text[512];
    androidActivityText("cutoutRects", text, sizeof text);
    *w = *h = 0;
    if (sscanf(text, "%f,%f", w, h) != 2) return -1; /* no insets yet */
    int n = 0;
    for (const char* p = strchr(text, ';'); p != NULL && n < max; p = strchr(p + 1, ';')) {
        float* r = rects + 4 * n;
        if (sscanf(p + 1, "%f,%f,%f,%f", &r[0], &r[1], &r[2], &r[3]) == 4 && r[2] > r[0] && r[3] > r[1]) n++;
    }
    return n;
}

int androidActivityActionText(const char* method, const char* arg) {
    return activityCall(method, "(Ljava/lang/String;)V", arg, NULL);
}

const char* androidActivityText(const char* method, char* out, size_t size) {
    jvalue v = {0};
    out[0] = '\0';
    if (activityCall(method, "()Ljava/lang/String;", NULL, &v) && v.l != NULL) {
        JNIEnv* env = (JNIEnv*)SDL_GetAndroidJNIEnv();
        const char* s = (*env)->GetStringUTFChars(env, (jstring)v.l, NULL);
        if (s != NULL) {
            snprintf(out, size, "%s", s);
            (*env)->ReleaseStringUTFChars(env, (jstring)v.l, s);
        }
        (*env)->DeleteLocalRef(env, v.l);
    }
    return out;
}

const char* androidPathName(const char* path) {
    int fd, end = 0, disc = 0, after = 0;
    char key[40];
    if (path == NULL || sscanf(path, "/proc/self/fd/%d%n", &fd, &end) != 1 || end == 0) return path;
    /* "/proc/self/fd/N#2": the second disc of a .pbp (cd/container.c), named "<file>#2" */
    if (path[end] != '\0' && (sscanf(path + end, "#%d%n", &disc, &after) != 1 || path[end + after] != '\0'))
        return path;
    snprintf(key, sizeof key, "XG_ANDROID_NAME_%d", fd);
    const char* name = getenv(key);
    if (name == NULL || name[0] == '\0') return path;
    if (disc == 0) return name;
    static _Thread_local char named[512];
    snprintf(named, sizeof named, "%s#%d", name, disc);
    return named;
}

const char* androidImagesLeftOut(void) {
    /* The activity's folder applies for this run. Recheck only when the menu language or the disc in the drive changes.
     * With a disc in the drive, the other release's discs in the folder are welcome (regional.c, gametext.c). */
    static char text[8192];
    static int language = -1, playable = -1;
    const int disc = cdDiscSectorCount() != 0;
    if (language != l10nLanguage() || playable != disc) {
        language = l10nLanguage();
        playable = disc;
        cdSetupLeftOut(envText("XG_ANDROID_IMAGES"), disc ? NULL : portDataRegionName(), androidPathName, text,
                       sizeof text);
    }
    return text;
}

/* ---- the BIOS image ------------------------------------------------------------------
 *
 * The save titles on the memory card screens (their chapter names) and the text over some
 * scenes are drawn with the BIOS's font (system/krom.c). The activity holds the choice of
 * image (XgActivity: a file chosen in the menu, else none when so chosen, else a 512 KB .bin
 * in the disc folder) and opens it; the loader passes it as XG_BIOS. Without one it asks at
 * the start (XG_ANDROID_BIOS_ASK, set by the loader when the disc folder has none and nothing
 * was chosen), until the player says to go on without. What the picker or the folder gives
 * while the game runs arrives later: taken in the menu's BIOS row, else at a vblank. */

const char* kromPath(void);
int kromLoad(const char* path);

static int biosPending; /* the activity owes an answer (a picker open, a folder looked in) */

void androidBiosChoose(void) {
    biosPending = 1;
    androidActivityAction("chooseBiosFile");
}

void androidBiosFromFolder(void) {
    biosPending = 1;
    androidActivityAction("useFolderBios");
}

void androidBiosNone(void) {
    biosPending = 0;
    androidActivityAction("useNoBios");
    kromLoad("none");
}

int androidBiosTake(char* message, size_t size) {
    message[0] = '\0';
    if (!biosPending) return 0;
    char text[1200];
    androidActivityText("takeBios", text, sizeof text); /* XgActivity.biosAnswer */
    if (text[0] == '\0') return 0;
    biosPending = 0;
    int fd = -1, used = 0;
    if (sscanf(text, "ok|%d|%n", &fd, &used) == 1 && used > 0) {
        char path[64];
        snprintf(path, sizeof path, "/proc/self/fd/%d", fd);
        int ok = kromLoad(path); /* read whole: the descriptor is done with */
        close(fd);
        snprintf(message, size, "%s%s", ok ? "" : "notbios|", text + used);
        fprintf(stderr, "android: BIOS image %s%s\n", text + used, ok ? "" : ": not read");
        return ok ? 1 : -1;
    }
    if (strncmp(text, "error|", 6) == 0) {
        snprintf(message, size, "%s", text + 6);
        fprintf(stderr, "android: BIOS image: %s\n", message);
        if (strncmp(message, "nofolder|", 9) == 0) kromLoad("none"); /* the folder's, which is none */
        return -1;
    }
    return 2;
}

void androidBiosVBlank(void) {
    static unsigned n;
    if (!biosPending || ++n % 30 != 0) return; /* twice a second while an answer is owed */
    char message[1024];
    androidBiosTake(message, sizeof message);
}

void androidBiosAsk(SDL_Window* window) {
    if (kromPath() != NULL || !envFlagOf(SDL_getenv("XG_ANDROID_BIOS_ASK")) || envFlagOf(SDL_getenv("XG_HEADLESS"))) return;
    char folder[1024], text[1600];
    androidActivityText("discFolder", folder, sizeof folder);
    snprintf(text, sizeof text,
             "Your disc folder (%s) has no PS1 BIOS image.\n\nThe game uses only the font in it: without one, the "
             "chapter names of the saves on the memory card screens and the text over some scenes are blank.\n\n"
             "Choose a BIOS image (scph5501.bin, scph1001.bin...: 512 KB), or put one in the disc folder. F1 > "
             "System > Discs and BIOS changes it later.",
             folder[0] ? folder : "none chosen");
    const SDL_MessageBoxButtonData buttons[] = {
        {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 1, "Choose a BIOS file"},
        {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "Go on without"},
    };
    const SDL_MessageBoxData box = {SDL_MESSAGEBOX_INFORMATION, window, "Xenogears", text, 2, buttons, NULL};
    int pressed = 0;
    if (!SDL_ShowMessageBox(&box, &pressed)) return;
    fprintf(stderr, "android: no BIOS image: %s\n", pressed == 1 ? "choosing one" : "going on without (not asked again)");
    if (pressed == 1) {
        androidBiosChoose(); /* the picker answers while the game starts (androidBiosVBlank) */
    } else {
        androidActivityAction("biosAskOff");
    }
}

/* ---- the other disc ----------------------------------------------------------------------
 *
 * The loader passes the disc folder's images (xgloader.c); when the folder lacks the disc the game
 * asks for, the player chooses its image (the menu's disc question, or System > Discs and BIOS;
 * xg-ve5y). The activity opens the file the system's picker gives and hands over its descriptor,
 * which the drive then reads for the rest of the run (cd.h cdSwapSetOther reads what is on it); once
 * the drive has it, the activity keeps the choice and passes it at every start. */

static int discPending; /* the activity owes an answer (a picker open) */

void androidDiscChoose(void) {
    discPending = 1;
    androidActivityAction("chooseDiscImage");
}

int androidDiscTake(char* path, size_t pathSize, char* message, size_t size) {
    path[0] = message[0] = '\0';
    if (!discPending) return 0;
    char text[1200];
    androidActivityText("takeDisc", text, sizeof text); /* XgActivity.discAnswer */
    if (text[0] == '\0') return 0;
    discPending = 0;
    int fd = -1, used = 0;
    if (sscanf(text, "ok|%d|%n", &fd, &used) == 1 && used > 0) {
        const char* name = text + used;
        size_t n = strlen(name);
        if (n >= 4 && SDL_strcasecmp(name + n - 4, ".cue") == 0) {
            /* A cue sheet names its .bin beside it, which a descriptor cannot reach. */
            close(fd);
            snprintf(message, size, "cue|%s", name);
            fprintf(stderr, "android: other disc %s: a cue sheet\n", name);
            return -1;
        }
        char key[40];
        snprintf(path, pathSize, "/proc/self/fd/%d", fd);
        snprintf(key, sizeof key, "XG_ANDROID_NAME_%d", fd);
        setenv(key, name, 1); /* androidPathName */
        fprintf(stderr, "android: other disc %s given (%s)\n", name, path);
        return 1;
    }
    if (strncmp(text, "error|", 6) == 0) {
        snprintf(message, size, "%s", text + 6);
        fprintf(stderr, "android: other disc: %s\n", message);
        return -1;
    }
    return 2;
}

void androidDiscDone(const char* path) {
    int fd = -1;
    if (sscanf(path, "/proc/self/fd/%d", &fd) != 1) return;
    for (int which = 0; which < 2; which++) {
        if (cdSwapPath(which) != NULL && strcmp(cdSwapPath(which), path) == 0) {
            androidActivityAction("keepDisc");
            return;
        }
    }
    close(fd); /* refused: not the other disc of the one in the drive */
}

void androidDiscVBlank(void) {
    static unsigned n;
    if (!discPending || ++n % 30 != 0) return; /* twice a second while an answer is owed */
    char path[64], message[1200];
    if (androidDiscTake(path, sizeof path, message, sizeof message) != 1) return;
    if (!cdSwapSetOther(path)) fprintf(stderr, "android: %s is not the other disc\n", androidPathName(path));
    androidDiscDone(path);
}

/* ---- performance hints (ADPF) ----------------------------------------------------------
 *
 * The game thread sleeps most of every vblank, so the phone's governor keeps
 * its core at a low clock and a Gear battle's frame then takes several times
 * the vblank it has (measured on an arm64 test phone: the prime core at 0.8 of
 * 3.8 GHz while the thread used half of every vblank). Android's performance
 * hint session (android/performance_hint.h, API 33) is the system's way to be
 * told: the thread's work per vblank and the time it should take, from which
 * the power HAL raises or lowers that thread's clock floor. The work reported
 * is the thread's CPU time since the last vblank.
 *
 * performance_hints in settings.ini: off (default), on. XG_PERF_HINT_MS: the
 * target per vblank in ms (default 4); XG_PERF_HINT_LOG=1: a line a second
 * (the core, its clock, the mean and worst work reported), with or without
 * the session. Off by default: on that phone, at 4 ms, the session raised the
 * mean clock of a Gear battle from 1.4 to 2.5 GHz but held the fields at
 * 2.3-2.7 GHz as well (their work is about 4 ms a vblank), and past its
 * opening transition no vblank of the battle was late without it once its
 * draws took one pass (vk.c drawTile).
 * libandroid.so's functions are looked up at run time: nothing to link, and
 * a system without them is left as it was. */

#include <dlfcn.h>
#include <sys/syscall.h>
#include <time.h>

typedef struct APerformanceHintManager APerformanceHintManager;
typedef struct APerformanceHintSession APerformanceHintSession;

static struct {
    int state; /* 0 not tried, 1 reporting, -1 off or unavailable */
    int log;
    pid_t tid;
    APerformanceHintSession* session;
    int (*report)(APerformanceHintSession*, int64_t);
    uint64_t lastCpu;
    /* XG_PERF_HINT_LOG */
    uint32_t vblanks, count;
    uint64_t sum, worst;
} perf;

static uint64_t perfThreadCpu(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) != 0) return 0;
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static void perfStart(void) {
    perf.state = -1;
    perf.log = envFlag("XG_PERF_HINT_LOG");
    settingsDescribe("performance_hints",
                     "performance_hints: off (default) or on (tells Android how long the game thread's work takes each "
                     "vblank, so the phone raises its clock when a scene needs it; uses more battery)");
    if (!settingsBool("performance_hints", 0)) {
        if (perf.log) fprintf(stderr, "android: performance hints off (performance_hints)\n");
        perf.state = perf.log ? 2 : -1; /* 2: no session, the log's line only */
        perf.tid = gettid();
        perf.lastCpu = perfThreadCpu();
        return;
    }
    void* lib = dlopen("libandroid.so", RTLD_NOW);
    if (lib == NULL) return;
    APerformanceHintManager* (*getManager)(void) = (APerformanceHintManager * (*)(void)) dlsym(lib, "APerformanceHint_getManager");
    APerformanceHintSession* (*createSession)(APerformanceHintManager*, const int32_t*, size_t, int64_t) =
        (APerformanceHintSession * (*)(APerformanceHintManager*, const int32_t*, size_t, int64_t))
            dlsym(lib, "APerformanceHint_createSession");
    perf.report = (int (*)(APerformanceHintSession*, int64_t))dlsym(lib, "APerformanceHint_reportActualWorkDuration");
    if (getManager == NULL || createSession == NULL || perf.report == NULL) {
        fprintf(stderr, "android: no performance hint API in libandroid.so\n");
        return;
    }
    APerformanceHintManager* manager = getManager();
    if (manager == NULL) {
        fprintf(stderr, "android: performance hints are not supported on this device\n");
        return;
    }
    double ms = envNumber("XG_PERF_HINT_MS", 4.0);
    if (ms < 0.5) ms = 0.5;
    if (ms > 16.0) ms = 16.0;
    int32_t tid = (int32_t)gettid();
    perf.session = createSession(manager, &tid, 1, (int64_t)(ms * 1e6));
    if (perf.session == NULL) {
        fprintf(stderr, "android: performance hint session not made\n");
        return;
    }
    perf.tid = tid;
    perf.lastCpu = perfThreadCpu();
    perf.state = 1;
    fprintf(stderr, "android: performance hints: game thread %d, %.1f ms of work per vblank asked for\n", (int)tid, ms);
}

/* Once per vblank, on the thread that delivers it (libgpu.c). */
void androidPerfVBlank(void) {
    if (perf.state < 0) return;
    if (perf.state == 0) {
        perfStart();
        return;
    }
    if (gettid() != perf.tid) return; /* another thread's clock (a sandboxed world) */
    uint64_t cpu = perfThreadCpu();
    uint64_t work = cpu > perf.lastCpu ? cpu - perf.lastCpu : 1;
    perf.lastCpu = cpu;
    if (perf.state == 1) perf.report(perf.session, (int64_t)work);
    if (perf.log) {
        perf.sum += work;
        perf.worst = work > perf.worst ? work : perf.worst;
        perf.count++;
        if (++perf.vblanks % 60 == 0) {
            unsigned core = 0;
            syscall(SYS_getcpu, &core, NULL, NULL);
            char path[96];
            long khz = 0;
            snprintf(path, sizeof path, "/sys/devices/system/cpu/cpu%u/cpufreq/scaling_cur_freq", core);
            FILE* f = fopen(path, "r");
            if (f != NULL) {
                if (fscanf(f, "%ld", &khz) != 1) khz = 0;
                fclose(f);
            }
            fprintf(stderr, "perfhint: vb %u core %u at %ld kHz, work mean %.3f worst %.3f ms\n", perf.vblanks, core, khz,
                    (double)perf.sum / perf.count * 1e-6, (double)perf.worst * 1e-6);
            perf.sum = perf.worst = 0;
            perf.count = 0;
        }
    }
}

/* ---- cross-device save-state sharing (xg-htn.60.20.4) -------------------------------- */

int androidDeviceKind(void) {
    char text[16];
    androidActivityText("deviceKind", text, sizeof text);
    int k = atoi(text);
    return (k >= 1 && k <= 3) ? k : 1;
}

int androidShareCacheDir(char* out, size_t size) {
    androidActivityText("stateShareCacheDir", out, size);
    return out[0] != '\0';
}

static _Thread_local struct {
    const char *method, *a, *b;
    int ok;
} twoTextCall;

static void twoTextNow(void) {
    JNIEnv* env = (JNIEnv*)SDL_GetAndroidJNIEnv();
    jobject activity = (jobject)SDL_GetAndroidActivity();
    if (env == NULL || activity == NULL) return;
    jclass c = (*env)->GetObjectClass(env, activity);
    jmethodID m = c != NULL ? (*env)->GetMethodID(env, c, twoTextCall.method, "(Ljava/lang/String;Ljava/lang/String;)V")
                            : NULL;
    if (m != NULL) {
        jstring sa = (*env)->NewStringUTF(env, twoTextCall.a);
        jstring sb = (sa != NULL && !(*env)->ExceptionCheck(env)) ? (*env)->NewStringUTF(env, twoTextCall.b) : NULL;
        if (sa != NULL && sb != NULL && !(*env)->ExceptionCheck(env)) {
            (*env)->CallVoidMethod(env, activity, m, sa, sb);
            twoTextCall.ok = !(*env)->ExceptionCheck(env);
        }
        if (sa != NULL) (*env)->DeleteLocalRef(env, sa);
        if (sb != NULL) (*env)->DeleteLocalRef(env, sb);
    }
    if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    if (c != NULL) (*env)->DeleteLocalRef(env, c);
    (*env)->DeleteLocalRef(env, activity);
}

int androidShareState(const char* stagedPath, const char* displayName) {
    twoTextCall.method = "shareState";
    twoTextCall.a = stagedPath;
    twoTextCall.b = displayName;
    twoTextCall.ok = 0;
    gameStackOnHost(twoTextNow);
    return twoTextCall.ok;
}

int androidSaveStateAs(const char* stagedPath, const char* displayName) {
    twoTextCall.method = "saveStateAs";
    twoTextCall.a = stagedPath;
    twoTextCall.b = displayName;
    twoTextCall.ok = 0;
    gameStackOnHost(twoTextNow);
    return twoTextCall.ok;
}

static int stateImportPending;

void androidImportState(void) {
    stateImportPending = 1;
    androidActivityAction("importState");
}

int androidStateImportTake(char* outPath, size_t pathSize, char* outMsg, size_t msgSize) {
    outPath[0] = outMsg[0] = '\0';
    if (!stateImportPending) return 0;
    char text[1200];
    androidActivityText("takeImportedState", text, sizeof text);
    if (text[0] == '\0') return 0;
    stateImportPending = 0;
    if (strncmp(text, "ok|", 3) == 0) {
        snprintf(outPath, pathSize, "%s", text + 3);
        return 1;
    }
    if (strncmp(text, "error|", 6) == 0) {
        snprintf(outMsg, msgSize, "%s", text + 6);
        return -1;
    }
    return 2;
}

/* ---- a saved picture into the phone's gallery (picturefile.c) ----------------------------
 *
 * The game writes the PNG file into the app's cache folder and hands it to the activity, which copies
 * it into the gallery on a thread of its own (PictureSave.java) and keeps the answers until they are
 * taken. */

static const char* pictureFolder;

/* On the thread's own stack: SDL asks the activity the first time, then has the text. */
static void pictureFolderNow(void) {
    pictureFolder = SDL_GetAndroidCachePath();
}

const char* androidPictureFolder(void) {
    gameStackOnHost(pictureFolderNow);
    return pictureFolder;
}

int androidPictureSave(const char* path) {
    return androidActivityActionText("savePicture", path);
}

int androidPictureTake(void) {
    char text[1200];
    androidActivityText("takePictureResult", text, sizeof text); /* PictureSave.take */
    if (text[0] == '\0') return 0;
    int ok = strncmp(text, "ok|", 3) == 0;
    const char* rest = strchr(text, '|'); /* the entry's name, or why not */
    fprintf(stderr, "android: %s: %s\n", ok ? "picture in the gallery" : "the gallery did not take a picture",
            rest != NULL ? rest + 1 : text);
    return ok ? 1 : -1;
}

#endif
