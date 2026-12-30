/*
 * The hidden hi-res copy (docs/PORT_UPSCALE.md; the user's decisions in bd
 * xg-htn.33): its settings, its N, and what it does with transfers. vk.c
 * keeps the copy's images and passes, gp0.c gives it each primitive's
 * triangles.
 *
 * The exact 1x VRAM stays the game's: StoreImage, CLUTs and 4- and 8-bit
 * texels come from it, and frame dumps, widecheck and the Redux comparisons
 * see it unchanged. The copy only ever receives: every draw, fill, copy and
 * upload, N times larger, and the window shows it.
 *
 * Settings (settings.ini; XG_<KEY> overrides, port/src/system/settings.h):
 *   upscale=1          PS1 resolution (default): no copy unless precision
 *                      is explicitly enabled
 *   upscale=fit        N from the window: the picture's height in window
 *                      pixels per PS1 line (868 / 216 = 4 in a 1868x965
 *                      window at 16:9); 1 means the exact path. At most 4 on
 *                      a GPU without fragment shader interlock (each overlap
 *                      ends a batch there)
 *   upscale=auto       fit to the window, with optional GPU timing feedback;
 *                      at least 2 while a kind of picture is drawn from a
 *                      pack (at 1 nobody can tell them from the game's own),
 *                      unless the GPU cannot keep the game's speed there
 *   upscale_gpu_ms=0   optional budget in ms per video frame for Auto only;
 *                      1..50, auto: 8 on integrated GPUs and 12 elsewhere;
 *                      unset: 8 on integrated GPUs and off elsewhere
 *   upscale=2..12      N fixed
 *   scene_render_scale=0    match N (default); 1..12 caps the scene's raster
 *   scene_msaa=0           off (default), or 2/4 coverage samples for the scene
 *   geometry_precision=0      PS1 integer vertices; 1 keeps
 *                             subpixel projected vertices, including at 1x
 *                             defaults off at 1x, on with upscaling
 *   geometry_seam_guard=1     small opaque perimeter overlap with precision
 *                             (projected 3D surfaces; sprites, HUD and text
 *                             keep their exact silhouette)
 *   perspective_textures=1    projective UVs on precise primitives; 0 affine
 *   upscale_color=true        true colour (default): no dither (shading is
 *                             smooth, as bright as the PS1's dither pattern),
 *                             blending kept in 8 bits; what each primitive
 *                             adds is the PS1's own 5-bit colour, so a glow
 *                             the PS1 drops stays dropped (no raised blacks)
 *   upscale_color=15dither1x  15-bit, the PS1's dither pattern at its own
 *                             pixel size (each N x N block one entry)
 *   upscale_color=15ditherhi  15-bit, dithered at the copy's pixel size
 *   upscale_color=raw         raw 8-bit colour: every colour in 8 bits, no
 *                             dither; dark areas come out brighter than the
 *                             PS1's (the dim glow it drops adds up)
 * N is also kept below what the device can hold (its largest image, a share
 * of its memory); a window being resized settles for half a second first.
 *
 * Transfers the CPU makes (StoreImage, change, LoadImage): an upload whose
 * 1x colours (bits 0-14) are, for at least 90% of its pixels, what VRAM has
 * there already keeps the copy's pixels where they are equal and takes only
 * bit 15 (the field's transition strips); one whose colours match a
 * StoreImage of the same size taken where the copy had drawn (the stash)
 * takes that StoreImage's hi-res pixels (the battle start's capture of the
 * frame, loaded into texture space). Everything else, and every pixel whose
 * colour changed, is replicated N x N. The optional upscale_cpu_effects=1
 * supplies an explicit display-only twin of the Gear arena pause blur.
 *
 * Env: XG_UPSCALE_AUTO_START=1..12 seeds Auto when a GPU budget is active.
 * Its normal headroom check can raise the scale.
 * XG_DUMP_HIRES=1 with XG_DUMP_FRAMES: beside each frame_<vblank>.png
 * the copy's display area as hires_<vblank>.png, and with a wide picture its
 * copy as hireswide_<vblank>.png (tools/hirescheck.py compares them);
 * XG_DUMP_HIRES=<lo-hi[/n],...>: only inside those vblank ranges (with /n
 * at least n vblanks apart).
 * XG_GEOMETRY_PROBE_CLEAR=1: magenta display-copy fills for crack sweeps;
 * the 1x image and game state are untouched.
 * XG_GEOMETRY_PROBE_SOLID=1: opaque display-copy triangles, so transparent
 * texture borders cannot be mistaken for cracks.
 */

#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gpu_internal.h"
#include "budget.h"
#include "interpolation.h"
#include "system/photo.h"
#include "gte_pc.h"
#include "system/settings.h"
#include "system/engine.h"
#include "system/env.h"
#include "pc_effect.h"
#include "pc_wide.h"
#include "system/l10n.h" /* N_: the messages below are shown through tr() (sections.cpp) */

/* system/battlespeed.c: the game speed now, 1 outside battles and while a
 * battle holds 1x (weak: the GPU tests link no battle speed). */
extern int battleSpeedFactor(void) __attribute__((weak));

#define AUTO_SETTLE 30 /* vblanks a new auto N must last before it is made */
#define AUTO_PACK_FLOOR 2 /* Auto's lowest N while a pack's pictures are drawn, */
#define AUTO_FRAME_MS 16  /* unless the GPU takes longer than this, a whole video frame */
#define KEEP_SHARE 90  /* % of an upload's pixels whose colour must match */

static struct {
    int loaded;
    int upscale; /* 0 auto, 1 exact, 2..12 */
    int sceneScale; /* projected 3D raster cap, or 0 for the display-copy scale */
    int sceneMsaa;
    int sceneMsaaExact;
    int anisotropy;
    int lastUpscale; /* the upscaled choice Shift+F4 goes back to (0 auto) */
    int color;   /* HIRES_COLOR_* */
    int orderingMode;
    int precision, perspective, seamGuard, cpuEffects, slivers;
    int coarseLarge; /* upscale_large=half: large batches at N/2 (vk.c drawHiBatch; the Enhanced engine only) */
    int effectScale, effectMargin, effectExpanded, effectWidth, effectShifted;
    VRect effectKey;
    int pending, pendingFor;
    int failedAt; /* an N the device could not hold */
    int bare;     /* the last picture was shown without a copy (Fit in a small window) */
    int gpuMs, timingActive;
    int autoStart; /* initial GPU-budgeted Auto limit, 0 for the window ceiling */
    int gpuChoice; /* player selection, resolved to gpuMs once the device is known */
    AutoResolution automatic;
    AutoResolution outside; /* the field's, while a menu or a fight has one of its own (ownAuto) */
    AutoResolution screens[3]; /* with a brief floor: the field's, the menus' and the fights', each kept while away */
    int kind, outsideKept, menuFailed, fightCoarse;
    int dump;
    uint32_t dumpRange[32][3];
    int dumpRanges;
    uint32_t dumpLast;
    /* Tiles of VRAM where the copy has more than its 1x picture. */
    TileSet detail;
    /* The StoreImage stash (vk.c keeps the hi-res side). */
    struct {
        int used;
        VRect r;
        unsigned age;
        uint16_t px[HI_STASH_W * HI_STASH_H];
    } stash[HI_STASH_SLOTS];
    unsigned stashAge;
    /* hiresLoadPlan's choice for hiresLoadApply. */
    int planSlot;
    uint32_t keeps, stashes, replicates;
    uint32_t effectCaptures, effectBlurs;
} hr;

