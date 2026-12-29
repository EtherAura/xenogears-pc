/* On-foot Party Change. Only a scripted menu 1 leaves the field. */
#include "common.h"
#include "field/field.h"
#include "main/filesystem.h"
#include "main/game_state.h"
#include "main/memory.h"
#include "pc_arena.h"
#include "pc_gameplay.h"
#include "pc_minigame.h"
#include "pc_retail_heap.h"
#include "partychange.h"
#include "partyroom.h"

extern u8 g_menuDisabled;
extern s32 g_menuIdToOpen;
extern s32 g_menuOpenCount;
extern u8 renderCharsDisabled;
extern s32 playerCanRun;
extern s32 g_playerControlledActor;
extern s16 fieldRandomBattleVar;
extern s16 windowOpenBF;
extern FieldBss_800B2184 op9DVar1;
extern s32 bootModeReady;
extern s32 fieldExecuteVar3;
extern s32 fieldChangePrevented;
extern u8 fieldTransitionCompleted;
extern s32 fieldTransitionInProgress;
extern s32 iRam800adb70;
extern s32 playMusicAuthorized;
extern s32 musicVar2;
extern s32 fieldBattleRequested;
extern s32 bBattleSequenceInitialized;
extern s32 fieldBattleMusicPending;
extern s32 battleStartSaveWritePending;
extern s32 battlingModeReady;
extern s32 characterOrGearsLoadingInProgress;
extern s32 fieldMapNumber;
extern s32 g_playTimeInVsync;
extern u16 g_padButtonForField, inputAllowedMask, inputAllowedMask2;
extern s32 g_updateAllEntitiesSub2Var0;
unsigned pcPadRegionalButtons(unsigned buttons); /* port/src/system/pad.c */
s16 remapPadButtons(s32 buttons); /* src/main/pad.c */
extern FieldBss_800AF880 fieldSceneState;
extern sFieldEntity* pCurrentFieldEntity;
extern s32 currentScriptFinished, g_breakCurrentScript, fieldExecuteVar1, fieldScriptInitVar0;
extern s16 OPX_21_Sub0;
extern s32 opA0_var0, opA0_var1;
extern void* partyCharacterBuffers[3];
extern s16 partyGearSwitchFlags[3];
s32 isFieldTransitionPermittedByLoading(void);
s32 getAllocationSize(HeapBlock* data);
s32 findCharacterInParty(s32 character);
void emptyPartySlot(s32 slot);
void resetFieldScriptEntityValues(s32 index);
void resetFieldScriptEntityGraphicEntity(s32 actorId, s32 vramSlot, void* setup, s32 clutBank, s32 clutX, s32 source, s32 flags);
void spriteActorSetTimeScale(SpriteActorCore* actor, s32 timeScale);
void spriteActorSetSpecialAnimation(SpriteActorCore* actor, void* animation);
s32 executeFieldScript(s32 maxCycles);
void OP_INIT_ENTITY_SCRIPT_sub1(void);
void resetPartyFollowStructs(void);
void setVarsForCurrentParty(void);

/* Saved in the field module's BSS alongside resume.c's fieldMenu. */
static struct {
    u8 requested;
    u8 openingParty[3];
    PcPartyChangeHold hold;
} fieldPartyChange;

/* The script section includes the actor directory. The heap adds alignment
 * padding after the loader's spare 16 bytes. Neither may supply a STOP.
 * A separate field module variable is zero in states from older builds. */
static s32 partyScriptSize;

void pcFieldPartyScriptSize(int bytes) {
    partyScriptSize = bytes;
}

