/*
 * The computer can play a side of a versus battle, the party of an Auto
 * boss gauntlet (include/pc_arena.h) or individual places in the story
 * party in random battles (include/pc_partylead.h).
 *
 * An enemy on a COM side takes its turn as the game's enemies do: its own
 * script (versus.c pcVersusMonsterTurn leaves the turn to the game, or with
 * shown turns picks what the script picks and chooses it in view). This
 * file is the other kind of fighter, the party's: player 1's party, a mirror
 * match's copy, a saved party, a saved character of a mixed team. The game
 * has no AI for those but the confused turn (performAutoPartyMemberTurn: a
 * random hit, now and then a random Ether, at anyone), so this is the
 * port's own, in two parts.
 *
 * In versus and Auto the plan is made when the fighter's command loop
 * starts, from the battle's own numbers and the game's rand() (so two
 * games of a session plan the same). The COM takes the first option that
 * applies at its level (Easy, Normal, Hard).
 *   - on foot (Normal, Hard): revive a fallen ally, or heal one who is low,
 *     with an Ether it has learned and can pay for, else with an item of its
 *     side's inventory (the smallest that restores what is missing); call
 *     its Gear where the ring offers it; spend stored AP on the Combo
 *     command when they pay for a learned Deathblow twice over (Normal half
 *     the time);
 *   - on foot (every level): now and then an attack Ether; else attack: the
 *     costliest learned Deathblow its AP reach (its input string, then the
 *     finisher; Easy only sometimes), else hits until the AP are spent, at
 *     the opponent with the least HP (Easy: anyone);
 *   - in a Gear (Normal, Hard): the Special that repairs the Gear when its
 *     HP are low; a healing Ether for a Gear of its side that is low; the
 *     Booster while it is off and the fuel is plentiful, and now and then an
 *     attack Special that leaves two fifths of the fuel (both Hard);
 *   - in a Gear (every level): now and then an attack Ether; else the
 *     strongest attack its fuel pays for, opened with a weaker one where the
 *     attack level then lets a Deathblow follow (at the infinity level, the
 *     strongest learned infinity Deathblow); Charge when the fuel pays for
 *     none.
 *
 * A story party member acts at once, with the selection hidden. It aims
 * at the first enemy with the least HP. On foot it spends its AP on the
 * strongest plain hits it can afford. In a Gear it makes one attack at the
 * lowest fuel cost. Otherwise it defends or charges. It spends no EP or
 * items. The choice draws no random number so that deciding for the player
 * leaves the game's random sequence alone.
 *
 * The turn itself is the player's own (setupTurnRenderLoop; mirror.c's
 * turnLoop): the COM presses the battle's buttons. battleHandleInput asks
 * here for the frame's button while a COM's command loop runs (the pads then
 * count for nothing but Start), and each press is the next step towards the
 * plan from where the menus are now: the ring's command, the list's row,
 * the target under the cursor (the cursor's own moves, found by a search
 * over selectNewSlotByDirection), the attack buttons. So every action is
 * resolved by the code that resolves a player's, Deathblows and all, and a
 * session's two games stay together: the presses depend on the game's memory
 * alone.
 *
 * The ring is pressed only towards a command and confirmed only on that
 * command's own menu, so nothing else on it is ever chosen: not Escape (a
 * versus battle's forfeit), and not the top of a Gear's ring where a versus
 * battle with Allow dismounting puts the dismount (the Special is then not
 * planned at all).
 *
 * Shown or not (the setting): shown, the presses come at a player's pace with
 * the menus' sounds, and the ring, the lists and the cursor are drawn as for
 * a player; not shown, they come as fast as the menus take them and the
 * selection is not drawn (versus.c pcVersusPrivateSelection, which hides a
 * player's selection from the other online: the ring, the windows, the
 * cursor and their sounds), so the fighter simply acts, as a confused one
 * does.
 *
 * A plan that does not get anywhere (a menu this file does not know, a
 * command the battle refuses) is given up: cancel back to the ring, then
 * Defend (a Gear: Charge). A story turn that still stalls goes back to
 * the player for the rest of that turn.
 *
 * On loading a story battle with new assignments, the computer can take
 * over at the ring. The player finishes any selection already under way.
 */
#include "common.h"
#include "psyq.h"
#include "main/game_state.h"
#include "battle/battle.h"
#include "pc_arena.h"
#include "pc_host.h"
#include "pc_partylead.h"

u8 selectNewSlotByDirection(u8 inputSlot, u8 direction);
u16 bitmaskCharacterCheck(u16 mask, u8 i);
u16 bitmaskCharacterCheckReverse(u16 a, u8 b);
u16 characterIdToTargetBitmask(u8 i);
s32 isGearComboAttackAvailable(s32 cmd, u8 entity);
extern u8 targetsPerPriority[12];
extern u8 abilitySelectedTarget;
extern u16 abilityTargetBitmask;
extern u8 battleMenuScrollRequest;
extern u8* deathblowInputSequences[13];  /* each 7 inputs before the finisher: 0 Cross, 2 Triangle, 3 Square, 0xFF none */
extern u8* deathblowAbilityIdsByLoadout[]; /* per command loadout: each sequence's ability bit */
extern BattleBss_800D2C0A D_800D2C0A;    /* the Gear turn: fuel costs, the attack level */
extern u8 gearDeathblowAbilityIds[];     /* by the first attack's AP * 3 + the next attack's AP - 1: its ability bit */
extern u16 party1C_InitialValues[16];    /* each ring command's bit of m7A_commandEnabledBF */
extern u8 battlePartyCharacterIds[];     /* main: party slot -> character (the Combo list's, src/battle/b_8008B478.c) */

/* the battle's buttons (battleInputButton) */
#define B_RIGHT 0
#define B_DOWN 1
#define B_LEFT 2
#define B_UP 3
#define B_CROSS 4    /* confirm; an attack of 3 AP */
#define B_CANCEL 5
#define B_TRIANGLE 6 /* an attack of 1 AP */
#define B_SQUARE 7   /* an attack of 2 AP */
#define B_NONE 8
#define B_OVER 0xFF  /* the battle or the turn ended */
#define B_PAUSE 0xE

/* the ring's menus (battleVar2->m2DD_currentActiveBattleMenu) */
#define M_ATTACK 1
#define M_ITEM 2
#define M_DEFEND 3
#define M_CHI 4
#define M_TARGET 5        /* the attack: its target, then its hits (100 while a hit plays) */
#define M_COMBO 7
#define M_CALL_GEAR 10
#define M_GEAR_ATTACK 0x10
#define M_GEAR_CHARGE 0x12
#define M_GEAR_CHI 0x13
#define M_GEAR_BOOSTER 0x15
#define M_GEAR_SPECIAL 0x18 /* (the dismount where pcVersusPartyCanExitGear) */
#define M_GEAR_TARGET 0x19 /* (0x65 while a hit plays) */

/* battleVar2->m0_entityMenus[e].m1C_isCommandEnabled[i]: 0 when the command can be chosen */
#define CAN(e, i) (battleVar2->m0_entityMenus[e].m1C_isCommandEnabled[i] == 0)
#define C_TRIANGLE 0
#define C_SQUARE 1
#define C_CROSS 2
#define C_GEAR_SPECIAL 4
#define C_COMBO 5
#define C_GEAR_CHI 6
#define C_CALL_GEAR 7
#define C_ATTACK 9
#define C_CHI 10
#define C_ITEM 11
#define C_GEAR_BOOSTER 13

