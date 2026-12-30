/* Deterministic overload/recovery scenarios plus the real asynchronous Vulkan
 * query lifecycle. GPU performance itself is measured separately in replays. */
#include "common.h"
#include "psyq.h"
#include "pc_wide.h"
#include "gpu/budget.h"
#include "gpu/shaderchain.h"
#include "gpu/vk_internal.h"
#include "system/photo.h"
#include "system/settings.h"
#include "test/env.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void SetTile(void* p);
static int checks;
#include "test/check.h"

static void samples(AutoResolution* a, int n, double ms, int frames) {
    for (int i = 0; i < frames; ++i) autoResolutionSample(a, n, 12, ms, 1, 1);
}
/* `lost` of every 30 pictures are left out, `ms` over all the vblanks. */
static void losing(AutoResolution* a, int n, double ms, int lost, int frames) {
    for (int i = 0; i < frames; ++i) autoResolutionSample(a, n, 12, ms, 1, i % 30 >= lost);
}
static int policy(void) {
    AutoResolution a;
    autoResolutionReset(&a, 4);
    samples(&a, 4, 18, 60); CHECK(a.limit == 4); /* warm-up */
    samples(&a, 4, 18, 59); CHECK(a.limit == 4);
    samples(&a, 4, 18, 1); CHECK(a.limit == 3);
    samples(&a, 3, 18, 60); CHECK(a.limit == 3); /* new-scale warm-up */
    samples(&a, 3, 18, 30); CHECK(a.limit == 3);
    samples(&a, 3, 12, 30); CHECK(a.limit == 3); /* interrupted overload */
    samples(&a, 3, 6, 900); CHECK(a.limit == 3); /* too little next-step headroom */
    autoResolutionRestart(&a); CHECK(a.limit == 3 && a.constrained);
    samples(&a, 3, 1, 60); CHECK(a.limit == 3); /* resume discards old history */
    samples(&a, 3, 1, 299); CHECK(a.limit == 3);
    samples(&a, 3, 1, 1); CHECK(a.limit == 4);
    samples(&a, 4, 18, 60); CHECK(a.limit == 4);
    samples(&a, 4, 1, 29); samples(&a, 4, 1000, 1); CHECK(a.limit == 4);
    samples(&a, 4, 1, 30); CHECK(a.limit == 4); /* one spike never drops */

    AutoResolution before = a;
    autoResolutionSample(&a, 4, 12, NAN, 1, 1);
    autoResolutionSample(&a, 4, 12, INFINITY, 1, 1);
    autoResolutionSample(&a, 4, 12, -1, 1, 1);
    autoResolutionSample(&a, 4, 12, 1, 0, 1);
    autoResolutionSample(&a, 4, 12, 1, 121, 1);
    autoResolutionSample(&a, 4, 0, 1, 1, 1);
    autoResolutionSample(&a, 0, 12, 1, 1, 1);
    CHECK(!memcmp(&a, &before, sizeof(a)));

    autoResolutionReset(&a, 4);
    for (int i = 0; i < 60; ++i) autoResolutionSample(&a, 4, 12, 36, 2, 1);
    CHECK(a.limit == 3); /* GPU total divided by video frames, not submissions */
    autoResolutionCeiling(&a, 2); CHECK(a.limit == 2);
    autoResolutionCeiling(&a, 8); CHECK(a.limit == 2); /* resize retains GPU cap */
    autoResolutionReset(&a, 2);
    autoResolutionCeiling(&a, 8); CHECK(a.limit == 8); /* unrestricted resize */
    samples(&a, 2, 1, 1000); CHECK(a.limit == 8); /* resize pending: no recovery cap */
    autoResolutionReset(&a, 4);
    samples(&a, 4, 100, 120); CHECK(a.limit == 3);
    samples(&a, 3, 100, 120); CHECK(a.limit == 2);
    samples(&a, 2, 100, 120); CHECK(a.limit == 1);
    samples(&a, 1, 100, 1000); CHECK(a.limit == 1);
    autoResolutionCeiling(&a, 12);
    CHECK(a.limit == 1);
    samples(&a, 1, 1, 300); CHECK(a.limit == 2); /* recovers from minimum */
    samples(&a, 2, 1, 359); CHECK(a.limit == 2);
    samples(&a, 2, 1, 1); CHECK(a.limit == 3);

    /* A floor of 2 (12 ms budget, 16 ms a frame): it holds over the budget, and the way up from it is as before. */
    autoResolutionReset(&a, 4); autoResolutionFloor(&a, 2, 16); CHECK(a.limit == 4 && !a.constrained);
    samples(&a, 4, 100, 120); samples(&a, 3, 100, 120); CHECK(a.limit == 2);
    samples(&a, 2, 16, 5010); CHECK(a.limit == 2);
    samples(&a, 2, 3, 299); CHECK(a.limit == 2);
    samples(&a, 2, 3, 1); CHECK(a.limit == 3);
    samples(&a, 3, 12.5, 120); CHECK(a.limit == 2);
    /* Below it only after five seconds without a break in which a frame was not enough, and back up with headroom. */
    samples(&a, 2, 17, 60 + 270); samples(&a, 2, 12.5, 30); CHECK(a.limit == 2);
    samples(&a, 2, 17, 299); CHECK(a.limit == 2);
    samples(&a, 2, 17, 1); CHECK(a.limit == 1);
    autoResolutionFloor(&a, 2, 16); samples(&a, 1, 15, 359); CHECK(a.limit == 1);
    samples(&a, 1, 15, 1); CHECK(a.limit == 2); /* (what 2x costs shows only there) */
    /* Without a floor the budget decides alone. A new floor takes the limit up at once. */
    autoResolutionFloor(&a, 1, 16); samples(&a, 2, 12.5, 120); CHECK(a.limit == 1);
    samples(&a, 1, 100, 100); autoResolutionFloor(&a, 2, 16); CHECK(a.limit == 2 && a.constrained && !a.over);
    /* At a battle speed of 2 a game vblank has half a frame, and the floor goes after a second over it: a fight's
     * speed is 1 again at every turn and every name, so five seconds at one speed are rare. */
    autoResolutionSpeed(&a, 2); samples(&a, 2, 7.9, 960); CHECK(a.limit == 2);
    samples(&a, 2, 8.1, 59); CHECK(a.limit == 2);
    samples(&a, 2, 8.1, 1); CHECK(a.limit == 1);
    /* The turns between do not take it up, five seconds in which it would fit a frame do. */
    for (int turn = 0; turn < 20; ++turn) { /* (at the higher speed the budget decides, however long) */
        autoResolutionSpeed(&a, 1); samples(&a, 1, 2.5, 180); CHECK(a.limit == 1);
        autoResolutionSpeed(&a, 2); samples(&a, 1, 2.5, 600); CHECK(a.limit == 1);
    }
    autoResolutionSpeed(&a, 1); samples(&a, 1, 2.5, 359); CHECK(a.limit == 1);
    samples(&a, 1, 2.5, 1); CHECK(a.limit == 2 && a.constrained);
    /* Too slow at normal speed: tried twice more, then once a minute and for a second. */
    autoResolutionReset(&a, 4); autoResolutionFloor(&a, 2, 16);
    samples(&a, 4, 80, 120); samples(&a, 3, 45, 120); CHECK(a.limit == 2);
    for (unsigned n = 1; n <= 3; ++n) {
        samples(&a, 2, 20, 360); CHECK(a.limit == 1 && a.failed == n);
        samples(&a, 1, 2.8, 360); CHECK(a.limit == (n < 3 ? 2 : 1));
    }
    samples(&a, 1, 5, 3300 + 240); CHECK(a.limit == 1); /* (a minute, five seconds of it in a row) */
    samples(&a, 1, 5, 30); CHECK(a.limit == 2);
    samples(&a, 2, 20, 119); CHECK(a.limit == 2);
    samples(&a, 2, 20, 1); CHECK(a.limit == 1 && a.failed == 4);
    /* The minute goes on after a blank screen (a room, a fight), and turns at a battle speed are not in it. */
    for (int room = 0; room < 6; ++room) {
        autoResolutionRestart(&a); samples(&a, 1, 5, 60 + 600);
        autoResolutionSpeed(&a, 4); samples(&a, 1, 1.5, 600);
        autoResolutionSpeed(&a, 1); CHECK(a.limit == 1);
    }
    samples(&a, 1, 5, 359); CHECK(a.limit == 1);
    samples(&a, 1, 5, 1); CHECK(a.limit == 2);
    /* It counts anew once it has lasted a minute ... */
    samples(&a, 2, 15, 60 + 3570); CHECK(a.limit == 2 && a.failed == 4);
    samples(&a, 2, 15, 30); CHECK(!a.failed);
    samples(&a, 2, 20, 270); samples(&a, 2, 15, 30); CHECK(a.limit == 2); /* (five seconds again, not one) */
    /* ... with another ceiling, and when it is turned off and on. */
    a.failed = 3; autoResolutionCeiling(&a, 5); CHECK(a.limit == 2 && a.failed == 3);
    a.failed = 3; autoResolutionFloor(&a, 1, 16); autoResolutionFloor(&a, 2, 16); CHECK(a.limit == 2 && !a.failed);
    /* Left at a battle speed it does not count: fast fights in a row, normal speed between them. */
    for (int fight = 0; fight < 6; ++fight) {
        autoResolutionSpeed(&a, 4); samples(&a, 2, 7, 120); CHECK(a.limit == 1);
        for (int turn = 0; turn < 10; ++turn) {
            autoResolutionSpeed(&a, 1); samples(&a, 1, 6, 180); CHECK(a.limit == 1);
            autoResolutionSpeed(&a, 4); samples(&a, 1, 1.5, 300); CHECK(a.limit == 1);
        }
        autoResolutionSpeed(&a, 1); samples(&a, 1, 6, 360); CHECK(a.limit == 2 && !a.failed);
        samples(&a, 2, 6, 1200); CHECK(a.limit == 2);
    }
    /* A brief floor holds over the budget as well, and goes when pictures keep missing, which the time per vblank does not
     * show (measured on a phone: 13.1 ms and 48 of 60 pictures). One in 30 may. */
    autoResolutionReset(&a, 2); autoResolutionBrief(&a, 1); autoResolutionFloor(&a, 2, 16);
    samples(&a, 2, 15.9, 60 + 3000); losing(&a, 2, 13.2, 1, 1950); CHECK(a.limit == 2 && !a.failed && !a.lost);
    losing(&a, 2, 13.1, 6, 30); CHECK(a.limit == 2 && a.lost == 5);
    samples(&a, 2, 13.1, 150); CHECK(!a.lost); /* a short burst is forgotten */
    losing(&a, 2, 13.1, 6, 59); CHECK(a.limit == 2);
    losing(&a, 2, 13.1, 6, 1); CHECK(a.limit == 1 && a.failed == 1);
    /* Where every picture is shown the game is slower instead. */
    autoResolutionFloor(&a, 1, 16); autoResolutionFloor(&a, 2, 16); CHECK(a.limit == 2);
    samples(&a, 2, 20, 59); CHECK(a.limit == 2);
    samples(&a, 2, 20, 1); CHECK(a.limit == 1);
    /* Not for what 1x would not help, or while nothing is shown, or when the GPU could do more. */
    autoResolutionFloor(&a, 1, 16); autoResolutionFloor(&a, 2, 16);
    samples(&a, 2, 12, 60); losing(&a, 2, 15, 27, 600); losing(&a, 2, 15, 30, 600); losing(&a, 2, 10, 15, 600);
    CHECK(a.limit == 2 && !a.lost);
    for (int i = 0; i < 600; ++i) autoResolutionSample(&a, 2, 12, 15, 1, 2); /* (a 120 Hz screen) */
    CHECK(a.limit == 2 && !a.lost);
    /* A battle at twice the speed shows a picture every other vblank, and both are its work. */
    autoResolutionSpeed(&a, 2);
    for (int i = 0; i < 1200; ++i) autoResolutionSample(&a, 2, 12, 7, 1, i & 1);
    CHECK(a.limit == 2 && !a.lost);
    for (int i = 0; i < 89; ++i) autoResolutionSample(&a, 2, 12, 7, 1, i % 30 < 10);
    CHECK(a.limit == 2);
    autoResolutionSample(&a, 2, 12, 7, 1, 0); CHECK(a.limit == 1 && !a.failed);
    autoResolutionSpeed(&a, 1); samples(&a, 1, 11, 360); CHECK(a.limit == 2);
    samples(&a, 2, 18, 210); CHECK(a.limit == 1 && a.failed == 1);
    /* It is tried again after one minute, then two, then every four (and five seconds in a row). */
    static const unsigned waits[] = {3600, 7200, 14400, 14400};
    for (unsigned i = 0; i < 4; ++i) {
        samples(&a, 1, 11, 60 + waits[i] + 240); CHECK(a.limit == 1 && a.failed == i + 1);
        samples(&a, 1, 11, 30); CHECK(a.limit == 2);
        samples(&a, 2, 18, 209); CHECK(a.limit == 2);
        samples(&a, 2, 18, 1); CHECK(a.limit == 1);
    }
    samples(&a, 1, 11, 60 + 14400 + 270); CHECK(a.limit == 2);
    samples(&a, 2, 13, 60 + 3600); CHECK(a.limit == 2 && !a.failed); /* it counts anew once it has lasted a minute */
    a.failed = 2; autoResolutionBrief(&a, 1); CHECK(a.failed == 2);
    autoResolutionBrief(&a, 0); CHECK(!a.failed && !a.brief);
    /* A small window, or a device without the room: the ceiling holds. */
    autoResolutionReset(&a, 1); autoResolutionFloor(&a, 2, 16); CHECK(a.limit == 1 && !a.constrained);
    autoResolutionSpeed(&a, 2); CHECK(a.limit == 1);
    autoResolutionCeiling(&a, 4); autoResolutionFloor(&a, 2, 16); CHECK(a.limit == 4);
    return 0;
}

