/* Perfect Works Build's battle rules as arithmetic (port/src/game/battle/pwb_rules.c), against the numbers in
 * docs/pwb/battle-statuses.md and battle-attacks-gears.md (each section's test idea). */
#include <stdio.h>
#include "common.h"
#include "pc_pwbattle.h"

static int checks;
#include "test/check.h"

static int slots(void) {
    /* Statuses 2: the release's timers, except Def UP and, as shipped, Can't use Eth Ability. */
    CHECK(pwbStatusSlot(0, 0x2000, 0) == 0 && pwbStatusSlot(0, 0x1000, 0) == 1);
    CHECK(pwbStatusSlot(0, 0x40, 0) == 0xF); /* Def Down: until cured */
    CHECK(pwbStatusSlot(2, 0x1000, 0) == 2);
    CHECK(pwbStatusSlot(2, 0x800, 0) == 0xF && pwbStatusSlot(2, 0x800, 1) == 3);
    CHECK(pwbStatusSlot(5, 0x8000, 0) == 4);
    CHECK(pwbStatusSlot(5, 0x4000, 0) == 0xF && pwbStatusSlot(5, 0x4000, 1) == 0xF);
    CHECK(pwbStatusSlot(7, 0x8000, 0) == 9 && pwbStatusSlot(7, 0x4000, 0) == 0xA && pwbStatusSlot(7, 0x1000, 0) == 0xB);
    CHECK(pwbStatusSlot(7, 0x400, 0) == 0xF);
    /* Element masks: any bit, 0xF00 before 0xF000; Bart's Weak to bits get none. */
    CHECK(pwbStatusSlot(9, 0x1000, 0) == 0xC && pwbStatusSlot(9, 0x3000, 0) == 0xC);
    CHECK(pwbStatusSlot(9, 0x100, 0) == 0xD && pwbStatusSlot(9, 0x8400, 0) == 0xD);
    CHECK(pwbStatusSlot(9, 0x40, 0) == 0xF && pwbStatusSlot(9, 0x10, 1) == 0xF);
    CHECK(pwbStatusSlot(1, 0x100, 0) == 0xF);
    return 0;
}

static int messages(void) {
    CHECK(pwbStatusMessage(0, 0x40, 0) == 0x28 && pwbStatusMessage(0, 0x40, 1) == 0x28);
    CHECK(pwbStatusMessage(2, 0x800, 0) == 0x0D && pwbStatusMessage(2, 0x800, 1) == 0x0B);
    CHECK(pwbStatusMessage(0, 0x2000, 0) == -1 && pwbStatusMessage(2, 0x40, 0) == -1 && pwbStatusMessage(5, 0x4000, 0) == -1);
    return 0;
}

static int defence(void) {
    /* Statuses 1.2: Bart (m59 40) with Def UP: 60, so 30 + 60 = 90 with m2D 30; Def Down 50 -> 25, both 50. */
    CHECK(pwbQuarterScale(40, 1, 0) == 60);
    CHECK(pwbQuarterScale(50, 0, 1) == 25 && pwbQuarterScale(50, 1, 1) == 50 && pwbQuarterScale(50, 0, 0) == 50);
    CHECK(pwbQuarterScale(41, 1, 0) == 61 && pwbQuarterScale(41, 0, 1) == 20);
    /* Attacks 4: foot D+ / D- 10% are 0x200 / 0x100; bits 1 and 2 no longer count. */
    CHECK(pwbFootDefenceMods(100, 0x0002) == 100 && pwbFootDefenceMods(100, 0x0001) == 100);
    CHECK(pwbFootDefenceMods(100, 0x0200) == 110 && pwbFootDefenceMods(100, 0x0100) == 90);
    CHECK(pwbFootDefenceMods(100, 0x0004) == 120 && pwbFootDefenceMods(100, 0x0008) == 80);
    CHECK(pwbFootDefenceMods(100, 0x0204) == 132); /* cumulative: 120, then +12 */
    /* A Gear: computed defence 400 with gear.m80 0x20 (D-): 360; 1 is D+ 10%. */
    CHECK(pwbGearDefenceMods(400, 0x20) == 360 && pwbGearDefenceMods(400, 1) == 440);
    CHECK(pwbGearDefenceMods(400, 2) == 400 && pwbGearDefenceMods(400, 0x10) == 400);
    CHECK(pwbGearAttackMods(1000, 0x10) == 900 && pwbGearAttackMods(1000, 2) == 1100 && pwbGearAttackMods(1000, 1) == 1000);
    CHECK(pwbGearAttackMods(1000, 8) == 1200 && pwbGearAttackMods(1000, 4) == 800 && pwbGearAttackMods(1000, 0x20) == 1000);
    return 0;
}