/* battleVar1->mB7_openMenuType: the list that is up (0 while its target is chosen) */
#define OPEN_CHI 1
#define OPEN_ITEM 2
#define OPEN_COMBO 3
#define OPEN_SPECIAL 4

#define ETHERS 16
#define FOOT_ETHER 0x16   /* a member's Ethers in its command rows (useAbility), */
#define GEAR_ETHER 0x15   /* a Gear's in its own, */
#define GEAR_SPECIAL 37   /* and its four Specials (useGearSpecial) */
#define FOOT_DEATHBLOW 7  /* the Combo list's Deathblows 0..6 (drawCircleMenuComboSelect) */
#define F_GROUP 0x000F    /* a row's m0_flags: more than one target */
#define F_ENEMIES 0x1000  /* the other side's */
#define F_SELF 0x4000
#define F_FALLEN 0x8000   /* the fallen */
#define EFFECT_DAMAGE 0   /* m16_effectType, on foot (startBattleAttackAnimationVar8) and in a Gear */
#define EFFECT_HEAL 1
#define EFFECT_REVIVE 6
#define GEAR_EFFECT_FRAME 3 /* a Gear's (startGearAttackAnimationVar8): HP by its frame's repair level, */
#define GEAR_EFFECT_REPAIR 4 /* HP by the row's power, */
#define GEAR_EFFECT_HEAL 10  /* HP by the pilot's Ether */
#define DOWN 0xC000       /* m7C_statusFlags[0]: down */
#define FALLEN 0x8000
#define BOOSTED 0x8000    /* a Gear's m80_statusFlags2: the Booster is on */

/* the items (battleEffectBF: the side's inventory as the item list shows it) */
#define ITEM_SLOTS 0x30
#define ITEM_RECORDS 35
#define ITEM_HEAL 0x8000   /* sBattleItemData's flags (applyBattleItemToEntity): HP, its power x 50; */
#define ITEM_REVIVE 0x0100 /* up again, at its power tenths of the HP */

enum { PLAN_ATTACK, PLAN_ETHER, PLAN_ITEM, PLAN_SPECIAL, PLAN_COMBO, PLAN_CALL_GEAR, PLAN_BOOSTER, PLAN_DEFEND };
enum { KIND_NONE, KIND_DAMAGE, KIND_HEAL, KIND_REVIVE };
enum { LEVEL_EASY, LEVEL_NORMAL, LEVEL_HARD };

#define PACE_FIRST 40 /* shown turns, in vblanks: before the first press, */
#define PACE_MOVE 18  /* after a move of the ring or a cursor, */
#define PACE_PRESS 30 /* after a confirm, an attack button or a cancel, */
#define PACE_READ 45  /* and once a list is up, to read it */
#define WATCHDOG 1800 /* the game's frames a plan may take before its action is under way */
#define RING_TRIES 12 /* moves of the ring towards a command (or confirms on it) before the plan is given up */
#define RING_HOLD 24  /* frames a confirm on the ring is given to take effect */

static struct {
    u8 on;      /* a COM's command loop runs */
    u8 entity;
    u8 level;
    u8 show;
    u8 planned;
    u8 plan;
    u8 phase;     /* a list's plan: 0 the ring, 1 the list, 2 its target, 3 confirmed */
    u8 target;    /* 0xFF: chosen where the menu lists its targets */
    u8 targeted;
    u8 support;   /* the target is one of its own side (a heal), else of the other */
    u8 ringMenu;  /* a list's plan: its command on the ring, */
    u8 ringMove;  /* the direction towards it, */
    u8 open;      /* its list (OPEN_*), */
    u8 columns;   /* the list's columns, */
    u8 slot;      /* the choice's place in it, */
    u8 count;     /* PLAN_COMBO: how many times it is taken, */
    u8 cursor;    /* and where the Combo list's cursor is */
    u16 flags;    /* the choice's target flags */
    u8 moves;     /* list moves made */
    u8 presses[8]; /* PLAN_ATTACK: the attack buttons */
    u8 pressCount;
    u8 pressAt;
    u8 strung;
    u8 pending;   /* an attack button was pressed and its AP are not yet seen spent */
    u8 apBefore;  /* the AP left when it was pressed */
    s16 retry;    /* frames it has gone unanswered */
    u8 read;      /* the list has been up for a while (shown turns) */
    u8 tries;     /* moves of the ring made, */
    u8 confirms;  /* and confirms on it */
    u8 held;      /* the ring's menu a confirm waits on (0 none) */
    u8 bail;      /* 1 cancelling out of a plan given up, 2 defending instead, 3 player's turn until it ends */
    s16 grace;    /* frames waited for a list to open */
    s16 wait;     /* frames before the next press */
    s16 idle;     /* frames since the plan began (story party: every input request since the turn began) */
} T;

/* ---- who ---- */

static int sideOf(int entity) {
    return pcArenaRosterSide(entity);
}

static int comEntity(int entity) {
    if (pcVersusSession() == PC_VERSUS_IN) {
        return pcComSide(sideOf(entity));
    }
    return entity < 3 && (pcComSide(0) || pcPartyLead(entity) == PC_LEAD_COMPUTER);
}

/* A saved turn can resume with a different assignment. The Auto gauntlet
 * owns the whole party and follows the same rules as a versus side. */
static int storyTurn(void) {
    return pcVersusSession() != PC_VERSUS_IN && !pcComSide(0);
}

int pcComTurnOn(void) {
    /* battleHandleInput filters the pads before asking for the COM's button. */
    return T.on && (!storyTurn() || pcPartyLead(T.entity) == PC_LEAD_COMPUTER);
}

/* versus.c pcVersusPrivateSelection: a COM's selection that is not shown. */
int pcComTurnHidden(void) {
    return pcComTurnOn() && !T.show;
}

/* setupTurnRenderLoop and mirror.c's turnLoop, as the command loop's turn begins. */
void pcComTurnBegin(int entity) {
    __builtin_memset(&T, 0, sizeof T);
    if (entity < 0 || entity > 10 || !comEntity(entity)) {
        return;
    }
    T.on = 1;
    T.entity = (u8)entity;
    if (storyTurn()) {
        T.level = LEVEL_HARD; /* first weakest target, no random hits */
        T.show = 0;
    } else {
        T.level = (u8)pcComLevel();
        T.show = pcComShow() != 0;
    }
    T.wait = T.show ? PACE_FIRST : 1;
    pcArenaLog("COM: entity %d's turn (level %d%s)", entity, T.level, T.show ? ", shown" : "");
}

void pcComTurnEnd(void) {
    T.on = 0;
}

/* ---- the battle's numbers ---- */

static int inGear(int e) {
    return apConfigArray[e].m1_gearState != 0;
}

static int present(int e) {
    return isBattleSlotFilled.m0_isBattleSlotFilled[e] != 0 && battleVisualEntities[e].m3_hidden == 0;
}

