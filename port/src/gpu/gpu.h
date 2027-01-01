#ifndef PORT_GPU_H
#define PORT_GPU_H

/*
 * The GPU layer's entry points for the rest of the platform (port/src/gpu).
 *
 * The game draws through LIBGPU (libgpu.c, prim.c): VRAM is a 1024x512
 * 16-bit image on the Vulkan device, with an exact CPU copy for StoreImage.
 * Ordering tables are walked when the game hands them over and their GP0
 * packets become draws (gp0.c): triangles become rows of pixels, lines
 * become pixels, and the fragment shader does what the PS1 GPU does per pixel
 * (texture pages and CLUTs, modulation, dithering, semi-transparency, mask
 * bits, draw area). test/gpureplay.c compares the result with a recorded
 * trace.
 *
 * Presentation happens at vertical blank: the display area the game last set
 * with PutDispEnv is shown in the window as it is in VRAM at that moment, like
 * the TV picture. The vblank clock belongs to port/src/system: its vblank
 * interrupt calls gpuVBlank(). Until something does, the GPU layer keeps its
 * own 59.826 Hz vblank events through hwScheduleAt (hw.h); the first call to
 * gpuVBlank() turns those off.
 *
 * Environment:
 *   XG_HEADLESS=1          no swapchain (render offscreen); also chosen when
 *                          the window has no Vulkan surface
 *   XG_DUMP_FRAMES=<dir>   write each displayed frame that differs from the
 *                          previous one as <dir>/frame_<vblank>.png (the
 *                          4:3 picture in VRAM); with a wide aspect also the
 *                          wide picture as wide_<vblank>.png and a line in
 *                          <dir>/wide.log (wide.c)
 *   XG_DUMP_RANGE=<list>   only inside these vblank ranges ("lo-hi", separated
 *                          by commas; the first frame of each is always
 *                          written), so long validation runs stay small;
 *                          "lo-hi/n": every n-th vblank from lo, each written
 *   XG_DUMP_VRAM=<list>    also write VRAM (vram_<vblank>.png and .bin) at
 *                          these vblanks ("all", or numbers separated by
 *                          commas); SIGUSR1 asks for one at the next vblank
 *                          (Windows: Ctrl+Break, SIGBREAK), into the
 *                          XG_DUMP_FRAMES directory or the working directory.
 *                          While the game thread is stuck (no vblank comes),
 *                          port/src/system/stall.c serves it from its own
 *                          thread: vram_<vblank>_stuck.png/.bin read through
 *                          a second device queue, wide_<vblank>_stuck.png
 *   XG_VK_VALIDATION=1     enable the Khronos validation layer. Its
 *                          synchronization checks see the draws' VRAM
 *                          accesses (storage images) only with
 *                          VK_KHRONOS_VALIDATION_VALIDATE_SYNC=1 and
 *                          VK_KHRONOS_VALIDATION_SYNCVAL_SHADER_ACCESSES_HEURISTIC=1
 *   XG_VK_DEVICE=<n|name>  use the n-th Vulkan device, or the first whose
 *                          name has this in it (any case: intel, nvidia)
 *   XG_TEST_INTERPOLATION_ALLOC_FAIL=1/2/3  fail after partial capture allocation
 *                          groups; tests cleanup, retry delay and recovery.
 *   XG_TEST_HI_WIDE_GROW_FAIL=1  force the overlap allocation to fail, testing
 *                          host-staged growth without changing the scale.
 *   XG_VK_NO_INTERLOCK=1   test the GPU ordering fallback on an interlock device
 *   XG_VK_NO_MEMORY_BUDGET=1 ignore VK_EXT_memory_budget: the hi-res wide
 *                          canvas's unused rows are trimmed to system memory
 *                          whatever the device heap's fill (else only when it
 *                          is 70% full; XG_TEST_HI_HEAP_PERCENT=n fakes the fill)
 *   XG_VK_FIFO=1           always present with FIFO (default: prefer mailbox,
 *                          with FIFO as the synchronized fallback)
 *   XG_VK_ACQUIRE_US=<n>   how long a vblank may wait for a swapchain image
 *                          (default 1000; a busy swapchain skips the frame)
 *   XG_SPLIT=1             show the PS1 picture on the left (1,30 for the
 *                          left 30%), or 2 for the whole picture
 *   XG_PRESENT_LOG=1       a line per vblank on stderr: what the game handed
 *                          over since the last one (DrawOTag, DrawPrim,
 *                          PutDispEnv, the display area), the acquire and
 *                          present results, the swapchain and the window
 *   XG_PRESENT_STALL=<n>   the stall guard: a visible window that got no new
 *                          picture for n vblanks in a row (default 120)
 *                          gets a new swapchain (every third time a new
 *                          surface too); said once, counted at exit; 0: off
 *   XG_PRESENT_TEST=leak@<vblank>[/<n>]  at that vblank (and every n
 *                          after it) hold back every swapchain image
 *                          (acquired, never presented), as a compositor that
 *                          keeps them all would: tests the stall guard
 *   XG_GP0_PROBE=x,y       log every GP0 command that may draw VRAM pixel x,y
 *   XG_DUMP_PRESENT=<dir>  write the image presented in the window (the
 *                          display options and the note applied) as
 *                          <dir>/present_<vblank>.png when it changes;
 *                          XG_DUMP_RANGE applies. Without a window
 *                          (XG_HEADLESS) it is drawn offscreen at the
 *                          window's size (XG_WINDOW_WIDTH/HEIGHT)
 *
 * Display options (aspect, scale, present_filter, present_movie_filter,
 * widefill, fullscreen, the window's size and position) come from
 * settings.ini and XG_ASPECT, XG_SCALE, XG_PRESENT_FILTER, XG_WIDEFILL,
 * XG_FULLSCREEN...: see present.c. True widescreen
 * (wide aspects): wide.c, include/pc_wide.h, and its XG_WIDE_MODES,
 * XG_WIDE_GUARD, XG_WIDE_LOG, XG_WIDE_NOSHIFT.
 */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct SDL_Window;
