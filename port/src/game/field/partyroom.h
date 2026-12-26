#ifndef FIELD_PARTYROOM_H
#define FIELD_PARTYROOM_H

/* Entry zero must start with an immediate OP_INIT_ENTITY_PC for a specific
 * character. Slot aliases and variable operands cannot identify a reserve. */
int pcPartyEntryMember(const unsigned char* code, int size, int pc);

/* Start at the binding. On failure, report the first refused opcode (FEhh
 * for an extended one), or -1 if the script or VM budget ran out. */
int pcPartyEntrySafe(const unsigned char* code, int size, int pc, int* refused);

#endif