static int hasPartyControl(int expectedMenu) {
    int table, config;

    /* fieldEntryPoint's menu gates and arena_field.c's playerFree. The
     * loading test includes the drive, song, animation and async party read. */
    if (!pcGameplayPartyChangeAnywhere() || g_menuDisabled || g_menuIdToOpen != expectedMenu || g_menuOpenCount ||
        playerCanRun != 1 || fieldRandomBattleVar || renderCharsDisabled || op9DVar1.m48_noUpdatesToPartyMembers ||
        op9DVar1.m4B_partyFollowDisabled || op9DVar1.m1CA_playerIsntPartyLeader) {
        return 0;
    }
    if (D_800AFB10 == NULL || g_playerControlledActor < 0 || g_playerControlledActor >= g_totalActors ||
        D_800AFB10[g_playerControlledActor].m4C_scriptEntity == NULL ||
        (D_800AFB10[g_playerControlledActor].m4C_scriptEntity->m0_fieldScriptFlags & 0x1800)) {
        return 0;
    }
    if (bootModeReady != -1 || fieldExecuteVar3 != -1 || fieldChangePrevented != -1 || !fieldTransitionCompleted ||
        fieldTransitionInProgress || iRam800adb70 || playMusicAuthorized != -1 || musicVar2 == 1 ||
        fieldBattleRequested || bBattleSequenceInitialized || fieldBattleMusicPending || battleStartSaveWritePending ||
        battlingModeReady != -1 || characterOrGearsLoadingInProgress || isFieldTransitionPermittedByLoading() != 0) {
        return 0;
    }
    if (pcArenaMatchOn() || pcArenaSession() != PC_ARENA_IDLE || pcVersusSession() != PC_VERSUS_IDLE ||
        pcGauntletState() || pcMinigameMatch(NULL) >= 0 || pcArenaPending() || pcVersusPending(&table, &config)) {
        return 0;
    }
    return 1;
}

/* Keep the original phase numbers in older field states. */
enum { IDLE, TIMING, SPENT, TIMING_NOTICE };

static int partyChangePhase(int expectedMenu) {
    if (!hasPartyControl(expectedMenu)) return SPENT;
    if (pcFieldPartyChangeMask()) return TIMING;

    /* Even a Gear field can have a leader on foot. Check the leader,
     * and keep quiet if a dialogue opened after the player update. */
    if (windowOpenBF || gameState.m22B1_isOnGear[0] || partyFieldActorIds[0] != g_playerControlledActor ||
        (D_800AFB10[g_playerControlledActor].m4C_scriptEntity->m0_fieldScriptFlags & 0x600) != 0x400) {
        return SPENT;
    }
    return TIMING_NOTICE;
}

int pcFieldPartyChangeAvailable(void) {
    return partyChangePhase(0xFF) == TIMING;
}

int pcFieldPartyChangeRequest(void) {
    if (!pcFieldPartyChangeAvailable()) {
        return 0;
    }
    __builtin_memcpy(fieldPartyChange.openingParty, gameState.m1D34_currentParty, sizeof(fieldPartyChange.openingParty));
    fieldPartyChange.requested = 1;
    g_menuIdToOpen = 1;
    return 1;
}

int pcFieldPartyChangeIsFreePlay(void) {
    /* A script can replace a pending request. OPX_56 and OPX_CF both
     * increment g_menuOpenCount even when they request the same menu. */
    return fieldPartyChange.requested && g_menuIdToOpen == 1 && g_menuOpenCount == 0;
}

int pcFieldPartyChangeReturn(void) {
    int freePlay = pcFieldPartyChangeIsFreePlay();

    fieldPartyChange.requested = 0;
    return freePlay;
}

typedef struct {
    s32 actor[3];
    s32 oldSlot[3]; /* -1 for a joining member */
    u32 members;
} PartySwap;

typedef struct {
    s32 actor[11]; /* first binding per character, 0xFF if unusable */
    u32 roster, active, borrowedSlots;
} PartyRoom;

/* OPX_21 and OP_5C can leave another sprite on a party bundle, even
 * hidden. Room sprites have bit 7 set in the source. bindPartySwap
 * handles the slot's own actor. Absent characters get a dummy sprite
 * with both the VM and actor off. */
static u32 borrowedPartySlot(s32 i) {
    const sFieldEntity* entity = &D_800AFB10[i];
    const sFieldScriptEntity* actor = entity->m4C_scriptEntity;
    s32 slot;

    if (!actor || !(entity->m5A_spriteFlags & 1)) return 0;
    slot = actor->m126_spriteSource;
    if (slot >= 3) return 0;
    /* OPX_21 uses bank 2 for a real borrower, even if its script later
     * hides or stops it. Only a missing character gets the bank 1 dummy. */
    if (actor->m130_x1C == 2) return 1u << slot;
    if (currentParty[slot] != 0xFF && partyFieldActorIds[slot] == i) return 0;
    /* OP_5C keeps bit 0x400 even if the Gear is later hidden. */
    if (slot == 0 && actor->m130_x1C == 1 &&
        (actor->m0_fieldScriptFlags & 0x401) == 1 && (actor->m4_flags & 0x100000)) return 0;
    return 1u << slot;
}

