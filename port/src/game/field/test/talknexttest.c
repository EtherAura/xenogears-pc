/*
 * The reader of the line a person would say next (port/src/extras/talk_next.c)
 * beside the game's own script runner: made-up scripts run through both. What
 * is expected of a followed command comes from its handler in src/field/, the
 * line from the window the game's own code asks for (createDialogWindow, a
 * stand-in here).
 *
 * What the script wrote is seen through tests behind it: one for each of the
 * 0x400 variables, against the value the game's handler left.
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <sys/mman.h>
#endif
#include "common.h"
#include "psyq.h"
#include "field/field.h"
#include "main/filesystem.h"
#include "main/game_state.h"
#include "main/memory.h"
#include "extras/talk_next.h"

static char doing[160]; /* what is compared now, for a failure's line */
#define CHECK_CONTEXT fprintf(stderr, "%s: ", doing)
#include "../../../test/check.h"

static int checks;
static int failures;

int xgFieldOpLength(const uint8_t* code, int size, int pc);

/* ---- the game's side ------------------------------------------------------------------------------ */

s32 executeFieldScript(s32 maxCycles);
void OP_STOP(void);
void OP_JUMP(void);
void OP_JUMP_IF(void);
void OP_03(void);
void OP_4(void);
void OP_CALL(void);
void OP_RETURN(void);
void OP_GET_ACTOR_POSITION(void);
void OP_GET_ACTOR_FACING_ANGLE(void);
void OP_34(void);
void OP_SET_VAR_FROM_S16(void);
void OP_SET_VAR_TRUE(void);
void OP_SET_VAR_FALSE(void);
void OP_SET_VAR_ADD(void);
void OP_SET_VAR_SUBTRACT(void);
void OP_SET_VARBIT_TRUE(void);
void OP_SET_VARBIT_FALSE(void);
void OP_SET_VAR_INC(void);
void OP_SET_VAR_DEC(void);
void OP_SET_VAR_AND(void);
void OP_SET_VAR_OR(void);
void OP_SET_VAR_XOR(void);
void OP_SET_VAR_SHIFTLEFT(void);
void OP_SET_VAR_SHIFTRIGHT(void);
void OP_SET_VAR_RANDOM(void);
void resetFieldScriptActor(void);
void OP_IF_GAMEPROGRESS_LESS(void);
void OP_IF_GAMEPROGRESS_GREATER(void);
void OP_IF_GAMEPROGRESS_EQUAL(void);
void OP_SET_GAMEPROGRESS(void);
void OP_88(void);
void OP_8B(void);
void OP_8C(void);
void pcRumblePickup(void) {}
void OP_8D(void);
void OP_8E(void);
void OP_IF_CHARACTER_IN_PARTY(void);
void OP_A8(void);
void OP_IF_CHARACTER_IN_AVAILABLE_PARTY(void);
void OP_INCREASE_FIELD_EXECUTION_MAX_CYCLES(void);
void OP_SHOW_DIALOG_WINDOW_MODE0(void);
void OP_D3(void);
void OP_SHOW_DIALOG_WINDOW_FOR_OTHER_ACTOR_MODE0(void);
void OP_DE(void);
void OP_SHOW_DIALOG_WINDOW_FOR_CURRENT_ACTOR_MODE3(void);
void OP_FB(void);
void OP_FC(void);
void OP_EXTENDED_OPCODE(void);
void OPX_SET_FLAG_BIT_FIELD(void);
void OPX_0B(void);
void OPX_BB(void);
void OP_GET_CURRENT_DISC_NUMBER(void);

/* 0x0C moves the party's leader by the pad and stays at its place: only the staying matters here. */
static void stayHere(void);

void (*fieldScriptOpcodes[256])(void) = {
    [0x00] = OP_STOP,
    [0x01] = OP_JUMP,
    [0x02] = OP_JUMP_IF,
    [0x03] = OP_03,
    [0x04] = OP_4,
    [0x05] = OP_CALL,
    [0x0C] = stayHere,
    [0x0D] = OP_RETURN,
    [0x2D] = OP_GET_ACTOR_POSITION,
    [0x2E] = OP_GET_ACTOR_FACING_ANGLE,
    [0x34] = OP_34,
    [0x35] = OP_SET_VAR_FROM_S16,
    [0x36] = OP_SET_VAR_TRUE,
    [0x37] = OP_SET_VAR_FALSE,
    [0x38] = OP_SET_VAR_ADD,
    [0x39] = OP_SET_VAR_SUBTRACT,
    [0x3A] = OP_SET_VARBIT_TRUE,
    [0x3B] = OP_SET_VARBIT_FALSE,
    [0x3C] = OP_SET_VAR_INC,
    [0x3D] = OP_SET_VAR_DEC,
    [0x3E] = OP_SET_VAR_AND,
    [0x3F] = OP_SET_VAR_OR,
    [0x40] = OP_SET_VAR_XOR,
    [0x41] = OP_SET_VAR_SHIFTLEFT,
    [0x42] = OP_SET_VAR_SHIFTRIGHT,
    [0x43] = OP_SET_VAR_RANDOM,
    [0x5B] = resetFieldScriptActor,
    [0x84] = OP_IF_GAMEPROGRESS_LESS,
    [0x85] = OP_IF_GAMEPROGRESS_GREATER,
    [0x86] = OP_IF_GAMEPROGRESS_EQUAL,
    [0x87] = OP_SET_GAMEPROGRESS,
    [0x88] = OP_88,
    [0x8B] = OP_8B,
    [0x8C] = OP_8C,
    [0x8D] = OP_8D,
    [0x8E] = OP_8E,
    [0x91] = OP_IF_CHARACTER_IN_PARTY,
    [0xA8] = OP_A8,
    [0xB9] = OP_IF_CHARACTER_IN_AVAILABLE_PARTY,
    [0xC6] = OP_INCREASE_FIELD_EXECUTION_MAX_CYCLES, /* one that is stepped over, to fill up with */
    [0xD2] = OP_SHOW_DIALOG_WINDOW_MODE0,
    [0xD3] = OP_D3,
    [0xD4] = OP_SHOW_DIALOG_WINDOW_FOR_OTHER_ACTOR_MODE0,
    [0xDE] = OP_DE,
    [0xF5] = OP_SHOW_DIALOG_WINDOW_FOR_CURRENT_ACTOR_MODE3,
    [0xFB] = OP_FB,
    [0xFC] = OP_FC,
    [0xFE] = OP_EXTENDED_OPCODE,
};
void (*fieldScriptOpcodes_EX[256])(void) = {
    [0x0A] = OPX_SET_FLAG_BIT_FIELD,
    [0x0B] = OPX_0B,
    [0xBB] = OPX_BB,
    [0xCD] = OP_GET_CURRENT_DISC_NUMBER,
};

enum {
    ACTORS = 4,
    SELF = 1, /* the person talked to */
    TALK = 2,
    HEAD = 0x84 + ACTORS * 64,
    ELSE = 4,  /* the place in every script where a test that does not hold goes: line 2 */
    START = 8, /* where its talk routine starts */
    MOST_CODE = 0x10000,
    NOT_THERE = 0xFFF0,
};

