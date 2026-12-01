/*
 * Perfect Works Build's battle rules as arithmetic (include/pc_pwbattle.h; the rules on the battle's state:
 * pwb_battle.c). Written from PW's documents and from what PW's program was measured to do (docs/pwb/
 * battle-statuses.md, battle-attacks-gears.md: the section of each rule is named beside it); none of PW's code.
 * Nothing here reads or writes the game: unit-tested by port/src/game/battle/test/pwbrulestest.c.
 */
#include "common.h"
#include "pc_pwbattle.h"

/* Statuses 2: the timer slot of a status (startBattleAttackAnimationVar8_2Sub1). As the release, except that
 * Def UP (type 5 0x4000) has no slot, so it lasts 256 of its unit's turns ("Def Up lasts for 255 turns"); Can't
 * use Eth Ability (type 2 0x800) has none either as PW ships it (slot 3 with the fixes: PW's own data gives
 * Adam's Apple a duration); and any bit of an element mask gets the element slots (0xF00 first). */
int pwbStatusSlot(int type, int mask, int fixes) {
    mask &= 0xFFFF;
    switch (type) {
    case 0:
        return mask == 0x2000 ? 0 : mask == 0x1000 ? 1 : 0xF;
    case 2:
        if (mask == 0x1000) {
            return 2;
        }
        return mask == 0x800 && fixes ? 3 : 0xF;
    case 5:
        return mask == 0x8000 ? 4 : 0xF;
    case 7:
        return mask == 0x8000 ? 9 : mask == 0x4000 ? 0xA : mask == 0x1000 ? 0xB : 0xF;
    case 9:
        if (mask & 0xF00) {
            return 0xD;
        }
        return mask & 0xF000 ? 0xC : 0xF;
    }
    return 0xF;
}

/* Statuses 4: the messages PW's table changes (setStatusEffectMessage). Def Down (type 0 0x40) says "Def DOWN"
 * (0x28); Can't use Eth Ability (type 2 0x800) says "Block ETH effects" (0x0D) as PW ships it, the release's
 * 0x0B with the fixes. */
int pwbStatusMessage(int type, int mask, int fixes) {
    mask &= 0xFFFF;
    if (type == 0 && mask == 0x40) {
        return 0x28;
    }
    if (type == 2 && mask == 0x800) {
        return fixes ? 0x0B : 0x0D;
    }
    return -1;
}

/* Statuses 1.2: Def UP x1.5, Def Down x0.5, both x1 (and the fixes' Eth Def UP / Down alike). */
u16 pwbQuarterScale(u16 value, int up, int down) {
    s32 k = 4;

    if (up) {
        k += 2;
    }
    if (down) {
        k -= 2;
    }
    return (u16)(value * k / 4);
}

/* Attacks 4: on foot the 10% defence statuses are their own bits (the 20% ones and the attacker's as the
 * release). Each step works on the value the last one left, as the release's. */
u16 pwbFootDefenceMods(u16 defence, u16 bits) {
    if (bits & 4) {
        defence += defence / 5;
    }
    if (bits & 0x200) {
        defence += defence / 10;
    }
    if (bits & 8) {
        defence -= defence / 5;
    }
    if (bits & 0x100) {
        defence -= defence / 10;
    }
    return defence;
}

/* Attacks 4: a Gear's modifiers read gear.m80 alone (m82 holds PW's accessories): A- 10% is 0x10, D- 10% 0x20. */
u16 pwbGearAttackMods(u16 attack, u16 bits) {
    if (bits & 8) {
        attack += attack / 5;
    }
    if (bits & 2) {
        attack += attack / 10;
    }
    if (bits & 4) {
        attack -= attack / 5;
    }
    if (bits & 0x10) {
        attack -= attack / 10;
    }
    return attack;
}

u16 pwbGearDefenceMods(u16 defence, u16 bits) {
    if (bits & 4) {
        defence += defence / 5;
    }
    if (bits & 1) {
        defence += defence / 10;
    }
    if (bits & 8) {
        defence -= defence / 5;
    }
    if (bits & 0x20) {
        defence -= defence / 10;
    }
    return defence;
}

/* Attacks 5.1: on foot every attack is 4 attack - attack / 4 + power - 3 defence, Ether ones too as PW ships it
 * (the release's 5 and 4 for Ether rows with the fixes). */
void pwbFootTerms(u16 attack, u16 defence, s32 power, int ether, int fixes, s32* attackTerm, s32* defenceTerm) {
    s32 atkMul = 4;
    s32 defMul = 3;

    if (ether && fixes) {
        atkMul = 5;
        defMul = 4;
    }
    *attackTerm = atkMul * attack - (attack >> 2) + power;
    *defenceTerm = defence != 0 ? defMul * defence : 0;
}

/* Attacks 5.2: a Gear's attack keeps the release's multipliers, less attack / 8, plus the row's power. */
void pwbGearTerms(u16 attack, u16 defence, s32 power, int ether, s32* attackTerm, s32* defenceTerm) {
    s32 atkMul = ether ? 5 : 4;
    s32 defMul = ether ? 4 : 3;

    *attackTerm = atkMul * attack - (attack >> 3) + power;
    *defenceTerm = defence != 0 ? defMul * defence : 0;
}

/* Attacks 5.3: a Deathblow's attack value (formula 2) from product = (stat + attack) * power: the high word of
 * product * 0x66670000 (about product * 2 / 5), plus extra (the power), eighths, as a halfword. */
u16 pwbDeathblowValue(u32 product, u32 extra) {
    s32 high = (s32)(((s64)(s32)product * 0x66670000LL) >> 32);

    return (u16)(((u32)high + extra) >> 3);
}

/* Attacks 14: ETH Down halves a Gear's Ether amp instead of resetting it, and an amp below 4 counts as 4. */
u8 pwbGearEtherAmp(u8 amp, int etherDown) {
    if (etherDown) {
        amp >>= 1;
    }
    if (amp < 4) {
        amp = 4;
    }
    return amp;
}

/* Attacks 15: HyperGenerator (4) saves all of a turn's Booster fuel, SubGenerator (1, TurboEngine too) a quarter,
 * SuperGenerator (2) half; the first of them in that order counts. */
u32 pwbFuelSaver(u32 fuel, u16 accessories) {
    if (accessories & 4) {
        return 0;
    }
    if (accessories & 1) {
        return fuel - (fuel >> 2);
    }
    if (accessories & 2) {
        return fuel - (fuel >> 1);
    }
    return fuel;
}

/* Statuses 7: +3 to the attack multiplier when the attack's one element meets the target's weak point: the
 * release's block-the-opposite bits (Wind 0x400, Water 0x200, Earth 0x800, Fire 0x100), and Bart's Weak to
 * (0x40, 0x20, 0x80, 0x10) when the caller passes them (the fixes: as PW ships it they never count). */
int pwbWeakPoint(int elements, u32 bits) {
    u32 weak;

    switch (elements) {
    case 8:
        weak = 0x440;
        break;
    case 1:
        weak = 0x220;
        break;
    case 4:
        weak = 0x880;
        break;
    case 2:
        weak = 0x110;
        break;
    default:
        return 0;
    }
    return bits & weak ? 3 : 0;
}
