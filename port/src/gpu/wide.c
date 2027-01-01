/*
 * True widescreen: the wide picture beside VRAM (include/pc_wide.h has the
 * game's side).
 *
 * With a wide aspect (present.c: aspect=16:9, 21:9, 32:9, w:h), every
 * drawing command whose draw area is a frame buffer is executed twice by
 * gp0.c: once into VRAM as always, and once into the wide target with the
 * drawing offset moved right by the margin M and the draw area widened by M
 * on each side. The GTE is unchanged, so the margins show what the camera
 * sees beside the 4:3 picture; the centre of the wide picture is the 4:3
 * picture pixel for pixel (the triangle walker is exact under whole-pixel
 * shifts), and VRAM never changes.
 *
 * The wide target (gpu_internal.h: WIDE_W x WIDE_H, R16 like VRAM):
 *   - rows 0..511: frame buffer F's pixel at VRAM (x, y) is at (x - F.x0 + M,
 *     y + F.dy). Expanded vertical framing packs each buffer into its own
 *     256-line slot, with extra scene rows above and below. Frame buffers are the full-screen draw areas at the display's x
 *     (buffers stacked vertically, as every Xenogears mode has them);
 *   - rows 512..: screen captures. A MoveImage of a whole frame buffer to
 *     texture space keeps the wide picture in slot k at (0, 512 + 256k), so
 *     a MoveImage back (menus over the field) or a primitive textured from
 *     the capture (transitions) can use the margins too. A whole-screen
 *     capture of a picture without margins (a movie's last frame, a picture
 *     made on the CPU) gets black ones: what the 4:3 picture showed beside it.
 *
 * Each frame buffer starts a frame when it is first drawn after it was
 * displayed: its margins are cleared (the game's clears reach them only
 * when they fill the whole width), and it is "clean". Pictures that come
 * from VRAM rather than drawing (a LoadImage, a MoveImage from outside the
 * frame buffers, drawing with a draw area that is no frame buffer) are
 * copied into the centre; when they replace whole rows, the margins there
 * take each row's colour when it has one all across (a cleared background),
 * else black. A display that shows nothing drawn wide (a screen's first
 * frame, a picture loaded straight into it) is shown from VRAM the same way.
 * Things the wide picture cannot follow make it unclean, and the
 * present pass then shows the 4:3 picture with filled sides instead: a
 * primitive textured from a capture with margins or from a frame buffer,
 * unless the game marked it PC_WIDE_HANDLED (it draws the wide version
 * itself).
 *
 * Margins and policy: M comes from the aspect setting, the display's width
 * and the TV frame (the 4:3 TV frame is 2560 GPU clocks wide; a w:h frame is
 * 1920 * w/h), rounded up to a multiple of 4 so dithering stays aligned. M is
 * 0 (the frame is drawn exactly as on the PS1, nothing extra) unless the
 * aspect is wide, the display is 15-bit and 256..640 pixels wide, the kind
 * of screen the game shows (pcWideSetMode) is ready for wide, and nothing
 * blocks it (pcWideBlock). The game's culling widens by pcWideCull = M + a
 * guard band (XG_WIDE_GUARD, default 128 pixels).
 *
 * Environment:
 *   XG_WIDE_MODES=all|none|<kinds>   which kinds may go wide (kernel, field,
 *                          battle, worldmap, battling, menu, movie; comma
 *                          separated); default: wideReadyDefault below
 *   XG_WIDE_GUARD=<n>      the cull margin's guard band (default 128)
 *   XG_WIDE_LOG=1          log frame buffers, captures, unclean frames and
 *                          what each display shows
 *   XG_WIDE_NOSHIFT=1      ignore pcWidePrim's dx (2D stays where the 4:3
 *                          picture has it), so tools/widecheck.py can compare
 *                          the whole centre
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "psyq.h"
#include "gpu_internal.h"
#include "../system/savestate.h"
#include "../system/env.h"
#include "../system/photo.h"
#include "../system/statecodec.h" /* the wide part's tags, which the state readers find */
#include "texture.h"
#include "pc_wide.h"
#include "pc_geometry.h"

/* The kinds whose wide picture is ready (pcWideSetMode). A mode's agent adds
 * its kind here when its culling, 2D layout and effects are done. */
static const char* const wideReadyDefault = "kernel,battle,menu,field,battling,worldmap";

static const char* const kindNames[PC_WIDE_KINDS] = {"kernel", "field", "battle", "worldmap",
                                                       "battling", "menu", "movie"};

int pcWideView;
int pcWideCull;
int pcVerticalCull;
int pcWideOnlyScope;
int pcMirrorScope; /* only ever nonzero inside pcFieldWideMirror's draw (port/src/game/field/wide.c) */
int wideSlotsLive;

typedef struct {
    int used;
    VRect r;       /* in VRAM */
    int m;         /* horizontal margin */
    int active;    /* a display copy exists, including at horizontal margin 0 */
    int top, bottom, dy; /* extra draw rows and native-to-copy Y offset */
    int vertical;  /* this frame has extra scene lines */
    int kind;      /* mode that defined this framebuffer's dimensions */
    int needBegin; /* displayed since it was last drawn */
    int clean, shifted;
    /* Where the shifted centre differs from VRAM (frame buffer pixels):
     * nMask rectangles, or all of it when maskAll (shifted by a copy whose
     * places are not known). tools/widecheck.py compares the rest. */
    int maskAll, nMask;
    VRect mask[WIDE_MASKS];
    const char* why;
    int hasDirty; /* VRAM drawn by commands the wide target did not get */
    VRect dirty;
    /* A painted view narrower than the frame (wideSceneCover): the present
     * pass shows this frame scaled up by this much (0: as it is). Only a frame
     * whose scene could not be scaled as it ended has one, and a state saved
     * in such a view by an earlier build, which scaled every one there: its
     * picture is not scaled yet, and is shown as that build showed it until
     * the next frame (begin). In what was the structure's tail padding where
     * pointers are 8 bytes, so that wd's saved head keeps its size and the
     * states saved before it still load (theirs is 0). */
    float cover;
} WideFb;
_Static_assert(sizeof(void*) != 8 || sizeof(WideFb) == 616, "WideFb is part of the saved wide state: keep its size");

typedef struct {
    int used;
    VRect r; /* the capture in VRAM */
    int m;   /* its margins in the slot (0: none) */
    int row; /* its first native row in the target */
    int top, bottom; /* extra captured rows around the native rectangle */
    int shifted; /* its centre is not VRAM's (made from a shifted frame) */
    int narrow;  /* made from a picture without margins: black ones */
    int whole;   /* a whole screen (with margins), not part of one */
    unsigned age; /* when it was made */
} WideSlot;

#define MAX_FBS 4
#define PACKETS 65536 /* a power of 2 */
#define ARENAS 3
#define ARENA_BYTES (2 << 20)

static struct {
    int m;          /* the margin of the frame being drawn */
    int guard;
    int noShift; /* XG_WIDE_NOSHIFT: pcWidePrim's dx ignored (validation) */
    int logMoves;
    unsigned vblank;
    int kind;
    unsigned ready; /* bit per kind */
    unsigned block; /* PC_WIDE_BLOCK_* */
    int keepMargins; /* pcWideKeepMargins */
    int narrowBackdrop; /* pcWideNarrowBackdrop */
    int log;
    GpuDisplay disp; /* the last display */
    WideFb fb[MAX_FBS];
    WideSlot slot[WIDE_SLOTS];
    unsigned slotAge;
    WideView view;
    /* pcWidePrim's table: packet address -> treatment. */
    const void* key[PACKETS];
    WidePacket val[PACKETS];
    int used[PACKETS];
    int count;
    /* pcWideAlloc */
    _Alignas(16) uint8_t arenaMem[ARENAS][ARENA_BYTES];
    size_t arenaUsed[ARENAS];
    int arena;
} wd;

/* The replacement lives only in the enhanced copy. Follow bootField's two
 * moves from the converted frame to its transition strips, even before the
 * first wide display. This is presentation state, never part of a save. */
static VRect movieFrame;

void wideMovieFrame(void) {
    movieFrame = (VRect){0, 256, 319, 479};
}

/* ---- setup and policy ------------------------------------------------------------ */

static void parseModes(const char* s) {
    wd.ready = 0;
    if (strcmp(s, "all") == 0) {
        wd.ready = (1u << PC_WIDE_KINDS) - 1;
        return;
    }
    if (strcmp(s, "none") == 0) {
        return;
    }
    char buf[256];
    snprintf(buf, sizeof(buf), "%s", s);
    for (char* t = strtok(buf, ", "); t != NULL; t = strtok(NULL, ", ")) {
        int found = 0;
        for (int k = 0; k < PC_WIDE_KINDS; k++) {
            if (strcmp(t, kindNames[k]) == 0) {
                wd.ready |= 1u << k;
                found = 1;
            }
        }
        if (!found) {
            gpuLog("wide %u: XG_WIDE_MODES: unknown kind '%s'", wd.vblank, t);
        }
    }
}

void wideReset(void) {
    gvkHiEffectReset();
    movieFrame = (VRect){0};
    memset(&wd, 0, sizeof(wd));
    pcWideView = pcWideCull = pcVerticalCull = 0;
    wideSlotsLive = 0;
    const char* e = envText("XG_WIDE_MODES");
    parseModes(e != NULL ? e : wideReadyDefault);
    /* Clamped before narrowing, so M + guard (pcWideCull) cannot overflow. */
    wd.guard = envIntClamp(envInt("XG_WIDE_GUARD", 128), 0, INT_MAX / 2);
    wd.log = envFlag("XG_WIDE_LOG");
    wd.noShift = envFlag("XG_WIDE_NOSHIFT");
    wd.kind = PC_WIDE_KERNEL;
}

static int marginFor(const GpuDisplay* d);

/* Menus retain the extra rows captured from their field, world map or title
 * backdrop. Movies keep their authored framing. */
static int linesFor(const GpuDisplay* d) {
    return presentExpandedVertical() &&
           (wd.kind == PC_WIDE_FIELD || wd.kind == PC_WIDE_BATTLE || wd.kind == PC_WIDE_MENU ||
            wd.kind == PC_WIDE_WORLDMAP) &&
           wd.block == 0 && d->enabled && !d->rgb24 && d->rows == 1 && d->frameLines == 240 &&
           d->w >= 256 && d->w <= 640 && d->h >= 192 && d->tvLine >= 0 && d->tvLine + d->h <= 240;
}

static int verticalFor(const GpuDisplay* d) { return linesFor(d) && d->h < 240; }

/* A display of all 240 lines adds none, but its frame buffer may be shorter
 * (the battle selector's: 224 lines). The lines below that one are the
 * frame's extra rows then, not what VRAM has there. Only the frame on show
 * has them: a capture of it is the native picture's, as without them. */
static int fullHeightFor(const GpuDisplay* d) { return linesFor(d) && d->h == 240; }

int wideActive(void) { return wd.m != 0 || linesFor(&wd.disp); }
int wideBlockReasons(void) { return (int)wd.block; }

/* A new margin now (a mode or block change takes effect at once, so the
 * new screen's first frame is drawn with it). */
static void setMargin(int m) {
    if (m != wd.m) gvkHiEffectReset();
    if (m != wd.m && wd.log) {
        gpuLog("wide %u: margin %d (display %d,%d %dx%d%s, kind %s)", wd.vblank, m, wd.disp.x, wd.disp.y, wd.disp.w, wd.disp.h,
               wd.disp.rgb24 ? " 24-bit" : "", kindNames[wd.kind]);
    }
    wd.m = m;
    pcWideView = m;
    pcWideCull = m > 0 ? m + wd.guard : 0;
    pcVerticalCull = verticalFor(&wd.disp) ? 32 : 0;
}

int pcWideGetMode(void) { return wd.kind; }

int pcWideSetMode(int kind) {
    int old = wd.kind;
    if (kind >= 0 && kind < PC_WIDE_KINDS) {
        wd.kind = kind;
        textureDumpMode(kind);
        setMargin(marginFor(&wd.disp));
    }
    return old;
}

void pcWideBlock(unsigned int reason, int on) {
    if (on) {
        wd.block |= reason;
    } else {
        wd.block &= ~reason;
    }
    setMargin(marginFor(&wd.disp));
}

/* ---- the opt-out list (pcWideOptOut) ---------------------------------------------- */

/* Lines "<kind> <id> <reason>"; '#' starts a comment. */
#ifdef __clang__
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wc23-extensions"
#endif
static const char optOutBuiltin[] = {
#embed "wide_optout.txt" suffix(, )
    0};
#ifdef __clang__
#pragma clang diagnostic pop
#endif

#define OPTOUT_MAX 1024
static struct {
    int loaded, n;
    struct {
        short kind, id;
        char why[96];
    } e[OPTOUT_MAX];
} optOut;

static void optOutParse(const char* s) {
    while (*s != '\0') {
        const char* end = strchr(s, '\n');
        size_t len = end != NULL ? (size_t)(end - s) : strlen(s);
        char line[256], kind[32];
        int id, used = 0;
        snprintf(line, sizeof(line), "%.*s", (int)(len < sizeof(line) ? len : sizeof(line) - 1), s);
        s += len + (end != NULL);
        if (sscanf(line, " %31s %d %n", kind, &id, &used) < 2 || kind[0] == '#' || optOut.n >= OPTOUT_MAX) {
            continue;
        }
        for (int k = 0; k < PC_WIDE_KINDS; k++) {
            if (strcmp(kind, kindNames[k]) == 0) {
                optOut.e[optOut.n].kind = (short)k;
                optOut.e[optOut.n].id = (short)id;
                snprintf(optOut.e[optOut.n].why, sizeof(optOut.e[0].why), "%s", line + used);
                optOut.n++;
            }
        }
    }
}

const char* pcWideOptOut(int kind, int id) {
    if (!optOut.loaded) {
        optOut.loaded = 1;
        const char* e = envText("XG_WIDE_OPTOUT");
        if (e == NULL) {
            optOutParse(optOutBuiltin);
        } else if (strcmp(e, "none") != 0) {
            FILE* f = fopen(e, "rb");
            char* text = NULL;
            long size = 0;
            if (f != NULL && fseek(f, 0, SEEK_END) == 0 && (size = ftell(f)) >= 0 && fseek(f, 0, SEEK_SET) == 0 &&
                (text = calloc((size_t)size + 1, 1)) != NULL && fread(text, 1, (size_t)size, f) == (size_t)size) {
                optOutParse(text);
            } else {
                gpuLog("wide: XG_WIDE_OPTOUT: cannot read %s", e);
            }
            free(text);
            if (f != NULL) {
                fclose(f);
            }
        }
    }
    for (int i = 0; i < optOut.n; i++) {
        if (optOut.e[i].kind == kind && optOut.e[i].id == id) {
            return optOut.e[i].why;
        }
    }
    return NULL;
}

int wideMargin(void) {
    return wd.m;
}

int pcFieldCompassViewOffset(PcFieldCompassAnchor anchor) {
    return pcFieldCompassOffset(anchor, pcWideView, wd.disp.w, wd.disp.clocks);
}

