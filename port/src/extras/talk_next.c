/*
 * The line a person would say next, read from the room's script (talk_next.h).
 *
 * The reader goes through a routine command by command as the game's script
 * runner does (src/field/f_800A19B0.c executeFieldScript), on a copy of the
 * variables and the items, up to the first command that opens a dialogue
 * window. It calls nothing of the game. The rules here are those of the
 * handlers of the commands (src/field/); test/talknexttest.c in
 * port/src/game/field runs both on the same scripts.
 *
 * Three kinds of command: those followed (the ways, the lines, the tests and
 * the writes of variables: the switch below), those stepped over because they
 * neither test nor write a variable (the two tables), and all the others,
 * which make the answer unsure.
 *
 * 0x07, 0x08 and 0x09, which start a routine of another actor, are among the
 * others for now: what that routine says or writes is not followed yet.
 */
#include "talk_next.h"
#include "gallery.h"

#include <string.h>

enum {
    MOST_COMMANDS = 20000,
    CALLS = 4,         /* return places an actor has */
    MOST_PLACES = 200, /* in one kind of item */
    MOST_OF_ITEM = 99,
};

/* The places of each kind of item, as the game's searches count them. */
static const int bagPlaces[XG_TALK_BAGS] = {150, 100, 200, 100, 150};

/* Commands that neither test nor write a variable: how people stand, walk and look, the camera, sound, effects. */
static const unsigned char passed[] = {
    0x14, 0x15, 0x19, 0x1B, 0x1C, 0x1E, 0x1F, 0x20, 0x21, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2A, 0x2C,
    0x4A, 0x4C, 0x57, 0x5A, 0x5D, 0x5E, 0x5F, 0x60, 0x63, 0x64, 0x66, 0x67, 0x68, 0x69, 0x6B, 0x6C, 0x6F, 0x70,
    0x72, 0x74, 0x75, 0x76, 0x80, 0x99, 0x9B, 0x9D, 0xA0, 0xA2, 0xA3, 0xA4, 0xAC, 0xB4, 0xB5, 0xB8, 0xBD, 0xBE,
    0xC0, 0xC4, 0xC6, 0xCD, 0xD0, 0xD5, 0xE1, 0xEF, 0xF1, 0xF2, 0xF4, 0xF6, 0xFF,
};
/* The same of those after 0xFE. */
static const unsigned char passedExtended[] = {
    0x07, 0x0D, 0x0E, 0x13, 0x14, 0x17, 0x23, 0x24, 0x3A, 0x43, 0x45, 0x50, 0x52, 0x53, 0x54, 0x5D, 0x65, 0x66,
    0x77, 0x8F, 0x90, 0x91, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x9C, 0x9D, 0xA2, 0xA5, 0xBA, 0xBC, 0xBD,
};

typedef struct {
    const XgTalkWorld* w;
    int self; /* the actor whose routine it is */
    /* Set when a value just read is not known: a test is unsure then, a write leaves its variable unknown. */
    int unsure;
    short variables[XG_TALK_VARIABLES];
    unsigned char unknown[XG_TALK_VARIABLES];
    unsigned char ids[XG_TALK_BAGS][MOST_PLACES], counts[XG_TALK_BAGS][MOST_PLACES];
} Reader;

static int word(const unsigned char* p) { return p[0] | p[1] << 8; }
static int signedWord(const unsigned char* p) { return (short)word(p); }

/* ---- variables: a script names one by a number that counts bytes ------------------------------ */

/* A 16-bit value as wide as the variable's kind makes it: 0 to 65535 or -32768 to 32767. The game looks the kind up
 * by the variable's number without a limit: for one past the 0x400 it finds its bit behind the 128 bytes, in the
 * number of actors, the routines' starts and the code. */
static int asKindOf(Reader* r, int number, int value) {
    const XgTalkWorld* w = r->w;
    int at = (number >> 6) * 4 + (number >> 4 & 3), bits, table = w->actors * XG_TALK_ROUTINES * 2;
    if (!(value & 0x8000)) return value & 0xFFFF; /* the same in both kinds */
    if (at < 128) {
        bits = w->unsignedBits[at];
    } else if ((at -= 128) < 4) {
        bits = w->actors >> 8 * at;
    } else if ((at -= 4) < table) {
        bits = w->routines[at / 2] >> 8 * (at & 1);
    } else if ((at -= table) < w->size) {
        bits = w->code[at];
    } else {
        r->unsure = 1;
        return 0;
    }
    return bits >> (number >> 1 & 7) & 1 ? value & 0xFFFF : (short)value;
}