/* OP_REMOVE_FROM_CURRENT_PARTY need not change either mask. Admit only
 * visits where the field scripts themselves offer a repeatable choice. */
static int storyAllowsPartyChange(const u8* opening) {
    int progress = fieldVars[0];

    /* 466, actor 12: only progress 181 keeps the attendant. */
    if (fieldMapNumber == 466) return progress == 181;
    /* 301, actor 12: the choice at 05A6 requires three members. Stay
     * past actor 14's early story scene, with normal party updates.
     * After 339 wait for a repeat talk or both scene flags (03A5, 042C). */
    if (fieldMapNumber == 301) {
        if (opening[2] == 0xFF || fieldVars[0x400 / 2] || progress < 165 || progress > 353) return 0;
        return progress <= 339 || fieldVars[0x402 / 2] == 1 || (fieldVars[0x1CA / 2] & 0x140) == 0x140;
    }
    /* 593 sets progress 234. 596 locks Fei and masks character 8. Only
     * phase 110 removes the separate NPCs for reserve members. Actors
     * 596:27 and 603:15 offer the menu again. The connecting rooms do
     * not change the party or progress. */
    return fieldMapNumber >= 596 && fieldMapNumber <= 606 && progress == 234 &&
           fieldVars[0x14C / 2] == 110 && (gameState.m2318_partyFrameLock & 1) &&
           !(gameState.m1D32_partyFrameMask & (1 << 8));
}

/* Inspect the field once for all possible swaps. Each choice and the final
 * swap use the saved opening party even if the menu changed the kernel's. */
static int readPartyRoom(PartyRoom* room, const u8* opening) {
    u32 seen = 0;
    s32 i, slot, id, pc, size, offset;

    /* Gear fields load Gear bundles even for a dismounted player (kernel.c). */
    if (opening[0] == 0xFF || !D_800AFB10 || !rawFieldScriptData || !pCurrentFieldScriptFile ||
        partyFieldActorIds[0] != g_playerControlledActor || (fieldMapNumber & 0xC000) ||
        !storyAllowsPartyChange(opening)) {
        return 0;
    }
    size = getAllocationSize((HeapBlock*)rawFieldScriptData) - 0x10;
    if (partyScriptSize < 0 || partyScriptSize > size) return 0;
    /* Old states lack the section size. Stay inside the smallest possible
     * script until the next room load supplies it. */
    size = partyScriptSize ? partyScriptSize : size - (HEAP_GRAIN - 1);
    if (size <= 0x84 || g_totalActors <= 0 || g_totalActors > (size - 0x84) / 0x40 ||
        rawFieldScriptData->m80_numActors != g_totalActors) return 0;
    offset = 0x84 + g_totalActors * 0x40;
    if (pCurrentFieldScriptFile != (u8*)rawFieldScriptData + offset) return 0;
    size -= offset;

    /* The shortcut stays in this room. Do not skip a real menu-return
     * routine or run one intended for a different kind of menu. */
    pc = getScriptEntryPoint(0, 3);
    if (pc >= size || pCurrentFieldScriptFile[pc] != 0) return 0;

    /* initMenuGlobals hides unavailable members and applyPartyChangeAndExit
     * packs the survivors even without a swap. Require a synced, packed party. */
    room->roster = gameState.m1D30_partyMemberBitField & gameState.m1D32_partyFrameMask & 0x7FF;
    room->active = 0;
    for (slot = 0; slot < 3; slot++) {
        id = opening[slot];
        if (currentParty[slot] != id) return 0;
        if (id == 0xFF) continue;
        if (gameState.m22B1_isOnGear[slot] || id >= 11 || !(room->roster & (1u << id)) ||
            (room->active & (1u << id)) || (slot && opening[slot - 1] == 0xFF)) return 0;
        i = partyFieldActorIds[slot];
        if (i == 0xFF || i < 0 || i >= g_totalActors || !D_800AFB10[i].m4C_scriptEntity ||
            D_800AFB10[i].m4C_scriptEntity->mE4_playableCharacterId != id || !D_800AFB10[i].m4_pVramSpriteSheet) {
            return 0;
        }
        room->active |= 1u << id;
    }

    room->borrowedSlots = 0;
    for (id = 0; id < 11; id++) room->actor[id] = 0xFF;
    for (i = 0; i < g_totalActors; i++) {
        room->borrowedSlots |= borrowedPartySlot(i);
        pc = getScriptEntryPoint(i, 0);
        id = pcPartyEntryMember(pCurrentFieldScriptFile, size, pc);
        if (id < 0 || (seen & (1u << id))) continue;
        seen |= 1u << id;
        if (i == 0xFF || !D_800AFB10[i].m4C_scriptEntity ||
            ((D_800AFB10[i].m5A_spriteFlags & 1) && !D_800AFB10[i].m4_pVramSpriteSheet)) continue;
        /* Survivors keep their running scripts. Only joiners run entry zero. */
        slot = findCharacterInParty(id);
        if (slot < 0) {
            const sFieldScriptEntity* actor = D_800AFB10[i].m4C_scriptEntity;
            if (!(actor->m0_fieldScriptFlags & 1) || !(actor->m4_flags & 0x100000) ||
                !pcPartyEntrySafe(pCurrentFieldScriptFile, size, pc, NULL)) continue;
        } else if (partyFieldActorIds[slot] != i) {
            continue;
        }
        room->actor[id] = i;
    }
    return 1;
}

