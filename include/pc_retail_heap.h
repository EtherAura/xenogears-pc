#ifndef PC_RETAIL_HEAP_H
#define PC_RETAIL_HEAP_H

/* Explicit allocation provenance for address-only retail metadata. Unknown
 * requests stop new predictions; neither the host heap nor its sizes change. */
#ifdef PLATFORM_PC
#include <common.h> /* <>: the including engine's own (engine/include forwards here) */
enum { PC_HEAP_UNKNOWN = -1, PC_HEAP_NATIVE_ONLY = -2 };
s32 pcHeapRequest(s32 nativeSize, s32 retailSize);
s32 pcHeapRequestBytes(s32 size);
s32 pcHeapTakeRequest(void);
void pcHeapInvalidate(void);
void pcHeapUnsupported(void);
void pcHeapStartRetail(u32 start);
u32 portRetailHeapStart(s32 mode);
void pcHeapResetRetail(u32 start);
void pcHeapMerge(void);
void pcHeapAllFreed(void);
void pcHeapOwner(s32 owner);
void pcHeapAllocated(void* pointer, s32 nativeSize, s32 retailSize, s32 mode);
void pcHeapFreed(void* pointer);
void pcHeapPin(void* pointer, s32 pinned);
void pcHeapShrink(void* pointer, u32 size);
u32 pcHeapAddress(const void* pointer);
/* Every live block with a known PS1 address (up to PC_HEAP_BLOCK_LIMIT, in no order); returns how many. */
enum { PC_HEAP_BLOCK_LIMIT = 4096 };
typedef struct {
    const void* native;
    u32 address, retailSize;
    s32 nativeSize;
} PcHeapBlock;
s32 pcHeapBlocks(PcHeapBlock* out);
u32 pcHeapChanges(void); /* raised whenever that list changes */
s32 pcHeapSize(const void* pointer);
s32 pcHeapReservation(const void* top, u32 destination);
u32 pcHeapElement(const void* base, const void* element, s32 count, s32 nativeStride, s32 retailStride);
#define PC_HEAP_BYTES(size) pcHeapRequestBytes(size)
#define PC_HEAP_NATIVE(size) pcHeapRequest((size), PC_HEAP_NATIVE_ONLY)
#define PC_HEAP_SIZED(nativeSize, retailSize) pcHeapRequest((nativeSize), (retailSize))
#else
#define PC_HEAP_BYTES(size) (size)
#define PC_HEAP_NATIVE(size) (size)
#define PC_HEAP_SIZED(nativeSize, retailSize) (nativeSize)
#endif
#endif
