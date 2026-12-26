/*
 * Battling's coroutine (hand-written assembly at 0x8008BB00 in the PS1 build;
 * config/handwritten.yaml), and the task table and DrawSync callback that sit
 * in an assembly block at 0x80088BFC.
 *
 * On the PS1, resumeBattlingThread saves the caller's registers below its
 * stack pointer, remembers that stack pointer and the thread (battlingThreadResumeSp,
 * battlingCurrentThread), and loads the thread's registers from its context
 * (BattlingThread.m0_regs, by register number); yieldBattlingThread stores
 * every register into the context and returns to the last resumer. A new
 * thread starts at m0_regs[31] (its entry) with m0_regs[4] as its argument,
 * on its own stack.
 *
 * The PC cannot load the PS1 registers, so it switches C stacks: each thread
 * gets a PC stack of its own on its first resume (the PS1's 4 KB stack at a
 * fixed address is far too small for PC frames and is not used), and the
 * switch saves and restores the callee-saved registers with a few
 * instructions of assembly per host ABI. The PC context hangs off
 * m0_regs[0], the $zero slot that the PS1 code never saves or loads.
 * Everything still runs on the game thread, one side at a time.
 */
#include "common.h"
#include "psyq.h"
#include "battling/battling.h"
#include "pc_state.h"
#include "pc_arena.h"
#include "pc_host.h"
#include "pc_game.h"

void battlingMainTask(void);
s32 VSync(s32 mode);

extern s32 battlingGpuTime; /* the VSync count at the last DrawSync */

/* ---- the host stack switch ----------------------------------------------- */

/* Saves the callee-saved registers on the current stack, stores its stack
 * pointer in *save, then continues on the stack `load` (one saved by an
 * earlier switch, or a new one from newStack). */
void portBattlingSwitch(void** save, void* load);

#if defined(__x86_64__) && !defined(_WIN32)
/* System V x86-64: rbx, rbp, r12-r15, MXCSR and the x87 control word. */
__asm__(".text\n"
        ".globl portBattlingSwitch\n"
        ".type portBattlingSwitch, @function\n"
        "portBattlingSwitch:\n"
        "    pushq %rbp\n"
        "    pushq %rbx\n"
        "    pushq %r12\n"
        "    pushq %r13\n"
        "    pushq %r14\n"
        "    pushq %r15\n"
        "    subq $8, %rsp\n"
        "    stmxcsr (%rsp)\n"
        "    fnstcw 4(%rsp)\n"
        "    movq %rsp, (%rdi)\n"
        "    movq %rsi, %rsp\n"
        "    ldmxcsr (%rsp)\n"
        "    fldcw 4(%rsp)\n"
        "    addq $8, %rsp\n"
        "    popq %r15\n"
        "    popq %r14\n"
        "    popq %r13\n"
        "    popq %r12\n"
        "    popq %rbx\n"
        "    popq %rbp\n"
        "    ret\n"
        ".size portBattlingSwitch, . - portBattlingSwitch\n");

/* Saved frame popped by portBattlingSwitch (regs + control words + return)
 * and required stack-pointer alignment for each host ABI. */
#define SWITCH_FRAME_SIZE 64
#define SWITCH_SP_ALIGN 8

/* A stack whose first switch "returns" into start(), as if called. */
static void* newStack(u8* base, uptr size, void (*start)(void)) {
    u64* sp = (u64*)(((uptr)base + size) & ~(uptr)15);
    s32 i;

    *--sp = 0;                 /* start()'s return address: it never returns */
    *--sp = (u64)(uptr)start;  /* popped by the switch's ret */
    for (i = 0; i < 6; i++) {
        *--sp = 0;             /* rbp, rbx, r12-r15 */
    }
    *--sp = (u64)0x037F << 32 | 0x1F80; /* x87 control word, MXCSR: the defaults */
    return sp;
}
#elif defined(__x86_64__) && defined(_WIN32)
/* Win64: rbx, rbp, rdi, rsi, r12-r15, xmm6-xmm15, MXCSR and the x87 control
 * word, and the stack the thread's block (TEB) names (its top at gs:0x08,
 * its lowest address at gs:0x10), as the game stack's switch keeps them
 * (port/src/system/gamestack.c, same frame). Static stacks, as on Linux, so
 * that a save state holds them. */
