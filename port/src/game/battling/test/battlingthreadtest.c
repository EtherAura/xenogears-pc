/* Battling's coroutine (thread.c, resume.c): a thread runs to its yield and goes on after it; a save state's words,
 * whatever they are, never have it switch to a stack that is not one of the two here or lacks room for a switch
 * frame, nor start any entry other than pcBattlingMainTask, nor crash on a NULL arena.thread. */
#include <stdio.h>
#include <string.h>
#include "pc_state.h"
#define pcBattlingYielded resumeBattlingYielded
#include "../resume.c"
#undef pcBattlingYielded
#include "../thread.c"

static int checks, failures;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); failures++; } } while (0)

/* ---- what thread.c and resume.c call ----------------------------------------------------------------- */

s32 battlingGpuTime;
static u8 fakeHeap[0x1000];
static s32 yields, tasks, others, step;
static const u8* frame; /* a local's place in the coroutine: which stack it runs on */

unsigned char* portHeapStart(void) { return fakeHeap; }
unsigned char* portHeapEnd(void) { return fakeHeap + sizeof fakeHeap; }
void pcSafePoint(s32 where) { (void)where; }
s32 pcResumeAt(void) { return 0; }
void pcResumeDone(void) {}
void pcBattlingYielded(void) { yields++; resumeBattlingYielded(); }
void pcArenaBattlingStart(void) {}
void pcArenaBattlingMusic(void) {}
void pcPwArenaStart(void) {}
s32 VSync(s32 mode) { return mode + 41; }

#ifdef _WIN32
void portStackEntry(void);
__asm__(".text\n.globl portStackEntry\nportStackEntry:\n    callq *%rbx\n    ud2\n"); /* as gamestack.c's */
void portGameStackBounds(uptr* low, uptr* high) {
    *low = (uptr)pcThreads;
    *high = (uptr)(pcThreads + STACK_COUNT);
}
#endif

/* The main task: says so, then waits, and goes on where it waited. */
void battlingMainTask(void) {
    volatile u8 here = 0;
    s32 n;

    frame = (const u8*)&here;
    tasks++;
    for (n = 1;; n++) {
        step = n;
        yieldBattlingThread();
    }
}

static void other(s32 arg) {
    others += arg;
    for (;;) {
        yieldBattlingThread();
    }
}

static int onStack(s32 i) {
    return frame >= (const u8*)pcThreads[i].stack && frame < (const u8*)pcThreads[i].stack + STACK_SIZE;
}

static void fresh(BattlingThread* t, void* entry, s32 arg) {
    memset(t, 0, sizeof *t);
    t->m0_regs[31] = (uptr)entry;
    t->m0_regs[4] = arg;
}

/* ---- */

static void runs(void) {
    static BattlingThread a, b;

    fresh(&a, battlingMainTaskTable[0], 0);
    resumeBattlingThread(&a);
    CHECK(tasks == 1 && step == 1 && onStack(0) && a.m0_regs[0] == (uptr)&pcThreads[0] && nextPcThread == 1);
    resumeBattlingThread(&a);
    resumeBattlingThread(&a);
    CHECK(tasks == 1 && step == 3 && yields == 2 && nextPcThread == 1);
    /* A second thread (even with a forged m0_regs[31]) runs pcBattlingMainTask on stack 1, never `other`. */
    fresh(&b, (void*)other, 5);
    resumeBattlingThread(&b);
    CHECK(tasks == 2 && others == 0 && onStack(1) && b.m0_regs[0] == (uptr)&pcThreads[1] && nextPcThread == 0);
    resumeBattlingThread(&a);
    CHECK(step == 4 && others == 0);
}

/* The words of a state from elsewhere: a stack that is none, one of the two with an invalid, misaligned,
 * or too-close-to-end stack pointer, and NULL thread / resumer guards. */
