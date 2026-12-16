#include "field/field.h"
#include "main/sound.h"
#include "pc_gameplay.h"
#include "../../../test/check.h"

void OP_C4SubSub1(s32 id, s16 volume, s16 pan, s32 channel);
void playFieldSoundEffect(s32 id, u32 channel);
void stopFieldSoundEffects(void);

/* This overlay-local type mirrors the slot layout in f_8008083C.c. */
typedef struct {
    u16 m0_actorId;
    u16 m2_soundId;
    s16 m4;
} FieldSoundSlot;

enum { slotCount = 3, freeId = 0xFFFF };
FieldSoundSlot actorSoundSlots[slotCount];
FieldBss_800B2184 op9DVar1;

enum CallKind { stopCall, playCall, hookCall };
typedef struct {
    enum CallKind kind;
    s32 id;
    s32 channel;
    s32 volume;
    s32 pan;
} SoundCall;

static SoundCall calls[3];
static int callCount;
static int checks;

static void recordCall(SoundCall call) {
    if (callCount < (int)(sizeof(calls) / sizeof(calls[0]))) {
        calls[callCount] = call;
    }
    callCount++;
}

void StopSoundEffect(s32 channel) {
    recordCall((SoundCall){ .kind = stopCall, .channel = channel });
}

void PlaySoundEffect2(s32 id, s32 channel, s32 volume, s32 pan) {
    recordCall((SoundCall){ playCall, id, channel, volume, pan });
}

void pcFieldSfxPlayed(int id, int volume, int pan, int channel) {
    recordCall((SoundCall){ hookCall, id, channel, volume, pan });
}

static int checkPlayback(void) {
    CHECK(callCount == 3);
    CHECK(calls[0].kind == stopCall && calls[0].channel == 6);
    CHECK(calls[1].kind == playCall && calls[1].id == 42 && calls[1].channel == 6);
    CHECK(calls[1].volume == 127 && calls[1].pan == 64);
    CHECK(calls[2].kind == hookCall && calls[2].id == 42 && calls[2].channel == 3);
    CHECK(calls[2].volume == 127 && calls[2].pan == 64);
    return 0;
}

int main(void) {
    op9DVar1.m34_lastSoundEffectId = 17;
    playFieldSoundEffect(42, 11);
    CHECK(op9DVar1.m34_lastSoundEffectId == 42);
    if (checkPlayback()) {
        return 1;
    }

    callCount = 0;
    playFieldSoundEffect(0, 11);
    CHECK(callCount == 1);
    CHECK(calls[0].kind == stopCall && calls[0].channel == 6);
    CHECK(op9DVar1.m34_lastSoundEffectId == 42);

    /* The wrapper already masks the channel, so check the dispatcher's wrap directly. */
    callCount = 0;
    OP_C4SubSub1(42, 127, 64, 11);
    if (checkPlayback()) {
        return 1;
    }

    for (int i = 0; i < slotCount; i++) {
        actorSoundSlots[i] = (FieldSoundSlot){ i + 1, i + 10, 0 };
    }
    op9DVar1.m1B8_keptSoundChannels = 0xA5;
    callCount = 0;
    stopFieldSoundEffects();
    CHECK(callCount == 2);
    CHECK(calls[0].kind == stopCall && calls[0].channel == 2);
    CHECK(calls[1].kind == stopCall && calls[1].channel == 6);
    CHECK(op9DVar1.m1B8_keptSoundChannels == 0xA);
    for (int i = 0; i < slotCount; i++) {
        CHECK(actorSoundSlots[i].m0_actorId == freeId);
        CHECK(actorSoundSlots[i].m2_soundId == freeId);
    }

    printf("fieldsoundchannelstest: %d checks passed\n", checks);
    return 0;
}
