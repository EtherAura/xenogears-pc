/* The bosses of a gauntlet at the party's level (boss_level.h): the numbers.
 * Whole numbers only, so that every machine has the same boss. */
#include "boss_level.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "gameplay.h"
#include "menu/menu.h"

enum { PERCENT = 10000 };                /* 100%, as gameplay.c multiplies a percent by a percent */
enum { FOOT_HP = 999, BLOW = 9999 };     /* the most HP of a character, and the most that one blow takes */
enum { MOST = 9999999 };                 /* no number of a fighter is larger */
enum { BILLY = 4, CHU_CHU = 7, GROWN_EMERALDA = 10 };

typedef struct {
    int original, modified; /* as the script knows it, and as the battle has it */
} Number;

/* What an enemy's numbers become, for what its script sets later. */
typedef struct {
    int on, gear;           /* gear: on the Gears' side of the damage formulas */
    int hp, defence, etherDefence; /* in PERCENT */
    int weapon, amp;
    Number output, multiplier, hit, evade;
} Slot;

static PcBossMatch match;
static Slot slots[8];

static int within(int64_t value, int low, int high) {
    return value < low ? low : value > high ? high : (int)value;
}

/* a / b, a half rounded up (a is never negative). */
static int64_t nearest(int64_t a, int64_t b) {
    if (b < 1) b = 1;
    return (2 * a + b) / (2 * b);
}

/* ---- a fighter ---- */

static int gearWeapon(const XgHeroTables* t, int id) {
    return id < XG_HERO_GEAR_WEAPONS ? t->gearWeapons[id][offsetof(MenuGearWeapon, mE_power)] : 0;
}

static int twoWeapons(int gear) {
    return gear == 5 || gear == 13;
}

int pcBossGear(GameStateGear* out, const XgHeroTables* t, int gear, const uint8_t parts[XG_PARTY_GEAR_EQUIP]) {
    MenuGearFrame frame;
    MenuGearEngine engine;
    MenuGearArmor armor;
    if (gear < 0 || gear >= XG_HERO_GEARS) return 0;
    memcpy(out, t->game + offsetof(GameState, m978_gears) + (size_t)gear * sizeof *out, sizeof *out);
    memcpy(out, parts, XG_PARTY_GEAR_EQUIP);
    if (out->m2_frame >= XG_HERO_FRAMES || out->m3_engine >= XG_HERO_ENGINES || out->m8_armor >= XG_HERO_ARMORS) return 0;
    memcpy(&frame, t->frames[out->m2_frame], sizeof frame);
    memcpy(&engine, t->engines[out->m3_engine], sizeof engine);
    memcpy(&armor, t->armors[out->m8_armor], sizeof armor);
    out->m64_maxHp = frame.m4_hp;
    out->m9E_etherAmp = frame.m15_etherAmp;
    out->m3C_engineOutput = engine.mC_output;
    out->m70_defence = armor.m8_defence;
    out->m72_etherDefence = armor.mA_etherDefence;
    out->m40_accessoryDefence = out->m42_accessoryEtherDefence = 0;
    out->m54_accessoryEtherAmp = out->m55_accessoryBonuses[1] = 0;
    for (int i = 0; i < 3; i++) {
        MenuGearAccessory part;
        if (out->m9_accessorySlots[i] >= XG_HERO_GEAR_PARTS) return 0;
        memcpy(&part, t->gearParts[out->m9_accessorySlots[i]], sizeof part);
        out->m40_accessoryDefence += part.mD_defence;
        out->m42_accessoryEtherDefence += part.mE_etherDefence;
        out->m54_accessoryEtherAmp += part.m1B_etherAmp;
        if (part.m15_type == 9 || part.m15_type == 10) out->m55_accessoryBonuses[1] += (u8)part.m16_value;
    }
    out->m12_slots[0].m0_weaponPower = gearWeapon(t, twoWeapons(gear) ? out->m4_slotItem[0] : out->mC_weapon[0]);
    out->m12_slots[2].m0_weaponPower = twoWeapons(gear) ? gearWeapon(t, out->m4_slotItem[3]) : 0;
    return 1;
}

