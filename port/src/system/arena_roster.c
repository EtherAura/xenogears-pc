/* The approved arena loadout and its native battle resources. The original
 * enemy banks keep their own scripts, tables and strings. Only the visual
 * container is repacked, so it can use the game's shared sprite loader. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "arena.h"
#include "arena_roster.h"
#include "cd/cd.h"
#include "extras/disc.h"
#include "extras/files.h"
#include "extras/sprites_enemy.h"
#include "pc_arena.h"

typedef struct {
    ArenaEnemy enemy;
    uint8_t* bank;
    uint8_t* visuals;
    int bankSize, visualSize;
    XgEnemySprite sprite;
    uint8_t portrait[PC_ARENA_BATTLE_PORTRAIT_SIZE * PC_ARENA_BATTLE_PORTRAIT_SIZE];
    uint16_t portraitPalette[256];
    int hasPortrait;
} RosterType;

typedef struct {
    RosterType type;
    int column, position, control, model;
    int replacesFootSheet;
} RosterGear;

typedef struct {
    ArenaLoadout loadout;
    RosterType types[ARENA_ROSTER_SLOTS];
    RosterGear gear[ARENA_ROSTER_SLOTS];
    uint8_t* visuals;
    int visualBytes;
    int typeCount;
    unsigned char ids[ARENA_ROSTER_SLOTS];
    unsigned char split, count, activeGears, online;
    unsigned char extraSheetRow;
    XgPartyRecord secondParty;
    unsigned char noFirstParty; /* a mixed match whose player 1 brought no saved party */
    unsigned short sheetX[ARENA_ROSTER_SLOTS], sheetY[ARENA_ROSTER_SLOTS];
    unsigned char items[2][ARENA_ROSTER_ITEMS];
} RosterAssets;

static RosterAssets roster;
extern int netplayActive(void) __attribute__((weak));

/* The asset reader belongs to Extras. Minimal builds keep the stock arena. */
extern XgDisc* xgDiscOpen(const char*, const char**) __attribute__((weak));
extern void xgDiscClose(XgDisc*) __attribute__((weak));
extern int xgDiscFileEntry(const XgDisc*, int, int) __attribute__((weak));
extern uint8_t* xgDiscReadEntry(XgDisc*, int, int*) __attribute__((weak));
extern int xgEnemySpriteGet(const uint8_t*, int, int, XgEnemySprite*) __attribute__((weak));
extern int xgTimParse(const uint8_t*, int, XgTim*) __attribute__((weak));

static unsigned u16le(const uint8_t* p) { return p[0] | (unsigned)p[1] << 8; }
static unsigned u32le(const uint8_t* p) { return u16le(p) | u16le(p + 2) << 16; }

/* Verified retail enemy bank/type IDs and their file numbers in directory 4.
 * The IDs are shared by US and Japanese discs. */
static void loadPortrait(XgDisc* disc, RosterType* type) {
    static const struct {
        uint8_t bank, type, file;
    } portraits[] = {
        {8, 0, 0x98}, {8, 1, 0x77}, {8, 2, 0x77}, /* Dan, Wiseman */
        {25, 0, 0x60}, /* Margie */
        {28, 0, 0x5D}, /* Rico */
        {45, 0, 0x60}, {45, 1, 0x71}, {45, 2, 0x70}, /* Margie, Ramsus, Miang */
        {47, 0, 0x67}, /* Big Joe */
        {51, 0, 0x63}, /* Id */
        {56, 0, 0x6F}, {56, 1, 0x6F}, {56, 2, 0x72}, /* Grahf, Executioner */
        {57, 0, 0x68}, {57, 1, 0x6B}, {57, 2, 0x6A}, {57, 3, 0x69}, /* Elements */
        {57, 4, 0x6B}, {57, 5, 0x6A},
    };
    enum {
        FieldSize = 64,
        BattleSize = PC_ARENA_BATTLE_PORTRAIT_SIZE,
        Rim = PC_ARENA_BATTLE_PORTRAIT_RIM,
        ArtSize = BattleSize - 2 * Rim
    };

    if (xgTimParse == NULL) return;
    for (unsigned i = 0; i < sizeof(portraits) / sizeof(portraits[0]); i++) {
        if (type->enemy.bank != portraits[i].bank || type->enemy.type != portraits[i].type) continue;
        int entry = xgDiscFileEntry(disc, 4, portraits[i].file);
        if (entry < 0) return;
        int bytes = 0;
        uint8_t* raw = xgDiscReadEntry(disc, entry, &bytes);
        XgTim t;
        if (raw != NULL && xgTimParse(raw, bytes, &t) && t.bpp == 8 && t.clutW == 256 &&
            t.width == FieldSize && t.imgH == FieldSize) {
            /* The dialogue faces look right. Fit them inside the battle
             * portrait rim and cache them facing left. */
            for (int y = 0; y < ArtSize; y++) {
                int sy = (2 * y + 1) * FieldSize / (2 * ArtSize);
                for (int x = 0; x < ArtSize; x++) {
                    int sx = (2 * x + 1) * FieldSize / (2 * ArtSize);
                    type->portrait[(y + Rim) * BattleSize + Rim + ArtSize - 1 - x] = t.pixels[sy * FieldSize + sx];
                }
            }
            for (int c = 0; c < 256; c++) {
                type->portraitPalette[c] = u16le((const uint8_t*)t.clut + 2 * c);
            }
            type->hasPortrait = 1;
        }
        free(raw);
        return;
    }
}