union SDL_Event;

/* The GPU layer's start, on the thread that runs the game (main.c; the GPU
 * tests): the Vulkan device for the window (NULL: headless), VRAM and the
 * packs chosen. 0 when there is no usable device. gpuShutdown ends it (quit.c
 * quitShutdown), also after a lost device. */
int gpuInit(struct SDL_Window* window);
void gpuShutdown(void);

/* Why gpuInit failed (vk.c), for the message the player sees (main.c, xg-4w3us): its kind; the GPU it looked
 * at and that GPU's Vulkan version ("1.1"), or the loader's; and what is missing, in Vulkan's own names (a
 * version, a feature or an extension: not translated), or the call the driver refused (vkCreateDevice ...).
 * GPU_FAIL_DAMAGED: the program's own file is damaged, lacks its name (spv_pack.h).
 * GPU_FAIL_NO_MEMORY: there was no memory to unpack the shaders. */
enum {
    GPU_FAIL_NONE, GPU_FAIL_NO_VULKAN, GPU_FAIL_NO_DEVICE, GPU_FAIL_UNSUITED, GPU_FAIL_REFUSED, GPU_FAIL_DAMAGED,
    GPU_FAIL_NO_MEMORY
};
typedef struct {
    int kind;
    char device[256], version[16], lacks[160];
} GpuFailure;
const GpuFailure* gpuFailure(void);
/* ... as the player is told it (libgpu.c): what is wrong and what may help, through translate (main.c: l10nText;
 * NULL: English). */
void gpuFailureMessage(char* out, size_t size, const char* (*translate)(const char*));

/* How the device takes the renderer's Vulkan 1.3 calls (vk_compat.c), for F1 > About and reports: "" when all
 * its own, else e.g. "render passes, Vulkan 1.0 barriers, SPIR-V 1.3" (Vulkan's terms: not translated). */
const char* gpuVulkanCompat(void);

/* main.c, once before the game starts: the scene's multisampled pipelines
 * built on a thread of their own (vk.c), the packs' indexes read (texture
 * packs, texture_pack.c) and, when a library is in use (texturePackLibraries),
 * its GPU cache and upload room made (vk.c), so none of it happens in a
 * picture's vblank. */
void gpuPrepareSceneMsaa(void);
void texturePackPrepare(void);
int texturePackLibraries(void);
void gpuPackPrepare(void);

/* Show the current display area (vertical blank). Called by the vblank
 * interrupt of port/src/system on the game thread. */
void gpuVBlank(void);

/* Write VRAM now as <path>.png (8-bit RGB) and <path>.bin (raw 16-bit). */
void gpuDumpVram(const char* path);

/* For port/src/system/stall.c, on its own thread while the game thread is
 * stuck: one line on the display and the present path, and SIGUSR1's dump
 * if one is waiting (returns 1 when it wrote it). */
void gpuDescribe(char* out, size_t size);
int gpuServeStalledDump(void);

/* Copy the current VRAM (1024x512 halfwords) to dst, waiting for drawing
 * (NULL: only bring the CPU copy up to date). */
void gpuReadVram(uint16_t* dst);

/* Overlays drawn over the picture by the present pass: the settings menu
 * (port/src/ui) and the extras (port/src/extras), registered by main.c, so
 * the GPU layer knows nothing of either. The device they draw with (Vulkan
 * handles as pointers: no Vulkan header here): */
typedef struct {
    void* getInstanceProcAddr; /* PFN_vkGetInstanceProcAddr */
    void* instance;            /* VkInstance */
    void* physical;            /* VkPhysicalDevice */
    void* device;              /* VkDevice */
    unsigned queueFamily;
    void* queue;               /* VkQueue */
} GpuOverlayDevice;
/* Each part may be NULL.
 *   ready     the device, once it exists (at once if it already does)
 *   record    its part of the present pass: cmd a VkCommandBuffer inside the
 *             pass's rendering, w x h the target, format its VkFormat,
 *             movieRect where a movie pack's picture is (x, y, w, h; NULL: none)
 *   isOpen    1 while it is open: every picture is then presented anew (the
 *             compositor's copy is not kept), with no HDR highlights
 *   shutdown  its end, before the device's
 *   recordPicture  record's place in a saved picture (gpuPictureTake), at
 *             whatever size that has: only what the player wants in the file
 * Drawn in the order added; shut down in the reverse order. At most
 * GPU_OVERLAYS; the struct is kept, not copied. */
typedef struct {
    void (*ready)(const GpuOverlayDevice* dev);
    void (*record)(void* cmd, int w, int h, int format, const int* movieRect);
    int (*isOpen)(void);
    void (*shutdown)(void);
    void (*recordPicture)(void* cmd, int w, int h, int format);
} GpuOverlay;
#define GPU_OVERLAYS 4
void gpuOverlayAdd(const GpuOverlay* overlay);

/* For port/src/system: hw.c, how much of the game thread's time since ns
 * (SDL_GetTicksNS) the hi-res canvas's latest burst of work took (seconds; 0
 * when it ended before ns); displaylock.c, the vblank lock turned on or off
 * (a new swapchain at the next picture); sweeplog.c, a marker line in the
 * XG_GPU_TRACE trace (libgpu.c); retailmem.c, the 15 words of the last
 * drawing environment's packet, as LIBGPU keeps them (all ones before the
 * first one). */
double gpuStallSince(uint64_t ns);
void gvkPresentModeChanged(void);
void gpuTraceNote(const char* text);
const uint32_t* gpuLastDrawEnvCode(void);

