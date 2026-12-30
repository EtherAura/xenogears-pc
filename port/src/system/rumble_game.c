/*
 * Vibration from the game's events (rumble.c), read from the game as it
 * runs; nothing here writes its state.
 *
 * The enhanced mode (vibration=enhanced) authors, for pad 1 (levels of the
 * large and small motors, 0..1, before vibration_strength; vblanks):
 *   pickup         a light tap for an item or gold received in the field
 *   hit taken      a party member's HP damage as its number appears
 *                  (createDamageDisplayIfValid, src/battle/b_800BD1FC.c):
 *                  large 0.35..0.8, small 0.25..0.45 by the damage's share of
 *                  the max HP (a third or more: full), held 3, decaying 10
 *   knocked out    the first such hit with the member's HP at 0: large 0.9,
 *                  small 0.5, 6 + 18 (once until its HP is back)
 *   hit dealt      an enemy's HP damage: a tap, small 0.35..0.7, large
 *                  0.1..0.25 (half its max HP or more: full), 2 + 6
 *   gear impacts   either on a gear: heavier and longer, large 0.6..1.0 and
 *                  small 0.35..0.6 taken (4 + 14), large 0.4..0.7 and small
 *                  0.3..0.5 dealt (3 + 12)
 *   deathblow      a deathblow or gear combo set off (battleVar2
 *                  ->m2E4_deathblowCompleted becoming non-zero): a build-up,
 *                  large 0.45 and small 0.75 over 8, held 4, decaying 10
 *   camera shakes  the battle's (its shake task's current offset,
 *                  startBattleCameraShake: explosions, big blows) and a
 *                  field's (fieldSceneState's shake amplitude, script op
 *                  OP_SETUP_CAMERA_SHAKE: earthquakes, impacts), as long as
 *                  they last: large up to 0.85, small up to 0.35, full at
 *                  an offset of 12 (battle) or an amplitude of 28 (field);
 *                  measured in the opening (New Game to Fei's room): field
 *                  amplitudes 8 to 32, the gear fight's offsets up to 8
 *   sound effects  heartbeats, heavy steps and impacts, blasts, doors,
 *                  machinery, lifts, Gear launches, gunfire and the battle
 *                  transition, on their notes, plus thunder in two movies and
 *                  the opening logo splash
 * Misses, heals and MP changes do not vibrate. The arena's own vibration
 * (the game's motor) is in both modes (rumble.c).
 *
 * The arena offers its Vibration option only for an analog pad (type 7xh,
 * a DualShock in analog mode); the port's pad is digital, so with vibration
 * on and a pad with motors on that port it is offered as with a DualShock
 * (pcRumbleOffered, src/battling/bl_8007E528.c PLATFORM_PC).
 */

#include "common.h"
#include "battle/battle.h"
#include "cd/regional.h"
#include "field/field.h"
#include "main/battle.h"
#include "main/sound.h"
#include "pc_photo.h"
#include "pc_wide.h"
#include "photo.h"
#include "rumble.h"
#include "savestate.h"
#include "pc_pad.h"

extern BattleShake* battleCameraShakeTask;
extern FieldBss_800AF880 fieldSceneState;
extern s32 fieldMapNumber;
extern SoundInstance* pSoundEffectsInstances;
extern SoundVoice* spuVoiceOwners[24];
extern s32 spuUpdateCounter;

static u8 knockedOut[3];
static int deathblowWas;

static float clamp01(float x) {
    return x < 0 ? 0 : x > 1 ? 1 : x;
}

/* Lifts and thrusters hold their notes indefinitely. Watch
 * only channels that actually keyed on in this field, until the script
 * stops or replaces them. Keep no game pointers across a load. */
enum { LIFT = 0x78, THRUST_A = 0x8A, THRUST_B = 0x8B, LAUNCH = 0x13A };

static struct {
    int field;
    int sound[8]; /* one per SFX channel pair */
    float lift;
    int thrusting;
} motors;

void rumbleGameResetSounds(void) {
    __builtin_memset(&motors, 0, sizeof(motors));
}