static void put32(uint8_t* p, unsigned value) {
    p[0] = value;
    p[1] = value >> 8;
    p[2] = value >> 16;
    p[3] = value >> 24;
}

static void freeAssets(RosterAssets* a) {
    for (int i = 0; i < a->typeCount; i++) {
        free(a->types[i].bank);
        free(a->types[i].visuals);
    }
    for (int i = 0; i < ARENA_ROSTER_SLOTS; i++) {
        free(a->gear[i].type.bank);
        free(a->gear[i].type.visuals);
    }
    free(a->visuals);
    memset(a, 0, sizeof(*a));
}

void pcArenaRosterClear(void) {
    freeAssets(&roster);
}

static int refused(const char** why, const char* message) {
    if (why != NULL) *why = message;
    return 0;
}

static int readType(XgDisc* disc, ArenaEnemy id, RosterType* type, int gear) {
    int bankEntry = xgDiscFileEntry(disc, 0x0D, 2 + 2 * id.bank);
    int visualEntry = xgDiscFileEntry(disc, 0x0D, 3 + 2 * id.bank);

    if (id.type >= 8 || bankEntry < 0 || visualEntry < 0) return 0;
    type->enemy = id;
    type->bank = xgDiscReadEntry(disc, bankEntry, &type->bankSize);
    type->visuals = xgDiscReadEntry(disc, visualEntry, &type->visualSize);
    if (type->bank == NULL || type->bankSize < 0x32 + (id.type + 1) * 0x170 ||
        xgEnemySpriteGet(type->visuals, type->visualSize, id.type, &type->sprite) != (gear ? -1 : 1)) return 0;

    const uint8_t* b = type->bank;
    unsigned strings = u16le(b + 0x30);
    unsigned script = u16le(b + 2 * id.type);
    const uint8_t* record = b + 0x32 + id.type * 0x170;
    return strings + 4 <= (unsigned)type->bankSize && script + 8 <= strings &&
           script >= (unsigned)(0x32 + (id.type + 1) * 0x170) &&
           (gear ? u32le(record + 0xA4 + 0x64) != 0 : u16le(record + 0x4e) != 0);
}

static int addType(RosterAssets* a, XgDisc* disc, ArenaEnemy id) {
    for (int i = 0; i < a->typeCount; i++) {
        if (a->types[i].enemy.bank == id.bank && a->types[i].enemy.type == id.type) return i;
    }
    int i = a->typeCount++;
    return readType(disc, id, &a->types[i], 0) ? i : -1;
}

static int readGear(XgDisc* disc, ArenaEnemy id, RosterGear* gear) {
    if (!readType(disc, id, &gear->type, 1)) return 0;
    const uint8_t* raw = gear->type.visuals;
    const uint8_t* entry = raw + 8 + 12 * id.type;
    unsigned controlEnd = u32le(raw + 4);
    unsigned control = u32le(entry);
    unsigned model = u32le(entry + 4);
    if (model < 8) {
        if (model >= id.type) return 0;
        entry = raw + 8 + 12 * model;
        if (entry[8] == 0) return 0;
        control = u32le(entry);
        model = u32le(entry + 4);
    }
    if (control < 8 + 12u * raw[0] || control >= controlEnd ||
        model < controlEnd || model >= (unsigned)gear->type.visualSize) return 0;
    gear->control = control;
    gear->model = model;
    return 1;
}

/* Anima Relic 1's arena ends before x=0x2C0 in the upper row, and the
 * battle UI starts at x=0x380 there. Make those three whole pages available
 * to foot-only enemy matches. Keep every sheet contiguous for its native
 * animation UVs and leave the lower row's effects and text pages alone. */
