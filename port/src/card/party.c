/* A party (party.h) from a save block or the running game, and the range
 * checks every record passes, ours and a peer's alike. */

#include "party.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "card.h"
#include "common.h"
#include "main/game_state.h"
#include "menu/menu.h"
#include "saves.h"

/* The record holds the PS1's records as bytes: their sizes and the fields
 * read here are the game's, and every target reads them little-endian. */
_Static_assert(sizeof(GameStateCharacter) == XG_PARTY_RECORD, "a character record is 0xA4 bytes on the PS1");
_Static_assert(sizeof(GameStateSize20) == XG_PARTY_ABILITY, "an ability row is 0x20 bytes on the PS1");
_Static_assert(sizeof(gameState.m0_names[0]) == XG_PARTY_NAME, "a name is 0x14 bytes");
_Static_assert(sizeof(gameState.m22B8_ammoCounts) == XG_PARTY_AMMO_TABLE, "the ammo-count table");
_Static_assert(sizeof(MenuSaveGearEquip) == XG_PARTY_GEAR_EQUIP, "the Gear equipment record");
_Static_assert(offsetof(XgPartyRecord, m10_characters) == 0x10 && offsetof(XgPartyRecord, m1FC_abilities) == 0x1FC &&
                   offsetof(XgPartyRecord, m25C_names) == 0x25C && offsetof(XgPartyRecord, m298_itemIds) == 0x298 &&
                   offsetof(XgPartyRecord, m2C8_itemCounts) == 0x2C8 &&
                   offsetof(XgPartyRecord, m2F8_ammoIds) == 0x2F8 &&
                   offsetof(XgPartyRecord, m328_ammoCounts) == 0x328 &&
                   offsetof(XgPartyRecord, m358_ammoTable) == 0x358 && offsetof(XgPartyRecord, m3B8_gearEquip) == 0x3B8,
               "the party record's offsets");
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error "the party record is the PS1's layout, little-endian"
#endif

#define ID_MAX 10           /* character ids 0-10 (m26C_party[11]) */
#define GEAR_COUNT 20       /* m978_gears[20] */
#define BILLY 4             /* the loadout whose attacks spend loaded rounds (spendBillyAmmo) */
#define LOADED_FIRST 0x32   /* gameStateAmmoByWeaponItem[id]: inside the ammo-count table */
#define LOADED_LAST 0x49
#define ITEM_LAST 0x30      /* initBattleInventory: inventory 0's ids 1-0x30 */
#define AMMO_FIRST 0x32     /* and inventory 1's 0x32-0x48 */
#define AMMO_LAST 0x48
#define COUNT_MAX 99
#define AMMO_LEFT_MAX 100   /* m22B8_ammoCounts: rounds left, 0-100 */
#define HP_MAX 999          /* rollMaxHpGrowth's cap */
#define EP_MAX 99           /* rollMaxMpGrowth's cap */
#define LEVEL_MAX 99
#define AP_MAX 7            /* setAPMarksPositions draws max AP - 1 marks into 6 lines (battle.h m908_apMarks) */

