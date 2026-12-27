/* Chest item messages (Language & text). Recognise the successful pickup in
 * the actor's interaction script, independently of room, item and language.
 * The game runs the entire script, including the sound, animation, saved mark
 * and inventory change. Only the instruction opening this window is optional. */
#include "common.h"
#include "field/field.h"
#include "main/memory.h"
#include "pc_gameplay.h"

s32 getAllocationSize(HeapBlock* data);

static s32 word(const u8* p) {
    return p[0] | (p[1] << 8);
}

/* A locked chest uses a model instead of the usual sprite. Two bit tests
 * guard it. Only the unlocked branch pitches the lid three times (C0),
 * marks it open (3A), plays the pickup sound and gives the item (8C).
 * The second test's other target is the "locked" message. */
static int keyChest(const u8* code, s32 entry, s32 pc) {
    const u8* test = code + entry;
    const u8* lid;
    if (test[0] != 0x02 || test[5] != 0x46 || word(test + 6) != entry + 12 ||
        test[8] != 0 || test[12] != 0x02 || test[17] != 0x46 ||
        word(test + 13) != word(test + 1) || word(test + 18) <= pc || pc - entry != 61) return 0;
    lid = test + 20;
    return lid[0] == 0x74 && word(lid + 1) == 0x80FA && lid[3] == 0xC0 && lid[6] == 0x26 &&
           lid[9] == 0xC0 && lid[12] == 0x26 && lid[15] == 0xC0 && lid[18] == 0x3A &&
           word(lid + 19) == word(test + 1) && lid[24] == 0x74 && word(lid + 25) == 0x8037 &&
           lid[27] == 0x8C && lid[30] == 0xD0;
}

static int chestWindow(const u8* code, s32 size, s32 entry, s32 pc) {
    const u8* count;
    const u8* check;
    const u8* box;
    s32 success, release;

    /* The item window setup (D0) is immediately before the message, except
     * for chests that give the item (8C) between the two. Leave choices alone. */
    if (entry < 0 || pc < entry + 20 || pc > 0xFFFF - 5 || pc + 5 > size ||
        code[pc] != 0xD2 || code[pc + 4] != 0x9C) return 0;
    box = code + pc - 11;
    if (code[pc - 3] == 0x8C) box -= 3;
    if (box[0] != 0xD0 || word(box + 1) != 0x8000 || word(box + 3) != 0x8000 ||
        word(box + 5) != 0x8010 || word(box + 7) != 0x8003 || word(box + 9) != 0x8000) return 0;
    if (code[entry] == 0x02) return keyChest(code, entry, pc);

    /* Routine 2 locks input (FE 54), counts the item (34) and optionally
     * saves and sets the item name variable (35 twice). One chest sets a
     * busy flag before the count and clears it on both exit paths. */
    if (code[entry] != 0xFE || code[entry + 1] != 0x54) return 0;
    count = code + entry + 2;
    if (*count == 0x35 && word(count + 3) == 1 && count[5] == 0x40) count += 6;
    if (*count != 0x34) return 0;
    check = count + 5;
    if (*check == 0x35) {
        if (code + pc - check < 12 || check[6] != 0x35) return 0;
        check += 12;
    }

    /* The test of that count against 99 branches past the full-inventory
     * message (D2, 9C), the input release and STOP. Never skip the warning. */
    if (code + pc - check < 13 || check[0] != 0x02 || word(check + 1) != word(count + 3) ||
        word(check + 3) != 99 || check[5] != 0x40 || check[8] != 0xD2 || check[12] != 0x9C) return 0;
    success = word(check + 6);
    if (success < (check - code) + 16 || success > pc || code[success - 1] != 0x00) return 0;
    release = success - 3;
    if (count != code + entry + 2) {
        if (success < (check - code) + 22 || code[success - 7] != 0x35 ||
            word(code + success - 6) != word(code + entry + 3) || word(code + success - 4) != 0) return 0;
        release -= 6;
    }
    if (code[release] == 0xFE && code[release + 1] == 0x52) release -= 2;
    if (code[release] != 0xFE || code[release + 1] != 0x53) return 0;

    /* Exclude any later conversation following the opening sequence. */
    return pc - success >= 20 && pc - success <= 28;
}

int pcFieldIsChestMessage(void) {
    s32 size, offset;
    sFieldScriptEntity* actor = pCurrentFieldScriptActor;

    if (!actor || actor->mCE_currentScriptSlot >= 8 ||
        actor->m8C_scriptSlots[actor->mCE_currentScriptSlot].m3_scriptIndex != 2 ||
        !rawFieldScriptData || currentFieldActorId < 0 ||
        currentFieldActorId >= g_totalActors) return 0;

    /* As in partychange.c, exclude the loader's spare bytes and heap padding. */
    size = getAllocationSize((HeapBlock*)rawFieldScriptData) - 0x10 - (HEAP_GRAIN - 1);
    if (size <= 0x84 || g_totalActors > (size - 0x84) / 0x40 || rawFieldScriptData->m80_numActors != g_totalActors)
        return 0;
    offset = 0x84 + g_totalActors * 0x40;
    if (pCurrentFieldScriptFile != (u8*)rawFieldScriptData + offset) return 0;
    return chestWindow(pCurrentFieldScriptFile, size - offset, getScriptEntryPoint(currentFieldActorId, 2),
                       actor->mCC_scriptPC);
}
