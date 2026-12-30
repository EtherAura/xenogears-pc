/*
 * Perfect Works Build's battle rules on the battle's state (include/pc_pwbattle.h; the arithmetic: pwb_rules.c).
 * Written from PW's documents and from what PW's program was measured to do (docs/pwb/battle-statuses.md and
 * battle-attacks-gears.md: the section of each rule is named beside it); none of PW's code. The battle's C
 * (src/battle, engine/src/battle) calls these where pcPerfectWorks says a feature is on.
 */
#include "common.h"
#include "main/game_state.h"
#include "battle/battle.h"
#include "pc_gameplay.h"
#include "pc_perfectworks.h"
#include "pc_pwbattle.h"
#include "pc_pad.h"

extern BattleBss_800CCCE8* pBattleEntities;
extern sBattle800CDD40Sub* currentEntityBattleStats;
extern sBattleEntity* battleGetSlotStatusSub_currentBattleEntity;
extern u8 startBattleAttackAnimationVar2;
extern u8 startBattleAttackAnimationVar4;
extern sBattleEntity* startBattleAttackAnimationVar5;
extern GameStateGear* startBattleAttackAnimationVar6;
extern u16* battleMenuGraphicConfigs2[19];
s8 startBattleAttackAnimationVar8_2Sub0(u8 chance, u8 type, u16 mask);
void startBattleAttackAnimationVar8_2Sub1(u8 target, u8 type, u16 mask, u8 amount);
void rollWeaponStatusEffect(void);
void rollStatusClearOnHit(void);

/* Statuses 3.2-3.3: a row's status on the target (self 0; also effect handler 2) or on the attacker (self 1).
 * Rows with flag 0x400 or 0x80 last m12 turns (power stays damage); the others last `power` turns and a refused
 * status is a miss. On the attacker the roll and its message are the attacker's, but as PW ships it the Gear
 * refusal and the timer are still the target's (the user's own with the fixes). Once per target hit. */
void pwbStatusOnHit(int self) {
    sBattle800CDD40Sub* row = currentEntityBattleStats;
    sBattleEntity* target = startBattleAttackAnimationVar5;
    u8 targetIndex = startBattleAttackAnimationVar4;
    u8 timer = targetIndex;
    s8 ok;

    if (self) {
        startBattleAttackAnimationVar5 = battleGetSlotStatusSub_currentBattleEntity;
        if (pcPerfectWorksFixes()) {
            startBattleAttackAnimationVar4 = startBattleAttackAnimationVar2;
            timer = startBattleAttackAnimationVar2;
        }
    }
    ok = startBattleAttackAnimationVar8_2Sub0(row->m1C_chance, row->m1D_statusType, row->m1E_statusMask);
    startBattleAttackAnimationVar4 = targetIndex;
    if (row->mA_attackFlags & 0x480) {
        startBattleAttackAnimationVar8_2Sub1(timer, row->m1D_statusType, row->m1E_statusMask, row->m12);
    } else {
        startBattleAttackAnimationVar8_2Sub1(targetIndex, row->m1D_statusType, row->m1E_statusMask, row->m11_power);
        if (ok != 1) {
            pBattleEntities->m5FA0_initBattleAttackStatusArray0[targetIndex] = 6;
        }
    }
    startBattleAttackAnimationVar5 = target;
}

/* Statuses 3.1, 3.4, 9: after an on-foot hit, the weapon's status and then the row's own effect, which a
 * Deathblow in a Combo (the Combo command's flag, set until the turn ends) does not apply. The status cure's
 * "Stop all effects" shows, as PW ships it, only when its mask names the last word (0x400). */
void pwbEffectDispatch(void) {
    u16 flags = currentEntityBattleStats->mA_attackFlags;

    if (flags & 0x800) {
        rollWeaponStatusEffect();
    }
    if (battleBssBlock.mA78_startPlayingAttackAnimationVar0) {
        return;
    }
    if (flags & 0x4000) {
        pwbStatusOnHit(0);
    } else if (flags & 4) {
        u8 message = pBattleEntities->m5FC7_battleTickMain_var1;
        rollStatusClearOnHit();
        if (!pcPerfectWorksFixes() && !(currentEntityBattleStats->m1E_statusMask & 0x400)) {
            pBattleEntities->m5FC7_battleTickMain_var1 = message;
        }
    } else if (flags & 0x80) {
        pwbStatusOnHit(1);
    }
}

/* Statuses 1.2: an on-foot target's physical defence (m59) under Def UP (m84 | m86 0x4000) and Def Down
 * (m7C 0x40). */