/* The received-record audit (xg-htn.35.143,): every field of a
 * member's record (GameStateCharacter) and ability row (GameStateSize20)
 * that the battle on foot reads, src/battle, battle_loader, battle_result,
 * the effect overlays and port/src/game/battle, as the copy in
 * battleEntities[i].m0_base too.
 *   Table indexes, loop bounds, divisors, bounded here:
 *     m56 loadout: battleCommandsSetups[19], m26C_party[11], m16C0_abilities[11]
 *       (b_800941A4.c:1358-1403, bld_801E4048.c:401): == the id (and forced so);
 *     mA0 Gear number: m978_gears[20], reloc[gear + 17] (bld_801E4048.c:491):
 *       < 20 or 0xFF (forced 0xFF when the match allows no Gears);
 *     Billy's m6F_equipment[0], [3], the rounds loaded: gameState + 0x2286 + id,
 *       read and decremented (spendBillyAmmo, b_800941A4.c:2474-2499), the
 *       ammo shown (b_8008B478.c:2229), the weapon names' bank (99 entries on
 *       every disc): 0x32-0x49;
 *     m17 AP per turn: apTurnDelayTicks[max][left] (b_80080AE4.c:660), the AP
 *       marks m908_apMarks[12] (b_80079674.c:2133), a combo's m2CC_comboInput[7]
 *       (b_80085350.c:581): 1-7, exactly (0 draws 255 lines, 8 writes past both);
 *     m4E max HP: HP / (max / 10) (b_800941A4.c:1033, R3000_DIV, no trap): >= 1;
 *     m44, m48 experience to the next level: battle_result's level-up loop
 *       (br_801DE5C4.c:1505-1527: <= 0 runs it on past level 99, reading
 *       mBB0_expTable out of range); a versus battle never gets there (its
 *       end, 0x21 or 0x40, skips the rewards): >= 1 all the same (every real
 *       save has 5 or more);
 *     m62, m63 levels: the same table at battle_result: 1-99.
 *   Bits, switches, compares, sums only (any value is safe): the weapons'
 *   status mask, chance and type (m0-m3, the type only in a switch), their
 *   power and ids (m4_weaponSlots: sums, equality with an ammo id), every
 *   bonus (m28-m31; the HP/EP bonus by a constant divisor, then capped), the
 *   flags m32-m38, the kill count, experience, HP and EP (forced full), the
 *   stats m58-m67 (agility capped at 16), m55/mA1 learning (added to the
 *   progress of a deathblow the attack picks, row < 7), m7A command mask
 *   (masked), the status words m7C/m84 (bit tests, fixed slots), m90
 *   deathblow progress (indexed by the attack, not by itself); the ability
 *   bits m0[0..3] (gates on rows that fixed tables pick: i + 7, i + 22,
 *   cursor <= 15), m1A Gear ability bits. Not read: m24, m57, m68, m6A (written
 *   for one character), m6F of the others, m74 accessories, m77-m79, mA2,
 *   the abilities' m0[4..7], m10, m18, m1C. The names: printed (the glyph
 *   check below). Field 22 before the battle reads HP, EP, the Gear number
 *   and the weights only, by party and script ids. */

/* The printer's first two-byte code (the font's header +4, dialogFontVar0:
 * measured on both releases' discs): a byte from it on starts a pair. */
static int pairLead(int region) {
    return region == 'J' ? 0xF8 : 0xFE;
}

static unsigned rd16(const uint8_t* p) { return p[0] | p[1] << 8; }
static uint32_t rd32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static int fail(XgPartyWhy* why, int reason, int member, const char* fmt, ...) __attribute__((format(printf, 4, 5)));
static int fail(XgPartyWhy* why, int reason, int member, const char* fmt, ...) {
    if (why != NULL) {
        va_list ap;
        va_start(ap, fmt);
        why->reason = reason;
        why->member = member;
        vsnprintf(why->text, sizeof(why->text), fmt, ap);
        va_end(ap);
    }
    return reason;
}

static int ok(XgPartyWhy* why) {
    if (why != NULL) {
        why->reason = XG_PARTY_OK;
        why->member = -1;
        why->text[0] = '\0';
    }
    return XG_PARTY_OK;
}

/* (a, b) is one of the code table's glyphs. */
static int inTable(const uint8_t* codes, int a, int b) {
    for (int i = 0; i < XG_PARTY_CODES; i++) {
        if (codes[2 * i] == a && codes[2 * i + 1] == b) return 1;
    }
    return 0;
}

static int allZero(const uint8_t* p, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (p[i]) return 0;
    }
    return 1;
}

/* A name as the printer reads it: glyphs of the code table up to a 0, zeros
 * after. 0 and a reason in *bad if not. */
static int nameOk(const uint8_t* n, int region, const uint8_t* codes, const char** bad) {
    int lead = pairLead(region);
    int i = 0;
    while (i < XG_PARTY_NAME && n[i] != 0) {
        int c = n[i];
        if (c < 0x10) {
            *bad = c == 0x0F ? "the 0x0F escape" : "a control code below 0x10";
            return 0;
        }
        if (c >= lead) {
            if (i + 1 >= XG_PARTY_NAME || n[i + 1] == 0 || !inTable(codes, c, n[i + 1])) {
                *bad = "a two-byte glyph not in the code table";
                return 0;
            }
            i += 2;
        } else {
            if (!inTable(codes, 0, c)) {
                *bad = "a glyph not in the code table";
                return 0;
            }
            i++;
        }
    }
    if (i >= XG_PARTY_NAME) {
        *bad = "no terminator";
        return 0;
    }
    if (!allZero(n + i, XG_PARTY_NAME - i)) {
        *bad = "bytes after the terminator";
        return 0;
    }
    return 1;
}