/* The attack behind one blow on foot, before the defence is taken off: 0 for an ether. */
static int blowOnFoot(const GameStateCharacter* c, const sBattle800CDD40Sub* row, int attack) {
    int weapons = 0;
    if (row->mA_attackFlags & 0x100) return 0;
    for (int i = 0; i < 4; i++) {
        if (row->m10_weaponMask & (0x80 >> i)) weapons += c->m4_weaponSlots[i].m0_weaponPower;
    }
    if (row->mA_attackFlags & 0x20) attack = 0; /* its weapons alone */
    if (row->m1A_attackFormula != 2) return attack + weapons;
    if (c->m56_battleCommandLoadout == BILLY) weapons = weapons * 6 / 10;
    return (attack + weapons) * row->m11_power / 20;
}

/* The grown Emeralda does a fifth more with everything (computeBattleDamageSub1). */
static int powerOf(int id, int value) {
    return id == GROWN_EMERALDA ? value + value / 5 : value;
}

int pcBossFighter(PcBossFighter* out, const GameStateCharacter* c, const GameStateSize20* moves,
                  const GameStateGear* gear, const PcBossAttacks* attacks) {
    enum { STRONG_HIT = 6, DEATHBLOWS = 7, GEAR_DEATHBLOWS = 3 }; /* rows; 0 is the weak hit */
    int id = c->m56_battleCommandLoadout;
    if (id >= 11) return 0;
    memset(out, 0, sizeof *out);
    int attack = c->m58_attack + c->m28_attackBonus;
    int hp = within(c->m4E_MaxHP + c->m4E_MaxHP * c->m30_maxHpBonus / 20, 1, FOOT_HP);
    int learned = moves->m0_unlockedAbilitiesBitField[gear ? 2 : 0];
    out->hit = c->m5E_hitPercentage + c->m2E_hitBonus;
    out->evade = c->m5F_evadePercentage + c->m2F_evadeBonus;
    if (c->m32_accessoryFlags & 0x100) {
        out->hit += out->hit / 4;
        out->evade += out->evade / 4;
    }
    out->ether = powerOf(id, c->m5B_ether + c->m2B_etherBonus);
    out->etherGuard = c->m5C_etherDefence + c->m2C_etherDefenceBonus;
    if (gear == NULL) {
        const sBattle800CDD40Sub* rows = attacks->foot[id];
        int best = 0, second = 0;
        out->hp = hp;
        out->guard = c->m2D_accessoryDefence + c->m59_defence + c->m29_defenceBonus;
        out->plain = within(powerOf(id, blowOnFoot(c, &rows[STRONG_HIT], attack)), 1, MOST);
        for (int i = 0; DEATHBLOWS + i < PC_BOSS_FOOT_ROWS; i++) {
            const sBattle800CDD40Sub* row = &rows[DEATHBLOWS + i];
            int blow = (learned & (0x8000 >> i)) && row->m11_power ? powerOf(id, blowOnFoot(c, row, attack)) : 0;
            if (blow > best) {
                second = best;
                best = blow;
            } else if (blow > second) {
                second = blow;
            }
        }
        out->blow = second ? (best + second) / 2 : best; /* nobody has the strongest one every turn */
        if (moves->m17_energyPerTurn > 3) out->chip = (moves->m17_energyPerTurn - 3) * rows[0].m11_power;
        out->ether *= 4;
        return 1;
    }
    int output = gear->m3C_engineOutput, weapon = gear->m12_slots[0].m0_weaponPower;
    if (twoWeapons(c->mA0_gearNum)) weapon = (weapon + gear->m12_slots[2].m0_weaponPower) * 6 / 10;
    out->hp = within(gear->m64_maxHp, 1, MOST);
    out->guard = gear->m70_defence + gear->m40_accessoryDefence;
    out->gearEtherGuard = gear->m72_etherDefence + gear->m42_accessoryEtherDefence;
    if (id == CHU_CHU) { /* she grows (initPartyBattleStats) */
        out->hp = hp * 50;
        output = attack;
        out->guard = (c->m59_defence + c->m29_defenceBonus) * 12;
        out->gearEtherGuard = out->etherGuard * 6;
    }
    int strength = output * (gear->m74_baseAttackMultiplier + gear->m55_accessoryBonuses[1]) + weapon;
    out->plain = within(powerOf(id, strength), 1, MOST);
    int power = 0;
    for (int i = GEAR_DEATHBLOWS; i < PC_BOSS_GEAR_ROWS; i++) {
        int one = attacks->gear[c->mA0_gearNum % XG_HERO_GEARS][i].m11_power;
        if ((learned & (0x8000 >> i)) && one > power) power = one;
    }
    out->blow = out->plain * power / 20;
    out->chip = power ? 25 : 20;
    int amp = gear->m9E_etherAmp + gear->m54_accessoryEtherAmp;
    out->ether *= amp ? amp : 4;
    return 1;
}