s16 fieldVars[XG_TALK_VARIABLES];
sFieldScriptEntity* pCurrentFieldScriptActor;
u8* pCurrentFieldScriptFile;
FieldScriptData* rawFieldScriptData;
FieldBss_800AF880 fieldSceneState;
sFieldEntity* pCurrentFieldEntity;
s32 fieldExecuteVar1;
s32 fieldExecuteVar2;
s32 fieldExecuteVar3;
s32 fieldChangePrevented;
s32 currentFieldActorId;
s32 partyFieldActorIds[3];
s32 currentScriptFinished;
s32 g_breakCurrentScript;
s32 fieldExectuteMaxCycles;
s32 fieldDebugDisable = 1;
s32 fieldMapNumber;
s32 currentParty[3];
GameState gameState;
GameState* pKernelGameState = &gameState;

/* the window opener's */
DialogWindow gDialogWindows[4];
u16 windowOpenBF[2];
u8* rawFieldDialogBundle;
s32 loadCompleted;
s32 fieldTransitionInProgress;
s32 numDialogWindowsCreatedThisFrame;
s32 g_menuIdToOpen = 0xFF;
s32 iRam800adb70 = 1;
int pcGameTextOn;
int pcGameTextWrapOn;

static sFieldEntity entities[ACTORS];
static sFieldScriptEntity people[ACTORS];
static SpriteActorCore sprite;
static int lineShown;

static void stayHere(void) { g_breakCurrentScript = 1; }

static void notHere(void) {
    EXPECTF(0, "the game came to a command without a handler here, %02X at %04X",
            pCurrentFieldScriptFile[pCurrentFieldScriptActor->mCC_scriptPC], pCurrentFieldScriptActor->mCC_scriptPC);
    exit(1);
}

s32 createDialogWindow(s16 x, s16 y, s32 dialogIndex, s32 windowIndex, s32 width, s32 height, s32 fieldActorId,
                       s32 actorId, s32 mode, u32 flags, u32 flags2) {
    lineShown = dialogIndex;
    g_breakCurrentScript = 1; /* the first line is enough */
    return 0;
}
s32 findFreeDialogWindow(void) { return 0; }
s32 allocateDialogWindow(void) { return 0; }
u8 getDialogParam0(u16* p, s32 i) { return 10; }
u8 getDialogParam1(u8* p, s32 i) { return 2; }
void projectActorToScreen(s32 actor, s32* outX, s32* outY, s32 offsetY) { *outX = *outY = 100; }
int pcFieldIsChestMessage(void) { return 0; }
int pcGameplayChestMessages(void) { return 1; }
s32 pcGameTextTallWindows(s32 supplied) { return 0; }
void pcFieldDialogWide(s32 window, s32 ps1X, s32 wantX, s32 width) {}

static int randomNumber;
int rand(void) { return randomNumber; }
s32 getCurrentDiscNumber(void) { return 1; }

/* What the window opener and the runner name but never come to here: nobody has a portrait, a window is free, the
 * text is the disc's. */
s16 portraitLoadingStatus[3][3];
s32 currentPortraitLoadingSlot;
u32 *D_800ADB10, *D_800ADB14;
RECT partyPortraitsRects[3][2];
u8 portraitMapping[2];
LoadingBatchCommand portraitsLoadingCommands[3];
#define NEVER(type, name, ...) \
    type name(__VA_ARGS__) { notHere(); abort(); }
NEVER(s32, getWindowWithLowestPriority, void)
NEVER(void, sprintf_screen, const char* fmt, ...)
NEVER(s32, isCDBusy, void)
NEVER(s32, waitReadCompletion, s32 mode)
NEVER(s32, setCurrentDirectory, s32 directory, s32 offset)
NEVER(s32, getFileSizeAligned, s32 fileIndex)
NEVER(s32, batchStartLoadingFiles, LoadingBatchCommand* commands, s32 a, s32 b)
NEVER(void*, allocateHeap, s32 size, s32 flags)
NEVER(s32, freeHeap, void* ptr)
NEVER(s32, pcHeapRequestBytes, s32 size)
NEVER(void, loadTimToVram, u32* tim, s16 px, s16 py, s16 cx, s16 cy, s16 cw, s16 ch)
NEVER(void, pcGameplayPortraitTim, void* tim, unsigned int bytes, unsigned int number)
NEVER(s32, pcGameTextWindowOverridesScript, u8* table, s32 index)
NEVER(s32, pcGameTextFitWidth, u8* table, s32 index, s32 width, s32 most)
NEVER(void, pcGameTextFieldWindow, const void* window, s32 width)

/* ---- a script ---------------------------------------------------------------------------------------- */

static u8 script[MOST_CODE];
static int length, start;
static s16 variables[XG_TALK_VARIABLES]; /* before the talk, as below */
static GameState state;
static u8 unsignedBits[0x80];
static s32 party[3], partyActors[3];

static void append(const u8* bytes, int count) {
    if (length + count > MOST_CODE) abort();
    memcpy(script + length, bytes, (size_t)count);
    length += count;
}
#define CODE(...) append((const u8[]){ __VA_ARGS__ }, (int)sizeof((const u8[]){ __VA_ARGS__ }))
#define W(v) (u8)((v) & 0xFF), (u8)((v) >> 8 & 0xFF)
#define NUMBER(v) W(0x8000 | (v))

static void begin(void) {
    length = 0;
    start = START;
    CODE(0, 0, 0, 0);
    CODE(0xD2, W(2), 0);
}

static void setUnsigned(int number, int on) {
    u8* byte = &unsignedBits[number >> 4];
    *byte = (u8)(on ? *byte | 1 << (number >> 1 & 7) : *byte & ~(1 << (number >> 1 & 7)));
}

/* The script's file as the game has it: the kinds of the variables, the routines' starts, the code. */
static union {
    FieldScriptData head;
    u8 bytes[HEAD + MOST_CODE];
} file;
static int fileCode; /* bytes of code in it now */

static void makeFile(void) {
    u16* starts = (u16*)(file.bytes + 0x84);
    memcpy(file.bytes, unsignedBits, sizeof(unsignedBits));
    file.head.m80_numActors = ACTORS;
    for (int i = 0; i < ACTORS * 32; i++) starts[i] = 0;
    starts[SELF * 32 + TALK] = (u16)start;
    if (fileCode > length) memset(file.bytes + HEAD + length, 0, (size_t)(fileCode - length));
    memcpy(file.bytes + HEAD, script, (size_t)length);
    fileCode = length;
}

enum { STANDS = -1 }; /* the game's script stays at one place */