static int placeAnimaSheets(RosterAssets* a, const int* sheetId, const int* widths, int sheets, int columns) {
    enum { AnimaRelic1 = 32, UpperPages = 3 };
    int lowerPages = 7 - a->loadout.mixed;
    if ((!a->split && !a->loadout.mixed) || a->loadout.stage != AnimaRelic1 ||
        columns > lowerPages + UpperPages) return 0;

    for (unsigned mask = 1; mask < (1u << sheets); mask++) {
        int upper = 0;
        for (int s = 0; s < sheets; s++) {
            if (mask & (1u << s)) upper += widths[s];
        }
        if (upper > UpperPages || columns - upper > lowerPages) continue;

        int x[ARENA_ROSTER_SLOTS];
        int next[2] = {0x140 + a->loadout.mixed * 0x40, 0x2C0};
        for (int s = 0; s < sheets; s++) {
            int row = (mask >> s) & 1;
            x[s] = next[row];
            next[row] += widths[s] * 0x40;
        }
        for (int i = 0; i < a->typeCount; i++) {
            a->sheetX[i] = x[sheetId[i]];
            a->sheetY[i] = (mask & (1u << sheetId[i])) ? 0 : 0x100;
        }
        a->extraSheetRow = 1;
        return 1;
    }
    return 0;
}

static int packVisuals(RosterAssets* a, const char** why) {
    int header = 8 + 12 * a->typeCount;
    int controls = header;
    int sheets = 0;
    int columns = 0;
    int source[ARENA_ROSTER_SLOTS], sheetId[ARENA_ROSTER_SLOTS], sheetColumn[ARENA_ROSTER_SLOTS];
    int widths[ARENA_ROSTER_SLOTS];
    int spriteCount = 0;
    int instances[ARENA_ROSTER_SLOTS] = {0};
    for (int i = 0; i < a->typeCount; i++) {
        const RosterType* type = &a->types[i];
        const uint8_t* sheet = type->visuals + type->sprite.sheetOffset;
        controls += type->sprite.bundleSize;
        source[i] = i;
        for (int j = 0; j < i; j++) {
            const RosterType* previous = &a->types[j];
            if (previous->sprite.sheetSize == type->sprite.sheetSize &&
                memcmp(sheet, previous->visuals + previous->sprite.sheetOffset, (size_t)type->sprite.sheetSize) == 0) {
                source[i] = j;
                break;
            }
        }
        if (source[i] != i) {
            sheetId[i] = sheetId[source[i]];
            continue;
        }
        sheetId[i] = spriteCount++;
        sheetColumn[sheetId[i]] = columns;
        sheets += type->sprite.sheetSize;
        widths[sheetId[i]] = u32le(sheet);
        columns += widths[sheetId[i]];
    }
    for (int i = 0; i < a->count; i++) instances[sheetId[a->ids[i]]]++;
    for (int i = 0; i < a->count; i++) {
        if (a->gear[i].type.bank == NULL) continue;
        /* A solo pilot frees its sprite strip as soon as it calls. Copies
         * still on foot need the original strip until they leave the fight. */
        int id = sheetId[a->ids[i]];
        a->gear[i].replacesFootSheet = instances[id] == 1;
        a->gear[i].column = instances[id] == 1 ? sheetColumn[id] : columns++;
    }
    if (columns > 7 - a->loadout.mixed && !placeAnimaSheets(a, sheetId, widths, spriteCount, columns))
        return refused(why, "The combined sprites and Gear slots exceed this arena's texture space.");
    a->visualBytes = controls + sheets;
    a->visuals = calloc(1, (size_t)a->visualBytes);
    if (a->visuals == NULL) return refused(why, "The enemy visuals could not be allocated.");
    a->visuals[0] = a->typeCount;
    a->visuals[1] = a->loadout.mixed; /* column 0 holds the saved P2 sprites */
    put32(a->visuals + 4, (unsigned)controls);
    int controlAt = header;
    int sheetAt = controls;
    for (int i = 0; i < a->typeCount; i++) {
        const RosterType* type = &a->types[i];
        const XgEnemySprite* s = &type->sprite;
        uint8_t* entry = a->visuals + 8 + 12 * i;
        put32(entry, (unsigned)controlAt);
        put32(entry + 4, source[i] == i ? (unsigned)sheetAt : (unsigned)sheetId[i]);
        entry[11] = s->palette;
        memcpy(a->visuals + controlAt, type->visuals + s->bundleOffset, (size_t)s->bundleSize);
        controlAt += s->bundleSize;
        if (source[i] == i) {
            memcpy(a->visuals + sheetAt, type->visuals + s->sheetOffset, (size_t)s->sheetSize);
            sheetAt += s->sheetSize;
        }
    }
    return 1;
}

static int validStats(const unsigned short stats[ARENA_ROSTER_STATS]) {
    for (int i = 0; i < ARENA_ROSTER_STATS; i++) {
        if (stats[i] < 25 || stats[i] > 400) return 0;
    }
    return 1;
}