u16 pwbFootDefence(u16 defence) {
    GameStateCharacter* t = &startBattleAttackAnimationVar5->m0_base;

    return pwbQuarterScale(defence, (t->m84_statusFlags2[0] | t->m84_statusFlags2[1]) & 0x4000,
                           t->m7C_statusFlags[0] & 0x40);
}

/* Statuses 1.1-1.2: the bits of m84 | m86 that raise defence by half. PW's rebalance leaves the release's 0x100
 * (a target with it has dodged already: Def UP is the scale above); PW's bug fix tests Def UP; without PW our
 * own original-game fix does. */
u16 pwbDefUpMask(void) {
    if (pcPerfectWorks(PW_DEFENCE_STATUS)) {
        return 0x100;
    }
    if (pcPerfectWorks(PW_DEF_UP_FIX)) {
        return 0x4000;
    }
    return pcGameplayOriginalBugFixes() ? 0x4100 : 0x100;
}

/* Statuses 1.2: the target's Ether defence against an Ether attack. As PW ships it neither Eth Def UP nor Eth
 * Def Down changes it (the release's x1.5 for Eth Def UP is lost); with the fixes Eth Def UP (m88 | m8A 0x4000)
 * x1.5 and Eth Def Down (m80 0x200) x0.5. */
u16 pwbEtherDefence(u16 ether) {
    GameStateCharacter* t = &startBattleAttackAnimationVar5->m0_base;

    if (!pcPerfectWorksFixes()) {
        return ether;
    }
    return pwbQuarterScale(ether, (t->m84_statusFlags2[2] | t->m84_statusFlags2[3]) & 0x4000,
                           t->m7C_statusFlags[2] & 0x200);
}

/* Statuses 1.2: Gear Wither (gear.m80 | m82 0x2000) halves a Gear target's armour, rounding up. */
u16 pwbGearTargetBase(u16 base) {
    if ((startBattleAttackAnimationVar6->m80_statusFlags2 | startBattleAttackAnimationVar6->m82_statusFlags3) & 0x2000) {
        base -= base / 2;
    }
    return base;
}

/* Statuses 6.2, attacks 6: Wither (target m80 0x40, 0x4000 lasting) takes a quarter off the defence, Weaken
 * (attacker m80 0x80, 0x8000 lasting) a quarter off the attack, for one hit. As PW ships it Wither ends only when
 * the attack carries element flag 0x20 (otherwise PW's clear writes elsewhere): on foot it lasts the battle. */
void pwbWitherWeaken(u16* attack, u16* defence) {
    u16* target = &startBattleAttackAnimationVar5->m0_base.m7C_statusFlags[2];
    u16* attacker = &battleGetSlotStatusSub_currentBattleEntity->m0_base.m7C_statusFlags[2];

    if (*target & 0x4040) {
        *defence -= *defence >> 2;
        if (pcPerfectWorksFixes() || (currentEntityBattleStats->m22_elementFlags & 0x20)) {
            *target &= ~0x40;
        }
    }
    if (*attacker & 0x8080) {
        *attack -= *attack >> 2;
        *attacker &= ~0x80;
    }
}

/* Statuses 6.3: Pierce (row flag 8) ignores the defence at power 20; an attacker with m8E bit 0 attacks at
 * power 20 without piercing. The release's Deathblow power 20 (flag 0x400) is gone. */
void pwbPierce(u16* defence, s32* power) {
    if (battleGetSlotStatusSub_currentBattleEntity->m0_base.m84_statusFlags2[5] & 1) {
        *power = 20;
    } else if (currentEntityBattleStats->mA_attackFlags & 8) {
        *defence = 0;
        *power = 20;
    }
}

/* Statuses 7: Resist Up / Down against an elemental attack: the defence multiplier (tenths) +2 / -2 (on foot
 * m88 0x800 / 0x400, a Gear gear.m80 0x100 / 0x4000). */
s32 pwbResistDefence(u8 elements, u8 targetIsGear) {
    u16 bits;
    s32 step = 0;

    if (elements == 0) {
        return 0;
    }
    if (!targetIsGear) {
        bits = startBattleAttackAnimationVar5->m0_base.m84_statusFlags2[2];
        if (bits & 0x800) {
            step += 2;
        }
        if (bits & 0x400) {
            step -= 2;
        }
    } else {
        bits = startBattleAttackAnimationVar6->m80_statusFlags2;
        if (bits & 0x100) {
            step += 2;
        }
        if (bits & 0x4000) {
            step -= 2;
        }
    }
    return step;
}