/* M for a display: the w:h frame's width in GPU clocks, less the picture's,
 * halved, in pixels. */
static int marginFor(const GpuDisplay* d) {
    int aw, ah;
    if (presentAspect(&aw, &ah) != PRESENT_ASPECT_WIDE || !(wd.ready & (1u << wd.kind)) || wd.block != 0) {
        return 0;
    }
    if (!d->enabled || d->rgb24 || d->w < 256 || d->w > 640 || d->clocks <= 0) {
        return 0;
    }
    double frameClocks = 1920.0 * aw / ah;
    double m = (frameClocks / d->clocks - d->w) / 2.0;
    if (m <= 0) {
        return 0;
    }
    int mi = ((int)ceil(m) + 3) & ~3;
    int cap = ((WIDE_FRAME_W - d->w) / 2) & ~3;
    return mi < cap ? mi : cap;
}

/* The first display, if the current mode would give it margins. */
int wideStartupWidth(void) {
    GpuDisplay d = {.w = 320, .h = 240, .clocks = 8, .enabled = 1};
    int m = marginFor(&d);
    return m ? d.w + 2 * m : 0;
}

/* ---- frame buffers --------------------------------------------------------------- */

static int overlaps(VRect a, VRect b) {
    return a.x0 <= b.x1 && b.x0 <= a.x1 && a.y0 <= b.y1 && b.y0 <= a.y1;
}

static int inside(VRect a, VRect b) {
    return a.x0 >= b.x0 && a.x1 <= b.x1 && a.y0 >= b.y0 && a.y1 <= b.y1;
}

static int fbWidth(const WideFb* f) {
    return f->r.x1 - f->r.x0 + 1;
}

/* A full-screen area at the display's x: a frame buffer. */
static int candidate(VRect r) {
    int w = r.x1 - r.x0 + 1, h = r.y1 - r.y0 + 1;
    int dw = wd.disp.w > 0 ? wd.disp.w : 320;
    /* Not taller than the display (a clear over both buffers of a 218-line
     * mode would join them into one, whose margins the next frame clears). */
    int dh = wd.disp.h > 256 ? wd.disp.h : 256;
    /* Inside VRAM: a clear drawn as a tile comes as the game wrote it
     * (gp0ClearImage), and the copies of a frame buffer go by its corners. */
    return r.x0 == (wd.disp.w > 0 ? wd.disp.x : 0) && (w == dw || w == 320) && h >= 192 && h <= dh && w <= 640 &&
           r.y0 >= 0 && r.x1 < VRAM_W && r.y1 < VRAM_H;
}

static WideFb* findFb(VRect r, int create) {
    int widest = wd.disp.w > 320 ? wd.disp.w : 320;
    for (int i = 0; i < MAX_FBS; i++) {
        if (create && candidate(r) && wd.fb[i].used && wd.fb[i].kind != wd.kind &&
            wd.fb[i].r.y0 == r.y0 && wd.fb[i].r.y1 != r.y1) wd.fb[i].used = 0;
        if (wd.fb[i].used && fbWidth(&wd.fb[i]) > widest) {
            /* A wider mode's (a 640-wide screen's, the display is narrower
             * now): its draw areas are not this mode's frame buffers. */
            wd.fb[i].used = 0;
            if (wd.log) {
                gpuLog("wide %u: frame buffer (%d,%d) %d wide dropped", wd.vblank, wd.fb[i].r.x0, wd.fb[i].r.y0,
                       fbWidth(&wd.fb[i]));
            }
        }
        if (wd.fb[i].used && inside(r, wd.fb[i].r)) {
            return &wd.fb[i];
        }
    }
    if (!create || !candidate(r)) {
        return NULL;
    }
    WideFb* f = NULL;
    for (int i = 0; i < MAX_FBS; i++) {
        /* Another mode's buffers on the same rows go. */
        if (wd.fb[i].used && overlaps(wd.fb[i].r, (VRect){0, r.y0, WIDE_FRAME_W - 1, r.y1})) {
            WideFb* old = &wd.fb[i];
            int shownEnd = wd.disp.y + wd.disp.h - 1;
            /* Field -> map creates the back buffer at y=216 while the
             * field's 224-row front buffer is still displayed at y=0.
             * Only its eight hidden native rows overlap. Its expanded
             * picture lives in the other 256-row slot: retain that front
             * picture until the map actually replaces it, instead of
             * briefly falling back to the smaller native view. */
            if (old->active && old->vertical && old->clean && old->kind != wd.kind &&
                wd.disp.enabled && old->r.y0 == wd.disp.y && old->r.y0 == 0 &&
                shownEnd < r.y0 && shownEnd < old->r.y1 && r.y0 > 0 &&
                inside((VRect){wd.disp.x, wd.disp.y, wd.disp.x + wd.disp.w - 1, shownEnd}, old->r)) {
                old->bottom += old->r.y1 - shownEnd;
                old->r.y1 = shownEnd;
                continue;
            }
            wd.fb[i].used = 0;
        }
    }
    for (int i = 0; i < MAX_FBS && f == NULL; i++) {
        if (!wd.fb[i].used) {
            f = &wd.fb[i];
        }
    }
    if (f == NULL) {
        f = &wd.fb[0];
    }
    memset(f, 0, sizeof(*f));
    f->used = 1;
    f->kind = wd.kind;
    f->r = r;
    f->needBegin = 1;
    if (wd.log) {
        gpuLog("wide %u: frame buffer (%d,%d) %dx%d", wd.vblank, r.x0, r.y0, r.x1 - r.x0 + 1, r.y1 - r.y0 + 1);
    }
    return f;
}

/* Whether r overlaps a frame buffer. */
static int overFb(VRect r) {
    for (int i = 0; i < MAX_FBS; i++) {
        if (wd.fb[i].used && overlaps(wd.fb[i].r, r)) {
            return 1;
        }
    }
    return 0;
}

/* Why a frame is shown 4:3 (WideFb.why), and why a display shows no wide
 * picture (noneWhy): a saved reason is one of these (reasonHold). */
enum { WHY_CAPTURE, WHY_FRAME, WHY_RGB24, WHY_MOVIE, WHY_EFFECT, WHY_OPTOUT, WHY_WIDTH, WHY_NOT_DRAWN, WHY_MARGIN, WHYS };
static const char* const whyText[WHYS] = {
    [WHY_CAPTURE] = "textured from a screen capture",
    [WHY_FRAME] = "textured from a frame buffer",
    [WHY_RGB24] = "24-bit display (a movie)",
    [WHY_MOVIE] = "blocked: movie",
    [WHY_EFFECT] = "blocked: effect",
    [WHY_OPTOUT] = "blocked: opt-out",
    [WHY_WIDTH] = "display width out of range",
    [WHY_NOT_DRAWN] = "no frame buffer drawn at the display",
    [WHY_MARGIN] = "frame buffer drawn without this margin",
};
static char kindWhy[PC_WIDE_KINDS][48]; /* ... or that its kind is not ready */

static void unclean(WideFb* f, const char* why) {
    if (f->clean && wd.log) {
        gpuLog("wide %u: frame buffer (%d,%d) 4:3 this frame: %s", wd.vblank, f->r.x0, f->r.y0, why);
    }
    if (f->clean) {
        f->why = why;
    }
    f->clean = 0;
}

/* The extra scene rows f gets above and below it this frame (expanded
 * vertical framing), and its rows' offset in the wide target. */
static void frameLines(const WideFb* f, int* top, int* bottom, int* dy) {
    int h = f->r.y1 - f->r.y0 + 1;
    *top = *bottom = *dy = 0;
    if (linesFor(&wd.disp)) {
        *top = wd.disp.tvLine;
        *bottom = 240 - *top - h;
        if (*bottom < 0) *bottom = 0;
        if (h + *top + *bottom <= 252) {
            /* Battle buffers touch at y=216; fields use y=256. Each gets
             * its own 256-line slot, so neither expansion can touch the other. */
            *dy = ((f->r.y0 == 0 ? 0 : 256) + *top - f->r.y0 + 3) & ~3;
            /* Whole multiples of four preserve the native dither phase. */
        } else *top = *bottom = 0;
    }
}

void pcWideFrameLines(int x, int y, int* top, int* bottom) {
    WideFb* f = wideActive() ? findFb((VRect){x, y, x, y}, 0) : NULL;
    int dy;
    *top = *bottom = 0;
    if (f != NULL) {
        frameLines(f, top, bottom, &dy);
    }
}

/* The box of what each frame buffer's frame drew so far in the wide target
 * (wideNoteScene): outside wd, so save states keep their layout; a frame
 * starts it empty (begin), a state loaded mid-frame at worst clips one
 * frame's effects to the 4:3 part. */
static struct {
    int any;
    VRect box;
} sceneBox[MAX_FBS];

void wideNoteScene(const WideDraw* d, VRect r) {
    if (d->fb < 0 || d->fb >= MAX_FBS || r.x0 > r.x1 || r.y0 > r.y1) return;
    VRect* b = &sceneBox[d->fb].box;
    if (!sceneBox[d->fb].any) {
        *b = r;
        sceneBox[d->fb].any = 1;
        return;
    }
    b->x0 = r.x0 < b->x0 ? r.x0 : b->x0;
    b->y0 = r.y0 < b->y0 ? r.y0 : b->y0;
    b->x1 = r.x1 > b->x1 ? r.x1 : b->x1;
    b->y1 = r.y1 > b->y1 ? r.y1 : b->y1;
}

/* An effect is drawn in the margins and extra rows only over the scene's box;
 * the unwidened draw area (the 4:3 picture's) stays whole, so the centre is
 * VRAM's. Nothing drawn yet: the unwidened area alone. */
void wideSceneClip(const WideDraw* d, int* x0, int* y0, int* x1, int* y1) {
    VRect s = {d->edgeX0, d->edgeY0, d->edgeX1, d->edgeY1};
    if (d->fb >= 0 && d->fb < MAX_FBS && sceneBox[d->fb].any) {
        VRect b = sceneBox[d->fb].box;
        s.x0 = b.x0 < s.x0 ? b.x0 : s.x0;
        s.y0 = b.y0 < s.y0 ? b.y0 : s.y0;
        s.x1 = b.x1 > s.x1 ? b.x1 : s.x1;
        s.y1 = b.y1 > s.y1 ? b.y1 : s.y1;
    }
    *x0 = s.x0 > *x0 ? s.x0 : *x0;
    *y0 = s.y0 > *y0 ? s.y0 : *y0;
    *x1 = s.x1 < *x1 ? s.x1 : *x1;
    *y1 = s.y1 < *y1 ? s.y1 : *y1;
}

/* A new frame in f: margins cleared, and (with a new margin) the centre put
 * back in step with VRAM. */
static void begin(WideFb* f) {
    sceneBox[f - wd.fb].any = 0;
    f->cover = 0;
    int w = fbWidth(f), h = f->r.y1 - f->r.y0 + 1;
    int m = wd.m, top, bottom, dy;
    frameLines(f, &top, &bottom, &dy);
    int changed = !f->active || f->m != m || f->dy != dy || f->top != top || f->bottom != bottom;
    if (changed) {
        gvkCopy(0, f->r.x0, f->r.y0, 1, m, f->r.y0 + dy, w, h);
        f->hasDirty = 0;
    }
    if (!wd.keepMargins || changed) {
        gp0WideFill((VRect){0, f->r.y0 + dy - top, m - 1, f->r.y1 + dy + bottom}, 0);
        gp0WideFill((VRect){m + w, f->r.y0 + dy - top, w + 2*m - 1, f->r.y1 + dy + bottom}, 0);
        gp0WideFill((VRect){m, f->r.y0 + dy - top, m + w - 1, f->r.y0 + dy - 1}, 0);
        gp0WideFill((VRect){m, f->r.y1 + dy + 1, m + w - 1, f->r.y1 + dy + bottom}, 0);
        f->shifted = 0;
        f->maskAll = 0;
        f->nMask = 0;
    }
    f->m = m;
    f->top = top;
    f->bottom = bottom;
    f->dy = dy;
    f->active = 1;
    f->vertical = top != 0 || bottom != 0;
    f->needBegin = 0;
    f->clean = 1;
    f->why = NULL;
}

static VRect clipTo(VRect a, VRect b) {
    VRect r = {a.x0 > b.x0 ? a.x0 : b.x0, a.y0 > b.y0 ? a.y0 : b.y0, a.x1 < b.x1 ? a.x1 : b.x1,
               a.y1 < b.y1 ? a.y1 : b.y1};
    return r;
}

/* VRAM rectangle r (inside f) copied to the wide picture's centre. */
static void mirror(WideFb* f, VRect r) {
    gvkCopy(0, r.x0, r.y0, 1, r.x0 - f->r.x0 + f->m, r.y0 + f->dy, r.x1 - r.x0 + 1, r.y1 - r.y0 + 1);
}

/* What commands the wide target did not get drew in f, into its centre,
 * before anything else draws or reads it there. */
static void flushDirty(WideFb* f) {
    if (f != NULL && f->hasDirty) {
        f->hasDirty = 0;
        f->vertical = 0; /* a draw without extra lines cannot supply them */
        if (f->active) {
            mirror(f, f->dirty);
        }
    }
}

void wideNoteDraw(VRect r) {
    if (!wideActive()) {
        return;
    }
    for (int i = 0; i < MAX_FBS; i++) {
        WideFb* f = &wd.fb[i];
        if (!f->used || !f->active || !overlaps(f->r, r)) {
            continue;
        }
        VRect c = clipTo(r, f->r);
        if (!f->hasDirty) {
            f->dirty = c;
            f->hasDirty = 1;
            if (wd.log) {
                gpuLog("wide %u: frame buffer (%d,%d) drawn outside the wide target at (%d,%d)", wd.vblank, f->r.x0,
                       f->r.y0, c.x0, c.y0);
            }
        } else {
            f->dirty.x0 = c.x0 < f->dirty.x0 ? c.x0 : f->dirty.x0;
            f->dirty.y0 = c.y0 < f->dirty.y0 ? c.y0 : f->dirty.y0;
            f->dirty.x1 = c.x1 > f->dirty.x1 ? c.x1 : f->dirty.x1;
            f->dirty.y1 = c.y1 > f->dirty.y1 ? c.y1 : f->dirty.y1;
        }
    }
}

/* f, ready for drawing in this frame; NULL when the frame is not wide. */
static WideFb* drawing(WideFb* f) {
    if (f == NULL || !wideActive()) {
        return NULL;
    }
    if (fbWidth(f) + 2 * wd.m > WIDE_W) {
        /* A wider mode's, left over (findFb): the target has no room for it
         * beside so wide a margin. */
        f->used = 0;
        return NULL;
    }
    if (f->needBegin || !f->active || f->m != wd.m) {
        begin(f);
    }
    flushDirty(f);
    return f;
}

/* Margins for a picture that has none (VRAM columns x0..x1, rows y0..y1),
 * on target rows ty0.. beside its centre at m..m+w-1: each row in the
 * colour VRAM has all across it (a cleared background goes on to the
 * screen's edges), else black. */