/* The keep around the 60 Hz Battling's picture between (vram.c; the game's
 * port/src/game/battling/between.c drives it, savestate.c asks about it):
 * the VRAM bookkeeping kept and put back (vramBookkeepingHeld: kept now);
 * the tiles the picture writes kept before their first write (vramKeepBegin:
 * 0 when they cannot be; vramKeepRect: these eagerly) until vramKeepEnd;
 * then the changed ones handed out as runs of tiles in a row, packed into out
 * (vramKeepChanged, from *index = 0 until it returns 0; vramKeepBytes: the
 * bytes the keep took). */
void vramBookkeepingKeep(void);
void vramBookkeepingPutBack(void);
int vramBookkeepingHeld(void);
int vramKeepBegin(void);
void vramKeepRect(int x, int y, int w, int h);
void vramKeepEnd(void);
int vramKeepChanged(int* index, int* x, int* y, int* w, int* h, uint16_t* out);
unsigned long long vramKeepBytes(void);

/* A frame of the settings menu (port/src/ui) while the game is paused: the
 * last vblank's picture shown again with the menu over it. shot: also write
 * it as <shot>.png (XG_DUMP_PRESENT's directory). */
void gpuPresentMenu(const char* shot);
/* Once per long pause, then before restarting the clock. Only a shown
 * menu has already invalidated smooth motion's captured pictures. */
void gpuPauseMemory(int paused, int menu);
#ifdef PSYQ_H /* DISPENV is an anonymous typedef in the game's header */
void gpuSelectDrawn(DISPENV* shows); /* as below, without showing it */
void gpuPresentDrawn(DISPENV* shows, const char* shot);
#endif
/* Leave the last picture on screen until a display change shows one drawn
 * after this call, for at most twenty vblanks. What the game shows before
 * that was put back in the console's own resolution. */
void gpuHoldDrawn(void);
/* The shown picture, w x h, as a 15-bit texture: the open menu with the game
 * behind it, or the game's picture alone. 0: none was taken. */
int gpuCaptureMenu15(uint16_t* pixels, int w, int h);
int gpuCaptureGame15(uint16_t* pixels, int w, int h);
/* The game's picture as the player sees it, without the menu, notices and
 * button labels: drawn again at times (1, 2 or 4) the window's own size, or
 * at the largest size of that shape the device and its memory allow. Only
 * the picture's visible part, never the bars around it. Returns w * h * 3
 * bytes of RGB, the caller's to free() or to hand to pictureSave
 * (system/picturefile.h). NULL: nothing to take (display off, no device, no
 * memory). Game thread only, at a vblank or in a pause's loop; what the
 * window shows stays as it is. */
uint8_t* gpuPictureTake(int times, int* w, int* h);

/* Game code run outside the game (the extras' sandbox, port/src/extras):
 * while a capture is set, what the game hands LIBGPU goes to it instead of
 * the GPU: VRAM transfers (LoadImage, StoreImage, MoveImage, ClearImage) and
 * GP0 packets (DrawOTag, DrawOTagEnv, DrawPrim; PutDrawEnv as its DR_ENV
 * words). PutDispEnv is ignored, and no draw-done callback is queued. VRAM,
 * the picture and the wide picture stay as the paused game left them. Rects
 * arrive clamped as LIBGPU clamps them. NULL: back to the GPU. */
typedef struct GpuCapture {
    void* user;
    void (*load)(void* user, int x, int y, int w, int h, const uint16_t* src);
    void (*store)(void* user, int x, int y, int w, int h, uint16_t* dst);
    void (*move)(void* user, int sx, int sy, int dx, int dy, int w, int h);
    void (*fill)(void* user, int x, int y, int w, int h, uint32_t rgb);
    void (*gp0)(void* user, const uint32_t* words, int count);
} GpuCapture;
void gpuSetCapture(const GpuCapture* capture);

/* ---- display options and the window (present.c) ---- */

/* The game's window, as settings.ini left it (size, position, fullscreen). */
struct SDL_Window* presentCreateWindow(const char* title);

/* A notice, 2 to 6 s by its length from the first picture it is on: the
 * game's message window in the window's top-left corner (the settings menu's
 * overlay draws it with the disc's frame and dialogue font, opening and
 * closing as the game's windows do), else one line of the corner's own bitmap
 * font. fmt (printf) and why (a short reason on a second line) are English,
 * short, and translated: tools/l10n.py extracts these functions' literals, the
 * window shows them in the menu's language, the log ("present: ...") and the
 * bitmap in English. The same notice again while it shows keeps it up (a held
 * rewind).
 * These answer what the player just did (a hotkey, a state saved): shown at
 * once, in the place of the one showing (notice.h). A notice that comes by
 * itself is presentNoticeInTurn's. */