/* Statuses 8: the Ether rows Divvy Up (m88 0x400, also Resist Down) turns to every target, and their own flags
 * after: Bart's are rows 25 and 26 (0x4000) and 28-31 (0x2000), everyone else's the release's on-foot rows. Any
 * unit, in a Gear too, uses the on-foot rows of its own slot: as PW ships it an enemy's slot reaches past the
 * party's rows into the battle's other rows (it stays inside the battle block); with the fixes only the party's
 * own rows are touched. */
static sBattle800CDD40Sub* divvyRows(u8 entity) {
    if (pcVersusMirrorSlot(entity)) {
        return pcVersusMirrorRows(entity, 0);
    }
    if (entity >= 3 && pcPerfectWorksFixes()) {
        return NULL;
    }
    return &pBattleEntities->m1058_partyBattleStats[0][0] + entity * 38;
}

static void divvyWrite(u8 entity, s32 reset) {
    sBattle800CDD40Sub* p = divvyRows(entity);
    s32 i;

    if (p == NULL) {
        return;
    }
    if (pBattleEntities->m0_entities[entity].m0_base.m56_battleCommandLoadout == 3) {
        p[25].m0_flags = reset ? 0x4000 : 1;
        p[26].m0_flags = reset ? 0x4000 : 1;
        for (i = 28; i <= 31; i++) {
            p[i].m0_flags = reset ? 0x2000 : 1;
        }
        return;
    }
    p[22].m0_flags = reset ? 0x2000 : 1;
    for (i = 24; i <= 32; i++) {
        p[i].m0_flags = reset ? 0x2000 : 1;
    }
}

void pwbDivvyUpFlag(u8 entity) {
    if (pBattleEntities->m0_entities[entity].m0_base.m84_statusFlags2[2] & 0x400) {
        divvyWrite(entity, 0);
    }
}

void pwbDivvyUpReset(u8 entity) {
    if (pBattleEntities->m0_entities[entity].m0_base.m84_statusFlags2[2] & 0x400) {
        divvyWrite(entity, 1);
        pBattleEntities->m0_entities[entity].m0_base.m84_statusFlags2[2] &= ~0x400;
    }
}

/* Attacks 1: Billy's Ether-ammo shots (commands 4, 5) take the element of the ammo now in that gun (the battle
 * item record of m6F_equipment[slot], as loadBillyAmmo reads it), so ammo changed in the menu counts. */
void pwbBillyAmmoElement(void) {
    GameStateCharacter* c = &battleGetSlotStatusSub_currentBattleEntity->m0_base;
    u8 slot = pBattleEntities->m5FC2_battleGetSlotStatusSub_current28Index - 3;

    c->m4_weaponSlots[slot].m0_weaponPower = pBattleEntities->m5518_items[c->m6F_equipment[slot] - 2].mA.ammo.mC_power;
}

/* Attacks 11: a second bonus from bytes 0x20-0x24 of the character (the would-be fifth weapon's record): attack,
 * defence, Ether, Ether defence, agility. PW 0.11.4 writes none of them (its Drives raise the stats in the menu). */
void pwbDriveBonus(u8 entity) {
    GameStateCharacter* c = &pBattleEntities->m0_entities[entity].m0_base;
    const u8* drive = (const u8*)c + 0x20;

    c->m58_attack += drive[0];
    c->m59_defence += drive[1];
    c->m5B_ether += drive[2];
    c->m5C_etherDefence += drive[3];
    c->m5A_agility += drive[4];
}

/* Attacks 15: PW's Booster is gear.m82 0x8000 (the Booster command, AutoBooster, TurboEngine). A unit in a Gear
 * spends maxFuel / 50 a turn on it (on top of the release's other loss), less the generators' saving; as PW
 * ships it any accessory bit in m82 charges it, with the fixes the Booster only. 1 when it applies. */
s32 pwbBoosterFuel(u8 entity, s32* fuel) {
    sBattleEntity* e = &pBattleEntities->m0_entities[entity];
    u16 parts = e->mA4_gear.m82_statusFlags3;
    u32 spent;

    if (!(pcPerfectWorksFixes() ? parts & 0x8000 : parts) || !(e->m15A_flags & 0x80)) {
        return 0;
    }
    spent = (u16)(e->mA4_gear.m3A_maxFuel / 50) + (u32)*fuel;
    *fuel = (u16)pwbFuelSaver(spent, parts);
    return 1;
}

/* Attacks 15: the Booster command switches gear.m82 0x8000 (the timed Speed UP is left alone); switching it on
 * cures the Gear's and the pilot's Slow, as the release's. */