__asm__(".text\n"
        ".globl portBattlingSwitch\n"
        "portBattlingSwitch:\n"
        "    pushq %rbp\n"
        "    pushq %rbx\n"
        "    pushq %rdi\n"
        "    pushq %rsi\n"
        "    pushq %r12\n"
        "    pushq %r13\n"
        "    pushq %r14\n"
        "    pushq %r15\n"
        "    subq $0xB8, %rsp\n"
        "    movups %xmm6, 0x00(%rsp)\n"
        "    movups %xmm7, 0x10(%rsp)\n"
        "    movups %xmm8, 0x20(%rsp)\n"
        "    movups %xmm9, 0x30(%rsp)\n"
        "    movups %xmm10, 0x40(%rsp)\n"
        "    movups %xmm11, 0x50(%rsp)\n"
        "    movups %xmm12, 0x60(%rsp)\n"
        "    movups %xmm13, 0x70(%rsp)\n"
        "    movups %xmm14, 0x80(%rsp)\n"
        "    movups %xmm15, 0x90(%rsp)\n"
        "    stmxcsr 0xA0(%rsp)\n"
        "    fnstcw 0xA4(%rsp)\n"
        "    movq %gs:0x08, %rax\n"
        "    movq %rax, 0xA8(%rsp)\n"
        "    movq %gs:0x10, %rax\n"
        "    movq %rax, 0xB0(%rsp)\n"
        "    movq %rsp, (%rcx)\n"
        "    movq %rdx, %rsp\n"
        "    movq 0xA8(%rsp), %rax\n"
        "    movq %rax, %gs:0x08\n"
        "    movq 0xB0(%rsp), %rax\n"
        "    movq %rax, %gs:0x10\n"
        "    movups 0x00(%rsp), %xmm6\n"
        "    movups 0x10(%rsp), %xmm7\n"
        "    movups 0x20(%rsp), %xmm8\n"
        "    movups 0x30(%rsp), %xmm9\n"
        "    movups 0x40(%rsp), %xmm10\n"
        "    movups 0x50(%rsp), %xmm11\n"
        "    movups 0x60(%rsp), %xmm12\n"
        "    movups 0x70(%rsp), %xmm13\n"
        "    movups 0x80(%rsp), %xmm14\n"
        "    movups 0x90(%rsp), %xmm15\n"
        "    ldmxcsr 0xA0(%rsp)\n"
        "    fldcw 0xA4(%rsp)\n"
        "    addq $0xB8, %rsp\n"
        "    popq %r15\n"
        "    popq %r14\n"
        "    popq %r13\n"
        "    popq %r12\n"
        "    popq %rsi\n"
        "    popq %rdi\n"
        "    popq %rbx\n"
        "    popq %rbp\n"
        "    ret\n");

#define SWITCH_FRAME_SIZE 256
#define SWITCH_SP_ALIGN 8

void portStackEntry(void); /* gamestack.c: calls the function in rbx, the frame a crash's report needs */

/* A stack whose first switch "returns" into portStackEntry, which calls
 * start(). */
static void* newStack(u8* base, uptr size, void (*start)(void)) {
    u64* sp = (u64*)(((uptr)base + size) & ~(uptr)15);
    uptr low, high;
    s32 i;

    portGameStackBounds(&low, &high);
    sp -= 4;                   /* portStackEntry's home space (its caller's on Win64) */
    *--sp = 0;                 /* its return address: it never returns */
    *--sp = (u64)(uptr)portStackEntry; /* popped by the switch's ret */
    for (i = 0; i < 8; i++) {
        *--sp = i == 1 ? (u64)(uptr)start : 0; /* rbp, rbx, rdi, rsi, r12-r15 */
    }
    for (i = 0; i < 0xB8 / 8; i++) {
        *--sp = 0;             /* xmm6-xmm15 ... */
    }
    sp[0xA0 / 8] = (u64)0x037F << 32 | 0x1F80; /* x87 control word, MXCSR: the defaults */
    sp[0xA8 / 8] = high;       /* the TEB's stack: the image */
    sp[0xB0 / 8] = low;
    return sp;
}
#elif defined(__aarch64__)
/* AAPCS64 (Linux, Android): x19-x28, the frame pointer x29, the link register
 * x30, d8-d15 and FPCR (the rounding and flush modes), in a 176-byte frame
 * (16-byte aligned); x18, the platform register, is left alone. The switch
 * returns through x30, so a new stack starts in portBattlingEntry, which calls
 * the start function saved in x19 and traps should it return (hint #34, BTI's
 * landing pad: a NOP where branch protection is off). The same frame as
 * port/src/system/gamestack.c's switch. */