/* Battle speed: a 12 ms budget per video frame is 12 / factor per game
 * vblank. 5 ms a vblank fits 1x and 2x but not 4x. */
static int speed(void) {
    AutoResolution a, b;
    autoResolutionReset(&a, 4); autoResolutionReset(&b, 4);
    CHECK(b.factor == 1);
    autoResolutionSpeed(&b, 0); autoResolutionSpeed(&b, 1); /* 1x: as before */
    samples(&a, 4, 18, 120); samples(&b, 4, 18, 120);
    samples(&a, 3, 6, 400); samples(&b, 3, 6, 400);
    CHECK(a.limit == 3 && !memcmp(&a, &b, sizeof(a)));

    static const int factors[] = {1, 2, 4}, fits[] = {4, 4, 3};
    for (int i = 0; i < 3; ++i) {
        autoResolutionReset(&a, 4); autoResolutionSpeed(&a, factors[i]);
        CHECK(a.factor == factors[i]);
        samples(&a, 4, 5, 180); CHECK(a.limit == fits[i]);
    }
    autoResolutionReset(&a, 4); autoResolutionSpeed(&a, 2);
    samples(&a, 4, 7, 120); CHECK(a.limit == 3); /* 7 > 12 / 2 */

    /* A change restarts: the old speed's late samples fall in the warm-up. */
    autoResolutionReset(&a, 4); autoResolutionSpeed(&a, 4);
    samples(&a, 4, 5, 89); CHECK(a.limit == 4);
    autoResolutionSpeed(&a, 1); CHECK(a.factor == 1 && a.count == 0 && a.over == 0);
    samples(&a, 4, 100, 59); samples(&a, 4, 5, 300); CHECK(a.limit == 4);
    autoResolutionSpeed(&a, 1); samples(&a, 4, 5, 1); CHECK(a.cooldown == 0); /* same factor: no restart */

    /* 4x lowers the limit; back at 1x (4x still chosen, the battle holding
     * 1x) the normal budget applies again and lets it recover. */
    autoResolutionReset(&a, 4); autoResolutionSpeed(&a, 4);
    samples(&a, 4, 4, 120); CHECK(a.limit == 3 && a.constrained);
    samples(&a, 3, 2, 1000); CHECK(a.limit == 3); /* 2 * (4/3)^2 > 12 / 4 * 0.7: no recovery */
    autoResolutionRestart(&a); CHECK(a.factor == 4); /* a restart keeps the speed */
    autoResolutionSpeed(&a, 1);
    samples(&a, 3, 2, 359); CHECK(a.limit == 3);
    samples(&a, 3, 2, 1); CHECK(a.limit == 4); /* 2 * (4/3)^2 < 12 * 0.7 */
    return 0;
}

/* system/battlespeed.c's, which hires.c reads (weakly) on its Auto path. */
static int factorNow = 1, factorReads;
int battleSpeedFactor(void) {
    factorReads++;
    return factorNow;
}

static void draw(void) {
    TILE t; SetTile(&t); setRGB0(&t, 248, 0, 0);
    t.x0 = t.y0 = 20; t.w = t.h = 32;
    DrawPrim(&t);
}

