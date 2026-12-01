#ifndef PORT_SYSTEM_MODSIG_H
#define PORT_SYSTEM_MODSIG_H

/*
 * The release's code fingerprints (modsig.c, written by tools/modsig.py): per
 * game module, its code ranges as file offsets of the module as the game loads
 * it, and the FNV-1a hash (cut to 32 bits) of each MODSIG_BLOCK bytes of each
 * range, a range's last block shorter. gamedata.c compares a disc's modules with
 * them: a mod's code changes cannot apply (the port runs its C), and a module
 * whose code moved holds its data elsewhere too.
 */

#define MODSIG_BLOCK 1024

typedef struct {
    unsigned int start, end;
} ModSigRange;

typedef struct {
    const char* name;
    unsigned int size; /* the release's module, as the game loads it */
    const ModSigRange* ranges;
    int rangeCount;
    const unsigned int* blocks;
    int blockCount;
} ModSig;

extern const ModSig modSig[];
extern const int modSigCount;

#endif /* PORT_SYSTEM_MODSIG_H */
