/*
 * The save states' compression and a body's chunks (statecodec.h). Greedy LZ77: each position's
 * first four bytes are looked up in a hash table of the positions seen; a
 * hit within 64 KB is extended as far as it goes. Long stretches without a
 * hit are crossed in growing steps, so data that does not pack costs little.
 */

#include "statecodec.h"

#include <string.h>

#define MIN_MATCH 4
#define MAX_DISTANCE 65535
#define HASH_BITS 14
#define TAIL 5       /* the last bytes of a block are always literals */
#define MIN_PACK 16  /* shorter blocks are stored */

static uint32_t read32(const uint8_t* p) {
    uint32_t v;
    memcpy(&v, p, 4);
    return v;
}

static uint64_t read64(const uint8_t* p) {
    uint64_t v;
    memcpy(&v, p, 8);
    return v;
}

static void put32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static uint32_t get32(const uint8_t* p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint32_t hash4(uint32_t v) {
    return (v * 2654435761u) >> (32 - HASH_BITS);
}

size_t statePackBound(size_t n) {
    size_t blocks = (n + STATE_PACK_BLOCK - 1) / STATE_PACK_BLOCK;
    return n + 8 * (blocks ? blocks : 1);
}

/* An extra length (a count past 15) in bytes; 0 when it does not fit. */
static int putLength(uint8_t* out, size_t* op, size_t cap, size_t n) {
    while (n >= 255) {
        if (*op >= cap) {
            return 0;
        }
        out[(*op)++] = 255;
        n -= 255;
    }
    if (*op >= cap) {
        return 0;
    }
    out[(*op)++] = (uint8_t)n;
    return 1;
}

/* One sequence: the literals in[from..to), then (if len) a match. */
static int putSequence(uint8_t* out, size_t* op, size_t cap, const uint8_t* lit, size_t nlit, size_t distance,
                       size_t len) {
    if (*op >= cap) {
        return 0;
    }
    size_t token = (*op)++;
    size_t m = len ? len - MIN_MATCH : 0;
    out[token] = (uint8_t)((nlit < 15 ? nlit : 15) << 4 | (m < 15 ? m : 15));
    if (nlit >= 15 && !putLength(out, op, cap, nlit - 15)) {
        return 0;
    }
    if (*op + nlit > cap) {
        return 0;
    }
    memcpy(out + *op, lit, nlit);
    *op += nlit;
    if (len == 0) {
        return 1;
    }
    if (*op + 2 > cap) {
        return 0;
    }
    out[(*op)++] = (uint8_t)distance;
    out[(*op)++] = (uint8_t)(distance >> 8);
    return m < 15 || putLength(out, op, cap, m - 15);
}

/* Packs a block into at most cap bytes; 0 when it does not get under cap. */
static size_t packBlock(const uint8_t* in, size_t n, uint8_t* out, size_t cap, uint32_t* local, uint32_t base) {
    size_t ip = 0, anchor = 0, op = 0;
    unsigned misses = 0;

    if (n < MIN_PACK) {
        return 0;
    }
    /* Fast path for all-zero blocks (common in memory images and sparse deltas):
     * emit 1 literal zero + one distance-1 match covering [1, n - TAIL) + TAIL zeros. */
    if (read64(in) == 0) {
        size_t z = 8;
        while (z + 8 <= n && read64(in + z) == 0) {
            z += 8;
        }
        while (z < n && in[z] == 0) {
            z++;
        }
        if (z == n) {
            size_t matchLen = n - TAIL - 1;
            if (!putSequence(out, &op, cap, in, 1, 1, matchLen)) {
                return 0;
            }
            if (!putSequence(out, &op, cap, in + n - TAIL, TAIL, 0, 0)) {
                return 0;
            }
            return op;
        }
    }
    size_t limit = n - TAIL - MIN_MATCH;
    while (ip < limit) {
        uint32_t v = read32(in + ip);
        uint32_t h = hash4(v);
        uint32_t cand = local[h];
        local[h] = base + (uint32_t)ip;
        if (cand >= base && ip - (size_t)(cand - base) <= MAX_DISTANCE && read32(in + (size_t)(cand - base)) == v) {
            size_t ref = (size_t)(cand - base);
            while (ip > anchor && ref > 0 && in[ip - 1] == in[ref - 1]) {
                ip--;
                ref--;
            }
            size_t len = MIN_MATCH;
            size_t most = n - TAIL - ip;
            while (len + 8 <= most) {
                uint64_t diff = read64(in + ip + len) ^ read64(in + ref + len);
                if (diff != 0) {
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__ && (defined(__GNUC__) || defined(__clang__))
                    len += (size_t)(__builtin_ctzll(diff) >> 3);
#else
                    while (len < most && in[ip + len] == in[ref + len]) {
                        len++;
                    }
#endif
                    goto match_done;
                }
                len += 8;
            }
            while (len < most && in[ip + len] == in[ref + len]) {
                len++;
            }
        match_done:
            if (!putSequence(out, &op, cap, in + anchor, ip - anchor, ip - ref, len)) {
                return 0;
            }
            ip += len;
            anchor = ip;
            if (ip >= 2 && ip - 2 < limit) {
                local[hash4(read32(in + ip - 2))] = base + (uint32_t)(ip - 2);
            }
            misses = 0;
        } else {
            ip += 1 + (misses++ >> 6);
        }
    }
    if (!putSequence(out, &op, cap, in + anchor, n - anchor, 0, 0)) {
        return 0;
    }
    return op;
}

size_t statePack(const uint8_t* in, size_t n, uint8_t* out) {
    /* Reused across all blocks of this call via monotonic `base` (64 KB on the
     * stack once, avoiding per-block memset while keeping calls thread-safe). */
    uint32_t local[1u << HASH_BITS];
    uint32_t base = 1;
    size_t op = 0;

    memset(local, 0, sizeof(local));
    for (size_t at = 0; at < n || (n == 0 && at == 0); at += STATE_PACK_BLOCK) {
        size_t raw = n - at < STATE_PACK_BLOCK ? n - at : STATE_PACK_BLOCK;
        if (base > UINT32_MAX - (uint32_t)raw) {
            memset(local, 0, sizeof(local));
            base = 1;
        }
        size_t packed = raw ? packBlock(in + at, raw, out + op + 8, raw - 1, local, base) : 0;
        base += (uint32_t)raw;
        if (packed == 0) {
            memcpy(out + op + 8, in + at, raw);
            packed = raw;
        }
        put32(out + op, (uint32_t)raw);
        put32(out + op + 4, (uint32_t)packed);
        op += 8 + packed;
        if (n == 0) {
            break;
        }
    }
    return op;
}

/* An extra length (a count past 15) added to *n; 0 past the end of the input. */
static int getLength(const uint8_t* in, size_t size, size_t* ip, size_t* n) {
    long more = 0;
    uint8_t b;
    do {
        if (*ip >= size) {
            return 0;
        }
        b = in[(*ip)++];
        more += b;
    } while (b == 255 && more < (1L << 30));
    *n += (size_t)more;
    return 1;
}

static int unpackBlock(const uint8_t* in, size_t size, uint8_t* out, size_t raw) {
    size_t ip = 0, op = 0;
    while (ip < size) {
        uint8_t token = in[ip++];
        size_t nlit = token >> 4;
        if (nlit == 15 && !getLength(in, size, &ip, &nlit)) {
            return 0;
        }
        if (nlit > size - ip || nlit > raw - op) {
            return 0;
        }
        memcpy(out + op, in + ip, nlit);
        ip += nlit;
        op += nlit;
        if (ip == size) {
            break; /* the last sequence: literals only */
        }
        if (size - ip < 2) {
            return 0;
        }
        size_t distance = (size_t)in[ip] | (size_t)in[ip + 1] << 8;
        ip += 2;
        size_t len = (size_t)(token & 15) + MIN_MATCH;
        if ((token & 15) == 15 && !getLength(in, size, &ip, &len)) {
            return 0;
        }
        if (distance == 0 || distance > op || len > raw - op) {
            return 0;
        }
        uint8_t* d = out + op;
        const uint8_t* s = d - distance;
        if (distance == 1) {
            memset(d, *s, len);
        } else if (distance >= 8) {
            size_t i = 0;
            for (; i + 8 <= len; i += 8) {
                memcpy(d + i, s + i, 8);
            }
            for (; i < len; i++) {
                d[i] = s[i];
            }
        } else {
            for (size_t i = 0; i < len; i++) {
                d[i] = s[i];
            }
        }
        op += len;
    }
    return op == raw;
}

int stateUnpack(const uint8_t* in, size_t size, uint8_t* out, size_t rawSize) {
    size_t ip = 0, op = 0;
    while (ip < size) {
        if (size - ip < 8) {
            return 0;
        }
        size_t raw = get32(in + ip);
        size_t packed = get32(in + ip + 4);
        ip += 8;
        if (raw > STATE_PACK_BLOCK || packed > size - ip || raw > rawSize - op || packed > raw) {
            return 0;
        }
        if (packed == raw) {
            memcpy(out + op, in + ip, raw);
        } else if (!unpackBlock(in + ip, packed, out + op, raw)) {
            return 0;
        }
        ip += packed;
        op += raw;
    }
    return op == rawSize;
}

/* ---- a body's chunks ---- */

void stateChunkBegin(StateChunkIter* it, const uint8_t* body, size_t size) {
    it->body = body;
    it->size = size;
    it->pos = 0;
    it->damaged = 0;
}

int stateChunkNext(StateChunkIter* it, StateChunk* c) {
    size_t at = it->pos, size = it->size;
    if (it->damaged || at >= size) {
        return 0;
    }
    size_t tagLen = it->body[at];
    if (size - at < STATE_CHUNK_HEAD(tagLen)) {
        it->damaged = 1;
        return 0;
    }
    size_t data = at + STATE_CHUNK_HEAD(tagLen);
    size_t bytes = get32(it->body + data - 4);
    if (bytes > size - data) {
        it->damaged = 1;
        return 0;
    }
    c->tag = it->body + at + 1;
    c->tagLen = (int)tagLen;
    c->data = it->body + data;
    c->size = bytes;
    c->at = at;
    it->pos = data + bytes;
    return 1;
}

size_t stateChunkHead(uint8_t* out, const uint8_t* tag, int tagLen, size_t size) {
    out[0] = (uint8_t)tagLen;
    memcpy(out + 1, tag, (size_t)tagLen);
    put32(out + 1 + tagLen, (uint32_t)size);
    return STATE_CHUNK_HEAD(tagLen);
}

int stateChunkIs(const StateChunk* c, const char* tag) {
    size_t n = strlen(tag);
    return (size_t)c->tagLen == n && memcmp(c->tag, tag, n) == 0;
}

/* The wide part's chunks from its first to wide.full give way to wide.full's bytes: the exact
 * chunks it holds, in the same format. */
size_t stateUnwrapWideBody(uint8_t* body, size_t size) {
    static const char first[] = STATE_TAG(STATE_WIDE_PART, STATE_WIDE_HEAD);
    static const char full[] = STATE_TAG(STATE_WIDE_PART, STATE_WIDE_FULL_CHUNK);
    static const char part[] = STATE_WIDE_PART ".";
    size_t start = SIZE_MAX;
    StateChunkIter it;
    StateChunk c;
    stateChunkBegin(&it, body, size);
    while (stateChunkNext(&it, &c)) {
        if (stateChunkIs(&c, first)) {
            start = c.at;
        } else if (stateChunkIs(&c, full)) {
            size_t data = (size_t)(c.data - body), next = it.pos;
            if (start == SIZE_MAX || !c.size) return 0;
            memmove(body + start, body + data, c.size);
            memmove(body + start + c.size, body + next, size - next);
            return start + c.size + size - next;
        } else if ((size_t)c.tagLen < sizeof part - 1 || memcmp(c.tag, part, sizeof part - 1)) {
            start = SIZE_MAX;
        }
    }
    return 0;
}

/* ---- the hash ---- */

static uint64_t rotl(uint64_t v, int r) {
    return v << r | v >> (64 - r);
}

#define P1 0x9E3779B185EBCA87ull
#define P2 0xC2B2AE3D27D4EB4Full
#define P3 0x165667B19E3779F9ull

static uint64_t lane(uint64_t acc, uint64_t w) {
    return rotl(acc + w * P2, 31) * P1;
}

void stateHashBegin(StateHasher* hs, uint64_t seed) {
    hs->a = seed + P1 + P2;
    hs->b = seed + P2;
    hs->c = seed;
    hs->d = seed - P1;
    hs->total = 0;
    hs->tailLen = 0;
}

void stateHashUpdate(StateHasher* hs, const void* data, size_t n) {
    if (n == 0) return;
    const uint8_t* p = data;
    hs->total += (uint64_t)n;
    if (hs->tailLen > 0) {
        size_t need = 32 - hs->tailLen;
        if (n < need) {
            memcpy(hs->tail + hs->tailLen, p, n);
            hs->tailLen += n;
            return;
        }
        memcpy(hs->tail + hs->tailLen, p, need);
        hs->a = lane(hs->a, read64(hs->tail));
        hs->b = lane(hs->b, read64(hs->tail + 8));
        hs->c = lane(hs->c, read64(hs->tail + 16));
        hs->d = lane(hs->d, read64(hs->tail + 24));
        p += need;
        n -= need;
        hs->tailLen = 0;
    }
    while (n >= 32) {
        hs->a = lane(hs->a, read64(p));
        hs->b = lane(hs->b, read64(p + 8));
        hs->c = lane(hs->c, read64(p + 16));
        hs->d = lane(hs->d, read64(p + 24));
        p += 32;
        n -= 32;
    }
    if (n > 0) {
        memcpy(hs->tail, p, n);
        hs->tailLen = n;
    }
}

uint64_t stateHashFinish(const StateHasher* hs) {
    uint64_t h = rotl(hs->a, 1) + rotl(hs->b, 7) + rotl(hs->c, 12) + rotl(hs->d, 18) + hs->total;
    size_t i = 0;
    for (; i + 8 <= hs->tailLen; i += 8) {
        h = rotl(h ^ lane(0, read64(hs->tail + i)), 27) * P1 + P3;
    }
    for (; i < hs->tailLen; i++) {
        h = rotl(h ^ (hs->tail[i] * P3), 11) * P1;
    }
    h ^= h >> 33;
    h *= P2;
    h ^= h >> 29;
    h *= P3;
    h ^= h >> 32;
    return h;
}

uint64_t stateHash(const void* data, size_t n, uint64_t seed) {
    StateHasher hs;
    stateHashBegin(&hs, seed);
    stateHashUpdate(&hs, data, n);
    return stateHashFinish(&hs);
}