static int formulas(void) {
    s32 a, d;

    /* Attacks 5.1: A 100, D 20, P 20: 400 - 25 + 20 - 60 = 335 (the release 340), an Ether row too (the release
     * 420); the fixes' Ether row 500 - 25 + 20 - 80 = 415. */
    pwbFootTerms(100, 20, 20, 0, 0, &a, &d);
    CHECK(a == 395 && d == 60 && a - d == 335);
    pwbFootTerms(100, 20, 20, 0, 1, &a, &d);
    CHECK(a == 395 && d == 60);
    pwbFootTerms(100, 20, 20, 1, 0, &a, &d);
    CHECK(a - d == 335);
    pwbFootTerms(100, 20, 20, 1, 1, &a, &d);
    CHECK(a - d == 415);
    pwbFootTerms(100, 0, 20, 0, 0, &a, &d);
    CHECK(d == 0 && a == 395);
    /* Attacks 5.2: a Gear, A 1000, D 200, P 20: 4000 - 125 + 20 - 600 = 3295. */
    pwbGearTerms(1000, 200, 20, 0, &a, &d);
    CHECK(a - d == 3295);
    pwbGearTerms(1000, 200, 20, 1, &a, &d);
    CHECK(a == 5000 - 125 + 20 && d == 800);
    /* Attacks 5.3: P 48, stat + attack 500: (9600 + 48) >> 3 = 1206. */
    CHECK(pwbDeathblowValue(500 * 48, 48) == 1206);
    CHECK(pwbDeathblowValue(0, 20) == 2);
    /* The stale term of an Ether row as shipped: Billy's leftover 0x66666667 wraps the halfword. */
    CHECK(pwbDeathblowValue(100 * 20, 0x66666667) == (u16)((0x66666667u + 800) >> 3));
    /* Large products stay exact (the high word of a 64-bit product). */
    CHECK(pwbDeathblowValue(1254 * 255, 255) == (u16)((((s64)(1254 * 255) * 0x6667) >> 16) + 255 >> 3));
    return 0;
}

static int gears(void) {
    /* Attacks 14: Weltall amp 15, value 100: 375; ETH Down 7: 175; amp 6 with ETH Down 3 -> 4: 100. */
    CHECK(pwbGearEtherAmp(15, 0) * 100 / 4 == 375);
    CHECK(pwbGearEtherAmp(15, 1) * 100 / 4 == 175);
    CHECK(pwbGearEtherAmp(6, 1) == 4 && pwbGearEtherAmp(0, 0) == 4 && pwbGearEtherAmp(2, 0) == 4);
    /* Attacks 15: maxFuel 4000 (80 a turn): TurboEngine (0x8001) 60, + HyperGenerator 0, SuperGenerator 40,
     * Sub + Super 60 (the first counts), SpellAmp alone 80. */
    CHECK(pwbFuelSaver(80, 0x8000) == 80 && pwbFuelSaver(80, 0x8001) == 60 && pwbFuelSaver(80, 0x8005) == 0);
    CHECK(pwbFuelSaver(80, 0x8002) == 40 && pwbFuelSaver(80, 0x0003) == 60 && pwbFuelSaver(80, 0x0040) == 80);
    return 0;
}

static int elements(void) {
    /* Statuses 7: the release's weak point (the opposite element's block) and, passed in, Weak to. */
    CHECK(pwbWeakPoint(8, 0x400) == 3 && pwbWeakPoint(1, 0x200) == 3 && pwbWeakPoint(4, 0x800) == 3 && pwbWeakPoint(2, 0x100) == 3);
    CHECK(pwbWeakPoint(8, 0x800) == 0 && pwbWeakPoint(8, 0) == 0);
    CHECK(pwbWeakPoint(8, 0x40) == 3 && pwbWeakPoint(1, 0x20) == 3 && pwbWeakPoint(4, 0x80) == 3 && pwbWeakPoint(2, 0x10) == 3);
    CHECK(pwbWeakPoint(8, 0x440) == 3); /* once */
    CHECK(pwbWeakPoint(8 | 4, 0xFF0) == 0 && pwbWeakPoint(0x10, 0xFF0) == 0); /* one element only */
    return 0;
}

int main(void) {
    if (slots() || messages() || defence() || formulas() || gears() || elements()) {
        return 1;
    }
    printf("pwbrules: %d checks passed\n", checks);
    return 0;
}
