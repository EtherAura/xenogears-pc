/*
 * Perfect Works Build's Basic arena in Battling (include/pc_perfectworks.h
 * PW_ARENA_BASIC and PW_NAMES; docs/pwb/battling.md, the catalog of PW
 * 0.11.4's Battling module 01/0D, which this follows section by section).
 *
 * PW replaces Battling's program with its own; the port runs its own C, so
 * what PW's program does differently is written here again from PW's
 * documents (its wiki's Battling Arena page) and from what its program was
 * measured to do, none of PW's code included. The game C calls these at the
 * places PW changed (src/battling, engine/src/battling: under PLATFORM_PC,
 * `if (pcPwArena()) { PW } else retail`). Everything else is the release's.
 *
 * Its data comes from the player's disc as it is: the per-Gear table 30/03
 * (battlingGearDefs), where PW put each Gear's speed (0x00, the release's
 * damage percent), HP (0x02) and, in bytes the release leaves zero, its heat
 * per dashing frame (0x1B), acceleration (0x1C), deceleration (0x1D), Ether
 * shot cost in frames (0x1E) and the combo-stun limit of its attacks (0x1F);
 * the Gears' moves (dir 31) as they are; and PW's longer Gear names, which
 * the release's copy lists would cut short (perfectworks.c keeps the whole
 * object from the disc: pcPerfectWorksData).
 *
 * Which rules a Battling plays is decided once, as it starts (pcPwArenaStart,
 * from thread.c's entry): the Perfect Works setting changed mid-fight does not
 * change a fight's rules, a fresh Battling takes it. The choice is part of
 * the battling module's data, so save states keep it; a stackless load takes
 * up the state's. PW's per-Gear state lives where PW keeps it, in bytes the
 * release leaves as padding in BattlingGear (mA0_pwSpeed, mAC_pwDashHeat,
 * mEC_pwMeleeHit), which save states and netplay carry with the Gear.
 * Integer arithmetic only, no rand(): two games of a session agree.
 *
 * Where PW's program does not do what PW's documents say (docs/pwb section
 * 5), it plays as PW ships it unless the Perfect Works fixes setting is on.
 */
#include "common.h"
#include "psyq.h"
#include "battling/battling.h"
#include "pc_perfectworks.h"
#include "pc_state.h"

s32 playBattlingGearHitSound(BattlingGear* gear, s32 kind, VECTOR* pos, s32 mode);
void knockBattlingGearDown(BattlingGear* g, s32 angle, s32 shift, s32 dy);
s32 pushBattlingGearKnockback(BattlingGear* g, s32 angle, s32 shift, s32 dy);

/* battlingGearNames (0x80070284, 1064 bytes on the PS1 and the PC alike: the
 * Gears' entries point into it at the PS1's offsets; tools/pc_link.py). PW is
 * made from the US release: the Japanese one's (1053 bytes) has no PW. */
extern u8 battlingGearNames[];
#define GEAR_NAMES_SIZE 1064

/* The Basic arena's bytes of a Gear's def (BattlingGearDef.m19[], from 0x19). */
#define DEF_BYTE(d, at) ((d)->m19[(at) - 0x19])
#define DEF_DASH_HEAT 0x1B   /* heat added per dashing frame (the release: 32) */
#define DEF_ACCEL 0x1C       /* the release: 16 */
#define DEF_DECEL 0x1D       /* the release: 16 */
#define DEF_ETHER_FRAMES 0x1E /* an Ether shot's heat in idle cooling frames (x 8; the release: 144) */
#define DEF_STUN_LIMIT 0x1F  /* combo stun at which this Gear's hits knock down (the release: 38) */

/* This Battling plays PW's Basic arena (set as it starts; the module's data). */
static s32 basic;

/* Battling starts (thread.c, before battlingMainTask): PW's rules for this
 * Battling, and PW's Gear names whole. A stackless load (a canonical state)
 * restarts the task in its loop: the state holds the rules and names its
 * Battling started with. */
void pcPwArenaStart(void) {
    if (PC_SAFE_MODE(pcResumeAt()) == PC_SAFE_MODE(PC_SAFE_BATTLING)) {
        return;
    }
    basic = pcPerfectWorks(PW_ARENA_BASIC);
    /* PW renames 13 Gears in place (EGIL BLADE, DEATHSCYTHE, TWINSHAVER...);
     * the longer names run into the alignment padding and three times into
     * the next string, a model name nothing reads (docs/pwb section 3). */
#if !VERSION_JP
    pcPerfectWorksData(PW_NAMES, battlingGearNames, GEAR_NAMES_SIZE);
#endif
}

s32 pcPwArena(void) {
    return basic;
}

