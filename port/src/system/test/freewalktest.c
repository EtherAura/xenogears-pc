/* Room steering before the camera turn, with the game's ratan2 and the real switch. */
#include <math.h>
#include "pc_gameplay.h"
#include "pc_minigame.h"
#include "pc_pad.h"
#include "test/env.h"

u8 updateCharacterVar4;
static int checks, failures;
#include "test/check.h"

/* The field loads its tables from disc. Index these by the held high nibble,
 * after accounting for the lookup's XOR with 0xF. */
static const u16 rotations[2][16] = {
    { 0x8000, 0xC00, 0x000,  0xE00,  0x400, 0x8000, 0x200,  0x8000,
      0x800,  0xA00, 0x8000, 0x8000, 0x600, 0x8000, 0x8000, 0x8000 },
    { 0x8000, 0x400, 0x800,  0x600,  0xC00, 0x8000, 0xA00,  0x8000,
      0x000,  0x200, 0x8000, 0x8000, 0xE00, 0x8000, 0x8000, 0x8000 },
};

static int online, match = -1, terms;
static int stickOnly = 1, stickCalls, stickPort;
static unsigned stickDirections;
static float stickX, stickY;

int netplayActive(void) {
    return online;
}

int pcMinigameMatch(int* out) {
    *out = terms;
    return match;
}

int pcPadStick(int port, unsigned directions, float* x, float* y) {
    stickCalls++;
    stickPort = port;
    stickDirections = directions;
    if (!stickOnly) return 0;
    *x = stickX;
    *y = stickY;
    return 1;
}

static s32 walk(int port, u16 held, int readStick) {
    s32 rotation = rotations[updateCharacterVar4 != 0][held >> 12];
    stickCalls = 0;
    s32 angle = pcFieldWalkAngle(port, held, rotation);
    EXPECT(stickCalls == readStick);
    if (readStick) {
        EXPECT(stickPort == port);
        EXPECT(stickDirections == (held & 0xF000));
    }
    return angle;
}

static void directions(int reversed) {
    /* Clockwise from right. */
    static const int compass[] = { 0x2, 0x6, 0x4, 0xC, 0x8, 0x9, 0x1, 0x3 };
    const u16* table = rotations[reversed];
    updateCharacterVar4 = reversed ? 2 : 0;
    stickX = 0.8660254f;
    stickY = 0.5f;

    EXPECT(testSetEnv("XG_STICK_WALK", "0") == 0);
    for (int d = 0; d < 16; d++) {
        EXPECT(walk(0, d << 12, 0) == table[d]);
    }

    EXPECT(testSetEnv("XG_STICK_WALK", "1") == 0);
    for (int d = 0; d < 16; d++) {
        if (table[d] == 0x8000) {
            /* Neutral or opposing directions, even with a stick sample available. */
            EXPECT(walk(0, d << 12, 0) == table[d]);
        } else {
            stickOnly = 0; /* No stick sample made this word on its own. */
            EXPECT(walk(0, d << 12, 1) == table[d]);
            stickOnly = 1;
        }
    }

    for (int degrees = 0; degrees < 360; degrees += 5) {
        double radians = degrees * (acos(-1.0) / 180);
        int d = compass[((degrees + 22) / 45) % 8];
        stickX = (float)cos(radians);
        stickY = (float)sin(radians);
        s32 angle = walk(0, (d << 12) | 0x80, 1);
        EXPECT(angle >= 0 && angle <= 0xFFF);
        if (degrees % 45 == 0) {
            EXPECT(angle == table[d]);
        } else {
            int expected = ((degrees * 4096 + 180) / 360 + reversed * 0x800) & 0xFFF;
            EXPECTF(abs(angle - expected) <= 1, "%d degrees, table %d, got %d, expected %d",
                    degrees, reversed + 1, angle, expected);
        }
    }
}

int main(void) {
    directions(0);
    directions(1);

    /* Both sticks point 30 degrees down from right. Only the human turns
     * away from the digital diagonal, and online both keep it. */
    updateCharacterVar4 = 0;
    stickX = 0.8660254f;
    stickY = 0.5f;
    match = MINIGAME_POP;
    for (int com = 0; com < 2; com++) {
        terms = 0x10 | (1 << (5 + com));
        EXPECT(walk(com, 0x6FFF, 0) == 0x200);
        EXPECT(abs(walk(1 - com, 0x6FFF, 1) - 341) <= 1);
    }
    terms = 0x10;
    online = 1;
    EXPECT(walk(0, 0x6FFF, 0) == 0x200);
    EXPECT(walk(1, 0x6FFF, 0) == 0x200);

    printf("room steering: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