static int planPartySwap(PartySwap* swap, const PartyRoom* room, const u8* party) {
    s32 slot, id;

    if (party[0] == 0xFF) return 0;
    swap->members = 0;
    for (slot = 0; slot < 3; slot++) {
        id = party[slot];
        if ((room->borrowedSlots & (1u << slot)) && id != currentParty[slot]) return 0;
        swap->actor[slot] = 0xFF;
        if (id == 0xFF) continue;
        if (id >= 11 || !(room->roster & (1u << id)) || (swap->members & (1u << id)) ||
            (slot && party[slot - 1] == 0xFF) || room->actor[id] == 0xFF) {
            return 0;
        }
        swap->members |= 1u << id;
        swap->actor[slot] = room->actor[id];
        swap->oldSlot[slot] = findCharacterInParty(id);
    }
    /* Actor 13 in 301 spawns a separate NPC for character 7 only at
     * room load. Leave that membership alone until the next reload. */
    if (fieldMapNumber == 301 && ((room->active ^ swap->members) & (1u << 7))) return 0;
    return !((room->active ^ swap->members) & gameState.m2318_partyFrameLock);
}

static int isOpeningParty(const u8* party) {
    return !__builtin_memcmp(party, fieldPartyChange.openingParty, sizeof(fieldPartyChange.openingParty));
}

static int planMenuPartySwap(PartySwap* swap, const u8* party) {
    PartyRoom room;

    return readPartyRoom(&room, fieldPartyChange.openingParty) && planPartySwap(swap, &room, party);
}

int pcFieldPartyChangeCanSwap(const u8 party[3]) {
    PartySwap swap;

    if (!pcFieldPartyChangeIsFreePlay() || isOpeningParty(party)) return 1;
    return planMenuPartySwap(&swap, party);
}

unsigned int pcFieldPartyChangeMask(void) {
    const u8* opening = gameState.m1D34_currentParty;
    PartyRoom room;
    PartySwap swap;
    u32 mask = 0;
    s32 slot, id;

    if (!readPartyRoom(&room, opening)) return 0;
    for (id = 0; id < 11; id++) {
        if (!(room.roster & ~room.active & (1u << id))) continue;
        for (slot = 0; slot < 3 && opening[slot] != 0xFF; slot++) {
            u8 party[3] = { opening[0], opening[1], opening[2] };
            party[slot] = id;
            if (planPartySwap(&swap, &room, party)) {
                mask |= 1u << id;
                break;
            }
        }
    }
    return mask;
}