static int hpOf(int e) {
    return inGear(e) ? (int)battleEntities.m0_entities[e].mA4_gear.m60_hp : battleEntities.m0_entities[e].m0_base.m4C_HP;
}

/* The present fighters of e's side (own) or of the other, as a target mask. */
static u16 sideMask(int e, int own) {
    u16 mask = 0;
    int i;

    for (i = 0; i < 11; i++) {
        if (present(i) && (sideOf(i) == sideOf(e)) == (own != 0)) {
            mask |= characterIdToTargetBitmask((u8)i);
        }
    }
    return mask;
}

/* An Ether of the fighter's form: on foot a member's, in a Gear the Gear's. */
static sBattle800CDD40Sub* etherRow(int e, int i) {
    return inGear(e) ? &BATTLE_GEAR_COMMANDS(e)[GEAR_ETHER + i] : &BATTLE_FOOT_COMMANDS(e)[FOOT_ETHER + i];
}

static int etherUsable(int e, int i) {
    const sBattle800CDD40Sub* row = etherRow(e, i);
    u16 learned = gameState.m16C0_abilities[BATTLE_CHARACTER(e)].m0_unlockedAbilitiesBitField[inGear(e) ? 3 : 1];
    return bitmaskCharacterCheckReverse(learned, (u8)i) != 0 && row->m13_cost <= battleEntities.m0_entities[e].m0_base.m50_MP;
}

/* What an Ether is for (KIND_*), by its effect and whose side it is aimed at. */
static int etherKind(int e, const sBattle800CDD40Sub* row) {
    int enemies = (row->m0_flags & F_ENEMIES) != 0;

    if (row->m16_effectType == EFFECT_DAMAGE) {
        return enemies ? KIND_DAMAGE : KIND_NONE;
    }
    if (enemies) {
        return KIND_NONE;
    }
    if (inGear(e)) {
        return row->m16_effectType == GEAR_EFFECT_HEAL || row->m16_effectType == GEAR_EFFECT_REPAIR ? KIND_HEAL : KIND_NONE;
    }
    if (row->m16_effectType == EFFECT_HEAL) {
        return row->m0_flags & F_FALLEN ? KIND_NONE : KIND_HEAL;
    }
    if (row->m16_effectType == EFFECT_REVIVE) {
        return row->m0_flags & F_FALLEN ? KIND_REVIVE : KIND_NONE;
    }
    return KIND_NONE;
}

/* ---- the plan ---- */

static void planList(int plan, int ringMenu, int ringMove, int open, int columns, int slot, u16 flags, int target, int support) {
    T.plan = (u8)plan;
    T.phase = 0;
    T.ringMenu = (u8)ringMenu;
    T.ringMove = (u8)ringMove;
    T.open = (u8)open;
    T.columns = (u8)columns;
    T.slot = (u8)slot;
    T.flags = flags;
    T.target = (u8)target;
    T.support = (u8)support;
    T.moves = 0;
}

static void planEther(int e, int i, int target, int support) {
    const sBattle800CDD40Sub* row = etherRow(e, i);

    pcArenaLog("COM: Ether %d (flags %x, effect %d, power %d, cost %d) for %d", i, row->m0_flags, row->m16_effectType,
               row->m11_power, row->m13_cost, target);
    planList(PLAN_ETHER, inGear(e) ? M_GEAR_CHI : M_CHI, B_UP, OPEN_CHI, 2, i, row->m0_flags, target, support);
}

/* The learned, affordable Ether of this kind with the most power, for
 * `target` (0xFF: any of its side); -1 none. */
static int bestEther(int e, int kind, int target) {
    int best = -1;
    int i;

    for (i = 0; i < ETHERS; i++) {
        const sBattle800CDD40Sub* row = etherRow(e, i);
        if (etherKind(e, row) != kind || !etherUsable(e, i)) {
            continue;
        }
        if ((row->m0_flags & F_SELF) && target != 0xFF && target != e) {
            continue;
        }
        if (best < 0 || row->m11_power > etherRow(e, best)->m11_power) {
            best = i;
        }
    }
    return best;
}

/* The inventory's item for a fallen ally (KIND_REVIVE) or for `need` HP
 * (KIND_HEAL: the smallest that restores them, else the largest), for
 * `target`: its slot in the item list; -1 none. */
static int bestItem(int e, int kind, int need, int target) {
    int best = -1;
    int bestAmount = 0;
    int s;

    for (s = 0; s < ITEM_SLOTS; s++) {
        int id = battleEffectBF.m42_ids[s];
        const sBattleItemData* item;
        u16 does;
        int amount;
        if (id == 0 || id >= ITEM_RECORDS || battleEffectBF.m12_counts[s] == 0) {
            continue;
        }
        item = &battleEntities.m5518_items[id];
        does = (u16)item->mA.item.mA_flags;
        if ((item->m4_targetFlags & F_ENEMIES) || ((item->m4_targetFlags & F_SELF) && target != e)) {
            continue;
        }
        if (kind == KIND_REVIVE) {
            if ((does & ITEM_REVIVE) && (item->m4_targetFlags & F_FALLEN)) {
                return s;
            }
            continue;
        }
        if (!(does & ITEM_HEAL) || (does & ITEM_REVIVE) || (item->m4_targetFlags & F_FALLEN)) {
            continue;
        }
        amount = item->m8_power * 50;
        if (best < 0 || (bestAmount < need ? amount > bestAmount : amount >= need && amount < bestAmount)) {
            best = s;
            bestAmount = amount;
        }
    }
    return best;
}

static void planItem(int slot, int target) {
    int id = battleEffectBF.m42_ids[slot];

    pcArenaLog("COM: item %d (slot %d, flags %x, power %d) for %d", id, slot, (u16)battleEntities.m5518_items[id].mA.item.mA_flags,
               battleEntities.m5518_items[id].m8_power, target);
    planList(PLAN_ITEM, M_ITEM, B_DOWN, OPEN_ITEM, 2, slot, battleEntities.m5518_items[id].m4_targetFlags, target, 1);
}

/* An ally of the fighter's form (on foot, or in a Gear) that has fallen, or
 * (percent) one at or under that share of its HP: the worst off; -1 none. A
 * fallen Gear is not looked for: nothing here raises one. */
static int allyInNeed(int e, int fallen, int percent) {
    int gear = inGear(e);
    int found = -1;
    int worst = 101;
    int i;

    for (i = 0; i < 11; i++) {
        const sBattleEntity* a = &battleEntities.m0_entities[i];
        int share;
        if (!present(i) || sideOf(i) != sideOf(e) || inGear(i) != gear) {
            continue;
        }
        if (gear) {
            if (fallen || (a->mA4_gear.m7C_statusFlags & DOWN) || a->mA4_gear.m64_maxHp <= 0) {
                continue;
            }
            share = a->mA4_gear.m60_hp * 100 / a->mA4_gear.m64_maxHp;
        } else if (fallen) {
            /* a fallen fighter of the party's kind: a team's fallen enemy (mixed teams) does not come back */
            if ((a->m0_base.m7C_statusFlags[0] & FALLEN) && (i < 3 || pcVersusMirrorSlot(i))) {
                return i;
            }
            continue;
        } else {
            if ((a->m0_base.m7C_statusFlags[0] & DOWN) || a->m0_base.m4E_MaxHP == 0) {
                continue;
            }
            share = a->m0_base.m4C_HP * 100 / a->m0_base.m4E_MaxHP;
        }
        if (share <= percent && share < worst) {
            worst = share;
            found = i;
        }
    }
    return found;
}