static int gameAnswer(int* line) {
    sFieldScriptEntity* self = &people[SELF];

    makeFile();
    memcpy(fieldVars, variables, sizeof(fieldVars));
    gameState = state;
    memcpy(currentParty, party, sizeof(party));
    memcpy(partyFieldActorIds, partyActors, sizeof(partyActors));
    memset(people, 0, sizeof(people));
    for (int i = 0; i < ACTORS; i++) {
        entities[i].m4C_scriptEntity = &people[i];
        entities[i].m4_pVramSpriteSheet = &sprite;
        entities[i].m2C_matrixBackup.t[0] = 101 + i;
        entities[i].m2C_matrixBackup.t[1] = 202 + i;
        entities[i].m2C_matrixBackup.t[2] = 303 + i;
        people[i].m80_dialogPortrait = 0xFF;
        for (int k = 0; k < 8; k++) people[i].m8C_scriptSlots[k].m4_x12_priority = 15;
    }
    for (int i = 0; i < 4; i++) gDialogWindows[i].m40E_state = 1; /* free */
    fieldSceneState.m290_actorArray = entities;
    rawFieldScriptData = &file.head;
    pCurrentFieldScriptFile = file.bytes + HEAD;
    pCurrentFieldEntity = &entities[SELF];
    pCurrentFieldScriptActor = self;
    currentFieldActorId = SELF;
    self->mCE_currentScriptSlot = 3;
    self->m8C_scriptSlots[3].m4_x12_priority = 3;
    self->m8C_scriptSlots[3].m3_scriptIndex = TALK;
    self->mCC_scriptPC = (u16)start;
    lineShown = *line = -1;

    for (;;) {
        u16 before = self->mCC_scriptPC;
        currentScriptFinished = 1;
        numDialogWindowsCreatedThisFrame = 0;
        executeFieldScript(1);
        if (lineShown >= 0) {
            *line = lineShown;
            return XG_TALK_LINE;
        }
        if (self->m8C_scriptSlots[3].m4_x12_priority == 15) return XG_TALK_NONE;
        if (self->mCC_scriptPC == before) return STANDS;
    }
}

/* ---- the reader's side ------------------------------------------------------------------------------- */

/* The code for the reader, its last byte the last of a page before one that cannot be read; without mmap in an
 * allocation of its own size. */