/* openFieldMenu has restored directory 4 and allocated empty slot buffers.
 * Stage all reads before writing any of them. A failed read or allocation
 * leaves the normal menu reload free to use the original file table. */
static int loadPartySwap(void) {
    void* files[3] = { NULL, NULL, NULL };
    s32 i, file, size, ok = 1;
    s32 previous = setHeapAllowFailure(1);

    for (i = 0; i < 3 && gameState.m1D34_currentParty[i] != 0xFF; i++) {
        file = gameState.m1D34_currentParty[i] + 5;
        size = getFileSizeAligned(file);
        if (size < 4 || !(files[i] = allocateHeap(PC_HEAP_BYTES(size), 1)) ||
            readFile(file, files[i], 0, 0x80) < 0 || waitReadCompletion(0) != 0 ||
            !*(u32*)files[i] || *(u32*)files[i] > sizeof(sPartyCharacterBuffer)) {
            ok = 0;
            break;
        }
    }
    setHeapAllowFailure(previous);
    for (i = 0; i < 3 && files[i]; i++) {
        if (ok) decompress(files[i], partyCharacterBuffers[i]);
        freeHeap(files[i]);
    }
    return ok;
}

/* resetFieldScriptEntityValues clears these ownership bits. Release the
 * associated allocations as freeFieldEntity would, keeping the actor itself. */
static void releasePartyScriptData(sFieldScriptEntity* actor) {
    if (actor->m134_x7) {
        freeHeap(actor->m110_modelRotation2);
        actor->m110_modelRotation2 = NULL;
    }
    if (actor->m12C_xC) {
        freeHeap(actor->m114_movementBoundingZone);
        actor->m114_movementBoundingZone = NULL;
    }
    if (actor->m124_special2dAnimationId != -1) {
        freeHeap(actor->m120_special2dAnimation);
    }
}

/* Undo arrival at the field entrance. Retain fractional coordinates, the
 * exact floor (even on overlapping meshes) and all three facing angles. */
static void placePartyActor(const sFieldScriptEntity* leader, s16 maxY) {
    sFieldScriptEntity* actor = pCurrentFieldScriptActor;

    actor->m20_position = leader->m20_position;
    actor->m10_walkmeshId = leader->m10_walkmeshId;
    __builtin_memcpy(actor->m8_currentWalkMeshTriangle, leader->m8_currentWalkMeshTriangle,
                     sizeof(actor->m8_currentWalkMeshTriangle));
    actor->m14_currentTriangleFlag = leader->m14_currentTriangleFlag;
    actor->m50_surfaceNormal = leader->m50_surfaceNormal;
    actor->m104_rotation = leader->m104_rotation;
    actor->m106_currentRotation = leader->m106_currentRotation;
    actor->m108_rotation3 = leader->m108_rotation3;
    actor->m0_fieldScriptFlags &= ~0x1800;
    actor->m74_touchedActor = 0xFF;
    actor->m30_stepVector = (VECTOR){ 0 };
    actor->m40_externalStep = (VECTOR){ 0 };
    actor->mF0_fallSpeed = 0;
    OP_INIT_ENTITY_SCRIPT_sub1(); /* both matrices and the sprite, rounding Y */
    actor->m72_elevation = leader->m72_elevation;
    actor->mEC_elevation = leader->mEC_elevation;
    pCurrentFieldEntity->m4_pVramSpriteSheet->m84_maxY = maxY;
}