static int prepare(RosterAssets* a, const ArenaLoadout* loadout, const char* path, const char** why) {
    int total = loadout->side[0].count + loadout->side[1].count;
    if (loadout->mixed > 1 || loadout->side[0].count > 3 || (!loadout->mixed && loadout->side[1].count == 0) ||
        total == 0 || total > ARENA_ROSTER_SLOTS ||
        loadout->side[1].count > 5) return refused(why, "Choose up to three enemies for Player 1 and one to five for Player 2.");
    int validStage = 0;
    for (int i = 0; i < pcArenaStageCount(); i++) {
        validStage |= pcArenaStageId(i) == loadout->stage;
    }
    if (!validStage) return refused(why, "Choose an arena.");
    for (int side = 0; side < 2; side++) {
        for (int i = 0; i < loadout->side[side].count; i++) {
            if (!validStats(loadout->side[side].multiplier[i]))
                return refused(why, "Enemy stat multipliers must be between 25 and 400 percent.");
        }
    }
    if (xgDiscOpen == NULL || xgEnemySpriteGet == NULL) return refused(why, "The roster uses the Extras disc reader.");
    XgDisc* disc = path == NULL ? NULL : xgDiscOpen(path, NULL);
    if (disc == NULL) return refused(why, "The current Xenogears disc could not be read.");
    a->loadout = *loadout;
    a->split = loadout->side[0].count;
    if (a->split != 0 || loadout->mixed) {
        a->loadout.callGear = a->loadout.startInGear = a->loadout.allowExitGear = 0;
    }
    for (int side = 0; side < 2; side++) {
        for (int i = 0; i < loadout->side[side].count; i++) {
            int id = addType(a, disc, loadout->side[side].enemy[i]);
            if (id < 0) {
                xgDiscClose(disc);
                return refused(why, "An enemy has no compatible on-foot battle record.");
            }
            RosterGear* gear = &a->gear[a->count];
            if ((a->loadout.callGear || a->loadout.startInGear) && (loadout->side[side].gearSlots & (1 << i))) {
                if (!readGear(disc, loadout->side[side].gear[i], gear)) {
                    xgDiscClose(disc);
                    return refused(why, "An assigned Gear has no compatible battle record.");
                }
                gear->position = i;
            }
            a->ids[a->count++] = id;
        }
    }
    for (int i = 0; i < a->typeCount; i++) loadPortrait(disc, &a->types[i]);
    xgDiscClose(disc);
    return packVisuals(a, why);
}

void pcArenaLoadoutChanged(ArenaLoadoutReview* review) { review->ready = 0; }

int pcArenaLoadoutReady(const ArenaLoadoutReview* review) {
    if (review->ready != 3) return 0;
    return memcmp(&review->current, &review->approved[0], sizeof(review->current)) == 0 &&
           memcmp(&review->current, &review->approved[1], sizeof(review->current)) == 0;
}

int pcArenaLoadoutApprove(ArenaLoadoutReview* review, int player, int approve) {
    if (player < 0 || player > 1) return 0;
    unsigned mask = 1u << player;
    if (approve) {
        memcpy(&review->approved[player], &review->current, sizeof(review->current));
        review->ready |= mask;
    } else {
        review->ready &= ~mask;
    }
    return pcArenaLoadoutReady(review);
}

static int validLoadout(const ArenaLoadout* loadout, const int party[3]) {
    int members = 0;
    if (loadout->mixed > 1 || loadout->side[0].count > 3 || (!loadout->mixed && loadout->side[1].count == 0) ||
        loadout->side[1].count > 5 ||
        loadout->stage >= 75 || loadout->callGear > 1 || party[0] == 255) return 0;
    if (loadout->startInGear > 1 || loadout->allowExitGear > 1) return 0;
    if (loadout->mixed && (loadout->callGear || loadout->startInGear || loadout->allowExitGear)) return 0;
    for (int i = 0; i < 3; i++) {
        if (party[i] == 255) continue;
        if (party[i] < 0 || party[i] > 10 || (members & (1 << party[i]))) return 0;
        members |= 1 << party[i];
    }
    for (int side = 0; side < 2; side++) {
        const ArenaEnemyTeam* team = &loadout->side[side];
        if (team->gearSlots >= (1u << team->count) || (loadout->mixed && team->gearSlots)) return 0;
        for (int i = 0; i < ARENA_ROSTER_ITEMS; i++) {
            /* a mixed side with a saved party has that party's own items: pcArenaRosterCheckMixed */
            if (team->items[i] > 99 || (team->count == 0 && team->items[i] != 0)) return 0;
        }
        for (int i = 0; i < team->count; i++) {
            if (!validStats(team->multiplier[i])) return 0;
            if (team->enemy[i].type >= 8 || ((team->gearSlots & (1 << i)) && team->gear[i].type >= 8)) return 0;
        }
    }
    return 1;
}