void presentNotice(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void presentNoticeWhy(const char* why, const char* fmt, ...) __attribute__((format(printf, 2, 3)));
/* One that comes by itself (at the start, from work in the background; why
 * NULL: none): it waits while another shows, the oldest first, at most four
 * of them. seconds: how long it shows, 0 by its length. Returns its number for
 * presentNoticeEnd, which takes it back once it is of no use (0: no notice). */
unsigned presentNoticeInTurn(int seconds, const char* why, const char* fmt, ...) __attribute__((format(printf, 3, 4)));
void presentNoticeEnd(unsigned number);
/* fmt's second line (after a '\n'), when presentNotice has one, is the
 * reason's (a value in it: "Slot %d: %s\n%s"); NC_() text works too (the log
 * leaves its context out). presentNoticeText: text and why
 * (NULL: none) strings marked N_() elsewhere, as they are (no printf). */
void presentNoticeText(const char* text, const char* why);
/* fmt with one %s, value: a label marked N_() (as the settings menu names a
 * value: "Filter: %s", "Sharp"), both translated; why a reason, or NULL. */
void presentNoticeValue(const char* fmt, const char* value, const char* why);
/* One shown as it is: a name, or text already in the menu's language. */
void presentSetMessages(int enabled); /* corner notices only, including the bitmap fallback */
void presentShowNote(const char* text);
/* For the settings menu's overlay (ui/menu.cpp): 1 with the notice to draw
 * now, whose time runs from the first such call (so only when it is drawn);
 * from its endNs on it closes. With out NULL, whether there is one, drawn yet
 * or not. presentNoticeHidden: a picture that covers the corner instead (the
 * extras). presentNoticeDrawer(1) while the overlay draws it (no bitmap line
 * then), and the present pass's held picture is not kept while there is one
 * (presentNoticeActive). */
typedef struct {
    char text[256], why[256];
    uint64_t openedNs, endNs, nowNs; /* SDL_GetTicksNS: its window opened, its time over, now */
    int below; /* performance panel bottom in target pixels (0 even with a bitmap note alone) */
} PresentNotice;
int presentNoticeGet(PresentNotice* out);
void presentNoticeHidden(void);
int presentNoticeActive(void);
void presentNoticeDrawer(int ui);
/* For the title card, the bottom of the performance panel or a lone bitmap
 * note in target pixels (0 if neither is drawn). */
int presentPanelBottom(void);
/* Game thread: keep presenting through a title's animation (SDL_GetTicks,
 * 0 clears it), even over a picture that does not change. */
void presentTitleCardUntil(uint64_t untilMs);
/* Game thread: keep presenting while an achievement toast or indicator animates
 * (SDL_GetTicks, UINT64_MAX while held, 0 clears it). */
void presentAchievementsUntil(uint64_t untilMs);

/* Hotkeys (port/src/system/pad.c): each changes an option, writes
 * settings.ini and shows a notice (presentNotice). */
void presentCycleAspect(void);      /* F3: 4:3 TV, 4:3 fill, 1:1, 16:9, 16:10, 21:9, 32:9 */
void presentCycleScale(void);       /* F4: fit, integer, stretch */
void presentCycleFilter(void);      /* F5: nearest, linear, sharp, bicubic, xbr */
void presentCycleFill(void);        /* F6: widefill bars, zoom, blur */
void presentToggleFullscreen(void); /* F11, Alt+Enter */

/* The window's events (moved, resized, fullscreen), kept for settings.ini. */
void presentWindowEvent(const union SDL_Event* e);

/* The settings menu (port/src/ui): the options as they are, and setting
 * them (written to settings.ini at once, applied from the next picture). */
const char* presentAspectText(void);       /* "4:3tv", "4:3fill", "1:1", "16:9", ..., or a custom "w:h" */
int presentSetAspectText(const char* text); /* 0: not an aspect (w:h at least 4:3 wide, or 1:1) */
int presentScaleMode(void);                /* 0 fit, 1 integer, 2 stretch */
void presentSetScale(int mode);
int presentFilter(void);                   /* PRESENT_FILTER_* */
void presentSetFilter(int filter);
int presentMovieFilter(void);              /* 24-bit pictures (movies): PRESENT_FILTER_SAME or one */
void presentSetMovieFilter(int filter);
int presentFillMode(void);                 /* widefill: 0 bars, 1 zoom, 2 blur */
void presentSetFill(int mode);
int presentExpandedVertical(void);
void presentSetExpandedVertical(int on);
/* TV colour (tvcolor.h, xg-bdf9): on or off, the set's white in kelvin, its
 * phosphors (0 a CRT's, 1 the display's), the tint in degrees, the
 * saturation and the red (0), green (1) and blue (2) beams' drive in percent.
 * Each setter writes settings.ini; the picture changes at once. */
int presentTvColorOn(void);
void presentSetTvColorOn(int on);
/* The filter, TV colour (0, 1) and shader preset (0: none) of the photo being
 * made, only for what is drawn. -1: as set. */
void presentTry(int filter, int tvColor, int shader);
void presentTried(int* filter, int* tvColor, int* shader);
int presentTvWhite(void);
void presentSetTvWhite(int kelvin);
int presentTvPhosphors(void);
void presentSetTvPhosphors(int which);
int presentTvTint(void);
void presentSetTvTint(int degrees);
int presentTvSaturation(void);
void presentSetTvSaturation(int percent);
int presentTvDrive(int beam);
void presentSetTvDrive(int beam, int percent);
/* fullscreen's value when settings.ini has none. On by default on Android, where a
 * windowed app keeps the status bar and the taskbar or navigation bar over the
 * picture and the touch pad (xg-mrj.3.18); fullscreen there is SDL's immersive
 * mode, and a swipe shows the bars for a moment. */
#ifdef __ANDROID__
#define PRESENT_FULLSCREEN_DEFAULT 1
#else
#define PRESENT_FULLSCREEN_DEFAULT 0
#endif
int presentSetFullscreen(int on);          /* 0 if the window could not change */
void presentSetWindowSize(int w, int h);   /* the window when not fullscreen */
struct SDL_Window* presentWindow(void);
int gpuPresentFormat(void); /* the VkFormat of the composition pass; 0 before there is one */
int gpuHdrRequested(void);
void gpuSetHdrRequested(int on);
int gpuHdrAvailable(void);
int gpuHdrActive(void);
void gpuHdrDisplayChanged(void);
#define GPU_HDR_PAPER_WHITE_MIN 80
#define GPU_HDR_PAPER_WHITE_MAX 600
#define GPU_HDR_PAPER_WHITE_DEFAULT 126
#define GPU_HDR_HIGHLIGHT_DEFAULT 25
int gpuHdrPaperWhite(void);
void gpuSetHdrPaperWhite(int nits);
int gpuHdrHighlightStrength(void);
void gpuSetHdrHighlightStrength(int percent);
/* A point of the window's target (pixels) in the last picture's display
 * area: 0,0 its top left, its width x height the 4:3 picture; a wide
 * picture's margins below 0 and beyond the width (mouse.c). 0: no picture. */
int presentWindowToDisplay(float x, float y, float* dx, float* dy);
/* The inverse, from display pixels to the window's target. 0: no picture. */
int presentDisplayToWindow(float dx, float dy, float* x, float* y);
/* Visible part of the picture in target pixels (x,y,w,h), after clipping
 * a zoomed picture. Returns 0 when there is no visible picture. */
int presentPictureRect(int rect[4]);
/* The last window picture actually used integer scaling (it had room for a whole step). */
int presentPictureInteger(void);

/* The aspect setting (aspect=, XG_ASPECT): its kind, and w:h (4:3, 1:1 or
 * the wide shape asked for, e.g. 16:9). The widescreen renderer reads it. */
#define PRESENT_ASPECT_4_3_TV 0   /* a TV's picture: its size and place in the 4:3 frame */
#define PRESENT_ASPECT_SQUARE 1   /* square pixels */
#define PRESENT_ASPECT_WIDE 2     /* wider than 4:3 */
#define PRESENT_ASPECT_4_3_FILL 3 /* the display area fills 4:3 */
int presentAspect(int* w, int* h);

/* present_filter (present.c, shaders/filters.glsl). */
#define PRESENT_FILTER_SAME (-1)  /* present_movie_filter only: as present_filter */
#define PRESENT_FILTER_NEAREST 0  /* exact: sharp pixels */
#define PRESENT_FILTER_LINEAR 1   /* bilinear */
#define PRESENT_FILTER_SHARP 2    /* area: crisp, even pixels at any scale */
#define PRESENT_FILTER_BICUBIC 3  /* smooth (Catmull-Rom) */
#define PRESENT_FILTER_XBR 4      /* smoothed edges in pixel art */
#define PRESENT_FILTER_COUNT 5

/* GPU ordering (hires.c, vk.c). Keep the legacy numeric choices for settings
 * and saved presets. Hardware interlock takes precedence in every mode. */
enum { GPU_ORDERING_AUTO = -1, GPU_ORDERING_SPLIT = 0, GPU_ORDERING_FALLBACK = 1 };
typedef enum {
    GPU_ORDERING_INACTIVE,
    GPU_ORDERING_INTERLOCK,
    GPU_ORDERING_TILE,
    GPU_ORDERING_TILE_AND_COMPUTE,
    GPU_ORDERING_COMPUTE,
    GPU_ORDERING_SPLIT_ACTIVE,
    GPU_ORDERING_FALLBACK_UNAVAILABLE,
} GpuOrderingStatus;
int gpuOrderingMode(void);
void gpuSetOrderingMode(int mode);
GpuOrderingStatus gpuOrderingStatus(void);

/* The hi-res copy (hires.c): upscale= and upscale_color= in settings.ini,
 * written at once, applied from the next picture. */
enum { HIRES_UPSCALE_AUTO = 0, HIRES_UPSCALE_FIT = 13 };
int hiresUpscale(void);          /* 1 exact (default), 2..12 fixed, or one of the modes above */
void hiresSetUpscale(int v);
int hiresFits(int n);           /* the finest fixed choice up to n that this device has room for (1: none) */
int hiresGpuBudget(void);       /* Auto GPU budget in ms; 0 disabled (default), 1..50 */
void hiresSetGpuBudget(int ms);
void hiresToggleUpscale(void);   /* Shift+F4: exact 1x <-> the upscaled choice (auto at first), with a note */
int hiresColor(void);            /* 0 true colour, 1 15-bit PS1 dither, 2 15-bit fine dither, 3 raw 8-bit */
void hiresSetColor(int c);
int hiresScaleNow(void);         /* the copy's N now; 1: the exact picture */
/* One larger photo: 2 or 4 times as fine, then 0 to return to the
 * screen. If an effect didn't fit, try the next smaller scale. */
int hiresPhoto(int times);
int hiresPhotoSmaller(void);
int hiresHasCopy(void);          /* there is a copy, if only at 1x: art packs draw into nothing else */
int hiresSceneScale(void);       /* 0 matches the copy, 1..12 caps the 3D scene's raster */
void hiresSetSceneScale(int scale);
int hiresSceneScaleNow(void);
const char* hiresSceneScaleStatus(void);
int hiresSceneMsaa(void);
void hiresSetSceneMsaa(int samples);
int hiresSceneMsaaSupported(int samples);
int hiresSceneMsaaNow(void);
/* scene_msaa_exact: 1 multisamples the scene on every device. 0 (the default) lets a device that
 * orders pixels through the lists smooth the scene's edges from its geometry instead (vk.c
 * gvkSceneEdges): about a third of the picture's time there, and not the same pixels at edges. */
int hiresSceneMsaaExact(void);
void hiresSetSceneMsaaExact(int on);
/* Scene MSAA is on and this device smooths the edges instead of multisampling. */
int hiresSceneEdgesNow(void);
const char* hiresSceneMsaaStatus(void);
int hiresAnisotropy(void);
void hiresSetAnisotropy(int value);
int hiresAnisotropyNow(void);
const char* hiresAnisotropyStatus(void);
void hiresSceneSize(int* width, int* height);
int hiresSlivers(void);
void hiresSetSlivers(int on);
int hiresPrecision(void);
void hiresSetPrecision(int on);
int hiresPerspective(void);
void hiresSetPerspective(int on);
int hiresCoarseLarge(void);
void hiresSetCoarseLarge(int on);
int hiresCpuEffects(void);
void hiresSetCpuEffects(int on);
int hiresSeamGuard(void);
void hiresSetSeamGuard(int on);
/* A live comparison only. The selected effects and the render targets stay in place. */
int sceneEffectsHidden(void);
void sceneHideEffects(int hidden);
/* scene.c: depth of field in fields (the Enhanced engine; settings
 * depth_of_field=off|subtle|medium|strong, depth_of_field_focus=
 * narrow|normal|wide). sceneDofStatus: why it is not showing, or NULL. */
int sceneDof(void);              /* 0 off (default), 1 subtle, 2 medium, 3 strong */
void sceneSetDof(int level);
int sceneDofFocus(void);         /* 0 narrow, 1 normal (default), 2 wide */
void sceneSetDofFocus(int range);
int sceneDofDialogue(void);      /* depth_of_field_dialogue: 1 on (default), 0 off: focus on whoever speaks */
void sceneSetDofDialogue(int on);
int sceneDofBattle(void);        /* depth_of_field_battle: keep the acting fighter and targets sharp (default off) */
void sceneSetDofBattle(int on);
const char* sceneDofStatus(void);
/* Scene lighting in fields (the Enhanced engine; settings lighting and glow,
 * each off|subtle|medium|strong). sceneLightingStatus: why neither is
 * showing, or NULL. */
int sceneLighting(void);         /* 0 off (default), 1 subtle, 2 medium, 3 strong */
void sceneSetLighting(int level);
int sceneLightCharacters(void);  /* lighting_characters: 1 on (default), 0 off: the characters take the lighting too */
void sceneSetLightCharacters(int on);
int sceneGlow(void);
void sceneSetGlow(int level);
int sceneShadows(void);          /* shadows: 0 off (default) .. 3 strong */
void sceneSetShadows(int level);
int sceneFog(void);              /* fog: 0 off (default) .. 3 strong */
void sceneSetFog(int level);
int sceneGrade(void);            /* color_grade: 0 off (default) .. 3 strong */
void sceneSetGrade(int level);
int sceneSunGlare(void);         /* sun_glare: 0 off (default) .. 3 strong (outdoors by day) */
void sceneSetSunGlare(int level);
int sceneFootstepDust(void);     /* particles_footsteps: 1 on (default), 0 off: footstep dust, with particles */
void sceneSetFootstepDust(int on);
int sceneParticlesPlace(void);   /* particles_place: 0 off (default), 1 on: the place's own particles, with particles */
void sceneSetParticlesPlace(int on);
int sceneGradeArea(void);        /* color_grade_area: 1 on (default), 0 off: the grade leans into the room's colour */
void sceneSetGradeArea(int on);
int sceneParticles(void);        /* particles: 0 off (default) .. 3 strong (fields, battles, the world map) */
void sceneSetParticles(int level);
int sceneParticleSize(void);     /* particle_size: 0 small (default), 1 medium, 2 large */
void sceneSetParticleSize(int size);
int sceneVignette(void);         /* vignette: 0 off (default) .. 3 strong */
void sceneSetVignette(int level);
int sceneContrastKeep(void);     /* contrast_keep: 0 off (default) .. 3 strong: the scene effects keep the game's range */
void sceneSetContrastKeep(int level);
int sceneTrueBlacks(void);        /* true_blacks: 0 off (default), 1 gentle, 2 deep */
void sceneSetTrueBlacks(int level);
int sceneMatteEnvironments(void); /* matte_environments: 0 off (default) .. 3 strong, scenery */
void sceneSetMatteEnvironments(int level);
int sceneMatteCharacters(void);   /* matte_characters: the same levels for character sprites */
void sceneSetMatteCharacters(int level);
enum { SCENE_GRAIN_MATTE = 4 }; /* 0 off .. 3 strong, 4 follow the corresponding matte (default) */
void sceneSetFilmGrainEnvironments(int level);
void sceneSetFilmGrainCharacters(int level);
int sceneBokeh(void);            /* bokeh: 0 off (default) .. 3 strong: highlights in the blur open into discs */
void sceneSetBokeh(int level);
int sceneMetalSheen(void);       /* metal_sheen: 0 off (default) .. 3 strong: a highlight on what the game lights itself */
void sceneSetMetalSheen(int level);
int sceneWaterGlints(void);      /* water_glints: 0 off (default) .. 3 strong: the sea and pools sparkle */
void sceneSetWaterGlints(int level);
int sceneReflections(void);      /* reflections: 0 off (default) .. 3 strong: water and polished floors */
void sceneSetReflections(int level);
int sceneTiltShift(void);        /* tilt_shift: 0 off (default) .. 3 strong (fields and the world map) */
void sceneSetTiltShift(int level);
int sceneLightShafts(void);      /* light_shafts: 0 off (default) .. 3 strong (fields and the world map) */
void sceneSetLightShafts(int level);
int sceneCloudShadows(void);     /* cloud_shadows: 0 off (default) .. 3 strong (the world map, fields outdoors) */
void sceneSetCloudShadows(int level);
int sceneLeafShadows(void);      /* leaf_shadows: 0 off (default) .. 3 strong (forests by day, in place of the clouds') */
void sceneSetLeafShadows(int level);
int sceneLampHalos(void);        /* lamp_halos: 0 off (default) .. 3 strong (indoors, at night and in battles) */
void sceneSetLampHalos(int level);
int sceneLampShadows(void);      /* lamp_shadows: 0 off (default) .. 3 strong (indoors, at night and in battles) */
void sceneSetLampShadows(int level);
int sceneFirelight(void);        /* lighting_firelight: 1 on (default), 0 off: fires flicker, with lighting and glow */
void sceneSetFirelight(int on);
const char* sceneLightingStatus(void);
/* A level setting above as set (its settings.ini key: depth_of_field, glow, ...), whichever
 * engine runs: the setting's level, or -1 for an unknown key. The getters above give what the scene
 * draws, 0 in the Original engine; the settings menu and its presets read this. */
int sceneLevelSetting(const char* key);
/* Sets one whose levels are off to strong. */
void sceneSetLevel(const char* key, int level);
/* The same key's level in the photo being made. -1: as set. Drawn from the
 * held moment's next picture on and never saved. No key: all as set, for the
 * last put-back. sceneTriedLevel: that level, or -1. */
void sceneTryLevel(const char* key, int level);
int sceneTriedLevel(const char* key);
/* 1: draw the held moment again. Keep contrast hasn't settled on the levels
 * tried (40 pictures at most), or their shaders are still being compiled. */
int sceneTrySettling(void);

/* Texture filters in the enhanced display copy, independently per class
 * (PC_TEX_* in pc_wide.h). Nearest is the default for every class. */
#define TEXTURE_FILTER_NEAREST 0
#define TEXTURE_FILTER_LINEAR 1
#define TEXTURE_FILTER_EDGE 2
#define TEXTURE_FILTER_COUNT 3
/* Not choices: internal display-copy filters for smooth-edged overlays
 * (textureGlyphSmooth) and footprint-filtered scaled cel sprites; their outer
 * edges blend by coverage via textCover. */
#define TEXTURE_FILTER_TEXT_SMOOTH 3
#define TEXTURE_FILTER_CEL_SMOOTH 4
int textureFilter(int kind);
int textureTurnPortraitFilter(void);
void textureSetFilter(int kind, int filter);
const char* textureFilterKey(int kind);
int textureInterfaceFilter(void);
void textureSetInterfaceFilter(int filter);
int textureHudUpscale(int battle);
void textureSetHudUpscale(int battle, int scale);
int textureHudScale(int kind);
int textureCelScale(int kind);
const char* textureCelRoot(void);
const char* textureCelStatus(void);
int textureCelCount(int scale); /* the sprites its sprites.txt files name at 2, 4 or 8 times (0: at any) */
void textureCelSetRoot(const char* root);
void textureCelReload(void);
int textureAppearance(int kind);
int textureUseSpriteCel(int kind); /* Sprites -> Cel 8x: the field sprite cel library */
int textureSetAppearance(int kind, int mode);
void textureFreezeAppearances(void);
void textureAppearanceReload(void); /* settings.ini's texture keys read again (the menu's Undo wrote them back) */
int textureUsePack(int kind);
int texturePackActive(void); /* the texture pack or a Beetle PSX HW pack is in use */
int texturePacksDrawn(void); /* some kind of picture is drawn from a pack (hires.c's Auto) */
int texturePackBeetleEnabled(void);
int textureUseGlyphs(int kind);

/* Pre-shader per-class visual modifiers (upstream of present_shader / CRT
 * shader chains; port/src/gpu/texture_filter.c, shaders/hires.frag). */
enum {
    PRE_PIXELATE_OFF = 0,
    PRE_PIXELATE_1X  = 1,
    PRE_PIXELATE_2X  = 2,
    PRE_PIXELATE_4X  = 3,
    PRE_PIXELATE_COUNT = 4
};
enum {
    PRE_BLUR_NEAREST     = 0,
    PRE_BLUR_BILINEAR    = 1,
    PRE_BLUR_SOFT        = 2,
    PRE_BLUR_SOFT_STRONG = 3,
    PRE_BLUR_COUNT       = 4
};
enum {
    PRE_PS1_COLOR_OFF       = 0,
    PRE_PS1_COLOR_SUBTLE    = 1,
    PRE_PS1_COLOR_AUTHENTIC = 2,
    PRE_PS1_COLOR_COUNT     = 3
};
int texturePrePixelate(int kind);
void textureSetPrePixelate(int kind, int mode);
int texturePreBlur(int kind);
void textureSetPreBlur(int kind, int mode);
int texturePrePs1Color(int kind);
void textureSetPrePs1Color(int kind, int mode);
int texturePreEdgeSnap3d(void);
void textureSetPreEdgeSnap3d(int on);
void textureSetAllPrePixelate(int mode);
void textureSetAllPreBlur(int mode);
void textureSetAllPrePs1Color(int mode);
uint32_t texturePreModeBits(int kind);
int texturePreAnyActive(void);
int texturePreEverActive(void);
int texturePre3dRasterScale(void);

/* User-owned packs, scoped to the compiled disc version. Counters describe
 * actual lookups/loads since reload, not a directory-wide inventory. */
typedef struct {
    int enabled, entries;
    int glyphs, movies; /* it has a glyphs folder, a movies folder */
    size_t bytes;
    uint64_t loads, misses, invalid, draws, recolours, evictions;
    /* loads decoded on the game thread (the rest on the loader thread), of them sprite cels;
     * the sprite pack's room preload (pcSpritePackPreload): cels queued, cels drawn before
     * their decode finished (decoded there and then), cels left out (the cache budget) */
    uint64_t gameThreadLoads, celSync, celPreloads, celLate, celSkipped;
    /* sprite poses (texturePoseGet): loaded (any thread), of them on the pose loaders and on the game thread
     * (poseSync; poseLate: drawn before their queued decode finished, decoded there and then); queued by the
     * room preload or at a part's first drawn pose (posePartsSeen: those parts), left out (the pose cache's
     * budget), evicted */
    uint64_t poseLoads, poseLoader, poseSync, poseLate, posePreloads, posePartsSeen, poseSkipped, poseEvictions;
    /* field texture pages (the big replacements, above ASYNC_FROM; xg-hbc.27): installed (any thread), of them
     * decoded on the loader threads and on the game thread (pageSync: texture_pack_sync, or first needed in a
     * room's first frames); queued by the room preloads (rooms.txt, at the field load); drawn while still
     * loading in a room's first frames and waited for or taken over (pageWaits, pageWaitUs in all, the worst
     * room's pageWaitWorstUs; roomsOverBudget: rooms whose waits reached the 50 ms bound), drawn as the
     * original while loading (pageNative: first needed later in the room, or past the bound) */
    uint64_t pageLoads, pageLoader, pageSync, pagePreloads, pageWaits, pageWaitUs, pageWaitWorstUs, roomsOverBudget, pageNative;
    char name[128], author[128], message[256];
} TexturePackStats;
/* The sprite pack's room preload (parts.tsv, npcs.tsv beside its pack.ini; tools/field_sprite_index.py):
 * the cels of field `field`'s NPC slot `npc` (-1: every slot of the field) queued for the loader thread as
 * the field loads (initFieldData), so none is decoded on the game thread at its first draw. texturePackPreloadPending:
 * installs the finished loads (game thread) and gives the cels still decoding. */
void pcSpritePackPreload(int field, int npc);
/* npc -1 (the field load) also starts the texture pack's room pages (rooms.txt) on its loader threads, so they
 * are ready by the room's first frame; a page still loading when a room's first frames draw it is waited for
 * (bounded; xg-hbc.27). texture_pack_sync=1 (XG_TEXTURE_PACK_SYNC=1, a debug switch): every page decodes on
 * the game thread as it is asked for, the picture the background loads must give. */
/* The current party's character ids (0xFF: an empty slot), given just before pcSpritePackPreload(field, -1):
 * that preload also queues the party's field dolls' poses and cels (poses.tsv's member column; parts.tsv). */
void pcSpritePackParty(int a, int b, int c);
/* texturePackPreloadPending: cels and poses still decoding. texturePackPoseCache: the pose cache's bytes now,
 * its peak and its budget (the sprite pack's pack.ini cache_mb). */
int texturePackPreloadPending(void);
void texturePackPoseCache(size_t* bytes, size_t* peak, size_t* limit);
const char* texturePackRoot(void);
const char* texturePackVersion(void);
/* A library's version folder, <root>/<texturePackVersion()>, written to out; with only the other disc's
 * folder there, that one: texture, sprite, glyph and portrait pictures are keyed by texture content, and
 * the two releases share most of it (every field, sprite and portrait), so a library made from either
 * disc draws on both, and what one release has alone stays native. 0 when neither folder exists. Cel HUD
 * sets (by VRAM position) and movies (by stream) keep their own disc's folder. */
int texturePackVersionDir(const char* root, char* out, size_t size);
/* XG_PACK_MISSES=<file> (pack coverage audits, xg-g0ra.1): one line for each picture a library was asked
 * for and lacks, at its first miss (again only after a reload or a cache eviction). texturePackAuditing:
 * that file is open; texturePackAudit: a line in it (printf format, no newline). */
int texturePackAuditing(void);
void texturePackAudit(const char* fmt, ...);
void texturePackSetRoot(const char* root);
void texturePackReload(void);
void texturePackStats(TexturePackStats* out);
/* A Beetle PSX HW replacement pack (texture_beetle.c; docs/BEETLE_PACKS.md): beetle_pack=<the
 * folder of '<upload>-<palette>.png' files> (none or empty: off), drawn wherever a category uses
 * the texture pack. beetle_pack_order: ours (default: our packs' images win where both have one)
 * or beetle. Its images share the pack cache (at least beetle_pack_cache_mb, default 768, on Android 512). */
typedef struct {
    int enabled, files, first;
    uint64_t loads, misses, invalid;
    uint64_t again;     /* of the loads: of images read before, that had been thrown out of the cache */
    uint64_t ahead;     /* images decoded as their uploads came, before anything drew them */
    uint64_t aheadReady, aheadLate, aheadLeft; /* of those: ready at the first draw, not ready; at first without room */
    char message[256];
} BeetlePackStats;
const char* texturePackBeetleRoot(void);
/* The folder of such a pack's files in `folder`: that folder, or one in it (a pack unpacks into a folder named after
 * the game, the first by name if there are several); 0 when neither holds any. */
int texturePackBeetleIn(const char* folder, char* out, size_t size);
void texturePackBeetleSetRoot(const char* root);
int texturePackBeetleFirst(void);
void texturePackBeetleSetFirst(int first);
void texturePackBeetleStats(BeetlePackStats* out);
/* The A/B comparison (port/src/ui/diagnostics.cpp's hotkey): 0 withholds every
 * replacement (texture, sprite cel and pose, glyph, Cel HUD, portrait packs)
 * without unloading anything, 1 shows them again (the default). */
void textureReplacementsShow(int on);
int textureReplacementsShown(void);
const char* textureSpritePackRoot(void); /* the sprite library's folder (pack.ini), "" when none */
const char* textureGlyphPackDir(void);   /* the glyph library's version folder, "" when none */
/* vk.c: the GPU time per vblank without XG_GPU_TIMING (timestamp queries; 0 when the
 * device has none): collect on or off; the last vblank's total and per kind of pass
 * (vk.c's GT_* order: draw, wide, hires, hiwide, hiutil, copy, present, ...), 0 before one. */
int gvkGpuTimingCollect(int on);
int gvkGpuTimingLast(double* total, double* kinds, int count);
const char* textureDumpRoot(void);
void textureDumpSetRoot(const char* root);
int textureDumpEnabled(void);
const char* textureDumpStatus(void);

int textureGlyphsEnabled(void);
void textureSetGlyphs(int enabled);
/* Enhanced text with smooth edges (text_smooth, on by default): the overlay's
 * outer edge is blended into the picture by coverage, the face and outline
 * mix where they meet; off keeps the hard 8x edges. */
int textureGlyphSmooth(void);
void textureSetGlyphSmooth(int on);
/* The text category's live choice (texture_filter.c registers it when its
 * settings load), so atlas pieces are kept whenever text uses glyphs. */
void textureGlyphPolicy(int (*textUsesGlyphs)(void));
typedef struct {
    uint64_t overlays, packGlyphs, invalidated;
    int ramRecords, pieces, cached;
    size_t sourceBytes, cacheBytes;
} TextureGlyphStats;
void textureGlyphStats(TextureGlyphStats* out);

#ifdef __cplusplus
}
#endif

#endif /* PORT_GPU_H */