/* 2.1 (and 5.3): initBattlingGear, before initBattlingAi reads the Ether
 * cost. Each Gear's accel, decel, speed, dash heat, HP and Ether shot cost
 * from its def. PW stores the bytes into the low byte of 32-bit fields whose
 * upper bytes are zero from Battling's start: the same values. */
void pcPwArenaInitGear(BattlingGear* gear) {
    BattlingGearDef* d = gear->m1600_def;

    if (!basic) {
        return;
    }
    gear->m98_accel = DEF_BYTE(d, DEF_ACCEL);
    gear->m9C_decel = DEF_BYTE(d, DEF_DECEL);
    gear->mA0_pwSpeed = (u16)d->m0_power;
    gear->mAC_pwDashHeat = DEF_BYTE(d, DEF_DASH_HEAT);
    gear->mB4_hp = gear->mB8_barHp = gear->mBC_maxHp = (u16)d->m2;
    gear->mBE_gaugeCost = DEF_BYTE(d, DEF_ETHER_FRAMES) << 3;
    /* 5.3: PW's merged store sets the HP bar's previous width to 0, so the
     * bar's flash as a round starts is drawn empty; full with the fixes. */
    if (!pcPerfectWorksFixes()) {
        gear->mC1_bar = 0;
    }
}

/* 2.2: a move's damage is its byte alone (def 0x00 is the speed now; the
 * release multiplies by it as a percent, always 100). */
s32 pcPwArenaMoveDamage(BattlingGear* g) {
    return g->m1600_def->mA_moves[g->m9C3_move - 1];
}

/* 2.1: movement scales by the Gear's own speed, not by the speed setting's
 * scale (which still sets the walk animation's pace). */
s32 pcPwArenaMoveSpeed(BattlingGear* g) {
    return (g->m48_speed * g->m15F0_moveScale * g->mA0_pwSpeed) >> 16;
}

/* 2.1: the heat a dashing frame adds. */
s32 pcPwArenaDashHeat(BattlingGear* g) {
    return basic ? g->mAC_pwDashHeat : 0x20;
}

/* 2.5: the buttons whose press blanks the input queue: the release's 0x40,
 * and in PW the guard button too (0x04), once, as it is pressed; PW no longer
 * blanks it every frame the guard is held, so a guarding Gear can attack and
 * back-dash. */
s32 pcPwArenaBlankButtons(void) {
    return basic ? 0x44 : 0x40;
}

/* 2.6: a guarding Gear's stun is capped at 15 (the release: 20, which the
 * release's own cap after this still applies to everyone). PW also stores
 * the cap into its caller's scene (5.1), which nothing reads: not done. */
void pcPwArenaStunCap(BattlingGear* g) {
    if (basic && (g->mD0_status.flags & 4) && g->mE8_stun > 15) {
        g->mE8_stun = 15;
    }
}

/* 2.11: combo stun stays while the Gear is stunned (stun0: its stun as the
 * frame's health update began) and drains by 2 a frame after. */
void pcPwArenaStaggerDrain(BattlingGear* g, s32 stun0) {
    if (g->m916_stagger != 0 && stun0 == 0) {
        g->m916_stagger = g->m916_stagger > 2 ? g->m916_stagger - 2 : 0;
    }
}

/* 2.3: heat cooling, every frame with heat: 6 while moving, 8 standing; sand
 * cools 1 less and water 1 more (the release: only while moving), the Gears
 * that wade (m90A_flags 4) exempt from water's. */
void pcPwArenaCool(BattlingGear* g) {
    s32 v;
    u32 ground;

    if (g->mB6_gauge == 0) {
        return;
    }
    v = g->mB6_gauge;
    ground = g->mD0_status.flags & 0x60000000;
    if (ground == 0x60000000) {
        v -= 1;
    } else if (ground == 0x20000000 && !(g->m90A_flags & 4)) {
        v += 1;
    }
    v -= (g->mC4_moveState & 1) ? 6 : 8;
    g->mB6_gauge = v < 0 ? 0 : v;
}

/* 2.3: the HP an overheat costs, for the heat over the cap: 37.5% of it in
 * eighths, plus one when bit 2 of 3 x over is set (PW's "rounded up"; the
 * release: over / 20). */
s32 pcPwArenaOverheatCost(s32 over) {
    return ((3 * over) >> 6) + (((3 * over) >> 2) & 1);
}

/* 2.7: a projectile hits g (after the release's glow 0xFF and cue 0x20); the
 * damage it deals. On a downed Gear: its damage whole, as a front hit, with
 * no sound. From behind (the release: double): 150%, and guarding halves it
 * as it halves a front hit. *type 3 for a back hit, as in the release. */
