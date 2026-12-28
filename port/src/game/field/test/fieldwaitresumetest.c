/* The field loop's waits' safe point (field/resume.c, with statetypes.c's safe point ids): the pause and the
 * controller wait save at PC_SAFE_FIELD_WAIT, and a stackless load there takes up that wait with the play time
 * it puts back, the loop's locals and no stale Start; the loop's top, the menus and the other modes resume as
 * they did before the waits had a safe point. */
#include <stdio.h>
#include <string.h>
#include "../resume.c"
#include "../../main/statetypes.c"

static int checks, failures;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); failures++; } } while (0)

/* The pad's queued field presses (pad.c inputReplayFieldButtons) and its pcDiscardQueuedFieldStart. */
u16 g_padButtonForField;
static u16 queued[4];
static int discards;
static int partyWaits;
static int storyFrames, storyFramesAtPark;

void pcFieldPartyChangeWait(void) { partyWaits++; }
void pcFieldStoryCopy(void) { storyFrames++; }

void pcDiscardQueuedFieldStart(void) {
    int i;
    discards++;
    for (i = 0; i < 4; i++) queued[i] &= (u16)~0x0800;
}

/* A save at a safe point: the id the game is parked at and the field module's resume structs (its BSS). */
static int parks;
static s32 savedId;
static u8 savedLoop[sizeof(fieldLoop)], savedWait[sizeof(fieldWait)], savedMenu[sizeof(fieldMenu)];

void stateSafePark(void) {
    storyFramesAtPark = storyFrames;
    parks++;
    savedId = safePointId;
    memcpy(savedLoop, &fieldLoop, sizeof fieldLoop);
    memcpy(savedWait, &fieldWait, sizeof fieldWait);
    memcpy(savedMenu, &fieldMenu, sizeof fieldMenu);
}
void pcBootResume(void) {}
void portTodo(const char* func, const char* why) { (void)func; (void)why; }

static void reset(void) {
    parks = 0;
    savedId = 0;
    discards = 0;
    partyWaits = 0;
    storyFrames = storyFramesAtPark = 0;
    safePointId = 0;
    resumePoint = 0;
    menuHost = -1;
    memset(&fieldLoop, 0, sizeof fieldLoop);
    memset(&fieldWait, 0, sizeof fieldWait);
    memset(&fieldMenu, 0, sizeof fieldMenu);
    g_padButtonForField = 0;
    memset(queued, 0, sizeof queued);
}

/* The game went on after the save: its structs hold other values when the state is loaded. */
static void playOn(void) {
    memset(&fieldLoop, 0x5A, sizeof fieldLoop);
    memset(&fieldWait, 0x5A, sizeof fieldWait);
    memset(&fieldMenu, 0x5A, sizeof fieldMenu);
}

/* A stackless load of the last save: the module's structs back, and bootGame's restart (pcResumeGame). */
static void load(void) {
    memcpy(&fieldLoop, savedLoop, sizeof fieldLoop);
    memcpy(&fieldWait, savedWait, sizeof fieldWait);
    memcpy(&fieldMenu, savedMenu, sizeof fieldMenu);
    safePointId = savedId;
    pcResumeGame();
}

static void ids(void) {
    s32 sub;
    CHECK(PC_SAFE_MODE(PC_SAFE_FIELD_WAIT) == PC_SAFE_MODE(PC_SAFE_FIELD));
    CHECK(PC_SAFE_FIELD_WAIT != PC_SAFE_FIELD);
    CHECK((PC_SAFE_FIELD_WAIT & 0xFF) < PC_SAFE_SUB_MENU); /* no menu's */
    CHECK(PC_FIELD_WAIT_PAUSE > 2 && PC_FIELD_WAIT_PAD > 2 && PC_FIELD_WAIT_PAUSE != PC_FIELD_WAIT_PAD);
    reset();
    menuHost = PC_SAFE_MODE(PC_SAFE_FIELD);
    for (sub = PC_SAFE_SUB_MENU; sub < PC_SAFE_SUB_COUNT; sub++) CHECK(pcMenuSafeId(sub) != PC_SAFE_FIELD_WAIT);
    resumePoint = PC_SAFE_FIELD_WAIT;
    CHECK(pcResumeMenu() == 0);
}

/* One wait: its save, then a load that takes it up. */
static void waitResumes(s32 kind, s32 playTime, s32 firstFrame, s32 comboHeld) {
    s32 ff = -1, ch = -1, pt = -1;
    void* buffer = (void*)&ff;
    uptr top = 7;
    void* mesh = (void*)&ff;
    void* mecha = (void*)&ff;
    u32 loops = 9;
    s32 wide = 11;
    reset();
    pcFieldSafePoint(firstFrame ^ 1, comboHeld + 1); /* the loop's top before the wait: other locals */
    CHECK(storyFrames == 1 && storyFramesAtPark == 1);
    CHECK(!partyWaits);
    pcFieldWaitSafePoint(kind, playTime, firstFrame, comboHeld);
    CHECK(storyFrames == 1);
    CHECK(partyWaits == 1);
    CHECK(parks == 2);
    CHECK(savedId == PC_SAFE_FIELD_WAIT);
    CHECK(safePointId == 0 && pcResumeAt() == 0); /* a save starts no resume */
    playOn();
    g_padButtonForField = 0x0800 | 0x0040;
    queued[0] = 0x0800 | 0x0020;
    queued[1] = 0x0800;
    queued[2] = 0x0010;
    load();
    CHECK(pcResumeAt() == PC_SAFE_FIELD_WAIT);
    /* openFieldMenu's take refuses it: no menu was open */
    CHECK(pcFieldMenuTake(&buffer, &top, &mesh, &mecha, &loops, &wide) == 0);
    CHECK(buffer == (void*)&ff && top == 7 && mesh == (void*)&ff && mecha == (void*)&ff && loops == 9 && wide == 11);
    CHECK(pcFieldResume(&ff, &ch, &pt) == kind);
    CHECK(ff == firstFrame && ch == comboHeld && pt == playTime);
    /* the stale Start dropped, queued and seen; the other presses kept */
    CHECK(discards == 1);
    CHECK(g_padButtonForField == 0x0040);
    CHECK(queued[0] == 0x0020 && queued[1] == 0 && queued[2] == 0x0010);
    CHECK(pcResumeAt() == 0); /* taken up: the field's next start is a whole one */
    ff = ch = pt = -1;
    CHECK(pcFieldResume(&ff, &ch, &pt) == 0 && ff == -1 && ch == -1 && pt == -1);
}