int xgPartyGameNamesOk(const GameState* state, const uint8_t* codes) {
    if (!codes) return 0;
    int region = cardGameRegion();
    for (size_t i = 0; i < sizeof state->m0_names / sizeof state->m0_names[0]; i++) {
        /* As in xgPartyPackGame, a shorter name can leave old bytes after its zero. */
        uint8_t name[XG_PARTY_NAME] = {0};
        const char* bad;
        for (size_t j = 0; j < sizeof name && state->m0_names[i][j]; j++) name[j] = state->m0_names[i][j];
        if (!nameOk(name, region, codes, &bad)) return 0;
    }
    return 1;
}

/* A list of ids and counts: ids first..last, counts 1-99, no repeats, then
 * only zeros. The bad index, or -1. */
static int listBad(const uint8_t* ids, const uint8_t* counts, int first, int last) {
    int n = 0;
    while (n < XG_PARTY_ITEMS && ids[n] != 0) n++;
    for (int i = 0; i < n; i++) {
        if (ids[i] < first || ids[i] > last || counts[i] < 1 || counts[i] > COUNT_MAX) return i;
        for (int j = 0; j < i; j++) {
            if (ids[j] == ids[i]) return i;
        }
    }
    for (int i = n; i < XG_PARTY_ITEMS; i++) {
        if (ids[i] != 0 || counts[i] != 0) return i;
    }
    return -1;
}