static char encodeHexDigit(unsigned int digit) {
    return (char)(digit < 10 ? '0' + digit : 'a' + digit - 10);
}

int pcArenaLoadoutEncode(const ArenaLoadout* loadout, const int party[3], char code[ARENA_LOADOUT_CODE]) {
    uint8_t bytes[ARENA_LOADOUT_CODE / 2];
    int n = 0;
    if (!validLoadout(loadout, party)) return 0;
    unsigned flags = loadout->startInGear | (loadout->allowExitGear << 1) | (loadout->mixed << 4);
    for (int side = 0; side < 2; side++) {
        for (int i = 0; i < ARENA_ROSTER_ITEMS; i++) {
            if (loadout->side[side].items[i] != 0) flags |= 4u << side;
        }
    }
    int usesAssignedGears = loadout->callGear || loadout->startInGear;
    bytes[n++] = loadout->mixed ? 4 : 3;
    bytes[n++] = loadout->stage;
    bytes[n++] = loadout->callGear;
    for (int i = 0; i < 3; i++) bytes[n++] = party[i];
    for (int side = 0; side < 2; side++) {
        const ArenaEnemyTeam* team = &loadout->side[side];
        bytes[n++] = team->count;
        bytes[n++] = usesAssignedGears ? team->gearSlots : 0;
        for (int i = 0; i < team->count; i++) {
            bytes[n++] = team->enemy[i].bank;
            bytes[n++] = team->enemy[i].type;
            for (int stat = 0; stat < ARENA_ROSTER_STATS; stat++) {
                bytes[n++] = team->multiplier[i][stat] & 0xff;
                bytes[n++] = team->multiplier[i][stat] >> 8;
            }
            if (usesAssignedGears && (team->gearSlots & (1 << i))) {
                bytes[n++] = team->gear[i].bank;
                bytes[n++] = team->gear[i].type;
            }
        }
    }
    bytes[n++] = flags;
    for (int side = 0; side < 2; side++) {
        if (!(flags & (4u << side))) continue;
        memcpy(bytes + n, loadout->side[side].items, ARENA_ROSTER_ITEMS);
        n += ARENA_ROSTER_ITEMS;
    }
    for (int i = 0; i < n; i++) {
        code[2 * i] = encodeHexDigit(bytes[i] >> 4);
        code[2 * i + 1] = encodeHexDigit(bytes[i] & 15);
    }
    code[n * 2] = 0;
    return n * 2;
}