#define HI_BUDGET_UNSET (-2)
#define COLOR_MODES 4
static const char* const colorNames[COLOR_MODES] = {"true", "15dither1x", "15ditherhi", "raw"};

/* Loading the settings can precede Vulkan's device selection. Keep a saved
 * Auto distinct from a fixed number and an untouched profile. */
static int budgetChoice(void) {
    if (hr.gpuChoice != HI_BUDGET_UNSET) return hr.gpuChoice;
    return gvkDeviceIntegrated() > 0 ? HIRES_GPU_BUDGET_AUTO : 0;
}

static int budgetMs(void) {
    int choice = budgetChoice();
    if (choice != HIRES_GPU_BUDGET_AUTO) return choice;
    return gvkDeviceIntegrated() > 0 ? 8 : 12;
}

static void load(void) {
    if (hr.loaded) {
        return;
    }
    hr.loaded = 1;
    settingsDescribe("gpu_ordered_batches", "gpu_ordered_batches: auto (default), 0 for exact split batches, 1 for the ordered "
                     "fallback. Hardware interlock takes precedence. Auto uses accelerated tile reads or ordered compute "
                     "on other GPUs, with exact split batches if ordered rendering is unavailable.");
    hr.orderingMode = settingsBool("gpu_ordered_batches", GPU_ORDERING_AUTO);
    settingsDescribe("upscale_cpu_effects", "upscale_cpu_effects: keep rendered detail through the Gear arena pause blur above 1x, 0 off (default), 1 on");
    hr.cpuEffects = settingsBool("upscale_cpu_effects", 0);
    settingsDescribe("upscale_large", "upscale_large: full (default) or half: the Enhanced engine draws large surfaces (arenas, Gears, "
                                      "screen-covering layers) at half the copy's resolution, text, the HUD and small things at full; "
                                      "cheaper on handheld GPUs, 2x2 blocks on their edges");
    const char* coarse = settingsGet("upscale_large");
    hr.coarseLarge = coarse != NULL && strcmp(coarse, "half") == 0;
    settingsDescribe("upscale_gpu_ms", "upscale_gpu_ms: GPU budget for Auto resolution in ms, 1..50; 0 off; auto: 8 on "
                                       "integrated graphics, 12 otherwise; unset: 8 on integrated graphics, off otherwise");
    const char* budget = settingsGet("upscale_gpu_ms");
    if (!budget) hr.gpuChoice = HI_BUDGET_UNSET;
    else if (!SDL_strcasecmp(budget, "auto")) hr.gpuChoice = HIRES_GPU_BUDGET_AUTO;
    else {
        hr.gpuChoice = settingsInt("upscale_gpu_ms", 0);
        if (hr.gpuChoice < 0 || hr.gpuChoice > 50) hr.gpuChoice = 0;
    }
    hr.gpuMs = budgetMs();
    hr.autoStart = settingsInt("upscale_auto_start", 0);
    if (hr.autoStart < 1 || hr.autoStart > 12) hr.autoStart = 0;
    settingsDescribe("geometry_precision", "geometry_precision: 1 for subpixel geometry in the display copy, 0 for PS1 vertices; defaults off at 1x, on with upscaling");
    settingsDescribe("perspective_textures", "perspective_textures: 1 for perspective-correct textures with subpixel geometry (default), 0 for affine");
    hr.perspective = settingsBool("perspective_textures", 1);
    settingsDescribe("geometry_seam_guard", "geometry_seam_guard: 1 for small opaque surface overlap with subpixel geometry (default), 0 for pure projected positions");
    hr.seamGuard = settingsBool("geometry_seam_guard", 1);
    settingsDescribe("geometry_slivers", "geometry_slivers: restore thin terrain, shadows and custom surfaces lost to integer culling with subpixel geometry, 0 off (default), 1 on");
    hr.slivers = settingsBool("geometry_slivers", 0);
    settingsDescribe("upscale", "upscale: 1 (the exact PS1 picture), 2..12 times the PS1's resolution, "
                                "fit (from the window) or auto (from the window with an optional GPU limit)");
    settingsDescribe("upscale_color", "upscale_color: true (true colour), 15dither1x (15-bit, the PS1's dither), "
                                      "15ditherhi (15-bit, fine dither) or raw (8-bit, brighter darks than the PS1)");
    const char* s = settingsGet("upscale");
    hr.upscale = 1;
    if (s != NULL && SDL_strcasecmp(s, "auto") == 0) {
        hr.upscale = HIRES_UPSCALE_AUTO;
    } else if (s != NULL && SDL_strcasecmp(s, "fit") == 0) {
        hr.upscale = HIRES_UPSCALE_FIT;
    } else if (s != NULL) {
        char* end;
        long v = strtol(s, &end, 10);
        if (end != s && *end == '\0' && v >= 1 && v <= 12) {
            hr.upscale = (int)v;
        } else {
            fprintf(stderr, "hires: upscale '%s' unknown (1, 2..12, fit, auto); using 1\n", s);
        }
    }
    hr.precision = settingsBool("geometry_precision", hr.upscale != 1);
    settingsDescribe("scene_render_scale", "Projected 3D scene raster cap: 0 matches Resolution (default), or 1..12 times PS1 resolution");
    hr.sceneScale = settingsInt("scene_render_scale", 0);
    if (hr.sceneScale < 0 || hr.sceneScale > 12) hr.sceneScale = 0;
    settingsDescribe("scene_msaa", "scene_msaa: 0 off (default), 2 or 4 coverage samples for upscaled scene geometry");
    hr.sceneMsaa = settingsInt("scene_msaa", 0);
    if (hr.sceneMsaa != 2 && hr.sceneMsaa != 4) hr.sceneMsaa = 0;
    settingsDescribe("scene_msaa_exact", "scene_msaa_exact: 1 to multisample the scene on a GPU without fragment shader interlock too (about twice the time there); 0 (default) smooths its edges from the geometry on such a GPU");
    hr.sceneMsaaExact = settingsBool("scene_msaa_exact", 0);
    settingsDescribe("texture_anisotropy", "texture_anisotropy: 0 off (default), 2, 4 or 8 for 3D textures above 1x");
    hr.anisotropy = settingsInt("texture_anisotropy", 0);
    if (hr.anisotropy != 2 && hr.anisotropy != 4 && hr.anisotropy != 8) hr.anisotropy = 0;
    hiresPrecisionTable();
    s = settingsGet("upscale_color");
    hr.color = HIRES_COLOR_TRUE;
    for (int i = 0; s != NULL && i < COLOR_MODES; i++) {
        if (SDL_strcasecmp(s, colorNames[i]) == 0) {
            hr.color = i;
        }
    }
    if (s != NULL && SDL_strcasecmp(s, colorNames[hr.color]) != 0) {
        fprintf(stderr, "hires: upscale_color '%s' unknown (true, 15dither1x, 15ditherhi, raw); using true\n", s);
    }
    const char* d = envText("XG_DUMP_HIRES");
    hr.dump = d != NULL && strcmp(d, "0") != 0;
    for (const char* p = d; hr.dump && strchr(d, '-') != NULL && *p != '\0' && hr.dumpRanges < 32;) {
        char* end;
        uint32_t* r = hr.dumpRange[hr.dumpRanges];
        r[0] = (uint32_t)strtoul(p, &end, 10);
        if (*end != '-') {
            break;
        }
        r[1] = (uint32_t)strtoul(end + 1, &end, 10);
        r[2] = *end == '/' ? (uint32_t)strtoul(end + 1, &end, 10) : 0;
        hr.dumpRanges++;
        p = *end == ',' ? end + 1 : end;
    }
}

