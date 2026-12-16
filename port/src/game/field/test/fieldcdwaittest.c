#include <stdlib.h>

#include "common.h"
#include "psyq.h"
#include "main/filesystem.h"
#include "../../../test/check.h"

void waitCdIdleRenderingField(void);

enum Call { Reset, Update, Poll, Sync };

struct Frame {
    s32 busy;
    s32 parity;
};

s32 g_frameOddOrEven;

static int checks;
static enum Call calls[10];
static size_t callCount;
static const struct Frame* frames;
static size_t frameCount;
static size_t frameIndex;
static s32 syncMode;

static void recordCall(enum Call call) {
    if (callCount == sizeof(calls) / sizeof(calls[0])) {
        fprintf(stderr, "unexpected extra call (%d) after %zu calls\n", call, callCount);
        exit(1);
    }
    calls[callCount++] = call;
}

void fieldPerFrameReset(void) {
    recordCall(Reset);
}

void updateAndRenderField(void) {
    recordCall(Update);
    g_frameOddOrEven = frameIndex < frameCount ? frames[frameIndex].parity : 0;
}

s32 isCDBusy(void) {
    recordCall(Poll);
    return frameIndex < frameCount ? frames[frameIndex++].busy : 0;
}

s32 CdDataSync(s32 mode) {
    recordCall(Sync);
    syncMode = mode;
    return 0;
}

static int testWait(const struct Frame* script, size_t scriptLength) {
    frames = script;
    frameCount = scriptLength;
    frameIndex = 0;
    callCount = 0;
    syncMode = -1;
    g_frameOddOrEven = 0;

    waitCdIdleRenderingField();

    CHECK(callCount == 3 * scriptLength + 1);
    for (size_t i = 0; i < scriptLength; i++) {
        CHECK(calls[3 * i] == Reset);
        CHECK(calls[3 * i + 1] == Update);
        CHECK(calls[3 * i + 2] == Poll);
    }
    CHECK(calls[3 * scriptLength] == Sync);
    CHECK(syncMode == 0);
    return 0;
}

int main(void) {
    static const struct Frame busyThenOdd[] = { { 1, 0 }, { 0, 1 }, { 0, 0 } };
    static const struct Frame idleAndEven[] = { { 0, 0 } };

    if (testWait(busyThenOdd, sizeof(busyThenOdd) / sizeof(busyThenOdd[0])) ||
        testWait(idleAndEven, sizeof(idleAndEven) / sizeof(idleAndEven[0]))) {
        return 1;
    }
    printf("gameplay_fieldcdwaittest: field CD wait passed (%d checks)\n", checks);
    return 0;
}
