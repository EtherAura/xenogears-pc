#include "field/field.h"
#include "main/sound.h"
#include "../../../test/check.h"

void resetActorSoundSlots(void);
s32 findActorSoundSlot(s32 soundId, s32 actorId);
void playActorAttachedSound(s32 soundId, s32 scale, s32 deltaX, s32 distance, s32 actorId);
void computeDistanceVolume(s32 distance, s32* volume, s32 scale);
void updateActorSoundVolumeAndPan(s32 soundId, s32 scale, s32 deltaX, s32 distance, s32 actorId);

/* This overlay-local type mirrors the slot layout in f_8008083C.c. */
typedef struct {
    u16 m0_actorId;
    u16 m2_soundId;
    s16 m4;
} FieldSoundSlot;

enum { slotCount = 3, freeId = 0xFFFF, actorId = 7, soundId = 42, scale = 64 };
FieldSoundSlot actorSoundSlots[slotCount];
FieldBss_800B2184 op9DVar1;
FieldBss_800AF880 fieldSceneState;
static sFieldEntity actors[actorId + 2];
static s16 projectedX;
static int checks;

enum CallKind { stopCall, playCall, volumeCall, panCall };
typedef struct {
    enum CallKind kind;
    s32 channel;
    s32 sound;
    s32 volume;
    s32 pan;
} ChannelCall;

static ChannelCall calls[2];
static int callCount;

static void recordCall(ChannelCall call) {
    if (callCount < 2) {
        calls[callCount] = call;
    }
    callCount++;
}

void StopSoundEffect(s32 channel) {
    recordCall((ChannelCall){ .kind = stopCall, .channel = channel });
}

void PlaySoundEffect2(s32 sound, s32 channel, s32 volume, s32 pan) {
    recordCall((ChannelCall){ playCall, channel, sound, volume, pan });
}

void setSoundEffectChannelVolume(s32 channel, s32 volume) {
    recordCall((ChannelCall){ .kind = volumeCall, .channel = channel, .volume = volume });
}

void setSoundEffectChannelPan(s32 channel, s32 pan) {
    recordCall((ChannelCall){ .kind = panCall, .channel = channel, .pan = pan });
}

s32 readCharacter(s32 offset) {
    (void)offset;
    return 0;
}

MATRIX* CompMatrix(MATRIX* projection, MATRIX* actor, MATRIX* out) {
    (void)projection;
    *out = *actor;
    return out;
}

void SetRotMatrix(MATRIX* matrix) {
    (void)matrix;
}

void SetTransMatrix(MATRIX* matrix) {
    (void)matrix;
}

s32 RotTransPers(SVECTOR* vertex, s32* sxy, s32* p, s32* flag) {
    (void)vertex;
    *sxy = (u16)projectedX; /* Signed X in the low half, Y = 0. */
    *p = 0;
    *flag = 0;
    return 0;
}

int main(void) {
    s32 volume = -1;
    fieldSceneState.m290_actorArray = actors;
    op9DVar1.m28_soundMaxDistance = 128;

    for (int i = 0; i < slotCount; i++) {
        actorSoundSlots[i] = (FieldSoundSlot){ i, i + 10, 0 };
    }
    resetActorSoundSlots();
    CHECK(callCount == 0);
    for (int i = 0; i < slotCount; i++) {
        CHECK(actorSoundSlots[i].m0_actorId == freeId);
        CHECK(actorSoundSlots[i].m2_soundId == freeId);
    }

    computeDistanceVolume(64, &volume, scale);
    CHECK(volume == 32);

    actorSoundSlots[0] = (FieldSoundSlot){ 3, 11, 0 };
    projectedX = -5;
    playActorAttachedSound(soundId, scale, 0, 0, actorId);
    CHECK(actorSoundSlots[0].m0_actorId == 3 && actorSoundSlots[0].m2_soundId == 11);
    CHECK(actorSoundSlots[1].m0_actorId == actorId && actorSoundSlots[1].m2_soundId == soundId);
    CHECK(actorSoundSlots[2].m0_actorId == freeId && actorSoundSlots[2].m2_soundId == freeId);
    CHECK(callCount == 2);
    CHECK(calls[0].kind == stopCall && calls[0].channel == 2);
    CHECK(calls[1].kind == playCall && calls[1].channel == 2);
    CHECK(calls[1].sound == soundId && calls[1].volume == 64 && calls[1].pan == 0);
    CHECK(findActorSoundSlot(99, actorId) == 1);
    CHECK(findActorSoundSlot(-1, actorId) == -1);

    callCount = 0;
    projectedX = 400;
    updateActorSoundVolumeAndPan(soundId, scale, 0, 200, actorId);
    CHECK(callCount == 2);
    CHECK(calls[0].kind == volumeCall && calls[0].channel == 2 && calls[0].volume == 0);
    CHECK(calls[1].kind == panCall && calls[1].channel == 2 && calls[1].pan == 127);

    actorSoundSlots[2] = (FieldSoundSlot){ 4, 12, 0 };
    callCount = 0;
    playActorAttachedSound(43, scale, 0, 0, actorId + 1);
    CHECK(callCount == 0);
    CHECK(actorSoundSlots[0].m0_actorId == 3 && actorSoundSlots[0].m2_soundId == 11);
    CHECK(actorSoundSlots[1].m0_actorId == actorId && actorSoundSlots[1].m2_soundId == soundId);
    CHECK(actorSoundSlots[2].m0_actorId == 4 && actorSoundSlots[2].m2_soundId == 12);

    printf("fieldactorsoundslotstest: %d checks passed\n", checks);
    return 0;
}