static void bindPartySwap(const PartySwap* swap) {
    sFieldEntity* savedEntity = pCurrentFieldEntity;
    sFieldScriptEntity* savedActor = pCurrentFieldScriptActor;
    u16 savedPC = savedActor ? savedActor->mCC_scriptPC : 0;
    s32 savedId = currentFieldActorId, savedBreak = g_breakCurrentScript, savedFinished = currentScriptFinished;
    s32 savedCycles = fieldExectuteMaxCycles, savedExecute = fieldExecuteVar1, savedInit = fieldScriptInitVar0;
    s16 savedOffset = OPX_21_Sub0;
    s16 yaw = fieldSceneState.m164_cameraRotationBetweenEyeAndAt.vy;
    s32 angle = opA0_var0, angleFP = opA0_var1;
    s32 oldPlayer = partyFieldActorIds[0];
    sFieldScriptEntity leader = *D_800AFB10[oldPlayer].m4C_scriptEntity;
    s16 maxY = D_800AFB10[oldPlayer].m4_pVramSpriteSheet->m84_maxY;
    s32 slot, id;
    sFieldScriptEntity* actor;

    /* emptyPartySlot expects a calling script, even between field frames. */
    pCurrentFieldScriptActor = &leader;
    for (slot = 0; slot < 3; slot++) {
        id = currentParty[slot];
        if (id != 0xFF && !(swap->members & (1u << id))) {
            D_800AFB10[partyFieldActorIds[slot]].m58_flags |= 0x20;
            releasePartyScriptData(D_800AFB10[partyFieldActorIds[slot]].m4C_scriptEntity);
            emptyPartySlot(slot);
        }
    }
    for (slot = 0; slot < 3; slot++) {
        currentParty[slot] = asyncPartyCharacterLoadingTable[slot] = gameState.m1D34_currentParty[slot];
        partyFieldActorIds[slot] = swap->actor[slot];
        partyGearSwitchFlags[slot] = gameState.m22B1_isOnGear[slot] = 0;
    }
    setVarsForCurrentParty();
    fieldExecuteVar1 = 0;
    for (slot = 0; slot < 3 && currentParty[slot] != 0xFF; slot++) {
        id = swap->actor[slot];
        currentFieldActorId = id;
        pCurrentFieldEntity = &D_800AFB10[id];
        pCurrentFieldScriptActor = actor = pCurrentFieldEntity->m4C_scriptEntity;
        if (swap->oldSlot[slot] < 0) {
            releasePartyScriptData(actor);
            resetFieldScriptEntityValues(id);
            actor->mCC_scriptPC = getScriptEntryPoint(id, 0);
            currentScriptFinished = 0;
            executeFieldScript(0xFFFF);
        } else if (slot != swap->oldSlot[slot] && !(actor->m126_spriteSource & 0x80)) {
            /* A survivor keeps its running scripts. Its sprite references
             * the old bundle and VRAM slot unless supplied by the room. */
            resetFieldScriptEntityGraphicEntity(id, slot, partyCharacterBuffers[slot], 1, 0, slot, 1);
            actor->mE8_currentAnimationId = 0; /* the new sprite starts on animation zero */
            spriteActorSetTimeScale(pCurrentFieldEntity->m4_pVramSpriteSheet, actor->m76_timeScale);
            if (actor->m124_special2dAnimationId != -1) {
                spriteActorSetSpecialAnimation(pCurrentFieldEntity->m4_pVramSpriteSheet, actor->m120_special2dAnimation);
            }
        }
        if (slot == 0 && id == oldPlayer) continue;
        if (slot == 0) {
            /* A promoted follower didn't run OP_INIT_ENTITY_PC again. */
            g_playerControlledActor = id;
            op9DVar1.mE8_playerControlledActor = id;
            op9DVar1.m1BA_actorCameraTracked = id;
            actor->m0_fieldScriptFlags = (actor->m0_fieldScriptFlags | 0x4400) & ~0x1000080;
        } else {
            actor->m0_fieldScriptFlags = (actor->m0_fieldScriptFlags | 0x480) & ~0x4000;
        }

        placePartyActor(&leader, maxY);
    }
    fieldSceneState.m164_cameraRotationBetweenEyeAndAt.vy = yaw;
    opA0_var0 = angle;
    opA0_var1 = angleFP;
    resetPartyFollowStructs();

    pCurrentFieldEntity = savedEntity;
    pCurrentFieldScriptActor = savedActor;
    if (savedActor) savedActor->mCC_scriptPC = savedPC;
    currentFieldActorId = savedId;
    g_breakCurrentScript = savedBreak;
    currentScriptFinished = savedFinished;
    fieldExectuteMaxCycles = savedCycles;
    fieldExecuteVar1 = savedExecute;
    fieldScriptInitVar0 = savedInit;
    OPX_21_Sub0 = savedOffset;
}

