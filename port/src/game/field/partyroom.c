/* The part of a field actor's initialization we can replay during free play. */
#include "partyroom.h"

int pcPartyEntryMember(const unsigned char* code, int size, int pc) {
    if (!code || pc < 0 || pc > 0xFFFD || pc + 3 > size ||
        code[pc] != 0x16 || code[pc + 2] != 0x80 || code[pc + 1] >= 11) {
        return -1;
    }
    return code[pc + 1];
}

int pcPartyEntrySafe(const unsigned char* code, int size, int pc, int* refused) {
    int i, length, member;

    /* executeFieldScript runs cycles 0 through 0x400, including the binding
     * and STOP. Never let its 16-bit script PC wrap to the arrival table. */
    if (refused) *refused = -1;
    if (size > 0x10000) size = 0x10000;
    if (!code || pc < 0 || pc >= size) return 0;
    member = pcPartyEntryMember(code, size, pc);
    if (member < 0) goto reject;
    pc += 3;
    for (i = 0; i < 0x400 && pc < size; i++) {
        switch (code[pc]) {
        case 0: /* STOP */
            return 1;
        case 0xFE:
            /* OP_SET_DIALOG_PORTRAIT writes just this actor's portrait.
             * Require the same literal character as OP_INIT_ENTITY_PC,
             * including when a room sets the portrait twice. */
            if (pc + 4 > size || code[pc + 1] != 0x0D ||
                code[pc + 2] != member || code[pc + 3] != 0x80) goto reject;
            length = 4;
            break;
        case 0x18: /* bounding volume */
            length = 5;
            break;
        case 0x1F: /* walkmesh flags */
            length = 2;
            break;
        case 0x20: /* actor flags, immediate operand */
            if (pc + 3 > size || !(code[pc + 2] & 0x80)) goto reject;
            length = 3;
            break;
        case 0x22: /* visible */
        case 0x2A: /* disable dialog activation */
        case 0xFF: /* no-op */
            length = 1;
            break;
        default:
            goto reject;
        }
        if (pc + length > size) goto reject;
        pc += length;
    }
    return 0;

reject:
    if (refused) {
        *refused = code[pc];
        if (code[pc] == 0xFE && pc + 1 < size) *refused = 0xFE00 | code[pc + 1];
    }
    return 0;
}