/* The ring's Attack answers: the command is open and the battle has a target
 * for the fighter (without one the ring only buzzes). */
static int canAttack(int e) {
    return CAN(e, C_ATTACK) && battleVar2->m0_entityMenus[e].m3C_currentTarget != 0xFF;
}

/* The Combo command: the costliest learned Deathblow of its list that the
 * stored AP pay for at least twice, taken as often as they pay for it. */
static int planCombo(int e) {
    int character = pcVersusMirrorSlot(e) ? BATTLE_CHARACTER(e) : battlePartyCharacterIds[e];
    u16 learned = gameState.m16C0_abilities[character].m0_unlockedAbilitiesBitField[0];
    int ap = apConfigArray[e].m0_storedAP;
    int best = -1;
    int bestCost = 0;
    int place = 0;
    int i;

    if (!canAttack(e) || !CAN(e, C_COMBO)) {
        return 0; /* the Combo is past Attack on the ring, and wants its target too */
    }
    for (i = 0; i < 7; i++) {
        int cost;
        if (bitmaskCharacterCheckReverse(learned, (u8)i) == 0) {
            continue;
        }
        cost = BATTLE_FOOT_COMMANDS(e)[FOOT_DEATHBLOW + i].m17_apCost;
        if (cost > 0 && ap >= cost * 2 && cost > bestCost) {
            best = place;
            bestCost = cost;
        }
        place++;
    }
    if (best < 0 || (T.level == LEVEL_NORMAL && (rand() & 1))) {
        return 0;
    }
    T.plan = PLAN_COMBO;
    T.phase = 0;
    T.slot = (u8)best;
    T.count = (u8)(ap / bestCost > 7 ? 7 : ap / bestCost);
    T.cursor = 0;
    T.moves = 0;
    pcArenaLog("COM: Combo: Deathblow at %d (%d AP) x%d of %d stored", best, bestCost, T.count, ap);
    return 1;
}

static void planOnFoot(int e) {
    const sBattleEntity* a;
    int attack;
    int i;
    int ally;

    if (T.level != LEVEL_EASY) {
        ally = allyInNeed(e, 1, 0);
        if (ally >= 0) {
            if (CAN(e, C_CHI) && (i = bestEther(e, KIND_REVIVE, ally)) >= 0) {
                planEther(e, i, ally, 1);
                return;
            }
            if (CAN(e, C_ITEM) && (i = bestItem(e, KIND_REVIVE, 0, ally)) >= 0) {
                planItem(i, ally);
                return;
            }
        }
        ally = allyInNeed(e, 0, T.level == LEVEL_HARD ? 50 : 35);
        if (ally >= 0) {
            if (CAN(e, C_CHI) && (i = bestEther(e, KIND_HEAL, ally)) >= 0) {
                planEther(e, i, ally, 1);
                return;
            }
            a = &battleEntities.m0_entities[ally];
            if (CAN(e, C_ITEM) && (i = bestItem(e, KIND_HEAL, a->m0_base.m4E_MaxHP - a->m0_base.m4C_HP, ally)) >= 0) {
                planItem(i, ally);
                return;
            }
        }
        if (CAN(e, C_CALL_GEAR) && CAN(e, C_CHI)) {
            T.plan = PLAN_CALL_GEAR; /* above Ether on the ring */
            return;
        }
        if (planCombo(e)) {
            return;
        }
    }
    attack = canAttack(e) && (CAN(e, C_TRIANGLE) || CAN(e, C_SQUARE) || CAN(e, C_CROSS));
    if (CAN(e, C_CHI) && (!attack || rand() % 100 < (T.level == LEVEL_EASY ? 8 : T.level == LEVEL_NORMAL ? 20 : 30)) &&
        (i = bestEther(e, KIND_DAMAGE, 0xFF)) >= 0) {
        planEther(e, i, 0xFF, 0);
        return;
    }
    T.plan = attack ? PLAN_ATTACK : PLAN_DEFEND;
}

/* A Gear attack's fuel, as handleGearMenuSelectEnemy counts it: the attack of `count` AP (1-3). At level 4
 * (infinity) it is the infinity Deathblow's even before the first attack: the target menu begins the combo
 * input by itself there, so the plain costs are never the ones paid. The 3 AP one is one past the array, in m1E. */
static int gearCost(int count) {
    if (D_800D2C0A.m2A_mode == 4) {
        return count == 3 ? D_800D2C0A.m1E : D_800D2C0A.m0_fuelCosts[4 * 3 + count];
    }
    if (battleVar2->m2D6_comboInputLength == 0) {
        return D_800D2C0A.m0_fuelCosts[count];
    }
    return D_800D2C0A.m0_fuelCosts[(battleVar2->m2CC_comboInput[0] + 1) * 3 + count];
}

/* The Gear attack to press now (its AP, 1-3, or 0 for none) is the strongest
 * the fuel pays for up to `most` AP, or the cheapest in a story turn.
 * At level 4 (infinity) an attack is its infinity Deathblow and has to be
 * learned. isGearComboAttackAvailable checks that only once the combo input
 * has begun, so before then it is checked here. */
static int gearAttack(int e, int most, int cheapest) {
    static const u8 can[4] = {0, C_TRIANGLE, C_SQUARE, C_CROSS};
    int fuel = battleEntities.m0_entities[e].mA4_gear.m38_fuel;
    int infinity = D_800D2C0A.m2A_mode == 4 && battleVar2->m2D6_comboInputLength == 0;
    u16 learned = gameState.m16C0_abilities[BATTLE_CHARACTER(e)].m0_unlockedAbilitiesBitField[2];
    int best = 0;
    int count;

    for (count = most; count >= 1; count--) {
        if (infinity && bitmaskCharacterCheckReverse(learned, gearDeathblowAbilityIds[4 * 3 + count - 1]) == 0) {
            continue;
        }
        if (CAN(e, can[count]) && fuel >= gearCost(count) && isGearComboAttackAvailable(count - 1, (u8)e) != 0) {
            if (!cheapest) return count;
            if (!best || gearCost(count) < gearCost(best)) best = count;
        }
    }
    return best;
}

/* A Gear's first attack of `first` AP at the attack level now: 1 when a
 * learned Deathblow can follow it and the fuel pays for both
 * (isGearComboAttackAvailable and handleGearMenuSelectEnemy's costs, for the
 * attack not yet made). */
static int gearDeathblowAfter(int e, int first) {
    static const u8 can[4] = {0, C_TRIANGLE, C_SQUARE, C_CROSS};
    int level = D_800D2C0A.m2A_mode;
    int fuel = battleEntities.m0_entities[e].mA4_gear.m38_fuel - D_800D2C0A.m0_fuelCosts[first];
    u16 learned = gameState.m16C0_abilities[BATTLE_CHARACTER(e)].m0_unlockedAbilitiesBitField[2];
    int next;

    if (level < first || level > 3 || !CAN(e, can[first]) || fuel < 0) {
        return 0;
    }
    for (next = 1; next <= 3; next++) {
        if (CAN(e, can[next]) && fuel >= D_800D2C0A.m0_fuelCosts[first * 3 + next] &&
            bitmaskCharacterCheckReverse(learned, gearDeathblowAbilityIds[(next - 1) + first * 3]) != 0) {
            return 1;
        }
    }
    return 0;
}