__asm__(".text\n"
        ".globl portBattlingSwitch\n"
        ".type portBattlingSwitch, %function\n"
        ".p2align 2\n"
        "portBattlingSwitch:\n"
        "    hint #34\n"
        "    sub sp, sp, #176\n"
        "    stp x19, x20, [sp, #0]\n"
        "    stp x21, x22, [sp, #16]\n"
        "    stp x23, x24, [sp, #32]\n"
        "    stp x25, x26, [sp, #48]\n"
        "    stp x27, x28, [sp, #64]\n"
        "    stp x29, x30, [sp, #80]\n"
        "    stp d8, d9, [sp, #96]\n"
        "    stp d10, d11, [sp, #112]\n"
        "    stp d12, d13, [sp, #128]\n"
        "    stp d14, d15, [sp, #144]\n"
        "    mrs x9, fpcr\n"
        "    str x9, [sp, #160]\n"
        "    mov x9, sp\n"
        "    str x9, [x0]\n"
        "    mov sp, x1\n"
        "    ldr x9, [sp, #160]\n"
        "    msr fpcr, x9\n"
        "    ldp d14, d15, [sp, #144]\n"
        "    ldp d12, d13, [sp, #128]\n"
        "    ldp d10, d11, [sp, #112]\n"
        "    ldp d8, d9, [sp, #96]\n"
        "    ldp x29, x30, [sp, #80]\n"
        "    ldp x27, x28, [sp, #64]\n"
        "    ldp x25, x26, [sp, #48]\n"
        "    ldp x23, x24, [sp, #32]\n"
        "    ldp x21, x22, [sp, #16]\n"
        "    ldp x19, x20, [sp, #0]\n"
        "    add sp, sp, #176\n"
        "    ret\n"
        ".size portBattlingSwitch, . - portBattlingSwitch\n"
        ".type portBattlingEntry, %function\n"
        ".p2align 2\n"
        "portBattlingEntry:\n"
        "    hint #34\n"
        "    blr x19\n"
        "    brk #0\n"
        ".size portBattlingEntry, . - portBattlingEntry\n");
#define SWITCH_FRAME_SIZE 176
#define SWITCH_SP_ALIGN 16

void portBattlingEntry(void);

/* A stack whose first switch "returns" into portBattlingEntry, which calls
 * start(): the switch's frame with x19 = start, x30 = the entry, x29 = 0 (the
 * end of the frame chain) and FPCR 0 (round to nearest, no flush: the
 * default). */
static void* newStack(u8* base, uptr size, void (*start)(void)) {
    u64* sp = (u64*)(((uptr)base + size) & ~(uptr)15);
    s32 i;

    sp -= 176 / 8;
    for (i = 0; i < 176 / 8; i++) {
        sp[i] = 0;
    }
    sp[0] = (u64)(uptr)start;                 /* x19 */
    sp[11] = (u64)(uptr)portBattlingEntry;    /* x30 */
    return sp;
}
#elif defined(XG_PS1_LAYOUT)
#define SWITCH_FRAME_SIZE 64
#define SWITCH_SP_ALIGN 8
/* tools/pc_link.py's PS1-layout probe compiles this file for 32-bit x86 only
 * to size the data it names; no switch is built or run there. */
static void* newStack(u8* base, uptr size, void (*start)(void)) {
    return NULL;
}
#else
#error "port/src/game/battling/thread.c: no stack switch for this target yet"
#endif

/* ---- the coroutine --------------------------------------------------------- */

#define STACK_SIZE (1024 * 1024)
#define STACK_COUNT 2

/* The stack is scratch64 (include/common.h): its frames are native and this
 * build's own, so a state converted for another build leaves them out (zero);
 * a stackless load starts the thread again on a fresh stack
 * (pcBattlingThreadRestart), and an abandoned thread is never resumed. */
typedef struct {
    void* sp;                  /* saved while the thread is suspended */
    scratch64 stack[STACK_SIZE / 8];
} PcThread;

