#ifndef PORT_SYSTEM_PS1STATE_H
#define PORT_SYSTEM_PS1STATE_H

/* Read a PS1 emulator's save state without starting the game. */
#include <stddef.h>
#include <stdint.h>

#define PS1_RAM_SIZE (2u * 1024 * 1024)
#define PS1_STATE_LIMIT (64u * 1024 * 1024)

typedef struct {
    uint8_t* data;
    size_t size;
} Ps1StateBytes;

typedef struct {
    const uint8_t* ram; /* in the unpacked file, or NULL with the reason in why */
    const char* why;
} Ps1Memory;

typedef struct {
    const char* kind;
    size_t offset; /* first stream in this layer */
    unsigned streams;
} Ps1Packing;

typedef struct {
    unsigned field, party[3], gold, hours, minutes, seconds, disc;
    Ps1Packing packing[2]; /* outermost first, unused entry has a NULL kind */
    size_t memoryOffset;   /* in the final, unpacked bytes */
} Ps1StateFacts;

/* Physical, cached and uncached views of the same 2 MB. */
int ps1Range(uint32_t address, size_t size);

/* NULL on success, otherwise a sentence for the player. Read gives the caller
 * malloc'd bytes. */
const char* ps1StateRead(const char* path, Ps1StateBytes* file);

/* Look for the loaded program (without its executable header). */
Ps1Memory ps1StateFindMemory(const uint8_t* data, size_t size, const uint8_t* program, size_t programSize,
                             uint32_t loadAddress);
const char* ps1StateFacts(const uint8_t* ram, size_t size, Ps1StateFacts* out);

/* The file as read and the disc's complete boot executable, header included. */
const char* ps1StateInspect(const Ps1StateBytes* state, const uint8_t* exe, size_t exeSize, Ps1StateFacts* out);

/* Use the same search but let a reader borrow the 2 MB of RAM in place of
 * collecting facts. Its return value is the result of the inspection. */
typedef const char* (*Ps1StateReader)(const uint8_t* ram, void* context);
const char* ps1StateInspectWith(const Ps1StateBytes* state, const uint8_t* exe, size_t exeSize,
                                Ps1StateReader read, void* context);

#endif /* PORT_SYSTEM_PS1STATE_H */
