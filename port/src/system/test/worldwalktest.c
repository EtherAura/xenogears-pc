/* Drive both engines' real controls and record the course used for each step. */
#include "pc_camera.h"
#include "pc_gameplay.h"
#include "pc_pad.h"
#include "worldmap/worldmap.h"

u16 worldmapInput1_0, worldmapInput2_0;
u8 adjustLocationAfterCollisionVar0;
s16 worldmapExitVar0 = -1, worldmapExitVar1 = -1;
s32 worldmapExitVar2;
s32 worldmapGearToggleHeld, worldmapGearTogglePrevHeld, worldmapGearTogglePressed;
SVECTOR worldmapRotation;
sWorldmapExitDef* worldmapCurrentExit;

s32 worldmapUpdatePlayerControls(sWorldmapStateEntry* player);
s32 worldmapUpdatePlayerGearsControls(sWorldmapStateEntry* player);
s32 processYggdrasilInputs_mode4(sWorldmapStateEntry* ship);
s32 processYggdrasilInputs(sWorldmapStateEntry* ship);

static const struct {
    const char* name;
    s32 (*update)(sWorldmapStateEntry*);
} paths[] = {
    { "foot", worldmapUpdatePlayerControls },
    { "Gear", worldmapUpdatePlayerGearsControls },
    { "ship", processYggdrasilInputs_mode4 },
};

enum { PREVIOUS = 0x5B7 };
static int checks, failures;
static const char* pathName;
static int mode, stickOnly, modeCalls, stickCalls;
static float stickX, stickY;
static s16 viewYaw = -1;
static int offTick;
static int cosCalls, sinCalls;
static s32 cosAngle, sinAngle;
#define CHECK_CONTEXT fprintf(stderr, "%s, held %04x, yaw %03x, view %d, off tick %d, mode %d, stick %d: ", \
                              pathName, worldmapInput1_0, worldmapRotation.vy, viewYaw, offTick, mode, stickOnly)
#include "test/check.h"

int pcGameplayStickWalk(void) {
    modeCalls++;
    return mode;
}

int pcPadStick(int port, unsigned directions, float* x, float* y) {
    stickCalls++;
    EXPECT(modeCalls == 1 && mode != 0);
    EXPECT(port == 0 && directions == (worldmapInput1_0 & 0xF000));
    if (!stickOnly) return 0;
    *x = stickX;
    *y = stickY;
    return 1;
}

s32 pcWm60OffTick(void) { return offTick; }
s32 pcWm60Rate(void) { return 1; }
s16 pcFirstPersonMovementHeading(s16 game) {
    EXPECT(worldmapInput1_0 & 0xF000);
    return viewYaw < 0 ? game : viewYaw;
}

s32 getAngleCos(s32 angle) {
    if (cosCalls++ == 0) cosAngle = angle; /* Flight also asks for pitch. */
    return 123;
}

s32 getAngleSin(s32 angle) {
    sinCalls++;
    sinAngle = angle;
    return 456;
}

s32 VectorNormal(VECTOR* in, VECTOR* out) { return 0; }

static void step(size_t path, u16 held, int expected, int askStick) {
    sWorldmapStateEntry player = { .m48_direction = PREVIOUS };
    int moving = (held & 0xF000) != 0;
    worldmapInput1_0 = held;
    modeCalls = stickCalls = cosCalls = sinCalls = 0;
    EXPECT(paths[path].update(&player) == 0);
    EXPECT(worldmapInput1_0 == held);
    EXPECT(modeCalls == moving && stickCalls == askStick);
    EXPECTF(player.m48_direction == expected, "got %03x, expected %03x", player.m48_direction, expected);
    EXPECT(cosCalls == moving && sinCalls == moving);
    if (moving) {
        EXPECT(cosAngle == expected && sinAngle == expected);
        EXPECT(player.m38_step.vx == 123 && player.m38_step.vz == -456);
    }
}

