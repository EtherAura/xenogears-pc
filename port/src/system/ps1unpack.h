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

#endif /* PORT_SYSTEM_PS1UNPACK_H */