void pwbBoosterToggle(u8 entity) {
    sBattleEntity* e = &battleEntities.m0_entities[entity];

    if (e->mA4_gear.m82_statusFlags3 & 0x8000) {
        e->mA4_gear.m82_statusFlags3 &= 0x7FFF;
    } else {
        e->mA4_gear.m7C_statusFlags &= 0xFFDF;
        e->m0_base.m7C_statusFlags[0] &= 0xEFFF;
        e->mA4_gear.m82_statusFlags3 |= 0x8000;
    }
}

/* Attacks 15, statuses 11: the hasted time bar: Speed UP, or in a Gear its Booster. */
s32 pwbBoosterLook(s32 entity) {
    sBattleEntity* e = &battleEntities.m0_entities[entity];
    u16 bits = e->m0_base.m84_statusFlags2[0] | e->m0_base.m84_statusFlags2[1];

    if (e->m15A_flags & 0x80) {
        bits |= e->mA4_gear.m82_statusFlags3;
    }
    return (bits & 0x8000) != 0;
}

/* Attacks 15, statuses 11: double ATB speed. As PW ships it the Gear's Booster (gear.m82, read on foot too, so an
 * AutoBooster speeds its pilot on foot) or a lasting Speed UP; the timed Speed UP no longer counts. With the
 * fixes as the time bar shows it. */
s32 pwbAtbHasted(s32 entity) {
    sBattleEntity* e = &battleEntities.m0_entities[entity];

    if (pcPerfectWorksFixes()) {
        return pwbBoosterLook(entity);
    }
    return ((e->mA4_gear.m82_statusFlags3 | e->m0_base.m84_statusFlags2[1]) & 0x8000) != 0;
}

/* Statuses 13, attacks 18: the Deus freeze fix. Every enemy-script context write also keeps the script's byte
 * after it (offset 4 in the rebalanced presets, 3 in story mode's); while it is set a mecha animation's camera
 * release (op 0x68) is skipped once, and creating the damage displays (op 0x3F) clears it. Battle state (the
 * overlay's own, as PW's byte of the battle's data). */
static u8 deusFlag;

void pwbDeusFlagSet(const u8* script) {
    deusFlag = script[pcPerfectWorks(PW_DEFENCE_STATUS) ? 4 : 3];
}

s32 pwbDeusSkip(void) {
    if (deusFlag == 0) {
        return 0;
    }
    deusFlag = 0;
    return 1;
}

void pwbDeusClear(void) {
    deusFlag = 0;
}

/* Attacks 20: the attack rings' second pages (layouts 4, foot, and 18, Gear) as the release has them. PW's
 * Japanese controls swap which command greys each button in these tables, and PW's disc brings them whatever
 * the setting; the port plays Japanese controls with its own regional option, which moves the release's prompts
 * to the swapped buttons (port/src/game/battle/attackprompts.c), so the release's records are put back on any
 * disc that carries them (pc_pad.h pcPadDiscButtonPictures), its Japanese buttons in use or not:
 * {layout, record, id, x, y, flags}. */
static const u16 ringRecords[][6] = {
    {4, 0, 3, 214, 110, 0},           {4, 1, 0, 176, 144, 0x2002},      {4, 2, 1, 140, 112, 0x2001},
    {4, 3, 2, 176, 72, 0x2000},       {4, 4, 0xB, 192, 112, 0},         {4, 5, 0xC, 176, 128, 0x2002},
    {4, 6, 0xD, 160, 112, 0x2001},    {4, 7, 0xE, 176, 96, 0x2000},     {18, 1, 0x4018, 168, 89, 0x2002},
    {18, 2, 0x4019, 174, 89, 0x2002}, {18, 3, 0x401A, 180, 89, 0x2002}, {18, 4, 3, 213, 112, 0},
    {18, 5, 4, 140, 112, 0x2001},     {18, 6, 0x4010, 168, 50, 0x2000}, {18, 7, 0x4011, 174, 50, 0x2000},
    {18, 8, 0x4012, 180, 50, 0x2000}, {18, 9, 5, 176, 72, 0x2000},      {18, 10, 0x4014, 143, 70, 0x2001},
    {18, 11, 0x4015, 149, 70, 0x2001}, {18, 12, 0x4016, 155, 70, 0x2001}, {18, 13, 0xB, 192, 112, 0},
    {18, 14, 0xC, 176, 128, 0x2002},  {18, 15, 0xD, 160, 112, 0x2001},  {18, 16, 0xE, 176, 96, 0x2000},
};