/* ---- the settings menu (gpu.h) ------------------------------------------------- */

int gpuOrderingMode(void) { load(); return hr.orderingMode; }
void gpuSetOrderingMode(int mode) {
    load();
    if (mode < GPU_ORDERING_AUTO || mode > GPU_ORDERING_FALLBACK || hr.orderingMode == mode) return;
    int raster = hiresSceneScaleNow();
    int samples = hiresSceneMsaaNow();
    hr.orderingMode = mode;
    gvkSetOrderingMode(mode);
    if (raster != hiresSceneScaleNow() || samples != hiresSceneMsaaNow()) {
        interpolationReset();
        hiresGpuTimePause();
    }
    if (mode == GPU_ORDERING_AUTO) settingsSet("gpu_ordered_batches", "auto");
    else settingsSetInt("gpu_ordered_batches", mode);
    settingsSave();
}
int hiresUpscale(void) {
    load();
    return hr.upscale;
}

int hiresGpuBudget(void) { load(); return hr.gpuMs; }
int hiresGpuBudgetChoice(void) { load(); return budgetChoice(); }

/* Measured (docs/ENGINE_PLAN.md, xg-hbc.10): on an Intel UHD 770
 * the hi-res copy of a Gear battle costs 9.4 ms per vblank at 12x, 3.8 at 4x,
 * 1.7 at 2x; an 8 ms budget settled it at 6x with the native rate kept.
 * Discrete GPUs start uncapped. Applying a full Enhanced preset can set a
 * first budget on those devices (options.cpp, Preset::initialGpuLimit). */
void hiresDeviceDefaults(void) {
    load();
    hr.gpuMs = budgetMs();
}
void hiresGpuTimePause(void) {
    hr.timingActive = 0;
    autoResolutionRestart(&hr.automatic);
    gvkGpuTimeEnable(0);
}
static void autoReset(void) {
    hiresGpuTimePause();
    autoResolutionReset(&hr.automatic, 0);
    hr.outsideKept = hr.menuFailed = hr.fightCoarse = 0;
    memset(hr.screens, 0, sizeof hr.screens);
}
void hiresSetGpuBudget(int choice) {
    load();
    if (choice < HIRES_GPU_BUDGET_AUTO || choice > 50) return;
    hr.gpuChoice = choice;
    hr.gpuMs = budgetMs();
    autoReset();
    if (choice == HIRES_GPU_BUDGET_AUTO) settingsSet("upscale_gpu_ms", "auto");
    else settingsSetInt("upscale_gpu_ms", choice);
    settingsSave();
}

void hiresSetUpscale(int v) {
    load();
    if (v < HIRES_UPSCALE_AUTO || v > HIRES_UPSCALE_FIT) {
        return;
    }
    hr.upscale = v;
    autoReset();
    if (settingsGet("geometry_precision") == NULL) {
        hr.precision = v != 1;
    }
    hiresPrecisionTable();
    hr.failedAt = 0;
    hr.bare = 0; /* the next picture says */
    char text[8];
    snprintf(text, sizeof(text), "%d", v);
    const char* value = text;
    if (v == HIRES_UPSCALE_AUTO) value = "auto";
    if (v == HIRES_UPSCALE_FIT) value = "fit";
    settingsSet("upscale", value);
    settingsSave();
}

/* Shift+F4 (pad.c): the exact picture, and back to the upscaled choice it
 * left (auto the first time). */
void hiresToggleUpscale(void) {
    load();
    if (hr.upscale != 1) {
        hr.lastUpscale = hr.upscale;
        hiresSetUpscale(1);
        presentNoticeValue(N_("Resolution: %s"), N_("1x (PS1 resolution)"), NULL);
        return;
    }
    hiresSetUpscale(hr.lastUpscale);
    /* As the settings menu names them (ui/options.cpp upscaleNames). */
    static const char* const labels[] = {N_("Auto"), N_("1x (PS1 resolution)"), N_("2x"), N_("3x"),
                                         N_("4x"), N_("5x"), N_("6x"), N_("7x"), N_("8x"), N_("9x"), N_("10x"),
                                         N_("11x"), N_("12x"), N_("Fit to display")};
    _Static_assert(sizeof(labels) / sizeof(labels[0]) == HIRES_UPSCALE_FIT + 1, "one label a choice");
    if (hr.lastUpscale >= 0 && hr.lastUpscale <= HIRES_UPSCALE_FIT) {
        presentNoticeValue(N_("Resolution: %s"), labels[hr.lastUpscale], NULL);
    }
}

int hiresColor(void) {
    load();
    return hr.color;
}

void hiresSetColor(int c) {
    load();
    if (c >= 0 && c < COLOR_MODES) {
        hr.color = c;
        settingsSet("upscale_color", colorNames[c]);
        settingsSave();
    }
}

int hiresScaleNow(void) {
    int n = gvkHiScale();
    return n > 0 ? n : 1;
}

int hiresHasCopy(void) {
    load();
    if (hiresPhotoActive()) return gvkHiScale() != 0;
    return hr.precision || sceneWantsCopy() || (hr.upscale != 1 && !hr.bare);
}

int hiresSceneScale(void) { load(); return hr.sceneScale; }

void hiresSetSceneScale(int scale) {
    load();
    if (scale < 0 || scale > 12 || scale == hr.sceneScale) return;
    int previous = hiresSceneScaleNow();
    gvkBarrier(); /* finish both copies' queued draws on the old grid */
    hr.sceneScale = scale;
    /* The retained game frames and their snapshots were drawn at the old
     * scale. Start a new pair before letting the replay use the new grid. */
    if (interpolationEnabled() && previous != hiresSceneScaleNow()) interpolationReset();
    else hiresPrecisionTable();
    hiresGpuTimePause(); /* samples at the previous raster density are stale */
    settingsSetInt("scene_render_scale", scale);
    settingsSave();
}

const char* hiresSceneScaleStatus(void) {
    if (!gvkOrderedWrites()) return N_("3D scene resolution requires GPU ordering.");
    return NULL;
}

