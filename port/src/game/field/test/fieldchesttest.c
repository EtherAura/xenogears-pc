/* A synthetic interaction with a full-inventory warning and an item message. */
#include <string.h>
#include "field/field.h"
#include "main/memory.h"
#include "pc_gameplay.h"
#include "../chest.h"
#include "test/check.h"

FieldScriptData* rawFieldScriptData;
u8* pCurrentFieldScriptFile;
sFieldScriptEntity* pCurrentFieldScriptActor;
s32 currentFieldActorId;
s32 g_totalActors = 1;

static int checks, size;
static u16 entry;

s32 getAllocationSize(HeapBlock* data) {
    return data == (HeapBlock*)rawFieldScriptData ? size + 0x10 + HEAP_GRAIN - 1 : 0;
}

u16 getScriptEntryPoint(s32 actor, s32 routine) {
    return actor == 0 && routine == 2 ? entry : 0;
}

int main(void) {
    struct { FieldScriptData header; u8 code[112]; } room = {0};
    sFieldScriptEntity actor = {0};
    u8* p = room.code;
    enum { start = 3, warning = start + 15, success = warning + 8, message = success + 22 };
    static const u8 script[] = {
        0xFE, 0x54, 0x34, 7, 0x80, 0x30, 4, /* count item 7 */
        2, 0x30, 4, 99, 0, 0x40, success, 0,
        0xD2, 20, 0, 0, 0x9C, 0xFE, 0x53, 0,
        0x74, 35, 0x80, 0x2C, 1, 0x26, 7, 0x80, 0x74, 52, 0x80,
        0xD0, 0, 0x80, 0, 0x80, 16, 0x80, 3, 0x80, 0, 0x80,
        0xD2, 21, 0, 0, 0x9C, 0x8C, 7, 0x80, 0xD2, 22, 0, 0, 0x9C
    };
    rawFieldScriptData = &room.header;
    room.header.m80_numActors = 1;
    pCurrentFieldScriptFile = p;
    pCurrentFieldScriptActor = &actor;
    actor.m8C_scriptSlots[0].m3_scriptIndex = 2;
    entry = start;
    memcpy(p + start, script, sizeof script);
    size = sizeof room;
    CHECK(pcFieldIsSpriteChest(0)); /* without an interaction in progress */
    CHECK(!pcFieldIsSpriteChest(-1) && !pcFieldIsSpriteChest(1));
    actor.mCC_scriptPC = warning;
    CHECK(!pcFieldIsChestMessage());
    actor.mCC_scriptPC = message + 8;
    CHECK(!pcFieldIsChestMessage()); /* follow-up */
    actor.mCC_scriptPC = message;
    CHECK(pcFieldIsChestMessage());
    CHECK(!memcmp(p + start, script, sizeof script));
    actor.m8C_scriptSlots[0].m3_scriptIndex = 1;
    CHECK(!pcFieldIsChestMessage());
    actor.m8C_scriptSlots[0].m3_scriptIndex = 2;
    entry = 0xFFFF;
    CHECK(!pcFieldIsChestMessage());
    CHECK(!pcFieldIsSpriteChest(0));
    entry = start;
    p[message + 4] = 0xA9; /* a choice in place of the wait */
    CHECK(!pcFieldIsChestMessage());
    CHECK(!pcFieldIsSpriteChest(0));
    p[message + 4] = 0x9C;
    p[start + 10] = 10; /* another kind of count check */
    CHECK(!pcFieldIsChestMessage());
    CHECK(!pcFieldIsSpriteChest(0));
    p[start + 10] = 99;
    for (size = sizeof room.header; size <= (int)sizeof room.header + message + 4; size++) {
        CHECK(!pcFieldIsChestMessage());
        CHECK(!pcFieldIsSpriteChest(0));
    }
    CHECK(pcFieldIsChestMessage());
    CHECK(pcFieldIsSpriteChest(0));
    size = sizeof room;
    /* The grant may precede the message. */
    memmove(p + message + 3, p + message, 5);
    p[message] = 0x8C;
    p[message + 1] = 7;
    p[message + 2] = 0x80;
    actor.mCC_scriptPC = message + 3;
    CHECK(pcFieldIsChestMessage());
    CHECK(pcFieldIsSpriteChest(0));
    p[message] = 0x09;
    CHECK(!pcFieldIsChestMessage());

    /* The extra busy flag must be cleared on the full-inventory branch. */
    memcpy(p + start, script, sizeof script);
    memmove(p + success + 11, p + success - 1, sizeof script - (success - 1 - start));
    memmove(p + start + 8, p + start + 2, success - start - 3);
    memcpy(p + start + 2, (u8[]){0x35, 2, 4, 1, 0, 0x40}, 6);
    memcpy(p + success + 5, (u8[]){0x35, 2, 4, 0, 0, 0x40}, 6);
    p[warning + 6 - 2] = success + 12;
    actor.mCC_scriptPC = message + 12;
    CHECK(pcFieldIsChestMessage());
    CHECK(pcFieldIsSpriteChest(0));
    p[success + 6] = 3;
    CHECK(!pcFieldIsChestMessage());

    /* A key check leads either to the animated lid or to a locked warning. */
    static const u8 locked[] = {
        0x02, 4, 1, 16, 0, 0x46, 12, 0, 0, 0, 0, 0,
        0x02, 4, 1, 8, 0, 0x46, 69, 0,
        0x74, 250, 0x80, 0xC0, 10, 0x80, 0x26, 1, 0x80, 0xC0, 10, 0x80,
        0x26, 1, 0x80, 0xC0, 10, 0x80, 0x3A, 4, 1, 4, 0, 0x40,
        0x74, 55, 0x80, 0x8C, 7, 0x80,
        0xD0, 0, 0x80, 0, 0x80, 16, 0x80, 3, 0x80, 0, 0x80,
        0xD2, 23, 0, 0, 0x9C, 1, 74, 0, 0xD2, 24, 0, 0, 0x9C, 0
    };
    entry = 0;
    memcpy(p, locked, sizeof locked);
    actor.mCC_scriptPC = 69;
    CHECK(!pcFieldIsChestMessage());
    actor.mCC_scriptPC = 61;
    CHECK(pcFieldIsChestMessage());
    CHECK(!pcFieldIsSpriteChest(0)); /* this one is a model */
    p[35] = 0x26;
    CHECK(!pcFieldIsChestMessage());
    printf("field chest messages: %d checks passed\n", checks);
    return 0;
}