extern int testPhoto;

/* Exercise the policy even without a device. With one, leave the last
 * game recording open and the last photo time in flight. */
static int heldAuto(int device) {
    GpuDisplay view = {.w = 320, .h = 224, .enabled = 1, .clocks = 8, .rows = 1, .frameLines = 240};
    if (!device) {
        hiresSetGpuBudget(12);
        hiresSetUpscale(HIRES_UPSCALE_AUTO);
        autoTime.available = 1;
        hiresVBlank(&view, 960, 720);
        autoTime.scale = 1;
        autoTime.readyFrames = 60;
        autoTime.readyMs = 180;
        hiresVBlank(&view, 960, 720);
        autoTime.readyFrames = 7;
        autoTime.readyMs = 21;
        hiresVBlank(&view, 960, 720);
        CHECK(hiresPolicy().automatic.count == 7);
        autoTime.readyFrames = 2;
        autoTime.readyMs = 9;
    } else {
        gvkSubmit();
        gvkGpuTimeReset();
        recording();
        gvkSubmit();
        autoTime.frame++;
        recording();
    }
    HiresPolicy before = hiresPolicy();
    int n = gvkHiScale(), fail = vk.hiFailN, reads = factorReads;
    CHECK(before.timingActive == autoTime.available);
    sceneHold(0);
    hiresHold(0);
    GvkAutoTime time = autoTime;
    if (time.on) {
        CHECK(time.readyFrames == (device ? 1u : 2u));
        if (device) CHECK(time.have && time.sumFrame == time.frame);
    }
    testPhoto = 1;
    for (int i = 0; i <= 10; ++i) {
        if (i) {
            hiresVBlank(&view, 320, 240);
            CHECK(factorReads == reads && autoTime.readyFrames == time.readyFrames);
            if (device) {
                gvkSubmit();
                autoTime.frame++;
                recording();
                CHECK(!time.on || frame()->autoRecorded);
                gvkSubmit();
                if (i == 1 && n) gvkHiConfigure(0, vk.hiColor);
            }
            vk.hiFailN = 1;
        }
        hiresStateLoaded();
        uint64_t epoch = autoTime.epoch;
        sceneHold(1);
        hiresHold(1);
        HiresPolicy after = hiresPolicy();
        CHECK(after.timingActive == before.timingActive);
        CHECK(!memcmp(&after.automatic, &before.automatic, sizeof(before.automatic)));
        CHECK(!memcmp(&after.outside, &before.outside, sizeof(before.outside)) && after.kind == before.kind &&
              after.outsideKept == before.outsideKept && after.menuFailed == before.menuFailed &&
              after.fightCoarse == before.fightCoarse);
        CHECK(!memcmp(after.screens, before.screens, sizeof(before.screens)));
        CHECK(after.pending == before.pending && after.pendingFor == before.pendingFor);
        CHECK(after.failedAt == before.failedAt && after.bare == before.bare);
        CHECK(gvkHiScale() == n && vk.hiFailN == fail);
        CHECK(autoTime.epoch != epoch && autoTime.frame == time.frame && autoTime.on == time.on);
        CHECK(autoTime.readyFrames == time.readyFrames && autoTime.readyMs == time.readyMs);
    }
    testPhoto = 0;
    if (device) {
        gvkSubmit();
        for (int i = 0; i < FRAMES; i++) {
            recording();
            gvkSubmit();
        }
        CHECK(autoTime.sumFrame == time.sumFrame && autoTime.sum == time.sum);
        CHECK(autoTime.readyFrames == time.readyFrames && autoTime.readyMs == time.readyMs);
    }
    hiresStateLoaded(); /* a player's load */
    CHECK(!hiresPolicy().timingActive && !hiresPolicy().automatic.ceiling);
    CHECK(!autoTime.on && !autoTime.readyFrames && !autoTime.have);
    if (!device) {
        /* Back to the exact picture after a photo, with a failed scale. */
        vk.hiN = 0;
        vk.hiFailN = 4;
        gvkHiresHold(0);
        vk.hiN = 2;
        vk.hiFailN = 0;
        gvkHiresHold(1);
        CHECK(vk.hiFailN == 4);
        vk.hiN = n; /* without a device hiConfigure leaves the scale alone */
        vk.hiFailN = fail;
        autoTime = (GvkAutoTime){0};
        hiresSetGpuBudget(0);
        hiresSetUpscale(1);
        factorReads = 0;
    }
    return 0;
}

/* So many vblanks of a card that takes `high` ms from 2x on and `low` below. */
static AutoResolution cost(const GpuDisplay* view, double low, double high, int vblanks) {
    for (int n = 0; n < vblanks; ++n) {
        vk.hiN = hiresPolicy().automatic.limit > 0 ? hiresPolicy().automatic.limit : 3; /* (no device to make it) */
        autoTime.scale = vk.hiN;
        autoTime.readyFrames = 1;
        autoTime.readyMs = vk.hiN > 1 ? high : low;
        vk.framesShown++;
        hiresVBlank(view, 960, 720);
    }
    return hiresPolicy().automatic;
}

/* A field too heavy for 2x: a menu or a fight has an Auto of its own, and leaves the field's alone. */
static int ownFloor(const GpuDisplay* view) {
    CHECK(textureSetAppearance(PC_TEX_HUD, 5));
    hiresSetUpscale(HIRES_UPSCALE_AUTO);
    pcWideSetMode(PC_WIDE_FIELD);
    AutoResolution field = cost(view, 5, 20, 700);
    CHECK(field.limit == 1 && field.failed == 1);
    for (int visit = 0; visit < 3; ++visit) {
        pcWideSetMode(PC_WIDE_MENU);
        CHECK(cost(view, 0.5, 3, 1).limit == 2 && !hiresPolicy().pending); /* at once */
        CHECK(cost(view, 0.5, 9, 100 + visit * 400).limit == 2);
        pcWideSetMode(PC_WIDE_FIELD);
        AutoResolution back = cost(view, 5, 20, 1);
        CHECK(back.limit == 1 && back.failed == field.failed && back.since == field.since && !hiresPolicy().pending);
        field = cost(view, 5, 20, 119);
        CHECK(field.limit == 1);
    }
    /* So do fights, as long as the last one ended there. */
    for (int fight = 0; fight < 3; ++fight) {
        pcWideSetMode(PC_WIDE_BATTLE);
        CHECK(cost(view, 0.5, 3, 1).limit == 2 && !hiresPolicy().pending);
        CHECK(cost(view, 3, 14, 900).limit == 2);
        pcWideSetMode(PC_WIDE_FIELD);
        AutoResolution back = cost(view, 5, 20, 1);
        CHECK(back.limit == 1 && back.failed == field.failed && back.since == field.since && !hiresPolicy().pending);
        field = cost(view, 5, 20, 119);
    }
    /* One too slow at 2x has five seconds there. The next starts where the field is, and tries once a minute. */
    for (int fight = 0; fight < 6; ++fight) {
        static const int first[6] = {2, 1, 1, 2, 2, 1}, last[6] = {1, 1, 2, 2, 2, 1}, rest[6] = {100, 400, 4200, 100, 0, 0};
        double at2 = fight < 2 || fight == 4 ? 40 : 14; /* (4 ends in the middle of its try) */
        pcWideSetMode(PC_WIDE_BATTLE);
        CHECK(cost(view, 3, at2, 1).limit == first[fight] && cost(view, 3, at2, 299).limit == first[fight]);
        CHECK(cost(view, 3, at2, rest[fight]).limit == last[fight]);
        pcWideSetMode(PC_WIDE_FIELD);
        AutoResolution back = cost(view, 5, 20, 1);
        CHECK(back.limit == 1 && back.failed == field.failed && back.since == field.since);
        field = cost(view, 5, 20, 119);
    }
    /* A state loaded in a menu has no field to give back. */
    pcWideSetMode(PC_WIDE_MENU);
    CHECK(cost(view, 0.5, 3, 1).limit == 2);
    hiresStateLoaded();
    pcWideSetMode(PC_WIDE_FIELD);
    CHECK(cost(view, 5, 10, 1).limit == 3);
    /* At 2x the field's seconds over a frame do not count in the menu. */
    CHECK(cost(view, 5, 20, 120 + 60 + 240).limit == 2 && hiresPolicy().automatic.over == 8);
    pcWideSetMode(PC_WIDE_MENU);
    CHECK(cost(view, 5, 20, 60).limit == 2 && hiresPolicy().automatic.over == 2 && cost(view, 1, 3, 200).limit == 2);
    /* The pack goes off in the menu: the field stays at 1x. On again: 2x at once. */
    pcWideSetMode(PC_WIDE_FIELD);
    CHECK(cost(view, 5, 20, 400).limit == 1);
    pcWideSetMode(PC_WIDE_MENU);
    CHECK(cost(view, 0.5, 9, 10).limit == 2);
    CHECK(textureSetAppearance(PC_TEX_HUD, 0));
    cost(view, 0.5, 9, 10);
    pcWideSetMode(PC_WIDE_FIELD);
    CHECK(cost(view, 5, 20, 10).limit == 1 && hiresPolicy().automatic.floor == 1);
    pcWideSetMode(PC_WIDE_MENU);
    CHECK(cost(view, 5, 20, 10).limit == 1); /* (without a pack no Auto of its own) */
    CHECK(textureSetAppearance(PC_TEX_HUD, 5));
    CHECK(cost(view, 0.5, 3, 1).limit == 2);
    /* A menu too slow at 2x itself: three times five seconds in all, then it starts where the field is. */
    pcWideSetMode(PC_WIDE_FIELD);
    CHECK(cost(view, 5, 20, 400).limit == 1);
    for (int visit = 0; visit < 4; ++visit) {
        pcWideSetMode(PC_WIDE_MENU);
        CHECK(cost(view, 9, 40, 300).limit == (visit < 3 ? 2 : 1));
        CHECK(cost(view, 9, 40, 100).limit == 1);
        pcWideSetMode(PC_WIDE_FIELD);
        CHECK(cost(view, 5, 20, 30).limit == 1);
    }
    /* From 2x on a fight has the field's Auto, and leaves it where it ended. */
    hiresStateLoaded();
    CHECK(cost(view, 1, 9, 1).limit == 3);
    pcWideSetMode(PC_WIDE_BATTLE);
    CHECK(cost(view, 5, 40, 1).limit == 3 && cost(view, 5, 40, 500).limit == 1);
    pcWideSetMode(PC_WIDE_FIELD);
    CHECK(cost(view, 1, 9, 1).limit == 1);
    pcWideSetMode(PC_WIDE_KERNEL);
    return 0;
}