/* A Special of this Gear (drawCircleMenuGearSpecial_update's four: learned,
 * not sealed, paid for by the fuel), where the Special is the ring's own (the
 * header): the one that repairs the Gear (repair), else the attack with the
 * most power that leaves two fifths of the fuel. 1 when planned. */
static int planSpecial(int e, int repair) {
    const sBattleEntity* a = &battleEntities.m0_entities[e];
    u16 learned = gameState.m16C0_abilities[BATTLE_CHARACTER(e)].m1A_unlockedGearAbilities;
    static const u8 seal[4] = {13, 14, 15, 3};
    int best = -1;
    int s;

    if (pcVersusPartyCanExitGear(e) || !CAN(e, C_GEAR_CHI) || !CAN(e, C_GEAR_SPECIAL)) {
        return 0; /* the ring's way to it is over Ether */
    }
    for (s = 0; s < 4; s++) {
        const sBattle800CDD40Sub* row = &BATTLE_GEAR_COMMANDS(e)[GEAR_SPECIAL + s];
        if (bitmaskCharacterCheckReverse(learned, (u8)s) == 0 || (a->m0_base.m7A_commandEnabledBF & party1C_InitialValues[seal[s]]) ||
            a->mA4_gear.m38_fuel < row->m24_fuelCost) {
            continue;
        }
        if (repair) {
            if (!(row->m0_flags & F_ENEMIES) && (row->m16_effectType == GEAR_EFFECT_REPAIR ||
                                                 (row->m16_effectType == GEAR_EFFECT_FRAME && a->mA4_gear.m4F_frameRepairLevel != 0))) {
                best = s;
                break;
            }
        } else if ((row->m0_flags & F_ENEMIES) && row->m16_effectType == EFFECT_DAMAGE &&
                   (a->mA4_gear.m38_fuel - row->m24_fuelCost) * 5 >= a->mA4_gear.m3A_maxFuel * 2 &&
                   (best < 0 || row->m11_power > BATTLE_GEAR_COMMANDS(e)[GEAR_SPECIAL + best].m11_power)) {
            best = s;
        }
    }
    if (best >= 0) {
        const sBattle800CDD40Sub* row = &BATTLE_GEAR_COMMANDS(e)[GEAR_SPECIAL + best];
        pcArenaLog("COM: Special %d (flags %x, effect %d, power %d, fuel %d)", best, row->m0_flags, row->m16_effectType, row->m11_power,
                   row->m24_fuelCost);
        planList(PLAN_SPECIAL, M_GEAR_SPECIAL, B_UP, OPEN_SPECIAL, 1, best, row->m0_flags, repair ? e : 0xFF, repair);
    }
    return best >= 0;
}

static void planInGear(int e) {
    const sBattleEntity* a = &battleEntities.m0_entities[e];
    int percent = T.level == LEVEL_HARD ? 50 : 35;
    int attack;
    int i;
    int ally;

    if (T.level != LEVEL_EASY) {
        if (a->mA4_gear.m64_maxHp > 0 && a->mA4_gear.m60_hp * 100 / a->mA4_gear.m64_maxHp <= percent && planSpecial(e, 1)) {
            return;
        }
        ally = allyInNeed(e, 0, percent);
        if (ally >= 0 && CAN(e, C_GEAR_CHI) && (i = bestEther(e, KIND_HEAL, ally)) >= 0) {
            planEther(e, i, ally, 1);
            return;
        }
        if (T.level == LEVEL_HARD && CAN(e, C_GEAR_BOOSTER) && CAN(e, C_ATTACK) && !(a->mA4_gear.m80_statusFlags2 & BOOSTED) &&
            a->mA4_gear.m38_fuel * 100 >= a->mA4_gear.m3A_maxFuel * 60) {
            T.plan = PLAN_BOOSTER; /* right of Attack on the ring */
            return;
        }
        if (T.level == LEVEL_HARD && rand() % 100 < 15 && planSpecial(e, 0)) {
            return;
        }
    }
    attack = canAttack(e) && gearAttack(e, 3, 0) != 0;
    if (CAN(e, C_GEAR_CHI) && (!attack || rand() % 100 < (T.level == LEVEL_EASY ? 8 : T.level == LEVEL_NORMAL ? 20 : 30)) &&
        (i = bestEther(e, KIND_DAMAGE, 0xFF)) >= 0) {
        planEther(e, i, 0xFF, 0);
        return;
    }
    T.plan = attack ? PLAN_ATTACK : PLAN_DEFEND;
}

static void planStory(int e) {
    int ap = battleVar2->m2D4_remainingAP;
    T.plan = PLAN_DEFEND;
    if (!canAttack(e)) return;
    if (inGear(e)) {
        if (gearAttack(e, 3, 1)) T.plan = PLAN_ATTACK;
    } else if ((ap >= 3 && CAN(e, C_CROSS)) || (ap >= 2 && CAN(e, C_SQUARE)) || (ap >= 1 && CAN(e, C_TRIANGLE))) {
        T.plan = PLAN_ATTACK;
    }
}

static void plan(void) {
    static const char* const names[] = {"an attack", "an Ether", "an item", "a Special", "a Combo", "to call its Gear", "the Booster",
                                        "to defend"};
    int e = T.entity;

    T.planned = 1;
    T.target = 0xFF;
    if (!storyTurn()) {
        T.idle = 0;
        if (inGear(e)) {
            planInGear(e);
        } else {
            planOnFoot(e);
        }
    } else {
        planStory(e);
    }
    if (inGear(e)) {
        const GameStateGear* g = &battleEntities.m0_entities[e].mA4_gear;
        pcArenaLog("COM: entity %d plans %s (Gear: HP %d of %d, fuel %d of %d)", e, names[T.plan], (int)g->m60_hp, (int)g->m64_maxHp,
                   g->m38_fuel, g->m3A_maxFuel);
    } else {
        pcArenaLog("COM: entity %d plans %s (HP %d of %d, EP %d, stored AP %d)", e, names[T.plan],
                   battleEntities.m0_entities[e].m0_base.m4C_HP, battleEntities.m0_entities[e].m0_base.m4E_MaxHP,
                   battleEntities.m0_entities[e].m0_base.m50_MP, apConfigArray[e].m0_storedAP);
    }
}

/* The hits of an attack on foot (the header): a Deathblow's string and its
 * finisher, else hits to the AP's end. */
