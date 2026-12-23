#ifndef PORT_EXTRAS_MODELS_VM_H
#define PORT_EXTRAS_MODELS_VM_H

/*
 * The Gear animation VM's bytecode (models_vm.c): op lengths and names as the
 * field's copy (field_mecha processMechaAnimData) and the battle's copy
 * (processMechaAnimData_battle) read them; for the animation viewer's
 * listing and for scanning a program before it plays.
 */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The words the op at pc takes (op and operands; 0x63 its event stream
 * too), within `words` left; 0 if that copy of the VM stops at it (an op it
 * does not know) or it runs past the end. */
int xgMechaOpLength(const uint16_t* pc, int words, int battle);
/* What it does, NULL if that copy does not know it. */
const char* xgMechaOpName(int op, int battle);
/* The battle's copy reads it differently, or only it knows it. */
int xgMechaOpBattleOnly(int op);
/* "op param name operands" into out; returns the op's length (0: stops). */
int xgMechaDisasm(const uint16_t* pc, int words, int battle, char* out, int outSize);

/* Whether the op's mecha ids and bone numbers stay inside the arrays the
 * interpreter indexes with them unchecked (battleMechas's 32 mechas,
 * loadedMechas' 10, the model's `bones`): programs that name others are
 * ones the game never runs (data read as a program). */
int xgMechaOpSafe(const uint16_t* pc, int words, int battle, int bones);
/* Overwrite an op of `length` words with ops that do nothing. */
void xgMechaOpNeutralise(uint16_t* pc, int length);
/* Keep an op (0x14, 0x15, 0x16) from starting a program that isn't there, which
 * the interpreters look up unchecked: an id below 0x50 is one of the model's
 * main file's `programs`, any other one of its extra file's (`extra`: it has
 * one). 1 if the op was changed: 0x15 and 0x16 then start none, 0x14 does
 * nothing, or ends the program where the VM would have left it (parameter
 * 0xFD). The op's words stay as many, but may be shorter ops. */
int xgMechaOpDropProgram(uint16_t* pc, int words, int battle, int programs, int extra);
/* Keep a jump inside its file, which the interpreters don't check: the op is at
 * byte `at` of a file of `size` bytes. A jump to the file's end is good (the
 * zero bytes after the sandbox's copy end the program), except op 0x31's, which
 * needs the two words it uses there. 1 if the op was changed: 0x2E, 0x36 and
 * 0x37 then arm no jump, 0x32 and 0x63 (always taken) end the program, the
 * others do nothing. A bad 0x63 has no length (xgMechaOpLength), so call this
 * first. The op's words stay as many, but may be shorter ops. */
int xgMechaOpDropJump(uint16_t* pc, int words, int battle, int at, int size);

/* Walk a program's ops in order from its start (until one the copy stops at,
 * or `words`): fn(op, word offset, user) for each, stop when it returns 0.
 * Returns the ops walked. */
typedef int (*xgMechaScanFn)(const uint16_t* op, int at, void* user);
int xgMechaScan(const uint16_t* program, int words, int battle, xgMechaScanFn fn, void* user);

/* The bytes to copy of the keyframe at `first`, up to the one at `next`
 * (offsets from the start of a file of `size` bytes): to the file's end if
 * `next` isn't between the two, and never less than the 0x18-byte header.
 * 0 if the header isn't whole inside the file. */
int xgMechaKeyframeSize(uint64_t first, uint64_t next, int size);

/* The records of the event stream at offset `at` of a file of `size` bytes, at
 * most `events`, before the first one that isn't whole inside the file or has
 * a type the game's decoders don't know (they never get past such a one). Any
 * `at` is allowed: past the file there are none. */
int xgMechaEventCount(const uint8_t* file, int size, uint64_t at, int events);

/* Point the entries of a table (a file's programs or keyframes, as pointers)
 * that don't have `need` bytes inside the file of `size` bytes at `file` to
 * `with` instead. With `need` 0 an entry at the file's very end is kept.
 * Returns how many were replaced; the others don't change. */
int xgMechaFixTable(void** entries, int count, const void* file, int size, int need, void* with);

#ifdef __cplusplus
}
#endif

#endif /* PORT_EXTRAS_MODELS_VM_H */
