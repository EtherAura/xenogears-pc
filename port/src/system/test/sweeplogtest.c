/* The content sweeps' state log (system/sweeplog.c): portSweepLog writes
 * "<tag> <vblank> <values...>" lines to XG_SWEEP_LOG, notes "<tag> <first
 * value>" in the GPU trace when it has values, and with XG_SWEEP_STOP=n asks
 * for a quit on the n-th line whose tag is not "V" (a "VX" line counts); a
 * log it cannot open is said on stderr ("sweep: cannot write <path>") and
 * leaves the sweep off. sweeplog.c reads its switches once per process, so
 * each case is a child run of this program with its own environment (and the
 * log is closed when the child exits): the parent makes a folder for the log,
 * runs the children, checks the log's lines and the unwritable child's
 * message, and removes the folder. The vblank counter, the trace note and the
 * quit are stubs recorded here. */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>

#include "pc_host.h"
#include "system/system.h"
#include "system/hw.h"
#include "gpu/gpu.h"

static int checks;
#include "test/check.h"

/* ---- the stubs ---- */

static uint32_t vblank;
static int drawing;
int pcPhotoDrawing(void) { return drawing; }
static int notes;
static char lastNote[64];
static int quits;
static const char* logPath;
static long quitLogBytes = -1; /* the log's size when the quit was asked for */

uint32_t hwVSyncCount(void) { return vblank; }

void gpuTraceNote(const char* text) {
    notes++;
    SDL_strlcpy(lastNote, text, sizeof lastNote);
}

void quitRequest(void) {
    quits++;
    /* sweeplog.c flushes the log before it asks: every line so far is in the file. */
    FILE* f = logPath != NULL ? fopen(logPath, "rb") : NULL;
    if (f != NULL) {
        if (fseek(f, 0, SEEK_END) == 0) quitLogBytes = ftell(f);
        fclose(f);
    }
}

/* ---- the children ---- */

/* The log childLog writes, line by line. */
static const char* const expectedLines[] = {
    "F 100 7 -3 12", /* counted: 1 of 2 */
    "V 101 1 2",     /* "V": not counted */
    "V 102",         /* not counted, and no values: no trace note */
    "V 104 -9",      /* not counted */
    "VX 105 5 0",    /* counted ("V" alone is not): 2 of 2, the quit */
};
#define LINES ((int)SDL_arraysize(expectedLines))

/* One line, at a given vblank: the trace note it makes (or "" for none) and
 * the quits asked for so far. */
static int logLine(const char* tag, const int* values, int count, uint32_t at, const char* note, int quitsAfter) {
    int notesBefore = notes;
    vblank = at;
    lastNote[0] = '\0';
    portSweepLog(tag, values, count);
    CHECK(notes == notesBefore + (note[0] != '\0'));
    CHECK(strcmp(lastNote, note) == 0);
    CHECK(quits == quitsAfter);
    return 0;
}

static int childLog(const char* path) {
    logPath = path;
    CHECK(SDL_setenv_unsafe("XG_SWEEP_LOG", path, 1) == 0);
    CHECK(SDL_setenv_unsafe("XG_SWEEP_STOP", "2", 1) == 0);
    CHECK(SDL_unsetenv_unsafe("XG_SWEEP_PICTURE") == 0);

    CHECK(portSweepEnabled() == 1);
    CHECK(portSweepPictureEnabled() == 0);
    CHECK(notes == 0 && quits == 0);
    static const int f[] = {7, -3, 12}, v[] = {1, 2}, v2[] = {-9}, vx[] = {5, 0};
    drawing = 1;
    CHECK(logLine("F", f, 3, 100, "", 0) == 0);
    drawing = 0;
    CHECK(logLine("F", f, 3, 100, "F 7", 0) == 0);
    CHECK(logLine("V", v, 2, 101, "V 1", 0) == 0);
    CHECK(logLine("V", NULL, 0, 102, "", 0) == 0);
    CHECK(logLine("V", v2, 1, 104, "V -9", 0) == 0);
    CHECK(quitLogBytes == -1);
    CHECK(logLine("VX", vx, 2, 105, "VX 5", 1) == 0);

    /* The quit came after the second counted line was written and flushed. */
    long bytes = 0;
    for (int i = 0; i < LINES; i++) bytes += (long)strlen(expectedLines[i]) + 1;
    CHECK(quitLogBytes == bytes);
    CHECK(portSweepEnabled() == 1);
    printf("sweeplogtest (log): %d checks passed\n", checks);
    return 0;
}