/* A device that draws 2x quickly and nothing above it, and lowers its clock for a cheap picture (gvkFastScale): Auto
 * stays at 2x, never goes higher, and leaves it only where 2x is too slow. */
static int fastFloor(const GpuDisplay* view) {
    CHECK(textureSetAppearance(PC_TEX_HUD, 0) && !texturePacksDrawn());
    pcWideSetMode(PC_WIDE_FIELD);
    /* Any other device: the budget decides, up to the window's 3x. */
    hiresSetUpscale(HIRES_UPSCALE_AUTO);
    AutoResolution field = cost(view, 11, 14, 1);
    CHECK(field.ceiling == 3 && field.limit == 3 && field.floor == 1 && !field.brief);
    CHECK(cost(view, 11, 14, 400).limit == 1);
    vk.tileMaxScale = 2;
    hiresSetUpscale(HIRES_UPSCALE_AUTO);
    field = cost(view, 11, 13.7, 1);
    CHECK(field.ceiling == 2 && field.limit == 2 && field.floor == 2 && field.brief);
    CHECK(cost(view, 11, 13.7, 5000).limit == 2);
    CHECK(cost(view, 0.5, 0.5, 5000).limit == 2);
    /* A heavy fight goes to 1x after a few seconds. The field stays at 2x, at once, and the next fight starts at 1x. */
    for (int fight = 0; fight < 3; ++fight) {
        pcWideSetMode(PC_WIDE_BATTLE);
        CHECK(cost(view, 12, 18, 1).limit == (fight ? 1 : 2));
        CHECK(cost(view, 12, 18, 210).limit == 1);
        pcWideSetMode(PC_WIDE_FIELD);
        CHECK(cost(view, 11, 13, 1).limit == 2 && !hiresPolicy().pending);
        CHECK(cost(view, 11, 13, 300).limit == 2 && !hiresPolicy().automatic.failed);
        pcWideSetMode(PC_WIDE_MENU);
        CHECK(cost(view, 9, 10, 300).limit == 2);
    }
    /* A minute of fights later 2x is tried again, and stays when it is quick enough now. */
    pcWideSetMode(PC_WIDE_BATTLE);
    CHECK(cost(view, 12, 13, 3900).limit == 2 && cost(view, 12, 13, 300).limit == 2);
    /* Packs keep their longer patience there, and the ceiling. */
    CHECK(textureSetAppearance(PC_TEX_HUD, 5));
    field = cost(view, 9, 18, 200);
    CHECK(field.ceiling == 2 && field.limit == 2 && !field.brief);
    CHECK(cost(view, 9, 18, 300).limit == 1);
    CHECK(textureSetAppearance(PC_TEX_HUD, 0));
    pcWideSetMode(PC_WIDE_FIELD);
    CHECK(cost(view, 11, 13, 1).limit == 2);
    /* A load starts over, and a resolution that the player chose is left alone. */
    hiresStateLoaded();
    CHECK(!hiresPolicy().screens[2].ceiling && !hiresPolicy().automatic.ceiling);
    vk.hiN = 3;
    hiresSetUpscale(3);
    hiresVBlank(view, 960, 720);
    CHECK(vk.hiN == 3 && hiresFits(3) == 3);
    vk.tileMaxScale = 0;
    pcWideSetMode(PC_WIDE_KERNEL);
    return 0;
}

/* At 1x nobody can tell a pack's pictures from the game's own, so Auto keeps to 2x while a kind of picture is drawn from
 * one and the graphics card keeps the game's speed there. A folder that no kind uses changes nothing. */
static int packFloor(const char* scratch) {
    GpuDisplay view = {.w = 320, .h = 224, .enabled = 1, .clocks = 8, .rows = 1, .frameLines = 240};
    char dir[1024], file[1100];
    snprintf(dir, sizeof(dir), "%s/autoresolutiontest-pack", scratch);
    snprintf(file, sizeof(file), "%s/1a2b3c-4d5e6f.png", dir);
    CHECK(SDL_CreateDirectory(dir) && SDL_SaveFile(file, "", 0)); /* (only its name is read here) */
    VkPhysicalDeviceLimits limits = vk.limits; /* (a device with room for any scale) */
    int heaps = vk.memProps.memoryHeapCount;
    vk.limits.maxImageDimension2D = vk.limits.maxFramebufferWidth = vk.limits.maxFramebufferHeight = 16384;
    vk.limits.maxViewportDimensions[0] = vk.limits.maxViewportDimensions[1] = 16384;
    vk.memProps.memoryHeapCount = 1;
    vk.memProps.memoryHeaps[0] = (VkMemoryHeap){8ull << 30, VK_MEMORY_HEAP_DEVICE_LOCAL_BIT};
    hiresSetGpuBudget(12);
    static const struct { int folder, uses, ms, limit; } cases[] = {
        {0, 0, 14, 1}, {1, 0, 14, 1}, {1, 1, 14, 2}, {0, 1, 14, 1}, {1, 1, 14, 2}, {1, 1, 40, 1}};
    for (int i = 0; i < (int)SDL_arraysize(cases); ++i) {
        texturePackBeetleSetRoot(cases[i].folder ? dir : "none");
        textureFreezeAppearances();
        CHECK(textureSetAppearance(PC_TEX_HUD, cases[i].uses ? 5 : 0));
        CHECK(texturePackBeetleEnabled() == cases[i].folder &&
              texturePacksDrawn() == (cases[i].folder && cases[i].uses));
        hiresSetUpscale(HIRES_UPSCALE_AUTO);
        autoTime.available = 1;
        for (int n = 0; n < 1200; ++n) { /* a card that takes this long at any scale */
            vk.hiN = hiresPolicy().automatic.limit > 0 ? hiresPolicy().automatic.limit : 3; /* (no device to make it) */
            autoTime.scale = vk.hiN;
            autoTime.readyFrames = 1;
            autoTime.readyMs = cases[i].ms;
            hiresVBlank(&view, 960, 720);
        }
        CHECK(hiresPolicy().automatic.ceiling == 3 && hiresPolicy().automatic.limit == cases[i].limit);
    }
    /* Auto stands at 1x and the pack is picked: at 2x at once. */
    CHECK(textureSetAppearance(PC_TEX_HUD, 0));
    hiresVBlank(&view, 960, 720);
    CHECK(hiresPolicy().automatic.limit == 1);
    CHECK(textureSetAppearance(PC_TEX_HUD, 5));
    hiresVBlank(&view, 960, 720);
    CHECK(hiresPolicy().automatic.ceiling == 3 && hiresPolicy().automatic.limit == 2);
    /* A window that asks for 1x: Auto takes 2x while the pack is in use. */
    hiresSetUpscale(HIRES_UPSCALE_AUTO);
    vk.hiN = 2;
    hiresVBlank(&view, 320, 240);
    CHECK(hiresPolicy().automatic.ceiling == 2 && hiresPolicy().automatic.limit == 2);
    CHECK(textureSetAppearance(PC_TEX_HUD, 0));
    hiresVBlank(&view, 320, 240);
    CHECK(hiresPolicy().automatic.ceiling == 1 && hiresPolicy().automatic.limit == 1);
    CHECK(!ownFloor(&view));
    CHECK(!fastFloor(&view));
    texturePackBeetleSetRoot("none");
    vk.hiN = 0;
    vk.limits = limits;
    vk.memProps.memoryHeapCount = heaps;
    autoTime = (GvkAutoTime){0};
    hiresSetGpuBudget(0);
    hiresSetUpscale(1);
    factorReads = 0;
    SDL_RemovePath(file);
    SDL_RemovePath(dir);
    return 0;
}