int hiresSceneScaleNow(void) {
    int scale = hiresSceneScale(), copy = hiresScaleNow();
    int pre = texturePre3dRasterScale();
    if (pre && (!scale || pre < scale)) scale = pre;
    return scale && scale < copy && !hiresSceneScaleStatus() ? scale : copy;
}

void hiresPreRasterWillChange(void) {
    gvkBarrier(); /* finish queued draws on the old 3D raster grid / AA state */
}

void hiresPreModifierChanged(int rasterChanged) {
    if (rasterChanged) {
        if (interpolationEnabled()) interpolationReset();
        else hiresPrecisionTable();
        hiresGpuTimePause(); /* samples at the previous raster density are stale */
    } else if (interpolationEnabled()) {
        interpolationReset();
    }
}

int hiresSceneMsaa(void) { load(); return hr.sceneMsaa; }

void hiresSetSceneMsaa(int samples) {
    load();
    if ((samples != 0 && samples != 2 && samples != 4) || samples == hr.sceneMsaa) return;
    int previous = hiresSceneMsaaNow();
    gvkBarrier();
    hr.sceneMsaa = samples;
    /* Endpoints contain resolved pixels from the previous sample count. */
    if (interpolationEnabled() && previous != hiresSceneMsaaNow()) interpolationReset();
    else hiresPrecisionTable();
    hiresGpuTimePause();
    settingsSetInt("scene_msaa", samples);
    settingsSave();
}

int hiresSceneMsaaSupported(int samples) {
    return samples == 0 || gvkMsaaSupported(samples);
}

const char* hiresSceneMsaaStatus(void) {
    int samples = hiresSceneMsaa();
    if (!samples) return NULL;
    if (hiresScaleNow() <= 1) return N_("MSAA is available above 1x Resolution.");
    if (!hiresSceneMsaaSupported(samples)) return N_("The current renderer cannot use this MSAA setting.");
    return NULL;
}

int hiresSceneMsaaExact(void) { load(); return hr.sceneMsaaExact; }

void hiresSetSceneMsaaExact(int on) {
    load();
    on = on != 0;
    if (on == hr.sceneMsaaExact) return;
    int previous = hiresSceneMsaaNow();
    gvkBarrier();
    hr.sceneMsaaExact = on;
    /* As a change of sample count: the endpoints hold the other method's pixels. */
    if (interpolationEnabled() && previous != hiresSceneMsaaNow()) interpolationReset();
    else hiresPrecisionTable();
    hiresGpuTimePause();
    settingsSetInt("scene_msaa_exact", on);
    settingsSave();
}

/* Asked for scene MSAA, on a device that draws the scene's faces in direct passes beside the
 * lists (every GPU without fragment shader interlock or tile image reads): the faces' edges
 * are smoothed there instead, unless scene_msaa_exact asks for the samples. */
int hiresSceneEdgesNow(void) {
    load();
    int pre = texturePre3dRasterScale();
    if (pre && pre < hiresScaleNow()) return 0;
    return !hr.sceneMsaaExact && hiresSceneMsaa() && !hiresSceneMsaaStatus() && gvkSceneEdges();
}

/* The samples the scene's draws take: none while its edges are smoothed instead. */
int hiresSceneMsaaNow(void) {
    int pre = texturePre3dRasterScale();
    if (pre && pre < hiresScaleNow()) return 0;
    return hiresSceneMsaaStatus() || hiresSceneEdgesNow() ? 0 : hiresSceneMsaa();
}

int hiresAnisotropy(void) { load(); return hr.anisotropy; }

void hiresSetAnisotropy(int value) {
    load();
    if ((value != 0 && value != 2 && value != 4 && value != 8) || value == hr.anisotropy) return;
    int previous = hiresAnisotropyNow();
    gvkBarrier();
    hr.anisotropy = value;
    if (interpolationEnabled() && previous != hiresAnisotropyNow()) interpolationReset();
    else hiresPrecisionTable();
    hiresGpuTimePause();
    settingsSetInt("texture_anisotropy", value);
    settingsSave();
}

const char* hiresAnisotropyStatus(void) {
    if (!hiresAnisotropy()) return NULL;
    if (!gvkAnisotropySupported()) return N_("Unavailable");
    if (hiresScaleNow() <= 1) return N_("Anisotropic filtering is available above 1x Resolution.");
    return NULL;
}

int hiresAnisotropyNow(void) {
    return hiresAnisotropyStatus() ? 0 : hiresAnisotropy();
}

void hiresSceneSize(int* width, int* height) {
    const GpuDisplay* d = gpuDisplay();
    const WideView* view = wideCurrentView();
    int scale = hiresSceneScaleNow();
    *width = !d->enabled || d->rgb24 ? 0 : scale * (view->wide ? view->w : d->w);
    *height = !d->enabled || d->rgb24 ? 0 : scale * (view->wide ? view->h : d->h);
}

/* upscale_large=half (the Enhanced engine only; vk.c drawHiBatch takes it
 * per run of triangles: at least half a screen, at an even N of 4 or more,
 * not while smooth motion is capturing). */
int hiresCoarseLarge(void) { load(); return hr.coarseLarge && engineThis() == ENGINE_ENHANCED; }
void hiresSetCoarseLarge(int on) {
    load();
    hr.coarseLarge = on != 0;
    settingsSet("upscale_large", on ? "half" : "full");
    settingsSave();
}

int hiresCpuEffects(void) { load(); return hr.cpuEffects; }
void hiresSetCpuEffects(int on) {
    load();
    hr.cpuEffects = on != 0;
    hr.effectScale = 0;
    gvkHiEffectReset();
    settingsSetInt("upscale_cpu_effects", hr.cpuEffects);
    settingsSave();
}

/* Only the identified arena blur opts in. Never infer colour operations
 * from arbitrary uploads (palettes, decoded movies and game data stay 1x).
 * GPU sources are host caches, invalid after loads/resizes or view changes. */
static VRect effectRect(const void* rect) {
    const int16_t* r = rect;
    return (VRect){r[0],r[1],r[0]+r[2]-1,r[1]+r[3]-1};
}
void pcHiresBattlingCapture(const void* rect) {
    hr.effectScale = 0;
    gvkHiEffectReset();
    if (!hiresCpuEffects() || gvkHiScale() <= 1) return;
    VRect r = effectRect(rect), wide;
    int shifted = 0, hasWide = wideEffectRect(r, &wide, &shifted);
    gp0Flush();
    if (!gvkHiEffectCapture(r, hasWide ? &wide : NULL)) return;
    hr.effectCaptures++;
    hr.effectKey = r;
    hr.effectScale = gvkHiScale();
    hr.effectMargin = wideMargin();
    hr.effectExpanded = presentExpandedVertical();
    hr.effectWidth = hasWide ? wide.x1-wide.x0+1 : 0;
    hr.effectShifted = shifted;
}
void pcHiresBattlingBlur(const void* rect) {
    VRect r = effectRect(rect), wide;
    int shifted = 0, hasWide = wideEffectRect(r, &wide, &shifted);
    if (!hiresCpuEffects() || hr.effectScale <= 1 || hr.effectScale != gvkHiScale() ||
        memcmp(&r,&hr.effectKey,sizeof(r)) || hr.effectMargin != wideMargin() ||
        hr.effectExpanded != presentExpandedVertical() ||
        hr.effectWidth != (hasWide ? wide.x1-wide.x0+1 : 0) || hr.effectShifted != shifted) {
        hr.effectScale = 0; gvkHiEffectReset(); return;
    }
    gp0Flush();
    if (gvkHiEffectBlur(0,r,-1)) { hiresMarkDetail(r); hr.effectBlurs++; }
    if (hasWide) gvkHiEffectBlur(1,wide,shifted ? -1 : (hr.effectWidth-320)/2);
}