int pcFieldPartyChangeSwap(void) {
    PartySwap swap;
    u8* party = gameState.m1D34_currentParty;

    if (isOpeningParty(party)) return 0;
    if (!planMenuPartySwap(&swap, party) || !loadPartySwap()) {
        __builtin_memcpy(party, fieldPartyChange.openingParty, sizeof(fieldPartyChange.openingParty));
        return 0;
    }
    bindPartySwap(&swap);
    return 1;
}

enum { L2 = 1, HALF_SECOND = 30 }; /* play time counts 60 vblanks per second */

int pcFieldPartyChangeHold(PcPartyChangeHold* hold, unsigned int buttons, int otherInput) {
    u32 now = g_playTimeInVsync;

    if (!(buttons & L2)) {
        hold->phase = IDLE;
    } else if (hold->phase != SPENT) {
        /* The field word can still include a button released during the
         * previous draw. Check chords against this frame's samples first,
         * then require L2 alone in both. Triangle has the next menu. */
        if (buttons != L2 || (hold->phase != IDLE && padButtonForScripts != L2) ||
            !(inputAllowedMask & inputAllowedMask2 & L2) || g_updateAllEntitiesSub2Var0 ||
            (g_padButtonForField & 0x10) || otherInput) {
            hold->phase = SPENT;
            return 0;
        }
        /* A hold can't turn into a different action when a lock changes. */
        int phase = partyChangePhase(0xFF);
        if (phase == SPENT || (hold->phase != IDLE && hold->phase != phase)) {
            hold->phase = SPENT;
        } else if (hold->phase == IDLE) {
            hold->since = now;
            hold->phase = phase;
        } else if (now - hold->since >= HALF_SECOND) {
            hold->phase = SPENT;
            if (phase == TIMING) return 1;
            pcGameplayPartyChangeUnavailable();
        }
    }
    return 0;
}

void pcFieldPartyChangeReset(void) {
    fieldPartyChange.hold = (PcPartyChangeHold){0};
    pcPadTakePartyChangeInput(); /* discard the input that brought us here */
}

void pcFieldPartyChangeWait(void) {
    if (pcGameplayPartyChangeAnywhere()) fieldPartyChange.hold.phase = SPENT;
}

/* The pad has applied the player's bindings. Follow fillBuffer and
 * getInputDuringVsync for a digital pad. JP remaps only separate copies. */
static u16 partyButtons(u16 buttons) {
    buttons = pcPadRegionalButtons(buttons);
#if !VERSION_JP
    buttons = remapPadButtons((s16)buttons);
#endif
    return buttons;
}

void pcFieldPartyChangeTick(void) {
    PcPartyChangeInput input = pcPadTakePartyChangeInput();
    PcPartyChangeHold* hold = &fieldPartyChange.hold;
    int starting = hold->phase == IDLE;
    int otherInput;
    u16 buttons;

    /* The field opens menus only on even frames. A script or transition
     * can take over on the intervening update. Withdraw only our request. */
    if (pcFieldPartyChangeIsFreePlay() &&
        (!isOpeningParty(gameState.m1D34_currentParty) || partyChangePhase(1) != TIMING)) {
        fieldPartyChange.requested = 0;
        g_menuIdToOpen = 0xFF;
    }
    if (!pcGameplayPartyChangeAnywhere()) {
        *hold = (PcPartyChangeHold){0};
        return;
    }
    if (!input.sampled) return;
    buttons = partyButtons(input.last);
    if (buttons & L2) {
        /* A leading neutral is fine only for a new hold. A release and
         * re-press within the frame always spends it. */
        if ((input.released & input.last) || (!input.first && !starting)) hold->phase = SPENT;
        if (!starting && input.buttons != input.last) buttons = partyButtons(input.buttons);
    }
    /* Without a release, the raw button mapped to L2 was down from its
     * first press through the last sample. Every partner from that press
     * on therefore overlapped it. A running hold covers the whole frame. */
    otherInput = starting ? (input.chorded & input.last) : input.cameraInUse;
    if (pcFieldPartyChangeHold(hold, buttons, otherInput)) {
        pcFieldPartyChangeRequest();
    } else if (starting && (hold->phase == TIMING || hold->phase == TIMING_NOTICE)) {
        /* Count from the press, even in a four-vblank field frame. */
        hold->since -= input.elapsed;
    }
}
