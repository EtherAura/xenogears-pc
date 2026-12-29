/*
 * A Gear's program that its model does not have (xg-htn.63.12.15).
 *
 * A Gear moves by the programs in its model's animation file, words that
 * processMechaAnimData_battle runs (b_800A8B0C.c), and an enemy's script
 * orders an attack by its program's number. The Seraphs of enemy set 74 order
 * one they lack: 48, the cast of an Ether. They belong to a scene that plays
 * by itself, with the ordinary Seraphs' scripts but models made for the scene.
 * Nobody has a turn there, so the original never gets to it; the boss gauntlet
 * makes a fight of it, and the word behind the model's table was run as a
 * program: the game closed. No other set of the four discs orders a program
 * its model lacks.
 *
 * Such a cast runs the ordinary Seraphs' own program of that number, read from
 * the player's disc: a program names its poses by number, and the scene's
 * models have the ones a cast needs. Where that does not work (no Ether in the
 * turn, a model without the poses, another file on the disc), the attack shows
 * its damage and hands the turn on.
 */
#include "common.h"
#include "main/filesystem.h"
#include "battle/battle.h"
#include "field_mecha/mecha.h"
#include "pc_game.h"
#include "pc_host.h"

int printf(const char* fmt, ...); /* the host C library's */
extern s32 allocateJumpAnimationStructVar0;
extern sJumpAnimationControlStruct* jumpAnimationControlStruct;

/* A word: the operation in the low byte, its operand in the high one. */
#define OP(op, operand) ((op) | (operand) << 8)
enum {
    END = 0x00,
    WAIT = 0x01,             /* the next word's frames */
    TURN_OVER = 0x02,        /* the battle goes on with the turn's next step */
    FREE_FILE = 0x06,        /* the Gear's extra file */
    STOP_READING = 0x07,     /* the disc */
    LET_GO = 0x0A,           /* a bone's movement ends */
    STAND = 0x0C,            /* no speed */
    POSE = 0x11,             /* the operand's; next: over and over, or once */
    TO_POSE = 0x13,          /* next: the pose; then: its frames */
    START = 0x14,            /* those Gears' program; next: OP(whose, number) */
    POSED = 0x21,            /* wait for the pose's end */
    EFFECTS_OVER = 0x2F,     /* wait for the effects' end */
    GO = 0x32,               /* next: how many bytes on, from GO itself */
    SHOW_DAMAGE = 0x3F,
    TURN_TO_AIM = 0x43,
    AIM = 0x58,              /* a Gear */
    AIM_ARENA = 0x5A,        /* one of the arena's points */
    AIM_PLACE = 0x60,        /* the middle of the Gear's place */
    GO_IF_SHARED = 0x61,     /* as GO, when an opponent shares the place */
    DISC_FREE = 0x6C,        /* wait for the disc */
    EFFECT_READY = 0x72,     /* wait for the Ether's effect */
    LOAD_EFFECT = 0x73,      /* the Ether's */
};
#define TARGETS 0xFF         /* the attack's; as START's `whose`: each Gear's own */
#define REST 0xFF            /* the pose the Gear waits its turn in */

#define ORDINARY_SERAPHS 72  /* an enemy set; its first Gear casts */
#define WORDS 64             /* a cast has 42 */
#define SECTOR 2048          /* a disc sector's data; 24 bytes come before it */

/* What stands in is not const: the game's program pointers are not, and a save
 * state keeps both the words and a Gear's place in them with the battle's data. */
static sMechaDataTable2_4_8 cast[WORDS]; /* the disc's, once a Gear needed it */
static sMechaDataTable2_4_8 onlyDamage[] = {
    OP(SHOW_DAMAGE, 0), OP(EFFECTS_OVER, 0), OP(START, TARGETS), OP(TARGETS, 1), OP(TURN_OVER, 0), OP(END, 0),
};

/* An operation's words, itself included; 0 for one that no cast has. */
static s32 length(s32 op) {
    switch (op) {
    case END: case TURN_OVER: case FREE_FILE: case STOP_READING: case LET_GO: case STAND: case POSED:
    case EFFECTS_OVER: case TURN_TO_AIM: case AIM: case AIM_ARENA: case AIM_PLACE: case DISC_FREE:
    case EFFECT_READY: case LOAD_EFFECT:
        return 1;
    case WAIT: case POSE: case START: case GO: case GO_IF_SHARED:
        return 2;
    case TO_POSE:
        return 3;
    }
    return 0;
}

