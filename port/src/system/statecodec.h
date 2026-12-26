#ifndef PORT_SYSTEM_STATECODEC_H
#define PORT_SYSTEM_STATECODEC_H

/*
 * The save states' compression (statecodec.c): an LZ77 code of our own on
 * bytes, in blocks packed independently. And what every part of the port
 * that reads or writes a state's body shares: its chunks, the hash.
 *
 * A packed stream is a series of blocks, each
 *   u32 raw size (at most STATE_PACK_BLOCK), u32 packed size, the bytes:
 *   stored as they are when packing would not make them smaller.
 * A packed block is a series of sequences: a control byte (bits 7-4: how many
 * literals follow, bits 3-0: the match length minus 4; 15 in either means more
 * length follows in bytes, each added, until one under 255), the literals,
 * then a 16-bit little-endian distance back (1-65535) and the match's extra
 * length bytes. The last sequence has literals only. Zero runs become long
 * matches at distance 1.
 */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define STATE_PACK_BLOCK (1u << 20)

/* The most a packed stream of n bytes can take. */
size_t statePackBound(size_t n);
/* A packed stream unpacks to less than this many times its size (a length's byte adds 255 at most): what says it
 * holds more is damaged, before any memory is asked for. */
#define STATE_PACK_RATIO 256
/* Packs n bytes into out (statePackBound(n) bytes); returns the packed size. */
size_t statePack(const uint8_t* in, size_t n, uint8_t* out);
/* Unpacks a stream of `size` bytes into out, which takes exactly rawSize;
 * 1 on success, 0 for a damaged or mismatched stream (out then undefined). */
int stateUnpack(const uint8_t* in, size_t size, uint8_t* out, size_t rawSize);

/* ---- a state's body: its chunks ----
 *
 * A body (savestate.c writes it) is a series of chunks, each a byte of tag
 * length, the tag ("<part>.<name>", savestate.h), a u32 little-endian size
 * and that many bytes. Every reader of a body walks it with stateChunkNext;
 * every writer puts a chunk's head with stateChunkHead. */

typedef struct {
    const uint8_t* tag; /* tagLen bytes, not terminated */
    int tagLen;
    const uint8_t* data; /* size bytes */
    size_t size;
    size_t at; /* where the chunk starts in the body (its tag length's byte) */
} StateChunk;

typedef struct {
    const uint8_t* body;
    size_t size;
    size_t pos;  /* the next chunk's start */
    int damaged; /* stateChunkNext stopped inside a chunk: its head or bytes run past the end */
} StateChunkIter;

/* Before the first chunk of a body of `size` bytes. */
void stateChunkBegin(StateChunkIter* it, const uint8_t* body, size_t size);
/* The next chunk into c: 1; 0 at the end of the body, or with damaged set where the body ends
 * inside a chunk (then it stays there). */
int stateChunkNext(StateChunkIter* it, StateChunk* c);
/* A chunk's head, its tag and its size, before its bytes: STATE_CHUNK_HEAD(tagLen) bytes. */
#define STATE_CHUNK_HEAD(tagLen) (1 + (size_t)(tagLen) + 4)
size_t stateChunkHead(uint8_t* out, const uint8_t* tag, int tagLen, size_t size);
/* Whether a chunk's tag is `tag` (a C string). */
int stateChunkIs(const StateChunk* c, const char* tag);

/* The wide picture's chunks (gpu/wide.c wideStateIo, savestate.c's part "wide"), which the
 * body's readers find by tag: the part's first chunk, its column count, and its strips of the
 * wide target's rows (one chunk per strip, under one tag). */
#define STATE_WIDE_PART "wide"
#define STATE_WIDE_HEAD "wd.head"
#define STATE_WIDE_COLUMNS "wide.columns"
#define STATE_WIDE_TARGET "wide.target"
/* A portable slot's exact wide chunks, after the older readers' (statefile.h STATE_FLAG_WIDE_FULL). */
#define STATE_WIDE_FULL_CHUNK "full"
/* A chunk's tag in a body: its part's name, a dot, its own. */
#define STATE_TAG(part, name) part "." name

/* Replace the on-disk wide chunks with the exact wide.full payload in place.
 * Returns the resulting body size, or 0 if the extension is damaged or absent. */
size_t stateUnwrapWideBody(uint8_t* body, size_t size);

/* A 64-bit hash of n bytes (the state body's checksum, the build id), and its
 * streaming form (stateHashBegin / Update / Finish: identical to stateHash). */
uint64_t stateHash(const void* data, size_t n, uint64_t seed);

typedef struct {
    uint64_t a, b, c, d;
    uint64_t total;
    uint8_t tail[32];
    size_t tailLen;
} StateHasher;

void stateHashBegin(StateHasher* hs, uint64_t seed);
void stateHashUpdate(StateHasher* hs, const void* data, size_t n);
uint64_t stateHashFinish(const StateHasher* hs);

#ifdef __cplusplus
}
#endif

#endif /* PORT_SYSTEM_STATECODEC_H */