int xgPartyCheck(const XgPartyRecord* r, const uint8_t* codes, XgPartyWhy* why) {
    if (codes == NULL) return fail(why, XG_PARTY_NO_CODES, -1, "no character-code table to check the names with");
    if (r->m0_format != XG_PARTY_FORMAT || r->m2_flags != 0 || rd16(r->m8_size) != XG_PARTY_BYTES || r->m7_zero != 0 ||
        !allZero(r->mA_zero, sizeof(r->mA_zero))) {
        return fail(why, XG_PARTY_BAD_HEADER, -1, "format %d, flags 0x%02x, size %u: not a format %d record",
                    r->m0_format, r->m2_flags, rd16(r->m8_size), XG_PARTY_FORMAT);
    }
    if (r->m1_region != cardGameRegion()) {
        return fail(why, XG_PARTY_BAD_REGION, -1, "packed for region '%c', this game is '%c'",
                    r->m1_region >= 0x20 && r->m1_region < 0x7F ? r->m1_region : '?', cardGameRegion());
    }
    int count = r->m3_count;
    if (count < 1 || count > XG_PARTY_MEMBERS) {
        return fail(why, XG_PARTY_BAD_MEMBERS, -1, "%d members, not 1-3", count);
    }
    for (int k = 0; k < XG_PARTY_MEMBERS; k++) {
        int id = r->m4_members[k];
        if (k >= count) {
            if (id != XG_PARTY_NONE || !allZero(r->m10_characters[k], XG_PARTY_RECORD) ||
                !allZero(r->m1FC_abilities[k], XG_PARTY_ABILITY) || !allZero(r->m25C_names[k], XG_PARTY_NAME) ||
                !allZero(r->m3B8_gearEquip[k], XG_PARTY_GEAR_EQUIP)) {
                return fail(why, XG_PARTY_BAD_MEMBERS, k, "place %d is past the %d members but not empty", k + 1, count);
            }
            continue;
        }
        if (id > ID_MAX) return fail(why, XG_PARTY_BAD_MEMBERS, k, "place %d: id %d, not 0-10", k + 1, id);
        for (int j = 0; j < k; j++) {
            if (r->m4_members[j] == id) return fail(why, XG_PARTY_BAD_MEMBERS, k, "place %d: id %d again", k + 1, id);
        }
    }
    for (int k = 0; k < count; k++) {
        int id = r->m4_members[k];
        const uint8_t* c = r->m10_characters[k];
        int loadout = c[offsetof(GameStateCharacter, m56_battleCommandLoadout)];
        if (loadout != id) {
            return fail(why, XG_PARTY_BAD_LOADOUT, k, "member %d (id %d): command loadout %d", k + 1, id, loadout);
        }
        int gear = c[offsetof(GameStateCharacter, mA0_gearNum)];
        if (gear >= GEAR_COUNT && gear != 0xFF) {
            return fail(why, XG_PARTY_BAD_GEAR, k, "member %d (id %d): Gear number %d", k + 1, id, gear);
        }
        if (id == BILLY) {
            const uint8_t* eq = c + offsetof(GameStateCharacter, m6F_equipment);
            for (int s = 0; s <= 3; s += 3) {
                if (eq[s] < LOADED_FIRST || eq[s] > LOADED_LAST) {
                    return fail(why, XG_PARTY_BAD_LOADED_AMMO, k, "member %d (Billy): loaded rounds 0x%02x (m6F_equipment[%d]), not 0x%02x-0x%02x",
                                k + 1, eq[s], s, LOADED_FIRST, LOADED_LAST);
                }
            }
        }
        unsigned hp = rd16(c + offsetof(GameStateCharacter, m4C_HP));
        unsigned maxHp = rd16(c + offsetof(GameStateCharacter, m4E_MaxHP));
        if (maxHp < 1 || maxHp > HP_MAX || hp > maxHp) {
            return fail(why, XG_PARTY_BAD_HP, k, "member %d (id %d): HP %u of %u", k + 1, id, hp, maxHp);
        }
        unsigned ep = rd16(c + offsetof(GameStateCharacter, m50_MP));
        unsigned maxEp = rd16(c + offsetof(GameStateCharacter, m52_MaxMP));
        if (maxEp > EP_MAX || ep > maxEp) {
            return fail(why, XG_PARTY_BAD_EP, k, "member %d (id %d): EP %u of %u", k + 1, id, ep, maxEp);
        }
        int32_t toNext = (int32_t)rd32(c + offsetof(GameStateCharacter, m44_expToNextLevel));
        int32_t toNext2 = (int32_t)rd32(c + offsetof(GameStateCharacter, m48_expToNextLevel2));
        if (toNext < 1 || toNext2 < 1) {
            return fail(why, XG_PARTY_BAD_EXP, k, "member %d (id %d): experience to the next levels %ld and %ld", k + 1,
                        id, (long)toNext, (long)toNext2);
        }
        int level = c[offsetof(GameStateCharacter, m62_Level)];
        int level2 = c[offsetof(GameStateCharacter, m63_Level2)];
        if (level < 1 || level > LEVEL_MAX || level2 < 1 || level2 > LEVEL_MAX) {
            return fail(why, XG_PARTY_BAD_LEVEL, k, "member %d (id %d): levels %d and %d", k + 1, id, level, level2);
        }
        int ap = r->m1FC_abilities[k][offsetof(GameStateSize20, m17_energyPerTurn)];
        if (ap < 1 || ap > AP_MAX) {
            return fail(why, XG_PARTY_BAD_AP, k, "member %d (id %d): AP per turn %d", k + 1, id, ap);
        }
        const char* bad = "";
        if (!nameOk(r->m25C_names[k], r->m1_region, codes, &bad)) {
            return fail(why, XG_PARTY_BAD_NAME, k, "member %d (id %d): name with %s", k + 1, id, bad);
        }
    }
    int at = listBad(r->m298_itemIds, r->m2C8_itemCounts, 1, ITEM_LAST);
    if (at >= 0) {
        return fail(why, XG_PARTY_BAD_ITEMS, -1, "item %d: id 0x%02x x%d", at + 1, r->m298_itemIds[at], r->m2C8_itemCounts[at]);
    }
    at = listBad(r->m2F8_ammoIds, r->m328_ammoCounts, AMMO_FIRST, AMMO_LAST);
    if (at >= 0) {
        return fail(why, XG_PARTY_BAD_AMMO, -1, "ammo %d: id 0x%02x x%d", at + 1, r->m2F8_ammoIds[at], r->m328_ammoCounts[at]);
    }
    for (int i = 0; i < XG_PARTY_AMMO_TABLE; i++) {
        if (r->m358_ammoTable[i] > AMMO_LEFT_MAX) {
            return fail(why, XG_PARTY_BAD_AMMO_TABLE, -1, "ammo-count table entry %d: %d", i, r->m358_ammoTable[i]);
        }
    }
    return ok(why);
}