static int ownsVoice(const SoundTrack* t) {
    unsigned v = t->m27_voice;
    return v < 24 && (t->m0_flags & 1) && spuVoiceOwners[v] == &t->m30_voice;
}

/* The bank's volume bytes (80, 56 and 48) set the initial level at full
 * script volume. Use a fade's destination for a rising motor, as the
 * first tick of a fade from silence can be almost inaudible. */
static float motorGain(const SoundTrack* t, int volume) {
    int vol = t->m76_volume;
    if (vol <= 0) return 0;
    if ((t->m4_flags & 0x20) && t->m8E_volumeTarget > vol) vol = t->m8E_volumeTarget;
    return clamp01((float)vol / (254 * volume));
}

static void pollMotors(int mode) {
    const SoundInstance* sfx = pSoundEffectsInstances;
    if (!sfx || mode != PC_WIDE_FIELD || motors.field != fieldMapNumber) {
        rumbleGameResetSounds();
        return;
    }

    float lift = 0, thrust = 0, launch = 0;
    int stopped = 0;
    for (int ch = 0; ch < 8 && 2 * ch + 1 < sfx->m14_trackCount; ch++) {
        int id = motors.sound[ch];
        if (!id) continue;
        const SoundTrack* t = &sfx->m94_tracks[2 * ch + 1];
        /* Field 167 stops the lift outright. Field 365 cuts to 0xFA.
         * A separate brake sound (0x89) supplies its own jolt. */
        int current = t->m8.m8_id;
        if (id != current || !ownsVoice(t)) {
            if (id == LIFT && (current == 0xFA || (current == LIFT && !(t->m0_flags & 1)))) stopped = 1;
            motors.sound[ch] = 0;
            continue;
        }
        if (id == LIFT) {
            float gain = motorGain(t, 80);
            if (gain > lift) lift = gain;
            if (!gain) stopped = 1;
        } else if (id == THRUST_A || id == THRUST_B) {
            /* Seibzehn (443) fades both loops up from near silence,
             * down to zero and back up without another key-on. */
            float gain = motorGain(t, 56);
            if (gain > thrust) thrust = gain;
        } else {
            /* The launch accent can coincide with the thrusters (182). */
            float gain = motorGain(t, 48);
            if (gain > launch) launch = gain;
            motors.sound[ch] = 0;
        }
    }
    if (lift > 0 && !motors.lift) rumbleAdd(0.19f * lift, 0.03f * lift, 2, 2, 6, "lift start");
    if (!lift && motors.lift && stopped) rumbleAdd(0.23f * motors.lift, 0.05f * motors.lift, 0, 2, 6, "lift stop");
    /* In 443 the first note idles at 15/127 before the script asks for
     * thrust. Wait for the rise, then rearm only at silence. */
    if (!motors.thrusting && thrust >= 0.25f && thrust > launch) launch = thrust;
    if (launch > 0) rumbleAdd(0.56f * launch, 0.12f * launch, 10, 3, 17, "Gear thrust");
    /* Keep the stop perceptible even when the motor faded to silence. */
    if (!lift || lift > motors.lift) motors.lift = lift;
    if (!thrust) motors.thrusting = 0;
    else if (launch > 0) motors.thrusting = 1;
}

/* SEDS IDs include the bank in the high half. Field sounds (04/A8,
 * bank 0) can play on any channel. Follow one voice of each pair so the
 * layers of a sound don't each produce a pulse.
 *
 * At the SFX rate (0x6600 per audioTick) the first note takes 1..3
 * driver ticks, then sendAdsrToSpu writes its key-on on the next tick.
 * For a one-shot, ignore the later notes that make up its tail. */
