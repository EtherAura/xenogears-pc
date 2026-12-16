#include <stdlib.h>

#include "common.h"
#include "psyq.h"
#include "field/field.h"
#include "main/filesystem.h"
#include "main/memory.h"
#include "../../../test/check.h"

void initFieldMoviePlayer(void);
void startFieldMoviePlayback(void);
void updateFieldMoviePlayer(s32 count);
void handleFieldMovieFrame(u16 frame, s32 unused, u16 buffer);

MovieParams fieldMovieParams;
s32 onlyUpdateDirector;
s32 strSingleSliceMode;
s32 fieldMoviePlayerStatus;
s32 fieldMovieFlags;
s32 fieldMovieCurrentFrame;
s32 fieldMovieWaitingFirstFrame;
s32 fieldMovieDisplayBuffer;
s32 movieScrollingTextActive;
sFieldRenderContext fieldRenderContext[2];
sFieldRenderContext* pCurrentFieldRenderingContext;

typedef void (*FrameCallback)(u16, s32, u16);

enum CallKind { InitStr, SetDirectory, StartStr, RebootCheck, UpdateStr, UpdateSound, SyncDraw };

struct Call {
    enum CallKind kind;
    s32 directory;
    s32 offset;
};

static struct {
    s32 file, sector;
    u16 firstFrame, lastFrame, channel;
    s32 mode;
    u16 loop, x0, y0, x1, y1, height;
    FrameCallback callback;
} start;

static int checks;
static struct Call calls[8];
static size_t callCount;

static void recordCall(struct Call call) {
    if (callCount == sizeof(calls) / sizeof(calls[0])) {
        fprintf(stderr, "unexpected extra call (%d) after %zu calls\n", call.kind, callCount);
        exit(1);
    }
    calls[callCount++] = call;
}

s32 initStrPlayer(u16 width, u16 height, u16 depth, u16 sliceWidth, u16 ringSize, u16 vlcMode, u16 mode) {
    (void)width;
    (void)height;
    (void)depth;
    (void)sliceWidth;
    (void)ringSize;
    (void)vlcMode;
    (void)mode;
    recordCall((struct Call){ .kind = InitStr });
    return 0;
}

void startStrPlayback(s32 file, s32 sector, u16 firstFrame, u16 lastFrame, u16 channel, s32 mode,
                      u16 loop, u16 x0, u16 y0, u16 x1, u16 y1, u16 height, void (*callback)(u16, u16, u16)) {
    recordCall((struct Call){ .kind = StartStr });
    start.file = file;
    start.sector = sector;
    start.firstFrame = firstFrame;
    start.lastFrame = lastFrame;
    start.channel = channel;
    start.mode = mode;
    start.loop = loop;
    start.x0 = x0;
    start.y0 = y0;
    start.x1 = x1;
    start.y1 = y1;
    start.height = height;
    /* The STR declaration uses u16 for the middle argument, but the
     * field callback defines it as s32. Invoke it with its definition. */
    start.callback = (FrameCallback)callback;
}

void updateStrPlayer(void) {
    recordCall((struct Call){ .kind = UpdateStr });
}

void updateMovieSoundEvents(void) {
    recordCall((struct Call){ .kind = UpdateSound });
}

void checkSoftReboot(void) {
    recordCall((struct Call){ .kind = RebootCheck });
}

s32 setCurrentDirectory(s32 directory, s32 offset) {
    recordCall((struct Call){ SetDirectory, directory, offset });
    return 0;
}

void resetMemoryAllocStats(s32 tag, sptr value) {
    (void)tag;
    (void)value;
}

s32 DrawSync(s32 mode) {
    (void)mode;
    recordCall((struct Call){ .kind = SyncDraw });
    return 0;
}

static int testInit(s32 director, s32 expectedSliceMode) {
    callCount = 0;
    onlyUpdateDirector = director;
    strSingleSliceMode = -1;
    fieldMoviePlayerStatus = -1;

    initFieldMoviePlayer();

    CHECK(callCount == 1);
    CHECK(calls[0].kind == InitStr);
    CHECK(strSingleSliceMode == expectedSliceMode);
    CHECK(fieldMoviePlayerStatus == 0);
    return 0;
}