static void makeString(int e) {
    static const u8 button[4] = {0, B_TRIANGLE, B_SQUARE, B_CROSS};
    static const u8 can[4] = {0, C_TRIANGLE, C_SQUARE, C_CROSS};
    int ap = battleVar2->m2D4_remainingAP;
    int best = -1;
    int bestCost = 0;
    int k;
    int j;

    T.strung = 1;
    T.pressCount = T.pressAt = 0;
    if (!storyTurn() && CAN(e, C_CROSS) && (T.level != LEVEL_EASY || rand() % 100 < 35)) {
        u32 loadout = battleEntities.m0_entities[e].m0_base.m56_battleCommandLoadout;
        const u8* ids = deathblowAbilityIdsByLoadout[loadout < 10 ? loadout : 0];
        u16 learned = gameState.m16C0_abilities[BATTLE_CHARACTER(e)].m0_unlockedAbilitiesBitField[0];
        for (k = 0; k < 13; k++) {
            const u8* seq = deathblowInputSequences[k];
            int cost = 3; /* the finisher */
            int ok = 1;
            for (j = 0; j < 7 && seq[j] != 0xFF; j++) {
                int aps = seq[j] == 2 ? 1 : seq[j] == 3 ? 2 : seq[j] == 0 ? 3 : 0;
                if (aps == 0 || !CAN(e, can[aps])) {
                    ok = 0;
                    break;
                }
                cost += aps;
            }
            if (!ok || j == 0 || cost > ap || bitmaskCharacterCheckReverse(learned, ids[k]) == 0) {
                continue;
            }
            if (cost > bestCost || (cost == bestCost && (rand() & 1))) {
                best = k;
                bestCost = cost;
            }
        }
    }
    if (best >= 0) {
        const u8* seq = deathblowInputSequences[best];
        for (j = 0; j < 7 && seq[j] != 0xFF; j++) {
            T.presses[T.pressCount++] = button[seq[j] == 2 ? 1 : seq[j] == 3 ? 2 : 3];
        }
        T.presses[T.pressCount++] = B_CROSS;
        pcArenaLog("COM: entity %d: Deathblow %d (%d of %d AP)", e, best, bestCost, ap);
        return;
    }
    while (ap > 0 && T.pressCount < (int)sizeof T.presses) {
        int aps = 0;
        if (T.level == LEVEL_EASY) {
            int tries;
            for (tries = 0; tries < 6 && aps == 0; tries++) {
                int a = 1 + rand() % 3;
                if (a <= ap && CAN(e, can[a])) {
                    aps = a;
                }
            }
        }
        if (aps == 0) {
            for (aps = ap < 3 ? ap : 3; aps >= 1 && !CAN(e, can[aps]); aps--) {
            }
        }
        if (aps < 1) {
            break;
        }
        T.presses[T.pressCount++] = button[aps];
        ap -= aps;
    }
}

/* ---- the presses ---- */

static u8 press(u8 b) {
    pcArenaLog("COM: press %d (menu %d, ring %d, plan %d phase %d, list %d, cursor %d, vblank %u)", b,
               battleVar2->m2DD_currentActiveBattleMenu, battleVar1->mCB_drawCommandRing, T.plan, T.phase,
               battleVar1->mB7_openMenuType, battleVar1->mC6_isTargetSelectionCursorVisible, hwVSyncCount());
    if (b <= B_UP) {
        /* recorded as battleHandleInput records a pad's: the ring passes a closed place (Escape's, on the way
         * to Defend) only on a second press of the same direction, which it tells by this */
        previousNewBattleInputButton[0] = previousNewBattleInputButton[1];
        previousNewBattleInputButton[1] = b;
    }
    if (T.show) {
        /* a player's pace (the battle reads its input every vblank), with the sounds battleHandleInput plays for a pad */
        battleSoundEffect2(b <= B_UP ? 0x4C : b == B_CANCEL ? 0x4E : 0x4D);
        T.wait = b <= B_UP ? PACE_MOVE : PACE_PRESS;
    } else {
        T.wait = 1;
    }
    return b;
}

static void giveUp(int e, const char* why) {
    pcArenaLog("COM: entity %d: %s (menu %d, list %d)", e, why, battleVar2->m2DD_currentActiveBattleMenu, battleVar1->mB7_openMenuType);
    T.bail = 1;
}

/* The cursor's first move from `from` towards `to` (a direction; -1 none
 * or there), by the battle's own moves over the listed targets. `mask`: the
 * targets a move may land on. */
static int cursorMove(int from, int to, u16 mask) {
    s8 first[11];
    u8 queue[11];
    int head = 0;
    int tail = 0;
    int i;
    int d;

    if (from == to || from > 10 || to > 10) {
        return -1;
    }
    for (i = 0; i < 11; i++) {
        first[i] = -1;
    }
    queue[tail++] = (u8)from;
    while (head < tail) {
        int at = queue[head++];
        for (d = 0; d < 4; d++) {
            int next = selectNewSlotByDirection((u8)at, (u8)d);
            if (next == at || next > 10 || next == from || first[next] >= 0 || bitmaskCharacterCheck(mask, (u8)next) == 0) {
                continue;
            }
            first[next] = (s8)(at == from ? d : first[at]);
            if (next == to) {
                return first[next];
            }
            queue[tail++] = (u8)next;
        }
    }
    return -1;
}

/* One of the targets `mask` allows: the one with the least HP, or anyone (Easy). */
static int pickTarget(u16 mask) {
    u8 list[11];
    int count = 0;
    int best;
    int i;

    for (i = 0; i < 11; i++) {
        if (bitmaskCharacterCheck(mask, (u8)i) != 0 && present(i)) {
            list[count++] = (u8)i;
        }
    }
    if (count == 0) {
        return 0xFF;
    }
    if (T.level == LEVEL_EASY) {
        return list[rand() % count];
    }
    best = list[0];
    for (i = 1; i < count; i++) {
        if (hpOf(list[i]) < hpOf(best)) {
            best = list[i];
        }
    }
    return best;
}

/* The ring: a move towards the command at `direction`, whose menu is `menu`;
 * on it, the confirm (*there set). */
static u8 ringTo(int e, int menu, int direction, int* there) {
    *there = 0;
    if (!battleVar1->mCB_drawCommandRing) {
        return B_NONE; /* not the ring's turn to listen */
    }
    if (battleVar2->m2DD_currentActiveBattleMenu == menu) {
        if (T.bail != 2 && ++T.confirms > RING_TRIES) {
            giveUp(e, "the ring's command does not take the confirm");
            return B_NONE;
        }
        *there = 1;
        press(B_CROSS);
        /* the command may take some frames to answer (a Gear's approach to its target): the
         * confirm is not repeated before then, unless the ring's menu changes first */
        if (T.wait < RING_HOLD) {
            T.wait = RING_HOLD;
        }
        T.held = (u8)menu;
        return B_CROSS;
    }
    if (T.bail != 2 && ++T.tries > RING_TRIES) {
        giveUp(e, "the ring does not reach the command");
        return B_NONE;
    }
    return press((u8)direction);
}

static u8 ring(int e, int menu, int direction) {
    int there;

    return ringTo(e, menu, direction, &there);
}

/* A target step of the ability kind (abilitySelectTarget: an Ether's, an
 * item's, a Special's, the Combo's): the cursor to the plan's target, then
 * the confirm (*done set). */