static u8* codeAtTheEnd(void) {
#ifndef _WIN32
    static u8* pages;
    if (pages == NULL) {
        void* m = mmap(NULL, MOST_CODE * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (m == MAP_FAILED || mprotect((u8*)m + MOST_CODE, MOST_CODE, PROT_NONE) != 0) {
            perror("talknexttest: the page after the code");
            exit(1);
        }
        pages = m;
    }
    u8* code = pages + MOST_CODE - length;
#else
    static u8* pages;
    free(pages);
    u8* code = pages = malloc((size_t)length + (length == 0));
    if (code == NULL) exit(1);
#endif
    memcpy(code, script, (size_t)length);
    return code;
}

static XgTalkWorld makeWorld(void) {
    makeFile();
    return (XgTalkWorld){
        .code = codeAtTheEnd(),
        .size = length,
        .actors = ACTORS,
        .routines = (const u16*)(file.bytes + 0x84),
        .unsignedBits = file.bytes,
        .variables = variables,
        .partyCharacter = { party[0], party[1], party[2] },
        .partyActor = { partyActors[0], partyActors[1], partyActors[2] },
        .available = state.m1D30_partyMemberBitField,
        .gold = state.m1924_gold,
        .itemIds = { state.m2026_inventory0Ids, state.m1D9C_inventory1Ids, state.m1EC8_inventory2Ids,
                     state.m2120_inventory3Ids, state.m221A_inventory4Ids },
        .itemCounts = { state.m1F90_inventory0Counts, state.m1D38_inventory1Counts, state.m1E00_inventory2Counts,
                        state.m20BC_inventory3Counts, state.m2184_inventory4Counts },
    };
}

/* The reader's answer; the world it is given stays byte for byte the same. */
static int readerAnswer(int* line) {
    static GameState stateBefore;
    static s16 variablesBefore[XG_TALK_VARIABLES];
    XgTalkWorld world = makeWorld(), worldBefore = world;

    stateBefore = state;
    memcpy(variablesBefore, variables, sizeof(variables));
    int answer = xgTalkNext(&world, SELF, TALK, line);
    EXPECT(memcmp(&world, &worldBefore, sizeof(world)) == 0);
    EXPECT(memcmp(&stateBefore, &state, sizeof(state)) == 0);
    EXPECT(memcmp(variablesBefore, variables, sizeof(variables)) == 0);
    EXPECT(memcmp(world.code, script, (size_t)length) == 0 && memcmp(file.bytes + HEAD, script, (size_t)length) == 0);
    EXPECT(memcmp(file.bytes, unsignedBits, sizeof(unsignedBits)) == 0);
    EXPECT(answer == XG_TALK_LINE || *line == -1);
    if (failures > 20) exit(1);
    return answer;
}

/* The reader is unsure, and because of this command at this place. */
static void unsure(int command, int place) {
    int line, at, answer = readerAnswer(&line);
    XgTalkWorld world = makeWorld();
    int named = xgTalkUnsureCommand(&world, SELF, TALK, &at);
    EXPECTF(answer == XG_TALK_UNSURE && named == command && at == place,
            "expected unsure for %04X at %04X, got answer %d, line %d, %04X at %04X", (unsigned)command,
            (unsigned)place, answer, line, (unsigned)named, (unsigned)at);
}

static void readerSays(int line) {
    int got, answer = readerAnswer(&got);
    EXPECTF(answer == XG_TALK_LINE && got == line, "expected line %d, got answer %d, line %d", line, answer, got);
}

/* Both come to the same; the line, -1 for none. */
static int same(void) {
    int gameLine, readerLine, game = gameAnswer(&gameLine), reader = readerAnswer(&readerLine);
    if (game == STANDS) game = XG_TALK_NONE;
    EXPECTF(game == reader && gameLine == readerLine, "the game answers %d, line %d; the reader %d, line %d", game,
            gameLine, reader, readerLine);
    return gameLine;
}

/* A test at the start: line 1 when it holds, line 2 at ELSE when not. */
static int held[2];
static void sameTest(const u8* command, int count) {
    begin();
    append(command, count);
    CODE(0xD2, W(1), 0);
    int line = same();
    EXPECT(line == 1 || line == 2);
    held[line == 1]++;
}
#define SAME_TEST(...) sameTest((const u8[]){ __VA_ARGS__ }, (int)sizeof((const u8[]){ __VA_ARGS__ }))
static void bothWays(void) {
    EXPECTF(held[0] > 0 && held[1] > 0, "held %d times, did not %d times", held[1], held[0]);
    held[0] = held[1] = 0;
}

/* Commands that write: every variable afterwards as the game's handlers left it. */
static void sameWrites(const u8* commands, int count) {
    static s16 after[XG_TALK_VARIABLES];
    int line;
    begin();
    append(commands, count);
    CODE(0x00);
    EXPECT(gameAnswer(&line) == XG_TALK_NONE);
    memcpy(after, fieldVars, sizeof(after));
    begin();
    append(commands, count);
    for (int i = 0; i < XG_TALK_VARIABLES; i++) CODE(0x02, W(i * 2), W(after[i]), 0x40, W(ELSE));
    CODE(0xD2, W(1), 0);
    EXPECT(same() == 1);
}
#define SAME_WRITES(...) sameWrites((const u8[]){ __VA_ARGS__ }, (int)sizeof((const u8[]){ __VA_ARGS__ }))

static void reset(void) {
    memset(variables, 0, sizeof(variables));
    memset(&state, 0, sizeof(state));
    memset(state.m2026_inventory0Ids, 0xFF, sizeof(state.m2026_inventory0Ids));
    memset(state.m1D9C_inventory1Ids, 0xFF, sizeof(state.m1D9C_inventory1Ids));
    memset(state.m1EC8_inventory2Ids, 0xFF, sizeof(state.m1EC8_inventory2Ids));
    memset(state.m2120_inventory3Ids, 0xFF, sizeof(state.m2120_inventory3Ids));
    memset(state.m221A_inventory4Ids, 0xFF, sizeof(state.m221A_inventory4Ids));
    memset(unsignedBits, 0, sizeof(unsignedBits));
    party[0] = partyActors[0] = 0;
    party[1] = party[2] = partyActors[1] = partyActors[2] = 0xFF;
}

/* ---- what is compared -------------------------------------------------------------------------------- */

enum { A = 6, B = 0x7FE }; /* two variables' numbers, the second the last there is */
static const int borders[] = { -0x8000, -0x7FFF, -2, -1, 0, 1, 2, 15, 16, 31, 33, 0x4000, 0x7FFF };
enum { BORDERS = sizeof(borders) / sizeof(borders[0]) };

static void testWays(void) {
    static const u8 ends[] = { 0x00, 0x04, 0x0C, 0x5B, 0x0D };
    reset();
    for (size_t i = 0; i < sizeof(ends); i++) {
        sprintf(doing, "end %02X", (unsigned)ends[i]);
        begin();
        CODE(ends[i], 0xD2, W(1), 0);
        EXPECT(same() == -1);
        CODE(0x05, W(START), 0xD2, W(5), 0); /* the same end, called: only 0x0D comes back */
        start = START + 5;
        EXPECT(same() == (ends[i] == 0x0D ? 5 : -1));
    }
    sprintf(doing, "jump");
    begin();
    CODE(0x01, W(START + 7), 0xD2, W(1), 0, 0xD2, W(9), 0);
    EXPECT(same() == 9);
    begin();
    CODE(0x01, W(ELSE)); /* back */
    EXPECT(same() == 2);

    for (int deep = 1; deep <= 5; deep++) {
        sprintf(doing, "%d calls inside each other", deep);
        begin();
        for (int i = 0; i < deep; i++) {
            /* call i goes to call i + 1; behind it one is added to a variable and the way back taken */
            CODE(0x05, W(START + 7 * (i + 1)), 0x3C, W(A), 0x0D);
        }
        CODE(0x0D);
        if (deep == 5) {
            int line;
            EXPECT(gameAnswer(&line) == STANDS && people[SELF].mCC_scriptPC == START + 7 * 4);
            unsure(0x05, START + 7 * 4);
            continue;
        }
        EXPECT(same() == -1);
        /* and with a line behind the first call: after as many additions as there were calls */
        begin();
        CODE(0x05, W(START + 7), 0x01, W(START + 7 * (deep + 1)), 0x00);
        for (int i = 1; i <= deep; i++) {
            if (i < deep) CODE(0x05, W(START + 7 * (i + 1)), 0x3C, W(A), 0x0D);
            else CODE(0x3C, W(A), 0x0D, 0, 0, 0);
        }
        CODE(0x02, W(A), W(deep), 0x40, W(ELSE), 0xD2, W(1), 0);
        EXPECT(same() == 1);
    }
}

static void testLines(void) {
    static const u8 own[] = { 0xD2, 0xD3, 0x03, 0xF5 }, others[] = { 0xD4, 0xFC };
    static const u8 named[] = { 0, SELF, ACTORS - 1, 0xFB, 0xFD, 0xFE, 0xFF };
    static const int lines[] = { 0, 1, 0x1234, 0x8001, 0xFFFF };
    reset();
    for (size_t i = 0; i < sizeof(lines) / sizeof(lines[0]); i++) {
        for (size_t k = 0; k < sizeof(own); k++) {
            sprintf(doing, "line command %02X, line %d", (unsigned)own[k], lines[i]);
            begin();
            CODE(own[k], W(lines[i]), 0x11);
            EXPECT(same() == lines[i]);
        }
        for (int nobody = 0; nobody < 8; nobody++) {
            for (int p = 0; p < 3; p++) partyActors[p] = nobody >> p & 1 ? 0xFF : p;
            for (size_t k = 0; k < sizeof(others) * sizeof(named); k++) {
                u8 op = others[k % 2], who = named[k / 2];
                sprintf(doing, "line command %02X for %02X, places empty %d", (unsigned)op, (unsigned)who, nobody);
                begin();
                CODE(op, who, W(lines[i]), 0x11, 0x9C, 0xD2, W(3), 0);
                int gone = who >= 0xFD && (nobody >> (0xFF - who) & 1);
                EXPECT(same() == (gone ? 3 : lines[i]));
            }
        }
    }
    sprintf(doing, "a line for an actor the room does not have");
    for (size_t k = 0; k < sizeof(others); k++) {
        begin();
        CODE(others[k], ACTORS, W(1), 0);
        unsure(others[k], START);
    }
}

static void testComparisons(void) {
    static const u8 modes[] = { 0x00, 0x40, 0x80, 0xC0, 0x10, 0xF0 };
    for (int comparison = 0; comparison < 16; comparison++) {
        for (size_t m = 0; m < sizeof(modes); m++) {
            for (int kinds = 0; kinds < 4; kinds++) {
                reset();
                setUnsigned(A, kinds & 1);
                setUnsigned(B, kinds >> 1);
                for (int i = 0; i < BORDERS * BORDERS; i++) {
                    int a = borders[i / BORDERS], b = borders[i % BORDERS];
                    int first = modes[m] & 0x80 ? a : A, second = modes[m] & 0x40 ? b : B;
                    sprintf(doing, "02 mode %02X comparison %d, kinds %d, %d and %d", (unsigned)modes[m], comparison,
                            kinds, a, b);
                    variables[A / 2] = (s16)a;
                    variables[B / 2] = (s16)b;
                    SAME_TEST(0x02, W(first), W(second), (u8)(modes[m] | comparison), W(ELSE));
                }
            }
        }
        if (comparison <= 10) bothWays();
        else EXPECT(held[1] == 0);
        held[0] = held[1] = 0;
    }
}

/* Variables past the 0x400 read 0 and drop what is written, but the game still looks up of which kind they are:
 * behind the 128 bytes come the number of actors (0x800 on), the routines' starts (0x840) and the code. */
static void testVariablesPastTheEnd(void) {
    enum { STARTS = 0x840, SELF_TALK = STARTS + (SELF * 32 + TALK) * 32, IN_CODE = STARTS + ACTORS * 64 * 16 };
    static const int numbers[] = { 0x800, 0x802, 0x804, 0x806, STARTS, SELF_TALK, SELF_TALK + 6, SELF_TALK + 8,
                                   IN_CODE, IN_CODE + 4 * 16, IN_CODE + 4 * 16 + 2, IN_CODE + 4 * 16 + 4 };
    reset();
    variables[A / 2] = -1;
    for (size_t i = 0; i < sizeof(numbers) / sizeof(numbers[0]); i++) {
        for (int comparison = 0; comparison <= 10; comparison++) {
            sprintf(doing, "variable %04X, comparison %d", (unsigned)numbers[i], comparison);
            SAME_TEST(0x02, W(numbers[i]), W(-1), (u8)(0x40 | comparison), W(ELSE));
            SAME_TEST(0x02, W(numbers[i]), W(1), (u8)(0x40 | comparison), W(ELSE));
            SAME_TEST(0x02, W(-1), W(numbers[i]), (u8)(0x80 | comparison), W(ELSE));
            SAME_TEST(0x02, W(numbers[i]), W(A), (u8)comparison, W(ELSE));
            SAME_TEST(0x02, W(A), W(numbers[i]), (u8)comparison, W(ELSE));
        }
        sprintf(doing, "writes of variable %04X", (unsigned)numbers[i]);
        SAME_WRITES(0x36, W(numbers[i]));
        SAME_WRITES(0x35, W(A), W(numbers[i]), 0);
    }
    sprintf(doing, "a variable of a kind behind the code's end");
    begin();
    CODE(0x02, W(0x7F00), W(1), 0x43, W(ELSE), 0xD2, W(1), 0);
    EXPECT(same() == 1);
    begin();
    CODE(0x02, W(0x7F00), W(-1), 0x43, W(ELSE), 0xD2, W(1), 0);
    unsure(0x02, START);
}

static void testProgressAndGold(void) {
    static const int operands[] = { 0, 1, 2, 0x7FFE, 0x7FFF };
    static const u32 prices[] = { 0, 1, 0x01020304, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFF };
    for (int op = 0x84; op <= 0x86; op++) {
        for (int kinds = 0; kinds < 4; kinds++) {
            reset();
            setUnsigned(0, kinds & 1);
            setUnsigned(A, kinds >> 1);
            for (int i = 0; i < BORDERS; i++) {
                variables[0] = (s16)borders[i];
                sprintf(doing, "%02X kinds %d, progress %d", (unsigned)op, kinds, borders[i]);
                for (int k = 0; k < 5; k++) SAME_TEST((u8)op, NUMBER(operands[k]), W(ELSE));
                for (int k = 0; k < BORDERS; k++) {
                    variables[A / 2] = (s16)borders[k];
                    SAME_TEST((u8)op, W(A), W(ELSE));
                }
            }
        }
        bothWays();
    }
    reset();
    for (int i = 0; i < 6; i++) {
        for (int less = -1; less <= 1; less++) {
            state.m1924_gold = (s32)(prices[i] + (u32)less);
            sprintf(doing, "8E price %u, gold %d", prices[i], state.m1924_gold);
            SAME_TEST(0x8E, W(prices[i]), W(prices[i] >> 16), W(ELSE));
        }
    }
    bothWays();
}

static void testParty(void) {
    static const int available[] = { 0, 1, 0x4010, 0x8000, 0xFFFF };
    reset();
    for (int places = 0; places < 8; places++) {
        for (int p = 0; p < 3; p++) party[p] = places >> p & 1 ? 0xFF : 4 + p;
        for (int who = 0; who < 256; who++) {
            sprintf(doing, "91 for %d, places empty %d", who, places);
            SAME_TEST(0x91, (u8)who, W(ELSE));
        }
    }
    bothWays();
    for (int i = 0; i < 5; i++) {
        state.m1D30_partyMemberBitField = (u16)available[i];
        for (int who = 0; who < 32; who++) {
            sprintf(doing, "B9 for %d of %04X", who, (unsigned)available[i]);
            SAME_TEST(0xB9, (u8)who, W(ELSE));
        }
    }
    bothWays();
}

static void testFlags(void) {
    static const int flagged[] = { 0, 1, 15, 16, 17, 31, 32, A * 16 + 7, A * 16 + 15, A * 16 + 16, 0x7FFF, 0x8000, 0xFFFF };
    static const int patterns[] = { 0, -1, 0x5555, -0x5556, -0x8000 };
    for (size_t i = 0; i < sizeof(flagged) / sizeof(flagged[0]); i++) {
        for (int p = 0; p < 5; p++) {
            for (int kind = 0; kind < 2; kind++) {
                reset();
                for (int k = 0; k < XG_TALK_VARIABLES; k++) variables[k] = (s16)patterns[p];
                memset(unsignedBits, kind ? 0xFF : 0, sizeof(unsignedBits));
                sprintf(doing, "flag %04X of %04X, kind %d", (unsigned)flagged[i], (unsigned)(u16)patterns[p], kind);
                SAME_TEST(0xFB, W(flagged[i]), W(ELSE));
                SAME_WRITES(0xFE, 0x0A, W(flagged[i]));
                SAME_WRITES(0xFE, 0x0B, W(flagged[i]));
            }
        }
    }
    bothWays();
}

static void testVariableWrites(void) {
    static const u8 six[] = { 0x35, 0x38, 0x39, 0x3A, 0x3B, 0x3E, 0x3F, 0x40, 0xDE };
    static const u8 three[] = { 0x36, 0x37, 0x3C, 0x3D, 0x88 };
    for (int kinds = 0; kinds < 4; kinds++) {
        reset();
        setUnsigned(0, kinds & 1);
        setUnsigned(A, kinds & 1);
        setUnsigned(B, kinds >> 1);
        for (int k = 8; k < 40; k++) variables[k] = (s16)(k * 1021);
        for (int i = 0; i < BORDERS; i++) {
            variables[0] = variables[A / 2] = (s16)borders[i];
            for (size_t k = 0; k < sizeof(three); k++) {
                sprintf(doing, "%02X kinds %d, from %d", (unsigned)three[k], kinds, borders[i]);
                SAME_WRITES(three[k], W(A));
                SAME_WRITES(three[k], W(B));
            }
            for (int j = 0; j < BORDERS; j++) {
                variables[B / 2] = (s16)borders[j];
                for (size_t k = 0; k < sizeof(six); k++) {
                    sprintf(doing, "%02X kinds %d, from %d by %d", (unsigned)six[k], kinds, borders[i], borders[j]);
                    SAME_WRITES(six[k], W(A), W(B), 0x00);
                    SAME_WRITES(six[k], W(A), W(borders[j]), 0x40);
                    SAME_WRITES(six[k], W(A), W(borders[j]), 0xFF);
                }
                sprintf(doing, "41, 42, 87 kinds %d, from %d by %d", kinds, borders[i], borders[j]);
                SAME_WRITES(0x41, W(A), W(B));
                SAME_WRITES(0x41, W(A), NUMBER(borders[j]));
                SAME_WRITES(0x42, W(A), W(B));
                SAME_WRITES(0x42, W(A), NUMBER(borders[j]));
                SAME_WRITES(0x87, W(B));
                SAME_WRITES(0x87, NUMBER(borders[j]));
            }
        }
    }
    /* These checks do see a difference: a value beside the one the game left, and the reader takes the other way. */
    sprintf(doing, "a wrong value");
    begin();
    CODE(0x36, W(A), 0x02, W(A), W(2), 0x40, W(ELSE), 0xD2, W(1), 0);
    EXPECT(same() == 2);
}

static const struct {
    int places;
    size_t ids, counts;
} bags[XG_TALK_BAGS] = {
#define BAG(idsField, countsField) \
    { sizeof(((GameState*)0)->idsField), offsetof(GameState, idsField), offsetof(GameState, countsField) }
    BAG(m2026_inventory0Ids, m1F90_inventory0Counts), BAG(m1D9C_inventory1Ids, m1D38_inventory1Counts),
    BAG(m1EC8_inventory2Ids, m1E00_inventory2Counts), BAG(m2120_inventory3Ids, m20BC_inventory3Counts),
    BAG(m221A_inventory4Ids, m2184_inventory4Counts),
};
static u8* idsOf(GameState* s, int bag) { return (u8*)s + bags[bag].ids; }
static u8* countsOf(GameState* s, int bag) { return (u8*)s + bags[bag].counts; }

/* Commands that change the items: afterwards 0x34 gives, for each of the five kinds' 256, what the game has. */
static void sameItems(const u8* commands, int count) {
    int line;
    begin();
    append(commands, count);
    CODE(0x00);
    EXPECT(gameAnswer(&line) == XG_TALK_NONE);
    begin();
    append(commands, count);
    for (int bag = 0; bag < XG_TALK_BAGS; bag++) {
        const u8 *ids = idsOf(&gameState, bag), *counts = countsOf(&gameState, bag);
        for (int item = 0; item < 256; item++) {
            int has = 0;
            for (int i = 0; i < bags[bag].places && has == 0; i++) has = ids[i] == item ? counts[i] : 0;
            CODE(0x34, NUMBER(bag << 8 | item), W(B), 0x02, W(B), W(has), 0x40, W(ELSE));
        }
    }
    CODE(0xD2, W(1), 0);
    EXPECT(same() == 1);
}
#define SAME_ITEMS(...) sameItems((const u8[]){ __VA_ARGS__ }, (int)sizeof((const u8[]){ __VA_ARGS__ }))

static void testItems(void) {
    static const int items[] = { 0, 5, 6, 7, 0xFF, 0x100, 0x101, 0x102, 0x202, 0x2FF, 0x303, 0x404, 0x4FF };
    static const int none[] = { 0x500, 0x7FFF, -1, -0x8000 }; /* items of no kind */
    reset();
    for (int bag = 0; bag < XG_TALK_BAGS; bag++) {
        idsOf(&state, bag)[0] = (u8)bag;
        countsOf(&state, bag)[0] = 2;
    }
    idsOf(&state, 0)[1] = 5;
    countsOf(&state, 0)[1] = 98;
    idsOf(&state, 0)[2] = 6;
    countsOf(&state, 0)[2] = 1;
    idsOf(&state, 0)[4] = 7; /* none of it left, but its number still there */
    for (size_t i = 0; i < sizeof(items) / sizeof(items[0]); i++) {
        int item = items[i];
        sprintf(doing, "item %03X", (unsigned)item);
        variables[A / 2] = (s16)item;
        SAME_TEST(0x8B, NUMBER(item), W(ELSE));
        SAME_TEST(0x8B, W(A), W(ELSE));
        SAME_WRITES(0x34, NUMBER(item), W(B));
        SAME_WRITES(0x34, W(A), W(0x40));
        SAME_ITEMS(0x8C, NUMBER(item));
        SAME_ITEMS(0x8C, W(A), 0x8C, W(A));
        SAME_ITEMS(0x8D, NUMBER(item));
        SAME_ITEMS(0x8D, W(A), 0x8D, W(A), 0x8D, W(A));
        SAME_ITEMS(0x8D, NUMBER(item), 0x8C, NUMBER(9), 0x8C, NUMBER(0x109), 0x8C, NUMBER(item));
    }
    bothWays();
    for (int i = 0; i < 4; i++) {
        sprintf(doing, "item %d, of no kind", none[i]);
        variables[A / 2] = (s16)none[i];
        SAME_TEST(0x8B, W(A), W(ELSE)); /* the handlers of the others leave the memory of the items */
        begin();
        CODE(0x8C, W(A), 0xD2, W(1), 0);
        unsure(0x8C, START);
        begin();
        CODE(0x8D, W(A), 0xD2, W(1), 0);
        unsure(0x8D, START);
        begin();
        CODE(0x34, W(A), W(B), 0x02, W(B), W(0), 0x40, W(ELSE), 0xD2, W(1), 0);
        unsure(0x02, START + 5);
    }
    EXPECT(held[0] == 0 && held[1] == 4);
    held[0] = held[1] = 0;

    for (int bag = 0; bag < XG_TALK_BAGS; bag++) {
        int kind = bag << 8, last = bags[bag].places;
        sprintf(doing, "kind %d with no free place", bag);
        reset();
        for (int i = 0; i < last; i++) {
            idsOf(&state, bag)[i] = (u8)(i + 1);
            countsOf(&state, bag)[i] = 1;
        }
        SAME_ITEMS(0x8C, NUMBER(kind | (last + 1)));
        SAME_ITEMS(0x8C, NUMBER(kind | last));
        SAME_ITEMS(0x8D, NUMBER(kind | last), 0x8C, NUMBER(kind | (last + 1)), 0x8C, NUMBER(kind | (last + 2)));
    }
}

/* Many commands in a row, picked and filled in by chance: the game and the reader agree on the whole way. */
static u32 seed = 0x2545F491;
static int pick(int below) {
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return (int)(seed % (u32)below);
}
static void testLongerScripts(void) {
    static const u8 six[] = { 0x35, 0x38, 0x39, 0x3A, 0x3B, 0x3E, 0x3F, 0x40, 0xDE };
    enum { COMMANDS = 40, WIDEST = 8 };
    int seen[COMMANDS + 1] = { 0 }, different = 0;
    for (int run = 0; run < 20000; run++) {
        reset();
        for (int i = 0; i < 8; i++) variables[i] = (s16)(pick(2) ? pick(6) - 2 : borders[pick(BORDERS)]);
        unsignedBits[0] = (u8)pick(256);
        state.m1924_gold = pick(4);
        state.m1D30_partyMemberBitField = (u16)pick(16);
        party[1] = pick(4);
        partyActors[1] = pick(2) ? 0xFF : 2;
        for (int i = 0; i < 4; i++) {
            state.m2026_inventory0Ids[i] = (u8)(i + 1);
            state.m1F90_inventory0Counts[i] = (u8)pick(3);
        }
        begin();
        /* each command has WIDEST bytes, filled up with ones that do nothing; its other way leads up to nine further */
        for (int i = 0; i < COMMANDS; i++) {
            int from = length, v = pick(8) * 2, u = pick(8) * 2, n = pick(5) - 1, item = pick(6);
            int on = i + 1 + pick(9), away = START + WIDEST * (on < COMMANDS ? on : COMMANDS);
            switch (pick(18)) {
            case 0: case 1: case 2: {
                u8 mode = (u8)(pick(4) << 6 | pick(11));
                CODE(0x02, W(mode & 0x80 ? n : v), W(mode & 0x40 ? pick(4) - 1 : u), mode, W(away));
                break;
            }
            case 3: CODE((u8)(0x84 + pick(3)), NUMBER(pick(5)), W(away)); break;
            case 4: CODE((u8)(0x84 + pick(3)), W(v), W(away)); break;
            case 5: CODE(0x8B, NUMBER(item), W(away)); break;
            case 6: CODE(0x8E, W(pick(4)), W(0), W(away)); break;
            case 7: CODE((u8)(pick(2) ? 0x91 : 0xB9), (u8)pick(5), W(away)); break;
            case 8: CODE(0xFB, W(v * 16 + pick(16)), W(away)); break;
            case 9: CODE(0xFE, (u8)(0x0A + pick(2)), W(v * 16 + pick(16))); break;
            case 10: CODE((u8)(0x8C + pick(2)), NUMBER(item)); break;
            case 11: CODE(0x34, NUMBER(item), W(v)); break;
            case 12: CODE((u8)(0x36 + pick(2)), W(v)); break;
            case 13: CODE((u8)(pick(2) ? 0x3C : 0x3D), W(v)); break;
            case 14: CODE((u8)(0x41 + pick(2)), W(v), NUMBER(pick(4))); break;
            case 15: CODE((u8)(0x87 + pick(2)), W(v)); break;
            case 16:
                /* nobody there: on at the 0xC6 behind the sixth byte */
                if (pick(3) == 0) CODE((u8)(pick(2) ? 0xD4 : 0xFC), (u8)(0xFD + pick(3)), W(100 + i), 0, 0x9C);
                else CODE(0x01, W(away));
                break;
            default: CODE(six[pick(9)], W(v), W(pick(2) ? n : u), (u8)(pick(2) << 6)); break;
            }
            while (length < from + WIDEST) CODE(0xC6);
        }
        CODE(0xD2, W(50), 0);
        sprintf(doing, "longer script %d", run);
        int line = same();
        if (line >= 100 && line < 100 + COMMANDS) seen[line - 100]++;
        else if (line == 50) seen[COMMANDS]++;
    }
    for (int i = 0; i <= COMMANDS; i++) different += seen[i] > 0;
    EXPECTF(different > COMMANDS / 2 && seen[COMMANDS] > 0, "only %d different lines", different);
}

/* ---- what the reader steps over, and what it does not follow ------------------------------------------- */

static const u8 followed[] = {
    0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x0C, 0x0D, 0x2D, 0x2E, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3A, 0x3B,
    0x3C, 0x3D, 0x3E, 0x3F, 0x40, 0x41, 0x42, 0x43, 0x5B, 0x84, 0x85, 0x86, 0x87, 0x88, 0x8B, 0x8C, 0x8D, 0x8E,
    0x91, 0xA8, 0xB9, 0xD2, 0xD3, 0xD4, 0xDE, 0xF5, 0xFB, 0xFC, 0xFE,
};
static const u8 followedExtended[] = { 0x0A, 0x0B, 0xBB, 0xCD };
static const u8 passed[] = {
    0x14, 0x15, 0x19, 0x1B, 0x1C, 0x1E, 0x1F, 0x20, 0x21, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2A, 0x2C,
    0x4A, 0x4C, 0x57, 0x5A, 0x5D, 0x5E, 0x5F, 0x60, 0x63, 0x64, 0x66, 0x67, 0x68, 0x69, 0x6B, 0x6C, 0x6F, 0x70,
    0x72, 0x74, 0x75, 0x76, 0x80, 0x99, 0x9A, 0x9B, 0x9D, 0xA0, 0xA2, 0xA3, 0xA4, 0xAC, 0xB4, 0xB5, 0xB8, 0xBD,
    0xBE, 0xC0, 0xC4, 0xC6, 0xCD, 0xD0, 0xD5, 0xE1, 0xEF, 0xF1, 0xF2, 0xF4, 0xF6, 0xFF,
};
static const u8 passedExtended[] = {
    0x07, 0x0D, 0x0E, 0x13, 0x14, 0x17, 0x23, 0x24, 0x3A, 0x43, 0x45, 0x50, 0x52, 0x53, 0x54, 0x5D, 0x65, 0x66,
    0x77, 0x8F, 0x90, 0x91, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x9C, 0x9D, 0xA2, 0xA5, 0xBA, 0xBC, 0xBD,
};
#define IN(list, op) (memchr(list, op, sizeof(list)) != NULL)

/* The command with zeros for its operands; its length, 0 for one no script has. */
static int blank(u8 out[32], int extended, int op) {
    memset(out, 0, 32);
    out[0] = extended ? 0xFE : (u8)op;
    if (extended) out[1] = (u8)op;
    return xgFieldOpLength(out, 32, 0);
}

static void testAllCommands(void) {
    u8 command[32];
    int steps = 0, others = 0;
    reset();
    for (int extended = 0; extended < 2; extended++) {
        for (int op = 0; op < 256; op++) {
            int count = blank(command, extended, op), name = extended ? 0xFE00 | op : op;
            int over = extended ? IN(passedExtended, op) : IN(passed, op);
            int follow = extended ? IN(followedExtended, op) : IN(followed, op);
            if (name == 0xFE) continue; /* the byte before the second set */
            sprintf(doing, "command %04X", (unsigned)name);
            EXPECT(!(over && follow) && (count > 0 || !(over || follow)));
            begin();
            if (over) {
                steps++;
                append(command, count);
                if (name == 0x9A) CODE(0x26, 0, 0);
                CODE(0xD2, W(7), 0);
                readerSays(7);
                begin(); /* and at the end of the code: it goes on past it */
                append(command, count);
                unsure(name, START);
            } else if (!follow) {
                others++;
                append(command, 32);
                CODE(0xD2, W(7), 0);
                unsure(name, START);
            }
            /* cut off by the end of the code */
            for (int cut = 1; cut < count; cut++) {
                begin();
                append(command, cut);
                unsure(extended && cut == 1 ? 0xFE : name, START);
            }
        }
    }
    EXPECT(steps == sizeof(passed) + sizeof(passedExtended));
    EXPECT(others == 512 - (int)(sizeof(passed) + sizeof(passedExtended) + sizeof(followed) + sizeof(followedExtended)));

    for (int op = 7; op <= 9; op++) { /* another actor's routine, not followed yet */
        sprintf(doing, "routine of another actor, %02X", (unsigned)op);
        begin();
        CODE((u8)op, 0, 0x44, 0xD2, W(7), 0);
        unsure(op, START);
    }
    sprintf(doing, "57, its short form");
    begin();
    CODE(0x57, 0x0F, 0xD2, W(7), 0);
    readerSays(7);
    sprintf(doing, "9A of no steps before something other than a wait"); /* the game may go on behind it */
    for (int steps9A = 0; steps9A < 2; steps9A++) {
        begin();
        CODE(0x9A, NUMBER(steps9A), 0x37, W(A), 0xD2, W(7), 0);
        if (steps9A) readerSays(7);
        else unsure(0x9A, START);
        variables[B / 2] = (s16)steps9A;
        begin();
        CODE(0x9A, W(B), 0x37, W(A), 0xD2, W(7), 0);
        if (steps9A) readerSays(7);
        else unsure(0x9A, START);
    }
    begin();
    CODE(0x43, W(B), 0x9A, W(B), 0x37, W(A), 0xD2, W(7), 0);
    unsure(0x9A, START + 3);
    begin();
    CODE(0x43, W(B), 0x9A, W(B), 0x26, W(B), 0xD2, W(7), 0);
    readerSays(7);
}

/* The commands that write what the reader cannot know. */
static void testUnknown(void) {
    enum { OLD = 0x0AAA, X = 0x20, Y = 0x7FC, Z = 0x24 };
    static const struct {
        u8 code[8];
        int size, writes;
    } unknown[] = {
        { { 0x2D, 0xFB, W(X), W(Y), W(Z) }, 8, 3 }, { { 0x2D, 0xFF, W(X), W(X), W(X) }, 8, 1 },
        { { 0x2D, 0xFE, W(X), W(Y), W(Z) }, 8, 0 }, /* nobody in that place: nothing written */
        { { 0x2E, W(X) }, 3, 1 },                   { { 0x43, W(Y) }, 3, 1 },
        { { 0xA8, W(X), NUMBER(9) }, 5, 1 },        { { 0xFE, 0xBB, W(X) }, 4, 1 },
        { { 0xFE, 0xCD, W(Z) }, 4, 1 },             { { 0x43, W(0x800) }, 3, 0 },
    };
    static s16 after[XG_TALK_VARIABLES];
    int line;
    reset();
    for (int i = 0; i < XG_TALK_VARIABLES; i++) variables[i] = OLD;
    state.m1834_vehicleMode = 7;
    randomNumber = 0x4000;
    for (size_t k = 0; k < sizeof(unknown) / sizeof(unknown[0]); k++) {
        const u8* code = unknown[k].code;
        int size = unknown[k].size, writes = 0, at = START + size;
        sprintf(doing, "unknown from %02X %02X", (unsigned)code[0], (unsigned)code[1]);
        begin();
        append(code, size);
        CODE(0x00);
        EXPECT(gameAnswer(&line) == XG_TALK_NONE);
        memcpy(after, fieldVars, sizeof(after));
        for (int i = 0; i < XG_TALK_VARIABLES; i++) {
            int v = i * 2;
            begin();
            append(code, size);
            CODE(0x02, W(v), W(OLD), 0x40, W(ELSE), 0xD2, W(1), 0);
            if (after[i] == OLD) {
                readerSays(1);
                continue;
            }
            writes++;
            unsure(0x02, at);
            begin(); /* known again */
            append(code, size);
            CODE(0x37, W(v), 0x02, W(v), W(0), 0x40, W(ELSE), 0xD2, W(1), 0);
            EXPECT(same() == 1);
            begin(); /* what is worked out from it is not */
            append(code, size);
            CODE(0x38, W(v), W(1), 0x40, 0x35, W(A), W(v), 0, 0xFB, W(A * 16), W(ELSE), 0xD2, W(1), 0);
            unsure(0xFB, at + 12);
            begin(); /* nor is what it is written over with known by itself */
            append(code, size);
            CODE(0x34, W(v), W(A), 0x86, W(A), W(ELSE), 0xD2, W(1), 0);
            unsure(0x86, at + 5);
            begin();
            append(code, size);
            CODE(0x87, W(v), 0x88, W(B), 0x02, W(1), W(B), 0x80, W(ELSE), 0xD2, W(1), 0);
            unsure(0x02, at + 6);
            for (int op = 0x8B; op <= 0x8D; op++) {
                begin();
                append(code, size);
                CODE((u8)op, W(v), W(ELSE), 0xD2, W(1), 0);
                unsure(op, at);
            }
            begin(); /* a line does not ask for it */
            append(code, size);
            CODE(0xD2, W(1), 0);
            EXPECT(same() == 1);
        }
        EXPECTF(writes == unknown[k].writes, "the game writes %d variables", writes);
    }
}

static void testLimits(void) {
    static const struct {
        u8 code[8];
        int size;
    } away[] = {
        { { 0x01, W(NOT_THERE) }, 3 },
        { { 0x05, W(NOT_THERE) }, 3 },
        { { 0x02, W(1), W(2), 0xC0, W(NOT_THERE) }, 8 },
        { { 0x84, NUMBER(0), W(NOT_THERE) }, 5 },
        { { 0x85, NUMBER(0), W(NOT_THERE) }, 5 },
        { { 0x86, NUMBER(1), W(NOT_THERE) }, 5 },
        { { 0x8B, NUMBER(1), W(NOT_THERE) }, 5 },
        { { 0x8E, W(1), W(0), W(NOT_THERE) }, 7 },
        { { 0x91, 9, W(NOT_THERE) }, 4 },
        { { 0xB9, 9, W(NOT_THERE) }, 4 },
        { { 0xFB, W(0), W(NOT_THERE) }, 5 },
    };
    reset();
    for (size_t i = 0; i < sizeof(away) / sizeof(away[0]); i++) {
        sprintf(doing, "%02X to a place behind the code", (unsigned)away[i].code[0]);
        begin();
        append(away[i].code, away[i].size);
        CODE(0xD2, W(1), 0);
        unsure(away[i].code[0], START);
        script[START + away[i].size - 2] = (u8)length; /* the first byte behind it */
        script[START + away[i].size - 1] = 0;
        unsure(away[i].code[0], START);
        script[START + away[i].size - 2] = (u8)(length - 4);
        EXPECT(same() == 1);
    }
    sprintf(doing, "a line for nobody at the end");
    begin();
    CODE(0xD4, 0xFE, W(1), 0);
    unsure(0xD4, START);

    sprintf(doing, "an endless loop");
    begin();
    CODE(0x01, W(START));
    unsure(0x01, START);
    begin();
    CODE(0x36, W(A), 0x3C, W(A), 0x01, W(START));
    unsure(0x3C, START + 3); /* the 20,000th command */
    for (int more = 0; more < 2; more++) {
        sprintf(doing, "a line as command %d", 20000 + more);
        begin();
        for (int i = 0; i < 19999 + more; i++) CODE(0xFF);
        CODE(0xD2, W(1), 0);
        if (more) unsure(0xFF, START + 19999);
        else readerSays(1);
    }

    sprintf(doing, "bad numbers");
    begin();
    CODE(0xD2, W(1), 0);
    XgTalkWorld world = makeWorld();
    static const int bad[][2] = { { -1, TALK }, { ACTORS, TALK }, { 0x10000, TALK }, { SELF, -1 }, { SELF, 32 } };
    int line, place;
    EXPECT(xgTalkNext(&world, SELF, TALK, &line) == XG_TALK_LINE && line == 1);
    EXPECT(xgTalkUnsureCommand(&world, SELF, TALK, &place) == -1 && place == -1);
    for (int i = 0; i < 5; i++) {
        EXPECT(xgTalkNext(&world, bad[i][0], bad[i][1], &line) == XG_TALK_UNSURE && line == -1);
        EXPECT(xgTalkUnsureCommand(&world, bad[i][0], bad[i][1], &place) == -1 && place == -1);
    }
    start = length;
    unsure(-1, -1); /* a routine that starts behind the code */
    world = makeWorld();
    world.code = NULL;
    EXPECT(xgTalkNext(&world, SELF, TALK, &line) == XG_TALK_UNSURE);
    start = 0;
    EXPECT(same() == -1); /* one that starts at the code's first byte, 0x00 */
    script[0] = 0xFF;     /* which in a script with a table of arrivals is the table */
    unsure(-1, -1);
    start = START;
    readerSays(1);
}

int main(void) {
    for (int i = 0; i < 256; i++) {
        if (fieldScriptOpcodes[i] == NULL) fieldScriptOpcodes[i] = notHere;
        if (fieldScriptOpcodes_EX[i] == NULL) fieldScriptOpcodes_EX[i] = notHere;
    }
    testWays();
    testLines();
    testComparisons();
    testVariablesPastTheEnd();
    held[0] = held[1] = 0;
    testProgressAndGold();
    testParty();
    testFlags();
    testVariableWrites();
    testItems();
    testLongerScripts();
    testAllCommands();
    testUnknown();
    testLimits();
    if (failures) {
        return 1;
    }
    printf("talknexttest: ways, lines, tests, writes, items and longer scripts as the game's handlers take them, "
           "commands stepped over and not followed, unknown values and limits passed (%d checks)\n",
           checks);
    return 0;
}