/* ---- two parties ---- */

static PcBossFighter sum(const PcBossFighter* party) {
    PcBossFighter all = {0};
    for (int k = 0; k < match.count; k++) {
        all.plain += party[k].plain;
        all.ether += party[k].ether;
        all.hit += party[k].hit;
        all.evade += party[k].evade;
    }
    return all;
}

/* What a party takes off a boss in a turn of each, in 20ths by the average of the dice: the hits and a deathblow, or an
 * ether where that does more (some bosses' defence lets no hit through). */
static int64_t turns(const PcBossFighter* party, int defence, int etherDefence) {
    int64_t all = 0;
    for (int k = 0; k < match.count; k++) {
        const PcBossFighter* f = &party[k];
        int64_t plain = within(4 * (int64_t)f->plain - 3 * (int64_t)defence, 0, BLOW);
        int64_t blow = within(4 * (int64_t)f->blow - 3 * (int64_t)defence, 0, BLOW);
        int64_t turn = f->chip * plain + 20 * (blow > plain ? blow : plain);
        int64_t ether = 20 * (int64_t)within((5 * (int64_t)f->ether - 16 * (int64_t)etherDefence) / 4, 0, BLOW);
        if (ether > turn) turn = ether;
        all += turn > 20 ? turn : 20; /* a hit takes 1 at least */
    }
    return all;
}

enum { GUARD, ETHER_GUARD, GEAR_ETHER_GUARD };
static int guardOf(const PcBossFighter* f, int kind) {
    if (kind == GUARD) return f->guard;
    return f->etherGuard + (kind == GEAR_ETHER_GUARD ? f->gearEtherGuard : 0);
}

/* What a blow takes off every member, a * attack - d * guard of each, as shares of their HP (one is 2^24): the boss hits one
 * of them at a time, and their HP may be far apart. */
static int64_t shares(const PcBossFighter* party, int64_t attack, int a, int d, int kind) {
    int64_t all = 0;
    for (int k = 0; k < match.count; k++) {
        int64_t one = a * attack - d * (int64_t)guardOf(&party[k], kind);
        if (one > 0) all += (one << 24) / within(party[k].hp, 1, MOST);
    }
    return all;
}

/* The attack that takes as large a share of a member's HP now, on average, as this one did then. */
static int like(int64_t was, int a, int d, int kind) {
    int attack = within(was, 0, MOST);
    int64_t want = shares(match.then, attack, a, d, kind);
    if (want == 0) { /* it did not get through: as far below their guard as it was */
        int64_t then = 0, now = 0;
        for (int k = 0; k < match.count; k++) {
            then += guardOf(&match.then[k], kind);
            now += guardOf(&match.now[k], kind);
        }
        return within(nearest((int64_t)attack * within(now, 1, INT32_MAX), then), 0, MOST);
    }
    int low = 0, high = MOST;
    while (low < high) {
        int middle = (low + high) / 2;
        if (shares(match.now, middle, a, d, kind) >= want) high = middle;
        else low = middle + 1;
    }
    /* the nearer of the two about it, but never one that does not get through any more */
    int64_t less = low > 0 ? shares(match.now, low - 1, a, d, kind) : 0;
    return less > 0 && want - less < shares(match.now, low, a, d, kind) - want ? low - 1 : low;
}

/* ---- the boss ---- */

static int percent(int64_t now, int64_t then) {
    return then > 0 ? within(nearest(now * PERCENT, then), 1, INT32_MAX) : PERCENT;
}

static int part(int value, int percent) {
    return value <= 0 ? value : within(nearest((int64_t)value * percent, PERCENT), 1, INT32_MAX);
}

static int attackAt(int attack, int weapon) {
    return within((int64_t)like((int64_t)attack + weapon, 4, 3, GUARD) - weapon, 1, MOST);
}

static int etherAt(const Slot* s, int ether) {
    if (!s->gear) return within(like(ether, 5, 4, ETHER_GUARD), 1, MOST);
    /* a Gear's ether hits with ether * amp / 4 */
    return within(nearest(like((int64_t)ether * s->amp, 5, 16, GEAR_ETHER_GUARD), s->amp), 1, MOST);
}

