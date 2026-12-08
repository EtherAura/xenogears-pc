/*
 * The LZSS decoder (hand-written assembly at 0x80032E88 in the PS1 build;
 * config/handwritten.yaml). PC version of the same logic.
 *
 * Stream: a u32 decompressed size, then groups of a flag byte and eight
 * items, low flag bit first. A clear bit is one literal byte; a set bit is a
 * two-byte back reference: offset = b0 | (b1 & 0xF) << 8 (1..4095 bytes back
 * from the output), length = (b1 >> 4) + 3, copied byte by byte so it may
 * overlap its own output.
 */
#include "common.h"
#include "pc_retail_heap.h"
#include "main/memory.h"
#include "pc_gametext.h"
#include "pc_perfectworks.h"
#include "pc_host.h"

u8* pcHeapBlockEnd(const void* p); /* main/heap.c */

/* Noah: decompress. The PS1 checks for the end only before each flag byte
 * (all eight items of a group are decoded), so a stream must end exactly on a
 * group boundary: the PS1 loops for ever if it overshoots. The PC stops
 * instead (`<` for `!=`); every stream that terminates on the PS1 decodes
 * identically.
 *
 * Some streams' last group decodes more than the stream holds: its items read
 * past the end of the source's heap block (the next block's header) or, as a
 * back reference, before the output's start (the output block's own header).
 * Those bytes land past the data the game reads, but they are heap headers'
 * pointers, which a save state then carries as numbers (another build's are
 * elsewhere: tools/state_untyped.py). The PC reads both as zeros, so every
 * build decodes the same bytes. */
#define IN(p) ((limit == NULL || (p) < limit) ? *(p) : 0)
void decompress(void* src, void* dst) {
    u8* in = (u8*)src;
    u8* out = (u8*)dst;
    u8* end = out + *(u32*)in;
    u8* limit = pcHeapBlockEnd(src); /* NULL: not in the heap, unbounded */
    u8* from;
    u32 flags;
    u32 hi;
    s32 n;
    s32 i;

    in += 4;
    while (out < end) {
        flags = IN(in);
        in++;
        for (i = 8; i != 0; i--, flags >>= 1) {
            if (!(flags & 1)) {
                *out++ = IN(in);
                in++;
                continue;
            }
            hi = IN(in + 1);
            from = out - (IN(in) | ((hi & 0xF) << 8));
            in += 2;
            for (n = (hi >> 4) + 3; n != 0; n--) {
                *out++ = from < (u8*)dst ? 0 : *from;
                from++;
            }
        }
    }
}
#undef IN

/* Whether the first `size` bytes at `src` hold a whole stream of at least `least` bytes: its items make its declared
 * size before they run out (pc_host.h). */
s32 pcLzssWhole(const void* src, u32 size, u32 least) {
    const u8* in = (const u8*)src;
    u32 want, done = 0, at = 4, flags;
    s32 i;

    if (size < 4) {
        return 0;
    }
    want = in[0] | in[1] << 8 | in[2] << 16 | (u32)in[3] << 24;
    if (want < least) {
        return 0;
    }
    while (done < want) {
        if (at >= size) {
            return 0;
        }
        flags = in[at++];
        for (i = 0; i < 8 && done < want; i++, flags >>= 1) {
            if (flags & 1) {
                if (at + 2 > size) {
                    return 0;
                }
                done += (in[at + 1] >> 4) + 3;
                at += 2;
            } else {
                if (at >= size) {
                    return 0;
                }
                done++;
                at++;
            }
        }
    }
    return 1;
}

/* Noah: mallocAndDecompress. Allocates the decompressed size (the stream's
 * first word) with the caller's heap flags and decodes into it; NULL when the
 * allocation fails. */
u8* mallocAndDecompress(void* src, s32 flags) {
    u8* dst;

    /* a picture with text from the player's text source (system/gametext.h; opt-in) */
    if (pcGameTextOn && (dst = pcGameTextMember(src, flags)) != NULL) {
        return dst;
    }
    /* a PW disc's word pictures as the original release has them (port/src/system/wordpictures.c; opt-in) */
    if ((dst = pcWordPicturesMember(src, flags)) != NULL) {
        return dst;
    }
    dst = allocateHeap(PC_HEAP_BYTES(*(s32*)src), flags);

    if (dst != NULL) {
        decompress(src, dst);
    }
    return dst;
}