int hiresPrecision(void) { load(); return hr.precision; }
/* The independent scene raster and MSAA also use the GTE's address-validated
 * projection table to identify projected geometry. */
void hiresPrecisionTable(void) {
    load();
    gtePrecisionEnable(hr.precision || ((hr.sceneScale || hr.sceneMsaa || hr.anisotropy || texturePre3dRasterScale()) && hr.upscale != 1) ||
                       interpolationEnabled() || sceneWantsCopy());
}
int hiresPerspective(void) { load(); return hr.perspective; }
int hiresSeamGuard(void) { load(); return hr.seamGuard; }
int hiresSlivers(void) { load(); return hr.slivers; }
void hiresSetSlivers(int on) {
    load();
    hr.slivers = on != 0;
    settingsSetInt("geometry_slivers", hr.slivers);
    settingsSave();
}
void hiresSetSeamGuard(int on) {
    load();
    hr.seamGuard = on != 0;
    settingsSetInt("geometry_seam_guard", hr.seamGuard);
    settingsSave();
}
void hiresSetPrecision(int on) {
    load();
    hr.precision = on != 0;
    hiresPrecisionTable();
    settingsSetInt("geometry_precision", hr.precision);
    settingsSave();
}
void hiresSetPerspective(int on) {
    load();
    hr.perspective = on != 0;
    settingsSetInt("perspective_textures", hr.perspective);
    settingsSave();
}

/* ---- N ---------------------------------------------------------------------------- */

/* The bytes the copy takes at N (VRAM, the stash, the wide target's copy at
 * `cols` columns). */
static double bytesAt(int n, int cols) {
    return 4.0 * n * n * ((double)VRAM_W * VRAM_H + (double)HI_STASH_W * HI_STASH_SLOTS * HI_STASH_H + (double)cols * WIDE_H);
}

static int upscaleFollowsWindow(void) {
    return hr.upscale == HIRES_UPSCALE_FIT || hr.upscale == HIRES_UPSCALE_AUTO;
}

/* The side limit applies to the columns the picture uses. Also count
 * any spare columns already allocated against the memory budget. Without
 * interlock only a fixed choice may exceed 4: more costs the game's pace. */
int hiresLimit(int n, int side, uint64_t heap, int cols, int allocated, int interlock, int fixed, int failedAt) {
    if (n > 12) n = 12;
    int cap = fixed > 4 ? fixed : 4;
    if (!interlock && n > cap) n = cap;
    int width = cols > VRAM_W ? cols : VRAM_W;
    if (cols < allocated) cols = allocated;
    double budget = (double)heap * 0.4;
    if (budget > 3.0e9) budget = 3.0e9;
    while (n >= 2 && (width * n > side || bytesAt(n, cols) > budget || (failedAt && n >= failedAt))) n--;
    return n >= 2 ? n : 1;
}

/* The game is parked. A photo changes neither the player's choice nor
 * Auto's limits. Keep the distinction between no copy and a 1x copy. */
static struct {
    int active, screen, n;
} photo;

int hiresPhotoActive(void) { return photo.active; }

/* A photo is one picture while the game is parked: without interlock it
 * takes longer, and that is all. A phone keeps to 4: there the system
 * ends a program for the memory that more would take. */
static int noPace(void) {
#ifdef __ANDROID__
    return 0;
#else
    return photo.active;
#endif
}

static int limited(int n) {
    /* A device that fits the 1024-wide VRAM can also fit the 2048 wide
     * rows in two images. Budget all the rows across both. */
    int maxDim;
    uint64_t heap;
    gvkHiLimits(&maxDim, &heap);
    int aw = 4, ah = 3;
    int wide = presentAspect(&aw, &ah) == PRESENT_ASPECT_WIDE || presentExpandedVertical();
    int cols = gvkWideUsedWidth();
    int expected = wide ? 240 * aw / ah + 8 : 0; /* a 320-wide picture's margins */
    if (cols < expected) cols = expected;
    cols = (cols + 63) & ~63;
    if (cols > WIDE_W) cols = WIDE_W;
    return hiresLimit(n, maxDim, heap, cols, gvkHiWideWidth(), gvkHasInterlock() || noPace(),
                      upscaleFollowsWindow() ? 0 : hr.upscale, hr.failedAt);
}

int hiresFits(int n) {
    load();
    return limited(n);
}

static int photoScale(int n) {
    /* Even the previous scale can fail after a larger allocation. At
     * 1x keep a copy for the effects if the screen used one. */
    int got = 0;
    for (; n >= 2; n--) {
        got = gvkHiConfigure(n, hr.color);
        if (got) break;
    }
    if (!got) got = gvkHiConfigure(photo.screen ? 1 : 0, hr.color);
    photo.n = got ? got : 1;
    return photo.n;
}

int hiresPhoto(int times) {
    if (!times) {
        if (photo.active) {
            photo.active = 0;
            gvkHiConfigure(photo.screen, hr.color);
        }
        return hiresScaleNow();
    }
    if (photo.active || (times != 2 && times != 4)) return hiresScaleNow();
    load();
    photo.active = 1;
    photo.screen = gvkHiScale();
    return photoScale(hr.upscale == 1 ? 1 : limited(times * hiresScaleNow()));
}

int hiresPhotoSmaller(void) {
    return photo.active ? photoScale(photo.n - 1) : hiresScaleNow();
}

/* The N wanted for display d in a target of W x H pixels (0: none). */
static int wanted(const GpuDisplay* d, int W, int H) {
    /* The copy at 1x: subpixel geometry draws into it, and so does the
     * depth of field (scene.c), which has no other picture to work on. */
    int copyAt1 = hr.precision || sceneWantsCopy();
    if (hr.upscale == 1) {
        return copyAt1 ? 1 : 0;
    }
    int n = hr.upscale;
    if (upscaleFollowsWindow()) {
        if (!d->enabled || d->rgb24 || d->w <= 0 || d->h <= 0 || W <= 0 || H <= 0) {
            return gvkHiScale(); /* a movie or a blank screen: as it is */
        }
        PresentConstants pc;
        presentConstants(d, W, H, &pc, NULL, 0);
        const WideView* v = wideCurrentView();
        int lines = v->wide && (v->top || v->bottom) ? v->h : d->h;
        n = pc.dest[3] / lines;
        if (n < AUTO_PACK_FLOOR && hr.upscale == HIRES_UPSCALE_AUTO && texturePacksDrawn()) n = AUTO_PACK_FLOOR;
        int fast = hr.upscale == HIRES_UPSCALE_AUTO ? gvkFastScale() : 0; /* (see hiresVBlank) */
        if (fast && n > fast) n = fast;
    }
    n = limited(n);
    return n >= 2 ? n : copyAt1 ? 1 : 0;
}

