#ifndef PORT_SYSTEM_PS1UNPACK_H
#define PORT_SYSTEM_PS1UNPACK_H

#include "ps1state.h"

/* Shared reasons from the reader and the memory probe. */
extern const char ps1Unreadable[], ps1TooLarge[], ps1Cut[], ps1NoGame[], ps1BadProgram[];

/* Without a disc, unpack a stream starting at byte zero and any following
 * pieces. Plain files and failures leave the caller's allocation alone.
 * On success the caller owns the replacement bytes. */
const char* ps1StateUnpack(Ps1StateBytes* file);

/* Inspect uses the program to choose between plain data, streams anywhere
 * in the header, and a state packed in pieces. The file stays borrowed. */
const char* ps1StateSearch(const Ps1StateBytes* file, const uint8_t* program, size_t programSize,
                           uint32_t loadAddress, Ps1StateFacts* out);

/* A full 64 KB prefix takes 65536 steps before any block or gzip work.
 * Allow 128 times that across all probes, including each byte scanned or checksummed. */
#define PS1_WALK_LIMIT (8u * 1024 * 1024)

/* 64 gzip headers with full extra fields and CRCs cost about 4 MB.
 * Leave room for comments over 8 MB while bounding repeated scans and CRCs. */
#define PS1_HEADER_LIMIT (12u * 1024 * 1024)

/* Count prefix bytes checked for DEFLATE within apparent RAM. Each
 * decode costs another 4 KB plus the larger of input and output.
 * The 4, 16 and 64 MB tries together fit in 85 MB, leaving room for
 * chance starts and further pieces in the same search. */
#define PS1_VERIFY_LIMIT (128u * 1024 * 1024)

/* Report the block walk, decoder's gzip header bytes and mixed checks separately. */
const char* ps1StateSearchCounted(const Ps1StateBytes* file, const uint8_t* program, size_t programSize,
                                  uint32_t loadAddress, Ps1StateFacts* out, size_t* walked, size_t* headers,
                                  size_t* verified);

#endif /* PORT_SYSTEM_PS1UNPACK_H */