/* Battling runs one thread; a new one may start while the previous battle's
 * thread is abandoned (left suspended when the mode ended), so stacks are
 * handed out in turn. */
static PcThread pcThreads[STACK_COUNT];
static s32 nextPcThread;

static void* resumerSp;                /* battlingThreadResumeSp: the last resumer */
static BattlingThread* currentThread;  /* battlingCurrentThread */

static void pcBattlingMainTask(void);

/* A thread's first resume enters here. Battling only runs pcBattlingMainTask,
 * so the entry is fixed rather than read from saved register words. */
static void battlingThreadStart(void) {
    for (;;) {
        pcBattlingMainTask();
    }
}

/* The PC stack t waits on: one of the two, its stack pointer aligned and with
 * room for a full switch frame inside it. NULL for a thread that has none yet,
 * and for words no thread left there (m0_regs[0] and sp may be a save state's
 * from elsewhere: nothing else is switched to). */
static PcThread* pcThreadOf(const BattlingThread* t) {
    s32 i;

    if (t == NULL) {
        return NULL;
    }
    for (i = 0; i < STACK_COUNT; i++) {
        PcThread* pc = &pcThreads[i];
        uptr sp = (uptr)pc->sp, base = (uptr)pc->stack;

        if (t->m0_regs[0] == (uptr)pc && (sp & (SWITCH_SP_ALIGN - 1)) == 0 &&
            sp >= base && sp <= base + STACK_SIZE - SWITCH_FRAME_SIZE) {
            return pc;
        }
    }
    return NULL;
}

void resumeBattlingThread(BattlingThread* t) {
    PcThread* pc;

    if (t == NULL) {
        return;
    }
    pc = pcThreadOf(t);
    currentThread = t;
    if (pc == NULL) {
        pc = &pcThreads[(u32)nextPcThread % STACK_COUNT];
        nextPcThread = ((u32)nextPcThread + 1) % STACK_COUNT;
        pc->sp = newStack((u8*)pc->stack, STACK_SIZE, battlingThreadStart);
        t->m0_regs[0] = (uptr)pc;
    }
    portBattlingSwitch(&resumerSp, pc->sp);
}

void yieldBattlingThread(void) {
    PcThread* pc;

    if (currentThread == NULL || resumerSp == NULL) {
        VSync(0);
        return;
    }
    pc = (PcThread*)currentThread->m0_regs[0];
    if (pc != &pcThreads[0] && pc != &pcThreads[1]) {
        VSync(0);
        return;
    }
    portBattlingSwitch(&pc->sp, resumerSp);
    pcBattlingYielded(); /* going on: the next yield is a safe point's only if it says so (resume.c) */
}

/* Save and restore the resumer and the current thread (around a nested
 * resume). Two pointer-sized slots on the PC, two words on the PS1. */
void func_8008BB00(uptr* saved) {
    saved[0] = (uptr)resumerSp;
    saved[1] = (uptr)currentThread;
}

void func_8008BB1C(uptr* saved) {
    resumerSp = (void*)saved[0];
    currentThread = (BattlingThread*)saved[1];
}

/* ---- 0x80088BFC: a one-entry task table, then a DrawSync callback --------- */

/* The PC's entry first tells a Battle arena session that it is in Battling
 * (port/src/game/main/arena.c), and starts a match's music, which no field
 * loaded (port/src/game/battling/arena.c); nothing happens without one. Then
 * a Perfect Works disc's arena rules and Gear names (pwb_arena.c). */
static void pcBattlingMainTask(void) {
    pcArenaBattlingStart();
    pcArenaBattlingMusic();
    pcPwArenaStart();
    battlingMainTask();
}

void* battlingMainTaskTable[1] = { (void*)pcBattlingMainTask };

/* A stackless load (resume.c): the thread's PC stack is not in the state, so
 * clear every saved stack pointer and let the next resume build a fresh one. */
void pcBattlingThreadRestart(BattlingThread* t) {
    s32 i;

    for (i = 0; i < STACK_COUNT; i++) {
        pcThreads[i].sp = NULL;
    }
    if (t != NULL) {
        t->m0_regs[0] = 0;
    }
}

/* The PS1 passes &battlingMainTaskTable[1] (this code) to DrawSyncCallback. */
void recordBattlingGpuTime(void) {
    battlingGpuTime = VSync(1);
}