static int testStart(u16 sequence, s32 flags, s32 expectedMode) {
    callCount = 0;
    start.callback = NULL;
    fieldMovieCurrentFrame = 42;
    fieldMovieParams.m18_soundSequenceId = sequence;
    fieldMovieFlags = flags;

    startFieldMoviePlayback();

    CHECK(fieldMovieCurrentFrame == 0);
    CHECK(callCount == 3);
    CHECK(calls[0].kind == SetDirectory);
    CHECK(calls[0].directory == 24);
    CHECK(calls[0].offset == 1);
    CHECK(calls[1].kind == StartStr);
    CHECK(calls[2].kind == SetDirectory);
    CHECK(calls[2].directory == 4);
    CHECK(calls[2].offset == 0);
    CHECK(start.file == 9);
    CHECK(start.sector == 12);
    CHECK(start.firstFrame == 3);
    CHECK(start.lastFrame == 27);
    CHECK(start.channel == 1);
    CHECK(start.mode == expectedMode);
    CHECK(start.loop == 1);
    CHECK(start.x0 == 8);
    CHECK(start.y0 == 16);
    CHECK(start.x1 == 24);
    CHECK(start.y1 == 32);
    CHECK(start.height == 224);
    CHECK(start.callback == handleFieldMovieFrame);
    return 0;
}

static int testFrames(void) {
    static sFieldRenderContext context;
    callCount = 0;
    onlyUpdateDirector = 2;
    movieScrollingTextActive = 0;
    pCurrentFieldRenderingContext = &context;
    fieldMovieWaitingFirstFrame = 1;
    fieldMovieDisplayBuffer = 0;

    start.callback(17, 0, 0);

    CHECK(fieldMovieWaitingFirstFrame == 0);
    CHECK(fieldMovieCurrentFrame == 17);
    CHECK(fieldMovieDisplayBuffer == 1);
    CHECK(pCurrentFieldRenderingContext == &context);

    start.callback(18, 0, 1);

    CHECK(fieldMovieCurrentFrame == 18);
    CHECK(fieldMovieDisplayBuffer == 0);
    CHECK(pCurrentFieldRenderingContext == &context);
    CHECK(callCount == 0);
    return 0;
}

static int testInactiveStart(void) {
    callCount = 0;
    fieldMoviePlayerStatus = -1;
    fieldMovieCurrentFrame = 42;

    startFieldMoviePlayback();

    CHECK(fieldMovieCurrentFrame == 0);
    CHECK(callCount == 0);
    return 0;
}

static int testUpdate(void) {
    callCount = 0;
    fieldMoviePlayerStatus = 0;
    updateFieldMoviePlayer(3);

    CHECK(callCount == 7);
    CHECK(calls[0].kind == RebootCheck);
    for (size_t i = 0; i < 3; i++) {
        CHECK(calls[1 + 2 * i].kind == UpdateStr);
        CHECK(calls[2 + 2 * i].kind == UpdateSound);
    }

    callCount = 0;
    fieldMoviePlayerStatus = -1;
    updateFieldMoviePlayer(3);

    CHECK(callCount == 1);
    CHECK(calls[0].kind == RebootCheck);
    return 0;
}

int main(void) {
    fieldMovieParams = (MovieParams){
        .m0_movieId = 7,
        .m2_buffer0X = 8,
        .m4_buffer0Y = 16,
        .m6_buffer1X = 24,
        .m8_buffer1Y = 32,
        .mA_sectorOffset = 12,
        .mC_startFrame = 3,
        .mE_lastFrame = 27,
        .m1A_loop = 1,
    };

    if (testInit(2, 1) || testInit(1, 0) ||
        testStart(255, 0, 1) || testStart(5, 0, 3) || testStart(255, 0x40, 3) ||
        testFrames() || testInactiveStart() || testUpdate()) {
        return 1;
    }
    printf("gameplay_fieldmovielifecycletest: field movie lifecycle passed (%d checks)\n", checks);
    return 0;
}
