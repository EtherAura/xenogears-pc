#include "pc_gameplay.h"
#include "pc_minigame.h"
#include "pc_pad.h"
#include "psyq.h"

extern u8 updateCharacterVar4;

s32 pcFieldWalkAngle(s32 port, u16 held, s32 rotation) {
    float x, y;
    int terms;

    if ((rotation & 0x8000) || !pcGameplayStickWalk()) return rotation;
    /* The computer writes its own directions into the same pad word. */
    if (pcMinigameMatch(&terms) >= 0 && MINIGAME_TERMS_COM(terms, port)) return rotation;
    if (!pcPadStick(port, held & 0xF000, &x, &y)) return rotation;

    /* Right is zero, down a quarter turn. The second table faces the other way. */
    rotation = ratan2((s32)(y * 32768), (s32)(x * 32768));
    return (rotation + (updateCharacterVar4 ? 0x800 : 0)) & 0xFFF;
}