/* The RGB value of a pixel of the copy, or -1 where it has none (its wide half keeps only the rows in use). */
static int rgbAt(int wide, int x, int y) {
    uint32_t pixel = 0;
    int n = gvkHiScale();
    return gvkHiRead(wide, &pixel, x * n, y * n, 1, 1) ? (int)(pixel & 0xffffff) : -1;
}

static int redAt(int wide, int x, int y) {
    int rgb = rgbAt(wide, x, y);
    return rgb < 0 ? -1 : rgb & 255;
}

static void redPart(int wide, int x, int y) {
    HiVertex part[3];
    for (int i = 0; i < 3; ++i)
        part[i] = (HiVertex){.x = x + (i == 1) * 15, .y = y + (i == 2) * 15, .w = 1, .r = 240,
                             .mode = DRAW_PRECISE | DRAW_RAW, .clipMax = 1023u | (2047u << 16)};
    if (wide) gvkHiDrawWide(part, 3);
    else gvkHiDraw(part, 3);
}

/* A pack's red is only in the display copy. Use green underneath to distinguish a refill from an empty image. */
static int markPack(int capture) {
    uint16_t green[16 * 16];
    for (unsigned i = 0; i < SDL_arraysize(green); ++i) green[i] = 31u << 5;
    RECT r = {64, 64, 16, 16};
    LoadImage(&r, green);
    DrawSync(0);
    gvkUploadWide((VRect){64, 64, 79, 79}, green, 16);
    gvkUploadWide((VRect){64, capture, 79, capture + 15}, green, 16);
    redPart(0, 64, 64);
    redPart(1, 64, 64);
    redPart(1, 64, capture);
    hiresMarkDetail((VRect){64, 64, 79, 79});
    CHECK(redAt(0, 67, 67) > 200 && redAt(1, 67, 67) > 200 && redAt(1, 67, capture + 3) > 200);
    return 0;
}

/* Change what the player wants while Auto is waiting for 4x. The old pack must not show up in the
 * new frame buffers or behind the menu, even when a replacement folder needs the same number of rows. */
static int packChanges(const char* dir, int capture) {
    char other[1100], file[1200];
    snprintf(other, sizeof(other), "%s-other", dir);
    snprintf(file, sizeof(file), "%s/123abc-567def.png", other);
    CHECK(SDL_CreateDirectory(other) && SDL_SaveFile(file, "", 0));
    int failures = 0;
    enum { OFF, REPLACE, CATEGORY, HIDE, COMPARE, RELOAD };
    for (int change = OFF; change <= RELOAD; ++change) {
        texturePackBeetleSetRoot(dir);
        CHECK(textureSetAppearance(PC_TEX_HUD, 5) && texturePacksDrawn());
        gvkHiConfigure(0, HIRES_COLOR_RAW);
        CHECK(gvkHiConfigure(2, HIRES_COLOR_RAW) == 2);
        CHECK(!markPack(capture));
        deviceIdle(DEVICE_IDLE_FLUSH);
        gvkHiPrepareScale(4);
        switch (change) {
        case OFF: texturePackBeetleSetRoot("none"); break;
        case REPLACE: texturePackBeetleSetRoot(other); break;
        case CATEGORY: CHECK(textureSetAppearance(PC_TEX_HUD, 0)); break;
        case HIDE: textureReplacementsShow(0); break;
        case COMPARE:
            textureReplacementsShow(0);
            CHECK(texturePacksDrawn() && !textureReplacementsShown()); /* Auto's floor is unchanged */
            CHECK(gvkHiConfigure(2, HIRES_COLOR_RAW) == 2); /* a vblank in the settling period */
            EXPECT(redAt(1, 67, capture + 3) < 40);
            break;
        case RELOAD: hiresStateLoaded(); break;
        }
        CHECK(gvkHiConfigure(4, HIRES_COLOR_RAW) == 4);
        int narrow = redAt(0, 67, 67), wide = redAt(1, 67, 67), menu = redAt(1, 67, capture + 3);
        EXPECTF(narrow >= 0 && narrow < 40 && wide >= 0 && wide < 40 && menu < 40,
                "change %d, red in frame buffers %d and %d, capture %d", change, narrow, wide, menu);
        textureReplacementsShow(1);
        if (change == COMPARE) {
            CHECK(gvkHiConfigure(4, HIRES_COLOR_RAW) == 4);
            CHECK(!markPack(capture));
            CHECK(gvkHiConfigure(1, HIRES_COLOR_RAW) == 1);
            EXPECT(redAt(0, 67, 67) > 200 && redAt(1, 67, capture + 3) > 200);
        }
    }
    SDL_RemovePath(file);
    SDL_RemovePath(other);
    return failures;
}

/* There was no capture in the last whole window. Do not read the image between steps:
 * the read itself would mark the rows in use again. */
static int immediateSteps(int capture) {
    CHECK(gvkHiConfigure(2, HIRES_COLOR_RAW) == 2);
    CHECK(!markPack(capture));
    vk.hiWideLastH = 0;
    CHECK(gvkHiConfigure(1, HIRES_COLOR_RAW) == 1);
    CHECK(gvkHiConfigure(2, HIRES_COLOR_RAW) == 2);
    CHECK(redAt(1, 67, capture + 3) > 200);
    return 0;
}

/* 700 MiB of 1 GiB: the capture alone fits below 70%, the new set alongside the old one does not. */
static VKAPI_ATTR void VKAPI_CALL nearLimit(VkPhysicalDevice device, VkPhysicalDeviceMemoryProperties2* props) {
    (void)device;
    VkPhysicalDeviceMemoryBudgetPropertiesEXT* budget = props->pNext;
    props->memoryProperties.memoryHeapCount = 1;
    props->memoryProperties.memoryHeaps[0].flags = VK_MEMORY_HEAP_DEVICE_LOCAL_BIT;
    budget->heapUsage[0] = 700ull << 20;
    budget->heapBudget[0] = 1024ull << 20;
}

static int packBudget(const char* heap, int capture) {
    int failures = 0;
    for (int known = 0; known <= 1; ++known) {
        CHECK(testSetEnv(heap, "10") == 0);
        CHECK(gvkHiConfigure(2, HIRES_COLOR_RAW) == 2);
        CHECK(!markPack(capture));
        CHECK(testSetEnv(heap, NULL) == 0);
        int was = vk.memoryBudget;
        PFN_vkGetPhysicalDeviceMemoryProperties2 get = vkGetPhysicalDeviceMemoryProperties2;
        vk.memoryBudget = known;
        vkGetPhysicalDeviceMemoryProperties2 = nearLimit;
        CHECK(deviceHeapPercent(0) == (known ? 68 : -1));
        CHECK(gvkHiConfigure(4, HIRES_COLOR_RAW) == 4);
        vkGetPhysicalDeviceMemoryProperties2 = get;
        vk.memoryBudget = was;
        EXPECTF(vk.hiWideH == VRAM_H, "known budget %d, kept %d rows", known, vk.hiWideH);
        CHECK(redAt(0, 67, 67) > 200 && redAt(1, 67, 67) > 200);
        EXPECT(redAt(1, 67, capture + 3) < 40);
    }
    return failures;
}

/* Fail selected allocations in hiConfigure, in order (VRAM, wide if present, stash).
 * The asynchronous jobs own their allocations. Only count calls on the game thread. */
