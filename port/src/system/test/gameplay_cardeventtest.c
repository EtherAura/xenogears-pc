#include <stdlib.h>
#include <string.h>

#include "menu/menu.h"

static MenuContext_32C card;
static MenuContext menu = { .m32C_memoryCardContext = &card };
MenuContext* gMenuContext = &menu;

enum { HANDLE_0 = 0x51, HANDLE_1 = 0xA2, HANDLE_2 = 0xB3, HANDLE_3 = 0xF4 };
static const s32 handles[] = { HANDLE_0, HANDLE_1, HANDLE_2, HANDLE_3 };

typedef struct {
    const char* name;
    u32 arg0;
    s32 spec;
    s32 mode;
    void* handler;
} Call;

static const Call expected[] = {
    { "closeMemoryCardsEvents" },
    { "VSync", 0 },
    { "InitCARD", 1 },
    { "StartCARD" },
    { "_bu_init" },
    { "DrawSync", 0 },
    { "VSync", 0 },
    { "EnterCriticalSection" },
    { "OpenEvent", 0xF4000001, 4,      0x2000, NULL },
    { "OpenEvent", 0xF4000001, 0x8000, 0x2000, NULL },
    { "OpenEvent", 0xF4000001, 0x100,  0x2000, NULL },
    { "OpenEvent", 0xF4000001, 0x2000, 0x2000, NULL },
    { "EnableEvent", HANDLE_0 },
    { "EnableEvent", HANDLE_1 },
    { "EnableEvent", HANDLE_2 },
    { "EnableEvent", HANDLE_3 },
    { "ExitCriticalSection" },
};

static Call calls[sizeof(expected) / sizeof(expected[0])];
static size_t callCount;
static size_t openCount;
static size_t callIndex;
static u32 eventsAtExit[sizeof(handles) / sizeof(handles[0])];
static int checks;
#define CHECK_CONTEXT fprintf(stderr, "call %zu (%s): ", callIndex, expected[callIndex].name)
#include "test/check.h"

static void record(Call call) {
    if (callCount == sizeof(calls) / sizeof(calls[0])) {
        fprintf(stderr, "unexpected extra call to %s\n", call.name);
        exit(EXIT_FAILURE);
    }
    calls[callCount++] = call;
}

void closeMemoryCardsEvents(void) { record((Call){ "closeMemoryCardsEvents" }); }
void InitCARD(s32 padEnable) { record((Call){ "InitCARD", padEnable }); }
void StartCARD(void) { record((Call){ "StartCARD" }); }
void _bu_init(void) { record((Call){ "_bu_init" }); }
void EnterCriticalSection(void) { record((Call){ "EnterCriticalSection" }); }

void ExitCriticalSection(void) {
    record((Call){ "ExitCriticalSection" });
    memcpy(eventsAtExit, card.m4FEC_events, sizeof(eventsAtExit));
}

s32 VSync(s32 mode) {
    record((Call){ "VSync", mode });
    return 0;
}

s32 DrawSync(s32 mode) {
    record((Call){ "DrawSync", mode });
    return 0;
}

s32 OpenEvent(u32 desc, s32 spec, s32 mode, void* handler) {
    record((Call){ "OpenEvent", desc, spec, mode, handler });
    if (openCount == sizeof(handles) / sizeof(handles[0])) {
        fprintf(stderr, "unexpected extra OpenEvent\n");
        exit(EXIT_FAILURE);
    }
    return handles[openCount++];
}

s32 EnableEvent(u32 handle) {
    record((Call){ "EnableEvent", handle });
    return 1;
}

int main(void) {
    startMemoryCard();

    if (callCount != sizeof(expected) / sizeof(expected[0])) {
        fprintf(stderr, "expected %zu calls, got %zu\n", sizeof(expected) / sizeof(expected[0]), callCount);
        return EXIT_FAILURE;
    }
    for (callIndex = 0; callIndex < callCount; callIndex++) {
        const Call* actual = &calls[callIndex];
        const Call* want = &expected[callIndex];
        CHECK(strcmp(actual->name, want->name) == 0);
        CHECK(actual->arg0 == want->arg0);
        CHECK(actual->spec == want->spec);
        CHECK(actual->mode == want->mode);
        CHECK(actual->handler == want->handler);
    }
    for (size_t i = 0; i < sizeof(handles) / sizeof(handles[0]); i++) {
        if (eventsAtExit[i] != (u32)handles[i] || card.m4FEC_events[i] != (u32)handles[i]) {
            fprintf(stderr, "event slot %zu: expected handle %u, got %u at exit and %u after return\n",
                    i, (u32)handles[i], eventsAtExit[i], card.m4FEC_events[i]);
            return EXIT_FAILURE;
        }
    }

    printf("memory card event registration: %d call checks and %zu event slots passed\n",
           checks, sizeof(handles) / sizeof(handles[0]));
    return EXIT_SUCCESS;
}
