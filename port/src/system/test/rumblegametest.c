/* Record battle and sound effects at the mixer, without a controller. */
#include "battle/battle.h"
#include "cd/regional.h"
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
s32 fieldMapNumber;
SoundInstance* pSoundEffectsInstances;
SoundVoice* spuVoiceOwners[24];
s32 spuUpdateCounter;

static int active, drawing;
static int mode = RUMBLE_ENHANCED;
static int scene = PC_WIDE_BATTLE;
static int movie[5];
static int hits, knockouts, deathblows, stops;
static int sounds;
static const char* lastSound = "";
static float lastLarge, lastSmall;
static int lastAttack, lastDecay;
int photoActive(void) { return active; }
int pcPhotoDrawing(void) { return drawing; }
int pcWideGetMode(void) { return scene; }
int regionalMovieIdentity(int out[5]) {
    memcpy(out, movie, sizeof(movie));
    return movie[1] != 0;
}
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
        lastSmall = small;
        lastAttack = attack;
        lastDecay = decay;
    }
}

static void fieldSounds(SoundTrack* t) {
    float large, small;
    int before = sounds;
    fieldMapNumber = 167;
    const unsigned pair = 3u << 22;
    spuUpdateCounter = 104;
    t[0].m8.m8_id = t[1].m8.m8_id = 0x78;
    t[1].m76_volume = 0x4F60;
    rumbleGameKeyOn(pair);
    for (int i = 0; i < 600; i++) rumbleGamePoll(&large, &small);
    EXPECT(sounds == ++before && !strcmp(lastSound, "lift start") && lastLarge < 0.25f);
    t[1].m0_flags = 0;
    rumbleGamePoll(&large, &small);
    rumbleGamePoll(&large, &small);
    EXPECT(sounds == ++before && !strcmp(lastSound, "lift stop"));
    t[1].m0_flags = 1;

    /* Replacement at a landing, a separate brake, and an interrupted ride. */
    const int next[] = {0xFA, 0x89, 8};
    for (int i = 0; i < 3; i++) {
        t[1].m8.m8_id = 0x78;
        rumbleGameKeyOn(pair);
        rumbleGamePoll(&large, &small);
        EXPECT(sounds == ++before && !strcmp(lastSound, "lift start"));
        t[1].m8.m8_id = next[i];
        if (next[i] == 0x89) rumbleGameKeyOn(pair);
        rumbleGamePoll(&large, &small);
        if (next[i] == 0xFA) EXPECT(sounds == ++before && !strcmp(lastSound, "lift stop"));
        if (next[i] == 0x89) EXPECT(sounds == ++before && !strcmp(lastSound, "machinery"));
        EXPECT(sounds == before);
    }
    t[1].m8.m8_id = 0x78;
    rumbleGameKeyOn(pair);
    rumbleGamePoll(&large, &small);
    EXPECT(sounds == ++before);
    t[1].m76_volume = 1;
    rumbleGamePoll(&large, &small);
    t[1].m76_volume = 0;
    rumbleGamePoll(&large, &small);
    EXPECT(sounds == ++before && !strcmp(lastSound, "lift stop") && lastLarge > 0.2f);
    t[1].m76_volume = 0x4F60;
    rumbleGamePoll(&large, &small);
    EXPECT(sounds == ++before && !strcmp(lastSound, "lift start"));
    rumbleGameStateLoaded();
    t[1].m0_flags = 0;
    rumbleGamePoll(&large, &small);
    EXPECT(sounds == before);

    /* Field 443 fades two simultaneous thrusters out and in again. */
    fieldMapNumber = 443;
    SoundTrack* other = &pSoundEffectsInstances->m94_tracks[13];
    other->m27_voice = 21;
    spuVoiceOwners[21] = &other->m30_voice;
    other->mC_time = 100;
    other->m0_flags = t[1].m0_flags = 1;
    other->m8.m8_id = 0x8B;
    t[1].m8.m8_id = 0x8A;
    other->m76_volume = t[1].m76_volume = 1680;
    rumbleGameKeyOn(pair | (1u << 21));
    rumbleGamePoll(&large, &small);
    EXPECT(sounds == before); /* still idling under the camera shake */
    other->m4_flags = t[1].m4_flags = 0x20;
    other->m8E_volumeTarget = t[1].m8E_volumeTarget = 90 << 8;
    for (int i = 0; i < 120; i++) rumbleGamePoll(&large, &small);
    EXPECT(sounds == ++before && !strcmp(lastSound, "Gear thrust"));
    EXPECT(lastLarge > 0.5f && lastSmall < 0.2f && lastAttack > 0 && lastDecay > lastAttack);
    other->m76_volume = t[1].m76_volume = 0;
    rumbleGamePoll(&large, &small);
    EXPECT(sounds == before);
    other->m76_volume = t[1].m76_volume = 100;
    rumbleGamePoll(&large, &small);
    EXPECT(sounds == ++before && !strcmp(lastSound, "Gear thrust"));

    /* A launch accent and a thruster arriving one audio tick apart. */
    fieldMapNumber = 182;
    t[1].m8.m8_id = 0x13A;
    t[1].m76_volume = 0x3000;
    rumbleGameKeyOn(pair);
    rumbleGameKeyOn(1u << 21);
    for (int i = 0; i < 120; i++) rumbleGamePoll(&large, &small);
    EXPECT(sounds == ++before && !strcmp(lastSound, "Gear thrust"));
    spuVoiceOwners[21] = NULL;
    rumbleGamePoll(&large, &small);
    EXPECT(sounds == before);

    /* Lahan: one pulse per shot, not the reverb, the other layer or the burst's loop. */
    for (int shot = 0; shot < 2; ++shot) {
        t[1].m8.m8_id = shot ? 0xC1 : 0xE7;
        t[1].m76_volume = shot ? 4960 : 12096;
        fieldMapNumber = 3;
        rumbleGameKeyOn(pair);
        EXPECT(sounds == before);
        fieldMapNumber = 2;
        rumbleGameKeyOn(pair);
        EXPECT(sounds == ++before && !strcmp(lastSound, "gunshot") && lastSmall > 0.25f);
        spuUpdateCounter += 15;
        rumbleGameKeyOn(pair);
        spuUpdateCounter -= 15;
        t[1].m8.m8_id = 0xC2;
        rumbleGameKeyOn(pair);
        EXPECT(sounds == before);
    }
    t[1].m76_volume = 0x3000;
    fieldMapNumber = 314;
    t[1].m8.m8_id = 0x26;
    rumbleGameKeyOn(pair);
    EXPECT(sounds == before);
    fieldMapNumber = 332;
    rumbleGameKeyOn(pair);
    EXPECT(sounds == ++before && !strcmp(lastSound, "gunshot") && lastSmall > lastLarge && !lastAttack);
    float gun = lastLarge;
    t[1].m8.m8_id = 0x113;
    rumbleGameKeyOn(pair);
    EXPECT(sounds == ++before && !strcmp(lastSound, "cannon") && lastLarge > gun && !lastAttack);
}