static void soundEffect(const SoundTrack* t, int track) {
    int first = (u32)spuUpdateCounter - (u32)t->mC_time <= 4;
    int id = t->m8.m8_id;
    int layer = track & 1;
    if (layer && first && track < 16 && (id == LIFT || id == THRUST_A || id == THRUST_B || id == LAUNCH)) {
        if (motors.field != fieldMapNumber) rumbleGameResetSounds();
        motors.field = fieldMapNumber;
        motors.sound[track / 2] = id;
        return;
    }
    if (t->m76_volume <= 0) return;

    /* Field 161 plays 0x24 at shorter and shorter intervals. Its short
     * repeat of key 8 belongs to the first thump. In 0x25 (field 381)
     * the sequencer loops the two notes without a new play request.
     * Only the first layer keys on again for the second thump. */
    if (id == 0x24 || id == 0x25) {
        if (layer != 0) return;
        float gain = clamp01((float)t->m76_volume / 0x7F00);
        int key = t->m64_key;
        if ((id == 0x24 && key == 8 && first) || (id == 0x25 && key == 7)) {
            rumbleAdd(0.55f * gain, 0.10f * gain, 0, 2, 4, "heartbeat");
        } else if ((id == 0x24 && key == 11) || (id == 0x25 && key == 8)) {
            rumbleAdd(0.34f * gain, 0.07f * gain, 0, 1, 4, "heartbeat reply");
        }
        return;
    }
    /* The second layer starts immediately even on blast 0x115, whose
     * first layer begins with a rest. */
    if (layer != 1 || !first) return;

    /* The bank sets full-volume steps and blasts near 0x4000. Follow
     * the field's volume ramps (e.g. the approaching steps in field 24). */
    float gain = clamp01((float)t->m76_volume / 0x4000);
    switch (id) {
    case 8: /* OP_OPEN_DOOR and OP_CLOSE_DOOR */
        rumbleAdd(0.10f * gain, 0.23f * gain, 0, 1, 3, "door");
        break;
    case 0xE7: /* Lahan attack: the shot, before its two echoes */
    case 0xC1: /* The burst starts 0xC1 and 0xC2 together. Follow just its onset. */
        if ((fieldMapNumber & 0xFFF) != 2) break;
        if (id == 0xC1) gain = clamp01((float)t->m76_volume / 0x2000);
        rumbleAdd(0.23f * gain, 0.46f * gain, 0, 1, 5, "gunshot");
        break;
    case 0x26: /* Also used for comic emphasis in field 314. */
    case 0x52: /* Billy's shots in fields 297 and 332 */
        if (id == 0x26 && (fieldMapNumber & 0xFFF) == 314) break;
        rumbleAdd(0.23f * gain, 0.46f * gain, 0, 1, 5, "gunshot");
        break;
    case 0x88: /* drive and brake, e.g. the inclined lift in 357 */
    case 0x89:
        rumbleAdd(0.33f * gain, 0.15f * gain, 0, 2, 6, "machinery");
        break;
    case 0x8C:
    case 0x8D:
    case 0x8E:
        rumbleAdd(0.44f * gain, 0.16f * gain, 0, 2, 7, "heavy step");
        break;
    case 0x113: /* flagship's cannon, fields 182 and 287 */
        rumbleAdd(0.64f * gain, 0.48f * gain, 0, 2, 9, "cannon");
        break;
    case 0x114:
    case 0x115:
    case 0x116:
        rumbleAdd(0.68f * gain, 0.39f * gain, 0, 3, 12, "blast");
        break;
    default:
        /* 0C/02, bank 0x800: battleTransitionSoundEffects in game_init.c. */
        if (id >= 0x08000001 && id <= 0x0800000A) {
            rumbleAdd(0.38f * gain, 0.50f * gain, 4, 2, 8, "battle transition");
        }
        break;
    }
}

void rumbleGameKeyOn(unsigned int voices) {
    const SoundInstance* sfx = pSoundEffectsInstances;
    if (!sfx || rumbleMode() != RUMBLE_ENHANCED || pcPhotoDrawing()) return;
    for (int i = 0; i < sfx->m14_trackCount; i++) {
        const SoundTrack* t = &sfx->m94_tracks[i];
        unsigned int v = t->m27_voice;
        if (ownsVoice(t) && (voices & (1u << v))) {
            soundEffect(t, i);
        }
    }
}

/* On the award itself, even when the item's message is hidden. The
 * pickup chime also plays without an award and must not add a second tap. */
void pcRumblePickup(void) {
    if (rumbleMode() == RUMBLE_ENHANCED && !pcPhotoDrawing())
        rumbleAdd(0.14f, 0.42f, 0, 2, 5, "pickup");
}

