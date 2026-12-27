/* Record battle and sound effects at the mixer, without a controller. */
#include "battle/battle.h"
#include "field/field.h"
#include "main/sound.h"
#include "pc_pad.h"
#include "pc_photo.h"
#include "pc_wide.h"
#include "system/photo.h"
#include "system/rumble.h"
#include "system/savestate.h"
#include <stdlib.h>
#include <string.h>

static int checks, failures;
#include "test/check.h"

static sBattleVar2 var2;
sBattleVar2* battleVar2 = &var2;
BattleBss_800C3EB0 battleBssBlock;
BattleBss_800CCCE8 battleEntities;
BattleShake* battleCameraShakeTask;
FieldBss_800AF880 fieldSceneState;
SoundInstance* pSoundEffectsInstances;
SoundVoice* spuVoiceOwners[24];
s32 spuUpdateCounter;

static int active, drawing;
static int mode = RUMBLE_ENHANCED;
static int hits, knockouts, deathblows, stops;
static int sounds;
static const char* lastSound = "";
static float lastLarge;
int photoActive(void) { return active; }
int pcPhotoDrawing(void) { return drawing; }
int pcWideGetMode(void) { return PC_WIDE_BATTLE; }
int rumbleMode(void) { return mode; }
int rumbleOffered(int port) { return 0; }
void rumbleLog(const char* fmt, ...) {}
void rumbleStopAll(void) { stops++; }

void rumbleAdd(float large, float small, int attack, int hold, int decay, const char* what) {
    if (!strcmp(what, "hit taken")) hits++;
    else if (!strcmp(what, "knocked out")) knockouts++;
    else if (!strcmp(what, "deathblow")) deathblows++;
    else {
        sounds++;
        lastSound = what;
        lastLarge = large;
    }
}

/* Two tracks per effect, starting at voice 8. A key-on for both layers
 * must give just one pulse. The times here are driver ticks, not vblanks. */