static void plainMargins(int x0, int x1, int y0, int y1, int ty0, int m, int w) {
    if (m <= 0 || y0 > y1) {
        return;
    }
    x1 = x1 < VRAM_W ? x1 : VRAM_W - 1;
    y1 = y1 < VRAM_H ? y1 : VRAM_H - 1;
    /* The CPU's copy of VRAM is current there unless the GPU drew since. */
    int known = x0 <= x1 && !vramIsDrawn((VRect){x0, y0, x1, y1});
    int runStart = y0;
    uint32_t runRgb = 0;
    for (int y = y0; y <= y1 + 1; y++) {
        uint32_t rgb = 0;
        if (y <= y1 && known) {
            const uint16_t* row = &vramShadow[y][0];
            uint16_t c = row[x0];
            int x = x0 + 1;
            while (x <= x1 && row[x] == c) {
                x++;
            }
            if (x > x1) {
                rgb = (uint32_t)(c & 31) << 3 | (uint32_t)((c >> 5) & 31) << 11 | (uint32_t)((c >> 10) & 31) << 19;
            }
        }
        if (y > y1 || (y > runStart && rgb != runRgb)) {
            int t0 = ty0 + runStart - y0, t1 = ty0 + y - 1 - y0;
            gp0WideFill((VRect){0, t0, m - 1, t1}, runRgb);
            gp0WideFill((VRect){m + w, t0, w + 2 * m - 1, t1}, runRgb);
            runStart = y;
        }
        runRgb = rgb;
    }
}

/* Margins on rows y0..y1 of f where a picture without margins replaced
 * those rows (plainMargins), unless the game keeps the last frame's margins. */
static void pictureMargins(WideFb* f, int y0, int y1) {
    if (wd.keepMargins || wd.narrowBackdrop || y0 > y1) {
        return;
    }
    plainMargins(f->r.x0, f->r.x1, y0, y1, y0 + f->dy, f->m, fbWidth(f));
}

/* Whether the PC_WIDE_BELOW rows under f are free: inside VRAM's height, and
 * no other frame buffer there (fields: 224-255 and 480-511; battle's buffers
 * touch, so it has none). */
static int belowFree(const WideFb* f) {
    if (f->top || f->bottom) return 0; /* vertical bands own the spare rows */
    VRect below = {0, f->r.y1 + 1, WIDE_FRAME_W - 1, f->r.y1 + WIDE_BELOW_ROWS};
    if (below.y1 >= VRAM_H) {
        return 0;
    }
    for (int i = 0; i < MAX_FBS; i++) {
        if (&wd.fb[i] != f && wd.fb[i].used && overlaps(wd.fb[i].r, below)) {
            return 0;
        }
    }
    return 1;
}

int wideDrawTarget(int clipX0, int clipY0, int clipX1, int clipY1, WideDraw* out) {
    if (!wideActive()) {
        return 0;
    }
    VRect clip = {clipX0, clipY0, clipX1, clipY1};
    WideFb* f = drawing(findFb(clip, 1));
    if (f == NULL) {
        return 0;
    }
    int shift = wd.m - f->r.x0;
    out->shift = shift;
    out->shiftY = f->dy;
    out->edgeY0 = clipY0 + f->dy;
    out->edgeY1 = clipY1 + f->dy;
    out->clipY0 = clipY0 + f->dy - (clipY0 <= f->r.y0 ? f->top : 0);
    out->clipY1 = clipY1 + f->dy + (clipY1 >= f->r.y1 ? f->bottom : 0);
    out->edgeX0 = clipX0 + shift;
    out->edgeX1 = clipX1 + shift;
    /* Only the sides at the frame buffer's edges widen (a script may narrow
     * the draw area). */
    out->clipX0 = (clipX0 <= f->r.x0 ? f->r.x0 - wd.m : clipX0) + shift;
    out->clipX1 = (clipX1 >= f->r.x1 ? f->r.x1 + wd.m : clipX1) + shift;
    out->fb = (int)(f - wd.fb);
    out->fbY1 = f->r.y1 + f->dy;
    out->belowY1 = out->fbY1 + (belowFree(f) ? WIDE_BELOW_ROWS : 0);
    return 1;
}

/* r (frame buffer pixels) joins f's shifted places: merged into a rectangle
 * it touches, else a new one, else (all used) the one it grows least. */
static void addMask(WideFb* f, VRect r) {
    int w = fbWidth(f), h = f->r.y1 - f->r.y0 + 1;
    r = clipTo(r, (VRect){0, 0, w - 1, h - 1});
    if (r.x0 > r.x1 || r.y0 > r.y1 || f->maskAll) {
        return;
    }
    int best = -1;
    int bestGrowth = 0;
    for (int i = 0; i < f->nMask; i++) {
        VRect m = f->mask[i];
        VRect u = {m.x0 < r.x0 ? m.x0 : r.x0, m.y0 < r.y0 ? m.y0 : r.y0, m.x1 > r.x1 ? m.x1 : r.x1,
                   m.y1 > r.y1 ? m.y1 : r.y1};
        int growth = (u.x1 - u.x0 + 1) * (u.y1 - u.y0 + 1) - (m.x1 - m.x0 + 1) * (m.y1 - m.y0 + 1);
        int touches = r.x0 <= m.x1 + 1 && m.x0 <= r.x1 + 1 && r.y0 <= m.y1 + 1 && m.y0 <= r.y1 + 1;
        if (touches || (f->nMask == WIDE_MASKS && (best < 0 || growth < bestGrowth))) {
            best = i;
            bestGrowth = growth;
            if (touches) {
                break;
            }
        }
    }
    if (best < 0) {
        f->mask[f->nMask++] = r;
        return;
    }
    VRect* m = &f->mask[best];
    *m = (VRect){m->x0 < r.x0 ? m->x0 : r.x0, m->y0 < r.y0 ? m->y0 : r.y0, m->x1 > r.x1 ? m->x1 : r.x1,
                 m->y1 > r.y1 ? m->y1 : r.y1};
}

/* f's centre is not VRAM's in a place not known: all of it. */
static void shiftedAll(WideFb* f) {
    f->shifted = 1;
    f->maskAll = 1;
}

/* Whether f's centre differs from VRAM inside r (VRAM coordinates). */
static int shiftedIn(const WideFb* f, VRect r) {
    if (!f->shifted || f->maskAll) {
        return f->shifted;
    }
    for (int i = 0; i < f->nMask; i++) {
        VRect m = f->mask[i];
        if (overlaps((VRect){m.x0 + f->r.x0, m.y0 + f->r.y0, m.x1 + f->r.x0, m.y1 + f->r.y0}, r)) {
            return 1;
        }
    }
    return 0;
}

void wideNoteShifted(const WideDraw* d, VRect box) {
    WideFb* f = &wd.fb[d->fb];
    f->shifted = 1;
    /* target x = frame buffer x + m, target y = VRAM y + dy */
    int y = f->dy + f->r.y0;
    addMask(f, (VRect){box.x0 - f->m, box.y0 - y, box.x1 - f->m, box.y1 - y});
}

/* ---- captures ---------------------------------------------------------------------- */

static void dropSlots(VRect r) {
    for (int k = 0; k < WIDE_SLOTS; k++) {
        if (wd.slot[k].used && overlaps(wd.slot[k].r, r)) {
            wd.slot[k].used = 0;
            if (wd.log) {
                gpuLog("wide %u: capture (%d,%d) dropped", wd.vblank, wd.slot[k].r.x0, wd.slot[k].r.y0);
            }
        }
    }
    wideSlotsLive = 0;
    for (int k = 0; k < WIDE_SLOTS; k++) {
        wideSlotsLive |= wd.slot[k].used;
    }
}

void wideNoteWrite(VRect r) {
    if (movieFrame.x1 && overlaps(movieFrame, r)) movieFrame = (VRect){0};
    if (wideSlotsLive) dropSlots(r);
}

/* A slot for a new capture: a free one, else the oldest part of a screen
 * (effects grab many strips a frame), else the oldest. */
static int slotFor(int whole) {
    int k = -1;
    for (int i = 0; i < WIDE_SLOTS && k < 0; i++) {
        if (!wd.slot[i].used) {
            k = i;
        }
    }
    for (int pass = 0; pass < 2 && k < 0; pass++) {
        for (int i = 0; i < WIDE_SLOTS; i++) {
            WideSlot* s = &wd.slot[i];
            if ((pass == 1 || !s->whole) && (k < 0 || s->age < wd.slot[k].age)) {
                k = i;
            }
        }
    }
    wd.slot[k].whole = whole;
    wd.slot[k].age = ++wd.slotAge;
    return k;
}

/* A row of black for the margins of captures and pictures without any. */
static const uint16_t blackRow[WIDE_W];

/* During a descending run of strip moves (libgpu.c walk), only the last
 * occupant of each slot needs its padding. The strip itself is always
 * copied in order. Finish the entire slot before any other packet, even
 * when a slot is no longer live: save states include the physical rows. */
static int deferPadding;
static int paddingY[WIDE_SLOTS];

void wideStripPadding(int defer) {
    if (!defer) {
        for (int k = 0; k < WIDE_SLOTS; k++) {
            if (!paddingY[k]) continue;
            gvkCopy(0, VRAM_W - WIDE_STRIP_W, paddingY[k], 1, WIDE_SLOT_X,
                    WIDE_SLOT_Y + k * WIDE_SLOT_H + WIDE_STRIP_H, WIDE_STRIP_W, WIDE_SLOT_H - WIDE_STRIP_H);
            paddingY[k] = 0;
        }
    }
    deferPadding = defer;
}

/* The capture at dst of src: the wide picture of src when f (the frame
 * buffer it is in) was drawn wide this frame, else the 4:3 picture in VRAM
 * (f NULL: VRAM at src, a whole-screen picture), with black margins when it
 * is the whole screen. Primitives textured from it use it in the wide pass,
 * and make the frame 4:3 unless the game handles them or the margins are
 * the black ones. */
static void capture(WideFb* f, VRect src, VRect dst) {
    int w = src.x1 - src.x0 + 1, h = src.y1 - src.y0 + 1;
    dropSlots(dst);
    if (h > WIDE_SLOT_H || (wd.m == 0 && fullHeightFor(&wd.disp))) {
        return;
    }
    flushDirty(f);
    /* The wide picture only when it was whole (a frame shown 4:3 may lack
     * what VRAM has). */
    int wideSrc = f != NULL && f->active && f->m == wd.m && f->clean;
    int whole = f == NULL || (src.x0 <= f->r.x0 && src.x1 >= f->r.x1);
    int full = wideSrc && whole;
    int narrow = whole && !full && wd.m > 0;
    int sm = full ? f->m : narrow ? wd.m : 0;
    if (w + 2 * sm > WIDE_W - WIDE_SLOT_X) {
        return;
    }
    int top = 0, bottom = 0, lines = 0;
    if (full && f->vertical && !fullHeightFor(&wd.disp) && src.y0 == f->r.y0 && h >= 192) {
        top = f->top;
        bottom = f->r.y1 + f->bottom - src.y1;
        if (bottom < 0) bottom = 0;
        lines = h + top + bottom <= WIDE_SLOT_H;
        if (!lines) top = bottom = 0;
    }
    int k = slotFor(sm > 0 || top || bottom);
    WideSlot* s = &wd.slot[k];
    s->used = 1;
    s->r = dst;
    s->m = sm;
    s->row = WIDE_SLOT_Y + k * WIDE_SLOT_H + top;
    s->top = top;
    s->bottom = bottom;
    s->shifted = wideSrc && shiftedIn(f, src); /* only where the frame's centre differs */
    s->narrow = narrow;
    /* Tell the copy about the last transfer before the first. Otherwise
     * a short capture and its padding can each grow the whole canvas. */
    int extra = WIDE_SLOT_H - top - h - bottom;
    if (dst.y0 + h + bottom + extra > VRAM_H) {
        extra = VRAM_H - dst.y0 - h - bottom;
    }
    if (extra < 0 || dst.x0 + w > VRAM_W) extra = 0;
    if (deferPadding && (sm || top || bottom || dst.x0 != VRAM_W - WIDE_STRIP_W || w != WIDE_STRIP_W ||
                         h != WIDE_STRIP_H || extra != WIDE_SLOT_H - h))
        wideStripPadding(0);
    gvkPrepareWideCapture(WIDE_SLOT_X + w + 2 * sm, s->row + h + bottom + extra, whole ? w : 0, h);
    if (wideSrc && !narrow) {
        gvkCopy(1, src.x0 - f->r.x0 + f->m - sm, src.y0 + f->dy - top, 1, WIDE_SLOT_X, s->row - top, w + 2 * sm, h + top + bottom);
    } else {
        gvkCopy(0, src.x0, src.y0, 1, WIDE_SLOT_X + sm, s->row, w, h);
    }
    if (narrow) {
        gvkUploadWide((VRect){WIDE_SLOT_X, s->row, WIDE_SLOT_X + sm - 1, s->row + h - 1}, blackRow, 0);
        gvkUploadWide((VRect){WIDE_SLOT_X + sm + w, s->row, WIDE_SLOT_X + 2 * sm + w - 1, s->row + h - 1}, blackRow,
                      0);
    }
    /* Rows of the capture below its frame buffer, and the slot's rows below
     * the capture (texels a stretched triangle's interpolation reaches): what
     * VRAM has there, as the PS1 reads them. A frame with extra scene lines
     * has its own picture in the first of those rows (the field's 224-line
     * grab of the world map's 216-line screen: VRAM has the other buffer's
     * sky there, which the PS1 never shows and the taller picture would). */
    int own = wideSrc ? f->r.y1 + (lines ? f->bottom : 0) : src.y1;
    int below = own < src.y1 ? own + 1 - src.y0 : h;
    if (below < h) {
        gvkCopy(0, src.x0, src.y0 + below, 1, WIDE_SLOT_X + sm, s->row + below, w, h - below);
    }
    if (deferPadding) {
        paddingY[k] = dst.y0 + h;
    } else if (extra > 0) {
        gvkCopy(0, dst.x0, dst.y0 + h + bottom, 1, WIDE_SLOT_X + sm, s->row + h + bottom, w, extra);
    }
    wideSlotsLive = 1;
    if (wd.log) {
        gpuLog("wide %u: capture (%d,%d) %dx%d -> (%d,%d), margins %d, lines %d/%d%s", wd.vblank, src.x0, src.y0, w, h, dst.x0,
               dst.y0, sm, top, bottom, narrow ? " (black)" : "");
    }
}

static WideSlot* slotAt(VRect r) {
    for (int k = 0; k < WIDE_SLOTS; k++) {
        WideSlot* s = &wd.slot[k];
        if (s->used && s->r.x0 == r.x0 && s->r.y0 == r.y0 && s->r.x1 == r.x1 && s->r.y1 == r.y1) {
            return s;
        }
    }
    return NULL;
}

/* A movie's last frame has no scene margins. The presentation pass may
 * already be zooming it to the wide frame; preserve that framing when the
 * field starts animating its capture. Only the private display copy changes. */