static void forged(void) {
    static u64 elsewhere[64];
    static BattlingThread t;
    struct {
        uptr slot;
        void* sp; /* what pcThreads[0] says it waits at */
    } const some[] = {
        {(uptr)elsewhere, NULL},                                                     /* an object of the state's own */
        {(uptr)&pcThreads[STACK_COUNT], NULL},                                       /* a third stack */
        {(uptr)&pcThreads[0] + 8, pcThreads[0].stack + 64},                          /* not where one starts */
        {(uptr)&pcThreads[0], NULL},
        {(uptr)&pcThreads[0], elsewhere},
        {(uptr)&pcThreads[0], &pcThreads[0]},                                        /* below the stack */
        {(uptr)&pcThreads[0], (u8*)pcThreads[0].stack + STACK_SIZE},                 /* just past its end */
        {(uptr)&pcThreads[0], (u8*)pcThreads[0].stack + STACK_SIZE - 8},             /* only 8 B left (< switch frame) */
        {(uptr)&pcThreads[0], (u8*)pcThreads[0].stack + STACK_SIZE - SWITCH_FRAME_SIZE + 8}, /* 8 B short of frame */
        {(uptr)&pcThreads[0], (u8*)pcThreads[0].stack + 1},                          /* misaligned sp (+1) */
        {(uptr)&pcThreads[0], (u8*)pcThreads[0].stack + 4},                          /* misaligned sp (+4) */
        {1, NULL},
        {~(uptr)0, NULL},
    };
    u32 i;

    /* NULL thread and NULL currentThread must return safely without crashing. */
    resumeBattlingThread(NULL);
    currentThread = NULL;
    yieldBattlingThread();
    CHECK(pcThreadOf(NULL) == NULL);

    for (i = 0; i < sizeof some / sizeof some[0]; i++) {
        s32 was = tasks;

        elsewhere[0] = (uptr)(elsewhere + 32);
        fresh(&t, (void*)other, 7);
        t.m0_regs[0] = some[i].slot;
        pcThreads[0].sp = some[i].sp;
        CHECK(pcThreadOf(&t) == NULL);
        nextPcThread = 0;
        resumeBattlingThread(&t);
        CHECK(tasks == was + 1 && others == 0 && step == 1 && onStack(0) && t.m0_regs[0] == (uptr)&pcThreads[0]);
        resumeBattlingThread(&t);
        CHECK(tasks == was + 1 && step == 2);
    }
}

/* Which stack is next, from a state: always one of the two. */
static void nextOne(void) {
    static const s32 some[] = {-1, -2, 2, 7, 0x7FFFFFFF, -0x7FFFFFFF - 1};
    static BattlingThread t;
    u32 i;

    for (i = 0; i < sizeof some / sizeof some[0]; i++) {
        fresh(&t, battlingMainTaskTable[0], 0);
        nextPcThread = some[i];
        resumeBattlingThread(&t);
        CHECK((onStack(0) || onStack(1)) && nextPcThread >= 0 && nextPcThread < STACK_COUNT);
    }
}

/* A stackless load: clears saved sp words, never returns NULL when arena.thread is NULL, and resumes cleanly. */
static void restarts(void) {
    static BattlingThread t;
    BattlingThread* resumed;
    u32 prev = 0;
    s32 was = tasks, wasOther = others;

    fresh(&t, (void*)other, 9);
    t.m0_regs[0] = (uptr)&pcThreads[1];
    pcThreads[0].sp = pcThreads[0].stack + 100;
    pcThreads[1].sp = pcThreads[1].stack + 100;
    pcBattlingThreadRestart(&t);
    CHECK(pcThreads[0].sp == NULL && pcThreads[1].sp == NULL && t.m0_regs[0] == 0);
    resumeBattlingThread(&t);
    CHECK(tasks == was + 1 && others == wasOther && step == 1);

    /* NULL arena.thread must return a valid fallback thread and resume without crashing. */
    arena.thread = NULL;
    arena.prev = 123;
    was = tasks;
    resumed = pcBattlingRestart(&prev);
    CHECK(resumed != NULL && prev == 123 && pcThreads[0].sp == NULL && pcThreads[1].sp == NULL);
    resumeBattlingThread(resumed);
    CHECK(tasks == was + 1 && step == 1);

    recordBattlingGpuTime();
    CHECK(battlingGpuTime == 42);
}

int main(void) {
    runs();
    forged();
    nextOne();
    restarts();
    printf("battlingthreadtest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
