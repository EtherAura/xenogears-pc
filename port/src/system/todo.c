/*
 * portTodo: the PORT_TODO marker of include/common.h. Game code that the PC
 * must do differently calls it until the PC version exists. Each function name
 * (the caller's __FUNCTION__, or the stub's name for portStub) is reported
 * once, with the first reason given: a second PORT_TODO in the same function
 * is not printed.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The names reported so far (the callers' strings, which live for the whole
 * run). The table starts at 64 entries and doubles when full, so every name is
 * recorded and printed once, however many there are. */
static const char** reported;
static int reportedCount;
static int reportedCapacity;

void portTodo(const char* func, const char* why) {
    for (int i = 0; i < reportedCount; i++) {
        if (strcmp(reported[i], func) == 0) {
            return;
        }
    }
    if (reportedCount == reportedCapacity) {
        int capacity = reportedCapacity ? reportedCapacity * 2 : 64;
        const char** grown = realloc(reported, (size_t)capacity * sizeof *reported);
        if (grown != NULL) {
            reported = grown;
            reportedCapacity = capacity;
        }
    }
    /* Out of memory: the old table stays as it was and this name is printed
     * without being recorded. */
    if (reportedCount < reportedCapacity) {
        reported[reportedCount++] = func;
    }
    fprintf(stderr, "PORT_TODO %s: %s\n", func, why);
}

/* The generated stubs of tools/pc_link.py: a function the PC does not have yet. */
void portStub(const char* name) {
    portTodo(name, "stub: not on the PC yet");
}
