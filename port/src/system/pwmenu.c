/*
 * Perfect Works Build's menu rules (include/pc_pwrules.h; docs/pwb/main-menus-world.md sections 4 and 6): the
 * stat items with its Drives, and the Gear parts its item table stores differently. Our own C, from PW's
 * documents ("HP Drives increase by 25. EP Drives increase by 10. All other drives increase by 5.", "SPD Drive:
 * Increases Agility by 1", "Combo Drive: Increases deathblow learning rate by 2", "Extra Ar DX now boosts Def by
 * 800", "Deathblower X: Allows all X Deathblows to be used") and from what its menu was measured to do.
 */

#include "common.h"
#include "main/game_state.h"
#include "menu/menu.h"
#include "pc_pwrules.h"

/* A stat the item boosts: the sum in full (no 8-bit wrap), `over` when it passes `cap`. */
static s32 boosted(s32 stat, s32 amount, s32 cap, s32 over) {
    s32 sum = stat + amount;
    return sum > cap ? over : sum;
}

void pcPwStatItem(GameStateCharacter* c, s32 amount, s32 bits) {
    if (bits & 0x8000) {
        c->m58_attack = (u8)boosted(c->m58_attack, amount, 200, 200);
    }
    if (bits & 0x4000) {
        c->m59_defence = (u8)boosted(c->m59_defence, amount, 200, 200);
    }
    if (bits & 0x2000) {
        c->m5B_ether = (u8)boosted(c->m5B_ether, amount, 200, 200);
    }
    if (bits & 0x1000) {
        c->m5C_etherDefence = (u8)boosted(c->m5C_etherDefence, amount, 200, 200);
    }
    if (bits & 0x800) {
        s32 maxHp = c->m4E_MaxHP;
        c->m4E_MaxHP = (u16)boosted(maxHp, amount, 999, 999);
        /* As PW's menu has it, the boosts below then add the Max HP it had (no item of PW 0.11.4 has this bit
         * and another). */
        amount = maxHp;
    }
    if (bits & 0x400) {
        /* above 200 Max EP falls to 99; the cap below takes the rest down to 99 too */
        c->m52_MaxMP = (u16)boosted(c->m52_MaxMP, amount, 200, 99);
    }
    if (bits & 0x200) {
        c->m5A_agility = (u8)boosted(c->m5A_agility, amount, 16, 16);
    }
    if (bits & 0x100) {
        c->m55_deathblowLearnRate = (u8)boosted(c->m55_deathblowLearnRate, amount, 12, 12);
    }
    /* The release clamps every stat after any stat item; PW keeps only this one. */
    if (c->m52_MaxMP > 99) {
        c->m52_MaxMP = 99;
    }
}

s32 pcPwGearArmour(MenuGearAccessory* acc, s32 ether) {
    /* The release reads a u8 at +0x0D (Def) and +0x0E (EthDef); PW's table holds a u16 at +0x0C and +0x0E. */
    return ether ? acc->mE_etherDefence | acc->mF << 8 : acc->mA[2] | acc->mD_defence << 8;
}

void pcPwDeathblowerPart(GameStateGear* gear, u16* abilities, MenuGearAccessory* acc) {
    u32 combos = acc->m16_value >> 8;

    if ((combos & 1) && (*abilities & 0x1000) && (*abilities & 0x800)) {
        *abilities |= 0x400;
    }
    if ((combos & 2) && (*abilities & 0x200) && (*abilities & 0x100)) {
        *abilities |= 0x80;
    }
    if ((combos & 4) && (*abilities & 0x40) && (*abilities & 0x20)) {
        *abilities |= 0x10;
    }
    gear->m48 |= acc->m16_value;
    gear->m55_accessoryBonuses[1] += (u8)acc->m16_value;
}
