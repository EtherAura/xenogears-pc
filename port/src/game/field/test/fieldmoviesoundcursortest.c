#include <stdlib.h>

#include "common.h"
#include "psyq.h"
#include "field/field.h"
#include "main/filesystem.h"
#include "main/memory.h"
#include "main/sound.h"
#include "pc_retail_heap.h"
#include "../../../test/check.h"

void loadMovieSoundSequence(void);
void updateMovieSoundEvents(void);
void unloadMovieSoundSequence(void);

/* These two layouts are private to f_8008083C.c. */
typedef struct {
    u16 m0_time;
    u16 m2_value;
} FieldSeqEvent;

typedef struct {
    u8 m0[0x14];
    u16 m14;
} FieldSequence;

FieldSeqEvent movieSoundEventTable[] = {
    { 0, 0x0111 }, { 0xFFFF, 0 },          /* Preamble */
    { 1, 0x0222 }, { 0xFFFF, 0 },          /* Sequence 0 */
    { 2, 0x0334 }, { 4, 0x0578 }, { 0xFFFF, 0 }, /* Sequence 1 */
};
s32 movieSoundEventIndex;
s32 fieldMovieCurrentFrame;
MovieParams fieldMovieParams;
FieldSequence* D_800B235C;
s16 musicStatusFlag = 0x800; /* Enable sound effects in the dispatcher. */
s32 playSoundEffectVar0;

enum { FileSize = 0x100 };
static FieldSequence sequenceBuffer = { .m14 = 0x12 };

enum CallKind {
    StopAll, SetDirectory, GetSize, HeapRequest, Allocate, Read, WaitRead,
    Load, WaitMusic, PlayEffect, Unload, Free
};

struct Call {
    enum CallKind kind;
    s32 arg0, arg1, arg2;
    const void* buffer;
};

static int checks;
static struct Call calls[10];
static size_t callCount;

static void recordCall(struct Call call) {
    if (callCount == sizeof(calls) / sizeof(calls[0])) {
        fprintf(stderr, "unexpected extra call (%d) after %zu calls\n", call.kind, callCount);
        exit(1);
    }
    calls[callCount++] = call;
}

void stopAllSounds(void) {
    recordCall((struct Call){ .kind = StopAll });
}

s32 setCurrentDirectory(s32 directory, s32 offset) {
    recordCall((struct Call){ .kind = SetDirectory, .arg0 = directory, .arg1 = offset });
    return 0;
}

s32 getFileSizeAligned(s32 file) {
    recordCall((struct Call){ .kind = GetSize, .arg0 = file });
    return FileSize;
}

s32 pcHeapRequestBytes(s32 size) {
    recordCall((struct Call){ .kind = HeapRequest, .arg0 = size });
    return size;
}

void* allocateHeap(s32 size, s32 flags) {
    recordCall((struct Call){ .kind = Allocate, .arg0 = size, .arg1 = flags });
    return &sequenceBuffer;
}

s32 readFile(s32 file, void* buffer, s32 offset, s32 flags) {
    recordCall((struct Call){ Read, file, offset, flags, buffer });
    return 0;
}

s32 waitReadCompletion(s32 mode) {
    recordCall((struct Call){ .kind = WaitRead, .arg0 = mode });
    return 0;
}

void loadSequence(void* buffer) {
    recordCall((struct Call){ .kind = Load, .buffer = buffer });
}

s32 waitForMusic(s32 mode) {
    recordCall((struct Call){ .kind = WaitMusic, .arg0 = mode });
    return 0;
}

void playSoundEffectSub(u32 channel, s32 id, u32 volume, u16 pan) {
    (void)volume;
    (void)pan;
    recordCall((struct Call){ .kind = PlayEffect, .arg0 = id, .arg1 = channel });
}

void unloadSequence(void* buffer) {
    recordCall((struct Call){ .kind = Unload, .buffer = buffer });
}