int xgPartyMemberInfo(const XgPartyRecord* r, int k, XgPartyMember* out) {
    if (k < 0 || k >= r->m3_count || k >= XG_PARTY_MEMBERS) return 0;
    const uint8_t* c = r->m10_characters[k];
    out->id = r->m4_members[k];
    out->level = c[offsetof(GameStateCharacter, m62_Level)];
    out->hp = (int)rd16(c + offsetof(GameStateCharacter, m4C_HP));
    out->maxHp = (int)rd16(c + offsetof(GameStateCharacter, m4E_MaxHP));
    out->ep = (int)rd16(c + offsetof(GameStateCharacter, m50_MP));
    out->maxEp = (int)rd16(c + offsetof(GameStateCharacter, m52_MaxMP));
    return 1;
}

/* As the game decodes them (decodeCharacterNames, decodeCharacterCodes). */
int xgPartyDecodeName(const uint8_t src[XG_PARTY_NAME], const uint8_t* codes, uint8_t out[XG_PARTY_NAME]) {
    int n = 0;
    memset(out, 0, XG_PARTY_NAME);
    for (int j = 0; j < XG_PARTY_NAME; j += 2) {
        unsigned code = rd16(src + j);
        if (code == 0) break;
        if (code >= XG_PARTY_CODES) return 0;
        int a = codes[2 * code], b = codes[2 * code + 1];
        if (b == 0 || n + (a ? 2 : 1) > XG_PARTY_NAME - 1) return 0;
        if (a) out[n++] = (uint8_t)a;
        out[n++] = (uint8_t)b;
    }
    return 1;
}

/* An inventory into the battle's list: ids first..last with their counts,
 * as initBattleInventory takes them (counts above 99 as 99), without empty
 * entries and repeats, at most XG_PARTY_ITEMS. */
static void takeList(const uint8_t* ids, const uint8_t* counts, int entries, int first, int last, uint8_t* outIds,
                     uint8_t* outCounts) {
    int n = 0;
    for (int i = 0; i < entries && n < XG_PARTY_ITEMS; i++) {
        int id = ids[i], count = counts[i] > COUNT_MAX ? COUNT_MAX : counts[i];
        if (id < first || id > last || count == 0) continue;
        int seen = 0;
        for (int j = 0; j < n; j++) seen |= outIds[j] == id;
        if (seen) continue;
        outIds[n] = (uint8_t)id;
        outCounts[n++] = (uint8_t)count;
    }
}

/* Both inventories and the ammo-count table are in the tail saved verbatim. */
#define TAIL_AT(field) (offsetof(GameState, field) - CARD_SAVE_STATE_FROM)
static void takeItems(const uint8_t* tail, uint8_t* ids, uint8_t* counts) {
    takeList(tail + TAIL_AT(m2026_inventory0Ids), tail + TAIL_AT(m1F90_inventory0Counts),
             sizeof(gameState.m2026_inventory0Ids), 1, ITEM_LAST, ids, counts);
}

int xgPartyReadItems(const uint8_t* block, uint8_t counts[XG_PARTY_ITEMS]) {
    CardGameSave save;
    if (!cardGameSaveRead(block, &save)) return 0;
    uint8_t ids[XG_PARTY_ITEMS] = {0};
    uint8_t packed[XG_PARTY_ITEMS] = {0};
    takeItems(block + CARD_SAVE_STATE, ids, packed);
    memset(counts, 0, XG_PARTY_ITEMS);
    for (int i = 0; i < XG_PARTY_ITEMS && ids[i] != 0; i++) counts[ids[i] - 1] = packed[i];
    return 1;
}

/* Exactly one source, a save block or the running game. Gear equipment is
 * the same prefix in both, but the saved records are shorter. */