/* One past the 0x400 reads 0. */
static int variable(Reader* r, int number) {
    int i = number >> 1;
    if (i >= XG_TALK_VARIABLES) return 0;
    if (r->unknown[i]) r->unsure = 1;
    return asKindOf(r, number, r->variables[i]);
}

/* Writes what was just worked out, unknown when something in it was. One past the 0x400 is dropped. */
static void setVariable(Reader* r, int number, unsigned int value) {
    int i = number >> 1;
    if (i < XG_TALK_VARIABLES) {
        r->variables[i] = (short)value;
        r->unknown[i] = (unsigned char)r->unsure;
    }
    r->unsure = 0;
}

static void forgetVariable(Reader* r, int number) {
    r->unsure = 1;
    setVariable(r, number, 0);
}

/* An operand with its top bit set is a number of 15 bits, otherwise a variable. */
static int numberOrVariable(Reader* r, const unsigned char* p) {
    int v = word(p);
    return v & 0x8000 ? v & 0x7FFF : variable(r, v);
}

/* The operand at +3 of the six-byte writes: a signed number when bit 0x40 of the byte at +5 is set. */
static int flaggedOperand(Reader* r, const unsigned char* c) {
    return c[5] & 0x40 ? signedWord(c + 3) : variable(r, word(c + 3));
}

/* ---- items ------------------------------------------------------------------------------------- */

/* The kind of an item number; -1: none. */
static int bagOf(int item) {
    return item >= 0 && item >> 8 < XG_TALK_BAGS ? item >> 8 : -1;
}

/* The place that holds the item; -1: none does. */
static int placeOf(const Reader* r, int bag, int item) {
    for (int i = 0; i < bagPlaces[bag]; i++) {
        if (r->ids[bag][i] == (item & 0xFF) && r->counts[bag][i] != 0) return i;
    }
    return -1;
}

static void addItem(Reader* r, int bag, int item) {
    int i = placeOf(r, bag, item);
    if (i >= 0) {
        if (r->counts[bag][i] < MOST_OF_ITEM) r->counts[bag][i]++;
        return;
    }
    /* The first place with none of its item, or with item 0 of its kind, is free. With no place left nothing is added. */
    for (i = 0; i < bagPlaces[bag]; i++) {
        if (r->counts[bag][i] == 0 || r->ids[bag][i] == 0) {
            r->ids[bag][i] = (unsigned char)item;
            r->counts[bag][i] = 1;
            return;
        }
    }
}

/* A place with none left is free, whatever its number still says: the game's 0xFF there is asked by nothing. */
static void removeItem(Reader* r, int bag, int item) {
    int i = placeOf(r, bag, item);
    if (i >= 0) r->counts[bag][i]--;
}

/* ---- the commands ------------------------------------------------------------------------------- */

/* The actor an operand byte names: the three party places, the actor itself, or its number. */
static int actorNamed(const Reader* r, int byte) {
    if (byte >= 0xFD) return r->w->partyActor[0xFF - byte];
    return byte == 0xFB ? r->self : byte;
}

/* Command 02: two values, each a variable or a signed number, and a comparison. A value that is no variable, and the
 * second of two variables, is taken in the kind of the variable it is compared with (the first of two). */
static int compares(Reader* r, const unsigned char* c) {
    int first = word(c + 1), second = word(c + 3), a = 0, b = 0;
    switch (c[5] & 0xF0) {
    case 0x00:
        a = variable(r, first);
        b = asKindOf(r, first, variable(r, second));
        break;
    case 0x40:
        a = variable(r, first);
        b = asKindOf(r, first, second);
        break;
    case 0x80:
        a = asKindOf(r, second, first);
        b = variable(r, second);
        break;
    case 0xC0:
        a = signedWord(c + 1);
        b = signedWord(c + 3);
        break;
    }
    switch (c[5] & 0x0F) {
    case 0: return a == b;
    case 1: case 7: return a != b;
    case 2: return a > b;
    case 3: return a < b;
    case 4: return a >= b;
    case 5: return a <= b;
    case 6: case 9: return (a & b) != 0;
    case 8: return (a | b) != 0;
    case 10: return (~a & b) != 0;
    }
    return 0;
}

/* A flag's number: which bit in its low four bits, above them the number of the variable. */
static int flagVariable(const unsigned char* p) { return word(p) >> 4; }
static int flagBit(const unsigned char* p) { return 1 << (word(p) & 15); }

static int inParty(const XgTalkWorld* w, int character) {
    return w->partyCharacter[0] == character || w->partyCharacter[1] == character || w->partyCharacter[2] == character;
}