static void ground(size_t path, int yaw) {
    /* Indexed by the high nibble. Neutral and every opposing pair keep the old course. */
    static const struct {
        int offset;
        float x, y;
    } compass[16] = {
        { -1, 0, 0 },     { 0x000, 0, -1 },  { 0x400, 1, 0 }, { 0x200, 1, -1 },
        { 0x800, 0, 1 },  { -1, 0, 0 },      { 0x600, 1, 1 }, { -1, 0, 0 },
        { 0xC00, -1, 0 }, { 0xE00, -1, -1 }, { -1, 0, 0 },    { -1, 0, 0 },
        { 0xA00, -1, 1 }, { -1, 0, 0 },      { -1, 0, 0 },    { -1, 0, 0 },
    };
    /* At slopes 1/2 and 3/4 the game's table gives 302 and 420 units. */
    static const struct {
        u16 held;
        float x, y;
        int offset;
    } between[] = {
        { 0x1000,  0.375f, -0.75f,   302 },
        { 0x6000,  0.75f,   0.5625f, 0x400 + 420 },
        { 0x4000, -0.375f,  0.75f,   0x800 + 302 },
        { 0x9000, -0.75f,  -0.5625f, -0x400 + 420 },
    };
    for (int d = 0; d < 16; d++) {
        int valid = compass[d].offset >= 0;
        int expected = valid ? (yaw + compass[d].offset) & 0xFFF : PREVIOUS;
        mode = 0;
        stickOnly = 1;
        stickX = 0.375f;
        stickY = -0.75f;
        step(path, d << 12, expected, 0);

        mode = 1;
        if (valid) {
            stickOnly = 0; /* D-pad alongside the stick */
            step(path, d << 12, expected, 1);
            stickOnly = 1;
            stickX = compass[d].x;
            stickY = compass[d].y;
        }
        step(path, d << 12, expected, valid);
    }

    /* A held button outside the direction mask must not reach pcPadStick. */
    mode = stickOnly = 1;
    for (size_t i = 0; i < sizeof(between) / sizeof(between[0]); i++) {
        stickX = between[i].x;
        stickY = between[i].y;
        step(path, between[i].held | 0x80, (yaw + between[i].offset) & 0xFFF, 1);
    }
}

int main(void) {
    static const s16 headings[] = { 0, 0x345, 0xF80 };
    /* The callers skip a neutral pad. Check the helper's own guard too. */
    pathName = "no direction";
    mode = stickOnly = 1;
    worldmapInput1_0 = 0x80;
    EXPECT(pcWorldWalkAngle(worldmapInput1_0, 0, PREVIOUS) == PREVIOUS);
    EXPECT(stickCalls == 0);

    for (size_t path = 0; path < sizeof(paths) / sizeof(paths[0]); path++) {
        pathName = paths[path].name;
        for (size_t h = 0; h < sizeof(headings) / sizeof(headings[0]); h++) {
            worldmapRotation.vy = headings[h];
            ground(path, headings[h]);
        }
#if XG_ENGINE_ENHANCED
        /* The real pcWm60ControlYaw asks for the view's heading on both frames. */
        viewYaw = 0x720;
        ground(path, viewYaw);
        offTick = 1;
        worldmapInput2_0 = 0x10;
        ground(path, viewYaw);
        EXPECT(worldmapExitVar2 == 0);
        worldmapInput2_0 = 0;
        offTick = 0;
        viewYaw = -1;
#endif
    }

    pathName = "flight";
    sWorldmapStateEntry ship = { .m64 = 1, .m58 = PREVIOUS << 12, .m48_direction = PREVIOUS };
    mode = stickOnly = 1;
    stickX = 0.75f;
    stickY = -0.5625f;
    worldmapInput1_0 = 0x3000;
    modeCalls = stickCalls = cosCalls = sinCalls = 0;
    EXPECT(processYggdrasilInputs(&ship) == 0);
    EXPECT(modeCalls == 0 && stickCalls == 0);
    EXPECT(ship.m48_direction == PREVIOUS + 1);
    EXPECT(cosCalls == 2 && sinCalls == 1 && cosAngle == PREVIOUS + 1 && sinAngle == PREVIOUS + 1);

    printf("world-map steering: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