/* The game shows HP damage (type 0, 5, 7 or 8) of value on an entity. */
void pcRumbleBattleDamage(int entity, int type, int value) {
    if (pcPhotoDrawing()) return;
    if (rumbleMode() != RUMBLE_ENHANCED || entity < 0 || entity >= 11 || value <= 0 ||
        !(type == 0 || type == 5 || type == 7 || type == 8)) {
        return;
    }
    const sBattleEntity* e = &battleEntities.m0_entities[entity];
    int gear = battleBssBlock.m4_visualEntities[entity].m4_isGear != 0;
    int hp = gear ? e->mA4_gear.m60_hp : e->m0_base.m4C_HP;
    int maxHp = gear ? e->mA4_gear.m64_maxHp : e->m0_base.m4E_MaxHP;
    float share = maxHp > 0 ? (float)value / (float)maxHp : 0.5f;
    if (entity < 3) {
        float f = clamp01(share * 3);
        if (gear) {
            rumbleAdd(0.6f + 0.4f * f, 0.35f + 0.25f * f, 0, 4, 14, "gear hit taken");
        } else {
            rumbleAdd(0.35f + 0.45f * f, 0.25f + 0.2f * f, 0, 3, 10, "hit taken");
        }
        if (hp > 0) {
            knockedOut[entity] = 0;
        } else if (!knockedOut[entity]) {
            knockedOut[entity] = 1;
            rumbleAdd(0.9f, 0.5f, 0, 6, 18, "knocked out");
        }
    } else {
        float f = clamp01(share * 2);
        if (gear) {
            rumbleAdd(0.4f + 0.3f * f, 0.3f + 0.2f * f, 0, 3, 12, "gear hit dealt");
        } else {
            rumbleAdd(0.1f + 0.15f * f, 0.35f + 0.35f * f, 0, 2, 6, "hit dealt");
        }
    }
}

/* The arena's Vibration option for a pad with motors (see the header). */
int pcRumbleOffered(int port) {
    return rumbleOffered(port);
}

static int absMax3(int a, int b, int c) {
    a = a < 0 ? -a : a;
    b = b < 0 ? -b : b;
    c = c < 0 ? -c : c;
    return a > b ? (a > c ? a : c) : (b > c ? b : c);
}

/* The two lightning strikes in field 56 are in the XA soundtrack. Follow
 * the movie's own 15 Hz frame clock in both regions, so a skip cuts the
 * roll short and a held frame can't fire another attack. */
static void thunder(float* large, float* small) {
    int movie[5];
    if (!regionalMovieIdentity(movie) || movie[1] != 1) return;
    int clip = movie[2], frame = movie[4];
    if (clip != 1 && clip != 2) return;
    int start = clip == 1 ? 9 : 138;
    if (frame < start || frame >= start + 30) return;
    int age = frame - start;
    float crack = clamp01(1.0f - age / 6.0f);
    float roll = clamp01(age / 15.0f) * clamp01((30 - age) / 15.0f);
    float low = 0.45f * crack + 0.29f * roll;
    if (low > *large) *large = low;
    if (0.18f * crack > *small) *small = 0.18f * crack;
}

/* The opening logo splash (disc 1 clip 16, disc 2 clip 7, identical in both
 * regions). Follow the movie's 15 Hz frame clock so skipping with a button
 * or pausing stops the motors immediately and a held frame never fires again. */