/* Reads the routine. *at: the place of the command it came to last, -1 before the first. */
static int readRoutine(const XgTalkWorld* w, int actor, int routine, int* line, int* at) {
    Reader r;
    int back[CALLS], calls = 0, pc;
    int size = w->code == NULL ? 0 : w->size < 0x10000 ? w->size : 0x10000; /* a place in the code has 16 bits */

    *line = *at = -1;
    if (actor < 0 || actor >= w->actors || routine < 0 || routine >= XG_TALK_ROUTINES) return XG_TALK_UNSURE;
    pc = w->routines[actor * XG_TALK_ROUTINES + routine];
    /* A script that starts with 0xFF starts with a table of where the party comes in, and a routine that starts
     * there is one the actor does not have (gallery_refs.c xgFieldScriptWalk). */
    if (pc >= size || (pc == 0 && w->code[0] == 0xFF)) return XG_TALK_UNSURE;

    r.w = w;
    r.self = actor;
    r.unsure = 0;
    memcpy(r.variables, w->variables, sizeof(r.variables));
    memset(r.unknown, 0, sizeof(r.unknown));
    for (int bag = 0; bag < XG_TALK_BAGS; bag++) {
        memcpy(r.ids[bag], w->itemIds[bag], (size_t)bagPlaces[bag]);
        memcpy(r.counts[bag], w->itemCounts[bag], (size_t)bagPlaces[bag]);
    }

    for (int done = 0; done < MOST_COMMANDS; done++) {
        const unsigned char* c = w->code + pc;
        int length = xgFieldOpLength(w->code, size, pc), next = pc + length;
        int held = 1, otherwise = 0; /* a test that does not hold goes to the place at c + otherwise */
        int number, value, bag;

        *at = pc;
        if (length == 0) return XG_TALK_UNSURE; /* no command, or one that the code ends in the middle of */
        switch (c[0]) {
        /* ways */
        case 0x01:
            next = word(c + 1);
            break;
        case 0x05:
            if (calls == CALLS) return XG_TALK_UNSURE;
            back[calls++] = next;
            next = word(c + 1);
            break;
        case 0x0D:
            if (calls == 0) return XG_TALK_NONE;
            next = back[--calls];
            break;
        case 0x00: /* the routine ends */
        case 0x04:
        case 0x0C: /* or stays here */
        case 0x5B:
            return XG_TALK_NONE;

        /* lines */
        case 0x03: case 0xD2: case 0xD3: case 0xF5:
            *line = word(c + 1);
            return XG_TALK_LINE;
        case 0xD4: case 0xFC:
            value = actorNamed(&r, c[1]);
            if (value != XG_TALK_NOBODY) {
                if (value < 0 || value >= w->actors) return XG_TALK_UNSURE;
                *line = word(c + 2);
                return XG_TALK_LINE;
            }
            next = pc + 6; /* past the 0x9C behind it, which waits for the window */
            break;

        /* tests */
        case 0x02:
            held = compares(&r, c);
            otherwise = 6;
            break;
        case 0x84:
            held = variable(&r, 0) < numberOrVariable(&r, c + 1);
            otherwise = 3;
            break;
        case 0x85:
            held = variable(&r, 0) > numberOrVariable(&r, c + 1);
            otherwise = 3;
            break;
        case 0x86:
            held = variable(&r, 0) == numberOrVariable(&r, c + 1);
            otherwise = 3;
            break;
        case 0x8B: /* the game takes an item of no kind as there */
            value = numberOrVariable(&r, c + 1);
            bag = bagOf(value);
            held = bag < 0 || placeOf(&r, bag, value) >= 0;
            otherwise = 3;
            break;
        case 0x8E:
            held = (unsigned int)w->gold >= ((unsigned int)word(c + 3) << 16 | (unsigned int)word(c + 1));
            otherwise = 5;
            break;
        case 0x91:
            held = inParty(w, c[1]);
            otherwise = 2;
            break;
        case 0xB9:
            held = w->available >> (c[1] & 31) & 1;
            otherwise = 2;
            break;
        case 0xFB:
            held = (variable(&r, flagVariable(c + 1)) & flagBit(c + 1)) != 0;
            otherwise = 3;
            break;

        /* variables */
        case 0x34:
            value = numberOrVariable(&r, c + 1);
            bag = bagOf(value);
            if (bag < 0) { /* the game reads the count from no array */
                forgetVariable(&r, word(c + 3));
                break;
            }
            number = placeOf(&r, bag, value);
            setVariable(&r, word(c + 3), number >= 0 ? r.counts[bag][number] : 0);
            break;
        case 0x35:
            setVariable(&r, word(c + 1), (unsigned int)flaggedOperand(&r, c));
            break;
        case 0x36:
            setVariable(&r, word(c + 1), 1);
            break;
        case 0x37:
            setVariable(&r, word(c + 1), 0);
            break;
        case 0x38: case 0x39: case 0x3A: case 0x3B: case 0x3E: case 0x3F: case 0x40: case 0xDE: {
            unsigned int a = (unsigned int)variable(&r, word(c + 1)), b = (unsigned int)flaggedOperand(&r, c);
            switch (c[0]) {
            case 0x38: a += b; break;
            case 0x39: a -= b; break;
            case 0x3A: a |= 1u << (b & 31); break; /* a shift goes by the count's low five bits */
            case 0x3B: a &= ~(1u << (b & 31)); break;
            case 0x3E: a &= b; break;
            case 0x3F: a |= b; break;
            case 0x40: a ^= b; break;
            case 0xDE: a *= b; break;
            }
            setVariable(&r, word(c + 1), a);
            break;
        }
        case 0x3C:
            setVariable(&r, word(c + 1), (unsigned int)variable(&r, word(c + 1)) + 1);
            break;
        case 0x3D:
            setVariable(&r, word(c + 1), (unsigned int)variable(&r, word(c + 1)) - 1);
            break;
        case 0x41:
            value = variable(&r, word(c + 1));
            setVariable(&r, word(c + 1), (unsigned int)value << (numberOrVariable(&r, c + 3) & 31));
            break;
        case 0x42: /* a negative value stays negative */
            value = variable(&r, word(c + 1));
            setVariable(&r, word(c + 1), (unsigned int)(value >> (numberOrVariable(&r, c + 3) & 31)));
            break;
        case 0x87:
            setVariable(&r, 0, (unsigned int)numberOrVariable(&r, c + 1));
            break;
        case 0x88:
            setVariable(&r, word(c + 1), (unsigned int)variable(&r, 0));
            break;
        case 0x8C: case 0x8D: /* one more or one fewer of an item */
            value = numberOrVariable(&r, c + 1);
            bag = bagOf(value);
            if (r.unsure || bag < 0) return XG_TALK_UNSURE; /* which item is not known from here on */
            if (c[0] == 0x8C) addItem(&r, bag, value);
            else removeItem(&r, bag, value);
            break;

        /* writes of what is not known here */
        case 0x2D: /* where an actor is: with nobody in the party place it writes nothing */
            if (actorNamed(&r, c[1]) == XG_TALK_NOBODY) break;
            forgetVariable(&r, word(c + 2));
            forgetVariable(&r, word(c + 4));
            forgetVariable(&r, word(c + 6));
            break;
        case 0x2E: /* where the actor looks */
        case 0x43: /* a random number, */
        case 0xA8: /* and one below a limit */
            forgetVariable(&r, word(c + 1));
            break;

        /* A camera move of no steps goes on three bytes further when the camera is ready for one, which is not known
         * here: past the wait that follows it. All the same for the reader if it is a wait. */
        case 0x9A:
            value = numberOrVariable(&r, c + 1);
            if ((r.unsure || value == 0) && (next >= size || w->code[next] != 0x26)) return XG_TALK_UNSURE;
            r.unsure = 0;
            break;

        case 0xFE:
            switch (c[1]) {
            case 0x0A:
                setVariable(&r, flagVariable(c + 2), (unsigned int)(variable(&r, flagVariable(c + 2)) | flagBit(c + 2)));
                break;
            case 0x0B:
                setVariable(&r, flagVariable(c + 2), (unsigned int)(variable(&r, flagVariable(c + 2)) & ~flagBit(c + 2)));
                break;
            case 0xBB: /* the vehicle */
            case 0xCD: /* the disc */
                forgetVariable(&r, word(c + 2));
                break;
            default:
                if (memchr(passedExtended, c[1], sizeof(passedExtended)) == NULL) return XG_TALK_UNSURE;
            }
            break;
        default:
            if (memchr(passed, c[0], sizeof(passed)) == NULL) return XG_TALK_UNSURE;
        }
        if (r.unsure) return XG_TALK_UNSURE; /* a test of something unknown */
        if (!held) next = word(c + otherwise);
        if (next >= size) return XG_TALK_UNSURE;
        pc = next;
    }
    return XG_TALK_UNSURE;
}

int xgTalkNext(const XgTalkWorld* w, int actor, int routine, int* line) {
    int at;
    return readRoutine(w, actor, routine, line, &at);
}

int xgTalkUnsureCommand(const XgTalkWorld* w, int actor, int routine, int* place) {
    int line;
    if (readRoutine(w, actor, routine, &line, place) != XG_TALK_UNSURE) *place = -1;
    if (*place < 0) return -1;
    const unsigned char* c = w->code + *place;
    return c[0] == 0xFE && *place + 1 < w->size ? 0xFE00 | c[1] : c[0];
}