int hiresStartupScale(void) {
    load();
    if (upscaleFollowsWindow()) return 0;
    int n = wanted(NULL, 0, 0); /* a fixed scale does not need a displayed frame */
    return n ? n : 1;
}

static HiresPolicy heldPolicy;

HiresPolicy hiresPolicy(void) {
    return (HiresPolicy){hr.automatic, hr.outside, {hr.screens[0], hr.screens[1], hr.screens[2]}, hr.kind,
                         hr.outsideKept, hr.menuFailed, hr.fightCoarse, hr.timingActive, hr.pending, hr.pendingFor, hr.failedAt, hr.bare};
}

void hiresHold(int put) {
    if (!put) {
        heldPolicy = hiresPolicy();
    } else {
        hr.automatic = heldPolicy.automatic;
        hr.outside = heldPolicy.outside;
        memcpy(hr.screens, heldPolicy.screens, sizeof hr.screens);
        hr.kind = heldPolicy.kind;
        hr.outsideKept = heldPolicy.outsideKept;
        hr.menuFailed = heldPolicy.menuFailed;
        hr.fightCoarse = heldPolicy.fightCoarse;
        hr.timingActive = heldPolicy.timingActive;
        hr.pending = heldPolicy.pending;
        hr.pendingFor = heldPolicy.pendingFor;
        hr.failedAt = heldPolicy.failedAt;
        hr.bare = heldPolicy.bare;
    }
    /* A put-back refilled the photo's own copy. Restore the device's
     * scale, failure limit and timing queries only on the screen pass. */
    if (!photo.active) gvkHiresHold(put);
}

static int screenOf(int kind) {
    return kind == PC_WIDE_MENU ? 1 : kind == PC_WIDE_BATTLE || kind == PC_WIDE_BATTLING ? 2 : 0;
}

/* What the field or the world map costs says nothing about a menu or a fight, and below the floor a pack's pictures look
 * like the game's own. So a menu or a fight that starts there gets an Auto of its own, from the floor on, and the field's
 * comes back as it was. A menu that has left the floor three times starts where the field is, and so does the fight after
 * one that was too slow at the floor. Returns whether the limit is another now: that N is made at once, before the new
 * screen has drawn anything. */
static int ownAuto(int floor, int brief) {
    int kind = pcWideGetMode(), limit = hr.automatic.limit;
    int menu = screenOf(kind) == 1, fight = screenOf(kind) == 2;
    if (kind == hr.kind) return 0;
    if (brief) {
        /* Each keeps what it has learned: a fight too slow at 2x takes nothing from the field, and the next one starts
         * where it ended. */
        if (hr.outsideKept) hr.screens[0] = hr.outside;
        int from = screenOf(hr.kind), to = screenOf(kind);
        hr.kind = kind;
        if (from == to) return 0;
        if (!hr.outsideKept || from) hr.screens[from] = hr.automatic;
        hr.outsideKept = 0;
        int ceiling = hr.automatic.ceiling;
        hr.automatic = hr.screens[to];
        if (hr.automatic.ceiling == 0) autoResolutionReset(&hr.automatic, ceiling);
        autoResolutionRestart(&hr.automatic);
        if (hr.automatic.limit == limit) return 0;
        gpuLog("hires: Auto: a new screen (%d): limit %dx -> %dx", kind, limit, hr.automatic.limit);
        return 1;
    }
    if (hr.outsideKept) {
        if (hr.kind == PC_WIDE_MENU) hr.menuFailed = hr.automatic.failed;
        else hr.fightCoarse = limit < floor || hr.automatic.since < 300; /* (or it ended in the middle of a try) */
        hr.automatic = hr.outside;
        hr.outsideKept = 0;
        autoResolutionRestart(&hr.automatic);
    }
    hr.kind = kind;
    if ((menu || fight) && hr.automatic.limit < floor) {
        hr.outside = hr.automatic;
        hr.outsideKept = 1;
        unsigned failed = menu ? hr.menuFailed : 2 + hr.fightCoarse; /* a fight has one try of five seconds */
        if (failed < 3) {
            autoResolutionFloor(&hr.automatic, 1, AUTO_FRAME_MS); /* set anew, it takes the limit up */
            autoResolutionFloor(&hr.automatic, floor, AUTO_FRAME_MS);
        }
        hr.automatic.failed = failed;
        autoResolutionRestart(&hr.automatic);
    } else if ((menu || fight) && floor > 1 && limit == floor) {
        hr.automatic.over = 0; /* the field's seconds over a frame are not the menu's or the fight's */
    }
    if (hr.automatic.limit == limit) return 0;
    gpuLog("hires: Auto: a new screen (%d): limit %dx -> %dx", kind, limit, hr.automatic.limit);
    return 1;
}