void pcWideCaptureZoom(int x, int y) {
    int movie = movieFrame.x0 == 704 && x == 704 && y == 256;
    movieFrame = (VRect){0};
    if (!wideActive() || wd.m == 0 || presentFillMode() != 1) return;
    int aw, ah;
    if (presentAspect(&aw, &ah) != PRESENT_ASPECT_WIDE || wd.disp.clocks <= 0 || ah <= 0) return;
    for (int k = 0; wideSlotsLive && k < WIDE_SLOTS; k++) {
        WideSlot* s = &wd.slot[k];
        if (!s->used || !s->narrow || s->r.x0 != x || s->r.y0 != y) continue;
        int w = s->r.x1-s->r.x0+1, h = s->r.y1-s->r.y0+1;
        double z = 1920.0 * aw / ah / (w * wd.disp.clocks);
        if (z <= 1.0) return;
        int vertical = verticalFor(&wd.disp);
        int top = vertical ? wd.disp.tvLine : 0;
        int bottom = vertical ? wd.disp.frameLines-top-h : 0;
        if (bottom < 0) bottom = 0;
        if (h+top+bottom > WIDE_SLOT_H) top = bottom = 0;
        int width = w+2*s->m, height = h+top+bottom;
        uint16_t* pixels = malloc(((size_t)w*h+(size_t)width*height)*sizeof(*pixels));
        if (!pixels) return;
        uint16_t* out = pixels+w*h;
        gp0Flush();
        gvkReadWide(pixels, WIDE_SLOT_X+s->m, s->row, w, h);
        double centreY = wd.disp.frameLines*0.5-wd.disp.tvLine;
        for (int yy = 0; yy < height; yy++) {
            int sy = (int)floor(wd.disp.h*0.5+(yy-top+0.5-centreY)/z);
            for (int xx = 0; xx < width; xx++) {
                int sx = (int)floor(w*0.5+(xx-s->m+0.5-w*0.5)/z);
                out[yy*width+xx] = sx >= 0 && sx < w && sy >= 0 && sy < h ? pixels[sy*w+sx] : 0;
            }
        }
        s->row += top-s->top;
        s->top = top; s->bottom = bottom;
        s->narrow = 0; s->shifted = 1;
        VRect dst = {WIDE_SLOT_X,s->row-top,WIDE_SLOT_X+width-1,s->row-top+height-1};
        gvkUploadWide(dst,out,width);
        /* The upload replicated the 1x zoom. Apply the same crop to the
         * replacement in the strips before the field starts drawing them. */
        if (movie && w == 320 && h == 224 && hiresHasDetail(s->r))
            gvkHiMovieZoom(s->r, dst, z, centreY + top, wd.disp.h);
        free(pixels);
        return;
    }
}

int pcWideCapture(const void* rect, int x, int y) {
    const int16_t* r = rect; /* RECT: x, y, w, h */
    if (!wideActive() || r[2] <= 0 || r[3] <= 0) {
        return 0;
    }
    VRect src = {r[0], r[1], r[0] + r[2] - 1, r[1] + r[3] - 1};
    VRect dst = {x, y, x + r[2] - 1, y + r[3] - 1};
    gp0Flush();
    WideFb* f = findFb(src, 0);
    if (f == NULL) {
        /* Taller than the frame buffer it starts in (a battle's 224-line
         * capture of the world map's 216-line screen): the rows below come
         * from what lies there, as in VRAM. */
        f = findFb((VRect){src.x0, src.y0, src.x1, src.y0}, 0);
    }
    if (f == NULL) {
        return 0;
    }
    capture(f, src, dst);
    WideSlot* s = slotAt(dst);
    return s != NULL ? s->m : 0;
}

int pcWideCaptureVram(const void* rect) {
    const int16_t* r = rect; /* RECT: x, y, w, h */
    if (!wideActive() || r[2] <= 0 || r[3] <= 0) {
        return 0;
    }
    VRect dst = {r[0], r[1], r[0] + r[2] - 1, r[1] + r[3] - 1};
    gp0Flush();
    capture(NULL, dst, dst);
    WideSlot* s = slotAt(dst);
    return s != NULL ? s->m : 0;
}

int pcWideCaptureMask(const void* rect, int x, int y) {
    const int16_t* r = rect;
    int m = pcWideCapture(rect, x, y);
    WideSlot* s = wideActive() ? slotAt((VRect){x, y, x + r[2] - 1, y + r[3] - 1}) : NULL;
    if (s == NULL) {
        return 0;
    }
    /* The margins as the CPU leaves the 4:3 part: each texel's mask bit set. */
    int w = r[2] + 2 * m, h = r[3] + s->top + s->bottom;
    int row = s->row - s->top;
    uint16_t* buf = malloc((size_t)w * h * sizeof(uint16_t));
    if (buf == NULL) {
        return 0;
    }
    gvkReadWide(buf, WIDE_SLOT_X, row, w, h);
    for (size_t i = 0; i < (size_t)w * h; i++) {
        buf[i] |= 0x8000;
    }
    /* Only the mask bit changed: the hi-res copy keeps its pixels. */
    gvkUploadWideMasked((VRect){WIDE_SLOT_X, row, WIDE_SLOT_X + w - 1, row + h - 1}, buf, w);
    free(buf);
    /* The centre stays the wide picture's (2D moved to the edges shows once);
     * the slot is marked shifted when that differs from VRAM's. */
    return m;
}

void pcWideKeepMargins(int on) {
    wd.keepMargins = on;
}

void pcWideNarrowBackdrop(int on) {
    wd.narrowBackdrop = on;
}

int pcWideCapturedScene(int x, int y, int w, int h) {
    if (!wideActive() || w <= 0 || h <= 0) return 0;
    WideSlot* s = wideSlotsLive ? slotAt((VRect){x,y,x+w-1,y+h-1}) : NULL;
    return s && !s->narrow && (s->m || s->top || s->bottom);
}

int pcWideCaptureMargin(int x, int y) {
    if (!wideActive()) {
        return 0;
    }
    for (int k = 0; wideSlotsLive && k < WIDE_SLOTS; k++) {
        WideSlot* s = &wd.slot[k];
        if (s->used && s->r.x0 <= x && x <= s->r.x1 && s->r.y0 <= y && y <= s->r.y1) {
            return s->m;
        }
    }
    return 0;
}

int pcWideCaptureLines(int x, int y, int* top, int* bottom) {
    for (int k = 0; wideActive() && wideSlotsLive && k < WIDE_SLOTS; k++) {
        WideSlot* s = &wd.slot[k];
        if (s->used && s->r.x0 <= x && x <= s->r.x1 && s->r.y0 <= y && y <= s->r.y1) {
            *top = s->top;
            *bottom = s->bottom;
            return 1;
        }
    }
    *top = *bottom = 0;
    return 0;
}

int pcWideCaptureReadFrame(const void* rect, void* buf, int maxPixels, int* m, int* top, int* bottom) {
    const int16_t* r = rect;
    WideSlot* s = wideActive() && wideSlotsLive ? slotAt((VRect){r[0], r[1], r[0] + r[2] - 1, r[1] + r[3] - 1}) : NULL;
    if (s == NULL || (r[2] + 2*s->m) * (r[3] + s->top + s->bottom) > maxPixels) return 0;
    gp0Flush();
    *m = s->m; *top = s->top; *bottom = s->bottom;
    gvkReadWide(buf, WIDE_SLOT_X, s->row - s->top, r[2] + 2*s->m, r[3] + s->top + s->bottom);
    return 1;
}

/* Resolve the logical capture again after LoadImage: its private slot may
 * have moved. The arena blur covers the authored rows, as its native twin. */
int wideEffectRect(VRect key, VRect* physical, int* shifted) {
    WideSlot* s = wideActive() && wideSlotsLive ? slotAt(key) : NULL;
    if (!s) return 0;
    *physical = (VRect){WIDE_SLOT_X, s->row, WIDE_SLOT_X + key.x1 - key.x0 + 2*s->m,
                       s->row + key.y1 - key.y0};
    *shifted = s->shifted;
    return 1;
}

int pcWideCaptureRead(const void* rect, void* buf, int maxPixels) {
    const int16_t* r = rect;
    WideSlot* s = wd.m != 0 && wideSlotsLive ? slotAt((VRect){r[0], r[1], r[0] + r[2] - 1, r[1] + r[3] - 1}) : NULL;
    if (s == NULL || s->m == 0 || (r[2] + 2 * s->m) * r[3] > maxPixels) {
        return 0;
    }
    gp0Flush();
    gvkReadWide(buf, WIDE_SLOT_X, s->row, r[2] + 2 * s->m, r[3]);
    return s->m;
}

void pcWideCaptureLoadFrame(const void* rect, const void* buf, int m, int top, int bottom, int shifted) {
    const int16_t* r = rect;
    int w = r[2] + 2 * m, h = r[3] + top + bottom;
    if (!wideActive() || m < 0 || top < 0 || bottom < 0 || r[2] <= 0 || h <= 0 || h > WIDE_SLOT_H || w > WIDE_W - WIDE_SLOT_X) {
        return;
    }
    gp0Flush();
    VRect dst = {r[0], r[1], r[0] + r[2] - 1, r[1] + r[3] - 1};
    dropSlots(dst);
    int k = slotFor(1);
    WideSlot* s = &wd.slot[k];
    s->used = 1;
    s->r = dst;
    s->m = m;
    s->row = WIDE_SLOT_Y + k * WIDE_SLOT_H + top;
    s->top = top; s->bottom = bottom;
    s->shifted = shifted;
    s->narrow = 0;
    gvkUploadWide((VRect){WIDE_SLOT_X, s->row - top, WIDE_SLOT_X + w - 1, s->row - top + h - 1}, buf, w);
    wideSlotsLive = 1;
    if (wd.log) {
        gpuLog("wide %u: capture (%d,%d) %dx%d loaded, margins %d", wd.vblank, dst.x0, dst.y0, r[2], h, m);
    }
}

void pcWideCaptureLoad(const void* rect, const void* buf, int m, int shifted) {
    if (m > 0) pcWideCaptureLoadFrame(rect, buf, m, 0, 0, shifted);
}

/* A frame-sized picture in texture space: a screen capture (one made with
 * StoreImage and LoadImage, or a frame buffer that was not drawn wide). */
static int captureSized(VRect r) {
    int w = r.x1 - r.x0 + 1, h = r.y1 - r.y0 + 1;
    int dw = wd.disp.w > 0 ? wd.disp.w : 320;
    /* No taller than the display: a capture copies a frame buffer (battle
     * stages load 320x256 backdrop textures). */
    int dh = wd.disp.h > 0 ? wd.disp.h : 240;
    /* Not where frame buffers go (a mode's first picture before it draws). */
    return (w == dw || w == 320) && h >= 192 && h <= dh && h <= WIDE_SLOT_H && !candidate(r);
}

/* ---- textures ----------------------------------------------------------------------- */

uint32_t wideTexture(const WideDraw* d, uint32_t tpage, int u0, int u1, int v0, int v1, const WidePacket* pkt) {
    WideFb* f = &wd.fb[d->fb];
    int depth = (int)((tpage >> 7) & 3);
    int tx = (int)(tpage & 0xF) * 64;
    int ty = (int)((tpage >> 4) & 1) * 256;
    int shift = depth == 0 ? 2 : depth == 1 ? 1 : 0;
    VRect t = {tx + (u0 >> shift), ty + v0, tx + (u1 >> shift), ty + v1};
    /* The largest u and v are not sampled (right and bottom edges are not
     * drawn): a 16-line tile reading one 16-line capture must not count as
     * reading the next one too (the field distortion's strips). */
    if (t.x1 > t.x0) {
        t.x1--;
    }
    if (t.y1 > t.y0) {
        t.y1--;
    }
    int handled = pkt != NULL && (pkt->flags & (PC_WIDE_HANDLED | PC_WIDE_ONLY));
    int texDx = pkt != NULL ? pkt->texDx : 0;
    int texDy = pkt != NULL ? pkt->texDy : 0;
    if (depth != 2) {
        /* 4- and 8-bit texels are palette indices, not a picture of the
         * screen: whatever VRAM holds there (the field's opening credits draw
         * sprites whose texture page a screen capture overwrote), the wide
         * pass reads the same and draws the same where the 4:3 picture has
         * it, so nothing about the frame changes. */
        return 0;
    }
    for (int k = 0; wideSlotsLive && k < WIDE_SLOTS; k++) {
        WideSlot* s = &wd.slot[k];
        if (s->used && overlaps(s->r, t)) {
            if (!s->top && !s->bottom && !handled) f->vertical = 0;
            /* A capture with black margins: the wide picture draws what VRAM
             * does, and the margins stay what the frame has there. */
            if (!handled && !s->narrow) {
                unclean(f, whyText[WHY_CAPTURE]);
            }
            if (s->shifted) {
                shiftedAll(f);
            }
            return WIDE_TEX(WIDE_SLOT_X + s->m - s->r.x0 + texDx, s->row - s->r.y0 + texDy);
        }
    }
    for (int i = 0; i < MAX_FBS; i++) {
        WideFb* g = &wd.fb[i];
        VRect gr = g->r;
        if (g->used && pkt != NULL && (pkt->flags & PC_WIDE_BELOW) && belowFree(g)) {
            gr.y1 += WIDE_BELOW_ROWS; /* its scratch rows too */
        }
        if (g->used && g->active && overlaps(gr, t)) {
            if (!g->vertical && !handled) f->vertical = 0;
            if (!handled) {
                unclean(f, whyText[WHY_FRAME]);
            }
            return WIDE_TEX(g->m - g->r.x0 + texDx, g->dy + texDy);
        }
    }
    return 0;
}

int wideTransitionCaptureRect(VRect* rect) {
    for (int k = 0; wideSlotsLive && k < WIDE_SLOTS; k++) {
        const WideSlot* s = &wd.slot[k];
        if (s->used && s->r.x0 == 704 && s->r.y0 == 256 && s->r.x1 == 1023 && s->r.y1 == 479) {
            *rect = (VRect){WIDE_SLOT_X, s->row-s->top, WIDE_SLOT_X+320+2*s->m-1,
                           s->row-s->top+WIDE_SLOT_H-1};
            return 1;
        }
    }
    return 0;
}

/* ---- transfers ------------------------------------------------------------------------ */

void wideFill(VRect r, uint32_t rgb) {
    wideNoteWrite(r);
    if (!wideActive()) {
        return;
    }
    findFb(r, 1); /* a full-screen clear names its frame buffer */
    for (int i = 0; i < MAX_FBS; i++) {
        WideFb* f = &wd.fb[i];
        if (!f->used || !overlaps(f->r, r) || drawing(f) == NULL) {
            continue;
        }
        VRect c = clipTo(r, f->r);
        VRect t = {c.x0 - f->r.x0 + f->m, c.y0 + f->dy, c.x1 - f->r.x0 + f->m, c.y1 + f->dy};
        if (r.y0 <= f->r.y0) t.y0 -= f->top;
        if (r.y1 >= f->r.y1) t.y1 += f->bottom;
        if (r.x0 <= f->r.x0) {
            t.x0 = 0;
        }
        if (r.x1 >= f->r.x1) {
            t.x1 = fbWidth(f) + 2 * f->m - 1;
        }
        gp0WideFill(t, rgb);
        if (c.x0 == f->r.x0 && c.y0 == f->r.y0 && c.x1 == f->r.x1 && c.y1 == f->r.y1)
            gvkHiFrameCleared(c, f->m - f->r.x0, f->dy);
    }
}

