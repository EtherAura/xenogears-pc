#include <stddef.h>

#include "main/sprite.h"
#include "main/task.h"

SpriteActorCore* findOrDeleteStatusEffectSprite(SpriteActorCore* actor, s32 anim, s32 mode);
SpriteActorCore* deleteStatusEffectSprite(SpriteActorCore* actor, s32 anim);
void spawnStatusEffectSprite(SpriteActorCore* actor, s32 anim);

TaskHeader* spriteCallback2Var2;
u8 spriteBytecode2ExtendedE0_Var0;
SpriteVramData createSavePointMeshData_mode5;

enum {
    FOREIGN_OWNER, STALE_ID, CLEARED_OWNER_BIT, WRONG_VRAM,
    CHILD_A, CHILD_B, CHILD_C, ENTRY_COUNT
};

static TaskHeader* deletedOwners[ENTRY_COUNT];
static size_t deletionCount;
static SpriteActorCore spawnedChild;
static struct {
    int calls;
    SpriteActorCore* parent;
    u16* animation;
    SpriteVramData* vram;
    u8 flag;
} spawn;

static void recordDeletion(TaskHeader* owner) {
    if (deletionCount < ENTRY_COUNT) {
        deletedOwners[deletionCount] = owner;
    }
    ++deletionCount;
}

SpriteActorCore* spriteBytecode2ExtendedE0(SpriteActorCore* actor, u16* anim, SpriteVramData* vram) {
    ++spawn.calls;
    spawn.parent = actor;
    spawn.animation = anim;
    spawn.vram = vram;
    spawn.flag = spriteBytecode2ExtendedE0_Var0;
    return &spawnedChild;
}

static int checks;
#include "test/check.h"

int main(void) {
    TaskHeader parentOwner = { .m10_id.m0_id = 12 };
    TaskHeader foreignOwner = { .m10_id.m0_id = 12 };
    SpriteActorCore parent = { .m6C_owner = &parentOwner };
    SpriteVramData wrongVram = {0};
    TaskHeader tasks[ENTRY_COUNT] = {0};
    TaskHeader childOwners[ENTRY_COUNT] = {0};
    SpriteActorCore children[ENTRY_COUNT] = {0};
    u16 container[16] = { [10] = 24 };

    for (size_t i = 0; i < ENTRY_COUNT; ++i) {
        tasks[i].m0_owner = &parentOwner;
        tasks[i].m4_data = &children[i];
        tasks[i].mC_deleteCallback = recordDeletion;
        tasks[i].m14_ownerId.m0_id = parentOwner.m10_id.m0_id;
        tasks[i].m14_ownerId.m29 = 1;
        tasks[i].m18_pNext = i + 1 < ENTRY_COUNT ? &tasks[i + 1] : NULL;
        childOwners[i].mC_deleteCallback = recordDeletion;
        children[i].m6C_owner = &childOwners[i];
        children[i].m24_vramData = &createSavePointMeshData_mode5;
        children[i].mAF_animationId = 9;
    }
    tasks[FOREIGN_OWNER].m0_owner = &foreignOwner;
    tasks[STALE_ID].m14_ownerId.m0_id--;
    tasks[CLEARED_OWNER_BIT].m14_ownerId.m29 = 0;
    children[WRONG_VRAM].m24_vramData = &wrongVram;
    children[CHILD_B].mAF_animationId = 10;
    spriteCallback2Var2 = tasks;

    CHECK(findOrDeleteStatusEffectSprite(&parent, 9, 0) == &children[CHILD_A]);
    CHECK(deletionCount == 0);
    CHECK(findOrDeleteStatusEffectSprite(&parent, 42, 0) == NULL);
    CHECK(deletionCount == 0);

    CHECK(deleteStatusEffectSprite(&parent, 9) == NULL);
    CHECK(deletionCount == 2);
    CHECK(deletedOwners[0] == children[CHILD_A].m6C_owner);
    CHECK(deletedOwners[1] == children[CHILD_C].m6C_owner);

    deletionCount = 0;
    CHECK(findOrDeleteStatusEffectSprite(&parent, 42, 2) == NULL);
    CHECK(deletionCount == 3);
    CHECK(deletedOwners[0] == children[CHILD_A].m6C_owner);
    CHECK(deletedOwners[1] == children[CHILD_B].m6C_owner);
    CHECK(deletedOwners[2] == children[CHILD_C].m6C_owner);

    children[CHILD_B].mAF_animationId = 0xFF;
    deletionCount = 0;
    CHECK(findOrDeleteStatusEffectSprite(&parent, -1, 0) == &children[CHILD_B]);
    CHECK(findOrDeleteStatusEffectSprite(&parent, 255, 0) == NULL);
    CHECK(deletionCount == 0);

    createSavePointMeshData_mode5.m10_startOfAnimationContainer = (uptr)container;
    parent.m48_defaultAnimationBundle = container;
    spawnStatusEffectSprite(&parent, 9);
    CHECK(spawn.calls == 0);

    /* Keep the rejected entries in the list for both remaining spawn cases. */
    children[CHILD_A].mAF_animationId = 10;
    children[CHILD_C].mAF_animationId = 10;
    parent.m48_defaultAnimationBundle = NULL;
    spawnStatusEffectSprite(&parent, 9);
    CHECK(spawn.calls == 0);

    parent.m48_defaultAnimationBundle = container;
    spriteBytecode2ExtendedE0_Var0 = 7;
    spawnStatusEffectSprite(&parent, 9);
    CHECK(spawn.calls == 1);
    CHECK(spawn.parent == &parent);
    CHECK((const u8*)spawn.animation == (const u8*)container + 24);
    CHECK(spawn.vram == &createSavePointMeshData_mode5);
    CHECK(spawn.flag == 0);
    CHECK(spriteBytecode2ExtendedE0_Var0 == 7);
    CHECK(spawnedChild.mAF_animationId == 9);
    CHECK(spawnedChild.m74_targetEntitySprite == &parent);
    CHECK(spawnedChild.mB0_x8 == 1);
    CHECK(deletionCount == 0);

    printf("battle status sprite lifecycle: %d checks passed\n", checks);
    return 0;
}
