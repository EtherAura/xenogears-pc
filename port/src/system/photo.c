/* A frame moves the game as it draws. Park once before it, then once at
 * the end of each drawing. Each return from the host is through the first
 * park's stack, with the same game in memory. Only this file's host state
 * tells the original frame from the pictures. */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>

#include "pc_photo.h"
#include "gpu/gpu.h"
#include "spu/output.h"
#include "env.h"
#include "gamestack.h"
#include "l10n.h"
#include "netplay.h"
#include "pad.h"
#include "photo.h"
#include "rumble.h"
#include "savestate_internal.h"
#include "system.h"

static enum { IDLE, WANTED, TAKING, DRAWING, SHOWING, ABANDONED } phase;
static PhotoStep (*step)(int kind);
static int frameKind;
static DISPENV display;
static HwClockDepth depth;
static uint64_t wantedAt, drawAt, nextStep;
static int polls, pictures, scripted;

/* On the host stack with the game parked. Put back after the load
 * hooks: loading the pads ends first-person look, a field counts as newly
 * loaded and the display copy is refilled with Auto measuring afresh.
 * Camera switches and the room lookup cache depend only on settings and room.
 * Pad devices stay live, scripts rewind on load and no vblank samples input.
 * Recorders ignore the draw and keep their history through photo loads.
 * No speed note, sweep line, flip mark or between-frame callback is taken.
 * The game saves pending fights and the run. Draws skip match requests
 * and records. The photo loop's own counters and deadlines run on. */
static void hold(int put) {
    static void (*const holds[])(int) = {
        freecamHold,
        padCameraHold,
        sceneHold,
        hiresHold,
        wideHold,
        gp0Hold,
    };
    for (size_t i = 0; i < SDL_arraysize(holds); i++) holds[i](put);
}

void photoSetStep(PhotoStep (*fn)(int kind)) {
    step = fn;
}

int photoActive(void) {
    return phase >= TAKING;
}

int pcPhotoDrawing(void) {
    return phase == DRAWING;
}

static void refuse(const char* note) {
    phase = IDLE;
    scripted = 0;
    presentNoticeText(note, NULL);
}

static int wanted(void) {
    if (netplayActive()) {
        refuse(N_("No photo in online play"));
    } else if (envText("XG_SLOWDOWN") || SDL_GetTicksNS() - wantedAt >= 1000000000ull) {
        refuse(N_("No photo here"));
    }
    return phase == WANTED;
}

void photoWant(void) {
    if (phase != IDLE) return;
    phase = WANTED;
    wantedAt = SDL_GetTicksNS();
    wanted();
}

/* The harness asks once, just like an input. Watch the time in the event
 * pump too: menus and movies may never reach a frame hook. */
void photoTick(void) {
    static int checked, count;
    static uint32_t at;
    if (!checked) {
        checked = 1;
        const char* s = envText("XG_PHOTO_AT");
        if (s && *s >= '0' && *s <= '9') {
            char* end;
            unsigned long long v = strtoull(s, &end, 10);
            if (v <= UINT32_MAX && *end == ':') {
                long long n = strtoll(end + 1, &end, 10);
                if (n > 0 && n <= INT_MAX && !*end) {
                    at = (uint32_t)v;
                    count = (int)n;
                }
            }
        }
    }
    if (count && hwVSyncCount() >= at) {
        if (phase == IDLE) {
            scripted = count;
            photoWant();
        }
        count = 0;
    }
    if (phase == WANTED) wanted();
}

static void abandon(void) {
    phase = ABANDONED;
    gameStackPark(); /* the saved pcPhotoPoint resumes instead */
}

int pcPhotoPoint(int kind) {
    if (phase == IDLE) return 0;
    if (phase == DRAWING) abandon(); /* missed the end of this frame */
    if (phase != WANTED || !wanted()) return 0;
    frameKind = kind;
    int result = statePhotoPark();
    if (result == STATE_PHOTO_REFUSED) refuse(N_("No photo here"));
    /* BUSY leaves the wish pending. After a park the host chose whether
     * this pass through the frame is a picture or the game going on. */
    return pcPhotoDrawing();
}

void pcPhotoDrawn(DISPENV* shows) {
    if (phase != DRAWING) return;
    display = *shows;
    phase = SHOWING;
    gameStackPark();
}

int photoPoll(void) {
    if (phase != DRAWING) return 0;
    if (++polls >= 10000 || SDL_GetTicksNS() - drawAt >= 500000000ull || quitRequested()) abandon();
    return 1;
}

static void timing(const char* what, uint64_t since) {
    if (stateLogOn()) stateLog("photo: %s %.3f ms", what, (SDL_GetTicksNS() - since) * 1e-6);
}

/* Remain on the host stack while the picture stays the same. Only a
 * redraw needs another trip through the game's stack. */
static PhotoStep show(void) {
    char shot[32];
    if (scripted) snprintf(shot, sizeof shot, "photo_%04d", pictures);
    /* Charge a later redraw and its restore to the same 60 Hz schedule. */
    if (!pictures) nextStep = SDL_GetTicksNS();
    pictures++;
    gpuPresentDrawn(&display, scripted ? shot : NULL);
    for (;;) {
        padPumpEvents();
        hwPausedFrame();
        if (quitRequested()) return PHOTO_END;
        nextStep += 16666667ull;
        uint64_t now = SDL_GetTicksNS();
        if (nextStep > now) SDL_DelayNS(nextStep - now);
        else nextStep = now;
        if (quitRequested()) return PHOTO_END;
        if (scripted) return pictures < scripted ? PHOTO_REDRAW : PHOTO_END;
        PhotoStep action = step ? step(frameKind) : PHOTO_END;
        if (action != PHOTO_SAME || quitRequested()) return action;
        gpuPresentMenu(NULL);
    }
}

void photoServe(void) {
    int draw = 1;
    if (phase == WANTED) {
        phase = TAKING;
        hwPause(1);
        depth = hwClockDepth();
        spuOutputPause(1);
        rumbleStopAll(); /* the normal vblank starts the restored motors again */
        pictures = 0;
        uint64_t start = SDL_GetTicksNS();
        if (!statePhotoTake()) {
            spuOutputPause(0);
            hwPause(0);
            refuse(N_("Not enough memory for a photo"));
            return;
        }
        hold(0);
        timing("copy", start);
    } else {
        timing("draw", drawAt);
        draw = phase == SHOWING && !quitRequested() && show() == PHOTO_REDRAW;
    }

    uint64_t start = SDL_GetTicksNS();
    statePhotoPutBack();
    hold(1);
    hwClockRestore(depth);
    timing("put back", start);
    if (draw && !quitRequested()) {
        polls = 0;
        drawAt = SDL_GetTicksNS();
        phase = DRAWING;
        return;
    }

    /* padStateIo has set heldAfterMenu on this last restore. */
    statePhotoDrop();
    if (pictures) gpuHoldDrawn();
    spuOutputPause(0);
    hwPause(0);
    if (phase == ABANDONED && !quitRequested()) presentNoticeText(N_("No photo here"), NULL);
    phase = IDLE;
    scripted = 0;
}