static int packParty(XgPartyRecord* out, const uint8_t* block, const GameState* state,
                     const int members[XG_PARTY_MEMBERS], const uint8_t* codes, XgPartyWhy* why) {
    const uint8_t *characters, *abilities, *gears, *tail;
    size_t gearSize;
    int joined;
    memset(out, 0, sizeof(*out));
    if (codes == NULL) {
        return fail(why, XG_PARTY_NO_CODES, -1, "no character-code table to %s the names with", state ? "check" : "decode");
    }
    if (state != NULL) {
        joined = state->m1D30_partyMemberBitField;
        characters = (const uint8_t*)&state->m26C_party;
        abilities = (const uint8_t*)&state->m16C0_abilities;
        gears = (const uint8_t*)&state->m978_gears;
        gearSize = sizeof(GameStateGear);
        tail = (const uint8_t*)state + CARD_SAVE_STATE_FROM;
    } else {
        CardGameSave save;
        if (!cardGameSaveRead(block, &save)) return fail(why, XG_PARTY_BAD_SAVE, -1, "not a complete save (its checksum)");
        joined = save.joined;
        characters = block + CARD_SAVE_PARTY;
        abilities = block + CARD_SAVE_ABILITIES;
        gears = block + CARD_SAVE_DATA + offsetof(MenuSaveGame, m99C_gears);
        gearSize = sizeof(MenuSaveGear);
        tail = block + CARD_SAVE_STATE;
    }
    int count = 0;
    while (count < XG_PARTY_MEMBERS && members[count] != XG_PARTY_NONE) count++;
    for (int k = 0; k < XG_PARTY_MEMBERS; k++) {
        int id = members[k];
        if (k >= count ? id != XG_PARTY_NONE : id < 0 || id > ID_MAX) {
            return fail(why, XG_PARTY_BAD_MEMBERS, k, "place %d: id %d", k + 1, id);
        }
        if (k < count && !(joined & 1 << id)) {
            return fail(why, XG_PARTY_NOT_JOINED, k, "member %d (id %d) has not joined in this %s", k + 1, id,
                        state ? "game" : "save");
        }
    }
    if (count == 0) return fail(why, XG_PARTY_BAD_MEMBERS, -1, "no members");
    out->m0_format = XG_PARTY_FORMAT;
    out->m1_region = (uint8_t)cardGameRegion();
    out->m3_count = (uint8_t)count;
    out->m8_size[0] = XG_PARTY_BYTES & 0xFF;
    out->m8_size[1] = XG_PARTY_BYTES >> 8;
    for (int k = 0; k < XG_PARTY_MEMBERS; k++) {
        if (k >= count) {
            out->m4_members[k] = XG_PARTY_NONE;
            continue;
        }
        int id = members[k];
        out->m4_members[k] = (uint8_t)id;
        memcpy(out->m10_characters[k], characters + id * XG_PARTY_RECORD, XG_PARTY_RECORD);
        memcpy(out->m1FC_abilities[k], abilities + id * XG_PARTY_ABILITY, XG_PARTY_ABILITY);
        unsigned gear = out->m10_characters[k][offsetof(GameStateCharacter, mA0_gearNum)];
        if (gear < GEAR_COUNT) {
            memcpy(out->m3B8_gearEquip[k], gears + gear * gearSize, XG_PARTY_GEAR_EQUIP);
        }
        if (state != NULL) {
            /* A longer name can have left bytes after the zero. Copy all
             * bytes if there is no zero so xgPartyCheck sees that too. */
            const uint8_t* name = state->m0_names[id];
            for (int i = 0; i < XG_PARTY_NAME && name[i] != 0; i++) out->m25C_names[k][i] = name[i];
        } else if (!xgPartyDecodeName(block + CARD_SAVE_NAMES + id * XG_PARTY_NAME, codes, out->m25C_names[k])) {
            return fail(why, XG_PARTY_BAD_NAME, k, "member %d (id %d): a name the code table cannot decode", k + 1, id);
        }
    }
    takeItems(tail, out->m298_itemIds, out->m2C8_itemCounts);
    takeList(tail + TAIL_AT(m1D9C_inventory1Ids), tail + TAIL_AT(m1D38_inventory1Counts),
             sizeof(gameState.m1D9C_inventory1Ids), AMMO_FIRST, AMMO_LAST, out->m2F8_ammoIds, out->m328_ammoCounts);
    memcpy(out->m358_ammoTable, tail + TAIL_AT(m22B8_ammoCounts), XG_PARTY_AMMO_TABLE);
    return xgPartyCheck(out, codes, why);
}

int xgPartyPack(XgPartyRecord* out, const uint8_t* block, const int members[XG_PARTY_MEMBERS], const uint8_t* codes,
                XgPartyWhy* why) {
    return packParty(out, block, NULL, members, codes, why);
}

int xgPartyPackGame(XgPartyRecord* out, const GameState* state, const int members[XG_PARTY_MEMBERS], const uint8_t* codes,
                    XgPartyWhy* why) {
    return packParty(out, NULL, state, members, codes, why);
}