static void thunder(void) {
    float large, small;
    int before = sounds;
    for (int clip = 1; clip <= 2; clip++) {
        int start = clip == 1 ? 9 : 138;
        movie[0] = clip - 1;
        movie[1] = 1;
        movie[2] = clip;
        movie[4] = start - 1;
        rumbleGamePoll(&large, &small);
        EXPECT(!large && !small);
        movie[4] = start;
        rumbleGamePoll(&large, &small);
        float peak = large;
        EXPECT(peak > 0.4f && small > 0);
        rumbleGamePoll(&large, &small);
        EXPECT(large == peak && sounds == before);
        movie[4] += 6;
        rumbleGamePoll(&large, &small);
        float dip = large;
        EXPECT(dip > 0 && dip < peak && !small);
        movie[4] = start + 15;
        rumbleGamePoll(&large, &small);
        EXPECT(large > dip && large < peak && !small);
        movie[4] = start + 30;
        rumbleGamePoll(&large, &small);
        EXPECT(!large && !small);
        movie[4] = start;
        movie[1] = 2;
        rumbleGamePoll(&large, &small);
        EXPECT(!large && !small);
        movie[1] = 1;
        movie[2] = 3;
        rumbleGamePoll(&large, &small);
        EXPECT(!large && !small);
    }
    memset(movie, 0, sizeof(movie));
}