static u8 stepTarget(int e, int* done) {
    *done = 0;
    if (!(T.flags & F_GROUP)) {
        int move;
        if (!T.targeted) {
            if (T.target == 0xFF || bitmaskCharacterCheck(abilityTargetBitmask, T.target) == 0) {
                /* an Ether for either side lists both: a heal stays with its own, an attack with the other */
                T.target = (u8)pickTarget(abilityTargetBitmask & sideMask(e, T.support));
            }
            T.targeted = 1;
            if (T.target == 0xFF) {
                giveUp(e, "no target for the choice");
                return B_NONE;
            }
        }
        move = cursorMove(abilitySelectedTarget, T.target, abilityTargetBitmask);
        if (move >= 0) {
            return press((u8)move);
        }
        if (abilitySelectedTarget != T.target) {
            giveUp(e, "the cursor does not reach the target");
            return B_NONE;
        }
    }
    *done = 1;
    return press(B_CROSS);
}

static u8 stepAttack(int e) {
    int gear = inGear(e);
    int menu = battleVar2->m2DD_currentActiveBattleMenu;
    u16 listed = 0;
    int i;

    if (menu != (gear ? M_GEAR_TARGET : M_TARGET) && menu != (gear ? 0x65 : 100)) {
        return ring(e, gear ? M_GEAR_ATTACK : M_ATTACK, B_RIGHT);
    }
    if (battleVar2->m2E9_targetConfirmed == 0) {
        if (!T.targeted) {
            for (i = 0; i < 11; i++) {
                if (targetsPerPriority[i] <= 10) {
                    listed |= characterIdToTargetBitmask(targetsPerPriority[i]);
                }
            }
            T.target = (u8)pickTarget(listed);
            T.targeted = 1;
        }
        i = cursorMove(battleVar2->m2E8_currentTarget, T.target, 0xFFFF);
        if (i >= 0) {
            return press((u8)i);
        }
    }
    if (gear) {
        static const u8 button[4] = {0, B_TRIANGLE, B_SQUARE, B_CROSS};
        int most = 3;
        int story = storyTurn();
        /* At infinity the target menu counts a dummy input before the first real hit. */
        if (story && battleVar2->m2E7_gearAttackCount > (D_800D2C0A.m2A_mode == 4)) {
            return press(B_CANCEL);
        }
        /* the first attack: the strongest a learned Deathblow can follow at this attack level (Easy: the strongest) */
        if (!story && battleVar2->m2D6_comboInputLength == 0 && T.level != LEVEL_EASY) {
            for (i = 3; i >= 1; i--) {
                if (gearDeathblowAfter(e, i)) {
                    most = i;
                    break;
                }
            }
        }
        i = gearAttack(e, most, story);
        if (i == 0) {
            return press(B_CANCEL); /* nothing more the fuel pays for: the attack ends (or the ring comes back) */
        }
        return press(button[i]);
    }
    if (!T.strung) {
        makeString(e);
    }
    /* A hit counts once its AP are spent: the battle takes no input while it is busy inside a
     * frame of its own (Billy's ammo window opening, the jump to the target), and a press made
     * then is lost. The same button again until it is taken. */
    if (T.pressCount > (u8)sizeof T.presses) {
        T.pressCount = (u8)sizeof T.presses;
    }
    if (T.pending) {
        if (battleVar2->m2D4_remainingAP < T.apBefore) {
            T.pending = 0;
            T.retry = 0;
            T.pressAt++;
        } else if (++T.retry > 120) {
            pcArenaLog("COM: entity %d: attack button %d was not taken", e,
                       T.pressAt < sizeof T.presses ? T.presses[T.pressAt] : B_NONE);
            T.pending = 0;
            T.bail = 1;
            return B_NONE;
        }
    }
    if (T.pressAt < T.pressCount && T.pressAt < sizeof T.presses) {
        T.pending = 1;
        T.apBefore = battleVar2->m2D4_remainingAP;
        return press(T.presses[T.pressAt]);
    }
    return press(B_CANCEL); /* the AP left are kept */
}

/* A list's plan (an Ether, an item, a Gear's Special): the ring's command,
 * the list's row, the target. */
static u8 stepList(int e) {
    int there;
    int rows = T.columns == 2 ? T.slot / 2 : T.slot;
    u8 b;

    switch (T.phase) {
    case 0:
        if (T.plan == PLAN_SPECIAL && pcVersusPartyCanExitGear(e)) {
            giveUp(e, "the Special's place is the dismount's");
            return B_NONE;
        }
        b = ringTo(e, T.ringMenu, T.ringMove, &there);
        if (there) {
            T.phase = 1;
            T.moves = 0;
        }
        return b;
    case 1: /* the list (drawCircleMenuChi_update, drawCircleMenuItem_update: two columns, down by rows;
             * drawCircleMenuGearSpecial_update: one) */
        if (battleVar1->mB7_openMenuType != T.open) {
            /* the list is up once its texts are loaded and drawn (some frames) */
            if (++T.grace > 300) {
                giveUp(e, "the list did not open");
            }
            return B_NONE;
        }
        if (battleMenuScrollRequest != 0) {
            return B_NONE;
        }
        if (T.show && !T.read) {
            T.read = 1;
            T.wait = PACE_READ;
            return B_NONE;
        }
        if (T.moves < rows) {
            T.moves++;
            return press(B_DOWN);
        }
        if (T.columns == 2 && T.moves == rows && (T.slot & 1)) {
            T.moves++;
            return press(B_RIGHT);
        }
        T.phase = 2;
        T.moves = 0;
        return press(B_CROSS);
    case 3: /* confirmed: the choice plays and the turn ends by itself */
        return B_NONE;
    default: /* its target: the list is put away meanwhile (useAbility, useItemInSlot, useGearSpecial) */
        if (battleVar1->mB7_openMenuType != 0 || !battleVar1->mC6_isTargetSelectionCursorVisible) {
            if (++T.moves > 20) {
                giveUp(e, "the choice was refused");
            }
            return B_NONE;
        }
        b = stepTarget(e, &there);
        if (there) {
            T.phase = 3;
            T.moves = 0;
        }
        return b;
    }
}

/* The Combo command (drawCircleMenuComboSelect): the Deathblow taken T.count
 * times, then the list's last place (Triangle goes there), which starts it;
 * then the target. */
static u8 stepCombo(int e) {
    int there;
    int d;
    u8 b;

    switch (T.phase) {
    case 0:
        b = ringTo(e, M_COMBO, B_RIGHT, &there);
        if (there) {
            T.phase = 1;
            T.moves = 0;
            T.cursor = 0;
        }
        return b;
    case 1:
        if (battleVar1->mB7_openMenuType != OPEN_COMBO) {
            if (++T.grace > 300) {
                giveUp(e, "the Combo list did not open");
            }
            return B_NONE;
        }
        if (T.show && !T.read) {
            T.read = 1;
            T.wait = PACE_READ;
            return B_NONE;
        }
        if (T.moves < T.count) {
            d = T.slot - T.cursor; /* two columns: right and left by one, down and up by two */
            if (d == 0) {
                T.moves++;
                return press(B_CROSS);
            }
            T.cursor = (u8)(T.cursor + (d >= 2 ? 2 : d == 1 ? 1 : d == -1 ? -1 : -2));
            return press(d >= 2 ? B_DOWN : d == 1 ? B_RIGHT : d == -1 ? B_LEFT : B_UP);
        }
        if (T.cursor != 7) {
            T.cursor = 7;
            return press(B_TRIANGLE);
        }
        T.phase = 2;
        T.moves = 0;
        T.flags = F_ENEMIES; /* one of the other side (abilitySelectTarget 0x1000) */
        T.support = 0;
        return press(B_CROSS);
    case 3:
        return B_NONE;
    default:
        if (battleVar1->mB7_openMenuType != 0 || !battleVar1->mC6_isTargetSelectionCursorVisible) {
            if (++T.moves > 20) {
                giveUp(e, "the Combo was refused");
            }
            return B_NONE;
        }
        b = stepTarget(e, &there);
        if (there) {
            T.phase = 3;
            T.moves = 0;
        }
        return b;
    }
}