/* A picture that comes from VRAM (a LoadImage, a MoveImage the wide
 * picture cannot copy) at r: into the centres of the frame buffers it
 * covers, with black margins beside whole rows of it. */
static void pictureInto(VRect r) {
    for (int i = 0; i < MAX_FBS; i++) {
        WideFb* f = &wd.fb[i];
        if (!f->used || !overlaps(f->r, r)) {
            continue;
        }
        VRect c = clipTo(r, f->r);
        /* A small CPU overlay (the game's PAUSE label) patches the frozen
         * frame. It neither starts a new draw nor replaces the extra rows.
         * Whole pictures still have only their authored native framing. */
        int picture = c.x0 == f->r.x0 && c.x1 == f->r.x1 &&
                      c.y0 == f->r.y0 && c.y1 - c.y0 + 1 >= 192;
        if (picture || !f->active || f->m != wd.m) {
            if (drawing(f) == NULL) continue;
        } else {
            flushDirty(f);
        }
        mirror(f, c);
        if (picture) f->vertical = 0; /* CPU artwork has no extra scene rows */
        if (c.x0 <= f->r.x0 && c.x1 >= f->r.x1) {
            pictureMargins(f, c.y0, c.y1);
        }
    }
}

void wideLoad(VRect r) {
    wideNoteWrite(r);
    if (!wideActive()) {
        return;
    }
    if (findFb(r, 0) == NULL && captureSized(r)) {
        capture(NULL, r, r);
        return;
    }
    pictureInto(r);
}

void wideMove(VRect src, VRect dst) {
    if (movieFrame.x1) {
        if (src.x0 == 0 && src.y0 == movieFrame.y0 && src.x1 == 319 && src.y1 == src.y0 + 223 &&
            movieFrame.x0 == 0 && (src.y0 == 256 ? dst.x0 == 0 && dst.y0 == 0 : dst.x0 == 704 && dst.y0 == 256))
            movieFrame = dst;
        else if (movieFrame.x0 == 0 || overlaps(movieFrame, dst))
            movieFrame = (VRect){0};
    }
    WideSlot* s = wideSlotsLive ? slotAt(src) : NULL;
    if (s == NULL && wideSlotsLive && src.y1 - src.y0 + 1 >= 192) {
        /* The world map captures 216 rows; menus restore 224. The extra
         * display rows supply that taller copy without reading unrelated
         * native VRAM below the capture. Keep the capture's original size. */
        for (int k = 0; k < WIDE_SLOTS; k++) {
            WideSlot* candidate = &wd.slot[k];
            if (candidate->used && candidate->r.x0 == src.x0 && candidate->r.x1 == src.x1 &&
                candidate->r.y0 == src.y0 && candidate->r.y1 < src.y1 &&
                src.y1 <= candidate->r.y1 + candidate->bottom) {
                s = candidate;
                break;
            }
        }
    }
    WideSlot keep = s != NULL ? *s : (WideSlot){0};
    if (wideSlotsLive) {
        dropSlots(dst);
    }
    if (!wideActive()) {
        return;
    }
    WideFb* from = findFb(src, 0);
    WideFb* to = findFb(dst, 0);
    if (to == NULL && (from != NULL || keep.used) && candidate(dst)) {
        /* A picture copied to where the next screen's buffers go: another
         * frame buffer's, or a capture's (the menu's first frame puts the
         * world map's 216-row capture back into its own 224-row buffer before
         * it has drawn there; as a picture from VRAM that frame had black
         * margins, no extra lines, and VRAM's leftovers in rows 216-223). */
        to = findFb(dst, 1);
        from = findFb(src, 0);
    }
    if (to == NULL) {
        if (from == NULL && !overFb(dst)) {
            /* Taller than the frame buffer it starts in (a field's 224-line
             * grab of the world map's 216-line screen), to texture space: as
             * pcWideCapture. */
            from = findFb((VRect){src.x0, src.y0, src.x1, src.y0}, 0);
            if (from != NULL && !(src.x0 <= from->r.x0 && src.x1 >= from->r.x1)) {
                from = NULL;
            }
        }
        if (from != NULL || captureSized(dst)) {
            capture(from, from != NULL ? src : dst, dst);
        }
        /* Over frame buffers without being inside one. */
        pictureInto(dst);
        return;
    }
    if (from != NULL && (!from->active || from->m != wd.m)) {
        from = NULL;
    }
    flushDirty(from);
    to = drawing(to);
    if (to == NULL) {
        return;
    }
    int w = dst.x1 - dst.x0 + 1, h = dst.y1 - dst.y0 + 1;
    int full = dst.x0 <= to->r.x0 && dst.x1 >= to->r.x1;
    int tw = fbWidth(to) + 2 * to->m;
    if (wd.log && (keep.used || wd.logMoves++ < 1000000)) {
        gpuLog("wide %u: move (%d,%d) %dx%d -> (%d,%d)%s", wd.vblank, src.x0, src.y0, w, h, dst.x0, dst.y0,
               keep.used ? " from a capture" : "");
    }
    if (keep.used) {
        to->vertical = keep.top || keep.bottom;
        /* A capture back into a frame: with its margins. */
        int x = dst.x0 - to->r.x0 + to->m - keep.m;
        int sx = WIDE_SLOT_X, cw = w + 2 * keep.m;
        if (x < 0) {
            sx -= x;
            cw += x;
            x = 0;
        }
        if (x + cw > tw) {
            cw = tw - x;
        }
        if (cw > 0) {
            int top = dst.y0 == to->r.y0 ? (keep.top < to->top ? keep.top : to->top) : 0;
            int available = to->r.y1 + to->bottom - dst.y1;
            int sourceBottom = keep.r.y1 + keep.bottom - src.y1;
            int bottom = dst.y0 == to->r.y0 && h >= wd.disp.h ? (sourceBottom < available ? sourceBottom : available) : 0;
            if (bottom < 0) bottom = 0;
            gvkCopy(1, sx, keep.row - top, 1, x, dst.y0 + to->dy - top, cw, h + top + bottom);
        }
        if (keep.shifted) {
            shiftedAll(to);
        }
        if (full && keep.m < to->m && !wd.keepMargins && !wd.narrowBackdrop) {
            /* Beyond the capture's margins (made with a smaller margin): black. */
            if (x > 0) {
                gp0WideFill((VRect){0, dst.y0 + to->dy, x - 1, dst.y0 + to->dy + h - 1}, 0);
            }
            if (x + cw < tw) {
                gp0WideFill((VRect){x + cw, dst.y0 + to->dy, tw - 1, dst.y0 + to->dy + h - 1}, 0);
            }
        }
        if (s != NULL) {
            *s = keep; /* a move from the capture does not change it */
            wideSlotsLive = 1;
        }
        return;
    }
    if (from != NULL) {
        to->vertical = from->vertical;
        int sfull = src.x0 <= from->r.x0 && src.x1 >= from->r.x1;
        if (sfull && full) {
            int top = src.y0 == from->r.y0 && dst.y0 == to->r.y0 ? (from->top < to->top ? from->top : to->top) : 0;
            int sa = from->r.y1 + from->bottom - src.y1, da = to->r.y1 + to->bottom - dst.y1;
            int bottom = src.y0 == from->r.y0 && dst.y0 == to->r.y0 && h >= wd.disp.h ? (sa < da ? sa : da) : 0;
            if (bottom < 0) bottom = 0;
            gvkCopy(1, 0, src.y0 + from->dy - top, 1, 0, dst.y0 + to->dy - top, tw, h + top + bottom);
        } else {
            gvkCopy(1, src.x0 - from->r.x0 + from->m, src.y0 + from->dy, 1, dst.x0 - to->r.x0 + to->m, dst.y0 + to->dy, w, h);
        }
        /* What the copied picture had beyond the 4:3 one comes with it. */
        if (from->shifted) {
            to->shifted = 1;
            to->maskAll |= from->maskAll;
            for (int i = 0; i < from->nMask && !to->maskAll; i++) {
                VRect m = clipTo(from->mask[i], (VRect){src.x0 - from->r.x0, src.y0 - from->r.y0,
                                                        src.x1 - from->r.x0, src.y1 - from->r.y0});
                int ox = (dst.x0 - to->r.x0) - (src.x0 - from->r.x0), oy = (dst.y0 - to->r.y0) - (src.y0 - from->r.y0);
                if (m.x0 <= m.x1 && m.y0 <= m.y1) {
                    addMask(to, (VRect){m.x0 + ox, m.y0 + oy, m.x1 + ox, m.y1 + oy});
                }
            }
        }
        return;
    }
    /* A picture from outside the frame buffers drawn wide (one the game
     * kept, a screen of the mode before): as a LoadImage. */
    pictureInto(dst);
}

/* ---- vertical blank ------------------------------------------------------------------------ */

/* Why display d shows no wide picture (f: the frame buffer it shows). */
static const char* noneWhy(const GpuDisplay* d, const WideFb* f) {
    if (d->rgb24) {
        return whyText[WHY_RGB24];
    }
    if (!(wd.ready & (1u << wd.kind))) {
        snprintf(kindWhy[wd.kind], sizeof(kindWhy[0]), "kind %s not ready", kindNames[wd.kind]);
        return kindWhy[wd.kind];
    }
    if (wd.block & PC_WIDE_BLOCK_MOVIE) {
        return whyText[WHY_MOVIE];
    }
    if (wd.block & PC_WIDE_BLOCK_EFFECT) {
        return whyText[WHY_EFFECT];
    }
    if (wd.block & PC_WIDE_BLOCK_OPTOUT) {
        return whyText[WHY_OPTOUT];
    }
    if (d->w < 256 || d->w > 640) {
        return whyText[WHY_WIDTH];
    }
    if (f == NULL) {
        return whyText[WHY_NOT_DRAWN];
    }
    return whyText[WHY_MARGIN];
}

void wideVBlank(const GpuDisplay* d) {
    wd.vblank++;
    wd.disp = *d;
    WideView* v = &wd.view;
    memset(v, 0, sizeof(*v));
    gvkWidePictureReset();
    for (int i = 0; i < MAX_FBS; i++) {
        flushDirty(&wd.fb[i]);
    }
    WideFb* shown = NULL;
    if (d->enabled && d->w > 0 && d->h > 0 && !d->rgb24) {
        WideFb* f = NULL;
        for (int i = 0; i < MAX_FBS; i++) {
            if (wd.fb[i].used && wd.fb[i].r.x0 <= d->x && d->x <= wd.fb[i].r.x1 && wd.fb[i].r.y0 <= d->y &&
                d->y <= wd.fb[i].r.y1) {
                f = &wd.fb[i];
            }
        }
        int next = marginFor(d);
        if (f != NULL) {
            /* Shown now: its next drawing starts a new frame. Shown wide only
             * when drawn with the margin of the frames being drawn now or
             * from now on (not by an earlier screen, or before the aspect
             * changed), and as wide as the display. */
            f->needBegin = 1;
            v->has = f->active && (f->m > 0 || f->top > 0 || f->bottom > 0) && (f->m == wd.m || f->m == next) && fbWidth(f) >= d->w &&
                     d->x - f->r.x0 + d->w + 2 * f->m <= WIDE_W; /* and all of it inside the target */
        }
        shown = f;
        if (!v->has && next > 0 && d->w + 2 * next <= WIDE_W && d->h <= WIDE_H - WIDE_VIEW_Y) {
            /* Nothing drawn wide is shown (a screen's first frame before it
             * is drawn, a picture loaded straight into the display): VRAM's
             * picture with black margins, made in the rows below the
             * captures. */
            int w = d->x + d->w <= VRAM_W ? d->w : VRAM_W - d->x;
            int h = d->y + d->h <= VRAM_H ? d->h : VRAM_H - d->y;
            int compact = gvkWidePictureBegin(d->w + 2 * next, d->h);
            gvkUploadWide((VRect){0, WIDE_VIEW_Y, d->w + 2 * next - 1, WIDE_VIEW_Y + d->h - 1}, blackRow, 0);
            gvkCopy(0, d->x, d->y, 1, next, WIDE_VIEW_Y, w, h);
            plainMargins(d->x, d->x + w - 1, d->y, d->y + h - 1, WIDE_VIEW_Y, next, d->w);
            if (compact) gvkWidePictureEnd(d->x, d->y, w, h, next);
            v->has = 1;
            v->m = next;
            v->x = 0;
            v->y = WIDE_VIEW_Y;
            v->w = d->w + 2 * next;
            v->h = d->h;
            v->clean = 1;
            /* Until a scene is drawn, keep Zoom applied to this narrow
             * VRAM picture just as it was before the mode handover. */
            v->wide = presentAspect(NULL, NULL) == PRESENT_ASPECT_WIDE && presentFillMode() != 1;
            if (wd.log) {
                gpuLog("wide %u: display (%d,%d) shown from VRAM", wd.vblank, d->x, d->y);
            }
            f = NULL;
        }
        /* Display lines below the frame buffer that are the frame's own extra
         * rows. VRAM has something else there for each buffer (the battle
         * selector's touch: the other buffer's first rows below one, nothing
         * below the other), so its rows would change with every flip. */
        int own = 0;
        if (v->has && f != NULL && f->vertical && f->clean && fullHeightFor(d)) {
            own = d->y + d->h - 1 - f->r.y1;
            own = own < 0 ? 0 : own < f->bottom ? own : f->bottom;
        }
        if (v->has && f != NULL && d->y + d->h - 1 > f->r.y1 + own) {
            /* Display lines below the frame buffer (a 240-line display of a
             * 224-line buffer): VRAM's, with plain margins. */
            int y0 = f->r.y1 + own + 1, n = d->y + d->h - y0;
            if (y0 + n > VRAM_H) {
                n = VRAM_H - y0;
            }
            if (n > 0) {
                gvkCopy(0, f->r.x0, y0, 1, f->m, y0 + f->dy, fbWidth(f), n);
                plainMargins(f->r.x0, f->r.x1, y0, y0 + n - 1, y0 + f->dy, f->m, fbWidth(f));
            }
        }
        if (v->has && f != NULL) {
            v->m = f->m;
            v->x = d->x - f->r.x0;
            v->y = d->y + f->dy;
            v->w = d->w + 2 * f->m;
            v->h = d->h;
            v->clean = f->clean;
            v->shifted = f->shifted;
            /* The shifted places, in the 4:3 frame's pixels (the display). */
            v->nMask = f->maskAll ? -1 : 0;
            for (int i = 0; !f->maskAll && i < f->nMask; i++) {
                VRect m = f->mask[i];
                int ox = f->r.x0 - d->x, oy = f->r.y0 - d->y;
                m = clipTo((VRect){m.x0 + ox, m.y0 + oy, m.x1 + ox, m.y1 + oy}, (VRect){0, 0, d->w - 1, d->h - 1});
                if (m.x0 <= m.x1 && m.y0 <= m.y1) {
                    v->mask[v->nMask++] = m;
                }
            }
            v->why = f->why;
            if (f->vertical && f->clean && verticalFor(d) && d->y == f->r.y0) {
                /* No higher than the target's first row: a frame drawn for a
                 * display that began higher on the TV (the field's, while the
                 * world map's is set already) has fewer rows above it than
                 * this display leaves, and those stay black. */
                v->top = d->tvLine < v->y ? d->tvLine : v->y;
                v->bottom = 240 - d->tvLine - d->h;
                v->y -= v->top;
                v->h += v->top + v->bottom;
            }
            int aspectWide = presentAspect(NULL, NULL) == PRESENT_ASPECT_WIDE;
            if (!aspectWide && (v->top || v->bottom || own)) {
                /* An aspect change can show a frame drawn with the previous
                 * horizontal margins until the next draw. Keep its centre. */
                v->x += v->m;
                v->w -= 2 * v->m;
                v->m = 0;
            }
            v->wide = f->clean && (aspectWide || v->top || v->bottom || own);
        }
    }
    if (!v->has && d->enabled && d->w > 0 && d->h > 0 && presentAspect(NULL, NULL) == PRESENT_ASPECT_WIDE) {
        v->none = noneWhy(d, shown);
    }
    if (wd.log) {
        /* The display and what it shows, when that changes. */
        static int last[10];
        int now[10] = {d->x, d->y, d->w, d->h, shown != NULL ? shown->r.x0 : -1, shown != NULL ? shown->r.y0 : -1,
                      shown != NULL ? shown->r.y1 : -1, v->has ? v->m : -1, v->top, v->bottom};
        if (memcmp(now, last, sizeof(now)) != 0) {
            memcpy(last, now, sizeof(now));
            gpuLog("wide %u: display (%d,%d) %dx%d, frame buffer (%d,%d)-%d, wide margin %d, lines %d/%d (vertical %d, clean %d, kind %d)", wd.vblank, d->x, d->y,
                   d->w, d->h, now[4], now[5], now[6], now[7], v->top, v->bottom,
                   shown ? shown->vertical : 0, shown ? shown->clean : 0, wd.kind);
        }
    }
    setMargin(marginFor(d));
    if (!wideActive()) {
        for (int i = 0; i < MAX_FBS; i++) {
            wd.fb[i].m = 0;
            wd.fb[i].active = 0;
        }
    }
}