void hiresVBlank(const GpuDisplay* d, int W, int H) {
    if (photo.active || photoActive()) return;
    load();
    int want = wanted(d, W, H);
    int now = gvkHiScale();
    int timing = hr.upscale == HIRES_UPSCALE_AUTO && hr.gpuMs > 0 && d->enabled && !d->rgb24 &&
                 d->w > 0 && d->h > 0 && W > 0 && H > 0;
    int active = gvkGpuTimeEnable(timing);
    if (timing && !active)
        gpuWarnOnce("autotime", "hires: GPU timing unavailable; Auto uses window and device limits");
    int ceiling = want > 0 ? want : 1;
    int limitChanged = 0, kindChanged = 0;
    if (active != hr.timingActive) {
        if (hr.automatic.ceiling == 0) {
            autoResolutionReset(&hr.automatic, ceiling);
            if (active && hr.autoStart > 0) {
                hr.automatic.limit = hr.autoStart < ceiling ? hr.autoStart : ceiling;
                hr.automatic.constrained = 1;
                gpuLog("hires: Auto starts at %dx with a %dx ceiling", hr.automatic.limit, ceiling);
            }
        } else {
            autoResolutionRestart(&hr.automatic);
        }
        hr.timingActive = active;
    }
    if (active) {
        /* A phone's GPU that draws 2x quickly and more than 2x several times as slowly (gvkFastScale) also lowers its
         * clock for a cheap picture: 1x takes 11 ms there and 2x takes 12 (Pixel 10 Pro XL), so a budget in milliseconds
         * says little. Auto keeps to 2x there and goes to 1x where 2x loses pictures. That is where every effect of the
         * Enhanced engine meets a full scene: a battle shows 48 of 60 pictures at 2x and 59 at 1x.
         * (A pack's pictures are worth more: they have their own five seconds, on such a device too.) */
        int pack = texturePacksDrawn(), brief = !pack && gvkFastScale() > 1;
        int floor = pack ? AUTO_PACK_FLOOR : brief ? gvkFastScale() : 1;
        kindChanged = ownAuto(floor, brief);
        autoResolutionCeiling(&hr.automatic, ceiling);
        autoResolutionBrief(&hr.automatic, brief);
        autoResolutionFloor(&hr.automatic, floor, AUTO_FRAME_MS);
        /* hw.c's vblank set this frame's factor (battleSpeedVBlank) just
         * before this one, on this thread; the sample below is older. */
        autoResolutionSpeed(&hr.automatic, battleSpeedFactor != NULL ? battleSpeedFactor() : 1);
        double ms;
        unsigned frames, shown;
        int scale;
        if (gvkGpuTimeTake(&ms, &frames, &shown, &scale) && scale == (now > 0 ? now : 1)) {
            int before = hr.automatic.limit;
            autoResolutionSample(&hr.automatic, scale, hr.gpuMs, ms, frames, shown);
            if (before != hr.automatic.limit) {
                limitChanged = 1;
                if (brief) gpuLog("hires: Auto GPU %.3f ms/vblank, %s: limit %dx -> %dx", hr.automatic.mean,
                                  before > hr.automatic.limit ? "pictures are lost" : "tried again", before, hr.automatic.limit);
                else gpuLog("hires: Auto GPU %.3f ms/vblank, budget %d ms at %dx speed: limit %dx -> %dx",
                       hr.automatic.mean, hr.gpuMs, hr.automatic.factor, before, hr.automatic.limit);
            }
        }
        if (ceiling > hr.automatic.limit) {
            int n = hr.automatic.limit;
            want = n > 1 ? n : hr.precision || sceneWantsCopy() ? 1 : 0;
        }
    }
    if (want != now && upscaleFollowsWindow() && now != 0 && want != 0 && !kindChanged) {
        /* A window being resized settles first. */
        if (want != hr.pending) {
            hr.pending = want;
            hr.pendingFor = 0;
            /* Use the existing settling interval for the chosen scale. Do
             * not allocate a new set for each drag of the window border. */
            gvkHiPrepareScale(limitChanged ? want : 0);
        }
        if (++hr.pendingFor < AUTO_SETTLE) {
            gvkHiConfigure(now, hr.color);
            return;
        }
    }
    if (hr.pending && want != hr.pending) gvkHiPrepareScale(0);
    hr.pending = 0;
    hr.pendingFor = 0;
    int got = gvkHiConfigure(want, hr.color);
    if (got != now) {
        if (!gvkHiVramPreserved()) {
            /* A new copy, refilled from 1x: nothing in it is more than 1x yet. */
            tilesClear(&hr.detail);
        }
        memset(hr.stash, 0, sizeof(hr.stash));
        if (want != 0 && got == 0) {
            hr.failedAt = want;
        }
    }
    if (d->enabled && !d->rgb24 && d->w > 0 && d->h > 0) hr.bare = got == 0;
}

/* ---- what the copy has drawn ---------------------------------------------------- */

void hiresMarkDetail(VRect r) {
    tilesAdd(&hr.detail, r);
}

int hiresHasDetail(VRect r) {
    return tilesHit(&hr.detail, r);
}

/* A picture between's device-side keep of the displayed buffer (libgpu.c
 * pcVramKeepDevice): the copy's pixels there come back exactly, and so
 * does which of its tiles have detail. */
static struct {
    int on;
    VRect r;
    TileSet detail;
} detailKept;

void hiresDetailKeep(VRect r) {
    detailKept.r = r;
    detailKept.detail = hr.detail;
    detailKept.on = 1;
}

void hiresDetailPutBack(void) {
    if (!detailKept.on) {
        return;
    }
    detailKept.on = 0;
    VRect r = detailKept.r;
    int tx0 = r.x0 >> TILE_SHIFT, tx1 = r.x1 >> TILE_SHIFT;
    uint64_t m = (tx1 - tx0 == 63 ? UINT64_MAX : (UINT64_C(1) << (tx1 - tx0 + 1)) - 1) << tx0;
    for (int ty = r.y0 >> TILE_SHIFT; ty <= r.y1 >> TILE_SHIFT; ty++) {
        hr.detail.rows[ty] = (hr.detail.rows[ty] & ~m) | (detailKept.detail.rows[ty] & m);
    }
}

/* Tiles wholly inside r lose their detail (replicated over). */
static void clearDetail(VRect r) {
    int tx0 = (r.x0 + (1 << TILE_SHIFT) - 1) >> TILE_SHIFT, tx1 = ((r.x1 + 1) >> TILE_SHIFT) - 1;
    int ty0 = (r.y0 + (1 << TILE_SHIFT) - 1) >> TILE_SHIFT, ty1 = ((r.y1 + 1) >> TILE_SHIFT) - 1;
    for (int ty = ty0; ty <= ty1; ty++) {
        for (int tx = tx0; tx <= tx1; tx++) {
            hr.detail.rows[ty] &= ~(1ull << tx);
        }
    }
}

/* ---- transfers ------------------------------------------------------------------ */

/* The pixel gpuLoad writes over `old` (libgpu.c: the mask bits). */
static uint16_t loaded(uint16_t s, uint16_t old, int setMask, int checkMask) {
    return checkMask && (old & 0x8000) ? old : (uint16_t)(s | (setMask ? 0x8000 : 0));
}

int hiresLoadPlan(VRect r, const uint16_t* src, int pitch, int setMask, int checkMask) {
    if (gvkHiScale() == 0) {
        return -1;
    }
    int w = r.x1 - r.x0 + 1, h = r.y1 - r.y0 + 1;
    long total = (long)w * h, need = (total * KEEP_SHARE + 99) / 100;
    if (tilesHit(&hr.detail, r)) {
        /* Over pixels the copy drew: keep them where the colour is the same. */
        vramSyncRect(r);
        long same = 0;
        for (int y = 0; y < h; y++) {
            const uint16_t* s = src + (size_t)y * pitch;
            const uint16_t* o = &vramShadow[r.y0 + y][r.x0];
            for (int x = 0; x < w; x++) {
                same += ((loaded(s[x], o[x], setMask, checkMask) ^ o[x]) & 0x7FFF) == 0;
            }
        }
        if (same >= need) {
            return HI_LOAD_KEEP;
        }
    }
    /* A StoreImage of the same size, loaded elsewhere. */
    int best = -1;
    long bestSame = need - 1;
    for (int k = 0; k < HI_STASH_SLOTS; k++) {
        if (!hr.stash[k].used || hr.stash[k].r.x1 - hr.stash[k].r.x0 + 1 != w || hr.stash[k].r.y1 - hr.stash[k].r.y0 + 1 != h) {
            continue;
        }
        long same = 0;
        for (int y = 0; y < h; y++) {
            const uint16_t* s = src + (size_t)y * pitch;
            const uint16_t* o = &vramShadow[r.y0 + y][r.x0];
            const uint16_t* t = &hr.stash[k].px[(size_t)y * w];
            for (int x = 0; x < w; x++) {
                same += ((loaded(s[x], o[x], setMask, checkMask) ^ t[x]) & 0x7FFF) == 0;
            }
        }
        if (same > bestSame) {
            bestSame = same;
            best = k;
        }
    }
    if (best >= 0) {
        hr.planSlot = best;
        return HI_LOAD_STASH;
    }
    return HI_LOAD_REPLICATE;
}