/* A command the ring's confirm carries out at once (Call Gear, the Booster):
 * after it nothing more is pressed while the command runs and ends the turn. */
static u8 stepCommand(int e, int menu, int direction) {
    int there;
    u8 b;

    if (T.phase == 3) {
        if (++T.grace > 900) {
            giveUp(e, "the command did not end the turn");
        }
        return B_NONE;
    }
    b = ringTo(e, menu, direction, &there);
    if (there) {
        T.phase = 3;
        T.grace = 0;
    }
    return b;
}

static u8 stepDefend(int e) {
    return ring(e, inGear(e) ? M_GEAR_CHARGE : M_DEFEND, B_LEFT);
}

static int attackInProgress(void) {
    int menu = battleVar2->m2DD_currentActiveBattleMenu;
    return menu == M_TARGET || menu == 100 || menu == M_GEAR_TARGET || menu == 0x65;
}

/* A plan given up: cancel until the ring listens again, then Defend. */
static u8 stepBail(int e) {
    if (T.bail == 1) {
        /* out of a list, and out of an attack's target (which ends an attack begun) */
        if (!battleVar1->mCB_drawCommandRing || attackInProgress()) {
            return press(B_CANCEL);
        }
        T.bail = 2;
        pcArenaLog("COM: entity %d gives its plan up (menu %d) and defends", e, battleVar2->m2DD_currentActiveBattleMenu);
    }
    return stepDefend(e);
}

/* A load can resume inside setupTurnRenderLoop, past pcComTurnBegin. Only
 * take over at the ring. A player who has gone further finishes the turn. */
static void takeOver(void) {
    int e = pcPartyTurnPlace();
    if (e < 0 || pcPartyLead(e) != PC_LEAD_COMPUTER || !storyTurn()) {
        return;
    }
    if (!battleVar1->mCB_drawCommandRing || battleVar1->mB7_openMenuType || battleVar1->mC6_isTargetSelectionCursorVisible ||
        attackInProgress() || battleVar2->m2E0_isBattleMenuDisabled || battleVar2->m2E9_targetConfirmed ||
        battleVar2->m2E1_waitBeforeNextAttackInput || battleVar2->m2DE_actionDone || battleVar2->m2DB_turnEnded) {
        T.bail = 3;
        return;
    }
    /* Start on Attack or Ether even if the player left the ring on Escape. */
    if (inGear(e)) {
        battleVar2->m2DD_currentActiveBattleMenu = CAN(e, C_ATTACK) ? M_GEAR_ATTACK : M_GEAR_CHI;
    } else {
        battleVar2->m2DD_currentActiveBattleMenu = CAN(e, C_ATTACK) ? M_ATTACK : M_CHI;
    }
    previousNewBattleInputButton[0] = previousNewBattleInputButton[1] = 0xFF;
    battleVar2->m2F6_doublePressPending = 0;
    /* A hidden selection stops updating the colour of an existing blink. */
    updateCharacterBlinkingTask(0);
    pcComTurnBegin(e);
}

static void giveBack(int e) {
    T.on = 0;
    T.bail = 3;
    if (!battleVar2->m2E9_targetConfirmed) {
        u8 target = attackInProgress() ? battleVar2->m2E8_currentTarget : battleVar2->m0_entityMenus[e].m3C_currentTarget;
        /* Recreate the task with the selection visible, leaving the menus in place. */
        updateCharacterBlinkingTask(0);
        if (target <= 10) updateCharacterBlinkingTask(characterIdToTargetBitmask(target));
    }
}

static void watchPlan(int e) {
    if (++T.idle > WATCHDOG && !T.bail) {
        giveUp(e, "the plan took too long");
    }
}

/* battleHandleInput, with the frame's button from the pads (none but Start
 * in a COM's turn): the COM's. */
u8 pcComBattleButton(u8 button) {
    int e;
    int story;

    if (!T.on && T.bail != 3) {
        takeOver();
    }
    if (!T.on || T.entity > 10) {
        return button;
    }
    e = T.entity;
    story = storyTurn();
    if (story) {
        /* Count even a silent menu, a lost button or a Defend that never arrives. */
        watchPlan(e);
        if (T.idle >= 2 * WATCHDOG || pcPartyLead(e) != PC_LEAD_COMPUTER) {
            giveBack(e);
            return button;
        }
    }
    if (button == B_OVER || button == B_PAUSE) {
        return button;
    }
    if (battleVar2->m2DB_turnEnded != 0 || battleVar2->m2DE_actionDone != 0) {
        return B_NONE;
    }
    if (!T.planned && !T.bail) {
        if (!battleVar1->mCB_drawCommandRing) {
            return B_NONE; /* the command loop has not begun (the time bar's flight to the gauge) */
        }
        plan();
    }
    if (battleVar2->m2E1_waitBeforeNextAttackInput != 0) {
        return B_NONE; /* the attack is closed: the turn ends by itself */
    }
    if (T.phase == 3 && !T.bail && (T.plan == PLAN_ETHER || T.plan == PLAN_ITEM || T.plan == PLAN_SPECIAL || T.plan == PLAN_COMBO)) {
        if (!battleVar1->mC6_isTargetSelectionCursorVisible || ++T.moves < 60) {
            return B_NONE; /* the choice plays: the turn ends by itself */
        }
        giveUp(e, "the target was refused");
    }
    if (!story && !T.bail) {
        watchPlan(e);
    }
    if (T.held != 0 && battleVar2->m2DD_currentActiveBattleMenu != T.held) {
        T.held = 0; /* the confirm was taken */
        if (!T.show) {
            T.wait = 0;
        }
    }
    if (T.wait > 0) {
        T.wait--;
        return B_NONE;
    }
    T.held = 0;
    if (T.bail) {
        return stepBail(e);
    }
    switch (T.plan) {
    case PLAN_ATTACK:
        return stepAttack(e);
    case PLAN_ETHER:
    case PLAN_ITEM:
    case PLAN_SPECIAL:
        return stepList(e);
    case PLAN_COMBO:
        return stepCombo(e);
    case PLAN_CALL_GEAR:
        return stepCommand(e, M_CALL_GEAR, B_UP); /* Attack, Ether, Call Gear: upwards */
    case PLAN_BOOSTER:
        return stepCommand(e, M_GEAR_BOOSTER, B_RIGHT); /* past Attack */
    default:
        return stepDefend(e);
    }
}