const WideView* wideCurrentView(void) {
    return &wd.view;
}

/* The frame buffer that holds VRAM (x, y), the last of them as wideVBlank takes it. */
static WideFb* fbAt(int x, int y) {
    WideFb* f = NULL;
    for (int i = 0; i < MAX_FBS; i++) {
        if (wd.fb[i].used && wd.fb[i].r.x0 <= x && x <= wd.fb[i].r.x1 && wd.fb[i].r.y0 <= y && y <= wd.fb[i].r.y1) {
            f = &wd.fb[i];
        }
    }
    return f;
}

float wideFrameHalf(int w, int h) {
    return wd.disp.clocks > 0 && w > 0 && h > 0 ? (float)(1920.0 * w / h / wd.disp.clocks / 2.0) : 0;
}

void wideSceneCover(int x, int y, float zoom) {
    WideFb* f = fbAt(x, y);
    if (f != NULL) {
        f->cover = zoom;
    }
}

void wideSceneScaled(int x, int y, VRect frame, const SceneCover* cover) {
    WideFb* f = fbAt(x, y);
    int w = frame.x1 - frame.x0 + 1, h = frame.y1 - frame.y0 + 1;
    SceneCoverMap m;
    if (f == NULL || !sceneCoverMap(cover, w, h, 1, &m)) return;
    if (cover->zoom > 1.0f) shiftedAll(f); /* its centre is not VRAM's now */
    if (!sceneBox[f - wd.fb].any) return;
    /* What the scene drew went out with it: effects still to come are kept to that. */
    VRect* b = &sceneBox[f - wd.fb].box;
    float mx = (float)frame.x0 + sceneCoverMiddle(w, 0), my = (float)frame.y0 + sceneCoverMiddle(h, cover->hidden);
    VRect s = {(int)floorf(sceneCoverPlace(mx, cover->zoom, (float)b->x0)),
               (int)floorf(sceneCoverPlace(my, cover->zoom, (float)b->y0)),
               (int)ceilf(sceneCoverPlace(mx, cover->zoom, (float)b->x1 + 1.0f)) - 1,
               (int)ceilf(sceneCoverPlace(my, cover->zoom, (float)b->y1 + 1.0f)) - 1};
    *b = clipTo(s, (VRect){frame.x0 + m.left, frame.y0, frame.x0 + m.right - 1, frame.y1});
    if (b->x0 > b->x1 || b->y0 > b->y1) sceneBox[f - wd.fb].any = 0;
}

float wideViewCover(void) {
    const WideView* v = &wd.view;
    if (!v->has || !v->wide || v->m <= 0 || presentAspect(NULL, NULL) != PRESENT_ASPECT_WIDE) {
        return 0;
    }
    const WideFb* f = fbAt(wd.disp.x, wd.disp.y);
    /* Never more than the 4:3 picture filling the frame would be (a state
     * from before the scale has whatever its padding held). */
    float most = wd.disp.w > 0 ? (float)(wd.disp.w + 2 * v->m) / (float)wd.disp.w : 0;
    return f != NULL && f->cover >= 1.0f && f->cover <= most + 0.001f ? f->cover : 0;
}

int wideFrameView(VRect native, WideView* view) {
    memset(view, 0, sizeof(*view));
    if (!wideActive()) return 0;
    const WideFb* f = NULL;
    for (int i = 0; i < MAX_FBS; i++)
        if (wd.fb[i].used && !memcmp(&wd.fb[i].r, &native, sizeof(native))) { f = &wd.fb[i]; break; }
    if (!f || !f->active) return 0;
    if (!f->clean || f->hasDirty) return -1;
    view->has = view->wide = view->clean = 1;
    view->m = f->m; view->top = f->top; view->bottom = f->bottom;
    view->x = 0; view->y = f->r.y0 + f->dy - f->top;
    view->w = fbWidth(f) + 2 * f->m;
    view->h = f->r.y1 - f->r.y0 + 1 + f->top + f->bottom;
    return 1;
}

/* ---- pcWidePrim's table ------------------------------------------------------------------- */

static unsigned packetHash(OTag link) {
    uint64_t v = link;
    v ^= v >> 29;
    v *= 0x9E3779B97F4A7C15ull;
    return (unsigned)(v >> 40) & (PACKETS - 1);
}

static WidePacket* packetSlot(void* prim) {
    /* DrawOTag follows 56-bit links. Keep the original pointer in the saved
     * table, but compare only the address bits that also reach the draw. */
    OTag link = OT_LINK(prim);
    if (!link) return NULL;
    unsigned h = packetHash(link);
    while (wd.key[h] != NULL && OT_LINK(wd.key[h]) != link) h = (h + 1) & (PACKETS - 1);
    if (wd.key[h] == NULL) {
        if (wd.count >= PACKETS / 2) {
            gpuWarnOnce("widepackets", "GPU: more than %d tagged packets before a DrawOTag", PACKETS / 2);
            return NULL;
        }
        wd.key[h] = prim;
        wd.used[wd.count++] = (int)h;
        memset(&wd.val[h], 0, sizeof(wd.val[h]));
    }
    return &wd.val[h];
}

/* The marks that go with a packet's texture class, not with its place in the wide picture. */
#define LOOK_FLAGS (PC_WIDE_BATTLE_HUD_GLYPH | PC_WIDE_LETTER | PC_WIDE_LINE_ON_LEFT | PC_WIDE_LINE_ON_RIGHT)

void pcWidePrimTex2D(void* prim, int dx, unsigned int flags, int texDx, int texDy) {
    if (!wideActive()) return;
    WidePacket* p = packetSlot(prim);
    if (!p) return;
    /* XG_WIDE_NOSHIFT keeps 2D where the 4:3 picture has it; scratch pieces
     * (PC_WIDE_BELOW) are placed with dx, not laid out. */
    p->dx = wd.noShift && !(flags & PC_WIDE_BELOW) ? 0 : dx;
    p->flags = flags | (p->flags & LOOK_FLAGS);
    p->texDx = texDx;
    p->texDy = texDy;
}

void pcWidePrimTex(void* prim, int dx, unsigned int flags, int texDx) {
    pcWidePrimTex2D(prim, dx, flags, texDx, 0);
}

void pcTextureClass(void* prim, int kind) {
    if (kind < 0 || kind >= PC_TEX_CLASSES) return;
    if (wd.kind == PC_WIDE_BATTLE) {
        if (kind == PC_TEX_HUD) kind = PC_TEX_BATTLE_HUD;
        if (kind == PC_TEX_TEXT) kind = PC_TEX_BATTLE_TEXT;
        if (kind == PC_TEX_SPRITE) kind = PC_TEX_BATTLE_SPRITE;
    }
    WidePacket* p = packetSlot(prim);
    if (p) {
        p->texClass = kind;
        p->classified = 1;
        p->flags &= ~LOOK_FLAGS;
    }
}

void pcBattleHudGlyphPrim(void* prim) {
    WidePacket* p = packetSlot(prim);
    if (!p) return;
    p->texClass = wd.kind == PC_WIDE_BATTLE ? PC_TEX_BATTLE_TEXT : PC_TEX_TEXT;
    p->classified = 1;
    p->flags |= PC_WIDE_BATTLE_HUD_GLYPH;
}

void pcLetterPrim(void* prim) {
    WidePacket* p = packetSlot(prim);
    if (p) p->flags |= PC_WIDE_LETTER;
}

void pcTextLinePrim(void* prim, int on) {
    WidePacket* p = packetSlot(prim);
    if (p) p->flags |= on < 0 ? PC_WIDE_LINE_ON_LEFT : PC_WIDE_LINE_ON_RIGHT;
}

void pcTextureInterface(void* prim) {
    WidePacket* p = packetSlot(prim);
    if (p) p->interfaceArt = 1;
}

/* The slots figures leave to every other caller. A figure without a mark
 * counts as scenery, and at most a painted view is judged wrongly, or its
 * scale (scene_span.h); a text box without its slot would lose its place in
 * the wide frame. A quarter of what the table takes, and over four times the
 * most packets of every kind measured before one DrawOTag in a field (1789). */
#define FIGURE_RESERVE (PACKETS / 8)

void wideGearPrim(void* prim, unsigned group) {
    if (wd.count >= PACKETS / 2 - FIGURE_RESERVE) return;
    WidePacket* p = packetSlot(prim);
    if (p) p->gearGroup = group;
}

void wideFigurePrim(void* prim) {
    if (wd.kind != PC_WIDE_FIELD || !wideActive()) return;
    if (wd.count >= PACKETS / 2 - FIGURE_RESERVE && !widePacket(prim)) return;
    WidePacket* p = packetSlot(prim);
    if (p) p->figure = 1;
}

void pcFadePrim(void* prim) {
    WidePacket* p = packetSlot(prim);
    if (p) p->fade = 1;
}

void pcSceneBackdrop(void* prim) {
    WidePacket* p = packetSlot(prim);
    if (p) p->backdrop = 1;
}

/* Flags added to whatever treatment the packet has (PC_WIDE_SCENE_EFFECT,
 * PC_WIDE_NOT_SCENE): only the wide picture reads them. */
void pcWideFlags(void* prim, unsigned int flags) {
    if (!wideActive()) return;
    WidePacket* p = packetSlot(prim);
    if (p) p->flags |= flags;
}

/* The rows a packet of one GP0 command draws in: 1 with them in top and
 * bottom (one past the last), 0 when it draws nothing (a draw mode, an empty
 * rectangle), -1 when they cannot be told here (lines, fills, copies). */
static int packetRows(const OTag* p, int* top, int* bottom) {
    const uint32_t* w = (const uint32_t*)(p + 1);
    int len = (int)(*p >> 56), op = len > 0 ? (int)(w[0] >> 24) : 0;
#define ROW(word) ((int32_t)((word) << 5) >> 21) /* the GPU takes 11 bits */
    if (op == 0 || op >= 0xE0) return 0;
    if (op >= 0x60 && op < 0x80) {
        static const int fixed[4] = {0, 1, 8, 16};
        int size = op >> 3 & 3;
        int h = size ? fixed[size] : (int)(w[op & 4 ? 3 : 2] >> 16 & 0x1FF);
        *top = ROW(w[1]);
        *bottom = *top + h;
        return h > 0;
    }
    if (op >= 0x20 && op < 0x40) {
        int corners = op & 8 ? 4 : 3, words = 1 + (op >> 2 & 1) + (op >> 4 & 1);
        *top = *bottom = ROW(w[1]);
        for (int i = 1; i < corners; i++) {
            int y = ROW(w[1 + i * words]);
            if (y < *top) *top = y;
            if (y > *bottom) *bottom = y;
        }
        return *bottom > *top;
    }
#undef ROW
    return -1;
}

void pcWideParked(const void* ot, const void* head, int top, int bottom) {
    const OTag* p;
    int guard = 0;
    if (!verticalFor(&wd.disp)) return; /* no added rows */
    for (p = (const OTag*)OT_NEXT(*(const OTag*)ot); p != NULL && p != head; p = (const OTag*)OT_NEXT(*p)) {
        int y0, y1, rows = packetRows(p, &y0, &y1);
        if (rows < 0 || guard++ >= 4096) return;
        if (rows && y0 < top) top = y0;
        if (rows && y1 > bottom) bottom = y1;
    }
    if (p == NULL || (bottom > 0 && top < wd.disp.h)) return;
    for (p = (const OTag*)OT_NEXT(*(const OTag*)ot); p != head; p = (const OTag*)OT_NEXT(*p)) {
        pcWideFlags((void*)p, PC_WIDE_NATIVE_ONLY);
    }
}

static WideHostImage hostImages[255];
static uint32_t hostImageOff[255];
static unsigned hostImageCount;
static uint8_t* hostPixelBuf;
static uint32_t hostPixelUsed, hostPixelCap;

const WideHostImage* wideHostImage(unsigned idx) {
    if (idx < 1 || idx > hostImageCount || !hostPixelBuf) return NULL;
    hostImages[idx - 1].rgba = hostPixelBuf + hostImageOff[idx - 1];
    return &hostImages[idx - 1];
}

void pcTurnBoxPrim(void* prim, unsigned left, unsigned top, unsigned right, unsigned bottom) {
    WidePacket* p = packetSlot(prim);
    if (!p) return;
    p->dx = wideActive() && !wd.noShift ? pcWideView : 0;
    p->texClass = wd.kind == PC_WIDE_BATTLE ? PC_TEX_BATTLE_PORTRAIT : PC_TEX_HUD;
    p->classified = p->turnBox = 1;
    p->turnLeft = left;
    p->turnTop = top;
    p->turnRight = right;
    p->turnBottom = bottom;
    p->geometry = PC_GEOMETRY_ONLY;
}