static void bootSplash(void) {
    float large, small;
    int before = sounds;
    static const struct {
        int jp, disc, clip;
    } cases[] = {
        {0, 1, 16},
        {1, 1, 16},
        {0, 2, 7},
        {1, 2, 7},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        movie[0] = cases[i].jp;
        movie[1] = cases[i].disc;
        movie[2] = cases[i].clip;
        movie[4] = 0;
        rumbleGamePoll(&large, &small);
        EXPECT(!large && !small);
        movie[4] = 12;
        rumbleGamePoll(&large, &small);
        EXPECT(!large && !small);
        movie[4] = 31; /* reveal snap */
        rumbleGamePoll(&large, &small);
        EXPECT(large > 0.4f && small > 0.25f);
        movie[4] = 60; /* quiet hold */
        rumbleGamePoll(&large, &small);
        EXPECT(!large && !small);
        movie[4] = 75; /* golden ring */
        rumbleGamePoll(&large, &small);
        EXPECT(large > 0.2f && small > 0.25f);
        movie[4] = 116; /* starburst peak */
        rumbleGamePoll(&large, &small);
        float burstLarge = large, burstSmall = small;
        EXPECT(burstLarge > 0.75f && burstSmall > 0.45f);
        /* Holding the same frame keeps the same continuous level with no extra events. */
        rumbleGamePoll(&large, &small);
        EXPECT(large == burstLarge && small == burstSmall && sounds == before);
        movie[4] = 153; /* title X flash */
        rumbleGamePoll(&large, &small);
        EXPECT(large > 0.7f && small > 0.5f);
        /* Skipping stops the movie immediately. */
        movie[1] = 0;
        rumbleGamePoll(&large, &small);
        EXPECT(!large && !small);
        movie[1] = cases[i].disc;
        movie[4] = 200; /* quiet through final hold and fade out */
        rumbleGamePoll(&large, &small);
        EXPECT(!large && !small);
        movie[4] = 237;
        rumbleGamePoll(&large, &small);
        EXPECT(!large && !small);
    }
    /* Non-splash clips stay silent. */
    static const int other[][2] = {{1, 7}, {2, 16}, {1, 13}, {2, 0}};
    for (size_t i = 0; i < sizeof(other) / sizeof(other[0]); i++) {
        movie[0] = 0;
        movie[1] = other[i][0];
        movie[2] = other[i][1];
        movie[4] = 116;
        rumbleGamePoll(&large, &small);
        EXPECT(!large && !small);
    }
    memset(movie, 0, sizeof(movie));
}

/* Two tracks per effect, starting at voice 8. A key-on for both layers
 * must give just one pulse. The times here are driver ticks, not vblanks. */
static void soundEffects(void) {
    scene = PC_WIDE_FIELD;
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
    const int quiet[] = {1, 2, 3, 4, 0x37, 0x77, 0x13B, 0x10024, 0x10025, 0x1008C, 0x10088, 0x10113, 0x60026,
                         0x08000000, 0x0800000B};
    for (size_t i = 0; i < sizeof quiet / sizeof quiet[0]; i++) {
        t[0].m8.m8_id = t[1].m8.m8_id = quiet[i];
        rumbleGameKeyOn(pair);
    }
    EXPECT(sounds == 6);
    const int cues[] = {8, 0x26, 0x52, 0x88, 0x89, 0x8C, 0x8D, 0x8E, 0x113, 0x114, 0x115, 0x116, 0x08000001, 0x0800000A};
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
    fieldSounds(t);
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
    int before = sounds;
    mode = RUMBLE_OFF;
    pcRumblePickup();
    mode = RUMBLE_GAME;
    pcRumblePickup();
    mode = RUMBLE_ENHANCED;
    drawing = 1;
    pcRumblePickup();
    EXPECT(sounds == before);
    drawing = 0;
    pcRumblePickup();
    EXPECT(sounds == before + 1 && !strcmp(lastSound, "pickup"));
    EXPECT(!lastAttack && lastSmall > lastLarge && lastLarge > 0 && lastDecay == 5);
    thunder();
    bootSplash();
    printf("Game rumble: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