s32 pcPwArenaProjectileHit(BattlingGear* g, BattlingProjectile* h, VECTOR* hit, s32* type) {
    s32 t;

    if (g->mC4_moveState == 4) {
        return (u16)h->m3C_damage;
    }
    t = (s16)h->m3C_damage;
    if ((u32)(((ratan2(h->m20_velocity.vx, h->m20_velocity.vz) - g->m54_rotY) & 0xFFF) - 0x601) < 0x3FF) {
        t += t >> 1;
        *type = 3;
    }
    if (g->mD0_status.flags & 4) {
        playBattlingGearHitSound(g, 15, hit, 1);
        t /= 2;
        g->m918_glow = 0x80;
    } else {
        playBattlingGearHitSound(g, 12, hit, 1);
    }
    return t;
}

/* 2.8, 2.10: a melee hit lands on g. PW marks it for the hit-count limit
 * (any melee hit, guarded or not). On a downed Gear the hit deals 80%,
 * written back into the attacker's shape as PW does, and the Gear cannot
 * guard it: 1, take the unguarded path. */
s32 pcPwArenaMeleeHit(BattlingGear* g, BattlingGearShape* s) {
    if (!basic) {
        return 0;
    }
    g->mEC_pwMeleeHit = 1;
    if (g->mC4_moveState != 4) {
        return 0;
    }
    s->m44_hit.b.m47_damage = s->m44_hit.b.m47_damage * 4 / 5;
    return 1;
}

/* 2.9: after a melee hit's stun is added, the hit-count timer is the Gear's
 * stun (the release: the hit's damage). */
void pcPwArenaMeleeTimer(BattlingGear* g) {
    if (basic) {
        g->mC8_comboTimer = (s16)g->mE8_stun;
    }
}

/* 2.10, 2.11: reactBattlingGearToHit after the hit's angle; the pad's rumble.
 * The combo-stun limit is the attacker's (its def's 0x1F): over it a popup
 * knocks down instead, and a plain hit knocks down and starts the hit count
 * again. Under it, the hit count knocks down at 5 when a melee hit landed
 * since the last count was tested (the mark carries over until a hit reaches
 * the test, as PW ships it), else at 4. */
s32 pcPwArenaReact(BattlingGear* g, s32 angle) {
    s32 over;
    s32 limit;
    s32 k;

    over = g->m916_stagger >= DEF_BYTE(g->mD8_opponent->m1600_def, DEF_STUN_LIMIT);
    k = 1;
    switch ((g->m100_hitType - 1) & 7) {
    case 2:
        if (!over) {
            g->m4C_animation = 6;
            g->m4E_lastAnimation = 0xFF;
            g->mD0_status.flags |= 0x1000;
            pushBattlingGearKnockback(g, angle, 12, 100);
            return 4;
        }
        /* fall through: knocked down as a back hit is */
    case 3:
        knockBattlingGearDown(g, angle, 11, 0x80);
        return 4;
    case 1:
        k = 0;
        break;
    }
    if (!over) {
        limit = g->mEC_pwMeleeHit ? 5 : 4;
        g->mEC_pwMeleeHit = 0;
        if ((u8)g->mF0_comboHits < limit) {
            pushBattlingGearKnockback(g, angle, 10, k ? 0x1E : 0);
            return 4;
        }
    }
    knockBattlingGearDown(g, angle, 10, 0xA0); /* the combo stun with it (knockBattlingGearDown) */
    g->mE8_stun = 0;
    g->mF0_comboHits = 0;
    return 15;
}

/* 2.12: the COM keeps its heat to half an Ether shot short of the cap (the
 * release: a whole one) and fires with 0x300 room (the release: 0x200). */
s32 pcPwArenaAiGaugeLimit(BattlingGear* gear) {
    return 0x1000 - (gear->mBE_gaugeCost >> 1);
}

s32 pcPwArenaAiGaugeMargin(void) {
    return basic ? 0x300 : 0x200;
}

/* 2.12: the COM's shorter waits: before its next action (the release: 30 per
 * level below 2, plus 90) and after an attack (20 per level). The attack's
 * roll is the caller's rand(), as in the release. */
void pcPwArenaAiWait(BattlingAiState* ai) {
    ai->m4_timer = (2 - ai->mF_comLevel) * 5 + 25;
}

void pcPwArenaAiAttack(BattlingAiState* st, s32 roll) {
    st->m4_timer = (2 - st->mF_comLevel) * 10 + roll;
}

/* 2.14: the round's end. */
const char* pcPwArenaKoBanner(void) {
    return "KNOCKOUT!!";
}