void pcSkipHiPrim(void* prim) {
    WidePacket* p = packetSlot(prim);
    if (p) p->skipHi = 1;
}

void pcNativeTexelPrim(void* prim) {
    WidePacket* p = packetSlot(prim);
    if (p) p->nativeTexel = 1;
}

void pcHostImagePrim(void* prim, const void* rgba, int w, int h, int scale, int texClass,
                     int dx, unsigned int flags, unsigned long long revision) {
    if (!rgba || w < 1 || h < 1 || w > 256 || h > 256 || scale < 1 || scale > 8 ||
        texClass < 0 || texClass >= PC_TEX_CLASSES || hostImageCount >= 255)
        return;
    WidePacket* p = packetSlot(prim);
    if (!p) return;
    if (wd.kind == PC_WIDE_BATTLE) {
        if (texClass == PC_TEX_HUD) texClass = PC_TEX_BATTLE_HUD;
        if (texClass == PC_TEX_TEXT) texClass = PC_TEX_BATTLE_TEXT;
        if (texClass == PC_TEX_SPRITE) texClass = PC_TEX_BATTLE_SPRITE;
    }
    size_t bytes = (size_t)w * (size_t)h * (size_t)scale * (size_t)scale * 4u;
    if (bytes > UINT32_MAX - hostPixelUsed) return;
    if (hostPixelUsed + (uint32_t)bytes > hostPixelCap) {
        size_t need = (size_t)hostPixelUsed + bytes;
        size_t cap = hostPixelCap ? (size_t)hostPixelCap : 65536u;
        while (cap < need) cap *= 2u;
        uint8_t* grown = realloc(hostPixelBuf, cap);
        if (!grown) return;
        hostPixelBuf = grown;
        hostPixelCap = (uint32_t)cap;
    }
    memcpy(hostPixelBuf + hostPixelUsed, rgba, bytes);
    unsigned idx = ++hostImageCount;
    hostImageOff[idx - 1] = hostPixelUsed;
    hostPixelUsed += (uint32_t)bytes;
    hostImages[idx - 1] = (WideHostImage){
        .rgba = hostPixelBuf + hostImageOff[idx - 1],
        .rev = (uint64_t)revision,
        .w = (uint16_t)w,
        .h = (uint16_t)h,
        .scale = (uint8_t)scale,
    };
    if (wideActive()) {
        p->dx = wd.noShift && !(flags & PC_WIDE_BELOW) ? 0 : dx;
        p->flags = flags;
    }
    p->texClass = texClass;
    p->classified = 1;
    p->geometry = PC_GEOMETRY_ONLY;
    p->hostImage = idx;
}

void pcGeometryPrim(void* prim, int treatment) {
    WidePacket* p = packetSlot(prim);
    if (p) p->geometry = treatment;
}

void pcTextureClassDefault(void* prim, int kind) {
    const WidePacket* p = widePacket(prim);
    if (!p || !p->classified) pcTextureClass(prim, kind);
}

int pcWideShifts(void) {
    return !wd.noShift;
}

void pcWidePrim(void* prim, int dx, unsigned int flags) {
    pcWidePrimTex(prim, dx, flags, 0);
}

const WidePacket* widePacket(const void* packet) {
    if (wd.count == 0) {
        return NULL;
    }
    OTag link = OT_LINK(packet);
    unsigned h = packetHash(link);
    while (wd.key[h] != NULL) {
        if (OT_LINK(wd.key[h]) == link) {
            return &wd.val[h];
        }
        h = (h + 1) & (PACKETS - 1);
    }
    return NULL;
}

#define POSE_GROUPS 256
static PoseGroup poseGroups[POSE_GROUPS];
static int poseGroupCount;

void pcSpritePosePart(const void* actor, void* prim, const void* v0, const void* v1, const void* v2,
                      unsigned tpage, unsigned clut, int u, int v, int w, int h) {
    if (!actor || !prim) return;
    /* An actor's parts are submitted together; a new run starts a group. */
    if (!poseGroupCount || poseGroups[poseGroupCount - 1].actor != actor) {
        if (poseGroupCount == POSE_GROUPS) return;
        PoseGroup* g = &poseGroups[poseGroupCount++];
        memset(g, 0, sizeof(*g));
        g->actor = actor;
    }
    PoseGroup* g = &poseGroups[poseGroupCount - 1];
    WidePacket* p = packetSlot(prim);
    if (!p) return;
    if (g->n == POSE_PARTS) { g->overflow = 1; return; }
    g->part[g->n++] = (PosePart){.xy = {v0, v1, v2}, .cell = {(uint16_t)tpage, (uint16_t)clut, 0, u, v, w, h, 0, 0}}; /* sprite space: pcSpritePoseSpace */
    p->poseGroup = poseGroupCount;
}

void pcSpritePoseSpace(void* prim, unsigned view, int x0, int y0, int x1, int y1, int x2, int y2) {
    if (!prim || !poseGroupCount) return;
    WidePacket* p = packetSlot(prim);
    if (!p || p->poseGroup != poseGroupCount) return;
    PoseGroup* g = &poseGroups[poseGroupCount - 1];
    if (!g->n) return;
    g->view = view;
    PosePart* part = &g->part[g->n - 1];   /* the part pcSpritePosePart registered for this packet */
    part->sx[0] = (int16_t)x0; part->sy[0] = (int16_t)y0;
    part->sx[1] = (int16_t)x1; part->sy[1] = (int16_t)y1;
    part->sx[2] = (int16_t)x2; part->sy[2] = (int16_t)y2;
    part->space = 1;
}

void pcSpritePoseTiming(const void* actor, unsigned holdTables) {
    if (!actor || !poseGroupCount || !holdTables) return;
    PoseGroup* g = &poseGroups[poseGroupCount - 1];
    if (g->actor == actor) g->hintHold = holdTables;
}

/* The cache protects the last two actual draws, even across a put-back. */
static unsigned poseCacheSerial;
static unsigned poseSerial, heldPoseSerial;
unsigned widePoseSerial(void) { return poseCacheSerial; }
unsigned widePoseTime(void) { return poseSerial; }

void wideHold(int put) {
    if (!put) {
        heldPoseSerial = poseSerial;
    } else {
        poseSerial = heldPoseSerial;
        poseGroupCount = 0; /* no part or borrowed pose from an abandoned picture */
    }
}

PoseGroup* widePoseGroup(int group) {
    return group >= 1 && group <= poseGroupCount ? &poseGroups[group - 1] : NULL;
}

void widePacketsDone(void) {
    if (poseGroupCount) {
        ++poseSerial;
        ++poseCacheSerial;
    }
    poseGroupCount = 0;
    hostImageCount = 0;
    hostPixelUsed = 0;
    for (int i = 0; i < wd.count; i++) {
        wd.key[wd.used[i]] = NULL;
    }
    wd.count = 0;
    /* pcWideAlloc's arenas turn over with each DrawOTag. */
    wd.arena = (wd.arena + 1) % ARENAS;
    wd.arenaUsed[wd.arena] = 0;
}

/* A picture drawn while the game's next DrawOTag is pending (the Enhanced
 * engine's pictures between two vblanks, libetc.c pcVSyncBetween): the game's
 * registrations for its DrawOTag are put aside (pcWideStash(1)) while the
 * picture registers and draws its own, then put back (pcWideStash(0)). */
static struct {
    const void* key;
    WidePacket val;
}* wideStashed;
static int wideStashedCount, wideStashedCap, wideStashedPoses;
static PoseGroup wideStashedGroups[POSE_GROUPS];
static unsigned wideStashedHostImageCount;
static WideHostImage wideStashedHostImages[255];
static uint32_t wideStashedHostImageOff[255];
static uint8_t* wideStashedHostPixels;
static uint32_t wideStashedHostPixelUsed, wideStashedHostPixelCap;

void pcWideStash(int on) {
    if (on) {
        if (wd.count > wideStashedCap) {
            void* grown = realloc(wideStashed, (size_t)wd.count * sizeof(*wideStashed));
            if (!grown) {
                wideStashedCount = -1; /* nothing put aside: the picture shares the game's table */
                return;
            }
            wideStashed = grown;
            wideStashedCap = wd.count;
        }
        wideStashedCount = wd.count;
        for (int i = 0; i < wd.count; i++) {
            int h = wd.used[i];
            wideStashed[i].key = wd.key[h];
            wideStashed[i].val = wd.val[h];
            wd.key[h] = NULL;
        }
        wd.count = 0;
        wideStashedPoses = poseGroupCount;
        memcpy(wideStashedGroups, poseGroups, (size_t)poseGroupCount * sizeof(PoseGroup));
        poseGroupCount = 0;
        wideStashedHostImageCount = hostImageCount;
        wideStashedHostPixelUsed = hostPixelUsed;
        if (hostImageCount) {
            memcpy(wideStashedHostImages, hostImages, (size_t)hostImageCount * sizeof(WideHostImage));
            memcpy(wideStashedHostImageOff, hostImageOff, (size_t)hostImageCount * sizeof(uint32_t));
            if (hostPixelUsed > wideStashedHostPixelCap) {
                uint8_t* grown = realloc(wideStashedHostPixels, hostPixelUsed);
                if (grown) {
                    wideStashedHostPixels = grown;
                    wideStashedHostPixelCap = hostPixelUsed;
                } else {
                    wideStashedHostImageCount = 0;
                    wideStashedHostPixelUsed = 0;
                }
            }
            if (wideStashedHostPixelUsed && hostPixelBuf)
                memcpy(wideStashedHostPixels, hostPixelBuf, wideStashedHostPixelUsed);
        }
        hostImageCount = 0;
        hostPixelUsed = 0;
        return;
    }
    if (wideStashedCount < 0) {
        wideStashedCount = 0;
        return;
    }
    for (int i = 0; i < wd.count; i++) {
        wd.key[wd.used[i]] = NULL; /* the picture's own, if it did not draw them */
    }
    wd.count = 0;
    for (int i = 0; i < wideStashedCount; i++) {
        WidePacket* p = packetSlot((void*)wideStashed[i].key);
        if (p) *p = wideStashed[i].val;
    }
    wideStashedCount = 0;
    memcpy(poseGroups, wideStashedGroups, (size_t)wideStashedPoses * sizeof(PoseGroup));
    poseGroupCount = wideStashedPoses;
    hostImageCount = 0;
    hostPixelUsed = 0;
    if (wideStashedHostImageCount) {
        if (wideStashedHostPixelUsed > hostPixelCap) {
            uint8_t* grown = realloc(hostPixelBuf, wideStashedHostPixelUsed);
            if (grown) {
                hostPixelBuf = grown;
                hostPixelCap = wideStashedHostPixelUsed;
            }
        }
        if (wideStashedHostPixelUsed <= hostPixelCap && hostPixelBuf && wideStashedHostPixels) {
            memcpy(hostImages, wideStashedHostImages, (size_t)wideStashedHostImageCount * sizeof(WideHostImage));
            memcpy(hostImageOff, wideStashedHostImageOff, (size_t)wideStashedHostImageCount * sizeof(uint32_t));
            memcpy(hostPixelBuf, wideStashedHostPixels, wideStashedHostPixelUsed);
            hostImageCount = wideStashedHostImageCount;
            hostPixelUsed = wideStashedHostPixelUsed;
        }
    }
    wideStashedHostImageCount = 0;
    wideStashedHostPixelUsed = 0;
}

/* A frame buffer's wide picture kept aside and put back (the Enhanced
 * engine's screen ripple, fx_801FC000.c ripple60Between/Restore): a picture
 * between drawn into the buffer on display reaches its wide rows too (the
 * margins, the shifted 2D), which the 4:3 StoreImage/LoadImage pair does not
 * cover; the rows with their margins and extra lines are read before the
 * picture and written back after it, with the frame's flags (shifted places,
 * masks, clean). One kept picture at a time. The rows stay on the device
 * when it has room for them (vk.c gvkKeepWide: copies both ways, no
 * readback, and the hi-res copy's rows come back as they were, not
 * replicated from 1x); else they are read back and uploaded. */
static struct {
    int on;
    int device; /* kept by gvkKeepWide */
    int idx;
    WideFb fb;
    uint16_t* pixels;
    size_t cap;
} wideKept;

int pcWideFrameKeep(const void* rect) {
    const int16_t* r = rect;
    VRect native = {r[0], r[1], r[0] + r[2] - 1, r[1] + r[3] - 1};
    WideFb* f = NULL;
    wideKept.on = 0;
    if (!wideActive()) return 0;
    for (int i = 0; i < MAX_FBS; i++)
        if (wd.fb[i].used && !memcmp(&wd.fb[i].r, &native, sizeof(native))) { f = &wd.fb[i]; break; }
    if (!f || !f->active) return 0;
    int w = fbWidth(f) + 2 * f->m, h = f->r.y1 - f->r.y0 + 1 + f->top + f->bottom;
    gp0Flush();
    wideKept.device = gvkKeepWide(0, f->r.y0 + f->dy - f->top, w, h);
    if (!wideKept.device) {
        size_t need = (size_t)w * h;
        if (need > wideKept.cap) {
            uint16_t* grown = realloc(wideKept.pixels, need * sizeof(uint16_t));
            if (!grown) return 0;
            wideKept.pixels = grown;
            wideKept.cap = need;
        }
        gvkReadWide(wideKept.pixels, 0, f->r.y0 + f->dy - f->top, w, h);
    }
    wideKept.fb = *f;
    wideKept.idx = (int)(f - wd.fb);
    wideKept.on = 1;
    return 1;
}

void pcWideFramePutBack(void) {
    if (!wideKept.on) return;
    wideKept.on = 0;
    WideFb* f = &wd.fb[wideKept.idx];
    const WideFb* k = &wideKept.fb;
    /* the same frame buffer, laid out as when it was kept */
    if (!wideActive() || !f->used || !f->active || memcmp(&f->r, &k->r, sizeof(k->r)) || f->m != k->m ||
        f->dy != k->dy || f->top != k->top || f->bottom != k->bottom) {
        return;
    }
    int w = fbWidth(f) + 2 * f->m, h = f->r.y1 - f->r.y0 + 1 + f->top + f->bottom, y = f->r.y0 + f->dy - f->top;
    gp0Flush();
    if (wideKept.device) {
        gvkKeepWidePutBack();
    } else {
        gvkUploadWide((VRect){0, y, w - 1, y + h - 1}, wideKept.pixels, w);
    }
    *f = *k;
}

/* ---- pcWideAlloc ------------------------------------------------------------------------ */

static void* packetAlloc(int bytes) {
    if (bytes <= 0) {
        return NULL;
    }
    size_t n = ((size_t)bytes + 15) & ~(size_t)15;
    if (wd.arenaUsed[wd.arena] + n > ARENA_BYTES) {
        gpuWarnOnce("widealloc", "wide: pcWideAlloc arena full (%d bytes)", ARENA_BYTES);
        return NULL;
    }
    void* p = wd.arenaMem[wd.arena] + wd.arenaUsed[wd.arena];
    wd.arenaUsed[wd.arena] += n;
    /* Ignored UV halfwords and host alignment bytes are saved too. Do not
     * retain an older packet in those bytes after arena reuse or a load. */
    memset(p, 0, n);
    return p;
}

