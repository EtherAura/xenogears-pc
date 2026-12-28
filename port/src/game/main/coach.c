/* A string earns practice on its last press. */
#include "pc_coach.h"
#include "pc_gameplay.h"

const u8* pcCoachString(s32 combo) {
    enum { WEAK = 0xFA, MEDIUM = 0xFB, STRONG = 0xF9 };
    static const u8 strings[PC_COACH_COUNTERS][5] = {
        { WEAK }, { WEAK, WEAK }, { WEAK, WEAK, WEAK }, { WEAK, WEAK, WEAK, WEAK },
        { MEDIUM }, { WEAK, MEDIUM }, { STRONG }
    };
    return strings[combo];
}

s32 pcCoachLeft(s32 loadout, const u16* needs, const u16* done, s32 step, u16* left) {
    s32 missing = 0;
    s32 i, uses;
    for (i = 0; i < PC_COACH_COUNTERS; i++) {
        if (needs[i] == 0xFFFF) return -1;
        uses = pcGameplayDeathblowUses(loadout, i, done[i], step, needs[i]);
        if (uses < 0) return -1;
        left[i] = uses > 65535 ? 65535 : uses;
        if (uses) missing++;
    }
    return missing;
}