s32 freeHeap(void* buffer) {
    recordCall((struct Call){ .kind = Free, .buffer = buffer });
    return 0;
}

static int testLoad(void) {
    static const struct Call expected[] = {
        { .kind = StopAll },
        { .kind = SetDirectory, .arg0 = 0x1C },
        { .kind = GetSize, .arg0 = 0x116 },
        { .kind = HeapRequest, .arg0 = FileSize },
        { .kind = Allocate, .arg0 = FileSize, .arg1 = 1 },
        { Read, 0x116, 0, 0x80, &sequenceBuffer },
        { .kind = WaitRead },
        { .kind = Load, .buffer = &sequenceBuffer },
        { .kind = WaitMusic, .arg0 = 0x10 },
        { .kind = SetDirectory, .arg0 = 4 },
    };

    callCount = 0;
    movieSoundEventIndex = -1;
    loadMovieSoundSequence();

    CHECK(movieSoundEventIndex == 4);
    CHECK(callCount == sizeof(expected) / sizeof(expected[0]));
    for (size_t i = 0; i < callCount; i++) {
        CHECK(calls[i].kind == expected[i].kind);
        CHECK(calls[i].arg0 == expected[i].arg0);
        CHECK(calls[i].arg1 == expected[i].arg1);
        CHECK(calls[i].arg2 == expected[i].arg2);
        CHECK(calls[i].buffer == expected[i].buffer);
    }
    return 0;
}

static int testUpdate(void) {
    /* The dispatcher encodes channels 6 and 10 as 0x200E and 0x2002. */
    static const struct {
        s32 frame, cursor, id, sequencerChannel;
    } steps[] = {
        { 101, 4, 0, 0 },
        { 102, 5, 0x120034, 0x200E },
        { 105, 6, 0x120078, 0x2002 },
        { 105, 6, 0, 0 },
        { 65535, 6, 0, 0 },
    };

    for (size_t i = 0; i < sizeof(steps) / sizeof(steps[0]); i++) {
        callCount = 0;
        fieldMovieCurrentFrame = steps[i].frame;
        updateMovieSoundEvents();

        CHECK(movieSoundEventIndex == steps[i].cursor);
        CHECK(callCount == (steps[i].id != 0));
        if (steps[i].id != 0) {
            CHECK(calls[0].kind == PlayEffect);
            CHECK(calls[0].arg0 == steps[i].id);
            CHECK(calls[0].arg1 == steps[i].sequencerChannel);
        }
    }
    return 0;
}

static int testUnload(void) {
    callCount = 0;
    unloadMovieSoundSequence();

    CHECK(callCount == 3);
    CHECK(calls[0].kind == StopAll);
    CHECK(calls[1].kind == Unload);
    CHECK(calls[1].buffer == &sequenceBuffer);
    CHECK(calls[2].kind == Free);
    CHECK(calls[2].buffer == &sequenceBuffer);
    return 0;
}

static int testNoSequence(void) {
    fieldMovieParams.m18_soundSequenceId = 0xFF;
    movieSoundEventIndex = 4;
    fieldMovieCurrentFrame = 105;
    callCount = 0;

    loadMovieSoundSequence();
    CHECK(callCount == 0);
    CHECK(movieSoundEventIndex == 4);

    updateMovieSoundEvents();
    CHECK(callCount == 0);
    CHECK(movieSoundEventIndex == 4);

    unloadMovieSoundSequence();
    CHECK(callCount == 0);
    CHECK(movieSoundEventIndex == 4);
    return 0;
}

int main(void) {
    fieldMovieParams.m18_soundSequenceId = 1;
    fieldMovieParams.mC_startFrame = 100;

    if (testLoad() || testUpdate() || testUnload() || testNoSequence()) {
        return 1;
    }
    printf("fieldmoviesoundcursortest: movie sound cursor passed (%d checks)\n", checks);
    return 0;
}
