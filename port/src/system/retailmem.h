#ifndef PORT_SYSTEM_RETAILMEM_H
#define PORT_SYSTEM_RETAILMEM_H

/*
 * The game's memory by PS1 address (retailmem.c): what the PS1 would hold at
 * 0x8006EF58, read from the variable the port keeps there. The state schema
 * (stateschema.h) names every variable's PS1 address and every struct
 * field's PS1 offset; the PC's structs are wider where they hold pointers, so
 * each read is translated, never copied from a block of bytes.
 *
 * Addresses may come with or without the segment bits (0x0006EF58 is
 * 0x8006EF58); 0x1F800000 is the scratchpad.
 *
 *   served   a variable of main's, a place an overlay's variable or a block of
 *            the heap can be, the scratchpad, and address 0. Which addresses
 *            are is fixed for the run and does not depend on what is loaded.
 *   refused  the rest: the kernel, code and constants, the stack.
 *
 * An overlay's variables are there while the overlay is (memory.c: the
 * loads since the mode started, the latest first). A block of the heap is
 * where the PS1's allocator has it, as far as that is known
 * (pc_retail_heap.h), and gives what its type says is there, or its bytes
 * where the PC's block is no longer than the PS1's. While nobody owns a
 * served address a read gives the last value it gave, 0 at first: the PS1
 * keeps the old bytes too.
 *
 * A pointer reads as the PS1 address of what it points at, and as
 * RETAIL_UNKNOWN_POINTER where that is not known.
 *
 * Reading changes nothing of the game's and reaches no safe point. On the
 * game's thread only.
 *
 * For runs that compare the port with an emulator (tools/retail_watch.py):
 *   XG_RETAIL_LIST=<file>  "<hex address> <size> <name>" a line, size 1, 2 or 4
 *   XG_RETAIL_LOG=<file>   those values at the end of every vblank:
 *                              # retail 1 us original
 *                              # 0 8006ef58 4 main:gameState.m1924_gold
 *                              v <vblank that ended> <game mode> <value 0> ...
 *                          decimal; "-" a refused address, "7?" the last
 *                          value of an address nobody owns now
 *   XG_RETAIL_DUMP=<vblank>:<file>  the 2 MB at the end of that vblank, and
 *                          <file>.mask: a byte for each, 0 not answered, else
 *                          the number of its module in the lines after them;
 *                          then "block <address> <bytes> <type> <name>" for
 *                          each block of the heap
 */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* No byte of it is 0 (a pointer's bytes can be read alone), and no variable is there. */
#define RETAIL_UNKNOWN_POINTER 0x80FFFFFCu
#define RETAIL_RAM_SIZE 0x200000u

/* Reads this build's state schema, once; 0 with why where there is none. The rest answers nothing without. */
int retailMemReady(char* why, size_t size);
int retailMemServes(uint32_t address);
/* n bytes from a PS1 address: n, or 0 for a refused one. A served read gives all its bytes (0 for those between
 * two variables). */
uint32_t retailMemRead(uint32_t address, uint8_t* out, uint32_t n);
/* "field:gDialogWindows[0].m495_portrait", "heap:battleVar2.m2D6_comboInputLength": what is at an address now, else a
 * variable that can be; 0 if none. */
int retailMemName(uint32_t address, char* out, size_t size);
/* RETAIL_RAM_SIZE bytes each: the memory as it is, and for each byte 0 (not answered) or 1 + its module's place
 * in portModules (portModuleCount for the
 * heap). */
void retailMemImage(uint8_t* ram, uint8_t* answered);
/* After a state load, a rewind or a soft reset: nothing remembered. */
void retailMemForget(void);
/* The log and the dump (hw.c), at the vblank interrupt that ends the vblank. */
void retailMemVBlank(uint32_t ended);

#ifdef __cplusplus
}
#endif

#endif /* PORT_SYSTEM_RETAILMEM_H */
