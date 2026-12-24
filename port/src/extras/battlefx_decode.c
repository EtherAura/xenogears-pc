#include "battlefx_decode.h"
#include <stdlib.h>
#include <string.h>

static uint32_t rd32(const uint8_t* p) {
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static int rd16(const uint8_t* p) {
    return p[0] | p[1] << 8;
}

int xgBattleFxModelSafe(const uint8_t* data, int size, int pc) {
    if (!data || size < 4 || pc < 0 || pc > size - 4 || data[pc] != 0xF3) return 0;
    int off = data[pc + 1] | data[pc + 2] << 8 | (int8_t)data[pc + 3] * 65536;
    if (!off) return 1; /* release the current model */
    int64_t at = (int64_t)pc + 1 + off;
    if (at < 0 || at > size - 40) return 0;
    const uint8_t* b = data + at;
    if (rd32(b + 4) & 1 || rd32(b + 8) < 1 || rd32(b + 8) > 256) return 0;
    b += 12; at += 12;
    uint32_t vertices = rd32(b + 4), count = rd32(b + 20);
    int64_t v = at + rd32(b), normal = at + rd32(b + 8), packet = at + rd32(b + 16);
    if (!vertices || vertices > 8192 || count > 8192 || v < 0 || v > size - 8LL * vertices ||
        normal < 0 || normal > size || packet < 0 || packet > size) return 0;
    /* Packet layouts read by renderCustomPolyBuffer; indices select
     * eight-byte SVECTORs in the source model. */
    static const uint8_t vi[16][4] = {
        {8,10,12,0}, {20,22,24,0}, {8,10,12,14}, {24,26,28,30},
        {16,18,20,0}, {28,30,32,0}, {20,22,24,26}, {36,38,40,42},
        {10,12,14,0}, {18,20,22,0}, {10,12,14,16}, {22,24,26,28},
        {18,22,26,0}, {18,22,26,0}, {22,26,30,34}, {22,26,30,34}
    };
    static const uint8_t words[8] = {4,7,5,9,6,9,8,12};
    for (uint32_t i = 0; i < count; i++) {
        if (packet > size - 4) return 0;
        const uint8_t* p = data + packet;
        int type = (p[3] & 0x1C) >> 2, lit = !(p[2] & 1), n = (type & 2) ? 4 : 3;
        int length = (p[1] + 1) * 4;
        if ((p[3] & 0xE0) != 0x20 || p[0] != words[type] || length < vi[type + 8 * lit][n - 1] + 2 ||
            packet > size - length) return 0;
        for (int j = 0; j < n; j++) {
            unsigned index = rd16(p + vi[type + 8 * lit][j]);
            if (index >= vertices) return 0;
        }
        if (lit) {
            /* Types 0 to 2 carry one normal, type 5 one per corner; 3, 4, 6
             * and 7 have colours or a UV at those offsets. The game takes
             * type 4's first vertex index from 16, not the table's 18: it is
             * held only to the file's end, as the game may read past the
             * declared vertices. */
            int start = (type & 1) ? 16 : 8;
            int normals = type == 5 ? 3 : type < 3 ? 1 : 0;
            for (int j = 0; j < normals; j++) {
                int pos = start + j * 4;
                if (pos + 2 > length || normal + 8LL * rd16(p + pos) > size - 8) return 0;
            }
            if (type == 4 && v + 8LL * rd16(p + 16) > size - 8) return 0;
        }
        packet += length;
    }
    return 1;
}

int xgBattleFxBundle(const uint8_t* data, int size) {
    if (!data || size < 32) return 0;
    uint32_t count = rd32(data), a = rd32(data + 4), f = rd32(data + 8), c = rd32(data + 12);
    if (count < 3 || count > 64 || 4 + 4 * count > (uint32_t)size || a < 4 + 4 * count ||
        a > (uint32_t)size - 4 || f <= a || f > (uint32_t)size - 4) return 0;
    int animations = rd16(data + a) & 63, frames = rd16(data + f) & 511;
    if (!animations || a + 2 + 2 * (uint32_t)animations > f) return 0;
    /* Palette-free controller banks contain no root frames: children use
     * the separately loaded texture/CLUT file. Bound their table by the
     * next real member instead of treating offset zero as a palette. */
    if (!c) {
        uint32_t end = size;
        if (frames || !(rd16(data + f) & 0x8000)) return 0;
        for (uint32_t i = 3; i < count; i++) {
            uint32_t next = rd32(data + 4 + 4 * i);
            if (next > f && next < end) end = next;
        }
        return f + 4 <= end;
    }
    if (c <= f || c > (uint32_t)size - 4 || f + 2 + 2 * (uint32_t)frames > c) return 0;
    int colours = rd16(data + c) * 16, palettes = rd16(data + c + 2) + 1;
    return colours <= 1024 && (colours == 0 || (uint32_t)(size - c - 4) / (2u * colours) >= (uint32_t)palettes);
}

/* The game reads a u16 at the animations' offset when it sets the bank up,
 * and the frames' header, a u16 too, for each sprite spawned from it. Only
 * those two must lie inside the file: it never reads this bank's palette. */
int xgSpriteEffectsBank(const uint8_t* data, int size) {
    if (!data || size < 16) return 0;
    uint32_t last = (uint32_t)size - 2; /* size >= 16: no wrap */
    return rd32(data + 4) <= last && rd32(data + 8) <= last;
}

int xgSpriteHeaderRead(const uint8_t* data, int size, int nativeEffects, int enemyPalette, XgSpriteHeader* out) {
    if (!data || !out || size < 16) return 0;
    uint32_t count = rd32(data), a = rd32(data + 4), f = rd32(data + 8), c = rd32(data + 12);
    uint32_t last = (uint32_t)size - 4; /* size >= 16: no wrap */
    if (count < 3 || count > (nativeEffects ? 64u : 16u) || a < 16 || a > last || f < 16 || f > last ||
        (c != 0 && c < 16) || c > last) return 0;
    out->animsAt = (int)a;
    out->framesAt = (int)f;
    out->clutAt = (int)c;
    /* Low 6 bits, capped to the entries between a + 2 and size (a <= size - 4:
     * at least one), so callers reading entry i < anims stay in the bundle. */
    out->anims = xgSpriteAnimTableCount(data, size, (int)a);
    int fh = rd16(data + f);
    out->frames = fh & 0x1FF;
    out->prebaked = (fh >> 15) & 1;
    /* No palette: the viewer's padded copy reads a zero header there. */
    int colours = c ? rd16(data + c) * 16 : 0;
    int palettes = (c ? rd16(data + c + 2) : 0) + 1;
    if (colours > 0) {
        int64_t room = (int64_t)size - c - 4, each = 2LL * colours;
        /* Some enemy slots select CLUT words in the control data after the
         * declared table; keep them when they fit. */
        if (enemyPalette >= palettes && enemyPalette < 16 && enemyPalette + 1 <= room / each) palettes = enemyPalette + 1;
        if ((int64_t)palettes * each > room) {
            palettes = (int)(room / each);
            if (palettes < 1) palettes = 1;
        }
    }
    out->colours = colours;
    out->palettes = palettes;
    return 1;
}

int xgSpriteAnimTableCount(const uint8_t* data, int size, int at) {
    /* size >= 2 keeps size - 2 from wrapping; at <= size - 2 keeps the
     * room below non-negative, so no sum here can overflow. */
    if (!data || size < 2 || at < 0 || at > size - 2) return 0;
    int count = rd16(data + at) & 0x3F, room = (size - at - 2) / 2;
    return count < room ? count : room;
}

/* The reads of uploadCharacterSprite and, for a pre-baked table (bit 15),
 * uploadCharacterSpriteSub1. Offsets are 64-bit: at may be near INT_MAX. */
int xgSpriteFrameSafe(const uint8_t* data, int size, int at, int frame) {
    if (!data || size < 2 || at < 0 || at > size - 2) return 0;
    int table = rd16(data + at), baked = table >> 15;
    if (frame < 1 || frame > (table & 0x1FF)) return 1;
    int64_t entry = (int64_t)at + 2 * frame;
    if (entry > size - 2) return 0;
    /* The record: a header, a tile reference per part, then the parts' bytes. */
    int64_t record = (int64_t)at + rd16(data + entry);
    int header = baked ? 4 : 6, each = baked ? 2 : 4;
    if (record > size - header) return 0;
    int parts = data[record] & 0x3F, place = data[record] & 0x80 ? 5 : 3;
    int64_t ref = record + header, p = ref + parts * each;
    if (p > size) return 0;
    for (int i = 0; i < parts; i++, ref += each) {
        /* Control bytes (0x80) with their operands: a group's move and turn
         * (0x40), or the part's size changes. The first other byte starts
         * the part's flags and offsets. */
        for (;;) {
            if (p >= size) return 0;
            int b = data[p];
            if (!(b & 0x80)) break;
            if (b & 0x40) p += 1 + (b & 0x20 ? 2 : 0) + (b & 0x10 ? 1 : 0);
            else p += 1 + (b & 1) + (b >> 1 & 1);
        }
        if (p > size - place) return 0;
        p += place;
        if (baked) {
            /* Flags (bit 4: a second flag byte), then the place and size in VRAM. */
            int64_t tile = (int64_t)at + rd16(data + ref);
            if (tile >= size || tile > size - (data[tile] & 0x10 ? 6 : 5)) return 0;
        } else {
            /* Width, height and depth, then the 8-bit or 4-bit pixels, sent
             * to VRAM as whole 16-bit words. */
            int64_t tile = (int64_t)at + 4 * rd16(data + ref);
            if (tile > size - 4) return 0;
            const uint8_t* t = data + tile;
            if (tile + 4 + (t[0] >> (t[2] & 1 ? 1 : 2)) * t[1] * 2 > size) return 0;
        }
    }
    return 1;
}

/* xgBattleFxModelIds' walk. A byte is marked in seen when it is queued or
 * when a run reaches it, and a marked byte is neither queued nor run into
 * again: each is walked at most once, and todo's size entries are enough. */
typedef struct ModelWalk {
    const uint8_t* data;
    int size, count;
    uint8_t* seen;
    int* todo;
} ModelWalk;

static void modelWalkPush(ModelWalk* w, int64_t at) {
    if (at < 0 || at >= w->size || w->seen[at]) return;
    w->seen[at] = 1;
    w->todo[w->count++] = (int)at;
}

/* An animation header at h: its code's offset, from h + 2, is the u16 there. */
static void modelWalkAnimation(ModelWalk* w, int64_t h) {
    if (h >= 0 && h + 4 <= w->size) modelWalkPush(w, h + 2 + rd16(w->data + h + 2));
}

/* The signed 16-bit operand at `at`, from base; -1 (nothing is there) when
 * the operand is not inside the file. */
static int64_t modelWalkTarget(const ModelWalk* w, int64_t base, int64_t at) {
    return at + 2 <= w->size ? base + (int16_t)rd16(w->data + at) : -1;
}

/* EC 46 in texture or vertex data is no request, so only code is read. */
int xgBattleFxModelIds(const uint8_t* data, int size, const uint8_t lengths[128], uint8_t used[256]) {
    memset(used, 0, 256);
    if (!data || size < 8) return 0;
    uint32_t table = rd32(data + 4);
    if (table > (uint32_t)size - 2) return 0;
    int found = 0;
    ModelWalk w = {data, size, 0, calloc((size_t)size, 1), calloc((size_t)size, sizeof(int))};
    if (w.seen && w.todo) {
        int animations = xgSpriteAnimTableCount(data, size, (int)table);
        for (int k = 0; k < animations; k++)
            modelWalkAnimation(&w, (int64_t)table + rd16(data + table + 2 + 2 * k));
    }
    while (w.count > 0) {
        int64_t pc = w.todo[--w.count];
        for (;;) {
            int op = data[pc], n = op < 0x80 ? 1 : op == 0xBE ? 3 : lengths[op - 0x80], stop = 0;
            if (!n || pc + n > size) break;
            switch (op) {
            case 0xEC:
                if (pc + 3 <= size && data[pc + 1] == 0x46 && !used[data[pc + 2]]) {
                    used[data[pc + 2]] = 1;
                    found++;
                }
                break;
            case 0xE0: /* spawns an animation */
                modelWalkAnimation(&w, modelWalkTarget(&w, pc + 1, pc + 1));
                break;
            case 0xE3: /* names one, from the op itself */
                modelWalkAnimation(&w, modelWalkTarget(&w, pc, pc + 1));
                break;
            case 0xE1: case 0xD4:
                modelWalkPush(&w, modelWalkTarget(&w, pc, pc + 1));
                stop = 1;
                break;
            case 0xE2: case 0xE4: case 0xF8: case 0xFB:
                modelWalkPush(&w, modelWalkTarget(&w, pc, pc + 1));
                break;
            case 0xFA:
                modelWalkPush(&w, modelWalkTarget(&w, pc, pc + 2));
                break;
            case 0x80: case 0x81: case 0x82: case 0x85: case 0x8E: case 0x8F:
                stop = 1;
                break;
            default:
                break;
            }
            pc += n;
            if (stop || pc >= size || w.seen[pc]) break;
            w.seen[pc] = 1;
        }
    }
    free(w.seen);
    free(w.todo);
    return found;
}

int xgBattleFxCommandSafe(const uint8_t* data, int size, int pc) {
    if (data == 0 || size < 2 || pc < 0 || pc > size - 2)
        return 0;
    int op = data[pc], id = data[pc + 1], length;
    if (op == 0xCA || op == 0xCB) {
        if (pc > size - 3) return 0;
        int64_t at = (int64_t)pc + 1 + (int16_t)rd16(data + pc + 1);
        return at >= 0 && at <= size - (op == 0xCA ? 5 : 4);
    }
    if (op == 0xFB) {
        if (pc > size - 4) return 0;
        int64_t at = (int64_t)pc + (int16_t)rd16(data + pc + 1);
        return at >= 0 && at < size;
    }
    if (op == 0xC3)
        length = 2;
    else if (op == 0xEC || op == 0xE8)
        length = 3;
    else if (op == 0xF9)
        length = 4;
    else
        return 0;
    if (pc > size - length)
        return 0;
    int args = op == 0xE8 ? 1 : length - 2; /* runtime checks the resolved stack/parameter byte */
    switch (id) {
    case 0x02:
    case 0x05:
    case 0x08:
    case 0x09:
    case 0x0A:
    case 0x0B:
    case 0x0C:
    case 0x0F:
    case 0x10:
    case 0x11: case 0x12: case 0x13: case 0x14:
    case 0x15: case 0x16:
    case 0x18:
    case 0x1B:
    case 0x1C:
    case 0x1E:
    case 0x3C:
    case 0x3F:
    case 0x42:
    case 0x43:
    case 0x48:
    case 0x4C:
    case 0x53:
    case 0x20: case 0x23: case 0x24: case 0x25: case 0x2C:
    case 0x31: case 0x32: case 0x35: case 0x36: case 0x37:
    case 0x50: case 0x51: case 0x54: case 0x57: case 0x58: case 0x59: case 0x5A:
        return 1;
    case 0x0D:
    case 0x0E:
    case 0x17:
    case 0x21:
    case 0x22:
    case 0x28:
    case 0x29:
    case 0x2A:
    case 0x2B:
    case 0x34:
    case 0x49:
    case 0x4A:
    case 0x4B:
    case 0x40:
    case 0x46: case 0x47:
        return args >= 1;
    case 0x27:
        return args >= 2; /* literal CLUT column/row deltas */
    case 0x19: case 0x1D: case 0x2D: case 0x2E: case 0x3A:
    case 0x5B: case 0x5C: case 0x5D: case 0x5E: {
        if (args < 2)
            return 0;
        int64_t at = (int64_t)pc + 2 + (int16_t)rd16(data + pc + 2);
        return at >= 0 && at <= size - 6;
    }
    default:
        return 0;
    }
}