/* Whether `words` hold a whole cast, and `poses` every pose it names. */
static s32 isCast(const sMechaDataTable2_4_8* words, const sMechaDataTable2_4_4_array* poses) {
    s32 i, n, loads = 0, over = 0;

    for (i = 0; i < WORDS; i += n) {
        s32 op = words[i] & 0xFF, pose = REST;
        n = length(op);
        if (n == 0 || i + n > WORDS) return 0;
        if (op == END) return loads && over;
        if (op == LOAD_EFFECT) loads = 1;
        if (op == TURN_OVER) over = 1;
        if ((op == GO || op == GO_IF_SHARED) && i * 2 + words[i + 1] >= WORDS * 2) return 0;
        if (op == POSE) pose = words[i] >> 8;
        if (op == TO_POSE) pose = words[i + 1] & 0xFF;
        if (pose != REST && (pose >= poses->m0_count || poses->m4_keyframes[pose] == NULL)) return 0;
    }
    return 0;
}

/* `n` bytes at `at` of a file of the disc (its first sector, its size), from
 * the image: the game's own reading may be busy, with the effect for one. */
static s32 readDisc(const s32* file, u32 at, void* out, u32 n) {
    u8 sector[2352];
    u32 i;

    if (file[1] < 0 || at > (u32)file[1] || n > (u32)file[1] - at) return 0;
    for (i = 0; i < n; i++, at++) {
        if ((i == 0 || at % SECTOR == 0) && !cdReadRawSector(file[0] + at / SECTOR, sector)) return 0;
        ((u8*)out)[i] = sector[24 + at % SECTOR];
    }
    return 1;
}

/* The ordinary Seraphs' program `id` into `cast`, if it is a cast that a Gear
 * with `poses` can play. Their file: a set's Gears from byte 8 on, each its
 * model's place; the model's second word: its animations' place in it; there a
 * count, the poses' place, then the programs' places. */
static s32 readCast(s32 id, const sMechaDataTable2_4_4_array* poses) {
    sMechaDataTable2_4_8 words[WORDS] = {0};
    s32 dir[2], file[2], i;
    u32 model, table, count, at, left;

    getCurrentDirectory(&dir[0], &dir[1]);
    setCurrentDirectory(0xC, 1); /* the enemy sets' */
    file[0] = getFileStartSector(ORDINARY_SERAPHS * 2 + 3);
    file[1] = getFileSize(ORDINARY_SERAPHS * 2 + 3);
    setCurrentDirectory(dir[0], dir[1]);
    if (!readDisc(file, 8, &model, 4) || !readDisc(file, model + 4, &table, 4)) return 0;
    table += model;
    if (!readDisc(file, table, &count, 4) || (u32)id + 1 >= count || !readDisc(file, table + 8 + id * 4, &at, 4)) return 0;
    at += table;
    left = at < (u32)file[1] ? file[1] - at : 0;
    if (!readDisc(file, at, words, left < sizeof words ? left : sizeof words) || !isCast(words, poses)) return 0;
    for (i = 0; i < WORDS; i++) cast[i] = words[i];
    return 1;
}

/* The program `gear` starts for a number below 0x50 of `owner`'s model: the
 * model's own; without one, the turn's attack gets what stands in for it, and
 * anything else none: the Gear stays as it is. */
sMechaDataTable2_4_8* pcGearProgram(const sLoadedMechas* gear, const sLoadedMechas* owner, s32 id) {
    const sMechaDataTable2_4* anim =
        (const sMechaDataTable2_4*)((const u8*)owner->m8_bytecodeTable - offsetof(sMechaDataTable2_4, m8_bytecode));
    s32 step = allocateJumpAnimationStructVar0 - 1; /* processMechaBattleAnimation is past it already */
    s32 i, casts;

    if (id < anim->m0_count - 1) { /* the table's first entry is the poses' */
        return owner->m8_bytecodeTable[id];
    }
    if (jumpAnimationControlStruct == NULL || jumpAnimationControlStruct->m4A == 0 ||
        battleMechas[jumpAnimationControlStruct->m24_entity] != gear || step < 0 ||
        battleCurrentDamages[step].m47_battleAnimationToPlay != id) {
        return NULL;
    }
    for (i = 0; i < step && battleCurrentDamages[i].m47_battleAnimationToPlay != 0xF4; i++) { /* the Ether's choice */
    }
    casts = i < step && readCast(id, gear->m14_keyframes);
    printf("battle: the Gear in place %d has no program %d: %s\n", gear->m20_mechaEntryId, id,
           casts ? "it casts by the ordinary Seraphs'" : "its damage alone");
    return casts ? cast : onlyDamage;
}