static PFN_vkAllocateMemory allocateMemory;
static unsigned allocations, failMask;
static VKAPI_ATTR VkResult VKAPI_CALL limitedMemory(VkDevice device, const VkMemoryAllocateInfo* info,
                                                     const VkAllocationCallbacks* callbacks, VkDeviceMemory* memory) {
    if (SDL_GetCurrentThreadID() == vk.thread) {
        unsigned i = allocations++;
        if (i < 32 && (failMask & (1u << i))) return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
    return allocateMemory(device, info, callbacks, memory);
}

static int resizeWithFailures(int to, int prepare, unsigned fail) {
    allocateMemory = vkAllocateMemory;
    allocations = 0;
    failMask = fail;
    vkAllocateMemory = limitedMemory;
    if (prepare) gvkHiPrepareScale(to);
    if (prepare == 2) gvkRestoreWideWidth(384);
    int got = gvkHiConfigure(to, HIRES_COLOR_RAW);
    vkAllocateMemory = allocateMemory;
    return got;
}

static int resizeRetries(int pack, int capture) {
    enum { KEEP, REFILL, OFF, NARROW_SYSTEM, WIDE_SYSTEM, KEEP_SYSTEM };
    const struct {
        int from, to, wide, prepare;
        unsigned fail, calls;
        int result;
    } cases[] = {
        /* Failure on the first attempt, then success. */
        {2, 1, 1, 0, 1, 4, pack ? REFILL : NARROW_SYSTEM}, /* VRAM */
        {1, 2, 1, 0, 1, 4, pack ? REFILL : NARROW_SYSTEM},
        {2, 1, 1, 0, 4, pack ? 6 : 3, pack ? REFILL : OFF}, /* stash */
        {2, 3, 1, 0, 1, 4, REFILL}, /* above 1x, with or without a pack */
        {2, 3, 1, 0, 4, 6, REFILL},
        {2, 3, 1, 0, 1 | 2, 5, NARROW_SYSTEM}, /* fallback after retry */
        {2, 3, 1, 0, 1 | 4, 5, WIDE_SYSTEM},
        /* Release everything when the retry also fails, including a system fallback. */
        {2, 3, 1, 0, 1 | 2 | 4, 3, OFF}, /* VRAM */
        {2, 3, 1, 0, 1 | 4 | 8, 4, OFF}, /* wide */
        {2, 3, 1, 0, 1 | 8, 4, OFF},     /* stash */
        {2, 3, 0, 0, 0, 2, KEEP},         /* no wide image */
        {2, 3, 0, 0, 2, 4, REFILL},
        {2, 3, 0, 0, 2 | 8, 4, OFF},
        {2, 3, 1, 1, 0, 0, KEEP},         /* entire set made ahead */
        {2, 3, 1, 2, 0, pack ? 3 : 2, KEEP}, /* width changed after preparation */
        /* The old pack competes for local memory. Without it the existing fallback stays intact. */
        {2, 1, 1, 0, 2, pack ? 5 : 4, pack ? REFILL : WIDE_SYSTEM},
        {2, 3, 1, 0, 2, pack ? 5 : 4, pack ? REFILL : KEEP_SYSTEM},
        {2, 3, 1, 2, pack ? 2 : 1, pack ? 5 : 3, pack ? REFILL : KEEP_SYSTEM},
        {2, 3, 0, 1, 0, 0, KEEP}, /* width fell to zero, old frames still have descriptors */
    };
    int failures = 0, width = gvkWideUsedWidth();
    for (unsigned i = 0; i < SDL_arraysize(cases); ++i) {
        int from = cases[i].from, to = cases[i].to, want = cases[i].result;
        if (cases[i].prepare && (!gvkDeviceDiscrete() || vk.safeLevel)) continue;
        gvkHiConfigure(0, HIRES_COLOR_RAW);
        gvkRestoreWideWidth(448);
        CHECK(gvkHiConfigure(from, HIRES_COLOR_RAW) == from);
        CHECK(!markPack(capture));
        VkImage oldWide = vk.hiWide;
        if (!cases[i].wide) gvkRestoreWideWidth(0);
        deviceIdle(DEVICE_IDLE_FLUSH);
        if (cases[i].prepare && !cases[i].wide) redPart(0, 64, 64);
        int got = resizeWithFailures(to, cases[i].prepare, cases[i].fail);
        if (cases[i].prepare && !cases[i].wide) {
            int retired = 0;
            for (unsigned j = 0; j < SDL_arraysize(vk.hiRetired); ++j) retired |= vk.hiRetired[j].image == oldWide;
            EXPECTF(retired, "case %u, pack %d, old wide image freed before frame completion", i, pack);
        }
        EXPECTF(allocations == cases[i].calls, "case %u, pack %d, %u allocations", i, pack, allocations);
        EXPECTF(got == (want == OFF ? 0 : to), "case %u, pack %d, scale %d", i, pack, got);
        if (!got) {
            CHECK(!vk.hiVram && !vk.hiWide && !vk.hiStash && !gvkHiVramPreserved());
            CHECK(gvkHiConfigure(to, HIRES_COLOR_RAW) == to);
            continue;
        }
        CHECK(vk.hiVram && vk.hiStash && !!vk.hiWide == cases[i].wide);
        int keep = want == KEEP || want == KEEP_SYSTEM;
        EXPECTF(gvkHiVramPreserved() == keep && vk.hiVramSystem == (want == NARROW_SYSTEM) &&
                vk.hiWideSystem == (want == WIDE_SYSTEM || want == KEEP_SYSTEM),
                "case %u, pack %d, preserved %d, system %d/%d", i, pack, gvkHiVramPreserved(), vk.hiVramSystem, vk.hiWideSystem);
        int rgb = keep ? 240 : 0xff00;
        EXPECTF(rgbAt(0, 67, 67) == rgb, "case %u, pack %d, VRAM", i, pack);
        if (cases[i].wide) {
            int wide = rgbAt(1, 67, 67), menu = rgbAt(1, 67, capture + 3);
            EXPECTF(wide == rgb && menu == (keep && pack ? 240 : 0xff00),
                    "case %u, pack %d, wide %06x, capture %06x", i, pack, wide, menu);
        }
    }
    gvkHiConfigure(0, HIRES_COLOR_RAW);
    gvkRestoreWideWidth(width);
    return failures;
}

/* An 8x state restore can use sparse backing for the wide frame buffers and
 * captures. The same source can retire normally or be dropped by a retry. */
static int restoredWide(int pack, int capture) {
    int side;
    uint64_t heap;
    gvkHiLimits(&side, &heap);
    if (!gvkDeviceDiscrete() || side < WIDE_W * 8 || heap < (1ull << 30)) return 0;
    int width = gvkWideUsedWidth();
    for (int retry = 0; retry <= pack; ++retry) {
        gvkHiConfigure(0, HIRES_COLOR_RAW);
        gvkRestoreWideWidth(448);
        CHECK(gvkHiConfigure(8, HIRES_COLOR_RAW) == 8);
        gvkRestoreWideState(448, WIDE_VIEW_Y);
        CHECK(!markPack(capture));
        int sparse = vk.hiWide && !vk.hiWideMemory;
        deviceIdle(DEVICE_IDLE_FLUSH);
        int got = resizeWithFailures(1, 0, retry ? 2 : 0);
        CHECK(got == 1 && allocations == (retry ? 5 : 3));
        int narrow = rgbAt(0, 67, 67), wide = rgbAt(1, 67, 67), menu = rgbAt(1, 67, capture + 3);
        int rgb = pack && !retry ? 240 : 0xff00;
        printf("Auto after 8x restore (%s, pack %d, retry %d): %06x %06x %06x\n",
               sparse ? "sparse" : "dense", pack, retry, narrow, wide, menu);
        CHECK(narrow == rgb && wide == rgb && menu == rgb);
        if (sparse && pack && !retry) CHECK(rgbAt(1, 160, 530) == 0); /* untouched page */
    }
    gvkHiConfigure(0, HIRES_COLOR_RAW);
    gvkRestoreWideWidth(width);
    return 0;
}

/* A change of scale takes along what the copy has drawn from a pack, from 1x and to 1x as well: VRAM holds the game's
 * own pictures. So it does with a capture in use, the picture behind an open menu. */
static int packSteps(const char* scratch) {
    char dir[1024], file[1100];
    snprintf(dir, sizeof(dir), "%sautoresolutiontest-steps", scratch);
    snprintf(file, sizeof(file), "%s/1a2b3c-4d5e6f.png", dir);
    CHECK(SDL_CreateDirectory(dir) && SDL_SaveFile(file, "", 0)); /* (only its name is read here) */
    static const int steps[] = {2, 1, 2, 3, 2};
    const int capture = 600; /* (a row of a capture, below the frame buffers') */
    const char* heap = "XG_TEST_HI_HEAP_PERCENT";
    const char* before = getenv(heap);
    char* saved = before ? SDL_strdup(before) : NULL;
    CHECK(!before || saved);
    CHECK(testSetEnv(heap, "10") == 0); /* independent of this device's actual load */
    int failures = 0;
    for (int pack = 0; pack < 2; ++pack) {
        texturePackBeetleSetRoot(pack ? dir : "none");
        textureFreezeAppearances();
        CHECK(textureSetAppearance(PC_TEX_HUD, pack ? 5 : 0) && texturePacksDrawn() == pack);
        gvkHiConfigure(0, HIRES_COLOR_RAW);
        failures += resizeRetries(pack, capture);
        failures += restoredWide(pack, capture);
        CHECK(gvkHiConfigure(1, HIRES_COLOR_RAW) == 1);
        CHECK(!markPack(capture));
        for (unsigned i = 0; i < SDL_arraysize(steps); ++i) {
            int above = steps[i] > 1 && i > 0 && steps[i - 1] > 1; /* (kept without a pack too) */
            if (above) gvkHiPrepareScale(steps[i]); /* made ahead, as Auto does */
            CHECK(gvkHiConfigure(steps[i], HIRES_COLOR_RAW) == steps[i] && gvkHiVramPreserved() == (pack || above));
            const int red[] = {redAt(0, 67, 67), redAt(1, 67, 67), redAt(1, 67, capture + 3)};
            for (unsigned k = 0; k < SDL_arraysize(red); ++k) CHECK(pack ? red[k] > 200 : red[k] < 40);
            redPart(1, 96, capture); /* the game goes on drawing the capture */
        }
    }
    CHECK(testSetEnv(heap, "95") == 0); /* no room: the frame buffers' picture alone */
    CHECK(gvkHiConfigure(1, HIRES_COLOR_RAW) == 1 && gvkHiVramPreserved());
    CHECK(redAt(0, 67, 67) > 200 && redAt(1, 67, 67) > 200 && redAt(1, 67, capture + 3) < 40);
    CHECK(testSetEnv(heap, "10") == 0);
    failures += packChanges(dir, capture);
    failures += immediateSteps(capture);
    failures += packBudget(heap, capture);
    CHECK(testSetEnv(heap, saved) == 0);
    CHECK(saved ? getenv(heap) && !strcmp(getenv(heap), saved) : !getenv(heap));
    CHECK(saved ? SDL_getenv(heap) && !strcmp(SDL_getenv(heap), saved) : !SDL_getenv(heap));
    SDL_free(saved);
    CHECK(textureSetAppearance(PC_TEX_HUD, 0));
    texturePackBeetleSetRoot("none");
    SDL_RemovePath(file);
    SDL_RemovePath(dir);
    return failures;
}

static int photoLimits(void) {
    /* Device limits can be tighter than the one running this test. */
    const uint64_t plenty = 16ull << 30;
    CHECK(hiresLimit(36, 32768, plenty, 0, 0, 1, 0, 0) == 12);
    CHECK(hiresLimit(12, 32768, plenty, 0, 0, 0, 0, 0) == 4);
    CHECK(hiresLimit(12, 32768, plenty, 0, 0, 0, 7, 0) == 7);
    CHECK(hiresLimit(12, 8191, plenty, 0, 0, 1, 0, 0) == 7);
    CHECK(hiresLimit(12, 8191, plenty, 2048, 0, 1, 0, 0) == 3);
    CHECK(hiresLimit(12, 32768, 250000000, 0, 0, 1, 0, 0) == 6);
    CHECK(hiresLimit(12, 32768, 250000000, 0, 512, 1, 0, 0) == 3);
    CHECK(hiresLimit(12, 32768, plenty, 0, 0, 1, 0, 5) == 4);
    return 0;
}

/* Refuse both shader variants, first for the capture target, then for
 * the preset's input. A later picture still works on the same device. */
static int refusedPhoto(const GpuDisplay* view) {
    unsigned saved = vk.failTest;
    for (int preset = 0; preset <= shaderChainAvailable(); ++preset) {
        if (preset) CHECK(shaderChainSetPath("builtin:movie-smooth.slangp"));
        CHECK(!(preset ? vk.chainPicturePipeline : vk.dumpPipeline));
        int w = 1, h = 1;
        vk.failTest |= VK_FAIL_PRESENT;
        CHECK(!gvkPictureTake(view, 0, 2, &w, &h) && !w && !h);
        vk.failTest = saved;
        CHECK(!vk.dumpImage && !vk.dumpMemory && !vk.dumpView && !vk.dumpBuffer.buffer);
        uint8_t* rgb = gvkPictureTake(view, 0, 1, &w, &h);
        CHECK(rgb && w && h && (!preset || vk.chainPicturePipeline));
        free(rgb);
        if (preset) shaderChainSetPath("");
    }
    return 0;
}

static int largePhotos(const GpuDisplay* view) {
    static const int heights[] = {720, 1080, 1440, 2160};
    hiresSetUpscale(1);
    hiresSetPrecision(0);
    hiresVBlank(view, 960, 720);
    CHECK(!gvkHiScale() && hiresPhoto(4) == 1 && !gvkHiScale());
    CHECK(hiresPhoto(0) == 1 && !gvkHiScale());
    hiresSetPrecision(1);
    hiresVBlank(view, 960, 720);
    CHECK(gvkHiScale() == 1 && hiresPhoto(2) == 1 && gvkHiScale() == 1);
    CHECK(hiresPhoto(0) == 1 && gvkHiScale() == 1);
    hiresSetPrecision(0);
    hiresSetGpuBudget(12);
    hiresSetUpscale(HIRES_UPSCALE_AUTO);
    int side;
    uint64_t heap;
    gvkHiLimits(&side, &heap);
    for (int i = 0; i < 4; i++) {
        int h = heights[i];
        gvkHiConfigure(0, hiresColor());
        hiresVBlank(view, 4 * h / 3, h);
        int screen = gvkHiScale();
        CHECK(screen >= 2);
        sceneHold(0);
        hiresHold(0);
        HiresPolicy before = hiresPolicy();
        int fail = vk.hiFailN;
        for (int times = 2; times <= 4; times *= 2) {
            int n = hiresPhoto(times);
            CHECK(n >= screen && n <= screen * times && n <= 12);
            CHECK(n * VRAM_W <= side && n <= hiresLimit(n, side, heap, 0, gvkHiWideWidth(), 1, 0, 0));
#ifndef __ANDROID__
            /* Without interlock too, only the device's room keeps a photo from being finer than the screen. */
            CHECK(n > screen || hiresLimit(times * screen, side, heap, 0, gvkHiWideWidth(), 1, 0, 0) == screen);
#endif
            int reads = factorReads;
            hiresVBlank(view, 320, 240);
            CHECK(hiresPhotoActive() && gvkHiScale() == n && reads == factorReads);
            hiresStateLoaded();
            hiresHold(1);
            CHECK(gvkHiScale() == n);
            if (n > screen) CHECK(hiresPhotoSmaller() == n - 1);
            vk.hiFailN = 1; /* only the photo's wide copy failed */
            hiresPhoto(0);
            hiresStateLoaded();
            hiresHold(1);
            HiresPolicy after = hiresPolicy();
            CHECK(!hiresPhotoActive() && gvkHiScale() == screen && vk.hiFailN == fail);
            CHECK(!memcmp(&after.automatic, &before.automatic, sizeof(before.automatic)));
            CHECK(after.failedAt == before.failedAt && after.timingActive == before.timingActive);
            CHECK(after.pending == before.pending && after.pendingFor == before.pendingFor && after.bare == before.bare);
        }
    }
    return 0;
}

/* Force two adjacent overloads without depending on the GPU clock.
 * The replacement must not become visible during the 30-frame settle. */
static int settledResize(const GpuDisplay* view) {
    factorNow = 1;
    hiresSetGpuBudget(12);
    hiresSetUpscale(HIRES_UPSCALE_AUTO);
    hiresSetPrecision(1);
    CHECK(gvkHiConfigure(4, hiresColor()) == 4);
    hiresVBlank(view, 1280, 960);
    CHECK(gvkHiScale() == 4);
    for (int scale = 4; scale >= 3; --scale) {
        for (int i = 1; i <= 149; ++i) {
            autoTime.scale = scale;
            autoTime.readyFrames = 1;
            autoTime.readyMs = 18.0;
            hiresVBlank(view, 1280, 960);
            CHECK(gvkHiScale() == (i == 149 ? scale - 1 : scale));
            if (i == 120) CHECK(hiresPolicy().pendingFor == 1);
        }
    }
    CHECK(hiresGpuBudget() == 12);
    /* A change of mind and shutdown both discard unpublished images. */
    gvkHiPrepareScale(3);
    gvkHiPrepareScale(0);
    CHECK(gvkHiScale() == 2);
    gvkHiPrepareScale(3);
    return 0;
}

int main(int argc, char** argv) {
    int policyOnly = argc >= 2 && !strcmp(argv[1], "--policy"); /* [scratch dir]: what needs no device */
    if (argc == 3 && !policyOnly) {
        testSetEnv("XG_SETTINGS", argv[2]);
        int mode = strstr(argv[1], "-fit") ? HIRES_UPSCALE_FIT : HIRES_UPSCALE_AUTO;
        /* Both a legacy numeric budget and Auto survive a restart. Fit keeps
         * the choice for switching back to Auto resolution. */
        int choice = mode == HIRES_UPSCALE_FIT ? HIRES_GPU_BUDGET_AUTO : 9;
        if (!strcmp(argv[1], "write") || !strcmp(argv[1], "write-fit")) {
            hiresSetGpuBudget(choice); hiresSetUpscale(mode);
            CHECK(settingsSave());
        } else {
            CHECK(hiresGpuBudgetChoice() == choice);
            CHECK(hiresGpuBudget() == (choice == HIRES_GPU_BUDGET_AUTO ? 12 : 9));
            CHECK(hiresUpscale() == mode);
        }
        return 0;
    }
    CHECK(!photoLimits());
    CHECK(!policy());
    CHECK(!speed());
    testSetEnv("XG_SETTINGS", "none");
    CHECK(hiresUpscale() == 1); CHECK(hiresGpuBudget() == 0);
    hiresSetGpuBudget(-2); hiresSetGpuBudget(51); CHECK(hiresGpuBudget() == 0);
    for (int ms = 1; ms <= 50; ms++) {
        hiresSetGpuBudget(ms);
        CHECK(hiresGpuBudgetChoice() == ms && hiresGpuBudget() == ms);
    }
    hiresSetGpuBudget(HIRES_GPU_BUDGET_AUTO);
    CHECK(hiresGpuBudgetChoice() == HIRES_GPU_BUDGET_AUTO && hiresGpuBudget() == 12);
    CHECK(!strcmp(settingsGet("upscale_gpu_ms"), "auto"));
    hiresSetGpuBudget(0);
    CHECK(hiresGpuBudgetChoice() == 0 && hiresGpuBudget() == 0);
    CHECK(!heldAuto(0));
    puts("Auto photo policy and player load passed");
    CHECK(!packFloor(argc == 3 ? argv[2] : SDL_GetBasePath()));
    puts("Auto with a pack's pictures passed");
    if (policyOnly) return 0;
    CHECK(SDL_Init(SDL_INIT_VIDEO)); CHECK(gpuInit(NULL));
    hiresSetGpuBudget(HIRES_GPU_BUDGET_AUTO);
    CHECK(hiresGpuBudgetChoice() == HIRES_GPU_BUDGET_AUTO);
    CHECK(hiresGpuBudget() == (gvkDeviceIntegrated() > 0 ? 8 : 12));
    hiresSetPrecision(0);
    DRAWENV env; SetDefDrawEnv(&env, 0, 0, 320, 224); PutDrawEnv(&env);
    DISPENV disp; SetDefDispEnv(&disp, 0, 0, 320, 224); PutDispEnv(&disp); SetDispMask(1);
    hiresSetGpuBudget(1); hiresSetUpscale(3);
    factorNow = 4;
    for (int i = 0; i < 150; ++i) { draw(); gpuVBlank(); }
    CHECK(gvkHiScale() == 3); /* fixed N ignores the budget */
    CHECK(factorReads == 0); /* ... and the game speed */
    double ms; unsigned frames, shown; int scale;
    CHECK(!gvkGpuTimeTake(&ms, &frames, &shown, &scale));
    CHECK(hiresHasCopy());
    hiresSetUpscale(1); gpuVBlank(); CHECK(gvkHiScale() == 0);
    CHECK(!hiresHasCopy()); /* art packs have nothing to draw into, and the menu says so */
    CHECK(!gvkGpuTimeTake(&ms, &frames, &shown, &scale));

    hiresSetUpscale(HIRES_UPSCALE_FIT);
    CHECK(hiresGpuBudget() == 1); /* The budget is retained for switching back to Auto. */
    CHECK(strcmp(settingsGet("upscale"), "fit") == 0);
    const GpuDisplay* view = gpuDisplay();
    CHECK(view->enabled);
    CHECK(!refusedPhoto(view));
    hiresVBlank(view, 960, 720); CHECK(gvkHiScale() == 3);
    hiresVBlank(view, 640, 480); CHECK(gvkHiScale() == 3); /* The new size settles first. */
    for (int i = 0; i < 40; ++i) hiresVBlank(view, 640, 480);
    CHECK(gvkHiScale() == 2);
    /* A window less than twice the picture's size: Fit is 1x there, with no copy (subpixel geometry is off). */
    CHECK(hiresHasCopy());
    hiresVBlank(view, 320, 240); CHECK(gvkHiScale() == 0 && !hiresHasCopy());
    hiresVBlank(view, 640, 480); CHECK(gvkHiScale() == 2 && hiresHasCopy());
    CHECK(factorReads == 0 && !gvkGpuTimeTake(&ms, &frames, &shown, &scale));
    factorNow = 1;

    hiresSetGpuBudget(50); hiresSetUpscale(0); gpuVBlank();
    int available = gvkGpuTimeEnable(1), measured = 0;
    double total = 0; unsigned elapsed = 0;
    uint32_t pixel;
    RECT r = {20, 20, 1, 1};
    for (int i = 0; i < 90; ++i) {
        /* Multiple submissions in one vblank, including a readback. */
        draw(); StoreImage(&r, &pixel);
        draw(); StoreImage(&r, &pixel);
        CHECK((pixel & 0xffff) == 31); /* measurement never changes native VRAM */
        unsigned pictures = vk.framesShown - autoTime.shownAt;
        if (gvkGpuTimeTake(&ms, &frames, &shown, &scale)) {
            CHECK(shown == pictures && autoTime.shownAt == vk.framesShown);
            CHECK(isfinite(ms) && ms > 0 && frames > 0 && frames <= 120);
            CHECK(scale == (gvkHiScale() > 0 ? gvkHiScale() : 1));
            total += ms; elapsed += frames; measured++;
        }
        gpuVBlank();
    }
    CHECK(!available || measured > 10);
    CHECK(!available || factorReads >= 90); /* Auto with a budget: every vblank */
    printf("Auto GPU timing: %d samples, %.3f ms over %u video frames\n", measured, total, elapsed);
    gvkGpuTimeReset(); CHECK(!gvkGpuTimeTake(&ms, &frames, &shown, &scale));
    hiresGpuTimePause(); CHECK(!gvkGpuTimeTake(&ms, &frames, &shown, &scale));
    SetDispMask(0); gpuVBlank(); CHECK(!gvkGpuTimeTake(&ms, &frames, &shown, &scale));
    SetDispMask(1); disp.isrgb24 = 1; PutDispEnv(&disp); gpuVBlank();
    CHECK(!gvkGpuTimeTake(&ms, &frames, &shown, &scale));
    disp.isrgb24 = 0; PutDispEnv(&disp); gpuVBlank();
    hiresStateLoaded(); CHECK(!gvkGpuTimeTake(&ms, &frames, &shown, &scale));
    int reads = factorReads;
    factorNow = 4;
    hiresSetGpuBudget(0); gpuVBlank(); CHECK(!gvkGpuTimeTake(&ms, &frames, &shown, &scale));
    gpuVBlank(); CHECK(factorReads == reads); /* no budget: no timing, no speed */
    CHECK(hiresGpuBudget() == 0 && hiresUpscale() == 0);
    hiresSetGpuBudget(50); gpuVBlank();
    CHECK(!heldAuto(1));
    CHECK(!largePhotos(view));
    if (available) CHECK(!settledResize(view));
    CHECK(!packSteps(SDL_GetBasePath()));
    gpuShutdown(); SDL_Quit();
    printf("Auto resolution: %d checks passed\n", checks);
    return 0;
}