/* A Gear's attack is its output times its multiplier, two bytes. The multiplier takes the change as far as it leaves
 * room for the difficulty (Hard with 400% is six times), the output the rest. */
static void fitGearAttack(Slot* s, int output, int multiplier) {
    s->output = (Number){output, output};
    s->multiplier = (Number){multiplier, multiplier};
    if (!s->gear || output == 0 || multiplier == 0) return;
    int most = multiplier > 255 / 6 ? multiplier : 255 / 6;
    int want = attackAt(output * multiplier, s->weapon);
    int times = within(nearest(want, output), 1, INT32_MAX);
    if (times <= most) {
        output = within(nearest(want, times), 1, 255);
    } else {
        output = within((want + most - 1) / most, 1, 255);
        times = within(nearest(want, output), 1, most);
    }
    s->output.modified = output;
    s->multiplier.modified = times;
}

/* The chance to hit is the attacker's hit less the target's evade: the boss's number moves by as much as the party's. */
static int moved(int value, int now, int then) {
    return within(value + nearest(now, match.count) - nearest(then, match.count), 0, 255);
}

static Slot* slotAt(int slot) {
    return slot >= 3 && slot < 3 + (int)(sizeof slots / sizeof *slots) ? &slots[slot - 3] : NULL;
}

void pcBossLevelSet(const PcBossMatch* now) {
    memset(&match, 0, sizeof match);
    memset(slots, 0, sizeof slots);
    if (now != NULL) match = *now;
}

void pcBossLevelLoaded(void* entity, int slot) {
    sBattleEntity* e = entity;
    GameStateCharacter* c = &e->m0_base;
    GameStateGear* g = &e->mA4_gear;
    Slot* s = slotAt(slot);
    if (s == NULL || match.count == 0) return;
    PcBossFighter then = sum(match.then), now = sum(match.now);
    memset(s, 0, sizeof *s);
    s->on = 1;
    s->gear = (e->m15A_flags & 0x80) != 0;
    s->weapon = s->gear ? g->m12_slots[0].m0_weaponPower : c->m4_weaponSlots[0].m0_weaponPower;
    s->amp = g->m9E_etherAmp ? g->m9E_etherAmp : 4;
    s->defence = percent(now.plain, then.plain);
    s->etherDefence = percent(now.ether, then.ether);
    /* as they are then: each full at its field's limit */
    int defence = s->gear ? g->m70_defence : c->m59_defence, armor = s->gear ? 0 : c->m2D_accessoryDefence;
    int own = c->m5C_etherDefence, gear = s->gear ? g->m72_etherDefence : 0;
    int raised = within(part(defence, s->defence), 0, s->gear ? 0xFFFF : 0xFF), raisedArmor = within(part(armor, s->defence), 0, 0xFF);
    int raisedEther = within(part(own, s->etherDefence), 0, 0xFF) + within(part(gear, s->etherDefence), 0, 0xFFFF);
    s->hp = percent(turns(match.now, raised + raisedArmor, raisedEther), turns(match.then, defence + armor, own + gear));
    fitGearAttack(s, g->m3C_engineOutput, g->m3F_attackMultiplier);
    s->hit = (Number){c->m5E_hitPercentage, moved(c->m5E_hitPercentage, now.evade, then.evade)};
    s->evade = (Number){c->m5F_evadePercentage, moved(c->m5F_evadePercentage, now.hit, then.hit)};
    fprintf(stderr, "gauntlet: enemy %d at the party's level: HP %d%%, defences %d%% and %d%%, attack %d to %d, ether %d to %d, "
                    "hit %d to %d, evade %d to %d\n", slot, s->hp / 100, s->defence / 100, s->etherDefence / 100,
            s->gear ? s->output.original * s->multiplier.original : c->m58_attack,
            s->gear ? s->output.modified * s->multiplier.modified
                    : pcBossLevelValue(slot, GAMEPLAY_ENEMY_ATTACK, 0, c->m58_attack),
            c->m5B_ether, pcBossLevelValue(slot, GAMEPLAY_ENEMY_ETHER, 0, c->m5B_ether), s->hit.original,
            s->hit.modified, s->evade.original, s->evade.modified);
    if (!s->gear) c->m2D_accessoryDefence = raisedArmor;
    g->m3C_engineOutput = s->output.modified;
    c->m5E_hitPercentage = s->hit.modified;
    c->m5F_evadePercentage = s->evade.modified;
}