static int hexDigit(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

int pcArenaLoadoutDecode(const char* code, ArenaLoadout* loadout, int party[3]) {
    uint8_t bytes[ARENA_LOADOUT_CODE / 2];
    int length = strlen(code);
    int at = 0;
    ArenaLoadout decoded = {0};
    if (length < 12 || length >= ARENA_LOADOUT_CODE || (length & 1)) return 0;
    length /= 2;
    for (int i = 0; i < length; i++) {
        int high = hexDigit(code[i * 2]), low = hexDigit(code[i * 2 + 1]);
        if (high < 0 || low < 0) return 0;
        bytes[i] = high * 16 + low;
    }
    unsigned version = bytes[at++];
    if (version < 1 || version > 4) return 0;
    decoded.stage = bytes[at++];
    decoded.callGear = bytes[at++];
    for (int i = 0; i < 3; i++) party[i] = bytes[at++];
    for (int side = 0; side < 2; side++) {
        ArenaEnemyTeam* team = &decoded.side[side];
        unsigned short shared[ARENA_ROSTER_STATS];
        if (at + 2 > length) return 0;
        team->count = bytes[at++];
        team->gearSlots = bytes[at++];
        if (team->count > ARENA_ROSTER_SLOTS) return 0;
        if (version < 3) {
            if (at + 2 * ARENA_ROSTER_STATS > length) return 0;
            for (int stat = 0; stat < ARENA_ROSTER_STATS; stat++, at += 2) shared[stat] = u16le(bytes + at);
            if (!validStats(shared)) return 0;
        }
        for (int i = 0; i < team->count; i++) {
            if (at + 2 > length) return 0;
            team->enemy[i] = (ArenaEnemy){bytes[at], bytes[at + 1]};
            at += 2;
            if (version < 3) {
                memcpy(team->multiplier[i], shared, sizeof shared);
            } else {
                if (at + 2 * ARENA_ROSTER_STATS > length) return 0;
                for (int stat = 0; stat < ARENA_ROSTER_STATS; stat++, at += 2)
                    team->multiplier[i][stat] = u16le(bytes + at);
            }
            if (team->gearSlots & (1 << i)) {
                if (at + 2 > length) return 0;
                team->gear[i] = (ArenaEnemy){bytes[at], bytes[at + 1]};
                at += 2;
            }
        }
    }
    if (version >= 2) {
        if (at == length) return 0;
        unsigned flags = bytes[at++];
        if (flags & ~(version >= 4 ? 31u : 15u)) return 0;
        decoded.startInGear = flags & 1;
        decoded.allowExitGear = (flags >> 1) & 1;
        decoded.mixed = (flags >> 4) & 1;
        for (int side = 0; side < 2; side++) {
            if (!(flags & (4u << side))) continue;
            if (at + ARENA_ROSTER_ITEMS > length) return 0;
            memcpy(decoded.side[side].items, bytes + at, ARENA_ROSTER_ITEMS);
            at += ARENA_ROSTER_ITEMS;
        }
    }
    if (!decoded.callGear && !decoded.startInGear && (decoded.side[0].gearSlots || decoded.side[1].gearSlots)) return 0;
    if (at != length || !validLoadout(&decoded, party)) return 0;
    *loadout = decoded;
    return 1;
}

int pcArenaRosterPack(const char* code, const XgPartyRecord* party, const XgPartyRecord* second,
                      unsigned char packet[ARENA_ROSTER_PACKET]) {
    size_t bytes = strlen(code) + 1;
    if (bytes > ARENA_LOADOUT_CODE) return 0;
    memcpy(packet, code, bytes);
    if (party != NULL) {
        memcpy(packet + bytes, party, sizeof *party);
        bytes += sizeof *party;
    }
    if (second != NULL) {
        if (party == NULL) return 0;
        memcpy(packet + bytes, second, sizeof *second);
        bytes += sizeof *second;
    }
    return (int)bytes;
}

int pcArenaRosterUnpack(const unsigned char* packet, int bytes, const unsigned char* codes,
                        char code[ARENA_LOADOUT_CODE], XgPartyRecord* record, XgPartyRecord* second) {
    if (bytes <= 0 || bytes > ARENA_ROSTER_PACKET) return 0;
    const unsigned char* end = memchr(packet, 0, (size_t)bytes);
    if (end == NULL || end - packet >= ARENA_LOADOUT_CODE) return 0;
    int textBytes = (int)(end - packet) + 1;
    int recordBytes = bytes - textBytes;
    ArenaLoadout roster;
    int party[3];
    memcpy(code, packet, (size_t)textBytes);
    if (!pcArenaLoadoutDecode(code, &roster, party)) return 0;
    memset(record, 0, sizeof *record);
    if (second != NULL) memset(second, 0, sizeof *second);
    if (!roster.mixed && roster.side[0].count != 0) return recordBytes == 0;
    int finalMixed = roster.mixed && second != NULL;
    if (recordBytes != (int)sizeof *record * (1 + finalMixed)) return 0;
    memcpy(record, end + 1, sizeof *record);
    if (xgPartyCheck(record, codes, NULL) != XG_PARTY_OK) return 0;
    for (int i = 0; i < 3; i++) {
        if (party[i] != record->m4_members[i]) return 0;
    }
    if (finalMixed) {
        memcpy(second, end + 1 + sizeof *record, sizeof *second);
        return codes != NULL && pcArenaRosterCheckMixed(&roster, record, second, codes);
    }
    return 1;
}

int pcArenaRosterOnline(const ArenaLoadout* loadout, const char* disc, const char** why) {
    RosterAssets next = {0};
    if (loadout->mixed) return refused(why, "Both saved parties are required for a mixed match.");
    if (!prepare(&next, loadout, disc, why)) {
        freeAssets(&next);
        return 0;
    }
    next.online = 1;
    freeAssets(&roster);
    roster = next;
    return 1;
}

/* One side of a mixed match may bring no saved party, only enemies (xg-9rjj.8): its record is then all zeros
 * (no members) and its team has an enemy at least. The other side has its saved characters: with none on
 * either side the match is the Custom teams page's. Player 1's side without characters has the story party
 * hidden, as an enemy-teams match has it (pcArenaRosterEnemyTeams). */
static int noParty(const XgPartyRecord* record) {
    static const XgPartyRecord none;
    return memcmp(record, &none, sizeof none) == 0;
}

int pcArenaRosterCheckMixed(const ArenaLoadout* loadout, const XgPartyRecord* first, const XgPartyRecord* second,
                           const unsigned char* codes) {
    if (!loadout->mixed || first == NULL || second == NULL) return 0;
    int none1 = noParty(first), none2 = noParty(second);
    int ids[3] = {none1 ? 0 : first->m4_members[0], none1 ? 2 : first->m4_members[1],
                  none1 ? 255 : first->m4_members[2]}; /* none: the hidden story party, as arena.cpp gives it */
    /* a side's own item list is for a side without a saved party: the others use their save's */
    for (int i = 0; i < ARENA_ROSTER_ITEMS; i++) {
        if ((!none1 && loadout->side[0].items[i] != 0) || (!none2 && loadout->side[1].items[i] != 0)) return 0;
    }
    return validLoadout(loadout, ids) && !(none1 && none2) &&
           (none1 ? loadout->side[0].count != 0 : xgPartyCheck(first, codes, NULL) == XG_PARTY_OK) &&
           (none2 ? loadout->side[1].count != 0 : xgPartyCheck(second, codes, NULL) == XG_PARTY_OK) &&
           first->m3_count + loadout->side[0].count <= 3 &&
           second->m3_count + loadout->side[1].count <= 5 &&
           loadout->side[0].count + loadout->side[1].count != 0;
}

int pcArenaRosterMixedOnline(const ArenaLoadout* loadout, const XgPartyRecord* first, const XgPartyRecord* second,
                            const char* disc, const char** why) {
    uint8_t codes[XG_PARTY_CODE_TABLE];
    /* online each player brings a save: a side of enemies only is a local match's */
    if (first == NULL || first->m3_count == 0 || second == NULL || second->m3_count == 0 ||
        !xgPartyImageCodes(disc, codes) || !pcArenaRosterCheckMixed(loadout, first, second, codes))
        return refused(why, "The mixed teams need valid saved parties and must fit their battle slots.");
    RosterAssets next = {0};
    if (!prepare(&next, loadout, disc, why)) {
        freeAssets(&next);
        return 0;
    }
    next.secondParty = *second;
    next.online = 1;
    freeAssets(&roster);
    roster = next;
    return 1;
}

int pcArenaRosterStart(const ArenaLoadoutReview* review, const char** why) {
    if (!pcArenaLoadoutReady(review)) return refused(why, "Both players must approve the loadout.");
    if (!pcArenaMatchAvailable(why)) return 0;
    const ArenaLoadoutChoice* chosen = &review->current;
    RosterAssets next = {0};
    if (chosen->loadout.mixed) {
        uint8_t codes[XG_PARTY_CODE_TABLE];
        if (!xgPartyGameCodes(codes) ||
            !pcArenaRosterCheckMixed(&chosen->loadout, &chosen->record, &chosen->secondRecord, codes))
            return refused(why, "The mixed teams need valid saved parties and must fit their battle slots.");
        next.secondParty = chosen->secondRecord;
        next.noFirstParty = chosen->record.m3_count == 0;
    }
    if (!prepare(&next, &chosen->loadout, cdSwapPath(0), why)) {
        freeAssets(&next);
        return 0;
    }
    freeAssets(&roster);
    roster = next;
    int started = chosen->record.m3_count != 0
                      ? pcArenaMatchStartSaved(ARENA_MATCH_ROSTER, 2, 13, &chosen->record)
                      : pcArenaMatchStart(ARENA_MATCH_ROSTER, 2, 13, chosen->party, chosen->fromSave);
    if (!started) {
        pcArenaRosterClear();
        return refused(why, "The match could not start.");
    }
    return 1;
}

int pcArenaRosterActive(void) {
    return roster.count != 0 && (roster.online ? netplayActive != NULL && netplayActive()
                                               : pcArenaMatchKind() == ARENA_MATCH_ROSTER);
}

int pcArenaRosterSide(int entity) {
    if (entity < 3) return 0;
    int first = pcArenaRosterFirstEnemy();
    return !pcArenaRosterActive() || entity < first || entity - first >= roster.split;
}

int pcArenaRosterMixed(void) { return pcArenaRosterActive() && roster.loadout.mixed; }

int pcArenaRosterFirstEnemy(void) { return 3 + (pcArenaRosterMixed() ? roster.secondParty.m3_count : 0); }

/* A mixed match's side that brought no saved party: its fighters are its enemies, its items the team's own. */
int pcArenaRosterNoParty(int side) {
    return pcArenaRosterMixed() && (side == 0 ? roster.noFirstParty : roster.secondParty.m3_count == 0);
}

const XgPartyRecord* pcArenaRosterSecondParty(void) {
    return pcArenaRosterMixed() ? &roster.secondParty : NULL;
}

/* Player 1's side is enemies only, the story party hidden: an enemy-teams match, or a mixed one whose player 1
 * brought no saved party. */
int pcArenaRosterEnemyTeams(void) {
    return pcArenaRosterActive() && roster.split != 0 && (!roster.loadout.mixed || roster.noFirstParty);
}

int pcArenaRosterConfig(unsigned char* config) {
    if (!pcArenaRosterActive()) return 0;
    unsigned char party[3], places[3];
    pcVersusStage(party, places);
    unsigned char position = places[0] & 0x7F;
    roster.activeGears = 0;
    for (int side = 0; side < 2; side++) {
        memcpy(roster.items[side], roster.loadout.side[side].items, ARENA_ROSTER_ITEMS);
    }
    config[1] = (config[1] & ~0x60) | (roster.loadout.callGear || roster.loadout.startInGear ? 0x80 : 0xC0);
    config[2] = roster.loadout.stage;
    config[3] = 0;
    memcpy(config + 4, party, 3);
    int saved = pcArenaRosterFirstEnemy() - 3;
    int placeholder = config[8] & 0x7F;
    for (int i = 0; i < ARENA_ROSTER_SLOTS; i++) {
        int enemy = i - saved;
        config[8+i] = enemy < 0 ? placeholder : enemy < roster.count ? roster.ids[enemy] : 0x7F;
        config[16+i] = 0;
        config[24+i] = enemy >= 0 && enemy < roster.split ? (party[0] & 0x7F) | 0x80 : position;
    }
    return 1;
}

int pcArenaRosterStage(void) { return pcArenaRosterActive() ? roster.loadout.stage + 1 : 0; }

const unsigned char* pcArenaRosterBank(int slot, int* bank, int* type) {
    int i = slot - pcArenaRosterFirstEnemy();
    if (!pcArenaRosterActive() || i < 0 || i >= roster.count) return NULL;
    const RosterType* entry = roster.activeGears & (1 << i) ? &roster.gear[i].type : &roster.types[roster.ids[i]];
    *bank = entry->enemy.bank;
    *type = entry->enemy.type;
    return entry->bank;
}

const unsigned char* pcArenaRosterPortrait(int slot, const unsigned short** palette) {
    int i = slot - pcArenaRosterFirstEnemy();
    if (!pcArenaRosterActive() || i < 0 || i >= roster.count) return NULL;
    const RosterType* type = &roster.types[roster.ids[i]];
    if (!type->hasPortrait) return NULL;
    if (palette != NULL) *palette = type->portraitPalette;
    return type->portrait;
}

const unsigned char* pcArenaRosterVisuals(int* bytes) {
    if (!pcArenaRosterActive()) return NULL;
    *bytes = roster.visualBytes;
    return roster.visuals;
}

int pcArenaRosterSpriteLocation(int type, int* x, int* y) {
    if (!roster.extraSheetRow || !pcArenaRosterActive() || type < 0 || type >= roster.typeCount) return 0;
    *x = roster.sheetX[type];
    *y = roster.sheetY[type];
    return 1;
}

int pcArenaRosterMultiplier(int slot, int stat) {
    int index = slot - pcArenaRosterFirstEnemy();
    if (!pcArenaRosterActive() || index < 0 || index >= roster.count || stat < 0 || stat >= ARENA_ROSTER_STATS) return 0;
    int side = index >= roster.split;
    return roster.loadout.side[side].multiplier[index - (side ? roster.split : 0)][stat];
}

int pcArenaRosterGear(int slot, const unsigned char** controls, const unsigned char** model, int* x, int* position) {
    if (!pcArenaRosterActive() || slot < 3 || slot >= roster.count + 3 ||
        (roster.activeGears & (1 << (slot - 3)))) return 0;
    const RosterGear* gear = &roster.gear[slot - 3];
    if (gear->type.bank == NULL) return 0;
    if (controls != NULL) *controls = gear->type.visuals + gear->control;
    if (model != NULL) *model = gear->type.visuals + gear->model;
    if (x != NULL) *x = 0x140 + gear->column * 64;
    if (position != NULL) *position = gear->position;
    return 1;
}

void pcArenaRosterGearActivated(int slot) { roster.activeGears |= 1 << (slot - 3); }

void pcArenaRosterGearDeactivated(int slot) { roster.activeGears &= ~(1 << (slot - 3)); }

const void* pcArenaRosterFootSheet(int slot) {
    int i = slot - 3;
    if (!roster.gear[i].replacesFootSheet) return NULL;
    const RosterType* foot = &roster.types[roster.ids[i]];
    return foot->visuals + foot->sprite.sheetOffset;
}

int pcArenaRosterCallGear(void) { return pcArenaRosterActive() && roster.loadout.callGear; }

int pcArenaRosterExitGear(void) { return pcArenaRosterActive() && roster.loadout.allowExitGear; }

int pcArenaRosterStartInGear(void) { return pcArenaRosterActive() && roster.loadout.startInGear; }

int pcArenaRosterCanExitGear(int slot) {
    return pcArenaRosterExitGear() && slot >= 3 && slot < roster.count + 3 &&
           (roster.activeGears & (1 << (slot - 3))) != 0;
}

const unsigned char* pcArenaRosterItemCounts(int side) {
    return pcArenaRosterActive() ? roster.items[side] : NULL;
}

void pcArenaRosterUseItem(int side, int item) {
    unsigned char* count = &roster.items[side][item - 1];
    if (*count) --*count;
}