static void waits(void) {
    waitResumes(PC_FIELD_WAIT_PAUSE, 12345, 1, 3);
    waitResumes(PC_FIELD_WAIT_PAUSE, 0, 0, 0);
    /* the controller wait (US only in fieldEntryPoint; resume.c is the same in every region) */
    waitResumes(PC_FIELD_WAIT_PAD, 0x7FFFFFF0, 0, 1);
}

/* The wait ended, the loop's top saved after it: the top's resume, as before. */
static void loopTop(void) {
    s32 ff = -1, ch = -1, pt = 777;
    reset();
    pcFieldWaitSafePoint(PC_FIELD_WAIT_PAUSE, 4321, 0, 9);
    CHECK(storyFrames == 0);
    pcFieldSafePoint(1, 5);
    CHECK(storyFrames == 1 && storyFramesAtPark == 1);
    CHECK(savedId == PC_SAFE_FIELD);
    playOn();
    g_padButtonForField = 0x0800 | 0x0002;
    queued[3] = 0x0800 | 0x0001;
    load();
    CHECK(pcFieldResume(&ff, &ch, &pt) == 1);
    CHECK(ff == 1 && ch == 5);
    CHECK(pt == 777); /* no wait's play time handed back */
    CHECK(discards == 1 && g_padButtonForField == 0x0002 && queued[3] == 0x0001);
    CHECK(pcResumeAt() == 0);
}

/* A menu opened from the field: its loop's safe point, as before (the menu takes the id up itself). */
static void menus(void) {
    s32 ff = -1, ch = -1, pt = 777;
    void* buffer = NULL;
    uptr top = 0;
    void* mesh = NULL;
    void* mecha = NULL;
    u32 loops = 0;
    s32 wide = 0;
    reset();
    pcFieldSafePoint(0, 2);
    pcFieldWaitSafePoint(PC_FIELD_WAIT_PAUSE, 99, 1, 8); /* a pause before the menu */
    pcFieldSafePoint(0, 2);
    pcFieldMenuKeep((void*)&checks, 0x1234, (void*)&failures, (void*)&parks, 3, 1);
    pcMenuHost(PC_SAFE_MODE(PC_SAFE_FIELD));
    pcSafePoint(pcMenuSafeId(PC_SAFE_SUB_STATUS));
    CHECK(storyFrames == 2);
    CHECK(savedId == ((1 << 8) | PC_SAFE_SUB_STATUS));
    playOn();
    g_padButtonForField = 0x0800;
    load();
    CHECK(pcFieldResume(&ff, &ch, &pt) == 2);
    CHECK(ff == 0 && ch == 2 && pt == 777);
    CHECK(discards == 0 && g_padButtonForField == 0x0800); /* the menu's presses are its own */
    CHECK(pcResumeAt() == savedId);
    CHECK(pcFieldMenuTake(&buffer, &top, &mesh, &mecha, &loops, &wide) == 1);
    CHECK(buffer == (void*)&checks && top == 0x1234 && mesh == (void*)&failures && mecha == (void*)&parks);
    CHECK(loops == 3 && wide == 1);
}

/* Another mode's safe point (the battle turn's has the same low byte as the waits'): the field takes none. */
static void otherModes(void) {
    static const s32 others[] = {PC_SAFE_NONE, PC_SAFE_BATTLE, PC_SAFE_BATTLE_TURN, PC_SAFE_WORLDMAP,
                                 PC_SAFE_BATTLING, PC_SAFE_MENU, (3 << 8) | PC_SAFE_SUB_MENU,
                                 (5 << 8) | PC_SAFE_SUB_SAVE};
    u32 i;
    for (i = 0; i < sizeof others / sizeof others[0]; i++) {
        s32 ff = -1, ch = -1, pt = -1;
        void* buffer = NULL;
        uptr top = 0;
        void* mesh = NULL;
        void* mecha = NULL;
        u32 loops = 0;
        s32 wide = 0;
        reset();
        pcFieldWaitSafePoint(PC_FIELD_WAIT_PAUSE, 55, 1, 1);
        g_padButtonForField = 0x0800;
        queued[0] = 0x0800;
        resumePoint = others[i];
        CHECK(pcFieldResume(&ff, &ch, &pt) == 0);
        CHECK(ff == -1 && ch == -1 && pt == -1);
        CHECK(pcFieldMenuTake(&buffer, &top, &mesh, &mecha, &loops, &wide) == 0 && buffer == NULL);
        CHECK(discards == 0 && g_padButtonForField == 0x0800 && queued[0] == 0x0800);
        CHECK(pcResumeAt() == others[i]);
    }
}

int main(void) {
    ids();
    waits();
    loopTop();
    menus();
    otherModes();
    if (failures) {
        fprintf(stderr, "fieldwaitresumetest: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("fieldwaitresumetest: %d checks passed\n", checks);
    return 0;
}