void pcBossLevelCopied(int dest, int source) {
    Slot *to = slotAt(dest), *from = slotAt(source);
    if (to != NULL && from != NULL) *to = *from;
}

int pcBossLevelOn(int slot) {
    const Slot* s = slotAt(slot);
    return s != NULL && s->on;
}

int pcBossLevelValue(int slot, int stat, int gear, int value) {
    const Slot* s = slotAt(slot);
    if (s == NULL || !s->on || value <= 0) return value;
    switch (stat) {
    case GAMEPLAY_ENEMY_HP:
        return part(value, s->hp);
    case GAMEPLAY_ENEMY_DEFENCE:
        return part(value, s->defence);
    case GAMEPLAY_ENEMY_ETHER_DEFENCE:
        return part(value, s->etherDefence);
    case GAMEPLAY_ENEMY_ETHER:
        return etherAt(s, value);
    case GAMEPLAY_ENEMY_ATTACK:
        if (gear) return within(nearest((int64_t)value * s->multiplier.modified, s->multiplier.original), 1, INT32_MAX);
        return s->gear ? value : attackAt(value, s->weapon);
    }
    return value;
}

/* The byte fields of an enemy's script that the difficulty has no part in (b_80079674.c). */
int pcBossLevelScript(int slot, int field, int* value, int read) {
    enum { OUTPUT = 2, HIT = 11, EVADE = 12 };
    Slot* s = slotAt(slot);
    if (s == NULL || !s->on || (field != OUTPUT && field != HIT && field != EVADE)) return 0;
    PcBossFighter then = sum(match.then), now = sum(match.now);
    Number* n = field == OUTPUT ? &s->output : field == HIT ? &s->hit : &s->evade;
    int partyThen = field == HIT ? then.evade : then.hit, partyNow = field == HIT ? now.evade : now.hit;
    if (read) {
        if (*value == n->modified) *value = n->original;
        else if (field == OUTPUT) *value = within(nearest((int64_t)*value * n->original, n->modified), 0, 255);
        else *value = moved(*value, partyThen, partyNow);
        return 1;
    }
    n->original = *value;
    if (field != OUTPUT) {
        *value = moved(*value, partyNow, partyThen);
    } else if (s->gear && *value > 0 && s->multiplier.original > 0) {
        int want = attackAt(*value * s->multiplier.original, s->weapon);
        *value = within(nearest(want, s->multiplier.modified), 1, 255);
    }
    n->modified = *value;
    return 1;
}

/* ---- save states (savestate.h) ---- */

/* The fight's match and what came of it: the script goes on by them after a load. A state from before this setting
 * leaves both at zero, the bosses as they are. */
void bossLevelStateIo(XgState* s) {
    XG_STATE_VAR(s, match);
    XG_STATE_VAR(s, slots);
    if (XG_STATE_LEFT(s)) return;
    XG_STATE_RANGE(s, match.count, 0, XG_PARTY_MEMBERS);
    for (int k = 0; k < XG_PARTY_MEMBERS; k++) {
        int* numbers[2] = {(int*)&match.then[k], (int*)&match.now[k]};
        for (size_t i = 0; i < sizeof *match.then / sizeof(int); i++) {
            XG_STATE_RANGE(s, numbers[0][i], 0, MOST);
            XG_STATE_RANGE(s, numbers[1][i], 0, MOST);
        }
    }
    for (size_t i = 0; i < sizeof slots / sizeof *slots; i++) {
        XG_STATE_RANGE(s, slots[i].hp, 0, INT32_MAX);
        XG_STATE_RANGE(s, slots[i].defence, 0, INT32_MAX);
        XG_STATE_RANGE(s, slots[i].etherDefence, 0, INT32_MAX);
        XG_STATE_RANGE(s, slots[i].weapon, 0, 255);
        XG_STATE_RANGE(s, slots[i].amp, 0, 255);
        Number* numbers[4] = {&slots[i].output, &slots[i].multiplier, &slots[i].hit, &slots[i].evade};
        for (int k = 0; k < 4; k++) {
            XG_STATE_RANGE(s, numbers[k]->original, 0, 255);
            XG_STATE_RANGE(s, numbers[k]->modified, 0, 255);
        }
    }
}
