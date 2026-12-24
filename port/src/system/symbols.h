#ifndef PORT_SYSTEM_SYMBOLS_H
#define PORT_SYSTEM_SYMBOLS_H

/* Names for code addresses in this executable, from its own symbol table: the game's functions are
 * not exported, so dladdr cannot name them. A development build has the table; a release is stripped
 * (tools/crash_symbols.py names its calls). Linux with a 64-bit ELF file; elsewhere nothing has a name
 * here. */

#include <stddef.h>

/* "name+0xoff" for an address in the executable: 1; 0, with "", when it has no name. The file is
 * mapped and read in place: no memory of its own, no lock and no stdio, so that a crash handler can
 * call it (crashlog.c). */
int symbolName(const void* p, char* out, size_t size);

#endif