/* The battle pictures of a mod's disc that brings the Japanese buttons (xg-2nv9v, xg-xkt4b; measured on the mod's disc
 * against the release). For its buttons its sprite table has
 *   0 and 3, 1 and 2      the attack pages' captions exchanged (below and right of the buttons, left and above), each
 *                         moved to its button's new place,
 *   4, 5, 6               a Gear's three "fuel:" moved with them,
 *   50 and 51             the words beside circle and cross in the Combo menu exchanged,
 *   93 and 96, 94 and 95  the pressed buttons exchanged (cross and circle, triangle and square),
 * and its picture other pixels where 7, 8 and 9 are cut, the next button of a Deathblow: four buttons with the Japanese
 * one lit. The port exchanges the release's pictures itself for the buttons in use (gpu/texture_prompt.c,
 * attackprompts.c, pwbRingLayouts), so the disc's own exchange goes back whichever are in use: with both, all of these
 * named the other button. The release's pixels for 7 to 9 are not on the disc: they show the plain buttons, as they do
 * on the release's own disc under the other control scheme.
 * The table: u32 sprites, a halfword offset each; a sprite: u32 pieces, 0x1C bytes each (+0 u, +8 x, +10 y). */
static u16* spriteOffset(u8* font, u32 sprite) {
    return (u16*)(font + 4 + 2 * sprite);
}

static u32 spritePieces(u8* font, u32 sprite) {
    return *(u32*)(font + *spriteOffset(font, sprite));
}

static s16* spritePiece(u8* font, u32 sprite, u32 piece) {
    return (s16*)(font + *spriteOffset(font, sprite) + 4 + 0x1C * piece);
}

static void swapSprites(u8* font, u32 a, u32 b) {
    u16 t = *spriteOffset(font, a);

    *spriteOffset(font, a) = *spriteOffset(font, b);
    *spriteOffset(font, b) = t;
}

/* The sprite moved so that its top left (its pieces' least x and y) is at x, y. */
static void placeSprite(u8* font, u32 sprite, s32 x, s32 y) {
    s32 left = 0x7FFF, top = 0x7FFF;
    u32 i;

    for (i = 0; i < spritePieces(font, sprite); i++) {
        if (spritePiece(font, sprite, i)[4] < left) left = spritePiece(font, sprite, i)[4];
        if (spritePiece(font, sprite, i)[5] < top) top = spritePiece(font, sprite, i)[5];
    }
    for (i = 0; i < spritePieces(font, sprite); i++) {
        spritePiece(font, sprite, i)[4] += x - left;
        spritePiece(font, sprite, i)[5] += y - top;
    }
}

void pwbBattleSprites(u8* font) {
    enum { CIRCLE_U = 208 }; /* where the picture has the pressed circle, in both releases */
    /* the top left of 0 to 6 in the release */
    static const s8 places[][2] = {{-32, -57}, {-21, -45}, {-30, -25}, {-45, -44}, {-20, -45}, {-32, -25}, {-70, -23}};
    /* 7 to 9, the fierce, the weak and the strong attack's button: the plain cross, triangle and square */
    static const u8 plain[] = {0x0C, 0x0E, 0x0D};
    u32 i;

    if (font == NULL || !pcPadDiscButtonPictures() || *(u32*)font <= 96) return;
    /* A table whose pressed fierce attack is not the circle has the release's buttons already. */
    if (spritePieces(font, 93) == 0 || spritePiece(font, 93, 0)[0] != CIRCLE_U) return;
    swapSprites(font, 0, 3);
    swapSprites(font, 1, 2);
    swapSprites(font, 50, 51);
    swapSprites(font, 93, 96);
    swapSprites(font, 94, 95);
    for (i = 0; i < sizeof(places) / sizeof(places[0]); i++) placeSprite(font, i, places[i][0], places[i][1]);
    for (i = 0; i < sizeof(plain); i++) {
        s16* next = spritePiece(font, 7 + i, 0);
        const s16* button = spritePiece(font, plain[i], 0);

        if (spritePieces(font, 7 + i) != 1 || spritePieces(font, plain[i]) != 1) continue;
        memcpy(next, button, 8); /* all but its place on the screen */
        memcpy(next + 6, button + 6, 0x1C - 12);
    }
}

void pwbRingLayouts(void) {
    u32 i;
    s32 k;

    for (i = 0; i < sizeof(ringRecords) / sizeof(ringRecords[0]); i++) {
        u16* record = battleMenuGraphicConfigs2[ringRecords[i][0]] + 4 * ringRecords[i][1];
        for (k = 0; k < 4; k++) {
            record[k] = ringRecords[i][2 + k];
        }
    }
}