static int childUnwritable(const char* path) {
    logPath = path;
    CHECK(SDL_setenv_unsafe("XG_SWEEP_LOG", path, 1) == 0);
    CHECK(SDL_setenv_unsafe("XG_SWEEP_STOP", "1", 1) == 0);
    CHECK(SDL_setenv_unsafe("XG_SWEEP_PICTURE", "1", 1) == 0);

    CHECK(portSweepEnabled() == 0);
    CHECK(portSweepEnabled() == 0); /* asked once: no second message */
    CHECK(portSweepPictureEnabled() == 0);
    static const int f[] = {3};
    portSweepLog("F", f, 1);
    portSweepLog("F", f, 1);
    CHECK(notes == 0 && quits == 0); /* off: nothing noted, no stop */
    SDL_PathInfo info;
    CHECK(!SDL_GetPathInfo(path, &info));
    printf("sweeplogtest (unwritable): %d checks passed\n", checks);
    return 0;
}

/* ---- the parent ---- */

/* Runs this program as a child (what, path); its stdout and stderr together
 * in *output (SDL_free it), its exit code returned (-1 when it did not run). */
static int runChild(const char* self, const char* what, const char* path, char** output) {
    const char* args[] = {self, what, path, NULL};
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void*)args);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true);
    SDL_Process* proc = SDL_CreateProcessWithProperties(props);
    SDL_DestroyProperties(props);
    *output = NULL;
    if (proc == NULL) {
        fprintf(stderr, "sweeplogtest: cannot run the %s child (%s)\n", what, SDL_GetError());
        return -1;
    }
    int code = -1;
    *output = SDL_ReadProcess(proc, NULL, &code);
    SDL_DestroyProcess(proc);
    if (*output == NULL) return -1;
    fputs(*output, stdout); /* the child's own lines */
    return code;
}

/* The log childLog wrote: exactly expectedLines, each ended by '\n'. */
static int checkLog(const char* path) {
    size_t size = 0;
    char* text = SDL_LoadFile(path, &size);
    CHECK(text != NULL);
    char* at = text;
    int ok = 1;
    for (int i = 0; i < LINES && ok; i++) {
        size_t n = strlen(expectedLines[i]);
        ok = (size_t)(at - text) + n + 1 <= size && memcmp(at, expectedLines[i], n) == 0 && at[n] == '\n';
        if (!ok) fprintf(stderr, "sweeplogtest: line %d is not \"%s\"\n", i + 1, expectedLines[i]);
        at += n + 1;
    }
    if (ok && (size_t)(at - text) != size) {
        fprintf(stderr, "sweeplogtest: more than %d lines in the log\n", LINES);
        ok = 0;
    }
    if (!ok) fprintf(stderr, "sweeplogtest: the log:\n%.*s\n", (int)size, text);
    SDL_free(text);
    CHECK(ok);
    return 0;
}

int main(int argc, char** argv) {
    if (argc == 3 && strcmp(argv[1], "log") == 0) return childLog(argv[2]);
    if (argc == 3 && strcmp(argv[1], "unwritable") == 0) return childUnwritable(argv[2]);
    CHECK(argc == 1);

    char* cwd = SDL_GetCurrentDirectory();
    CHECK(cwd != NULL);
    char dir[1024], path[1100], missing[1100], expectedMessage[1200];
    snprintf(dir, sizeof dir, "%sxg-sweeplogtest-%u", cwd, (unsigned)SDL_GetTicksNS());
    SDL_free(cwd);
    CHECK(SDL_CreateDirectory(dir));
    snprintf(path, sizeof path, "%s/sweep.log", dir);
    snprintf(missing, sizeof missing, "%s/missing/sweep.log", dir); /* its folder does not exist */
    snprintf(expectedMessage, sizeof expectedMessage, "sweep: cannot write %s\n", missing);

    char* output = NULL;
    int code = runChild(argv[0], "log", path, &output);
    int logOk = code == 0 && output != NULL && strstr(output, "sweep: cannot write") == NULL;
    SDL_free(output);
    if (code != 0) fprintf(stderr, "sweeplogtest: the log child failed (exit %d)\n", code);
    int linesOk = logOk && checkLog(path) == 0;

    code = runChild(argv[0], "unwritable", missing, &output);
    int unwritableOk = code == 0 && output != NULL && strstr(output, expectedMessage) != NULL;
    if (code != 0) fprintf(stderr, "sweeplogtest: the unwritable child failed (exit %d)\n", code);
    else if (!unwritableOk) fprintf(stderr, "sweeplogtest: no \"%.*s\" from the unwritable child\n",
                                    (int)strlen(expectedMessage) - 1, expectedMessage);
    /* Said once, though the sweep was asked about four times. */
    if (unwritableOk) {
        const char* again = strstr(strstr(output, expectedMessage) + 1, "sweep: cannot write");
        if (again != NULL) fprintf(stderr, "sweeplogtest: the message was said twice\n");
        unwritableOk = again == NULL;
    }
    SDL_free(output);

    SDL_RemovePath(path);
    SDL_RemovePath(dir);
    SDL_PathInfo info;
    CHECK(logOk);
    CHECK(linesOk);
    CHECK(unwritableOk);
    CHECK(!SDL_GetPathInfo(dir, &info)); /* the folder made for the log is gone */
    printf("sweeplogtest: %d checks passed\n", checks);
    return 0;
}
