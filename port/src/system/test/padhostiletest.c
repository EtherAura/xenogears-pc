/* The pads' buffers (pad.c) from a hostile state (statehostile.h). The game gives the port two buffers a vblank
 * writes each pad's answer to, and two it reads the motors' settings from; a state may have them anywhere in the
 * game's memory. Nothing past that memory's end is written or read. */
#include "../pad.c"

#include "statehostile.h"
#include "cd/test/statesame.h"

static int checks, failures;
static uint64_t seed;
#define CHECK_CONTEXT fprintf(stderr, "seed %llu, %s changed: ", (unsigned long long)seed, hostileChanged)
#include "test/check.h"

void hwSafePoint(void) {}
uint32_t hwVSyncCount(void) { return 100; }
int netplayActive(void) { return 0; }
int settingsBool(const char* key, int def) { return (void)key, def; }
void rumbleStopAll(void) {}

/* rumble.c: the motor is on with these three bytes. */
static int motors;
void rumbleVBlank(SDL_Gamepad* pads[2], const unsigned char* actuators[2], int scripted) {
    (void)pads, (void)scripted;
    for (int i = 0; i < 2; i++) {
        const unsigned char* a = actuators[i];
        motors += a != NULL && a[0] != 0 && (a[1] & 0xC0) == 0x40 && (a[2] & 1) != 0;
    }
}

/* The game's: two buffers of 0x22 bytes, the motors' of 4, and what else it has. */
static struct {
    u8 other[100], receive[2][0x22], motor[2][4];
} game;

/* A vblank's part of it (padVBlank), whatever the pads hold. */
static void vblank(void) {
    if (padStarted) {
        const int intro = (int)hostileBelow(2); /* in a fight's opening that is still hidden */
        fillBuffer(0, 1, (u16)hostileRandom(), intro);
        fillBuffer(1, (int)hostileBelow(2), (u16)hostileRandom(), intro);
    }
    updateRumble(0);
    updateRumble(1);
}

static void ranges(void) {
    for (int i = 0; i < 2; i++) {
        EXPECT(padBuffer[i] == NULL || xgStateMemory(padBuffer[i], 4));
        EXPECT(actuator[i] == NULL || xgStateMemory(actuator[i], 3));
    }
}

int main(void) {
    hostileMemory(&game, sizeof game);
    hostilePointer("padBuffer", 0, 8);
    hostilePointer("actuator", 0, 8);

    InitPAD(game.receive[0], 0x22, game.receive[1], 0x22);
    StartPAD();
    SendPAD(game.motor[0], 4, game.motor[1], 4);
    EXPECT(stateSame(padStateIo) && padBuffer[1] == game.receive[1] && actuator[1] == game.motor[1]);
    hostileTake(padStateIo);
    for (int i = 0; i < 20000; i++) {
        seed = (uint64_t)i;
        EXPECT(hostileLoad(padStateIo, seed));
        ranges();
        vblank();
        if (hostileBelow(8) == 0) StopPAD();
    }

    /* A game started anew after such a state has its pads again. */
    InitPAD(game.receive[0], 0x22, game.receive[1], 0x22);
    StartPAD();
    memcpy(game.motor[0], (u8[]){1, 0x40, 1, 0}, 4);
    SendPAD(game.motor[0], 4, NULL, 0);
    motors = 0;
    vblank();
    EXPECT(game.receive[0][0] == 0 && game.receive[0][1] == 0x41 && motors == 1);

    printf("padhostiletest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
