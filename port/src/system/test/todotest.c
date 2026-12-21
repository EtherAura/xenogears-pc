/* portTodo (todo.c) reports each function name once. stderr goes to a scratch
 * file in the working directory, read back and removed at the end, and every
 * line of it is accounted for. Two phases write to it, in this order:
 * - 600 distinct names, each called twice, give exactly 600 PORT_TODO lines,
 *   one per name, past the 512 the table once held;
 * - portTodo("f","a") twice prints one line, portTodo("f","b") nothing more
 *   (the key is the function name, not the reason), portTodo("g","a") a line
 *   of its own, and portStub("h") twice one line with the stub's text.
 * So the file holds 600 + 3 PORT_TODO lines and nothing else. */
#include <stdio.h>
#include <string.h>

#include "common.h"

/* As tools/pc_link.py's generated stubs declare it. */
void portStub(const char* name);

#define NAMES 600
#define SCRATCH "todotest.stderr.txt"

/* The names live for the whole run, as __FUNCTION__ and the stubs' names do. */
static char names[NAMES][8];
static int seen[NAMES];

/* The second phase's lines, whole, and how many times each must appear. */
static const struct {
    const char* line;
    int expected;
} extra[] = {
    {"PORT_TODO f: a\n", 1},
    {"PORT_TODO f: b\n", 0}, /* same function, another reason: not printed */
    {"PORT_TODO g: a\n", 1},
    {"PORT_TODO h: stub: not on the PC yet\n", 1},
};
#define EXTRAS ((int)(sizeof extra / sizeof extra[0]))
static int extraSeen[EXTRAS];
static int extraAt[EXTRAS]; /* the line number of its first appearance */

int main(void) {
    for (int i = 0; i < NAMES; i++) {
        snprintf(names[i], sizeof names[i], "n%d", i);
    }
    if (freopen(SCRATCH, "w", stderr) == NULL) {
        printf("todotest: cannot redirect stderr to %s\n", SCRATCH);
        return 1;
    }
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < NAMES; i++) {
            portTodo(names[i], "todotest");
        }
    }
    portTodo("f", "a");
    portTodo("f", "a");
    portTodo("f", "b");
    portTodo("g", "a");
    portStub("h");
    portStub("h");
    fflush(stderr);

    FILE* f = fopen(SCRATCH, "r");
    if (f == NULL) {
        printf("todotest: cannot read %s back\n", SCRATCH);
        return 1;
    }
    int expectedLines = NAMES;
    for (int k = 0; k < EXTRAS; k++) {
        expectedLines += extra[k].expected;
    }
    int lines = 0, other = 0, unknown = 0, lastName = 0;
    char line[128];
    while (fgets(line, sizeof line, f) != NULL) {
        if (strncmp(line, "PORT_TODO ", 10) != 0) {
            other++;
            continue;
        }
        lines++;
        int k = 0;
        while (k < EXTRAS && strcmp(line, extra[k].line) != 0) {
            k++;
        }
        if (k < EXTRAS) {
            if (extraSeen[k]++ == 0) {
                extraAt[k] = lines;
            }
            continue;
        }
        int n;
        char rest[64];
        if (sscanf(line + 10, "n%d: %63s", &n, rest) == 2 && n >= 0 && n < NAMES &&
            strcmp(rest, "todotest") == 0) {
            seen[n]++;
            lastName = lines;
        } else {
            unknown++;
        }
    }
    fclose(f);
    remove(SCRATCH);

    int failures = 0;
    if (lines != expectedLines || other != 0 || unknown != 0) {
        printf("todotest: %d PORT_TODO lines, expected %d (%d other line(s), %d unknown name(s))\n",
               lines, expectedLines, other, unknown);
        failures++;
    }
    int shown = 0;
    for (int i = 0; i < NAMES; i++) {
        if (seen[i] != 1) {
            if (shown < 8) {
                printf("todotest: %s printed %d time(s)\n", names[i], seen[i]);
            }
            shown++;
            failures++;
        }
    }
    /* The second phase's lines: each as often as expected, after every name of
     * the first phase, and in the order they were called. */
    int previous = lastName;
    for (int k = 0; k < EXTRAS; k++) {
        int length = (int)strlen(extra[k].line) - 1;
        if (extraSeen[k] != extra[k].expected) {
            printf("todotest: \"%.*s\" printed %d time(s), expected %d\n", length, extra[k].line,
                   extraSeen[k], extra[k].expected);
            failures++;
        } else if (extraSeen[k] != 0) {
            if (extraAt[k] <= previous) {
                printf("todotest: \"%.*s\" at line %d, expected after line %d\n", length,
                       extra[k].line, extraAt[k], previous);
                failures++;
            }
            previous = extraAt[k];
        }
    }
    printf(failures ? "todotest: %d failure(s)\n" : "todotest: ok\n", failures);
    return failures != 0;
}
