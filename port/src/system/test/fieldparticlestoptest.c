#ifdef PLATFORM_PC

#include "common.h"
#include "psyq.h"
#include "field/field.h"
#include "test/check.h"

void stopParticleEffect(s32 actorId, s32 mode);

u8 activeParticleEffectsTable[0x40];
s16 activeParticleEffectActors[0x40];
sParticleEffect* fieldParticleEffects[0x40];

static int checks;
static int failures;

static void testStop(s32 mode) {
    static const int slots[] = { 0, 0x3F, 12 };
    static const s16 owners[] = { 7, 7, 8 };
    static const int configs[] = { 0, 3 };
    static const int sWaits[] = { 4, 6 };
    static const int eWaits[] = { 7, 9 };
    static const int lives[] = { 5, 8 };
    sParticleEffect effects[3] = {0};
    sParticle particles[3][2] = {0};

    for (int slot = 0; slot < 0x40; slot++) {
        activeParticleEffectsTable[slot] = 0;
        activeParticleEffectActors[slot] = -1;
        fieldParticleEffects[slot] = NULL;
    }
    for (int i = 0; i < 3; i++) {
        int slot = slots[i];
        activeParticleEffectsTable[slot] = 1;
        activeParticleEffectActors[slot] = owners[i];
        fieldParticleEffects[slot] = &effects[i];
        for (int j = 0; j < 2; j++) {
            sParticleConfig* cfg = &effects[i].m0_configs[configs[j]];
            cfg->m2_sWait = sWaits[j];
            cfg->m4_eWait = eWaits[j];
            cfg->m6_maxParticles = 1;
            cfg->m2C_particles = &particles[i][j];
            particles[i][j].m4_life = lives[j];
        }
    }

    stopParticleEffect(7, mode);

    for (int i = 0; i < 3; i++) {
        int slot = slots[i];
        int stopped = owners[i] == 7;
        EXPECTF(activeParticleEffectsTable[slot] == 1, "mode %d slot %d", mode, slot);
        EXPECTF(activeParticleEffectActors[slot] == owners[i], "mode %d slot %d", mode, slot);
        for (int j = 0; j < 2; j++) {
            const sParticleConfig* cfg = &effects[i].m0_configs[configs[j]];
            int expectedSWait = stopped && configs[j] == 0 ? 0 : sWaits[j];
            int expectedEWait = stopped ? 0 : eWaits[j];
            int expectedLife = stopped && mode == 1 ? 1 : lives[j];
            EXPECTF(cfg->m2_sWait == expectedSWait, "mode %d slot %d config %d: got %d, expected %d",
                    mode, slot, configs[j], cfg->m2_sWait, expectedSWait);
            EXPECTF(cfg->m4_eWait == expectedEWait, "mode %d slot %d config %d: got %d, expected %d",
                    mode, slot, configs[j], cfg->m4_eWait, expectedEWait);
            EXPECTF(particles[i][j].m4_life == expectedLife, "mode %d slot %d config %d: got %d, expected %d",
                    mode, slot, configs[j], particles[i][j].m4_life, expectedLife);
        }
    }
}

int main(void) {
    testStop(0);
    testStop(1);
    if (failures) {
        return 1;
    }
    printf("gameplay_fieldparticlestoptest: actor particle stops passed (%d checks)\n", checks);
    return 0;
}

#endif