static void soundEffects(void) {
    const unsigned pair = 3u << 22;
    pSoundEffectsInstances = calloc(1, sizeof(SoundInstance) + 15 * sizeof(SoundTrack));
    if (!pSoundEffectsInstances) abort();
    pSoundEffectsInstances->m14_trackCount = 16;
    SoundTrack* t = &pSoundEffectsInstances->m94_tracks[14];
    for (int i = 0; i < 2; i++) {
        SoundTrack* layer = &t[i];
        layer->m27_voice = i + 22;
        layer->m0_flags = 1;
        layer->m8.m8_id = 0x24;
        layer->m76_volume = 0x7F00;
        layer->mC_time = 100;
        spuVoiceOwners[i + 22] = &layer->m30_voice;
    }
    t[0].m64_key = 8;
    t[1].m64_key = 12;
    spuUpdateCounter = 104;
    mode = RUMBLE_OFF;
    rumbleGameKeyOn(pair);
    mode = RUMBLE_GAME;
    rumbleGameKeyOn(pair);
    mode = RUMBLE_ENHANCED;
    drawing = 1;
    rumbleGameKeyOn(pair);
    drawing = 0;
    rumbleGameKeyOn(1u << 10);
    SoundVoice music = {0};
    spuVoiceOwners[22] = &music;
    rumbleGameKeyOn(pair);
    spuVoiceOwners[22] = &t->m30_voice;
    EXPECT(sounds == 0);

    rumbleGameKeyOn(pair);
    EXPECT(sounds == 1 && !strcmp(lastSound, "heartbeat"));
    float lead = lastLarge;
    spuUpdateCounter = 149;
    rumbleGameKeyOn(pair); /* same-key echo */
    EXPECT(sounds == 1);
    spuUpdateCounter = 172;
    t[0].m64_key = 11;
    t[1].m64_key = 16;
    rumbleGameKeyOn(pair);
    EXPECT(sounds == 2 && !strcmp(lastSound, "heartbeat reply") && lastLarge > 0 && lastLarge < lead);

    /* Looping heartbeat, including a fade in from silence. No new sound
     * request, and no further pulse during the rest between pairs. */
    t[0].m8.m8_id = t[1].m8.m8_id = 0x25;
    t[0].m64_key = 7;
    t[1].m64_key = 5;
    t->m76_volume = 0;
    rumbleGameKeyOn(pair);
    EXPECT(sounds == 2);
    t->m76_volume = 0x3F80;
    for (int i = 0; i < 2; i++) {
        t[0].m64_key = 7;
        rumbleGameKeyOn(pair);
        EXPECT(lastLarge == lead / 2);
        t[0].m64_key = 8;
        rumbleGameKeyOn(1u << 22); /* Only the first layer restarts in field 381. */
        EXPECT(!strcmp(lastSound, "heartbeat reply"));
        float large, small;
        for (int j = 0; j < 30; j++) rumbleGamePoll(&large, &small);
        EXPECT(sounds == 4 + i * 2);
    }
    t->m0_flags = 0;
    rumbleGameKeyOn(pair);
    t->m0_flags = 1;
    spuUpdateCounter = 103;
    const int quiet[] = {1, 2, 3, 4, 0x37, 0x10024, 0x10025, 0x1008C, 0x08000000, 0x0800000B};
    for (size_t i = 0; i < sizeof quiet / sizeof quiet[0]; i++) {
        t[0].m8.m8_id = t[1].m8.m8_id = quiet[i];
        rumbleGameKeyOn(pair);
    }
    EXPECT(sounds == 6);
    const int cues[] = {8, 0x8C, 0x8D, 0x8E, 0x114, 0x115, 0x116, 0x08000001, 0x0800000A};
    for (size_t i = 0; i < sizeof cues / sizeof cues[0]; i++) {
        t[0].m8.m8_id = t[1].m8.m8_id = cues[i];
        int before = sounds;
        spuUpdateCounter = 103;
        rumbleGameKeyOn(cues[i] == 0x115 ? 1u << 23 : pair);
        EXPECT(sounds == before + 1 && lastLarge > 0);
        spuUpdateCounter += 20;
        rumbleGameKeyOn(pair);
        EXPECT(sounds == before + 1);
    }
    free(pSoundEffectsInstances);
    pSoundEffectsInstances = NULL;
    spuVoiceOwners[22] = spuVoiceOwners[23] = NULL;
}

int main(void) {
    float large, small;
    sBattleEntity* member = &battleEntities.m0_entities[0];
    member->m0_base.m4E_MaxHP = 100;
    member->m0_base.m4C_HP = 20;
    pcRumbleBattleDamage(0, 0, 20);
    EXPECT(hits == 1 && knockouts == 0);

    /* Only the game's own hit at zero HP may claim the knockout. */
    member->m0_base.m4C_HP = 0;
    active = drawing = 1;
    pcRumbleBattleDamage(0, 0, 20);
    EXPECT(hits == 1 && knockouts == 0 && deathblows == 0);
    drawing = active = 0;
    pcRumbleBattleDamage(0, 0, 20);
    EXPECT(hits == 2 && knockouts == 1);
    var2.m2E4_deathblowCompleted = 1;
    rumbleGamePoll(&large, &small);
    EXPECT(deathblows == 1);

    active = 1;
    for (int i = 0; i < 10; i++) rumbleGameStateLoaded();
    active = 0;
    EXPECT(stops == 0);
    pcRumbleBattleDamage(0, 0, 20);
    rumbleGamePoll(&large, &small);
    EXPECT(hits == 3 && knockouts == 1);
    EXPECT(deathblows == 1);

    rumbleGameStateLoaded(); /* a player's load */
    EXPECT(stops == 1);
    pcRumbleBattleDamage(0, 0, 20);
    rumbleGamePoll(&large, &small);
    EXPECT(hits == 4 && knockouts == 2);
    EXPECT(deathblows == 2);
    EXPECT(sounds == 0);
    soundEffects();
    printf("Game rumble: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