/* A put back of pixels as they were before a picture between (libgpu.c
 * pcVramPutBack): the detail kept where the colour agrees, as a load that
 * mostly agrees gets (hiresLoadPlan's KEEP), without its count or
 * readback; replicated where the copy drew nothing. */
int hiresPutBackPlan(VRect r) {
    if (gvkHiScale() == 0) {
        return -1;
    }
    return tilesHit(&hr.detail, r) ? HI_LOAD_KEEP : HI_LOAD_REPLICATE;
}

void hiresLoadApply(VRect r, int plan) {
    if (plan < 0 || gvkHiScale() == 0) {
        return;
    }
    const uint16_t* ref = NULL;
    int refPitch = 0;
    if (plan == HI_LOAD_STASH) {
        ref = hr.stash[hr.planSlot].px;
        refPitch = r.x1 - r.x0 + 1;
        hr.stash[hr.planSlot].age = ++hr.stashAge;
        hr.stashes++;
    }
    hr.keeps += plan == HI_LOAD_KEEP;
    hr.replicates += plan == HI_LOAD_REPLICATE;
    if (plan == HI_LOAD_REPLICATE) {
        /* gvkUploadShadow replicates the new 1x pixels after upload. */
        clearDetail(r);
    } else {
        /* KEEP and STASH need the previous contents before the upload. */
        gvkHiLoad(r, &vramShadow[r.y0][r.x0], VRAM_W, plan, hr.planSlot, ref, refPitch);
        tilesAdd(&hr.detail, r);
    }
}

void hiresStore(VRect r) {
    int w = r.x1 - r.x0 + 1, h = r.y1 - r.y0 + 1;
    if (gvkHiScale() == 0 || w > HI_STASH_W || h > HI_STASH_H || !tilesHit(&hr.detail, r)) {
        return;
    }
    /* The same rectangle again, else a free slot, else the oldest. */
    int k = -1;
    for (int i = 0; i < HI_STASH_SLOTS && k < 0; i++) {
        if (hr.stash[i].used && memcmp(&hr.stash[i].r, &r, sizeof(r)) == 0) {
            k = i;
        }
    }
    for (int i = 0; i < HI_STASH_SLOTS && k < 0; i++) {
        if (!hr.stash[i].used) {
            k = i;
        }
    }
    if (k < 0) {
        k = 0;
        for (int j = 1; j < HI_STASH_SLOTS; j++) {
            k = hr.stash[j].age < hr.stash[k].age ? j : k;
        }
    }
    hr.stash[k].used = 1;
    hr.stash[k].r = r;
    hr.stash[k].age = ++hr.stashAge;
    for (int y = 0; y < h; y++) {
        memcpy(&hr.stash[k].px[(size_t)y * w], &vramShadow[r.y0 + y][r.x0], (size_t)w * 2);
    }
    gvkHiStash(r, k);
}

void hiresMove(int sx, int sy, int dx, int dy, int w, int h, int setMask, int checkMask) {
    if (gvkHiScale() == 0) {
        return;
    }
    VPiece src[4], dst[4];
    int ns = vramWrap(sx, sy, w, h, src);
    int nd = vramWrap(dx, dy, w, h, dst);
    int detail = 0;
    for (int i = 0; i < ns; i++) {
        detail |= tilesHit(&hr.detail, src[i].r);
    }
    gvkHiMove(src, ns, dst, nd, w, h, setMask, checkMask);
    for (int i = 0; i < nd; i++) {
        if (detail) {
            tilesAdd(&hr.detail, dst[i].r);
        } else {
            clearDetail(dst[i].r);
        }
    }
}

/* At exit (vk.c): what the copy did with the CPU's uploads. */
void hiresSummary(void) {
    if (hr.cpuEffects) gpuLog("hires: CPU effects captures %u blurs %u", hr.effectCaptures, hr.effectBlurs);
    if (hr.keeps + hr.stashes + hr.replicates != 0) {
        gpuLog("hires: uploads: %u kept the copy's pixels in place, %u took a stashed StoreImage's, %u replicated",
               hr.keeps, hr.stashes, hr.replicates);
    }
}

/* ---- dumps -------------------------------------------------------------------------- */

static void dumpHi(const char* name, uint32_t vblank, int wide, int x, int y, int w, int h) {
    size_t n = (size_t)w * h;
    uint32_t* px = malloc(n * 4);
    uint8_t* rgb = malloc(n * 3);
    if (px != NULL && rgb != NULL && gvkHiRead(wide, px, x, y, w, h)) {
        for (size_t i = 0; i < n; i++) {
            rgb[i * 3] = (uint8_t)px[i];
            rgb[i * 3 + 1] = (uint8_t)(px[i] >> 8);
            rgb[i * 3 + 2] = (uint8_t)(px[i] >> 16);
        }
        char path[700];
        snprintf(path, sizeof(path), "%s/%s_%06u.png", dumpDir(), name, (unsigned)vblank);
        pngWrite(path, w, h, rgb);
    }
    free(px);
    free(rgb);
}

void hiresDump(const GpuDisplay* d, uint32_t vblank, int frameWritten) {
    load();
    int n = gvkHiScale();
    if (!hr.dump || n == 0 || !frameWritten || !d->enabled || d->rgb24 || d->w <= 0 || d->h <= 0 ||
        d->x + d->w > VRAM_W || d->y + d->h > VRAM_H) {
        return;
    }
    int in = hr.dumpRanges == 0;
    for (int i = 0; i < hr.dumpRanges; i++) {
        const uint32_t* r = hr.dumpRange[i];
        in |= vblank >= r[0] && vblank <= r[1] && (r[2] == 0 || vblank >= hr.dumpLast + r[2]);
    }
    if (!in) {
        return;
    }
    hr.dumpLast = vblank;
    dumpHi("hires", vblank, 0, d->x * n, d->y * n, d->w * n, d->h * n);
    const WideView* v = wideCurrentView();
    if (v->has && v->w > 0 && (v->y == WIDE_VIEW_Y || v->x + v->w <= gvkHiWideWidth())) {
        dumpHi("hireswide", vblank, 1, v->x * n, v->y * n, v->w * n, v->h * n);
    }
}

/* A different pack or a restored timeline invalidates even the stashed pictures. */
void hiresForgetDetail(void) {
    hr.effectScale = 0;
    gvkHiEffectReset();
    tilesClear(&hr.detail);
    for (int i = 0; i < HI_STASH_SLOTS; i++) hr.stash[i].used = 0;
}

/* After a load, rebuild the copy from the restored 1x pictures. */
void hiresStateLoaded(void) {
    autoReset();
    hiresForgetDetail();
    gvkHiRefill();
}