void* pcWideAlloc(int bytes) {
    return wideActive() ? packetAlloc(bytes) : NULL;
}

void* pcGeometryAlloc(const void* packet, int bytes) {
    if (!pcGeometryActive() || !hiresSlivers() || !packet) return NULL;
    void* p = packetAlloc(bytes);
    if (!p) return NULL;
    WidePacket* tag = packetSlot(p);
    if (!tag) return NULL;
    memcpy(p, packet, (size_t)bytes);
    const WidePacket* source = widePacket(packet);
    if (source) *tag = *source;
    tag->geometry = PC_GEOMETRY_ONLY;
    return p;
}

void pcGeometryBlend(void* packet, int abr) {
    WidePacket* tag = packetSlot(packet);
    if (tag && tag->geometry == PC_GEOMETRY_ONLY) tag->geometryAbr = (abr & 3) + 1;
}

/* ---- save states (system/savestate.h) ------------------------------------------------- */

/* The game's choices (kind, block, margins kept, backdrop), the frame
 * buffers' and capture slots' bookkeeping, pcWidePrim's table as the game
 * filled it for its next DrawOTag (live at a vblank: PC_GEOMETRY_ONLY tags
 * matter at 4:3 too), the pcWideAlloc packets linked into its ordering
 * tables, and the variables game code reads. While wide pictures or
 * captures exist, the target's rows above the view rows too (read back at a
 * save, uploaded at a load: game code reads captures back). The
 * environment's switches (guard, log, modes ready) are this process's. */
#define STATE_WIDE_ROWS WIDE_VIEW_Y
#define STATE_WIDE_STRIP 512 /* rows per transfer: 2 MB, the device's staging size */

int wideStateNeedsFallback(void) {
    if (wideActive() || wideSlotsLive) return 1;
    for (int a = 0; a < ARENAS; a++) {
        if (wd.arenaUsed[a]) return 1; /* geometry-only packets can use the arenas at 4:3 */
    }
    return 0;
}

/* Whether a frame buffer, used or not, is one this file makes: inside VRAM,
 * and its picture with the margins and the extra rows (begin) on the wide
 * target's first VRAM_H rows. What is owed to it (dirty) and where it is
 * shifted (mask) may lie below it: findFb shortens one. */
static int fbSound(const WideFb* f) {
    VRect r = f->r, d = f->dirty;
    if (r.x0 < 0 || r.x0 > r.x1 || r.x1 >= VRAM_W || r.y0 < 0 || r.y0 > r.y1 || r.y1 >= VRAM_H || fbWidth(f) > 640) return 0;
    if (f->m < 0 || f->m > (WIDE_W - fbWidth(f)) / 2 || f->dy < -VRAM_H || f->dy > VRAM_H) return 0;
    if (f->top < 0 || f->top > r.y0 + f->dy || f->bottom < 0 || f->bottom > VRAM_H - 1 - r.y1 - f->dy) return 0;
    if (f->hasDirty && (d.x0 < r.x0 || d.x0 > d.x1 || d.x1 > r.x1 || d.y0 < r.y0 || d.y0 > d.y1 || d.y1 >= VRAM_H ||
                        d.y1 + f->dy >= VRAM_H)) return 0;
    if (f->nMask < 0 || f->nMask > WIDE_MASKS) return 0;
    for (int i = 0; i < f->nMask; i++) {
        VRect m = f->mask[i];
        if (m.x0 < 0 || m.x0 > m.x1 || m.x1 >= VRAM_W || m.y0 < 0 || m.y0 > m.y1 || m.y1 >= VRAM_H) return 0;
    }
    return 1;
}

/* Whether capture k with its margins and extra rows lies in its own slot.
 * Its place in VRAM is only compared and added up. */
static int slotSound(const WideSlot* c, int k) {
    VRect r = c->r;
    if (r.x0 < -0x10000 || r.x0 > r.x1 || r.x1 > 0x10000 || r.y0 < -0x10000 || r.y0 > r.y1 || r.y1 > 0x10000) return 0;
    return c->m >= 0 && c->m <= WIDE_W && r.x1 - r.x0 + 1 + 2 * c->m <= WIDE_W - WIDE_SLOT_X && c->top >= 0 &&
           c->top <= WIDE_SLOT_H && c->bottom >= 0 && c->bottom <= WIDE_SLOT_H &&
           r.y1 - r.y0 + 1 + c->top + c->bottom <= WIDE_SLOT_H && c->row == WIDE_SLOT_Y + k * WIDE_SLOT_H + c->top;
}

/* Whether the picture on show lies in the wide target, for the present pass
 * and the dumps. The 4:3 picture uses none of these. */
static int viewSound(const WideView* v) {
    if (!v->has && !v->wide) return 1;
    if (v->w < 1 || v->w > WIDE_W || v->x < 0 || v->x > WIDE_W - v->w || v->h < 1 || v->h > WIDE_H || v->y < 0 ||
        v->y > WIDE_H - v->h || v->m < 0 || v->m > v->w / 2 || v->top < 0 || v->top > v->h || v->bottom < 0 ||
        v->bottom > v->h || v->nMask < -1 || v->nMask > WIDE_MASKS) return 0;
    for (int i = 0; i < v->nMask; i++) {
        VRect m = v->mask[i];
        if (m.x0 < 0 || m.x0 > m.x1 || m.x1 >= VRAM_W || m.y0 < 0 || m.y0 > m.y1 || m.y1 >= VRAM_H) return 0;
    }
    return 1;
}

/* A reason is one of this file's own texts, and printed. Another build's lie
 * elsewhere, and a state from elsewhere may name anything: not taken. */
static void reasonHold(const char** why) {
    for (int i = 0; i < WHYS; i++) {
        if (*why == whyText[i]) return;
    }
    for (int k = 0; k < PC_WIDE_KINDS; k++) {
        if (*why == kindWhy[k]) return;
    }
    *why = NULL;
}

/* The loaded head's numbers in the ranges this file keeps them in: every one
 * that places something in the wide target, counts, or picks from a table.
 * The display's are libgpu.c's (displayArea). */
static void headHold(XgState* s) {
    XG_STATE_RANGE(s, wd.kind, 0, PC_WIDE_KINDS - 1);
    XG_STATE_RANGE(s, wd.disp.x, 0, VRAM_W - 1);
    XG_STATE_RANGE(s, wd.disp.y, 0, VRAM_H - 1);
    XG_STATE_RANGE(s, wd.disp.w, 0, 696);
    XG_STATE_RANGE(s, wd.disp.h, 0, 592);
    XG_STATE_RANGE(s, wd.disp.tvLine, -3, 291);
    XG_STATE_RANGE(s, wd.disp.clocks, 0, 10);
    /* marginFor's own: no frame buffer drawn beside it is wider than the
     * display, or than 320. */
    XG_STATE_RANGE(s, wd.m, 0, (WIDE_W - (wd.disp.w > 320 ? wd.disp.w : 320)) / 2);
    if (XG_STATE_LEFT(s)) return;
    for (int i = 0; i < MAX_FBS; i++) {
        if (!fbSound(&wd.fb[i])) {
            xgStateStrange("wide.fb");
            memset(&wd.fb[i], 0, sizeof(wd.fb[i]));
        }
        reasonHold(&wd.fb[i].why);
    }
    for (int k = 0; k < WIDE_SLOTS; k++) {
        if (wd.slot[k].used && !slotSound(&wd.slot[k], k)) {
            xgStateStrange("wide.slot");
            memset(&wd.slot[k], 0, sizeof(wd.slot[k]));
        }
    }
    if (!viewSound(&wd.view)) { /* the 4:3 picture until the next vertical blank */
        xgStateStrange("wide.view");
        memset(&wd.view, 0, sizeof(wd.view));
    }
    reasonHold(&wd.view.why);
    reasonHold(&wd.view.none);
}

/* A packet's moves in the wide picture stay sums of places, and its private
 * blend mode one of the GPU's four. */
static int packetSound(const WidePacket* p) {
    return p->dx >= -0x10000 && p->dx <= 0x10000 && p->texDx >= -0x10000 && p->texDx <= 0x10000 && p->texDy >= -0x10000 &&
           p->texDy <= 0x10000 && p->geometryAbr >= 0 && p->geometryAbr <= 4;
}

static void wideStateIoImpl(XgState* s, int fallback) {
    int guard = wd.guard, noShift = wd.noShift, logMoves = wd.logMoves, log = wd.log;
    unsigned ready = wd.ready;
    int liveCount = wd.count;
    size_t headSize = offsetof(__typeof__(wd), key);
    if (fallback) {
        /* Readers that build their load template at boot have no wide target strips. Keep the
         * display, mode and margins, and let them rebuild the wide copies from native VRAM. */
        uint8_t head[offsetof(__typeof__(wd), key)];
        memcpy(head, &wd, headSize);
        memset(head + offsetof(__typeof__(wd), fb), 0, sizeof wd.fb);
        memset(head + offsetof(__typeof__(wd), slot), 0, sizeof wd.slot);
        memset(head + offsetof(__typeof__(wd), slotAge), 0, sizeof wd.slotAge);
        memset(head + offsetof(__typeof__(wd), view), 0, sizeof wd.view);
        xgStateIo(s, STATE_WIDE_HEAD, head, headSize);
    } else {
        xgStateIo(s, STATE_WIDE_HEAD, &wd, headSize);
    }
    if (xgStateLoading(s)) {
        movieFrame = (VRect){0};
        wd.guard = guard;
        wd.noShift = noShift;
        wd.logMoves = logMoves;
        wd.log = log;
        wd.ready = ready;
        for (int i = 0; i < liveCount; i++) {
            wd.key[wd.used[i]] = NULL;
        }
        headHold(s);
    }
    int count = (int)xgStateLenMost(s, "wd.count", (size_t)liveCount, PACKETS);
    /* The live entries in one chunk (a rewind capture compares chunk by chunk:
     * their number changes from frame to frame). */
    typedef struct {
        int h;
        const void* key;
        WidePacket val;
    } Live;
    Live* live = count > 0 ? calloc((size_t)count, sizeof(Live)) : NULL;
    for (int i = 0; live != NULL && xgStateSaving(s) && i < count; i++) {
        live[i].h = wd.used[i];
        live[i].key = wd.key[wd.used[i]];
        live[i].val = wd.val[wd.used[i]];
    }
    xgStateIo(s, "wd.packets", live, live != NULL ? (size_t)count * sizeof(Live) : 0);
    if (xgStateLoading(s)) {
        /* Older states recorded a bucket hashed from the full pointer.
         * Rebuild the table with today's hash, keeping the same disk layout. */
        wd.count = 0;
        int strange = 0;
        for (int i = 0; live != NULL && i < count; i++) {
            if (!XG_STATE_LEFT(s) && !packetSound(&live[i].val)) {
                strange = 1;
                continue;
            }
            WidePacket* p = packetSlot((void*)live[i].key);
            if (p) {
                *p = live[i].val;
                p->turnBox = 0; /* precisionStateLoaded discards the corresponding corners. */
                p->skipHi = 0;
                p->nativeTexel = 0;
                p->hostImage = 0;
            }
        }
        hostImageCount = 0;
        hostPixelUsed = 0;
        if (strange) xgStateStrange("wd.packets");
    }
    free(live);
    XG_STATE_VAR(s, wd.arena);
    XG_STATE_RANGE(s, wd.arena, 0, ARENAS - 1);
    for (int a = 0; a < ARENAS; a++) {
        /* The old converter reuses the last record of a given tag. Only the current arena
         * can have packets pending DrawOTag. Give each occurrence its size and contents. */
        int source = fallback ? wd.arena : a;
        size_t used = xgStateLenMost(s, "wd.arenaUsed", wd.arenaUsed[source], ARENA_BYTES);
        xgStateIo(s, "wd.arenaMem", wd.arenaMem[source], used);
        if (xgStateLoading(s)) {
            wd.arenaUsed[a] = XG_STATE_LEFT(s) ? used : (used + 15) & ~(size_t)15; /* packetAlloc's: the next packet is aligned */
        }
    }
    XG_STATE_VAR(s, pcWideView);
    XG_STATE_VAR(s, pcWideCull);
    XG_STATE_VAR(s, pcVerticalCull);
    XG_STATE_VAR(s, pcWideOnlyScope);
    /* The game's own loops go to these (pcWideCull is only added and
     * compared). */
    XG_STATE_RANGE(s, pcWideView, 0, wd.m);
    XG_STATE_RANGE(s, pcVerticalCull, 0, 32);
    int slots = fallback ? 0 : wideSlotsLive;
    xgStateIo(s, "wideSlotsLive", &slots, sizeof slots);
    if (xgStateLoading(s)) wideSlotsLive = slots;

    size_t strip = (size_t)WIDE_W * STATE_WIDE_STRIP;
    int saving = xgStateSaving(s);
    size_t rows = xgStateLenMost(s, "wide.rows", saving && !fallback && (wideActive() || wideSlotsLive) ? STATE_WIDE_ROWS : 0,
                                 STATE_WIDE_ROWS);
#ifndef XG_STATE_UNHELD
    if (!saving && rows != 0 && rows != STATE_WIDE_ROWS) {
        if (XG_STATE_HAVE(xgStateRefuse)) xgStateRefuse(s, "wide.rows");
        rows = 0;
    }
#endif
    int columns = fallback ? 0 : gvkWideUsedWidth();
    xgStateIo(s, STATE_WIDE_COLUMNS, &columns, sizeof columns);
    XG_STATE_RANGE(s, columns, 0, WIDE_W);
    if (xgStateLoading(s)) gvkRestoreWideState(columns, rows == STATE_WIDE_ROWS ? STATE_WIDE_ROWS : 0);
    size_t loadRows = rows;
#ifndef XG_STATE_UNHELD
    if (loadRows != STATE_WIDE_ROWS) loadRows = 0;
#endif
    uint16_t* px = loadRows > 0 ? malloc(strip * sizeof(uint16_t)) : NULL;
    for (size_t y = 0; y < loadRows && y < STATE_WIDE_ROWS; y += STATE_WIDE_STRIP) {
        if (px != NULL && saving && !xgStateLate(s, 1, 0, (int)y, WIDE_W, STATE_WIDE_STRIP, px, WIDE_W)) {
            gvkReadWide(px, 0, (int)y, WIDE_W, STATE_WIDE_STRIP);
        }
        xgStateIo(s, STATE_WIDE_TARGET, px, px != NULL ? strip * sizeof(uint16_t) : 0);
        if (px != NULL && xgStateLoading(s)) {
            VRect r = {0, (int)y, WIDE_W - 1, (int)y + STATE_WIDE_STRIP - 1};
            gvkRestoreWide(r, px, WIDE_W);
        }
    }
    free(px);
}

void wideStateIo(XgState* s) { wideStateIoImpl(s, 0); }
void wideStateIoFallback(XgState* s) { wideStateIoImpl(s, 1); }