static void bootSplash(float* large, float* small) {
    static const struct {
        int frame;
        float large, small;
    } keys[] = {
        {12, 0.00f, 0.00f},  /* electric arcs begin */
        {18, 0.14f, 0.24f},
        {22, 0.18f, 0.30f},
        {28, 0.26f, 0.24f},
        {31, 0.44f, 0.32f},  /* publisher reveal snap */
        {36, 0.28f, 0.18f},
        {44, 0.16f, 0.06f},
        {56, 0.00f, 0.00f},  /* hold settles quiet */
        {72, 0.00f, 0.00f},  /* golden ring sweep */
        {75, 0.28f, 0.34f},
        {78, 0.24f, 0.28f},
        {84, 0.00f, 0.00f},
        {92, 0.00f, 0.00f},  /* radiant star charge-up */
        {102, 0.22f, 0.20f},
        {108, 0.44f, 0.42f},
        {110, 0.80f, 0.56f}, /* white starburst burst */
        {116, 0.82f, 0.54f},
        {119, 0.68f, 0.44f},
        {124, 0.36f, 0.28f}, /* crimson streak storm */
        {128, 0.28f, 0.26f},
        {133, 0.34f, 0.24f},
        {138, 0.30f, 0.20f},
        {143, 0.28f, 0.20f},
        {147, 0.44f, 0.34f}, /* title swoop */
        {151, 0.56f, 0.44f},
        {153, 0.78f, 0.58f}, /* crimson X flash and lock-in */
        {159, 0.74f, 0.52f},
        {166, 0.52f, 0.34f},
        {174, 0.44f, 0.24f},
        {181, 0.22f, 0.10f},
        {190, 0.08f, 0.00f},
        {200, 0.00f, 0.00f}, /* quiet through final hold and fade out */
    };
    int movie[5];
    if (!regionalMovieIdentity(movie)) return;
    int disc = movie[1], clip = movie[2], frame = movie[4];
    if (!((disc == 1 && clip == 16) || (disc == 2 && clip == 7))) return;
    const int n = (int)(sizeof(keys) / sizeof(keys[0]));
    if (frame <= keys[0].frame || frame >= keys[n - 1].frame) return;
    for (int i = 1; i < n; i++) {
        if (frame <= keys[i].frame) {
            float t = (float)(frame - keys[i - 1].frame) / (float)(keys[i].frame - keys[i - 1].frame);
            float lo = keys[i - 1].large + t * (keys[i].large - keys[i - 1].large);
            float hi = keys[i - 1].small + t * (keys[i].small - keys[i - 1].small);
            if (lo > *large) *large = lo;
            if (hi > *small) *small = hi;
            return;
        }
    }
}

void rumbleGamePoll(float* large, float* small) {
    static int shown = -1;
    int mode = pcWideGetMode(), amp = 0;
    pollMotors(mode);
    float shake = 0;
    if (mode == PC_WIDE_BATTLE && battleVar2 != NULL) {
        int deathblow = battleVar2->m2E4_deathblowCompleted != 0;
        if (deathblow && !deathblowWas) {
            rumbleAdd(0.45f, 0.75f, 8, 4, 10, "deathblow");
        }
        deathblowWas = deathblow;
        if (battleCameraShakeTask != NULL) {
            const BattleShake* s = battleCameraShakeTask;
            amp = absMax3(s->m1C_current.vx, s->m1C_current.vy, s->m1C_current.vz);
            shake = clamp01((float)amp / 12.0f); /* measured: up to 8 in the opening's gear fight */
        }
    } else {
        deathblowWas = 0;
        knockedOut[0] = knockedOut[1] = knockedOut[2] = 0;
        if (mode == PC_WIDE_FIELD && fieldSceneState.m1A8_cameraShakeEnabled) {
            const s32* a = fieldSceneState.m1B0_cameraShakeAmplitude;
            amp = absMax3(a[0] >> 16, a[1] >> 16, a[2] >> 16);
            shake = clamp01((float)amp / 28.0f); /* measured: 8 to 32 in the opening's Lahan scenes */
        }
    }
    *large = 0.85f * shake;
    *small = 0.35f * shake;
    thunder(large, small);
    bootSplash(large, small);
    if (amp != shown) {
        rumbleLog("rumble: %s camera shake %d (%.0f%%)", mode == PC_WIDE_BATTLE ? "battle" : "field", amp, shake * 100);
        shown = amp;
    }
}

/* Save states (savestate.h): no motor keeps running across a load, and the
 * port's own feedback starts from the restored battle. */
void rumbleGameStateLoaded(void) {
    if (photoActive()) return; /* the same battle, with the motors already stopped */
    __builtin_memset(knockedOut, 0, sizeof(knockedOut));
    deathblowWas = 0;
    rumbleGameResetSounds();
    rumbleStopAll();
}
